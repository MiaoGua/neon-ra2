// SPDX-License-Identifier: MIT
// Copyright 2026 ra2-decomp contributors

#include "always.h"
#include "mt_combat.h"
#include "mt_pathfind.h"
#include "mt_render.h"
#include "mt_runtime.h"

#include "_astar.h"
#include "_logic.h"
#include "_map.h"
#include "_rect.h"
#include "_rules.h"
#include "_surface.h"
#include "_tactica.h"
#include "_zbuffer.h"
#include "abuffer.h"
#include "astar.h"
#include "bsurface.h"
#include "cell.h"
#include "convert.h"
#include "draw.h"
#include "dsurface.h"
#include "globals.h"
#include "house.h"
#ifdef RA2_MODERN_BUILD
#include "houstype.h"
#include "ra2_ext_host.h"
#endif
#include "iloco.h"
#include "inline.h"
#include "isotype.h"
#include "lightcon.h"
#include "logic.h"
#include "map.h"
#include "mpsiege.h"
#include "msanim.h"
#include "palette.h"
#include "rules.h"
#include "scenario.h"
#include "session.h"
#include "unit.h"
#include "unittype.h"
#include "zbuffer.h"

#include "aircraft.h"
#include "airctype.h"
#include "building.h"
#include "builtype.h"
#include "bullettype.h"
#include "drive.h"
#include "infantry.h"
#include "infatype.h"
#include "overtype.h"
#include "ship.h"
#include "tactical.h"
#include "terrain.h"
#include "tube.h"
#include "tube.hh"
#include "warhead.h"
#include "weapon.h"

#include <algorithm>
#include <atomic>
#ifdef RA2_MODERN_BUILD
#include <array>
#include <barrier>
#include <cfenv>
#endif
#include <cfloat>
#include <chrono>
#include <future>
#include <iterator>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

namespace {

#define TEST_CHECK(cond, msg)                                                                  \
	do {                                                                                       \
		if (!(cond)) {                                                                         \
			std::fprintf(stderr, "[FAIL] %s (%s:%d)\n", (msg), __FILE__, __LINE__);            \
			return false;                                                                      \
		}                                                                                      \
	} while (0)

bool Test_Multiplayer_Team_Assignment()
{
	NodeNameType player{};
	int const slot = Session.Players.Count();
	std::unique_ptr<MultiplayerTeam> battle(Create_Battle_Team(7));
	MultiplayerObserverTeam observer;
	TEST_CHECK(Session.Players.Add(&player), "Add multiplayer test player");

	bool const included = battle->IsTeamIncluded(slot) && observer.IsTeamIncluded(slot);
	bool const excluded = !battle->IsTeamIncluded(slot + 1) && !observer.IsTeamIncluded(-1);
	bool const assigned = battle->SetPlayerTeam(slot) && player.Slot.SpectatorFlag == 7;
	bool const rejected = !battle->SetPlayerTeam(slot + 1);
	Session.Players.Delete_Index(slot);

	TEST_CHECK(included && excluded, "Battle and observer teams respect player slot bounds");
	TEST_CHECK(assigned && rejected, "Battle team assigns its own index to the selected player");
	return true;
}

// Verifies worker pool dispatch, nested Parallel_For safety, and x86 _RC_CHOP FPU rounding.
bool Test_Worker_Pool_And_FPU(void)
{
	std::printf("[TEST 1] MTRuntime worker pool & FPU control word...\n");
#if defined(_MSC_VER) && defined(_M_IX86)
	_controlfp(_RC_CHOP, _MCW_RC);
#endif

	int const counts[] = {1, 2, 4, 8};
	for (int ci = 0; ci < 4; ++ci) {
		int const workers = counts[ci];
		MTRuntime::Configure(workers, true, true);
		TEST_CHECK(MTRuntime::Worker_Count() == workers, "Worker_Count matches configured value");

		int const n = 503;
		std::vector<std::atomic<int>> visited(static_cast<std::size_t>(n));
		for (int i = 0; i < n; ++i) {
			visited[static_cast<std::size_t>(i)].store(0, std::memory_order_relaxed);
		}
		std::atomic<int> fpu_mismatches{0};
		std::atomic<int> nested_sum{0};

		MTRuntime::Parallel_For(n, 7, [&](int begin, int end, int worker_index) {
			if (worker_index < 0 || worker_index >= workers) {
				fpu_mismatches.fetch_add(1, std::memory_order_relaxed);
			}
#if defined(_MSC_VER) && defined(_M_IX86)
			unsigned int const cw = _controlfp(0, 0);
			if ((cw & _MCW_RC) != _RC_CHOP) {
				fpu_mismatches.fetch_add(1, std::memory_order_relaxed);
			}
#endif
			for (int i = begin; i < end; ++i) {
				visited[static_cast<std::size_t>(i)].fetch_add(1, std::memory_order_relaxed);
				if (i == 17) {
					MTRuntime::Parallel_For(10, 2, [&](int nb, int ne, int nested_worker_index) {
						if (nested_worker_index != worker_index) {
							fpu_mismatches.fetch_add(1, std::memory_order_relaxed);
						}
						for (int k = nb; k < ne; ++k) {
							nested_sum.fetch_add(k + 1, std::memory_order_relaxed);
						}
					});
				}
			}
		});

		TEST_CHECK(fpu_mismatches.load() == 0, "All workers preserve _RC_CHOP rounding mode and valid worker indices");
		TEST_CHECK(nested_sum.load() == 55, "Nested Parallel_For executes inline deterministically");
		for (int i = 0; i < n; ++i) {
			TEST_CHECK(visited[static_cast<std::size_t>(i)].load() == 1, "Every item processed exactly once");
		}
	}

	std::printf("  PASS\n");
	return true;
}

// Encodes an 8-bit pixel buffer into Westwood SHP scanline RLE format (uint16 row length + runs).
std::vector<unsigned char> Build_Test_SHP(
	int width,
	int height,
	bool compressed,
	unsigned char seed)
{
	std::vector<unsigned char> raw(static_cast<std::size_t>(width * height), 0);
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			int const dx = x - width / 2;
			int const dy = y - height / 2;
			if (dx * dx + dy * dy <= (width * height) / 5) {
				unsigned char val = static_cast<unsigned char>(1 + ((x * 7 + y * 13 + seed) % 240));
				if (((x + y) & 7) == 0) {
					val = 0;
				}
				raw[static_cast<std::size_t>(y * width + x)] = val;
			}
		}
	}

	std::vector<unsigned char> payload;
	if (!compressed) {
		payload = raw;
	} else {
		for (int y = 0; y < height; ++y) {
			std::size_t const row_pos = payload.size();
			payload.push_back(0);
			payload.push_back(0);
			int x = 0;
			while (x < width) {
				unsigned char const px = raw[static_cast<std::size_t>(y * width + x)];
				if (px == 0) {
					int run = 1;
					while (x + run < width && run < 255 && raw[static_cast<std::size_t>(y * width + x + run)] == 0) {
						++run;
					}
					payload.push_back(0);
					payload.push_back(static_cast<unsigned char>(run));
					x += run;
				} else {
					payload.push_back(px);
					++x;
				}
			}
			unsigned short const row_bytes = static_cast<unsigned short>(payload.size() - row_pos);
			payload[row_pos] = static_cast<unsigned char>(row_bytes & 0xFF);
			payload[row_pos + 1] = static_cast<unsigned char>((row_bytes >> 8) & 0xFF);
		}
	}

	std::size_t const header_size = sizeof(SHPStruct) + sizeof(SHPFrame);
	std::vector<unsigned char> blob(header_size + payload.size(), 0);
	SHPStruct * hdr = reinterpret_cast<SHPStruct *>(blob.data());
	hdr->Flags = 0;
	hdr->Width = static_cast<short>(width);
	hdr->Height = static_cast<short>(height);
	hdr->Count = 1;

	SHPFrame * frame = reinterpret_cast<SHPFrame *>(blob.data() + sizeof(SHPStruct));
	frame->Left = 0;
	frame->Top = 0;
	frame->Width = static_cast<short>(width);
	frame->Height = static_cast<short>(height);
	frame->Flags = static_cast<unsigned char>(compressed ? 3 : 1);
	frame->Offset = static_cast<int>(header_size);

	std::memcpy(blob.data() + header_size, payload.data(), payload.size());
	return blob;
}

// Builds a synthetic IsoTileSet containing both diamond Z-data and cliff ExtraData/ExtraZData.
std::vector<unsigned char> Build_Test_IsoTileSet(bool with_extra)
{
	int const diamond_pixels = 900;
	int const extra_w = 48;
	int const extra_h = 54;
	int const extra_pixels = with_extra ? (extra_w * extra_h) : 0;

	std::size_t const set_header_bytes = sizeof(IsoTileSet);
	std::size_t const rec_offset = set_header_bytes;
	std::size_t const img_offset = rec_offset + sizeof(IsoTileRecord);
	std::size_t const z_offset = img_offset + diamond_pixels;
	std::size_t const extra_offset = z_offset + diamond_pixels;
	std::size_t const extra_z_offset = extra_offset + extra_pixels;
	std::size_t const total_bytes = extra_z_offset + extra_pixels;

	std::vector<unsigned char> buf(total_bytes, 0);
	int * set_ints = reinterpret_cast<int *>(buf.data());
	set_ints[0] = 1;
	set_ints[1] = 1;
	set_ints[2] = 60;
	set_ints[3] = 30;

	IsoTileRecord * rec = reinterpret_cast<IsoTileRecord *>(buf.data() + rec_offset);
#ifdef _WIN64
	*reinterpret_cast<std::uint32_t *>(buf.data() + 16) = static_cast<std::uint32_t>(rec_offset);
#else
	*reinterpret_cast<IsoTileRecord **>(buf.data() + 16) = rec;
#endif

	rec->X = 0;
	rec->Y = 0;
	rec->ZDataOffset = static_cast<int>(z_offset - rec_offset);
	rec->IsHasZData = 1;
	rec->IsHasExtraData = with_extra ? 1 : 0;
	rec->ExtraX = 6;
	rec->ExtraY = -36;
	rec->ExtraWidth = extra_w;
	rec->ExtraHeight = extra_h;
	rec->ExtraOffset = static_cast<int>(extra_offset - rec_offset);
	rec->ExtraZOffset = static_cast<int>(extra_z_offset - rec_offset);

	unsigned char * d_img = buf.data() + img_offset;
	unsigned char * d_z = buf.data() + z_offset;
	for (int i = 0; i < diamond_pixels; ++i) {
		d_img[i] = static_cast<unsigned char>(16 + ((i * 5) % 200));
		d_z[i] = static_cast<unsigned char>(i % 15);
	}

	if (with_extra) {
		unsigned char * e_img = buf.data() + extra_offset;
		unsigned char * e_z = buf.data() + extra_z_offset;
		for (int i = 0; i < extra_pixels; ++i) {
			e_img[i] = ((i % 7) == 0) ? 0 : static_cast<unsigned char>(40 + ((i * 11) % 180));
			e_z[i] = static_cast<unsigned char>((i * 3) % 24);
		}
	}
	return buf;
}

class SyntheticIsoTileType : public IsometricTileTypeClass
{
public:
	void const * SyntheticSetPtr;

	explicit SyntheticIsoTileType(void const * set_ptr)
		: IsometricTileTypeClass(NoInitClass()),
		  SyntheticSetPtr(set_ptr)
	{
		NextTileTypeInSet = this;
		NumTileTypesInSet = 1;
		Width = 1;
		Height = 1;
	}

	virtual void const * Get_Image_Data(void) const override
	{
		return SyntheticSetPtr;
	}
};

struct RenderSnapshot {
	std::vector<unsigned char> Color;
	std::vector<unsigned char> Depth;
	std::vector<unsigned char> Alpha;
};

void Copy_Surface_Bytes(Surface & surf, std::vector<unsigned char> & out)
{
	int const h = surf.Get_Height();
	int const pitch = surf.Stride();
	out.resize(static_cast<std::size_t>(h * pitch));
	void const * ptr = surf.Lock(Point2D(0, 0));
	std::memcpy(out.data(), ptr, out.size());
	surf.Unlock();
}

// Verifies pixel-for-pixel, Z-buffer, and A-buffer parity across serial and 1/4/8-worker band rendering.
bool Test_Multithreaded_Rendering_Parity(void)
{
	std::printf("[TEST 2] Multithreaded tactical band renderer bit-exact parity...\n");

	DSurface::RedLeft = 3;
	DSurface::RedRight = 11;
	DSurface::GreenLeft = 2;
	DSurface::GreenRight = 5;
	DSurface::BlueLeft = 3;
	DSurface::BlueRight = 0;
	DSurface::PrimaryColorMode = COLORMODE_565;
	ConvertClass::Reinitialize_Hicolor_Tables(3, 11, 2, 5, 3, 0);

	RulesClass local_rules(NoInitClass{});
	std::memset(&local_rules, 0, sizeof(local_rules));
	local_rules.IsBlendedFog = false;
	Rule = &local_rules;

	int const W = 640;
	int const H = 480;
	Rect const view_rect(0, 16, W, H - 16);
	TacticalRect = view_rect;

	PaletteClass pal;
	for (int i = 0; i < 256; ++i) {
		pal[i] = RGBClass(
			static_cast<unsigned char>((i * 37) & 0xFF),
			static_cast<unsigned char>((i * 73 + 19) & 0xFF),
			static_cast<unsigned char>((i * 113 + 53) & 0xFF));
	}

	BSurface typical(16, 16, 2);
	ConvertClass sprite_convert(pal, pal, typical, 63, false);
	LightConvertClass tile_drawer(pal, pal, typical, 1000, 1000, 1000, false, nullptr, 63);

	unsigned char remap_red[256];
	unsigned char remap_blue[256];
	unsigned char remap_gold[256];
	for (int i = 0; i < 256; ++i) {
		remap_red[i] = static_cast<unsigned char>((i * 3 + 17) & 0xFF);
		remap_blue[i] = static_cast<unsigned char>((255 - i) ^ 0x2A);
		remap_gold[i] = static_cast<unsigned char>((i + 91) & 0xFF);
	}
	remap_red[0] = 0;
	remap_blue[0] = 0;
	remap_gold[0] = 0;

	std::vector<unsigned char> tile_flat_blob = Build_Test_IsoTileSet(false);
	std::vector<unsigned char> tile_cliff_blob = Build_Test_IsoTileSet(true);

	alignas(SyntheticIsoTileType) unsigned char flat_mem[sizeof(SyntheticIsoTileType)]{};
	alignas(SyntheticIsoTileType) unsigned char cliff_mem[sizeof(SyntheticIsoTileType)]{};
	SyntheticIsoTileType * flat_tile = new (flat_mem) SyntheticIsoTileType(tile_flat_blob.data());
	SyntheticIsoTileType * cliff_tile = new (cliff_mem) SyntheticIsoTileType(tile_cliff_blob.data());

	std::vector<unsigned char> shp_rle_a = Build_Test_SHP(52, 68, true, 11);
	std::vector<unsigned char> shp_rle_b = Build_Test_SHP(74, 90, true, 97);
	std::vector<unsigned char> shp_raw_c = Build_Test_SHP(44, 50, false, 173);

	auto render_scene = [&](bool enable_mt, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, enable_mt, false);
		MTRuntime::Set_Force_Parallel_For_Test(enable_mt && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		BSurface target(W, H, 2);
		target.Fill(0x1234);

		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		DepthBuffer = &zbuf;
		AlphaBuffer = &abuf;

		zbuf.Fill(0xFFFF);
		zbuf.Set_Scroll(ZBUFFER_MAX);
		zbuf.Pan(-137, -193, 0xFFFF);

		abuf.Fill(0x007F);
		abuf.Set_Scroll(0x8000);
		abuf.Pan(-137, -193, 0x007F);

		Surface * a_surf = abuf.Get_Surface();
		unsigned short * a_raw = static_cast<unsigned short *>(a_surf->Lock(Point2D(0, 0)));
		int const a_count = a_surf->Get_Width() * a_surf->Get_Height();
		for (int i = 0; i < a_count; ++i) {
			a_raw[i] = static_cast<unsigned short>(32 + ((i * 13) % 180));
		}
		a_surf->Unlock();

		target.Lock();
		if (enable_mt) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
		}

		for (int gy = -1; gy < 16; ++gy) {
			for (int gx = -1; gx < 12; ++gx) {
				int const px = gx * 60 + ((gy & 1) ? 30 : 0);
				int const py = view_rect.Y + gy * 30;
				int const h = ((gx + gy) % 4);
				int const bright = 200 + ((gx * 73 + gy * 41) % 750);
				bool const is_cliff = ((gx + gy * 3) % 5) == 0;
				bool const is_fog = ((gx * 5 + gy) % 13) == 0;
				bool const is_fill = ((gx * 3 + gy * 7) % 19) == 0;
				local_rules.IsBlendedFog = ((gx + gy) & 1) != 0;

				SyntheticIsoTileType const * t = is_cliff ? cliff_tile : flat_tile;
				t->Draw_Tile(
					&tile_drawer,
					0,
					target,
					px,
					py,
					view_rect,
					h,
					bright,
					true,
					0,
					is_fill,
					false,
					!is_fill && is_fog,
					0x39E7);
			}
		}

		BSurface voxel_scratch(36, 38, 1);
		for (int i = 0; i < 90; ++i) {
			int const sx = (i * 53) % (W - 20) - 10;
			int const sy = (i * 37) % (view_rect.Height - 10) - 15;
			unsigned char const * remap = (i % 3 == 0) ? remap_red : ((i % 3 == 1) ? remap_blue : remap_gold);
			int const zoff = -10 - (i % 40);
			ZGradientType const zg = static_cast<ZGradientType>(i % ZGRAD_COUNT);
			int const intensity = 300 + ((i * 61) % 650);

			ShapeFlags_Type flags = static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_ZWRITE | SHAPE_ALPHA);
			if ((i % 5) == 0) {
				flags = static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT50 | SHAPE_ALPHA);
				remap = nullptr;
			} else if ((i % 7) == 0) {
				flags = static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT50 | SHAPE_PREDATOR | SHAPE_ALPHA);
				remap = nullptr;
			}

			ShapeSet const * shp = (i % 4 == 0)
				? reinterpret_cast<ShapeSet const *>(shp_raw_c.data())
				: ((i & 1)
					? reinterpret_cast<ShapeSet const *>(shp_rle_a.data())
					: reinterpret_cast<ShapeSet const *>(shp_rle_b.data()));

			Draw_Shape(target, sprite_convert, shp, 0, Point2D(sx, sy), view_rect, flags, remap, zoff, zg, intensity);

			if ((i % 9) == 4) {
				unsigned char * vptr = static_cast<unsigned char *>(voxel_scratch.Lock(Point2D(0, 0)));
				for (int vp = 0; vp < 36 * 38; ++vp) {
					vptr[vp] = ((vp + i) % 5 == 0) ? 0 : static_cast<unsigned char>(1 + ((vp * 3 + i * 17) % 250));
				}
				voxel_scratch.Unlock();

				ShapeFlags_Type const vflags = (i == 49)
					? static_cast<ShapeFlags_Type>(SHAPE_PREDATOR | SHAPE_TRANSLUCENT50 | SHAPE_ZREAD | SHAPE_ALPHA)
					: static_cast<ShapeFlags_Type>(SHAPE_REMAP | SHAPE_ZREAD | SHAPE_ZWRITE | SHAPE_ALPHA);
				Blitter const * vblit = sprite_convert.Blitter_From_Flags(vflags);
				Blit_Block(
					target,
					sprite_convert,
					voxel_scratch,
					Rect(0, 0, 36, 38),
					Point2D((i * 41) % (W - 40), (i * 29) % (view_rect.Height - 40)),
					view_rect,
					remap_gold,
					vblit,
					zoff,
					ZGRAD_90DEG,
					intensity);

				unsigned char * wipe = static_cast<unsigned char *>(voxel_scratch.Lock(Point2D(0, 0)));
				std::memset(wipe, 0xFE, 36 * 38);
				voxel_scratch.Unlock();
			}

			if (i == 30) {
				unsigned char mut_remap[256];
				std::memcpy(mut_remap, remap_blue, sizeof(mut_remap));
				Draw_Shape(
					target,
					sprite_convert,
					reinterpret_cast<ShapeSet const *>(shp_rle_a.data()),
					0,
					Point2D(210, 180),
					view_rect,
					static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_REMAP | SHAPE_ZREAD | SHAPE_ZWRITE | SHAPE_ALPHA),
					mut_remap,
					zoff,
					ZGRAD_90DEG,
					1000);
				std::memset(mut_remap, 0, sizeof(mut_remap));
			}

			if (i == 45) {
				target.Draw_Line(view_rect, Point2D(10, 40), Point2D(610, 410), 0xF800);
				target.Fill_Rect(view_rect, Rect(120, 150, 48, 24), 0x07E0);
			}
		}

		if (enable_mt) {
			std::atomic<bool> stop_mouse{false};
			std::atomic<int> bad_mouse_flush{0};
			std::thread mouse_sim([&](void) {
				while (!stop_mouse.load(std::memory_order_relaxed)) {
					BSurface cursor_tmp(16, 16, 1);
					void * p = cursor_tmp.Lock(Point2D(0, 0));
					if (p != nullptr) {
						std::memset(p, 0x11, 256);
						cursor_tmp.Unlock();
					}
					if (MTRenderQueue::Should_Auto_Flush(&target)) {
						bad_mouse_flush.fetch_add(1, std::memory_order_relaxed);
					}
				}
			});
			MTRenderQueue::End_Pass();
			stop_mouse.store(true, std::memory_order_relaxed);
			mouse_sim.join();
			TEST_CHECK(bad_mouse_flush.load() == 0, "Non-owner mouse thread never sees Should_Auto_Flush == true");
			std::printf("    [workers=%d band=%d] enqueued=%llu flushes=%llu\n",
				workers,
				band_h,
				static_cast<unsigned long long>(MTRenderQueue::Stat_Enqueued_Commands()),
				static_cast<unsigned long long>(MTRenderQueue::Stat_Flush_Count()));
			TEST_CHECK(MTRenderQueue::Stat_Enqueued_Commands() > 150, "Commands were recorded into MTRenderQueue");
			TEST_CHECK(MTRenderQueue::Stat_Flush_Count() >= 2, "Mid-pass auto-flush barrier and End_Pass both flushed");
		}
		target.Unlock();

		BSurface composite(W, H, 2);
		composite.Fill(0);
		composite.Blit_From(view_rect, target, view_rect);

		Copy_Surface_Bytes(composite, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot serial_ref;
	RenderSnapshot mt_1w;
	RenderSnapshot mt_4w;
	RenderSnapshot mt_8w_odd;

	TEST_CHECK(render_scene(false, 1, 32, serial_ref), "Serial baseline render succeeded");
	TEST_CHECK(render_scene(true, 1, 32, mt_1w), "1-worker queued band render succeeded");
	TEST_CHECK(render_scene(true, 4, 32, mt_4w), "4-worker parallel band render succeeded");
	TEST_CHECK(render_scene(true, 8, 17, mt_8w_odd), "8-worker odd-height (17px) parallel band render succeeded");

	MTRuntime::Set_Force_Parallel_For_Test(false);
	MTRenderQueue::Set_Band_Height_For_Test(32);

	if (serial_ref.Color != mt_1w.Color || serial_ref.Depth != mt_1w.Depth) {
		for (std::size_t idx = 0; idx + 1 < serial_ref.Color.size(); idx += 2) {
			unsigned short const sc = *reinterpret_cast<unsigned short const *>(&serial_ref.Color[idx]);
			unsigned short const mc1 = *reinterpret_cast<unsigned short const *>(&mt_1w.Color[idx]);
			unsigned short const mc4 = *reinterpret_cast<unsigned short const *>(&mt_4w.Color[idx]);
			unsigned short const mc8 = *reinterpret_cast<unsigned short const *>(&mt_8w_odd.Color[idx]);
			if (sc != mc1 || sc != mc4 || sc != mc8) {
				int const pix = static_cast<int>(idx / 2);
				std::fprintf(stderr, "  First color diff at (%d,%d): serial=0x%04X 1w=0x%04X 4w=0x%04X 8w=0x%04X\n",
					pix % W, pix / W, sc, mc1, mc4, mc8);
				break;
			}
		}
		for (std::size_t idx = 0; idx + 1 < serial_ref.Depth.size(); idx += 2) {
			unsigned short const sz = *reinterpret_cast<unsigned short const *>(&serial_ref.Depth[idx]);
			unsigned short const mz1 = *reinterpret_cast<unsigned short const *>(&mt_1w.Depth[idx]);
			if (sz != mz1) {
				int const pix = static_cast<int>(idx / 2);
				std::fprintf(stderr, "  First Z diff at ring(%d,%d): serial=0x%04X 1w=0x%04X\n",
					pix % W, pix / W, sz, mz1);
				break;
			}
		}
	}
	TEST_CHECK(serial_ref.Color == mt_1w.Color, "1-worker band Color buffer is byte-identical to serial");
	TEST_CHECK(serial_ref.Depth == mt_1w.Depth, "1-worker band ZBuffer is byte-identical to serial");
	TEST_CHECK(serial_ref.Alpha == mt_1w.Alpha, "1-worker band ABuffer is byte-identical to serial");

	TEST_CHECK(serial_ref.Color == mt_4w.Color, "4-worker band Color buffer is byte-identical to serial");
	TEST_CHECK(serial_ref.Depth == mt_4w.Depth, "4-worker band ZBuffer is byte-identical to serial");
	TEST_CHECK(serial_ref.Alpha == mt_4w.Alpha, "4-worker band ABuffer is byte-identical to serial");

	TEST_CHECK(serial_ref.Color == mt_8w_odd.Color, "8-worker 17px-band Color buffer is byte-identical to serial");
	TEST_CHECK(serial_ref.Depth == mt_8w_odd.Depth, "8-worker 17px-band ZBuffer is byte-identical to serial");
	TEST_CHECK(serial_ref.Alpha == mt_8w_odd.Alpha, "8-worker 17px-band ABuffer is byte-identical to serial");

	DepthBuffer = nullptr;
	AlphaBuffer = nullptr;
	Scen = nullptr;
	Rule = nullptr;
	std::printf("  PASS (Color=%zu B, Z=%zu B, A=%zu B: 0 byte diffs across 1/4/8 workers)\n",
		serial_ref.Color.size(), serial_ref.Depth.size(), serial_ref.Alpha.size());
	return true;
}

class StubLocomotion : public ILocomotion
{
public:
	FootClass * LinkedFoot{nullptr};
	Coord DestCoord{0, 0, 0};
	Coord HeadCoord{0, 0, 0};
	bool Moving{false};

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void ** ppv) override
	{
		if (ppv != nullptr) *ppv = nullptr;
		return E_NOINTERFACE;
	}
	ULONG STDMETHODCALLTYPE AddRef(void) override { return 2; }
	ULONG STDMETHODCALLTYPE Release(void) override { return 1; }

	HRESULT STDMETHODCALLTYPE Link_To_Object(void * obj) override
	{
		LinkedFoot = static_cast<FootClass *>(obj);
		return S_OK;
	}
	boolean STDMETHODCALLTYPE Is_Moving(void) override { return Moving; }
	CoordStruct STDMETHODCALLTYPE Destination(void) override { return DestCoord; }
	CoordStruct STDMETHODCALLTYPE Head_To_Coord(void) override
	{
		if (HeadCoord != COORD_NONE || LinkedFoot == nullptr) {
			return HeadCoord;
		}
		return LinkedFoot->PositionCoord;
	}
	MoveType STDMETHODCALLTYPE Can_Enter_Cell(CellStruct) override { return MOVE_OK; }
	boolean STDMETHODCALLTYPE Is_To_Have_Shadow(void) override { return false; }
	Matrix3DStruct STDMETHODCALLTYPE Draw_Matrix(int *) override { Matrix3DStruct m{}; return m; }
	Matrix3DStruct STDMETHODCALLTYPE Shadow_Matrix(int *) override { Matrix3DStruct m{}; return m; }
	Point2DStruct STDMETHODCALLTYPE Draw_Point(void) override { Point2DStruct p{0, 0}; return p; }
	Point2DStruct STDMETHODCALLTYPE Shadow_Point(void) override { Point2DStruct p{0, 0}; return p; }
	VisualType STDMETHODCALLTYPE Visual_Character(boolean) override { return VISUAL_NORMAL; }
	int STDMETHODCALLTYPE Z_Adjust(void) override { return 0; }
	ZGradientType STDMETHODCALLTYPE Z_Gradient(void) override { return ZGRAD_90DEG; }
	boolean STDMETHODCALLTYPE Process(void) override { return false; }
	void STDMETHODCALLTYPE Move_To(CoordStruct to) override { DestCoord = Coord(to); }
	void STDMETHODCALLTYPE Stop_Moving(void) override { Moving = false; }
	void STDMETHODCALLTYPE Do_Turn(DirStruct) override {}
	void STDMETHODCALLTYPE Unlimbo(void) override {}
	void STDMETHODCALLTYPE Tilt_Pitch_AI(void) override {}
	boolean STDMETHODCALLTYPE Power_On(void) override { return true; }
	boolean STDMETHODCALLTYPE Power_Off(void) override { return true; }
	boolean STDMETHODCALLTYPE Is_Powered(void) override { return true; }
	boolean STDMETHODCALLTYPE Is_Ion_Sensitive(void) override { return false; }
	boolean STDMETHODCALLTYPE Push(DirStruct) override { return false; }
	boolean STDMETHODCALLTYPE Shove(DirStruct) override { return false; }
	void STDMETHODCALLTYPE Force_Track(int, CoordStruct) override {}
	LayerType STDMETHODCALLTYPE In_Which_Layer(void) override { return LAYER_GROUND; }
	void STDMETHODCALLTYPE Force_Immediate_Destination(CoordStruct) override {}
	void STDMETHODCALLTYPE Force_New_Slope(int) override {}
	boolean STDMETHODCALLTYPE Is_Moving_Now(void) override { return Moving; }
	int STDMETHODCALLTYPE Apparent_Speed(void) override { return 10; }
	int STDMETHODCALLTYPE Drawing_Code(void) override { return 0; }
	FireErrorType STDMETHODCALLTYPE Can_Fire(void) override { return FIRE_OK; }
	int STDMETHODCALLTYPE Get_Status(void) override { return 0; }
	void STDMETHODCALLTYPE Acquire_Hunter_Seeker_Target(void) override {}
	boolean STDMETHODCALLTYPE Is_Surfacing(void) override { return false; }
	void STDMETHODCALLTYPE Mark_All_Occupation_Bits(int) override {}
	std::atomic<int> * MovingHereQueries{nullptr};
	boolean STDMETHODCALLTYPE Is_Moving_Here(CoordStruct to) override
	{
		if (MovingHereQueries != nullptr) ++*MovingHereQueries;
		return Moving && Coord(to) == HeadCoord;
	}
	boolean STDMETHODCALLTYPE Will_Jump_Tracks(void) override { return false; }
	boolean STDMETHODCALLTYPE Is_Really_Moving_Now(void) override { return Moving; }
	void STDMETHODCALLTYPE Stop_Movement_Animation(void) override {}
	void STDMETHODCALLTYPE Limbo(void) override {}
	void STDMETHODCALLTYPE Lock(void) override {}
	void STDMETHODCALLTYPE Unlock(void) override {}
	int STDMETHODCALLTYPE Get_Track_Number(void) override { return -1; }
	int STDMETHODCALLTYPE Get_Track_Index(void) override { return -1; }
	int STDMETHODCALLTYPE Get_Speed_Accum(void) override { return 0; }
};

class UnknownLocomotion final : public StubLocomotion {
public:
	std::atomic<int> WorkerCalls{0};
	int CallerCalls{0};

	void Observe()
	{
		if (MTRuntime::In_Parallel_Region()) ++WorkerCalls;
		else ++CallerCalls;
	}
	boolean STDMETHODCALLTYPE Is_Moving() override { Observe(); return Moving; }
	CoordStruct STDMETHODCALLTYPE Destination() override { Observe(); return DestCoord; }
	CoordStruct STDMETHODCALLTYPE Head_To_Coord() override { Observe(); return StubLocomotion::Head_To_Coord(); }
	MoveType STDMETHODCALLTYPE Can_Enter_Cell(CellStruct) override { Observe(); return MOVE_OK; }
	boolean STDMETHODCALLTYPE Is_Moving_Here(CoordStruct to) override { Observe(); return StubLocomotion::Is_Moving_Here(to); }
	boolean STDMETHODCALLTYPE Will_Jump_Tracks() override { Observe(); return false; }
};

struct TestPath {
	bool Found{false};
	Cell Start{0, 0};
	Cell LastOverlap{0, 0};
	Cell LastFixup{0, 0};
	int Cost{0};
	unsigned int const * Overlap{nullptr};
	std::vector<FacingType> Moves;
	std::vector<unsigned int> Heights;

	explicit TestPath(PathStruct const * path)
	{
		if (path != nullptr) {
			Found = true;
			Start = path->Start;
			LastOverlap = path->LastOverlap;
			LastFixup = path->LastFixup;
			Cost = path->Cost;
			Overlap = path->Overlap;
			Moves.assign(path->Command, path->Command + path->Length);
			Heights.assign(path->Height, path->Height + path->Length);
		}
	}

	bool operator==(TestPath const & other) const
	{
		return Found == other.Found && Start == other.Start && LastOverlap == other.LastOverlap
			&& LastFixup == other.LastFixup && Cost == other.Cost && Overlap == other.Overlap
			&& Moves == other.Moves && Heights == other.Heights;
	}
};

class ReplacementPathBuilding : public BuildingClass
{
public:
	explicit ReplacementPathBuilding(NoInitClass const & init) : BuildingClass(init) {}
	mutable int TypeReads{0};
	ObjectTypeClass const * Class_Of(void) const override
	{
		++TypeReads;
		return Class;
	}
};

class SyntheticPathUnit : public UnitClass
{
public:
	explicit SyntheticPathUnit(NoInitClass const & x) : UnitClass(x) {}

	virtual RTTIType Fetch_RTTI(void) const override { return RTTI_UNIT; }
	virtual ObjectTypeClass const * Class_Of(void) const override { return Class; }
	virtual TechnoTypeClass const * Techno_Type_Class(void) const override { return Class; }
	void (*BeforeSearch)(){nullptr};
	virtual bool Is_Allowed_To_Leave_Map(void) const override
	{
		if (BeforeSearch != nullptr) BeforeSearch();
		return false;
	}
	TestPath CapturedPath{nullptr};
	virtual void Fixup_Path(PathStruct * path) override { CapturedPath = TestPath(path); }
	virtual bool Mark(MarkType mark) override
	{
		CellClass & cell = Map[Get_Cell()];
		if (mark == MARK_UP || mark == MARK_DOWN) {
			cell.OccupierPtr = mark == MARK_UP ? nullptr : this;
			cell.Flag.Occupy.Vehicle = mark == MARK_DOWN;
		}
		return true;
	}
	virtual void Assign_Destination(AbstractClass * target, bool = true) override
	{
		NavCom = target;
		if (target != nullptr) Locomotion->Move_To(target->Destination_Coord(this));
	}
};

#ifdef RA2_MODERN_BUILD
struct PathRoundingCheck {
	inline static PathRoundingCheck * Active = nullptr;
	std::thread::id Caller = std::this_thread::get_id();
	std::promise<void> Arrived;
	std::shared_future<void> Ready = Arrived.get_future().share();
	std::atomic<int> WorkerSamples{0};
	std::atomic<bool> Correct{true};
	std::vector<std::fenv_t> Saved;

	// One blocking task per participant makes each persistent worker visit the barrier exactly once.
	void Set_Worker_Modes(bool restore)
	{
		int const count = MTRuntime::Worker_Count();
		Saved.resize(count);
		std::barrier rendezvous(count);
		MTRuntime::Parallel_For(count, 1, [&](int, int, int worker) {
			if (worker != 0) {
				if (restore) {
					if (std::fegetround() != FE_UPWARD) Correct = false;
					if (std::fesetenv(&Saved[worker]) != 0) Correct = false;
				} else {
					if (std::fegetenv(&Saved[worker]) != 0 || std::fesetround(FE_UPWARD) != 0) Correct = false;
				}
			}
			rendezvous.arrive_and_wait();
		});
	}

	static void Before_Search()
	{
		if (!MTRuntime::In_Parallel_Region()) return;
		if (std::fegetround() != FE_TOWARDZERO) Active->Correct = false;
		if (std::this_thread::get_id() == Active->Caller) {
			Active->Ready.wait_for(std::chrono::seconds(2));
		} else if (Active->WorkerSamples.fetch_add(1) == 0) {
			Active->Arrived.set_value();
		}
	}
};
#endif

TestPath Serial_Test_Path(FootClass * foot, Cell source, Cell dest,
	AStarClass::ObstacleAvoidanceType avoidance, int capacity = 2000)
{
	FacingType moves[2000];
	Search.Set_Move_Buffer_Cap(capacity);
	return TestPath(Search.Find_Path(source, dest, foot, moves, -1, MZONE_NONE, avoidance));
}

// Runs the production cache lookup and compares the result against a fresh serial search on the same live map.
bool Check_Path_Query(FootClass * unit, Cell dest, int offset,
	AStarClass::ObstacleAvoidanceType avoidance, bool expect_hit, int capacity = 2000, bool pickup = true)
{
	Cell const source = Follow_Path(unit->Destination_Coord().As_Cell(), offset, unit->Path);
	std::uint64_t const hits = MTPathfinder::Stat_Cache_Hit_Count();
	std::uint64_t const invalidated = MTPathfinder::Stat_Invalidated_Count();
	if (pickup) unit->Mark(MARK_UP);
	FacingType moves[2000];
	TestPath const serial = Serial_Test_Path(unit, source, dest, avoidance, capacity);
	PathStruct * path = nullptr;
	bool const hit = MTPathfinder::Try_Consume_Cached_Path(unit, source, dest, moves, capacity, offset, avoidance, path);
	if (!hit) path = Search.Find_Path(source, dest, unit, moves, -1, MZONE_NONE, avoidance);
	TestPath const live(path);
	if (pickup) unit->Mark(MARK_DOWN);
	if (hit != expect_hit) {
		std::fprintf(stderr, "  workers=%d source=(%d,%d) goal=(%d,%d) offset=%d avoidance=%d entries=%llu hits=%llu invalidations=%llu\n",
			MTRuntime::Worker_Count(), source.X, source.Y, dest.X, dest.Y, offset, static_cast<int>(avoidance),
			MTPathfinder::Stat_Precomputed_Count(), MTPathfinder::Stat_Cache_Hit_Count(), MTPathfinder::Stat_Invalidated_Count());
	}
	TEST_CHECK(live == serial, "Consumed path or serial fallback matches all live path data");
	TEST_CHECK(MTPathfinder::Stat_Cache_Hit_Count() - hits == (expect_hit ? 1 : 0), "Unexpected cache hit/miss");
	TEST_CHECK(MTPathfinder::Stat_Invalidated_Count() - invalidated == (expect_hit ? 0 : 1), "Unexpected invalidation count");
	return true;
}

#ifdef RA2_MODERN_BUILD
struct PathRNG : Random2Class {
	static bool Same(Random2Class const & a, Random2Class const & b)
	{
		auto table = &PathRNG::Table;
		return a.unknown_00 == b.unknown_00 && a.*&PathRNG::Index1 == b.*&PathRNG::Index1
			&& a.*&PathRNG::Index2 == b.*&PathRNG::Index2 && std::equal(std::begin(a.*table), std::end(a.*table), std::begin(b.*table));
	}
};

bool Test_Long_Path_Dependencies(std::vector<SyntheticPathUnit *> const & units, std::vector<Cell> const & cells)
{
	constexpr int width = 48, height = 47;
	auto corner = std::find_if(cells.begin(), cells.end(), [&](Cell c) {
		return Map.In_Local_Radar(c + Cell(width + 1, 0)) && Map.In_Local_Radar(c + Cell(0, height + 1))
			&& Map.In_Local_Radar(c + Cell(width + 1, height + 1));
	});
	TEST_CHECK(corner != cells.end(), "The long path has room for 24 switchbacks");
	for (int y = 0; y <= height + 1; ++y) {
		for (int x = 0; x <= width + 1; ++x) {
			bool const lane = (y & 1) != 0 || x == ((y % 4 == 2) ? width : 1);
			bool const open = lane && x >= 1 && x <= width && y >= 1 && y <= height;
			Map[*corner + Cell(x, y)].Land = open ? LAND_CLEAR : LAND_ROCK;
		}
	}
	auto * mover = units[8];
	auto * leader = units.back();
	Cell const start = *corner + Cell(1, 1), goal = *corner + Cell(1, height);
	Cell const lead = *corner + Cell(width + 4, 5);
	mover->PositionCoord = Coord(start);
	mover->IsInPlayfield = false;
	mover->CurrentMission = MISSION_MOVE;
	mover->Path[0] = FACING_NONE;
	mover->Assign_Destination(&Map[goal]);
	leader->PositionCoord = Coord(lead);
	Logic.Add(leader);
	Logic.Add(mover);
	AStarMTContext ctx;
	MTPathDependencies deps;
	ctx.Begin_Search(mover, &deps);
	Search.Set_MT_Context(&ctx);
	auto const recorded = Serial_Test_Path(mover, start, goal, AStarClass::AVOIDANCE_NONE);
	Search.Set_MT_Context(nullptr);
	auto const serial = Serial_Test_Path(mover, start, goal, AStarClass::AVOIDANCE_NONE);
	TEST_CHECK(recorded == serial && serial.Moves.size() > 1025 && deps.Cells.size() > 1024 && deps.Cells.size() <= 4096,
		"A serial route longer than 1024 steps fits the expanded dependency budget");
	std::vector<int> indices;
	for (auto const & dep : deps.Cells) indices.push_back(dep.CellIndex);
	std::sort(indices.begin(), indices.end());
	TEST_CHECK(std::adjacent_find(indices.begin(), indices.end()) == indices.end(), "Each searched cell occurs exactly once");
	ctx.CurrentStamp = (1u << 27) - 1;
	ctx.SeenCellStamps[start.X + start.Y * MAP_CELL_W] = 1;
	ctx.Begin_Search(mover, &deps);
	for (int i = 0; i < 8; ++i) ctx.Record_Cell_And_Neighbors(&Map[start]);
	TEST_CHECK(deps.Cells.size() == 9, "Generation rollover records all nine neighbors once");
	mover->Mark(MARK_DOWN);
	MTRuntime::Configure(8, false, true);
	MTRuntime::Set_Force_Parallel_For_Test(false);
	MTPathfinder::Reset_Stats();
	MTPathfinder::Precompute_Tick_Paths(Logic);
	FacingType moves[2000];
	PathStruct * result = nullptr;
	TEST_CHECK(MTPathfinder::Try_Wavefront_Path(leader, lead, lead + Cell(2, 0), moves, 2000, 0, AStarClass::AVOIDANCE_NONE, result),
		"The long route runs in a speculative wave");
	TEST_CHECK(mover->Basic_Path(goal) && mover->CapturedPath == serial && MTPathfinder::Stat_Cache_Hit_Count() == 1
		&& MTPathfinder::Stat_Budget_Deferred_Count() == 0, "The complete switchback route is consumed from cache");
	std::printf("  Long path: %zu steps, %zu unique cell dependencies, 1 cache hit\n", serial.Moves.size() - 1, indices.size());
	MTPathfinder::End_Tick();
	mover->Mark(MARK_UP);
	Logic.Clear();
	for (int y = 0; y <= height + 1; ++y) {
		for (int x = 0; x <= width + 1; ++x) Map[*corner + Cell(x, y)].Land = LAND_CLEAR;
	}
	return true;
}

bool Test_Moving_Chain_Wave(std::vector<SyntheticPathUnit *> const & units, Cell origin, Cell leader_cell)
{
	auto * mover = units[8];
	auto * leader = units.back();
	Cell const start = origin + Cell(2, 0), goal = start + Cell(6, 0);
	Cell const front = start + Cell(1, 0);
	mover->CurrentMission = MISSION_MOVE;
	mover->IsInPlayfield = true;
	mover->PositionCoord = Coord(start);
	mover->Assign_Destination(&Map[goal]);
	leader->PositionCoord = Coord(leader_cell);
	Logic.Add(leader);
	Logic.Add(mover);
	std::array<std::unique_ptr<unsigned char[]>, 11> storage;
	std::array<StubLocomotion, 11> locomotors;
	std::array<UnitClass *, 10> chain;
	UnitClass * self = nullptr;
	for (size_t i = 0; i < storage.size(); ++i) {
		storage[i] = std::make_unique<unsigned char[]>(sizeof(UnitClass));
		auto * link = ::new (storage[i].get()) UnitClass(NoInitClass{});
		link->Class = mover->Class;
		link->AbstractFlags = 7;
		link->ID = 5600 + static_cast<int>(i);
		link->House = mover->House;
		link->IsActive = link->IsOccupyingCell = true;
		locomotors[i].LinkedFoot = link;
		link->Locomotion = static_cast<ILocomotion *>(&locomotors[i]);
		if (i == chain.size()) {
			self = link;
			self->PositionCoord = Coord(start);
			self->Path[0] = FACING_E;
		} else {
			chain[i] = link;
			link->PositionCoord = Coord(front + Cell(0, static_cast<int>(i)));
			link->NavCom = &Map[goal];
			auto & cell = Map[link->Get_Cell()];
			cell.OccupierPtr = link;
			cell.Flag.Occupy.Vehicle = true;
		}
	}
	TEST_CHECK(mover->Can_Enter_Cell(&Map[front]) == MOVE_MOVING_BLOCK, "The chain begins with a moving allied vehicle");
	auto * neighbor = units[9];
	neighbor->PositionCoord = Coord(start + Cell(0, 1));
	neighbor->CurrentMission = MISSION_MOVE;
	neighbor->Assign_Destination(&Map[goal]);
	enum ChainCase { DepthLimit, ClearTail, Cycle, IgnoreMover, SubCellMotion, CrossCellMotion, StopFifth, RedirectFifth, NewNavCom };
	for (auto kind : {DepthLimit, ClearTail, Cycle, IgnoreMover, SubCellMotion, CrossCellMotion, StopFifth, RedirectFifth, NewNavCom}) {
		TestPath serial(nullptr);
		Random2Class serial_rng(1);
		for (int workers : {1, 8}) {
			mover->Path[0] = FACING_NONE;
			for (size_t idx = 0; idx < chain.size(); ++idx) {
				auto * link = chain[idx];
				link->PositionCoord = Coord(front + Cell(0, static_cast<int>(idx)));
				link->Path[0] = FACING_S;
				link->NavCom = &Map[goal];
			}
			if (kind == ClearTail) chain.back()->Path[0] = FACING_NONE;
			if (kind == Cycle) chain[4]->Path[0] = FACING_N;
			if (kind == IgnoreMover) chain.front()->Path[0] = FACING_W;
			mover->Mark(MARK_DOWN);
			AStarMTContext ctx;
			ctx.Begin_Search(nullptr, nullptr);
			{
				MTPathfinder::MovingChainScope table;
				if (kind == IgnoreMover) Map[start].OccupierPtr = self;
				for (int i = 0; i < 3; ++i) {
					TEST_CHECK(MTPathfinder::Moving_Chain_Clears(&Map[front], false, nullptr) == (kind == ClearTail)
						&& !table.Local_Cache_Active(), "Three moving blocks use the uncached serial walk");
				}
				TEST_CHECK(MTPathfinder::Moving_Chain_Clears(&Map[front], false, nullptr) == (kind == ClearTail),
					"Ten progressing links and cycles block while a stopped tenth link clears");
				TEST_CHECK(table.Local_Cache_Active(), "The fourth moving block enables the local table");
				TEST_CHECK(MTPathfinder::Moving_Chain_Clears(&Map[front], false, nullptr) == (kind == ClearTail),
					"The compact serial entry preserves the result for the same ground cell");
				if (kind == ClearTail) {
					Map[start].OccupierPtr = self;
					TEST_CHECK(!MTPathfinder::Moving_Chain_Clears(&Map[start], false, nullptr),
						"A cached ninth-hop stop falls outside the ten checks from one preceding cell");
					Map[start].OccupierPtr = mover;
				}
				ctx.IgnoreFoot = self;
				TEST_CHECK(MTPathfinder::Moving_Chain_Clears(&Map[front], false, &ctx) == (kind == ClearTail || kind == IgnoreMover),
					"A cached neutral cycle that returns to the lifted mover clears for that mover");
				if (kind == DepthLimit) {
					Map[front].BridgeOccupierPtr = self;
					Map[front].IsUnderBridge = true;
					ctx.IgnoreFoot = nullptr;
					self->Path[0] = FACING_NONE;
					TEST_CHECK(MTPathfinder::Moving_Chain_Clears(&Map[front], true, &ctx)
						&& !MTPathfinder::Moving_Chain_Clears(&Map[front], false, &ctx), "The bridge and ground chains have distinct entries");
					self->Path[0] = FACING_E;
					Map[front].BridgeOccupierPtr = nullptr;
					Map[front].IsUnderBridge = false;
					if (workers == 1) {
						table.Check_Serial_Occupiers(&Map[start]);
					} else {
						MTPathfinder::MovingChainScope nested;
					}
					chain[4]->Path[0] = FACING_NONE;
					TEST_CHECK(!table.Local_Cache_Active() && MTPathfinder::Moving_Chain_Clears(&Map[front], false, nullptr),
						"A foreign occupier or a nested search expires the outer table before a link changes");
					chain[4]->Path[0] = FACING_S;
				}
				Map[start].OccupierPtr = mover;
			}
			MTRuntime::Configure(workers, false, true);
			MTRuntime::Set_Force_Parallel_For_Test(false);
			MTPathfinder::Reset_Stats();
			Scen->RandomNumber = Random2Class(58321);
			MTPathfinder::Precompute_Tick_Paths(Logic);
			FacingType moves[2000];
			PathStruct * path = nullptr;
			static CellClass const * replay_cell;
			static FootClass const * ignored_link;
			static std::atomic<int> replay_state;
			if (kind == DepthLimit && workers == 8) {
				replay_cell = &Map[front];
				ignored_link = chain.front();
				replay_state = 0;
				mover->BeforeSearch = [] {
					auto * ctx = AStarMTContext::Current();
					int pending = 0;
					if (!ctx || !ctx->Recorded || !MTRuntime::In_Parallel_Region() || !replay_state.compare_exchange_strong(pending, 1)) return;
					auto const * original = ctx->IgnoreFoot;
					bool const blocked = !MTPathfinder::Moving_Chain_Clears(replay_cell, false, ctx);
					ctx->IgnoreFoot = ignored_link;
					bool const clear = MTPathfinder::Moving_Chain_Clears(replay_cell, false, ctx);
					ctx->IgnoreFoot = original;
					if (blocked && clear && !MTPathfinder::Moving_Chain_Clears(replay_cell, false, ctx)) replay_state = 2;
				};
			}
			bool const dispatched = MTPathfinder::Try_Wavefront_Path(leader, leader_cell, leader_cell + Cell(3, 0),
				moves, 2000, 0, AStarClass::AVOIDANCE_NONE, path);
			if (mover->BeforeSearch) {
				mover->BeforeSearch = nullptr;
				TEST_CHECK(replay_state.load() == 2, "Changing the ignored foot bypasses a replayed result in the same request");
			}
			TEST_CHECK(dispatched == (workers == 8), "Only the eight-worker wave precomputes the chain route");
			if (kind == SubCellMotion) {
				chain[2]->PositionCoord = chain[2]->PositionCoord + Coord(14, 0, 0);
				chain[4]->PositionCoord = chain[4]->PositionCoord + Coord(-11, 9, 0);
				chain[7]->PositionCoord = chain[7]->PositionCoord + Coord(0, -13, 0);
			}
			if (kind == CrossCellMotion) {
				chain[4]->PositionCoord = chain[4]->PositionCoord + Coord(CELL_LEPTON_W, 0, 0);
			}
			if (kind == StopFifth) chain[4]->Path[0] = FACING_NONE;
			if (kind == RedirectFifth) chain[4]->Path[0] = FACING_E;
			if (kind == NewNavCom) chain[4]->NavCom = &Map[start];
			TEST_CHECK(mover->Basic_Path(goal), "The chain query returns a path");
			if (workers == 1) {
				serial = mover->CapturedPath;
				serial_rng = Scen->RandomNumber;
			} else {
				bool const changed = kind >= CrossCellMotion;
				TEST_CHECK(MTPathfinder::Stat_Cache_Hit_Count() == (changed ? 0 : 1)
					&& MTPathfinder::Stat_Invalidated_Count() == (changed ? 1 : 0), "A changed fifth link invalidates the pending route");
				TEST_CHECK(serial == mover->CapturedPath && PathRNG::Same(serial_rng, Scen->RandomNumber),
					"The chain's full path and RNG state match one-worker execution");
			}
			MTPathfinder::End_Tick();
		}
	}
	mover->Mark(MARK_UP);
	std::vector<MTPathfinder::RawBatchRequest> batch(2);
	std::vector<TestPath> serial_paths;
	for (size_t i = 0; i < batch.size(); ++i) {
		auto & req = batch[i];
		req.Foot = i == 0 ? mover : neighbor;
		req.From = req.Foot->Get_Cell();
		req.To = front;
		req.MZone = MZONE_NONE;
		req.Avoidance = AStarClass::AVOIDANCE_NONE;
		serial_paths.push_back(Serial_Test_Path(req.Foot, req.From, req.To, req.Avoidance));
	}
	TEST_CHECK(MTPathfinder::Execute_Parallel_Batch_For_Test(batch), "Two movers explore the common chain in one batch");
	for (size_t i = 0; i < batch.size(); ++i) {
		TEST_CHECK(batch[i].Found && TestPath(&batch[i].ResultPath) == serial_paths[i], "Both overlapping routes equal fresh serial paths");
	}
	unsigned const shared_hits = batch[0].SharedChainHits + batch[1].SharedChainHits;
	TEST_CHECK(shared_hits > 0, "At least one route consumes a moving-chain entry created by the other mover");
	std::printf("  Two-mover chain batch: %u cross-query memo hits\n", shared_hits);
	auto & source = Map[front];
	auto & under = Map[chain[1]->Get_Cell()];
	auto const source_height = source.Height;
	under.IsUnderBridge = true;
	chain.front()->Speed = 0.5;
	chain.front()->Path[0] = FACING_NONE;
	DirType south;
	south.Raw = static_cast<int>(FACING_S) << 13;
	chain.front()->PrimaryFacing.Set(south);
	for (int delta : {2, 3}) {
		source.Height = under.Height + delta;
		AStarMTContext ctx;
		MTPathDependencies deps;
		ctx.Begin_Search(mover, &deps);
		MTPathfinder::MovingChainScope table;
		TEST_CHECK(MTPathfinder::Moving_Chain_Clears(&source, false, &ctx) == (delta == 3),
			"A moving link follows primary facing and switches to the empty bridge only above two height levels");
		TEST_CHECK(std::any_of(deps.Cells.begin(), deps.Cells.end(), [&](auto const & dep) {
			return dep.Snapshot.CellID == source.CellID && dep.Snapshot.Height == source.Height;
		}), "The source height used for the bridge transition is recorded");
	}
	under.IsUnderBridge = false;
	source.Height = source_height;
	for (auto * link : chain) {
		auto & cell = Map[link->Get_Cell()];
		cell.OccupierPtr = nullptr;
		cell.Flag.Occupy.Vehicle = false;
		Technos.Delete(link);
		link->Locomotion = nullptr;
	}
	Technos.Delete(self);
	self->Locomotion = nullptr;
	Logic.Clear();
	return true;
}

bool Test_Adaptive_Wavefront(std::vector<SyntheticPathUnit *> const & units, std::vector<Cell> const & valid_cells)
{
	std::array<SyntheticPathUnit *, 19> movers{};
	int count = 0;
	for (auto const & cell : valid_cells) {
		if (cell.X % 8 != 0 || cell.Y % 5 != 0 || !Map.In_Local_Radar(cell - Cell(2, 2), true)
			|| !Map.In_Local_Radar(cell + Cell(5, 2), true)) continue;
		auto * mover = units[8 + count];
		mover->PositionCoord = Coord(cell);
		mover->LastPathingCell = cell;
		mover->IsInPlayfield = true;
		mover->CurrentMission = MISSION_MOVE;
		mover->Assign_Destination(&Map[cell + Cell(3, 0)]);
		mover->Mark(MARK_DOWN);
		movers[count++] = mover;
		if (count == static_cast<int>(movers.size())) break;
	}
	TEST_CHECK(count == static_cast<int>(movers.size()), "Enough independent routes exist to exceed the largest batch");
	auto request = [](SyntheticPathUnit * mover) {
		Cell const goal = mover->Get_Cell() + Cell(3, 0);
		mover->Mark(MARK_UP);
		auto const serial = Serial_Test_Path(mover, mover->Get_Cell(), goal, AStarClass::AVOIDANCE_NONE);
		mover->Mark(MARK_DOWN);
		return serial.Found && mover->Basic_Path(goal) && mover->CapturedPath == serial;
	};
	for (bool sparse : {false, true}) {
		Logic.Clear();
		if (sparse) {
			for (int i = 0; i < 250; ++i) Logic.Add(nullptr);
		}
		for (int i = 0; i < count; ++i) {
			if (sparse && (i == 3 || i == 4)) {
				for (int gap = 0; gap < 15; ++gap) Logic.Add(nullptr);
			}
			Logic.Add(movers[i]);
		}
		for (int workers : {1, 4, 8}) {
			MTRuntime::Configure(workers, false, true);
			MTRuntime::Set_Force_Parallel_For_Test(workers == 1);
			for (auto * mover : movers) {
				mover->Path[0] = FACING_NONE;
				mover->PathDelay = 0;
			}
			movers[1]->PathDelay = movers[2]->PathDelay = 1;
			MTPathfinder::Reset_Stats();
			MTPathfinder::Precompute_Tick_Paths(Logic);
			int const target = std::clamp(workers * 2, 8, 16);
			TEST_CHECK(request(movers[0]) && MTPathfinder::Stat_Direct_Count() == 1
				&& MTPathfinder::Stat_Precomputed_Count() == target,
				"Both dense and sparse Logic fill the worker-scaled batch on the first demand");

			movers[1]->PathDelay = movers[2]->PathDelay = 0;
			TEST_CHECK(request(movers[1]) && MTPathfinder::Stat_Direct_Count() == 2,
				"A newly eligible requester refills an overlapping wavefront");
			for (int i = 2; i < target + 2; ++i) {
				Cell const goal = movers[i]->Get_Cell() + Cell(3, 0);
				TEST_CHECK(Check_Path_Query(movers[i], goal, 0, AStarClass::AVOIDANCE_NONE, true),
					"The refill and each retained prediction consume their exact serial paths");
			}
			for (int i = target + 2; i < count; ++i) {
				TEST_CHECK(request(movers[i]), "Requests beyond the first batch match the serial path");
			}
			MTPathfinder::End_Tick();
			TEST_CHECK(MTPathfinder::Stat_Unused_Count() == 0 && MTPathfinder::Stat_Invalidated_Count() == 0,
				"No pending sparse or dense prediction was overwritten or recomputed unused");
		}
	}
	Logic.Clear();
	Logic.Add(movers[0]);
	Logic.Add(movers[1]);
	while (Logic.Count() < 256) Logic.Add(nullptr);
	for (int i = 2; i < 5; ++i) Logic.Add(movers[i]);
	for (auto * mover : movers) mover->Path[0] = FACING_NONE;
	MTPathfinder::Reset_Stats();
	MTPathfinder::Precompute_Tick_Paths(Logic);
	TEST_CHECK(request(movers[0]) && request(movers[2]) && MTPathfinder::Stat_Direct_Count() == 2,
		"An out-of-order demand can dispatch while an earlier cache slot is still live");
	TEST_CHECK(Check_Path_Query(movers[1], movers[1]->Get_Cell() + Cell(3, 0), 0, AStarClass::AVOIDANCE_NONE, true),
		"A candidate 256 slots later preserved the earlier pending result");
	TEST_CHECK(request(movers[3]) && request(movers[4]), "Later demands return their own serial paths");
	MTPathfinder::End_Tick();
	TEST_CHECK(MTPathfinder::Stat_Unused_Count() == 0, "An overlapping cache slot discarded no pending result");

	Logic.Clear();
	for (int i = 0; i < 3; ++i) Logic.Add(movers[i]);
	TEST_CHECK(valid_cells.size() > 4096, "The fixture covers more playable cells than the speculative dependency budget");
	static std::vector<Cell> const * budget_cells;
	static std::atomic<bool> started_speculative;
	static std::atomic<bool> finished_speculative;
	static std::atomic<bool> finished_direct;
	budget_cells = &valid_cells;
	movers[1]->BeforeSearch = []() {
		auto * ctx = AStarMTContext::Current();
		if (ctx == nullptr || !MTRuntime::In_Parallel_Region()) return;
		if (ctx->Recorded != nullptr) started_speculative = true;
		for (auto const & cell : *budget_cells) ctx->Record_Cell(&Map[cell]);
		if (ctx->Recorded != nullptr) finished_speculative = true;
		else finished_direct = true;
	};
	for (bool refill : {false, true}) {
		started_speculative = finished_speculative = finished_direct = false;
		for (int i = 0; i < 3; ++i) movers[i]->Path[0] = FACING_NONE;
		movers[2]->PathDelay = 1;
		MTPathfinder::Reset_Stats();
		MTPathfinder::Precompute_Tick_Paths(Logic);
		TEST_CHECK(request(movers[0]) && MTPathfinder::Stat_Precomputed_Count() == 2
			&& started_speculative && !finished_speculative && MTPathfinder::Stat_Budget_Deferred_Count() == 0,
			"The over-budget speculative search stops before the actual demand");
		if (refill) movers[2]->PathDelay = 0;
		TEST_CHECK(request(movers[1]) && finished_direct == refill && MTPathfinder::Stat_Direct_Count() == (refill ? 2 : 1)
			&& MTPathfinder::Stat_Budget_Deferred_Count() == 1 && MTPathfinder::Stat_Invalidated_Count() == 0
			&& MTPathfinder::Stat_Cache_Hit_Count() == 0,
			"Both serial and direct demand return the complete path and count one budget deferral");
		if (refill) {
			TEST_CHECK(Check_Path_Query(movers[2], movers[2]->Get_Cell() + Cell(3, 0), 0, AStarClass::AVOIDANCE_NONE, true),
				"The refill still records and consumes an independent follower after the budget abort");
		}
		MTPathfinder::End_Tick();
	}
	movers[1]->BeforeSearch = nullptr;
	budget_cells = nullptr;
	for (auto * mover : movers) mover->Mark(MARK_UP);
	Logic.Clear();
	return true;
}
#endif

#ifdef RA2_MODERN_BUILD
struct HuntFixtureStorage {
	std::vector<std::unique_ptr<unsigned char[]>> Blocks;
	template<class T> T * Make()
	{
		auto & bytes = Blocks.emplace_back(std::make_unique<unsigned char[]>(sizeof(T)));
		return ::new (bytes.get()) T(NoInitClass{});
	}
};

bool Test_Hunt_Path_Wave(SyntheticPathUnit * leader, std::vector<Cell> const & cells)
{
	HuntFixtureStorage storage;
	auto * type = storage.Make<UnitTypeClass>();
	type->MaxStrength = 400;
	type->IsLegalTarget = type->CanApproachTarget = true;
	type->Speed = SPEED_TRACK;
	type->MZone = MZONE_NORMAL;
	type->MovementRestrictedTo = LAND_NONE;
	type->MyEffectivenessCoefficient = 200;
	type->TargetDistanceCoefficient = -10;
	auto * weapon = storage.Make<WeaponTypeClass>();
	auto * projectile = storage.Make<BulletTypeClass>();
	auto * warhead = storage.Make<WarheadTypeClass>();
	projectile->IsAntiGround = true;
	warhead->Modifier[type->Armor] = 1.0;
	weapon->Bullet = projectile;
	weapon->WarheadPtr = warhead;
	weapon->Range = 1472;
	weapon->Attack = 90;
	weapon->Burst = 1;
	weapon->OmniFire = true;
	type->Weapons[0].Weapon = weapon;
	auto * hunter = storage.Make<UnitClass>();
	auto * target = storage.Make<UnitClass>();
	for (auto * unit : {hunter, target}) {
		unit->Class = type;
		unit->House = storage.Make<HouseClass>();
		unit->House->Class = storage.Make<HouseTypeClass>();
		unit->House->HeapID = static_cast<HousesType>(unit == hunter ? 0 : 1);
		unit->House->Enemy = HOUSE_NONE;
		unit->House->IsThreatRatingNodeActive = true;
		unit->ID = 4000 + unit->House->HeapID;
		unit->AbstractFlags = 7;
		unit->Strength = unit->EstimatedHealth = type->MaxStrength;
		unit->IsActive = unit->IsInPlayfield = unit->IsDown = unit->IsDiscoveredByPlayer = true;
		unit->Layer = LAYER_GROUND;
		unit->CurrentMission = unit == hunter ? MISSION_HUNT : MISSION_GUARD;
		unit->MissionQueue = MISSION_NONE;
		unit->CurrentTube = unit->DeathCounter = unit->FiringSyncDelay = unit->Ammo = -1;
		std::fill(std::begin(unit->Path), std::end(unit->Path), FACING_NONE);
		auto * drive = new DriveLocomotionClass;
		drive->Link_To_Object(unit);
		unit->Locomotion = static_cast<ILocomotion *>(drive);
		unit->SetLinkCount(1);
	}
	Point2D sum(0, 0);
	for (Cell const & cell : cells) {
		sum.X += cell.X;
		sum.Y += cell.Y;
	}
	int const n = static_cast<int>(cells.size());
	Cell const center(sum.X / n, sum.Y / n);
	Cell const start = center - Cell(8, 0);
	Cell const target_cell = center + Cell(7, 0);
	hunter->Position = Coord(start);
	auto const old_leader_position = leader->Position;
	auto const old_rng = Scen->RandomNumber;
	leader->Position = Coord(center - Cell(4, 12));
	auto * old_tactical = TacticalMap;
	TacticalMap = storage.Make<Tactical>();
	auto * old_player = PlayerPtr;
	PlayerPtr = hunter->House;
	Logic.Clear();
	Logic.Add(leader);
	Logic.Add(hunter);

	enum TargetMotion { Stationary, WithinCell, DifferentCell };
	struct HuntCase { bool Acquire; TargetMotion Motion; };
	for (auto const trial : {HuntCase{false, Stationary}, HuntCase{true, Stationary}, HuntCase{false, WithinCell},
		HuntCase{true, WithinCell}, HuntCase{false, DifferentCell}, HuntCase{true, DifferentCell}}) {
		std::array<FacingType, ARRAY_SIZE(hunter->Path)> reference_moves{};
		Cell reference_dest = CELL_NONE;
		Random2Class reference_rng(31);
		int reference_delay = -1;
		for (int workers : {1, 8}) {
			target->Position = Coord(target_cell);
			target->EstimatedHealth = type->MaxStrength;
			Map[target_cell].OccupierPtr = target;
			Map[target_cell].Flag.Occupy.Vehicle = true;
			hunter->TarCom = trial.Acquire ? nullptr : target;
			hunter->NavCom = nullptr;
			auto * drive = new DriveLocomotionClass;
			drive->Link_To_Object(hunter);
			hunter->Locomotion = static_cast<ILocomotion *>(drive);
			hunter->Position = Coord(start);
			hunter->PrimaryFacing.Set(DirType(FACING_N));
			std::fill(std::begin(hunter->Path), std::end(hunter->Path), FACING_NONE);
			hunter->Shorten_Mission_Timer();
			hunter->PathDelay = 0;
			Scen->RandomNumber = Random2Class(314159);
			MTRuntime::Configure(workers, false, true);
			MTRuntime::Set_Force_Parallel_For_Test(false);
			MTPathfinder::Reset_Stats();
			MTPathfinder::Precompute_Tick_Paths(Logic);
			MTCombat::Begin_Wave(Logic, 0);
			TEST_CHECK((MTCombat::Approach_For(*hunter) != nullptr) == (workers == 8), "Hunt geometry is wave-local");
			TEST_CHECK(leader->Basic_Path(leader->Get_Cell() + Cell(3, 0)),
				"The first demand opens the Hunt path wave");
			if (trial.Motion == WithinCell) {
				++target->Position.X;
			} else if (trial.Motion == DifferentCell) {
				Map[target_cell].OccupierPtr = nullptr;
				Map[target_cell].Flag.Occupy.Vehicle = false;
				target->Position = Coord(target_cell + Cell(0, 6));
				Map[target->Get_Cell()].OccupierPtr = target;
				Map[target->Get_Cell()].Flag.Occupy.Vehicle = true;
			}
			int const delay = hunter->Do_MISSION_HUNT();
			TEST_CHECK(hunter->TarCom == target && hunter->NavCom && hunter->NavCom->RTTI == RTTI_CELL,
				"Live Hunt selected the enemy and assigned an approach cell");
			Cell const destination = Coord(hunter->Locomotion->Destination()).As_Cell();
			TEST_CHECK(hunter->NavCom == &Map[destination], "Drive received the approach destination");
			hunter->Locomotion->Process();
			auto const end = std::find(std::begin(hunter->Path), std::end(hunter->Path), FACING_NONE);
			TEST_CHECK(end != hunter->Path && end != std::end(hunter->Path)
				&& Follow_Path(start, static_cast<int>(end - hunter->Path), hunter->Path) == destination,
				"The native drive requested a complete path to the approach cell");
			if (workers == 1) {
				std::copy(std::begin(hunter->Path), std::end(hunter->Path), reference_moves.begin());
				reference_dest = destination;
				reference_delay = delay;
				reference_rng = Scen->RandomNumber;
				TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == 0, "One-worker Hunt uses serial A*");
			} else {
				TEST_CHECK(destination == reference_dest && delay == reference_delay
					&& std::equal(std::begin(hunter->Path), std::end(hunter->Path), reference_moves.begin())
					&& PathRNG::Same(reference_rng, Scen->RandomNumber), "Hunt destination, path, delay and RNG match serial");
				bool const stationary = trial.Motion == Stationary;
				TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == 2 && MTPathfinder::Stat_Cache_Hit_Count() == (stationary ? 1u : 0u)
					&& MTPathfinder::Stat_Invalidated_Count() == (stationary ? 0u : 1u), "Only the unchanged Hunt prediction is consumed");
			}
			Map[target->Get_Cell()].OccupierPtr = nullptr;
			Map[target->Get_Cell()].Flag.Occupy.Vehicle = false;
			MTCombat::End_Wave();
			MTPathfinder::End_Tick();
		}
	}
	Logic.Clear();
	for (auto * unit : {hunter, target}) {
		Technos.Delete(unit);
		unit->Locomotion = nullptr;
		unit->RadioLinks.Clear();
	}
	TacticalMap = old_tactical;
	PlayerPtr = old_player;
	leader->Mark(MARK_UP);
	leader->Position = old_leader_position;
	Scen->RandomNumber = old_rng;
	return true;
}

bool Test_Pruned_Cell_Tiered_Dependencies(std::vector<SyntheticPathUnit *> const & units, Cell origin, Cell leader_cell)
{
	HuntFixtureStorage storage;
	auto * mover = storage.Make<UnitClass>();
	mover->Class = units[8]->Class;
	mover->House = units[8]->House;
	mover->ID = 7180;
	mover->AbstractFlags = 7;
	mover->Strength = 400;
	mover->IsActive = mover->IsInPlayfield = mover->IsDown = mover->IsOccupyingCell = true;
	mover->Layer = LAYER_GROUND;
	mover->CurrentMission = MISSION_MOVE;
	mover->MissionQueue = MISSION_NONE;
	mover->CurrentTube = mover->DeathCounter = mover->FiringSyncDelay = mover->Ammo = -1;
	std::fill(std::begin(mover->Path), std::end(mover->Path), FACING_NONE);
	auto * mover_drive = new DriveLocomotionClass;
	mover_drive->Link_To_Object(mover);
	mover->Locomotion = static_cast<ILocomotion *>(mover_drive);
	mover->SetLinkCount(1);

	auto * flank = units[9];
	auto * leader = units.back();
	Cell const start((origin.X + 3) / 4 * 4 + 1, (origin.Y + 3) / 4 * 4 + 1);
	Cell const goal = start + Cell(10, 0);
	mover->Position = Coord(start);
	mover->LastPathingCell = start;
	mover->PrimaryFacing.Set(DirType(FACING_E));
	mover->PathDelay = 0;
	mover->NavCom = &Map[goal];
	mover->Locomotion->Move_To(Coord(goal));

	AStarMTContext ctx;
	MTPathDependencies deps;
	ctx.Begin_Search(mover, &deps);
	Search.Set_MT_Context(&ctx);
	auto const baseline = Serial_Test_Path(mover, start, goal, AStarClass::AVOIDANCE_NONE);
	Search.Set_MT_Context(nullptr);
	TEST_CHECK(baseline.Found && !deps.PrunedCells.empty() && deps.WallOnlyOverlayData,
		"Native UnitClass hierarchical corridor search records pruned flank cells and wall-gated OverlayData");

	int pruned_index = -1;
	for (auto const & p : deps.PrunedCells) {
		bool const in_full = std::any_of(deps.Cells.begin(), deps.Cells.end(),
			[&](MTCellDependency const & c) { return c.CellIndex == p.CellIndex; });
		if (!in_full && Map.Array[p.CellIndex] != nullptr) {
			pruned_index = p.CellIndex;
			break;
		}
	}
	TEST_CHECK(pruned_index >= 0, "At least one flank cell was pruned without full occupier recording");
	CellClass & pruned_cell = *Map.Array[pruned_index];
	CellClass & corridor_cell = *Map.Array[deps.Cells.front().CellIndex];

	leader->PositionCoord = Coord(leader_cell);
	leader->IsInPlayfield = true;
	leader->CurrentMission = MISSION_MOVE;
	leader->PathDelay = 0;
	Logic.Clear();
	Logic.Add(leader);
	Logic.Add(mover);
	MTRuntime::Configure(8, false, true);
	MTRuntime::Set_Force_Parallel_For_Test(false);

	auto precompute = [&]() {
		mover->Path[0] = FACING_NONE;
		mover->IsDown = true;
		Map[start].OccupierPtr = mover;
		Map[start].Flag.Occupy.Vehicle = true;
		MTPathfinder::Reset_Stats();
		MTPathfinder::Precompute_Tick_Paths(Logic);
		FacingType moves[2000];
		PathStruct * path = nullptr;
		return MTPathfinder::Try_Wavefront_Path(leader, leader_cell, leader_cell + Cell(3, 0),
			moves, 2000, 0, AStarClass::AVOIDANCE_NONE, path);
	};
	auto consume_native = [&](bool expect_hit) {
		Map[start].OccupierPtr = nullptr;
		Map[start].Flag.Occupy.Vehicle = false;
		mover->IsDown = false;
		bool const ok = Check_Path_Query(mover, goal, 0, AStarClass::AVOIDANCE_NONE, expect_hit, 2000, false);
		mover->IsDown = true;
		Map[start].OccupierPtr = mover;
		Map[start].Flag.Occupy.Vehicle = true;
		return ok;
	};

	// Flank tank moving onto a pruned cell and non-wall OverlayData changes preserve the cached corridor path.
	TEST_CHECK(precompute(), "Wavefront precomputes corridor path");
	flank->PositionCoord = Coord(pruned_cell.CellID);
	flank->NavCom = &Map[goal];
	flank->Path[0] = FACING_E;
	pruned_cell.OccupierPtr = flank;
	pruned_cell.Flag.Occupy.Vehicle = true;
	auto const saved_overlay_data = corridor_cell.OverlayData;
	corridor_cell.OverlayData = static_cast<unsigned char>(saved_overlay_data ^ 5u);
	TEST_CHECK(consume_native(true),
		"Flank tank movement in pruned subzone and non-wall OverlayData preserve cached path");
	corridor_cell.OverlayData = saved_overlay_data;
	pruned_cell.OccupierPtr = nullptr;
	pruned_cell.Flag.Occupy.Vehicle = false;
	MTPathfinder::End_Tick();

	// Mutating Height, IsUnderBridge, AdjacentObjectCount, or SubzoneID on the pruned cell invalidates.
	TEST_CHECK(precompute(), "Wavefront precomputes before pruned height change");
	auto const saved_h = pruned_cell.Height;
	pruned_cell.Height = static_cast<char>(saved_h + 2);
	TEST_CHECK(consume_native(false), "Pruned cell height change invalidates cached path");
	pruned_cell.Height = saved_h;
	MTPathfinder::End_Tick();

	TEST_CHECK(precompute(), "Wavefront precomputes before pruned bridge change");
	pruned_cell.IsUnderBridge = true;
	TEST_CHECK(consume_native(false), "Pruned cell bridge flag change invalidates cached path");
	pruned_cell.IsUnderBridge = false;
	MTPathfinder::End_Tick();

	TEST_CHECK(precompute(), "Wavefront precomputes before pruned adjacent object change");
	auto const saved_adj = pruned_cell.AdjacentObjectCount;
	pruned_cell.AdjacentObjectCount = static_cast<unsigned short>(saved_adj + 1);
	TEST_CHECK(consume_native(false), "Pruned cell AdjacentObjectCount change invalidates cached path");
	pruned_cell.AdjacentObjectCount = saved_adj;
	MTPathfinder::End_Tick();

	TEST_CHECK(precompute(), "Wavefront precomputes before pruned subzone change");
	short & pruned_subzone = Map.CellSubzones[Map.Get_Cell_Zone_Index(pruned_cell.CellID)].SubzoneID[SUBZONE_FINE];
	short const saved_sz = pruned_subzone;
	pruned_subzone = Map.CellSubzones[Map.Get_Cell_Zone_Index(start)].SubzoneID[SUBZONE_FINE];
	TEST_CHECK(consume_native(false), "Pruned cell fine subzone change invalidates cached path");
	pruned_subzone = saved_sz;
	MTPathfinder::End_Tick();

	Map[start].OccupierPtr = nullptr;
	Map[start].Flag.Occupy.Vehicle = false;
	Technos.Delete(mover);
	mover->Locomotion = nullptr;
	mover->RadioLinks.Clear();

	// Derived UnitClass subclasses retain full OverlayData and neighborhood recording.
	class SubclassOverlayNeighborUnit final : public SyntheticPathUnit {
	public:
		explicit SubclassOverlayNeighborUnit(NoInitClass const & x) : SyntheticPathUnit(x) {}
		MoveType Can_Enter_Cell(CellClass const * cellptr, FacingType dir, int cell_height,
			CellClass const * cellptr2, bool use_loco) const override
		{
			if ((cellptr->OverlayData & 4u) != 0 || cellptr->Adjacent_Cell(FACING_S).Flag.Occupy.Vehicle) {
				return MOVE_NO;
			}
			return SyntheticPathUnit::Can_Enter_Cell(cellptr, dir, cell_height, cellptr2, use_loco);
		}
	};
	alignas(SubclassOverlayNeighborUnit) unsigned char sub_bytes[sizeof(SubclassOverlayNeighborUnit)]{};
	auto * sub_mover = ::new (sub_bytes) SubclassOverlayNeighborUnit(NoInitClass{});
	sub_mover->ID = 7181;
	sub_mover->AbstractFlags = 7;
	sub_mover->Strength = 400;
	sub_mover->IsActive = sub_mover->IsInPlayfield = sub_mover->IsDown = sub_mover->IsOccupyingCell = true;
	sub_mover->Layer = LAYER_GROUND;
	sub_mover->Class = units[8]->Class;
	sub_mover->House = units[8]->House;
	sub_mover->CurrentMission = MISSION_MOVE;
	sub_mover->MissionQueue = MISSION_NONE;
	sub_mover->CurrentTube = sub_mover->DeathCounter = sub_mover->FiringSyncDelay = sub_mover->Ammo = -1;
	std::fill(std::begin(sub_mover->Path), std::end(sub_mover->Path), FACING_NONE);
	auto * sub_drive = new DriveLocomotionClass;
	sub_drive->Link_To_Object(sub_mover);
	sub_mover->Locomotion = static_cast<ILocomotion *>(sub_drive);
	sub_mover->SetLinkCount(1);
	sub_mover->Position = Coord(start);
	sub_mover->LastPathingCell = start;
	sub_mover->PrimaryFacing.Set(DirType(FACING_E));
	sub_mover->PathDelay = 0;
	sub_mover->NavCom = &Map[goal];
	sub_mover->Locomotion->Move_To(Coord(goal));
	TEST_CHECK(Classify_MT_Native_Foot(sub_mover) == MTNativeFootKind::None,
		"Derived UnitClass with stock DriveLocomotionClass is excluded from native tiered shortcuts");

	Logic.Clear();
	Logic.Add(leader);
	Logic.Add(sub_mover);
	auto precompute_sub = [&]() {
		sub_mover->Path[0] = FACING_NONE;
		sub_mover->Mark(MARK_DOWN);
		MTPathfinder::Reset_Stats();
		MTPathfinder::Precompute_Tick_Paths(Logic);
		FacingType moves[2000];
		PathStruct * path = nullptr;
		return MTPathfinder::Try_Wavefront_Path(leader, leader_cell, leader_cell + Cell(3, 0),
			moves, 2000, 0, AStarClass::AVOIDANCE_NONE, path);
	};

	CellClass & step_cell = Map[start + Cell(1, 0)];
	auto const saved_step_ovd = step_cell.OverlayData;
	TEST_CHECK(precompute_sub(), "Wavefront precomputes derived UnitClass route");
	step_cell.OverlayData = static_cast<unsigned char>(saved_step_ovd ^ 4u);
	TEST_CHECK(Check_Path_Query(sub_mover, goal, 0, AStarClass::AVOIDANCE_NONE, false),
		"Derived UnitClass invalidates on non-wall OverlayData mutation");
	step_cell.OverlayData = saved_step_ovd;
	MTPathfinder::End_Tick();

	TEST_CHECK(precompute_sub(), "Wavefront precomputes derived UnitClass route before neighbor change");
	pruned_cell.OccupierPtr = flank;
	pruned_cell.Flag.Occupy.Vehicle = true;
	TEST_CHECK(Check_Path_Query(sub_mover, goal, 0, AStarClass::AVOIDANCE_NONE, false),
		"Derived UnitClass invalidates on adjacent flank cell mutation");
	pruned_cell.OccupierPtr = nullptr;
	pruned_cell.Flag.Occupy.Vehicle = false;
	MTPathfinder::End_Tick();

	sub_mover->Mark(MARK_UP);
	Technos.Delete(sub_mover);
	sub_mover->Locomotion = nullptr;
	sub_mover->RadioLinks.Clear();
	sub_mover->CapturedPath.~TestPath();
	flank->NavCom = nullptr;
	flank->Path[0] = FACING_NONE;
	Logic.Clear();
	return true;
}

bool Test_Restore_Lifted_Leader_Wavefront(Cell origin)
{
	HuntFixtureStorage storage;
	auto * type = storage.Make<UnitTypeClass>();
	type->MaxStrength = 400;
	type->Speed = SPEED_TRACK;
	type->MZone = MZONE_NORMAL;
	type->MovementRestrictedTo = LAND_NONE;
	type->MaxSpeed = static_cast<MPHType>(24);
	auto * house = storage.Make<HouseClass>();
	house->Class = storage.Make<HouseTypeClass>();
	house->HeapID = static_cast<HousesType>(0);
	auto * enemy_house = storage.Make<HouseClass>();
	enemy_house->Class = storage.Make<HouseTypeClass>();
	enemy_house->HeapID = static_cast<HousesType>(1);

	std::array<UnitClass *, 4> tanks{};
	for (int i = 0; i < 4; ++i) {
		auto * u = storage.Make<UnitClass>();
		u->Class = type;
		u->House = (i == 2) ? enemy_house : house;
		u->ID = 7200 + i;
		u->AbstractFlags = 7;
		u->Strength = type->MaxStrength;
		u->IsActive = u->IsInPlayfield = u->IsDown = u->IsOccupyingCell = true;
		u->Layer = LAYER_GROUND;
		u->CurrentMission = MISSION_MOVE;
		u->MissionQueue = MISSION_NONE;
		u->CurrentTube = u->DeathCounter = u->FiringSyncDelay = u->Ammo = -1;
		std::fill(std::begin(u->Path), std::end(u->Path), FACING_NONE);
		auto * drive = new DriveLocomotionClass;
		drive->Link_To_Object(u);
		u->Locomotion = static_cast<ILocomotion *>(drive);
		u->SetLinkCount(1);
		tanks[i] = u;
	}

	Cell const leader_pos = origin + Cell(4, 4);
	Cell const f1_pos = leader_pos + Cell(0, 1);
	Cell const f2_pos = leader_pos + Cell(-1, 0);
	Cell const f3_pos = leader_pos + Cell(0, 3);
	Cell const leader_goal = leader_pos + Cell(7, 0);
	Cell const f1_goal = f1_pos + Cell(7, 0);
	Cell const f2_goal = leader_pos + Cell(4, 0);

	Cell const starts[4] = {leader_pos, f1_pos, f2_pos, f3_pos};
	Cell const goals[4] = {leader_goal, f1_goal, f2_goal, leader_pos};
	Logic.Clear();
	for (int i = 0; i < 4; ++i) {
		tanks[i]->Position = Coord(starts[i]);
		tanks[i]->LastPathingCell = starts[i];
		tanks[i]->PrimaryFacing.Set(DirType(FACING_E));
		tanks[i]->PathDelay = 0;
		tanks[i]->NavCom = &Map[goals[i]];
		tanks[i]->Locomotion->Move_To(Coord(goals[i]));
		Map[starts[i]].OccupierPtr = tanks[i];
		Map[starts[i]].Flag.Occupy.Vehicle = true;
		Logic.Add(tanks[i]);
	}

	MTRuntime::Configure(8, false, true);
	MTRuntime::Set_Force_Parallel_For_Test(false);
	MTPathfinder::Reset_Stats();
	MTPathfinder::Precompute_Tick_Paths(Logic);

	// Simulate Basic_Path lifting leader_unit before calling Find_Path.
	Map[leader_pos].OccupierPtr = nullptr;
	Map[leader_pos].Flag.Occupy.Vehicle = false;
	tanks[0]->IsDown = false;
	TestPath const expected_leader = Serial_Test_Path(tanks[0], leader_pos, leader_goal, AStarClass::AVOIDANCE_NONE);
	FacingType moves[2000];
	PathStruct * out_path = nullptr;
	bool const direct_ok = MTPathfinder::Try_Find_Path(tanks[0], leader_pos, leader_goal,
		moves, 2000, 0, AStarClass::AVOIDANCE_NONE, out_path);
	TEST_CHECK(direct_ok && TestPath(out_path) == expected_leader,
		"Lifted native UnitClass leader gets bit-exact direct path via Worker 0 IgnoreFoot");
	TEST_CHECK(!tanks[0]->IsDown && Map[leader_pos].OccupierPtr == nullptr && !Map[leader_pos].Flag.Occupy.Vehicle,
		"RestoreLiftedLeaderScope restores IsDown and Map[leader] cleanly on scope exit");

	// Basic_Path puts leader back down before returning to Logic.AI().
	tanks[0]->IsDown = true;
	Map[leader_pos].OccupierPtr = tanks[0];
	Map[leader_pos].Flag.Occupy.Vehicle = true;
	TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == 3,
		"Adjacent and crossing followers batch in parallel while dest==leader follower is deferred");

	for (int i : {1, 2}) {
		Map[starts[i]].OccupierPtr = nullptr;
		Map[starts[i]].Flag.Occupy.Vehicle = false;
		tanks[i]->IsDown = false;
		TestPath const serial = Serial_Test_Path(tanks[i], starts[i], goals[i], AStarClass::AVOIDANCE_NONE);
		PathStruct * cached = nullptr;
		bool const hit = MTPathfinder::Try_Consume_Cached_Path(tanks[i], starts[i], goals[i],
			moves, 2000, 0, AStarClass::AVOIDANCE_NONE, cached);
		TEST_CHECK(hit && TestPath(cached) == serial,
			"Follower near lifted leader consumes valid cached path matching post-MARK_DOWN world");
		tanks[i]->IsDown = true;
		Map[starts[i]].OccupierPtr = tanks[i];
		Map[starts[i]].Flag.Occupy.Vehicle = true;
	}

	MTPathfinder::End_Tick();
	TEST_CHECK(MTPathfinder::Stat_Cache_Hit_Count() == 2 && MTPathfinder::Stat_Invalidated_Count() == 0
		&& MTPathfinder::Stat_Unused_Count() == 0, "Zero invalidations or unused predictions for restored-leader batch");

	// Concurrent workers reaching a shared derived building never invoke virtual Class_Of() concurrently.
	{
		class ConcurrentGuardBuilding final : public BuildingClass {
		public:
			explicit ConcurrentGuardBuilding(NoInitClass const & init) : BuildingClass(init) {}
			mutable std::atomic<int> ActiveReaders{0};
			mutable std::atomic<bool> Raced{false};
			mutable int TotalReads{0};
			ObjectTypeClass const * Class_Of(void) const override
			{
				if (ActiveReaders.fetch_add(1, std::memory_order_acq_rel) != 0) {
					Raced.store(true, std::memory_order_relaxed);
				}
				++TotalReads;
				ActiveReaders.fetch_sub(1, std::memory_order_acq_rel);
				return Class;
			}
		};
		auto * btype = storage.Make<BuildingTypeClass>();
		alignas(ConcurrentGuardBuilding) unsigned char b_bytes[sizeof(ConcurrentGuardBuilding)]{};
		auto * derived_bldg = ::new (b_bytes) ConcurrentGuardBuilding(NoInitClass{});
		Cell const b_cell = leader_pos + Cell(2, 0);
		derived_bldg->ID = 7299;
		derived_bldg->AbstractFlags = 3;
		derived_bldg->House = enemy_house;
		derived_bldg->Class = btype;
		derived_bldg->IsActive = derived_bldg->IsDown = true;
		derived_bldg->PositionCoord = Coord(b_cell);
		derived_bldg->Next = nullptr;
		Map[b_cell].OccupierPtr = derived_bldg;

		for (int i = 0; i < 3; ++i) {
			tanks[i]->Path[0] = FACING_NONE;
			tanks[i]->PathDelay = 0;
			tanks[i]->NavCom = &Map[goals[i]];
			tanks[i]->Locomotion->Move_To(Coord(goals[i]));
		}
		MTPathfinder::Reset_Stats();
		MTPathfinder::Precompute_Tick_Paths(Logic);
		Map[leader_pos].OccupierPtr = nullptr;
		Map[leader_pos].Flag.Occupy.Vehicle = false;
		tanks[0]->IsDown = false;
		PathStruct * b_out = nullptr;
		MTPathfinder::Try_Find_Path(tanks[0], leader_pos, leader_goal, moves, 2000, 0, AStarClass::AVOIDANCE_NONE, b_out);
		tanks[0]->IsDown = true;
		Map[leader_pos].OccupierPtr = tanks[0];
		Map[leader_pos].Flag.Occupy.Vehicle = true;
		TEST_CHECK(!derived_bldg->Raced.load(), "Derived building Class_Of() is never called concurrently across workers");
		MTPathfinder::End_Tick();
		Map[b_cell].OccupierPtr = nullptr;
	}

	Logic.Clear();
	for (int i = 0; i < 4; ++i) {
		Map[starts[i]].OccupierPtr = nullptr;
		Map[starts[i]].Flag.Occupy.Vehicle = false;
		Technos.Delete(tanks[i]);
		tanks[i]->Locomotion = nullptr;
		tanks[i]->RadioLinks.Clear();
	}
	return true;
}

bool Test_Native_Unit_Fast_Path_And_Inline_Heap_Parity(
	std::vector<SyntheticPathUnit *> const & units, std::vector<Cell> const & valid_cells, Cell origin)
{
	HuntFixtureStorage storage;
	auto * house = units[1]->House;
	auto * utype = units[1]->Class;

	auto * fast_unit = storage.Make<UnitClass>();
	fast_unit->Class = utype;
	fast_unit->House = house;
	fast_unit->ID = 7300;
	fast_unit->AbstractFlags = 7;
	fast_unit->Strength = 400;
	fast_unit->IsActive = fast_unit->IsOccupyingCell = true;
	fast_unit->IsInLimbo = false;
	fast_unit->Layer = LAYER_GROUND;
	fast_unit->CurrentMission = MISSION_MOVE;
	fast_unit->MissionQueue = MISSION_NONE;
	fast_unit->CurrentTube = fast_unit->DeathCounter = fast_unit->FiringSyncDelay = fast_unit->Ammo = -1;
	std::fill(std::begin(fast_unit->Path), std::end(fast_unit->Path), FACING_NONE);
	auto * drive = new DriveLocomotionClass;
	drive->Link_To_Object(fast_unit);
	fast_unit->Locomotion = static_cast<ILocomotion *>(drive);
	fast_unit->SetLinkCount(1);

	SyntheticPathUnit * oracle_unit = units[1];
	TEST_CHECK(Classify_MT_Native_Foot(fast_unit) == MTNativeFootKind::NativeUnit
		&& Classify_MT_Native_Foot(oracle_unit) == MTNativeFootKind::None,
		"Native UnitClass takes fast path while SyntheticPathUnit exercises full virtual Can_Enter_Cell");

	float const saved_water_cost = Ground[LAND_WATER].Cost[SPEED_TRACK];
	float const saved_wall_cost = Ground[LAND_WALL].Cost[SPEED_TRACK];
	Ground[LAND_WATER].Cost[SPEED_TRACK] = 0.0f;
	Ground[LAND_WALL].Cost[SPEED_TRACK] = 0.0f;

	auto * wall_type = storage.Make<OverlayTypeClass>();
	wall_type->IsWall = true;
	wall_type->IsCrushable = false;
	wall_type->DamageLevels = 2;
	int const saved_overlay_count = OverlayTypes.Count();
	OverlayTypes.Add(wall_type);
	OverlayType const wall_id = static_cast<OverlayType>(OverlayTypes.Count() - 1);

	struct SavedCellState {
		Cell Pos;
		LandType Land;
		char Height;
		unsigned char Ramp;
		OverlayType Overlay;
		unsigned char OverlayData;
		unsigned char Flags;
		HousesType InfType;
		bool UnderBridge;
		bool BridgeTraversable;
		ObjectClass * Occupier;
	};
	std::vector<SavedCellState> saved_cells;
	auto save_and_get = [&](Cell c) -> CellClass & {
		CellClass & cell = Map[c];
		if (std::none_of(saved_cells.begin(), saved_cells.end(), [&](SavedCellState const & s) { return s.Pos == c; })) {
			saved_cells.push_back({c, cell.Land, cell.Height, cell.Ramp, cell.Overlay, cell.OverlayData,
				cell.Flag.Composite, cell.InfType, cell.IsUnderBridge != 0, cell.IsBridgeTraversable != 0, cell.OccupierPtr});
		}
		return cell;
	};

	for (int y = 0; y < 10; ++y) {
		for (int x = 0; x < 14; ++x) {
			save_and_get(origin + Cell(x, y));
		}
	}
	// Plateau at x=4..6, y=1..4 with ramps only at y=2 and cliffs elsewhere.
	for (int y = 1; y <= 4; ++y) {
		for (int x = 4; x <= 6; ++x) {
			CellClass & c = save_and_get(origin + Cell(x, y));
			c.Height = 1;
			c.Ramp = 0;
		}
	}
	save_and_get(origin + Cell(3, 2)).Ramp = 1;
	save_and_get(origin + Cell(4, 2)).Ramp = 1;
	save_and_get(origin + Cell(6, 2)).Ramp = 1;
	save_and_get(origin + Cell(7, 2)).Ramp = 1;
	save_and_get(origin + Cell(5, 1)).Height = 2;

	// Water channel at x=8, y=0..9 with a traversable bridge at y=5 and wall at y=8.
	for (int y = 0; y <= 9; ++y) {
		save_and_get(origin + Cell(8, y)).Land = LAND_WATER;
	}
	{
		CellClass & b = save_and_get(origin + Cell(8, 5));
		b.IsUnderBridge = true;
		b.IsBridgeTraversable = true;
		b.Height = static_cast<char>(b.Height - BRIDGE_CELL_HEIGHT);
	}
	{
		CellClass & w = save_and_get(origin + Cell(8, 8));
		w.Overlay = wall_id;
		w.Land = LAND_WALL;
	}

	{
		CellClass & inf_c = save_and_get(origin + Cell(2, 5));
		inf_c.Flag.Composite |= 0x04u;
		inf_c.InfType = house->HeapID;
	}
	save_and_get(origin + Cell(3, 5)).Flag.Occupy.Vehicle = true;

	SyntheticPathUnit * stationary_ally = units[2];
	stationary_ally->PositionCoord = Coord(origin + Cell(5, 6));
	stationary_ally->NavCom = nullptr;
	stationary_ally->Speed = 0.0;
	stationary_ally->Path[0] = FACING_NONE;
	save_and_get(origin + Cell(5, 6)).OccupierPtr = stationary_ally;
	save_and_get(origin + Cell(5, 6)).Flag.Occupy.Vehicle = true;

	SyntheticPathUnit * moving_ally = units[3];
	moving_ally->PositionCoord = Coord(origin + Cell(6, 6));
	moving_ally->NavCom = &Map[origin + Cell(12, 6)];
	moving_ally->Speed = 0.5;
	moving_ally->Path[0] = FACING_E;
	moving_ally->Path[1] = FACING_E;
	moving_ally->Path[2] = FACING_NONE;
	moving_ally->LastPathingCell = origin + Cell(6, 6);
	save_and_get(origin + Cell(6, 6)).OccupierPtr = moving_ally;
	save_and_get(origin + Cell(6, 6)).Flag.Occupy.Vehicle = true;

	Cell edge_inside = origin + Cell(1, 1);
	for (Cell const & c : valid_cells) {
		if (!Map.In_Local_Radar(c + Cell(0, -1), true) && Map.In_Local_Radar(c + Cell(0, 3), true)) {
			edge_inside = c + Cell(0, 1);
			CellClass & ec = save_and_get(c);
			ec.Height = 1;
			ec.Ramp = 1;
			break;
		}
	}

	{
		save_and_get(origin + Cell(1, 8));
		save_and_get(origin + Cell(11, 8));
		TubeClass tunnel_in(origin + Cell(1, 8), FACING_E);
		tunnel_in.Exit = origin + Cell(11, 8);
		TubeClass tunnel_out(origin + Cell(11, 8), FACING_W);
		tunnel_out.Exit = origin + Cell(1, 8);

		Map.Zone_Reset();
		for (int sz = SUBZONE_COUNT - 1; sz >= 0; --sz) {
			Map.SubzoneTracking[sz].Clear();
			Map.Reset_Subzone(sz);
		}
		Search.Reset();

		struct QuerySpec {
			Cell From;
			Cell To;
			AStarClass::ObstacleAvoidanceType Avoidance;
			bool Playfield;
		};
		QuerySpec const queries[] = {
			{origin + Cell(1, 2), origin + Cell(12, 5), AStarClass::AVOIDANCE_NONE, true},
			{origin + Cell(1, 2), origin + Cell(12, 5), AStarClass::AVOIDANCE_NONE, false},
			{origin + Cell(1, 1), origin + Cell(7, 4), AStarClass::AVOIDANCE_NONE, true},
			{origin + Cell(1, 5), origin + Cell(12, 6), AStarClass::AVOIDANCE_SOFT, true},
			{origin + Cell(5, 5), origin + Cell(12, 6), AStarClass::AVOIDANCE_HARD, true},
			{origin + Cell(0, 8), origin + Cell(13, 8), AStarClass::AVOIDANCE_NONE, false},
			{origin + Cell(0, 8), origin + Cell(13, 8), AStarClass::AVOIDANCE_NONE, true},
			{origin + Cell(2, 9), origin + Cell(12, 5), AStarClass::AVOIDANCE_NONE, true},
			{edge_inside, origin + Cell(10, 5), AStarClass::AVOIDANCE_NONE, true},
		};

		bool exercised_tunnel = false;
		for (auto const & q : queries) {
			for (FootClass * f : {static_cast<FootClass *>(fast_unit), static_cast<FootClass *>(oracle_unit)}) {
				f->PositionCoord = Coord(q.From);
				f->LastPathingCell = q.From;
				f->IsInPlayfield = q.Playfield;
				f->PrimaryFacing.Set(DirType(FACING_E));
			}
			TestPath const fast_path = Serial_Test_Path(fast_unit, q.From, q.To, q.Avoidance);
			TestPath const oracle_path = Serial_Test_Path(oracle_unit, q.From, q.To, q.Avoidance);
			TEST_CHECK(fast_path == oracle_path,
				"Native UnitClass fast path + inline heap matches full virtual Can_Enter_Cell bit-for-bit");
			if (std::find(fast_path.Moves.begin(), fast_path.Moves.end(), FACING_COUNT) != fast_path.Moves.end()) {
				exercised_tunnel = true;
			}
		}
		TEST_CHECK(exercised_tunnel, "Bidirectional tunnel fixture exercises FACING_COUNT in fast-path and oracle routes");

		for (int workers : {1, 4, 8}) {
			MTRuntime::Configure(workers, false, true);
			std::vector<MTPathfinder::RawBatchRequest> fast_batch(ARRAY_SIZE(queries));
			std::vector<MTPathfinder::RawBatchRequest> oracle_batch(ARRAY_SIZE(queries));
			fast_unit->IsInPlayfield = true;
			oracle_unit->IsInPlayfield = true;
			fast_unit->PositionCoord = Coord(queries[0].From);
			oracle_unit->PositionCoord = Coord(queries[0].From);
			for (std::size_t i = 0; i < ARRAY_SIZE(queries); ++i) {
				fast_batch[i].From = oracle_batch[i].From = queries[i].From;
				fast_batch[i].To = oracle_batch[i].To = queries[i].To;
				fast_batch[i].Foot = fast_unit;
				oracle_batch[i].Foot = oracle_unit;
				fast_batch[i].MZone = oracle_batch[i].MZone = MZONE_NORMAL;
				fast_batch[i].Avoidance = oracle_batch[i].Avoidance = queries[i].Avoidance;
			}
			TEST_CHECK(MTPathfinder::Execute_Parallel_Batch_For_Test(fast_batch)
				&& MTPathfinder::Execute_Parallel_Batch_For_Test(oracle_batch),
				"Parallel batch runs on both native fast-path unit and virtual oracle");
			for (std::size_t i = 0; i < ARRAY_SIZE(queries); ++i) {
				TEST_CHECK(fast_batch[i].Found == oracle_batch[i].Found
					&& TestPath(fast_batch[i].Found ? &fast_batch[i].ResultPath : nullptr)
						== TestPath(oracle_batch[i].Found ? &oracle_batch[i].ResultPath : nullptr),
					"Parallel worker batch fast path matches virtual oracle across 1/4/8 workers");
			}
		}
	}

	for (auto const & s : saved_cells) {
		CellClass & cell = Map[s.Pos];
		cell.Land = s.Land;
		cell.Height = s.Height;
		cell.Ramp = s.Ramp;
		cell.Overlay = s.Overlay;
		cell.OverlayData = s.OverlayData;
		cell.Flag.Composite = s.Flags;
		cell.InfType = s.InfType;
		cell.IsUnderBridge = s.UnderBridge;
		cell.IsBridgeTraversable = s.BridgeTraversable;
		cell.OccupierPtr = s.Occupier;
	}
	while (OverlayTypes.Count() > saved_overlay_count) {
		OverlayTypes.Delete_Index(OverlayTypes.Count() - 1);
	}
	Ground[LAND_WATER].Cost[SPEED_TRACK] = saved_water_cost;
	Ground[LAND_WALL].Cost[SPEED_TRACK] = saved_wall_cost;
	stationary_ally->NavCom = nullptr;
	moving_ally->NavCom = nullptr;
	moving_ally->Speed = 0.0;
	moving_ally->Path[0] = FACING_NONE;
	Technos.Delete(fast_unit);
	fast_unit->Locomotion = nullptr;
	fast_unit->RadioLinks.Clear();

	Map.Zone_Reset();
	for (int sz = SUBZONE_COUNT - 1; sz >= 0; --sz) {
		Map.SubzoneTracking[sz].Clear();
		Map.Reset_Subzone(sz);
	}
	Search.Reset();
	return true;
}
#endif

// Verifies 1 vs 4 vs 8 thread A* bit-exactness, overlay isolation, and dependency invalidation.
bool Test_Multithreaded_Pathfinding_Determinism(void)
{
	std::printf("[TEST 3] Multithreaded A* pathfinding determinism & dependency invalidation...\n");

#if defined(_MSC_VER) && defined(_M_IX86)
	_controlfp(_RC_CHOP, _MCW_RC);
#endif

	RulesClass local_rules(NoInitClass{});
	std::memset(&local_rules, 0, sizeof(local_rules));
	local_rules.CloseEnoughDistance = 256;
	local_rules.PathDelay = 0.0;
	local_rules.BlockagePathDelay = 0;
	Rule = &local_rules;

	ScenarioClass local_scen(NoInitClass{});
	std::memset(&local_scen, 0, sizeof(local_scen));
	Scen = &local_scen;
	Frame = 1;

	for (int s = 0; s < SPEED_COUNT; ++s) {
		Ground[LAND_CLEAR].Cost[s] = 1.0f;
		Ground[LAND_ROCK].Cost[s] = 0.0f;
	}

	std::vector<unsigned char> house_storage(sizeof(HouseClass), 0);
	HouseClass * dummy_house = new (house_storage.data()) HouseClass(NoInitClass{});

	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 60, 60), true, 0, false);
	Map.LocalRect = Rect(2, 2, 56, 52);
	Map.Fresh_Map();

	std::vector<Cell> valid_cells;
	for (int y = 0; y < MAP_CELL_H; ++y) {
		for (int x = 0; x < MAP_CELL_W; ++x) {
			CellClass * c = Map.Array[x + y * MAP_CELL_W];
			if (c != nullptr) {
				c->IsPredictedPath = false;
				if (Map.In_Local_Radar(c->CellID, true)) {
					valid_cells.push_back(c->CellID);
				}
			}
		}
	}
	TEST_CHECK(valid_cells.size() > 400, "Playable isometric cells initialized");

	for (std::size_t i = 0; i < valid_cells.size(); ++i) {
		Cell const c = valid_cells[i];
		if (((c.X * 7 + c.Y * 11) % 13) == 0 && (i % 5) != 0) {
			Map[c].Land = LAND_ROCK;
			Map[c].Passability = PASSABLE_BLOCKED;
			Map.CellZones[Map.Get_Cell_Zone_Index(c)].Passability = PASSABLE_BLOCKED;
		}
	}

	alignas(UnitTypeClass) unsigned char utype_mem[sizeof(UnitTypeClass)]{};
	UnitTypeClass * utype = new (utype_mem) UnitTypeClass(NoInitClass{});
	utype->Speed = SPEED_TRACK;
	utype->MZone = MZONE_NORMAL;
	utype->MovementRestrictedTo = LAND_NONE;
	utype->MaxSpeed = static_cast<MPHType>(24);
	utype->IsTrain = false;
	utype->Passive = false;

	int const num_queries = 36;
	std::vector<std::vector<unsigned char>> unit_storage(static_cast<std::size_t>(num_queries));
	std::vector<StubLocomotion> locos(static_cast<std::size_t>(num_queries));
	MTPathfinder::Set_Test_Locomotor_Implementation(&locos.front());
	std::vector<SyntheticPathUnit *> units(static_cast<std::size_t>(num_queries), nullptr);

	for (int q = 0; q < num_queries; ++q) {
		unit_storage[static_cast<std::size_t>(q)].assign(sizeof(SyntheticPathUnit), 0);
		SyntheticPathUnit * u = new (unit_storage[static_cast<std::size_t>(q)].data()) SyntheticPathUnit(NoInitClass{});
		u->AbstractFlags = 7;
		u->IsActive = true;
		u->IsInLimbo = false;
		u->IsOccupyingCell = true;
		u->IsInPlayfield = (q % 2 == 0);
		u->Class = utype;
		u->House = dummy_house;
		u->ThreatAvoidanceCoefficient = 0.0;
		u->CurrentTube = -1;
		u->DeathCounter = -1;
		u->HeadToCoord = COORD_NONE;
		u->Path[0] = FACING_NONE;
		DirType facing;
		facing.Raw = ((q * 32) & 0xFF) << 8;
		u->PrimaryFacing.Set(facing);

		std::size_t start_pick = (static_cast<std::size_t>(q) * 17 + 13) % valid_cells.size();
		while (Map[valid_cells[start_pick]].OccupierPtr != nullptr) {
			start_pick = (start_pick + 1) % valid_cells.size();
		}
		Cell const start = valid_cells[start_pick];
		Map[start].Land = LAND_CLEAR;
		Map[start].Passability = PASSABLE_LAND;
		Map.CellZones[Map.Get_Cell_Zone_Index(start)].Passability = PASSABLE_LAND;
		Coord const sc = Coord(start);
		u->PositionCoord = sc;
		u->LastPathingCell = start;

		std::size_t goal_pick = (static_cast<std::size_t>(q) * 53 + 211) % valid_cells.size();
		if (valid_cells[goal_pick] == start) {
			goal_pick = (goal_pick + 13) % valid_cells.size();
		}
		Cell const goal = valid_cells[goal_pick];
		Map[goal].Land = LAND_CLEAR;
		Map[goal].Passability = PASSABLE_LAND;
		Map.CellZones[Map.Get_Cell_Zone_Index(goal)].Passability = PASSABLE_LAND;

		locos[static_cast<std::size_t>(q)].LinkedFoot = u;
		locos[static_cast<std::size_t>(q)].HeadCoord = COORD_NONE;
		locos[static_cast<std::size_t>(q)].DestCoord = Coord(goal);
		*reinterpret_cast<ILocomotion **>(&u->Locomotion) = &locos[static_cast<std::size_t>(q)];
		u->NavCom = &Map[goal];

		Map[start].OccupierPtr = u;
		Map[start].Flag.Occupy.Vehicle = true;
		units[static_cast<std::size_t>(q)] = u;
	}

	Map.Zone_Reset();
	for (int sz = SUBZONE_COUNT - 1; sz >= 0; --sz) {
		Map.SubzoneTracking[sz].Clear();
		Map.Reset_Subzone(sz);
	}
	Search.Reset();

#ifdef RA2_MODERN_BUILD
	std::fenv_t previous_rounding;
	TEST_CHECK(std::fegetenv(&previous_rounding) == 0 && std::fesetround(FE_TOWARDZERO) == 0, "Set serial oracle to game rounding");
#endif
	std::vector<MTPathfinder::RawBatchRequest> serial_reqs(static_cast<std::size_t>(num_queries));
	for (int q = 0; q < num_queries; ++q) {
		SyntheticPathUnit * u = units[static_cast<std::size_t>(q)];
		Cell const from = u->Get_Cell();
		Cell const to = Coord(locos[static_cast<std::size_t>(q)].DestCoord).As_Cell();
		AStarClass::ObstacleAvoidanceType const av =
			(q % 3 == 0) ? AStarClass::AVOIDANCE_NONE
			: ((q % 3 == 1) ? AStarClass::AVOIDANCE_SOFT : AStarClass::AVOIDANCE_HARD);

		serial_reqs[static_cast<std::size_t>(q)].From = from;
		serial_reqs[static_cast<std::size_t>(q)].To = to;
		serial_reqs[static_cast<std::size_t>(q)].Foot = u;
		serial_reqs[static_cast<std::size_t>(q)].MZone = MZONE_NORMAL;
		serial_reqs[static_cast<std::size_t>(q)].Avoidance = av;

		Map[from].OccupierPtr = nullptr;
		Map[from].Flag.Occupy.Vehicle = false;
		FacingType moves[2000];
		PathStruct * p = Search.Find_Path(from, to, u, moves, -1, MZONE_NORMAL, av);
		if (p != nullptr && p->Length > 0) {
			serial_reqs[static_cast<std::size_t>(q)].Found = true;
			serial_reqs[static_cast<std::size_t>(q)].ResultPath = *p;
			serial_reqs[static_cast<std::size_t>(q)].Moves.assign(moves, moves + p->Length);
			serial_reqs[static_cast<std::size_t>(q)].Heights.assign(p->Height, p->Height + p->Length);
		} else {
			serial_reqs[static_cast<std::size_t>(q)].Found = false;
		}
		Map[from].OccupierPtr = u;
		Map[from].Flag.Occupy.Vehicle = true;
	}

	Cell const sentinel_before(123, 321);
	CellClass & invalid_ref = Map[Cell(-10, -10)];
	invalid_ref.CellID = sentinel_before;

	int found_paths = 0;
	for (auto const & request : serial_reqs) {
		if (request.Found) ++found_paths;
	}
	TEST_CHECK(found_paths >= 15, "Non-trivial paths found across obstacle grid");
	struct BatchConfig { int Prepare, Dispatch; };
	for (auto config : {BatchConfig{1, 1}, BatchConfig{4, 4}, BatchConfig{8, 8}, BatchConfig{1, 8}}) {
		MTRuntime::Configure(config.Prepare, false, true);
		std::vector<MTPathfinder::RawBatchRequest> batch(serial_reqs.size());
		for (std::size_t i = 0; i < batch.size(); ++i) {
			batch[i].From = serial_reqs[i].From;
			batch[i].To = serial_reqs[i].To;
			batch[i].Foot = serial_reqs[i].Foot;
			batch[i].MZone = serial_reqs[i].MZone;
			batch[i].Avoidance = serial_reqs[i].Avoidance;
		}
		if (config.Prepare != config.Dispatch) {
#ifdef RA2_MODERN_BUILD
			PathRoundingCheck rounding;
			PathRoundingCheck::Active = &rounding;
			for (auto * unit : units) unit->BeforeSearch = PathRoundingCheck::Before_Search;
#else
			// Hold the caller's first search until a worker claims another request.
			static auto const caller = std::this_thread::get_id();
			static std::promise<void> arrived;
			static auto const ready = arrived.get_future().share();
			static std::once_flag first_worker;
			for (auto * unit : units) {
				unit->BeforeSearch = []() {
					if (std::this_thread::get_id() == caller) {
						ready.wait_for(std::chrono::seconds(2));
					} else {
						std::call_once(first_worker, []() { arrived.set_value(); });
					}
				};
			}
#endif
			MTPathfinder::Execute_Parallel_Batch_For_Test(batch, []() {
				std::thread change([]() { MTRuntime::Configure(8, false, true); });
				change.join();
#ifdef RA2_MODERN_BUILD
				PathRoundingCheck::Active->Set_Worker_Modes(false);
#endif
			});
			for (auto * unit : units) unit->BeforeSearch = nullptr;
#ifdef RA2_MODERN_BUILD
			rounding.Set_Worker_Modes(true);
			PathRoundingCheck::Active = nullptr;
			TEST_CHECK(rounding.WorkerSamples > 0 && rounding.Correct && std::fegetround() == FE_TOWARDZERO,
				"Raw worker searches use caller rounding and restore their prior rounding afterward");
#endif
			TEST_CHECK(MTRuntime::Worker_Count() == config.Dispatch, "Pool grew after path batch preparation");
			TEST_CHECK(std::any_of(batch.begin(), batch.end(), [](auto const & req) { return req.WorkerIndex > 0; }),
				"A worker outside the original count computed a path");
		} else {
			MTPathfinder::Execute_Parallel_Batch_For_Test(batch);
		}
		TEST_CHECK(invalid_ref.CellID == sentinel_before, "Batch search preserved global InvalidCell.CellID");
		for (std::size_t i = 0; i < batch.size(); ++i) {
			auto const & s = serial_reqs[i];
			auto const & p = batch[i];
			TEST_CHECK(s.Found == p.Found, "Batch Found flag matches serial");
			if (s.Found) {
				TEST_CHECK(s.ResultPath.Start == p.ResultPath.Start && s.ResultPath.Cost == p.ResultPath.Cost
					&& s.ResultPath.Length == p.ResultPath.Length && s.ResultPath.LastFixup == p.ResultPath.LastFixup
					&& s.ResultPath.LastOverlap == p.ResultPath.LastOverlap && s.ResultPath.Overlap == p.ResultPath.Overlap
					&& s.Moves == p.Moves && s.Heights == p.Heights, "Batch result matches all serial path data");
			}
		}
	}

	for (std::size_t i = 0; i < valid_cells.size(); ++i) {
		TEST_CHECK(!Map[valid_cells[i]].IsPredictedPath, "No CellClass::IsPredictedPath bit leaked onto live Map");
	}

	Logic.Set_Growth_Step(64);
	Logic.Clear();
	for (auto * unit : units) unit->Mark(MARK_UP);
	for (Cell const & cell : valid_cells) {
		Map[cell].Land = LAND_CLEAR;
		Map[cell].Passability = PASSABLE_LAND;
		Map.CellZones[Map.Get_Cell_Zone_Index(cell)].Passability = PASSABLE_LAND;
	}
	Map.Zone_Reset();
	for (int level = SUBZONE_COUNT - 1; level >= 0; --level) {
		Map.SubzoneTracking[level].Clear();
		Map.Reset_Subzone(level);
	}
	Search.Reset();
	Cell origin = CELL_NONE;
	for (Cell const & cell : valid_cells) {
		if (Map.In_Local_Radar(cell + Cell(16, 0), true) && Map.In_Local_Radar(cell + Cell(0, 10), true)
			&& Map.In_Local_Radar(cell + Cell(16, 10), true)) {
			origin = cell;
			break;
		}
	}
	TEST_CHECK(origin != CELL_NONE, "Clear playable group-move test area");
	Cell const common_goal = origin + Cell(13, 5);
#ifdef RA2_MODERN_BUILD
	{
		constexpr char corridors[][10] = {
			"#########", "###...###", "##..#.#.#", "##.###.##", "#.#####.#", "#.#####.#",
			"##..#.#.#", "####.#.##", "####.##.#", "####.####", "#########"
		};
		for (int y = 0; y < 11; ++y) {
			for (int x = 0; x < 9; ++x) Map[origin + Cell(x, y)].Land = corridors[y][x] == '#' ? LAND_ROCK : LAND_CLEAR;
		}
		Cell const start = origin + Cell(5, 1), goal = origin + Cell(4, 9);
		auto const tied = Serial_Test_Path(units[1], start, goal, AStarClass::AVOIDANCE_NONE);
		Map[origin + Cell(4, 1)].Land = LAND_ROCK;
		auto const east_only = Serial_Test_Path(units[1], start, goal, AStarClass::AVOIDANCE_NONE);
		TEST_CHECK(tied.Found && tied.Moves.front() == FACING_S && tied == east_only,
			"Equal open-node scores retain the complete eastern route when both corridors are open");
		for (int y = 0; y < 11; ++y) {
			for (int x = 0; x < 9; ++x) Map[origin + Cell(x, y)].Land = LAND_CLEAR;
		}
	}
	int const group_size = 7;
	TEST_CHECK(Test_Hunt_Path_Wave(units.back(), valid_cells), "Native Hunt mission and path wave parity");
	TEST_CHECK(Test_Long_Path_Dependencies(units, valid_cells), "Long-path cache coverage and deduplication");
	TEST_CHECK(Test_Adaptive_Wavefront(units, valid_cells), "Adaptive Logic lookahead and overlapping waves");
#else
	int const group_size = 8;
#endif
	DirType east;
	east.Raw = static_cast<int>(FACING_E) << 13;
#ifdef RA2_MODERN_BUILD
	auto * anchor = units.back();
	auto clear_lane = [&](int y_offset) {
		for (auto const & cell : valid_cells) {
			if (cell.Y == origin.Y + y_offset && Map.In_Local_Radar(cell - Cell(2, 2), true)
				&& Map.In_Local_Radar(cell + Cell(10, 2), true)) return cell;
		}
		return CELL_NONE;
	};
	Cell const anchor_cell = clear_lane(28);
	Cell const late_cell = clear_lane(16);
	TEST_CHECK(anchor_cell != CELL_NONE && late_cell != CELL_NONE, "Separate clear lanes exist for the demands");
	TEST_CHECK(Test_Moving_Chain_Wave(units, origin, anchor_cell), "Moving-chain outcome, mutation and wave parity");
	TEST_CHECK(Test_Pruned_Cell_Tiered_Dependencies(units, origin, anchor_cell), "Pruned-cell flank isolation and corridor invalidation");
	TEST_CHECK(Test_Restore_Lifted_Leader_Wavefront(origin), "RestoreLiftedLeaderScope nearby follower batch hits");
	TEST_CHECK(Test_Native_Unit_Fast_Path_And_Inline_Heap_Parity(units, valid_cells, origin), "Native UnitClass empty-cell fast path and inline heap parity");
	Cell const anchor_goal = anchor_cell + Cell(4, 0);
	anchor->PositionCoord = Coord(anchor_cell);
	anchor->IsInPlayfield = true;
	anchor->LastPathingCell = anchor_cell;
	anchor->PrimaryFacing.Set(east);
	anchor->CurrentMission = MISSION_MOVE;
	anchor->PathDelay = 0;
	Logic.Add(anchor);
#endif
	for (int i = 0; i < group_size; ++i) {
		auto * u = units[i];
		u->PositionCoord = Coord(i == 0 ? common_goal : origin + Cell(1, i + 1));
		u->IsInPlayfield = true;
		u->CurrentMission = MISSION_MOVE;
		u->PathDelay = 0;
		u->Speed = 0.5;
		u->PrimaryFacing.Set(east);
		std::fill(std::begin(u->Path), std::end(u->Path), FACING_NONE);
		u->Mark(MARK_DOWN);
		Cell const target = i == 0 ? origin + Cell(15, 5) : common_goal;
		u->NavCom = &Map[target];
		locos[i].DestCoord = Coord(target);
		Logic.Add(u);
	}

	int group_hits = 0;
	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, false, true);
		MTRuntime::Set_Force_Parallel_For_Test(workers == 1);
		MTPathfinder::Reset_Stats();
		units[0]->Path[0] = FACING_NONE;
#ifdef RA2_MODERN_BUILD
		anchor->NavCom = nullptr;
		locos.back().DestCoord = COORD_NONE;
#endif
		MTPathfinder::Precompute_Tick_Paths(Logic);
#ifdef RA2_MODERN_BUILD
		TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == 0, "Tick start dispatched no work");
		anchor->Assign_Destination(&Map[anchor_goal]);
		TestPath const expected = Serial_Test_Path(anchor, anchor_cell, anchor_goal, AStarClass::AVOIDANCE_NONE);
		PathRoundingCheck rounding;
		if (workers > 1) {
			PathRoundingCheck::Active = &rounding;
			rounding.Set_Worker_Modes(false);
			for (auto * unit : units) unit->BeforeSearch = PathRoundingCheck::Before_Search;
		}
		TEST_CHECK(expected.Found && anchor->Basic_Path(anchor_goal) && expected == anchor->CapturedPath,
			"First demand after a mid-tick destination assignment returns the exact serial path");
		if (workers > 1) {
			for (auto * unit : units) unit->BeforeSearch = nullptr;
			rounding.Set_Worker_Modes(true);
			PathRoundingCheck::Active = nullptr;
			TEST_CHECK(rounding.WorkerSamples > 0 && rounding.Correct && std::fegetround() == FE_TOWARDZERO,
				"Wavefront workers use caller rounding and restore their prior rounding afterward");
		}
		TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == group_size + 1 && MTPathfinder::Stat_Direct_Count() == 1
			&& MTPathfinder::Stat_Cache_Hit_Count() == 0 && MTPathfinder::Stat_Invalidated_Count() == 0,
			"The requesting item was returned directly and the upcoming group was batched");
		anchor->Mark(MARK_UP);
#else
		TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() >= group_size, "Group destinations scheduled");
#endif
		for (int i = 0; i < group_size; ++i) {
#ifdef RA2_MODERN_BUILD
			units[i]->Path[23] = static_cast<FacingType>((i + workers) % FACING_COUNT);
#endif
			TEST_CHECK(Check_Path_Query(units[i], locos[i].DestCoord.As_Cell(), 0, AStarClass::AVOIDANCE_NONE, true),
				"Group member consumed its serial-equivalent path");
			if (i == 0) {
				// Every later query reads this member because it occupies the shared destination.
				auto * leader = units[0];
				leader->LastPathingCell = origin + Cell(workers, 1);
				leader->Path[0] = FACING_E;
				leader->Path[1] = static_cast<FacingType>(workers % FACING_COUNT);
				leader->Speed += 0.25;
#ifndef RA2_MODERN_BUILD
				leader->NavCom = &Map[origin + Cell(workers, 2)];
				locos[0].Moving = !locos[0].Moving;
#endif
			}
		}
		group_hits += static_cast<int>(MTPathfinder::Stat_Cache_Hit_Count());
		TEST_CHECK(MTPathfinder::Stat_Invalidated_Count() == 0, "Group updates caused no cascading invalidations");
	}
	MTPathfinder::End_Tick();
#ifdef RA2_MODERN_BUILD
	Logic.Clear();
	auto * first = units[1];
	auto * late = units[group_size - 1];
	late->Mark(MARK_UP);
	late->PositionCoord = Coord(late_cell);
	late->Mark(MARK_DOWN);
	DriveLocomotionClass drive;
	drive.Link_To_Object(first);
	auto & first_loco = *reinterpret_cast<ILocomotion **>(&first->Locomotion);
	first_loco = &drive;
	Logic.Add(anchor);
	Logic.Add(first);
	Logic.Add(late);
	Cell const first_goal = first->Get_Cell() + Cell(8, 0);
	Cell const late_goal = late->Get_Cell() + Cell(8, 0);
	CellClass & obstacle = Map[Adjacent_Cell(first->Get_Cell(), FACING_E)];
	for (int workers : {1, 4, 8}) {
		MTRuntime::Configure(workers, false, true);
		MTRuntime::Set_Force_Parallel_For_Test(workers == 1);
		first->Assign_Destination(&Map[first_goal]);
		first->Path[0] = FACING_NONE;
		late->NavCom = nullptr;
		locos[group_size - 1].DestCoord = COORD_NONE;
		late->Path[0] = FACING_NONE;
		MTPathfinder::Reset_Stats();
		MTPathfinder::Precompute_Tick_Paths(Logic);
		first->PathDelay = 3;
		TEST_CHECK(anchor->Basic_Path(anchor_goal) && MTPathfinder::Stat_Precomputed_Count() == 0,
			"An active Drive path delay leaves the only pending demand serial");
		anchor->Mark(MARK_UP);
		late->Assign_Destination(&Map[anchor_cell]);
		TEST_CHECK(anchor->Basic_Path(anchor_goal) && MTPathfinder::Stat_Precomputed_Count() == 0,
			"A route ending on the lifted caller is deferred");
		anchor->Mark(MARK_UP);
		late->NavCom = nullptr;
		locos[group_size - 1].DestCoord = COORD_NONE;
		first->PathDelay = 0;
		TEST_CHECK(anchor->Basic_Path(anchor_goal), "First wavefront found its requesting path");
		anchor->Mark(MARK_UP);
		TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == 2 && MTPathfinder::Stat_Direct_Count() == 1,
			"Only the already eligible future request was dispatched");
		late->Assign_Destination(&Map[late_goal]);
		obstacle.Land = LAND_ROCK;
		first->Mark(MARK_UP);
		TestPath const detour = Serial_Test_Path(first, first->Get_Cell(), first_goal, AStarClass::AVOIDANCE_NONE);
		first->Mark(MARK_DOWN);
		TEST_CHECK(detour.Found && first->Basic_Path(first_goal) && first->CapturedPath == detour,
			"Invalidated demand gets the updated detour through FootClass::Find_Path");
		TEST_CHECK(MTPathfinder::Stat_Invalidated_Count() == 1 && MTPathfinder::Stat_Direct_Count() == 2
			&& MTPathfinder::Stat_Precomputed_Count() == 4, "Invalidation opened a second two-item wavefront");
		late->Mark(MARK_UP);
		TestPath const expected = Serial_Test_Path(late, late->Get_Cell(), late_goal, AStarClass::AVOIDANCE_NONE);
		late->Mark(MARK_DOWN);
		TEST_CHECK(expected.Found && late->Basic_Path(late_goal) && late->CapturedPath == expected
			&& MTPathfinder::Stat_Cache_Hit_Count() == 1, "The newly eligible requester consumes the refill");
		obstacle.Land = LAND_CLEAR;
		MTPathfinder::End_Tick();
	}
	Logic[1] = late;
	Logic[2] = first;
	late->Path[0] = first->Path[0] = FACING_NONE;
	MTPathfinder::Reset_Stats();
	MTPathfinder::Precompute_Tick_Paths(Logic);
	TEST_CHECK(anchor->Basic_Path(anchor_goal) && MTPathfinder::Stat_Precomputed_Count() == 3,
		"The unchanged first index batches both requesters in the reordered suffix");
	anchor->Mark(MARK_UP);
	TEST_CHECK(Check_Path_Query(late, late_goal, 0, AStarClass::AVOIDANCE_NONE, true)
		&& Check_Path_Query(first, first_goal, 0, AStarClass::AVOIDANCE_NONE, true),
		"Reindexed requests consume their own serial-equivalent paths");
	MTPathfinder::End_Tick();

	Logic.Delete_Index(2);
	MTPathfinder::Reset_Stats();
	MTPathfinder::Precompute_Tick_Paths(Logic);
	Logic.Delete_Index(0);
	Logic.Add(first);
	late->Mark(MARK_UP);
	TestPath const live = Serial_Test_Path(late, late_cell, late_goal, AStarClass::AVOIDANCE_NONE);
	late->Mark(MARK_DOWN);
	TEST_CHECK(live.Found && late->Basic_Path(late_goal) && late->CapturedPath == live
		&& MTPathfinder::Stat_Precomputed_Count() == 0, "A request shifted mid-tick safely takes the serial path");
	MTPathfinder::Precompute_Tick_Paths(Logic);
	TEST_CHECK(late->Basic_Path(late_goal) && late->CapturedPath == live && MTPathfinder::Stat_Direct_Count() == 1
		&& Check_Path_Query(first, first_goal, 0, AStarClass::AVOIDANCE_NONE, true),
		"The next index admits the shifted requester and newly appended follower");
	MTPathfinder::End_Tick();
	first_loco = &locos[1];
#endif
	MTRuntime::Configure(4, false, true);
	MTRuntime::Set_Force_Parallel_For_Test(true);
	for (int i = 0; i < group_size; ++i) units[i]->Mark(MARK_UP);
	Logic.Clear();

	SyntheticPathUnit * probe = units[0];
	SyntheticPathUnit * blocker = units[1];
	Cell const start = origin + Cell(2, 5);
	Cell const next = Adjacent_Cell(start, FACING_E);
	Cell const goal = origin + Cell(14, 5);
	probe->PositionCoord = Coord(start);
	probe->LastPathingCell = start;
	probe->Path[0] = FACING_NONE;
	probe->Path[1] = FACING_NONE;
	probe->NavCom = &Map[goal];
	locos[0].DestCoord = Coord(goal);
	probe->Mark(MARK_DOWN);
#ifdef RA2_MODERN_BUILD
	Logic.Add(anchor);
#endif
	Logic.Add(probe);
	blocker->PositionCoord = Coord(next);
	blocker->LastPathingCell = next;
	blocker->NavCom = nullptr;
	blocker->Speed = 0.0;
	blocker->Path[0] = FACING_NONE;
	blocker->PrimaryFacing.Set(east);
	locos[0].Moving = false;
	MTPathfinder::Reset_Stats();

#ifdef RA2_MODERN_BUILD
	auto predict = [&]() {
		MTPathfinder::Precompute_Tick_Paths(Logic);
		FacingType moves[2000];
		PathStruct * path = nullptr;
		MTPathfinder::Try_Wavefront_Path(anchor, anchor_cell, anchor_goal, moves, ARRAY_SIZE(moves), 0,
			AStarClass::AVOIDANCE_NONE, path);
	};
#else
	auto predict = [&]() { MTPathfinder::Precompute_Tick_Paths(Logic); };
#endif
	auto query = [&](bool hit) {
		return Check_Path_Query(probe, goal, 0, AStarClass::AVOIDANCE_NONE, hit);
	};
	auto enter = [&]() { return probe->Can_Enter_Cell(&Map[next], FACING_E, probe->Get_Cell_Height(), nullptr, true); };

	{
		DriveLocomotionClass drive;
		ShipLocomotionClass ship;
		ILocomotion * tracked[] = {&drive, &ship};
		auto & blocker_loco = *reinterpret_cast<ILocomotion **>(&blocker->Locomotion);
		blocker->NavCom = &Map[goal];
		blocker->Path[0] = FACING_N;
		blocker->IsOccupyingCell = false;
		Map[next].OccupierPtr = blocker;
		for (auto * loco : tracked) {
			TEST_CHECK(loco->Get_Track_Number() == -1 && !loco->Will_Jump_Tracks(),
				"An unstarted Drive or Ship has no track to jump");
			loco->Link_To_Object(blocker);
			blocker_loco = loco;
			AStarMTContext ctx;
			MTPathDependencies inputs;
			ctx.Begin_Search(probe, &inputs);
			ctx.Record_Cell(&Map[next]);
			TEST_CHECK(inputs.Objects.size() == 1 && inputs.Objects[0].Snapshot.IsMoving
				&& !inputs.Objects[0].Snapshot.MovingBlock && enter() == MOVE_OK,
				"Pending NavCom on a Drive or Ship at track -1 matches live non-blocking entry");
			predict();
			TEST_CHECK(query(true), "Unstarted Drive or Ship blocker matches serial A*");
		}
		Map[next].OccupierPtr = nullptr;
		blocker_loco = &locos[1];
		blocker->IsOccupyingCell = true;
		blocker->Path[0] = FACING_NONE;
		blocker->NavCom = nullptr;
	}

	{
		UnknownLocomotion custom;
		auto & mover_loco = *reinterpret_cast<ILocomotion **>(&probe->Locomotion);
		auto & blocker_loco = *reinterpret_cast<ILocomotion **>(&blocker->Locomotion);
#ifdef RA2_MODERN_BUILD
		{
			alignas(HouseTypeClass) unsigned char house_type_bytes[sizeof(HouseTypeClass)]{};
			auto * saved_type = dummy_house->Class;
			dummy_house->Class = new (house_type_bytes) HouseTypeClass(NoInitClass{});
			dummy_house->Class->SpeedUnitsMult = 1.0f;
			double const saved_bias = probe->SpeedBias;
			probe->SpeedBias = 128.0;
			DriveLocomotionClass drive;
			drive.Link_To_Object(probe);
			mover_loco = &drive;
			drive.Force_Track(FACING_E * FACING_COUNT + FACING_E, Coord(start));
			drive.Move_To(Coord(goal));
			probe->NavCom = blocker;
			blocker_loco = &locos[1];
			auto const before = MTPathfinder::Stat_Precomputed_Count();
			predict();
			TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == before + 2,
				"A finishing drive track predicts a path when its mobile target has a known locomotor");
			custom.LinkedFoot = blocker;
			blocker_loco = &custom;
			predict();
			TEST_CHECK(custom.CallerCalls == 0 && custom.WorkerCalls == 0 && MTPathfinder::Stat_Precomputed_Count() == before + 2,
				"A finishing drive track defers its custom mobile target until the mover's turn");
			blocker_loco = &locos[1];
			mover_loco = &locos[0];
			probe->NavCom = &Map[goal];
			probe->SpeedBias = saved_bias;
			dummy_house->Class = saved_type;
		}
#endif
		auto fallback = [&]() {
			probe->Path[0] = FACING_NONE;
			custom.CallerCalls = 0;
			auto const hits = MTPathfinder::Stat_Cache_Hit_Count();
			predict();
			TEST_CHECK(custom.CallerCalls == 0 && custom.WorkerCalls == 0, "Prediction did not call custom movement code");
			TEST_CHECK(probe->Basic_Path(goal, 0, AStarClass::AVOIDANCE_NONE), "Custom locomotion query found a serial path");
			TEST_CHECK(custom.CallerCalls > 0 && custom.WorkerCalls == 0 && MTPathfinder::Stat_Cache_Hit_Count() == hits,
				"Custom locomotion falls back before any worker movement call");
			probe->Mark(MARK_UP);
			TestPath const expected = Serial_Test_Path(probe, start, goal, AStarClass::AVOIDANCE_NONE);
			probe->Mark(MARK_DOWN);
			TEST_CHECK(expected == probe->CapturedPath, "Production fallback equals fresh serial A*");
			return true;
		};
		custom.LinkedFoot = probe;
		custom.DestCoord = Coord(goal);
		mover_loco = &custom;
		TEST_CHECK(fallback(), "Unknown requester excluded from speculation");
		mover_loco = &locos[0];

		blocker->Mark(MARK_DOWN);
		custom.LinkedFoot = blocker;
		blocker_loco = &custom;
		TEST_CHECK(fallback(), "Unknown blocker outside the logic list aborted speculation");
		probe->Mark(MARK_UP);
		probe->Path[0] = FACING_NONE;
		probe->Next = blocker;
		CellClass & duplicate = Map[Adjacent_Cell(next, FACING_E)];
		auto * saved = duplicate.OccupierPtr;
		Map[next].OccupierPtr = probe;
		duplicate.OccupierPtr = probe;
		custom.CallerCalls = 0;
		auto const before_duplicate = MTPathfinder::Stat_Precomputed_Count();
		predict();
		FacingType moves[2000];
		PathStruct * cached = nullptr;
#ifdef RA2_MODERN_BUILD
		TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == before_duplicate + 2
			&& !MTPathfinder::Try_Consume_Cached_Path(probe, start, goal, moves, ARRAY_SIZE(moves), 0,
				AStarClass::AVOIDANCE_NONE, cached), "An off-origin duplicate requester aborted its scheduled search");
#else
		TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == before_duplicate + 1
			&& !MTPathfinder::Try_Consume_Cached_Path(probe, start, goal, moves, ARRAY_SIZE(moves), 0,
				AStarClass::AVOIDANCE_NONE, cached), "An off-origin duplicate requester aborted its scheduled search");
#endif
		TEST_CHECK(custom.WorkerCalls == 0 && custom.CallerCalls == 0, "The custom blocker behind the duplicate was never queried");
		duplicate.OccupierPtr = saved;
		Map[next].OccupierPtr = blocker;
		probe->Next = nullptr;
		probe->Mark(MARK_DOWN);
		blocker_loco = &locos[1];
		probe->Path[0] = FACING_NONE;
		predict();
		blocker_loco = &custom;
		TEST_CHECK(query(false), "A blocker's mid-tick switch to custom locomotion invalidated the cached result");

		blocker->Mark(MARK_UP);
		blocker->PositionCoord = Coord(next + Cell(1, 1));
		blocker->Mark(MARK_DOWN);
		probe->Mark(MARK_UP);
		TestPath const expected = Serial_Test_Path(probe, start, goal, AStarClass::AVOIDANCE_HARD);
		custom.CallerCalls = 0;
		std::vector<MTPathfinder::RawBatchRequest> batch(8);
		for (auto & req : batch) {
			req.Foot = probe;
			req.From = start;
			req.To = goal;
			req.MZone = MZONE_NONE;
			req.Avoidance = AStarClass::AVOIDANCE_HARD;
		}
		bool completed_in_worker = true;
		MTRuntime::Parallel_For(1, 1, [&](int, int, int) {
			completed_in_worker = MTPathfinder::Execute_Parallel_Batch_For_Test(batch);
		});
		TEST_CHECK(!completed_in_worker && custom.WorkerCalls == 0, "Worker caller defers raw serial replay");
		TEST_CHECK(MTPathfinder::Execute_Parallel_Batch_For_Test(batch), "Caller completed the deferred raw batch");
		for (auto const & req : batch) {
			TEST_CHECK(TestPath(req.Found ? &req.ResultPath : nullptr) == expected, "Raw batch fallback matches serial A*");
		}
		TEST_CHECK(custom.CallerCalls > 0 && custom.WorkerCalls == 0, "Raw hard-avoidance blocker scan stayed on the caller");

		// The requesters are outside each other's collision scans. A moving-here probe can only select itself.
		blocker->Mark(MARK_UP);
		blocker->PositionCoord = Coord(start + Cell(0, 4));
		blocker->Mark(MARK_DOWN);
		probe->Mark(MARK_DOWN);
		std::atomic<int> self_probes{0};
		std::vector<TestPath> picked_up;
		batch.resize(2);
		for (int i = 0; i < 2; ++i) {
			auto & req = batch[i];
			req.Foot = i == 0 ? probe : blocker;
			req.From = req.Foot->Get_Cell();
			req.To = req.From + Cell(8, 0);
			StubLocomotion & loco = i == 0 ? locos[0] : static_cast<StubLocomotion &>(custom);
			Cell const ahead = Adjacent_Cell(req.From, FACING_E);
			loco.HeadCoord = Coord(ahead, Map[ahead].Height * LEVEL_LEPTON_H);
			loco.Moving = true;
			loco.MovingHereQueries = &self_probes;
			self_probes = 0;
			TEST_CHECK(Serial_Test_Path(req.Foot, req.From, req.To, req.Avoidance).Found && self_probes > 0,
				"Linked serial control checks whether its own requester is the moving blocker");
			req.Foot->Mark(MARK_UP);
			picked_up.push_back(Serial_Test_Path(req.Foot, req.From, req.To, req.Avoidance));
			req.Foot->Mark(MARK_DOWN);
		}
		self_probes = 0;
		custom.CallerCalls = 0;
		TEST_CHECK(MTPathfinder::Execute_Parallel_Batch_For_Test(batch), "Mixed locomotor batch completed");
		for (int i = 0; i < 2; ++i) {
			auto const & req = batch[i];
			TEST_CHECK(req.Found && TestPath(&req.ResultPath) == picked_up[i],
				"Known and custom hard-avoidance requests both match requester-excluded serial A*");
		}
		TEST_CHECK(self_probes == 0 && custom.CallerCalls > 0 && custom.WorkerCalls == 0,
			"Mixed-batch replay keeps each requester out of its own collision scan");
		locos[0].HeadCoord = COORD_NONE;
		locos[0].Moving = false;
		locos[0].MovingHereQueries = nullptr;
		custom.MovingHereQueries = nullptr;
		blocker->Mark(MARK_UP);
		blocker_loco = &locos[1];
		blocker->PositionCoord = Coord(next);
		std::fill(std::begin(probe->Path), std::end(probe->Path), FACING_NONE);
		probe->Mark(MARK_DOWN);
		MTPathfinder::End_Tick();
	}

	probe->Path[0] = FACING_E;
	TEST_CHECK(enter() == MOVE_OK, "Lookahead next cell is open");
	predict();
	probe->Path[0] = FACING_NONE;
	TEST_CHECK(query(true), "Single remaining step predicts ordinary lookahead");

	utype->IsTrain = true;
	probe->Path[0] = FACING_E;
	predict();
	TEST_CHECK(Check_Path_Query(probe, goal, 1, AStarClass::AVOIDANCE_NONE, true),
		"Train lookahead preserves its first step and searches from the next cell");
	{
		Cell const rear = Adjacent_Cell(next, FACING_SW);
		auto & slot = Map.Array[rear.X + rear.Y * MAP_CELL_W];
		auto * saved = slot;
		TEST_CHECK(saved != nullptr, "Train rear slot exists before the sparse-edge case");
		auto const scheduled = MTPathfinder::Stat_Precomputed_Count();
		slot = nullptr;
		predict();
		std::vector<MTPathfinder::RawBatchRequest> edge_batch(2);
		edge_batch[0].From = next;
		edge_batch[0].To = goal;
		edge_batch[0].Foot = probe;
		edge_batch[0].MZone = MZONE_NONE;
		edge_batch[0].Avoidance = AStarClass::AVOIDANCE_NONE;
		edge_batch[1] = edge_batch[0];
		MTPathfinder::Execute_Parallel_Batch_For_Test(edge_batch);
		TEST_CHECK(!edge_batch[0].Found && !edge_batch[1].Found, "Raw train queries skip missing rear slots before A*");
		edge_batch[1].Foot = nullptr;
		MTPathfinder::Execute_Parallel_Batch_For_Test(edge_batch);
		TEST_CHECK(!edge_batch[0].Found && edge_batch[0].WorkerIndex == -1, "Raw serial replay also skips the edge train");
		slot = saved;
		TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == scheduled,
			"Train lookahead skips an adjusted source with an absent rear neighbor");
	}
	utype->IsTrain = false;
	probe->Path[0] = FACING_NONE;

	locos[0].Moving = true;
	locos[0].HeadCoord = Coord(start);
	probe->PositionCoord = locos[0].HeadCoord - Coord(8, 0, 0);
	TEST_CHECK(probe->Get_Cell() == start, "Final interpolated position remains within the completion cell");
	predict();
	probe->PositionCoord = locos[0].HeadCoord;
	locos[0].HeadCoord = COORD_NONE;
	locos[0].Moving = false;
	TEST_CHECK(query(true), "Final motion to cell center preserves exact query");

	blocker->Mark(MARK_DOWN);
	probe->Path[0] = FACING_E;
	TEST_CHECK(enter() == MOVE_TEMP, "Stationary allied blocker produces MOVE_TEMP");
	predict();
	probe->Path[0] = FACING_NONE;
	TEST_CHECK(query(true), "MOVE_TEMP clear-and-retry consumes predicted ordinary search");
	blocker->Mark(MARK_UP);

	Map[next].Land = LAND_ROCK;
	probe->Path[0] = FACING_E;
	TEST_CHECK(enter() == MOVE_NO, "Impassable terrain produces MOVE_NO");
	predict();
	probe->Path[0] = FACING_NONE;
	TEST_CHECK(query(true), "MOVE_NO clear-and-retry consumes predicted ordinary search");
	Map[next].Land = LAND_CLEAR;

	alignas(BuildingTypeClass) unsigned char type_bytes[sizeof(BuildingTypeClass)]{};
	auto * btype = new (type_bytes) BuildingTypeClass(NoInitClass{});
	alignas(BuildingClass) unsigned char building_bytes[sizeof(BuildingClass)]{};
	auto * building = new (building_bytes) BuildingClass(NoInitClass{});
	building->AbstractFlags = 3;
	building->House = dummy_house;
	building->Class = btype;
	building->IsActive = true;
	building->PositionCoord = Coord(goal);
	btype->UnitAbsorb = true;
	Map[goal].OccupierPtr = building;
	probe->NavCom = building;
	probe->CurrentMission = MISSION_ENTER;
	locos[0].DestCoord = COORD_NONE;
	Cell const entry = building->Destination_Coord(probe).As_Cell();
	TEST_CHECK(entry == goal && probe->Can_Enter_Cell(&Map[entry]) == MOVE_OK, "Unit can enter target building");
	predict();
	locos[0].DestCoord = Coord(entry);
	TEST_CHECK(query(true), "Building-entry mission with pending locomotor destination consumes predicted path");

	alignas(InfantryTypeClass) unsigned char infantry_type_bytes[sizeof(InfantryTypeClass)]{};
	auto * itype = new (infantry_type_bytes) InfantryTypeClass(NoInitClass{});
	itype->IsEngineer = true;
	itype->MZone = MZONE_INFANTRY;
	itype->Speed = SPEED_FOOT;
	alignas(InfantryClass) unsigned char engineer_bytes[sizeof(InfantryClass)]{};
	auto * engineer = new (engineer_bytes) InfantryClass(NoInitClass{});
	StubLocomotion walking;
	walking.LinkedFoot = engineer;
	walking.DestCoord = COORD_NONE;
	*reinterpret_cast<ILocomotion **>(&engineer->Locomotion) = &walking;
	engineer->Class = itype;
	engineer->House = dummy_house;
	engineer->AbstractFlags = 7;
	engineer->IsActive = true;
	engineer->IsInPlayfield = true;
	engineer->CurrentTube = -1;
	engineer->NavCom = building;
	engineer->CurrentMission = MISSION_CAPTURE;
	engineer->Path[0] = FACING_NONE;
	engineer->PathDelay = 0;
	engineer->PositionCoord = Coord(start);
	probe->Mark(MARK_UP);
	Map[start].OccupierPtr = engineer;
	Map[start].Flag.Occupy.Center = true;
	Logic.Clear();
#ifdef RA2_MODERN_BUILD
	Logic.Add(anchor);
#endif
	Logic.Add(engineer);
	TEST_CHECK(engineer->Can_Enter_Cell(&Map[goal]) == MOVE_OK, "Engineer can enter the capture target");
	predict();
	walking.DestCoord = Coord(goal);
	Map[start].Occupy_Up(engineer);
	TEST_CHECK(Check_Path_Query(engineer, goal, 0, AStarClass::AVOIDANCE_NONE, true, 2000, false),
		"Engineer capture entry matches serial infantry A*");
	Map[start].OccupierPtr = engineer;
	predict();
	building->BeingWarpedOut = true;
	TEST_CHECK(engineer->Can_Enter_Cell(&Map[goal]) == MOVE_NO, "Warping target closes the engineer entrance");
	Map[start].Occupy_Up(engineer);
	TEST_CHECK(Check_Path_Query(engineer, goal, 0, AStarClass::AVOIDANCE_NONE, false, 2000, false),
		"Mid-tick capture target warp invalidates the engineer path");
	building->BeingWarpedOut = false;

	alignas(AircraftClass) unsigned char aircraft_bytes[sizeof(AircraftClass)]{};
	auto * aircraft = new (aircraft_bytes) AircraftClass(NoInitClass{});
	alignas(AircraftTypeClass) unsigned char aircraft_type_bytes[sizeof(AircraftTypeClass)]{};
	aircraft->Class = new (aircraft_type_bytes) AircraftTypeClass(NoInitClass{});
	StubLocomotion flying;
	flying.LinkedFoot = aircraft;
	*reinterpret_cast<ILocomotion **>(&aircraft->Locomotion) = &flying;
	aircraft->AbstractFlags = 7;
	aircraft->House = dummy_house;
	aircraft->IsDown = true;
	aircraft->PositionCoord = Coord(goal, Map.Get_Height_GL(Coord(goal)));
	Map[goal].OccupierPtr = aircraft;
	engineer->CurrentMission = MISSION_MOVE;
	engineer->NavCom = aircraft;
	itype->IsEngineer = false;
	itype->IsVehicleThief = true;
	TEST_CHECK(aircraft->IsStrange() && engineer->Can_Enter_Cell(&Map[goal]) == MOVE_OK,
		"Vehicle thief can enter a landed aircraft's cell");
	TestPath const landed = Serial_Test_Path(engineer, start, goal, AStarClass::AVOIDANCE_NONE);
	Map[start].OccupierPtr = engineer;
	predict();
	aircraft->PositionCoord = aircraft->PositionCoord + Coord(0, 0, 2 * LEVEL_LEPTON_H);
	TEST_CHECK(aircraft->In_Which_Layer() == LAYER_GROUND && !aircraft->IsStrange()
		&& engineer->Can_Enter_Cell(&Map[goal]) == MOVE_NO, "Height alone closes the vehicle thief's aircraft target");
	Map[start].Occupy_Up(engineer);
	TEST_CHECK(landed.Found && !(landed == Serial_Test_Path(engineer, start, goal, AStarClass::AVOIDANCE_NONE)),
		"Ground-layer aircraft height changes the serial path");
	TEST_CHECK(Check_Path_Query(engineer, goal, 0, AStarClass::AVOIDANCE_NONE, false, 2000, false),
		"Rising aircraft invalidates the cached vehicle thief path");
	*reinterpret_cast<ILocomotion **>(&aircraft->Locomotion) = nullptr;
	Map[start].Flag.Occupy.Center = false;
	*reinterpret_cast<ILocomotion **>(&engineer->Locomotion) = nullptr;
	probe->Mark(MARK_DOWN);
	Logic.Clear();
#ifdef RA2_MODERN_BUILD
	Logic.Add(anchor);
#endif
	Logic.Add(probe);
	Map[goal].OccupierPtr = nullptr;

	Tactical tactical;
	probe->CurrentMission = MISSION_MOVE;
	probe->NavCom = &Map[goal];
	blocker->PositionCoord = Coord(goal);
	blocker->Mark(MARK_DOWN);
	TEST_CHECK(probe->Can_Enter_Cell(&Map[goal]) == MOVE_TEMP, "Group member occupies distant destination");
	{
		Cell const hole = goal + Cell(-1, -1);
		auto & slot = Map.Array[hole.X + hole.Y * MAP_CELL_W];
		auto * saved = slot;
		TEST_CHECK(saved != nullptr, "Nearby search fixture starts with an allocated candidate");
		Cell const sentinel_before = InvalidCell.CellID;
		Cell const marker(-21, -23);
		slot = nullptr;
		InvalidCell.CellID = marker;
		bool burrow;
		MTPathfinder::Nearby_Path_Destination(probe, goal, burrow);
		TEST_CHECK(InvalidCell.CellID != marker, "Live nearby search actually reads a missing candidate");
		InvalidCell.CellID = marker;
		predict();
		TEST_CHECK(InvalidCell.CellID == marker, "Speculative nearby search preserves the global invalid cell");
		slot = saved;
		InvalidCell.CellID = sentinel_before;
	}
	predict();
	auto const group_hits_before = MTPathfinder::Stat_Cache_Hit_Count();
	TEST_CHECK(probe->Basic_Path(goal, 0, AStarClass::AVOIDANCE_NONE), "Basic_Path resolved occupied group goal");
	TEST_CHECK(MTPathfinder::Stat_Cache_Hit_Count() == group_hits_before + 1, "Retargeted Basic_Path consumed cache");
	Cell const redirected = locos[0].DestCoord.As_Cell();
	TEST_CHECK(redirected != goal && probe->NavCom == &Map[redirected], "Live retarget selected a nearby cell");
	probe->Mark(MARK_UP);
	FacingType serial_moves[2000];
	TestPath const redirected_serial(Search.Find_Path(start, redirected, probe, serial_moves, -1, MZONE_NONE, AStarClass::AVOIDANCE_NONE));
	TEST_CHECK(redirected_serial.Found && redirected_serial == probe->CapturedPath, "Retargeted path matches live serial search");
	probe->Mark(MARK_DOWN);
	blocker->Mark(MARK_UP);
	probe->NavCom = &Map[goal];
	locos[0].DestCoord = Coord(goal);
	probe->Path[0] = FACING_NONE;
	probe->Path[1] = FACING_NONE;

	// Mutate one queried input per tick. A miss must also recompute the live serial answer.
	auto const before_shared = MTPathfinder::Stat_Precomputed_Count();
	probe->Next = blocker;
	predict();
	TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == before_shared, "Requester sharing its origin is excluded");
	probe->Next = nullptr;
	Map[start].OccupierPtr = nullptr;
	Map[start].BridgeOccupierPtr = probe;
	predict();
	TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == before_shared, "Requester on the bridge layer is excluded");
	Map[start].BridgeOccupierPtr = nullptr;
	probe->Mark(MARK_DOWN);
	predict();
	TEST_CHECK(Check_Path_Query(probe, goal, 0, AStarClass::AVOIDANCE_NONE, false, 2000, false),
		"Consuming before pickup rejects the linked requester");
	predict();
	Map[next].OccupierPtr = probe;
	TEST_CHECK(query(false), "A requester appearing on another searched cell must invalidate");
	Map[next].OccupierPtr = nullptr;
	predict();
	TEST_CHECK(Check_Path_Query(probe, goal, 0, AStarClass::AVOIDANCE_NONE, false, 4),
		"Shorter serial move capacity must reject a full-buffer prediction");
	predict();
	Map[start].BridgeFlag.Occupy.Vehicle = true;
	TEST_CHECK(query(false), "Picking up the ground mover must preserve the bridge-layer vehicle reservation");
	Map[start].BridgeFlag.Occupy.Vehicle = false;
#ifdef RA2_MODERN_BUILD

	{
		auto & host = RA2ExtHost::Game();
		bool const was_extended = host.Extended_Houses_Enabled();
		host.Set_Extended_Houses(true);
		for (int const other : {32, 127}) {
			auto const owner = probe->House->HeapID;
			bool const was_allied = host.Is_Ally(owner, other);
			auto const low = probe->House->Get_Ally_Flags();
			predict();
			host.Set_Ally(owner, other, !was_allied);
			TEST_CHECK(host.Is_Ally(owner, other) != was_allied && probe->House->Get_Ally_Flags() == low,
				"Only the extended alliance bit changes");
			TEST_CHECK(query(false), "Changing an extended alliance invalidates the pending route");
			predict();
			TEST_CHECK(query(true), "The route stays cached while extended alliances are unchanged");
			host.Set_Ally(owner, other, was_allied);
		}
		host.Set_Extended_Houses(was_extended);
	}
#endif

	predict();
	Map[next].Land = LAND_ROCK;
	TEST_CHECK(query(false), "A queried terrain change must invalidate");
	Map[next].Land = LAND_CLEAR;
	predict();
	Map[next].Flag.Occupy.Vehicle = true;
	TEST_CHECK(query(false), "A changed occupancy flag must invalidate");
	Map[next].Flag.Occupy.Vehicle = false;

	alignas(TerrainClass) unsigned char tree_bytes[sizeof(TerrainClass)]{};
	auto * tree = new (tree_bytes) TerrainClass(NoInitClass{});
	alignas(TerrainTypeClass) unsigned char tree_type_bytes[sizeof(TerrainTypeClass)]{};
	tree->Class = new (tree_type_bytes) TerrainTypeClass(NoInitClass{});
	tree->AbstractFlags = 2;
	tree->PositionCoord = Coord(goal);
	Map[goal].OccupierPtr = tree;
	alignas(WeaponTypeClass) unsigned char weapon_bytes[sizeof(WeaponTypeClass)]{};
	auto * secondary = new (weapon_bytes) WeaponTypeClass(NoInitClass{});
	alignas(WarheadTypeClass) unsigned char warhead_bytes[sizeof(WarheadTypeClass)]{};
	auto * warhead = new (warhead_bytes) WarheadTypeClass(NoInitClass{});
	warhead->IsWoodDestroyer = true;
	secondary->WarheadPtr = warhead;
	utype->Weapons[1].Weapon = secondary;
	utype->DeployFire = true;
	utype->DeployFireWeapon = 1;
	utype->IsTrain = true;
	TEST_CHECK(probe->PrimaryWeapon == nullptr && probe->Can_Enter_Cell(&Map[goal]) == MOVE_NO,
		"Train with no primary weapon cannot enter the tree before selecting the secondary");
	probe->Mark(MARK_UP);
	TestPath const unarmed = Serial_Test_Path(probe, start, goal, AStarClass::AVOIDANCE_NONE);
	probe->Mark(MARK_DOWN);
	predict();
	probe->Deployed = true;
	TEST_CHECK(probe->What_Weapon_Should_I_Use(tree) == 1 && probe->Can_Enter_Cell(&Map[goal]) == MOVE_DESTROYABLE,
		"Train with an empty slot zero uses its deployed secondary to destroy wood");
	probe->Mark(MARK_UP);
	TestPath const armed = Serial_Test_Path(probe, start, goal, AStarClass::AVOIDANCE_NONE);
	probe->Mark(MARK_DOWN);
	TEST_CHECK(armed.Found && !(armed == unarmed), "Changing the selected train weapon changes the serial path");
	TEST_CHECK(query(false), "Selected train terrain weapon invalidates a stale cached path");
	probe->Deployed = false;
	utype->IsTrain = false;
	utype->DeployFire = false;
	utype->Weapons[1].Weapon = nullptr;
	Map[goal].OccupierPtr = nullptr;

	predict();
	auto & zone_id = Map.CellZones[Map.Get_Cell_Zone_Index(goal)].ZoneID;
	auto const previous_goal_zone = zone_id;
	TEST_CHECK(previous_goal_zone != 0 && Map.Zones[MZONE_NORMAL][previous_goal_zone] != Map.Zones[MZONE_NORMAL][0],
		"Moving goal to the outside zone separates source and destination");
	zone_id = 0;
	TEST_CHECK(query(false), "Cached reachable result must fall back for a now-disconnected goal");
	probe->Mark(MARK_UP);
	TEST_CHECK(Search.Find_Path(start, goal, probe, serial_moves, -1, MZONE_NONE, AStarClass::AVOIDANCE_NONE) == nullptr,
		"Serial A* now returns no path across the zone boundary");
	probe->Mark(MARK_DOWN);
	zone_id = previous_goal_zone;

	blocker->PositionCoord = Coord(next);
	blocker->Mark(MARK_DOWN);
	blocker->NavCom = nullptr;
	predict();
	blocker->NavCom = &Map[goal];
	TEST_CHECK(query(false), "Stationary ally acquiring a destination must invalidate");

	blocker->Path[0] = FACING_N;
	predict();
	blocker->Path[0] = FACING_S;
	TEST_CHECK(query(false), "A traversed blocker redirecting to another empty cell invalidates the old chain");
	SyntheticPathUnit * other = units[2];
	other->PositionCoord = Coord(Adjacent_Cell(next, FACING_E));
	other->Speed = 0.0;
	other->NavCom = &Map[goal];
	other->Path[0] = FACING_W;
	other->Mark(MARK_DOWN);
	predict();
	blocker->Path[0] = FACING_E;
	TEST_CHECK(query(false), "Closing a two-unit movement cycle invalidates a previously clear chain");
	other->Mark(MARK_UP);

	probe->Path[0] = FACING_E;
	probe->IsToPathAroundBlockage = true;
	probe->BlockagePathDelay = 0;
	blocker->LastPathingCell = next;
	blocker->Path[0] = FACING_E;
	blocker->Path[1] = FACING_E;
	blocker->Path[2] = FACING_NONE;
	TEST_CHECK(enter() == MOVE_MOVING_BLOCK, "Collision-avoidance retry sees moving ally");
	predict();
	probe->Path[0] = FACING_NONE;
	blocker->Path[1] = FACING_S;
	TEST_CHECK(Check_Path_Query(probe, goal, 0, AStarClass::AVOIDANCE_HARD, false),
		"Hard avoidance invalidates a changed blocker lookahead path");
	{
		Cell const entrance = start + Cell(8, 9);
		TEST_CHECK(Map[entrance].Get_Tunnel() == nullptr, "Remote blocker tunnel entrance starts clear");
		TubeClass tunnel(entrance, FACING_E);
		tunnel.Exit = start + Cell(3, 0);
		blocker->Speed = 0.5;
		blocker->LastPathingCell = entrance;
		blocker->Path[0] = FACING_COUNT;
		blocker->Path[1] = FACING_E;
		probe->Path[0] = FACING_E;
		predict();
		probe->Path[0] = FACING_NONE;
		TEST_CHECK(Check_Path_Query(probe, goal, 0, AStarClass::AVOIDANCE_HARD, true),
			"Unchanged first-step blocker tunnel matches serial hard avoidance");
		probe->Path[0] = FACING_E;
		predict();
		probe->Path[0] = FACING_NONE;
		tunnel.Exit = start + Cell(5, 1);
		TEST_CHECK(Check_Path_Query(probe, goal, 0, AStarClass::AVOIDANCE_HARD, false),
			"Changing the first blocker tunnel exit at a remote pre-step cell invalidates the path");
		probe->Path[0] = FACING_E;
		predict();
		probe->Path[0] = FACING_NONE;
		auto const tube_index = Map[entrance].Tube;
		Map[entrance].Tube = TUBE_NONE;
		TEST_CHECK(Check_Path_Query(probe, goal, 0, AStarClass::AVOIDANCE_HARD, false),
			"Removing the first blocker tunnel at its pre-step cell invalidates the path");
		Map[entrance].Tube = tube_index;
		blocker->LastPathingCell = next;
		blocker->Path[0] = FACING_E;
		blocker->Speed = 0.0;
	}
	blocker->Mark(MARK_UP);
	probe->IsToPathAroundBlockage = false;

	{
		TubeClass tunnel(start, FACING_E);
		Cell const exit = start + Cell(4, 3);
		auto & slot = Map.Array[exit.X + exit.Y * MAP_CELL_W];
		auto * saved = slot;
		TEST_CHECK(saved != nullptr, "Tunnel exit fixture starts on a live cell");
		std::vector<MTPathfinder::RawBatchRequest> batch(1);
		auto & req = batch.front();
		req.Foot = probe;
		req.From = start;
		req.To = goal;
		req.MZone = MZONE_NONE;
		req.Avoidance = AStarClass::AVOIDANCE_NONE;
		tunnel.Exit = exit;
		TEST_CHECK(MTPathfinder::Execute_Parallel_Batch_For_Test(batch) && req.Found, "A tunnel with an allocated exit is searchable");
		Cell const alias(exit.X + MAP_CELL_W, exit.Y - 1);
		for (Cell const invalid : {Cell(0, MAP_CELL_H), Cell(-1, -1), alias, exit}) {
			tunnel.Exit = invalid;
			if (invalid == exit) slot = nullptr;
			auto const scheduled = MTPathfinder::Stat_Precomputed_Count();
			auto const invalidations = MTPathfinder::Stat_Invalidated_Count();
			predict();
			probe->Mark(MARK_UP);
			FacingType moves[2000];
			PathStruct * cached = nullptr;
#ifdef RA2_MODERN_BUILD
			TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == scheduled + 2
				&& !MTPathfinder::Try_Consume_Cached_Path(probe, start, goal, moves, ARRAY_SIZE(moves), 0,
					AStarClass::AVOIDANCE_NONE, cached) && MTPathfinder::Stat_Invalidated_Count() == invalidations,
				"Out-of-array, wrapped and missing tunnel exits abort during speculative search");
#else
			TEST_CHECK(MTPathfinder::Stat_Precomputed_Count() == scheduled + 1
				&& !MTPathfinder::Try_Consume_Cached_Path(probe, start, goal, moves, ARRAY_SIZE(moves), 0,
					AStarClass::AVOIDANCE_NONE, cached) && MTPathfinder::Stat_Invalidated_Count() == invalidations,
				"Out-of-array, wrapped and missing tunnel exits abort during speculative search");
#endif
			TEST_CHECK(MTPathfinder::Execute_Parallel_Batch_For_Test(batch) && !req.Found
				&& req.Moves.empty() && req.Heights.empty(), "Raw A* rejects the malformed tunnel before traversal");
			probe->Mark(MARK_DOWN);
			slot = saved;
		}
	}

	{
		predict();
		Map[goal].IsUnderBridge = true;
		TEST_CHECK(Map.Zone_Connection_Index(goal, 2) < 0
			&& Map.Get_Bridge_Zone_Connection_Cell(&Map[goal], true) == CELL_NONE,
			"An isolated bridge cell has no connection or span end");
		TEST_CHECK(query(false), "An endpoint losing its bridge connection safely rejects the cached path");
		Map[goal].IsUnderBridge = false;
	}

	{
		Cell const seed((start.X / 8) * 8 + 7, (start.Y / 8) * 8 + 7);
		Cell const radar_probe = seed + Cell(7, 7);
		auto & cell = Map[radar_probe];
		auto const height = cell.Height;
		auto const ramp = cell.Ramp;
		cell.Height = static_cast<char>(radar_probe.X + radar_probe.Y - Map.PlayRect.Width - 2 * Map.LocalRect.Y - 1);
		cell.Ramp = 1;
		TEST_CHECK(!Map.In_Local_Radar(radar_probe, true), "Retry flood's distant radar probe initially fails");
		AStarMTContext ctx;
		MTPathDependencies inputs;
		ctx.Begin_Search(probe, &inputs);
		DynamicVectorClass<unsigned short> connected;
		{
			AStarMTContext::ThreadScope scope(&ctx);
			Map.Build_Reachable_Subzones(&Map[seed], SUBZONE_COARSE, connected, probe);
		}
		int const index = radar_probe.X + radar_probe.Y * MAP_CELL_W;
		auto const dep = std::find_if(inputs.Cells.begin(), inputs.Cells.end(),
			[index](MTCellDependency const & d) { return d.CellIndex == index; });
		TEST_CHECK(dep != inputs.Cells.end(), "Retry flood records the height probe even when radar rejects it");
		cell.Ramp = 0;
		TEST_CHECK(Map.In_Local_Radar(radar_probe, true) && dep->Snapshot != Capture_MT_Cell_Snapshot(&cell, probe),
			"Ramp mutation flips the radar predicate and fails the captured dependency");
		cell.Ramp = 1;
		--cell.Height;
		TEST_CHECK(Map.In_Local_Radar(radar_probe, true) && dep->Snapshot != Capture_MT_Cell_Snapshot(&cell, probe),
			"Height mutation also flips the radar predicate and fails the captured dependency");
		cell.Height = height;
		cell.Ramp = ramp;
	}

	// Grow the object table and reorder two occupiers without changing the head or chain length.
#ifdef RA2_MODERN_BUILD
	for (int i = 1; i < num_queries - 1; ++i) {
#else
	for (int i = 1; i < num_queries; ++i) {
#endif
		auto * u = units[i];
		u->PositionCoord = Coord(next);
		u->NavCom = &Map[goal];
		u->Speed = 0.0;
		u->Path[0] = FACING_NONE;
#ifdef RA2_MODERN_BUILD
		u->Next = i + 1 < num_queries - 1 ? units[i + 1] : nullptr;
#else
		u->Next = i + 1 < num_queries ? units[i + 1] : nullptr;
#endif
	}
	blocker->Mark(MARK_DOWN);
	predict();
	TEST_CHECK(query(true), "A long unchanged occupier chain survives object-table growth");
	predict();
	units[1]->Next = units[3];
	units[3]->Next = units[2];
	units[2]->Next = units[4];
	TEST_CHECK(query(false), "Reordering non-head occupiers invalidates the exact chain");
	blocker->Mark(MARK_UP);
	for (auto * u : units) u->Next = nullptr;

	// The new building has a different lifetime and ID at the exact address used by the cached occupier.
	for (bool bridge_tail : {false, true}) {
		alignas(ReplacementPathBuilding) unsigned char storage[sizeof(ReplacementPathBuilding)]{};
		alignas(ReplacementPathBuilding) unsigned char witness_storage[sizeof(ReplacementPathBuilding)]{};
		auto * witness = ::new (witness_storage) ReplacementPathBuilding(NoInitClass{});
		Cell const diagonal = Adjacent_Cell(start, FACING_SE);
		Cell const changed = bridge_tail ? diagonal : next;
		Cell const observed = bridge_tail ? next : diagonal;
		auto initialize = [&](BuildingClass * item, int id, Cell cell) {
			item->ID = id;
			item->AbstractFlags = 3;
			item->House = dummy_house;
			item->Class = btype;
			item->IsActive = true;
			item->PositionCoord = Coord(cell);
			item->Next = nullptr;
		};
		initialize(witness, 712, observed);
		Map[observed].OccupierPtr = witness;
		auto place = [&](BuildingClass * item, int id) {
			initialize(item, id, changed);
			if (bridge_tail) {
				blocker->Next = item;
				Map[changed].BridgeOccupierPtr = blocker;
			} else {
				Map[changed].OccupierPtr = item;
			}
		};
		auto * original = ::new (storage) BuildingClass(NoInitClass{});
		place(original, 710);
		auto const old_address = reinterpret_cast<std::uintptr_t>(static_cast<ObjectClass *>(original));
		predict();
		TEST_CHECK(witness->TypeReads > 0, "Unchanged blocker in a different cell participated in prediction");
		witness->TypeReads = 0;
		blocker->Next = nullptr;
		Map[changed].OccupierPtr = nullptr;
		Map[changed].BridgeOccupierPtr = nullptr;
		auto * replacement = ::new (storage) ReplacementPathBuilding(NoInitClass{});
		place(replacement, 711);
		TEST_CHECK(reinterpret_cast<std::uintptr_t>(static_cast<ObjectClass *>(replacement)) == old_address,
			"Replacement occupies the captured address");
		probe->Mark(MARK_UP);
		FacingType moves[2000];
		PathStruct * cached = nullptr;
		auto const invalidations = MTPathfinder::Stat_Invalidated_Count();
		TEST_CHECK(!MTPathfinder::Try_Consume_Cached_Path(probe, start, goal, moves, 2000, 0, AStarClass::AVOIDANCE_NONE, cached)
			&& replacement->TypeReads == 0 && witness->TypeReads == 0 && MTPathfinder::Stat_Invalidated_Count() == invalidations + 1,
			"Replacement ID is rejected before properties of either the replacement or the other cell's blocker are read");
		auto const serial = Serial_Test_Path(probe, start, goal, AStarClass::AVOIDANCE_NONE);
		probe->Mark(MARK_DOWN);
		TEST_CHECK(probe->Basic_Path(goal, 0, AStarClass::AVOIDANCE_NONE) && probe->CapturedPath == serial,
			"Serial fallback on replaced occupier matches the live search");
		probe->Path[0] = FACING_NONE;
		blocker->Next = nullptr;
		Map[changed].OccupierPtr = nullptr;
		Map[changed].BridgeOccupierPtr = nullptr;
		Map[observed].OccupierPtr = nullptr;
	}

	predict();
	auto & fine_zone = Map.CellSubzones[Map.Get_Cell_Zone_Index(next)].SubzoneID[SUBZONE_FINE];
	auto const previous_zone = fine_zone;
	TEST_CHECK(previous_zone != 0, "Queried next cell has a fine subzone");
	fine_zone = 0;
	TEST_CHECK(query(false), "Changed fine subzone on the path must invalidate");
	fine_zone = previous_zone;
	predict();
	Map.Zone_Reset();
	TEST_CHECK(query(true), "Equal queried zones survive a zone rebuild");

	predict();
	--Map.LocalRect.Width;
	TEST_CHECK(query(false), "Changing the playable boundary must invalidate");
	++Map.LocalRect.Width;

	probe->ThreatAvoidanceCoefficient = 1.0;
	int const near_region = Map.Cell_Region(goal);
	int const far_region = MAP_TOTAL_REGIONS - 2 - MAP_REGION_WIDTH;
	predict();
	dummy_house->Adjust_Threat(far_region, 100);
	TEST_CHECK(query(true), "Change to distant threat buckets preserves the path");
	predict();
	dummy_house->Adjust_Threat(near_region, 100);
	{
		AStarMTContext ctx;
		MTPathDependencies deps;
		ctx.Begin_Search(probe, &deps);
		AStarMTContext::ThreadScope scope(&ctx);
		int const threat = Map.GetThreatPosed(goal, dummy_house);
		TEST_CHECK(threat == dummy_house->Regions[near_region].Threat_Value() && threat != 0,
			"GetThreatPosed reads the live house threat");
		TEST_CHECK(deps.Threats.size() == 1 && deps.Threats[0].Region == near_region && deps.Threats[0].Value == threat,
			"GetThreatPosed records the exact region and value used by A*");
	}
	TEST_CHECK(query(false), "Change to queried threat buckets must invalidate");
	dummy_house->Adjust_Threat(far_region, -100);
	dummy_house->Adjust_Threat(near_region, -100);

	probe->ThreatAvoidanceCoefficient = 0.0;
	probe->Mark(MARK_UP);
	Cell const local_start((start.X + 7) / 8 * 8 + 1, start.Y);
	Cell const local_goal = local_start + Cell(4, 0);
	probe->PositionCoord = Coord(local_start);
	probe->NavCom = &Map[local_goal];
	locos[0].DestCoord = Coord(local_goal);
	probe->Mark(MARK_DOWN);
	auto const & local_from = Map.CellSubzones[Map.Get_Cell_Zone_Index(local_start)];
	auto const & local_to = Map.CellSubzones[Map.Get_Cell_Zone_Index(local_goal)];
	TEST_CHECK(local_from.SubzoneID[SUBZONE_FINE] != local_to.SubzoneID[SUBZONE_FINE]
		&& local_from.SubzoneID[SUBZONE_COARSE] == local_to.SubzoneID[SUBZONE_COARSE],
		"Local query crosses a fine boundary within one coarse block");
	Cell distant = CELL_NONE;
	for (Cell const & candidate : valid_cells) {
		if (abs(candidate.X / 8 - local_start.X / 8) >= 4 || abs(candidate.Y / 8 - local_start.Y / 8) >= 4) {
			distant = candidate;
			break;
		}
	}
	TEST_CHECK(distant != CELL_NONE, "A distant playable hierarchy block exists");
	auto & rebuilt = Map.CellSubzones[Map.Get_Cell_Zone_Index(distant)];
	short const old_id = rebuilt.SubzoneID[SUBZONE_FINE];
	predict();
	Map.Update_Cell_Subzones(distant);
	TEST_CHECK(old_id != rebuilt.SubzoneID[SUBZONE_FINE], "Remote rebuild replaced the distant fine subzone");
	TEST_CHECK(Check_Path_Query(probe, local_goal, 0, AStarClass::AVOIDANCE_NONE, true),
		"Rebuilding distant subzones preserves the traversed local hierarchy");
	predict();
	Map.Update_Cell_Subzones(local_goal);
	TEST_CHECK(Check_Path_Query(probe, local_goal, 0, AStarClass::AVOIDANCE_NONE, false),
		"Rebuilding a traversed local subzone invalidates the same query");

	auto const coverage_hits = MTPathfinder::Stat_Cache_Hit_Count();
	auto const invalidated = MTPathfinder::Stat_Invalidated_Count();
	MTPathfinder::End_Tick();
	MTPathfinder::Set_Test_Locomotor_Implementation(nullptr);
	MTRuntime::Set_Force_Parallel_For_Test(false);
	Logic.Clear();
	probe->Mark(MARK_UP);
	for (auto * unit : units) {
		*reinterpret_cast<ILocomotion **>(&unit->Locomotion) = nullptr;
		unit->CapturedPath.~TestPath();
	}
	Scen = nullptr;
	Rule = nullptr;

	std::printf("  PASS (%d/%d paths non-empty, 0 diffs vs serial across 1/4/8 workers)\n", found_paths, num_queries);
	std::printf("  Reconfigured dispatch: %d/%d paths match serial after 1 -> 8 workers\n", num_queries, num_queries);
	std::printf("  Group cache: %d/%d hits, 0 cascading invalidations\n", group_hits, group_size * 3);
#ifdef RA2_MODERN_BUILD
	std::printf("  Wavefront demand, direct return and invalidation refill match serial across 1/4/8 workers\n");
	std::fesetenv(&previous_rounding);
#endif
	std::printf("  Coverage and mutation checks: %llu hits, %llu required invalidations, 0 false hits\n",
		static_cast<unsigned long long>(coverage_hits), static_cast<unsigned long long>(invalidated));
	return true;
}

} // namespace

int __cdecl main(void)
{
	std::setvbuf(stdout, nullptr, _IONBF, 0);
	std::printf("=== RA2 Modern Multithreading Determinism Suite ===\n");
	bool ok = true;
	ok = ok && Test_Multiplayer_Team_Assignment();
	ok = ok && Test_Worker_Pool_And_FPU();
	ok = ok && Test_Multithreaded_Rendering_Parity();
	ok = ok && Test_Multithreaded_Pathfinding_Determinism();
	MTRuntime::Shutdown();

	if (!ok) {
		std::fprintf(stderr, "=== SUITE FAILED ===\n");
		return 1;
	}
	std::printf("=== ALL MULTITHREADING DETERMINISM TESTS PASSED ===\n");
	return 0;
}
