// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#ifdef RA2_MODERN_BUILD
#undef DIRECTDRAW_VERSION
#endif
#define DIRECTDRAW_VERSION 0x0300
#include "always.h"
#ifdef RA2_MODERN_BUILD
#include "globals.h"
#include "mt_async_sim.h"
#include "mt_stage_prof.h"
#include "present_dxgi.h"
#endif
#include <d3d.h>
#include "geometry.h"

// SYNTHETIC: GAMEMD 0x004F4030 SYMBOL
// _$E2
// SYNTHETIC: GAMEMD 0x004F4060 SYMBOL
// _$E5
// SYNTHETIC: GAMEMD 0x004F4080 SYMBOL
// _$E8
// SYNTHETIC: GAMEMD 0x004F40A0 SYMBOL
// _$E11
// SYNTHETIC: GAMEMD 0x004F40C0 SYMBOL
// _$E14
// SYNTHETIC: GAMEMD 0x004F40E0 SYMBOL
// _$E17
// SYNTHETIC: GAMEMD 0x004F4100 SYMBOL
// _$E20
// SYNTHETIC: GAMEMD 0x004F4140 SYMBOL
// _$E23
// SYNTHETIC: GAMEMD 0x004F4170 SYMBOL
// _$E26
// SYNTHETIC: GAMEMD 0x004F41A0 SYMBOL
// _$E29
// SYNTHETIC: GAMEMD 0x004F41D0 SYMBOL
// _$E32
// SYNTHETIC: GAMEMD 0x004F41E0 SYMBOL
// _$E35

#include "gscreen.h"
#include "_bench.h"
#include "_keyboar.h"
#include "_map.h"
#include "_rect.h"
#include "_surface.h"
#include "_tactica.h"
#include "_tooltip.h"
#include "_xmouse.h"
#include "bench.h"
#include "cctooltip.h"
#include "gadget.h"
#include "goptions.h"
#include "keyboard.h"
#include "session.h"
#include "surface.h"
#include "tactical.h"
#include "dsurface.h"
#include "bench.hh"

// SYNTHETIC: GAMEMD 0x004F4010 SYMBOL
// _$E41

GadgetClass * GScreenClass::Buttons = NULL;

#include "texture3d.h"

extern bool GScreen_Direct3DBlitEnabled;
extern LPDIRECT3DDEVICE2 Data_Direct3DDevice;
extern Texture3D * Data_Direct3DDepthBuffer;
extern Texture3D * DSurf_OverrideTexture;
extern Texture3DCache * DSurf_TriangleCache;
extern bool Ion_RenderingChronoCapture;

// SYNTHETIC: GAMEMD 0x004F4200 SYMBOL
// _$E38

// FUNCTION: GAMEMD 0x004F4220
GScreenClass::GScreenClass(void) :
	ScreenX(0),
	ScreenY(0),
	DrawFlags(GS_REDRAW_ALL)
{
}

// FUNCTION: GAMEMD 0x004F4240
LONG GScreenClass::QueryInterface(REFIID riid, LPVOID * ppvObject)
{
	if (ppvObject == NULL) {
		return(E_POINTER);
	}

	if (riid != IID_IUnknown && riid != IID_IGameMap) {
		return(E_NOINTERFACE);
	}

	*ppvObject = reinterpret_cast<IGameMap *>(this);

	reinterpret_cast<IUnknown *>(*ppvObject)->AddRef();
	return(S_OK);
}

// FUNCTION: GAMEMD 0x004F42A0
void GScreenClass::One_Time(void)
{
	Buttons = 0;
}

// FUNCTION: GAMEMD 0x004F42B0
void GScreenClass::Init(TheaterType theater)
{
	Init_Clear();
	Init_IO();
}

// FUNCTION: GAMEMD 0x004F42D0
void GScreenClass::Init_Clear(void)
{
	DrawFlags = GS_REDRAW_ALL;
}

// FUNCTION: GAMEMD 0x004F42E0
void GScreenClass::Init_IO(void)
{
	Buttons = 0;
}

// FUNCTION: GAMEMD 0x004F42F0
void GScreenClass::Flag_To_Redraw(GScreenRedrawFlags flags)
{
	if (TacticalMap != NULL) {
		TacticalMap->IsToRedraw = true;
	}

	if (flags != GS_REDRAW_DIRTY) {
		if (DrawFlags != GS_REDRAW_ALL) {
			DrawFlags = flags;
		}
		Map.Increment_Redraw_Counter();
	}
}

// FUNCTION: GAMEMD 0x004F4320
void GScreenClass::Input(KeyNumType & key, int & x, int & y)
{
	x = Get_Mouse_X();
	y = Get_Mouse_Y();

	if (Buttons != NULL) {
		if (Buttons->Is_List_To_Redraw()) {
			Flag_To_Redraw();
		}

		Surface * oldpage = LogicalSurface;
		LogicalSurface = HiddenSurface;

		key = Buttons->Input();

		LogicalSurface = oldpage;

	} else {
		key = Keyboard->Check();

		if (key != 0) {
			key = Keyboard->Get();
		}
	}

#ifdef RA2_MODERN_BUILD
	if (MTSimHost::Is_Terminal_Shutdown() || MainWindow == NULL) {
		key = KN_NONE;
		return;
	}
#endif
	AI(key, Point2D(x, y));
}

// FUNCTION: GAMEMD 0x004F43F0
bool GScreenClass::SetButtons(GadgetClass & gadget)
{
	return Buttons == &gadget.Head_Of_List();
}

// FUNCTION: GAMEMD 0x004F4410
bool GScreenClass::Add_A_Button(GadgetClass & gadget)
{
	if (SetButtons(gadget)) {
		return false;
	}

	if (Buttons) {
		gadget.Add_Tail(*Buttons);
	} else {
		Buttons = &gadget;
	}
	return true;
}

// FUNCTION: GAMEMD 0x004F4450
bool GScreenClass::Remove_A_Button(GadgetClass & gadget)
{
	if (!SetButtons(gadget)) {
		return false;
	}

	Buttons = (GadgetClass *)gadget.Remove();
	return true;
}

#ifndef RA2_MODERN_BUILD
namespace Unsorted { extern bool ArmageddonMode; }
#endif
extern bool Chrono_Effect_Overrides_Display(void);
extern void Multiplayer_Debug_Print(bool);

// FUNCTION: GAMEMD 0x004F4480
void GScreenClass::Render(void)
{
#ifdef RA2_MODERN_BUILD
	MTSimHost::ScopedDirectRenderScope direct_render_scope;
	ModernPresenter::FrameBatch batch;
#endif
	Surface * oldpage = LogicalSurface;
	LogicalSurface = CompositeSurface;

	MouseCursor->Erase_Mouse(CompositeSurface);

	bool redraw = DrawFlags != GS_REDRAW_DIRTY;
	bool complete = DrawFlags == GS_REDRAW_ALL;
	DrawFlags = GS_REDRAW_DIRTY;

	if (!Chrono_Effect_Overrides_Display()) {
#ifdef RA2_MODERN_BUILD
		{
			MTStageProf::ScopedStage profile(MTProfStage::Render_Pan);
#endif
		TacticalMap->Render(CompositeSurface, redraw, DRAW_PASS_PAN);
#ifdef RA2_MODERN_BUILD
		}
		{
			MTStageProf::ScopedStage profile(MTProfStage::Render_Bg);
#endif
		TacticalMap->Render(CompositeSurface, redraw, DRAW_PASS_BACKGROUND);
#ifdef RA2_MODERN_BUILD
		}
		{
			MTStageProf::ScopedStage profile(MTProfStage::Render_Sidebar);
#endif
		Draw_It(complete);
#ifdef RA2_MODERN_BUILD
		}
		{
			MTStageProf::ScopedStage profile(MTProfStage::Render_PanHistory);
			MTSimHost::On_Committed_Background_And_Sidebar_Ready();
		}
		MTStageProf::ScopedStage foreground_profile(MTProfStage::Render_Fg);
#endif
		TacticalMap->Render(CompositeSurface, redraw, DRAW_PASS_FOREGROUND);
	}

#ifdef RA2_MODERN_BUILD
	if (SidebarClass::IsToEraseSidebarMouse && !Debug_Map) {
#else
	if (SidebarClass::IsToEraseSidebarMouse && !Unsorted::ArmageddonMode) {
#endif
		MouseCursor->Erase_Mouse(SidebarSurface, true);
		SidebarClass::IsToEraseSidebarMouse = false;
	}

#ifdef RA2_MODERN_BUILD
	{
	MTStageProf::ScopedStage hud_profile(MTProfStage::Render_Hud3);
	Surface * hud_saved_comp = nullptr;
	Surface * hud_saved_log = nullptr;
	bool const hud_redirected = (MTSimHost::Begin_Hud_Overlay_Redirect(hud_saved_comp, hud_saved_log) != nullptr);

#endif
	if (Buttons) Buttons->Draw_All(false);

	Session.Messages.Draw();

	if (ToolTips != NULL) {
		ToolTips->Draw_Current();
	}

	if (Session.EnableMultiplayerDebug) {
		Multiplayer_Debug_Print(false);
	}

#ifdef RA2_MODERN_BUILD
	if (hud_redirected) {
		MTSimHost::End_Hud_Overlay_Redirect(hud_saved_comp, hud_saved_log, false);
	}
	}
	if (!MTSimHost::Should_Suppress_Committed_Blit()) {
		if (MTSimHost::Can_Publish_Committed_Composite()) {
			MouseCursor->Draw_Mouse(CompositeSurface);
			MTStageProf::ScopedStage blit_profile(MTProfStage::Render_BlitDisplay);
			Blit_Display();
		}
	}
#else
	MouseCursor->Draw_Mouse(CompositeSurface);
	Blit_Display();
#endif
	LogicalSurface = oldpage;
}

// FUNCTION: GAMEMD 0x004F45B0
void GScreenClass::Blit_Display(void)
{
#ifdef RA2_MODERN_BUILD
	// The CPU composite already contains the completed tactical frame.
#else
	if (GScreen_Direct3DBlitEnabled && Data_Direct3DDepthBuffer != NULL && Data_Direct3DDevice->BeginScene() == 0) {
		if (Data_Direct3DDepthBuffer->UpdateSurface(NULL) == 0) {
			if (DSurf_OverrideTexture == NULL || DSurf_OverrideTexture->UpdateSurface(NULL) == 0) {
				if (DSurf_TriangleCache != NULL) {
					if (DSurf_OverrideTexture != NULL) {
						Triangle3D a;
						Triangle3D b;
						a.Set_Color(0x80, 0x80, 0x80);
						b.Set_Color(0x80, 0x80, 0x80);
						a.Set_Vertex(0, 0.0f, 0.0f, 0.01f, 0.0f, 0.0f);
						a.Set_Vertex(1, 0.0f, 255.0f, 0.01f, 0.0f, 1.0f);
						a.Set_Vertex(2, 255.0f, 255.0f, 0.01f, 1.0f, 1.0f);
						b.Set_Vertex(0, 0.0f, 0.0f, 0.01f, 0.0f, 0.0f);
						b.Set_Vertex(1, 255.0f, 255.0f, 0.01f, 1.0f, 1.0f);
						b.Set_Vertex(2, 255.0f, 0.0f, 0.01f, 1.0f, 0.0f);
						DSurf_TriangleCache->Add(a);
						DSurf_TriangleCache->Add(b);
					}
					DSurf_TriangleCache->Flush(DSurface::Composite->Get_DD_Surface());
				}
			}
		}
		Data_Direct3DDevice->EndScene();
	}
#endif

	if (!Ion_RenderingChronoCapture) {
		Update_Visible_Surface(false, CompositeSurface, NULL);
		Ion_RenderingChronoCapture = false;
	}
}

extern bool TacticalActive;
extern Rect * Shell_TacticalCommandBarRect;

// FUNCTION: GAMEMD 0x004F4780
void __fastcall Update_Visible_Surface(bool flip_mouse, Surface *surface, Rect *rect)
{
	Rect default_rect;

	if (rect == NULL) {
		default_rect = surface->Get_Rect();
		rect = &default_rect;
	}

#ifdef RA2_MODERN_BUILD
	POINT screen_pt = {};
#else
	RECT client_rect;

	if (!GetClientRect(MainWindow, &client_rect)) {
		return;
	}

	POINT screen_pt;

	screen_pt.x = client_rect.left;
	screen_pt.y = client_rect.top;
	if (!ClientToScreen(MainWindow, &screen_pt)) {
		return;
	}
#endif

	Rect dest_rect(screen_pt.x, screen_pt.y, surface->Get_Width(), surface->Get_Height());

	if (Map.ScreenX == 0 && Map.ScreenY == 0) {
	} else {
		if (Map.ScreenX > 0) {
			dest_rect.X += Map.ScreenX;
			dest_rect.Width -= Map.ScreenX;
		} else if (Map.ScreenX < 0) {
			dest_rect.Width += Map.ScreenX;
		}
		if (Map.ScreenY > 0) {
			dest_rect.Y += Map.ScreenY;
			dest_rect.Height -= Map.ScreenY;
		} else if (Map.ScreenY < 0) {
			dest_rect.Height += Map.ScreenY;
		}
	}

#ifdef RA2_MODERN_BUILD
	if (!Options.IsSidebarOnRight && !Debug_Map) {
#else
	if (!Options.IsSidebarOnRight && !Unsorted::ArmageddonMode) {
#endif
		dest_rect.X += MAX(MIN(SidebarSurface->Get_Width(), VisibleRect.Width - dest_rect.Width), 0);
	}

	{
	Rect src_rect = *rect;

	if (TacticalMap && (TacticalMap->ZoomFactor != 1.0)) {
		int zoom_surface_width = surface->Get_Width();
		int zoom_surface_height = surface->Get_Height();

		Rect tmp;
		double zoomed_width = (double)zoom_surface_width / TacticalMap->ZoomFactor;
		tmp.X = (int)(((double)zoom_surface_width - zoomed_width) / 2.0);
		double zoomed_height = (double)zoom_surface_height / TacticalMap->ZoomFactor;
		tmp.Y = (int)(((double)zoom_surface_height - zoomed_height) / 2.0);
		tmp.Width = (int)zoomed_width;
		tmp.Height = (int)zoomed_height;

		src_rect = tmp;

	} else {
		if (src_rect.Width >= dest_rect.Width) {
			src_rect.Width = dest_rect.Width;
		}
		if (src_rect.Height >= dest_rect.Height) {
			src_rect.Height = dest_rect.Height;
		}
	}

	if (Map.ScreenY < 0) {
		src_rect.Y -= Map.ScreenY;
	}

	if (Map.ScreenX < 0) {
		src_rect.X -= Map.ScreenX;
	}

	if (TacticalActive) {
		bool showing = ToolTips != NULL && ToolTips->IsToolTipShowing();
		if (!Map.unknown_byte_5546 && Map.ScreenY == 0 && !showing) {
			dest_rect.Height -= Shell_TacticalCommandBarRect->Height;
			src_rect.Height -= Shell_TacticalCommandBarRect->Height;
		}
	}

	if (Map.ScreenX != 0) {
		Rect fill_rect(screen_pt.x, screen_pt.y, abs(Map.ScreenX), surface->Get_Height() - Shell_TacticalCommandBarRect->Height);
		fill_rect.X = Map.ScreenX < 0 ? dest_rect.X + dest_rect.Width : dest_rect.X - Map.ScreenX;

		VisibleSurface->Fill_Rect(VisibleSurface->Get_Rect(), fill_rect, 0);
	}

	if (Map.ScreenY != 0) {
		Rect fill_rect(screen_pt.x, 0, surface->Get_Width(), abs(Map.ScreenY));
		fill_rect.Y = Map.ScreenY < 0 ? dest_rect.Y + dest_rect.Height : dest_rect.Y - Map.ScreenY;

		VisibleSurface->Fill_Rect(VisibleSurface->Get_Rect(), fill_rect, 0);
	}

#ifdef RA2_MODERN_BUILD
	MTSimHost::ScopedTacticalPresentSubmit tac_submit(surface == CompositeSurface, dest_rect);
	bool const blit_ok = VisibleSurface->Blit_From(VisibleSurface->Get_Rect(), dest_rect, *surface,
		surface->Get_Rect(), src_rect, false, _dialog_count == 0);
	MTSimHost::Notify_Update_Visible_Surface_Result(surface, blit_ok);
#else
	if (flip_mouse && MouseCursor != NULL) {
		MouseCursor->Draw_Mouse(surface, false);
	}

	VisibleSurface->Blit_From(dest_rect, *surface, src_rect, false, _dialog_count == 0);

	if (flip_mouse && MouseCursor != NULL) {
		Sleep(50);
		MouseCursor->Erase_Mouse(surface, false);
	}
#endif
	}
}

#ifndef RA2_MODERN_BUILD
namespace Unsorted { extern int CurrentFrame; }
#endif

// FUNCTION: GAMEMD 0x004F4BB0
void GScreenClass::AI(KeyNumType &, Point2D const &)
{
#ifdef RA2_MODERN_BUILD
	if (!(Frame & 1)) {
#else
	if (!(Unsorted::CurrentFrame & 1)) {
#endif
		if (ScreenX < 0) {
			ScreenX = -1 - ScreenX;
		} else if (ScreenX > 0) {
			ScreenX = 1 - ScreenX;
		}
		if (ScreenY < 0) {
			ScreenY = -1 - ScreenY;
		} else if (ScreenY > 0) {
			ScreenY = 1 - ScreenY;
		}
	}
}

// FUNCTION: GAMEMD 0x004F4C00
// GScreenClass::~GScreenClass

#include <string.h>
#include "hashstr.h"

// FUNCTION: GAMEMD 0x004F4C20
HashString::HashString(void)
{
	Str[0] = '\0';
}

// FUNCTION: GAMEMD 0x004F4C30
HashString::HashString(char const * str)
{
	strcpy(Str, str);
	strupr(Str);
}

// FUNCTION: GAMEMD 0x004F4C70
HashString::HashString(HashString const & that)
{
	strcpy(Str, that.Str);
}

// FUNCTION: GAMEMD 0x004F4CA0
// ??7HashString@@QBE_NXZ
bool HashString::operator!(void) const
{
	return Str[0] == '\0';
}

// FUNCTION: GAMEMD 0x004F4CB0
HashString & HashString::operator = (HashString const & that)
{
	strcpy(Str, that.Str);
	return *this;
}

// FUNCTION: GAMEMD 0x004F4CE0
bool HashString::operator == (HashString const & that)
{
	return strcmp(Str, that.Str) == 0;
}

// FUNCTION: GAMEMD 0x004F4D30
bool HashString::operator != (HashString const & that)
{
	return strcmp(Str, that.Str) != 0;
}

// FUNCTION: GAMEMD 0x004F4D80
bool operator==(HashString const & a, HashString const & b)
{
#ifdef RA2_MODERN_BUILD
	return strcmp(a.Str, b.Str) == 0;
#else
	return a == b;
#endif
}

// FUNCTION: GAMEMD 0x004F4D90
bool operator!=(HashString const & a, HashString const & b)
{
	return !(a == b);
}

extern "C" const IID IID_IGameMap = {
	0x96F02EC7, 0x6FE8, 0x11D1, {0xB6, 0xFD, 0x00, 0xA0, 0x24, 0xDD, 0xAF, 0xD1}
};
