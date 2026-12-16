// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors

#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_runtime.h"
#include "ini.h"

#include <atomic>
#include <cctype>
#include <cfloat>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

enum {
	MT_MAX_WORKERS = 16,
	MT_DEFAULT_MAX_WORKERS = 8,
	MT_MAX_RENDER_WORKERS = 8,
	MT_SPIN_ITERATIONS = 512
};

enum class ParallelLane : std::uint8_t {
	None = 0,
	Sim = 1,
	Render = 2
};

thread_local bool g_InParallelRegion = false;
thread_local int g_CurrentWorkerIndex = 0;
thread_local ParallelLane g_ActiveLane = ParallelLane::None;
thread_local ParallelLane g_PinnedThreadLane = ParallelLane::None;
std::atomic<MTRuntime::PreShutdownHookFn> g_PreShutdownHook{nullptr};

struct ScopedLaneRegion {
	ParallelLane PrevLane;
	bool PrevInRegion;
	int PrevWorker;

	ScopedLaneRegion(ParallelLane lane, int worker_index)
		: PrevLane(g_ActiveLane), PrevInRegion(g_InParallelRegion), PrevWorker(g_CurrentWorkerIndex)
	{
		g_ActiveLane = lane;
		g_InParallelRegion = true;
		g_CurrentWorkerIndex = worker_index;
	}

	~ScopedLaneRegion(void)
	{
		g_CurrentWorkerIndex = PrevWorker;
		g_InParallelRegion = PrevInRegion;
		g_ActiveLane = PrevLane;
	}
};

// Aligns worker x87/SSE rounding mode with WinMain startup configuration.
void Init_Worker_FPU_State(void)
{
#if defined(_MSC_VER) && defined(_M_IX86)
	_controlfp(_RC_CHOP, _MCW_RC);
	unsigned applied = 0;
	__control87_2(_RC_CHOP, _MCW_RC, &applied, nullptr);
	__control87_2(_RC_CHOP, _MCW_RC, nullptr, &applied);
#elif defined(_MSC_VER)
	_controlfp(_RC_CHOP, _MCW_RC);
#endif
}

bool Ascii_View_Equals_Ignore_Case(std::string_view a, std::string_view b)
{
	if (a.size() != b.size()) return false;
	for (std::size_t i = 0; i < a.size(); ++i) {
		unsigned char ca = static_cast<unsigned char>(a[i]);
		unsigned char cb = static_cast<unsigned char>(b[i]);
		if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + ('a' - 'A'));
		if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + ('a' - 'A'));
		if (ca != cb) return false;
	}
	return true;
}

bool Parse_Env_Bool(char const * name, bool & out)
{
	char const * val = std::getenv(name);
	if (val == nullptr || val[0] == '\0') {
		return false;
	}
	std::string_view sv(val);
	while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
	while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
	if (sv.empty()) {
		return false;
	}
	if (sv == "1"
		|| Ascii_View_Equals_Ignore_Case(sv, "true")
		|| Ascii_View_Equals_Ignore_Case(sv, "yes")
		|| Ascii_View_Equals_Ignore_Case(sv, "on")) {
		out = true;
		return true;
	}
	if (sv == "0"
		|| Ascii_View_Equals_Ignore_Case(sv, "false")
		|| Ascii_View_Equals_Ignore_Case(sv, "no")
		|| Ascii_View_Equals_Ignore_Case(sv, "off")) {
		out = false;
		return true;
	}
	return false;
}

bool Parse_Env_Int(char const * name, int & out)
{
	char const * val = std::getenv(name);
	if (val == nullptr || val[0] == '\0') {
		return false;
	}
	while (*val != '\0' && std::isspace(static_cast<unsigned char>(*val))) {
		++val;
	}
	if (*val == '\0') {
		return false;
	}
	char * end = nullptr;
	long const parsed = std::strtol(val, &end, 10);
	if (end == val) {
		return false;
	}
	while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end))) {
		++end;
	}
	if (*end != '\0') {
		return false;
	}
	out = static_cast<int>(parsed);
	return true;
}

struct WorkerPoolState {
	ParallelLane Lane{ParallelLane::Sim};
	std::mutex DispatchMutex;
	std::mutex Mutex;
	std::vector<std::thread> Threads;

	std::atomic<int> WorkerCount{0};
	std::atomic<bool> EnableRender{true};
	std::atomic<bool> EnablePathfinding{true};
	std::atomic<bool> EnableCombat{true};
	std::atomic<bool> AsyncSimEnabled{false};
	std::atomic<bool> SmoothScaleMode{false};
	std::atomic<bool> AllowMultiplayerSmoothScale{false};
	std::atomic<bool> ForceParallelForTest{false};
	std::atomic<bool> Initialized{false};

	MTRuntime::TaskRangeFn CurrentFn{nullptr};
	void * CurrentContext{nullptr};
	int CurrentCount{0};
	int CurrentGrain{1};

	std::atomic<int> NextIndex{0};
	std::atomic<int> PendingWorkers{0};
	std::atomic<std::uint32_t> DispatchEpoch{0};
	std::atomic<bool> StopRequested{false};

	explicit WorkerPoolState(ParallelLane lane) : Lane(lane) {}

	~WorkerPoolState(void)
	{
		Stop_Threads();
	}

	void Worker_Loop(int worker_index)
	{
		Init_Worker_FPU_State();
		g_PinnedThreadLane = Lane;
		std::uint32_t expected_epoch = 1;

		for (;;) {
			int spin = MT_SPIN_ITERATIONS;
			while (DispatchEpoch.load(std::memory_order_acquire) != expected_epoch) {
				if (spin > 0) {
					--spin;
#ifdef _WIN32
					YieldProcessor();
#endif
				} else {
					DispatchEpoch.wait(expected_epoch - 1, std::memory_order_acquire);
				}
			}
			++expected_epoch;

			if (StopRequested.load(std::memory_order_relaxed)) {
				if (PendingWorkers.fetch_sub(1, std::memory_order_acq_rel) == 1) {
					PendingWorkers.notify_all();
				}
				break;
			}

			MTRuntime::TaskRangeFn const fn = CurrentFn;
			void * const ctx = CurrentContext;
			int const count = CurrentCount;
			int const grain = CurrentGrain;

			{
				ScopedLaneRegion region(Lane, worker_index);
				for (;;) {
					int const begin = NextIndex.fetch_add(grain, std::memory_order_relaxed);
					if (begin >= count) {
						break;
					}
					int const end = (begin + grain < count) ? (begin + grain) : count;
					fn(begin, end, worker_index, ctx);
				}
			}

			if (PendingWorkers.fetch_sub(1, std::memory_order_acq_rel) == 1) {
				PendingWorkers.notify_all();
			}
		}
	}

	void Stop_Threads_Locked(void)
	{
		if (Threads.empty()) {
			return;
		}
		int const bg_count = static_cast<int>(Threads.size());
		StopRequested.store(true, std::memory_order_relaxed);
		PendingWorkers.store(bg_count, std::memory_order_relaxed);
		DispatchEpoch.fetch_add(1, std::memory_order_release);
		DispatchEpoch.notify_all();

		for (std::size_t i = 0; i < Threads.size(); ++i) {
			if (Threads[i].joinable()) {
				Threads[i].join();
			}
		}
		Threads.clear();
		StopRequested.store(false, std::memory_order_relaxed);
		DispatchEpoch.store(0, std::memory_order_relaxed);
		PendingWorkers.store(0, std::memory_order_relaxed);
	}

	void Stop_Threads(void)
	{
		std::lock_guard<std::mutex> lock(Mutex);
		Stop_Threads_Locked();
	}

	void Ensure_Threads_Started(int desired_workers)
	{
		int const desired_bg = (desired_workers > 1) ? (desired_workers - 1) : 0;
		if (static_cast<int>(Threads.size()) == desired_bg) {
			return;
		}
		std::lock_guard<std::mutex> lock(Mutex);
		if (static_cast<int>(Threads.size()) == desired_bg) {
			return;
		}
		Stop_Threads_Locked();
		if (desired_bg > 0) {
			Threads.reserve(static_cast<std::size_t>(desired_bg));
			for (int i = 0; i < desired_bg; ++i) {
				int const worker_index = i + 1;
				Threads.emplace_back(&WorkerPoolState::Worker_Loop, this, worker_index);
			}
		}
	}

	void Dispatch_Range(int count, int grain, MTRuntime::TaskRangeFn fn, void * context)
	{
		std::lock_guard<std::mutex> dispatch_lock(DispatchMutex);
		int const active_workers = WorkerCount.load(std::memory_order_relaxed);
		if (active_workers <= 1 || count <= grain) {
			ScopedLaneRegion region(Lane, 0);
			fn(0, count, 0, context);
			return;
		}

		Ensure_Threads_Started(active_workers);
		int const bg_count = static_cast<int>(Threads.size());
		if (bg_count <= 0) {
			ScopedLaneRegion region(Lane, 0);
			fn(0, count, 0, context);
			return;
		}

		CurrentFn = fn;
		CurrentContext = context;
		CurrentCount = count;
		CurrentGrain = grain;
		NextIndex.store(0, std::memory_order_relaxed);
		PendingWorkers.store(bg_count, std::memory_order_relaxed);
		DispatchEpoch.fetch_add(1, std::memory_order_release);
		DispatchEpoch.notify_all();

		{
			ScopedLaneRegion region(Lane, 0);
			for (;;) {
				int const begin = NextIndex.fetch_add(grain, std::memory_order_relaxed);
				if (begin >= count) {
					break;
				}
				int const end = (begin + grain < count) ? (begin + grain) : count;
				fn(begin, end, 0, context);
			}
		}

		int spin = MT_SPIN_ITERATIONS;
		for (;;) {
			int const pending = PendingWorkers.load(std::memory_order_acquire);
			if (pending == 0) {
				break;
			}
			if (spin > 0) {
				--spin;
#ifdef _WIN32
				YieldProcessor();
#endif
			} else {
				PendingWorkers.wait(pending, std::memory_order_acquire);
			}
		}
	}
};

int Clamp_Workers(int workers)
{
	if (workers <= 0) {
		return MTRuntime::Default_Worker_Count();
	}
	if (workers > MT_MAX_WORKERS) {
		return MT_MAX_WORKERS;
	}
	return workers;
}

int Clamp_Render_Workers(int render_workers, int sim_workers)
{
	if (render_workers <= 0) {
		return MTRuntime::Default_Render_Worker_Count(sim_workers);
	}
	if (render_workers < 1) {
		return 1;
	}
	if (render_workers > MT_MAX_RENDER_WORKERS) {
		return MT_MAX_RENDER_WORKERS;
	}
	return render_workers;
}

WorkerPoolState & Sim_Pool(void)
{
	static WorkerPoolState state(ParallelLane::Sim);
	if (!state.Initialized.load(std::memory_order_acquire)) {
		std::lock_guard<std::mutex> lock(state.Mutex);
		if (!state.Initialized.load(std::memory_order_relaxed)) {
			state.WorkerCount.store(MTRuntime::Default_Worker_Count(), std::memory_order_relaxed);
			state.Initialized.store(true, std::memory_order_release);
		}
	}
	return state;
}

WorkerPoolState & Render_Pool(void)
{
	static WorkerPoolState state(ParallelLane::Render);
	if (!state.Initialized.load(std::memory_order_acquire)) {
		int const sim_workers = Sim_Pool().WorkerCount.load(std::memory_order_relaxed);
		std::lock_guard<std::mutex> lock(state.Mutex);
		if (!state.Initialized.load(std::memory_order_relaxed)) {
			state.WorkerCount.store(MTRuntime::Default_Render_Worker_Count(sim_workers), std::memory_order_relaxed);
			state.Initialized.store(true, std::memory_order_release);
		}
	}
	return state;
}

} // namespace

int MTRuntime::Default_Worker_Count(void)
{
	unsigned int const hw = std::thread::hardware_concurrency();
	if (hw <= 1) {
		return 1;
	}
	if (hw > MT_DEFAULT_MAX_WORKERS) {
		return MT_DEFAULT_MAX_WORKERS;
	}
	return static_cast<int>(hw);
}

int MTRuntime::Default_Render_Worker_Count(int sim_workers)
{
	int const effective_sim = (sim_workers > 0) ? sim_workers : Default_Worker_Count();
	if (effective_sim <= 1) {
		return 1;
	}
	unsigned int const hw = std::thread::hardware_concurrency();
	int rw = static_cast<int>(hw / 4u);
	if (rw < 2) {
		rw = 2;
	}
	if (rw > 4) {
		rw = 4;
	}
	return rw;
}

void MTRuntime::Configure(int worker_threads, bool enable_render, bool enable_pathfinding, bool enable_combat)
{
	WorkerPoolState & sim_pool = Sim_Pool();
	WorkerPoolState & render_pool = Render_Pool();
	int const clamped_sim = Clamp_Workers(worker_threads);
	int const clamped_render = Clamp_Render_Workers(0, clamped_sim);

	{
		std::lock_guard<std::mutex> dispatch_lock(sim_pool.DispatchMutex);
		std::lock_guard<std::mutex> lock(sim_pool.Mutex);
		sim_pool.Stop_Threads_Locked();
		sim_pool.WorkerCount.store(clamped_sim, std::memory_order_relaxed);
		sim_pool.EnableRender.store(enable_render, std::memory_order_relaxed);
		sim_pool.EnablePathfinding.store(enable_pathfinding, std::memory_order_relaxed);
		sim_pool.EnableCombat.store(enable_combat, std::memory_order_relaxed);
	}
	{
		std::lock_guard<std::mutex> dispatch_lock(render_pool.DispatchMutex);
		std::lock_guard<std::mutex> lock(render_pool.Mutex);
		render_pool.Stop_Threads_Locked();
		render_pool.WorkerCount.store(clamped_render, std::memory_order_relaxed);
	}
}

void MTRuntime::Set_Render_Worker_Count(int render_workers)
{
	WorkerPoolState & sim_pool = Sim_Pool();
	WorkerPoolState & render_pool = Render_Pool();
	int const sim_workers = sim_pool.WorkerCount.load(std::memory_order_relaxed);
	int const clamped_render = Clamp_Render_Workers(render_workers, sim_workers);

	std::lock_guard<std::mutex> dispatch_lock(render_pool.DispatchMutex);
	std::lock_guard<std::mutex> lock(render_pool.Mutex);
	render_pool.Stop_Threads_Locked();
	render_pool.WorkerCount.store(clamped_render, std::memory_order_relaxed);
}

void MTRuntime::Configure_From_INI(INIClass const & ini)
{
	int threads = ini.Get_Int("MultiThreading", "WorkerThreads", 0);
	Parse_Env_Int("RA2_WORKER_THREADS", threads);

	bool const enable_render = ini.Get_Bool("MultiThreading", "EnableMultithreadedRender", true);
	bool const enable_path = ini.Get_Bool("MultiThreading", "EnableMultithreadedPathfinding", true);
	bool const enable_combat = ini.Get_Bool("MultiThreading", "EnableMultithreadedCombat", true);
	Configure(threads, enable_render, enable_path, enable_combat);

	int render_threads = ini.Get_Int("MultiThreading", "RenderWorkerThreads", 0);
	Parse_Env_Int("RA2_RENDER_WORKERS", render_threads);
	Set_Render_Worker_Count(render_threads);

	bool async_sim = ini.Get_Bool("MultiThreading", "EnableAsyncSim", true);
	Parse_Env_Bool("RA2_ASYNC_SIM", async_sim);
	Set_Async_Sim_Enabled(async_sim);

	bool smooth_scale = ini.Get_Bool("MultiThreading", "SmoothScaleMode", true);
	Parse_Env_Bool("RA2_SMOOTH_SCALE", smooth_scale);
	bool strict_retail = false;
	if (Parse_Env_Bool("RA2_STRICT_RETAIL", strict_retail) && strict_retail) {
		smooth_scale = false;
	}
	Set_Smooth_Scale_Mode(smooth_scale);

	bool allow_mp_smooth = ini.Get_Bool("MultiThreading", "AllowMultiplayerSmoothScale", false);
	Parse_Env_Bool("RA2_ALLOW_MP_SMOOTH_SCALE", allow_mp_smooth);
	Set_Allow_Multiplayer_Smooth_Scale(allow_mp_smooth);
}

MTExtensionConfig MTRuntime::Read_Extension_Config(INIClass const & ini)
{
	MTExtensionConfig config;
	config.extended_houses = ini.Get_Bool("MultiThreading", "EnableExtendedHouses", config.extended_houses);
	int const budget = ini.Get_Int("MultiThreading", "ExtensionFuelBudget", config.fuel_budget);
	config.fuel_budget = budget >= 0 ? static_cast<unsigned>(budget) : 0;
	return config;
}

void MTRuntime::Register_Pre_Shutdown_Hook(PreShutdownHookFn hook)
{
	g_PreShutdownHook.store(hook, std::memory_order_release);
}

void MTRuntime::Shutdown(void)
{
	PreShutdownHookFn const hook = g_PreShutdownHook.load(std::memory_order_acquire);
	if (hook != nullptr && !hook()) {
		return;
	}
	{
		WorkerPoolState & render_pool = Render_Pool();
		std::lock_guard<std::mutex> dispatch_lock(render_pool.DispatchMutex);
		render_pool.Stop_Threads();
	}
	{
		WorkerPoolState & sim_pool = Sim_Pool();
		std::lock_guard<std::mutex> dispatch_lock(sim_pool.DispatchMutex);
		sim_pool.Stop_Threads();
	}
}

int MTRuntime::Worker_Count(void)
{
	return Sim_Pool().WorkerCount.load(std::memory_order_relaxed);
}

int MTRuntime::Render_Worker_Count(void)
{
	return Render_Pool().WorkerCount.load(std::memory_order_relaxed);
}

bool MTRuntime::Render_Enabled(void)
{
	return Sim_Pool().EnableRender.load(std::memory_order_relaxed);
}

bool MTRuntime::Pathfinding_Enabled(void)
{
	return Sim_Pool().EnablePathfinding.load(std::memory_order_relaxed);
}

bool MTRuntime::Is_Combat_Enabled(void)
{
	return Sim_Pool().EnableCombat.load(std::memory_order_relaxed);
}

void MTRuntime::Set_Async_Sim_Enabled(bool enabled)
{
	Sim_Pool().AsyncSimEnabled.store(enabled, std::memory_order_relaxed);
}

bool MTRuntime::Is_Async_Sim_Enabled(void)
{
	return Sim_Pool().AsyncSimEnabled.load(std::memory_order_relaxed);
}

void MTRuntime::Set_Smooth_Scale_Mode(bool enabled)
{
	Sim_Pool().SmoothScaleMode.store(enabled, std::memory_order_relaxed);
}

bool MTRuntime::Is_Smooth_Scale_Mode(void)
{
	return Sim_Pool().SmoothScaleMode.load(std::memory_order_relaxed);
}

void MTRuntime::Set_Allow_Multiplayer_Smooth_Scale(bool allow)
{
	Sim_Pool().AllowMultiplayerSmoothScale.store(allow, std::memory_order_relaxed);
}

bool MTRuntime::Is_Allow_Multiplayer_Smooth_Scale(void)
{
	return Sim_Pool().AllowMultiplayerSmoothScale.load(std::memory_order_relaxed);
}

void MTRuntime::Set_Current_Thread_Sim_Role(bool is_sim_thread)
{
	g_PinnedThreadLane = is_sim_thread ? ParallelLane::Sim : ParallelLane::None;
}

bool MTRuntime::Is_Current_Thread_Sim_Role(void)
{
	return g_PinnedThreadLane == ParallelLane::Sim || g_ActiveLane == ParallelLane::Sim;
}

void MTRuntime::Set_Force_Parallel_For_Test(bool force)
{
	Sim_Pool().ForceParallelForTest.store(force, std::memory_order_relaxed);
}

bool MTRuntime::Force_Parallel_For_Test(void)
{
	return Sim_Pool().ForceParallelForTest.load(std::memory_order_relaxed);
}

bool MTRuntime::Is_Render_Pool_Active(void)
{
	if (Is_Current_Thread_Sim_Role()) {
		return false;
	}
	WorkerPoolState & sim_pool = Sim_Pool();
	if (!sim_pool.EnableRender.load(std::memory_order_relaxed)) {
		return false;
	}
	return Render_Pool().WorkerCount.load(std::memory_order_relaxed) > 1
		|| sim_pool.ForceParallelForTest.load(std::memory_order_relaxed);
}

bool MTRuntime::Is_Render_Active(void)
{
	return Is_Render_Pool_Active();
}

bool MTRuntime::Is_Pathfinding_Active(void)
{
	WorkerPoolState & sim_pool = Sim_Pool();
	if (!sim_pool.EnablePathfinding.load(std::memory_order_relaxed)) {
		return false;
	}
	return sim_pool.WorkerCount.load(std::memory_order_relaxed) > 1
		|| sim_pool.ForceParallelForTest.load(std::memory_order_relaxed);
}

bool MTRuntime::In_Parallel_Region(void)
{
	return g_InParallelRegion;
}

void MTRuntime::Parallel_For(int count, int grain, TaskRangeFn fn, void * context)
{
	if (count <= 0 || fn == nullptr) {
		return;
	}
	if (grain <= 0) {
		grain = 1;
	}

	if (g_ActiveLane == ParallelLane::Sim || g_InParallelRegion) {
		fn(0, count, g_CurrentWorkerIndex, context);
		return;
	}
	if (g_ActiveLane == ParallelLane::Render || g_PinnedThreadLane == ParallelLane::Render) {
		fn(0, count, 0, context);
		return;
	}

	Sim_Pool().Dispatch_Range(count, grain, fn, context);
}

void MTRuntime::Render_Parallel_For(int count, int grain, TaskRangeFn fn, void * context)
{
	if (count <= 0 || fn == nullptr) {
		return;
	}
	if (grain <= 0) {
		grain = 1;
	}

	if (g_ActiveLane == ParallelLane::Render) {
		fn(0, count, g_CurrentWorkerIndex, context);
		return;
	}
	if (g_ActiveLane == ParallelLane::Sim || g_PinnedThreadLane == ParallelLane::Sim || g_InParallelRegion) {
		fn(0, count, 0, context);
		return;
	}
	if (!Sim_Pool().EnableRender.load(std::memory_order_relaxed)) {
		ScopedLaneRegion region(ParallelLane::Render, 0);
		fn(0, count, 0, context);
		return;
	}

	Render_Pool().Dispatch_Range(count, grain, fn, context);
}

#endif // RA2_MODERN_BUILD
