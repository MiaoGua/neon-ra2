// SPDX-License-Identifier: MIT

#include "always.h"
#include "mt_world_opt.h"
#include "mt_runtime.h"
#include "_map.h"
#include "_rect.h"
#include "_rules.h"
#include "_tactica.h"
#include "cell.h"
#include "aircraft.h"
#include "alphashp.h"
#include "anim.h"
#include "animtype.h"
#include "building.h"
#include "builtype.h"
#include "bullet.h"
#include "bullettype.h"
#include "globals.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "ini.h"
#include "inline.h"
#include "layer.h"
#include "overlay.h"
#include "particle.h"
#include "partsys.h"
#include "rules.h"
#include "scenario.h"
#include "session.h"
#include "smudge.h"
#include "tactical.h"
#include "terrain.h"
#include "tracker.h"
#include "unit.h"
#include "vanim.h"
#include "warhead.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>
#include <string_view>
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
	INIClass ini;
	ini.Put_Bool("MultiThreading", "EnableIdleSleep", false);
	ini.Put_Bool("MultiThreading", "VerifyIdleSleep", true);
	ini.Put_Bool("MultiThreading", "EnableParallelSight", false);
	MTWorldOpt::Configure_From_INI(ini);
	if (MTWorldOpt::Is_Idle_Sleep_Enabled() || !MTWorldOpt::Is_Verify_Idle_Sleep() ||
		MTWorldOpt::Is_Parallel_Sight_Enabled()) return false;
	INIClass defaults;
	MTWorldOpt::Configure_From_INI(defaults);
	return MTWorldOpt::Is_Idle_Sleep_Enabled() && MTWorldOpt::Is_Verify_Idle_Sleep() == sleep_check &&
		MTWorldOpt::Is_Parallel_Sight_Enabled();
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
	bool const sleeping = Check_Terrain(false);
	bool const verified = Check_Terrain(true);
	bool const sight = Check_Sight();
	bool const sight_fast = Check_Sight_Fast_Paths();
	bool const houses = Check_Shroud_Houses();
	bool const layer_sort = Check_Layer_Sort_Parity();
	bool const detach_fast = Check_Detach_Fast_Paths();
	bool const create_bullet = Check_Create_Bullet_Parity();
	MTRuntime::Shutdown();
	Scen = nullptr;
	PlayerPtr = nullptr;
	Rule = nullptr;
	std::printf("settings=%d terrain=%d shadow=%d sight=%d sight_fast=%d houses=%d layer=%d detach=%d bullet=%d\n",
		settings, sleeping, verified, sight, sight_fast, houses, layer_sort, detach_fast, create_bullet);
	return settings && sleeping && verified && sight && sight_fast && houses && layer_sort && detach_fast && create_bullet ? 0 : 1;
}
