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
#include "hover.h"
#include "ini.h"
#include "mech.h"
#include "mt_flowfield.h"
#include "ra2_ext_host.h"
#include "ramfile.h"
#include "script.h"
#include "team.h"
#include "teamtype.h"
#include "terrtype.h"
#include "tunnel.h"
#include "walk.h"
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

extern int Session_WindowInputReplayMode;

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
		u->CurrentPath = PATH_NONE;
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

#ifdef RA2_MODERN_BUILD

struct SmoothConfigResetScope {
	decltype(Session.Type) SavedType;
	decltype(Session.Play) SavedPlay;
	decltype(Session.Record) SavedRecord;

	SmoothConfigResetScope()
		: SavedType(Session.Type), SavedPlay(Session.Play), SavedRecord(Session.Record)
	{
	}

	static void Clear_Smooth_Env()
	{
		_putenv_s("RA2_SMOOTH_SCALE", "");
		_putenv_s("RA2_SMOOTH_PATH_QUOTA", "");
		_putenv_s("RA2_SMOOTH_JAM_MAX_NODES", "");
		_putenv_s("RA2_SMOOTH_FLOW_FIELD", "");
		_putenv_s("RA2_ALLOW_MP_SMOOTH_SCALE", "");
		_putenv_s("RA2_STRICT_RETAIL", "");
	}

	~SmoothConfigResetScope()
	{
		Clear_Smooth_Env();
		Session.Type = SavedType;
		Session.Play = SavedPlay;
		Session.Record = SavedRecord;
		MTPathfinder::Set_Smooth_Path_Quota(256);
		MTPathfinder::Set_Smooth_Jam_Max_Nodes(4096);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(true);
		MTPathfinder::Set_Allow_Multiplayer_Smooth_Scale(false);
		MTPathfinder::Set_Smooth_Scale_Mode(false);
		MTPathfinder::End_Tick();
		MTPathfinder::Notify_Map_Replaced();
		MTFlowField::Shutdown();
	}
};

struct SmoothScaleArena {
	std::vector<std::unique_ptr<unsigned char[]>> RawBlocks;
	std::vector<FootClass *> FeetToClean;

	template<class T>
	T * Alloc()
	{
		auto & blk = RawBlocks.emplace_back(std::make_unique<unsigned char[]>(sizeof(T)));
		std::memset(blk.get(), 0, sizeof(T));
		if constexpr (std::is_constructible_v<T, NoInitClass>) {
			return ::new (blk.get()) T(NoInitClass{});
		} else {
			return ::new (blk.get()) T{};
		}
	}

	template<class LocoClass>
	UnitClass * Make_Unit_With_Loco(UnitTypeClass * type, HouseClass * house, int id, Cell pos)
	{
		UnitClass * u = Alloc<UnitClass>();
		u->Class = type;
		u->House = house;
		u->ID = id;
		u->AbstractFlags = 7;
		u->Strength = 400;
		u->IsActive = true;
		u->IsInLimbo = false;
		u->IsDown = true;
		u->IsInPlayfield = true;
		u->IsOccupyingCell = true;
		u->Layer = LAYER_GROUND;
		u->CurrentPath = PATH_NONE;
		u->CurrentMission = MISSION_MOVE;
		u->MissionQueue = MISSION_NONE;
		u->CurrentTube = -1;
		u->DeathCounter = -1;
		u->FiringSyncDelay = -1;
		u->Ammo = -1;
		u->ThreatAvoidanceCoefficient = 0.0;
		u->SpeedBias = 1.0;
		u->PrimaryFacing = FacingClass(type->ROT > 0 ? type->ROT : 8);
		u->PrimaryFacing.Set(DirType(FACING_E));
		std::fill(std::begin(u->Path), std::end(u->Path), FACING_NONE);
		auto * loco = new LocoClass;
		loco->Link_To_Object(u);
		u->Locomotion = static_cast<ILocomotion *>(loco);
		u->SetLinkCount(1);
		u->Position = Coord(pos);
		u->LastPathingCell = pos;
		u->PathDelay = CDTimerClass<FrameTimerClass>(0);
		u->TryTryAgain = FootClass::PATH_RETRY;
		FeetToClean.push_back(u);
		return u;
	}

	InfantryClass * Make_Infantry_Walker(InfantryTypeClass * type, HouseClass * house, int id, Cell pos)
	{
		InfantryClass * inf = Alloc<InfantryClass>();
		inf->Class = type;
		inf->House = house;
		inf->ID = id;
		inf->AbstractFlags = 7;
		inf->Strength = 100;
		inf->IsActive = true;
		inf->IsInLimbo = false;
		inf->IsDown = true;
		inf->IsInPlayfield = true;
		inf->IsOccupyingCell = true;
		inf->Layer = LAYER_GROUND;
		inf->CurrentPath = PATH_NONE;
		inf->CurrentMission = MISSION_MOVE;
		inf->MissionQueue = MISSION_NONE;
		inf->CurrentTube = -1;
		inf->Ammo = -1;
		inf->Fear = FEAR_NONE;
		inf->Doing = DO_NOTHING;
		inf->ThreatAvoidanceCoefficient = 0.0;
		inf->SpeedBias = 1.0;
		inf->PrimaryFacing = FacingClass(8);
		inf->PrimaryFacing.Set(DirType(FACING_E));
		std::fill(std::begin(inf->Path), std::end(inf->Path), FACING_NONE);
		auto * walk = new WalkLocomotionClass;
		walk->Link_To_Object(inf);
		inf->Locomotion = static_cast<ILocomotion *>(walk);
		inf->SetLinkCount(1);
		inf->Position = Coord(pos);
		inf->LastPathingCell = pos;
		inf->PathDelay = CDTimerClass<FrameTimerClass>(0);
		inf->TryTryAgain = FootClass::PATH_RETRY;
		FeetToClean.push_back(inf);
		return inf;
	}

	~SmoothScaleArena()
	{
		for (FootClass * f : FeetToClean) {
			Technos.Delete(f);
			Feet.Delete(f);
			if (f->RTTI == RTTI_UNIT) {
				Units.Delete(static_cast<UnitClass *>(f));
			} else if (f->RTTI == RTTI_INFANTRY) {
				Infantry.Delete(static_cast<InfantryClass *>(f));
			}
			f->Locomotion = nullptr;
			f->RadioLinks.Clear();
		}
	}
};

void Rebuild_Smooth_Test_Zones()
{
	for (int i = 0; i < Map.Array.Length(); ++i) {
		CellClass * c = Map.Array[i];
		if (c == nullptr) continue;
		if (c->Land == LAND_ROCK) {
			c->Passability = PASSABLE_BLOCKED;
		} else if (c->Land == LAND_WATER && !c->IsUnderBridge) {
			c->Passability = PASSABLE_WATER;
		} else if (c->Land == LAND_WALL && c->Overlay != OVERLAY_NONE
			&& c->Overlay < OverlayTypes.Count() && OverlayTypes[c->Overlay] != nullptr) {
			c->Passability = OverlayTypes[c->Overlay]->IsCrushable ? PASSABLE_CRUSH : PASSABLE_BLOCKED;
		} else {
			c->Passability = PASSABLE_LAND;
		}
		int const zi = Map.Get_Cell_Zone_Index(c->CellID);
		if (Map.CellZones != nullptr && zi >= 0 && zi < Map.CellZoneCount) {
			Map.CellZones[zi].Passability = c->Passability;
		}
	}
	Map.Zone_Reset();
	for (int sz = SUBZONE_COUNT - 1; sz >= 0; --sz) {
		Map.SubzoneTracking[sz].Clear();
		Map.Reset_Subzone(sz);
	}
	Search.Reset();
	MTPathfinder::Notify_Map_Reset();
}

void Perturb_Worker_Float_Controls(int workers, bool dirty)
{
	if (workers <= 1) return;
	std::barrier sync(workers);
	MTRuntime::Parallel_For(workers, 1, [&](int, int, int w) {
		if (w > 0) {
			std::fesetround(dirty ? FE_UPWARD : FE_TONEAREST);
#ifdef _M_IX86
			unsigned applied = 0;
			__control87_2(dirty ? _RC_UP : _RC_NEAR, _MCW_RC, &applied, &applied);
#else
			_controlfp(dirty ? _RC_UP : _RC_NEAR, _MCW_RC);
#endif
		}
		sync.arrive_and_wait();
	});
}

bool Test_Smooth_Scale_Config_Env_And_Session_Gate(void)
{
	std::printf("[TEST 4] SmoothScaleMode INI/env configuration, clamping, hash, and session safety gate...\n");
	SmoothConfigResetScope reset_guard;
	SmoothConfigResetScope::Clear_Smooth_Env();

	// Unconfigured default must remain strictly disabled so retail determinism stays untouched.
	TEST_CHECK(!MTPathfinder::Is_Smooth_Scale_Mode()
		&& !MTPathfinder::Is_Smooth_Scale_Active()
		&& MTPathfinder::Smooth_Config_Hash() == 0u,
		"Unconfigured SmoothScaleMode defaults to false with zero config hash");

	Session.Type = GAME_NORMAL;
	Session.Play = false;
	Session.Record = false;

	// Lazy environment bootstrap before Configure_From_INI or Set_Smooth_Scale_Mode is ever called.
	{
		_putenv_s("RA2_SMOOTH_SCALE", "1");
		_putenv_s("RA2_SMOOTH_PATH_QUOTA", "48");
		MTPathfinder::Precompute_Tick_Paths(Logic);
		MTPathfinder::End_Tick();
		TEST_CHECK(MTPathfinder::Is_Smooth_Scale_Mode()
			&& MTPathfinder::Is_Smooth_Scale_Active()
			&& MTPathfinder::Smooth_Path_Quota() == 48,
			"Lazy env bootstrap activates SmoothScaleMode and quota on first Precompute_Tick_Paths");
		SmoothConfigResetScope::Clear_Smooth_Env();
	}

	// Empty INI applies documented [MultiThreading] SmoothScaleMode defaults.
	{
		INIClass empty_ini;
		MTPathfinder::Configure_From_INI(empty_ini);
		TEST_CHECK(MTPathfinder::Is_Smooth_Scale_Mode()
			&& MTPathfinder::Is_Smooth_Scale_Active()
			&& MTPathfinder::Smooth_Path_Quota() == 256
			&& MTPathfinder::Smooth_Jam_Max_Nodes() == 4096
			&& MTPathfinder::Is_Smooth_Flow_Field_Enabled()
			&& !MTPathfinder::Allow_Multiplayer_Smooth_Scale(),
			"Configure_From_INI applies documented defaults when keys are omitted");
	}

	// Raw INI parsing and clamping bounds.
	{
		char ini_text[] =
			"[MultiThreading]\n"
			"SmoothScaleMode=yes\n"
			"SmoothPathQuota=5\n"
			"SmoothJamMaxNodes=999999\n"
			"SmoothFlowField=no\n"
			"AllowMultiplayerSmoothScale=yes\n";
		RAMFileClass ram(ini_text, static_cast<int>(std::strlen(ini_text)));
		INIClass parsed;
		parsed.Load(ram);
		MTPathfinder::Configure_From_INI(parsed);
		TEST_CHECK(MTPathfinder::Smooth_Path_Quota() == 16
			&& MTPathfinder::Smooth_Jam_Max_Nodes() == 65536
			&& !MTPathfinder::Is_Smooth_Flow_Field_Enabled()
			&& MTPathfinder::Allow_Multiplayer_Smooth_Scale(),
			"Configure_From_INI clamps quota/jam bounds and reads boolean flags");

		MTPathfinder::Set_Smooth_Path_Quota(0);
		TEST_CHECK(MTPathfinder::Smooth_Path_Quota() == 0, "SmoothPathQuota=0 represents unlimited admission");
		MTPathfinder::Set_Smooth_Path_Quota(-1);
		TEST_CHECK(MTPathfinder::Smooth_Path_Quota() == 16, "Negative SmoothPathQuota=-1 clamps to 16 instead of unlimited");
		MTPathfinder::Set_Smooth_Path_Quota(-250);
		TEST_CHECK(MTPathfinder::Smooth_Path_Quota() == 16, "Negative SmoothPathQuota=-250 clamps to 16");
		MTPathfinder::Set_Smooth_Path_Quota(99999);
		TEST_CHECK(MTPathfinder::Smooth_Path_Quota() == 4096, "SmoothPathQuota clamps upper bound to 4096");
		MTPathfinder::Set_Smooth_Jam_Max_Nodes(10);
		TEST_CHECK(MTPathfinder::Smooth_Jam_Max_Nodes() == 256, "SmoothJamMaxNodes clamps lower bound to 256");

		INIClass neg_ini;
		neg_ini.Put_Int("MultiThreading", "SmoothPathQuota", -12);
		MTPathfinder::Configure_From_INI(neg_ini);
		TEST_CHECK(MTPathfinder::Smooth_Path_Quota() == 16, "INI SmoothPathQuota=-12 clamps to 16");
	}

	// Environment variable overrides, untrimmed rejection, and RA2_STRICT_RETAIL master override.
	{
		_putenv_s("RA2_SMOOTH_SCALE", "true");
		_putenv_s("RA2_SMOOTH_PATH_QUOTA", "64");
		_putenv_s("RA2_SMOOTH_JAM_MAX_NODES", "2048");
		_putenv_s("RA2_SMOOTH_FLOW_FIELD", "0");
		_putenv_s("RA2_ALLOW_MP_SMOOTH_SCALE", "on");
		INIClass ini;
		ini.Put_Bool("MultiThreading", "SmoothScaleMode", false);
		ini.Put_Int("MultiThreading", "SmoothPathQuota", 512);
		MTPathfinder::Configure_From_INI(ini);
		TEST_CHECK(MTPathfinder::Is_Smooth_Scale_Mode()
			&& MTPathfinder::Smooth_Path_Quota() == 64
			&& MTPathfinder::Smooth_Jam_Max_Nodes() == 2048
			&& !MTPathfinder::Is_Smooth_Flow_Field_Enabled()
			&& MTPathfinder::Allow_Multiplayer_Smooth_Scale(),
			"Environment variables override INI settings");

		_putenv_s("RA2_SMOOTH_PATH_QUOTA", " 128 ");
		_putenv_s("RA2_SMOOTH_SCALE", " yes ");
		MTPathfinder::Configure_From_INI(ini);
		TEST_CHECK(MTPathfinder::Is_Smooth_Scale_Mode() && MTPathfinder::Smooth_Path_Quota() == 128,
			"Whitespace-padded environment tokens are trimmed identically across MT parsers");

		_putenv_s("RA2_SMOOTH_PATH_QUOTA", "128abc");
		_putenv_s("RA2_SMOOTH_SCALE", "maybe");
		MTPathfinder::Configure_From_INI(ini);
		TEST_CHECK(!MTPathfinder::Is_Smooth_Scale_Mode() && MTPathfinder::Smooth_Path_Quota() == 512,
			"Malformed environment tokens are rejected cleanly");

		SmoothConfigResetScope::Clear_Smooth_Env();
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		TEST_CHECK(MTPathfinder::Is_Smooth_Scale_Mode() && MTPathfinder::Is_Smooth_Scale_Active(),
			"Explicit Set_Smooth_Scale_Mode(true) activates smooth mode");
		_putenv_s("RA2_STRICT_RETAIL", "1");
		TEST_CHECK(!MTPathfinder::Is_Smooth_Scale_Mode()
			&& !MTPathfinder::Is_Smooth_Scale_Active()
			&& MTPathfinder::Smooth_Config_Hash() == 0u,
			"RA2_STRICT_RETAIL=1 forces SmoothScaleMode inactive even after Set_Smooth_Scale_Mode(true)");
		SmoothConfigResetScope::Clear_Smooth_Env();
	}

	// Session safety gate for VCR playback/recording and multiplayer modes.
	{
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Allow_Multiplayer_Smooth_Scale(false);
		Session.Type = GAME_SKIRMISH;
		Session.Play = false;
		Session.Record = false;
		TEST_CHECK(MTPathfinder::Is_Smooth_Scale_Active(), "Active in skirmish when VCR is off");

		Session.Record = true;
		TEST_CHECK(!MTPathfinder::Is_Smooth_Scale_Active(), "Auto-disabled during VCR recording");
		Session.Record = false;
		Session.Play = true;
		TEST_CHECK(!MTPathfinder::Is_Smooth_Scale_Active(), "Auto-disabled during VCR playback");
		Session.Play = false;
		Session_WindowInputReplayMode = 1;
		TEST_CHECK(!MTPathfinder::Is_Smooth_Scale_Active() && MTPathfinder::Smooth_Config_Hash() == 0u,
			"Auto-disabled during legacy session.ipb input replay/recording");
		Session_WindowInputReplayMode = 0;

		Session.Type = GAME_IPX;
		TEST_CHECK(!MTPathfinder::Is_Smooth_Scale_Active(),
			"Auto-disabled in multiplayer when AllowMultiplayerSmoothScale=false");
		MTPathfinder::Set_Allow_Multiplayer_Smooth_Scale(true);
		TEST_CHECK(MTPathfinder::Is_Smooth_Scale_Active(),
			"Enabled in multiplayer only when AllowMultiplayerSmoothScale=true");
		Session.Type = GAME_NORMAL;
	}

	// Config hash sensitivity across all smooth-scale parameters.
	{
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(256);
		MTPathfinder::Set_Smooth_Jam_Max_Nodes(4096);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(true);
		MTPathfinder::Set_Allow_Multiplayer_Smooth_Scale(false);
		std::uint32_t const base_hash = MTPathfinder::Smooth_Config_Hash();
		TEST_CHECK(base_hash != 0u, "Active SmoothScaleMode produces non-zero FNV-1a hash");

		MTPathfinder::Set_Smooth_Path_Quota(128);
		std::uint32_t const h_quota = MTPathfinder::Smooth_Config_Hash();
		MTPathfinder::Set_Smooth_Path_Quota(256);

		MTPathfinder::Set_Smooth_Jam_Max_Nodes(2048);
		std::uint32_t const h_jam = MTPathfinder::Smooth_Config_Hash();
		MTPathfinder::Set_Smooth_Jam_Max_Nodes(4096);

		MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
		std::uint32_t const h_flow = MTPathfinder::Smooth_Config_Hash();
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(true);

		MTPathfinder::Set_Allow_Multiplayer_Smooth_Scale(true);
		std::uint32_t const h_mp = MTPathfinder::Smooth_Config_Hash();
		MTPathfinder::Set_Allow_Multiplayer_Smooth_Scale(false);

		TEST_CHECK(h_quota != base_hash && h_jam != base_hash && h_flow != base_hash && h_mp != base_hash
			&& MTPathfinder::Smooth_Config_Hash() == base_hash,
			"Smooth_Config_Hash distinguishes every smooth parameter and restores deterministically");
	}

	std::printf("  PASS\n");
	return true;
}

bool Test_Smooth_Quota_32_Fair_Round_Robin_All_Locomotors_And_Jam_Cap(void)
{
	std::printf("[TEST 5] SmoothPathQuota=32 fair 2-house round-robin across 5 locomotors & JamCapped backoff...\n");
	SmoothConfigResetScope reset_guard;
	SmoothConfigResetScope::Clear_Smooth_Env();

	RulesClass local_rules(NoInitClass{});
	std::memset(&local_rules, 0, sizeof(local_rules));
	local_rules.CloseEnoughDistance = 256;
	local_rules.PathDelay = 0.016;
	local_rules.BlockagePathDelay = 0;
	local_rules.HoverBob = 0.04;
	local_rules.HoverHeight = 50;
	local_rules.HoverDampen = 0.4;
	local_rules.HoverBoost = 1.5;
	local_rules.HoverAcceleration = 0.02;
	local_rules.HoverBrake = 0.03;
	local_rules.Gravity = 3;
	Rule = &local_rules;

	ScenarioClass local_scen(NoInitClass{});
	std::memset(&local_scen, 0, sizeof(local_scen));
	Scen = &local_scen;
	Frame = 50;

	Session.Type = GAME_NORMAL;
	Session.Play = false;
	Session.Record = false;

	for (int l = 0; l < LAND_COUNT; ++l) {
		for (int s = 0; s < SPEED_COUNT; ++s) {
			Ground[l].Cost[s] = 1.0f;
		}
	}
	for (int s = 0; s < SPEED_COUNT; ++s) {
		Ground[LAND_ROCK].Cost[s] = 0.0f;
		Ground[LAND_WATER].Cost[s] = (s == SPEED_FLOAT || s == SPEED_HOVER || s == SPEED_AMPHIBIOUS) ? 1.0f : 0.0f;
	}

	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 96, 96), true, 0, false);
	Map.LocalRect = Rect(2, 2, 92, 88);
	Map.Fresh_Map();

	std::vector<Cell> playable;
	for (int y = 0; y < MAP_CELL_H; ++y) {
		for (int x = 0; x < MAP_CELL_W; ++x) {
			CellClass * c = Map.Array[x + y * MAP_CELL_W];
			if (c != nullptr) {
				c->IsPredictedPath = false;
				c->Land = LAND_CLEAR;
				c->Passability = PASSABLE_LAND;
				if (Map.In_Local_Radar(c->CellID, true)) {
					playable.push_back(c->CellID);
				}
			}
		}
	}

	Cell origin = CELL_NONE;
	for (Cell const & c : playable) {
		if ((c.X & 7) == 0 && (c.Y & 7) == 0
			&& Map.In_Local_Radar(c + Cell(44, 0), true)
			&& Map.In_Local_Radar(c + Cell(0, 38), true)
			&& Map.In_Local_Radar(c + Cell(44, 38), true)) {
			origin = c;
			break;
		}
	}
	TEST_CHECK(origin != CELL_NONE, "Found 44x38 playable region for 5-locomotor quota & jam suite");

	// Carve a dedicated naval channel at y = origin.Y + 32..36 for ShipLocomotionClass movers.
	for (int dy = 32; dy <= 36; ++dy) {
		for (int dx = 0; dx <= 42; ++dx) {
			Map[origin + Cell(dx, dy)].Land = LAND_WATER;
		}
	}
	Rebuild_Smooth_Test_Zones();

	SmoothScaleArena arena;
	Tactical * saved_tactical = TacticalMap;
	HouseClass * saved_player = PlayerPtr;
	TacticalMap = arena.Alloc<Tactical>();

	HouseClass * house0 = arena.Alloc<HouseClass>();
	house0->Class = arena.Alloc<HouseTypeClass>();
	house0->HeapID = static_cast<HousesType>(0);

	HouseClass * house1 = arena.Alloc<HouseClass>();
	house1->Class = arena.Alloc<HouseTypeClass>();
	house1->HeapID = static_cast<HousesType>(1);

	HouseClass * enemy_house = arena.Alloc<HouseClass>();
	enemy_house->Class = arena.Alloc<HouseTypeClass>();
	enemy_house->HeapID = static_cast<HousesType>(2);
	PlayerPtr = house0;

	UnitTypeClass * drive_type = arena.Alloc<UnitTypeClass>();
	drive_type->MaxStrength = 400;
	drive_type->Speed = SPEED_TRACK;
	drive_type->MZone = MZONE_NORMAL;
	drive_type->MovementRestrictedTo = LAND_NONE;
	drive_type->MaxSpeed = static_cast<MPHType>(24);
	drive_type->ROT = 8;

	UnitTypeClass * hover_type = arena.Alloc<UnitTypeClass>();
	hover_type->MaxStrength = 300;
	hover_type->Speed = SPEED_HOVER;
	hover_type->MZone = MZONE_AMPHIBIOUS;
	hover_type->MovementRestrictedTo = LAND_NONE;
	hover_type->MaxSpeed = static_cast<MPHType>(28);
	hover_type->ROT = 8;

	UnitTypeClass * mech_type = arena.Alloc<UnitTypeClass>();
	mech_type->MaxStrength = 450;
	mech_type->Speed = SPEED_TRACK;
	mech_type->MZone = MZONE_NORMAL;
	mech_type->MovementRestrictedTo = LAND_NONE;
	mech_type->MaxSpeed = static_cast<MPHType>(18);
	mech_type->ROT = 8;

	UnitTypeClass * ship_type = arena.Alloc<UnitTypeClass>();
	ship_type->MaxStrength = 500;
	ship_type->Speed = SPEED_FLOAT;
	ship_type->MZone = MZONE_WATER;
	ship_type->MovementRestrictedTo = LAND_WATER;
	ship_type->Naval = true;
	ship_type->MaxSpeed = static_cast<MPHType>(20);
	ship_type->ROT = 8;

	InfantryTypeClass * walk_type = arena.Alloc<InfantryTypeClass>();
	walk_type->MaxStrength = 100;
	walk_type->Speed = SPEED_FOOT;
	walk_type->MZone = MZONE_INFANTRY;
	walk_type->MaxSpeed = static_cast<MPHType>(12);
	walk_type->ROT = 8;
	walk_type->DoControls = arena.Alloc<SequenceStruct>();

	UnitClass * distant_enemy = arena.Make_Unit_With_Loco<DriveLocomotionClass>(
		drive_type, enemy_house, 9999, origin + Cell(42, 1));

	struct QuotaMover {
		FootClass * Foot{nullptr};
		int HouseIdx{0};
		Cell Start{0, 0};
		Cell Goal{0, 0};
		bool PriorityNew{false};
		bool AdmittedEver{false};
	};

	std::vector<QuotaMover> movers;
	movers.reserve(128);
	Logic.Clear();

	// Spawn 128 movers (64 per house) across Drive, Walk, Hover, Mech, and Ship locomotors.
	for (int h = 0; h < 2; ++h) {
		HouseClass * owner = (h == 0) ? house0 : house1;
		for (int k = 0; k < 64; ++k) {
			int const id = 2000 + h * 100 + k;
			FootClass * f = nullptr;
			Cell start, goal;
			if (k >= 56) {
				// 8 ShipLocomotionClass movers per house in the naval channel (dy = 33..34).
				int const sk = k - 56;
				start = origin + Cell(1 + sk * 2, 33 + h);
				goal = start + Cell(12, 0);
				f = arena.Make_Unit_With_Loco<ShipLocomotionClass>(ship_type, owner, id, start);
				Map[start].OccupierPtr = f;
				Map[start].Flag.Occupy.Vehicle = true;
			} else {
				int const row = h * 15 + (k / 4);
				int const col = 1 + (k % 4) * 2;
				start = origin + Cell(col, 1 + row);
				goal = start + Cell(12, 0);
				int const kind = k % 4;
				if (kind == 0) {
					f = arena.Make_Unit_With_Loco<DriveLocomotionClass>(drive_type, owner, id, start);
					Map[start].OccupierPtr = f;
					Map[start].Flag.Occupy.Vehicle = true;
				} else if (kind == 1) {
					f = arena.Make_Infantry_Walker(walk_type, owner, id, start);
					f->Set_Occupy_Bit(Coord(start));
				} else if (kind == 2) {
					f = arena.Make_Unit_With_Loco<HoverLocomotionClass>(hover_type, owner, id, start);
					Map[start].OccupierPtr = f;
					Map[start].Flag.Occupy.Vehicle = true;
				} else {
					f = arena.Make_Unit_With_Loco<MechLocomotionClass>(mech_type, owner, id, start);
					Map[start].OccupierPtr = f;
					Map[start].Flag.Occupy.Vehicle = true;
				}
			}
			bool const is_new = (k >= 60);
			f->NavCom = &Map[goal];
			if (k < 56 && (k % 4) == 2) {
				f->Locomotion->Power_Off();
				f->Locomotion->Move_To(Coord(goal));
				f->Locomotion->Power_On();
			} else {
				f->Locomotion->Move_To(Coord(goal));
			}
			f->TarCom = distant_enemy;
			f->TryTryAgain = 7;
			f->IsNewNavCom = is_new;
			f->PathDelay = CDTimerClass<FrameTimerClass>(0);
			Logic.Add(f);
			movers.push_back({f, h, start, goal, is_new, false});
		}
	}

	MTRuntime::Configure(4, false, true);
	MTPathfinder::Set_Smooth_Scale_Mode(true);
	MTPathfinder::Set_Smooth_Path_Quota(32);
	MTPathfinder::Set_Smooth_Jam_Max_Nodes(4096);
	MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
	MTPathfinder::Notify_Map_Replaced();
	MTPathfinder::Reset_Stats();

	// Tick 1: exactly 32 admitted (16 House 0 + 16 House 1, prioritizing all IsNewNavCom movers), 96 deferred.
	MTPathfinder::Precompute_Tick_Paths(Logic);
	TEST_CHECK(MTPathfinder::Stat_Smooth_Batch_Count() == 32, "Quota=32 admits exactly 32 movers on tick 1");

	for (auto & m : movers) {
		m.Foot->Locomotion->Process();
	}
	MTPathfinder::End_Tick();

	int admitted_h0 = 0;
	int admitted_h1 = 0;
	int deferred_count = 0;
	for (auto & m : movers) {
		bool const has_path_or_step = (m.Foot->Path[0] != FACING_NONE)
			|| (Coord(m.Foot->Locomotion->Head_To_Coord()).As_Cell() != m.Start)
			|| (m.Foot->Get_Cell() != m.Start);
		if (has_path_or_step) {
			m.AdmittedEver = true;
			if (m.HouseIdx == 0) ++admitted_h0;
			else ++admitted_h1;
		} else {
			++deferred_count;
			TEST_CHECK(!m.PriorityNew, "All Tier-0 IsNewNavCom movers were prioritized ahead of Tier-1 movers");
			TEST_CHECK(m.Foot->NavCom == &Map[m.Goal]
				&& m.Foot->TarCom == distant_enemy
				&& m.Foot->TryTryAgain == 7
				&& Coord(m.Foot->Locomotion->Destination()) != COORD_NONE
				&& static_cast<int>(m.Foot->PathDelay) == 1,
				"Deferred mover preserves NavCom, TarCom, TryTryAgain, DestinationCoord, and PathDelay=1");
		}
	}
	TEST_CHECK(admitted_h0 == 16 && admitted_h1 == 16 && deferred_count == 96,
		"Fair 2-house water-fill admits 16 House-0 and 16 House-1 movers and defers 96");
	TEST_CHECK(MTPathfinder::Stat_Smooth_Deferred_Count() == 96
		&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
		"Zero intra-tick serial A* fallbacks occurred across 96 deferred requests");

	// Ticks 2..4 (ceil(128 / 32) == 4 total ticks): all 128 movers across all 5 locomotors receive paths.
	for (int tick = 2; tick <= 4; ++tick) {
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		for (auto & m : movers) {
			m.Foot->Locomotion->Process();
			bool const has_path_or_step = (m.Foot->Path[0] != FACING_NONE)
				|| (Coord(m.Foot->Locomotion->Head_To_Coord()).As_Cell() != m.Start)
				|| (m.Foot->Get_Cell() != m.Start);
			if (has_path_or_step) {
				m.AdmittedEver = true;
			}
		}
		MTPathfinder::End_Tick();
	}

	int total_moved = 0;
	for (auto const & m : movers) {
		if (m.AdmittedEver) ++total_moved;
	}
	TEST_CHECK(total_moved == 128 && MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
		"All 128 movers across Drive, Walk, Hover, Mech, and Ship start moving within ceil(128/32)=4 ticks");

	// Clean up Part A movers from Map and Logic before Part B JamCapped verification.
	Logic.Clear();
	for (Cell const & c : playable) {
		Map[c].OccupierPtr = nullptr;
		Map[c].Flag.Composite = 0;
		Map[c].Land = LAND_CLEAR;
	}

	// Part B: SmoothJamMaxNodes=4096 triggers JamCapped backoff without wiping unit orders.
	// Enclose > 4096 reachable cells with a vehicle-plugged doorway so regular A* hits the node cap.
	Cell box_origin = CELL_NONE;
	for (Cell const & c : playable) {
		if (c.X >= 4 && c.Y >= 4 && c.X + 76 < MAP_CELL_W && c.Y + 76 < MAP_CELL_H) {
			bool all_exist = true;
			for (int dy = 0; dy <= 75 && all_exist; ++dy) {
				for (int dx = 0; dx <= 75; ++dx) {
					if (!Map.In_Local_Radar(c + Cell(dx, dy), true)) {
						all_exist = false;
						break;
					}
				}
			}
			if (all_exist) {
				box_origin = c;
				break;
			}
		}
	}
	TEST_CHECK(box_origin != CELL_NONE, "Allocated 76x76 grid region (>4096 interior cells) for JamCapped test");

	for (int i = 0; i <= 74; ++i) {
		Map[box_origin + Cell(i, 0)].Land = LAND_ROCK;
		Map[box_origin + Cell(i, 74)].Land = LAND_ROCK;
		Map[box_origin + Cell(0, i)].Land = LAND_ROCK;
		Map[box_origin + Cell(74, i)].Land = LAND_ROCK;
	}
	// Open a 1-cell doorway in the east wall so inside and outside share the same MZone ID, then plug it with a building.
	Cell const doorway = box_origin + Cell(74, 37);
	Map[doorway].Land = LAND_CLEAR;
	Rebuild_Smooth_Test_Zones();

	BuildingTypeClass * plug_btype = arena.Alloc<BuildingTypeClass>();
	BuildingClass * plug_bldg = arena.Alloc<BuildingClass>();
	plug_bldg->ID = 9876;
	plug_bldg->AbstractFlags = 3;
	plug_bldg->Class = plug_btype;
	plug_bldg->House = house0;
	plug_bldg->IsActive = true;
	plug_bldg->IsDown = true;
	plug_bldg->Position = Coord(doorway);
	Map[doorway].OccupierPtr = plug_bldg;

	Cell const jam_start = box_origin + Cell(2, 37);
	Cell const jam_block = box_origin + Cell(3, 37);
	Cell const jam_goal = box_origin + Cell(75, 37);
	Map[jam_block].Land = LAND_ROCK;

	UnitClass * jam_unit = arena.Make_Unit_With_Loco<DriveLocomotionClass>(drive_type, house0, 8801, jam_start);
	jam_unit->IsInPlayfield = false;
	jam_unit->NavCom = &Map[jam_goal];
	jam_unit->Locomotion->Move_To(Coord(jam_goal));
	jam_unit->TarCom = distant_enemy;
	jam_unit->TryTryAgain = 7;
	jam_unit->Path[0] = FACING_E; // Points into jam_block (MOVE_NO), triggering IsJamRepath -> SmoothJamMaxNodes=4096.
	jam_unit->Path[1] = FACING_NONE;
	jam_unit->PathDelay = CDTimerClass<FrameTimerClass>(0);
	Map[jam_start].OccupierPtr = jam_unit;
	Map[jam_start].Flag.Occupy.Vehicle = true;
	Logic.Add(jam_unit);

	TEST_CHECK(jam_unit->Is_In_Same_Zone(Coord(jam_goal)),
		"Inside and outside of plugged 74x74 pocket share the same static MZone");

	MTPathfinder::Set_Smooth_Path_Quota(256);
	MTPathfinder::Set_Smooth_Jam_Max_Nodes(4096);
	MTPathfinder::Reset_Stats();

	MTPathfinder::Precompute_Tick_Paths(Logic);
	TEST_CHECK(MTPathfinder::Stat_Smooth_Jam_Capped_Count() == 1,
		"SmoothJamMaxNodes=4096 caps jammed search expanding > 4096 interior cells");

	jam_unit->Locomotion->Process();
	MTPathfinder::End_Tick();

	int const expected_jam_delay = static_cast<int>(local_rules.PathDelay * TICKS_PER_MINUTE);
	TEST_CHECK(static_cast<int>(jam_unit->PathDelay) == expected_jam_delay
		&& expected_jam_delay >= 10
		&& jam_unit->NavCom == &Map[jam_goal]
		&& jam_unit->TarCom == distant_enemy
		&& jam_unit->TryTryAgain == 7
		&& Coord(jam_unit->Locomotion->Destination()) != COORD_NONE
		&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
		"JamCapped sets Rule->PathDelay backoff without wiping NavCom, TarCom, TryTryAgain, or DestinationCoord");

	Map[doorway].OccupierPtr = nullptr;
	Map[jam_start].OccupierPtr = nullptr;
	Map[jam_start].Flag.Occupy.Vehicle = false;
	Logic.Clear();
	for (Cell const & c : playable) {
		Map[c].Land = LAND_CLEAR;
		Map[c].OccupierPtr = nullptr;
		Map[c].Flag.Composite = 0;
	}
	Rebuild_Smooth_Test_Zones();

	// Part C: Reentrant HoverLocomotionClass 1-cell destination redirect onto a building consumes entry once with 0 serial fallbacks.
	{
		int const saved_game_active = GameActive;
		GameActive = 1;
		Cell const hover_start = origin + Cell(10, 4);
		Cell const bldg_goal = origin + Cell(12, 4);
		BuildingTypeClass * dest_btype = arena.Alloc<BuildingTypeClass>();
		BuildingClass * dest_bldg = arena.Alloc<BuildingClass>();
		dest_bldg->ID = 9877;
		dest_bldg->AbstractFlags = 3;
		dest_bldg->Class = dest_btype;
		dest_bldg->House = house0;
		dest_bldg->IsActive = true;
		dest_bldg->IsDown = true;
		dest_bldg->Position = Coord(bldg_goal);
		Map[bldg_goal].Land = LAND_ROCK;
		Map[bldg_goal].OccupierPtr = dest_bldg;
		Map[bldg_goal].Flag.Occupy.Building = true;

		UnitClass * hover_redir = arena.Make_Unit_With_Loco<HoverLocomotionClass>(hover_type, house0, 8802, hover_start);
		hover_redir->NavCom = &Map[bldg_goal];
		hover_redir->Locomotion->Power_Off();
		hover_redir->Locomotion->Move_To(Coord(bldg_goal));
		hover_redir->Locomotion->Power_On();
		hover_redir->PathDelay = CDTimerClass<FrameTimerClass>(0);
		Map[hover_start].OccupierPtr = hover_redir;
		Map[hover_start].Flag.Occupy.Vehicle = true;
		Logic.Add(hover_redir);

		MTPathfinder::Reset_Stats();
		MTPathfinder::Precompute_Tick_Paths(Logic);
		hover_redir->Locomotion->Process();
		MTPathfinder::End_Tick();

		TEST_CHECK(MTPathfinder::Stat_Cache_Hit_Count() == 1
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0
			&& Coord(hover_redir->Locomotion->Destination()).As_Cell() != bldg_goal
			&& Coord(hover_redir->Locomotion->Head_To_Coord()).As_Cell() != hover_start,
			"HoverLocomotionClass reentrant redirect consumes precomputed entry once with 0 serial fallbacks");

		Map[bldg_goal].Land = LAND_CLEAR;
		Map[bldg_goal].OccupierPtr = nullptr;
		Map[bldg_goal].Flag.Occupy.Building = false;
		Map[hover_start].OccupierPtr = nullptr;
		Map[hover_start].Flag.Occupy.Vehicle = false;
		Logic.Clear();
		GameActive = saved_game_active;
	}

	TacticalMap = saved_tactical;
	PlayerPtr = saved_player;
	Scen = nullptr;
	Rule = nullptr;
	std::printf("  PASS\n");
	return true;
}

bool Test_Smooth_Scale_400_Unit_MultiTick_Worker_Determinism(void)
{
	std::printf("[TEST 6] SmoothScaleMode 400-unit 2-house congestion & cluster determinism (1 vs 4 vs 8 workers)...\n");
	SmoothConfigResetScope reset_guard;
	SmoothConfigResetScope::Clear_Smooth_Env();

	struct UnitTickDigest {
		Coord Pos{0, 0, 0};
		Coord HeadTo{0, 0, 0};
		Coord Dest{0, 0, 0};
		int FacingRaw{0};
		int Delay{0};
		int Retries{0};
		std::array<FacingType, CONQUER_PATH_MAX> PathMoves{};

		bool operator==(UnitTickDigest const & o) const
		{
			return Pos == o.Pos && HeadTo == o.HeadTo && Dest == o.Dest && FacingRaw == o.FacingRaw
				&& Delay == o.Delay && Retries == o.Retries && PathMoves == o.PathMoves;
		}
	};

	struct Sim400Result {
		std::vector<UnitTickDigest> FinalUnits;
		int CursorH0{0};
		int CursorH1{0};
		int StartCursor{0};
		std::uint64_t SmoothBatch{0};
		std::uint64_t SmoothDeferred{0};
		std::uint64_t SmoothJam{0};
		std::uint64_t SmoothSerialFallback{0};
		std::uint64_t SmoothHits{0};
		std::uint64_t FlowClusters{0};
		std::uint64_t FlowSolved{0};
		std::uint64_t FlowNodes{0};
		Random2Class FinalRNG{0};
	};

	auto run_400_scenario = [&](int workers, Sim400Result & out) -> bool {
		RulesClass local_rules(NoInitClass{});
		std::memset(&local_rules, 0, sizeof(local_rules));
		local_rules.CloseEnoughDistance = 256;
		local_rules.PathDelay = 0.016;
		local_rules.BlockagePathDelay = 0;
		local_rules.HoverBob = 0.04;
		local_rules.HoverHeight = 50;
		local_rules.HoverDampen = 0.4;
		local_rules.Gravity = 3;
		Rule = &local_rules;

		ScenarioClass local_scen(NoInitClass{});
		std::memset(&local_scen, 0, sizeof(local_scen));
		local_scen.RandomNumber = Random2Class(77777);
		Scen = &local_scen;
		Frame = 100;

		Session.Type = GAME_NORMAL;
		Session.Play = false;
		Session.Record = false;

		for (int l = 0; l < LAND_COUNT; ++l) {
			for (int s = 0; s < SPEED_COUNT; ++s) {
				Ground[l].Cost[s] = 1.0f;
			}
		}
		for (int s = 0; s < SPEED_COUNT; ++s) {
			Ground[LAND_ROCK].Cost[s] = 0.0f;
			Ground[LAND_WATER].Cost[s] = 0.0f;
		}

		Map.MapClass::One_Time();
		Map.Set_Map_Dimensions(Rect(0, 0, 108, 108), true, 0, false);
		Map.LocalRect = Rect(2, 2, 104, 100);
		Map.Fresh_Map();

		std::vector<Cell> playable;
		for (int y = 0; y < MAP_CELL_H; ++y) {
			for (int x = 0; x < MAP_CELL_W; ++x) {
				CellClass * c = Map.Array[x + y * MAP_CELL_W];
				if (c != nullptr) {
					c->IsPredictedPath = false;
					c->Land = LAND_CLEAR;
					c->Passability = PASSABLE_LAND;
					if (Map.In_Local_Radar(c->CellID, true)) {
						playable.push_back(c->CellID);
					}
				}
			}
		}

		Cell origin = CELL_NONE;
		for (Cell const & c : playable) {
			if ((c.X & 7) == 0 && (c.Y & 7) == 0
				&& Map.In_Local_Radar(c + Cell(52, 0), true)
				&& Map.In_Local_Radar(c + Cell(0, 48), true)
				&& Map.In_Local_Radar(c + Cell(52, 48), true)) {
				origin = c;
				break;
			}
		}
		TEST_CHECK(origin != CELL_NONE, "Found 52x48 playable arena for 400-unit scenario");

		// Stamp deterministic rock baffles with multi-cell choke corridors across the 52x48 battlefield.
		for (int dy = 2; dy <= 45; ++dy) {
			if ((dy % 9) < 5) {
				Map[origin + Cell(18, dy)].Land = LAND_ROCK;
			}
			if (((dy + 4) % 9) < 5) {
				Map[origin + Cell(32, dy)].Land = LAND_ROCK;
			}
		}
		Rebuild_Smooth_Test_Zones();

		SmoothScaleArena arena;
		Tactical * saved_tactical = TacticalMap;
		HouseClass * saved_player = PlayerPtr;
		TacticalMap = arena.Alloc<Tactical>();

		HouseClass * h0 = arena.Alloc<HouseClass>();
		h0->Class = arena.Alloc<HouseTypeClass>();
		h0->HeapID = static_cast<HousesType>(0);

		HouseClass * h1 = arena.Alloc<HouseClass>();
		h1->Class = arena.Alloc<HouseTypeClass>();
		h1->HeapID = static_cast<HousesType>(1);
		PlayerPtr = h0;

		UnitTypeClass * tank_type = arena.Alloc<UnitTypeClass>();
		tank_type->MaxStrength = 400;
		tank_type->Speed = SPEED_TRACK;
		tank_type->MZone = MZONE_NORMAL;
		tank_type->MovementRestrictedTo = LAND_NONE;
		tank_type->MaxSpeed = static_cast<MPHType>(24);
		tank_type->ROT = 8;

		InfantryTypeClass * inf_type = arena.Alloc<InfantryTypeClass>();
		inf_type->MaxStrength = 100;
		inf_type->Speed = SPEED_FOOT;
		inf_type->MZone = MZONE_INFANTRY;
		inf_type->MaxSpeed = static_cast<MPHType>(12);
		inf_type->ROT = 8;
		inf_type->DoControls = arena.Alloc<SequenceStruct>();

		Logic.Clear();
		std::vector<FootClass *> movers;
		movers.reserve(400);

		// Spawn 400 movers (200 House 0 on west side heading east, 200 House 1 on east side heading west):
		// 300 UnitClass (DriveLocomotionClass) + 100 InfantryClass (WalkLocomotionClass).
		for (int i = 0; i < 400; ++i) {
			int const house_idx = i & 1;
			HouseClass * owner = (house_idx == 0) ? h0 : h1;
			int const local = i >> 1; // 0..199 per house
			int const col_offset = local / 40; // 0..4
			int const row_offset = local % 40; // 0..39
			Cell const start = (house_idx == 0)
				? (origin + Cell(2 + col_offset * 2, 4 + row_offset))
				: (origin + Cell(48 - col_offset * 2, 4 + row_offset));

			Cell goal;
			if (local < 120) {
				// Clustered rally targets: 6 clusters of >= 20 units (activating MTFlowField in parallel).
				int const cluster_slot = local / 30; // 0..3
				Cell const sector_base = (house_idx == 0)
					? (origin + Cell(40, 8 + cluster_slot * 8))
					: (origin + Cell(8, 8 + cluster_slot * 8));
				goal = sector_base + Cell(1 + (local % 6), 1 + ((local / 6) % 5));
			} else {
				// Scattered individual targets (< 8 per sector, activating MTPathQueue parallel A*).
				int const s_idx = local - 120; // 0..79
				goal = (house_idx == 0)
					? (origin + Cell(22 + (s_idx % 8) * 3, 2 + ((s_idx * 5) % 42)))
					: (origin + Cell(12 + (s_idx % 8) * 3, 3 + ((s_idx * 5) % 42)));
				if (Map[goal].Land == LAND_ROCK) {
					goal = goal + Cell(1, 0);
				}
			}

			bool const is_inf = (i % 4) == 3;
			FootClass * f = nullptr;
			if (is_inf) {
				f = arena.Make_Infantry_Walker(inf_type, owner, 10000 + i, start);
				f->Set_Occupy_Bit(Coord(start));
			} else {
				f = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, owner, 10000 + i, start);
				Map[start].OccupierPtr = f;
				Map[start].Flag.Occupy.Vehicle = true;
			}
			f->NavCom = &Map[goal];
			f->Locomotion->Move_To(Coord(goal));
			f->IsNewNavCom = (local % 25) == 0;
			f->PathDelay = CDTimerClass<FrameTimerClass>(0);
			Logic.Add(f);
			movers.push_back(f);
		}

		MTRuntime::Configure(workers, false, true);
		Perturb_Worker_Float_Controls(workers, true);

		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(128);
		MTPathfinder::Set_Smooth_Jam_Max_Nodes(4096);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(true);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();
		MTFlowField::Reset_Stats();

		for (int tick = 0; tick < 10; ++tick) {
			++Frame;
			MTPathfinder::Precompute_Tick_Paths(Logic);
			for (FootClass * f : movers) {
				f->Locomotion->Process();
			}
			MTPathfinder::End_Tick();
		}

		Perturb_Worker_Float_Controls(workers, false);

		out.FinalUnits.resize(movers.size());
		for (std::size_t i = 0; i < movers.size(); ++i) {
			FootClass * f = movers[i];
			UnitTickDigest d{};
			d.Pos = f->PositionCoord;
			d.HeadTo = Coord(f->Locomotion->Head_To_Coord());
			d.Dest = Coord(f->Locomotion->Destination());
			d.FacingRaw = f->PrimaryFacing.Current().Facing;
			d.Delay = static_cast<int>(f->PathDelay);
			d.Retries = f->TryTryAgain;
			std::copy(std::begin(f->Path), std::end(f->Path), d.PathMoves.begin());
			out.FinalUnits[i] = d;
		}
		out.CursorH0 = MTPathfinder::Smooth_House_Rotation_Cursor(0);
		out.CursorH1 = MTPathfinder::Smooth_House_Rotation_Cursor(1);
		out.StartCursor = MTPathfinder::Smooth_House_Start_Cursor();
		out.SmoothBatch = MTPathfinder::Stat_Smooth_Batch_Count();
		out.SmoothDeferred = MTPathfinder::Stat_Smooth_Deferred_Count();
		out.SmoothJam = MTPathfinder::Stat_Smooth_Jam_Capped_Count();
		out.SmoothSerialFallback = MTPathfinder::Stat_Smooth_Serial_Fallback_Count();
		out.SmoothHits = MTPathfinder::Stat_Cache_Hit_Count();
		out.FlowClusters = MTFlowField::Stat_Clusters_Built();
		out.FlowSolved = MTFlowField::Stat_Requests_Solved();
		out.FlowNodes = MTFlowField::Stat_Nodes_Settled();
		out.FinalRNG = Scen->RandomNumber;

		Logic.Clear();
		for (Cell const & c : playable) {
			Map[c].OccupierPtr = nullptr;
			Map[c].Flag.Composite = 0;
		}
		TacticalMap = saved_tactical;
		PlayerPtr = saved_player;
		Scen = nullptr;
		Rule = nullptr;
		return true;
	};

	Sim400Result r1, r4, r8;
	TEST_CHECK(run_400_scenario(1, r1), "1-worker 400-unit SmoothScaleMode simulation completed");
	TEST_CHECK(run_400_scenario(4, r4), "4-worker 400-unit SmoothScaleMode simulation completed");
	TEST_CHECK(run_400_scenario(8, r8), "8-worker 400-unit SmoothScaleMode simulation completed");

	TEST_CHECK(r1.SmoothSerialFallback == 0 && r4.SmoothSerialFallback == 0 && r8.SmoothSerialFallback == 0,
		"400-unit 10-tick congestion scenario executed with 0 serial A* fallbacks");
	TEST_CHECK(r1.SmoothBatch >= 400 && r1.SmoothDeferred > 0 && r1.FlowClusters > 0 && r1.FlowSolved >= 100,
		"Both MTPathQueue parallel A* and MTFlowField clusters actively solved paths under quota deferral");

	TEST_CHECK(r1.FinalUnits == r4.FinalUnits && r1.FinalUnits == r8.FinalUnits,
		"All 400 unit coordinates, paths, facings, delays, and retry counters are bit-identical across 1/4/8 workers");
	TEST_CHECK(r1.CursorH0 == r4.CursorH0 && r1.CursorH0 == r8.CursorH0
		&& r1.CursorH1 == r4.CursorH1 && r1.CursorH1 == r8.CursorH1
		&& r1.StartCursor == r4.StartCursor && r1.StartCursor == r8.StartCursor,
		"Per-house rotation cursors and house start cursor are bit-identical across 1/4/8 workers");
	TEST_CHECK(r1.SmoothBatch == r4.SmoothBatch && r1.SmoothBatch == r8.SmoothBatch
		&& r1.SmoothDeferred == r4.SmoothDeferred && r1.SmoothDeferred == r8.SmoothDeferred
		&& r1.SmoothJam == r4.SmoothJam && r1.SmoothJam == r8.SmoothJam
		&& r1.SmoothHits == r4.SmoothHits && r1.SmoothHits == r8.SmoothHits
		&& r1.FlowClusters == r4.FlowClusters && r1.FlowClusters == r8.FlowClusters
		&& r1.FlowSolved == r4.FlowSolved && r1.FlowSolved == r8.FlowSolved
		&& r1.FlowNodes == r4.FlowNodes && r1.FlowNodes == r8.FlowNodes,
		"MTPathQueue and MTFlowField batch/cluster/node counters are bit-identical across 1/4/8 workers");
	TEST_CHECK(PathRNG::Same(r1.FinalRNG, r4.FinalRNG) && PathRNG::Same(r1.FinalRNG, r8.FinalRNG),
		"Scenario RNG state is bit-identical across 1, 4, and 8 workers");

	std::printf("  PASS (batch=%llu deferred=%llu flow_clusters=%llu flow_solved=%llu serial_fallbacks=0)\n",
		static_cast<unsigned long long>(r1.SmoothBatch),
		static_cast<unsigned long long>(r1.SmoothDeferred),
		static_cast<unsigned long long>(r1.FlowClusters),
		static_cast<unsigned long long>(r1.FlowSolved));
	return true;
}

bool Test_Smooth_FlowField_EndToEnd_Parity_And_Fallback(void)
{
	std::printf("[TEST 7] End-to-end MTFlowField passability parity, bridge/wall fallback to A*, and zero oscillation...\n");
	SmoothConfigResetScope reset_guard;
	SmoothConfigResetScope::Clear_Smooth_Env();

	RulesClass local_rules(NoInitClass{});
	std::memset(&local_rules, 0, sizeof(local_rules));
	local_rules.CloseEnoughDistance = 256;
	local_rules.PathDelay = 0.016;
	local_rules.BlockagePathDelay = 0;
	Rule = &local_rules;

	ScenarioClass local_scen(NoInitClass{});
	std::memset(&local_scen, 0, sizeof(local_scen));
	Scen = &local_scen;
	Frame = 200;

	Session.Type = GAME_NORMAL;
	Session.Play = false;
	Session.Record = false;

	for (int l = 0; l < LAND_COUNT; ++l) {
		for (int s = 0; s < SPEED_COUNT; ++s) {
			Ground[l].Cost[s] = 1.0f;
		}
	}
	for (int s = 0; s < SPEED_COUNT; ++s) {
		Ground[LAND_ROCK].Cost[s] = 0.0f;
		Ground[LAND_WALL].Cost[s] = 1.0f;
		Ground[LAND_WATER].Cost[s] = 0.0f;
	}

	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 96, 96), true, 0, false);
	Map.LocalRect = Rect(2, 2, 92, 88);
	Map.Fresh_Map();

	std::vector<Cell> playable;
	for (int y = 0; y < MAP_CELL_H; ++y) {
		for (int x = 0; x < MAP_CELL_W; ++x) {
			CellClass * c = Map.Array[x + y * MAP_CELL_W];
			if (c != nullptr) {
				c->IsPredictedPath = false;
				c->Land = LAND_CLEAR;
				c->Passability = PASSABLE_LAND;
				if (Map.In_Local_Radar(c->CellID, true)) {
					playable.push_back(c->CellID);
				}
			}
		}
	}

	Cell origin = CELL_NONE;
	for (Cell const & c : playable) {
		if ((c.X & 7) == 0 && (c.Y & 7) == 0
			&& Map.In_Local_Radar(c + Cell(36, 0), true)
			&& Map.In_Local_Radar(c + Cell(0, 28), true)
			&& Map.In_Local_Radar(c + Cell(36, 28), true)) {
			origin = c;
			break;
		}
	}
	TEST_CHECK(origin != CELL_NONE, "Found 36x28 playable region for end-to-end flow-field parity");

	SmoothScaleArena arena;
	Tactical * saved_tactical = TacticalMap;
	HouseClass * saved_player = PlayerPtr;
	TacticalMap = arena.Alloc<Tactical>();

	HouseClass * house0 = arena.Alloc<HouseClass>();
	house0->Class = arena.Alloc<HouseTypeClass>();
	house0->HeapID = static_cast<HousesType>(0);
	PlayerPtr = house0;

	UnitTypeClass * crusher_type = arena.Alloc<UnitTypeClass>();
	crusher_type->MaxStrength = 450;
	crusher_type->Speed = SPEED_TRACK;
	crusher_type->MZone = MZONE_CRUSHER;
	crusher_type->IsCrusher = true;
	crusher_type->MovementRestrictedTo = LAND_NONE;
	crusher_type->MaxSpeed = static_cast<MPHType>(24);
	crusher_type->ROT = 8;

	int const saved_overlays = OverlayTypes.Count();
	OverlayTypeClass * hard_wall = arena.Alloc<OverlayTypeClass>();
	hard_wall->IsWall = true;
	hard_wall->IsCrushable = false;
	hard_wall->DamageLevels = 2;
	OverlayTypes.Add(hard_wall);
	OverlayType const hard_wall_id = static_cast<OverlayType>(OverlayTypes.Count() - 1);

	// 1. End-to-end MTPathQueue + MTFlowField bridge fallback vs pure ground solve in one tick:
	// Water channel x = 12 (y = 0..24) with traversable high bridge at (12, 10) and distant detour at y > 24.
	for (int y = 0; y <= 24; ++y) {
		Map[origin + Cell(12, y)].Land = LAND_WATER;
	}
	{
		CellClass & br = Map[origin + Cell(12, 10)];
		br.IsUnderBridge = true;
		br.IsBridgeTraversable = true;
		br.Height = static_cast<char>(br.Height - BRIDGE_CELL_HEIGHT);
	}
	// Raised plateau on east side x = 20..22, y = 4..16 with ramp only at y = 10 and uncrushable wall at (24, 10).
	for (int y = 4; y <= 16; ++y) {
		for (int x = 20; x <= 22; ++x) {
			Map[origin + Cell(x, y)].Height = 1;
			Map[origin + Cell(x, y)].Ramp = 0;
		}
	}
	Map[origin + Cell(19, 10)].Ramp = 1;
	Map[origin + Cell(20, 10)].Ramp = 1;
	Map[origin + Cell(22, 10)].Ramp = 1;
	Map[origin + Cell(23, 10)].Ramp = 1;
	Map[origin + Cell(24, 10)].Overlay = hard_wall_id;
	Map[origin + Cell(24, 10)].Land = LAND_WALL;
	Rebuild_Smooth_Test_Zones();

	Cell const rally_goal = origin + Cell(17, 10);
	Logic.Clear();
	std::vector<UnitClass *> west_squad;
	std::vector<UnitClass *> east_squad;

	// 8 west-bank units must cross the high bridge (FLOW_FLAG_USES_SPECIAL -> clean fallback to MTPathQueue A*!).
	// 8 east-bank units climb/descend the plateau ramp around the uncrushable wall (pure ground MTFlowField!).
	for (int i = 0; i < 8; ++i) {
		Cell const w_src = origin + Cell(3 + (i % 2) * 2, 7 + (i / 2) * 2);
		UnitClass * wu = arena.Make_Unit_With_Loco<DriveLocomotionClass>(crusher_type, house0, 9100 + i, w_src);
		wu->NavCom = &Map[rally_goal];
		wu->Locomotion->Move_To(Coord(rally_goal));
		Map[w_src].OccupierPtr = wu;
		Map[w_src].Flag.Occupy.Vehicle = true;
		Logic.Add(wu);
		west_squad.push_back(wu);

		Cell const e_src = origin + Cell(26 + (i % 2) * 2, 7 + (i / 2) * 2);
		UnitClass * eu = arena.Make_Unit_With_Loco<DriveLocomotionClass>(crusher_type, house0, 9200 + i, e_src);
		eu->NavCom = &Map[rally_goal];
		eu->Locomotion->Move_To(Coord(rally_goal));
		Map[e_src].OccupierPtr = eu;
		Map[e_src].Flag.Occupy.Vehicle = true;
		Logic.Add(eu);
		east_squad.push_back(eu);
	}

	MTRuntime::Configure(4, false, true);
	MTPathfinder::Set_Smooth_Scale_Mode(true);
	MTPathfinder::Set_Smooth_Path_Quota(256);
	MTPathfinder::Set_Smooth_Flow_Field_Enabled(true);
	MTPathfinder::Reset_Stats();
	MTFlowField::Reset_Stats();

	MTPathfinder::Precompute_Tick_Paths(Logic);
	TEST_CHECK(MTFlowField::Stat_Clusters_Built() == 1
		&& MTFlowField::Stat_Fallback_Special() == 8
		&& MTFlowField::Stat_Requests_Solved() == 8,
		"Bridge-crossing half falls back via FLOW_FLAG_USES_SPECIAL while ramp-climbing half solves via MTFlowField");

	for (UnitClass * u : west_squad) {
		TEST_CHECK(u->Basic_Path(rally_goal) && u->Path[0] != FACING_NONE,
			"Bridge-fallback units still receive precomputed A* paths from MTPathQueue Step 3");
	}
	for (UnitClass * u : east_squad) {
		TEST_CHECK(u->Basic_Path(rally_goal) && u->Path[0] != FACING_NONE,
			"Ramp-climbing units consume precomputed MTFlowField paths satisfying Can_Enter_Cell");
		Cell cur = u->Get_Cell();
		for (int s = 0; s < CONQUER_PATH_MAX && u->Path[s] != FACING_NONE; ++s) {
			FacingType const dir = u->Path[s];
			Cell const nxt = Adjacent_Cell(cur, dir);
			MoveType const mv = u->Can_Enter_Cell(&Map[nxt], dir, Map[cur].Height, nullptr, false);
			TEST_CHECK(mv == MOVE_OK || mv == MOVE_MOVING_BLOCK || mv == MOVE_TEMP,
				"Every consumed MTFlowField step satisfies Can_Enter_Cell across ramps, cliffs, and walls");
			cur = nxt;
		}
	}
	MTPathfinder::End_Tick();
	TEST_CHECK(MTPathfinder::Stat_Cache_Hit_Count() == 16
		&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
		"All 16 requests (8 MTFlowField + 8 bridge-fallback MTPathQueue A*) hit frame-start batch with 0 serial fallbacks");

	while (OverlayTypes.Count() > saved_overlays) {
		OverlayTypes.Delete_Index(OverlayTypes.Count() - 1);
	}
	Logic.Clear();
	for (Cell const & c : playable) {
		Map[c].OccupierPtr = nullptr;
		Map[c].Flag.Composite = 0;
	}
	TacticalMap = saved_tactical;
	PlayerPtr = saved_player;
	Scen = nullptr;
	Rule = nullptr;
	std::printf("  PASS\n");
	return true;
}

struct SmoothCallbackRecorder {
	std::thread::id SimThread{};
	std::atomic<int> WorkerThreadCalls{0};
	std::mutex OrderMutex;
	std::vector<int> CallOrder;

	void Record(int tag)
	{
		if (std::this_thread::get_id() != SimThread || MTRuntime::In_Parallel_Region()) {
			WorkerThreadCalls.fetch_add(1, std::memory_order_relaxed);
		}
		std::lock_guard<std::mutex> lock(OrderMutex);
		if (CallOrder.empty() || CallOrder.back() != tag) {
			CallOrder.push_back(tag);
		}
	}
};

class CallbackProbeUnit final : public UnitClass
{
public:
	SmoothCallbackRecorder * Recorder{nullptr};
	int ProbeTag{0};

	explicit CallbackProbeUnit(NoInitClass const & x) : UnitClass(x) {}

	Coord Center_Coord(void) const override
	{
		if (Recorder != nullptr) {
			Recorder->Record(ProbeTag);
		}
		return UnitClass::Center_Coord();
	}

	RTTIType Fetch_RTTI(void) const override
	{
		if (Recorder != nullptr) {
			Recorder->Record(ProbeTag);
		}
		return UnitClass::Fetch_RTTI();
	}
};

class CallbackProbeBuilding final : public BuildingClass
{
public:
	SmoothCallbackRecorder * Recorder{nullptr};
	int ProbeTag{0};

	explicit CallbackProbeBuilding(NoInitClass const & x) : BuildingClass(x) {}

	RTTIType Fetch_RTTI(void) const override
	{
		if (Recorder != nullptr) {
			Recorder->Record(ProbeTag);
		}
		return BuildingClass::Fetch_RTTI();
	}
};

bool Test_Smooth_Scale_Review_Regressions(void)
{
	std::printf("[TEST 8] SmoothScaleMode map-edge parity, cluster stability, callback isolation, reset, and stale-negative safety...\n");
	SmoothConfigResetScope reset_guard;
	SmoothConfigResetScope::Clear_Smooth_Env();

	RulesClass local_rules(NoInitClass{});
	std::memset(&local_rules, 0, sizeof(local_rules));
	local_rules.CloseEnoughDistance = 256;
	local_rules.StrayDistance = 512;
	local_rules.RelaxedStray = 512;
	local_rules.PathDelay = 0.016;
	local_rules.BlockagePathDelay = 0;
	local_rules.HoverBob = 0.04;
	local_rules.HoverHeight = 50;
	local_rules.HoverDampen = 0.4;
	local_rules.Gravity = 3;
	Rule = &local_rules;

	ScenarioClass local_scen(NoInitClass{});
	std::memset(&local_scen, 0, sizeof(local_scen));
	Scen = &local_scen;
	Frame = 300;
	Session.Type = GAME_NORMAL;
	Session.Play = false;
	Session.Record = false;

	for (int l = 0; l < LAND_COUNT; ++l) {
		for (int s = 0; s < SPEED_COUNT; ++s) {
			Ground[l].Cost[s] = 1.0f;
		}
	}
	for (int s = 0; s < SPEED_COUNT; ++s) {
		Ground[LAND_ROCK].Cost[s] = 0.0f;
		Ground[LAND_WATER].Cost[s] = 0.0f;
	}

	Map.MapClass::One_Time();
	Map.Set_Map_Dimensions(Rect(0, 0, 64, 64), true, 0, false);
	Map.LocalRect = Rect(2, 2, 60, 56);
	Map.Fresh_Map();

	std::vector<Cell> playable;
	for (int y = 0; y < MAP_CELL_H; ++y) {
		for (int x = 0; x < MAP_CELL_W; ++x) {
			CellClass * c = Map.Array[x + y * MAP_CELL_W];
			if (c != nullptr) {
				c->IsPredictedPath = false;
				c->Land = LAND_CLEAR;
				c->Passability = PASSABLE_LAND;
				if (Map.In_Local_Radar(c->CellID, true)) {
					playable.push_back(c->CellID);
				}
			}
		}
	}
	Rebuild_Smooth_Test_Zones();

	Cell origin = CELL_NONE;
	for (Cell const & c : playable) {
		if ((c.X & 7) == 0 && (c.Y & 7) == 0
			&& Map.In_Local_Radar(c + Cell(36, 0), true)
			&& Map.In_Local_Radar(c + Cell(0, 28), true)
			&& Map.In_Local_Radar(c + Cell(36, 28), true)) {
			origin = c;
			break;
		}
	}
	TEST_CHECK(origin != CELL_NONE, "Allocated 36x28 playable region for regression suite");

	SmoothCallbackRecorder recorder;
	SmoothScaleArena arena;
	Tactical * saved_tactical = TacticalMap;
	HouseClass * saved_player = PlayerPtr;
	TacticalMap = arena.Alloc<Tactical>();

	HouseClass * h0 = arena.Alloc<HouseClass>();
	h0->Class = arena.Alloc<HouseTypeClass>();
	h0->HeapID = static_cast<HousesType>(0);

	HouseClass * h1 = arena.Alloc<HouseClass>();
	h1->Class = arena.Alloc<HouseTypeClass>();
	h1->HeapID = static_cast<HousesType>(1);
	PlayerPtr = h0;

	HouseClass * enemy_house = arena.Alloc<HouseClass>();
	enemy_house->Class = arena.Alloc<HouseTypeClass>();
	enemy_house->HeapID = static_cast<HousesType>(2);

	UnitTypeClass * tank_type = arena.Alloc<UnitTypeClass>();
	tank_type->MaxStrength = 400;
	tank_type->Speed = SPEED_TRACK;
	tank_type->MZone = MZONE_NORMAL;
	tank_type->MovementRestrictedTo = LAND_NONE;
	tank_type->MaxSpeed = static_cast<MPHType>(24);
	tank_type->ROT = 8;

	InfantryTypeClass * inf_type = arena.Alloc<InfantryTypeClass>();
	inf_type->MaxStrength = 100;
	inf_type->Speed = SPEED_FOOT;
	inf_type->MZone = MZONE_INFANTRY;
	inf_type->MaxSpeed = static_cast<MPHType>(12);
	inf_type->ROT = 8;
	inf_type->DoControls = arena.Alloc<SequenceStruct>();

	auto clear_map_state = [&]() {
		Logic.Clear();
		for (Cell const & c : playable) {
			Map[c].OccupierPtr = nullptr;
			Map[c].BridgeOccupierPtr = nullptr;
			Map[c].Flag.Composite = 0;
			Map[c].AdjacentObjectCount = 0;
			Map[c].Land = LAND_CLEAR;
			Map[c].Overlay = OVERLAY_NONE;
		}
	};

	// 8A: Map-edge off-map probe (UsedInvalidCell) produces identical paths across 1, 4, and 8 workers.
	{
		Cell const unalloc_cell = origin + Cell(3, 4);
		Cell const edge_cell = origin + Cell(4, 4);
		Cell const interior_neighbor = origin + Cell(5, 4);
		Cell const mover_src = origin + Cell(6, 4);
		int const unalloc_idx = unalloc_cell.X + unalloc_cell.Y * MAP_CELL_W;
		CellClass * const saved_slot = Map.Array[unalloc_idx];
		Map.Array[unalloc_idx] = nullptr;

		auto run_edge_probe = [&](int workers, std::array<FacingType, CONQUER_PATH_MAX> & out_moves, Cell & out_dest) -> bool {
			clear_map_state();
			Rebuild_Smooth_Test_Zones();

			// Stationary allied unit at edge_cell triggers Nearby_Path_Destination and AVOIDANCE_HARD 5x5 off-map probes.
			UnitClass * edge_occ = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12001, edge_cell);
			Map[edge_cell].OccupierPtr = edge_occ;
			Map[edge_cell].Flag.Occupy.Vehicle = true;

			UnitClass * mover = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12002, mover_src);
			mover->NavCom = &Map[edge_cell];
			mover->Locomotion->Move_To(Coord(edge_cell));
			Map[mover_src].OccupierPtr = mover;
			Map[mover_src].Flag.Occupy.Vehicle = true;

			// Second mover adjacent to edge_cell triggers AVOIDANCE_HARD 5x5 Find_Moving_Blocker off-map probe.
			UnitClass * block_adj = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12003, interior_neighbor);
			block_adj->NavCom = &Map[mover_src];
			block_adj->IsToPathAroundBlockage = true;
			block_adj->BlockagePathDelay = 0;
			FacingType const toward_edge = DirType().Direction(Coord(interior_neighbor), Coord(edge_cell)).As_Dir8();
			block_adj->PrimaryFacing.Set(DirType(toward_edge));
			block_adj->Path[0] = toward_edge;
			block_adj->Path[1] = FACING_NONE;
			block_adj->Locomotion->Move_To(Coord(mover_src));
			Map[interior_neighbor].OccupierPtr = block_adj;
			Map[interior_neighbor].Flag.Occupy.Vehicle = true;

			Logic.Add(mover);
			Logic.Add(block_adj);

			MTRuntime::Configure(workers, false, true);
			MTPathfinder::Set_Smooth_Scale_Mode(true);
			MTPathfinder::Set_Smooth_Path_Quota(256);
			MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
			MTPathfinder::Notify_Map_Replaced();
			MTPathfinder::Reset_Stats();

			++Frame;
			MTPathfinder::Precompute_Tick_Paths(Logic);
			TEST_CHECK(MTPathfinder::Stat_Smooth_Serial_Replay_Count() >= 1,
				"Off-map probe triggers deterministic sim-thread replay under all worker counts");
			mover->Locomotion->Process();
			block_adj->Locomotion->Process();
			MTPathfinder::End_Tick();

			TEST_CHECK(MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
				"Off-map probe replay completes with 0 intra-tick serial fallbacks");
			std::copy(std::begin(block_adj->Path), std::end(block_adj->Path), out_moves.begin());
			out_dest = Coord(mover->Locomotion->Destination()).As_Cell();
			return true;
		};

		std::array<FacingType, CONQUER_PATH_MAX> m1{}, m4{}, m8{};
		Cell d1{}, d4{}, d8{};
		bool const edge_ok = run_edge_probe(1, m1, d1) && run_edge_probe(4, m4, d4) && run_edge_probe(8, m8, d8);
		Map.Array[unalloc_idx] = saved_slot;
		TEST_CHECK(edge_ok, "Completed 1/4/8-worker map-edge invalid-cell probes");
		TEST_CHECK(m1 == m4 && m1 == m8 && d1 == d4 && d1 == d8,
			"1, 4, and 8 workers produce bit-identical redirect destinations and paths at map edges");
	}

	// 8B: Flow-cluster membership at threshold=8 stays invariant across 1/4/8 workers with an exceptional occupier.
	{
		auto run_cluster_threshold = [&](int workers, std::vector<FacingType> & first_steps) -> bool {
			clear_map_state();
			Rebuild_Smooth_Test_Zones();

			Cell const sector_base = origin + Cell(24, 8);
			Cell const tunnel_dest = sector_base + Cell(2, 2);
			UnitClass * tunnel_occ = arena.Make_Unit_With_Loco<TunnelLocomotionClass>(tank_type, h0, 12100, tunnel_dest);
			Map[tunnel_dest].OccupierPtr = tunnel_occ;
			Map[tunnel_dest].Flag.Occupy.Vehicle = true;

			std::vector<UnitClass *> cluster_units;
			for (int i = 0; i < 8; ++i) {
				Cell const src = origin + Cell(2 + (i & 1) * 2, 8 + (i >> 1) * 2);
				Cell const dst = (i == 0) ? tunnel_dest : (sector_base + Cell(1 + (i % 5), 3 + (i / 5)));
				UnitClass * u = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12110 + i, src);
				u->NavCom = &Map[dst];
				u->Locomotion->Move_To(Coord(dst));
				Map[src].OccupierPtr = u;
				Map[src].Flag.Occupy.Vehicle = true;
				Logic.Add(u);
				cluster_units.push_back(u);
			}

			MTRuntime::Configure(workers, false, true);
			MTPathfinder::Set_Smooth_Scale_Mode(true);
			MTPathfinder::Set_Smooth_Path_Quota(256);
			MTPathfinder::Set_Smooth_Flow_Field_Enabled(true);
			MTPathfinder::Notify_Map_Replaced();
			MTPathfinder::Reset_Stats();
			MTFlowField::Reset_Stats();

			++Frame;
			MTPathfinder::Precompute_Tick_Paths(Logic);
			TEST_CHECK(MTFlowField::Stat_Clusters_Built() == 1 && MTFlowField::Stat_Requests_Solved() == 8,
				"Exceptional destination resolves before clustering so all 8 requests form 1 flow cluster");
			first_steps.clear();
			for (UnitClass * u : cluster_units) {
				u->Locomotion->Process();
				first_steps.push_back(u->Path[0]);
			}
			MTPathfinder::End_Tick();
			TEST_CHECK(MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
				"8-unit exceptional-destination flow cluster consumes with 0 serial fallbacks");
			return true;
		};

		std::vector<FacingType> s1, s4, s8;
		TEST_CHECK(run_cluster_threshold(1, s1) && run_cluster_threshold(4, s4) && run_cluster_threshold(8, s8),
			"1/4/8-worker threshold-8 flow cluster runs succeeded");
		TEST_CHECK(s1 == s4 && s1 == s8,
			"Threshold-8 flow cluster membership and extracted paths match identically across 1/4/8 workers");
	}

	// 8C: Derived FootClass with stock locomotor and derived BuildingClass never invoke virtual callbacks on workers.
	{
		clear_map_state();
		Rebuild_Smooth_Test_Zones();

		recorder.SimThread = std::this_thread::get_id();

		auto & raw_u = arena.RawBlocks.emplace_back(std::make_unique<unsigned char[]>(sizeof(CallbackProbeUnit)));
		std::memset(raw_u.get(), 0, sizeof(CallbackProbeUnit));
		auto * derived_unit = ::new (raw_u.get()) CallbackProbeUnit(NoInitClass{});
		derived_unit->Recorder = &recorder;
		derived_unit->ProbeTag = 101;
		derived_unit->Class = tank_type;
		derived_unit->House = h0;
		derived_unit->ID = 12201;
		derived_unit->AbstractFlags = 7;
		derived_unit->Strength = 400;
		derived_unit->IsActive = true;
		derived_unit->IsDown = true;
		derived_unit->IsInPlayfield = true;
		derived_unit->IsOccupyingCell = true;
		derived_unit->CurrentPath = PATH_NONE;
		derived_unit->CurrentMission = MISSION_GUARD;
		derived_unit->CurrentTube = -1;
		std::fill(std::begin(derived_unit->Path), std::end(derived_unit->Path), FACING_NONE);
		auto * stock_drive = new DriveLocomotionClass;
		stock_drive->Link_To_Object(derived_unit);
		derived_unit->Locomotion = static_cast<ILocomotion *>(stock_drive);
		derived_unit->SetLinkCount(1);
		Cell const probe_u_cell = origin + Cell(6, 6);
		derived_unit->Position = Coord(probe_u_cell);
		derived_unit->NavCom = &Map[origin + Cell(2, 6)];
		derived_unit->PrimaryFacing.Set(DirType(FACING_W));
		arena.FeetToClean.push_back(derived_unit);
		Map[probe_u_cell].OccupierPtr = derived_unit;
		Map[probe_u_cell].Flag.Occupy.Vehicle = true;

		auto & raw_b = arena.RawBlocks.emplace_back(std::make_unique<unsigned char[]>(sizeof(CallbackProbeBuilding)));
		std::memset(raw_b.get(), 0, sizeof(CallbackProbeBuilding));
		auto * derived_bldg = ::new (raw_b.get()) CallbackProbeBuilding(NoInitClass{});
		derived_bldg->Recorder = &recorder;
		derived_bldg->ProbeTag = 202;
		derived_bldg->Class = arena.Alloc<BuildingTypeClass>();
		derived_bldg->House = h0;
		derived_bldg->ID = 12202;
		derived_bldg->AbstractFlags = 3;
		derived_bldg->Strength = 500;
		derived_bldg->IsActive = true;
		derived_bldg->IsDown = true;
		Cell const probe_b_cell = origin + Cell(6, 12);
		derived_bldg->Position = Coord(probe_b_cell);
		Map[probe_b_cell].OccupierPtr = derived_bldg;
		Map[probe_b_cell].Flag.Occupy.Building = true;

		// Mover 1 (ID 12210, admitted first) passes probe_u_cell (tag 101); Mover 2 (ID 12220, admitted second) passes probe_b_cell (tag 202).
		UnitClass * m_first = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12210, origin + Cell(4, 6));
		m_first->NavCom = &Map[origin + Cell(10, 6)];
		m_first->Locomotion->Move_To(Coord(origin + Cell(10, 6)));
		Map[origin + Cell(4, 6)].OccupierPtr = m_first;
		Map[origin + Cell(4, 6)].Flag.Occupy.Vehicle = true;

		UnitClass * m_second = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12220, origin + Cell(4, 12));
		m_second->NavCom = &Map[origin + Cell(10, 12)];
		m_second->Locomotion->Move_To(Coord(origin + Cell(10, 12)));
		Map[origin + Cell(4, 12)].OccupierPtr = m_second;
		Map[origin + Cell(4, 12)].Flag.Occupy.Vehicle = true;

		Logic.Add(m_first);
		Logic.Add(m_second);
		for (int extra = 0; extra < 6; ++extra) {
			Cell const es = origin + Cell(4, 16 + extra);
			Cell const eg = origin + Cell(12, 16 + extra);
			UnitClass * eu = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12230 + extra, es);
			eu->NavCom = &Map[eg];
			eu->Locomotion->Move_To(Coord(eg));
			Map[es].OccupierPtr = eu;
			Map[es].Flag.Occupy.Vehicle = true;
			Logic.Add(eu);
		}

		MTRuntime::Configure(8, false, true);
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(256);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();
		recorder.CallOrder.clear();
		recorder.WorkerThreadCalls.store(0);

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		TEST_CHECK(recorder.WorkerThreadCalls.load() == 0,
			"Zero virtual callbacks on derived FootClass or derived BuildingClass executed on worker threads");
		TEST_CHECK(MTPathfinder::Stat_Smooth_Serial_Replay_Count() >= 2,
			"Both derived-occupier searches replayed deterministically on the simulation thread");
		auto pos_101 = std::find(recorder.CallOrder.begin(), recorder.CallOrder.end(), 101);
		auto pos_202 = std::find(recorder.CallOrder.begin(), recorder.CallOrder.end(), 202);
		TEST_CHECK(pos_101 != recorder.CallOrder.end() && pos_202 != recorder.CallOrder.end() && pos_101 < pos_202,
			"Simulation-thread replay evaluated external callbacks in deterministic admission order");
		m_first->Locomotion->Process();
		m_second->Locomotion->Process();
		MTPathfinder::End_Tick();
		derived_unit->Recorder = nullptr;
		derived_bldg->Recorder = nullptr;
		TEST_CHECK(MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"Replayed derived-occupier paths consumed with 0 intra-tick serial fallbacks");
	}

	// 8D: Blocked walker facing allied TunnelLocomotionClass unit at unlimited SmoothPathQuota=0 reroutes without deferring forever.
	{
		clear_map_state();
		Rebuild_Smooth_Test_Zones();

		Cell const walk_start = origin + Cell(4, 8);
		Cell const block_cell = origin + Cell(5, 8);
		Cell const walk_goal = origin + Cell(10, 8);

		UnitClass * tunnel_ally = arena.Make_Unit_With_Loco<TunnelLocomotionClass>(tank_type, h0, 12301, block_cell);
		tunnel_ally->NavCom = &Map[origin + Cell(5, 14)];
		tunnel_ally->IsOccupyingCell = true;
		Map[block_cell].OccupierPtr = tunnel_ally;
		Map[block_cell].Flag.Occupy.Vehicle = true;

		InfantryClass * walker = arena.Make_Infantry_Walker(inf_type, h0, 12302, walk_start);
		walker->NavCom = &Map[walk_goal];
		walker->Locomotion->Move_To(Coord(walk_goal));
		walker->Path[0] = FACING_E;
		walker->Path[1] = FACING_E;
		walker->Path[2] = FACING_NONE;
		walker->IsToPathAroundBlockage = true;
		walker->BlockagePathDelay = 0;
		walker->Set_Occupy_Bit(Coord(walk_start));
		Logic.Add(walker);

		MTRuntime::Configure(4, false, true);
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(0);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		bool rerouted = false;
		for (int tick = 0; tick < 3; ++tick) {
			++Frame;
			MTPathfinder::Precompute_Tick_Paths(Logic);
			walker->Locomotion->Process();
			MTPathfinder::End_Tick();
			if (Coord(walker->Locomotion->Head_To_Coord()).As_Cell() != walk_start
				|| (walker->Path[0] != FACING_NONE && walker->Path[0] != FACING_E)) {
				rerouted = true;
				break;
			}
		}
		TEST_CHECK(rerouted && MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"Blocked walker facing allied tunnel-locomotor unit reroutes at Quota=0 without deferring forever");
	}

	// 8E: Mid-tick Search.Reset() invalidates unconsumed batch results while preserving quota deferral and house cursors.
	{
		clear_map_state();
		Rebuild_Smooth_Test_Zones();

		std::vector<UnitClass *> reset_movers;
		for (int h = 0; h < 2; ++h) {
			HouseClass * owner = (h == 0) ? h0 : h1;
			for (int k = 0; k < 12; ++k) {
				Cell const src = origin + Cell(2 + (k % 4) * 2, 4 + h * 10 + (k / 4) * 2);
				Cell const dst = src + Cell(10, 0);
				UnitClass * u = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, owner, 12400 + h * 50 + k, src);
				u->NavCom = &Map[dst];
				u->Locomotion->Move_To(Coord(dst));
				Map[src].OccupierPtr = u;
				Map[src].Flag.Occupy.Vehicle = true;
				Logic.Add(u);
				reset_movers.push_back(u);
			}
		}

		MTRuntime::Configure(4, false, true);
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(16);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		int const rot0_before = MTPathfinder::Smooth_House_Rotation_Cursor(0);
		int const rot1_before = MTPathfinder::Smooth_House_Rotation_Cursor(1);
		int const start_before = MTPathfinder::Smooth_House_Start_Cursor();
		TEST_CHECK(rot0_before > 0 && rot1_before > 0 && start_before == 1,
			"Quota=16 advanced per-house rotation cursors and house start cursor");

		// Consume 2 movers, then simulate an exploding overlay calling Search.Reset() mid-tick.
		reset_movers[0]->Locomotion->Process();
		reset_movers[1]->Locomotion->Process();
		Search.Reset();

		TEST_CHECK(MTPathfinder::Smooth_House_Rotation_Cursor(0) == rot0_before
			&& MTPathfinder::Smooth_House_Rotation_Cursor(1) == rot1_before
			&& MTPathfinder::Smooth_House_Start_Cursor() == start_before,
			"Live mid-tick Search.Reset() preserves house rotation cursors and start cursor");

		for (std::size_t idx = 2; idx < reset_movers.size(); ++idx) {
			reset_movers[idx]->Locomotion->Process();
			TEST_CHECK(static_cast<int>(reset_movers[idx]->PathDelay) == 1,
				"Remaining movers after mid-tick Search.Reset() defer cleanly with PathDelay=1");
		}
		MTPathfinder::End_Tick();
		TEST_CHECK(MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"Mid-tick Search.Reset() causes 0 synchronous Search.Find_Path fallbacks");

		MTPathfinder::Notify_Map_Replaced();
		TEST_CHECK(MTPathfinder::Smooth_House_Rotation_Cursor(0) == 0
			&& MTPathfinder::Smooth_House_Rotation_Cursor(1) == 0
			&& MTPathfinder::Smooth_House_Start_Cursor() == 0,
			"Notify_Map_Replaced() performs full cursor reset across scenarios");
	}

	// 8F: Stale frame-start negative result when blocker vacates passage mid-tick preserves Team, NavCom, and TarCom.
	{
		clear_map_state();
		Cell const room = origin + Cell(4, 4);
		for (int i = 0; i <= 6; ++i) {
			Map[room + Cell(i, 0)].Land = LAND_ROCK;
			Map[room + Cell(i, 6)].Land = LAND_ROCK;
			Map[room + Cell(0, i)].Land = LAND_ROCK;
			Map[room + Cell(6, i)].Land = LAND_ROCK;
		}
		Cell const door = room + Cell(6, 3);
		Map[door].Land = LAND_CLEAR;
		Rebuild_Smooth_Test_Zones();

		// Plug doorway with an enemy building at frame start so Can_Enter_Cell returns MOVE_NO for unarmed unit.
		BuildingClass * door_plug = arena.Alloc<BuildingClass>();
		door_plug->Class = arena.Alloc<BuildingTypeClass>();
		door_plug->House = enemy_house;
		door_plug->ID = 12500;
		door_plug->AbstractFlags = 3;
		door_plug->Strength = 300;
		door_plug->IsActive = true;
		door_plug->IsDown = true;
		door_plug->Position = Coord(door);
		Map[door].OccupierPtr = door_plug;
		Map[door].Flag.Occupy.Building = true;

		Cell const trapped_src = room + Cell(2, 3);
		Cell const outside_goal = room + Cell(10, 3);
		UnitClass * enemy_target = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, enemy_house, 12501, room + Cell(12, 3));

		ScriptClass * script = arena.Alloc<ScriptClass>();
		script->Stop_Script();
		TeamClass * team = arena.Alloc<TeamClass>();
		team->Class = arena.Alloc<TeamTypeClass>();
		team->Script = script;

		UnitClass * trapped = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12502, trapped_src);
		team->Member = trapped;
		trapped->Team = team;
		trapped->IsDroppedFromTeam = false;
		trapped->NavCom = &Map[outside_goal];
		trapped->TarCom = enemy_target;
		trapped->Locomotion->Move_To(Coord(outside_goal));
		Map[trapped_src].OccupierPtr = trapped;
		Map[trapped_src].Flag.Occupy.Vehicle = true;
		Logic.Add(trapped);

		MTRuntime::Configure(4, false, true);
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(256);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);

		// Blocker vacates the doorway mid-tick before trapped->Locomotion->Process() executes.
		Map[door].OccupierPtr = nullptr;
		Map[door].Flag.Occupy.Building = false;

		trapped->Locomotion->Process();
		MTPathfinder::End_Tick();

		TEST_CHECK(MTPathfinder::Stat_Smooth_Negative_Deferred_Count() == 1
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0
			&& static_cast<int>(trapped->PathDelay) == 1
			&& trapped->Team == team
			&& !trapped->IsDroppedFromTeam
			&& trapped->NavCom == &Map[outside_goal]
			&& trapped->TarCom == enemy_target,
			"Stale frame-start negative result defers cleanly without dropping Team or clearing NavCom/TarCom");

		// Next tick: fresh search sees the vacated doorway and drives out cleanly.
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		trapped->Locomotion->Process();
		MTPathfinder::End_Tick();
		TEST_CHECK((trapped->Path[0] != FACING_NONE || Coord(trapped->Locomotion->Head_To_Coord()).As_Cell() != trapped_src)
			&& trapped->Team == team
			&& trapped->NavCom == &Map[outside_goal]
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"Deferred unit acquires valid path through vacated doorway on the following tick");
		trapped->Team = nullptr;
	}

	// 8G: End-to-end flow extraction avoids step 4+ enemy units and hands terminal 20x20 crushable-wall routes to queue A*.
	{
		clear_map_state();
		int const saved_overlays = OverlayTypes.Count();
		auto * crush_wall = arena.Alloc<OverlayTypeClass>();
		crush_wall->IsWall = true;
		crush_wall->IsCrushable = true;
		crush_wall->DamageLevels = 1;
		OverlayTypes.Add(crush_wall);
		OverlayType const crush_wall_id = static_cast<OverlayType>(OverlayTypes.Count() - 1);

		UnitTypeClass * crusher_type = arena.Alloc<UnitTypeClass>();
		crusher_type->MaxStrength = 400;
		crusher_type->Speed = SPEED_TRACK;
		crusher_type->MZone = MZONE_CRUSHER;
		crusher_type->IsCrusher = true;
		crusher_type->MovementRestrictedTo = LAND_NONE;
		crusher_type->MaxSpeed = static_cast<MPHType>(24);
		crusher_type->ROT = 8;

		Cell const base = origin + Cell(10, 14);
		Cell const enemy_step5 = base + Cell(5, 2);
		Cell const unarmed_goal = base + Cell(15, 2);
		Cell const goal = base + Cell(20, 2);
		for (int dy = -2; dy <= 6; ++dy) {
			if (dy == 2) {
				Map[base + Cell(17, dy)].Overlay = crush_wall_id;
				Map[base + Cell(17, dy)].Land = LAND_WALL;
			} else if (dy != 3) {
				Map[base + Cell(17, dy)].Land = LAND_ROCK;
			}
		}
		Rebuild_Smooth_Test_Zones();

		UnitClass * enemy_occ = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, enemy_house, 12600, enemy_step5);
		Map[enemy_step5].OccupierPtr = enemy_occ;
		Map[enemy_step5].Flag.Occupy.Vehicle = true;

		// Stationary allied plug in the 1-row open gap makes crushing (17, 2) win specifically inside terminal 20x20 A*.
		Cell const open_gap = base + Cell(17, 3);
		UnitClass * gap_plug = arena.Make_Unit_With_Loco<DriveLocomotionClass>(crusher_type, h0, 12601, open_gap);
		Map[open_gap].OccupierPtr = gap_plug;
		Map[open_gap].Flag.Occupy.Vehicle = true;

		std::vector<UnitClass *> unarmed_squad;
		std::vector<UnitClass *> crusher_squad;
		for (int i = 0; i < 8; ++i) {
			Cell const u_src = base + Cell(static_cast<short>(i & 1), static_cast<short>(i >> 1));
			UnitClass * u = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12610 + i, u_src);
			u->NavCom = &Map[unarmed_goal];
			u->Locomotion->Move_To(Coord(unarmed_goal));
			Map[u_src].OccupierPtr = u;
			Map[u_src].Flag.Occupy.Vehicle = true;
			Logic.Add(u);
			unarmed_squad.push_back(u);

			Cell const c_src = base + Cell(static_cast<short>(8 + (i & 1)), static_cast<short>(i >> 1));
			UnitClass * c = arena.Make_Unit_With_Loco<DriveLocomotionClass>(crusher_type, h0, 12630 + i, c_src);
			c->NavCom = &Map[goal];
			c->Locomotion->Move_To(Coord(goal));
			Map[c_src].OccupierPtr = c;
			Map[c_src].Flag.Occupy.Vehicle = true;
			Logic.Add(c);
			crusher_squad.push_back(c);
		}

		MTRuntime::Configure(4, false, true);
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(0);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(true);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();
		MTFlowField::Reset_Stats();

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		for (UnitClass * u : unarmed_squad) u->Basic_Path(unarmed_goal, 0, 0);
		for (UnitClass * c : crusher_squad) c->Basic_Path(goal, 0, 0);
		MTPathfinder::End_Tick();

		TEST_CHECK(MTFlowField::Stat_Clusters_Built() == 2
			&& MTFlowField::Stat_Fallback_Special() == 8
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"End-to-end flow field builds both clusters and hands terminal crushable-wall routes to queue A*");
		for (UnitClass * u : unarmed_squad) {
			Cell cur = u->Get_Cell();
			for (int s = 0; s < CONQUER_PATH_MAX && u->Path[s] != FACING_NONE; ++s) {
				Cell const nxt = Adjacent_Cell(cur, u->Path[s]);
				TEST_CHECK(nxt != enemy_step5, "End-to-end unarmed flow path never steps onto step-5 enemy unit");
				cur = nxt;
			}
		}
		for (UnitClass * c : crusher_squad) {
			TEST_CHECK(c->Path[0] != FACING_NONE, "Crushers falling back from terminal 20x20 special cell receive valid queue A* paths");
		}

		while (OverlayTypes.Count() > saved_overlays) {
			OverlayTypes.Delete_Index(OverlayTypes.Count() - 1);
		}
	}

	// 8H: Dangling retained mover UAF guard, consumption exception safety, unrecordable negative fallback,
	// zone-splitting terrain edit order preservation, mid-tick TarCom/Mission change, bibbed east probe, and single budget.
	{
		// 8H-1: Page-guarded freed retained mover is never dereferenced when another live candidate exists.
		clear_map_state();
		Rebuild_Smooth_Test_Zones();
		void * raw_page = ::VirtualAlloc(nullptr, 65536, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
		TEST_CHECK(raw_page != nullptr, "Allocated page for dangling retained mover UAF regression");
		std::memset(raw_page, 0, sizeof(UnitClass));
		UnitClass * ephemeral = ::new (raw_page) UnitClass(NoInitClass{});
		ephemeral->Class = tank_type;
		ephemeral->House = h0;
		ephemeral->ID = 12701;
		ephemeral->AbstractFlags = 7;
		ephemeral->Strength = 400;
		ephemeral->IsActive = true;
		ephemeral->IsDown = true;
		ephemeral->IsInPlayfield = true;
		ephemeral->IsOccupyingCell = true;
		ephemeral->CurrentPath = PATH_NONE;
		ephemeral->CurrentMission = MISSION_MOVE;
		ephemeral->CurrentTube = -1;
		std::fill(std::begin(ephemeral->Path), std::end(ephemeral->Path), FACING_NONE);
		auto * eph_loco = new DriveLocomotionClass;
		eph_loco->Link_To_Object(ephemeral);
		ephemeral->Locomotion = static_cast<ILocomotion *>(eph_loco);
		ephemeral->SetLinkCount(1);
		Cell const eph_src = origin + Cell(6, 6);
		Cell const eph_dst = origin + Cell(18, 6);
		ephemeral->Position = Coord(eph_src);
		ephemeral->NavCom = &Map[eph_dst];
		ephemeral->Locomotion->Move_To(Coord(eph_dst));

		UnitClass * survivor = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12702, origin + Cell(6, 8));
		survivor->NavCom = &Map[origin + Cell(18, 8)];
		survivor->Locomotion->Move_To(Coord(origin + Cell(18, 8)));
		Map[origin + Cell(6, 8)].OccupierPtr = survivor;
		Map[origin + Cell(6, 8)].Flag.Occupy.Vehicle = true;

		MTRuntime::Configure(4, false, true);
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(16);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
		MTPathfinder::Notify_Map_Replaced();

		Logic.Add(survivor);
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		// ephemeral was not in Logic at frame start, so Basic_Path retains it in NextRetainedDeferred.
		Logic.Add(ephemeral);
		TEST_CHECK(!ephemeral->Basic_Path(eph_dst, 0, 0) && MTPathfinder::Consume_Deferred_Path(),
			"Ephemeral mover deferred and retained for next tick");
		MTPathfinder::End_Tick();

		// Destroy ephemeral, remove it from global arrays, and mark its memory PAGE_NOACCESS before next tick's admission.
		Logic.Delete(ephemeral);
		Technos.Delete(ephemeral);
		Feet.Delete(ephemeral);
		Units.Delete(ephemeral);
		ephemeral->Locomotion = nullptr;
		ephemeral->RadioLinks.Clear();
		DWORD old_prot = 0;
		BOOL const prot_ok = ::VirtualProtect(raw_page, sizeof(UnitClass), PAGE_NOACCESS, &old_prot);
		TEST_CHECK(prot_ok != FALSE, "Protected dead mover memory with PAGE_NOACCESS");

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		TEST_CHECK(survivor->Basic_Path(origin + Cell(18, 8), 0, 0),
			"Next-tick admission skips dead PAGE_NOACCESS retained mover without UAF and solves live candidate");
		MTPathfinder::End_Tick();
		::VirtualFree(raw_page, 0, MEM_RELEASE);

		// 8H-2: Tunnel-locomotor blocker entering collision scan mid-tick throws no uncaught exception on consumption.
		clear_map_state();
		Cell const pock = origin + Cell(12, 12);
		for (int dx = 0; dx <= 4; ++dx) {
			for (int dy = 0; dy <= 4; ++dy) {
				if (dx == 0 || dx == 4 || dy == 0 || dy == 4) {
					Map[pock + Cell(dx, dy)].Land = LAND_ROCK;
				}
			}
		}
		Cell const pock_door = pock + Cell(4, 2);
		Map[pock_door].Land = LAND_CLEAR;
		Rebuild_Smooth_Test_Zones();
		BuildingClass * door_plug = arena.Alloc<BuildingClass>();
		door_plug->Class = arena.Alloc<BuildingTypeClass>();
		door_plug->House = enemy_house;
		door_plug->ID = 12710;
		door_plug->AbstractFlags = 3;
		door_plug->IsActive = true;
		door_plug->IsDown = true;
		door_plug->Position = Coord(pock_door);
		Map[pock_door].OccupierPtr = door_plug;
		Map[pock_door].Flag.Occupy.Building = true;

		Cell const avoid_src = pock + Cell(1, 2);
		Cell const avoid_fwd = pock + Cell(2, 2);
		Cell const avoid_dst = pock + Cell(8, 2);
		UnitClass * avoid_mover = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12711, avoid_src);
		avoid_mover->PrimaryFacing.Set(DirType(FACING_E));
		avoid_mover->Path[0] = FACING_E;
		avoid_mover->Path[1] = FACING_NONE;
		avoid_mover->IsToPathAroundBlockage = true;
		avoid_mover->BlockagePathDelay = 0;
		avoid_mover->NavCom = &Map[avoid_dst];
		avoid_mover->Locomotion->Move_To(Coord(avoid_dst));
		Map[avoid_src].OccupierPtr = avoid_mover;
		Map[avoid_src].Flag.Occupy.Vehicle = true;

		UnitClass * init_ally = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12712, avoid_fwd);
		init_ally->NavCom = &Map[pock + Cell(2, 3)];
		init_ally->Speed = 0.5;
		Map[avoid_fwd].OccupierPtr = init_ally;
		Map[avoid_fwd].Flag.Occupy.Vehicle = true;

		UnitClass * tunnel_intruder = arena.Make_Unit_With_Loco<TunnelLocomotionClass>(tank_type, h0, 12713, pock + Cell(2, 1));

		Logic.Clear();
		Logic.Add(avoid_mover);
		MTPathfinder::Set_Smooth_Path_Quota(0);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		// Mid-tick: tunnel-locomotor unit enters avoid_fwd before consumption runs Capture_Collision_Paths.
		Map[avoid_fwd].OccupierPtr = tunnel_intruder;
		tunnel_intruder->Position = Coord(avoid_fwd);
		bool const avoid_ret = avoid_mover->Basic_Path(avoid_dst, 0, 2);
		bool const avoid_def = MTPathfinder::Consume_Deferred_Path();
		MTPathfinder::End_Tick();
		TEST_CHECK(!avoid_ret && avoid_def && MTPathfinder::Stat_Smooth_Negative_Deferred_Count() == 1,
			"Tunnel-locomotor collision intruder caught cleanly in Validate_Smooth_Negative_Deps and deferred");

		// 8H-3 & 8H-7: Unrecordable serial negative at Quota=0 uses live fallback (no PathDelay=1 livelock) + single node budget.
		Map[avoid_src].OccupierPtr = nullptr;
		Map[avoid_src].Flag.Occupy.Vehicle = false;
		UnitClass * pocket_walker = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12714, avoid_src);
		pocket_walker->NavCom = &Map[avoid_dst];
		pocket_walker->Locomotion->Move_To(Coord(avoid_dst));
		Map[avoid_src].OccupierPtr = pocket_walker;
		Map[avoid_src].Flag.Occupy.Vehicle = true;
		Map[avoid_fwd].OccupierPtr = tunnel_intruder;
		Map[avoid_fwd].Flag.Occupy.Vehicle = true;
		Logic.Clear();
		Logic.Add(pocket_walker);

		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		pocket_walker->Locomotion->Process();
		MTPathfinder::End_Tick();
		TEST_CHECK(pocket_walker->NavCom == nullptr
			&& MTPathfinder::Stat_Smooth_Negative_Deferred_Count() == 0
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 1,
			"Unrecordable serial negative routes through live fallback instead of deferring every tick");

		MTPathfinder::Reset_Stats();
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		pocket_walker->Locomotion->Process();
		MTPathfinder::End_Tick();
		TEST_CHECK(MTPathfinder::Stat_Smooth_Batch_Count() == 0 && MTPathfinder::Stat_Smooth_Deferred_Count() == 0,
			"Unrecordable serial negative terminates cleanly with zero next-tick livelock at unlimited quota");

		// Shared single node budget: ~169-cell pocket (13x13 interior) with SmoothJamMaxNodes=256 caps on single budget.
		clear_map_state();
		Cell const big_box = origin + Cell(6, 6);
		for (int dx = 0; dx <= 14; ++dx) {
			for (int dy = 0; dy <= 14; ++dy) {
				if (dx == 0 || dx == 14 || dy == 0 || dy == 14) {
					Map[big_box + Cell(dx, dy)].Land = LAND_ROCK;
				} else {
					Map[big_box + Cell(dx, dy)].AdjacentObjectCount = 1;
				}
			}
		}
		Cell const big_door = big_box + Cell(14, 7);
		Map[big_door].Land = LAND_CLEAR;
		Rebuild_Smooth_Test_Zones();
		Map[big_door].OccupierPtr = door_plug;
		Map[big_door].Flag.Occupy.Building = true;
		door_plug->Position = Coord(big_door);

		UnitClass * budget_mover = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12720, big_box + Cell(2, 7));
		budget_mover->Path[0] = FACING_E;
		budget_mover->Path[1] = FACING_NONE;
		budget_mover->PrimaryFacing.Set(DirType(FACING_E));
		Map[big_box + Cell(3, 7)].OccupierPtr = init_ally;
		Map[big_box + Cell(3, 7)].Flag.Occupy.Vehicle = true;
		init_ally->House = enemy_house;
		budget_mover->NavCom = &Map[big_box + Cell(20, 7)];
		budget_mover->Locomotion->Move_To(Coord(big_box + Cell(20, 7)));
		Map[big_box + Cell(2, 7)].OccupierPtr = budget_mover;
		Map[big_box + Cell(2, 7)].Flag.Occupy.Vehicle = true;
		Logic.Clear();
		Logic.Add(budget_mover);

		MTPathfinder::Set_Smooth_Jam_Max_Nodes(256);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		budget_mover->Basic_Path(big_box + Cell(20, 7), 0, 0);
		MTPathfinder::End_Tick();
		TEST_CHECK(MTPathfinder::Stat_Smooth_Jam_Capped_Count() == 1,
			"Negative verification shares the single 256-node jam budget rather than spending 2x256 nodes");
		MTPathfinder::Set_Smooth_Jam_Max_Nodes(4096);
		init_ally->House = h0;

		// 8H-4: Zone-disconnecting live terrain edit defers stale entry BEFORE cross-zone early exit, preserving walker order.
		clear_map_state();
		Rebuild_Smooth_Test_Zones();
		Cell const z_src = origin + Cell(6, 10);
		Cell const z_dst = origin + Cell(20, 10);
		InfantryClass * z_walker = arena.Make_Infantry_Walker(inf_type, h0, 12730, z_src);
		z_walker->NavCom = &Map[z_dst];
		z_walker->Locomotion->Move_To(Coord(z_dst));
		Map[z_src].OccupierPtr = z_walker;
		Map[z_src].Flag.Occupy.Center = true;
		Logic.Clear();
		Logic.Add(z_walker);

		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);

		// Mid-tick terrain edit disconnects z_src from z_dst and calls Search.Reset().
		for (int dx = -2; dx <= 2; ++dx) {
			for (int dy = -2; dy <= 2; ++dy) {
				if (dx == -2 || dx == 2 || dy == -2 || dy == 2) {
					Map[z_src + Cell(static_cast<short>(dx), static_cast<short>(dy))].Land = LAND_ROCK;
				}
			}
		}
		Rebuild_Smooth_Test_Zones();
		Search.Reset();
		TEST_CHECK(!z_walker->Is_In_Same_Zone(Coord(z_dst)), "Mid-tick terrain edit split walker and destination zones");

		z_walker->Locomotion->Process();
		MTPathfinder::End_Tick();
		TEST_CHECK(z_walker->NavCom == &Map[z_dst]
			&& Coord(z_walker->Locomotion->Destination()) == Coord(z_dst)
			&& static_cast<int>(z_walker->PathDelay) == 1
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"Stale entry after zone-disconnecting live terrain edit defers and preserves walker destination");

		// Reopen passage on next tick: walker paths across cleanly.
		Map[z_src + Cell(2, 0)].Land = LAND_CLEAR;
		Rebuild_Smooth_Test_Zones();
		Search.Reset();
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		z_walker->Locomotion->Process();
		MTPathfinder::End_Tick();
		TEST_CHECK((z_walker->Path[0] != FACING_NONE || Coord(z_walker->Locomotion->Head_To_Coord()) != COORD_NONE)
			&& z_walker->NavCom == &Map[z_dst],
			"Walker resumes pathing to preserved destination after zone reconnects");

		// 8H-5: Mid-tick TarCom/Mission acquisition invalidates stale frame-start negative result for engineer capture.
		clear_map_state();
		InfantryTypeClass * eng_type = arena.Alloc<InfantryTypeClass>();
		eng_type->MaxStrength = 100;
		eng_type->Speed = SPEED_FOOT;
		eng_type->MZone = MZONE_INFANTRY;
		eng_type->MaxSpeed = static_cast<MPHType>(12);
		eng_type->ROT = 8;
		eng_type->IsEngineer = true;
		eng_type->DoControls = arena.Alloc<SequenceStruct>();

		Cell const cap_room = origin + Cell(10, 10);
		for (int dx = 0; dx <= 4; ++dx) {
			for (int dy = 0; dy <= 4; ++dy) {
				if (dx == 0 || dx == 4 || dy == 0 || dy == 4) {
					Map[cap_room + Cell(dx, dy)].Land = LAND_ROCK;
				}
			}
		}
		Cell const cap_bldg_cell = cap_room + Cell(4, 2);
		Map[cap_bldg_cell].Land = LAND_CLEAR;
		Rebuild_Smooth_Test_Zones();

		BuildingTypeClass * cap_btype = arena.Alloc<BuildingTypeClass>();
		cap_btype->IsCaptureable = true;
		BuildingClass * cap_bldg = arena.Alloc<BuildingClass>();
		cap_bldg->Class = cap_btype;
		cap_bldg->House = enemy_house;
		cap_bldg->ID = 12740;
		cap_bldg->AbstractFlags = 3;
		cap_bldg->Strength = 500;
		cap_bldg->IsActive = true;
		cap_bldg->IsDown = true;
		cap_bldg->Position = Coord(cap_bldg_cell);
		Map[cap_bldg_cell].OccupierPtr = cap_bldg;
		Map[cap_bldg_cell].Flag.Occupy.Building = true;

		ScriptClass * eng_script = arena.Alloc<ScriptClass>();
		eng_script->Stop_Script();
		TeamClass * eng_team = arena.Alloc<TeamClass>();
		eng_team->Class = arena.Alloc<TeamTypeClass>();
		eng_team->Script = eng_script;

		Cell const eng_src = cap_room + Cell(1, 2);
		Cell const eng_goal = cap_room + Cell(7, 2);
		InfantryClass * eng = arena.Make_Infantry_Walker(eng_type, h0, 12741, eng_src);
		eng->Team = eng_team;
		eng_team->Member = eng;
		eng->CurrentMission = MISSION_MOVE;
		eng->NavCom = &Map[eng_goal];
		eng->TarCom = nullptr;
		eng->Locomotion->Move_To(Coord(eng_goal));
		Map[eng_src].OccupierPtr = eng;
		Map[eng_src].Flag.Occupy.Center = true;
		TEST_CHECK(eng->Can_Enter_Cell(&Map[cap_bldg_cell]) == MOVE_NO, "Engineer without capture target cannot enter building");

		Logic.Clear();
		Logic.Add(eng);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);

		// Mid-tick: engineer switches to MISSION_CAPTURE and acquires cap_bldg as TarCom, opening the doorway.
		eng->CurrentMission = MISSION_CAPTURE;
		eng->TarCom = cap_bldg;
		TEST_CHECK(eng->Can_Enter_Cell(&Map[cap_bldg_cell]) == MOVE_OK, "Engineer with capture target can now enter building");

		bool const eng_ok = eng->Basic_Path(eng_goal, 0, 0);
		bool const eng_def = MTPathfinder::Consume_Deferred_Path();
		MTPathfinder::End_Tick();
		TEST_CHECK(!eng_ok && eng_def
			&& MTPathfinder::Stat_Smooth_Negative_Deferred_Count() == 1
			&& eng->Team == eng_team
			&& !eng->IsDroppedFromTeam
			&& eng->TarCom == cap_bldg,
			"Mid-tick Mission/TarCom change rejects stale negative result without dropping Team or clearing TarCom");
		eng->Team = nullptr;

		// 8H-6: Bibbed building with CallbackProbeUnit on eastern neighbor cell invokes zero callbacks on workers.
		clear_map_state();
		Rebuild_Smooth_Test_Zones();
		recorder.WorkerThreadCalls.store(0, std::memory_order_relaxed);
		recorder.CallOrder.clear();
		recorder.SimThread = std::this_thread::get_id();

		Cell const bib_cell = Cell(static_cast<short>(((origin.X + 18) & ~7) + 2), static_cast<short>(((origin.Y + 10) & ~7) + 2));
		Cell const bib_east = Adjacent_Cell(bib_cell, FACING_E);

		BuildingTypeClass * bib_btype = arena.Alloc<BuildingTypeClass>();
		bib_btype->IsBibbed = true;
		BuildingClass * bib_bldg = arena.Alloc<BuildingClass>();
		bib_bldg->Class = bib_btype;
		bib_bldg->House = enemy_house;
		bib_bldg->ID = 12750;
		bib_bldg->AbstractFlags = 3;
		bib_bldg->Strength = 500;
		bib_bldg->IsActive = true;
		bib_bldg->IsDown = true;
		bib_bldg->Position = Coord(bib_cell);
		Map[bib_cell].OccupierPtr = bib_bldg;
		Map[bib_cell].Flag.Occupy.Building = true;

		auto & raw_east = arena.RawBlocks.emplace_back(std::make_unique<unsigned char[]>(sizeof(CallbackProbeUnit)));
		std::memset(raw_east.get(), 0, sizeof(CallbackProbeUnit));
		auto * east_probe = ::new (raw_east.get()) CallbackProbeUnit(NoInitClass{});
		east_probe->Recorder = &recorder;
		east_probe->ProbeTag = 303;
		east_probe->Class = tank_type;
		east_probe->House = h0;
		east_probe->ID = 12751;
		east_probe->AbstractFlags = 7;
		east_probe->Strength = 400;
		east_probe->IsActive = true;
		east_probe->IsDown = true;
		east_probe->IsInPlayfield = true;
		east_probe->IsOccupyingCell = true;
		east_probe->CurrentPath = PATH_NONE;
		east_probe->CurrentMission = MISSION_GUARD;
		east_probe->CurrentTube = -1;
		std::fill(std::begin(east_probe->Path), std::end(east_probe->Path), FACING_NONE);
		auto * east_drive = new DriveLocomotionClass;
		east_drive->Link_To_Object(east_probe);
		east_probe->Locomotion = static_cast<ILocomotion *>(east_drive);
		east_probe->SetLinkCount(1);
		east_probe->Position = Coord(bib_east);
		arena.FeetToClean.push_back(east_probe);
		Map[bib_east].OccupierPtr = east_probe;
		Map[bib_east].Flag.Occupy.Vehicle = true;

		Logic.Clear();
		for (int i = 0; i < 8; ++i) {
			Cell const s = bib_cell + Cell(static_cast<short>(-10 + (i & 1)), static_cast<short>(-1 + (i >> 1)));
			Cell const g = (i == 7) ? bib_cell : (bib_cell + Cell(-1, 0));
			UnitClass * u = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12760 + i, s);
			u->NavCom = &Map[g];
			u->Locomotion->Move_To(Coord(g));
			Map[s].OccupierPtr = u;
			Map[s].Flag.Occupy.Vehicle = true;
			Logic.Add(u);
		}

		for (int const w : {1, 4}) {
			recorder.WorkerThreadCalls.store(0, std::memory_order_relaxed);
			recorder.CallOrder.clear();
			MTRuntime::Configure(w, false, true);
			MTPathfinder::Set_Smooth_Flow_Field_Enabled(true);
			MTPathfinder::Notify_Map_Replaced();
			MTPathfinder::Reset_Stats();
			int const saved_active = GameActive;
			GameActive = 1;
			++Frame;
			MTPathfinder::Precompute_Tick_Paths(Logic);
			MTPathfinder::End_Tick();
			GameActive = saved_active;

			TEST_CHECK(recorder.WorkerThreadCalls.load() == 0 && !recorder.CallOrder.empty() && recorder.CallOrder.back() == 303,
				"Bibbed building eastern-neighbor occupier callbacks never run in parallel regions and replay on simulation thread");
		}
	}

	// 8I: Pre-admission unsafe callback deferral + Logic mutation safety, stale avoidance-change deferral,
	// cached redirect order revalidation, and exceptional-exit node budget charging across serial replay.
	{
		// 8I-1: Unadmitted over-quota unsafe step probes never run callbacks; admitted probes fire in admission order
		// (not Logic order) and safely retire movers deleted from Logic by an external callback.
		clear_map_state();
		Rebuild_Smooth_Test_Zones();
		recorder.WorkerThreadCalls.store(0, std::memory_order_relaxed);
		recorder.CallOrder.clear();
		recorder.SimThread = std::this_thread::get_id();

		class LogicMutatingProbeUnit final : public UnitClass
		{
		public:
			SmoothCallbackRecorder * Recorder{nullptr};
			int ProbeTag{0};
			mutable UnitClass * VictimToDelete{nullptr};

			explicit LogicMutatingProbeUnit(NoInitClass const & x) : UnitClass(x) {}

			RTTIType Fetch_RTTI(void) const override
			{
				if (Recorder != nullptr) {
					Recorder->Record(ProbeTag);
				}
				if (VictimToDelete != nullptr) {
					Logic.Delete(VictimToDelete);
					VictimToDelete = nullptr;
				}
				return UnitClass::Fetch_RTTI();
			}
		};

		auto make_mutating_probe = [&](int id, int tag, Cell pos, UnitClass * victim) {
			auto & raw = arena.RawBlocks.emplace_back(std::make_unique<unsigned char[]>(sizeof(LogicMutatingProbeUnit)));
			std::memset(raw.get(), 0, sizeof(LogicMutatingProbeUnit));
			auto * p = ::new (raw.get()) LogicMutatingProbeUnit(NoInitClass{});
			p->Recorder = &recorder;
			p->ProbeTag = tag;
			p->VictimToDelete = victim;
			p->Class = tank_type;
			p->House = h0;
			p->ID = id;
			p->AbstractFlags = 7;
			p->Strength = 400;
			p->IsActive = true;
			p->IsDown = true;
			p->IsInPlayfield = true;
			p->IsOccupyingCell = true;
			p->CurrentPath = PATH_NONE;
			p->CurrentMission = MISSION_GUARD;
			p->CurrentTube = -1;
			std::fill(std::begin(p->Path), std::end(p->Path), FACING_NONE);
			auto * d = new DriveLocomotionClass;
			d->Link_To_Object(p);
			p->Locomotion = static_cast<ILocomotion *>(d);
			p->SetLinkCount(1);
			p->Position = Coord(pos);
			arena.FeetToClean.push_back(p);
			Map[pos].OccupierPtr = p;
			Map[pos].Flag.Occupy.Vehicle = true;
			return p;
		};

		UnitClass * victim_mover = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12803, origin + Cell(4, 10));
		victim_mover->NavCom = &Map[origin + Cell(14, 10)];
		victim_mover->Locomotion->Move_To(Coord(origin + Cell(14, 10)));
		Map[origin + Cell(4, 10)].OccupierPtr = victim_mover;
		Map[origin + Cell(4, 10)].Flag.Occupy.Vehicle = true;

		make_mutating_probe(12881, 401, origin + Cell(5, 4), victim_mover);
		make_mutating_probe(12882, 402, origin + Cell(5, 6), nullptr);
		make_mutating_probe(12883, 999, origin + Cell(5, 8), nullptr);

		// Admitted second by ID (12802) but inserted FIRST into Logic.
		UnitClass * mover_second = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12802, origin + Cell(4, 6));
		mover_second->Path[0] = FACING_E;
		mover_second->Path[1] = FACING_NONE;
		mover_second->PrimaryFacing.Set(DirType(FACING_E));
		mover_second->NavCom = &Map[origin + Cell(14, 6)];
		mover_second->Locomotion->Move_To(Coord(origin + Cell(14, 6)));
		Map[origin + Cell(4, 6)].OccupierPtr = mover_second;
		Map[origin + Cell(4, 6)].Flag.Occupy.Vehicle = true;

		// Admitted first by ID (12801) but inserted SECOND into Logic.
		UnitClass * mover_first = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12801, origin + Cell(4, 4));
		mover_first->Path[0] = FACING_E;
		mover_first->Path[1] = FACING_NONE;
		mover_first->PrimaryFacing.Set(DirType(FACING_E));
		mover_first->NavCom = &Map[origin + Cell(14, 4)];
		mover_first->Locomotion->Move_To(Coord(origin + Cell(14, 4)));
		Map[origin + Cell(4, 4)].OccupierPtr = mover_first;
		Map[origin + Cell(4, 4)].Flag.Occupy.Vehicle = true;

		// Unadmitted over-quota mover (ID 12890, placed FIRST in Logic before 16 lower-ID movers!).
		UnitClass * mover_over_quota = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12890, origin + Cell(4, 8));
		mover_over_quota->Path[0] = FACING_E;
		mover_over_quota->Path[1] = FACING_NONE;
		mover_over_quota->PrimaryFacing.Set(DirType(FACING_E));
		mover_over_quota->NavCom = &Map[origin + Cell(14, 8)];
		mover_over_quota->Locomotion->Move_To(Coord(origin + Cell(14, 8)));
		Map[origin + Cell(4, 8)].OccupierPtr = mover_over_quota;
		Map[origin + Cell(4, 8)].Flag.Occupy.Vehicle = true;

		Logic.Clear();
		Logic.Add(mover_over_quota);
		Logic.Add(mover_second);
		Logic.Add(mover_first);
		Logic.Add(victim_mover);
		for (int filler = 0; filler < 13; ++filler) {
			Cell const fs = origin + Cell(static_cast<short>(4 + (filler & 1)), static_cast<short>(12 + (filler >> 1)));
			Cell const fg = fs + Cell(10, 0);
			UnitClass * fu = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12810 + filler, fs);
			fu->NavCom = &Map[fg];
			fu->Locomotion->Move_To(Coord(fg));
			Map[fs].OccupierPtr = fu;
			Map[fs].Flag.Occupy.Vehicle = true;
			Logic.Add(fu);
		}

		MTRuntime::Configure(4, false, true);
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(16);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
		MTPathfinder::Notify_Map_Replaced();

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		MTPathfinder::End_Tick();

		bool const no_over_quota_cb = std::find(recorder.CallOrder.begin(), recorder.CallOrder.end(), 999) == recorder.CallOrder.end();
		auto const pos_401 = std::find(recorder.CallOrder.begin(), recorder.CallOrder.end(), 401);
		auto const pos_402 = std::find(recorder.CallOrder.begin(), recorder.CallOrder.end(), 402);
		TEST_CHECK(recorder.WorkerThreadCalls.load() == 0
			&& no_over_quota_cb
			&& pos_401 != recorder.CallOrder.end()
			&& pos_402 != recorder.CallOrder.end()
			&& pos_401 < pos_402,
			"Unsafe step probes skip over-quota entries, execute strictly in admission order, and survive Logic mutation");

		// 8I-2: Moving-blocker SOFT/HARD prediction followed by terrain-edit zone split + avoidance NONE preserves destination.
		clear_map_state();
		Rebuild_Smooth_Test_Zones();
		Cell const av_src = origin + Cell(6, 10);
		Cell const av_nxt = origin + Cell(7, 10);
		Cell const av_dst = origin + Cell(20, 10);
		InfantryClass * av_walker = arena.Make_Infantry_Walker(inf_type, h0, 12830, av_src);
		av_walker->Path[0] = FACING_E;
		av_walker->Path[1] = FACING_NONE;
		av_walker->NavCom = &Map[av_dst];
		av_walker->Locomotion->Move_To(Coord(av_dst));
		Map[av_src].OccupierPtr = av_walker;
		Map[av_src].Flag.Occupy.Center = true;

		UnitClass * av_ally = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12831, av_nxt);
		av_ally->NavCom = &Map[origin + Cell(7, 12)];
		av_ally->Speed = 0.5;
		Map[av_nxt].OccupierPtr = av_ally;
		Map[av_nxt].Flag.Occupy.Vehicle = true;

		Logic.Clear();
		Logic.Add(av_walker);
		MTPathfinder::Set_Smooth_Path_Quota(0);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);

		// Mid-tick terrain edit turns av_nxt and surrounding ring into LAND_ROCK (avoidance becomes NONE + zone splits).
		Map[av_nxt].OccupierPtr = nullptr;
		Map[av_nxt].Flag.Occupy.Vehicle = false;
		for (int dx = -1; dx <= 1; ++dx) {
			for (int dy = -1; dy <= 1; ++dy) {
				if (dx != 0 || dy != 0) {
					Map[av_src + Cell(static_cast<short>(dx), static_cast<short>(dy))].Land = LAND_ROCK;
				}
			}
		}
		Rebuild_Smooth_Test_Zones();
		Search.Reset();

		av_walker->Locomotion->Process();
		MTPathfinder::End_Tick();
		TEST_CHECK(av_walker->NavCom == &Map[av_dst]
			&& Coord(av_walker->Locomotion->Destination()) == Coord(av_dst)
			&& static_cast<int>(av_walker->PathDelay) == 1
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"Stale entry with SOFT/HARD->NONE avoidance change and zone split defers and preserves walker destination");

		// 8I-3: Cached frame-start building redirect does not overwrite a mid-tick MISSION_CAPTURE + TarCom order.
		clear_map_state();
		Rebuild_Smooth_Test_Zones();
		InfantryTypeClass * eng_type2 = arena.Alloc<InfantryTypeClass>();
		eng_type2->MaxStrength = 100;
		eng_type2->Speed = SPEED_FOOT;
		eng_type2->MZone = MZONE_INFANTRY;
		eng_type2->MaxSpeed = static_cast<MPHType>(12);
		eng_type2->ROT = 8;
		eng_type2->IsEngineer = true;
		eng_type2->DoControls = arena.Alloc<SequenceStruct>();

		Cell const bldg_cell = origin + Cell(14, 10);
		BuildingTypeClass * redir_btype = arena.Alloc<BuildingTypeClass>();
		redir_btype->IsCaptureable = true;
		BuildingClass * redir_bldg = arena.Alloc<BuildingClass>();
		redir_bldg->Class = redir_btype;
		redir_bldg->House = enemy_house;
		redir_bldg->ID = 12840;
		redir_bldg->AbstractFlags = 3;
		redir_bldg->Strength = 500;
		redir_bldg->IsActive = true;
		redir_bldg->IsDown = true;
		redir_bldg->Position = Coord(bldg_cell);
		Map[bldg_cell].OccupierPtr = redir_bldg;
		Map[bldg_cell].Flag.Occupy.Building = true;

		Cell const eng2_src = origin + Cell(8, 10);
		InfantryClass * eng2 = arena.Make_Infantry_Walker(eng_type2, h0, 12841, eng2_src);
		eng2->CurrentMission = MISSION_MOVE;
		eng2->NavCom = &Map[bldg_cell];
		eng2->TarCom = nullptr;
		eng2->Locomotion->Move_To(Coord(bldg_cell));
		Map[eng2_src].OccupierPtr = eng2;
		Map[eng2_src].Flag.Occupy.Center = true;

		Logic.Clear();
		Logic.Add(eng2);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		int const saved_active2 = GameActive;
		GameActive = 1;
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);

		// Mid-tick: engineer receives MISSION_CAPTURE and acquires redir_bldg as NavCom/TarCom.
		eng2->CurrentMission = MISSION_CAPTURE;
		eng2->NavCom = redir_bldg;
		eng2->TarCom = redir_bldg;
		bool const redir_ok = eng2->Basic_Path(bldg_cell, 0, 0);
		bool const redir_def = MTPathfinder::Consume_Deferred_Path();
		MTPathfinder::End_Tick();
		GameActive = saved_active2;

		TEST_CHECK(!redir_ok && redir_def
			&& eng2->NavCom == redir_bldg
			&& eng2->TarCom == redir_bldg,
			"Stale frame-start nearby redirect defers instead of overwriting mid-tick engineer capture order");

		// 8I-4: Exceptional worker exit charges expanded nodes and carries remaining budget into serial replay.
		clear_map_state();
		Cell const exp_box = origin + Cell(6, 6);
		for (int dx = 0; dx <= 14; ++dx) {
			for (int dy = 0; dy <= 14; ++dy) {
				if (dx == 0 || dx == 14 || dy == 0 || dy == 14) {
					Map[exp_box + Cell(dx, dy)].Land = LAND_ROCK;
				} else {
					Map[exp_box + Cell(dx, dy)].AdjacentObjectCount = 1;
				}
			}
		}
		Cell const exp_door = exp_box + Cell(14, 7);
		Map[exp_door].Land = LAND_CLEAR;
		Rebuild_Smooth_Test_Zones();

		BuildingClass * exp_plug = arena.Alloc<BuildingClass>();
		exp_plug->Class = arena.Alloc<BuildingTypeClass>();
		exp_plug->House = enemy_house;
		exp_plug->ID = 12850;
		exp_plug->AbstractFlags = 3;
		exp_plug->IsActive = true;
		exp_plug->IsDown = true;
		exp_plug->Position = Coord(exp_door);
		Map[exp_door].OccupierPtr = exp_plug;
		Map[exp_door].Flag.Occupy.Building = true;

		// Place a non-native occupier in the far corner (13, 13) so worker A* expands >130 cells before throwing SerialPathRequired.
		make_mutating_probe(12851, 505, exp_box + Cell(13, 13), nullptr);

		UnitClass * replay_budget_u = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12852, exp_box + Cell(1, 7));
		replay_budget_u->Path[0] = FACING_E;
		replay_budget_u->Path[1] = FACING_NONE;
		replay_budget_u->PrimaryFacing.Set(DirType(FACING_E));
		UnitClass * step_enemy = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, enemy_house, 12853, exp_box + Cell(2, 7));
		Map[exp_box + Cell(2, 7)].OccupierPtr = step_enemy;
		Map[exp_box + Cell(2, 7)].Flag.Occupy.Vehicle = true;
		replay_budget_u->NavCom = &Map[exp_box + Cell(20, 7)];
		replay_budget_u->Locomotion->Move_To(Coord(exp_box + Cell(20, 7)));
		Map[exp_box + Cell(1, 7)].OccupierPtr = replay_budget_u;
		Map[exp_box + Cell(1, 7)].Flag.Occupy.Vehicle = true;

		Logic.Clear();
		Logic.Add(replay_budget_u);
		MTRuntime::Configure(4, false, true);
		MTPathfinder::Set_Smooth_Jam_Max_Nodes(256);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		replay_budget_u->Basic_Path(exp_box + Cell(20, 7), 0, 0);
		MTPathfinder::End_Tick();
		TEST_CHECK(MTPathfinder::Stat_Smooth_Serial_Replay_Count() == 1
			&& MTPathfinder::Stat_Smooth_Jam_Capped_Count() == 1,
			"Exceptional worker exit charges expanded nodes and caps serial replay within the single 256-node budget");
		MTPathfinder::Set_Smooth_Jam_Max_Nodes(4096);
	}

	// 8J: Cached redirect vehicle-reservation rejection, road-restricted unusable redirect fallback,
	// and multi-entry serial probe batch validation parity.
	{
		// 8J-1: Mid-tick vehicle reservation (MOVE_MOVING_BLOCK) on cached redirect cell rejects stale redirect,
		// and repeated reservation races break out through live fallback instead of retaining forever.
		clear_map_state();
		Rebuild_Smooth_Test_Zones();
		Search.Reset();

		Cell const occ_goal = origin + Cell(18, 10);
		Cell const mover_src = origin + Cell(8, 10);
		UnitClass * goal_occ = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12900, occ_goal);
		Map[occ_goal].OccupierPtr = goal_occ;
		Map[occ_goal].Flag.Occupy.Vehicle = true;

		UnitClass * redir_u = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12901, mover_src);
		redir_u->CurrentMission = MISSION_MOVE;
		redir_u->NavCom = &Map[occ_goal];
		redir_u->Locomotion->Move_To(Coord(occ_goal));
		Map[mover_src].OccupierPtr = redir_u;
		Map[mover_src].Flag.Occupy.Vehicle = true;

		Logic.Clear();
		Logic.Add(redir_u);
		MTRuntime::Configure(4, false, true);
		MTPathfinder::Set_Smooth_Scale_Mode(true);
		MTPathfinder::Set_Smooth_Path_Quota(0);
		MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		bool burrow_8j = false;
		Cell const first_nearby = MTPathfinder::Nearby_Path_Destination(redir_u, occ_goal, burrow_8j);
		TEST_CHECK(first_nearby != CELL_NONE && first_nearby != occ_goal,
			"Frame-start occupied-goal redirect chooses a clear nearby cell");

		int const saved_active_8j = GameActive;
		GameActive = 1;
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);

		// Reserve first_nearby mid-tick as another moving vehicle's Head_To_Coord mark (MOVE_MOVING_BLOCK).
		Map[first_nearby].Flag.Occupy.Vehicle = true;
		TEST_CHECK(redir_u->Can_Enter_Cell(&Map[first_nearby]) == MOVE_MOVING_BLOCK,
			"Vehicle reservation bit makes cached redirect cell report MOVE_MOVING_BLOCK");
		bool const ok_t0 = redir_u->Basic_Path(occ_goal, 0, 0);
		bool const def_t0 = MTPathfinder::Consume_Deferred_Path();
		MTPathfinder::End_Tick();
		TEST_CHECK(!ok_t0 && def_t0
			&& redir_u->NavCom == &Map[occ_goal]
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"Mid-tick vehicle reservation on cached redirect cell defers once without assigning reserved destination");

		Cell const second_nearby = MTPathfinder::Nearby_Path_Destination(redir_u, occ_goal, burrow_8j);
		TEST_CHECK(second_nearby != CELL_NONE && second_nearby != occ_goal && second_nearby != first_nearby,
			"Next frame-start redirect skips the vehicle-reserved cell");
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		Map[second_nearby].Flag.Occupy.Vehicle = true;
		bool const ok_t1 = redir_u->Basic_Path(occ_goal, 0, 0);
		bool const def_t1 = MTPathfinder::Consume_Deferred_Path();
		MTPathfinder::End_Tick();
		TEST_CHECK(!ok_t1 && def_t1 && redir_u->NavCom == &Map[occ_goal],
			"Second consecutive redirect reservation race defers cleanly before reaching bypass threshold");

		Cell const third_nearby = MTPathfinder::Nearby_Path_Destination(redir_u, occ_goal, burrow_8j);
		TEST_CHECK(third_nearby != CELL_NONE && third_nearby != occ_goal
			&& third_nearby != first_nearby && third_nearby != second_nearby,
			"Third frame-start redirect skips all previously vehicle-reserved cells");
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		Map[third_nearby].Flag.Occupy.Vehicle = true;
		bool const ok_t2 = redir_u->Basic_Path(occ_goal, 0, 0);
		bool const def_t2 = MTPathfinder::Consume_Deferred_Path();
		MTPathfinder::End_Tick();
		GameActive = saved_active_8j;
		TEST_CHECK(ok_t2 && !def_t2
			&& redir_u->NavCom != &Map[first_nearby]
			&& redir_u->NavCom != &Map[second_nearby]
			&& redir_u->NavCom != &Map[third_nearby]
			&& redir_u->Path[0] != FACING_NONE,
			"Consecutive cached redirect reservation races fall back to live nearby selection and advance");

		// 8J-2: Road-restricted unit (MovementRestrictedTo = LAND_ROAD) whose Nearby_Path_Destination proposes grass
		// routes immediately through LiveFallback at Quota=0 instead of retaining PathDelay=1 forever.
		clear_map_state();
		UnitTypeClass * road_tank_type = arena.Alloc<UnitTypeClass>();
		road_tank_type->MaxStrength = 400;
		road_tank_type->Speed = SPEED_WHEEL;
		road_tank_type->MZone = MZONE_NORMAL;
		road_tank_type->MovementRestrictedTo = LAND_ROAD;
		road_tank_type->MaxSpeed = static_cast<MPHType>(24);
		road_tank_type->ROT = 8;

		for (short dx = 8; dx <= 18; ++dx) {
			Map[origin + Cell(dx, 12)].Land = LAND_ROAD;
			Map[origin + Cell(dx, 15)].Land = LAND_ROAD;
		}
		Rebuild_Smooth_Test_Zones();
		Search.Reset();

		Cell const road_src = origin + Cell(8, 12);
		Cell const road_prev = origin + Cell(17, 12);
		Cell const road_goal = origin + Cell(18, 12);
		UnitClass * road_occ_prev = arena.Make_Unit_With_Loco<DriveLocomotionClass>(road_tank_type, h0, 12910, road_prev);
		Map[road_prev].OccupierPtr = road_occ_prev;
		Map[road_prev].Flag.Occupy.Vehicle = true;
		UnitClass * road_occ_goal = arena.Make_Unit_With_Loco<DriveLocomotionClass>(road_tank_type, h0, 12911, road_goal);
		Map[road_goal].OccupierPtr = road_occ_goal;
		Map[road_goal].Flag.Occupy.Vehicle = true;

		UnitClass * road_u = arena.Make_Unit_With_Loco<DriveLocomotionClass>(road_tank_type, h0, 12912, road_src);
		road_u->CurrentMission = MISSION_MOVE;
		road_u->NavCom = &Map[road_goal];
		road_u->Locomotion->Move_To(Coord(road_goal));
		Map[road_src].OccupierPtr = road_u;
		Map[road_src].Flag.Occupy.Vehicle = true;

		Cell const grass_nearby = MTPathfinder::Nearby_Path_Destination(road_u, road_goal, burrow_8j);
		TEST_CHECK(grass_nearby != CELL_NONE
			&& Map[grass_nearby].Land_Type() == LAND_CLEAR
			&& road_u->Can_Enter_Cell(&Map[grass_nearby]) == MOVE_NO,
			"Nearby_Path_Destination proposes an off-road grass cell that Can_Enter_Cell rejects for road-restricted unit");

		Cell const road_bldg_src = origin + Cell(8, 15);
		Cell const road_bldg_prev = origin + Cell(17, 15);
		Cell const road_bldg_goal = origin + Cell(18, 15);
		UnitClass * road_bldg_occ = arena.Make_Unit_With_Loco<DriveLocomotionClass>(road_tank_type, h0, 12913, road_bldg_prev);
		Map[road_bldg_prev].OccupierPtr = road_bldg_occ;
		Map[road_bldg_prev].Flag.Occupy.Vehicle = true;
		BuildingClass * road_bldg = arena.Alloc<BuildingClass>();
		road_bldg->Class = arena.Alloc<BuildingTypeClass>();
		road_bldg->House = h0;
		road_bldg->ID = 12914;
		road_bldg->AbstractFlags = 3;
		road_bldg->IsActive = true;
		road_bldg->IsDown = true;
		road_bldg->Position = Coord(road_bldg_goal);
		Map[road_bldg_goal].OccupierPtr = road_bldg;
		Map[road_bldg_goal].Flag.Occupy.Building = true;

		UnitClass * road_u2 = arena.Make_Unit_With_Loco<HoverLocomotionClass>(road_tank_type, h0, 12915, road_bldg_src);
		road_u2->CurrentMission = MISSION_MOVE;
		road_u2->NavCom = &Map[road_bldg_goal];
		road_u2->Locomotion->Power_Off();
		road_u2->Locomotion->Move_To(Coord(road_bldg_goal));
		road_u2->Locomotion->Power_On();
		road_u2->PathDelay = 0;
		Map[road_bldg_src].OccupierPtr = road_u2;
		Map[road_bldg_src].Flag.Occupy.Vehicle = true;

		Logic.Clear();
		Logic.Add(road_u);
		Logic.Add(road_u2);
		MTPathfinder::Set_Smooth_Path_Quota(0);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		GameActive = 1;
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		road_u->Basic_Path(road_goal, 0, 0);
		bool const road_def1 = MTPathfinder::Consume_Deferred_Path();
		road_u2->Basic_Path(road_bldg_goal, 0, 0);
		bool const road_def2 = MTPathfinder::Consume_Deferred_Path();
		MTPathfinder::End_Tick();
		GameActive = saved_active_8j;
		TEST_CHECK(!road_def1 && !road_def2 && MTPathfinder::Stat_Smooth_Deferred_Count() == 0,
			"Road-restricted units with off-road Nearby_Path_Destination route immediately through LiveFallback without retention livelock");

		// 8J-3: Multi-entry serial probe batch validates directly in O(N) with 1 vs 4 worker parity.
		auto run_serial_batch = [&](int workers, std::array<FacingType, 8> & out_first_steps) -> bool {
			clear_map_state();
			Rebuild_Smooth_Test_Zones();
			Search.Reset();
			Logic.Clear();
			std::array<UnitClass *, 8> movers{};
			for (int i = 0; i < 8; ++i) {
				Cell const ms = origin + Cell(4, static_cast<short>(4 + i * 2));
				Cell const mg = origin + Cell(16, static_cast<short>(4 + i * 2));
				Cell const mp = ms + Cell(1, 0);
				auto & raw_p = arena.RawBlocks.emplace_back(std::make_unique<unsigned char[]>(sizeof(CallbackProbeUnit)));
				std::memset(raw_p.get(), 0, sizeof(CallbackProbeUnit));
				auto * probe = ::new (raw_p.get()) CallbackProbeUnit(NoInitClass{});
				probe->Recorder = &recorder;
				probe->ProbeTag = 700 + i;
				probe->Class = tank_type;
				probe->House = enemy_house;
				probe->ID = 12930 + i;
				probe->AbstractFlags = 7;
				probe->Strength = 400;
				probe->IsActive = true;
				probe->IsDown = true;
				probe->IsInPlayfield = true;
				probe->IsOccupyingCell = true;
				probe->CurrentPath = PATH_NONE;
				probe->CurrentMission = MISSION_GUARD;
				probe->CurrentTube = -1;
				std::fill(std::begin(probe->Path), std::end(probe->Path), FACING_NONE);
				auto * p_drive = new DriveLocomotionClass;
				p_drive->Link_To_Object(probe);
				probe->Locomotion = static_cast<ILocomotion *>(p_drive);
				probe->SetLinkCount(1);
				probe->Position = Coord(mp);
				arena.FeetToClean.push_back(probe);
				Map[mp].OccupierPtr = probe;
				Map[mp].Flag.Occupy.Vehicle = true;
				UnitClass * mu = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12950 + i, ms);
				mu->Path[0] = FACING_E;
				mu->Path[1] = FACING_NONE;
				mu->PrimaryFacing.Set(DirType(FACING_E));
				mu->NavCom = &Map[mg];
				mu->Locomotion->Move_To(Coord(mg));
				Map[ms].OccupierPtr = mu;
				Map[ms].Flag.Occupy.Vehicle = true;
				Logic.Add(mu);
				movers[static_cast<std::size_t>(i)] = mu;
			}
			MTRuntime::Configure(workers, false, true);
			MTPathfinder::Set_Smooth_Scale_Mode(true);
			MTPathfinder::Set_Smooth_Path_Quota(0);
			MTPathfinder::Set_Smooth_Flow_Field_Enabled(false);
			MTPathfinder::Notify_Map_Replaced();
			MTPathfinder::Reset_Stats();
			++Frame;
			MTPathfinder::Precompute_Tick_Paths(Logic);
			for (int i = 0; i < 8; ++i) {
				Cell const mg = origin + Cell(16, static_cast<short>(4 + i * 2));
				if (!movers[static_cast<std::size_t>(i)]->Basic_Path(mg, 0, 0)) {
					MTPathfinder::End_Tick();
					return false;
				}
				out_first_steps[static_cast<std::size_t>(i)] = movers[static_cast<std::size_t>(i)]->Path[0];
			}
			std::uint64_t const replays = MTPathfinder::Stat_Smooth_Serial_Replay_Count();
			std::uint64_t const fallbacks = MTPathfinder::Stat_Smooth_Serial_Fallback_Count();
			MTPathfinder::End_Tick();
			return replays >= 8 && fallbacks == 0;
		};
		std::array<FacingType, 8> steps_w1{};
		std::array<FacingType, 8> steps_w4{};
		TEST_CHECK(run_serial_batch(1, steps_w1) && run_serial_batch(4, steps_w4) && steps_w1 == steps_w4,
			"Multi-entry serial probe batch completes deterministically across 1 and 4 workers with zero intra-tick fallbacks");

		// 8J-4: Blocked building with all nearby approach cells reserved (Nearby_Location == CELL_NONE)
		// preserves the original building destination instead of redirecting NavCom to CELL_NONE / (0,0).
		clear_map_state();
		Rebuild_Smooth_Test_Zones();
		Search.Reset();

		Cell const boxed_src = origin + Cell(8, 10);
		Cell const boxed_bldg_cell = origin + Cell(14, 10);
		BuildingClass * boxed_bldg = arena.Alloc<BuildingClass>();
		boxed_bldg->Class = arena.Alloc<BuildingTypeClass>();
		boxed_bldg->House = enemy_house;
		boxed_bldg->ID = 12970;
		boxed_bldg->AbstractFlags = 3;
		boxed_bldg->IsActive = true;
		boxed_bldg->IsDown = true;
		boxed_bldg->Position = Coord(boxed_bldg_cell);
		Map[boxed_bldg_cell].OccupierPtr = boxed_bldg;
		Map[boxed_bldg_cell].Flag.Occupy.Building = true;

		UnitClass * boxed_u = arena.Make_Unit_With_Loco<DriveLocomotionClass>(tank_type, h0, 12971, boxed_src);
		boxed_u->CurrentMission = MISSION_MOVE;
		boxed_u->NavCom = &Map[boxed_bldg_cell];
		boxed_u->Locomotion->Move_To(Coord(boxed_bldg_cell));
		Map[boxed_src].OccupierPtr = boxed_u;
		Map[boxed_src].Flag.Occupy.Vehicle = true;

		for (Cell const & pc : playable) {
			if (pc != boxed_src && pc != boxed_bldg_cell) {
				Map[pc].Flag.Occupy.Vehicle = true;
			}
		}
		TEST_CHECK(MTPathfinder::Nearby_Path_Destination(boxed_u, boxed_bldg_cell, burrow_8j) == CELL_NONE,
			"Nearby_Path_Destination returns CELL_NONE when all approach cells around building are reserved");

		Logic.Clear();
		Logic.Add(boxed_u);
		MTPathfinder::Set_Smooth_Path_Quota(0);
		MTPathfinder::Notify_Map_Replaced();
		MTPathfinder::Reset_Stats();

		GameActive = 1;
		++Frame;
		MTPathfinder::Precompute_Tick_Paths(Logic);
		boxed_u->Basic_Path(boxed_bldg_cell, 0, 0);
		bool const boxed_def0 = MTPathfinder::Consume_Deferred_Path();
		MTPathfinder::End_Tick();
		TEST_CHECK(!boxed_def0
			&& boxed_u->NavCom == &Map[boxed_bldg_cell]
			&& MTPathfinder::Stat_Smooth_Serial_Fallback_Count() == 0,
			"Frame-start blocked building with Nearby_Location == CELL_NONE keeps original building NavCom with 0 fallbacks");

		// Also verify live Bypass when the final 3 free approach cells around the building become reserved mid-tick.
		Cell const free_a = origin + Cell(13, 10);
		Cell const free_b = origin + Cell(13, 9);
		Cell const free_c = origin + Cell(13, 11);
		Map[free_a].Flag.Occupy.Vehicle = false;
		Map[free_b].Flag.Occupy.Vehicle = false;
		Map[free_c].Flag.Occupy.Vehicle = false;
		boxed_u->PathDelay = 0;
		boxed_u->Path[0] = FACING_NONE;
		boxed_u->NavCom = &Map[boxed_bldg_cell];
		for (int attempt = 0; attempt < 3; ++attempt) {
			++Frame;
			Cell const pick = MTPathfinder::Nearby_Path_Destination(boxed_u, boxed_bldg_cell, burrow_8j);
			TEST_CHECK(pick != CELL_NONE, "Expected an unreserved building approach cell before mid-tick reservation");
			MTPathfinder::Precompute_Tick_Paths(Logic);
			Map[pick].Flag.Occupy.Vehicle = true;
			boxed_u->Basic_Path(boxed_bldg_cell, 0, 0);
			(void)MTPathfinder::Consume_Deferred_Path();
			MTPathfinder::End_Tick();
		}
		GameActive = saved_active_8j;
		TEST_CHECK(MTPathfinder::Nearby_Path_Destination(boxed_u, boxed_bldg_cell, burrow_8j) == CELL_NONE
			&& boxed_u->NavCom == &Map[boxed_bldg_cell],
			"Live fallback building redirect with Nearby_Location == CELL_NONE preserves original building NavCom");
	}

	clear_map_state();
	TacticalMap = saved_tactical;
	PlayerPtr = saved_player;
	Scen = nullptr;
	Rule = nullptr;
	std::printf("  PASS\n");
	return true;
}

#endif // RA2_MODERN_BUILD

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
#ifdef RA2_MODERN_BUILD
	ok = ok && Test_Smooth_Scale_Config_Env_And_Session_Gate();
	ok = ok && Test_Smooth_Quota_32_Fair_Round_Robin_All_Locomotors_And_Jam_Cap();
	ok = ok && Test_Smooth_Scale_400_Unit_MultiTick_Worker_Determinism();
	ok = ok && Test_Smooth_FlowField_EndToEnd_Parity_And_Fallback();
	ok = ok && Test_Smooth_Scale_Review_Regressions();
#endif
	MTRuntime::Shutdown();

	if (!ok) {
		std::fprintf(stderr, "=== SUITE FAILED ===\n");
		return 1;
	}
	std::printf("=== ALL MULTITHREADING DETERMINISM TESTS PASSED ===\n");
	return 0;
}
