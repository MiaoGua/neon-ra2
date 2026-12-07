// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#pragma once

#include "rect.h"
#ifdef RA2_MODERN_BUILD
#include <cstdint>

void Notify_Voxel_Buffer_Reset(void) noexcept;
std::uint64_t Current_Voxel_Buffer_Reset_Epoch(void) noexcept;
#endif

class Surface;

struct SurfaceRegion {

	Point2D Point;

	Rect Bounds;
};

class StaticBufferClass
{
	public:
		StaticBufferClass(int size);
		~StaticBufferClass(void);

		struct Entry {

			short X;
			short Y;

			unsigned short Width;
			unsigned short Height;

			unsigned char * Data;
		};

		StaticBufferClass::Entry * Add(Surface & surface, SurfaceRegion const & region);
		StaticBufferClass::Entry * Add(Surface & surface, Rect const & cliprect, short x, short y);

		unsigned char * Reserve(int size)
		{
			unsigned char * new_cursor = Cursor + size;
			if (new_cursor <= Buffer + Size) {
				unsigned char * old_cursor = Cursor;
				Cursor = new_cursor;
				return(old_cursor);
			}
			return(NULL);
		}

#ifdef RA2_MODERN_BUILD
		void Reset(void) { Notify_Voxel_Buffer_Reset(); Cursor = Buffer; }
#else
		void Reset(void) { Cursor = Buffer; }
#endif

	private:

		unsigned int Size;

		unsigned char * Buffer;

		unsigned char * Cursor;
};
