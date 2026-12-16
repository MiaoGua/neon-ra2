// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#include "geometry.h"

#include "tracker.h"

#include "_logic.h"
#include "_map.h"
#include "_rules.h"
#include "_tactica.h"
#include "abstract.h"
#include "aircraft.h"
#include "building.h"
#include "infantry.h"
#include "object.h"
#include "partsys.h"
#include "rules.h"
#include "tactical.h"
#include "unit.h"
#include "vector.h"
#ifdef RA2_MODERN_BUILD
#include "alphashp.h"
#include "anim.h"
#include "bullet.h"
#include "bullettype.h"
#include "globals.h"
#include "house.h"
#include "mt_combat.h"
#include "mt_runtime.h"
#include "mt_world_opt.h"
#include "particle.h"
#include "ra2_ext_host.h"
#include "team.h"
#include "techno.h"
#include "vanim.h"

#include <algorithm>
#include <array>
#include <vector>
#endif

#include <typeinfo>

// SYNTHETIC: GAMEMD 0x007250C0 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x007250F0 SYMBOL
// _$E5
// SYNTHETIC: GAMEMD 0x00725110 SYMBOL
// _$E8
// SYNTHETIC: GAMEMD 0x00725130 SYMBOL
// _$E11
// SYNTHETIC: GAMEMD 0x00725150 SYMBOL
// _$E14
// SYNTHETIC: GAMEMD 0x00725170 SYMBOL
// _$E17
// SYNTHETIC: GAMEMD 0x00725190 SYMBOL
// _$E20
// SYNTHETIC: GAMEMD 0x007251D0 SYMBOL
// _$E23
// SYNTHETIC: GAMEMD 0x00725200 SYMBOL
// _$E26
// SYNTHETIC: GAMEMD 0x00725230 SYMBOL
// _$E29
// SYNTHETIC: GAMEMD 0x00725260 SYMBOL
// _$E32
// SYNTHETIC: GAMEMD 0x00725270 SYMBOL
// _$E35
// SYNTHETIC: GAMEMD 0x00725290 SYMBOL
// _$E38
// SYNTHETIC: GAMEMD 0x007252B0 SYMBOL
// _$E47
// SYNTHETIC: GAMEMD 0x007252D0 SYMBOL
// _$E134
DynamicVectorClass<AbstractClass *> ObjectPtrTracker;

// SYNTHETIC: GAMEMD 0x00725310 SYMBOL
// _$E132

// SYNTHETIC: GAMEMD 0x00725350 SYMBOL
// _$E139
DynamicVectorClass<AbstractClass *> AbstractTypePtrTracker;

// SYNTHETIC: GAMEMD 0x00725390 SYMBOL
// _$E137

// SYNTHETIC: GAMEMD 0x007253D0 SYMBOL
// _$E144
DynamicVectorClass<AbstractClass *> TagPtrTracker;

// SYNTHETIC: GAMEMD 0x00725410 SYMBOL
// _$E142

// SYNTHETIC: GAMEMD 0x00725450 SYMBOL
// _$E149
DynamicVectorClass<AbstractClass *> TriggerPtrTracker;

// SYNTHETIC: GAMEMD 0x00725490 SYMBOL
// _$E147

// SYNTHETIC: GAMEMD 0x007254D0 SYMBOL
// _$E154
DynamicVectorClass<AbstractClass *> AnimPtrTracker;

// SYNTHETIC: GAMEMD 0x00725510 SYMBOL
// _$E152

// SYNTHETIC: GAMEMD 0x00725550 SYMBOL
// _$E159
DynamicVectorClass<AbstractClass *> FactoryPtrTracker;

// SYNTHETIC: GAMEMD 0x00725590 SYMBOL
// _$E157

// SYNTHETIC: GAMEMD 0x007255D0 SYMBOL
// _$E164
DynamicVectorClass<AbstractClass *> EventActionPtrTracker;

// SYNTHETIC: GAMEMD 0x00725610 SYMBOL
// _$E162

// SYNTHETIC: GAMEMD 0x00725650 SYMBOL
// _$E169
DynamicVectorClass<AbstractClass *> WaypointPathPtrTracker;

// SYNTHETIC: GAMEMD 0x00725690 SYMBOL
// _$E167

// SYNTHETIC: GAMEMD 0x007256D0 SYMBOL
// _$E174
DynamicVectorClass<AbstractClass *> TeamPtrTracker;

// SYNTHETIC: GAMEMD 0x00725710 SYMBOL
// _$E172

// SYNTHETIC: GAMEMD 0x00725750 SYMBOL
// _$E179
DynamicVectorClass<AbstractClass *> HousePtrTracker;

// SYNTHETIC: GAMEMD 0x00725790 SYMBOL
// _$E177

// SYNTHETIC: GAMEMD 0x007257D0 SYMBOL
// _$E184
DynamicVectorClass<AbstractClass *> NeuronPtrTracker;

// SYNTHETIC: GAMEMD 0x00725810 SYMBOL
// _$E182

// SYNTHETIC: GAMEMD 0x00725850 SYMBOL
// _$E189
DynamicVectorClass<AbstractClass *> ObjectsToDelete;

// SYNTHETIC: GAMEMD 0x00725890 SYMBOL
// _$E187

#include "bomblist.h"
#include "disklaser.h"
#include "foot.h"
#include "kamikaze.h"

void __fastcall Detach_From_Command_List(AbstractClass * target);

static inline bool Is_Object(AbstractClass const * a)
{
	if (a == NULL) return(false);
	unsigned char flag = (a->AbstractFlags >> 1) & 1;
	return(flag != 0);
}

#ifdef RA2_MODERN_BUILD
static bool Native_Ground_Foot_Needs_Detach(AbstractClass const * entry, AbstractClass const * target, bool all)
{
	if (entry == nullptr || entry == target || (entry->AbstractFlags & 2) == 0) {
		return true;
	}

	ObjectClass const * obj = static_cast<ObjectClass const *>(entry);
	bool const is_unit = MTCombat::Is_Native_Unit(*obj);
	if (!is_unit && !MTCombat::Is_Native_Ground_Occupier(*obj)) {
		return true;
	}

	FootClass const * foot = static_cast<FootClass const *>(obj);
	if (foot->Tag == target) {
		return true;
	}
	if (all && foot->RadioLinks.Length() > 0 && foot->HasAnyLink()) {
		return true;
	}
	if (all && foot->Cargo.Is_Something_Attached()) {
		return true;
	}
	if (foot->CaptureManager != NULL || foot->SpawnManager != NULL || foot->TemporalImUsing != NULL
		|| foot->Airstrike != NULL || foot->ParasiteEatingMe != NULL || foot->Disguised) {
		return true;
	}
	if (foot->CurrentTargets.Count() > 0 || foot->AttackedTargets.Count() > 0
		|| foot->NavQueue.Count() > 0 || foot->RouteQueue.Count() > 0) {
		return true;
	}
	void const * const target_ptr = target;
	if (foot->TarCom == target || foot->SuspendedTarCom == target
		|| foot->NavCom == target || foot->SuspendedNavCom == target
		|| foot->ArchiveTarget == target || foot->ArchivedTarget == target
		|| foot->MegaTarget == target || foot->MegaDestination == target
		|| foot->QueueUpToEnter == target || foot->SpawnOwner == target
		|| foot->OriginallyOwnedByHouse == target || foot->MindControlledByHouse == target
		|| static_cast<void const *>(foot->TemporalTargetingMe) == target_ptr || foot->BeingManipulatedBy == target
		|| foot->BunkerLinkedItem == target || foot->DrainTarget == target
		|| foot->DrainingMe == target || foot->Transporter == target
		|| foot->DrainAnim == target || foot->MindControlRingAnim == target
		|| foot->DeployAnim == target || foot->BehindAnim == target
		|| static_cast<void const *>(foot->Wave) == target_ptr || foot->DirectRockerLinkedUnit == target
		|| foot->LocomotorTarget == target || foot->LocomotorSource == target
		|| foot->OldTeam == target || foot->Team == target
		|| foot->Member == target || foot->House == target) {
		return true;
	}
	for (int i = 0; i < 8; ++i) {
		if (foot->ParticleSystems[i] == target) {
			return true;
		}
	}
	if (is_unit) {
		auto const * u = static_cast<UnitClass const *>(foot);
		if (u->FollowingMe == target || static_cast<void const *>(u->Class) == target_ptr) {
			return true;
		}
	} else {
		auto const * inf = static_cast<InfantryClass const *>(foot);
		if (static_cast<void const *>(inf->Class) == target_ptr) {
			return true;
		}
	}
	return false;
}

static void Finish_Fast_Object_Detach(ObjectClass const * obj, bool all)
{
	if (obj->IsAnimAttached) {
		for (int i = 0; i < Anims.Count(); i++) {
			Anims[i]->Detach(obj, all);
		}
	}
	for (int i = 0; i < AlphaShapes.Count(); i++) {
		AlphaShapes[i]->Detach(obj, all);
	}
	for (int i = 0; i < Teams.Count(); i++) {
		Teams[i]->Detach(obj, all);
	}
	if (all && Houses.Count() > 0 && Houses[0] != NULL) {
		RA2ExtHost::Game().Game_Detach(*obj, Frame);
	}
}
#endif
// FUNCTION: GAMEMD 0x007258D0
void Detach_This_From_All(AbstractClass const * target, bool all)
{
	int index = 0;
	RTTIType rtti = target->RTTI;

	if (Map.PendingObjectPtr == target) {
		Map.PendingObjectPtr = NULL;
	}

	if (Map.PendingObject == target) {
		Map.PendingObject = NULL;
		Map.Set_Cursor_Shape(NULL);
	}

	if (rtti == RTTI_PARTICLESYSTEM && target == GasSystem) {
		GasSystem = NULL;
	}
#ifdef RA2_MODERN_BUILD
	if (all && MTWorldOpt::Should_Skip_Self_Detach(target)) {
		return;
	}
#endif

	if (rtti == RTTI_HOUSE) {
		for (index = 0; index < HousePtrTracker.Count(); index++) {
			HousePtrTracker[index]->Detach(target, all);
		}
		Logic.Detach(target, all);
		return;
	}

	if (rtti == RTTI_ANIM) {
		for (index = 0; index < AnimPtrTracker.Count(); index++) {
			AnimPtrTracker[index]->Detach(target, all);
		}
		return;
	}

	if (Is_Object(target)) {
#ifdef RA2_MODERN_BUILD
		ObjectClass const * obj = static_cast<ObjectClass const *>(target);
		switch (rtti) {
			case RTTI_SMUDGE:
			case RTTI_OVERLAY:
				Finish_Fast_Object_Detach(obj, all);
				return;

			case RTTI_PARTICLE: {
				ParticleClass const * particle = static_cast<ParticleClass const *>(obj);
				if (particle->System != NULL && ParticleSystems.ID(particle->System) != -1) {
					particle->System->Detach(target, all);
				}
				Finish_Fast_Object_Detach(obj, all);
				return;
			}

			case RTTI_BULLET: {
				BulletClass const * bullet = static_cast<BulletClass const *>(obj);
				MTWorldOpt::Detach_Attached_Bullet_Anims(bullet, all);
				if (all && bullet->Class != NULL && bullet->Class->Scalable) {
					BulletClass::ScalableBullets.Delete(const_cast<BulletClass *>(bullet));
				}
				for (index = 0; index < Bullets.Count(); index++) {
					Bullets[index]->Detach(target, all);
				}
				for (index = 0; index < ParticleSystems.Count(); index++) {
					ParticleSystems[index]->Detach(target, all);
				}
				Finish_Fast_Object_Detach(obj, all);
				return;
			}

			case RTTI_VOXELANIM: {
				for (index = 0; index < ParticleSystems.Count(); index++) {
					ParticleSystems[index]->Detach(target, all);
				}
				Finish_Fast_Object_Detach(obj, all);
				return;
			}

			case RTTI_PARTICLESYSTEM: {
				ParticleSystemClass const * psys = static_cast<ParticleSystemClass const *>(obj);
				AbstractClass * source = psys->Source_Object();
				if (source != NULL) {
					source->Detach(target, all);
				} else if (Technos.Count() > 0) {
					for (index = 0; index < Technos.Count(); index++) {
						TechnoClass * techno = Technos[index];
						for (int slot = 0; slot < 8; slot++) {
							if (techno->ParticleSystems[slot] == target) {
								techno->ParticleSystems[slot] = NULL;
							}
						}
					}
				} else {
					for (index = 0; index < ObjectPtrTracker.Count(); index++) {
						ObjectPtrTracker[index]->Detach(target, all);
					}
					return;
				}
				Finish_Fast_Object_Detach(obj, all);
				return;
			}

			default:
				break;
		}
		int const count = ObjectPtrTracker.Count();
		static bool in_parallel_detach = false;
		if (count >= 1024 && !MTRuntime::In_Parallel_Region() && MTRuntime::Worker_Count() > 1
			&& !in_parallel_detach) {
			static std::array<std::vector<int>, 16> chunks;
			struct DetachGuard {
				DetachGuard() { in_parallel_detach = true; }
				~DetachGuard() { in_parallel_detach = false; }
			} guard;

			int const num_chunks = (std::min)(16, (std::max)(1, count / 512));
			int const chunk_size = count / num_chunks;
			int const remainder = count % num_chunks;
			MTRuntime::Parallel_For(num_chunks, 1, [&](int c0, int c1, int) {
				for (int c = c0; c < c1; ++c) {
					int const begin = c * chunk_size + (std::min)(c, remainder);
					int const end = begin + chunk_size + (c < remainder ? 1 : 0);
					auto & chunk = chunks[c];
					chunk.clear();
					for (int i = begin; i < end; ++i) {
						if (Native_Ground_Foot_Needs_Detach(ObjectPtrTracker[i], target, all)) {
							chunk.push_back(i);
						}
					}
				}
			});

			// A tracker resize invalidates the remaining pre-filtered indices.
			int resume_index = -1;
			for (int c = 0; c < num_chunks && resume_index < 0; ++c) {
				for (int idx : chunks[c]) {
					if (ObjectPtrTracker.Count() != count) {
						resume_index = idx;
						break;
					}
					ObjectPtrTracker[idx]->Detach(target, all);
					if (ObjectPtrTracker.Count() != count) {
						resume_index = idx + 1;
						break;
					}
				}
			}
			if (resume_index >= 0) {
				for (index = resume_index; index < ObjectPtrTracker.Count(); ++index) {
					ObjectPtrTracker[index]->Detach(target, all);
				}
			}
		} else {
			for (index = 0; index < ObjectPtrTracker.Count(); index++) {
				if (Native_Ground_Foot_Needs_Detach(ObjectPtrTracker[index], target, all)) {
					ObjectPtrTracker[index]->Detach(target, all);
				}
			}
		}
#else
		for (index = 0; index < ObjectPtrTracker.Count(); index++) {
			ObjectPtrTracker[index]->Detach(target, all);
		}
#endif
		BombListInstance.PointerGotInvalid((AbstractClass *)target);
		KamikazeInstance.Remove((AbstractClass *)target);
		for (index = DiskLasers.Count() - 1; index >= 0; index--) {
			DiskLasers[index]->PointerGotInvalid((AbstractClass *)target);
		}
		if (rtti == RTTI_INFANTRY || rtti == RTTI_UNIT || rtti == RTTI_AIRCRAFT) {
			AircraftTracker.PointerGotInvalid((AbstractClass *)target);
		}
		Detach_From_Command_List((AbstractClass *)target);
		if (TacticalMap != NULL) {
			TacticalMap->Detach(target, true);
		}
		Logic.Detach(target, all);
		return;
	}

	if (target->As_AbstractTypeClass() != NULL) {
		for (index = 0; index < AbstractTypePtrTracker.Count(); index++) {
			AbstractTypePtrTracker[index]->Detach(target, all);
		}
		Rule->Detach(target, all);
		return;
	}

	switch (rtti)
	{
		case RTTI_TAG:
			for (index = 0; index < TagPtrTracker.Count(); index++) {
				TagPtrTracker[index]->Detach(target, all);
			}
			Map.Detach(target, true);
			Logic.Detach(target, all);
			break;

		case RTTI_TRIGGER:
			for (index = 0; index < TriggerPtrTracker.Count(); index++) {
				TriggerPtrTracker[index]->Detach(target, all);
			}
			break;

		case RTTI_FACTORY:
			for (index = 0; index < FactoryPtrTracker.Count(); index++) {
				FactoryPtrTracker[index]->Detach(target, all);
			}
			Map.Detach(target, true);
			break;

		case RTTI_EVENT:
		case RTTI_ACTION:
			for (index = 0; index < EventActionPtrTracker.Count(); index++) {
				EventActionPtrTracker[index]->Detach(target, all);
			}
			break;

		case RTTI_WAYPOINT:
			for (index = 0; index < WaypointPathPtrTracker.Count(); index++) {
				WaypointPathPtrTracker[index]->Detach(target, all);
			}
			break;

		case RTTI_TEAM:
			for (index = 0; index < TeamPtrTracker.Count(); index++) {
				TeamPtrTracker[index]->Detach(target, all);
			}
			break;

		case RTTI_NEURON:
			for (index = 0; index < NeuronPtrTracker.Count(); index++) {
				NeuronPtrTracker[index]->Detach(target, all);
			}
			break;
	}
}

// FUNCTION: GAMEMD 0x00725C70
void Process_Deferred_Deletion(void)
{
	int index = 0;
	while (index < ObjectsToDelete.Count()) {
		AbstractClass *obj = ObjectsToDelete[index];
		if (obj->Is_Inactive()) {
			while (true) {
				if (!ObjectsToDelete.Delete(obj)) {
					break;
				}
			}
			if (obj->Release()) {
				if (typeid(BuildingClass) == typeid(*obj)
				 || typeid(UnitClass) == typeid(*obj)
				 || typeid(InfantryClass) == typeid(*obj)
				 || typeid(AircraftClass) == typeid(*obj)) {
					((ObjectClass *)obj)->IsActive = true;
				}
				delete obj;
			}
		} else {
			++index;
		}
	}
}
