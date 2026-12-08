// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#ifdef RA2_MODERN_BUILD
#include "globals.h"
#include "lightstorm.h"
#include "mt_async_sim.h"
#include "wwmous.h"
#endif
#include "keyboard.h"
#include "_xmouse.h"
#include "msgloop.h"
#include "session.h"
#include <cmath>
#include "geometry.h"
#define	ARRAY_SIZE(x)		int(sizeof(x)/sizeof(x[0]))


// SYNTHETIC: GAMEMD 0x0054EC40 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x0054EC60 SYMBOL
// _$E30
// SYNTHETIC: GAMEMD 0x0054EC90 SYMBOL
// _$E33
// SYNTHETIC: GAMEMD 0x0054ECB0 SYMBOL
// _$E36
// SYNTHETIC: GAMEMD 0x0054ECD0 SYMBOL
// _$E39
// SYNTHETIC: GAMEMD 0x0054ECF0 SYMBOL
// _$E42
// SYNTHETIC: GAMEMD 0x0054ED10 SYMBOL
// _$E45
// SYNTHETIC: GAMEMD 0x0054ED30 SYMBOL
// _$E48
// SYNTHETIC: GAMEMD 0x0054ED70 SYMBOL
// _$E51
// SYNTHETIC: GAMEMD 0x0054EDA0 SYMBOL
// _$E54
// SYNTHETIC: GAMEMD 0x0054EDD0 SYMBOL
// _$E57
// SYNTHETIC: GAMEMD 0x0054EE00 SYMBOL
// _$E60
// SYNTHETIC: GAMEMD 0x0054EE10 SYMBOL
// _$E63
// SYNTHETIC: GAMEMD 0x0054EE30 SYMBOL
// _$E66

#ifndef RA2_MODERN_BUILD
extern bool UserInputLocked;
#endif
struct ChronoScreenEffect { static bool Active(void); };
void __fastcall Set_Key_State(int key, bool release);
short __fastcall Get_Recorded_Key_State(int vk);

// FUNCTION: GAMEMD 0x0054EE50
void WWKeyboardClass::Noop(void) const
{
}

// FUNCTION: GAMEMD 0x0054EE60
WWKeyboardClass::WWKeyboardClass(void) :
	MouseQX(0),
	MouseQY(0),
	MousePos(0,0),
	Head(0),
	Tail(0)
{
	memset(KeyState, '\0', sizeof(KeyState));
}

// FUNCTION: GAMEMD 0x0054EE90
unsigned short WWKeyboardClass::Buff_Get(void)
{
	while (!Check()) {}

	unsigned short temp = Fetch_Element();
	if (Is_Mouse_Key(temp)) {
		MouseQX = Fetch_Element();
		MouseQY = Fetch_Element();
		MousePos = Point2D(MouseQX, MouseQY);
	} else if (Is_Wheel_Key(temp)) {
		MouseWheel = Fetch_Element();
	}
	return(temp);
}

// FUNCTION: GAMEMD 0x0054EFC0
bool WWKeyboardClass::Is_Mouse_Key(unsigned short key)
{
	key &= 0xFF;
	return(key == VK_LBUTTON || key == VK_MBUTTON || key == VK_RBUTTON);
}

// FUNCTION: GAMEMD 0x0054EFF0
bool WWKeyboardClass::Is_Wheel_Key(unsigned short key)
{
	key &= 0xFF;
	return(key == 0xA);
}

// FUNCTION: GAMEMD 0x0054F000
unsigned short WWKeyboardClass::Check(void) const
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Should_Inject_Checkpoint_Close_Breakout()) {
		return(static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT));
	}
#endif
	((WWKeyboardClass *)this)->Fill_Buffer_From_System();
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Should_Inject_Checkpoint_Close_Breakout()) {
		return(static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT));
	}
	if (MTSimHost::Should_Suppress_Checkpoint_User_Breakout()) {
		while (!Is_Buffer_Empty() && (Peek_Element() & 0xFF) == VK_ESCAPE) {
			((WWKeyboardClass *)this)->Fetch_Element();
		}
	}
#endif
	if (Is_Buffer_Empty()) return(false);
	return(Peek_Element());
}

// FUNCTION: GAMEMD 0x0054F050
unsigned short WWKeyboardClass::Get(void)
{
#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Should_Inject_Checkpoint_Close_Breakout()) {
		return(static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT));
	}
	while (!Check()) {
		if (MTSimHost::Should_Inject_Checkpoint_Close_Breakout()) {
			return(static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT));
		}
	}
	if (MTSimHost::Should_Inject_Checkpoint_Close_Breakout()) {
		return(static_cast<unsigned short>(VK_ESCAPE | WWKEY_RLS_BIT));
	}
#else
	while (!Check()) {}
#endif
	return(Buff_Get());
}

// FUNCTION: GAMEMD 0x0054F1C0
bool WWKeyboardClass::Put(unsigned short key)
{
	if (!Is_Buffer_Full()) {
		Put_Element(key);
		return(true);
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0054F200
bool WWKeyboardClass::Put_Key_Message(unsigned short vk_key, bool release)
{
#ifdef RA2_MODERN_BUILD
	if (!Is_Chrono_Screen_Effect_Active()) {
		if (!IgnoreInput || vk_key == VK_ESCAPE) {
#else
	if (!ChronoScreenEffect::Active()) {
		if (!UserInputLocked || vk_key == VK_ESCAPE) {
#endif
			Set_Key_State(vk_key, release);

			if (!Is_Mouse_Key(vk_key) && !Is_Wheel_Key(vk_key)) {
#ifdef RA2_MODERN_BUILD
				std::uint8_t replay_mods = 0;
				bool const use_override = MTSimHost::Get_Replay_Modifier_Override(replay_mods);
				bool const shift_down = use_override
					? ((replay_mods & ASYNC_MOD_SHIFT) != 0)
					: ((Get_Recorded_Key_State(VK_SHIFT) & 0x8000) != 0);
				bool const ctrl_down = use_override
					? ((replay_mods & ASYNC_MOD_CTRL) != 0)
					: ((Get_Recorded_Key_State(VK_CONTROL) & 0x8000) != 0);
				bool const alt_down = use_override
					? ((replay_mods & ASYNC_MOD_ALT) != 0)
					: ((Get_Recorded_Key_State(VK_MENU) & 0x8000) != 0);
				if (shift_down) {
					vk_key |= WWKEY_SHIFT_BIT;
				}
				if (ctrl_down) {
					vk_key |= WWKEY_CTRL_BIT;
				}
				if (alt_down) {
					if (vk_key == VK_TAB) {
						return(true);
					}
					vk_key |= WWKEY_ALT_BIT;
				}
#else
				if (Get_Recorded_Key_State(VK_SHIFT) & 0x8000) {
					vk_key |= WWKEY_SHIFT_BIT;
				}
				if (Get_Recorded_Key_State(VK_CONTROL) & 0x8000) {
					vk_key |= WWKEY_CTRL_BIT;
				}
				if (Get_Recorded_Key_State(VK_MENU) & 0x8000) {
					if (vk_key == VK_TAB) {
						return(true);
					}
					vk_key |= WWKEY_ALT_BIT;
				}
#endif
			}

			if (release) {
				vk_key |= WWKEY_RLS_BIT;
			}
			return(Put(vk_key));
		}
	}
	return(true);
}

// FUNCTION: GAMEMD 0x0054F2F0
bool WWKeyboardClass::Put_Mouse_Message(unsigned short vk_key, int x, int y, bool release)
{
#ifdef RA2_MODERN_BUILD
	if (IgnoreInput) {
#else
	if (UserInputLocked) {
#endif
		return(true);
	}
	if (Available_Buffer_Room() >= 3 && Is_Mouse_Key(vk_key)) {
		Put_Key_Message(vk_key, release);
		Put((unsigned short)x);
		Put((unsigned short)y);
		return(true);
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0054F3D0
bool WWKeyboardClass::Put_Wheel_Message(int delta)
{
#ifdef RA2_MODERN_BUILD
	if (IgnoreInput) {
#else
	if (UserInputLocked) {
#endif
		return(true);
	}
	if (Available_Buffer_Room() >= 2) {
		Put_Key_Message(0xA, false);
		Put(delta & 0xFF);
		return(true);
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0054F450
char WWKeyboardClass::To_ASCII(unsigned short key)
{
	if (key & WWKEY_RLS_BIT) {
		return('\0');
	}
	if ((key & 0xFF) == VK_HOME) {
		return('\b');
	}
	if ((key & 0xFF) == VK_END) {
		return('\\');
	}

	if (key & WWKEY_SHIFT_BIT) {
		KeyState[VK_SHIFT] = 0x80;
	}
	if (key & WWKEY_CTRL_BIT) {
		KeyState[VK_CONTROL] = 0x80;
	}
	if (key & WWKEY_ALT_BIT) {
		KeyState[VK_MENU] = 0x80;
	}

	char buffer[10];
	int result;
	int scancode;

	scancode = MapVirtualKey(key, 0);
	result = ToAscii((UINT)key, (UINT)scancode, (PBYTE)KeyState, (LPWORD)buffer, (UINT)0);

	if (key & WWKEY_SHIFT_BIT) {
		KeyState[VK_SHIFT] = 0;
	}
	if (key & WWKEY_CTRL_BIT) {
		KeyState[VK_CONTROL] = 0;
	}
	if (key & WWKEY_ALT_BIT) {
		KeyState[VK_MENU] = 0;
	}

	if (result != 1) {
		return('\0');
	}
	return(buffer[0]);
}

// FUNCTION: GAMEMD 0x0054F530
char WWKeyboardClass::Get_Text_Input_Character(unsigned short key)
{
	if (key & WWKEY_RLS_BIT) {
		return('\0');
	}
	int k = key & 0xFF;
	switch ((unsigned short)k) {
		case VK_HOME:
			return('\b');
		case VK_END:
			return('\\');
		case 0xA: {
			char c = (char)MouseWheel;
			if (c == 0xD) {
				c = 0;
			}
			MouseWheel = 0;
			return(c);
		}
		case VK_BACK:
		case VK_RETURN:
		case VK_ESCAPE:
			return((char)k);
	}
	return('\0');
}

short __fastcall Get_Recorded_Async_Key_State(int key);

// FUNCTION: GAMEMD 0x0054F5C0
bool WWKeyboardClass::Down(unsigned short key)
{
	key &= 0xFF;

	if ((key == VK_LBUTTON || key == VK_RBUTTON) && GetSystemMetrics(SM_SWAPBUTTON) == TRUE) {
		key = (key != VK_LBUTTON) ? VK_LBUTTON : VK_RBUTTON;
	}

#ifdef RA2_MODERN_BUILD
	std::uint8_t replay_mods = 0;
	if (MTSimHost::Get_Replay_Modifier_Override(replay_mods)) {
		if (key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT) {
			return((replay_mods & ASYNC_MOD_SHIFT) != 0);
		}
		if (key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL) {
			return((replay_mods & ASYNC_MOD_CTRL) != 0);
		}
		if (key == VK_MENU || key == VK_LMENU || key == VK_RMENU) {
			return((replay_mods & ASYNC_MOD_ALT) != 0);
		}
	}
#endif
	return(Get_Recorded_Async_Key_State(key) != 0);
}

// FUNCTION: GAMEMD 0x0054F610
unsigned short WWKeyboardClass::Fetch_Element(void)
{
	unsigned short val = 0;
	if (Head != Tail) {
		val = Buffer[Head];
		Head = (Head + 1) % ARRAY_SIZE(Buffer);
	}
	return(val);
}

// FUNCTION: GAMEMD 0x0054F650
unsigned short WWKeyboardClass::Peek_Element(void) const
{
	if (!Is_Buffer_Empty()) {
		return(Buffer[Head]);
	}
	return(0);
}

// FUNCTION: GAMEMD 0x0054F670
bool WWKeyboardClass::Put_Element(unsigned short val)
{
	if (!Is_Buffer_Full()) {
		int temp = (Tail+1) % ARRAY_SIZE(Buffer);
		Buffer[Tail] = val;
		Tail = temp;
		return(true);
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0054F6B0
bool WWKeyboardClass::Is_Buffer_Full(void) const
{
	if ((Tail + 1) % ARRAY_SIZE(Buffer) == Head) {
		return(true);
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0054F6D0
bool WWKeyboardClass::Is_Buffer_Empty(void) const
{
	if (Head == Tail) {
		return(true);
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0054F6F0
void WWKeyboardClass::Fill_Buffer_From_System(void)
{
	if (!Is_Buffer_Full()) {
		Windows_Message_Handler();
	}
}

// FUNCTION: GAMEMD 0x0054F720
void WWKeyboardClass::Clear(void)
{
	Fill_Buffer_From_System();
	Head = Tail;
#ifdef RA2_MODERN_BUILD
	MTSimHost::Purge_Queued_Keyboard_Input_On_Main_Thread();
#endif
	Fill_Buffer_From_System();
	Head = Tail;
#ifdef RA2_MODERN_BUILD
	MTSimHost::Purge_Queued_Keyboard_Input_On_Main_Thread();
#endif
}

// FUNCTION: GAMEMD 0x0054F790
#ifdef RA2_MODERN_BUILD
int WWKeyboardClass::Message_Handler(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
#else
int WWKeyboardClass::Message_Handler(HWND window, UINT message, UINT wParam, LONG lParam)
#endif
{
	bool processed = false;

#ifdef RA2_MODERN_BUILD
	Point2D point(0, 0);
	if (message >= WM_LBUTTONDOWN && message <= WM_MBUTTONDBLCLK) {
		point = Mouse_Message_Point(window, lParam, MouseCursor);
	}
	int x = point.X;
	int y = point.Y;
#else
	POINT point;
	point.x = LOWORD(lParam);
	point.y = HIWORD(lParam);
	ClientToScreen(window, &point);
	LONG x = point.x;
	LONG y = point.y;
	if (MouseCursor != NULL) MouseCursor->Convert_Coordinate((int &)x, (int &)y);
#endif

	switch (message) {
		case WM_SYSKEYDOWN:
		case WM_KEYDOWN:
			if (wParam == VK_SCROLL) {
			} else if (!(lParam & (1 << 30))) {
				Put_Key_Message((unsigned short)wParam);
			}
			processed = true;
			break;

		case WM_SYSKEYUP:
		case WM_KEYUP:
			Put_Key_Message((unsigned short)wParam, true);
			processed = true;
			break;

		case WM_LBUTTONUP:
			Put_Mouse_Message(VK_LBUTTON, x, y, true);
			processed = true;
			break;

		case WM_LBUTTONDOWN:
			Put_Mouse_Message(VK_LBUTTON, x, y);
			processed = true;
			break;

		case WM_LBUTTONDBLCLK:
			Put_Mouse_Message(VK_LBUTTON, x, y);
			Put_Mouse_Message(VK_LBUTTON, x, y, true);
			processed = true;
			break;

		case WM_MBUTTONDOWN:
			Put_Mouse_Message(VK_MBUTTON, x, y);
			processed = true;
			break;

		case WM_MBUTTONUP:
			Put_Mouse_Message(VK_MBUTTON, x, y, true);
			processed = true;
			break;

		case WM_MBUTTONDBLCLK:
			Put_Mouse_Message(VK_MBUTTON, x, y);
			Put_Mouse_Message(VK_MBUTTON, x, y, true);
			processed = true;
			break;

		case WM_CHAR:
			if (Session.Messages.Is_Edit()) {
				Put_Wheel_Message(wParam);
			}
			processed = true;
			break;

		case WM_RBUTTONDOWN:
			Put_Mouse_Message(VK_RBUTTON, x, y);
			processed = true;
			break;

		case WM_RBUTTONUP:
			Put_Mouse_Message(VK_RBUTTON, x, y, true);
			processed = true;
			break;

		case WM_RBUTTONDBLCLK:
			Put_Mouse_Message(VK_RBUTTON, x, y);
			Put_Mouse_Message(VK_RBUTTON, x, y, true);
			processed = true;
			break;

		default:
			break;
	}

	if (processed) {
#ifdef RA2_MODERN_BUILD
		if (!MTSimHost::Is_Replaying_Barrier_Input()) {
			DefWindowProc(window, message, wParam, lParam);
		}
#else
		DefWindowProc(window, message, wParam, lParam);
#endif
		return(true);
	}
	return(false);
}

// FUNCTION: GAMEMD 0x0054FB90
int WWKeyboardClass::Available_Buffer_Room(void) const
{
	return(ARRAY_SIZE(Buffer) - abs(Tail - Head));
}

KeyboardClass * Keyboard;
