// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors

#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_pathfind.h"
#include "mt_combat.h"
#include "mt_flowfield.h"
#include "mt_runtime.h"
#include "mt_stage_prof.h"
#include "ra2_ext_host.h"

#include "_map.h"
#include "_rules.h"
#include "_tactica.h"
#include "aircraft.h"
#include "airctype.h"
#include "building.h"
#include "builtype.h"
#include "cast.h"
#include "cell.h"
#include "drive.h"
#include "foot.h"
#include "globals.h"
#include "hover.h"
#include "geometry.h"
#include "house.h"
#include "iloco.h"
#include "infantry.h"
#include "infatype.h"
#include "ini.h"
#include "inline.h"
#include "logic.h"
#include "map.h"
#include "mech.h"
#include "overtype.h"
#include "parasite.h"
#include "rules.h"
#include "ship.h"
#include "session.h"
#include "spawnmgr.h"
#include "team.h"
#include "techno.h"
#include "terrain.h"
#include "walk.h"
#include "tube.h"
#include "unit.h"
#include "unittype.h"
#include "warhead.h"
#include "weapon.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cfenv>
#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <map>
#include <span>
#include <string_view>

extern int Session_WindowInputReplayMode;
#include <memory>
#include <mutex>
#include <typeinfo>
#include <unordered_map>
#include <utility>

extern unsigned int MapCellStride;

struct MTMovingChainCache {
	struct Step {
		FootClass const * Actor{};
		CellClass const * Adjacent{};
		CellClass const * HeightSource{};
	};
	struct Chain {
		std::array<Step, 10> Steps{};
		int Length{};
		bool Clear{};
		bool Reusable{true};
		unsigned const * FirstTestRequest{};
	};
	using Table = std::unordered_map<int, Chain>;
	struct Slot {
		std::atomic<std::uint64_t> Tag{};
		Chain Value;
	};
	struct Storage {
		std::array<std::array<Slot, 2>, 2048> Sets;
		unsigned Generation{};
	};
	static inline thread_local std::unique_ptr<Storage> Spare;
	std::unique_ptr<Storage> Shared;
	// A dispatch owns its slots until every worker has joined.
	MTMovingChainCache() : Shared(std::move(Spare))
	{
		if (!Shared) Shared = std::make_unique<Storage>();
		if (++Shared->Generation == 0) {
			for (auto & set : Shared->Sets) {
				for (auto & slot : set) slot.Tag.store(0, std::memory_order_relaxed);
			}
			++Shared->Generation;
		}
	}
	~MTMovingChainCache() { if (!Spare) Spare = std::move(Shared); }
};

struct MTLocalMovingChains {
	MTMovingChainCache::Table Entries;
	struct Result { int Key; unsigned Stamp; };
	std::array<Result, 4096> Serial{};
	unsigned Generation{};
};

namespace {

enum {
	MT_SPECULATIVE_MOVE_CAP = 2000,
	MT_BATCH_MOVE_CAP = AStarClass::MT_OUT_HEIGHTS_CAP
};

constexpr int MT_MAX_SCAN_SLOTS = 256;
constexpr int MT_MAX_BATCH = 64;
constexpr int MT_CACHE_SLOTS = 512;
static_assert(MT_CACHE_SLOTS >= MT_MAX_SCAN_SLOTS);

std::size_t Speculative_Cell_Budget(AStarClass::ObstacleAvoidanceType avoidance)
{
	int const area = Map.LocalRect.Width * Map.LocalRect.Height;
	if (avoidance == AStarClass::AVOIDANCE_NONE) {
		return static_cast<std::size_t>(std::clamp(area, 4096, 16384));
	}
	return static_cast<std::size_t>(std::clamp((area * 3) / 4, 3072, 12288));
}

thread_local AStarMTContext * g_ActiveMTContext = nullptr;
thread_local bool g_TickCaller = false;
thread_local bool g_LastBasicPathDeferred = false;
thread_local bool g_InSmoothRedirectAssign = false;
thread_local MTPathfinder::MovingChainScope * g_SearchChains = nullptr;
thread_local MTMovingChainCache * g_BatchChains = nullptr;
thread_local unsigned * g_TestChainHits = nullptr;

struct TestChainHitScope {
	unsigned * Previous{g_TestChainHits};
	explicit TestChainHitScope(unsigned & count) { count = 0; g_TestChainHits = &count; }
	~TestChainHitScope() { g_TestChainHits = Previous; }
};

struct BatchChainScope {
	MTMovingChainCache * Previous{g_BatchChains};
	explicit BatchChainScope(MTMovingChainCache & cache) { g_BatchChains = &cache; }
	~BatchChainScope() { g_BatchChains = Previous; }
};
constexpr std::uint32_t NeighborhoodRecorded = 1u << 31;
// Each layer has two bits for an unvisited, blocked or clear chain in this request.
constexpr unsigned ChainReplayShift = 27;
constexpr std::uint32_t SearchStampMask = (1u << ChainReplayShift) - 1;
struct ReplayRequest {
	AStarMTContext const * Context;
	FootClass const * Ignore;
	MTPathDependencies const * Output;
};
thread_local ReplayRequest g_ReplayRequest{};

struct SerialPathRequired {};
struct UnsafePathCell : SerialPathRequired {};
struct SpeculativeCellLimit {};

// Propagates both x87 and SSE2 floating-point control words onto worker threads.
struct SearchFloatState {
	std::fenv_t Env{};
#ifdef _M_IX86
	unsigned X87{0};
	unsigned SSE2{0};
#else
	unsigned Control{0};
#endif
	static SearchFloatState Capture()
	{
		SearchFloatState st;
		std::fegetenv(&st.Env);
#ifdef _M_IX86
		__control87_2(0, 0, &st.X87, &st.SSE2);
#else
		st.Control = _controlfp(0, 0);
#endif
		return st;
	}
};

struct SearchFloatScope {
	std::fenv_t PreviousEnv{};
#ifdef _M_IX86
	unsigned PrevX87{0};
	unsigned PrevSSE2{0};
	unsigned ChangedX87{0};
	unsigned ChangedSSE2{0};
#else
	unsigned PreviousControl{0};
	unsigned ChangedControl{0};
#endif
	explicit SearchFloatScope(SearchFloatState const & caller)
	{
		std::fegetenv(&PreviousEnv);
#ifdef _M_IX86
		__control87_2(0, 0, &PrevX87, &PrevSSE2);
		std::fesetenv(&caller.Env);
		ChangedX87 = ((PrevX87 ^ caller.X87) & MTCombat::PredictionFPMask) ? MTCombat::PredictionFPMask : 0;
		ChangedSSE2 = ((PrevSSE2 ^ caller.SSE2) & (_MCW_RC | _MCW_DN)) ? (_MCW_RC | _MCW_DN) : 0;
		unsigned applied = 0;
		if (ChangedX87) __control87_2(caller.X87, ChangedX87, &applied, nullptr);
		if (ChangedSSE2) __control87_2(caller.SSE2, ChangedSSE2, nullptr, &applied);
#else
		PreviousControl = _controlfp(0, 0);
		std::fesetenv(&caller.Env);
		if (!((PreviousControl | caller.Control) & _EM_AMBIGUOUS)
			&& ((PreviousControl ^ caller.Control) & MTCombat::PredictionFPMask)) {
			ChangedControl = MTCombat::PredictionFPMask;
		}
		if (ChangedControl) _controlfp(caller.Control, ChangedControl);
#endif
	}
	~SearchFloatScope()
	{
		std::fesetenv(&PreviousEnv);
#ifdef _M_IX86
		unsigned applied = 0;
		if (ChangedX87) __control87_2(PrevX87, ChangedX87, &applied, nullptr);
		if (ChangedSSE2) __control87_2(PrevSSE2, ChangedSSE2, nullptr, &applied);
#else
		if (ChangedControl) _controlfp(PreviousControl, ChangedControl);
#endif
	}
};

void const * Locomotor_Vtable(ILocomotion const * loco)
{
	void const * table = nullptr;
	if (loco != nullptr) std::memcpy(&table, loco, sizeof(table));
	return table;
}

template<class Locomotor>
void const * Builtin_Locomotor_Vtable()
{
	static void const * const table = [] {
		Locomotor instance;
		return Locomotor_Vtable(static_cast<ILocomotion const *>(&instance));
	}();
	return table;
}

std::atomic<void const *> TestLocomotorVtable{nullptr};

// Compare the actual COM implementation without invoking a possibly external interface.
bool Builtin_Non_Tunnel_Locomotor(void const * table)
{
	if (table == nullptr) return false;
	static void const * const builtins[] = {Builtin_Locomotor_Vtable<DriveLocomotionClass>(),
		Builtin_Locomotor_Vtable<WalkLocomotionClass>(), Builtin_Locomotor_Vtable<ShipLocomotionClass>(),
		Builtin_Locomotor_Vtable<HoverLocomotionClass>(), Builtin_Locomotor_Vtable<MechLocomotionClass>()};
	for (auto known : builtins) {
		if (known == table) return true;
	}
	return false;
}

bool Read_Safe_Locomotor(FootClass const * foot)
{
	void const * table = Locomotor_Vtable(foot->Locomotion);
	if (Builtin_Non_Tunnel_Locomotor(table)) return true;
	return table != nullptr && table == TestLocomotorVtable.load(std::memory_order_relaxed);
}

bool Read_Safe_Occupiers(CellClass const & cell)
{
	for (auto first : {cell.OccupierPtr, cell.BridgeOccupierPtr}) {
		for (auto object = first; object != nullptr; object = object->Next) {
			if (object->Is_Foot() && !Read_Safe_Locomotor(static_cast<FootClass const *>(object))) return false;
		}
	}
	return true;
}

thread_local bool * g_PredictionInvalidRead = nullptr;

struct PredictionScope {
	bool InvalidRead{false};
	bool * Prev{g_PredictionInvalidRead};

	PredictionScope() { g_PredictionInvalidRead = &InvalidRead; }
	~PredictionScope() { g_PredictionInvalidRead = Prev; }
};

ObjectClass const * Skip_Self(ObjectClass const * object, FootClass const * foot)
{
	return object != nullptr && object == foot ? object->Next : object;
}

bool Is_Search_Cell(Cell const & cell)
{
	if (static_cast<unsigned int>(cell.X) >= MapCellStride || static_cast<unsigned int>(cell.Y) >= MapCellStride
		|| cell.X >= MAP_CELL_W || cell.Y >= MAP_CELL_H) return false;
	int const index = cell.X + cell.Y * MAP_CELL_W;
	return index < Map.Array.Length() && Map.Array[index] != nullptr && Map.Array[index]->CellID == cell;
}

CellClass const & Peek_Cell(Cell const & pos)
{
	int const index = pos.X + pos.Y * MAP_CELL_W;
	return index >= 0 && index < MAP_CELL_TOTAL && Map.Array[index] != nullptr ? *Map.Array[index] : InvalidCell;
}

bool Indexed_Chain_Cell(CellClass const * cell)
{
	int const index = cell->CellID.X + cell->CellID.Y * MAP_CELL_W;
	return index >= 0 && index < Map.Array.Length() && Map.Array[index] == cell;
}

template<class Native>
bool Learn_Native_Vtable(AbstractClass const & object, void const * table, std::atomic<void const *> & native)
{
	static thread_local std::array<void const *, 8> rejected{};
	static thread_local std::size_t rejected_next = 0;
	for (auto cached : rejected) {
		if (table == cached) return false;
	}

	// Only the executable's read-only vtables can establish a native implementation.
	static void const * const self_module = GetModuleHandleW(nullptr);
	MEMORY_BASIC_INFORMATION region{};
	if (!VirtualQuery(table, &region, sizeof(region)) || region.AllocationBase != self_module
		|| (region.Protect != PAGE_READONLY && region.Protect != PAGE_EXECUTE_READ) || typeid(object) != typeid(Native)) {
		rejected[rejected_next] = table;
		rejected_next = (rejected_next + 1) % rejected.size();
		return false;
	}
	void const * known = nullptr;
	return native.compare_exchange_strong(known, table, std::memory_order_relaxed) || known == table;
}

template<class Native>
bool Is_Native(AbstractClass const & object)
{
	static std::atomic<void const *> native{nullptr};
	void const * table;
	std::memcpy(&table, &object, sizeof(table));
	auto const known = native.load(std::memory_order_relaxed);
	return known ? table == known : Learn_Native_Vtable<Native>(object, table, native);
}

bool Native_Chain_Foot(FootClass const & foot)
{
	return Is_Native<UnitClass>(foot) || Is_Native<InfantryClass>(foot) || Is_Native<AircraftClass>(foot);
}

bool Is_Strict_Native_Occupier(ObjectClass const * object)
{
	if (object == nullptr) return true;
	if (Is_Native<UnitClass>(*object) || Is_Native<InfantryClass>(*object) || Is_Native<AircraftClass>(*object)) {
		return Read_Safe_Locomotor(static_cast<FootClass const *>(object));
	}
	return Is_Native<BuildingClass>(*object) || Is_Native<TerrainClass>(*object);
}

FootClass * Native_Foot_Cast(AbstractClass * ptr)
{
	if (ptr == nullptr) return nullptr;
	if (Is_Native<UnitClass>(*ptr) || Is_Native<InfantryClass>(*ptr) || Is_Native<AircraftClass>(*ptr)) {
		return static_cast<FootClass *>(ptr);
	}
	return nullptr;
}

bool Is_Strict_Native_Target(AbstractClass const * ptr)
{
	if (ptr == nullptr) return true;
	if (Is_Native<CellClass>(*ptr) || Is_Native<BuildingClass>(*ptr) || Is_Native<TerrainClass>(*ptr)) {
		return true;
	}
	if (Is_Native<UnitClass>(*ptr) || Is_Native<InfantryClass>(*ptr) || Is_Native<AircraftClass>(*ptr)) {
		return Read_Safe_Locomotor(static_cast<FootClass const *>(ptr));
	}
	return false;
}

bool Native_Serial_Occupiers(CellClass const & cell)
{
	bool bibbed = false;
	for (auto first : {cell.OccupierPtr, cell.BridgeOccupierPtr}) {
		for (auto * object = first; object; object = object->Next) {
			if (!Is_Strict_Native_Occupier(object)) {
				return false;
			}
			if (first == cell.OccupierPtr && Is_Native<BuildingClass>(*object)) {
				auto const * const b = static_cast<BuildingClass const *>(object);
				if (b->Class != nullptr && b->Class->IsBibbed) {
					bibbed = true;
				}
			}
		}
	}
	if (bibbed) {
		Cell const east = Adjacent_Cell(cell.CellID, FACING_E);
		if (!Is_Search_Cell(east)) {
			return false;
		}
		CellClass const & east_cell = Map[east];
		for (auto first : {east_cell.OccupierPtr, east_cell.BridgeOccupierPtr}) {
			for (auto * object = first; object; object = object->Next) {
				if (!Is_Strict_Native_Occupier(object)) {
					return false;
				}
			}
		}
	}
	return true;
}

FacingType Chain_Facing(FootClass const & foot)
{
	return foot.Speed == 0.0 ? foot.Path[0] : foot.PrimaryFacing.Current().As_Dir8();
}

MTObjectDependency::ChainState Capture_Chain_State(FootClass const & foot)
{
	Cell const cell = Native_Chain_Foot(foot) ? foot.PositionCoord.As_Cell() : foot.Get_Cell();
	return {foot.NavCom, cell, Chain_Facing(foot), foot.Speed == 0.0, foot.IsOnBridge != 0};
}

std::optional<MTMovingChainCache::Chain> Walk_Moving_Chain(CellClass const * cell, bool bridge, AStarMTContext * context, bool filling)
{
	MTMovingChainCache::Chain chain;
	auto const * ignored = context ? context->IgnoreFoot : nullptr;
	bool const restricted = MTRuntime::In_Parallel_Region() || (context && context->Recorded);
	bool const verify = restricted || filling || (g_SearchChains && g_SearchChains->Local_Cache_Active());
	for (auto & step : chain.Steps) {
		auto const * object = cell->Cell_Occupier(bridge);
		while (object != nullptr && object == ignored) {
			chain.Reusable = false;
			object = object->Next;
		}
		if (object == nullptr) {
			chain.Clear = true;
			break;
		}
		if (restricted && context && context->StrictNativeOccupiers && !Is_Strict_Native_Occupier(object)) {
			throw SerialPathRequired{};
		}
		if (!object->Is_Foot()) {
			chain.Clear = false;
			if (filling && !Is_Native<BuildingClass>(*object) && !Is_Native<TerrainClass>(*object)) chain.Reusable = false;
			break;
		}
		auto const * foot = static_cast<FootClass const *>(object);
		if (verify && !Native_Chain_Foot(*foot)) {
			auto const * trusted = TestLocomotorVtable.load(std::memory_order_relaxed);
			if (restricted && (!trusted || Locomotor_Vtable(foot->Locomotion) != trusted
				|| (context && context->StrictNativeOccupiers))) throw SerialPathRequired{};
			if (filling) return std::nullopt;
			if (g_SearchChains && g_SearchChains->Local_Cache_Active()) g_SearchChains->Check_Serial_Occupiers(cell);
		}
		if (verify && !Read_Safe_Locomotor(foot)) {
			if (restricted) throw SerialPathRequired{};
			if (filling) return std::nullopt;
			if (g_SearchChains && g_SearchChains->Local_Cache_Active()) g_SearchChains->Check_Serial_Occupiers(cell);
		}
		step.Actor = foot;
		++chain.Length;
		FacingType const dir = Chain_Facing(*foot);
		if (foot->Speed == 0.0 && dir == FACING_NONE) {
			chain.Clear = true;
			break;
		}
		cell = &Map[Adjacent_Cell(foot->Get_Cell(), dir)];
		step.Adjacent = cell;
		chain.Reusable &= Indexed_Chain_Cell(cell);
		bridge = cell->IsUnderBridge;
		if (bridge && !foot->IsOnBridge) {
			step.HeightSource = foot->Get_Cell_Ptr();
			chain.Reusable &= Indexed_Chain_Cell(step.HeightSource);
			bridge = step.HeightSource->Height - cell->Height > 2;
		}
	}
	return chain;
}

MTMovingChainCache::Table::value_type const * Find_Chain(MTMovingChainCache::Table & entries, int key,
	CellClass const * cell, bool bridge, AStarMTContext * context, std::optional<MTMovingChainCache::Chain> & walked)
{
	auto const it = entries.find(key);
	if (it != entries.end()) return &*it;
	walked = Walk_Moving_Chain(cell, bridge, context, true);
	if (!walked || !walked->Reusable) return nullptr;
	walked->FirstTestRequest = g_TestChainHits;
	return &*entries.emplace(key, *walked).first;
}

MTMovingChainCache::Chain const * Shared_Chain(MTMovingChainCache::Storage & storage, int key,
	CellClass const * cell, bool bridge, AStarMTContext * context, std::optional<MTMovingChainCache::Chain> & walked)
{
	// A published slot stays immutable in this generation. Colliding keys can walk privately.
	auto const generation = std::uint64_t(storage.Generation) << 32;
	auto const pending = generation | (std::uint64_t(key) << 1);
	auto const ready = pending | 1;
	auto & set = storage.Sets[(key ^ (key >> 7)) % storage.Sets.size()];
	for (auto & slot : set) {
		auto tag = slot.Tag.load(std::memory_order_acquire);
		for (;;) {
			if (tag == ready) return &slot.Value;
			if (tag == pending) {
				YieldProcessor();
				tag = slot.Tag.load(std::memory_order_acquire);
				continue;
			}
			if ((tag >> 32) == storage.Generation) break;
			if (!slot.Tag.compare_exchange_weak(tag, pending, std::memory_order_acq_rel)) continue;
			try {
				walked = Walk_Moving_Chain(cell, bridge, context, true);
			} catch (...) {
				slot.Tag.store(0, std::memory_order_release);
				throw;
			}
			if (!walked || !walked->Reusable) {
				slot.Tag.store(0, std::memory_order_release);
				return nullptr;
			}
			slot.Value = *walked;
			slot.Value.FirstTestRequest = g_TestChainHits;
			slot.Tag.store(ready, std::memory_order_release);
			return &slot.Value;
		}
	}
	return nullptr;
}

Cell Get_Parasite_Victim_Cell(FootClass const * foot)
{
	if (foot != nullptr && foot->ParasiteImUsing != nullptr && foot->ParasiteImUsing->Victim != nullptr) {
		return foot->ParasiteImUsing->Victim->Get_Cell();
	}
	return CELL_NONE;
}

} // namespace

MTPathfinder::MovingChainScope::MovingChainScope(FootClass const * mover)
	: Previous(g_SearchChains), Mover(mover), BlocksUntilCache(!Previous && !g_BatchChains ? 4 : 0)
{
	if (Previous) {
		Previous->Local = nullptr;
		Previous->BlocksUntilCache = 0;
	}
	g_SearchChains = this;
}

bool MTPathfinder::MovingChainScope::Use_Local_Cache(CellClass const * cell)
{
	if (Local) return true;
	if (!BlocksUntilCache || --BlocksUntilCache != 0) return false;
	if (Mover && ((!Is_Native<UnitClass>(*Mover) && !Is_Native<InfantryClass>(*Mover)) || !Read_Safe_Locomotor(Mover))) return false;
	static thread_local MTLocalMovingChains cache;
	if (Mover) {
		std::memcpy(&MoverTable, Mover, sizeof(MoverTable));
		LocomotorTable = Locomotor_Vtable(Mover->Locomotion);
	}
	cache.Entries.clear();
	cache.Generation += 16;
	if (!cache.Generation) {
		cache.Serial.fill({});
		cache.Generation = 16;
	}
	Local = &cache;
	Check_Serial_Occupiers(cell);
	return Local != nullptr;
}

void MTPathfinder::MovingChainScope::Check_Serial_Occupiers(CellClass const * cell)
{
	if (!Native_Serial_Occupiers(*cell)) Local = nullptr;
}

MTPathfinder::MovingChainScope::~MovingChainScope()
{
	g_SearchChains = Previous;
}

bool MTPathfinder::MovingChainScope::Serial_Chain_Clears(CellClass const * cell, bool bridge)
{
	MTLocalMovingChains::Result * slot = nullptr;
	int key = 0;
	if (Use_Local_Cache(cell) && Indexed_Chain_Cell(cell)) {
		key = 2 * (cell->CellID.X + cell->CellID.Y * MAP_CELL_W) + bridge;
		slot = &Local->Serial[(key ^ (key >> 7)) % Local->Serial.size()];
		if (slot->Key == key && (slot->Stamp & ~15u) == Local->Generation) return (slot->Stamp & 15) < 10;
	}
	unsigned distance = 10;
	for (unsigned depth = 0; depth < 10; ++depth) {
		auto * object = cell->Cell_Occupier(bridge);
		if (!object || !object->Is_Foot()) {
			if (!object) distance = depth;
			if (slot && object && !Is_Native<BuildingClass>(*object) && !Is_Native<TerrainClass>(*object)) slot = nullptr;
			break;
		}
		auto * foot = static_cast<FootClass const *>(object);
		if (Local && !Matches_Native_Mover(foot) && (!Native_Chain_Foot(*foot) || !Read_Safe_Locomotor(foot))) {
			Local = nullptr;
			slot = nullptr;
		}
		auto const dir = Chain_Facing(*foot);
		if (foot->Speed == 0.0 && dir == FACING_NONE) {
			distance = depth;
			break;
		}
		if (slot && depth > 0) {
			int const suffix_key = 2 * (cell->CellID.X + cell->CellID.Y * MAP_CELL_W) + bridge;
			auto const & suffix = Local->Serial[(suffix_key ^ (suffix_key >> 7)) % Local->Serial.size()];
			if (suffix.Key == suffix_key && (suffix.Stamp & ~15u) == Local->Generation) {
				// A clearing suffix must still fit in the original ten occupier checks.
				distance = std::min(10u, depth + (suffix.Stamp & 15u));
				break;
			}
		}
		cell = &Map[Adjacent_Cell(foot->Get_Cell(), dir)];
		if (slot && !Indexed_Chain_Cell(cell)) slot = nullptr;
		bridge = cell->IsUnderBridge;
		if (bridge && !foot->IsOnBridge) {
			auto const * source = foot->Get_Cell_Ptr();
			if (slot && !Indexed_Chain_Cell(source)) slot = nullptr;
			bridge = source->Height - cell->Height > 2;
		}
	}
	if (slot && Local) *slot = {key, Local->Generation | distance};
	return distance < 10;
}

bool MTPathfinder::Moving_Chain_Clears(CellClass const * cell, bool bridge, AStarMTContext * context)
{
	if (context) context->Record_Cell(cell);
	if (cell->Cell_Occupier(bridge) == nullptr) return true;
	if (!context && !g_BatchChains && g_SearchChains) return g_SearchChains->Serial_Chain_Clears(cell, bridge);

	std::optional<MTMovingChainCache::Chain> walked;
	MTMovingChainCache::Chain const * chain = nullptr;
	std::uint32_t * replay = nullptr;
	unsigned const shift = ChainReplayShift + 2 * unsigned(bridge);
	if ((g_BatchChains || (g_SearchChains && g_SearchChains->Use_Local_Cache(cell))) && Indexed_Chain_Cell(cell)) {
		int const key = 2 * (cell->CellID.X + cell->CellID.Y * MAP_CELL_W) + bridge;
		if (g_BatchChains) {
			if (context && g_ReplayRequest.Context == context && g_ReplayRequest.Ignore == context->IgnoreFoot
				&& g_ReplayRequest.Output == context->Recorded && !g_TestChainHits
				&& static_cast<unsigned>(key / 2) < context->SeenCellStamps.size()) {
				auto & stamp = context->SeenCellStamps[key / 2];
				if ((stamp & SearchStampMask) == context->CurrentStamp) {
					replay = &stamp;
					unsigned const value = (stamp >> shift) & 3u;
					if (value) return value == 2;
				}
			}
			chain = Shared_Chain(*g_BatchChains->Shared, key, cell, bridge, context, walked);
		} else if (auto entry = Find_Chain(g_SearchChains->Local->Entries, key, cell, bridge, context, walked)) {
			chain = &entry->second;
		}
	}
	if (chain && context && context->IgnoreFoot) {
		for (int i = 0; i < chain->Length; ++i) {
			if (chain->Steps[i].Actor == context->IgnoreFoot) {
				chain = nullptr;
				break;
			}
		}
	}
	if (!chain) {
		replay = nullptr;
		if (!walked) walked = Walk_Moving_Chain(cell, bridge, context, false);
		chain = &*walked;
	} else if (g_TestChainHits && chain->FirstTestRequest && chain->FirstTestRequest != g_TestChainHits) {
		++*g_TestChainHits;
	}
	if (context) {
		for (int i = 0; i < chain->Length; ++i) {
			auto const & step = chain->Steps[i];
			if (context->Recorded) {
				int const obj = context->Record_Object(step.Actor);
				auto & state = context->Recorded->Objects[obj].MovingChain;
				if (!state) state = Capture_Chain_State(*step.Actor);
			}
			context->Record_Cell(step.Adjacent);
			context->Record_Cell(step.HeightSource);
		}
	}
	if (replay) *replay |= (chain->Clear ? 2u : 1u) << shift;
	return chain->Clear;
}

AStarMTContext::ThreadScope::ThreadScope(AStarMTContext * ctx)
	: Prev(g_ActiveMTContext)
{
	if (ctx != nullptr) {
		g_ActiveMTContext = ctx;
	}
}

AStarMTContext::ThreadScope::~ThreadScope(void)
{
	g_ActiveMTContext = Prev;
}

AStarMTContext * AStarMTContext::Current(void)
{
	return g_ActiveMTContext;
}

MTNativeFootKind Classify_MT_Native_Foot(FootClass const * foot)
{
	if (foot == nullptr || !Builtin_Non_Tunnel_Locomotor(Locomotor_Vtable(foot->Locomotion))) {
		return MTNativeFootKind::None;
	}
	if (Is_Native<UnitClass>(*foot)) {
		return MTNativeFootKind::NativeUnit;
	}
	if (Is_Native<InfantryClass>(*foot)) {
		return MTNativeFootKind::NativeFoot;
	}
	return MTNativeFootKind::None;
}

bool MT_Has_Safe_Native_Occupiers(CellClass const & cell)
{
	return Native_Serial_Occupiers(cell);
}

bool MT_Is_Native_Building(ObjectClass const * object)
{
	return object != nullptr && Is_Native<BuildingClass>(*object);
}

bool MT_Is_Native_Terrain(ObjectClass const * object)
{
	return object != nullptr && Is_Native<TerrainClass>(*object);
}

bool MT_Is_Native_Foot_Object(ObjectClass const * object)
{
	if (object == nullptr) return false;
	if (!Is_Native<UnitClass>(*object) && !Is_Native<InfantryClass>(*object) && !Is_Native<AircraftClass>(*object)) {
		return false;
	}
	return Read_Safe_Locomotor(static_cast<FootClass const *>(object));
}

MTCellSnapshot Capture_MT_Cell_Snapshot(CellClass const * cell, FootClass const * ignore_foot, bool wall_only_overlay_data)
{
	MTCellSnapshot snap{};
	if (cell == nullptr) return snap;
	snap.CellID = cell->CellID;
	snap.Height = cell->Height;
	snap.Overlay = cell->Overlay;
	snap.OverlayData = (!wall_only_overlay_data || (cell->Overlay >= 0 && cell->Overlay < OverlayTypes.Count()
		&& OverlayTypes[cell->Overlay] != nullptr && OverlayTypes[cell->Overlay]->IsWall))
		? cell->OverlayData : 0;
	snap.Passability = cell->Passability;
	snap.Land = cell->Land_Type();
	snap.Tile = cell->ITType;
	snap.SubTile = cell->SubTile;
	snap.Ramp = cell->Ramp;
	snap.Owner = cell->Owner;
	snap.InfType = cell->InfType;
	snap.BridgeInfType = cell->BridgeInfType;
	snap.GroundFlags = cell->Flag.Composite;
	snap.BridgeFlags = cell->BridgeFlag.Composite;
	snap.ExtraFlags = static_cast<unsigned char>(cell->IsUnderBridge | (cell->IsPredictedPath << 1)
		| (cell->IsBridgeTraversable << 2) | (cell->IsBridgeEastWest << 3) | (cell->WasUnderBridge << 4));
	snap.HasAdjacentObject = cell->AdjacentObjectCount != 0;
	snap.Tube = cell->Tube;
	if (TubeClass const * tube = cell->Get_Tunnel()) {
		snap.TubeEnter = tube->Enter;
		snap.TubeExit = tube->Exit;
		snap.TubeDirection = tube->EnterDir;
	}

	// Basic_Path picks up the sole ground occupant before entering A*.
	if (ignore_foot != nullptr && cell->OccupierPtr == ignore_foot && cell->CellID == ignore_foot->Get_Cell()) {
		if (ignore_foot->RTTI == RTTI_UNIT) snap.GroundFlags &= ~0x20u;
	}
	return snap;
}

static MTObjectSnapshot Capture_MT_Object_Snapshot(ObjectClass const * object, FootClass const * mover)
{
	if (Is_Native<UnitClass>(*object)) {
		auto const * const unit = static_cast<UnitClass const *>(object);
		void const * const loco_table = Locomotor_Vtable(unit->Locomotion);
		if (!Builtin_Non_Tunnel_Locomotor(loco_table)
			&& (loco_table == nullptr || loco_table != TestLocomotorVtable.load(std::memory_order_relaxed))) {
			throw SerialPathRequired{};
		}
		MTObjectSnapshot snap{};
		snap.Rtti = RTTI_UNIT;
		snap.Type = unit->Class;
		Cell const pos_cell = unit->PositionCoord.As_Cell();
		snap.ObjectCell = pos_cell;
		snap.PositionCell = pos_cell;
		snap.IsDown = unit->IsDown != 0;
		snap.OnGround = unit->ObjectClass::On_Ground();
		snap.IsBeingWarpedOut = unit->IsBeingWarpedOut();
		snap.IsIronCurtained = unit->IsIronCurtained();
		snap.IsAllied = mover->House->Is_Ally(unit->House);

		RTTIType const mover_rtti = Is_Native<UnitClass>(*mover) ? RTTI_UNIT
			: (Is_Native<InfantryClass>(*mover) ? RTTI_INFANTRY : mover->RTTI);
		if (mover_rtti == RTTI_INFANTRY && mover->NavCom == object
			&& static_cast<InfantryClass const *>(mover)->Class->IsVehicleThief) {
			snap.VehicleThiefCanEnter = object->IsStrange() && !unit->Class->IsTrain;
		}
		snap.IsCloaked = !snap.IsAllied && unit->Cloak == CLOAKED;
		if (mover_rtti == RTTI_UNIT && !snap.IsAllied && !snap.IsIronCurtained
			&& (mover->TClass->IsCrusher || mover->Has_Ability(ABILITY_CRUSHER))) {
			snap.IsCrushable = (mover->TClass->OmniCrusher && !unit->Class->OmniCrushResistant)
				|| (unit->Class->IsCrushable && !unit->Uncrushable);
		}
		if (snap.IsAllied || (mover_rtti == RTTI_INFANTRY && ScenarioInit)) {
			bool const known_moving = unit->NavCom != nullptr
				|| (mover_rtti == RTTI_UNIT && unit->PrimaryFacing.Is_Rotating());
			if (known_moving && unit->IsOccupyingCell) {
				snap.IsMoving = true;
				snap.MovingBlock = true;
			} else if (loco_table == Builtin_Locomotor_Vtable<DriveLocomotionClass>()) {
				bool loco_moving = false;
				bool will_jump = false;
				MT_Drive_Capture_Foot_State(unit, loco_moving, will_jump);
				snap.IsMoving = known_moving || loco_moving;
				snap.MovingBlock = snap.IsMoving && (unit->IsOccupyingCell || will_jump);
			} else {
				bool const loco_moving = unit->Locomotion != nullptr && unit->Locomotion->Is_Moving();
				snap.IsMoving = known_moving || loco_moving;
				snap.MovingBlock = snap.IsMoving && (unit->IsOccupyingCell
					|| (unit->Locomotion->Get_Track_Number() >= 0 && unit->Locomotion->Will_Jump_Tracks()));
			}
		}
		if (mover_rtti == RTTI_UNIT && snap.IsAllied && snap.IsMoving) {
			FacingType const facing = mover->PrimaryFacing.Current().As_Dir8();
			if (facing == unit->PrimaryFacing.Current().Right_180().As_Dir8()) {
				Coord const mover_center = Is_Native<UnitClass>(*mover) ? mover->PositionCoord : mover->Center_Coord();
				snap.HeadOn = ::Distance(mover_center, unit->PositionCoord) <= 2 * CELL_LEPTON - 1
					&& ::Direction(mover->PositionCoord, unit->PositionCoord).As_Dir8() == facing;
			}
		}
		return snap;
	}

	if (object->Is_Foot() && !Read_Safe_Locomotor(static_cast<FootClass const *>(object))) throw SerialPathRequired{};
	bool const native_bldg = Is_Native<BuildingClass>(*object);
	bool const native_inf = !native_bldg && Is_Native<InfantryClass>(*object);
	bool const native_terrain = !native_bldg && !native_inf && Is_Native<TerrainClass>(*object);
	bool const native_air = !native_bldg && !native_inf && !native_terrain && Is_Native<AircraftClass>(*object);
	MTObjectSnapshot snap{};
	RTTIType const rtti = native_bldg ? RTTI_BUILDING
		: (native_inf ? RTTI_INFANTRY : (native_terrain ? RTTI_TERRAIN : (native_air ? RTTI_AIRCRAFT : object->RTTI)));
	snap.Rtti = static_cast<int>(rtti);
	if (native_bldg) {
		snap.Type = static_cast<BuildingClass const *>(object)->Class;
	} else if (native_inf) {
		snap.Type = static_cast<InfantryClass const *>(object)->Class;
	} else if (native_terrain) {
		snap.Type = static_cast<TerrainClass const *>(object)->Class;
	} else if (native_air) {
		snap.Type = static_cast<AircraftClass const *>(object)->Class;
	} else {
		snap.Type = object->Class_Of();
	}
	snap.ObjectCell = object->Get_Cell();
	snap.PositionCell = object->PositionCoord.As_Cell();
	snap.IsDown = object->IsDown != 0;
	snap.OnGround = object->On_Ground();
	snap.IsBeingWarpedOut = object->IsBeingWarpedOut();
	snap.IsIronCurtained = object->IsIronCurtained();
	snap.IsAllied = mover->House->Is_Ally(object);

	if (object->Is_Techno()) {
		auto const * techno = static_cast<TechnoClass const *>(object);
		if (mover->RTTI == RTTI_INFANTRY && mover->NavCom == object && static_cast<InfantryClass const *>(mover)->Class->IsVehicleThief) {
			bool const is_train = native_bldg ? static_cast<BuildingClass const *>(object)->Class->IsTrain
				: (native_inf ? static_cast<InfantryClass const *>(object)->Class->IsTrain
					: (native_air ? static_cast<AircraftClass const *>(object)->Class->IsTrain
						: techno->Techno_Type_Class()->IsTrain));
			snap.VehicleThiefCanEnter = object->IsStrange() && !is_train;
		}
		snap.IsCloaked = !snap.IsAllied && techno->Cloak == CLOAKED;
		if (mover->RTTI == RTTI_UNIT && !snap.IsAllied && (mover->TClass->IsCrusher || mover->Has_Ability(ABILITY_CRUSHER))) {
			if (native_bldg) {
				auto const * bldg = static_cast<BuildingClass const *>(object);
				snap.IsCrushable = !snap.IsIronCurtained && bldg->Class != nullptr && bldg->Class->IsCrushable && !bldg->Uncrushable;
			} else if (native_inf) {
				auto const * inf = static_cast<InfantryClass const *>(object);
				snap.IsCrushable = !snap.IsIronCurtained && inf->Class != nullptr
					&& ((mover->TClass->OmniCrusher && !inf->Class->OmniCrushResistant) || (inf->Class->IsCrushable && !inf->Uncrushable));
			} else if (native_air) {
				auto const * air = static_cast<AircraftClass const *>(object);
				snap.IsCrushable = !snap.IsIronCurtained && air->Class != nullptr
					&& ((mover->TClass->OmniCrusher && !air->Class->OmniCrushResistant) || (air->Class->IsCrushable && !air->Uncrushable));
			} else {
				snap.IsCrushable = object->IsCrushable(const_cast<FootClass *>(mover));
			}
		}
		if (rtti == RTTI_INFANTRY && mover->RTTI == RTTI_INFANTRY && !snap.IsAllied) {
			snap.IsDisguisedAsAlly = object->IsDisguisedAs(mover->House);
		}
	}
	if (object->Is_Foot()) {
		auto const * foot = static_cast<FootClass const *>(object);
		if (snap.IsAllied || (mover->RTTI == RTTI_INFANTRY && ScenarioInit)) {
			if (mover->RTTI == RTTI_UNIT || rtti == RTTI_UNIT) {
				bool const known_moving = foot->NavCom != nullptr
					|| (mover->RTTI == RTTI_UNIT && foot->PrimaryFacing.Is_Rotating());
				snap.IsMoving = known_moving || (foot->Locomotion != nullptr && foot->Locomotion->Is_Moving());
				snap.MovingBlock = snap.IsMoving && ((foot->IsOccupyingCell && rtti != RTTI_INFANTRY)
					|| (foot->Locomotion->Get_Track_Number() >= 0 && foot->Locomotion->Will_Jump_Tracks()));
			} else if (rtti == RTTI_INFANTRY) {
				snap.IsMoving = foot->Locomotion != nullptr && foot->Locomotion->Is_Moving();
			}
		}
		if (mover->RTTI == RTTI_UNIT && snap.IsAllied && snap.IsMoving) {
			FacingType const facing = mover->PrimaryFacing.Current().As_Dir8();
			snap.HeadOn = facing == foot->PrimaryFacing.Current().Right_180().As_Dir8()
				&& ::Distance(mover->Center_Coord(), foot->Center_Coord()) <= 2 * CELL_LEPTON - 1
				&& ::Direction(mover->PositionCoord, foot->PositionCoord).As_Dir8() == facing;
		}
	} else if (rtti == RTTI_BUILDING) {
		auto const * b = static_cast<BuildingClass const *>(object);
		snap.CenterCell = b->Center_Coord().As_Cell();
		snap.LinkedBuilding = mover->ContainsLink(b);
		snap.BunkerOccupied = b->Class->Bunker && b->BunkerLinkedItem != nullptr;
		if (b->Class->IsGate) {
			snap.IsGateOpen = b->Is_Gate_Open();
			snap.GateAllied = b->House->Is_Ally(mover->House);
		}
		snap.LaserFencePassable = b->Class->IsLaserFence && (b->LaserFenceFrame == 12 || b->LaserFenceFrame == 8);
		snap.FirestormActive = b->Class->IsFirestormWall && b->House->FirestormDefenseActivated;
	} else if (rtti == RTTI_TERRAIN && mover->RTTI == RTTI_UNIT && !snap.IsAllied
		&& (mover->PrimaryWeapon != nullptr || mover->TClass->IsTrain)) {
		int const which = mover->What_Weapon_Should_I_Use(const_cast<ObjectClass *>(object));
		auto const * data = mover->Get_Class_Weapon_Data(which);
		auto const * weapon = data != nullptr ? data->Weapon : nullptr;
		snap.CanDestroyTerrain = weapon != nullptr && weapon->WarheadPtr != nullptr && weapon->WarheadPtr->IsWoodDestroyer;
	}
	return snap;
}

AStarMTContext::AStarMTContext(void)
	: PredictedWords(MAP_CELL_TOTAL / 64, 0),
	  SeenCellStamps(MAP_CELL_TOTAL, 0),
	  SeenPrunedStamps(MAP_CELL_TOTAL, 0),
	  SeenObjects(64, -1)
{
	ToggledPredictedCells.reserve(128);
}

void AStarMTContext::Begin_Search(FootClass const * ignore_foot, MTPathDependencies * output)
{
	Clear_Predicted_Cells();
	IgnoreFoot = ignore_foot;
	Recorded = output;
	if (g_BatchChains) g_ReplayRequest = {this, ignore_foot, output};
	SpeculativeCellBudget = 0;
	SmoothNodeBudget = 0;
	SmoothNodesExpanded = 0;
	SmoothMaxHierRetries = 0;
	SmoothNodeCapHit = false;
	OverflowedMoveCap = false;
	GraphLevels = 0;
	UsedInvalidCell = false;
	WallOnlyOverlayData = ignore_foot != nullptr && Classify_MT_Native_Foot(ignore_foot) != MTNativeFootKind::None;
	RecordThreats = output != nullptr && ignore_foot != nullptr && ignore_foot->House != nullptr
		&& ignore_foot->Threat_Avoidance_Value() != 0.0;
	if (++CurrentStamp > SearchStampMask) {
		std::fill(SeenZoneStamps.begin(), SeenZoneStamps.end(), 0u);
		std::fill(SeenThreatStamps.begin(), SeenThreatStamps.end(), 0u);
		std::fill(SeenCellStamps.begin(), SeenCellStamps.end(), 0u);
		std::fill(SeenPrunedStamps.begin(), SeenPrunedStamps.end(), 0u);
		CurrentStamp = 1;
	}
	if (output == nullptr) return;

	output->Cells.clear();
	output->PrunedCells.clear();
	output->Objects.clear();
	output->OccupierIndices.clear();
	output->Zones.clear();
	output->MissingCells.clear();
	output->Threats.clear();
	output->WallOnlyOverlayData = WallOnlyOverlayData;
	SeenZoneStamps.resize(Map.CellZoneCount, 0);
	if (RecordThreats && SeenThreatStamps.empty()) {
		SeenThreatStamps.resize(MAP_TOTAL_REGIONS, 0);
	}
	std::fill(SeenObjects.begin(), SeenObjects.end(), -1);
}

void AStarMTContext::Record_Zone(int index)
{
	if (Recorded == nullptr) {
		return;
	}
	if (index < 0 || index >= Map.CellZoneCount) {
		UsedInvalidCell = true;
		return;
	}
	if (SeenZoneStamps[index] == CurrentStamp) {
		return;
	}
	SeenZoneStamps[index] = CurrentStamp;
	MTZoneDependency dep{index, Map.CellZones[index].ZoneID};
	std::memcpy(dep.Subzones, Map.CellSubzones[index].SubzoneID, sizeof(dep.Subzones));
	Recorded->Zones.push_back(dep);
}

void AStarMTContext::Record_Threat(int region)
{
	if (!RecordThreats) {
		return;
	}
	if (region < 0 || region >= MAP_TOTAL_REGIONS) {
		UsedInvalidCell = true;
		return;
	}
	if (SeenThreatStamps[region] != CurrentStamp) {
		SeenThreatStamps[region] = CurrentStamp;
		Recorded->Threats.push_back({region, IgnoreFoot->House->Regions[region].Threat_Value()});
	}
}

void AStarMTContext::Toggle_Predicted_Cell(CellClass const * cell)
{
	if (cell == nullptr) {
		return;
	}
	int const idx = cell->CellID.X + cell->CellID.Y * MAP_CELL_W;
	if (idx < 0 || idx >= MAP_CELL_TOTAL) {
		return;
	}
	std::uint64_t const bit = std::uint64_t(1) << (idx & 63);
	PredictedWords[static_cast<std::size_t>(idx >> 6)] ^= bit;
	ToggledPredictedCells.push_back(idx);
}

bool AStarMTContext::Is_Predicted_Toggled(CellClass const * cell) const
{
	if (cell == nullptr) {
		return false;
	}
	int const idx = cell->CellID.X + cell->CellID.Y * MAP_CELL_W;
	if (idx < 0 || idx >= MAP_CELL_TOTAL) {
		return false;
	}
	std::uint64_t const bit = std::uint64_t(1) << (idx & 63);
	return (PredictedWords[static_cast<std::size_t>(idx >> 6)] & bit) != 0;
}

void AStarMTContext::Clear_Predicted_Cells(void)
{
	for (std::size_t i = 0; i < ToggledPredictedCells.size(); ++i) {
		int const idx = ToggledPredictedCells[i];
		PredictedWords[static_cast<std::size_t>(idx >> 6)] = 0;
	}
	ToggledPredictedCells.clear();
}

static std::size_t Object_Slot(std::vector<int> const & table, std::vector<MTObjectDependency> const & objects, std::uintptr_t address)
{
	std::size_t const mask = table.size() - 1;
	std::size_t slot = ((address >> 4) ^ (address >> 13) ^ (address >> 23)) & mask;
	while (table[slot] >= 0 && objects[table[slot]].Address != address) {
		slot = (slot + 1) & mask;
	}
	return slot;
}

int AStarMTContext::Record_Object(ObjectClass const * object)
{
	auto & objects = Recorded->Objects;
	std::uintptr_t const address = reinterpret_cast<std::uintptr_t>(object);
	std::size_t slot = Object_Slot(SeenObjects, objects, address);
	if (SeenObjects[slot] >= 0) return SeenObjects[slot];
	if (objects.size() * 2 >= SeenObjects.size()) {
		SeenObjects.assign(SeenObjects.size() * 2, -1);
		for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
			SeenObjects[Object_Slot(SeenObjects, objects, objects[i].Address)] = i;
		}
		slot = Object_Slot(SeenObjects, objects, address);
	}
	int const index = static_cast<int>(objects.size());
	objects.push_back({address, object->ID, Capture_MT_Object_Snapshot(object, IgnoreFoot), {}});
	SeenObjects[slot] = index;
	return index;
}

static void Check_Cell_Budget(AStarMTContext const & ctx)
{
	if (ctx.SpeculativeCellBudget && ctx.Recorded->Cells.size() + ctx.Recorded->MissingCells.size() >= ctx.SpeculativeCellBudget)
		throw SpeculativeCellLimit{};
}

void AStarMTContext::Record_Missing_Cell(int index)
{
	if (Recorded == nullptr || index < 0 || index >= MAP_CELL_TOTAL) {
		return;
	}
	if ((SeenCellStamps[index] & SearchStampMask) != CurrentStamp) {
		Check_Cell_Budget(*this);
		SeenCellStamps[index] = CurrentStamp;
		Recorded->MissingCells.push_back(index);
	}
}

void AStarMTContext::Record_Pruned_Cell(CellClass const * cell)
{
	if (cell == nullptr) {
		return;
	}
	int const idx = cell->CellID.X + cell->CellID.Y * MAP_CELL_W;
	if (idx < 0 || idx >= MAP_CELL_TOTAL || Map.Array[idx] != cell) {
		UsedInvalidCell = true;
		return;
	}
	if (Recorded == nullptr) {
		return;
	}
	if ((SeenCellStamps[idx] & SearchStampMask) == CurrentStamp || SeenPrunedStamps[idx] == CurrentStamp) {
		return;
	}
	if (SpeculativeCellBudget && Recorded->PrunedCells.size() >= SpeculativeCellBudget * 4) {
		throw SpeculativeCellLimit{};
	}
	SeenPrunedStamps[static_cast<std::size_t>(idx)] = CurrentStamp;
	unsigned char const flags = static_cast<unsigned char>((cell->IsUnderBridge ? 1u : 0u)
		| ((cell->AdjacentObjectCount != 0) ? 2u : 0u));
	Recorded->PrunedCells.push_back({idx, cell->Height, flags});
}

void AStarMTContext::Record_Cell(CellClass const * cell)
{
	if (cell == nullptr) {
		return;
	}
	if (Recorded == nullptr && cell->Tube == -1 && cell->BridgeOccupierPtr == nullptr) {
		auto const * const occupier = cell->OccupierPtr;
		if (occupier == nullptr) return;
		if (StrictNativeOccupiers && occupier->Next == nullptr && MTCombat::Is_Native_Unit(*occupier)
			&& MTCombat::Has_Drive_Locomotor(static_cast<UnitClass const *>(occupier)->Locomotion)) {
			return;
		}
	}
	bool bibbed_unrecorded = false;
	auto check_parallel_occupiers = [&]() {
		if (!MTRuntime::In_Parallel_Region()) return;
		for (int layer = 0; layer < 2; ++layer) {
			auto first = layer == 0 ? cell->OccupierPtr : cell->BridgeOccupierPtr;
			for (auto object = first; object != nullptr; object = object->Next) {
				if (StrictNativeOccupiers) {
					if (!Is_Strict_Native_Occupier(object)) {
						throw SerialPathRequired{};
					}
					if (Recorded == nullptr && layer == 0 && Is_Native<BuildingClass>(*object)) {
						auto const * const b = static_cast<BuildingClass const *>(object);
						if (b->Class != nullptr && b->Class->IsBibbed) bibbed_unrecorded = true;
					}
				} else if (object->Is_Foot()) {
					if (!Read_Safe_Locomotor(static_cast<FootClass const *>(object))) {
						throw SerialPathRequired{};
					}
				} else if (!Is_Native<BuildingClass>(*object) && !Is_Native<TerrainClass>(*object)) {
					if (NonNativeWorker == nullptr) throw SerialPathRequired{};
					int expected = -1;
					if (!NonNativeWorker->compare_exchange_strong(expected, ActiveWorkerIndex, std::memory_order_acq_rel)
						&& expected != ActiveWorkerIndex) {
						throw SerialPathRequired{};
					}
				}
			}
		}
	};
	int const idx = cell->CellID.X + cell->CellID.Y * MAP_CELL_W;
	if (idx < 0 || idx >= MAP_CELL_TOTAL || Map.Array[idx] != cell) {
		check_parallel_occupiers();
		return;
	}
	if ((SeenCellStamps[idx] & SearchStampMask) == CurrentStamp) {
		return;
	}
	SeenCellStamps[static_cast<std::size_t>(idx)] = CurrentStamp;
	if (cell->Tube != -1) {
		auto const * tube = cell->Get_Tunnel();
		if (tube == nullptr || !Is_Search_Cell(tube->Exit)) throw UnsafePathCell{};
	}
	check_parallel_occupiers();
	if (Recorded == nullptr) {
		if (bibbed_unrecorded) Record_Cell(&cell->Adjacent_Cell(FACING_E));
		return;
	}

	Check_Cell_Budget(*this);
	MTCellDependency dep;
	dep.CellIndex = idx;
	dep.Snapshot = Capture_MT_Cell_Snapshot(cell, IgnoreFoot, WallOnlyOverlayData);

	bool bibbed = false;
	for (int layer = 0; layer < 2; ++layer) {
		auto first = cell->Cell_Occupier(layer != 0);
		if (layer == 0 && first != nullptr && first == IgnoreFoot && cell->CellID == IgnoreFoot->Get_Cell()) {
			first = first->Next;
		}
		for (auto live = first; live != nullptr; live = live->Next) {
			if (live == IgnoreFoot) throw SerialPathRequired{};
			Recorded->OccupierIndices.push_back(Record_Object(live));
			if (layer == 0 && live->RTTI == RTTI_BUILDING && static_cast<BuildingClass const *>(live)->Class->IsBibbed) bibbed = true;
		}
		dep.OccupierEnd[layer] = Recorded->OccupierIndices.size();
	}
	Recorded->Cells.push_back(dep);
	// A bibbed foundation also checks the building in the cell immediately east.
	if (bibbed) Record_Cell(&cell->Adjacent_Cell(FACING_E));
}

void AStarMTContext::Record_Cell_And_Neighbors(CellClass const * cell)
{
	if (cell == nullptr) {
		return;
	}
	Cell const center = cell->CellID;
	int const index = center.X + center.Y * MAP_CELL_W;
	bool const indexed = index >= 0 && index < MAP_CELL_TOTAL && Map.Array[index] == cell;
	if (indexed && (SeenCellStamps[index] & (SearchStampMask | NeighborhoodRecorded)) == (CurrentStamp | NeighborhoodRecorded)) return;
	if (!indexed && &Map[center] != cell) throw UnsafePathCell{};
	Record_Cell(cell);
	for (int f = FACING_FIRST; f < FACING_COUNT; ++f) {
		Cell const adj = center + AdjacentCell[f];
		int const idx = adj.X + adj.Y * MAP_CELL_W;
		if (idx >= 0 && idx < MAP_CELL_TOTAL) {
			if ((SeenCellStamps[idx] & SearchStampMask) == CurrentStamp) continue;
			if (Map.Array[idx] != nullptr) {
				Record_Cell(Map.Array[idx]);
			} else if (Recorded != nullptr) {
				Record_Missing_Cell(idx);
			}
		}
	}
	if (indexed) SeenCellStamps[index] |= NeighborhoodRecorded;
}

namespace {

struct WorkerAStarWorkspace {
	AStarClass Finder;
	AStarMTContext Context;
	unsigned int SyncedStride{0};
	int SyncedSubzoneCounts[SUBZONE_COUNT]{0, 0, 0};
	std::uint64_t SyncedResetEpoch{0};

	WorkerAStarWorkspace(void)
	{
		Finder.Set_MT_Context(&Context);
	}

	void Ensure_Synced(std::uint64_t reset_epoch)
	{
		bool needs_sync = (SyncedResetEpoch != reset_epoch) || (SyncedStride != MapCellStride);
		for (int i = 0; i < SUBZONE_COUNT; ++i) {
			if (SyncedSubzoneCounts[i] != Map.SubzoneTrackingEntryCount[i]) {
				needs_sync = true;
			}
		}
		if (!needs_sync) {
			return;
		}
		Finder.Sync_Worker_Buffers(MapCellStride, Map.SubzoneTrackingEntryCount);
		SyncedStride = MapCellStride;
		for (int i = 0; i < SUBZONE_COUNT; ++i) {
			SyncedSubzoneCounts[i] = Map.SubzoneTrackingEntryCount[i];
		}
		SyncedResetEpoch = reset_epoch;
	}
};

// Each participating thread owns its buffers for the lifetime of that dispatch thread.
WorkerAStarWorkspace & Workspace_For_Dispatch(std::uint64_t reset_epoch)
{
	thread_local std::unique_ptr<WorkerAStarWorkspace> workspace;
	if (!workspace) workspace = std::make_unique<WorkerAStarWorkspace>();
	workspace->Ensure_Synced(reset_epoch);
	return *workspace;
}

struct PathZoneEndpoints {
	Cell HierFrom;
	Cell HierTo;
	int FromZone;
	int ToZone;
	bool Hierarchical;

	bool operator==(PathZoneEndpoints const & other) const
	{
		return HierFrom == other.HierFrom && HierTo == other.HierTo && FromZone == other.FromZone
			&& ToZone == other.ToZone && Hierarchical == other.Hierarchical;
	}
};

PathZoneEndpoints Capture_Zone_Endpoints(FootClass * foot, Cell const & from, Cell const & to)
{
	bool const bridge = Map[to].IsUnderBridge;
	MZoneType const mzone = foot->TClass->MZone;
	Cell const hier_from = Map.Get_Bridge_Zone_Connection_Cell(&Map[from], foot->IsOnBridge);
	Cell const hier_to = Map.Get_Bridge_Zone_Connection_Cell(&Map[to], bridge);
	bool const hierarchical = !foot->TClass->IsTrain && foot->IsInPlayfield && !foot->Is_Allowed_To_Leave_Map()
		&& Map.In_Local_Radar(hier_from) && Map.In_Local_Radar(hier_to);
	return {hier_from, hier_to, Map.Get_Cell_Zone(&from, mzone, foot->IsOnBridge),
		Map.Get_Cell_Zone(&to, mzone, bridge), hierarchical};
}

unsigned int Traversed_Graph_Levels(PathZoneEndpoints const & ends)
{
	unsigned int levels = 0;
	if (ends.Hierarchical && ends.FromZone == ends.ToZone) {
		auto const & from = Map.CellSubzones[Map.Get_Cell_Zone_Index(ends.HierFrom)];
		auto const & to = Map.CellSubzones[Map.Get_Cell_Zone_Index(ends.HierTo)];
		for (int level = 0; level < SUBZONE_COUNT; ++level) {
			if (from.SubzoneID[level] != to.SubzoneID[level]) {
				levels |= 1u << level;
			}
		}
	}
	return levels;
}

struct MoverState {
	TechnoTypeClass const * Type;
	ILocomotion const * Locomotor;
	WeaponTypeClass const * PrimaryWeapon;
	int ID;
	HousesType HouseID;
	bool CanLeave;
	bool Crusher;
	bool Equipped;
	bool DealsDamage;
	bool Human;
	bool Campaign;
	bool Initializing;
	bool ActiveGame;
	bool DebugMap;

	bool operator==(MoverState const &) const = default;
};

MoverState Capture_Mover(FootClass const * foot)
{
	return {foot->TClass, foot->Locomotion, foot->PrimaryWeapon, foot->ID, foot->House->HeapID, foot->Is_Allowed_To_Leave_Map(),
		foot->TClass->IsCrusher || foot->Has_Ability(ABILITY_CRUSHER), foot->Is_Weapon_Equipped(),
		foot->RTTI == RTTI_INFANTRY && foot->Combat_Damage(-1) > 0, foot->House->Is_Human_Player(),
		Session.Type == GAME_NORMAL, ScenarioInit != 0, GameActive, Debug_Map};
}

struct BlockerPath {
	Cell Start;
	FacingType Moves[24]{};
	int Length{0};

	bool operator==(BlockerPath const & other) const
	{
		return Start == other.Start && Length == other.Length && std::equal(Moves, Moves + Length, other.Moves);
	}
};

ObjectClass const * Find_Collision_Blocker(FootClass const * mover)
{
	AStarMTContext const * const ctx = AStarMTContext::Current();
	bool const strict_native = ctx != nullptr && ctx->StrictNativeOccupiers && MTRuntime::In_Parallel_Region();
	auto check_cell_safe = [&](CellClass const & c) {
		if (strict_native ? !Native_Serial_Occupiers(c) : !Read_Safe_Occupiers(c)) {
			throw SerialPathRequired{};
		}
	};
	auto const & from = Peek_Cell(mover->Get_Cell());
	Cell const forward = Adjacent_Cell(from.CellID, mover->PrimaryFacing.Current().As_Dir8());
	auto const & next = Peek_Cell(forward);
	check_cell_safe(next);
	bool const bridge = next.IsUnderBridge && (abs(from.Height - next.Height) > 3 || mover->IsOnBridge);
	if (auto first = Skip_Self(next.Cell_Occupier(bridge), mover)) {
		return first;
	}
	int const height = next.Height + (bridge ? BRIDGE_CELL_HEIGHT : 0);
	Coord const target(forward, height * LEVEL_LEPTON_H);
	for (int y = -2; y <= 2; ++y) {
		for (int x = -2; x <= 2; ++x) {
			auto const & neighbor = Peek_Cell(forward + Cell(x, y));
			check_cell_safe(neighbor);
			auto obj = neighbor.Cell_Occupier(neighbor.IsUnderBridge && abs(neighbor.Height - height) > 2);
			for (; obj != nullptr; obj = obj->Next) {
				if (obj != mover && obj->Is_Foot() && static_cast<FootClass *>(obj)->Locomotion->Is_Moving_Here(target)) {
					return obj;
				}
			}
		}
	}
	return nullptr;
}

// Only the paths marked by collision avoidance depend on a blocker's remaining steps.
void Capture_Collision_Paths(
	FootClass const * mover, AStarClass::ObstacleAvoidanceType avoidance, std::vector<BlockerPath> & paths)
{
	paths.clear();
	if (avoidance == AStarClass::AVOIDANCE_NONE) return;
	for (auto obj = Find_Collision_Blocker(mover); obj != nullptr; obj = Skip_Self(obj->Next, mover)) {
		if (obj->RTTI != RTTI_UNIT && obj->RTTI != RTTI_INFANTRY) continue;
		auto const * blocker = static_cast<FootClass const *>(obj);
		if (avoidance != AStarClass::AVOIDANCE_HARD && (mover->TClass == blocker->TClass
			|| mover->TClass->MaxSpeed <= blocker->TClass->MaxSpeed || !Map.In_Local_Radar(blocker->LastPathingCell, true))) continue;
		if (blocker->Path[0] == FACING_NONE || blocker->Path[1] == FACING_NONE
			|| (obj->RTTI == RTTI_INFANTRY && blocker->Path[2] == FACING_NONE)) continue;
		auto & path = paths.emplace_back();
		path.Start = blocker->LastPathingCell;
		static_assert(ARRAY_SIZE(path.Moves) == ARRAY_SIZE(blocker->Path));
		while (path.Length < ARRAY_SIZE(path.Moves) && blocker->Path[path.Length] != FACING_NONE) {
			path.Moves[path.Length] = blocker->Path[path.Length];
			++path.Length;
		}
	}
}

RA2ExtHost::AllianceRow Capture_Allies(HouseClass const * house)
{
	if (!house) return {};
	if (!RA2ExtHost::Has_Extended_Alliances()) return {house->Get_Ally_Flags(), 0};
	auto row = RA2ExtHost::Game().Get_Alliance_Row(house->HeapID);
	row[0] = (row[0] & UINT64_C(0xffffffff00000000)) | house->Get_Ally_Flags();
	return row;
}

struct SpeculativePathEntry {
	MTPathDependencies Inputs;
	MoverState Mover{};
	std::vector<BlockerPath> CollisionPaths;
	FootClass * Foot{nullptr};
	HouseClass const * House{nullptr};
	TechnoClass const * SlaveOwner{nullptr};
	TechnoClass const * RadioLink0{nullptr};
	AbstractClass * NavCom{nullptr};
	AbstractClass * TarCom{nullptr};
	MTApproachPrediction const * Approach{};
	int HuntTargetID{};
	Coord HuntTargetPosition{0, 0, 0};
	AbstractClass * ArchiveTarget{nullptr};
	Cell Source{0, 0};
	Cell Dest{0, 0};
	CellClass const * RedirectTarget{nullptr};
	int PathOffset{0};
	Cell FootCell{0, 0};
	Cell ParasiteVictimCell{0, 0};
	Coord PositionCoord{0, 0, 0};
	Coord HeadToCoord{0, 0, 0};
	MissionType Mission{MISSION_NONE};
	int Cloak{0};
	RA2ExtHost::AllianceRow HouseAllies{};
	double ThreatAvoidance{0.0};
	PathZoneEndpoints ZoneEndpoints{};
	unsigned int GraphLevels{0};
	std::array<std::uint64_t, SUBZONE_COUNT> GraphVersions{};
	std::size_t FirstGraphEdit{0};
	FacingType Facing{FACING_NONE};
	bool IsOnBridge{false};
	bool IsInPlayfield{false};
	bool IsTethered{false};
	bool IsIronCurtained{false};
	AStarClass::ObstacleAvoidanceType Avoidance{AStarClass::AVOIDANCE_NONE};

	bool Computed{false};
	bool BudgetDeferred{false};
	bool Consumed{false};
	bool Found{false};
	PathStruct OutPath{};
	std::vector<FacingType> Moves;
	std::vector<unsigned int> Heights;
};

struct SmoothMoverOrderSnapshot {
	MoverState Mover{};
	HouseClass const * House{nullptr};
	TechnoClass const * SlaveOwner{nullptr};
	TechnoClass const * RadioLink0{nullptr};
	AbstractClass * NavCom{nullptr};
	AbstractClass * TarCom{nullptr};
	int HuntTargetID{0};
	Coord HuntTargetPosition{0, 0, 0};
	AbstractClass * ArchiveTarget{nullptr};
	Cell FootCell{0, 0};
	Cell ParasiteVictimCell{0, 0};
	Coord PositionCoord{0, 0, 0};
	Coord HeadToCoord{0, 0, 0};
	MissionType Mission{MISSION_NONE};
	int Cloak{0};
	RA2ExtHost::AllianceRow HouseAllies{};
	double ThreatAvoidance{0.0};
	FacingType Facing{FACING_NONE};
	bool IsOnBridge{false};
	bool IsInPlayfield{false};
	bool IsTethered{false};
	bool IsIronCurtained{false};
};

SmoothMoverOrderSnapshot Capture_Smooth_Mover_Orders(FootClass const * foot, UnitClass const * hunt_target)
{
	SmoothMoverOrderSnapshot snap{};
	snap.Mover = Capture_Mover(foot);
	snap.House = foot->House;
	snap.SlaveOwner = foot->SlaveOwner;
	snap.RadioLink0 = foot->HasAnyLink() ? foot->GetNthLinkConst(0) : nullptr;
	snap.NavCom = foot->NavCom;
	snap.TarCom = foot->TarCom;
	if (hunt_target != nullptr) {
		snap.HuntTargetID = hunt_target->ID;
		snap.HuntTargetPosition = hunt_target->Position;
	}
	snap.ArchiveTarget = foot->ArchiveTarget;
	snap.FootCell = foot->Get_Cell();
	snap.ParasiteVictimCell = Get_Parasite_Victim_Cell(foot);
	snap.PositionCoord = foot->PositionCoord;
	snap.HeadToCoord = foot->Locomotion != nullptr ? Coord(foot->Locomotion->Head_To_Coord()) : COORD_NONE;
	snap.Mission = foot->Get_Mission();
	snap.Cloak = static_cast<int>(foot->Cloak);
	snap.HouseAllies = Capture_Allies(foot->House);
	snap.ThreatAvoidance = foot->Threat_Avoidance_Value();
	snap.Facing = foot->PrimaryFacing.Current().As_Dir8();
	snap.IsOnBridge = foot->IsOnBridge != 0;
	snap.IsInPlayfield = foot->IsInPlayfield != 0;
	snap.IsTethered = foot->IsTethered != 0;
	snap.IsIronCurtained = foot->IsIronCurtained();
	return snap;
}

struct SmoothScanCandidate {
	FootClass * Foot{nullptr};
	int FootID{0};
	int HouseID{0};
	int LogicIndex{0};
	Cell Source{0, 0};
	Cell RawDest{0, 0};
	Cell Dest{0, 0};
	UnitClass * HuntTarget{nullptr};
	Coord HuntOrigin{0, 0, 0};
	Coord HuntTargetCenter{0, 0, 0};
	int HuntWeaponRange{0};
	int PathOffset{0};
	AStarClass::ObstacleAvoidanceType Avoidance{AStarClass::AVOIDANCE_NONE};
	FacingType StepProbeStep{FACING_NONE};
	FacingType StepProbeNextStep{FACING_NONE};
	Coord StepProbeOrigin{0, 0, 0};
	Coord StepProbeDest{0, 0, 0};
	bool StepProbeAdvancing{false};
	bool DeferredStepProbe{false};
	bool IsJamRepath{false};
	bool IsNewNavCom{false};
	bool HasHuntApproach{false};
	bool ForceSerialSearch{false};
	SmoothMoverOrderSnapshot OrderSnap{};
};

struct SmoothPathEntry : SmoothScanCandidate {
	CellClass const * RedirectTarget{nullptr};
	int NodesSpent{0};
	bool ApproachFailed{false};
	bool DestResolved{false};
	bool Computed{false};
	bool Found{false};
	bool JamCapped{false};
	bool NeedsSerialReplay{false};
	bool Consumed{false};
	bool LiveFallback{false};
	bool Stale{false};
	bool SameCell{false};
	bool HasNegativeDeps{false};
	PathZoneEndpoints NegativeZoneEndpoints{};
	std::vector<BlockerPath> NegativeCollisionPaths;
	std::array<std::uint64_t, SUBZONE_COUNT> NegativeGraphVersions{};
	MTPathDependencies NegativeDeps{};
	PathStruct OutPath{};
	std::vector<FacingType> Moves;
	std::vector<unsigned int> Heights;
};

void Init_Smooth_Entry_From_Candidate(SmoothPathEntry & dst, SmoothScanCandidate const & src)
{
	static_cast<SmoothScanCandidate &>(dst) = src;
	dst.RedirectTarget = nullptr;
	dst.NodesSpent = 0;
	dst.ApproachFailed = false;
	dst.DestResolved = false;
	dst.Computed = false;
	dst.Found = false;
	dst.JamCapped = false;
	dst.NeedsSerialReplay = false;
	dst.Consumed = false;
	dst.LiveFallback = false;
	dst.Stale = false;
	dst.SameCell = false;
	dst.HasNegativeDeps = false;
	dst.NegativeZoneEndpoints = {};
	dst.NegativeGraphVersions = {};
	dst.NegativeCollisionPaths.clear();
	auto & deps = dst.NegativeDeps;
	deps.Cells.clear();
	deps.PrunedCells.clear();
	deps.Objects.clear();
	deps.OccupierIndices.clear();
	deps.Zones.clear();
	deps.MissingCells.clear();
	deps.Threats.clear();
	deps.WallOnlyOverlayData = false;
	dst.OutPath = {};
	dst.Moves.clear();
	dst.Heights.clear();
}

struct RetainedSmoothRequest {
	FootClass * Foot{nullptr};
	int FootID{0};
	int DeferredFrame{0};
	Cell Source{0, 0};
	Cell RawDest{0, 0};
	int PathOffset{0};
	AStarClass::ObstacleAvoidanceType Avoidance{AStarClass::AVOIDANCE_NONE};
	bool IsJamRepath{false};
};

struct SmoothFootMemo {
	int NegativeFrame{-1};
	Cell NegativeDest{0, 0};
	int MismatchFrame{-1};
	int MismatchStreak{0};
};

struct SmoothLookupSlot {
	std::uint32_t Stamp{0};
	int BatchIndex{-1};
	FootClass const * Foot{nullptr};
	int FootID{0};
};

constexpr int SMOOTH_FRESH_MAX_NODES = 16384;
constexpr int SMOOTH_FRESH_MAX_RETRIES = 5;
constexpr int SMOOTH_JAM_MAX_RETRIES = 2;
constexpr int SMOOTH_MISMATCH_BYPASS_STREAK = 3;
constexpr int SMOOTH_MEMO_MAX_AGE = 64;

struct SmoothConfigSnapshot {
	bool Configured{false};
	bool Enabled{false};
	bool FlowField{true};
	bool AllowMP{false};
	int Quota{256};
	int JamMaxNodes{4096};

	std::uint64_t Pack() const
	{
		std::uint64_t v = 0;
		if (Configured) v |= (UINT64_C(1) << 0);
		if (Enabled) v |= (UINT64_C(1) << 1);
		if (FlowField) v |= (UINT64_C(1) << 2);
		if (AllowMP) v |= (UINT64_C(1) << 3);
		v |= (static_cast<std::uint64_t>(static_cast<std::uint32_t>(Quota) & 0xFFFFu) << 8);
		v |= (static_cast<std::uint64_t>(static_cast<std::uint32_t>(JamMaxNodes) & 0xFFFFFu) << 24);
		return v;
	}

	static SmoothConfigSnapshot Unpack(std::uint64_t v)
	{
		SmoothConfigSnapshot s;
		s.Configured = (v & (UINT64_C(1) << 0)) != 0;
		s.Enabled = (v & (UINT64_C(1) << 1)) != 0;
		s.FlowField = (v & (UINT64_C(1) << 2)) != 0;
		s.AllowMP = (v & (UINT64_C(1) << 3)) != 0;
		s.Quota = static_cast<int>((v >> 8) & 0xFFFFu);
		s.JamMaxNodes = static_cast<int>((v >> 24) & 0xFFFFFu);
		return s;
	}
};

struct MTPathfinderState {
	struct IndexedObject {
		ObjectClass const * Object;
		int Next;
	};
	std::atomic<std::uint64_t> GraphVersionStamp{1};
	std::uint64_t MapResetEpoch{1};
	std::array<std::uint64_t, SUBZONE_COUNT> GraphVersions{};
	unsigned int NonlocalGraphLevels{0};
	std::vector<Cell> ChangedSubzoneBlocks;
	std::size_t LastWaveEdit{0};
	int WaveEnd{0};
	int WaveDispatches{0};
	int ClearBatchTarget{0};
	int AvoidanceBatchTarget{0};
	int RollingHits{0};
	int RollingInvalidations{0};
	int PendingUnconsumed{0};
	unsigned int PrecomputedStride{0};
	Rect PlayBounds{};
	Rect LocalBounds{};
	bool TickActive{false};
	bool SmoothTickActive{false};
	LogicClass * TickLogic{nullptr};
	std::vector<int> Buckets;
	std::vector<IndexedObject> Order;
	std::array<SpeculativePathEntry, MT_CACHE_SLOTS> Entries;
	std::unique_ptr<WorkerAStarWorkspace> DirectWorkspace;
	std::vector<ObjectClass const *> LiveOccupiers;
	std::vector<BlockerPath> LiveCollisionPaths;

	std::atomic<std::uint64_t> SmoothConfigPacked{SmoothConfigSnapshot{}.Pack()};

	std::vector<SmoothPathEntry> SmoothBatchPool;
	std::span<SmoothPathEntry> SmoothBatch;
	std::vector<std::vector<SmoothScanCandidate>> SmoothScanChunks;
	std::vector<SmoothScanCandidate> SmoothCandidates;
	std::vector<std::vector<int>> SmoothBuckets;
	std::vector<int> SmoothActiveHouses;
	std::vector<std::size_t> SmoothBucketPositions;
	std::vector<int> SmoothLastTier1IDs;
	std::vector<SmoothLookupSlot> SmoothLookup;
	std::uint32_t SmoothLookupGen{1};
	std::vector<int> HouseRotationCursor;
	int HouseStartCursor{0};
	int LastSmoothFrame{-1};
	std::vector<MTFlowRequest> SmoothFlowReqs;
	std::vector<int> SmoothFlowIndices;
	SmoothConfigSnapshot TickSmoothConfig{};
	std::uint64_t SmoothTickStartEpoch{0};
	std::vector<std::pair<FootClass const *, int>> CandidateKeys;
	std::vector<SmoothLookupSlot> CandidateLookup;
	std::uint32_t CandidateLookupGen{1};
	std::map<std::pair<std::uintptr_t, int>, SmoothFootMemo> FootMemo;
	std::vector<RetainedSmoothRequest> NextRetainedDeferred;

	std::atomic<std::uint64_t> StatPrecomputed{0};
	std::atomic<std::uint64_t> StatDirectDispatch{0};
	std::atomic<std::uint64_t> StatDirect{0};
	std::atomic<std::uint64_t> StatUnused{0};
	std::atomic<std::uint64_t> StatHits{0};
	std::atomic<std::uint64_t> StatInvalidated{0};
	std::atomic<std::uint64_t> StatBudgetDeferred{0};
	std::atomic<std::uint64_t> StatSmoothBatch{0};
	std::atomic<std::uint64_t> StatSmoothDeferred{0};
	std::atomic<std::uint64_t> StatSmoothJamCapped{0};
	std::atomic<std::uint64_t> StatSmoothSerialFallback{0};
	std::atomic<std::uint64_t> StatSmoothSerialReplay{0};
	std::atomic<std::uint64_t> StatSmoothNegativeDeferred{0};
};

std::size_t Logic_Bucket(MTPathfinderState const & st, ObjectClass const * object)
{
	auto const address = reinterpret_cast<std::uintptr_t>(object);
	return ((address >> 4) ^ (address >> 13) ^ (address >> 23)) & (st.Buckets.size() - 1);
}

int Logic_Index(MTPathfinderState const & st, ObjectClass const * object)
{
	for (int i = st.Buckets[Logic_Bucket(st, object)]; i >= 0; i = st.Order[i].Next) {
		if (st.Order[i].Object == object) return i;
	}
	return -1;
}

void Index_Logic(MTPathfinderState & st, LogicClass const & logic)
{
	int const count = logic.Count();
	int prefix = 0;
	if (st.Buckets.size() < static_cast<std::size_t>(count) * 2) {
		std::size_t size = 4;
		while (size < static_cast<std::size_t>(count) * 2) size *= 2;
		st.Buckets.assign(size, -1);
	} else {
		int const common = std::min(count, static_cast<int>(st.Order.size()));
		while (prefix < common && st.Order[prefix].Object == logic[prefix]) ++prefix;
		// Each bucket links indices from highest to lowest, so removing the suffix only pops heads.
		for (int i = static_cast<int>(st.Order.size()) - 1; i >= prefix; --i) {
			auto const & old = st.Order[i];
			st.Buckets[Logic_Bucket(st, old.Object)] = old.Next;
		}
	}
	st.Order.resize(count);
	for (int i = prefix; i < count; ++i) {
		auto * obj = logic[i];
		auto & head = st.Buckets[Logic_Bucket(st, obj)];
		st.Order[i] = {obj, head};
		head = i;
	}
}

MTPathfinderState & State(void)
{
	static MTPathfinderState state;
	return state;
}

Cell Coarse_Block(Cell const & cell)
{
	int const width = 1 << (SUBZONE_COARSE + 1);
	return Cell(cell.X / width, cell.Y / width);
}

bool Local_Graph_Changed(SpeculativePathEntry const & entry, std::vector<Cell> const & changed)
{
	if (entry.GraphLevels == 0 || entry.FirstGraphEdit == changed.size()) {
		return false;
	}
	// Finer searches stay within their coarse parent unless crush traversal or a retry opens another edge.
	if ((entry.GraphLevels & (1u << SUBZONE_COARSE)) != 0 || Map.ZoneConnections.Count() != 0
		|| MZonePassability[entry.Foot->TClass->MZone][PASSABLE_CRUSH] == TRAVERSAL_PASSABLE) {
		return true;
	}
	Cell const block = Coarse_Block(entry.ZoneEndpoints.HierFrom);
	if (block != Coarse_Block(entry.ZoneEndpoints.HierTo)
		|| Map.CellSubzones[Map.Get_Cell_Zone_Index(entry.ZoneEndpoints.HierFrom)].SubzoneID[SUBZONE_COARSE] == 0) {
		return true;
	}
	for (std::size_t i = entry.FirstGraphEdit; i < changed.size(); ++i) {
		Cell const & edit = changed[i];
		if (abs(edit.X - block.X) <= 2 && abs(edit.Y - block.Y) <= 2) {
			return true;
		}
	}
	return false;
}

bool Collect_Live_Occupiers(MTPathDependencies const & inputs, std::vector<ObjectClass const *> & live_objects)
{
	live_objects.clear();
	live_objects.reserve(inputs.Objects.size());
	std::size_t cursor = 0;
	for (auto const & dep : inputs.Cells) {
		auto const * cell = Map.Array[dep.CellIndex];
		if (cell == nullptr) return false;
		for (int layer = 0; layer < 2; ++layer) {
			auto live = cell->Cell_Occupier(layer != 0);
			while (cursor < dep.OccupierEnd[layer]) {
				std::size_t const index = inputs.OccupierIndices[cursor++];
				auto const & expected = inputs.Objects[index];
				if (live == nullptr || reinterpret_cast<std::uintptr_t>(live) != expected.Address || live->ID != expected.ID) {
					return false;
				}
				// Each distinct occupier gets its index on first encounter.
				if (index > live_objects.size()) return false;
				if (index == live_objects.size()) live_objects.push_back(live);
				live = live->Next;
			}
			if (live != nullptr) return false;
		}
	}
	return live_objects.size() == inputs.Objects.size();
}

bool Train_Start_Available(FootClass const * foot, Cell const & source)
{
	FacingType const facing = foot->PrimaryFacing.Current().As_Dir8();
	for (int f = FACING_FIRST; f < FACING_COUNT; ++f) {
		int const delta = abs(f - static_cast<int>(facing));
		if (delta > FACING_E && delta < FACING_W) {
			Cell const rear = Adjacent_Cell(source, static_cast<FacingType>(f));
			if (!Is_Search_Cell(rear)) return false;
		}
	}
	return true;
}

bool Record_Collision_Tunnels(std::vector<BlockerPath> const & paths, AStarMTContext & ctx)
{
	for (auto const & path : paths) {
		if (std::find(path.Moves, path.Moves + path.Length, FACING_COUNT) == path.Moves + path.Length) continue;
		Cell cell = path.Start;
		for (int i = 0; i < path.Length; ++i) {
			FacingType const dir = path.Moves[i];
			if (dir == FACING_COUNT) {
				if (!Is_Search_Cell(cell)) return false;
				CellClass const & entrance = Map[cell];
				TubeClass const * tube = entrance.Get_Tunnel();
				if (tube == nullptr || !Is_Search_Cell(tube->Exit)) return false;
				ctx.Record_Cell(&entrance);
				cell = tube->Exit;
			} else if (dir >= FACING_FIRST && dir < FACING_COUNT) {
				cell = Adjacent_Cell(cell, dir);
			} else {
				return false;
			}
		}
	}
	return true;
}

bool Cell_Contains_Mover(CellClass const & cell, FootClass const * mover)
{
	for (auto first : {cell.OccupierPtr, cell.BridgeOccupierPtr}) {
		for (auto object = first; object != nullptr; object = object->Next) {
			if (object == mover) return true;
		}
	}
	return false;
}

UnitClass * Validate_Hunt_Approach(FootClass & foot, MTApproachPrediction const & approach, AbstractClass * target)
{
	if (!Is_Native<UnitClass>(foot) || foot.CurrentMission != MISSION_HUNT || foot.MissionQueue != MISSION_NONE
		|| foot.Mission_Timer_Value() != 0 || foot.Strength <= 0 || !MTCombat::Has_Drive_Locomotor(foot.Locomotion)
		|| foot.Locomotion->Get_Track_Number() != -1 || foot.PrimaryFacing.Is_Rotating() || foot.IsOnBridge
		|| foot.unknown_bool_6AC || foot.IsAttackedByLocomotor || foot.LocomotorTarget || foot.BunkerLinkedItem
		|| foot.InOpenToppedTransport || foot.SpawnManager || foot.ParasiteImUsing || foot.Is_Draining() || foot.RouteQueue.Count()) return nullptr;
	auto const & unit = static_cast<UnitClass const &>(foot);
	auto const * type = unit.Class;
	if (type->StupidHunt || type->DeploysInto || type->CloseRange || type->DeployToFire || type->BalloonHover || type->OpenTopped
		|| type->OmniCrusher || type->IsTrain || type->IsSubterranean || type->Speed == SPEED_WINGED
		|| unit.Deployed || unit.Deploying || unit.Undeploying || type->Weapons[1].Weapon || type->EliteWeapons[1].Weapon
		|| (!type->CanApproachTarget && foot.House->Is_Human_Player())) return nullptr;

	Cell const target_cell = Coord(approach.TargetX, approach.TargetY).As_Cell();
	Cell source = foot.Destination_Coord().As_Cell();
	if (!Is_Search_Cell(target_cell) || !Is_Search_Cell(source) || Map[source].IsUnderBridge || Map[target_cell].IsUnderBridge) return nullptr;
	if (!target) {
		// Combat exports the predicted coordinates. Bind a newly acquired target to its live identity at consumption.
		target = Map[target_cell].OccupierPtr;
		if (!target || static_cast<ObjectClass *>(target)->Next) return nullptr;
	}
	if (!Is_Native<UnitClass>(*target)) return nullptr;
	auto & enemy = *static_cast<UnitClass *>(target);
	if (!enemy.IsActive || enemy.IsInLimbo || enemy.IsOnBridge || !enemy.TClass || !enemy.House || !Read_Safe_Locomotor(&enemy)) return nullptr;
	auto const * data = foot.Get_Class_Weapon_Data(0);
	if (!data || !data->Weapon || !data->Weapon->Bullet || !data->Weapon->WarheadPtr) return nullptr;
	Coord const center = enemy.Center_Coord();
	if (center.X != approach.TargetX || center.Y != approach.TargetY || foot.House->Is_Ally(&enemy)
		|| ((type->IsCrusher || foot.Has_Ability(ABILITY_CRUSHER))
			&& !foot.House->Is_Human_Player() && foot.Distance(&enemy) < Rule->CrushDistance)) return nullptr;

	int range = foot.Weapon_Range(0);
	if (range >= 0x200) range -= 0x80;
	range = static_cast<int>(double(range) - 179.2);
	if (range > 0 && range < CELL_LEPTON) range = CELL_LEPTON;
	auto const facing = DirType().Direction(center, foot.Center_Coord()).As_Dir256();
	if (range != approach.Range || facing != approach.Direction
		|| (_controlfp(0, 0) & (MTCombat::PredictionFPMask | _EM_AMBIGUOUS)) != approach.FPControl) return nullptr;

	return &enemy;
}

CellClass * Hunt_Approach_Cell(SpeculativePathEntry const & entry, WorkerAStarWorkspace & ws)
{
	auto & foot = *entry.Foot;
	auto const & approach = *entry.Approach;
	auto & enemy = *static_cast<UnitClass *>(entry.TarCom);
	if ((_controlfp(0, 0) & (MTCombat::PredictionFPMask | _EM_AMBIGUOUS)) != approach.FPControl
		|| foot.In_Range(&enemy, 0)) return nullptr;
	Cell const target_cell = Coord(approach.TargetX, approach.TargetY).As_Cell();
	Cell const source = entry.Source;
	MZoneType const mzone = foot.TClass->MZone;
	if (!Map.CellZones || !Map.CellSubzones || Map.CellZoneCount <= 0 || !Map.Zones[mzone]) return nullptr;
	int const zone = Map.Get_Cell_Zone(&source, mzone, false);
	auto const weapon = foot.Get_Class_Weapon_Data(0)->Weapon;
	auto clear = [&](Cell cell) {
		auto const & candidate = Map[cell];
		return !candidate.Flag.Composite && candidate.Is_Clear_To_Move(foot.TClass->Speed, false, false, zone, mzone);
	};
	auto reachable = [&](Cell from, Cell to) {
		int const limit = std::max(abs(from.X - to.X), abs(from.Y - to.Y)) + 8;
		return ws.Finder.Test_Cell_Walk(from, to, &foot, false, false, MZONE_NONE) <= limit;
	};
	for (int row = 0, range = approach.Range; double(range) > CELL_LEPTON / 1.25; ++row, range -= CELL_LEPTON) {
		auto const & ring = approach.Positions[row];
		for (int i = 0; i < MTApproachPrediction::Angles; ++i) {
			Cell cell = ring[i];
			if (i && cell == ring[i - 1]) continue;
			if (!Is_Search_Cell(cell) || Map[cell].IsUnderBridge) return nullptr;
			Coord position(cell);
			position.Z = Map.Get_Height_GL(position);
			if (!foot.In_Weapon_Range(position, &enemy, weapon) || !Map.In_Local_Radar(cell)) continue;
			if (!clear(cell)) {
				// The alternate probes accumulate each facing on the previous cell.
				int face = FACING_N;
				for (; face < FACING_COUNT; ++face) {
					cell = Adjacent_Cell(cell, static_cast<FacingType>(face));
					if (!Is_Search_Cell(cell) || Map[cell].IsUnderBridge) return nullptr;
					if (!Map[cell].Flag.Composite && foot.In_Weapon_Range(Coord(cell), &enemy, weapon) && clear(cell)) break;
				}
				if (face == FACING_COUNT) continue;
			}
			if (reachable(cell, target_cell) || reachable(source, cell)) return &Map[cell];
		}
	}
	return nullptr;
}

bool Prepare_Predicted_Destination(FootClass * foot, Cell & dest, CellClass const *& redirect)
{
	if (!foot->Is_In_Same_Zone(Coord(dest))) {
		return false;
	}

	if (!foot->TClass->IsTrain && TacticalMap != nullptr) {
		auto const & cell = Map[dest];
		if (MTRuntime::In_Parallel_Region() ? !Native_Serial_Occupiers(cell) : !Read_Safe_Occupiers(cell)) return false;
		MoveType const dest_move = foot->Can_Enter_Cell(&Map[dest]);
		int const dist = dest_move == MOVE_TEMP ? foot->Distance(Coord(dest)) : 0;
		bool const occupied = dest_move == MOVE_TEMP && dist > (foot->Team != nullptr ? foot->Team->Stray_Distance() : Rule->CloseEnoughDistance);
		if (occupied || (dest_move == MOVE_NO && Map[dest].Cell_Building() != nullptr)) {
			bool burrow;
			Cell const nearby = MTPathfinder::Nearby_Path_Destination(foot, dest, burrow);
			if (nearby != CELL_NONE && Is_Search_Cell(nearby) && nearby != dest
				&& (!occupied || ::Distance(Coord(dest), Coord(nearby)) < dist)) {
				dest = nearby;
				MissionType const mission = foot->Get_Mission();
				// Units compare NavCom to occupiers only when entering or being eaten.
				bool const unit = foot->RTTI == RTTI_UNIT && mission != MISSION_ENTER && mission != MISSION_EATEN;
				bool const cell_move = mission == MISSION_MOVE && foot->NavCom != nullptr && foot->NavCom->RTTI == RTTI_CELL;
				if (unit || cell_move) {
					redirect = &Map[nearby];
				}
			}
		}
	}
	return true;
}

bool Can_Keep_Hunt_NavCom(FootClass const * foot)
{
	if (!Is_Native<UnitClass>(*foot) || foot->MissionQueue == MISSION_HUNT
		|| foot->CurrentMission != MISSION_HUNT || foot->Mission_Timer_Value() != 0) {
		return false;
	}
	UnitClass const & unit = static_cast<UnitClass const &>(*foot);
	UnitTypeClass const * const type = unit.Class;
	if (type == nullptr || type->DeploysInto != nullptr || type->StupidHunt || type->DeployToFire
		|| foot->NavCom == nullptr || foot->TarCom == nullptr || foot->ShouldLoseTargetNow
		|| foot->LocomotorTarget == foot->TarCom || foot->Strength <= 0 || foot->In_Air()
		|| foot->Is_Draining() || foot->BunkerLinkedItem != nullptr || foot->InOpenToppedTransport
		|| (!type->CanApproachTarget && foot->House->Is_Human_Player())) {
		return false;
	}
	if (type->CanRecalcApproachTarget) {
		if (Rule == nullptr) return false;
		int const primary = foot->What_Weapon_Should_I_Use(foot->TarCom);
		int maxrange = foot->Weapon_Range(primary);
		if (maxrange >= 0x200) maxrange -= 0x80;
		if (foot->NavCom->Center_Coord().Distance_To(foot->TarCom->Center_Coord())
			> Rule->ApproachTargetResetMultiplier * maxrange) {
			return false;
		}
	}
	return true;
}

bool Will_Call_Find_Path(FootClass * foot, SpeculativePathEntry & out_entry)
{
	if (foot == nullptr || !foot->IsActive || foot->IsInLimbo || !foot->Is_Foot()) {
		return false;
	}
	if (foot->RTTI != RTTI_UNIT && foot->RTTI != RTTI_INFANTRY) {
		return false;
	}
	if (!Read_Safe_Locomotor(foot) || foot->TClass == nullptr || foot->House == nullptr || foot->SlaveOwner != nullptr) {
		return false;
	}
	if (foot->TClass->MZone < 0 || foot->TClass->MZone >= MZONE_COUNT) {
		return false;
	}
	if (foot->IsSinking || foot->IsUnderEMP() || foot->IsParalyzed() || foot->IsBeingWarpedOut() || foot->IsWarpingIn() || foot->CurrentTube >= 0) {
		return false;
	}
	if (foot->IsFalling || (foot->DirectRockerLinkedUnit != nullptr && !foot->TClass->Pushy)) return false;
	auto const table = Locomotor_Vtable(foot->Locomotion);
	bool const tracked = table == Builtin_Locomotor_Vtable<DriveLocomotionClass>()
		|| table == Builtin_Locomotor_Vtable<ShipLocomotionClass>();
	bool const walking = table == Builtin_Locomotor_Vtable<MechLocomotionClass>() || table == Builtin_Locomotor_Vtable<WalkLocomotionClass>();
	Coord const head_to(foot->Locomotion->Head_To_Coord());
	bool const advancing = head_to != COORD_NONE && head_to != foot->PositionCoord;
	AbstractClass * target = foot->TarCom;
	auto const * approach = !foot->NavCom ? MTCombat::Approach_For(*foot) : nullptr;
	if (approach) {
		if (advancing) return false;
		target = Validate_Hunt_Approach(*foot, *approach, target);
		if (!target) return false;
	} else if (foot->MissionQueue == MISSION_HUNT
		|| (foot->CurrentMission == MISSION_HUNT && foot->Mission_Timer_Value() == 0 && !Can_Keep_Hunt_NavCom(foot))) {
		return false;
	}
	if (tracked && !approach) {
		auto const * nav_foot = As_Foot(foot->NavCom);
		if (nav_foot && foot->Locomotion->Get_Track_Number() != -1 && !Read_Safe_Locomotor(nav_foot)) return false;
		if (!MT_Drive_Reaches_Start_Of_Move(foot)) return false;
	} else if (walking) {
		if (advancing || (table == Builtin_Locomotor_Vtable<MechLocomotionClass>() && foot->PrimaryFacing.Is_Rotating())) return false;
	} else if (table == Builtin_Locomotor_Vtable<HoverLocomotionClass>()) {
		if (advancing || !foot->Locomotion->Is_Moving() || foot->Path[0] != FACING_NONE) return false;
	}
	Coord dest_coord = COORD_NONE;
	if (!approach) {
		dest_coord = Coord(foot->Locomotion->Destination());
		if (dest_coord == COORD_NONE && foot->NavCom != nullptr && foot->NavCom->RTTI == RTTI_BUILDING) {
			dest_coord = foot->NavCom->Destination_Coord(foot);
		}
		if (dest_coord == COORD_NONE) return false;
	}

	Cell const foot_cell = foot->Get_Cell();
	Cell source = head_to != COORD_NONE ? head_to.As_Cell() : foot->Center_Coord().As_Cell();
	Cell dest = dest_coord.As_Cell();
	if ((!approach && (source == dest || !Is_Search_Cell(dest))) || !Is_Search_Cell(source) || !Is_Search_Cell(foot_cell)) {
		return false;
	}
	if (advancing && foot_cell != source) {
		return false;
	}
	CellClass const & here = Map[foot_cell];
	bool const sole_ground_occupant = here.OccupierPtr == foot && !foot->Next && !here.BridgeOccupierPtr
		&& !here.IsUnderBridge && !foot->IsOnBridge;
	if (!sole_ground_occupant && Cell_Contains_Mover(here, foot)) {
		return false;
	}

	out_entry.PathOffset = 0;
	out_entry.RedirectTarget = nullptr;
	AStarClass::ObstacleAvoidanceType avoidance = AStarClass::AVOIDANCE_NONE;
	Coord const origin_coord = head_to != COORD_NONE ? head_to : foot->Center_Coord();
	FacingType step = approach ? FACING_NONE : foot->Path[0];
	FacingType next_step = foot->Path[1];
	if (step != FACING_NONE && tracked && foot->NavCom != nullptr
		&& (foot->NavCom->RTTI == RTTI_UNIT || foot->NavCom->RTTI == RTTI_INFANTRY)) {
		int const cell_dist = ::Distance(origin_coord, dest_coord) / CELL_LEPTON_W;
		if (cell_dist <= 0) {
			step = FACING_NONE;
		} else if (cell_dist == 1) {
			next_step = FACING_NONE;
		}
	}

	// Assign_Destination clears the unit's path and delay before the drive locomotor runs.
	if (step == FACING_NONE) {
		if (!approach && foot->PathDelay != 0) {
			return false;
		}
	} else {
		if (step < FACING_FIRST || step >= FACING_COUNT || (advancing && foot->TClass->IsTrain)) {
			return false;
		}
		Cell const next = Adjacent_Cell(source, step);
		if (!Is_Search_Cell(next) || !Read_Safe_Occupiers(Map[next])) {
			return false;
		}
		MoveType move = foot->Can_Enter_Cell(&Map[next], step, foot->Get_Cell_Height(), nullptr, true);
		bool const destroyable = move == MOVE_DESTROYABLE || move == MOVE_FRIENDLY_DESTROYABLE;
		if ((foot->TClass->IsTrain && move < MOVE_NO)
			|| (destroyable && foot->TClass->IsCrusher && ((tracked && Map[next].Overlay == OVERLAY_SANDBAG_WALL)
				|| (table == Builtin_Locomotor_Vtable<MechLocomotionClass>() && Map[next].Overlay == OVERLAY_FIRST)))) {
			move = MOVE_OK;
		}
		switch (move) {
		case MOVE_OK:
			if (walking || foot->RTTI != RTTI_UNIT || next_step != FACING_NONE || ::Distance(origin_coord, dest_coord) <= 2 * CELL_LEPTON_W) {
				return false;
			}
			if (foot->TClass->IsTrain) {
				out_entry.PathOffset = 1;
				source = Follow_Path(source, 1, foot->Path);
				if (!Is_Search_Cell(source) || source == dest) {
					return false;
				}
			}
			break;
		case MOVE_MOVING_BLOCK: {
			if (foot->PathDelay != 0) {
				return false;
			}
			bool const was_around = !advancing && foot->IsToPathAroundBlockage;
			avoidance = (was_around ? foot->BlockagePathDelay == 0 : Rule->BlockagePathDelay == 0)
				? AStarClass::AVOIDANCE_HARD : AStarClass::AVOIDANCE_SOFT;
			break;
		}
		case MOVE_TEMP:
		case MOVE_NO:
		case MOVE_DESTROYABLE:
		case MOVE_FRIENDLY_DESTROYABLE:
			break;
		case MOVE_CLOAK:
			if (!walking && foot->PathDelay != 0) {
				return false;
			}
			break;
		default:
			return false;
		}
	}

	if ((foot->TClass->IsTrain && !Train_Start_Available(foot, source))
		|| (!approach && !Prepare_Predicted_Destination(foot, dest, out_entry.RedirectTarget))) return false;

	out_entry.Foot = foot;
	out_entry.House = foot->House;
	out_entry.SlaveOwner = foot->SlaveOwner;
	out_entry.RadioLink0 = foot->HasAnyLink() ? foot->GetNthLinkConst(0) : nullptr;
	out_entry.Source = source;
	out_entry.Dest = dest;
	out_entry.FootCell = foot_cell;
	out_entry.ParasiteVictimCell = Get_Parasite_Victim_Cell(foot);
	out_entry.PositionCoord = foot->PositionCoord;
	out_entry.HeadToCoord = head_to;
	out_entry.Approach = approach;
	out_entry.NavCom = foot->NavCom;
	out_entry.TarCom = target;
	out_entry.HuntTargetPosition = approach ? static_cast<UnitClass *>(target)->Position : COORD_NONE;
	if (approach) out_entry.HuntTargetID = target->ID;
	out_entry.ArchiveTarget = foot->ArchiveTarget;
	out_entry.Mission = foot->Get_Mission();
	out_entry.Cloak = static_cast<int>(foot->Cloak);
	out_entry.HouseAllies = Capture_Allies(foot->House);
	out_entry.ThreatAvoidance = foot->Threat_Avoidance_Value();
	out_entry.Facing = foot->PrimaryFacing.Current().As_Dir8();
	out_entry.IsOnBridge = foot->IsOnBridge;
	out_entry.IsInPlayfield = foot->IsInPlayfield;
	out_entry.IsTethered = foot->IsTethered;
	out_entry.IsIronCurtained = foot->IsIronCurtained();
	out_entry.Avoidance = avoidance;
	out_entry.Computed = false;
	out_entry.BudgetDeferred = false;
	out_entry.Consumed = false;
	out_entry.Found = false;
	return true;
}

bool Env_Token_Equals_Ignore_Case(std::string_view a, std::string_view b)
{
	if (a.size() != b.size()) return false;
	for (std::size_t i = 0; i < a.size(); ++i) {
		unsigned char ca = static_cast<unsigned char>(a[i]);
		unsigned char cb = static_cast<unsigned char>(b[i]);
		if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + ('a' - 'A'));
		if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + ('a' - 'A'));
		if (ca != cb) return false;
	}
	return true;
}

bool Parse_Env_Bool(char const * name, bool & out)
{
	char const * const raw = std::getenv(name);
	if (raw == nullptr || raw[0] == '\0') return false;
	std::string_view sv(raw);
	while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
	while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
	if (sv.empty()) return false;
	if (sv == "1" || Env_Token_Equals_Ignore_Case(sv, "true")
		|| Env_Token_Equals_Ignore_Case(sv, "yes") || Env_Token_Equals_Ignore_Case(sv, "on")) {
		out = true;
		return true;
	}
	if (sv == "0" || Env_Token_Equals_Ignore_Case(sv, "false")
		|| Env_Token_Equals_Ignore_Case(sv, "no") || Env_Token_Equals_Ignore_Case(sv, "off")) {
		out = false;
		return true;
	}
	return false;
}

bool Parse_Env_Int(char const * name, int & out)
{
	char const * raw = std::getenv(name);
	if (raw == nullptr || raw[0] == '\0') return false;
	while (*raw != '\0' && std::isspace(static_cast<unsigned char>(*raw))) {
		++raw;
	}
	if (*raw == '\0') return false;
	char * end = nullptr;
	long const val = std::strtol(raw, &end, 10);
	if (end == raw) return false;
	while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end))) {
		++end;
	}
	if (*end != '\0') return false;
	out = static_cast<int>(val);
	return true;
}

int Clamp_Smooth_Path_Quota(int quota)
{
	return quota == 0 ? 0 : std::clamp(quota, 16, 4096);
}

int Clamp_Smooth_Jam_Max_Nodes(int max_nodes)
{
	return std::clamp(max_nodes, 256, 65536);
}

SmoothConfigSnapshot Load_Effective_Smooth_Config(MTPathfinderState & st)
{
	std::uint64_t packed = st.SmoothConfigPacked.load(std::memory_order_acquire);
	SmoothConfigSnapshot cfg = SmoothConfigSnapshot::Unpack(packed);
	if (!cfg.Configured) {
		bool env_smooth = false;
		bool env_strict = false;
		bool const has_smooth = Parse_Env_Bool("RA2_SMOOTH_SCALE", env_smooth);
		bool const has_strict = Parse_Env_Bool("RA2_STRICT_RETAIL", env_strict);
		if (has_smooth || has_strict) {
			SmoothConfigSnapshot boot{};
			boot.Configured = true;
			boot.Enabled = has_smooth ? env_smooth : false;
			Parse_Env_Int("RA2_SMOOTH_PATH_QUOTA", boot.Quota);
			Parse_Env_Int("RA2_SMOOTH_JAM_MAX_NODES", boot.JamMaxNodes);
			Parse_Env_Bool("RA2_SMOOTH_FLOW_FIELD", boot.FlowField);
			Parse_Env_Bool("RA2_ALLOW_MP_SMOOTH_SCALE", boot.AllowMP);
			boot.Quota = Clamp_Smooth_Path_Quota(boot.Quota);
			boot.JamMaxNodes = Clamp_Smooth_Jam_Max_Nodes(boot.JamMaxNodes);
			if (has_strict && env_strict) {
				boot.Enabled = false;
			}
			if (st.SmoothConfigPacked.compare_exchange_strong(packed, boot.Pack(), std::memory_order_acq_rel)) {
				cfg = boot;
			} else {
				cfg = SmoothConfigSnapshot::Unpack(packed);
			}
		}
	}
	if (cfg.Enabled) {
		bool strict_retail = false;
		if (Parse_Env_Bool("RA2_STRICT_RETAIL", strict_retail) && strict_retail) {
			cfg.Enabled = false;
		}
	}
	return cfg;
}

template<typename Mutator>
void Update_Smooth_Config(MTPathfinderState & st, Mutator && mutate)
{
	std::uint64_t expected = st.SmoothConfigPacked.load(std::memory_order_acquire);
	for (;;) {
		SmoothConfigSnapshot next = SmoothConfigSnapshot::Unpack(expected);
		mutate(next);
		if (st.SmoothConfigPacked.compare_exchange_weak(expected, next.Pack(), std::memory_order_acq_rel)) {
			break;
		}
	}
}

bool Is_Smooth_Queue_Supported_Mover(FootClass const * foot)
{
	if (foot == nullptr || (!Is_Native<UnitClass>(*foot) && !Is_Native<InfantryClass>(*foot))) {
		return false;
	}
	if (!foot->IsActive || foot->IsInLimbo) {
		return false;
	}
	if (foot->TClass == nullptr || foot->House == nullptr || foot->SlaveOwner != nullptr) {
		return false;
	}
	if (!Builtin_Non_Tunnel_Locomotor(Locomotor_Vtable(foot->Locomotion))) {
		return false;
	}
	if (foot->TClass->MZone < 0 || foot->TClass->MZone >= MZONE_COUNT) {
		return false;
	}
	if (foot->IsSinking || foot->IsFalling || foot->CurrentTube >= 0) {
		return false;
	}
	return true;
}

bool Smooth_Tracked_Reaches_Start_Of_Move(FootClass * foot)
{
	ILocomotion * const loco = foot->Locomotion;
	Coord const destination(loco->Destination());
	if (destination == COORD_NONE || (foot->SpawnManager && foot->SpawnManager->CountLaunchingSpawns() != 0)) {
		return false;
	}
	if (foot->NavCom != nullptr && !Is_Strict_Native_Target(foot->NavCom)) {
		return false;
	}
	int const track = loco->Get_Track_Number();
	if (track != -1) {
		FacingType const trk_step = foot->Path[0];
		if (trk_step >= FACING_FIRST && trk_step < FACING_COUNT) {
			Cell const trk_next = Adjacent_Cell(Coord(loco->Head_To_Coord()).As_Cell(), trk_step);
			if (!Is_Search_Cell(trk_next) || !Native_Serial_Occupiers(Map[trk_next])) {
				return false;
			}
		}
		return MT_Drive_Reaches_Start_Of_Move(foot);
	}
	Coord const origin = foot->PositionCoord;
	if (foot->PrimaryFacing.Is_Rotating() || foot->Get_Mission() == MISSION_UNLOAD
		|| (foot->NavCom && Is_Native<CellClass>(*foot->NavCom) && foot->PositionCell == static_cast<CellClass *>(foot->NavCom)->CellID)
		|| (foot->Get_Mission() == MISSION_GUARD && origin == destination)) {
		return false;
	}
	FacingType const step = foot->Path[0];
	if (step == FACING_NONE) return foot->PathDelay == 0;
	return step >= FACING_FIRST && step < FACING_COUNT && foot->Is_Ready_To_Move()
		&& !(DirType(DIR_MIN) < (foot->PrimaryFacing.Current() - DirType(step)));
}

UnitClass * Validate_Smooth_Hunt_Approach(FootClass & foot, int & out_weapon_range)
{
	out_weapon_range = 0;
	if (!Is_Native<UnitClass>(foot) || foot.CurrentMission != MISSION_HUNT || foot.MissionQueue != MISSION_NONE
		|| foot.Mission_Timer_Value() != 0 || foot.Strength <= 0 || !MTCombat::Has_Drive_Locomotor(foot.Locomotion)
		|| foot.Locomotion->Get_Track_Number() != -1 || foot.PrimaryFacing.Is_Rotating() || foot.IsOnBridge
		|| foot.unknown_bool_6AC || foot.IsAttackedByLocomotor || foot.LocomotorTarget || foot.BunkerLinkedItem
		|| foot.InOpenToppedTransport || foot.SpawnManager || foot.ParasiteImUsing || foot.Is_Draining() || foot.RouteQueue.Count()) {
		return nullptr;
	}
	auto const & unit = static_cast<UnitClass const &>(foot);
	auto const * const type = unit.Class;
	if (type == nullptr || type->StupidHunt || type->DeploysInto || type->CloseRange || type->DeployToFire
		|| type->BalloonHover || type->OpenTopped || type->OmniCrusher || type->IsTrain || type->IsSubterranean
		|| type->Speed == SPEED_WINGED || unit.Deployed || unit.Deploying || unit.Undeploying
		|| type->Weapons[1].Weapon || type->EliteWeapons[1].Weapon
		|| (!type->CanApproachTarget && foot.House->Is_Human_Player())) {
		return nullptr;
	}
	AbstractClass * const target = foot.TarCom;
	if (target == nullptr || !Is_Native<UnitClass>(*target)) {
		return nullptr;
	}
	auto & enemy = *static_cast<UnitClass *>(target);
	if (!enemy.IsActive || enemy.IsInLimbo || enemy.IsOnBridge || !enemy.TClass || !enemy.House || !Read_Safe_Locomotor(&enemy)) {
		return nullptr;
	}
	auto const * const data = foot.Get_Class_Weapon_Data(0);
	if (!data || !data->Weapon || !data->Weapon->Bullet || !data->Weapon->WarheadPtr) {
		return nullptr;
	}
	if (foot.House->Is_Ally(&enemy)
		|| ((type->IsCrusher || foot.Has_Ability(ABILITY_CRUSHER))
			&& !foot.House->Is_Human_Player() && foot.Distance(&enemy) < Rule->CrushDistance)) {
		return nullptr;
	}
	Cell const source = foot.Destination_Coord().As_Cell();
	Cell const target_cell = enemy.Center_Coord().As_Cell();
	if (!Is_Search_Cell(source) || !Is_Search_Cell(target_cell) || Map[source].IsUnderBridge || Map[target_cell].IsUnderBridge) {
		return nullptr;
	}
	out_weapon_range = data->Weapon->Range;
	return &enemy;
}

CellClass * Smooth_Hunt_Approach_Cell(SmoothPathEntry const & entry, WorkerAStarWorkspace & ws)
{
	auto & foot = *entry.Foot;
	auto & enemy = *entry.HuntTarget;
	if (foot.In_Range(&enemy, 0)) return nullptr;
	MTApproachPrediction approach{};
	MTCombat::Predict_Approach(approach, entry.HuntOrigin, entry.HuntTargetCenter, entry.HuntWeaponRange);
	if (approach.Range <= 0) return nullptr;

	Cell const target_cell = Coord(approach.TargetX, approach.TargetY).As_Cell();
	Cell const source = entry.Source;
	MZoneType const mzone = foot.TClass->MZone;
	if (!Map.CellZones || !Map.CellSubzones || Map.CellZoneCount <= 0 || !Map.Zones[mzone]) return nullptr;
	int const zone = Map.Get_Cell_Zone(&source, mzone, false);
	WeaponTypeClass * const weapon = foot.Get_Class_Weapon_Data(0)->Weapon;
	auto clear = [&](Cell cell) {
		auto const & candidate = Map[cell];
		return !candidate.Flag.Composite && candidate.Is_Clear_To_Move(foot.TClass->Speed, false, false, zone, mzone);
	};
	auto reachable = [&](Cell from, Cell to) {
		int const limit = std::max(abs(from.X - to.X), abs(from.Y - to.Y)) + 8;
		return ws.Finder.Test_Cell_Walk(from, to, &foot, false, false, MZONE_NONE) <= limit;
	};
	for (int row = 0, range = approach.Range; double(range) > CELL_LEPTON / 1.25 && row < MTApproachPrediction::Rings; ++row, range -= CELL_LEPTON) {
		auto const & ring = approach.Positions[row];
		for (int i = 0; i < MTApproachPrediction::Angles; ++i) {
			Cell cell = ring[i];
			if (i && cell == ring[i - 1]) continue;
			if (!Is_Search_Cell(cell) || Map[cell].IsUnderBridge) return nullptr;
			Coord position(cell);
			position.Z = Map.Get_Height_GL(position);
			if (!foot.In_Weapon_Range(position, &enemy, weapon) || !Map.In_Local_Radar(cell)) continue;
			if (!clear(cell)) {
				int face = FACING_N;
				for (; face < FACING_COUNT; ++face) {
					cell = Adjacent_Cell(cell, static_cast<FacingType>(face));
					if (!Is_Search_Cell(cell) || Map[cell].IsUnderBridge) return nullptr;
					if (!Map[cell].Flag.Composite && foot.In_Weapon_Range(Coord(cell), &enemy, weapon) && clear(cell)) break;
				}
				if (face == FACING_COUNT) continue;
			}
			if (reachable(cell, target_cell) || reachable(source, cell)) return &Map[cell];
		}
	}
	return nullptr;
}

bool Will_Call_Find_Path_Smooth(FootClass * foot, int logic_index, SmoothScanCandidate & out_entry)
{
	if (!Is_Smooth_Queue_Supported_Mover(foot)) {
		return false;
	}
	if (foot->IsUnderEMP() || foot->IsParalyzed() || foot->IsBeingWarpedOut() || foot->IsWarpingIn()) {
		return false;
	}
	if (foot->DirectRockerLinkedUnit != nullptr && !foot->TClass->Pushy) {
		return false;
	}

	auto const * const table = Locomotor_Vtable(foot->Locomotion);
	bool const tracked = table == Builtin_Locomotor_Vtable<DriveLocomotionClass>()
		|| table == Builtin_Locomotor_Vtable<ShipLocomotionClass>();
	bool const walking = table == Builtin_Locomotor_Vtable<MechLocomotionClass>()
		|| table == Builtin_Locomotor_Vtable<WalkLocomotionClass>();
	bool const hover = table == Builtin_Locomotor_Vtable<HoverLocomotionClass>();

	Coord const head_to(foot->Locomotion->Head_To_Coord());
	bool const advancing = head_to != COORD_NONE && head_to != foot->PositionCoord;

	int hunt_weapon_range = 0;
	UnitClass * hunt_target = nullptr;
	if (foot->NavCom == nullptr && !advancing && foot->PathDelay == 0) {
		hunt_target = Validate_Smooth_Hunt_Approach(*foot, hunt_weapon_range);
	}

	if (tracked && hunt_target == nullptr) {
		auto const * const nav_foot = Native_Foot_Cast(foot->NavCom);
		if (nav_foot && foot->Locomotion->Get_Track_Number() != -1 && !Read_Safe_Locomotor(nav_foot)) {
			return false;
		}
		if (!Smooth_Tracked_Reaches_Start_Of_Move(foot)) {
			return false;
		}
	} else if (walking) {
		if (advancing || (table == Builtin_Locomotor_Vtable<MechLocomotionClass>() && foot->PrimaryFacing.Is_Rotating())) {
			return false;
		}
	} else if (hover) {
		if (advancing || !foot->Locomotion->Is_Moving()) {
			return false;
		}
	}

	Coord dest_coord = COORD_NONE;
	if (hunt_target == nullptr) {
		dest_coord = Coord(foot->Locomotion->Destination());
		if (dest_coord == COORD_NONE && foot->NavCom != nullptr && Is_Native<BuildingClass>(*foot->NavCom)) {
			dest_coord = foot->NavCom->Destination_Coord(foot);
		}
		if (dest_coord == COORD_NONE) {
			return false;
		}
	}

	Cell const foot_cell = foot->Get_Cell();
	Cell source = head_to != COORD_NONE ? head_to.As_Cell() : foot->Center_Coord().As_Cell();
	Cell raw_dest = dest_coord.As_Cell();
	if (!Is_Search_Cell(source) || !Is_Search_Cell(foot_cell)) {
		return false;
	}
	if (hunt_target == nullptr) {
		if (!Is_Search_Cell(raw_dest)) {
			return false;
		}
		bool const same_layer = (foot->IsOnBridge != 0) == (Map[raw_dest].IsUnderBridge != 0);
		if (source == raw_dest && same_layer) {
			return false;
		}
	}
	if (advancing && foot_cell != source) {
		return false;
	}

	int path_offset = 0;
	bool is_jam_repath = false;
	bool force_serial = !Native_Serial_Occupiers(Map[source]);
	bool deferred_step_probe = false;
	AStarClass::ObstacleAvoidanceType avoidance = AStarClass::AVOIDANCE_NONE;
	Coord const origin_coord = head_to != COORD_NONE ? head_to : foot->Center_Coord();
	FacingType step = hunt_target != nullptr ? FACING_NONE : foot->Path[0];
	FacingType next_step = foot->Path[1];

	if (step != FACING_NONE && (tracked || hover) && foot->NavCom != nullptr
		&& (Is_Native<UnitClass>(*foot->NavCom) || Is_Native<InfantryClass>(*foot->NavCom))) {
		int const cell_dist = ::Distance(origin_coord, dest_coord) / CELL_LEPTON_W;
		if (cell_dist <= 0) {
			step = FACING_NONE;
		} else if (tracked && cell_dist == 1) {
			next_step = FACING_NONE;
		}
	}

	if (step == FACING_NONE) {
		if (hunt_target == nullptr && foot->PathDelay != 0) {
			return false;
		}
	} else {
		if (step < FACING_FIRST || step >= FACING_COUNT || (advancing && foot->TClass->IsTrain)) {
			return false;
		}
		Cell const next = Adjacent_Cell(source, step);
		if (!Is_Search_Cell(next)) {
			return false;
		}
		// Defer non-native next-cell probes until after quota selection so unadmitted entries never run external callbacks.
		if (!Native_Serial_Occupiers(Map[next])) {
			force_serial = true;
			deferred_step_probe = true;
		} else {
			MoveType move = foot->Can_Enter_Cell(&Map[next], step, foot->Get_Cell_Height(), nullptr, !hover);
			bool const destroyable = move == MOVE_DESTROYABLE || move == MOVE_FRIENDLY_DESTROYABLE;
			if ((foot->TClass->IsTrain && move < MOVE_NO)
				|| (destroyable && foot->TClass->IsCrusher && ((tracked && Map[next].Overlay == OVERLAY_SANDBAG_WALL)
					|| (table == Builtin_Locomotor_Vtable<MechLocomotionClass>() && Map[next].Overlay == OVERLAY_FIRST)))) {
				move = MOVE_OK;
			}
			switch (move) {
			case MOVE_OK:
				if (!tracked || foot->RTTI != RTTI_UNIT || next_step != FACING_NONE
					|| ::Distance(origin_coord, dest_coord) <= 2 * CELL_LEPTON_W) {
					return false;
				}
				if (foot->TClass->IsTrain) {
					path_offset = 1;
					source = Follow_Path(source, 1, foot->Path);
					if (!Is_Search_Cell(source) || source == raw_dest) {
						return false;
					}
				}
				break;
			case MOVE_MOVING_BLOCK: {
				if (foot->PathDelay != 0) {
					return false;
				}
				bool const was_around = !advancing && foot->IsToPathAroundBlockage;
				avoidance = (was_around ? foot->BlockagePathDelay == 0 : Rule->BlockagePathDelay == 0)
					? AStarClass::AVOIDANCE_HARD : AStarClass::AVOIDANCE_SOFT;
				is_jam_repath = true;
				break;
			}
			case MOVE_TEMP:
			case MOVE_NO:
			case MOVE_DESTROYABLE:
			case MOVE_FRIENDLY_DESTROYABLE:
				is_jam_repath = true;
				break;
			case MOVE_CLOAK:
				if (!walking && !hover && foot->PathDelay != 0) {
					return false;
				}
				is_jam_repath = true;
				break;
			default:
				return false;
			}
		}
	}

	if (foot->TClass->IsTrain && !Train_Start_Available(foot, source)) {
		return false;
	}
	if (hunt_target == nullptr && !foot->Is_In_Same_Zone(Coord(raw_dest))) {
		return false;
	}

	out_entry = SmoothScanCandidate{};
	out_entry.Foot = foot;
	out_entry.FootID = foot->ID;
	out_entry.HouseID = std::max(0, static_cast<int>(foot->House->HeapID));
	out_entry.LogicIndex = logic_index;
	out_entry.Source = source;
	out_entry.RawDest = raw_dest;
	out_entry.Dest = raw_dest;
	out_entry.PathOffset = path_offset;
	out_entry.Avoidance = avoidance;
	out_entry.StepProbeStep = step;
	out_entry.StepProbeNextStep = next_step;
	out_entry.StepProbeOrigin = origin_coord;
	out_entry.StepProbeDest = dest_coord;
	out_entry.StepProbeAdvancing = advancing;
	out_entry.DeferredStepProbe = deferred_step_probe;
	out_entry.IsJamRepath = is_jam_repath;
	out_entry.ForceSerialSearch = force_serial;
	out_entry.IsNewNavCom = foot->IsNewNavCom != 0;
	out_entry.HasHuntApproach = hunt_target != nullptr;
	out_entry.OrderSnap = Capture_Smooth_Mover_Orders(foot, hunt_target);
	if (hunt_target != nullptr) {
		out_entry.HuntTarget = hunt_target;
		out_entry.HuntOrigin = foot->Center_Coord();
		out_entry.HuntTargetCenter = hunt_target->Center_Coord();
		out_entry.HuntWeaponRange = hunt_weapon_range;
	}
	return true;
}

std::size_t Smooth_Lookup_Hash(FootClass const * foot, int foot_id, std::size_t mask)
{
	std::uintptr_t const addr = reinterpret_cast<std::uintptr_t>(foot);
	std::uint64_t h = (static_cast<std::uint64_t>(addr >> 4) * UINT64_C(0x9E3779B97F4A7C15))
		^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(foot_id)) * UINT64_C(0xBF58476D1CE4E5B9));
	h ^= (h >> 30);
	return static_cast<std::size_t>(h) & mask;
}

void Rebuild_Smooth_Lookup(MTPathfinderState & st)
{
	std::size_t needed = 1024;
	std::size_t const target = st.SmoothBatch.size() * 4;
	while (needed < target) needed <<= 1;

	if (st.SmoothLookup.size() < needed) {
		st.SmoothLookup.assign(needed, SmoothLookupSlot{});
		st.SmoothLookupGen = 1;
	} else if (++st.SmoothLookupGen == 0) {
		for (auto & s : st.SmoothLookup) s.Stamp = 0;
		st.SmoothLookupGen = 1;
	}

	std::size_t const mask = st.SmoothLookup.size() - 1;
	std::uint32_t const gen = st.SmoothLookupGen;
	for (int i = 0; i < static_cast<int>(st.SmoothBatch.size()); ++i) {
		SmoothPathEntry const & e = st.SmoothBatch[static_cast<std::size_t>(i)];
		if (e.Foot == nullptr) continue;
		std::size_t slot = Smooth_Lookup_Hash(e.Foot, e.FootID, mask);
		while (st.SmoothLookup[slot].Stamp == gen) {
			slot = (slot + 1) & mask;
		}
		st.SmoothLookup[slot] = {gen, i, e.Foot, e.FootID};
	}
}

SmoothPathEntry * Find_Smooth_Entry(MTPathfinderState & st, FootClass const * foot, int foot_id)
{
	if (st.SmoothBatch.empty() || st.SmoothLookup.empty() || foot == nullptr) {
		return nullptr;
	}
	std::size_t const mask = st.SmoothLookup.size() - 1;
	std::uint32_t const gen = st.SmoothLookupGen;
	std::size_t slot = Smooth_Lookup_Hash(foot, foot_id, mask);
	for (;;) {
		SmoothLookupSlot const & s = st.SmoothLookup[slot];
		if (s.Stamp != gen) {
			return nullptr;
		}
		if (s.Foot == foot && s.FootID == foot_id) {
			return &st.SmoothBatch[static_cast<std::size_t>(s.BatchIndex)];
		}
		slot = (slot + 1) & mask;
	}
}

void Init_Key_Lookup(std::vector<SmoothLookupSlot> & table, std::uint32_t & gen, std::size_t max_expected_keys)
{
	std::size_t needed = 1024;
	std::size_t const target = max_expected_keys * 4;
	while (needed < target) needed <<= 1;

	if (table.size() < needed) {
		table.assign(needed, SmoothLookupSlot{});
		gen = 1;
	} else if (++gen == 0) {
		for (auto & s : table) s.Stamp = 0;
		gen = 1;
	}
}

void Insert_Key_Lookup(std::vector<SmoothLookupSlot> & table, std::uint32_t gen,
	FootClass const * foot, int foot_id, int index)
{
	std::size_t const mask = table.size() - 1;
	std::size_t slot = Smooth_Lookup_Hash(foot, foot_id, mask);
	while (table[slot].Stamp == gen) {
		if (table[slot].Foot == foot && table[slot].FootID == foot_id) {
			return;
		}
		slot = (slot + 1) & mask;
	}
	table[slot] = {gen, index, foot, foot_id};
}

bool Is_Smooth_Candidate(MTPathfinderState const & st, FootClass const * foot, int foot_id)
{
	if (foot == nullptr || st.CandidateKeys.empty() || st.CandidateLookup.empty()) {
		return false;
	}
	std::size_t const mask = st.CandidateLookup.size() - 1;
	std::size_t slot = Smooth_Lookup_Hash(foot, foot_id, mask);
	for (;;) {
		SmoothLookupSlot const & s = st.CandidateLookup[slot];
		if (s.Stamp != st.CandidateLookupGen) return false;
		if (s.Foot == foot && s.FootID == foot_id) return true;
		slot = (slot + 1) & mask;
	}
}

std::pair<std::uintptr_t, int> Foot_Memo_Key(FootClass const * foot)
{
	return {reinterpret_cast<std::uintptr_t>(foot), foot->ID};
}

void Prune_Foot_Memo(MTPathfinderState & st)
{
	for (auto it = st.FootMemo.begin(); it != st.FootMemo.end();) {
		int const last = std::max(it->second.NegativeFrame, it->second.MismatchFrame);
		if (last < 0 || Frame < last || Frame - last > SMOOTH_MEMO_MAX_AGE) {
			it = st.FootMemo.erase(it);
		} else {
			++it;
		}
	}
}

// Returns true once a frame-start prediction has diverged from the live request on consecutive ticks.
bool Note_Smooth_Mismatch(MTPathfinderState & st, FootClass const * foot)
{
	SmoothFootMemo & memo = st.FootMemo[Foot_Memo_Key(foot)];
	if (memo.MismatchFrame != Frame) {
		bool const recent = memo.MismatchFrame >= 0 && Frame - memo.MismatchFrame <= 2;
		memo.MismatchStreak = recent ? memo.MismatchStreak + 1 : 1;
		memo.MismatchFrame = Frame;
	}
	if (memo.MismatchStreak >= SMOOTH_MISMATCH_BYPASS_STREAK) {
		memo.MismatchStreak = 0;
		return true;
	}
	return false;
}

void Clear_Smooth_Mismatch(MTPathfinderState & st, FootClass const * foot)
{
	auto const it = st.FootMemo.find(Foot_Memo_Key(foot));
	if (it != st.FootMemo.end()) {
		it->second.MismatchStreak = 0;
		it->second.MismatchFrame = -1;
	}
}

void Refresh_Smooth_Mismatch_On_Quota_Defer(MTPathfinderState & st, FootClass const * foot)
{
	auto const it = st.FootMemo.find(Foot_Memo_Key(foot));
	if (it != st.FootMemo.end() && it->second.MismatchStreak > 0
		&& it->second.MismatchFrame >= 0 && Frame - it->second.MismatchFrame <= 2) {
		it->second.MismatchFrame = Frame;
	}
}

bool Collect_Live_Occupiers_For_Smooth(
	MTPathDependencies const & inputs,
	FootClass const * ignore_foot,
	std::vector<ObjectClass const *> & live_objects)
{
	live_objects.clear();
	live_objects.reserve(inputs.Objects.size());
	std::size_t cursor = 0;
	for (auto const & dep : inputs.Cells) {
		auto const * cell = Map.Array[dep.CellIndex];
		if (cell == nullptr) return false;
		for (int layer = 0; layer < 2; ++layer) {
			auto live = cell->Cell_Occupier(layer != 0);
			if (layer == 0 && live != nullptr && live == ignore_foot
				&& ignore_foot != nullptr && cell->CellID == ignore_foot->Get_Cell()) {
				live = live->Next;
			}
			while (cursor < dep.OccupierEnd[layer]) {
				std::size_t const index = inputs.OccupierIndices[cursor++];
				auto const & expected = inputs.Objects[index];
				if (live == nullptr || reinterpret_cast<std::uintptr_t>(live) != expected.Address || live->ID != expected.ID) {
					return false;
				}
				if (index > live_objects.size()) return false;
				if (index == live_objects.size()) live_objects.push_back(live);
				live = live->Next;
			}
			if (live != nullptr) return false;
		}
	}
	return live_objects.size() == inputs.Objects.size();
}

bool Matches_Smooth_Mover_Orders(SmoothPathEntry const & entry, FootClass const * foot, bool allow_step_facing = false)
{
	SmoothMoverOrderSnapshot const & snap = entry.OrderSnap;
	Coord const live_head_to = foot->Locomotion != nullptr ? Coord(foot->Locomotion->Head_To_Coord()) : COORD_NONE;
	TechnoClass const * const live_link0 = foot->HasAnyLink() ? foot->GetNthLinkConst(0) : nullptr;
	bool const completed_step = snap.PositionCoord != snap.HeadToCoord && snap.HeadToCoord != COORD_NONE
		&& foot->PositionCoord == snap.HeadToCoord && (live_head_to == foot->PositionCoord || live_head_to == COORD_NONE)
		&& (entry.Avoidance == AStarClass::AVOIDANCE_NONE || snap.FootCell == entry.Source)
		&& !foot->TClass->IsTrain;
	bool const nav_matches = snap.NavCom == foot->NavCom
		|| (entry.RedirectTarget != nullptr && foot->NavCom == entry.RedirectTarget)
		|| (entry.HasHuntApproach && snap.NavCom == nullptr && Is_Search_Cell(entry.RawDest) && foot->NavCom == &Map[entry.RawDest]);
	bool const facing_ok = (snap.Facing == foot->PrimaryFacing.Current().As_Dir8())
		|| (allow_step_facing && completed_step);
	if (!nav_matches
		|| !facing_ok
		|| snap.House != foot->House
		|| !(snap.Mover == Capture_Mover(foot))
		|| snap.SlaveOwner != foot->SlaveOwner
		|| snap.RadioLink0 != live_link0
		|| snap.FootCell != foot->Get_Cell()
		|| snap.ParasiteVictimCell != Get_Parasite_Victim_Cell(foot)
		|| (!completed_step && (snap.PositionCoord != foot->PositionCoord || snap.HeadToCoord != live_head_to))
		|| snap.TarCom != foot->TarCom
		|| (entry.HasHuntApproach && (!foot->TarCom || !Is_Native<UnitClass>(*foot->TarCom)
			|| foot->TarCom->ID != snap.HuntTargetID || static_cast<UnitClass const *>(foot->TarCom)->Position != snap.HuntTargetPosition))
		|| snap.ArchiveTarget != foot->ArchiveTarget
		|| snap.Mission != foot->Get_Mission()
		|| snap.Cloak != static_cast<int>(foot->Cloak)
		|| !(snap.HouseAllies == Capture_Allies(foot->House))
		|| snap.ThreatAvoidance != foot->Threat_Avoidance_Value()
		|| snap.IsOnBridge != (foot->IsOnBridge != 0)
		|| snap.IsInPlayfield != (foot->IsInPlayfield != 0)
		|| snap.IsTethered != (foot->IsTethered != 0)
		|| snap.IsIronCurtained != foot->IsIronCurtained()) {
		return false;
	}
	return true;
}

bool Is_Valid_Smooth_Redirect_Cell(FootClass * foot, Cell const & orig_dest, Cell const & redir_cell)
{
	static const MZoneType simple_zone[MZONE_COUNT] = {
		MZONE_NORMAL, MZONE_NORMAL, MZONE_NORMAL,
		MZONE_AMPHIBIOUS, MZONE_AMPHIBIOUS, MZONE_AMPHIBIOUS,
		MZONE_SUBTERANNEAN, MZONE_INFANTRY, MZONE_INFANTRY, MZONE_FLYER,
		MZONE_WATER, MZONE_WATER_BEACH
	};
	if (foot == nullptr || !Is_Search_Cell(orig_dest) || !Is_Search_Cell(redir_cell) || redir_cell == orig_dest) {
		return false;
	}
	TechnoTypeClass const * const type = foot->Techno_Type_Class();
	if (type == nullptr || type->MZone < MZONE_FIRST || type->MZone >= MZONE_COUNT) {
		return false;
	}
	Cell const from = foot->Get_Cell();
	if (!Is_Search_Cell(from)) {
		return false;
	}
	CellClass const & orig_c = Map[orig_dest];
	CellClass const & redir_c = Map[redir_cell];
	if (!Map.In_Local_Radar(&redir_c, true)) {
		return false;
	}
	MZoneType const zone = simple_zone[type->MZone];
	bool const checkbridge = foot->IsOnBridge != 0;
	int zone_id = Map.Get_Cell_Zone(&from, zone, checkbridge);
	if (zone_id == 0xffff) {
		zone_id = -1;
	}
	if (!redir_c.Is_Clear_To_Move(type->Speed, false, false, zone_id, zone, -1, checkbridge)) {
		return false;
	}
	int const orig_height = orig_c.Height + ((checkbridge && orig_c.IsUnderBridge) ? BRIDGE_CELL_HEIGHT : 0);
	if (std::abs(orig_height - BRIDGE_CELL_HEIGHT * (redir_c.IsUnderBridge ? 1 : 0) - redir_c.Height) >= 2) {
		return false;
	}
	bool const burrow = type->IsSubterranean && orig_c.Can_Burrow_Here();
	if (burrow && !redir_c.Can_Burrow_Here()) {
		return false;
	}
	int const target_height = redir_c.IsUnderBridge ? (redir_c.Height + BRIDGE_CELL_HEIGHT) : -1;
	return foot->Can_Enter_Cell(&redir_c, FACING_NONE, target_height) == MOVE_OK;
}

bool Validate_Smooth_Cached_Redirect(SmoothPathEntry const & entry, FootClass * foot, Cell const & cell)
{
	if (!Matches_Smooth_Mover_Orders(entry, foot, true)) {
		return false;
	}
	if (foot->TClass->IsTrain || !Is_Search_Cell(cell) || !Is_Search_Cell(entry.Dest)) {
		return false;
	}
	MoveType const live_move = foot->Can_Enter_Cell(&Map[cell]);
	int const dist = foot->Distance(Coord(cell));
	int const checkdist = foot->Team != nullptr ? foot->Team->Stray_Distance() : Rule->CloseEnoughDistance;
	bool const occupied = live_move == MOVE_TEMP && dist > checkdist;
	if (!occupied && !(live_move == MOVE_NO && Map[cell].Cell_Building() != nullptr)) {
		return false;
	}
	if (occupied && ::Distance(Coord(cell), Coord(entry.Dest)) >= dist) {
		return false;
	}
	return Is_Valid_Smooth_Redirect_Cell(foot, cell, entry.Dest);
}

bool Validate_Smooth_Negative_Deps(MTPathfinderState & st, SmoothPathEntry const & entry, FootClass * foot)
{
	if (!entry.HasNegativeDeps || entry.NegativeGraphVersions != st.GraphVersions) {
		return false;
	}
	PredictionScope validation;
	try {
		if (!Matches_Smooth_Mover_Orders(entry, foot)
			|| !(Capture_Zone_Endpoints(foot, entry.Source, entry.Dest) == entry.NegativeZoneEndpoints)) {
			return false;
		}
		if (entry.Avoidance != AStarClass::AVOIDANCE_NONE || !entry.NegativeCollisionPaths.empty()) {
			Capture_Collision_Paths(foot, entry.Avoidance, st.LiveCollisionPaths);
			if (!(st.LiveCollisionPaths == entry.NegativeCollisionPaths)) {
				return false;
			}
		}
		MTPathDependencies const & deps = entry.NegativeDeps;
		for (MTZoneDependency const & dep : deps.Zones) {
			if (dep.Index < 0 || dep.Index >= Map.CellZoneCount || Map.CellZones[dep.Index].ZoneID != dep.Zone
				|| std::memcmp(Map.CellSubzones[dep.Index].SubzoneID, dep.Subzones, sizeof(dep.Subzones)) != 0) {
				return false;
			}
		}
		for (MTThreatDependency const & dep : deps.Threats) {
			if (foot->House->Regions[dep.Region].Threat_Value() != dep.Value) {
				return false;
			}
		}
		for (int missing : deps.MissingCells) {
			if (missing < 0 || missing >= Map.Array.Length() || Map.Array[missing] != nullptr) {
				return false;
			}
		}
		for (MTPrunedCellDependency const & dep : deps.PrunedCells) {
			CellClass const * const cell = Map.Array[dep.CellIndex];
			if (cell == nullptr || cell->Height != dep.Height
				|| static_cast<unsigned char>((cell->IsUnderBridge ? 1u : 0u) | ((cell->AdjacentObjectCount != 0) ? 2u : 0u)) != dep.Flags) {
				return false;
			}
		}
		if (!Collect_Live_Occupiers_For_Smooth(deps, foot, st.LiveOccupiers)) {
			return false;
		}
		for (auto const & dep : deps.Cells) {
			if (Capture_MT_Cell_Snapshot(Map.Array[dep.CellIndex], foot, deps.WallOnlyOverlayData) != dep.Snapshot) {
				return false;
			}
		}
		for (std::size_t i = 0; i < st.LiveOccupiers.size(); ++i) {
			auto const * object = st.LiveOccupiers[i];
			auto const & dep = deps.Objects[i];
			if (Capture_MT_Object_Snapshot(object, foot) != dep.Snapshot
				|| (dep.MovingChain && (!object->Is_Foot() || *dep.MovingChain != Capture_Chain_State(*static_cast<FootClass const *>(object))))) {
				return false;
			}
		}
	} catch (SerialPathRequired const &) {
		return false;
	}
	return true;
}

bool Smooth_Gate_Open(SmoothConfigSnapshot const & cfg)
{
	if (!cfg.Enabled) {
		return false;
	}
	if (Session.Play || Session.Record || Session_WindowInputReplayMode != 0) {
		return false;
	}
	if (Session.Type != GAME_NORMAL && Session.Type != GAME_SKIRMISH && !cfg.AllowMP) {
		return false;
	}
	return true;
}

// Runs every batch phase through the runtime so single-worker and multi-worker dispatch share region semantics.
template<typename Fn>
void Smooth_Dispatch(int count, int grain, bool parallel, Fn && fn)
{
	if (count <= 0) {
		return;
	}
	std::exception_ptr worker_exception;
	std::atomic_flag has_worker_exception = ATOMIC_FLAG_INIT;
	MTRuntime::Parallel_For(count, parallel ? grain : count, [&](int begin, int end, int worker_index) {
		try {
			fn(begin, end, worker_index);
		} catch (...) {
			if (!has_worker_exception.test_and_set(std::memory_order_acq_rel)) {
				worker_exception = std::current_exception();
			}
		}
	});
	if (worker_exception) {
		std::rethrow_exception(worker_exception);
	}
}

// Worker searches touch only native occupants; anything else replays on the simulation thread.
struct SmoothWorkerContextScope {
	AStarMTContext & Context;

	SmoothWorkerContextScope(AStarMTContext & ctx, int worker_index)
		: Context(ctx)
	{
		Context.ActiveWorkerIndex = worker_index;
		Context.NonNativeWorker = nullptr;
		Context.StrictNativeOccupiers = true;
	}

	~SmoothWorkerContextScope()
	{
		Context.StrictNativeOccupiers = false;
		Context.NonNativeWorker = nullptr;
		Context.ActiveWorkerIndex = -1;
	}
};

// Serial mode runs on the simulation thread and may evaluate any occupant; workers defer those cases.
void Resolve_Smooth_Entry_Destination(SmoothPathEntry & entry, WorkerAStarWorkspace & ws, bool serial)
{
	auto & ctx = ws.Context;
	AStarMTContext::ThreadScope scope(&ctx);
	ctx.Begin_Search(entry.Foot, nullptr);

	auto inconclusive = [&]() {
		entry.NeedsSerialReplay = true;
		entry.RedirectTarget = nullptr;
		entry.Dest = entry.RawDest;
		ctx.Clear_Predicted_Cells();
	};

	try {
		if (entry.HasHuntApproach) {
			CellClass * const approach_cell = Smooth_Hunt_Approach_Cell(entry, ws);
			if (!serial && ctx.UsedInvalidCell) {
				inconclusive();
				return;
			}
			ctx.Clear_Predicted_Cells();
			if (approach_cell == nullptr) {
				entry.ApproachFailed = true;
				return;
			}
			Coord const dest_coord = approach_cell->Destination_Coord(entry.Foot);
			Cell const dest_cell = dest_coord.As_Cell();
			if (dest_coord == COORD_NONE || !Is_Search_Cell(dest_cell) || dest_cell == entry.Source
				|| !entry.Foot->Is_In_Same_Zone(Coord(dest_cell))) {
				entry.ApproachFailed = true;
				return;
			}
			entry.RawDest = dest_cell;
			entry.Dest = dest_cell;
		}

		FootClass * const foot = entry.Foot;
		Cell const dest = entry.RawDest;
		entry.Dest = dest;
		entry.RedirectTarget = nullptr;

		if (!foot->TClass->IsTrain) {
			if (!serial && !Native_Serial_Occupiers(Map[dest])) {
				inconclusive();
				return;
			}
			MoveType const move = foot->Can_Enter_Cell(&Map[dest]);
			int const dist = foot->Distance(Coord(dest));
			int const checkdist = foot->Team != nullptr ? foot->Team->Stray_Distance() : Rule->CloseEnoughDistance;
			bool const occupied = move == MOVE_TEMP && dist > checkdist;
			if (occupied || (move == MOVE_NO && Map[dest].Cell_Building() != nullptr)) {
				bool burrow = false;
				Cell const nearby = MTPathfinder::Nearby_Path_Destination(foot, dest, burrow);
				bool redirect = !occupied;
				if (occupied) {
					redirect = false;
					if (nearby != CELL_NONE && Is_Search_Cell(nearby) && ::Distance(Coord(dest), Coord(nearby)) < dist) {
						int const maxdist = MAX(abs(nearby.X - dest.X), abs(nearby.Y - dest.Y));
						int const walk = ws.Finder.Test_Cell_Walk(
							nearby, dest, foot, Map[nearby].IsUnderBridge, Map[dest].IsUnderBridge,
							burrow ? MZONE_NORMAL : MZONE_NONE);
						redirect = walk <= maxdist + 6;
					}
				}
				// Off-map probes read a private invalid cell; the simulation thread replays them on the shared one.
				if (!serial && ctx.UsedInvalidCell) {
					inconclusive();
					return;
				}
				if (redirect && nearby != CELL_NONE && nearby != dest && Is_Search_Cell(nearby)) {
					if (!serial && !Native_Serial_Occupiers(Map[nearby])) {
						inconclusive();
						return;
					}
					bool const valid_redirect = Is_Valid_Smooth_Redirect_Cell(foot, dest, nearby);
					if (!serial && ctx.UsedInvalidCell) {
						inconclusive();
						return;
					}
					if (!valid_redirect) {
						entry.LiveFallback = true;
						entry.RedirectTarget = nullptr;
						entry.Dest = entry.RawDest;
						ctx.Clear_Predicted_Cells();
						return;
					}
					entry.RedirectTarget = &Map[nearby];
					entry.Dest = nearby;
				}
			}
		}
	} catch (SerialPathRequired const &) {
		if (!serial) {
			inconclusive();
			return;
		}
		entry.LiveFallback = true;
		entry.RedirectTarget = nullptr;
		entry.Dest = entry.RawDest;
		ctx.Clear_Predicted_Cells();
		return;
	}

	if (!serial && ctx.UsedInvalidCell) {
		inconclusive();
		return;
	}
	entry.DestResolved = true;
	ctx.Clear_Predicted_Cells();
}

// Evaluates deferred non-native step probes on the simulation thread in admission order.
void Evaluate_Deferred_Step_Probe(SmoothPathEntry & e)
{
	e.DeferredStepProbe = false;
	FootClass * const foot = e.Foot;
	if (foot == nullptr || !Is_Smooth_Queue_Supported_Mover(foot)) {
		e.ApproachFailed = true;
		e.Consumed = true;
		return;
	}
	auto const * const table = Locomotor_Vtable(foot->Locomotion);
	bool const tracked = table == Builtin_Locomotor_Vtable<DriveLocomotionClass>()
		|| table == Builtin_Locomotor_Vtable<ShipLocomotionClass>();
	bool const walking = table == Builtin_Locomotor_Vtable<MechLocomotionClass>()
		|| table == Builtin_Locomotor_Vtable<WalkLocomotionClass>();
	bool const hover = table == Builtin_Locomotor_Vtable<HoverLocomotionClass>();

	Cell const next = Adjacent_Cell(e.Source, e.StepProbeStep);
	if (!Is_Search_Cell(next)) {
		e.ApproachFailed = true;
		e.Consumed = true;
		return;
	}
	MoveType move = foot->Can_Enter_Cell(&Map[next], e.StepProbeStep, foot->Get_Cell_Height(), nullptr, !hover);
	if (!foot->IsActive || foot->IsInLimbo) {
		e.ApproachFailed = true;
		e.Consumed = true;
		return;
	}
	bool const destroyable = move == MOVE_DESTROYABLE || move == MOVE_FRIENDLY_DESTROYABLE;
	if ((foot->TClass->IsTrain && move < MOVE_NO)
		|| (destroyable && foot->TClass->IsCrusher && ((tracked && Map[next].Overlay == OVERLAY_SANDBAG_WALL)
			|| (table == Builtin_Locomotor_Vtable<MechLocomotionClass>() && Map[next].Overlay == OVERLAY_FIRST)))) {
		move = MOVE_OK;
	}
	switch (move) {
	case MOVE_OK:
		if (!tracked || foot->RTTI != RTTI_UNIT || e.StepProbeNextStep != FACING_NONE
			|| ::Distance(e.StepProbeOrigin, e.StepProbeDest) <= 2 * CELL_LEPTON_W) {
			e.ApproachFailed = true;
			e.Consumed = true;
			return;
		}
		if (foot->TClass->IsTrain) {
			e.PathOffset = 1;
			e.Source = Follow_Path(e.Source, 1, foot->Path);
			if (!Is_Search_Cell(e.Source) || e.Source == e.RawDest) {
				e.ApproachFailed = true;
				e.Consumed = true;
				return;
			}
		}
		break;
	case MOVE_MOVING_BLOCK: {
		if (foot->PathDelay != 0) {
			e.ApproachFailed = true;
			e.Consumed = true;
			return;
		}
		bool const was_around = !e.StepProbeAdvancing && foot->IsToPathAroundBlockage;
		e.Avoidance = (was_around ? foot->BlockagePathDelay == 0 : Rule->BlockagePathDelay == 0)
			? AStarClass::AVOIDANCE_HARD : AStarClass::AVOIDANCE_SOFT;
		e.IsJamRepath = true;
		break;
	}
	case MOVE_TEMP:
	case MOVE_NO:
	case MOVE_DESTROYABLE:
	case MOVE_FRIENDLY_DESTROYABLE:
		e.IsJamRepath = true;
		break;
	case MOVE_CLOAK:
		if (!walking && !hover && foot->PathDelay != 0) {
			e.ApproachFailed = true;
			e.Consumed = true;
			return;
		}
		e.IsJamRepath = true;
		break;
	default:
		e.ApproachFailed = true;
		e.Consumed = true;
		return;
	}

	if ((foot->TClass->IsTrain && !Train_Start_Available(foot, e.Source))
		|| (!e.HasHuntApproach && !foot->Is_In_Same_Zone(Coord(e.RawDest)))) {
		e.ApproachFailed = true;
		e.Consumed = true;
		return;
	}
	e.ForceSerialSearch = true;
	e.OrderSnap = Capture_Smooth_Mover_Orders(foot, e.HuntTarget);
}

void Retire_Smooth_Batch_Entry(SmoothPathEntry & em)
{
	em.Foot = nullptr;
	em.Consumed = true;
	em.Computed = false;
	em.DestResolved = false;
	em.NeedsSerialReplay = false;
	em.DeferredStepProbe = false;
}

// Validates a batch entry directly at its Logic slot and indexes Logic only after a membership shift.
bool Validate_Smooth_Entry_Mover_Fast(
	MTPathfinderState & st,
	LogicClass const & logic,
	SmoothPathEntry & em,
	bool & logic_index_fresh,
	bool & retired_any)
{
	if (em.Foot == nullptr || em.Consumed) {
		return false;
	}
	int const live_count = logic.Count();
	int idx = em.LogicIndex;
	if (idx < 0 || idx >= live_count || logic[idx] != em.Foot) {
		if (live_count <= 0) {
			idx = -1;
		} else {
			if (!logic_index_fresh) {
				Index_Logic(st, logic);
				logic_index_fresh = true;
			}
			idx = Logic_Index(st, em.Foot);
		}
	}
	ObjectClass * const live_obj = (idx >= 0 && idx < live_count) ? logic[idx] : nullptr;
	if (live_obj != em.Foot
		|| (!Is_Native<UnitClass>(*live_obj) && !Is_Native<InfantryClass>(*live_obj))
		|| live_obj->ID != em.FootID
		|| !Is_Smooth_Queue_Supported_Mover(static_cast<FootClass const *>(live_obj))) {
		Retire_Smooth_Batch_Entry(em);
		retired_any = true;
		return false;
	}
	em.LogicIndex = idx;
	return true;
}

void Run_Smooth_Entry_AStar(
	SmoothPathEntry & entry,
	WorkerAStarWorkspace & ws,
	int jam_max_nodes,
	bool serial,
	std::array<std::uint64_t, SUBZONE_COUNT> const & graph_versions)
{
	if (entry.Foot == nullptr || entry.Consumed || entry.ApproachFailed || entry.LiveFallback) {
		entry.Computed = false;
		return;
	}
	if (!entry.DestResolved) {
		Resolve_Smooth_Entry_Destination(entry, ws, serial);
		if (!entry.DestResolved) {
			return;
		}
	}

	bool const same_layer = (entry.Foot->IsOnBridge != 0) == (Map[entry.Dest].IsUnderBridge != 0);
	if (entry.Source == entry.Dest && same_layer) {
		entry.Found = false;
		entry.JamCapped = false;
		entry.SameCell = true;
		entry.Computed = true;
		return;
	}

	bool const is_jam = entry.IsJamRepath || entry.Avoidance != AStarClass::AVOIDANCE_NONE;
	int const node_budget = is_jam ? jam_max_nodes : std::max(SMOOTH_FRESH_MAX_NODES, jam_max_nodes);
	int const max_retries = is_jam ? SMOOTH_JAM_MAX_RETRIES : SMOOTH_FRESH_MAX_RETRIES;
	if (entry.NodesSpent >= node_budget) {
		entry.Found = false;
		entry.JamCapped = true;
		entry.Computed = true;
		return;
	}

	auto & ctx = ws.Context;
	AStarMTContext::ThreadScope scope(&ctx);
	ctx.Begin_Search(entry.Foot, nullptr);
	ctx.SmoothNodeBudget = node_budget;
	ctx.SmoothNodesExpanded = entry.NodesSpent;
	ctx.SmoothMaxHierRetries = max_retries;

	FacingType moves[MT_SPECULATIVE_MOVE_CAP];
	ws.Finder.Set_Move_Buffer_Cap(MT_SPECULATIVE_MOVE_CAP);
	try {
		PathStruct * const p = ws.Finder.Find_Path(
			entry.Source, entry.Dest, entry.Foot, moves, -1, MZONE_NONE, entry.Avoidance);
		entry.NodesSpent = ctx.SmoothNodesExpanded;
		if (!serial && ctx.UsedInvalidCell) {
			entry.NeedsSerialReplay = true;
		} else if (ctx.OverflowedMoveCap) {
			entry.LiveFallback = true;
		} else {
			entry.JamCapped = ctx.SmoothNodeCapHit;
			entry.Found = p != nullptr;
			if (entry.Found) {
				entry.OutPath = *p;
				entry.Moves.assign(moves, moves + p->Length);
				entry.Heights.assign(p->Height, p->Height + p->Length);
				entry.Computed = true;
			} else {
				entry.Moves.clear();
				entry.Heights.clear();
				entry.HasNegativeDeps = false;
				if (!entry.JamCapped) {
					entry.NegativeZoneEndpoints = Capture_Zone_Endpoints(entry.Foot, entry.Source, entry.Dest);
					try {
						Capture_Collision_Paths(entry.Foot, entry.Avoidance, entry.NegativeCollisionPaths);
						// Share the single per-request node budget while recording the blocked pocket snapshot.
						ctx.Begin_Search(entry.Foot, &entry.NegativeDeps);
						ctx.SmoothNodeBudget = node_budget;
						ctx.SmoothNodesExpanded = entry.NodesSpent;
						ctx.SmoothMaxHierRetries = max_retries;
						PathStruct * const verify_p = ws.Finder.Find_Path(
							entry.Source, entry.Dest, entry.Foot, moves, -1, MZONE_NONE, entry.Avoidance);
						entry.NodesSpent = ctx.SmoothNodesExpanded;
						ctx.Recorded = nullptr;
						if (!serial && ctx.UsedInvalidCell) {
							entry.NeedsSerialReplay = true;
						} else if (ctx.OverflowedMoveCap) {
							entry.LiveFallback = true;
						} else if (ctx.SmoothNodeCapHit) {
							entry.JamCapped = true;
							entry.Computed = true;
						} else if (verify_p == nullptr) {
							entry.NegativeGraphVersions = graph_versions;
							entry.HasNegativeDeps = true;
							entry.Computed = true;
						} else {
							entry.Found = true;
							entry.OutPath = *verify_p;
							entry.Moves.assign(moves, moves + verify_p->Length);
							entry.Heights.assign(verify_p->Height, verify_p->Height + verify_p->Length);
							entry.Computed = true;
						}
					} catch (SerialPathRequired const &) {
						entry.NodesSpent = ctx.SmoothNodesExpanded;
						ctx.Recorded = nullptr;
						if (!serial) {
							entry.NeedsSerialReplay = true;
						} else {
							entry.LiveFallback = true;
						}
					}
				} else {
					entry.Computed = true;
				}
			}
		}
	} catch (SerialPathRequired const &) {
		entry.NodesSpent = ctx.SmoothNodesExpanded;
		if (serial) {
			entry.LiveFallback = true;
		} else {
			entry.NeedsSerialReplay = true;
		}
	}
	ctx.Clear_Predicted_Cells();
}

void Precompute_Smooth_Tick_Paths(MTPathfinderState & st, LogicClass & logic)
{
	SmoothConfigSnapshot const cfg = st.TickSmoothConfig;
	if (st.LastSmoothFrame >= 0 && Frame < st.LastSmoothFrame) {
		st.HouseRotationCursor.clear();
		st.HouseStartCursor = 0;
		st.FootMemo.clear();
		st.NextRetainedDeferred.clear();
	}
	std::vector<RetainedSmoothRequest> prev_retained;
	prev_retained.swap(st.NextRetainedDeferred);

	st.LastSmoothFrame = Frame;
	st.TickLogic = &logic;
	st.PrecomputedStride = MapCellStride;
	st.PlayBounds = Map.PlayRect;
	st.LocalBounds = Map.LocalRect;
	st.SmoothTickStartEpoch = st.MapResetEpoch;
	st.SmoothTickActive = true;
	g_TickCaller = true;
	g_LastBasicPathDeferred = false;
	st.SmoothBatch = {};
	st.CandidateKeys.clear();
	Prune_Foot_Memo(st);

	int const logic_count = logic.Count();
	if (logic_count <= 0) {
		return;
	}
	bool const run_parallel = MTRuntime::Worker_Count() > 1 && MTRuntime::Pathfinding_Enabled();
	SearchFloatState const caller_fp = SearchFloatState::Capture();
	{
	MTStageProf::ScopedStage scan_stage(MTProfStage::Sim_PrecomputeScan);
	bool logic_indexed = false;
	auto ensure_logic_indexed = [&]() {
		if (!logic_indexed) {
			Index_Logic(st, logic);
			logic_indexed = true;
		}
	};

	auto & candidates = st.SmoothCandidates;
	candidates.clear();
	auto scan = [&](int begin, int end, std::vector<SmoothScanCandidate> & output, bool worker) {
		SmoothScanCandidate cand;
		for (int i = begin; i < end; ++i) {
			ObjectClass * const obj = logic[i];
			if (obj == nullptr || (!Is_Native<UnitClass>(*obj) && !Is_Native<InfantryClass>(*obj))) continue;
			auto * const foot = static_cast<FootClass *>(obj);
			if (worker && (foot->ParasiteImUsing || foot->SpawnManager
				|| !Is_Strict_Native_Target(foot->NavCom) || !Is_Strict_Native_Target(foot->TarCom))) {
				return false;
			}
			if (Will_Call_Find_Path_Smooth(foot, i, cand)) {
				output.push_back(std::move(cand));
			}
		}
		return true;
	};
	if (run_parallel && logic_count >= 256) {
		constexpr int max_chunks = 32;
		int const num_chunks = std::min(max_chunks, 1 + (logic_count - 1) / 128);
		auto boundary = [&](int c) { return static_cast<int>(std::int64_t(c) * logic_count / num_chunks); };
		auto & chunks = st.SmoothScanChunks;
		if (static_cast<int>(chunks.size()) < num_chunks) chunks.resize(num_chunks);
		std::array<bool, max_chunks> replay{};
		Smooth_Dispatch(num_chunks, 1, true, [&](int c0, int c1, int) {
			SearchFloatScope rounding(caller_fp);
			for (int c = c0; c < c1; ++c) {
				auto & chunk = chunks[c];
				chunk.clear();
				PredictionScope prediction;
				try {
					replay[c] = !scan(boundary(c), boundary(c + 1), chunk, true) || prediction.InvalidRead;
				} catch (SerialPathRequired const &) {
					replay[c] = true;
				}
			}
		});
		// Replay uncertain ranges and merge all matches in Logic order.
		for (int c = 0; c < num_chunks; ++c) {
			if (replay[c]) {
				scan(boundary(c), boundary(c + 1), candidates, false);
			} else {
				for (auto & cand : chunks[c]) candidates.push_back(std::move(cand));
			}
		}
	} else {
		scan(0, logic_count, candidates, false);
	}

	std::size_t const max_candidate_keys = candidates.size() + prev_retained.size();
	st.CandidateKeys.reserve(max_candidate_keys);
	Init_Key_Lookup(st.CandidateLookup, st.CandidateLookupGen, max_candidate_keys);
	for (std::size_t ci = 0; ci < candidates.size(); ++ci) {
		auto const & c = candidates[ci];
		st.CandidateKeys.emplace_back(c.Foot, c.FootID);
		Insert_Key_Lookup(st.CandidateLookup, st.CandidateLookupGen, c.Foot, c.FootID, static_cast<int>(ci));
	}

	if (!prev_retained.empty()) {
		for (RetainedSmoothRequest const & ret : prev_retained) {
			if (ret.Foot == nullptr || Is_Smooth_Candidate(st, ret.Foot, ret.FootID)) continue;
			ensure_logic_indexed();
			int const found_logic_idx = Logic_Index(st, ret.Foot);
			if (found_logic_idx < 0 || found_logic_idx >= logic_count || logic[found_logic_idx] != ret.Foot) {
				continue;
			}
			ObjectClass * const live_obj = logic[found_logic_idx];
			if (live_obj == nullptr
				|| (!Is_Native<UnitClass>(*live_obj) && !Is_Native<InfantryClass>(*live_obj))
				|| live_obj->ID != ret.FootID) {
				continue;
			}
			FootClass * const live_foot = static_cast<FootClass *>(live_obj);
			if (!Is_Smooth_Queue_Supported_Mover(live_foot)) continue;
			if (live_foot->IsUnderEMP() || live_foot->IsParalyzed()
				|| live_foot->IsBeingWarpedOut() || live_foot->IsWarpingIn()) {
				continue;
			}
			if (live_foot->PathDelay != 0) {
				if (ret.DeferredFrame == Frame) {
					st.NextRetainedDeferred.push_back(ret);
				}
				continue;
			}
			Cell const base_src = live_foot->Destination_Coord().As_Cell();
			Cell const live_src = Follow_Path(base_src, ret.PathOffset, live_foot->Path);
			Coord dest_coord = Coord(live_foot->Locomotion->Destination());
			if (dest_coord == COORD_NONE && live_foot->NavCom != nullptr && Is_Strict_Native_Target(live_foot->NavCom)) {
				dest_coord = live_foot->NavCom->Destination_Coord(live_foot);
			}
			if (dest_coord == COORD_NONE && live_foot->NavCom == nullptr && live_foot->TarCom == nullptr) {
				continue;
			}
			Cell const raw_dst = (dest_coord != COORD_NONE) ? dest_coord.As_Cell() : ret.RawDest;
			if (!Is_Search_Cell(live_src) || !Is_Search_Cell(raw_dst)
				|| (live_foot->TClass->IsTrain && !Train_Start_Available(live_foot, live_src))) {
				continue;
			}
			bool const same_layer = (live_foot->IsOnBridge != 0) == (Map[raw_dst].IsUnderBridge != 0);
			if ((live_src == raw_dst && same_layer) || !live_foot->Is_In_Same_Zone(Coord(raw_dst))) {
				continue;
			}
			bool force_serial = !Native_Serial_Occupiers(Map[live_src]);
			FacingType const step0 = live_foot->Path[0];
			if (step0 >= FACING_FIRST && step0 < FACING_COUNT) {
				Cell const nxt = Adjacent_Cell(live_src, step0);
				if (Is_Search_Cell(nxt) && !Native_Serial_Occupiers(Map[nxt])) {
					force_serial = true;
				}
			}
			AStarClass::ObstacleAvoidanceType live_avoid = ret.Avoidance;
			if (step0 == FACING_NONE) {
				live_avoid = AStarClass::AVOIDANCE_NONE;
			} else if (live_avoid != AStarClass::AVOIDANCE_NONE) {
				live_avoid = (live_foot->IsToPathAroundBlockage && live_foot->BlockagePathDelay == 0)
					? AStarClass::AVOIDANCE_HARD
					: AStarClass::AVOIDANCE_SOFT;
			}
			SmoothScanCandidate cand{};
			cand.Foot = live_foot;
			cand.FootID = ret.FootID;
			cand.HouseID = std::max(0, static_cast<int>(live_foot->House->HeapID));
			cand.LogicIndex = found_logic_idx;
			cand.Source = live_src;
			cand.RawDest = raw_dst;
			cand.Dest = raw_dst;
			cand.PathOffset = ret.PathOffset;
			cand.Avoidance = live_avoid;
			cand.IsJamRepath = ret.IsJamRepath || live_avoid != AStarClass::AVOIDANCE_NONE;
			cand.ForceSerialSearch = force_serial;
			cand.IsNewNavCom = live_foot->IsNewNavCom != 0;
			cand.OrderSnap = Capture_Smooth_Mover_Orders(live_foot, nullptr);
			candidates.push_back(std::move(cand));
			int const new_key_idx = static_cast<int>(st.CandidateKeys.size());
			st.CandidateKeys.emplace_back(live_foot, ret.FootID);
			Insert_Key_Lookup(st.CandidateLookup, st.CandidateLookupGen, live_foot, ret.FootID, new_key_idx);
		}
	}

	if (candidates.empty()) {
		return;
	}

	// Group candidates into active house buckets by deterministic HouseClass::HeapID.
	int max_house_id = 0;
	for (auto const & c : candidates) {
		if (c.HouseID > max_house_id) max_house_id = c.HouseID;
	}
	if (static_cast<int>(st.HouseRotationCursor.size()) <= max_house_id) {
		st.HouseRotationCursor.resize(static_cast<std::size_t>(max_house_id + 1), 0);
	}

	auto & buckets = st.SmoothBuckets;
	auto & active_houses = st.SmoothActiveHouses;
	if (buckets.size() <= static_cast<std::size_t>(max_house_id)) buckets.resize(max_house_id + 1);
	active_houses.clear();
	for (int h = 0; h <= max_house_id; ++h) buckets[h].clear();
	for (std::size_t i = 0; i < candidates.size(); ++i) {
		buckets[candidates[i].HouseID].push_back(static_cast<int>(i));
	}
	for (int h = 0; h <= max_house_id; ++h) {
		if (!buckets[h].empty()) active_houses.push_back(h);
	}
	int const num_active_houses = static_cast<int>(active_houses.size());

	int total_unique = 0;
	for (int b = 0; b < num_active_houses; ++b) {
		int const h = active_houses[static_cast<std::size_t>(b)];
		int const cursor = st.HouseRotationCursor[static_cast<std::size_t>(h)];
		auto & vec = buckets[h];
		auto const cmp = [cursor, &candidates](int lhs, int rhs) {
			auto const & a = candidates[lhs];
			auto const & b_entry = candidates[rhs];
			int const tier_a = a.IsNewNavCom ? 0 : 1;
			int const tier_b = b_entry.IsNewNavCom ? 0 : 1;
			if (tier_a != tier_b) return tier_a < tier_b;
			int const wrap_a = (!a.IsNewNavCom && a.FootID <= cursor) ? 1 : 0;
			int const wrap_b = (!b_entry.IsNewNavCom && b_entry.FootID <= cursor) ? 1 : 0;
			if (wrap_a != wrap_b) return wrap_a < wrap_b;
			if (a.FootID != b_entry.FootID) return a.FootID < b_entry.FootID;
			return a.LogicIndex < b_entry.LogicIndex;
		};
		auto const eq = [&candidates](int lhs, int rhs) {
			auto const & a = candidates[lhs];
			auto const & b_entry = candidates[rhs];
			return a.Foot == b_entry.Foot && a.FootID == b_entry.FootID;
		};

		// No house can contribute more than the tick quota of unique candidates.
		if (cfg.Quota > 0 && vec.size() > static_cast<std::size_t>(cfg.Quota) * 2) {
			std::size_t const k = std::min(vec.size(), static_cast<std::size_t>(cfg.Quota) + 32);
			std::partial_sort(vec.begin(), vec.begin() + k, vec.end(), cmp);
			auto const unique_end = std::unique(vec.begin(), vec.begin() + k, eq);
			std::size_t const unique_count = static_cast<std::size_t>(unique_end - vec.begin());
			if (unique_count >= static_cast<std::size_t>(cfg.Quota)) {
				vec.resize(unique_count);
				total_unique += static_cast<int>(vec.size());
				continue;
			}
			// Keep the unique prefix and all remaining candidates for the full sort.
			vec.erase(unique_end, vec.begin() + k);
		}
		std::sort(vec.begin(), vec.end(), cmp);
		vec.erase(std::unique(vec.begin(), vec.end(), eq), vec.end());
		total_unique += static_cast<int>(vec.size());
	}
	if (total_unique <= 0) {
		return;
	}

	int const configured_quota = cfg.Quota;
	int const effective_quota = (configured_quota == 0) ? total_unique : std::min(configured_quota, total_unique);
	auto & pool = st.SmoothBatchPool;
	if (pool.size() < static_cast<std::size_t>(effective_quota)) pool.resize(effective_quota);

	int const start_b = (st.HouseStartCursor >= 0 ? st.HouseStartCursor : 0) % num_active_houses;
	auto & bucket_pos = st.SmoothBucketPositions;
	auto & last_tier1_id = st.SmoothLastTier1IDs;
	bucket_pos.assign(active_houses.size(), 0);
	last_tier1_id.assign(active_houses.size(), -1);

	int admitted = 0;
	while (admitted < effective_quota) {
		bool progressed = false;
		for (int offset = 0; offset < num_active_houses; ++offset) {
			int const b = (start_b + offset) % num_active_houses;
			auto const & vec = buckets[active_houses[b]];
			std::size_t & pos = bucket_pos[static_cast<std::size_t>(b)];
			if (pos >= vec.size()) continue;
			progressed = true;
			auto const & chosen = candidates[vec[pos++]];
			if (!chosen.IsNewNavCom) {
				last_tier1_id[static_cast<std::size_t>(b)] = chosen.FootID;
			}
			Init_Smooth_Entry_From_Candidate(pool[admitted++], chosen);
			if (admitted >= effective_quota) {
				break;
			}
		}
		if (!progressed) break;
	}

	for (int b = 0; b < num_active_houses; ++b) {
		if (last_tier1_id[static_cast<std::size_t>(b)] >= 0) {
			int const h = active_houses[static_cast<std::size_t>(b)];
			st.HouseRotationCursor[static_cast<std::size_t>(h)] = last_tier1_id[static_cast<std::size_t>(b)];
		}
	}
	st.HouseStartCursor = (start_b + 1) % num_active_houses;

	st.SmoothBatch = std::span<SmoothPathEntry>(pool.data(), static_cast<std::size_t>(admitted));
	Rebuild_Smooth_Lookup(st);
	}

	int const batch_count = static_cast<int>(st.SmoothBatch.size());
	st.StatSmoothBatch.fetch_add(static_cast<std::uint64_t>(batch_count), std::memory_order_relaxed);

	std::uint64_t replayed = 0;

	{
		MTStageProf::ScopedStage resolve_stage(MTProfStage::Sim_PrecomputeResolve);
		// Resolve hunt approaches and occupied-goal redirects with identical semantics for every worker count.
		Smooth_Dispatch(batch_count, 2, run_parallel, [&](int begin, int end, int worker_index) {
			SearchFloatScope rounding(caller_fp);
			WorkerAStarWorkspace & ws = Workspace_For_Dispatch(st.MapResetEpoch);
			SmoothWorkerContextScope worker_scope(ws.Context, worker_index);
			for (int k = begin; k < end; ++k) {
				SmoothPathEntry & e = st.SmoothBatch[static_cast<std::size_t>(k)];
				if (e.Foot != nullptr && !e.Consumed && !e.DeferredStepProbe && !e.DestResolved && !e.ApproachFailed) {
					Resolve_Smooth_Entry_Destination(e, ws, false);
				}
			}
		});

		// Evaluate deferred step probes and inconclusive destinations on the simulation thread in admission order.
		WorkerAStarWorkspace & ws = Workspace_For_Dispatch(st.MapResetEpoch);
		bool ran_any_serial_cb = false;
		bool logic_index_fresh = false;
		bool retired_any = false;
		for (int k = 0; k < batch_count; ++k) {
			SmoothPathEntry & e = st.SmoothBatch[static_cast<std::size_t>(k)];
			if (e.Foot == nullptr || e.Consumed || (!e.DeferredStepProbe && !e.NeedsSerialReplay)) continue;
			if (ran_any_serial_cb && !Validate_Smooth_Entry_Mover_Fast(st, logic, e, logic_index_fresh, retired_any)) {
				continue;
			}
			bool ran_serial_cb = false;
			if (e.DeferredStepProbe) {
				Evaluate_Deferred_Step_Probe(e);
				ran_serial_cb = true;
				ran_any_serial_cb = true;
				logic_index_fresh = false;
				++replayed;
				if (!e.Consumed && !Validate_Smooth_Entry_Mover_Fast(st, logic, e, logic_index_fresh, retired_any)) {
					continue;
				}
			}
			if (!e.Consumed && !e.DestResolved && !e.ApproachFailed && !e.LiveFallback
				&& (e.NeedsSerialReplay || ran_serial_cb)) {
				e.NeedsSerialReplay = false;
				Resolve_Smooth_Entry_Destination(e, ws, true);
				if (!ran_serial_cb) ++replayed;
				ran_serial_cb = true;
				ran_any_serial_cb = true;
				logic_index_fresh = false;
				if (!e.Consumed && !Validate_Smooth_Entry_Mover_Fast(st, logic, e, logic_index_fresh, retired_any)) {
					continue;
				}
			}
			if (e.Foot != nullptr && !e.Consumed && e.ForceSerialSearch && e.DestResolved && !e.LiveFallback) {
				e.NeedsSerialReplay = true;
			}
		}
		if (ran_any_serial_cb) {
			for (SmoothPathEntry & em : st.SmoothBatch) {
				Validate_Smooth_Entry_Mover_Fast(st, logic, em, logic_index_fresh, retired_any);
			}
			if (retired_any) {
				Rebuild_Smooth_Lookup(st);
			}
		}
	}

	// Resolve clustered ground movements via reverse Dijkstra flow fields before per-unit A*.
	if (cfg.FlowField) {
		MTStageProf::ScopedStage flow_stage(MTProfStage::Sim_PrecomputeFlow);
		st.SmoothFlowReqs.clear();
		st.SmoothFlowIndices.clear();
		st.SmoothFlowReqs.reserve(static_cast<std::size_t>(batch_count));
		st.SmoothFlowIndices.reserve(static_cast<std::size_t>(batch_count));
		for (int k = 0; k < batch_count; ++k) {
			SmoothPathEntry const & e = st.SmoothBatch[static_cast<std::size_t>(k)];
			if (e.Foot == nullptr || e.Consumed || e.ApproachFailed || e.NeedsSerialReplay || e.LiveFallback || !e.DestResolved) continue;
			bool const same_layer = (e.Foot->IsOnBridge != 0) == (Map[e.Dest].IsUnderBridge != 0);
			if (e.Source == e.Dest && same_layer) continue;
			MTFlowRequest req{};
			req.Foot = e.Foot;
			req.Source = e.Source;
			req.Dest = e.Dest;
			req.PathOffset = e.PathOffset;
			req.Avoidance = e.Avoidance;
			st.SmoothFlowReqs.push_back(req);
			st.SmoothFlowIndices.push_back(k);
		}
		if (!st.SmoothFlowReqs.empty()) {
			MTFlowField::Solve_Batch(st.SmoothFlowReqs.data(), static_cast<int>(st.SmoothFlowReqs.size()));
			for (std::size_t r = 0; r < st.SmoothFlowReqs.size(); ++r) {
				MTFlowRequest const & solved = st.SmoothFlowReqs[r];
				if (!solved.Solved || solved.OutPath.Length <= 0) continue;
				MTStageProf::Add_Counter(MTProfCounter::FlowSolved);
				SmoothPathEntry & dst = st.SmoothBatch[static_cast<std::size_t>(st.SmoothFlowIndices[r])];
				dst.Found = true;
				dst.Computed = true;
				dst.JamCapped = false;
				dst.OutPath = solved.OutPath;
				dst.Moves.assign(solved.Moves, solved.Moves + solved.OutPath.Length);
				dst.Heights.assign(solved.Heights, solved.Heights + solved.OutPath.Length);
			}
		}
	}

	{
		MTStageProf::ScopedStage astar_stage(MTProfStage::Sim_PrecomputeAStar);
		// Dispatch one A* batch for all remaining uncomputed entries on the frozen snapshot.
		std::vector<int> astar_indices;
		astar_indices.reserve(static_cast<std::size_t>(batch_count));
		for (int k = 0; k < batch_count; ++k) {
			SmoothPathEntry const & e = st.SmoothBatch[static_cast<std::size_t>(k)];
			if (e.Foot != nullptr && !e.Consumed && !e.Computed && !e.NeedsSerialReplay
				&& !e.ApproachFailed && !e.LiveFallback && e.DestResolved) {
				astar_indices.push_back(k);
			}
		}
		std::array<std::uint64_t, SUBZONE_COUNT> const snap_graph_versions = st.GraphVersions;
		if (!astar_indices.empty()) {
			MTStageProf::Add_Counter(MTProfCounter::AStarRuns, astar_indices.size());
			MTMovingChainCache chains;
			Smooth_Dispatch(static_cast<int>(astar_indices.size()), 1, run_parallel, [&](int begin, int end, int worker_index) {
				SearchFloatScope rounding(caller_fp);
				BatchChainScope chain_scope(chains);
				WorkerAStarWorkspace & ws = Workspace_For_Dispatch(st.MapResetEpoch);
				SmoothWorkerContextScope worker_scope(ws.Context, worker_index);
				for (int idx = begin; idx < end; ++idx) {
					Run_Smooth_Entry_AStar(
						st.SmoothBatch[static_cast<std::size_t>(astar_indices[static_cast<std::size_t>(idx)])],
						ws, cfg.JamMaxNodes, false, snap_graph_versions);
				}
			});
		}

		// Replay external-occupant and off-map searches on the simulation thread in admission order.
		WorkerAStarWorkspace & ws = Workspace_For_Dispatch(st.MapResetEpoch);
		bool ran_any_serial_cb = false;
		bool logic_index_fresh = false;
		bool retired_any = false;
		for (int k = 0; k < batch_count; ++k) {
			SmoothPathEntry & e = st.SmoothBatch[static_cast<std::size_t>(k)];
			if (e.Foot == nullptr || e.Consumed || !e.NeedsSerialReplay) continue;
			if (ran_any_serial_cb && !Validate_Smooth_Entry_Mover_Fast(st, logic, e, logic_index_fresh, retired_any)) {
				continue;
			}
			e.NeedsSerialReplay = false;
			Run_Smooth_Entry_AStar(e, ws, cfg.JamMaxNodes, true, snap_graph_versions);
			++replayed;
			ran_any_serial_cb = true;
			logic_index_fresh = false;
		}
		if (ran_any_serial_cb) {
			for (SmoothPathEntry & em : st.SmoothBatch) {
				Validate_Smooth_Entry_Mover_Fast(st, logic, em, logic_index_fresh, retired_any);
			}
			if (retired_any) {
				Rebuild_Smooth_Lookup(st);
			}
		}
	}

	std::uint64_t jam_capped_in_batch = 0;
	for (int k = 0; k < batch_count; ++k) {
		if (st.SmoothBatch[static_cast<std::size_t>(k)].JamCapped) {
			++jam_capped_in_batch;
		}
	}
	if (jam_capped_in_batch > 0) {
		st.StatSmoothJamCapped.fetch_add(jam_capped_in_batch, std::memory_order_relaxed);
	}
	if (replayed > 0) {
		st.StatSmoothSerialReplay.fetch_add(replayed, std::memory_order_relaxed);
	}
	st.StatPrecomputed.fetch_add(static_cast<std::uint64_t>(batch_count), std::memory_order_relaxed);
}

} // namespace

void MTPathfinder::Configure_From_INI(INIClass const & ini)
{
	SmoothConfigSnapshot cfg{};
	cfg.Configured = true;
	cfg.Enabled = ini.Get_Bool("MultiThreading", "SmoothScaleMode", true);
	cfg.Quota = ini.Get_Int("MultiThreading", "SmoothPathQuota", 256);
	cfg.JamMaxNodes = ini.Get_Int("MultiThreading", "SmoothJamMaxNodes", 4096);
	cfg.FlowField = ini.Get_Bool("MultiThreading", "SmoothFlowField", true);
	cfg.AllowMP = ini.Get_Bool("MultiThreading", "AllowMultiplayerSmoothScale", false);

	Parse_Env_Bool("RA2_SMOOTH_SCALE", cfg.Enabled);
	Parse_Env_Int("RA2_SMOOTH_PATH_QUOTA", cfg.Quota);
	Parse_Env_Int("RA2_SMOOTH_JAM_MAX_NODES", cfg.JamMaxNodes);
	Parse_Env_Bool("RA2_SMOOTH_FLOW_FIELD", cfg.FlowField);
	Parse_Env_Bool("RA2_ALLOW_MP_SMOOTH_SCALE", cfg.AllowMP);

	bool strict_retail = false;
	if (Parse_Env_Bool("RA2_STRICT_RETAIL", strict_retail) && strict_retail) {
		cfg.Enabled = false;
	}

	cfg.Quota = Clamp_Smooth_Path_Quota(cfg.Quota);
	cfg.JamMaxNodes = Clamp_Smooth_Jam_Max_Nodes(cfg.JamMaxNodes);
	State().SmoothConfigPacked.store(cfg.Pack(), std::memory_order_release);
}

void MTPathfinder::Set_Smooth_Scale_Mode(bool enabled)
{
	Update_Smooth_Config(State(), [enabled](SmoothConfigSnapshot & cfg) {
		cfg.Configured = true;
		cfg.Enabled = enabled;
	});
}

bool MTPathfinder::Is_Smooth_Scale_Mode(void)
{
	return Load_Effective_Smooth_Config(State()).Enabled;
}

bool MTPathfinder::Is_Smooth_Scale_Active(void)
{
	return Smooth_Gate_Open(Load_Effective_Smooth_Config(State()));
}

void MTPathfinder::Set_Smooth_Path_Quota(int quota)
{
	int const clamped = Clamp_Smooth_Path_Quota(quota);
	Update_Smooth_Config(State(), [clamped](SmoothConfigSnapshot & cfg) {
		cfg.Quota = clamped;
	});
}

int MTPathfinder::Smooth_Path_Quota(void)
{
	return Load_Effective_Smooth_Config(State()).Quota;
}

void MTPathfinder::Set_Smooth_Jam_Max_Nodes(int max_nodes)
{
	int const clamped = Clamp_Smooth_Jam_Max_Nodes(max_nodes);
	Update_Smooth_Config(State(), [clamped](SmoothConfigSnapshot & cfg) {
		cfg.JamMaxNodes = clamped;
	});
}

int MTPathfinder::Smooth_Jam_Max_Nodes(void)
{
	return Load_Effective_Smooth_Config(State()).JamMaxNodes;
}

void MTPathfinder::Set_Smooth_Flow_Field_Enabled(bool enabled)
{
	Update_Smooth_Config(State(), [enabled](SmoothConfigSnapshot & cfg) {
		cfg.FlowField = enabled;
	});
}

bool MTPathfinder::Is_Smooth_Flow_Field_Enabled(void)
{
	return Load_Effective_Smooth_Config(State()).FlowField;
}

void MTPathfinder::Set_Allow_Multiplayer_Smooth_Scale(bool allow)
{
	Update_Smooth_Config(State(), [allow](SmoothConfigSnapshot & cfg) {
		cfg.AllowMP = allow;
	});
}

bool MTPathfinder::Allow_Multiplayer_Smooth_Scale(void)
{
	return Load_Effective_Smooth_Config(State()).AllowMP;
}

std::uint32_t MTPathfinder::Smooth_Config_Hash(void)
{
	SmoothConfigSnapshot const cfg = Load_Effective_Smooth_Config(State());
	if (!Smooth_Gate_Open(cfg)) {
		return 0u;
	}
	auto fnv_byte = [](std::uint32_t h, std::uint8_t b) -> std::uint32_t {
		return (h ^ static_cast<std::uint32_t>(b)) * 16777619u;
	};
	auto fnv_u32 = [&](std::uint32_t h, std::uint32_t v) -> std::uint32_t {
		h = fnv_byte(h, static_cast<std::uint8_t>(v & 0xFFu));
		h = fnv_byte(h, static_cast<std::uint8_t>((v >> 8) & 0xFFu));
		h = fnv_byte(h, static_cast<std::uint8_t>((v >> 16) & 0xFFu));
		h = fnv_byte(h, static_cast<std::uint8_t>((v >> 24) & 0xFFu));
		return h;
	};
	std::uint32_t h = 2166136261u;
	h = fnv_byte(h, 1u);
	h = fnv_u32(h, static_cast<std::uint32_t>(cfg.Quota));
	h = fnv_u32(h, static_cast<std::uint32_t>(cfg.JamMaxNodes));
	h = fnv_byte(h, static_cast<std::uint8_t>(cfg.FlowField ? 1u : 0u));
	h = fnv_byte(h, static_cast<std::uint8_t>(cfg.AllowMP ? 1u : 0u));
	return h != 0u ? h : 1u;
}

int MTPathfinder::Smooth_House_Rotation_Cursor(int house_id)
{
	MTPathfinderState const & st = State();
	if (house_id < 0 || static_cast<std::size_t>(house_id) >= st.HouseRotationCursor.size()) {
		return 0;
	}
	return st.HouseRotationCursor[static_cast<std::size_t>(house_id)];
}

int MTPathfinder::Smooth_House_Start_Cursor(void)
{
	return State().HouseStartCursor;
}

void MTPathfinder::Clear_Deferred_Path(void)
{
	g_LastBasicPathDeferred = false;
}

bool MTPathfinder::Consume_Deferred_Path(void)
{
	bool const was_deferred = g_LastBasicPathDeferred;
	g_LastBasicPathDeferred = false;
	return was_deferred;
}

void MTPathfinder::Assign_Smooth_Redirect_Destination(FootClass * foot, CellClass * target)
{
	if (!State().SmoothTickActive) {
		foot->Assign_Destination(target);
		return;
	}
	struct RedirectAssignGuard {
		bool Prev;
		RedirectAssignGuard() : Prev(g_InSmoothRedirectAssign) { g_InSmoothRedirectAssign = true; }
		~RedirectAssignGuard() { g_InSmoothRedirectAssign = Prev; }
	} redirect_guard;
	foot->Assign_Destination(target);
	g_LastBasicPathDeferred = false;
}

void MTPathfinder::Try_Assign_Redirect_Destination(FootClass * foot, Cell & cell, Cell const & nearby)
{
	if (!State().SmoothTickActive) {
		foot->Assign_Destination(&Map[nearby]);
		cell = nearby;
		return;
	}
	if (nearby == CELL_NONE || !Is_Search_Cell(nearby)) {
		return;
	}
	Assign_Smooth_Redirect_Destination(foot, &Map[nearby]);
	cell = nearby;
}

bool MTPathfinder::Can_Fast_Defer_Waiting_Foot(FootClass const * foot, Cell const & dest, bool allow_parallel)
{
	if (foot == nullptr || (!allow_parallel && (!g_TickCaller || MTRuntime::In_Parallel_Region()))) {
		return false;
	}
	MTPathfinderState const & st = State();
	if (!st.SmoothTickActive || !Is_Smooth_Queue_Supported_Mover(foot)) {
		return false;
	}

	Cell const live_source = foot->Destination_Coord().As_Cell();
	if (!Is_Search_Cell(live_source) || !Is_Search_Cell(dest) || foot->TClass->IsTrain) {
		return false;
	}
	bool const same_layer = (foot->IsOnBridge != 0) == (Map[dest].IsUnderBridge != 0);
	if (live_source == dest && same_layer) {
		return false;
	}
	if (Find_Smooth_Entry(const_cast<MTPathfinderState &>(st), foot, foot->ID) != nullptr) {
		return false;
	}
	if (!foot->Is_In_Same_Zone(Coord(dest))) {
		return false;
	}
	return true;
}

void MTPathfinder::Commit_Fast_Defer_Waiting_Foot(FootClass * foot, Cell const & dest, int avoidance)
{
	MTPathfinderState & st = State();
	Cell const live_source = foot->Destination_Coord().As_Cell();
	Refresh_Smooth_Mismatch_On_Quota_Defer(st, foot);
	st.StatSmoothDeferred.fetch_add(1, std::memory_order_relaxed);
	if (!Is_Smooth_Candidate(st, foot, foot->ID)) {
		bool const is_jam = (avoidance != 0 || foot->Path[0] != FACING_NONE);
		st.NextRetainedDeferred.push_back({foot, foot->ID, Frame, live_source, dest, 0,
			static_cast<AStarClass::ObstacleAvoidanceType>(avoidance), is_jam});
	}
	foot->PathDelay = CDTimerClass<FrameTimerClass>(1);
}

MTPathfinder::SmoothPrepResult MTPathfinder::Prepare_Smooth_Basic_Path(
	FootClass * foot,
	Cell & cell,
	int path_offset,
	int avoidance,
	FacingType saved_path0,
	bool & skip_nearby_redirect)
{
	skip_nearby_redirect = false;
	g_LastBasicPathDeferred = false;
	auto defer = [&](int delay) {
		if (path_offset == 0) {
			foot->Path[0] = saved_path0;
		}
		foot->PathDelay = CDTimerClass<FrameTimerClass>(delay);
		g_LastBasicPathDeferred = true;
		return SmoothPrepResult::Deferred;
	};
	// A redirect assignment re-enters through the locomotor; the outer call owns the search.
	if (g_InSmoothRedirectAssign) {
		if (path_offset == 0) {
			foot->Path[0] = saved_path0;
		}
		g_LastBasicPathDeferred = true;
		return SmoothPrepResult::Deferred;
	}
	if (!g_TickCaller || MTRuntime::In_Parallel_Region()) {
		return SmoothPrepResult::Bypass;
	}
	MTPathfinderState & st = State();
	if (!st.SmoothTickActive || !Is_Smooth_Queue_Supported_Mover(foot)) {
		return SmoothPrepResult::Bypass;
	}

	Cell const base_source = foot->Destination_Coord().As_Cell();
	Cell const live_source = Follow_Path(base_source, path_offset, foot->Path);
	if (!Is_Search_Cell(live_source) || !Is_Search_Cell(cell)
		|| (foot->TClass->IsTrain && !Train_Start_Available(foot, live_source))) {
		return SmoothPrepResult::Bypass;
	}
	bool const same_layer = (foot->IsOnBridge != 0) == (Map[cell].IsUnderBridge != 0);
	if (live_source == cell && same_layer) {
		return SmoothPrepResult::Bypass;
	}

	auto const mode = static_cast<AStarClass::ObstacleAvoidanceType>(avoidance);
	auto retain_and_defer = [&]() {
		bool const is_jam = mode != AStarClass::AVOIDANCE_NONE || saved_path0 != FACING_NONE;
		st.NextRetainedDeferred.push_back({foot, foot->ID, Frame, live_source, cell, path_offset, mode, is_jam});
		return defer(1);
	};

	SmoothPathEntry * const entry = Find_Smooth_Entry(st, foot, foot->ID);
	// Match invalidated mover+destination before comparing avoidance so terrain-induced mode changes still defer.
	bool const stale_matches = entry != nullptr
		&& !entry->Consumed
		&& entry->Stale
		&& (entry->RawDest == cell || entry->Dest == cell);
	if (stale_matches) {
		entry->Consumed = true;
		st.StatSmoothDeferred.fetch_add(1, std::memory_order_relaxed);
		return retain_and_defer();
	}
	if (entry == nullptr && st.MapResetEpoch != st.SmoothTickStartEpoch
		&& Is_Smooth_Candidate(st, foot, foot->ID)) {
		st.StatSmoothDeferred.fetch_add(1, std::memory_order_relaxed);
		return retain_and_defer();
	}
	if (!foot->Is_In_Same_Zone(Coord(cell))) {
		if (entry != nullptr && !entry->Consumed) {
			entry->Consumed = true;
		}
		return SmoothPrepResult::Bypass;
	}
	if (entry == nullptr) {
		Refresh_Smooth_Mismatch_On_Quota_Defer(st, foot);
		st.StatSmoothDeferred.fetch_add(1, std::memory_order_relaxed);
		return retain_and_defer();
	}

	bool const core_matches = !entry->Consumed
		&& entry->Source == live_source
		&& (entry->RawDest == cell || entry->Dest == cell)
		&& entry->PathOffset == path_offset
		&& entry->Avoidance == mode;

	bool const request_matches = core_matches
		&& st.PlayBounds == Map.PlayRect
		&& st.LocalBounds == Map.LocalRect
		&& st.PrecomputedStride == MapCellStride;
	if (request_matches && entry->LiveFallback) {
		entry->Consumed = true;
		Clear_Smooth_Mismatch(st, foot);
		return SmoothPrepResult::Bypass;
	}

	bool const usable = request_matches
		&& entry->Computed
		&& !entry->ApproachFailed
		&& (!entry->Found || (static_cast<int>(entry->Moves.size()) < MT_SPECULATIVE_MOVE_CAP
			&& (entry->Moves.empty() || entry->Moves[0] < FACING_FIRST || entry->Moves[0] >= FACING_COUNT
				|| Is_Search_Cell(Adjacent_Cell(live_source, entry->Moves[0])))));
	if (!usable) {
		if (Note_Smooth_Mismatch(st, foot)) {
			if (request_matches) {
				entry->Consumed = true;
			}
			return SmoothPrepResult::Bypass;
		}
		st.StatSmoothDeferred.fetch_add(1, std::memory_order_relaxed);
		return retain_and_defer();
	}

	if (entry->JamCapped) {
		entry->Consumed = true;
		int const jam_delay = std::max(1, Rule != nullptr ? static_cast<int>(Rule->PathDelay * TICKS_PER_MINUTE) : 14);
		return defer(jam_delay);
	}
	if (!entry->Found && !entry->SameCell && !Validate_Smooth_Negative_Deps(st, *entry, foot)) {
		entry->Consumed = true;
		st.StatSmoothNegativeDeferred.fetch_add(1, std::memory_order_relaxed);
		return retain_and_defer();
	}

	if (entry->RawDest == cell && (entry->RedirectTarget != nullptr || entry->Dest != entry->RawDest)) {
		if (!Validate_Smooth_Cached_Redirect(*entry, foot, cell)) {
			entry->Consumed = true;
			if (Note_Smooth_Mismatch(st, foot)) {
				return SmoothPrepResult::Bypass;
			}
			st.StatSmoothDeferred.fetch_add(1, std::memory_order_relaxed);
			return retain_and_defer();
		}
		Clear_Smooth_Mismatch(st, foot);
		if (entry->RedirectTarget != nullptr) {
			Assign_Smooth_Redirect_Destination(foot, const_cast<CellClass *>(entry->RedirectTarget));
			cell = entry->Dest;
		}
	} else {
		Clear_Smooth_Mismatch(st, foot);
	}
	skip_nearby_redirect = entry->DestResolved;
	return SmoothPrepResult::Ready;
}

std::uint64_t MTPathfinder::Graph_Version_Stamp(void) noexcept
{
	return State().GraphVersionStamp.load(std::memory_order_acquire);
}

void MTPathfinder::Notify_Map_Reset(void)
{
	MTPathfinderState & st = State();
	st.GraphVersionStamp.fetch_add(1, std::memory_order_release);
	++st.MapResetEpoch;
	// Live terrain edits invalidate cached results but keep quota deferral and rotation cursors.
	for (SmoothPathEntry & e : st.SmoothBatch) {
		if (!e.Consumed) {
			e.Stale = true;
			e.Computed = false;
		}
	}
	MTFlowField::Notify_Map_Reset();
}

bool MTPathfinder::Use_Private_Invalid_Cell(void)
{
	if (g_PredictionInvalidRead == nullptr) return false;
	*g_PredictionInvalidRead = true;
	return true;
}

void MTPathfinder::Notify_Subzone_Changed(int level, bool rebuilt)
{
	MTPathfinderState & st = State();
	st.GraphVersionStamp.fetch_add(1, std::memory_order_release);
	unsigned int const bit = 1u << level;
	++st.GraphVersions[level];
	if (Map.ZoneConnections.Count() != 0) {
		st.NonlocalGraphLevels |= bit;
	} else if (rebuilt) {
		st.NonlocalGraphLevels &= ~bit;
	}
}

void MTPathfinder::Notify_Subzone_Block_Changed(Cell const & cell)
{
	MTPathfinderState & st = State();
	st.GraphVersionStamp.fetch_add(1, std::memory_order_release);
	if (Map.ZoneConnections.Count() != 0) {
		st.NonlocalGraphLevels = (1u << SUBZONE_COUNT) - 1u;
	}
	if (st.SmoothTickActive) {
		for (int level = 0; level < SUBZONE_COUNT; ++level) {
			++st.GraphVersions[level];
		}
	}
	if (st.TickActive) {
		Cell const block = Coarse_Block(cell);
		for (int level = 0; level < SUBZONE_COUNT; ++level) {
			if (st.NonlocalGraphLevels & (1u << level)) ++st.GraphVersions[level];
		}
		if (st.ChangedSubzoneBlocks.size() == st.LastWaveEdit || st.ChangedSubzoneBlocks.back() != block) {
			st.ChangedSubzoneBlocks.push_back(block);
		}
	}
}

void MTPathfinder::Notify_Map_Replaced(void)
{
	MTPathfinderState & st = State();
	st.GraphVersionStamp.fetch_add(1, std::memory_order_release);
	++st.MapResetEpoch;
	st.TickActive = false;
	st.SmoothTickActive = false;
	st.SmoothBatch = {};
	st.SmoothBatchPool.clear();
	st.CandidateKeys.clear();
	st.HouseRotationCursor.clear();
	st.HouseStartCursor = 0;
	st.LastSmoothFrame = -1;
	st.FootMemo.clear();
	st.NextRetainedDeferred.clear();
	g_LastBasicPathDeferred = false;
	MTFlowField::Notify_Map_Replaced();
}

static void Retire_Prediction(MTPathfinderState & st, SpeculativePathEntry & entry)
{
	if (entry.Foot != nullptr && !entry.Consumed) {
		++st.StatUnused;
		if (st.PendingUnconsumed > 0) --st.PendingUnconsumed;
	}
	entry.Foot = nullptr;
}

void MTPathfinder::Precompute_Tick_Paths(LogicClass & logic)
{
	End_Tick();
	auto & st = State();
	// One effective configuration snapshot drives both the activation gate and the batch builder.
	SmoothConfigSnapshot const smooth_cfg = Load_Effective_Smooth_Config(st);
	if (Smooth_Gate_Open(smooth_cfg)) {
		if (MapCellStride == 0) return;
		st.TickSmoothConfig = smooth_cfg;
		Precompute_Smooth_Tick_Paths(st, logic);
		return;
	}
	if (!MTRuntime::Is_Pathfinding_Active() || MapCellStride == 0 || logic.Count() < 2) return;

	Index_Logic(st, logic);
	st.TickLogic = &logic;
	st.ChangedSubzoneBlocks.clear();
	st.LastWaveEdit = 0;
	st.WaveEnd = 0;
	st.WaveDispatches = 0;
	st.ClearBatchTarget = 0;
	st.AvoidanceBatchTarget = 0;
	st.RollingHits = 0;
	st.RollingInvalidations = 0;
	st.PendingUnconsumed = 0;
	st.PrecomputedStride = MapCellStride;
	st.PlayBounds = Map.PlayRect;
	st.LocalBounds = Map.LocalRect;
	st.TickActive = true;
	g_TickCaller = true;
}

void MTPathfinder::End_Tick(void)
{
	auto & st = State();
	if (g_TickCaller && st.TickActive) {
		for (auto & entry : st.Entries) Retire_Prediction(st, entry);
	}
	st.TickActive = false;
	st.SmoothTickActive = false;
	st.SmoothBatch = {};
	st.CandidateKeys.clear();
	g_TickCaller = false;
	g_LastBasicPathDeferred = false;
}

static bool Crosses_Lifted_Mover(SpeculativePathEntry const & entry, Cell const & leader)
{
	// Longer searches can explore several cells to either side of their endpoints.
	int const length = std::max(abs(entry.Source.X - entry.Dest.X), abs(entry.Source.Y - entry.Dest.Y));
	int const pad = std::clamp(length / 5, 2, 8);
	return leader.X >= std::min(entry.Source.X, entry.Dest.X) - pad && leader.X <= std::max(entry.Source.X, entry.Dest.X) + pad
		&& leader.Y >= std::min(entry.Source.Y, entry.Dest.Y) - pad && leader.Y <= std::max(entry.Source.Y, entry.Dest.Y) + pad;
}

static void Compute_Prediction(SpeculativePathEntry & entry, WorkerAStarWorkspace & ws, Cell const * lifted_leader)
{
	auto & ctx = ws.Context;
	AStarMTContext::ThreadScope scope(&ctx);
	try {
		if (entry.Approach) {
			// The live mission independently selects NavCom before requesting a path to its final destination.
			ctx.Begin_Search(nullptr, nullptr);
			auto * cell = Hunt_Approach_Cell(entry, ws);
			if (!cell || ctx.UsedInvalidCell) return;
			entry.NavCom = cell;
			auto const dest_coord = cell->Destination_Coord(entry.Foot);
			entry.Dest = dest_coord.As_Cell();
			if (dest_coord == COORD_NONE || !Is_Search_Cell(entry.Dest) || entry.Source == entry.Dest
				|| !Prepare_Predicted_Destination(entry.Foot, entry.Dest, entry.RedirectTarget) || ctx.UsedInvalidCell
				|| (lifted_leader && Crosses_Lifted_Mover(entry, *lifted_leader))) return;
		}
		ctx.Begin_Search(entry.Foot, &entry.Inputs);
		ctx.SpeculativeCellBudget = Speculative_Cell_Budget(entry.Avoidance);
		entry.Mover = Capture_Mover(entry.Foot);
		Capture_Collision_Paths(entry.Foot, entry.Avoidance, entry.CollisionPaths);
		entry.ZoneEndpoints = Capture_Zone_Endpoints(entry.Foot, entry.Source, entry.Dest);
		if (entry.ZoneEndpoints.HierFrom != CELL_NONE && entry.ZoneEndpoints.HierTo != CELL_NONE
			&& Record_Collision_Tunnels(entry.CollisionPaths, ctx)) {
			ctx.GraphLevels = Traversed_Graph_Levels(entry.ZoneEndpoints);
			FacingType moves[MT_SPECULATIVE_MOVE_CAP];
			ws.Finder.Set_Move_Buffer_Cap(MT_SPECULATIVE_MOVE_CAP);
			auto * p = ws.Finder.Find_Path(entry.Source, entry.Dest, entry.Foot, moves, -1, MZONE_NONE, entry.Avoidance);
			entry.Found = p != nullptr;
			if (p != nullptr && !ctx.OverflowedMoveCap && !ctx.UsedInvalidCell) {
				entry.OutPath = *p;
				entry.Moves.assign(moves, moves + p->Length);
				entry.Heights.assign(p->Height, p->Height + p->Length);
			}
			entry.GraphLevels = ctx.GraphLevels;
			entry.Computed = !ctx.OverflowedMoveCap && !ctx.UsedInvalidCell;
		}
	} catch (SpeculativeCellLimit const &) {
		entry.BudgetDeferred = true;
	} catch (SerialPathRequired const &) {
		entry.Computed = false;
	}
	ctx.Recorded = nullptr;
	ctx.Clear_Predicted_Cells();
}

// Temporarily restores a lifted native unit onto its origin cell while planning follower paths.
struct RestoreLiftedLeaderScope {
	FootClass * FootPtr{nullptr};
	CellClass * CellPtr{nullptr};

	RestoreLiftedLeaderScope(FootClass * foot, Cell const & leader)
	{
		if (foot->IsDown || !Is_Native<UnitClass>(*foot) || foot->IsInLimbo || !foot->IsActive
			|| foot->IsOnBridge || foot->Next != nullptr || !foot->Occupies_Cells()
			|| foot->In_Which_Layer() != LAYER_GROUND || !Is_Search_Cell(leader)) {
			return;
		}
		CellClass & cell = Map[leader];
		if (cell.OccupierPtr != nullptr || cell.BridgeOccupierPtr != nullptr || cell.IsUnderBridge
			|| cell.Flag.Occupy.Vehicle) {
			return;
		}
		Coord const coord = foot->Get_Coord();
		if (Map.Get_Height_GL(coord) + BRIDGE_LEPTON_HEIGHT <= coord.Z) {
			return;
		}
		cell.OccupierPtr = foot;
		cell.Flag.Occupy.Vehicle = true;
		foot->IsDown = true;
		FootPtr = foot;
		CellPtr = &cell;
	}

	void Restore() noexcept
	{
		if (CellPtr != nullptr) {
			FootPtr->IsDown = false;
			CellPtr->OccupierPtr = nullptr;
			CellPtr->Flag.Occupy.Vehicle = false;
			FootPtr = nullptr;
			CellPtr = nullptr;
		}
	}

	~RestoreLiftedLeaderScope() { Restore(); }

	bool Active() const noexcept { return CellPtr != nullptr; }
};

static int Select_Wavefront_Batch_Target(MTPathfinderState & st, AStarClass::ObstacleAvoidanceType avoidance)
{
	int const workers = MTRuntime::Worker_Count();
	int const initial_clear = std::clamp(workers * 2, 8, 16);
	int const initial_avoid = std::clamp(workers * 2, 8, 16);
	if (st.WaveDispatches == 0) {
		st.ClearBatchTarget = initial_clear;
		st.AvoidanceBatchTarget = initial_avoid;
	} else {
		int const feedback = st.RollingHits + st.RollingInvalidations;
		if (feedback > 0 && st.RollingInvalidations * 2 > feedback) {
			st.ClearBatchTarget = std::max(initial_clear, st.ClearBatchTarget / 2);
			st.AvoidanceBatchTarget = std::max(std::clamp(workers, 4, 16), st.AvoidanceBatchTarget / 2);
			st.RollingHits = 0;
			st.RollingInvalidations = 0;
		} else if (st.RollingInvalidations == 0 || (feedback >= 4 && st.RollingHits >= st.RollingInvalidations)) {
			st.ClearBatchTarget = std::min(MT_MAX_BATCH, st.ClearBatchTarget + std::max(workers * 2, 8));
			st.AvoidanceBatchTarget = std::min(std::clamp(workers * 4, 16, 32), st.AvoidanceBatchTarget + std::max(workers, 4));
			st.RollingHits = 0;
			st.RollingInvalidations = 0;
		}
	}
	return avoidance == AStarClass::AVOIDANCE_NONE ? st.ClearBatchTarget : st.AvoidanceBatchTarget;
}

static bool Try_Wavefront_Path_At_Index(
	MTPathfinderState & st, int index, FootClass * foot, Cell const & source, Cell const & dest,
	FacingType * final_moves, int maxlen, AStarClass::ObstacleAvoidanceType avoidance, PathStruct *& out_path)
{
	auto & logic = *st.TickLogic;
	if (index < 0 || index >= logic.Count() || logic[index] != foot) return false;
	if (maxlen != MT_SPECULATIVE_MOVE_CAP || st.PlayBounds != Map.PlayRect || st.LocalBounds != Map.LocalRect) return false;
	if ((foot->RTTI != RTTI_UNIT && foot->RTTI != RTTI_INFANTRY) || !Read_Safe_Locomotor(foot)
		|| foot->TClass == nullptr || foot->House == nullptr || !Is_Search_Cell(source) || !Is_Search_Cell(dest)
		|| (foot->TClass->IsTrain && !Train_Start_Available(foot, source))) return false;

	Cell const leader = foot->Get_Cell();
	RestoreLiftedLeaderScope restored(foot, leader);

	SpeculativePathEntry * batch[MT_MAX_BATCH];
	int const target_batch = Select_Wavefront_Batch_Target(st, avoidance);
	int count = 1;
	int const indexed = std::min(logic.Count(), static_cast<int>(st.Order.size()));
	int const horizon = index + std::min(indexed - index, MT_MAX_SCAN_SLOTS);
	int const end = (st.PendingUnconsumed < (MT_CACHE_SLOTS * 3) / 4)
		? horizon
		: (index < st.WaveEnd ? std::min(horizon, st.WaveEnd) : horizon);
	int i = index + 1;
	for (; i < end && count < target_batch; ++i) {
		auto * obj = logic[i];
		if (obj == nullptr || st.Order[i].Object != obj || !obj->Is_Foot() || obj == foot) continue;
		auto & entry = st.Entries[i % MT_CACHE_SLOTS];
		// An out-of-order caller can reach a slot still owned by a pending prediction.
		if (entry.Foot == obj || (entry.Foot != nullptr && !entry.Consumed)) continue;
		PredictionScope scope;
		auto * follower = static_cast<FootClass *>(obj);
		bool const raw_dest_on_leader = restored.Active() && Read_Safe_Locomotor(follower)
			&& Coord(follower->Locomotion->Destination()).As_Cell() == leader;
		// Basic_Path puts the caller down again before its neighbor can consume a result.
		if (raw_dest_on_leader || !Will_Call_Find_Path(follower, entry) || scope.InvalidRead
			|| (restored.Active() ? (!entry.Approach && entry.Dest == leader)
				: (!foot->IsDown && (std::max(abs(entry.FootCell.X - leader.X), abs(entry.FootCell.Y - leader.Y)) <= 2
					|| (!entry.Approach && Crosses_Lifted_Mover(entry, leader)))))) {
			entry.Foot = nullptr;
			continue;
		}
		entry.GraphVersions = st.GraphVersions;
		entry.FirstGraphEdit = st.ChangedSubzoneBlocks.size();
		batch[count++] = &entry;
	}
	if (count < 2) return false;

	++st.WaveDispatches;
	st.PendingUnconsumed += (count - 1);
	st.WaveEnd = std::max(st.WaveEnd, i);
	st.LastWaveEdit = st.ChangedSubzoneBlocks.size();
	if (!st.DirectWorkspace) st.DirectWorkspace = std::make_unique<WorkerAStarWorkspace>();
	st.DirectWorkspace->Ensure_Synced(st.MapResetEpoch);
	bool direct = false;
	bool const leader_down = foot->IsDown || restored.Active();
	FootClass const * const direct_ignore = restored.Active() ? foot : nullptr;
	SearchFloatState const caller_env = SearchFloatState::Capture();
	MTMovingChainCache chains;
	std::atomic<int> non_native_worker{-1};
	std::exception_ptr worker_exception;
	std::atomic_flag has_worker_exception = ATOMIC_FLAG_INIT;
	MTRuntime::Parallel_For(count, 1, [&](int begin, int end, int worker_index) {
		try {
			SearchFloatScope rounding(caller_env);
			BatchChainScope chain_scope(chains);
			if (begin == 0) {
				// The live caller owns its move buffer. Keep its path and heights valid across the join.
				auto & ws = *st.DirectWorkspace;
				AStarMTContext::ThreadScope ctx_scope(&ws.Context);
				ws.Context.ActiveWorkerIndex = worker_index;
				ws.Context.NonNativeWorker = &non_native_worker;
				ws.Context.Begin_Search(direct_ignore, nullptr);
				ws.Finder.Set_Move_Buffer_Cap(maxlen);
				try {
					out_path = ws.Finder.Find_Path(source, dest, foot, final_moves, -1, MZONE_NONE, avoidance);
					direct = !ws.Context.UsedInvalidCell && !ws.Context.OverflowedMoveCap;
				} catch (SerialPathRequired const &) {}
				ws.Context.Clear_Predicted_Cells();
				ws.Context.NonNativeWorker = nullptr;
				ws.Context.ActiveWorkerIndex = -1;
				++begin;
			}
			if (begin < end) {
				auto & ws = Workspace_For_Dispatch(st.MapResetEpoch);
				ws.Context.ActiveWorkerIndex = worker_index;
				ws.Context.NonNativeWorker = &non_native_worker;
				for (int k = begin; k < end; ++k) Compute_Prediction(*batch[k], ws, leader_down ? nullptr : &leader);
				ws.Context.NonNativeWorker = nullptr;
				ws.Context.ActiveWorkerIndex = -1;
			}
		} catch (...) {
			if (!has_worker_exception.test_and_set(std::memory_order_acq_rel)) {
				worker_exception = std::current_exception();
			}
		}
	});
	restored.Restore();
	if (worker_exception) {
		std::rethrow_exception(worker_exception);
	}
	st.StatPrecomputed += count;
	++st.StatDirectDispatch;
	if (direct) ++st.StatDirect;
	return direct;
}

static bool Try_Consume_Cached_Path_At_Index(
	MTPathfinderState & st, int index, FootClass * foot, Cell const & source, Cell const & dest,
	FacingType * final_moves, int maxlen, int path_offset, AStarClass::ObstacleAvoidanceType avoidance,
	PathStruct *& out_path) try
{
	if (index < 0) return false;
	SpeculativePathEntry & entry = st.Entries[index % MT_CACHE_SLOTS];
	if (entry.Foot != foot || entry.Consumed) return false;
	entry.Consumed = true;
	if (st.PendingUnconsumed > 0) --st.PendingUnconsumed;
	if (!entry.Computed) {
		if (entry.BudgetDeferred) ++st.StatBudgetDeferred;
		return false;
	}
	PredictionScope validation;
	auto invalidate = [&]() {
		++st.RollingInvalidations;
		st.StatInvalidated.fetch_add(1, std::memory_order_relaxed);
		return false;
	};

	if (entry.Source != source || entry.Dest != dest || entry.PathOffset != path_offset || entry.Avoidance != avoidance
		|| !Read_Safe_Locomotor(foot) || maxlen != MT_SPECULATIVE_MOVE_CAP || st.PlayBounds != Map.PlayRect || st.LocalBounds != Map.LocalRect
		|| !Is_Search_Cell(entry.FootCell) || Cell_Contains_Mover(Map[entry.FootCell], foot)) {
		return invalidate();
	}

	Coord const live_head_to = (foot->Locomotion != nullptr) ? Coord(foot->Locomotion->Head_To_Coord()) : Coord(0, 0, 0);
	auto const live_allies = Capture_Allies(foot->House);
	double const live_threat_avoidance = foot->Threat_Avoidance_Value();
	TechnoClass const * const live_link0 = foot->HasAnyLink() ? foot->GetNthLinkConst(0) : nullptr;
	bool const completed_step = entry.PositionCoord != entry.HeadToCoord && entry.HeadToCoord != COORD_NONE
		&& foot->PositionCoord == entry.HeadToCoord && (live_head_to == foot->PositionCoord || live_head_to == COORD_NONE)
		&& (entry.Avoidance == AStarClass::AVOIDANCE_NONE || entry.FootCell == entry.Source)
		&& !foot->TClass->IsTrain;

	if (entry.House != foot->House
		|| entry.Mover != Capture_Mover(foot)
		|| entry.SlaveOwner != foot->SlaveOwner
		|| entry.RadioLink0 != live_link0
		|| entry.FootCell != foot->Get_Cell()
		|| entry.ParasiteVictimCell != Get_Parasite_Victim_Cell(foot)
		|| (!completed_step && (entry.PositionCoord != foot->PositionCoord || entry.HeadToCoord != live_head_to))
		|| (entry.NavCom != foot->NavCom && (entry.RedirectTarget == nullptr || entry.RedirectTarget != foot->NavCom))
		|| entry.TarCom != foot->TarCom
		|| (entry.Approach && (!foot->TarCom || !Is_Native<UnitClass>(*foot->TarCom)
			|| foot->TarCom->ID != entry.HuntTargetID || static_cast<UnitClass *>(foot->TarCom)->Position != entry.HuntTargetPosition))
		|| entry.ArchiveTarget != foot->ArchiveTarget
		|| entry.Mission != foot->Get_Mission()
		|| entry.Cloak != static_cast<int>(foot->Cloak)
		|| entry.HouseAllies != live_allies
		|| entry.ThreatAvoidance != live_threat_avoidance
		|| entry.Facing != foot->PrimaryFacing.Current().As_Dir8()
		|| entry.IsOnBridge != foot->IsOnBridge
		|| entry.IsInPlayfield != foot->IsInPlayfield
		|| entry.IsTethered != foot->IsTethered
		|| entry.IsIronCurtained != foot->IsIronCurtained()) {
		return invalidate();
	}

	for (int level = 0; level < SUBZONE_COUNT; ++level) {
		if ((entry.GraphLevels & (1u << level)) && entry.GraphVersions[level] != st.GraphVersions[level]) {
			return invalidate();
		}
	}
	if (!Is_Search_Cell(source) || !Is_Search_Cell(dest)
		|| Local_Graph_Changed(entry, st.ChangedSubzoneBlocks)
		|| !(entry.ZoneEndpoints == Capture_Zone_Endpoints(foot, source, dest))) {
		return invalidate();
	}

	for (MTZoneDependency const & dep : entry.Inputs.Zones) {
		if (dep.Index >= Map.CellZoneCount || Map.CellZones[dep.Index].ZoneID != dep.Zone
			|| std::memcmp(Map.CellSubzones[dep.Index].SubzoneID, dep.Subzones, sizeof(dep.Subzones)) != 0) {
			return invalidate();
		}
	}
	for (MTThreatDependency const & dep : entry.Inputs.Threats) {
		if (foot->House->Regions[dep.Region].Threat_Value() != dep.Value) {
			return invalidate();
		}
	}
	for (int missing : entry.Inputs.MissingCells) {
		if (Map.Array[missing] != nullptr) {
			return invalidate();
		}
	}
	for (MTPrunedCellDependency const & dep : entry.Inputs.PrunedCells) {
		CellClass const * const cell = Map.Array[dep.CellIndex];
		if (cell == nullptr || cell->Height != dep.Height
			|| static_cast<unsigned char>((cell->IsUnderBridge ? 1u : 0u) | ((cell->AdjacentObjectCount != 0) ? 2u : 0u)) != dep.Flags) {
			return invalidate();
		}
	}

	if (!Collect_Live_Occupiers(entry.Inputs, st.LiveOccupiers)) {
		return invalidate();
	}
	for (auto const & dep : entry.Inputs.Cells) {
		if (Capture_MT_Cell_Snapshot(Map.Array[dep.CellIndex], nullptr, entry.Inputs.WallOnlyOverlayData) != dep.Snapshot) {
			return invalidate();
		}
	}
	for (std::size_t i = 0; i < st.LiveOccupiers.size(); ++i) {
		auto const * object = st.LiveOccupiers[i];
		auto const & dep = entry.Inputs.Objects[i];
		if (Capture_MT_Object_Snapshot(object, foot) != dep.Snapshot
			|| (dep.MovingChain && (!object->Is_Foot() || *dep.MovingChain != Capture_Chain_State(*static_cast<FootClass const *>(object))))) {
			return invalidate();
		}
	}

	if (entry.Avoidance != AStarClass::AVOIDANCE_NONE) {
		Capture_Collision_Paths(foot, avoidance, st.LiveCollisionPaths);
		if (entry.CollisionPaths != st.LiveCollisionPaths) {
			return invalidate();
		}
	}
	if (validation.InvalidRead) {
		return invalidate();
	}

	if (!entry.Found) {
		out_path = nullptr;
		++st.RollingHits;
		st.StatHits.fetch_add(1, std::memory_order_relaxed);
		return true;
	}

	if (static_cast<int>(entry.Moves.size()) >= maxlen) {
		return invalidate();
	}

	std::memcpy(final_moves, entry.Moves.data(), entry.Moves.size() * sizeof(FacingType));
	entry.OutPath.Command = final_moves;
	entry.OutPath.Height = entry.Heights.empty() ? nullptr : entry.Heights.data();
	out_path = &entry.OutPath;
	++st.RollingHits;
	st.StatHits.fetch_add(1, std::memory_order_relaxed);
	return true;
} catch (SerialPathRequired const &) {
	++st.RollingInvalidations;
	st.StatInvalidated.fetch_add(1, std::memory_order_relaxed);
	return false;
}

static bool Try_Consume_Smooth_Path(
	MTPathfinderState & st,
	FootClass * foot,
	Cell const & source,
	Cell const & dest,
	FacingType * final_moves,
	int maxlen,
	int path_offset,
	AStarClass::ObstacleAvoidanceType avoidance,
	PathStruct *& out_path)
{
	if (st.PrecomputedStride != MapCellStride || st.PlayBounds != Map.PlayRect || st.LocalBounds != Map.LocalRect
		|| foot == nullptr || final_moves == nullptr || maxlen <= 0) {
		return false;
	}
	SmoothPathEntry * const entry = Find_Smooth_Entry(st, foot, foot->ID);
	if (entry == nullptr
		|| entry->Consumed
		|| !entry->Computed
		|| entry->JamCapped
		|| entry->Source != source
		|| entry->Dest != dest
		|| entry->PathOffset != path_offset
		|| entry->Avoidance != avoidance) {
		return false;
	}

	entry->Consumed = true;
	if (!entry->Found) {
		out_path = nullptr;
		st.StatHits.fetch_add(1, std::memory_order_relaxed);
		return true;
	}
	if (static_cast<int>(entry->Moves.size()) >= maxlen) {
		return false;
	}
	if (!entry->Moves.empty() && entry->Moves[0] >= FACING_FIRST && entry->Moves[0] < FACING_COUNT
		&& !Is_Search_Cell(Adjacent_Cell(source, entry->Moves[0]))) {
		return false;
	}

	std::memcpy(final_moves, entry->Moves.data(), entry->Moves.size() * sizeof(FacingType));
	entry->OutPath.Command = final_moves;
	entry->OutPath.Height = entry->Heights.empty() ? nullptr : entry->Heights.data();
	out_path = &entry->OutPath;
	st.StatHits.fetch_add(1, std::memory_order_relaxed);
	return true;
}

bool MTPathfinder::Try_Find_Path(
	FootClass * foot, Cell const & source, Cell const & dest, FacingType * final_moves, int maxlen,
	int path_offset, AStarClass::ObstacleAvoidanceType avoidance, PathStruct *& out_path)
{
	if (!g_TickCaller || MTRuntime::In_Parallel_Region()) return false;
	MTPathfinderState & st = State();
	if (st.SmoothTickActive) {
		if (Try_Consume_Smooth_Path(st, foot, source, dest, final_moves, maxlen, path_offset, avoidance, out_path)) {
			return true;
		}
		if (foot != nullptr && Is_Smooth_Queue_Supported_Mover(foot)
			&& Is_Search_Cell(source) && Is_Search_Cell(dest)
			&& (source != dest || ((foot->IsOnBridge != 0) != (Map[dest].IsUnderBridge != 0)))
			&& (!foot->TClass->IsTrain || Train_Start_Available(foot, source))) {
			st.StatSmoothSerialFallback.fetch_add(1, std::memory_order_relaxed);
		}
		return false;
	}
	if (!st.TickActive || st.PrecomputedStride != MapCellStride || foot == nullptr || final_moves == nullptr || maxlen <= 0) {
		return false;
	}
	int const index = Logic_Index(st, foot);
	if (index < 0) return false;
	return Try_Consume_Cached_Path_At_Index(st, index, foot, source, dest, final_moves, maxlen, path_offset, avoidance, out_path)
		|| Try_Wavefront_Path_At_Index(st, index, foot, source, dest, final_moves, maxlen, avoidance, out_path);
}

bool MTPathfinder::Try_Wavefront_Path(
	FootClass * foot, Cell const & source, Cell const & dest, FacingType * final_moves, int maxlen,
	int, AStarClass::ObstacleAvoidanceType avoidance, PathStruct *& out_path)
{
	if (!g_TickCaller || MTRuntime::In_Parallel_Region()) return false;
	auto & st = State();
	if (!st.TickActive || st.PrecomputedStride != MapCellStride || foot == nullptr || final_moves == nullptr) return false;
	int const index = Logic_Index(st, foot);
	return Try_Wavefront_Path_At_Index(st, index, foot, source, dest, final_moves, maxlen, avoidance, out_path);
}

bool MTPathfinder::Try_Consume_Cached_Path(
	FootClass * foot,
	Cell const & source,
	Cell const & dest,
	FacingType * final_moves,
	int maxlen,
	int path_offset,
	AStarClass::ObstacleAvoidanceType avoidance,
	PathStruct *& out_path)
{
	if (!g_TickCaller || MTRuntime::In_Parallel_Region()) return false;
	MTPathfinderState & st = State();
	if (!st.TickActive || st.PrecomputedStride != MapCellStride || foot == nullptr || final_moves == nullptr || maxlen <= 0) {
		return false;
	}
	int const index = Logic_Index(st, foot);
	return Try_Consume_Cached_Path_At_Index(st, index, foot, source, dest, final_moves, maxlen, path_offset, avoidance, out_path);
}

void MTPathfinder::Set_Test_Locomotor_Implementation(ILocomotion const * example)
{
	TestLocomotorVtable.store(Locomotor_Vtable(example), std::memory_order_relaxed);
}

static void Find_Batch_Path(AStarClass & finder, MTPathfinder::RawBatchRequest & req, FacingType * moves)
{
	bool const safe = req.Foot != nullptr && Is_Search_Cell(req.From) && Is_Search_Cell(req.To)
		&& (!req.Foot->TClass->IsTrain || Train_Start_Available(req.Foot, req.From));
	PathStruct * path = nullptr;
	if (safe) {
		try {
			path = finder.Find_Path(req.From, req.To, req.Foot, moves, -1, req.MZone, req.Avoidance);
		} catch (UnsafePathCell const &) {
			path = nullptr;
		}
	}
	req.Found = path != nullptr && path->Length > 0 && path->Length < MT_BATCH_MOVE_CAP;
	if (req.Found) {
		req.ResultPath = *path;
		req.Moves.assign(moves, moves + path->Length);
		req.Heights.assign(path->Height, path->Height + path->Length);
		req.ResultPath.Command = req.Moves.data();
		req.ResultPath.Height = req.Heights.data();
	} else {
		req.ResultPath = {};
		req.Moves.clear();
		req.Heights.clear();
	}
}

bool MTPathfinder::Execute_Parallel_Batch_For_Test(std::vector<RawBatchRequest> & requests, void (*before_dispatch)())
{
	if (requests.empty()) return true;
	if (MapCellStride == 0 || MTRuntime::In_Parallel_Region()) return false;

	// Keep live-map serial replay exclusive through the end of the batch.
	static std::mutex batch_mutex;
	std::lock_guard<std::mutex> lock(batch_mutex);
	MTPathfinderState & st = State();
	std::atomic<bool> serial{false};
	if (before_dispatch != nullptr) before_dispatch();
	SearchFloatState const caller_env = SearchFloatState::Capture();
	MTMovingChainCache chains;
	std::atomic<int> non_native_worker{-1};
	std::exception_ptr worker_exception;
	std::atomic_flag has_worker_exception = ATOMIC_FLAG_INIT;
	MTRuntime::Parallel_For(static_cast<int>(requests.size()), 1, [&](int begin, int end, int worker_index) {
		try {
			SearchFloatScope rounding(caller_env);
			BatchChainScope chain_scope(chains);
			WorkerAStarWorkspace & ws = Workspace_For_Dispatch(st.MapResetEpoch);
			AStarMTContext::ThreadScope ctx_scope(&ws.Context);
			ws.Context.ActiveWorkerIndex = worker_index;
			ws.Context.NonNativeWorker = &non_native_worker;
			ws.Finder.Set_Move_Buffer_Cap(MT_BATCH_MOVE_CAP);
			FacingType moves[MT_BATCH_MOVE_CAP];
			for (int idx = begin; idx < end; ++idx) {
				auto & req = requests[idx];
				TestChainHitScope hit_scope(req.SharedChainHits);
				req.WorkerIndex = worker_index;
				if (req.Foot == nullptr || !Read_Safe_Locomotor(req.Foot)) {
					serial.store(true, std::memory_order_relaxed);
					continue;
				}
				ws.Context.Begin_Search(req.Foot, nullptr);
				try {
					Find_Batch_Path(ws.Finder, req, moves);
				} catch (SerialPathRequired const &) {
					serial.store(true, std::memory_order_relaxed);
				}
				ws.Context.Clear_Predicted_Cells();
			}
			ws.Context.NonNativeWorker = nullptr;
			ws.Context.ActiveWorkerIndex = -1;
		} catch (...) {
			if (!has_worker_exception.test_and_set(std::memory_order_acq_rel)) {
				worker_exception = std::current_exception();
			}
		}
	});
	if (worker_exception) {
		std::rethrow_exception(worker_exception);
	}
	if (serial.load(std::memory_order_relaxed)) {
		// A custom locomotor may change state, so replay the batch on the caller in request order.
		WorkerAStarWorkspace & ws = Workspace_For_Dispatch(st.MapResetEpoch);
		ws.Finder.Set_Move_Buffer_Cap(MT_BATCH_MOVE_CAP);
		PredictionScope private_invalid_cell;
		FacingType moves[MT_BATCH_MOVE_CAP];
		for (auto & req : requests) {
			req.WorkerIndex = -1;
			req.SharedChainHits = 0;
			ws.Context.Begin_Search(req.Foot, nullptr);
			Find_Batch_Path(ws.Finder, req, moves);
			ws.Context.Clear_Predicted_Cells();
		}
	}
	return true;
}

std::uint64_t MTPathfinder::Stat_Precomputed_Count(void)
{
	return State().StatPrecomputed.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Direct_Dispatch_Count(void)
{
	return State().StatDirectDispatch.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Direct_Count(void)
{
	return State().StatDirect.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Unused_Count(void)
{
	return State().StatUnused.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Cache_Hit_Count(void)
{
	return State().StatHits.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Invalidated_Count(void)
{
	return State().StatInvalidated.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Budget_Deferred_Count(void)
{
	return State().StatBudgetDeferred.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Smooth_Batch_Count(void)
{
	return State().StatSmoothBatch.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Smooth_Deferred_Count(void)
{
	return State().StatSmoothDeferred.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Smooth_Jam_Capped_Count(void)
{
	return State().StatSmoothJamCapped.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Smooth_Serial_Fallback_Count(void)
{
	return State().StatSmoothSerialFallback.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Smooth_Serial_Replay_Count(void)
{
	return State().StatSmoothSerialReplay.load(std::memory_order_relaxed);
}

std::uint64_t MTPathfinder::Stat_Smooth_Negative_Deferred_Count(void)
{
	return State().StatSmoothNegativeDeferred.load(std::memory_order_relaxed);
}

void MTPathfinder::Reset_Stats(void)
{
	MTPathfinderState & st = State();
	st.StatPrecomputed.store(0, std::memory_order_relaxed);
	st.StatDirectDispatch.store(0, std::memory_order_relaxed);
	st.StatDirect.store(0, std::memory_order_relaxed);
	st.StatUnused.store(0, std::memory_order_relaxed);
	st.StatHits.store(0, std::memory_order_relaxed);
	st.StatInvalidated.store(0, std::memory_order_relaxed);
	st.StatBudgetDeferred.store(0, std::memory_order_relaxed);
	st.StatSmoothBatch.store(0, std::memory_order_relaxed);
	st.StatSmoothDeferred.store(0, std::memory_order_relaxed);
	st.StatSmoothJamCapped.store(0, std::memory_order_relaxed);
	st.StatSmoothSerialFallback.store(0, std::memory_order_relaxed);
	st.StatSmoothSerialReplay.store(0, std::memory_order_relaxed);
	st.StatSmoothNegativeDeferred.store(0, std::memory_order_relaxed);
}

#endif // RA2_MODERN_BUILD
