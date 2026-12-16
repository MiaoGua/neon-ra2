// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors

#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_flowfield.h"
#include "mt_combat.h"
#include "mt_pathfind.h"
#include "mt_runtime.h"
#include "mt_stage_prof.h"

#include "_map.h"
#include "_rules.h"
#include "building.h"
#include "builtype.h"
#include "cell.h"
#include "foot.h"
#include "globals.h"
#include "house.h"
#include "infantry.h"
#include "infatype.h"
#include "inline.h"
#include "map.h"
#include "overtype.h"
#include "rules.h"
#include "techno.h"
#include "terrain.h"
#include "tube.h"
#include "unit.h"
#include "unittype.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

extern unsigned int MapCellStride;

namespace {

constexpr int FLOW_MIN_CLUSTER_SIZE = 8;
constexpr int FLOW_MAX_CLUSTERS_PER_BATCH = 16;
constexpr int FLOW_MAX_SETTLED_NODES = 65536;
constexpr int FLOW_MAX_STEPS = CONQUER_PATH_MAX - 1;
static_assert(MTFlowRequest::MAX_MOVES == CONQUER_PATH_MAX);
constexpr int FLOW_LOCAL_BOX = 20;
constexpr int FLOW_LOCAL_NODES = FLOW_LOCAL_BOX * FLOW_LOCAL_BOX;
constexpr int FLOW_LOCAL_POP_CAP = FLOW_LOCAL_NODES * 2;

constexpr std::uint32_t FLOW_COST_MASK = 0x0FFFFFFFu;
constexpr std::uint32_t FLOW_COST_INF = 0x0FFFFFFFu;
constexpr std::uint32_t FLOW_FLAG_SETTLED = 1u << 28;
constexpr std::uint32_t FLOW_FLAG_USES_SPECIAL = 1u << 29;
constexpr std::uint32_t FLOW_FLAG_GOAL_SEED = 1u << 30;
constexpr std::uint32_t FLOW_FLAG_IS_SOURCE = 1u << 31;

constexpr std::uint32_t FLOW_CARDINAL_COST = 100u;
constexpr std::uint32_t FLOW_DIAGONAL_COST = 141u;
constexpr std::uint32_t FLOW_FRONTIER_MARGIN = 400u;

// Cardinal facings win exact ties ahead of diagonals, matching A* facing tie-break order.
constexpr int kDirPriorityByFacing[FACING_COUNT] = {0, 4, 1, 5, 2, 6, 3, 7};
constexpr FacingType kCanonicalFacingOrder[FACING_COUNT] = {
	FACING_N, FACING_E, FACING_S, FACING_W, FACING_NE, FACING_SE, FACING_SW, FACING_NW
};

struct FlowFPState {
#ifdef _M_IX86
	unsigned X87{0};
	unsigned SSE2{0};
#else
	unsigned Control{0};
#endif
	static FlowFPState Capture()
	{
		FlowFPState st;
#ifdef _M_IX86
		__control87_2(0, 0, &st.X87, &st.SSE2);
#else
		st.Control = _controlfp(0, 0);
#endif
		return st;
	}
};

class FlowFloatScope
{
public:
	explicit FlowFloatScope(FlowFPState const & target)
	{
#ifdef _M_IX86
		__control87_2(0, 0, &PrevX87, &PrevSSE2);
		ChangedX87 = ((PrevX87 ^ target.X87) & MTCombat::PredictionFPMask) ? MTCombat::PredictionFPMask : 0;
		ChangedSSE2 = ((PrevSSE2 ^ target.SSE2) & (_MCW_RC | _MCW_DN)) ? (_MCW_RC | _MCW_DN) : 0;
		unsigned applied = 0;
		if (ChangedX87) __control87_2(target.X87, ChangedX87, &applied, nullptr);
		if (ChangedSSE2) __control87_2(target.SSE2, ChangedSSE2, nullptr, &applied);
#else
		Previous = _controlfp(0, 0);
		if (!((Previous | target.Control) & _EM_AMBIGUOUS)
			&& ((Previous ^ target.Control) & MTCombat::PredictionFPMask)) {
			Changed = MTCombat::PredictionFPMask;
		}
		if (Changed) _controlfp(target.Control, Changed);
#endif
	}

	~FlowFloatScope()
	{
#ifdef _M_IX86
		unsigned applied = 0;
		if (ChangedX87) __control87_2(PrevX87, ChangedX87, &applied, nullptr);
		if (ChangedSSE2) __control87_2(PrevSSE2, ChangedSSE2, nullptr, &applied);
#else
		if (Changed) _controlfp(Previous, Changed);
#endif
	}

private:
#ifdef _M_IX86
	unsigned PrevX87{0};
	unsigned PrevSSE2{0};
	unsigned ChangedX87{0};
	unsigned ChangedSSE2{0};
#else
	unsigned Previous{0};
	unsigned Changed{0};
#endif
};

struct RadarBounds {
	int SumMin{0};
	int SumMax{0};
	int XMinusYMax{0};
	int YMinusXMax{0};

	static RadarBounds Capture()
	{
		RadarBounds b;
		b.SumMin = Map.PlayRect.Width + 2 * Map.LocalRect.Y;
		b.SumMax = Map.PlayRect.Width + 2 * (Map.LocalRect.Y + Map.LocalRect.Height + 1);
		b.XMinusYMax = 2 * (Map.LocalRect.X + Map.LocalRect.Width) - Map.PlayRect.Width;
		b.YMinusXMax = Map.PlayRect.Width - 2 * Map.LocalRect.X;
		return b;
	}

	bool Contains(CellClass const * cell) const
	{
		if (cell == nullptr) return false;
		int const x = cell->CellID.X;
		int const y = cell->CellID.Y;
		int const sum = x + y;
		int rh = cell->Height;
		if (cell->Ramp != 0 && sum < SumMin + 4 + rh) {
			++rh;
		}
		return sum > SumMin + rh && sum <= SumMax + rh
			&& (x - y) < XMinusYMax && (y - x) < YMinusXMax;
	}
};

inline int Chebyshev_Dist(Cell const & a, Cell const & b)
{
	return std::max(std::abs(a.X - b.X), std::abs(a.Y - b.Y));
}

inline std::uint32_t Chebyshev_Heuristic(Cell const & a, Cell const & b)
{
	return static_cast<std::uint32_t>(Chebyshev_Dist(a, b)) * FLOW_CARDINAL_COST;
}

inline bool Is_Flow_Search_Cell(Cell const & cell, unsigned int stride)
{
	if (cell.X < 0 || cell.Y < 0 || cell.X >= MAP_CELL_W || cell.Y >= MAP_CELL_H) return false;
	if (static_cast<unsigned int>(cell.X) >= stride || static_cast<unsigned int>(cell.Y) >= stride) return false;
	int const idx = cell.X + cell.Y * MAP_CELL_W;
	return idx >= 0 && idx < Map.Array.Length() && Map.Array[idx] != nullptr && Map.Array[idx]->CellID == cell;
}

inline CellClass const * Lookup_Flow_Cell(Cell const & cell, unsigned int stride)
{
	if (!Is_Flow_Search_Cell(cell, stride)) return nullptr;
	return Map.Array[cell.X + cell.Y * MAP_CELL_W];
}

inline int Dense_Index(Cell const & cell, unsigned int stride)
{
	return cell.X + static_cast<int>(stride) * cell.Y;
}

// Checks forward ground-to-ground ramp and cliff reachability from u into v.
inline bool Can_Reach_Ground_Forward(CellClass const * u_ptr, CellClass const * v_ptr)
{
	int const hdiff = static_cast<int>(u_ptr->Height) - static_cast<int>(v_ptr->Height);
	if (hdiff == 0) return true;
	if (hdiff == 1) return v_ptr->Ramp != 0;
	if (hdiff == -1) return u_ptr->Ramp != 0;
	return false;
}

inline bool Is_Admissible_Move_Type(MoveType mv)
{
	return mv == MOVE_OK || mv == MOVE_CLOAK || mv == MOVE_MOVING_BLOCK || mv == MOVE_TEMP;
}

inline bool Is_Lookahead_Clear_Move_Type(MoveType mv)
{
	return mv == MOVE_OK || mv == MOVE_CLOAK || mv == MOVE_MOVING_BLOCK;
}

struct FlowClusterKey {
	std::uint8_t Speed{0};
	std::uint8_t MZone{0};
	std::uint8_t IsInfantry{0};
	std::uint8_t Reserved{0};
	std::uint16_t DestZoneID{0};
	std::int16_t SectorX{0};
	std::int16_t SectorY{0};

	bool operator==(FlowClusterKey const & o) const
	{
		return Speed == o.Speed && MZone == o.MZone && IsInfantry == o.IsInfantry
			&& DestZoneID == o.DestZoneID && SectorX == o.SectorX && SectorY == o.SectorY;
	}

	bool operator<(FlowClusterKey const & o) const
	{
		if (Speed != o.Speed) return Speed < o.Speed;
		if (MZone != o.MZone) return MZone < o.MZone;
		if (IsInfantry != o.IsInfantry) return IsInfantry < o.IsInfantry;
		if (DestZoneID != o.DestZoneID) return DestZoneID < o.DestZoneID;
		if (SectorX != o.SectorX) return SectorX < o.SectorX;
		return SectorY < o.SectorY;
	}
};

enum class StaticCellClass : std::uint8_t {
	Blocked = 0,
	Passable = 1,
	Special = 2,
};

StaticCellClass Classify_Static_Cell(
	CellClass const * c,
	RadarBounds const & radar,
	SpeedType speed,
	MZoneType mzone,
	bool is_infantry,
	std::uint32_t & out_penalty)
{
	out_penalty = 0u;
	if (c == nullptr || !radar.Contains(c)) {
		return StaticCellClass::Blocked;
	}

	bool special = false;
	if (c->Tube >= 0) {
		special = true;
	}
	if (c->IsUnderBridge != 0) {
		special = true;
	}

	if (c->Overlay != OVERLAY_NONE) {
		if (c->Overlay < 0 || c->Overlay >= OverlayTypes.Count() || OverlayTypes[c->Overlay] == nullptr) {
			return StaticCellClass::Blocked;
		}
		OverlayTypeClass const * const optr = OverlayTypes[c->Overlay];
		if (optr->IsCrate) {
			return StaticCellClass::Blocked;
		}
		if (optr->IsWall) {
			bool const crush_ok = (optr->IsCrushable && MZonePassability[mzone][PASSABLE_CRUSH] == TRAVERSAL_PASSABLE)
				|| mzone == MZONE_CRUSHER_ALL
				|| (is_infantry && (c->OverlayData / 16) == optr->DamageLevels);
			bool const destroy_ok = MZonePassability[mzone][PASSABLE_BLOCKED] == TRAVERSAL_PASSABLE;
			if (crush_ok) {
				special = true;
				out_penalty = std::max(out_penalty, 100u);
			} else if (destroy_ok) {
				special = true;
				out_penalty = std::max(out_penalty, 2000u);
			} else {
				return StaticCellClass::Blocked;
			}
		}
	}

	LandType const land = c->Land_Type();
	if (land < 0 || land >= LAND_COUNT || Ground[land].Cost[speed] <= 0.0f) {
		return StaticCellClass::Blocked;
	}
	if (c->Flag.Occupy.Monolith) {
		return StaticCellClass::Blocked;
	}

	if (c->OccupierPtr == nullptr) {
		if (c->Flag.Occupy.Building) {
			return StaticCellClass::Blocked;
		}
		return special ? StaticCellClass::Special : StaticCellClass::Passable;
	}

	bool saw_building = false;
	for (ObjectClass const * obj = c->OccupierPtr; obj != nullptr; obj = obj->Next) {
		if (MT_Is_Native_Foot_Object(obj)) continue;
		if (MT_Is_Native_Building(obj)) {
			saw_building = true;
			auto const * const b = static_cast<BuildingClass const *>(obj);
			BuildingTypeClass const * const btype = b->Class;
			if (btype == nullptr) {
				return StaticCellClass::Blocked;
			}
			if (btype->IsInvisibleInGame) {
				continue;
			}
			if (btype->IsLaserFence && (b->LaserFenceFrame == 8 || b->LaserFenceFrame == 12)) {
				continue;
			}
			if (btype->IsFirestormWall) {
				if (b->House != nullptr && b->House->FirestormDefenseActivated) {
					return StaticCellClass::Blocked;
				}
				continue;
			}
			if (btype->IsGate) {
				if (!b->Is_Gate_Open()) {
					special = true;
					out_penalty = std::max(out_penalty, 200u);
				}
				continue;
			}
			return StaticCellClass::Blocked;
		}
		if (MT_Is_Native_Terrain(obj)) {
			if (!is_infantry) {
				return StaticCellClass::Blocked;
			}
			if ((c->Flag.Composite & 0x1Cu) == 0x1Cu) {
				return StaticCellClass::Blocked;
			}
			continue;
		}
		special = true;
	}

	if (c->Flag.Occupy.Building && !saw_building) {
		return StaticCellClass::Blocked;
	}
	return special ? StaticCellClass::Special : StaticCellClass::Passable;
}

bool Is_FlowField_Eligible(
	MTFlowRequest const & req,
	unsigned int stride,
	RadarBounds const & radar,
	FlowClusterKey & out_key)
{
	FootClass const * const foot = req.Foot;
	if (foot == nullptr || req.PathOffset != 0 || req.Avoidance == AStarClass::AVOIDANCE_HARD) {
		return false;
	}
	MTNativeFootKind const kind = Classify_MT_Native_Foot(foot);
	if (kind != MTNativeFootKind::NativeUnit && kind != MTNativeFootKind::NativeFoot) {
		return false;
	}
	TechnoTypeClass const * const tclass = foot->TClass;
	if (tclass == nullptr || foot->House == nullptr) {
		return false;
	}
	if (tclass->Speed < 0 || tclass->Speed >= SPEED_COUNT || tclass->Speed == SPEED_WINGED) {
		return false;
	}
	if (tclass->MZone < 0 || tclass->MZone >= MZONE_COUNT || tclass->MZone == MZONE_FLYER || tclass->IsSubterranean) {
		return false;
	}
	if (tclass->IsTrain || foot->IsTethered || foot->ParasiteImUsing != nullptr
		|| foot->HasAnyLink() || foot->SlaveOwner != nullptr) {
		return false;
	}

	MissionType const mission = foot->Get_Mission();
	if (mission == MISSION_ENTER || mission == MISSION_EATEN || mission == MISSION_CAPTURE || mission == MISSION_SABOTAGE) {
		return false;
	}
	if (mission == MISSION_GUARD_AREA && foot->ArchiveTarget != nullptr) {
		return false;
	}

	bool const is_infantry = (kind == MTNativeFootKind::NativeFoot);
	if (is_infantry) {
		auto const * const inf = static_cast<InfantryClass const *>(foot);
		if (inf->Class == nullptr || inf->Class->JumpJet) {
			return false;
		}
		if ((inf->Class->IsEngineer || inf->Class->IsVehicleThief)
			&& ((foot->NavCom != nullptr && foot->NavCom->RTTI != RTTI_CELL)
				|| (inf->Class->IsEngineer && foot->TarCom != nullptr))) {
			return false;
		}
	} else {
		auto const * const unit = static_cast<UnitClass const *>(foot);
		if (unit->Class == nullptr || unit->Class->BalloonHover || unit->Class->IsSubterranean
			|| unit->Class->MovementRestrictedTo != LAND_NONE || unit->Class->Passive
			|| unit->Class->SmallVisceroid || unit->FollowingMe != nullptr) {
			return false;
		}
	}

	if (ScenarioInit || !foot->IsInPlayfield || foot->Is_Allowed_To_Leave_Map()) {
		return false;
	}
	if (foot->Threat_Avoidance_Value() > 0.00001) {
		return false;
	}
	if (foot->IsOnBridge || Chebyshev_Dist(req.Source, req.Dest) <= 6) {
		return false;
	}

	CellClass const * const src_ptr = Lookup_Flow_Cell(req.Source, stride);
	CellClass const * const dst_ptr = Lookup_Flow_Cell(req.Dest, stride);
	if (src_ptr == nullptr || dst_ptr == nullptr || !radar.Contains(src_ptr) || !radar.Contains(dst_ptr)) {
		return false;
	}
	if (src_ptr->IsUnderBridge || dst_ptr->IsUnderBridge || src_ptr->Tube >= 0 || dst_ptr->Tube >= 0) {
		return false;
	}

	int const src_zone = Map.Get_Cell_Zone(&req.Source, tclass->MZone, false);
	int const dst_zone = Map.Get_Cell_Zone(&req.Dest, tclass->MZone, false);
	if (src_zone < 0 || src_zone != dst_zone) {
		return false;
	}

	out_key.Speed = static_cast<std::uint8_t>(tclass->Speed);
	out_key.MZone = static_cast<std::uint8_t>(tclass->MZone);
	out_key.IsInfantry = static_cast<std::uint8_t>(is_infantry ? 1u : 0u);
	out_key.Reserved = 0u;
	out_key.DestZoneID = static_cast<std::uint16_t>(dst_zone);
	out_key.SectorX = static_cast<std::int16_t>(req.Dest.X >> 3);
	out_key.SectorY = static_cast<std::int16_t>(req.Dest.Y >> 3);
	return true;
}

struct FlowCellEntry {
	std::uint32_t Stamp{0};
	std::uint32_t CostFlags{0};
};

struct FlowHeapNode {
	std::uint32_t Cost{0};
	std::uint32_t NodeKey{0};
};

inline bool Heap_Less(FlowHeapNode const & a, FlowHeapNode const & b)
{
	return a.Cost != b.Cost ? a.Cost < b.Cost : a.NodeKey < b.NodeKey;
}

void Push_Flow_Heap(std::vector<FlowHeapNode> & heap, FlowHeapNode item)
{
	std::size_t idx = heap.size();
	heap.push_back(item);
	while (idx > 0) {
		std::size_t const parent = (idx - 1) >> 2;
		if (!Heap_Less(item, heap[parent])) break;
		heap[idx] = heap[parent];
		idx = parent;
	}
	heap[idx] = item;
}

FlowHeapNode Pop_Flow_Heap(std::vector<FlowHeapNode> & heap)
{
	FlowHeapNode const top = heap[0];
	FlowHeapNode const last = heap.back();
	heap.pop_back();
	std::size_t const n = heap.size();
	if (n > 0) {
		std::size_t idx = 0;
		for (;;) {
			std::size_t const first_child = (idx << 2) + 1;
			if (first_child >= n) break;
			std::size_t best = first_child;
			std::size_t const end_child = std::min(n, first_child + 4);
			for (std::size_t c = first_child + 1; c < end_child; ++c) {
				if (Heap_Less(heap[c], heap[best])) best = c;
			}
			if (!Heap_Less(heap[best], last)) break;
			heap[idx] = heap[best];
			idx = best;
		}
		heap[idx] = last;
	}
	return top;
}

struct TubeShortcut {
	Cell Enter{0, 0};
	Cell Exit{0, 0};
	int EnterDense{0};
	int ExitDense{0};
	std::uint32_t Cost{0};
};

struct FlowFieldGrid {
	struct StaticCellCacheEntry {
		std::uint32_t Stamp{0};
		std::uint16_t Penalty{0};
		std::uint8_t Class{0};
		std::uint8_t Pad{0};
	};

	unsigned int Stride{0};
	std::uint32_t Generation{0};
	std::vector<FlowCellEntry> Ground;
	std::vector<FlowCellEntry> Bridge;
	std::vector<StaticCellCacheEntry> StaticCache;
	std::vector<FlowHeapNode> Heap;
	std::vector<int> ScratchGoals;
	std::uint64_t NodesSettled{0};

	void Reset_Memory()
	{
		Stride = 0;
		Generation = 0;
		Ground.clear();
		Ground.shrink_to_fit();
		Bridge.clear();
		Bridge.shrink_to_fit();
		StaticCache.clear();
		StaticCache.shrink_to_fit();
		Heap.clear();
		Heap.shrink_to_fit();
		ScratchGoals.clear();
		ScratchGoals.shrink_to_fit();
		NodesSettled = 0;
	}

	void Begin_Build(unsigned int stride, bool prealloc_bridge)
	{
		std::size_t const total = static_cast<std::size_t>(stride) * static_cast<std::size_t>(stride);
		if (Stride != stride || Ground.size() != total) {
			Stride = stride;
			Generation = 1;
			Ground.assign(total, FlowCellEntry{});
			StaticCache.assign(total, StaticCellCacheEntry{});
			Bridge.clear();
		} else if (++Generation == 0) {
			std::memset(Ground.data(), 0, Ground.size() * sizeof(FlowCellEntry));
			std::memset(StaticCache.data(), 0, StaticCache.size() * sizeof(StaticCellCacheEntry));
			if (!Bridge.empty()) {
				std::memset(Bridge.data(), 0, Bridge.size() * sizeof(FlowCellEntry));
			}
			Generation = 1;
		}
		if (prealloc_bridge && Bridge.size() != total) {
			Bridge.assign(total, FlowCellEntry{});
		}
		Heap.clear();
		if (Heap.capacity() < 1024) {
			Heap.reserve(1024);
		}
		NodesSettled = 0;
	}

	StaticCellClass Classify_Cached(
		int dense_idx,
		CellClass const * c,
		RadarBounds const & radar,
		SpeedType speed,
		MZoneType mzone,
		bool is_infantry,
		std::uint32_t & out_penalty)
	{
		StaticCellCacheEntry & entry = StaticCache[static_cast<std::size_t>(dense_idx)];
		if (entry.Stamp == Generation) {
			out_penalty = entry.Penalty;
			return static_cast<StaticCellClass>(entry.Class);
		}

		StaticCellClass const cls = Classify_Static_Cell(c, radar, speed, mzone, is_infantry, out_penalty);
		entry.Stamp = Generation;
		entry.Class = static_cast<std::uint8_t>(cls);
		entry.Penalty = static_cast<std::uint16_t>(std::min(out_penalty, 65535u));
		return cls;
	}

	bool Try_Peek_Static_Cached(int dense_idx, StaticCellClass & out_cls, std::uint32_t & out_penalty) const
	{
		if (dense_idx < 0 || static_cast<std::size_t>(dense_idx) >= StaticCache.size()) return false;
		StaticCellCacheEntry const & entry = StaticCache[static_cast<std::size_t>(dense_idx)];
		if (entry.Stamp != Generation) return false;
		out_cls = static_cast<StaticCellClass>(entry.Class);
		out_penalty = entry.Penalty;
		return true;
	}

	void Ensure_Bridge()
	{
		std::size_t const total = static_cast<std::size_t>(Stride) * static_cast<std::size_t>(Stride);
		if (Bridge.size() != total) {
			Bridge.assign(total, FlowCellEntry{});
		}
	}

	FlowCellEntry & Mutable_Entry(int dense_idx, int layer)
	{
		if (layer != 0) Ensure_Bridge();
		auto & vec = (layer == 0) ? Ground : Bridge;
		FlowCellEntry & e = vec[static_cast<std::size_t>(dense_idx)];
		if (e.Stamp != Generation) {
			e.Stamp = Generation;
			e.CostFlags = FLOW_COST_INF;
		}
		return e;
	}

	FlowCellEntry const * Find_Entry(int dense_idx, int layer) const
	{
		auto const & vec = (layer == 0) ? Ground : Bridge;
		if (dense_idx < 0 || static_cast<std::size_t>(dense_idx) >= vec.size()) return nullptr;
		FlowCellEntry const & e = vec[static_cast<std::size_t>(dense_idx)];
		return e.Stamp == Generation ? &e : nullptr;
	}

	bool Is_Settled(int dense_idx, int layer) const
	{
		FlowCellEntry const * const e = Find_Entry(dense_idx, layer);
		return e != nullptr && (e->CostFlags & FLOW_FLAG_SETTLED) != 0;
	}

	std::uint32_t Cost_Of(int dense_idx, int layer) const
	{
		FlowCellEntry const * const e = Find_Entry(dense_idx, layer);
		return e != nullptr ? (e->CostFlags & FLOW_COST_MASK) : FLOW_COST_INF;
	}

	std::uint32_t Flags_Of(int dense_idx, int layer) const
	{
		FlowCellEntry const * const e = Find_Entry(dense_idx, layer);
		return e != nullptr ? (e->CostFlags & ~FLOW_COST_MASK) : 0u;
	}
};

struct FlowCluster {
	FlowClusterKey Key{};
	std::vector<int> Members;
};

struct FlowMemberWork {
	int ClusterIdx{0};
	int ReqIdx{0};
};

enum class FlowOutcome : std::uint8_t {
	None = 0,
	Solved = 1,
	FallbackSpecial = 2,
	FallbackLocal = 3,
};

struct MTFlowFieldState {
	std::mutex Mutex;
	std::array<FlowFieldGrid, FLOW_MAX_CLUSTERS_PER_BATCH> Slots;
	std::vector<FlowCluster> Clusters;
	std::vector<FlowMemberWork> ActiveMembers;
	std::vector<FlowOutcome> Outcomes;
	std::vector<TubeShortcut> TubesCache;

	std::atomic<std::uint64_t> StatClustersBuilt{0};
	std::atomic<std::uint64_t> StatRequestsSolved{0};
	std::atomic<std::uint64_t> StatFallbackSpecial{0};
	std::atomic<std::uint64_t> StatFallbackLocal{0};
	std::atomic<std::uint64_t> StatNodesSettled{0};
};

MTFlowFieldState & Flow_State()
{
	static MTFlowFieldState st;
	return st;
}

void Build_Reverse_Field(
	FlowFieldGrid & grid,
	FlowCluster const & cluster,
	MTFlowRequest const * reqs,
	unsigned int stride,
	RadarBounds const & radar,
	std::vector<TubeShortcut> const & tubes)
{
	bool const has_connections = Map.ZoneConnections.Count() > 0;
	grid.Begin_Build(stride, has_connections);
	SpeedType const speed = static_cast<SpeedType>(cluster.Key.Speed);
	MZoneType const mzone = static_cast<MZoneType>(cluster.Key.MZone);
	bool const is_infantry = cluster.Key.IsInfantry != 0;

	int remaining_sources = 0;
	for (int const req_idx : cluster.Members) {
		int const src_dense = Dense_Index(reqs[req_idx].Source, stride);
		FlowCellEntry & src_entry = grid.Mutable_Entry(src_dense, 0);
		if ((src_entry.CostFlags & FLOW_FLAG_IS_SOURCE) == 0) {
			src_entry.CostFlags |= FLOW_FLAG_IS_SOURCE;
			++remaining_sources;
		}
	}

	grid.ScratchGoals.clear();
	grid.ScratchGoals.reserve(cluster.Members.size());
	for (int const req_idx : cluster.Members) {
		grid.ScratchGoals.push_back(Dense_Index(reqs[req_idx].Dest, stride));
	}
	std::sort(grid.ScratchGoals.begin(), grid.ScratchGoals.end());
	grid.ScratchGoals.erase(
		std::unique(grid.ScratchGoals.begin(), grid.ScratchGoals.end()),
		grid.ScratchGoals.end());

	auto seed_goal_cell = [&](int dense_idx) {
		FlowCellEntry & e = grid.Mutable_Entry(dense_idx, 0);
		std::uint32_t const preserve = e.CostFlags & FLOW_FLAG_IS_SOURCE;
		if ((e.CostFlags & FLOW_COST_MASK) != 0u || (e.CostFlags & FLOW_FLAG_GOAL_SEED) == 0) {
			e.CostFlags = preserve | FLOW_FLAG_GOAL_SEED;
			Push_Flow_Heap(grid.Heap, FlowHeapNode{0u, static_cast<std::uint32_t>(dense_idx << 1)});
		}
	};

	for (int const goal_dense : grid.ScratchGoals) {
		Cell const goal_cell(
			static_cast<short>(goal_dense % static_cast<int>(stride)),
			static_cast<short>(goal_dense / static_cast<int>(stride)));
		CellClass const * const goal_ptr = Lookup_Flow_Cell(goal_cell, stride);
		if (goal_ptr == nullptr) continue;
		std::uint32_t dummy_pen = 0u;
		StaticCellClass const cls = grid.Classify_Cached(goal_dense, goal_ptr, radar, speed, mzone, is_infantry, dummy_pen);
		if (cls == StaticCellClass::Passable) {
			seed_goal_cell(goal_dense);
		} else if (cls == StaticCellClass::Blocked) {
			for (int f = FACING_FIRST; f < FACING_COUNT; ++f) {
				Cell const nb = Adjacent_Cell(goal_cell, static_cast<FacingType>(f));
				CellClass const * const nb_ptr = Lookup_Flow_Cell(nb, stride);
				if (nb_ptr == nullptr) continue;
				if (std::abs(static_cast<int>(nb_ptr->Height) - static_cast<int>(goal_ptr->Height)) > 1) continue;
				std::uint32_t nb_pen = 0u;
				int const nb_dense = Dense_Index(nb, stride);
				if (grid.Classify_Cached(nb_dense, nb_ptr, radar, speed, mzone, is_infantry, nb_pen) == StaticCellClass::Passable) {
					seed_goal_cell(nb_dense);
				}
			}
		} else {
			FlowCellEntry & e = grid.Mutable_Entry(goal_dense, 0);
			std::uint32_t const preserve = e.CostFlags & FLOW_FLAG_IS_SOURCE;
			e.CostFlags = preserve | FLOW_FLAG_GOAL_SEED | FLOW_FLAG_USES_SPECIAL;
			Push_Flow_Heap(grid.Heap, FlowHeapNode{0u, static_cast<std::uint32_t>(goal_dense << 1)});
		}
	}

	auto relax = [&](int u_dense, int u_layer, std::uint32_t new_cost, bool u_special) {
		if (new_cost >= FLOW_COST_INF) return;
		FlowCellEntry & u_entry = grid.Mutable_Entry(u_dense, u_layer);
		if ((u_entry.CostFlags & FLOW_FLAG_SETTLED) != 0) return;
		std::uint32_t const old_cost = u_entry.CostFlags & FLOW_COST_MASK;
		bool const old_special = (u_entry.CostFlags & FLOW_FLAG_USES_SPECIAL) != 0;
		if (new_cost < old_cost || (new_cost == old_cost && !u_special && old_special)) {
			std::uint32_t const keep_flags = u_entry.CostFlags & (FLOW_FLAG_IS_SOURCE | FLOW_FLAG_GOAL_SEED);
			u_entry.CostFlags = new_cost | keep_flags | (u_special ? FLOW_FLAG_USES_SPECIAL : 0u);
			std::uint32_t const key = (static_cast<std::uint32_t>(u_dense) << 1) | static_cast<std::uint32_t>(u_layer);
			Push_Flow_Heap(grid.Heap, FlowHeapNode{new_cost, key});
		}
	};

	std::uint32_t max_source_cost = 0u;
	int settled_count = 0;

	while (!grid.Heap.empty() && settled_count < FLOW_MAX_SETTLED_NODES) {
		FlowHeapNode const cur = Pop_Flow_Heap(grid.Heap);
		int const v_dense = static_cast<int>(cur.NodeKey >> 1);
		int const v_layer = static_cast<int>(cur.NodeKey & 1u);
		FlowCellEntry & v_entry = grid.Mutable_Entry(v_dense, v_layer);
		if ((v_entry.CostFlags & FLOW_FLAG_SETTLED) != 0) continue;
		std::uint32_t const d_v = v_entry.CostFlags & FLOW_COST_MASK;
		if (cur.Cost != d_v) continue;

		if (remaining_sources == 0 && d_v > max_source_cost + FLOW_FRONTIER_MARGIN) {
			break;
		}

		v_entry.CostFlags |= FLOW_FLAG_SETTLED;
		++settled_count;
		if (v_layer == 0 && (v_entry.CostFlags & FLOW_FLAG_IS_SOURCE) != 0) {
			--remaining_sources;
			if (d_v > max_source_cost) max_source_cost = d_v;
		}

		bool const v_special = (v_entry.CostFlags & FLOW_FLAG_USES_SPECIAL) != 0 || (v_layer != 0);
		Cell const v_cell(
			static_cast<short>(v_dense % static_cast<int>(stride)),
			static_cast<short>(v_dense / static_cast<int>(stride)));
		CellClass const * const v_ptr = Lookup_Flow_Cell(v_cell, stride);
		if (v_ptr == nullptr) continue;

		if (v_layer == 0) {
			int const vx = v_cell.X;
			int const vy = v_cell.Y;
			bool const can_enter_deck = !v_ptr->IsUnderBridge;
			for (int rev_dir = FACING_FIRST; rev_dir < FACING_COUNT; ++rev_dir) {
				int const ux = vx + AdjacentCell[rev_dir].X;
				int const uy = vy + AdjacentCell[rev_dir].Y;
				if (static_cast<unsigned>(ux) >= stride || static_cast<unsigned>(uy) >= stride
					|| ux >= MAP_CELL_W || uy >= MAP_CELL_H) continue;
				int const u_dense = ux + static_cast<int>(stride) * uy;
				FlowCellEntry const & u_cur = grid.Ground[static_cast<std::size_t>(u_dense)];
				bool const ground_settled = u_cur.Stamp == grid.Generation && (u_cur.CostFlags & FLOW_FLAG_SETTLED) != 0;
				if (ground_settled && (!can_enter_deck || !has_connections)) continue;

				int const map_index = ux + uy * MAP_CELL_W;
				if (map_index >= Map.Array.Length()) continue;
				CellClass const * const u_ptr = Map.Array[map_index];
				if (!u_ptr || u_ptr->CellID.X != ux || u_ptr->CellID.Y != uy) continue;
				std::uint32_t const edge_cost = (rev_dir & 1) ? FLOW_DIAGONAL_COST : FLOW_CARDINAL_COST;

				if (!ground_settled && Can_Reach_Ground_Forward(u_ptr, v_ptr)) {
					std::uint32_t u_pen = 0u;
					StaticCellClass const u_cls = grid.Classify_Cached(u_dense, u_ptr, radar, speed, mzone, is_infantry, u_pen);
					if (u_cls != StaticCellClass::Blocked) {
						bool const u_spec = v_special || (u_cls == StaticCellClass::Special);
						relax(u_dense, 0, d_v + edge_cost + u_pen, u_spec);
					}
				}

				if (can_enter_deck && u_ptr->IsUnderBridge && u_ptr->IsBridgeTraversable && radar.Contains(u_ptr)) {
					int const u_deck_h = static_cast<int>(u_ptr->Height) + BRIDGE_CELL_HEIGHT;
					if (std::abs(u_deck_h - static_cast<int>(v_ptr->Height)) <= 1) {
						relax(u_dense, 1, d_v + edge_cost, true);
					}
				}
			}

			for (TubeShortcut const & tube : tubes) {
				if (tube.ExitDense == v_dense) {
					relax(tube.EnterDense, 0, d_v + tube.Cost, true);
				}
			}
		} else {
			int const v_deck_h = static_cast<int>(v_ptr->Height) + BRIDGE_CELL_HEIGHT;
			for (int rev_dir = FACING_FIRST; rev_dir < FACING_COUNT; ++rev_dir) {
				Cell const u_cell = Adjacent_Cell(v_cell, static_cast<FacingType>(rev_dir));
				CellClass const * const u_ptr = Lookup_Flow_Cell(u_cell, stride);
				if (u_ptr == nullptr) continue;
				int const u_dense = Dense_Index(u_cell, stride);
				std::uint32_t const edge_cost = (rev_dir & 1) ? FLOW_DIAGONAL_COST : FLOW_CARDINAL_COST;

				if (u_ptr->IsUnderBridge && u_ptr->IsBridgeTraversable && radar.Contains(u_ptr)) {
					if (std::abs(static_cast<int>(u_ptr->Height) - static_cast<int>(v_ptr->Height)) <= 1) {
						relax(u_dense, 1, d_v + edge_cost, true);
					}
				} else if (!u_ptr->IsUnderBridge) {
					if (std::abs(static_cast<int>(u_ptr->Height) - v_deck_h) <= 1) {
						std::uint32_t u_pen = 0u;
						StaticCellClass const u_cls = grid.Classify_Cached(u_dense, u_ptr, radar, speed, mzone, is_infantry, u_pen);
						if (u_cls != StaticCellClass::Blocked) {
							relax(u_dense, 0, d_v + edge_cost + u_pen, true);
						}
					}
				}
			}
		}
	}

	grid.NodesSettled = static_cast<std::uint64_t>(settled_count);
}

inline bool In_Visited_Trace(Cell const & cell, Cell const * trace, int count)
{
	for (int i = 0; i < count; ++i) {
		if (trace[i] == cell) return true;
	}
	return false;
}

struct LocalHeapNode {
	std::uint32_t F{0};
	std::uint32_t G{0};
	std::uint32_t Seq{0};
	std::uint16_t Idx{0};
	std::uint8_t Special{0};
};

inline bool Local_Heap_Less(LocalHeapNode const & a, LocalHeapNode const & b)
{
	if (a.F != b.F) return a.F < b.F;
	if (a.G != b.G) return a.G < b.G;
	if (a.Special != b.Special) return a.Special < b.Special;
	return a.Seq < b.Seq;
}

void Push_Local_Heap(LocalHeapNode * heap, int & count, LocalHeapNode item)
{
	int idx = count++;
	while (idx > 0) {
		int const parent = (idx - 1) >> 1;
		if (!Local_Heap_Less(item, heap[parent])) break;
		heap[idx] = heap[parent];
		idx = parent;
	}
	heap[idx] = item;
}

LocalHeapNode Pop_Local_Heap(LocalHeapNode * heap, int & count)
{
	LocalHeapNode const top = heap[0];
	LocalHeapNode const last = heap[--count];
	if (count > 0) {
		int idx = 0;
		for (;;) {
			int const left = (idx << 1) + 1;
			if (left >= count) break;
			int best = left;
			if (left + 1 < count && Local_Heap_Less(heap[left + 1], heap[left])) {
				best = left + 1;
			}
			if (!Local_Heap_Less(heap[best], last)) break;
			heap[idx] = heap[best];
			idx = best;
		}
		heap[idx] = last;
	}
	return top;
}

// Stack-local pure-integer 8-direction A* for terminal exact destination arrival.
bool Run_Local_AStar(
	FlowFieldGrid const & grid,
	FootClass * foot,
	Cell const & start,
	Cell const & dest,
	AStarClass::ObstacleAvoidanceType avoidance,
	unsigned int stride,
	RadarBounds const & radar,
	SpeedType speed,
	MZoneType mzone,
	bool is_infantry,
	int max_steps,
	Cell const * visited_trace,
	int trace_prefix_len,
	FacingType * out_moves,
	unsigned int * out_heights,
	int & out_len,
	bool & out_used_special)
{
	out_len = 0;
	out_used_special = false;
	if (max_steps <= 0) return false;

	int const min_x = ((start.X + dest.X) / 2) - (FLOW_LOCAL_BOX / 2);
	int const min_y = ((start.Y + dest.Y) / 2) - (FLOW_LOCAL_BOX / 2);
	auto in_box = [&](Cell const & c) {
		return c.X >= min_x && c.X < min_x + FLOW_LOCAL_BOX
			&& c.Y >= min_y && c.Y < min_y + FLOW_LOCAL_BOX;
	};
	if (!in_box(start) || !in_box(dest)) return false;

	auto to_local = [&](Cell const & c) -> std::uint16_t {
		return static_cast<std::uint16_t>((c.Y - min_y) * FLOW_LOCAL_BOX + (c.X - min_x));
	};
	auto to_cell = [&](std::uint16_t idx) -> Cell {
		return Cell(
			static_cast<short>(min_x + (idx % FLOW_LOCAL_BOX)),
			static_cast<short>(min_y + (idx / FLOW_LOCAL_BOX)));
	};

	constexpr int FLOW_LOCAL_STATES = FLOW_LOCAL_NODES * 2;
	std::uint32_t g_cost[FLOW_LOCAL_STATES];
	std::uint8_t state[FLOW_LOCAL_STATES];
	std::uint8_t uses_special[FLOW_LOCAL_STATES];
	std::uint8_t stop_before[FLOW_LOCAL_STATES];
	std::uint16_t parent[FLOW_LOCAL_STATES];
	std::uint8_t parent_dir[FLOW_LOCAL_STATES];
	LocalHeapNode heap[FLOW_LOCAL_STATES * 2];

	std::fill(std::begin(g_cost), std::end(g_cost), 0xFFFFFFFFu);
	std::memset(state, 0, sizeof(state));
	std::memset(uses_special, 0, sizeof(uses_special));
	std::memset(stop_before, 0, sizeof(stop_before));

	auto classify = [&](Cell const & cell, CellClass const * ptr, std::uint32_t & pen) {
		StaticCellClass cls;
		if (grid.Try_Peek_Static_Cached(Dense_Index(cell, stride), cls, pen)) return cls;
		return Classify_Static_Cell(ptr, radar, speed, mzone, is_infantry, pen);
	};

	CellClass const * const start_ptr = Lookup_Flow_Cell(start, stride);
	if (start_ptr == nullptr) return false;
	std::uint32_t start_pen = 0u;
	if (classify(start, start_ptr, start_pen) == StaticCellClass::Special) {
		out_used_special = true;
		return false;
	}

	bool const is_passive = (foot->RTTI == RTTI_UNIT && static_cast<UnitClass const *>(foot)->Class->Passive);
	std::uint16_t const start_local = to_local(start);
	std::uint16_t const dest_local = to_local(dest);
	std::uint16_t const start_node = static_cast<std::uint16_t>(start_local << 1);
	std::uint16_t const dest_node = static_cast<std::uint16_t>(dest_local << 1);
	g_cost[start_node] = 0u;
	state[start_node] = 1u;
	parent[start_node] = start_node;
	parent_dir[start_node] = static_cast<std::uint8_t>(FACING_NONE);

	int heap_count = 0;
	std::uint32_t push_seq = 0;
	std::uint32_t const h0 = Chebyshev_Heuristic(start, dest);
	Push_Local_Heap(heap, heap_count, LocalHeapNode{h0, 0u, push_seq++, start_node, 0u});

	auto relax_local = [&](std::uint16_t u_node, std::uint16_t v_node, Cell const & v_cell,
		std::uint32_t step_cost, FacingType dir, bool next_special, bool stop_adj) {
		if (state[v_node] == 2u) return;
		std::uint32_t const tentative_g = g_cost[u_node] + step_cost;
		bool const better = tentative_g < g_cost[v_node]
			|| (tentative_g == g_cost[v_node] && !next_special && uses_special[v_node] != 0);
		if (better && heap_count < static_cast<int>(ARRAY_SIZE(heap))) {
			std::uint8_t const spec_flag = static_cast<std::uint8_t>(next_special ? 1u : 0u);
			g_cost[v_node] = tentative_g;
			state[v_node] = 1u;
			uses_special[v_node] = spec_flag;
			stop_before[v_node] = static_cast<std::uint8_t>(stop_adj ? 1u : 0u);
			parent[v_node] = u_node;
			parent_dir[v_node] = static_cast<std::uint8_t>(dir);
			std::uint32_t const h = Chebyshev_Heuristic(v_cell, dest);
			Push_Local_Heap(heap, heap_count, LocalHeapNode{tentative_g + h, tentative_g, push_seq++, v_node, spec_flag});
		}
	};

	int pops = 0;
	int goal_node = -1;

	while (heap_count > 0) {
		LocalHeapNode const top = Pop_Local_Heap(heap, heap_count);
		std::uint16_t const u_node = top.Idx;
		if (state[u_node] == 2u) continue;
		state[u_node] = 2u;

		if (u_node == dest_node) {
			goal_node = static_cast<int>(u_node);
			break;
		}
		if (++pops > FLOW_LOCAL_POP_CAP) {
			return false;
		}

		std::uint16_t const u_local = static_cast<std::uint16_t>(u_node >> 1);
		int const u_layer = static_cast<int>(u_node & 1u);
		Cell const u_cell = to_cell(u_local);
		CellClass const * const u_ptr = Lookup_Flow_Cell(u_cell, stride);
		if (u_ptr == nullptr) continue;
		bool const u_special = uses_special[u_node] != 0 || u_layer != 0;

		if (u_layer == 0) {
			for (int oi = 0; oi < FACING_COUNT; ++oi) {
				FacingType const f = kCanonicalFacingOrder[oi];
				Cell const nb = Adjacent_Cell(u_cell, f);
				if (!in_box(nb) || In_Visited_Trace(nb, visited_trace, trace_prefix_len)) continue;
				std::uint16_t const nb_local = to_local(nb);
				CellClass const * const nb_ptr = Lookup_Flow_Cell(nb, stride);
				if (nb_ptr == nullptr) continue;
				std::uint32_t const base_step = (f & 1) ? FLOW_DIAGONAL_COST : FLOW_CARDINAL_COST;

				if (!u_ptr->IsUnderBridge && nb_ptr->IsUnderBridge && nb_ptr->IsBridgeTraversable && radar.Contains(nb_ptr)) {
					int const nb_deck_h = static_cast<int>(nb_ptr->Height) + BRIDGE_CELL_HEIGHT;
					if (std::abs(static_cast<int>(u_ptr->Height) - nb_deck_h) <= 1) {
						relax_local(u_node, static_cast<std::uint16_t>((nb_local << 1) | 1u), nb, base_step, f, true, false);
					}
				}

				std::uint16_t const nb_node = static_cast<std::uint16_t>(nb_local << 1);
				if (state[nb_node] == 2u) continue;

				std::uint32_t nb_pen = 0u;
				StaticCellClass const nb_cls = classify(nb, nb_ptr, nb_pen);
				if (nb_cls == StaticCellClass::Special) {
					if (!nb_ptr->IsUnderBridge && !Can_Reach_Ground_Forward(u_ptr, nb_ptr)) continue;
					relax_local(u_node, nb_node, nb, base_step + nb_pen, f, true, false);
				} else if (nb_cls == StaticCellClass::Blocked) {
					if (nb_node == dest_node && !is_passive
						&& std::abs(static_cast<int>(u_ptr->Height) - static_cast<int>(nb_ptr->Height)) <= 1) {
						if (!MT_Has_Safe_Native_Occupiers(*nb_ptr)) {
							relax_local(u_node, nb_node, nb, base_step, f, true, true);
						} else if (foot->Can_Enter_Cell(nb_ptr, f, u_ptr->Height, u_ptr, false) == MOVE_NO) {
							relax_local(u_node, nb_node, nb, base_step, f, u_special, true);
						}
					}
				} else if (!MT_Has_Safe_Native_Occupiers(*nb_ptr)) {
					if (Can_Reach_Ground_Forward(u_ptr, nb_ptr)) {
						relax_local(u_node, nb_node, nb, base_step, f, true, false);
					}
				} else {
					if (!Can_Reach_Ground_Forward(u_ptr, nb_ptr)) {
						if (nb_node == dest_node && !is_passive
							&& std::abs(static_cast<int>(u_ptr->Height) - static_cast<int>(nb_ptr->Height)) <= 1
							&& foot->Can_Enter_Cell(nb_ptr, f, u_ptr->Height, u_ptr, false) == MOVE_NO) {
							relax_local(u_node, nb_node, nb, base_step, f, u_special, true);
						}
						continue;
					}
					MoveType const mv = foot->Can_Enter_Cell(nb_ptr, f, u_ptr->Height, u_ptr, false);
					if (!Is_Admissible_Move_Type(mv)) {
						if (nb_node == dest_node && mv == MOVE_NO && !is_passive
							&& std::abs(static_cast<int>(u_ptr->Height) - static_cast<int>(nb_ptr->Height)) <= 1) {
							relax_local(u_node, nb_node, nb, base_step, f, u_special, true);
						}
						continue;
					}
					std::uint32_t dyn_pen = 0u;
					if (mv == MOVE_MOVING_BLOCK) {
						dyn_pen = (avoidance == AStarClass::AVOIDANCE_SOFT) ? 350u : 80u;
					} else if (mv == MOVE_TEMP) {
						dyn_pen = 400u;
					}
					relax_local(u_node, nb_node, nb, base_step + dyn_pen, f, u_special, false);
				}
			}

			if (u_ptr->Tube >= 0) {
				TubeClass const * const tube = u_ptr->Get_Tunnel();
				if (tube != nullptr && tube->Enter == u_cell && tube->Exit != u_cell
					&& in_box(tube->Exit) && !In_Visited_Trace(tube->Exit, visited_trace, trace_prefix_len)
					&& Lookup_Flow_Cell(tube->Exit, stride) != nullptr) {
					std::uint16_t const exit_node = static_cast<std::uint16_t>(to_local(tube->Exit) << 1);
					std::uint32_t const tube_cost = static_cast<std::uint32_t>(Chebyshev_Dist(u_cell, tube->Exit)) * 100u;
					relax_local(u_node, exit_node, tube->Exit, tube_cost, FACING_COUNT, true, false);
				}
			}
		} else {
			int const u_deck_h = static_cast<int>(u_ptr->Height) + BRIDGE_CELL_HEIGHT;
			for (int oi = 0; oi < FACING_COUNT; ++oi) {
				FacingType const f = kCanonicalFacingOrder[oi];
				Cell const nb = Adjacent_Cell(u_cell, f);
				if (!in_box(nb) || In_Visited_Trace(nb, visited_trace, trace_prefix_len)) continue;
				std::uint16_t const nb_local = to_local(nb);
				CellClass const * const nb_ptr = Lookup_Flow_Cell(nb, stride);
				if (nb_ptr == nullptr) continue;
				std::uint32_t const base_step = (f & 1) ? FLOW_DIAGONAL_COST : FLOW_CARDINAL_COST;

				if (nb_ptr->IsUnderBridge && nb_ptr->IsBridgeTraversable && radar.Contains(nb_ptr)) {
					if (std::abs(static_cast<int>(u_ptr->Height) - static_cast<int>(nb_ptr->Height)) <= 1) {
						relax_local(u_node, static_cast<std::uint16_t>((nb_local << 1) | 1u), nb, base_step, f, true, false);
					}
				} else if (!nb_ptr->IsUnderBridge && std::abs(u_deck_h - static_cast<int>(nb_ptr->Height)) <= 1) {
					std::uint32_t nb_pen = 0u;
					StaticCellClass const nb_cls = classify(nb, nb_ptr, nb_pen);
					if (nb_cls != StaticCellClass::Blocked) {
						relax_local(u_node, static_cast<std::uint16_t>(nb_local << 1), nb, base_step + nb_pen, f, true, false);
					}
				}
			}
		}
	}

	if (goal_node < 0) return false;
	std::uint16_t final_node = static_cast<std::uint16_t>(goal_node);
	if (uses_special[final_node] != 0) {
		out_used_special = true;
		return false;
	}
	if (stop_before[final_node] != 0) {
		final_node = parent[final_node];
	}
	if (final_node == start_node) {
		return trace_prefix_len > 0;
	}

	FacingType rev_moves[FLOW_LOCAL_NODES];
	unsigned int rev_heights[FLOW_LOCAL_NODES];
	int rev_len = 0;
	std::uint16_t cur_idx = final_node;
	while (cur_idx != start_node && rev_len < FLOW_LOCAL_NODES) {
		std::uint16_t const par_idx = parent[cur_idx];
		Cell const par_cell = to_cell(static_cast<std::uint16_t>(par_idx >> 1));
		CellClass const * const par_ptr = Lookup_Flow_Cell(par_cell, stride);
		if (par_ptr == nullptr) return false;
		rev_moves[rev_len] = static_cast<FacingType>(parent_dir[cur_idx]);
		rev_heights[rev_len] = static_cast<unsigned int>(par_ptr->Height);
		++rev_len;
		cur_idx = par_idx;
	}
	if (cur_idx != start_node || rev_len <= 0) return false;

	int const emit = std::min(rev_len, max_steps);
	for (int i = 0; i < emit; ++i) {
		out_moves[i] = rev_moves[rev_len - 1 - i];
		out_heights[i] = rev_heights[rev_len - 1 - i];
	}
	out_len = emit;
	return true;
}

FlowOutcome Extract_Flow_Path(
	FlowFieldGrid const & grid,
	MTFlowRequest & req,
	unsigned int stride,
	RadarBounds const & radar)
{
	int const src_dense = Dense_Index(req.Source, stride);
	if (!grid.Is_Settled(src_dense, 0) || (grid.Flags_Of(src_dense, 0) & FLOW_FLAG_USES_SPECIAL) != 0) {
		return FlowOutcome::FallbackSpecial;
	}
	SpeedType const speed = req.Foot->TClass->Speed;
	MZoneType const mzone = req.Foot->TClass->MZone;
	bool const is_infantry = Classify_MT_Native_Foot(req.Foot) == MTNativeFootKind::NativeFoot;

	Cell visited_trace[CONQUER_PATH_MAX];
	visited_trace[0] = req.Source;
	int steps = 0;
	int sidestep_budget = 2;
	Cell cur = req.Source;
	std::uint32_t acc_cost = 0u;

	while (steps < FLOW_MAX_STEPS) {
		if (cur == req.Dest) {
			break;
		}
		int const cur_dense = Dense_Index(cur, stride);
		if (Chebyshev_Dist(cur, req.Dest) <= 6 || (grid.Flags_Of(cur_dense, 0) & FLOW_FLAG_GOAL_SEED) != 0) {
			FacingType tail_moves[CONQUER_PATH_MAX];
			unsigned int tail_heights[CONQUER_PATH_MAX];
			int tail_len = 0;
			bool used_special = false;
			if (!Run_Local_AStar(
				grid,
				req.Foot,
				cur,
				req.Dest,
				req.Avoidance,
				stride,
				radar,
				speed,
				mzone,
				is_infantry,
				FLOW_MAX_STEPS - steps,
				visited_trace,
				steps,
				tail_moves,
				tail_heights,
				tail_len,
				used_special)) {
				if (used_special) return FlowOutcome::FallbackSpecial;
				if (steps >= 3) break;
				return FlowOutcome::FallbackLocal;
			}
			for (int t = 0; t < tail_len && steps < FLOW_MAX_STEPS; ++t) {
				req.Moves[steps] = tail_moves[t];
				req.Heights[steps] = tail_heights[t];
				acc_cost += (tail_moves[t] & 1) ? FLOW_DIAGONAL_COST : FLOW_CARDINAL_COST;
				++steps;
			}
			break;
		}

		CellClass const * const cur_ptr = Lookup_Flow_Cell(cur, stride);
		if (cur_ptr == nullptr) return FlowOutcome::FallbackLocal;
		std::uint32_t const cur_cost = grid.Cost_Of(cur_dense, 0);

		bool found_best = false;
		FacingType best_dir = FACING_NONE;
		Cell best_nb{0, 0};
		MoveType best_mv = MOVE_NO;
		bool best_sidestep = false;
		std::uint32_t best_score = 0xFFFFFFFFu;
		std::uint32_t best_nb_cost = 0xFFFFFFFFu;
		int best_prio = 99;

		FacingType const cur_facing = req.Foot->PrimaryFacing.Current().As_Dir8();
		FacingType const reverse_facing = (steps == 0 && cur_facing >= FACING_FIRST && cur_facing < FACING_COUNT)
			? Facing_Sub(cur_facing, FACING_180)
			: FACING_NONE;

		for (int fi = FACING_FIRST; fi < FACING_COUNT; ++fi) {
			FacingType const f = static_cast<FacingType>(fi);
			Cell const nb = Adjacent_Cell(cur, f);
			if (In_Visited_Trace(nb, visited_trace, steps + 1)) continue;
			CellClass const * const nb_ptr = Lookup_Flow_Cell(nb, stride);
			if (nb_ptr == nullptr || nb_ptr->IsUnderBridge != 0 || nb_ptr->Tube >= 0) continue;

			int const nb_dense = Dense_Index(nb, stride);
			if (!grid.Is_Settled(nb_dense, 0) || (grid.Flags_Of(nb_dense, 0) & FLOW_FLAG_USES_SPECIAL) != 0) continue;
			if (!Can_Reach_Ground_Forward(cur_ptr, nb_ptr)) continue;

			std::uint32_t const nb_cost = grid.Cost_Of(nb_dense, 0);
			MoveType mv = MOVE_OK;
			std::uint32_t dyn_penalty = 0u;
			if (steps < 3) {
				if (!MT_Has_Safe_Native_Occupiers(*nb_ptr)) {
					return FlowOutcome::FallbackLocal;
				}
				mv = req.Foot->Can_Enter_Cell(nb_ptr, f, cur_ptr->Height, cur_ptr, false);
				if (!Is_Admissible_Move_Type(mv)) continue;
				if (mv == MOVE_MOVING_BLOCK) {
					dyn_penalty = (req.Avoidance == AStarClass::AVOIDANCE_SOFT) ? 350u : 80u;
				} else if (mv == MOVE_TEMP) {
					dyn_penalty = 450u;
				}
				if (steps == 0 && req.Avoidance == AStarClass::AVOIDANCE_SOFT && f == reverse_facing) {
					dyn_penalty += 150u;
				}
			} else if (nb_ptr->OccupierPtr != nullptr || nb_ptr->Flag.Composite != 0) {
				// Occupied cells beyond the dynamic window still require an enterable edge.
				if (!MT_Has_Safe_Native_Occupiers(*nb_ptr)) continue;
				mv = req.Foot->Can_Enter_Cell(nb_ptr, f, cur_ptr->Height, cur_ptr, false);
				if (!Is_Admissible_Move_Type(mv)) continue;
			}

			bool admissible = false;
			bool is_sidestep = false;
			std::uint32_t score = 0u;
			if (nb_cost < cur_cost) {
				admissible = true;
				if (steps < 2 && mv == MOVE_OK && nb_cost > 0u) {
					bool has_forward_exit = false;
					for (int wfi = FACING_FIRST; wfi < FACING_COUNT; ++wfi) {
						FacingType const wf = static_cast<FacingType>(wfi);
						Cell const w = Adjacent_Cell(nb, wf);
						if (In_Visited_Trace(w, visited_trace, steps + 1)) continue;
						CellClass const * const w_ptr = Lookup_Flow_Cell(w, stride);
						if (w_ptr == nullptr || w_ptr->IsUnderBridge != 0 || w_ptr->Tube >= 0) continue;
						int const w_dense = Dense_Index(w, stride);
						if (!grid.Is_Settled(w_dense, 0) || (grid.Flags_Of(w_dense, 0) & FLOW_FLAG_USES_SPECIAL) != 0) continue;
						if (grid.Cost_Of(w_dense, 0) >= nb_cost) continue;
						if (!Can_Reach_Ground_Forward(nb_ptr, w_ptr)) continue;
						if (!MT_Has_Safe_Native_Occupiers(*w_ptr)) return FlowOutcome::FallbackLocal;
						MoveType const w_mv = req.Foot->Can_Enter_Cell(w_ptr, wf, nb_ptr->Height, nb_ptr, false);
						if (Is_Lookahead_Clear_Move_Type(w_mv)) {
							has_forward_exit = true;
							break;
						}
					}
					if (!has_forward_exit) {
						dyn_penalty += 300u;
					}
				}
				score = nb_cost + dyn_penalty;
			} else if (steps < 3 && sidestep_budget > 0 && mv == MOVE_OK && nb_cost == cur_cost
				&& !(steps == 0 && f == reverse_facing)) {
				bool has_lookahead = false;
				for (int wfi = FACING_FIRST; wfi < FACING_COUNT; ++wfi) {
					FacingType const wf = static_cast<FacingType>(wfi);
					Cell const w = Adjacent_Cell(nb, wf);
					if (In_Visited_Trace(w, visited_trace, steps + 1)) continue;
					CellClass const * const w_ptr = Lookup_Flow_Cell(w, stride);
					if (w_ptr == nullptr || w_ptr->IsUnderBridge != 0 || w_ptr->Tube >= 0) continue;
					int const w_dense = Dense_Index(w, stride);
					if (!grid.Is_Settled(w_dense, 0) || (grid.Flags_Of(w_dense, 0) & FLOW_FLAG_USES_SPECIAL) != 0) continue;
					if (grid.Cost_Of(w_dense, 0) >= cur_cost) continue;
					if (!Can_Reach_Ground_Forward(nb_ptr, w_ptr)) continue;
					if (!MT_Has_Safe_Native_Occupiers(*w_ptr)) return FlowOutcome::FallbackLocal;
					MoveType const w_mv = req.Foot->Can_Enter_Cell(w_ptr, wf, nb_ptr->Height, nb_ptr, false);
					if (Is_Lookahead_Clear_Move_Type(w_mv)) {
						has_lookahead = true;
						break;
					}
				}
				if (has_lookahead) {
					admissible = true;
					is_sidestep = true;
					score = nb_cost + 200u;
				}
			}

			if (!admissible) continue;
			int const prio = kDirPriorityByFacing[fi];
			if (!found_best || score < best_score
				|| (score == best_score && (nb_cost < best_nb_cost || (nb_cost == best_nb_cost && prio < best_prio)))) {
				found_best = true;
				best_dir = f;
				best_nb = nb;
				best_mv = mv;
				best_sidestep = is_sidestep;
				best_score = score;
				best_nb_cost = nb_cost;
				best_prio = prio;
			}
		}

		if (!found_best) {
			// Past the dynamic window, end the prefix before a cell that cannot be entered.
			if (steps >= 3) break;
			return FlowOutcome::FallbackLocal;
		}
		if (steps == 0 && req.Avoidance == AStarClass::AVOIDANCE_SOFT && best_mv != MOVE_OK) {
			return FlowOutcome::FallbackLocal;
		}

		req.Moves[steps] = best_dir;
		req.Heights[steps] = static_cast<unsigned int>(cur_ptr->Height);
		if (best_sidestep) --sidestep_budget;
		acc_cost += (best_dir & 1) ? FLOW_DIAGONAL_COST : FLOW_CARDINAL_COST;
		cur = best_nb;
		++steps;
		visited_trace[steps] = cur;
	}

	if (steps <= 0) {
		return FlowOutcome::FallbackLocal;
	}

	req.Moves[steps] = FACING_NONE;
	req.Heights[steps] = 0u;
	req.OutPath = {};
	req.OutPath.Start = req.Source;
	req.OutPath.Cost = static_cast<int>(std::max<std::uint32_t>(1u, (acc_cost + 99u) / 100u));
	req.OutPath.Length = steps + 1;
	req.OutPath.Command = req.Moves;
	req.OutPath.Height = req.Heights;
	req.Solved = true;
	return FlowOutcome::Solved;
}

} // namespace

void MTFlowField::Solve_Batch(MTFlowRequest * reqs, int count)
{
	if (reqs == nullptr || count <= 0) return;
	for (int i = 0; i < count; ++i) {
		reqs[i].Solved = false;
	}
	unsigned int const stride = MapCellStride;
	if ((count < FLOW_MIN_CLUSTER_SIZE && !MTStageProf::Enabled())
		|| stride == 0 || Map.CellZones == nullptr || Map.CellZoneCount <= 0
		|| MTRuntime::In_Parallel_Region()) {
		return;
	}

	MTFlowFieldState & st = Flow_State();
	std::lock_guard<std::mutex> lock(st.Mutex);

	RadarBounds const radar = RadarBounds::Capture();
	struct KeyedReq {
		FlowClusterKey Key;
		int ReqIdx;
	};
	std::vector<KeyedReq> eligible;
	eligible.reserve(static_cast<std::size_t>(count));
	for (int i = 0; i < count; ++i) {
		FlowClusterKey key;
		if (Is_FlowField_Eligible(reqs[i], stride, radar, key)) {
			eligible.push_back({key, i});
		} else if (MTStageProf::Enabled()) {
			MTStageProf::Add_Counter(reqs[i].Avoidance == AStarClass::AVOIDANCE_HARD
				? MTProfCounter::FlowEligHardAvoid : MTProfCounter::FlowEligOther);
		}
	}
	if (static_cast<int>(eligible.size()) < FLOW_MIN_CLUSTER_SIZE) {
		MTStageProf::Add_Counter(MTProfCounter::FlowFallbackNoCluster, eligible.size());
		return;
	}

	std::sort(eligible.begin(), eligible.end(), [](KeyedReq const & a, KeyedReq const & b) {
		if (!(a.Key == b.Key)) return a.Key < b.Key;
		return a.ReqIdx < b.ReqIdx;
	});

	st.Clusters.clear();
	for (std::size_t i = 0; i < eligible.size();) {
		std::size_t j = i + 1;
		while (j < eligible.size() && eligible[j].Key == eligible[i].Key) {
			++j;
		}
		if (static_cast<int>(j - i) >= FLOW_MIN_CLUSTER_SIZE) {
			FlowCluster & cl = st.Clusters.emplace_back();
			cl.Key = eligible[i].Key;
			cl.Members.reserve(j - i);
			for (std::size_t k = i; k < j; ++k) {
				cl.Members.push_back(eligible[k].ReqIdx);
			}
		}
		i = j;
	}
	if (st.Clusters.empty()) {
		MTStageProf::Add_Counter(MTProfCounter::FlowFallbackNoCluster, eligible.size());
		return;
	}

	std::sort(st.Clusters.begin(), st.Clusters.end(), [](FlowCluster const & a, FlowCluster const & b) {
		if (a.Members.size() != b.Members.size()) return a.Members.size() > b.Members.size();
		return a.Key < b.Key;
	});
	if (static_cast<int>(st.Clusters.size()) > FLOW_MAX_CLUSTERS_PER_BATCH) {
		st.Clusters.resize(FLOW_MAX_CLUSTERS_PER_BATCH);
	}

	st.TubesCache.clear();
	for (int ti = 0; ti < Tubes.Count(); ++ti) {
		TubeClass const * const tube = Tubes[ti];
		if (tube == nullptr) continue;
		Cell const enter = tube->Enter;
		Cell const exit = tube->Exit;
		if (enter == exit || !Is_Flow_Search_Cell(enter, stride) || !Is_Flow_Search_Cell(exit, stride)) continue;
		std::uint32_t const cost = static_cast<std::uint32_t>(Chebyshev_Dist(enter, exit)) * 100u;
		st.TubesCache.push_back({enter, exit, Dense_Index(enter, stride), Dense_Index(exit, stride), cost});
	}

	int const num_clusters = static_cast<int>(st.Clusters.size());
	FlowFPState const caller_fp = FlowFPState::Capture();
	// Inline dispatch keeps worker region semantics so single-worker results match multi-worker results.
	bool const parallel = MTRuntime::Worker_Count() > 1 && MTRuntime::Pathfinding_Enabled();
	{
		MTStageProf::ScopedStage const prof_build(MTProfStage::Flow_BuildReverse);
		MTRuntime::Parallel_For(num_clusters, parallel ? 1 : num_clusters, [&](int begin, int end, int) {
			FlowFloatScope fp_scope(caller_fp);
			for (int c = begin; c < end; ++c) {
				Build_Reverse_Field(st.Slots[static_cast<std::size_t>(c)], st.Clusters[static_cast<std::size_t>(c)], reqs, stride, radar, st.TubesCache);
			}
		});
	}

	st.ActiveMembers.clear();
	for (int c = 0; c < num_clusters; ++c) {
		for (int const req_idx : st.Clusters[static_cast<std::size_t>(c)].Members) {
			st.ActiveMembers.push_back({c, req_idx});
		}
	}

	int const num_members = static_cast<int>(st.ActiveMembers.size());
	st.Outcomes.assign(static_cast<std::size_t>(num_members), FlowOutcome::None);

	{
		MTStageProf::ScopedStage const prof_trace(MTProfStage::Flow_TracePaths);
		MTRuntime::Parallel_For(num_members, parallel ? 2 : std::max(1, num_members), [&](int begin, int end, int) {
			FlowFloatScope fp_scope(caller_fp);
			for (int m = begin; m < end; ++m) {
				FlowMemberWork const work = st.ActiveMembers[static_cast<std::size_t>(m)];
				st.Outcomes[static_cast<std::size_t>(m)] =
					Extract_Flow_Path(st.Slots[static_cast<std::size_t>(work.ClusterIdx)], reqs[work.ReqIdx], stride, radar);
			}
		});
	}

	std::uint64_t total_settled = 0;
	for (int c = 0; c < num_clusters; ++c) {
		total_settled += st.Slots[static_cast<std::size_t>(c)].NodesSettled;
	}
	std::uint64_t solved = 0;
	std::uint64_t fb_special = 0;
	std::uint64_t fb_local = 0;
	for (FlowOutcome const outcome : st.Outcomes) {
		if (outcome == FlowOutcome::Solved) {
			++solved;
		} else if (outcome == FlowOutcome::FallbackSpecial) {
			++fb_special;
		} else if (outcome == FlowOutcome::FallbackLocal) {
			++fb_local;
		}
	}

	if (MTStageProf::Enabled()) {
		MTStageProf::Add_Counter(MTProfCounter::FlowClusters, num_clusters);
		MTStageProf::Add_Counter(MTProfCounter::FlowFallbackNoCluster, eligible.size() - st.ActiveMembers.size());
		MTStageProf::Add_Counter(MTProfCounter::FlowFallbackSpecial, fb_special);
		MTStageProf::Add_Counter(MTProfCounter::FlowFallbackLocal, fb_local);
	}
	st.StatClustersBuilt.fetch_add(static_cast<std::uint64_t>(num_clusters), std::memory_order_relaxed);
	st.StatNodesSettled.fetch_add(total_settled, std::memory_order_relaxed);
	st.StatRequestsSolved.fetch_add(solved, std::memory_order_relaxed);
	st.StatFallbackSpecial.fetch_add(fb_special, std::memory_order_relaxed);
	st.StatFallbackLocal.fetch_add(fb_local, std::memory_order_relaxed);
}

void MTFlowField::Notify_Map_Reset(void)
{
	MTFlowFieldState & st = Flow_State();
	std::lock_guard<std::mutex> lock(st.Mutex);
	for (auto & slot : st.Slots) {
		slot.Stride = 0;
		slot.Generation = 0;
	}
}

void MTFlowField::Notify_Map_Replaced(void)
{
	Notify_Map_Reset();
}

void MTFlowField::Shutdown(void)
{
	MTFlowFieldState & st = Flow_State();
	std::lock_guard<std::mutex> lock(st.Mutex);
	for (auto & slot : st.Slots) {
		slot.Reset_Memory();
	}
	st.Clusters.clear();
	st.ActiveMembers.clear();
	st.Outcomes.clear();
	st.TubesCache.clear();
}

std::uint64_t MTFlowField::Stat_Clusters_Built(void)
{
	return Flow_State().StatClustersBuilt.load(std::memory_order_relaxed);
}

std::uint64_t MTFlowField::Stat_Requests_Solved(void)
{
	return Flow_State().StatRequestsSolved.load(std::memory_order_relaxed);
}

std::uint64_t MTFlowField::Stat_Fallback_Special(void)
{
	return Flow_State().StatFallbackSpecial.load(std::memory_order_relaxed);
}

std::uint64_t MTFlowField::Stat_Fallback_Local(void)
{
	return Flow_State().StatFallbackLocal.load(std::memory_order_relaxed);
}

std::uint64_t MTFlowField::Stat_Nodes_Settled(void)
{
	return Flow_State().StatNodesSettled.load(std::memory_order_relaxed);
}

void MTFlowField::Reset_Stats(void)
{
	MTFlowFieldState & st = Flow_State();
	st.StatClustersBuilt.store(0, std::memory_order_relaxed);
	st.StatRequestsSolved.store(0, std::memory_order_relaxed);
	st.StatFallbackSpecial.store(0, std::memory_order_relaxed);
	st.StatFallbackLocal.store(0, std::memory_order_relaxed);
	st.StatNodesSettled.store(0, std::memory_order_relaxed);
}

#endif // RA2_MODERN_BUILD
