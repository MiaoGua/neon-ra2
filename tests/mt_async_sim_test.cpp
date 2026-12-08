// SPDX-License-Identifier: MIT
// Copyright 2026 ra2-decomp contributors

#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_async_sim.h"
#include "mt_interp.h"
#include "mt_render.h"
#include "mt_runtime.h"

#include "_alpha.h"
#include "_zbuffer.h"
#include "abuffer.h"
#include "blitter.h"
#include "bsurface.h"
#include "buff.h"
#include "convert.h"
#include "draw.h"
#include "dsurface.h"
#include "globals.h"
#include "ini.h"
#include "keyboard.h"
#include "_keyboar.h"
#include "_map.h"
#include "goptions.h"
#include "gscreen.h"
#include "mainloop.h"
#include "msgloop.h"
#include "ownrdraw.h"
#include "palette.h"
#include "present_dxgi.h"
#include "ramfile.h"
#include "rules.h"
#include "_rules.h"
#include "scenario.h"
#include "session.h"
#include "tactical.h"
#include "_tactica.h"
#include "wave.h"
#include "win.h"
#include "wwmous.h"
#include "zbuffer.h"

#include <atomic>
#include <cfloat>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>

extern void Emergency_Exit(void);
extern void Exit_Process(int code);
extern void __cdecl Prog_End(void);
extern bool __fastcall Main_Loop_End(void);
extern void Play_Movie(char const * name, ThemeType theme, bool clrscrn_after, bool stretch, bool clrscrn_before, bool fullscreen);
extern bool GameInFocus;
extern bool InMainLoop;
extern int ReadyToQuit;
extern void __cdecl Start_Mouse_Thread(void);
extern Rect * Shell_TacticalCommandBarRect;
LRESULT CALLBACK Windows_Procedure(HWND, UINT, WPARAM, LPARAM);

namespace {

struct ScrollMouseDownTag {
	friend bool ScrollClass::* Scroll_Mouse_Down_Field(ScrollMouseDownTag);
};
template<bool ScrollClass::* Field>
struct AccessScrollMouseDown {
	friend bool ScrollClass::* Scroll_Mouse_Down_Field(ScrollMouseDownTag) { return Field; }
};
template struct AccessScrollMouseDown<&ScrollClass::IsMouseDown>;

struct GScreenDrawFlagsTag {
	friend GScreenRedrawFlags GScreenClass::* GScreen_Draw_Flags_Field(GScreenDrawFlagsTag);
};
template<GScreenRedrawFlags GScreenClass::* Field>
struct AccessGScreenDrawFlags {
	friend GScreenRedrawFlags GScreenClass::* GScreen_Draw_Flags_Field(GScreenDrawFlagsTag) { return Field; }
};
template struct AccessGScreenDrawFlags<&GScreenClass::DrawFlags>;

#define TEST_CHECK(cond, msg)                                                                  \
	do {                                                                                       \
		if (!(cond)) {                                                                         \
			std::fprintf(stderr, "[FAIL] %s (%s:%d)\n", (msg), __FILE__, __LINE__);            \
			return false;                                                                      \
		}                                                                                      \
	} while (0)

void Set_Env_Var(char const * name, char const * value)
{
	_putenv_s(name, value != nullptr ? value : "");
}

bool Load_INI_Text(INIClass & ini, char const * text)
{
	RAMFileClass file(const_cast<char *>(text), static_cast<int>(std::strlen(text)));
	return ini.Load(file, false) != 0;
}

// Verifies INI keys, clamping, strict-retail master override, and dynamic env re-evaluation.
bool Test_INI_And_Env_Contract(void)
{
	std::printf("[ASYNC TEST 1] MultiThreading INI & env contract...\n");

	Set_Env_Var("RA2_WORKER_THREADS", nullptr);
	Set_Env_Var("RA2_RENDER_WORKERS", nullptr);
	Set_Env_Var("RA2_ASYNC_SIM", nullptr);
	Set_Env_Var("RA2_SMOOTH_SCALE", nullptr);
	Set_Env_Var("RA2_STRICT_RETAIL", nullptr);
	Set_Env_Var("RA2_ALLOW_MP_SMOOTH_SCALE", nullptr);
	Set_Env_Var("RA2_MAX_RENDER_FPS", nullptr);

	MTRuntime::Set_Smooth_Scale_Mode(false);
	MTRuntime::Configure(4, true, true, true);
	TEST_CHECK(!MTRuntime::Is_Smooth_Scale_Mode(), "Bare Configure preserves strict-retail SmoothScaleMode=false");
	TEST_CHECK(MTRuntime::Render_Worker_Count() >= 2 && MTRuntime::Render_Worker_Count() <= 4,
		"Auto RenderWorkerThreads clamps to [2, 4] when WorkerThreads > 1");

	MTRuntime::Configure(1, true, true, true);
	TEST_CHECK(MTRuntime::Render_Worker_Count() == 1, "Auto RenderWorkerThreads is 1 when WorkerThreads == 1");

	INIClass ini_default;
	char const * default_txt = "[MultiThreading]\nWorkerThreads=4\n";
	TEST_CHECK(Load_INI_Text(ini_default, default_txt), "Load default MultiThreading INI");
	MTRuntime::Configure_From_INI(ini_default);
	MTInterp::Configure_From_INI(ini_default);
	TEST_CHECK(MTRuntime::Worker_Count() == 4, "INI WorkerThreads=4 applied");
	TEST_CHECK(MTRuntime::Is_Async_Sim_Enabled(), "INI EnableAsyncSim defaults to yes");
	TEST_CHECK(MTRuntime::Is_Smooth_Scale_Mode(), "INI SmoothScaleMode defaults to yes");
	TEST_CHECK(!MTRuntime::Is_Allow_Multiplayer_Smooth_Scale(), "INI AllowMultiplayerSmoothScale defaults to no");
	TEST_CHECK(MTInterp::Max_Render_FPS() == 144, "INI MaxRenderFPS defaults to 144");

	Set_Env_Var("RA2_WORKER_THREADS", "6");
	Set_Env_Var("RA2_RENDER_WORKERS", "3");
	Set_Env_Var("RA2_ASYNC_SIM", "1");
	Set_Env_Var("RA2_SMOOTH_SCALE", "1");
	Set_Env_Var("RA2_STRICT_RETAIL", "1");
	Set_Env_Var("RA2_ALLOW_MP_SMOOTH_SCALE", "yes");
	Set_Env_Var("RA2_MAX_RENDER_FPS", "240");

	MTRuntime::Configure_From_INI(ini_default);
	MTInterp::Configure_From_INI(ini_default);
	TEST_CHECK(MTRuntime::Worker_Count() == 6, "RA2_WORKER_THREADS overrides INI");
	TEST_CHECK(MTRuntime::Render_Worker_Count() == 3, "RA2_RENDER_WORKERS overrides INI");
	TEST_CHECK(MTRuntime::Is_Async_Sim_Enabled(), "RA2_STRICT_RETAIL does not disable EnableAsyncSim");
	TEST_CHECK(!MTRuntime::Is_Smooth_Scale_Mode(), "RA2_STRICT_RETAIL=1 forces SmoothScaleMode=false");
	TEST_CHECK(MTRuntime::Is_Allow_Multiplayer_Smooth_Scale(), "RA2_ALLOW_MP_SMOOTH_SCALE=yes applied");
	TEST_CHECK(MTInterp::Max_Render_FPS() == 240, "RA2_MAX_RENDER_FPS=240 applied");

	Set_Env_Var("RA2_RENDER_WORKERS", "99");
	Set_Env_Var("RA2_STRICT_RETAIL", "0");
	MTRuntime::Configure_From_INI(ini_default);
	TEST_CHECK(MTRuntime::Render_Worker_Count() == 8, "Explicit RenderWorkerThreads clamps to max 8");
	TEST_CHECK(MTRuntime::Is_Smooth_Scale_Mode(), "Clearing RA2_STRICT_RETAIL re-enables SmoothScaleMode dynamically");

	Set_Env_Var("RA2_WORKER_THREADS", nullptr);
	Set_Env_Var("RA2_RENDER_WORKERS", nullptr);
	Set_Env_Var("RA2_ASYNC_SIM", nullptr);
	Set_Env_Var("RA2_SMOOTH_SCALE", nullptr);
	Set_Env_Var("RA2_STRICT_RETAIL", nullptr);
	Set_Env_Var("RA2_ALLOW_MP_SMOOTH_SCALE", nullptr);
	Set_Env_Var("RA2_MAX_RENDER_FPS", nullptr);
	MTRuntime::Set_Smooth_Scale_Mode(false);
	return true;
}

// Verifies Thread 0 completes >= 5 Render_Parallel_For + async snapshot frames in < 40 ms while SimThread is latched in an 80 ms Parallel_For.
bool Test_Dual_Pool_NonBlocking_And_Snapshot_Replay(void)
{
	std::printf("[ASYNC TEST 2] Dual-pool non-blocking guarantee & Option A+ snapshot replay...\n");

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(3);
	MTRuntime::Set_Async_Sim_Enabled(true);
	MTSimHost::Set_Force_Async_For_Test(true);

	int constexpr W = 640;
	int constexpr H = 360;
	Rect const view_rect(0, 0, W, H);
	DSurface capture_target(W, H);
	DSurface fallback_tile(W, H);
	DSurface replay_dest(W, H);
	ZBuffer zbuf(view_rect);
	ABuffer abuf(view_rect);
	zbuf.Fill(0xFFFF);
	abuf.Fill(0x7F);

	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;
	DepthBuffer = &zbuf;
	AlphaBuffer = &abuf;

	fallback_tile.Fill_Rect(view_rect, 0x0010);
	capture_target.Fill_Rect(view_rect, 0x0000);

	MTRenderQueue::Arm_Async_Snapshot_Capture(&fallback_tile, view_rect);
	MTRenderQueue::Begin_Pass(&capture_target, view_rect);
	{
		RenderCmdMeta moving_meta{};
		moving_meta.VelX = 40;
		moving_meta.VelY = 20;
		moving_meta.VelZRow0 = -20;
		moving_meta.Flags = RCMD_META_MOVING;
		moving_meta.EntityID = 101u;
		MTRenderQueue::ScopedCommandMeta scope(moving_meta);
		bool const enq = MTRenderQueue::Try_Enqueue_Fill_Rect(capture_target, Rect(200, 140, 24, 16), 0xF800);
		TEST_CHECK(enq, "Enqueued moving entity rect into async snapshot");
	}
	{
		bool const enq_static = MTRenderQueue::Try_Enqueue_Fill_Rect(capture_target, Rect(320, 180, 20, 20), 0x07E0);
		TEST_CHECK(enq_static, "Enqueued static world rect into async snapshot");
	}
	MTRenderQueue::End_Pass();

	TEST_CHECK(MTRenderQueue::Last_Async_Snapshot_Captured() && MTRenderQueue::Has_Async_Snapshot(),
		"Option A+ snapshot pinned without rasterizing committed target");
	TEST_CHECK(MTRenderQueue::Async_Snapshot_Command_Count() == 2u, "Pinned 2 snapshot commands");

	std::atomic<bool> sim_entered_parallel{false};
	std::atomic<int> sim_workers_seen{0};
	std::atomic<int> render_frames_completed{0};
	std::atomic<int> render_helper_workers_seen{0};
	std::atomic<double> five_frames_elapsed_ms{9999.0};
	std::atomic<bool> five_frames_done_before_sim_exit{false};
	std::atomic<bool> sim_parallel_exited{false};

	bool pixel_checks_ok = true;
	auto const tick_t0 = std::chrono::steady_clock::now();

	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTRuntime::Parallel_For(4, 1, [&](int begin, int end, int worker_idx) {
				(void)begin;
				(void)end;
				if (worker_idx > 0) {
					sim_workers_seen.fetch_add(1, std::memory_order_relaxed);
				}
				sim_entered_parallel.store(true, std::memory_order_release);
				auto const hold_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(85);
				while (std::chrono::steady_clock::now() < hold_until) {
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
			});
			sim_parallel_exited.store(true, std::memory_order_release);
		},
		[&]() {
			if (!sim_entered_parallel.load(std::memory_order_acquire)) {
				std::this_thread::yield();
				return;
			}
			int const frame_idx = render_frames_completed.load(std::memory_order_relaxed);
			if (frame_idx >= 8) {
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
				return;
			}

			float const alpha = (frame_idx == 0) ? 0.0f : (frame_idx >= 5 ? 1.0f : (0.2f * static_cast<float>(frame_idx)));
			int const cam_dx = (frame_idx == 2) ? 10 : 0;
			int const cam_dy = (frame_idx == 2) ? -6 : 0;

			std::vector<int> band_sums(16, 0);
			MTRuntime::Render_Parallel_For(16, 1, [&](int b0, int b1, int r_worker) {
				if (r_worker > 0) {
					render_helper_workers_seen.fetch_add(1, std::memory_order_relaxed);
				}
				for (int b = b0; b < b1; ++b) {
					auto const spin_until = std::chrono::steady_clock::now() + std::chrono::microseconds(120);
					while (std::chrono::steady_clock::now() < spin_until) {
						YieldProcessor();
					}
					band_sums[static_cast<std::size_t>(b)] = b + 1;
				}
			});

			replay_dest.Fill_Rect(view_rect, 0x0000);
			bool const ok = MTRenderQueue::Replay_Async_Snapshot(replay_dest, view_rect, alpha, cam_dx, cam_dy, 0, 0);
			if (!ok) {
				pixel_checks_ok = false;
			} else if (frame_idx == 0 || frame_idx == 5) {
				void const * locked = replay_dest.Lock(Point2D(0, 0));
				if (locked != nullptr) {
					int const pitch = replay_dest.Stride();
					auto const * bytes = static_cast<unsigned char const *>(locked);
					auto sample = [&](int x, int y) {
						return reinterpret_cast<unsigned short const *>(bytes + y * pitch)[x];
					};
					if (frame_idx == 0) {
						// alpha = 0 -> moving rect starts at Pos - Vel = (160, 120), not yet at (200, 140).
						if (sample(165, 125) != 0xF800 || sample(210, 145) != 0x0000 || sample(325, 185) != 0x07E0) {
							pixel_checks_ok = false;
						}
					} else if (frame_idx == 5) {
						// alpha = 1 -> moving rect arrives at committed Pos = (200, 140).
						if (sample(205, 145) != 0xF800 || sample(165, 125) != 0x0000 || sample(325, 185) != 0x07E0) {
							pixel_checks_ok = false;
						}
					}
					replay_dest.Unlock();
				}
			}

			int const done_now = render_frames_completed.fetch_add(1, std::memory_order_acq_rel) + 1;
			if (done_now == 6) {
				double const ms = std::chrono::duration<double, std::milli>(
					std::chrono::steady_clock::now() - tick_t0).count();
				five_frames_elapsed_ms.store(ms, std::memory_order_relaxed);
				five_frames_done_before_sim_exit.store(
					!sim_parallel_exited.load(std::memory_order_acquire),
					std::memory_order_relaxed);
			}
		});

	MTRenderQueue::Clear_Async_Snapshot();
	DepthBuffer = saved_z;
	AlphaBuffer = saved_a;

	std::printf("  completed %d async render frames (6 frames in %.2f ms) while SimThread held 85 ms Parallel_For\n",
		render_frames_completed.load(), five_frames_elapsed_ms.load());

	TEST_CHECK(sim_workers_seen.load() > 0, "SimPool dispatched background workers on SimThread");
	TEST_CHECK(render_helper_workers_seen.load() > 0, "RenderPool dispatched independent background render workers");
	TEST_CHECK(render_frames_completed.load() >= 6, "Thread 0 completed >= 5 async render frames");
	TEST_CHECK(five_frames_done_before_sim_exit.load(), "Async render frames completed BEFORE SimThread Parallel_For finished");
	TEST_CHECK(five_frames_elapsed_ms.load() < 40.0, "Thread 0 completed >= 5 Render_Parallel_For + snapshot frames in < 40 ms");
	TEST_CHECK(pixel_checks_ok, "Option A+ 1-tick-lag C0 interpolation shifted moving pixels accurately");
	return true;
}

// Verifies SimThread cross-lane Render_Parallel_For and large BSurface::Fill_Rect run serial inline without touching RenderPool.
bool Test_SimThread_CrossLane_Serial_Safety(void)
{
	std::printf("[ASYNC TEST 3] SimThread cross-lane Render_Parallel_For & scratch fill safety...\n");

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(3);
	MTRuntime::Set_Async_Sim_Enabled(true);
	MTSimHost::Set_Force_Async_For_Test(true);

	DWORD const sim_tid = MTSimHost::Sim_Thread_Id_For_Test();
	TEST_CHECK(sim_tid != 0 && sim_tid != GetCurrentThreadId(), "Dedicated persistent SimThread is active");

	std::atomic<bool> render_pool_latched{false};
	std::atomic<bool> release_render_pool{false};
	std::atomic<bool> cross_lane_ok{true};
	std::atomic<bool> sim_fpu_chop_ok{true};
	std::atomic<bool> scratch_fill_ok{false};

	MTSimHost::Execute_Logic_Tick(
		[&]() {
			while (!render_pool_latched.load(std::memory_order_acquire)) {
				std::this_thread::yield();
			}

#ifdef _M_IX86
			unsigned x87_cw = 0;
			unsigned sse_cw = 0;
			__control87_2(0, 0, &x87_cw, &sse_cw);
			if ((x87_cw & _MCW_RC) != _RC_CHOP || (sse_cw & _MCW_RC) != _RC_CHOP) {
				sim_fpu_chop_ok.store(false, std::memory_order_relaxed);
			}
#else
			if ((_controlfp(0, 0) & _MCW_RC) != _RC_CHOP) {
				sim_fpu_chop_ok.store(false, std::memory_order_relaxed);
			}
#endif

			if (!MTRuntime::Is_Current_Thread_Sim_Role()
				|| MTRuntime::Is_Render_Pool_Active()
				|| MTRuntime::Is_Render_Active()) {
				cross_lane_ok.store(false, std::memory_order_relaxed);
			}

			int visited = 0;
			MTRuntime::Render_Parallel_For(32, 1, [&](int b0, int b1, int worker_idx) {
				if (worker_idx != 0 || GetCurrentThreadId() != sim_tid) {
					cross_lane_ok.store(false, std::memory_order_relaxed);
				}
				visited += (b1 - b0);
			});
			if (visited != 32) {
				cross_lane_ok.store(false, std::memory_order_relaxed);
			}

			// Large cloak-scratch BSurface fill (> PARALLEL_FILL_MIN_PIXELS) while RenderPool is latched on Thread 0.
			BSurface cloak_scratch(256, 256, 2);
			cloak_scratch.Fill_Rect(Rect(0, 0, 256, 256), 0x1234);
			auto const * px = static_cast<unsigned short const *>(cloak_scratch.Lock(Point2D(0, 0)));
			if (px != nullptr && px[0] == 0x1234 && px[256 * 128 + 77] == 0x1234 && px[256 * 255 + 255] == 0x1234) {
				scratch_fill_ok.store(true, std::memory_order_relaxed);
			}
			if (px != nullptr) {
				cloak_scratch.Unlock();
			}

			release_render_pool.store(true, std::memory_order_release);
		},
		[&]() {
			if (!release_render_pool.load(std::memory_order_acquire)) {
				MTRuntime::Render_Parallel_For(3, 1, [&](int, int, int) {
					render_pool_latched.store(true, std::memory_order_release);
					while (!release_render_pool.load(std::memory_order_acquire)) {
						std::this_thread::sleep_for(std::chrono::milliseconds(1));
					}
				});
			}
		});

	TEST_CHECK(sim_fpu_chop_ok.load(), "SimThread initialized with exact x87 + SSE2 _RC_CHOP rounding");
	TEST_CHECK(cross_lane_ok.load(), "SimThread cross-lane Render_Parallel_For ran serial inline without contending on latched RenderPool");
	TEST_CHECK(scratch_fill_ok.load(), "SimThread cloak-scratch BSurface::Fill_Rect completed serially while RenderPool was latched");
	return true;
}

// Verifies cooperative Run_On_Main_Thread checkpoints execute on Thread 0 with proper loan suspension/resumption.
bool Test_Cooperative_Main_Thread_Checkpoints(void)
{
	std::printf("[ASYNC TEST 4] MTSimHost::Run_On_Main_Thread cooperative checkpoints...\n");

	DWORD const main_tid = GetCurrentThreadId();
	DWORD const sim_tid = MTSimHost::Sim_Thread_Id_For_Test();
	MTSimHost::Set_Force_Async_For_Test(true);

	std::vector<int> sequence;
	bool thread_ids_valid = true;
	bool loan_flags_valid = true;

	MTSimHost::Execute_Logic_Tick(
		[&]() {
			if (GetCurrentThreadId() != sim_tid || !MTSimHost::Is_On_Sim_Thread() || !MTSimHost::Is_Sim_Loan_Active()) {
				loan_flags_valid = false;
			}
			sequence.push_back(1);

			MTSimHost::Run_On_Main_Thread([&]() {
				if (GetCurrentThreadId() != main_tid || MTSimHost::Is_On_Sim_Thread()) {
					thread_ids_valid = false;
				}
				if (MTSimHost::Is_Sim_Loan_Active()) {
					loan_flags_valid = false;
				}
				sequence.push_back(2);
			});

			if (!MTSimHost::Is_Sim_Loan_Active() || GetCurrentThreadId() != sim_tid) {
				loan_flags_valid = false;
			}
			sequence.push_back(3);

			MTSimHost::Run_On_Main_Thread([&]() {
				if (GetCurrentThreadId() != main_tid) {
					thread_ids_valid = false;
				}
				sequence.push_back(4);
			});

			sequence.push_back(5);
		},
		[]() {
			MTSimHost::Pump_Async_UI_Frame();
		});

	TEST_CHECK(thread_ids_valid, "All Run_On_Main_Thread checkpoints executed on Thread 0");
	TEST_CHECK(loan_flags_valid, "Is_Sim_Loan_Active toggled false on Thread 0 checkpoint and true on SimThread");
	TEST_CHECK(sequence.size() == 5 && sequence[0] == 1 && sequence[1] == 2 && sequence[2] == 3
		&& sequence[3] == 4 && sequence[4] == 5, "Sequential continuation preserved across multiple checkpoints");
	return true;
}

// Verifies world-anchored AsyncMapMsgQueue click, rubber-band drag, and camera-pan coordinate reconciliation.
bool Test_World_Anchored_AsyncMapMsgQueue_Reconciliation(void)
{
	std::printf("[ASYNC TEST 5] World-anchored AsyncMapMsgQueue camera-pan reconciliation...\n");

	Rect const tac_rect(0, 16, 1280, 688);
	Point2D const initial_tac_px(1000, 2000);
	MTSimHost::Reset_Input_Queue_For_Test(tac_rect, initial_tac_px);

	// 1. Left-press at screen (300, 216) -> tac_rel (300, 200) -> world pixel (1300, 2200).
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(300, 216)),
		"Buffered WM_LBUTTONDOWN");

	// 2. Pan live camera mid-loan by (+80, -50) to (1080, 1950), then release drag at screen (420, 366) -> tac_rel (420, 350) -> world pixel (1500, 2300).
	Point2D const panned_tac_px(1080, 1950);
	MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(panned_tac_px);

	// Sidebar click outside TacticalRect (x = 1350) should remain screen-fixed (InTactical == false).
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(nullptr, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(1350, 100)),
		"Buffered sidebar click");
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(nullptr, WM_RBUTTONUP, 0, MAKELPARAM(1350, 100)),
		"Buffered sidebar release");

	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONUP, 0, MAKELPARAM(420, 366)),
		"Buffered WM_LBUTTONUP");
	TEST_CHECK(MTSimHost::Queued_Async_Message_Count_For_Test() == 4u, "4 async messages queued");

	struct CapturedOut {
		UINT Msg;
		Point2D ScreenPt;
		bool SynthBand;
		Point2D StartRel;
		Point2D EndRel;
	};
	std::vector<CapturedOut> results;

	// Case A: Sim moved camera slightly further to (1100, 1970) at barrier; verify both endpoints reconcile to exact world pixels!
	Point2D const barrier_tac_px(1100, 1970);
	MTSimHost::Reconcile_Queued_Messages_For_Test(
		barrier_tac_px,
		[](HWND, UINT msg, WPARAM, LPARAM lp, bool synth_band, Point2D start_rel, Point2D end_rel, void * ctx) {
			auto * vec = static_cast<std::vector<CapturedOut> *>(ctx);
			POINTS const pts = MAKEPOINTS(lp);
			vec->push_back({msg, Point2D(pts.x, pts.y), synth_band, start_rel, end_rel});
		},
		&results);

	TEST_CHECK(MTSimHost::Queued_Async_Message_Count_For_Test() == 0u, "Queue drained after barrier reconciliation");
	TEST_CHECK(results.size() == 4u, "All 4 queued events dispatched in FIFO order");

	// Event 0: world (1300, 2200) - barrier (1100, 1970) = tac_rel (200, 230) -> screen (200, 246).
	TEST_CHECK(results[0].Msg == WM_LBUTTONDOWN && results[0].ScreenPt == Point2D(200, 246),
		"WM_LBUTTONDOWN reconciled to panned barrier camera");

	// Events 1 & 2: sidebar click outside TacticalRect stays at (1350, 100).
	TEST_CHECK(results[1].Msg == WM_RBUTTONDOWN && results[1].ScreenPt == Point2D(1350, 100),
		"Sidebar click preserved raw screen coordinate");
	TEST_CHECK(results[2].Msg == WM_RBUTTONUP && results[2].ScreenPt == Point2D(1350, 100),
		"Sidebar release preserved raw screen coordinate");

	// Event 3: world (1500, 2300) - barrier (1100, 1970) = tac_rel (400, 330) -> screen (400, 346), with synthesized rubber-band endpoints!
	TEST_CHECK(results[3].Msg == WM_LBUTTONUP && results[3].ScreenPt == Point2D(400, 346),
		"WM_LBUTTONUP reconciled to exact world pixel across mid-drag camera pan");
	TEST_CHECK(results[3].SynthBand && results[3].StartRel == Point2D(200, 230) && results[3].EndRel == Point2D(400, 330),
		"Single-loan rubber-band drag preserved distinct non-collapsed start and end points");

	return true;
}

// Verifies real Win32 HWND SetCapture/ReleaseCapture ordering, external capture theft, multi-loan drag, and FIFO wheel replay.
bool Test_Real_HWND_Capture_Drag_And_Wheel(void)
{
	std::printf("[ASYNC TEST 6] Real Win32 HWND capture/release, multi-loan drag & FIFO wheel...\n");

	static char const * kClsName = "RA2AsyncSimTestCaptureWnd";
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
		if (msg == WM_CAPTURECHANGED) {
			MTSimHost::Buffer_Async_Window_Message(hwnd, msg, wp, lp);
			return 0;
		}
		if (msg == WM_CLOSE) {
			if (MTSimHost::Request_Deferred_Close(hwnd)) {
				return 0;
			}
			DestroyWindow(hwnd);
			return 0;
		}
		return DefWindowProcA(hwnd, msg, wp, lp);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kClsName;
	RegisterClassExA(&wc);

	HWND const hwnd1 = CreateWindowExA(0, kClsName, "Test1", WS_POPUP | WS_VISIBLE, 0, 0, 320, 240, nullptr, nullptr, wc.hInstance, nullptr);
	HWND const hwnd2 = CreateWindowExA(0, kClsName, "Test2", WS_POPUP | WS_VISIBLE, 0, 0, 320, 240, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(hwnd1 != nullptr && hwnd2 != nullptr, "Created real Win32 HWNDs for capture test");

	Rect const tac_rect(0, 16, 1112, 688);
	MTSimHost::Reset_Input_Queue_For_Test(tac_rect, Point2D(500, 600));

	// 1. Real HWND press + release: ReleaseCapture() fires synchronous WM_CAPTURECHANGED into WndProc, which MUST NOT precede or cancel WM_LBUTTONUP!
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(hwnd1, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(100, 116)), "Real HWND left press");
	MTSimHost::Buffer_Async_Mouse_Wheel(-WHEEL_DELTA);
	MTSimHost::Buffer_Async_Mouse_Wheel(WHEEL_DELTA);
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(hwnd1, WM_LBUTTONUP, 0, MAKELPARAM(220, 256)), "Real HWND left release");

	struct OutItem {
		UINT Msg;
		int Wheel;
		bool SynthBand;
		Point2D StartRel;
		Point2D EndRel;
	};
	std::vector<OutItem> batch1;
	MTSimHost::Reconcile_Queued_Messages_For_Test(
		Point2D(500, 600),
		[](HWND, UINT msg, WPARAM wp, LPARAM, bool synth_band, Point2D s_rel, Point2D e_rel, void * ctx) {
			auto * v = static_cast<std::vector<OutItem> *>(ctx);
			v->push_back({msg, (msg == WM_MOUSEWHEEL) ? GET_WHEEL_DELTA_WPARAM(wp) : 0, synth_band, s_rel, e_rel});
		},
		&batch1);

	TEST_CHECK(batch1.size() == 4u, "Self-induced WM_CAPTURECHANGED suppressed while preserving wheel FIFO order");
	TEST_CHECK(batch1[0].Msg == WM_LBUTTONDOWN, "Event 0 is WM_LBUTTONDOWN");
	TEST_CHECK(batch1[1].Msg == WM_MOUSEWHEEL && batch1[1].Wheel == -WHEEL_DELTA, "Event 1 is negative wheel notch (not canceled by sum)");
	TEST_CHECK(batch1[2].Msg == WM_MOUSEWHEEL && batch1[2].Wheel == WHEEL_DELTA, "Event 2 is positive wheel notch");
	TEST_CHECK(batch1[3].Msg == WM_LBUTTONUP && batch1[3].SynthBand
		&& batch1[3].StartRel == Point2D(100, 100) && batch1[3].EndRel == Point2D(220, 240),
		"Real HWND WM_LBUTTONUP survived ReleaseCapture() with full single-loan rubber-band box");

	// 2. Multi-loan drag across two barriers with mid-drag camera pan:
	MTSimHost::Reset_Input_Queue_For_Test(tac_rect, Point2D(500, 600));
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(hwnd1, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(100, 116)), "Multi-loan press in loan 1");
	std::vector<OutItem> loan1_out;
	MTSimHost::Reconcile_Queued_Messages_For_Test(
		Point2D(520, 610),
		[](HWND, UINT msg, WPARAM, LPARAM, bool synth_band, Point2D s_rel, Point2D e_rel, void * ctx) {
			static_cast<std::vector<OutItem> *>(ctx)->push_back({msg, 0, synth_band, s_rel, e_rel});
		},
		&loan1_out);
	TEST_CHECK(loan1_out.size() == 1u && loan1_out[0].Msg == WM_LBUTTONDOWN, "Loan 1 reconciled press");

	MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(Point2D(550, 630));
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(hwnd1, WM_LBUTTONUP, 0, MAKELPARAM(250, 266)), "Multi-loan release in loan 2");
	std::vector<OutItem> loan2_out;
	MTSimHost::Reconcile_Queued_Messages_For_Test(
		Point2D(560, 640),
		[](HWND, UINT msg, WPARAM, LPARAM, bool synth_band, Point2D s_rel, Point2D e_rel, void * ctx) {
			static_cast<std::vector<OutItem> *>(ctx)->push_back({msg, 0, synth_band, s_rel, e_rel});
		},
		&loan2_out);
	// Press world = (100+500, 100+600) = (600, 700) -> at barrier (560, 640) -> StartRel = (40, 60).
	// Release world = (250+550, 250+630) = (800, 880) -> at barrier (560, 640) -> EndRel = (240, 240).
	TEST_CHECK(loan2_out.size() == 1u && loan2_out[0].Msg == WM_LBUTTONUP && loan2_out[0].SynthBand
		&& loan2_out[0].StartRel == Point2D(40, 60) && loan2_out[0].EndRel == Point2D(240, 240),
		"Multi-loan rubber-band drag persisted press world anchor across barriers");

	// 3. Genuine external capture theft (hwnd2 steals capture while button is held on hwnd1) MUST queue WM_CAPTURECHANGED:
	MTSimHost::Reset_Input_Queue_For_Test(tac_rect, Point2D(500, 600));
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(hwnd1, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(80, 96)), "Press before capture theft");
	SetCapture(hwnd2);
	ReleaseCapture();
	std::vector<OutItem> theft_out;
	MTSimHost::Reconcile_Queued_Messages_For_Test(
		Point2D(500, 600),
		[](HWND, UINT msg, WPARAM, LPARAM, bool synth_band, Point2D s_rel, Point2D e_rel, void * ctx) {
			static_cast<std::vector<OutItem> *>(ctx)->push_back({msg, 0, synth_band, s_rel, e_rel});
		},
		&theft_out);
	TEST_CHECK(theft_out.size() >= 2u && theft_out[0].Msg == WM_LBUTTONDOWN && theft_out[1].Msg == WM_CAPTURECHANGED,
		"External capture theft queued WM_CAPTURECHANGED cancellation");

	DestroyWindow(hwnd2);
	DestroyWindow(hwnd1);
	return true;
}

// Verifies left-sidebar (TacticalRect.X == 168) and 32px bottom command-bar geometry without row overruns or double offsets.
bool Test_Left_Sidebar_And_Command_Bar_Geometry(void)
{
	std::printf("[ASYNC TEST 7] Left-sidebar (X=168) & 32px command-bar subframe geometry...\n");

	// Left-sidebar 1280x720 layout: 1112x720 tactical surfaces, TacticalRect=(168,0,1112,688), CommandBar=(0,688,1112,32).
	Rect const tac_rect(168, 0, 1112, 688);
	Rect const tile_rect(0, 0, 1112, 720);
	Rect const comp_rect(0, 0, 1112, 720);
	Rect const vis_rect(0, 0, 1280, 720);
	Rect const cmd_bar_rect(0, 688, 1112, 32);

	Rect src_tac{};
	Rect dest_tac{};
	int bias_x = 0;
	Rect src_bar{};
	Point2D dest_bar{};
	MTSimHost::Compute_Subframe_Layout_For_Test(
		tac_rect, tile_rect, comp_rect, vis_rect, cmd_bar_rect, false, 168,
		src_tac, dest_tac, bias_x, src_bar, dest_bar);

	TEST_CHECK(src_tac == Rect(0, 0, 1112, 688), "Left-sidebar source tactical rect stays inside 1112-wide surface bounds without row overrun");
	TEST_CHECK(dest_tac == Rect(168, 0, 1112, 688), "Left-sidebar screen destination is X=168 (not double-shifted to 336) and full 688 height (not 656)");
	TEST_CHECK(bias_x == 168, "Left-sidebar replay bias maps surface X=0 to screen X=168 once");
	TEST_CHECK(src_bar == Rect(0, 688, 1112, 32) && dest_bar == Point2D(168, 688),
		"Command bar captures Y=688..720 and stamps at screen (168, 688)");

	// Full-width 1280x720 source surface case where commands were recorded directly at X=168:
	Rect const full_src_rect(0, 0, 1280, 720);
	Rect const full_bar_rect(168, 688, 1112, 32);
	MTSimHost::Compute_Subframe_Layout_For_Test(
		tac_rect, full_src_rect, full_src_rect, vis_rect, full_bar_rect, false, 168,
		src_tac, dest_tac, bias_x, src_bar, dest_bar);
	TEST_CHECK(src_tac == Rect(168, 0, 1112, 688) && dest_tac == Rect(168, 0, 1112, 688) && bias_x == 0,
		"Full-width left-sidebar source keeps X=168 with replay bias 0 (never double-added)");

	return true;
}

// Verifies WM_CLOSE sent inside a Run_On_Main_Thread checkpoint never deadlocks, and throwing ui_pump_fn drains SimThread safely.
bool Test_Checkpoint_Close_And_Pump_Exception_Safety(void)
{
	std::printf("[ASYNC TEST 8] Checkpoint WM_CLOSE non-deadlock & throwing pump exception safety...\n");

	static char const * kCloseCls = "RA2AsyncSimCloseCheckpointWnd";
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
		if (msg == WM_CLOSE) {
			if (MTSimHost::Request_Deferred_Close(hwnd)) {
				return 0;
			}
			MTSimHost::Shutdown();
			DestroyWindow(hwnd);
			return 0;
		}
		return DefWindowProcA(hwnd, msg, wp, lp);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kCloseCls;
	RegisterClassExA(&wc);

	HWND const hwnd = CreateWindowExA(0, kCloseCls, "CloseTest", WS_POPUP, 0, 0, 160, 120, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(hwnd != nullptr, "Created HWND for checkpoint WM_CLOSE test");

	std::atomic<bool> deferred_close_fired{false};
	std::atomic<bool> sim_resumed_after_close{false};
	MTSimHost::Set_Deferred_Close_Handler_For_Test(
		[](HWND closed_hwnd, void * ctx) {
			if (closed_hwnd != nullptr && IsWindow(closed_hwnd)) {
				DestroyWindow(closed_hwnd);
			}
			static_cast<std::atomic<bool> *>(ctx)->store(true, std::memory_order_release);
		},
		&deferred_close_fired);

	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				SendMessageA(hwnd, WM_CLOSE, 0, 0);
			});
			sim_resumed_after_close.store(true, std::memory_order_release);
		},
		[]() {
			MTSimHost::Pump_Async_UI_Frame();
		});

	MTSimHost::Set_Deferred_Close_Handler_For_Test(nullptr, nullptr);
	TEST_CHECK(sim_resumed_after_close.load(), "SimThread resumed and finished tick cleanly after checkpoint WM_CLOSE");
	TEST_CHECK(deferred_close_fired.load(), "Deferred close executed after tick unwound without deadlock");
	TEST_CHECK(!MTSimHost::Is_Sim_Loan_Active(), "Sim loan cleared after deferred close");

	// Exception safety: ui_pump_fn throws while SimThread is in flight AND requests Run_On_Main_Thread!
	MTSimHost::Set_Force_Async_For_Test(true);
	std::atomic<bool> pump_threw{false};
	std::atomic<bool> checkpoint_serviced_after_throw{false};
	std::atomic<bool> sim_finished_after_throw{false};
	bool caught_expected = false;

	try {
		MTSimHost::Execute_Logic_Tick(
			[&]() {
				while (!pump_threw.load(std::memory_order_acquire)) {
					std::this_thread::yield();
				}
				MTSimHost::Run_On_Main_Thread([&]() {
					checkpoint_serviced_after_throw.store(true, std::memory_order_release);
				});
				sim_finished_after_throw.store(true, std::memory_order_release);
			},
			[&]() {
				pump_threw.store(true, std::memory_order_release);
				throw std::runtime_error("synthetic pump exception");
			});
	} catch (std::runtime_error const &) {
		caught_expected = true;
	}

	TEST_CHECK(caught_expected, "Propagated ui_pump_fn exception after draining SimThread");
	TEST_CHECK(checkpoint_serviced_after_throw.load() && sim_finished_after_throw.load(),
		"Checkpoints serviced and SimThread drained before stack-backed lambdas unwound");
	TEST_CHECK(!MTSimHost::Is_Sim_Loan_Active(), "Sim loan inactive after exception unwind");
	return true;
}

// Verifies Option A+ voxel RLE self-contained pinning across Flush_For_Voxel_Cache_Reset, depth-write restore on Subframe 2+, and first direct lock abort.
bool Test_Snapshot_Voxel_DepthWrite_And_First_Direct_Draw(void)
{
	std::printf("[ASYNC TEST 9] Snapshot voxel cache reset safety, depth-write Subframe 2+ & first direct draw...\n");

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(3);

	int constexpr W = 128;
	int constexpr H = 96;
	Rect const view_rect(0, 0, W, H);
	DSurface target(W, H);
	DSurface fallback_tile(W, H);
	DSurface replay_out(W, H);
	ZBuffer zbuf(view_rect);
	ABuffer abuf(view_rect);
	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;
	DepthBuffer = &zbuf;
	AlphaBuffer = &abuf;

	// Case A: Direct Lock() on target BEFORE any command is queued MUST mark Option A+ capture incomplete and copy fallback background!
	zbuf.Fill(0x8000);
	abuf.Fill(0x7F);
	fallback_tile.Fill_Rect(view_rect, 0x001F);
	target.Fill_Rect(view_rect, 0x0000);

	MTRenderQueue::Arm_Async_Snapshot_Capture(&fallback_tile, view_rect);
	MTRenderQueue::Begin_Pass(&target, view_rect);
	{
		void * direct_ptr = target.Lock(Point2D(10, 10));
		if (direct_ptr != nullptr) {
			*static_cast<unsigned short *>(direct_ptr) = 0xFFE0;
			target.Unlock();
		}
	}
	MTRenderQueue::Try_Enqueue_Fill_Rect(target, Rect(40, 40, 8, 8), 0x07E0);
	MTRenderQueue::End_Pass();

	bool first_direct_ok = !MTRenderQueue::Last_Async_Snapshot_Captured() && !MTRenderQueue::Has_Async_Snapshot();
	{
		void const * p = target.Lock(Point2D(0, 0));
		if (p != nullptr) {
			int const pitch = target.Stride();
			auto const * b = static_cast<unsigned char const *>(p);
			auto px = [&](int x, int y) { return reinterpret_cast<unsigned short const *>(b + y * pitch)[x]; };
			if (px(2, 2) != 0x001F || px(10, 10) != 0xFFE0 || px(42, 42) != 0x07E0) {
				first_direct_ok = false;
			}
			target.Unlock();
		}
	}

	// Case B: Pinned voxel RLE command (from_voxel_cache=true) survives destruction of original voxel buffer + Flush_For_Voxel_Cache_Reset(),
	// AND depth-writing DepthShadedLine(WriteDepth=true) remains visible on Subframe 2+!
	zbuf.Fill(0x8000);
	abuf.Fill(0x7F);
	target.Fill_Rect(view_rect, 0x0000);

	PaletteClass pal;
	for (int i = 0; i < 256; ++i) {
		pal[i] = RGBClass((i * 37) & 255, (i * 73) & 255, (i * 119) & 255);
	}
	pal[1] = RGBClass(255, 64, 32);
	ConvertClass conv(pal, pal, target, 63, false);
	RLEBlitter const * rle_blitter = conv.RLEBlitter_From_Flags(static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_ZGRAD));
	if (rle_blitter == nullptr) {
		DepthBuffer = saved_z;
		AlphaBuffer = saved_a;
		TEST_CHECK(false, "Resolved 16-bit RLEBlitter from ConvertClass");
	}

	std::vector<unsigned char> transient_voxel_rle = {
		6, 0, 1, 1, 1, 1,
		6, 0, 1, 1, 1, 1
	};

	MTRenderQueue::Arm_Async_Snapshot_Capture(&fallback_tile, view_rect);
	MTRenderQueue::Begin_Pass(&target, view_rect);
	bool const enq_vox = MTRenderQueue::Try_Enqueue_Rle_Blit(
		target, view_rect, Rect(20, 20, 4, 2),
		transient_voxel_rle.data(), Rect(0, 0, 4, 2), Rect(0, 0, 4, 2),
		*rle_blitter, -200, ZGRAD_GROUND, NORMAL_LIGHT, 0, false, true, &conv);
	bool const enq_zline = MTRenderQueue::Try_Enqueue_Depth_Shaded_Line(
		target, view_rect, Point2D(50, 50), Point2D(70, 50), 0x07FF, -500, -500, true);
	MTRenderQueue::End_Pass();

	// Poison transient voxel cache memory and trigger Flush_For_Voxel_Cache_Reset() outside pass!
	std::fill(transient_voxel_rle.begin(), transient_voxel_rle.end(), static_cast<unsigned char>(0xCC));
	transient_voxel_rle.clear();
	transient_voxel_rle.shrink_to_fit();
	MTRenderQueue::Flush_For_Voxel_Cache_Reset();

	bool replay_subframe1_ok = false;
	bool replay_subframe2_ok = false;
	if (enq_vox && enq_zline && MTRenderQueue::Has_Async_Snapshot()) {
		replay_out.Fill_Rect(view_rect, 0x0000);
		if (MTRenderQueue::Replay_Async_Snapshot(replay_out, view_rect, 0.5f, 0, 0, 0, 0)) {
			void const * p1 = replay_out.Lock(Point2D(0, 0));
			if (p1 != nullptr) {
				int const pitch = replay_out.Stride();
				auto const * b = static_cast<unsigned char const *>(p1);
				auto px = [&](int x, int y) { return reinterpret_cast<unsigned short const *>(b + y * pitch)[x]; };
				replay_subframe1_ok = (px(60, 50) == 0x07FF) && (px(21, 20) != 0x0000);
				replay_out.Unlock();
			}
		}
		// Subframe 2 replay MUST NOT self-reject the WriteDepth=true line!
		replay_out.Fill_Rect(view_rect, 0x0000);
		if (MTRenderQueue::Replay_Async_Snapshot(replay_out, view_rect, 1.0f, 0, 0, 0, 0)) {
			void const * p2 = replay_out.Lock(Point2D(0, 0));
			if (p2 != nullptr) {
				int const pitch = replay_out.Stride();
				auto const * b = static_cast<unsigned char const *>(p2);
				auto px = [&](int x, int y) { return reinterpret_cast<unsigned short const *>(b + y * pitch)[x]; };
				replay_subframe2_ok = (px(60, 50) == 0x07FF) && (px(21, 20) != 0x0000);
				replay_out.Unlock();
			}
		}
	}
	bool clean_depth_after_exit = false;
	{
		Surface * zs = zbuf.Get_Surface();
		void const * zp = (zs != nullptr) ? zs->Lock(Point2D(60, 50)) : nullptr;
		if (zp != nullptr) {
			clean_depth_after_exit = (*static_cast<unsigned short const *>(zp) == 0x8000u);
			zs->Unlock();
		}
	}

	// Case C: WaveLaser horizontal clip boundary (must never write at eff_clip.X + eff_clip.Width) & genuine DepthAntialiasedLine replay.
	zbuf.Fill(0x8000);
	abuf.Fill(0x7F);
	MTRenderQueue::Arm_Async_Snapshot_Capture(&fallback_tile, view_rect);
	MTRenderQueue::Begin_Pass(&target, view_rect);
	Point2D const wave_spans[4] = {Point2D(0, 120), Point2D(0, 120), Point2D(0, 120), Point2D(0, 120)};
	bool const enq_wave = MTRenderQueue::Try_Enqueue_Wave_Laser(target, view_rect, wave_spans, 4, 30, 33, 0, 400, 256, 0);
	RGBClass aa_col(255, 255, 255);
	bool const enq_aa = MTRenderQueue::Try_Enqueue_Depth_Antialiased_Line(
		target, view_rect, Point2D(15, 20), Point2D(45, 27), aa_col, -400, -400, false, true, true, true, 1.0f);
	MTRenderQueue::End_Pass();

	bool wave_and_aa_ok = false;
	if (enq_wave && enq_aa && MTRenderQueue::Has_Async_Snapshot()) {
		replay_out.Fill_Rect(view_rect, 0x0000);
		Rect const sub_clip(10, 10, 60, 60);
		if (MTRenderQueue::Replay_Async_Snapshot(replay_out, sub_clip, 1.0f, 0, 0, 0, 0)) {
			void const * p3 = replay_out.Lock(Point2D(0, 0));
			if (p3 != nullptr) {
				int const pitch = replay_out.Stride();
				auto const * b = static_cast<unsigned char const *>(p3);
				auto px = [&](int x, int y) { return reinterpret_cast<unsigned short const *>(b + y * pitch)[x]; };
				bool const inside_lit = (px(69, 31) != 0x0000);
				bool const right_boundary_untouched = (px(70, 31) == 0x0000) && (px(9, 31) == 0x0000);
				bool aa_drawn = false;
				for (int y = 18; y <= 29; ++y) {
					if (px(30, y) != 0x0000) {
						aa_drawn = true;
					}
				}
				wave_and_aa_ok = inside_lit && right_boundary_untouched && aa_drawn;
				replay_out.Unlock();
			}
		}
	}

	MTRenderQueue::Clear_Async_Snapshot();
	DepthBuffer = saved_z;
	AlphaBuffer = saved_a;

	TEST_CHECK(first_direct_ok, "First direct foreground Lock() aborted Option A+ capture and copied fallback background");
	TEST_CHECK(replay_subframe1_ok, "Pinned voxel RLE command survived poisoned buffer + Flush_For_Voxel_Cache_Reset");
	TEST_CHECK(replay_subframe2_ok, "Depth-writing DepthShadedLine remained visible on Subframe 2+ via CleanDepthBytes restore");
	TEST_CHECK(clean_depth_after_exit, "Live DepthBuffer restored to clean background depth on Replay_Async_Snapshot exit");
	TEST_CHECK(wave_and_aa_ok, "WaveLaser stayed strictly inside [ClipX, ClipX+ClipW) and DepthAntialiasedLine replayed with Wu AA");
	return true;
}

// Verifies 800x600 left-sidebar recorder+replay ([168,336) foreground), 1px WaveLaser, exact Wu AA parity, wider WaveDistort pitch, and failed fallback abort.
bool Test_Left_Sidebar_Recorder_Replay_And_Raster_Parity(void)
{
	std::printf("[ASYNC TEST 10] 800x600 left-sidebar recorder+replay, 1px WaveLaser, Wu parity & WaveDistort pitch...\n");

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(3);

	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;

	// 1. 800x600 left-sidebar: 632x600 capture surface with screen-space TacticalRect=(168, 0, 632, 568) -> 800x600 VisibleSurface at bias +168.
	{
		Rect const screen_tac(168, 0, 632, 568);
		DSurface comp_632(632, 600);
		DSurface tile_632(632, 600);
		DSurface vis_800(800, 600);
		ZBuffer z_632(Rect(0, 0, 632, 568));
		ABuffer a_632(Rect(0, 0, 632, 568));
		DepthBuffer = &z_632;
		AlphaBuffer = &a_632;
		z_632.Fill(0x8000);
		a_632.Fill(0x7F);
		comp_632.Fill_Rect(comp_632.Get_Rect(), 0x0000);
		vis_800.Fill_Rect(vis_800.Get_Rect(), 0x1111);

		PaletteClass pal;
		for (int i = 0; i < 256; ++i) {
			pal[i] = RGBClass(i, (i * 3) & 255, (i * 7) & 255);
		}
		pal[2] = RGBClass(0, 255, 0);
		ConvertClass conv(pal, pal, comp_632, 63, false);
		RLEBlitter const * rle_b = conv.RLEBlitter_From_Flags(static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_ZGRAD));
		TEST_CHECK(rle_b != nullptr, "Resolved RLEBlitter for left-sidebar test");
		unsigned char const rle_sprite[] = {6, 0, 2, 2, 2, 2, 6, 0, 2, 2, 2, 2};

		MTRenderQueue::Arm_Async_Snapshot_Capture(&tile_632, Rect(0, 0, 632, 568));
		MTRenderQueue::Begin_Pass(&comp_632, screen_tac);
		// Left-column entity at tactical-local X=20 -> screen X=188 (inside [168, 336)!)
		bool const enq_left = MTRenderQueue::Try_Enqueue_Rle_Blit(
			comp_632, screen_tac, Rect(20, 40, 4, 2),
			rle_sprite, Rect(0, 0, 4, 2), Rect(0, 0, 4, 2),
			*rle_b, -100, ZGRAD_GROUND, NORMAL_LIGHT, 0, false, true, &conv);
		// Right-column rect at tactical-local X=600 -> screen X=768 (inside [632, 800)!)
		bool const enq_right = comp_632.Fill_Rect(
			MTRenderQueue::Normalize_Recording_Clip(&comp_632, screen_tac), Rect(600, 40, 8, 8), 0xF800);
		RGBClass wu_color(220, 180, 90);
		bool const enq_wu = MTRenderQueue::Try_Enqueue_Depth_Antialiased_Line(
			comp_632, screen_tac, Point2D(15, 60), Point2D(120, 97), wu_color, -300, -150, false, true, true, true, 0.85f);
		MTRenderQueue::End_Pass();

		TEST_CHECK(enq_left && enq_right && enq_wu && MTRenderQueue::Has_Async_Snapshot(),
			"Recorded left-sidebar commands across full 632px surface-local width");
		TEST_CHECK(MTRenderQueue::Replay_Async_Snapshot(vis_800, screen_tac, 1.0f, 0, 0, 168, 0),
			"Replayed 632-wide snapshot onto 800-wide destination with +168 bias");

		// Reference direct Wu line on a 632x600 surface at local (0, 0, 632, 568):
		DSurface ref_632(632, 600);
		ref_632.Fill_Rect(ref_632.Get_Rect(), 0x1111);
		ref_632.Draw_Depth_Antialiased_Line(
			Rect(0, 0, 632, 568), Point2D(15, 60), Point2D(120, 97), wu_color, -300, -150, false, true, true, true, 0.85f);

		bool left_strip_ok = false;
		bool right_strip_ok = false;
		bool sidebar_untouched = true;
		bool wu_exact_parity = true;
		void const * vp = vis_800.Lock(Point2D(0, 0));
		void const * rp = ref_632.Lock(Point2D(0, 0));
		if (vp != nullptr && rp != nullptr) {
			int const vpitch = vis_800.Stride();
			int const rpitch = ref_632.Stride();
			auto const * vb = static_cast<unsigned char const *>(vp);
			auto const * rb = static_cast<unsigned char const *>(rp);
			auto vpx = [&](int x, int y) { return reinterpret_cast<unsigned short const *>(vb + y * vpitch)[x]; };
			auto rpx = [&](int x, int y) { return reinterpret_cast<unsigned short const *>(rb + y * rpitch)[x]; };
			left_strip_ok = (vpx(189, 40) != 0x1111);
			right_strip_ok = (vpx(770, 42) == 0xF800);
			for (int x = 0; x < 168; ++x) {
				if (vpx(x, 40) != 0x1111) {
					sidebar_untouched = false;
				}
			}
			for (int y = 55; y <= 105; ++y) {
				for (int lx = 10; lx <= 130; ++lx) {
					if (vpx(lx + 168, y) != rpx(lx, y)) {
						wu_exact_parity = false;
					}
				}
			}
		}
		if (rp != nullptr) ref_632.Unlock();
		if (vp != nullptr) vis_800.Unlock();
		MTRenderQueue::Clear_Async_Snapshot();

		TEST_CHECK(left_strip_ok, "Left-sidebar screen columns [168, 336) received replayed foreground sprite");
		TEST_CHECK(right_strip_ok, "Left-sidebar screen columns [632, 800) received replayed foreground rect");
		TEST_CHECK(sidebar_untouched, "Left sidebar [0, 168) remained untouched during tactical replay");
		TEST_CHECK(wu_exact_parity, "Replayed DepthAntialiasedLine matched DSurface Wu rasterizer pixel-for-pixel");
	}

	// 2. 1px WaveLaser intersection & wider-pitch WaveDistort destination offset derivation + failed fallback blit flag:
	{
		DSurface cap_128(128, 96);
		DSurface dst_256(256, 96);
		DSurface ref_256(256, 96);
		ZBuffer z_128(Rect(0, 0, 128, 96));
		ABuffer a_128(Rect(0, 0, 128, 96));
		DepthBuffer = &z_128;
		AlphaBuffer = &a_128;
		z_128.Fill(0x8000);
		a_128.Fill(0x7F);

		// Failed fallback background copy (null fallback tile surface) MUST report Last_Async_Fallback_Valid() == false!
		MTRenderQueue::Arm_Async_Snapshot_Capture(nullptr, Rect(0, 0, 128, 96));
		MTRenderQueue::Begin_Pass(&cap_128, Rect(0, 0, 128, 96));
		if (void * p = cap_128.Lock(Point2D(4, 4))) {
			*static_cast<unsigned short *>(p) = 0x1234;
			cap_128.Unlock();
		}
		MTRenderQueue::End_Pass();
		TEST_CHECK(!MTRenderQueue::Last_Async_Fallback_Valid(),
			"Empty-queue capture abort with failed background blit reports Last_Async_Fallback_Valid() == false");

		// 1px WaveLaser intersection test:
		Point2D const laser_spans[4] = {Point2D(0, 80), Point2D(0, 80), Point2D(0, 80), Point2D(0, 80)};
		MTRenderQueue::Arm_Async_Snapshot_Capture(&cap_128, Rect(0, 0, 128, 96));
		MTRenderQueue::Begin_Pass(&cap_128, Rect(0, 0, 128, 96));
		bool const enq_laser = MTRenderQueue::Try_Enqueue_Wave_Laser(
			cap_128, Rect(0, 0, 128, 96), laser_spans, 4, 20, 23, 0, 400, 256, 0);
		MTRenderQueue::End_Pass();
		TEST_CHECK(enq_laser && MTRenderQueue::Has_Async_Snapshot(), "Captured WaveLaser for 1px clip test");

		dst_256.Fill_Rect(dst_256.Get_Rect(), 0x0000);
		TEST_CHECK(MTRenderQueue::Replay_Async_Snapshot(dst_256, Rect(45, 21, 1, 1), 1.0f, 0, 0, 0, 0),
			"Replayed WaveLaser with 1x1 intersection");
		bool one_px_drawn = false;
		if (void const * p = dst_256.Lock(Point2D(0, 0))) {
			int const pitch = dst_256.Stride();
			auto const * b = static_cast<unsigned char const *>(p);
			auto px = [&](int x, int y) { return reinterpret_cast<unsigned short const *>(b + y * pitch)[x]; };
			one_px_drawn = (px(45, 21) != 0x0000) && (px(44, 21) == 0x0000) && (px(46, 21) == 0x0000);
			dst_256.Unlock();
		}
		MTRenderQueue::Clear_Async_Snapshot();
		TEST_CHECK(one_px_drawn, "WaveLaser preserved valid 1x1 pixel intersection");

		// WaveDistort wider destination pitch test (FACING_S samples +stride, +2*stride, +3*stride):
		int const cap_stride = cap_128.Stride() >> 1;
		int const cap_offsets[13] = {
			0, 0,
			cap_stride, cap_stride, cap_stride, cap_stride, cap_stride,
			2 * cap_stride, 2 * cap_stride, 2 * cap_stride,
			3 * cap_stride, 3 * cap_stride, 3 * cap_stride
		};
		Point2D const dist_spans[8] = {
			Point2D(20, 40), Point2D(20, 40), Point2D(20, 40), Point2D(20, 40),
			Point2D(20, 40), Point2D(20, 40), Point2D(20, 40), Point2D(20, 40)
		};
		MTRenderQueue::Arm_Async_Snapshot_Capture(&cap_128, Rect(0, 0, 128, 96));
		MTRenderQueue::Begin_Pass(&cap_128, Rect(0, 0, 128, 96));
		bool const enq_dist = MTRenderQueue::Try_Enqueue_Wave_Distort(
			cap_128, Rect(0, 0, 128, 96), dist_spans, 8, 30, 37, 0, 30, 400, FACING_S, 3, Point2D(30, 4), cap_offsets, false, 0);
		MTRenderQueue::End_Pass();
		TEST_CHECK(enq_dist && MTRenderQueue::Has_Async_Snapshot(), "Captured WaveDistort on 128-wide surface");

		// Paint column X=70..75 on 256-wide surfaces with bright green ONLY in column X=70..75 (and red elsewhere on the row),
		// so reusing 128-wide stride on a 256-wide surface would sample X+128 (red) instead of next row at X=72 (green)!
		auto paint_pattern = [](DSurface & s) {
			s.Fill_Rect(s.Get_Rect(), static_cast<int>(DSurface::Build_Hicolor_Pixel(200, 0, 0)));
			s.Fill_Rect(Rect(68, 25, 16, 25), static_cast<int>(DSurface::Build_Hicolor_Pixel(0, 180, 40)));
		};
		paint_pattern(dst_256);
		paint_pattern(ref_256);

		TEST_CHECK(MTRenderQueue::Replay_Async_Snapshot(dst_256, Rect(40, 0, 128, 96), 1.0f, 0, 0, 40, 0),
			"Replayed 128-wide WaveDistort onto 256-wide destination at +40 bias");
		MTRenderQueue::Clear_Async_Snapshot();

		// Record & flush directly onto 256-wide ref_256 with 256-wide offsets:
		ZBuffer z_256(Rect(0, 0, 256, 96));
		ABuffer a_256(Rect(0, 0, 256, 96));
		z_256.Fill(0x8000);
		a_256.Fill(0x7F);
		DepthBuffer = &z_256;
		AlphaBuffer = &a_256;
		int const ref_stride = ref_256.Stride() >> 1;
		int const ref_offsets[13] = {
			0, 0,
			ref_stride, ref_stride, ref_stride, ref_stride, ref_stride,
			2 * ref_stride, 2 * ref_stride, 2 * ref_stride,
			3 * ref_stride, 3 * ref_stride, 3 * ref_stride
		};
		MTRenderQueue::Begin_Pass(&ref_256, Rect(0, 0, 256, 96));
		MTRenderQueue::Try_Enqueue_Wave_Distort(
			ref_256, Rect(40, 0, 128, 96), dist_spans, 8, 30, 37, 40, 30, 400, FACING_S, 3, Point2D(30, 4), ref_offsets, false, 0);
		MTRenderQueue::End_Pass();

		bool wave_pitch_match = true;
		void const * dp = dst_256.Lock(Point2D(0, 0));
		void const * rp = ref_256.Lock(Point2D(0, 0));
		if (dp != nullptr && rp != nullptr) {
			int const pitch = dst_256.Stride();
			auto const * db = static_cast<unsigned char const *>(dp);
			auto const * rb = static_cast<unsigned char const *>(rp);
			for (int y = 30; y <= 37; ++y) {
				for (int x = 68; x <= 78; ++x) {
					if (reinterpret_cast<unsigned short const *>(db + y * pitch)[x]
						!= reinterpret_cast<unsigned short const *>(rb + y * pitch)[x]) {
						wave_pitch_match = false;
					}
				}
			}
		} else {
			wave_pitch_match = false;
		}
		if (rp != nullptr) ref_256.Unlock();
		if (dp != nullptr) dst_256.Unlock();
		TEST_CHECK(wave_pitch_match, "WaveDistort derived destination-pitch offsets matching native 256-wide render");
	}

	DepthBuffer = saved_z;
	AlphaBuffer = saved_a;
	return true;
}

// Verifies unified key+map FIFO, event-time Shift/Ctrl modifiers, Keyboard->Clear() purge boundary, external HWND capture preservation, and rejected rubber-band guard.
bool Test_Unified_Input_FIFO_Modifiers_Clear_And_Capture_Theft(void)
{
	std::printf("[ASYNC TEST 11] Unified key+map FIFO, event-time modifiers, Keyboard->Clear() & capture-theft preservation...\n");

	KeyboardClass * const saved_kb = Keyboard;
	KeyboardClass local_kb;
	Keyboard = &local_kb;

	Rect const tac_rect(0, 0, 640, 480);
	MTSimHost::Set_Simulated_Modifier_State_For_Test(true, ASYNC_MOD_CTRL);
	MTSimHost::Reset_Input_Queue_For_Test(tac_rect, Point2D(100, 100));

	// 1. Key '1' queued BEFORE Keyboard->Clear() MUST be purged by Keyboard->Clear(), while post-clear '2' (Ctrl down) and '3' (after Ctrl up) preserve event-time Ctrl!
	TEST_CHECK(MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, '1', 0), "Queued pre-clear Ctrl+1");
	Keyboard->Clear();
	TEST_CHECK(MTSimHost::Queued_Async_Message_Count_For_Test() == 0u, "Keyboard->Clear() purged pre-clear queued async keys");

	TEST_CHECK(MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, '2', 0), "Queued post-clear Ctrl+2");
	TEST_CHECK(MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYUP, VK_CONTROL, 0), "Queued Ctrl release before barrier");
	TEST_CHECK(MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, '3', 0), "Queued plain 3 after Ctrl release");

	// Simulator state at barrier now has Ctrl UP:
	MTSimHost::Set_Simulated_Modifier_State_For_Test(true, ASYNC_MOD_NONE);
	MTSimHost::Commit_Barrier_Input_And_Camera();

	unsigned short k_first = 0;
	unsigned short k_second = 0;
	while (local_kb.Check()) {
		unsigned short const k = local_kb.Get();
		if ((k & 0xFF) == '2') k_first = k;
		else if ((k & 0xFF) == '3') k_second = k;
		TEST_CHECK((k & 0xFF) != '1', "Pre-clear key '1' never replayed after Keyboard->Clear()");
	}
	TEST_CHECK((k_first & WWKEY_CTRL_BIT) != 0 && (k_second & WWKEY_CTRL_BIT) == 0,
		"Event-time Ctrl modifier preserved on '2' and cleared on '3' even when Ctrl was released before barrier");

	// 2. Event-time Shift modifier visible to Keyboard->Down(VK_SHIFT) during map message replay, and single-pass right-drag check:
	MTSimHost::Set_Simulated_Modifier_State_For_Test(true, ASYNC_MOD_SHIFT);
	MTSimHost::Reset_Input_Queue_For_Test(tac_rect, Point2D(100, 100));
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONDOWN, MK_LBUTTON | MK_SHIFT, MAKELPARAM(50, 50)),
		"Buffered Shift+LBUTTONDOWN");
	MTSimHost::Set_Simulated_Modifier_State_For_Test(true, ASYNC_MOD_NONE);
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(nullptr, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(100, 100)),
		"Buffered RBUTTONDOWN for single-pass drag");
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(nullptr, WM_RBUTTONUP, 0, MAKELPARAM(180, 170)),
		"Buffered RBUTTONUP displaced in same pump pass");

	struct ReplayTrace {
		std::vector<std::pair<UINT, bool>> Events;
	} trace;
	MTSimHost::Reconcile_Queued_Messages_For_Test(
		Point2D(100, 100),
		[](HWND, UINT msg, WPARAM, LPARAM, bool, Point2D, Point2D, void * ctx) {
			static_cast<ReplayTrace *>(ctx)->Events.push_back({msg, Keyboard->Down(static_cast<KeyNumType>(VK_SHIFT)) != 0});
		},
		&trace);
	MTSimHost::Set_Simulated_Modifier_State_For_Test(false, ASYNC_MOD_NONE);
	TEST_CHECK(trace.Events.size() == 3u
		&& trace.Events[0].first == WM_LBUTTONDOWN && trace.Events[0].second == true
		&& trace.Events[1].first == WM_RBUTTONDOWN && trace.Events[1].second == false
		&& trace.Events[2].first != WM_RBUTTONUP,
		"Event-time Shift visible via Keyboard->Down(VK_SHIFT) on press and single-pass right-drag emitted synthetic drag-end");

	// 3. External capture theft: replay recorded [WM_RBUTTONDOWN, WM_CAPTURECHANGED] with GetCapture() == hwnd2 preserved.
	struct NullTestMouse final : Mouse {
		Point2D Pt{320, 240};
		int SetCursorCalls{0};
		void Set_Cursor(Point2D const &, ShapeSet const *, int) override { ++SetCursorCalls; }
		bool Is_Hidden(void) const override { return false; }
		void Hide_Mouse(void) override {}
		void Show_Mouse(void) override {}
		void Release_Mouse(void) override {}
		void Capture_Mouse(void) override {}
		bool Is_Captured(void) const override { return false; }
		void Conditional_Hide_Mouse(Rect) override {}
		void Conditional_Show_Mouse(void) override {}
		int Get_Mouse_State(void) const override { return 0; }
		int Get_Mouse_X(void) const override { return Pt.X; }
		int Get_Mouse_Y(void) const override { return Pt.Y; }
		Point2D Get_Mouse_Point(void) const override { return Pt; }
		void Set_Mouse_Point(int x, int y) override { Pt = Point2D(x, y); }
		void Draw_Mouse(Surface *, bool = false) override {}
		void Erase_Mouse(Surface *, bool = false) override {}
		void Convert_Coordinate(int &, int &) const override {}
	};
	static std::atomic<int> g_CapChangedEvents{0};
	static char const * kCapCls = "RA2AsyncCapturePreserveWnd";
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == WM_CAPTURECHANGED) {
			g_CapChangedEvents.fetch_add(1, std::memory_order_relaxed);
			if (!MTSimHost::Is_Replaying_Barrier_Input()) {
				MTSimHost::Buffer_Async_Window_Message(h, m, w, l);
			}
			return 0;
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kCapCls;
	RegisterClassExA(&wc);

	HWND const hwnd1 = CreateWindowExA(0, kCapCls, "H1", WS_POPUP | WS_VISIBLE, 0, 0, 200, 200, nullptr, nullptr, wc.hInstance, nullptr);
	HWND const hwnd2 = CreateWindowExA(0, kCapCls, "H2", WS_POPUP | WS_VISIBLE, 220, 0, 200, 200, nullptr, nullptr, wc.hInstance, nullptr);
	HWND const saved_main_wnd = MainWindow;
	int const saved_game_act = GameActive;
	bool const saved_scen_act = ScenarioActive;
	bool const saved_tac_act = TacticalActive;
	Tactical * const saved_tac_ptr = TacticalMap;
	Mouse * const saved_mouse_ptr = MouseCursor;
	ScenarioClass * const saved_scen_ptr = Scen;
	RulesClass * const saved_rule_ptr = Rule;
	Rect const saved_tac_rc = TacticalRect;

	NullTestMouse local_mouse;
	Tactical local_tac;
	ScenarioClass local_scen;
	RulesClass local_rules;
	local_scen.Special.IsFogOfWar = false;
	Rule = &local_rules;
	Scen = &local_scen;
	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 32, 32), true, 0, false);
	Map.LocalRect = Rect(2, 2, 28, 28);
	Map.Fresh_Map();
	local_tac.Set_View_Dimensions(tac_rect);
	local_tac.Set_Tactical_Position(Coord(Cell(24, 24)));

	MainWindow = hwnd1;
	GameActive = 1;
	ScenarioActive = true;
	TacticalActive = true;
	TacticalMap = &local_tac;
	MouseCursor = &local_mouse;
	TacticalRect = tac_rect;

	MTSimHost::Reset_Input_Queue_For_Test(tac_rect, Point2D(local_tac.TacPixelX, local_tac.TacPixelY));
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(hwnd1, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(320, 240)), "Right-press on hwnd1");
	TEST_CHECK(GetCapture() == hwnd1, "Ingress press acquired capture on hwnd1");
	SetCapture(hwnd2);
	TEST_CHECK(GetCapture() == hwnd2, "External hwnd2 owns OS capture before barrier replay");
	bool const capture_owned_before_seq = (GetCapture() == hwnd2) && (MTSimHost::Queued_Async_Message_Count_For_Test() == 2u);
	int const cap_events_before_seq = g_CapChangedEvents.load(std::memory_order_relaxed);
	local_mouse.SetCursorCalls = 0;
	Map.*Scroll_Mouse_Down_Field(ScrollMouseDownTag{}) = false;
	MTSimHost::Commit_Barrier_Input_And_Camera();
	bool const seq_preserved_hwnd2 = capture_owned_before_seq
		&& (GetCapture() == hwnd2)
		&& (g_CapChangedEvents.load(std::memory_order_relaxed) == cap_events_before_seq)
		&& (local_mouse.SetCursorCalls > 0)
		&& (Map.*Scroll_Mouse_Down_Field(ScrollMouseDownTag{}) == false);

	// Also verify standalone buffered WM_RBUTTONDOWN replay while MainWindow == hwnd1 and GetCapture() == hwnd2.
	TEST_CHECK(MTSimHost::Buffer_Async_Window_Message(nullptr, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(320, 240)), "Queued press while hwnd2 owns capture");
	bool const capture_owned_before_press = (GetCapture() == hwnd2);
	int const cap_events_before_replay = g_CapChangedEvents.load(std::memory_order_relaxed);
	MTSimHost::Commit_Barrier_Input_And_Camera();
	bool const scroll_handler_ran = (Map.*Scroll_Mouse_Down_Field(ScrollMouseDownTag{}) == true);
	int const cap_events_after_replay = g_CapChangedEvents.load(std::memory_order_relaxed);
	bool const zero_os_capture_mutations = seq_preserved_hwnd2
		&& capture_owned_before_press
		&& (cap_events_after_replay == cap_events_before_replay)
		&& (GetCapture() == hwnd2);
	Map.*Scroll_Mouse_Down_Field(ScrollMouseDownTag{}) = false;
	ReleaseCapture();

	// 4. Rejected press (Repair mode active) must NEVER report accepted drag gesture or force IsRubberBand:
	bool const saved_repair = Map.IsRepairMode;
	Map.IsRepairMode = true;
	Async_Apply_Display_Rubber_Band(tac_rect, Point2D(20, 20), Point2D(140, 140));
	bool const rejected_not_accepted = !Async_Is_Display_Drag_Gesture_Accepted();
	Map.IsRepairMode = saved_repair;

	TacticalRect = saved_tac_rc;
	Rule = saved_rule_ptr;
	Scen = saved_scen_ptr;
	MouseCursor = saved_mouse_ptr;
	TacticalMap = saved_tac_ptr;
	TacticalActive = saved_tac_act;
	ScenarioActive = saved_scen_act;
	GameActive = saved_game_act;
	MainWindow = saved_main_wnd;
	DestroyWindow(hwnd2);
	DestroyWindow(hwnd1);
	Keyboard = saved_kb;

	TEST_CHECK(scroll_handler_ran && zero_os_capture_mutations,
		"Barrier replay executed ScrollClass::Message_Handler press guard with zero OS SetCapture theft");
	TEST_CHECK(rejected_not_accepted, "Rejected repair-mode gesture did not force IsRubberBand on DisplayClass");
	return true;
}

// Verifies race-free Request_Deferred_Close (no GameActive/ReadyToQuit write during loan), unfocused movie breakout, deferred WM_DESTROY, and checkpoint MTRuntime::Shutdown.
bool Test_Deferred_Close_Race_Free_And_Checkpoint_Runtime_Shutdown(void)
{
	std::printf("[ASYNC TEST 12] Race-free deferred close, unfocused breakout, deferred WM_DESTROY & checkpoint MTRuntime::Shutdown...\n");

	int const saved_game_active = GameActive;
	int const saved_ready_to_quit = ReadyToQuit;
	bool const saved_in_focus = GameInFocus;
	KeyboardClass * const saved_kb = Keyboard;
	KeyboardClass local_kb;
	Keyboard = &local_kb;

	GameActive = 1;
	ReadyToQuit = 0;
	GameInFocus = false;

	bool close_callback_ran = false;
	bool game_active_intact_on_sim_thread = false;
	bool unfocused_woke_and_injected_esc = false;
	bool defer_destroy_held_during_loan = false;

	MTSimHost::Set_Deferred_Close_Handler_For_Test(
		[](HWND, void * ctx) {
			*static_cast<bool *>(ctx) = true;
		},
		&close_callback_ran);

	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				MTSimHost::Set_Suppress_User_Movie_Breakout(true);
				local_kb.Message_Handler(nullptr, WM_KEYUP, VK_ESCAPE, 0);
				bool const suppressed_user_esc = (local_kb.Check() == 0);
				bool const deferred = MTSimHost::Request_Deferred_Close(nullptr);
				bool const woke_focus = (GameInFocus == true);
				unsigned short const injected = local_kb.Check();
				unsigned short const fetched = local_kb.Get();
				MTSimHost::Set_Suppress_User_Movie_Breakout(false);
				unfocused_woke_and_injected_esc = suppressed_user_esc && deferred && woke_focus
					&& injected == static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT)
					&& fetched == static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT);
			});
			// SimThread resumes after checkpoint: GameActive and ReadyToQuit MUST still be untouched!
			game_active_intact_on_sim_thread = (GameActive == 1 && ReadyToQuit == 0);
			MTSimHost::Run_On_Main_Thread([&]() {
				defer_destroy_held_during_loan = MTSimHost::Should_Defer_Window_Destroy();
			});
		},
		[]() {
			MTSimHost::Pump_Async_UI_Frame();
		});

	MTSimHost::Set_Deferred_Close_Handler_For_Test(nullptr, nullptr);
	bool const post_barrier_quit_applied = (GameActive == 0 && ReadyToQuit == 2 && MTSimHost::Is_Terminal_Shutdown());
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	GameActive = saved_game_active;
	ReadyToQuit = saved_ready_to_quit;
	GameInFocus = saved_in_focus;
	Keyboard = saved_kb;

	TEST_CHECK(unfocused_woke_and_injected_esc,
		"Unfocused checkpoint woke on deferred close and injected ESC breakout while suppressing ordinary user ESC");
	TEST_CHECK(game_active_intact_on_sim_thread,
		"Request_Deferred_Close did NOT race on GameActive or ReadyToQuit while SimThread was running");
	TEST_CHECK(defer_destroy_held_during_loan,
		"Should_Defer_Window_Destroy deferred WM_DESTROY teardown until after tick barrier");
	TEST_CHECK(close_callback_ran && post_barrier_quit_applied,
		"Deferred close applied GameActive=0 / ReadyToQuit=2 on Thread 0 after barrier");

	// Checkpoint MTRuntime::Shutdown(): must defer pool shutdown until SimThread finishes tick!
	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);
	MTSimHost::Set_Force_Async_For_Test(true);
	bool pools_alive_during_rest_of_tick = false;
	std::atomic<int> post_cp_sum{0};

	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([]() {
				MTRuntime::Shutdown();
			});
			pools_alive_during_rest_of_tick = (MTRuntime::Worker_Count() == 4 && MTRuntime::Render_Worker_Count() == 2);
			MTRuntime::Parallel_For(32, 4, [&](int b, int e, int) {
				for (int i = b; i < e; ++i) {
					post_cp_sum.fetch_add(1, std::memory_order_relaxed);
				}
			});
		},
		[]() {
			MTSimHost::Pump_Async_UI_Frame();
		});

	TEST_CHECK(pools_alive_during_rest_of_tick && post_cp_sum.load() == 32,
		"MTRuntime::Shutdown() inside checkpoint kept worker pools alive until SimThread finished tick");

	// Reconfigure pools cleanly for any subsequent test:
	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);
	return true;
}

// Verifies single present per composed subframe (zero intermediate primary Unlock/Blit_From presents), per-tick Option B invalidation, and checked present status.
bool Test_Checked_Presentation_And_Per_Tick_Fallback(void)
{
	std::printf("[ASYNC TEST 13] Single present per composed subframe, per-tick Option B invalidation & checked present...\n");

	Surface * const saved_vis = VisibleSurface;
	Surface * const saved_comp = CompositeSurface;
	Surface * const saved_tile = TileSurface;
	Tactical * const saved_tac = TacticalMap;
	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;
	HWND const saved_wnd = MainWindow;
	int const saved_vw = VideoModeWidth;
	int const saved_vh = VideoModeHeight;
	Rect const saved_tac_rect = TacticalRect;
	bool const saved_tac_active = TacticalActive;
	int const saved_frame = Frame;
	bool const saved_async_en = MTRuntime::Is_Async_Sim_Enabled();
	bool const saved_interp_en = MTInterp::Is_Enabled();

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);
	MTRuntime::Set_Async_Sim_Enabled(true);
	MTInterp::Set_Enabled(true);

	MainWindow = nullptr;
	VideoModeWidth = 320;
	VideoModeHeight = 240;
	DSurface * prim = DSurface::Create_Primary(nullptr);
	TEST_CHECK(prim != nullptr, "Created offscreen CpuPrimary DSurface for single-present verification");

	DSurface comp(320, 240);
	DSurface tile(320, 240);
	ZBuffer zbuf(Rect(0, 0, 320, 208));
	ABuffer abuf(Rect(0, 0, 320, 208));
	zbuf.Fill(0x8000);
	abuf.Fill(0x7F);
	tile.Fill_Rect(tile.Get_Rect(), 0x001F);
	comp.Fill_Rect(comp.Get_Rect(), 0x07E0);

	Tactical local_tac;
	local_tac.ZoomFactor = 1.0;
	local_tac.TacPixelX = 120;
	local_tac.TacPixelY = 140;

	ScenarioClass dummy_scen_buf;
	ScenarioClass * const saved_scen = Scen;
	Scen = &dummy_scen_buf;
	Scen->HoldCount = 0;

	VisibleSurface = prim;
	CompositeSurface = &comp;
	TileSurface = &tile;
	TacticalMap = &local_tac;
	DepthBuffer = &zbuf;
	AlphaBuffer = &abuf;
	TacticalRect = Rect(0, 0, 320, 208);
	TacticalActive = true;
	Frame = 10;

	// 1. Capture an Option A snapshot on Frame 10 and compose+present via Ensure_Tick_Presented():
	// ModernPresenter::Display_Counts().Frames MUST increment by EXACTLY 1 (no intermediate primary Unlock/Blit presents)!
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&comp, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(comp, Rect(24, 24, 32, 32), 0xFFE0);
	MTRenderQueue::End_Pass();
	bool const suppressed = MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();

	std::uint64_t const frames_before = ModernPresenter::Display_Counts().Frames;
	MTSimHost::Ensure_Tick_Presented();
	std::uint64_t const frames_after = ModernPresenter::Display_Counts().Frames;
	bool const exact_single_present = suppressed && ((frames_after - frames_before) == 1u);

	// 2. Capture Option B fallback on Frame 11 at camera (120, 140) with bright magenta (0xF81F), verify Option B survives Frame++ into Sync_Delay,
	// then verify Frame 12 invalidation materializes foreground (0x07FF at 12,12) while un-materialized Clear_Async_Snapshot rejects incomplete composite!
	Frame = 11;
	comp.Fill_Rect(comp.Get_Rect(), 0xF81F);
	MTSimHost::Begin_Committed_Render();
	bool const sync_blit_ok = prim->Blit_From(prim->Get_Rect(), TacticalRect, comp, comp.Get_Rect(), TacticalRect);
	MTSimHost::Notify_Update_Visible_Surface_Result(&comp, sync_blit_ok);
	MTSimHost::End_Committed_Render();
	// Main_Loop increments Frame BEFORE Sync_Delay: Option B captured for this generation MUST remain usable after Frame++!
	Frame = 12;
	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[]() {
			std::this_thread::sleep_for(std::chrono::milliseconds(12));
		},
		[]() {
			MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(Point2D(128, 140));
			MTSimHost::Pump_Async_UI_Frame();
		});
	MTSimHost::Set_Force_Async_For_Test(false);
	bool option_b_survived_frame_inc = false;
	if (void const * pp = prim->Lock(Point2D(40, 40))) {
		option_b_survived_frame_inc = (*static_cast<unsigned short const *>(pp) == 0xF81Fu);
		prim->Unlock();
	}

	// Frame 12a: Invalidate_Render_Snapshots() mid-tick materializes TileSurface (0x07E0) + suppressed foreground (0x07FF at 10..25,10..25) onto comp!
	local_tac.TacPixelX = 240;
	local_tac.TacPixelY = 260;
	tile.Fill_Rect(tile.Get_Rect(), 0x07E0);
	comp.Fill_Rect(comp.Get_Rect(), 0xF81F);
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&comp, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(comp, Rect(10, 10, 16, 16), 0x07FF);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTSimHost::Invalidate_Render_Snapshots();
	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	MTSimHost::Ensure_Tick_Presented();

	bool invalidated_materialized_fg_and_bg = false;
	if (void const * pp = prim->Lock(Point2D(0, 0))) {
		int const stride16 = prim->Stride() >> 1;
		auto const * base16 = static_cast<unsigned short const *>(pp);
		unsigned short const fg_px = base16[12 * stride16 + 12];
		unsigned short const bg_px = base16[50 * stride16 + 50];
		invalidated_materialized_fg_and_bg = (fg_px == 0x07FFu && bg_px == 0x07E0u);
		prim->Unlock();
	}

	// Frame 13: Direct Clear_Async_Snapshot() WITHOUT materializing suppressed foreground MUST NOT promote incomplete comp!
	Frame = 13;
	comp.Fill_Rect(comp.Get_Rect(), 0x07E0);
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&comp, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(comp, Rect(10, 10, 16, 16), 0x07FF);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTRenderQueue::Clear_Async_Snapshot();
	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	MTSimHost::Ensure_Tick_Presented();
	bool incomplete_composite_rejected = !MTSimHost::Did_Tick_Present_For_Test();
	if (void const * pp = prim->Lock(Point2D(50, 50))) {
		incomplete_composite_rejected = incomplete_composite_rejected && (*static_cast<unsigned short const *>(pp) == 0x0000u);
		prim->Unlock();
	}

	MTSimHost::Invalidate_Render_Snapshots();
	delete prim;
	ModernPresenter::Shutdown();

	Scen = saved_scen;
	MTInterp::Set_Enabled(saved_interp_en);
	MTRuntime::Set_Async_Sim_Enabled(saved_async_en);
	Frame = saved_frame;
	TacticalActive = saved_tac_active;
	TacticalRect = saved_tac_rect;
	VideoModeHeight = saved_vh;
	VideoModeWidth = saved_vw;
	MainWindow = saved_wnd;
	AlphaBuffer = saved_a;
	DepthBuffer = saved_z;
	TacticalMap = saved_tac;
	TileSurface = saved_tile;
	CompositeSurface = saved_comp;
	VisibleSurface = saved_vis;

	TEST_CHECK(exact_single_present, "Composed subframe submitted exactly 1 ModernPresenter present (zero intermediate primary Unlock presents)");
	TEST_CHECK(option_b_survived_frame_inc, "Option B generation remained valid across Frame++ for Sync_Delay");
	TEST_CHECK(invalidated_materialized_fg_and_bg, "Snapshot invalidation materialized both foreground (0x07FF) and background (0x07E0) without stale Frame 11 pixels");
	TEST_CHECK(incomplete_composite_rejected, "Un-materialized Clear_Async_Snapshot rejected incomplete CompositeSurface promotion");
	return true;
}

// Verifies direct WM_DESTROY breakout, locked-input discard, capture-recovery atomicity, FrameBatch failure propagation, WaveDistort/Wu subclip bounds, and LR modifiers.
bool Test_Round3_Edge_Cases_And_Bounds(void)
{
	std::printf("[ASYNC TEST 14] Direct WM_DESTROY, locked input, capture recovery, FrameBatch failure, Wave/Wu bounds & LR modifiers...\n");

	// 1. Direct WM_DESTROY (WITHOUT prior WM_CLOSE) during unfocused checkpoint wakes GameInFocus, triggers ESC breakout, and suppresses barrier input:
	static std::atomic<int> g_DefWndProcSysKeyCalls{0};
	static char const * kR3Cls = "RA2AsyncR3DestroyAndSysKeyWnd";
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == WM_DESTROY) {
			if (MTSimHost::Should_Defer_Window_Destroy()) {
				return 0;
			}
		}
		if (m == WM_SYSKEYDOWN || m == WM_SYSKEYUP) {
			g_DefWndProcSysKeyCalls.fetch_add(1, std::memory_order_relaxed);
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kR3Cls;
	RegisterClassExA(&wc);

	HWND destroy_hwnd = CreateWindowExA(0, kR3Cls, "DestroyDirect", WS_POPUP, 0, 0, 160, 120, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(destroy_hwnd != nullptr, "Created HWND for direct WM_DESTROY test");

	HWND const saved_main_wnd = MainWindow;
	bool const saved_focus = GameInFocus;
	int const saved_game_active = GameActive;
	int const saved_ready = ReadyToQuit;
	KeyboardClass * const saved_kb = Keyboard;
	KeyboardClass local_kb;
	Keyboard = &local_kb;
	MainWindow = destroy_hwnd;
	GameInFocus = false;
	GameActive = 1;
	ReadyToQuit = 0;

	MTSimHost::Reset_Input_Queue_For_Test(Rect(0, 0, 640, 480), Point2D(0, 0));
	MTSimHost::Buffer_Async_Keyboard_Message(destroy_hwnd, WM_KEYDOWN, 'A', 0);

	bool direct_destroy_woke_and_broke_out = false;
	bool main_wnd_still_set_mid_loan = false;
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				MTSimHost::Set_Suppress_User_Movie_Breakout(true);
				DestroyWindow(destroy_hwnd);
				bool const woke = (GameInFocus == true);
				unsigned short const esc1 = local_kb.Check();
				unsigned short const esc2 = local_kb.Get();
				MTSimHost::Set_Suppress_User_Movie_Breakout(false);
				direct_destroy_woke_and_broke_out = woke
					&& MTSimHost::Has_Deferred_Close()
					&& esc1 == static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT)
					&& esc2 == static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT);
				main_wnd_still_set_mid_loan = (MainWindow == destroy_hwnd);
			});
		},
		[]() {
			MTSimHost::Pump_Async_UI_Frame();
		});

	bool const post_destroy_cleaned = (MainWindow == nullptr && GameActive == 0 && ReadyToQuit == 2
		&& MTSimHost::Is_Terminal_Shutdown()
		&& MTSimHost::Queued_Async_Message_Count_For_Test() == 0u && local_kb.Check() == 0);
	MTSimHost::Reset_Terminal_Shutdown_For_Test();
	MainWindow = saved_main_wnd;
	GameInFocus = saved_focus;
	GameActive = saved_game_active;
	ReadyToQuit = saved_ready;
	TEST_CHECK(direct_destroy_woke_and_broke_out && main_wnd_still_set_mid_loan && post_destroy_cleaned,
		"Direct WM_DESTROY without WM_CLOSE woke unfocused checkpoint, injected ESC, suppressed queued input, and finished teardown post-barrier");

	// 2. Locked input discards gameplay clicks/wheel/keys even if unlocked before barrier; left/right Ctrl sides & single DefWindowProc; multi-loan drag before capture loss:
	MTSimHost::Reset_Input_Queue_For_Test(Rect(0, 0, 640, 480), Point2D(100, 100));
	MTSimHost::Set_Input_Locked_For_Test(true);
	MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(80, 80));
	MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONUP, 0, MAKELPARAM(80, 80));
	MTSimHost::Buffer_Async_Mouse_Wheel(-WHEEL_DELTA);
	MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, '1', 0);
	// Checkpoint unlocks input and clears keyboard before barrier: zero gameplay events from the locked period may survive!
	Keyboard->Clear();
	MTSimHost::Set_Input_Locked_For_Test(false);
	TEST_CHECK(MTSimHost::Queued_Async_Message_Count_For_Test() == 0u,
		"Clicks, wheel, and non-ESC keys pressed while input locked were discarded and cannot fire after unlock");

	// Left + Right Ctrl physical side tracking (releasing Left Ctrl keeps Ctrl active while Right Ctrl remains held):
	MTSimHost::Set_Simulated_Modifier_State_For_Test(true, ASYNC_MOD_NONE);
	MTSimHost::Reset_Input_Queue_For_Test(Rect(0, 0, 640, 480), Point2D(0, 0));
	MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, VK_CONTROL, 0);
	MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, VK_CONTROL, (1LL << 24));
	MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYUP, VK_CONTROL, 0);
	MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, '4', 0);
	MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYUP, VK_CONTROL, (1LL << 24));
	MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, '5', 0);
	MTSimHost::Commit_Barrier_Input_And_Camera();
	unsigned short k4 = 0;
	unsigned short k5 = 0;
	while (local_kb.Check()) {
		unsigned short const k = local_kb.Get();
		if ((k & 0xFF) == '4') k4 = k;
		else if ((k & 0xFF) == '5') k5 = k;
	}
	MTSimHost::Set_Simulated_Modifier_State_For_Test(false, ASYNC_MOD_NONE);
	TEST_CHECK((k4 & WWKEY_CTRL_BIT) != 0 && (k5 & WWKEY_CTRL_BIT) == 0,
		"Releasing Left Ctrl preserved aggregate Ctrl while Right Ctrl remained held");

	// Buffered WM_SYSKEYDOWN invokes DefWindowProc ONCE (not twice on barrier replay):
	HWND sys_hwnd = CreateWindowExA(0, kR3Cls, "SysKeyOnce", WS_POPUP, 0, 0, 120, 120, nullptr, nullptr, wc.hInstance, nullptr);
	WNDPROC const sys_proc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == WM_SYSCOMMAND) {
			g_DefWndProcSysKeyCalls.fetch_add(1, std::memory_order_relaxed);
			return 0;
		}
		return DefWindowProcA(h, m, w, l);
	};
	SetWindowLongPtrA(sys_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(sys_proc));
	g_DefWndProcSysKeyCalls.store(0, std::memory_order_relaxed);
	MTSimHost::Reset_Input_Queue_For_Test(Rect(0, 0, 640, 480), Point2D(0, 0));
	MTSimHost::Buffer_Async_Keyboard_Message(sys_hwnd, WM_SYSKEYDOWN, VK_F10, 0);
	MTSimHost::Buffer_Async_Keyboard_Message(sys_hwnd, WM_SYSKEYUP, VK_F10, (1LL << 31));
	int const after_ingress_syscmd = g_DefWndProcSysKeyCalls.load(std::memory_order_relaxed);
	MTSimHost::Commit_Barrier_Input_And_Camera();
	int const after_replay_syscmd = g_DefWndProcSysKeyCalls.load(std::memory_order_relaxed);
	while (local_kb.Check()) { local_kb.Get(); }
	DestroyWindow(sys_hwnd);
	Keyboard = saved_kb;
	TEST_CHECK(after_ingress_syscmd == after_replay_syscmd,
		"Barrier replay of buffered system key did not invoke DefWindowProc a second time");

	// Multi-loan drag release queued BEFORE WM_CAPTURECHANGED in same loan retains its persisted press anchor:
	Rect const drag_tac(0, 0, 640, 480);
	MTSimHost::Reset_Input_Queue_For_Test(drag_tac, Point2D(100, 100));
	MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(40, 50));
	MTSimHost::Reconcile_Queued_Messages_For_Test(
		Point2D(100, 100),
		[](HWND, UINT, WPARAM, LPARAM, bool, Point2D, Point2D, void *) {},
		nullptr);
	// Loan 2: drag release queued first, THEN external capture loss arrives before barrier!
	MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONUP, 0, MAKELPARAM(200, 210));
	// Mark WasRubberBand via multi-loan drag scenario (button down + up before capture loss):
	MTSimHost::Reset_Input_Queue_For_Test(drag_tac, Point2D(100, 100));
	MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(40, 50));
	MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONUP, 0, MAKELPARAM(200, 210));
	MTSimHost::Buffer_Async_Window_Message(reinterpret_cast<HWND>(1), WM_CAPTURECHANGED, 0, 0);
	struct AnchorCheck {
		bool SawSynth{false};
		Point2D Start{0, 0};
		Point2D End{0, 0};
	} achk;
	MTSimHost::Reconcile_Queued_Messages_For_Test(
		Point2D(100, 100),
		[](HWND, UINT msg, WPARAM, LPARAM, bool synth, Point2D s, Point2D e, void * ctx) {
			if (msg == WM_LBUTTONUP) {
				auto * out = static_cast<AnchorCheck *>(ctx);
				out->SawSynth = synth;
				out->Start = s;
				out->End = e;
			}
		},
		&achk);
	TEST_CHECK(achk.SawSynth && achk.Start == Point2D(40, 50) && achk.End == Point2D(200, 210),
		"WM_CAPTURECHANGED queued after WM_LBUTTONUP did not prematurely wipe the earlier release's drag anchor");

	// 3. Failed capture recovery (stale terrain protected on failed bg copy; invalid on failed relock) & FrameBatch / Backend::None present failures:
	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;
	Surface * const saved_vis = VisibleSurface;
	Surface * const saved_comp = CompositeSurface;
	Surface * const saved_tile = TileSurface;
	Tactical * const saved_tac = TacticalMap;
	Rect const saved_tac_rc = TacticalRect;
	bool const saved_tac_act = TacticalActive;
	int const saved_vw = VideoModeWidth;
	int const saved_vh = VideoModeHeight;

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);

	ZBuffer z_small(Rect(0, 0, 128, 128));
	ABuffer a_small(Rect(0, 0, 128, 128));
	z_small.Fill(0x8000);
	a_small.Fill(0x7F);
	DepthBuffer = &z_small;
	AlphaBuffer = &a_small;

	// 3a. Failed background copy (nullptr fallback tile) + mid-pass Flush MUST NOT paint foreground over stale terrain on target:
	DSurface stale_target(128, 128);
	stale_target.Fill_Rect(stale_target.Get_Rect(), 0x1234);
	MTRenderQueue::Arm_Async_Snapshot_Capture(nullptr, Rect(0, 0, 128, 128));
	MTRenderQueue::Begin_Pass(&stale_target, Rect(0, 0, 128, 128));
	MTRenderQueue::Try_Enqueue_Fill_Rect(stale_target, Rect(10, 10, 20, 20), 0xF800);
	MTRenderQueue::Flush();
	MTRenderQueue::End_Pass();
	bool stale_terrain_untouched = !MTRenderQueue::Last_Async_Fallback_Valid();
	if (void const * p = stale_target.Lock(Point2D(15, 15))) {
		stale_terrain_untouched = stale_terrain_untouched && (*static_cast<unsigned short const *>(p) == 0x1234u);
		stale_target.Unlock();
	}
	TEST_CHECK(stale_terrain_untouched, "Failed fallback background copy invalidated frame and did not flush foreground over stale terrain");

	// Successful background copy + failed relock MUST also mark Last_Async_Fallback_Valid() == false:
	struct FailRelockSurface final : DSurface {
		mutable bool FailNextLock{false};
		FailRelockSurface(int w, int h) : DSurface(w, h) {}
		bool Blit_From(Rect const & destrect, Surface const & source, Rect const & sourcerect, bool trans = false, bool unknown = true) override
		{
			bool const ok = DSurface::Blit_From(destrect, source, sourcerect, trans, unknown);
			FailNextLock = true;
			return ok;
		}
		void * Lock(Point2D point = Point2D(0, 0)) const override
		{
			if (FailNextLock) {
				return nullptr;
			}
			return DSurface::Lock(point);
		}
	};
	DSurface valid_bg(128, 128);
	valid_bg.Fill_Rect(valid_bg.Get_Rect(), 0x001F);
	FailRelockSurface relock_fail_target(128, 128);
	MTRenderQueue::Arm_Async_Snapshot_Capture(&valid_bg, Rect(0, 0, 128, 128));
	MTRenderQueue::Begin_Pass(&relock_fail_target, Rect(0, 0, 128, 128));
	MTRenderQueue::Try_Enqueue_Fill_Rect(relock_fail_target, Rect(10, 10, 20, 20), 0xF800);
	MTRenderQueue::Flush();
	MTRenderQueue::End_Pass();
	TEST_CHECK(!MTRenderQueue::Last_Async_Fallback_Valid(),
		"Successful background copy + failed relock invalidated fallback composite");

	ScenarioClass * const saved_scen_r3 = Scen;
	bool const saved_async_r3 = MTRuntime::Is_Async_Sim_Enabled();
	bool const saved_interp_r3 = MTInterp::Is_Enabled();
	ScenarioClass scen_r3;
	scen_r3.HoldCount = 0;
	Scen = &scen_r3;
	MTRuntime::Set_Async_Sim_Enabled(true);
	MTInterp::Set_Enabled(true);

	// 3b. FrameBatch backend flush failure (GDI HWND destroyed before ~FrameBatch()) & Backend::None rejection:
	HWND gdi_hwnd = CreateWindowExA(0, kR3Cls, "GdiBatchFail", WS_POPUP | WS_VISIBLE, 0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
	VideoModeWidth = 128;
	VideoModeHeight = 128;
	DSurface * gdi_prim = DSurface::Create_Primary(nullptr);
	TEST_CHECK(ModernPresenter::Initialize(gdi_hwnd, 128, 128, true), "Initialized GDI presenter backend");
	DSurface c128(128, 128);
	DSurface t128(128, 128);
	c128.Fill_Rect(c128.Get_Rect(), 0x07E0);
	t128.Fill_Rect(t128.Get_Rect(), 0x07E0);
	Tactical tac128;
	tac128.ZoomFactor = 2.0;
	tac128.TacPixelX = 333;
	tac128.TacPixelY = 444;
	VisibleSurface = gdi_prim;
	CompositeSurface = &c128;
	TileSurface = &t128;
	TacticalMap = &tac128;
	TacticalRect = Rect(0, 0, 128, 128);
	TacticalActive = true;

	MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(Point2D(10, 20));
	MTSimHost::Begin_Committed_Render();
	{
		ModernPresenter::FrameBatch batch;
		bool const queued_ok = gdi_prim->Blit_From(gdi_prim->Get_Rect(), TacticalRect, c128, c128.Get_Rect(), TacticalRect);
		MTSimHost::Notify_Update_Visible_Surface_Result(&c128, queued_ok);
		// Destroy GDI window BEFORE ~FrameBatch() flushes Display_Frame():
		DestroyWindow(gdi_hwnd);
	}
	MTSimHost::End_Committed_Render();
	bool const batch_fail_rejected = !MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(10, 20));

	// Backend::None must also reject presentation (including Option A subframe present):
	ModernPresenter::Shutdown();
	tac128.ZoomFactor = 1.0;
	Frame = 20;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&c128, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(c128, Rect(8, 8, 16, 16), 0xFFE0);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTSimHost::Ensure_Tick_Presented();
	bool const backend_none_rejected = !MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(10, 20));
	MTSimHost::Invalidate_Render_Snapshots();
	delete gdi_prim;
	MTInterp::Set_Enabled(saved_interp_r3);
	MTRuntime::Set_Async_Sim_Enabled(saved_async_r3);
	Scen = saved_scen_r3;
	TEST_CHECK(batch_fail_rejected && backend_none_rejected,
		"Failed ~FrameBatch() backend flush and Backend::None both prevented false TickPresentedAtLeastOnce / DisplayedTacPixel advance");

	// 4. Interior screen-space subclip normalization (x=200,w=50 on 632-wide left-sidebar surface -> local x=32 -> screen x=200),
	// WaveDistort wrapped-Z row-2 northward OOB protection, and Wu neighbor subclip containment:
	ZBuffer z_ls(Rect(0, 0, 632, 568));
	ABuffer a_ls(Rect(0, 0, 632, 568));
	z_ls.Fill(0x8000);
	a_ls.Fill(0x7F);
	DepthBuffer = &z_ls;
	AlphaBuffer = &a_ls;

	DSurface cap_632(632, 600);
	DSurface out_800(800, 600);
	out_800.Fill_Rect(out_800.Get_Rect(), 0x0000);
	MTRenderQueue::Arm_Async_Snapshot_Capture(&cap_632, Rect(0, 0, 632, 568));
	MTRenderQueue::Begin_Pass(&cap_632, Rect(168, 0, 632, 568));
	// Explicit screen-space subclip (200, 10, 50, 50) normalized once at caller by -168 to local (32, 10).
	TEST_CHECK(cap_632.Fill_Rect(MTRenderQueue::Normalize_Recording_Clip(&cap_632, Rect(200, 10, 50, 50)), Rect(0, 0, 12, 12), 0xFFE0),
		"Explicit screen-space subclip Fill_Rect");
	RGBClass wu_col(255, 255, 255);
	TEST_CHECK(MTRenderQueue::Try_Enqueue_Depth_Antialiased_Line(
		cap_632, Rect(168, 0, 632, 568), Point2D(10, 10), Point2D(90, 90), wu_col, 100, 100, false, true, true, true, 1.0f),
		"Queued Wu line for subclip neighbor containment check");
	MTRenderQueue::End_Pass();

	// Replay into tight interior subclip (188, 10, 40, 40) on out_800 (+168 bias):
	// Fill_Rect lands at screen (200, 10) and Wu coverage neighbors stay inside [188..227]x[10..49].
	Rect const tight_subclip(188, 10, 40, 40);
	TEST_CHECK(MTRenderQueue::Replay_Async_Snapshot(out_800, tight_subclip, 1.0f, 0, 0, 168, 0), "Replayed into tight interior subclip");
	bool subclip_fill_at_200 = false;
	bool wu_contained_in_subclip = true;
	if (void const * p = out_800.Lock(Point2D(0, 0))) {
		int const s16 = out_800.Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(p);
		subclip_fill_at_200 = (b16[15 * s16 + 205] == 0xFFE0u) && (b16[15 * s16 + 373] == 0x0000u);
		for (int y = 0; y < 80; ++y) {
			for (int x = 168; x < 260; ++x) {
				if (!tight_subclip.Is_Point_Within(Point2D(x, y)) && b16[y * s16 + x] != 0x0000u) {
					wu_contained_in_subclip = false;
				}
			}
		}
		out_800.Unlock();
	}
	MTRenderQueue::Clear_Async_Snapshot();
	TEST_CHECK(subclip_fill_at_200, "Interior screen-space subclip (200,10,50,50) translated once to local 32 -> screen 200");
	TEST_CHECK(wu_contained_in_subclip, "Wu antialiased line replay never wrote neighbor coverage pixels outside replay subclip");

	// WaveDistort wrapped-Z ring (scroll DepthBuffer near end so z_unwrapped == false) with FACING_N at row y=2:
	WaveClass::Init_Statics();
	DepthBuffer = &z_small;
	AlphaBuffer = &a_small;
	// Advance ZBuffer ring scroll near wrap boundary so start_y..end_y wraps the Z ring (z_unwrapped == false):
	z_small.Pan(0, 124, 0x8000);
	DSurface wave_edge(64, 64);
	wave_edge.Fill_Rect(wave_edge.Get_Rect(), 0x07E0);
	std::vector<Point2D> edge_spans(64, Point2D(2, 60));
	int const dummy_offs[13] = {0};
	MTRenderQueue::Begin_Pass(&wave_edge, Rect(0, 0, 64, 64));
	TEST_CHECK(MTRenderQueue::Try_Enqueue_Wave_Distort(
		wave_edge, Rect(0, 0, 64, 64), edge_spans.data(), static_cast<int>(edge_spans.size()),
		0, 63, 0, 0, 0, FACING_N, 3, Point2D(32, 32), dummy_offs, false, 0),
		"Queued wrapped-Z FACING_N sonic WaveDistort across top/bottom edges");
	TEST_CHECK(MTRenderQueue::Try_Enqueue_Wave_Distort(
		wave_edge, Rect(0, 0, 64, 64), edge_spans.data(), static_cast<int>(edge_spans.size()),
		0, 63, 0, 0, 0, FACING_S, 3, Point2D(32, 32), dummy_offs, false, 0),
		"Queued wrapped-Z FACING_S sonic WaveDistort across top/bottom edges");
	MTRenderQueue::End_Pass();

	VideoModeHeight = saved_vh;
	VideoModeWidth = saved_vw;
	TacticalActive = saved_tac_act;
	TacticalRect = saved_tac_rc;
	TacticalMap = saved_tac;
	TileSurface = saved_tile;
	CompositeSurface = saved_comp;
	VisibleSurface = saved_vis;
	AlphaBuffer = saved_a;
	DepthBuffer = saved_z;
	return true;
}

// Verifies emergency checkpoint unwind, live checkpoint lock, Option B retry, post-pan/AllocId identity, resize/iconic/queued present, and Wave/Wu/Fill bounds.
bool Test_Round4_Lifecycles_Surface_Identity_And_Present_Gates(void)
{
	std::printf("[ASYNC TEST 15] Emergency checkpoint unwind, live lock, Option B retry, post-pan AllocId, batch/iconic present & bounds...\n");

	// 1. Emergency_Exit() + Exit_Process(EXIT_FAILURE) inside a checkpoint unwinds cleanly to the barrier without hanging on MainWindow.
	static char const * kR4Cls = "RA2AsyncR4TestWnd";
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == WM_DESTROY && MTSimHost::Should_Defer_Window_Destroy()) {
			return 0;
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kR4Cls;
	RegisterClassExA(&wc);

	HWND em_hwnd = CreateWindowExA(0, kR4Cls, "EmergencyCP", WS_POPUP, 0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(em_hwnd != nullptr, "Created HWND for checkpoint Emergency_Exit test");

	HWND const saved_wnd = MainWindow;
	int const saved_ga = GameActive;
	int const saved_rq = ReadyToQuit;
	bool const saved_ignore = IgnoreInput;
	KeyboardClass * const saved_kb = Keyboard;
	KeyboardClass local_kb;
	Keyboard = &local_kb;

	struct EmergencyRecord {
		bool Called{false};
		bool IsExitProc{false};
		int ExitCode{0};
	} em_rec;
	MTSimHost::Set_Emergency_Exit_Handler_For_Test(
		[](bool is_exit_process, int exit_code, void * ctx) {
			auto * out = static_cast<EmergencyRecord *>(ctx);
			out->Called = true;
			out->IsExitProc = is_exit_process;
			out->ExitCode = exit_code;
		},
		&em_rec);

	MainWindow = em_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	bool code_after_exit_ran = false;
	bool sim_after_emergency_ran = false;
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				Emergency_Exit();
				Exit_Process(EXIT_FAILURE);
				code_after_exit_ran = true;
			});
			sim_after_emergency_ran = true;
		},
		[]() {
			MTSimHost::Pump_Async_UI_Frame();
		});
	MTSimHost::Set_Emergency_Exit_Handler_For_Test(nullptr, nullptr);
	bool const emergency_unwound_cleanly = em_rec.Called
		&& em_rec.IsExitProc
		&& (em_rec.ExitCode == EXIT_FAILURE)
		&& !code_after_exit_ran
		&& !sim_after_emergency_ran
		&& (GameActive == 0)
		&& (ReadyToQuit == 2)
		&& MTSimHost::Is_Terminal_Shutdown();
	MTSimHost::Reset_Terminal_Shutdown_For_Test();
	if (IsWindow(em_hwnd)) {
		DestroyWindow(em_hwnd);
	}
	MainWindow = saved_wnd;
	GameActive = saved_ga;
	ReadyToQuit = saved_rq;
	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);
	TEST_CHECK(emergency_unwound_cleanly,
		"Emergency_Exit + Exit_Process inside checkpoint unwound SimThread and ran terminal teardown at barrier without hanging");

	// 2. Lock_Scenario_Input + Unlock_Scenario_Input within one tick: ingress during checkpoint reads live IgnoreInput, not pre-checkpoint latch.
	IgnoreInput = false;
	MTSimHost::Reset_Input_Queue_For_Test(Rect(0, 0, 640, 480), Point2D(0, 0));
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				IgnoreInput = true;
				MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(70, 70));
				MTSimHost::Buffer_Async_Window_Message(nullptr, WM_LBUTTONUP, 0, MAKELPARAM(70, 70));
				MTSimHost::Buffer_Async_Keyboard_Message(nullptr, WM_KEYDOWN, '3', 0);
				local_kb.Clear();
			});
			MTSimHost::Run_On_Main_Thread([&]() {
				IgnoreInput = false;
			});
		},
		[]() {
			MTSimHost::Pump_Async_UI_Frame();
		});
	MTSimHost::Set_Force_Async_For_Test(false);
	IgnoreInput = saved_ignore;
	Keyboard = saved_kb;
	TEST_CHECK(MTSimHost::Queued_Async_Message_Count_For_Test() == 0u,
		"Clicks and keys pumped while live IgnoreInput was set inside a checkpoint were dropped before unlock");

	// 3. Option B failed background blit + Ensure_Tick_Presented retry, post-pan surface swap binding, and AllocId replacement invalidation.
	Surface * const saved_vis = VisibleSurface;
	Surface * const saved_comp = CompositeSurface;
	Surface * const saved_tile = TileSurface;
	Tactical * const saved_tac = TacticalMap;
	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;
	ScenarioClass * const saved_scen = Scen;
	Rect const saved_tac_rc = TacticalRect;
	bool const saved_tac_act = TacticalActive;
	int const saved_vw = VideoModeWidth;
	int const saved_vh = VideoModeHeight;
	int const saved_frame = Frame;
	bool const saved_async_en = MTRuntime::Is_Async_Sim_Enabled();
	bool const saved_interp_en = MTInterp::Is_Enabled();

	MTRuntime::Set_Async_Sim_Enabled(true);
	MTInterp::Set_Enabled(true);
	MainWindow = nullptr;
	VideoModeWidth = 128;
	VideoModeHeight = 128;
	DSurface * prim = DSurface::Create_Primary(nullptr);
	TEST_CHECK(prim != nullptr, "Created offscreen primary for Round-4 surface & retry tests");

	ZBuffer z128(Rect(0, 0, 128, 128));
	ABuffer a128(Rect(0, 0, 128, 128));
	z128.Fill(0x8000);
	a128.Fill(0x7F);
	DepthBuffer = &z128;
	AlphaBuffer = &a128;

	DSurface surf_a(128, 128);
	DSurface surf_b(128, 128);
	Tactical tac;
	ScenarioClass scen;
	scen.HoldCount = 0;
	Scen = &scen;
	VisibleSurface = prim;
	CompositeSurface = &surf_a;
	TileSurface = &surf_b;
	TacticalMap = &tac;
	TacticalRect = Rect(0, 0, 128, 128);
	TacticalActive = true;

	// 3a. Option B failed background blit rejects stale terrain publish and triggers composition retry in Ensure_Tick_Presented().
	tac.ZoomFactor = 2.0;
	tac.TacPixelX = 100;
	tac.TacPixelY = 100;
	Frame = 15;
	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	surf_a.Fill_Rect(surf_a.Get_Rect(), 0x1111);
	MTSimHost::Begin_Committed_Render();
	MTRenderQueue::Notify_Committed_Background_Blit(false);
	bool const failed_bg_blocked_publish = !MTRenderQueue::Last_Async_Fallback_Valid()
		&& !MTSimHost::Can_Publish_Committed_Composite();
	MTSimHost::End_Committed_Render();
	bool const failed_bg_not_credited = !MTSimHost::Did_Tick_Present_For_Test();

	std::uint64_t const orig_gen_3a = MTSimHost::Committed_Render_Generation_For_Test();
	struct RetryCtx {
		DSurface * Comp;
		int Calls{0};
	} retry_ctx{&surf_a, 0};
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(
		[](void * raw) {
			auto * c = static_cast<RetryCtx *>(raw);
			++c->Calls;
			c->Comp->Fill_Rect(c->Comp->Get_Rect(), 0x07E0);
			MTRenderQueue::Notify_Committed_Background_Blit(true);
		},
		&retry_ctx);
	MTSimHost::Ensure_Tick_Presented();
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(nullptr, nullptr);
	bool retry_painted_fresh_comp = (retry_ctx.Calls == 1)
		&& (MTSimHost::Committed_Render_Generation_For_Test() == orig_gen_3a)
		&& MTSimHost::Did_Tick_Present_For_Test();
	if (void const * p = prim->Lock(Point2D(32, 32))) {
		retry_painted_fresh_comp = retry_painted_fresh_comp && (*static_cast<unsigned short const *>(p) == 0x07E0u);
		prim->Unlock();
	}
	TEST_CHECK(failed_bg_blocked_publish && failed_bg_not_credited && retry_painted_fresh_comp,
		"Failed Option B background blit blocked stale publish and retried complete composition before crediting tick");

	// 3b. Post-pan surface swap between Begin_Committed_Render and On_Committed_Background_And_Sidebar_Ready + AllocId replacement check.
	tac.ZoomFactor = 1.0;
	tac.TacPixelX = 160;
	tac.TacPixelY = 180;
	Frame = 16;
	surf_a.Fill_Rect(surf_a.Get_Rect(), 0x001F);
	surf_b.Fill_Rect(surf_b.Get_Rect(), 0xF800);
	CompositeSurface = &surf_a;
	TileSurface = &surf_b;
	MTSimHost::Begin_Committed_Render();
	// Simulate Tactical::Render(DRAW_PASS_PAN) swapping CompositeSurface and TileSurface before background-ready hook.
	std::swap(CompositeSurface, TileSurface);
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(CompositeSurface, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(*CompositeSurface, Rect(16, 16, 16, 16), 0xFFE0);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTSimHost::Invalidate_Render_Snapshots();

	bool post_pan_materialized_ok = false;
	if (void const * p = surf_b.Lock(Point2D(0, 0))) {
		int const s16 = surf_b.Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(p);
		post_pan_materialized_ok = (b16[20 * s16 + 20] == 0xFFE0u) && (b16[60 * s16 + 60] == 0x001Fu);
		surf_b.Unlock();
	}

	// Replace CompositeSurface with a brand-new blank DSurface (new AllocId): old materialization MUST NOT carry over!
	DSurface replacement_comp(128, 128);
	replacement_comp.Fill_Rect(replacement_comp.Get_Rect(), 0x0000);
	CompositeSurface = &replacement_comp;
	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	MTSimHost::Ensure_Tick_Presented();
	bool const replacement_comp_rejected = !MTSimHost::Did_Tick_Present_For_Test();
	delete prim;
	ModernPresenter::Shutdown();
	TEST_CHECK(post_pan_materialized_ok && replacement_comp_rejected,
		"Post-pan surface swap materialized snapshot onto swapped composite and surface replacement invalidated stale materialization");

	// 4. Resize cancels pending FrameBatch record, iconic window skips draw without crediting, and outer FrameBatch flushes queued subframe.
	HWND gdi_hwnd = CreateWindowExA(0, kR4Cls, "GdiR4", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 160, 160, nullptr, nullptr, wc.hInstance, nullptr);
	DSurface * gdi_prim = DSurface::Create_Primary(nullptr);
	TEST_CHECK(ModernPresenter::Initialize(gdi_hwnd, 128, 128, true), "Initialized GDI presenter for Round-4 batch/iconic checks");
	VisibleSurface = gdi_prim;
	CompositeSurface = &surf_a;
	TileSurface = &surf_b;
	surf_a.Fill_Rect(surf_a.Get_Rect(), 0x07E0);
	surf_b.Fill_Rect(surf_b.Get_Rect(), 0x07E0);

	// 4a. Resize inside FrameBatch cancels the pending host record even when a post-resize Present flushes in the same generation.
	tac.ZoomFactor = 2.0;
	tac.TacPixelX = 400;
	tac.TacPixelY = 400;
	MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(Point2D(25, 35));
	MTSimHost::Begin_Committed_Render();
	{
		ModernPresenter::FrameBatch batch;
		bool const q_ok = gdi_prim->Blit_From(gdi_prim->Get_Rect(), TacticalRect, surf_a, surf_a.Get_Rect(), TacticalRect);
		MTSimHost::Notify_Update_Visible_Surface_Result(&surf_a, q_ok);
		MTSimHost::End_Committed_Render();
		ModernPresenter::Resize(160, 160);
		std::vector<std::uint16_t> post_resize_pixels(160 * 160, 0u);
		ModernPresenter::Present(post_resize_pixels.data(), 160 * 2, nullptr);
	}
	bool const resize_canceled_credit = !MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(25, 35));

	// 4b. Iconic window skips backend draw without crediting TickPresentedAtLeastOnce.
	ModernPresenter::Resize(128, 128);
	ShowWindow(gdi_hwnd, SW_MINIMIZE);
	MTSimHost::Begin_Committed_Render();
	bool const iconic_blit_ret = gdi_prim->Blit_From(gdi_prim->Get_Rect(), TacticalRect, surf_a, surf_a.Get_Rect(), TacticalRect);
	MTSimHost::Notify_Update_Visible_Surface_Result(&surf_a, iconic_blit_ret);
	MTSimHost::End_Committed_Render();
	bool const iconic_not_credited = (IsIconic(gdi_hwnd) != FALSE) && !MTSimHost::Did_Tick_Present_For_Test();
	ShowWindow(gdi_hwnd, SW_RESTORE);

	// 4c. Ensure_Tick_Presented() inside an outer FrameBatch keeps the queued panned subframe instead of overwriting with committed fallback.
	tac.ZoomFactor = 1.0;
	tac.TacPixelX = 390;
	tac.TacPixelY = 390;
	Frame = 30;
	MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(Point2D(390, 390));
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&surf_a, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(surf_a, Rect(12, 12, 16, 16), 0x07FF);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTSimHost::Set_Live_Only_Camera_Tac_Pixel_For_Test(Point2D(402, 394));
	bool queued_before_outer_flush = false;
	Point2D displayed_before_outer_flush(0, 0);
	{
		ModernPresenter::FrameBatch outer_batch;
		MTSimHost::Ensure_Tick_Presented();
		queued_before_outer_flush = !MTSimHost::Did_Tick_Present_For_Test();
		displayed_before_outer_flush = MTSimHost::Displayed_Tac_Pixel_For_Test();
	}
	bool const queued_subframe_flushed_with_panned_cam = queued_before_outer_flush
		&& (displayed_before_outer_flush == Point2D(390, 390))
		&& MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(402, 394));

	MTSimHost::Invalidate_Render_Snapshots();
	delete gdi_prim;
	ModernPresenter::Shutdown();
	DestroyWindow(gdi_hwnd);
	TEST_CHECK(resize_canceled_credit, "Resize inside FrameBatch canceled pending host record even when a post-resize frame flushed");
	TEST_CHECK(iconic_not_credited, "Iconic window skipped backend draw without falsely crediting TickPresentedAtLeastOnce");
	TEST_CHECK(queued_subframe_flushed_with_panned_cam, "Outer FrameBatch preserved queued panned subframe instead of overwriting with fallback");

	// 5. Eastward wrapped WaveDistort clip-bound sampling, shallow bottom-edge Wu neighbor read bounds, and 1-arg local DSurface::Fill_Rect.
	ZBuffer z_632(Rect(0, 0, 632, 568));
	ABuffer a_632(Rect(0, 0, 632, 568));
	z_632.Fill(0x8000);
	a_632.Fill(0x7F);
	DepthBuffer = &z_632;
	AlphaBuffer = &a_632;
	z_632.Pan(0, 560, 0x8000);

	DSurface wave_800(800, 600);
	wave_800.Fill_Rect(wave_800.Get_Rect(), 0xF81F);
	wave_800.Fill_Rect(Rect(0, 0, 632, 568), 0x07E0);
	std::vector<Point2D> east_spans(60, Point2D(600, 631));
	int const zero_offs[13] = {0};
	MTRenderQueue::Begin_Pass(&wave_800, Rect(0, 0, 632, 568));
	TEST_CHECK(MTRenderQueue::Try_Enqueue_Wave_Distort(
		wave_800, Rect(0, 0, 632, 568), east_spans.data(), static_cast<int>(east_spans.size()),
		20, 79, 0, 0, 0, FACING_E, 3, Point2D(616, 50), zero_offs, false, 0),
		"Queued wrapped-Z FACING_E WaveDistort at right boundary of 632-wide clip on 800-wide surface");
	MTRenderQueue::End_Pass();
	bool east_wave_no_poison = true;
	if (void const * p = wave_800.Lock(Point2D(0, 0))) {
		int const s16 = wave_800.Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(p);
		for (int y = 20; y < 80; ++y) {
			for (int x = 596; x < 632; ++x) {
				if ((b16[y * s16 + x] & 0xF81Fu) != 0) {
					east_wave_no_poison = false;
				}
			}
		}
		wave_800.Unlock();
	}

	DSurface cap_632(632, 600);
	DSurface out_800(800, 600);
	out_800.Fill_Rect(out_800.Get_Rect(), 0xF800);
	Rect const subclip(188, 10, 40, 40);
	out_800.Fill_Rect(subclip, 0x0000);
	MTRenderQueue::Arm_Async_Snapshot_Capture(&cap_632, Rect(0, 0, 632, 568));
	MTRenderQueue::Begin_Pass(&cap_632, Rect(168, 0, 632, 568));
	TEST_CHECK(cap_632.Fill_Rect(Rect(20, 10, 12, 12), 0x07FF), "1-arg local Fill_Rect inside biased recording pass");
	RGBClass green_line(0, 255, 0);
	TEST_CHECK(MTRenderQueue::Try_Enqueue_Depth_Antialiased_Line(
		cap_632, Rect(168, 0, 632, 568), Point2D(188, 49), Point2D(227, 49), green_line, 100, 100, false, true, true, true, 1.0f),
		"Queued shallow X-major Wu line along bottom edge of replay subclip");
	MTRenderQueue::End_Pass();
	TEST_CHECK(MTRenderQueue::Replay_Async_Snapshot(out_800, subclip, 1.0f, 0, 0, 168, 0), "Replayed 1-arg Fill_Rect and bottom-edge Wu line");

	bool local_fill_at_188 = false;
	bool shallow_wu_no_outside_read_or_write = true;
	if (void const * p = out_800.Lock(Point2D(0, 0))) {
		int const s16 = out_800.Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(p);
		local_fill_at_188 = (b16[15 * s16 + 192] == 0x07FFu);
		for (int x = 188; x < 228; ++x) {
			if ((b16[49 * s16 + x] & 0xF800u) != 0 || b16[50 * s16 + x] != 0xF800u) {
				shallow_wu_no_outside_read_or_write = false;
			}
		}
		out_800.Unlock();
	}
	MTRenderQueue::Clear_Async_Snapshot();

	MTInterp::Set_Enabled(saved_interp_en);
	MTRuntime::Set_Async_Sim_Enabled(saved_async_en);
	Frame = saved_frame;
	VideoModeHeight = saved_vh;
	VideoModeWidth = saved_vw;
	TacticalActive = saved_tac_act;
	TacticalRect = saved_tac_rc;
	Scen = saved_scen;
	TacticalMap = saved_tac;
	TileSurface = saved_tile;
	CompositeSurface = saved_comp;
	VisibleSurface = saved_vis;
	AlphaBuffer = saved_a;
	DepthBuffer = saved_z;

	TEST_CHECK(east_wave_no_poison, "Wrapped-Z FACING_E WaveDistort at x=631 on 800-wide surface never sampled unpopulated columns >= 632");
	TEST_CHECK(local_fill_at_188, "1-arg surface-local DSurface::Fill_Rect preserved local coordinates without double-subtracting origin");
	TEST_CHECK(shallow_wu_no_outside_read_or_write, "Shallow bottom-edge Wu line neither read nor wrote neighbor pixels outside subclip");
	return true;
}

// Verifies Round-5 loan-tail WM_DESTROY, post-Option-A zoom redraw, Option B same-gen recovery, failed pan blit, full replacement, wheel lock, wave crop & 2-arg local subclip.
bool Test_Round5_Zoom_Pan_Replacement_Occlusion_WaveCrop_And_WheelLock(void)
{
	std::printf("[ASYNC TEST 16] Loan-tail WM_DESTROY, post-Option-A zoom redraw, pan-fail fullredraw, batch replacement, wheel lock & wave crop...\n");

	static char const * kR5Cls = "RA2AsyncR5TestWnd";
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == WM_DESTROY) {
			return Windows_Procedure(h, m, w, l);
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kR5Cls;
	RegisterClassExA(&wc);

	// 1. Loan-tail WM_DESTROY race (SimThread finished SimTickDone == true while Thread 0 is still in ui_pump_fn) + immediate WM_DESTROY with ReadyToQuit == 0.
	HWND const saved_wnd = MainWindow;
	int const saved_ga = GameActive;
	int const saved_rq = ReadyToQuit;
	bool const saved_ignore = IgnoreInput;
	bool const saved_tac_act = TacticalActive;
	KeyboardClass * const saved_kb = Keyboard;
	KeyboardClass local_kb;
	Keyboard = &local_kb;

	ScenarioClass * const saved_scen = Scen;
	RulesClass * const saved_rule = Rule;
	ScenarioClass scen;
	RulesClass rules;
	scen.HoldCount = 0;
	scen.Special.IsFogOfWar = false;
	Scen = &scen;
	Rule = &rules;

	HWND tail_hwnd = CreateWindowExA(0, kR5Cls, "TailDestroy", WS_POPUP, 0, 0, 96, 96, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(tail_hwnd != nullptr, "Created HWND for loan-tail WM_DESTROY race check");
	MainWindow = tail_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	HANDLE pump_entered_ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	TEST_CHECK(pump_entered_ev != nullptr, "Created pump-entry event for loan-tail WM_DESTROY ordering");
	bool destroy_attempted = false;
	bool tick_done_before_destroy = false;
	bool deferred_in_loan_tail = false;
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			WaitForSingleObject(pump_entered_ev, 5000);
		},
		[&]() {
			if (!destroy_attempted) {
				SetEvent(pump_entered_ev);
				auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
				while (!MTSimHost::Is_Sim_Tick_Done_For_Test()
					&& std::chrono::steady_clock::now() < deadline) {
					SwitchToThread();
				}
				tick_done_before_destroy = MTSimHost::Is_Sim_Tick_Done_For_Test();
				DestroyWindow(tail_hwnd);
				deferred_in_loan_tail = (MainWindow == tail_hwnd) && MTSimHost::Has_Deferred_Close();
				destroy_attempted = true;
			}
		});
	MTSimHost::Set_Force_Async_For_Test(false);
	CloseHandle(pump_entered_ev);
	bool const loan_tail_terminal = tick_done_before_destroy
		&& deferred_in_loan_tail
		&& (MainWindow == nullptr)
		&& (GameActive == 0)
		&& (ReadyToQuit == 2)
		&& MTSimHost::Is_Terminal_Shutdown();
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	HWND imm_hwnd = CreateWindowExA(0, kR5Cls, "ImmDestroy", WS_POPUP, 0, 0, 96, 96, nullptr, nullptr, wc.hInstance, nullptr);
	MainWindow = imm_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	DestroyWindow(imm_hwnd);
	bool const imm_destroy_terminal = (MainWindow == nullptr)
		&& (GameActive == 0)
		&& (ReadyToQuit == 2)
		&& MTSimHost::Is_Terminal_Shutdown();
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	// 2. Locked movie playback blocks live mouse wheel (both IgnoreInput==true and checkpoint !TacticalActive) while allowing breakout keys.
	IgnoreInput = true;
	TacticalActive = false;
	bool const locked_movie_blocks_wheel = MTSimHost::Should_Block_Live_Mouse_Wheel();
	IgnoreInput = false;
	bool checkpoint_movie_blocks_wheel_allows_esc = false;
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				TacticalActive = false;
				bool const blocked_wheel = MTSimHost::Should_Block_Live_Mouse_Wheel();
				bool const unguarded_keys = !MTSimHost::Is_Async_Ingress_Guarded();
				local_kb.Message_Handler(nullptr, WM_KEYUP, VK_ESCAPE, 0);
				unsigned short const k = local_kb.Check() ? local_kb.Get() : 0;
				checkpoint_movie_blocks_wheel_allows_esc = blocked_wheel && unguarded_keys
					&& (k == static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT));
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);

	MainWindow = saved_wnd;
	GameActive = saved_ga;
	ReadyToQuit = saved_rq;
	IgnoreInput = saved_ignore;
	TacticalActive = saved_tac_act;
	Keyboard = saved_kb;
	TEST_CHECK(loan_tail_terminal && imm_destroy_terminal,
		"Loan-tail WM_DESTROY after SimTickDone deferred cleanly and both destroy paths enforced terminal GameActive=0/ReadyToQuit=2");
	TEST_CHECK(locked_movie_blocks_wheel && checkpoint_movie_blocks_wheel_allows_esc,
		"Locked and checkpoint movie playback blocked sidebar mouse wheel while keeping ESC breakout live");

	// 3. Post-Option-A zoomed checkpoint direct render, same-generation Option B recovery, failed pan Blit_From fullredraw, and FrameBatch replacement.
	Surface * const saved_vis = VisibleSurface;
	Surface * const saved_comp = CompositeSurface;
	Surface * const saved_tile = TileSurface;
	Surface * const saved_log = LogicalSurface;
	Tactical * const saved_tac = TacticalMap;
	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;
	Rect const saved_tac_rc = TacticalRect;
	int const saved_vw = VideoModeWidth;
	int const saved_vh = VideoModeHeight;
	int const saved_frame = Frame;
	bool const saved_async_en = MTRuntime::Is_Async_Sim_Enabled();
	bool const saved_interp_en = MTInterp::Is_Enabled();

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);
	MTRuntime::Set_Async_Sim_Enabled(true);
	MTInterp::Set_Enabled(true);

	MainWindow = nullptr;
	VideoModeWidth = 128;
	VideoModeHeight = 128;
	DSurface * prim = DSurface::Create_Primary(nullptr);
	ZBuffer z128(Rect(0, 0, 128, 128));
	ABuffer a128(Rect(0, 0, 128, 128));
	z128.Fill(0x8000);
	a128.Fill(0x7F);
	DepthBuffer = &z128;
	AlphaBuffer = &a128;

	DSurface surf_a(128, 128);
	DSurface surf_b(128, 128);
	surf_a.Fill_Rect(surf_a.Get_Rect(), 0x001F);
	surf_b.Fill_Rect(surf_b.Get_Rect(), 0x001F);
	Tactical tac;
	VisibleSurface = prim;
	CompositeSurface = &surf_a;
	TileSurface = &surf_b;
	LogicalSurface = &surf_a;
	TacticalMap = &tac;
	TacticalRect = Rect(0, 0, 128, 128);
	TacticalActive = true;

	// 3a. Healthy Option A snapshot leaves AsyncFallbackMaterialized==false; subsequent direct zoom redraw MUST compose & present foreground!
	tac.ZoomFactor = 1.0;
	tac.TacPixelX = 120;
	tac.TacPixelY = 120;
	Frame = 40;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&surf_a, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(surf_a, Rect(8, 8, 16, 16), 0xFFE0);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	bool const pre_zoom_unmaterialized = !MTRenderQueue::Last_Async_Fallback_Valid();

	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	MTSimHost::Discard_Render_Snapshots();
	tac.ZoomFactor = 2.0;
	bool zoom_fg_allowed = false;
	bool zoom_can_publish = false;
	{
		MTSimHost::ScopedDirectRenderScope direct_scope;
		ModernPresenter::FrameBatch batch;
		bool const bg_ok = surf_a.Blit_From(TacticalRect, surf_b, TacticalRect);
		MTRenderQueue::Notify_Committed_Background_Blit(bg_ok);
		zoom_fg_allowed = MTRenderQueue::Last_Async_Fallback_Valid();
		surf_a.Fill_Rect(Rect(48, 48, 32, 32), 0x07E0);
		zoom_can_publish = !MTSimHost::Should_Suppress_Committed_Blit() && MTSimHost::Can_Publish_Committed_Composite();
		if (zoom_can_publish) {
			MTSimHost::ScopedTacticalPresentSubmit sub(true, TacticalRect);
			bool const pb = prim->Blit_From(prim->Get_Rect(), TacticalRect, surf_a, surf_a.Get_Rect(), TacticalRect);
			MTSimHost::Notify_Update_Visible_Surface_Result(&surf_a, pb);
		}
	}
	bool zoom_presented_ok = pre_zoom_unmaterialized && zoom_fg_allowed && zoom_can_publish && MTSimHost::Did_Tick_Present_For_Test();
	if (void const * p = prim->Lock(Point2D(56, 56))) {
		zoom_presented_ok = zoom_presented_ok && (*static_cast<unsigned short const *>(p) == 0x07E0u);
		prim->Unlock();
	}
	TEST_CHECK(zoom_presented_ok, "Direct zoomed redraw after healthy Option A capture composed foreground and presented before zoom pause");

	// 3b. Checkpoint replacing CompositeSurface retains owned OptionBFallback pixels and restores the replacement composite in the same generation.
	tac.ZoomFactor = 1.0;
	surf_a.Fill_Rect(surf_a.Get_Rect(), 0x07FF);
	MTSimHost::Begin_Committed_Render();
	{
		MTSimHost::ScopedTacticalPresentSubmit sub(true, TacticalRect);
		bool const pb = prim->Blit_From(prim->Get_Rect(), TacticalRect, surf_a, surf_a.Get_Rect(), TacticalRect);
		MTSimHost::Notify_Update_Visible_Surface_Result(&surf_a, pb);
	}
	MTSimHost::End_Committed_Render();
	std::uint64_t const gen_3b = MTSimHost::Committed_Render_Generation_For_Test();
	DSurface replaced_3b(128, 128);
	replaced_3b.Fill_Rect(replaced_3b.Get_Rect(), 0x0000);
	int retry_3b_calls = 0;
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(
		[](void * ctx) { ++(*static_cast<int *>(ctx)); },
		&retry_3b_calls);
	CompositeSurface = &surf_a;
	MTSimHost::Begin_Committed_Render();
	{
		ModernPresenter::FrameBatch b;
		MTSimHost::ScopedTacticalPresentSubmit sub(true, TacticalRect);
		bool const pb = prim->Blit_From(prim->Get_Rect(), TacticalRect, surf_a, surf_a.Get_Rect(), TacticalRect);
		MTSimHost::Notify_Update_Visible_Surface_Result(&surf_a, pb);
		MTSimHost::End_Committed_Render();
		ModernPresenter::Resize(128, 128);
		MTSimHost::Notify_Presenter_Pending_Canceled();
	}
	std::uint64_t const gen_3b_restore = MTSimHost::Committed_Render_Generation_For_Test();
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				surf_a.Fill_Rect(surf_a.Get_Rect(), 0xF800);
				surf_b.Fill_Rect(surf_b.Get_Rect(), 0xF800);
				replaced_3b.Fill_Rect(replaced_3b.Get_Rect(), 0x0000);
				CompositeSurface = &replaced_3b;
				LogicalSurface = &replaced_3b;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	MTSimHost::Ensure_Tick_Presented();
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(nullptr, nullptr);
	bool same_gen_optb_restored = (retry_3b_calls == 0)
		&& (CompositeSurface == &replaced_3b)
		&& (gen_3b_restore > gen_3b)
		&& (MTSimHost::Committed_Render_Generation_For_Test() == gen_3b_restore)
		&& MTSimHost::Did_Tick_Present_For_Test();
	if (void const * cp = replaced_3b.Lock(Point2D(40, 40))) {
		same_gen_optb_restored = same_gen_optb_restored && (*static_cast<unsigned short const *>(cp) == 0x07FFu);
		replaced_3b.Unlock();
	} else {
		same_gen_optb_restored = false;
	}
	if (void const * p = prim->Lock(Point2D(40, 40))) {
		same_gen_optb_restored = same_gen_optb_restored && (*static_cast<unsigned short const *>(p) == 0x07FFu);
		prim->Unlock();
	} else {
		same_gen_optb_restored = false;
	}
	TEST_CHECK(same_gen_optb_restored, "Checkpoint CompositeSurface replacement retained OptionBFallback and restored replacement composite without Map.Render");

	// 3c. Failed pan Blit_From in DRAW_PASS_PAN must NOT swap poison CompositeSurface into TileSurface and MUST force fullredraw on DRAW_PASS_BACKGROUND.
	struct FailOncePanSurface final : DSurface {
		bool FailNextBlit{true};
		FailOncePanSurface(int w, int h) : DSurface(w, h) {}
		bool Blit_From(Rect const & d, Surface const & s, Rect const & sr, bool t = false, bool u = true) override
		{
			if (FailNextBlit) {
				FailNextBlit = false;
				return false;
			}
			return DSurface::Blit_From(d, s, sr, t, u);
		}
	};
	FailOncePanSurface pan_comp(128, 128);
	DSurface pan_tile(128, 128);
	pan_comp.Fill_Rect(pan_comp.Get_Rect(), 0xF81F);
	pan_tile.Fill_Rect(pan_tile.Get_Rect(), 0x07E0);
	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 16, 16), true, 0, false);
	Map.LocalRect = Rect(1, 1, 14, 14);
	Map.Fresh_Map();
	Rect const saved_play_rect = Map.PlayRect;
	Map.PlayRect = Rect(0, 0, 0, 0);
	tac.Set_View_Dimensions(Rect(0, 0, 128, 128));
	tac.Set_Tactical_Position(Coord(Cell(8, 8)));
	CompositeSurface = &pan_comp;
	TileSurface = &pan_tile;
	LogicalSurface = CompositeSurface;
	pan_comp.FailNextBlit = false;
	tac.Render(CompositeSurface, true, DRAW_PASS_BACKGROUND);
	pan_comp.Fill_Rect(pan_comp.Get_Rect(), 0xF81F);
	z128.Fill(0x1234);
	pan_comp.FailNextBlit = true;
	tac.TacPixelX += 8;
	tac.TacPixelY += 8;
	tac.Render(CompositeSurface, false, DRAW_PASS_PAN);
	bool const did_not_swap_poison_into_tile = (TileSurface == &pan_tile) && (CompositeSurface == &pan_comp);
	bool z_cleared_on_pan_fail = false;
	if (Surface * zs = z128.Get_Surface()) {
		if (void const * zp = zs->Lock(Point2D(32, 32))) {
			z_cleared_on_pan_fail = (*static_cast<unsigned short const *>(zp) == 0xFFFFu);
			zs->Unlock();
		}
	}
	tac.Render(CompositeSurface, false, DRAW_PASS_BACKGROUND);
	Map.PlayRect = saved_play_rect;
	bool pan_recovered_no_poison = did_not_swap_poison_into_tile && z_cleared_on_pan_fail;
	if (void const * p = CompositeSurface->Lock(Point2D(64, 64))) {
		pan_recovered_no_poison = pan_recovered_no_poison && (*static_cast<unsigned short const *>(p) == 0x07E0u);
		CompositeSurface->Unlock();
	}
	TEST_CHECK(pan_recovered_no_poison, "Failed pan Blit_From avoided swapping uncopied composite into TileSurface and forced full terrain redraw");

	// 3d. Outer FrameBatch: disjoint sidebar update retains pending camera; full-frame replacement cancels it; occluded flush skips credit.
	CompositeSurface = &surf_a;
	TileSurface = &surf_b;
	surf_a.Fill_Rect(surf_a.Get_Rect(), 0x07E0);
	surf_b.Fill_Rect(surf_b.Get_Rect(), 0x07E0);
	TacticalRect = Rect(32, 0, 96, 128);
	tac.ZoomFactor = 1.0;
	tac.TacPixelX = 300;
	tac.TacPixelY = 300;
	Frame = 0;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();
	Frame = 45;
	MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(Point2D(300, 300));
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&surf_a, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(surf_a, Rect(40, 12, 16, 16), 0xFFE0);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTSimHost::Set_Live_Only_Camera_Tac_Pixel_For_Test(Point2D(308, 304));
	std::vector<std::uint16_t> sidebar_pixels(128 * 128, 0x001Fu);
	{
		ModernPresenter::FrameBatch outer_batch;
		MTSimHost::Ensure_Tick_Presented();
		RECT sidebar_dirty{0, 0, 32, 128};
		ModernPresenter::Present(sidebar_pixels.data(), 128 * 2, &sidebar_dirty);
	}
	bool const disjoint_sidebar_retained_cam = MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(308, 304));

	tac.TacPixelX = 308;
	tac.TacPixelY = 304;
	Frame = 46;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&surf_a, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(surf_a, Rect(40, 12, 16, 16), 0xFFE0);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTSimHost::Set_Live_Only_Camera_Tac_Pixel_For_Test(Point2D(318, 310));
	{
		ModernPresenter::FrameBatch outer_batch;
		MTSimHost::Ensure_Tick_Presented();
		ModernPresenter::Present(sidebar_pixels.data(), 128 * 2, nullptr);
	}
	bool const full_replacement_canceled_cam = !MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(308, 304));

	// Occluded present skips immediate credit while retaining pending camera until subsequent WM_PAINT Repaint() draws non-skipped:
	Frame = 47;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&surf_a, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(surf_a, Rect(40, 12, 16, 16), 0xFFE0);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTSimHost::Set_Live_Only_Camera_Tac_Pixel_For_Test(Point2D(324, 312));
	bool occluded_skipped_credit = false;
	{
		ModernPresenter::FrameBatch outer_batch;
		MTSimHost::Ensure_Tick_Presented();
		MTSimHost::Notify_Presenter_Flush_Result(~0ull, true, true);
		occluded_skipped_credit = !MTSimHost::Did_Tick_Present_For_Test()
			&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(308, 304));
	}
	bool const repaint_after_occlusion_updated_cam = MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(324, 312));

	MTSimHost::Invalidate_Render_Snapshots();
	delete prim;
	ModernPresenter::Shutdown();
	TEST_CHECK(disjoint_sidebar_retained_cam && full_replacement_canceled_cam && occluded_skipped_credit && repaint_after_occlusion_updated_cam,
		"Disjoint sidebar retained camera, full replacement canceled it, occluded draw deferred credit, and post-occlusion Repaint updated DisplayedTacPixel");

	// 4. Interior WaveDistort crop writes border pixels without double-applying 3px margin, and 2-arg DSurface::Fill_Rect preserves local subclips.
	ZBuffer z_632(Rect(0, 0, 632, 568));
	ABuffer a_632(Rect(0, 0, 632, 568));
	z_632.Fill(0xFFFF);
	a_632.Fill(0x7F);
	DepthBuffer = &z_632;
	AlphaBuffer = &a_632;

	DSurface cap_632(632, 600);
	DSurface out_800(800, 600);
	unsigned short const base_gray = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(64, 64, 64));
	out_800.Fill_Rect(out_800.Get_Rect(), base_gray);
	std::vector<Point2D> full_spans(120, Point2D(90, 180));
	int const zero_offs[13] = {0};
	MTRenderQueue::Arm_Async_Snapshot_Capture(&cap_632, Rect(0, 0, 632, 568));
	MTRenderQueue::Begin_Pass(&cap_632, Rect(168, 0, 632, 568));
	TEST_CHECK(MTRenderQueue::Try_Enqueue_Wave_Distort(
		cap_632, Rect(168, 0, 632, 568), full_spans.data(), static_cast<int>(full_spans.size()),
		40, 159, 168, 0, 0, FACING_E, 3, Point2D(135, 100), zero_offs, false, 0),
		"Queued unwrapped WaveDistort for interior crop border check");
	// 2-arg Fill_Rect with a surface-local subclip at x=20 (MUST NOT shift by -168!):
	TEST_CHECK(cap_632.Fill_Rect(Rect(20, 10, 50, 50), Rect(4, 2, 8, 8), 0x07FF),
		"2-arg surface-local subclip Fill_Rect");
	MTRenderQueue::End_Pass();

	Rect const interior_wave_crop(280, 80, 16, 16);
	TEST_CHECK(MTRenderQueue::Replay_Async_Snapshot(out_800, interior_wave_crop, 1.0f, 0, 0, 168, 0),
		"Replayed WaveDistort into interior 16x16 crop");
	Rect const local_subclip_crop(188, 10, 20, 20);
	TEST_CHECK(MTRenderQueue::Replay_Async_Snapshot(out_800, local_subclip_crop, 1.0f, 0, 0, 168, 0),
		"Replayed 2-arg local subclip Fill_Rect");

	bool wave_wrote_crop_border = false;
	bool two_arg_local_subclip_at_192 = false;
	if (void const * p = out_800.Lock(Point2D(0, 0))) {
		int const s16 = out_800.Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(p);
		wave_wrote_crop_border = (b16[80 * s16 + 280] != base_gray)
			&& (b16[80 * s16 + 295] != base_gray)
			&& (b16[95 * s16 + 280] != base_gray)
			&& (b16[95 * s16 + 295] != base_gray);
		two_arg_local_subclip_at_192 = (b16[14 * s16 + 194] == 0x07FFu);
		out_800.Unlock();
	}
	MTRenderQueue::Clear_Async_Snapshot();

	MTInterp::Set_Enabled(saved_interp_en);
	MTRuntime::Set_Async_Sim_Enabled(saved_async_en);
	Frame = saved_frame;
	VideoModeHeight = saved_vh;
	VideoModeWidth = saved_vw;
	TacticalRect = saved_tac_rc;
	Rule = saved_rule;
	Scen = saved_scen;
	TacticalMap = saved_tac;
	LogicalSurface = saved_log;
	TileSurface = saved_tile;
	CompositeSurface = saved_comp;
	VisibleSurface = saved_vis;
	AlphaBuffer = saved_a;
	DepthBuffer = saved_z;

	TEST_CHECK(wave_wrote_crop_border, "Interior WaveDistort crop wrote border rows without double-applying 3px margin");
	TEST_CHECK(two_arg_local_subclip_at_192, "2-arg DSurface::Fill_Rect preserved surface-local subclip at x=20 -> screen x=192");
	return true;
}

// Verifies unfocused terminal breakout, post-teardown mission-end guard, tile-lock pan repair, command-bar recovery, and terminal effect discard.
bool Test_Round6_FocusWait_MissionEnd_PanTileLock_CmdBar_And_TerminalEffects(void)
{
	std::printf("[ASYNC TEST 17] Unfocused teardown, mission-end guard, tile-lock pan repair, command-bar recovery & terminal effects...\n");

	static constexpr char const * kR6FocusCls = "RA2AsyncR6FocusDestroyClass";
	static constexpr UINT kMsgTriggerDestroy = WM_APP + 0x77u;
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == kMsgTriggerDestroy) {
			DestroyWindow(h);
			return 0;
		}
		if (m == WM_DESTROY) {
			return Windows_Procedure(h, m, w, l);
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kR6FocusCls;
	RegisterClassExA(&wc);

	// 1. Unfocused single-player !GameInFocus wait and Windows_Message_Handler exit immediately when WM_DESTROY sets terminal state.
	HWND const saved_wnd = MainWindow;
	int const saved_ga = GameActive;
	int const saved_rq = ReadyToQuit;
	bool const saved_focus = GameInFocus;
	bool const saved_wins = PlayerWins;
	GameType const saved_sess_type = Session.Type;

	HWND focus_hwnd = CreateWindowExA(0, kR6FocusCls, "FocusDestroy", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(focus_hwnd != nullptr, "Created HWND for unfocused !GameInFocus terminal teardown check");
	MainWindow = focus_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	GameInFocus = false;
	Session.Type = GAME_NORMAL;
	MTSimHost::Reset_Terminal_Shutdown_For_Test();
	PostMessageA(focus_hwnd, kMsgTriggerDestroy, 0, 0);
	bool const main_loop_exited = Main_Loop();
	bool const unfocused_teardown_clean = main_loop_exited
		&& (MainWindow == nullptr)
		&& (GameActive == 0)
		&& (ReadyToQuit == 2)
		&& !GameInFocus
		&& MTSimHost::Is_Terminal_Shutdown();

	// 2. Main_Loop_End returns true immediately without entering Do_Win() when terminal shutdown is active.
	PlayerWins = true;
	GameActive = 1;
	bool const end_short_circuited = Main_Loop_End();
	bool const mission_end_skipped_ui = end_short_circuited && (GameActive == 0) && PlayerWins;

	PlayerWins = saved_wins;
	Session.Type = saved_sess_type;
	GameInFocus = saved_focus;
	ReadyToQuit = saved_rq;
	GameActive = saved_ga;
	MainWindow = saved_wnd;
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	TEST_CHECK(unfocused_teardown_clean, "Unfocused !GameInFocus wait broke out cleanly when WM_DESTROY triggered terminal shutdown");
	TEST_CHECK(mission_end_skipped_ui, "Main_Loop_End short-circuited after terminal shutdown without running victory UI");

	// 3. Terminal transition discards deferred palette-tint, focus, and tactical-redraw effects so Wait_Idle_And_Reset never runs UI work post-teardown.
	auto const draw_flags_field = GScreen_Draw_Flags_Field(GScreenDrawFlagsTag{});
	Map.*draw_flags_field = GS_REDRAW_DIRTY;
	MTSimHost::Defer_Palette_Tint(96, 96, 96, false);
	MTSimHost::Defer_Focus_Change(false);
	MTSimHost::Defer_Tactical_Redraw();
	MTSimHost::Notify_Terminal_Shutdown();
	MTSimHost::Wait_Idle_And_Reset();
	bool const no_effects_during_terminal_wait = ((Map.*draw_flags_field) == GS_REDRAW_DIRTY);
	MTSimHost::Reset_Terminal_Shutdown_For_Test();
	MTSimHost::Apply_Pending_Main_Thread_Effects();
	bool const deferred_effects_discarded = no_effects_during_terminal_wait && ((Map.*draw_flags_field) == GS_REDRAW_DIRTY);
	TEST_CHECK(deferred_effects_discarded, "Terminal transition discarded pending tint/focus/redraw effects");

	// 4. Failed TileSurface->Lock() during pan repair keeps terrain invalid & renderer failed even if CompositeSurface->Blit_From would succeed.
	struct FailOnceBlitSurface final : DSurface {
		bool FailNextBlit{false};
		FailOnceBlitSurface(int w, int h) : DSurface(w, h) {}
		bool Blit_From(Rect const & d, Surface const & s, Rect const & sr, bool t = false, bool u = true) override
		{
			if (FailNextBlit) {
				FailNextBlit = false;
				return false;
			}
			return DSurface::Blit_From(d, s, sr, t, u);
		}
	};
	struct FailLockControlSurface final : DSurface {
		bool FailLock{false};
		FailLockControlSurface(int w, int h) : DSurface(w, h) {}
		void * Lock(Point2D point = Point2D(0, 0)) const override
		{
			if (FailLock) {
				return nullptr;
			}
			return DSurface::Lock(point);
		}
	};

	Surface * const saved_vis = VisibleSurface;
	Surface * const saved_comp = CompositeSurface;
	Surface * const saved_tile = TileSurface;
	Surface * const saved_log = LogicalSurface;
	Tactical * const saved_tac = TacticalMap;
	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;
	Rect const saved_tac_rc = TacticalRect;
	Rect * const saved_cmd_ptr = Shell_TacticalCommandBarRect;
	bool const saved_tac_act = TacticalActive;
	bool const saved_sb_right = Options.IsSidebarOnRight;
	bool const saved_cmd_flag = Map.unknown_byte_5546;
	int const saved_vw = VideoModeWidth;
	int const saved_vh = VideoModeHeight;
	int const saved_frame = Frame;
	ScenarioClass * const saved_scen = Scen;
	RulesClass * const saved_rule = Rule;

	ScenarioClass scen;
	RulesClass rules;
	scen.HoldCount = 0;
	scen.Special.IsFogOfWar = false;
	Scen = &scen;
	Rule = &rules;

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);
	MTRuntime::Set_Async_Sim_Enabled(true);
	MTInterp::Set_Enabled(true);

	MainWindow = nullptr;
	VideoModeWidth = 128;
	VideoModeHeight = 128;
	DSurface * prim = DSurface::Create_Primary(nullptr);
	ZBuffer z128(Rect(0, 0, 128, 128));
	ABuffer a128(Rect(0, 0, 128, 128));
	z128.Fill(0xFFFF);
	a128.Fill(0x7F);
	DepthBuffer = &z128;
	AlphaBuffer = &a128;

	FailOnceBlitSurface pan_comp(128, 128);
	FailLockControlSurface pan_tile(128, 128);
	Tactical tac;
	VisibleSurface = prim;
	CompositeSurface = &pan_comp;
	TileSurface = &pan_tile;
	LogicalSurface = &pan_comp;
	TacticalMap = &tac;
	TacticalActive = true;
	Options.IsSidebarOnRight = true;

	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 16, 16), true, 0, false);
	Map.LocalRect = Rect(1, 1, 14, 14);
	Map.Fresh_Map();
	Rect const saved_play_rect = Map.PlayRect;
	Map.PlayRect = Rect(0, 0, 0, 0);
	tac.Set_View_Dimensions(Rect(0, 0, 128, 128));
	tac.Set_Tactical_Position(Coord(Cell(8, 8)));

	tac.Render(CompositeSurface, true, DRAW_PASS_BACKGROUND);
	pan_tile.Fill_Rect(pan_tile.Get_Rect(), 0x1111);
	pan_comp.Fill_Rect(pan_comp.Get_Rect(), 0x2222);

	pan_comp.FailNextBlit = true;
	tac.TacPixelX += 12;
	tac.TacPixelY += 8;
	tac.Render(CompositeSurface, false, DRAW_PASS_PAN);

	// Now CompositeSurface->Blit_From can succeed, while TileSurface->Lock() fails on DRAW_PASS_BACKGROUND:
	pan_comp.FailNextBlit = false;
	pan_tile.FailLock = true;
	z128.Fill(0x1234);
	MTRenderQueue::Begin_Committed_Frame();
	tac.Render(CompositeSurface, false, DRAW_PASS_BACKGROUND);
	bool const failed_tile_lock_blocked_credit = !MTRenderQueue::Last_Async_Fallback_Valid();
	bool comp_avoided_stale_tile = false;
	if (void const * cp = pan_comp.Lock(Point2D(32, 32))) {
		comp_avoided_stale_tile = (*static_cast<unsigned short const *>(cp) == 0x2222u);
		pan_comp.Unlock();
	}

	// Next pass: TileSurface->Lock() recovers, while final CompositeSurface->Blit_From fails -> full redraw MUST stay pending!
	pan_tile.FailLock = false;
	pan_tile.Fill_Rect(pan_tile.Get_Rect(), 0x07E0);
	pan_comp.FailNextBlit = true;
	z128.Fill(0x1234);
	MTRenderQueue::Begin_Committed_Frame();
	tac.Render(CompositeSurface, false, DRAW_PASS_BACKGROUND);
	bool const failed_bg_copy_blocked_credit = !MTRenderQueue::Last_Async_Fallback_Valid();

	// Final pass with fullredraw=false and zero camera movement MUST still force fullredraw (wiping z128 to 0xFFFF) and copy 0x07E0:
	pan_comp.FailNextBlit = false;
	z128.Fill(0x4321);
	MTRenderQueue::Begin_Committed_Frame();
	tac.Render(CompositeSurface, false, DRAW_PASS_BACKGROUND);
	Map.PlayRect = saved_play_rect;
	bool z_wiped_by_pending_fullredraw = false;
	if (Surface * zs = z128.Get_Surface()) {
		if (void const * zp = zs->Lock(Point2D(32, 32))) {
			z_wiped_by_pending_fullredraw = (*static_cast<unsigned short const *>(zp) == 0xFFFFu);
			zs->Unlock();
		}
	}
	bool repaired_after_both_succeeded = MTRenderQueue::Last_Async_Fallback_Valid() && z_wiped_by_pending_fullredraw;
	if (void const * cp = pan_comp.Lock(Point2D(32, 32))) {
		repaired_after_both_succeeded = repaired_after_both_succeeded
			&& (*static_cast<unsigned short const *>(cp) == 0x07E0u);
		pan_comp.Unlock();
	}
	TEST_CHECK(failed_tile_lock_blocked_credit && comp_avoided_stale_tile && failed_bg_copy_blocked_credit && repaired_after_both_succeeded,
		"Failed TileSurface->Lock() or bg copy refused stale credit and kept full redraw pending until both terrain & copy succeeded");

	// 5. Option B replacement-composite recovery restores saved command-bar strip (and restricts publication to tactical if strip is unavailable).
	DSurface comp_orig(128, 128);
	DSurface comp_repl_with_bar(128, 128);
	DSurface comp_repl_no_bar(128, 128);
	DSurface tile_96(128, 96);
	Rect cmd_bar_rect(0, 96, 128, 32);
	Shell_TacticalCommandBarRect = &cmd_bar_rect;
	TacticalRect = Rect(0, 0, 128, 96);
	Map.unknown_byte_5546 = true;
	tac.ZoomFactor = 1.0;
	tac.TacPixelX = 200;
	tac.TacPixelY = 200;
	Frame = 60;

	tile_96.Fill_Rect(tile_96.Get_Rect(), 0x07FF);
	comp_orig.Fill_Rect(Rect(0, 0, 128, 96), 0x07FF);
	comp_orig.Fill_Rect(cmd_bar_rect, 0xF800);
	comp_repl_with_bar.Fill_Rect(comp_repl_with_bar.Get_Rect(), 0x0000);

	CompositeSurface = &comp_orig;
	TileSurface = &tile_96;
	LogicalSurface = &comp_orig;

	MTSimHost::Begin_Committed_Render();
	{
		ModernPresenter::FrameBatch b;
		MTSimHost::ScopedTacticalPresentSubmit sub(true, TacticalRect);
		bool const pb = prim->Blit_From(prim->Get_Rect(), comp_orig.Get_Rect(), comp_orig, comp_orig.Get_Rect(), comp_orig.Get_Rect());
		MTSimHost::Notify_Update_Visible_Surface_Result(&comp_orig, pb);
		MTSimHost::End_Committed_Render();
		ModernPresenter::Resize(128, 128);
		MTSimHost::Notify_Presenter_Pending_Canceled();
	}
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &comp_repl_with_bar;
				LogicalSurface = &comp_repl_with_bar;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	MTSimHost::Ensure_Tick_Presented();

	bool cmd_bar_restored_on_both = MTSimHost::Did_Tick_Present_For_Test();
	if (void const * cp = comp_repl_with_bar.Lock(Point2D(0, 0))) {
		int const s16 = comp_repl_with_bar.Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(cp);
		cmd_bar_restored_on_both = cmd_bar_restored_on_both
			&& (b16[40 * s16 + 40] == 0x07FFu)
			&& (b16[108 * s16 + 40] == 0xF800u);
		comp_repl_with_bar.Unlock();
	} else {
		cmd_bar_restored_on_both = false;
	}
	if (void const * vp = prim->Lock(Point2D(0, 0))) {
		int const s16 = prim->Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(vp);
		cmd_bar_restored_on_both = cmd_bar_restored_on_both
			&& (b16[40 * s16 + 40] == 0x07FFu)
			&& (b16[108 * s16 + 40] == 0xF800u);
		prim->Unlock();
	} else {
		cmd_bar_restored_on_both = false;
	}

	// Now test when CommandBarStrip could NOT be captured (VisibleSurface lock unavailable while Map.unknown_byte_5546 == false),
	// then Map.unknown_byte_5546 flips true before recovery: publication MUST restrict to tactical without overwriting prim's command bar!
	FailLockControlSurface lockable_vis(128, 128);
	MTSimHost::Discard_Render_Snapshots();
	VisibleSurface = &lockable_vis;
	CompositeSurface = &comp_orig;
	LogicalSurface = &comp_orig;
	Map.unknown_byte_5546 = false;
	lockable_vis.FailLock = true;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();
	lockable_vis.FailLock = false;
	VisibleSurface = prim;
	prim->Fill_Rect(Rect(0, 0, 128, 96), 0x0000);
	prim->Fill_Rect(cmd_bar_rect, 0x07E0);
	comp_repl_no_bar.Fill_Rect(comp_repl_no_bar.Get_Rect(), 0x0000);
	Map.unknown_byte_5546 = true;
	CompositeSurface = &comp_repl_no_bar;
	LogicalSurface = &comp_repl_no_bar;
	// Rebind VisibleSurface via checkpoint so compatible OptionBFallback is retained while CommandBarStrip remains invalid:
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &comp_repl_no_bar;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	MTSimHost::Ensure_Tick_Presented();

	bool restricted_preserved_existing_bar = MTSimHost::Did_Tick_Present_For_Test();
	if (void const * vp = prim->Lock(Point2D(0, 0))) {
		int const s16 = prim->Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(vp);
		restricted_preserved_existing_bar = restricted_preserved_existing_bar
			&& (b16[40 * s16 + 40] == 0x07FFu)
			&& (b16[108 * s16 + 40] == 0x07E0u);
		prim->Unlock();
	} else {
		restricted_preserved_existing_bar = false;
	}

	MTSimHost::Discard_Render_Snapshots();
	delete prim;
	ModernPresenter::Shutdown();

	Rule = saved_rule;
	Scen = saved_scen;
	Frame = saved_frame;
	VideoModeHeight = saved_vh;
	VideoModeWidth = saved_vw;
	Map.unknown_byte_5546 = saved_cmd_flag;
	Options.IsSidebarOnRight = saved_sb_right;
	TacticalActive = saved_tac_act;
	Shell_TacticalCommandBarRect = saved_cmd_ptr;
	TacticalRect = saved_tac_rc;
	AlphaBuffer = saved_a;
	DepthBuffer = saved_z;
	TacticalMap = saved_tac;
	LogicalSurface = saved_log;
	TileSurface = saved_tile;
	CompositeSurface = saved_comp;
	VisibleSurface = saved_vis;

	TEST_CHECK(cmd_bar_restored_on_both && restricted_preserved_existing_bar,
		"Option B replacement recovery restored saved command-bar strip and avoided publishing unrestored command-bar pixels");
	return true;
}

int Run_Child_Emergency_Exit_Mode(void)
{
	static constexpr char const * kEmChildCls = "RA2AsyncChildEmergencyClass";
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == WM_DESTROY) {
			return Windows_Procedure(h, m, w, l);
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kEmChildCls;
	RegisterClassExA(&wc);

	TacticalMap = nullptr;
	Keyboard = nullptr;
	Rule = nullptr;
	Scen = nullptr;
	MouseCursor = nullptr;

	HWND em_hwnd = CreateWindowExA(0, kEmChildCls, "EmExitChild", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
	if (em_hwnd == nullptr) {
		return 2;
	}
	MainWindow = em_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;

	MTRuntime::Configure(2, true, true, true);
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[]() {
			Emergency_Exit();
		},
		[]() {});

	bool const ok = !IsWindow(em_hwnd)
		&& (MainWindow == nullptr)
		&& (GameActive == 0)
		&& (ReadyToQuit == 2)
		&& MTSimHost::Is_Terminal_Shutdown();
	return ok ? 0 : 3;
}

int Run_Child_Modal_Destroy_Mode(void)
{
	std::atexit(Prog_End);
	static constexpr char const * kModalMainCls = "RA2AsyncChildModalMainClass";
	static constexpr char const * kModalDlgCls = "RA2AsyncChildModalDlgClass";
	static constexpr UINT kMsgDirectDestroy = WM_APP + 0x78u;

	WNDCLASSEXA wc_main{};
	wc_main.cbSize = sizeof(wc_main);
	wc_main.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == kMsgDirectDestroy) {
			DestroyWindow(h);
			return 0;
		}
		if (m == WM_DESTROY || m == WM_CLOSE || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_ACTIVATE || m == WM_NCACTIVATE) {
			return Windows_Procedure(h, m, w, l);
		}
		if (h == MainWindow && _dialog_count > 0 && m == WM_APP + 0x79u) {
			return Windows_Procedure(h, WM_SETCURSOR, w, l);
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc_main.hInstance = GetModuleHandleA(nullptr);
	wc_main.lpszClassName = kModalMainCls;
	RegisterClassExA(&wc_main);

	WNDCLASSEXA wc_dlg{};
	wc_dlg.cbSize = sizeof(wc_dlg);
	wc_dlg.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == WM_DESTROY) {
			--_dialog_count;
			SetFocus(MainWindow);
			return 0;
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc_dlg.hInstance = wc_main.hInstance;
	wc_dlg.lpszClassName = kModalDlgCls;
	RegisterClassExA(&wc_dlg);

	TacticalMap = nullptr;
	Keyboard = nullptr;
	Rule = nullptr;
	Scen = nullptr;
	MouseCursor = nullptr;

	HWND main_hwnd = CreateWindowExA(0, kModalMainCls, "ModalMain", WS_POPUP, 0, 0, 96, 96, nullptr, nullptr, wc_main.hInstance, nullptr);
	if (main_hwnd == nullptr) {
		return 2;
	}
	MainWindow = main_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	Session.Type = GAME_NORMAL;

	HWND dlg_hwnd = CreateWindowExA(0, kModalDlgCls, "ModalDlg", WS_POPUP, 0, 0, 48, 48, main_hwnd, nullptr, wc_dlg.hInstance, nullptr);
	if (dlg_hwnd == nullptr) {
		return 3;
	}
	_dialog_count = 1;
	SendMessageA(main_hwnd, WM_APP + 0x79u, 0, 0);
	PostMessageA(main_hwnd, kMsgDirectDestroy, 0, 0);

	int retval = 0x12;
	do {
		if (UI::Updated()) {
			retval = 7;
		}
	} while (retval == 0x12);
	return 4;
}

bool Spawn_Self_Mode_With_Timeout(wchar_t const * mode_arg, DWORD timeout_ms)
{
	wchar_t exe_path[MAX_PATH] = {};
	DWORD const len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
	if (len == 0 || len >= MAX_PATH) {
		return false;
	}
	std::wstring cmd = L"\"";
	cmd += exe_path;
	cmd += L"\" ";
	cmd += mode_arg;

	STARTUPINFOW si{};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi{};
	if (!CreateProcessW(exe_path, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
		return false;
	}
	DWORD const wait_rc = WaitForSingleObject(pi.hProcess, timeout_ms);
	if (wait_rc != WAIT_OBJECT_0) {
		TerminateProcess(pi.hProcess, 99);
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
		return false;
	}
	DWORD exit_code = 99;
	bool const got_code = GetExitCodeProcess(pi.hProcess, &exit_code) != FALSE;
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return got_code && (exit_code == 0);
}

// Verifies synchronous Emergency_Exit teardown, modal menu WM_DESTROY unwind, input/lock teardown guards, zoomed Option B, primary read suppression & transient draw camera retention.
bool Test_Round7_EmergencyExit_ModalDestroy_InputGuards_ZoomOptionB_CmdBarRead_And_TransientDraw(void)
{
	std::printf("[ASYNC TEST 18] Real Emergency_Exit, modal WM_DESTROY, input/lock guards, zoomed Option B, primary read & transient draw...\n");

	// 1 & 2. Real child-process end-to-end verification of deferred Emergency_Exit() and open single-player modal menu direct WM_DESTROY:
	TEST_CHECK(Spawn_Self_Mode_With_Timeout(L"--child-emergency-exit", 8000),
		"Deferred Emergency_Exit() destroyed MainWindow synchronously on Thread 0 and completed without spinning in Windows_Message_Handler");
	TEST_CHECK(Spawn_Self_Mode_With_Timeout(L"--child-modal-destroy", 8000),
		"Direct DestroyWindow(MainWindow) while single-player modal menu dialog was open terminated cleanly without hanging in UI::Updated loop");

	struct NoOpTestMouse final : Mouse {
		void Set_Cursor(Point2D const &, ShapeSet const *, int) override {}
		bool Is_Hidden(void) const override { return true; }
		void Hide_Mouse(void) override {}
		void Show_Mouse(void) override {}
		void Release_Mouse(void) override {}
		void Capture_Mouse(void) override {}
		bool Is_Captured(void) const override { return false; }
		void Conditional_Hide_Mouse(Rect) override {}
		void Conditional_Show_Mouse(void) override {}
		int Get_Mouse_State(void) const override { return 1; }
		int Get_Mouse_X(void) const override { return 16; }
		int Get_Mouse_Y(void) const override { return 16; }
		Point2D Get_Mouse_Point(void) const override { return Point2D(16, 16); }
		void Set_Mouse_Point(int, int) override {}
		void Draw_Mouse(Surface *, bool = false) override {}
		void Erase_Mouse(Surface *, bool = false) override {}
		void Convert_Coordinate(int &, int &) const override {}
	};

	static constexpr char const * kR7DestroyCls = "RA2AsyncR7DestroyClass";
	static constexpr UINT kMsgR7Destroy = WM_APP + 0x7Au;
	WNDCLASSEXA wc{};
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
		if (m == kMsgR7Destroy) {
			DestroyWindow(h);
			return 0;
		}
		if (m == WM_DESTROY) {
			return Windows_Procedure(h, m, w, l);
		}
		return DefWindowProcA(h, m, w, l);
	};
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = kR7DestroyCls;
	RegisterClassExA(&wc);

	HWND const saved_wnd = MainWindow;
	int const saved_ga = GameActive;
	int const saved_rq = ReadyToQuit;
	bool const saved_focus = GameInFocus;
	bool const saved_wins = PlayerWins;
	bool const saved_ignore = IgnoreInput;
	int const saved_susp = Session.Suspended;
	int const saved_trap_frame = Session.TrapFrame;
	int const saved_game_speed = Options.GameSpeed;
	GameType const saved_sess_type = Session.Type;
	SpecialDialogType const saved_sdlg = SpecialDialog;
	KeyboardClass * const saved_kb = Keyboard;
	Mouse * const saved_mouse = MouseCursor;
	ScenarioClass * const saved_scen = Scen;
	RulesClass * const saved_rule = Rule;
	Tactical * const saved_tac = TacticalMap;
	Surface * const saved_vis = VisibleSurface;
	Surface * const saved_comp = CompositeSurface;
	Surface * const saved_tile = TileSurface;
	Surface * const saved_log = LogicalSurface;
	ZBuffer * const saved_z = DepthBuffer;
	ABuffer * const saved_a = AlphaBuffer;
	Rect const saved_tac_rc = TacticalRect;
	Rect * const saved_cmd_ptr = Shell_TacticalCommandBarRect;
	bool const saved_tac_act = TacticalActive;
	bool const saved_sb_right = Options.IsSidebarOnRight;
	bool const saved_cmd_flag = Map.unknown_byte_5546;
	int const saved_vw = VideoModeWidth;
	int const saved_vh = VideoModeHeight;
	int const saved_frame = Frame;

	KeyboardClass local_kb;
	NoOpTestMouse noop_mouse;
	ScenarioClass scen;
	RulesClass rules;
	Keyboard = &local_kb;
	MouseCursor = &noop_mouse;
	Scen = &scen;
	Rule = &rules;

	// 3a. Held Main_Loop() path (Scen->HoldCount > 0) exits immediately after Windows_Message_Handler() dispatches WM_DESTROY (before TacticalMap->AI()).
	Session.TrapFrame = 0x7FFFFFFF;
	HWND held_hwnd = CreateWindowExA(0, kR7DestroyCls, "HeldDestroy", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
	MainWindow = held_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	GameInFocus = true;
	Session.Type = GAME_NORMAL;
	SpecialDialog = SDLG_NONE;
	TacticalActive = false;
	TacticalMap = nullptr;
	scen.HoldCount = 1;
	scen.IsGamePaused = false;
	MTSimHost::Reset_Terminal_Shutdown_For_Test();
	PostMessageA(held_hwnd, kMsgR7Destroy, 0, 0);
	bool const held_exited = Main_Loop();
	bool const held_guarded_ok = held_exited
		&& (MainWindow == nullptr)
		&& (GameActive == 0)
		&& MTSimHost::Is_Terminal_Shutdown();
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	// 3b. Focused Main_Loop() path exits immediately when Map.Input() dispatches WM_DESTROY (before Render_Committed_Frame / Execute_Logic_Tick).
	HWND foc_hwnd = CreateWindowExA(0, kR7DestroyCls, "FocusInputDestroy", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
	MainWindow = foc_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	GameInFocus = true;
	Session.Type = GAME_NORMAL;
	SpecialDialog = SDLG_NONE;
	TacticalActive = false;
	CompositeSurface = nullptr;
	scen.HoldCount = 0;
	PostMessageA(foc_hwnd, kMsgR7Destroy, 0, 0);
	bool const foc_exited = Main_Loop();
	bool const foc_guarded_ok = foc_exited
		&& (MainWindow == nullptr)
		&& (GameActive == 0)
		&& MTSimHost::Is_Terminal_Shutdown();
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	// 4. Main_Loop_End() rechecks terminal state after Lock_Scenario_Input() pumps WM_DESTROY and balances Session.Suspended without calling Do_Win().
	HWND lock_hwnd = CreateWindowExA(0, kR7DestroyCls, "LockEndDestroy", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
	MainWindow = lock_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	PlayerWins = true;
	Session.Suspended = 3;
	scen.IsInputLocked = false;
	IgnoreInput = false;
	PostMessageA(lock_hwnd, kMsgR7Destroy, 0, 0);
	bool const lock_end_ret = Main_Loop_End();
	bool const lock_end_balanced = lock_end_ret
		&& (MainWindow == nullptr)
		&& (GameActive == 0)
		&& (Session.Suspended == 3)
		&& PlayerWins
		&& MTSimHost::Is_Terminal_Shutdown();
	PlayerWins = false;
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	TEST_CHECK(held_guarded_ok && foc_guarded_ok,
		"Held and focused Main_Loop input paths exited immediately upon WM_DESTROY before rendering or running game logic");
	TEST_CHECK(lock_end_balanced,
		"Main_Loop_End exited cleanly after Lock_Scenario_Input dispatched WM_DESTROY and balanced Session.Suspended");

	// 5. Scripted zoom (ZoomFactor = 2.0): Option B subframe replay must NOT overwrite scaled primary view with 1:1 unscaled pixels, while committed replacement recovery preserves zoom!
	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);
	MTRuntime::Set_Async_Sim_Enabled(true);
	MTInterp::Set_Enabled(true);

	MainWindow = nullptr;
	VideoModeWidth = 128;
	VideoModeHeight = 128;
	DSurface * prim = DSurface::Create_Primary(nullptr);
	ZBuffer z128(Rect(0, 0, 128, 128));
	ABuffer a128(Rect(0, 0, 128, 128));
	z128.Fill(0xFFFF);
	a128.Fill(0x7F);
	DepthBuffer = &z128;
	AlphaBuffer = &a128;

	DSurface comp_zoom(128, 128);
	DSurface comp_zoom_repl(128, 128);
	DSurface tile_128(128, 128);
	Tactical tac;
	VisibleSurface = prim;
	CompositeSurface = &comp_zoom;
	TileSurface = &tile_128;
	LogicalSurface = &comp_zoom;
	TacticalMap = &tac;
	TacticalActive = true;
	Options.IsSidebarOnRight = true;
	TacticalRect = Rect(0, 0, 128, 128);
	Shell_TacticalCommandBarRect = nullptr;
	Map.unknown_byte_5546 = true;

	comp_zoom.Fill_Rect(comp_zoom.Get_Rect(), 0xF800);
	comp_zoom.Fill_Rect(Rect(32, 32, 64, 64), 0x07E0);
	tile_128.Fill_Rect(tile_128.Get_Rect(), 0xF800);
	tac.ZoomFactor = 2.0;
	tac.TacPixelX = 200;
	tac.TacPixelY = 200;
	Frame = 70;

	MTSimHost::Begin_Committed_Render();
	Update_Visible_Surface(false, &comp_zoom);
	MTSimHost::End_Committed_Render();

	// Even if SimThread mutates tac.ZoomFactor to 1.0 mid-loan, Pump_Async_UI_Frame MUST consult CapturedZoomFactor (2.0) and NOT overwrite scaled 0x07E0 at (8,8) with unscaled 0xF800!
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			tac.ZoomFactor = 1.0;
			std::this_thread::sleep_for(std::chrono::milliseconds(12));
		},
		[]() {
			MTSimHost::Pump_Async_UI_Frame();
		});
	MTSimHost::Set_Force_Async_For_Test(false);

	bool zoomed_loan_preserved_scale = false;
	if (void const * vp = prim->Lock(Point2D(8, 8))) {
		zoomed_loan_preserved_scale = (*static_cast<unsigned short const *>(vp) == 0x07E0u);
		prim->Unlock();
	}

	// Non-unit-zoom committed-frame replacement recovery still restores replacement composite and scales via Update_Visible_Surface:
	tac.ZoomFactor = 2.0;
	comp_zoom_repl.Fill_Rect(comp_zoom_repl.Get_Rect(), 0x0000);
	MTSimHost::Begin_Committed_Render();
	{
		ModernPresenter::FrameBatch b;
		Update_Visible_Surface(false, &comp_zoom);
		MTSimHost::End_Committed_Render();
		ModernPresenter::Resize(128, 128);
		MTSimHost::Notify_Presenter_Pending_Canceled();
	}
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &comp_zoom_repl;
				LogicalSurface = &comp_zoom_repl;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	prim->Fill_Rect(prim->Get_Rect(), 0x0000);
	MTSimHost::Ensure_Tick_Presented();
	bool zoomed_replacement_recovered_scaled = MTSimHost::Did_Tick_Present_For_Test();
	if (void const * vp = prim->Lock(Point2D(8, 8))) {
		zoomed_replacement_recovered_scaled = zoomed_replacement_recovered_scaled
			&& (*static_cast<unsigned short const *>(vp) == 0x07E0u);
		prim->Unlock();
	}
	TEST_CHECK(zoomed_loan_preserved_scale && zoomed_replacement_recovered_scaled,
		"Option B preserved scaled scripted-zoom view during loan and scaled committed-frame replacement recovery");

	// 6. Reading clean command-bar strip from primary VisibleSurface suppresses implicit Unlock() present and preserves queued/retained tactical camera!
	DSurface comp_cmd(128, 128);
	DSurface tile_96(128, 96);
	Rect cmd_bar_rc(0, 96, 128, 32);
	Shell_TacticalCommandBarRect = &cmd_bar_rc;
	TacticalRect = Rect(0, 0, 128, 96);
	Map.unknown_byte_5546 = false;
	CompositeSurface = &comp_cmd;
	TileSurface = &tile_96;
	LogicalSurface = &comp_cmd;
	comp_cmd.Fill_Rect(Rect(0, 0, 128, 96), 0x07FF);
	tile_96.Fill_Rect(tile_96.Get_Rect(), 0x07FF);
	prim->Fill_Rect(cmd_bar_rc, 0xF800);
	tac.ZoomFactor = 1.0;
	tac.TacPixelX = 200;
	tac.TacPixelY = 200;
	Frame = 0;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();

	tac.TacPixelX = 216;
	tac.TacPixelY = 208;
	ModernPresenter::DisplayCounts const before_cmd_read_counts = ModernPresenter::Display_Counts();
	{
		ModernPresenter::FrameBatch outer_batch;
		MTSimHost::Begin_Committed_Render();
		MTSimHost::On_Committed_Background_And_Sidebar_Ready();
		Update_Visible_Surface(false, &comp_cmd);
		MTSimHost::End_Committed_Render();
	}
	ModernPresenter::DisplayCounts const after_cmd_read_counts = ModernPresenter::Display_Counts();
	// Also verify unbatched Begin/On_Background/Update_Visible/End_Committed_Render submits exactly 1 frame (not 3!):
	tac.TacPixelX = 224;
	tac.TacPixelY = 212;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	Update_Visible_Surface(false, &comp_cmd);
	MTSimHost::End_Committed_Render();
	ModernPresenter::DisplayCounts const after_unbatched_cmd_read_counts = ModernPresenter::Display_Counts();
	bool const cmd_read_no_extra_frame_and_kept_cam = ((after_cmd_read_counts.Frames - before_cmd_read_counts.Frames) == 1u)
		&& ((after_unbatched_cmd_read_counts.Frames - after_cmd_read_counts.Frames) == 1u)
		&& MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(224, 212));
	TEST_CHECK(cmd_read_no_extra_frame_and_kept_cam,
		"Command-bar cache read from VisibleSurface suppressed implicit Unlock() submit and preserved queued tactical camera");

	// 7. Armed Option A pan-repair frame forces a checked background copy so pan_repair_pending stays active if copy fails.
	struct FailOnceBlitSurf final : DSurface {
		bool FailNextBlit{false};
		FailOnceBlitSurf(int w, int h) : DSurface(w, h) {}
		bool Blit_From(Rect const & d, Surface const & s, Rect const & sr, bool t = false, bool u = true) override
		{
			if (FailNextBlit) {
				FailNextBlit = false;
				return false;
			}
			return DSurface::Blit_From(d, s, sr, t, u);
		}
	};
	FailOnceBlitSurf opta_pan_comp(128, 96);
	DSurface opta_pan_tile(128, 96);
	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 16, 16), true, 0, false);
	Map.LocalRect = Rect(1, 1, 14, 14);
	Map.Fresh_Map();
	Rect const saved_play_rect = Map.PlayRect;
	Map.PlayRect = Rect(0, 0, 0, 0);
	tac.Set_View_Dimensions(Rect(0, 0, 128, 96));
	tac.Set_Tactical_Position(Coord(Cell(8, 8)));
	CompositeSurface = &opta_pan_comp;
	TileSurface = &opta_pan_tile;
	LogicalSurface = &opta_pan_comp;
	opta_pan_tile.Fill_Rect(opta_pan_tile.Get_Rect(), 0x07E0);
	opta_pan_comp.Fill_Rect(opta_pan_comp.Get_Rect(), 0x2222);
	tac.Render(CompositeSurface, true, DRAW_PASS_BACKGROUND);

	opta_pan_comp.FailNextBlit = true;
	tac.TacPixelX += 8;
	tac.TacPixelY += 8;
	tac.Render(CompositeSurface, false, DRAW_PASS_PAN);

	// Arm Option A capture, then fail the background copy during DRAW_PASS_BACKGROUND -> repair MUST remain pending!
	Frame = 75;
	MTSimHost::Begin_Committed_Render();
	bool const opta_was_armed = MTSimHost::Is_Option_A_Capture_Armed();
	opta_pan_comp.FailNextBlit = true;
	tac.Render(CompositeSurface, false, DRAW_PASS_BACKGROUND);
	bool const armed_opta_detected_failed_repair_copy = opta_was_armed && !MTRenderQueue::Last_Async_Fallback_Valid();
	MTSimHost::End_Committed_Render();

	z128.Fill(0x4321);
	MTRenderQueue::Begin_Committed_Frame();
	tac.Render(CompositeSurface, false, DRAW_PASS_BACKGROUND);
	Map.PlayRect = saved_play_rect;
	bool opta_repair_stayed_pending_and_recovered = armed_opta_detected_failed_repair_copy && MTRenderQueue::Last_Async_Fallback_Valid();
	if (Surface * zs = z128.Get_Surface()) {
		if (void const * zp = zs->Lock(Point2D(32, 32))) {
			opta_repair_stayed_pending_and_recovered = opta_repair_stayed_pending_and_recovered
				&& (*static_cast<unsigned short const *>(zp) == 0xFFFFu);
			zs->Unlock();
		}
	}
	TEST_CHECK(opta_repair_stayed_pending_and_recovered,
		"Armed Option A repair frame forced checked background copy and kept pan_repair_pending until copy succeeded");

	// 8 & 9. CommandBarStrip::Stamp destination-lock check + larger replacement composite rejection + restored-rects-only publication:
	struct FailCmdBarLockSurface final : DSurface {
		bool FailCmdLock{false};
		FailCmdBarLockSurface(int w, int h) : DSurface(w, h) {}
		void * Lock(Point2D pt = Point2D(0, 0)) const override
		{
			if (FailCmdLock && pt.Y >= 96) {
				return nullptr;
			}
			return DSurface::Lock(pt);
		}
	};
	DSurface narrow_orig(128, 128);
	FailCmdBarLockSurface narrow_repl_fail_bar(128, 128);
	DSurface larger_repl(160, 160);
	DSurface narrow_tile(128, 96);
	TacticalRect = Rect(0, 0, 96, 96);
	Shell_TacticalCommandBarRect = &cmd_bar_rc;
	Map.unknown_byte_5546 = true;
	narrow_orig.Fill_Rect(Rect(0, 0, 96, 96), 0x07FF);
	narrow_orig.Fill_Rect(cmd_bar_rc, 0xF800);
	narrow_tile.Fill_Rect(narrow_tile.Get_Rect(), 0x07FF);
	CompositeSurface = &narrow_orig;
	TileSurface = &narrow_tile;
	LogicalSurface = &narrow_orig;
	tac.ZoomFactor = 1.0;

	// 8a: Stale-generation CommandBarStrip (Gen N-1) must NOT be stamped or published on Gen N, and narrow tactical restore protects outer margin:
	struct FailLockSurfR7 final : DSurface {
		bool FailLock{false};
		FailLockSurfR7(int w, int h) : DSurface(w, h) {}
		void * Lock(Point2D pt = Point2D(0, 0)) const override
		{
			if (FailLock) {
				return nullptr;
			}
			return DSurface::Lock(pt);
		}
	};
	FailLockSurfR7 lock_vis_r7(128, 128);
	DSurface stale_gen_comp(128, 128);
	stale_gen_comp.Fill_Rect(Rect(0, 0, 96, 96), 0x07FF);
	stale_gen_comp.Fill_Rect(cmd_bar_rc, 0xAAAA);
	CompositeSurface = &stale_gen_comp;
	LogicalSurface = &stale_gen_comp;
	Map.unknown_byte_5546 = true;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();

	// Advance to next generation with Map.unknown_byte_5546 == false while VisibleSurface lock fails -> CommandBarStrip stays at stale generation!
	VisibleSurface = &lock_vis_r7;
	lock_vis_r7.FailLock = true;
	CompositeSurface = &narrow_orig;
	LogicalSurface = &narrow_orig;
	Map.unknown_byte_5546 = false;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();
	lock_vis_r7.FailLock = false;

	VisibleSurface = prim;
	prim->Fill_Rect(Rect(0, 0, 96, 96), 0x0000);
	prim->Fill_Rect(Rect(96, 0, 32, 96), 0x1234);
	prim->Fill_Rect(cmd_bar_rc, 0x07E0);
	Map.unknown_byte_5546 = true;
	DSurface narrow_repl_stale(128, 128);
	narrow_repl_stale.Fill_Rect(narrow_repl_stale.Get_Rect(), 0x0000);
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &narrow_repl_stale;
				LogicalSurface = &narrow_repl_stale;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	MTSimHost::Ensure_Tick_Presented();

	bool stale_gen_and_margin_protected = MTSimHost::Did_Tick_Present_For_Test();
	if (void const * vp = prim->Lock(Point2D(0, 0))) {
		int const s16 = prim->Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(vp);
		stale_gen_and_margin_protected = stale_gen_and_margin_protected
			&& (b16[40 * s16 + 40] == 0x07FFu)
			&& (b16[40 * s16 + 110] == 0x1234u)
			&& (b16[108 * s16 + 40] == 0x07E0u);
		prim->Unlock();
	} else {
		stale_gen_and_margin_protected = false;
	}

	// 8b: Destination Lock() failure on CommandBarStrip::Stamp marks command-bar unrestored so committed fallback restricts publication to tactical:
	CompositeSurface = &narrow_orig;
	LogicalSurface = &narrow_orig;
	Map.unknown_byte_5546 = true;
	MTSimHost::Begin_Committed_Render();
	{
		ModernPresenter::FrameBatch b;
		Update_Visible_Surface(false, &narrow_orig);
		MTSimHost::End_Committed_Render();
		ModernPresenter::Resize(128, 128);
		MTSimHost::Notify_Presenter_Pending_Canceled();
	}
	narrow_repl_fail_bar.Fill_Rect(narrow_repl_fail_bar.Get_Rect(), 0x0000);
	narrow_repl_fail_bar.FailCmdLock = true;
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &narrow_repl_fail_bar;
				LogicalSurface = &narrow_repl_fail_bar;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	narrow_repl_fail_bar.FailCmdLock = false;
	// Swap primary AllocId so Ensure_Tick_Presented exercises Materialize_Committed_Fallback_On_Main_Thread directly:
	delete prim;
	prim = DSurface::Create_Primary(nullptr);
	VisibleSurface = prim;
	prim->Fill_Rect(Rect(0, 0, 96, 96), 0x0000);
	prim->Fill_Rect(Rect(96, 0, 32, 96), 0x1234);
	prim->Fill_Rect(cmd_bar_rc, 0x07E0);
	MTSimHost::Ensure_Tick_Presented();

	bool stamp_fail_and_margin_protected = stale_gen_and_margin_protected && MTSimHost::Did_Tick_Present_For_Test();
	if (void const * vp = prim->Lock(Point2D(0, 0))) {
		int const s16 = prim->Stride() >> 1;
		auto const * b16 = static_cast<unsigned short const *>(vp);
		stamp_fail_and_margin_protected = stamp_fail_and_margin_protected
			&& (b16[40 * s16 + 40] == 0x07FFu)
			&& (b16[40 * s16 + 110] == 0x1234u)
			&& (b16[108 * s16 + 40] == 0x07E0u);
		prim->Unlock();
	} else {
		stamp_fail_and_margin_protected = false;
	}

	// 9: Larger 160x160 replacement composite MUST fail geometry match and NOT retain mismatched 128x128 OptionBFallback:
	CompositeSurface = &narrow_orig;
	LogicalSurface = &narrow_orig;
	MTSimHost::Begin_Committed_Render();
	{
		ModernPresenter::FrameBatch b;
		Update_Visible_Surface(false, &narrow_orig);
		MTSimHost::End_Committed_Render();
		ModernPresenter::Resize(128, 128);
		MTSimHost::Notify_Presenter_Pending_Canceled();
	}
	larger_repl.Fill_Rect(larger_repl.Get_Rect(), 0x0000);
	int larger_retry_calls = 0;
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(
		[](void * ctx) {
			++(*static_cast<int *>(ctx));
			MTRenderQueue::Notify_Committed_Background_Blit(false);
		},
		&larger_retry_calls);
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &larger_repl;
				LogicalSurface = &larger_repl;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	MTSimHost::Ensure_Tick_Presented();
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(nullptr, nullptr);
	bool const larger_composite_rejected_cache = (larger_retry_calls == 1) && !MTSimHost::Did_Tick_Present_For_Test();
	TEST_CHECK(stamp_fail_and_margin_protected && larger_composite_rejected_cache,
		"Failed CommandBarStrip::Stamp protected command-bar rows, narrow tactical restore protected outer margin, and larger replacement composite rejected mismatched cache");

	// 10. Transient draw failure (draw_ok == false while FrameReady remains true) retains submitted camera until subsequent Repaint() succeeds:
	CompositeSurface = &narrow_orig;
	TileSurface = &narrow_tile;
	LogicalSurface = &narrow_orig;
	TacticalRect = Rect(0, 0, 128, 96);
	tac.TacPixelX = 240;
	tac.TacPixelY = 230;
	Frame = 0;
	MTSimHost::Begin_Committed_Render();
	Update_Visible_Surface(false, &narrow_orig);
	MTSimHost::End_Committed_Render();
	Frame = 80;
	MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(Point2D(240, 230));
	MTSimHost::Begin_Committed_Render();
	MTSimHost::On_Committed_Background_And_Sidebar_Ready();
	MTRenderQueue::Begin_Pass(&narrow_orig, TacticalRect);
	MTRenderQueue::Try_Enqueue_Fill_Rect(narrow_orig, Rect(16, 16, 16, 16), 0xFFE0);
	MTRenderQueue::End_Pass();
	MTSimHost::Should_Suppress_Committed_Blit();
	MTSimHost::End_Committed_Render();
	MTSimHost::Set_Live_Only_Camera_Tac_Pixel_For_Test(Point2D(256, 244));
	bool transient_fail_deferred_credit = false;
	{
		ModernPresenter::FrameBatch outer_batch;
		MTSimHost::Ensure_Tick_Presented();
		MTSimHost::Notify_Presenter_Flush_Result(~0ull, false, false);
		transient_fail_deferred_credit = !MTSimHost::Did_Tick_Present_For_Test()
			&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(240, 230));
	}
	bool const repaint_after_transient_fail_updated_cam = MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(256, 244));
	TEST_CHECK(transient_fail_deferred_credit && repaint_after_transient_fail_updated_cam,
		"Transient draw failure deferred tick credit while retaining submitted camera for subsequent successful Repaint()");

	// 11. Pre-queue copy failure before ScopedTacticalPresentSubmit MUST NOT retain new camera onto an older presenter submission!
	struct FailBlitPrimarySurface final : DSurface {
		bool FailBlit{false};
		FailBlitPrimarySurface(int w, int h) : DSurface(w, h) {}
		bool Blit_From(Rect const & dclip, Rect const & d, Surface const & s, Rect const & sclip, Rect const & sr, bool t = false, bool u = true) override
		{
			if (FailBlit) {
				return false;
			}
			return DSurface::Blit_From(dclip, d, s, sclip, sr, t, u);
		}
	};
	// Also verify ordinary gameplay has ModalLoopScopeDepth == 0 (startup guard narrowed to modal waits only):
	bool const gameplay_not_in_modal_scope = !MTSimHost::Is_Modal_Loop_Scope_Active();

	tac.ZoomFactor = 1.0;
	tac.TacPixelX = 256;
	tac.TacPixelY = 244;
	Frame = 0;
	CompositeSurface = &narrow_orig;
	TileSurface = &narrow_tile;
	LogicalSurface = &narrow_orig;
	VisibleSurface = prim;
	MTSimHost::Begin_Committed_Render();
	Update_Visible_Surface(false, &narrow_orig);
	MTSimHost::End_Committed_Render();
	bool const base_256_presented = MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(256, 244));

	// Start new render at (272, 260), restore onto replacement composite via checkpoint, then fail VisibleSurface->Blit_From before ScopedTacticalPresentSubmit:
	DSurface prequeue_repl(128, 128);
	prequeue_repl.Fill_Rect(prequeue_repl.Get_Rect(), 0x0000);
	FailBlitPrimarySurface fail_vis_128(128, 128);
	tac.TacPixelX = 272;
	tac.TacPixelY = 260;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &prequeue_repl;
				LogicalSurface = &prequeue_repl;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	fail_vis_128.FailBlit = true;
	VisibleSurface = &fail_vis_128;
	MTSimHost::Ensure_Tick_Presented();
	// Repainting the older (256, 244) frame still in ModernPresenter MUST NOT credit this failed tick or advance DisplayedTacPixel to (272, 260)!
	ModernPresenter::Repaint();
	bool const prequeue_fail_did_not_credit_old_frame = base_256_presented
		&& gameplay_not_in_modal_scope
		&& !MTSimHost::Did_Tick_Present_For_Test()
		&& (MTSimHost::Displayed_Tac_Pixel_For_Test() == Point2D(256, 244));
	VisibleSurface = prim;
	TEST_CHECK(prequeue_fail_did_not_credit_old_frame,
		"Pre-submission copy failure did not attach new camera to older presenter frame and gameplay remained outside modal exit scope");

	// 12. Non-unit zoom (1.05x on 128x128 -> crop rows [3..124] intersect unrestored command bar [96..127]) rejects publishing unrestored command-bar rows:
	CompositeSurface = &narrow_orig;
	LogicalSurface = &narrow_orig;
	TacticalRect = Rect(0, 0, 128, 96);
	Shell_TacticalCommandBarRect = &cmd_bar_rc;
	Map.unknown_byte_5546 = true;
	tac.ZoomFactor = 1.05;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();
	narrow_repl_fail_bar.Fill_Rect(narrow_repl_fail_bar.Get_Rect(), 0x0000);
	narrow_repl_fail_bar.FailCmdLock = true;
	int zoom_cmd_overlap_retries = 0;
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(
		[](void * ctx) {
			++(*static_cast<int *>(ctx));
			MTRenderQueue::Notify_Committed_Background_Blit(false);
		},
		&zoom_cmd_overlap_retries);
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &narrow_repl_fail_bar;
				LogicalSurface = &narrow_repl_fail_bar;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	MTSimHost::Ensure_Tick_Presented();
	narrow_repl_fail_bar.FailCmdLock = false;
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(nullptr, nullptr);
	bool const zoom_cmd_overlap_rejected = (zoom_cmd_overlap_retries == 1) && !MTSimHost::Did_Tick_Present_For_Test();
	TEST_CHECK(zoom_cmd_overlap_rejected,
		"Zoomed 1.05x replacement recovery intersecting unrestored command-bar rows refused to publish unrestored rows");

	// 13 & 14. Visible-only resize after prior checkpoint restore invalidates cache-derived materialization, and screen shake skips Option B cache replay:
	tac.ZoomFactor = 1.0;
	CompositeSurface = &narrow_orig;
	LogicalSurface = &narrow_orig;
	VisibleSurface = prim;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();
	DSurface vis_resized_160(160, 160);
	DSurface repl_before_vis_resize(128, 128);
	repl_before_vis_resize.Fill_Rect(repl_before_vis_resize.Get_Rect(), 0x0000);
	int vis_resize_retries = 0;
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(
		[](void * ctx) {
			++(*static_cast<int *>(ctx));
			MTRenderQueue::Notify_Committed_Background_Blit(false);
		},
		&vis_resize_retries);
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &repl_before_vis_resize;
				LogicalSurface = &repl_before_vis_resize;
			});
			MTSimHost::Run_On_Main_Thread([&]() {
				VisibleSurface = &vis_resized_160;
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	MTSimHost::Ensure_Tick_Presented();
	bool const visible_resize_invalidated_cache_mat = (vis_resize_retries == 1) && !MTSimHost::Did_Tick_Present_For_Test();

	VisibleSurface = prim;
	CompositeSurface = &narrow_orig;
	LogicalSurface = &narrow_orig;
	Map.ScreenX = 4;
	Map.ScreenY = -2;
	int shake_retries = 0;
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(
		[](void * ctx) {
			++(*static_cast<int *>(ctx));
			MTRenderQueue::Notify_Committed_Background_Blit(false);
		},
		&shake_retries);
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();
	DSurface shake_repl(128, 128);
	shake_repl.Fill_Rect(shake_repl.Get_Rect(), 0x0000);
	CompositeSurface = &shake_repl;
	LogicalSurface = &shake_repl;
	MTSimHost::Ensure_Tick_Presented();
	MTSimHost::Set_Fallback_Retry_Handler_For_Test(nullptr, nullptr);
	Map.ScreenX = 0;
	Map.ScreenY = 0;
	bool const screen_shake_skipped_optb = (shake_retries == 1) && !MTSimHost::Did_Tick_Present_For_Test();
	TEST_CHECK(visible_resize_invalidated_cache_mat && screen_shake_skipped_optb,
		"Visible-only resize after checkpoint restore invalidated cache materialization and screen shake skipped Option B cache");

	// 15. Stationary transient backend failure (!draw_ok) retries ModernPresenter::Repaint() at the render cadence instead of permanently skipping:
	HWND transient_hwnd = CreateWindowExA(0, "STATIC", "TransientDrawTarget", WS_POPUP, 0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(transient_hwnd != nullptr && ModernPresenter::Initialize(transient_hwnd, 128, 128, true),
		"Initialized GDI presenter on auxiliary HWND for stationary transient failure cadence retry test");
	DestroyWindow(transient_hwnd);
	VisibleSurface = prim;
	CompositeSurface = &narrow_orig;
	TileSurface = &narrow_tile;
	LogicalSurface = &narrow_orig;
	TacticalRect = Rect(0, 0, 128, 96);
	tac.ZoomFactor = 1.0;
	tac.TacPixelX = 272;
	tac.TacPixelY = 260;
	Frame = 0;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();

	ModernPresenter::DisplayCounts const c0 = ModernPresenter::Display_Counts();
	ModernPresenter::DisplayCounts c1{};
	ModernPresenter::DisplayCounts c2{};
	bool ran_cadence_checks = false;
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			std::this_thread::sleep_for(std::chrono::milliseconds(35));
		},
		[&]() {
			if (!ran_cadence_checks) {
				ran_cadence_checks = true;
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
				MTSimHost::Pump_Async_UI_Frame();
				c1 = ModernPresenter::Display_Counts();
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
				MTSimHost::Pump_Async_UI_Frame();
				c2 = ModernPresenter::Display_Counts();
			}
		});
	MTSimHost::Set_Force_Async_For_Test(false);
	bool const stationary_transient_retried_at_cadence = (c1.Frames > c0.Frames)
		&& (c2.Frames > c1.Frames)
		&& !MTSimHost::Did_Tick_Present_For_Test();
	TEST_CHECK(stationary_transient_retried_at_cadence,
		"Stationary transient backend failure retried Repaint() at render cadence without waiting for external WM_PAINT");

	// 16. Mid-loan snapshot invalidation & deferred WM_DESTROY discard cache materialization without reading live TacticalRect/ZoomFactor:
	HWND ok_hwnd_16 = CreateWindowExA(0, "STATIC", "LoanInvalidateTarget", WS_POPUP, 0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(ok_hwnd_16 != nullptr && ModernPresenter::Initialize(ok_hwnd_16, 128, 128, true),
		"Initialized presenter for mid-loan cache invalidation & deferred WM_DESTROY safety test");
	VisibleSurface = prim;
	CompositeSurface = &narrow_orig;
	TileSurface = &narrow_tile;
	LogicalSurface = &narrow_orig;
	TacticalRect = Rect(0, 0, 128, 96);
	tac.ZoomFactor = 1.0;
	Frame = 0;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();

	DSurface loan_inv_repl(128, 128);
	loan_inv_repl.Fill_Rect(loan_inv_repl.Get_Rect(), 0x0000);
	bool cp_restored_1 = false;
	bool mid_loan_inv_cleared = false;
	std::atomic<bool> sim_poisoned_1{false};
	std::atomic<bool> main_checked_1{false};
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &loan_inv_repl;
				LogicalSurface = &loan_inv_repl;
			});
			Tactical * const saved_live_tac = TacticalMap;
			Rect const saved_live_rect = TacticalRect;
			TacticalMap = reinterpret_cast<Tactical *>(static_cast<std::uintptr_t>(0x1));
			TacticalRect = Rect(11, 22, 33, 44);
			sim_poisoned_1.store(true, std::memory_order_release);
			while (!main_checked_1.load(std::memory_order_acquire)) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			TacticalRect = saved_live_rect;
			TacticalMap = saved_live_tac;
		},
		[&]() {
			if (sim_poisoned_1.load(std::memory_order_acquire) && !main_checked_1.load(std::memory_order_relaxed)) {
				cp_restored_1 = MTRenderQueue::Last_Async_Fallback_Valid();
				MTSimHost::Invalidate_Render_Snapshots();
				mid_loan_inv_cleared = !MTRenderQueue::Last_Async_Fallback_Valid();
				main_checked_1.store(true, std::memory_order_release);
			}
		});

	CompositeSurface = &narrow_orig;
	LogicalSurface = &narrow_orig;
	MTSimHost::Begin_Committed_Render();
	MTSimHost::End_Committed_Render();
	loan_inv_repl.Fill_Rect(loan_inv_repl.Get_Rect(), 0x0000);
	bool cp_restored_2 = false;
	bool defer_destroy_ok = false;
	bool defer_destroy_cleared = false;
	std::atomic<bool> sim_poisoned_2{false};
	std::atomic<bool> main_checked_2{false};
	MainWindow = ok_hwnd_16;
	GameActive = 1;
	ReadyToQuit = 0;
	MTSimHost::Reset_Terminal_Shutdown_For_Test();
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				CompositeSurface = &loan_inv_repl;
				LogicalSurface = &loan_inv_repl;
			});
			Tactical * const saved_live_tac = TacticalMap;
			Rect const saved_live_rect = TacticalRect;
			TacticalMap = reinterpret_cast<Tactical *>(static_cast<std::uintptr_t>(0x1));
			TacticalRect = Rect(15, 25, 35, 45);
			sim_poisoned_2.store(true, std::memory_order_release);
			while (!main_checked_2.load(std::memory_order_acquire)) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			TacticalRect = saved_live_rect;
			TacticalMap = saved_live_tac;
		},
		[&]() {
			if (sim_poisoned_2.load(std::memory_order_acquire) && !main_checked_2.load(std::memory_order_relaxed)) {
				cp_restored_2 = MTRenderQueue::Last_Async_Fallback_Valid();
				defer_destroy_ok = MTSimHost::Should_Defer_Window_Destroy();
				defer_destroy_cleared = !MTRenderQueue::Last_Async_Fallback_Valid();
				main_checked_2.store(true, std::memory_order_release);
			}
		});
	MTSimHost::Set_Force_Async_For_Test(false);
	DestroyWindow(ok_hwnd_16);
	MTSimHost::Reset_Terminal_Shutdown_For_Test();
	TEST_CHECK(cp_restored_1 && mid_loan_inv_cleared && cp_restored_2 && defer_destroy_ok && defer_destroy_cleared,
		"Mid-loan invalidation and deferred WM_DESTROY discarded cached composite without reading live TacticalRect or TacticalMap->ZoomFactor");

	// 17. Conditional ScopedModalLoopGuard activates outside checkpoints (Init_Game / sync Play_Movie) and skips inside checkpoints:
	bool sync_modal_active = false;
	int sync_modal_exit_hits = 0;
	HWND sync_modal_hwnd = CreateWindowExA(0, kR7DestroyCls, "SyncModalMovieInitTest", WS_POPUP, 0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
	TEST_CHECK(sync_modal_hwnd != nullptr, "Created HWND for synchronous modal/movie WM_DESTROY guard test");
	MainWindow = sync_modal_hwnd;
	GameActive = 1;
	ReadyToQuit = 0;
	GameInFocus = false;
	MTSimHost::Set_Terminal_Exit_Handler_For_Test(
		[](void * ctx) {
			++(*static_cast<int *>(ctx));
		},
		&sync_modal_exit_hits);
	{
		MTSimHost::ScopedModalLoopGuard sync_guard(!MTSimHost::Is_In_Main_Thread_Checkpoint());
		sync_modal_active = MTSimHost::Is_Modal_Loop_Scope_Active();
		DestroyWindow(sync_modal_hwnd);
	}
	MTSimHost::Set_Terminal_Exit_Handler_For_Test(nullptr, nullptr);
	Play_Movie("__nonexistent_terminal_movie__.bik", THEME_NONE, true, false, true, true);
	MTSimHost::Reset_Terminal_Shutdown_For_Test();

	bool cp_modal_suppressed = false;
	MTSimHost::Set_Force_Async_For_Test(true);
	MTSimHost::Execute_Logic_Tick(
		[&]() {
			MTSimHost::Run_On_Main_Thread([&]() {
				MTSimHost::ScopedModalLoopGuard cp_guard(!MTSimHost::Is_In_Main_Thread_Checkpoint());
				cp_modal_suppressed = MTSimHost::Is_In_Main_Thread_Checkpoint() && !MTSimHost::Is_Modal_Loop_Scope_Active();
			});
		},
		[]() {});
	MTSimHost::Set_Force_Async_For_Test(false);
	TEST_CHECK(sync_modal_active && sync_modal_exit_hits == 1 && cp_modal_suppressed && !MTSimHost::Is_Modal_Loop_Scope_Active(),
		"ScopedModalLoopGuard activates for synchronous Init_Game/Play_Movie unfocused WM_DESTROY while staying inactive inside checkpoints");

	MTSimHost::Discard_Render_Snapshots();
	delete prim;
	ModernPresenter::Shutdown();

	Frame = saved_frame;
	VideoModeHeight = saved_vh;
	VideoModeWidth = saved_vw;
	Map.unknown_byte_5546 = saved_cmd_flag;
	Options.IsSidebarOnRight = saved_sb_right;
	TacticalActive = saved_tac_act;
	Shell_TacticalCommandBarRect = saved_cmd_ptr;
	TacticalRect = saved_tac_rc;
	AlphaBuffer = saved_a;
	DepthBuffer = saved_z;
	VisibleSurface = saved_vis;
	CompositeSurface = saved_comp;
	TileSurface = saved_tile;
	LogicalSurface = saved_log;
	TacticalMap = saved_tac;
	Rule = saved_rule;
	Scen = saved_scen;
	MouseCursor = saved_mouse;
	Keyboard = saved_kb;
	SpecialDialog = saved_sdlg;
	Options.GameSpeed = saved_game_speed;
	Session.TrapFrame = saved_trap_frame;
	Session.Type = saved_sess_type;
	Session.Suspended = saved_susp;
	IgnoreInput = saved_ignore;
	PlayerWins = saved_wins;
	GameInFocus = saved_focus;
	ReadyToQuit = saved_rq;
	GameActive = saved_ga;
	MainWindow = saved_wnd;
	return true;
}

bool Test_HighRate_MouseMove_Coalescing_And_Zero_Starvation(void)
{
	std::printf("[ASYNC TEST 19] High-rate WM_MOUSEMOVE coalescing, click ordering & zero-starvation pump...\n");

	MTRuntime::Configure(4, true, true, true);
	MTRuntime::Set_Render_Worker_Count(2);
	MTRuntime::Set_Async_Sim_Enabled(true);
	MTInterp::Set_Enabled(true);
	MTInterp::Set_Max_Render_FPS(240);

	HWND const saved_wnd = MainWindow;
	int const saved_ga = GameActive;
	int const saved_rq = ReadyToQuit;
	bool const saved_focus = GameInFocus;
	bool const saved_in_main = InMainLoop;
	bool const saved_tac_act = TacticalActive;
	bool const saved_ignore = IgnoreInput;
	bool const saved_sb_right = Options.IsSidebarOnRight;
	SpecialDialogType const saved_sdlg = SpecialDialog;
	Mouse * const saved_mouse = MouseCursor;
	KeyboardClass * const saved_kb = Keyboard;
	ScenarioClass * const saved_scen = Scen;
	RulesClass * const saved_rule = Rule;
	Tactical * const saved_tac = TacticalMap;
	Surface * const saved_log = LogicalSurface;
	Surface * const saved_tile = TileSurface;
	Surface * const saved_comp = CompositeSurface;
	Surface * const saved_vis = VisibleSurface;
	Rect const saved_tac_rc = TacticalRect;
	Rect * const saved_cmd_ptr = Shell_TacticalCommandBarRect;
	int const saved_vw = VideoModeWidth;
	int const saved_vh = VideoModeHeight;
	int const saved_frame = Frame;

	struct ProbeState {
		WNDPROC OrigProc{nullptr};
		std::atomic<int> DispatchedMoves{0};
		std::atomic<int> DispatchedPaints{0};
		std::atomic<int> DispatchedLeaves{0};
		Point2D PosAtLeftDown{-1, -1};
		Point2D PosAtLeftUp{-1, -1};
		int DownCount{0};
		int UpCount{0};

		static LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
		{
			auto * p = reinterpret_cast<ProbeState *>(GetWindowLongPtrA(w, GWLP_USERDATA));
			if (p != nullptr) {
				if (m == WM_MOUSEMOVE) {
					p->DispatchedMoves.fetch_add(1, std::memory_order_relaxed);
				} else if (m == WM_PAINT) {
					p->DispatchedPaints.fetch_add(1, std::memory_order_relaxed);
				} else if (m == WM_MOUSELEAVE) {
					p->DispatchedLeaves.fetch_add(1, std::memory_order_relaxed);
				} else if (m == WM_LBUTTONDOWN && MouseCursor != nullptr) {
					p->PosAtLeftDown = MouseCursor->Get_Mouse_Point();
					++p->DownCount;
				} else if (m == WM_LBUTTONUP && MouseCursor != nullptr) {
					p->PosAtLeftUp = MouseCursor->Get_Mouse_Point();
					++p->UpCount;
				}
			}
			return Windows_Procedure(w, m, wp, lp);
		}
	} probe;

	HWND const hwnd = CreateWindowExA(
		0, "STATIC", "MouseStormProbe", WS_POPUP | WS_VISIBLE,
		0, 0, 128, 128, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
	TEST_CHECK(hwnd != nullptr, "Created visible popup HWND for WM_MOUSEMOVE storm test");
	SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&probe));
	probe.OrigProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(
		hwnd,
		GWLP_WNDPROC,
		reinterpret_cast<LONG_PTR>(&ProbeState::WndProc)));
	TEST_CHECK(probe.OrigProc != nullptr, "Subclassed probe HWND with CALLBACK Windows_Procedure wrapper");

	ScenarioClass scen_local;
	RulesClass rule_local;
	Tactical tac_local;
	KeyboardClass kb_local;
	DSurface comp_surf(128, 128);
	DSurface tile_surf(128, 128);
	comp_surf.Fill_Rect(comp_surf.Get_Rect(), 0x03E0);
	tile_surf.Fill_Rect(tile_surf.Get_Rect(), 0x03E0);

	MainWindow = hwnd;
	VideoModeWidth = 128;
	VideoModeHeight = 128;
	DSurface * const prim = DSurface::Create_Primary(nullptr);
	TEST_CHECK(prim != nullptr, "Created primary DSurface bound to ModernPresenter on probe HWND");
	TEST_CHECK(ModernPresenter::Initialize(hwnd, 128, 128, true),
		"Initialized GDI presenter backend on probe HWND for deterministic headless redraw checks");
	prim->Fill_Rect(prim->Get_Rect(), 0x03E0);
	WWMouseClass mouse_local(prim, hwnd);

	GameActive = 1;
	ReadyToQuit = 0;
	GameInFocus = true;
	InMainLoop = false;
	TacticalActive = false;
	IgnoreInput = false;
	Options.IsSidebarOnRight = true;
	Shell_TacticalCommandBarRect = nullptr;
	SpecialDialog = SDLG_NONE;
	Scen = &scen_local;
	Rule = &rule_local;
	TacticalMap = &tac_local;
	Keyboard = &kb_local;
	MouseCursor = &mouse_local;
	Start_Mouse_Thread();
	mouse_local.Capture_Mouse();
	mouse_local.Calc_Confining_Rect();

	// Drain initial creation/show messages before controlled burst test:
	MSG drain_msg;
	while (PeekMessageA(&drain_msg, nullptr, 0, 0, PM_REMOVE)) {
		TranslateMessage(&drain_msg);
		DispatchMessageA(&drain_msg);
	}
	kb_local.Clear();
	probe.DispatchedMoves.store(0, std::memory_order_relaxed);
	probe.DispatchedPaints.store(0, std::memory_order_relaxed);
	probe.DispatchedLeaves.store(0, std::memory_order_relaxed);
	probe.DownCount = 0;
	probe.UpCount = 0;

	// 1. Chronological coalescing: 40 moves -> LBUTTONDOWN(40,40) -> 35 moves -> LBUTTONUP(75,75).
	for (int i = 1; i <= 40; ++i) {
		PostMessageA(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(i, i));
	}
	PostMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(40, 40));
	for (int i = 41; i <= 75; ++i) {
		PostMessageA(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(i, i));
	}
	PostMessageA(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(75, 75));

	Windows_Message_Handler();
	Windows_Message_Handler();

	int const coalesced_dispatches = probe.DispatchedMoves.load(std::memory_order_relaxed);
	bool const coalesced_and_ordered = (coalesced_dispatches >= 2 && coalesced_dispatches <= 6)
		&& (probe.DownCount == 1 && probe.UpCount == 1)
		&& (probe.PosAtLeftDown == Point2D(40, 40))
		&& (probe.PosAtLeftUp == Point2D(75, 75))
		&& (mouse_local.Get_Mouse_Point() == Point2D(75, 75));

	// 2. Continuous ~10,000 Hz WM_MOUSEMOVE storm during active tactical frame pacing:
	LogicalSurface = &comp_surf;
	CompositeSurface = &comp_surf;
	TileSurface = &tile_surf;
	VisibleSurface = prim;
	TacticalRect = Rect(0, 0, 128, 128);
	tac_local.ZoomFactor = 1.0;
	tac_local.TacPixelX = 64;
	tac_local.TacPixelY = 64;
	Frame = 10;
	InMainLoop = true;
	TacticalActive = true;

	MTSimHost::Begin_Committed_Render();
	MTRenderQueue::Notify_Committed_Background_Blit(true);
	Update_Visible_Surface(false, &comp_surf);
	MTSimHost::End_Committed_Render();

	bool const handles_live_cursor_between_ticks = MTSimHost::Handles_Live_Cursor_Present();
	while (PeekMessageA(&drain_msg, nullptr, 0, 0, PM_REMOVE)) {
		TranslateMessage(&drain_msg);
		DispatchMessageA(&drain_msg);
	}
	probe.DispatchedPaints.store(0, std::memory_order_relaxed);
	probe.DispatchedLeaves.store(0, std::memory_order_relaxed);

	std::atomic<bool> stop_flood{false};
	std::thread flood_thread([&]() {
		int pos = 10;
		while (!stop_flood.load(std::memory_order_relaxed)) {
			pos = 10 + ((pos - 9) % 100);
			PostMessageA(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(pos, pos));
			LARGE_INTEGER f{}, t0{}, t1{};
			if (QueryPerformanceFrequency(&f) && f.QuadPart > 0) {
				QueryPerformanceCounter(&t0);
				LONGLONG const wait_ticks = std::max<LONGLONG>(1, f.QuadPart / 10000);
				do {
					QueryPerformanceCounter(&t1);
				} while ((t1.QuadPart - t0.QuadPart) < wait_ticks && !stop_flood.load(std::memory_order_relaxed));
			}
		}
	});

	std::this_thread::sleep_for(std::chrono::milliseconds(5));

	auto const handler_t0 = std::chrono::steady_clock::now();
	Windows_Message_Handler();
	auto const handler_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - handler_t0).count();

	ModernPresenter::DisplayCounts const before_storm_counts = ModernPresenter::Display_Counts();
	int completed_ticks = 0;
	int completed_main_calls = 0;
	bool handles_live_cursor_mid_loan = true;
	MTSimHost::Set_Force_Async_For_Test(true);
	auto const ticks_t0 = std::chrono::steady_clock::now();
	for (int t = 0; t < 5; ++t) {
		MTSimHost::Execute_Logic_Tick(
			[&]() {
				std::this_thread::sleep_for(std::chrono::milliseconds(8));
				MTSimHost::Run_On_Main_Thread([&]() {
					++completed_main_calls;
				});
				std::this_thread::sleep_for(std::chrono::milliseconds(8));
				++completed_ticks;
			},
			[&]() {
				if (!MTSimHost::Handles_Live_Cursor_Present()) {
					handles_live_cursor_mid_loan = false;
				}
				MTSimHost::Pump_Async_UI_Frame();
			});
	}
	auto const ticks_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - ticks_t0).count();
	MTSimHost::Set_Force_Async_For_Test(false);

	stop_flood.store(true, std::memory_order_release);
	if (flood_thread.joinable()) {
		flood_thread.join();
	}

	ModernPresenter::DisplayCounts const after_storm_counts = ModernPresenter::Display_Counts();
	int const total_paints = probe.DispatchedPaints.load(std::memory_order_relaxed);
	int const leave_events = probe.DispatchedLeaves.load(std::memory_order_relaxed);
	int const non_leave_wm_paints = total_paints - leave_events;
	Point2D const final_storm_pos = mouse_local.Get_Mouse_Point();

	Stop_Mouse_Thread();
	MTSimHost::Discard_Render_Snapshots();
	delete prim;
	ModernPresenter::Shutdown();
	SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(probe.OrigProc));
	SetWindowLongPtrA(hwnd, GWLP_USERDATA, 0);
	DestroyWindow(hwnd);
	while (PeekMessageA(&drain_msg, nullptr, 0, 0, PM_REMOVE)) {}

	Frame = saved_frame;
	VideoModeHeight = saved_vh;
	VideoModeWidth = saved_vw;
	Shell_TacticalCommandBarRect = saved_cmd_ptr;
	TacticalRect = saved_tac_rc;
	VisibleSurface = saved_vis;
	CompositeSurface = saved_comp;
	TileSurface = saved_tile;
	LogicalSurface = saved_log;
	TacticalMap = saved_tac;
	Rule = saved_rule;
	Scen = saved_scen;
	Keyboard = saved_kb;
	MouseCursor = saved_mouse;
	SpecialDialog = saved_sdlg;
	Options.IsSidebarOnRight = saved_sb_right;
	IgnoreInput = saved_ignore;
	TacticalActive = saved_tac_act;
	InMainLoop = saved_in_main;
	GameInFocus = saved_focus;
	ReadyToQuit = saved_rq;
	GameActive = saved_ga;
	MainWindow = saved_wnd;

	TEST_CHECK(coalesced_and_ordered,
		"Consecutive WM_MOUSEMOVE bursts coalesced while preserving exact chronological cursor coordinates before mouse clicks");
	TEST_CHECK(handles_live_cursor_between_ticks && handles_live_cursor_mid_loan && non_leave_wm_paints <= 0,
		"Active tactical frame pacer handled live cursor movement without triggering unpaced RedrawWindow WM_PAINT storms");
	TEST_CHECK(handler_ms < 50 && ticks_ms < 600 && completed_ticks == 5 && completed_main_calls == 5
		&& after_storm_counts.Frames > before_storm_counts.Frames
		&& final_storm_pos.X >= 10 && final_storm_pos.Y >= 10,
		"Continuous 10 kHz WM_MOUSEMOVE flood neither blocked Windows_Message_Handler nor starved SimThread checkpoints or subframe presents");
	return true;
}

} // namespace

int main(int argc, char ** argv)
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc == 2 && argv != nullptr && argv[1] != nullptr) {
		if (std::strcmp(argv[1], "--child-emergency-exit") == 0) {
			return Run_Child_Emergency_Exit_Mode();
		}
		if (std::strcmp(argv[1], "--child-modal-destroy") == 0) {
			return Run_Child_Modal_Destroy_Mode();
		}
	}
	bool ok = true;
	ok = ok && Test_INI_And_Env_Contract();
	ok = ok && Test_Dual_Pool_NonBlocking_And_Snapshot_Replay();
	ok = ok && Test_SimThread_CrossLane_Serial_Safety();
	ok = ok && Test_Cooperative_Main_Thread_Checkpoints();
	ok = ok && Test_World_Anchored_AsyncMapMsgQueue_Reconciliation();
	ok = ok && Test_Real_HWND_Capture_Drag_And_Wheel();
	ok = ok && Test_Left_Sidebar_And_Command_Bar_Geometry();
	ok = ok && Test_Checkpoint_Close_And_Pump_Exception_Safety();
	ok = ok && Test_Snapshot_Voxel_DepthWrite_And_First_Direct_Draw();
	ok = ok && Test_Left_Sidebar_Recorder_Replay_And_Raster_Parity();
	ok = ok && Test_Unified_Input_FIFO_Modifiers_Clear_And_Capture_Theft();
	ok = ok && Test_Deferred_Close_Race_Free_And_Checkpoint_Runtime_Shutdown();
	ok = ok && Test_Checked_Presentation_And_Per_Tick_Fallback();
	ok = ok && Test_Round3_Edge_Cases_And_Bounds();
	ok = ok && Test_Round4_Lifecycles_Surface_Identity_And_Present_Gates();
	ok = ok && Test_Round5_Zoom_Pan_Replacement_Occlusion_WaveCrop_And_WheelLock();
	ok = ok && Test_Round6_FocusWait_MissionEnd_PanTileLock_CmdBar_And_TerminalEffects();
	ok = ok && Test_Round7_EmergencyExit_ModalDestroy_InputGuards_ZoomOptionB_CmdBarRead_And_TransientDraw();
	ok = ok && Test_HighRate_MouseMove_Coalescing_And_Zero_Starvation();

	MTSimHost::Set_Force_Async_For_Test(false);
	MTSimHost::Shutdown_Runtime_And_Host();

	if (!ok) {
		std::fprintf(stderr, "mt_async_sim_test FAILED\n");
		return 1;
	}
	std::printf("All mt_async_sim_test checks PASSED.\n");
	return 0;
}

#else

int main(void)
{
	return 0;
}

#endif // RA2_MODERN_BUILD
