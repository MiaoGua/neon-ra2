// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#ifdef RA2_MODERN_BUILD

#include "point.h"
#include "rect.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

#ifdef _WIN32
#include <windows.h>
#endif

class ObjectClass;
class Surface;

enum AsyncInputModifierBits : std::uint8_t {
	ASYNC_MOD_NONE  = 0,
	ASYNC_MOD_SHIFT = 1u << 0,
	ASYNC_MOD_CTRL  = 1u << 1,
	ASYNC_MOD_ALT   = 1u << 2
};

struct AsyncMapQueuedMessage {
	HWND Hwnd{nullptr};
	UINT Message{0};
	WPARAM WParam{0};
	LPARAM RawLParam{0};
	Point2D ClickWorldPixel{0, 0};
	Point2D ScreenPoint{0, 0};
	int WheelDelta{0};
	std::uint8_t ModifierMask{ASYNC_MOD_NONE};
	bool InTactical{false};
	bool WasRubberBand{false};
	bool WasRightDrag{false};
};

// Applies reconciled rubber-band endpoints on DisplayClass only when an active left-press gesture was accepted.
void Async_Apply_Display_Rubber_Band(Rect const & tac_rect, Point2D const & start_rel, Point2D const & end_rel);
bool Async_Is_Display_Drag_Gesture_Accepted(void);

// Persistent simulation host, main-thread checkpoint broker, and non-blocking async snapshot UI pipeline.
class MTSimHost
{
public:
	typedef void (__cdecl *CallbackFn)(void * context);
	typedef void (__cdecl *DeferredCloseTestFn)(HWND hwnd, void * context);
	typedef void (__cdecl *EmergencyExitTestFn)(bool has_exit_code, int exit_code, void * context);
	typedef void (__cdecl *TerminalExitTestFn)(void * context);
	typedef void (__cdecl *ReconciledMsgSinkFn)(
		HWND hwnd,
		UINT message,
		WPARAM wparam,
		LPARAM reconciled_lparam,
		bool synthesize_band_hold,
		Point2D band_start_tac_rel,
		Point2D band_end_tac_rel,
		void * context);

	static void Shutdown(void);
	static void Shutdown_Runtime_And_Host(void);
	static bool On_Runtime_Pre_Shutdown(void);
	static void Wait_Idle_And_Reset(void);
	static void Invalidate_Render_Snapshots(void);
	static void Discard_Render_Snapshots(void);

	static bool Is_Async_Tick_Eligible(void);
	static bool Is_Sim_Loan_Active(void);
	static bool Is_Async_Ingress_Guarded(void);
	static bool Should_Block_Live_Mouse_Wheel(void);
	static bool Is_In_Main_Thread_Checkpoint(void);
	static bool Is_On_Sim_Thread(void);
	static bool Last_Tick_Was_Async(void);

	static bool Request_Deferred_Close(HWND hwnd);
	static bool Has_Deferred_Close(void);
	static void Notify_Terminal_Shutdown(void);
	static bool Is_Terminal_Shutdown(void);
	static void Reset_Terminal_Shutdown_For_Test(void);
	static bool Should_Defer_Window_Destroy(void);
	static bool Defer_Emergency_Exit(void);
	static void Prepare_For_Exit_Process(int code);
	static void Destroy_Main_Window_Synchronously_On_Main_Thread(void);
	static void Enter_Modal_Loop_Scope(void);
	static void Leave_Modal_Loop_Scope(void);
	static bool Is_Modal_Loop_Scope_Active(void);
	static void Complete_Unexpected_Window_Destroy(bool had_active_dialog);
	struct ScopedModalLoopGuard {
		bool Active{true};
		explicit ScopedModalLoopGuard(bool enable = true) : Active(enable)
		{
			if (Active) {
				MTSimHost::Enter_Modal_Loop_Scope();
			}
		}
		~ScopedModalLoopGuard(void) { Release(); }
		void Release(void)
		{
			if (Active) {
				Active = false;
				MTSimHost::Leave_Modal_Loop_Scope();
			}
		}
		ScopedModalLoopGuard(ScopedModalLoopGuard const &) = delete;
		ScopedModalLoopGuard & operator=(ScopedModalLoopGuard const &) = delete;
	};
	static void Set_Suppress_User_Movie_Breakout(bool suppress);
	static bool Should_Inject_Checkpoint_Close_Breakout(void);
	static bool Should_Suppress_Checkpoint_User_Breakout(void);

	static bool Is_Composing_Primary_Subframe(void);
	static bool Handles_Live_Cursor_Present(void);
	static void Wait_Sim_Tick_Done_For_Modal_Loop(void);
	static void Set_OS_Modal_Size_Move(bool active);
	static bool Is_Replaying_Barrier_Input(void);
	static bool Get_Replay_Modifier_Override(std::uint8_t & out_mask);
	static void Purge_Queued_Keyboard_Input_On_Main_Thread(void);
	static void Begin_Tactical_Present_Submit(Rect const & dest_screen_rect);
	static void End_Tactical_Present_Submit(void);
	static void Notify_Update_Visible_Surface_Result(Surface const * src_surface, bool succeeded);
	static void Notify_Presenter_Frame_Submitted(std::uint64_t submit_seq, int left, int top, int right, int bottom, bool is_full);
	static void Notify_Presenter_Batch_Queued(std::uint64_t submit_seq);
	static void Notify_Presenter_Flush_Result(std::uint64_t submit_seq, bool draw_ok, bool draw_skipped = false);
	static void Notify_Presenter_Pending_Canceled(void);
	static bool Can_Publish_Committed_Composite(void);
	static std::uint64_t Committed_Render_Generation_For_Test(void);

	static void Set_Force_Async_For_Test(bool force);
	static bool Force_Async_For_Test(void);
	static bool Is_Sim_Tick_Done_For_Test(void);
	static DWORD Sim_Thread_Id_For_Test(void);
	static void Set_Deferred_Close_Handler_For_Test(DeferredCloseTestFn fn, void * context);
	static void Set_Emergency_Exit_Handler_For_Test(EmergencyExitTestFn fn, void * context);
	static void Set_Terminal_Exit_Handler_For_Test(TerminalExitTestFn fn, void * context);
	static void Set_Fallback_Retry_Handler_For_Test(CallbackFn fn, void * context);
	static void Set_Simulated_Modifier_State_For_Test(bool enable, std::uint8_t mask);
	static void Set_Input_Locked_For_Test(bool locked);
	static bool Did_Tick_Present_For_Test(void);
	static Point2D Displayed_Tac_Pixel_For_Test(void);

	static void Execute_Logic_Tick_Raw(
		CallbackFn logic_fn,
		void * logic_ctx,
		CallbackFn ui_pump_fn,
		void * ui_pump_ctx);

	template<typename LogicFn, typename PumpFn>
	static void Execute_Logic_Tick(LogicFn && logic_fn, PumpFn && ui_pump_fn)
	{
		using LogicT = std::remove_reference_t<LogicFn>;
		using PumpT = std::remove_reference_t<PumpFn>;

		struct LogicAdapter {
			LogicT * Fn;
			static void __cdecl Invoke(void * ctx)
			{
				(*static_cast<LogicAdapter *>(ctx)->Fn)();
			}
		} l_adapter{&logic_fn};

		struct PumpAdapter {
			PumpT * Fn;
			static void __cdecl Invoke(void * ctx)
			{
				(*static_cast<PumpAdapter *>(ctx)->Fn)();
			}
		} p_adapter{&ui_pump_fn};

		Execute_Logic_Tick_Raw(&LogicAdapter::Invoke, &l_adapter, &PumpAdapter::Invoke, &p_adapter);
	}

	static void Run_On_Main_Thread_Raw(CallbackFn fn, void * context);

	template<typename Fn>
	static void Run_On_Main_Thread(Fn && fn)
	{
		using FnT = std::remove_reference_t<Fn>;
		struct Adapter {
			FnT * Callable;
			static void __cdecl Invoke(void * ctx)
			{
				(*static_cast<Adapter *>(ctx)->Callable)();
			}
		} adapter{&fn};
		Run_On_Main_Thread_Raw(&Adapter::Invoke, &adapter);
	}

	static void Defer_Palette_Tint(int r, int g, int b, bool tint);
	static void Defer_Tactical_Redraw(void);
	static void Defer_Focus_Change(bool in_focus);
	static void Apply_Pending_Main_Thread_Effects(void);

	static bool Begin_Direct_Render_If_Uncommitted(void);
	static void End_Direct_Render_If_Uncommitted(bool active);
	struct ScopedDirectRenderScope {
		bool Active{false};
		ScopedDirectRenderScope(void) : Active(MTSimHost::Begin_Direct_Render_If_Uncommitted()) {}
		~ScopedDirectRenderScope(void) { MTSimHost::End_Direct_Render_If_Uncommitted(Active); }
		ScopedDirectRenderScope(ScopedDirectRenderScope const &) = delete;
		ScopedDirectRenderScope & operator=(ScopedDirectRenderScope const &) = delete;
	};
	struct ScopedTacticalPresentSubmit {
		bool Active{false};
		ScopedTacticalPresentSubmit(bool active, Rect const & dest_rect) : Active(active)
		{
			if (Active) {
				MTSimHost::Begin_Tactical_Present_Submit(dest_rect);
			}
		}
		~ScopedTacticalPresentSubmit(void)
		{
			if (Active) {
				MTSimHost::End_Tactical_Present_Submit();
			}
		}
		ScopedTacticalPresentSubmit(ScopedTacticalPresentSubmit const &) = delete;
		ScopedTacticalPresentSubmit & operator=(ScopedTacticalPresentSubmit const &) = delete;
	};

	static void Begin_Committed_Render(void);
	static void Notify_Tactical_Background_Pass(bool tile_modified, bool camera_scrolled = false);
	static void On_Committed_Background_And_Sidebar_Ready(void);
	static bool Is_Option_A_Capture_Armed(void);
	static bool Is_Capturing_Hud_Overlays(void);
	static Surface * Begin_Hud_Overlay_Redirect(Surface * & out_saved_composite, Surface * & out_saved_logical);
	static void End_Hud_Overlay_Redirect(Surface * saved_composite, Surface * saved_logical, bool world_anchored);
	static bool Should_Suppress_Committed_Blit(void);
	static void End_Committed_Render(void);

	static void Pump_Async_UI_Frame(void);
	static void Pump_Sync_Delay_Loop(bool allow_subframes);
	static void Ensure_Tick_Presented(void);
	static bool Consume_Integrated_Keyboard_Scroll(void);

	static bool Buffer_Async_Window_Message(HWND hwnd, UINT message, WPARAM wparam, LPARAM map_lparam);
	static void Buffer_Async_Mouse_Wheel(int wheel_delta);
	static void Buffer_Async_Transport_Message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
	static bool Buffer_Async_Keyboard_Message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
	static void Commit_Barrier_Input_And_Camera(void);

	static void Reset_Input_Queue_For_Test(Rect const & tactical_rect, Point2D const & committed_tac_pixel);
	static void Set_Live_Camera_Tac_Pixel_For_Test(Point2D const & live_tac_pixel);
	static void Set_Live_Only_Camera_Tac_Pixel_For_Test(Point2D const & live_tac_pixel);
	static Point2D Live_Camera_Tac_Pixel_For_Test(void);
	static std::size_t Queued_Async_Message_Count_For_Test(void);
	static void Reconcile_Queued_Messages_For_Test(
		Point2D const & final_tac_pixel,
		ReconciledMsgSinkFn sink_fn,
		void * sink_ctx);
	static void Compute_Subframe_Layout_For_Test(
		Rect const & tactical_rect,
		Rect const & tile_surface_rect,
		Rect const & composite_surface_rect,
		Rect const & visible_surface_rect,
		Rect const & cmd_bar_rect,
		bool sidebar_on_right,
		int sidebar_width,
		Rect & out_src_tac_rect,
		Rect & out_dest_tac_rect,
		int & out_replay_bias_x,
		Rect & out_src_cmd_bar_rect,
		Point2D & out_dest_cmd_bar_pos);
};

#endif // RA2_MODERN_BUILD
