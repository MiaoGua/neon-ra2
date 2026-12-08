// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"

#include "wwmous.h"

#include "bsurface.h"
#include "convert.h"
#include "draw.h"
#include "globals.h"
#include "goptions.h"
#include "dsurface.h"
#include "surface.h"
#include "win.h"
#ifdef RA2_MODERN_BUILD
#include "_convert.h"
#include "blitblit.h"
#include "mt_async_sim.h"
#include "present_dxgi.h"
#include "rlerle.h"
#endif

// SYNTHETIC: GAMEMD 0x007B84B0 SYMBOL
// _$E2

void __cdecl DebugString(char const * format, ...);

// The final Running dword ends immediately before the mouse thread handle.
#pragma pack(push, 4)
struct MouseThreadInfo {
	volatile int Stop;
	volatile int Count;
	volatile int Done;
	int Pad;
	volatile __int64 Delay;
	volatile int Running;

	void Reset(void)
	{
		Stop = 0;
		Done = 0;
		Running = 0;
		Delay = 0x10;
		Count = 0;
	}
};
#pragma pack(pop)

MouseThreadInfo Mouse_ThreadState;
WWMouseClass * _Mouse;
HANDLE MouseMutex;
int MouseThreadActive;
HANDLE MouseThread;
DWORD Mouse_ThreadId;
#include "_surface.h"
#include "_rect.h"
#ifdef RA2_MODERN_BUILD

int __fastcall Get_Message_Recording_Mode(void);
namespace {
bool Pointer_In_Client(HWND window)
{
	POINT pt;
	RECT client;
	return GetCursorPos(&pt) && WindowFromPoint(pt) == window && ScreenToClient(window, &pt)
		&& GetClientRect(window, &client) && PtInRect(&client, pt);
}

void Composite_Mouse(std::uint32_t *frame, int width, int height)
{
	WWMouseClass *mouse = _Mouse;
	if (!mouse || !GameInFocus || !mouse->Is_Captured() || mouse->Is_Hidden() || !mouse->Image || !MouseDrawer) return;
	if (mouse->hWnd && !Get_Message_Recording_Mode() && !Pointer_In_Client(mouse->hWnd)) return;
	SHPStruct *image = mouse->Image;
	int index = mouse->ImageFrameIndex;
	auto pixels = image->GetPixels(index);
	if (!pixels) return;
	Rect bounds = image->GetFrameBounds(index);
	bounds.X += mouse->MouseX - mouse->MouseXHot;
	bounds.Y += mouse->MouseY - mouse->MouseYHot;
	Rect clip = Intersect(bounds, Rect(0, 0, width, height));
	if (!clip.Is_Valid()) return;

	std::uint32_t palette[256];
	for (int i = 0; i < 256; ++i) {
		palette[i] = ModernPresenter::Expand_RGB565(static_cast<unsigned short>(MouseDrawer->Convert_Pixel(i)));
	}
	int const left = clip.X - bounds.X;
	int const top = clip.Y - bounds.Y;
	auto dest = frame + clip.Y * width + clip.X;
	if (image->HasCompression(index)) {
		RLEBlitTransXlat<std::uint32_t> blitter(palette);
		for (int row = 0; row < top + clip.Height; ++row) {
			unsigned short length;
			memcpy(&length, pixels, sizeof(length));
			if (length < sizeof(length)) return;
			if (row >= top) {
				blitter.Blit(dest, pixels + sizeof(length), clip.Width, left);
				dest += width;
			}
			pixels += length;
		}
	} else {
		BlitTransXlat<std::uint32_t> blitter(palette);
		pixels += top * bounds.Width + left;
		for (int row = 0; row < clip.Height; ++row) {
			blitter.BlitForward(dest, pixels, clip.Width);
			dest += width;
			pixels += bounds.Width;
		}
	}
}

HWND s_MainWindowCursorPaintHwnd = nullptr;
bool s_MainWindowCursorPaintPending = false;

void Request_Cursor_Repaint(HWND window)
{
	if (!window || MTSimHost::Handles_Live_Cursor_Present()) {
		return;
	}
	if (window == MainWindow && IsWindowVisible(window) && !IsIconic(window)) {
		if (s_MainWindowCursorPaintHwnd != window) {
			s_MainWindowCursorPaintHwnd = window;
			s_MainWindowCursorPaintPending = false;
		}
		if (s_MainWindowCursorPaintPending) {
			return;
		}
		s_MainWindowCursorPaintPending = true;
	}
	RedrawWindow(window, NULL, NULL, RDW_INTERNALPAINT);
}

void Refresh_Mouse(WWMouseClass const &mouse)
{
	if (!mouse.hWnd) return;
	if (Pointer_In_Client(mouse.hWnd)) {
		SetCursor(mouse.Is_Captured() || mouse.Is_Hidden() ? NULL : LoadCursor(NULL, IDC_ARROW));
	}
	Request_Cursor_Repaint(mouse.hWnd);
}
}

void __cdecl Notify_Main_Window_Cursor_Painted(HWND window)
{
	if (!window || window == s_MainWindowCursorPaintHwnd) {
		s_MainWindowCursorPaintPending = false;
	}
}

// All mouse state and presentation belong to the window thread.
static inline void Block_Mouse(void) {}
static inline void Unblock_Mouse(void) {}

void __cdecl Start_Mouse_Thread(void)
{
	Mouse_ThreadId = GetCurrentThreadId();
}

void __cdecl Process_Mouse_Unthreaded(void)
{
	if (GetCurrentThreadId() == Mouse_ThreadId && _Mouse) _Mouse->Process_Mouse();
}

Point2D Mouse_Message_Point(HWND window, LPARAM position, Mouse const *cursor)
{
	POINT pt{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
	if (cursor && ClientToScreen(window, &pt)) {
		Point2D point(pt.x, pt.y);
		cursor->Convert_Coordinate(point.X, point.Y);
		return point;
	}
	return Point2D(pt.x, pt.y);
}

void __cdecl Process_Mouse_Unthreaded(HWND window, LPARAM position)
{
	if (GetCurrentThreadId() != Mouse_ThreadId || !_Mouse || !_Mouse->Surface) return;
	if (!Get_Message_Recording_Mode()) {
		Point2D point = Mouse_Message_Point(window, position, _Mouse);
		_Mouse->Set_Mouse_Point(point.X, point.Y);
	}
	_Mouse->Update_Mouse_Position(_Mouse->Get_Mouse_X(), _Mouse->Get_Mouse_Y(), false);
}

void __cdecl Stop_Mouse_Thread(void)
{
	ModernPresenter::Set_Cursor_Hook(nullptr);
}
#else
extern ConvertClass * FileSystem_MOUSE_PAL;

#line 1274 "D:\\ra2mdpost\\wwmous.cpp"
static inline void Block_Mouse(void)
{
	if (WaitForSingleObject(MouseMutex, 10000) == WAIT_TIMEOUT) {
		DebugString("Warning: Probable deadlock occurred on MouseMutex. %s, line %d\n", __FILE__, __LINE__);
	}
}

static inline void Hide_System_Cursor(void)
{
	::ShowCursor(FALSE);
}

static inline void Unblock_Mouse(void)
{
	ReleaseMutex(MouseMutex);
}

// FUNCTION: GAMEMD 0x007B84D0
void __cdecl Process_Mouse_Unthreaded(void)
{
	if (MouseThreadActive == 0 && _Mouse != 0) {
		_Mouse->Process_Mouse();
	}
}


DWORD WINAPI Mouse_Thread(void * param);

// FUNCTION: GAMEMD 0x007B84F0
void __cdecl Start_Mouse_Thread(void)
{
	char message[1024];
	if (MouseMutex == 0) {
		MouseMutex = CreateMutexA(0, 0, 0);
	}
	if (MouseThreadActive == 0 && MouseMutex != 0) {
		Mouse_ThreadState.Reset();
		MouseThread = CreateThread(0, 0x1000, Mouse_Thread, &Mouse_ThreadState, 0, &Mouse_ThreadId);
		if (MouseThread != 0) {
			MouseThreadActive = 1;
			if (SetThreadPriority(MouseThread, 15) == 0) {
				FormatMessageA(0x1000, 0, GetLastError(), 0, message, 0x400, 0);
				DebugString("Unable to change the priority of the mouse thread - %s\n", message);
				while (Mouse_ThreadState.Done == 0) {
					Sleep(0);
				}
				WaitForSingleObject(MouseThread, 5000);
				CloseHandle(MouseThread);
				MouseThreadActive = 0;
			}
		}
	}
}

// FUNCTION: GAMEMD 0x007B8610
DWORD WINAPI Mouse_Thread(void * param)
{
	MouseThreadInfo * info = (MouseThreadInfo *)param;
	info->Running = 1;
	info->Done = 0;
	if (info->Stop == 0) {
		do {
			Block_Mouse();
			if (_Mouse != 0) {
				_Mouse->Process_Mouse();
			}
			Unblock_Mouse();
			Sleep((DWORD)info->Delay);
			info->Count++;
		} while (info->Stop == 0);
	}
	info->Done = 1;
	return 0;
}

// FUNCTION: GAMEMD 0x007B86B0
void __cdecl Stop_Mouse_Thread(void)
{
	if (MouseThreadActive != 0) {
		Mouse_ThreadState.Stop = 1;
		while (Mouse_ThreadState.Done == 0) {
			Sleep(0);
		}
		WaitForSingleObject(MouseThread, 5000);
		CloseHandle(MouseThread);
		MouseThreadActive = 0;
	}
	if (MouseMutex != 0) {
		CloseHandle(MouseMutex);
		MouseMutex = 0;
	}
}

#endif
// FUNCTION: GAMEMD 0x007B8730
WWMouseClass::WWMouseClass(DSurface * surface, HWND window) :
	Image(0),
	ImageFrameIndex(0),
	RefCount(-1),
	field_10(false),
	MouseX(0),
	MouseY(0),
	field_1C(0),
	field_20(0),
	Surface(surface),
	hWnd(window),
	Rect0(RECT_NONE),
	MouseXHot(0),
	MouseYHot(0),
	field_44(0),
	Rect1(RECT_NONE),
	field_58(0),
	Rect2(RECT_NONE),
	field_6C(0),
	Rect3(RECT_NONE),
	Rect4(RECT_NONE),
	field_90(-1),
	field_94(0)
{
	Block_Mouse();
	Calc_Confining_Rect();
	MouseXHot = Rect0.X + Rect0.Width / 2;
	MouseYHot = Rect0.Y + Rect0.Height / 2;
	_Mouse = this;
	Unblock_Mouse();
#ifdef RA2_MODERN_BUILD
	ModernPresenter::Set_Cursor_Hook(Composite_Mouse);
	Refresh_Mouse(*this);
#else
	Hide_System_Cursor();
#endif
}

// FUNCTION: GAMEMD 0x007B88D0
WWMouseClass::~WWMouseClass(void)
{
	Block_Mouse();
	if (_Mouse == this) {
#ifdef RA2_MODERN_BUILD
		ModernPresenter::Set_Cursor_Hook(nullptr);
#endif
		_Mouse = 0;
	}
	Unblock_Mouse();
	if (field_44 != 0) {
		delete field_44;
		field_44 = 0;
	}
	if (field_58 != 0) {
		delete field_58;
		field_58 = 0;
	}
	if (field_6C != 0) {
		delete field_6C;
		field_6C = 0;
	}
}

// FUNCTION: GAMEMD 0x007B8960
void WWMouseClass::Calc_Confining_Rect(void)
{
#ifdef RA2_MODERN_BUILD
	RECT client;
	POINT origin = {};
	if (hWnd && GetClientRect(hWnd, &client) && ClientToScreen(hWnd, &origin)) {
		Rect0 = Rect(origin.x, origin.y, client.right, client.bottom);
	} else {
		Rect0 = Surface ? Surface->Get_Rect() : RECT_NONE;
	}
#else
	RECT client;
	GetClientRect(hWnd, &client);
	POINT topleft;
	topleft.x = client.left;
	topleft.y = client.top;
	ClientToScreen(hWnd, &topleft);
	POINT bottomright;
	bottomright.x = client.right;
	bottomright.y = client.bottom;
	ClientToScreen(hWnd, &bottomright);
	Rect rect(topleft.x, topleft.y, bottomright.x - topleft.x, bottomright.y - topleft.y);
	Rect0 = rect;
	DebugString("Calc_Confining_Rect(%d,%d,%d,%d)\n", topleft.x, topleft.y, bottomright.x - topleft.x, bottomright.y - topleft.y);
#endif
}

// FUNCTION: GAMEMD 0x007B89F0
int WWMouseClass::Get_Mouse_State(void) const
{
	return RefCount;
}

// FUNCTION: GAMEMD 0x007B8A00
void WWMouseClass::Set_Cursor(Point2D const & hotspot, ShapeSet const * cursor, int shape)
{
#ifdef RA2_MODERN_BUILD
	if (cursor) {
		SHPStruct * const next_img = (SHPStruct *)cursor;
		bool const changed = (Image != next_img)
			|| (ImageFrameIndex != shape)
			|| (MouseXHot != hotspot.X)
			|| (MouseYHot != hotspot.Y);
		Image = next_img;
		ImageFrameIndex = shape;
		MouseXHot = hotspot.X;
		MouseYHot = hotspot.Y;
		if (changed && Is_Captured() && !Is_Hidden()) Request_Cursor_Repaint(hWnd);
	}
#else
	if (cursor != 0) {
		if (Is_Captured()) {
			Block_Mouse();
			if (!Is_Hidden()) Low_Hide_Mouse();
			Image = (SHPStruct *)cursor;
			ImageFrameIndex = shape;
			MouseXHot = hotspot.X;
			MouseYHot = hotspot.Y;
			if (!Is_Hidden()) Low_Show_Mouse();
			Unblock_Mouse();
		} else {
			Image = (SHPStruct *)cursor;
			ImageFrameIndex = shape;
			MouseXHot = hotspot.X;
			MouseYHot = hotspot.Y;
		}
	}
#endif
}

// FUNCTION: GAMEMD 0x007B8C50
bool WWMouseClass::Is_Data_Valid(void)
{
	return Image ? true : false;
}

// FUNCTION: GAMEMD 0x007B8C60
bool WWMouseClass::Validate_Copy_Buffer(void)
{
	if (Image != 0) {
		if (field_44 != 0) {
			if (Image->Get_Width() > field_44->Get_Width() || Image->Get_Height() > field_44->Get_Height()) {
				delete field_44;
				field_44 = 0;
			}
		}
		if (field_58 != 0) {
			if (Image->Get_Width() > field_58->Get_Width() || Image->Get_Height() > field_58->Get_Height()) {
				delete field_58;
				field_58 = 0;
			}
		}
		if (field_6C != 0) {
			if (Image->Get_Width() > field_6C->Get_Width() || Image->Get_Height() > field_6C->Get_Height()) {
				delete field_6C;
				field_6C = 0;
			}
		}
		if (Surface != 0) {
			if (field_44 == 0) {
				field_44 = new BSurface(Image->Get_Width(), Image->Get_Height(), Surface->Bytes_Per_Pixel());
			}
			if (field_58 == 0) {
				field_58 = new BSurface(Image->Get_Width(), Image->Get_Height(), Surface->Bytes_Per_Pixel());
			}
			if (field_6C == 0) {
				field_6C = new BSurface(Image->Get_Width(), Image->Get_Height(), Surface->Bytes_Per_Pixel());
			}
		}
		return(field_44 != 0 && field_58 != 0 && field_6C != 0);
	}
	return false;
}

// FUNCTION: GAMEMD 0x007B8E80
Rect WWMouseClass::Matching_Rect(void)
{
	Rect rect(0, 0, 0, 0);
	if (Image != 0) {
		Block_Mouse();
		rect = Image->GetFrameBounds(ImageFrameIndex);
		rect.X += MouseX - MouseXHot;
		rect.Y += MouseY - MouseYHot;
		Unblock_Mouse();
	}
	return rect;
}

// FUNCTION: GAMEMD 0x007B8F30
void WWMouseClass::Save_Background(void)
{
	if (Validate_Copy_Buffer() && Surface != 0) {
		Rect1 = Matching_Rect();
		Rect rect = Rect1;
		rect.X += Rect0.X;
		rect.Y += Rect0.Y;
		field_44->Blit_From(Rect(0, 0, rect.Width, rect.Height), *Surface, rect, false, true);
	}
}

// FUNCTION: GAMEMD 0x007B9040
void WWMouseClass::Restore_Background(void)
{
	if (Rect1.Is_Valid() && Surface != 0 && field_44 != 0) {
		Rect rect = Rect1;
		rect.X += Rect0.X;
		rect.Y += Rect0.Y;
		Surface->Blit_From(rect, *field_44, Rect(0, 0, rect.Width, rect.Height), false, true);
	}
}

// FUNCTION: GAMEMD 0x007B90C0
void WWMouseClass::Draw_Mouse(::Surface * surface, bool issidebarsurface)
{
#ifdef RA2_MODERN_BUILD
	// The cursor is composited onto the presentation buffer.
#else
	BSurface * savesurface;
	Rect * savedregion;
	int xoffset;

	if (!Is_Hidden() && Is_Captured() && surface != 0 && surface != Surface) {
		if (issidebarsurface) {
			if (Options.IsSidebarOnRight) {
				xoffset = -DSurface::ViewBounds.Width;
			} else {
				xoffset = 0;
			}
			savesurface = field_6C;
			savedregion = &Rect3;
		} else {
			if (!Options.IsSidebarOnRight) {
				if (-SidebarSurface->Get_Width() > surface->Get_Width() - VisibleRect.Width) {
					xoffset = -SidebarSurface->Get_Width();
				} else {
					xoffset = surface->Get_Width() - VisibleRect.Width;
				}
			} else {
				xoffset = 0;
			}
			savesurface = field_58;
			savedregion = &Rect2;
		}

		if (savesurface != 0 && field_44 != 0) {
			Block_Mouse();
			*savedregion = Rect1;
			savedregion->X += xoffset;
			savesurface->Blit_From(Rect(0, 0, savedregion->Width, savedregion->Height), *surface, *savedregion, false, true);
			if (issidebarsurface && savedregion->X < 0 && -savedregion->X < field_44->Get_Width()) {
				field_44->Blit_From(Rect(-savedregion->X, 0, savedregion->Width, savedregion->Height), *surface, Rect(0, savedregion->Y, savedregion->Width, savedregion->Height), false, true);
			} else {
				field_44->Blit_From(Rect(0, 0, savedregion->Width, savedregion->Height), *surface, *savedregion, false, true);
			}
			Raw_Draw_Mouse((DSurface *)surface, xoffset, 0);
			Unblock_Mouse();
		} else {
			savedregion->Width = 0;
		}
	}
#endif
}

// FUNCTION: GAMEMD 0x007B92D0
void WWMouseClass::Erase_Mouse(::Surface * surface, bool issidebarsurface)
{
#ifdef RA2_MODERN_BUILD
	// The cursor is composited onto the presentation buffer.
#else
	if (!Is_Hidden() && Is_Captured() && surface != 0 && surface != Surface && field_58 != 0 && field_6C != 0) {
		BSurface * savesurface;
		Rect savedregion;

		if (issidebarsurface) {
			savesurface = field_6C;
			savedregion = Rect3;
		} else {
			savesurface = field_58;
			savedregion = Rect2;
		}

		if (savesurface != 0) {
			Block_Mouse();
			surface->Blit_From(savedregion, *savesurface, Rect(0, 0, savedregion.Width, savedregion.Height), false, true);
			Unblock_Mouse();
		}
	}
#endif
}

// FUNCTION: GAMEMD 0x007B93F0
void WWMouseClass::Raw_Draw_Mouse(DSurface * surface, int xoffset, int yoffset)
{
#ifdef RA2_MODERN_BUILD
	if (Image != 0 && surface != 0 && MouseDrawer != 0) {
#else
	if (Image != 0 && surface != 0 && FileSystem_MOUSE_PAL != 0) {
#endif
		Rect rect = Rect1;
		rect.X += xoffset;
		rect.Y += yoffset;
		BSurface mdata(rect.Width, rect.Height, 1, Image->GetPixels(ImageFrameIndex));
		if (surface == Surface) {
#ifdef RA2_MODERN_BUILD
			Blit_Block(*surface, *MouseDrawer, mdata, Rect(0, 0, rect.Width, rect.Height), Point2D(rect.X, rect.Y), Rect0);
#else
			Blit_Block(*surface, *FileSystem_MOUSE_PAL, mdata, Rect(0, 0, rect.Width, rect.Height), Point2D(rect.X, rect.Y), Rect0);
#endif
		} else {
#ifdef RA2_MODERN_BUILD
			Blit_Block(*surface, *MouseDrawer, mdata, Rect(0, 0, rect.Width, rect.Height), Point2D(rect.X, rect.Y), surface->Get_Rect());
#else
			Blit_Block(*surface, *FileSystem_MOUSE_PAL, mdata, Rect(0, 0, rect.Width, rect.Height), Point2D(rect.X, rect.Y), surface->Get_Rect());
#endif
		}
	}
}

// FUNCTION: GAMEMD 0x007B9530
void WWMouseClass::Low_Show_Mouse(void)
{
#ifdef RA2_MODERN_BUILD
	// The cursor is composited onto the presentation buffer.
#else
	Block_Mouse();
	Save_Background();
	Raw_Draw_Mouse(Surface, 0, 0);
	Unblock_Mouse();
#endif
}

// FUNCTION: GAMEMD 0x007B9690
void WWMouseClass::Low_Hide_Mouse(void)
{
#ifdef RA2_MODERN_BUILD
	// The cursor is composited onto the presentation buffer.
#else
	Block_Mouse();
	Restore_Background();
	Unblock_Mouse();
#endif
}

// FUNCTION: GAMEMD 0x007B9750
void WWMouseClass::Show_Mouse(void)
{
#ifdef RA2_MODERN_BUILD
	if (RefCount < 0 && ++RefCount == 0) Refresh_Mouse(*this);
#else
	if (RefCount != 0) {
		Block_Mouse();
		RefCount++;
		if (RefCount == 0) {
			if (Is_Captured()) {
				Low_Show_Mouse();
			} else {
				while (::ShowCursor(TRUE) < 0) {}
			}
		}
		if (RefCount > 0) {
			RefCount = 0;
		}
		Unblock_Mouse();
	}
#endif
}

// FUNCTION: GAMEMD 0x007B9930
void WWMouseClass::Hide_Mouse(void)
{
#ifdef RA2_MODERN_BUILD
	if (RefCount-- == 0) Refresh_Mouse(*this);
#else
	Block_Mouse();
	if (RefCount == 0) {
		if (Is_Captured()) {
			Low_Hide_Mouse();
		} else {
			while (::ShowCursor(FALSE) >= 0) {}
		}
	}
	RefCount--;
	Unblock_Mouse();
#endif
}

// FUNCTION: GAMEMD 0x007B9A60
void WWMouseClass::Capture_Mouse(void)
{
#ifdef RA2_MODERN_BUILD
	if (field_10 != true) {
		field_10 = true;
		Refresh_Mouse(*this);
	}
#else
	if (this != 0 && !Is_Captured()) {
		DebugString("Capture_Mouse()\n");
		Block_Mouse();
		field_10 = true;
		if (!Is_Hidden()) {
			Low_Show_Mouse();
		}
		::ShowCursor(FALSE);
		Unblock_Mouse();
	}
#endif
}

// FUNCTION: GAMEMD 0x007B9C30
void WWMouseClass::Release_Mouse(void)
{
#ifdef RA2_MODERN_BUILD
	if (field_10 != false) {
		field_10 = false;
		Refresh_Mouse(*this);
	}
#else
	if (this != 0 && Is_Captured()) {
		DebugString("Release_Mouse()\n");
		Block_Mouse();
		field_10 = false;
		if (!Is_Hidden()) {
			Low_Hide_Mouse();
			while (::ShowCursor(TRUE) < 0) {}
		}
		Unblock_Mouse();
	}
#endif
}

// FUNCTION: GAMEMD 0x007B9D70
void WWMouseClass::Conditional_Hide_Mouse(Rect region)
{
	Hide_Mouse();
}

extern bool AllowNegativeY;
bool Mouse_UpdatePending;
int __fastcall Get_Message_Recording_Mode(void);

// FUNCTION: GAMEMD 0x007B9D80
// WWMouseClass::Conditional_Show_Mouse
void WWMouseClass::Conditional_Show_Mouse(void)
{
	Show_Mouse();
}

// FUNCTION: GAMEMD 0x007B9D90
void WWMouseClass::Convert_Coordinate(int & x, int & y) const
{
#ifdef RA2_MODERN_BUILD
	if (!Surface || Rect0.Width <= 0 || Rect0.Height <= 0) {
		x = y = 0;
		return;
	}
	int const width = Surface->Get_Width();
	int const height = Surface->Get_Height();
	if ((Rect0.Width == width && Rect0.Height == height) || ModernPresenter::Uses_Native_Menu_Pixels(hWnd)) {
		x -= Rect0.X;
		y -= Rect0.Y;
	} else {
		x = static_cast<int>((int64_t(x) - Rect0.X) * width / Rect0.Width);
		y = static_cast<int>((int64_t(y) - Rect0.Y) * height / Rect0.Height);
	}
	x = MAX(0, MIN(x, width - 1));
	y = AllowNegativeY ? MIN(y, height - 1) : MAX(0, MIN(y, height - 1));
#else
	x -= Rect0.X;
	y -= Rect0.Y;
	if (x < 0) x = 0;
	if (y < 0 && !AllowNegativeY) y = 0;
	if (x >= Rect0.Width) x = Rect0.Width - 1;
	if (y >= Rect0.Height) y = Rect0.Height - 1;
#endif
}

// FUNCTION: GAMEMD 0x007B9DF0
void WWMouseClass::Get_Bounded_Position(int & x, int & y) const
{
#ifdef RA2_MODERN_BUILD
	POINT pt;
	if (!GetCursorPos(&pt)) {
		x = MouseX;
		y = MouseY;
		return;
	}
	x = pt.x;
	y = pt.y;
	Convert_Coordinate(x, y);
#else
	POINT pt;
	GetCursorPos(&pt);
	x = pt.x;
	y = pt.y;
	Convert_Coordinate(x, y);
#endif
}

// FUNCTION: GAMEMD 0x007B9E30
void WWMouseClass::Update_Mouse_Position(int x, int y, bool forced)
{
#ifdef RA2_MODERN_BUILD
	if (x != MouseX || y != MouseY || forced) {
		MouseX = x;
		MouseY = y;
		if (GameInFocus && Is_Captured() && !Is_Hidden() && hWnd) Request_Cursor_Repaint(hWnd);
	}
#else
	Block_Mouse();
	if (x != MouseX || y != MouseY || forced) {
		if (Is_Captured() && !Is_Hidden() && GameInFocus) {
			Low_Hide_Mouse();
		}
		MouseX = x;
		MouseY = y;
		if (Is_Captured() && !Is_Hidden() && GameInFocus) {
			Low_Show_Mouse();
		}
	}
	Unblock_Mouse();
#endif
}

// FUNCTION: GAMEMD 0x007BA090
void WWMouseClass::Process_Mouse(void)
{
#ifdef RA2_MODERN_BUILD
	if (!Surface) return;
	if (!Get_Message_Recording_Mode()) Get_Bounded_Position(field_1C, field_20);
	Update_Mouse_Position(field_1C, field_20, false);
#else
	if (Surface != 0) {
		Block_Mouse();
		int x;
		int y;
		if (Get_Message_Recording_Mode()) {
			x = field_1C;
			y = field_20;
		} else {
			Get_Bounded_Position(x, y);
			field_1C = x;
			field_20 = y;
		}
		if (!Surface->entry_64() && !Mouse_UpdatePending) {
			MouseX = x;
			MouseY = y;
			Mouse_UpdatePending = true;
		} else {
			Update_Mouse_Position(x, y, Mouse_UpdatePending);
			Mouse_UpdatePending = false;
		}
		Unblock_Mouse();
	}
#endif
}

// FUNCTION: GAMEMD 0x007BA2C0
// ?Block_Mouse@@YIXXZ

// FUNCTION: GAMEMD 0x007BA2F0
void __cdecl Release_Mouse_Mutex(void)
{
	Unblock_Mouse();
}

// SYNTHETIC: GAMEMD 0x007BA300
// ??_GMouse@@UAEPAXI@Z

// SYNTHETIC: GAMEMD 0x007BA3A0
// ??_GWWMouseClass@@UAEPAXI@Z

bool AllowNegativeY;

// Unidentified zero-initialized storage bounded by the neighboring retail symbols.
static unsigned char StorageAfterMouseThreadId[4] = {0};
