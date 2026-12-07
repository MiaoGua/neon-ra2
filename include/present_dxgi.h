// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#ifdef RA2_MODERN_BUILD

#include <stdint.h>
#include <windows.h>

namespace ModernPresenter {

enum class Backend { None, Offscreen, GDI, DXGI };
enum class SwapEffect { None, FlipDiscard, FlipSequential, Discard };
using CursorHook = void (*)(uint32_t * bgra, int width, int height);

class FrameBatch {
public:
	FrameBatch();
	~FrameBatch();
	FrameBatch(FrameBatch const &) = delete;
	FrameBatch & operator=(FrameBatch const &) = delete;
};

struct DisplayCounts {
	uint64_t Frames, TextureUploads, SwapChainPresents, CursorPixelsSaved;
	uint64_t RGB565UploadBytes, BGRAUploadBytes, CursorUploadBytes, CpuScenePixels;
	uint64_t OccludedPresents, PackedCopyBytes;
};
DisplayCounts Display_Counts();

inline constexpr uint32_t Expand_RGB565(uint16_t pixel)
{
	uint32_t red = pixel >> 11, green = (pixel >> 5) & 63, blue = pixel & 31;
	red = (red * 255u + 15u) / 31u;
	green = (green * 255u + 31u) / 63u;
	blue = (blue * 255u + 15u) / 31u;
	return 0xff000000u | (red << 16) | (green << 8) | blue;
}

// Both pointers address logical row zero, including when their byte pitches are negative.
void Convert_RGB565(void const * src, int src_pitch, void * dst, int dst_pitch,
	int width, int height, RECT const * dirty = nullptr);

// The window thread owns the presenter and composites the cursor inside the game cursor's bounds.
bool Initialize(HWND window, int width, int height, bool force_gdi = false);
bool Resize(int width, int height);
void Shutdown();
void Bind_Primary(void const * rgb565, int pitch);
void Unbind_Primary(void const * rgb565);
bool Present(void const * rgb565, int pitch, RECT const * dirty = nullptr);
bool Repaint();
// These dialogs receive input, but their visuals are composited into the game surface.
void Set_Surface_Dialog(HWND dialog, bool enabled);
bool Is_Surface_Dialog(HWND dialog);
SIZE Surface_Dialog_Size(HWND parent);
bool Uses_Native_Menu_Pixels(HWND parent);
void Set_Cursor_Hook(CursorHook hook);
Backend Active_Backend();
SwapEffect Active_Swap_Effect();
uint32_t const * Pixels();
uint64_t Video_Memory();
uint32_t Clamp_Video_Memory(uint64_t bytes);

}

#endif
