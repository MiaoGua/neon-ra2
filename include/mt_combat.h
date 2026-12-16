// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#ifdef RA2_MODERN_BUILD

#include "coord.h"
#include "rtti.hh"
#include "threat.hh"
#include <float.h>

class AbstractClass;
class LogicClass;
class ObjectClass;
class TechnoClass;
struct ILocomotion;

namespace MTCombat {
	bool Enabled();
	void Set_Enabled_For_Test(bool enabled);
	void Begin_Wave(LogicClass & logic, int first);
	void End_Wave();
	void Invalidate_Wave();
	void Before_Logic_Object(ObjectClass * object);
	void After_Logic_Object(ObjectClass * object);
	void Notify_Target_Mutated(TechnoClass const * target);
	void Notify_Target_Mutated_Damage(TechnoClass const * target, AbstractClass const * prev_tarcom);
	bool Is_Wave_Clean_For_Test();
	unsigned long long Validation_Passes_For_Test();
	unsigned long long Pruned_Buckets_For_Test();
	unsigned Last_Wave_Worker_Mask_For_Test();
	constexpr int WaveSize = 128;

	class LogicScope {
	public:
		LogicScope();
		~LogicScope();
		LogicScope(LogicScope const &) = delete;
		LogicScope & operator=(LogicScope const &) = delete;

	private:
		bool Previous;
	};

	RTTIType Native_Kind(TechnoClass const & object);
	bool Is_Native_Unit(AbstractClass const & object);
	bool Is_Native_Cell(AbstractClass const & object);
	bool Is_Native_Ground_Occupier(ObjectClass const & object);
	bool Has_Drive_Locomotor(ILocomotion const * locomotor);
	bool Has_Walk_Locomotor(ILocomotion const * locomotor);
	bool Scan_Ground(TechnoClass const & source, ThreatType method, int mask, int zone, Coord const & coord,
		bool onlyenemy, bool controlled, ObjectClass const *& bestobject, int & bestval);
}

struct MTApproachPrediction {
	static constexpr int Rings = 12, Angles = 25;
	int TargetX, TargetY, Direction, Range{};
	unsigned FPControl;
	Cell Positions[Rings][Angles];
};

namespace MTCombat {
#ifdef _M_IX86
	constexpr unsigned PredictionFPMask = _MCW_RC | _MCW_DN | _MCW_PC;
#else
	constexpr unsigned PredictionFPMask = _MCW_RC | _MCW_DN;
#endif
	void Predict_Approach(MTApproachPrediction & out, Coord const & source, Coord const & target, int weapon_range);
	MTApproachPrediction const * Approach_For(TechnoClass const & source);
	unsigned long long Approach_Hits_For_Test();
}

#endif
