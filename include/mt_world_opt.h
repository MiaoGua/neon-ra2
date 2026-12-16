// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifdef RA2_MODERN_BUILD

#include <cstdint>
#include <span>

class AbstractClass;
class AnimClass;
class BulletClass;
class INIClass;
class LogicClass;
class ObjectClass;
class HouseClass;
class Random2Class;

class MTWorldOpt
{
public:
	struct TickRunConfig {
		bool IdleSleepEnabled;
		bool DeepIdleSleepActive;
		bool VerifyIdleSleep;
		bool TurnRngActive;
		bool HasTerrains;
	};

	struct Stats {
		std::uint64_t Skipped;
		std::uint64_t VerifiedSkips;
		std::uint64_t VerificationFailures;
	};

	struct SightOffset {
		signed char X, Y;
		unsigned short SourceIndex;
	};

	struct TurnStreamState {
		Random2Class const * Target;
		std::uint64_t State;
		std::uint32_t Draws;
	};

	class ScopedSkipSelfDetach
	{
	public:
		explicit ScopedSkipSelfDetach(AbstractClass const * target) noexcept;
		~ScopedSkipSelfDetach() noexcept;
		ScopedSkipSelfDetach(ScopedSkipSelfDetach const &) = delete;
		ScopedSkipSelfDetach & operator=(ScopedSkipSelfDetach const &) = delete;
	private:
		AbstractClass const * Previous;
	};

	class ScopedTurnRNG
	{
	public:
		ScopedTurnRNG(Random2Class const * target, std::uint32_t frame_seed, int frame, std::uint64_t object_key) noexcept;
		~ScopedTurnRNG() noexcept;
		ScopedTurnRNG(ScopedTurnRNG const &) = delete;
		ScopedTurnRNG & operator=(ScopedTurnRNG const &) = delete;
	private:
		TurnStreamState Previous;
	};

	static void Configure_From_INI(INIClass const & ini);
	static void Reset_Config_For_Test(void) noexcept;
	static void Set_Idle_Sleep_Enabled(bool enabled);
	static bool Is_Idle_Sleep_Enabled(void);
	static void Set_Verify_Idle_Sleep(bool verify);
	static bool Is_Verify_Idle_Sleep(void);
	static void Set_Parallel_Sight_Enabled(bool enabled);
	static bool Is_Parallel_Sight_Enabled(void);

	static void Set_Smooth_Scale_Mode(bool enabled);
	static bool Is_Smooth_Scale_Mode(void);
	static void Set_Turn_RNG_Enabled(bool enabled);
	static bool Is_Turn_RNG_Enabled(void);
	static void Set_Deep_Idle_Sleep_Enabled(bool enabled);
	static bool Is_Deep_Idle_Sleep_Enabled(void);
	static void Set_Allow_Multiplayer_Smooth_Scale(bool enabled);
	static bool Is_Allow_Multiplayer_Smooth_Scale(void);

	static bool Is_Smooth_Scale_Active(void);
	static bool Is_Turn_RNG_Active(void);
	static bool Is_Deep_Idle_Sleep_Active(void);
	static std::uint32_t Smooth_Config_Hash(void);

	static std::uint64_t Make_Peer_Safe_Key(ObjectClass const * obj, int logic_index) noexcept;
	static bool Try_Draw_Turn_RNG(Random2Class const * rng, int & out_value) noexcept;
	static std::uint64_t Turn_RNG_State(void) noexcept;
	static std::uint32_t Turn_RNG_Draws(void) noexcept;

	// The simulation thread owns object execution and its counters.
	static void Reset_Stats(void);
	static Stats Get_Stats(void);

	static TickRunConfig Begin_Tick_Config(void) noexcept;
	static void Prepare_Tick_Sleep(LogicClass & logic, TickRunConfig const & cfg);
	static bool Try_Fast_Skip_Prepared(ObjectClass * obj, int index, TickRunConfig const & cfg);
	static void End_Tick_Sleep(void) noexcept;
	static void Run_Object_AI_In_Tick(ObjectClass * obj, TickRunConfig const & cfg);
	static bool Can_Idle_Sleep(ObjectClass const * obj, int & out_wake_frame);
	static void Run_Object_AI(ObjectClass * obj);
	static std::span<SightOffset const> Sight_Offsets(int sight, bool outer_only);

	static bool Should_Skip_Self_Detach(AbstractClass const * target) noexcept;

	static void Register_Attached_Bullet_Anim(AnimClass * anim);
	static void Unregister_Attached_Bullet_Anim(AnimClass * anim) noexcept;
	static void Mark_Attached_Bullet_Anims_Dirty(void) noexcept;
	static void Detach_Attached_Bullet_Anims(BulletClass const * bullet, bool all);
};

#endif
