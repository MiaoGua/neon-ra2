// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifdef RA2_MODERN_BUILD

#include <cstdint>
#include <span>

class AbstractClass;
class AnimClass;
class BulletClass;
class INIClass;
class ObjectClass;
class HouseClass;

class MTWorldOpt
{
public:
	struct Stats {
		std::uint64_t Skipped;
		std::uint64_t VerifiedSkips;
		std::uint64_t VerificationFailures;
	};

	struct SightOffset {
		signed char X, Y;
		unsigned short SourceIndex;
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

	static void Configure_From_INI(INIClass const & ini);
	static void Set_Idle_Sleep_Enabled(bool enabled);
	static bool Is_Idle_Sleep_Enabled(void);
	static void Set_Verify_Idle_Sleep(bool verify);
	static bool Is_Verify_Idle_Sleep(void);
	static void Set_Parallel_Sight_Enabled(bool enabled);
	static bool Is_Parallel_Sight_Enabled(void);

	// The simulation thread owns object execution and its counters.
	static void Reset_Stats(void);
	static Stats Get_Stats(void);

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
