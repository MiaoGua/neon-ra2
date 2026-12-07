// SPDX-License-Identifier: MIT
// Copyright 2026 ra2-decomp contributors

#include "always.h"
#include "mt_combat.h"
#include "mt_runtime.h"
#include "_astar.h"
#include "_map.h"
#include "_rules.h"
#include "_tactica.h"
#include "astar.h"
#include "bullettype.h"
#include "cell.h"
#include "drive.h"
#include "dsurface.h"
#include "fastmath.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "infatype.h"
#include "inline.h"
#include "logic.h"
#include "map.h"
#include "rules.h"
#include "scenario.h"
#include "session.h"
#include "tactical.h"
#include "tracker.h"
#include "unit.h"
#include "unittype.h"
#include "warhead.h"
#include "weapon.h"
#ifdef RA2_MODERN_BUILD
#include "ini.h"
#include "xstraw.h"
#endif

#include <atomic>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace CombatTest {

struct RngFields : Random2Class {
	static bool Same(Random2Class const & a, Random2Class const & b)
	{
		auto first = &RngFields::Index1;
		auto second = &RngFields::Index2;
		auto table = &RngFields::Table;
		return a.unknown_00 == b.unknown_00 && a.*first == b.*first && a.*second == b.*second &&
			std::memcmp(a.*table, b.*table, sizeof(a.*table)) == 0;
	}
};

struct Fixture {
	std::vector<std::unique_ptr<unsigned char[]>> Storage;
	std::vector<UnitClass *> Units;
	std::vector<Cell> Cells;
	UnitTypeClass * Type;
	WeaponTypeClass * Weapon;
	HouseClass * Houses[3];
	LogicClass Logic;

	template<class T> T * Make()
	{
		Storage.push_back(std::make_unique<unsigned char[]>(sizeof(T)));
		return ::new (Storage.back().get()) T(NoInitClass{});
	}

	Fixture()
	{
		Rule = Make<RulesClass>();
		Scen = Make<ScenarioClass>();
		Scen->RandomNumber = Random2Class(24681357);
		Session.Type = GAME_NORMAL;
		Frame = 1;
		Rule->ConditionGreen = 1.0;
		Rule->EnemyHouseThreatBonus = 400;
		for (int i = 0; i < 3; ++i) Rule->DisabledDisguiseDetectionPercent.Add(50);
		for (int speed = 0; speed < SPEED_COUNT; ++speed) Ground[LAND_CLEAR].Cost[speed] = 1.0f;
		Map.MapClass::One_Time();
		Map.Set_Map_Dimensions(Rect(0, 0, 48, 48), true, 0, false);
		Map.LocalRect = Rect(2, 2, 44, 40);
		Map.Fresh_Map();
		for (int i = 0; i < Map.Array.Length(); ++i) {
			auto * cell = Map.Array[i];
			if (cell && Map.In_Local_Radar(cell->CellID, true)) {
				Cells.push_back(cell->CellID);
				cell->Land = LAND_CLEAR;
				cell->Passability = PASSABLE_LAND;
				Map.CellZones[Map.Get_Cell_Zone_Index(cell->CellID)].Passability = PASSABLE_LAND;
			}
		}
		Map.Zone_Reset();
		for (int i = SUBZONE_COUNT - 1; i >= 0; --i) {
			Map.SubzoneTracking[i].Clear();
			Map.Reset_Subzone(i);
		}
		Search.Reset();
		for (int h = 0; h < 3; ++h) {
			Houses[h] = Make<HouseClass>();
			Houses[h]->Class = Make<HouseTypeClass>();
			Houses[h]->HeapID = static_cast<HousesType>(h);
			Houses[h]->Enemy = HOUSE_NONE;
			Houses[h]->IsThreatRatingNodeActive = true;
			::Houses.Add(Houses[h]);
		}
		PlayerPtr = Houses[0];
		++ScenarioInit;
		Houses[0]->Make_Ally(Houses[2], false);
		--ScenarioInit;
		Type = Make<UnitTypeClass>();
		Type->MaxStrength = 400;
		Type->IsLegalTarget = true;
		Type->CanApproachTarget = true;
		Type->Speed = SPEED_TRACK;
		Type->MZone = MZONE_NORMAL;
		Type->MovementRestrictedTo = LAND_NONE;
		Type->TargetStrengthCoefficient = -200;
		Type->TargetEffectivenessCoefficient = -200;
		Type->MyEffectivenessCoefficient = 200;
		Type->TargetDistanceCoefficient = -10;
		Weapon = Make<WeaponTypeClass>();
		Weapon->Burst = 1;
		Weapon->Attack = 90;
		Weapon->Range = 1472;
		Weapon->OmniFire = true;
		auto * bullet = Make<BulletTypeClass>();
		bullet->IsAntiGround = true;
		Weapon->Bullet = bullet;
		auto * warhead = Make<WarheadTypeClass>();
		warhead->Modifier[Type->Armor] = 1.0;
		Weapon->WarheadPtr = warhead;
		Type->Weapons[0].Weapon = Weapon;
		for (int i = 0; i < 48; ++i) Add_Unit(i);
	}

	void Init_Unit(UnitClass * u, int i)
	{
		u->ID = 1000 + i;
		u->Class = Type;
		u->AbstractFlags = 7;
		u->House = Houses[i % 2];
		u->Strength = u->EstimatedHealth = Type->MaxStrength;
		u->IsActive = u->IsInPlayfield = u->IsDown = u->IsDiscoveredByPlayer = true;
		u->Layer = LAYER_GROUND;
		u->CurrentMission = MISSION_HUNT;
		u->MissionQueue = MISSION_NONE;
		u->CurrentPath = PATH_NONE;
		u->CurrentTube = -1;
		u->DeathCounter = u->FiringSyncDelay = -1;
		u->Ammo = -1;
		u->Position = Coord(Cells[(i * 197 + 9) % Cells.size()]);
		auto * drive = new DriveLocomotionClass;
		drive->Link_To_Object(u);
		u->Locomotion = static_cast<ILocomotion *>(drive);
		u->Shorten_Mission_Timer();
	}

	void Add_Unit(int i)
	{
		auto * u = Make<UnitClass>();
		Init_Unit(u, i);
		Units.push_back(u);
		Logic.Add(u);
	}

	~Fixture()
	{
		MTCombat::End_Wave();
		for (auto * u : Units) u->Locomotion = nullptr;
		Technos.Clear();
		::Houses.Clear();
		Scen = nullptr;
		Rule = nullptr;
		PlayerPtr = nullptr;
	}
};

#ifdef RA2_MODERN_BUILD
bool Check_Combat_Configuration(Fixture & fixture)
{
	if (!MTCombat::Enabled()) return false;
	auto * source = fixture.Units[0];
	source->TarCom = fixture.Units[1];
	INIClass ini;
	char const settings[] = "[MultiThreading]\nWorkerThreads=4\nEnableMultithreadedCombat=no\n";
	BufferStraw input(settings, sizeof(settings) - 1);
	if (!ini.Load(input)) return false;
	MTRuntime::Configure_From_INI(ini);
	MTCombat::Set_Enabled_For_Test(true);
	if (MTRuntime::Worker_Count() != 4 || MTRuntime::Is_Combat_Enabled() || MTCombat::Enabled()) return false;
	MTCombat::Begin_Wave(fixture.Logic, 0);

	INIClass defaults;
	defaults.Put_Int("MultiThreading", "WorkerThreads", 1);
	MTRuntime::Configure_From_INI(defaults);
	if (!MTCombat::Enabled() || MTCombat::Approach_For(*source)) return false;
	MTCombat::Begin_Wave(fixture.Logic, 0);
	if (MTCombat::Approach_For(*source)) return false;

	MTRuntime::Configure(4, true, true);
	MTCombat::Begin_Wave(fixture.Logic, 0);
	bool const predicted = MTCombat::Approach_For(*source) != nullptr;
	MTCombat::End_Wave();
	source->TarCom = nullptr;
	return predicted;
}

#endif
bool Check_Collisions(Fixture & fixture)
{
	auto & units = fixture.Units;
	int const original = static_cast<int>(units.size());
	for (int i = original; i < MTCombat::WaveSize; ++i) fixture.Add_Unit(i);
	for (int i = 0; i < MTCombat::WaveSize; ++i) {
		units[i]->ID = 511 + 512 * i;
		units[i]->TarCom = i % 2 ? units[i - 1] : nullptr;
	}
	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, true, true);
		MTCombat::Set_Enabled_For_Test(true);
		MTCombat::Begin_Wave(fixture.Logic, 0);
		for (auto * unit : units) {
			auto const method = ThreatType(THREAT_GROUND);
			MTCombat::Set_Enabled_For_Test(false);
			auto * serial = unit->Greatest_Threat(method, unit->Position, false);
			MTCombat::Set_Enabled_For_Test(true);
			auto * actual = unit->Greatest_Threat(method, unit->Position, false);
			auto const * ring = MTCombat::Approach_For(*unit);
			if (!serial || actual != serial || !ring) {
				std::fprintf(stderr, "colliding prediction missing or target mismatch workers=%d id=%d\n", workers, unit->ID);
				return false;
			}
			auto * target = unit->TarCom ? unit->TarCom : serial;
			MTApproachPrediction expected;
			MTCombat::Predict_Approach(expected, unit->Position, target->Center_Coord(), fixture.Weapon->Range);
			if (ring->Range != expected.Range || ring->Direction != expected.Direction ||
				ring->TargetX != expected.TargetX || ring->TargetY != expected.TargetY ||
				ring->FPControl != expected.FPControl) return false;
			for (int r = expected.Range, row = 0; r > CELL_LEPTON / 1.25; r -= CELL_LEPTON, ++row) {
				for (int a = 0; a < MTApproachPrediction::Angles; ++a) {
					if (ring->Positions[row][a] != expected.Positions[row][a]) return false;
				}
			}
		}
		int const old_id = units[0]->ID;
		units[0]->ID = units[1]->ID;
		if (MTCombat::Approach_For(*units[0])) return false;
		units[0]->ID = old_id;
		MTCombat::End_Wave();
		std::printf("workers=%d colliding wave requests=%d targets and ring tables matched\n", workers, MTCombat::WaveSize);
	}
	for (int i = MTCombat::WaveSize - 1; i >= original; --i) {
		units[i]->Locomotion = nullptr;
		Technos.Delete_Index(i);
		fixture.Logic.Delete_Index(i);
		units.pop_back();
	}
	for (int i = 0; i < original; ++i) {
		units[i]->ID = 1000 + i;
		units[i]->TarCom = nullptr;
	}
	return true;
}

bool Check_Mixed_Threat(Fixture & fixture)
{
	auto * shooter = fixture.Units[0];
	auto * target = fixture.Make<InfantryClass>();
	auto * infantry_type = fixture.Make<InfantryTypeClass>();
	infantry_type->MaxStrength = 100;
	infantry_type->IsLegalTarget = true;
	infantry_type->Weapons[0].Weapon = fixture.Weapon;
	target->Class = infantry_type;
	target->AbstractFlags = 7;
	target->House = fixture.Houses[1];
	target->Strength = target->EstimatedHealth = 100;
	target->IsActive = target->IsDown = target->IsInPlayfield = true;
	target->IsDiscoveredByPlayer = true;
	target->Layer = LAYER_GROUND;
	target->CurrentMission = MISSION_HUNT;
	target->Position = shooter->Position;
	auto * drive = new DriveLocomotionClass;
	drive->Link_To_Object(target);
	target->Locomotion = static_cast<ILocomotion *>(drive);
	for (size_t i = 0; i < fixture.Units.size(); ++i) {
		fixture.Units[i]->House = fixture.Houses[i % 2 == 0 ? 0 : 2];
	}
	fixture.Type->DistributedFire = false;
	fixture.Type->VHPScan = 0;
	fixture.Type->TargetDistanceCoefficient = -10;
	MTCombat::Set_Enabled_For_Test(true);
	MTCombat::Begin_Wave(fixture.Logic, 0);
	auto const method = ThreatType(THREAT_INFANTRY | THREAT_VEHICLES);
	MTCombat::Set_Enabled_For_Test(false);
	auto * serial = shooter->Greatest_Threat(method, shooter->Position, false);
	MTCombat::Set_Enabled_For_Test(true);
	auto * optimized = shooter->Greatest_Threat(method, shooter->Position, false);
	MTCombat::End_Wave();
	Technos.Delete(target);
	target->Locomotion = nullptr;
	for (size_t i = 0; i < fixture.Units.size(); ++i) fixture.Units[i]->House = fixture.Houses[i % 2];
	if (serial != target || optimized != serial) {
		std::fprintf(stderr, "mixed infantry target mismatch\n");
		return false;
	}
	return true;
}

struct AirLayerDrive : DriveLocomotionClass {
	LayerType STDMETHODCALLTYPE In_Which_Layer() override { return LAYER_AIR; }
};

struct AlliedOwnerUnit : UnitClass {
	explicit AlliedOwnerUnit(NoInitClass const & init) : UnitClass(init) {}
	HouseClass * Owner_HouseClass() const override { return PlayerPtr; }
};

struct ObservedOccupier : UnitClass {
	explicit ObservedOccupier(NoInitClass const & init) : UnitClass(init) {}
	mutable int Reads = 0;
	RTTIType Fetch_RTTI() const override { ++Reads; return RTTI_UNIT; }
};

bool Check_Occupier_Callback(Fixture & f)
{
	auto * source = f.Units[0];
	auto * witness = f.Make<ObservedOccupier>();
	Technos.Delete(witness);
	auto & cell = Map[source->Position];
	auto * original = cell.OccupierPtr;
	auto const original_ramp = cell.Ramp;
	bool const active = GameActive;
	GameActive = true;
	cell.Ramp = 0;
	cell.OccupierPtr = witness;
	bool passed = true;
	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, true, true);
		MTCombat::Set_Enabled_For_Test(true);
		witness->Reads = 0;
		MTCombat::Begin_Wave(f.Logic, 0);
		passed &= witness->Reads == 0;
		MTCombat::Set_Enabled_For_Test(false);
		auto const method = ThreatType(THREAT_GROUND);
		auto * expected = source->Greatest_Threat(method, source->Position, false);
		int const expected_reads = witness->Reads;
		witness->Reads = 0;
		MTCombat::Set_Enabled_For_Test(true);
		auto * actual = source->Greatest_Threat(method, source->Position, false);
		passed &= actual == expected && expected_reads > 0 && witness->Reads == expected_reads;
		MTCombat::End_Wave();
		std::printf("workers=%d source occupier RTTI calls serial=%d optimized=%d\n", workers, expected_reads, witness->Reads);
	}
	cell.OccupierPtr = original;
	cell.Ramp = original_ramp;
	GameActive = active;
	return passed;
}

bool Check_Wave_Mutations(Fixture & f)
{
	enum Mutation { Revive, Reveal, EstimatedHP, Retaliation, Promotion, Retype, InactiveWithStrength, ChangeOwner, Cloak, Disguise,
		ReplaceDrive, ReplaceCell, MissingCell, Bridge, Reconstruct };
	auto * source = f.Units[0];
	auto * rival = f.Units[3];
	auto * house = source->House;
	auto * type = f.Type;
	auto * elite = f.Make<WeaponTypeClass>();
	elite->Bullet = f.Weapon->Bullet;
	elite->Range = f.Weapon->Range;
	elite->Attack = f.Weapon->Attack;
	elite->Burst = 1;
	auto * warhead = f.Make<WarheadTypeClass>();
	warhead->Modifier[type->Armor] = 3.0;
	elite->WarheadPtr = warhead;
	type->EliteWeapons[0].Weapon = elite;
	auto * special_type = f.Make<UnitTypeClass>();
	special_type->MaxStrength = type->MaxStrength;
	special_type->Armor = type->Armor;
	special_type->IsLegalTarget = true;
	special_type->Weapons[0].Weapon = f.Weapon;
	special_type->SpecialThreatValue = 5000;
	type->TargetSpecialThreatCoefficient = 1;
	type->TargetEffectivenessCoefficient = 1000;
	type->TargetStrengthCoefficient = 0;
	type->TargetDistanceCoefficient = -1;
	house->IsPlayerControl = true;
	Cell const home(46, 46);
	Cell const near_cell = home + Cell(1, 0);
	Coord const near_pos = near_cell.As_Coord();
	Coord const far_pos = Cell(home.X + 2, home.Y).As_Coord();
	int const cell_index = near_cell.X + near_cell.Y * MAP_CELL_W;
	auto * original_cell = Map.Array[cell_index];
	auto * replacement_cell = f.Make<CellClass>();
	replacement_cell->CellID = near_cell;
	replacement_cell->Land = LAND_CLEAR;
	replacement_cell->Passability = PASSABLE_LAND;
	replacement_cell->Height = 4;
	for (auto * unit : f.Units) {
		unit->House = house;
		unit->TarCom = nullptr;
	}
	source->Position = home.As_Coord();
	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, true, true);
		for (int m = Revive; m <= Reconstruct; ++m) {
			static_assert(sizeof(AlliedOwnerUnit) == sizeof(UnitClass));
			alignas(AlliedOwnerUnit) unsigned char storage[sizeof(AlliedOwnerUnit)]{};
			auto * changed = f.Units[1];
			changed->House = house;
			if (m == Reconstruct) {
				changed = ::new (storage) UnitClass(NoInitClass{});
				f.Init_Unit(changed, 999);
			}
			ILocomotionPtr original_drive = changed->Locomotion;
			changed->House = f.Houses[1];
			rival->House = m == ChangeOwner ? house : f.Houses[1];
			changed->IsOwnedByPlayer = false;
			changed->IsDiscoveredByPlayer = m != Reveal;
			changed->IsActive = m != Revive;
			changed->Strength = m == Revive ? 0 : 400;
			changed->TarCom = m == Retaliation ? source : nullptr;
			changed->EstimatedHealth = rival->EstimatedHealth = 400;
			changed->Position = m == EstimatedHP || m == Promotion || m == Retype || m == InactiveWithStrength ? far_pos : near_pos;
			rival->Position = changed->Position == near_pos ? far_pos : near_pos;
			changed->Cloak = UNCLOAKED;
			changed->Disguised = changed->IsOnBridge = false;
			changed->Veterancy.Set_Rookie(true);
			type->VHPScan = m == EstimatedHP ? 1 : 0;
			auto const method = ThreatType(THREAT_GROUND);
			MTCombat::Set_Enabled_For_Test(false);
			auto * before = source->Greatest_Threat(method, source->Position, false);
			MTCombat::Set_Enabled_For_Test(true);
			MTCombat::Begin_Wave(f.Logic, 0);
			auto const * geometry = MTCombat::Approach_For(*source);
			if (!geometry || !before || geometry->TargetX != before->Center_Coord().X) return false;
			switch (m) {
			case Revive: changed->IsActive = true; changed->Strength = 400; break;
			case Reveal: changed->IsDiscoveredByPlayer = true; break;
			case EstimatedHP: changed->EstimatedHealth = 200; break;
			case Retaliation: changed->TarCom = nullptr; break;
			case Promotion: changed->Veterancy.Set_Elite(true); break;
			case Retype: changed->Class = special_type; break;
			case InactiveWithStrength: changed->IsActive = false; changed->Position = source->Position; break;
			case ChangeOwner: std::swap(changed->House, rival->House); break;
			case Cloak: changed->Cloak = CLOAKED; break;
			case Disguise: changed->Disguised = true; changed->DisguiseBlinkTimer = 0; break;
			case ReplaceDrive: {
				auto * drive = new AirLayerDrive;
				drive->Link_To_Object(changed);
				changed->Locomotion = static_cast<ILocomotion *>(drive);
				break;
			}
			case ReplaceCell: Map.Array[cell_index] = replacement_cell; break;
			case MissingCell: Map.Array[cell_index] = nullptr; break;
			case Bridge: original_cell->IsUnderBridge = true; changed->IsOnBridge = true; break;
			case Reconstruct:
				Technos.Delete(changed);
				changed->Locomotion = nullptr;
				::new (storage) unsigned char[sizeof(storage)]{};
				changed = ::new (storage) AlliedOwnerUnit(NoInitClass{});
				f.Init_Unit(changed, 999);
				changed->Position = near_pos;
				break;
			}
			auto const rng = Scen->RandomNumber;
			auto const old_height = InvalidCell.Height;
			Cell const previous_invalid = InvalidCell.CellID;
			if (m == MissingCell) InvalidCell.Height = 4;
			InvalidCell.CellID = CELL_NONE;
			MTCombat::Set_Enabled_For_Test(false);
			auto * serial = source->Greatest_Threat(method, source->Position, false);
			Cell const serial_invalid = InvalidCell.CellID;
			auto const rng_after = Scen->RandomNumber;
			Scen->RandomNumber = rng;
			InvalidCell.CellID = CELL_NONE;
			MTCombat::Set_Enabled_For_Test(true);
			auto * actual = source->Greatest_Threat(method, source->Position, false);
			MTCombat::End_Wave();
			auto * expected = m <= InactiveWithStrength ? changed : rival;
			if (serial != expected || actual != serial || before == serial || !RngFields::Same(rng_after, Scen->RandomNumber) ||
				InvalidCell.CellID != serial_invalid || (m == MissingCell && serial_invalid != near_cell)) {
				std::fprintf(stderr, "mid-wave mismatch workers=%d mutation=%d before=%p expected=%p serial=%p actual=%p\n",
					workers, m, (void *)before, (void *)expected, (void *)serial, (void *)actual);
				return false;
			}
			original_cell->IsUnderBridge = false;
			Map.Array[cell_index] = original_cell;
			InvalidCell.Height = old_height;
			InvalidCell.CellID = previous_invalid;
			if (m == Reconstruct) {
				Technos.Delete(changed);
				changed->Locomotion = nullptr;
			} else {
				changed->Locomotion = original_drive;
				changed->Class = type;
				changed->Cloak = UNCLOAKED;
				changed->Disguised = changed->IsOnBridge = false;
			}
		}
		std::printf("workers=%d mid-wave winner changes=%d mismatches=0\n", workers, Reconstruct + 1);
	}
	for (size_t i = 0; i < f.Units.size(); ++i) f.Units[i]->House = f.Houses[i % 2];
	house->IsPlayerControl = false;
	type->EliteWeapons[0].Weapon = nullptr;
	type->TargetSpecialThreatCoefficient = 0;
	type->TargetEffectivenessCoefficient = type->TargetStrengthCoefficient = -200;
	type->TargetDistanceCoefficient = -10;
	return true;
}

bool Check_Threats(Fixture & fixture)
{
	auto const & units = fixture.Units;
	auto const & cells = fixture.Cells;
	auto * type = fixture.Type;
	auto * shooter = units[0];
	if (!shooter->House->Is_Ally(fixture.Houses[2])) return false;
	std::vector<AbstractClass *> serial_targets;
	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, true, true);
		Scen->RandomNumber = Random2Class(24681357);
		std::mt19937 random(24681357);
		int targets = 0, rng_cases = 0, tied = 0, distributed = 0;
		auto const start = MTCombat::Pruned_Buckets_For_Test();
		for (int row = 0; row < 1200; ++row) {
			for (unsigned i = 0; i < units.size(); ++i) {
				auto * u = units[i];
				u->Position = Coord(cells[random() % cells.size()], (random() % 3) * 32);
				u->TarCom = i && random() % 5 == 0 ? shooter : nullptr;
				u->House = fixture.Houses[i % 2];
				u->IsInPlayfield = true;
				u->Strength = 1 + random() % 400;
				u->EstimatedHealth = int(random() % 450) - 40;
				u->IsInLimbo = false;
				u->Cloak = UNCLOAKED;
				u->Disguised = false;
				u->Layer = LAYER_GROUND;
			}
			type->VHPScan = row % 3;
			type->TargetDistanceCoefficient = row % 7 == 0 ? 0 : -10;
			int const variant = row % 17;
			type->DistributedFire = variant == 15;
			shooter->House->Enemy = (row % 4 == 0) ? fixture.Houses[1]->HeapID : HOUSE_NONE;
			shooter->House->IsAllToHunt = row % 8 == 0;
			if (variant == 13) Technos.Delete_Index(1);
			MTCombat::Set_Enabled_For_Test(true);
			MTCombat::Begin_Wave(fixture.Logic, 0);
			auto * changed = units[1];
			CellClass * occupied = nullptr;
			switch (variant) {
			case 0: changed->Position = shooter->Position; break;
			case 1: changed->Strength = 0; break;
			case 2: changed->House = shooter->House; break;
			case 3: changed->IsInLimbo = true; break;
			case 4: changed->Layer = LAYER_AIR; break;
			case 5: changed->Strength = -1; break;
			case 6: changed->Cloak = CLOAKED; break;
			case 7: changed->Disguised = true; changed->DisguiseBlinkTimer = 15; break;
			case 8:
				for (auto * u : units) u->IsInPlayfield = false;
				changed->IsInPlayfield = units[3]->IsInPlayfield = true;
				changed->Position = units[3]->Position = shooter->Position;
				changed->TarCom = units[3]->TarCom = nullptr;
				changed->EstimatedHealth = units[3]->EstimatedHealth = 400;
				changed->Strength = units[3]->Strength = 400;
				break;
			case 9: shooter->Position = Coord(cells[random() % cells.size()]); break;
			case 10: changed->EstimatedHealth = -1; break;
			case 11: std::swap(Technos[1], Technos[3]); break;
			case 12: Technos.Delete_Index(1); break;
			case 13: Technos.Insert(1, changed); changed->Position = shooter->Position; break;
			case 14: changed->House = fixture.Houses[2]; changed->Position = shooter->Position; break;
			case 15:
				changed->Position = shooter->Position;
				changed->Strength = changed->EstimatedHealth = 400;
				occupied = &Map[shooter->Position];
				occupied->OccupierPtr = changed;
				break;
			case 16: type->TargetDistanceCoefficient = 5; break;
			}
			bool const force_full = variant == 7 || variant == 8;
			auto const mode = variant == 15 ? THREAT_AREA : force_full ? THREAT_NORMAL :
				(row % 19 == 0 ? THREAT_RANGE : row % 17 == 0 ? THREAT_AREA : THREAT_NORMAL);
			auto const method = ThreatType(THREAT_GROUND | mode);
			Coord const origin = row % 5 == 0 && mode == THREAT_NORMAL ? COORD_NONE : shooter->Position;
			bool const onlyenemy = !force_full && variant != 15 && row % 13 == 0;
			auto const rng = Scen->RandomNumber;
			int const scans = TargetScan;
			MTCombat::Set_Enabled_For_Test(false);
			auto * expected = shooter->Greatest_Threat(method, origin, onlyenemy);
			auto const rng_after = Scen->RandomNumber;
			std::vector<std::pair<AbstractClass *, int>> expected_list;
			for (int i = 0; i < shooter->CurrentTargets.Count(); ++i) {
				expected_list.emplace_back(shooter->CurrentTargets[i], shooter->CurrentTargetThreatValues[i]);
			}
			Scen->RandomNumber = rng;
			MTCombat::Set_Enabled_For_Test(true);
			auto * actual = shooter->Greatest_Threat(method, origin, onlyenemy);
			if (workers == 1) serial_targets.push_back(actual);
			bool same_list = expected_list.size() == static_cast<size_t>(shooter->CurrentTargets.Count()) &&
				shooter->CurrentTargets.Count() == shooter->CurrentTargetThreatValues.Count();
			for (int i = 0; same_list && i < shooter->CurrentTargets.Count(); ++i) {
				same_list = expected_list[i].first == shooter->CurrentTargets[i] &&
					expected_list[i].second == shooter->CurrentTargetThreatValues[i];
			}
			if (expected != actual || actual != serial_targets[row] || !RngFields::Same(rng_after, Scen->RandomNumber) || !same_list ||
				(variant == 8 && actual != changed) || (variant == 14 && actual == changed) ||
				TargetScan != scans + 2) {
				std::fprintf(stderr, "threat mismatch workers=%d case=%d expected=%p actual=%p\n",
					workers, row, static_cast<void *>(expected), static_cast<void *>(actual));
				return false;
			}
			targets += actual != nullptr;
			rng_cases += !RngFields::Same(rng, rng_after);
			tied += variant == 8 && actual == changed;
			distributed += variant == 15 && expected_list.size() >= 2;
			if (occupied) occupied->OccupierPtr = nullptr;
			if (variant == 11) std::swap(Technos[1], Technos[3]);
			if (variant == 12) Technos.Insert(1, changed);
			MTCombat::End_Wave();
		}
		if (!targets || !rng_cases || !tied || !distributed || MTCombat::Pruned_Buckets_For_Test() == start) {
			std::fprintf(stderr, "insufficient coverage: targets=%d rng=%d ties=%d distributed=%d buckets=%llu\n",
				targets, rng_cases, tied, distributed, MTCombat::Pruned_Buckets_For_Test() - start);
			return false;
		}
		if (!Check_Mixed_Threat(fixture)) return false;
		std::printf("workers=%d threat cases=1200 mixed=1 non-null=%d rng=%d ties=%d distributed=%d pruned buckets=%llu mismatches=0\n",
			workers, targets, rng_cases, tied, distributed, MTCombat::Pruned_Buckets_For_Test() - start);
	}
	return true;
}

bool Check_Approaches(Fixture & fixture);
#ifdef RA2_MODERN_BUILD
bool Check_Logic_Scope_Wave_Clean(Fixture & fixture);
bool Check_Multi_House_Heterogeneous_Buckets(Fixture & fixture);
bool Check_Firing_Out_Of_Range_Parity(Fixture & fixture);
bool Check_Edge_And_Parity_Regressions(Fixture & fixture);
#endif
}

int __cdecl main()
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
#if defined(_M_IX86)
	_controlfp(_RC_CHOP, _MCW_RC);
#endif
	CombatTest::Fixture fixture;
#ifdef RA2_MODERN_BUILD
	if (!CombatTest::Check_Combat_Configuration(fixture)) {
		std::fprintf(stderr, "combat INI or worker-count gate failed\n");
		return 1;
	}
	MTRuntime::Set_Force_Parallel_For_Test(true);
#endif
	bool passed = CombatTest::Check_Collisions(fixture) && CombatTest::Check_Wave_Mutations(fixture) &&
		CombatTest::Check_Occupier_Callback(fixture) && CombatTest::Check_Threats(fixture) && CombatTest::Check_Approaches(fixture);
#ifdef RA2_MODERN_BUILD
	passed = passed && CombatTest::Check_Logic_Scope_Wave_Clean(fixture) &&
		CombatTest::Check_Multi_House_Heterogeneous_Buckets(fixture) &&
		CombatTest::Check_Firing_Out_Of_Range_Parity(fixture) &&
		CombatTest::Check_Edge_And_Parity_Regressions(fixture);
#endif
	MTRuntime::Shutdown();
	return passed ? 0 : 1;
}

#ifdef RA2_MODERN_BUILD
namespace CombatTest {

bool Check_Logic_Scope_Wave_Clean(Fixture & f)
{
	auto & units = f.Units;
	auto const method = ThreatType(THREAT_GROUND);
	for (std::size_t i = 0; i < units.size(); ++i) {
		units[i]->House = f.Houses[i % 2];
		units[i]->Class = f.Type;
		units[i]->TarCom = nullptr;
		units[i]->NavCom = nullptr;
		units[i]->Strength = units[i]->EstimatedHealth = f.Type->MaxStrength;
		units[i]->IsActive = units[i]->IsInPlayfield = units[i]->IsDown = units[i]->IsDiscoveredByPlayer = true;
		units[i]->IsInLimbo = units[i]->Disguised = units[i]->IsOnBridge = false;
		units[i]->Cloak = UNCLOAKED;
		units[i]->Layer = LAYER_GROUND;
		units[i]->Position = Coord(f.Cells[(i * 73 + 5) % f.Cells.size()]);
	}
	f.Type->DistributedFire = false;
	f.Type->VHPScan = 0;
	f.Type->TargetDistanceCoefficient = -10;

	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, true, true);
		std::vector<AbstractClass *> expected(units.size(), nullptr);
		MTCombat::Set_Enabled_For_Test(false);
		for (std::size_t i = 0; i < units.size(); ++i) {
			expected[i] = units[i]->Greatest_Threat(method, units[i]->Position, false);
		}

		MTCombat::Set_Enabled_For_Test(true);
		{
			MTCombat::LogicScope scope;
			MTCombat::Begin_Wave(f.Logic, 0);
			if (MTCombat::Is_Wave_Clean_For_Test()) return false;
			auto const passes_before = MTCombat::Validation_Passes_For_Test();

			// All 48 units across both houses share a single wave validation pass when only positions move cleanly.
			for (std::size_t i = 0; i < units.size(); ++i) {
				MTCombat::Before_Logic_Object(units[i]);
				auto * actual = units[i]->Greatest_Threat(method, units[i]->Position, false);
				if (!actual || actual != expected[i] || !MTCombat::Is_Wave_Clean_For_Test()) {
					std::fprintf(stderr, "WaveClean steady mismatch workers=%d idx=%zu\n", workers, i);
					return false;
				}
				MTCombat::After_Logic_Object(units[i]);
				if (!MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: initial WaveClean not latched\n");
			return false;
		}
			}
			if (MTCombat::Validation_Passes_For_Test() != passes_before + 1) {
				std::fprintf(stderr, "expected 1 wave validation pass, got %llu\n",
					MTCombat::Validation_Passes_For_Test() - passes_before);
				return false;
			}

			// O(1) position update via Before/After_Logic_Object preserves WaveClean and updates target winner.
			Coord const saved_pos = units[1]->Position;
			MTCombat::Before_Logic_Object(units[1]);
			units[1]->Position = units[0]->Position;
			MTCombat::After_Logic_Object(units[1]);
			if (!MTCombat::Is_Wave_Clean_For_Test() ||
				MTCombat::Validation_Passes_For_Test() != passes_before + 1) return false;

			MTCombat::Set_Enabled_For_Test(false);
			auto * moved_expected = units[0]->Greatest_Threat(method, units[0]->Position, false);
			MTCombat::Set_Enabled_For_Test(true);
			MTCombat::Before_Logic_Object(units[0]);
			auto * moved_actual = units[0]->Greatest_Threat(method, units[0]->Position, false);
			MTCombat::After_Logic_Object(units[0]);
			MTCombat::Before_Logic_Object(units[1]);
			units[1]->Position = saved_pos;
			MTCombat::After_Logic_Object(units[1]);
			if (moved_expected != units[1] || moved_actual != moved_expected ||
				MTCombat::Validation_Passes_For_Test() != passes_before + 1) return false;

			// Non-unit object dispatch immediately invalidates WaveClean.
			auto * inf = f.Make<InfantryClass>();
			Technos.Delete(inf);
			MTCombat::Before_Logic_Object(inf);
			if (MTCombat::Is_Wave_Clean_For_Test()) return false;
			MTCombat::After_Logic_Object(inf);
			MTCombat::Before_Logic_Object(units[0]);
			(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
			MTCombat::After_Logic_Object(units[0]);
			if (!MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: initial WaveClean not latched\n");
			return false;
		}

			// FootClass::Limbo and FootClass::Take_Damage hooks immediately invalidate WaveClean.
			units[2]->IsInLimbo = true;
			units[2]->Limbo();
			units[2]->IsInLimbo = false;
			if (MTCombat::Is_Wave_Clean_For_Test()) return false;
			MTCombat::Before_Logic_Object(units[0]);
			(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
			MTCombat::After_Logic_Object(units[0]);
			if (!MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: initial WaveClean not latched\n");
			return false;
		}

			int neg_dmg = -1;
			units[2]->SetLinkCount(1);
			units[2]->BeingWarpedOut = true;
			units[2]->Take_Damage(neg_dmg, 0, f.Weapon->WarheadPtr, nullptr, false, true, nullptr);
			units[2]->BeingWarpedOut = false;
			units[2]->RadioLinks.Clear();
			if (MTCombat::Is_Wave_Clean_For_Test()) return false;
			MTCombat::Before_Logic_Object(units[0]);
			(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
			MTCombat::After_Logic_Object(units[0]);
			if (!MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: initial WaveClean not latched\n");
			return false;
		}

			// Structural unit mutation (Cloak) detected by After_Logic_Object invalidates WaveClean and matches serial.
			MTCombat::Before_Logic_Object(units[1]);
			units[1]->Cloak = CLOAKED;
			MTCombat::After_Logic_Object(units[1]);
			if (MTCombat::Is_Wave_Clean_For_Test()) return false;
			MTCombat::Set_Enabled_For_Test(false);
			auto * cloak_expected = units[0]->Greatest_Threat(method, units[0]->Position, false);
			MTCombat::Set_Enabled_For_Test(true);
			MTCombat::Before_Logic_Object(units[0]);
			auto * cloak_actual = units[0]->Greatest_Threat(method, units[0]->Position, false);
			MTCombat::After_Logic_Object(units[0]);
			units[1]->Cloak = UNCLOAKED;
			if (cloak_actual != cloak_expected || cloak_actual == units[1]) return false;

			// Mid-wave Technos count change detected by After_Logic_Object invalidates WaveClean.
			MTCombat::Invalidate_Wave();
			MTCombat::Before_Logic_Object(units[0]);
			(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
			MTCombat::After_Logic_Object(units[0]);
			if (!MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: initial WaveClean not latched\n");
			return false;
		}
			MTCombat::Before_Logic_Object(units[0]);
			Technos.Delete_Index(static_cast<int>(units.size()) - 1);
			MTCombat::After_Logic_Object(units[0]);
			if (MTCombat::Is_Wave_Clean_For_Test()) return false;
			Technos.Add(units.back());

			// Per-house WaveBlockedHouses: ground infantry on House 0 blocks House 1 seekers without blocking House 0 seekers.
			auto * ground_inf = f.Make<InfantryClass>();
			auto * inf_type = f.Make<InfantryTypeClass>();
			inf_type->MaxStrength = 100;
			inf_type->IsLegalTarget = true;
			inf_type->Weapons[0].Weapon = f.Weapon;
			ground_inf->Class = inf_type;
			ground_inf->AbstractFlags = 7;
			ground_inf->House = f.Houses[0];
			ground_inf->Strength = ground_inf->EstimatedHealth = 100;
			ground_inf->IsActive = ground_inf->IsDown = ground_inf->IsInPlayfield = ground_inf->IsDiscoveredByPlayer = true;
			ground_inf->Layer = LAYER_GROUND;
			ground_inf->CurrentMission = MISSION_HUNT;
			ground_inf->Position = units[1]->Position;
			auto * inf_drive = new DriveLocomotionClass;
			inf_drive->Link_To_Object(ground_inf);
			ground_inf->Locomotion = static_cast<ILocomotion *>(inf_drive);

			MTCombat::Begin_Wave(f.Logic, 0);
			auto const mixed_passes = MTCombat::Validation_Passes_For_Test();
			auto const mixed_threat = ThreatType(THREAT_INFANTRY | THREAT_VEHICLES);
			MTCombat::Set_Enabled_For_Test(false);
			auto * h0_expected = units[0]->Greatest_Threat(mixed_threat, units[0]->Position, false);
			auto * h1_expected = units[1]->Greatest_Threat(mixed_threat, units[1]->Position, false);
			MTCombat::Set_Enabled_For_Test(true);
			MTCombat::Before_Logic_Object(units[0]);
			auto * h0_actual = units[0]->Greatest_Threat(mixed_threat, units[0]->Position, false);
			MTCombat::After_Logic_Object(units[0]);
			MTCombat::Before_Logic_Object(units[2]);
			auto * h0_second = units[2]->Greatest_Threat(mixed_threat, units[2]->Position, false);
			MTCombat::After_Logic_Object(units[2]);
			auto const passes_after_h0 = MTCombat::Validation_Passes_For_Test();
			MTCombat::Before_Logic_Object(units[1]);
			auto * h1_actual = units[1]->Greatest_Threat(mixed_threat, units[1]->Position, false);
			MTCombat::After_Logic_Object(units[1]);
			MTCombat::End_Wave();
			Technos.Delete(ground_inf);
			ground_inf->Locomotion = nullptr;
			if (h0_actual != h0_expected || h1_actual != h1_expected || h1_actual != ground_inf ||
				!h0_second || passes_after_h0 != mixed_passes + 1) {
				std::fprintf(stderr, "WaveBlockedHouses mismatch workers=%d\n", workers);
				return false;
			}
		}
		if (MTCombat::Is_Wave_Clean_For_Test()) return false;
		std::printf("workers=%d LogicScope WaveClean validation and invalidation gates matched\n", workers);
	}
	return true;
}

Cell Middle_Cell(Fixture const & f)
{
	Point2D sum(0, 0);
	for (auto const & c : f.Cells) {
		sum.X += c.X;
		sum.Y += c.Y;
	}
	int const n = static_cast<int>(f.Cells.size());
	return Cell(sum.X / n, sum.Y / n);
}

bool Check_Multi_House_Heterogeneous_Buckets(Fixture & f)
{
	auto * house3 = f.Make<HouseClass>();
	house3->Class = f.Make<HouseTypeClass>();
	house3->HeapID = static_cast<HousesType>(3);
	house3->Enemy = HOUSE_NONE;
	house3->IsThreatRatingNodeActive = true;
	::Houses.Add(house3);
	HouseClass * all_houses[4] = {f.Houses[0], f.Houses[1], f.Houses[2], house3};

	auto * heavy_type = f.Make<UnitTypeClass>();
	heavy_type->MaxStrength = 650;
	heavy_type->Armor = ARMOR_STEEL;
	heavy_type->IsLegalTarget = true;
	heavy_type->CanApproachTarget = true;
	heavy_type->Speed = SPEED_TRACK;
	heavy_type->MZone = MZONE_NORMAL;
	heavy_type->MovementRestrictedTo = LAND_NONE;
	heavy_type->SpecialThreatValue = 250;
	heavy_type->TargetStrengthCoefficient = -150;
	heavy_type->TargetEffectivenessCoefficient = -250;
	heavy_type->MyEffectivenessCoefficient = 300;
	heavy_type->TargetSpecialThreatCoefficient = 4;
	heavy_type->TargetDistanceCoefficient = -12;
	auto * heavy_weapon = f.Make<WeaponTypeClass>();
	heavy_weapon->Burst = 1;
	heavy_weapon->Attack = 140;
	heavy_weapon->Range = 1536;
	heavy_weapon->OmniFire = true;
	heavy_weapon->Bullet = f.Weapon->Bullet;
	auto * heavy_wh = f.Make<WarheadTypeClass>();
	for (int a = 0; a < ARMOR_COUNT; ++a) heavy_wh->Modifier[a] = 1.25;
	heavy_wh->Modifier[ARMOR_STEEL] = 1.5;
	heavy_weapon->WarheadPtr = heavy_wh;
	heavy_type->Weapons[0].Weapon = heavy_weapon;

	// Unarmed harvester target type (Weapons[0] == nullptr) and dual-weapon target type (Weapons[1] != nullptr).
	auto * unarmed_type = f.Make<UnitTypeClass>();
	unarmed_type->MaxStrength = 1000;
	unarmed_type->Armor = ARMOR_LIGHT;
	unarmed_type->IsLegalTarget = true;
	unarmed_type->Speed = SPEED_TRACK;
	unarmed_type->MZone = MZONE_NORMAL;
	unarmed_type->MovementRestrictedTo = LAND_NONE;
	unarmed_type->SpecialThreatValue = 80;

	auto * dual_type = f.Make<UnitTypeClass>();
	dual_type->MaxStrength = 700;
	dual_type->Armor = ARMOR_STEEL;
	dual_type->IsLegalTarget = true;
	dual_type->CanApproachTarget = true;
	dual_type->Speed = SPEED_TRACK;
	dual_type->MZone = MZONE_NORMAL;
	dual_type->MovementRestrictedTo = LAND_NONE;
	dual_type->SpecialThreatValue = 320;
	dual_type->Weapons[0].Weapon = heavy_weapon;
	dual_type->Weapons[1].Weapon = f.Weapon;

	auto * tie_heavy_type = f.Make<UnitTypeClass>();
	tie_heavy_type->MaxStrength = heavy_type->MaxStrength;
	tie_heavy_type->Armor = heavy_type->Armor;
	tie_heavy_type->IsLegalTarget = true;
	tie_heavy_type->CanApproachTarget = true;
	tie_heavy_type->Speed = SPEED_TRACK;
	tie_heavy_type->MZone = MZONE_NORMAL;
	tie_heavy_type->MovementRestrictedTo = LAND_NONE;
	tie_heavy_type->SpecialThreatValue = heavy_type->SpecialThreatValue;
	tie_heavy_type->Weapons[0].Weapon = heavy_weapon;

	for (int a = 0; a < ARMOR_COUNT; ++a) {
		const_cast<WarheadTypeClass *>(f.Weapon->WarheadPtr)->Modifier[a] = 1.0;
	}
	const_cast<WarheadTypeClass *>(f.Weapon->WarheadPtr)->Modifier[ARMOR_STEEL] = 0.85;
	const_cast<WarheadTypeClass *>(f.Weapon->WarheadPtr)->Modifier[ARMOR_LIGHT] = 1.35;

	UnitTypeClass * target_types[4] = {f.Type, heavy_type, unarmed_type, dual_type};
	auto & units = f.Units;
	auto const method = ThreatType(THREAT_GROUND);

	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, true, true);
		std::mt19937 rng(9876543);
		auto const pruned_start = MTCombat::Pruned_Buckets_For_Test();
		int ties_tested = 0;
		for (int round = 0; round < 80; ++round) {
			f.Houses[0]->Enemy = (round % 3 == 0) ? house3->HeapID : f.Houses[1]->HeapID;
			f.Houses[1]->Enemy = (round % 2 == 0) ? f.Houses[0]->HeapID : HOUSE_NONE;
			f.Houses[0]->IsAllToHunt = (round % 5 == 0);
			f.Houses[1]->IsAllToHunt = (round % 7 == 0);
			for (std::size_t i = 0; i < units.size(); ++i) {
				auto * u = units[i];
				u->House = all_houses[i % 4];
				// Keep seekers on single-weapon types while mixing all 4 target types across houses and buckets.
				u->Class = (i < 12) ? (i % 2 == 0 ? f.Type : heavy_type) : target_types[(i + round) % 4];
				u->Position = Coord(f.Cells[(rng() % f.Cells.size())]);
				u->Strength = 1 + int(rng() % u->Class->MaxStrength);
				u->EstimatedHealth = u->Strength;
				u->TarCom = nullptr;
				u->NavCom = nullptr;
				u->IsInLimbo = u->Disguised = u->IsOnBridge = false;
				u->Cloak = UNCLOAKED;
				u->IsActive = u->IsInPlayfield = u->IsDown = u->IsDiscoveredByPlayer = true;
				u->Veterancy.Set_Rookie(true);
				if ((i + round) % 6 == 0) u->Veterancy.Set_Elite(true);
			}
			// Force an exact highest-score tie across distinct enemy houses, unit types, and 4x4 spatial buckets.
			bool const tie_round = (round % 4 == 0);
			if (tie_round) {
				Cell const center = Middle_Cell(f);
				Cell far_corner = f.Cells[0];
				for (Cell const & c : f.Cells) {
					if ((c.X - center.X) * (c.X - center.X) + (c.Y - center.Y) * (c.Y - center.Y) >
						(far_corner.X - center.X) * (far_corner.X - center.X) + (far_corner.Y - center.Y) * (far_corner.Y - center.Y)) {
						far_corner = c;
					}
				}
				f.Houses[0]->Enemy = HOUSE_NONE;
				f.Houses[0]->IsAllToHunt = false;
				for (std::size_t i = 1; i < units.size(); ++i) {
					if (units[i]->House != f.Houses[0] && units[i]->House != f.Houses[2]) {
						units[i]->Class = unarmed_type;
						units[i]->Strength = units[i]->EstimatedHealth = 10;
						units[i]->Veterancy.Set_Rookie(true);
						units[i]->Position = far_corner.As_Coord();
					}
				}
				units[0]->House = f.Houses[0];
				units[0]->Class = f.Type;
				units[0]->Position = center.As_Coord();
				bool const swap_sides = (round % 8 == 4);
				units[5]->House = swap_sides ? house3 : f.Houses[1];
				units[37]->House = swap_sides ? f.Houses[1] : house3;
				units[5]->Class = swap_sides ? tie_heavy_type : heavy_type;
				units[37]->Class = swap_sides ? heavy_type : tie_heavy_type;
				units[5]->Strength = units[37]->Strength = heavy_type->MaxStrength;
				units[5]->EstimatedHealth = units[37]->EstimatedHealth = heavy_type->MaxStrength;
				units[5]->Veterancy.Set_Rookie(true);
				units[37]->Veterancy.Set_Rookie(true);
				units[5]->Position = Cell(swap_sides ? center.X - 4 : center.X + 4, center.Y).As_Coord();
				units[37]->Position = Cell(swap_sides ? center.X + 4 : center.X - 4, center.Y).As_Coord();
				++ties_tested;
			}

			MTCombat::LogicScope scope;
			MTCombat::Set_Enabled_For_Test(true);
			MTCombat::Begin_Wave(f.Logic, 0);
			for (std::size_t i = 0; i < 16; ++i) {
				auto * seeker = units[i];
				Coord const origin = (tie_round && i == 0) ? seeker->Position
					: ((round + i) % 3 == 0 ? COORD_NONE : seeker->Position);
				bool const only_enemy = (tie_round && i == 0) ? false : ((round + i) % 9 == 0);
				auto const saved_rng = Scen->RandomNumber;
				MTCombat::Set_Enabled_For_Test(false);
				auto * serial = seeker->Greatest_Threat(method, origin, only_enemy);
				auto const serial_rng = Scen->RandomNumber;
				Scen->RandomNumber = saved_rng;
				MTCombat::Set_Enabled_For_Test(true);
				MTCombat::Before_Logic_Object(seeker);
				auto * actual = seeker->Greatest_Threat(method, origin, only_enemy);
				MTCombat::After_Logic_Object(seeker);
				if (actual != serial || !RngFields::Same(serial_rng, Scen->RandomNumber) ||
					(tie_round && i == 0 && actual != units[5])) {
					std::fprintf(stderr, "heterogeneous bucket mismatch workers=%d round=%d seeker=%zu serial=%p actual=%p\n",
						workers, round, i, (void *)serial, (void *)actual);
					::Houses.Delete(house3);
					return false;
				}
			}
			MTCombat::End_Wave();
		}
		if (!ties_tested || MTCombat::Pruned_Buckets_For_Test() == pruned_start) {
			::Houses.Delete(house3);
			return false;
		}
		std::printf("workers=%d heterogeneous 4-house bucket rounds=80 ties=%d pruned=%llu mismatches=0\n",
			workers, ties_tested, MTCombat::Pruned_Buckets_For_Test() - pruned_start);
	}

	::Houses.Delete(house3);
	f.Houses[0]->Enemy = f.Houses[1]->Enemy = HOUSE_NONE;
	f.Houses[0]->IsAllToHunt = f.Houses[1]->IsAllToHunt = false;
	for (int a = 0; a < ARMOR_COUNT; ++a) {
		const_cast<WarheadTypeClass *>(f.Weapon->WarheadPtr)->Modifier[a] = 0.0;
	}
	const_cast<WarheadTypeClass *>(f.Weapon->WarheadPtr)->Modifier[f.Type->Armor] = 1.0;
	for (std::size_t i = 0; i < units.size(); ++i) {
		units[i]->House = f.Houses[i % 2];
		units[i]->Class = f.Type;
		units[i]->Strength = units[i]->EstimatedHealth = f.Type->MaxStrength;
		units[i]->Veterancy.Set_Rookie(true);
		units[i]->TarCom = nullptr;
	}
	return true;
}

bool Check_Firing_Out_Of_Range_Parity(Fixture & f)
{
	auto * shooter = f.Units[0];
	auto * target = f.Units[1];
	shooter->House = f.Houses[0];
	target->House = f.Houses[1];
	shooter->Class = target->Class = f.Type;
	shooter->Arm = 0;
	shooter->NavCom = nullptr;
	auto * bullet = const_cast<BulletTypeClass *>(f.Weapon->Bullet);
	bool const saved_elev = bullet->SubjectToElevation;
	bool const saved_arcing = bullet->IsArcing;
	bool const saved_cliffs = bullet->SubjectToCliffs;
	bool const saved_omni = f.Weapon->OmniFire;
	int const saved_range = f.Weapon->Range;
	int const saved_min_range = f.Weapon->MinimumRange;
	int const saved_attack = f.Weapon->Attack;
	bullet->IsArcing = false;
	bullet->SubjectToCliffs = false;
	f.Weapon->MinimumRange = 0;
	f.Weapon->OmniFire = false;
	Rule->ElevationIncrement = 1;
	Rule->ElevationIncrementBonus = 0.5;
	Rule->ElevationBonusCap = 2.0;

	Cell const base = Middle_Cell(f);
	Map[base].Height = 4;
	shooter->Position = Coord(base, 4 * LEVEL_LEPTON_H);

	// With OmniFire=false and shooter facing West while target is East, in-range yields FIRE_FACING (mutating Desired facing)
	// while out-of-range yields FIRE_RANGE (fast-path early return), testing exact lepton-boundary parity without spawning bullets.
	for (int elev = 0; elev < 2; ++elev) {
		bullet->SubjectToElevation = elev != 0;
		f.Weapon->Range = 1280;
		for (int dx_leptons = 1200; dx_leptons <= 2600; dx_leptons += 32) {
			Coord tpos = shooter->Position;
			tpos.X += dx_leptons;
			Cell const tcell = tpos.As_Cell();
			Map[tcell].Height = 0;
			tpos.Z = 0;
			target->Position = tpos;
			shooter->TarCom = target;
			shooter->Arm = 0;
			shooter->NavCom = nullptr;
			shooter->PrimaryFacing.Set(DirType(DIR_W));
			shooter->SecondaryFacing.Set(DirType(DIR_W));
			int expected_range = f.Weapon->Range;
			if (bullet->SubjectToElevation) {
				int const diff = std::max(0, Map[base].GetLevel() - Map[tcell].GetLevel());
				double const bonus = std::min((diff / Rule->ElevationIncrement) * Rule->ElevationIncrementBonus, Rule->ElevationBonusCap);
				int const height = LEVEL_LEPTON_H * diff;
				int const range_b = static_cast<int>(bonus) << 8;
				expected_range += static_cast<int>(fastmath::sqrt(static_cast<double>(range_b * range_b + height * height)));
			}
			double const ddx = shooter->Position.X - target->Position.X;
			double const ddy = shooter->Position.Y - target->Position.Y;
			double const ddz = shooter->Position.Z - target->Position.Z;
			int const retail_dist = static_cast<int>(fastmath::sqrt(ddx * ddx + ddy * ddy + ddz * ddz));
			FireErrorType const independent_err = retail_dist <= expected_range ? FIRE_FACING : FIRE_RANGE;
			FireErrorType const err = shooter->Can_Fire(target, 0, true);
			shooter->IsFiring = false;
			shooter->Firing_AI();
			bool const rotated = shooter->PrimaryFacing.Desired() != DirType(DIR_W)
				|| shooter->SecondaryFacing.Desired() != DirType(DIR_W);
			if (err != independent_err || rotated != (independent_err == FIRE_FACING)) {
				std::fprintf(stderr, "Firing_AI boundary mismatch elev=%d dx=%d err=%d rotated=%d\n",
					elev, dx_leptons, int(err), int(rotated));
				f.Weapon->OmniFire = saved_omni;
				Map[base].Height = 0;
				bullet->SubjectToElevation = saved_elev;
				f.Weapon->Range = saved_range;
				shooter->TarCom = nullptr;
				return false;
			}
			if (err == FIRE_RANGE) {
				shooter->IsFiring = true;
				shooter->Firing_AI();
				if (shooter->IsFiring) {
					f.Weapon->OmniFire = saved_omni;
					Map[base].Height = 0;
					bullet->SubjectToElevation = saved_elev;
					f.Weapon->Range = saved_range;
					shooter->TarCom = nullptr;
					return false;
				}
			}
		}
	}

	// Negative-damage repair weapon on full-health friendly unit keeps TarCom out-of-range (FIRE_RANGE) and clears it in-range (FIRE_ILLEGAL).
	f.Weapon->Attack = -50;
	target->House = shooter->House;
	target->Strength = f.Type->MaxStrength;
	target->Position = Cell(base.X + 12, base.Y).As_Coord();
	shooter->TarCom = target;
	shooter->Arm = 0;
	shooter->Firing_AI();
	bool const kept_out_of_range = shooter->TarCom == target;
	target->Position = Cell(base.X + 2, base.Y).As_Coord();
	shooter->Firing_AI();
	bool const cleared_repair = kept_out_of_range && shooter->TarCom == nullptr;

	// Negative ElevationIncrementBonus squares to a larger range bonus in Elevation_Distance and must bypass fast L-inf cutoff.
	f.Weapon->Attack = saved_attack;
	target->House = f.Houses[1];
	bullet->SubjectToElevation = true;
	double const saved_inc_bonus = Rule->ElevationIncrementBonus;
	Rule->ElevationIncrementBonus = -3.0;
	f.Weapon->Range = 1280;
	Coord neg_bonus_pos = Coord(base, 0);
	neg_bonus_pos.X += 2600;
	Map[neg_bonus_pos.As_Cell()].Height = 0;
	target->Position = neg_bonus_pos;
	shooter->TarCom = target;
	shooter->Arm = 0;
	shooter->NavCom = nullptr;
	shooter->PrimaryFacing.Set(DirType(DIR_W));
	shooter->SecondaryFacing.Set(DirType(DIR_W));
	FireErrorType const neg_bonus_err = shooter->Can_Fire(target, 0, true);
	shooter->IsFiring = false;
	shooter->Firing_AI();
	bool const neg_bonus_rotated = shooter->PrimaryFacing.Desired() != DirType(DIR_W)
		|| shooter->SecondaryFacing.Desired() != DirType(DIR_W);
	Rule->ElevationIncrementBonus = saved_inc_bonus;
	bool const neg_bonus_ok = (neg_bonus_err == FIRE_FACING) && neg_bonus_rotated;

	f.Weapon->OmniFire = saved_omni;
	f.Weapon->Attack = saved_attack;
	f.Weapon->Range = saved_range;
	f.Weapon->MinimumRange = saved_min_range;
	bullet->SubjectToElevation = saved_elev;
	bullet->IsArcing = saved_arcing;
	bullet->SubjectToCliffs = saved_cliffs;
	Map[base].Height = 0;
	target->House = f.Houses[1];
	shooter->TarCom = nullptr;
	shooter->Arm = 0;
	shooter->TurretAnimFrame = 0;
	if (!cleared_repair || !neg_bonus_ok) return false;
	std::printf("Firing_AI out-of-range fast-path lepton-boundary, elevation, IsFiring, and repair parity matched\n");
	return true;
}

struct MutatingNavCell : CellClass {
	UnitClass * Victim = nullptr;
	int Calls = 0;

	explicit MutatingNavCell(NoInitClass const & x) : CellClass(x) {}

	Coord Center_Coord() const override
	{
		++const_cast<MutatingNavCell *>(this)->Calls;
		if (Victim) Victim->Cloak = CLOAKED;
		return CellID.As_Coord();
	}
};

struct MovingCoverOccupier : UnitClass {
	UnitClass * Mover = nullptr;
	UnitClass * Host = nullptr;
	Coord NewPos{};
	bool WaveCleanAtCallback = true;
	int Calls = 0;

	explicit MovingCoverOccupier(NoInitClass const & x) : UnitClass(x) {}

	RTTIType Fetch_RTTI() const override
	{
		auto * self = const_cast<MovingCoverOccupier *>(this);
		++self->Calls;
		self->WaveCleanAtCallback = MTCombat::Is_Wave_Clean_For_Test();
		if (Mover) Mover->Position = NewPos;
		if (Host) Host->IsActive = false;
		return RTTI_UNIT;
	}
};

struct CountingWeaponUnit : UnitClass {
	mutable int WeaponCalls = 0;

	explicit CountingWeaponUnit(NoInitClass const & x) : UnitClass(x) {}

	WeaponDataStruct const * Get_Class_Weapon_Data(int which) const override
	{
		++WeaponCalls;
		return UnitClass::Get_Class_Weapon_Data(which);
	}
};

struct TypeSwitchingHealUnit : UnitClass {
	UnitTypeClass * UpgradedType = nullptr;

	explicit TypeSwitchingHealUnit(NoInitClass const & x) : UnitClass(x) {}

	bool Is_Voxel_Loaded() const override { return false; }
	bool Is_Radar_Visible(DetectedType &) const override { return false; }

	bool Should_Self_Heal_Now() const override
	{
		if (UpgradedType) {
			const_cast<TypeSwitchingHealUnit *>(this)->Class = UpgradedType;
		}
		return false;
	}
};

bool Check_Edge_And_Parity_Regressions(Fixture & f)
{
	auto & units = f.Units;
	auto const method = ThreatType(THREAT_GROUND);

	// Invalid mission index and unbacked cell during speculative wave capture omit row without touching InvalidCell.
	Cell const mnone_seeker = Middle_Cell(f);
	Cell mnone_far = f.Cells[0];
	for (Cell const & c : f.Cells) {
		if ((c.X - mnone_seeker.X) * (c.X - mnone_seeker.X) + (c.Y - mnone_seeker.Y) * (c.Y - mnone_seeker.Y) >
			(mnone_far.X - mnone_seeker.X) * (mnone_far.X - mnone_seeker.X) + (mnone_far.Y - mnone_seeker.Y) * (mnone_far.Y - mnone_seeker.Y)) {
			mnone_far = c;
		}
	}
	units[0]->Position = mnone_seeker.As_Coord();
	for (std::size_t i = 1; i < units.size(); ++i) {
		if (units[i]->House != units[0]->House) {
			units[i]->Position = mnone_far.As_Coord();
		}
	}
	units[5]->Position = Cell(mnone_seeker.X + 1, mnone_seeker.Y).As_Coord();
	int const unbacked_idx = units[3]->Position.As_Cell().Y * MAP_CELL_W + units[3]->Position.As_Cell().X;
	CellClass * const saved_cell_ptr = Map.Array[unbacked_idx];
	MissionType const saved_mission = units[5]->CurrentMission;
	units[5]->CurrentMission = MISSION_NONE;
	Map.Array[unbacked_idx] = nullptr;
	InvalidCell.CellID = CELL_NONE;
	MTRuntime::Configure(4, true, true);
	MTCombat::Set_Enabled_For_Test(true);
	MTCombat::Begin_Wave(f.Logic, 0);
	bool const invalid_untouched_by_capture = (InvalidCell.CellID == CELL_NONE);
	Map.Array[unbacked_idx] = saved_cell_ptr;
	// Restore mission after Begin_Wave to verify capture-omitted row participates in live scans and wins.
	units[5]->CurrentMission = saved_mission;
	MTCombat::Set_Enabled_For_Test(false);
	auto * expected_restored = units[0]->Greatest_Threat(method, units[0]->Position, false);
	MTCombat::Set_Enabled_For_Test(true);
	auto * actual_restored = units[0]->Greatest_Threat(method, units[0]->Position, false);
	// Also verify live CanAutoTargetObject safely rejects MISSION_NONE without indexing MissionControl[-1].
	units[5]->CurrentMission = MISSION_NONE;
	MTCombat::Set_Enabled_For_Test(false);
	auto * expected_mnone = units[0]->Greatest_Threat(method, units[0]->Position, false);
	MTCombat::Set_Enabled_For_Test(true);
	auto * actual_mnone = units[0]->Greatest_Threat(method, units[0]->Position, false);
	MTCombat::End_Wave();
	units[5]->CurrentMission = saved_mission;
	if (!invalid_untouched_by_capture || expected_restored != units[5] || actual_restored != units[5] ||
		actual_mnone != expected_mnone || actual_mnone == units[5]) {
		std::fprintf(stderr, "MISSION_NONE / unbacked cell capture regression failed\n");
		return false;
	}

	// Tiny negative distance coefficients (-1e-20 zero-coeff, ~9M-cell threshold, and ~603k-lepton crossing) with real bound-to-score gap.
	double const saved_dist_coeff = f.Type->TargetDistanceCoefficient;
	double const saved_str_coeff = f.Type->TargetStrengthCoefficient;
	double const saved_eff_coeff = f.Type->TargetEffectivenessCoefficient;
	double const saved_my_coeff = f.Type->MyEffectivenessCoefficient;
	int const saved_enemy_bonus = Rule->EnemyHouseThreatBonus;
	for (int sub = 0; sub < 3; ++sub) {
		Coord query_coord = COORD_NONE;
		if (sub == 0) {
			f.Type->TargetDistanceCoefficient = -1e-20;
			f.Type->TargetStrengthCoefficient = 0.0;
			f.Type->TargetEffectivenessCoefficient = 0.0;
			f.Type->MyEffectivenessCoefficient = 0.0;
			Rule->EnemyHouseThreatBonus = 0;
		} else if (sub == 1) {
			// Non-retaliating target scores -90 (99910) while fabs(TargetEffectCoefficient) upper bound is +90 (100090), yielding ~9.05M-cell crossing.
			f.Type->TargetDistanceCoefficient = -2e-5;
			f.Type->TargetStrengthCoefficient = 0.0;
			f.Type->TargetEffectivenessCoefficient = -90.0;
			f.Type->MyEffectivenessCoefficient = 0.0;
			Rule->EnemyHouseThreatBonus = 0;
		} else {
			// Same 180-point bound-to-score gap in lepton coordinates yields ~603k-lepton crossing inside (RangeCells, 1048576).
			f.Type->TargetDistanceCoefficient = -3e-4;
			f.Type->TargetStrengthCoefficient = 0.0;
			f.Type->TargetEffectivenessCoefficient = -90.0;
			f.Type->MyEffectivenessCoefficient = 0.0;
			Rule->EnemyHouseThreatBonus = 0;
			query_coord = units[0]->Position;
		}
		MTCombat::Begin_Wave(f.Logic, 0);
		MTCombat::Set_Enabled_For_Test(false);
		auto * expected_tiny = units[0]->Greatest_Threat(method, query_coord, false);
		MTCombat::Set_Enabled_For_Test(true);
		auto * actual_tiny = units[0]->Greatest_Threat(method, query_coord, false);
		MTCombat::End_Wave();
		if (actual_tiny != expected_tiny) {
			f.Type->TargetDistanceCoefficient = saved_dist_coeff;
			f.Type->TargetStrengthCoefficient = saved_str_coeff;
			f.Type->TargetEffectivenessCoefficient = saved_eff_coeff;
			f.Type->MyEffectivenessCoefficient = saved_my_coeff;
			Rule->EnemyHouseThreatBonus = saved_enemy_bonus;
			std::fprintf(stderr, "Compute_Sq_Prune large threshold regression failed sub=%d\n", sub);
			return false;
		}
	}
	f.Type->TargetDistanceCoefficient = saved_dist_coeff;
	f.Type->TargetStrengthCoefficient = saved_str_coeff;
	f.Type->TargetEffectivenessCoefficient = saved_eff_coeff;
	f.Type->MyEffectivenessCoefficient = saved_my_coeff;
	Rule->EnemyHouseThreatBonus = saved_enemy_bonus;

	// Deployed DeployFire target selecting an empty DeployFireWeapon slot scores 0 weapon threat when deployed.
	auto * deploy_type = f.Make<UnitTypeClass>();
	deploy_type->MaxStrength = f.Type->MaxStrength;
	deploy_type->Armor = f.Type->Armor;
	deploy_type->IsLegalTarget = true;
	deploy_type->Speed = SPEED_TRACK;
	deploy_type->MZone = MZONE_NORMAL;
	deploy_type->MovementRestrictedTo = LAND_NONE;
	deploy_type->DeployFire = true;
	deploy_type->DeployFireWeapon = 1;
	auto * fierce_weapon = f.Make<WeaponTypeClass>();
	fierce_weapon->Burst = 1;
	fierce_weapon->Attack = 200;
	fierce_weapon->Range = 1536;
	fierce_weapon->Bullet = f.Weapon->Bullet;
	auto * fierce_wh = f.Make<WarheadTypeClass>();
	for (int a = 0; a < ARMOR_COUNT; ++a) fierce_wh->Modifier[a] = 8.0;
	fierce_weapon->WarheadPtr = fierce_wh;
	deploy_type->Weapons[0].Weapon = fierce_weapon;
	deploy_type->Weapons[1].Weapon = nullptr;

	Cell const seeker_cell = Middle_Cell(f);
	Cell far_enemy_cell = f.Cells[0];
	for (Cell const & c : f.Cells) {
		if ((c.X - seeker_cell.X) * (c.X - seeker_cell.X) + (c.Y - seeker_cell.Y) * (c.Y - seeker_cell.Y) >
			(far_enemy_cell.X - seeker_cell.X) * (far_enemy_cell.X - seeker_cell.X) + (far_enemy_cell.Y - seeker_cell.Y) * (far_enemy_cell.Y - seeker_cell.Y)) {
			far_enemy_cell = c;
		}
	}
	units[0]->Position = seeker_cell.As_Coord();
	for (std::size_t i = 1; i < units.size(); ++i) {
		if (units[i]->House != units[0]->House) {
			units[i]->Position = far_enemy_cell.As_Coord();
		}
	}
	units[1]->Class = f.Type;
	units[1]->Position = Cell(seeker_cell.X + 4, seeker_cell.Y).As_Coord();
	units[3]->Class = deploy_type;
	units[3]->Position = Cell(seeker_cell.X, seeker_cell.Y + 4).As_Coord();
	for (bool deployed : {false, true}) {
		units[3]->Deployed = deployed;
		MTCombat::Begin_Wave(f.Logic, 0);
		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_df = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		auto * act_df = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::End_Wave();
		if (act_df != exp_df) {
			std::fprintf(stderr, "DeployFire deployed=%d parity failed\n", int(deployed));
			units[3]->Deployed = false;
			units[3]->Class = f.Type;
			return false;
		}
	}
	units[3]->Deployed = false;
	units[3]->Class = f.Type;

	// Live warhead modifier mutation on captured type and OpenTransportWeapon >= 2 target fallback.
	{
		auto * mutable_type = f.Make<UnitTypeClass>();
		mutable_type->MaxStrength = f.Type->MaxStrength;
		mutable_type->Armor = f.Type->Armor;
		mutable_type->IsLegalTarget = true;
		mutable_type->Speed = SPEED_TRACK;
		mutable_type->MZone = MZONE_NORMAL;
		mutable_type->MovementRestrictedTo = LAND_NONE;
		auto * mutable_weapon = f.Make<WeaponTypeClass>();
		mutable_weapon->Burst = 1;
		mutable_weapon->Attack = 100;
		mutable_weapon->Range = 1536;
		mutable_weapon->Bullet = f.Weapon->Bullet;
		auto * mutable_wh = f.Make<WarheadTypeClass>();
		for (int a = 0; a < ARMOR_COUNT; ++a) mutable_wh->Modifier[a] = 0.05;
		mutable_weapon->WarheadPtr = mutable_wh;
		mutable_type->Weapons[0].Weapon = mutable_weapon;

		units[1]->Class = f.Type;
		units[1]->Position = Cell(seeker_cell.X + 2, seeker_cell.Y).As_Coord();
		units[3]->Class = mutable_type;
		units[3]->TarCom = units[0];
		units[3]->Position = Cell(seeker_cell.X, seeker_cell.Y + 7).As_Coord();
		MTCombat::LogicScope scope;
		MTCombat::Begin_Wave(f.Logic, 0);
		// Mutate warhead modifier in place after Capture during an untrusted dispatch.
		for (int a = 0; a < ARMOR_COUNT; ++a) mutable_wh->Modifier[a] = 100.0;
		MTCombat::Invalidate_Wave();
		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_mut_wh = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		MTCombat::Before_Logic_Object(units[0]);
		auto * act_mut_wh = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		MTCombat::End_Wave();

		mutable_type->OpenTransportWeapon = 2;
		MTCombat::Begin_Wave(f.Logic, 0);
		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_otw = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		MTCombat::Before_Logic_Object(units[0]);
		auto * act_otw = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		MTCombat::End_Wave();
		units[3]->TarCom = nullptr;
		units[3]->Class = f.Type;
		if (act_mut_wh != exp_mut_wh || act_mut_wh != units[3] || act_otw != exp_otw) {
			std::fprintf(stderr, "Refresh_Target_Types / OpenTransportWeapon parity failed\n");
			return false;
		}

		// Destroyed captured UnitTypeClass after last unit switches away must not be dereferenced during live refresh.
#ifdef _WIN32
		void * raw_page = ::VirtualAlloc(nullptr, sizeof(UnitTypeClass), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
		if (!raw_page) return false;
		auto * transient_type = ::new (raw_page) UnitTypeClass(NoInitClass{});
		transient_type->MaxStrength = f.Type->MaxStrength;
		transient_type->Armor = f.Type->Armor;
		transient_type->IsLegalTarget = true;
		transient_type->Speed = SPEED_TRACK;
		transient_type->MZone = MZONE_NORMAL;
		transient_type->MovementRestrictedTo = LAND_NONE;
		transient_type->Weapons[0].Weapon = f.Weapon;
		units[3]->Class = transient_type;
		MTCombat::Begin_Wave(f.Logic, 0);
		units[3]->Class = f.Type;
		DWORD old_prot = 0;
		if (!::VirtualProtect(raw_page, sizeof(UnitTypeClass), PAGE_NOACCESS, &old_prot)) {
			::VirtualFree(raw_page, 0, MEM_RELEASE);
			return false;
		}
		MTCombat::Invalidate_Wave();
		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_freed = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		auto * act_freed = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Before_Logic_Object(units[0]);
		auto * act_freed_clean = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		MTCombat::End_Wave();
		::VirtualFree(raw_page, 0, MEM_RELEASE);
		if (act_freed != exp_freed || act_freed_clean != exp_freed) {
			std::fprintf(stderr, "Destroyed UnitTypeClass refresh UAF regression failed\n");
			return false;
		}
#endif

		// Same-wave T -> U -> T type flip on an unmoved non-predicted enemy must not prune via invalidated captured TypeIndex.
		auto * type_t = f.Make<UnitTypeClass>();
		type_t->MaxStrength = f.Type->MaxStrength;
		type_t->Armor = f.Type->Armor;
		type_t->IsLegalTarget = true;
		type_t->Speed = SPEED_TRACK;
		type_t->MZone = MZONE_NORMAL;
		type_t->MovementRestrictedTo = LAND_NONE;
		type_t->Weapons[0].Weapon = f.Weapon;
		auto * type_u = f.Make<UnitTypeClass>();
		type_u->MaxStrength = f.Type->MaxStrength;
		type_u->Armor = f.Type->Armor;
		type_u->IsLegalTarget = false;
		type_u->Speed = SPEED_TRACK;
		type_u->MZone = MZONE_NORMAL;
		type_u->MovementRestrictedTo = LAND_NONE;
		type_u->Weapons[0].Weapon = f.Weapon;

		units[5]->Class = f.Type;
		units[5]->Position = Cell(seeker_cell.X + 1, seeker_cell.Y).As_Coord();
		units[1]->Class = f.Type;
		units[1]->Position = Cell(seeker_cell.X + 5, seeker_cell.Y).As_Coord();
		units[3]->Class = type_t;
		units[3]->Position = Cell(seeker_cell.X, seeker_cell.Y + 3).As_Coord();
		MTCombat::Begin_Wave(f.Logic, 0);
		// Move predicted winner units[5] far away and flip units[3] T -> U so slot 1 (type_t) is discarded on the first scan.
		units[5]->Position = far_enemy_cell.As_Coord();
		units[3]->Class = type_u;
		MTCombat::Invalidate_Wave();
		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_tu = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		auto * act_tu = units[0]->Greatest_Threat(method, units[0]->Position, false);
		// Flip units[3] back U -> T in the same wave without moving it; units[3] at 3 cells must beat units[1] at 5 cells.
		units[3]->Class = type_t;
		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_tut = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		auto * act_tut = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Before_Logic_Object(units[0]);
		auto * act_tut_clean = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		MTCombat::End_Wave();
		units[3]->Class = f.Type;
		if (act_tu != exp_tu || act_tu != units[1] || exp_tut != units[3] || act_tut != units[3] || act_tut_clean != units[3]) {
			std::fprintf(stderr, "Same-wave T->U->T type flip regression failed\n");
			return false;
		}
	}

	// Queued MISSION_GUARD Edge_Of_World_AI, uncached Approach_Target weapon lookup count, and Should_Self_Heal_Now type switch.
	{
		int const saved_rad = Rule->RadApplicationDelay;
		int const saved_uh_frames = Rule->SelfHealUnitFrames;
		int const saved_ih_frames = Rule->SelfHealInfantryFrames;
		int const saved_uh_amt = Rule->SelfHealUnitAmount;
		int const saved_house_uh = f.Houses[0]->UnitsSelfHeal;
		Rule->RadApplicationDelay = 30;
		Rule->SelfHealUnitFrames = 1;
		Rule->SelfHealInfantryFrames = 30;
		Rule->SelfHealUnitAmount = 10;
		f.Houses[0]->UnitsSelfHeal = 1;

		DSurface dummy_radar;
		Map.RadarSurface = &dummy_radar;
		TacticalMap = f.Make<Tactical>();
		Cell const out_of_radar_cell(1, 1);
		int const out_idx = out_of_radar_cell.Y * MAP_CELL_W + out_of_radar_cell.X;
		CellClass * const saved_out_cell = Map.Array[out_idx];
		if (!Map.Array[out_idx]) {
			auto * c = f.Make<CellClass>();
			c->CellID = out_of_radar_cell;
			c->Land = LAND_CLEAR;
			c->Passability = PASSABLE_LAND;
			Map.Array[out_idx] = c;
		}
		auto * edge_unit = f.Make<UnitClass>();
		f.Init_Unit(edge_unit, 99);
		Technos.Delete(edge_unit);
		edge_unit->SetLinkCount(1);
		edge_unit->IsInLimbo = true;
		edge_unit->IsInPlayfield = true;
		edge_unit->IsDumping = true;
		edge_unit->CurrentMission = MISSION_NONE;
		edge_unit->MissionQueue = MISSION_GUARD;
		edge_unit->Position = out_of_radar_cell.As_Coord();
		edge_unit->QueuedVoiceIndex = -1;
		edge_unit->TargetingTimer = 10;
		edge_unit->CurrentRanking = edge_unit->Veterancy.Remaining_Levels();
		edge_unit->AI();
		bool const edge_deleted = MTCombat::Is_Native_Unit(*edge_unit) && !edge_unit->IsActive
			&& edge_unit->CurrentMission == MISSION_NONE && ObjectsToDelete.ID(edge_unit) != -1;
		ObjectsToDelete.Delete(edge_unit);
		edge_unit->RadioLinks.Clear();
		Map.Array[out_idx] = saved_out_cell;

		auto * derived_seeker = f.Make<CountingWeaponUnit>();
		f.Init_Unit(derived_seeker, 100);
		Technos.Delete(derived_seeker);
		derived_seeker->SetLinkCount(1);
		derived_seeker->Position = Cell(seeker_cell.X + 7, seeker_cell.Y).As_Coord();
		units[1]->Position = seeker_cell.As_Coord();
		auto run_derived_approach = [&](bool enabled) {
			MTCombat::Set_Enabled_For_Test(enabled);
			derived_seeker->WeaponCalls = 0;
			derived_seeker->TarCom = units[1];
			derived_seeker->NavCom = nullptr;
			derived_seeker->unknown_bool_6AC = true;
			(void)derived_seeker->Approach_Target(false);
			return derived_seeker->WeaponCalls;
		};
		int const calls_disabled = run_derived_approach(false);
		int const calls_enabled = run_derived_approach(true);
		derived_seeker->TarCom = nullptr;
		derived_seeker->NavCom = nullptr;
		derived_seeker->RadioLinks.Clear();

		auto * upgraded_type = f.Make<UnitTypeClass>();
		upgraded_type->MaxStrength = f.Type->MaxStrength + 200;
		upgraded_type->Armor = f.Type->Armor;
		upgraded_type->Speed = SPEED_TRACK;
		upgraded_type->MZone = MZONE_NORMAL;
		upgraded_type->Weapons[0].Weapon = f.Weapon;
		auto * heal_unit = f.Make<TypeSwitchingHealUnit>();
		f.Init_Unit(heal_unit, 102);
		Technos.Delete(heal_unit);
		heal_unit->UpgradedType = upgraded_type;
		heal_unit->Position = seeker_cell.As_Coord();
		heal_unit->Strength = f.Type->MaxStrength;
		heal_unit->QueuedVoiceIndex = -1;
		heal_unit->TargetingTimer = 10;
		heal_unit->CurrentRanking = heal_unit->Veterancy.Remaining_Levels();
		heal_unit->CurrentMission = MISSION_SLEEP;
		heal_unit->TechnoClass::AI();
		bool const healed_after_type_switch = heal_unit->Strength == f.Type->MaxStrength + 10;
		TacticalMap = nullptr;
		Map.RadarSurface = nullptr;

		Rule->RadApplicationDelay = saved_rad;
		Rule->SelfHealUnitFrames = saved_uh_frames;
		Rule->SelfHealInfantryFrames = saved_ih_frames;
		Rule->SelfHealUnitAmount = saved_uh_amt;
		f.Houses[0]->UnitsSelfHeal = saved_house_uh;
		// Retail Approach_Target invokes Get_Class_Weapon_Data twice in What_Weapon_Should_I_Use, once for maxrange, and once on the first clear ring probe.
		constexpr int expected_retail_weapon_calls = 4;
		if (!edge_deleted || calls_enabled != expected_retail_weapon_calls ||
			calls_disabled != expected_retail_weapon_calls || !healed_after_type_switch) {
			std::fprintf(stderr, "Queued guard / weapon call count / self-heal type-switch regression failed (%d, %d vs %d, %d)\n",
				int(edge_deleted), calls_enabled, calls_disabled, int(healed_after_type_switch));
			return false;
		}
	}

	// Foreign cell occupier inside Has_Hiding_Cover revokes WaveClean so the next scanner picks the moved enemy.
	{
		bool const saved_game_active = GameActive;
		bool const saved_can_hide = f.Type->CanBeHidden;
		GameActive = true;
		f.Type->CanBeHidden = true;

		Cell const host_cell(seeker_cell.X - 3, seeker_cell.Y);
		Cell const next_seeker_cell(seeker_cell.X, seeker_cell.Y - 3);
		units[2]->Position = next_seeker_cell.As_Coord();
		units[4]->Position = host_cell.As_Coord();
		units[1]->Position = Cell(next_seeker_cell.X + 5, next_seeker_cell.Y).As_Coord();
		units[3]->Position = far_enemy_cell.As_Coord();

		MTCombat::LogicScope scope;
		MTCombat::Begin_Wave(f.Logic, 0);
		MTCombat::Before_Logic_Object(units[0]);
		(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		if (!MTCombat::Is_Wave_Clean_For_Test()) {
			GameActive = saved_game_active;
			f.Type->CanBeHidden = saved_can_hide;
			return false;
		}

		// Begin dispatch on units[4] while its cell has no occupiers, then attach a derived occupier before TechnoClass::AI().
		CellClass & cover = Map[host_cell];
		ObjectClass * const saved_occ = cover.OccupierPtr;
		cover.OccupierPtr = nullptr;
		MTCombat::Before_Logic_Object(units[4]);
		bool const was_clean_on_entry = MTCombat::Is_Wave_Clean_For_Test();

		auto * foreign_occ = f.Make<MovingCoverOccupier>();
		Technos.Delete(foreign_occ);
		foreign_occ->Class = f.Type;
		foreign_occ->Mover = units[3];
		foreign_occ->Host = units[4];
		foreign_occ->NewPos = Cell(next_seeker_cell.X + 1, next_seeker_cell.Y).As_Coord();
		foreign_occ->Next = nullptr;
		cover.OccupierPtr = foreign_occ;
		units[4]->QueuedVoiceIndex = -1;
		units[4]->CurrentMission = MISSION_SLEEP;
		units[4]->TargetingTimer = 10;
		units[4]->CurrentRanking = units[4]->Veterancy.Remaining_Levels();
		units[4]->TechnoClass::AI();
		units[4]->IsActive = true;
		units[4]->CurrentMission = MISSION_HUNT;
		units[4]->Shorten_Mission_Timer();
		cover.OccupierPtr = saved_occ;
		MTCombat::After_Logic_Object(units[4]);

		bool const revoked_before_callback = was_clean_on_entry && foreign_occ->Calls > 0
			&& !foreign_occ->WaveCleanAtCallback && !MTCombat::Is_Wave_Clean_For_Test();

		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_next = units[2]->Greatest_Threat(method, units[2]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		MTCombat::Before_Logic_Object(units[2]);
		auto * act_next = units[2]->Greatest_Threat(method, units[2]->Position, false);
		MTCombat::After_Logic_Object(units[2]);
		MTCombat::End_Wave();

		GameActive = saved_game_active;
		f.Type->CanBeHidden = saved_can_hide;
		if (!revoked_before_callback || act_next != exp_next || act_next != units[3]) {
			std::fprintf(stderr, "Has_Hiding_Cover foreign occupier WaveClean regression failed\n");
			return false;
		}
	}

	// Untrusted object dispatch and custom NavCom subclass keep WaveClean disabled throughout nested calls.
	{
		MTCombat::LogicScope scope;
		MTCombat::Begin_Wave(f.Logic, 0);
		MTCombat::Before_Logic_Object(units[0]);
		(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		if (!MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: initial WaveClean not latched\n");
			return false;
		}

		auto * untrusted_inf = f.Make<InfantryClass>();
		auto * inf_type = f.Make<InfantryTypeClass>();
		inf_type->MaxStrength = 100;
		inf_type->IsLegalTarget = true;
		untrusted_inf->Class = inf_type;
		untrusted_inf->AbstractFlags = 7;
		untrusted_inf->House = f.Houses[2];
		untrusted_inf->Strength = untrusted_inf->EstimatedHealth = 100;
		untrusted_inf->IsActive = untrusted_inf->IsDown = untrusted_inf->IsInPlayfield = true;
		untrusted_inf->Layer = LAYER_AIR;
		untrusted_inf->CurrentMission = MISSION_GUARD;
		untrusted_inf->Position = seeker_cell.As_Coord();
		Technos.Delete(untrusted_inf);

		MTCombat::Before_Logic_Object(untrusted_inf);
		if (MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: untrusted Before_Logic_Object kept WaveClean\n");
			return false;
		}
		(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
		if (MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: nested Scan_Ground latched WaveClean\n");
			return false;
		}
		units[1]->Position = Cell(seeker_cell.X + 1, seeker_cell.Y).As_Coord();
		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_nested = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		auto * act_nested = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(untrusted_inf);
		if (act_nested != exp_nested || act_nested != units[1] || MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "Untrusted dispatch WaveClean re-latch regression failed\n");
			return false;
		}

		MTCombat::Before_Logic_Object(units[0]);
		(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		if (!MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: initial WaveClean not latched\n");
			return false;
		}

		auto * custom_nav = f.Make<MutatingNavCell>();
		custom_nav->CellID = Cell(seeker_cell.X + 2, seeker_cell.Y);
		custom_nav->Victim = units[1];
		units[2]->NavCom = custom_nav;
		MTCombat::Before_Logic_Object(units[2]);
		bool const invalidated_on_custom_nav = !MTCombat::Is_Wave_Clean_For_Test();
		(void)units[2]->NavCom->Center_Coord();
		MTCombat::After_Logic_Object(units[2]);
		units[2]->NavCom = nullptr;

		MTCombat::Before_Logic_Object(units[0]);
		MTCombat::Set_Enabled_For_Test(false);
		auto * exp_after_nav = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::Set_Enabled_For_Test(true);
		auto * act_after_nav = units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		units[1]->Cloak = UNCLOAKED;
		MTCombat::End_Wave();
		if (!invalidated_on_custom_nav || act_after_nav != exp_after_nav || act_after_nav == units[1]) {
			std::fprintf(stderr, "Custom NavCom WaveClean regression failed\n");
			return false;
		}
	}

	// Sensor vehicle Per_Cell_Process(PCP_END) invalidates WaveClean before sensor fanout mutates other units.
	{
		TacticalMap = f.Make<Tactical>();
		MTCombat::LogicScope scope;
		MTCombat::Begin_Wave(f.Logic, 0);
		MTCombat::Before_Logic_Object(units[0]);
		(void)units[0]->Greatest_Threat(method, units[0]->Position, false);
		MTCombat::After_Logic_Object(units[0]);
		if (!MTCombat::Is_Wave_Clean_For_Test()) {
			std::fprintf(stderr, "fail: sensor pre-WaveClean not latched\n");
			TacticalMap = nullptr;
			return false;
		}
		int const saved_sensors = f.Type->SensorsSight;
		f.Type->SensorsSight = 3;
		units[2]->SetLinkCount(1);
		units[2]->LastAdjacencyCell = Cell(0, 0);
		units[2]->CurrentPath = PATH_NONE;
		units[2]->Per_Cell_Process(PCP_END);
		bool const sensor_invalidated = !MTCombat::Is_Wave_Clean_For_Test();
		units[2]->RemoveSensorsAt(CELL_NONE);
		units[2]->RadioLinks.Clear();
		f.Type->SensorsSight = saved_sensors;
		MTCombat::End_Wave();
		TacticalMap = nullptr;
		if (!sensor_invalidated) {
			std::fprintf(stderr, "Sensor Per_Cell_Process WaveClean invalidation failed\n");
			return false;
		}
	}

	// Near-origin (-552 lepton single centering), Move_Coord oracle, bridge fallback, and x86 x87/SSE2 parity.
	{
		TacticalMap = f.Make<Tactical>();
		auto * shooter = units[0];
		auto * target = units[1];
		shooter->SetLinkCount(1);

		static constexpr int kAngles[MTApproachPrediction::Angles] = {
			DIR_MIN,
			DIR_STEP_256, -DIR_STEP_256,
			DIR_STEP_128, -DIR_STEP_128,
			DIR_STEP_128 + DIR_STEP_256, -(DIR_STEP_128 + DIR_STEP_256),
			DIR_STEP_64, -DIR_STEP_64,
			DIR_STEP_64 + DIR_STEP_256, -(DIR_STEP_64 + DIR_STEP_256),
			DIR_STEP_64 + DIR_STEP_128, -(DIR_STEP_64 + DIR_STEP_128),
			DIR_STEP_32, -DIR_STEP_32,
			DIR_STEP_16, -DIR_STEP_16,
			DIR_STEP_16 + DIR_STEP_32, -(DIR_STEP_16 + DIR_STEP_32),
			DIR_STEP_8, -DIR_STEP_8,
			DIR_STEP_8 + DIR_STEP_16, -(DIR_STEP_8 + DIR_STEP_16),
			DIR_STEP_4, -DIR_STEP_4
		};
		Coord const origin_target(384, 384, 0);
		Coord const origin_source(1664, 384, 0);
		int const test_wrange = 1244;
		MTApproachPrediction pred{};
		MTCombat::Predict_Approach(pred, origin_source, origin_target, test_wrange);
		if (pred.Range != 936) {
			std::fprintf(stderr, "fail: pred.Range=%d\n", pred.Range);
			TacticalMap = nullptr;
			shooter->RadioLinks.Clear();
			return false;
		}
		for (int i = 0; i < MTApproachPrediction::Angles; ++i) {
			int row = 0;
			for (int r = pred.Range; double(r) > CELL_LEPTON / 1.25; r -= CELL_LEPTON) {
				DirType const d = DirType(static_cast<Dir256>((pred.Direction + kAngles[i]) & 255)).Snap_To_256();
				Coord const moved = Move_Coord(origin_target, d, r);
				Coord const retail_centered = Coord(moved.As_Cell());
				Coord const pred_centered = Coord(pred.Positions[row++][i]);
				if (pred_centered != retail_centered) {
					std::fprintf(stderr, "Move_Coord ring centering mismatch angle=%d r=%d\n", i, r);
					TacticalMap = nullptr;
					shooter->RadioLinks.Clear();
					return false;
				}
			}
		}

		struct SavedSlot {
			int Index;
			CellClass * Prev;
		};
		std::vector<SavedSlot> saved_slots;
		Rect const saved_local = Map.LocalRect;
		Map.LocalRect = Rect(0, 0, 48, 48);
		for (int y = 0; y <= 8; ++y) {
			for (int x = 0; x <= 8; ++x) {
				int const idx = y * MAP_CELL_W + x;
				saved_slots.push_back({idx, Map.Array[idx]});
				if (!Map.Array[idx]) {
					auto * c = f.Make<CellClass>();
					c->CellID = Cell(x, y);
					c->Land = LAND_CLEAR;
					c->Passability = PASSABLE_LAND;
					Map.Array[idx] = c;
				}
			}
		}
		int const saved_range = f.Weapon->Range;
		int const saved_min = f.Weapon->MinimumRange;
		f.Weapon->Range = 1244;
		f.Weapon->MinimumRange = 0;
		target->Position = Coord(Cell(1, 1), 0);
		shooter->Position = Coord(Cell(6, 1), 0);
		shooter->TarCom = target;
		shooter->NavCom = nullptr;
		MTCombat::Set_Enabled_For_Test(true);
		MTCombat::Begin_Wave(f.Logic, 0);
		auto edge_rng = Scen->RandomNumber;
		auto run_edge = [&](bool enabled) {
			MTCombat::Set_Enabled_For_Test(enabled);
			InvalidCell.CellID = CELL_NONE;
			Scen->RandomNumber = edge_rng;
			shooter->TarCom = target;
			shooter->NavCom = nullptr;
			shooter->unknown_bool_6AC = true;
			return shooter->Approach_Target(false);
		};
		auto * exp_edge = run_edge(false);
		auto * exp_edge_nav = shooter->NavCom;
		Cell const exp_edge_invalid = InvalidCell.CellID;
		auto const hits_before = MTCombat::Approach_Hits_For_Test();
		auto * act_edge = run_edge(true);
		bool const hit_edge = MTCombat::Approach_Hits_For_Test() != hits_before;
		bool const edge_ok = hit_edge && act_edge == exp_edge && shooter->NavCom == exp_edge_nav
			&& InvalidCell.CellID == exp_edge_invalid;
		MTCombat::End_Wave();

		// Block East/inner ring cells while keeping West cell (0, 2) open so outer West probes hit X=-552 (col -1) before finding (0, 2).
		for (int y = 0; y <= 8; ++y) {
			for (int x = 0; x <= 8; ++x) {
				if (!(x == 1 && y == 1) && !(x == 6 && y == 1) && !(x == 0 && y == 2)) {
					Map.Array[y * MAP_CELL_W + x]->Flag.Composite = 0x20;
				}
			}
		}
		target->Position = Coord(Cell(1, 1), 0);
		shooter->Position = Coord(Cell(6, 1), 0);
		shooter->TarCom = target;
		shooter->NavCom = nullptr;
		MTCombat::Set_Enabled_For_Test(true);
		MTCombat::Begin_Wave(f.Logic, 0);
		auto * exp_neg = run_edge(false);
		auto * exp_neg_nav = shooter->NavCom;
		Cell const exp_neg_invalid = InvalidCell.CellID;
		auto const neg_hits_before = MTCombat::Approach_Hits_For_Test();
		auto * act_neg = run_edge(true);
		bool const hit_neg = MTCombat::Approach_Hits_For_Test() != neg_hits_before;
		bool const neg_edge_ok = hit_neg && act_neg == exp_neg && shooter->NavCom == exp_neg_nav
			&& InvalidCell.CellID == exp_neg_invalid;
		MTCombat::End_Wave();

		for (int y = 0; y <= 8; ++y) {
			for (int x = 0; x <= 8; ++x) {
				Map.Array[y * MAP_CELL_W + x]->Flag.Composite = 0;
			}
		}
		for (auto const & s : saved_slots) Map.Array[s.Index] = s.Prev;
		Map.LocalRect = saved_local;

		Cell const bcenter = Middle_Cell(f);
		std::vector<Cell> blocked_cells;
		for (int dy = -6; dy <= 6; ++dy) {
			for (int dx = -6; dx <= 6; ++dx) {
				Cell const bc(bcenter.X + dx, bcenter.Y + dy);
				int const bidx = bc.Y * MAP_CELL_W + bc.X;
				if (bidx >= 0 && bidx < Map.Array.Length() && Map.Array[bidx]) {
					Map.Array[bidx]->Flag.Composite = 0x20;
					if (abs(dx) <= 3 && abs(dy) <= 3 && (dx != 0 || dy != 0)) {
						Map.Array[bidx]->IsUnderBridge = true;
					}
					blocked_cells.push_back(bc);
				}
			}
		}
		target->Position = Coord(bcenter, 0);
		shooter->Position = Coord(Cell(bcenter.X + 8, bcenter.Y), 0);
		shooter->TarCom = target;
		shooter->NavCom = nullptr;
		MTCombat::Set_Enabled_For_Test(true);
		MTCombat::Begin_Wave(f.Logic, 0);
		auto * exp_bridge = run_edge(false);
		auto * exp_bridge_nav = shooter->NavCom;
		auto * act_bridge = run_edge(true);
		bool const bridge_ok = act_bridge == exp_bridge && shooter->NavCom == exp_bridge_nav;
		MTCombat::End_Wave();
		for (Cell const & bc : blocked_cells) {
			int const bidx = bc.Y * MAP_CELL_W + bc.X;
			Map.Array[bidx]->Flag.Composite = 0;
			Map.Array[bidx]->IsUnderBridge = false;
		}

#ifdef _M_IX86
		MTRuntime::Configure(4, true, true);
		auto sample_bg_worker_fp = [](unsigned (&out_x87)[4], unsigned (&out_sse2)[4]) {
			std::atomic<unsigned> seen{0};
			for (int attempt = 0; attempt < 32 && (seen.load(std::memory_order_relaxed) & 0xEu) != 0xEu; ++attempt) {
				MTRuntime::Parallel_For(64, 1, [&](int, int, int worker_index) {
					if (worker_index > 0 && worker_index < 4) {
						unsigned wx = 0, ws = 0;
						__control87_2(0, 0, &wx, &ws);
						out_x87[worker_index] = wx;
						out_sse2[worker_index] = ws;
						seen.fetch_or(1u << worker_index, std::memory_order_relaxed);
						for (volatile int spin = 0; spin < 2000; ++spin) {}
					}
				});
			}
			return seen.load(std::memory_order_relaxed) & 0xEu;
		};

		unsigned pre_x87[4]{}, pre_sse2[4]{};
		unsigned const pre_seen = sample_bg_worker_fp(pre_x87, pre_sse2);

		// Keep TarCom null on all 48 hunting units so every wave chunk executes Predict + Predict_Approach across background workers.
		for (int k = 0; k < 48; ++k) {
			units[k]->CurrentMission = MISSION_HUNT;
			units[k]->Shorten_Mission_Timer();
			units[k]->Position = Coord(f.Cells[(k * 13 + 7) % f.Cells.size()], 0);
			units[k]->TarCom = nullptr;
			units[k]->NavCom = nullptr;
		}
		unsigned x87_cw = 0, sse2_cw = 0;
		__control87_2(0, 0, &x87_cw, &sse2_cw);
		unsigned tmp_x87 = 0, tmp_sse2 = 0;
		__control87_2(_RC_UP, _MCW_RC, &tmp_x87, nullptr);
		__control87_2(_RC_DOWN, _MCW_RC, nullptr, &tmp_sse2);
		MTCombat::Set_Enabled_For_Test(true);
		unsigned bg_wave_mask = 0;
		bool ambig_skipped = true;
		for (int attempt = 0; attempt < 16 && bg_wave_mask == 0; ++attempt) {
			MTCombat::Begin_Wave(f.Logic, 0);
			bg_wave_mask = MTCombat::Last_Wave_Worker_Mask_For_Test() & 0xEu;
			for (int k = 0; k < 48; ++k) {
				if (MTCombat::Approach_For(*units[k]) != nullptr) {
					ambig_skipped = false;
				}
			}
		}
		// Inspect confirmed background workers' x87/SSE2 control words immediately after the first mixed wave, before any CHOP wave.
		unsigned post_x87[4]{}, post_sse2[4]{};
		unsigned const post_seen = sample_bg_worker_fp(post_x87, post_sse2);
		unsigned const confirmed_bg = bg_wave_mask & pre_seen & post_seen;
		bool bg_restored_immediately = confirmed_bg != 0;
		for (int w = 1; w < 4; ++w) {
			if (confirmed_bg & (1u << w)) {
				if (((post_x87[w] ^ pre_x87[w]) & MTCombat::PredictionFPMask) != 0 ||
					((post_sse2[w] ^ pre_sse2[w]) & (_MCW_RC | _MCW_DN)) != 0) {
					bg_restored_immediately = false;
				}
			}
		}

		edge_rng = Scen->RandomNumber;
		auto * exp_ambig = run_edge(false);
		auto * exp_ambig_nav = shooter->NavCom;
		auto const exp_ambig_rng = Scen->RandomNumber;
		auto * act_ambig = run_edge(true);
		auto * act_ambig_nav = shooter->NavCom;
		bool const ambig_rng_eq = RngFields::Same(exp_ambig_rng, Scen->RandomNumber);
		MTCombat::End_Wave();

		__control87_2(_RC_CHOP, _MCW_RC, &tmp_x87, nullptr);
		__control87_2(_RC_CHOP, _MCW_RC, nullptr, &tmp_sse2);
		unsigned const chop_mode = _controlfp(0, 0) & (MTCombat::PredictionFPMask | _EM_AMBIGUOUS);
		for (int k = 0; k < 24; ++k) {
			units[k * 2]->TarCom = target;
			units[k * 2]->NavCom = nullptr;
		}
		MTCombat::Set_Enabled_For_Test(true);
		MTCombat::Begin_Wave(f.Logic, 0);
		int restored_predictions = 0;
		bool restored_clean = (chop_mode & _EM_AMBIGUOUS) == 0;
		for (int k = 0; k < 24; ++k) {
			auto const * cand = MTCombat::Approach_For(*units[k * 2]);
			if (cand != nullptr) {
				++restored_predictions;
				if (cand->FPControl != chop_mode) restored_clean = false;
			}
			units[k * 2]->TarCom = nullptr;
			units[k * 2]->NavCom = nullptr;
		}
		MTCombat::End_Wave();
		__control87_2(x87_cw, _MCW_RC, &tmp_x87, nullptr);
		__control87_2(sse2_cw, _MCW_RC, nullptr, &tmp_sse2);
		bool const ambig_ok = ambig_skipped && bg_restored_immediately
			&& act_ambig == exp_ambig && act_ambig_nav == exp_ambig_nav
			&& ambig_rng_eq && restored_clean && restored_predictions == 24;
#else
		bool const ambig_ok = true;
#endif

		f.Weapon->Range = saved_range;
		f.Weapon->MinimumRange = saved_min;
		shooter->TarCom = nullptr;
		shooter->NavCom = nullptr;
		shooter->RadioLinks.Clear();
		TacticalMap = nullptr;
		if (!edge_ok || !neg_edge_ok || !bridge_ok || !ambig_ok) {
			std::fprintf(stderr, "Approach edge/bridge/FP regression failed edge=%d neg=%d bridge=%d ambig=%d\n",
				int(edge_ok), int(neg_edge_ok), int(bridge_ok), int(ambig_ok));
			return false;
		}
	}

	for (std::size_t i = 0; i < units.size(); ++i) {
		units[i]->Position = Coord(f.Cells[(i * 197 + 9) % f.Cells.size()]);
	}
	std::printf("Edge and parity regressions (MISSION_NONE, large prune, DeployFire, untrusted WaveClean, sensor PCP, near-origin/bridge/x87-SSE2 approach) matched\n");
	return true;
}

} // namespace CombatTest
#endif

namespace CombatTest {

bool Check_Approaches(Fixture & fixture)
{
	struct RestoreRounding {
		unsigned Saved = _controlfp(0, 0);
		~RestoreRounding() { _controlfp(Saved, _MCW_RC); }
	} rounding;
	auto * shooter = fixture.Units[0];
	auto * target = fixture.Units[1];
	shooter->SetLinkCount(1);
	TacticalMap = fixture.Make<Tactical>();
	Rule->Gravity = 6;
	Rule->ElevationIncrement = 1;
	Rule->ElevationIncrementBonus = 0.5;
	Rule->ElevationBonusCap = 2.0;
	shooter->IsInPlayfield = target->IsInPlayfield = true;
	fixture.Type->CloseRange = false;
	fixture.Type->IsHunterSeeker = false;

	Point2D sum(0, 0);
	for (auto const & c : fixture.Cells) {
		sum.X += c.X;
		sum.Y += c.Y;
	}
	int const size = static_cast<int>(fixture.Cells.size());
	Cell const middle(sum.X / size, sum.Y / size);
	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, true, true);
		std::mt19937 random(12493);
		int chosen = 0, nearby = 0, hits = 0, stale = 0;
		for (int row = 0; row < 1024; ++row) {
			unsigned const mode = row % 32 < 8 ? _RC_CHOP : row % 32 < 16 ? _RC_UP : rounding.Saved;
			_controlfp(mode, _MCW_RC);
			Frame = row + 1;
			auto & weapon = *fixture.Weapon;
			weapon.Range = 768 + random() % 1152;
			weapon.MinimumRange = row % 5 == 0 ? weapon.Range - 128 : 0;
			auto * bullet = const_cast<BulletTypeClass *>(weapon.Bullet);
			bullet->IsArcing = row % 3 == 0;
			bullet->SubjectToElevation = row % 4 == 0;
			bullet->SubjectToCliffs = row % 6 == 0;
			Cell const center(middle.X + int(random() % 7) - 3, middle.Y + int(random() % 7) - 3);
			for (int y = -10; y <= 10; ++y) {
				for (int x = -10; x <= 10; ++x) {
					auto & cell = Map[Cell(middle.X + x, middle.Y + y)];
					bool const crowded = row % 4 == 0 && abs(center.X-cell.CellID.X) < 6 && abs(center.Y-cell.CellID.Y) < 6;
					cell.Flag.Composite = crowded || random() % 4 == 0 ? 0x20 : 0;
					cell.Height = row % 7 == 0 ? random() % 5 : 0;
					cell.Ramp = row % 9 == 0 ? 1 : 0;
				}
			}
			target->Position = Coord(center, Map[center].Height * LEVEL_LEPTON_H);
			target->Position.X += int(random() % 127) - 63;
			target->Position.Y += int(random() % 127) - 63;
			Cell source(center.X + (row % 2 ? 13 : -13), center.Y + int(random() % 15) - 7);
			shooter->Position = Coord(source, Map[source].Height * LEVEL_LEPTON_H);
			shooter->TarCom = target;
			shooter->NavCom = nullptr;
			MTCombat::Set_Enabled_For_Test(true);
			MTCombat::Begin_Wave(fixture.Logic, 0);
			auto const * prediction = MTCombat::Approach_For(*shooter);
			unsigned const expected_mode = _controlfp(0, 0) & (MTCombat::PredictionFPMask | _EM_AMBIGUOUS);
			if ((expected_mode & _MCW_RC) != (mode & _MCW_RC)) return false;
			for (auto * unit : fixture.Units) {
				auto const * candidate = MTCombat::Approach_For(*unit);
				if (candidate && candidate->FPControl != expected_mode) {
					std::fprintf(stderr, "approach FP mismatch workers=%d case=%d\n", workers, row);
					return false;
				}
			}
			switch (row % 8) {
			case 0: shooter->Position.X = 2 * target->Position.X - shooter->Position.X; break;
			case 1: target->Position.X += 17; break;
			case 2: weapon.Range += CELL_LEPTON; break;
			case 3:
				if (prediction) Map[prediction->Positions[0][0]].Flag.Composite ^= 0x20;
				break;
			}
			auto const rng = Scen->RandomNumber;
			auto run = [&](bool enabled) {
				MTCombat::Set_Enabled_For_Test(enabled);
				InvalidCell.CellID = CELL_NONE;
				Scen->RandomNumber = rng;
				shooter->TarCom = target;
				shooter->NavCom = nullptr;
				shooter->unknown_bool_6AC = true;
				return shooter->Approach_Target(false);
			};
			auto const expected = run(false);
			auto const destination = shooter->NavCom;
			auto const live_target = shooter->TarCom;
			auto const rng_after = Scen->RandomNumber;
			Cell const invalid_after = InvalidCell.CellID;
			auto const previous_hits = MTCombat::Approach_Hits_For_Test();
			auto const actual = run(true);
			bool const used_geometry = MTCombat::Approach_Hits_For_Test() != previous_hits;
			if (row % 8 < 3 && used_geometry) return false;
			hits += used_geometry;
			stale += row % 8 < 3 && prediction != nullptr;
			MTCombat::End_Wave();
			if (actual != expected || shooter->NavCom != destination || shooter->TarCom != live_target
				|| InvalidCell.CellID != invalid_after || !RngFields::Same(rng_after, Scen->RandomNumber)) {
				std::fprintf(stderr, "approach mismatch workers=%d case=%d\n", workers, row);
				return false;
			}
			chosen += expected != nullptr;
			nearby += expected == nullptr && destination != nullptr && live_target == nullptr;
		}
		if (!chosen || !nearby || !hits || !stale) return false;
		std::printf("workers=%d approach cases=1024 ring=%d nearby=%d geometry hits=%d stale=%d mismatches=0\n",
			workers, chosen, nearby, hits, stale);
	}
	TacticalMap = nullptr;
	shooter->RadioLinks.Clear();
	return true;
}

} // namespace CombatTest
