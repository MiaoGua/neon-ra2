// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#ifdef RA2_MODERN_BUILD

#include "_astar.h"
#include "astar.h"
#include "coord.h"
#include "facing.hh"
#include "mission.hh"

#include <atomic>
#include <cstdint>
#include <optional>
#include <vector>

class AbstractClass;
class CellClass;
class FootClass;
class HouseClass;
class INIClass;
struct ILocomotion;
class LogicClass;
struct MTLocalMovingChains;
class ObjectClass;
class ObjectTypeClass;
class TechnoClass;

// Captures cell occupancy and terrain state read during a speculative A* query.
struct MTCellSnapshot {
	Cell CellID{0, 0};
	int Height{0};
	int Overlay{0};
	int OverlayData{0};
	int Passability{0};
	int Land{0};
	int Tile{0};
	int Owner{0};
	int InfType{0};
	int BridgeInfType{0};
	short Tube{-1};
	Cell TubeEnter{0, 0};
	Cell TubeExit{0, 0};
	FacingType TubeDirection{FACING_NONE};
	unsigned char SubTile{0};
	unsigned char Ramp{0};
	unsigned char GroundFlags{0};
	unsigned char BridgeFlags{0};
	unsigned char ExtraFlags{0};
	bool HasAdjacentObject{false};

	bool operator==(MTCellSnapshot const &) const = default;
};

struct MTCellDependency {
	int CellIndex{0};
	MTCellSnapshot Snapshot{};
	std::size_t OccupierEnd[2]{};
};

// Records only the fields inspected before hierarchical subzone pruning rejects a cell.
struct MTPrunedCellDependency {
	int CellIndex{0};
	char Height{0};
	unsigned char Flags{0};
};

// Stores only blocker properties that can affect this mover's entry or movement cost.
struct MTObjectSnapshot {
	ObjectTypeClass const * Type{nullptr};
	Cell ObjectCell{0, 0};
	Cell PositionCell{0, 0};
	Cell CenterCell{0, 0};
	int Rtti{0};
	bool IsDown{false};
	bool OnGround{false};
	bool IsBeingWarpedOut{false};
	bool IsIronCurtained{false};
	bool IsAllied{false};
	bool IsDisguisedAsAlly{false};
	bool IsCloaked{false};
	bool IsMoving{false};
	bool HeadOn{false};
	bool MovingBlock{false};
	bool IsCrushable{false};
	bool VehicleThiefCanEnter{false};
	bool LinkedBuilding{false};
	bool BunkerOccupied{false};
	bool IsGateOpen{false};
	bool GateAllied{false};
	bool LaserFencePassable{false};
	bool FirestormActive{false};
	bool CanDestroyTerrain{false};

	bool operator==(MTObjectSnapshot const &) const = default;
};

struct MTObjectDependency {
	struct ChainState {
		AbstractClass const * NavCom;
		Cell FootCell;
		FacingType Facing;
		bool Stopped;
		bool OnBridge;
		bool operator==(ChainState const &) const = default;
	};
	std::uintptr_t Address{0};
	int ID{0};
	MTObjectSnapshot Snapshot{};
	std::optional<ChainState> MovingChain;
};

struct MTZoneDependency {
	int Index;
	unsigned short Zone;
	short Subzones[SUBZONE_COUNT];
};

struct MTThreatDependency {
	int Region;
	int Value;
};

struct MTPathDependencies {
	std::vector<MTCellDependency> Cells;
	std::vector<MTPrunedCellDependency> PrunedCells;
	std::vector<MTObjectDependency> Objects;
	std::vector<int> OccupierIndices;
	std::vector<MTZoneDependency> Zones;
	std::vector<int> MissingCells;
	std::vector<MTThreatDependency> Threats;
	bool WallOnlyOverlayData{false};
};

// Per-worker context isolating predicted-path flags, ignored self-occupier, and dependencies.
struct AStarMTContext {
	struct ThreadScope {
		AStarMTContext * Prev;
		explicit ThreadScope(AStarMTContext * ctx);
		~ThreadScope(void);
	};

	static AStarMTContext * Current(void);

	FootClass const * IgnoreFoot{nullptr};
	MTPathDependencies * Recorded{nullptr};
	bool OverflowedMoveCap{false};
	std::uint32_t CurrentStamp{1};
	std::vector<std::uint64_t> PredictedWords;
	std::vector<int> ToggledPredictedCells;
	std::vector<std::uint32_t> SeenCellStamps;
	std::vector<std::uint32_t> SeenPrunedStamps;
	std::vector<int> SeenObjects;
	std::vector<std::uint32_t> SeenZoneStamps;
	std::vector<std::uint32_t> SeenThreatStamps;
	unsigned int GraphLevels{0};
	bool RecordThreats{false};
	bool UsedInvalidCell{false};
	bool WallOnlyOverlayData{false};
	int ActiveWorkerIndex{-1};
	std::atomic<int> * NonNativeWorker{nullptr};
	std::size_t SpeculativeCellBudget{};
	int SmoothNodeBudget{0};
	int SmoothNodesExpanded{0};
	int SmoothMaxHierRetries{0};
	bool SmoothNodeCapHit{false};
	// Worker searches reject any occupant whose concrete class could run external code.
	bool StrictNativeOccupiers{false};

	AStarMTContext(void);

	void Begin_Search(FootClass const * ignore_foot, MTPathDependencies * output);
	void Toggle_Predicted_Cell(CellClass const * cell);
	bool Is_Predicted_Toggled(CellClass const * cell) const;
	void Clear_Predicted_Cells(void);
	int Record_Object(ObjectClass const * object);
	void Record_Cell(CellClass const * cell);
	void Record_Pruned_Cell(CellClass const * cell);
	void Record_Missing_Cell(int index);
	void Record_Cell_And_Neighbors(CellClass const * cell);
	void Record_Zone(int index);
	void Record_Threat(int region);
};

enum class MTNativeFootKind : unsigned char {
	None = 0,
	NativeFoot = 1,
	NativeUnit = 2,
};

MTNativeFootKind Classify_MT_Native_Foot(FootClass const * foot);
bool MT_Has_Safe_Native_Occupiers(CellClass const & cell);
bool MT_Is_Native_Building(ObjectClass const * object);
bool MT_Is_Native_Terrain(ObjectClass const * object);
bool MT_Is_Native_Foot_Object(ObjectClass const * object);
MTCellSnapshot Capture_MT_Cell_Snapshot(CellClass const * cell, FootClass const * ignore_foot, bool wall_only_overlay_data = false);
bool MT_Drive_Reaches_Start_Of_Move(FootClass * foot);
void MT_Drive_Capture_Foot_State(FootClass const * foot, bool & out_moving, bool & out_will_jump);

// Speculative parallel A* batch scheduler with exact dependency validation on consumption.
class MTPathfinder
{
public:
	class MovingChainScope {
		friend class MTPathfinder;
		MovingChainScope * Previous;
		FootClass const * Mover;
		MTLocalMovingChains * Local{nullptr};
		void const * MoverTable{};
		void const * LocomotorTable{};
		int BlocksUntilCache;
		bool Use_Local_Cache(CellClass const * cell);
		bool Serial_Chain_Clears(CellClass const * cell, bool bridge);
	public:
		explicit MovingChainScope(FootClass const * mover = nullptr);
		~MovingChainScope();
		bool Local_Cache_Active() const { return Local != nullptr; }
		bool Matches_Native_Mover(ObjectClass const * object) const;
		void Check_Serial_Occupiers(CellClass const * cell);
	};
	static bool Moving_Chain_Clears(CellClass const * cell, bool bridge, AStarMTContext * context);

	struct RawBatchRequest {
		Cell From;
		Cell To;
		FootClass * Foot;
		MZoneType MZone;
		AStarClass::ObstacleAvoidanceType Avoidance;
		int WorkerIndex{-1};
		bool Found;
		PathStruct ResultPath;
		std::vector<FacingType> Moves;
		std::vector<unsigned int> Heights;
		unsigned SharedChainHits{0};
	};

	enum class SmoothPrepResult : unsigned char {
		Bypass = 0,
		Ready = 1,
		Deferred = 2,
		CompletedTrue = 3,
		CompletedFalse = 4,
	};

	static void Configure_From_INI(INIClass const & ini);
	static void Set_Smooth_Scale_Mode(bool enabled);
	static bool Is_Smooth_Scale_Mode(void);
	static bool Is_Smooth_Scale_Active(void);
	static void Set_Smooth_Path_Quota(int quota);
	static int Smooth_Path_Quota(void);
	static void Set_Smooth_Jam_Max_Nodes(int max_nodes);
	static int Smooth_Jam_Max_Nodes(void);
	static void Set_Smooth_Flow_Field_Enabled(bool enabled);
	static bool Is_Smooth_Flow_Field_Enabled(void);
	static void Set_Allow_Multiplayer_Smooth_Scale(bool allow);
	static bool Allow_Multiplayer_Smooth_Scale(void);
	static std::uint32_t Smooth_Config_Hash(void);

	static SmoothPrepResult Prepare_Smooth_Basic_Path(
		FootClass * foot,
		Cell & cell,
		int path_offset,
		int avoidance,
		FacingType saved_path0,
		bool & skip_nearby_redirect);
	static bool Can_Fast_Defer_Waiting_Foot(FootClass const * foot, Cell const & dest, bool allow_parallel = false);
	static void Commit_Fast_Defer_Waiting_Foot(FootClass * foot, Cell const & dest, int avoidance = 0);
	static void Clear_Deferred_Path(void);
	static bool Consume_Deferred_Path(void);
	static void Assign_Smooth_Redirect_Destination(FootClass * foot, CellClass * target);
	static void Try_Assign_Redirect_Destination(FootClass * foot, Cell & cell, Cell const & nearby);

	static int Smooth_House_Rotation_Cursor(int house_id);
	static int Smooth_House_Start_Cursor(void);

	static std::uint64_t Graph_Version_Stamp(void) noexcept;
	static void Notify_Map_Reset(void);
	static void Notify_Subzone_Changed(int level, bool rebuilt = false);
	static void Notify_Subzone_Block_Changed(Cell const & cell);
	static void Notify_Map_Replaced(void);
	static bool Use_Private_Invalid_Cell(void);
	static void Precompute_Tick_Paths(LogicClass & logic);
	static void End_Tick(void);
	static Cell Nearby_Path_Destination(FootClass const * foot, Cell const & dest, bool & burrow);

	static bool Try_Find_Path(
		FootClass * foot, Cell const & source, Cell const & dest, FacingType * final_moves, int maxlen,
		int path_offset, AStarClass::ObstacleAvoidanceType avoidance, PathStruct *& out_path);

	static bool Try_Consume_Cached_Path(
		FootClass * foot,
		Cell const & source,
		Cell const & dest,
		FacingType * final_moves,
		int maxlen,
		int path_offset,
		AStarClass::ObstacleAvoidanceType avoidance,
		PathStruct *& out_path);

	static bool Try_Wavefront_Path(
		FootClass * foot, Cell const & source, Cell const & dest, FacingType * final_moves, int maxlen,
		int path_offset, AStarClass::ObstacleAvoidanceType avoidance, PathStruct *& out_path);

	// Returns false when a worker caller must defer the batch or the map is unavailable.
	static bool Execute_Parallel_Batch_For_Test(std::vector<RawBatchRequest> & requests, void (*before_dispatch)() = nullptr);
	static void Set_Test_Locomotor_Implementation(ILocomotion const * example);

	static std::uint64_t Stat_Precomputed_Count(void);
	static std::uint64_t Stat_Direct_Dispatch_Count(void);
	static std::uint64_t Stat_Direct_Count(void);
	static std::uint64_t Stat_Unused_Count(void);
	static std::uint64_t Stat_Cache_Hit_Count(void);
	static std::uint64_t Stat_Invalidated_Count(void);
	static std::uint64_t Stat_Budget_Deferred_Count(void);
	static std::uint64_t Stat_Smooth_Batch_Count(void);
	static std::uint64_t Stat_Smooth_Deferred_Count(void);
	static std::uint64_t Stat_Smooth_Jam_Capped_Count(void);
	static std::uint64_t Stat_Smooth_Serial_Fallback_Count(void);
	static std::uint64_t Stat_Smooth_Serial_Replay_Count(void);
	static std::uint64_t Stat_Smooth_Negative_Deferred_Count(void);
	static void Reset_Stats(void);
};

#endif // RA2_MODERN_BUILD
