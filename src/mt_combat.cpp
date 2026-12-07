// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors

#include "always.h"
#ifdef RA2_MODERN_BUILD

#include "mt_combat.h"
#include "mt_runtime.h"
#include "mt_pathfind.h"
#include "_map.h"
#include "_rules.h"
#include "aircraft.h"
#include "building.h"
#include "cell.h"
#include "drive.h"
#include "fastmath.h"
#include "globals.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "logic.h"
#include "map.h"
#include "rules.h"
#include "session.h"
#include "unit.h"
#include "unittype.h"
#include "warhead.h"
#include "weapon.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <typeinfo>
#include <vector>

namespace {

void const * Combat_Vtable(void const * object)
{
	void const * table = nullptr;
	if (object) std::memcpy(&table, object, sizeof(table));
	return table;
}

void const * Drive_Vtable()
{
	static void const * const drive_table = [] {
		DriveLocomotionClass drive;
		return Combat_Vtable(static_cast<ILocomotion const *>(&drive));
	}();
	return drive_table;
}

struct NativeVtables {
	std::atomic<void const *> Unit{nullptr};
	std::atomic<void const *> Infantry{nullptr};
	std::atomic<void const *> Building{nullptr};
	std::atomic<void const *> Aircraft{nullptr};
	std::atomic<void const *> Cell{nullptr};
};

NativeVtables & Vtables()
{
	static NativeVtables tables;
	return tables;
}

} // namespace

bool MTCombat::Has_Drive_Locomotor(ILocomotion const * locomotor)
{
	return Combat_Vtable(locomotor) == Drive_Vtable();
}

bool MTCombat::Is_Native_Unit(AbstractClass const & object)
{
	auto const table = Combat_Vtable(&object);
	auto & slot = Vtables().Unit;
	auto const known = slot.load(std::memory_order_relaxed);
	if (known) return table == known;
	static thread_local void const * rejected = nullptr;
	if (table == rejected) return false;
	if (&typeid(object) != &typeid(UnitClass)) {
		rejected = table;
		return false;
	}
	slot.store(table, std::memory_order_relaxed);
	return true;
}

bool MTCombat::Is_Native_Cell(AbstractClass const & object)
{
	auto const table = Combat_Vtable(&object);
	auto & slot = Vtables().Cell;
	auto const known = slot.load(std::memory_order_relaxed);
	if (known) return table == known;
	static thread_local void const * rejected = nullptr;
	if (table == rejected) return false;
	if (&typeid(object) != &typeid(CellClass)) {
		rejected = table;
		return false;
	}
	slot.store(table, std::memory_order_relaxed);
	return true;
}

RTTIType MTCombat::Native_Kind(TechnoClass const & object)
{
	auto const table = Combat_Vtable(&object);
	auto & vt = Vtables();
	if (auto const u = vt.Unit.load(std::memory_order_relaxed); u && table == u) return RTTI_UNIT;
	if (auto const inf = vt.Infantry.load(std::memory_order_relaxed); inf && table == inf) return RTTI_INFANTRY;
	if (auto const bldg = vt.Building.load(std::memory_order_relaxed); bldg && table == bldg) return RTTI_BUILDING;
	if (auto const air = vt.Aircraft.load(std::memory_order_relaxed); air && table == air) return RTTI_AIRCRAFT;
	static thread_local void const * rejected = nullptr;
	if (table == rejected) return RTTI_NONE;
	auto const * kind = &typeid(object);
	if (kind == &typeid(UnitClass)) {
		vt.Unit.store(table, std::memory_order_relaxed);
		return RTTI_UNIT;
	}
	if (kind == &typeid(InfantryClass)) {
		vt.Infantry.store(table, std::memory_order_relaxed);
		return RTTI_INFANTRY;
	}
	if (kind == &typeid(BuildingClass)) {
		vt.Building.store(table, std::memory_order_relaxed);
		return RTTI_BUILDING;
	}
	if (kind == &typeid(AircraftClass)) {
		vt.Aircraft.store(table, std::memory_order_relaxed);
		return RTTI_AIRCRAFT;
	}
	rejected = table;
	return RTTI_NONE;
}

namespace {

struct MTCombatQuery {
	ArmorType SourceArmor;
	WarheadTypeClass const * MyWarhead;
	double TargetEffectCoefficient;
	double SpecialCoefficient;
	double MyCoefficient;
	double StrengthCoefficient;
	double DistanceCoefficient;
	double EnemyBonus;
	int RangeCells;
	int MaxMultiplier;
};

int Physical_Cell(Coord const & pos)
{
	if (pos.X < 0 || pos.X >= MAP_CELL_W * CELL_LEPTON ||
		pos.Y < 0 || pos.Y >= MAP_CELL_H * CELL_LEPTON ||
		pos.Z < -262144 || pos.Z > 262144) return -1;
	auto const cell = pos.As_Cell();
	return cell.Y * MAP_CELL_W + cell.X;
}

bool Plain_Drive_Position(UnitClass const & unit)
{
	int const index = Physical_Cell(unit.Position);
	if (!MTCombat::Has_Drive_Locomotor(unit.Locomotion) || unsigned(index) >= unsigned(Map.Array.Length())) return false;
	auto const * cell = Map.Array[index];
	if (!cell || cell->IsUnderBridge) return false;
	// Can_Build_Here dispatches Fetch_RTTI on the source cell's occupiers.
	if (GameActive && !cell->Ramp) {
		auto const unit_vt = Combat_Vtable(&unit);
		for (auto * obj = cell->OccupierPtr; obj; obj = obj->Next) {
			if (Combat_Vtable(obj) != unit_vt) return false;
		}
	}
	return true;
}

bool Plain_Weapon(WeaponTypeClass const * weapon)
{
	if (!weapon || !weapon->Bullet || !weapon->WarheadPtr || weapon->Burst <= 0 ||
		weapon->Range < 0 || weapon->Range > 262144 || weapon->Spawner ||
		weapon->IsIonSensitive || weapon->IsSupressed || weapon->DrainWeapon) return false;
	auto const * wh = weapon->WarheadPtr;
	if (wh->Parasite || wh->MindControl || wh->IsLocomotor || wh->Temporal) return false;
	for (int a = 0; a < ARMOR_COUNT; ++a) {
		if (!(std::fabs(wh->Modifier[a]) <= 1e3)) return false;
	}
	return true;
}

bool Plain_Target_Type(UnitTypeClass const * type)
{
	if (!type || type->HasMultipleTurrets() || type->IsGattling || type->MaxStrength <= 0 ||
		(type->DeployFire && unsigned(type->DeployFireWeapon) >= 2) ||
		(type->OpenTransportWeapon < -1 || type->OpenTransportWeapon >= 2) ||
		unsigned(type->Armor) >= ARMOR_COUNT || !(std::fabs(double(type->SpecialThreatValue)) <= 1e4)) {
		return false;
	}
	for (int slot = 0; slot < 2; ++slot) {
		for (auto const * w : {type->Weapons[slot].Weapon, type->EliteWeapons[slot].Weapon}) {
			if (!w || !w->WarheadPtr) continue;
			for (int a = 0; a < ARMOR_COUNT; ++a) {
				if (!(std::fabs(w->WarheadPtr->Modifier[a]) <= 1e3)) return false;
			}
		}
	}
	return true;
}

bool Describe_Query(TechnoClass const & source, MTCombatQuery & query)
{
	if (!MTCombat::Is_Native_Unit(source) || !source.House || unsigned(source.House->HeapID) >= 32 ||
		!Rule || AStarMTContext::Current()) return false;
	auto const & unit = static_cast<UnitClass const &>(source);
	auto const * type = unit.Class;
	if (!type || type->HasMultipleTurrets() || type->IsGattling || type->DeployFire ||
		type->DeployToFire || type->Organic || type->BalloonHover || type->AttackFriendlies ||
		type->DistributedFire || type->MaxStrength <= 0 || unsigned(type->Armor) >= ARMOR_COUNT ||
		type->Weapons[1].Weapon || type->EliteWeapons[1].Weapon ||
		source.Transporter || source.InOpenToppedTransport || source.SpawnManager ||
		source.IsTethered || source.Berzerk || !Plain_Drive_Position(unit)) return false;

	auto const * normal = type->Weapons[0].Weapon;
	auto const * elite = type->EliteWeapons[0].Weapon;
	if (!elite) elite = normal;
	if (!Plain_Weapon(normal) || !Plain_Weapon(elite) || source.Combat_Damage(-1) < 0) return false;
	auto const * weapon = source.Get_Class_Weapon_Data(0)->Weapon;
	bool const rated = source.House->IsThreatRatingNodeActive;
	double const target_coeff = rated ? type->TargetEffectivenessCoefficient : Rule->DumbTargetEffectivenessCoefficient;
	double const special_coeff = rated ? type->TargetSpecialThreatCoefficient : Rule->DumbTargetSpecialThreatCoefficient;
	double const my_coeff = rated ? type->MyEffectivenessCoefficient : Rule->DumbMyEffectivenessCoefficient;
	double const strength_coeff = rated ? type->TargetStrengthCoefficient : Rule->DumbTargetStrengthCoefficient;
	double const distance_coeff = rated ? type->TargetDistanceCoefficient : Rule->DumbTargetDistanceCoefficient;
	double const bonus = Rule->EnemyHouseThreatBonus;

	double const normal_term = std::fabs(target_coeff) * std::fabs(normal->WarheadPtr->Modifier[type->Armor]);
	double const elite_term = std::fabs(target_coeff) * std::fabs(elite->WarheadPtr->Modifier[type->Armor]);
	double const special_term = special_coeff * type->SpecialThreatValue;
	double const my_term = my_coeff * weapon->WarheadPtr->Modifier[type->Armor];
	if (!(std::fabs(target_coeff) <= 1e5 && std::fabs(special_coeff) <= 1e4 &&
		std::fabs(my_coeff) <= 1e5 && std::fabs(bonus) <= 1e6 && std::fabs(strength_coeff) <= 1e6 &&
		normal_term <= 1e6 && elite_term <= 1e6 && std::fabs(special_term) <= 1e6 && std::fabs(my_term) <= 1e6 &&
		distance_coeff <= 0 && distance_coeff >= -256)) return false;

	query.SourceArmor = type->Armor;
	query.MyWarhead = weapon->WarheadPtr;
	query.TargetEffectCoefficient = target_coeff;
	query.SpecialCoefficient = special_coeff;
	query.MyCoefficient = my_coeff;
	query.StrengthCoefficient = strength_coeff;
	query.DistanceCoefficient = distance_coeff;
	query.EnemyBonus = bonus;
	query.RangeCells = weapon->Range / CELL_LEPTON;
	query.MaxMultiplier = type->VHPScan == 1 ? 2 : 1;
	return true;
}

constexpr int BucketWidth = CELL_LEPTON * 4;
constexpr int Across = (MAP_CELL_W + 3) / 4;
constexpr int Down = (MAP_CELL_H + 3) / 4;

struct SimulationFPState {
#ifdef _M_IX86
	unsigned X87 = 0;
	unsigned SSE2 = 0;
#else
	unsigned Control = 0;
#endif
	static SimulationFPState Capture()
	{
		SimulationFPState state;
#ifdef _M_IX86
		__control87_2(0, 0, &state.X87, &state.SSE2);
#else
		state.Control = _controlfp(0, 0);
#endif
		return state;
	}
};

class WaveArithmetic {
public:
	explicit WaveArithmetic(SimulationFPState const & simulation)
	{
#ifdef _M_IX86
		__control87_2(0, 0, &PrevX87, &PrevSSE2);
		ChangedX87 = ((PrevX87 ^ simulation.X87) & MTCombat::PredictionFPMask) ? MTCombat::PredictionFPMask : 0;
		ChangedSSE2 = ((PrevSSE2 ^ simulation.SSE2) & (_MCW_RC | _MCW_DN)) ? (_MCW_RC | _MCW_DN) : 0;
		unsigned applied = 0;
		if (ChangedX87) __control87_2(simulation.X87, ChangedX87, &applied, nullptr);
		if (ChangedSSE2) __control87_2(simulation.SSE2, ChangedSSE2, nullptr, &applied);
#else
		Previous = _controlfp(0, 0);
		if (!((Previous | simulation.Control) & _EM_AMBIGUOUS) &&
			((Previous ^ simulation.Control) & MTCombat::PredictionFPMask)) {
			Changed = MTCombat::PredictionFPMask;
		}
		if (Changed) _controlfp(simulation.Control, Changed);
#endif
	}
	~WaveArithmetic()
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
	unsigned PrevX87 = 0, PrevSSE2 = 0;
	unsigned ChangedX87 = 0, ChangedSSE2 = 0;
#else
	unsigned Previous = 0;
	unsigned Changed = 0;
#endif
};

struct Bucket {
	Coord Low, High;
	int Begin = 0, End = 0;
	std::uint32_t TypeMask = 0;
};

struct CellSpan {
	int Begin, End;
};

using CellCoverage = std::array<std::uint64_t, (MAP_CELL_TOTAL + 63) / 64>;

enum RowFlagBits : std::uint8_t {
	RowTargetable = 1u << 0,
	RowDiscovered = 1u << 1,
	RowElite = 1u << 2,
	RowSingleWeapon = 1u << 3,
	RowIronCurtained = 1u << 4,
	RowDeployed = 1u << 5,
};

struct TypeEntry {
	UnitTypeClass const * Type = nullptr;
	ArmorType Armor = ARMOR_NONE;
	int MaxStrength = 1;
	int SpecialThreatValue = 0;
	int DeployFireWeapon = 0;
	bool Valid = false;
	bool Refreshed = false;
	bool SingleWeapon = false;
	bool DeployFire = false;
	bool IsLegalTarget = false;
	bool IsInsignificant = false;
	std::array<double, ARMOR_COUNT> NormalMod{};
	std::array<double, ARMOR_COUNT> EliteMod{};
	std::array<double, ARMOR_COUNT> NormalMod1{};
	std::array<double, ARMOR_COUNT> EliteMod1{};
	std::array<double, ARMOR_COUNT> MaxAbsMod{};
};

struct BucketRow {
	Coord Pos;
	int Index;
	int Strength;
	int Estimated;
	int SpecialThreat;
	int MaxStrength;
	UnitTypeClass const * Type;
	AbstractClass const * Target;
	std::uint16_t TypeIndex;
	std::uint8_t Armor;
	std::uint8_t Flags;
};

struct GridNode {
	int House;
	int BucketIndex;
	int Next;
};

struct StampedSlot {
	std::uint32_t Stamp = 0;
	int Index = -1;
};

struct TargetTable {
	int ObjectCount = 0;
	UnitTypeClass const * PrimaryType = nullptr;
	std::uint32_t ActiveHouseMask = 0;
	std::vector<TechnoClass *> Objects;
	std::vector<Coord> Positions;
	std::vector<int> Owners;
	std::vector<int> CellIndices;
	std::vector<int> RowSlot;
	std::vector<UnitTypeClass const *> CapturedTypes;
	std::vector<TypeEntry> UniqueTypes;
	std::array<std::vector<Bucket>, 32> HouseBuckets;
	std::vector<BucketRow> Rows;
	std::vector<CellSpan> CellSpans;
	CellCoverage ScratchCoverage{};
	std::vector<int> TouchedWords;
	std::array<int, Across * Down> Grid;
	std::vector<int> TouchedGrid;
	std::vector<GridNode> GridNodes;
	std::vector<StampedSlot> IndexByID;
	std::uint32_t IndexStamp = 0;

	TargetTable()
	{
		Grid.fill(-1);
	}
};

struct Prediction {
	TechnoClass const * Source;
	int SourceID;
	Coord Origin;
	unsigned Allies;
	int Owner, Enemy, VHP;
	bool AllToHunt;
	bool RequireDiscovered;
	bool IsHuman;
	MTCombatQuery Query;
	int WeaponRange;
	bool HasTarget;
	Coord TargetPosition;
	int Best = -1;
};

struct CombatState {
	static constexpr std::size_t LookupSlots = MTCombat::WaveSize * 4;
	TargetTable Table;
	std::vector<Prediction> Requests;
	std::array<StampedSlot, LookupSlots> Lookup{};
	std::uint32_t LookupStamp = 0;
	std::array<MTApproachPrediction, MTCombat::WaveSize> Approaches;
	std::vector<int> ChangedRows;
	std::vector<int> WaveChangedRows;
	std::vector<unsigned char> WaveRowMarked;
	UnitClass * CurrentUnit = nullptr;
	int CurrentID = 0;
	int CurrentIndex = -1;
	int ValidatedCount = 0;
	unsigned WaveBlockedHouses = 0;
	unsigned LastWorkerMask = 0;
	bool Enabled = true, Active = false, Built = false;
	bool InLogicAI = false, WaveClean = false, TrustedDispatch = false;
	unsigned long long Pruned = 0;
	unsigned long long ValidationPasses = 0;
};

CombatState & State()
{
	static CombatState state;
	return state;
}

bool Safe_Origin(Coord const & pos)
{
	return pos.X >= -262144 && pos.X <= 262144 && pos.Y >= -262144 && pos.Y <= 262144 &&
		pos.Z >= -262144 && pos.Z <= 262144;
}

int Distance(Coord const & origin, Coord const & other, bool in_cells)
{
	int const dist = origin.Distance_To(other);
	return in_cells ? dist / CELL_LEPTON : dist;
}

double Point_Distance_Sq(Coord const & origin, Coord const & other)
{
	double const dx = origin.X - other.X;
	double const dy = origin.Y - other.Y;
	double const dz = origin.Z - other.Z;
	return dx * dx + dy * dy + dz * dz;
}

double Closest_Distance_Sq(Coord const & origin, Bucket const & bucket)
{
	double const dx = origin.X < bucket.Low.X ? bucket.Low.X - origin.X
		: (origin.X > bucket.High.X ? origin.X - bucket.High.X : 0);
	double const dy = origin.Y < bucket.Low.Y ? bucket.Low.Y - origin.Y
		: (origin.Y > bucket.High.Y ? origin.Y - bucket.High.Y : 0);
	double const dz = origin.Z < bucket.Low.Z ? bucket.Low.Z - origin.Z
		: (origin.Z > bucket.High.Z ? origin.Z - bucket.High.Z : 0);
	return dx * dx + dy * dy + dz * dz;
}

int Upper_Score_Raw(double raw_upper, MTCombatQuery const & query, int minimum)
{
	double const penalty = std::max(0, minimum - query.RangeCells) * query.DistanceCoefficient;
	int const upper = static_cast<int>((raw_upper + penalty) + 100000.0);
	return std::max(1, upper * query.MaxMultiplier);
}

constexpr long long MaxPhysicalSeparation = 1048576LL;

double Compute_Sq_Prune(double raw_upper, MTCombatQuery const & q, int bestval, bool in_cells)
{
	if (bestval <= 1) return 1e30;
	if (Upper_Score_Raw(raw_upper, q, 0) < bestval) return 0.0;
	if (q.DistanceCoefficient >= 0.0 || q.RangeCells < 0) return 1e30;
	int const max_d = static_cast<int>(in_cells ? (MaxPhysicalSeparation / CELL_LEPTON) : MaxPhysicalSeparation);
	if (q.RangeCells > max_d) return 1e30;
	if (Upper_Score_Raw(raw_upper, q, max_d) >= bestval) return 1e30;
	int lo = q.RangeCells;
	int hi = max_d;
	if (Upper_Score_Raw(raw_upper, q, lo) < bestval) {
		hi = lo;
		lo = 0;
	}
	while (lo + 1 < hi) {
		int const mid = lo + (hi - lo) / 2;
		if (Upper_Score_Raw(raw_upper, q, mid) < bestval) {
			hi = mid;
		} else {
			lo = mid;
		}
	}
	long long const leptons = in_cells ? static_cast<long long>(hi) * CELL_LEPTON : static_cast<long long>(hi);
	if (leptons <= 0) return 0.0;
	if (leptons > MaxPhysicalSeparation) return 1e30;
	double sq = static_cast<double>(leptons) * static_cast<double>(leptons);
	// Advance past any table rounding step below leptons in the engine's monotone square-root lookup.
	while (sq < 4e12 && static_cast<int>(fastmath::sqrt(sq)) < leptons) {
		sq = sq * 1.0003 + 2.0;
	}
	return sq < 4e12 ? sq : 1e30;
}

int Target_Score(MTCombatQuery const & q, bool retaliating, double modifier, int special_value,
	double enemy_bonus, ArmorType target_armor, int strength, int maximum, int estimated, int vhp, int distance)
{
	double score = (retaliating ? -q.TargetEffectCoefficient : q.TargetEffectCoefficient) * modifier;
	score += q.SpecialCoefficient * special_value;
	score += enemy_bonus;
	score += q.MyCoefficient * q.MyWarhead->Modifier[target_armor];
	score += (double(strength) / maximum) * q.StrengthCoefficient;
	score += std::max(0, distance - q.RangeCells) * q.DistanceCoefficient;
	int value = static_cast<int>(score + 100000.0);
	if (vhp == 1) {
		if (estimated <= 0) value /= 2;
		else if (estimated <= maximum / 2) value *= 2;
	}
	return value;
}

struct QueryBounds {
	double SingleSqPrune[2]{1e30, 1e30};
	double TypeRawUpper[2][32]{};
	double TypeSqPrune[2][32]{};
	std::uint32_t ValidSlotMask = 0;
	int TypeCount = 0;
	bool Homogeneous = false;

	void Init(TargetTable const & t, MTCombatQuery const & q)
	{
		TypeCount = std::min(32, static_cast<int>(t.UniqueTypes.size()));
		Homogeneous = t.UniqueTypes.size() == 1 && t.UniqueTypes[0].Valid;
		ValidSlotMask = 0;
		for (int k = 0; k < static_cast<int>(t.UniqueTypes.size()); ++k) {
			auto const & te = t.UniqueTypes[k];
			if (!te.Valid) continue;
			int const slot = std::min(31, k);
			bool const first_in_slot = (ValidSlotMask & (1u << slot)) == 0;
			ValidSlotMask |= 1u << slot;
			for (int e = 0; e < 2; ++e) {
				double u = std::fabs(q.TargetEffectCoefficient) * te.MaxAbsMod[q.SourceArmor];
				u += q.SpecialCoefficient * te.SpecialThreatValue;
				if (e) u += q.EnemyBonus;
				u += q.MyCoefficient * q.MyWarhead->Modifier[te.Armor];
				u += std::max(0.0, q.StrengthCoefficient);
				if (first_in_slot || u > TypeRawUpper[e][slot]) {
					TypeRawUpper[e][slot] = u;
				}
				TypeSqPrune[e][slot] = 1e30;
			}
		}
	}

	void Update_Prune(MTCombatQuery const & q, int bestval, bool in_cells)
	{
		if (Homogeneous) {
			SingleSqPrune[0] = Compute_Sq_Prune(TypeRawUpper[0][0], q, bestval, in_cells);
			SingleSqPrune[1] = q.EnemyBonus == 0.0 ? SingleSqPrune[0]
				: Compute_Sq_Prune(TypeRawUpper[1][0], q, bestval, in_cells);
			return;
		}
		for (int k = 0; k < TypeCount; ++k) {
			if (!(ValidSlotMask & (1u << k))) {
				TypeSqPrune[0][k] = TypeSqPrune[1][k] = 0.0;
				continue;
			}
			TypeSqPrune[0][k] = Compute_Sq_Prune(TypeRawUpper[0][k], q, bestval, in_cells);
			TypeSqPrune[1][k] = q.EnemyBonus == 0.0 ? TypeSqPrune[0][k]
				: Compute_Sq_Prune(TypeRawUpper[1][k], q, bestval, in_cells);
		}
	}

	double Bucket_Sq_Prune(int is_enemy, std::uint32_t type_mask) const
	{
		if (Homogeneous) return SingleSqPrune[is_enemy];
		if ((type_mask & (type_mask - 1)) == 0 && type_mask != 0) {
			return TypeSqPrune[is_enemy][std::countr_zero(type_mask)];
		}
		double best = 0.0;
		for (unsigned m = type_mask; m; m &= m - 1) {
			best = std::max(best, TypeSqPrune[is_enemy][std::countr_zero(m)]);
		}
		return best;
	}

	double Row_Sq_Prune(int is_enemy, std::uint16_t type_index) const
	{
		return Homogeneous ? SingleSqPrune[is_enemy] : TypeSqPrune[is_enemy][std::min<int>(31, type_index)];
	}
};

bool Populate_Type_Entry(TypeEntry & entry, UnitTypeClass const * type)
{
	entry.Type = type;
	if (!Plain_Target_Type(type)) {
		entry.Valid = false;
		return false;
	}
	entry.Valid = true;
	entry.Armor = type->Armor;
	entry.MaxStrength = type->MaxStrength;
	entry.SpecialThreatValue = type->SpecialThreatValue;
	entry.DeployFire = type->DeployFire;
	entry.DeployFireWeapon = type->DeployFire ? type->DeployFireWeapon : 0;
	entry.SingleWeapon = !type->DeployFire && type->OpenTransportWeapon <= 0
		&& !type->Weapons[1].Weapon && !type->EliteWeapons[1].Weapon;
	entry.IsLegalTarget = type->IsLegalTarget;
	entry.IsInsignificant = type->IsInsignificant;
	auto const * w0 = type->Weapons[0].Weapon;
	auto const * ew0 = type->EliteWeapons[0].Weapon ? type->EliteWeapons[0].Weapon : w0;
	auto const * w1 = type->Weapons[1].Weapon;
	auto const * ew1 = type->EliteWeapons[1].Weapon ? type->EliteWeapons[1].Weapon : w1;
	for (int a = 0; a < ARMOR_COUNT; ++a) {
		entry.NormalMod[a] = (w0 && w0->WarheadPtr) ? w0->WarheadPtr->Modifier[a] : 0.0;
		entry.EliteMod[a] = (ew0 && ew0->WarheadPtr) ? ew0->WarheadPtr->Modifier[a] : 0.0;
		entry.NormalMod1[a] = (w1 && w1->WarheadPtr) ? w1->WarheadPtr->Modifier[a] : 0.0;
		entry.EliteMod1[a] = (ew1 && ew1->WarheadPtr) ? ew1->WarheadPtr->Modifier[a] : 0.0;
		double best = std::max(std::fabs(entry.NormalMod[a]), std::fabs(entry.EliteMod[a]));
		if (!entry.SingleWeapon) {
			best = std::max(best, std::max(std::fabs(entry.NormalMod1[a]), std::fabs(entry.EliteMod1[a])));
		}
		entry.MaxAbsMod[a] = best;
	}
	return true;
}

void Refresh_Target_Types_From_Live_Units(TargetTable & table, int count)
{
	for (auto & entry : table.UniqueTypes) {
		entry.Refreshed = false;
		entry.Valid = false;
	}
	for (int i = 0; i < count; ++i) {
		auto * obj = Technos[i];
		if (!obj || !MTCombat::Is_Native_Unit(*obj)) continue;
		auto const * type = static_cast<UnitClass const *>(obj)->Class;
		if (!type) continue;
		bool matched = false;
		for (auto & entry : table.UniqueTypes) {
			if (entry.Type == type) {
				if (!entry.Refreshed) {
					entry.Refreshed = true;
					Populate_Type_Entry(entry, type);
				}
				matched = true;
				break;
			}
		}
		if (!matched && table.UniqueTypes.size() < 4096) {
			TypeEntry entry;
			entry.Refreshed = true;
			if (Populate_Type_Entry(entry, type)) {
				table.UniqueTypes.push_back(entry);
			}
		}
	}
	for (std::size_t k = 0; k < table.UniqueTypes.size(); ++k) {
		auto & entry = table.UniqueTypes[k];
		if (!entry.Refreshed) {
			entry.Type = nullptr;
			entry.Valid = false;
			entry.MaxAbsMod.fill(0.0);
			if (k == 0) table.PrimaryType = nullptr;
		}
	}
}

int Register_Target_Type(TargetTable & table, UnitTypeClass const * type)
{
	for (int k = 0; k < static_cast<int>(table.UniqueTypes.size()); ++k) {
		if (table.UniqueTypes[k].Type == type) return k;
	}
	TypeEntry entry;
	if (table.UniqueTypes.size() >= 4096 || !Populate_Type_Entry(entry, type)) return -1;
	int const idx = static_cast<int>(table.UniqueTypes.size());
	table.UniqueTypes.push_back(entry);
	if (idx == 0) table.PrimaryType = type;
	return idx;
}

bool Known_Target_Type(TargetTable const & table, UnitTypeClass const * type)
{
	if (!type) return false;
	for (auto const & entry : table.UniqueTypes) {
		if (entry.Type == type) return entry.Valid;
	}
	return table.UniqueTypes.size() < 4096 && Plain_Target_Type(type);
}

void Finalize_Cell_Spans(TargetTable & t)
{
	t.CellSpans.clear();
	if (t.TouchedWords.empty()) return;
	std::sort(t.TouchedWords.begin(), t.TouchedWords.end());
	for (int const word : t.TouchedWords) {
		auto bits = t.ScratchCoverage[word];
		t.ScratchCoverage[word] = 0;
		int const slot = word * 64;
		while (bits) {
			int const first = std::countr_zero(bits);
			int const end = first + std::countr_one(bits >> first);
			if (!t.CellSpans.empty() && t.CellSpans.back().End == slot + first) {
				t.CellSpans.back().End = slot + end;
			} else {
				t.CellSpans.push_back({slot + first, slot + end});
			}
			if (end == 64) break;
			bits &= UINT64_MAX << end;
		}
	}
	t.TouchedWords.clear();
}

int Find_Or_Create_Bucket(TargetTable & table, int owner, int grid_slot, Coord const & pos)
{
	int const head = table.Grid[grid_slot];
	for (int cur = head; cur >= 0; cur = table.GridNodes[cur].Next) {
		if (table.GridNodes[cur].House == owner) return table.GridNodes[cur].BucketIndex;
	}
	if (head < 0) table.TouchedGrid.push_back(grid_slot);
	auto & bins = table.HouseBuckets[owner];
	int const b_idx = static_cast<int>(bins.size());
	bins.push_back({pos, pos});
	int const node_idx = static_cast<int>(table.GridNodes.size());
	table.GridNodes.push_back({owner, b_idx, head});
	table.Grid[grid_slot] = node_idx;
	return b_idx;
}

int Find_Table_Index(TargetTable const & table, void const * ptr, int id)
{
	if (table.IndexByID.empty()) return -1;
	std::size_t const mask = table.IndexByID.size() - 1;
	std::uint32_t const stamp = table.IndexStamp;
	auto slot = static_cast<std::size_t>(unsigned(id)) & mask;
	while (table.IndexByID[slot].Stamp == stamp) {
		int const idx = table.IndexByID[slot].Index;
		if (unsigned(idx) < unsigned(table.ObjectCount) && table.Objects[idx] == ptr) return idx;
		slot = (slot + 1) & mask;
	}
	return -1;
}

void Capture(TargetTable & table)
{
	int const count = Technos.Count();
	table.ObjectCount = count;
	table.PrimaryType = nullptr;
	for (unsigned m = table.ActiveHouseMask; m; m &= m - 1) {
		table.HouseBuckets[std::countr_zero(m)].clear();
	}
	table.ActiveHouseMask = 0;
	table.UniqueTypes.clear();
	table.Objects.resize(count);
	table.Positions.resize(count);
	table.Owners.resize(count);
	table.CellIndices.resize(count);
	table.RowSlot.assign(count, -1);
	table.CapturedTypes.assign(count, nullptr);

	std::size_t const id_cap = std::bit_ceil(static_cast<std::size_t>(std::max(64, count * 2)));
	if (table.IndexByID.size() < id_cap) {
		table.IndexByID.assign(id_cap, {});
		table.IndexStamp = 1;
	} else if (++table.IndexStamp == 0) {
		std::fill(table.IndexByID.begin(), table.IndexByID.end(), StampedSlot{});
		table.IndexStamp = 1;
	}
	std::size_t const id_mask = table.IndexByID.size() - 1;
	std::uint32_t const id_stamp = table.IndexStamp;

	for (int i = 0; i < count; ++i) {
		auto * obj = Technos[i];
		table.Objects[i] = obj;
		if (!obj) continue;
		auto id_slot = static_cast<std::size_t>(unsigned(obj->ID)) & id_mask;
		while (table.IndexByID[id_slot].Stamp == id_stamp) id_slot = (id_slot + 1) & id_mask;
		table.IndexByID[id_slot] = {id_stamp, i};

		auto const & pos = obj->Position;
		int const cell = Physical_Cell(pos);
		table.CellIndices[i] = cell;
		table.Positions[i] = pos;
		int const owner = obj->House ? int(obj->House->HeapID) : -1;
		table.Owners[i] = owner;
		if (!MTCombat::Is_Native_Unit(*obj) || cell < 0 || unsigned(owner) >= 32) continue;
		auto * unit = static_cast<UnitClass *>(obj);
		auto * type = unit->Class;
		int const type_idx = (type && type == table.PrimaryType) ? 0 : Register_Target_Type(table, type);
		if (type_idx < 0) continue;
		table.CapturedTypes[i] = type;
		table.ActiveHouseMask |= 1u << owner;
		int const g = (pos.X / BucketWidth) + Across * (pos.Y / BucketWidth);
		int const b_idx = Find_Or_Create_Bucket(table, owner, g, pos);
		auto & bin = table.HouseBuckets[owner][b_idx];
		bin.Low.X = std::min(bin.Low.X, pos.X);
		bin.Low.Y = std::min(bin.Low.Y, pos.Y);
		bin.Low.Z = std::min(bin.Low.Z, pos.Z);
		bin.High.X = std::max(bin.High.X, pos.X);
		bin.High.Y = std::max(bin.High.Y, pos.Y);
		bin.High.Z = std::max(bin.High.Z, pos.Z);
		++bin.End;
		bin.TypeMask |= 1u << std::min(31, type_idx);
		// Store encoded (b_idx, type_idx) temporarily in RowSlot until scatter.
		table.RowSlot[i] = (b_idx << 12) | std::min(0xFFFu, unsigned(type_idx));

		auto & w = table.ScratchCoverage[cell / 64];
		if (!w) table.TouchedWords.push_back(cell / 64);
		w |= std::uint64_t{1} << (cell & 63);
	}

	for (int const g : table.TouchedGrid) table.Grid[g] = -1;
	table.TouchedGrid.clear();
	table.GridNodes.clear();
	Finalize_Cell_Spans(table);

	int offset = 0;
	for (unsigned m = table.ActiveHouseMask; m; m &= m - 1) {
		for (auto & bin : table.HouseBuckets[std::countr_zero(m)]) {
			int const size = bin.End;
			bin.Begin = bin.End = offset;
			offset += size;
		}
	}
	table.Rows.resize(offset);
	bool const normal_game = Session.Type == GAME_NORMAL;
	for (int i = 0; i < count; ++i) {
		int const packed = table.RowSlot[i];
		if (packed < 0) continue;
		int const owner = table.Owners[i];
		int const b_idx = packed >> 12;
		int const type_idx = packed & 0xFFF;
		auto * unit = static_cast<UnitClass *>(table.Objects[i]);
		auto const * type = table.CapturedTypes[i];
		auto const & te = table.UniqueTypes[type_idx];
		bool const passive = !normal_game && unit->House->Class && unit->House->Class->IsMultiplayPassive;
		int const cell_idx = table.CellIndices[i];
		auto const * const backing_cell = unsigned(cell_idx) < unsigned(Map.Array.Length())
			? Map.Array[cell_idx] : nullptr;
		bool const cell_backed = backing_cell != nullptr && backing_cell->CellID == table.Positions[i].As_Cell();
		std::uint8_t flags = 0;
		if (cell_backed && !unit->IsInLimbo && unit->Strength > 0 && unit->Strength <= type->MaxStrength &&
			unit->IsInPlayfield && unit->Layer == LAYER_GROUND && !unit->Disguised &&
			unit->Cloak == UNCLOAKED && !unit->IsImmobilized && !unit->IsSinking &&
			te.IsLegalTarget && !te.IsInsignificant && !passive &&
			unsigned(unit->CurrentMission) < unsigned(MISSION_COUNT) &&
			!unit->Current_Mission_Control().IsNoThreat && unit->HeightAGL >= -20) {
			flags |= RowTargetable;
		}
		if (unit->IsOwnedByPlayer || unit->IsDiscoveredByPlayer) flags |= RowDiscovered;
		if (unit->Veterancy.Is_Elite()) flags |= RowElite;
		if (te.SingleWeapon) flags |= RowSingleWeapon;
		if (unit->IsIronCurtained()) flags |= RowIronCurtained;
		if (unit->Deployed) flags |= RowDeployed;

		int const row_pos = table.HouseBuckets[owner][b_idx].End++;
		table.RowSlot[i] = row_pos;
		table.Rows[row_pos] = {
			table.Positions[i],
			i,
			unit->Strength,
			unit->EstimatedHealth,
			te.SpecialThreatValue,
			te.MaxStrength,
			type,
			unit->TarCom,
			static_cast<std::uint16_t>(type_idx),
			static_cast<std::uint8_t>(te.Armor),
			flags
		};
	}
}

bool Occupied_Cells_Present(TargetTable const & t)
{
	if (t.CellSpans.empty() || t.CellSpans.back().End > Map.Array.Length()) return false;
	for (auto const & span : t.CellSpans) {
		auto const first = &Map.Array[span.Begin];
		auto const last = first + (span.End - span.Begin);
		if (std::find(first, last, nullptr) != last) return false;
	}
	return true;
}

bool Is_Indexed_Unchanged(TargetTable const & t, int i, UnitClass const & unit)
{
	if (unsigned(i) >= unsigned(t.ObjectCount)) return false;
	int const row_slot = t.RowSlot[i];
	if (unsigned(row_slot) >= unsigned(t.Rows.size())) return false;
	auto const & row = t.Rows[row_slot];
	if (unsigned(row.TypeIndex) >= t.UniqueTypes.size()) return false;
	auto const & te = t.UniqueTypes[row.TypeIndex];
	return te.Valid && te.Type == unit.Class &&
		unit.Position == t.Positions[i] && unit.House->HeapID == t.Owners[i] &&
		unit.Class == t.CapturedTypes[i];
}

struct CandidateBucket {
	double Sq;
	std::uint16_t House;
	std::uint16_t Bin;
};

void Predict(TargetTable const & t, Prediction & p)
{
	unsigned const enemy_mask = (~p.Allies) & t.ActiveHouseMask;
	if (!enemy_mask) return;
	auto const & q = p.Query;
	QueryBounds bounds;
	bounds.Init(t, q);
	std::uint8_t const req_flags = RowTargetable | (p.RequireDiscovered ? RowDiscovered : 0);
	int high = -1;

	auto eval_bucket = [&](int h, Bucket const & bin) {
		int const is_enemy = (p.Enemy != HOUSE_NONE && p.Enemy == h) ? 1 : 0;
		bool const hunt_clamp = p.AllToHunt && p.Enemy != HOUSE_NONE && p.Enemy != h;
		if (hunt_clamp && high >= 2) return;
		double const house_bonus = is_enemy ? q.EnemyBonus : 0.0;
		for (int j = bin.Begin; j < bin.End; ++j) {
			auto const & row = t.Rows[j];
			if ((row.Flags & req_flags) != req_flags) continue;
			if (!p.IsHuman && (row.Flags & RowIronCurtained)) continue;
			if (float(q.MyWarhead->Modifier[row.Armor]) <= 0.02f) continue;
			if (p.VHP == 2 && row.Estimated <= 0) continue;
			if (Point_Distance_Sq(p.Origin, row.Pos) >= bounds.Row_Sq_Prune(is_enemy, row.TypeIndex)) {
				continue;
			}
			auto const & te = t.UniqueTypes[row.TypeIndex];
			int const slot = (te.DeployFire && (row.Flags & RowDeployed)) ? te.DeployFireWeapon : 0;
			double const mod = slot == 1
				? ((row.Flags & RowElite) ? te.EliteMod1[q.SourceArmor] : te.NormalMod1[q.SourceArmor])
				: ((row.Flags & RowElite) ? te.EliteMod[q.SourceArmor] : te.NormalMod[q.SourceArmor]);
			int value = Target_Score(q, row.Target == p.Source, mod, row.SpecialThreat, house_bonus,
				te.Armor, row.Strength, row.MaxStrength, row.Estimated, p.VHP,
				Distance(p.Origin, row.Pos, false));
			if (hunt_clamp) value = 1;
			if (!value) continue;
			value = std::max(1, value);
			if (value > high || (value == high && row.Index < p.Best)) {
				bool const raised = value > high;
				high = value;
				p.Best = row.Index;
				if (raised) bounds.Update_Prune(q, high, false);
			}
		}
	};

	// Evaluate the single closest enemy bucket first to establish a tight pruning bound before sorting survivors.
	double min_sq = 1e30;
	int first_h = -1, first_b = -1;
	for (unsigned m = enemy_mask; m; m &= m - 1) {
		int const h = std::countr_zero(m);
		auto const & bins = t.HouseBuckets[h];
		for (int b = 0; b < static_cast<int>(bins.size()); ++b) {
			double const sq = Closest_Distance_Sq(p.Origin, bins[b]);
			if (sq < min_sq) {
				min_sq = sq;
				first_h = h;
				first_b = b;
			}
		}
	}
	if (first_h < 0) return;
	eval_bucket(first_h, t.HouseBuckets[first_h][first_b]);

	static thread_local std::vector<CandidateBucket> survivors;
	survivors.clear();
	for (unsigned m = enemy_mask; m; m &= m - 1) {
		int const h = std::countr_zero(m);
		if (p.AllToHunt && p.Enemy != HOUSE_NONE && p.Enemy != h && high >= 2) continue;
		int const is_enemy = (p.Enemy != HOUSE_NONE && p.Enemy == h) ? 1 : 0;
		auto const & bins = t.HouseBuckets[h];
		for (int b = 0; b < static_cast<int>(bins.size()); ++b) {
			if (h == first_h && b == first_b) continue;
			double const sq = Closest_Distance_Sq(p.Origin, bins[b]);
			if (sq >= bounds.Bucket_Sq_Prune(is_enemy, bins[b].TypeMask)) continue;
			survivors.push_back({sq, static_cast<std::uint16_t>(h), static_cast<std::uint16_t>(b)});
		}
	}
	if (survivors.empty()) return;
	std::sort(survivors.begin(), survivors.end(), [](CandidateBucket const & a, CandidateBucket const & b) {
		return a.Sq < b.Sq;
	});
	for (auto const & cand : survivors) {
		int const h = cand.House;
		if (p.AllToHunt && p.Enemy != HOUSE_NONE && p.Enemy != h && high >= 2) continue;
		int const is_enemy = (p.Enemy != HOUSE_NONE && p.Enemy == h) ? 1 : 0;
		auto const & bin = t.HouseBuckets[h][cand.Bin];
		if (cand.Sq >= bounds.Bucket_Sq_Prune(is_enemy, bin.TypeMask)) {
			if (bounds.Homogeneous && cand.Sq >= std::max(bounds.SingleSqPrune[0], bounds.SingleSqPrune[1])) break;
			continue;
		}
		eval_bucket(h, bin);
	}
}

std::size_t Prediction_Slot(CombatState const & state, TechnoClass const & source)
{
	constexpr std::size_t mask = CombatState::LookupSlots - 1;
	static_assert((mask & (mask + 1)) == 0);
	std::uint32_t const stamp = state.LookupStamp;
	// A wave fills at most a quarter of the table, so probing always reaches an empty slot.
	auto slot = unsigned(source.ID) & mask;
	while (state.Lookup[slot].Stamp == stamp) {
		auto const & candidate = state.Requests[state.Lookup[slot].Index];
		if (candidate.Source == &source && candidate.SourceID == source.ID) break;
		slot = (slot + 1) & mask;
	}
	return slot;
}

Prediction const * Find_Prediction(TechnoClass const & source)
{
	auto const & s = State();
	if (!s.Active || s.Requests.empty()) return nullptr;
	auto const & entry = s.Lookup[Prediction_Slot(s, source)];
	return entry.Stamp != s.LookupStamp ? nullptr : &s.Requests[entry.Index];
}

bool Validate_Wave_Snapshot(CombatState & s)
{
	int const count = Technos.Count();
	Refresh_Target_Types_From_Live_Units(s.Table, count);
	auto const & t = s.Table;
	++s.ValidationPasses;
	s.WaveChangedRows.clear();
	if (count != t.ObjectCount) return false;
	s.WaveRowMarked.assign(count, 0);
	bool const cells_present = Occupied_Cells_Present(t);
	auto const drive_vtable = Drive_Vtable();
	unsigned blocked_houses = 0;
	for (int i = 0; i < count; ++i) {
		auto * obj = Technos[i];
		if (!obj || !obj->House || t.Objects[i] != obj) return false;
		int const h = obj->House->HeapID;
		if (!MTCombat::Is_Native_Unit(*obj)) {
			if (MTCombat::Native_Kind(*obj) == RTTI_NONE) return false;
			if (obj->Layer == LAYER_GROUND) {
				if (unsigned(h) >= 32) return false;
				blocked_houses |= 1u << h;
			}
			continue;
		}
		if (obj->Layer != LAYER_GROUND) continue;
		if (unsigned(h) >= 32) return false;
		auto const & unit = static_cast<UnitClass const &>(*obj);
		if (!Known_Target_Type(t, unit.Class) || unit.Disguised || unit.Cloak != UNCLOAKED ||
			unsigned(unit.Strength) > unsigned(unit.Class->MaxStrength) ||
			Combat_Vtable(unit.Locomotion) != drive_vtable) {
			blocked_houses |= 1u << h;
			continue;
		}
		bool const indexed = Is_Indexed_Unchanged(t, i, unit);
		if (!indexed || !cells_present || unit.IsOnBridge) {
			int const cell_index = indexed ? t.CellIndices[i] : Physical_Cell(unit.Position);
			if (unsigned(cell_index) >= unsigned(Map.Array.Length())) {
				blocked_houses |= 1u << h;
				continue;
			}
			auto const * cell = Map.Array[cell_index];
			if (!cell || (unit.IsOnBridge && cell->IsUnderBridge)) {
				blocked_houses |= 1u << h;
				continue;
			}
		}
		if (!indexed) {
			s.WaveRowMarked[i] = 1;
			s.WaveChangedRows.push_back(i);
		}
	}
	s.ValidatedCount = count;
	s.WaveBlockedHouses = blocked_houses;
	s.WaveClean = true;
	return true;
}

bool Trusted_Nav_Or_Tar(AbstractClass const * ptr)
{
	if (!ptr) return true;
	if (MTCombat::Is_Native_Cell(*ptr)) return true;
	if (!MTCombat::Is_Native_Unit(*ptr)) return false;
	auto const * other = static_cast<UnitClass const *>(ptr);
	return MTCombat::Has_Drive_Locomotor(other->Locomotion) && other->CurrentTube < 0;
}

bool Clean_Hidden_Cell(UnitClass const & u)
{
	if (!u.Class->CanBeHidden) return true;
	int const idx = Physical_Cell(u.Position);
	if (unsigned(idx) >= unsigned(Map.Array.Length())) return false;
	auto const * cell = Map.Array[idx];
	if (!cell) return false;
	for (auto const * occ = cell->OccupierPtr; occ; occ = occ->Next) {
		if (occ != &u && !MTCombat::Is_Native_Unit(*occ)) return false;
	}
	return true;
}

bool Isolated_Plain_Unit(UnitClass const & u)
{
	return u.Class && u.Class->SensorsSight == 0 &&
		MTCombat::Has_Drive_Locomotor(u.Locomotion) &&
		!u.LocomotorTarget && !u.LocomotorSource && !u.DrainTarget && !u.DrainingMe &&
		!u.TemporalImUsing && !u.TemporalTargetingMe && !u.SlaveManager && !u.CaptureManager &&
		!u.SpawnManager && !u.ParasiteEatingMe && !u.ParasiteImUsing && !u.AttachedBomb &&
		!u.Cargo.Is_Something_Attached() && !u.Transporter && !u.FollowingMe && !u.IsFollowing &&
		!u.DirectRockerLinkedUnit && !u.BunkerLinkedItem && !u.Tag &&
		!u.Team && !(u.RadioLinks.Length() > 0 && u.HasAnyLink()) &&
		!u.QueueUpToEnter && u.CurrentTube < 0 &&
		Trusted_Nav_Or_Tar(u.NavCom) && Trusted_Nav_Or_Tar(u.TarCom) && Clean_Hidden_Cell(u);
}

} // namespace

bool MTCombat::Enabled() { return State().Enabled && MTRuntime::Is_Combat_Enabled(); }
void MTCombat::Set_Enabled_For_Test(bool enabled) { State().Enabled = enabled; }
bool MTCombat::Is_Wave_Clean_For_Test() { return State().WaveClean; }
unsigned long long MTCombat::Validation_Passes_For_Test() { return State().ValidationPasses; }
unsigned long long MTCombat::Pruned_Buckets_For_Test() { return State().Pruned; }
unsigned MTCombat::Last_Wave_Worker_Mask_For_Test() { return State().LastWorkerMask; }

MTCombat::LogicScope::LogicScope() : Previous(State().InLogicAI)
{
	auto & s = State();
	s.InLogicAI = true;
	s.WaveClean = false;
	s.TrustedDispatch = false;
	s.CurrentUnit = nullptr;
	s.CurrentIndex = -1;
}

MTCombat::LogicScope::~LogicScope()
{
	auto & s = State();
	s.InLogicAI = Previous;
	s.WaveClean = false;
	s.TrustedDispatch = false;
	s.CurrentUnit = nullptr;
	s.CurrentIndex = -1;
}

void MTCombat::Invalidate_Wave()
{
	auto & s = State();
	s.WaveClean = false;
	s.TrustedDispatch = false;
}

void MTCombat::Before_Logic_Object(ObjectClass * object)
{
	auto & s = State();
	if (!s.InLogicAI || !s.Active) return;
	if (!object || !Is_Native_Unit(*object) || !Isolated_Plain_Unit(*static_cast<UnitClass const *>(object))) {
		s.WaveClean = false;
		s.TrustedDispatch = false;
		s.CurrentUnit = nullptr;
		s.CurrentIndex = -1;
		return;
	}
	auto * u = static_cast<UnitClass *>(object);
	s.TrustedDispatch = true;
	s.CurrentUnit = u;
	s.CurrentID = u->ID;
	s.CurrentIndex = s.Built ? Find_Table_Index(s.Table, u, u->ID) : -1;
}

void MTCombat::After_Logic_Object(ObjectClass * object)
{
	auto & s = State();
	bool const was_trusted = s.TrustedDispatch;
	s.TrustedDispatch = false;
	if (!s.WaveClean) {
		s.CurrentUnit = nullptr;
		s.CurrentIndex = -1;
		return;
	}
	if (!was_trusted || !s.InLogicAI || !s.Active || !s.Built || !s.CurrentUnit || object != s.CurrentUnit ||
		Technos.Count() != s.ValidatedCount || s.ValidatedCount != s.Table.ObjectCount) {
		s.WaveClean = false;
		s.CurrentUnit = nullptr;
		s.CurrentIndex = -1;
		return;
	}
	int const idx = s.CurrentIndex >= 0 ? s.CurrentIndex : Find_Table_Index(s.Table, s.CurrentUnit, s.CurrentID);
	s.CurrentUnit = nullptr;
	s.CurrentIndex = -1;
	if (unsigned(idx) >= unsigned(s.ValidatedCount) || s.Table.Objects[idx] != object || Technos[idx] != object) {
		s.WaveClean = false;
		return;
	}
	auto const & unit = *static_cast<UnitClass const *>(object);
	if (unit.ID != s.CurrentID || !unit.IsActive || unit.IsInLimbo || !unit.House || unsigned(unit.House->HeapID) >= 32 ||
		!Is_Native_Unit(unit) || !Isolated_Plain_Unit(unit) ||
		unit.Layer != LAYER_GROUND || unit.Disguised || unit.Cloak != UNCLOAKED ||
		!Known_Target_Type(s.Table, unit.Class) || unsigned(unit.Strength) > unsigned(unit.Class->MaxStrength)) {
		s.WaveClean = false;
		return;
	}
	bool const indexed = Is_Indexed_Unchanged(s.Table, idx, unit);
	if (!indexed || unit.IsOnBridge) {
		int const cell_index = indexed ? s.Table.CellIndices[idx] : Physical_Cell(unit.Position);
		if (unsigned(cell_index) >= unsigned(Map.Array.Length())) {
			s.WaveClean = false;
			return;
		}
		auto const * cell = Map.Array[cell_index];
		if (!cell || (unit.IsOnBridge && cell->IsUnderBridge)) {
			s.WaveClean = false;
			return;
		}
	}
	if (!indexed && !s.WaveRowMarked[idx]) {
		s.WaveRowMarked[idx] = 1;
		s.WaveChangedRows.push_back(idx);
	}
}

MTApproachPrediction const * MTCombat::Approach_For(TechnoClass const & source)
{
	if (!Enabled()) return nullptr;
	auto const * p = Find_Prediction(source);
	if (!p) return nullptr;
	auto const & s = State();
	auto const & result = s.Approaches[p - s.Requests.data()];
	return result.Range > 0 ? &result : nullptr;
}

void MTCombat::End_Wave()
{
	auto & s = State();
	s.Active = s.Built = s.WaveClean = s.TrustedDispatch = false;
	s.CurrentUnit = nullptr;
	s.CurrentIndex = -1;
	s.LastWorkerMask = 0;
	s.Requests.clear();
}

void MTCombat::Begin_Wave(LogicClass & logic, int first)
{
	End_Wave();
	auto & s = State();
	if (!Enabled() || (MTRuntime::Worker_Count() == 1 && !MTRuntime::Force_Parallel_For_Test()) || Technos.Count() < 16) return;
	s.Active = true;
	bool lookup_ready = false;
	bool need_targets = false;
	for (int i = first; i < logic.Count() && i - first < WaveSize; ++i) {
		auto * obj = logic[i];
		if (!obj || !Is_Native_Unit(*obj)) continue;
		auto * u = static_cast<UnitClass *>(obj);
		if ((u->Get_Mission() != MISSION_HUNT && u->MissionQueue != MISSION_HUNT) ||
			u->Mission_Timer_Value() != 0 || u->IsScanLimited || !Safe_Origin(u->Position)) continue;
		bool const has_target = u->TarCom != nullptr;
		if (has_target && (u->NavCom || !Is_Native_Unit(*u->TarCom))) continue;
		MTCombatQuery q;
		if (!Describe_Query(*u, q)) continue;
		auto const target_pos = has_target ? static_cast<UnitClass *>(u->TarCom)->Position : Coord(0, 0, 0);
		if (!Safe_Origin(target_pos)) continue;
		if (!lookup_ready) {
			if (++s.LookupStamp == 0) {
				s.Lookup.fill({});
				s.LookupStamp = 1;
			}
			lookup_ready = true;
		}
		need_targets |= !has_target;
		unsigned allies = u->House->Get_Ally_Flags();
		if (unsigned(u->House->HeapID) < 32) allies |= 1u << u->House->HeapID;
		auto const slot = Prediction_Slot(s, *u);
		s.Requests.push_back({u, u->ID, u->Position, allies, u->House->HeapID,
			u->House->Enemy, u->Class->VHPScan, bool(u->House->IsAllToHunt),
			Session.Type == GAME_NORMAL && u->House->Is_Player_Control(),
			bool(u->House->IsHuman), q,
			u->Get_Class_Weapon_Data(0)->Weapon->Range, has_target, target_pos});
		s.Lookup[slot] = {s.LookupStamp, static_cast<int>(s.Requests.size()) - 1};
	}
	if (s.Requests.empty()) return;
	if (need_targets) {
		Capture(s.Table);
		s.Built = true;
	}
	auto const simulation_control = SimulationFPState::Capture();
	std::atomic<unsigned> worker_mask{0};
	MTRuntime::Parallel_For(static_cast<int>(s.Requests.size()), 4, [&](int begin, int end, int worker_index) {
		WaveArithmetic arithmetic(simulation_control);
		if (unsigned(worker_index) < 32) {
			worker_mask.fetch_or(1u << worker_index, std::memory_order_relaxed);
		}
		for (int i = begin; i < end; ++i) {
			auto & p = s.Requests[i];
			auto & approach = s.Approaches[i];
			approach.Range = 0;
			try {
				if (!p.HasTarget) {
					Predict(s.Table, p);
					if (p.Best < 0) continue;
					p.TargetPosition = s.Table.Positions[p.Best];
				}
				Predict_Approach(approach, p.Origin, p.TargetPosition, p.WeaponRange);
			} catch (...) {
				p.Best = -1;
				approach.Range = 0;
			}
		}
	});
	s.LastWorkerMask = worker_mask.load(std::memory_order_relaxed);
}

bool MTCombat::Scan_Ground(TechnoClass const & source, ThreatType method, int mask, int zone, Coord const & coord,
	bool onlyenemy, bool controlled, ObjectClass const *& bestobject, int & bestval)
{
	auto & s = State();
	MTCombatQuery q;
	if (!s.Active || !Enabled() || controlled || (method & ~(THREAT_GROUND | THREAT_AIR | THREAT_BOATS)) ||
		!Safe_Origin(coord) || !Describe_Query(source, q)) return false;
	if (!s.Built) {
		Capture(s.Table);
		s.Built = true;
		s.WaveClean = false;
	}
	auto const & t = s.Table;
	int const count = Technos.Count();
	unsigned const allies = source.House->Get_Ally_Flags();
	int const owner = source.House->HeapID;
	bool const require_discovered = Session.Type == GAME_NORMAL && source.House->Is_Player_Control();
	auto const * source_type = static_cast<UnitClass const &>(source).Class;
	unsigned enemy_mask = ~allies;
	if (unsigned(owner) < 32) enemy_mask &= ~(1u << owner);
	if (onlyenemy) enemy_mask &= unsigned(source.House->Enemy) < 32 ? 1u << source.House->Enemy : 0;

	auto const in_scan = [&](TechnoClass const & obj) {
		if (obj.House == source.House || obj.Layer != LAYER_GROUND) return false;
		int const other = obj.House->HeapID;
		return !(other != HOUSE_NONE && other == owner) && !(unsigned(other) < 32 && (allies & (1u << other)))
			&& (!onlyenemy || other == source.House->Enemy);
	};

	std::vector<int> const * changed_rows = nullptr;
	bool const use_wave_clean = s.InLogicAI && s.TrustedDispatch && &source == s.CurrentUnit;
	if (use_wave_clean) {
		if (!s.WaveClean && !Validate_Wave_Snapshot(s)) return false;
		if (count != s.ValidatedCount || (s.WaveBlockedHouses & enemy_mask) != 0) return false;
		changed_rows = &s.WaveChangedRows;
	} else {
		if (s.InLogicAI) s.WaveClean = false;
		++s.ValidationPasses;
		Refresh_Target_Types_From_Live_Units(s.Table, count);
		s.ChangedRows.clear();
		auto const drive_vtable = Drive_Vtable();
		bool const cells_present = Occupied_Cells_Present(t);
		// A bucket bounds the live row by index, type, and position, even if the object at that index was replaced.
		for (int i = 0; i < count; ++i) {
			auto * obj = Technos[i];
			if (!obj || !obj->House) return false;
			if (!Is_Native_Unit(*obj)) {
				if (i >= t.ObjectCount || t.Objects[i] != obj || Native_Kind(*obj) == RTTI_NONE || in_scan(*obj)) {
					return false;
				}
				continue;
			}
			if (!in_scan(*obj)) continue;
			auto const & unit = static_cast<UnitClass const &>(*obj);
			if (unsigned(unit.House->HeapID) >= 32 || !Known_Target_Type(t, unit.Class) || unit.Disguised ||
				unit.Cloak != UNCLOAKED || unsigned(unit.Strength) > unsigned(unit.Class->MaxStrength) ||
				Combat_Vtable(unit.Locomotion) != drive_vtable) return false;
			bool const indexed = Is_Indexed_Unchanged(t, i, unit);
			bool const bridge_zone = zone != -1 && unit.IsOnBridge;
			if (!indexed || !cells_present || bridge_zone) {
				int const cell_index = indexed ? t.CellIndices[i] : Physical_Cell(unit.Position);
				if (unsigned(cell_index) >= unsigned(Map.Array.Length())) return false;
				auto const * cell = Map.Array[cell_index];
				if (!cell || (bridge_zone && cell->IsUnderBridge)) return false;
			}
			if (!indexed) s.ChangedRows.push_back(i);
		}
		changed_rows = &s.ChangedRows;
	}

	int best_index = -1;
	bool const in_cells = coord == COORD_NONE;
	Coord const origin = in_cells ? source.Position : coord;
	QueryBounds bounds;
	bounds.Init(t, q);
	if (bestval > 1) bounds.Update_Prune(q, bestval, in_cells);

	auto evaluate = [&](int i) {
		auto * obj = Technos[i];
		if (!in_scan(*obj) || obj->IsInLimbo || !obj->Strength || !obj->IsInPlayfield ||
			(require_discovered && !obj->IsOwnedByPlayer && !obj->IsDiscoveredByPlayer) ||
			(source_type->VHPScan == 2 && obj->EstimatedHealth <= 0)) return;
		auto const * ut = static_cast<UnitClass const *>(obj)->Class;
		if (bestval > 1 && !ut->DeployFire && ut->OpenTransportWeapon <= 0 &&
			!ut->Weapons[1].Weapon && !ut->EliteWeapons[1].Weapon) {
			auto const * weapon = ut->EliteWeapons[0].Weapon;
			if (!obj->Veterancy.Is_Elite() || !weapon) weapon = ut->Weapons[0].Weapon;
			double const mod = (weapon && weapon->WarheadPtr) ? weapon->WarheadPtr->Modifier[q.SourceArmor] : 0.0;
			bool const enemy = source.House->Enemy != HOUSE_NONE && source.House->Enemy == obj->House->HeapID;
			int const upper = Target_Score(q, obj->TarCom == &source, mod, ut->SpecialThreatValue,
				enemy ? q.EnemyBonus : 0.0, ut->Armor, obj->Strength, ut->MaxStrength, obj->EstimatedHealth,
				source_type->VHPScan, Distance(origin, obj->Position, in_cells));
			if (upper < bestval) return;
		}
		int value = 0;
		if (source.CanAutoTargetObject(method, mask, -1, obj, value, zone, coord) &&
			(value > bestval || (value == bestval && i < best_index))) {
			bool const raised = value > bestval;
			bestobject = obj;
			bestval = value;
			best_index = i;
			if (raised) bounds.Update_Prune(q, bestval, in_cells);
		}
	};

	auto const * p = Find_Prediction(source);
	int const predicted = p ? p->Best : -1;
	if (unsigned(predicted) < unsigned(count)) evaluate(predicted);
	for (int const i : *changed_rows) {
		if (i != predicted && unsigned(i) < unsigned(count)) evaluate(i);
	}
	bool const no_changes = changed_rows->empty();
	bool const all_to_hunt = source.House->IsAllToHunt && source.House->Enemy != HOUSE_NONE;
	for (unsigned m = enemy_mask & t.ActiveHouseMask; m; m &= m - 1) {
		int const h = std::countr_zero(m);
		auto const & bins = t.HouseBuckets[h];
		if (all_to_hunt && source.House->Enemy != h && bestval >= 2) {
			s.Pruned += bins.size();
			continue;
		}
		int const is_enemy = (source.House->Enemy != HOUSE_NONE && source.House->Enemy == h) ? 1 : 0;
		for (auto const & bin : bins) {
			if (Closest_Distance_Sq(origin, bin) >= bounds.Bucket_Sq_Prune(is_enemy, bin.TypeMask)) {
				++s.Pruned;
				continue;
			}
			for (int j = bin.Begin; j < bin.End; ++j) {
				auto const & row = t.Rows[j];
				int const i = row.Index;
				if (i >= count || i == predicted) continue;
				if (Point_Distance_Sq(origin, row.Pos) >= bounds.Row_Sq_Prune(is_enemy, row.TypeIndex)) continue;
				if (no_changes) {
					evaluate(i);
				} else {
					auto * obj = Technos[i];
					if (Is_Indexed_Unchanged(t, i, *static_cast<UnitClass const *>(obj))) {
						evaluate(i);
					}
				}
			}
		}
	}
	return true;
}

#endif
