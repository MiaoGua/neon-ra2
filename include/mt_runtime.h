// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#ifdef RA2_MODERN_BUILD

#include <type_traits>

class INIClass;

struct MTExtensionConfig {
	bool extended_houses = true;
	unsigned fuel_budget = 100000;
};

// Dual persistent worker thread pools for simulation and non-blocking tactical rendering.
class MTRuntime
{
public:
	typedef void (__cdecl *TaskRangeFn)(int begin, int end, int worker_index, void * context);
	typedef bool (__cdecl *PreShutdownHookFn)(void);

	static void Configure(int worker_threads, bool enable_render, bool enable_pathfinding, bool enable_combat = true);
	static void Configure_From_INI(INIClass const & ini);
	static MTExtensionConfig Read_Extension_Config(INIClass const & ini);
	static void Register_Pre_Shutdown_Hook(PreShutdownHookFn hook);
	static void Shutdown(void);

	static int Default_Worker_Count(void);
	static int Worker_Count(void);
	static int Default_Render_Worker_Count(int sim_workers = 0);
	static int Render_Worker_Count(void);
	static void Set_Render_Worker_Count(int render_workers);

	static bool Render_Enabled(void);
	static bool Pathfinding_Enabled(void);
	static bool Is_Combat_Enabled(void);

	static void Set_Async_Sim_Enabled(bool enabled);
	static bool Is_Async_Sim_Enabled(void);
	static void Set_Smooth_Scale_Mode(bool enabled);
	static bool Is_Smooth_Scale_Mode(void);
	static void Set_Allow_Multiplayer_Smooth_Scale(bool allow);
	static bool Is_Allow_Multiplayer_Smooth_Scale(void);

	static void Set_Current_Thread_Sim_Role(bool is_sim_thread);
	static bool Is_Current_Thread_Sim_Role(void);

	static void Set_Force_Parallel_For_Test(bool force);
	static bool Force_Parallel_For_Test(void);

	static bool Is_Render_Active(void);
	static bool Is_Render_Pool_Active(void);
	static bool Is_Pathfinding_Active(void);
	static bool In_Parallel_Region(void);

	static void Parallel_For(int count, int grain, TaskRangeFn fn, void * context);
	static void Render_Parallel_For(int count, int grain, TaskRangeFn fn, void * context);

	template<typename Fn>
	static void Parallel_For(int count, int grain, Fn && fn)
	{
		using FnT = std::remove_reference_t<Fn>;
		struct Adapter {
			FnT * Callable;
			static void __cdecl Invoke(int begin, int end, int worker_index, void * ctx)
			{
				(*static_cast<Adapter *>(ctx)->Callable)(begin, end, worker_index);
			}
		} adapter{&fn};
		Parallel_For(count, grain, &Adapter::Invoke, &adapter);
	}

	template<typename Fn>
	static void Render_Parallel_For(int count, int grain, Fn && fn)
	{
		using FnT = std::remove_reference_t<Fn>;
		struct Adapter {
			FnT * Callable;
			static void __cdecl Invoke(int begin, int end, int worker_index, void * ctx)
			{
				(*static_cast<Adapter *>(ctx)->Callable)(begin, end, worker_index);
			}
		} adapter{&fn};
		Render_Parallel_For(count, grain, &Adapter::Invoke, &adapter);
	}
};

#endif // RA2_MODERN_BUILD
