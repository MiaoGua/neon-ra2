// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_world_opt.h"
#include "mt_combat.h"
#include "mt_pathfind.h"
#include "mt_runtime.h"
#include "mt_stage_prof.h"
#include "_logic.h"
#include "_map.h"
#include "_rules.h"
#include "anim.h"
#include "animtype.h"
#include "blight.h"
#include "building.h"
#include "builtype.h"
#include "bullet.h"
#include "bullettype.h"
#include "weapon.h"
#include "cell.h"
#include "drive.h"
#include "dsurface.h"
#include "geometry.h"
#include "globals.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "infatype.h"
#include "ini.h"
#include "inline.h"
#include "logic.h"
#include "map.h"
#include "psystype.h"
#include "rules.h"
#include "scenario.h"
#include "scheme.h"
#include "session.h"
#include "side.h"
#include "terrain.h"
#include "unit.h"
#include "unittype.h"
#include "walk.h"

#include <shellapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <climits>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <mutex>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <vector>

namespace Unsorted { extern Cell CellSpreadTable[]; }
extern int Session_WindowInputReplayMode;

namespace {

bool Sleep_Check_Requested()
{
	int count = 0;
	auto args = CommandLineToArgvW(GetCommandLineW(), &count);
	bool requested = false;
	if (args) {
		for (int i = 1; i < count; ++i) {
			if (_wcsicmp(args[i], L"--sleep-check") == 0) requested = true;
		}
		LocalFree(args);
	}
	return requested;
}

bool const sleep_check = Sleep_Check_Requested();

enum ConfigBit : std::uint32_t {
	Cfg_IdleSleep       = 1u << 0,
	Cfg_VerifyIdleSleep = 1u << 1,
	Cfg_ParallelSight   = 1u << 2,
	Cfg_SmoothScale     = 1u << 3,
	Cfg_TurnRNG         = 1u << 4,
	Cfg_DeepIdleSleep   = 1u << 5,
	Cfg_AllowMP         = 1u << 6,
	Cfg_Explicit        = 1u << 7,
};

constexpr std::uint32_t Default_Config_Bits(bool verify) noexcept
{
	return Cfg_IdleSleep |
		(verify ? Cfg_VerifyIdleSleep : 0u) |
		Cfg_ParallelSight |
		Cfg_TurnRNG |
		Cfg_DeepIdleSleep;
}

std::atomic<std::uint32_t> config_bits{Default_Config_Bits(sleep_check)};

void Update_Config_Bits(std::uint32_t clear_mask, std::uint32_t set_mask) noexcept
{
	std::uint32_t cur = config_bits.load(std::memory_order_relaxed);
	while (!config_bits.compare_exchange_weak(
		cur, (cur & ~clear_mask) | set_mask, std::memory_order_acq_rel, std::memory_order_relaxed)) {
	}
}

MTWorldOpt::Stats stats{};
thread_local MTWorldOpt::TurnStreamState tl_turn_rng{nullptr, 0ULL, 0u};

bool Equals_Ignore_Case(std::string_view a, std::string_view b) noexcept
{
	if (a.size() != b.size()) return false;
	for (std::size_t i = 0; i < a.size(); ++i) {
		unsigned char const ca = static_cast<unsigned char>(a[i]);
		unsigned char const cb = static_cast<unsigned char>(b[i]);
		if (std::tolower(ca) != std::tolower(cb)) return false;
	}
	return true;
}

bool Read_Env_Bool(char const * name, bool & out_value) noexcept
{
	char const * raw = std::getenv(name);
	if (!raw || raw[0] == '\0') return false;
	std::string_view sv(raw);
	while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
	while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
	if (sv.empty()) return false;
	if (sv == "1" || Equals_Ignore_Case(sv, "true") || Equals_Ignore_Case(sv, "yes") || Equals_Ignore_Case(sv, "on")) {
		out_value = true;
		return true;
	}
	if (sv == "0" || Equals_Ignore_Case(sv, "false") || Equals_Ignore_Case(sv, "no") || Equals_Ignore_Case(sv, "off")) {
		out_value = false;
		return true;
	}
	return false;
}

struct EffectiveSmoothConfig {
	bool IdleSleep;
	bool SmoothScale;
	bool TurnRNG;
	bool DeepIdleSleep;
	bool AllowMultiplayer;
};

EffectiveSmoothConfig Resolve_Smooth_Config() noexcept
{
	std::uint32_t const bits = config_bits.load(std::memory_order_acquire);
	EffectiveSmoothConfig cfg{
		(bits & Cfg_IdleSleep) != 0u,
		(bits & Cfg_SmoothScale) != 0u,
		(bits & Cfg_TurnRNG) != 0u,
		(bits & Cfg_DeepIdleSleep) != 0u,
		(bits & Cfg_AllowMP) != 0u
	};
	if ((bits & Cfg_Explicit) == 0u) {
		Read_Env_Bool("RA2_SMOOTH_SCALE", cfg.SmoothScale);
		Read_Env_Bool("RA2_TURN_RNG", cfg.TurnRNG);
		Read_Env_Bool("RA2_DEEP_IDLE_SLEEP", cfg.DeepIdleSleep);
		Read_Env_Bool("RA2_ALLOW_MP_SMOOTH_SCALE", cfg.AllowMultiplayer);
	}
	bool strict_retail = false;
	if (Read_Env_Bool("RA2_STRICT_RETAIL", strict_retail) && strict_retail) {
		cfg.SmoothScale = false;
	}
	return cfg;
}

bool Session_Allows_Smooth_Scale(bool allow_multiplayer) noexcept
{
	if (Session.Play || Session.Record || Session_WindowInputReplayMode != 0) return false;
	if (Session.Type != GAME_NORMAL && Session.Type != GAME_SKIRMISH && !allow_multiplayer) return false;
	return true;
}

std::uint64_t SplitMix64_Mix(std::uint64_t z) noexcept
{
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
	return z ^ (z >> 31);
}

void const * Read_Vtable(void const * object) noexcept
{
	void const * table = nullptr;
	if (object) std::memcpy(&table, object, sizeof(table));
	return table;
}

bool Is_Native_Terrain(ObjectClass const * obj)
{
	// Cache only the native MSVC vtable. Subclasses can override AI with the same game RTTI.
	static thread_local void const * native_vtable = nullptr;
	void const * const vtable = Read_Vtable(obj);
	if (native_vtable) return vtable == native_vtable;
	if (&typeid(*obj) != &typeid(TerrainClass)) return false;
	native_vtable = vtable;
	return true;
}

bool Has_Walk_Locomotor(ILocomotion const * locomotor)
{
	static void const * const walk_vtable = [] {
		WalkLocomotionClass walk;
		return Read_Vtable(static_cast<ILocomotion const *>(&walk));
	}();
	return locomotor != nullptr && Read_Vtable(locomotor) == walk_vtable;
}

struct LocoProtectedAccess : LocomotionClass {
	static FootClass * Linked_Foot(LocomotionClass const * loco) noexcept
	{
		return loco ? loco->*(&LocoProtectedAccess::LinkedTo) : nullptr;
	}
};

struct DriveTrackNumberTag { friend int DriveLocomotionClass::* Access_Field(DriveTrackNumberTag); };
template<int DriveLocomotionClass::* Field> struct BindDriveTrackNumber {
	friend int DriveLocomotionClass::* Access_Field(DriveTrackNumberTag) { return Field; }
};
template struct BindDriveTrackNumber<&DriveLocomotionClass::TrackNumber>;

struct DriveSpeedAccumTag { friend int DriveLocomotionClass::* Access_Field(DriveSpeedAccumTag); };
template<int DriveLocomotionClass::* Field> struct BindDriveSpeedAccum {
	friend int DriveLocomotionClass::* Access_Field(DriveSpeedAccumTag) { return Field; }
};
template struct BindDriveSpeedAccum<&DriveLocomotionClass::SpeedAccum>;

struct DriveTurretLockedDownTag { friend bool DriveLocomotionClass::* Access_Field(DriveTurretLockedDownTag); };
template<bool DriveLocomotionClass::* Field> struct BindDriveTurretLockedDown {
	friend bool DriveLocomotionClass::* Access_Field(DriveTurretLockedDownTag) { return Field; }
};
template struct BindDriveTurretLockedDown<&DriveLocomotionClass::IsTurretLockedDown>;

struct DriveDestTag { friend Coord DriveLocomotionClass::* Access_Field(DriveDestTag); };
template<Coord DriveLocomotionClass::* Field> struct BindDriveDest {
	friend Coord DriveLocomotionClass::* Access_Field(DriveDestTag) { return Field; }
};
template struct BindDriveDest<&DriveLocomotionClass::DestinationCoord>;

struct DriveHeadToTag { friend Coord DriveLocomotionClass::* Access_Field(DriveHeadToTag); };
template<Coord DriveLocomotionClass::* Field> struct BindDriveHeadTo {
	friend Coord DriveLocomotionClass::* Access_Field(DriveHeadToTag) { return Field; }
};
template struct BindDriveHeadTo<&DriveLocomotionClass::HeadToCoord>;

struct DriveIsRotatingTag { friend bool DriveLocomotionClass::* Access_Field(DriveIsRotatingTag); };
template<bool DriveLocomotionClass::* Field> struct BindDriveIsRotating {
	friend bool DriveLocomotionClass::* Access_Field(DriveIsRotatingTag) { return Field; }
};
template struct BindDriveIsRotating<&DriveLocomotionClass::IsRotating>;

struct DriveIsDrivingTag { friend bool DriveLocomotionClass::* Access_Field(DriveIsDrivingTag); };
template<bool DriveLocomotionClass::* Field> struct BindDriveIsDriving {
	friend bool DriveLocomotionClass::* Access_Field(DriveIsDrivingTag) { return Field; }
};
template struct BindDriveIsDriving<&DriveLocomotionClass::IsDriving>;

struct WalkDestTag { friend Coord WalkLocomotionClass::* Access_Field(WalkDestTag); };
template<Coord WalkLocomotionClass::* Field> struct BindWalkDest {
	friend Coord WalkLocomotionClass::* Access_Field(WalkDestTag) { return Field; }
};
template struct BindWalkDest<&WalkLocomotionClass::DestinationCoord>;

struct WalkHeadToTag { friend Coord WalkLocomotionClass::* Access_Field(WalkHeadToTag); };
template<Coord WalkLocomotionClass::* Field> struct BindWalkHeadTo {
	friend Coord WalkLocomotionClass::* Access_Field(WalkHeadToTag) { return Field; }
};
template struct BindWalkHeadTo<&WalkLocomotionClass::HeadToCoord>;

struct WalkIsMovingTag { friend bool WalkLocomotionClass::* Access_Field(WalkIsMovingTag); };
template<bool WalkLocomotionClass::* Field> struct BindWalkIsMoving {
	friend bool WalkLocomotionClass::* Access_Field(WalkIsMovingTag) { return Field; }
};
template struct BindWalkIsMoving<&WalkLocomotionClass::IsMoving>;

struct WalkIsProcTag { friend bool WalkLocomotionClass::* Access_Field(WalkIsProcTag); };
template<bool WalkLocomotionClass::* Field> struct BindWalkIsProc {
	friend bool WalkLocomotionClass::* Access_Field(WalkIsProcTag) { return Field; }
};
template struct BindWalkIsProc<&WalkLocomotionClass::IsProcessingMovement>;

struct WalkIsReallyTag { friend bool WalkLocomotionClass::* Access_Field(WalkIsReallyTag); };
template<bool WalkLocomotionClass::* Field> struct BindWalkIsReally {
	friend bool WalkLocomotionClass::* Access_Field(WalkIsReallyTag) { return Field; }
};
template struct BindWalkIsReally<&WalkLocomotionClass::IsReallyMoving>;

void Clamp_Wake_Frame(int & wake_frame, long long candidate) noexcept
{
	if (candidate < wake_frame) {
		wake_frame = candidate <= Frame ? Frame + 1 : static_cast<int>(candidate);
	}
}

void Clamp_Active_Timer(int & wake_frame, CDTimerClass<FrameTimerClass> const & timer) noexcept
{
	if (timer.Is_Active()) {
		int const rem = timer.Value();
		if (rem >= 1) {
			Clamp_Wake_Frame(wake_frame, static_cast<long long>(Frame) + rem);
		}
	}
}

bool Is_Positive_Zero_Float(float v) noexcept
{
	return std::bit_cast<std::uint32_t>(v) == 0u;
}

bool Valid_Map_Coord(Coord const & pos) noexcept
{
	Cell const cell = pos.As_Cell();
	if (static_cast<unsigned>(cell.X) >= MAP_CELL_W || static_cast<unsigned>(cell.Y) >= MAP_CELL_H) return false;
	int const idx = cell.Y * MAP_CELL_W + cell.X;
	return idx >= 0 && idx < Map.Array.Length() && Map.Array[idx] != nullptr;
}

inline bool Has_Idle_Mission(TechnoClass const & tech)
{
	return (tech.CurrentMission == MISSION_SLEEP || tech.CurrentMission == MISSION_HARMLESS ||
		tech.CurrentMission == MISSION_GUARD) && tech.MissionQueue == MISSION_NONE && tech.TarCom == nullptr;
}

inline bool Waiting_Target_Strictly_Out_Of_Range(TechnoClass const & tech, TechnoTypeClass const * tclass,
	RTTIType kind, long long & out_max_r)
{
	if (!tech.TarCom || (kind != RTTI_UNIT && kind != RTTI_INFANTRY)) return false;
	auto const & foot = static_cast<FootClass const &>(tech);
	if (tech.Arm.Value() != 0 || foot.IsOnBridge || foot.DirectRockerLinkedUnit != nullptr) return false;
	if (tech.SpawnManager != nullptr || tech.TemporalTargetingMe != nullptr) return false;
	if (tech.Cloak != UNCLOAKED || tech.BeingWarpedOut || tech.WarpingOut) return false;
	if (foot.LocomotorTarget != nullptr || foot.TemporalImUsing != nullptr || foot.Transporter != nullptr ||
		foot.InOpenToppedTransport || foot.BunkerLinkedItem != nullptr) return false;
	if (tclass->HasMultipleTurrets() || tclass->IsGattling) return false;

	int wslot = 0;
	if (kind == RTTI_UNIT) {
		auto const & unit = static_cast<UnitClass const &>(tech);
		auto const * const type = static_cast<UnitTypeClass const *>(tclass);
		if (type->DeployFire || type->DeployToFire || type->DeploysInto != nullptr) return false;
		if (type->Weapons[1].Weapon || type->EliteWeapons[1].Weapon) return false;
		if (unit.IsFiring || unit.DeathCounter >= 0 || unit.FiringSyncDelay != -1) return false;
	} else {
		auto const & inf = static_cast<InfantryClass const &>(tech);
		auto const * const type = static_cast<InfantryTypeClass const *>(tclass);
		if (inf.IsFiring || type->IsEngineer || type->IsVehicleThief || type->IsBomber ||
			type->IsThief || type->IsAgent || inf.IsParalyzed()) return false;
		if (type->DeployFire) {
			wslot = (inf.Doing >= 0x1b && inf.Doing <= 0x1e) ? type->DeployFireWeapon : 0;
		} else if (type->Weapons[1].Weapon || type->EliteWeapons[1].Weapon) {
			return false;
		}
	}
	if (static_cast<std::size_t>(wslot) >= std::size(tclass->Weapons) ||
		static_cast<std::size_t>(wslot) >= std::size(tclass->EliteWeapons)) return false;
	auto const * const w0 = tech.Veterancy.Is_Elite() && tclass->EliteWeapons[wslot].Weapon
		? tclass->EliteWeapons[wslot].Weapon : tclass->Weapons[wslot].Weapon;
	if (!w0 || !w0->Bullet || w0->Range <= 0 || w0->Range > 262144 || tclass->AirRangeBonus > 262144) return false;
	if (static_cast<long long>(w0->Attack) + w0->AmbientDamage < 0 || w0->CellRangefinding ||
		w0->Spawner || w0->IsMagBeam || w0->UseFireParticles || w0->IsRailgun ||
		w0->UseSparkParticles || w0->IsSonic) return false;

	bool const tgt_unit = MTCombat::Is_Native_Unit(*tech.TarCom);
	bool const tgt_inf = !tgt_unit && (tech.TarCom->AbstractFlags & 2) &&
		MTCombat::Is_Native_Ground_Occupier(*static_cast<ObjectClass const *>(tech.TarCom));
	if (!tgt_unit && !tgt_inf) return false;
	auto const * const target_foot = static_cast<FootClass const *>(tech.TarCom);
	if (!target_foot->IsActive || target_foot->IsInLimbo || target_foot->Strength <= 0) return false;
	if (target_foot->IsOnBridge || target_foot->Cloak != UNCLOAKED || target_foot->Disguised) return false;
	ILocomotion const * const iloco = static_cast<ILocomotion const *>(target_foot->Locomotion);
	if (tgt_unit ? !MTCombat::Has_Drive_Locomotor(iloco) : !MTCombat::Has_Walk_Locomotor(iloco)) return false;

	Cell const src_cell_id = tech.Position.As_Cell();
	Cell const tgt_cell_id = target_foot->Position.As_Cell();
	if (unsigned(src_cell_id.X) < MAP_CELL_W && unsigned(src_cell_id.Y) < MAP_CELL_H
		&& unsigned(tgt_cell_id.X) < MAP_CELL_W && unsigned(tgt_cell_id.Y) < MAP_CELL_H) {
		int const src_idx = src_cell_id.Y * MAP_CELL_W + src_cell_id.X;
		int const tgt_idx = tgt_cell_id.Y * MAP_CELL_W + tgt_cell_id.X;
		int const map_len = Map.Array.Length();
		if (src_idx < map_len && tgt_idx < map_len) {
			CellClass const * const src_cell = Map.Array[src_idx];
			CellClass const * const tgt_cell = Map.Array[tgt_idx];
			if (src_cell != nullptr && tgt_cell != nullptr
				&& src_cell->CellID == src_cell_id && tgt_cell->CellID == tgt_cell_id
				&& (!w0->Bullet->SubjectToElevation
					|| (Rule->ElevationIncrement > 0
						&& Rule->ElevationIncrementBonus >= 0.0
						&& Rule->ElevationBonusCap >= 0.0
						&& Rule->ElevationBonusCap <= 256.0))) {
				long long max_r = static_cast<long long>(w0->Range)
					+ (tclass->AirRangeBonus > 0 ? static_cast<long long>(tclass->AirRangeBonus) : 0LL);
				if (w0->Bullet->SubjectToElevation) {
					long long const dh = src_cell->Height > tgt_cell->Height
						? (static_cast<long long>(src_cell->Height) - static_cast<long long>(tgt_cell->Height) + 4LL)
						: 4LL;
					max_r += ((static_cast<long long>(Rule->ElevationBonusCap) + 1LL) << 8)
						+ dh * LEVEL_LEPTON_H;
				}
				max_r += (max_r >> 11) + 4LL;
				out_max_r = max_r;
				long long const dx = static_cast<long long>(tech.Position.X) - static_cast<long long>(target_foot->Position.X);
				long long const dy = static_cast<long long>(tech.Position.Y) - static_cast<long long>(target_foot->Position.Y);
				return (dx < 0 ? -dx : dx) > max_r || (dy < 0 ? -dy : dy) > max_r;
			}
		}
	}
	return false;
}

bool Can_Techno_Shared_Sleep(TechnoClass const & tech, TechnoTypeClass const * tclass, RTTIType kind,
	int & wake_frame, bool allow_waiting_hunt, bool allow_parallel,
	TechnoClass const *& out_wait_tar, long long & out_wait_max_r)
{
	if (!tclass || !tech.House || !Rule || !Map.RadarSurface) return false;
	if (!Has_Idle_Mission(tech)) {
		if (!allow_waiting_hunt || tech.CurrentMission != MISSION_HUNT || tech.MissionQueue != MISSION_NONE) return false;
		if (tech.TarCom != nullptr) {
			if (!Waiting_Target_Strictly_Out_Of_Range(tech, tclass, kind, out_wait_max_r)) return false;
			out_wait_tar = static_cast<TechnoClass const *>(tech.TarCom);
			// A moving target can enter range before the mission timer expires.
			Clamp_Wake_Frame(wake_frame, static_cast<long long>(Frame) + 1);
		}
	}
	if (!tech.IsActive || tech.IsInLimbo || tech.IsFalling || tech.IsMouseHovering) return false;
	if (tclass->AmbientSound != -1 || tech.CustomSound != -1) return false;
	if (tech.Strength <= 0 || tech.Strength != tclass->MaxStrength || tech.EstimatedHealth != tech.Strength) return false;
	bool const native_foot = (kind == RTTI_UNIT || kind == RTTI_INFANTRY);
	int const agl = native_foot ? tech.HeightAGL : tech.Get_Height_AGL();
	if (tclass->IsDamageSparks && 1.0 < Rule->ConditionYellow &&
		agl > -10 &&
		tech.ParticleSystems[ATTACHED_PARTICLE_SPARK] == nullptr) {
		for (int i = 0; i < tclass->DamageParticleSystems.Count(); ++i) {
			ParticleSystemTypeClass const * const pst = tclass->DamageParticleSystems[i];
			if (pst != nullptr && pst->BehavesLike == PSYS_BEHAVIOR_SPARK) return false;
		}
	}
	if (!Valid_Map_Coord(tech.Position)) return false;
	Coord const center_coord = native_foot ? tech.Position : tech.Center_Coord();
	if (!native_foot && !Valid_Map_Coord(center_coord)) return false;

	int const mission_rem = tech.Mission_Timer_Value();
	if (mission_rem < 1) return false;
	Clamp_Wake_Frame(wake_frame, static_cast<long long>(Frame) + mission_rem);

	if (tclass->IsGattling) return false;
	if (tech.IsIronCurtained() || tech.IronTintStage != 0) return false;
	if (tech.Airstrike != nullptr || tech.AirstrikeTintStage != 0) return false;
	if (static_cast<int>(tech.QueuedVoiceIndex) != -1 || tech.Berzerk) return false;
	if (tech.CurrentRanking != tech.Veterancy.Remaining_Levels()) return false;
	if (tech.DrainingMe != nullptr || tech.DrainTarget != nullptr || tech.DrainAnim != nullptr) return false;
	if (tech.IsSinking || tech.IsCrashing) return false;

	if (!Is_Positive_Zero_Float(tech.RockingSidewaysPerFrame) ||
		!Is_Positive_Zero_Float(tech.RockingForwardsPerFrame) ||
		!Is_Positive_Zero_Float(tech.AngleRotatedSideways) ||
		!Is_Positive_Zero_Float(tech.AngleRotatedForwards)) {
		return false;
	}

	if (tech.TurretRecoil.State != 0 || tech.BarrelRecoil.State != 0) return false;
	if (tclass->IsChargeTurret && (tech.Arm.Value() != 0 || tech.CurrentTurretNumber != 0)) return false;
	if (tech.Door.Is_Door_Opening() || tech.Door.Is_Door_Closing()) return false;
	if (tech.UnusedCooldown != 0 || tech.AttachedBomb != nullptr) return false;
	if (tech.SlaveManager != nullptr || tech.CaptureManager != nullptr || tech.SpawnManager != nullptr) return false;
	if (tech.FlashCount != 0 || tech.EMPLockRemaining != 0 || tech.RadarFlashTimer.Value() != 0) return false;
	if (tech.TemporalTargetingMe != nullptr || tech.IsBeingWarpedOut() || tech.IsWarpingIn()) return false;
	if (tech.BeingWarpedOut || tech.WarpingOut) return false;

	if (tech.Cloak != UNCLOAKED || tech.IsCloakable || tech.Is_Allowed_To_Recloak() ||
		((tech.Veterancy.Is_Veteran() || tech.Veterancy.Is_Elite()) && tech.Has_Ability(ABILITY_CLOAK))) {
		return false;
	}

	Cell const center_cell = center_coord.As_Cell();
	CellClass const & cover = allow_parallel
		? *Map.Array[center_cell.Y * MAP_CELL_W + center_cell.X] : Map[center_cell];
	if (allow_parallel && cover.CellID != center_cell) return false;
	HousesType const owner_id = tech.House->HeapID;
	bool const cell_cloaked = static_cast<unsigned>(owner_id) < 32u
		? (cover.CloakedBy & (1u << static_cast<unsigned>(owner_id))) != 0
		: cover.Is_Cloaked(owner_id);
	if (cell_cloaked) return false;

	if (tech.TurretIsRotating != 0) return false;
	if (tclass->IsTurretEquipped) {
		if (tech.TurretRotateSoundController.Event != nullptr ||
			tech.TurretRotateSoundController.EventType != nullptr ||
			tech.IsTurretRotateSoundPlaying != 1) {
			return false;
		}
	}

	if (tech.BehindAnim != nullptr) return false;
	if (tclass->CanBeHidden) {
		if (cover.OccupyHeightsCoveringMe != 0) return false;
		if (GameActive) {
			for (ObjectClass const * occ = cover.OccupierPtr; occ != nullptr; occ = occ->Next) {
				if (occ != &tech && !MTCombat::Is_Native_Ground_Occupier(*occ)) return false;
			}
		}
	}

	if (tech.MegaMissionIsAttackMove()) return false;
	if (tech.CurrentMission == MISSION_GUARD && tech.CanOpportunityFire()) {
		if (tech.TargetingTimer.Value() < 1) return false;
		Clamp_Active_Timer(wake_frame, tech.TargetingTimer);
	}

	if (!tech.IsDiscoveredByPlayer && Session.Type == GAME_NORMAL && !Map.Is_Shrouded(center_coord)) {
		return false;
	}
	Point2D const expected_radar_pos = (kind == RTTI_BUILDING)
		? tech.RadarPos
		: Map.Coord_To_Radar_Pixel(tech.Position, false);
	if (expected_radar_pos != tech.RadarPos) return false;
	DetectedType detected = DETECTED_NONE;
	bool const expected_visible = tech.Is_Radar_Visible(detected);
	if (detected != DETECTED_NONE) return false;
	if (expected_visible && !Map.RadarSurface->Get_Rect().Is_Point_Within(expected_radar_pos)) return false;
	if (tech.IsRadarTracked != expected_visible) return false;

	return true;
}

bool Can_Building_Idle_Sleep(BuildingClass const & bldg, int & wake_frame, bool allow_parallel,
	TechnoClass const *& out_wait_tar, long long & out_wait_max_r)
{
	BuildingTypeClass const * const type = bldg.Class;
	if (!Can_Techno_Shared_Sleep(bldg, type, RTTI_BUILDING, wake_frame, false, allow_parallel,
		out_wait_tar, out_wait_max_r)) return false;

	if (bldg.IsPowerOnline() != bldg.WasOnline) return false;
	if (bldg.CloakGeneratorState != 0) return false;
	if (type->WorkingSound != -1 || type->NotWorkingSound != -1) return false;
	bool const damaged = type->CanBeOccupied ? (1.0 <= Rule->ConditionRed) : (1.0 <= Rule->ConditionYellow);
	if (damaged || bldg.RequiresDamageFires || bldg.IsRepairing || bldg.IsGoingToBlow) return false;
	if (bldg.Strength != bldg.LastStrength) return false;
	if (bldg.QueueBState != BSTATE_NONE || bldg.BState == BSTATE_CONSTRUCTION || bldg.PrismStage != 0) return false;

	if (type->SuperWeapon != SUPER_NONE || type->IsCanUnitRepair || type->IsSiloDamage || type->IsRefinery) return false;
	if (type->ExtraPower > 0 && type->InfantryAbsorb) return false;
	if (bldg.Factory != nullptr || (type->ToBuild != RTTI_NONE && bldg.House->IsStarted)) return false;

	if (type->Overpowerable && (bldg.Overpowerers.Count() != 0 || bldg.IsOverpowered)) return false;
	if (type->CanBeOccupied) {
		if (bldg.GetOccupantCount() != 0) return false;
		if (type->Level == -1) {
			HouseClass const * civilian = nullptr;
			SideType const civ_side = SideClass::From_Name("Civilian");
			for (int i = 0; i < Houses.Count(); ++i) {
				if (Houses[i] != nullptr && Houses[i]->Class != nullptr && Houses[i]->Class->Side == civ_side) {
					civilian = Houses[i];
					break;
				}
			}
			if (bldg.House != civilian) return false;
		}
	}

	if (bldg.Ammo == 0 && type->MaxAmmo != 0 && !type->IsHospital && !type->IsArmory) return false;

	bool const turret_equipped = bldg.Is_Turret_Equipped();
	if (turret_equipped) {
		if (bldg.PrimaryFacing.Is_Rotating()) return false;
		AnimClass const * const turret_anim = bldg.Anims[BANIM_TURRET];
		if (turret_anim != nullptr) {
			int const expected_stage = TechnoClass::BodyShape[bldg.PrimaryFacing.Current().As_Dir32()];
			if (turret_anim->Animation.Fetch_Stage() != expected_stage ||
				turret_anim->Animation.Fetch_Step() != 0) {
				return false;
			}
		}
	}

	int const cash_rem = bldg.CashProductionTimer.Value();
	if (cash_rem == 1) return false;
	if (cash_rem > 1 && bldg.CashProductionTimer.Is_Active()) {
		Clamp_Wake_Frame(wake_frame, static_cast<long long>(Frame) + cash_rem - 1);
	}

	if (bldg.Has_Changed()) return false;
	int const stage_rate = bldg.Fetch_Rate();
	if (stage_rate == 0) {
		if (!turret_equipped && !bldg.IsReadyToCommence) return false;
	} else if (stage_rate > 0) {
		int const stage_rem = bldg.StageClass::Timer.Value();
		if (stage_rem < 1) return false;
		if (!turret_equipped && bldg.BState == BSTATE_NONE && !bldg.IsReadyToCommence) return false;
		Clamp_Active_Timer(wake_frame, bldg.StageClass::Timer);
	} else {
		return false;
	}

	CellClass const * const cell_ptr = bldg.Get_Cell_Ptr();
	if (!cell_ptr) return false;
	unsigned short const expected_brightness = static_cast<unsigned short>(
		const_cast<BuildingClass &>(bldg).Tinted_Brightness(cell_ptr->Brightness));
	if (bldg.Brightness != expected_brightness) return false;

	bool any_anim = false;
	for (int i = 0; i < BANIM_COUNT; ++i) {
		if (bldg.Anims[i] != nullptr) {
			any_anim = true;
			break;
		}
	}
	if (any_anim) {
		int const scheme = bldg.House->Scheme;
		DynamicVectorClass<ColorScheme *> const * const pal = type->Palette ? type->Palette : &ColorSchemes;
		if (scheme < 0 || scheme >= pal->Count() || (*pal)[scheme] == nullptr) return false;
		LightConvertClass * const expected_drawer = bldg.GetRemapColour();
		int expected_trans = bldg.TranslucencyLevel;
		if (expected_trans == 15 && bldg.Visual_Character() == VISUAL_HIDDEN) {
			expected_trans = 16;
		}
		for (int i = 0; i < BANIM_COUNT; ++i) {
			AnimClass const * const anim = bldg.Anims[i];
			if (!anim) continue;
			if (anim->TranslucencyLevel != expected_trans) return false;
			if (anim->Type != nullptr && anim->Type->ShouldUseCellDrawer) {
				if (anim->LightConvert != expected_drawer ||
					anim->TintColor != static_cast<int>(expected_brightness)) {
					return false;
				}
			}
		}
	}

	return true;
}

bool Can_Foot_Shared_Sleep(FootClass const & foot, TechnoTypeClass const * tclass, int & wake_frame)
{
	if (foot.HeightAGL != 0) return false;
	if (foot.IonBlastYDrawOffset != 0 || tclass->IdleRate != 0) return false;
	if (tclass->BalloonHover && !foot.IsInPlayfield) return false;

	CellClass const * const pos_cell = foot.Get_Cell_Ptr();
	if (!pos_cell) return false;
	if (!tclass->ImmuneToRadiation && Map[foot.Position.As_Cell()].GetRadLevel() > 0) {
		return false;
	}
	if (!foot.IsOnBridge && pos_cell->Ramp == 0) {
		if ((Frame & 63) == 63) {
			if (foot.Is_On_Elevation()) return false;
		} else {
			Clamp_Wake_Frame(wake_frame, Frame | 63);
		}
	}

	if (foot.IsMoveSoundPlaying || foot.MoveSoundDelay != 0 ||
		foot.MoveSoundAudioController.Event != nullptr ||
		foot.MoveSoundAudioController.EventType != nullptr) {
		return false;
	}
	if (foot.IsABomb || foot.WasSinkingAlready || foot.WasCrashingAlready) return false;
	if (foot.QueueUpToEnter != nullptr || foot.ParasiteEatingMe != nullptr || foot.DirectRockerLinkedUnit != nullptr) {
		return false;
	}
	return true;
}

CellClass const * Native_Occupied_Path_Cell(FootClass const & foot)
{
	Cell const nb_cell_id = Adjacent_Cell(foot.Position, foot.Path[0]).As_Cell();
	if (unsigned(nb_cell_id.X) >= MAP_CELL_W || unsigned(nb_cell_id.Y) >= MAP_CELL_H) return nullptr;
	int const nb_idx = nb_cell_id.Y * MAP_CELL_W + nb_cell_id.X;
	if (nb_idx >= Map.Array.Length()) return nullptr;
	CellClass const * const nb_cell = Map.Array[nb_idx];
	if (!nb_cell || nb_cell->CellID != nb_cell_id || nb_cell->IsUnderBridge || !nb_cell->OccupierPtr) {
		return nullptr;
	}
	for (ObjectClass const * occ = nb_cell->OccupierPtr; occ; occ = occ->Next) {
		if (!MTCombat::Is_Native_Ground_Occupier(*occ)) return nullptr;
	}
	return nb_cell;
}

bool Can_Unit_Idle_Sleep(UnitClass const & unit, int & wake_frame,
	bool & out_fast_defer, Cell & out_defer_dest, bool allow_parallel,
	TechnoClass const *& out_wait_tar, long long & out_wait_max_r,
	CellClass const *& out_watch_cell, ObjectClass const *& out_watch_blocker,
	unsigned char & out_watch_flags, int & out_defer_avoidance)
{
	if (unit.MissionQueue != MISSION_NONE) return false;
	bool const hunt = unit.CurrentMission == MISSION_HUNT;
	bool const jammed = unit.Path[0] != FACING_NONE;
	if (jammed && (!hunt || unit.Path[0] < FACING_FIRST || unit.Path[0] >= FACING_COUNT ||
		!unit.IsToPathAroundBlockage || unit.IsOnBridge)) return false;
	if (!hunt && !Has_Idle_Mission(unit)) return false;
	if (unit.Mission_Timer_Value() < 1) return false;
	UnitTypeClass const * const type = unit.Class;
	if (!type) return false;
	if (unit.Strength != type->MaxStrength || unit.EstimatedHealth != unit.Strength) return false;
	if (unit.NavCom != nullptr && (!hunt || !MTCombat::Is_Native_Cell(*unit.NavCom) ||
		unit.PositionCell == static_cast<CellClass const *>(unit.NavCom)->CellID)) return false;

	ILocomotion const * const iloco = static_cast<ILocomotion const *>(unit.Locomotion);
	if (!MTCombat::Has_Drive_Locomotor(iloco)) return false;
	auto const * const loco_base = static_cast<LocomotionClass const *>(iloco);
	if (LocoProtectedAccess::Linked_Foot(loco_base) != &unit) return false;
	auto const * const drive = static_cast<DriveLocomotionClass const *>(loco_base);
	if (const_cast<DriveLocomotionClass *>(drive)->DriveLocomotionClass::Is_Piggybacking()) return false;
	if (drive->*Access_Field(DriveTrackNumberTag{}) != -1) return false;
	if (drive->*Access_Field(DriveIsDrivingTag{}) || drive->*Access_Field(DriveIsRotatingTag{})) return false;
	if (drive->*Access_Field(DriveHeadToTag{}) != COORD_NONE) return false;
	Coord const & dest = drive->*Access_Field(DriveDestTag{});
	// A blocked hunt unit can retain nonzero speed while waiting for a path.
	if ((!hunt || dest == COORD_NONE) && unit.Speed != 0.0) return false;
	bool fast_defer = false;
	if (dest != COORD_NONE) {
		if (!hunt) return false;
		int const delay = unit.PathDelay.Value();
		if (jammed || delay >= 1) {
			if (drive->*Access_Field(DriveSpeedAccumTag{}) != 0 || !unit.IsInPlayfield) return false;
		}
		if (jammed) {
			if (type->IsTrain || !unit.Is_Ready_To_Move() || !unit.Is_In_Same_Zone(dest)) return false;
			if (DirType(DIR_MIN) < (unit.PrimaryFacing.Current() - DirType(unit.Path[0]))) return false;
			CellClass const * const cell = unit.Get_Cell_Ptr();
			if (!cell || drive->Current_Ramp() != cell->Ramp) return false;
			CellClass const * const nb_cell = Native_Occupied_Path_Cell(unit);
			if (!nb_cell || unit.Can_Enter_Cell(nb_cell, unit.Path[0], cell->Height, 0, true) != MOVE_MOVING_BLOCK) {
				return false;
			}
			out_watch_cell = nb_cell;
			out_watch_blocker = nb_cell->OccupierPtr;
			out_watch_flags = nb_cell->Flag.Composite;
		}
		if (delay >= 1) {
			if (jammed) {
				if (unit.IsNewNavCom) return false;
				Clamp_Wake_Frame(wake_frame, static_cast<long long>(Frame) + delay);
			} else {
				Clamp_Active_Timer(wake_frame, unit.PathDelay);
			}
		} else {
			if (delay != 0 || (!jammed && drive->*Access_Field(DriveTurretLockedDownTag{}))) return false;
			if (!MTPathfinder::Can_Fast_Defer_Waiting_Foot(&unit, dest.As_Cell(), allow_parallel)) return false;
			fast_defer = true;
			if (jammed) out_defer_avoidance = unit.BlockagePathDelay.Value() == 0 ? 2 : 1;
		}
	} else if (jammed || unit.NavCom != nullptr) {
		return false;
	}

	if (unit.IsDeactivated() || unit.DeathCounter != -1 || unit.CurrentTube >= 0) return false;
	if (unit.FiringSyncDelay != -1 || unit.IsHarvesting) return false;
	if (type->TurretSpins || unit.IsRotating) return false;
	if (unit.PrimaryFacing.Is_Rotating() || unit.SecondaryFacing.Is_Rotating()) return false;
	if (!Can_Techno_Shared_Sleep(unit, type, RTTI_UNIT, wake_frame, hunt, allow_parallel,
		out_wait_tar, out_wait_max_r)) return false;
	if (!Can_Foot_Shared_Sleep(unit, type, wake_frame)) return false;
	if (!jammed) {
		if (drive->Current_Ramp() != unit.Get_Cell_Ptr()->Ramp) return false;
		if (dest != COORD_NONE && !fast_defer && !unit.Is_In_Same_Zone(dest)) return false;
	}
	if (unit.TarCom != nullptr) {
		if (!type->IsTurretEquipped || type->HasMultipleTurrets() ||
			unit.PrimaryFacing.Desired() != unit.PrimaryFacing.Current()) return false;
		auto const * const wdata = unit.Veterancy.Is_Elite() && type->EliteWeapons[0].Weapon
			? &type->EliteWeapons[0] : &type->Weapons[0];
		if (wdata->Weapon && !wdata->Weapon->OmniFire) {
			if (reinterpret_cast<YRWeaponDataStruct const *>(wdata)->TurretLocked) {
				if (unit.SecondaryFacing.Current() != unit.PrimaryFacing.Current() ||
					unit.SecondaryFacing.Desired() != unit.PrimaryFacing.Current()) return false;
			} else if (unit.SecondaryFacing.Current() != unit.GetTargetDirection(unit.TarCom) ||
				unit.SecondaryFacing.Desired() != unit.SecondaryFacing.Current()) {
				return false;
			}
		}
	} else if (type->IsTurretEquipped && unit.SecondaryFacing.Current() != unit.PrimaryFacing.Current()) {
		return false;
	}

	if ((type->CanDisguise && !type->PermaDisguise) || type->SmallVisceroid || type->LargeVisceroid) return false;
	if (type->MaxPassengers > 0 && !unit.Door.Is_Door_Closed()) return false;
	if (type->DeploysInto != nullptr && !unit.House->Is_Human_Player() &&
		Session.Type != GAME_NORMAL && unit.House->IsBaseBuilding && unit.House->ConYards.Count() == 0) {
		return false;
	}
	if (type->Harvester && !unit.House->Is_Human_Player()) return false;
	if (unit.CurrentMission == MISSION_GUARD && unit.IsInPlayfield && !Map.In_Radar(unit.Position)) return false;

	if (type->MaxAmmo != -1 && unit.Ammo < type->MaxAmmo) {
		int const reload_rem = unit.ReloadTimer.Value();
		if (reload_rem < 1) return false;
		Clamp_Active_Timer(wake_frame, unit.ReloadTimer);
	}

	if (unit.Has_Changed()) return false;
	int const stage_rate = unit.Fetch_Rate();
	if (stage_rate > 0) {
		if (unit.StageClass::Timer.Value() < 1) return false;
		Clamp_Active_Timer(wake_frame, unit.StageClass::Timer);
	} else if (stage_rate < 0) {
		return false;
	}

	if (fast_defer) {
		out_fast_defer = true;
		out_defer_dest = dest.As_Cell();
		Clamp_Wake_Frame(wake_frame, static_cast<long long>(Frame) + 1);
	}
	return true;
}

bool Can_Infantry_Idle_Sleep(InfantryClass const & inf, int & wake_frame,
	bool & out_fast_defer, Cell & out_defer_dest, bool allow_parallel,
	TechnoClass const *& out_wait_tar, long long & out_wait_max_r,
	CellClass const *& out_watch_cell, ObjectClass const *& out_watch_blocker,
	unsigned char & out_watch_flags, int & out_defer_avoidance)
{
	if (inf.MissionQueue != MISSION_NONE) return false;
	bool const hunt = inf.CurrentMission == MISSION_HUNT;
	bool const jammed = inf.Path[0] != FACING_NONE;
	if (jammed && (!hunt || inf.Path[0] < FACING_FIRST || inf.Path[0] >= FACING_COUNT ||
		!inf.IsToPathAroundBlockage || inf.IsOnBridge)) return false;
	if (!hunt && !Has_Idle_Mission(inf)) return false;
	if (!hunt && inf.NavCom != nullptr) return false;
	if (!hunt && inf.Speed != 0.0) return false;
	if (inf.Mission_Timer_Value() < 1) return false;
	InfantryTypeClass const * const type = inf.Class;
	if (!type || !type->DoControls) return false;
	if (inf.Strength != type->MaxStrength || inf.EstimatedHealth != inf.Strength) return false;
	if (hunt && type->IsThief) return false;
	if (inf.CurrentTube >= 0) return false;
	if (inf.IsFiring || inf.Fear != 0) return false;
	if (inf.Doing != DO_STAND_READY &&
		inf.Doing != DO_STAND_GUARD &&
		inf.Doing != DO_PRONE &&
		inf.Doing != static_cast<DoType>(0x1c)) {
		return false;
	}
	if (inf.Fetch_Rate() != 0 || inf.Has_Changed()) return false;
	int const stage = inf.Fetch_Stage();
	if (stage < 0 || stage >= type->DoControls->Sequences[inf.Doing].Count) return false;

	ILocomotion const * const iloco = static_cast<ILocomotion const *>(inf.Locomotion);
	if (!Has_Walk_Locomotor(iloco)) return false;
	auto const * const loco_base = static_cast<LocomotionClass const *>(iloco);
	if (LocoProtectedAccess::Linked_Foot(loco_base) != &inf) return false;
	auto const * const walk = static_cast<WalkLocomotionClass const *>(loco_base);
	if (const_cast<WalkLocomotionClass *>(walk)->WalkLocomotionClass::Is_Piggybacking()) return false;
	if (walk->*Access_Field(WalkIsProcTag{}) || walk->*Access_Field(WalkIsReallyTag{})) return false;
	if (walk->*Access_Field(WalkHeadToTag{}) != COORD_NONE) return false;
	bool const is_moving = walk->*Access_Field(WalkIsMovingTag{});
	Coord const & dest = walk->*Access_Field(WalkDestTag{});
	bool fast_defer = false;
	if (dest != COORD_NONE) {
		if (!hunt || !is_moving) return false;
		if (jammed) {
			CellClass const * const nb_cell = Native_Occupied_Path_Cell(inf);
			if (!nb_cell || inf.Can_Enter_Cell(nb_cell, inf.Path[0], inf.Get_Cell_Height(), NULL, true) != MOVE_MOVING_BLOCK) {
				return false;
			}
			out_watch_cell = nb_cell;
			out_watch_blocker = nb_cell->OccupierPtr;
			out_watch_flags = nb_cell->Flag.Composite;
		}
		int const delay = inf.PathDelay.Value();
		if (delay >= 1) {
			if (jammed) {
				Clamp_Wake_Frame(wake_frame, static_cast<long long>(Frame) + delay);
			} else {
				Clamp_Active_Timer(wake_frame, inf.PathDelay);
			}
		} else {
			if (delay != 0) return false;
			if (!MTPathfinder::Can_Fast_Defer_Waiting_Foot(&inf, dest.As_Cell(), allow_parallel)) return false;
			fast_defer = true;
			if (jammed) out_defer_avoidance = inf.BlockagePathDelay.Value() == 0 ? 2 : 1;
		}
	} else {
		if (jammed || is_moving || inf.NavCom != nullptr || inf.Speed != 0.0 || inf.IsNewNavCom) return false;
	}

	if (!Can_Techno_Shared_Sleep(inf, type, RTTI_INFANTRY, wake_frame, hunt, allow_parallel,
		out_wait_tar, out_wait_max_r)) return false;
	if (!Can_Foot_Shared_Sleep(inf, type, wake_frame)) return false;
	if (inf.In_Which_Layer() != LAYER_GROUND) return false;
	if (inf.IsStoked && !inf.IsProne) {
		int const comment_rem = inf.Comment.Value();
		if (comment_rem < 1) return false;
		Clamp_Active_Timer(wake_frame, inf.Comment);
	}

	if (inf.CurrentMission == MISSION_GUARD) {
		if (Map[inf.Position.As_Cell()].Cell_Building() != nullptr || !Map.In_Radar(inf.Position)) {
			return false;
		}
	}
	if (inf.Team != nullptr && inf.IsInPlayfield && !inf.Team->IsLeaveMap) return false;

	if (fast_defer) {
		out_fast_defer = true;
		out_defer_dest = dest.As_Cell();
		Clamp_Wake_Frame(wake_frame, static_cast<long long>(Frame) + 1);
	}
	return true;
}

constexpr int max_sight = 10;

auto Build_Sight_Offsets()
{
	constexpr int diameter = 2 * max_sight + 1;
	std::array<MTWorldOpt::SightOffset, diameter * diameter> offsets{};
	for (int i = 0; i < MapClass::RadiusCount[max_sight]; ++i) {
		Cell const & cell = Unsorted::CellSpreadTable[i];
		offsets[i] = {static_cast<signed char>(cell.X), static_cast<signed char>(cell.Y),
			static_cast<unsigned short>(i)};
	}
	return offsets;
}

struct BuildingAnimShadow {
	LightConvertClass * Convert;
	int Tint;
	int Translucency;
	int Stage;
	int Step;
};

// Snapshots exact native object bytes, scenario RNG, and per-object Turn RNG stream across real AI().
template<class T>
void Verify_Object_AI(T * object, bool fast_defer = false)
{
	if (!Scen) {
		object->AI();
		return;
	}
	std::array<unsigned char, sizeof(T)> expected_obj;
	std::array<unsigned char, sizeof(Random2Class)> expected_rng;
	std::memcpy(expected_obj.data(), object, expected_obj.size());
	if constexpr (std::is_base_of_v<TechnoClass, T>) {
		std::size_t const accum_offset =
			reinterpret_cast<unsigned char const *>(&object->MissionAccumulateTime) -
			reinterpret_cast<unsigned char const *>(object);
		int const expected_accum = object->MissionAccumulateTime + 1;
		std::memcpy(expected_obj.data() + accum_offset, &expected_accum, sizeof(expected_accum));
	}
	if constexpr (std::is_base_of_v<FootClass, T>) {
		std::size_t const idle_offset =
			reinterpret_cast<unsigned char const *>(&object->IsIdle) -
			reinterpret_cast<unsigned char const *>(object);
		bool const expected_idle = false;
		std::memcpy(expected_obj.data() + idle_offset, &expected_idle, sizeof(expected_idle));
		if (fast_defer) {
			std::size_t const delay_offset =
				reinterpret_cast<unsigned char const *>(&object->PathDelay) -
				reinterpret_cast<unsigned char const *>(object);
			CDTimerClass<FrameTimerClass> const expected_delay(1);
			std::memcpy(expected_obj.data() + delay_offset, &expected_delay, sizeof(expected_delay));
		}
	}
	std::memcpy(expected_rng.data(), &Scen->RandomNumber, expected_rng.size());
	MTWorldOpt::TurnStreamState const expected_turn_rng = tl_turn_rng;

	std::array<BuildingAnimShadow, BANIM_COUNT> anim_shadows{};
	if constexpr (std::is_same_v<T, BuildingClass>) {
		for (int i = 0; i < BANIM_COUNT; ++i) {
			AnimClass const * const a = object->Anims[i];
			if (a) {
				anim_shadows[i] = {a->LightConvert, a->TintColor, a->TranslucencyLevel,
					a->Animation.Fetch_Stage(), a->Animation.Fetch_Step()};
			}
		}
	}

	object->AI();

	bool ok = std::memcmp(expected_obj.data(), object, expected_obj.size()) == 0 &&
		std::memcmp(expected_rng.data(), &Scen->RandomNumber, expected_rng.size()) == 0 &&
		tl_turn_rng.Target == expected_turn_rng.Target &&
		tl_turn_rng.State == expected_turn_rng.State &&
		tl_turn_rng.Draws == expected_turn_rng.Draws;

	if constexpr (std::is_same_v<T, BuildingClass>) {
		for (int i = 0; ok && i < BANIM_COUNT; ++i) {
			AnimClass const * const a = object->Anims[i];
			if (a) {
				ok = a->LightConvert == anim_shadows[i].Convert &&
					a->TintColor == anim_shadows[i].Tint &&
					a->TranslucencyLevel == anim_shadows[i].Translucency &&
					a->Animation.Fetch_Stage() == anim_shadows[i].Stage &&
					a->Animation.Fetch_Step() == anim_shadows[i].Step;
			}
		}
	}

	if (ok) {
		++stats.VerifiedSkips;
	} else {
		++stats.VerificationFailures;
	}
}

struct AttachedBulletAnimEntry {
	AnimClass * Anim;
	std::uint64_t RegId;
};

struct AttachedBulletAnimIndex {
	std::mutex Mutex;
	std::vector<AttachedBulletAnimEntry> Entries;
	std::uint64_t NextRegId = 0;
	std::atomic<bool> Dirty{false};
};

AttachedBulletAnimIndex & Attached_Bullet_Anim_Index()
{
	static AttachedBulletAnimIndex index;
	return index;
}

void Rebuild_Dirty_Attached_Bullet_Anims_Locked(AttachedBulletAnimIndex & index)
{
	std::vector<AttachedBulletAnimEntry> rebuilt;
	rebuilt.reserve(static_cast<std::size_t>(std::max(0, Anims.Count())));
	for (int i = 0; i < Anims.Count(); ++i) {
		AnimClass * const anim = Anims[i];
		if (anim == nullptr || anim->AttachedBullet == nullptr) continue;
		std::uint64_t reg_id = 0;
		for (auto const & existing : index.Entries) {
			if (existing.Anim == anim) {
				reg_id = existing.RegId;
				break;
			}
		}
		if (reg_id == 0) {
			reg_id = ++index.NextRegId;
		}
		rebuilt.push_back({anim, reg_id});
	}
	index.Entries = std::move(rebuilt);
}

std::uint64_t Base_Idless_Descriptor63(ObjectClass const * obj, std::uint32_t rtti) noexcept
{
	BuildingLightClass const * const blight =
		(rtti == RTTI_LIGHT) ? dynamic_cast<BuildingLightClass const *>(obj) : nullptr;
	std::uint64_t h = SplitMix64_Mix(
		(static_cast<std::uint64_t>(rtti) << 32) ^
		static_cast<std::uint32_t>(obj->ID));
	h = SplitMix64_Mix(h ^
		(static_cast<std::uint64_t>(static_cast<std::uint32_t>(obj->Position.X)) << 32) ^
		static_cast<std::uint32_t>(obj->Position.Y));
	h = SplitMix64_Mix(h ^
		(static_cast<std::uint64_t>(static_cast<std::uint32_t>(obj->Position.Z)) << 32) ^
		static_cast<std::uint32_t>(obj->Strength));
	if (blight != nullptr) {
		std::uint32_t const owner_id = (blight->Owner != nullptr && blight->Owner->ID > 0)
			? static_cast<std::uint32_t>(blight->Owner->ID)
			: 0u;
		h = SplitMix64_Mix(h ^
			(static_cast<std::uint64_t>(owner_id) << 32) ^
			static_cast<std::uint32_t>(blight->Behavior) ^
			(blight->IsOppositeDirection ? 0x9E3779B97F4A7C15ULL : 0ULL));
		h = SplitMix64_Mix(h ^
			(static_cast<std::uint64_t>(static_cast<std::uint32_t>(blight->RotationPivot.X)) << 32) ^
			static_cast<std::uint32_t>(blight->RotationPivot.Y));
		h = SplitMix64_Mix(h ^ static_cast<std::uint32_t>(blight->RotationPivot.Z));
	} else {
		h = SplitMix64_Mix(h ^ 0xD1B54A32D192ED03ULL);
	}
	return h & 0x7FFFFFFFFFFFFFFFULL;
}

struct ActiveBulletDetachFrame {
	BulletClass const * Bullet = nullptr;
	std::uint64_t InitialMaxRegId = 0;
	std::size_t ReentrantSpawns = 0;
	bool FinalCleanup = false;
	std::array<std::uint64_t, 16> InlineAttempted{};
	std::size_t InlineAttemptedCount = 0;
	std::vector<std::uint64_t> OverflowAttempted;
	ActiveBulletDetachFrame * Parent = nullptr;

	bool Was_Attempted(std::uint64_t reg_id) const noexcept
	{
		for (std::size_t i = 0; i < InlineAttemptedCount; ++i) {
			if (InlineAttempted[i] == reg_id) return true;
		}
		return std::find(OverflowAttempted.begin(), OverflowAttempted.end(), reg_id) != OverflowAttempted.end();
	}

	void Mark_Attempted(std::uint64_t reg_id)
	{
		if (InlineAttemptedCount < InlineAttempted.size()) {
			InlineAttempted[InlineAttemptedCount++] = reg_id;
		} else {
			OverflowAttempted.push_back(reg_id);
		}
	}
};

thread_local ActiveBulletDetachFrame * tl_active_bullet_detach = nullptr;

thread_local AbstractClass const * tl_skip_self_detach = nullptr;

} // namespace

MTWorldOpt::ScopedTurnRNG::ScopedTurnRNG(
	Random2Class const * target,
	std::uint32_t frame_seed,
	int frame,
	std::uint64_t object_key) noexcept
	: Previous(tl_turn_rng)
{
	if (target != nullptr) {
		std::uint64_t const mixed = static_cast<std::uint64_t>(frame_seed) ^
			(static_cast<std::uint64_t>(static_cast<std::uint32_t>(frame)) << 32) ^
			SplitMix64_Mix(object_key);
		tl_turn_rng = {target, SplitMix64_Mix(mixed), 0u};
	} else {
		tl_turn_rng = {nullptr, 0ULL, 0u};
	}
}

MTWorldOpt::ScopedTurnRNG::~ScopedTurnRNG() noexcept
{
	tl_turn_rng = Previous;
}

void MTWorldOpt::Configure_From_INI(INIClass const & ini)
{
	bool const enable_idle = ini.Get_Bool("MultiThreading", "EnableIdleSleep", true);
	bool const verify_idle = sleep_check || ini.Get_Bool("MultiThreading", "VerifyIdleSleep", false);
	bool const enable_sight = ini.Get_Bool("MultiThreading", "EnableParallelSight", true);

	bool smooth = ini.Get_Bool("MultiThreading", "SmoothScaleMode", true);
	bool turn_rng = ini.Get_Bool("MultiThreading", "EnableTurnRNG", true);
	bool deep_sleep = ini.Get_Bool("MultiThreading", "EnableDeepIdleSleep", true);
	bool allow_mp = ini.Get_Bool("MultiThreading", "AllowMultiplayerSmoothScale", false);

	Read_Env_Bool("RA2_SMOOTH_SCALE", smooth);
	Read_Env_Bool("RA2_TURN_RNG", turn_rng);
	Read_Env_Bool("RA2_DEEP_IDLE_SLEEP", deep_sleep);
	Read_Env_Bool("RA2_ALLOW_MP_SMOOTH_SCALE", allow_mp);
	bool strict_retail = false;
	if (Read_Env_Bool("RA2_STRICT_RETAIL", strict_retail) && strict_retail) {
		smooth = false;
	}

	std::uint32_t const next_bits =
		(enable_idle ? Cfg_IdleSleep : 0u) |
		(verify_idle ? Cfg_VerifyIdleSleep : 0u) |
		(enable_sight ? Cfg_ParallelSight : 0u) |
		(smooth ? Cfg_SmoothScale : 0u) |
		(turn_rng ? Cfg_TurnRNG : 0u) |
		(deep_sleep ? Cfg_DeepIdleSleep : 0u) |
		(allow_mp ? Cfg_AllowMP : 0u) |
		Cfg_Explicit;
	config_bits.store(next_bits, std::memory_order_release);
}

void MTWorldOpt::Reset_Config_For_Test(void) noexcept
{
	config_bits.store(Default_Config_Bits(sleep_check), std::memory_order_release);
}

void MTWorldOpt::Set_Idle_Sleep_Enabled(bool enabled)
{
	Update_Config_Bits(Cfg_IdleSleep, enabled ? Cfg_IdleSleep : 0u);
}

bool MTWorldOpt::Is_Idle_Sleep_Enabled(void)
{
	return (config_bits.load(std::memory_order_acquire) & Cfg_IdleSleep) != 0u;
}

void MTWorldOpt::Set_Verify_Idle_Sleep(bool verify)
{
	Update_Config_Bits(Cfg_VerifyIdleSleep, verify ? Cfg_VerifyIdleSleep : 0u);
}

bool MTWorldOpt::Is_Verify_Idle_Sleep(void)
{
	return (config_bits.load(std::memory_order_acquire) & Cfg_VerifyIdleSleep) != 0u;
}

void MTWorldOpt::Set_Parallel_Sight_Enabled(bool enabled)
{
	Update_Config_Bits(Cfg_ParallelSight, enabled ? Cfg_ParallelSight : 0u);
}

bool MTWorldOpt::Is_Parallel_Sight_Enabled(void)
{
	return (config_bits.load(std::memory_order_acquire) & Cfg_ParallelSight) != 0u;
}

void MTWorldOpt::Set_Smooth_Scale_Mode(bool enabled)
{
	Update_Config_Bits(Cfg_SmoothScale, (enabled ? Cfg_SmoothScale : 0u) | Cfg_Explicit);
}

bool MTWorldOpt::Is_Smooth_Scale_Mode(void)
{
	return Resolve_Smooth_Config().SmoothScale;
}

void MTWorldOpt::Set_Turn_RNG_Enabled(bool enabled)
{
	Update_Config_Bits(Cfg_TurnRNG, enabled ? Cfg_TurnRNG : 0u);
}

bool MTWorldOpt::Is_Turn_RNG_Enabled(void)
{
	return Resolve_Smooth_Config().TurnRNG;
}

void MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(bool enabled)
{
	Update_Config_Bits(Cfg_DeepIdleSleep, enabled ? Cfg_DeepIdleSleep : 0u);
}

bool MTWorldOpt::Is_Deep_Idle_Sleep_Enabled(void)
{
	return Resolve_Smooth_Config().DeepIdleSleep;
}

void MTWorldOpt::Set_Allow_Multiplayer_Smooth_Scale(bool enabled)
{
	Update_Config_Bits(Cfg_AllowMP, enabled ? Cfg_AllowMP : 0u);
}

bool MTWorldOpt::Is_Allow_Multiplayer_Smooth_Scale(void)
{
	return Resolve_Smooth_Config().AllowMultiplayer;
}

bool MTWorldOpt::Is_Smooth_Scale_Active(void)
{
	EffectiveSmoothConfig const cfg = Resolve_Smooth_Config();
	return cfg.SmoothScale && Session_Allows_Smooth_Scale(cfg.AllowMultiplayer);
}

bool MTWorldOpt::Is_Turn_RNG_Active(void)
{
	EffectiveSmoothConfig const cfg = Resolve_Smooth_Config();
	return cfg.SmoothScale && cfg.TurnRNG && Session_Allows_Smooth_Scale(cfg.AllowMultiplayer);
}

bool MTWorldOpt::Is_Deep_Idle_Sleep_Active(void)
{
	EffectiveSmoothConfig const cfg = Resolve_Smooth_Config();
	return cfg.IdleSleep && cfg.SmoothScale && cfg.TurnRNG && cfg.DeepIdleSleep &&
		Session_Allows_Smooth_Scale(cfg.AllowMultiplayer);
}

std::uint32_t MTWorldOpt::Smooth_Config_Hash(void)
{
	EffectiveSmoothConfig const cfg = Resolve_Smooth_Config();
	if (!cfg.SmoothScale || !Session_Allows_Smooth_Scale(cfg.AllowMultiplayer)) return 0u;
	std::uint32_t hash = 0x811C9DC5u;
	auto mix_byte = [&](std::uint8_t b) {
		hash ^= b;
		hash *= 0x01000193u;
	};
	mix_byte(1u);
	mix_byte(cfg.IdleSleep ? 1u : 0u);
	mix_byte(cfg.TurnRNG ? 1u : 0u);
	mix_byte((cfg.IdleSleep && cfg.TurnRNG && cfg.DeepIdleSleep) ? 1u : 0u);
	return hash == 0u ? 1u : hash;
}

std::uint64_t MTWorldOpt::Make_Peer_Safe_Key(ObjectClass const * obj, int logic_index) noexcept
{
	constexpr std::uint64_t idless_flag = 0x8000000000000000ULL;
	constexpr std::uint64_t hash63_mask = 0x7FFFFFFFFFFFFFFFULL;
	if (!obj) {
		return idless_flag | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(logic_index)) & hash63_mask);
	}
	std::uint32_t const rtti = static_cast<std::uint32_t>(obj->Fetch_RTTI());
	if (obj->ID > 0) {
		return (static_cast<std::uint64_t>(rtti) << 32) | static_cast<std::uint32_t>(obj->ID);
	}
	std::uint64_t const base_desc = Base_Idless_Descriptor63(obj, rtti);
	std::uint32_t dup_ordinal = 0u;
	int const l_idx = (logic_index >= 0 && logic_index < Logic.Count() && Logic[logic_index] == obj)
		? logic_index
		: Logic.ID(const_cast<ObjectClass *>(obj));
	if (l_idx > 0) {
		for (int k = 0; k < l_idx; ++k) {
			ObjectClass const * const other = Logic[k];
			if (other == nullptr || other->ID > 0) continue;
			std::uint32_t const other_rtti = static_cast<std::uint32_t>(other->Fetch_RTTI());
			if (other_rtti == rtti && Base_Idless_Descriptor63(other, other_rtti) == base_desc) {
				++dup_ordinal;
			}
		}
	} else if (l_idx < 0 && rtti == RTTI_LIGHT) {
		BuildingLightClass const * const blight = dynamic_cast<BuildingLightClass const *>(obj);
		int const bl_idx = (blight != nullptr)
			? BuildingLights.ID(const_cast<BuildingLightClass *>(blight))
			: -1;
		for (int k = 0; k < bl_idx; ++k) {
			BuildingLightClass const * const other = BuildingLights[k];
			if (other != nullptr && other->ID <= 0 && Base_Idless_Descriptor63(other, RTTI_LIGHT) == base_desc) {
				++dup_ordinal;
			}
		}
	}
	std::uint64_t const hash63 = (dup_ordinal == 0u)
		? base_desc
		: (SplitMix64_Mix(base_desc ^ (static_cast<std::uint64_t>(dup_ordinal) * 0x9E3779B97F4A7C15ULL)) & hash63_mask);
	return idless_flag | hash63;
}

bool MTWorldOpt::Try_Draw_Turn_RNG(Random2Class const * rng, int & out_value) noexcept
{
	if (tl_turn_rng.Target != rng || rng == nullptr) return false;
	tl_turn_rng.State += 0x9E3779B97F4A7C15ULL;
	std::uint64_t const z = SplitMix64_Mix(tl_turn_rng.State);
	++tl_turn_rng.Draws;
	out_value = static_cast<int>(static_cast<std::uint32_t>(z >> 32));
	return true;
}

std::uint64_t MTWorldOpt::Turn_RNG_State(void) noexcept
{
	return tl_turn_rng.State;
}

std::uint32_t MTWorldOpt::Turn_RNG_Draws(void) noexcept
{
	return tl_turn_rng.Draws;
}

void MTWorldOpt::Reset_Stats(void)
{
	stats = {};
}

MTWorldOpt::Stats MTWorldOpt::Get_Stats(void)
{
	return stats;
}

MTWorldOpt::TickRunConfig MTWorldOpt::Begin_Tick_Config(void) noexcept
{
	EffectiveSmoothConfig const cfg = Resolve_Smooth_Config();
	bool const session_ok = Session_Allows_Smooth_Scale(cfg.AllowMultiplayer);
	bool const turn_rng = Scen != nullptr && cfg.SmoothScale && cfg.TurnRNG && session_ok;
	return {cfg.IdleSleep, cfg.IdleSleep && turn_rng && cfg.DeepIdleSleep,
		Is_Verify_Idle_Sleep(), turn_rng, Terrains.Count() > 0};
}

namespace {

struct SleepPlanEntry {
	enum : std::uint8_t { MustRunAI, PureSleep, FastDeferSleep };

	ObjectClass const * Obj;
	TechnoClass const * WaitTarCom;
	long long WaitMaxR;
	CellClass const * WatchBlockCell;
	ObjectClass const * WatchBlocker;
	AbstractClass const * WatchBlockerNavCom;
	AbstractClass const * SavedNavCom;
	Coord WaitTarPos = COORD_NONE;
	Coord WatchBlockerPos = COORD_NONE;
	Coord SavedPos = COORD_NONE;
	Cell DeferDest = CELL_NONE;
	int SavedStrength;
	int SavedPathDelay;
	std::uint8_t SavedPath0;
	std::uint8_t Kind;
	std::uint8_t DeferAvoidance;
	std::uint8_t WatchBlockFlags;
	bool SavedIsToPathAroundBlockage;
};

struct TickSleepPlan {
	std::vector<SleepPlanEntry> Plans;
	bool Active = false;
	int Shift = 0;
	int PreparedFrame = 0;
	std::uint64_t PreparedGraphStamp = 0;
};

TickSleepPlan plan_state;

bool Can_Idle_Sleep_Internal(ObjectClass const * obj, bool deep_idle_sleep_active, int & out_wake_frame,
	bool allow_parallel, SleepPlanEntry & p)
{
	out_wake_frame = Frame;
	p = {};
	p.Obj = obj;
	if (!obj || Frame == INT_MAX) return false;

	if (obj->Is_Techno()) {
		if (!deep_idle_sleep_active) return false;
		auto const & tech = *static_cast<TechnoClass const *>(obj);
		RTTIType const kind = MTCombat::Native_Kind(tech);
		int wake_frame = INT_MAX;
		bool can_sleep = false;
		bool fast_defer = false;
		int defer_avoidance = 0;
		switch (kind) {
			case RTTI_BUILDING:
				can_sleep = Can_Building_Idle_Sleep(static_cast<BuildingClass const &>(tech), wake_frame,
					allow_parallel, p.WaitTarCom, p.WaitMaxR);
				break;
			case RTTI_UNIT:
				can_sleep = Can_Unit_Idle_Sleep(static_cast<UnitClass const &>(tech), wake_frame,
					fast_defer, p.DeferDest, allow_parallel, p.WaitTarCom, p.WaitMaxR,
					p.WatchBlockCell, p.WatchBlocker, p.WatchBlockFlags, defer_avoidance);
				break;
			case RTTI_INFANTRY:
				can_sleep = Can_Infantry_Idle_Sleep(static_cast<InfantryClass const &>(tech), wake_frame,
					fast_defer, p.DeferDest, allow_parallel, p.WaitTarCom, p.WaitMaxR,
					p.WatchBlockCell, p.WatchBlocker, p.WatchBlockFlags, defer_avoidance);
				break;
			default:
				return false;
		}
		if (!can_sleep) return false;
		if (kind == RTTI_UNIT && p.WaitTarCom) p.WaitTarPos = p.WaitTarCom->Position;
		p.Kind = fast_defer ? SleepPlanEntry::FastDeferSleep : SleepPlanEntry::PureSleep;
		p.DeferAvoidance = static_cast<std::uint8_t>(defer_avoidance);
		out_wake_frame = wake_frame;
		return true;
	}

	if (!Is_Native_Terrain(obj)) return false;
	auto const & terrain = *static_cast<TerrainClass const *>(obj);
	auto const * type = terrain.Class;
	if (!type || !terrain.IsActive || terrain.IsInLimbo || terrain.IsFalling || terrain.IsAnimAttached ||
		terrain.Strength != type->MaxStrength || terrain.CustomSound != -1 || type->AmbientSound != -1 ||
		terrain.Has_Changed()) return false;

	if (terrain.Fetch_Rate() == 0) {
		if (terrain.Is_Animating() || terrain.Fetch_Stage() != 0) return false;
		out_wake_frame = INT_MAX;
	} else {
		// An animated terrain draws RNG at rate zero and can spread tiberium or crumble on expiry.
		if (!type->IsAnimated || terrain.Fetch_Rate() < 0) return false;
		int const remaining = terrain.Timer.Value();
		if (remaining <= 1) return false;
		long long const wake = static_cast<long long>(Frame) + remaining - 1;
		out_wake_frame = terrain.Timer.Is_Active() && wake < INT_MAX ? static_cast<int>(wake) : INT_MAX;
	}
	p.Kind = SleepPlanEntry::PureSleep;
	return true;
}

inline void Commit_Idle_Sleep(ObjectClass * obj, SleepPlanEntry const & p)
{
	if (obj->Is_Techno()) {
		++static_cast<TechnoClass *>(obj)->MissionAccumulateTime;
	}
	if (obj->Is_Foot()) {
		static_cast<FootClass *>(obj)->IsIdle = false;
	}
	if (p.Kind == SleepPlanEntry::FastDeferSleep) {
		MTPathfinder::Commit_Fast_Defer_Waiting_Foot(static_cast<FootClass *>(obj), p.DeferDest, p.DeferAvoidance);
	}
	++stats.Skipped;
	MTStageProf::Add_Counter(MTProfCounter::WorldOptSkipped);
}

void Skip_Or_Verify_Object_AI(ObjectClass * obj, bool verify, SleepPlanEntry const & p)
{
	if (!verify) {
		Commit_Idle_Sleep(obj, p);
		return;
	}
	if (!obj->Is_Techno()) {
		Verify_Object_AI(static_cast<TerrainClass *>(obj));
		return;
	}
	bool const fast_defer = p.Kind == SleepPlanEntry::FastDeferSleep;
	switch (MTCombat::Native_Kind(*static_cast<TechnoClass const *>(obj))) {
		case RTTI_BUILDING:
			Verify_Object_AI(static_cast<BuildingClass *>(obj));
			break;
		case RTTI_UNIT:
			Verify_Object_AI(static_cast<UnitClass *>(obj), fast_defer);
			break;
		case RTTI_INFANTRY:
			Verify_Object_AI(static_cast<InfantryClass *>(obj), fast_defer);
			break;
		default:
			obj->AI();
			break;
	}
}

} // namespace

void MTWorldOpt::Prepare_Tick_Sleep(LogicClass & logic, TickRunConfig const & cfg)
{
	plan_state.Active = false;
	plan_state.Shift = 0;
	if (!cfg.IdleSleepEnabled || cfg.VerifyIdleSleep || !cfg.DeepIdleSleepActive ||
		logic.Count() < 512 || MTRuntime::In_Parallel_Region() || MTRuntime::Worker_Count() <= 1) return;

	plan_state.Plans.resize(logic.Count());
	plan_state.PreparedFrame = Frame;
	plan_state.PreparedGraphStamp = MTPathfinder::Graph_Version_Stamp();
	plan_state.Active = true;
	MTRuntime::Parallel_For(logic.Count(), 256, [&](int begin, int end, int) {
		for (int i = begin; i < end; ++i) {
			ObjectClass const * const obj = logic[i];
			SleepPlanEntry & p = plan_state.Plans[i];
			int wake_frame;
			if (!Can_Idle_Sleep_Internal(obj, cfg.DeepIdleSleepActive, wake_frame, true, p)) continue;

			p.SavedStrength = obj->Strength;
			p.SavedPos = obj->Position;
			if (obj->Is_Foot()) {
				auto const & foot = *static_cast<FootClass const *>(obj);
				p.SavedNavCom = foot.NavCom;
				p.SavedPath0 = static_cast<std::uint8_t>(foot.Path[0]);
				p.SavedPathDelay = foot.PathDelay.Value();
				p.SavedIsToPathAroundBlockage = foot.IsToPathAroundBlockage;
			}
			if (p.WatchBlocker) {
				p.WatchBlockerPos = p.WatchBlocker->Position;
				if (p.WatchBlocker->Is_Foot()) {
					p.WatchBlockerNavCom = static_cast<FootClass const *>(p.WatchBlocker)->NavCom;
				}
			}
		}
	});
}

bool MTWorldOpt::Try_Fast_Skip_Prepared(ObjectClass * obj, int index, TickRunConfig const & cfg)
{
	if (!plan_state.Active || cfg.VerifyIdleSleep || !obj || unsigned(index) >= plan_state.Plans.size()) return false;
	int pos = index + plan_state.Shift;
	if (unsigned(pos) >= plan_state.Plans.size()) return false;
	if (plan_state.PreparedFrame != Frame || plan_state.PreparedGraphStamp != MTPathfinder::Graph_Version_Stamp()) {
		plan_state.Active = false;
		return false;
	}
	if (plan_state.Plans[pos].Obj != obj) {
		// Removals shift later Logic entries left relative to the prepared plans.
		int const last = std::min<int>(static_cast<int>(plan_state.Plans.size()) - 1, pos + 32);
		int probe = pos + 1;
		while (probe <= last && plan_state.Plans[probe].Obj != obj) ++probe;
		if (probe > last) return false;
		plan_state.Shift = probe - index;
		pos = probe;
	}
	SleepPlanEntry const & p = plan_state.Plans[pos];
	if (p.Kind == SleepPlanEntry::MustRunAI) return false;
	if (!obj->IsActive || obj->IsInLimbo || obj->Strength != p.SavedStrength || obj->Position != p.SavedPos) return false;

	if (obj->Is_Techno()) {
		auto const & tech = *static_cast<TechnoClass const *>(obj);
		if (tech.EstimatedHealth != tech.Strength || tech.MissionQueue != MISSION_NONE || tech.TarCom != p.WaitTarCom ||
			tech.Cloak != UNCLOAKED || tech.IsFalling || tech.IsSinking || tech.BeingWarpedOut || tech.WarpingOut ||
			tech.FlashCount != 0 || tech.EMPLockRemaining != 0 || tech.AttachedBomb != nullptr) return false;
		if (p.WaitTarCom) {
			if (!p.WaitTarCom->IsActive || p.WaitTarCom->IsInLimbo ||
				p.WaitTarCom->Cloak != UNCLOAKED || p.WaitTarCom->Disguised) return false;
			// A turret tracks changes in target direction even outside firing range.
			if (obj->Fetch_RTTI() == RTTI_UNIT && p.WaitTarCom->Position != p.WaitTarPos) return false;
			long long const dx = static_cast<long long>(tech.Position.X) - static_cast<long long>(p.WaitTarCom->Position.X);
			long long const dy = static_cast<long long>(tech.Position.Y) - static_cast<long long>(p.WaitTarCom->Position.Y);
			if ((dx < 0 ? -dx : dx) <= p.WaitMaxR && (dy < 0 ? -dy : dy) <= p.WaitMaxR) return false;
		}
		if (obj->Is_Foot()) {
			auto const & foot = *static_cast<FootClass const *>(obj);
			if (foot.NavCom != p.SavedNavCom || static_cast<std::uint8_t>(foot.Path[0]) != p.SavedPath0 ||
				foot.PathDelay.Value() != p.SavedPathDelay ||
				foot.IsToPathAroundBlockage != p.SavedIsToPathAroundBlockage) return false;
			if (p.WatchBlockCell && p.SavedPathDelay >= 1 && foot.IsNewNavCom && obj->Fetch_RTTI() == RTTI_UNIT) return false;
		}
		if (p.WatchBlockCell) {
			if (p.WatchBlockCell->OccupierPtr != p.WatchBlocker || p.WatchBlockCell->Flag.Composite != p.WatchBlockFlags ||
				!p.WatchBlocker->IsActive || p.WatchBlocker->IsInLimbo ||
				p.WatchBlocker->Position != p.WatchBlockerPos) return false;
			if (p.WatchBlocker->Is_Foot() &&
				static_cast<FootClass const *>(p.WatchBlocker)->NavCom != p.WatchBlockerNavCom) return false;
		}
	}
	Commit_Idle_Sleep(obj, p);
	return true;
}

void MTWorldOpt::End_Tick_Sleep(void) noexcept
{
	plan_state.Active = false;
	plan_state.Shift = 0;
}

bool MTWorldOpt::Can_Idle_Sleep(ObjectClass const * obj, int & out_wake_frame)
{
	bool const deep = obj && Frame != INT_MAX && obj->Is_Techno() && Is_Deep_Idle_Sleep_Active();
	SleepPlanEntry p;
	return Can_Idle_Sleep_Internal(obj, deep, out_wake_frame, false, p);
}

void MTWorldOpt::Run_Object_AI(ObjectClass * obj)
{
	if (!Is_Idle_Sleep_Enabled()) {
		obj->AI();
		return;
	}
	bool const deep = obj && Frame != INT_MAX && obj->Is_Techno() && Is_Deep_Idle_Sleep_Active();
	int wake_frame;
	SleepPlanEntry p;
	if (!Can_Idle_Sleep_Internal(obj, deep, wake_frame, false, p)) {
		obj->AI();
		return;
	}
	Skip_Or_Verify_Object_AI(obj, Is_Verify_Idle_Sleep(), p);
}

void MTWorldOpt::Run_Object_AI_In_Tick(ObjectClass * obj, TickRunConfig const & cfg)
{
	if (plan_state.Active || !cfg.IdleSleepEnabled || !obj) {
		if (obj) obj->AI();
		return;
	}
	if (obj->Is_Techno()) {
		if (!cfg.DeepIdleSleepActive) {
			obj->AI();
			return;
		}
		auto const & tech = *static_cast<TechnoClass const *>(obj);
		if (!Has_Idle_Mission(tech) && (tech.CurrentMission != MISSION_HUNT || tech.MissionQueue != MISSION_NONE)) {
			obj->AI();
			return;
		}
	} else if (!cfg.HasTerrains) {
		obj->AI();
		return;
	}
	int wake_frame;
	SleepPlanEntry p;
	if (!Can_Idle_Sleep_Internal(obj, cfg.DeepIdleSleepActive, wake_frame, false, p)) {
		obj->AI();
		return;
	}
	Skip_Or_Verify_Object_AI(obj, cfg.VerifyIdleSleep, p);
}

std::span<MTWorldOpt::SightOffset const> MTWorldOpt::Sight_Offsets(int sight, bool outer_only)
{
	if (sight <= 0) return {};
	static auto const offsets = Build_Sight_Offsets();
	// Each authored ring through ten already satisfies the original integer distance and X bounds.
	if (sight > max_sight) sight = max_sight;
	int const begin = outer_only && sight > 2 ? MapClass::RadiusCount[sight - 3] : 0;
	return {offsets.data() + begin, static_cast<std::size_t>(MapClass::RadiusCount[sight] - begin)};
}

MTWorldOpt::ScopedSkipSelfDetach::ScopedSkipSelfDetach(AbstractClass const * target) noexcept
	: Previous(tl_skip_self_detach)
{
	if (target != nullptr) {
		tl_skip_self_detach = target;
	}
}

MTWorldOpt::ScopedSkipSelfDetach::~ScopedSkipSelfDetach() noexcept
{
	tl_skip_self_detach = Previous;
}

bool MTWorldOpt::Should_Skip_Self_Detach(AbstractClass const * target) noexcept
{
	return target != nullptr && tl_skip_self_detach == target;
}

void MTWorldOpt::Register_Attached_Bullet_Anim(AnimClass * anim)
{
	if (anim == nullptr) return;
	auto & index = Attached_Bullet_Anim_Index();
	std::lock_guard<std::mutex> lock(index.Mutex);
	for (auto const & entry : index.Entries) {
		if (entry.Anim == anim) return;
	}
	index.Entries.push_back({anim, ++index.NextRegId});
}

void MTWorldOpt::Unregister_Attached_Bullet_Anim(AnimClass * anim) noexcept
{
	if (anim == nullptr) return;
	auto & index = Attached_Bullet_Anim_Index();
	std::lock_guard<std::mutex> lock(index.Mutex);
	auto const it = std::find_if(index.Entries.begin(), index.Entries.end(),
		[anim](AttachedBulletAnimEntry const & entry) { return entry.Anim == anim; });
	if (it != index.Entries.end()) {
		index.Entries.erase(it);
	}
}

void MTWorldOpt::Mark_Attached_Bullet_Anims_Dirty(void) noexcept
{
	Attached_Bullet_Anim_Index().Dirty.store(true, std::memory_order_release);
}

// Caller holds exclusive world ownership; the lock synchronizes cross-thread index updates.
void MTWorldOpt::Detach_Attached_Bullet_Anims(BulletClass const * bullet, bool all)
{
	if (bullet == nullptr) return;
	auto & index = Attached_Bullet_Anim_Index();

	ActiveBulletDetachFrame * active_frame = nullptr;
	for (ActiveBulletDetachFrame * cur = tl_active_bullet_detach; cur != nullptr; cur = cur->Parent) {
		if (cur->Bullet == bullet) {
			active_frame = cur;
			break;
		}
	}

	ActiveBulletDetachFrame local_frame;
	bool const is_outermost = (active_frame == nullptr);
	if (is_outermost) {
		std::lock_guard<std::mutex> lock(index.Mutex);
		if (index.Dirty.exchange(false, std::memory_order_acq_rel)) {
			Rebuild_Dirty_Attached_Bullet_Anims_Locked(index);
		}
		local_frame.Bullet = bullet;
		local_frame.InitialMaxRegId = index.NextRegId;
		local_frame.FinalCleanup = all;
		local_frame.Parent = tl_active_bullet_detach;
		tl_active_bullet_detach = &local_frame;
		active_frame = &local_frame;
	} else if (all) {
		active_frame->FinalCleanup = true;
	}

	struct PopActiveFrameScope {
		bool Active;
		ActiveBulletDetachFrame * Parent;
		~PopActiveFrameScope() noexcept
		{
			if (Active) tl_active_bullet_detach = Parent;
		}
	} const pop_scope{is_outermost, local_frame.Parent};

	constexpr std::size_t max_reentrant_spawns = 4096;
	for (;;) {
		AnimClass * match = nullptr;
		std::uint64_t match_reg_id = 0;
		{
			std::lock_guard<std::mutex> lock(index.Mutex);
			if (index.Dirty.exchange(false, std::memory_order_acq_rel)) {
				Rebuild_Dirty_Attached_Bullet_Anims_Locked(index);
			}
			for (auto const & entry : index.Entries) {
				if (entry.Anim == nullptr || entry.Anim->AttachedBullet != bullet) continue;
				if (active_frame->Was_Attempted(entry.RegId)) continue;
				if (entry.RegId > active_frame->InitialMaxRegId &&
					active_frame->ReentrantSpawns >= max_reentrant_spawns) {
					continue;
				}
				match = entry.Anim;
				match_reg_id = entry.RegId;
				break;
			}
		}
		if (match == nullptr) break;
		active_frame->Mark_Attempted(match_reg_id);
		if (match_reg_id > active_frame->InitialMaxRegId) {
			++active_frame->ReentrantSpawns;
		}
		// Release the index lock before Detach() calls back into Register/Unregister.
		if (match->AttachedBullet == bullet) {
			match->Detach(bullet, all);
		}
	}

	if (is_outermost && active_frame->FinalCleanup) {
		std::lock_guard<std::mutex> lock(index.Mutex);
		if (index.Dirty.exchange(false, std::memory_order_acq_rel)) {
			Rebuild_Dirty_Attached_Bullet_Anims_Locked(index);
		}
		index.Entries.erase(
			std::remove_if(index.Entries.begin(), index.Entries.end(),
				[bullet](AttachedBulletAnimEntry const & entry) {
					if (entry.Anim != nullptr && entry.Anim->AttachedBullet == bullet) {
						entry.Anim->AttachedBullet = nullptr;
						return true;
					}
					return false;
				}),
			index.Entries.end());
	}
}

#endif
