// SPDX-License-Identifier: MIT

#include "always.h"
#include "mt_world_opt.h"
#include "mt_combat.h"
#include "mt_runtime.h"
#include "_astar.h"
#include "_logic.h"
#include "_map.h"
#include "_rect.h"
#include "_rules.h"
#include "_tactica.h"
#include "astar.h"
#include "cell.h"
#include "aircraft.h"
#include "alphashp.h"
#include "anim.h"
#include "animtype.h"
#include "blight.h"
#include "bsurface.h"
#include "building.h"
#include "builtype.h"
#include "bullet.h"
#include "bullettype.h"
#include "ccrand.h"
#include "drive.h"
#include "dsurface.h"
#include "globals.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "infatype.h"
#include "ini.h"
#include "inline.h"
#include "layer.h"
#include "logic.h"
#include "overlay.h"
#include "particle.h"
#include "partsys.h"
#include "psystype.h"
#include "radsite.h"
#include "rules.h"
#include "scenario.h"
#include "scheme.h"
#include "session.h"
#include "smudge.h"
#include "tactical.h"

extern int Session_WindowInputReplayMode;
#include "terrain.h"
#include "tracker.h"
#include "unit.h"
#include "unittype.h"
#include "vanim.h"
#include "walk.h"
#include "warhead.h"
#include "weapon.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>
#include <string_view>
#include <thread>
#include <vector>

namespace Unsorted { extern Cell CellSpreadTable[]; }
extern unsigned long COMRefCount;
void Get_Sight_Dispatches_For_Test(unsigned & reveal, unsigned & shadow);

namespace {

// The fixture starts at the dirty redraw phase normally entered by GScreenClass::Render.
struct RedrawPhase {
	friend GScreenRedrawFlags GScreenClass::* Phase_Field(RedrawPhase);
};
template<GScreenRedrawFlags GScreenClass::* Field> struct AccessRedrawPhase {
	friend GScreenRedrawFlags GScreenClass::* Phase_Field(RedrawPhase) { return Field; }
};
template struct AccessRedrawPhase<&GScreenClass::DrawFlags>;

struct PsysParticlesTag {
	friend DynamicVectorClass<ParticleClass *> ParticleSystemClass::* Psys_Particles_Field(PsysParticlesTag);
};
template<DynamicVectorClass<ParticleClass *> ParticleSystemClass::* Field> struct AccessPsysParticles {
	friend DynamicVectorClass<ParticleClass *> ParticleSystemClass::* Psys_Particles_Field(PsysParticlesTag) { return Field; }
};
template struct AccessPsysParticles<&ParticleSystemClass::SystemParticles>;

struct PsysSourceTag {
	friend AbstractClass * ParticleSystemClass::* Psys_Source_Field(PsysSourceTag);
};
template<AbstractClass * ParticleSystemClass::* Field> struct AccessPsysSource {
	friend AbstractClass * ParticleSystemClass::* Psys_Source_Field(PsysSourceTag) { return Field; }
};
template struct AccessPsysSource<&ParticleSystemClass::Source>;

struct PsysTargetTag {
	friend AbstractClass * ParticleSystemClass::* Psys_Target_Field(PsysTargetTag);
};
template<AbstractClass * ParticleSystemClass::* Field> struct AccessPsysTarget {
	friend AbstractClass * ParticleSystemClass::* Psys_Target_Field(PsysTargetTag) { return Field; }
};
template struct AccessPsysTarget<&ParticleSystemClass::Target>;

struct BulletPaybackTag {
	friend TechnoClass * BulletClass::* Bullet_Payback_Field(BulletPaybackTag);
};
template<TechnoClass * BulletClass::* Field> struct AccessBulletPayback {
	friend TechnoClass * BulletClass::* Bullet_Payback_Field(BulletPaybackTag) { return Field; }
};
template struct AccessBulletPayback<&BulletClass::Payback>;

struct BulletBrightTag {
	friend bool BulletClass::* Bullet_Bright_Field(BulletBrightTag);
};
template<bool BulletClass::* Field> struct AccessBulletBright {
	friend bool BulletClass::* Bullet_Bright_Field(BulletBrightTag) { return Field; }
};
template struct AccessBulletBright<&BulletClass::IsBright>;

template<class T> struct TestObject {
	alignas(T) unsigned char Storage[sizeof(T)]{};
	T * Value = ::new (Storage) T(NoInitClass{});
};

struct RandomState : Random2Class {
	static bool Equal(Random2Class const & a, Random2Class const & b)
	{
		auto table = &RandomState::Table;
		return a.unknown_00 == b.unknown_00 &&
			a.*(&RandomState::Index1) == b.*(&RandomState::Index1) &&
			a.*(&RandomState::Index2) == b.*(&RandomState::Index2) &&
			std::equal(std::begin(a.*table), std::end(a.*table), std::begin(b.*table));
	}
};

struct UpdatingTerrain final : TerrainClass {
	using TerrainClass::TerrainClass;
	void AI() override { --Strength; }
};

bool Check_Settings(bool sleep_check)
{
	// Unconfigured CTest defaults must stay strict-retail (SmoothScaleMode=false).
	MTWorldOpt::Reset_Config_For_Test();
	if (MTWorldOpt::Is_Smooth_Scale_Mode() || MTWorldOpt::Is_Smooth_Scale_Active() ||
		MTWorldOpt::Is_Turn_RNG_Active() || MTWorldOpt::Is_Deep_Idle_Sleep_Active() ||
		MTWorldOpt::Smooth_Config_Hash() != 0u) {
		return false;
	}

	INIClass ini;
	ini.Put_Bool("MultiThreading", "EnableIdleSleep", false);
	ini.Put_Bool("MultiThreading", "VerifyIdleSleep", true);
	ini.Put_Bool("MultiThreading", "EnableParallelSight", false);
	ini.Put_Bool("MultiThreading", "SmoothScaleMode", false);
	ini.Put_Bool("MultiThreading", "EnableTurnRNG", false);
	ini.Put_Bool("MultiThreading", "EnableDeepIdleSleep", false);
	ini.Put_Bool("MultiThreading", "AllowMultiplayerSmoothScale", true);
	MTWorldOpt::Configure_From_INI(ini);
	if (MTWorldOpt::Is_Idle_Sleep_Enabled() || !MTWorldOpt::Is_Verify_Idle_Sleep() ||
		MTWorldOpt::Is_Parallel_Sight_Enabled() || MTWorldOpt::Is_Smooth_Scale_Mode() ||
		MTWorldOpt::Is_Turn_RNG_Enabled() || MTWorldOpt::Is_Deep_Idle_Sleep_Enabled() ||
		!MTWorldOpt::Is_Allow_Multiplayer_Smooth_Scale() || MTWorldOpt::Is_Smooth_Scale_Active()) {
		return false;
	}

	INIClass defaults;
	MTWorldOpt::Configure_From_INI(defaults);
	bool const defaults_ok = MTWorldOpt::Is_Idle_Sleep_Enabled() &&
		MTWorldOpt::Is_Verify_Idle_Sleep() == sleep_check &&
		MTWorldOpt::Is_Parallel_Sight_Enabled() &&
		MTWorldOpt::Is_Smooth_Scale_Mode() &&
		MTWorldOpt::Is_Turn_RNG_Enabled() &&
		MTWorldOpt::Is_Deep_Idle_Sleep_Enabled() &&
		!MTWorldOpt::Is_Allow_Multiplayer_Smooth_Scale() &&
		MTWorldOpt::Is_Smooth_Scale_Active() &&
		MTWorldOpt::Is_Turn_RNG_Active() &&
		MTWorldOpt::Is_Deep_Idle_Sleep_Active() &&
		MTWorldOpt::Smooth_Config_Hash() != 0u;
	if (!defaults_ok) return false;

	// EnableDeepIdleSleep requires EnableTurnRNG; Smooth_Config_Hash distinguishes tuples.
	std::uint32_t const hash_all = MTWorldOpt::Smooth_Config_Hash();
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(false);
	std::uint32_t const hash_no_deep = MTWorldOpt::Smooth_Config_Hash();
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(true);
	MTWorldOpt::Set_Turn_RNG_Enabled(false);
	std::uint32_t const hash_no_rng = MTWorldOpt::Smooth_Config_Hash();
	if (MTWorldOpt::Is_Turn_RNG_Active() || MTWorldOpt::Is_Deep_Idle_Sleep_Active() ||
		hash_all == hash_no_deep || hash_all == hash_no_rng || hash_no_deep == hash_no_rng) {
		return false;
	}
	MTWorldOpt::Set_Turn_RNG_Enabled(true);

	// Session safety gates: replay/recording and multiplayer without opt-in auto-disable SmoothScale.
	Session.Play = true;
	bool const gated_play = !MTWorldOpt::Is_Smooth_Scale_Active() && MTWorldOpt::Smooth_Config_Hash() == 0u;
	Session.Play = false;
	Session.Record = true;
	bool const gated_rec = !MTWorldOpt::Is_Smooth_Scale_Active();
	Session.Record = false;
	Session_WindowInputReplayMode = 1;
	bool const gated_ipb = !MTWorldOpt::Is_Smooth_Scale_Active() && MTWorldOpt::Smooth_Config_Hash() == 0u;
	Session_WindowInputReplayMode = 0;
	Session.Type = GAME_SKIRMISH;
	bool const skirmish_ok = MTWorldOpt::Is_Smooth_Scale_Active();
	Session.Type = GAME_INTERNET;
	bool const mp_gated = !MTWorldOpt::Is_Smooth_Scale_Active();
	MTWorldOpt::Set_Allow_Multiplayer_Smooth_Scale(true);
	bool const mp_opted_in = MTWorldOpt::Is_Smooth_Scale_Active();
	MTWorldOpt::Set_Allow_Multiplayer_Smooth_Scale(false);
	Session.Type = GAME_NORMAL;
	if (!gated_play || !gated_rec || !gated_ipb || !skirmish_ok || !mp_gated || !mp_opted_in) return false;

	// Environment variable overrides and master RA2_STRICT_RETAIL=1 precedence.
	_putenv_s("RA2_SMOOTH_SCALE", "1");
	_putenv_s("RA2_TURN_RNG", "0");
	_putenv_s("RA2_DEEP_IDLE_SLEEP", "1");
	_putenv_s("RA2_ALLOW_MP_SMOOTH_SCALE", "yes");
	MTWorldOpt::Configure_From_INI(defaults);
	bool const env_ok = MTWorldOpt::Is_Smooth_Scale_Active() &&
		!MTWorldOpt::Is_Turn_RNG_Active() &&
		!MTWorldOpt::Is_Deep_Idle_Sleep_Active() &&
		MTWorldOpt::Is_Allow_Multiplayer_Smooth_Scale();

	_putenv_s("RA2_STRICT_RETAIL", "1");
	MTWorldOpt::Configure_From_INI(defaults);
	bool const strict_ini_ok = !MTWorldOpt::Is_Smooth_Scale_Mode() && !MTWorldOpt::Is_Smooth_Scale_Active();

	// Master RA2_STRICT_RETAIL=1 overrides explicit Set_Smooth_Scale_Mode(true) until cleared.
	MTWorldOpt::Set_Smooth_Scale_Mode(true);
	MTWorldOpt::Set_Turn_RNG_Enabled(true);
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(true);
	bool const strict_override_ok = !MTWorldOpt::Is_Smooth_Scale_Mode() &&
		!MTWorldOpt::Is_Smooth_Scale_Active() &&
		!MTWorldOpt::Is_Turn_RNG_Active() &&
		!MTWorldOpt::Is_Deep_Idle_Sleep_Active() &&
		MTWorldOpt::Smooth_Config_Hash() == 0u;
	_putenv_s("RA2_STRICT_RETAIL", "");
	bool const strict_cleared_ok = MTWorldOpt::Is_Smooth_Scale_Mode() && MTWorldOpt::Is_Smooth_Scale_Active();

	// Two-peer multiplayer Smooth_Config_Hash handshake match vs mismatch detection.
	_putenv_s("RA2_SMOOTH_SCALE", "");
	_putenv_s("RA2_TURN_RNG", "");
	_putenv_s("RA2_DEEP_IDLE_SLEEP", "");
	_putenv_s("RA2_ALLOW_MP_SMOOTH_SCALE", "");
	Session.Type = GAME_INTERNET;
	constexpr std::uint32_t base_mp_crc = 0xA5C3F129u;
	MTWorldOpt::Set_Smooth_Scale_Mode(true);
	MTWorldOpt::Set_Turn_RNG_Enabled(true);
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(true);
	MTWorldOpt::Set_Allow_Multiplayer_Smooth_Scale(true);
	std::uint32_t const peer_a_crc = base_mp_crc ^ MTWorldOpt::Smooth_Config_Hash();
	std::uint32_t const peer_b_same_crc = base_mp_crc ^ MTWorldOpt::Smooth_Config_Hash();
	MTWorldOpt::Set_Smooth_Scale_Mode(false);
	std::uint32_t const peer_b_smooth_off_crc = base_mp_crc ^ MTWorldOpt::Smooth_Config_Hash();
	MTWorldOpt::Set_Smooth_Scale_Mode(true);
	MTWorldOpt::Set_Allow_Multiplayer_Smooth_Scale(false);
	std::uint32_t const peer_b_mp_disallowed_crc = base_mp_crc ^ MTWorldOpt::Smooth_Config_Hash();
	MTWorldOpt::Set_Allow_Multiplayer_Smooth_Scale(true);
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(false);
	std::uint32_t const peer_b_no_deep_crc = base_mp_crc ^ MTWorldOpt::Smooth_Config_Hash();
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(true);
	MTWorldOpt::Set_Turn_RNG_Enabled(false);
	std::uint32_t const peer_b_no_rng_crc = base_mp_crc ^ MTWorldOpt::Smooth_Config_Hash();

	// Two independently configured INI peers differing only in EnableIdleSleep must produce distinct hashes.
	INIClass ini_peer_idle_on, ini_peer_idle_off;
	for (INIClass * peer_ini : {&ini_peer_idle_on, &ini_peer_idle_off}) {
		peer_ini->Put_Bool("MultiThreading", "SmoothScaleMode", true);
		peer_ini->Put_Bool("MultiThreading", "EnableTurnRNG", true);
		peer_ini->Put_Bool("MultiThreading", "EnableDeepIdleSleep", true);
		peer_ini->Put_Bool("MultiThreading", "AllowMultiplayerSmoothScale", true);
	}
	ini_peer_idle_on.Put_Bool("MultiThreading", "EnableIdleSleep", true);
	ini_peer_idle_off.Put_Bool("MultiThreading", "EnableIdleSleep", false);
	MTWorldOpt::Configure_From_INI(ini_peer_idle_on);
	bool const peer_on_deep = MTWorldOpt::Is_Deep_Idle_Sleep_Active();
	std::uint32_t const peer_idle_on_crc = base_mp_crc ^ MTWorldOpt::Smooth_Config_Hash();
	MTWorldOpt::Configure_From_INI(ini_peer_idle_off);
	bool const peer_off_deep = MTWorldOpt::Is_Deep_Idle_Sleep_Active();
	std::uint32_t const peer_idle_off_crc = base_mp_crc ^ MTWorldOpt::Smooth_Config_Hash();

	Session.Type = GAME_NORMAL;
	bool const mp_handshake_ok =
		peer_on_deep && !peer_off_deep &&
		peer_a_crc != base_mp_crc &&
		peer_a_crc == peer_b_same_crc &&
		peer_a_crc != peer_b_smooth_off_crc &&
		peer_a_crc != peer_b_mp_disallowed_crc &&
		peer_a_crc != peer_b_no_deep_crc &&
		peer_a_crc != peer_b_no_rng_crc &&
		peer_b_no_deep_crc != peer_b_no_rng_crc &&
		peer_idle_on_crc == peer_a_crc &&
		peer_idle_off_crc != base_mp_crc &&
		peer_idle_on_crc != peer_idle_off_crc;

	// Lazy env bootstrap when neither Configure_From_INI nor Set_Smooth_Scale_Mode was called.
	MTWorldOpt::Reset_Config_For_Test();
	_putenv_s("RA2_STRICT_RETAIL", "");
	_putenv_s("RA2_TURN_RNG", "");
	_putenv_s("RA2_DEEP_IDLE_SLEEP", "");
	_putenv_s("RA2_ALLOW_MP_SMOOTH_SCALE", "");
	_putenv_s("RA2_SMOOTH_SCALE", "1");
	bool const lazy_on = MTWorldOpt::Is_Smooth_Scale_Active() &&
		MTWorldOpt::Is_Turn_RNG_Active() &&
		MTWorldOpt::Is_Deep_Idle_Sleep_Active();
	_putenv_s("RA2_STRICT_RETAIL", "true");
	bool const lazy_strict = !MTWorldOpt::Is_Smooth_Scale_Active();

	_putenv_s("RA2_SMOOTH_SCALE", "");
	_putenv_s("RA2_STRICT_RETAIL", "");
	MTWorldOpt::Reset_Config_For_Test();
	return env_ok && strict_ini_ok && strict_override_ok && strict_cleared_ok &&
		mp_handshake_ok && lazy_on && lazy_strict;
}

bool Check_Terrain(bool verify)
{
	TestObject<TerrainTypeClass> type;
	TestObject<TerrainClass> expected, actual;
	TestObject<UpdatingTerrain> derived;
	type.Value->AmbientSound = -1;
	type.Value->MaxStrength = 100;
	type.Value->AnimationRate = 6;
	type.Value->AnimationProbability = 1.0f;
	for (TerrainClass * object : {expected.Value, actual.Value, static_cast<TerrainClass *>(derived.Value)}) {
		object->Class = type.Value;
		object->AbstractFlags = 2;
		object->IsActive = object->IsDown = true;
		object->CustomSound = -1;
		object->Strength = object->EstimatedHealth = type.Value->MaxStrength;
		object->Position = Coord(7654, 9087, 0);
		object->Set_Rate(0);
		object->Set_Step(1);
	}
	Random2Class expected_rng(2781), actual_rng = expected_rng;
	if (!RandomState::Equal(actual_rng, expected_rng)) {
		std::fprintf(stderr, "initial RNGs differ\n");
		return false;
	}
	MTWorldOpt::Set_Verify_Idle_Sleep(verify);
	MTWorldOpt::Reset_Stats();
	for (Frame = 0; Frame <= 60; ++Frame) {
		if (Frame == 20) type.Value->IsAnimated = true;
		if (Frame == 36) {
			type.Value->IsAnimated = false;
			for (auto * object : {actual.Value, expected.Value}) {
				object->Set_Stage(0);
				object->Set_Rate(0);
			}
		}
		if (Frame == 45) actual.Value->Strength = expected.Value->Strength = 99;
		if (Frame == 53) actual.Value->Strength = expected.Value->Strength = 100;
		int wake_frame;
		bool const eligible = MTWorldOpt::Can_Idle_Sleep(actual.Value, wake_frame);
		if (Frame == 1 && (!eligible || wake_frame <= Frame)) return false;
		if (Frame == 21 && (!eligible || wake_frame != 25)) return false;
		if ((Frame == 20 || Frame == 25 || Frame == 26 || Frame == 27 || Frame == 45) && eligible) return false;

		Scen->RandomNumber = expected_rng;
		expected.Value->AI();
		expected_rng = Scen->RandomNumber;
		Scen->RandomNumber = actual_rng;
		auto const previous = MTWorldOpt::Get_Stats();
		MTWorldOpt::Run_Object_AI(actual.Value);
		auto const current = MTWorldOpt::Get_Stats();
		if (eligible) {
			if (verify && current.VerifiedSkips != previous.VerifiedSkips + 1) return false;
			if (!verify && current.Skipped != previous.Skipped + 1) return false;
		} else if (current.VerifiedSkips != previous.VerifiedSkips || current.Skipped != previous.Skipped) {
			return false;
		}
		actual_rng = Scen->RandomNumber;
		if (std::memcmp(static_cast<ObjectClass *>(actual.Value), static_cast<ObjectClass *>(expected.Value), sizeof(ObjectClass)) != 0 ||
			actual.Value->Fetch_Stage() != expected.Value->Fetch_Stage() || actual.Value->Fetch_Rate() != expected.Value->Fetch_Rate() ||
			actual.Value->Fetch_Step() != expected.Value->Fetch_Step() || actual.Value->Has_Changed() != expected.Value->Has_Changed() ||
			actual.Value->Timer.Value() != expected.Value->Timer.Value() || actual.Value->Timer.Is_Active() != expected.Value->Timer.Is_Active() ||
			!RandomState::Equal(actual_rng, expected_rng)) {
			std::fprintf(stderr, "terrain or scenario RNG diverged on frame %d, verify=%d\n", Frame, verify);
			return false;
		}
	}
	int wake_frame = 0;
	if (!MTWorldOpt::Can_Idle_Sleep(actual.Value, wake_frame) || derived.Value->Fetch_RTTI() != RTTI_TERRAIN ||
		MTWorldOpt::Can_Idle_Sleep(derived.Value, wake_frame)) return false;
	auto const before_override = MTWorldOpt::Get_Stats();
	MTWorldOpt::Run_Object_AI(derived.Value);
	auto const after_override = MTWorldOpt::Get_Stats();
	if (derived.Value->Strength != type.Value->MaxStrength - 1 || after_override.Skipped != before_override.Skipped ||
		after_override.VerifiedSkips != before_override.VerifiedSkips || after_override.VerificationFailures != before_override.VerificationFailures) return false;
	actual.Value->IsFalling = true;
	if (MTWorldOpt::Can_Idle_Sleep(actual.Value, wake_frame)) return false;
	actual.Value->IsFalling = false;
	actual.Value->CustomSound = 0;
	if (MTWorldOpt::Can_Idle_Sleep(actual.Value, wake_frame)) return false;
	auto const totals = MTWorldOpt::Get_Stats();
	std::printf("61 terrain ticks, verify=%d: skipped=%llu verified=%llu failures=%llu\n",
		verify, totals.Skipped, totals.VerifiedSkips, totals.VerificationFailures);
	return totals.VerificationFailures == 0 && (verify ? totals.VerifiedSkips > 0 : totals.Skipped > 0);
}

struct OriginalOffsets : MapClass { using MapClass::OcclusionOffset; };

Coord Project(Coord c)
{
	int const offset = (Tactical::Z_Lepton_To_Pixel(c.Z) / -30) * CELL_LEPTON;
	return Coord(c.X + offset, c.Y + offset, c.Z);
}

enum class Reveal { Sight, Unshroud, AddCounter, RemoveCounter, Unfog };

void Original_Reveal(Coord origin, int radius, bool incremental, bool byheight, Reveal mode)
{
	Coord const projected = Project(origin);
	Cell const center = projected.As_Cell();
	if (!Map.In_Radar(center) || radius == 0) return;
	radius = std::min(radius, 10);
	bool const first_pass = mode == Reveal::Sight || mode == Reveal::Unshroud;
	int const begin = incremental && !Rule->IsRevealByHeight && radius > 2 ? MapClass::RadiusCount[radius - 3] : 0;
	Cell const height_delta = center - origin.As_Cell() - Cell(2, 2);
	for (int i = begin; i < MapClass::RadiusCount[radius]; ++i) {
		Cell const candidate = center + Unsorted::CellSpreadTable[i];
		if (!Map.In_Radar(candidate) || std::abs(candidate.X - center.X) > radius || Distance(candidate, center) > radius) continue;
		auto & c = Map[candidate];
		if (byheight && Rule->IsRevealByHeight &&
			Map[OriginalOffsets::OcclusionOffset[i] + (candidate - height_delta)].Height > origin.Z / LEVEL_LEPTON_H + 3) continue;
		c.IsToFog = false;
		if (mode == Reveal::Unfog) {
			if (c.IsMapped && (!c.IsFogMapped || !c.IsFogVisible)) Map.Fog_Map_Cell(candidate, PlayerPtr);
		} else if (!first_pass) {
			Map.RevealFogShroud(candidate, PlayerPtr, mode == Reveal::AddCounter);
		} else if (!c.IsMapped || !c.IsVisible || !c.IsFogMapped || !c.IsFogVisible) {
			if (mode == Reveal::Sight) Map.RevealFogShroud(candidate, PlayerPtr, false);
			else c.Unshroud();
		}
	}
	if (!first_pass) return;
	Cell const shadow_center = Project(projected).As_Cell();
	for (int i = 0; i < MapClass::RadiusCount[std::min(radius + 3, 11)]; ++i) {
		Cell const cell = shadow_center + Unsorted::CellSpreadTable[i];
		auto & c = Map[cell];
		char const shadow = TacticalMap->Cell_Shadow(cell, false);
		if (c.ShadowFrame != shadow) {
			c.ShadowFrame = shadow;
			c.VisibilityChanged = true;
			TacticalMap->Flag_Cell(c);
		}
	}
}

struct Plane {
	int X, Y, Height, Counter, Gaps, Shadow, Fog, LastRedraw;
	bool Mapped, Visible, FogMapped, FogVisible, ToFog, ToShroud, Changed;
	bool operator==(Plane const &) const = default;
	explicit Plane(CellClass const & c) : X(c.CellID.X), Y(c.CellID.Y), Height(c.Height),
		Counter(c.ShroudCounter), Gaps(c.GapsCoveringThisCell), Shadow(c.ShadowFrame), Fog(c.FogFrame),
		LastRedraw(c.LastRedrawFrame), Mapped(c.IsMapped), Visible(c.IsVisible), FogMapped(c.IsFogMapped),
		FogVisible(c.IsFogVisible), ToFog(c.IsToFog), ToShroud(c.IsToShroud), Changed(c.VisibilityChanged) {}
};

void Reset_Planes(std::vector<CellClass *> const & cells)
{
	InvalidCell.CellID = Cell(0, 0);
	for (auto * c : cells) {
		int const variation = (c->CellID.X * 5 + c->CellID.Y * 13) % 17;
		c->IsMapped = variation < 12;
		c->IsVisible = variation < 10;
		c->IsFogMapped = variation < 8;
		c->IsFogVisible = variation < 6;
		c->IsToFog = true;
		c->IsToShroud = variation % 3 == 0;
		c->Height = variation % 9;
		c->ShroudCounter = variation % 6 - 3;
		c->GapsCoveringThisCell = variation % 3;
		c->ShadowFrame = 41;
		c->FogFrame = 42;
		c->LastRedrawFrame = -1;
		c->VisibilityChanged = false;
	}
	TacticalMap->CellRedrawCount = 0;
	TacticalMap->IsToRedraw = false;
}

bool Compare_Sight(std::vector<CellClass *> const & cells, Coord origin, int radius, bool incremental, bool byheight, Reveal mode)
{
	Reset_Planes(cells);
	Original_Reveal(origin, radius, incremental, byheight, mode);
	std::vector<Plane> expected;
	expected.reserve(cells.size());
	for (auto * c : cells) expected.emplace_back(*c);
	std::vector<CellClass *> redraw(TacticalMap->CellRedraw, TacticalMap->CellRedraw + TacticalMap->CellRedrawCount);
	bool const dirty = TacticalMap->IsToRedraw;
	Reset_Planes(cells);
	switch (mode) {
		case Reveal::Sight: Map.Sight_From(origin, radius, PlayerPtr, incremental, false, false, byheight); break;
		case Reveal::Unshroud: Map.RevealArea1(&origin, radius, PlayerPtr, incremental, false, false, byheight, false); break;
		default: Map.RevealArea2(&origin, radius, PlayerPtr, incremental, true, mode == Reveal::Unfog, byheight, mode == Reveal::AddCounter); break;
	}
	for (size_t i = 0; i < cells.size(); ++i) {
		if (Plane(*cells[i]) != expected[i]) {
			std::fprintf(stderr, "sight mismatch at (%d,%d), origin=(%d,%d,%d) r=%d incremental=%d height=%d/%d mode=%d\n",
				cells[i]->CellID.X, cells[i]->CellID.Y, origin.X, origin.Y, origin.Z, radius, incremental,
				byheight, Rule->IsRevealByHeight, static_cast<int>(mode));
			return false;
		}
	}
	return dirty == TacticalMap->IsToRedraw && std::equal(redraw.begin(), redraw.end(),
		TacticalMap->CellRedraw, TacticalMap->CellRedraw + TacticalMap->CellRedrawCount);
}

bool Check_Displaced_Sight()
{
	Map.Set_Map_Dimensions(Rect(0, 0, 128, 128), true, 0, false);
	std::vector<CellClass *> cells;
	for (int i = 0; i < Map.Array.Length(); ++i) if (Map.Array[i]) cells.push_back(Map.Array[i]);
	cells.push_back(&InvalidCell);
	Rule->IsRevealByHeight = true;
	unsigned reveal, shadow;
	Get_Sight_Dispatches_For_Test(reveal, shadow);
	auto compare = [&](Cell const & origin, unsigned expected) {
		unsigned const before_reveal = reveal, before_shadow = shadow;
		if (!Compare_Sight(cells, Coord(origin), 10, false, true, Reveal::Sight)) return false;
		Get_Sight_Dispatches_For_Test(reveal, shadow);
		if (reveal - before_reveal != expected || shadow - before_shadow != expected) {
			std::fprintf(stderr, "sight at (%d,%d): expected %u dispatch per pass, got reveal=%u shadow=%u\n",
				origin.X, origin.Y, expected, reveal - before_reveal, shadow - before_shadow);
			return false;
		}
		return true;
	};
	Cell const distant(175, 124);
	return compare(Cell(124, 124), 1) && compare(distant, 1) && compare(distant, 0);
}

bool Check_Sight()
{
	Tactical tactical;
	TacticalRect = Rect(-3000, 0, 6000, 3000);
	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 36, 36), true, 0, false);
	Map.*Phase_Field(RedrawPhase{}) = GS_REDRAW_DIRTY;
	Frame = 63;
	std::vector<CellClass *> cells;
	for (int i = 0; i < Map.Array.Length(); ++i) if (Map.Array[i]) cells.push_back(Map.Array[i]);
	if (cells.empty() || !Map.In_Radar(Cell(36, 36))) return false;
	cells.push_back(&InvalidCell);
	MTRuntime::Configure(4, true, true);
	for (bool parallel : {false, true}) {
		MTRuntime::Set_Force_Parallel_For_Test(parallel);
		MTWorldOpt::Set_Parallel_Sight_Enabled(parallel);
		for (int radius = 0; radius <= 11; ++radius) {
			for (bool incremental : {false, true}) {
				for (bool byheight : {false, true}) {
					Rule->IsRevealByHeight = byheight;
					for (Cell const start : {Cell(36, 36), Cell(1, 36), Cell(36, 1), Cell(71, 36), Cell(36, 71), Cell(0, 0)}) {
						if (!Compare_Sight(cells, Coord(start), radius, incremental, byheight, Reveal::Sight)) return false;
					}
				}
			}
		}
		Rule->IsRevealByHeight = true;
		for (auto mode : {Reveal::Sight, Reveal::Unshroud, Reveal::AddCounter, Reveal::RemoveCounter, Reveal::Unfog}) {
			for (bool byheight : {false, true}) {
				if (!Compare_Sight(cells, Coord(Cell(36, 36), LEVEL_LEPTON_H * 2), 10, true, byheight, mode)) return false;
			}
		}
	}
	MTRuntime::Set_Force_Parallel_For_Test(false);
	return Check_Displaced_Sight();
}

bool Check_Shroud_Houses()
{
	TestObject<HouseClass> owner;
	PlayerPtr->HeapID = static_cast<HousesType>(7);
	PlayerPtr->MapIsClear = false;
	Houses.Add(PlayerPtr);
	Houses.Add(nullptr);
	Houses.Add(owner.Value);
	bool ok = true;
	for (int id : {0, 1, 2, 91}) {
		owner.Value->HeapID = static_cast<HousesType>(id);
		owner.Value->MapIsClear = false;
		Map.Reveal(owner.Value);
		ok &= owner.Value->MapIsClear;
		Map.Reshroud(owner.Value);
		ok &= !owner.Value->MapIsClear;
		Map.Reveal_The_Map(owner.Value);
		ok &= owner.Value->MapIsClear;
		Map.Shroud_The_Map(owner.Value);
		ok &= !owner.Value->MapIsClear;
		owner.Value->MapIsClear = true;
		Map.Reshroud_Map(owner.Value);
		ok &= !owner.Value->MapIsClear;
	}
	Houses.Delete(owner.Value);
	owner.Value->HeapID = static_cast<HousesType>(0);
	Map.Reveal(owner.Value);
	ok &= !owner.Value->MapIsClear && !PlayerPtr->MapIsClear;
	Houses.Clear();
	return ok;
}

struct CustomSortObject final : ObjectClass {
	using ObjectClass::ObjectClass;
	int Bias = 0;
	int Sort_Y(void) const override { return ObjectClass::Sort_Y() + Bias; }
	HRESULT STDMETHODCALLTYPE GetClassID(CLSID *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE Load(IStream *) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE Save(IStream *, BOOL) override { return S_OK; }
	RTTIType Fetch_RTTI(void) const override { return RTTI_TERRAIN; }
	int Fetch_Object_Size(void) const override { return sizeof(*this); }
};

struct CustomSortUnit final : UnitClass {
	using UnitClass::UnitClass;
	int Bias = 0;
	int Sort_Y(void) const override { return UnitClass::Sort_Y() + Bias; }
};

int Expected_Manual_Sort_Y(ObjectClass const * obj)
{
	return obj->Sort_Y();
}

void Reference_Sorted_Add(std::vector<ObjectClass *> & vec, ObjectClass * obj)
{
	int const target_y = Expected_Manual_Sort_Y(obj);
	auto it = std::find_if(vec.begin(), vec.end(), [&](ObjectClass const * item) {
		return Expected_Manual_Sort_Y(item) > target_y;
	});
	vec.insert(it, obj);
}

void Reference_Single_Pass_Sort(std::vector<ObjectClass *> & vec)
{
	for (std::size_t i = 0; i + 1 < vec.size(); ++i) {
		if (Expected_Manual_Sort_Y(vec[i + 1]) < Expected_Manual_Sort_Y(vec[i])) {
			std::swap(vec[i], vec[i + 1]);
		}
	}
}

bool Layer_Matches(LayerClass const & layer, std::vector<ObjectClass *> const & expected)
{
	if (layer.Count() != static_cast<int>(expected.size())) return false;
	for (int i = 0; i < layer.Count(); ++i) {
		if (layer[i] != expected[static_cast<std::size_t>(i)]) return false;
	}
	return true;
}

bool Check_Layer_Sort_Parity()
{
	TestObject<UnitClass> units[6];
	TestObject<InfantryClass> infantry[3];
	TestObject<AircraftClass> aircraft[2];
	TestObject<TerrainClass> terrains[2];
	TestObject<BuildingTypeClass> btypes[4];
	TestObject<BuildingClass> buildings[4];
	TestObject<AnimClass> anims[6];
	TestObject<CustomSortObject> custom_objs[3];
	TestObject<CustomSortUnit> custom_units[3];

	std::vector<ObjectClass *> pool;
	int seed = 0;
	auto next_coord = [&]() {
		seed = (seed * 1103515245 + 12345) & 0x7fffffff;
		int const x = (seed % 19 - 9) * 128;
		int const y = ((seed / 19) % 19 - 9) * 128;
		return Coord(x, y, 0);
	};

	for (auto & u : units) {
		u.Value->AbstractFlags = 7;
		u.Value->Position = next_coord();
		pool.push_back(u.Value);
	}
	// Force exact Sort_Y ties across distinct native pointers to verify stable tie-breaking.
	units[1].Value->Position = units[0].Value->Position;
	units[2].Value->Position = Coord(units[0].Value->Position.Y, units[0].Value->Position.X, 0);

	for (auto & inf : infantry) {
		inf.Value->AbstractFlags = 7;
		inf.Value->Position = next_coord();
		pool.push_back(inf.Value);
	}
	for (auto & air : aircraft) {
		air.Value->AbstractFlags = 7;
		air.Value->Position = next_coord();
		pool.push_back(air.Value);
	}
	for (auto & ter : terrains) {
		ter.Value->AbstractFlags = 2;
		ter.Value->Position = next_coord();
		pool.push_back(ter.Value);
	}
	for (int i = 0; i < 4; ++i) {
		btypes[i].Value->Size = BSIZE_22;
		btypes[i].Value->IsTurretAnimAVoxel = (i & 1) != 0;
		btypes[i].Value->IsGate = (i & 2) != 0;
		buildings[i].Value->AbstractFlags = 3;
		buildings[i].Value->Class = btypes[i].Value;
		buildings[i].Value->Position = next_coord();
		pool.push_back(buildings[i].Value);
	}
	for (int i = 0; i < 6; ++i) {
		anims[i].Value->AbstractFlags = 2;
		anims[i].Value->Position = next_coord();
		anims[i].Value->YSortAdjust = (i - 2) * 37;
		if (i == 2 || i == 3) {
			anims[i].Value->OwnerObject = units[i].Value;
		} else if (i == 4) {
			anims[i].Value->OwnerObject = buildings[1].Value;
		} else if (i == 5) {
			anims[i].Value->OwnerObject = custom_units[0].Value;
		} else {
			anims[i].Value->OwnerObject = nullptr;
		}
		pool.push_back(anims[i].Value);
	}
	for (int i = 0; i < 3; ++i) {
		custom_objs[i].Value->AbstractFlags = 2;
		custom_objs[i].Value->Position = next_coord();
		custom_objs[i].Value->Bias = (i + 1) * 511;
		pool.push_back(custom_objs[i].Value);

		custom_units[i].Value->AbstractFlags = 7;
		custom_units[i].Value->Position = units[0].Value->Position;
		custom_units[i].Value->Bias = (i - 1) * 333;
		pool.push_back(custom_units[i].Value);
	}

	LayerClass layer;
	std::vector<ObjectClass *> expected;
	for (ObjectClass * obj : pool) {
		if (!layer.Sorted_Add(obj)) return false;
		Reference_Sorted_Add(expected, obj);
		if (!Layer_Matches(layer, expected)) {
			std::fprintf(stderr, "LayerClass::Sorted_Add diverged\n");
			return false;
		}
	}

	// Verify Delete_Index bounds guards and memmove shift at front, middle, and back.
	int const count_before_bounds = layer.Count();
	if (layer.Delete_Index(-1) || layer.Delete_Index(count_before_bounds) || layer.Count() != count_before_bounds) {
		std::fprintf(stderr, "DynamicVectorClass::Delete_Index bounds check failed\n");
		return false;
	}
	for (int del : {0, layer.Count() / 2, layer.Count() - 3}) {
		if (!layer.Delete_Index(del)) return false;
		expected.erase(expected.begin() + del);
		if (!Layer_Matches(layer, expected)) {
			std::fprintf(stderr, "DynamicVectorClass::Delete_Index diverged\n");
			return false;
		}
	}
	for (int i = 0; i < 3; ++i) {
		if (!layer.Sorted_Add(pool[static_cast<std::size_t>(i)])) return false;
		Reference_Sorted_Add(expected, pool[static_cast<std::size_t>(i)]);
	}
	if (!Layer_Matches(layer, expected)) return false;

	// Scramble coordinates into unsorted / tied configurations and verify each single-pass bubble step.
	for (int step = 0; step < 12; ++step) {
		for (std::size_t i = 0; i < pool.size(); ++i) {
			if ((i + step) % 4 == 0) {
				pool[i]->Position = pool[(i + 3) % pool.size()]->Position;
			} else {
				pool[i]->Position = next_coord();
			}
		}
		layer.Sort();
		Reference_Single_Pass_Sort(expected);
		if (!Layer_Matches(layer, expected)) {
			std::fprintf(stderr, "LayerClass::Sort diverged on step %d\n", step);
			return false;
		}
	}
	layer.Clear();
	return true;
}

struct CountingTrackerObserver final : ObjectClass {
	using ObjectClass::ObjectClass;
	int Calls = 0;
	AbstractClass const * LastTarget = nullptr;
	void Detach(AbstractClass const * target, bool all) override
	{
		ObjectClass::Detach(target, all);
		++Calls;
		LastTarget = target;
	}
	HRESULT STDMETHODCALLTYPE GetClassID(CLSID *) override { return E_NOTIMPL; }
	HRESULT STDMETHODCALLTYPE Load(IStream *) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE Save(IStream *, BOOL) override { return S_OK; }
	RTTIType Fetch_RTTI(void) const override { return RTTI_TERRAIN; }
	int Fetch_Object_Size(void) const override { return sizeof(*this); }
};

struct HeapTrackedDummy final : ObjectClass {
	RTTIType Kind = RTTI_TERRAIN;
	explicit HeapTrackedDummy(RTTIType kind = RTTI_TERRAIN) : ObjectClass(), Kind(kind)
	{
		IsActive = true;
		IsInLimbo = false;
	}
	~HeapTrackedDummy() override
	{
		Detach_This_From_All(this, true);
	}
	HRESULT STDMETHODCALLTYPE GetClassID(CLSID *) override { return E_NOTIMPL; }
	RTTIType Fetch_RTTI(void) const override { return Kind; }
	int Fetch_Object_Size(void) const override { return sizeof(*this); }
	HRESULT STDMETHODCALLTYPE Load(IStream *) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE Save(IStream *, BOOL) override { return S_OK; }
};

void Reference_Full_Object_Detach(AbstractClass const * target, bool all)
{
	if (Map.PendingObjectPtr == target) Map.PendingObjectPtr = nullptr;
	if (Map.PendingObject == target) Map.PendingObject = nullptr;
	if (target->Fetch_RTTI() == RTTI_PARTICLESYSTEM && target == GasSystem) GasSystem = nullptr;
	for (int i = 0; i < ObjectPtrTracker.Count(); ++i) {
		if ( dynamic_cast<CountingTrackerObserver *>(ObjectPtrTracker[i]) != nullptr ) continue;
		ObjectPtrTracker[i]->Detach(target, all);
	}
}

bool Check_Detach_Fast_Paths()
{
	ObjectPtrTracker.Clear();
	Anims.Clear();
	AlphaShapes.Clear();
	ParticleSystems.Clear();
	Technos.Clear();
	BulletClass::ScalableBullets.Clear();
	ObjectsToDelete.Clear();

	TestObject<CountingTrackerObserver> observer;
	observer.Value->AbstractFlags = 2;
	ObjectPtrTracker.Add(observer.Value);

	// 1. Smudge & Overlay fast paths (including AlphaShape & PendingObjectPtr).
	{
		TestObject<SmudgeClass> s_fast, s_ref;
		TestObject<OverlayClass> o_fast;
		TestObject<AlphaShapeClass> alpha_fast, alpha_ref;
		for (auto * s : {s_fast.Value, s_ref.Value}) s->AbstractFlags = 2;
		o_fast.Value->AbstractFlags = 2;
		alpha_fast.Value->Owner = s_fast.Value;
		alpha_fast.Value->IsToDelete = false;
		alpha_ref.Value->Owner = s_ref.Value;
		alpha_ref.Value->IsToDelete = false;

		AlphaShapes.Add(alpha_fast.Value);
		ObjectPtrTracker.Add(alpha_fast.Value);
		Map.PendingObjectPtr = s_fast.Value;
		observer.Value->Calls = 0;
		Detach_This_From_All(s_fast.Value, true);
		Detach_This_From_All(o_fast.Value, true);
		if (observer.Value->Calls != 0 || Map.PendingObjectPtr != nullptr || !alpha_fast.Value->IsToDelete) {
			std::fprintf(stderr, "Smudge/Overlay fast detach failed\n");
			return false;
		}
		ObjectPtrTracker.Delete(alpha_fast.Value);
		AlphaShapes.Clear();

		ObjectPtrTracker.Add(alpha_ref.Value);
		Reference_Full_Object_Detach(s_ref.Value, true);
		ObjectPtrTracker.Delete(alpha_ref.Value);
		if (alpha_fast.Value->IsToDelete != alpha_ref.Value->IsToDelete) return false;
	}

	// 2. Bullet fast path: AttachedBullet, ScalableBullets, OwnerObject, Bullets/ParticleSystems targets, null Class, and Load swizzle rebuild.
	{
		TestObject<BulletTypeClass> btype;
		btype.Value->Scalable = true;
		TestObject<BulletClass> b_plain, b_fast, b_ref, b_chaser, b_swizzled, b_null_class;
		for (auto * b : {b_plain.Value, b_fast.Value, b_ref.Value, b_chaser.Value, b_swizzled.Value}) {
			b->AbstractFlags = 2;
			b->Class = btype.Value;
			b->Position = COORD_NONE;
		}
		b_null_class.Value->AbstractFlags = 2;
		b_null_class.Value->Class = nullptr;
		b_null_class.Value->Position = COORD_NONE;

		observer.Value->Calls = 0;
		Detach_This_From_All(b_plain.Value, true);
		Bullets.Add(b_chaser.Value);
		b_chaser.Value->TarCom = b_null_class.Value;
		Detach_This_From_All(b_null_class.Value, true);
		Bullets.Clear();
		if (observer.Value->Calls != 0 || b_chaser.Value->TarCom != nullptr) return false;

		TestObject<AnimClass> anim_attached_fast, anim_owner_fast, anim_attached_ref, anim_owner_ref, anim_swizzled;
		for (auto * a : {anim_attached_fast.Value, anim_owner_fast.Value, anim_attached_ref.Value, anim_owner_ref.Value, anim_swizzled.Value}) {
			a->AbstractFlags = 2;
			a->IsActive = true;
			a->IsInLimbo = true;
		}
		TestObject<ParticleSystemClass> psys_targeting_bullet;
		psys_targeting_bullet.Value->AbstractFlags = 2;
		auto const target_field = Psys_Target_Field(PsysTargetTag{});
		psys_targeting_bullet.Value->*target_field = b_fast.Value;
		b_chaser.Value->TarCom = b_fast.Value;

		anim_attached_fast.Value->Set_Attached_Bullet(b_fast.Value);
		anim_owner_fast.Value->OwnerObject = b_fast.Value;
		b_fast.Value->IsAnimAttached = true;
		Anims.Add(anim_attached_fast.Value);
		Anims.Add(anim_owner_fast.Value);
		Bullets.Add(b_chaser.Value);
		ParticleSystems.Add(psys_targeting_bullet.Value);
		BulletClass::ScalableBullets.Add(b_fast.Value);

		observer.Value->Calls = 0;
		Detach_This_From_All(b_fast.Value, true);
		bool const fast_ok = observer.Value->Calls == 0
			&& anim_attached_fast.Value->AttachedBullet == nullptr
			&& !anim_attached_fast.Value->IsActive
			&& anim_owner_fast.Value->OwnerObject == nullptr
			&& b_chaser.Value->TarCom == nullptr
			&& psys_targeting_bullet.Value->Target_Object() == nullptr
			&& BulletClass::ScalableBullets.Count() == 0;

		Bullets.Clear();
		ParticleSystems.Clear();
		Anims.Clear();
		ObjectsToDelete.Clear();

		// Simulate post-Load swizzled AttachedBullet (bypassing Set_Attached_Bullet).
		anim_swizzled.Value->AttachedBullet = b_swizzled.Value;
		Anims.Add(anim_swizzled.Value);
		MTWorldOpt::Mark_Attached_Bullet_Anims_Dirty();
		Detach_This_From_All(b_swizzled.Value, true);
		bool const swizzle_ok = anim_swizzled.Value->AttachedBullet == nullptr && !anim_swizzled.Value->IsActive;
		Anims.Clear();
		ObjectsToDelete.Clear();

		// Compare against reference full ObjectPtrTracker scan.
		anim_attached_ref.Value->AttachedBullet = b_ref.Value;
		anim_owner_ref.Value->OwnerObject = b_ref.Value;
		b_ref.Value->IsAnimAttached = true;
		ObjectPtrTracker.Add(b_ref.Value);
		ObjectPtrTracker.Add(anim_attached_ref.Value);
		ObjectPtrTracker.Add(anim_owner_ref.Value);
		BulletClass::ScalableBullets.Add(b_ref.Value);
		Reference_Full_Object_Detach(b_ref.Value, true);
		bool const parity_ok = fast_ok && swizzle_ok
			&& (anim_attached_fast.Value->AttachedBullet == anim_attached_ref.Value->AttachedBullet)
			&& (anim_attached_fast.Value->IsActive == anim_attached_ref.Value->IsActive)
			&& (anim_owner_fast.Value->OwnerObject == anim_owner_ref.Value->OwnerObject)
			&& BulletClass::ScalableBullets.Count() == 0;
		ObjectPtrTracker.Delete(b_ref.Value);
		ObjectPtrTracker.Delete(anim_attached_ref.Value);
		ObjectPtrTracker.Delete(anim_owner_ref.Value);
		ObjectsToDelete.Clear();
		if (!parity_ok) {
			std::fprintf(stderr, "Bullet fast detach parity failed\n");
			return false;
		}
	}

	// 3. Particle, VoxelAnim & ParticleSystem fast paths (including stale System / stale AttachedParticleSys UAF guards).
	{
		TestObject<ParticleSystemClass> psys_fast, psys_ref, psys_nosrc, psys_vanim;
		TestObject<ParticleClass> part_fast, part_ref, part_stale;
		TestObject<VoxelAnimClass> vanim_stale;
		TestObject<UnitClass> owner_fast, owner_ref, owner_nosrc;
		for (auto * ps : {psys_fast.Value, psys_ref.Value, psys_nosrc.Value, psys_vanim.Value}) ps->AbstractFlags = 2;
		for (auto * p : {part_fast.Value, part_ref.Value, part_stale.Value}) p->AbstractFlags = 2;
		vanim_stale.Value->AbstractFlags = 2;
		for (auto * u : {owner_fast.Value, owner_ref.Value, owner_nosrc.Value}) u->AbstractFlags = 7;

		auto const particles_field = Psys_Particles_Field(PsysParticlesTag{});
		auto const source_field = Psys_Source_Field(PsysSourceTag{});
		part_fast.Value->System = psys_fast.Value;
		(psys_fast.Value->*particles_field).Add(part_fast.Value);
		part_ref.Value->System = psys_ref.Value;
		(psys_ref.Value->*particles_field).Add(part_ref.Value);

		ParticleSystems.Add(psys_fast.Value);
		observer.Value->Calls = 0;
		Detach_This_From_All(part_fast.Value, true);
		ParticleSystems.Clear();
		ObjectPtrTracker.Add(psys_ref.Value);
		Reference_Full_Object_Detach(part_ref.Value, true);
		ObjectPtrTracker.Delete(psys_ref.Value);
		if (observer.Value->Calls != 0 || (psys_fast.Value->*particles_field).Count() != 0
			|| (psys_fast.Value->*particles_field).Count() != (psys_ref.Value->*particles_field).Count()) {
			std::fprintf(stderr, "Particle fast detach parity failed\n");
			(psys_fast.Value->*particles_field).Clear();
			(psys_ref.Value->*particles_field).Clear();
			return false;
		}
		(psys_fast.Value->*particles_field).Clear();
		(psys_ref.Value->*particles_field).Clear();

		// Stale ParticleClass::System (not in live ParticleSystems) must not be dereferenced, and ~ParticleSystemClass must clear 2nd child System.
		part_stale.Value->System = reinterpret_cast<ParticleSystemClass *>(static_cast<std::uintptr_t>(0xDEADBEEFu));
		Detach_This_From_All(part_stale.Value, true);
		{
			ParticleSystemClass * heap_psys = new ParticleSystemClass();
			ParticleClass * child0 = new ParticleClass();
			ParticleClass * child1 = new ParticleClass();
			child0->System = heap_psys;
			child1->System = heap_psys;
			(heap_psys->*particles_field).Add(child0);
			(heap_psys->*particles_field).Add(child1);
			delete heap_psys;
			bool const cleared_second = (child1->System == nullptr);
			delete child1;
			if (!cleared_second) {
				std::fprintf(stderr, "~ParticleSystemClass did not clear 2nd child System pointer\n");
				return false;
			}
		}

		// Stale VoxelAnimClass::AttachedParticleSys must not be dereferenced while live ParticleSystems still detach.
		vanim_stale.Value->AttachedParticleSys = reinterpret_cast<ParticleSystemClass *>(static_cast<std::uintptr_t>(0xDEADBEEFu));
		psys_vanim.Value->*source_field = vanim_stale.Value;
		ParticleSystems.Add(psys_vanim.Value);
		observer.Value->Calls = 0;
		Detach_This_From_All(vanim_stale.Value, true);
		ParticleSystems.Clear();
		if (observer.Value->Calls != 0 || psys_vanim.Value->Source_Object() != nullptr || !psys_vanim.Value->IsMarkedForDeletion) {
			std::fprintf(stderr, "VoxelAnim stale AttachedParticleSys detach failed\n");
			return false;
		}

		psys_fast.Value->*source_field = owner_fast.Value;
		owner_fast.Value->ParticleSystems[3] = psys_fast.Value;
		psys_ref.Value->*source_field = owner_ref.Value;
		owner_ref.Value->ParticleSystems[3] = psys_ref.Value;
		GasSystem = psys_fast.Value;

		observer.Value->Calls = 0;
		Detach_This_From_All(psys_fast.Value, true);
		ObjectPtrTracker.Add(owner_ref.Value);
		Reference_Full_Object_Detach(psys_ref.Value, true);
		ObjectPtrTracker.Delete(owner_ref.Value);
		if (observer.Value->Calls != 0 || GasSystem != nullptr
			|| owner_fast.Value->ParticleSystems[3] != nullptr
			|| owner_fast.Value->ParticleSystems[3] != owner_ref.Value->ParticleSystems[3]) {
			std::fprintf(stderr, "ParticleSystem (Source!=NULL) fast detach parity failed\n");
			return false;
		}

		owner_nosrc.Value->ParticleSystems[2] = psys_nosrc.Value;
		psys_nosrc.Value->*source_field = nullptr;
		Technos.Add(owner_nosrc.Value);
		observer.Value->Calls = 0;
		Detach_This_From_All(psys_nosrc.Value, true);
		Technos.Clear();
		if (observer.Value->Calls != 0 || owner_nosrc.Value->ParticleSystems[2] != nullptr) {
			std::fprintf(stderr, "ParticleSystem (Source==NULL) fast detach parity failed\n");
			return false;
		}
	}

	// 4. Non-target RTTI Delete_Me->Limbo dedup vs targetable RTTI SuspendedTarCom re-attach & direct delete safety.
	{
		bool const prev_game_active = GameActive;
		GameActive = true;

		observer.Value->Calls = 0;
		HeapTrackedDummy * non_target_obj = new HeapTrackedDummy(RTTI_WAVE);
		non_target_obj->Delete_Me();
		int const non_target_delete_me_calls = observer.Value->Calls;
		Process_Deferred_Deletion();
		int const non_target_total_calls = observer.Value->Calls;

		TestObject<BuildingTypeClass> attacker_type;
		TestObject<BuildingClass> attacker;
		attacker.Value->AbstractFlags = 3;
		attacker.Value->Class = attacker_type.Value;
		attacker.Value->IsActive = true;
		attacker.Value->IsOn = true;
		attacker.Value->Strength = 100;
		attacker.Value->EMPLockRemaining = 0;
		attacker.Value->TargetingTimer.Stop();
		attacker.Value->CurrentMission = MISSION_GUARD;
		attacker.Value->MissionQueue = MISSION_NONE;
		attacker.Value->SuspendedMission = MISSION_NONE;
		ObjectPtrTracker.Add(attacker.Value);
		HeapTrackedDummy * targetable_obj = new HeapTrackedDummy(RTTI_TERRAIN);
		targetable_obj->Strength = 50;
		attacker.Value->TarCom = targetable_obj;
		attacker.Value->Override_Mission(MISSION_ATTACK, targetable_obj, nullptr);
		bool const armed_before_delete = attacker.Value->TarCom == targetable_obj && attacker.Value->SuspendedTarCom == targetable_obj;
		observer.Value->Calls = 0;
		targetable_obj->Delete_Me();
		int const targetable_delete_me_calls = observer.Value->Calls;
		bool const suspended_cleared = armed_before_delete && attacker.Value->TarCom == nullptr && attacker.Value->SuspendedTarCom == nullptr;
		Process_Deferred_Deletion();
		ObjectPtrTracker.Delete(attacker.Value);

		observer.Value->Calls = 0;
		HeapTrackedDummy * direct_obj = new HeapTrackedDummy(RTTI_TERRAIN);
		delete direct_obj;
		int const direct_calls = observer.Value->Calls;
		GameActive = prev_game_active;

		if (non_target_delete_me_calls != 1 || non_target_total_calls != 2
			|| targetable_delete_me_calls != 2 || !suspended_cleared || direct_calls != 1) {
			std::fprintf(stderr, "Delete_Me dedup mismatch: non_target=%d/%d targetable=%d suspended_cleared=%d direct=%d\n",
				non_target_delete_me_calls, non_target_total_calls, targetable_delete_me_calls, suspended_cleared, direct_calls);
			return false;
		}
	}

	ObjectPtrTracker.Clear();
	Objects.Clear();
	AbstractTypePtrTracker.Clear();
	TagPtrTracker.Clear();
	ObjectsToDelete.Clear();
	return true;
}

bool Check_Create_Bullet_Parity()
{
	TestObject<BulletTypeClass> btype;
	TestObject<WarheadTypeClass> warhead;
	TestObject<UnitClass> target;
	btype.Value->AnimRate = 5;
	btype.Value->FirersPalette = false;
	btype.Value->Scalable = false;
	std::strcpy(warhead.Value->IniName, "AP");
	target.Value->AbstractFlags = 7;

	bool const prev_game_active = GameActive;
	GameActive = false;
	ULONG const before_com = COMRefCount;
	int const before_bullets = Bullets.Count();

	BulletClass * bullet = Create_Bullet(btype.Value, target.Value, nullptr, 140, warhead.Value, 60, true);
	bool ok = bullet != nullptr
		&& bullet->RefCount == 1
		&& COMRefCount == before_com + 1
		&& Bullets.Count() == before_bullets + 1
		&& bullet->Class == btype.Value
		&& bullet->TarCom == target.Value
		&& bullet->*Bullet_Payback_Field(BulletPaybackTag{}) == nullptr
		&& bullet->Strength == 140
		&& bullet->Warhead == warhead.Value
		&& bullet->MaxSpeed == 60
		&& bullet->*Bullet_Bright_Field(BulletBrightTag{})
		&& bullet->AnimFrame == 0
		&& bullet->AnimRate == 5
		&& bullet->DamageMultiplier == 256
		&& bullet->InheritedColor == -1;

	if (bullet != nullptr) {
		bullet->Delete_Me();
		Process_Deferred_Deletion();
	}
	GameActive = prev_game_active;

	ok = ok && COMRefCount == before_com && Bullets.Count() == before_bullets && ObjectsToDelete.Count() == 0;
	Objects.Clear();
	ObjectPtrTracker.Clear();
	AbstractTypePtrTracker.Clear();
	TagPtrTracker.Clear();
	return ok;
}

void Original_RevealArea3(Coord const & coord, int height, int radius)
{
	int clamped_radius = std::max(3, std::min(radius, 11));
	int clamped_height = height < 0 ? 0 : std::min(height, 8);
	int count = clamped_height == 0
		? MapClass::RadiusCount[clamped_radius]
		: MapClass::RadiusCount[clamped_radius] - MapClass::RadiusCount[clamped_height - 1];
	Coord c = Project(coord);
	Cell const center = c.As_Cell();
	Cell const * ptr = clamped_height == 0
		? Unsorted::CellSpreadTable
		: &Unsorted::CellSpreadTable[MapClass::RadiusCount[clamped_height - 1]];
	while (count-- > 0) {
		Cell const cell = *ptr++ + center;
		CellClass & cptr = Map[cell];
		char const occ = static_cast<char>(TacticalMap->Cell_Shadow(cell, false));
		if (occ != cptr.ShadowFrame) {
			cptr.ShadowFrame = occ;
			cptr.VisibilityChanged = true;
			TacticalMap->Flag_Cell(cptr);
		}
	}
}

bool Compare_RevealArea3(std::vector<CellClass *> const & cells, Coord const & origin, int height, int radius, auto setup_fn)
{
	Reset_Planes(cells);
	setup_fn();
	Original_RevealArea3(origin, height, radius);
	std::vector<Plane> expected;
	expected.reserve(cells.size());
	for (auto * c : cells) expected.emplace_back(*c);
	std::vector<CellClass *> redraw(TacticalMap->CellRedraw, TacticalMap->CellRedraw + TacticalMap->CellRedrawCount);
	bool const dirty = TacticalMap->IsToRedraw;

	Reset_Planes(cells);
	setup_fn();
	Map.RevealArea3(origin, height, radius, 0);
	for (std::size_t i = 0; i < cells.size(); ++i) {
		if (Plane(*cells[i]) != expected[i]) {
			std::fprintf(stderr, "RevealArea3 mismatch at (%d,%d) h=%d r=%d\n",
				cells[i]->CellID.X, cells[i]->CellID.Y, height, radius);
			return false;
		}
	}
	return dirty == TacticalMap->IsToRedraw && std::equal(redraw.begin(), redraw.end(),
		TacticalMap->CellRedraw, TacticalMap->CellRedraw + TacticalMap->CellRedrawCount);
}

bool Check_Sight_Fast_Paths()
{
	Tactical tactical;
	TacticalRect = Rect(-3000, 0, 6000, 3000);
	Map.Set_Map_Dimensions(Rect(0, 0, 36, 36), true, 0, false);
	Map.*Phase_Field(RedrawPhase{}) = GS_REDRAW_DIRTY;
	Frame = 77;

	std::vector<CellClass *> cells;
	for (int i = 0; i < Map.Array.Length(); ++i) if (Map.Array[i]) cells.push_back(Map.Array[i]);
	cells.push_back(&InvalidCell);

	// 1. Verify enemy early exit vs RadarSpied / IsAllyReveal parity.
	TestObject<HouseTypeClass> player_type;
	TestObject<HouseClass> enemy;
	HousesType const player_house = static_cast<HousesType>(1);
	HousesType const enemy_house = static_cast<HousesType>(2);
	player_type.Value->House = player_house;
	PlayerPtr->Class = player_type.Value;
	PlayerPtr->HeapID = player_house;
	enemy.Value->HeapID = enemy_house;
	enemy.Value->RadarSpied = 0;
	Rule->IsAllyReveal = false;

	Reset_Planes(cells);
	std::vector<Plane> untouched;
	for (auto * c : cells) untouched.emplace_back(*c);
	Coord origin = Coord(Cell(36, 36));
	Map.Sight_From(origin, 7, enemy.Value, false, false, false, false);
	Map.RevealArea2(&origin, 7, enemy.Value, false, true, false, false, true);
	for (std::size_t i = 0; i < cells.size(); ++i) {
		if (Plane(*cells[i]) != untouched[i]) {
			PlayerPtr->Class = nullptr;
			return false;
		}
	}
	if (TacticalMap->CellRedrawCount != 0 || TacticalMap->IsToRedraw) {
		PlayerPtr->Class = nullptr;
		return false;
	}

	// Out-of-bitmask house IDs (< 0 or >= 32) must not trigger shift UB or false RadarSpied reveal.
	enemy.Value->RadarSpied = 0xFFFFFFFFu;
	for (int out_of_range_id : {-1, 32, 40}) {
		player_type.Value->House = static_cast<HousesType>(out_of_range_id);
		PlayerPtr->HeapID = static_cast<HousesType>(out_of_range_id);
		Reset_Planes(cells);
		Map.Sight_From(origin, 5, enemy.Value, false, false, false, false);
		Map.RevealArea2(&origin, 5, enemy.Value, false, true, false, false, true);
		for (std::size_t i = 0; i < cells.size(); ++i) {
			if (Plane(*cells[i]) != untouched[i]) {
				PlayerPtr->Class = nullptr;
				return false;
			}
		}
	}

	// RadarSpied enemy must still reveal identically to PlayerPtr.
	player_type.Value->House = player_house;
	PlayerPtr->HeapID = player_house;
	enemy.Value->RadarSpied = 1u << static_cast<unsigned>(player_house);
	Reset_Planes(cells);
	Original_Reveal(origin, 6, false, false, Reveal::Sight);
	std::vector<Plane> spied_expected;
	for (auto * c : cells) spied_expected.emplace_back(*c);
	Reset_Planes(cells);
	Map.Sight_From(origin, 6, enemy.Value, false, false, false, false);
	PlayerPtr->Class = nullptr;
	for (std::size_t i = 0; i < cells.size(); ++i) {
		if (Plane(*cells[i]) != spied_expected[i]) return false;
	}

	// 2. Verify RevealArea3 interior all-mapped fast path, mixed shroud L1 grid, and null-cell/boundary fallback.
	MTRuntime::Configure(4, true, true);
	for (bool parallel : {false, true}) {
		MTRuntime::Set_Force_Parallel_For_Test(parallel);
		MTWorldOpt::Set_Parallel_Sight_Enabled(parallel);

		// Interior all-mapped fast path with stale ShadowFrame.
		if (!Compare_RevealArea3(cells, Coord(Cell(36, 36)), 0, 7, [&]() {
			for (auto * c : cells) {
				c->IsMapped = true;
				c->IsVisible = true;
			}
		})) return false;

		// Interior mixed shroud/visibility bitmasks for height=0 and height=4.
		for (int h : {0, 4}) {
			if (!Compare_RevealArea3(cells, Coord(Cell(36, 36)), h, 7, [&]() {})) return false;
		}

		// Boundary & interior null-cell hole fallback (verifies InvalidCell.CellID parity).
		if (!Compare_RevealArea3(cells, Coord(Cell(18, 18)), 0, 8, [&]() {})) return false;

		int const hole_index = 37 + 36 * MAP_CELL_H;
		CellClass * saved_cell = Map.Array[hole_index];
		Map.Array[hole_index] = nullptr;
		bool const hole_ok = Compare_RevealArea3(cells, Coord(Cell(36, 36)), 0, 6, [&]() {});
		Map.Array[hole_index] = saved_cell;
		if (!hole_ok) return false;
	}
	MTRuntime::Set_Force_Parallel_For_Test(false);
	return true;
}

static_assert(sizeof(Random2Class) == 1012, "Random2Class ABI layout must remain unchanged");

bool Check_Turn_RNG_And_Keys()
{
	// 1. Strict-retail mode leaves Random2Class 100% bit-identical to baseline.
	MTWorldOpt::Reset_Config_For_Test();
	Random2Class baseline_rng(424242u);
	Scen->RandomNumber = baseline_rng;
	for (int i = 0; i < 64; ++i) {
		MTWorldOpt::ScopedTurnRNG const inactive_scope(nullptr, 0u, i, 99ULL);
		if (Scen->RandomNumber() != baseline_rng()) return false;
		if (Random_Pick(-500, 500) != baseline_rng(-500, 500)) return false;
	}
	if (!RandomState::Equal(Scen->RandomNumber, baseline_rng)) return false;

	// unknown_00 zero-lock must still yield 0 without advancing Turn RNG draws.
	Scen->RandomNumber.unknown_00 = true;
	{
		MTWorldOpt::ScopedTurnRNG const locked_scope(&Scen->RandomNumber, 77u, 5, 123ULL);
		if (Scen->RandomNumber() != 0 || Random_Pick(10, 20) != 10 || MTWorldOpt::Turn_RNG_Draws() != 0u) {
			Scen->RandomNumber.unknown_00 = false;
			return false;
		}
	}
	Scen->RandomNumber.unknown_00 = false;

	// Non-target Random2Class instances must never be intercepted by ScopedTurnRNG.
	Random2Class side_a(9876u), side_b = side_a;
	{
		MTWorldOpt::ScopedTurnRNG const target_scope(&Scen->RandomNumber, 12345u, 9, 555ULL);
		int const side_draw = side_a();
		if (side_draw != side_b() || MTWorldOpt::Turn_RNG_Draws() != 0u) return false;
	}

	// 2. Peer-safe key generation: shared-Owner BuildingLights, movement & deletion invariance, and 55-bit seq non-collision.
	struct FakeLightObject final : ObjectClass {
		using ObjectClass::ObjectClass;
		HRESULT STDMETHODCALLTYPE GetClassID(CLSID *) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE Load(IStream *) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE Save(IStream *, BOOL) override { return S_OK; }
		RTTIType Fetch_RTTI(void) const override { return RTTI_LIGHT; }
		int Fetch_Object_Size(void) const override { return sizeof(*this); }
	};
	TestObject<UnitClass> u_a;
	TestObject<InfantryClass> inf_b;
	TestObject<BuildingClass> bldg_1, bldg_2;
	TestObject<BuildingLightClass> light_1, light_1_twin_pos, light_1_dup, light_2, light_orphan_a, light_orphan_b;
	TestObject<BuildingLightClass> light_coll_a, light_coll_b, light_reused;
	TestObject<FakeLightObject> fake_light;
	u_a.Value->ID = 101;
	inf_b.Value->ID = 202;
	bldg_1.Value->ID = 303;
	bldg_2.Value->ID = 304;
	fake_light.Value->ID = -1;
	fake_light.Value->Position = Coord(1200, 3400, 0);
	for (auto * l : {
		light_1.Value, light_1_twin_pos.Value, light_1_dup.Value,
		light_2.Value, light_orphan_a.Value, light_orphan_b.Value,
		light_coll_a.Value, light_coll_b.Value, light_reused.Value}) {
		l->ID = -1;
		l->Position = Coord(1200, 3400, 0);
	}
	light_1.Value->Owner = bldg_1.Value;
	light_1_twin_pos.Value->Owner = bldg_1.Value;
	light_1_twin_pos.Value->Position = Coord(1456, 3656, 0);
	light_1_dup.Value->Owner = bldg_1.Value;
	light_2.Value->Owner = bldg_2.Value;
	light_orphan_a.Value->Owner = nullptr;
	light_orphan_b.Value->Owner = nullptr;
	light_coll_a.Value->Owner = bldg_1.Value;
	light_coll_a.Value->Strength = 255;
	light_coll_a.Value->Behavior = 1;
	light_coll_a.Value->RotationPivot = Coord(10000, 10000, 0);
	light_coll_a.Value->Position = Coord(10000, 10348, 0);
	light_coll_b.Value->Owner = bldg_1.Value;
	light_coll_b.Value->Strength = 255;
	light_coll_b.Value->Behavior = 1;
	light_coll_b.Value->RotationPivot = Coord(10000, 10000, 0);
	light_coll_b.Value->Position = Coord(10079, 10086, 0);

	Logic.Clear();
	BuildingLights.Clear();
	BuildingLights.Add(light_1.Value);
	BuildingLights.Add(light_1_dup.Value);
	Logic.Add(u_a.Value);
	Logic.Add(inf_b.Value);
	Logic.Add(light_1.Value);
	Logic.Add(light_1_twin_pos.Value);
	Logic.Add(light_1_dup.Value);
	Logic.Add(light_2.Value);
	Logic.Add(light_orphan_a.Value);
	Logic.Add(light_orphan_b.Value);
	Logic.Add(light_coll_a.Value);
	Logic.Add(light_coll_b.Value);
	Logic.Add(fake_light.Value);

	std::uint64_t const k_unit_0 = MTWorldOpt::Make_Peer_Safe_Key(u_a.Value, 0);
	std::uint64_t const k_unit_9 = MTWorldOpt::Make_Peer_Safe_Key(u_a.Value, 9);
	std::uint64_t const k_inf_1 = MTWorldOpt::Make_Peer_Safe_Key(inf_b.Value, 1);
	std::uint64_t const k_inf_0 = MTWorldOpt::Make_Peer_Safe_Key(inf_b.Value, 0);
	std::uint64_t const k_bldg_1 = MTWorldOpt::Make_Peer_Safe_Key(bldg_1.Value, 2);
	std::uint64_t const k_light_1_a = MTWorldOpt::Make_Peer_Safe_Key(light_1.Value, 2);
	std::uint64_t const k_light_1_b = MTWorldOpt::Make_Peer_Safe_Key(light_1.Value, 17);
	std::uint64_t const k_light_1_twin = MTWorldOpt::Make_Peer_Safe_Key(light_1_twin_pos.Value, 3);
	std::uint64_t const k_light_1_dup = MTWorldOpt::Make_Peer_Safe_Key(light_1_dup.Value, 4);
	std::uint64_t const k_light_2 = MTWorldOpt::Make_Peer_Safe_Key(light_2.Value, 5);
	std::uint64_t const k_orphan_a = MTWorldOpt::Make_Peer_Safe_Key(light_orphan_a.Value, 6);
	std::uint64_t const k_orphan_b = MTWorldOpt::Make_Peer_Safe_Key(light_orphan_b.Value, 7);
	std::uint64_t const k_coll_a = MTWorldOpt::Make_Peer_Safe_Key(light_coll_a.Value, 8);
	std::uint64_t const k_coll_b = MTWorldOpt::Make_Peer_Safe_Key(light_coll_b.Value, 9);
	std::uint64_t const k_fake_light = MTWorldOpt::Make_Peer_Safe_Key(fake_light.Value, 10);

	// Moving one twin updates its stateless descriptor without shifting distinct-descriptor siblings.
	light_1.Value->Position = Coord(25000, 19000, 0);
	std::uint64_t const k_light_1_moved = MTWorldOpt::Make_Peer_Safe_Key(light_1.Value, 2);
	bool const move_invariant =
		k_light_1_moved != k_light_1_a &&
		k_light_1_moved != k_light_1_twin &&
		MTWorldOpt::Make_Peer_Safe_Key(light_1_twin_pos.Value, 3) == k_light_1_twin;

	// Deleting earlier unrelated or non-twin entries leaves surviving stateless 63-bit keys invariant.
	Logic.Delete(u_a.Value);
	Logic.Delete(inf_b.Value);
	BuildingLights.Delete(light_1.Value);
	Logic.Delete(light_1.Value);
	bool const shift_invariant =
		MTWorldOpt::Make_Peer_Safe_Key(light_1_twin_pos.Value, 0) == k_light_1_twin &&
		MTWorldOpt::Make_Peer_Safe_Key(light_2.Value, 2) == k_light_2 &&
		MTWorldOpt::Make_Peer_Safe_Key(light_orphan_a.Value, 3) == k_orphan_a &&
		MTWorldOpt::Make_Peer_Safe_Key(light_orphan_b.Value, 4) == k_orphan_b &&
		MTWorldOpt::Make_Peer_Safe_Key(light_coll_a.Value, 5) == k_coll_a &&
		MTWorldOpt::Make_Peer_Safe_Key(light_coll_b.Value, 6) == k_coll_b &&
		MTWorldOpt::Make_Peer_Safe_Key(fake_light.Value, 7) == k_fake_light;
	Logic.Clear();
	BuildingLights.Clear();

	// Real Limbo() (including Detach_This_From_All(all=true) + Logic.Remove) / Unlimbo() preserves the exact key.
	Frame = 15;
	Logic.Init();
	BuildingLights.Clear();
	light_reused.Value->AbstractFlags = 2;
	light_reused.Value->Owner = bldg_1.Value;
	light_reused.Value->Position = Coord(3333, 4444, 0);
	light_reused.Value->RotationPivot = Coord(3000, 4000, 0);
	light_reused.Value->Behavior = 1;
	light_reused.Value->IsOppositeDirection = true;
	light_reused.Value->Strength = 180;
	light_reused.Value->IsSubmittedToLayer = false;
	BuildingLights.Add(light_reused.Value);
	Logic.Submit(light_reused.Value, false);
	std::uint64_t const k_limbo_before = MTWorldOpt::Make_Peer_Safe_Key(light_reused.Value, 0);
	Detach_This_From_All(light_reused.Value, true);
	Logic.Remove(light_reused.Value);
	Logic.Submit(light_reused.Value, false);
	std::uint64_t const k_limbo_after = MTWorldOpt::Make_Peer_Safe_Key(light_reused.Value, 0);
	bool const limbo_roundtrip_ok = (k_limbo_before == k_limbo_after);
	Logic.Remove(light_reused.Value);
	BuildingLights.Clear();
	Logic.Init();

	// Save/reload survivor-B parity & warm-restart vs cold-start parity.
	TestObject<BuildingLightClass> s1_dead_a, s1_surv_b, s1_reloaded_b, warm_s2_a, warm_s2_b, cold_s2_a, cold_s2_b;
	auto init_light_state = [&](BuildingLightClass * l, Coord pos, Coord pivot, bool opposite, int behavior, int str) {
		l->AbstractFlags = 2;
		l->ID = -1;
		l->Owner = bldg_1.Value;
		l->Position = pos;
		l->RotationPivot = pivot;
		l->IsOppositeDirection = opposite;
		l->Behavior = behavior;
		l->Strength = str;
		l->IsSubmittedToLayer = false;
	};
	init_light_state(s1_dead_a.Value, Coord(5000, 6000, 0), Coord(5100, 6100, 0), false, 1, 200);
	init_light_state(s1_surv_b.Value, Coord(7000, 8000, 0), Coord(7100, 8100, 0), true, 1, 200);
	init_light_state(s1_reloaded_b.Value, Coord(7000, 8000, 0), Coord(7100, 8100, 0), true, 1, 200);
	init_light_state(warm_s2_a.Value, Coord(8200, 4100, 0), Coord(8000, 4000, 0), false, 1, 255);
	init_light_state(warm_s2_b.Value, Coord(8600, 4500, 0), Coord(8000, 4000, 0), true, 1, 255);
	init_light_state(cold_s2_a.Value, Coord(8200, 4100, 0), Coord(8000, 4000, 0), false, 1, 255);
	init_light_state(cold_s2_b.Value, Coord(8600, 4500, 0), Coord(8000, 4000, 0), true, 1, 255);

	// Light A and Light B start together; Light A dies; uninterrupted Light B must match freshly reloaded Light B.
	Logic.Submit(s1_dead_a.Value, false);
	Logic.Submit(s1_surv_b.Value, false);
	std::uint64_t const k_s1_a = MTWorldOpt::Make_Peer_Safe_Key(s1_dead_a.Value, 0);
	std::uint64_t const k_surv_b_initial = MTWorldOpt::Make_Peer_Safe_Key(s1_surv_b.Value, 1);
	Logic.Remove(s1_dead_a.Value);
	Detach_This_From_All(s1_dead_a.Value, true);
	std::uint64_t const k_surv_b_uninterrupted = MTWorldOpt::Make_Peer_Safe_Key(s1_surv_b.Value, 0);

	// Simulate save/reload of surviving Light B into a fresh instance via Clear_Scenario + LayerClass::Load (Logic.Add).
	Logic.Remove(s1_surv_b.Value);
	Detach_This_From_All(s1_surv_b.Value, true);
	Logic.Init();
	Frame = 42;
	Logic.Add(s1_reloaded_b.Value);
	std::uint64_t const k_surv_b_reloaded = MTWorldOpt::Make_Peer_Safe_Key(s1_reloaded_b.Value, 0);
	Logic.Init();

	// Warm-restarted Peer A vs cold-started Peer B entering Scenario 2.
	Frame = 0;
	Logic.Submit(warm_s2_a.Value, false);
	Logic.Submit(warm_s2_b.Value, false);
	std::uint64_t const k_warm_s2_a = MTWorldOpt::Make_Peer_Safe_Key(warm_s2_a.Value, 0);
	std::uint64_t const k_warm_s2_b = MTWorldOpt::Make_Peer_Safe_Key(warm_s2_b.Value, 1);
	Logic.Remove(warm_s2_a.Value);
	Logic.Remove(warm_s2_b.Value);
	Logic.Init();

	MTWorldOpt::Reset_Config_For_Test();
	Frame = 0;
	Logic.Init();
	Logic.Submit(cold_s2_a.Value, false);
	Logic.Submit(cold_s2_b.Value, false);
	std::uint64_t const k_cold_s2_a = MTWorldOpt::Make_Peer_Safe_Key(cold_s2_a.Value, 0);
	std::uint64_t const k_cold_s2_b = MTWorldOpt::Make_Peer_Safe_Key(cold_s2_b.Value, 1);
	Logic.Remove(cold_s2_a.Value);
	Logic.Remove(cold_s2_b.Value);
	Logic.Init();

	bool const scenario_and_reload_parity_ok =
		k_s1_a != k_surv_b_initial &&
		k_surv_b_initial == k_surv_b_uninterrupted &&
		k_surv_b_uninterrupted == k_surv_b_reloaded &&
		k_warm_s2_a != k_warm_s2_b &&
		k_warm_s2_a == k_cold_s2_a &&
		k_warm_s2_b == k_cold_s2_b;

	if (!move_invariant || !shift_invariant || !limbo_roundtrip_ok ||
		!scenario_and_reload_parity_ok ||
		k_unit_0 != k_unit_9 || k_inf_1 != k_inf_0 || k_light_1_a != k_light_1_b) {
		return false;
	}
	std::uint64_t const light_keys[] = {
		k_light_1_a, k_light_1_twin, k_light_1_dup, k_light_2,
		k_orphan_a, k_orphan_b, k_coll_a, k_coll_b, k_fake_light, k_bldg_1
	};
	for (std::size_t i = 0; i < std::size(light_keys); ++i) {
		for (std::size_t j = i + 1; j < std::size(light_keys); ++j) {
			if (light_keys[i] == light_keys[j]) return false;
		}
	}

	// 3. Per-object Turn RNG isolation: skipping/mutating Object A leaves Object B/C & Scen->RandomNumber identical.
	Random2Class const start_rng(77123u);
	auto sample_object_stream = [](ObjectClass const * obj, int index, std::uint32_t frame_seed, int frame) {
		MTWorldOpt::ScopedTurnRNG const scope(
			&Scen->RandomNumber, frame_seed, frame, MTWorldOpt::Make_Peer_Safe_Key(obj, index));
		std::array<int, 6> out{};
		out[0] = Scen->RandomNumber();
		out[1] = Random_Pick(-1000, 1000);
		out[2] = Percent_Chance(37) ? 1 : 0;
		out[3] = Probability_Of(0.42) ? 1 : 0;
		out[4] = static_cast<int>(Random_Double(0.0, 1000000.0));
		out[5] = Scen->RandomNumber(0, 255);
		return out;
	};

	Scen->RandomNumber = start_rng;
	Random2Class expected_after_one_draw = start_rng;
	for (int tick = 10; tick < 18; ++tick) {
		(void)expected_after_one_draw();
		std::uint32_t const seed_sleep = static_cast<std::uint32_t>(Scen->RandomNumber());
		// Run 1: Object A sleeps (0 draws); Object B is at index 1, BuildingLight 1 is at index 2.
		auto const b_when_a_sleeps = sample_object_stream(inf_b.Value, 1, seed_sleep, tick);
		auto const l_when_a_sleeps = sample_object_stream(light_1.Value, 2, seed_sleep, tick);
		Random2Class const after_sleep_loop = Scen->RandomNumber;

		// Rewind to pre-tick RNG and run Object A awake with heavy draws and shifted indices.
		Scen->RandomNumber = expected_after_one_draw;
		// Rewind one step by re-seeding from previous tick snapshot.
		if (!RandomState::Equal(after_sleep_loop, expected_after_one_draw)) {
			std::fprintf(stderr, "Scen->RandomNumber did not advance by exact +1 draw on tick %d\n", tick);
			return false;
		}
		{
			MTWorldOpt::ScopedTurnRNG const awake_a(
				&Scen->RandomNumber, seed_sleep, tick, MTWorldOpt::Make_Peer_Safe_Key(u_a.Value, 0));
			int sink = 0;
			for (int d = 0; d < 29 + tick; ++d) sink ^= Random_Pick(0, 99999);
			if (MTWorldOpt::Turn_RNG_Draws() == 0u || sink == 0x7fffffff) return false;
		}
		auto const b_when_a_awake = sample_object_stream(inf_b.Value, 0, seed_sleep, tick);
		auto const l_when_a_awake = sample_object_stream(light_1.Value, 9, seed_sleep, tick);
		if (b_when_a_sleeps != b_when_a_awake || l_when_a_sleeps != l_when_a_awake ||
			!RandomState::Equal(Scen->RandomNumber, after_sleep_loop)) {
			std::fprintf(stderr, "Turn RNG object isolation failed on tick %d\n", tick);
			return false;
		}
	}
	return true;
}

struct DerivedBuilding final : BuildingClass {
	using BuildingClass::BuildingClass;
	int Touched = 0;
	void AI() override { ++Touched; }
};

struct DerivedInfantry final : InfantryClass {
	using InfantryClass::InfantryClass;
	int Touched = 0;
	void AI() override { ++Touched; }
};

struct DerivedUnit final : UnitClass {
	using UnitClass::UnitClass;
	int Touched = 0;
	void AI() override { ++Touched; }
};

struct CustomWalkLocomotor final : WalkLocomotionClass {
	boolean STDMETHODCALLTYPE Is_Moving() override { return false; }
};

bool Check_Deep_Idle_Sleep()
{
	Tactical tactical;
	Tactical * const prev_tactical = TacticalMap;
	TacticalMap = &tactical;
	TacticalRect = Rect(-3000, 0, 6000, 3000);
	if (Map.Array.Length() == 0) {
		Map.MapClass::One_Time();
	}
	Map.Set_Map_Dimensions(Rect(0, 0, 36, 36), true, 0, false);

	DSurface dummy_radar(256, 256, true, false);
	DSurface * const prev_radar = Map.RadarSurface;
	Map.RadarSurface = &dummy_radar;

	BSurface cloak_surf(16, 16, 1);
	BSurface * const prev_cloak_surf = CloakingSurface;
	CloakingSurface = &cloak_surf;

	ColorScheme dummy_scheme;
	ColorSchemes.Add(&dummy_scheme);
	MissionControl[MISSION_GUARD].Rate = 0.05;
	MissionControl[MISSION_GUARD].AARate = 0.05;
	MissionControl[MISSION_SLEEP].Rate = 0.1;
	MissionControl[MISSION_HARMLESS].Rate = 0.1;

	Rule->ConditionGreen = 1.0;
	Rule->ConditionYellow = 0.5;
	Rule->ConditionRed = 0.25;
	Rule->RandomAnimateTime = 1.0;
	Rule->RadApplicationDelay = 16;
	Rule->RadLevelMax = 500;
	Rule->RadLevelFactor = 0.1;
	Rule->GuardAreaTargetingDelay = 30;
	Rule->DrainMoneyFrameDelay = 15;
	Rule->SelfHealUnitFrames = 15;
	Rule->SelfHealInfantryFrames = 15;
	Rule->FlashFrameTime = 4;
	Rule->MaxDamage = 1000;
	Rule->VeteranArmor = 1.0;
	Rule->CloakSound = static_cast<VocType>(-1);
	Rule->CloakingStages = 4;
	Rule->CloakDelay = 0.0;

	TestObject<HouseTypeClass> htype;
	TestObject<HouseClass> owner;
	htype.Value->House = static_cast<HousesType>(1);
	htype.Value->ArmorInfantryMult = 1.0;
	htype.Value->ArmorUnitsMult = 1.0;
	htype.Value->ArmorAircraftMult = 1.0;
	htype.Value->ArmorBuildingsMult = 1.0;
	htype.Value->ArmorDefensesMult = 1.0;
	owner.Value->Class = htype.Value;
	owner.Value->HeapID = static_cast<HousesType>(1);
	owner.Value->IsHuman = true;
	owner.Value->IsPlayerControl = true;
	owner.Value->Power = 200;
	owner.Value->Drain = 50;
	PlayerPtr->Class = htype.Value;
	PlayerPtr->HeapID = static_cast<HousesType>(1);

	TestObject<WeaponTypeClass> guard_weapon;
	TestObject<BulletTypeClass> guard_bullet;
	TestObject<WarheadTypeClass> guard_wh;
	guard_weapon.Value->Bullet = guard_bullet.Value;
	guard_weapon.Value->WarheadPtr = guard_wh.Value;
	guard_weapon.Value->Range = 5 * CELL_LEPTON;
	guard_weapon.Value->Attack = 50;
	guard_weapon.Value->Burst = 1;
	guard_weapon.Value->ROF = 30;
	for (int a = 0; a < ARMOR_COUNT; ++a) guard_wh.Value->Modifier[a] = 1.0;
	Rule->RadSiteWarhead = guard_wh.Value;

	auto init_common_techno = [&](TechnoClass * t, TechnoTypeClass * tc, Coord pos) {
		tc->AmbientSound = -1;
		tc->DamageSound = static_cast<VocType>(-1);
		tc->MaxStrength = 200;
		tc->MaxAmmo = -1;
		tc->CanPassiveAquire = true;
		tc->CloakingSpeed = 1;
		t->House = owner.Value;
		t->Strength = tc->MaxStrength;
		t->EstimatedHealth = tc->MaxStrength;
		t->ArmorBias = 1.0;
		t->SetLinkCount(1);
		t->IsActive = true;
		t->IsDown = true;
		t->IsInLimbo = false;
		t->IsInPlayfield = true;
		t->IsDiscoveredByPlayer = true;
		t->CustomSound = -1;
		t->QueuedVoiceIndex = static_cast<unsigned>(-1);
		t->CurrentMission = MISSION_GUARD;
		t->MissionQueue = MISSION_NONE;
		t->SuspendedMission = MISSION_NONE;
		t->Cloak = UNCLOAKED;
		t->Position = pos;
		t->CurrentRanking = t->Veterancy.Remaining_Levels();
		t->Door.End_Count_Down();
		t->Set_Rate(0);
		t->Set_Stage(0);
		t->Set_Step(1);
		t->IdleTimer = 500;
		t->TargetingTimer = 25;
	};

	// Prepare quiescent BuildingClass (+ anims & turret), InfantryClass, and UnitClass pairs.
	TestObject<BuildingTypeClass> btype, turret_btype;
	TestObject<BuildingClass> b_actual, b_expected, bt_actual;
	TestObject<AnimTypeClass> batype;
	TestObject<AnimClass> b_anim, bt_turret_anim;
	for (BuildingTypeClass * bt : {btype.Value, turret_btype.Value}) {
		bt->Size = BSIZE_22;
		bt->WorkingSound = -1;
		bt->NotWorkingSound = -1;
		bt->SuperWeapon = SUPER_NONE;
		bt->ToBuild = RTTI_NONE;
		bt->Level = 1;
	}
	turret_btype.Value->IsTurretEquipped = true;
	batype.Value->ShouldUseCellDrawer = true;

	Coord const b_coord = Coord(Cell(34, 34));
	for (BuildingClass * b : {b_actual.Value, b_expected.Value}) {
		b->AbstractFlags = 3;
		b->Class = btype.Value;
		init_common_techno(b, btype.Value, b_coord);
		b->ID = 501;
		b->LastStrength = b->Strength;
		b->BState = BSTATE_IDLE;
		b->QueueBState = BSTATE_NONE;
		b->IsOn = true;
		b->IsReadyToCommence = true;
		b->WasOnline = b->IsPowerOnline();
		b->Brightness = static_cast<unsigned short>(b->Tinted_Brightness(b->Get_Cell_Ptr()->Brightness));
		b->RadarPos = Map.Coord_To_Radar_Pixel(b->Position, false);
		DetectedType det = DETECTED_NONE;
		b->IsRadarTracked = b->Is_Radar_Visible(det);
	}
	b_anim.Value->AbstractFlags = 2;
	b_anim.Value->Type = batype.Value;
	b_anim.Value->LightConvert = b_actual.Value->GetRemapColour();
	b_anim.Value->TintColor = b_actual.Value->Brightness;
	b_anim.Value->TranslucencyLevel = b_actual.Value->TranslucencyLevel;
	b_actual.Value->Anims[BANIM_ACTIVE_ONE] = b_anim.Value;

	bt_actual.Value->AbstractFlags = 3;
	bt_actual.Value->Class = turret_btype.Value;
	init_common_techno(bt_actual.Value, turret_btype.Value, Coord(Cell(35, 34)));
	bt_actual.Value->ID = 502;
	bt_actual.Value->LastStrength = bt_actual.Value->Strength;
	bt_actual.Value->BState = BSTATE_IDLE;
	bt_actual.Value->QueueBState = BSTATE_NONE;
	bt_actual.Value->IsOn = true;
	bt_actual.Value->IsTurretRotateSoundPlaying = 1;
	bt_actual.Value->PrimaryFacing.Set(DirType(FACING_NE));
	bt_actual.Value->WasOnline = bt_actual.Value->IsPowerOnline();
	bt_actual.Value->Brightness = static_cast<unsigned short>(
		bt_actual.Value->Tinted_Brightness(bt_actual.Value->Get_Cell_Ptr()->Brightness));
	bt_actual.Value->RadarPos = Map.Coord_To_Radar_Pixel(bt_actual.Value->Position, false);
	{
		DetectedType det = DETECTED_NONE;
		bt_actual.Value->IsRadarTracked = bt_actual.Value->Is_Radar_Visible(det);
	}
	bt_turret_anim.Value->AbstractFlags = 2;
	bt_turret_anim.Value->Type = batype.Value;
	bt_turret_anim.Value->LightConvert = bt_actual.Value->GetRemapColour();
	bt_turret_anim.Value->TintColor = bt_actual.Value->Brightness;
	bt_turret_anim.Value->TranslucencyLevel = bt_actual.Value->TranslucencyLevel;
	bt_turret_anim.Value->Animation.Set_Stage(
		TechnoClass::BodyShape[bt_actual.Value->PrimaryFacing.Current().As_Dir32()]);
	bt_turret_anim.Value->Animation.Set_Step(0);
	bt_actual.Value->Anims[BANIM_TURRET] = bt_turret_anim.Value;

	SequenceStruct inf_seq{};
	inf_seq.Sequences[DO_STAND_READY].Count = 1;
	inf_seq.Sequences[DO_STAND_GUARD].Count = 1;
	inf_seq.Sequences[DO_PRONE].Count = 1;
	inf_seq.Sequences[0x1c].Count = 1;
	TestObject<InfantryTypeClass> itype;
	itype.Value->DoControls = &inf_seq;
	itype.Value->Weapons[0].Weapon = guard_weapon.Value;

	TestObject<InfantryClass> i_actual, i_expected;
	Coord const i_coord = Coord(Cell(36, 36));
	for (int k = 0; k < 2; ++k) {
		InfantryClass * inf = k == 0 ? i_actual.Value : i_expected.Value;
		auto * walk = new WalkLocomotionClass;
		inf->AbstractFlags = 7;
		inf->Class = itype.Value;
		init_common_techno(inf, itype.Value, i_coord);
		inf->ID = 601;
		inf->CurrentTube = -1;
		inf->Doing = DO_STAND_READY;
		inf->Fear = static_cast<FearType>(0);
		std::fill(std::begin(inf->Path), std::end(inf->Path), FACING_NONE);
		walk->Link_To_Object(inf);
		inf->Locomotion = static_cast<ILocomotion *>(walk);
		inf->RadarPos = Map.Coord_To_Radar_Pixel(inf->Position, false);
		DetectedType det = DETECTED_NONE;
		inf->IsRadarTracked = inf->Is_Radar_Visible(det);
	}

	TestObject<UnitTypeClass> utype;
	utype.Value->IsTurretEquipped = true;
	utype.Value->Speed = SPEED_TRACK;
	utype.Value->MZone = MZONE_NORMAL;
	utype.Value->Weapons[0].Weapon = guard_weapon.Value;

	TestObject<UnitClass> u_actual, u_expected;
	Coord const u_coord = Coord(Cell(37, 36));
	for (int k = 0; k < 2; ++k) {
		UnitClass * u = k == 0 ? u_actual.Value : u_expected.Value;
		auto * drive = new DriveLocomotionClass;
		u->AbstractFlags = 7;
		u->Class = utype.Value;
		init_common_techno(u, utype.Value, u_coord);
		u->ID = 701;
		u->CurrentTube = -1;
		u->DeathCounter = -1;
		u->FiringSyncDelay = -1;
		u->IsTurretRotateSoundPlaying = 1;
		u->PrimaryFacing.Set(DirType(FACING_E));
		u->SecondaryFacing.Set(DirType(FACING_E));
		u->PrimaryFacing.Set_ROT(8);
		u->SecondaryFacing.Set_ROT(8);
		std::fill(std::begin(u->Path), std::end(u->Path), FACING_NONE);
		drive->Link_To_Object(u);
		drive->Force_New_Slope(u->Get_Cell_Ptr()->Ramp);
		u->Locomotion = static_cast<ILocomotion *>(drive);
		u->RadarPos = Map.Coord_To_Radar_Pixel(u->Position, false);
		DetectedType det = DETECTED_NONE;
		u->IsRadarTracked = u->Is_Radar_Visible(det);
	}

	auto cleanup_fixture = [&]() {
		b_actual.Value->Anims[BANIM_ACTIVE_ONE] = nullptr;
		bt_actual.Value->Anims[BANIM_TURRET] = nullptr;
		for (TechnoClass * t : {
			static_cast<TechnoClass *>(b_actual.Value),
			static_cast<TechnoClass *>(b_expected.Value),
			static_cast<TechnoClass *>(bt_actual.Value),
			static_cast<TechnoClass *>(i_actual.Value),
			static_cast<TechnoClass *>(i_expected.Value),
			static_cast<TechnoClass *>(u_actual.Value),
			static_cast<TechnoClass *>(u_expected.Value)}) {
			t->RadioLinks.Clear();
		}
		i_actual.Value->Locomotion = nullptr;
		i_expected.Value->Locomotion = nullptr;
		u_actual.Value->Locomotion = nullptr;
		u_expected.Value->Locomotion = nullptr;
		utype.Value->DamageParticleSystems.Clear();
		Buildings.Clear();
		Technos.Clear();
		Logic.Clear();
		RadSites.Clear();
		ColorSchemes.Clear();
		PlayerPtr->Class = nullptr;
		CloakingSurface = prev_cloak_surf;
		Map.RadarSurface = prev_radar;
		TacticalMap = prev_tactical;
		MTWorldOpt::Reset_Config_For_Test();
	};

	// Arm MissionClass::Timer cleanly on Frame = 100 with identical RNG seed for actual vs expected pairs.
	Frame = 100;
	b_actual.Value->Anims[BANIM_ACTIVE_ONE] = nullptr;
	Random2Class const arm_seed(13579u);
	auto arm_one = [&](TechnoClass * t) {
		Scen->RandomNumber = arm_seed;
		t->IdleTimer = 500;
		t->Shorten_Mission_Timer();
		t->AI();
		t->TargetingTimer = 40;
	};
	arm_one(b_actual.Value);
	arm_one(b_expected.Value);
	arm_one(bt_actual.Value);
	arm_one(i_actual.Value);
	arm_one(i_expected.Value);
	arm_one(u_actual.Value);
	arm_one(u_expected.Value);

	// Equalize empty FrameTimerClass padding bytes left by stack temporaries during Frame 100 setup.
	auto sync_timer_padding = []<class T>(T * dst, T const * src) {
		std::size_t const mission_timer_off =
			(reinterpret_cast<unsigned char const *>(&src->MissionAccumulateTime) -
			 reinterpret_cast<unsigned char const *>(src)) + sizeof(src->MissionAccumulateTime);
		std::memcpy(reinterpret_cast<unsigned char *>(dst) + mission_timer_off,
			reinterpret_cast<unsigned char const *>(src) + mission_timer_off,
			sizeof(MissionClass) - mission_timer_off);
		std::memcpy(static_cast<StageClass *>(dst), static_cast<StageClass const *>(src), sizeof(StageClass));
		std::memcpy(&dst->IdleTimer, &src->IdleTimer, sizeof(src->IdleTimer));
		std::memcpy(&dst->TargetingTimer, &src->TargetingTimer, sizeof(src->TargetingTimer));
		std::memcpy(&dst->PrimaryFacing, &src->PrimaryFacing, sizeof(src->PrimaryFacing));
		std::memcpy(&dst->SecondaryFacing, &src->SecondaryFacing, sizeof(src->SecondaryFacing));
	};
	sync_timer_padding(b_expected.Value, b_actual.Value);
	sync_timer_padding(i_expected.Value, i_actual.Value);
	sync_timer_padding(u_expected.Value, u_actual.Value);

	MTWorldOpt::Set_Smooth_Scale_Mode(true);
	MTWorldOpt::Set_Turn_RNG_Enabled(true);
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(true);
	MTWorldOpt::Set_Idle_Sleep_Enabled(true);

	auto same_bldg_bytes = [](BuildingClass const * actual, BuildingClass const * expected) {
		std::array<unsigned char, sizeof(BuildingClass)> exp_bytes;
		std::memcpy(exp_bytes.data(), expected, sizeof(BuildingClass));
		std::size_t const links_off =
			reinterpret_cast<unsigned char const *>(&actual->RadioLinks) -
			reinterpret_cast<unsigned char const *>(actual);
		std::memcpy(exp_bytes.data() + links_off, &actual->RadioLinks, sizeof(actual->RadioLinks));
		return std::memcmp(actual, exp_bytes.data(), sizeof(BuildingClass)) == 0;
	};

	auto same_foot_bytes = []<class T>(T const * actual, T const * expected) {
		std::array<unsigned char, sizeof(T)> exp_bytes;
		std::memcpy(exp_bytes.data(), expected, sizeof(T));
		std::size_t const links_off =
			reinterpret_cast<unsigned char const *>(&actual->RadioLinks) -
			reinterpret_cast<unsigned char const *>(actual);
		std::memcpy(exp_bytes.data() + links_off, &actual->RadioLinks, sizeof(actual->RadioLinks));
		std::size_t const loco_off =
			reinterpret_cast<unsigned char const *>(&actual->Locomotion) -
			reinterpret_cast<unsigned char const *>(actual);
		std::memcpy(exp_bytes.data() + loco_off, &actual->Locomotion, sizeof(actual->Locomotion));
		return std::memcmp(actual, exp_bytes.data(), sizeof(T)) == 0;
	};

	// 1. Run 12 skipped ticks (verify=false) and assert bit-exact parity incl. MissionAccumulateTime vs reference AI().
	if (!same_bldg_bytes(b_actual.Value, b_expected.Value) ||
		!same_foot_bytes(i_actual.Value, i_expected.Value) ||
		!same_foot_bytes(u_actual.Value, u_expected.Value)) {
		std::fprintf(stderr, "Pre-loop mismatch before frame 101\n");
		cleanup_fixture();
		return false;
	}
	MTWorldOpt::Set_Verify_Idle_Sleep(false);
	MTWorldOpt::Reset_Stats();
	for (Frame = 101; Frame <= 112; ++Frame) {
		int wake_b = 0, wake_i = 0, wake_u = 0;
		if (!MTWorldOpt::Can_Idle_Sleep(b_actual.Value, wake_b) ||
			!MTWorldOpt::Can_Idle_Sleep(i_actual.Value, wake_i) ||
			!MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake_u)) {
			std::fprintf(stderr, "Expected quiescent objects to sleep on frame %d\n", Frame);
			cleanup_fixture();
			return false;
		}
		b_expected.Value->AI();
		i_expected.Value->AI();
		u_expected.Value->AI();

		MTWorldOpt::Run_Object_AI(b_actual.Value);
		MTWorldOpt::Run_Object_AI(i_actual.Value);
		MTWorldOpt::Run_Object_AI(u_actual.Value);

		if (!same_bldg_bytes(b_actual.Value, b_expected.Value) ||
			!same_foot_bytes(i_actual.Value, i_expected.Value) ||
			!same_foot_bytes(u_actual.Value, u_expected.Value)) {
			std::fprintf(stderr, "Deep Idle_Sleep state diverged from live AI() on frame %d\n", Frame);
			cleanup_fixture();
			return false;
		}
	}
	auto const skip_stats = MTWorldOpt::Get_Stats();
	if (skip_stats.Skipped != 36 || skip_stats.VerificationFailures != 0) {
		cleanup_fixture();
		return false;
	}

	// 2. Run --sleep-check (VerifyIdleSleep=true) across Building (+ anims + turret), Infantry, and Unit via Logic loop.
	b_actual.Value->Anims[BANIM_ACTIVE_ONE] = b_anim.Value;
	MTWorldOpt::Set_Verify_Idle_Sleep(true);
	MTWorldOpt::Reset_Stats();
	for (Frame = 113; Frame <= 122; ++Frame) {
		std::uint32_t const fseed = static_cast<std::uint32_t>(Scen->RandomNumber());
		ObjectClass * const objs[] = {b_actual.Value, bt_actual.Value, i_actual.Value, u_actual.Value};
		for (int idx = 0; idx < 4; ++idx) {
			MTWorldOpt::ScopedTurnRNG const scope(
				&Scen->RandomNumber, fseed, Frame, MTWorldOpt::Make_Peer_Safe_Key(objs[idx], idx));
			MTWorldOpt::Run_Object_AI(objs[idx]);
		}
	}
	auto const verify_stats = MTWorldOpt::Get_Stats();
	if (verify_stats.VerifiedSkips != 40 || verify_stats.VerificationFailures != 0) {
		std::fprintf(stderr, "Deep --sleep-check failed: verified=%llu failures=%llu\n",
			verify_stats.VerifiedSkips, verify_stats.VerificationFailures);
		cleanup_fixture();
		return false;
	}

	// 3. CashProductionTimer == 1 off-by-one wake boundary test.
	Frame = 200;
	b_actual.Value->TargetingTimer = 100;
	b_actual.Value->Shorten_Mission_Timer();
	b_actual.Value->AI();
	b_actual.Value->CashProductionTimer = 5;
	for (Frame = 200; Frame <= 203; ++Frame) {
		int wake = 0;
		if (!MTWorldOpt::Can_Idle_Sleep(b_actual.Value, wake) || wake != 204) {
			std::fprintf(stderr, "CashProductionTimer wake mismatch on frame %d: wake=%d\n", Frame, wake);
			cleanup_fixture();
			return false;
		}
	}
	Frame = 204;
	{
		int wake = 0;
		if (b_actual.Value->CashProductionTimer.Value() != 1 ||
			MTWorldOpt::Can_Idle_Sleep(b_actual.Value, wake)) {
			std::fprintf(stderr, "Building failed to wake at CashProductionTimer == 1\n");
			cleanup_fixture();
			return false;
		}
	}
	b_actual.Value->CashProductionTimer = 0;

	// 4. Immediate same-tick wakeup tests across all mutation hazards.
	Frame = 210;
	for (TechnoClass * t : {
		static_cast<TechnoClass *>(b_actual.Value),
		static_cast<TechnoClass *>(i_actual.Value),
		static_cast<TechnoClass *>(u_actual.Value)}) {
		t->Shorten_Mission_Timer();
		t->AI();
		t->TargetingTimer = 50;
	}
	int wake = 0;
	if (!MTWorldOpt::Can_Idle_Sleep(b_actual.Value, wake) ||
		!MTWorldOpt::Can_Idle_Sleep(i_actual.Value, wake) ||
		!MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake)) {
		cleanup_fixture();
		return false;
	}

	// (a) Power loss wake on BuildingClass.
	btype.Value->IsPowered = true;
	btype.Value->Drain = 50;
	owner.Value->Power = 10;
	owner.Value->Drain = 200;
	bool const woke_power = !MTWorldOpt::Can_Idle_Sleep(b_actual.Value, wake);
	owner.Value->Power = 200;
	owner.Value->Drain = 50;
	btype.Value->Drain = 0;
	btype.Value->IsPowered = false;

	// (b) Damage wake across Building, Infantry, Unit.
	b_actual.Value->Strength -= 1;
	i_actual.Value->Strength -= 1;
	u_actual.Value->Strength -= 1;
	bool const woke_damage = !MTWorldOpt::Can_Idle_Sleep(b_actual.Value, wake) &&
		!MTWorldOpt::Can_Idle_Sleep(i_actual.Value, wake) &&
		!MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	b_actual.Value->Strength = btype.Value->MaxStrength;
	i_actual.Value->Strength = itype.Value->MaxStrength;
	u_actual.Value->Strength = utype.Value->MaxStrength;

	// (c) Order queue, TarCom, and NavCom wakes.
	u_actual.Value->MissionQueue = MISSION_MOVE;
	bool const woke_queue = !MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	u_actual.Value->MissionQueue = MISSION_NONE;

	u_actual.Value->TarCom = b_actual.Value;
	bool const woke_tarcom = !MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	u_actual.Value->TarCom = nullptr;

	i_actual.Value->NavCom = &Map[Cell(38, 36)];
	bool const woke_navcom = !MTWorldOpt::Can_Idle_Sleep(i_actual.Value, wake);
	i_actual.Value->NavCom = nullptr;

	// (d) Turret misalignment wake on turreted UnitClass.
	u_actual.Value->SecondaryFacing.Set(DirType(FACING_W));
	bool const woke_turret = !MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	u_actual.Value->SecondaryFacing.Set(DirType(FACING_E));

	// (e) Opportunity-fire TargetingTimer == 0 wakes armed MISSION_GUARD unit, but NOT MISSION_SLEEP or unarmed unit.
	u_actual.Value->TargetingTimer = 0;
	bool const woke_opp_guard = !MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	u_actual.Value->CurrentMission = MISSION_SLEEP;
	MTWorldOpt::Reset_Stats();
	bool const sleeps_on_mission_sleep = MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	MTWorldOpt::Run_Object_AI(u_actual.Value);
	bool const sleep_mission_verified = MTWorldOpt::Get_Stats().VerificationFailures == 0 &&
		MTWorldOpt::Get_Stats().VerifiedSkips == 1;
	u_actual.Value->CurrentMission = MISSION_GUARD;
	utype.Value->Weapons[0].Weapon = nullptr;
	MTWorldOpt::Reset_Stats();
	bool const sleeps_when_unarmed = MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	MTWorldOpt::Run_Object_AI(u_actual.Value);
	bool const unarmed_verified = MTWorldOpt::Get_Stats().VerificationFailures == 0 &&
		MTWorldOpt::Get_Stats().VerifiedSkips == 1;
	utype.Value->Weapons[0].Weapon = guard_weapon.Value;
	u_actual.Value->TargetingTimer = 50;

	// (f) Radiation wake when RadSites.Count() == 0, while ImmuneToRadiation continues sleeping.
	RadSites.Clear();
	Map[i_actual.Value->Center_Coord().As_Cell()].RadLevel = 100.0;
	Map[u_actual.Value->Center_Coord().As_Cell()].RadLevel = 100.0;
	bool const woke_radiation = RadSites.Count() == 0 &&
		!MTWorldOpt::Can_Idle_Sleep(i_actual.Value, wake) &&
		!MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);

	utype.Value->ImmuneToRadiation = true;
	MTWorldOpt::Reset_Stats();
	bool const immune_sleeps = MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	MTWorldOpt::Run_Object_AI(u_actual.Value);
	bool const immune_verified = MTWorldOpt::Get_Stats().VerificationFailures == 0 &&
		MTWorldOpt::Get_Stats().VerifiedSkips == 1;
	utype.Value->ImmuneToRadiation = false;
	Map[i_actual.Value->Center_Coord().As_Cell()].RadLevel = 0.0;
	Map[u_actual.Value->Center_Coord().As_Cell()].RadLevel = 0.0;

	// (g) Negative zero (-0.0f) rocking float bit-pattern must wake so AngleRotated = +0.0f stays bit-exact.
	u_actual.Value->AngleRotatedSideways = -0.0f;
	bool const woke_neg_zero = !MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	u_actual.Value->AngleRotatedSideways = 0.0f;

	// (h) Shroud uncover in campaign (GAME_NORMAL) wakes undiscovered object immediately.
	Session.Type = GAME_NORMAL;
	u_actual.Value->IsDiscoveredByPlayer = false;
	Map[u_actual.Value->Position.As_Cell()].IsMapped = true;
	Map[u_actual.Value->Position.As_Cell()].IsVisible = true;
	bool const woke_shroud = !MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	u_actual.Value->IsDiscoveredByPlayer = true;

	// (i) End-to-end Logic.AI() tick with sleeping Technos + RNG-drawing object advances Scen->RandomNumber by +1.
	struct RngProbeObject final : ObjectClass {
		using ObjectClass::ObjectClass;
		int Sample = 0;
		void AI() override { Sample = Random_Pick(1, 100000); }
		HRESULT STDMETHODCALLTYPE GetClassID(CLSID *) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE Load(IStream *) override { return S_OK; }
		HRESULT STDMETHODCALLTYPE Save(IStream *, BOOL) override { return S_OK; }
		RTTIType Fetch_RTTI(void) const override { return RTTI_TERRAIN; }
		int Fetch_Object_Size(void) const override { return sizeof(*this); }
	};
	TestObject<RngProbeObject> probe;
	probe.Value->AbstractFlags = 2;
	probe.Value->ID = 909;
	probe.Value->IsActive = true;
	Frame = 211;
	Random2Class pre_logic_rng(314159u), one_step_rng = pre_logic_rng;
	(void)one_step_rng();
	Scen->RandomNumber = pre_logic_rng;
	Logic.Clear();
	Logic.Add(b_actual.Value);
	Logic.Add(i_actual.Value);
	Logic.Add(u_actual.Value);
	Logic.Add(probe.Value);
	MTWorldOpt::Set_Verify_Idle_Sleep(false);
	MTWorldOpt::Reset_Stats();
	int const pre_accum_u = u_actual.Value->MissionAccumulateTime;
	Logic.AI();
	auto const logic_skip_stats = MTWorldOpt::Get_Stats();
	int const probe_sample_when_sleeping = probe.Value->Sample;
	bool const logic_tick_ok =
		logic_skip_stats.Skipped == 3 &&
		logic_skip_stats.VerificationFailures == 0 &&
		u_actual.Value->MissionAccumulateTime == pre_accum_u + 1 &&
		probe_sample_when_sleeping >= 1 &&
		RandomState::Equal(Scen->RandomNumber, one_step_rng);

	// Re-run the exact same Logic.AI() frame with Deep Idle_Sleep disabled: probe draw & post-tick RNG must match!
	Frame = 211;
	Scen->RandomNumber = pre_logic_rng;
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(false);
	Logic.AI();
	bool const logic_rng_isolated =
		probe.Value->Sample == probe_sample_when_sleeping &&
		RandomState::Equal(Scen->RandomNumber, one_step_rng);
	MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(true);
	MTWorldOpt::Set_Verify_Idle_Sleep(true);
	Logic.Clear();

	// (j) Derived subclasses and custom locomotors must be excluded from Deep Idle_Sleep.
	TestObject<DerivedBuilding> d_bldg;
	TestObject<DerivedInfantry> d_inf;
	TestObject<DerivedUnit> d_unit;
	auto * custom_walk = new CustomWalkLocomotor;
	std::memcpy(static_cast<BuildingClass *>(d_bldg.Value), b_expected.Value, sizeof(BuildingClass));
	new (d_bldg.Value) DerivedBuilding(NoInitClass{});
	std::memset(&d_bldg.Value->RadioLinks, 0, sizeof(d_bldg.Value->RadioLinks));
	std::memcpy(static_cast<InfantryClass *>(d_inf.Value), i_expected.Value, sizeof(InfantryClass));
	new (d_inf.Value) DerivedInfantry(NoInitClass{});
	std::memset(&d_inf.Value->RadioLinks, 0, sizeof(d_inf.Value->RadioLinks));
	*reinterpret_cast<ILocomotion **>(&d_inf.Value->Locomotion) = nullptr;
	std::memcpy(static_cast<UnitClass *>(d_unit.Value), u_expected.Value, sizeof(UnitClass));
	new (d_unit.Value) DerivedUnit(NoInitClass{});
	std::memset(&d_unit.Value->RadioLinks, 0, sizeof(d_unit.Value->RadioLinks));
	*reinterpret_cast<ILocomotion **>(&d_unit.Value->Locomotion) = nullptr;

	ILocomotionPtr saved_inf_loco = i_actual.Value->Locomotion;
	custom_walk->Link_To_Object(i_actual.Value);
	i_actual.Value->Locomotion = static_cast<ILocomotion *>(custom_walk);
	bool const custom_excluded = !MTWorldOpt::Can_Idle_Sleep(d_bldg.Value, wake) &&
		!MTWorldOpt::Can_Idle_Sleep(d_inf.Value, wake) &&
		!MTWorldOpt::Can_Idle_Sleep(d_unit.Value, wake) &&
		!MTWorldOpt::Can_Idle_Sleep(i_actual.Value, wake);
	i_actual.Value->Locomotion = saved_inf_loco;
	saved_inf_loco = nullptr;

	// (f2) Radiation damage tick parity across Frame=224 (224 % 16 == 0) with RadSites.Count() == 0.
	bool rad_damage_parity = false;
	{
		RadSites.Clear();
		TestObject<UnitClass> rad_actual, rad_expected;
		Coord const rad_coord = Coord(Cell(39, 36));
		for (int k = 0; k < 2; ++k) {
			UnitClass * u = (k == 0) ? rad_actual.Value : rad_expected.Value;
			auto * drive = new DriveLocomotionClass;
			u->AbstractFlags = 7;
			u->Class = utype.Value;
			init_common_techno(u, utype.Value, rad_coord);
			u->ID = 799;
			u->Flagged = HOUSE_NONE;
			u->CurrentTube = -1;
			u->DeathCounter = -1;
			u->FiringSyncDelay = -1;
			u->IsTurretRotateSoundPlaying = 1;
			u->PrimaryFacing.Set(DirType(FACING_E));
			u->SecondaryFacing.Set(DirType(FACING_E));
			u->PrimaryFacing.Set_ROT(8);
			u->SecondaryFacing.Set_ROT(8);
			std::fill(std::begin(u->Path), std::end(u->Path), FACING_NONE);
			drive->Link_To_Object(u);
			drive->Force_New_Slope(u->Get_Cell_Ptr()->Ramp);
			u->Locomotion = static_cast<ILocomotion *>(drive);
			u->RadarPos = Map.Coord_To_Radar_Pixel(u->Position, false);
			DetectedType det = DETECTED_NONE;
			u->IsRadarTracked = u->Is_Radar_Visible(det);
		}
		Frame = 222;
		arm_one(rad_actual.Value);
		arm_one(rad_expected.Value);
		sync_timer_padding(rad_expected.Value, rad_actual.Value);
		Map[rad_coord.As_Cell()].RadLevel = 100.0;
		bool const pre_ok = same_foot_bytes(rad_actual.Value, rad_expected.Value) &&
			!MTWorldOpt::Can_Idle_Sleep(rad_actual.Value, wake);
		MTWorldOpt::Set_Verify_Idle_Sleep(false);
		for (Frame = 223; Frame <= 225; ++Frame) {
			rad_expected.Value->AI();
			MTWorldOpt::Run_Object_AI(rad_actual.Value);
		}
		std::memcpy(&rad_expected.Value->RadarFlashTimer, &rad_actual.Value->RadarFlashTimer,
			sizeof(rad_actual.Value->RadarFlashTimer));
		rad_damage_parity = pre_ok &&
			RadSites.Count() == 0 &&
			rad_actual.Value->Strength == utype.Value->MaxStrength - 10 &&
			rad_actual.Value->Strength == rad_expected.Value->Strength &&
			same_foot_bytes(rad_actual.Value, rad_expected.Value);
		Map[rad_coord.As_Cell()].RadLevel = 0.0;
		rad_actual.Value->Locomotion = nullptr;
		rad_expected.Value->Locomotion = nullptr;
		rad_actual.Value->RadioLinks.Clear();
		rad_expected.Value->RadioLinks.Clear();
		MTWorldOpt::Set_Verify_Idle_Sleep(true);
	}

	// (k) Full-health damage sparks when Rule->ConditionYellow > 1.0 must wake only when a spark system is present.
	Frame = 230;
	arm_one(u_actual.Value);
	TestObject<ParticleSystemTypeClass> spark_pst;
	spark_pst.Value->BehavesLike = PSYS_BEHAVIOR_SPARK;
	Rule->ConditionYellow = 1.5;
	utype.Value->IsDamageSparks = true;
	utype.Value->DamageParticleSystems.Add(spark_pst.Value);
	bool const woke_full_hp_sparks = !MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	spark_pst.Value->BehavesLike = PSYS_BEHAVIOR_SMOKE;
	MTWorldOpt::Reset_Stats();
	bool const non_spark_sleeps = MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake);
	MTWorldOpt::Run_Object_AI(u_actual.Value);
	bool const non_spark_verified = MTWorldOpt::Get_Stats().VerificationFailures == 0 &&
		MTWorldOpt::Get_Stats().VerifiedSkips == 1;
	utype.Value->DamageParticleSystems.Clear();
	utype.Value->IsDamageSparks = false;
	Rule->ConditionYellow = 0.5;

	// (l) Elevation scan frame guard: flat-ground wake clamps to (Frame | 63) without mispredicting frame 63.
	Frame = 250;
	u_actual.Value->IdleTimer = 500;
	u_actual.Value->Shorten_Mission_Timer();
	u_actual.Value->AI();
	u_actual.Value->TargetingTimer = 100;
	bool const elev_wake_clamped = MTWorldOpt::Can_Idle_Sleep(u_actual.Value, wake) && wake == (250 | 63);
	MTWorldOpt::Reset_Stats();
	for (Frame = 253; Frame <= 258; ++Frame) {
		MTWorldOpt::Run_Object_AI(u_actual.Value);
	}
	bool const elev_cross63_ok = elev_wake_clamped &&
		MTWorldOpt::Get_Stats().VerificationFailures == 0 &&
		MTWorldOpt::Get_Stats().VerifiedSkips == 6;

	// (m) Cloak generator expansion & contraction: awake vs sleep cell CloakedBy and occupant Cloak parity.
	struct CloakTickSnapshot {
		int GenState;
		int Radius;
		CloakType GenCloak;
		CloakType OccCloak;
		std::array<unsigned int, 81> CellMasks;
		bool operator==(CloakTickSnapshot const &) const = default;
	};
	TestObject<BuildingTypeClass> cg_type;
	cg_type.Value->Size = BSIZE_22;
	cg_type.Value->WorkingSound = -1;
	cg_type.Value->NotWorkingSound = -1;
	cg_type.Value->SuperWeapon = SUPER_NONE;
	cg_type.Value->ToBuild = RTTI_NONE;
	cg_type.Value->Level = 1;
	cg_type.Value->IsCloakGenerator = true;
	cg_type.Value->CloakRadiusInCells = 3;
	cg_type.Value->NaturalParticleLocation = COORD_NONE;

	Cell const cg_cell(36, 36);
	Cell const occ_cell(38, 36);
	auto run_cloak_pass = [&](bool enable_deep_sleep, bool verify_mode, std::vector<CloakTickSnapshot> & trace,
		bool & pre_slept, bool & woke_on_expand, bool & post_slept,
		std::uint64_t & pre_skips_out, std::uint64_t & post_skips_out,
		std::uint64_t & verified_out, std::uint64_t & failures_out) {
		for (int dy = -4; dy <= 4; ++dy) {
			for (int dx = -4; dx <= 4; ++dx) {
				Map[cg_cell + Cell(dx, dy)].CloakedBy = 0;
			}
		}
		Map[occ_cell].OccupierPtr = nullptr;

		TestObject<BuildingClass> cg;
		TestObject<UnitClass> occ;
		auto * occ_drive = new DriveLocomotionClass;
		cg.Value->AbstractFlags = 3;
		cg.Value->Class = cg_type.Value;
		init_common_techno(cg.Value, cg_type.Value, Coord(cg_cell));
		cg.Value->ID = 810;
		cg.Value->LastStrength = cg.Value->Strength;
		cg.Value->BState = BSTATE_IDLE;
		cg.Value->QueueBState = BSTATE_NONE;
		cg.Value->IsOn = true;
		cg.Value->IsReadyToCommence = true;
		cg.Value->CloakGeneratorState = 0;
		cg.Value->CurrentCloakRadius = 0;
		cg.Value->TranslucencyLevel = 0;
		cg.Value->WasOnline = cg.Value->IsPowerOnline();
		cg.Value->Brightness = static_cast<unsigned short>(
			cg.Value->Tinted_Brightness(cg.Value->Get_Cell_Ptr()->Brightness));
		cg.Value->RadarPos = Map.Coord_To_Radar_Pixel(cg.Value->Position, false);
		{
			DetectedType det = DETECTED_NONE;
			cg.Value->IsRadarTracked = cg.Value->Is_Radar_Visible(det);
		}

		occ.Value->AbstractFlags = 7;
		occ.Value->Class = utype.Value;
		init_common_techno(occ.Value, utype.Value, Coord(occ_cell));
		occ.Value->ID = 811;
		occ.Value->Flagged = HOUSE_NONE;
		occ.Value->CurrentTube = -1;
		occ.Value->DeathCounter = -1;
		occ.Value->FiringSyncDelay = -1;
		occ.Value->IsTurretRotateSoundPlaying = 1;
		occ.Value->PrimaryFacing.Set(DirType(FACING_E));
		occ.Value->SecondaryFacing.Set(DirType(FACING_E));
		std::fill(std::begin(occ.Value->Path), std::end(occ.Value->Path), FACING_NONE);
		occ_drive->Link_To_Object(occ.Value);
		occ_drive->Force_New_Slope(occ.Value->Get_Cell_Ptr()->Ramp);
		occ.Value->Locomotion = static_cast<ILocomotion *>(occ_drive);
		occ.Value->RadarPos = Map.Coord_To_Radar_Pixel(occ.Value->Position, false);
		{
			DetectedType det = DETECTED_NONE;
			occ.Value->IsRadarTracked = occ.Value->Is_Radar_Visible(det);
		}
		occ.Value->Next = nullptr;
		Map[occ_cell].OccupierPtr = occ.Value;

		Frame = 300;
		arm_one(cg.Value);
		arm_one(occ.Value);
		cg.Value->TargetingTimer = 100;
		occ.Value->TargetingTimer = 100;

		MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(enable_deep_sleep);
		MTWorldOpt::Set_Verify_Idle_Sleep(verify_mode);
		MTWorldOpt::Reset_Stats();
		int local_wake = 0;
		pre_slept = MTWorldOpt::Can_Idle_Sleep(cg.Value, local_wake);

		Logic.Clear();
		Buildings.Clear();
		Technos.Clear();
		Buildings.Add(cg.Value);
		Technos.Add(cg.Value);
		Technos.Add(occ.Value);
		Logic.Add(cg.Value);
		Logic.Add(occ.Value);
		Scen->RandomNumber = Random2Class(654321u);

		auto record_snap = [&]() {
			CloakTickSnapshot snap{};
			snap.GenState = cg.Value->CloakGeneratorState;
			snap.Radius = cg.Value->CurrentCloakRadius;
			snap.GenCloak = cg.Value->Cloak;
			snap.OccCloak = occ.Value->Cloak;
			std::size_t idx = 0;
			for (int dy = -4; dy <= 4; ++dy) {
				for (int dx = -4; dx <= 4; ++dx) {
					snap.CellMasks[idx++] = Map[cg_cell + Cell(dx, dy)].CloakedBy;
				}
			}
			trace.push_back(snap);
		};

		// Quiescent pre-enable frames exercise the real production skip path when verify_mode == false.
		for (Frame = 301; Frame <= 303; ++Frame) {
			Logic.AI();
			record_snap();
		}
		pre_skips_out = MTWorldOpt::Get_Stats().Skipped;

		// Simulate capturing/enabling an already-powered cloak generator (WasOnline == IsPowerOnline()).
		cg.Value->Enable_Cloak_Generator();
		woke_on_expand = !MTWorldOpt::Can_Idle_Sleep(cg.Value, local_wake);

		for (Frame = 304; Frame <= 325; ++Frame) {
			Logic.AI();
			record_snap();
		}
		cg.Value->Disable_Cloak_Generator();
		for (Frame = 326; Frame <= 353; ++Frame) {
			Logic.AI();
			record_snap();
		}
		// Refresh timers after uncloaking finishes and verify quiescent generator takes production skips again.
		cg.Value->TargetingTimer = 100;
		occ.Value->TargetingTimer = 100;
		if (cg.Value->Mission_Timer_Value() < 5) {
			cg.Value->Shorten_Mission_Timer();
			cg.Value->AI();
		}
		if (occ.Value->Mission_Timer_Value() < 5) {
			occ.Value->Shorten_Mission_Timer();
			occ.Value->AI();
		}
		post_slept = enable_deep_sleep ? MTWorldOpt::Can_Idle_Sleep(cg.Value, local_wake) : false;
		std::uint64_t const before_post_skips = MTWorldOpt::Get_Stats().Skipped;
		for (Frame = 354; Frame <= 356; ++Frame) {
			Logic.AI();
			record_snap();
		}
		auto const final_st = MTWorldOpt::Get_Stats();
		post_skips_out = final_st.Skipped - before_post_skips;
		verified_out = final_st.VerifiedSkips;
		failures_out = final_st.VerificationFailures;

		Map[occ_cell].OccupierPtr = nullptr;
		for (int dy = -4; dy <= 4; ++dy) {
			for (int dx = -4; dx <= 4; ++dx) {
				Map[cg_cell + Cell(dx, dy)].CloakedBy = 0;
			}
		}
		occ.Value->Locomotion = nullptr;
		cg.Value->RadioLinks.Clear();
		occ.Value->RadioLinks.Clear();
		Logic.Clear();
		Buildings.Clear();
		Technos.Clear();
	};

	std::vector<CloakTickSnapshot> cloak_awake_trace, cloak_prod_trace, cloak_verify_trace;
	bool pre_awake = false, woke_awake = false, post_awake = false;
	bool pre_prod = false, woke_prod = false, post_prod = false;
	bool pre_ver = false, woke_ver = false, post_ver = false;
	std::uint64_t awake_pre_skips = 0, awake_post_skips = 0, awake_verified = 0, cloak_awake_fail = 0;
	std::uint64_t prod_pre_skips = 0, prod_post_skips = 0, prod_verified = 0, cloak_prod_fail = 0;
	std::uint64_t ver_pre_skips = 0, ver_post_skips = 0, ver_verified = 0, cloak_ver_fail = 0;
	run_cloak_pass(false, false, cloak_awake_trace, pre_awake, woke_awake, post_awake,
		awake_pre_skips, awake_post_skips, awake_verified, cloak_awake_fail);
	run_cloak_pass(true, false, cloak_prod_trace, pre_prod, woke_prod, post_prod,
		prod_pre_skips, prod_post_skips, prod_verified, cloak_prod_fail);
	run_cloak_pass(true, true, cloak_verify_trace, pre_ver, woke_ver, post_ver,
		ver_pre_skips, ver_post_skips, ver_verified, cloak_ver_fail);
	bool saw_occ_cloaked = false;
	bool saw_cells_cloaked = false;
	for (auto const & snap : cloak_prod_trace) {
		if (snap.OccCloak == CLOAKED) saw_occ_cloaked = true;
		for (unsigned int mask : snap.CellMasks) {
			if (mask != 0u) saw_cells_cloaked = true;
		}
	}
	bool const ended_uncloaked = !cloak_prod_trace.empty() &&
		cloak_prod_trace.back().GenState == 0 &&
		cloak_prod_trace.back().Radius == 0 &&
		cloak_prod_trace.back().GenCloak == UNCLOAKED &&
		cloak_prod_trace.back().OccCloak == UNCLOAKED;
	bool const cloak_gen_ok =
		!pre_awake && pre_prod && woke_prod && post_prod &&
		pre_ver && woke_ver && post_ver &&
		prod_pre_skips > 0 && prod_post_skips > 0 && ver_verified > 0 &&
		saw_occ_cloaked && saw_cells_cloaked && ended_uncloaked &&
		cloak_awake_fail == 0 && cloak_prod_fail == 0 && cloak_ver_fail == 0 &&
		cloak_awake_trace == cloak_prod_trace &&
		cloak_awake_trace == cloak_verify_trace;

	cleanup_fixture();
	bool const all_ok = woke_power && woke_damage && woke_queue && woke_tarcom && woke_navcom &&
		woke_turret && woke_opp_guard && sleeps_on_mission_sleep && sleep_mission_verified &&
		sleeps_when_unarmed && unarmed_verified && woke_radiation && rad_damage_parity && immune_sleeps &&
		immune_verified && woke_neg_zero && woke_shroud && logic_tick_ok &&
		logic_rng_isolated && custom_excluded && woke_full_hp_sparks && non_spark_sleeps &&
		non_spark_verified && elev_cross63_ok && cloak_gen_ok;
	if (!all_ok) {
		std::fprintf(stderr,
			"deep flags: pwr=%d dmg=%d q=%d tar=%d nav=%d tur=%d opp=%d msleep=%d/%d unarm=%d/%d rad=%d/%d imm=%d/%d nz=%d shr=%d log=%d/%d cust=%d spk=%d/%d/%d elev=%d clk=%d\n",
			woke_power, woke_damage, woke_queue, woke_tarcom, woke_navcom,
			woke_turret, woke_opp_guard, sleeps_on_mission_sleep, sleep_mission_verified,
			sleeps_when_unarmed, unarmed_verified, woke_radiation, rad_damage_parity, immune_sleeps,
			immune_verified, woke_neg_zero, woke_shroud, logic_tick_ok,
			logic_rng_isolated, custom_excluded, woke_full_hp_sparks, non_spark_sleeps,
			non_spark_verified, elev_cross63_ok, cloak_gen_ok);
	}
	return all_ok;
}

bool Check_Cross_Thread_Attached_Bullet_Index()
{
	ObjectPtrTracker.Clear();
	Anims.Clear();
	Bullets.Clear();
	ParticleSystems.Clear();
	BulletClass::ScalableBullets.Clear();
	ObjectsToDelete.Clear();

	TestObject<BulletTypeClass> btype;
	TestObject<BulletClass> b_main_to_worker, b_worker_to_main, b_worker_dirty_to_main, b_unregistered;
	for (BulletClass * b : {
		b_main_to_worker.Value, b_worker_to_main.Value, b_worker_dirty_to_main.Value, b_unregistered.Value}) {
		b->AbstractFlags = 2;
		b->Class = btype.Value;
		b->Position = COORD_NONE;
	}

	TestObject<AnimClass> a_main_to_worker, a_main_to_worker_2, a_worker_to_main, a_worker_dirty_to_main;
	for (AnimClass * a : {
		a_main_to_worker.Value, a_main_to_worker_2.Value, a_worker_to_main.Value, a_worker_dirty_to_main.Value}) {
		a->AbstractFlags = 2;
		a->IsActive = true;
		a->IsInLimbo = true;
	}

	// Attach two anims on Thread A (main thread), detach both on std::thread B.
	a_main_to_worker.Value->Set_Attached_Bullet(b_main_to_worker.Value);
	a_main_to_worker_2.Value->Set_Attached_Bullet(b_main_to_worker.Value);
	Anims.Add(a_main_to_worker.Value);
	Anims.Add(a_main_to_worker_2.Value);
	Anims.Add(a_worker_to_main.Value);
	Anims.Add(a_worker_dirty_to_main.Value);

	bool worker_detach_ok = false;
	std::thread worker([&]() {
		Detach_This_From_All(b_main_to_worker.Value, true);
		worker_detach_ok =
			a_main_to_worker.Value->AttachedBullet == nullptr &&
			!a_main_to_worker.Value->IsActive &&
			a_main_to_worker_2.Value->AttachedBullet == nullptr &&
			!a_main_to_worker_2.Value->IsActive;

		// Attach on Thread B, plus a transient anim unregistered on Thread B and a dirty-marked swizzled anim.
		a_worker_to_main.Value->Set_Attached_Bullet(b_worker_to_main.Value);

		TestObject<AnimClass> transient_anim;
		transient_anim.Value->AbstractFlags = 2;
		transient_anim.Value->IsActive = true;
		transient_anim.Value->IsInLimbo = true;
		transient_anim.Value->Set_Attached_Bullet(b_unregistered.Value);
		transient_anim.Value->Set_Attached_Bullet(nullptr);

		a_worker_dirty_to_main.Value->AttachedBullet = b_worker_dirty_to_main.Value;
		MTWorldOpt::Mark_Attached_Bullet_Anims_Dirty();
	});
	worker.join();

	// Detach back on Thread A and verify zero missed detach and zero dangling transient pointer access.
	Detach_This_From_All(b_unregistered.Value, true);
	Detach_This_From_All(b_worker_to_main.Value, true);
	Detach_This_From_All(b_worker_dirty_to_main.Value, true);

	bool const main_detach_ok =
		a_worker_to_main.Value->AttachedBullet == nullptr &&
		!a_worker_to_main.Value->IsActive &&
		a_worker_dirty_to_main.Value->AttachedBullet == nullptr &&
		!a_worker_dirty_to_main.Value->IsActive;

	// Reentrant replacement anim attached during Detach() must also be detached, and stuck overrides must terminate.
	struct ReentrantReplacementAnim final : AnimClass {
		using AnimClass::AnimClass;
		AnimClass * Replacement = nullptr;
		bool Spawned = false;
		void Detach(AbstractClass const * target, bool all) override
		{
			AnimClass::Detach(target, all);
			if (Replacement != nullptr && !Spawned && target != nullptr) {
				Spawned = true;
				Replacement->Set_Attached_Bullet(
					const_cast<BulletClass *>(static_cast<BulletClass const *>(target)));
			}
		}
	};
	struct StuckBulletAnim final : AnimClass {
		using AnimClass::AnimClass;
		int Calls = 0;
		AnimClass * UnrelatedToUnregister = nullptr;
		void Detach(AbstractClass const *, bool) override
		{
			++Calls;
			if (UnrelatedToUnregister != nullptr) {
				UnrelatedToUnregister->Set_Attached_Bullet(nullptr);
			}
		}
	};
	struct SurvivingBulletAnim final : AnimClass {
		using AnimClass::AnimClass;
		void Detach(AbstractClass const * target, bool) override
		{
			if (AttachedBullet == target) {
				Set_Attached_Bullet(nullptr);
			}
		}
	};

	TestObject<BulletClass> b_reentrant, b_stuck, b_surviving, b_unrelated, b_many;
	for (BulletClass * b : {
		b_reentrant.Value, b_stuck.Value, b_surviving.Value, b_unrelated.Value, b_many.Value}) {
		b->AbstractFlags = 2;
		b->Class = btype.Value;
		b->Position = COORD_NONE;
	}
	TestObject<ReentrantReplacementAnim> a_reentrant;
	TestObject<AnimClass> a_replacement, a_sibling, a_unrelated;
	TestObject<StuckBulletAnim> a_stuck;
	TestObject<SurvivingBulletAnim> a_surviving;
	for (AnimClass * a : {
		static_cast<AnimClass *>(a_reentrant.Value), a_replacement.Value,
		a_sibling.Value, a_unrelated.Value,
		static_cast<AnimClass *>(a_stuck.Value),
		static_cast<AnimClass *>(a_surviving.Value)}) {
		a->AbstractFlags = 2;
		a->IsActive = true;
		a->IsInLimbo = true;
	}
	a_reentrant.Value->Replacement = a_replacement.Value;
	a_reentrant.Value->Set_Attached_Bullet(b_reentrant.Value);
	Anims.Add(a_reentrant.Value);
	Anims.Add(a_replacement.Value);
	Detach_This_From_All(b_reentrant.Value, true);
	bool const reentrant_ok =
		a_reentrant.Value->Spawned &&
		a_reentrant.Value->AttachedBullet == nullptr &&
		!a_reentrant.Value->IsActive &&
		a_replacement.Value->AttachedBullet == nullptr &&
		!a_replacement.Value->IsActive;

	// Stuck callback unregistering an unrelated anim must be bounded in 1 pass and have its bullet link cleared on final detach.
	a_unrelated.Value->Set_Attached_Bullet(b_unrelated.Value);
	a_stuck.Value->UnrelatedToUnregister = a_unrelated.Value;
	a_stuck.Value->Set_Attached_Bullet(b_stuck.Value);
	a_sibling.Value->Set_Attached_Bullet(b_stuck.Value);
	Anims.Add(a_unrelated.Value);
	Anims.Add(a_stuck.Value);
	Anims.Add(a_sibling.Value);
	Detach_This_From_All(b_stuck.Value, true);
	bool const stuck_bounded_ok =
		a_stuck.Value->Calls == 1 &&
		a_stuck.Value->AttachedBullet == nullptr &&
		a_unrelated.Value->AttachedBullet == nullptr &&
		a_sibling.Value->AttachedBullet == nullptr &&
		!a_sibling.Value->IsActive;

	// Alternating retargeting between two already-registered anims must terminate in 1 callback each and clear dying links.
	struct PingPongBulletAnim final : AnimClass {
		using AnimClass::AnimClass;
		PingPongBulletAnim * Partner = nullptr;
		BulletClass * StandbyBullet = nullptr;
		int Calls = 0;
		void Detach(AbstractClass const * target, bool) override
		{
			++Calls;
			if (target != nullptr && Partner != nullptr) {
				AttachedBullet = StandbyBullet;
				Partner->AttachedBullet = const_cast<BulletClass *>(static_cast<BulletClass const *>(target));
			}
		}
	};
	TestObject<BulletClass> b_pingpong, b_standby;
	for (BulletClass * b : {b_pingpong.Value, b_standby.Value}) {
		b->AbstractFlags = 2;
		b->Class = btype.Value;
		b->Position = COORD_NONE;
	}
	TestObject<PingPongBulletAnim> pp_a, pp_b;
	for (PingPongBulletAnim * pp : {pp_a.Value, pp_b.Value}) {
		pp->AbstractFlags = 2;
		pp->IsActive = true;
		pp->IsInLimbo = true;
		pp->StandbyBullet = b_standby.Value;
	}
	pp_a.Value->Partner = pp_b.Value;
	pp_b.Value->Partner = pp_a.Value;
	pp_a.Value->Set_Attached_Bullet(b_pingpong.Value);
	pp_b.Value->Set_Attached_Bullet(b_standby.Value);
	Anims.Add(pp_a.Value);
	Anims.Add(pp_b.Value);
	Detach_This_From_All(b_pingpong.Value, true);
	bool const pingpong_ok =
		pp_a.Value->Calls == 1 &&
		pp_b.Value->Calls == 1 &&
		pp_a.Value->AttachedBullet == nullptr &&
		pp_b.Value->AttachedBullet == b_standby.Value;
	pp_b.Value->Set_Attached_Bullet(nullptr);

	// Nested same-bullet Detach_This_From_All re-entry must share the active attempted set without re-invoking itself.
	struct NestedReentryBulletAnim final : AnimClass {
		using AnimClass::AnimClass;
		int Calls = 0;
		void Detach(AbstractClass const * target, bool all) override
		{
			++Calls;
			if (target != nullptr && Calls <= 4) {
				Detach_This_From_All(target, all);
			}
		}
	};
	TestObject<BulletClass> b_nested;
	b_nested.Value->AbstractFlags = 2;
	b_nested.Value->Class = btype.Value;
	b_nested.Value->Position = COORD_NONE;
	TestObject<NestedReentryBulletAnim> a_nested;
	TestObject<AnimClass> a_nested_sibling;
	for (AnimClass * a : {static_cast<AnimClass *>(a_nested.Value), a_nested_sibling.Value}) {
		a->AbstractFlags = 2;
		a->IsActive = true;
		a->IsInLimbo = true;
	}
	a_nested.Value->Set_Attached_Bullet(b_nested.Value);
	a_nested_sibling.Value->Set_Attached_Bullet(b_nested.Value);
	Anims.Add(a_nested.Value);
	Anims.Add(a_nested_sibling.Value);
	Detach_This_From_All(b_nested.Value, true);
	bool const nested_reentry_ok =
		a_nested.Value->Calls == 1 &&
		a_nested.Value->AttachedBullet == nullptr &&
		a_nested_sibling.Value->AttachedBullet == nullptr &&
		!a_nested_sibling.Value->IsActive;

	// Surviving anim that remains IsActive must still clear its AttachedBullet pointer.
	a_surviving.Value->Set_Attached_Bullet(b_surviving.Value);
	Anims.Add(a_surviving.Value);
	Detach_This_From_All(b_surviving.Value, false);
	bool const surviving_cleared_ok =
		a_surviving.Value->IsActive &&
		a_surviving.Value->AttachedBullet == nullptr;

	// More than 4,096 ordinary attached anims on one bullet must all drain completely without early cutoff.
	constexpr std::size_t many_count = 4105;
	std::vector<TestObject<AnimClass>> many_anims(many_count);
	for (std::size_t i = 0; i < many_count; ++i) {
		AnimClass * const a = many_anims[i].Value;
		a->AbstractFlags = 2;
		a->IsActive = true;
		a->IsInLimbo = true;
		a->Set_Attached_Bullet(b_many.Value);
		Anims.Add(a);
	}
	Detach_This_From_All(b_many.Value, true);
	bool many_drained_ok = true;
	for (std::size_t i = 0; i < many_count; ++i) {
		if (many_anims[i].Value->AttachedBullet != nullptr || many_anims[i].Value->IsActive) {
			many_drained_ok = false;
			break;
		}
	}

	Anims.Clear();
	Bullets.Clear();
	ObjectsToDelete.Clear();
	ObjectPtrTracker.Clear();
	return worker_detach_ok && main_detach_ok && reentrant_ok &&
		stuck_bounded_ok && pingpong_ok && nested_reentry_ok &&
		surviving_cleared_ok && many_drained_ok;
}

bool Check_Worker_Count_Determinism()
{
	auto active_process_cpus = []() -> unsigned {
		DWORD_PTR proc_mask = 0, sys_mask = 0;
		if (GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask) && proc_mask != 0) {
			unsigned const aff = static_cast<unsigned>(std::popcount(static_cast<std::size_t>(proc_mask)));
			unsigned const hw = std::thread::hardware_concurrency();
			return hw > 0 ? std::min(aff, hw) : aff;
		}
		return std::thread::hardware_concurrency();
	};
	unsigned const available_cpus = active_process_cpus();

	struct SimDigest {
		Random2Class FinalRng{0};
		std::uint64_t Skipped = 0;
		std::uint64_t Verified = 0;
		std::uint64_t Failures = 0;
		std::vector<int> ObjectState;
		std::vector<Plane> CellPlanes;
	};

	auto run_with_workers = [&](int workers, SimDigest & out, bool log_on_failure) -> bool {
		Tactical tactical;
		Tactical * const prev_tactical = TacticalMap;
		TacticalMap = &tactical;
		TacticalRect = Rect(-3000, 0, 6000, 3000);
		if (Map.Array.Length() == 0) {
			Map.MapClass::One_Time();
		}
		Map.Set_Map_Dimensions(Rect(0, 0, 48, 48), true, 0, false);
		Map.LocalRect = Rect(2, 2, 44, 40);
		Map.Fresh_Map();
		Map.*Phase_Field(RedrawPhase{}) = GS_REDRAW_DIRTY;

		DSurface dummy_radar(256, 256, true, false);
		DSurface * const prev_radar = Map.RadarSurface;
		Map.RadarSurface = &dummy_radar;

		ColorScheme dummy_scheme;
		ColorSchemes.Add(&dummy_scheme);

		std::vector<CellClass *> cells;
		std::vector<Cell> valid_cells;
		for (int i = 0; i < Map.Array.Length(); ++i) {
			CellClass * const cell = Map.Array[i];
			if (cell) {
				cells.push_back(cell);
				cell->RadLevel = 0.0;
				cell->CloakedBy = 0;
				cell->OccupierPtr = nullptr;
				if (Map.In_Local_Radar(cell->CellID, true)) {
					valid_cells.push_back(cell->CellID);
					cell->Land = LAND_CLEAR;
					cell->Passability = PASSABLE_LAND;
					Map.CellZones[Map.Get_Cell_Zone_Index(cell->CellID)].Passability = PASSABLE_LAND;
				}
			}
		}
		if (valid_cells.size() < 64) return false;
		Map.Zone_Reset();
		for (int i = SUBZONE_COUNT - 1; i >= 0; --i) {
			Map.SubzoneTracking[i].Clear();
			Map.Reset_Subzone(i);
		}
		Search.Reset();
		Reset_Planes(cells);

		MissionControl[MISSION_GUARD].Rate = 0.05;
		MissionControl[MISSION_GUARD].AARate = 0.05;
		MissionControl[MISSION_HUNT].Rate = 0.02;
		MissionControl[MISSION_HUNT].AARate = 0.02;
		Rule->ConditionGreen = 1.0;
		Rule->ConditionYellow = 0.5;
		Rule->ConditionRed = 0.25;
		Rule->EnemyHouseThreatBonus = 400;
		Rule->RadApplicationDelay = 16;
		Rule->RadLevelMax = 500;
		Rule->RadLevelFactor = 0.1;
		Rule->GuardAreaTargetingDelay = 30;
		Rule->MaxDamage = 1000;
		Rule->VeteranArmor = 1.0;
		Rule->Gravity = 6;
		Rule->ElevationIncrement = 1;
		Rule->ElevationIncrementBonus = 0.5;
		Rule->ElevationBonusCap = 2.0;
		Rule->IsRevealByHeight = false;
		Rule->IsAllyReveal = false;
		Rule->DisabledDisguiseDetectionPercent.Clear();
		for (int i = 0; i < 3; ++i) Rule->DisabledDisguiseDetectionPercent.Add(50);
		for (int speed = 0; speed < SPEED_COUNT; ++speed) Ground[LAND_CLEAR].Cost[speed] = 1.0f;

		TestObject<HouseTypeClass> htypes[2];
		TestObject<HouseClass> houses[2];
		Houses.Clear();
		for (int h = 0; h < 2; ++h) {
			htypes[h].Value->House = static_cast<HousesType>(h);
			htypes[h].Value->ArmorUnitsMult = 1.0;
			htypes[h].Value->ArmorInfantryMult = 1.0;
			htypes[h].Value->ArmorBuildingsMult = 1.0;
			houses[h].Value->Class = htypes[h].Value;
			houses[h].Value->HeapID = static_cast<HousesType>(h);
			houses[h].Value->Enemy = HOUSE_NONE;
			houses[h].Value->IsHuman = (h == 0);
			houses[h].Value->IsPlayerControl = (h == 0);
			houses[h].Value->IsThreatRatingNodeActive = true;
			houses[h].Value->Power = 200;
			houses[h].Value->Drain = 50;
		}
		PlayerPtr = houses[0].Value;

		TestObject<WeaponTypeClass> weapon;
		TestObject<BulletTypeClass> btype;
		TestObject<WarheadTypeClass> wh;
		btype.Value->IsAntiGround = true;
		for (int a = 0; a < ARMOR_COUNT; ++a) wh.Value->Modifier[a] = 1.0;
		weapon.Value->Bullet = btype.Value;
		weapon.Value->WarheadPtr = wh.Value;
		weapon.Value->Burst = 1;
		weapon.Value->Attack = 40;
		weapon.Value->Range = 2 * CELL_LEPTON;
		weapon.Value->ROF = 25;
		weapon.Value->OmniFire = true;

		TestObject<BuildingTypeClass> bldg_type;
		bldg_type.Value->Size = BSIZE_22;
		bldg_type.Value->AmbientSound = -1;
		bldg_type.Value->DamageSound = static_cast<VocType>(-1);
		bldg_type.Value->WorkingSound = -1;
		bldg_type.Value->NotWorkingSound = -1;
		bldg_type.Value->MaxStrength = 300;
		bldg_type.Value->MaxAmmo = -1;
		bldg_type.Value->SuperWeapon = SUPER_NONE;
		bldg_type.Value->ToBuild = RTTI_NONE;
		bldg_type.Value->Level = 1;

		TestObject<UnitTypeClass> unit_type;
		unit_type.Value->AmbientSound = -1;
		unit_type.Value->DamageSound = static_cast<VocType>(-1);
		unit_type.Value->MaxStrength = 250;
		unit_type.Value->MaxAmmo = -1;
		unit_type.Value->IsLegalTarget = true;
		unit_type.Value->CanApproachTarget = true;
		unit_type.Value->CanPassiveAquire = true;
		unit_type.Value->Speed = SPEED_TRACK;
		unit_type.Value->MZone = MZONE_NORMAL;
		unit_type.Value->MovementRestrictedTo = LAND_NONE;
		unit_type.Value->TargetStrengthCoefficient = -200;
		unit_type.Value->TargetEffectivenessCoefficient = -200;
		unit_type.Value->MyEffectivenessCoefficient = 200;
		unit_type.Value->TargetDistanceCoefficient = -10;
		unit_type.Value->Weapons[0].Weapon = weapon.Value;

		SequenceStruct inf_seq{};
		inf_seq.Sequences[DO_STAND_READY].Count = 1;
		inf_seq.Sequences[DO_STAND_GUARD].Count = 1;
		TestObject<InfantryTypeClass> inf_type;
		inf_type.Value->AmbientSound = -1;
		inf_type.Value->DamageSound = static_cast<VocType>(-1);
		inf_type.Value->MaxStrength = 100;
		inf_type.Value->MaxAmmo = -1;
		inf_type.Value->CanPassiveAquire = true;
		inf_type.Value->DoControls = &inf_seq;
		inf_type.Value->Weapons[0].Weapon = weapon.Value;

		struct RngDrawer final : ObjectClass {
			using ObjectClass::ObjectClass;
			std::uint32_t Acc = 0u;
			void AI() override { Acc = Acc * 131u + static_cast<std::uint32_t>(Random_Pick(1, 50000)); }
			HRESULT STDMETHODCALLTYPE GetClassID(CLSID *) override { return E_NOTIMPL; }
			HRESULT STDMETHODCALLTYPE Load(IStream *) override { return S_OK; }
			HRESULT STDMETHODCALLTYPE Save(IStream *, BOOL) override { return S_OK; }
			RTTIType Fetch_RTTI(void) const override { return RTTI_TERRAIN; }
			int Fetch_Object_Size(void) const override { return sizeof(*this); }
		};

		constexpr int hunt_count = 116;
		TestObject<BuildingClass> sleep_bldgs[4];
		TestObject<InfantryClass> sleep_infs[4];
		TestObject<UnitClass> guard_units[4];
		TestObject<UnitClass> hunt_units[hunt_count];
		TestObject<RngDrawer> rng_drawers[3];

		Logic.Clear();
		Technos.Clear();
		Buildings.Clear();
		Units.Clear();
		Infantry.Clear();

		Frame = 400;
		Scen->RandomNumber = Random2Class(90210u);

		for (int i = 0; i < 4; ++i) {
			BuildingClass * b = sleep_bldgs[i].Value;
			b->AbstractFlags = 3;
			b->Class = bldg_type.Value;
			b->ID = 2000 + i;
			b->House = houses[0].Value;
			b->Strength = b->EstimatedHealth = b->LastStrength = bldg_type.Value->MaxStrength;
			b->ArmorBias = 1.0;
			b->SetLinkCount(1);
			b->IsActive = b->IsDown = b->IsInPlayfield = b->IsDiscoveredByPlayer = true;
			b->IsInLimbo = false;
			b->Layer = LAYER_GROUND;
			b->CustomSound = -1;
			b->QueuedVoiceIndex = static_cast<unsigned>(-1);
			b->CurrentMission = MISSION_GUARD;
			b->MissionQueue = b->SuspendedMission = MISSION_NONE;
			b->Cloak = UNCLOAKED;
			b->Position = Coord(valid_cells[(i * 37 + 11) % valid_cells.size()]);
			b->CurrentRanking = b->Veterancy.Remaining_Levels();
			b->Door.End_Count_Down();
			b->Set_Rate(0);
			b->Set_Stage(0);
			b->Set_Step(1);
			b->BState = BSTATE_IDLE;
			b->QueueBState = BSTATE_NONE;
			b->IsOn = b->IsReadyToCommence = true;
			b->WasOnline = b->IsPowerOnline();
			b->Brightness = static_cast<unsigned short>(b->Tinted_Brightness(b->Get_Cell_Ptr()->Brightness));
			b->RadarPos = Map.Coord_To_Radar_Pixel(b->Position, false);
			DetectedType det = DETECTED_NONE;
			b->IsRadarTracked = b->Is_Radar_Visible(det);
			b->Shorten_Mission_Timer();
			b->AI();
			b->TargetingTimer = 60;
			Buildings.Add(b);
			Technos.Add(b);
			Logic.Add(b);
		}

		for (int i = 0; i < 4; ++i) {
			InfantryClass * inf = sleep_infs[i].Value;
			auto * walk = new WalkLocomotionClass;
			inf->AbstractFlags = 7;
			inf->Class = inf_type.Value;
			inf->ID = 2100 + i;
			inf->House = houses[0].Value;
			inf->Strength = inf->EstimatedHealth = inf_type.Value->MaxStrength;
			inf->ArmorBias = 1.0;
			inf->SetLinkCount(1);
			inf->IsActive = inf->IsDown = inf->IsInPlayfield = inf->IsDiscoveredByPlayer = true;
			inf->IsInLimbo = false;
			inf->Layer = LAYER_GROUND;
			inf->CustomSound = -1;
			inf->QueuedVoiceIndex = static_cast<unsigned>(-1);
			inf->CurrentMission = MISSION_GUARD;
			inf->MissionQueue = inf->SuspendedMission = MISSION_NONE;
			inf->Cloak = UNCLOAKED;
			inf->Position = Coord(valid_cells[(i * 41 + 99) % valid_cells.size()]);
			inf->CurrentRanking = inf->Veterancy.Remaining_Levels();
			inf->Door.End_Count_Down();
			inf->Set_Rate(0);
			inf->Set_Stage(0);
			inf->Set_Step(1);
			inf->CurrentTube = -1;
			inf->Doing = DO_STAND_READY;
			inf->Fear = static_cast<FearType>(0);
			std::fill(std::begin(inf->Path), std::end(inf->Path), FACING_NONE);
			walk->Link_To_Object(inf);
			inf->Locomotion = static_cast<ILocomotion *>(walk);
			inf->RadarPos = Map.Coord_To_Radar_Pixel(inf->Position, false);
			DetectedType det = DETECTED_NONE;
			inf->IsRadarTracked = inf->Is_Radar_Visible(det);
			inf->IdleTimer = 500;
			inf->Shorten_Mission_Timer();
			inf->AI();
			inf->TargetingTimer = 60;
			Infantry.Add(inf);
			Technos.Add(inf);
			Logic.Add(inf);
		}

		auto setup_unit = [&](UnitClass * u, int id, HouseClass * h, Cell cell, MissionType mission) {
			auto * drive = new DriveLocomotionClass;
			u->AbstractFlags = 7;
			u->Class = unit_type.Value;
			u->ID = id;
			u->Flagged = HOUSE_NONE;
			u->House = h;
			u->Strength = u->EstimatedHealth = unit_type.Value->MaxStrength;
			u->ArmorBias = 1.0;
			u->SetLinkCount(1);
			u->IsActive = u->IsDown = u->IsInPlayfield = u->IsDiscoveredByPlayer = true;
			u->IsInLimbo = false;
			u->Layer = LAYER_GROUND;
			u->CurrentPath = PATH_NONE;
			u->Ammo = -1;
			u->Arm = 100;
			u->CustomSound = -1;
			u->QueuedVoiceIndex = static_cast<unsigned>(-1);
			u->CurrentMission = mission;
			u->MissionQueue = u->SuspendedMission = MISSION_NONE;
			u->Cloak = UNCLOAKED;
			u->Position = Coord(cell);
			u->CurrentRanking = u->Veterancy.Remaining_Levels();
			u->Door.End_Count_Down();
			u->Set_Rate(0);
			u->Set_Stage(0);
			u->Set_Step(1);
			u->CurrentTube = -1;
			u->DeathCounter = -1;
			u->FiringSyncDelay = -1;
			u->PrimaryFacing.Set(DirType(FACING_E));
			u->SecondaryFacing.Set(DirType(FACING_E));
			std::fill(std::begin(u->Path), std::end(u->Path), FACING_NONE);
			drive->Link_To_Object(u);
			drive->Force_New_Slope(u->Get_Cell_Ptr()->Ramp);
			u->Locomotion = static_cast<ILocomotion *>(drive);
			u->RadarPos = Map.Coord_To_Radar_Pixel(u->Position, false);
			DetectedType det = DETECTED_NONE;
			u->IsRadarTracked = u->Is_Radar_Visible(det);
			u->IdleTimer = 500;
			u->Shorten_Mission_Timer();
			if (mission == MISSION_GUARD) {
				u->AI();
				u->TargetingTimer = 60;
			}
			Units.Add(u);
			Technos.Add(u);
			Logic.Add(u);
		};

		for (int i = 0; i < 4; ++i) {
			Cell const c = valid_cells[(i * 53 + 211) % valid_cells.size()];
			setup_unit(guard_units[i].Value, 2200 + i, houses[0].Value, c, MISSION_GUARD);
			guard_units[i].Value->Arm = 0;
		}
		for (int i = 0; i < hunt_count; ++i) {
			Cell const c = valid_cells[(i * 197 + 309) % valid_cells.size()];
			setup_unit(hunt_units[i].Value, 2300 + i, houses[i % 2].Value, c, MISSION_HUNT);
		}
		for (int i = 0; i < 3; ++i) {
			rng_drawers[i].Value->AbstractFlags = 2;
			rng_drawers[i].Value->ID = 2400 + i;
			rng_drawers[i].Value->IsActive = true;
			Logic.Add(rng_drawers[i].Value);
		}

		auto warm_worker_pool = [&]() {
			if (workers > 1 && available_cpus > 1) {
				std::atomic<unsigned> warm_mask{0};
				for (int attempt = 0; attempt < 16 && (warm_mask.load(std::memory_order_relaxed) & ~1u) == 0u; ++attempt) {
					MTRuntime::Parallel_For(workers * 8, 1, [](int, int, int worker_index, void * ctx) {
						auto * mask = static_cast<std::atomic<unsigned> *>(ctx);
						if (static_cast<unsigned>(worker_index) < 32u) {
							mask->fetch_or(1u << static_cast<unsigned>(worker_index), std::memory_order_relaxed);
						}
						if (worker_index == 0) {
							for (int k = 0; k < 512 && (mask->load(std::memory_order_relaxed) & ~1u) == 0u; ++k) {
								std::this_thread::yield();
							}
						}
					}, &warm_mask);
				}
			}
		};

		MTRuntime::Configure(workers, true, true, true);
		MTRuntime::Set_Force_Parallel_For_Test(workers > 1);
		warm_worker_pool();
		MTCombat::Set_Enabled_For_Test(true);
		MTWorldOpt::Set_Parallel_Sight_Enabled(true);
		MTWorldOpt::Set_Smooth_Scale_Mode(true);
		MTWorldOpt::Set_Turn_RNG_Enabled(true);
		MTWorldOpt::Set_Deep_Idle_Sleep_Enabled(true);
		MTWorldOpt::Set_Idle_Sleep_Enabled(true);
		MTWorldOpt::Set_Verify_Idle_Sleep(false);
		MTWorldOpt::Reset_Stats();

		Scen->RandomNumber = Random2Class(778899u);
		unsigned observed_bg_workers = 0u;
		bool saw_nonzero_target_id = false;
		for (int step = 0; step < 16; ++step) {
			Frame = 401 + step;
			// Re-arm MISSION_HUNT scan eligibility and exercise MTCombat wave workers inside the measured run.
			for (int i = 0; i < hunt_count; ++i) {
				hunt_units[i].Value->TarCom = nullptr;
				hunt_units[i].Value->NavCom = nullptr;
				hunt_units[i].Value->Shorten_Mission_Timer();
			}
			if (observed_bg_workers == 0u) {
				warm_worker_pool();
			}
			Houses.Add(houses[0].Value);
			Houses.Add(houses[1].Value);
			MTCombat::Begin_Wave(Logic, 0);
			observed_bg_workers |= (MTCombat::Last_Wave_Worker_Mask_For_Test() & ~1u);
			for (int i = 0; i < hunt_count; ++i) {
				AbstractClass * const best = hunt_units[i].Value->Greatest_Threat(
					ThreatType(THREAT_GROUND), hunt_units[i].Value->Position, false);
				int const best_id = best ? best->Fetch_ID() : -1;
				if (best_id >= 2000) saw_nonzero_target_id = true;
				out.ObjectState.push_back(best_id);
			}
			MTCombat::End_Wave();
			Houses.Clear();

			Logic.AI();
			Cell const sight_cell = valid_cells[(step * 89 + 400) % valid_cells.size()];
			Map.Sight_From(Coord(sight_cell), 8, PlayerPtr, false, false, false, false);
		}

		// Capture full simulation digest immediately after the measured 16-tick run.
		auto const st = MTWorldOpt::Get_Stats();
		out.FinalRng = Scen->RandomNumber;
		out.Skipped = st.Skipped;
		out.Verified = st.VerifiedSkips;
		out.Failures = st.VerificationFailures;
		for (int i = 0; i < 4; ++i) {
			out.ObjectState.push_back(sleep_bldgs[i].Value->MissionAccumulateTime);
			out.ObjectState.push_back(sleep_infs[i].Value->MissionAccumulateTime);
			out.ObjectState.push_back(guard_units[i].Value->MissionAccumulateTime);
		}
		for (int i = 0; i < hunt_count; ++i) {
			UnitClass const * const u = hunt_units[i].Value;
			out.ObjectState.push_back(u->Position.X);
			out.ObjectState.push_back(u->Position.Y);
			out.ObjectState.push_back(u->Strength);
			out.ObjectState.push_back(u->MissionAccumulateTime);
			out.ObjectState.push_back(u->TarCom ? u->TarCom->Fetch_ID() : -1);
		}
		for (int i = 0; i < 3; ++i) {
			out.ObjectState.push_back(static_cast<int>(rng_drawers[i].Value->Acc));
		}
		out.CellPlanes.reserve(cells.size());
		for (CellClass const * c : cells) out.CellPlanes.emplace_back(*c);

		MTCombat::End_Wave();
		MTRuntime::Set_Force_Parallel_For_Test(false);
		for (int i = Bullets.Count() - 1; i >= 0; --i) {
			BulletClass * const b = Bullets[i];
			if (b != nullptr && b->IsActive && ObjectsToDelete.ID(b) == -1) {
				b->Delete_Me();
			}
		}
		for (int i = Anims.Count() - 1; i >= 0; --i) {
			AnimClass * const a = Anims[i];
			if (a != nullptr && a->IsActive && ObjectsToDelete.ID(a) == -1) {
				a->Delete_Me();
			}
		}
		Process_Deferred_Deletion();
		bool const registries_clean =
			Bullets.Count() == 0 && Anims.Count() == 0 && ObjectsToDelete.Count() == 0;
		for (auto & b : sleep_bldgs) b.Value->RadioLinks.Clear();
		for (auto & inf : sleep_infs) {
			inf.Value->Locomotion = nullptr;
			inf.Value->RadioLinks.Clear();
		}
		for (auto & u : guard_units) {
			u.Value->Locomotion = nullptr;
			u.Value->RadioLinks.Clear();
		}
		for (auto & u : hunt_units) {
			u.Value->Locomotion = nullptr;
			u.Value->RadioLinks.Clear();
		}
		Rule->DisabledDisguiseDetectionPercent.Clear();
		Bullets.Clear();
		Anims.Clear();
		ObjectsToDelete.Clear();
		Logic.Clear();
		Units.Clear();
		Infantry.Clear();
		Buildings.Clear();
		Technos.Clear();
		Houses.Clear();
		ColorSchemes.Clear();
		Map.RadarSurface = prev_radar;
		TacticalMap = prev_tactical;
		MTWorldOpt::Reset_Config_For_Test();
		bool const worker_mask_ok = (workers == 1)
			? (observed_bg_workers == 0u)
			: (available_cpus <= 1 || observed_bg_workers != 0u);
		bool const run_ok = registries_clean && saw_nonzero_target_id && worker_mask_ok &&
			out.Failures == 0 && out.Skipped > 0;
		if (!run_ok && log_on_failure) {
			std::fprintf(stderr,
				"worker_det run(workers=%d cpus=%u) sub-check: registries=%d targets=%d bg_mask=0x%x(ok=%d) failures=%llu skipped=%llu\n",
				workers, available_cpus, registries_clean, saw_nonzero_target_id,
				observed_bg_workers, worker_mask_ok, out.Failures, out.Skipped);
		}
		return run_ok;
	};

	HouseClass * const saved_player = PlayerPtr;
	SimDigest d1, d8;
	bool const ok1 = run_with_workers(1, d1, true);
	bool ok8 = false;
	int const max_attempts = (available_cpus > 1) ? 16 : 1;
	for (int attempt = 0; attempt < max_attempts && !ok8; ++attempt) {
		d8 = SimDigest{};
		ok8 = run_with_workers(8, d8, attempt + 1 == max_attempts);
	}
	PlayerPtr = saved_player;
	if (!ok1 || !ok8) {
		std::fprintf(stderr, "worker_det failed: ok1=%d ok8=%d (cpus=%u)\n", ok1, ok8, available_cpus);
		return false;
	}
	bool const rng_eq = RandomState::Equal(d1.FinalRng, d8.FinalRng);
	bool const skip_eq = (d1.Skipped == d8.Skipped && d1.Verified == d8.Verified && d1.Failures == 0 && d8.Failures == 0);
	bool const obj_eq = (d1.ObjectState == d8.ObjectState);
	bool const cells_eq = (d1.CellPlanes == d8.CellPlanes);
	if (!(rng_eq && skip_eq && obj_eq && cells_eq)) {
		std::fprintf(stderr,
			"worker_det digest mismatch: rng=%d stats=%d(%llu/%llu) objects=%d cells=%d\n",
			rng_eq, skip_eq, d1.Skipped, d8.Skipped, obj_eq, cells_eq);
		return false;
	}
	return true;
}
}

int main(int argc, char ** argv)
{
	TestObject<RulesClass> rules;
	TestObject<ScenarioClass> scenario;
	TestObject<HouseClass> player;
	Rule = rules.Value;
	Scen = scenario.Value;
	PlayerPtr = player.Value;
	Session.Type = GAME_NORMAL;
	bool sleep_check = false;
	for (int i = 1; i < argc; ++i) if (std::string_view(argv[i]) == "--sleep-check") sleep_check = true;
	bool const settings = Check_Settings(sleep_check);
	bool const turn_rng = Check_Turn_RNG_And_Keys();
	bool const sleeping = Check_Terrain(false);
	bool const verified = Check_Terrain(true);
	bool const deep_sleep = Check_Deep_Idle_Sleep();
	bool const sight = Check_Sight();
	bool const sight_fast = Check_Sight_Fast_Paths();
	bool const houses = Check_Shroud_Houses();
	bool const layer_sort = Check_Layer_Sort_Parity();
	bool const detach_fast = Check_Detach_Fast_Paths();
	bool const cross_thread_detach = Check_Cross_Thread_Attached_Bullet_Index();
	bool const create_bullet = Check_Create_Bullet_Parity();
	bool const worker_det = Check_Worker_Count_Determinism();
	MTRuntime::Shutdown();
	Scen = nullptr;
	PlayerPtr = nullptr;
	Rule = nullptr;
	std::printf("settings=%d turn_rng=%d terrain=%d shadow=%d deep_sleep=%d sight=%d sight_fast=%d houses=%d layer=%d detach=%d xthread_detach=%d bullet=%d worker_det=%d\n",
		settings, turn_rng, sleeping, verified, deep_sleep, sight, sight_fast, houses, layer_sort, detach_fast, cross_thread_detach, create_bullet, worker_det);
	return settings && turn_rng && sleeping && verified && deep_sleep && sight && sight_fast && houses &&
		layer_sort && detach_fast && cross_thread_detach && create_bullet && worker_det ? 0 : 1;
}
