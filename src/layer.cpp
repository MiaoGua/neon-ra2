// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#include "geometry.h"
#include "layer.h"
#include "swizzle.h"
#ifdef RA2_MODERN_BUILD
#include "aircraft.h"
#include "anim.h"
#include "blight.h"
#include "building.h"
#include "builtype.h"
#include "bullet.h"
#include "infantry.h"
#include "object.h"
#include "overlay.h"
#include "particle.h"
#include "partsys.h"
#include "smudge.h"
#include "terrain.h"
#include "unit.h"
#include "vanim.h"
#include "wave.h"
#include <atomic>
#include <cstddef>
#include <cstring>
#include <typeinfo>
#include <xmmintrin.h>
#endif

// SYNTHETIC: GAMEMD 0x005517A0 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x005517D0 SYMBOL
// _$E5
// SYNTHETIC: GAMEMD 0x005517F0 SYMBOL
// _$E8
// SYNTHETIC: GAMEMD 0x00551810 SYMBOL
// _$E11
// SYNTHETIC: GAMEMD 0x00551830 SYMBOL
// _$E14
// SYNTHETIC: GAMEMD 0x00551850 SYMBOL
// _$E17
// SYNTHETIC: GAMEMD 0x00551870 SYMBOL
// _$E20
// SYNTHETIC: GAMEMD 0x005518B0 SYMBOL
// _$E23
// SYNTHETIC: GAMEMD 0x005518E0 SYMBOL
// _$E26
// SYNTHETIC: GAMEMD 0x00551910 SYMBOL
// _$E29
// SYNTHETIC: GAMEMD 0x00551940 SYMBOL
// _$E32
// SYNTHETIC: GAMEMD 0x00551950 SYMBOL
// _$E35
// SYNTHETIC: GAMEMD 0x00551970 SYMBOL
// _$E38
// SYNTHETIC: GAMEMD 0x00551990 SYMBOL
// _$E47

// FUNCTION: GAMEMD 0x005519B0
bool LayerClass::Submit(ObjectClass const * object, bool sort)
{
	if (sort) {
		return((Sorted_Add(object)) != false);
	}
	return(Add((ObjectClass *)object) != false);
}

#ifdef RA2_MODERN_BUILD
namespace {

std::atomic<void const *> vt_unit{nullptr};
std::atomic<void const *> vt_infantry{nullptr};
std::atomic<void const *> vt_terrain{nullptr};
std::atomic<void const *> vt_aircraft{nullptr};
std::atomic<void const *> vt_partsys{nullptr};
std::atomic<void const *> vt_vanim{nullptr};
std::atomic<void const *> vt_blight{nullptr};
std::atomic<void const *> vt_wave{nullptr};
std::atomic<void const *> vt_bullet{nullptr};
std::atomic<void const *> vt_particle{nullptr};
std::atomic<void const *> vt_smudge{nullptr};
std::atomic<void const *> vt_overlay{nullptr};
std::atomic<void const *> vt_building{nullptr};
std::atomic<void const *> vt_anim{nullptr};

inline bool Is_Direct_Position_Vtable(void const * vtable)
{
	return vtable == vt_unit.load(std::memory_order_relaxed)
		|| vtable == vt_infantry.load(std::memory_order_relaxed)
		|| vtable == vt_terrain.load(std::memory_order_relaxed)
		|| vtable == vt_aircraft.load(std::memory_order_relaxed)
		|| vtable == vt_partsys.load(std::memory_order_relaxed)
		|| vtable == vt_vanim.load(std::memory_order_relaxed)
		|| vtable == vt_blight.load(std::memory_order_relaxed)
		|| vtable == vt_wave.load(std::memory_order_relaxed)
		|| vtable == vt_bullet.load(std::memory_order_relaxed)
		|| vtable == vt_particle.load(std::memory_order_relaxed)
		|| vtable == vt_smudge.load(std::memory_order_relaxed)
		|| vtable == vt_overlay.load(std::memory_order_relaxed);
}

int Resolve_And_Eval_Sort_Y(ObjectClass const * obj, void const * vtable)
{
	// Cache only exact native vtables so derived overrides fall back to virtual Sort_Y.
	std::type_info const & ti = typeid(*obj);
	if (&ti == &typeid(UnitClass)) { vt_unit.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(InfantryClass)) { vt_infantry.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(TerrainClass)) { vt_terrain.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(AircraftClass)) { vt_aircraft.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(ParticleSystemClass)) { vt_partsys.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(VoxelAnimClass)) { vt_vanim.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(BuildingLightClass)) { vt_blight.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(WaveClass)) { vt_wave.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(BulletClass)) { vt_bullet.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(ParticleClass)) { vt_particle.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(SmudgeClass)) { vt_smudge.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(OverlayClass)) { vt_overlay.store(vtable, std::memory_order_relaxed); return obj->Position.Y + obj->Position.X; }
	if (&ti == &typeid(AnimClass)) { vt_anim.store(vtable, std::memory_order_relaxed); return obj->Sort_Y(); }
	if (&ti == &typeid(BuildingClass)) { vt_building.store(vtable, std::memory_order_relaxed); return obj->Sort_Y(); }
	return obj->Sort_Y();
}

inline int Fast_Sort_Y(ObjectClass const * obj)
{
	void const * vtable;
	std::memcpy(&vtable, obj, sizeof(vtable));
	if (Is_Direct_Position_Vtable(vtable)) {
		return obj->Position.Y + obj->Position.X;
	}
	if (vtable == vt_anim.load(std::memory_order_relaxed)) {
		AnimClass const * anim = static_cast<AnimClass const *>(obj);
		ObjectClass const * owner = anim->OwnerObject;
		if (owner == NULL) {
			return (anim->Position.Y + anim->Position.X) + anim->YSortAdjust;
		}
		void const * owner_vt;
		std::memcpy(&owner_vt, owner, sizeof(owner_vt));
		if (Is_Direct_Position_Vtable(owner_vt)) {
			return ((owner->Position.Y + anim->Position.Y) + (owner->Position.X + anim->Position.X)) + anim->YSortAdjust;
		}
		return anim->Sort_Y();
	}
	if (vtable == vt_building.load(std::memory_order_relaxed)) {
		BuildingClass const * bldg = static_cast<BuildingClass const *>(obj);
		if (bldg->Class != NULL) {
			int const y = (bldg->Position.Y - (CELL_LEPTON / 2)) + (bldg->Position.X - (CELL_LEPTON / 2));
			return y + (bldg->Class->IsTurretAnimAVoxel != 0 ? 32 : 0) - (bldg->Class->IsGate != 0 ? 16 : 0);
		}
		return bldg->Sort_Y();
	}
	return Resolve_And_Eval_Sort_Y(obj, vtable);
}

inline void Prefetch_Layer_Object(ObjectClass const * obj)
{
	char const * base = reinterpret_cast<char const *>(obj);
	_mm_prefetch(base, _MM_HINT_T0);
	_mm_prefetch(base + offsetof(ObjectClass, Position), _MM_HINT_T0);
}

}
#endif
// FUNCTION: GAMEMD 0x00551A30
void LayerClass::Sort(void)
{
#ifdef RA2_MODERN_BUILD
	int const count = Count();
	if (count <= 1) {
		return;
	}
	ObjectClass ** data = &Vector[0];
	ObjectClass * prev = data[0];
	int prev_y = Fast_Sort_Y(prev);
	for (int index = 0; index < count - 1; index++) {
		if (index + 5 < count) {
			Prefetch_Layer_Object(data[index + 5]);
		}
		ObjectClass * curr = data[index + 1];
		int const curr_y = Fast_Sort_Y(curr);
		if (curr_y < prev_y) {
			data[index + 1] = prev;
			data[index] = curr;
		} else {
			prev = curr;
			prev_y = curr_y;
		}
	}
#else
	for (int index = 0; index < Count()-1; index++) {
		ObjectClass *o1 = (*this)[index+1];
		ObjectClass *o2 = (*this)[index];
		int t1 = o1->Sort_Y();
		int t2 = o2->Sort_Y();
		if (t1 < t2) {
			(*this)[index+1] = o2;
			(*this)[index] = o1;
		}
	}
#endif
}

// FUNCTION: GAMEMD 0x00551A90
int LayerClass::Sorted_Add(ObjectClass const * const object)
{
	if (ActiveCount >= Length()) {
		if ((IsAllocated || !VectorMax) && GrowthStep > 0) {
			if (!Resize(Length() + GrowthStep)) {
				return(false);
			}
		} else {
			return(false);
		}
	}

	int index;
#ifdef RA2_MODERN_BUILD
	ObjectClass ** data = &Vector[0];
	int const obj_y = Fast_Sort_Y(object);
	for (index = 0; index < ActiveCount; index++) {
		if (index + 4 < ActiveCount) {
			Prefetch_Layer_Object(data[index + 4]);
		}
		if (Fast_Sort_Y(data[index]) > obj_y) {
			break;
		}
	}

	if (index < ActiveCount) {
		std::memmove(&data[index + 1], &data[index], static_cast<std::size_t>(ActiveCount - index) * sizeof(ObjectClass *));
	}
	data[index] = (ObjectClass *)object;
#else
	for (index = 0; index < ActiveCount; index++) {
		if ((*(*this)[index]) > (*object)) {
			break;
		}
	}

	for (int i = ActiveCount-1; i >= index; i--) {
		(*this)[i+1] = (*this)[i];
	}
	(*this)[index] = (ObjectClass *)object;
#endif
	ActiveCount++;
	return(true);
}

// FUNCTION: GAMEMD 0x00551B20
HRESULT LayerClass::Save(IStream * stream)
{
	if (stream == NULL) {
		return(E_POINTER);
	}

	int count = Count();

	HRESULT result = stream->Write(&count, sizeof(count), NULL);
	if (SUCCEEDED(result)) {
		for (int index = 0; index < count; index++) {
#ifdef RA2_MODERN_BUILD
			result = stream->Write(&Vector[index], sizeof(Vector[index]), NULL);
#else
			result = stream->Write(&Vector[index], sizeof(int), NULL);
#endif
			if (FAILED(result)) {
				return(result);
			}
		}
		return(S_OK);
	}
	return(result);
}

// FUNCTION: GAMEMD 0x00551B90
HRESULT LayerClass::Load(IStream * stream)
{
	if (stream == NULL) {
		return(E_POINTER);
	}

	int count = 0;
	ObjectClass *obj;

	HRESULT result = stream->Read(&count, sizeof(count), NULL);
	if (SUCCEEDED(result)) {
		int index;
		for (index = 0; index < count; index++) {
			result = stream->Read(&obj, sizeof(obj), NULL);
			if (FAILED(result)) {
				return(result);
			}
			Add(obj);
		}

		for (index = 0; index < count; index++) {
			Swizzle_Pointer(&Vector[index]);
		}

		return(S_OK);
	}
	return(result);
}
