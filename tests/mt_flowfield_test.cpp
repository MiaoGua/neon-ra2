// SPDX-License-Identifier: MIT
// Copyright 2026 ra2-decomp contributors

#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_flowfield.h"
#include "mt_pathfind.h"
#include "mt_runtime.h"

#include "_astar.h"
#include "_logic.h"
#include "_map.h"
#include "_rules.h"
#include "astar.h"
#include "building.h"
#include "builtype.h"
#include "cell.h"
#include "drive.h"
#include "globals.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "infatype.h"
#include "inline.h"
#include "logic.h"
#include "map.h"
#include "overtype.h"
#include "rules.h"
#include "scenario.h"
#include "session.h"
#include "terrain.h"
#include "terrtype.h"
#include "tube.h"
#include "unit.h"
#include "unittype.h"
#include "walk.h"

#include <algorithm>
#include <array>
#include <barrier>
#include <cfenv>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace {

#define FLOW_CHECK(cond, msg)                                                                   \
	do {                                                                                        \
		if (!(cond)) {                                                                          \
			std::fprintf(stderr, "[FAIL] %s (%s:%d)\n", (msg), __FILE__, __LINE__);             \
			return false;                                                                       \
		}                                                                                       \
	} while (0)

struct FlowTestArena {
	std::vector<std::unique_ptr<unsigned char[]>> RawBlocks;
	std::vector<FootClass *> RegisteredFeet;

	template<class T>
	T * Alloc()
	{
		auto & blk = RawBlocks.emplace_back(std::make_unique<unsigned char[]>(sizeof(T)));
		std::memset(blk.get(), 0, sizeof(T));
		return ::new (blk.get()) T(NoInitClass{});
	}

	UnitClass * Make_Unit(UnitTypeClass * type, HouseClass * house, int id, Cell pos)
	{
		UnitClass * u = Alloc<UnitClass>();
		u->Class = type;
		u->House = house;
		u->ID = id;
		u->AbstractFlags = 7;
		u->Strength = 400;
		u->IsActive = true;
		u->IsInLimbo = false;
		u->IsDown = true;
		u->IsInPlayfield = true;
		u->IsOccupyingCell = true;
		u->Layer = LAYER_GROUND;
		u->CurrentPath = PATH_NONE;
		u->CurrentMission = MISSION_MOVE;
		u->MissionQueue = MISSION_NONE;
		u->CurrentTube = -1;
		u->DeathCounter = -1;
		u->FiringSyncDelay = -1;
		u->Ammo = -1;
		u->ThreatAvoidanceCoefficient = 0.0;
		u->SpeedBias = 1.0;
		std::fill(std::begin(u->Path), std::end(u->Path), FACING_NONE);
		auto * drive = new DriveLocomotionClass;
		drive->Link_To_Object(u);
		u->Locomotion = static_cast<ILocomotion *>(drive);
		u->SetLinkCount(1);
		u->Position = Coord(pos);
		u->LastPathingCell = pos;
		u->PrimaryFacing.Set(DirType(FACING_E));
		u->PathDelay = CDTimerClass<FrameTimerClass>(0);
		u->TryTryAgain = FootClass::PATH_RETRY;
		RegisteredFeet.push_back(u);
		return u;
	}

	InfantryClass * Make_Infantry(InfantryTypeClass * type, HouseClass * house, int id, Cell pos)
	{
		InfantryClass * inf = Alloc<InfantryClass>();
		inf->Class = type;
		inf->House = house;
		inf->ID = id;
		inf->AbstractFlags = 7;
		inf->Strength = 100;
		inf->IsActive = true;
		inf->IsInLimbo = false;
		inf->IsDown = true;
		inf->IsInPlayfield = true;
		inf->IsOccupyingCell = true;
		inf->Layer = LAYER_GROUND;
		inf->CurrentPath = PATH_NONE;
		inf->CurrentMission = MISSION_MOVE;
		inf->MissionQueue = MISSION_NONE;
		inf->CurrentTube = -1;
		inf->Ammo = -1;
		inf->Fear = FEAR_NONE;
		inf->Doing = DO_NOTHING;
		inf->ThreatAvoidanceCoefficient = 0.0;
		inf->SpeedBias = 1.0;
		std::fill(std::begin(inf->Path), std::end(inf->Path), FACING_NONE);
		auto * walk = new WalkLocomotionClass;
		walk->Link_To_Object(inf);
		inf->Locomotion = static_cast<ILocomotion *>(walk);
		inf->SetLinkCount(1);
		inf->Position = Coord(pos);
		inf->LastPathingCell = pos;
		inf->PrimaryFacing.Set(DirType(FACING_E));
		inf->PathDelay = CDTimerClass<FrameTimerClass>(0);
		inf->TryTryAgain = FootClass::PATH_RETRY;
		RegisteredFeet.push_back(inf);
		return inf;
	}

	~FlowTestArena()
	{
		for (FootClass * f : RegisteredFeet) {
			Technos.Delete(f);
			Feet.Delete(f);
			if (f->RTTI == RTTI_UNIT) {
				Units.Delete(static_cast<UnitClass *>(f));
			} else if (f->RTTI == RTTI_INFANTRY) {
				Infantry.Delete(static_cast<InfantryClass *>(f));
			}
			f->Locomotion = nullptr;
			f->RadioLinks.Clear();
		}
	}
};

struct FlowWorldFixture {
	RulesClass LocalRules{NoInitClass{}};
	ScenarioClass LocalScen{NoInitClass{}};
	FlowTestArena Arena;
	HouseClass * House0{nullptr};
	HouseClass * House1{nullptr};
	UnitTypeClass * TrackType{nullptr};
	UnitTypeClass * CrusherType{nullptr};
	InfantryTypeClass * InfType{nullptr};
	std::vector<Cell> PlayableCells;
	Cell Origin{0, 0};

	bool Init()
	{
		std::memset(&LocalRules, 0, sizeof(LocalRules));
		LocalRules.CloseEnoughDistance = 256;
		LocalRules.PathDelay = 0.016;
		LocalRules.BlockagePathDelay = 0;
		LocalRules.HoverBob = 0.04;
		LocalRules.HoverHeight = 50;
		LocalRules.HoverDampen = 0.4;
		LocalRules.Gravity = 3;
		Rule = &LocalRules;

		std::memset(&LocalScen, 0, sizeof(LocalScen));
		Scen = &LocalScen;
		Frame = 10;

		Session.Type = GAME_NORMAL;
		Session.Play = false;
		Session.Record = false;

		for (int l = 0; l < LAND_COUNT; ++l) {
			for (int s = 0; s < SPEED_COUNT; ++s) {
				Ground[l].Cost[s] = 1.0f;
			}
			Ground[l].Build = false;
		}
		for (int s = 0; s < SPEED_COUNT; ++s) {
			Ground[LAND_ROCK].Cost[s] = 0.0f;
			Ground[LAND_WALL].Cost[s] = 1.0f;
			Ground[LAND_WATER].Cost[s] = (s == SPEED_FLOAT || s == SPEED_HOVER || s == SPEED_AMPHIBIOUS) ? 1.0f : 0.0f;
			Ground[LAND_ROAD].Cost[s] = 0.8f;
			Ground[LAND_ROUGH].Cost[s] = 1.25f;
		}

		Map.MapClass::One_Time();
		Map.Set_Map_Dimensions(Rect(0, 0, 96, 96), true, 0, false);
		Map.LocalRect = Rect(2, 2, 92, 88);
		Map.Fresh_Map();

		for (int y = 0; y < MAP_CELL_H; ++y) {
			for (int x = 0; x < MAP_CELL_W; ++x) {
				CellClass * c = Map.Array[x + y * MAP_CELL_W];
				if (c != nullptr) {
					c->IsPredictedPath = false;
					c->Land = LAND_CLEAR;
					c->Passability = PASSABLE_LAND;
					if (Map.In_Local_Radar(c->CellID, true)) {
						PlayableCells.push_back(c->CellID);
					}
				}
			}
		}
		FLOW_CHECK(PlayableCells.size() > 1200, "Initialized playable cells for flow-field suite");

		for (Cell const & c : PlayableCells) {
			if ((c.X & 7) == 0 && (c.Y & 7) == 0
				&& Map.In_Local_Radar(c + Cell(40, 0), true)
				&& Map.In_Local_Radar(c + Cell(0, 32), true)
				&& Map.In_Local_Radar(c + Cell(40, 32), true)
				&& Map.In_Local_Radar(c + Cell(-4, -4), true)) {
				Origin = c;
				break;
			}
		}
		FLOW_CHECK(Origin != Cell(0, 0), "Located aligned 32x24 playable test region");

		House0 = Arena.Alloc<HouseClass>();
		House0->Class = Arena.Alloc<HouseTypeClass>();
		House0->HeapID = static_cast<HousesType>(0);

		House1 = Arena.Alloc<HouseClass>();
		House1->Class = Arena.Alloc<HouseTypeClass>();
		House1->HeapID = static_cast<HousesType>(1);

		TrackType = Arena.Alloc<UnitTypeClass>();
		TrackType->MaxStrength = 400;
		TrackType->Speed = SPEED_TRACK;
		TrackType->MZone = MZONE_NORMAL;
		TrackType->MovementRestrictedTo = LAND_NONE;
		TrackType->MaxSpeed = static_cast<MPHType>(24);
		TrackType->ROT = 8;

		CrusherType = Arena.Alloc<UnitTypeClass>();
		CrusherType->MaxStrength = 500;
		CrusherType->Speed = SPEED_TRACK;
		CrusherType->MZone = MZONE_CRUSHER;
		CrusherType->IsCrusher = true;
		CrusherType->MovementRestrictedTo = LAND_NONE;
		CrusherType->MaxSpeed = static_cast<MPHType>(20);
		CrusherType->ROT = 8;

		InfType = Arena.Alloc<InfantryTypeClass>();
		InfType->MaxStrength = 100;
		InfType->Speed = SPEED_FOOT;
		InfType->MZone = MZONE_INFANTRY;
		InfType->MaxSpeed = static_cast<MPHType>(12);
		InfType->ROT = 8;

		Rebuild_Zones();
		return true;
	}

	void Rebuild_Zones()
	{
		for (int i = 0; i < Map.Array.Length(); ++i) {
			CellClass * c = Map.Array[i];
			if (c == nullptr) continue;
			if (c->Land == LAND_ROCK) {
				c->Passability = PASSABLE_BLOCKED;
			} else if (c->Land == LAND_WATER && !c->IsUnderBridge) {
				c->Passability = PASSABLE_WATER;
			} else if (c->Land == LAND_WALL && c->Overlay != OVERLAY_NONE
				&& c->Overlay < OverlayTypes.Count() && OverlayTypes[c->Overlay] != nullptr) {
				c->Passability = OverlayTypes[c->Overlay]->IsCrushable ? PASSABLE_CRUSH : PASSABLE_BLOCKED;
			} else {
				c->Passability = PASSABLE_LAND;
			}
			int const zi = Map.Get_Cell_Zone_Index(c->CellID);
			if (Map.CellZones != nullptr && zi >= 0 && zi < Map.CellZoneCount) {
				Map.CellZones[zi].Passability = c->Passability;
			}
		}
		Map.Zone_Reset();
		for (int sz = SUBZONE_COUNT - 1; sz >= 0; --sz) {
			Map.SubzoneTracking[sz].Clear();
			Map.Reset_Subzone(sz);
		}
		Search.Reset();
		MTFlowField::Notify_Map_Reset();
	}

	void Reset_Region(Cell top_left, int w, int h)
	{
		for (int dy = -2; dy <= h + 2; ++dy) {
			for (int dx = -2; dx <= w + 2; ++dx) {
				Cell const pos = top_left + Cell(dx, dy);
				int const idx = pos.X + pos.Y * MAP_CELL_W;
				if (idx < 0 || idx >= Map.Array.Length() || Map.Array[idx] == nullptr) continue;
				CellClass & c = *Map.Array[idx];
				c.Land = LAND_CLEAR;
				c.Passability = PASSABLE_LAND;
				c.Height = 0;
				c.Ramp = 0;
				c.Overlay = OVERLAY_NONE;
				c.OverlayData = 0;
				c.Flag.Composite = 0;
				c.InfType = HOUSE_NONE;
				c.BridgeInfType = HOUSE_NONE;
				c.IsUnderBridge = false;
				c.IsBridgeTraversable = false;
				c.OccupierPtr = nullptr;
				c.BridgeOccupierPtr = nullptr;
				c.Tube = -1;
			}
		}
	}

	~FlowWorldFixture()
	{
		Logic.Clear();
		MTPathfinder::End_Tick();
		MTFlowField::Shutdown();
		Scen = nullptr;
		Rule = nullptr;
	}
};

Cell Walk_Extracted_Path(Cell start, MTFlowRequest const & req)
{
	Cell cur = start;
	for (int i = 0; i < req.OutPath.Length - 1; ++i) {
		FacingType const f = req.Moves[i];
		if (f < FACING_FIRST || f >= FACING_COUNT) break;
		cur = Adjacent_Cell(cur, f);
	}
	return cur;
}

bool Test_FlowField_Eligibility_And_Cluster_Thresholds(FlowWorldFixture & world)
{
	std::printf("[FLOW 1] Cluster threshold (<8 vs >=8), DestZoneID partitioning, and exclusions...\n");
	world.Reset_Region(world.Origin, 30, 22);
	world.Rebuild_Zones();

	Cell const target_sector_base = world.Origin + Cell(16, 8);
	FLOW_CHECK((target_sector_base.X & 7) == 0 && (target_sector_base.Y & 7) == 0,
		"Target sector base aligns to an 8x8 sector boundary");

	std::vector<UnitClass *> units;
	for (int i = 0; i < 16; ++i) {
		Cell const src = world.Origin + Cell(1 + (i % 4), 2 + (i / 4) * 2);
		units.push_back(world.Arena.Make_Unit(world.TrackType, world.House0, 100 + i, src));
	}

	// Below threshold: 7 requests to the same 8x8 sector must leave Solved == false.
	{
		MTFlowField::Reset_Stats();
		std::vector<MTFlowRequest> reqs(7);
		for (int i = 0; i < 7; ++i) {
			reqs[i].Foot = units[i];
			reqs[i].Source = units[i]->Get_Cell();
			reqs[i].Dest = target_sector_base + Cell(3, 3);
		}
		MTFlowField::Solve_Batch(reqs.data(), static_cast<int>(reqs.size()));
		FLOW_CHECK(MTFlowField::Stat_Clusters_Built() == 0 && MTFlowField::Stat_Requests_Solved() == 0,
			"Cluster with < 8 requests does not build a flow field");
		for (auto const & r : reqs) {
			FLOW_CHECK(!r.Solved, "Request below cluster threshold stays unsolved for per-unit A*");
		}
	}

	// At/above threshold: 12 requests + 4 ineligible requests in one batch.
	{
		MTFlowField::Reset_Stats();
		std::vector<MTFlowRequest> reqs(16);
		for (int i = 0; i < 16; ++i) {
			reqs[i].Foot = units[i];
			reqs[i].Source = units[i]->Get_Cell();
			reqs[i].Dest = target_sector_base + Cell(2 + (i % 3), 2 + ((i / 3) % 3));
		}
		reqs[12].PathOffset = 1;
		reqs[13].Avoidance = AStarClass::AVOIDANCE_HARD;
		units[14]->ThreatAvoidanceCoefficient = 1.5;
		units[15]->IsOnBridge = true;

		MTFlowField::Solve_Batch(reqs.data(), static_cast<int>(reqs.size()));
		units[14]->ThreatAvoidanceCoefficient = 0.0;
		units[15]->IsOnBridge = false;

		FLOW_CHECK(MTFlowField::Stat_Clusters_Built() == 1 && MTFlowField::Stat_Requests_Solved() == 12,
			"Exactly 12 eligible requests solve via 1 flow-field cluster while 4 ineligible requests skip");
		for (int i = 0; i < 12; ++i) {
			FLOW_CHECK(reqs[i].Solved && reqs[i].OutPath.Length >= 2 && reqs[i].OutPath.Length <= 24,
				"Solved request emits bounded PathStruct within CONQUER_PATH_MAX");
			FLOW_CHECK(reqs[i].Moves[reqs[i].OutPath.Length - 1] == FACING_NONE && reqs[i].OutPath.Cost > 0,
				"Solved request terminates with FACING_NONE and positive terrain cost");
		}
		for (int i = 12; i < 16; ++i) {
			FLOW_CHECK(!reqs[i].Solved, "Ineligible request is excluded cleanly");
		}
	}

	// Enclose the northern half of the 8x8 destination sector in a closed rock courtyard.
	Cell const box_min = world.Origin + Cell(1, 8);
	Cell const box_max = target_sector_base + Cell(6, 3);
	for (int x = box_min.X; x <= box_max.X; ++x) {
		Map[Cell(x, box_min.Y)].Land = LAND_ROCK;
		Map[Cell(x, box_max.Y)].Land = LAND_ROCK;
	}
	for (int y = box_min.Y; y <= box_max.Y; ++y) {
		Map[Cell(box_min.X, y)].Land = LAND_ROCK;
		Map[Cell(box_max.X, y)].Land = LAND_ROCK;
	}
	world.Rebuild_Zones();

	Cell const north_goal = target_sector_base + Cell(3, 1);
	Cell const south_goal = target_sector_base + Cell(3, 6);
	FLOW_CHECK((north_goal.X >> 3) == (south_goal.X >> 3) && (north_goal.Y >> 3) == (south_goal.Y >> 3),
		"North and south goals share the exact same 8x8 sector coordinates");
	FLOW_CHECK(Map.Get_Cell_Zone(&north_goal, MZONE_NORMAL, false) != Map.Get_Cell_Zone(&south_goal, MZONE_NORMAL, false),
		"Closed rock courtyard splits the 8x8 sector into two distinct DestZoneIDs");

	{
		MTFlowField::Reset_Stats();
		std::vector<MTFlowRequest> split_reqs(16);
		for (int i = 0; i < 8; ++i) {
			Cell const n_src = world.Origin + Cell(2 + i, 9);
			units[i]->Position = Coord(n_src);
			split_reqs[i].Foot = units[i];
			split_reqs[i].Source = n_src;
			split_reqs[i].Dest = north_goal;

			Cell const s_src = world.Origin + Cell(2 + i, 13);
			units[8 + i]->Position = Coord(s_src);
			split_reqs[8 + i].Foot = units[8 + i];
			split_reqs[8 + i].Source = s_src;
			split_reqs[8 + i].Dest = south_goal;
		}
		MTFlowField::Solve_Batch(split_reqs.data(), static_cast<int>(split_reqs.size()));
		FLOW_CHECK(MTFlowField::Stat_Clusters_Built() == 2 && MTFlowField::Stat_Requests_Solved() == 16,
			"Same 8x8 sector with two disconnected DestZoneIDs partitions into 2 separate clusters");
		for (int i = 0; i < 8; ++i) {
			Cell const end_n = Walk_Extracted_Path(split_reqs[i].Source, split_reqs[i]);
			Cell const end_s = Walk_Extracted_Path(split_reqs[8 + i].Source, split_reqs[8 + i]);
			FLOW_CHECK(end_n.Y < box_max.Y && end_s.Y > box_max.Y,
				"Neither partitioned cluster crosses the impassable rock divider");
		}
	}

	std::printf("  PASS\n");
	return true;
}

bool Test_FlowField_Passability_Parity(FlowWorldFixture & world)
{
	std::printf("[FLOW 2] Cliff/ramp uphill+downhill, water, wall, crate, building, and tree parity...\n");
	world.Reset_Region(world.Origin, 30, 22);

	int const saved_overlays = OverlayTypes.Count();
	auto * hard_wall = world.Arena.Alloc<OverlayTypeClass>();
	hard_wall->IsWall = true;
	hard_wall->IsCrushable = false;
	hard_wall->DamageLevels = 2;
	OverlayTypes.Add(hard_wall);
	OverlayType const hard_wall_id = static_cast<OverlayType>(OverlayTypes.Count() - 1);

	auto * crate_ov = world.Arena.Alloc<OverlayTypeClass>();
	crate_ov->IsCrate = true;
	OverlayTypes.Add(crate_ov);
	OverlayType const crate_ov_id = static_cast<OverlayType>(OverlayTypes.Count() - 1);

	// Raised plateau at x = 8..14, y = 2..18 (Height = 1), cliff (Height = 2) at y = 5, ramp only at y = 10.
	for (int y = 2; y <= 18; ++y) {
		for (int x = 8; x <= 14; ++x) {
			CellClass & c = Map[world.Origin + Cell(x, y)];
			c.Height = 1;
			c.Ramp = 0;
		}
	}
	Map[world.Origin + Cell(8, 5)].Height = 2;
	Map[world.Origin + Cell(8, 5)].Ramp = 1;
	// Seal north/south bypasses so every path must climb onto and descend off the plateau via ramps.
	for (int y = 0; y <= 1; ++y) {
		Map[world.Origin + Cell(11, y)].Land = LAND_WATER;
	}
	for (int y = 19; y <= 22; ++y) {
		Map[world.Origin + Cell(11, y)].Land = LAND_ROCK;
	}
	// West ramp (uphill 0 -> 1) at (7,10)->(8,10), east ramp (downhill 1 -> 0) at (14,10)->(15,10).
	Map[world.Origin + Cell(7, 10)].Ramp = 1;
	Map[world.Origin + Cell(8, 10)].Ramp = 1;
	Map[world.Origin + Cell(14, 10)].Ramp = 1;
	Map[world.Origin + Cell(15, 10)].Ramp = 1;

	// Place building, crate, and uncrushable wall obstacles along the straight east line y = 10 after the ramp.
	auto * btype = world.Arena.Alloc<BuildingTypeClass>();
	auto * bldg = world.Arena.Alloc<BuildingClass>();
	bldg->ID = 9001;
	bldg->AbstractFlags = 3;
	bldg->Class = btype;
	bldg->House = world.House1;
	bldg->IsActive = true;
	bldg->IsDown = true;
	bldg->Position = Coord(world.Origin + Cell(17, 10));
	Map[world.Origin + Cell(17, 10)].OccupierPtr = bldg;

	Map[world.Origin + Cell(17, 9)].Overlay = crate_ov_id;
	Map[world.Origin + Cell(17, 11)].Overlay = hard_wall_id;
	Map[world.Origin + Cell(17, 11)].Land = LAND_WALL;

	world.Rebuild_Zones();

	Cell const goal = world.Origin + Cell(21, 10);
	std::vector<UnitClass *> tanks;
	std::vector<MTFlowRequest> reqs(10);
	for (int i = 0; i < 10; ++i) {
		Cell const src = world.Origin + Cell(2 + (i % 2), 6 + (i / 2) * 2);
		UnitClass * u = world.Arena.Make_Unit(world.TrackType, world.House0, 200 + i, src);
		tanks.push_back(u);
		reqs[i].Foot = u;
		reqs[i].Source = src;
		reqs[i].Dest = goal;
	}

	MTFlowField::Reset_Stats();
	MTFlowField::Solve_Batch(reqs.data(), static_cast<int>(reqs.size()));
	FLOW_CHECK(MTFlowField::Stat_Requests_Solved() == 10, "All 10 tanks solved uphill+downhill plateau route");

	for (int i = 0; i < 10; ++i) {
		Cell cur = reqs[i].Source;
		bool used_west_ramp = false;
		for (int s = 0; s < reqs[i].OutPath.Length - 1; ++s) {
			FacingType const dir = reqs[i].Moves[s];
			Cell const nxt = Adjacent_Cell(cur, dir);
			int const cur_h = Map[cur].Height;
			MoveType const mv = tanks[i]->Can_Enter_Cell(&Map[nxt], dir, cur_h, nullptr, false);
			FLOW_CHECK(mv == MOVE_OK || mv == MOVE_MOVING_BLOCK || mv == MOVE_TEMP,
				"Every flow-field step satisfies Can_Enter_Cell across cliffs, ramps, buildings, walls, and crates");
			if (nxt == Cell(world.Origin + Cell(8, 10))) {
				used_west_ramp = true;
			}
			cur = nxt;
		}
		FLOW_CHECK(used_west_ramp, "Plateau climb routes strictly through the valid ramp cell");
	}

	// TerrainClass tree parity: blocks vehicles unconditionally, allows infantry unless all 5 sub-cells occupied.
	world.Reset_Region(world.Origin, 30, 22);
	auto * ttype = world.Arena.Alloc<TerrainTypeClass>();
	auto * tree = world.Arena.Alloc<TerrainClass>();
	tree->ID = 9002;
	tree->AbstractFlags = 1;
	tree->Class = ttype;
	tree->IsActive = true;
	tree->IsDown = true;

	// Enclose the east target inside a rock room whose sole 1-cell doorway is choke = (10, 10).
	Cell const choke = world.Origin + Cell(10, 10);
	for (int x = 10; x <= 20; ++x) {
		Map[world.Origin + Cell(x, 6)].Land = LAND_ROCK;
		Map[world.Origin + Cell(x, 14)].Land = LAND_ROCK;
	}
	for (int y = 6; y <= 14; ++y) {
		if (y != 10) {
			Map[world.Origin + Cell(10, y)].Land = LAND_ROCK;
		}
		Map[world.Origin + Cell(20, y)].Land = LAND_ROCK;
	}
	tree->Position = Coord(choke);
	Map[choke].OccupierPtr = tree;
	Map[choke].Flag.Composite = 0x08u; // Partial tree flag: infantry passable, vehicle blocked.
	world.Rebuild_Zones();

	{
		std::vector<MTFlowRequest> tank_reqs(8);
		std::vector<MTFlowRequest> inf_reqs(8);
		for (int i = 0; i < 8; ++i) {
			Cell const src = world.Origin + Cell(4 + (i % 2), 8 + (i / 2));
			tanks[i]->Position = Coord(src);
			tank_reqs[i].Foot = tanks[i];
			tank_reqs[i].Source = src;
			tank_reqs[i].Dest = world.Origin + Cell(16, 10);

			InfantryClass * inf = world.Arena.Make_Infantry(world.InfType, world.House0, 300 + i, src);
			inf_reqs[i].Foot = inf;
			inf_reqs[i].Source = src;
			inf_reqs[i].Dest = world.Origin + Cell(16, 10);
		}

		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(tank_reqs.data(), 8);
		FLOW_CHECK(MTFlowField::Stat_Requests_Solved() == 0, "TerrainClass tree choke blocks vehicle flow field");

		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(inf_reqs.data(), 8);
		FLOW_CHECK(MTFlowField::Stat_Requests_Solved() == 8, "Partial sub-cell TerrainClass tree allows infantry flow field");

		Map[choke].Flag.Composite = 0x1Cu; // All tree sub-cell bits occupied: blocks infantry too.
		MTFlowField::Notify_Map_Reset();
		for (auto & r : inf_reqs) r.Solved = false;
		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(inf_reqs.data(), 8);
		FLOW_CHECK(MTFlowField::Stat_Requests_Solved() == 0, "Full sub-cell TerrainClass tree blocks infantry flow field");
	}

	while (OverlayTypes.Count() > saved_overlays) {
		OverlayTypes.Delete_Index(OverlayTypes.Count() - 1);
	}
	std::printf("  PASS\n");
	return true;
}

bool Test_FlowField_Special_Shortcuts_Fallback(FlowWorldFixture & world)
{
	std::printf("[FLOW 3] FLOW_FLAG_USES_SPECIAL fallback for bridge, tunnel, crushable wall, and gate...\n");
	int const saved_overlays = OverlayTypes.Count();
	auto * crush_wall = world.Arena.Alloc<OverlayTypeClass>();
	crush_wall->IsWall = true;
	crush_wall->IsCrushable = true;
	crush_wall->DamageLevels = 2;
	OverlayTypes.Add(crush_wall);
	OverlayType const crush_wall_id = static_cast<OverlayType>(OverlayTypes.Count() - 1);

	auto make_north_south_wall = [&](LandType barrier_land) {
		for (int y = -2; y <= 25; ++y) {
			Cell const pos = world.Origin + Cell(12, y);
			int const idx = pos.X + pos.Y * MAP_CELL_W;
			if (idx >= 0 && idx < Map.Array.Length() && Map.Array[idx] != nullptr) {
				Map[pos].Land = barrier_land;
			}
		}
	};

	// 1. High bridge across water channel x = 12 (with distant overland detour at y > 25).
	world.Reset_Region(world.Origin, 32, 28);
	make_north_south_wall(LAND_WATER);
	{
		CellClass & br = Map[world.Origin + Cell(12, 10)];
		br.IsUnderBridge = true;
		br.IsBridgeTraversable = true;
		br.Height = static_cast<char>(br.Height - BRIDGE_CELL_HEIGHT);
	}
	world.Rebuild_Zones();

	std::vector<UnitClass *> movers;
	for (int i = 0; i < 16; ++i) {
		movers.push_back(world.Arena.Make_Unit(world.CrusherType, world.House0, 400 + i, world.Origin + Cell(2, 2)));
	}

	{
		Cell const east_goal = world.Origin + Cell(18, 10);
		std::vector<MTFlowRequest> reqs(16);
		for (int i = 0; i < 8; ++i) {
			Cell const west_src = world.Origin + Cell(3 + (i % 2), 8 + (i / 2));
			movers[i]->Position = Coord(west_src);
			reqs[i].Foot = movers[i];
			reqs[i].Source = west_src;
			reqs[i].Dest = east_goal;

			Cell const east_src = world.Origin + Cell(26 + (i % 2), 8 + (i / 2));
			movers[8 + i]->Position = Coord(east_src);
			reqs[8 + i].Foot = movers[8 + i];
			reqs[8 + i].Source = east_src;
			reqs[8 + i].Dest = east_goal;
		}
		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(reqs.data(), 16);
		FLOW_CHECK(MTFlowField::Stat_Fallback_Special() == 8 && MTFlowField::Stat_Requests_Solved() == 8,
			"Cross-bridge requests fall back via FLOW_FLAG_USES_SPECIAL while same-bank requests solve directly");
		for (int i = 0; i < 8; ++i) {
			FLOW_CHECK(!reqs[i].Solved && reqs[8 + i].Solved,
				"Exact per-unit split between bridge fallback and pure ground acceleration");
		}
	}

	// 2. Crushable wall choke for MZONE_CRUSHER triggers FLOW_FLAG_USES_SPECIAL fallback.
	world.Reset_Region(world.Origin, 32, 28);
	make_north_south_wall(LAND_ROCK);
	Map[world.Origin + Cell(12, 10)].Overlay = crush_wall_id;
	Map[world.Origin + Cell(12, 10)].Land = LAND_WALL;
	world.Rebuild_Zones();
	{
		std::vector<MTFlowRequest> reqs(8);
		for (int i = 0; i < 8; ++i) {
			Cell const src = world.Origin + Cell(4 + (i % 2), 8 + (i / 2));
			movers[i]->Position = Coord(src);
			reqs[i].Foot = movers[i];
			reqs[i].Source = src;
			reqs[i].Dest = world.Origin + Cell(18, 10);
		}
		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(reqs.data(), 8);
		FLOW_CHECK(MTFlowField::Stat_Fallback_Special() == 8 && MTFlowField::Stat_Requests_Solved() == 0,
			"Crushable wall shortcut propagates FLOW_FLAG_USES_SPECIAL and falls back to A*");
	}

	// 3. Gate building choke triggers FLOW_FLAG_USES_SPECIAL fallback.
	world.Reset_Region(world.Origin, 32, 28);
	auto * gate_type = world.Arena.Alloc<BuildingTypeClass>();
	gate_type->IsGate = true;
	auto * gate_bldg = world.Arena.Alloc<BuildingClass>();
	gate_bldg->ID = 9003;
	gate_bldg->AbstractFlags = 3;
	gate_bldg->Class = gate_type;
	gate_bldg->House = world.House0;
	gate_bldg->IsActive = true;
	gate_bldg->IsDown = true;
	gate_bldg->Position = Coord(world.Origin + Cell(12, 10));
	make_north_south_wall(LAND_ROCK);
	Map[world.Origin + Cell(12, 10)].Land = LAND_CLEAR;
	Map[world.Origin + Cell(12, 10)].OccupierPtr = gate_bldg;
	world.Rebuild_Zones();
	{
		std::vector<MTFlowRequest> reqs(8);
		for (int i = 0; i < 8; ++i) {
			Cell const src = world.Origin + Cell(4 + (i % 2), 8 + (i / 2));
			movers[i]->Position = Coord(src);
			reqs[i].Foot = movers[i];
			reqs[i].Source = src;
			reqs[i].Dest = world.Origin + Cell(18, 10);
		}
		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(reqs.data(), 8);
		FLOW_CHECK(MTFlowField::Stat_Fallback_Special() == 8,
			"Gate building propagates FLOW_FLAG_USES_SPECIAL and falls back to A*");
	}

	// 4. Bidirectional TubeClass tunnel shortcut triggers FLOW_FLAG_USES_SPECIAL fallback.
	world.Reset_Region(world.Origin, 32, 28);
	make_north_south_wall(LAND_ROCK);
	{
		TubeClass t_in(world.Origin + Cell(8, 10), FACING_E);
		t_in.Exit = world.Origin + Cell(16, 10);
		TubeClass t_out(world.Origin + Cell(16, 10), FACING_W);
		t_out.Exit = world.Origin + Cell(8, 10);
		world.Rebuild_Zones();

		std::vector<MTFlowRequest> reqs(8);
		for (int i = 0; i < 8; ++i) {
			Cell const src = world.Origin + Cell(4 + (i % 2), 8 + (i / 2));
			movers[i]->Position = Coord(src);
			reqs[i].Foot = movers[i];
			reqs[i].Source = src;
			reqs[i].Dest = world.Origin + Cell(20, 10);
		}
		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(reqs.data(), 8);
		FLOW_CHECK(MTFlowField::Stat_Fallback_Special() == 8 && MTFlowField::Stat_Requests_Solved() == 0,
			"Tunnel TubeClass shortcut propagates FLOW_FLAG_USES_SPECIAL so A* emits FACING_COUNT");
	}
	world.Reset_Region(world.Origin, 32, 28);

	while (OverlayTypes.Count() > saved_overlays) {
		OverlayTypes.Delete_Index(OverlayTypes.Count() - 1);
	}
	std::printf("  PASS\n");
	return true;
}

bool Test_FlowField_Dynamic_Sidestep_And_Local_Goal_Arrival(FlowWorldFixture & world)
{
	std::printf("[FLOW 4] Dynamic 1-2 cell sidestep with 2-step lookahead and <=6-cell exact goal arrival...\n");
	world.Reset_Region(world.Origin, 30, 22);

	Cell const sector_base = world.Origin + Cell(16, 8);
	// Place a local rock pocket inside the destination 8x8 sector so centroid != individual goals.
	Map[sector_base + Cell(4, 3)].Land = LAND_ROCK;
	Map[sector_base + Cell(4, 4)].Land = LAND_ROCK;
	world.Rebuild_Zones();

	// Part A: Dynamic stationary blocker directly ahead of 8 movers at x = 6, with a 1-cell dead-end trap above.
	UnitClass * blocker = world.Arena.Make_Unit(world.TrackType, world.House0, 599, world.Origin + Cell(6, 10));
	blocker->NavCom = nullptr;
	blocker->Speed = 0.0;
	blocker->Path[0] = FACING_NONE;
	Map[world.Origin + Cell(6, 10)].OccupierPtr = blocker;
	Map[world.Origin + Cell(6, 10)].Flag.Occupy.Vehicle = true;

	// Dead-end pocket at (6, 9): all forward neighbors (6, 8), (7, 8), (7, 9), and (7, 10) are blocked.
	UnitClass * trap1 = world.Arena.Make_Unit(world.TrackType, world.House0, 598, world.Origin + Cell(7, 9));
	UnitClass * trap2 = world.Arena.Make_Unit(world.TrackType, world.House0, 597, world.Origin + Cell(7, 8));
	UnitClass * trap3 = world.Arena.Make_Unit(world.TrackType, world.House0, 596, world.Origin + Cell(6, 8));
	UnitClass * trap4 = world.Arena.Make_Unit(world.TrackType, world.House0, 595, world.Origin + Cell(7, 10));
	for (UnitClass * t : {trap1, trap2, trap3, trap4}) {
		t->NavCom = nullptr;
		t->Speed = 0.0;
		t->Path[0] = FACING_NONE;
		Map[t->Get_Cell()].OccupierPtr = t;
		Map[t->Get_Cell()].Flag.Occupy.Vehicle = true;
	}

	std::vector<UnitClass *> squad;
	std::vector<MTFlowRequest> reqs(10);
	for (int i = 0; i < 10; ++i) {
		Cell const src = (i == 0)
			? (world.Origin + Cell(5, 10))
			: (world.Origin + Cell(3 + (i % 2), 8 + (i / 2)));
		UnitClass * u = world.Arena.Make_Unit(world.TrackType, world.House0, 500 + i, src);
		squad.push_back(u);
		reqs[i].Foot = u;
		reqs[i].Source = src;
		reqs[i].Dest = sector_base + Cell(5, 3);
	}

	MTFlowField::Reset_Stats();
	MTFlowField::Solve_Batch(reqs.data(), 10);
	FLOW_CHECK(reqs[0].Solved && reqs[0].OutPath.Length >= 3, "Blocked leader solved a sidestep flow path");
	Cell const first_step = Adjacent_Cell(reqs[0].Source, reqs[0].Moves[0]);
	FLOW_CHECK(first_step != Cell(world.Origin + Cell(6, 10)) && first_step != Cell(world.Origin + Cell(6, 9))
		&& squad[0]->Can_Enter_Cell(&Map[first_step], reqs[0].Moves[0], 0, nullptr, false) == MOVE_OK,
		"2-step lookahead sidesteps both the immediate vehicle blocker and the 1-cell dead-end pocket");

	for (UnitClass * t : {blocker, trap1, trap2, trap3, trap4}) {
		Map[t->Get_Cell()].OccupierPtr = nullptr;
		Map[t->Get_Cell()].Flag.Occupy.Vehicle = false;
	}

	// Part B: 10 units approach 10 distinct individual goals inside the same 8x8 sector and finish via Run_Local_AStar.
	Cell const distinct_goals[10] = {
		sector_base + Cell(2, 1), sector_base + Cell(3, 1), sector_base + Cell(5, 1), sector_base + Cell(6, 2),
		sector_base + Cell(6, 5), sector_base + Cell(5, 6), sector_base + Cell(3, 6), sector_base + Cell(2, 5),
		sector_base + Cell(3, 2), sector_base + Cell(5, 4)
	};
	for (int i = 0; i < 10; ++i) {
		Cell const near_src = sector_base + Cell(-6, 1 + (i % 6));
		squad[i]->Position = Coord(near_src);
		reqs[i] = MTFlowRequest{};
		reqs[i].Foot = squad[i];
		reqs[i].Source = near_src;
		reqs[i].Dest = distinct_goals[i];
	}
	MTFlowField::Reset_Stats();
	MTFlowField::Solve_Batch(reqs.data(), 10);
	FLOW_CHECK(MTFlowField::Stat_Requests_Solved() == 10 && MTFlowField::Stat_Fallback_Local() == 0,
		"All 10 near-goal requests solve via Run_Local_AStar with 0 local fallbacks");
	for (int i = 0; i < 10; ++i) {
		Cell const arrived = Walk_Extracted_Path(reqs[i].Source, reqs[i]);
		FLOW_CHECK(arrived == distinct_goals[i],
			"Run_Local_AStar guides each unit to its exact individual Dest cell despite sector rock obstacles");
	}

	std::printf("  PASS\n");
	return true;
}

bool Test_FlowField_MultiTick_Zero_Oscillation_And_Worker_Determinism(FlowWorldFixture & world)
{
	std::printf("[FLOW 5] Multi-tick S-corridor zero oscillation and 1/4/8-worker bit-exactness...\n");
	world.Reset_Region(world.Origin, 35, 25);

	// Construct a walled 34x24 S-corridor forcing every unit around x=10 (gap y=3..5) and x=18 (gap y=16..18).
	for (int x = 0; x <= 33; ++x) {
		Map[world.Origin + Cell(x, 0)].Land = LAND_ROCK;
		Map[world.Origin + Cell(x, 23)].Land = LAND_ROCK;
	}
	for (int y = 0; y <= 23; ++y) {
		Map[world.Origin + Cell(0, y)].Land = LAND_ROCK;
		Map[world.Origin + Cell(33, y)].Land = LAND_ROCK;
		if (y < 3 || y > 5) {
			Map[world.Origin + Cell(10, y)].Land = LAND_ROCK;
		}
		if (y < 16 || y > 18) {
			Map[world.Origin + Cell(18, y)].Land = LAND_ROCK;
		}
	}
	world.Rebuild_Zones();

	int const count = 24;
	std::vector<UnitClass *> movers;
	std::vector<Cell> initial_pos(static_cast<std::size_t>(count));
	std::vector<Cell> goals(static_cast<std::size_t>(count));
	Cell const goal_sector_north = world.Origin + Cell(24, 8);
	Cell const goal_sector_south = world.Origin + Cell(24, 16);
	for (int i = 0; i < count; ++i) {
		initial_pos[static_cast<std::size_t>(i)] = world.Origin + Cell(2 + (i % 4), 4 + (i / 4) * 2);
		int const local_idx = i % 12;
		Cell const base = (i < 12) ? goal_sector_north : goal_sector_south;
		goals[static_cast<std::size_t>(i)] = base + Cell(1 + (local_idx % 4) * 2, 1 + (local_idx / 4) * 2);
		movers.push_back(world.Arena.Make_Unit(
			world.TrackType, world.House0, 700 + i, initial_pos[static_cast<std::size_t>(i)]));
	}

	struct RunRecord {
		std::vector<Cell> FinalCells;
		std::vector<FacingType> FirstTickMoves;
		std::vector<int> FirstTickCosts;
		std::uint64_t Clusters{0};
		std::uint64_t Solved{0};
		std::uint64_t Nodes{0};
	};

	auto run_simulation = [&](int workers, RunRecord & out) -> bool {
		MTRuntime::Configure(workers, false, true);
		if (workers > 1) {
			std::barrier sync(workers);
			MTRuntime::Parallel_For(workers, 1, [&](int, int, int w) {
				if (w > 0) {
					std::fesetround(FE_UPWARD);
#ifdef _M_IX86
					unsigned applied = 0;
					__control87_2(_RC_UP, _MCW_RC, &applied, &applied);
#else
					_controlfp(_RC_UP, _MCW_RC);
#endif
				}
				sync.arrive_and_wait();
			});
		}

		for (Cell const & p : world.PlayableCells) {
			Map[p].OccupierPtr = nullptr;
			Map[p].Flag.Occupy.Vehicle = false;
		}
		for (int i = 0; i < count; ++i) {
			Cell const start = initial_pos[static_cast<std::size_t>(i)];
			movers[i]->Position = Coord(start);
			movers[i]->LastPathingCell = start;
			movers[i]->NavCom = &Map[goals[static_cast<std::size_t>(i)]];
			movers[i]->Speed = 0.5;
			std::fill(std::begin(movers[i]->Path), std::end(movers[i]->Path), FACING_NONE);
			Map[start].OccupierPtr = movers[i];
			Map[start].Flag.Occupy.Vehicle = true;
		}

		MTFlowField::Notify_Map_Reset();
		MTFlowField::Reset_Stats();

		std::vector<std::array<Cell, 3>> history(static_cast<std::size_t>(count));
		std::vector<int> hist_len(static_cast<std::size_t>(count), 0);

		for (int tick = 0; tick < 110; ++tick) {
			std::vector<MTFlowRequest> reqs;
			std::vector<int> req_unit;
			for (int i = 0; i < count; ++i) {
				Cell const cur = movers[i]->Get_Cell();
				if (cur == goals[static_cast<std::size_t>(i)]) continue;
				FacingType const cur_step = movers[i]->Path[0];
				bool needs_path = (cur_step == FACING_NONE);
				bool blocked_repath = false;
				if (!needs_path) {
					Cell const planned = Adjacent_Cell(cur, cur_step);
					if (Map[planned].OccupierPtr != nullptr
						|| movers[i]->Can_Enter_Cell(&Map[planned], cur_step, 0, nullptr, false) != MOVE_OK) {
						needs_path = true;
						blocked_repath = true;
					}
				}
				if (needs_path) {
					MTFlowRequest r{};
					r.Foot = movers[i];
					r.Source = cur;
					r.Dest = goals[static_cast<std::size_t>(i)];
					r.Avoidance = blocked_repath ? AStarClass::AVOIDANCE_SOFT : AStarClass::AVOIDANCE_NONE;
					reqs.push_back(r);
					req_unit.push_back(i);
				}
			}

			if (!reqs.empty()) {
				MTFlowField::Solve_Batch(reqs.data(), static_cast<int>(reqs.size()));
				if (tick == 0) {
					for (auto const & r : reqs) {
						out.FirstTickCosts.push_back(r.Solved ? r.OutPath.Cost : -1);
						for (int m = 0; m < r.OutPath.Length; ++m) {
							out.FirstTickMoves.push_back(r.Moves[m]);
						}
					}
				}
				for (std::size_t r = 0; r < reqs.size(); ++r) {
					int const u_idx = req_unit[r];
					UnitClass * const u = movers[u_idx];
					std::fill(std::begin(u->Path), std::end(u->Path), FACING_NONE);
					if (reqs[r].Solved && reqs[r].OutPath.Length >= 2) {
						int const copy_len = std::min<int>(reqs[r].OutPath.Length, CONQUER_PATH_MAX);
						std::memcpy(u->Path, reqs[r].Moves, static_cast<std::size_t>(copy_len) * sizeof(FacingType));
					} else {
						Cell const cur = u->Get_Cell();
						Map[cur].OccupierPtr = nullptr;
						Map[cur].Flag.Occupy.Vehicle = false;
						FacingType astar_moves[2000];
						PathStruct * p = Search.Find_Path(
							cur, goals[static_cast<std::size_t>(u_idx)], u, astar_moves, -1, MZONE_NONE,
							reqs[r].Avoidance != AStarClass::AVOIDANCE_NONE
								? AStarClass::AVOIDANCE_HARD
								: AStarClass::AVOIDANCE_NONE);
						Map[cur].OccupierPtr = u;
						Map[cur].Flag.Occupy.Vehicle = true;
						if (p != nullptr && p->Length >= 2) {
							int const copy_len = std::min<int>(p->Length - 1, CONQUER_PATH_MAX - 1);
							std::memcpy(u->Path, p->Command, static_cast<std::size_t>(copy_len) * sizeof(FacingType));
							u->Path[copy_len] = FACING_NONE;
						}
					}
				}
			}

			bool any_remaining = false;
			for (int i = 0; i < count; ++i) {
				UnitClass * const u = movers[i];
				Cell const cur = u->Get_Cell();
				if (cur == goals[static_cast<std::size_t>(i)]) continue;
				any_remaining = true;
				FacingType const step = u->Path[0];
				if (step < FACING_FIRST || step >= FACING_COUNT) continue;
				Cell const nxt = Adjacent_Cell(cur, step);
				if (Map[nxt].OccupierPtr == nullptr
					&& u->Can_Enter_Cell(&Map[nxt], step, 0, nullptr, false) == MOVE_OK) {
					Map[cur].OccupierPtr = nullptr;
					Map[cur].Flag.Occupy.Vehicle = false;
					u->Position = Coord(nxt);
					u->LastPathingCell = nxt;
					u->PrimaryFacing.Set(DirType(step));
					Map[nxt].OccupierPtr = u;
					Map[nxt].Flag.Occupy.Vehicle = true;
					std::memmove(&u->Path[0], &u->Path[1], (CONQUER_PATH_MAX - 1) * sizeof(FacingType));
					u->Path[CONQUER_PATH_MAX - 1] = FACING_NONE;
					if (nxt == goals[static_cast<std::size_t>(i)]) {
						u->NavCom = nullptr;
						u->Speed = 0.0;
						u->Path[0] = FACING_NONE;
						Map[nxt].OccupierPtr = nullptr;
						Map[nxt].Flag.Occupy.Vehicle = false;
					}

					auto & h = history[static_cast<std::size_t>(i)];
					int & hl = hist_len[static_cast<std::size_t>(i)];
					if (hl >= 2) {
						FLOW_CHECK(nxt != h[static_cast<std::size_t>((hl - 2) % 3)],
							"Unit never exhibits 2-cycle cell oscillation while following flow field");
					}
					h[static_cast<std::size_t>(hl % 3)] = nxt;
					++hl;
				}
			}
			if (!any_remaining) break;
		}

		out.Clusters = MTFlowField::Stat_Clusters_Built();
		out.Solved = MTFlowField::Stat_Requests_Solved();
		out.Nodes = MTFlowField::Stat_Nodes_Settled();
		FLOW_CHECK(out.Clusters >= 1 && out.Solved >= 24,
			"Flow field solved the initial 24-unit cluster plus congestion repaths");
		out.FinalCells.resize(static_cast<std::size_t>(count));
		for (int i = 0; i < count; ++i) {
			out.FinalCells[static_cast<std::size_t>(i)] = movers[i]->Get_Cell();
			FLOW_CHECK(out.FinalCells[static_cast<std::size_t>(i)] == goals[static_cast<std::size_t>(i)],
				"Every unit traversed the 2-baffle S-corridor to its exact goal cell");
		}

		if (workers > 1) {
			std::barrier sync(workers);
			MTRuntime::Parallel_For(workers, 1, [&](int, int, int w) {
				if (w > 0) {
					std::fesetround(FE_TONEAREST);
#ifdef _M_IX86
					unsigned applied = 0;
					__control87_2(_RC_NEAR, _MCW_RC, &applied, &applied);
#else
					_controlfp(_RC_NEAR, _MCW_RC);
#endif
				}
				sync.arrive_and_wait();
			});
		}
		return true;
	};

	RunRecord rec1, rec4, rec8;
	FLOW_CHECK(run_simulation(1, rec1), "1-worker S-corridor flow-field simulation succeeded");
	FLOW_CHECK(run_simulation(4, rec4), "4-worker S-corridor flow-field simulation succeeded");
	FLOW_CHECK(run_simulation(8, rec8), "8-worker S-corridor flow-field simulation succeeded");

	FLOW_CHECK(rec1.FirstTickMoves == rec4.FirstTickMoves && rec1.FirstTickMoves == rec8.FirstTickMoves
		&& rec1.FirstTickCosts == rec4.FirstTickCosts && rec1.FirstTickCosts == rec8.FirstTickCosts,
		"First-tick extracted flow paths and costs are 100% bit-identical across 1, 4, and 8 workers");
	FLOW_CHECK(rec1.FinalCells == rec4.FinalCells && rec1.FinalCells == rec8.FinalCells
		&& rec1.Clusters == rec4.Clusters && rec1.Clusters == rec8.Clusters
		&& rec1.Solved == rec4.Solved && rec1.Solved == rec8.Solved
		&& rec1.Nodes == rec4.Nodes && rec1.Nodes == rec8.Nodes,
		"Multi-tick final positions and flow-field stats are 100% bit-identical across 1, 4, and 8 workers");

	std::printf("  PASS (clusters=%llu solved=%llu settled=%llu)\n",
		static_cast<unsigned long long>(rec1.Clusters),
		static_cast<unsigned long long>(rec1.Solved),
		static_cast<unsigned long long>(rec1.Nodes));
	return true;
}

bool Test_FlowField_Step4_Occupied_Enemy_And_Local_AStar_Special(FlowWorldFixture & world)
{
	std::printf("[FLOW 6] Step 4+ impassable enemy occupier guard & terminal 20x20 special-cell fallback...\n");
	world.Reset_Region(world.Origin, 32, 22);
	world.Rebuild_Zones();

	// Part A1: Open-field enemy unit at step 5 (beyond steps < 3) for unarmed non-crushing vehicles.
	Cell const enemy_cell = world.Origin + Cell(8, 10);
	UnitClass * enemy_blocker = world.Arena.Make_Unit(world.TrackType, world.House1, 9600, enemy_cell);
	Map[enemy_cell].OccupierPtr = enemy_blocker;
	Map[enemy_cell].Flag.Occupy.Vehicle = true;

	Cell const goal = world.Origin + Cell(18, 10);
	std::vector<UnitClass *> unarmed;
	std::vector<MTFlowRequest> reqs(8);
	for (int i = 0; i < 8; ++i) {
		Cell const src = world.Origin + Cell(2 + (i & 1), 8 + (i >> 1));
		UnitClass * u = world.Arena.Make_Unit(world.TrackType, world.House0, 9610 + i, src);
		unarmed.push_back(u);
		reqs[i].Foot = u;
		reqs[i].Source = src;
		reqs[i].Dest = goal;
	}

	MTFlowField::Reset_Stats();
	MTFlowField::Solve_Batch(reqs.data(), static_cast<int>(reqs.size()));
	FLOW_CHECK(MTFlowField::Stat_Clusters_Built() == 1 && MTFlowField::Stat_Requests_Solved() == 8,
		"Cluster of 8 unarmed vehicles solves around step-5 enemy unit");
	for (int i = 0; i < 8; ++i) {
		Cell cur = reqs[i].Source;
		for (int s = 0; s < reqs[i].OutPath.Length - 1; ++s) {
			FacingType const dir = reqs[i].Moves[s];
			Cell const nxt = Adjacent_Cell(cur, dir);
			MoveType const mv = unarmed[i]->Can_Enter_Cell(&Map[nxt], dir, Map[cur].Height, nullptr, false);
			FLOW_CHECK(nxt != enemy_cell && (mv == MOVE_OK || mv == MOVE_MOVING_BLOCK || mv == MOVE_TEMP),
				"No extracted flow step (including step 4+) enters an impassable enemy-occupied cell");
			cur = nxt;
		}
	}

	// Part A2: 1-cell rock choke plugged at step 5 by an impassable enemy unit terminates prefix before enemy_cell.
	for (int dx = 2; dx <= 16; ++dx) {
		Map[world.Origin + Cell(dx, 9)].Land = LAND_ROCK;
		Map[world.Origin + Cell(dx, 11)].Land = LAND_ROCK;
	}
	world.Rebuild_Zones();
	Map[enemy_cell].OccupierPtr = enemy_blocker;
	Map[enemy_cell].Flag.Occupy.Vehicle = true;

	Cell const choke_src = world.Origin + Cell(3, 10);
	unarmed[0]->Position = Coord(choke_src);
	reqs[0] = MTFlowRequest{};
	reqs[0].Foot = unarmed[0];
	reqs[0].Source = choke_src;
	reqs[0].Dest = goal;
	for (int i = 1; i < 8; ++i) {
		Cell const src = world.Origin + Cell(2 + (i & 3), 13 + (i >> 2));
		unarmed[i]->Position = Coord(src);
		reqs[i] = MTFlowRequest{};
		reqs[i].Foot = unarmed[i];
		reqs[i].Source = src;
		reqs[i].Dest = goal;
	}
	MTFlowField::Reset_Stats();
	MTFlowField::Solve_Batch(reqs.data(), static_cast<int>(reqs.size()));
	FLOW_CHECK(MTFlowField::Stat_Clusters_Built() == 1 && reqs[0].Solved,
		"All 8 choke cluster requests are eligible and the choke mover solves a prefix");
	{
		Cell cur = choke_src;
		for (int s = 0; s < reqs[0].OutPath.Length - 1; ++s) {
			FacingType const dir = reqs[0].Moves[s];
			Cell const nxt = Adjacent_Cell(cur, dir);
			MoveType const mv = unarmed[0]->Can_Enter_Cell(&Map[nxt], dir, Map[cur].Height, nullptr, false);
			FLOW_CHECK(nxt != enemy_cell && mv != MOVE_NO,
				"Choke prefix terminates cleanly before impassable step-5 enemy occupier");
			cur = nxt;
		}
		FLOW_CHECK(cur == world.Origin + Cell(7, 10),
			"Choke prefix advances four steps and stops at (7, 10) immediately before (8, 10)");
	}

	// Part B: Terminal 20x20 Run_Local_AStar hands crushable-wall shortcut to queue A*, while keeping pure ground routes.
	world.Reset_Region(world.Origin, 32, 22);
	int const saved_overlays = OverlayTypes.Count();
	auto * crush_wall = world.Arena.Alloc<OverlayTypeClass>();
	crush_wall->IsWall = true;
	crush_wall->IsCrushable = true;
	crush_wall->DamageLevels = 1;
	OverlayTypes.Add(crush_wall);
	OverlayType const crush_wall_id = static_cast<OverlayType>(OverlayTypes.Count() - 1);

	for (int dy = 5; dy <= 15; ++dy) {
		if (dy == 10) {
			Map[world.Origin + Cell(17, dy)].Overlay = crush_wall_id;
			Map[world.Origin + Cell(17, dy)].Land = LAND_WALL;
		} else if (dy != 11) {
			Map[world.Origin + Cell(17, dy)].Land = LAND_ROCK;
		}
	}
	world.Rebuild_Zones();

	Cell const wall_goal = world.Origin + Cell(20, 10);
	std::vector<MTFlowRequest> crush_reqs(8);
	for (int i = 0; i < 8; ++i) {
		Cell const src = world.Origin + Cell(8 + (i & 1), 9 + (i >> 1));
		UnitClass * u = world.Arena.Make_Unit(world.CrusherType, world.House0, 9630 + i, src);
		crush_reqs[i].Foot = u;
		crush_reqs[i].Source = src;
		crush_reqs[i].Dest = wall_goal;
	}

	// When open gap (17, 11) is clear (282u < 300u), terminal 20x20 A* succeeds along pure ground.
	MTFlowField::Reset_Stats();
	MTFlowField::Solve_Batch(crush_reqs.data(), static_cast<int>(crush_reqs.size()));
	FLOW_CHECK(MTFlowField::Stat_Requests_Solved() == 8 && MTFlowField::Stat_Fallback_Special() == 0,
		"Terminal 20x20 A* keeps pure-ground route when adjacent special cell is not chosen");

	// Plug the open gap (17, 11) with an allied stationary vehicle (+400u) so crushing (17, 10) wins only inside 20x20 A*.
	Cell const gap_cell = world.Origin + Cell(17, 11);
	UnitClass * allied_plug = world.Arena.Make_Unit(world.CrusherType, world.House0, 9699, gap_cell);
	Map[gap_cell].OccupierPtr = allied_plug;
	Map[gap_cell].Flag.Occupy.Vehicle = true;

	MTFlowField::Reset_Stats();
	MTFlowField::Solve_Batch(crush_reqs.data(), static_cast<int>(crush_reqs.size()));
	FLOW_CHECK(MTFlowField::Stat_Fallback_Special() == 8 && MTFlowField::Stat_Requests_Solved() == 0,
		"Terminal 20x20 A* flags FallbackSpecial when shortest terminal route traverses a crushable wall");

	Map[gap_cell].OccupierPtr = nullptr;
	Map[gap_cell].Flag.Occupy.Vehicle = false;
	while (OverlayTypes.Count() > saved_overlays) {
		OverlayTypes.Delete_Index(OverlayTypes.Count() - 1);
	}

	// Part C: Multi-goal cluster in one 8x8 sector where 1 member's terminal 20x20 route crosses a bridge over water.
	world.Reset_Region(world.Origin, 32, 22);
	Cell const near_goal = Cell(static_cast<short>(((world.Origin.X + 16) & ~7) + 1), static_cast<short>(((world.Origin.Y + 8) & ~7) + 2));
	Cell const far_goal = near_goal + Cell(3, 0);
	for (int dy = -6; dy <= 6; ++dy) {
		if (dy == 5) continue;
		Cell const water_c = near_goal + Cell(2, static_cast<short>(dy));
		Map[water_c].Land = LAND_WATER;
	}
	{
		CellClass & br = Map[near_goal + Cell(2, 0)];
		br.IsUnderBridge = true;
		br.IsBridgeTraversable = true;
		br.Height = static_cast<char>(br.Height - BRIDGE_CELL_HEIGHT);
	}
	world.Rebuild_Zones();

	std::vector<MTFlowRequest> bridge_reqs(8);
	for (int i = 0; i < 8; ++i) {
		Cell const src = near_goal + Cell(static_cast<short>(-10 + (i & 1)), static_cast<short>(-1 + (i >> 1)));
		UnitClass * u = world.Arena.Make_Unit(world.TrackType, world.House0, 9700 + i, src);
		bridge_reqs[i].Foot = u;
		bridge_reqs[i].Source = src;
		bridge_reqs[i].Dest = (i == 7) ? far_goal : near_goal;
	}
	MTFlowField::Reset_Stats();
	MTFlowField::Solve_Batch(bridge_reqs.data(), static_cast<int>(bridge_reqs.size()));
	FLOW_CHECK(MTFlowField::Stat_Clusters_Built() == 1 && !bridge_reqs[7].Solved && MTFlowField::Stat_Fallback_Special() >= 1,
		"Terminal 20x20 A* flags FallbackSpecial when a multi-goal cluster member crosses a bridge over water");

	// Part D: Multi-goal cluster with Chebyshev-priced diagonal tunnel (1,0)->(5,4) cost 741 beating ordinary 846.
	world.Reset_Region(world.Origin, 32, 22);
	{
		Cell const seed_goal = Cell(static_cast<short>(((world.Origin.X + 16) & ~7) + 1), static_cast<short>(((world.Origin.Y + 8) & ~7) + 1));
		Cell const tunnel_goal = seed_goal + Cell(6, 6);
		TubeClass diag_tube(seed_goal + Cell(1, 0), FACING_SE);
		diag_tube.Exit = seed_goal + Cell(5, 4);
		world.Rebuild_Zones();

		std::vector<MTFlowRequest> tube_reqs(8);
		for (int i = 0; i < 8; ++i) {
			Cell const src = seed_goal + Cell(static_cast<short>(-10 + (i & 1)), static_cast<short>(i >> 1));
			UnitClass * u = world.Arena.Make_Unit(world.TrackType, world.House0, 9720 + i, src);
			tube_reqs[i].Foot = u;
			tube_reqs[i].Source = src;
			tube_reqs[i].Dest = (i == 7) ? tunnel_goal : seed_goal;
		}
		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(tube_reqs.data(), static_cast<int>(tube_reqs.size()));
		FLOW_CHECK(MTFlowField::Stat_Clusters_Built() == 1
			&& MTFlowField::Stat_Requests_Solved() == 7
			&& MTFlowField::Stat_Fallback_Special() == 1
			&& !tube_reqs[7].Solved,
			"Terminal 20x20 Chebyshev A* discovers cheaper diagonal tunnel (741 < 846) and returns FallbackSpecial");
	}

	// Part E: Terminal 20x20 A* enforces Can_Reach_Ground_Forward for infantry across >4-level cliff drops.
	world.Reset_Region(world.Origin, 32, 22);
	{
		Cell const high_goal = Cell(static_cast<short>(((world.Origin.X + 16) & ~7) + 1), static_cast<short>(((world.Origin.Y + 8) & ~7) + 2));
		Cell const low_goal = high_goal + Cell(3, 0);
		for (int dx = 2; dx <= 6; ++dx) {
			for (int dy = -2; dy <= 2; ++dy) {
				Cell const low_c = high_goal + Cell(static_cast<short>(dx), static_cast<short>(dy));
				Map[low_c].Height = 0;
				Map[low_c].Ramp = 0;
			}
		}
		for (int dx = -12; dx <= 1; ++dx) {
			for (int dy = -2; dy <= 2; ++dy) {
				Cell const hi_c = high_goal + Cell(static_cast<short>(dx), static_cast<short>(dy));
				Map[hi_c].Height = 6;
				Map[hi_c].Ramp = 0;
			}
		}
		// Separate the dy = 3 staircase from the dy = 2 cliff face with rock so only 1-level ramp transitions exist.
		for (int dx = -2; dx <= 2; ++dx) {
			Map[high_goal + Cell(static_cast<short>(dx), 2)].Land = LAND_ROCK;
		}
		for (int dx = -12; dx <= -3; ++dx) {
			Map[high_goal + Cell(static_cast<short>(dx), 3)].Height = 6;
			Map[high_goal + Cell(static_cast<short>(dx), 3)].Ramp = 0;
		}
		for (int step = 0; step <= 6; ++step) {
			Cell const ramp_c = high_goal + Cell(static_cast<short>(-3 + step), 3);
			Map[ramp_c].Height = static_cast<char>(6 - step);
			Map[ramp_c].Ramp = 1;
		}
		for (int dx = 4; dx <= 6; ++dx) {
			Map[high_goal + Cell(static_cast<short>(dx), 3)].Height = 0;
			Map[high_goal + Cell(static_cast<short>(dx), 3)].Ramp = 0;
		}
		// Block dy = 4 beneath the staircase so no side-cliffs exist off dy = 3.
		for (int dx = -3; dx <= 3; ++dx) {
			Map[high_goal + Cell(static_cast<short>(dx), 4)].Land = LAND_ROCK;
		}
		world.Rebuild_Zones();

		std::vector<MTFlowRequest> inf_cliff_reqs(8);
		for (int i = 0; i < 7; ++i) {
			Cell const src = high_goal + Cell(static_cast<short>(-8 + (i & 1)), static_cast<short>(-1 + (i >> 1)));
			InfantryClass * inf = world.Arena.Make_Infantry(world.InfType, world.House0, 9750 + i, src);
			inf_cliff_reqs[i].Foot = inf;
			inf_cliff_reqs[i].Source = src;
			inf_cliff_reqs[i].Dest = high_goal;
		}
		Cell const cliff_src = high_goal + Cell(-7, 1);
		InfantryClass * cliff_inf = world.Arena.Make_Infantry(world.InfType, world.House0, 9757, cliff_src);
		inf_cliff_reqs[7].Foot = cliff_inf;
		inf_cliff_reqs[7].Source = cliff_src;
		inf_cliff_reqs[7].Dest = low_goal;

		MTFlowField::Reset_Stats();
		MTFlowField::Solve_Batch(inf_cliff_reqs.data(), static_cast<int>(inf_cliff_reqs.size()));
		FLOW_CHECK(MTFlowField::Stat_Clusters_Built() == 1
			&& MTFlowField::Stat_Requests_Solved() == 8
			&& inf_cliff_reqs[7].Solved,
			"Infantry cliff cluster forms and solves route to low_goal via ramp staircase");
		Cell cur = inf_cliff_reqs[7].Source;
		for (int s = 0; s < inf_cliff_reqs[7].OutPath.Length - 1; ++s) {
			Cell const nxt = Adjacent_Cell(cur, inf_cliff_reqs[7].Moves[s]);
			int const hdiff = static_cast<int>(Map[cur].Height) - static_cast<int>(Map[nxt].Height);
			bool const legal_h = (hdiff == 0)
				|| (hdiff == 1 && Map[nxt].Ramp != 0)
				|| (hdiff == -1 && Map[cur].Ramp != 0);
			FLOW_CHECK(legal_h, "Infantry terminal 20x20 A* obeys legal 1-level ramp height transitions on every step");
			cur = nxt;
		}
		FLOW_CHECK(cur == low_goal, "Infantry route reaches exact low_goal via staircase without jumping the 6-level cliff");
	}

	world.Reset_Region(world.Origin, 32, 22);
	std::printf("  PASS\n");
	return true;
}

} // namespace

int __cdecl main(void)
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	std::printf("=== RA2 Modern MTFlowField Unit & Determinism Suite ===\n");
	FlowWorldFixture world;
	bool ok = world.Init();
	ok = ok && Test_FlowField_Eligibility_And_Cluster_Thresholds(world);
	ok = ok && Test_FlowField_Passability_Parity(world);
	ok = ok && Test_FlowField_Special_Shortcuts_Fallback(world);
	ok = ok && Test_FlowField_Dynamic_Sidestep_And_Local_Goal_Arrival(world);
	ok = ok && Test_FlowField_MultiTick_Zero_Oscillation_And_Worker_Determinism(world);
	ok = ok && Test_FlowField_Step4_Occupied_Enemy_And_Local_AStar_Special(world);
	MTRuntime::Shutdown();
	if (!ok) {
		std::fprintf(stderr, "=== MTFLOWFIELD SUITE FAILED ===\n");
		return 1;
	}
	std::printf("=== ALL MTFLOWFIELD TESTS PASSED ===\n");
	return 0;
}

#else

int __cdecl main(void)
{
	return 0;
}

#endif // RA2_MODERN_BUILD
