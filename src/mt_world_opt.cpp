// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_world_opt.h"
#include "anim.h"
#include "bullet.h"
#include "globals.h"
#include "ini.h"
#include "map.h"
#include "scenario.h"
#include "terrain.h"

#include <shellapi.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cstring>
#include <cwchar>
#include <typeinfo>
#include <vector>

namespace Unsorted { extern Cell CellSpreadTable[]; }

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
std::atomic<bool> idle_sleep{true};
std::atomic<bool> verify_idle_sleep{sleep_check};
std::atomic<bool> parallel_sight{true};
MTWorldOpt::Stats stats{};

bool Is_Native_Terrain(ObjectClass const * obj)
{
	// Cache only the native MSVC vtable. Subclasses can override AI with the same game RTTI.
	static void const * native_vtable = nullptr;
	void const * vtable;
	std::memcpy(&vtable, obj, sizeof(vtable));
	if (native_vtable) return vtable == native_vtable;
	if (&typeid(*obj) != &typeid(TerrainClass)) return false;
	native_vtable = vtable;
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

// The whitelist admits only exact TerrainClass objects. Include their base and stage state in the shadow.
void Verify_Terrain_AI(TerrainClass * terrain)
{
	if (!Scen) {
		terrain->AI();
		return;
	}
	std::array<unsigned char, sizeof(TerrainClass)> object;
	std::array<unsigned char, sizeof(Random2Class)> rng;
	std::memcpy(object.data(), terrain, object.size());
	std::memcpy(rng.data(), &Scen->RandomNumber, rng.size());
	terrain->AI();
	if (std::memcmp(object.data(), terrain, object.size()) == 0 &&
		std::memcmp(rng.data(), &Scen->RandomNumber, rng.size()) == 0) {
		++stats.VerifiedSkips;
	} else {
		++stats.VerificationFailures;
	}
}

}

void MTWorldOpt::Configure_From_INI(INIClass const & ini)
{
	Set_Idle_Sleep_Enabled(ini.Get_Bool("MultiThreading", "EnableIdleSleep", true));
	Set_Verify_Idle_Sleep(sleep_check || ini.Get_Bool("MultiThreading", "VerifyIdleSleep", false));
	Set_Parallel_Sight_Enabled(ini.Get_Bool("MultiThreading", "EnableParallelSight", true));
}

void MTWorldOpt::Set_Idle_Sleep_Enabled(bool enabled) { idle_sleep.store(enabled, std::memory_order_relaxed); }
bool MTWorldOpt::Is_Idle_Sleep_Enabled(void) { return idle_sleep.load(std::memory_order_relaxed); }
void MTWorldOpt::Set_Verify_Idle_Sleep(bool verify) { verify_idle_sleep.store(verify, std::memory_order_relaxed); }
bool MTWorldOpt::Is_Verify_Idle_Sleep(void) { return verify_idle_sleep.load(std::memory_order_relaxed); }
void MTWorldOpt::Set_Parallel_Sight_Enabled(bool enabled) { parallel_sight.store(enabled, std::memory_order_relaxed); }
bool MTWorldOpt::Is_Parallel_Sight_Enabled(void) { return parallel_sight.load(std::memory_order_relaxed); }

void MTWorldOpt::Reset_Stats(void)
{
	stats = {};
}

MTWorldOpt::Stats MTWorldOpt::Get_Stats(void)
{
	return stats;
}

bool MTWorldOpt::Can_Idle_Sleep(ObjectClass const * obj, int & out_wake_frame)
{
	out_wake_frame = Frame;
	if (!obj || obj->Is_Techno() || !Is_Native_Terrain(obj)) return false;
	auto const & terrain = *static_cast<TerrainClass const *>(obj);
	auto const * type = terrain.Class;
	if (!type || !terrain.IsActive || terrain.IsInLimbo || terrain.IsFalling || terrain.IsAnimAttached ||
		terrain.Strength != type->MaxStrength || terrain.CustomSound != -1 || type->AmbientSound != -1 ||
		terrain.Has_Changed() || Frame == INT_MAX) return false;

	if (terrain.Fetch_Rate() == 0) {
		if (terrain.Is_Animating() || terrain.Fetch_Stage() != 0) return false;
		out_wake_frame = INT_MAX;
		return true;
	}

	// An animated terrain draws RNG at rate zero and can spread tiberium or crumble on expiry.
	if (!type->IsAnimated || terrain.Fetch_Rate() < 0) return false;
	int const remaining = terrain.Timer.Value();
	if (remaining <= 1) return false;
	long long const wake = static_cast<long long>(Frame) + remaining - 1;
	out_wake_frame = terrain.Timer.Is_Active() && wake < INT_MAX ? static_cast<int>(wake) : INT_MAX;
	return true;
}

void MTWorldOpt::Run_Object_AI(ObjectClass * obj)
{
	int wake_frame;
	if (!Is_Idle_Sleep_Enabled() || !Can_Idle_Sleep(obj, wake_frame)) {
		obj->AI();
	} else if (Is_Verify_Idle_Sleep()) {
		Verify_Terrain_AI(static_cast<TerrainClass *>(obj));
	} else {
		++stats.Skipped;
	}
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

namespace {

thread_local AbstractClass const * tl_skip_self_detach = nullptr;
thread_local std::vector<AnimClass *> tl_attached_bullet_anims;
thread_local bool tl_attached_bullet_anims_dirty = false;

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
	if (std::find(tl_attached_bullet_anims.begin(), tl_attached_bullet_anims.end(), anim) == tl_attached_bullet_anims.end()) {
		tl_attached_bullet_anims.push_back(anim);
	}
}

void MTWorldOpt::Unregister_Attached_Bullet_Anim(AnimClass * anim) noexcept
{
	if (anim == nullptr || tl_attached_bullet_anims.empty()) return;
	auto it = std::find(tl_attached_bullet_anims.begin(), tl_attached_bullet_anims.end(), anim);
	if (it != tl_attached_bullet_anims.end()) {
		tl_attached_bullet_anims.erase(it);
	}
}

void MTWorldOpt::Mark_Attached_Bullet_Anims_Dirty(void) noexcept
{
	tl_attached_bullet_anims_dirty = true;
}

void MTWorldOpt::Detach_Attached_Bullet_Anims(BulletClass const * bullet, bool all)
{
	if (bullet == nullptr) return;
	if (tl_attached_bullet_anims_dirty) {
		tl_attached_bullet_anims_dirty = false;
		tl_attached_bullet_anims.clear();
		for (int i = 0; i < Anims.Count(); ++i) {
			AnimClass * anim = Anims[i];
			if (anim != nullptr && anim->AttachedBullet != nullptr) {
				tl_attached_bullet_anims.push_back(anim);
			}
		}
	}
	if (tl_attached_bullet_anims.empty()) return;
	for (std::size_t i = 0; i < tl_attached_bullet_anims.size();) {
		AnimClass * anim = tl_attached_bullet_anims[i];
		if (anim->AttachedBullet == bullet) {
			anim->Detach(bullet, all);
		} else {
			++i;
		}
	}
}

#endif
