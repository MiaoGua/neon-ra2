// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#ifdef RA2_MODERN_BUILD
#include "txtlabel.h"
#include "_xmouse.h"
#endif
#include "winstub.h"
#include "_keyboar.h"
#include "_map.h"
#include "_rect.h"
#include "_surface.h"
#include "_tooltip.h"
#include "ccfile.h"
#include "cctooltip.h"
#include "cdcntrl.h"
#include "convert.h"
#include "dbgprint.h"
#include "draw.h"
#include "dsaudio.h"
#include "dsurface.h"
#include "globals.h"
#include "init.h"
#include "misc.h"
#include "movie.h"
#include "movies.h"
#include "pcx.h"
#include "resource.h"
#include "theme.h"
#include "webbrowser.h"
#include "win.h"
#include "windlg.h"
#include "winfix.h"
#include "wsproto.h"
#include "wwmous.h"
#include "mainopt.h"
#include "conquer.h"
#include "bsurface.h"
#include <commctrl.h>
#include <math.h>
#include "geometry.h"
#ifdef RA2_MODERN_BUILD
#include "mt_async_sim.h"
#include "present_dxgi.h"
#include <cstddef>
#include <memory>
#include <imm.h>

#endif

// SYNTHETIC: GAMEMD 0x007771B0 SYMBOL
// _$E2

// SYNTHETIC: GAMEMD 0x007771D0 SYMBOL
// _$E67
// SYNTHETIC: GAMEMD 0x00777200 SYMBOL
// _$E70
// SYNTHETIC: GAMEMD 0x00777220 SYMBOL
// _$E73
// SYNTHETIC: GAMEMD 0x00777240 SYMBOL
// _$E76
// SYNTHETIC: GAMEMD 0x00777260 SYMBOL
// _$E79
// SYNTHETIC: GAMEMD 0x00777280 SYMBOL
// _$E82
// SYNTHETIC: GAMEMD 0x007772A0 SYMBOL
// _$E85
// SYNTHETIC: GAMEMD 0x007772E0 SYMBOL
// _$E88
// SYNTHETIC: GAMEMD 0x00777310 SYMBOL
// _$E91
// SYNTHETIC: GAMEMD 0x00777340 SYMBOL
// _$E94
// SYNTHETIC: GAMEMD 0x00777370 SYMBOL
// _$E97
// SYNTHETIC: GAMEMD 0x00777380 SYMBOL
// _$E100

#ifdef RA2_MODERN_BUILD
DWORD MainThread;
#else
HANDLE MainThread;
#endif
HINSTANCE ProgramInstance;
HWND MainWindow;
HWND UnusedWindow;

#ifdef RA2_MODERN_BUILD
namespace Game { HIMC hIMC; }
namespace Unsorted { extern bool ScenarioStarted; }
#else
namespace Game { void * hIMC; }
namespace Unsorted { extern bool ScenarioStarted; extern int CurrentFrame; extern bool ArmageddonMode; }
#endif

void __cdecl DebugString(char const * format, ...);
void __fastcall Pause_Ingame_Movie(bool state);
void Audio_Focus_Lose(void);
void Audio_Focus_Regain(void);

#ifndef RA2_MODERN_BUILD
extern WWMouseClass * Win_WWMouseCursor;
#endif
bool Win_MouseWasCaptured;

// SYNTHETIC: GAMEMD 0x007773A0 SYMBOL
// _$E103

// FUNCTION: GAMEMD 0x007773C0
void Focus_Loss(void)
{
	DebugString("Focus_Loss()\n");
	Pause_Ingame_Movie(true);
	Audio_Focus_Lose();
#ifdef RA2_MODERN_BUILD
	if (MouseCursor) {
		Win_MouseWasCaptured = MouseCursor->Is_Captured();
#else
	if (Win_WWMouseCursor) {
		Win_MouseWasCaptured = Win_WWMouseCursor->Is_Captured();
#endif
		DebugString("Focus_Loss(): _MouseCaptured = %s\n", Win_MouseWasCaptured ? "true" : "false");
#ifdef RA2_MODERN_BUILD
		MouseCursor->Release_Mouse();
#else
		Win_WWMouseCursor->Release_Mouse();
#endif
	}
}

HWND WS_Top_Window(void);

// FUNCTION: GAMEMD 0x00777420
void Focus_Restore(void)
{
	DebugString("Focus_Restore()\n");
	Audio_Focus_Regain();
	DebugString("Focus_Restore(): _MouseCaptured = %s\n", Win_MouseWasCaptured ? "true" : "false");
#ifdef RA2_MODERN_BUILD
	if (MouseCursor && Win_MouseWasCaptured == true && !Debug_Map) {
		MouseCursor->Capture_Mouse();
#else
	if (Win_WWMouseCursor && Win_MouseWasCaptured == true && !Unsorted::ArmageddonMode) {
		Win_WWMouseCursor->Capture_Mouse();
#endif
	}
#ifdef RA2_MODERN_BUILD
	RedrawWindow(MainWindow, NULL, NULL, RDW_INTERNALPAINT);
#else
	if (!WindowedMode) {
		if (AlternateSurface != NULL) {
			((DSurface *)AlternateSurface)->Restore_Check();
		}
		if (HiddenSurface != NULL) {
			((DSurface *)HiddenSurface)->Restore_Check();
		}
		if (CompositeSurface != NULL && ((DSurface *)CompositeSurface)->Restore_Check()) {
			if (!Unsorted::ScenarioStarted || Unsorted::CurrentFrame > 16) {
				CompositeSurface->Fill(0);
			}
		}
		if (TileSurface != NULL && ((DSurface *)TileSurface)->Restore_Check()) {
			if (!Unsorted::ScenarioStarted || Unsorted::CurrentFrame > 16) {
				TileSurface->Fill(0);
			}
		}
		if (SidebarSurface != NULL && ((DSurface *)SidebarSurface)->Restore_Check()) {
			Map.IsForceCompleteRedraw = true;
			if (!Unsorted::ScenarioStarted || Unsorted::CurrentFrame > 16) {
				SidebarSurface->Fill(0);
			}
		}
		if (VisibleSurface != NULL && ((DSurface *)VisibleSurface)->Restore_Check()) {
			if (!Unsorted::ScenarioStarted || Unsorted::CurrentFrame > 16) {
				VisibleSurface->Fill_Rect(VisibleRect, 0);
			}
		}
	}
#endif
	Map.Flag_To_Redraw(GS_REDRAW_ALL);
	InvalidateRect(MainWindow, 0, 0);
	Pause_Ingame_Movie(false);
	if (WS_Top_Window()) {
		SetActiveWindow(WS_Top_Window());
		SetFocus(WS_Top_Window());
	}
}

namespace Game { bool __fastcall IsMoviePlaying(void); void __fastcall BlitMovie(void); }
#ifndef WM_MOUSEWHEEL
#define WM_MOUSEWHEEL (WM_MOUSELAST+1)
#endif
#ifndef GET_WHEEL_DELTA_WPARAM
#define GET_WHEEL_DELTA_WPARAM(wParam) ((short)HIWORD(wParam))
#endif
bool _MouseWheel;
extern bool MainWindowMinimized;
#ifdef RA2_MODERN_BUILD
LRESULT IMEResult;
#else
int IMEResult;
#endif
wchar_t IMEResultString[256];
#ifndef RA2_MODERN_BUILD
extern WWMouseClass * Win_WWMouseCursor;
#endif

namespace OwnerDraw { int __fastcall ServiceIMEMessage(HWND window, UINT message, WPARAM wparam, LPARAM lparam); }

#ifdef RA2_MODERN_BUILD
namespace {
int WindowModeWidth;
int WindowModeHeight;
constexpr UINT RestoreMenuWindow = WM_APP + 379;
RECT BeforeMenu{}, WithMenu{};

RECT Window_Frame(HWND hwnd, int width, int height)
{
	RECT frame{0, 0, width, height};
	HMODULE user32 = GetModuleHandleA("user32.dll");
	auto dpi = reinterpret_cast<decltype(&GetDpiForWindow)>(GetProcAddress(user32, "GetDpiForWindow"));
	auto adjust = reinterpret_cast<decltype(&AdjustWindowRectExForDpi)>(GetProcAddress(user32, "AdjustWindowRectExForDpi"));
	DWORD style = GetWindowLongPtr(hwnd, GWL_STYLE);
	DWORD ex_style = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
	if (!dpi || !adjust || !adjust(&frame, style, FALSE, ex_style, dpi(hwnd))) {
		AdjustWindowRectEx(&frame, style, FALSE, ex_style);
	}
	return frame;
}

SIZE Menu_Frame(HWND window, SIZE menu)
{
	if (menu.cx <= 0 || menu.cy <= 0) return {};
	RECT frame = Window_Frame(window, menu.cx, menu.cy);
	SIZE size{frame.right - frame.left, frame.bottom - frame.top};
	MONITORINFO monitor{sizeof(monitor)};
	if (GetMonitorInfo(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) {
		size.cx = min(size.cx, monitor.rcWork.right - monitor.rcWork.left);
		size.cy = min(size.cy, monitor.rcWork.bottom - monitor.rcWork.top);
	}
	return size;
}
}

void Fit_Window_To_Menu(HWND dialog, RECT & area)
{
	if (!WindowedMode || !ModernPresenter::Is_Surface_Dialog(dialog)) return;
	RECT menu, outer;
	if (!GetWindowRect(dialog, &menu) || !GetWindowRect(MainWindow, &outer)) return;
	SIZE minimum = Menu_Frame(MainWindow, {menu.right - menu.left, menu.bottom - menu.top});
	LONG width = max(outer.right - outer.left, minimum.cx);
	LONG height = max(outer.bottom - outer.top, minimum.cy);
	if (!IsZoomed(MainWindow) && (width > outer.right - outer.left || height > outer.bottom - outer.top)) {
		if (IsRectEmpty(&WithMenu)) BeforeMenu = outer;
		MONITORINFO monitor{sizeof(monitor)};
		if (GetMonitorInfo(MonitorFromWindow(MainWindow, MONITOR_DEFAULTTONEAREST), &monitor)) {
			outer.left = max(monitor.rcWork.left, min(outer.left, monitor.rcWork.right - width));
			outer.top = max(monitor.rcWork.top, min(outer.top, monitor.rcWork.bottom - height));
		}
		if (SetWindowPos(MainWindow, nullptr, outer.left, outer.top, width, height, SWP_NOZORDER | SWP_NOACTIVATE)) {
			GetWindowRect(MainWindow, &WithMenu);
			GetClientRect(MainWindow, &area);
		}
	}
	area.right = min<LONG>(area.right, VideoModeWidth);
	area.bottom = min<LONG>(area.bottom, VideoModeHeight);
}

void Restore_Window_After_Menu(void)
{
	if (!IsRectEmpty(&WithMenu) && MainWindow) PostMessage(MainWindow, RestoreMenuWindow, 0, 0);
}

#endif
// FUNCTION: GAMEMD 0x007775C0
#ifdef RA2_MODERN_BUILD
LRESULT CALLBACK Windows_Procedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
#else
LRESULT CALLBACK Windows_Procedure(HWND hwnd, UINT message, UINT wParam, LONG lParam)
#endif
{
	if (PacketTransport) {
		if (message == (UINT) PacketTransport->Protocol_Event_Message(INVALID_SOCKET) || message == 0x475) {
#ifdef RA2_MODERN_BUILD
			if (MTSimHost::Is_Async_Ingress_Guarded()) {
				MTSimHost::Buffer_Async_Transport_Message(hwnd, message, wParam, lParam);
				return(0);
			}
#endif
			if (PacketTransport->Message_Handler(hwnd, message, wParam, lParam)) {
				return(DefWindowProc(hwnd, message, wParam, lParam));
			} else {
				return(0);
			}
		}
	}

#ifdef RA2_MODERN_BUILD
	static bool s_MainWindowHadActiveDialog = false;
	static HWND s_TrackingMouseLeaveWindow = nullptr;
	if (hwnd == MainWindow) {
		if (_dialog_count > 0) {
			s_MainWindowHadActiveDialog = true;
		} else if (message != WM_DESTROY
			&& message != WM_NCDESTROY
			&& message != WM_SETFOCUS
			&& message != WM_KILLFOCUS
			&& message != WM_ACTIVATE
			&& message != WM_ACTIVATEAPP
			&& message != WM_NCACTIVATE
			&& message != WM_ENABLE
			&& message != WM_PARENTNOTIFY
			&& message != WM_IME_SETCONTEXT
			&& message != WM_IME_NOTIFY) {
			s_MainWindowHadActiveDialog = false;
		}
	}
	LPARAM map_param = lParam;
	if (MouseCursor && (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP ||
		message == WM_RBUTTONDOWN || message == WM_RBUTTONUP)) {
		Point2D point = Mouse_Message_Point(hwnd, lParam, MouseCursor);
		map_param = MAKELPARAM(point.X, point.Y);
	}
	if (MTSimHost::Is_Async_Ingress_Guarded()) {
		MTSimHost::Buffer_Async_Window_Message(hwnd, message, wParam, map_param);
	} else {
		Map.Message_Handler(hwnd, message, wParam, map_param);
	}
#else
	Map.Message_Handler(hwnd, message, wParam, lParam);
#endif

	if (MainWindow) {
		GetMenu(MainWindow);
	}

	if (OwnerDraw::ServiceIMEMessage(hwnd, message, wParam, lParam)) {
		DebugString("Default\n");
		return(IMEResult);
	}

	switch (message) {
#ifdef RA2_MODERN_BUILD
		case RestoreMenuWindow: {
			if (hwnd != MainWindow || IsRectEmpty(&WithMenu) || ModernPresenter::Surface_Dialog_Size(hwnd).cx) return 0;
			RECT current, previous = BeforeMenu;
			bool restore = GetWindowRect(hwnd, &current) && EqualRect(&current, &WithMenu);
			SetRectEmpty(&WithMenu);
			if (restore) SetWindowPos(hwnd, nullptr, previous.left, previous.top, previous.right - previous.left,
				previous.bottom - previous.top, SWP_NOZORDER | SWP_NOACTIVATE);
			return 0;
		}

		case WM_GETMINMAXINFO:
			if (hwnd == MainWindow && WindowedMode) {
				SIZE size = Menu_Frame(hwnd, ModernPresenter::Surface_Dialog_Size(hwnd));
				if (size.cx) {
					DefWindowProc(hwnd, message, wParam, lParam);
					auto & minimum = reinterpret_cast<MINMAXINFO *>(lParam)->ptMinTrackSize;
					minimum.x = max(minimum.x, size.cx);
					minimum.y = max(minimum.y, size.cy);
					return 0;
				}
			}
			break;

		case WM_NCCALCSIZE:
			if (!WindowedMode && WindowModeWidth > 0 && WindowModeHeight > 0) {
				// Dialog HWNDs and the software surfaces share a pixel coordinate system.
				// Center the game client inside the monitor-sized borderless window.
				RECT & client = wParam ? reinterpret_cast<NCCALCSIZE_PARAMS *>(lParam)->rgrc[0] :
					*reinterpret_cast<RECT *>(lParam);
				LONG width = min<LONG>(client.right - client.left, WindowModeWidth);
				LONG height = min<LONG>(client.bottom - client.top, WindowModeHeight);
				client.left += (client.right - client.left - width) / 2;
				client.top += (client.bottom - client.top - height) / 2;
				client.right = client.left + width;
				client.bottom = client.top + height;
				return 0;
			}
			break;

		case WM_NCPAINT:
			if (!WindowedMode) {
				RECT outer, client;
				if (GetWindowRect(hwnd, &outer) && GetClientRect(hwnd, &client)) {
					MapWindowPoints(hwnd, NULL, reinterpret_cast<POINT *>(&client), 2);
					OffsetRect(&client, -outer.left, -outer.top);
					OffsetRect(&outer, -outer.left, -outer.top);
					HDC dc = GetWindowDC(hwnd);
					if (dc) {
						ExcludeClipRect(dc, client.left, client.top, client.right, client.bottom);
						FillRect(dc, &outer, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
						ReleaseDC(hwnd, dc);
					}
				}
				return 0;
			}
			break;

		case WM_NCHITTEST:
			if (!WindowedMode) {
				POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
				RECT client;
				if (ScreenToClient(hwnd, &pt) && GetClientRect(hwnd, &client))
					return PtInRect(&client, pt) ? HTCLIENT : HTBORDER;
			}
			break;
#endif
		case WM_SHOWWINDOW:
			return(0);

		case WM_PAINT:
#ifdef RA2_MODERN_BUILD
		{
			Notify_Main_Window_Cursor_Painted(hwnd);
			PAINTSTRUCT paint;
			BeginPaint(hwnd, &paint);
			ModernPresenter::Repaint();
			EndPaint(hwnd, &paint);
			return 0;
		}
#else
			if (SpecialDialog == 0) {
				if (GameInFocus == true || WindowedMode == true) {
					if (Win_WWMouseCursor != NULL && VisibleSurface != NULL && HiddenSurface != NULL && CompositeSurface != NULL) {
						if (Unsorted::ScenarioStarted == true) {
							Update_Visible_Surface(Win_WWMouseCursor->Is_Captured(), CompositeSurface);
							Map.Blit_Sidebar(true);
							ValidateRect(hwnd, NULL);
							break;
						} else if (Game::IsMoviePlaying()) {
							Game::BlitMovie();
							ValidateRect(hwnd, NULL);
							break;
						} else if (!Is_Web_Browser_Visible()) {
							Update_Visible_Surface(Win_WWMouseCursor->Is_Captured(), HiddenSurface);
						}
					}
				}
			}
			ValidateRect(hwnd, NULL);
			break;
#endif

		case WM_ERASEBKGND:
			return(1);

		case WM_CREATE:
			ToolTips = new CCToolTip(hwnd);
			break;

#ifdef RA2_MODERN_BUILD
		case WM_SETCURSOR:
			if (LOWORD(lParam) == HTCLIENT && reinterpret_cast<HWND>(wParam) == hwnd) {
				bool hide = MouseCursor && (MouseCursor->Is_Captured() || MouseCursor->Is_Hidden());
				SetCursor(hide ? NULL : LoadCursor(NULL, IDC_ARROW));
				return TRUE;
			}
			break;

		case WM_MOUSEMOVE:
		{
			if (s_TrackingMouseLeaveWindow != hwnd) {
				TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
				if (TrackMouseEvent(&track)) {
					s_TrackingMouseLeaveWindow = hwnd;
				}
			}
			Process_Mouse_Unthreaded(hwnd, lParam);
			break;
		}

		case WM_MOUSELEAVE:
			if (s_TrackingMouseLeaveWindow == hwnd) {
				s_TrackingMouseLeaveWindow = nullptr;
			}
			RedrawWindow(hwnd, NULL, NULL, RDW_INTERNALPAINT);
			return 0;

		case WM_ENTERSIZEMOVE:
			MTSimHost::Wait_Sim_Tick_Done_For_Modal_Loop();
			MTSimHost::Set_OS_Modal_Size_Move(true);
			break;

		case WM_EXITSIZEMOVE:
			MTSimHost::Set_OS_Modal_Size_Move(false);
			break;

		case WM_WINDOWPOSCHANGING:
		{
			WINDOWPOS & pos = *reinterpret_cast<WINDOWPOS *>(lParam);
			if (hwnd != MainWindow || (pos.flags & SWP_NOSIZE) || IsIconic(hwnd)) break;
			if (!WindowedMode && (pos.flags & SWP_NOMOVE)) {
				// A logical mode change must keep the borderless window covering its monitor.
				if (VideoModeWidth > 0 && VideoModeHeight > 0 &&
					(WindowModeWidth != VideoModeWidth || WindowModeHeight != VideoModeHeight)) {
					WindowModeWidth = VideoModeWidth;
					WindowModeHeight = VideoModeHeight;
					pos.flags |= SWP_FRAMECHANGED;
				}
				MONITORINFO monitor{sizeof(monitor)};
				if (GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
					pos.cx = monitor.rcMonitor.right - monitor.rcMonitor.left;
					pos.cy = monitor.rcMonitor.bottom - monitor.rcMonitor.top;
				}
			} else if (WindowedMode && VideoModeWidth > 0 && VideoModeHeight > 0 &&
				(WindowModeWidth != VideoModeWidth || WindowModeHeight != VideoModeHeight)) {
				WindowModeWidth = VideoModeWidth;
				WindowModeHeight = VideoModeHeight;
				RECT frame = Window_Frame(hwnd, WindowModeWidth, WindowModeHeight);
				pos.flags |= SWP_NOMOVE;
				pos.cx = frame.right - frame.left;
				pos.cy = frame.bottom - frame.top;
			}
			break;
		}

		case WM_DPICHANGED:
		case WM_DISPLAYCHANGE:
		{
			if (hwnd != MainWindow) break;
			RECT bounds;
			if (WindowedMode) {
				if (message != WM_DPICHANGED) break;
				bounds = *reinterpret_cast<RECT const *>(lParam);
			} else {
				HMONITOR target = message == WM_DPICHANGED
					? MonitorFromRect(reinterpret_cast<RECT const *>(lParam), MONITOR_DEFAULTTONEAREST)
					: MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
				MONITORINFO monitor{sizeof(monitor)};
				if (!GetMonitorInfo(target, &monitor)) break;
				bounds = monitor.rcMonitor;
			}
			SetWindowPos(hwnd, NULL, bounds.left, bounds.top, bounds.right - bounds.left,
				bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
			return 0;
		}

		case WM_SIZE:
			MainWindowMinimized = wParam == SIZE_MINIMIZED;
			if (hwnd == MainWindow && !MainWindowMinimized && LOWORD(lParam) && HIWORD(lParam)) {
				if (auto * mouse = dynamic_cast<WWMouseClass *>(MouseCursor)) mouse->Calc_Confining_Rect();
				RedrawWindow(hwnd, NULL, NULL, RDW_INTERNALPAINT);
			}
			break;

		case WM_SYSKEYDOWN:
			if (wParam == VK_F4 && (lParam & (1L << 29))) {
				return SendMessage(hwnd, WM_CLOSE, 0, 0);
			}
			break;

		case WM_CLOSE:
			if (MTSimHost::Request_Deferred_Close(hwnd)) {
				return 0;
			}
			ReadyToQuit = 1;
			MTSimHost::Shutdown();
			// WM_QUIT alone leaves the engine's nested menu and focus loops running.
			DestroyWindow(hwnd);
			exit(EXIT_SUCCESS); // Runs the registered Prog_End shutdown.

#endif
		case WM_MOVE:
#ifdef RA2_MODERN_BUILD
			if (auto * mouse = dynamic_cast<WWMouseClass *>(MouseCursor)) {
				mouse->Calc_Confining_Rect();
#else
			if (WindowedMode == true && Win_WWMouseCursor != NULL) {
				Win_WWMouseCursor->Calc_Confining_Rect();
#endif
			}
			break;

		case WM_DESTROY:
#ifdef RA2_MODERN_BUILD
		{
			if (s_TrackingMouseLeaveWindow == hwnd) {
				s_TrackingMouseLeaveWindow = nullptr;
			}
			Notify_Main_Window_Cursor_Painted(hwnd);
			MTSimHost::Set_OS_Modal_Size_Move(false);
			if (MTSimHost::Should_Defer_Window_Destroy()) {
				return(0);
			}
			int const prev_ready_to_quit = ReadyToQuit;
			bool const had_active_dialog = s_MainWindowHadActiveDialog || (_dialog_count > 0);
			s_MainWindowHadActiveDialog = false;
			MTSimHost::Shutdown();
			ModernPresenter::Shutdown();
			if (ToolTips != NULL) {
				delete ToolTips;
				ToolTips = NULL;
			}
			MainWindow = 0;
			GameActive = 0;
			ReadyToQuit = 2;
			MTSimHost::Notify_Terminal_Shutdown();
			if (prev_ready_to_quit == 0) {
				MTSimHost::Complete_Unexpected_Window_Destroy(had_active_dialog);
			}
			return(0);
		}
#else
			if (ToolTips != NULL) {
				delete ToolTips;
				ToolTips = NULL;
			}
			MainWindow = 0;
			switch (ReadyToQuit) {
				default:
				case 1:
					ReadyToQuit = 2;
					break;

				case 0:
					break;
			}
			return(0);
#endif

		case WM_SYSCOMMAND:
#ifdef RA2_MODERN_BUILD
			switch (wParam & 0xfff0) {
				case SC_MOVE:
				case SC_SIZE:
				case SC_KEYMENU:
					MTSimHost::Wait_Sim_Tick_Done_For_Modal_Loop();
					break;
				case SC_CLOSE:
					return DefWindowProc(hwnd, message, wParam, lParam);
#else
			switch (wParam) {
				case SC_CLOSE:
					return(0);
#endif

				case SC_MINIMIZE:
					MainWindowMinimized = true;
					break;

				case SC_RESTORE:
					MainWindowMinimized = false;
					break;

				case SC_SCREENSAVE:
					return(0);
			}
			break;

		case WM_ACTIVATEAPP:
			if (hwnd == MainWindow && GameInFocus != (wParam != 0)) {
				GameInFocus = (wParam != 0);
#ifdef RA2_MODERN_BUILD
				if (!GameInFocus && s_TrackingMouseLeaveWindow == hwnd) {
					s_TrackingMouseLeaveWindow = nullptr;
				}
				if (MTSimHost::Is_Async_Ingress_Guarded()) {
					MTSimHost::Defer_Focus_Change(GameInFocus);
					SurfacesRestored = true;
					return(0);
				}
#endif
				if (!GameInFocus) {
					Focus_Loss();
					DebugString("Focus lost\n");
				} else {
					Focus_Restore();
					DebugString("Focus gained\n");
				}
				SurfacesRestored = true;
			}
			return(0);

		case WM_RBUTTONUP:
#ifdef RA2_MODERN_BUILD
			if (!MTSimHost::Is_Async_Ingress_Guarded()) {
				Map.Set_Scroll_Coasting_Allowed(false);
			}
#else
			Map.Set_Scroll_Coasting_Allowed(false);
#endif
			break;

		case WM_MOVING:
			return(On_WM_MOVING(hwnd, wParam, lParam));

		case WM_MOUSEWHEEL:
#ifdef RA2_MODERN_BUILD
			if (MTSimHost::Is_Async_Ingress_Guarded()) {
				MTSimHost::Buffer_Async_Mouse_Wheel(GET_WHEEL_DELTA_WPARAM(wParam));
				break;
			}
			if (MTSimHost::Should_Block_Live_Mouse_Wheel()) {
				break;
			}
#endif
			if (!_MouseWheel) {
				_MouseWheel = true;
				if (GET_WHEEL_DELTA_WPARAM(wParam) < 0) {
					Execute_Command("SidebarDown");
				} else {
					Execute_Command("SidebarUp");
				}
				_MouseWheel = false;
			}
			break;
	}

#ifdef RA2_MODERN_BUILD
	if (Keyboard && (MTSimHost::Is_Async_Ingress_Guarded()
		? MTSimHost::Buffer_Async_Keyboard_Message(hwnd, message, wParam, lParam)
		: (Keyboard->Message_Handler(hwnd, message, wParam, lParam) != 0))) {
#else
	if (Keyboard->Message_Handler(hwnd, message, wParam, lParam)) {
#endif
		return(0);
	}

	if (message == WM_IME_CHAR) {
		int length = wcslen(IMEResultString);
#ifdef RA2_MODERN_BUILD
		if (length >= ARRAY_SIZE(IMEResultString) - 1) return 0;
#endif
		char mb[4];
#ifdef RA2_MODERN_BUILD
		wchar_t wc;
#else
		int wc;
#endif
		if (wParam & 0xFF00) {
			mb[0] = (char)(wParam >> 8);
			mb[1] = (char)wParam;
			mb[2] = 0;
		} else {
			mb[0] = (char)wParam;
			mb[1] = 0;
		}
		int converted = MultiByteToWideChar(0, 0, mb, strlen(mb), (LPWSTR)&wc, 1);
		IMEResultString[length] = (converted == 1) ? wc : 0;
		IMEResultString[length + 1] = 0;
		return(0);
	}

	return(DefWindowProc(hwnd, message, wParam, lParam));
}

// FUNCTION: GAMEMD 0x00777AB0
void Build_Info(void)
{
}

// FUNCTION: GAMEMD 0x00777AC0
void Build_Date_String(char * buffer, int buflen)
{
	SYSTEMTIME systime;

	if (FileTimeToSystemTime ((LPFILETIME)(&BuildDate[28]), &systime) ) {
		sprintf(buffer, "%02d/%02d/%04d - %02d:%02d:%02d", systime.wMonth, systime.wDay, systime.wYear, systime.wHour, systime.wMinute, systime.wSecond);
	}
}

// FUNCTION: GAMEMD 0x00777B30
char *Build_Number_String(char * buffer, int buflen)
{
	sprintf (buffer, "%d", *(unsigned int*)(&BuildNumber[28]));
	return(buffer);
}

// FUNCTION: GAMEMD 0x00777B50
int Channel_Version(void)
{
	return(*(int *)(&BuildNumber[28]));
}

// FUNCTION: GAMEMD 0x00777B60
char *Build_By_String(char * buffer, int buflen)
{
	strncpy(buffer, &BuildNumber[32], 32);
	return(buffer);
}

// FUNCTION: GAMEMD 0x00777B80
char *Build_By_Initials(char * buffer, int buflen)
{
	buffer[0] = BuildNumber[32];
	buffer[1] = 0;
	buffer[2] = 0;

	char *lastname = strchr(&BuildNumber[32], '_');
	if (lastname) {
		buffer[1] = lastname[1];
	}
	return(buffer);
}

// FUNCTION: GAMEMD 0x00777BB0
char *Build_Version_String(char * buffer, int buflen)
{
	char _buffer1[128];
	char _buffer2[128];

	sprintf(buffer, "%s-%s", Build_By_Initials(_buffer2, sizeof(_buffer2)), Build_Number_String(_buffer1, sizeof(_buffer1)));
	return(buffer);
}

HICON ProgramIcon;
HCURSOR ProgramCursor;
int ShowCommand;
wchar_t IMECompositionTerminator;
#ifndef RA2_MODERN_BUILD
void * __stdcall ImmGetContext_Thunk(HWND window);
void * __stdcall ImmAssociateContext_Thunk(HWND window, void * context);
int __stdcall ImmNotifyIME_Thunk(void * context, int action, int index, int value);
unsigned int __stdcall ImmGetCandidateListA_Thunk(void * context, unsigned int index, void * list, unsigned int length);
int __stdcall ImmGetCompositionStringA_Thunk(void * context, unsigned int type, void * buffer, unsigned int length);
#endif
extern "C" unsigned int __cdecl _mbsnccnt(const unsigned char * string, unsigned int count);

namespace OwnerDraw {
	wchar_t IMECompositionString[256];
	int IMECompositionStringLength;
	int IMECompositionCursorPos;
	int IMEComposing;
	void CancelIMEComposition(void);
	void UpdateIMECompositionString(void);
}

// FUNCTION: GAMEMD 0x00777C30
void Create_Main_Window(HINSTANCE instance, int command_show, int width, int height)
{
	InitCommonControls();

	ProgramIcon = LoadIcon(instance, MAKEINTRESOURCE(93));
	ProgramCursor = LoadCursor(ProgramInstance, MAKEINTRESOURCE(104));

	WNDCLASS wndclass;
	wndclass.style = CS_HREDRAW | CS_VREDRAW;
	wndclass.lpfnWndProc = Windows_Procedure;
	wndclass.cbClsExtra = 0;
	wndclass.cbWndExtra = 0;
	wndclass.hInstance = instance;
	wndclass.hIcon = ProgramIcon;
	wndclass.hCursor = ProgramCursor;
	wndclass.hbrBackground = NULL;
	wndclass.lpszMenuName = NULL;
	wndclass.lpszClassName = "Yuri's Revenge";

	RegisterClass(&wndclass);

#ifdef RA2_MODERN_BUILD
	POINT cursor{};
	GetCursorPos(&cursor);
	MONITORINFO monitor{sizeof(monitor)};
	if (!GetMonitorInfo(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &monitor)) {
		SetRect(&monitor.rcMonitor, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
		monitor.rcWork = monitor.rcMonitor;
	}
	RECT bounds = WindowedMode ? monitor.rcWork : monitor.rcMonitor;
	DWORD style = (WindowedMode ? WS_OVERLAPPEDWINDOW : WS_POPUP) | WS_CLIPCHILDREN;
	WindowModeWidth = width;
	WindowModeHeight = height;
	MainWindow = CreateWindowEx(0, wndclass.lpszClassName, "Yuri's Revenge", style, bounds.left,
		bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top, NULL, NULL, instance, NULL);
	if (!MainWindow) exit(EXIT_FAILURE);
	if (WindowedMode) {
		RECT frame = Window_Frame(MainWindow, width, height);
		int w = min<LONG>(bounds.right - bounds.left, frame.right - frame.left);
		int h = min<LONG>(bounds.bottom - bounds.top, frame.bottom - frame.top);
		SetWindowPos(MainWindow, NULL, bounds.left + (bounds.right - bounds.left - w) / 2,
			bounds.top + (bounds.bottom - bounds.top - h) / 2, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
	}
	Game::hIMC = ImmAssociateContext(MainWindow, NULL);
#else
	if (WindowedMode) {
		MainWindow = CreateWindowEx(0, "Yuri's Revenge", "Yuri's Revenge", WS_SYSMENU|WS_CAPTION|WS_MINIMIZEBOX|WS_CLIPCHILDREN, 0, 0, 0, 0, NULL, NULL, instance, NULL);

		RECT rect;
		SetRect(&rect, 0, 0, width, height);
		AdjustWindowRectEx(&rect, GetWindowLong(MainWindow, GWL_STYLE), GetMenu(MainWindow) != 0, GetWindowLong(MainWindow, GWL_EXSTYLE));
		MoveWindow(MainWindow, 0, 0, rect.right - rect.left, rect.bottom - rect.top, 1);
	} else {
		MainWindow = CreateWindowEx(WS_EX_TOPMOST, "Yuri's Revenge", "Yuri's Revenge", WS_POPUP|WS_CLIPCHILDREN, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, instance, NULL);
	}

	Game::hIMC = ImmGetContext_Thunk(MainWindow);
	ImmAssociateContext_Thunk(MainWindow, NULL);
#endif

	ShowWindow(MainWindow, SW_NORMAL);
	ShowCommand = command_show;
	UpdateWindow(MainWindow);
	SetFocus(MainWindow);

	RegisterHotKey(MainWindow, 1, MOD_ALT|MOD_CONTROL|MOD_SHIFT, 'M');

	SetCursor(LoadCursor(ProgramInstance, MAKEINTRESOURCE(104)));
}

// FUNCTION: GAMEMD 0x00777E00
void OwnerDraw::CancelIMEComposition(void)
{
	IMECompositionString[0] = 0;
	IMECompositionStringLength = 0;
	IMECompositionCursorPos = 0;
	IMEComposing = 0;
	IMEResultString[0] = 0;
	if (Game::hIMC) {
#ifdef RA2_MODERN_BUILD
		ImmNotifyIME(Game::hIMC, 0x15, 4, 0);
#else
		ImmNotifyIME_Thunk(Game::hIMC, 0x15, 4, 0);
#endif
	}
}

struct IMECandidateList {
	unsigned long Size;
	unsigned long Style;
	unsigned long Count;
	unsigned long Selection;
	unsigned long PageStart;
	unsigned long PageSize;
	unsigned long Offset[1];
};

#ifdef RA2_MODERN_BUILD
using CandidateQuery = decltype(&ImmGetCandidateListA);

void __fastcall Read_IME_Candidate_Text(void * context, unsigned int index, char * buffer, int length, CandidateQuery query)
{
	if (!buffer || length <= 0) return;
	char * end = static_cast<char *>(memchr(buffer, 0, length));
	if (!end) {
		buffer[length - 1] = 0;
		return;
	}
	size_t room = length - (end - buffer) - 1;
	if (!context || !room) return;
	DWORD size = query(static_cast<HIMC>(context), index, nullptr, 0);
	if (size < sizeof(IMECandidateList)) return;
	std::unique_ptr<unsigned char[]> data(new (std::nothrow) unsigned char[size]);
	if (!data) return;
	DWORD copied = query(static_cast<HIMC>(context), index, reinterpret_cast<CANDIDATELIST *>(data.get()), size);
	if (copied < sizeof(IMECandidateList) || copied > size) return;

	IMECandidateList header;
	memcpy(&header, data.get(), sizeof(header));
	constexpr size_t table = offsetof(IMECandidateList, Offset);
	if (header.Size < sizeof(header) || header.Size > copied || header.Selection >= header.Count ||
		header.Count > (header.Size - table) / sizeof(DWORD)) return;
	DWORD offset;
	memcpy(&offset, data.get() + table + header.Selection * sizeof(DWORD), sizeof(offset));
	if (offset < table + header.Count * sizeof(DWORD) || offset >= header.Size) return;
	char const * text = reinterpret_cast<char const *>(data.get() + offset);
	char const * terminator = static_cast<char const *>(memchr(text, 0, header.Size - offset));
	if (!terminator) return;
	size_t count = min<size_t>(room, terminator - text);
	memcpy(end, text, count);
	end[count] = 0;
}

#endif
// FUNCTION: GAMEMD 0x00777E40
void __fastcall IME_Get_Candidate_Text(void * context, unsigned int index, char * buffer, int length)
{
#ifdef RA2_MODERN_BUILD
	Read_IME_Candidate_Text(context, index, buffer, length, ImmGetCandidateListA);
#else
	if (context) {
		unsigned int size = ImmGetCandidateListA_Thunk(context, index, NULL, 0);
		if (size) {
			IMECandidateList * list = (IMECandidateList *)malloc(size);
			if (list) {
				if (list->Count && list->Selection < list->Count) {
					strncat(buffer, (char const *)list->Offset[list->Selection], length);
					buffer[length - 1] = 0;
				}
				free(list);
			}
		}
	}
#endif
}

// FUNCTION: GAMEMD 0x00777EA0
void OwnerDraw::UpdateIMECompositionString(void)
{
	IMECompositionString[0] = 0;
	IMECompositionStringLength = 0;
	IMECompositionCursorPos = 0;
	if (Game::hIMC) {
		char buffer[513];
#ifdef RA2_MODERN_BUILD
		int size = ImmGetCompositionStringA(Game::hIMC, 8, buffer, 512);
		if (size > 0 && size < sizeof(buffer)) {
			int wide = MultiByteToWideChar(CP_ACP, 0, buffer, size, IMECompositionString, ARRAY_SIZE(IMECompositionString) - 1);
			IMECompositionString[wide] = 0;
			IMECompositionTerminator = 0;
			IMECompositionStringLength = wide;
			int bytes = ImmGetCompositionStringA(Game::hIMC, 0x80, NULL, 0);
			if (wide && bytes > 0) {
				int cursor = MultiByteToWideChar(CP_ACP, 0, buffer, min(bytes, size), NULL, 0);
				IMECompositionCursorPos = min(cursor, wide);
			}
		}
#else
		int size = ImmGetCompositionStringA_Thunk(Game::hIMC, 8, buffer, 512);
		if (size > 0) {
			buffer[size] = 0;
			int wide = MultiByteToWideChar(0, 0, buffer, -1, IMECompositionString, 256);
			IMECompositionTerminator = 0;
			int length;
			if (wide < 0) {
				length = 0;
			} else {
				IMECompositionCursorPos = ImmGetCompositionStringA_Thunk(Game::hIMC, 0x80, NULL, 0) & 0xFFFF;
				length = wcslen(IMECompositionString);
			}
			int cursor = _mbsnccnt((unsigned char *)buffer, IMECompositionCursorPos);
			IMECompositionCursorPos = cursor;
			IMECompositionString[length] = 0;
			IMECompositionStringLength = length;
			if (cursor > length) {
				IMECompositionCursorPos = length;
			} else if (cursor < 0) {
				IMECompositionCursorPos = 0;
			}
		}
#endif
	}
}

// FUNCTION: GAMEMD 0x00777F90
void __fastcall IME_Send_Result(HWND window)
{
	if (Game::hIMC) {
		char buffer[513];
#ifdef RA2_MODERN_BUILD
		int size = ImmGetCompositionStringA(Game::hIMC, 0x800, buffer, 512);
#else
		int size = ImmGetCompositionStringA_Thunk(Game::hIMC, 0x800, buffer, 512);
#endif
		if (size > 0) {
			buffer[size] = 0;
			wchar_t wide[257];
			int count = MultiByteToWideChar(0, 0, buffer, strlen(buffer), wide, 256);
			if (count < 0) {
				count = 0;
			}
			wide[count] = 0;
			for (int i = 0; i < count; i++) {
				SendMessage(window, 0x4D9, wide[i], wide[i]);
			}
		}
	}
}

// FUNCTION: GAMEMD 0x00778030
int __fastcall OwnerDraw::ServiceIMEMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message) {
		case 0x10F:
			UpdateIMECompositionString();
			IMEResult = DefWindowProc(hwnd, 0x10F, wParam, lParam);
			return(1);

		case 0x10E:
			UpdateIMECompositionString();
			IMEComposing = 0;
			IMEResult = DefWindowProc(hwnd, 0x10E, wParam, lParam);
			return(1);

		case 0x10D:
			UpdateIMECompositionString();
			IMEResultString[0] = 0;
			IMEComposing = 1;
			IMEResult = DefWindowProc(hwnd, 0x10D, wParam, lParam);
			return(1);

		case 0x281:
			IMEResult = DefWindowProc(hwnd, 0x281, wParam, lParam);
			return(1);

		case 0x282:
		case 0x285:
		case 0x290:
		case 0x291:
			IMEResult = DefWindowProc(hwnd, message, wParam, lParam);
			return(1);
	}
	return(0);
}

extern int WideScreenThreshold;
#ifndef RA2_MODERN_BUILD
extern bool __fastcall Fill_Surface_Rect(Surface * surface, Rect const & rect, int color);
#endif
extern Rect __fastcall Get_Title_Screen_Area(void);
#ifndef RA2_MODERN_BUILD
int __stdcall ImmSetOpenStatus_Thunk(void * context, int enable);
#endif

namespace OwnerDraw {
#ifdef RA2_MODERN_BUILD
	LRESULT GetIMEResult(void);
#else
	int GetIMEResult(void);
#endif
#ifdef RA2_MODERN_BUILD
	wchar_t ConvertIMECharToWide(WPARAM wparam, LPARAM lparam);
#else
	wchar_t ConvertIMECharToWide(unsigned int wparam, long lparam);
#endif
}

// FUNCTION: GAMEMD 0x00778120
#ifdef RA2_MODERN_BUILD
LRESULT OwnerDraw::GetIMEResult(void)
#else
int OwnerDraw::GetIMEResult(void)
#endif
{
	return(IMEResult);
}

// FUNCTION: GAMEMD 0x00778130
void IME_Close(void)
{
	if (Game::hIMC) {
#ifdef RA2_MODERN_BUILD
		ImmSetOpenStatus(Game::hIMC, 0);
#else
		ImmSetOpenStatus_Thunk(Game::hIMC, 0);
#endif
	}
}

// FUNCTION: GAMEMD 0x00778150
void IME_Close_Alt(void)
{
	if (Game::hIMC) {
#ifdef RA2_MODERN_BUILD
		ImmSetOpenStatus(Game::hIMC, 1);
#else
		ImmSetOpenStatus_Thunk(Game::hIMC, 1);
#endif
	}
}

// FUNCTION: GAMEMD 0x00778170
void On_Message_Edit_Removed(void)
{
}

// FUNCTION: GAMEMD 0x00778180
void Associate_Main_Window_IME_Context(void)
{
	if (Game::hIMC) {
#ifdef RA2_MODERN_BUILD
		ImmAssociateContext(MainWindow, Game::hIMC);
#else
		ImmAssociateContext_Thunk(MainWindow, Game::hIMC);
#endif
	}
}

// FUNCTION: GAMEMD 0x007781A0
void Disassociate_Main_Window_IME_Context(void)
{
#ifdef RA2_MODERN_BUILD
	ImmAssociateContext(MainWindow, NULL);
#else
	ImmAssociateContext_Thunk(MainWindow, NULL);
#endif
}

// FUNCTION: GAMEMD 0x007781B0
#ifdef RA2_MODERN_BUILD
wchar_t OwnerDraw::ConvertIMECharToWide(WPARAM wparam, LPARAM lparam)
#else
wchar_t OwnerDraw::ConvertIMECharToWide(unsigned int wparam, long lparam)
#endif
{
	char mb[4];
#ifdef RA2_MODERN_BUILD
	wchar_t wc;
#else
	int wc;
#endif
	if (wparam & 0xFF00) {
		mb[0] = (char)(wparam >> 8);
		mb[1] = (char)wparam;
		mb[2] = 0;
	} else {
		mb[0] = (char)wparam;
		mb[1] = 0;
	}
	int converted = MultiByteToWideChar(0, 0, mb, strlen(mb), (LPWSTR)&wc, 1);
	return (converted == 1) ? wc : 0;
}

// FUNCTION: GAMEMD 0x00778210
void __fastcall Load_Title_Screen(char const * name, Surface * surface, PaletteClass * palette)
{
	CCFileClass file(name);
	Surface * load_buffer = Read_PCX_File(file, palette);

	if (load_buffer) {
		int surface_width = surface->Get_Width();
		int surface_height = surface->Get_Height();
		Rect screen(0, 0, surface_width, surface_height);
		BSurface * black = new BSurface(surface_width, surface_height, 2);
#ifdef RA2_MODERN_BUILD
		Fill_Surface_Rect(black, &screen, false);
#else
		Fill_Surface_Rect(black, screen, 0);
#endif
		surface->Blit_From(*black, false, true);
		delete black;

		int x = 0;
		int y = 0;
		int width = load_buffer->Get_Width();
		int height = load_buffer->Get_Height();
		if (surface->Get_Width() > WideScreenThreshold) {
			Rect area = Get_Title_Screen_Area();
			x = (area.Width - width) / 2;
			y = (area.Height - height) / 2;
		}
		if (palette && load_buffer->Bytes_Per_Pixel() == 1) {
			ConvertClass * drawer = new ConvertClass(*palette, *palette, *surface);
			Blit_Block(*surface, *drawer, *load_buffer, load_buffer->Get_Rect(), Point2D(x, y), surface->Get_Rect());
			delete drawer;
		} else {
			surface->Blit_From(surface->Get_Rect(), Rect(x, y, load_buffer->Get_Width(), load_buffer->Get_Height()), *load_buffer, load_buffer->Get_Rect(), load_buffer->Get_Rect());
		}
		delete load_buffer;
	}
}

// SYNTHETIC: GAMEMD 0x007784A0
// ??_GCCToolTip@@UAEPAXI@Z

ThemeType WinStub_OldTheme = THEME_NONE;

// Unreferenced initialized storage at 0x00849E68.
int WinStub_InitialValue = 1;

// Unidentified zero-initialized storage bounded by the neighboring retail symbols.
static unsigned char StorageAfterIMEResultString[4] = {0};
static unsigned char StorageAfterUnusedWindow[4] = {0};
