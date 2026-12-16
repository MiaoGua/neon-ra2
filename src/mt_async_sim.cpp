// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors

#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_async_sim.h"
#include "mt_interp.h"
#include "mt_render.h"
#include "mt_runtime.h"
#include "mt_stage_prof.h"

#include "_convert.h"
#include "_keyboar.h"
#include "_map.h"
#include "_surface.h"
#include "_tactica.h"
#include "_timer.h"
#include "_tooltip.h"
#include "_wsproto.h"
#include "_xmouse.h"
#include "bsurface.h"
#include "cctooltip.h"
#include "command.h"
#include "convert.h"
#include "dsurface.h"
#include "globals.h"
#include "goptions.h"
#include "gscreen.h"
#include "isotype.h"
#include "keyboard.h"
#include "lightcon.h"
#include "mouse.h"
#include "msgloop.h"
#include "planning.h"
#include "present_dxgi.h"
#include "scenario.h"
#include "scheme.h"
#include "session.h"
#include "surface.h"
#include "tactical.h"
#include "wsproto.h"
#include "wwmous.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <mmsystem.h>
#include <mutex>
#include <objbase.h>
#include <optional>
#include <thread>
#include <vector>
#include <windowsx.h>
#if defined(_M_X64) || defined(_M_IX86)
#include <emmintrin.h>
#endif

extern bool Chrono_Effect_Overrides_Display(void);
extern bool __fastcall Planning_Active(void);
extern int Ion_ChronoEffectStage;
extern int Session_WindowInputReplayMode;
extern void __fastcall UpdateHashPalLighting(int r, int g, int b, bool tint);
extern void Focus_Loss(void);
extern void Focus_Restore(void);
extern void Emergency_Exit(void);
extern void Execute_Command(char const * name);
extern Rect * Shell_TacticalCommandBarRect;
extern int SidebarWidth;
extern unsigned MainLoop_KeyboardScrollDirections;
extern int MainLoop_KeyboardScrollDistance;
extern float MainLoop_KeyboardScrollMultiplier;
extern bool GameInFocus;
extern bool InMainLoop;
extern int ReadyToQuit;
extern WWMouseClass * _Mouse;

namespace {

constexpr unsigned short HUD_KEY_COLOR = 0xF81Fu;
constexpr int PAN_HISTORY_MARGIN_X = 128;
constexpr int PAN_HISTORY_MARGIN_Y = 96;
constexpr UINT ASYNC_MSG_SYNTH_RIGHT_DRAG_END = WM_APP + 0x351u;

thread_local bool g_OnSimThread = false;
thread_local bool g_InsidePumpWait = false;
thread_local int g_PrimarySubframeComposeDepth = 0;
thread_local int g_TacticalPresentSubmitDepth = 0;
thread_local int g_BarrierInputReplayDepth = 0;
thread_local bool g_ReplayModifierOverrideActive = false;
thread_local std::uint8_t g_ReplayModifierOverrideMask = ASYNC_MOD_NONE;
thread_local bool g_SuppressUserMovieBreakout = false;

struct ScopedPrimarySubframeCompose {
	ScopedPrimarySubframeCompose(void) { ++g_PrimarySubframeComposeDepth; }
	~ScopedPrimarySubframeCompose(void) { --g_PrimarySubframeComposeDepth; }
};

struct ScopedBarrierInputReplay {
	ScopedBarrierInputReplay(void) { ++g_BarrierInputReplayDepth; }
	~ScopedBarrierInputReplay(void) { --g_BarrierInputReplayDepth; }
};

struct ScopedReplayModifierOverride {
	bool PrevActive;
	std::uint8_t PrevMask;
	explicit ScopedReplayModifierOverride(std::uint8_t mask)
		: PrevActive(g_ReplayModifierOverrideActive), PrevMask(g_ReplayModifierOverrideMask)
	{
		g_ReplayModifierOverrideActive = true;
		g_ReplayModifierOverrideMask = mask;
	}
	~ScopedReplayModifierOverride(void)
	{
		g_ReplayModifierOverrideActive = PrevActive;
		g_ReplayModifierOverrideMask = PrevMask;
	}
};

void Init_Sim_Thread_Baseline_FPU(void)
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

void Ensure_Sim_Thread_Chop_FPU(void)
{
#if defined(_MSC_VER) && defined(_M_IX86)
	unsigned cur_x87 = 0;
	unsigned cur_sse = 0;
	__control87_2(0, 0, &cur_x87, &cur_sse);
	unsigned applied = 0;
	if ((cur_x87 & _MCW_RC) != _RC_CHOP) {
		__control87_2(_RC_CHOP, _MCW_RC, &applied, nullptr);
	}
	if ((cur_sse & _MCW_RC) != _RC_CHOP) {
		__control87_2(_RC_CHOP, _MCW_RC, nullptr, &applied);
	}
#elif defined(_MSC_VER)
	if ((_controlfp(0, 0) & _MCW_RC) != _RC_CHOP) {
		_controlfp(_RC_CHOP, _MCW_RC);
	}
#endif
}

// Computes surface-local source bounds and true screen-space tactical/command-bar destinations.
void Compute_Subframe_Geometry(
	Rect const & tactical_rect,
	Rect const & tile_surface_rect,
	Rect const & composite_surface_rect,
	Rect const & visible_surface_rect,
	Rect const * cmd_bar_rect_ptr,
	bool sidebar_on_right,
	int sidebar_width,
	Rect & out_src_tac_rect,
	Rect & out_dest_tac_rect,
	int & out_replay_bias_x,
	Rect & out_src_cmd_bar_rect,
	Point2D & out_dest_cmd_bar_pos)
{
	Rect const common_src_bounds = Intersect(tile_surface_rect, composite_surface_rect);
	int const sidebar_pad = (!sidebar_on_right && sidebar_width > 0)
		? std::max(0, std::min(sidebar_width, visible_surface_rect.Width - composite_surface_rect.Width))
		: 0;

	Rect desired_src = tactical_rect;
	if (!sidebar_on_right && desired_src.X > 0 && (desired_src.X + desired_src.Width) > common_src_bounds.Width
		&& desired_src.Width <= common_src_bounds.Width) {
		desired_src.X = 0;
	}
	out_src_tac_rect = Intersect(desired_src, common_src_bounds);

	int const screen_tac_x = (!sidebar_on_right)
		? std::max(tactical_rect.X, out_src_tac_rect.X + sidebar_pad)
		: tactical_rect.X;
	out_dest_tac_rect = Intersect(
		Rect(screen_tac_x, out_src_tac_rect.Y, out_src_tac_rect.Width, out_src_tac_rect.Height),
		visible_surface_rect);
	if (out_dest_tac_rect.Width < out_src_tac_rect.Width) {
		out_src_tac_rect.Width = out_dest_tac_rect.Width;
	}
	if (out_dest_tac_rect.Height < out_src_tac_rect.Height) {
		out_src_tac_rect.Height = out_dest_tac_rect.Height;
	}
	out_replay_bias_x = out_dest_tac_rect.X - out_src_tac_rect.X;

	out_src_cmd_bar_rect = Rect(0, 0, 0, 0);
	out_dest_cmd_bar_pos = Point2D(0, 0);
	if (cmd_bar_rect_ptr != nullptr && cmd_bar_rect_ptr->Is_Valid()) {
		Rect src_bar = *cmd_bar_rect_ptr;
		if (!sidebar_on_right && src_bar.X > 0 && (src_bar.X + src_bar.Width) > composite_surface_rect.Width
			&& src_bar.Width <= composite_surface_rect.Width) {
			src_bar.X = 0;
		}
		out_src_cmd_bar_rect = Intersect(src_bar, composite_surface_rect);
		int const screen_bar_x = (!sidebar_on_right)
			? std::max(cmd_bar_rect_ptr->X, out_src_cmd_bar_rect.X + sidebar_pad)
			: cmd_bar_rect_ptr->X;
		out_dest_cmd_bar_pos = Point2D(screen_bar_x, out_src_cmd_bar_rect.Y);
	}
}

bool Present_Visible_Surface_Region(Surface & vis_surface, Rect const & dirty_rect)
{
	Rect const surf_bounds = vis_surface.Get_Rect();
	Rect const clipped = dirty_rect.Is_Valid() ? Intersect(dirty_rect, surf_bounds) : surf_bounds;
	if (!clipped.Is_Valid()) {
		return false;
	}
	void const * pixels = nullptr;
	int pitch = 0;
	{
		ScopedPrimarySubframeCompose suppress_unlock_present;
		pixels = vis_surface.Lock(Point2D(0, 0));
		if (pixels == nullptr) {
			return false;
		}
		pitch = vis_surface.Stride();
		vis_surface.Unlock();
	}
	if (ModernPresenter::Active_Backend() == ModernPresenter::Backend::None) {
		return false;
	}
	RECT win_dirty{
		clipped.X,
		clipped.Y,
		clipped.X + clipped.Width,
		clipped.Y + clipped.Height};
	return ModernPresenter::Present(pixels, pitch, &win_dirty);
}

class TrackedHudSurface final : public DSurface
{
	mutable bool Touched{false};
	mutable bool InternalAccess{false};

public:
	TrackedHudSurface(int w, int h) : DSurface(w, h) {}

	void Reset_Touched(void) const noexcept { Touched = false; }
	bool Was_Touched(void) const noexcept { return Touched; }

	struct InternalScope {
		TrackedHudSurface const & Target;
		bool const Previous;

		explicit InternalScope(TrackedHudSurface const & target) noexcept
			: Target(target), Previous(target.InternalAccess)
		{
			Target.InternalAccess = true;
		}
		~InternalScope(void) { Target.InternalAccess = Previous; }
		InternalScope(InternalScope const &) = delete;
		InternalScope & operator=(InternalScope const &) = delete;
	};

	void * Lock(Point2D point = Point2D(0, 0)) const override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Lock(point);
	}

	bool Blit_From(Rect const & dclip, Rect const & dest, Surface const & source,
		Rect const & sclip, Rect const & src, bool trans = false, bool unknown = true) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Blit_From(dclip, dest, source, sclip, src, trans, unknown);
	}

	bool Blit_From(Rect const & dest, Surface const & source, Rect const & src,
		bool trans = false, bool unknown = true) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Blit_From(dest, source, src, trans, unknown);
	}

	bool Blit_From(Surface const & source, bool trans = false, bool unknown = true) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Blit_From(source, trans, unknown);
	}

	bool Fill_Rect(Rect const & rect, int color) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Fill_Rect(rect, color);
	}

	bool Fill_Rect(Rect const & clip, Rect const & rect, int color) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Fill_Rect(clip, rect, color);
	}

	bool Fill(int color) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Fill(color);
	}

	bool Fill_Rect_Trans(Rect const & rect, RGBClass const & color, unsigned int opacity) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Fill_Rect_Trans(rect, color, opacity);
	}

	bool Draw_Ellipse(Point2D point, int radius_x, int radius_y, Rect clip, int color) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Draw_Ellipse(point, radius_x, radius_y, clip, color);
	}

	bool Put_Pixel(Point2D const & point, int color) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Put_Pixel(point, color);
	}

	bool Put_Pixel_Clip(Point2D const & point, int color, Rect const & rect) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Put_Pixel_Clip(point, color, rect);
	}

	bool Draw_Line(Point2D const & start, Point2D const & end, int color) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Draw_Line(start, end, color);
	}

	bool Draw_Line(Rect const & clip, Point2D const & start, Point2D const & end, int color) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Draw_Line(clip, start, end, color);
	}

	bool Draw_Depth_Shaded_Line(Rect const & clip, Point2D const & start, Point2D const & end,
		unsigned color, int start_depth, int end_depth, bool write_depth = false) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Draw_Depth_Shaded_Line(clip, start, end, color, start_depth, end_depth, write_depth);
	}

	bool Draw_Depth_Glow_Line(Rect const & clip, Point2D const & start, Point2D const & end,
		int glow_strength, int start_depth, int end_depth, bool write_depth = false) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Draw_Depth_Glow_Line(clip, start, end, glow_strength, start_depth, end_depth, write_depth);
	}

	bool Draw_Depth_Antialiased_Line(Rect const & clip, Point2D const & start, Point2D const & end,
		RGBClass & color, int start_depth, int end_depth, bool write_depth,
		bool blend_red, bool blend_green, bool blend_blue, float intensity) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Draw_Depth_Antialiased_Line(clip, start, end, color, start_depth, end_depth,
			write_depth, blend_red, blend_green, blend_blue, intensity);
	}

	bool DrawRGBMultiplyingLine(Rect const & clip, Point2D const & start, Point2D const & end,
		RGBClass const & color, float intensity, int start_depth, int end_depth) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::DrawRGBMultiplyingLine(clip, start, end, color, intensity, start_depth, end_depth);
	}

	bool Plot_Line(Rect const & area, Point2D & start, Point2D & end, void (*drawer_callback)(Point2D const &)) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Plot_Line(area, start, end, drawer_callback);
	}

	int Draw_Dashed_Line(Point2D const & start, Point2D const & end, unsigned color, bool pattern[], int offset) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Draw_Dashed_Line(start, end, color, pattern, offset);
	}

	int Draw_Masked_Dashed_Line(Point2D const & start, Point2D const & end, unsigned color,
		bool pattern[], int offset, bool draw_on_zero_alpha) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Draw_Masked_Dashed_Line(start, end, color, pattern, offset, draw_on_zero_alpha);
	}

	bool Draw_Masked_Line(Point2D const & start, Point2D const & end, unsigned color, bool draw_on_zero_alpha) override
	{
		if (!InternalAccess) Touched = true;
		return DSurface::Draw_Masked_Line(start, end, color, draw_on_zero_alpha);
	}

	bool Draw_Rect(Rect const & rect, int color) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Draw_Rect(rect, color);
	}

	bool Draw_Rect(Rect const & clip, Rect const & rect, int color) override
	{
		if (!InternalAccess) Touched = true;
		return XSurface::Draw_Rect(clip, rect, color);
	}
};

struct HudPatchSpan {
	std::int16_t Y{0};
	std::int16_t X{0};
	std::uint16_t Len{0};
	bool WorldAnchored{false};
	std::uint32_t PixelOffset{0};
};

struct HudStrip {
	std::vector<HudPatchSpan> Spans;
	std::vector<std::uint16_t> Pixels;
};

struct AsyncPanHistoryCache {
	int TacWidth{0};
	int TacHeight{0};
	int CacheWidth{0};
	int CacheHeight{0};
	Point2D AnchoredTacPixel{0, 0};
	bool Valid{false};
	std::vector<std::uint16_t> Pixels;
	std::vector<std::uint16_t> ShiftScratch;
	Surface const * CachedTilePtr{nullptr};
	std::uint64_t CachedTileAllocId{0};
	std::uint64_t CachedTileGen{0};

	void Clear(void)
	{
		Valid = false;
		CachedTilePtr = nullptr;
		CachedTileAllocId = 0;
		CachedTileGen = 0;
	}

	void Update_From_Tile_Surface(Surface & tile_surf, Rect const & src_tac_rect, Point2D const & tac_pixel,
		bool skip_if_unchanged, std::uint64_t tile_gen)
	{
		Rect const area = Intersect(src_tac_rect, tile_surf.Get_Rect());
		if (!area.Is_Valid() || tile_surf.Bytes_Per_Pixel() != 2) {
			Clear();
			return;
		}
		std::uint64_t const alloc_id = MT_Get_Surface_Alloc_Id(&tile_surf);
		if (skip_if_unchanged && Valid && TacWidth == area.Width && TacHeight == area.Height
			&& AnchoredTacPixel == tac_pixel && CachedTilePtr == &tile_surf
			&& CachedTileAllocId == alloc_id && CachedTileGen == tile_gen) {
			MTStageProf::Add_Counter(MTProfCounter::PanHistorySkipped);
			return;
		}
		int const cw = area.Width + PAN_HISTORY_MARGIN_X * 2;
		int const ch = area.Height + PAN_HISTORY_MARGIN_Y * 2;
		bool need_full_clear = !Valid || TacWidth != area.Width || TacHeight != area.Height;

		if (CacheWidth != cw || CacheHeight != ch) {
			TacWidth = area.Width;
			TacHeight = area.Height;
			CacheWidth = cw;
			CacheHeight = ch;
			Pixels.assign(static_cast<std::size_t>(cw) * ch, 0u);
			ShiftScratch.resize(Pixels.size());
			need_full_clear = true;
		}

		if (!need_full_clear) {
			int const dx = tac_pixel.X - AnchoredTacPixel.X;
			int const dy = tac_pixel.Y - AnchoredTacPixel.Y;
			if (std::abs(dx) >= cw || std::abs(dy) >= ch || std::abs(dx) > 256 || std::abs(dy) > 256) {
				std::fill(Pixels.begin(), Pixels.end(), static_cast<std::uint16_t>(0));
			} else if (dx != 0 || dy != 0) {
				int const copy_w = cw - std::abs(dx);
				int const src_x = (dx > 0) ? dx : 0;
				int const dst_x = (dx < 0) ? -dx : 0;
				MTRuntime::Render_Parallel_For(ch, 32, [&](int y0, int y1, int) {
					for (int y = y0; y < y1; ++y) {
						auto * dst = ShiftScratch.data() + static_cast<std::size_t>(y) * cw;
						int const sy = y + dy;
						if (sy < 0 || sy >= ch) {
							std::fill(dst, dst + cw, static_cast<std::uint16_t>(0));
							continue;
						}
						std::fill(dst, dst + dst_x, static_cast<std::uint16_t>(0));
						std::memcpy(dst + dst_x,
							Pixels.data() + static_cast<std::size_t>(sy) * cw + src_x,
							static_cast<std::size_t>(copy_w) * sizeof(std::uint16_t));
						std::fill(dst + dst_x + copy_w, dst + cw, static_cast<std::uint16_t>(0));
					}
				});
				Pixels.swap(ShiftScratch);
			}
		} else {
			std::fill(Pixels.begin(), Pixels.end(), static_cast<std::uint16_t>(0));
		}

		void const * src_ptr = tile_surf.Lock(area.Top_Left());
		if (src_ptr == nullptr) {
			Clear();
			return;
		}
		int const src_pitch = tile_surf.Stride();
		auto const * src_bytes = static_cast<unsigned char const *>(src_ptr);
		auto copy_rows = [&](int y0, int y1, int) {
			for (int y = y0; y < y1; ++y) {
				std::memcpy(
					Pixels.data() + static_cast<std::size_t>(PAN_HISTORY_MARGIN_Y + y) * cw + PAN_HISTORY_MARGIN_X,
					src_bytes + static_cast<std::ptrdiff_t>(y) * src_pitch,
					static_cast<std::size_t>(area.Width) * sizeof(std::uint16_t));
			}
		};
		if (area.Height >= 32 && static_cast<std::size_t>(area.Width) * area.Height >= 131072) {
			MTRuntime::Render_Parallel_For(area.Height, 32, copy_rows);
		} else {
			copy_rows(0, area.Height, 0);
		}
		tile_surf.Unlock();
		MTStageProf::Add_Counter(MTProfCounter::PanHistoryCopied);
		AnchoredTacPixel = tac_pixel;
		CachedTilePtr = &tile_surf;
		CachedTileAllocId = alloc_id;
		CachedTileGen = tile_gen;
		Valid = true;
	}

	bool Blit_Shifted_To_Surface(Surface & dest_surf, Rect const & dest_rect, int cam_dx, int cam_dy) const
	{
		if (!Valid || !dest_rect.Is_Valid() || dest_surf.Bytes_Per_Pixel() != 2) {
			return false;
		}
		Rect const clipped_dest = Intersect(dest_rect, dest_surf.Get_Rect());
		if (!clipped_dest.Is_Valid()) {
			return false;
		}
		int const bias_x = clipped_dest.X - dest_rect.X;
		int const bias_y = clipped_dest.Y - dest_rect.Y;
		int const src_x0 = PAN_HISTORY_MARGIN_X + cam_dx + bias_x;
		int const src_y0 = PAN_HISTORY_MARGIN_Y + cam_dy + bias_y;

		void * dst_ptr = dest_surf.Lock(clipped_dest.Top_Left());
		if (dst_ptr == nullptr) {
			return false;
		}
		int const dst_pitch = dest_surf.Stride();
		auto * dst_bytes = static_cast<unsigned char *>(dst_ptr);
		int const w = clipped_dest.Width;
		int const h = clipped_dest.Height;
		int const cw = CacheWidth;
		int const ch = CacheHeight;
		std::uint16_t const * const cache_px = Pixels.data();

		MTRuntime::Render_Parallel_For(h, 32, [&](int y0, int y1, int) {
			for (int y = y0; y < y1; ++y) {
				auto * out_row = reinterpret_cast<std::uint16_t *>(dst_bytes + static_cast<std::ptrdiff_t>(y) * dst_pitch);
				int const sy = src_y0 + y;
				if (sy < 0 || sy >= ch) {
					std::memset(out_row, 0, static_cast<std::size_t>(w) * sizeof(std::uint16_t));
					continue;
				}
				int copy_x0 = 0;
				int copy_x1 = w;
				if (src_x0 < 0) {
					copy_x0 = std::min(w, -src_x0);
					std::memset(out_row, 0, static_cast<std::size_t>(copy_x0) * sizeof(std::uint16_t));
				}
				if (src_x0 + w > cw) {
					copy_x1 = std::max(copy_x0, cw - src_x0);
					if (copy_x1 < w) {
						std::memset(out_row + copy_x1, 0, static_cast<std::size_t>(w - copy_x1) * sizeof(std::uint16_t));
					}
				}
				if (copy_x1 > copy_x0) {
					std::memcpy(
						out_row + copy_x0,
						cache_px + static_cast<std::size_t>(sy) * cw + (src_x0 + copy_x0),
						static_cast<std::size_t>(copy_x1 - copy_x0) * sizeof(std::uint16_t));
				}
			}
		});

		dest_surf.Unlock();
		return true;
	}
};

struct CommandBarStripCache {
	int Width{0};
	int Height{0};
	std::uint64_t CapturedGeneration{0};
	bool Valid{false};
	std::vector<std::uint16_t> Pixels;

	void Capture(Surface & src, Rect const & src_rect, std::uint64_t generation)
	{
		if (!src_rect.Is_Valid() || src.Bytes_Per_Pixel() != 2) {
			return;
		}
		Rect const area = Intersect(src_rect, src.Get_Rect());
		if (!area.Is_Valid()) {
			return;
		}
		ScopedPrimarySubframeCompose suppress_read_only_present;
		void const * ptr = src.Lock(area.Top_Left());
		if (ptr == nullptr) {
			return;
		}
		Width = area.Width;
		Height = area.Height;
		Pixels.resize(static_cast<std::size_t>(Width) * Height);
		int const pitch = src.Stride();
		auto const * bytes = static_cast<unsigned char const *>(ptr);
		for (int r = 0; r < Height; ++r) {
			std::memcpy(
				Pixels.data() + static_cast<std::size_t>(r) * Width,
				bytes + static_cast<std::ptrdiff_t>(r) * pitch,
				static_cast<std::size_t>(Width) * sizeof(std::uint16_t));
		}
		src.Unlock();
		CapturedGeneration = generation;
		Valid = true;
	}

	bool Stamp(Surface & dest, int dest_x, int dest_y) const
	{
		if (!Valid || Width <= 0 || Height <= 0 || dest.Bytes_Per_Pixel() != 2) {
			return false;
		}
		Rect const desired(dest_x, dest_y, Width, Height);
		Rect const area = Intersect(desired, dest.Get_Rect());
		if (!area.Is_Valid() || area != desired) {
			return false;
		}
		ScopedPrimarySubframeCompose suppress_compose_present;
		void * ptr = dest.Lock(area.Top_Left());
		if (ptr == nullptr) {
			return false;
		}
		int const pitch = dest.Stride();
		auto * bytes = static_cast<unsigned char *>(ptr);
		for (int r = 0; r < area.Height; ++r) {
			std::memcpy(
				bytes + static_cast<std::ptrdiff_t>(r) * pitch,
				Pixels.data() + static_cast<std::size_t>(r) * Width,
				static_cast<std::size_t>(area.Width) * sizeof(std::uint16_t));
		}
		dest.Unlock();
		return true;
	}
};

struct OptionBFallbackCache {
	int Width{0};
	int Height{0};
	std::uint64_t CapturedGeneration{0};
	Point2D AnchoredTacPixel{0, 0};
	bool Valid{false};
	std::vector<std::uint16_t> Pixels;

	void Capture(Surface & src, Rect const & rect, std::uint64_t generation, Point2D const & tac_pixel)
	{
		if (!rect.Is_Valid() || src.Bytes_Per_Pixel() != 2) {
			Valid = false;
			return;
		}
		Rect const area = Intersect(rect, src.Get_Rect());
		if (!area.Is_Valid()) {
			Valid = false;
			return;
		}
		ScopedPrimarySubframeCompose suppress_read_only_present;
		void const * ptr = src.Lock(area.Top_Left());
		if (ptr == nullptr) {
			Valid = false;
			return;
		}
		Width = area.Width;
		Height = area.Height;
		Pixels.resize(static_cast<std::size_t>(Width) * Height);
		int const pitch = src.Stride();
		auto const * bytes = static_cast<unsigned char const *>(ptr);
		MTRuntime::Render_Parallel_For(Height, 32, [&](int y0, int y1, int) {
			for (int r = y0; r < y1; ++r) {
				std::memcpy(
					Pixels.data() + static_cast<std::size_t>(r) * Width,
					bytes + static_cast<std::ptrdiff_t>(r) * pitch,
					static_cast<std::size_t>(Width) * sizeof(std::uint16_t));
			}
		});
		src.Unlock();
		CapturedGeneration = generation;
		AnchoredTacPixel = tac_pixel;
		Valid = true;
	}

	bool Blit_Shifted(Surface & dest, Rect const & dest_rect, int cam_dx, int cam_dy) const
	{
		if (!Valid || Width <= 0 || Height <= 0 || dest.Bytes_Per_Pixel() != 2) {
			return false;
		}
		Rect const clipped = Intersect(dest_rect, dest.Get_Rect());
		if (!clipped.Is_Valid()) {
			return false;
		}
		int const bias_x = clipped.X - dest_rect.X;
		int const bias_y = clipped.Y - dest_rect.Y;
		int const src_x0 = cam_dx + bias_x;
		int const src_y0 = cam_dy + bias_y;

		void * ptr = dest.Lock(clipped.Top_Left());
		if (ptr == nullptr) {
			return false;
		}
		int const pitch = dest.Stride();
		auto * dst_bytes = static_cast<unsigned char *>(ptr);
		int const w = clipped.Width;
		int const h = clipped.Height;
		int const sw = Width;
		int const sh = Height;
		std::uint16_t const * const src_px = Pixels.data();

		MTRuntime::Render_Parallel_For(h, 32, [&](int y0, int y1, int) {
			for (int y = y0; y < y1; ++y) {
				auto * out_row = reinterpret_cast<std::uint16_t *>(dst_bytes + static_cast<std::ptrdiff_t>(y) * pitch);
				int const sy = src_y0 + y;
				if (sy < 0 || sy >= sh) {
					std::memset(out_row, 0, static_cast<std::size_t>(w) * sizeof(std::uint16_t));
					continue;
				}
				int cx0 = 0;
				int cx1 = w;
				if (src_x0 < 0) {
					cx0 = std::min(w, -src_x0);
					std::memset(out_row, 0, static_cast<std::size_t>(cx0) * sizeof(std::uint16_t));
				}
				if (src_x0 + w > sw) {
					cx1 = std::max(cx0, sw - src_x0);
					if (cx1 < w) {
						std::memset(out_row + cx1, 0, static_cast<std::size_t>(w - cx1) * sizeof(std::uint16_t));
					}
				}
				if (cx1 > cx0) {
					std::memcpy(
						out_row + cx0,
						src_px + static_cast<std::size_t>(sy) * sw + (src_x0 + cx0),
						static_cast<std::size_t>(cx1 - cx0) * sizeof(std::uint16_t));
				}
			}
		});
		dest.Unlock();
		return true;
	}
};

struct PaletteTintCall {
	int R{0};
	int G{0};
	int B{0};
	bool Tint{false};
};

struct PendingPaletteTintState {
	std::mutex Mutex;
	std::vector<PaletteTintCall> Queue;
};

struct RawWinMessage {
	HWND Hwnd{nullptr};
	UINT Message{0};
	WPARAM WParam{0};
	LPARAM LParam{0};
};

enum class AsyncInputEntryKind : std::uint8_t {
	Map,
	Wheel,
	Key
};

enum class SubframePresentOutcome : std::uint8_t {
	Failed = 0,
	Presented = 1,
	Queued = 2,
	Skipped = 3
};

struct AsyncEmergencyExitUnwind {
	int ExitCode{0};
};

struct AsyncInputEntry {
	AsyncInputEntryKind Kind{AsyncInputEntryKind::Map};
	AsyncMapQueuedMessage MapEv{};
	RawWinMessage KeyEv{};
	std::uint8_t ModifierMask{ASYNC_MOD_NONE};
};

struct LatchedLoanWorldState {
	bool IgnoreInput{false};
	bool DebugMap{false};
	bool HasCameraBounds{false};
	int ClampXMin{0};
	int ClampXMax{0};
	int ClampYMin{0};
	int ClampYMax{0};
	int ScrollRate{3};
};

struct SimHostState {
	std::mutex LifecycleMutex;
	std::mutex CheckpointMutex;
	std::thread SimThread;
	bool ThreadStarted{false};

	HANDLE SimInitDoneEvent{nullptr};
	HANDLE SimStartEvent{nullptr};
	HANDLE SimDoneEvent{nullptr};
	HANDLE MainThreadCallEvent{nullptr};
	HANDLE MainThreadCallDoneEvent{nullptr};

	std::atomic<bool> StopRequested{false};
	std::atomic<bool> ComReady{false};
	std::atomic<DWORD> MainThreadId{0};
	std::atomic<DWORD> SimThreadId{0};

	std::atomic<bool> AsyncTickInFlight{false};
	std::atomic<bool> SyncDelayLoanActive{false};
	std::atomic<bool> SimTickDone{false};
	std::atomic<bool> SimPausedForCheckpoint{false};
	std::atomic<int> ActiveCheckpointDepth{0};
	std::atomic<bool> LastTickAsync{false};
	std::atomic<bool> ForceAsyncForTest{false};

	std::atomic<bool> DeferredClosePending{false};
	std::atomic<HWND> DeferredCloseHwnd{nullptr};
	std::atomic<bool> DeferredWindowDestroyPending{false};
	std::atomic<bool> DeferredEmergencyExitPending{false};
	std::atomic<bool> DeferredExitProcessPending{false};
	std::atomic<int> DeferredExitProcessCode{0};
	std::atomic<bool> DeferredRuntimeShutdownPending{false};
	std::atomic<bool> DeferredHostShutdownPending{false};
	std::atomic<bool> TerminalShutdownRequested{false};
	std::atomic<int> ModalLoopScopeDepth{0};
	std::atomic<bool> OsModalSizeMoveActive{false};
	MTSimHost::DeferredCloseTestFn DeferredCloseTestHandler{nullptr};
	void * DeferredCloseTestCtx{nullptr};
	MTSimHost::EmergencyExitTestFn EmergencyExitTestHandler{nullptr};
	void * EmergencyExitTestCtx{nullptr};
	MTSimHost::TerminalExitTestFn TerminalExitTestHandler{nullptr};
	void * TerminalExitTestCtx{nullptr};
	MTSimHost::CallbackFn FallbackRetryTestHandler{nullptr};
	void * FallbackRetryTestCtx{nullptr};

	MTSimHost::CallbackFn CurrentLogicFn{nullptr};
	void * CurrentLogicCtx{nullptr};
	std::exception_ptr CapturedSimException{nullptr};

	std::atomic<bool> MainCallPending{false};
	MTSimHost::CallbackFn PendingMainFn{nullptr};
	void * PendingMainCtx{nullptr};
	std::exception_ptr CapturedMainException{nullptr};

	PendingPaletteTintState PaletteTint;
	std::atomic<bool> PendingTacticalRedraw{false};
	std::atomic<int> PendingFocusState{-1};

	LONGLONG QpcFreq{0};
	LONGLONG SnapshotTimestampQpc{0};
	LONGLONG LastTickStartQpc{0};
	LONGLONG NextSubframeQpc{0};
	LONGLONG LastCameraUpdateQpc{0};
	double EwmaTickMs{33.333};
	double EwmaSimMs{16.0};
	double EwmaSubframeMs{4.0};
	LONGLONG SimLoanStartQpc{0};
	bool TickPresentedAtLeastOnce{true};

	bool CommittedRenderActive{false};
	bool BackgroundPassReported{false};
	bool BackgroundTileModified{true};
	bool BackgroundCameraScrolled{false};
	int CameraScrolledRecently{0};
	bool PanHistoryDeferred{false};
	std::uint64_t TileModifiedGeneration{1};
	bool InCommittedRenderBracket{false};
	bool OptionAArmedThisRender{false};
	bool OptionAActiveForLoan{false};
	bool SuppressCurrentCommittedBlit{false};
	bool CompositeMaterializedThisRender{false};
	bool MaterializedCompositeHasCmdBar{true};
	bool MaterializedCompositeRestoredFromCache{false};
	Surface const * MaterializedCompositePtr{nullptr};
	std::uint64_t MaterializedCompositeAllocId{0};
	std::uint64_t MaterializedRenderGeneration{0};
	std::uint64_t CommittedRenderGeneration{0};
	bool InFallbackRenderRetry{false};
	int DirectRenderDepth{0};
	double CapturedZoomFactor{1.0};
	Rect LatestSubmittedTacticalRect{0, 0, 0, 0};
	Rect PendingTacticalScreenRect{0, 0, 0, 0};

	std::uint64_t PresenterLastSubmitSeq{0};
	std::uint64_t PresenterQueuedSubmitSeq{0};
	std::uint64_t LastTacticalAttemptStagedSeq{0};
	bool PresenterBatchQueued{false};
	bool PresenterLastFlushOk{false};
	bool PresenterLastFlushSkipped{false};
	bool LastCommittedBlitQueuedOrOk{false};
	bool CommittedWaitingForBatchFlush{false};
	std::uint64_t CommittedWaitingSubmitSeq{0};
	bool CommittedBackendPresentSucceeded{false};
	bool PendingBatchPresentActive{false};
	bool PendingBatchIsSubframe{false};
	std::uint64_t PendingBatchGeneration{0};
	std::uint64_t PendingBatchSubmitSeq{0};
	Point2D PendingBatchTacPixel{0, 0};
	float PendingBatchAlpha{-1.0f};
	Point2D PendingBatchCamDelta{999999, 999999};
	Rect PendingBatchBandRect{-1, -1, -1, -1};
	Point2D PendingBatchCursorPt{-9999, -9999};

	bool RetainedSubmitActive{false};
	bool RetainedSubmitIsSubframe{false};
	bool RetainedSubmitWasSkipped{false};
	std::uint64_t RetainedSubmitGeneration{0};
	std::uint64_t RetainedSubmitSeq{0};
	Point2D RetainedSubmitTacPixel{0, 0};
	float RetainedSubmitAlpha{-1.0f};
	Point2D RetainedSubmitCamDelta{999999, 999999};
	Rect RetainedSubmitBandRect{-1, -1, -1, -1};
	Point2D RetainedSubmitCursorPt{-9999, -9999};

	Rect CapturedTacticalRect{0, 0, 0, 0};
	int CapturedScreenX{0};
	int CapturedScreenY{0};
	Rect CapturedSrcTacticalRect{0, 0, 0, 0};
	Rect CapturedDestTacticalRect{0, 0, 0, 0};
	int ReplayBiasX{0};
	Rect CapturedSrcCmdBarRect{0, 0, 0, 0};
	Point2D CapturedDestCmdBarPos{0, 0};
	bool StampCommandBarOnSubframe{false};
	Surface const * CapturedVisiblePtr{nullptr};
	std::uint64_t CapturedVisibleAllocId{0};
	Rect CapturedVisibleRect{0, 0, 0, 0};
	Surface const * CapturedCompositePtr{nullptr};
	std::uint64_t CapturedCompositeAllocId{0};
	Rect CapturedCompositeRect{0, 0, 0, 0};
	Surface const * CapturedTilePtr{nullptr};
	std::uint64_t CapturedTileAllocId{0};

	std::unique_ptr<DSurface> SubframeCompose;
	int SubframeComposeW{0};
	int SubframeComposeH{0};
	std::unique_ptr<TrackedHudSurface> HudScratch;
	int HudScratchW{0};
	int HudScratchH{0};
	std::vector<HudStrip> HudStrips;
	std::vector<HudPatchSpan> HudSpans;
	std::vector<std::uint16_t> HudPixels;

	AsyncPanHistoryCache PanHistory;
	CommandBarStripCache CommandBarStrip;
	OptionBFallbackCache OptionBFallback;

	Point2D SnapshotTacticalCoord{0, 0};
	Point2D SnapshotTacPixel{0, 0};
	Point2D DisplayedTacPixel{0, 0};
	Point2D LoanStartTacticalCoord{0, 0};
	Point2D LoanStartTacPixel{0, 0};
	Point2D LiveTacticalCoord{0, 0};
	Point2D LiveTacPixel{0, 0};
	double CameraFracX{0.0};
	double CameraFracY{0.0};
	bool IntegratedKeyboardScroll{false};
	bool CameraTeleportLocked{false};

	LatchedLoanWorldState LatchedWorld;

	float LastPresentedAlpha{-1.0f};
	Point2D LastPresentedCamDelta{999999, 999999};
	Rect LastPresentedBandRect{-1, -1, -1, -1};
	Point2D LastPresentedCursorPt{-9999, -9999};
	void const * LastPresentedCursorImage{nullptr};
	int LastPresentedCursorFrame{-1};

	Rect ActiveInputTacticalRect{0, 0, 0, 0};
	std::vector<AsyncInputEntry> AsyncInputQueue;
	std::vector<RawWinMessage> AsyncTransportQueue;
	bool SuppressSelfReleaseCaptureChanged{false};
	bool ForcedInputLockForTest{false};
	bool SimulatedModifiersEnabled{false};
	std::uint8_t SimulatedModifierMask{ASYNC_MOD_NONE};
	std::uint8_t LiveModifierSideState{0};
	std::uint8_t LiveModifierExplicitSides{0};

	Point2D PersistedLeftPressWorld{0, 0};
	bool HavePersistedLeftPressWorld{false};

	struct BandPreviewState {
		bool LeftDown{false};
		bool BandActive{false};
		Point2D StartWorldPixel{0, 0};
		Point2D CurrentScreenPt{0, 0};
	} BandState;

	struct RightDragPreviewState {
		bool RightDown{false};
		bool Dragged{false};
		Point2D PressScreenPt{0, 0};
		Point2D CurrentScreenPt{0, 0};
	} RightDragState;

	LONGLONG Now_Qpc(void)
	{
		if (QpcFreq <= 0) {
			LARGE_INTEGER freq;
			QueryPerformanceFrequency(&freq);
			QpcFreq = (freq.QuadPart > 0) ? freq.QuadPart : 1000000LL;
		}
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		return now.QuadPart;
	}

	void Latch_World_State_On_Main_Thread(void)
	{
		LatchedWorld.IgnoreInput = IgnoreInput || (Scen != nullptr && Scen->IsInputLocked);
		LatchedWorld.DebugMap = Debug_Map;
		LatchedWorld.ScrollRate = Options.ScrollRate;
		if (TacticalActive && TacticalMap != nullptr && TacticalRect.Is_Valid()) {
			int const xmin = TacticalRect.Width / 2 - (60 >> 1) * (Map.PlayRect.Width - 2 * Map.LocalRect.X);
			int const xmax = xmin + 60 * Map.LocalRect.Width - TacticalRect.Width;
			int const ymin = TacticalRect.Height / 2 + (30 >> 1) * (Map.PlayRect.Width + 2 * Map.LocalRect.Y - 5);
			int const ymax = ymin + 30 * (2 * Map.LocalRect.Height + 9) / 2 - TacticalRect.Height;
			LatchedWorld.ClampXMin = xmin;
			LatchedWorld.ClampXMax = xmax;
			LatchedWorld.ClampYMin = ymin;
			LatchedWorld.ClampYMax = ymax;
			LatchedWorld.HasCameraBounds = true;
		} else {
			LatchedWorld.HasCameraBounds = false;
		}
	}

	Point2D Clamp_Live_Tactical_Coord(Point2D const & candidate) const
	{
		if (!LatchedWorld.HasCameraBounds || LatchedWorld.DebugMap) {
			return candidate;
		}
		Point2D clamped = candidate;
		if (clamped.Y < LatchedWorld.ClampYMin) {
			clamped.Y = LatchedWorld.ClampYMin;
		} else if (clamped.Y > LatchedWorld.ClampYMax) {
			clamped.Y = LatchedWorld.ClampYMax;
		}
		if (clamped.X < LatchedWorld.ClampXMin) {
			clamped.X = LatchedWorld.ClampXMin;
		} else if (clamped.X > LatchedWorld.ClampXMax) {
			clamped.X = LatchedWorld.ClampXMax;
		}
		return clamped;
	}

	bool Has_Pending_Teardown(void) const
	{
		return DeferredClosePending.load(std::memory_order_acquire)
			|| DeferredWindowDestroyPending.load(std::memory_order_acquire)
			|| DeferredEmergencyExitPending.load(std::memory_order_acquire)
			|| DeferredExitProcessPending.load(std::memory_order_acquire);
	}

	bool Is_Input_Locked_Now(void) const
	{
		if (ForcedInputLockForTest) {
			return true;
		}
		if (!AsyncTickInFlight.load(std::memory_order_acquire)
			|| ActiveCheckpointDepth.load(std::memory_order_acquire) > 0
			|| SimPausedForCheckpoint.load(std::memory_order_acquire)) {
			return IgnoreInput || (Scen != nullptr && Scen->IsInputLocked);
		}
		return LatchedWorld.IgnoreInput;
	}

	void Bind_Captured_Surfaces(void)
	{
		CapturedVisiblePtr = VisibleSurface;
		CapturedVisibleAllocId = MT_Get_Surface_Alloc_Id(VisibleSurface);
		CapturedVisibleRect = (VisibleSurface != nullptr) ? VisibleSurface->Get_Rect() : Rect(0, 0, 0, 0);
		CapturedCompositePtr = CompositeSurface;
		CapturedCompositeAllocId = MT_Get_Surface_Alloc_Id(CompositeSurface);
		CapturedCompositeRect = (CompositeSurface != nullptr) ? CompositeSurface->Get_Rect() : Rect(0, 0, 0, 0);
		CapturedTilePtr = TileSurface;
		CapturedTileAllocId = MT_Get_Surface_Alloc_Id(TileSurface);
		CapturedTacticalRect = TacticalRect;
		CapturedScreenX = Map.ScreenX;
		CapturedScreenY = Map.ScreenY;
		CapturedZoomFactor = (TacticalMap != nullptr) ? TacticalMap->ZoomFactor : 1.0;
	}

	bool Captured_Visible_Matches(void) const
	{
		return VisibleSurface != nullptr
			&& VisibleSurface == CapturedVisiblePtr
			&& MT_Get_Surface_Alloc_Id(VisibleSurface) == CapturedVisibleAllocId;
	}

	bool Captured_Composite_Matches(void) const
	{
		return CompositeSurface != nullptr
			&& CompositeSurface == CapturedCompositePtr
			&& MT_Get_Surface_Alloc_Id(CompositeSurface) == CapturedCompositeAllocId;
	}

	bool Captured_Tile_Matches(void) const
	{
		return TileSurface != nullptr
			&& TileSurface == CapturedTilePtr
			&& MT_Get_Surface_Alloc_Id(TileSurface) == CapturedTileAllocId;
	}

	void Arm_Retained_Submit(
		bool is_subframe,
		std::uint64_t generation,
		std::uint64_t submit_seq,
		Point2D const & tac_px,
		float alpha = -1.0f,
		Point2D const & cam_delta = Point2D(999999, 999999),
		Rect const & band_rect = Rect(-1, -1, -1, -1),
		Point2D const & cursor_pt = Point2D(-9999, -9999),
		bool was_skipped = false)
	{
		if (submit_seq == 0) {
			return;
		}
		RetainedSubmitActive = true;
		RetainedSubmitIsSubframe = is_subframe;
		RetainedSubmitWasSkipped = was_skipped;
		RetainedSubmitGeneration = generation;
		RetainedSubmitSeq = submit_seq;
		RetainedSubmitTacPixel = tac_px;
		RetainedSubmitAlpha = alpha;
		RetainedSubmitCamDelta = cam_delta;
		RetainedSubmitBandRect = band_rect;
		RetainedSubmitCursorPt = cursor_pt;
	}

	void Clear_Retained_Submit(void)
	{
		RetainedSubmitActive = false;
		RetainedSubmitWasSkipped = false;
		RetainedSubmitSeq = 0;
	}

	void Discard_Pending_Main_Thread_Effects(void)
	{
		{
			std::lock_guard<std::mutex> lock(PaletteTint.Mutex);
			PaletteTint.Queue.clear();
		}
		PendingFocusState.store(-1, std::memory_order_release);
		PendingTacticalRedraw.store(false, std::memory_order_release);
		if (!g_OnSimThread) {
			AsyncInputQueue.clear();
			AsyncTransportQueue.clear();
		}
	}

	bool Is_World_Owned_By_Main_Thread(void) const
	{
		return !AsyncTickInFlight.load(std::memory_order_acquire)
			|| SimPausedForCheckpoint.load(std::memory_order_acquire);
	}

	bool Is_Current_View_Compatible_With_Captured(void) const
	{
		if (Has_Pending_Teardown()
			|| !Is_World_Owned_By_Main_Thread()
			|| !TacticalActive
			|| TacticalMap == nullptr
			|| Chrono_Effect_Overrides_Display()
			|| Ion_ChronoEffectStage != 0
			|| CompositeSurface == nullptr
			|| !CapturedCompositeRect.Is_Valid()
			|| !CapturedSrcTacticalRect.Is_Valid()) {
			return false;
		}
		if (CapturedScreenX != 0 || CapturedScreenY != 0 || Map.ScreenX != 0 || Map.ScreenY != 0) {
			return false;
		}
		if (TacticalRect != CapturedTacticalRect || TacticalMap->ZoomFactor != CapturedZoomFactor) {
			return false;
		}
		if (CompositeSurface->Get_Rect() != CapturedCompositeRect) {
			return false;
		}
		if (Intersect(CapturedSrcTacticalRect, CompositeSurface->Get_Rect()) != CapturedSrcTacticalRect) {
			return false;
		}
		if (VisibleSurface != nullptr) {
			if (CapturedVisibleRect.Is_Valid() && VisibleSurface->Get_Rect() != CapturedVisibleRect) {
				return false;
			}
			if (CapturedDestTacticalRect.Is_Valid()
				&& Intersect(CapturedDestTacticalRect, VisibleSurface->Get_Rect()) != CapturedDestTacticalRect) {
				return false;
			}
		}
		return true;
	}

	bool Is_Zoomed_Source_Crop_Fully_Restored(double eff_zoom, bool has_cmd_bar) const
	{
		if (CompositeSurface == nullptr || eff_zoom <= 0.0 || !CapturedSrcTacticalRect.Is_Valid()) {
			return false;
		}
		int const zw = CompositeSurface->Get_Width();
		int const zh = CompositeSurface->Get_Height();
		if (zw <= 0 || zh <= 0) {
			return false;
		}
		double const zoomed_w = static_cast<double>(zw) / eff_zoom;
		double const zoomed_h = static_cast<double>(zh) / eff_zoom;
		Rect zoom_crop(
			static_cast<int>((static_cast<double>(zw) - zoomed_w) / 2.0),
			static_cast<int>((static_cast<double>(zh) - zoomed_h) / 2.0),
			static_cast<int>(zoomed_w),
			static_cast<int>(zoomed_h));
		if (Map.ScreenY < 0) {
			zoom_crop.Y -= Map.ScreenY;
		}
		if (Map.ScreenX < 0) {
			zoom_crop.X -= Map.ScreenX;
		}
		if (!zoom_crop.Is_Valid()) {
			return false;
		}
		if (Intersect(zoom_crop, CapturedSrcTacticalRect) == zoom_crop) {
			return true;
		}
		if (has_cmd_bar && CapturedSrcCmdBarRect.Is_Valid()) {
			if (Intersect(zoom_crop, CapturedSrcCmdBarRect) == zoom_crop) {
				return true;
			}
			bool const contiguous_vertical = (CapturedSrcTacticalRect.Y + CapturedSrcTacticalRect.Height == CapturedSrcCmdBarRect.Y)
				&& (CapturedSrcTacticalRect.X <= zoom_crop.X)
				&& (CapturedSrcTacticalRect.X + CapturedSrcTacticalRect.Width >= zoom_crop.X + zoom_crop.Width)
				&& (CapturedSrcCmdBarRect.X <= zoom_crop.X)
				&& (CapturedSrcCmdBarRect.X + CapturedSrcCmdBarRect.Width >= zoom_crop.X + zoom_crop.Width)
				&& (CapturedSrcTacticalRect.Y <= zoom_crop.Y)
				&& (CapturedSrcCmdBarRect.Y + CapturedSrcCmdBarRect.Height >= zoom_crop.Y + zoom_crop.Height);
			if (contiguous_vertical) {
				return true;
			}
		}
		return false;
	}

	void Capture_Command_Bar_For_Fallback(void)
	{
		if (!CapturedSrcCmdBarRect.Is_Valid()) {
			return;
		}
		bool const comp_has_bar = Map.unknown_byte_5546
			|| (ToolTips != nullptr && ToolTips->IsToolTipShowing());
		if (comp_has_bar && CompositeSurface != nullptr) {
			CommandBarStrip.Capture(*CompositeSurface, CapturedSrcCmdBarRect, CommittedRenderGeneration);
			StampCommandBarOnSubframe = CommandBarStrip.Valid && Map.unknown_byte_5546;
		} else if (VisibleSurface != nullptr) {
			Rect const vis_bar(
				CapturedDestCmdBarPos.X,
				CapturedDestCmdBarPos.Y,
				CapturedSrcCmdBarRect.Width,
				CapturedSrcCmdBarRect.Height);
			CommandBarStrip.Capture(*VisibleSurface, vis_bar, CommittedRenderGeneration);
		}
	}

	void Record_Materialized_Composite(Surface const * comp, bool has_cmd_bar = true, bool restored_from_cache = false)
	{
		if (comp != nullptr) {
			CompositeMaterializedThisRender = true;
			MaterializedCompositeHasCmdBar = has_cmd_bar;
			MaterializedCompositeRestoredFromCache = restored_from_cache;
			MaterializedCompositePtr = comp;
			MaterializedCompositeAllocId = MT_Get_Surface_Alloc_Id(comp);
			MaterializedRenderGeneration = CommittedRenderGeneration;
		} else {
			CompositeMaterializedThisRender = false;
			MaterializedCompositeHasCmdBar = true;
			MaterializedCompositeRestoredFromCache = false;
			MaterializedCompositePtr = nullptr;
			MaterializedCompositeAllocId = 0;
			MaterializedRenderGeneration = 0;
		}
	}

	bool Try_Restore_Composite_From_Option_B(bool & out_cmd_bar_restored)
	{
		out_cmd_bar_restored = false;
		if (!Is_Current_View_Compatible_With_Captured()
			|| !OptionBFallback.Valid
			|| OptionBFallback.CapturedGeneration != CommittedRenderGeneration
			|| OptionBFallback.Width != CapturedSrcTacticalRect.Width
			|| OptionBFallback.Height != CapturedSrcTacticalRect.Height) {
			return false;
		}
		if (!OptionBFallback.Blit_Shifted(*CompositeSurface, CapturedSrcTacticalRect, 0, 0)) {
			return false;
		}
		if (CapturedSrcCmdBarRect.Is_Valid()) {
			if (CommandBarStrip.Valid
				&& CommandBarStrip.CapturedGeneration == CommittedRenderGeneration
				&& CommandBarStrip.Width == CapturedSrcCmdBarRect.Width
				&& CommandBarStrip.Height == CapturedSrcCmdBarRect.Height
				&& Intersect(CapturedSrcCmdBarRect, CompositeSurface->Get_Rect()) == CapturedSrcCmdBarRect) {
				out_cmd_bar_restored = CommandBarStrip.Stamp(
					*CompositeSurface,
					CapturedSrcCmdBarRect.X,
					CapturedSrcCmdBarRect.Y);
			}
		} else {
			out_cmd_bar_restored = true;
		}
		if (CapturedZoomFactor != 1.0 && !Is_Zoomed_Source_Crop_Fully_Restored(CapturedZoomFactor, out_cmd_bar_restored)) {
			Record_Materialized_Composite(nullptr);
			MTRenderQueue::Notify_Committed_Background_Blit(false);
			return false;
		}
		Bind_Captured_Surfaces();
		Record_Materialized_Composite(CompositeSurface, out_cmd_bar_restored, true);
		MTRenderQueue::Mark_Async_Fallback_Materialized();
		return true;
	}

	bool Is_Current_Composite_Materialized(void) const
	{
		if (!CompositeMaterializedThisRender
			|| MaterializedRenderGeneration != CommittedRenderGeneration
			|| CompositeSurface == nullptr
			|| CompositeSurface != MaterializedCompositePtr
			|| MT_Get_Surface_Alloc_Id(CompositeSurface) != MaterializedCompositeAllocId) {
			return false;
		}
		if (MaterializedCompositeRestoredFromCache) {
			if (Has_Pending_Teardown()
				|| !Is_World_Owned_By_Main_Thread()
				|| VisibleSurface == nullptr
				|| !CapturedVisibleRect.Is_Valid()
				|| VisibleSurface->Get_Rect() != CapturedVisibleRect
				|| CapturedScreenX != 0
				|| CapturedScreenY != 0
				|| TacticalRect != CapturedTacticalRect
				|| (TacticalMap != nullptr && TacticalMap->ZoomFactor != CapturedZoomFactor)
				|| Map.ScreenX != 0
				|| Map.ScreenY != 0) {
				return false;
			}
		}
		return true;
	}

	void Discard_Snapshots_Without_Materialize(void)
	{
		OptionAArmedThisRender = false;
		OptionAActiveForLoan = false;
		SuppressCurrentCommittedBlit = false;
		MTRenderQueue::Clear_Async_Snapshot();
		PanHistory.Clear();
		PanHistoryDeferred = false;
		OptionBFallback.Valid = false;
		CommandBarStrip.Valid = false;
		HudSpans.clear();
		HudPixels.clear();
	}

	void Invalidate_Snapshots_On_Main_Thread(bool retain_compatible_option_b = false)
	{
		if (Has_Pending_Teardown() || !Is_World_Owned_By_Main_Thread()) {
			Record_Materialized_Composite(nullptr);
			MTRenderQueue::Notify_Committed_Background_Blit(false);
			Discard_Snapshots_Without_Materialize();
			return;
		}
		bool const view_compatible = Is_Current_View_Compatible_With_Captured();
		if (OptionAActiveForLoan
			&& !Is_Current_Composite_Materialized()
			&& view_compatible
			&& MTRenderQueue::Has_Async_Snapshot()
			&& (Captured_Composite_Matches() || retain_compatible_option_b)
			&& Captured_Tile_Matches()) {
			bool const same_comp = Captured_Composite_Matches();
			if (CompositeSurface->Blit_From(CapturedSrcTacticalRect, *TileSurface, CapturedSrcTacticalRect)
				&& MTRenderQueue::Replay_Async_Snapshot(*CompositeSurface, CapturedSrcTacticalRect, 1.0f, 0, 0, 0, 0)) {
				bool has_cmd_bar = same_comp || !CapturedSrcCmdBarRect.Is_Valid();
				if (!same_comp && CapturedSrcCmdBarRect.Is_Valid()
					&& CommandBarStrip.Valid
					&& CommandBarStrip.CapturedGeneration == CommittedRenderGeneration
					&& CommandBarStrip.Width == CapturedSrcCmdBarRect.Width
					&& CommandBarStrip.Height == CapturedSrcCmdBarRect.Height
					&& Intersect(CapturedSrcCmdBarRect, CompositeSurface->Get_Rect()) == CapturedSrcCmdBarRect) {
					has_cmd_bar = CommandBarStrip.Stamp(
						*CompositeSurface,
						CapturedSrcCmdBarRect.X,
						CapturedSrcCmdBarRect.Y);
				}
				Stamp_Hud_Spans(*CompositeSurface, CompositeSurface->Get_Rect(), 0, 0, 0, 0);
				if (retain_compatible_option_b) {
					OptionBFallback.Capture(*CompositeSurface, CapturedSrcTacticalRect, CommittedRenderGeneration, SnapshotTacPixel);
					if (has_cmd_bar) {
						Capture_Command_Bar_For_Fallback();
					}
				}
				Bind_Captured_Surfaces();
				Record_Materialized_Composite(CompositeSurface, has_cmd_bar, !same_comp);
				MTRenderQueue::Mark_Async_Fallback_Materialized();
			}
		}
		if (!Is_Current_Composite_Materialized()) {
			Record_Materialized_Composite(nullptr);
			MTRenderQueue::Notify_Committed_Background_Blit(false);
		}
		bool const retain_option_b = retain_compatible_option_b
			&& view_compatible
			&& OptionBFallback.Valid
			&& (OptionBFallback.CapturedGeneration == CommittedRenderGeneration)
			&& (OptionBFallback.Width == CapturedSrcTacticalRect.Width)
			&& (OptionBFallback.Height == CapturedSrcTacticalRect.Height);
		if (retain_option_b) {
			OptionAArmedThisRender = false;
			OptionAActiveForLoan = false;
			SuppressCurrentCommittedBlit = false;
			MTRenderQueue::Clear_Async_Snapshot();
			PanHistory.Clear();
			PanHistoryDeferred = false;
			HudSpans.clear();
			HudPixels.clear();
			if (VisibleSurface != nullptr) {
				CapturedVisiblePtr = VisibleSurface;
				CapturedVisibleAllocId = MT_Get_Surface_Alloc_Id(VisibleSurface);
			}
			if (!Is_Current_Composite_Materialized()) {
				bool cmd_ok = false;
				Try_Restore_Composite_From_Option_B(cmd_ok);
			}
		} else {
			Discard_Snapshots_Without_Materialize();
		}
	}

	void Sim_Thread_Loop(void)
	{
		MTRuntime::Set_Current_Thread_Sim_Role(true);
		g_OnSimThread = true;
		Init_Sim_Thread_Baseline_FPU();
		SimThreadId.store(GetCurrentThreadId(), std::memory_order_relaxed);

		HRESULT const hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
		bool const needs_uninit = (hr == S_OK || hr == S_FALSE);
		bool const com_ok = needs_uninit || (hr == RPC_E_CHANGED_MODE);
		ComReady.store(com_ok, std::memory_order_release);
		SetEvent(SimInitDoneEvent);

		if (!com_ok) {
			g_OnSimThread = false;
			return;
		}

		for (;;) {
			WaitForSingleObject(SimStartEvent, INFINITE);
			std::atomic_thread_fence(std::memory_order_acquire);

			if (StopRequested.load(std::memory_order_acquire)) {
				break;
			}

			Ensure_Sim_Thread_Chop_FPU();
			MTSimHost::CallbackFn const fn = CurrentLogicFn;
			void * const ctx = CurrentLogicCtx;
			if (fn != nullptr) {
				try {
					fn(ctx);
				} catch (...) {
					CapturedSimException = std::current_exception();
				}
			}

			std::atomic_thread_fence(std::memory_order_release);
			SimTickDone.store(true, std::memory_order_release);
			SetEvent(SimDoneEvent);
		}

		if (needs_uninit) {
			CoUninitialize();
		}
		g_OnSimThread = false;
	}

	bool Ensure_Thread_Started(void)
	{
		if (ThreadStarted) {
			return ComReady.load(std::memory_order_acquire);
		}
		std::lock_guard<std::mutex> lock(LifecycleMutex);
		if (ThreadStarted) {
			return ComReady.load(std::memory_order_acquire);
		}

		struct ShutdownHookThunk {
			static bool __cdecl Invoke(void)
			{
				return MTSimHost::On_Runtime_Pre_Shutdown();
			}
		};
		MTRuntime::Register_Pre_Shutdown_Hook(&ShutdownHookThunk::Invoke);

		StopRequested.store(false, std::memory_order_relaxed);
		SimInitDoneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		SimStartEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		SimDoneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		MainThreadCallEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		MainThreadCallDoneEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

		if (!SimInitDoneEvent || !SimStartEvent || !SimDoneEvent || !MainThreadCallEvent || !MainThreadCallDoneEvent) {
			Close_Events_Locked();
			return false;
		}

		SimThread = std::thread(&SimHostState::Sim_Thread_Loop, this);
		ThreadStarted = true;
		WaitForSingleObject(SimInitDoneEvent, INFINITE);
		if (!ComReady.load(std::memory_order_acquire)) {
			if (SimThread.joinable()) {
				SimThread.join();
			}
			ThreadStarted = false;
			Close_Events_Locked();
			return false;
		}
		return true;
	}

	void Close_Events_Locked(void)
	{
		auto close_one = [](HANDLE & h) {
			if (h != nullptr) {
				CloseHandle(h);
				h = nullptr;
			}
		};
		close_one(SimInitDoneEvent);
		close_one(SimStartEvent);
		close_one(SimDoneEvent);
		close_one(MainThreadCallEvent);
		close_one(MainThreadCallDoneEvent);
	}

	void Drain_In_Flight_Tick(void)
	{
		if (!AsyncTickInFlight.load(std::memory_order_acquire)) {
			return;
		}
		if (GetCurrentThreadId() == SimThreadId.load(std::memory_order_relaxed)) {
			return;
		}
		if (ActiveCheckpointDepth.load(std::memory_order_acquire) > 0) {
			return;
		}
		HANDLE handles[2] = {SimDoneEvent, MainThreadCallEvent};
		while (!SimTickDone.load(std::memory_order_acquire)) {
			Service_Pending_Main_Call();
			if (SimTickDone.load(std::memory_order_acquire)) {
				break;
			}
			WaitForMultipleObjects(2, handles, FALSE, 5);
		}
		std::atomic_thread_fence(std::memory_order_acquire);
		AsyncTickInFlight.store(false, std::memory_order_release);
	}

	void Service_Pending_Main_Call(void)
	{
		if (!MainCallPending.load(std::memory_order_acquire)) {
			return;
		}
		ResetEvent(MainThreadCallEvent);
		MainCallPending.store(false, std::memory_order_relaxed);
		CapturedMainException = nullptr;

		Surface const * const prev_vis = VisibleSurface;
		std::uint64_t const prev_vis_id = MT_Get_Surface_Alloc_Id(VisibleSurface);
		Surface const * const prev_comp = CompositeSurface;
		std::uint64_t const prev_comp_id = MT_Get_Surface_Alloc_Id(CompositeSurface);
		Surface const * const prev_tile = TileSurface;
		std::uint64_t const prev_tile_id = MT_Get_Surface_Alloc_Id(TileSurface);
		Rect const prev_tac_rect = TacticalRect;
		double const prev_zoom = (TacticalMap != nullptr) ? TacticalMap->ZoomFactor : 1.0;

		struct CheckpointScopeGuard {
			SimHostState * Owner;
			CheckpointScopeGuard(SimHostState * owner) : Owner(owner)
			{
				Owner->ActiveCheckpointDepth.fetch_add(1, std::memory_order_acq_rel);
			}
			~CheckpointScopeGuard(void)
			{
				Owner->ActiveCheckpointDepth.fetch_sub(1, std::memory_order_acq_rel);
				Owner->SimPausedForCheckpoint.store(false, std::memory_order_release);
				SetEvent(Owner->MainThreadCallDoneEvent);
			}
		} guard(this);

		if (PendingMainFn != nullptr) {
			try {
				PendingMainFn(PendingMainCtx);
			} catch (...) {
				CapturedMainException = std::current_exception();
			}
		}

		bool const surfaces_changed = !Captured_Visible_Matches()
			|| !Captured_Composite_Matches()
			|| !Captured_Tile_Matches()
			|| (TacticalRect != CapturedTacticalRect && TacticalRect != prev_tac_rect)
			|| (TacticalMap != nullptr && TacticalMap->ZoomFactor != CapturedZoomFactor && TacticalMap->ZoomFactor != prev_zoom);
		if (surfaces_changed
			|| !TacticalActive
			|| TacticalMap == nullptr
			|| Chrono_Effect_Overrides_Display()
			|| Ion_ChronoEffectStage != 0
			|| Has_Pending_Teardown()) {
			Invalidate_Snapshots_On_Main_Thread(true);
		}
		LatchedWorld.IgnoreInput = IgnoreInput || (Scen != nullptr && Scen->IsInputLocked);
		if (!ForceAsyncForTest.load(std::memory_order_relaxed)) {
			Latch_World_State_On_Main_Thread();
		}
	}

	void Destroy_Main_Window_On_Main_Thread(void)
	{
		if (MainWindow == nullptr) {
			return;
		}
		HWND const hwnd = MainWindow;
		if (IsWindow(hwnd) && GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
			DestroyWindow(hwnd);
			return;
		}
		ModernPresenter::Shutdown();
		if (ToolTips != nullptr) {
			delete ToolTips;
			ToolTips = nullptr;
		}
		MainWindow = nullptr;
		GameActive = 0;
		TerminalShutdownRequested.store(true, std::memory_order_release);
		Discard_Pending_Main_Thread_Effects();
	}

	void Process_Deferred_Close_After_Tick(void)
	{
		if (ActiveCheckpointDepth.load(std::memory_order_acquire) > 0
			|| AsyncTickInFlight.load(std::memory_order_acquire)
			|| SyncDelayLoanActive.load(std::memory_order_acquire)) {
			return;
		}
		if (DeferredRuntimeShutdownPending.exchange(false, std::memory_order_acq_rel)) {
			Shutdown_All();
			MTRuntime::Shutdown();
		}
		if (DeferredHostShutdownPending.exchange(false, std::memory_order_acq_rel)) {
			Shutdown_All();
		}
		bool const run_emergency = DeferredEmergencyExitPending.exchange(false, std::memory_order_acq_rel);
		bool const run_exit_proc = DeferredExitProcessPending.exchange(false, std::memory_order_acq_rel);
		int const exit_proc_code = DeferredExitProcessCode.load(std::memory_order_acquire);
		if (run_emergency || run_exit_proc) {
			DeferredWindowDestroyPending.store(false, std::memory_order_release);
			TerminalShutdownRequested.store(true, std::memory_order_release);
			Discard_Pending_Main_Thread_Effects();
			MSG qmsg;
			while (PeekMessage(&qmsg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
			ReadyToQuit = 1;
			GameActive = 0;
			Shutdown_All();
			Destroy_Main_Window_On_Main_Thread();
			ReadyToQuit = 2;
			if (EmergencyExitTestHandler != nullptr) {
				EmergencyExitTestHandler(run_exit_proc, exit_proc_code, EmergencyExitTestCtx);
				return;
			}
			if (run_emergency) {
				Emergency_Exit();
			} else {
				MTRuntime::Shutdown();
			}
			if (run_exit_proc) {
				std::exit(exit_proc_code);
			}
			return;
		}
		if (DeferredWindowDestroyPending.exchange(false, std::memory_order_acq_rel)) {
			bool const had_active_dialog = (_dialog_count > 0);
			TerminalShutdownRequested.store(true, std::memory_order_release);
			Discard_Pending_Main_Thread_Effects();
			MSG qmsg;
			while (PeekMessage(&qmsg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
			Shutdown_All();
			ModernPresenter::Shutdown();
			if (ToolTips != nullptr) {
				delete ToolTips;
				ToolTips = nullptr;
			}
			MainWindow = nullptr;
			GameActive = 0;
			ReadyToQuit = 2;
			if (had_active_dialog) {
				MTSimHost::Complete_Unexpected_Window_Destroy(true);
			}
		}
		if (DeferredClosePending.exchange(false, std::memory_order_acq_rel)) {
			TerminalShutdownRequested.store(true, std::memory_order_release);
			Discard_Pending_Main_Thread_Effects();
			HWND const hwnd = DeferredCloseHwnd.exchange(nullptr, std::memory_order_acq_rel);
			MSG qmsg;
			while (PeekMessage(&qmsg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
			ReadyToQuit = 2;
			GameActive = 0;
			Shutdown_All();
			if (DeferredCloseTestHandler != nullptr) {
				DeferredCloseTestHandler(hwnd, DeferredCloseTestCtx);
				return;
			}
			if (hwnd != nullptr && IsWindow(hwnd)) {
				DestroyWindow(hwnd);
			}
			std::exit(EXIT_SUCCESS);
		}
	}

	void Shutdown_All(void)
	{
		if (ActiveCheckpointDepth.load(std::memory_order_acquire) > 0) {
			DeferredHostShutdownPending.store(true, std::memory_order_release);
			Invalidate_Snapshots_On_Main_Thread();
			return;
		}
		Drain_In_Flight_Tick();
		Reset_Transient_Caches(true);

		std::lock_guard<std::mutex> lock(LifecycleMutex);
		if (!ThreadStarted) {
			return;
		}
		StopRequested.store(true, std::memory_order_release);
		SetEvent(SimStartEvent);
		if (SimThread.joinable()) {
			SimThread.join();
		}
		ThreadStarted = false;
		ComReady.store(false, std::memory_order_relaxed);
		SimThreadId.store(0, std::memory_order_relaxed);
		Close_Events_Locked();
	}

	enum : std::uint8_t {
		MOD_SIDE_NONE   = 0,
		MOD_SIDE_LSHIFT = 1u << 0,
		MOD_SIDE_RSHIFT = 1u << 1,
		MOD_SIDE_LCTRL  = 1u << 2,
		MOD_SIDE_RCTRL  = 1u << 3,
		MOD_SIDE_LALT   = 1u << 4,
		MOD_SIDE_RALT   = 1u << 5
	};

	static std::uint8_t Sides_To_Aggregate(std::uint8_t sides)
	{
		std::uint8_t out = ASYNC_MOD_NONE;
		if ((sides & (MOD_SIDE_LSHIFT | MOD_SIDE_RSHIFT)) != 0) out |= ASYNC_MOD_SHIFT;
		if ((sides & (MOD_SIDE_LCTRL | MOD_SIDE_RCTRL)) != 0) out |= ASYNC_MOD_CTRL;
		if ((sides & (MOD_SIDE_LALT | MOD_SIDE_RALT)) != 0) out |= ASYNC_MOD_ALT;
		return out;
	}

	std::uint8_t Query_OS_Modifier_Sides(void) const
	{
		if (SimulatedModifiersEnabled) {
			std::uint8_t s = MOD_SIDE_NONE;
			if ((SimulatedModifierMask & ASYNC_MOD_SHIFT) != 0) s |= MOD_SIDE_LSHIFT;
			if ((SimulatedModifierMask & ASYNC_MOD_CTRL) != 0) s |= MOD_SIDE_LCTRL;
			if ((SimulatedModifierMask & ASYNC_MOD_ALT) != 0) s |= MOD_SIDE_LALT;
			return s;
		}
		std::uint8_t sides = MOD_SIDE_NONE;
		if ((GetKeyState(VK_LSHIFT) & 0x8000) != 0) sides |= MOD_SIDE_LSHIFT;
		if ((GetKeyState(VK_RSHIFT) & 0x8000) != 0) sides |= MOD_SIDE_RSHIFT;
		if ((sides & (MOD_SIDE_LSHIFT | MOD_SIDE_RSHIFT)) == 0 && (GetKeyState(VK_SHIFT) & 0x8000) != 0) {
			sides |= MOD_SIDE_LSHIFT;
		}
		if ((GetKeyState(VK_LCONTROL) & 0x8000) != 0) sides |= MOD_SIDE_LCTRL;
		if ((GetKeyState(VK_RCONTROL) & 0x8000) != 0) sides |= MOD_SIDE_RCTRL;
		if ((sides & (MOD_SIDE_LCTRL | MOD_SIDE_RCTRL)) == 0 && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
			sides |= MOD_SIDE_LCTRL;
		}
		if ((GetKeyState(VK_LMENU) & 0x8000) != 0) sides |= MOD_SIDE_LALT;
		if ((GetKeyState(VK_RMENU) & 0x8000) != 0) sides |= MOD_SIDE_RALT;
		if ((sides & (MOD_SIDE_LALT | MOD_SIDE_RALT)) == 0 && (GetKeyState(VK_MENU) & 0x8000) != 0) {
			sides |= MOD_SIDE_LALT;
		}
		return sides;
	}

	static std::uint8_t Resolve_Modifier_Side_Bit(WPARAM wp, LPARAM lp)
	{
		if (wp == VK_LSHIFT) return MOD_SIDE_LSHIFT;
		if (wp == VK_RSHIFT) return MOD_SIDE_RSHIFT;
		if (wp == VK_SHIFT) {
			UINT const sc = (static_cast<UINT>(lp) >> 16) & 0xFFu;
			if (sc == 0x36u || (sc != 0u && MapVirtualKeyA(sc, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT)) {
				return MOD_SIDE_RSHIFT;
			}
			return MOD_SIDE_LSHIFT;
		}
		if (wp == VK_LCONTROL) return MOD_SIDE_LCTRL;
		if (wp == VK_RCONTROL) return MOD_SIDE_RCTRL;
		if (wp == VK_CONTROL) {
			return ((lp & (1LL << 24)) != 0) ? MOD_SIDE_RCTRL : MOD_SIDE_LCTRL;
		}
		if (wp == VK_LMENU) return MOD_SIDE_LALT;
		if (wp == VK_RMENU) return MOD_SIDE_RALT;
		if (wp == VK_MENU) {
			return ((lp & (1LL << 24)) != 0) ? MOD_SIDE_RALT : MOD_SIDE_LALT;
		}
		return MOD_SIDE_NONE;
	}

	void Sync_Initial_Modifiers(void)
	{
		LiveModifierExplicitSides = MOD_SIDE_NONE;
		LiveModifierSideState = Query_OS_Modifier_Sides();
	}

	std::uint8_t Current_Base_Modifiers(void) const
	{
		std::uint8_t const os_sides = Query_OS_Modifier_Sides();
		std::uint8_t const eff_sides = static_cast<std::uint8_t>(
			(os_sides & ~LiveModifierExplicitSides) | (LiveModifierSideState & LiveModifierExplicitSides));
		return Sides_To_Aggregate(eff_sides);
	}

	std::uint8_t Capture_Modifiers_For_Pointer(WPARAM wp) const
	{
		std::uint8_t mask = Current_Base_Modifiers();
		if ((wp & MK_SHIFT) != 0) mask |= ASYNC_MOD_SHIFT;
		if ((wp & MK_CONTROL) != 0) mask |= ASYNC_MOD_CTRL;
		return mask;
	}

	std::uint8_t Capture_Modifiers_For_Key(UINT msg, WPARAM wp, LPARAM lp)
	{
		bool const is_down = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN);
		bool const is_up = (msg == WM_KEYUP || msg == WM_SYSKEYUP);
		if (is_down || is_up) {
			std::uint8_t const side_bit = Resolve_Modifier_Side_Bit(wp, lp);
			if (side_bit != MOD_SIDE_NONE) {
				LiveModifierExplicitSides |= side_bit;
				if (is_down) LiveModifierSideState |= side_bit;
				else LiveModifierSideState &= static_cast<std::uint8_t>(~side_bit);
			}
		}
		return Current_Base_Modifiers();
	}

	DSurface * Ensure_Subframe_Compose(int w, int h)
	{
		if (w <= 0 || h <= 0) {
			return nullptr;
		}
		if (!SubframeCompose || SubframeComposeW != w || SubframeComposeH != h) {
			SubframeCompose = std::make_unique<DSurface>(w, h);
			SubframeComposeW = w;
			SubframeComposeH = h;
		}
		return SubframeCompose.get();
	}

	void Reset_Transient_Caches(bool free_buffers)
	{
		MTRenderQueue::Clear_Async_Snapshot();
		PanHistoryDeferred = false;
		CameraScrolledRecently = 0;
		OptionAArmedThisRender = false;
		OptionAActiveForLoan = false;
		SuppressCurrentCommittedBlit = false;
		CommittedRenderActive = false;
		Record_Materialized_Composite(nullptr);
		LastTacticalAttemptStagedSeq = 0;
		PresenterBatchQueued = false;
		PresenterLastFlushOk = false;
		PresenterLastFlushSkipped = false;
		LastCommittedBlitQueuedOrOk = false;
		CommittedWaitingForBatchFlush = false;
		CommittedWaitingSubmitSeq = 0;
		CommittedBackendPresentSucceeded = false;
		PendingBatchPresentActive = false;
		PendingBatchSubmitSeq = 0;
		Clear_Retained_Submit();
		ForcedInputLockForTest = false;
		HudSpans.clear();
		HudPixels.clear();
		AsyncInputQueue.clear();
		AsyncTransportQueue.clear();
		BandState = {};
		RightDragState = {};
		HavePersistedLeftPressWorld = false;
		IntegratedKeyboardScroll = false;
		LiveModifierExplicitSides = MOD_SIDE_NONE;
		OsModalSizeMoveActive.store(false, std::memory_order_relaxed);
		LastPresentedCursorImage = nullptr;
		LastPresentedCursorFrame = -1;
		if (free_buffers) {
			SubframeCompose.reset();
			SubframeComposeW = 0;
			SubframeComposeH = 0;
			HudScratch.reset();
			HudScratchW = 0;
			HudScratchH = 0;
			HudStrips.clear();
			PanHistory = {};
			CommandBarStrip = {};
			OptionBFallback = {};
		} else {
			PanHistory.Clear();
			OptionBFallback.Valid = false;
		}
	}

	void Ensure_Hud_Scratch(int w, int h)
	{
		if (w <= 0 || h <= 0) {
			return;
		}
		if (!HudScratch || HudScratchW != w || HudScratchH != h) {
			HudScratch = std::make_unique<TrackedHudSurface>(w, h);
			HudScratchW = w;
			HudScratchH = h;
			TrackedHudSurface::InternalScope internal(*HudScratch);
			void * ptr = HudScratch->Lock(Point2D(0, 0));
			if (ptr != nullptr) {
				int const pitch = HudScratch->Stride();
				auto * bytes = static_cast<unsigned char *>(ptr);
				auto fill_rows = [&](int y0, int y1, int) {
					for (int y = y0; y < y1; ++y) {
						auto * row = reinterpret_cast<std::uint16_t *>(bytes + static_cast<std::ptrdiff_t>(y) * pitch);
						std::fill(row, row + w, HUD_KEY_COLOR);
					}
				};
				if (static_cast<std::size_t>(w) * h >= 131072) {
					MTRuntime::Render_Parallel_For(h, 32, fill_rows);
				} else {
					fill_rows(0, h, 0);
				}
				HudScratch->Unlock();
			}
		}
	}

	void Extract_Hud_Scratch_Spans(bool world_anchored)
	{
		if (!HudScratch || !HudScratch->Was_Touched() || HudScratchW <= 0 || HudScratchH <= 0) {
			return;
		}
		MTStageProf::Add_Counter(world_anchored ? MTProfCounter::Hud1Touched : MTProfCounter::Hud2Touched);
		TrackedHudSurface::InternalScope internal(*HudScratch);
		void * ptr = HudScratch->Lock(Point2D(0, 0));
		if (ptr == nullptr) {
			return;
		}
		int const pitch = HudScratch->Stride();
		auto * bytes = static_cast<unsigned char *>(ptr);
		int const w = HudScratchW;
		int const h = HudScratchH;
		auto scan_rows = [&](int y0, int y1, auto & spans, auto & pixels) {
			Scan_Hud_Rows(bytes, pitch, w, y0, y1, world_anchored, spans, pixels);
		};
		int num_chunks = 1;
		if (static_cast<std::size_t>(w) * h >= 131072 && MTRuntime::Is_Render_Pool_Active()
			&& !MTRuntime::In_Parallel_Region() && MTRuntime::Render_Worker_Count() > 1) {
			num_chunks = std::min({h, std::max(2, h / 64), static_cast<int>(MTRuntime::Render_Worker_Count()) * 2});
		}
		if (num_chunks == 1) {
			scan_rows(0, h, HudSpans, HudPixels);
		} else {
			if (HudStrips.size() < static_cast<std::size_t>(num_chunks)) {
				HudStrips.resize(num_chunks);
			}
			MTRuntime::Render_Parallel_For(num_chunks, 1, [&](int begin, int end, int) {
				for (int i = begin; i < end; ++i) {
					auto & strip = HudStrips[i];
					strip.Spans.clear();
					strip.Pixels.clear();
					scan_rows(i * h / num_chunks, (i + 1) * h / num_chunks, strip.Spans, strip.Pixels);
				}
			});
			for (int i = 0; i < num_chunks; ++i) {
				auto const & strip = HudStrips[i];
				auto const base = static_cast<std::uint32_t>(HudPixels.size());
				HudPixels.insert(HudPixels.end(), strip.Pixels.begin(), strip.Pixels.end());
				for (auto span : strip.Spans) {
					span.PixelOffset += base;
					HudSpans.push_back(span);
				}
			}
		}
		HudScratch->Unlock();
		HudScratch->Reset_Touched();
	}

	static void Scan_Hud_Rows(unsigned char * bytes, int pitch, int w, int y0, int y1, bool world_anchored,
		std::vector<HudPatchSpan> & spans, std::vector<std::uint16_t> & pixels)
	{
#if defined(_M_X64) || defined(_M_IX86)
		__m128i const key8 = _mm_set1_epi16(static_cast<short>(HUD_KEY_COLOR));
#else
		std::uint64_t constexpr key4 =
			(static_cast<std::uint64_t>(HUD_KEY_COLOR) << 48)
			| (static_cast<std::uint64_t>(HUD_KEY_COLOR) << 32)
			| (static_cast<std::uint64_t>(HUD_KEY_COLOR) << 16)
			| static_cast<std::uint64_t>(HUD_KEY_COLOR);
#endif

		for (int y = y0; y < y1; ++y) {
			auto * row = reinterpret_cast<std::uint16_t *>(bytes + static_cast<std::ptrdiff_t>(y) * pitch);
			int x = 0;
			while (x < w) {
#if defined(_M_X64) || defined(_M_IX86)
				while (x + 8 <= w) {
					__m128i const block = _mm_loadu_si128(reinterpret_cast<__m128i const *>(row + x));
					if (_mm_movemask_epi8(_mm_cmpeq_epi16(block, key8)) != 0xFFFF) {
						break;
					}
					x += 8;
				}
#else
				while (x + 4 <= w) {
					std::uint64_t word;
					std::memcpy(&word, row + x, sizeof(word));
					if (word != key4) {
						break;
					}
					x += 4;
				}
#endif
				while (x < w && row[x] == HUD_KEY_COLOR) {
					++x;
				}
				if (x >= w) {
					break;
				}
				int const run_x = x;
				while (x < w && row[x] != HUD_KEY_COLOR && (x - run_x) < 4096) {
					++x;
				}
				int const run_len = x - run_x;
				HudPatchSpan span;
				span.Y = static_cast<std::int16_t>(y);
				span.X = static_cast<std::int16_t>(run_x);
				span.Len = static_cast<std::uint16_t>(run_len);
				span.WorldAnchored = world_anchored;
				span.PixelOffset = static_cast<std::uint32_t>(pixels.size());
				pixels.insert(pixels.end(), row + run_x, row + x);
				spans.push_back(span);
				std::fill(row + run_x, row + run_x + run_len, HUD_KEY_COLOR);
			}
		}
	}

	void Stamp_Hud_Spans(Surface & dest, Rect const & clip_rect, int cam_dx, int cam_dy, int bias_x, int bias_y) const
	{
		if (HudSpans.empty() || !clip_rect.Is_Valid() || dest.Bytes_Per_Pixel() != 2) {
			return;
		}
		Rect const eff_clip = Intersect(clip_rect, dest.Get_Rect());
		if (!eff_clip.Is_Valid()) {
			return;
		}
		void * ptr = dest.Lock(Point2D(0, 0));
		if (ptr == nullptr) {
			return;
		}
		int const pitch = dest.Stride();
		auto * bytes = static_cast<unsigned char *>(ptr);
		int const cx0 = eff_clip.X;
		int const cx1 = eff_clip.X + eff_clip.Width;
		int const cy0 = eff_clip.Y;
		int const cy1 = eff_clip.Y + eff_clip.Height;

		for (HudPatchSpan const & span : HudSpans) {
			int const sx_shift = span.WorldAnchored ? (bias_x - cam_dx) : bias_x;
			int const sy_shift = span.WorldAnchored ? (bias_y - cam_dy) : bias_y;
			int const dy = span.Y + sy_shift;
			if (dy < cy0 || dy >= cy1) {
				continue;
			}
			int dx0 = span.X + sx_shift;
			int dx1 = dx0 + span.Len;
			int skip = 0;
			if (dx0 < cx0) {
				skip = cx0 - dx0;
				dx0 = cx0;
			}
			if (dx1 > cx1) {
				dx1 = cx1;
			}
			if (dx1 > dx0) {
				auto * out_row = reinterpret_cast<std::uint16_t *>(bytes + static_cast<std::ptrdiff_t>(dy) * pitch);
				std::memcpy(
					out_row + dx0,
					HudPixels.data() + span.PixelOffset + skip,
					static_cast<std::size_t>(dx1 - dx0) * sizeof(std::uint16_t));
			}
		}
		dest.Unlock();
	}

	Point2D Compute_Camera_Delta_From_Anchor(Point2D const & anchor_tac_px) const
	{
		if (CameraTeleportLocked) {
			return Point2D(0, 0);
		}
		return Point2D(
			std::clamp(LiveTacPixel.X - anchor_tac_px.X, -PAN_HISTORY_MARGIN_X, PAN_HISTORY_MARGIN_X),
			std::clamp(LiveTacPixel.Y - anchor_tac_px.Y, -PAN_HISTORY_MARGIN_Y, PAN_HISTORY_MARGIN_Y));
	}

	Point2D Compute_Snapshot_Camera_Delta(void) const
	{
		return Compute_Camera_Delta_From_Anchor(SnapshotTacPixel);
	}

	Rect Compute_Current_Band_Screen_Rect(Rect const & dest_tac_rect, Point2D const & render_tac_px) const
	{
		if (!BandState.LeftDown || !BandState.BandActive) {
			return Rect(0, 0, 0, 0);
		}
		Point2D p0 = (BandState.StartWorldPixel - render_tac_px) + dest_tac_rect.Top_Left();
		Point2D p1(
			BandState.CurrentScreenPt.X - ActiveInputTacticalRect.X + dest_tac_rect.X,
			BandState.CurrentScreenPt.Y - ActiveInputTacticalRect.Y + dest_tac_rect.Y);
		if (p1.X < p0.X) {
			std::swap(p0.X, p1.X);
		}
		if (p1.Y < p0.Y) {
			std::swap(p0.Y, p1.Y);
		}
		return Intersect(Rect(p0.X, p0.Y, p1.X - p0.X + 1, p1.Y - p0.Y + 1), dest_tac_rect);
	}

	void Draw_Live_Selection_Band(Surface & dest, Rect const & box) const
	{
		if (!box.Is_Valid() || dest.Bytes_Per_Pixel() != 2) {
			return;
		}
		unsigned short const white16 = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(255, 255, 255));
		void * ptr = dest.Lock(Point2D(0, 0));
		if (ptr == nullptr) {
			return;
		}
		int const pitch = dest.Stride();
		auto * bytes = static_cast<unsigned char *>(ptr);
		int const x0 = box.X;
		int const x1 = box.X + box.Width - 1;
		int const y0 = box.Y;
		int const y1 = box.Y + box.Height - 1;

		auto * top_row = reinterpret_cast<std::uint16_t *>(bytes + static_cast<std::ptrdiff_t>(y0) * pitch);
		auto * bot_row = reinterpret_cast<std::uint16_t *>(bytes + static_cast<std::ptrdiff_t>(y1) * pitch);
		for (int x = x0; x <= x1; ++x) {
			top_row[x] = white16;
			bot_row[x] = white16;
		}
		for (int y = y0; y <= y1; ++y) {
			auto * row = reinterpret_cast<std::uint16_t *>(bytes + static_cast<std::ptrdiff_t>(y) * pitch);
			row[x0] = white16;
			row[x1] = white16;
		}
		dest.Unlock();
	}

	void Integrate_Live_Camera(LONGLONG now_qpc)
	{
		if (!GameInFocus || LatchedWorld.IgnoreInput || SpecialDialog != SDLG_NONE
			|| DeferredClosePending.load(std::memory_order_acquire)) {
			LastCameraUpdateQpc = now_qpc;
			return;
		}
		if (LastCameraUpdateQpc <= 0 || QpcFreq <= 0) {
			LastCameraUpdateQpc = now_qpc;
			return;
		}
		double dt = static_cast<double>(now_qpc - LastCameraUpdateQpc) / static_cast<double>(QpcFreq);
		LastCameraUpdateQpc = now_qpc;
		if (dt <= 0.0) {
			return;
		}
		if (dt > 0.05) {
			dt = 0.05;
		}

		double vx = 0.0;
		double vy = 0.0;
		bool used_keyboard = false;

		bool const fg_window = (MainWindow != nullptr && GetForegroundWindow() == MainWindow);
		unsigned key_dirs = MainLoop_KeyboardScrollDirections;
		if (fg_window) {
			if ((GetAsyncKeyState(VK_LEFT) & 0x8000) != 0) key_dirs |= 0x100u;
			if ((GetAsyncKeyState(VK_RIGHT) & 0x8000) != 0) key_dirs |= 0x1000u;
			if ((GetAsyncKeyState(VK_UP) & 0x8000) != 0) key_dirs |= 0x01u;
			if ((GetAsyncKeyState(VK_DOWN) & 0x8000) != 0) key_dirs |= 0x10u;
		}
		if (key_dirs != 0) {
			double speed_px_per_sec = std::max(240.0, (MainLoop_KeyboardScrollDistance * 30.0) / 8.0);
			if (fg_window && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) {
				speed_px_per_sec *= std::max(1.0f, MainLoop_KeyboardScrollMultiplier);
			}
			if ((key_dirs & 0x100u) != 0) vx -= speed_px_per_sec;
			if ((key_dirs & 0x1000u) != 0) vx += speed_px_per_sec;
			if ((key_dirs & 0x01u) != 0) vy -= speed_px_per_sec;
			if ((key_dirs & 0x10u) != 0) vy += speed_px_per_sec;
			used_keyboard = true;
		}

		int const scroll_div = std::max(1, LatchedWorld.ScrollRate + 1);
		if (RightDragState.RightDown) {
			int const dx = RightDragState.CurrentScreenPt.X - RightDragState.PressScreenPt.X;
			int const dy = RightDragState.CurrentScreenPt.Y - RightDragState.PressScreenPt.Y;
			int const thresh_x = std::max(4, GetSystemMetrics(SM_CXDRAG) * 2);
			int const thresh_y = std::max(4, GetSystemMetrics(SM_CYDRAG) * 2);
			if (!RightDragState.Dragged && (std::abs(dx) > thresh_x || std::abs(dy) > thresh_y)) {
				RightDragState.Dragged = true;
			}
			if (RightDragState.Dragged) {
				double const rate_div = static_cast<double>(scroll_div);
				vx += (static_cast<double>(dx) * 24.0) / rate_div;
				vy += (static_cast<double>(dy) * 24.0) / rate_div;
			}
		} else if (!BandState.LeftDown && MouseCursor != nullptr && MouseCursor->Is_Captured()) {
			Point2D const mpt = MouseCursor->Get_Mouse_Point();
			int const screen_w = (VisibleSurface != nullptr) ? VisibleSurface->Get_Width() : VideoModeWidth;
			int const screen_h = (VisibleSurface != nullptr) ? VisibleSurface->Get_Height() : VideoModeHeight;
			if (screen_w > 16 && screen_h > 16) {
				double const edge_speed = 1440.0 / static_cast<double>(scroll_div);
				if (mpt.X <= 3) vx -= edge_speed;
				else if (mpt.X >= screen_w - 4) vx += edge_speed;
				if (mpt.Y <= 3) vy -= edge_speed;
				else if (mpt.Y >= screen_h - 4) vy += edge_speed;
			}
		}

		if (MouseCursor != nullptr) {
			Point2D const cur = MouseCursor->Get_Mouse_Point();
			if (BandState.LeftDown) {
				BandState.CurrentScreenPt = cur;
				Point2D const start_scr = (BandState.StartWorldPixel - DisplayedTacPixel) + ActiveInputTacticalRect.Top_Left();
				if (std::abs(cur.X - start_scr.X) > 4 || std::abs(cur.Y - start_scr.Y) > 4) {
					BandState.BandActive = true;
				}
			}
			if (RightDragState.RightDown) {
				RightDragState.CurrentScreenPt = cur;
			}
		}

		if (vx == 0.0 && vy == 0.0) {
			return;
		}

		CameraFracX += vx * dt;
		CameraFracY += vy * dt;
		int const step_x = static_cast<int>(std::trunc(CameraFracX));
		int const step_y = static_cast<int>(std::trunc(CameraFracY));
		if (step_x == 0 && step_y == 0) {
			return;
		}
		CameraFracX -= static_cast<double>(step_x);
		CameraFracY -= static_cast<double>(step_y);

		Point2D candidate(LiveTacticalCoord.X + step_x, LiveTacticalCoord.Y + step_y);
		candidate = Clamp_Live_Tactical_Coord(candidate);
		if (candidate != LiveTacticalCoord) {
			LiveTacticalCoord = candidate;
			LiveTacPixel = LoanStartTacPixel + (LiveTacticalCoord - LoanStartTacticalCoord);
			if (used_keyboard) {
				IntegratedKeyboardScroll = true;
			}
		}
	}

	float Compute_Current_Alpha(LONGLONG now_qpc, bool force_end_of_tick) const
	{
		if (force_end_of_tick) {
			return 1.0f;
		}
		if (QpcFreq <= 0 || SnapshotTimestampQpc <= 0 || now_qpc <= SnapshotTimestampQpc) {
			return 0.0f;
		}
		double const elapsed_ms = static_cast<double>(now_qpc - SnapshotTimestampQpc) * 1000.0 / static_cast<double>(QpcFreq);
		double const min_budget_ms = std::max(16.0, static_cast<double>(Options.GameSpeed) * 16.0);
		double const budget_ms = std::max(min_budget_ms, EwmaTickMs);
		return static_cast<float>(std::clamp(elapsed_ms / budget_ms, 0.0, 1.0));
	}

	SubframePresentOutcome Render_And_Present_Subframe(LONGLONG now_qpc, bool force_present)
	{
		if (!Captured_Visible_Matches()
			|| !CapturedDestTacticalRect.Is_Valid() || !CapturedSrcTacticalRect.Is_Valid()
			|| Has_Pending_Teardown()) {
			return SubframePresentOutcome::Failed;
		}
		bool const world_owned_by_main = !AsyncTickInFlight.load(std::memory_order_acquire)
			|| SimPausedForCheckpoint.load(std::memory_order_acquire);
		bool const screen_shake_active = (CapturedScreenX != 0 || CapturedScreenY != 0)
			|| (world_owned_by_main && (Map.ScreenX != 0 || Map.ScreenY != 0));
		bool const option_b_ready = OptionBFallback.Valid
			&& (OptionBFallback.CapturedGeneration == CommittedRenderGeneration)
			&& (CapturedZoomFactor == 1.0)
			&& !screen_shake_active;
		if (!OptionAActiveForLoan && !option_b_ready) {
			return SubframePresentOutcome::Failed;
		}

		bool const tick_already_done = !AsyncTickInFlight.load(std::memory_order_acquire)
			&& !SyncDelayLoanActive.load(std::memory_order_acquire);
		float const alpha = OptionAActiveForLoan ? Compute_Current_Alpha(now_qpc, force_present && tick_already_done) : 1.0f;
		Point2D const snap_cam_delta = Compute_Snapshot_Camera_Delta();
		Point2D const fallback_cam_delta = option_b_ready
			? Compute_Camera_Delta_From_Anchor(OptionBFallback.AnchoredTacPixel)
			: Point2D(0, 0);
		Point2D const primary_anchor = OptionAActiveForLoan ? SnapshotTacPixel : OptionBFallback.AnchoredTacPixel;
		Point2D const primary_delta = OptionAActiveForLoan ? snap_cam_delta : fallback_cam_delta;
		Point2D const expected_display_tac = primary_anchor + primary_delta;

		Rect const dest_tac_rect = CapturedDestTacticalRect;
		Rect const expected_band = Compute_Current_Band_Screen_Rect(dest_tac_rect, expected_display_tac);
		Point2D const cur_mouse = (MouseCursor != nullptr) ? MouseCursor->Get_Mouse_Point() : Point2D(-1, -1);
		void const * const cur_mouse_img = (_Mouse != nullptr) ? static_cast<void const *>(_Mouse->Image) : nullptr;
		int const cur_mouse_frame = (_Mouse != nullptr) ? _Mouse->ImageFrameIndex : -1;

		bool const scene_unchanged = !force_present
			&& TickPresentedAtLeastOnce
			&& std::fabs(alpha - LastPresentedAlpha) < 0.002f
			&& primary_delta == LastPresentedCamDelta
			&& expected_band == LastPresentedBandRect;

		if (scene_unchanged) {
			if (cur_mouse != LastPresentedCursorPt
				|| cur_mouse_img != LastPresentedCursorImage
				|| cur_mouse_frame != LastPresentedCursorFrame) {
				PresenterBatchQueued = false;
				PresenterLastFlushOk = false;
				PresenterLastFlushSkipped = false;
				if (!ModernPresenter::Repaint()) {
					return SubframePresentOutcome::Failed;
				}
				if (PresenterBatchQueued) {
					return SubframePresentOutcome::Queued;
				}
				if (PresenterLastFlushSkipped) {
					return SubframePresentOutcome::Skipped;
				}
				if (PresenterLastFlushOk) {
					LastPresentedCursorPt = cur_mouse;
					LastPresentedCursorImage = cur_mouse_img;
					LastPresentedCursorFrame = cur_mouse_frame;
					return SubframePresentOutcome::Presented;
				}
				return SubframePresentOutcome::Failed;
			}
			return SubframePresentOutcome::Presented;
		}
		if (!force_present
			&& RetainedSubmitActive
			&& RetainedSubmitIsSubframe
			&& RetainedSubmitGeneration == CommittedRenderGeneration
			&& std::fabs(alpha - RetainedSubmitAlpha) < 0.002f
			&& primary_delta == RetainedSubmitCamDelta
			&& expected_band == RetainedSubmitBandRect) {
			if (RetainedSubmitWasSkipped) {
				return SubframePresentOutcome::Skipped;
			}
			PresenterBatchQueued = false;
			PresenterLastFlushOk = false;
			PresenterLastFlushSkipped = false;
			if (!ModernPresenter::Repaint()) {
				return SubframePresentOutcome::Failed;
			}
			if (PresenterBatchQueued) {
				PendingBatchPresentActive = true;
				PendingBatchIsSubframe = true;
				PendingBatchGeneration = RetainedSubmitGeneration;
				PendingBatchSubmitSeq = PresenterQueuedSubmitSeq;
				PendingBatchTacPixel = RetainedSubmitTacPixel;
				PendingBatchAlpha = RetainedSubmitAlpha;
				PendingBatchCamDelta = RetainedSubmitCamDelta;
				PendingBatchBandRect = RetainedSubmitBandRect;
				PendingBatchCursorPt = RetainedSubmitCursorPt;
				return SubframePresentOutcome::Queued;
			}
			if (PresenterLastFlushSkipped) {
				return SubframePresentOutcome::Skipped;
			}
			return PresenterLastFlushOk ? SubframePresentOutcome::Presented : SubframePresentOutcome::Failed;
		}

		MTStageProf::ScopedStage total_stage(MTProfStage::Subframe_Total);
		MTStageProf::Add_Counter(MTProfCounter::SubframeCount);
		bool const direct_to_visible = OptionAActiveForLoan && !option_b_ready
			&& MTRenderQueue::Has_Async_Snapshot() && VisibleSurface->Bytes_Per_Pixel() == 2;
		Surface * target_surf = VisibleSurface;
		std::optional<ScopedPrimarySubframeCompose> suppress_implicit_presents;
		if (direct_to_visible) {
			suppress_implicit_presents.emplace();
		} else {
			target_surf = Ensure_Subframe_Compose(VisibleSurface->Get_Width(), VisibleSurface->Get_Height());
			if (target_surf == nullptr) {
				return SubframePresentOutcome::Failed;
			}
		}

		bool composed_ok = false;
		Point2D used_delta = snap_cam_delta;
		Point2D used_display_tac = SnapshotTacPixel + snap_cam_delta;
		if (direct_to_visible || (OptionAActiveForLoan && MTRenderQueue::Has_Async_Snapshot())) {
			bool bg_ok = false;
			{
				MTStageProf::ScopedStage bg_stage(MTProfStage::Subframe_BgBlit);
				bool const shifted = snap_cam_delta.X != 0 || snap_cam_delta.Y != 0;
				if (!shifted && Captured_Tile_Matches()) {
					bg_ok = target_surf->Blit_From(dest_tac_rect, *TileSurface, CapturedSrcTacticalRect);
				} else {
					if (shifted && !PanHistory.Valid && PanHistoryDeferred && Captured_Tile_Matches()) {
						PanHistory.Update_From_Tile_Surface(*TileSurface, CapturedSrcTacticalRect,
							SnapshotTacPixel, false, TileModifiedGeneration);
						PanHistoryDeferred = false;
						CameraScrolledRecently = 4;
					}
					bg_ok = PanHistory.Blit_Shifted_To_Surface(*target_surf, dest_tac_rect, snap_cam_delta.X, snap_cam_delta.Y);
				}
			}
			if (bg_ok) {
				MTStageProf::ScopedStage replay_stage(MTProfStage::Subframe_Replay);
				composed_ok = MTRenderQueue::Replay_Async_Snapshot(
					*target_surf,
					dest_tac_rect,
					alpha,
					snap_cam_delta.X,
					snap_cam_delta.Y,
					ReplayBiasX,
					0);
			}
			if (composed_ok) {
				Stamp_Hud_Spans(*target_surf, dest_tac_rect, snap_cam_delta.X, snap_cam_delta.Y, ReplayBiasX, 0);
			}
		}

		if (!composed_ok && option_b_ready) {
			if (OptionBFallback.Blit_Shifted(*target_surf, dest_tac_rect, fallback_cam_delta.X, fallback_cam_delta.Y)) {
				composed_ok = true;
				used_delta = fallback_cam_delta;
				used_display_tac = OptionBFallback.AnchoredTacPixel + fallback_cam_delta;
			}
		}
		if (!composed_ok) {
			return SubframePresentOutcome::Failed;
		}

		Rect dirty_present = dest_tac_rect;
		Rect cmd_dest(0, 0, 0, 0);
		if (StampCommandBarOnSubframe
			&& CommandBarStrip.Valid
			&& CommandBarStrip.CapturedGeneration == CommittedRenderGeneration
			&& CommandBarStrip.Stamp(*target_surf, CapturedDestCmdBarPos.X, CapturedDestCmdBarPos.Y)) {
			cmd_dest = Intersect(
				Rect(CapturedDestCmdBarPos.X, CapturedDestCmdBarPos.Y, CommandBarStrip.Width, CommandBarStrip.Height),
				target_surf->Get_Rect());
			if (cmd_dest.Is_Valid()) {
				dirty_present = Union(dirty_present, cmd_dest);
			}
		}
		Rect const cur_band = Compute_Current_Band_Screen_Rect(dest_tac_rect, used_display_tac);
		if (cur_band.Is_Valid()) {
			Draw_Live_Selection_Band(*target_surf, cur_band);
		}

		if (!direct_to_visible) {
			MTStageProf::ScopedStage vis_stage(MTProfStage::Subframe_VisBlit);
			ScopedPrimarySubframeCompose suppress_blit_presents;
			if (!VisibleSurface->Blit_From(
					VisibleSurface->Get_Rect(),
					dest_tac_rect,
					*target_surf,
					target_surf->Get_Rect(),
					dest_tac_rect)) {
				return SubframePresentOutcome::Failed;
			}
			if (cmd_dest.Is_Valid() && !VisibleSurface->Blit_From(
					VisibleSurface->Get_Rect(),
					cmd_dest,
					*target_surf,
					target_surf->Get_Rect(),
					cmd_dest)) {
				return SubframePresentOutcome::Failed;
			}
		}
		suppress_implicit_presents.reset();

		std::uint64_t const prev_submit_seq = PresenterLastSubmitSeq;
		LastTacticalAttemptStagedSeq = 0;
		PresenterBatchQueued = false;
		PresenterLastFlushOk = false;
		PresenterLastFlushSkipped = false;
		bool present_call_ok = false;
		{
			MTSimHost::ScopedTacticalPresentSubmit tac_submit(true, dest_tac_rect);
			MTStageProf::ScopedStage present_stage(MTProfStage::Subframe_Present);
			present_call_ok = Present_Visible_Surface_Region(*VisibleSurface, dirty_present);
		}
		std::uint64_t const staged_seq = LastTacticalAttemptStagedSeq;
		LastTacticalAttemptStagedSeq = 0;
		bool const attempt_staged_pixels = (staged_seq > prev_submit_seq);
		if (!present_call_ok) {
			if (attempt_staged_pixels) {
				Arm_Retained_Submit(
					true,
					CommittedRenderGeneration,
					staged_seq,
					used_display_tac,
					alpha,
					used_delta,
					cur_band,
					cur_mouse,
					PresenterLastFlushSkipped);
			}
			return SubframePresentOutcome::Failed;
		}
		if (PresenterBatchQueued) {
			PendingBatchPresentActive = true;
			PendingBatchIsSubframe = true;
			PendingBatchGeneration = CommittedRenderGeneration;
			PendingBatchSubmitSeq = PresenterQueuedSubmitSeq;
			PendingBatchTacPixel = used_display_tac;
			PendingBatchAlpha = alpha;
			PendingBatchCamDelta = used_delta;
			PendingBatchBandRect = cur_band;
			PendingBatchCursorPt = cur_mouse;
			if (attempt_staged_pixels) {
				Arm_Retained_Submit(
					true,
					CommittedRenderGeneration,
					PresenterQueuedSubmitSeq,
					used_display_tac,
					alpha,
					used_delta,
					cur_band,
					cur_mouse,
					false);
			}
			return SubframePresentOutcome::Queued;
		}
		if (PresenterLastFlushSkipped) {
			if (attempt_staged_pixels) {
				Arm_Retained_Submit(
					true,
					CommittedRenderGeneration,
					staged_seq,
					used_display_tac,
					alpha,
					used_delta,
					cur_band,
					cur_mouse,
					true);
			}
			return SubframePresentOutcome::Skipped;
		}
		if (!PresenterLastFlushOk) {
			if (attempt_staged_pixels) {
				Arm_Retained_Submit(
					true,
					CommittedRenderGeneration,
					staged_seq,
					used_display_tac,
					alpha,
					used_delta,
					cur_band,
					cur_mouse,
					false);
			}
			return SubframePresentOutcome::Failed;
		}

		TickPresentedAtLeastOnce = true;
		DisplayedTacPixel = used_display_tac;
		LastPresentedAlpha = alpha;
		LastPresentedCamDelta = used_delta;
		LastPresentedBandRect = cur_band;
		LastPresentedCursorPt = cur_mouse;
		LastPresentedCursorImage = cur_mouse_img;
		LastPresentedCursorFrame = cur_mouse_frame;
		return SubframePresentOutcome::Presented;
	}

	bool Materialize_Committed_Fallback_On_Main_Thread(void)
	{
		if (CompositeSurface == nullptr || VisibleSurface == nullptr) {
			return false;
		}
		if (OptionAActiveForLoan
			&& MTRenderQueue::Has_Async_Snapshot()
			&& CapturedSrcTacticalRect.Is_Valid()
			&& Is_Current_View_Compatible_With_Captured()
			&& (TileSurface == nullptr || Captured_Tile_Matches())) {
			bool const same_comp = Captured_Composite_Matches();
			if (TileSurface != nullptr && !CompositeSurface->Blit_From(CapturedSrcTacticalRect, *TileSurface, CapturedSrcTacticalRect)) {
				return false;
			}
			if (!MTRenderQueue::Replay_Async_Snapshot(*CompositeSurface, CapturedSrcTacticalRect, 1.0f, 0, 0, 0, 0)) {
				return false;
			}
			bool has_cmd_bar = same_comp || !CapturedSrcCmdBarRect.Is_Valid();
			if (!same_comp && CapturedSrcCmdBarRect.Is_Valid()
				&& CommandBarStrip.Valid
				&& CommandBarStrip.CapturedGeneration == CommittedRenderGeneration
				&& CommandBarStrip.Width == CapturedSrcCmdBarRect.Width
				&& CommandBarStrip.Height == CapturedSrcCmdBarRect.Height
				&& Intersect(CapturedSrcCmdBarRect, CompositeSurface->Get_Rect()) == CapturedSrcCmdBarRect) {
				has_cmd_bar = CommandBarStrip.Stamp(
					*CompositeSurface,
					CapturedSrcCmdBarRect.X,
					CapturedSrcCmdBarRect.Y);
			}
			Stamp_Hud_Spans(*CompositeSurface, CompositeSurface->Get_Rect(), 0, 0, 0, 0);
			Bind_Captured_Surfaces();
			Record_Materialized_Composite(CompositeSurface, has_cmd_bar, !same_comp);
			MTRenderQueue::Mark_Async_Fallback_Materialized();
		} else if (!Is_Current_Composite_Materialized() || !MTRenderQueue::Last_Async_Fallback_Valid()) {
			bool cmd_ok = false;
			if (!Try_Restore_Composite_From_Option_B(cmd_ok) && !InFallbackRenderRetry) {
				struct RecoverySubframeScreen final : GScreenClass {
					LONG STDMETHODCALLTYPE Is_Visible(CellStruct cell) override { return Map.Is_Visible(cell); }
					void Set_Default_Mouse(MouseType mouse, bool wsmall) override { Map.Set_Default_Mouse(mouse, wsmall); }
					bool Override_Mouse_Shape(MouseType mouse, bool wsmall) override { return Map.Override_Mouse_Shape(mouse, wsmall); }
					void Revert_Mouse_Shape(void) override { Map.Revert_Mouse_Shape(); }
					void Mouse_Small(bool wsmall) override { Map.Mouse_Small(wsmall); }
				};
				InFallbackRenderRetry = true;
				MTRenderQueue::Begin_Committed_Frame();
				if (FallbackRetryTestHandler != nullptr) {
					FallbackRetryTestHandler(FallbackRetryTestCtx);
					if (MTRenderQueue::Last_Async_Fallback_Valid() && CompositeSurface != nullptr) {
						Bind_Captured_Surfaces();
						Record_Materialized_Composite(CompositeSurface, true);
					}
				} else if (ScenarioActive && TacticalActive && TacticalMap != nullptr && Map.Array.Length() > 0) {
					MTInterp::ScopedSubframeRender side_effect_free_subframe(1.0f);
					RecoverySubframeScreen recovery_screen;
					recovery_screen.Flag_To_Redraw(GS_REDRAW_ALL);
					recovery_screen.Render();
				}
				InFallbackRenderRetry = false;
				if (TickPresentedAtLeastOnce || PendingBatchPresentActive) {
					return TickPresentedAtLeastOnce;
				}
			}
			if (!Is_Current_Composite_Materialized() || !MTRenderQueue::Last_Async_Fallback_Valid()) {
				return false;
			}
		}
		if (MouseCursor != nullptr) {
			MouseCursor->Draw_Mouse(CompositeSurface);
		}
		LastTacticalAttemptStagedSeq = 0;
		LastCommittedBlitQueuedOrOk = false;
		CommittedWaitingForBatchFlush = false;
		CommittedWaitingSubmitSeq = 0;
		CommittedBackendPresentSucceeded = false;
		PendingBatchPresentActive = false;
		double const eff_zoom = (TacticalMap != nullptr && TacticalMap->ZoomFactor != 1.0)
			? TacticalMap->ZoomFactor
			: CapturedZoomFactor;
		if ((MaterializedCompositeRestoredFromCache || !MaterializedCompositeHasCmdBar)
			&& eff_zoom != 1.0
			&& !Is_Zoomed_Source_Crop_Fully_Restored(eff_zoom, MaterializedCompositeHasCmdBar)) {
			Record_Materialized_Composite(nullptr);
			MTRenderQueue::Notify_Committed_Background_Blit(false);
			return false;
		}
		bool const shake_clear = (CapturedScreenX == 0 && CapturedScreenY == 0 && Map.ScreenX == 0 && Map.ScreenY == 0);
		if ((MaterializedCompositeRestoredFromCache || !MaterializedCompositeHasCmdBar)
			&& !shake_clear
			&& !MaterializedCompositeHasCmdBar) {
			Record_Materialized_Composite(nullptr);
			MTRenderQueue::Notify_Committed_Background_Blit(false);
			return false;
		}
		bool const publish_restored_rects_only = (MaterializedCompositeRestoredFromCache || !MaterializedCompositeHasCmdBar)
			&& CapturedSrcTacticalRect.Is_Valid()
			&& CapturedDestTacticalRect.Is_Valid()
			&& CapturedVisibleRect.Is_Valid()
			&& (VisibleSurface->Get_Rect() == CapturedVisibleRect)
			&& shake_clear
			&& (eff_zoom == 1.0);
		if (publish_restored_rects_only) {
			bool blit_ok = false;
			Rect dirty_present = CapturedDestTacticalRect;
			bool const include_cmd_bar = MaterializedCompositeHasCmdBar
				&& CapturedSrcCmdBarRect.Is_Valid()
				&& (Map.unknown_byte_5546
					|| Map.ScreenY != 0
					|| (ToolTips != nullptr && ToolTips->IsToolTipShowing()));
			Rect const dest_cmd_rect(
				CapturedDestCmdBarPos.X,
				CapturedDestCmdBarPos.Y,
				CapturedSrcCmdBarRect.Width,
				CapturedSrcCmdBarRect.Height);
			{
				ScopedPrimarySubframeCompose suppress_implicit_presents;
				blit_ok = VisibleSurface->Blit_From(
					VisibleSurface->Get_Rect(),
					CapturedDestTacticalRect,
					*CompositeSurface,
					CompositeSurface->Get_Rect(),
					CapturedSrcTacticalRect);
				if (blit_ok && include_cmd_bar && dest_cmd_rect.Is_Valid()) {
					blit_ok = VisibleSurface->Blit_From(
						VisibleSurface->Get_Rect(),
						dest_cmd_rect,
						*CompositeSurface,
						CompositeSurface->Get_Rect(),
						CapturedSrcCmdBarRect);
					if (blit_ok) {
						dirty_present = Union(dirty_present, dest_cmd_rect);
					}
				}
			}
			if (blit_ok) {
				PresenterBatchQueued = false;
				PresenterLastFlushOk = false;
				PresenterLastFlushSkipped = false;
				MTSimHost::ScopedTacticalPresentSubmit tac_submit(true, CapturedDestTacticalRect);
				bool const pres_ok = Present_Visible_Surface_Region(*VisibleSurface, dirty_present);
				MTSimHost::Notify_Update_Visible_Surface_Result(CompositeSurface, pres_ok);
			} else {
				MTSimHost::Notify_Update_Visible_Surface_Result(CompositeSurface, false);
			}
		} else {
			Update_Visible_Surface(true, CompositeSurface);
		}
		if (CommittedWaitingForBatchFlush) {
			PendingBatchPresentActive = true;
			PendingBatchIsSubframe = false;
			PendingBatchGeneration = CommittedRenderGeneration;
			PendingBatchSubmitSeq = CommittedWaitingSubmitSeq;
			PendingBatchTacPixel = SnapshotTacPixel;
			Arm_Retained_Submit(false, CommittedRenderGeneration, CommittedWaitingSubmitSeq, SnapshotTacPixel);
			return false;
		}
		if (!CommittedBackendPresentSucceeded) {
			return false;
		}
		TickPresentedAtLeastOnce = true;
		DisplayedTacPixel = SnapshotTacPixel;
		return true;
	}
};

SimHostState & Host(void)
{
	static SimHostState state;
	return state;
}

struct ScopedTimerResolution {
	bool Active{false};
	ScopedTimerResolution(void)
	{
		Active = (timeBeginPeriod(1) == TIMERR_NOERROR);
	}
	~ScopedTimerResolution(void)
	{
		if (Active) {
			timeEndPeriod(1);
		}
	}
};

} // namespace

void MTSimHost::Shutdown(void)
{
	Host().Shutdown_All();
}

void MTSimHost::Shutdown_Runtime_And_Host(void)
{
	SimHostState & host = Host();
	if (host.ActiveCheckpointDepth.load(std::memory_order_acquire) > 0) {
		host.DeferredRuntimeShutdownPending.store(true, std::memory_order_release);
		host.Invalidate_Snapshots_On_Main_Thread();
		return;
	}
	host.Shutdown_All();
	MTRuntime::Shutdown();
}

bool MTSimHost::On_Runtime_Pre_Shutdown(void)
{
	SimHostState & host = Host();
	if (host.ActiveCheckpointDepth.load(std::memory_order_acquire) > 0) {
		host.DeferredRuntimeShutdownPending.store(true, std::memory_order_release);
		host.Invalidate_Snapshots_On_Main_Thread();
		return false;
	}
	host.Shutdown_All();
	return true;
}

void MTSimHost::Wait_Idle_And_Reset(void)
{
	SimHostState & host = Host();
	host.Drain_In_Flight_Tick();
	if (host.TerminalShutdownRequested.load(std::memory_order_acquire) || host.Has_Pending_Teardown()) {
		host.Discard_Pending_Main_Thread_Effects();
	} else {
		Apply_Pending_Main_Thread_Effects();
	}
	host.Reset_Transient_Caches(false);
}

void MTSimHost::Invalidate_Render_Snapshots(void)
{
	Host().Invalidate_Snapshots_On_Main_Thread();
}

void MTSimHost::Discard_Render_Snapshots(void)
{
	SimHostState & host = Host();
	host.Record_Materialized_Composite(nullptr);
	MTRenderQueue::Notify_Committed_Background_Blit(false);
	host.Discard_Snapshots_Without_Materialize();
}

bool MTSimHost::Is_Async_Tick_Eligible(void)
{
	if (!MTRuntime::Is_Async_Sim_Enabled()) {
		return false;
	}
	if (Session.Play || Session.Record || Session_WindowInputReplayMode != 0) {
		return false;
	}
	if (SpecialDialog != SDLG_NONE || Debug_Map) {
		return false;
	}
	if (Scen == nullptr || Scen->HoldCount > 0) {
		return false;
	}
	if (!TacticalActive || TacticalMap == nullptr) {
		return false;
	}
	if (Ion_ChronoEffectStage != 0 || Chrono_Effect_Overrides_Display()) {
		return false;
	}
	if (Host().Has_Pending_Teardown()) {
		return false;
	}
	return true;
}

bool MTSimHost::Is_Sim_Loan_Active(void)
{
	SimHostState const & host = Host();
	return host.AsyncTickInFlight.load(std::memory_order_acquire)
		&& !host.SimPausedForCheckpoint.load(std::memory_order_acquire);
}

bool MTSimHost::Is_Async_Ingress_Guarded(void)
{
	SimHostState const & host = Host();
	if (host.SyncDelayLoanActive.load(std::memory_order_acquire)) {
		return true;
	}
	if (!host.AsyncTickInFlight.load(std::memory_order_acquire)) {
		return false;
	}
	if (host.SimPausedForCheckpoint.load(std::memory_order_acquire) && !TacticalActive) {
		return false;
	}
	return true;
}

bool MTSimHost::Should_Block_Live_Mouse_Wheel(void)
{
	SimHostState const & host = Host();
	if (host.Is_Input_Locked_Now()) {
		return true;
	}
	if (host.ActiveCheckpointDepth.load(std::memory_order_acquire) > 0 && !TacticalActive) {
		return true;
	}
	return false;
}

bool MTSimHost::Is_In_Main_Thread_Checkpoint(void)
{
	return Host().ActiveCheckpointDepth.load(std::memory_order_acquire) > 0;
}

bool MTSimHost::Is_On_Sim_Thread(void)
{
	return g_OnSimThread;
}

bool MTSimHost::Last_Tick_Was_Async(void)
{
	return Host().LastTickAsync.load(std::memory_order_relaxed);
}

bool MTSimHost::Request_Deferred_Close(HWND hwnd)
{
	SimHostState & host = Host();
	int const cp_depth = host.ActiveCheckpointDepth.load(std::memory_order_acquire);
	if (cp_depth <= 0
		&& !host.AsyncTickInFlight.load(std::memory_order_acquire)
		&& !host.SyncDelayLoanActive.load(std::memory_order_acquire)) {
		return false;
	}
	host.DeferredCloseHwnd.store(hwnd, std::memory_order_release);
	host.DeferredClosePending.store(true, std::memory_order_release);
	if (cp_depth > 0 && !g_OnSimThread) {
		if (!GameInFocus) {
			host.PendingFocusState.store(0, std::memory_order_relaxed);
			GameInFocus = true;
		}
		PostQuitMessage(0);
	}
	return true;
}

bool MTSimHost::Has_Deferred_Close(void)
{
	return Host().Has_Pending_Teardown();
}

void MTSimHost::Notify_Terminal_Shutdown(void)
{
	SimHostState & host = Host();
	host.TerminalShutdownRequested.store(true, std::memory_order_release);
	host.Discard_Pending_Main_Thread_Effects();
}

bool MTSimHost::Is_Terminal_Shutdown(void)
{
	return Host().TerminalShutdownRequested.load(std::memory_order_acquire);
}

void MTSimHost::Reset_Terminal_Shutdown_For_Test(void)
{
	Host().TerminalShutdownRequested.store(false, std::memory_order_release);
}

bool MTSimHost::Should_Defer_Window_Destroy(void)
{
	SimHostState & host = Host();
	int const cp_depth = host.ActiveCheckpointDepth.load(std::memory_order_acquire);
	if (cp_depth > 0
		|| host.AsyncTickInFlight.load(std::memory_order_acquire)
		|| host.SyncDelayLoanActive.load(std::memory_order_acquire)) {
		host.DeferredWindowDestroyPending.store(true, std::memory_order_release);
		host.Invalidate_Snapshots_On_Main_Thread();
		if (cp_depth > 0 && !g_OnSimThread) {
			if (!GameInFocus) {
				host.PendingFocusState.store(0, std::memory_order_relaxed);
				GameInFocus = true;
			}
			PostQuitMessage(0);
		}
		return true;
	}
	return false;
}

bool MTSimHost::Defer_Emergency_Exit(void)
{
	SimHostState & host = Host();
	int const cp_depth = host.ActiveCheckpointDepth.load(std::memory_order_acquire);
	if (cp_depth > 0
		|| host.AsyncTickInFlight.load(std::memory_order_acquire)
		|| host.SyncDelayLoanActive.load(std::memory_order_acquire)) {
		host.DeferredEmergencyExitPending.store(true, std::memory_order_release);
		host.DeferredWindowDestroyPending.store(true, std::memory_order_release);
		if (!g_OnSimThread) {
			host.Invalidate_Snapshots_On_Main_Thread();
			if (cp_depth > 0) {
				if (!GameInFocus) {
					host.PendingFocusState.store(0, std::memory_order_relaxed);
					GameInFocus = true;
				}
				PostQuitMessage(0);
			}
		}
		return true;
	}
	return false;
}

void MTSimHost::Prepare_For_Exit_Process(int code)
{
	SimHostState & host = Host();
	int const cp_depth = host.ActiveCheckpointDepth.load(std::memory_order_acquire);
	if (g_OnSimThread || cp_depth > 0) {
		host.DeferredExitProcessCode.store(code, std::memory_order_release);
		host.DeferredExitProcessPending.store(true, std::memory_order_release);
		if (!g_OnSimThread) {
			host.Invalidate_Snapshots_On_Main_Thread();
			if (!GameInFocus) {
				host.PendingFocusState.store(0, std::memory_order_relaxed);
				GameInFocus = true;
			}
			PostQuitMessage(0);
		}
		throw AsyncEmergencyExitUnwind{code};
	}
	host.Shutdown_All();
	MTRuntime::Shutdown();
}

void MTSimHost::Destroy_Main_Window_Synchronously_On_Main_Thread(void)
{
	if (g_OnSimThread) {
		return;
	}
	Host().Destroy_Main_Window_On_Main_Thread();
}

void MTSimHost::Enter_Modal_Loop_Scope(void)
{
	Host().ModalLoopScopeDepth.fetch_add(1, std::memory_order_acq_rel);
}

void MTSimHost::Leave_Modal_Loop_Scope(void)
{
	Host().ModalLoopScopeDepth.fetch_sub(1, std::memory_order_acq_rel);
}

bool MTSimHost::Is_Modal_Loop_Scope_Active(void)
{
	return Host().ModalLoopScopeDepth.load(std::memory_order_acquire) > 0;
}

void MTSimHost::Complete_Unexpected_Window_Destroy(bool had_active_dialog)
{
	SimHostState & host = Host();
	if (!had_active_dialog && _dialog_count <= 0 && host.ModalLoopScopeDepth.load(std::memory_order_acquire) <= 0) {
		return;
	}
	if (host.TerminalExitTestHandler != nullptr) {
		host.TerminalExitTestHandler(host.TerminalExitTestCtx);
		return;
	}
	std::exit(EXIT_SUCCESS);
}

void MTSimHost::Set_Suppress_User_Movie_Breakout(bool suppress)
{
	g_SuppressUserMovieBreakout = suppress;
}

bool MTSimHost::Should_Inject_Checkpoint_Close_Breakout(void)
{
	return !g_OnSimThread && Is_In_Main_Thread_Checkpoint() && Has_Deferred_Close();
}

bool MTSimHost::Should_Suppress_Checkpoint_User_Breakout(void)
{
	return !g_OnSimThread && g_SuppressUserMovieBreakout && Is_In_Main_Thread_Checkpoint() && !Has_Deferred_Close();
}

bool MTSimHost::Is_Composing_Primary_Subframe(void)
{
	return g_PrimarySubframeComposeDepth > 0;
}

bool MTSimHost::Handles_Live_Cursor_Present(void)
{
	if (g_OnSimThread) {
		return false;
	}
	SimHostState const & host = Host();
	if (!GameInFocus || Session_WindowInputReplayMode != 0 || _dialog_count > 0 || SpecialDialog != SDLG_NONE) {
		return false;
	}
	if (host.ActiveCheckpointDepth.load(std::memory_order_acquire) > 0
		|| host.SimPausedForCheckpoint.load(std::memory_order_acquire)
		|| host.ModalLoopScopeDepth.load(std::memory_order_acquire) > 0
		|| host.OsModalSizeMoveActive.load(std::memory_order_acquire)
		|| host.Has_Pending_Teardown()) {
		return false;
	}
	bool const async_loan = host.AsyncTickInFlight.load(std::memory_order_acquire);
	bool const sync_delay_loan = host.SyncDelayLoanActive.load(std::memory_order_acquire);
	if (async_loan || sync_delay_loan) {
		if (host.LatchedWorld.DebugMap) {
			return false;
		}
	} else {
		if (!InMainLoop || !TacticalActive || TacticalMap == nullptr || Debug_Map) {
			return false;
		}
		if (Scen != nullptr && (Scen->IsGamePaused || Scen->HoldCount > 0)) {
			return false;
		}
		if (Map.ScreenX != 0 || Map.ScreenY != 0) {
			return false;
		}
	}
	if (!host.Captured_Visible_Matches()
		|| !host.CapturedDestTacticalRect.Is_Valid()
		|| !host.CapturedSrcTacticalRect.Is_Valid()) {
		return false;
	}
	bool const option_b_ready = host.OptionBFallback.Valid
		&& (host.OptionBFallback.CapturedGeneration == host.CommittedRenderGeneration)
		&& (host.CapturedZoomFactor == 1.0)
		&& (host.CapturedScreenX == 0 && host.CapturedScreenY == 0);
	return host.OptionAActiveForLoan || option_b_ready;
}

void MTSimHost::Wait_Sim_Tick_Done_For_Modal_Loop(void)
{
	SimHostState & host = Host();
	if (!host.AsyncTickInFlight.load(std::memory_order_acquire)
		|| g_OnSimThread
		|| host.ActiveCheckpointDepth.load(std::memory_order_acquire) > 0) {
		return;
	}
	HANDLE handles[2] = {host.SimDoneEvent, host.MainThreadCallEvent};
	while (!host.SimTickDone.load(std::memory_order_acquire)) {
		host.Service_Pending_Main_Call();
		if (host.SimTickDone.load(std::memory_order_acquire)) {
			break;
		}
		WaitForMultipleObjects(2, handles, FALSE, 5);
	}
}

void MTSimHost::Set_OS_Modal_Size_Move(bool active)
{
	Host().OsModalSizeMoveActive.store(active, std::memory_order_release);
}

bool MTSimHost::Is_Replaying_Barrier_Input(void)
{
	return g_BarrierInputReplayDepth > 0;
}

bool MTSimHost::Get_Replay_Modifier_Override(std::uint8_t & out_mask)
{
	if (!g_ReplayModifierOverrideActive) {
		return false;
	}
	out_mask = g_ReplayModifierOverrideMask;
	return true;
}

void MTSimHost::Purge_Queued_Keyboard_Input_On_Main_Thread(void)
{
	if (g_OnSimThread) {
		return;
	}
	SimHostState & host = Host();
	host.AsyncInputQueue.erase(
		std::remove_if(
			host.AsyncInputQueue.begin(),
			host.AsyncInputQueue.end(),
			[](AsyncInputEntry const & entry) {
				return entry.Kind == AsyncInputEntryKind::Key;
			}),
		host.AsyncInputQueue.end());
}

void MTSimHost::Begin_Tactical_Present_Submit(Rect const & dest_screen_rect)
{
	++g_TacticalPresentSubmitDepth;
	if (!g_OnSimThread) {
		SimHostState & host = Host();
		host.LatestSubmittedTacticalRect = dest_screen_rect;
		if (g_TacticalPresentSubmitDepth == 1) {
			host.LastTacticalAttemptStagedSeq = 0;
		}
	}
}

void MTSimHost::End_Tactical_Present_Submit(void)
{
	--g_TacticalPresentSubmitDepth;
}

void MTSimHost::Notify_Update_Visible_Surface_Result(Surface const * src_surface, bool succeeded)
{
	SimHostState & host = Host();
	std::uint64_t const staged_seq = host.LastTacticalAttemptStagedSeq;
	host.LastTacticalAttemptStagedSeq = 0;
	if (src_surface == CompositeSurface) {
		Point2D const tac_px = (host.DirectRenderDepth > 0 || (host.InCommittedRenderBracket && !host.CommittedRenderActive))
			? ((TacticalMap != nullptr) ? Point2D(TacticalMap->TacPixelX, TacticalMap->TacPixelY) : host.SnapshotTacPixel)
			: host.SnapshotTacPixel;
		bool const staged_this_attempt = (staged_seq != 0 && staged_seq == host.PresenterLastSubmitSeq);
		if (!succeeded) {
			host.LastCommittedBlitQueuedOrOk = false;
			host.CommittedWaitingForBatchFlush = false;
			host.CommittedWaitingSubmitSeq = 0;
			host.CommittedBackendPresentSucceeded = false;
			if (staged_this_attempt && MTRenderQueue::Last_Async_Fallback_Valid()) {
				host.Arm_Retained_Submit(
					false,
					host.CommittedRenderGeneration,
					staged_seq,
					tac_px,
					-1.0f,
					Point2D(999999, 999999),
					Rect(-1, -1, -1, -1),
					Point2D(-9999, -9999),
					host.PresenterLastFlushSkipped);
			}
		} else if (host.PresenterBatchQueued) {
			host.LastCommittedBlitQueuedOrOk = true;
			host.CommittedWaitingForBatchFlush = true;
			host.CommittedWaitingSubmitSeq = host.PresenterQueuedSubmitSeq;
			host.CommittedBackendPresentSucceeded = false;
			if (staged_this_attempt && MTRenderQueue::Last_Async_Fallback_Valid()) {
				host.Arm_Retained_Submit(
					false,
					host.CommittedRenderGeneration,
					host.PresenterQueuedSubmitSeq,
					tac_px,
					-1.0f,
					Point2D(999999, 999999),
					Rect(-1, -1, -1, -1),
					Point2D(-9999, -9999),
					false);
			}
		} else {
			host.LastCommittedBlitQueuedOrOk = true;
			host.CommittedWaitingForBatchFlush = false;
			host.CommittedWaitingSubmitSeq = 0;
			host.CommittedBackendPresentSucceeded = host.PresenterLastFlushOk;
			if (!host.PresenterLastFlushOk && staged_this_attempt && MTRenderQueue::Last_Async_Fallback_Valid()) {
				host.Arm_Retained_Submit(
					false,
					host.CommittedRenderGeneration,
					staged_seq,
					tac_px,
					-1.0f,
					Point2D(999999, 999999),
					Rect(-1, -1, -1, -1),
					Point2D(-9999, -9999),
					host.PresenterLastFlushSkipped);
			}
		}
	}
}

void MTSimHost::Notify_Presenter_Frame_Submitted(
	std::uint64_t submit_seq,
	int left,
	int top,
	int right,
	int bottom,
	bool is_full)
{
	SimHostState & host = Host();
	host.PresenterLastSubmitSeq = submit_seq;
	Rect const submit_rect(left, top, right - left, bottom - top);
	if (g_TacticalPresentSubmitDepth > 0) {
		host.LastTacticalAttemptStagedSeq = submit_seq;
		host.PendingTacticalScreenRect = host.LatestSubmittedTacticalRect.Is_Valid()
			? host.LatestSubmittedTacticalRect
			: submit_rect;
		host.Clear_Retained_Submit();
		return;
	}
	if (host.CommittedWaitingForBatchFlush || host.PendingBatchPresentActive || host.RetainedSubmitActive) {
		bool const overwrites_tactical = is_full
			|| !host.PendingTacticalScreenRect.Is_Valid()
			|| (submit_rect.Is_Valid() && Intersect(submit_rect, host.PendingTacticalScreenRect).Is_Valid());
		if (overwrites_tactical) {
			host.CommittedWaitingForBatchFlush = false;
			host.CommittedWaitingSubmitSeq = 0;
			host.CommittedBackendPresentSucceeded = false;
			host.PendingBatchPresentActive = false;
			host.PendingBatchSubmitSeq = 0;
			host.Clear_Retained_Submit();
		}
	}
}

void MTSimHost::Notify_Presenter_Batch_Queued(std::uint64_t submit_seq)
{
	SimHostState & host = Host();
	host.PresenterBatchQueued = true;
	host.PresenterQueuedSubmitSeq = submit_seq;
	host.PresenterLastFlushOk = false;
	host.PresenterLastFlushSkipped = false;
}

void MTSimHost::Notify_Presenter_Flush_Result(std::uint64_t submit_seq, bool draw_ok, bool draw_skipped)
{
	SimHostState & host = Host();
	bool const completed_draw = draw_ok && !draw_skipped;
	host.PresenterBatchQueued = false;
	host.PresenterLastFlushOk = completed_draw;
	host.PresenterLastFlushSkipped = draw_ok && draw_skipped;
	if (host.CommittedWaitingForBatchFlush) {
		host.CommittedWaitingForBatchFlush = false;
		host.CommittedBackendPresentSucceeded = completed_draw
			&& (host.CommittedWaitingSubmitSeq != 0 && submit_seq >= host.CommittedWaitingSubmitSeq);
		host.CommittedWaitingSubmitSeq = 0;
	}
	if (host.PendingBatchPresentActive) {
		host.PendingBatchPresentActive = false;
		if (completed_draw
			&& host.PendingBatchGeneration == host.CommittedRenderGeneration
			&& (host.PendingBatchSubmitSeq != 0 && submit_seq >= host.PendingBatchSubmitSeq)) {
			host.TickPresentedAtLeastOnce = true;
			host.DisplayedTacPixel = host.PendingBatchTacPixel;
			if (host.PendingBatchIsSubframe) {
				host.LastPresentedAlpha = host.PendingBatchAlpha;
				host.LastPresentedCamDelta = host.PendingBatchCamDelta;
				host.LastPresentedBandRect = host.PendingBatchBandRect;
				host.LastPresentedCursorPt = host.PendingBatchCursorPt;
			}
		}
		host.PendingBatchSubmitSeq = 0;
	}
	if (completed_draw) {
		if (host.RetainedSubmitActive && host.RetainedSubmitSeq != 0 && submit_seq >= host.RetainedSubmitSeq) {
			host.DisplayedTacPixel = host.RetainedSubmitTacPixel;
			if (host.RetainedSubmitGeneration == host.CommittedRenderGeneration) {
				host.TickPresentedAtLeastOnce = true;
				if (host.RetainedSubmitIsSubframe) {
					host.LastPresentedAlpha = host.RetainedSubmitAlpha;
					host.LastPresentedCamDelta = host.RetainedSubmitCamDelta;
					host.LastPresentedBandRect = host.RetainedSubmitBandRect;
					host.LastPresentedCursorPt = host.RetainedSubmitCursorPt;
				}
			}
			host.Clear_Retained_Submit();
		}
	} else if (host.RetainedSubmitActive && host.RetainedSubmitSeq != 0 && submit_seq >= host.RetainedSubmitSeq) {
		host.RetainedSubmitWasSkipped = (draw_ok && draw_skipped);
	}
}

void MTSimHost::Notify_Presenter_Pending_Canceled(void)
{
	SimHostState & host = Host();
	host.PresenterBatchQueued = false;
	host.PresenterQueuedSubmitSeq = 0;
	host.PresenterLastFlushOk = false;
	host.PresenterLastFlushSkipped = false;
	host.CommittedWaitingForBatchFlush = false;
	host.CommittedWaitingSubmitSeq = 0;
	host.CommittedBackendPresentSucceeded = false;
	host.PendingBatchPresentActive = false;
	host.PendingBatchSubmitSeq = 0;
	host.Clear_Retained_Submit();
}

bool MTSimHost::Can_Publish_Committed_Composite(void)
{
	return MTRenderQueue::Last_Async_Fallback_Valid();
}

std::uint64_t MTSimHost::Committed_Render_Generation_For_Test(void)
{
	return Host().CommittedRenderGeneration;
}

void MTSimHost::Set_Emergency_Exit_Handler_For_Test(EmergencyExitTestFn fn, void * context)
{
	SimHostState & host = Host();
	host.EmergencyExitTestHandler = fn;
	host.EmergencyExitTestCtx = context;
}

void MTSimHost::Set_Terminal_Exit_Handler_For_Test(TerminalExitTestFn fn, void * context)
{
	SimHostState & host = Host();
	host.TerminalExitTestHandler = fn;
	host.TerminalExitTestCtx = context;
}

void MTSimHost::Set_Fallback_Retry_Handler_For_Test(CallbackFn fn, void * context)
{
	SimHostState & host = Host();
	host.FallbackRetryTestHandler = fn;
	host.FallbackRetryTestCtx = context;
}

void MTSimHost::Set_Simulated_Modifier_State_For_Test(bool enable, std::uint8_t mask)
{
	SimHostState & host = Host();
	host.SimulatedModifiersEnabled = enable;
	host.SimulatedModifierMask = mask;
	host.Sync_Initial_Modifiers();
}

void MTSimHost::Set_Input_Locked_For_Test(bool locked)
{
	SimHostState & host = Host();
	host.ForcedInputLockForTest = locked;
	host.LatchedWorld.IgnoreInput = locked;
}

bool MTSimHost::Did_Tick_Present_For_Test(void)
{
	return Host().TickPresentedAtLeastOnce;
}

Point2D MTSimHost::Displayed_Tac_Pixel_For_Test(void)
{
	return Host().DisplayedTacPixel;
}

void MTSimHost::Set_Force_Async_For_Test(bool force)
{
	Host().ForceAsyncForTest.store(force, std::memory_order_relaxed);
}

bool MTSimHost::Force_Async_For_Test(void)
{
	return Host().ForceAsyncForTest.load(std::memory_order_relaxed);
}

bool MTSimHost::Is_Sim_Tick_Done_For_Test(void)
{
	return Host().SimTickDone.load(std::memory_order_acquire);
}

DWORD MTSimHost::Sim_Thread_Id_For_Test(void)
{
	SimHostState & host = Host();
	if (!host.Ensure_Thread_Started()) {
		return 0;
	}
	return host.SimThreadId.load(std::memory_order_relaxed);
}

void MTSimHost::Set_Deferred_Close_Handler_For_Test(DeferredCloseTestFn fn, void * context)
{
	SimHostState & host = Host();
	host.DeferredCloseTestHandler = fn;
	host.DeferredCloseTestCtx = context;
}

void MTSimHost::Execute_Logic_Tick_Raw(
	CallbackFn logic_fn,
	void * logic_ctx,
	CallbackFn ui_pump_fn,
	void * ui_pump_ctx)
{
	if (logic_fn == nullptr) {
		return;
	}

	SimHostState & host = Host();
	bool const force_test = host.ForceAsyncForTest.load(std::memory_order_relaxed);
	bool const eligible = !host.AsyncTickInFlight.load(std::memory_order_relaxed)
		&& !g_OnSimThread
		&& (force_test || Is_Async_Tick_Eligible())
		&& host.Ensure_Thread_Started();

	if (!eligible) {
		host.LastTickAsync.store(false, std::memory_order_relaxed);
		logic_fn(logic_ctx);
		return;
	}

	LONGLONG const tick_start = host.Now_Qpc();
	if (host.LastTickStartQpc > 0 && host.QpcFreq > 0) {
		double const prev_ms = static_cast<double>(tick_start - host.LastTickStartQpc) * 1000.0 / static_cast<double>(host.QpcFreq);
		if (prev_ms >= 1.0 && prev_ms <= 1000.0) {
			host.EwmaTickMs = host.EwmaTickMs * 0.8 + prev_ms * 0.2;
		}
	}
	host.LastTickStartQpc = tick_start;
	host.SimLoanStartQpc = tick_start;
	host.LastCameraUpdateQpc = tick_start;
	host.LatchedWorld.IgnoreInput = IgnoreInput || (Scen != nullptr && Scen->IsInputLocked);

	if (!force_test && TacticalMap != nullptr) {
		host.Latch_World_State_On_Main_Thread();
		host.Sync_Initial_Modifiers();
		host.LoanStartTacticalCoord = TacticalMap->Get_Tactical_Position();
		host.LoanStartTacPixel = Point2D(TacticalMap->TacPixelX, TacticalMap->TacPixelY);
		host.LiveTacticalCoord = host.LoanStartTacticalCoord;
		host.LiveTacPixel = host.LoanStartTacPixel;
		host.CameraFracX = 0.0;
		host.CameraFracY = 0.0;
		host.IntegratedKeyboardScroll = false;
		host.ActiveInputTacticalRect = host.CapturedDestTacticalRect.Is_Valid()
			? host.CapturedDestTacticalRect
			: TacticalRect;
	}

	host.MainThreadId.store(GetCurrentThreadId(), std::memory_order_relaxed);
	host.CapturedSimException = nullptr;
	host.CurrentLogicFn = logic_fn;
	host.CurrentLogicCtx = logic_ctx;

	ResetEvent(host.SimDoneEvent);
	ResetEvent(host.MainThreadCallEvent);
	host.SimTickDone.store(false, std::memory_order_relaxed);
	host.MainCallPending.store(false, std::memory_order_relaxed);
	host.SimPausedForCheckpoint.store(false, std::memory_order_relaxed);
	host.LastTickAsync.store(true, std::memory_order_relaxed);
	host.AsyncTickInFlight.store(true, std::memory_order_release);

	ScopedTimerResolution timer_res;
	SetEvent(host.SimStartEvent);

	std::exception_ptr pump_exception = nullptr;
	HANDLE wait_handles[2] = {host.SimDoneEvent, host.MainThreadCallEvent};
	while (!host.SimTickDone.load(std::memory_order_acquire)) {
		host.Service_Pending_Main_Call();
		if (host.SimTickDone.load(std::memory_order_acquire)) {
			break;
		}
		if (ui_pump_fn != nullptr && pump_exception == nullptr
			&& !host.Has_Pending_Teardown()) {
			g_InsidePumpWait = false;
			try {
				ui_pump_fn(ui_pump_ctx);
			} catch (...) {
				pump_exception = std::current_exception();
			}
			host.Service_Pending_Main_Call();
			if (host.SimTickDone.load(std::memory_order_acquire)) {
				break;
			}
			if (!g_InsidePumpWait && !host.MainCallPending.load(std::memory_order_acquire)) {
				WaitForMultipleObjects(2, wait_handles, FALSE, 1);
			}
		} else {
			WaitForMultipleObjects(2, wait_handles, FALSE, 2);
		}
	}

	std::atomic_thread_fence(std::memory_order_acquire);
	host.AsyncTickInFlight.store(false, std::memory_order_release);
	if (host.QpcFreq > 0) {
		double const sim_elapsed_ms = static_cast<double>(host.Now_Qpc() - tick_start) * 1000.0 / static_cast<double>(host.QpcFreq);
		host.EwmaSimMs = std::clamp(host.EwmaSimMs * 0.8 + sim_elapsed_ms * 0.2, 1.0, 250.0);
	}

	std::exception_ptr sim_exception = host.CapturedSimException;
	host.CapturedSimException = nullptr;

	if (host.Has_Pending_Teardown()) {
		host.Discard_Pending_Main_Thread_Effects();
	} else if (!force_test && sim_exception == nullptr && pump_exception == nullptr) {
		Apply_Pending_Main_Thread_Effects();
		Commit_Barrier_Input_And_Camera();
	}

	host.Process_Deferred_Close_After_Tick();

	if (sim_exception != nullptr) {
		try {
			std::rethrow_exception(sim_exception);
		} catch (AsyncEmergencyExitUnwind const &) {
		}
	}
	if (pump_exception != nullptr) {
		try {
			std::rethrow_exception(pump_exception);
		} catch (AsyncEmergencyExitUnwind const &) {
		}
	}
}

void MTSimHost::Run_On_Main_Thread_Raw(CallbackFn fn, void * context)
{
	if (fn == nullptr) {
		return;
	}
	SimHostState & host = Host();
	if (!g_OnSimThread || !host.AsyncTickInFlight.load(std::memory_order_acquire)) {
		fn(context);
		return;
	}

	std::lock_guard<std::mutex> lock(host.CheckpointMutex);
	host.PendingMainFn = fn;
	host.PendingMainCtx = context;
	host.CapturedMainException = nullptr;
	host.SimPausedForCheckpoint.store(true, std::memory_order_release);
	host.MainCallPending.store(true, std::memory_order_release);
	SetEvent(host.MainThreadCallEvent);

	WaitForSingleObject(host.MainThreadCallDoneEvent, INFINITE);
	std::atomic_thread_fence(std::memory_order_acquire);

	if (host.CapturedMainException != nullptr) {
		std::exception_ptr ex = host.CapturedMainException;
		host.CapturedMainException = nullptr;
		std::rethrow_exception(ex);
	}
}

void MTSimHost::Defer_Palette_Tint(int r, int g, int b, bool tint)
{
	SimHostState & host = Host();
	std::lock_guard<std::mutex> lock(host.PaletteTint.Mutex);
	if (!host.PaletteTint.Queue.empty() && host.PaletteTint.Queue.back().Tint == tint && r != -1) {
		host.PaletteTint.Queue.back() = {r, g, b, tint};
	} else {
		host.PaletteTint.Queue.push_back({r, g, b, tint});
	}
}

void MTSimHost::Defer_Tactical_Redraw(void)
{
	Host().PendingTacticalRedraw.store(true, std::memory_order_relaxed);
}

void MTSimHost::Defer_Focus_Change(bool in_focus)
{
	Host().PendingFocusState.store(in_focus ? 1 : 0, std::memory_order_relaxed);
}

void MTSimHost::Apply_Pending_Main_Thread_Effects(void)
{
	SimHostState & host = Host();
	if (host.TerminalShutdownRequested.load(std::memory_order_acquire) || host.Has_Pending_Teardown()) {
		host.Discard_Pending_Main_Thread_Effects();
		return;
	}
	{
		std::vector<PaletteTintCall> calls;
		{
			std::lock_guard<std::mutex> lock(host.PaletteTint.Mutex);
			calls.swap(host.PaletteTint.Queue);
		}
		for (PaletteTintCall const & call : calls) {
			for (int i = 0; i < TileDrawers.Count(); ++i) {
				TileDrawers[i]->Apply_Tint(call.R, call.G, call.B, call.Tint);
			}
			for (int i = 0; i < ColorSchemes.Count(); ++i) {
				ColorScheme * scheme = ColorSchemes[i];
				if (scheme != nullptr && scheme->IntensityLevels > 1 && scheme->Converter != nullptr) {
					scheme->Converter->Apply_Tint(call.R, call.G, call.B, call.Tint);
				}
			}
			UpdateHashPalLighting(call.R, call.G, call.B, call.Tint);
		}
		if (!calls.empty()) {
			Map.Flag_To_Redraw(GS_REDRAW_TACTICAL);
		}
	}

	int const focus = host.PendingFocusState.exchange(-1, std::memory_order_acq_rel);
	if (MainWindow != nullptr) {
		if (focus == 0) {
			Focus_Loss();
		} else if (focus == 1) {
			Focus_Restore();
		}
	}

	if (host.PendingTacticalRedraw.exchange(false, std::memory_order_acq_rel)) {
		Map.Flag_To_Redraw(GS_REDRAW_TACTICAL);
	}
}

bool MTSimHost::Begin_Direct_Render_If_Uncommitted(void)
{
	if (g_OnSimThread) {
		return false;
	}
	SimHostState & host = Host();
	if (host.InCommittedRenderBracket || host.DirectRenderDepth > 0) {
		return false;
	}
	host.DirectRenderDepth = 1;
	if (!host.InFallbackRenderRetry) {
		++host.CommittedRenderGeneration;
	}
	host.Discard_Snapshots_Without_Materialize();
	host.Record_Materialized_Composite(nullptr);
	host.LastTacticalAttemptStagedSeq = 0;
	host.PresenterBatchQueued = false;
	host.PresenterQueuedSubmitSeq = 0;
	host.PresenterLastFlushOk = false;
	host.PresenterLastFlushSkipped = false;
	host.LastCommittedBlitQueuedOrOk = false;
	host.CommittedWaitingForBatchFlush = false;
	host.CommittedWaitingSubmitSeq = 0;
	host.CommittedBackendPresentSucceeded = false;
	host.PendingBatchPresentActive = false;
	host.PendingBatchSubmitSeq = 0;
	if (!host.InFallbackRenderRetry) {
		host.TickPresentedAtLeastOnce = false;
	}
	MTRenderQueue::Begin_Committed_Frame();
	return true;
}

void MTSimHost::End_Direct_Render_If_Uncommitted(bool active)
{
	if (!active) {
		return;
	}
	SimHostState & host = Host();
	host.DirectRenderDepth = 0;
	host.Bind_Captured_Surfaces();
	Point2D const cur_tac_px = (TacticalMap != nullptr)
		? Point2D(TacticalMap->TacPixelX, TacticalMap->TacPixelY)
		: host.SnapshotTacPixel;
	if (!host.InFallbackRenderRetry) {
		host.SnapshotTacPixel = cur_tac_px;
		if (TacticalMap != nullptr) {
			host.SnapshotTacticalCoord = TacticalMap->Get_Tactical_Position();
		}
	}
	bool const fallback_valid = MTRenderQueue::Last_Async_Fallback_Valid();
	host.Record_Materialized_Composite(fallback_valid ? CompositeSurface : nullptr);
	if (host.CommittedWaitingForBatchFlush) {
		host.TickPresentedAtLeastOnce = false;
		if (fallback_valid) {
			host.PendingBatchPresentActive = true;
			host.PendingBatchIsSubframe = false;
			host.PendingBatchGeneration = host.CommittedRenderGeneration;
			host.PendingBatchSubmitSeq = host.CommittedWaitingSubmitSeq;
			host.PendingBatchTacPixel = cur_tac_px;
		}
	} else {
		bool const present_ok = host.CommittedBackendPresentSucceeded && fallback_valid;
		host.TickPresentedAtLeastOnce = present_ok;
		if (present_ok) {
			host.DisplayedTacPixel = cur_tac_px;
		}
	}
	if (fallback_valid && CompositeSurface != nullptr && VisibleSurface != nullptr && TileSurface != nullptr
		&& TacticalRect.Is_Valid() && Map.ScreenX == 0 && Map.ScreenY == 0) {
		int const sb_width = (!Debug_Map && SidebarSurface != nullptr) ? SidebarSurface->Get_Width() : SidebarWidth;
		Compute_Subframe_Geometry(
			TacticalRect,
			TileSurface->Get_Rect(),
			CompositeSurface->Get_Rect(),
			VisibleSurface->Get_Rect(),
			Shell_TacticalCommandBarRect,
			Options.IsSidebarOnRight || Debug_Map,
			sb_width,
			host.CapturedSrcTacticalRect,
			host.CapturedDestTacticalRect,
			host.ReplayBiasX,
			host.CapturedSrcCmdBarRect,
			host.CapturedDestCmdBarPos);
		if (host.CapturedSrcTacticalRect.Is_Valid()) {
			host.OptionBFallback.Capture(*CompositeSurface, host.CapturedSrcTacticalRect, host.CommittedRenderGeneration, cur_tac_px);
			host.Capture_Command_Bar_For_Fallback();
		}
	} else {
		host.OptionBFallback.Valid = false;
	}
}

void MTSimHost::Begin_Committed_Render(void)
{
	SimHostState & host = Host();
	host.InCommittedRenderBracket = true;
	host.BackgroundPassReported = false;
	host.BackgroundTileModified = false;
	host.BackgroundCameraScrolled = false;
	host.PanHistoryDeferred = false;
	if (host.CameraScrolledRecently > 0) {
		--host.CameraScrolledRecently;
	}
	++host.CommittedRenderGeneration;
	host.CommittedRenderActive = false;
	host.OptionAArmedThisRender = false;
	host.OptionAActiveForLoan = false;
	host.SuppressCurrentCommittedBlit = false;
	host.Record_Materialized_Composite(nullptr);
	host.LastTacticalAttemptStagedSeq = 0;
	host.PresenterBatchQueued = false;
	host.PresenterQueuedSubmitSeq = 0;
	host.PresenterLastFlushOk = false;
	host.PresenterLastFlushSkipped = false;
	host.LastCommittedBlitQueuedOrOk = false;
	host.CommittedWaitingForBatchFlush = false;
	host.CommittedWaitingSubmitSeq = 0;
	host.CommittedBackendPresentSucceeded = false;
	host.PendingBatchPresentActive = false;
	host.PendingBatchSubmitSeq = 0;
	host.OptionBFallback.Valid = false;
	host.StampCommandBarOnSubframe = false;
	host.TickPresentedAtLeastOnce = false;
	host.HudSpans.clear();
	host.HudPixels.clear();
	MTRenderQueue::Begin_Committed_Frame();

	bool const want_async_subframes = (host.ForceAsyncForTest.load(std::memory_order_relaxed) && TacticalActive && !host.Has_Pending_Teardown())
		|| Is_Async_Tick_Eligible()
		|| (FrameTimer.Value() > 0 && MTInterp::Is_Enabled() && TacticalActive && TacticalMap != nullptr && Scen != nullptr
			&& !Session.Play && SpecialDialog == SDLG_NONE && !Chrono_Effect_Overrides_Display());
	if (!want_async_subframes || TacticalMap == nullptr || CompositeSurface == nullptr || VisibleSurface == nullptr || TileSurface == nullptr) {
		return;
	}

	host.CommittedRenderActive = true;
	host.Bind_Captured_Surfaces();
	host.CapturedTacticalRect = TacticalRect;

	int const sb_width = (!Debug_Map && SidebarSurface != nullptr) ? SidebarSurface->Get_Width() : SidebarWidth;
	Compute_Subframe_Geometry(
		TacticalRect,
		TileSurface->Get_Rect(),
		CompositeSurface->Get_Rect(),
		VisibleSurface->Get_Rect(),
		Shell_TacticalCommandBarRect,
		Options.IsSidebarOnRight || Debug_Map,
		sb_width,
		host.CapturedSrcTacticalRect,
		host.CapturedDestTacticalRect,
		host.ReplayBiasX,
		host.CapturedSrcCmdBarRect,
		host.CapturedDestCmdBarPos);

	Point2D const prev_snap_px = host.SnapshotTacPixel;
	host.SnapshotTacticalCoord = TacticalMap->Get_Tactical_Position();
	host.SnapshotTacPixel = Point2D(TacticalMap->TacPixelX, TacticalMap->TacPixelY);
	host.LoanStartTacticalCoord = host.SnapshotTacticalCoord;
	host.LoanStartTacPixel = host.SnapshotTacPixel;
	host.LiveTacticalCoord = host.SnapshotTacticalCoord;
	host.LiveTacPixel = host.SnapshotTacPixel;
	host.CameraTeleportLocked = (Frame > 0)
		&& (std::abs(host.SnapshotTacPixel.X - prev_snap_px.X) > PAN_HISTORY_MARGIN_X
			|| std::abs(host.SnapshotTacPixel.Y - prev_snap_px.Y) > PAN_HISTORY_MARGIN_Y);

	bool const can_try_option_a = (Frame > 0)
		&& !host.InFallbackRenderRetry
		&& MTInterp::Is_Enabled()
		&& MTRuntime::Render_Enabled()
		&& (TacticalMap->ZoomFactor == 1.0)
		&& !Planning_Active()
		&& (Map.ScreenX == 0 && Map.ScreenY == 0)
		&& host.CapturedSrcTacticalRect.Is_Valid()
		&& host.CapturedDestTacticalRect.Is_Valid();
	host.OptionAArmedThisRender = can_try_option_a;
}

void MTSimHost::Notify_Tactical_Background_Pass(bool tile_modified, bool camera_scrolled)
{
	SimHostState & host = Host();
	host.BackgroundPassReported = true;
	host.BackgroundTileModified |= tile_modified;
	if (tile_modified) {
		++host.TileModifiedGeneration;
	}
	if (camera_scrolled) {
		host.BackgroundCameraScrolled = true;
		host.CameraScrolledRecently = 4;
	}
}

void MTSimHost::On_Committed_Background_And_Sidebar_Ready(void)
{
	SimHostState & host = Host();
	if (!host.CommittedRenderActive || TileSurface == nullptr || CompositeSurface == nullptr
		|| !MTRenderQueue::Last_Async_Fallback_Valid()) {
		host.OptionAArmedThisRender = false;
		return;
	}

	host.Bind_Captured_Surfaces();
	bool const skip_if_unchanged = host.BackgroundPassReported && !host.BackgroundTileModified;
	bool const stationary = host.BackgroundPassReported && host.OptionAArmedThisRender
		&& !host.BackgroundCameraScrolled && host.CameraScrolledRecently == 0;
	if (stationary && (host.BackgroundTileModified || !host.PanHistory.Valid
		|| host.PanHistory.AnchoredTacPixel != host.SnapshotTacPixel)) {
		host.PanHistory.Clear();
		host.PanHistoryDeferred = true;
		MTStageProf::Add_Counter(MTProfCounter::PanHistorySkipped);
	} else {
		host.PanHistory.Update_From_Tile_Surface(*TileSurface, host.CapturedSrcTacticalRect, host.SnapshotTacPixel,
			skip_if_unchanged, host.TileModifiedGeneration);
	}

	host.StampCommandBarOnSubframe = false;
	if (host.CapturedSrcCmdBarRect.Is_Valid()) {
		if (Map.unknown_byte_5546) {
			host.CommandBarStrip.Capture(*CompositeSurface, host.CapturedSrcCmdBarRect, host.CommittedRenderGeneration);
			host.StampCommandBarOnSubframe = host.CommandBarStrip.Valid;
		} else if (VisibleSurface != nullptr) {
			Rect const vis_bar(
				host.CapturedDestCmdBarPos.X,
				host.CapturedDestCmdBarPos.Y,
				host.CapturedSrcCmdBarRect.Width,
				host.CapturedSrcCmdBarRect.Height);
			host.CommandBarStrip.Capture(*VisibleSurface, vis_bar, host.CommittedRenderGeneration);
		}
	}

	if (host.OptionAArmedThisRender) {
		MTRenderQueue::Arm_Async_Snapshot_Capture(TileSurface, host.CapturedSrcTacticalRect);
	}
}

bool MTSimHost::Is_Option_A_Capture_Armed(void)
{
	return Host().OptionAArmedThisRender;
}

bool MTSimHost::Is_Capturing_Hud_Overlays(void)
{
	SimHostState const & host = Host();
	return host.CommittedRenderActive && MTRenderQueue::Last_Async_Snapshot_Captured() && MTRenderQueue::Has_Async_Snapshot();
}

Surface * MTSimHost::Begin_Hud_Overlay_Redirect(Surface * & out_saved_composite, Surface * & out_saved_logical)
{
	out_saved_composite = CompositeSurface;
	out_saved_logical = LogicalSurface;
	SimHostState & host = Host();
	if (!Is_Capturing_Hud_Overlays() || CompositeSurface == nullptr) {
		return nullptr;
	}
	host.Ensure_Hud_Scratch(CompositeSurface->Get_Width(), CompositeSurface->Get_Height());
	if (!host.HudScratch) {
		return nullptr;
	}
	CompositeSurface = host.HudScratch.get();
	LogicalSurface = host.HudScratch.get();
	host.HudScratch->Reset_Touched();
	return host.HudScratch.get();
}

void MTSimHost::End_Hud_Overlay_Redirect(Surface * saved_composite, Surface * saved_logical, bool world_anchored)
{
	SimHostState & host = Host();
	bool const redirected = (host.HudScratch != nullptr && CompositeSurface == host.HudScratch.get());
	CompositeSurface = saved_composite;
	LogicalSurface = saved_logical;
	if (redirected) {
		host.Extract_Hud_Scratch_Spans(world_anchored);
	}
}

bool MTSimHost::Should_Suppress_Committed_Blit(void)
{
	SimHostState & host = Host();
	if (host.CommittedRenderActive && MTRenderQueue::Last_Async_Snapshot_Captured() && MTRenderQueue::Has_Async_Snapshot()) {
		host.SuppressCurrentCommittedBlit = true;
		return true;
	}
	return false;
}

void MTSimHost::End_Committed_Render(void)
{
	SimHostState & host = Host();
	host.InCommittedRenderBracket = false;
	host.OptionAArmedThisRender = false;
	if (!host.CommittedRenderActive) {
		bool const fallback_valid = MTRenderQueue::Last_Async_Fallback_Valid();
		host.Record_Materialized_Composite(fallback_valid ? CompositeSurface : nullptr);
		if (host.CommittedWaitingForBatchFlush) {
			host.TickPresentedAtLeastOnce = false;
			if (fallback_valid) {
				host.PendingBatchPresentActive = true;
				host.PendingBatchIsSubframe = false;
				host.PendingBatchGeneration = host.CommittedRenderGeneration;
				host.PendingBatchSubmitSeq = host.CommittedWaitingSubmitSeq;
				host.PendingBatchTacPixel = (TacticalMap != nullptr)
					? Point2D(TacticalMap->TacPixelX, TacticalMap->TacPixelY)
					: host.DisplayedTacPixel;
			}
		} else {
			host.TickPresentedAtLeastOnce = host.CommittedBackendPresentSucceeded && fallback_valid;
		}
		return;
	}

	host.Bind_Captured_Surfaces();
	LONGLONG const now = host.Now_Qpc();
	host.SnapshotTimestampQpc = now;
	host.LastPresentedAlpha = -1.0f;
	host.LastPresentedCamDelta = Point2D(999999, 999999);
	host.LastPresentedBandRect = Rect(-1, -1, -1, -1);

	if (host.SuppressCurrentCommittedBlit && MTRenderQueue::Has_Async_Snapshot()) {
		host.OptionAActiveForLoan = true;
		host.Record_Materialized_Composite(nullptr);
		host.TickPresentedAtLeastOnce = false;
	} else {
		host.OptionAActiveForLoan = false;
		bool const fallback_valid = MTRenderQueue::Last_Async_Fallback_Valid();
		host.Record_Materialized_Composite(fallback_valid ? CompositeSurface : nullptr);
		if (host.CommittedWaitingForBatchFlush) {
			host.TickPresentedAtLeastOnce = false;
			if (fallback_valid) {
				host.PendingBatchPresentActive = true;
				host.PendingBatchIsSubframe = false;
				host.PendingBatchGeneration = host.CommittedRenderGeneration;
				host.PendingBatchSubmitSeq = host.CommittedWaitingSubmitSeq;
				host.PendingBatchTacPixel = host.SnapshotTacPixel;
			}
		} else {
			bool const present_ok = host.CommittedBackendPresentSucceeded && fallback_valid;
			host.TickPresentedAtLeastOnce = present_ok;
			if (present_ok) {
				host.DisplayedTacPixel = host.SnapshotTacPixel;
			}
		}
		if (fallback_valid && CompositeSurface != nullptr && host.CapturedSrcTacticalRect.Is_Valid()
			&& Map.ScreenX == 0 && Map.ScreenY == 0) {
			host.OptionBFallback.Capture(*CompositeSurface, host.CapturedSrcTacticalRect, host.CommittedRenderGeneration, host.SnapshotTacPixel);
			host.Capture_Command_Bar_For_Fallback();
		} else {
			host.OptionBFallback.Valid = false;
		}
	}

	int const fps = MTInterp::Max_Render_FPS();
	LONGLONG const interval = (fps > 0 && host.QpcFreq > 0) ? ((host.QpcFreq + fps - 1) / fps) : 0;
	if (host.NextSubframeQpc < now) {
		host.NextSubframeQpc = now;
	}
	if (!host.OptionAActiveForLoan && interval > 0) {
		host.NextSubframeQpc = now + interval;
	}
	host.CommittedRenderActive = false;
}

void MTSimHost::Pump_Async_UI_Frame(void)
{
	g_InsidePumpWait = true;
	SimHostState & host = Host();
	host.Service_Pending_Main_Call();
	if (host.SimTickDone.load(std::memory_order_acquire)
		|| host.Has_Pending_Teardown()) {
		return;
	}

	Windows_Message_Handler();
	host.Service_Pending_Main_Call();
	if (host.SimTickDone.load(std::memory_order_acquire)
		|| host.Has_Pending_Teardown()) {
		return;
	}

	LONGLONG now = host.Now_Qpc();
	host.Integrate_Live_Camera(now);

	int const fps = MTInterp::Max_Render_FPS();
	LONGLONG const interval = (fps > 0 && host.QpcFreq > 0) ? ((host.QpcFreq + fps - 1) / fps) : 0;
	if (now >= host.NextSubframeQpc) {
		bool skip_tail_subframe = false;
		if (!host.ForceAsyncForTest.load(std::memory_order_relaxed)
			&& host.TickPresentedAtLeastOnce
			&& host.AsyncTickInFlight.load(std::memory_order_acquire)
			&& host.OptionAActiveForLoan && host.QpcFreq > 0 && host.SimLoanStartQpc > 0) {
			double const elapsed_sim_ms = static_cast<double>(now - host.SimLoanStartQpc) * 1000.0 / static_cast<double>(host.QpcFreq);
			double const rem_sim_ms = host.EwmaSimMs - elapsed_sim_ms;
			skip_tail_subframe = rem_sim_ms < host.EwmaSubframeMs
				&& host.Compute_Snapshot_Camera_Delta() == host.LastPresentedCamDelta;
		}
		if (!skip_tail_subframe) {
			LONGLONG const sub_start = host.Now_Qpc();
			host.Render_And_Present_Subframe(now, false);
			now = host.Now_Qpc();
			if (interval > 0 && host.ForceAsyncForTest.load(std::memory_order_relaxed)) {
				host.NextSubframeQpc = std::max(now, host.NextSubframeQpc + interval);
			} else {
				host.NextSubframeQpc = now + interval;
			}
			double const sub_ms = static_cast<double>(now - sub_start) * 1000.0 / static_cast<double>(host.QpcFreq);
			if (sub_ms >= 0.5 && sub_ms <= 50.0) {
				host.EwmaSubframeMs = host.EwmaSubframeMs * 0.8 + sub_ms * 0.2;
			}
		}
	}

	if (host.SimTickDone.load(std::memory_order_acquire)
		|| host.MainCallPending.load(std::memory_order_acquire)
		|| host.Has_Pending_Teardown()) {
		return;
	}

	DWORD wait_ms = 2;
	if (interval > 0 && host.NextSubframeQpc > now && host.QpcFreq > 0) {
		LONGLONG const rem_ms = ((host.NextSubframeQpc - now) * 1000LL) / host.QpcFreq;
		wait_ms = static_cast<DWORD>(std::clamp<LONGLONG>(rem_ms, 0LL, 4LL));
	}
	HANDLE handles[2] = {host.SimDoneEvent, host.MainThreadCallEvent};
	MsgWaitForMultipleObjectsEx(2, handles, wait_ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

void MTSimHost::Pump_Sync_Delay_Loop(bool allow_subframes)
{
	SimHostState & host = Host();
	if (FrameTimer.Value() <= 0) {
		Ensure_Tick_Presented();
		return;
	}

	ScopedTimerResolution timer_res;
	int const fps = MTInterp::Max_Render_FPS();
	LONGLONG const interval = (fps > 0 && host.QpcFreq > 0) ? ((host.QpcFreq + fps - 1) / fps) : 0;

	bool const pump_live_ui = allow_subframes
		&& TacticalActive
		&& TacticalMap != nullptr
		&& !Session.Play
		&& !Session.Record
		&& Session_WindowInputReplayMode == 0
		&& SpecialDialog == SDLG_NONE
		&& !Debug_Map
		&& (Map.ScreenX == 0 && Map.ScreenY == 0)
		&& !host.Has_Pending_Teardown()
		&& (host.OptionAActiveForLoan || (host.OptionBFallback.Valid && host.CapturedZoomFactor == 1.0 && host.CapturedScreenX == 0 && host.CapturedScreenY == 0));

	if (pump_live_ui) {
		host.Latch_World_State_On_Main_Thread();
		host.Sync_Initial_Modifiers();
		host.LoanStartTacticalCoord = TacticalMap->Get_Tactical_Position();
		host.LoanStartTacPixel = Point2D(TacticalMap->TacPixelX, TacticalMap->TacPixelY);
		host.LiveTacticalCoord = host.LoanStartTacticalCoord;
		host.LiveTacPixel = host.LoanStartTacPixel;
		host.CameraFracX = 0.0;
		host.CameraFracY = 0.0;
		host.ActiveInputTacticalRect = host.CapturedDestTacticalRect.Is_Valid()
			? host.CapturedDestTacticalRect
			: TacticalRect;
		host.LastCameraUpdateQpc = host.Now_Qpc();
		host.SyncDelayLoanActive.store(true, std::memory_order_release);
	}

	while (FrameTimer && !host.Has_Pending_Teardown()) {
		if (pump_live_ui && GameInFocus && SpecialDialog == SDLG_NONE) {
			Windows_Message_Handler();
			if (host.Has_Pending_Teardown()) {
				break;
			}
			LONGLONG now = host.Now_Qpc();
			host.Integrate_Live_Camera(now);
			if (now >= host.NextSubframeQpc) {
				host.Render_And_Present_Subframe(now, false);
				now = host.Now_Qpc();
				host.NextSubframeQpc = (interval > 0) ? std::max(now, host.NextSubframeQpc + interval) : now;
			}
			if (!FrameTimer) {
				break;
			}
			DWORD wait_ms = 1;
			if (interval > 0 && host.NextSubframeQpc > now && host.QpcFreq > 0) {
				LONGLONG const rem_ms = ((host.NextSubframeQpc - now) * 1000LL) / host.QpcFreq;
				wait_ms = static_cast<DWORD>(std::clamp<LONGLONG>(rem_ms, 0LL, 4LL));
			}
			MsgWaitForMultipleObjectsEx(0, nullptr, wait_ms, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
		} else {
			int const rem_ticks = FrameTimer;
			DWORD const sleep_ms = (rem_ticks > 1) ? static_cast<DWORD>((rem_ticks - 1) * 16) : 1u;
			Sleep(sleep_ms);
		}
	}

	if (pump_live_ui) {
		host.SyncDelayLoanActive.store(false, std::memory_order_release);
		if (host.Has_Pending_Teardown()) {
			host.Discard_Pending_Main_Thread_Effects();
		} else {
			Apply_Pending_Main_Thread_Effects();
			Commit_Barrier_Input_And_Camera();
		}
	}
	if (!host.Has_Pending_Teardown()) {
		Ensure_Tick_Presented();
	}
	host.Process_Deferred_Close_After_Tick();
}

void MTSimHost::Ensure_Tick_Presented(void)
{
	SimHostState & host = Host();
	if (!host.Has_Pending_Teardown() && !host.Is_Current_Composite_Materialized() && !host.OptionAActiveForLoan) {
		bool cmd_ok = false;
		host.Try_Restore_Composite_From_Option_B(cmd_ok);
	}
	if (host.TickPresentedAtLeastOnce || host.PendingBatchPresentActive || host.Has_Pending_Teardown()) {
		return;
	}
	LONGLONG const now = host.Now_Qpc();
	SubframePresentOutcome const outcome = host.Render_And_Present_Subframe(now, true);
	if (outcome == SubframePresentOutcome::Presented
		|| outcome == SubframePresentOutcome::Queued
		|| outcome == SubframePresentOutcome::Skipped) {
		return;
	}
	host.Materialize_Committed_Fallback_On_Main_Thread();
}

bool MTSimHost::Consume_Integrated_Keyboard_Scroll(void)
{
	SimHostState & host = Host();
	bool const consumed = host.IntegratedKeyboardScroll;
	host.IntegratedKeyboardScroll = false;
	return consumed;
}

bool MTSimHost::Buffer_Async_Window_Message(HWND hwnd, UINT message, WPARAM wparam, LPARAM map_lparam)
{
	SimHostState & host = Host();
	switch (message) {
	case WM_LBUTTONDOWN:
	case WM_LBUTTONUP:
	case WM_RBUTTONDOWN:
	case WM_RBUTTONUP:
	case WM_CAPTURECHANGED:
		break;
	default:
		return false;
	}

	if (message == WM_CAPTURECHANGED) {
		if (host.SuppressSelfReleaseCaptureChanged) {
			return true;
		}
		if (reinterpret_cast<HWND>(map_lparam) != hwnd) {
			host.BandState = {};
			host.RightDragState = {};
		}
		AsyncMapQueuedMessage cap_ev;
		cap_ev.Hwnd = hwnd;
		cap_ev.Message = message;
		cap_ev.WParam = wparam;
		cap_ev.RawLParam = map_lparam;
		cap_ev.ModifierMask = host.Current_Base_Modifiers();
		AsyncInputEntry entry;
		entry.Kind = AsyncInputEntryKind::Map;
		entry.MapEv = cap_ev;
		entry.ModifierMask = cap_ev.ModifierMask;
		host.AsyncInputQueue.push_back(entry);
		return true;
	}

	Rect const tac_rect = host.ActiveInputTacticalRect.Is_Valid()
		? host.ActiveInputTacticalRect
		: (host.CapturedTacticalRect.Is_Valid()
			? host.CapturedTacticalRect
			: (host.Is_World_Owned_By_Main_Thread() ? TacticalRect : Rect(0, 0, 0, 0)));
	Point2D const displayed_tac_px = host.DisplayedTacPixel;
	bool const input_locked = host.Is_Input_Locked_Now();
	if (input_locked) {
		bool had_active_gesture = false;
		if (message == WM_LBUTTONUP) {
			had_active_gesture = host.BandState.LeftDown || host.HavePersistedLeftPressWorld;
			host.BandState = {};
		} else if (message == WM_RBUTTONUP) {
			had_active_gesture = host.RightDragState.RightDown;
			host.RightDragState = {};
		}
		bool const release_os_cap = (message == WM_LBUTTONUP || message == WM_RBUTTONUP)
			&& !host.BandState.LeftDown
			&& !host.RightDragState.RightDown
			&& hwnd != nullptr
			&& IsWindow(hwnd)
			&& GetCapture() == hwnd;
		if (had_active_gesture || release_os_cap) {
			AsyncMapQueuedMessage cancel_ev;
			cancel_ev.Hwnd = hwnd;
			cancel_ev.Message = WM_CAPTURECHANGED;
			cancel_ev.WParam = 0;
			cancel_ev.RawLParam = 0;
			cancel_ev.ModifierMask = host.Current_Base_Modifiers();
			AsyncInputEntry cancel_entry;
			cancel_entry.Kind = AsyncInputEntryKind::Map;
			cancel_entry.MapEv = cancel_ev;
			cancel_entry.ModifierMask = cancel_ev.ModifierMask;
			host.AsyncInputQueue.push_back(cancel_entry);
		}
		if (release_os_cap) {
			host.SuppressSelfReleaseCaptureChanged = true;
			ReleaseCapture();
			host.SuppressSelfReleaseCaptureChanged = false;
		}
		return true;
	}

	AsyncMapQueuedMessage ev;
	ev.Hwnd = hwnd;
	ev.Message = message;
	ev.WParam = wparam;
	ev.RawLParam = map_lparam;
	ev.ModifierMask = host.Capture_Modifiers_For_Pointer(wparam);

	POINTS const pts = MAKEPOINTS(map_lparam);
	Point2D const scr_pt(pts.x, pts.y);
	ev.ScreenPoint = scr_pt;
	bool const in_tac = tac_rect.Is_Point_Within(scr_pt)
		|| (message == WM_LBUTTONUP && host.BandState.LeftDown)
		|| (message == WM_RBUTTONUP && host.RightDragState.RightDown);
	ev.InTactical = in_tac;
	if (in_tac) {
		Point2D const tac_rel = scr_pt - tac_rect.Top_Left();
		ev.ClickWorldPixel = tac_rel + displayed_tac_px;
	}

	bool need_set_capture = false;
	bool need_release_capture = false;

	if (message == WM_LBUTTONDOWN && in_tac) {
		host.BandState.LeftDown = true;
		host.BandState.BandActive = false;
		host.BandState.StartWorldPixel = ev.ClickWorldPixel;
		host.BandState.CurrentScreenPt = scr_pt;
		need_set_capture = (hwnd != nullptr);
	} else if (message == WM_LBUTTONUP) {
		if (host.BandState.LeftDown && !host.BandState.BandActive) {
			int const dx = scr_pt.X - ((host.BandState.StartWorldPixel - displayed_tac_px) + tac_rect.Top_Left()).X;
			int const dy = scr_pt.Y - ((host.BandState.StartWorldPixel - displayed_tac_px) + tac_rect.Top_Left()).Y;
			if ((dx * dx + dy * dy) > 16) {
				host.BandState.BandActive = true;
			}
		}
		ev.WasRubberBand = host.BandState.BandActive;
		host.BandState = {};
		need_release_capture = (hwnd != nullptr && !host.RightDragState.RightDown);
	} else if (message == WM_RBUTTONDOWN && in_tac) {
		host.RightDragState.RightDown = true;
		host.RightDragState.Dragged = false;
		host.RightDragState.PressScreenPt = scr_pt;
		host.RightDragState.CurrentScreenPt = scr_pt;
		need_set_capture = (hwnd != nullptr);
	} else if (message == WM_RBUTTONUP) {
		if (host.RightDragState.RightDown && !host.RightDragState.Dragged) {
			int const dx = scr_pt.X - host.RightDragState.PressScreenPt.X;
			int const dy = scr_pt.Y - host.RightDragState.PressScreenPt.Y;
			int const thresh_x = std::max(4, GetSystemMetrics(SM_CXDRAG) * 2);
			int const thresh_y = std::max(4, GetSystemMetrics(SM_CYDRAG) * 2);
			if (std::abs(dx) > thresh_x || std::abs(dy) > thresh_y) {
				host.RightDragState.Dragged = true;
			}
		}
		ev.WasRightDrag = host.RightDragState.Dragged;
		if (ev.WasRightDrag) {
			ev.Message = ASYNC_MSG_SYNTH_RIGHT_DRAG_END;
		}
		host.RightDragState = {};
		need_release_capture = (hwnd != nullptr && !host.BandState.LeftDown);
	}

	// Queue the button event before OS capture changes so synchronous WM_CAPTURECHANGED never precedes release.
	AsyncInputEntry entry;
	entry.Kind = AsyncInputEntryKind::Map;
	entry.MapEv = ev;
	entry.ModifierMask = ev.ModifierMask;
	host.AsyncInputQueue.push_back(entry);

	if (need_set_capture && IsWindow(hwnd) && GetCapture() != hwnd) {
		SetCapture(hwnd);
	} else if (need_release_capture && IsWindow(hwnd) && GetCapture() == hwnd) {
		host.SuppressSelfReleaseCaptureChanged = true;
		ReleaseCapture();
		host.SuppressSelfReleaseCaptureChanged = false;
	}

	return true;
}

void MTSimHost::Buffer_Async_Mouse_Wheel(int wheel_delta)
{
	SimHostState & host = Host();
	if (wheel_delta == 0 || host.Is_Input_Locked_Now()) {
		return;
	}
	AsyncMapQueuedMessage ev;
	ev.Message = WM_MOUSEWHEEL;
	ev.WheelDelta = wheel_delta;
	ev.ModifierMask = host.Current_Base_Modifiers();
	AsyncInputEntry entry;
	entry.Kind = AsyncInputEntryKind::Wheel;
	entry.MapEv = ev;
	entry.ModifierMask = ev.ModifierMask;
	host.AsyncInputQueue.push_back(entry);
}

void MTSimHost::Buffer_Async_Transport_Message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	Host().AsyncTransportQueue.push_back({hwnd, message, wparam, lparam});
}

bool MTSimHost::Buffer_Async_Keyboard_Message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
	SimHostState & host = Host();
	switch (message) {
	case WM_SYSKEYDOWN:
	case WM_KEYDOWN:
	case WM_SYSKEYUP:
	case WM_KEYUP:
	case WM_CHAR: {
		std::uint8_t const mods = host.Capture_Modifiers_For_Key(message, wparam, lparam);
		bool const allow_while_locked = (message != WM_CHAR && wparam == VK_ESCAPE);
		if (!host.Is_Input_Locked_Now() || allow_while_locked) {
			AsyncInputEntry entry;
			entry.Kind = AsyncInputEntryKind::Key;
			entry.KeyEv = {hwnd, message, wparam, lparam};
			entry.ModifierMask = mods;
			host.AsyncInputQueue.push_back(entry);
		}
		if (hwnd != nullptr && IsWindow(hwnd)) {
			DefWindowProc(hwnd, message, wparam, lparam);
		}
		return true;
	}
	case WM_LBUTTONDOWN:
	case WM_LBUTTONUP:
	case WM_LBUTTONDBLCLK:
	case WM_MBUTTONDOWN:
	case WM_MBUTTONUP:
	case WM_MBUTTONDBLCLK:
	case WM_RBUTTONDOWN:
	case WM_RBUTTONUP:
	case WM_RBUTTONDBLCLK: {
		std::uint8_t const mods = host.Capture_Modifiers_For_Pointer(wparam);
		if (!host.Is_Input_Locked_Now()) {
			AsyncInputEntry entry;
			entry.Kind = AsyncInputEntryKind::Key;
			entry.KeyEv = {hwnd, message, wparam, lparam};
			entry.ModifierMask = mods;
			host.AsyncInputQueue.push_back(entry);
		}
		if (hwnd != nullptr && IsWindow(hwnd)) {
			DefWindowProc(hwnd, message, wparam, lparam);
		}
		return true;
	}
	default:
		return false;
	}
}

static void Reconcile_Single_Map_Message(
	SimHostState & host,
	AsyncMapQueuedMessage const & ev,
	Rect const & tac_rect,
	Point2D const & final_tac_pixel,
	MTSimHost::ReconciledMsgSinkFn sink_fn,
	void * sink_ctx)
{
	if (ev.Message == WM_MOUSEWHEEL) {
		sink_fn(ev.Hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<short>(ev.WheelDelta)), 0, false, Point2D(0, 0), Point2D(0, 0), sink_ctx);
		return;
	}

	if (ev.Message == WM_CAPTURECHANGED) {
		if (reinterpret_cast<HWND>(ev.RawLParam) != ev.Hwnd) {
			host.HavePersistedLeftPressWorld = false;
		}
		sink_fn(ev.Hwnd, ev.Message, ev.WParam, ev.RawLParam, false, Point2D(0, 0), Point2D(0, 0), sink_ctx);
		return;
	}

	LPARAM out_lp = ev.RawLParam;
	Point2D tac_rel(0, 0);
	if (ev.InTactical) {
		tac_rel = ev.ClickWorldPixel - final_tac_pixel;
		Point2D const reconciled_scr = tac_rel + tac_rect.Top_Left();
		out_lp = MAKELPARAM(reconciled_scr.X, reconciled_scr.Y);
	}

	if (ev.Message == ASYNC_MSG_SYNTH_RIGHT_DRAG_END) {
		sink_fn(ev.Hwnd, ASYNC_MSG_SYNTH_RIGHT_DRAG_END, ev.WParam, out_lp, false, Point2D(0, 0), tac_rel, sink_ctx);
		return;
	}

	if (ev.Message == WM_LBUTTONDOWN && ev.InTactical) {
		host.PersistedLeftPressWorld = ev.ClickWorldPixel;
		host.HavePersistedLeftPressWorld = true;
	}

	bool const synth_band = (ev.Message == WM_LBUTTONUP && ev.WasRubberBand && ev.InTactical && host.HavePersistedLeftPressWorld);
	Point2D const start_rel = host.HavePersistedLeftPressWorld ? (host.PersistedLeftPressWorld - final_tac_pixel) : tac_rel;
	if (ev.Message == WM_LBUTTONUP) {
		host.HavePersistedLeftPressWorld = false;
	}

	sink_fn(ev.Hwnd, ev.Message, ev.WParam, out_lp, synth_band, start_rel, tac_rel, sink_ctx);
}

static void Reconcile_And_Dispatch_Messages(
	SimHostState & host,
	Rect const & tac_rect,
	Point2D const & final_tac_pixel,
	MTSimHost::ReconciledMsgSinkFn sink_fn,
	void * sink_ctx)
{
	std::vector<AsyncInputEntry> local_queue;
	local_queue.swap(host.AsyncInputQueue);

	for (AsyncInputEntry const & entry : local_queue) {
		if (entry.Kind == AsyncInputEntryKind::Map || entry.Kind == AsyncInputEntryKind::Wheel) {
			ScopedReplayModifierOverride mod_scope(entry.ModifierMask);
			Reconcile_Single_Map_Message(host, entry.MapEv, tac_rect, final_tac_pixel, sink_fn, sink_ctx);
		}
	}
}

void MTSimHost::Commit_Barrier_Input_And_Camera(void)
{
	SimHostState & host = Host();

	if (!host.AsyncTransportQueue.empty()) {
		std::vector<RawWinMessage> transport_msgs;
		transport_msgs.swap(host.AsyncTransportQueue);
		if (PacketTransport != nullptr) {
			for (RawWinMessage const & tm : transport_msgs) {
				PacketTransport->Message_Handler(tm.Hwnd, tm.Message, tm.WParam, tm.LParam);
			}
		}
	}

	bool const tac_ready = (TacticalMap != nullptr && TacticalActive);
	Point2D final_tac_px(0, 0);
	Rect const input_tac_rect = host.ActiveInputTacticalRect.Is_Valid() ? host.ActiveInputTacticalRect : TacticalRect;

	if (tac_ready) {
		Point2D const sim_coord = TacticalMap->Get_Tactical_Position();
		bool const sim_moved_camera = (sim_coord != host.LoanStartTacticalCoord)
			|| ((TPoint2D<int> const &)TacticalMap->MoveTo != (TPoint2D<int> const &)COORD_NONE && TacticalMap->MoveSpeed != 0.0f);
		if (!sim_moved_camera && host.LiveTacticalCoord != host.LoanStartTacticalCoord) {
			TacticalMap->Set_Tactical_Position(host.LiveTacticalCoord);
			Map.Flag_To_Redraw(GS_REDRAW_TACTICAL);
		}
		final_tac_px = Point2D(TacticalMap->TacPixelX, TacticalMap->TacPixelY);
	}

	if (!host.AsyncInputQueue.empty()) {
		std::vector<AsyncInputEntry> entries;
		entries.swap(host.AsyncInputQueue);
		ScopedBarrierInputReplay replay_guard;

		struct DispatchCtx {
			Rect TacRect;
		} dctx{input_tac_rect};

		auto dispatch_to_map = [](
			HWND hwnd,
			UINT message,
			WPARAM wparam,
			LPARAM reconciled_lparam,
			bool synthesize_band_hold,
			Point2D band_start_tac_rel,
			Point2D band_end_tac_rel,
			void * raw_ctx) {
			auto const * ctx = static_cast<DispatchCtx const *>(raw_ctx);
			if (message == WM_MOUSEWHEEL) {
				if (IgnoreInput) {
					return;
				}
				int delta = GET_WHEEL_DELTA_WPARAM(wparam);
				if (delta < 0) {
					do {
						Execute_Command("SidebarDown");
						delta += WHEEL_DELTA;
					} while (delta <= -WHEEL_DELTA);
				} else if (delta > 0) {
					do {
						Execute_Command("SidebarUp");
						delta -= WHEEL_DELTA;
					} while (delta >= WHEEL_DELTA);
				}
				return;
			}
			LPARAM map_lp = reconciled_lparam;
			if (ctx->TacRect.Top_Left() != TacticalRect.Top_Left()
				&& (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP
					|| message == WM_RBUTTONDOWN || message == WM_RBUTTONUP
					|| message == ASYNC_MSG_SYNTH_RIGHT_DRAG_END)) {
				POINTS const pts = MAKEPOINTS(reconciled_lparam);
				Point2D const rel(pts.x - ctx->TacRect.X, pts.y - ctx->TacRect.Y);
				map_lp = MAKELPARAM(rel.X + TacticalRect.X, rel.Y + TacticalRect.Y);
			}
			if (message == ASYNC_MSG_SYNTH_RIGHT_DRAG_END) {
				POINTS const pts = MAKEPOINTS(map_lp);
				Point2D const pos(pts.x - TacticalRect.X, pts.y - TacticalRect.Y);
				Planning_Right_Button_Up(pos);
				Map.Abort_Drag_Select();
				Map.Set_Default_Mouse(MOUSE_NORMAL, Map.IsSmall);
				Map.Set_Scroll_Coasting_Allowed(false);
				return;
			}
			if (synthesize_band_hold && !IgnoreInput) {
				Async_Apply_Display_Rubber_Band(ctx->TacRect, band_start_tac_rel, band_end_tac_rel);
			}
			UINT msg_copy = message;
			WPARAM wp_copy = wparam;
			Map.Message_Handler(hwnd, msg_copy, wp_copy, map_lp);
			if (message == WM_RBUTTONUP) {
				Map.Set_Scroll_Coasting_Allowed(false);
			}
		};

		for (AsyncInputEntry const & entry : entries) {
			ScopedReplayModifierOverride mod_scope(entry.ModifierMask);
			if (entry.Kind == AsyncInputEntryKind::Key) {
				if (Keyboard != nullptr) {
					Keyboard->Message_Handler(entry.KeyEv.Hwnd, entry.KeyEv.Message, entry.KeyEv.WParam, entry.KeyEv.LParam);
				}
			} else if (tac_ready) {
				Reconcile_Single_Map_Message(host, entry.MapEv, input_tac_rect, final_tac_px, dispatch_to_map, &dctx);
			}
		}
	}

	if (tac_ready) {
		if (host.BandState.LeftDown) {
			if (!Async_Is_Display_Drag_Gesture_Accepted()) {
				host.BandState.BandActive = false;
				host.HavePersistedLeftPressWorld = false;
			} else if (host.BandState.BandActive && host.HavePersistedLeftPressWorld) {
				Point2D const start_rel = host.PersistedLeftPressWorld - final_tac_px;
				Point2D const cur_world = (host.BandState.CurrentScreenPt - input_tac_rect.Top_Left()) + host.DisplayedTacPixel;
				Point2D const cur_rel = cur_world - final_tac_px;
				Async_Apply_Display_Rubber_Band(TacticalRect, start_rel, cur_rel);
			}
		}
	} else {
		host.HavePersistedLeftPressWorld = false;
	}
}

void MTSimHost::Reset_Input_Queue_For_Test(Rect const & tactical_rect, Point2D const & committed_tac_pixel)
{
	SimHostState & host = Host();
	host.ActiveInputTacticalRect = tactical_rect;
	host.SnapshotTacPixel = committed_tac_pixel;
	host.DisplayedTacPixel = committed_tac_pixel;
	host.LoanStartTacPixel = committed_tac_pixel;
	host.LiveTacPixel = committed_tac_pixel;
	host.ForcedInputLockForTest = false;
	host.LatchedWorld.IgnoreInput = false;
	host.AsyncInputQueue.clear();
	host.AsyncTransportQueue.clear();
	host.BandState = {};
	host.RightDragState = {};
	host.HavePersistedLeftPressWorld = false;
	host.SuppressSelfReleaseCaptureChanged = false;
	host.Sync_Initial_Modifiers();
}

void MTSimHost::Set_Live_Camera_Tac_Pixel_For_Test(Point2D const & live_tac_pixel)
{
	SimHostState & host = Host();
	host.LiveTacPixel = live_tac_pixel;
	host.DisplayedTacPixel = live_tac_pixel;
}

void MTSimHost::Set_Live_Only_Camera_Tac_Pixel_For_Test(Point2D const & live_tac_pixel)
{
	Host().LiveTacPixel = live_tac_pixel;
}

Point2D MTSimHost::Live_Camera_Tac_Pixel_For_Test(void)
{
	return Host().LiveTacPixel;
}

std::size_t MTSimHost::Queued_Async_Message_Count_For_Test(void)
{
	return Host().AsyncInputQueue.size();
}

void MTSimHost::Reconcile_Queued_Messages_For_Test(
	Point2D const & final_tac_pixel,
	ReconciledMsgSinkFn sink_fn,
	void * sink_ctx)
{
	SimHostState & host = Host();
	Reconcile_And_Dispatch_Messages(host, host.ActiveInputTacticalRect, final_tac_pixel, sink_fn, sink_ctx);
}

void MTSimHost::Compute_Subframe_Layout_For_Test(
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
	Point2D & out_dest_cmd_bar_pos)
{
	Compute_Subframe_Geometry(
		tactical_rect,
		tile_surface_rect,
		composite_surface_rect,
		visible_surface_rect,
		cmd_bar_rect.Is_Valid() ? &cmd_bar_rect : nullptr,
		sidebar_on_right,
		sidebar_width,
		out_src_tac_rect,
		out_dest_tac_rect,
		out_replay_bias_x,
		out_src_cmd_bar_rect,
		out_dest_cmd_bar_pos);
}

#endif // RA2_MODERN_BUILD
