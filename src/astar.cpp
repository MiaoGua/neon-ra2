// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#include "astar.h"
#include "_astar.h"
#include "cell.h"
#include "dbgprint.h"
#include "foot.h"
#include "globals.h"
#include "incdec.h"
#include "infantry.h"
#include "infatype.h"
#include "inline.h"
#include "mouse.h"
#include "swap.h"
#include "tube.h"
#include "unit.h"
#include "unittype.h"
#include "geometry.h"
#include "vector.h"
#include "_map.h"
#include "tube.hh"
#ifdef RA2_MODERN_BUILD
#include "mt_combat.h"
#include "mt_pathfind.h"
#include "mt_stage_prof.h"
#include <array>
#include <bit>
#include <cstring>
#endif
#define	END			FACING_NONE
#define	EMPTY		(FacingType)-2
#define	TUNNEL		FACING_COUNT

#define	EMPTY		(FacingType)-2

#include <math.h>

// SYNTHETIC: GAMEMD 0x00429570 SYMBOL
// _$E2


static unsigned int CellHeights[2000];
unsigned int MapCellStride;
inline Cell Next_Cell(Cell const & cell, FacingType facing)
{
	if (facing == TUNNEL) {
		TubeType tube = (TubeType)Map[cell].Tube;
		if (tube != TUBE_NONE) {
			return(Cell(Tubes[tube]->Exit));
		}
		return(Cell(0,0));
	}
	return(cell + (AdjacentCell[facing]));
}

// SYNTHETIC: GAMEMD 0x00429590 SYMBOL
// _$E79
// SYNTHETIC: GAMEMD 0x004295C0 SYMBOL
// _$E82
// SYNTHETIC: GAMEMD 0x004295E0 SYMBOL
// _$E85
// SYNTHETIC: GAMEMD 0x00429600 SYMBOL
// _$E88
// SYNTHETIC: GAMEMD 0x00429620 SYMBOL
// _$E91
// SYNTHETIC: GAMEMD 0x00429640 SYMBOL
// _$E94
// SYNTHETIC: GAMEMD 0x00429660 SYMBOL
// _$E97
// SYNTHETIC: GAMEMD 0x004296A0 SYMBOL
// _$E100
// SYNTHETIC: GAMEMD 0x004296D0 SYMBOL
// _$E103
// SYNTHETIC: GAMEMD 0x00429700 SYMBOL
// _$E106
// SYNTHETIC: GAMEMD 0x00429730 SYMBOL
// _$E109
// SYNTHETIC: GAMEMD 0x00429740 SYMBOL
// _$E112
// SYNTHETIC: GAMEMD 0x00429760 SYMBOL
// _$E115

// FUNCTION: GAMEMD 0x00429780
Cell Follow_Path(Cell const & cell, int count, FacingType const * path)
{
	Cell result = cell;
	for (int i = 0; ; i++) {
		if (i >= count) {
			return(result);
		}
		result = Next_Cell(result, path[i]);
	}
}

static Cell Follow_Path2(Cell const & cell, int count, FacingType const * path)
{
	return(Follow_Path(cell, count, path));
}


#ifdef RA2_MODERN_BUILD
extern "C" int const * __cdecl RA2_FastMath_Sqrt_Table(void);

namespace {

inline float Inline_Fast_Sqrt_From_Float(float f, int const * tab)
{
	if (f == 0.0f) {
		return 0.0f;
	}
	std::uint32_t bits = std::bit_cast<std::uint32_t>(f);
	short expo = static_cast<short>((bits >> 23) - 127);
	bits &= 0x007FFFFFu;
	if (expo & 1) {
		bits |= 0x00800000u;
	}
	expo >>= 1;
	bits = static_cast<std::uint32_t>(tab[bits >> 10])
		+ (static_cast<std::uint32_t>(static_cast<int>(expo) + 127) << 23);
	return std::bit_cast<float>(bits);
}

inline float Inline_Fast_Sqrt_Int(int d2)
{
	static int const * const sqrt_table = RA2_FastMath_Sqrt_Table();
	static std::array<float, 4096> const small_table = [] {
		int const * const tab = RA2_FastMath_Sqrt_Table();
		std::array<float, 4096> out{};
		for (int i = 1; i < 4096; ++i) {
			out[static_cast<std::size_t>(i)] = Inline_Fast_Sqrt_From_Float(static_cast<float>(i), tab);
		}
		return out;
	}();
	if (static_cast<unsigned int>(d2) < 4096u) {
		return small_table[static_cast<std::size_t>(d2)];
	}
	return Inline_Fast_Sqrt_From_Float(static_cast<float>(static_cast<double>(d2)), sqrt_table);
}

} // namespace

FacingType Facing_Between(Cell const & cell1, Cell const & cell2);

void AStarClass::Insert_Modern_Heap(
	ModernHeapEntry * heap, int & active_count, int max_size, float score, std::uint32_t node_index)
{
	unsigned int index = static_cast<unsigned int>(active_count) + 1u;
	if (index >= static_cast<unsigned int>(max_size)) {
		return;
	}
	while (index > 1u) {
		unsigned int const parent = index >> 1;
		if (heap[parent].Score <= score) {
			break;
		}
		heap[index] = heap[parent];
		index = parent;
	}
	heap[index] = {score, node_index};
	++active_count;
}

// A strictly cheaper child displaces the incumbent; equal children preserve left-first ordering.
void AStarClass::Sift_Down_Modern_Heap(
	ModernHeapEntry * heap, int size, ModernHeapEntry candidate)
{
	float const threshold = candidate.Score;
	int index = 1;
	for (int child = 2; child <= size; child = index * 2) {
		auto const left = heap[child];
		float const left_score = left.Score;
		if (child < size) {
			auto const right = heap[child + 1];
			if (right.Score < threshold && !(left_score <= right.Score)) {
				heap[index] = right;
				index = child + 1;
				continue;
			}
		}
		if (!(left_score < threshold)) {
			break;
		}
		heap[index] = left;
		index = child;
	}
	heap[index] = candidate;
}

int AStarClass::Take_Next_Regular_Node(int candidate_index)
{
	int & count = ModernRegularHeapCount;
	if (count == 0) return candidate_index;
	ModernHeapEntry * const heap = ModernRegularHeap;
	ModernHeapEntry const root = heap[1];
	ModernHeapEntry candidate;
	if (candidate_index >= 0) {
		float const score = ModernRegularNodes->Nodes[candidate_index].Score;
		if (score < root.Score) return candidate_index;
		candidate = {score, static_cast<std::uint32_t>(candidate_index)};
	} else {
		candidate = heap[count--];
		if (count == 0) return static_cast<int>(root.Index);
	}
	Sift_Down_Modern_Heap(heap, count, candidate);
	return static_cast<int>(root.Index);
}

int AStarClass::Extract_Min_Hier_Node(void)
{
	int & count = ModernHierHeapCount;
	if (count == 0) return -1;
	ModernHeapEntry * const heap = ModernHierHeap;
	ModernHeapEntry const root = heap[1];
	ModernHeapEntry const candidate = heap[count--];
	if (count > 0) {
		Sift_Down_Modern_Heap(heap, count, candidate);
	}
	return static_cast<int>(root.Index);
}

int AStarClass::Create_Modern_Node(int parent_index, CellClass ** cell, Cell const & to, float movement_cost)
{
	int const node_index = ModernRegularNodes->ActiveCount++;
	ModernRegularNode & node = ModernRegularNodes->Nodes[node_index];
	node.CellSlot = cell;
	node.ParentIndex = parent_index;

	CellClass * const current_cell = *cell;
	if (parent_index >= 0) {
		ModernRegularNode const & parent = ModernRegularNodes->Nodes[parent_index];
		CellClass const * const parent_cell = *parent.CellSlot;
		int height = current_cell->Height;
		if (current_cell->IsUnderBridge) {
			if (parent_cell->IsUnderBridge && (parent.CellHeight == parent_cell->Height + BRIDGE_CELL_HEIGHT)) {
				height += BRIDGE_CELL_HEIGHT;
			} else if (!parent_cell->IsUnderBridge && abs((current_cell->Height - parent.CellHeight) + BRIDGE_CELL_HEIGHT - 1) <= 1) {
				height += BRIDGE_CELL_HEIGHT;
			}
		}
		node.CellHeight = height;
		node.PathLength = parent.PathLength + 1;
		node.MovementCost = movement_cost + parent.MovementCost;
	} else {
		node.CellHeight = CurrentCellHeight;
		node.PathLength = 1;
		node.MovementCost = 0.0f;
	}

	Cell const & cell_id = current_cell->CellID;
	int const dx = abs(cell_id.X - to.X);
	int const dy = abs(cell_id.Y - to.Y);
	float const h = Inline_Fast_Sqrt_Int(dx * dx + dy * dy);
	node.Score = static_cast<float>(static_cast<double>(node.MovementCost) + static_cast<double>(h));
	return node_index;
}

PathStruct * AStarClass::Build_Final_Modern_Path(int final_index, FacingType * moves)
{
	ModernRegularNode const * const pool = ModernRegularNodes->Nodes;
	ModernRegularNode const & final_node = pool[final_index];
	PathStruct & path = OutPath;

	path.Cost = int(final_node.Score);
	path.Length = final_node.PathLength;
	path.Overlap = 0;
	path.LastOverlap.X = 0;
	path.LastOverlap.Y = 0;
	path.Command = moves;
	path.Height = OutCellHeights;

	int current_idx = final_index;
	int parent_idx = final_node.ParentIndex;

	for (int i = (final_node.PathLength - 2); i >= 0; i--) {
		if (parent_idx >= 0) {
			ModernRegularNode const & current = pool[current_idx];
			ModernRegularNode const & parent = pool[parent_idx];
			if (i < (int)ARRAY_SIZE(OutCellHeights)) {
				OutCellHeights[i] = parent.CellHeight;
			}
			moves[i] = Facing_Between((*current.CellSlot)->CellID, (*parent.CellSlot)->CellID);
		}
		current_idx = parent_idx;
		parent_idx = current_idx >= 0 ? pool[current_idx].ParentIndex : -1;
	}

	if (final_node.PathLength > 0 && final_node.PathLength - 1 < (int)ARRAY_SIZE(OutCellHeights)) {
		OutCellHeights[final_node.PathLength - 1] = 0;
	}
	moves[final_node.PathLength - 1] = FACING_NONE;
	path.Start = (*pool[current_idx].CellSlot)->CellID;

	if (path.Cost == 0) {
		path.Cost = 1;
	}
	return(&path);
}

bool AStarClass::Is_Cell_Predicted_Path(CellClass const * cell) const
{
	if (cell == NULL) {
		return(false);
	}
	bool const base = (cell->IsPredictedPath != 0);
	if (MTContext != NULL && !MTContext->ToggledPredictedCells.empty()) {
		return(base != MTContext->Is_Predicted_Toggled(cell));
	}
	return(base);
}

ObjectClass * AStarClass::First_Cell_Occupier(CellClass const * cell, bool bridge) const
{
	if (cell == NULL) {
		return(NULL);
	}
	ObjectClass * cur = cell->Cell_Occupier(bridge);
	if (MTContext != NULL && MTContext->IgnoreFoot != NULL) {
		while (cur != NULL && cur == (ObjectClass const *)MTContext->IgnoreFoot) {
			cur = cur->Next;
		}
	}
	return(cur);
}

ObjectClass * AStarClass::Next_Cell_Occupier(ObjectClass const * object) const
{
	if (object == NULL) {
		return(NULL);
	}
	ObjectClass * cur = object->Next;
	if (MTContext != NULL && MTContext->IgnoreFoot != NULL) {
		while (cur != NULL && cur == (ObjectClass const *)MTContext->IgnoreFoot) {
			cur = cur->Next;
		}
	}
	return(cur);
}

void AStarClass::Sync_Worker_Buffers(unsigned int stride, int const subzone_counts[SUBZONE_COUNT])
{
	delete [] RegularVisited;
	RegularVisited = NULL;
	delete [] RegularBridgeVisited;
	RegularBridgeVisited = NULL;
	delete [] RegularMovementCosts;
	RegularMovementCosts = NULL;
	delete [] RegularBridgeMovementCosts;
	RegularBridgeMovementCosts = NULL;

	if (stride > 0) {
		unsigned int const count = stride * stride;
		RegularBridgeVisited = new int[count]();
		RegularVisited = new int[count]();
		RegularMovementCosts = new float[count]();
		RegularBridgeMovementCosts = new float[count]();
	}

	for (int i = 0; i < SUBZONE_COUNT; i++) {
		delete [] HierOnPath[i];
		HierOnPath[i] = NULL;
		delete [] ModernHierStates[i];
		ModernHierStates[i] = NULL;

		int const entry_count = subzone_counts[i] > 0 ? subzone_counts[i] : 1;
		HierOnPath[i] = new int[entry_count]();
		ModernHierStates[i] = new ModernHierState[entry_count]();
	}
	UniqueID = 1;
}
#endif

// FUNCTION: GAMEMD 0x00429830
double AStarClass::Get_Movement_Cost(CellClass **from, CellClass **to, bool bridge, MoveType move, FootClass * foot)
{
	static float _costs[MOVE_COUNT] = {
		1.0,
		1000.0,
		1.0,
		1.0,
		60.0,
		20.0,
		8.0,
		10000.0
	};

	CellClass ** from_cells = from;
	CellClass ** to_cells = to;
	CellClass * from_cell = from_cells[0];
	CellClass * to_cell = to_cells[0];

	float cost = _costs[move];

#ifndef RA2_MODERN_BUILD
	FootClass *next_occupier;
	FootClass * occupier;
	CellClass * cellptr = to_cell;

	bool on_bridge = bridge;
#endif

	if (move == MOVE_MOVING_BLOCK) {
#ifdef RA2_MODERN_BUILD
		bool const clear = Avoidance == AVOIDANCE_NONE && MTPathfinder::Moving_Chain_Clears(to_cell, bridge, MTContext);
#else
		ObjectClass * object = cellptr->Cell_Occupier(on_bridge);
		occupier = (FootClass *)object;
		int depth = 0;
		bool clear = false;
		if (Avoidance == AVOIDANCE_NONE) {
			for (; depth < 10; depth++) {
				if (occupier == NULL) {
					clear = true;
					break;
				}

				if (!occupier->Is_Foot()) {
					clear = false;
					break;
				}

				FacingType facing;

				if (occupier->Speed == 0.0) {
					facing = occupier->Path[0];
					if (facing == FACING_NONE) {
						clear = true;
						break;
					}
				} else {
					facing = occupier->PrimaryFacing.Current().As_Dir8();
				}

				cellptr = &Map[::Adjacent_Cell(occupier->Get_Cell(), facing)];
				on_bridge = cellptr->IsUnderBridge && (occupier->IsOnBridge || occupier->Get_Cell_Ptr()->Height - cellptr->Height > 2);
				next_occupier = (FootClass *)cellptr->Cell_Occupier(on_bridge);
				occupier = (FootClass *)next_occupier;
			}
		}
#endif
		if (!clear || Avoidance != AVOIDANCE_NONE) {
			cost = 4.0f;
		}
		if (Avoidance == AVOIDANCE_HARD) {
			cost = 1000.0f;
		}
	}

#ifdef RA2_MODERN_BUILD
	if (Is_Cell_Predicted_Path(to_cell)) {
#else
	if (to_cell->IsPredictedPath) {
#endif
		cost = cost * 4.0f;
	}

	if (bridge && IsAvoidBridges) {

		static const int _bridge_cell_offset1[FACING_COUNT] =  { -2,    -2,     0,     1, 1,   1,   0,  -2 };
		static const int _bridge_cell_offset2[FACING_COUNT] =  {  0, -2 * MAP_CELL_W, -2 * MAP_CELL_W, -2 * MAP_CELL_W, 0, MAP_CELL_W, MAP_CELL_W, MAP_CELL_W };

		static const FacingType _bridge_facings[3][3] = {
			{ FACING_NW, FACING_N, FACING_NE },
			{ FACING_W, FACING_NONE, FACING_E },
			{ FACING_SW, FACING_S, FACING_SE }
		};

		float multiplier = 1.0f;

		Cell step(to_cell->CellID - from_cell->CellID);

		unsigned int dir = _bridge_facings[step.Y + 1][step.X + 1];

		CellClass *cell1;
		CellClass *cell2;
		int cell2_offset;

		if (to_cell->IsBridgeEastWest) {
			cell2_offset = _bridge_cell_offset2[(dir - FACING_S) % FACING_COUNT];
			cell1 = to[_bridge_cell_offset2[dir]];
			cell2 = to[cell2_offset];
		} else {
			cell2_offset = _bridge_cell_offset1[(dir - FACING_S) % FACING_COUNT];
			cell1 = to[_bridge_cell_offset1[dir]];
			cell2 = to[cell2_offset];
		}

		if (!cell1->IsUnderBridge) {
			multiplier = 10.0f;
		} else if (cell2->IsUnderBridge) {
			multiplier = 2.0f;
		}
#ifdef RA2_MODERN_BUILD
		if (MTContext != NULL) {
			MTContext->Record_Cell(cell1);
			MTContext->Record_Cell(cell2);
		}
#endif

		float result = cost * multiplier;
		return(result);

	}
	return(cost);
}

#ifdef RA2_MODERN_BUILD
bool MTPathfinder::MovingChainScope::Matches_Native_Mover(ObjectClass const * object) const
{
	void const * table;
	std::memcpy(&table, object, sizeof(table));
	if (table != MoverTable) return false;
	ILocomotion const * loco = static_cast<FootClass const *>(object)->Locomotion;
	if (!loco) return false;
	std::memcpy(&table, loco, sizeof(table));
	return table == LocomotorTable;
}
#endif

// FUNCTION: GAMEMD 0x00429A90
PathStruct * AStarClass::Find_Path_Regular(Cell const & from, Cell const & to, FootClass *foot, FacingType *moves, int max_loops, bool with_hs)
{
#ifdef RA2_MODERN_BUILD
	MTPathfinder::MovingChainScope chain_scope(foot);
	FacingType face;

	static float _facing_costs[FACING_COUNT] = {
		0.001f,
		0.005f,
		0.002f,
		0.006f,
		0.003f,
		0.007f,
		0.004f,
		0.008f,
	};

	int tries = 0;

	CellClass ** to_pptr = &Map.Array[MAP_CELL_W * to.Y + to.X];
	CellClass ** from_pptr = &Map.Array[MAP_CELL_W * from.Y + from.X];

	CellClass * to_ptr = *to_pptr;
	CellClass * from_ptr = *from_pptr;

	if (!from_ptr || !to_ptr) {
		return(NULL);
	}
	AStarMTContext * const mt_ctx = MTContext;
	MTNativeFootKind const native_kind = Classify_MT_Native_Foot(foot);
	bool const fast_native_foot = (native_kind != MTNativeFootKind::None);
	bool const tiered_recording = fast_native_foot && (mt_ctx == NULL || mt_ctx->Recorded == NULL || mt_ctx->WallOnlyOverlayData);
	if (mt_ctx != NULL) {
		if (tiered_recording) {
			mt_ctx->Record_Cell(from_ptr);
			mt_ctx->Record_Cell(to_ptr);
			Cell const foot_cell = foot->Get_Cell();
			int const foot_idx = foot_cell.X + foot_cell.Y * MAP_CELL_W;
			if (foot_idx >= 0 && foot_idx < MAP_CELL_TOTAL && Map.Array[foot_idx] != NULL) {
				mt_ctx->Record_Cell(Map.Array[foot_idx]);
			}
		} else {
			mt_ctx->Record_Cell_And_Neighbors(from_ptr);
			mt_ctx->Record_Cell_And_Neighbors(to_ptr);
		}
	}

	DestCellHeight = (foot->RTTI == RTTI_AIRCRAFT || !to_ptr->IsUnderBridge) ? to_ptr->Height : to_ptr->Height + BRIDGE_CELL_HEIGHT;
	CurrentCellHeight = (foot->RTTI == RTTI_AIRCRAFT || !foot->IsOnBridge) ? from_ptr->Height : from_ptr->Height + BRIDGE_CELL_HEIGHT;

	if (foot->TClass->IsTrain) {
		if (from_ptr->IsUnderBridge) {
			if (abs(foot->PositionCoord.Z / LEVEL_LEPTON_H - CurrentCellHeight) > 2) {
				CurrentCellHeight += BRIDGE_CELL_HEIGHT;
			}
		}
	}

	ObjectSpeed = foot->TClass->Speed;
	HierNodeIndex = 0;
	HierLastNodeCell = from;
	int * const fine_final_ids = HierOnPath[0];
	int working_index = Create_Modern_Node(-1, from_pptr, to, 0.0f);

	if (from == to && CurrentCellHeight == DestCellHeight) {
		return(NULL);
	}

	if (Avoidance != AVOIDANCE_NONE) {
		Apply_Path_Collision_Avoidance(foot);
	}
	int start_index = from_ptr->CellID.X + MapCellStride * from_ptr->CellID.Y;
	if (CurrentCellHeight > from_ptr->Height) {
		RegularBridgeVisited[start_index] = UniqueID;
		RegularBridgeMovementCosts[start_index] = 0;
	} else {
		RegularVisited[start_index] = UniqueID;
		RegularMovementCosts[start_index] = 0;
	}

	static const int _offsets[FACING_COUNT] = {
		-MAP_CELL_W,
		-MAP_CELL_W + 1,
		1,
		MAP_CELL_W + 1,
		MAP_CELL_W,
		MAP_CELL_W - 1,
		-1,
		-MAP_CELL_W - 1
	};

	bool is_train = false;
	if (foot->TClass->IsTrain) {
		is_train = true;
		for (face = FACING_FIRST; face <= FACING_COUNT; face++) {
			int facing_diff = foot->PrimaryFacing.Current().As_Dir8() - face;
			int abs_diff = abs(facing_diff);
			if (abs_diff > FACING_E && abs_diff < FACING_W && face != FACING_COUNT) {
				CellClass * & neighbor = from_pptr[_offsets[face]];
				if (mt_ctx != NULL) {
					mt_ctx->Record_Cell(neighbor);
				}
				int neighbor_index = neighbor->CellID.X + MapCellStride * neighbor->CellID.Y;
				if (CurrentCellHeight > neighbor->Height + 1) {
					RegularBridgeVisited[neighbor_index] = UniqueID;
					RegularBridgeMovementCosts[neighbor_index] = 0;
				} else {
					RegularVisited[neighbor_index] = UniqueID;
					RegularMovementCosts[neighbor_index] = 0;
				}
			}
		}
	}

	bool const is_passive = foot->RTTI == RTTI_UNIT && ((UnitClass *)foot)->Class->Passive;

	if (max_loops < 0) {
		max_loops = (USHRT_MAX - 8);
	}

	UnitClass const * const native_unit = (native_kind == MTNativeFootKind::NativeUnit) ? static_cast<UnitClass const *>(foot) : nullptr;
	bool const fast_empty_unit = (native_unit != nullptr && native_unit->Class->MovementRestrictedTo == LAND_NONE && !is_train);
	bool const fast_single_unit_occ = fast_empty_unit && !UseLocomotorEnterCheck
		&& native_unit->House != nullptr
		&& native_unit->ParasiteImUsing == nullptr
		&& !native_unit->Class->SmallVisceroid
		&& !native_unit->Class->OmniCrusher
		&& native_unit->CurrentMission != MISSION_ENTER
		&& native_unit->CurrentMission != MISSION_EATEN
		&& native_unit->CurrentMission != MISSION_GUARD_AREA;
	bool const self_has_weapon = fast_single_unit_occ && native_unit->Get_Class_Weapon_Data(0)->Weapon != nullptr;
	int const self_facing8 = fast_single_unit_occ ? native_unit->PrimaryFacing.Current().As_Dir8() : 0;
	bool const check_local_radar = fast_empty_unit && !ScenarioInit && foot->IsInPlayfield && !foot->Is_Allowed_To_Leave_Map();
	int const radar_sum_min = Map.PlayRect.Width + 2 * Map.LocalRect.Y;
	int const radar_sum_max = Map.PlayRect.Width + 2 * (Map.LocalRect.Y + Map.LocalRect.Height + 1);
	int const radar_xmy_max = 2 * (Map.LocalRect.X + Map.LocalRect.Width) - Map.PlayRect.Width;
	int const radar_ymx_max = Map.PlayRect.Width - 2 * Map.LocalRect.X;
	bool const has_toggled_predicted = (mt_ctx != NULL && !mt_ctx->ToggledPredictedCells.empty());

	unsigned int const zone_stride = static_cast<unsigned int>(Map.PlayRect.Height + Map.PlayRect.Width + 1);
	int const cell_zone_count = Map.CellZoneCount;
	bool const fast_zone_index = (MapCellStride == zone_stride) && (cell_zone_count > 0);
	AStarMTContext * const zone_ctx = mt_ctx != NULL ? mt_ctx : AStarMTContext::Current();
	bool const record_zones = (zone_ctx != NULL && zone_ctx->Recorded != NULL);

	ModernRegularNode * const node_pool = ModernRegularNodes->Nodes;
	int const unique_id = UniqueID;
	int const fine_path_count = HierSubzonePathCount[SUBZONE_FINE];
	unsigned short const * const fine_path = HierSubzonePath[SUBZONE_FINE];
	bool smooth_charged = false;
	struct SmoothTriesChargeGuard {
		AStarMTContext * Ctx;
		int const & Tries;
		bool & Charged;
		~SmoothTriesChargeGuard() noexcept
		{
			if (!Charged && Ctx != NULL && Ctx->SmoothNodeBudget > 0) {
				Ctx->SmoothNodesExpanded += Tries;
			}
		}
	} smooth_charge_guard{mt_ctx, tries, smooth_charged};

	while (working_index >= 0 && tries < max_loops) {
		ModernRegularNode const & working_node = node_pool[working_index];
		CellClass ** const working_from = working_node.CellSlot;
		if (working_from == to_pptr && working_node.CellHeight == DestCellHeight) {
			break;
		}

		CellClass * const from_cell = working_from[0];
		if (!tiered_recording && mt_ctx != NULL) {
			mt_ctx->Record_Cell_And_Neighbors(from_cell);
		}
		Cell const & from_id = from_cell->CellID;
		int const from_index = from_id.X + MapCellStride * from_id.Y;
		float const parent_cost = working_node.MovementCost;
		int const from_tube = from_cell->Tube;
		bool const fast_from_ground = fast_empty_unit && from_tube < 0 && !from_cell->IsUnderBridge
			&& CurrentCellHeight >= 0 && CurrentCellHeight == from_cell->Height
			&& from_id.X > 0 && from_id.X < (MAP_CELL_W - 1);
		int temp_index = -1;

		auto expand_step = [&](FacingType step_face, CellClass ** neighbor_slot, int node_index, bool is_tunnel) -> bool {
			CellClass * const neighbor_cell = *neighbor_slot;
			CellClass ** const working_to = neighbor_slot;

			if (neighbor_cell == NULL) {
				if (tiered_recording && !is_tunnel && mt_ctx != NULL && mt_ctx->Recorded != NULL) {
					Cell const adj = from_id + AdjacentCell[step_face];
					int const missing_idx = adj.X + adj.Y * MAP_CELL_W;
					if (missing_idx >= 0 && missing_idx < MAP_CELL_TOTAL && Map.Array[missing_idx] == NULL) {
						mt_ctx->Record_Missing_Cell(missing_idx);
					}
				}
				return true;
			}

			bool const base_level = !neighbor_cell->IsUnderBridge || abs(CurrentCellHeight - neighbor_cell->Height) <= 1;
			int & visited = (base_level ? RegularVisited : RegularBridgeVisited)[node_index];
			if (visited == unique_id) {
				if (fast_native_foot && (working_to != to_pptr || is_passive)) {
					return true;
				}
				float const best_cost = (base_level ? RegularMovementCosts : RegularBridgeMovementCosts)[node_index];
				if ((parent_cost + 1.009) > best_cost) {
					return true;
				}
			}

			Cell const & neighbor_id = neighbor_cell->CellID;
			short subzone_id = 0;
			if (with_hs) {
				int zone_index;
				if (fast_zone_index) {
					zone_index = node_index;
					if (zone_index < 0) {
						zone_index = 0;
					} else if (zone_index >= cell_zone_count) {
						zone_index = cell_zone_count - 1;
					}
					if (record_zones && zone_ctx->SeenZoneStamps[zone_index] != zone_ctx->CurrentStamp) {
						zone_ctx->Record_Zone(zone_index);
					}
				} else {
					zone_index = Map.Get_Cell_Zone_Index(neighbor_id);
				}
				subzone_id = Map.CellSubzones[zone_index].SubzoneID[SUBZONE_FINE];
				if (fine_final_ids[subzone_id] != unique_id && base_level && !neighbor_cell->AdjacentObjectCount) {
					if (tiered_recording && mt_ctx != NULL) {
						mt_ctx->Record_Pruned_Cell(neighbor_cell);
					}
					return true;
				}
			}

			if (mt_ctx != NULL) {
				if (tiered_recording) {
					mt_ctx->Record_Cell(neighbor_cell);
				} else if (is_tunnel) {
					mt_ctx->Record_Cell_And_Neighbors(neighbor_cell);
				}
			}
			if (chain_scope.Local_Cache_Active()) {
				auto * first = neighbor_cell->OccupierPtr;
				if (neighbor_cell->BridgeOccupierPtr || (first && (first->Next || !chain_scope.Matches_Native_Mover(first)))) {
					chain_scope.Check_Serial_Occupiers(neighbor_cell);
				}
			}

			auto const full_entry_check = [&]() {
				return foot->Can_Enter_Cell(neighbor_cell, step_face, CurrentCellHeight, from_cell, UseLocomotorEnterCheck);
			};
			auto const single_unit_entry = [&](UnitClass const * other) -> MoveType {
				if (other == native_unit) return MOVE_OK;
				if (other->House == nullptr) return full_entry_check();

				bool const allied = native_unit->House->Is_Ally(other);
				if (!allied) {
					if (other->Cloak == CLOAKED) return MOVE_CLOAK;
					if (other->Class->IsCrushable) return full_entry_check();
					return self_has_weapon ? MOVE_DESTROYABLE : MOVE_NO;
				}

				if (!MTCombat::Has_Drive_Locomotor(other->Locomotion)) return full_entry_check();
				bool other_loco_moving = false, other_will_jump = false;
				MT_Drive_Capture_Foot_State(other, other_loco_moving, other_will_jump);
				bool const is_moving = other->NavCom != nullptr || other->PrimaryFacing.Is_Rotating() || other_loco_moving;
				if (!is_moving) return MOVE_TEMP;

				int const other_rev8 = other->PrimaryFacing.Current().Right_180().As_Dir8();
				if (self_facing8 == other_rev8) {
					DirType const direction = ::Direction(native_unit->PositionCoord, other->PositionCoord);
					if (::Distance(native_unit->UnitClass::Center_Coord(), other->UnitClass::Center_Coord()) <= 2 * CELL_LEPTON - 1
						&& direction.As_Dir8() == self_facing8) {
						return MOVE_NO;
					}
				}
				return (other->IsOccupyingCell || other_will_jump || (neighbor_cell->Flag.Composite & 0x20u) != 0)
					? MOVE_MOVING_BLOCK : MOVE_OK;
			};

			MoveType move;
			if (!is_tunnel && fast_from_ground && neighbor_cell->Tube < 0 && !neighbor_cell->IsUnderBridge
				&& neighbor_cell->Overlay == OVERLAY_NONE && (neighbor_cell->Flag.Composite & 0x1Fu) == 0
				&& (neighbor_cell->OccupierPtr == NULL || (fast_single_unit_occ && neighbor_cell->OccupierPtr->Next == NULL
					&& MTCombat::Is_Native_Unit(*neighbor_cell->OccupierPtr)))) {
				move = MOVE_OK;
				int const hdiff = CurrentCellHeight - neighbor_cell->Height;
				if (hdiff != 0) {
					if (hdiff == 1) {
						if (neighbor_cell->Ramp == 0) move = MOVE_NO;
					} else if (hdiff == -1) {
						if (from_cell->Ramp == 0) move = MOVE_NO;
					} else {
						move = MOVE_NO;
					}
				}
				if (move == MOVE_OK && check_local_radar) {
					int const x = neighbor_id.X;
					int const y = neighbor_id.Y;
					int const sum = x + y;
					int rh = neighbor_cell->Height;
					if (neighbor_cell->Ramp && sum < radar_sum_min + 4 + rh) {
						++rh;
					}
					if (!(sum > radar_sum_min + rh && sum <= radar_sum_max + rh
						&& (x - y) < radar_xmy_max && (y - x) < radar_ymx_max)) {
						move = MOVE_NO;
					}
				}
				if (move == MOVE_OK) {
					if (Ground[neighbor_cell->Land_Type()].Cost[ObjectSpeed] == 0.0f) {
						move = MOVE_NO;
					} else if (neighbor_cell->OccupierPtr != NULL) {
						move = single_unit_entry(static_cast<UnitClass const *>(neighbor_cell->OccupierPtr));
					} else if ((neighbor_cell->Flag.Composite & 0x20u) != 0) {
						move = MOVE_MOVING_BLOCK;
					}
				}
			} else {
				move = full_entry_check();
				if (is_train && move < MOVE_NO) {
					move = MOVE_OK;
				}
			}

			if (move < MOVE_NO) {
				float movement_cost;
				if (!is_tunnel) {
					double step_cost;
					if (move == MOVE_OK && base_level) {
						bool const predicted = has_toggled_predicted
							? ((neighbor_cell->IsPredictedPath != 0) != mt_ctx->Is_Predicted_Toggled(neighbor_cell))
							: (neighbor_cell->IsPredictedPath != 0);
						step_cost = predicted ? 4.0 : 1.0;
					} else {
						step_cost = Get_Movement_Cost(working_from, working_to, base_level == 0, move, foot);
					}
					movement_cost = static_cast<float>(step_cost * MovementCostMultiplier + _facing_costs[step_face]);
				} else {
					int const dx = from_id.X - neighbor_id.X;
					int const dy = from_id.Y - neighbor_id.Y;
					movement_cost = static_cast<float>(max(abs(dx), abs(dy)));
				}

				if (visited == unique_id) {
					return true;
				}
				if (ModernRegularNodes->ActiveCount >= 65536) {
					return false;
				}

				int const new_index = Create_Modern_Node(working_index, working_to, to, movement_cost);
				float const new_score = node_pool[new_index].Score;
				if (temp_index < 0) {
					temp_index = new_index;
				} else {
					float const temp_score = node_pool[temp_index].Score;
					if (new_score < temp_score) {
						Insert_Modern_Heap(ModernRegularHeap, ModernRegularHeapCount, 65536, temp_score, static_cast<std::uint32_t>(temp_index));
						temp_index = new_index;
					} else {
						Insert_Modern_Heap(ModernRegularHeap, ModernRegularHeapCount, 65536, new_score, static_cast<std::uint32_t>(new_index));
					}
				}

				visited = unique_id;
				if (!fast_native_foot || working_to == to_pptr) {
					(base_level ? RegularMovementCosts : RegularBridgeMovementCosts)[node_index] = node_pool[new_index].MovementCost;
				}
				if (with_hs && (HierNodeIndex + 1) < fine_path_count && subzone_id == fine_path[HierNodeIndex + 1]) {
					HierNodeIndex++;
					HierLastNodeCell = neighbor_id;
				}
			} else if (working_to == to_pptr && !is_passive) {
				if (abs(CurrentCellHeight - DestCellHeight) <= 1) {
					return false;
				}
			}
			return true;
		};

		for (face = FACING_FIRST; face < FACING_COUNT; face++) {
			if (!expand_step(face, &working_from[_offsets[face]], from_index + AStarFacingToOffset[face], false)) {
				goto breakout_modern;
			}
		}

		if (from_tube != -1) {
			Cell const exit_cell = Tubes[from_tube]->Exit;
			CellClass ** const tunnel_slot = &Map.Array[MAP_CELL_W * exit_cell.Y + exit_cell.X];
			CellClass * const tunnel_cell = *tunnel_slot;
			if (tunnel_cell != NULL) {
				int const tunnel_node_index = tunnel_cell->CellID.X + MapCellStride * tunnel_cell->CellID.Y;
				if (!expand_step(TUNNEL, tunnel_slot, tunnel_node_index, true)) {
					goto breakout_modern;
				}
			} else if (mt_ctx != NULL && mt_ctx->Recorded != NULL) {
				int const missing_idx = MAP_CELL_W * exit_cell.Y + exit_cell.X;
				if (missing_idx >= 0 && missing_idx < MAP_CELL_TOTAL) {
					mt_ctx->Record_Missing_Cell(missing_idx);
				}
			}
		}

		working_index = Take_Next_Regular_Node(temp_index);
		if (working_index >= 0) {
			CurrentCellHeight = node_pool[working_index].CellHeight;
		}
		tries++;
	}

breakout_modern:

	if (mt_ctx != NULL && mt_ctx->SmoothNodeBudget > 0) {
		mt_ctx->SmoothNodesExpanded += tries;
		smooth_charged = true;
		if (working_index >= 0 && (tries >= max_loops || tries == 10000)) {
			mt_ctx->SmoothNodeCapHit = true;
		}
	}
	bool const move_cap_exceeded = (working_index >= 0
		&& (node_pool[working_index].PathLength >= OutMovesCap || node_pool[working_index].PathLength >= MT_OUT_HEIGHTS_CAP));
	if (move_cap_exceeded && mt_ctx != NULL) {
		mt_ctx->OverflowedMoveCap = true;
	}
	if (tries == 10000 || working_index < 0 || tries == max_loops || node_pool[working_index].PathLength < 2 || move_cap_exceeded) {
		if (Avoidance != AVOIDANCE_NONE) {
			if (mt_ctx != NULL) {
				mt_ctx->Clear_Predicted_Cells();
			} else {
				Apply_Path_Collision_Avoidance(foot);
			}
		}
		return(NULL);
	}

	PathStruct * final_path = Build_Final_Modern_Path(working_index, moves);
	Cut_Corners(final_path, foot);
	Optimize_Moves(final_path, foot);

	if (Avoidance != AVOIDANCE_NONE) {
		if (mt_ctx != NULL) {
			mt_ctx->Clear_Predicted_Cells();
		} else {
			Apply_Path_Collision_Avoidance(foot);
		}
	}
	return(final_path);
#else
	FacingType face;

	static float _facing_costs[FACING_COUNT] = {
		0.001f,
		0.005f,
		0.002f,
		0.006f,
		0.003f,
		0.007f,
		0.004f,
		0.008f,
	};

	int tries = 0;

	CellClass ** to_pptr = &Map.Array[MAP_CELL_W * to.Y + to.X];
	CellClass ** from_pptr = &Map.Array[MAP_CELL_W * from.Y + from.X];

	CellClass * to_ptr = *to_pptr;
	CellClass * from_ptr = *from_pptr;

	if (!from_ptr || !to_ptr) {
		return(NULL);
	}

	DestCellHeight = (foot->RTTI == RTTI_AIRCRAFT || !to_ptr->IsUnderBridge) ? to_ptr->Height : to_ptr->Height + BRIDGE_CELL_HEIGHT;

	CurrentCellHeight = (foot->RTTI == RTTI_AIRCRAFT || !foot->IsOnBridge) ? from_ptr->Height : from_ptr->Height + BRIDGE_CELL_HEIGHT;

	if (foot->TClass->IsTrain) {
		if (from_ptr->IsUnderBridge) {
			if (abs(foot->PositionCoord.Z / LEVEL_LEPTON_H - CurrentCellHeight) > 2) {
				CurrentCellHeight += BRIDGE_CELL_HEIGHT;
			}
		}
	}

	ObjectSpeed = foot->TClass->Speed;
	HierNodeIndex = 0;
	HierLastNodeCell = from;
	int * fine_final_ids = HierOnPath[0];
	RegularOpenNode * working_node = Create_Node(0, from_pptr, to, 0.0);

	if (from == to && CurrentCellHeight == DestCellHeight) {
		return(NULL);
	}

	if (Avoidance != AVOIDANCE_NONE) {
		Apply_Path_Collision_Avoidance(foot);
	}
	int start_index = from_ptr->CellID.X + MapCellStride * from_ptr->CellID.Y;
	if (CurrentCellHeight > from_ptr->Height) {
		RegularBridgeVisited[start_index] = UniqueID;
		RegularBridgeMovementCosts[start_index] = 0;
	} else {
		RegularVisited[start_index] = UniqueID;
		RegularMovementCosts[start_index] = 0;
	}

	static const int _offsets[FACING_COUNT] = {
		-MAP_CELL_W,
		-MAP_CELL_W + 1,
		1,
		MAP_CELL_W + 1,
		MAP_CELL_W,
		MAP_CELL_W - 1,
		-1,
		-MAP_CELL_W - 1
	};

	bool is_train = false;
	if (foot->TClass->IsTrain) {
		is_train = true;
		for (face = FACING_FIRST; face <= FACING_COUNT; face++) {
			int facing_diff = foot->PrimaryFacing.Current().As_Dir8() - face;
			int abs_diff = abs(facing_diff);
			if (abs_diff > FACING_E && abs_diff < FACING_W && face != FACING_COUNT) {
				CellClass * & neighbor = from_pptr[_offsets[face]];
				int neighbor_index = neighbor->CellID.X + MapCellStride * neighbor->CellID.Y;
				if (CurrentCellHeight > neighbor->Height + 1) {
					RegularBridgeVisited[neighbor_index] = UniqueID;
					RegularBridgeMovementCosts[neighbor_index] = 0;
				} else {
					RegularVisited[neighbor_index] = UniqueID;
					RegularMovementCosts[neighbor_index] = 0;
				}
			}
		}
	}

	bool is_passive = foot->RTTI == RTTI_UNIT && ((UnitClass *)foot)->Class->Passive;

	if (max_loops < 0) {
		max_loops = (USHRT_MAX - 8);
	}

	while (working_node && tries < max_loops) {
		CellClass ** working_from = working_node->Node->CellSlot;
		if (working_from == to_pptr && working_node->Node->CellHeight == DestCellHeight) {
			break;
		}
		Cell & from_id = working_from[0]->CellID;
		RegularOpenNode * temp_node = NULL;
		int from_index = from_id.X + MapCellStride * from_id.Y;

		for (face = FACING_FIRST; face <= FACING_COUNT; face++) {

			CellClass ** neighbor_slot;
			if (face == TUNNEL) {
				int tube = (*working_from)->Tube;
				if (tube != -1) {
					Cell exit_cell = Tubes[tube]->Exit;
					neighbor_slot = &Map.Array[MAP_CELL_W * exit_cell.Y + exit_cell.X];
				} else {
					static CellClass * NoneCell = NULL;
					neighbor_slot = &NoneCell;
				}
			} else {
				neighbor_slot = &working_from[_offsets[face]];
			}

			CellClass * neighbor_cell = *neighbor_slot;
			CellClass ** working_to = neighbor_slot;

			if (neighbor_cell == NULL) {
				continue;
			}

			Cell & neighbor_id = neighbor_cell->CellID;
			int node_index;
			if (face != TUNNEL) {
				node_index = from_index + AStarFacingToOffset[face];
			} else {
				node_index = neighbor_id.X + MapCellStride * neighbor_id.Y;
			}

			bool base_level = !neighbor_cell->IsUnderBridge || abs(CurrentCellHeight - neighbor_cell->Height) <= 1;

			CellSubzoneStruct * subzone = &Map.CellSubzones[Map.Get_Cell_Zone_Index(neighbor_id)];
			short subzone_id = subzone->SubzoneID[SUBZONE_FINE];
			if (fine_final_ids[subzone_id] != UniqueID && base_level && !neighbor_cell->AdjacentObjectCount && with_hs) {
				continue;
			}

			if (base_level && Is_Visited(0, true, node_index) && (working_node->MovementCost + 1.009) > RegularMovementCosts[node_index]) {
				continue;
			}

			if (!base_level && Is_Visited(0, false, node_index) && (working_node->MovementCost + 1.009) > RegularBridgeMovementCosts[node_index]) {
				continue;
			}
			MoveType move = foot->Can_Enter_Cell(neighbor_cell, face, CurrentCellHeight, *working_from, UseLocomotorEnterCheck);
			if (is_train && move < MOVE_NO) {
				move = MOVE_OK;
			}

			float movement_cost;
			if (face != TUNNEL) {
				movement_cost = Get_Movement_Cost(working_from, working_to, base_level == 0, move, foot) * MovementCostMultiplier + _facing_costs[face];
			} else {
				Cell & from_cell = working_from[0]->CellID;
				int dx = from_cell.X - neighbor_id.X;
				int dy = from_cell.Y - neighbor_id.Y;
				movement_cost = max(abs(dx), abs(dy));
			}

			if (move < MOVE_NO) {
				if (Is_Visited(0, base_level, node_index)) {
					continue;
				}

				RegularOpenNode * new_node = Create_Node(working_node, working_to, to, movement_cost);
				if (temp_node == NULL) {
					temp_node = new_node;
				} else {
					if (new_node->Score < temp_node->Score) {
						RegularQueue->Insert(*temp_node);
						temp_node = new_node;
					} else {
						RegularQueue->Insert(*new_node);
					}
				}

				if (base_level) {
					RegularVisited[node_index] = UniqueID;
					RegularMovementCosts[node_index] = new_node->MovementCost;
				} else {
					RegularBridgeVisited[node_index] = UniqueID;
					RegularBridgeMovementCosts[node_index] = new_node->MovementCost;
				}
				if (subzone_id == HierSubzonePath[SUBZONE_FINE][HierNodeIndex + 1]) {
					HierNodeIndex++;
					HierLastNodeCell = neighbor_id;
				}
			} else if (working_to == to_pptr && !is_passive) {
				if (abs(CurrentCellHeight - DestCellHeight) <= 1) {
					goto breakout;
				}
			}
		}

		if (temp_node) {
			working_node = RegularQueue->Replace_Root(*temp_node);
		} else {
			working_node = RegularQueue->Extract_Min();
		}

		if (working_node) {
			CurrentCellHeight = working_node->Node->CellHeight;
		}
		tries++;
	}

breakout:

	if (tries == 10000 || working_node == NULL || tries == max_loops || working_node->PathLength < 2) {
		if (Avoidance != AVOIDANCE_NONE) {
			Apply_Path_Collision_Avoidance(foot);
		}
		return(NULL);
	}

	PathStruct * final_path = Build_Final_Path(working_node, moves);
	Cut_Corners(final_path, foot);
	Optimize_Moves(final_path, foot);

	if (Avoidance != AVOIDANCE_NONE) {
		Apply_Path_Collision_Avoidance(foot);
	}
	return(final_path);
#endif
}

// FUNCTION: GAMEMD 0x0042A460
AStarClass::RegularOpenNode * AStarClass::Create_Node(RegularOpenNode * parent, CellClass ** cell, Cell const & to, float movement_cost)
{
	RegularOpenNode * open_node = &RegularOpenNodes->Nodes[RegularOpenNodes->ActiveCount++];
	RegularNode * node_data = &RegularNodes->Nodes[RegularNodes->ActiveCount++];
	node_data->CellSlot = cell;

	if (parent != NULL) {
		node_data->Parent = parent->Node;
		CellClass * current_cell = *node_data->CellSlot;
		CellClass * parent_cell = *parent->Node->CellSlot;
		node_data->CellHeight = current_cell->Height;
		RegularNode * parent_node_data = parent->Node;
		if (current_cell->IsUnderBridge) {
			if (parent_cell->IsUnderBridge && (parent_node_data->CellHeight == parent_cell->Height + BRIDGE_CELL_HEIGHT)) {
				node_data->CellHeight += BRIDGE_CELL_HEIGHT;
			} else if (!parent_cell->IsUnderBridge && abs((current_cell->Height - parent->Node->CellHeight) + BRIDGE_CELL_HEIGHT - 1) <= 1) {
				node_data->CellHeight += BRIDGE_CELL_HEIGHT;
			}
		}
	} else {
		node_data->Parent = NULL;
		node_data->CellHeight = CurrentCellHeight;
	}

	open_node->Node = node_data;
	if (parent != NULL) {
		open_node->MovementCost = movement_cost + parent->MovementCost;
		open_node->PathLength = parent->PathLength + 1;
	} else {
		open_node->MovementCost = 0.0;
		open_node->PathLength = 1;
	}

	Cell & cell_id = (*cell)->CellID;
	int dx = abs(cell_id.X - to.X);
	int dy = abs(cell_id.Y - to.Y);

	open_node->Score = open_node->MovementCost + fastmath::sqrt(dx * dx + dy * dy);
	return(open_node);
}

// FUNCTION: GAMEMD 0x0042A5B0
void AStarClass::Clear(void)
{
	int i;
#ifdef RA2_MODERN_BUILD
	ModernRegularNodes->ActiveCount = 0;
	ModernRegularHeapCount = 0;
	ModernHierHeapCount = 0;

	UniqueID = (UniqueID == INT_MAX) ? 0 : (UniqueID + 1);

	if (UniqueID == 0) {
		if (RegularVisited != NULL && RegularBridgeVisited != NULL) {
			for (i = MapCellStride * MapCellStride - 1; i >= 0; i--) {
				RegularVisited[i] = NULL;
				RegularBridgeVisited[i] = NULL;
			}
		}

		for (i = 0; i < ARRAY_SIZE(HierOnPath); i++) {
			int * final_ids = HierOnPath[i];
			ModernHierState * states = ModernHierStates[i];
			if (final_ids != NULL && states != NULL) {
				int count = Map.SubzoneTrackingEntryCount[i];
				for (int j = count - 1; j >= 0; j--) {
					final_ids[j] = 0;
					states[j] = {0, 0.0f};
				}
			}
		}

		UniqueID = 1;
	}
#else
	RegularNodes->ActiveCount = 0;
	RegularOpenNodes->ActiveCount = 0;
	RegularQueue->Clear();

	HierQueue->Clear();

	UniqueID++;

	if (UniqueID == 0) {
		for (i = MapCellStride * MapCellStride - 1; i >= 0; i--) {
			RegularVisited[i] = NULL;
			RegularBridgeVisited[i] = NULL;
		}

		for (i = 0; i < ARRAY_SIZE(HierOnPath); i++) {
			int * final_ids = HierOnPath[i];
			int * working_ids = HierOpened[i];
			float * costs = HierCosts[i];
			int count = Map.SubzoneTrackingEntryCount[i];
			for (int j = count - 1; j >= 0; j--) {
				final_ids[j] = 0;
				working_ids[j] = 0;
				costs[j] = 0;
			}
		}

		UniqueID++;
	}
#endif
}

// FUNCTION: GAMEMD 0x0042A690
bool AStarClass::Is_Visited(int, bool base_level, int index)
{
	if (base_level) {
		if (RegularVisited[index] != UniqueID) {
			return(false);
		}
		return(true);
	}
	if (RegularBridgeVisited[index] != UniqueID) {
		return(false);
	}
	return(true);
}

// FUNCTION: GAMEMD 0x0042A6D0
AStarClass::AStarClass(void) :
	field_0(false),
	IsAvoidBridges(false),
	field_2(false),
	IsAvoidPathCollision(true),
	MovementCostMultiplier(1),
	UseLocomotorEnterCheck(true),
	RegularVisited(NULL),
	RegularBridgeVisited(NULL),
	RegularBridgeMovementCosts(NULL),
	RegularMovementCosts(NULL),
	UniqueID(-1),
	ObjectSpeed(-1),
	IsHSEnabled(true),
	Avoidance(AVOIDANCE_NONE),
	HierNodeIndex(-1),
	HierLastNodeCell(0,0)
#ifdef RA2_MODERN_BUILD
	, ModernRegularNodes(NULL)
	, ModernRegularHeap(NULL)
	, ModernHierHeap(NULL)
	, ModernRegularHeapCount(0)
	, ModernHierHeapCount(0)
	, MTContext(NULL)
	, OutMovesCap(2000)
#endif
{
#ifdef RA2_MODERN_BUILD
	memset(&OutPath, 0, sizeof(OutPath));
	memset(OutCellHeights, 0, sizeof(OutCellHeights));
	RegularQueue = NULL;
	HierQueue = NULL;
	RegularOpenNodes = NULL;
	RegularNodes = NULL;
	ModernRegularNodes = new ModernRegularNodePool;
	ModernRegularHeap = new ModernHeapEntry[65537];
	ModernHierHeap = new ModernHeapEntry[10001];

	for (int i = 0; i < 3; i++) {
		HierOnPath[i] = NULL;
		HierOpened[i] = NULL;
		HierCosts[i] = NULL;
		ModernHierStates[i] = NULL;
		HierBannedEdges[i].Clear();
		memset(HierSubzonePath[i], 0, sizeof(HierSubzonePath[i]));
		HierSubzonePathCount[i] = 0;
	}
	HierNodePool = new AStarHierarchicalNode[10000];
#else
	RegularQueue = new PriorityQueueClass<RegularOpenNode>(65536);
	HierQueue = new PriorityQueueClass<AStarHierarchicalNode>(10000);
	RegularOpenNodes = new RegularOpenNodePool;
	RegularNodes = new RegularNodePool;

	RegularNodes->ActiveCount = 0;
	RegularOpenNodes->ActiveCount = 0;
	RegularQueue->Clear();
	HierQueue->Clear();

	for (int i = 0; i < 3; i++) {
		HierOnPath[i] = NULL;
		HierOpened[i] = NULL;
		HierCosts[i] = NULL;
		HierBannedEdges[i].Clear();
		memset(HierSubzonePath[i], 0, sizeof(HierSubzonePath[i]));
		HierSubzonePathCount[i] = 0;
	}
	HierNodePool = new AStarHierarchicalNode[10000];
#endif
}

// FUNCTION: GAMEMD 0x0042A900
AStarClass::~AStarClass(void)
{
#ifdef RA2_MODERN_BUILD
	delete [] ModernRegularHeap;
	ModernRegularHeap = NULL;
	delete [] ModernHierHeap;
	ModernHierHeap = NULL;
	delete ModernRegularNodes;
	ModernRegularNodes = NULL;

	delete [] RegularVisited;
	RegularVisited = NULL;
	delete [] RegularBridgeVisited;
	RegularBridgeVisited = NULL;
	delete [] RegularMovementCosts;
	RegularMovementCosts = NULL;
	delete [] RegularBridgeMovementCosts;
	RegularBridgeMovementCosts = NULL;

	for (int i = 0; i < 3; i++) {
		delete [] HierOnPath[i];
		HierOnPath[i] = NULL;
		delete [] ModernHierStates[i];
		ModernHierStates[i] = NULL;
	}
#else
	delete RegularQueue;
	RegularQueue = NULL;

	delete HierQueue;
	HierQueue = NULL;

	if (RegularOpenNodes != NULL) {
		delete RegularOpenNodes;
	}
	RegularOpenNodes = NULL;

	if (RegularNodes != NULL) {
		delete RegularNodes;
	}
	RegularNodes = NULL;

	if (RegularVisited != NULL) {
		delete RegularVisited;
		RegularVisited = NULL;
	}

	if (RegularBridgeVisited != NULL) {
		delete RegularBridgeVisited;
		RegularBridgeVisited = NULL;
	}

	if (RegularMovementCosts != NULL) {
		delete RegularMovementCosts;
		RegularMovementCosts = NULL;
	}

	if (RegularBridgeMovementCosts != NULL) {
		delete RegularBridgeMovementCosts;
		RegularBridgeMovementCosts = NULL;
	}

	for (int i = 0; i < 3; i++) {
		if (HierOnPath[i]) {
			delete HierOnPath[i];
			HierOnPath[i] = NULL;
		}

		if (HierOpened[i]) {
			delete HierOpened[i];
			HierOpened[i] = NULL;
		}

		if (HierCosts[i]) {
			delete HierCosts[i];
			HierCosts[i] = NULL;
		}
	}
#endif

	delete [] HierNodePool;
}

// FUNCTION: GAMEMD 0x0042AA40
FacingType Facing_Between(Cell const & cell1, Cell const & cell2)
{
	// Both the original game and the expansion align this table on an eight-byte boundary.
	static union {
		FacingType values[3][3];
		double alignment;
	} _table = { {
		{ FACING_SE, FACING_S, FACING_SW },
		{ FACING_E, FACING_NONE, FACING_W },
		{ FACING_NE, FACING_N, FACING_NW }
	} };

	if (abs(cell2.Y - cell1.Y) <= 1 && abs(cell2.X - cell1.X) <= 1) {
		return(_table.values[cell2.Y - cell1.Y + 1][cell2.X - cell1.X + 1]);
	}
	return(FACING_COUNT);
}

// FUNCTION: GAMEMD 0x0042AA90
PathStruct * AStarClass::Build_Final_Path(RegularOpenNode *final_node, FacingType *moves)
{
#ifdef RA2_MODERN_BUILD
	PathStruct & path = OutPath;

	path.Cost			= int(final_node->Score);
	path.Length 		= final_node->PathLength;
	path.Overlap		= 0;
	path.LastOverlap.X	= 0;
	path.LastOverlap.Y	= 0;
	path.Command 		= moves;
	path.Height			= OutCellHeights;

	RegularNode * current = final_node->Node;
	RegularNode * parent = current->Parent;

	for (int i = (final_node->PathLength - 2); i >= 0; i--) {
		if (parent != NULL) {
			if (i < (int)ARRAY_SIZE(OutCellHeights)) {
				OutCellHeights[i] = parent->CellHeight;
			}
			moves[i] = Facing_Between((*current->CellSlot)->CellID, (*parent->CellSlot)->CellID);
		}
		current = current->Parent;
		parent = parent->Parent;
	}

	if (final_node->PathLength > 0 && final_node->PathLength - 1 < (int)ARRAY_SIZE(OutCellHeights)) {
		OutCellHeights[final_node->PathLength - 1] = 0;
	}
#else
	static PathStruct path;

	path.Cost			= int(final_node->Score);
	path.Length 		= final_node->PathLength;
	path.Overlap		= 0;
	path.LastOverlap.X	= 0;
	path.LastOverlap.Y	= 0;
	path.Command 		= moves;
	path.Height			= CellHeights;

	RegularNode * current = final_node->Node;
	RegularNode * parent = current->Parent;

	for (int i = (final_node->PathLength - 2); i >= 0; i--) {
		if (parent != NULL) {
			CellHeights[i] = parent->CellHeight;
			moves[i] = Facing_Between((*current->CellSlot)->CellID, (*parent->CellSlot)->CellID);
		}
		current = current->Parent;
		parent = parent->Parent;
	}
#endif
	moves[final_node->PathLength - 1] = FACING_NONE;

	path.Start = (*current->CellSlot)->CellID;

	if (path.Cost == 0) {
		path.Cost = 1;
	}
	return(&path);
}

// SYNTHETIC: GAMEMD 0x0042ABF0 SYMBOL
// _$E118

// FUNCTION: GAMEMD 0x0042AC00
void AStarClass::Update_Map_Dimensions(Rect const & dimensions)
{
#ifdef RA2_MODERN_BUILD
	delete [] RegularVisited;
	RegularVisited = NULL;
	delete [] RegularBridgeVisited;
	RegularBridgeVisited = NULL;
	delete [] RegularMovementCosts;
	RegularMovementCosts = NULL;
	delete [] RegularBridgeMovementCosts;
	RegularBridgeMovementCosts = NULL;
#else
	if (RegularVisited != NULL) {
		delete RegularVisited;
		RegularVisited = NULL;
	}
	if (RegularBridgeVisited != NULL) {
		delete RegularBridgeVisited;
		RegularBridgeVisited = NULL;
	}
	if (RegularMovementCosts != NULL) {
		delete RegularMovementCosts;
		RegularMovementCosts = NULL;
	}
	if (RegularBridgeMovementCosts != NULL) {
		delete RegularBridgeMovementCosts;
		RegularBridgeMovementCosts = NULL;
	}
#endif

	MapCellStride = dimensions.Height + dimensions.Width + 1;
	int count = MapCellStride * MapCellStride;
#ifdef RA2_MODERN_BUILD
	RegularBridgeVisited = new int[count]();
	RegularVisited = new int[count]();
#else
	RegularBridgeVisited = new int[count];
	RegularVisited = new int[count];
#endif
	RegularMovementCosts = new float[count];
	RegularBridgeMovementCosts = new float[count];

	AStarFacingToOffset[FACING_N]	= -MapCellStride;
	AStarFacingToOffset[FACING_NE]	= 1 - MapCellStride;
	AStarFacingToOffset[FACING_E]	= +1;
	AStarFacingToOffset[FACING_SE]	= MapCellStride + 1;
	AStarFacingToOffset[FACING_S]	= +MapCellStride;
	AStarFacingToOffset[FACING_SW]	= MapCellStride - 1;
	AStarFacingToOffset[FACING_W]	= -1;
	AStarFacingToOffset[FACING_NW]	= -1 - MapCellStride;
#ifdef RA2_MODERN_BUILD
	if (this == &Search) {
		MTPathfinder::Notify_Map_Reset();
	}
#endif
}

// FUNCTION: GAMEMD 0x0042ACF0
void AStarClass::Apply_Path_Collision_Avoidance(FootClass * foot)
{
	if (IsAvoidPathCollision) {
		Cell current_cell = foot->Get_Cell();
		CellClass * current_cell_ptr = &Map[current_cell];
		CellClass * next_cell_ptr = &Map[::Adjacent_Cell(current_cell, foot->PrimaryFacing.Current().As_Dir8())];
#ifdef RA2_MODERN_BUILD
		if (MTContext != NULL) {
			MTContext->Record_Cell(current_cell_ptr);
			MTContext->Record_Cell(next_cell_ptr);
		}
#endif

		FootClass * blocker;
		bool on_bridge;
		if (next_cell_ptr->IsUnderBridge && (abs(current_cell_ptr->Height - next_cell_ptr->Height) > 3 || foot->IsOnBridge)) {
#ifdef RA2_MODERN_BUILD
			blocker = (FootClass *)First_Cell_Occupier(next_cell_ptr, true);
#else
			blocker = (FootClass *)next_cell_ptr->Cell_Bridge_Occupier();
#endif
			on_bridge = true;
		} else {
#ifdef RA2_MODERN_BUILD
			blocker = (FootClass *)First_Cell_Occupier(next_cell_ptr, false);
#else
			blocker = (FootClass *)next_cell_ptr->Cell_Occupier();
#endif
			on_bridge = false;
		}
		if (blocker == NULL) {
			blocker = Find_Moving_Blocker(next_cell_ptr->CellID, next_cell_ptr->Height + (on_bridge ? BRIDGE_CELL_HEIGHT : 0));
		}

		bool marked_path = false;
		const TechnoTypeClass * foot_type = foot->TClass;

		while (blocker != NULL) {
			if (blocker->RTTI == RTTI_UNIT || blocker->RTTI == RTTI_INFANTRY) {

				int index = 0;
				Cell blocker_cell = blocker->LastPathingCell;
				const TechnoTypeClass * blocker_type = blocker->TClass;

				if (Avoidance == AVOIDANCE_HARD || (foot_type != blocker_type && foot_type->MaxSpeed > blocker_type->MaxSpeed && Map.In_Local_Radar(blocker_cell, true))) {
					if (blocker->RTTI == RTTI_UNIT) {
						if (blocker->Path[0] == FACING_NONE || blocker->Path[1] == FACING_NONE) {
#ifdef RA2_MODERN_BUILD
							blocker = (FootClass *)Next_Cell_Occupier(blocker);
#else
							blocker = (FootClass *)blocker->Next;
#endif
							continue;
						}
					} else {
						if (blocker->Path[0] == FACING_NONE || blocker->Path[1] == FACING_NONE || blocker->Path[2] == FACING_NONE) {
#ifdef RA2_MODERN_BUILD
							blocker = (FootClass *)Next_Cell_Occupier(blocker);
#else
							blocker = (FootClass *)blocker->Next;
#endif
							continue;
						}
					}
				} else {
#ifdef RA2_MODERN_BUILD
					blocker = (FootClass *)Next_Cell_Occupier(blocker);
#else
					blocker = (FootClass *)blocker->Next;
#endif
					continue;
				}

				marked_path = true;
#ifdef RA2_MODERN_BUILD
				while (index < ARRAY_SIZE(blocker->Path) && blocker->Path[index] != FACING_NONE) {
#else
				while (blocker->Path[index] != FACING_NONE && index < ARRAY_SIZE(blocker->Path)) {
#endif
					FacingType facing = blocker->Path[index];
#ifdef RA2_MODERN_BUILD
					if (MTContext != nullptr && facing == TUNNEL) MTContext->Record_Cell(&Map[blocker_cell]);
#endif
					blocker_cell = Next_Cell(blocker_cell, facing);
#ifdef RA2_MODERN_BUILD
					CellClass & bcell = Map[blocker_cell];
					if (MTContext != NULL) {
						MTContext->Record_Cell(&bcell);
						MTContext->Toggle_Predicted_Cell(&bcell);
					} else {
						bcell.IsPredictedPath = !bcell.IsPredictedPath;
					}
#else
					Map[blocker_cell].IsPredictedPath = !Map[blocker_cell].IsPredictedPath;
#endif
					index++;
				}
			}
#ifdef RA2_MODERN_BUILD
			blocker = (FootClass *)Next_Cell_Occupier(blocker);
#else
			blocker = (FootClass *)blocker->Next;
#endif
		}

		if (!marked_path && Avoidance == AVOIDANCE_SOFT) {
			Avoidance = AVOIDANCE_NONE;
			return;
		}

		for (int x = -2; x < 3; x++) {
			for (int y = -2; y < 3; y++) {
				Cell cell = Cell(next_cell_ptr->Fetch_CellID() + Cell(x, y));
				CellClass * cellptr = &Map[cell];
#ifdef RA2_MODERN_BUILD
				if (MTContext != NULL) {
					MTContext->Record_Cell(cellptr);
				}
#endif
				if (cellptr->Flag.Composite && cellptr->Fetch_CellID() != current_cell) {
#ifdef RA2_MODERN_BUILD
					if (MTContext != NULL) {
						MTContext->Toggle_Predicted_Cell(cellptr);
					} else {
						cellptr->IsPredictedPath = !cellptr->IsPredictedPath;
					}
#else
					cellptr->IsPredictedPath = !cellptr->IsPredictedPath;
#endif
				}
			}
		}

#ifdef RA2_MODERN_BUILD
		if (MTContext != NULL) {
			MTContext->Toggle_Predicted_Cell(next_cell_ptr);
		} else {
			next_cell_ptr->IsPredictedPath = !next_cell_ptr->IsPredictedPath;
		}
#else
		next_cell_ptr->IsPredictedPath = !next_cell_ptr->IsPredictedPath;
#endif
	}
}

// FUNCTION: GAMEMD 0x0042B080
FootClass * AStarClass::Find_Moving_Blocker(Cell const & cell, int cell_height)
{
	Coord coord = Coord(cell, 0);
	coord.Z = cell_height * LEVEL_LEPTON_H;
	for (int y = -2; y < 3; y++) {
		for (int x = -2; x < 3; x++) {
			CellClass & neighbor = Map[Cell(x,y) + cell];
#ifdef RA2_MODERN_BUILD
			if (MTContext != NULL) {
				MTContext->Record_Cell(&neighbor);
			}
			FootClass * occupier = (FootClass *)First_Cell_Occupier(&neighbor, neighbor.IsUnderBridge && abs(neighbor.Height - cell_height) > 2);
#else
			FootClass * occupier = (FootClass *)neighbor.Cell_Occupier(neighbor.IsUnderBridge && abs(neighbor.Height - cell_height) > 2);
#endif
			while (occupier != NULL) {
				if (occupier->Is_Foot()) {
					if (occupier->Locomotion->Is_Moving_Here(coord)) {
						return(occupier);
					}
				}
#ifdef RA2_MODERN_BUILD
				occupier = (FootClass *)Next_Cell_Occupier(occupier);
#else
				occupier = (FootClass *)occupier->Next;
#endif
			}
		}
	}
	return(NULL);
}

// FUNCTION: GAMEMD 0x0042B1C0
int Map_Cell_Index(Cell const & cell)
{
	return(((cell.X - cell.Y + Map.PlayRect.Width - 1) >> 1) + Map.PlayRect.Width * (cell.X - Map.PlayRect.Width + cell.Y - 1));
}

// FUNCTION: GAMEMD 0x0042B1F0
int Map_Cell_Count(void)
{
	return((2 * Map.PlayRect.Width) * (Map.PlayRect.Height + 4));
}

// FUNCTION: GAMEMD 0x0042B210
void AStarClass::Cut_Corners(PathStruct * path, FootClass * foot)
{
	int max_len = path->Length;

	max_len--;

	FacingType leg2_dir = FACING_NONE;

	unsigned int * heights = path->Height;
	FacingType * moves = path->Command;
	Cell source = path->Start;

	int leg1_start = 0;
	int leg2_start = 0;

	bool found_corner = false;

	int leg1_len = 0;
	int leg2_len = 0;

	Cell start_cell = source;
	Cell cursor_cell = source;

	FacingType leg1_dir = FACING_NONE;

	while (leg1_start + leg1_len < max_len && leg2_start + leg2_len < max_len) {

		if (!found_corner) {
			FacingType move_dir = moves[leg1_start + leg1_len];
			FacingType turn = Facing_Sub(move_dir, leg1_dir);

			if (move_dir == leg1_dir) {
				leg1_len++;

			} else if ((turn == FACING_90 || turn == FACING_270) && leg1_dir != FACING_NONE && leg1_dir != TUNNEL && move_dir != TUNNEL) {
				found_corner = true;
				leg2_dir = move_dir;
				leg2_len = 1;
				leg2_start = leg1_start + leg1_len;

			} else {
				leg1_start += leg1_len;
				leg1_len = 1;

				leg1_dir = (move_dir & 1) ? move_dir : FACING_NONE;
				start_cell = cursor_cell;
			}

			cursor_cell = Next_Cell(cursor_cell, move_dir);

		} else if (moves[leg2_len + leg2_start] == leg2_dir) {
			leg2_len++;

		} else {
			leg1_start += Try_Diagonal_Shortcut(foot, &moves[leg1_start], &heights[leg1_start], leg1_len, leg2_len, start_cell);
			leg1_len = 1;
			found_corner = false;

			cursor_cell = start_cell + AdjacentCell[(int)moves[leg1_start] & 0x07];
			leg1_dir = moves[leg1_start];
		}
	}

	if (found_corner) {
		Try_Diagonal_Shortcut(foot, &moves[leg1_start], &heights[leg1_start], leg1_len, leg2_len, start_cell);
	}
}

// FUNCTION: GAMEMD 0x0042B420
int AStarClass::Try_Diagonal_Shortcut(FootClass * foot, FacingType * moves, unsigned int * heights, int initial_first_leg_length, int initial_second_leg_length, Cell & cell)
{
	int first_leg_length = initial_first_leg_length;
	int second_leg_length = initial_second_leg_length;
	bool is_blocked;
	FacingType second_leg_direction = moves[first_leg_length];
	FacingType first_leg_direction = moves[0];
	FacingType diagonal_direction = FacingType((first_leg_direction + second_leg_direction) >> 1);

	if (diagonal_direction + FACING_45 != second_leg_direction
	&& diagonal_direction + FACING_45 != first_leg_direction) {
		diagonal_direction = FACING_N;
	}

	if (first_leg_direction == TUNNEL || second_leg_direction == TUNNEL) {
		int total_length = first_leg_length + second_leg_length;
		cell = Follow_Path2(cell, total_length, moves);
		return(total_length);
	}

	Cell diagonal_start_cell = cell;

	int max_diagonal_length = second_leg_length;
	second_leg_length = first_leg_length < max_diagonal_length ? first_leg_length : max_diagonal_length;
	if (second_leg_length < first_leg_length) {
		diagonal_start_cell = Follow_Path(diagonal_start_cell, first_leg_length - second_leg_length, moves);
	}

	double threat_avoidance = foot->Threat_Avoidance_Value();
	HouseClass * house = foot->House;
#ifdef RA2_MODERN_BUILD
	bool const tiered_recording = (Classify_MT_Native_Foot(foot) != MTNativeFootKind::None)
		&& (MTContext == NULL || MTContext->Recorded == NULL || MTContext->WallOnlyOverlayData);
#endif

	while (second_leg_length > 0) {
		int moves_remaining = second_leg_length * 2;
		is_blocked = false;
#ifdef RA2_MODERN_BUILD
		if (MTContext != NULL && tiered_recording) {
			MTContext->Record_Cell(&Map[diagonal_start_cell]);
		}
#endif
		Cell scan_cell = Adjacent_Cell(diagonal_start_cell, diagonal_direction);
		int leg_total = first_leg_length + second_leg_length;
		int scan_height = heights[leg_total - moves_remaining];
		CellClass * scan_cell_ptr = &Map[scan_cell];

		while (!is_blocked && moves_remaining > 0) {
#ifdef RA2_MODERN_BUILD
			if (MTContext != NULL) {
				if (tiered_recording) {
					MTContext->Record_Cell(scan_cell_ptr);
				} else {
					MTContext->Record_Cell_And_Neighbors(scan_cell_ptr);
				}
			}
			is_blocked = foot->Can_Enter_Cell(scan_cell_ptr, diagonal_direction, scan_height) != MOVE_OK
			|| Is_Cell_Predicted_Path(scan_cell_ptr)
			|| Map.GetThreatPosed(diagonal_start_cell, house) * threat_avoidance >= 1.0;
#else
			is_blocked = foot->Can_Enter_Cell(scan_cell_ptr, diagonal_direction, scan_height) != MOVE_OK
			|| scan_cell_ptr->IsPredictedPath
			|| Map.Cell_Threat(diagonal_start_cell, *house) * threat_avoidance >= 1.0;
#endif

			moves_remaining--;

			scan_cell = Adjacent_Cell(scan_cell, diagonal_direction);
			scan_cell_ptr = &Map[scan_cell];

			scan_height = (scan_height - scan_cell_ptr->Height == BRIDGE_CELL_HEIGHT && scan_cell_ptr->IsUnderBridge)
			? scan_cell_ptr->Height + BRIDGE_CELL_HEIGHT
			: scan_cell_ptr->Height;

		}

		if (!is_blocked) {
			FacingType * diagonal_moves = &moves[first_leg_length - second_leg_length];
			int diagonal_count = 2 * second_leg_length;
			for (int move_index = 0; move_index < diagonal_count; move_index++) {
				diagonal_moves[move_index] = diagonal_direction;
			}

			cell = Follow_Path(cell, first_leg_length - second_leg_length, moves);
			return(first_leg_length - second_leg_length);
		}

		diagonal_start_cell = Adjacent_Cell(diagonal_start_cell, first_leg_direction);
		second_leg_length--;
	}

	cell = Follow_Path2(cell, first_leg_length, moves);
	return(first_leg_length);
}

// FUNCTION: GAMEMD 0x0042B7F0
void AStarClass::Optimize_Moves(PathStruct * path, FootClass * foot)
{
	int splice_index;
	Cell splice_cell;
	FacingType * moves = path->Command;
	int max_len = path->Length;
	max_len--;
	int scan_index = 0;
	int prev_turn_index = 0;
	Cell cursor_cell = path->Start;
	unsigned int * heights = path->Height;
	int index;
	int last_turn_index = 0;
	int max_axis;
	int max_axis_extent = 0;
	Cell path_offset(0, 0);
	Cell last_turn_cell(0, 0);
	int max_dev_x = 0;
	int max_dev_y = 0;
	Cell candidate_offset(0, 0);
	while (scan_index < max_len && scan_index < 20) {
		FacingType move = moves[scan_index];
		FacingType step = moves[scan_index];

		if (step == TUNNEL) {
			cursor_cell = Adjacent_Cell(cursor_cell, FACING_N);
			path_offset = Cell(0, 0);
			scan_index++;
			prev_turn_index = scan_index;
			max_axis_extent = 0;
			max_dev_x = 0;
			max_dev_y = 0;
			candidate_offset = Cell(0, 0);
			last_turn_index = scan_index;
			last_turn_cell = Cell(0, 0);
			continue;
		}

		if (move == EMPTY) {
			scan_index++;
			continue;
		}

		Cell new_offset = Cell(path_offset + AdjacentCell[(int)move & 7]);
		Cell new_candidate_offset = AdjacentCell[(int)move & 7] + candidate_offset;
		if (abs(new_candidate_offset.X) >= max_dev_x && abs(new_candidate_offset.Y) >= max_dev_y) {

			candidate_offset = new_candidate_offset;

			max_dev_x = abs(new_candidate_offset.X);
			max_dev_y = abs(new_candidate_offset.Y);

			max_axis = max(abs(new_offset.X), abs(new_offset.Y));

			cursor_cell = Adjacent_Cell(cursor_cell, step);
			if (max_axis_extent < max_axis) {
				max_axis_extent = max_axis;
			} else {
				splice_cell = cursor_cell;
				Splice_Path(moves, scan_index, prev_turn_index, splice_index, splice_cell);

				Plot_Straight_Line(&moves[splice_index], scan_index - splice_index + 1, splice_cell,
				Cell(cursor_cell - splice_cell), foot, heights[splice_index], false);
			}

			path_offset = new_offset;
			++scan_index;
		} else {
			if (last_turn_cell == Cell(0, 0)) {
				max_dev_x = 0;
				max_dev_y = 0;
				last_turn_cell = cursor_cell;
				last_turn_index = scan_index;
				candidate_offset = Cell(0, 0);
			} else {
				prev_turn_index = last_turn_index;
				path_offset = last_turn_cell - cursor_cell;
				max_dev_x = 0;
				max_dev_y = 0;
				candidate_offset = Cell(0, 0);
				max_axis_extent = max(abs(path_offset.X), abs(path_offset.Y));
				last_turn_cell = cursor_cell;
				last_turn_index = scan_index;
			}
		}
	}
	if (last_turn_cell != Cell(0, 0)) {
		Cell diff = cursor_cell - last_turn_cell;
		max_axis = max(abs(diff.X), abs(diff.Y));
		if ((scan_index - last_turn_index - 1) > max_axis) {
			scan_index--;
			splice_cell = cursor_cell;
			Splice_Path(moves, scan_index, last_turn_index, splice_index, splice_cell);

			Plot_Straight_Line(&moves[splice_index], scan_index - splice_index + 1, splice_cell,
				Cell(cursor_cell - splice_cell), foot, heights[splice_index], true);
		}
	}
	index = 0;
	int new_len = 0;
	FacingType dir = moves[index];
	while (dir != END && index < max_len) {
		if (dir != EMPTY) {
			moves[new_len++] = moves[index];
		}
		dir = moves[++index];
	}
	int fill = new_len;
	while (fill < path->Length + 1) {
		moves[fill++] = END;
	}

	path->Length = new_len + 1;
}

// FUNCTION: GAMEMD 0x0042BCA0
void AStarClass::Splice_Path(FacingType * moves, int start_index, int end_index, int & splice_index, Cell & cell)
{
	int max_radius = 0;

	Cell displacement;
	displacement.X = 0;
	displacement.Y = 0;

	int cur_index = start_index;
	Cell base = cell;
	bool found = false;

	while (cur_index >= end_index) {
		if (moves[cur_index] == EMPTY) {
			cur_index--;
		} else {
			FacingType back = Facing_Sub(moves[cur_index], 4);
			displacement = ::Adjacent_Cell(displacement, back);
			base = ::Adjacent_Cell(base, back);
			int abs_y = abs(displacement.Y);
			int abs_x = abs(displacement.X);
			int radius = MAX(abs_x, abs_y);
			if (radius > max_radius) {
				if (found) {
					splice_index = cur_index + 1;
					cell = ::Adjacent_Cell(base, Facing_Sub(back, 4));
					return;
				}
				max_radius = radius;
			} else {
				found = true;
			}
			cur_index--;
		}
	}

	splice_index = end_index;
	cell = base;
	return;
}

// FUNCTION: GAMEMD 0x0042BE20
bool AStarClass::Plot_Straight_Line(FacingType * moves, int move_count, Cell const & from, Cell const & to, FootClass * foot, int cell_height, bool fearless)
{
	int first_dist;
	int second_dist;
	int tries = 0;

	const int x = to.X;
	const int y = to.Y;

	FacingType first_dir;
	if (to.X < 0) {
		first_dir = to.Y < 0 ? FACING_NW : FACING_SW;
	} else {
		first_dir = to.Y < 0 ? FACING_NE : FACING_SE;
	}

	const int sub_xy = (int)to.X - (int)to.Y;
	const int sum_xy = (int)to.X + (int)to.Y;

	FacingType second_dir;
	if (sub_xy > 0) {
		second_dir = sum_xy > 0 ? FACING_E : FACING_N;
	} else {
		second_dir = sum_xy > 0 ? FACING_S : FACING_W;
	}

	int y_dist = abs(y);
	int x_dist = abs(x);

	first_dist = MIN(x_dist, y_dist);
	second_dist = MAX(x_dist, y_dist) - first_dist;

	double avoidance = foot->Threat_Avoidance_Value();
	int threats = 0;
	HouseClass * house = foot->House;
	bool avoid_threats = avoidance > 0.00001;

	bool blocked = false;
#ifdef RA2_MODERN_BUILD
	bool const tiered_recording = (Classify_MT_Native_Foot(foot) != MTNativeFootKind::None)
		&& (MTContext == NULL || MTContext->Recorded == NULL || MTContext->WallOnlyOverlayData);
#endif

	while (tries < 2) {

		threats = 0;

		if (first_dist != 0) {
			int height = cell_height;

			blocked = false;
			Cell current = from;
#ifdef RA2_MODERN_BUILD
			if (MTContext != NULL && tiered_recording) {
				MTContext->Record_Cell(&Map[from]);
			}
#endif
			int count1 = first_dist;
			int count2 = second_dist;

			while (count1 > 0 && !blocked) {

				current = current + AdjacentCell[(int)first_dir & 7];
				CellClass * cellptr = &Map[current];
#ifdef RA2_MODERN_BUILD
				if (MTContext != NULL) {
					if (tiered_recording) {
						MTContext->Record_Cell(cellptr);
					} else {
						MTContext->Record_Cell_And_Neighbors(cellptr);
					}
				}
#endif

				if (avoid_threats && Map.GetThreatPosed(current, house) * avoidance >= 0.01) {
					threats++;
				}

#ifdef RA2_MODERN_BUILD
				blocked = foot->Can_Enter_Cell(cellptr, first_dir, height) != MOVE_OK || Is_Cell_Predicted_Path(cellptr) || threats > 3 || (!fearless && threats > 0);
#else
				blocked = foot->Can_Enter_Cell(cellptr, first_dir, height) != MOVE_OK || cellptr->IsPredictedPath || threats > 3 || (!fearless && threats > 0);
#endif
				count1--;

				int step_height = cellptr->Height;

				if (height - step_height == BRIDGE_CELL_HEIGHT) {
					height = step_height + BRIDGE_CELL_HEIGHT;
					if (cellptr->IsUnderBridge) {
						continue;
					}
				}

				height = step_height;
			}

			while (count2 > 0 && !blocked) {

				current = Cell(current + AdjacentCell[(int)second_dir & 7]);
				CellClass * cellptr = &Map[current];
#ifdef RA2_MODERN_BUILD
				if (MTContext != NULL) {
					if (tiered_recording) {
						MTContext->Record_Cell(cellptr);
					} else {
						MTContext->Record_Cell_And_Neighbors(cellptr);
					}
				}
#endif

				if (avoid_threats && Map.GetThreatPosed(current, house) * avoidance >= 0.01) {
					threats++;
				}

#ifdef RA2_MODERN_BUILD
				blocked = foot->Can_Enter_Cell(cellptr, second_dir, height) != MOVE_OK || Is_Cell_Predicted_Path(cellptr) || threats > 3 || (!fearless && threats > 0);
#else
				blocked = foot->Can_Enter_Cell(cellptr, second_dir, height) != MOVE_OK || cellptr->IsPredictedPath || threats > 3 || (!fearless && threats > 0);
#endif
				count2--;

				int step_height = cellptr->Height;

				if (height - step_height == BRIDGE_CELL_HEIGHT) {
					height = step_height + BRIDGE_CELL_HEIGHT;
					if (cellptr->IsUnderBridge) {
						continue;
					}
				}

				height = step_height;
			}
		}

		if (first_dist == 0 || blocked) {
			swap(second_dir, first_dir);
			swap(second_dist, first_dist);
		} else {
			int i;
			for (i = 0; i < first_dist; i++) {
				moves[i] = first_dir;
			}
			for (i = 0; i < second_dist; i++) {
				moves[first_dist + i] = second_dir;
			}
			for (i = 0; i < move_count - first_dist - second_dist; i++) {
				moves[first_dist + second_dist + i] = EMPTY;
			}
			return(true);
		}
		tries++;
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0042C1C0
void AStarClass::Reset(void)
{
#ifdef RA2_MODERN_BUILD
	for (int i = 0; i < ARRAY_SIZE(HierOnPath); i++) {
		delete[] HierOnPath[i];
		delete[] ModernHierStates[i];
		int const count = Map.SubzoneTrackingEntryCount[i] > 0 ? Map.SubzoneTrackingEntryCount[i] : 1;
		HierOnPath[i] = new int[count]();
		ModernHierStates[i] = new ModernHierState[count]();
	}
	if (this == &Search) {
		MTPathfinder::Notify_Map_Reset();
	}
#else
	int j;

	for (int i = 0; i < ARRAY_SIZE(HierOnPath); i++) {
		if (HierOnPath[i] != NULL) {
			delete[] HierOnPath[i];
		}
		int * final_ids = new int[Map.SubzoneTrackingEntryCount[i]];
		HierOnPath[i] = final_ids;
		for (j = Map.SubzoneTrackingEntryCount[i] - 1; j >= 0; j--) {
			final_ids[j] = 0;
		}

		if (HierOpened[i] != NULL) {
			delete[] HierOpened[i];
		}
		int * working_ids = new int[Map.SubzoneTrackingEntryCount[i]];
		HierOpened[i] = working_ids;
		for (j = Map.SubzoneTrackingEntryCount[i] - 1; j >= 0; j--) {
			working_ids[j] = 0;
		}

		if (HierCosts[i] != NULL) {
			delete[] HierCosts[i];
		}
		float * costs = new float[Map.SubzoneTrackingEntryCount[i]];
		HierCosts[i] = costs;
		for (j = Map.SubzoneTrackingEntryCount[i] - 1; j >= 0; j--) {
			costs[j] = 0;
		}
	}
#endif
}

// FUNCTION: GAMEMD 0x0042C290
bool AStarClass::Find_Path_Hierarchical(Cell const & from, Cell const & to, MZoneType mzone, FootClass const * foot)
{
#ifdef RA2_MODERN_BUILD
	int const * const pass_table = (int const *)MZonePassability[mzone];
	double const threat_avoidance = foot != NULL ? foot->Threat_Avoidance_Value() : 0.0;
	HouseClass * const house = foot != NULL ? foot->House : NULL;
	bool const avoid_threats = threat_avoidance > 0.00001;

	CellSubzoneStruct const & start_cell_subzones = Map.CellSubzones[Map.Get_Cell_Zone_Index(from)];
	CellSubzoneStruct const & end_cell_subzones = Map.CellSubzones[Map.Get_Cell_Zone_Index(to)];
	int const unique_id = UniqueID;

	for (int subzone_level = SUBZONE_COARSE; subzone_level >= SUBZONE_FINE; subzone_level--) {
		ModernHierHeapCount = 0;

		int const start_subzone = start_cell_subzones.SubzoneID[subzone_level];
		int const end_subzone = end_cell_subzones.SubzoneID[subzone_level];

		bool const is_coarse = subzone_level == SUBZONE_COARSE;
		int const * const coarser_final_ids = !is_coarse ? HierOnPath[subzone_level + 1] : NULL;

		int * const final_ids = HierOnPath[subzone_level];
		ModernHierState * const states = ModernHierStates[subzone_level];
		final_ids[start_subzone] = unique_id;
		final_ids[end_subzone] = unique_id;

		if (start_subzone == end_subzone) {
			if (subzone_level == SUBZONE_FINE) {
				AStarHierarchicalNode * node = &HierNodePool[0];
				node->Depth = 0;
				node->SubzoneID = start_subzone;
			}
			HierSubzonePath[subzone_level][0] = start_subzone;
			HierSubzonePathCount[subzone_level] = 1;
		} else {
			int node_count = 0;
			AStarHierarchicalNode * start_node = &HierNodePool[0];
			start_node->ParentIndex = -1;
			start_node->SubzoneID = start_subzone;
			start_node->Score = 0.0f;
			start_node->Depth = 0;

			Insert_Modern_Heap(ModernHierHeap, ModernHierHeapCount, 10000, 0.0f, 0u);
			node_count++;
			states[start_subzone] = {unique_id, 0.0f};

			int best_index = Extract_Min_Hier_Node();
			bool const no_banned_edges = HierBannedEdges[subzone_level].Count() == 0;
			SubzoneTrackingStruct * const level_tracking = &Map.SubzoneTracking[subzone_level][0];

			while (best_index >= 0) {
				AStarHierarchicalNode const & best_node = HierNodePool[best_index];
				int const from_subzone = best_node.SubzoneID;
				if (from_subzone == end_subzone) {
					break;
				}

				float const base_score = best_node.Score;
				int const next_depth = best_node.Depth + 1;
				SubzoneConnectionStruct const * const connection = &level_tracking[from_subzone].Connections[0];
				int const conn_count = level_tracking[from_subzone].Connections.Count();
				for (int conn_idx = 0; conn_idx < conn_count; conn_idx++) {
					int threat = 0;
					int const to_subzone = connection[conn_idx].SubzoneID;
					bool const is_cross_block = connection[conn_idx].IsCrossBlock;
					SubzoneTrackingStruct const & to_track = level_tracking[to_subzone];
					PassabilityType const passability = to_track.Passability;
					int const to_coarser_subzone = to_track.ParentSubzoneID;

					if (avoid_threats) {
						threat = Map.Region_Threat(house, subzone_level, from_subzone, to_subzone) * threat_avoidance;
					}

					double const extra_score = is_cross_block ? 0.001 : 0.0;
					static const float _passability_scores[PASSABLE_COUNT] = {1.0, 0.0, 0.0, 1.0, 1.0, 0.0, 1.0, 1.0};
					float const score = _passability_scores[passability] + base_score + (double)threat + extra_score;

					ModernHierState & to_state = states[to_subzone];
					if ((to_state.Opened != unique_id || to_state.Cost > score)
						&& (is_coarse || coarser_final_ids[to_coarser_subzone] == unique_id || passability == PASSABLE_CRUSH)
						&& pass_table[passability] == TRAVERSAL_PASSABLE) {
						if (no_banned_edges || !Subzone_Edge_Banned(from_subzone, to_subzone, subzone_level)) {
							if (node_count >= 10000) {
								break;
							}
							AStarHierarchicalNode * new_node = &HierNodePool[node_count];
							new_node->ParentIndex = best_index;
							new_node->SubzoneID = to_subzone;
							new_node->Score = score;
							new_node->Depth = next_depth;
							Insert_Modern_Heap(ModernHierHeap, ModernHierHeapCount, 10000, score, static_cast<std::uint32_t>(node_count));
							to_state = {unique_id, score};
							node_count++;
						}
					}
				}
				best_index = Extract_Min_Hier_Node();
			}

			if (best_index < 0) {
				return(false);
			}

			AStarHierarchicalNode const * best_node = &HierNodePool[best_index];
			AStarHierarchicalNode const * tail_node = best_node;
			while (best_node->ParentIndex != -1) {
				final_ids[best_node->SubzoneID] = unique_id;
				best_node = &HierNodePool[best_node->ParentIndex];
			}

			int path_count = tail_node->Depth + 1;
			if (path_count > (int)ARRAY_SIZE(HierSubzonePath[0])) {
				return(false);
			}
			HierSubzonePathCount[subzone_level] = path_count;
			path_count--;
			while (path_count > 0) {
				HierSubzonePath[subzone_level][path_count] = tail_node->SubzoneID;
				tail_node = &HierNodePool[tail_node->ParentIndex];
				path_count--;
			}

			HierSubzonePath[subzone_level][0] = tail_node->SubzoneID;
		}
	}
	return(true);
#else
	int *pass_table = (int *)MZonePassability[mzone];

	double threat_avoidance = foot != NULL ? foot->Threat_Avoidance_Value() : threat_avoidance = 0.0;

	HouseClass * house = foot != NULL ? foot->House : NULL;

	bool avoid_threats = threat_avoidance > 0.00001;

	for (int subzone_level = SUBZONE_COARSE; subzone_level >= SUBZONE_FINE; subzone_level--) {
		HierQueue->Clear();

		CellSubzoneStruct & start_cell_subzones = Map.CellSubzones[Map.Get_Cell_Zone_Index(from)];
		int start_subzone = start_cell_subzones.SubzoneID[subzone_level];
		CellSubzoneStruct & end_cell_subzones = Map.CellSubzones[Map.Get_Cell_Zone_Index(to)];
		int end_subzone = end_cell_subzones.SubzoneID[subzone_level];

		bool is_coarse = subzone_level == SUBZONE_COARSE;
		int * coarser_final_ids;
		if (!is_coarse) {
			coarser_final_ids = HierOnPath[subzone_level + 1];
		} else {
			coarser_final_ids = NULL;
		}

		int * final_ids = HierOnPath[subzone_level];
		int * working_ids = HierOpened[subzone_level];
		float * costs = HierCosts[subzone_level];
		final_ids[start_subzone] = UniqueID;
		final_ids[end_subzone] = UniqueID;

		if (start_subzone == end_subzone) {
			if (subzone_level == SUBZONE_FINE) {
				AStarHierarchicalNode * node = &HierNodePool[0];
				node->Depth = 0;
				node->SubzoneID = start_subzone;
			}
			HierSubzonePath[subzone_level][0] = start_subzone;
			HierSubzonePathCount[subzone_level] = 1;
		} else {
			int node_count = 0;
			AStarHierarchicalNode * start_node = &HierNodePool[0];
			start_node->ParentIndex = -1;
			start_node->SubzoneID = start_subzone;
			start_node->Score = 0.0;
			start_node->Depth = 0;

			HierQueue->Insert(*start_node);
			node_count++;
			working_ids[start_subzone] = UniqueID;
			costs[start_subzone] = 0.0;

			AStarHierarchicalNode * best_node = HierQueue->Extract_Min();
			bool no_banned_edges = HierBannedEdges[subzone_level].Count() == 0;

			while (best_node != NULL) {
				int from_subzone = best_node->SubzoneID;
				if (from_subzone == end_subzone) {
					break;
				}

				SubzoneConnectionStruct * connection = &Map.SubzoneTracking[subzone_level][from_subzone].Connections[0];

				int conn_count = Map.SubzoneTracking[subzone_level][from_subzone].Connections.Count();
				for (int conn_idx = 0; conn_idx < conn_count; conn_idx++) {
					int threat = 0;
					int to_subzone = connection[conn_idx].SubzoneID;
					bool is_cross_block = connection[conn_idx].IsCrossBlock;
					PassabilityType passability = Map.SubzoneTracking[subzone_level][to_subzone].Passability;
					int to_coarser_subzone = Map.SubzoneTracking[subzone_level][to_subzone].ParentSubzoneID;

					if (avoid_threats) {
						threat = Map.Region_Threat(house, subzone_level, from_subzone, to_subzone) * threat_avoidance;
					}

					double extra_score = is_cross_block ? 0.001 : 0.0;

					static const float _passability_scores[PASSABLE_COUNT] = {1.0, 0.0, 0.0, 1.0, 1.0, 0.0, 1.0, 1.0};
					float score = _passability_scores[passability] + best_node->Score + (double)threat + extra_score;

					if ((working_ids[to_subzone] != UniqueID || costs[to_subzone] > score) && (is_coarse || coarser_final_ids[to_coarser_subzone] == UniqueID || passability == PASSABLE_CRUSH) && pass_table[passability] == TRAVERSAL_PASSABLE) {
						if (no_banned_edges || !Subzone_Edge_Banned(from_subzone, to_subzone, subzone_level)) {
							AStarHierarchicalNode * new_node = &HierNodePool[node_count];
							new_node->ParentIndex = best_node - HierNodePool;
							new_node->SubzoneID = to_subzone;
							new_node->Score = score;
							new_node->Depth = best_node->Depth + 1;
							HierQueue->Insert(*new_node);
							working_ids[to_subzone] = UniqueID;
							costs[to_subzone] = score;
							node_count++;
						}
					}
				}
				best_node = HierQueue->Extract_Min();
			}

			if (best_node == NULL) {
				return(false);
			}

			AStarHierarchicalNode * tail_node = best_node;
			while (best_node->ParentIndex != -1) {
				final_ids[best_node->SubzoneID] = UniqueID;
				best_node = &HierNodePool[best_node->ParentIndex];
			}

			int path_count = tail_node->Depth + 1;
			HierSubzonePathCount[subzone_level] = path_count;
			path_count--;
			while (path_count > 0) {
				HierSubzonePath[subzone_level][path_count] = tail_node->SubzoneID;
				tail_node = &HierNodePool[tail_node->ParentIndex];
				path_count--;
			}

			HierSubzonePath[subzone_level][0] = tail_node->SubzoneID;
		}
	}
	return(true);
#endif
}

// FUNCTION: GAMEMD 0x0042C900
PathStruct * AStarClass::Find_Path(Cell const & from, Cell const & to, FootClass * foot, FacingType * moves, int max_loops, MZoneType mzone, ObstacleAvoidanceType avoidance)
{
#ifdef RA2_MODERN_BUILD
	AStarMTContext::ThreadScope mt_scope(MTContext);
#endif
	int i;

	IsHSEnabled = true;

	Clear();

	for (i = 0; i < ARRAY_SIZE(HierBannedEdges); i++) {
#ifdef RA2_MODERN_BUILD
		if (HierBannedEdges[i].Count() != 0) {
			HierBannedEdges[i].Clear();
		}
#else
		HierBannedEdges[i].Clear();
#endif
	}

	Avoidance = avoidance;

	CellClass * from_ptr = &Map[from];
	CellClass * to_ptr = &Map[to];

	int from_zone = Map.Get_Cell_Zone(&from, mzone != MZONE_NONE ? mzone : foot->TClass->MZone, foot->IsOnBridge);
	int to_zone = Map.Get_Cell_Zone(&to,  mzone != MZONE_NONE ? mzone : foot->TClass->MZone, Map[to].IsUnderBridge);

	Cell hs_from = Map.Get_Bridge_Zone_Connection_Cell(from_ptr, foot->IsOnBridge);
	Cell hs_to = Map.Get_Bridge_Zone_Connection_Cell(to_ptr, to_ptr->IsUnderBridge);

	MZoneType move_zone = mzone != MZONE_NONE ? mzone : foot->TClass->MZone;

	if (foot->RTTI == RTTI_INFANTRY) {
		if (((InfantryClass *)foot)->Class->JumpJet) {
			move_zone = MZONE_INFANTRY;
#ifdef RA2_MODERN_BUILD
			if (MTContext == NULL) {
				CLSID clsid;
				IPersistPtr persist(foot->Locomotion);
				persist->GetClassID(&clsid);
			}
#else
			CLSID clsid;
			IPersistPtr persist(foot->Locomotion);
			persist->GetClassID(&clsid);
#endif
		}
	}

	bool with_hs;
	if (foot->TClass->IsTrain) {
		with_hs = false;
	} else if (!foot->IsInPlayfield || foot->Is_Allowed_To_Leave_Map()) {
		with_hs = false;
	} else if (!Map.In_Local_Radar(hs_from) || !Map.In_Local_Radar(hs_to)) {
		with_hs = false;
	} else {
		with_hs = true;
	}

	if (from_zone != to_zone) {
		if (with_hs) {
			return(NULL);
		}
	}

	if (with_hs) {
		if (!Find_Path_Hierarchical(hs_from, hs_to, move_zone, foot)) {
			DebugString("Hierarchical findpath failure: (%d,%d) to (%d, %d)\n", hs_from.X, hs_from.Y, hs_to.X, hs_to.Y);
			with_hs = false;
		}
	}

	PathStruct * path = NULL;

	i = 0;
	int tries = (max_loops == -1) ? 5 : 1;
#ifdef RA2_MODERN_BUILD
	AStarMTContext * const smooth_ctx = (MTContext != NULL && MTContext->SmoothNodeBudget > 0) ? MTContext : NULL;
	if (smooth_ctx != NULL && smooth_ctx->SmoothMaxHierRetries > 0 && smooth_ctx->SmoothMaxHierRetries < tries) {
		tries = smooth_ctx->SmoothMaxHierRetries;
	}
#endif

	while (true) {

		if (!with_hs && hs_from != hs_to) {
			DebugString("Warning.  A* without HS: (%d,%d) to (%d, %d)\n", hs_from.X, hs_from.Y, hs_to.X, hs_to.Y);
		}

#ifdef RA2_MODERN_BUILD
		int regular_loops = max_loops;
		if (smooth_ctx != NULL) {
			int const remaining = smooth_ctx->SmoothNodeBudget - smooth_ctx->SmoothNodesExpanded;
			if (remaining <= 0) {
				smooth_ctx->SmoothNodeCapHit = true;
				break;
			}
			regular_loops = remaining;
		}
		path = Find_Path_Regular(from, to, foot, moves, regular_loops, with_hs);
#else
		path = Find_Path_Regular(from, to, foot, moves, max_loops, with_hs);
#endif
		if (path != NULL) {
			break;
		}
#ifdef RA2_MODERN_BUILD
		if (smooth_ctx != NULL && smooth_ctx->SmoothNodeCapHit) {
			break;
		}
#endif

		if (!with_hs) {
			break;
		}

		int dy = abs(from.Y - to.Y);
		int dx = abs(from.X - to.X);
		if (dx <= dy) {
			dx = dy;
		}

		if (dx > 1) {
			DebugString("Regular findpath failure: (%d,%d) to (%d, %d)\n", hs_from.X, hs_from.Y, hs_to.X, hs_to.Y);
		}

		i++;

		Ban_Blocked_Subzone_Edges(foot);
		Clear();

		with_hs = IsHSEnabled ? true : false;

		if (i >= tries) {
#ifdef RA2_MODERN_BUILD
			if (smooth_ctx != NULL && tries < 5 && with_hs
				&& Find_Path_Hierarchical(hs_from, hs_to, move_zone, foot)) {
				smooth_ctx->SmoothNodeCapHit = true;
			}
#endif
			break;
		}

		if (with_hs) {
			if (!Find_Path_Hierarchical(hs_from, hs_to, move_zone, foot)) {
				break;
			}
		}

	}

	return(path);
}

// FUNCTION: GAMEMD 0x0042CCD0
void AStarClass::Ban_Blocked_Subzone_Edges(FootClass const * foot)
{
	CellSubzoneStruct & subzone = Map.CellSubzones[Map.Get_Cell_Zone_Index(HierLastNodeCell)];

	for (int subzone_level = 0; subzone_level < SUBZONE_COUNT; subzone_level++) {
		unsigned short from_subzone = subzone.SubzoneID[subzone_level];
		DynamicVectorClass<unsigned short> to_subzones;
		to_subzones.Clear();

		if (Map.Build_Reachable_Subzones(&Map[HierLastNodeCell], subzone_level, to_subzones, foot)) {
			CellSubzoneStruct & last_subzone = Map.CellSubzones[Map.Get_Cell_Zone_Index(HierLastNodeCell)];
			unsigned int subzone_id = (unsigned short)last_subzone.SubzoneID[subzone_level];
			Ban_Neighborhood_Subzone_Edges(subzone_id, subzone_level);
			continue;
		}

		for (int j = to_subzones.Count() - 1; j >= 0; j--) {
			Ban_Subzone_Edge(from_subzone, to_subzones[j], subzone_level);
		}
	}
}

// FUNCTION: GAMEMD 0x0042CEB0
bool AStarClass::Subzone_Edge_Banned(unsigned short subzone1, unsigned short subzone2, int subzone_level)
{
	if (subzone2 < subzone1) {
		swap(subzone1, subzone2);
	}
	unsigned int edge = subzone2 | (subzone1 << 16);

	DynamicVectorClass<unsigned int> & edges = HierBannedEdges[subzone_level];
	for (int i = edges.Count() - 1; i >= 0; i--) {
		if (edges[i] == edge) {
			return(true);
		}
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0042CF10
void AStarClass::Ban_Subzone_Edge(unsigned int subzone1, unsigned int subzone2, int subzone_level)
{
	if (subzone1 != subzone2) {
		if (subzone2 < subzone1) {
			swap(subzone2, subzone1);
		}
		unsigned int edge = subzone2 | (subzone1 << 16);
		HierBannedEdges[subzone_level].Add(edge);
	}
}

// FUNCTION: GAMEMD 0x0042CF80
void AStarClass::Ban_Neighborhood_Subzone_Edges(unsigned int subzone, int subzone_level)
{
	int i;
	int j;

	int path_count = HierSubzonePathCount[subzone_level];
	if (path_count <= 1) {
		IsHSEnabled = false;
		return;
	}

	int path_index = -1;
	for (i = 0; i < path_count; i++) {
		if (HierSubzonePath[subzone_level][i] == subzone) {
			path_index = i;
			break;
		}
	}

	if (path_index == -1) {
		IsHSEnabled = false;
	} else {
		unsigned short path_node;
		unsigned short path_neighbor;
		if (path_index == path_count - 1) {
			path_node = HierSubzonePath[subzone_level][path_index];
			path_neighbor = HierSubzonePath[subzone_level][path_index - 1];
		} else {
			path_node = HierSubzonePath[subzone_level][path_index + 1];
			path_neighbor = HierSubzonePath[subzone_level][path_index];
		}

		Ban_Subzone_Edge(path_node, path_neighbor, subzone_level);

		DynamicVectorClass<SubzoneConnectionStruct> & node_conn = Map.SubzoneTracking[subzone_level][path_node].Connections;
		DynamicVectorClass<SubzoneConnectionStruct> & neighbor_conn = Map.SubzoneTracking[subzone_level][path_neighbor].Connections;

		for (j = node_conn.Count() - 1; j >= 0; j--) {
			unsigned short common_subzone = node_conn[j].SubzoneID;
			if (common_subzone != path_neighbor) {
				for (i = neighbor_conn.Count() - 1; i >= 0; i--) {
					if (neighbor_conn[i].SubzoneID == common_subzone) {
						Ban_Subzone_Edge(path_neighbor, common_subzone, subzone_level);
					}
				}
			}
		}
	}
}

// FUNCTION: GAMEMD 0x0042D170
int AStarClass::Test_Cell_Walk(Cell const & from, Cell const & to, FootClass const * foot, bool from_bridge, bool to_bridge, MZoneType mzone)
{
#ifdef RA2_MODERN_BUILD
	if (!from_bridge && !to_bridge && Map.CellSubzones != NULL && Map.CellZoneCount > 0
		&& (foot == NULL || foot->Threat_Avoidance_Value() <= 0.00001)) {
		MZoneType const eff_mzone = (mzone == MZONE_NONE) ? (foot ? foot->TClass->MZone : MZONE_NORMAL) : mzone;
		CellClass * const from_ptr = &Map[from];
		CellClass * const to_ptr = &Map[to];
		Cell const hs_from = Map.Get_Bridge_Zone_Connection_Cell(from_ptr, false);
		Cell const hs_to = Map.Get_Bridge_Zone_Connection_Cell(to_ptr, false);
		int const from_idx = Map.Get_Cell_Zone_Index(hs_from);
		int const to_idx = Map.Get_Cell_Zone_Index(hs_to);
		if (from_idx >= 0 && from_idx < Map.CellZoneCount && to_idx >= 0 && to_idx < Map.CellZoneCount) {
			CellSubzoneStruct const & start_sz = Map.CellSubzones[from_idx];
			CellSubzoneStruct const & end_sz = Map.CellSubzones[to_idx];
			int const radius = MAX(abs(from.X - to.X), abs(from.Y - to.Y));
			if (start_sz.SubzoneID[0] == end_sz.SubzoneID[0]
				&& start_sz.SubzoneID[1] == end_sz.SubzoneID[1]
				&& start_sz.SubzoneID[2] == end_sz.SubzoneID[2]) {
				MTStageProf::Add_Counter(MTProfCounter::WalkCacheHits);
				return radius;
			}

			struct TestWalkCacheSlot {
				std::uint64_t Epoch;
				void const * SubzonesPtr;
				int ZoneCount;
				int SubzoneCounts[SUBZONE_COUNT];
				int MZone;
				short FromSZ[SUBZONE_COUNT];
				short ToSZ[SUBZONE_COUNT];
				int FineNodeCount;
			};
			static thread_local std::array<TestWalkCacheSlot, 8192> cache{};
			std::uint64_t const epoch = MTPathfinder::Graph_Version_Stamp();
			void const * const subzones_ptr = Map.CellSubzones;
			int const zone_count = Map.CellZoneCount;
			int const sc0 = Map.SubzoneTracking[0].Count();
			int const sc1 = Map.SubzoneTracking[1].Count();
			int const sc2 = Map.SubzoneTracking[2].Count();

			std::uint32_t hash = (2166136261u ^ static_cast<std::uint32_t>(eff_mzone)) * 16777619u;
			for (int i = 0; i < SUBZONE_COUNT; ++i) {
				hash = (hash ^ static_cast<std::uint16_t>(start_sz.SubzoneID[i])) * 16777619u;
				hash = (hash ^ static_cast<std::uint16_t>(end_sz.SubzoneID[i])) * 16777619u;
			}
			hash ^= hash >> 16;
			TestWalkCacheSlot & slot = cache[hash % cache.size()];
			bool match = slot.Epoch == epoch && slot.SubzonesPtr == subzones_ptr && slot.ZoneCount == zone_count
				&& slot.SubzoneCounts[0] == sc0 && slot.SubzoneCounts[1] == sc1 && slot.SubzoneCounts[2] == sc2
				&& slot.MZone == eff_mzone;
			for (int i = 0; match && i < SUBZONE_COUNT; ++i) {
				match = slot.FromSZ[i] == start_sz.SubzoneID[i] && slot.ToSZ[i] == end_sz.SubzoneID[i];
			}
			MTStageProf::Add_Counter(match ? MTProfCounter::WalkCacheHits : MTProfCounter::WalkCacheMisses);
			if (!match) {
				IsHSEnabled = true;
				Clear();
				for (int i = 0; i < ARRAY_SIZE(HierBannedEdges); ++i) {
					if (HierBannedEdges[i].Count() != 0) {
						HierBannedEdges[i].Clear();
					}
				}
				bool const ok = Find_Path_Hierarchical(hs_from, hs_to, eff_mzone, foot);
				slot.Epoch = epoch;
				slot.SubzonesPtr = subzones_ptr;
				slot.ZoneCount = zone_count;
				slot.SubzoneCounts[0] = sc0;
				slot.SubzoneCounts[1] = sc1;
				slot.SubzoneCounts[2] = sc2;
				slot.MZone = eff_mzone;
				for (int i = 0; i < SUBZONE_COUNT; ++i) {
					slot.FromSZ[i] = start_sz.SubzoneID[i];
					slot.ToSZ[i] = end_sz.SubzoneID[i];
				}
				slot.FineNodeCount = ok ? HierSubzonePathCount[SUBZONE_FINE] : -1;
			}
			if (slot.FineNodeCount < 0) return INT_MAX;
			int const distance = 2 * slot.FineNodeCount - 2;
			return distance > radius ? distance : radius;
		}
	}
#endif
	IsHSEnabled = true;
	Clear();

	for (int i = 0; i < ARRAY_SIZE(HierBannedEdges); i++) {
#ifdef RA2_MODERN_BUILD
		if (HierBannedEdges[i].Count() != 0) {
			HierBannedEdges[i].Clear();
		}
#else
		HierBannedEdges[i].Clear();
#endif
	}

	CellClass * from_ptr = &Map[from];
	CellClass * to_ptr = &Map[to];

	Cell hs_from = Map.Get_Bridge_Zone_Connection_Cell(from_ptr, from_bridge);
	Cell hs_to = Map.Get_Bridge_Zone_Connection_Cell(to_ptr, to_bridge);

	if (mzone == MZONE_NONE) {
		if (foot) {
			mzone = foot->TClass->MZone;
		} else {
			mzone = MZONE_NORMAL;
		}
	}

	if (Find_Path_Hierarchical(hs_from, hs_to, mzone, foot)) {
		int radius = MAX(abs(from.X - to.X), abs(from.Y - to.Y));
		int node_count = HierSubzonePathCount[SUBZONE_FINE];
		int distance = 2 * node_count - 2;

		bool add_bridge_dist = true;
		if (to_bridge && from_bridge) {
			int to_conn = Map.Zone_Connection_Index(to, 3, 0);
			int from_conn = Map.Zone_Connection_Index(from, 3, 0);
			if (to_conn == from_conn && to_conn != -1) {
				add_bridge_dist = false;
			}
		}

		if (add_bridge_dist) {
			if (to_bridge) {
				Cell bridge_end = CELL_NONE;
				if (node_count >= 4) {
					bridge_end = Map.Find_Bridge_End_Cell_For_Subzone(to, SUBZONE_FINE, HierSubzonePath[SUBZONE_FINE][node_count - 2]);
				}
				if (node_count < 4 || bridge_end == CELL_NONE) {
					bridge_end = Map.Find_Bridge_End_Cell_For_Subzone(to, SUBZONE_FINE, HierSubzonePath[SUBZONE_FINE][node_count - 1]);
				}
				if (bridge_end == CELL_NONE) {
					bridge_end = hs_to;
				}
				if (bridge_end != CELL_NONE) {
					distance += MAX(abs(to.X - bridge_end.X), abs(to.Y - bridge_end.Y));
				}
			}

			if (from_bridge) {
				Cell bridge_end = CELL_NONE;
				if (node_count >= 4) {
					bridge_end = Map.Find_Bridge_End_Cell_For_Subzone(from, 0, HierSubzonePath[SUBZONE_FINE][1]);
				}
				if (node_count < 4 || bridge_end == CELL_NONE) {
					bridge_end = Map.Find_Bridge_End_Cell_For_Subzone(from, 0, HierSubzonePath[SUBZONE_FINE][0]);
				}
				if (bridge_end == CELL_NONE) {
					bridge_end = hs_from;
				}
				if (bridge_end != CELL_NONE) {
					distance += MAX(abs(from.X - bridge_end.X), abs(from.Y - bridge_end.Y));
				}
			}

			if (distance > radius) {
				return(distance);
			}
		}

		return(radius);
	}
	return(INT_MAX);
}

// FUNCTION: GAMEMD 0x0042D470
// ??0Cell@@QAE@HH@Z

// FUNCTION: GAMEMD 0x0042D490
// ?Next_Cell@@YI?AVCell@@ABV1@W4FacingType@@@Z

// FUNCTION: GAMEMD 0x0042D510
// ??H?$TPoint2D@F@@QBE?BV0@ABV0@@Z

// FUNCTION: GAMEMD 0x0042D540
// ?Clear@?$DynamicVectorClass@I@@UAEXXZ

// FUNCTION: GAMEMD 0x0042D570
// ?ID@?$DynamicVectorClass@I@@UAEHPBI@Z

// FUNCTION: GAMEMD 0x0042D590
// ?GetItem@?$VectorClass@I@@UBEIH@Z

// FUNCTION: GAMEMD 0x0042D5A0
// ?Clear@?$DynamicVectorClass@G@@UAEXXZ

// FUNCTION: GAMEMD 0x0042D5D0
// ?ID@?$DynamicVectorClass@G@@UAEHPBG@Z

// FUNCTION: GAMEMD 0x0042D5F0
// ?GetItem@?$VectorClass@G@@UBEGH@Z

// FUNCTION: GAMEMD 0x0042D600
// ??8?$VectorClass@I@@UBE_NABV0@@Z

// FUNCTION: GAMEMD 0x0042D640
// ?Resize@?$VectorClass@I@@UAE_NHPBI@Z

// FUNCTION: GAMEMD 0x0042D6F0
// ?Clear@?$VectorClass@I@@UAEXXZ

// FUNCTION: GAMEMD 0x0042D720
// ?ID@?$VectorClass@I@@UAEHABI@Z

// FUNCTION: GAMEMD 0x0042D760
// ?ID@?$VectorClass@I@@UAEHPBI@Z

// FUNCTION: GAMEMD 0x0042D780
// ?Resize@?$DynamicVectorClass@I@@UAE_NHPBI@Z

// FUNCTION: GAMEMD 0x0042D830
// ?Add@?$DynamicVectorClass@I@@QAE_NABI@Z

// FUNCTION: GAMEMD 0x0042D880
// ?ID@?$DynamicVectorClass@I@@UAEHABI@Z

// FUNCTION: GAMEMD 0x0042D8B0
// ??8?$VectorClass@G@@UBE_NABV0@@Z

// FUNCTION: GAMEMD 0x0042D8F0
// ?Resize@?$VectorClass@G@@UAE_NHPBG@Z

// FUNCTION: GAMEMD 0x0042D9A0
// ?Clear@?$VectorClass@G@@UAEXXZ

// FUNCTION: GAMEMD 0x0042D9D0
// ?ID@?$VectorClass@G@@UAEHABG@Z

// FUNCTION: GAMEMD 0x0042DA10
// ?ID@?$VectorClass@G@@UAEHPBG@Z

// FUNCTION: GAMEMD 0x0042DA30
// ?Resize@?$DynamicVectorClass@G@@UAE_NHPBG@Z

// FUNCTION: GAMEMD 0x0042DAE0
// ?ID@?$DynamicVectorClass@G@@UAEHABG@Z

// SYNTHETIC: GAMEMD 0x0042DB10
// ??_G?$VectorClass@I@@UAEPAXI@Z

// SYNTHETIC: GAMEMD 0x0042DB60
// ??_G?$DynamicVectorClass@I@@UAEPAXI@Z

// SYNTHETIC: GAMEMD 0x0042DBB0
// ??_G?$VectorClass@G@@UAEPAXI@Z

// SYNTHETIC: GAMEMD 0x0042DC00
// ??_G?$DynamicVectorClass@G@@UAEPAXI@Z

// TEMPLATE: GAMEMD 0x0042DC50
// ??0?$VectorClass@I@@QAE@HPBI@Z

// TEMPLATE: GAMEMD 0x0042DCA0
// ?Heapify@?$PriorityQueueClass@UAStarHierarchicalNode@@@@QAEXH@Z

// TEMPLATE: GAMEMD 0x0042DD60
// ??0?$VectorClass@G@@QAE@HPBG@Z

template class VectorClass<unsigned int>;
template class DynamicVectorClass<unsigned int>;
template class VectorClass<unsigned short>;
template class DynamicVectorClass<unsigned short>;

int AStarFacingToOffset[FACING_COUNT];
