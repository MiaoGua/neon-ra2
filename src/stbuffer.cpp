// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"
#include "stbuffer.h"
#include "rle.h"
#include "surface.h"
#include <cstring>
#include "win.h"
#ifdef RA2_MODERN_BUILD
#include "mt_render.h"
#include <atomic>

namespace {
std::atomic<std::uint64_t> g_VoxelBufferResetEpoch{1};
}

void Notify_Voxel_Buffer_Reset(void) noexcept
{
	g_VoxelBufferResetEpoch.fetch_add(1, std::memory_order_release);
	try {
		MTRenderQueue::Flush_For_Voxel_Cache_Reset();
	} catch (...) {
	}
}

std::uint64_t Current_Voxel_Buffer_Reset_Epoch(void) noexcept
{
	return g_VoxelBufferResetEpoch.load(std::memory_order_acquire);
}
#endif

// SYNTHETIC: GAMEMD 0x006C8990 SYMBOL
// _$E2

// FUNCTION: GAMEMD 0x006C89B0
StaticBufferClass::StaticBufferClass(int size)
{
	Size = size;
	Buffer = new unsigned char[size];
	Cursor = Buffer;
}

// FUNCTION: GAMEMD 0x006C89D0
StaticBufferClass::~StaticBufferClass(void)
{
#ifdef RA2_MODERN_BUILD
	Notify_Voxel_Buffer_Reset();
#endif
	if (Buffer != NULL) {
		delete [] Buffer;
	}
}




#ifdef RA2_MODERN_BUILD
#include "stimer.h"
#else
struct SystemTimer {
	static unsigned long GetTime(void);
};
#endif

static char CompressionBuffer[256];

// FUNCTION: GAMEMD 0x006C89E0
StaticBufferClass::Entry * StaticBufferClass::Add(Surface & surface, SurfaceRegion const & region)
{
	Entry * header = (Entry *)Reserve(sizeof(Entry));
	if (header == NULL) {
		return(NULL);
	}

	header->X = region.Point.X;
	header->Y = region.Point.Y;
	header->Width = region.Bounds.Width;
	header->Height = region.Bounds.Height;
	header->Data = Cursor;

	unsigned char * data = (unsigned char *)surface.Lock(region.Bounds.TopLeft);

	RLEEngine rle;
	int line = 0;
	while (line < region.Bounds.Height) {
		int comp_size = rle.Line_Compress(data, CompressionBuffer, region.Bounds.Width);
		unsigned char * buffer = Reserve(comp_size);
		if (buffer == NULL) {
			surface.Unlock();
			return(NULL);
		}

		memcpy(buffer, CompressionBuffer, comp_size);
		line++;
		data += surface.Stride();
	}

	surface.Unlock();
	return(header);
}


// FUNCTION: GAMEMD 0x006C8B10
StaticBufferClass::Entry * StaticBufferClass::Add(Surface & surface, Rect const & cliprect, short x, short y)
{
	Entry * header = (Entry *)Reserve(sizeof(Entry));
	if (header == NULL) {
		return(NULL);
	}

	header->X = x;
	header->Y = y;
	header->Width = cliprect.Width;
	header->Height = cliprect.Height;
	header->Data = Cursor;

	unsigned char * data = (unsigned char *)surface.Lock(cliprect.TopLeft);

	RLEEngine rle;
	int line = 0;
	while (line < cliprect.Height) {
		int comp_size = rle.Line_Compress(data, CompressionBuffer, cliprect.Width);
		unsigned char * buffer = Reserve(comp_size);
		if (buffer == NULL) {
			surface.Unlock();
			return(NULL);
		}

		memcpy(buffer, CompressionBuffer, comp_size);
		line++;
		data += surface.Stride();
	}

	surface.Unlock();
	return(header);
}

// FUNCTION: GAMEMD 0x006C8C40
unsigned long SystemTimer::GetTime(void)
{
	return timeGetTime() >> 4;
}

// FUNCTION: GAMEMD 0x006C8C50
unsigned long Get_System_Timer_Ticks(void)
{
	return timeGetTime() >> 4;
}
