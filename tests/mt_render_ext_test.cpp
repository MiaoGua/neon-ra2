// SPDX-License-Identifier: MIT
// Copyright 2026 ra2-decomp contributors

#include "always.h"
#include "mt_render.h"
#include "mt_runtime.h"

#include "_alpha.h"
#include "_map.h"
#include "_rect.h"
#include "_rules.h"
#include "_surface.h"
#include "_tactica.h"
#include "_voxel.h"
#include "_zbuffer.h"
#include "abuffer.h"
#include "blit.h"
#include "blitter.h"
#include "bsurface.h"
#include "convert.h"
#include "draw.h"
#include "dsurface.h"
#include "facing.h"
#include "globals.h"
#include "goptions.h"
#ifdef RA2_MODERN_BUILD
#include "cell.h"
#include "drive.h"
#include "house.h"
#include "index.h"
#include "isotype.h"
#include "lightcon.h"
#include "scheme.h"
#endif
#include "map.h"
#include "msanim.h"
#include "palette.h"
#include "rle.h"
#include "rules.h"
#include "scenario.h"
#include "stbuffer.h"
#include "tactical.h"
#include "unit.h"
#include "unittype.h"
#include "wave.h"
#ifdef _WIN64
#include "ahandle.h"
#include "isotype.h"
#include "vqa.h"
#include "vqaplayp.h"
#endif
#include "zbuffer.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

extern unsigned short RadiusTable[300][300];
extern short SineTable[500];
extern short SineTable2[496];
extern int IntensityTable[13];

#ifdef _WIN64
void * __cdecl VQA_Memory_Handler(VQAHandle *, long, void *, long);
void * __cdecl VQAEventHandler(VQAHandle *, long, void *, long);
void VQA_UnVQFrame(VQAHandleP *, VQAFrameNode *);
#endif

namespace {

#define TEST_CHECK(cond, msg)                                                                  \
	do {                                                                                       \
		if (!(cond)) {                                                                         \
			std::fprintf(stderr, "[FAIL] %s (%s:%d)\n", (msg), __FILE__, __LINE__);            \
			return false;                                                                      \
		}                                                                                      \
	} while (0)

#ifdef _WIN64
bool Test_Native_Media_Pointers()
{
	VQAHandleP handle{};
	auto *opaque = reinterpret_cast<VQAHandle *>(&handle);
	handle.Config.MemoryHandler = VQA_Memory_Handler;
	handle.Config.EventHandler = VQAEventHandler;
	static unsigned char *surface;
	static bool unlocked;
	surface = static_cast<unsigned char *>(handle.Config.MemoryHandler(opaque, VQAMEM_ALLOC, nullptr, 16));
	TEST_CHECK(surface != nullptr, "Allocate a VQA surface");
	auto const address = reinterpret_cast<std::uintptr_t>(surface);
	void *locked = handle.Config.MemoryHandler(opaque, VQAMEM_LOCK, surface, 16);
	VQAClass movie("test.vqa", 0, []() -> void * { return surface; },
		[]() { unlocked = true; return true; }, nullptr);
	handle.Config.Owner = &movie;
	surface[3] = 0;
	handle.Drawer.ScreenOffset = 3;
	VQACBNode codebook{};
	VQAFrameNode frame{};
	frame.Codebook = &codebook;
	handle.UnVQ1 = [](unsigned char *, unsigned char *, unsigned char *output, unsigned long, unsigned long, unsigned long) {
		*output = 0x57;
	};
	unlocked = false;
	VQA_UnVQFrame(&handle, &frame);
	bool const drawn = surface[3] == 0x57 && unlocked;

	AhandleInitParams params{};
	params.Callback2 = VQA_AudioDoneCallback;
	handle.Audio.Buffer = surface;
	handle.Audio.PlayPosition = 3;
	handle.Audio.Block2 = 0;
	short repeats[] = {1};
	handle.Audio.BlockRepeats = repeats;
	bool const audio_done = params.Callback2(&handle, surface + 3) == VQAERR_NONE && repeats[0] == 0;
	bool const wrong_audio = params.Callback2(&handle, surface + 4) == VQAERR_AUDSYNC;
	bool const high_lock = address > 0x100000000ULL && locked == surface;
	handle.Config.MemoryHandler(opaque, VQAMEM_FREE, surface, 0);
	surface = nullptr;
	TEST_CHECK(high_lock && drawn, "VQA allocation, lock, decoder write and unlock preserve a high address");
	TEST_CHECK(audio_done && wrong_audio, "VQA completion callback distinguishes adjacent audio buffers");

	constexpr std::uint32_t record_offset = 16 + 2 * sizeof(std::uint32_t);
	alignas(4) unsigned char tile_bytes[record_offset + sizeof(IsoTileRecord)]{};
	std::uint32_t const tile_header[] = {2, 1, 60, 30, 0, record_offset};
	std::memcpy(tile_bytes, tile_header, sizeof(tile_header));
	auto const *set = reinterpret_cast<IsoTileSet const *>(tile_bytes);
	auto const *record = reinterpret_cast<IsoTileRecord const *>(tile_bytes + record_offset);
	TEST_CHECK(set->Fetch_Record_Pointer(0) == nullptr && set->Fetch_Record_Pointer(1) == record &&
		set->Fetch_Record_Pointer(3) == record, "Packed TMP table preserves missing and present tiles");
	return true;
}
#endif

// In-memory DSurface subclass to exercise DSurface::Draw_Depth_*_Line without DirectDraw.
class MemDSurface final : public DSurface
{
public:
	std::vector<unsigned char> Pixels;
	int PitchBytes;

	MemDSurface(int width, int height) : DSurface(), PitchBytes(width * 2)
	{
		Width = width;
		Height = height;
		BytesPerPixel = 2;
		IsPrimary = false;
		IsVideoRam = false;
		SurfacePtr = NULL;
		Description = NULL;
		Pixels.assign(static_cast<std::size_t>(PitchBytes * height), 0);
		LockPtr = Pixels.data();
	}

	virtual ~MemDSurface(void) override
	{
		SurfacePtr = NULL;
		Description = NULL;
		LockPtr = NULL;
	}

	virtual void * Lock(Point2D point = Point2D(0, 0)) const override
	{
		if (MTRenderQueue::Should_Auto_Flush(this)) {
			MTRenderQueue::Flush();
		}
		XSurface::Lock();
		return const_cast<unsigned char *>(Pixels.data()) + point.Y * PitchBytes + point.X * 2;
	}

	virtual bool Unlock(void) const override
	{
		return XSurface::Unlock();
	}

	virtual bool Can_Lock(int, int) const override { return true; }
	virtual int Bytes_Per_Pixel(void) const override { return 2; }
	virtual int Stride(void) const override { return PitchBytes; }

	virtual bool Fill_Rect(Rect const & rect, int color) override
	{
		return XSurface::Fill_Rect(rect, color);
	}

	virtual bool Fill_Rect(Rect const & cliprect, Rect const & fillrect, int color) override
	{
		return XSurface::Fill_Rect(cliprect, fillrect, color);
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

std::vector<unsigned char> Build_Test_SHP(int width, int height, bool compressed, unsigned char seed)
{
	std::vector<unsigned char> raw(static_cast<std::size_t>(width * height), 0);
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			unsigned char val = static_cast<unsigned char>(1 + ((x * 7 + y * 13 + seed) % 240));
			if (((x + y) & 5) == 0) {
				val = 0;
			}
			raw[static_cast<std::size_t>(y * width + x)] = val;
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

	static_assert(sizeof(SHPStruct) == 8 && sizeof(SHPFrame) == 24 && offsetof(SHPFrame, Offset) == 20);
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

void Init_Color_Mode_And_Palette(PaletteClass & pal)
{
	DSurface::RedLeft = 3;
	DSurface::RedRight = 11;
	DSurface::GreenLeft = 2;
	DSurface::GreenRight = 5;
	DSurface::BlueLeft = 3;
	DSurface::BlueRight = 0;
	DSurface::PrimaryColorMode = COLORMODE_565;
	ConvertClass::Reinitialize_Hicolor_Tables(3, 11, 2, 5, 3, 0);

	for (int i = 0; i < 256; ++i) {
		pal[i] = RGBClass(
			static_cast<unsigned char>((i * 37 + 11) & 0xFF),
			static_cast<unsigned char>((i * 73 + 29) & 0xFF),
			static_cast<unsigned char>((i * 113 + 53) & 0xFF));
	}
}

void Init_Buffers(MemDSurface & target, ZBuffer & zbuf, ABuffer & abuf, Rect const & view_rect, int pan_x, int pan_y)
{
	target.Fill(0x2145);
	for (int y = 0; y < target.Get_Height(); ++y) {
		unsigned short * row = reinterpret_cast<unsigned short *>(target.Pixels.data() + y * target.PitchBytes);
		for (int x = 0; x < target.Get_Width(); ++x) {
			row[x] = static_cast<unsigned short>(((x * 7 + y * 13) & 0x1F) | (((x * 3 + y * 5) & 0x3F) << 5) | (((x + y * 11) & 0x1F) << 11));
		}
	}

	DepthBuffer = &zbuf;
	AlphaBuffer = &abuf;
	zbuf.Fill(0x9000);
	zbuf.Set_Scroll(ZBUFFER_MAX);
	zbuf.Pan(pan_x, pan_y, 0x9000);

	abuf.Fill(0x007F);
	abuf.Set_Scroll(0x8000);
	abuf.Pan(pan_x, pan_y, 0x007F);

	Surface * a_surf = abuf.Get_Surface();
	unsigned short * a_raw = static_cast<unsigned short *>(a_surf->Lock(Point2D(0, 0)));
	int const a_count = a_surf->Get_Width() * a_surf->Get_Height();
	for (int i = 0; i < a_count; ++i) {
		a_raw[i] = ((i % 29) == 0) ? 0 : static_cast<unsigned short>(24 + ((i * 17) % 190));
	}
	a_surf->Unlock();

	TacticalRect = view_rect;
	LogicalSurface = &target;
}

bool Verify_Zero_Byte_Diff(
	char const * label,
	int width,
	RenderSnapshot const & serial_ref,
	RenderSnapshot const & mt_1w,
	RenderSnapshot const & mt_4w,
	RenderSnapshot const & mt_8w)
{
	if (serial_ref.Color != mt_1w.Color || serial_ref.Color != mt_4w.Color || serial_ref.Color != mt_8w.Color) {
		for (std::size_t idx = 0; idx + 1 < serial_ref.Color.size(); idx += 2) {
			unsigned short const sc = *reinterpret_cast<unsigned short const *>(&serial_ref.Color[idx]);
			unsigned short const m1 = *reinterpret_cast<unsigned short const *>(&mt_1w.Color[idx]);
			unsigned short const m4 = *reinterpret_cast<unsigned short const *>(&mt_4w.Color[idx]);
			unsigned short const m8 = *reinterpret_cast<unsigned short const *>(&mt_8w.Color[idx]);
			if (sc != m1 || sc != m4 || sc != m8) {
				int const pix = static_cast<int>(idx / 2);
				std::fprintf(stderr, "  [%s] First color diff at (%d,%d): serial=0x%04X 1w=0x%04X 4w=0x%04X 8w=0x%04X\n",
					label, pix % width, pix / width, sc, m1, m4, m8);
				break;
			}
		}
	}
	if (serial_ref.Depth != mt_1w.Depth || serial_ref.Depth != mt_4w.Depth || serial_ref.Depth != mt_8w.Depth) {
		for (std::size_t idx = 0; idx + 1 < serial_ref.Depth.size(); idx += 2) {
			unsigned short const sz = *reinterpret_cast<unsigned short const *>(&serial_ref.Depth[idx]);
			unsigned short const m1 = *reinterpret_cast<unsigned short const *>(&mt_1w.Depth[idx]);
			unsigned short const m4 = *reinterpret_cast<unsigned short const *>(&mt_4w.Depth[idx]);
			unsigned short const m8 = *reinterpret_cast<unsigned short const *>(&mt_8w.Depth[idx]);
			if (sz != m1 || sz != m4 || sz != m8) {
				int const pix = static_cast<int>(idx / 2);
				std::fprintf(stderr, "  [%s] First Z diff at (%d,%d): serial=0x%04X 1w=0x%04X 4w=0x%04X 8w=0x%04X\n",
					label, pix % width, pix / width, sz, m1, m4, m8);
				break;
			}
		}
	}
	TEST_CHECK(serial_ref.Color == mt_1w.Color, "1-worker Color matches serial");
	TEST_CHECK(serial_ref.Depth == mt_1w.Depth, "1-worker Depth matches serial");
	TEST_CHECK(serial_ref.Alpha == mt_1w.Alpha, "1-worker Alpha matches serial");
	TEST_CHECK(serial_ref.Color == mt_4w.Color, "4-worker Color matches serial");
	TEST_CHECK(serial_ref.Depth == mt_4w.Depth, "4-worker Depth matches serial");
	TEST_CHECK(serial_ref.Alpha == mt_4w.Alpha, "4-worker Alpha matches serial");
	TEST_CHECK(serial_ref.Color == mt_8w.Color, "8-worker odd-band Color matches serial");
	TEST_CHECK(serial_ref.Depth == mt_8w.Depth, "8-worker odd-band Depth matches serial");
	TEST_CHECK(serial_ref.Alpha == mt_8w.Alpha, "8-worker odd-band Alpha matches serial");
	return true;
}

// Test 1: Queued Unit_Blit_Voxel composite snapshots (with immediate EightBitSurface wipe + bridge fudge + predator).
bool Test_Unit_Voxel_Composite_Queue(ConvertClass & conv)
{
	std::printf("[EXT TEST 1] Unit_Blit_Voxel composite snapshot parity & 0 mid-pass flushes...\n");

	int const W = 640;
	int const H = 480;
	Rect const view_rect(0, 16, W, H - 16);

	auto run = [&](bool enable_mt, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, enable_mt, false);
		MTRuntime::Set_Force_Parallel_For_Test(enable_mt && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		MemDSurface target(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		Init_Buffers(target, zbuf, abuf, view_rect, -113, -157);

		BSurface eight_bit(256, 256, 1);
		eight_bit.Fill(0);

		target.Lock();
		if (enable_mt) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
		}

		for (int u = 0; u < 48; ++u) {
			Rect const dirty(40 + (u % 5) * 8, 50 + (u % 4) * 7, 44 + (u % 11), 36 + (u % 15));
			unsigned char * ptr = static_cast<unsigned char *>(eight_bit.Lock(Point2D(0, 0)));
			for (int y = dirty.Y; y < dirty.Y + dirty.Height; ++y) {
				for (int x = dirty.X; x < dirty.X + dirty.Width; ++x) {
					ptr[y * 256 + x] = (((x + y + u) % 6) == 0) ? 0 : static_cast<unsigned char>(1 + ((x * 5 + y * 9 + u * 19) % 245));
				}
			}
			eight_bit.Unlock();

			unsigned flags = SHAPE_ALPHA | SHAPE_ZGRAD;
			if ((u % 4) == 1) {
				flags = SHAPE_ALPHA | SHAPE_TRANSLUCENT25 | SHAPE_ZGRAD;
			} else if ((u % 4) == 2) {
				flags = SHAPE_ALPHA | SHAPE_TRANSLUCENT50 | SHAPE_PREDATOR | SHAPE_ZGRAD;
			} else if ((u % 4) == 3) {
				flags = SHAPE_ALPHA | SHAPE_TRANSLUCENT75 | SHAPE_PREDATOR | SHAPE_ZGRAD;
			}
			Blitter const * blitter = conv.Blitter_From_Flags(static_cast<ShapeFlags_Type>(flags));
			bool const is_pred = (flags & SHAPE_PREDATOR) != 0;
			int const px = (u * 59) % (W - 70) + 10;
			int const py = (u * 43) % (view_rect.Height - 70) + 10;
			Rect drect(px, py, dirty.Width, dirty.Height);
			int const brightness = 450 + (u * 37) % 550;
			unsigned short const tint = ((u % 5) == 0) ? 0x0841 : 0;
			int const zadj = -12 - (u % 30);

			bool const bridge_fudge = ((u % 3) == 0) && dirty.Height > 16;
			if (bridge_fudge) {
				Rect top_s = dirty;
				Rect top_d = drect;
				top_d.Height = dirty.Height - 16;
				top_s.Height = top_d.Height;
				if (!enable_mt || !MTRenderQueue::Try_Enqueue_Bit_Blit(
						target, view_rect, top_d, eight_bit, eight_bit.Get_Rect(), top_s,
						*blitter, zadj - 5, ZGRAD_GROUND, brightness, tint, is_pred)) {
					Bit_Blit(target, view_rect, top_d, eight_bit, eight_bit.Get_Rect(), top_s,
						*blitter, zadj - 5, ZGRAD_GROUND, brightness, tint, 0);
				}

				Rect bot_s = top_s;
				Rect bot_d = top_d;
				bot_d.Y += top_d.Height;
				bot_s.Y += top_s.Height;
				bot_d.Height = 16;
				bot_s.Height = 16;
				if (!enable_mt || !MTRenderQueue::Try_Enqueue_Bit_Blit(
						target, view_rect, bot_d, eight_bit, eight_bit.Get_Rect(), bot_s,
						*blitter, zadj, ZGRAD_90DEG, brightness, tint, is_pred)) {
					Bit_Blit(target, view_rect, bot_d, eight_bit, eight_bit.Get_Rect(), bot_s,
						*blitter, zadj, ZGRAD_90DEG, brightness, tint, 0);
				}
			} else {
				ZGradientType const zg = static_cast<ZGradientType>(u % ZGRAD_COUNT);
				if (!enable_mt || !MTRenderQueue::Try_Enqueue_Bit_Blit(
						target, view_rect, drect, eight_bit, eight_bit.Get_Rect(), dirty,
						*blitter, zadj, zg, brightness, tint, is_pred)) {
					Bit_Blit(target, view_rect, drect, eight_bit, eight_bit.Get_Rect(), dirty,
						*blitter, zadj, zg, brightness, tint, 0);
				}
			}

			// Immediately overwrite EightBitSurface to prove ScratchArena snapshot isolation.
			eight_bit.Fill_Rect(dirty, 0xAA);
		}

		if (enable_mt) {
			MTRenderQueue::End_Pass();
			TEST_CHECK(MTRenderQueue::Stat_Enqueued_Commands() >= 60, "Unit composite blits enqueued");
			TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero mid-pass flushes for Unit_Blit_Voxel");
			TEST_CHECK(MTRenderQueue::Stat_Flush_Count() == 1, "Single End_Pass flush");
		}
		target.Unlock();

		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot s_ref, m1, m4, m8;
	TEST_CHECK(run(false, 1, 32, s_ref), "Serial unit composite succeeded");
	TEST_CHECK(run(true, 1, 32, m1), "1w unit composite succeeded");
	TEST_CHECK(run(true, 4, 32, m4), "4w unit composite succeeded");
	TEST_CHECK(run(true, 8, 17, m8), "8w odd-band unit composite succeeded");
	TEST_CHECK(Verify_Zero_Byte_Diff("UnitComposite", W, s_ref, m1, m4, m8), "Unit composite 0-byte diff");
	std::printf("  PASS (0 byte diffs across 1/4/8w, mid_pass_flushes=0)\n");
	return true;
}

#ifdef RA2_MODERN_BUILD
bool Test_Empty_Iso_Extra(PaletteClass const & pal)
{
	MemDSurface target(64, 64);
	Rect const view = target.Get_Rect();
	ZBuffer zbuf(view);
	ABuffer abuf(view);
	Init_Buffers(target, zbuf, abuf, view, 0, 0);
	LightConvertClass drawer(pal, pal, target);
	IsoTileRecord record{};
	record.IsHasExtraData = true;
	record.ExtraX = 80;
	MTRuntime::Configure(2, true, false);
	MTRenderQueue::Reset_Stats();
	MTRenderQueue::Begin_Pass(&target, view);
	for (Point2D size : {Point2D(3, 0), Point2D(0, 3)}) {
		record.ExtraWidth = size.X;
		record.ExtraHeight = size.Y;
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Iso_Tile(&drawer, nullptr, nullptr, nullptr, &record,
			30, target, -64, 8, view, 0, false, false, false, false, 0), "Handled tile with clipped diamond");
	}
	MTRenderQueue::End_Pass();
	LogicalSurface = nullptr;
	DepthBuffer = nullptr;
	AlphaBuffer = nullptr;
	TEST_CHECK(MTRenderQueue::Stat_Enqueued_Commands() == 0, "Empty tile extras enqueue no commands");
	return true;
}

class RenderTestUnit final : public UnitClass
{
public:
	RenderTestUnit() : UnitClass(NoInitClass{}) {}
	Coord Center_Coord() const override { return Coord(128, 128, 0); }
	int Get_Z_Adjust() const override { return -20; }
	ZGradientType Get_Z_Gradient() const override { return ZGRAD_90DEG; }
	VisualType Visual_Character(bool, HouseClass const *) const override { return VISUAL_NORMAL; }
};

bool Test_Cached_Unit_Scratch(PaletteClass const & pal)
{
	std::printf("[EXT] Cached Techno_Blit_Voxel to EightBitSurface followed by Unit_Blit_Voxel...\n");
	constexpr int unit_count = 4000;
	Rect const view(0, 8, 256, 184);
	BSurface scratch(256, 256, 1);
	ConvertClass scratch_drawer(pal, pal, scratch);
	MemDSurface typical(16, 16);
	ColorScheme scheme;
	scheme.Converter = new LightConvertClass(pal, pal, typical);
	alignas(RenderTestUnit) unsigned char unit_storage[sizeof(RenderTestUnit)]{};
	alignas(UnitTypeClass) unsigned char type_storage[sizeof(UnitTypeClass)]{};
	alignas(HouseClass) unsigned char house_storage[sizeof(HouseClass)]{};
	auto * unit = ::new (unit_storage) RenderTestUnit;
	unit->Class = ::new (type_storage) UnitTypeClass(NoInitClass{});
	unit->House = ::new (house_storage) HouseClass(NoInitClass{});
	unit->House->Scheme = ColorSchemes.ID(&scheme);
	unit->TerrainPalette = true;
	CellClass cell;
	cell.CellID = Cell(0, 0);
	cell.IsMapped = true;
	bool const allocated_map = Map.Array.Length() == 0;
	if (allocated_map) TEST_CHECK(Map.Array.Resize(1), "Allocated a map cell for the unit");
	CellClass * saved_cell = allocated_map ? nullptr : Map.Array[0];
	Map.Array[0] = &cell;
	EightBitSurface = &scratch;
	EightBitDrawer = &scratch_drawer;

	BSurface part(31, 29, 1);
	auto * pixels = static_cast<unsigned char *>(part.Lock());
	for (int i = 0; i < 31 * 29; ++i) pixels[i] = i % 5 == 0 ? 0 : 1 + (i * 11) % 240;
	part.Unlock();
	StaticBufferClass cache(4096);
	auto * entry = cache.Add(part, part.Get_Rect(), -15, -14);
	TEST_CHECK(entry != nullptr, "Cached voxel contains compressed rows");
	Rect const src(0, 0, entry->Width, entry->Height);
	BSurface packed(src.Width, src.Height, 1, entry->Data);
	auto run = [&](int workers, RenderSnapshot & snap) {
		MTRuntime::Configure(workers, workers != 0, false);
		MTRuntime::Set_Force_Parallel_For_Test(workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(workers == 8 ? 17 : 32);
		MTRenderQueue::Reset_Stats();
		MemDSurface target(256, 192);
		ZBuffer zbuf(view);
		ABuffer abuf(view);
		Init_Buffers(target, zbuf, abuf, view, -17, -29);
		auto const initial_color = target.Pixels;
		scratch.Fill(0);
		LogicalSurface = &scratch;
		if (workers != 0) MTRenderQueue::Begin_Pass(&target, view);
		for (int i = 0; i < unit_count; ++i) {
			UnitCompositeDirtyRect = RECT_NONE;
			for (int layer = 0; layer < 2; ++layer) {
				Point2D const point(128 + 3 * layer, 128 + 2 * layer);
				auto const flags = layer ? SHAPE_TRANSLUCENT50 : SHAPE_NORMAL;
				unsigned short const tint = (i % 3 == 0) ? 0x0841 : 0;
				if (workers != 0) {
					unit->Techno_Blit_Voxel(*entry, point, scratch.Get_Rect(), flags, NORMAL_LIGHT, tint);
				} else {
					Rect const dst(point.X + entry->X, point.Y + entry->Y, src.Width, src.Height);
					auto const * blitter = scratch_drawer.RLEBlitter_From_Flags(flags);
					TEST_CHECK(RLE_Blit(scratch, scratch.Get_Rect(), dst, static_cast<Surface const &>(packed),
						src, src, *blitter, -20, ZGRAD_90DEG, NORMAL_LIGHT, 0, nullptr, Point2D(0, 0), tint),
						"Scalar reference draws cached RLE");
					UnitCompositeDirtyRect = Union(UnitCompositeDirtyRect, dst);
				}
			}
			unit->Unit_Blit_Voxel(&target, Point2D(20 + (i * 29) % 210, 20 + (i * 19) % 142),
				view, 700 + (i * 29) % 300, 0);
			scratch.Fill_Rect(UnitCompositeDirtyRect, 0);
		}
		if (workers != 0) {
			TEST_CHECK(MTRenderQueue::Stat_Enqueued_Commands() == unit_count, "One queued final composite per unit");
			MTRenderQueue::End_Pass();
			TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Scratch RLE never flushes pending composites");
			TEST_CHECK(MTRenderQueue::Stat_Flush_Count() == 1, "All final composites share one flush");
		}
		TEST_CHECK(target.Pixels != initial_color, "Cached units paint visible pixels");
		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);

		if (workers != 0) {
			LogicalSurface = &target;
			MTRenderQueue::Begin_Pass(&target, view);
			Surface * const shared[] = {LogicalSurface, zbuf.Get_Surface(), abuf.Get_Surface()};
			for (int i = 0; i < 3; ++i) {
				TEST_CHECK(MTRenderQueue::Try_Enqueue_Fill_Rect(target, Rect(20, 30, 10, 2), i), "Queued direct-lock probe");
				shared[i]->Lock();
				shared[i]->Unlock();
				TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == i + 1, "Direct color, depth and alpha locks flush");
			}
			BSurface alpha_scratch(96, 96, 2);
			Surface * const scratch_surfaces[] = {&scratch, &alpha_scratch};
			RLEBlitter const * const readers[] = {scratch_drawer.RLEBlitter_From_Flags(SHAPE_ZREAD),
				scheme.Converter->RLEBlitter_From_Flags(SHAPE_ALPHA)};
			for (int i = 0; i < 2; ++i) {
				TEST_CHECK(MTRenderQueue::Try_Enqueue_Fill_Rect(target, Rect(20, 30, 10, 2), i), "Queued scratch dependency probe");
				Surface & dest = *scratch_surfaces[i];
				TEST_CHECK(readers[i] != nullptr && RLE_Blit(dest, dest.Get_Rect(), Rect(32, 32, src.Width, src.Height),
					packed, src, src, *readers[i]), "Depth and alpha readers draw on scratch");
				TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 4 + i, "Dependent scratch draws flush once");
			}
			for (int i = 0; i < 3; ++i) {
				BSurface alias(1, 1, 2, shared[i]->Lock(Point2D(20, 30)));
				shared[i]->Unlock();
				TEST_CHECK(MTRenderQueue::Try_Enqueue_Fill_Rect(target, Rect(20, 30, 10, 2), 7), "Queued alias probe");
				auto const * pixel = static_cast<unsigned short const *>(alias.Lock());
				TEST_CHECK(i != 0 || *pixel == 7, "Aliased lock sees queued color");
				alias.Unlock();
				TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 6 + i, "Aliased color, depth and alpha locks flush once");
			}
			MTRenderQueue::End_Pass();
		}
		LogicalSurface = nullptr;
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};
	RenderSnapshot serial, m1, m4, m8;
	bool const ok = run(0, serial) && run(1, m1) && run(4, m4) && run(8, m8)
		&& Verify_Zero_Byte_Diff("CachedUnitScratch", 256, serial, m1, m4, m8);
	EightBitSurface = nullptr;
	EightBitDrawer = nullptr;
	Map.Array[0] = saved_cell;
	if (allocated_map) Map.Array.Clear();
	if (ok) std::printf("  PASS (%d cached draws, %d unit composites, 1 end flush, 0 mid-pass flushes, 0-byte Color/Z/A diff at 1/4/8 workers)\n",
		2 * unit_count, unit_count);
	return ok;
}
#endif

// Test 2: Techno_Blit_Voxel RLE cached voxels + shadows + VoxelStaticBuffer.Reset() overflow flush safety.
bool Test_Techno_Rle_Voxel_And_Cache_Reset(ConvertClass & conv)
{
	std::printf("[EXT TEST 2] Techno_Blit_Voxel RLE cache + shadows + cache-reset flush safety...\n");

	int const W = 640;
	int const H = 480;
	Rect const view_rect(0, 16, W, H - 16);

	auto fill_voxel_surf = [](BSurface & s, int seed) {
		int const w = s.Get_Width();
		int const h = s.Get_Height();
		unsigned char * p = static_cast<unsigned char *>(s.Lock(Point2D(0, 0)));
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				p[y * w + x] = (((x * 3 + y * 5 + seed) % 7) == 0) ? 0 : static_cast<unsigned char>(1 + ((x * 11 + y * 7 + seed * 13) % 240));
			}
		}
		s.Unlock();
	};

	auto run_normal = [&](bool enable_mt, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, enable_mt, false);
		MTRuntime::Set_Force_Parallel_For_Test(enable_mt && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		MemDSurface target(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		Init_Buffers(target, zbuf, abuf, view_rect, -77, -141);

		VoxelStaticBuffer.Reset();
		std::vector<StaticBufferClass::Entry *> entries;
		BSurface src(46, 52, 1);
		for (int e = 0; e < 24; ++e) {
			fill_voxel_surf(src, e + 3);
			SurfaceRegion reg;
			reg.Bounds = Rect(0, 0, 46, 52);
			reg.Point = Point2D(-23, -26);
			StaticBufferClass::Entry * ent = VoxelStaticBuffer.Add(src, reg);
			TEST_CHECK(ent != nullptr, "VoxelStaticBuffer.Add succeeded");
			entries.push_back(ent);
		}

		target.Lock();
		if (enable_mt) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
		}

		for (int i = 0; i < 60; ++i) {
			StaticBufferClass::Entry const & ent = *entries[static_cast<std::size_t>(i % entries.size())];
			bool const is_shadow = (i % 3) == 0;
			ShapeFlags_Type flags = is_shadow
				? static_cast<ShapeFlags_Type>(SHAPE_DARKEN | SHAPE_ZGRAD)
				: (((i % 5) == 0)
					? static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_TRANSLUCENT50 | SHAPE_PREDATOR | SHAPE_ZGRAD)
					: static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_ZGRAD));
			RLEBlitter const * rle_blit = conv.RLEBlitter_From_Flags(flags);
			TEST_CHECK(rle_blit != nullptr, "RLEBlitter resolved");
			int const px = ((i * 67) % (W + 20)) - 10;
			int const py = ((i * 39) % (view_rect.Height + 20)) - 10;
			Rect const dst_rect(ent.X + px, ent.Y + py, ent.Width, ent.Height);
			Rect const src_rect(0, 0, ent.Width, ent.Height);
			int const brightness = is_shadow ? NORMAL_LIGHT : (380 + (i * 41) % 620);
			unsigned short const tint = (!is_shadow && (i % 7) == 0) ? 0x1042 : 0;
			ZGradientType const zg = static_cast<ZGradientType>(i % ZGRAD_COUNT);
			int const zadj = -8 - (i % 25);

			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Rle_Blit(
					target, view_rect, dst_rect, ent.Data, src_rect, src_rect,
					*rle_blit, zadj, zg, brightness, tint, (flags & SHAPE_PREDATOR) != 0, true)) {
				BSurface bsurf(ent.Width, ent.Height, 1, ent.Data);
				RLE_Blit(target, view_rect, dst_rect, bsurf, bsurf.Get_Rect(), bsurf.Get_Rect(),
					*rle_blit, zadj, zg, brightness, 0, NULL, Point2D(0, 0), tint);
			}
		}

		if (enable_mt) {
			MTRenderQueue::End_Pass();
			TEST_CHECK(MTRenderQueue::Stat_Enqueued_Commands() == 60, "All 60 cached RLE voxels/shadows enqueued");
			TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero mid-pass flushes for cached RLE voxels/shadows");
		}
		target.Unlock();

		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot s_ref, m1, m4, m8;
	TEST_CHECK(run_normal(false, 1, 32, s_ref), "Serial RLE voxel succeeded");
	TEST_CHECK(run_normal(true, 1, 32, m1), "1w RLE voxel succeeded");
	TEST_CHECK(run_normal(true, 4, 32, m4), "4w RLE voxel succeeded");
	TEST_CHECK(run_normal(true, 8, 17, m8), "8w odd-band RLE voxel succeeded");
	TEST_CHECK(Verify_Zero_Byte_Diff("RleVoxelNormal", W, s_ref, m1, m4, m8), "Cached RLE voxel 0-byte diff");

	// Subtest 2B: Simulate VoxelStaticBuffer.Reset() mid-pass and overwrite old buffer with poison.
	auto run_reset = [&](bool enable_mt, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, enable_mt, false);
		MTRuntime::Set_Force_Parallel_For_Test(enable_mt && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		MemDSurface target(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		Init_Buffers(target, zbuf, abuf, view_rect, -55, -88);

		StaticBufferClass small_cache(32768);
		BSurface src(40, 44, 1);

		target.Lock();
		if (enable_mt) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
			// Calling Flush_For_Voxel_Cache_Reset when no voxel refs are queued must be a no-op.
			MTRenderQueue::Flush_For_Voxel_Cache_Reset();
			TEST_CHECK(MTRenderQueue::Stat_Voxel_Cache_Reset_Flushes() == 0, "Empty cache reset is no-op");
		}

		RLEBlitter const * rle_blit = conv.RLEBlitter_From_Flags(static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_ZGRAD));
		int cache_resets = 0;
		for (int k = 0; k < 28; ++k) {
			fill_voxel_surf(src, k);
			SurfaceRegion reg;
			reg.Bounds = Rect(0, 0, 40, 44);
			reg.Point = Point2D(-20, -22);
			StaticBufferClass::Entry * ent = small_cache.Add(src, reg);
			if (ent == nullptr) {
				if (enable_mt) {
					MTRenderQueue::Flush_For_Voxel_Cache_Reset();
				}
				small_cache.Reset();
				// Poison entire old buffer before repopulating at offset 0.
				std::memset(small_cache.Reserve(0), 0xCC, 32768);
				small_cache.Reset();
				++cache_resets;
				ent = small_cache.Add(src, reg);
			}
			TEST_CHECK(ent != nullptr, "small_cache.Add succeeded");
			int const px = 60 + ((k * 47) % (W - 120));
			int const py = 40 + ((k * 31) % (view_rect.Height - 100));
			Rect const dst_rect(ent->X + px, ent->Y + py, ent->Width, ent->Height);
			Rect const src_rect(0, 0, ent->Width, ent->Height);
			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Rle_Blit(
					target, view_rect, dst_rect, ent->Data, src_rect, src_rect,
					*rle_blit, -10 - k, ZGRAD_90DEG, 800, 0, false, true)) {
				BSurface bsurf(ent->Width, ent->Height, 1, ent->Data);
				RLE_Blit(target, view_rect, dst_rect, bsurf, bsurf.Get_Rect(), bsurf.Get_Rect(),
					*rle_blit, -10 - k, ZGRAD_90DEG, 800, 0, NULL, Point2D(0, 0), 0);
			}
		}

		TEST_CHECK(cache_resets >= 1, "At least one cache overflow reset occurred");
		if (enable_mt) {
			MTRenderQueue::End_Pass();
			TEST_CHECK(MTRenderQueue::Stat_Voxel_Cache_Reset_Flushes() == cache_resets, "Cache-reset flush count matches resets");
			TEST_CHECK(MTRenderQueue::Stat_Flush_Count() == cache_resets + 1, "Cache-reset flushes + End_Pass flush");
		}
		target.Unlock();

		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot rs_ref, rm1, rm4, rm8;
	TEST_CHECK(run_reset(false, 1, 32, rs_ref), "Serial cache-reset succeeded");
	TEST_CHECK(run_reset(true, 1, 32, rm1), "1w cache-reset succeeded");
	TEST_CHECK(run_reset(true, 4, 32, rm4), "4w cache-reset succeeded");
	TEST_CHECK(run_reset(true, 8, 17, rm8), "8w odd-band cache-reset succeeded");
	TEST_CHECK(Verify_Zero_Byte_Diff("RleVoxelReset", W, rs_ref, rm1, rm4, rm8), "Cache-reset 0-byte diff");

	constexpr int cache_mib = sizeof(void *) == 8 ? 64 : 32;
	VoxelStaticBuffer.Reset();
	TEST_CHECK(VoxelStaticBuffer.Reserve(cache_mib * 1024 * 1024) != nullptr, "Full architecture-specific pose arena is available");
	VoxelStaticBuffer.Reset();

	std::printf("  PASS (0 unexpected flushes, 0 byte diffs after poison overwrite, %d MiB voxel arena)\n", cache_mib);
	return true;
}

bool Test_House_Neutral_Pose(PaletteClass const & palette)
{
	Rect const frame(0, 0, 64, 56);
	Rect const shape(0, 0, 13, 21);
	SurfaceRegion const region{Point2D(0, 0), shape};
	BSurface source(shape.Width, shape.Height, 1);
	auto fill = [&](int seed) {
		auto * p = static_cast<unsigned char *>(source.Lock());
		for (int y = 0; y < shape.Height; ++y) {
			for (int x = 0; x < shape.Width; ++x) {
				bool const edge_run = (x == 0 || x == shape.Width - 1) && y < shape.Height - 1;
				*p++ = edge_run || ((x + y + seed) % 5 == 0 && x != shape.Width - 1) ? 0 : 16 + (x + seed) % 2;
			}
		}
		source.Unlock();
	};
	fill(0);
	VoxelStaticBuffer.Reset();
	auto * original = VoxelStaticBuffer.Add(source, region);
	VoxelIndexClass index;
	TEST_CHECK(original && index.Add_Index(37, original), "One indexed pose serves both houses");

	MemDSurface target(frame.Width, frame.Height), reference(frame.Width, frame.Height);
	BSurface scratch(frame.Width, frame.Height, 1), expected(frame.Width, frame.Height, 1);
	scratch.Fill(51);
	expected.Fill(51);
	PaletteClass other = palette;
	std::swap(other[16], other[17]);
	ConvertClass red8(palette, palette, scratch), blue8(other, palette, scratch);
	ConvertClass red16(palette, palette, target), blue16(other, palette, target);
	TEST_CHECK(red8.Convert_Pixel(16) != blue8.Convert_Pixel(16) && red16.Convert_Pixel(16) != blue16.Convert_Pixel(16),
		"House converters have distinct remap colors");

	ZBuffer depth(frame);
	ABuffer alpha(frame);
	Init_Buffers(target, depth, alpha, frame, 0, 0);
	reference.Pixels = target.Pixels;
	MTRuntime::Configure(4, true, false);
	MTRenderQueue::Set_Band_Height_For_Test(7);
	MTRenderQueue::Reset_Stats();
	MTRenderQueue::Begin_Pass(&target, frame);
	auto draw = [&](StaticBufferClass::Entry * pose, Rect dst, ConvertClass & house8, ConvertClass & house16, bool queue) {
		BSurface rows(shape.Width, shape.Height, 1, pose->Data);
		auto const & blit8 = *house8.RLEBlitter_From_Flags(SHAPE_NORMAL);
		TEST_CHECK(RLE_Blit(expected, frame, dst, rows, shape, shape, blit8), "Reference draws the packed pose");
		TEST_CHECK(MTRenderQueue::Try_Blit_Cached_Voxel_Color(scratch, frame, dst, pose->Data, house8, blit8),
			"Decoded scratch pose uses the current house converter");
		if (queue) {
			auto const & blit16 = *house16.RLEBlitter_From_Flags(SHAPE_NORMAL);
			TEST_CHECK(RLE_Blit(reference, frame, dst, rows, shape, shape, blit16), "Reference draws the house-colored RGB565 pose");
			TEST_CHECK(MTRenderQueue::Try_Enqueue_Rle_Blit(target, frame, dst, pose->Data, shape, shape, blit16,
				0, ZGRAD_90DEG, NORMAL_LIGHT, 0, false, true), "House-colored RGB565 pose spans worker bands");
		}
		return true;
	};
	TEST_CHECK(draw(index[37], Rect(-2, -3, shape.Width, shape.Height), red8, red16, true), "First house clips top and left");
	TEST_CHECK(draw(index[37], Rect(21, 5, shape.Width, shape.Height), blue8, blue16, true), "Second house reuses the indexed pose");
	TEST_CHECK(index.Count() == 1 && index[37] == original, "Both draws share one allocation and key");
	{
		Rect const window(0, 3, shape.Width, shape.Height);
		Rect const dst(42, 1, shape.Width, shape.Height);
		BSurface rows(shape.Width, shape.Height, 1, original->Data);
		auto const & blit = *red16.RLEBlitter_From_Flags(SHAPE_NORMAL);
		TEST_CHECK(RLE_Blit(reference, frame, dst, rows, window, shape, blit), "Reference uses a nonzero RLE source window");
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Rle_Blit(target, frame, dst, original->Data, window, shape, blit,
			0, ZGRAD_90DEG, NORMAL_LIGHT, 0, false, true), "Clipped RLE source window starts at the first encoded row");
	}

	fill(3);
	auto * stale_candidate = VoxelStaticBuffer.Add(source, region);
	TEST_CHECK(stale_candidate && stale_candidate != original, "Unindexed insertion candidate occupies the old arena");
	index.Clear();
	struct RejectFirst {
		VoxelIndexClass & Index;
		int Calls{};
		bool Add_Index(int key, StaticBufferClass::Entry * entry) {
			return ++Calls > 1 && Index.Add_Index(key, entry);
		}
	} retry{index};
	auto * rebuilt = Index_Voxel_Pose(retry, 37, stale_candidate, source, region);
	TEST_CHECK(rebuilt == original && rebuilt != stale_candidate, "Retry re-encodes at the new arena cursor");
	TEST_CHECK(retry.Calls == 2 && index[37] == rebuilt, "Retry indexes only the rebuilt entry");
	TEST_CHECK(MTRenderQueue::Stat_Voxel_Cache_Reset_Flushes() == 1, "Both pending draws finish before address reuse");
	TEST_CHECK(draw(index[37], Rect(4, 25, shape.Width, shape.Height), blue8, blue16, false), "Reused address decodes the new pose");
	fill(4);
	index.Clear();
	rebuilt = Reset_And_Add_Voxel_Pose(source, region);
	TEST_CHECK(rebuilt == original, "Decoded-only reset reuses the same address");
	TEST_CHECK(draw(rebuilt, Rect(39, 29, shape.Width, shape.Height), red8, red16, true), "Decoded-only reset refreshes neutral pixels");
	MTRenderQueue::End_Pass();
	std::vector<unsigned char> actual8, expected8;
	Copy_Surface_Bytes(scratch, actual8);
	Copy_Surface_Bytes(expected, expected8);
	TEST_CHECK(actual8 == expected8 && target.Pixels == reference.Pixels, "Clipped cross-house scratch and RGB565 draws match packed RLE byte-for-byte");
	TEST_CHECK(MTRenderQueue::Stat_Voxel_Cache_Reset_Flushes() == 1, "Decoded-only reset avoids an extra queue flush");
	DepthBuffer = nullptr;
	AlphaBuffer = nullptr;
	LogicalSurface = nullptr;
	VoxelStaticBuffer.Reset();
	std::printf("  PASS (2 house palettes, 1 pose key, clipped 8-bit and RGB565 parity across 2 arena resets)\n");
	return true;
}

// Test 3: SHAPE_PREDATOR causality -- interior band-parallel AND right-edge 3px cross-band ordering.
bool Test_Shape_Predator_Causality(ConvertClass & conv)
{
	std::printf("[EXT TEST 3] SHAPE_PREDATOR interior row-safe + right-edge 3px cross-band parity...\n");

	int const W = 640;
	int const H = 480;
	Rect const view_rect(0, 16, W, H - 16);

	std::vector<unsigned char> shp_rle = Build_Test_SHP(42, 48, true, 31);
	std::vector<unsigned char> shp_raw = Build_Test_SHP(38, 44, false, 77);
	ShapeSet const * rle_set = reinterpret_cast<ShapeSet const *>(shp_rle.data());
	ShapeSet const * raw_set = reinterpret_cast<ShapeSet const *>(shp_raw.data());

	ShapeFlags_Type const pred_modes[6] = {
		static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT25 | SHAPE_PREDATOR | SHAPE_ALPHA),
		static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT50 | SHAPE_PREDATOR | SHAPE_ALPHA),
		static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT75 | SHAPE_PREDATOR | SHAPE_ALPHA),
		static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT25 | SHAPE_PREDATOR),
		static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT50 | SHAPE_PREDATOR),
		static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT75 | SHAPE_PREDATOR),
	};

	// Subtest 3A: Interior predator sprites (strictly within row pitch) must run fully band-parallel.
	auto run_interior = [&](bool enable_mt, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, enable_mt, false);
		MTRuntime::Set_Force_Parallel_For_Test(enable_mt && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		MemDSurface target(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		Init_Buffers(target, zbuf, abuf, view_rect, -91, -123);

		target.Lock();
		if (enable_mt) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
		}

		for (int i = 0; i < 36; ++i) {
			int const sx = 20 + (i * 53) % (W - 90);
			int const sy = 8 + (i * 29) % (view_rect.Height - 60);
			ShapeSet const * shp = (i & 1) ? rle_set : raw_set;
			Draw_Shape(target, conv, shp, 0, Point2D(sx, sy), view_rect, pred_modes[i % 6], nullptr, -20 - (i % 15), ZGRAD_90DEG, 750);
		}

		if (enable_mt) {
			MTRenderQueue::End_Pass();
			TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Interior predator has 0 mid-pass flushes");
			TEST_CHECK(MTRenderQueue::Stat_Cross_Band_Commands() == 0, "Interior predator runs band-parallel (0 cross-band)");
		}
		target.Unlock();

		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot is_ref, im1, im4, im8;
	TEST_CHECK(run_interior(false, 1, 32, is_ref), "Serial interior predator");
	TEST_CHECK(run_interior(true, 1, 32, im1), "1w interior predator");
	TEST_CHECK(run_interior(true, 4, 32, im4), "4w interior predator");
	TEST_CHECK(run_interior(true, 8, 17, im8), "8w odd-band interior predator");
	TEST_CHECK(Verify_Zero_Byte_Diff("PredatorInterior", W, is_ref, im1, im4, im8), "Interior predator 0-byte diff");

	// Subtest 3B: Right-edge predator sprites touching x = W - 1 across band boundaries,
	// sandwiched between BEFORE and AFTER sprites touching (0..3, next_row) in sibling band.
	auto run_edge = [&](bool enable_mt, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, enable_mt, false);
		MTRuntime::Set_Force_Parallel_For_Test(enable_mt && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		MemDSurface target(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		Init_Buffers(target, zbuf, abuf, view_rect, -41, -73);

		target.Lock();
		if (enable_mt) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
		}

		// BEFORE sprites on left edge (x=0..40) across band boundaries.
		for (int i = 0; i < 6; ++i) {
			Draw_Shape(target, conv, rle_set, 0, Point2D(0, 10 + i * 32), view_rect,
				static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_ZWRITE | SHAPE_ALPHA),
				nullptr, -15, ZGRAD_90DEG, 900);
		}

		// Right-edge predator sprites (x + width == W, spilling dptr[1..3] into (0..2, y+1)).
		for (int i = 0; i < 6; ++i) {
			ShapeSet const * shp = (i & 1) ? rle_set : raw_set;
			int const w = (i & 1) ? 42 : 38;
			Draw_Shape(target, conv, shp, 0, Point2D(W - w, 8 + i * 32), view_rect,
				pred_modes[i % 6], nullptr, -25, ZGRAD_90DEG, 850);
		}

		// AFTER sprites on left edge (x=0..40) overwriting (0..2, y+1) AFTER the right-edge predator reads them.
		for (int i = 0; i < 6; ++i) {
			Draw_Shape(target, conv, raw_set, 0, Point2D(0, 12 + i * 32), view_rect,
				static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_ZWRITE | SHAPE_ALPHA),
				nullptr, -35, ZGRAD_90DEG, 700);
		}

		if (enable_mt) {
			MTRenderQueue::End_Pass();
			TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Edge predator has 0 mid-pass flushes");
			TEST_CHECK(MTRenderQueue::Stat_Cross_Band_Commands() == 6, "Right-edge predators routed to ordered cross-band");
		}
		target.Unlock();

		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot es_ref, em1, em4, em8;
	TEST_CHECK(run_edge(false, 1, 32, es_ref), "Serial edge predator");
	TEST_CHECK(run_edge(true, 1, 32, em1), "1w edge predator");
	TEST_CHECK(run_edge(true, 4, 32, em4), "4w edge predator");
	TEST_CHECK(run_edge(true, 8, 17, em8), "8w odd-band edge predator");
	TEST_CHECK(Verify_Zero_Byte_Diff("PredatorRightEdge", W, es_ref, em1, em4, em8), "Right-edge predator 0-byte diff");
	std::printf("  PASS (Interior: 0 cross-band; Right-edge 3px spill: 6 cross-band, 0 mid-pass flushes, 0 byte diffs)\n");
	return true;
}

// Test 4: Batched Draw_Objects simulation with particles, 3D depth-shaded lines, target lasers,
// radial ellipses/AA lines, laser/sonic/magnetic waves, and concurrent background mouse thread.
bool Test_Batched_Draw_Objects_Primitives_And_Waves(ConvertClass & conv)
{
	std::printf("[EXT TEST 4] Batched Draw_Objects (particles, 3D lines, lasers, ellipses, waves, mouse safety)...\n");

	int const W = 640;
	int const H = 480;
	Rect const view_rect(0, 16, W, H - 16);

	WaveClass::Init_Statics();
	std::vector<unsigned char> shp_rle = Build_Test_SHP(48, 56, true, 53);
	ShapeSet const * rle_set = reinterpret_cast<ShapeSet const *>(shp_rle.data());

	// Prepare synthetic polygon spans for waves across all 8 directions.
	std::vector<Point2D> wave_spans(64);
	for (int i = 0; i < 64; ++i) {
		int const half = 8 + ((i < 32) ? i : (63 - i));
		wave_spans[static_cast<std::size_t>(i)] = Point2D(120 - half, 120 + half);
	}

	auto compute_wave_offsets = [](int stride_pixels, int dir, int out_offsets[13]) {
		int dir_strides[FACING_COUNT];
		dir_strides[FACING_N] = -stride_pixels;
		dir_strides[FACING_NE] = 1 - stride_pixels;
		dir_strides[FACING_E] = 1;
		dir_strides[FACING_SE] = stride_pixels + 1;
		dir_strides[FACING_S] = stride_pixels;
		dir_strides[FACING_SW] = stride_pixels - 1;
		dir_strides[FACING_W] = -1;
		dir_strides[FACING_NW] = -1 - stride_pixels;
		out_offsets[0] = 0;
		out_offsets[1] = 0;
		for (int k = 2; k <= 6; ++k) out_offsets[k] = 1 * dir_strides[dir];
		for (int k = 7; k <= 9; ++k) out_offsets[k] = 2 * dir_strides[dir];
		for (int k = 10; k <= 12; ++k) out_offsets[k] = 3 * dir_strides[dir];
	};

	auto serial_particle_pixel = [](MemDSurface & surf, Rect const & clip, Point2D const & pixel, int zdepth, int r, int g, int b) {
		if (!clip.Is_Point_Within(pixel)) return;
		Point2D const a_pt = pixel - Point2D(0, AlphaBuffer->Get_Bounds().Y);
		int const alpha = *reinterpret_cast<unsigned short const *>(AlphaBuffer->Get_Buffer_Offset(a_pt));
		if (alpha == 0) return;
		Point2D const z_pt = pixel - Point2D(0, DepthBuffer->Get_Bounds().Y);
		int const depth = *reinterpret_cast<unsigned short const *>(DepthBuffer->Get_Buffer_Offset(z_pt));
		if (zdepth < depth) {
			if (alpha < 127) {
				r = (r * alpha) >> 7;
				g = (g * alpha) >> 7;
				b = (b * alpha) >> 7;
			}
			surf.Put_Pixel(pixel, static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(r, g, b)));
		}
	};

	auto serial_wave_laser = [](MemDSurface & surf, Rect const & clip, Point2D const * spans, int start_y, int end_y, int xoff, int zpix, int laser_ec, int tac_y) {
		unsigned short * buf = static_cast<unsigned short *>(surf.Lock());
		unsigned short const base_z = DepthBuffer->Get_Scroll_Delta(start_y);
		unsigned short depth = static_cast<unsigned short>(base_z - zpix - 2);
		auto const zoff = DepthBuffer->Get_Buffer_Offset(Point2D(0, start_y - tac_y));
		bool const unwrapped = (zoff + static_cast<unsigned int>(2 * (surf.Get_Width() + (end_y - start_y + 1) * DepthBuffer->Get_Buffer_Width())) < DepthBuffer->Get_Buffer_End());
		int const top = unwrapped ? clip.Y : (clip.Y + 2);
		int const bottom = unwrapped ? (clip.Y + clip.Height) : (clip.Y + clip.Height - 2);
		int const left = unwrapped ? clip.X : (clip.X + 2);
		int const right = unwrapped ? (clip.X + clip.Width) : (clip.X + clip.Width - 2);
		int const stride = surf.Stride() >> 1;
		for (int y = start_y, i = 0; y <= end_y; ++y, ++i, --depth) {
			if (y >= top && y <= bottom) {
				int const xs = std::max(spans[i].X + xoff, left);
				int const xe = std::min(spans[i].Y + xoff, right);
				for (int x = xs; x <= xe; ++x) {
					unsigned short const zval = *reinterpret_cast<unsigned short const *>(DepthBuffer->Get_Buffer_Offset(Point2D(x, y - tac_y)));
					if (zval > depth) {
						unsigned short * p = &buf[y * stride + x];
						RGBClass const rgb = DSurface::Deconstruct_Hicolor_Pixel(*p);
						int const r = rgb.Get_Red() + ((laser_ec * 64) >> 8);
						int const g = rgb.Get_Green();
						int const b = rgb.Get_Blue() + ((laser_ec * 96) >> 8);
						*p = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(std::min(255, r), std::min(255, g), std::min(255, b)));
					}
				}
			}
		}
		surf.Unlock();
	};

	auto serial_wave_distort = [&](MemDSurface & surf, Rect const & clip, Point2D const * spans, int start_y, int end_y, int xoff, int yoff, int zpix, int dir, int wave_ec, Point2D mid, int const off[13], bool mag, int tac_y) {
		unsigned short * buf = static_cast<unsigned short *>(surf.Lock());
		auto const zoff = DepthBuffer->Get_Buffer_Offset(Point2D(0, start_y - tac_y));
		bool const unwrapped = (zoff + static_cast<unsigned int>(2 * (surf.Get_Width() + (end_y - start_y + 1) * DepthBuffer->Get_Buffer_Width())) < DepthBuffer->Get_Buffer_End());
		int const top = unwrapped ? (clip.Y + 3) : (clip.Y + 2);
		int const bottom = unwrapped ? (clip.Y + clip.Height - 3) : (clip.Y + clip.Height - 2);
		int const left = unwrapped ? (clip.X + 3) : (clip.X + 2);
		int const right = unwrapped ? (clip.X + clip.Width - 3) : (clip.X + clip.Width - 2);
		int const stride = surf.Stride() >> 1;
		bool const top_down = (dir > FACING_NE && dir < FACING_W);

		auto apply = [&](int x, int ypos, unsigned short * dest) {
			int const rad = RadiusTable[ypos][std::abs(x - mid.X - xoff)];
			if (mag) {
				int amp = std::abs(SineTable2[wave_ec + rad]);
				if (amp >= 9) amp = 9;
				RGBClass const rgb = DSurface::Deconstruct_Hicolor_Pixel(dest[off[amp]]);
				int const mult = IntensityTable[amp];
				int r = rgb.Get_Red() + ((rgb.Get_Red() * (mult / 2)) >> 8);
				int b = rgb.Get_Blue() + ((rgb.Get_Blue() * mult * 4) >> 8);
				*dest = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(std::min(255, r), rgb.Get_Green(), std::min(255, b)));
			} else {
				int const amp = std::abs(SineTable[wave_ec + rad]);
				RGBClass const rgb = DSurface::Deconstruct_Hicolor_Pixel(dest[off[amp]]);
				int const mult = IntensityTable[amp];
				int g = rgb.Get_Green() + ((rgb.Get_Green() * mult) >> 8);
				int b = rgb.Get_Blue() + ((rgb.Get_Blue() * mult) >> 8);
				*dest = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(rgb.Get_Red(), std::min(255, g), std::min(255, b)));
			}
		};

		if (top_down) {
			unsigned short zval = static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(zpix) - static_cast<unsigned short>(start_y) - 2);
			for (int y = start_y, i = 0; y <= end_y; ++y, ++i, --zval) {
				if (y >= top && y <= bottom) {
					int const xs = std::max(spans[i].X + xoff, left);
					int const xe = std::min(spans[i].Y + xoff, right);
					int const ypos = std::abs(y - yoff - mid.Y);
					for (int x = xs; x <= xe; ++x) {
						if (*reinterpret_cast<unsigned short const *>(DepthBuffer->Get_Buffer_Offset(Point2D(x, y - tac_y))) > zval) {
							apply(x, ypos, &buf[y * stride + x]);
						}
					}
				}
			}
		} else {
			unsigned short zval = static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(end_y) - static_cast<unsigned short>(zpix) - 2);
			for (int y = end_y, i = end_y - start_y; y >= start_y; --y, --i, ++zval) {
				if (y >= top && y <= bottom) {
					int const xs = std::max(spans[i].X + xoff, left);
					int const xe = std::min(spans[i].Y + xoff, right);
					int const ypos = std::abs(y - yoff - mid.Y);
					for (int x = xe; x >= xs; --x) {
						if (*reinterpret_cast<unsigned short const *>(DepthBuffer->Get_Buffer_Offset(Point2D(x, y - tac_y))) > zval) {
							apply(x, ypos, &buf[y * stride + x]);
						}
					}
				}
			}
		}
		surf.Unlock();
	};

	bool const dash_pat[16] = {
		true, false, true, false, true, false, true, false,
		true, false, true, false, true, false, true, false
	};

	auto run = [&](bool enable_mt, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, enable_mt, false);
		MTRuntime::Set_Force_Parallel_For_Test(enable_mt && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		MemDSurface target(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		Init_Buffers(target, zbuf, abuf, view_rect, -137, -193);

		target.Lock();
		if (enable_mt) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
		}

		// Background mouse thread stress checking non-owner isolation while pass runs.
		std::atomic<bool> stop_mouse{false};
		std::atomic<int> bad_mouse_checks{0};
		std::thread mouse_thread;
		struct MouseGuard {
			std::atomic<bool> & stop;
			std::thread & th;
			~MouseGuard() {
				stop.store(true, std::memory_order_relaxed);
				if (th.joinable()) th.join();
			}
		} mouse_guard{stop_mouse, mouse_thread};
		if (enable_mt) {
			mouse_thread = std::thread([&]() {
				while (!stop_mouse.load(std::memory_order_relaxed)) {
					if (MTRenderQueue::Is_Recording(&target) || MTRenderQueue::Should_Auto_Flush(&target)) {
						bad_mouse_checks.fetch_add(1, std::memory_order_relaxed);
					}
					MTRenderQueue::Flush();
					MTRenderQueue::Flush_For_Voxel_Cache_Reset();
				}
			});
		}

		// 1. LAYER_GROUND sprites writing Color + ZBuffer.
		for (int i = 0; i < 20; ++i) {
			int const sx = 30 + (i * 57) % (W - 100);
			int const sy = 20 + (i * 41) % (view_rect.Height - 90);
			Draw_Shape(target, conv, rle_set, 0, Point2D(sx, sy), view_rect,
				static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_ZWRITE | SHAPE_ALPHA),
				nullptr, -30 - (i % 20), ZGRAD_90DEG, 850);
		}
		if (enable_mt) TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero flushes after sec 1 (sprites)");

		// 2. Depth-shaded 3D selection bracket lines (all 3 Bresenham branches, write_depth true & false, clipped).
		struct LineSpec { Point2D a; Point2D b; int z1; int z2; unsigned short col; bool wz; };
		LineSpec const lines[] = {
			{ Point2D(20, 30), Point2D(180, 70), -20, -25, 0xFFFF, false },        // dx > abs_dy, dy > 0
			{ Point2D(210, 140), Point2D(40, 60), -10, -40, 0xFFE0, true },        // swapped start.X > end.X, dy < 0
			{ Point2D(120, 40), Point2D(150, 260), -30, -35, 0x07FF, false },      // abs_dy >= dx, dy > 0
			{ Point2D(300, 290), Point2D(320, 50), -15, -20, 0xF81F, true },       // abs_dy >= dx, dy < 0
			{ Point2D(240, 100), Point2D(265, 130), -10, -180, 0x07E0, false },    // abs_dz dominant, dz < 0
			{ Point2D(380, 220), Point2D(355, 195), -200, -5, 0xF800, true },      // abs_dz dominant, dz > 0, swapped
			{ Point2D(-30, 50), Point2D(90, 210), -50, 10, 0xFFFF, false },        // clipped left
			{ Point2D(560, 390), Point2D(690, 490), -60, -10, 0x001F, false },     // clipped right/bottom
		};
		for (std::size_t li = 0; li < sizeof(lines) / sizeof(lines[0]); ++li) {
			LineSpec const & ls = lines[li];
			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Depth_Shaded_Line(
					target, view_rect, ls.a, ls.b, ls.col, ls.z1, ls.z2, ls.wz)) {
				target.Draw_Depth_Shaded_Line(view_rect, ls.a, ls.b, ls.col, ls.z1, ls.z2, ls.wz);
			}
		}
		if (enable_mt) TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero flushes after sec 2 (3D lines)");

		// 3. Spark / railgun particles (testing live ZBuffer occlusion against earlier queued sprites).
		for (int p = 0; p < 120; ++p) {
			Point2D const pt(20 + (p * 37) % (W - 40), view_rect.Y + 10 + (p * 23) % (view_rect.Height - 20));
			int const zdepth = static_cast<unsigned short>(DepthBuffer->Get_Bounds().Y + DepthBuffer->Get_Scroll_Delta(pt.Y)) - ((p % 2 == 0) ? 120 : -40);
			int const r = 100 + (p * 13) % 155;
			int const g = 80 + (p * 29) % 175;
			int const b = 60 + (p * 43) % 195;
			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Depth_Alpha_Pixel(target, view_rect, pt, zdepth, r, g, b)) {
				serial_particle_pixel(target, view_rect, pt, zdepth, r, g, b);
			}
		}
		if (enable_mt) TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero flushes after sec 3 (particles)");

		// 4. Target lasers (3x3 FillRect endpoints + DashedLine in H/V/shallow/steep/swapped).
		Point2D const laser_pts[][2] = {
			{ Point2D(40, 80), Point2D(260, 80) },
			{ Point2D(310, 50), Point2D(310, 290) },
			{ Point2D(520, 340), Point2D(140, 120) },
			{ Point2D(180, 380), Point2D(230, 90) },
		};
		for (int t = 0; t < 4; ++t) {
			Point2D p1 = laser_pts[t][0];
			Point2D p2 = laser_pts[t][1];
			Rect r1 = Intersect(view_rect, Rect(p1, 3, 3) - Point2D(2, 2));
			Rect r2 = Intersect(view_rect, Rect(p2 - Point2D(2, 2), 3, 3));
			unsigned short const col = 0xF800;
			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Fill_Rect(target, r1, col)) {
				target.Fill_Rect(r1, col);
			}
			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Fill_Rect(target, r2, col)) {
				target.Fill_Rect(r2, col);
			}
			Rect clip_copy = view_rect;
			if (Clip_Line_To_Rect(p1, p2, clip_copy)) {
				int const off = (7 * (t + 1)) % 16;
				if (!enable_mt || !MTRenderQueue::Try_Enqueue_Dashed_Line(target, p1, p2, col, dash_pat, off)) {
					target.Draw_Dashed_Line(p1, p2, col, const_cast<bool *>(dash_pat), off);
				}
			}
		}
		if (enable_mt) TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero flushes after sec 4 (target lasers)");

		// 5. Radial indicator ellipses + depth antialiased lines.
		for (int e = 0; e < 3; ++e) {
			Point2D const c(150 + e * 160, 180 + e * 45);
			int const rx = 60 + e * 15;
			int const ry = rx / 2;
			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Ellipse(target, c, rx, ry, view_rect, 0x07E0)) {
				target.Draw_Ellipse(c, rx, ry, view_rect, 0x07E0);
			}
			RGBClass aa_col(40, 220, 255);
			Point2D const a_start(c.X - view_rect.X, c.Y - view_rect.Y);
			Point2D const a_end(c.X + rx - view_rect.X, c.Y - ry / 2 - view_rect.Y);
			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Depth_Antialiased_Line(
					target, view_rect, a_start, a_end, aa_col, -500, -500, false, true, true, true, 0.75f)) {
				target.Draw_Depth_Antialiased_Line(view_rect, a_start, a_end, aa_col, -500, -500, false, true, true, true, 0.75f);
			}
		}
		if (enable_mt) TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero flushes after sec 5 (ellipses/AA)");

		// 6. Waves: Laser (band-parallel), Sonic E & W (row-local band-parallel),
		// Sonic S & NW + Magnetic SE & N (ordered cross-band).
		{
			int const ly0 = 110;
			int const ly1 = ly0 + 63;
			if (!enable_mt || !MTRenderQueue::Try_Enqueue_Wave_Laser(
					target, view_rect, wave_spans.data(), 64, ly0, ly1, 140, 10, 148, view_rect.Y)) {
				serial_wave_laser(target, view_rect, wave_spans.data(), ly0, ly1, 140, 10, 148, view_rect.Y);
			}

			int const dirs[] = { FACING_E, FACING_W, FACING_S, FACING_NW, FACING_SE, FACING_N };
			for (int wi = 0; wi < 6; ++wi) {
				int off_tbl[13];
				compute_wave_offsets(W, dirs[wi], off_tbl);
				bool const is_mag = (wi >= 4);
				int const wy0 = 70 + wi * 38;
				int const wy1 = wy0 + 63;
				int const wxoff = 40 + (wi * 61) % 260;
				int const wyoff = wy0 - view_rect.Y - 12;
				Point2D const mid(120, 32);
				if (!enable_mt || !MTRenderQueue::Try_Enqueue_Wave_Distort(
						target, view_rect, wave_spans.data(), 64, wy0, wy1, wxoff, wyoff,
						12, dirs[wi], 40 + wi * 7, mid, off_tbl, is_mag, view_rect.Y)) {
					serial_wave_distort(target, view_rect, wave_spans.data(), wy0, wy1, wxoff, wyoff,
						12, dirs[wi], 40 + wi * 7, mid, off_tbl, is_mag, view_rect.Y);
				}
			}
		}
		if (enable_mt) TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero flushes after sec 6 (waves)");

		// 7. LAYER_TOP sprites drawn AFTER waves (verifying strict post-wave causality).
		for (int i = 0; i < 10; ++i) {
			int const sx = 80 + (i * 51) % (W - 140);
			int const sy = 60 + (i * 33) % (view_rect.Height - 120);
			Draw_Shape(target, conv, rle_set, 0, Point2D(sx, sy), view_rect,
				static_cast<ShapeFlags_Type>(SHAPE_WIN_REL | SHAPE_ZREAD | SHAPE_TRANSLUCENT50 | SHAPE_ALPHA),
				nullptr, -80, ZGRAD_90DEG, 950);
		}

		if (enable_mt) {
			MTRenderQueue::End_Pass();
			stop_mouse.store(true, std::memory_order_relaxed);
			mouse_thread.join();
			TEST_CHECK(bad_mouse_checks.load() == 0, "Background thread never observed recording/auto-flush");
			TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero mid-pass flushes across full Draw_Objects batch");
			TEST_CHECK(MTRenderQueue::Stat_Flush_Count() == 1, "Single End_Pass flush for entire Draw_Objects batch");
			TEST_CHECK(MTRenderQueue::Stat_Cross_Band_Commands() == 7, "3 AA lines + 4 vertical waves routed to cross-band");
		}
		target.Unlock();

		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot s_ref, m1, m4, m8;
	TEST_CHECK(run(false, 1, 32, s_ref), "Serial batched Draw_Objects");
	TEST_CHECK(run(true, 1, 32, m1), "1w batched Draw_Objects");
	TEST_CHECK(run(true, 4, 32, m4), "4w batched Draw_Objects");
	TEST_CHECK(run(true, 8, 17, m8), "8w odd-band batched Draw_Objects");
	TEST_CHECK(Verify_Zero_Byte_Diff("BatchedDrawObjects", W, s_ref, m1, m4, m8), "Batched Draw_Objects 0-byte diff");
	std::printf("  PASS (Color=%zu B, Z=%zu B, A=%zu B: 0 byte diffs, mid_pass_flushes=0)\n",
		s_ref.Color.size(), s_ref.Depth.size(), s_ref.Alpha.size());
	return true;
}

#ifdef RA2_MODERN_BUILD
bool Test_Voxel_Composite_Direct_Parity(PaletteClass const & pal)
{
	std::printf("[EXT] Direct VoxelComposite 1/2/3-part + duplicate-0 xlat + bridge fudge parity...\n");
	int const W = 384;
	int const H = 288;
	Rect const view_rect(0, 16, W, H - 16);

	BSurface scratch(256, 256, 1);
	PaletteClass dup_zero_pal = pal;
	dup_zero_pal[7] = dup_zero_pal[0];
	ConvertClass eight_bit_conv(dup_zero_pal, dup_zero_pal, scratch);
	auto const * xlat8 = static_cast<unsigned char const *>(eight_bit_conv.Get_Translate_Table());
	TEST_CHECK(xlat8 != nullptr && xlat8[7] == 0, "EightBitDrawer has duplicate-0 xlat entry at raw index 7");

	MemDSurface typical(16, 16);
	LightConvertClass target_conv(pal, pal, typical);

	StaticBufferClass cache(65536);
	StaticBufferClass::Entry * part_entries[6]{};
	int const dims[6][4] = {
		{ 42, 38, -21, -19 },
		{ 28, 34, -10, -22 },
		{ 33, 18, -4, -15 },
		{ 50, 44, -25, -22 },
		{ 24, 26, -12, -18 },
		{ 19, 14, 2, -10 },
	};
	for (int p = 0; p < 6; ++p) {
		BSurface psurf(dims[p][0], dims[p][1], 1);
		auto * px = static_cast<unsigned char *>(psurf.Lock());
		for (int y = 0; y < dims[p][1]; ++y) {
			for (int x = 0; x < dims[p][0]; ++x) {
				int const h = (x * 13 + y * 17 + p * 29);
				unsigned char v = 0;
				if ((h % 5) != 0) {
					v = ((h % 11) == 0 && p > 0) ? 7u : static_cast<unsigned char>(1 + (h % 239));
					if (v == 7u && p == 0) v = 8u;
				}
				px[y * dims[p][0] + x] = v;
			}
		}
		psurf.Unlock();
		part_entries[p] = cache.Add(psurf, psurf.Get_Rect(), dims[p][2], dims[p][3]);
		TEST_CHECK(part_entries[p] != nullptr, "Created cached voxel part");
	}

	auto run = [&](bool use_direct, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, use_direct, false);
		MTRuntime::Set_Force_Parallel_For_Test(use_direct && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		MemDSurface target(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		Init_Buffers(target, zbuf, abuf, view_rect, -119, -211);
		scratch.Fill(0);

		RLEBlitter const * const rle8 = eight_bit_conv.RLEBlitter_From_Flags(SHAPE_NORMAL);
		TEST_CHECK(rle8 != nullptr, "8-bit normal RLE blitter exists");

		if (use_direct) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
		}

		for (int i = 0; i < 72; ++i) {
			int const part_count = 1 + (i % 3);
			StaticBufferClass::Entry const * parts[3] = {
				part_entries[(i * 2) % 6],
				part_entries[(i * 2 + 1) % 6],
				part_entries[(i * 2 + 2) % 6],
			};
			Rect dirty = RECT_NONE;
			for (int p = 0; p < part_count; ++p) {
				dirty = Union(dirty, Rect(128 + parts[p]->X, 128 + parts[p]->Y, parts[p]->Width, parts[p]->Height));
			}

			Point2D drawpt(
				((i * 53) % (W + 48)) - 24,
				((i * 37) % (view_rect.Height + 48)) - 24);
			if (i == 0) drawpt = Point2D(60, 4);
			if (i == 1) drawpt = Point2D(120, view_rect.Height - 5);
			if (i == 2) drawpt = Point2D(4, 90);
			if (i == 3) drawpt = Point2D(W - 5, 130);

			ShapeFlags_Type flags = static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_ZGRAD);
			if ((i % 7) == 1) flags = static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_TRANSLUCENT25 | SHAPE_ZGRAD);
			if ((i % 7) == 2) flags = static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_TRANSLUCENT50 | SHAPE_ZGRAD);
			if ((i % 7) == 3) flags = static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_TRANSLUCENT50 | SHAPE_PREDATOR | SHAPE_ZGRAD);
			bool const is_pred = (flags & SHAPE_PREDATOR) != 0;
			Blitter const * const blitter = target_conv.Blitter_From_Flags(flags);
			TEST_CHECK(blitter != nullptr, "Target composite blitter exists");

			int const z_adj = -12 - (i % 35);
			ZGradientType const zg = static_cast<ZGradientType>(i % ZGRAD_COUNT);
			int const brightness = 400 + (i * 31) % 750;
			unsigned short const tint = ((i % 5) == 0) ? 0x0842 : 0;
			bool const bridge_fudge = ((i % 6) == 0) && dirty.Height > 16;

			Rect dst_rect(dirty.X + drawpt.X - 128, dirty.Y + drawpt.Y - 128, dirty.Width, dirty.Height);
			if (use_direct) {
				if (bridge_fudge) {
					Rect const top_dst(dst_rect.X, dst_rect.Y, dst_rect.Width, dirty.Height - 16);
					Rect const top_src(dirty.X, dirty.Y, dirty.Width, dirty.Height - 16);
					Rect const bot_dst(dst_rect.X, dst_rect.Y + top_dst.Height, dst_rect.Width, 16);
					Rect const bot_src(dirty.X, dirty.Y + top_src.Height, dirty.Width, 16);
					TEST_CHECK(MTRenderQueue::Try_Enqueue_Voxel_Composite(
						target, view_rect, top_dst, top_src, parts, part_count,
						eight_bit_conv, target_conv, *blitter, z_adj - 5, ZGRAD_GROUND, brightness, tint, is_pred),
						"Enqueued bridge-fudge top composite");
					TEST_CHECK(MTRenderQueue::Try_Enqueue_Voxel_Composite(
						target, view_rect, bot_dst, bot_src, parts, part_count,
						eight_bit_conv, target_conv, *blitter, z_adj, ZGRAD_90DEG, brightness, tint, is_pred),
						"Enqueued bridge-fudge bottom composite");
				} else {
					TEST_CHECK(MTRenderQueue::Try_Enqueue_Voxel_Composite(
						target, view_rect, dst_rect, dirty, parts, part_count,
						eight_bit_conv, target_conv, *blitter, z_adj, zg, brightness, tint, is_pred),
						"Enqueued direct VoxelComposite");
				}
			} else {
				for (int p = 0; p < part_count; ++p) {
					StaticBufferClass::Entry const * const e = parts[p];
					Rect const s(0, 0, e->Width, e->Height);
					Rect const d(128 + e->X, 128 + e->Y, e->Width, e->Height);
					BSurface bsurf(e->Width, e->Height, 1, e->Data);
					RLE_Blit(scratch, scratch.Get_Rect(), d, bsurf, s, s, *rle8, 0, ZGRAD_90DEG, NORMAL_LIGHT, 0);
				}
				if (bridge_fudge) {
					Rect top_dst(dst_rect.X, dst_rect.Y, dst_rect.Width, dirty.Height - 16);
					Rect top_src(dirty.X, dirty.Y, dirty.Width, dirty.Height - 16);
					Bit_Blit(target, view_rect, top_dst, scratch, scratch.Get_Rect(), top_src,
						*blitter, z_adj - 5, ZGRAD_GROUND, brightness, tint, 0);
					Rect bot_dst(dst_rect.X, dst_rect.Y + top_dst.Height, dst_rect.Width, 16);
					Rect bot_src(dirty.X, dirty.Y + top_src.Height, dirty.Width, 16);
					Bit_Blit(target, view_rect, bot_dst, scratch, scratch.Get_Rect(), bot_src,
						*blitter, z_adj, ZGRAD_90DEG, brightness, tint, 0);
				} else {
					Bit_Blit(target, view_rect, dst_rect, scratch, scratch.Get_Rect(), dirty,
						*blitter, z_adj, zg, brightness, tint, 0);
				}
				scratch.Fill_Rect(dirty, 0);
			}
		}

		if (use_direct) {
			MTRenderQueue::End_Pass();
			TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero mid-pass flushes for VoxelComposite");
		}
		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot s_ref, m1, m4, m8;
	TEST_CHECK(run(false, 1, 32, s_ref), "Serial reference VoxelComposite");
	TEST_CHECK(run(true, 1, 32, m1), "1w direct VoxelComposite");
	TEST_CHECK(run(true, 4, 32, m4), "4w direct VoxelComposite");
	TEST_CHECK(run(true, 8, 17, m8), "8w odd-band direct VoxelComposite");
	TEST_CHECK(Verify_Zero_Byte_Diff("DirectVoxelComposite", W, s_ref, m1, m4, m8), "Direct VoxelComposite 0-byte diff");
	std::printf("  PASS (1/2/3-part, dup-0 xlat, bridge-fudge, clipped ZGRAD: 0-byte diff across 1/4/8w)\n");
	return true;
}

bool Test_Sse2_Darken_Shadow_Edge_Cases(PaletteClass const & pal)
{
	std::printf("[EXT] SSE2 RLEBlitTransDarkenZRead unsigned Z & mid-row wrap parity...\n");
	int const W = 256;
	int const H = 192;
	Rect const view_rect(0, 8, W, H - 8);
	MemDSurface typical(16, 16);
	LightConvertClass drawer(pal, pal, typical);
	RLEBlitter const * const shadow_blit = drawer.RLEBlitter_From_Flags(static_cast<ShapeFlags_Type>(SHAPE_DARKEN | SHAPE_ZGRAD));
	TEST_CHECK(shadow_blit != nullptr, "Resolved RLEBlitTransDarkenZRead");

	StaticBufferClass cache(65536);
	std::vector<StaticBufferClass::Entry *> sprites;
	for (int len = 1; len <= 37; ++len) {
		BSurface s(len + 6, 9, 1);
		auto * px = static_cast<unsigned char *>(s.Lock());
		std::memset(px, 0, static_cast<std::size_t>((len + 6) * 9));
		for (int y = 0; y < 9; ++y) {
			int const lead = y % 4;
			for (int x = 0; x < len && (lead + x) < (len + 6); ++x) {
				px[y * (len + 6) + lead + x] = ((y == 4) && ((x % 3) == 1)) ? 0u : 1u;
			}
		}
		s.Unlock();
		StaticBufferClass::Entry * const ent = cache.Add(s, s.Get_Rect(), 0, 0);
		TEST_CHECK(ent != nullptr, "Cached shadow test sprite");
		sprites.push_back(ent);
	}

	auto run = [&](bool enable_mt, int workers, int band_h, RenderSnapshot & snap) -> bool {
		MTRuntime::Configure(workers, enable_mt, false);
		MTRuntime::Set_Force_Parallel_For_Test(enable_mt && workers == 1);
		MTRenderQueue::Set_Band_Height_For_Test(band_h);
		MTRenderQueue::Reset_Stats();

		MemDSurface target(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);
		Init_Buffers(target, zbuf, abuf, view_rect, -33, -71);

		Surface * const zsurf = zbuf.Get_Surface();
		auto * const zraw = static_cast<unsigned short *>(zsurf->Lock());
		int const zstride = zsurf->Stride() / static_cast<int>(sizeof(unsigned short));
		unsigned short const zvals[8] = { 0x0000, 0x0001, 0x3FFF, 0x7FFF, 0x8000, 0x8001, 0xFFFE, 0xFFFF };
		for (int zy = 0; zy < zsurf->Get_Height(); ++zy) {
			for (int zx = 0; zx < zsurf->Get_Width(); ++zx) {
				zraw[zy * zstride + zx] = zvals[(zy * 5 + zx) & 7];
			}
		}
		zsurf->Unlock();

		if (enable_mt) {
			MTRenderQueue::Begin_Pass(&target, view_rect);
		}

		int const z_offsets[] = { -70000, -32768, -100, 0, 100, 32768, 65535, 70000 };
		for (std::size_t si = 0; si < sprites.size(); ++si) {
			StaticBufferClass::Entry const & ent = *sprites[si];
			Rect const src(0, 0, ent.Width, ent.Height);
			for (int zi = 0; zi < 8; ++zi) {
				int const px = ((static_cast<int>(si) * 31 + zi * 47) % (W + 24)) - 12;
				int const py = (static_cast<int>(si * 7 + zi * 19)) % (view_rect.Height - 10);
				Rect const dst(px, py, ent.Width, ent.Height);
				int const zadj = z_offsets[zi];
				if (enable_mt) {
					TEST_CHECK(MTRenderQueue::Try_Enqueue_Rle_Blit(
						target, view_rect, dst, ent.Data, src, src,
						*shadow_blit, zadj, ZGRAD_GROUND, NORMAL_LIGHT, 0, false, true, &drawer),
						"SSE2 shadow sprite enqueued without serial fallback");
				} else {
					BSurface bsurf(ent.Width, ent.Height, 1, ent.Data);
					RLE_Blit(target, view_rect, dst, bsurf, src, src, *shadow_blit, zadj, ZGRAD_GROUND, NORMAL_LIGHT, 0);
				}
			}
		}

		if (enable_mt) {
			MTRenderQueue::End_Pass();
			TEST_CHECK(MTRenderQueue::Stat_Enqueued_Commands() > 200, "Visible SSE2 shadow commands queued and executed");
			TEST_CHECK(MTRenderQueue::Stat_Mid_Pass_Flush_Count() == 0, "Zero mid-pass flushes in SSE2 shadow test");
		}
		Copy_Surface_Bytes(target, snap.Color);
		Copy_Surface_Bytes(*zbuf.Get_Surface(), snap.Depth);
		Copy_Surface_Bytes(*abuf.Get_Surface(), snap.Alpha);
		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
		return true;
	};

	RenderSnapshot s_ref, m1, m4, m8;
	TEST_CHECK(run(false, 1, 32, s_ref), "Serial shadow reference");
	TEST_CHECK(run(true, 1, 32, m1), "1w SSE2 shadow");
	TEST_CHECK(run(true, 4, 32, m4), "4w SSE2 shadow");
	TEST_CHECK(run(true, 8, 17, m8), "8w SSE2 shadow");
	TEST_CHECK(Verify_Zero_Byte_Diff("Sse2DarkenShadow", W, s_ref, m1, m4, m8), "SSE2 RLEBlitTransDarkenZRead 0-byte diff");
	std::printf("  PASS (run lengths 1..37, unsigned Z boundaries 0..0xFFFF, mid-row wrap: 0-byte diff)\n");
	return true;
}

bool Test_Persistent_Pose_Cache_And_Epoch_Invalidation(PaletteClass const & pal)
{
	std::printf("[EXT] Persistent pose cache cross-pass reuse + StaticBufferClass::Reset epoch invalidation...\n");
	int const W = 128;
	int const H = 128;
	Rect const view_rect(0, 0, W, H);
	BSurface scratch8(256, 256, 1);
	ConvertClass eight_bit_conv(pal, pal, scratch8);
	MemDSurface typical(16, 16);
	LightConvertClass drawer(pal, pal, typical);
	RLEBlitter const * const blitter = drawer.RLEBlitter_From_Flags(static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_ZGRAD));
	Blitter const * const comp_blitter = drawer.Blitter_From_Flags(static_cast<ShapeFlags_Type>(SHAPE_ALPHA | SHAPE_ZGRAD));
	TEST_CHECK(blitter != nullptr && comp_blitter != nullptr, "Resolved RLE and composite blitters");

	MTRuntime::Configure(4, true, false);
	auto make_sprite = [](BSurface & s, unsigned char val) {
		auto * p = static_cast<unsigned char *>(s.Lock());
		for (int i = 0; i < s.Get_Width() * s.Get_Height(); ++i) {
			p[i] = ((i % 4) == 0) ? 0u : val;
		}
		s.Unlock();
	};

	std::uint64_t const epoch_before = Current_Voxel_Buffer_Reset_Epoch();
	{
		StaticBufferClass buf(8192);
		BSurface sprite(24, 24, 1);
		make_sprite(sprite, 45);
		StaticBufferClass::Entry * const ent1 = buf.Add(sprite, sprite.Get_Rect(), -12, -12);
		TEST_CHECK(ent1 != nullptr, "Added first sprite");
		void const * const data_addr_1 = ent1->Data;
		Rect const src(0, 0, ent1->Width, ent1->Height);
		Rect const comp_dirty(128 + ent1->X, 128 + ent1->Y, ent1->Width, ent1->Height);
		StaticBufferClass::Entry const * parts1[1] = { ent1 };

		MemDSurface t_pass1(W, H), t_pass2(W, H), t_after_reset(W, H), t_ref(W, H);
		ZBuffer zbuf(view_rect);
		ABuffer abuf(view_rect);

		Init_Buffers(t_pass1, zbuf, abuf, view_rect, 0, 0);
		MTRenderQueue::Reset_Stats();
		MTRenderQueue::Begin_Pass(&t_pass1, view_rect);
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Rle_Blit(t_pass1, view_rect, Rect(16, 16, 24, 24),
			ent1->Data, src, src, *blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false, true, &drawer),
			"Pass 1 RLE enqueued");
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Voxel_Composite(t_pass1, view_rect, Rect(56, 16, 24, 24),
			comp_dirty, parts1, 1, eight_bit_conv, drawer, *comp_blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false),
			"Pass 1 VoxelComposite enqueued");
		MTRenderQueue::End_Pass();
		TEST_CHECK(MTRenderQueue::Stat_Pose_Cache_Decodes() == 2, "Pass 1 decoded RLE + VoxelComposite poses once each");

		Init_Buffers(t_pass2, zbuf, abuf, view_rect, 0, 0);
		MTRenderQueue::Reset_Stats();
		MTRenderQueue::Begin_Pass(&t_pass2, view_rect);
		for (int k = 0; k < 5; ++k) {
			TEST_CHECK(MTRenderQueue::Try_Enqueue_Rle_Blit(t_pass2, view_rect, Rect(8 + k * 12, 16, 24, 24),
				ent1->Data, src, src, *blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false, true, &drawer),
				"Pass 2 RLE enqueued");
			TEST_CHECK(MTRenderQueue::Try_Enqueue_Voxel_Composite(t_pass2, view_rect, Rect(8 + k * 12, 56, 24, 24),
				comp_dirty, parts1, 1, eight_bit_conv, drawer, *comp_blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false),
				"Pass 2 VoxelComposite enqueued");
		}
		MTRenderQueue::End_Pass();
		TEST_CHECK(MTRenderQueue::Stat_Pose_Cache_Decodes() == 0, "Pass 2 reused persistent poses with 0 decodes");
		TEST_CHECK(MTRenderQueue::Stat_Pose_Cache_Hits() == 10, "Pass 2 hit persistent pose cache 10 times");

		// Reset StaticBufferClass WITHOUT calling Flush_For_Voxel_Cache_Reset and reuse identical Data address.
		buf.Reset();
		TEST_CHECK(Current_Voxel_Buffer_Reset_Epoch() > epoch_before, "Reset incremented epoch");
		make_sprite(sprite, 190);
		StaticBufferClass::Entry * const ent2 = buf.Add(sprite, sprite.Get_Rect(), -12, -12);
		TEST_CHECK(ent2 != nullptr && ent2->Data == data_addr_1, "Reused exact same StaticBufferClass Data address");
		StaticBufferClass::Entry const * parts2[1] = { ent2 };

		Init_Buffers(t_after_reset, zbuf, abuf, view_rect, 0, 0);
		MTRenderQueue::Reset_Stats();
		MTRenderQueue::Begin_Pass(&t_after_reset, view_rect);
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Rle_Blit(t_after_reset, view_rect, Rect(16, 16, 24, 24),
			ent2->Data, src, src, *blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false, true, &drawer),
			"Post-reset RLE enqueued");
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Voxel_Composite(t_after_reset, view_rect, Rect(56, 16, 24, 24),
			comp_dirty, parts2, 1, eight_bit_conv, drawer, *comp_blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false),
			"Post-reset VoxelComposite enqueued");
		MTRenderQueue::End_Pass();
		TEST_CHECK(MTRenderQueue::Stat_Pose_Cache_Decodes() == 2, "Epoch change invalidated stale poses and decoded fresh entries");

		Init_Buffers(t_ref, zbuf, abuf, view_rect, 0, 0);
		BSurface bsurf(ent2->Width, ent2->Height, 1, ent2->Data);
		RLE_Blit(t_ref, view_rect, Rect(16, 16, 24, 24), bsurf, src, src, *blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0);
		scratch8.Fill(0);
		RLEBlitter const * const rle8 = eight_bit_conv.RLEBlitter_From_Flags(SHAPE_NORMAL);
		RLE_Blit(scratch8, scratch8.Get_Rect(), comp_dirty, bsurf, src, src, *rle8, 0, ZGRAD_90DEG, NORMAL_LIGHT, 0);
		Bit_Blit(t_ref, view_rect, Rect(56, 16, 24, 24), scratch8, scratch8.Get_Rect(), comp_dirty,
			*comp_blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, 0);
		TEST_CHECK(t_after_reset.Pixels == t_ref.Pixels, "Post-reset RLE + VoxelComposite pixels match fresh sprite 0-byte diff");

		// Mid-pass StaticBufferClass::Reset() WITHOUT calling Flush_For_Voxel_Cache_Reset must auto-flush safely.
		MemDSurface t_mid(W, H), t_mid_ref(W, H);
		Init_Buffers(t_mid, zbuf, abuf, view_rect, 0, 0);
		MTRenderQueue::Begin_Pass(&t_mid, view_rect);
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Rle_Blit(t_mid, view_rect, Rect(12, 64, 24, 24),
			ent2->Data, src, src, *blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false, true, &drawer),
			"Mid-pass pre-reset RLE enqueued");
		buf.Reset();
		std::memset(buf.Reserve(0), 0xCC, 8192);
		buf.Reset();
		make_sprite(sprite, 73);
		StaticBufferClass::Entry * const ent3 = buf.Add(sprite, sprite.Get_Rect(), -12, -12);
		TEST_CHECK(ent3 != nullptr && ent3->Data == data_addr_1, "Mid-pass reused exact same Data address after poison");
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Rle_Blit(t_mid, view_rect, Rect(52, 64, 24, 24),
			ent3->Data, src, src, *blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false, true, &drawer),
			"Mid-pass post-reset RLE enqueued");
		MTRenderQueue::End_Pass();

		Init_Buffers(t_mid_ref, zbuf, abuf, view_rect, 0, 0);
		make_sprite(sprite, 190);
		StaticBufferClass ref_buf(8192);
		StaticBufferClass::Entry * const ref_e2 = ref_buf.Add(sprite, sprite.Get_Rect(), -12, -12);
		make_sprite(sprite, 73);
		StaticBufferClass::Entry * const ref_e3 = ref_buf.Add(sprite, sprite.Get_Rect(), -12, -12);
		BSurface b2(ref_e2->Width, ref_e2->Height, 1, ref_e2->Data);
		BSurface b3(ref_e3->Width, ref_e3->Height, 1, ref_e3->Data);
		RLE_Blit(t_mid_ref, view_rect, Rect(12, 64, 24, 24), b2, src, src, *blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0);
		RLE_Blit(t_mid_ref, view_rect, Rect(52, 64, 24, 24), b3, src, src, *blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0);
		TEST_CHECK(t_mid.Pixels == t_mid_ref.Pixels, "Mid-pass unguarded Reset auto-flushed and matched 0-byte diff");

		// Multipart 3,071 -> 3,072 rollover boundary regression test (verifies body pose is never invalidated by turret/barrel).
		StaticBufferClass rollover_buf(1024 * 1024);
		rollover_buf.Reset();
		std::vector<StaticBufferClass::Entry *> many_entries;
		many_entries.reserve(3074);
		BSurface mini(8, 8, 1);
		for (int m = 0; m < 3074; ++m) {
			make_sprite(mini, static_cast<unsigned char>(1 + (m % 240)));
			StaticBufferClass::Entry * const me = rollover_buf.Add(mini, mini.Get_Rect(), -4, -4);
			TEST_CHECK(me != nullptr, "Added rollover sprite");
			many_entries.push_back(me);
		}
		MemDSurface t_roll(W, H), t_roll_ref(W, H);
		Init_Buffers(t_roll, zbuf, abuf, view_rect, 0, 0);
		MTRenderQueue::Reset_Stats();
		MTRenderQueue::Begin_Pass(&t_roll, view_rect);
		Rect const mini_dirty(124, 124, 8, 8);
		for (int m = 0; m < 3071; ++m) {
			StaticBufferClass::Entry const * p1[1] = { many_entries[static_cast<std::size_t>(m)] };
			TEST_CHECK(MTRenderQueue::Try_Enqueue_Voxel_Composite(t_roll, view_rect, Rect(8, 8, 8, 8),
				mini_dirty, p1, 1, eight_bit_conv, drawer, *comp_blitter, -10, ZGRAD_90DEG, NORMAL_LIGHT, 0, false),
				"Seeded persistent pose slot");
		}
		MTRenderQueue::End_Pass();
		TEST_CHECK(MTRenderQueue::Stat_Pose_Cache_Decodes() == 3071, "Seeded exact 3,071 persistent poses");

		// Start a new pass (empty command queue) and enqueue a 3-part composite with 3 brand-new poses crossing 3,072.
		Init_Buffers(t_roll, zbuf, abuf, view_rect, 0, 0);
		MTRenderQueue::Begin_Pass(&t_roll, view_rect);
		TEST_CHECK(!MTRenderQueue::Try_Enqueue_Shape(t_roll, drawer, view_rect, Rect(4, 4, 8, 8),
			Rect(0, 0, 8, 8), Rect(0, 0, 8, 8), many_entries[0]->Data, true, SHAPE_NORMAL,
			nullptr, 0, ZGRAD_NONE, NORMAL_LIGHT, 0, nullptr, RECT_NONE, Point2D(0, 0)),
			"Try_Enqueue_Shape rejects ZGRAD_NONE safely");
		TEST_CHECK(!MTRenderQueue::Try_Enqueue_Bit_Blit(t_roll, view_rect, Rect(4, 4, 8, 8),
			scratch8, scratch8.Get_Rect(), mini_dirty, *comp_blitter, 0, ZGRAD_NONE, NORMAL_LIGHT, 0, false),
			"Try_Enqueue_Bit_Blit rejects ZGRAD_NONE safely");
		StaticBufferClass::Entry const * boundary_parts[3] = {
			many_entries[3071],
			many_entries[3072],
			many_entries[3073],
		};
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Voxel_Composite(t_roll, view_rect, Rect(32, 32, 8, 8),
			mini_dirty, boundary_parts, 3, eight_bit_conv, drawer, *comp_blitter, -12, ZGRAD_90DEG, NORMAL_LIGHT, 0, false),
			"3-part VoxelComposite across 3,071->3,072 rollover enqueued");
		MTRenderCheckpoint const cp = MTRenderQueue::Save_Checkpoint();
		TEST_CHECK(MTRenderQueue::Try_Enqueue_Fill_Rect(t_roll, Rect(96, 96, 12, 12), 0xF800), "Checkpoint probe queued");
		MTRenderQueue::Rollback_Checkpoint(cp);
		MTRenderQueue::End_Pass();

		Init_Buffers(t_roll_ref, zbuf, abuf, view_rect, 0, 0);
		scratch8.Fill(0);
		for (int p = 0; p < 3; ++p) {
			BSurface bp(8, 8, 1, boundary_parts[p]->Data);
			RLE_Blit(scratch8, scratch8.Get_Rect(), mini_dirty, bp, Rect(0, 0, 8, 8), Rect(0, 0, 8, 8),
				*rle8, 0, ZGRAD_90DEG, NORMAL_LIGHT, 0);
		}
		Bit_Blit(t_roll_ref, view_rect, Rect(32, 32, 8, 8), scratch8, scratch8.Get_Rect(), mini_dirty,
			*comp_blitter, -12, ZGRAD_90DEG, NORMAL_LIGHT, 0, 0);
		TEST_CHECK(t_roll.Pixels == t_roll_ref.Pixels, "3,071->3,072 multipart rollover + checkpoint rollback 0-byte diff");

		// PreparedGroundUnitDraw stale-epoch guard test (verifies commit aborts before touching reset/dangling pointers).
		std::uint64_t const stale_prep_epoch = Current_Voxel_Buffer_Reset_Epoch();
		rollover_buf.Reset();
		PreparedGroundUnitDraw stale_prep{};
		stale_prep.State = GroundUnitPrepState::ReadyVoxel;
		stale_prep.PartCount = 2;
		stale_prep.Parts[0] = reinterpret_cast<StaticBufferClass::Entry const *>(static_cast<std::uintptr_t>(0xDEADBEEFu));
		stale_prep.ShadowEntry = reinterpret_cast<StaticBufferClass::Entry const *>(static_cast<std::uintptr_t>(0xFEEDFACEu));
		Init_Buffers(t_roll, zbuf, abuf, view_rect, 0, 0);
		MTRenderQueue::Begin_Pass(&t_roll, view_rect);
		TEST_CHECK(!MT_Commit_Prepared_Ground_Unit(stale_prep, t_roll, view_rect, stale_prep_epoch),
			"MT_Commit_Prepared_Ground_Unit rejects stale epoch before dereferencing prepared pointers");
		MTRenderQueue::End_Pass();

		DepthBuffer = nullptr;
		AlphaBuffer = nullptr;
	}
	std::uint64_t const epoch_after_dtor = Current_Voxel_Buffer_Reset_Epoch();
	TEST_CHECK(epoch_after_dtor > epoch_before + 1, "~StaticBufferClass also increments reset epoch");
	std::printf("  PASS (cross-pass 0-decode hits verified; Reset & dtor epoch invalidation verified)\n");
	return true;
}

bool Test_Index_Const_Lookup_And_Command_Size()
{
	std::printf("[EXT] RenderCommand <= 64B + IndexClass::Find_Sorted_Const concurrent thread safety...\n");
	TEST_CHECK(MTRenderQueue::Command_Byte_Size() <= 64, "sizeof(RenderCommand) <= 64 bytes");

	IndexClass<int, StaticBufferClass::Entry *> idx;
	std::vector<StaticBufferClass::Entry> dummy_entries(512);
	int const keys_order[] = { 105, -2147483600, 0, 42, 99999, -50, 7, 65537 };
	for (int i = 0; i < 8; ++i) {
		TEST_CHECK(idx.Add_Index(keys_order[i], &dummy_entries[static_cast<std::size_t>(i)]), "Added out-of-order key");
	}
	for (int i = 8; i < 512; ++i) {
		int const k = (i % 2 == 0) ? (1000 + (512 - i) * 7) : static_cast<int>(0x80000000u | static_cast<unsigned>(i * 3));
		TEST_CHECK(idx.Add_Index(k, &dummy_entries[static_cast<std::size_t>(i)]), "Added bulk key");
	}
	TEST_CHECK(!idx.Is_Sorted(), "Index initially unsorted");
	idx.Ensure_Sorted();
	TEST_CHECK(idx.Is_Sorted(), "Ensure_Sorted sorted index");

	std::atomic<int> failures{0};
	std::vector<std::thread> readers;
	for (int t = 0; t < 8; ++t) {
		readers.emplace_back([&, t]() {
			for (int iter = 0; iter < 500; ++iter) {
				int const slot = (iter * 13 + t * 37) % 512;
				int const expected_key = (slot < 8)
					? keys_order[slot]
					: ((slot % 2 == 0)
						? (1000 + (512 - slot) * 7)
						: static_cast<int>(0x80000000u | static_cast<unsigned>(slot * 3)));
				if (idx.Find_Sorted_Const(expected_key) != &dummy_entries[static_cast<std::size_t>(slot)]) {
					failures.fetch_add(1, std::memory_order_relaxed);
				}
				if (idx.Find_Sorted_Const(expected_key + 1) != nullptr) {
					failures.fetch_add(1, std::memory_order_relaxed);
				}
			}
		});
	}
	for (auto & th : readers) {
		th.join();
	}
	TEST_CHECK(failures.load() == 0, "8 concurrent Find_Sorted_Const threads observed 0 mismatches");
	std::printf("  PASS (sizeof(RenderCommand)=%zu B <= 64 B, 8-thread Find_Sorted_Const 0 mismatches)\n",
		MTRenderQueue::Command_Byte_Size());
	return true;
}
#endif

} // namespace

int main(void)
{
#if defined(_MSC_VER) && defined(_M_IX86)
	_controlfp(_RC_CHOP, _MCW_RC);
#endif

#ifdef _WIN64
	if (!Test_Native_Media_Pointers()) return 1;
#endif
	PaletteClass pal;
	Init_Color_Mode_And_Palette(pal);

	BSurface typical(16, 16, 2);
	ConvertClass conv(pal, pal, typical, 63, false);

	bool ok = true;
	ok = ok && Test_Unit_Voxel_Composite_Queue(conv);
#ifdef RA2_MODERN_BUILD
	ok = ok && Test_Empty_Iso_Extra(pal);
	ok = ok && Test_Cached_Unit_Scratch(pal);
#endif
	ok = ok && Test_Techno_Rle_Voxel_And_Cache_Reset(conv);
	ok = ok && Test_House_Neutral_Pose(pal);
	ok = ok && Test_Shape_Predator_Causality(conv);
	ok = ok && Test_Batched_Draw_Objects_Primitives_And_Waves(conv);
#ifdef RA2_MODERN_BUILD
	ok = ok && Test_Voxel_Composite_Direct_Parity(pal);
	ok = ok && Test_Sse2_Darken_Shadow_Edge_Cases(pal);
	ok = ok && Test_Persistent_Pose_Cache_And_Epoch_Invalidation(pal);
	ok = ok && Test_Index_Const_Lookup_And_Command_Size();
#endif

	MTRuntime::Shutdown();
	if (!ok) {
		std::fprintf(stderr, "mt_render_ext_test FAILED\n");
		return 1;
	}
	std::printf("ALL mt_render_ext_test CHECKS PASSED (0 byte diffs, 0 unexpected mid-pass flushes)\n");
	return 0;
}
