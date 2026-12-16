// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_render.h"
#include "mt_runtime.h"
#include "mt_stage_prof.h"

#include "_alpha.h"
#include "_rules.h"
#include "_tactica.h"
#include "_zbuffer.h"
#include "abuffer.h"
#include "alphalighting.h"
#include "blit.h"
#include "blitblit.h"
#include "blitter.h"
#include "bsurface.h"
#include "convert.h"
#include "dsurface.h"
#include "facing.h"
#include "fastmath.h"
#include "isotype.h"
#include "lightcon.h"
#include "rgb.h"
#include "rlerle.h"
#include "rules.h"
#include "surface.h"
#include "xsurface.h"
#include "zbuffer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>
#include <optional>
#include <thread>
#include <typeinfo>
#include <vector>
#if defined(_M_X64) || defined(_M_IX86)
#include <emmintrin.h>
#include <intrin.h>
#endif

extern unsigned short _iso_row_offsets[60 * 29];
extern unsigned char _iso_start_cols[60 * 29];
extern unsigned char _iso_run_lengths[60][60 * 29];
extern unsigned short RadiusTable[300][300];
extern short SineTable[500];
extern short SineTable2[496];
extern int IntensityTable[13];

extern "C" {
	void __cdecl RA2_Brighten_Color_555(unsigned char *, unsigned short *, int, int, int, int);
	void __cdecl RA2_Brighten_Color_556(unsigned char *, unsigned short *, int, int, int, int);
	void __cdecl RA2_Brighten_Color_565(unsigned char *, unsigned short *, int, int, int, int);
	void __cdecl RA2_Brighten_Color_655(unsigned char *, unsigned short *, int, int, int, int);
}

namespace {

enum {
	ISO_W = 60,
	ISO_H = 29,
	DEFAULT_BAND_HEIGHT = 32,
	PARALLEL_FILL_MIN_PIXELS = 32768,
	PARALLEL_BLIT_MIN_PIXELS = 32768
};

const char kZeroZShape[4096] = {0};

unsigned short Rle_Row_Size(unsigned char const * row)
{
	unsigned short size;
	std::memcpy(&size, row, sizeof(size));
	return size;
}

thread_local bool g_WorkerRemapActive = false;
thread_local unsigned char const * g_WorkerRemapPtr = nullptr;
thread_local bool g_InInternalLock = false;
thread_local Surface const * g_LocalRecordingSurface = nullptr;
thread_local bool g_LocalIsPassOwner = false;
thread_local RenderCmdMeta g_CurrentCmdMeta{};

struct InternalLockScope {
	bool Prev;
	InternalLockScope(void) : Prev(g_InInternalLock) { g_InInternalLock = true; }
	~InternalLockScope(void) { g_InInternalLock = Prev; }
};

struct WorkerRemapScope {
	WorkerRemapScope(unsigned char const * remap)
	{
		g_WorkerRemapActive = true;
		g_WorkerRemapPtr = remap;
	}
	~WorkerRemapScope(void)
	{
		g_WorkerRemapActive = false;
		g_WorkerRemapPtr = nullptr;
	}
};

enum class RenderCmdKind : std::uint8_t {
	IsoDiamond,
	IsoExtra,
	RleSprite,
	BitSprite,
	VoxelComposite,
	DepthAlphaPixel,
	DepthShadedLine,
	DepthAntialiasedLine,
	FillRect,
	DashedLine,
	Ellipse,
	WaveLaser,
	WaveDistort,
	SpotLight
};

enum class BlitKernelKind : std::uint8_t {
	Generic = 0,
	TransXlatAlphaZRead16 = 1
};

enum class RleKernelKind : std::uint8_t {
	Generic = 0,
	DarkenZRead16 = 1,
	TransXlatAlphaZRead16 = 2,
	TransZRemapXlatAlphaZRead16 = 3
};

enum : std::uint8_t {
	CMD_FLAG_HAS_ZSHAPE = 1u << 0,
	CMD_WARP_SHIFT = 1u,
	CMD_WARP_MASK = 3u,
	CMD_FLAG_RLE_ARENA = 1u << 3
};

struct IsoDiamondPayload {
	unsigned char const * ImageBase;
	unsigned char const * DepthBase;
	unsigned short const * LightRemap;
	unsigned short const * PixelTranslate;
	std::int16_t LockX;
	std::int16_t LockY;
	std::uint16_t TableOffset;
	std::uint16_t BaseDepth;
	std::uint16_t FillDepth;
	std::uint16_t FogColor;
	std::uint16_t HalfbrightMask;
	std::uint8_t SpanWidth;
	std::uint8_t SpanHeight;
	std::uint8_t ClipTop;
	std::uint8_t RightClipIndex;
	bool UseZ;
	bool Fill;
	bool DepthOnly;
	bool Fog;
	bool BlendedFog;
};

struct IsoExtraPayload {
	unsigned char const * SrcPixel0;
	unsigned char const * SrcDepth0;
	unsigned short const * LightRemap;
	unsigned short const * PixelTranslate;
	std::int16_t LockX;
	std::int16_t LockY;
	std::int16_t SpanWidth;
	std::int16_t SpanHeight;
	std::int16_t ExtraWidth;
	std::uint16_t BaseDepth;
	bool UseZ;
};

struct RleSpritePayload {
	RLEBlitter const * BlitterPtr;
	unsigned char const * Row0Src;
	char const * ZShapeRow0;
	std::uint32_t PoseRowsBase;
	std::int32_t RemapOffset;
	std::int32_t Row0Z;
	std::int32_t Alpha;
	std::int16_t AbsX;
	std::int16_t AbsY;
	std::int16_t Width;
	std::int16_t Height;
	std::int16_t LeftMargin;
	std::int16_t ZShapeStride;
	std::uint16_t Tint;
	std::uint8_t Row0ZFraction;
	std::uint8_t ZGrad;
};

struct BitSpritePayload {
	Blitter const * BlitterPtr;
	unsigned char const * SrcRow0;
	std::int32_t ArenaOffset;
	std::int32_t RemapOffset;
	std::int32_t SrcStride;
	std::int32_t Row0Z;
	std::int32_t Alpha;
	std::int16_t AbsX;
	std::int16_t AbsY;
	std::int16_t Width;
	std::int16_t Height;
	std::uint16_t Tint;
	std::uint8_t Row0ZFraction;
	std::uint8_t ZGrad;
	std::uint8_t Row0Warp;
};

struct VoxelCompositePart {
	std::uint16_t PoseIndex;
	std::int16_t CompX;
	std::int16_t CompY;
};

struct VoxelCompositePayload {
	Blitter const * BlitterPtr;
	std::int32_t Row0Z;
	std::int32_t Alpha;
	std::int16_t AbsX;
	std::int16_t AbsY;
	std::int16_t Width;
	std::int16_t Height;
	std::int16_t SrcX;
	std::int16_t SrcY;
	VoxelCompositePart Parts[3];
	std::uint16_t Tint;
	std::uint8_t Row0ZFraction;
	std::uint8_t ZGrad;
	std::uint8_t Row0Warp;
	std::uint8_t PartCount;
};

struct DepthAlphaPixelPayload {
	int X;
	int Y;
	int ZDepth;
	int Red;
	int Green;
	int Blue;
};

struct DepthShadedLinePayload {
	int StartX;
	int StartY;
	int EndX;
	int EndY;
	int ZStart;
	int ZEnd;
	unsigned short InitialZ;
	unsigned short Color;
	bool WriteDepth;
};

struct DepthAntialiasedLinePayload {
	int ClipX;
	int ClipY;
	int ClipW;
	int ClipH;
	int StartX;
	int StartY;
	int EndX;
	int EndY;
	int StartDepth;
	int EndDepth;
	float Intensity;
	unsigned char Red;
	unsigned char Green;
	unsigned char Blue;
	bool WriteDepth;
	bool BlendRed;
	bool BlendGreen;
	bool BlendBlue;
};

struct FillRectPayload {
	int X;
	int Y;
	int Width;
	int Height;
	unsigned short Color;
};

struct DashedLinePayload {
	int StartX;
	int StartY;
	int EndX;
	int EndY;
	int Offset;
	int InitialOffset;
	unsigned short Color;
	std::uint16_t PatternMask;
};

struct EllipsePayload {
	int CenterX;
	int CenterY;
	int RadX;
	int RadY;
	int ClipX;
	int ClipY;
	int ClipW;
	int ClipH;
	unsigned short Color;
};

struct WaveLaserPayload {
	int ArenaOffset;
	int SpanCount;
	int StartY;
	int EndY;
	int ClipX;
	int ClipY;
	int ClipW;
	int ClipH;
	int XOff;
	int TacticalY;
	int LaserEC;
	unsigned short Row0Depth;
	bool ZUnwrapped;
};

struct WaveDistortPayload {
	std::int32_t ArenaOffset;
	std::int32_t OffsetsArenaOffset;
	std::int32_t SpanCount;
	std::int32_t WaveEC;
	std::int16_t StartY;
	std::int16_t EndY;
	std::int16_t ClipX;
	std::int16_t ClipY;
	std::int16_t ClipW;
	std::int16_t ClipH;
	std::int16_t SampleX0;
	std::int16_t SampleY0;
	std::int16_t SampleX1;
	std::int16_t SampleY1;
	std::int16_t XOff;
	std::int16_t YOff;
	std::int16_t TacticalY;
	std::int16_t WaveStartMiddleX;
	std::int16_t WaveStartMiddleY;
	std::uint16_t StartZVal;
	std::uint8_t Direction;
	bool ZUnwrapped;
	bool IsMagnetic;
	bool PreInset;
};

struct SpotLightPayload {
	unsigned char const * SrcBase;
	std::int32_t SrcStride;
	std::int16_t AbsX;
	std::int16_t AbsY;
	std::int16_t SrcX;
	std::int16_t SrcY;
	std::int16_t Width;
	std::int16_t Height;
	std::int8_t ColorMode;
	std::uint8_t DisableFlags;
};

struct RenderCommand {
	RenderCmdKind Kind;
	std::uint8_t KernelKind{0};
	std::uint8_t CmdFlags{0};
	std::uint8_t Reserved0{0};
	std::int16_t Y0;
	std::int16_t Y1;
	union {
		IsoDiamondPayload IsoDiamond;
		IsoExtraPayload IsoExtra;
		RleSpritePayload RleSprite;
		BitSpritePayload BitSprite;
		VoxelCompositePayload VoxelComposite;
		DepthAlphaPixelPayload DepthAlphaPixel;
		DepthShadedLinePayload DepthShadedLine;
		DepthAntialiasedLinePayload DepthAntialiasedLine;
		FillRectPayload FillRect;
		DashedLinePayload DashedLine;
		EllipsePayload Ellipse;
		WaveLaserPayload WaveLaser;
		WaveDistortPayload WaveDistort;
		SpotLightPayload SpotLight;
	};

	RenderCommand(RenderCmdKind kind, int y0, int y1)
		: Kind(kind), Y0(static_cast<std::int16_t>(y0)), Y1(static_cast<std::int16_t>(y1))
	{
	}
};

static_assert(sizeof(RenderCommand) <= 64, "RenderCommand must fit in a 64-byte cache line");

bool Blitter_Writes_Depth(Blitter const * blitter)
{
	return blitter != nullptr && dynamic_cast<DepthWriteBlitter const *>(blitter) != nullptr;
}

bool Rle_Blitter_Writes_Depth(RLEBlitter const * blitter)
{
	return blitter != nullptr && dynamic_cast<DepthWriteRLEBlitter const *>(blitter) != nullptr;
}

BlitKernelKind Classify_Blit_Kernel(Blitter const & blitter, ConvertClass const * hint = nullptr)
{
	if (hint != nullptr) {
		return hint->Is_Trans_Xlat_Alpha_ZRead_16(&blitter)
			? BlitKernelKind::TransXlatAlphaZRead16
			: BlitKernelKind::Generic;
	}
	if (typeid(blitter) == typeid(BlitTransXlatAlphaZRead<unsigned short>)) {
		return BlitKernelKind::TransXlatAlphaZRead16;
	}
	return BlitKernelKind::Generic;
}

RleKernelKind Classify_Rle_Kernel(RLEBlitter const & blitter, ConvertClass const * hint = nullptr)
{
	if (hint != nullptr) {
		if (hint->Is_RLE_Darken_ZRead_16(&blitter)) {
			return RleKernelKind::DarkenZRead16;
		}
		if (hint->Is_RLE_Trans_Xlat_Alpha_ZRead_16(&blitter)) {
			return RleKernelKind::TransXlatAlphaZRead16;
		}
		if (hint->Is_RLE_Trans_ZRemap_Xlat_Alpha_ZRead_16(&blitter)) {
			return RleKernelKind::TransZRemapXlatAlphaZRead16;
		}
		return RleKernelKind::Generic;
	}
	std::type_info const & ti = typeid(blitter);
	if (ti == typeid(RLEBlitTransDarkenZRead<unsigned short>)) {
		return RleKernelKind::DarkenZRead16;
	}
	if (ti == typeid(RLEBlitTransXlatAlphaZRead<unsigned short>)) {
		return RleKernelKind::TransXlatAlphaZRead16;
	}
	if (ti == typeid(RLEBlitTransZRemapXlatAlphaZRead<unsigned short>)) {
		return RleKernelKind::TransZRemapXlatAlphaZRead16;
	}
	return RleKernelKind::Generic;
}

struct RenderViewState {
	unsigned char * TargetBase{nullptr};
	int TargetPitch{0};
	int TargetBpp{0};
	int TargetWidth{0};
	int TargetHeight{0};

	std::uintptr_t ZOrigin{0};
	std::uintptr_t ZEnd{0};
	std::uintptr_t ZSize{0};
	int ZWidth{0};
	int ZHeight{0};
	int ZBoundsY{0};
	int ZBiasX{0};

	std::uintptr_t AOrigin{0};
	std::uintptr_t AEnd{0};
	std::uintptr_t ASize{0};
	int AWidth{0};
	int ABoundsY{0};
	int ABiasX{0};

	int ClipX0{0};
	int ClipX1{32767};

	inline unsigned short * Target_Row_16(int x, int y) const
	{
		return reinterpret_cast<unsigned short *>(TargetBase + y * TargetPitch + x * 2);
	}

	inline unsigned char * Target_Row_Bytes(int x, int y) const
	{
		return TargetBase + y * TargetPitch + x * TargetBpp;
	}

	inline std::uintptr_t Wrap_Z_Addr(std::uintptr_t addr) const
	{
		if (addr >= ZEnd) {
			addr -= ZSize;
		}
		return addr;
	}

	inline std::uintptr_t Wrap_A_Addr(std::uintptr_t addr) const
	{
		if (addr >= AEnd) {
			addr -= ASize;
		}
		return addr;
	}

	inline std::uintptr_t Z_Addr(int x, int y_rel) const
	{
		std::uintptr_t const raw = ZOrigin + (static_cast<std::intptr_t>(y_rel) * ZWidth + (x + ZBiasX)) * 2;
		return Wrap_Z_Addr(raw);
	}

	inline std::uintptr_t A_Addr(int x, int y_rel) const
	{
		std::uintptr_t const raw = AOrigin + (static_cast<std::intptr_t>(y_rel) * AWidth + (x + ABiasX)) * 2;
		return Wrap_A_Addr(raw);
	}
};

struct PoseSpanRow {
	std::uint32_t DataBegin;
	std::uint32_t DataEnd;
};

struct PoseEntry {
	unsigned char const * Packed;
	unsigned char const * XlatTable;
	std::uint64_t XlatHash;
	std::uint16_t Width;
	std::uint16_t Height;
	std::uint32_t RowOffsetsBase;
	std::uint32_t SpanRowsBase;
	bool HasTranslatedZero{false};
};

enum : std::uint32_t {
	POSE_HASH_CAPACITY = 4096u,
	POSE_HASH_MASK = POSE_HASH_CAPACITY - 1u,
	POSE_MAX_ACTIVE = 3072u,
	POSE_NONE_U32 = 0xFFFFFFFFu
};

constexpr std::uint16_t POSE_SLOT_EMPTY = 0xFFFFu;

std::uint64_t Hash_Xlat_256(unsigned char const * xlat)
{
	std::uint64_t h = 0xCBF29CE484222325ull;
	for (std::size_t i = 0; i < 256u; i += 8u) {
		std::uint64_t word;
		std::memcpy(&word, xlat + i, sizeof(word));
		h ^= word;
		h *= 0x100000001B3ull;
	}
	return h;
}

struct MTRenderState {
	bool Recording{false};
	bool TargetLocked{false};
	int BandHeight{DEFAULT_BAND_HEIGHT};
	Surface * TargetSurface{nullptr};
	Surface * ZSurface{nullptr};
	Surface * ASurface{nullptr};
	std::uintptr_t TargetMemLo{0};
	std::uintptr_t TargetMemHi{0};
	std::uintptr_t ZMemLo{0};
	std::uintptr_t ZMemHi{0};
	std::uintptr_t AMemLo{0};
	std::uintptr_t AMemHi{0};
	Rect Viewport{0, 0, 0, 0};
	int SurfaceOriginX{0};
	int SurfaceOriginY{0};
	int NumBands{0};
	int LastRemapOffset{-1};
	bool HasVoxelCacheRefs{false};

	RenderViewState View;
	std::vector<RenderCommand> Commands;
	std::vector<RenderCmdMeta> CommandMeta;
	std::vector<std::vector<int>> BandBuckets;
	std::vector<int> CrossBandIndices;
	std::vector<std::uint8_t> ScratchArena;
	std::size_t ScratchUsed{0};

	struct RleArenaDedupSlot {
		std::uint32_t Stamp{0};
		void const * KeyPtr{nullptr};
		std::uint16_t TopMargin{0};
		std::uint16_t Height{0};
		std::uint32_t ArenaOffset{0};
	};
	std::array<RleArenaDedupSlot, 256> RleArenaDedup{};
	std::uint32_t RleArenaDedupStamp{1};

	bool AsyncCaptureArmed{false};
	bool AsyncCaptureIncomplete{false};
	bool AsyncCaptureSucceeded{false};
	bool AsyncFallbackBgCopied{false};
	bool AsyncFallbackFailed{false};
	bool AsyncFallbackMaterialized{true};
	Surface * AsyncFallbackTileSurface{nullptr};
	Rect AsyncFallbackTileRect{0, 0, 0, 0};

	struct PinnedAsyncSnapshot {
		bool Valid{false};
		Rect RecordedViewport{0, 0, 0, 0};
		int RecordedTargetWidth{0};
		int RecordedTargetHeight{0};
		std::vector<RenderCommand> Commands;
		std::vector<RenderCmdMeta> CommandMeta;
		std::vector<std::uint8_t> ScratchArena;
		std::vector<PoseEntry> PoseEntries;
		std::vector<std::uint32_t> PoseRowOffsets;
		std::vector<PoseSpanRow> PoseSpanRows;
		std::vector<std::uint8_t> PoseSpanData;
		std::vector<std::uint8_t> CleanDepthBytes;
		int CleanDepthRowBytes{0};
		int CleanDepthRows{0};
		bool HasDepthWrites{false};
		bool DepthDirty{false};
		std::vector<AlphaLightingRemapClass *> RetainedLightRemaps;
		std::vector<RenderCommand> ReplayCommands;
		std::vector<std::vector<int>> ReplayBandBuckets;
		std::vector<int> ReplayCrossBandIndices;
	} PinnedSnapshot;
	bool ClearPoseVectorsBeforeNextPass{false};

	std::array<std::uint16_t, POSE_HASH_CAPACITY> PoseHashSlots;
	std::uint32_t PoseDirectoryCount{0};
	std::vector<PoseEntry> PoseEntries;
	std::vector<std::uint32_t> PoseRowOffsets;
	std::vector<PoseSpanRow> PoseSpanRows;
	std::vector<std::uint8_t> PoseSpanData;
	std::uint64_t ObservedVoxelResetEpoch{0};
	bool ClearPoseVectorsOnFlush{false};
	bool ResolvingMultipart{false};
	unsigned char const * XlatMruPtr[2]{nullptr, nullptr};
	std::uint64_t XlatMruHash[2]{0, 0};
	int XlatMruHand{0};

	std::vector<AlphaLightingRemapClass *> RetainedLightRemaps;

	std::atomic<std::uint64_t> StatEnqueued{0};
	std::atomic<std::uint64_t> EnqueuedAtReset{0};
	std::uint64_t OwnerEnqueued{0};
	std::atomic<std::uint64_t> StatFlushes{0};
	std::atomic<std::uint64_t> StatMidPassFlushes{0};
	std::atomic<std::uint64_t> StatVoxelCacheResetFlushes{0};
	std::atomic<std::uint64_t> StatCrossBandCommands{0};
	std::atomic<std::uint64_t> StatPoseCacheHits{0};
	std::atomic<std::uint64_t> StatPoseCacheDecodes{0};

	MTRenderState(void)
	{
		PoseHashSlots.fill(POSE_SLOT_EMPTY);
	}

	void Reset_Xlat_Mru(void)
	{
		XlatMruPtr[0] = nullptr;
		XlatMruPtr[1] = nullptr;
		XlatMruHash[0] = 0;
		XlatMruHash[1] = 0;
		XlatMruHand = 0;
	}

	std::uint64_t Resolve_Xlat_Hash(unsigned char const * xlat)
	{
		if (xlat == nullptr) {
			return 0;
		}
		if (xlat == XlatMruPtr[0]) {
			return XlatMruHash[0];
		}
		if (xlat == XlatMruPtr[1]) {
			return XlatMruHash[1];
		}
		std::uint64_t const h = Hash_Xlat_256(xlat);
		XlatMruPtr[XlatMruHand] = xlat;
		XlatMruHash[XlatMruHand] = h;
		XlatMruHand ^= 1;
		return h;
	}

	void Invalidate_Rle_Arena_Dedup(void)
	{
		if (++RleArenaDedupStamp == 0) {
			RleArenaDedup.fill(RleArenaDedupSlot{});
			RleArenaDedupStamp = 1;
		}
	}

	void Reset_Scratch(void)
	{
		ScratchUsed = 0;
		Invalidate_Rle_Arena_Dedup();
	}

	void Clear_All_Pose_Storage(void)
	{
		Invalidate_Rle_Arena_Dedup();
		PoseHashSlots.fill(POSE_SLOT_EMPTY);
		PoseDirectoryCount = 0;
		PoseEntries.clear();
		PoseRowOffsets.clear();
		PoseSpanRows.clear();
		PoseSpanData.clear();
		ClearPoseVectorsOnFlush = false;
	}

	void Invalidate_Pose_Cache(void)
	{
		if (Commands.empty() && !ResolvingMultipart) {
			Clear_All_Pose_Storage();
		} else {
			Invalidate_Rle_Arena_Dedup();
			PoseHashSlots.fill(POSE_SLOT_EMPTY);
			PoseDirectoryCount = 0;
			ClearPoseVectorsOnFlush = true;
		}
	}

	bool Reserve_Pose_Capacity(int needed_slots)
	{
		Sync_Pose_Cache_Epoch();
		if (needed_slots <= 0 || needed_slots > static_cast<int>(POSE_MAX_ACTIVE)) {
			return false;
		}
		if (PoseDirectoryCount + static_cast<std::size_t>(needed_slots) > POSE_MAX_ACTIVE) {
			Invalidate_Pose_Cache();
		}
		if (PoseEntries.size() + static_cast<std::size_t>(needed_slots) > 65534u) {
			return false;
		}
		return true;
	}

	void Sync_Pose_Cache_Epoch(void)
	{
		std::uint64_t const cur = Current_Voxel_Buffer_Reset_Epoch();
		if (cur != ObservedVoxelResetEpoch) {
			ObservedVoxelResetEpoch = cur;
			Invalidate_Pose_Cache();
		}
	}

	std::size_t Allocate_Scratch(std::size_t bytes)
	{
		std::size_t const offset = ScratchUsed;
		if (offset + bytes > ScratchArena.size()) {
			ScratchArena.resize(offset + bytes);
		}
		ScratchUsed += bytes;
		return offset;
	}

	int Intern_Remap(unsigned char const * remap)
	{
		if (remap == nullptr) {
			return -1;
		}
		if (LastRemapOffset >= 0
			&& std::memcmp(ScratchArena.data() + static_cast<std::size_t>(LastRemapOffset), remap, 256u) == 0) {
			return LastRemapOffset;
		}
		int const off = static_cast<int>(Allocate_Scratch(256u));
		std::memcpy(ScratchArena.data() + static_cast<std::size_t>(off), remap, 256u);
		LastRemapOffset = off;
		return off;
	}

	std::uint16_t Find_Or_Create_Pose(unsigned char const * packed, int width, int height, unsigned char const * xlat)
	{
		Sync_Pose_Cache_Epoch();
		if (width <= 0 || height <= 0 || width > 4096 || height > 4096) {
			return POSE_SLOT_EMPTY;
		}
		std::uint64_t const xlat_hash = Resolve_Xlat_Hash(xlat);
		std::uint32_t const p32 = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(packed) >> 3);
		std::uint32_t const x32 = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(xlat) >> 3);
		std::uint32_t slot = ((p32 * 0x9E3779B1u) ^ (x32 * 0x85EBCA6Bu)) & POSE_HASH_MASK;

		for (;;) {
			std::uint16_t const idx = PoseHashSlots[slot];
			if (idx == POSE_SLOT_EMPTY) {
				break;
			}
			PoseEntry const & e = PoseEntries[idx];
			if (e.Packed == packed && e.XlatTable == xlat && e.XlatHash == xlat_hash
				&& e.Width == static_cast<std::uint16_t>(width) && e.Height == static_cast<std::uint16_t>(height)) {
				StatPoseCacheHits.fetch_add(1, std::memory_order_relaxed);
				return idx;
			}
			slot = (slot + 1u) & POSE_HASH_MASK;
		}

		if (PoseDirectoryCount >= POSE_MAX_ACTIVE) {
			Invalidate_Pose_Cache();
			if (PoseEntries.size() >= 65534u) {
				return POSE_SLOT_EMPTY;
			}
			slot = ((p32 * 0x9E3779B1u) ^ (x32 * 0x85EBCA6Bu)) & POSE_HASH_MASK;
		} else if (PoseEntries.size() >= 65534u) {
			return POSE_SLOT_EMPTY;
		}

		std::uint16_t const new_idx = static_cast<std::uint16_t>(PoseEntries.size());
		PoseEntry entry;
		entry.Packed = packed;
		entry.XlatTable = xlat;
		entry.XlatHash = xlat_hash;
		entry.Width = static_cast<std::uint16_t>(width);
		entry.Height = static_cast<std::uint16_t>(height);
		entry.RowOffsetsBase = POSE_NONE_U32;
		entry.SpanRowsBase = POSE_NONE_U32;
		PoseEntries.push_back(entry);
		PoseHashSlots[slot] = new_idx;
		++PoseDirectoryCount;
		StatPoseCacheDecodes.fetch_add(1, std::memory_order_relaxed);
		return new_idx;
	}

	std::uint32_t Ensure_Pose_Row_Offsets(std::uint16_t pose_idx)
	{
		PoseEntry & pose = PoseEntries[pose_idx];
		if (pose.RowOffsetsBase == POSE_NONE_U32) {
			std::uint32_t const base = static_cast<std::uint32_t>(PoseRowOffsets.size());
			PoseRowOffsets.resize(static_cast<std::size_t>(base) + pose.Height);
			unsigned char const * row = pose.Packed;
			for (int y = 0; y < pose.Height; ++y) {
				PoseRowOffsets[static_cast<std::size_t>(base) + y] = static_cast<std::uint32_t>(row - pose.Packed);
				row += Rle_Row_Size(row);
			}
			pose.RowOffsetsBase = base;
		}
		return pose.RowOffsetsBase;
	}

	bool Ensure_Pose_Opaque_Spans(std::uint16_t pose_idx)
	{
		PoseEntry & pose = PoseEntries[pose_idx];
		if (pose.SpanRowsBase != POSE_NONE_U32) {
			return true;
		}
		if (pose.XlatTable == nullptr || pose.Width > 256u || pose.Height > 256u) {
			return false;
		}

		std::size_t const old_rows_size = PoseSpanRows.size();
		std::size_t const old_data_size = PoseSpanData.size();
		PoseSpanRows.resize(old_rows_size + pose.Height);

		unsigned char const * const xlat = pose.XlatTable;
		unsigned char const * row = pose.Packed;
		unsigned char run_buf[256];

		for (int y = 0; y < pose.Height; ++y) {
			int const bytes = Rle_Row_Size(row);
			if (bytes < static_cast<int>(sizeof(unsigned short))) {
				PoseSpanRows.resize(old_rows_size);
				PoseSpanData.resize(old_data_size);
				return false;
			}
			std::uint32_t const row_data_begin = static_cast<std::uint32_t>(PoseSpanData.size());
			unsigned char const * in = row + sizeof(unsigned short);
			unsigned char const * const end = row + bytes;
			int x = 0;
			int run_start = -1;
			int run_len = 0;

			auto flush_run = [&]() {
				int off = 0;
				while (run_len > 0) {
					int const chunk = std::min(run_len, 255);
					PoseSpanData.push_back(static_cast<std::uint8_t>(run_start + off));
					PoseSpanData.push_back(static_cast<std::uint8_t>(chunk));
					std::size_t const pos = PoseSpanData.size();
					PoseSpanData.resize(pos + static_cast<std::size_t>(chunk));
					std::memcpy(PoseSpanData.data() + pos, run_buf + off, static_cast<std::size_t>(chunk));
					off += chunk;
					run_len -= chunk;
				}
				run_start = -1;
			};

			while (x < pose.Width) {
				if (in == end) {
					PoseSpanRows.resize(old_rows_size);
					PoseSpanData.resize(old_data_size);
					return false;
				}
				unsigned char const value = *in++;
				if (value != 0) {
					if (run_start < 0) {
						run_start = x;
						run_len = 0;
					}
					run_buf[run_len++] = xlat[value];
					pose.HasTranslatedZero |= (xlat[value] == 0);
					++x;
				} else {
					if (in == end || *in == 0) {
						PoseSpanRows.resize(old_rows_size);
						PoseSpanData.resize(old_data_size);
						return false;
					}
					if (run_len > 0) {
						flush_run();
					}
					int const count = std::min<int>(*in++, pose.Width - x);
					x += count;
				}
			}
			if (run_len > 0) {
				flush_run();
			}

			PoseSpanRow & srow = PoseSpanRows[old_rows_size + static_cast<std::size_t>(y)];
			srow.DataBegin = row_data_begin;
			srow.DataEnd = static_cast<std::uint32_t>(PoseSpanData.size());
			row = end;
		}

		pose.SpanRowsBase = static_cast<std::uint32_t>(old_rows_size);
		return true;
	}

	void Retain_Light_Remap(AlphaLightingRemapClass * aremap)
	{
		if (aremap == nullptr) {
			return;
		}
		for (std::size_t i = 0; i < RetainedLightRemaps.size(); ++i) {
			if (RetainedLightRemaps[i] == aremap) {
				return;
			}
		}
		aremap->RefCount++;
		RetainedLightRemaps.push_back(aremap);
	}

	void Release_Light_Remaps(void)
	{
		for (std::size_t i = 0; i < RetainedLightRemaps.size(); ++i) {
			AlphaLightingRemapInit.Deinit(RetainedLightRemaps[i]);
		}
		RetainedLightRemaps.clear();
	}

	void Release_Pinned_Snapshot(void)
	{
		for (std::size_t i = 0; i < PinnedSnapshot.RetainedLightRemaps.size(); ++i) {
			AlphaLightingRemapInit.Deinit(PinnedSnapshot.RetainedLightRemaps[i]);
		}
		PinnedSnapshot.RetainedLightRemaps.clear();
		PinnedSnapshot.Commands.clear();
		PinnedSnapshot.CommandMeta.clear();
		PinnedSnapshot.ScratchArena.clear();
		PinnedSnapshot.PoseEntries.clear();
		PinnedSnapshot.PoseRowOffsets.clear();
		PinnedSnapshot.PoseSpanRows.clear();
		PinnedSnapshot.PoseSpanData.clear();
		PinnedSnapshot.CleanDepthBytes.clear();
		PinnedSnapshot.CleanDepthRowBytes = 0;
		PinnedSnapshot.CleanDepthRows = 0;
		PinnedSnapshot.HasDepthWrites = false;
		PinnedSnapshot.DepthDirty = false;
		PinnedSnapshot.RecordedTargetWidth = 0;
		PinnedSnapshot.RecordedTargetHeight = 0;
		PinnedSnapshot.Valid = false;
		if (ClearPoseVectorsBeforeNextPass) {
			Clear_All_Pose_Storage();
			ClearPoseVectorsBeforeNextPass = false;
		}
	}

	Rect Normalize_Surface_Rect(Rect const & r) const
	{
		return Rect(r.X - SurfaceOriginX, r.Y - SurfaceOriginY, r.Width, r.Height);
	}

	Point2D Normalize_Surface_Point(Point2D const & pt) const
	{
		return Point2D(pt.X - SurfaceOriginX, pt.Y - SurfaceOriginY);
	}

	bool Ensure_Async_Fallback_Background_Copied(void)
	{
		if (!AsyncCaptureArmed) {
			return TargetLocked && (View.TargetBase != nullptr) && !AsyncFallbackFailed;
		}
		if (AsyncFallbackFailed) {
			return false;
		}
		if (AsyncFallbackBgCopied) {
			if (!TargetLocked || View.TargetBase == nullptr) {
				AsyncFallbackFailed = true;
				AsyncFallbackMaterialized = false;
				return false;
			}
			return true;
		}
		if (AsyncFallbackTileSurface == nullptr || TargetSurface == nullptr) {
			if (TargetLocked && TargetSurface != nullptr) {
				InternalLockScope guard;
				TargetSurface->Unlock();
			}
			TargetLocked = false;
			View.TargetBase = nullptr;
			AsyncFallbackFailed = true;
			AsyncFallbackMaterialized = false;
			return false;
		}
		InternalLockScope guard;
		if (TargetLocked) {
			TargetSurface->Unlock();
			TargetLocked = false;
			View.TargetBase = nullptr;
		}
		bool const blit_ok = TargetSurface->Blit_From(AsyncFallbackTileRect, *AsyncFallbackTileSurface, AsyncFallbackTileRect);
		if (!blit_ok) {
			AsyncFallbackFailed = true;
			AsyncFallbackMaterialized = false;
			return false;
		}
		void * const relocked = TargetSurface->Lock(Point2D(0, 0));
		if (relocked == nullptr) {
			TargetLocked = false;
			View.TargetBase = nullptr;
			AsyncFallbackFailed = true;
			AsyncFallbackMaterialized = false;
			return false;
		}
		View.TargetBase = static_cast<unsigned char *>(relocked);
		TargetLocked = true;
		AsyncFallbackBgCopied = true;
		return true;
	}

	void Refresh_Ring_Origins(void)
	{
		InternalLockScope guard;
		View.ZOrigin = DepthBuffer->Get_Buffer_Offset(Point2D(0, 0));
		View.ZEnd = DepthBuffer->Get_Buffer_End();
		View.ZWidth = static_cast<int>(DepthBuffer->Get_Buffer_Width());
		View.ZHeight = DepthBuffer->Get_Buffer_Height();
		View.ZSize = static_cast<std::size_t>(View.ZWidth) * View.ZHeight * 2;
		View.ZBoundsY = DepthBuffer->Bounds.Y;
		View.ZBiasX = 0;

		std::uintptr_t const z_start = reinterpret_cast<std::uintptr_t>(ZSurface->Lock(Point2D(0, 0)));
		ZSurface->Unlock();
		ZMemLo = z_start;
		ZMemHi = View.ZEnd;

		View.AOrigin = AlphaBuffer->Get_Buffer_Offset(Point2D(0, 0));
		View.AEnd = AlphaBuffer->Get_Buffer_End();
		View.AWidth = static_cast<int>(AlphaBuffer->Get_Buffer_Width());
		View.ABoundsY = AlphaBuffer->Bounds.Y;
		View.ABiasX = 0;
		View.ClipX0 = Viewport.X;
		View.ClipX1 = Viewport.X + Viewport.Width;
		std::uintptr_t const a_start = reinterpret_cast<std::uintptr_t>(ASurface->Lock(Point2D(0, 0)));
		ASurface->Unlock();
		View.ASize = View.AEnd - a_start;
		AMemLo = a_start;
		AMemHi = View.AEnd;
	}

	bool Overlaps_Pass_Storage(std::uintptr_t lo, std::uintptr_t hi) const
	{
		if (lo >= hi) {
			return false;
		}
		return (lo < TargetMemHi && TargetMemLo < hi)
			|| (lo < ZMemHi && ZMemLo < hi)
			|| (lo < AMemHi && AMemLo < hi);
	}

	RenderCommand & Record_Command(RenderCmdKind kind, int y0, int y1, bool cross_band = false)
	{
		assert(y0 >= Viewport.Y && y0 < y1 && y1 <= Viewport.Y + Viewport.Height);
		if (Commands.empty()) {
			Refresh_Ring_Origins();
		}
		int const cmd_idx = static_cast<int>(Commands.size());
		RenderCommand & cmd = Commands.emplace_back(kind, y0, y1);
		CommandMeta.push_back(g_CurrentCmdMeta);
		if (cross_band) {
			CrossBandIndices.push_back(cmd_idx);
			StatCrossBandCommands.fetch_add(1, std::memory_order_relaxed);
		} else {
			int const b0 = (y0 - Viewport.Y) / BandHeight;
			int const b1 = (y1 - 1 - Viewport.Y) / BandHeight;
			for (int b = b0; b <= b1; ++b) {
				BandBuckets[static_cast<std::size_t>(b)].push_back(cmd_idx);
			}
		}
		StatEnqueued.store(++OwnerEnqueued, std::memory_order_relaxed);
		return cmd;
	}

	void Rollback_Commands_From(std::size_t saved_count, bool saved_has_voxel_refs)
	{
		while (Commands.size() > saved_count) {
			int const idx = static_cast<int>(Commands.size() - 1);
			RenderCommand const & cmd = Commands.back();
			if (!CrossBandIndices.empty() && CrossBandIndices.back() == idx) {
				CrossBandIndices.pop_back();
				StatCrossBandCommands.fetch_sub(1, std::memory_order_relaxed);
			} else {
				int const b0 = (cmd.Y0 - Viewport.Y) / BandHeight;
				int const b1 = (cmd.Y1 - 1 - Viewport.Y) / BandHeight;
				for (int b = b0; b <= b1; ++b) {
					auto & bucket = BandBuckets[static_cast<std::size_t>(b)];
					if (!bucket.empty() && bucket.back() == idx) {
						bucket.pop_back();
					}
				}
			}
			Commands.pop_back();
			if (!CommandMeta.empty()) {
				CommandMeta.pop_back();
			}
			StatEnqueued.store(--OwnerEnqueued, std::memory_order_relaxed);
		}
		HasVoxelCacheRefs = saved_has_voxel_refs;
	}
};

MTRenderState & State(void)
{
	static MTRenderState st;
	return st;
}

void Execute_Iso_Diamond(IsoDiamondPayload const & cmd, RenderViewState const & view, int band_y0, int band_y1)
{
	int const row_begin = std::max<int>(0, band_y0 - cmd.LockY);
	int const row_end = std::min<int>(cmd.SpanHeight, band_y1 - cmd.LockY);
	if (row_begin >= row_end) {
		return;
	}

	unsigned short const * row_src_off = &_iso_row_offsets[cmd.TableOffset + row_begin * ISO_W];
	unsigned short const * const row0_src_off = &_iso_row_offsets[cmd.TableOffset];
	unsigned char const * row_start_col = &_iso_start_cols[cmd.TableOffset + row_begin * ISO_W];
	unsigned char const * row_run_len = &_iso_run_lengths[cmd.RightClipIndex][cmd.TableOffset + row_begin * ISO_W];

	unsigned short * row_dest = view.Target_Row_16(cmd.LockX, cmd.LockY + row_begin);
	unsigned short * row_alpha0 = reinterpret_cast<unsigned short *>(view.A_Addr(cmd.LockX, cmd.LockY - view.ABoundsY));
	unsigned short * row_alpha = row_alpha0 + row_begin * view.AWidth;

	if (cmd.UseZ) {
		unsigned short * const row_depth0 = reinterpret_cast<unsigned short *>(view.Z_Addr(cmd.LockX, cmd.LockY - view.ZBoundsY));
		unsigned short * row_depth = row_depth0 + row_begin * view.ZWidth;
		bool const may_wrap_z = reinterpret_cast<std::uintptr_t>(row_depth0)
			+ static_cast<unsigned int>((cmd.SpanWidth + 2 + cmd.SpanHeight * view.ZWidth) * 2) >= view.ZEnd;

		if (may_wrap_z) {
			if (cmd.Fill) {
				for (int row = row_begin; row < row_end; ++row) {
					int const start = *row_start_col;
					unsigned short * dptr = row_dest + start;
					unsigned short * zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(row_depth + start)));
					int run = *row_run_len;
					while (run > 0) {
						*zptr = static_cast<unsigned short>(cmd.FillDepth);
						*dptr = static_cast<unsigned short>(cmd.FogColor);
						++dptr;
						++zptr;
						zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(zptr)));
						--run;
					}
					row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
					row_depth += view.ZWidth;
					row_start_col += ISO_W;
					row_run_len += ISO_W;
				}
			} else if (cmd.DepthOnly) {
				for (int row = row_begin; row < row_end; ++row) {
					int const start = *row_start_col;
					unsigned short * zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(row_depth + start)));
					int run = *row_run_len;
					while (run > 0) {
						*zptr = static_cast<unsigned short>(cmd.FillDepth);
						++zptr;
						zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(zptr)));
						--run;
					}
					row_depth += view.ZWidth;
					row_start_col += ISO_W;
					row_run_len += ISO_W;
				}
			} else if (cmd.Fog) {
				if (!cmd.BlendedFog) {
					int const fixed_off = *row0_src_off;
					for (int row = row_begin; row < row_end; ++row) {
						int const start = *row_start_col;
						unsigned short * dptr = row_dest + start;
						unsigned short * zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(row_depth + start)));
						int run = *row_run_len;
						int checker = (fixed_off + row + cmd.ClipTop) & 1;
						while (run > 0) {
							if (checker) {
								*dptr = static_cast<unsigned short>(cmd.FogColor);
							}
							*zptr = 0;
							checker = (checker == 0);
							++dptr;
							++zptr;
							zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(zptr)));
							--run;
						}
						row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
						row_depth += view.ZWidth;
						row_start_col += ISO_W;
						row_run_len += ISO_W;
					}
				} else {
					for (int row = row_begin; row < row_end; ++row) {
						int const start = *row_start_col;
						unsigned short * dptr = row_dest + start;
						unsigned short * zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(row_depth + start)));
						int run = *row_run_len;
						while (run > 0) {
							if (*zptr > static_cast<int>(cmd.FillDepth)) {
								*dptr = static_cast<unsigned short>(cmd.FogColor + (cmd.HalfbrightMask & (*dptr >> 1)));
							}
							*zptr = 0;
							++dptr;
							++zptr;
							zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(zptr)));
							--run;
						}
						row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
						row_depth += view.ZWidth;
						row_start_col += ISO_W;
						row_run_len += ISO_W;
					}
				}
			} else {
				for (int row = row_begin; row < row_end; ++row) {
					int const rowoff = *row_src_off;
					unsigned char const * spix = cmd.ImageBase + rowoff;
					unsigned char const * sdep = cmd.DepthBase + rowoff;
					int const start = *row_start_col;
					unsigned short * dptr = row_dest + start;
					unsigned short * zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(row_depth + start)));
					unsigned short * aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(row_alpha + start)));
					int run = *row_run_len;
					while (run > 0) {
						unsigned short const zval = static_cast<unsigned short>(cmd.BaseDepth + *sdep);
						if (*zptr >= zval) {
							*zptr = zval;
							*dptr = cmd.PixelTranslate[*spix | cmd.LightRemap[*aptr]];
						}
						++sdep;
						++spix;
						++dptr;
						++zptr;
						zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(zptr)));
						++aptr;
						aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(aptr)));
						--run;
					}
					row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
					row_depth += view.ZWidth;
					row_alpha += view.AWidth;
					row_src_off += ISO_W;
					row_start_col += ISO_W;
					row_run_len += ISO_W;
				}
			}
		} else {
			bool const may_wrap_a = reinterpret_cast<std::uintptr_t>(row_alpha0)
				+ static_cast<unsigned int>((cmd.SpanWidth + 2 + cmd.SpanHeight * view.AWidth) * 2) >= view.AEnd;

			if (cmd.Fill) {
				for (int row = row_begin; row < row_end; ++row) {
					int const start = *row_start_col;
					unsigned short * dptr = row_dest + start;
					unsigned short * zptr = row_depth + start;
					int run = *row_run_len;
					while (run > 0) {
						*zptr = static_cast<unsigned short>(cmd.FillDepth);
						*dptr = static_cast<unsigned short>(cmd.FogColor);
						++dptr;
						++zptr;
						--run;
					}
					row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
					row_depth += view.ZWidth;
					row_start_col += ISO_W;
					row_run_len += ISO_W;
				}
			} else if (cmd.DepthOnly) {
				for (int row = row_begin; row < row_end; ++row) {
					int const start = *row_start_col;
					unsigned short * zptr = row_depth + start;
					int run = *row_run_len;
					while (run > 0) {
						*zptr = static_cast<unsigned short>(cmd.FillDepth);
						++zptr;
						--run;
					}
					row_depth += view.ZWidth;
					row_start_col += ISO_W;
					row_run_len += ISO_W;
				}
			} else if (cmd.Fog && !cmd.BlendedFog) {
				int const fixed_off = *row0_src_off;
				for (int row = row_begin; row < row_end; ++row) {
					int const start = *row_start_col;
					unsigned short * dptr = row_dest + start;
					unsigned short * zptr = row_depth + start;
					int run = *row_run_len;
					int checker = (fixed_off + row + cmd.ClipTop) & 1;
					while (run > 0) {
						if (checker) {
							*dptr = static_cast<unsigned short>(cmd.FogColor);
						}
						*zptr = 0;
						checker = (checker == 0);
						++dptr;
						++zptr;
						--run;
					}
					row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
					row_depth += view.ZWidth;
					row_start_col += ISO_W;
					row_run_len += ISO_W;
				}
			} else if (cmd.Fog) {
				for (int row = row_begin; row < row_end; ++row) {
					int const start = *row_start_col;
					unsigned short * dptr = row_dest + start;
					unsigned short * zptr = row_depth + start;
					int run = *row_run_len;
					while (run > 0) {
						if (*zptr > static_cast<int>(cmd.FillDepth)) {
							*dptr = static_cast<unsigned short>(cmd.FogColor + (cmd.HalfbrightMask & (*dptr >> 1)));
						}
						*zptr = 0;
						++dptr;
						++zptr;
						--run;
					}
					row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
					row_depth += view.ZWidth;
					row_start_col += ISO_W;
					row_run_len += ISO_W;
				}
			} else {
				for (int row = row_begin; row < row_end; ++row) {
					int const rowoff = *row_src_off;
					unsigned char const * spix = cmd.ImageBase + rowoff;
					unsigned char const * sdep = cmd.DepthBase + rowoff;
					int const start = *row_start_col;
					unsigned short * dptr = row_dest + start;
					unsigned short * zptr = row_depth + start;
					unsigned short * aptr = may_wrap_a
						? reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(row_alpha + start)))
						: (row_alpha + start);
					int run = *row_run_len;
					while (run > 0) {
						unsigned short const zval = static_cast<unsigned short>(cmd.BaseDepth + *sdep);
						if (*zptr >= zval) {
							*zptr = zval;
							*dptr = cmd.PixelTranslate[*spix | cmd.LightRemap[*aptr]];
						}
						++sdep;
						++spix;
						++dptr;
						++zptr;
						++aptr;
						if (may_wrap_a) {
							aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(aptr)));
						}
						--run;
					}
					row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
					row_depth += view.ZWidth;
					row_alpha += view.AWidth;
					row_src_off += ISO_W;
					row_start_col += ISO_W;
					row_run_len += ISO_W;
				}
			}
		}
	} else {
		bool const may_wrap_a = reinterpret_cast<std::uintptr_t>(row_alpha0)
			+ static_cast<unsigned int>((cmd.SpanWidth + 2 + cmd.SpanHeight * view.AWidth) * 2) >= view.AEnd;

		if (may_wrap_a) {
			for (int row = row_begin; row < row_end; ++row) {
				unsigned char const * spix = cmd.ImageBase + *row_src_off;
				int const start = *row_start_col;
				unsigned short * dptr = row_dest + start;
				unsigned short * aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(row_alpha + start)));
				int run = *row_run_len;
				while (run > 0) {
					*dptr = cmd.PixelTranslate[*spix | cmd.LightRemap[*aptr]];
					++dptr;
					++spix;
					++aptr;
					aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(aptr)));
					--run;
				}
				row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
				row_alpha += view.AWidth;
				row_src_off += ISO_W;
				row_start_col += ISO_W;
				row_run_len += ISO_W;
			}
		} else {
			for (int row = row_begin; row < row_end; ++row) {
				unsigned char const * spix = cmd.ImageBase + *row_src_off;
				int const start = *row_start_col;
				unsigned short * dptr = row_dest + start;
				unsigned short * aptr = row_alpha + start;
				int run = *row_run_len;
				while (run > 0) {
					*dptr = cmd.PixelTranslate[*spix | cmd.LightRemap[*aptr]];
					++dptr;
					++spix;
					++aptr;
					--run;
				}
				row_dest = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(row_dest) + view.TargetPitch);
				row_alpha += view.AWidth;
				row_src_off += ISO_W;
				row_start_col += ISO_W;
				row_run_len += ISO_W;
			}
		}
	}
}

void Execute_Iso_Extra(IsoExtraPayload const & cmd, RenderViewState const & view, int band_y0, int band_y1)
{
	int const row_begin = std::max<int>(0, band_y0 - cmd.LockY);
	int const row_end = std::min<int>(cmd.SpanHeight, band_y1 - cmd.LockY);
	if (row_begin >= row_end) {
		return;
	}

	int const image_row_step = cmd.ExtraWidth - cmd.SpanWidth;
	int const surf_row_step = view.TargetPitch - cmd.SpanWidth * 2;
	unsigned short * dptr = view.Target_Row_16(cmd.LockX, cmd.LockY + row_begin);
	unsigned char const * spix = cmd.SrcPixel0 + row_begin * cmd.ExtraWidth;
	unsigned short * aptr = reinterpret_cast<unsigned short *>(view.A_Addr(cmd.LockX, cmd.LockY + row_begin - view.ABoundsY));
	int const a_row_step = view.AWidth - cmd.SpanWidth;

	if (cmd.UseZ) {
		unsigned char const * sdep = cmd.SrcDepth0 + row_begin * cmd.ExtraWidth;
		unsigned short * const z0 = reinterpret_cast<unsigned short *>(view.Z_Addr(cmd.LockX, cmd.LockY - view.ZBoundsY));
		unsigned short * zptr = reinterpret_cast<unsigned short *>(view.Z_Addr(cmd.LockX, cmd.LockY + row_begin - view.ZBoundsY));
		int const z_row_step = view.ZWidth - cmd.SpanWidth;
		bool const may_wrap = reinterpret_cast<std::uintptr_t>(z0)
			+ static_cast<unsigned int>((cmd.SpanWidth + view.ZWidth + cmd.SpanHeight * view.ZWidth) * 2) >= view.ZEnd
			|| reinterpret_cast<std::uintptr_t>(aptr)
			+ static_cast<unsigned int>((cmd.SpanWidth + view.AWidth + (row_end - row_begin) * view.AWidth) * 2) >= view.AEnd;

		if (may_wrap) {
			for (int row = row_begin; row < row_end; ++row) {
				for (int col = 0; col < cmd.SpanWidth; ++col) {
					if (*spix) {
						unsigned short const zval = static_cast<unsigned short>(cmd.BaseDepth + *sdep);
						if (*zptr >= zval) {
							*dptr = cmd.PixelTranslate[*spix | cmd.LightRemap[*aptr]];
							*zptr = zval;
						}
					}
					++dptr;
					++spix;
					++sdep;
					++zptr;
					zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(zptr)));
					++aptr;
					aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(aptr)));
				}
				dptr = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(dptr) + surf_row_step);
				spix += image_row_step;
				sdep += image_row_step;
				zptr = reinterpret_cast<unsigned short *>(view.Wrap_Z_Addr(reinterpret_cast<std::uintptr_t>(zptr + z_row_step)));
				aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(aptr + a_row_step)));
			}
		} else {
			for (int row = row_begin; row < row_end; ++row) {
				for (int col = 0; col < cmd.SpanWidth; ++col) {
					if (*spix) {
						unsigned short const zval = static_cast<unsigned short>(cmd.BaseDepth + *sdep);
						if (*zptr >= zval) {
							*dptr = cmd.PixelTranslate[*spix | cmd.LightRemap[*aptr]];
							*zptr = zval;
						}
					}
					++dptr;
					++spix;
					++sdep;
					++zptr;
					++aptr;
				}
				dptr = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(dptr) + surf_row_step);
				spix += image_row_step;
				sdep += image_row_step;
				zptr += z_row_step;
				aptr += a_row_step;
			}
		}
	} else {
		bool const may_wrap_a = reinterpret_cast<std::uintptr_t>(aptr)
			+ static_cast<unsigned int>((cmd.SpanWidth + view.AWidth + (row_end - row_begin) * view.AWidth) * 2) >= view.AEnd;

		if (may_wrap_a) {
			for (int row = row_begin; row < row_end; ++row) {
				for (int col = 0; col < cmd.SpanWidth; ++col) {
					if (*spix) {
						*dptr = cmd.PixelTranslate[*spix | cmd.LightRemap[*aptr]];
					}
					++dptr;
					++aptr;
					aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(aptr)));
					++spix;
				}
				dptr = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(dptr) + surf_row_step);
				aptr = reinterpret_cast<unsigned short *>(view.Wrap_A_Addr(reinterpret_cast<std::uintptr_t>(aptr + a_row_step)));
				spix += image_row_step;
			}
		} else {
			for (int row = row_begin; row < row_end; ++row) {
				for (int col = 0; col < cmd.SpanWidth; ++col) {
					if (*spix) {
						*dptr = cmd.PixelTranslate[*spix | cmd.LightRemap[*aptr]];
					}
					++dptr;
					++spix;
					++aptr;
				}
				dptr = reinterpret_cast<unsigned short *>(reinterpret_cast<char *>(dptr) + surf_row_step);
				aptr += a_row_step;
				spix += image_row_step;
			}
		}
	}
}

template<bool HasTint, bool Opaque = false>
void Blit_Row_TransXlatAlphaZRead16(
	unsigned short * dst,
	unsigned char const * src,
	int len,
	int z_min,
	std::uintptr_t row_z,
	std::uintptr_t row_a,
	RenderViewState const & view,
	unsigned short const * xlat,
	unsigned short const * aLUT,
	unsigned short tint)
{
	if (z_min >= 65535 || len <= 0) {
		return;
	}
	unsigned short last_a = 0x7Fu;
	unsigned short const * lit_tbl = xlat + aLUT[0x7Fu];

	if (static_cast<std::size_t>(len) * 2u <= view.ZEnd - row_z
		&& static_cast<std::size_t>(len) * 2u <= view.AEnd - row_a) {
		unsigned short const * const zb = reinterpret_cast<unsigned short const *>(row_z);
		unsigned short const * const ap = reinterpret_cast<unsigned short const *>(row_a);
		int i = 0;
#if defined(_M_X64) || defined(_M_IX86)
		__m128i const bias = _mm_set1_epi16(short(-32768));
		__m128i const zmin_v = _mm_set1_epi16(static_cast<short>(z_min));
		__m128i last_a_v = _mm_set1_epi16(static_cast<short>(last_a));
		while (i + 8 <= len) {
			int transparent = 0;
			if constexpr (!Opaque) {
				__m128i const sv = _mm_loadl_epi64(reinterpret_cast<__m128i const *>(src + i));
#if defined(_M_X64)
				if (_mm_cvtsi128_si64(sv) == 0) {
#else
				if ((_mm_cvtsi128_si32(sv) | _mm_cvtsi128_si32(_mm_srli_si128(sv, 4))) == 0) {
#endif
					i += 8;
					continue;
				}
				transparent = _mm_movemask_epi8(_mm_cmpeq_epi8(sv, _mm_setzero_si128())) & 0xFF;
			}
			int zpass_mask = 0xFFFF;
			if (z_min >= 0) {
				__m128i const zv = _mm_loadu_si128(reinterpret_cast<__m128i const *>(zb + i));
				zpass_mask = _mm_movemask_epi8(_mm_cmpgt_epi16(
					_mm_xor_si128(zv, bias), _mm_xor_si128(zmin_v, bias)));
				if (!zpass_mask) {
					i += 8;
					continue;
				}
			}
			__m128i const av = _mm_loadu_si128(reinterpret_cast<__m128i const *>(ap + i));
			if (zpass_mask == 0xFFFF && !transparent
				&& _mm_movemask_epi8(_mm_cmpeq_epi16(av, last_a_v)) == 0xFFFF) {
				unsigned short const mask = HasTint ? tint : 0;
				dst[i] = static_cast<unsigned short>(lit_tbl[src[i]] | mask);
				dst[i + 1] = static_cast<unsigned short>(lit_tbl[src[i + 1]] | mask);
				dst[i + 2] = static_cast<unsigned short>(lit_tbl[src[i + 2]] | mask);
				dst[i + 3] = static_cast<unsigned short>(lit_tbl[src[i + 3]] | mask);
				dst[i + 4] = static_cast<unsigned short>(lit_tbl[src[i + 4]] | mask);
				dst[i + 5] = static_cast<unsigned short>(lit_tbl[src[i + 5]] | mask);
				dst[i + 6] = static_cast<unsigned short>(lit_tbl[src[i + 6]] | mask);
				dst[i + 7] = static_cast<unsigned short>(lit_tbl[src[i + 7]] | mask);
				i += 8;
				continue;
			}
			for (int k = 0; k < 8; ++k) {
				if (!(zpass_mask & (1 << (2 * k))) || (transparent & (1 << k))) continue;
				unsigned short const aval = ap[i + k];
				if (aval != last_a) {
					last_a = aval;
					last_a_v = _mm_set1_epi16(static_cast<short>(aval));
					lit_tbl = xlat + aLUT[aval];
				}
				dst[i + k] = static_cast<unsigned short>(lit_tbl[src[i + k]] | (HasTint ? tint : 0));
			}
			i += 8;
		}
#endif
		while (i < len) {
			unsigned char const color = src[i];
			if ((Opaque || color != 0) && z_min < static_cast<int>(zb[i])) {
				unsigned short const aval = ap[i];
				if (aval != last_a) {
					last_a = aval;
					lit_tbl = xlat + aLUT[aval];
				}
				if constexpr (HasTint) {
					dst[i] = static_cast<unsigned short>(lit_tbl[color] | tint);
				} else {
					dst[i] = lit_tbl[color];
				}
			}
			++i;
		}
		return;
	}

	std::uintptr_t z_cur = row_z;
	std::uintptr_t a_cur = row_a;
	for (int i = 0; i < len; ++i) {
		unsigned char const color = src[i];
		if ((Opaque || color != 0) && z_min < static_cast<int>(*reinterpret_cast<unsigned short const *>(z_cur))) {
			unsigned short const aval = *reinterpret_cast<unsigned short const *>(a_cur);
			if (aval != last_a) {
				last_a = aval;
				lit_tbl = xlat + aLUT[aval];
			}
			if constexpr (HasTint) {
				dst[i] = static_cast<unsigned short>(lit_tbl[color] | tint);
			} else {
				dst[i] = lit_tbl[color];
			}
		}
		z_cur = view.Wrap_Z_Addr(z_cur + 2u);
		a_cur = view.Wrap_A_Addr(a_cur + 2u);
	}
}

template<bool HasTint>
inline void Blit_Opaque_Span_TransXlatAlphaZRead16(
	unsigned short * dst, unsigned char const * src, int len, int z_min,
	std::uintptr_t row_z, std::uintptr_t row_a, RenderViewState const & view,
	unsigned short const * xlat, unsigned short const * aLUT, unsigned short tint)
{
	Blit_Row_TransXlatAlphaZRead16<HasTint, true>(
		dst, src, len, z_min, row_z, row_a, view, xlat, aLUT, tint);
}

void Rle_Row_DarkenZRead16_NoZShape(
	unsigned short * dptr,
	unsigned char const * sbuffer,
	int length,
	int leadskip,
	int z_min,
	std::uintptr_t z_addr,
	RenderViewState const & view,
	unsigned short mask)
{
	if (z_min >= 65535 || length <= 0) {
		return;
	}
	unsigned short const rle_bytes = Rle_Row_Size(sbuffer);
	unsigned char const * sptr = sbuffer + sizeof(unsigned short);
	unsigned char const * const sptr_end = sbuffer + rle_bytes;

	if (leadskip > 0) {
		int const transcount = Skip_Leading_Pixels(sptr, leadskip);
		dptr += transcount;
		length -= transcount;
		if (length <= 0) {
			return;
		}
		z_addr = view.Wrap_Z_Addr(z_addr + static_cast<std::size_t>(transcount) * 2u);
	}

	if (static_cast<std::size_t>(length) * 2u <= view.ZEnd - z_addr) {
		unsigned short * zp = reinterpret_cast<unsigned short *>(z_addr);
		if (z_min < 0) {
#if defined(_M_X64) || defined(_M_IX86)
			__m128i const zero_v = _mm_setzero_si128();
			__m128i const mask_v = _mm_set1_epi16(static_cast<short>(mask));
			while (length >= 8 && (sptr_end - sptr) >= 16) {
				__m128i const s_v = _mm_loadu_si128(reinterpret_cast<__m128i const *>(sptr));
				int const zmask = _mm_movemask_epi8(_mm_cmpeq_epi8(s_v, zero_v));
				if ((zmask & 1) != 0) {
					unsigned char const skip = sptr[1];
					sptr += 2;
					length -= skip;
					dptr += skip;
					if (length <= 0) {
						return;
					}
					continue;
				}
				int run;
				if (zmask == 0) {
					run = (length < 16) ? length : 16;
				} else {
					unsigned long first_z = 0;
					_BitScanForward(&first_z, static_cast<unsigned long>(zmask));
					run = (static_cast<int>(first_z) < length) ? static_cast<int>(first_z) : length;
				}
				while (run >= 8) {
					__m128i const d_v = _mm_loadu_si128(reinterpret_cast<__m128i const *>(dptr));
					_mm_storeu_si128(reinterpret_cast<__m128i *>(dptr), _mm_and_si128(_mm_srli_epi16(d_v, 1), mask_v));
					sptr += 8;
					dptr += 8;
					length -= 8;
					run -= 8;
				}
				sptr += run;
				length -= run;
				while (run-- > 0) {
					*dptr = static_cast<unsigned short>((*dptr >> 1) & mask);
					++dptr;
				}
			}
#endif
			while (length > 0) {
				unsigned char const value = *sptr++;
				if (value == '\0') {
					unsigned char const skip = *sptr++;
					length -= skip;
					dptr += skip;
				} else {
					*dptr = static_cast<unsigned short>((*dptr >> 1) & mask);
					++dptr;
					--length;
				}
			}
			return;
		}

		unsigned short const z_u16 = static_cast<unsigned short>(z_min);
#if defined(_M_X64) || defined(_M_IX86)
		__m128i const zero_v = _mm_setzero_si128();
		__m128i const mask_v = _mm_set1_epi16(static_cast<short>(mask));
		__m128i const bias_v = _mm_set1_epi16(static_cast<short>(0x8000u));
		__m128i const zmin_v = _mm_set1_epi16(static_cast<short>(z_u16 ^ 0x8000u));
		while (length >= 8 && (sptr_end - sptr) >= 16) {
			__m128i const s_v = _mm_loadu_si128(reinterpret_cast<__m128i const *>(sptr));
			int const zmask = _mm_movemask_epi8(_mm_cmpeq_epi8(s_v, zero_v));
			if ((zmask & 1) != 0) {
				unsigned char const skip = sptr[1];
				sptr += 2;
				length -= skip;
				dptr += skip;
				zp += skip;
				if (length <= 0) {
					return;
				}
				continue;
			}
			int run;
			if (zmask == 0) {
				run = (length < 16) ? length : 16;
			} else {
				unsigned long first_z = 0;
				_BitScanForward(&first_z, static_cast<unsigned long>(zmask));
				run = (static_cast<int>(first_z) < length) ? static_cast<int>(first_z) : length;
			}
			while (run >= 8) {
				__m128i const z_v = _mm_loadu_si128(reinterpret_cast<__m128i const *>(zp));
				__m128i const cmp = _mm_cmpgt_epi16(_mm_xor_si128(z_v, bias_v), zmin_v);
				__m128i const d_v = _mm_loadu_si128(reinterpret_cast<__m128i const *>(dptr));
				__m128i const dark = _mm_and_si128(_mm_srli_epi16(d_v, 1), mask_v);
				__m128i const out = _mm_or_si128(_mm_and_si128(cmp, dark), _mm_andnot_si128(cmp, d_v));
				_mm_storeu_si128(reinterpret_cast<__m128i *>(dptr), out);
				sptr += 8;
				dptr += 8;
				zp += 8;
				length -= 8;
				run -= 8;
			}
			sptr += run;
			length -= run;
			while (run-- > 0) {
				if (z_u16 < *zp++) {
					*dptr = static_cast<unsigned short>((*dptr >> 1) & mask);
				}
				++dptr;
			}
		}
#endif
		while (length > 0) {
			unsigned char const value = *sptr++;
			if (value == '\0') {
				unsigned char const skip = *sptr++;
				length -= skip;
				dptr += skip;
				zp += skip;
			} else {
				if (z_u16 < *zp++) {
					*dptr = static_cast<unsigned short>((*dptr >> 1) & mask);
				}
				++dptr;
				--length;
			}
		}
		return;
	}

	std::uintptr_t z_cur = z_addr;
	while (length > 0) {
		unsigned char const value = *sptr++;
		if (value == '\0') {
			unsigned char const skip = *sptr++;
			length -= skip;
			dptr += skip;
			z_cur = view.Wrap_Z_Addr(z_cur + static_cast<std::size_t>(skip) * 2u);
		} else {
			if (z_min < static_cast<int>(*reinterpret_cast<unsigned short const *>(z_cur))) {
				*dptr = static_cast<unsigned short>((*dptr >> 1) & mask);
			}
			++dptr;
			--length;
			z_cur = view.Wrap_Z_Addr(z_cur + 2u);
		}
	}
}

template<bool HasTint, bool HasZShape, bool HasRemap>
void Rle_Row_TransXlatAlphaZRead16(
	unsigned short * dptr,
	unsigned char const * sptr,
	signed char const * zs,
	int length,
	int leadskip,
	int z_min,
	std::uintptr_t z_addr,
	std::uintptr_t a_addr,
	RenderViewState const & view,
	unsigned short const * xlat,
	unsigned short const * aLUT,
	unsigned char const * rtable,
	unsigned short tint)
{
	if (!HasZShape && z_min >= 65535) {
		return;
	}
	if (leadskip > 0) {
		int const transcount = Skip_Leading_Pixels(sptr, leadskip);
		dptr += transcount;
		length -= transcount;
		if (length <= 0) {
			return;
		}
		z_addr = view.Wrap_Z_Addr(z_addr + static_cast<std::size_t>(transcount) * 2u);
		a_addr = view.Wrap_A_Addr(a_addr + static_cast<std::size_t>(transcount) * 2u);
	}

	unsigned short last_a = 0x7Fu;
	unsigned short const * lit_tbl = xlat + aLUT[0x7Fu];

	if (static_cast<std::size_t>(length) * 2u <= view.ZEnd - z_addr
		&& static_cast<std::size_t>(length) * 2u <= view.AEnd - a_addr) {
		unsigned short const * zp = reinterpret_cast<unsigned short const *>(z_addr);
		unsigned short const * ap = reinterpret_cast<unsigned short const *>(a_addr);
		while (length > 0) {
			unsigned char const value = *sptr++;
			if (value == '\0') {
				unsigned char const skip = *sptr++;
				length -= skip;
				dptr += skip;
				zp += skip;
				ap += skip;
				if constexpr (HasZShape) {
					zs += skip;
				}
			} else {
				int const eff_z = HasZShape ? (z_min - static_cast<int>(*zs++)) : z_min;
				if (eff_z < static_cast<int>(*zp++)) {
					unsigned short const aval = *ap;
					if (aval != last_a) {
						last_a = aval;
						lit_tbl = xlat + aLUT[aval];
					}
					unsigned char const idx = HasRemap ? rtable[value] : value;
					if constexpr (HasTint) {
						*dptr = static_cast<unsigned short>(lit_tbl[idx] | tint);
					} else {
						*dptr = lit_tbl[idx];
					}
				}
				++dptr;
				++ap;
				--length;
			}
		}
		return;
	}

	std::uintptr_t z_cur = z_addr;
	std::uintptr_t a_cur = a_addr;
	while (length > 0) {
		unsigned char const value = *sptr++;
		if (value == '\0') {
			unsigned char const skip = *sptr++;
			length -= skip;
			dptr += skip;
			z_cur = view.Wrap_Z_Addr(z_cur + static_cast<std::size_t>(skip) * 2u);
			a_cur = view.Wrap_A_Addr(a_cur + static_cast<std::size_t>(skip) * 2u);
			if constexpr (HasZShape) {
				zs += skip;
			}
		} else {
			int const eff_z = HasZShape ? (z_min - static_cast<int>(*zs++)) : z_min;
			if (eff_z < static_cast<int>(*reinterpret_cast<unsigned short const *>(z_cur))) {
				unsigned short const aval = *reinterpret_cast<unsigned short const *>(a_cur);
				if (aval != last_a) {
					last_a = aval;
					lit_tbl = xlat + aLUT[aval];
				}
				unsigned char const idx = HasRemap ? rtable[value] : value;
				if constexpr (HasTint) {
					*dptr = static_cast<unsigned short>(lit_tbl[idx] | tint);
				} else {
					*dptr = lit_tbl[idx];
				}
			}
			++dptr;
			--length;
			z_cur = view.Wrap_Z_Addr(z_cur + 2u);
			a_cur = view.Wrap_A_Addr(a_cur + 2u);
		}
	}
}

void Execute_Rle_Sprite(
	RenderCommand const & parent_cmd,
	RenderViewState const & view,
	MTRenderState const & st,
	int band_y0,
	int band_y1)
{
	RleSpritePayload const & cmd = parent_cmd.RleSprite;
	int const row_begin = std::max(0, band_y0 - cmd.AbsY);
	int const row_end = std::min<int>(cmd.Height, band_y1 - cmd.AbsY);
	if (row_begin >= row_end) {
		return;
	}

	bool const has_zshape = (parent_cmd.CmdFlags & CMD_FLAG_HAS_ZSHAPE) != 0;
	int warp_offset = (parent_cmd.CmdFlags >> CMD_WARP_SHIFT) & CMD_WARP_MASK;
	ZGradStruct const & grad = ZGradients[cmd.ZGrad];

	unsigned char const * sbuffer = cmd.Row0Src;
	int current_z = cmd.Row0Z;
	int z_fraction = cmd.Row0ZFraction;
	char const * zshapelock = has_zshape ? cmd.ZShapeRow0 : kZeroZShape;

	if ((parent_cmd.CmdFlags & CMD_FLAG_RLE_ARENA) != 0) {
		sbuffer = st.ScratchArena.data() + static_cast<std::size_t>(cmd.PoseRowsBase);
		for (int r = 0; r < row_begin; ++r) {
			sbuffer += Rle_Row_Size(sbuffer);
		}
	} else if (cmd.PoseRowsBase != POSE_NONE_U32) {
		sbuffer += st.PoseRowOffsets[static_cast<std::size_t>(cmd.PoseRowsBase) + row_begin];
	} else {
		for (int r = 0; r < row_begin; ++r) {
			sbuffer += Rle_Row_Size(sbuffer);
		}
	}
	warp_offset ^= (row_begin & 1) * 3;
	if (has_zshape) {
		zshapelock += row_begin * cmd.ZShapeStride;
	} else {
		z_fraction += row_begin * grad.StepDenominator;
		current_z += (z_fraction / grad.StepNumerator) * grad.WrapIncrement;
		z_fraction %= grad.StepNumerator;
	}

	unsigned char * dbuffer = view.Target_Row_Bytes(cmd.AbsX, cmd.AbsY + row_begin);
	std::uintptr_t z_addr = view.Z_Addr(cmd.AbsX, cmd.AbsY + row_begin - view.ZBoundsY);
	std::uintptr_t a_addr = view.A_Addr(cmd.AbsX, cmd.AbsY + row_begin - view.ABoundsY);

	RleKernelKind const kernel = static_cast<RleKernelKind>(parent_cmd.KernelKind);
	if (kernel == RleKernelKind::DarkenZRead16 && !has_zshape) {
		auto const * darken = static_cast<RLEBlitTransDarkenZRead<unsigned short> const *>(cmd.BlitterPtr);
		unsigned short const mask = darken->Get_Mask();
		for (int r = row_begin; r < row_end; ++r) {
			Rle_Row_DarkenZRead16_NoZShape(
				reinterpret_cast<unsigned short *>(dbuffer),
				sbuffer,
				cmd.Width,
				cmd.LeftMargin,
				current_z,
				z_addr,
				view,
				mask);
			sbuffer += Rle_Row_Size(sbuffer);
			dbuffer += view.TargetPitch;
			z_addr = view.Wrap_Z_Addr(z_addr + static_cast<unsigned int>(2 * view.ZWidth));
			z_fraction += grad.StepDenominator;
			if (z_fraction >= grad.StepNumerator) {
				current_z += grad.WrapIncrement;
				z_fraction -= grad.StepNumerator;
			}
		}
		return;
	}

	if (kernel == RleKernelKind::TransXlatAlphaZRead16) {
		auto const * xlat_blit = static_cast<RLEBlitTransXlatAlphaZRead<unsigned short> const *>(cmd.BlitterPtr);
		unsigned short const * const xlat = xlat_blit->Get_Translate_Table();
		unsigned short const * const aLUT = xlat_blit->Get_Alpha_Remap()->Get_Table(cmd.Alpha);
		for (int r = row_begin; r < row_end; ++r) {
			unsigned char const * const row_rle = sbuffer + sizeof(unsigned short);
			if (has_zshape) {
				if (cmd.Tint != 0) {
					Rle_Row_TransXlatAlphaZRead16<true, true, false>(
						reinterpret_cast<unsigned short *>(dbuffer), row_rle,
						reinterpret_cast<signed char const *>(zshapelock),
						cmd.Width, cmd.LeftMargin, current_z, z_addr, a_addr, view, xlat, aLUT, nullptr, cmd.Tint);
				} else {
					Rle_Row_TransXlatAlphaZRead16<false, true, false>(
						reinterpret_cast<unsigned short *>(dbuffer), row_rle,
						reinterpret_cast<signed char const *>(zshapelock),
						cmd.Width, cmd.LeftMargin, current_z, z_addr, a_addr, view, xlat, aLUT, nullptr, 0);
				}
				zshapelock += cmd.ZShapeStride;
			} else {
				if (cmd.Tint != 0) {
					Rle_Row_TransXlatAlphaZRead16<true, false, false>(
						reinterpret_cast<unsigned short *>(dbuffer), row_rle, nullptr,
						cmd.Width, cmd.LeftMargin, current_z, z_addr, a_addr, view, xlat, aLUT, nullptr, cmd.Tint);
				} else {
					Rle_Row_TransXlatAlphaZRead16<false, false, false>(
						reinterpret_cast<unsigned short *>(dbuffer), row_rle, nullptr,
						cmd.Width, cmd.LeftMargin, current_z, z_addr, a_addr, view, xlat, aLUT, nullptr, 0);
				}
				z_fraction += grad.StepDenominator;
				if (z_fraction >= grad.StepNumerator) {
					current_z += grad.WrapIncrement;
					z_fraction -= grad.StepNumerator;
				}
			}
			sbuffer += Rle_Row_Size(sbuffer);
			dbuffer += view.TargetPitch;
			z_addr = view.Wrap_Z_Addr(z_addr + static_cast<unsigned int>(2 * view.ZWidth));
			a_addr = view.Wrap_A_Addr(a_addr + static_cast<unsigned int>(2 * view.AWidth));
		}
		return;
	}

	unsigned char const * remap_ptr = (cmd.RemapOffset >= 0)
		? (st.ScratchArena.data() + static_cast<std::size_t>(cmd.RemapOffset))
		: nullptr;

	if (kernel == RleKernelKind::TransZRemapXlatAlphaZRead16) {
		auto const * remap_blit = static_cast<RLEBlitTransZRemapXlatAlphaZRead<unsigned short> const *>(cmd.BlitterPtr);
		unsigned char const * const rtable = (remap_ptr != nullptr)
			? remap_ptr
			: ((remap_blit->Get_Remap_Slot() != nullptr) ? *remap_blit->Get_Remap_Slot() : nullptr);
		if (rtable != nullptr) {
			unsigned short const * const xlat = remap_blit->Get_Translate_Table();
			unsigned short const * const aLUT = remap_blit->Get_Alpha_Remap()->Get_Table(cmd.Alpha);
			for (int r = row_begin; r < row_end; ++r) {
				unsigned char const * const row_rle = sbuffer + sizeof(unsigned short);
				if (has_zshape) {
					Rle_Row_TransXlatAlphaZRead16<false, true, true>(
						reinterpret_cast<unsigned short *>(dbuffer), row_rle,
						reinterpret_cast<signed char const *>(zshapelock),
						cmd.Width, cmd.LeftMargin, current_z, z_addr, a_addr, view, xlat, aLUT, rtable, 0);
					zshapelock += cmd.ZShapeStride;
				} else {
					Rle_Row_TransXlatAlphaZRead16<false, false, true>(
						reinterpret_cast<unsigned short *>(dbuffer), row_rle, nullptr,
						cmd.Width, cmd.LeftMargin, current_z, z_addr, a_addr, view, xlat, aLUT, rtable, 0);
					z_fraction += grad.StepDenominator;
					if (z_fraction >= grad.StepNumerator) {
						current_z += grad.WrapIncrement;
						z_fraction -= grad.StepNumerator;
					}
				}
				sbuffer += Rle_Row_Size(sbuffer);
				dbuffer += view.TargetPitch;
				z_addr = view.Wrap_Z_Addr(z_addr + static_cast<unsigned int>(2 * view.ZWidth));
				a_addr = view.Wrap_A_Addr(a_addr + static_cast<unsigned int>(2 * view.AWidth));
			}
			return;
		}
	}

	WorkerRemapScope remap_scope(remap_ptr);
	for (int r = row_begin; r < row_end; ++r) {
		void const * row_rle = sbuffer + sizeof(unsigned short);
		if (cmd.Tint != 0) {
			cmd.BlitterPtr->Blit_Copy_Tinted(
				dbuffer,
				row_rle,
				cmd.Width,
				cmd.LeftMargin,
				current_z,
				reinterpret_cast<void *>(z_addr),
				reinterpret_cast<void *>(a_addr),
				cmd.Alpha,
				warp_offset,
				const_cast<char *>(zshapelock),
				cmd.Tint);
		} else {
			cmd.BlitterPtr->Blit(
				dbuffer,
				row_rle,
				cmd.Width,
				cmd.LeftMargin,
				current_z,
				reinterpret_cast<void *>(z_addr),
				reinterpret_cast<void *>(a_addr),
				cmd.Alpha,
				warp_offset,
				const_cast<char *>(zshapelock));
		}

		warp_offset ^= 3;
		sbuffer += Rle_Row_Size(sbuffer);
		dbuffer += view.TargetPitch;
		z_addr = view.Wrap_Z_Addr(z_addr + static_cast<unsigned int>(2 * view.ZWidth));
		if (has_zshape) {
			zshapelock += cmd.ZShapeStride;
		} else {
			z_fraction += grad.StepDenominator;
			if (z_fraction >= grad.StepNumerator) {
				current_z += grad.WrapIncrement;
				z_fraction -= grad.StepNumerator;
			}
		}
		a_addr = view.Wrap_A_Addr(a_addr + static_cast<unsigned int>(2 * view.AWidth));
	}
}

void Execute_Bit_Sprite(
	RenderCommand const & parent_cmd,
	RenderViewState const & view,
	std::vector<std::uint8_t> const & arena,
	int band_y0,
	int band_y1)
{
	BitSpritePayload const & cmd = parent_cmd.BitSprite;
	int const row_begin = std::max(0, band_y0 - cmd.AbsY);
	int const row_end = std::min<int>(cmd.Height, band_y1 - cmd.AbsY);
	if (row_begin >= row_end) {
		return;
	}

	ZGradStruct const & grad = ZGradients[cmd.ZGrad];
	unsigned char const * sbuffer = (cmd.ArenaOffset >= 0)
		? (arena.data() + static_cast<std::size_t>(cmd.ArenaOffset))
		: cmd.SrcRow0;

	int current_z = cmd.Row0Z;
	int z_fraction = cmd.Row0ZFraction;
	int warp_offset = cmd.Row0Warp;

	sbuffer += static_cast<std::ptrdiff_t>(row_begin) * cmd.SrcStride;
	warp_offset ^= (row_begin & 1) * 3;
	z_fraction += row_begin * grad.StepDenominator;
	current_z += (z_fraction / grad.StepNumerator) * grad.WrapIncrement;
	z_fraction %= grad.StepNumerator;

	unsigned char * dbuffer = view.Target_Row_Bytes(cmd.AbsX, cmd.AbsY + row_begin);
	std::uintptr_t z_addr = view.Z_Addr(cmd.AbsX, cmd.AbsY + row_begin - view.ZBoundsY);
	std::uintptr_t a_addr = view.A_Addr(cmd.AbsX, cmd.AbsY + row_begin - view.ABoundsY);

	if (static_cast<BlitKernelKind>(parent_cmd.KernelKind) == BlitKernelKind::TransXlatAlphaZRead16) {
		auto const * xlat_blit = static_cast<BlitTransXlatAlphaZRead<unsigned short> const *>(cmd.BlitterPtr);
		unsigned short const * const xlat = xlat_blit->Get_Translate_Table();
		unsigned short const * const aLUT = xlat_blit->Get_Alpha_Remap()->Get_Table(cmd.Alpha);
		for (int r = row_begin; r < row_end; ++r) {
			if (cmd.Tint != 0) {
				Blit_Row_TransXlatAlphaZRead16<true>(
					reinterpret_cast<unsigned short *>(dbuffer),
					sbuffer,
					cmd.Width,
					current_z,
					z_addr,
					a_addr,
					view,
					xlat,
					aLUT,
					cmd.Tint);
			} else {
				Blit_Row_TransXlatAlphaZRead16<false>(
					reinterpret_cast<unsigned short *>(dbuffer),
					sbuffer,
					cmd.Width,
					current_z,
					z_addr,
					a_addr,
					view,
					xlat,
					aLUT,
					0);
			}
			sbuffer += cmd.SrcStride;
			dbuffer += view.TargetPitch;
			z_addr = view.Wrap_Z_Addr(z_addr + static_cast<unsigned int>(2 * view.ZWidth));
			z_fraction += grad.StepDenominator;
			if (z_fraction >= grad.StepNumerator) {
				current_z += grad.WrapIncrement;
				z_fraction -= grad.StepNumerator;
			}
			a_addr = view.Wrap_A_Addr(a_addr + static_cast<unsigned int>(2 * view.AWidth));
		}
		return;
	}

	unsigned char const * remap_ptr = (cmd.RemapOffset >= 0)
		? (arena.data() + static_cast<std::size_t>(cmd.RemapOffset))
		: nullptr;
	WorkerRemapScope remap_scope(remap_ptr);

	for (int r = row_begin; r < row_end; ++r) {
		if (cmd.Tint != 0) {
			cmd.BlitterPtr->Blit_Copy_Tinted(
				dbuffer,
				sbuffer,
				cmd.Width,
				current_z,
				reinterpret_cast<void *>(z_addr),
				reinterpret_cast<void *>(a_addr),
				cmd.Alpha,
				warp_offset,
				cmd.Tint);
		} else {
			cmd.BlitterPtr->BlitForward(
				dbuffer,
				sbuffer,
				cmd.Width,
				current_z,
				reinterpret_cast<void *>(z_addr),
				reinterpret_cast<void *>(a_addr),
				cmd.Alpha,
				warp_offset);
		}

		warp_offset ^= 3;
		sbuffer += cmd.SrcStride;
		dbuffer += view.TargetPitch;
		z_addr = view.Wrap_Z_Addr(z_addr + static_cast<unsigned int>(2 * view.ZWidth));
		z_fraction += grad.StepDenominator;
		if (z_fraction >= grad.StepNumerator) {
			current_z += grad.WrapIncrement;
			z_fraction -= grad.StepNumerator;
		}
		a_addr = view.Wrap_A_Addr(a_addr + static_cast<unsigned int>(2 * view.AWidth));
	}
}

void Execute_Voxel_Composite(
	RenderCommand const & parent_cmd,
	RenderViewState const & view,
	MTRenderState const & st,
	int band_y0,
	int band_y1)
{
	VoxelCompositePayload const & cmd = parent_cmd.VoxelComposite;
	int const row_begin = std::max(0, band_y0 - cmd.AbsY);
	int const row_end = std::min<int>(cmd.Height, band_y1 - cmd.AbsY);
	int const width = cmd.Width;
	if (row_begin >= row_end || width <= 0 || width > 256) {
		return;
	}

	ZGradStruct const & grad = ZGradients[cmd.ZGrad];
	int current_z = cmd.Row0Z;
	int z_fraction = cmd.Row0ZFraction;
	int warp_offset = cmd.Row0Warp;

	warp_offset ^= (row_begin & 1) * 3;
	z_fraction += row_begin * grad.StepDenominator;
	current_z += (z_fraction / grad.StepNumerator) * grad.WrapIncrement;
	z_fraction %= grad.StepNumerator;

	unsigned char * dbuffer = view.Target_Row_Bytes(cmd.AbsX, cmd.AbsY + row_begin);
	std::uintptr_t z_addr = view.Z_Addr(cmd.AbsX, cmd.AbsY + row_begin - view.ZBoundsY);
	std::uintptr_t a_addr = view.A_Addr(cmd.AbsX, cmd.AbsY + row_begin - view.ABoundsY);

	bool const fast_kernel = (static_cast<BlitKernelKind>(parent_cmd.KernelKind) == BlitKernelKind::TransXlatAlphaZRead16);
	unsigned short const * xlat = nullptr;
	unsigned short const * aLUT = nullptr;
	if (fast_kernel) {
		auto const * xlat_blit = static_cast<BlitTransXlatAlphaZRead<unsigned short> const *>(cmd.BlitterPtr);
		xlat = xlat_blit->Get_Translate_Table();
		aLUT = xlat_blit->Get_Alpha_Remap()->Get_Table(cmd.Alpha);
	}

	std::uint8_t const * const span_data = st.PoseSpanData.data();
	PoseSpanRow const * const span_rows = st.PoseSpanRows.data();
	PoseEntry const * const poses = st.PoseEntries.data();
	int const part_count = cmd.PartCount;
	int const src_x = cmd.SrcX;

	if (part_count == 1 && fast_kernel) {
		VoxelCompositePart const & part = cmd.Parts[0];
		PoseEntry const & pose = poses[part.PoseIndex];
		int const x_offset = part.CompX - src_x;
		for (int r = row_begin; r < row_end; ++r) {
			int const part_y = cmd.SrcY + r - part.CompY;
			if (static_cast<unsigned>(part_y) < pose.Height) {
				PoseSpanRow const & srow = span_rows[pose.SpanRowsBase + part_y];
				for (std::uint32_t pos = srow.DataBegin; pos < srow.DataEnd; ) {
					int const left = x_offset + span_data[pos];
					if (left >= width) break;
					int const slen = span_data[pos + 1];
					auto const * spx = span_data + pos + 2;
					pos += 2u + static_cast<unsigned>(slen);
					int const dst_x0 = std::max(0, left);
					int const dst_x1 = std::min(width, left + slen);
					if (dst_x1 <= dst_x0) continue;
					int const skip_left = dst_x0 - left;
					int const len = dst_x1 - dst_x0;
					auto * dst = reinterpret_cast<unsigned short *>(dbuffer) + dst_x0;
					auto const row_z = view.Wrap_Z_Addr(z_addr + 2u * dst_x0);
					auto const row_a = view.Wrap_A_Addr(a_addr + 2u * dst_x0);
					if (pose.HasTranslatedZero) {
						Blit_Row_TransXlatAlphaZRead16<true>(dst, spx + skip_left, len,
							current_z, row_z, row_a, view, xlat, aLUT, cmd.Tint);
					} else if (cmd.Tint != 0) {
						Blit_Opaque_Span_TransXlatAlphaZRead16<true>(dst, spx + skip_left, len,
							current_z, row_z, row_a, view, xlat, aLUT, cmd.Tint);
					} else {
						Blit_Opaque_Span_TransXlatAlphaZRead16<false>(dst, spx + skip_left, len,
							current_z, row_z, row_a, view, xlat, aLUT, 0);
					}
				}
			}
			dbuffer += view.TargetPitch;
			z_addr = view.Wrap_Z_Addr(z_addr + static_cast<unsigned int>(2 * view.ZWidth));
			a_addr = view.Wrap_A_Addr(a_addr + static_cast<unsigned int>(2 * view.AWidth));
			z_fraction += grad.StepDenominator;
			if (z_fraction >= grad.StepNumerator) {
				current_z += grad.WrapIncrement;
				z_fraction -= grad.StepNumerator;
			}
		}
		return;
	}

	std::uint8_t row_buf[256];
	std::memset(row_buf, 0, static_cast<std::size_t>(width));

	for (int r = row_begin; r < row_end; ++r) {
		int const comp_y = cmd.SrcY + r;
		int active_lo = width;
		int active_hi = 0;

		for (int p = 0; p < part_count; ++p) {
			VoxelCompositePart const & part = cmd.Parts[p];
			PoseEntry const & pose = poses[part.PoseIndex];
			int const part_y = comp_y - part.CompY;
			if (static_cast<unsigned int>(part_y) >= static_cast<unsigned int>(pose.Height)) {
				continue;
			}
			PoseSpanRow const & srow = span_rows[pose.SpanRowsBase + static_cast<std::uint32_t>(part_y)];
			std::uint8_t const * ptr = span_data + srow.DataBegin;
			std::uint8_t const * const end = span_data + srow.DataEnd;
			while (ptr < end) {
				int const sx = ptr[0];
				int const slen = ptr[1];
				std::uint8_t const * const spx = ptr + 2;
				ptr = spx + slen;

				int dst_x0 = part.CompX + sx - src_x;
				if (dst_x0 >= width) {
					break;
				}
				int dst_x1 = dst_x0 + slen;
				if (dst_x1 <= 0) {
					continue;
				}
				int skip_left = 0;
				if (dst_x0 < 0) {
					skip_left = -dst_x0;
					dst_x0 = 0;
				}
				if (dst_x1 > width) {
					dst_x1 = width;
				}
				int const copy_len = dst_x1 - dst_x0;
				std::memcpy(row_buf + dst_x0, spx + skip_left, static_cast<std::size_t>(copy_len));
				if (dst_x0 < active_lo) {
					active_lo = dst_x0;
				}
				if (dst_x1 > active_hi) {
					active_hi = dst_x1;
				}
			}
		}

		if (active_lo < active_hi) {
			int const active_len = active_hi - active_lo;
			std::uintptr_t const row_z_sub = view.Wrap_Z_Addr(z_addr + static_cast<std::size_t>(active_lo) * 2u);
			std::uintptr_t const row_a_sub = view.Wrap_A_Addr(a_addr + static_cast<std::size_t>(active_lo) * 2u);
			if (fast_kernel) {
				unsigned short * const dst_sub = reinterpret_cast<unsigned short *>(dbuffer) + active_lo;
				if (cmd.Tint != 0) {
					Blit_Row_TransXlatAlphaZRead16<true>(
						dst_sub, row_buf + active_lo, active_len, current_z, row_z_sub, row_a_sub, view, xlat, aLUT, cmd.Tint);
				} else {
					Blit_Row_TransXlatAlphaZRead16<false>(
						dst_sub, row_buf + active_lo, active_len, current_z, row_z_sub, row_a_sub, view, xlat, aLUT, 0);
				}
			} else {
				unsigned char * const dst_sub = dbuffer + active_lo * view.TargetBpp;
				if (cmd.Tint != 0) {
					cmd.BlitterPtr->Blit_Copy_Tinted(
						dst_sub,
						row_buf + active_lo,
						active_len,
						current_z,
						reinterpret_cast<void *>(row_z_sub),
						reinterpret_cast<void *>(row_a_sub),
						cmd.Alpha,
						warp_offset,
						cmd.Tint);
				} else {
					cmd.BlitterPtr->BlitForward(
						dst_sub,
						row_buf + active_lo,
						active_len,
						current_z,
						reinterpret_cast<void *>(row_z_sub),
						reinterpret_cast<void *>(row_a_sub),
						cmd.Alpha,
						warp_offset);
				}
			}
			std::memset(row_buf + active_lo, 0, static_cast<std::size_t>(active_len));
		}

		warp_offset ^= 3;
		dbuffer += view.TargetPitch;
		z_addr = view.Wrap_Z_Addr(z_addr + static_cast<unsigned int>(2 * view.ZWidth));
		z_fraction += grad.StepDenominator;
		if (z_fraction >= grad.StepNumerator) {
			current_z += grad.WrapIncrement;
			z_fraction -= grad.StepNumerator;
		}
		a_addr = view.Wrap_A_Addr(a_addr + static_cast<unsigned int>(2 * view.AWidth));
	}
}

void Execute_Depth_Alpha_Pixel(DepthAlphaPixelPayload const & cmd, RenderViewState const & view, int band_y0, int band_y1)
{
	if (cmd.Y < band_y0 || cmd.Y >= band_y1) {
		return;
	}
	int const alpha = *reinterpret_cast<unsigned short const *>(view.A_Addr(cmd.X, cmd.Y - view.ABoundsY));
	if (alpha == 0) {
		return;
	}
	int const depth = *reinterpret_cast<unsigned short const *>(view.Z_Addr(cmd.X, cmd.Y - view.ZBoundsY));
	if (cmd.ZDepth < depth) {
		int red = cmd.Red;
		int green = cmd.Green;
		int blue = cmd.Blue;
		if (alpha < 127) {
			red = (red * alpha) >> 7;
			green = (green * alpha) >> 7;
			blue = (blue * alpha) >> 7;
		}
		*view.Target_Row_16(cmd.X, cmd.Y) = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(red, green, blue));
	}
}

void Execute_Depth_Shaded_Line(DepthShadedLinePayload const & cmd, RenderViewState const & view, int band_y0, int band_y1)
{
	int const red_right = DSurface::RedRight;
	int const red_left = DSurface::RedLeft;
	int const green_right = DSurface::GreenRight;
	int const green_left = DSurface::GreenLeft;
	int const blue_right = DSurface::BlueRight;
	int const blue_left = DSurface::BlueLeft;

	RGBClass const rgb(
		static_cast<unsigned char>((cmd.Color >> red_right) << red_left),
		static_cast<unsigned char>((cmd.Color >> green_right) << green_left),
		static_cast<unsigned char>((cmd.Color >> blue_right) << blue_left));
	int const red = rgb.Get_Red();
	int const green = rgb.Get_Green();
	int const blue = rgb.Get_Blue();

	int const dx = cmd.EndX - cmd.StartX;
	int const dy = cmd.EndY - cmd.StartY;
	int const dz = cmd.ZEnd - cmd.ZStart;
	int const ystep = (dy < 0) ? -1 : 1;
	int const zwrap = (dy < 0) ? 1 : -1;
	int const zstep = (dz < 0) ? -1 : 1;
	int const abs_dy = std::abs(dy);
	int const abs_dz = std::abs(dz);
	int const dx2 = 2 * dx;
	int const dy2 = 2 * abs_dy;
	int const dz2 = 2 * abs_dz;

	auto plot_if_in_band = [&](int x, int y, unsigned short z) {
		if (y < band_y0 || y >= band_y1 || x < view.ClipX0 || x >= view.ClipX1) {
			return;
		}
		int const v = *reinterpret_cast<unsigned short const *>(view.A_Addr(x, y - view.ABoundsY));
		unsigned short * zptr = reinterpret_cast<unsigned short *>(view.Z_Addr(x, y - view.ZBoundsY));
		if (z < *zptr && v != 0) {
			unsigned short * dst = view.Target_Row_16(x, y);
			if (v != 127) {
				*dst = static_cast<unsigned short>(
					((((red * v) >> 7 >> red_left) << red_right)
						| (((green * v) >> 7 >> green_left) << green_right)
						| (((blue * v) >> 7 >> blue_left) << blue_right)));
			} else {
				*dst = cmd.Color;
			}
			if (cmd.WriteDepth) {
				*zptr = z;
			}
		}
	};

	unsigned short z = cmd.InitialZ;
	int cur_x = cmd.StartX;
	int cur_y = cmd.StartY;

	if (abs_dz > dx && abs_dz > abs_dy) {
		int xdelta = dy2 - abs_dz;
		int ydelta = dx2 - abs_dz;
		for (int i = abs_dz; i != 0; --i) {
			plot_if_in_band(cur_x, cur_y, z);
			if (xdelta > 0) {
				cur_y += ystep;
				xdelta -= dz2;
				z = static_cast<unsigned short>(z + zwrap);
			}
			if (ydelta > 0) {
				++cur_x;
				ydelta -= dz2;
			}
			z = static_cast<unsigned short>(z + zstep);
			ydelta += dx2;
			xdelta += dy2;
		}
	} else if (dx > abs_dy) {
		int ydelta = dy2 - dx;
		int zdelta = dz2 - dx;
		for (int i = 0; i < dx; ++i) {
			plot_if_in_band(cmd.StartX + i, cur_y, z);
			if (ydelta > 0) {
				cur_y += ystep;
				ydelta -= 2 * dx;
				z = static_cast<unsigned short>(z + zwrap);
			}
			if (zdelta > 0) {
				z = static_cast<unsigned short>(z + zstep);
				zdelta -= 2 * dx;
			}
			ydelta += dy2;
			zdelta += dz2;
		}
	} else {
		int xdelta = dx2 - abs_dy;
		int zdelta = 2 * abs_dz - abs_dy;
		if (abs_dy > 0) {
			int i = abs_dy;
			do {
				plot_if_in_band(cur_x, cur_y, z);
				if (xdelta > 0) {
					++cur_x;
					xdelta -= dy2;
				}
				if (zdelta > 0) {
					z = static_cast<unsigned short>(z + zstep);
					zdelta -= dy2;
				}
				xdelta += dx2;
				zdelta += dz2;
				cur_y += ystep;
				z = static_cast<unsigned short>(z + zwrap);
				--i;
			} while (i != 0);
		}
	}
}

void Execute_Fill_Rect(FillRectPayload const & cmd, RenderViewState const & view, int band_y0, int band_y1)
{
	int const y_begin = std::max(cmd.Y, band_y0);
	int const y_end = std::min(cmd.Y + cmd.Height, band_y1);
	for (int y = y_begin; y < y_end; ++y) {
		unsigned short * row = view.Target_Row_16(cmd.X, y);
		for (int x = 0; x < cmd.Width; ++x) {
			row[x] = cmd.Color;
		}
	}
}

void Execute_Dashed_Line(DashedLinePayload const & cmd, RenderViewState const & view, int band_y0, int band_y1)
{
	int offset = cmd.Offset;
	int const step = cmd.InitialOffset;

	auto wrap_offset = [&]() {
		if (offset < 0) {
			offset += 16;
		}
		if (offset >= 16) {
			offset -= 16;
		}
	};

	if (cmd.StartY == cmd.EndY) {
		if (cmd.StartY < band_y0 || cmd.StartY >= band_y1) {
			return;
		}
		unsigned short * row = view.Target_Row_16(0, cmd.StartY);
		for (int i = 0; i <= cmd.EndX - cmd.StartX; ++i, offset += step) {
			wrap_offset();
			int const px = cmd.StartX + i;
			if ((cmd.PatternMask & (1u << offset)) != 0 && px >= view.ClipX0 && px < view.ClipX1) {
				row[px] = cmd.Color;
			}
		}
		return;
	}

	if (cmd.StartX == cmd.EndX) {
		if (cmd.StartX < view.ClipX0 || cmd.StartX >= view.ClipX1) {
			return;
		}
		int const ystep = (cmd.StartY > cmd.EndY) ? -1 : 1;
		int const dy = std::abs(cmd.EndY - cmd.StartY);
		int cur_y = cmd.StartY;
		for (int i = 0; i <= dy; ++i, offset += step) {
			wrap_offset();
			if ((cmd.PatternMask & (1u << offset)) != 0 && cur_y >= band_y0 && cur_y < band_y1) {
				*view.Target_Row_16(cmd.StartX, cur_y) = cmd.Color;
			}
			cur_y += ystep;
		}
		return;
	}

	int const dx = cmd.EndX - cmd.StartX;
	int const raw_dy = cmd.EndY - cmd.StartY;
	int const ystep = (raw_dy < 0) ? -1 : 1;
	int const dy = std::abs(raw_dy);
	int const dx2 = 2 * dx;
	int const dy2 = 2 * dy;
	int cur_y = cmd.StartY;

	if (dx > dy) {
		int delta = dy2 - dx;
		for (int i = 0; i < dx; ++i, offset += step) {
			wrap_offset();
			int const px = cmd.StartX + i;
			if ((cmd.PatternMask & (1u << offset)) != 0 && cur_y >= band_y0 && cur_y < band_y1
				&& px >= view.ClipX0 && px < view.ClipX1) {
				*view.Target_Row_16(px, cur_y) = cmd.Color;
			}
			if (delta > 0) {
				cur_y += ystep;
				delta -= dx2;
			}
			delta += dy2;
		}
	} else {
		int delta = dx2 - dy;
		int k = 0;
		for (int i = 0; i < dy; ++i, offset += step) {
			wrap_offset();
			int const px = cmd.StartX + k;
			if ((cmd.PatternMask & (1u << offset)) != 0 && cur_y >= band_y0 && cur_y < band_y1
				&& px >= view.ClipX0 && px < view.ClipX1) {
				*view.Target_Row_16(px, cur_y) = cmd.Color;
			}
			if (delta > 0) {
				++k;
				delta -= dy2;
			}
			delta += dx2;
			cur_y += ystep;
		}
	}
}

void Execute_Ellipse(EllipsePayload const & cmd, RenderViewState const & view, int band_y0, int band_y1)
{
	Rect const clip(cmd.ClipX, cmd.ClipY, cmd.ClipW, cmd.ClipH);
	Point2D const center(cmd.CenterX, cmd.CenterY);

	auto plot = [&](int x, int y) {
		if (y >= band_y0 && y < band_y1 && clip.Is_Point_Within(Point2D(x, y))) {
			*view.Target_Row_16(x, y) = cmd.Color;
		}
	};

	plot(center.X, center.Y + cmd.RadY);
	plot(center.X, center.Y - cmd.RadY);

	int const radx_sq = cmd.RadX * cmd.RadX;
	int const rady_sq = cmd.RadY * cmd.RadY;
	int product = cmd.RadY * radx_sq;
	int px = 0;
	int py = cmd.RadY;
	int xterm = 0;
	int yterm = 2 * product;
	int decision = radx_sq / 4 - product;

	for (;;) {
		decision += rady_sq + xterm;
		if (decision >= 0) {
			yterm -= 2 * radx_sq;
			decision -= yterm;
			--py;
		}
		xterm += 2 * rady_sq;
		++px;
		if (xterm >= yterm) {
			break;
		}
		plot(center.X + px, center.Y + py);
		plot(center.X - px, center.Y - py);
		plot(center.X + px, center.Y - py);
		plot(center.X - px, center.Y + py);
	}

	plot(center.X + cmd.RadX, center.Y);
	plot(center.X - cmd.RadX, center.Y);

	product = cmd.RadX * rady_sq;
	px = cmd.RadX;
	py = 0;
	xterm = 2 * product;
	yterm = 0;
	decision = rady_sq / 4 - product;

	for (;;) {
		decision += radx_sq + yterm;
		if (decision >= 0) {
			xterm -= 2 * rady_sq;
			decision -= xterm;
			--px;
		}
		yterm += 2 * radx_sq;
		++py;
		if (yterm > xterm) {
			break;
		}
		plot(center.X + px, center.Y + py);
		plot(center.X - px, center.Y - py);
		plot(center.X + px, center.Y - py);
		plot(center.X - px, center.Y + py);
	}
}

void Execute_Wave_Laser(
	WaveLaserPayload const & cmd,
	RenderViewState const & view,
	std::vector<std::uint8_t> const & arena,
	int band_y0,
	int band_y1)
{
	int const top = cmd.ZUnwrapped ? cmd.ClipY : (cmd.ClipY + 2);
	int const bottom = cmd.ZUnwrapped ? (cmd.ClipY + cmd.ClipH) : (cmd.ClipY + cmd.ClipH - 2);
	int const left = cmd.ZUnwrapped ? cmd.ClipX : (cmd.ClipX + 2);
	int const right = cmd.ZUnwrapped ? (cmd.ClipX + cmd.ClipW) : (cmd.ClipX + cmd.ClipW - 2);

	int const y_begin = std::max(std::max(cmd.StartY, top), band_y0);
	int const y_end = std::min(std::min(cmd.EndY, bottom), band_y1 - 1);
	if (y_begin > y_end) {
		return;
	}

	std::uint8_t const * span_bytes = arena.data() + static_cast<std::size_t>(cmd.ArenaOffset);
	for (int y = y_begin; y <= y_end; ++y) {
		Point2D span;
		std::memcpy(&span, span_bytes + static_cast<std::size_t>(y - cmd.StartY) * sizeof(Point2D), sizeof(Point2D));
		int const xstart = std::max(span.X + cmd.XOff, left);
		int const xstop = std::min(span.Y + cmd.XOff, right);
		if (xstart > xstop) {
			continue;
		}
		unsigned short const depth = static_cast<unsigned short>(cmd.Row0Depth - static_cast<unsigned short>(y - cmd.StartY));
		unsigned short * scrptr = view.Target_Row_16(xstart, y);
		for (int x = xstart; x <= xstop; ++x, ++scrptr) {
			unsigned short const zval = *reinterpret_cast<unsigned short const *>(view.Z_Addr(x, y - cmd.TacticalY));
			if (zval > depth) {
				RGBClass const rgb = DSurface::Deconstruct_Hicolor_Pixel(*scrptr);
				int const red = rgb.Get_Red() + ((cmd.LaserEC * 64) >> 8);
				int const green = rgb.Get_Green();
				int const blue = rgb.Get_Blue() + ((cmd.LaserEC * 96) >> 8);
				*scrptr = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(
					std::min(255, red), std::min(255, green), std::min(255, blue)));
			}
		}
	}
}

void Execute_Wave_Distort(
	WaveDistortPayload const & cmd,
	RenderViewState const & view,
	std::vector<std::uint8_t> const & arena,
	int band_y0,
	int band_y1)
{
	if (view.TargetWidth <= 0 || view.TargetHeight <= 0 || cmd.ClipW <= 0 || cmd.ClipH <= 0) {
		return;
	}
	int const sample_x_lo = std::max(0, static_cast<int>(cmd.SampleX0));
	int const sample_x_hi = std::min(view.TargetWidth - 1, static_cast<int>(cmd.SampleX1));
	int const sample_y_lo = std::max(0, static_cast<int>(cmd.SampleY0));
	int const sample_y_hi = std::min(view.TargetHeight - 1, static_cast<int>(cmd.SampleY1));
	if (sample_x_lo > sample_x_hi || sample_y_lo > sample_y_hi) {
		return;
	}

	int const top = std::max<int>(sample_y_lo, cmd.PreInset ? cmd.ClipY : (cmd.ZUnwrapped ? (cmd.ClipY + 3) : (cmd.ClipY + 2)));
	int const bottom = std::min<int>(sample_y_hi, cmd.PreInset ? (cmd.ClipY + cmd.ClipH - 1) : (cmd.ZUnwrapped ? (cmd.ClipY + cmd.ClipH - 3) : (cmd.ClipY + cmd.ClipH - 2)));
	int const left = std::max<int>(sample_x_lo, cmd.PreInset ? cmd.ClipX : (cmd.ZUnwrapped ? (cmd.ClipX + 3) : (cmd.ClipX + 2)));
	int const right = std::min<int>(sample_x_hi, cmd.PreInset ? (cmd.ClipX + cmd.ClipW - 1) : (cmd.ZUnwrapped ? (cmd.ClipX + cmd.ClipW - 3) : (cmd.ClipX + cmd.ClipW - 2)));

	int const y_lo = std::max<int>(std::max<int>(cmd.StartY, top), band_y0);
	int const y_hi = std::min<int>(std::min<int>(cmd.EndY, bottom), band_y1 - 1);
	if (y_lo > y_hi || left > right) {
		return;
	}

	int step_dx = 0;
	int step_dy = 0;
	switch (cmd.Direction) {
	case FACING_N:  step_dx =  0; step_dy = -1; break;
	case FACING_NE: step_dx =  1; step_dy = -1; break;
	case FACING_E:  step_dx =  1; step_dy =  0; break;
	case FACING_SE: step_dx =  1; step_dy =  1; break;
	case FACING_S:  step_dx =  0; step_dy =  1; break;
	case FACING_SW: step_dx = -1; step_dy =  1; break;
	case FACING_W:  step_dx = -1; step_dy =  0; break;
	case FACING_NW: step_dx = -1; step_dy = -1; break;
	default:        step_dx =  0; step_dy =  0; break;
	}
	static constexpr int intensity_steps[13] = {
		0, 0,
		1, 1, 1, 1, 1,
		2, 2, 2,
		3, 3, 3
	};

	auto apply_pixel = [&](int x, int y, int ypos, unsigned short * dest) {
		int const radius = RadiusTable[ypos][std::abs(x - cmd.WaveStartMiddleX - cmd.XOff)];
		if (cmd.IsMagnetic) {
			int const amplitude = std::clamp(std::abs(SineTable2[cmd.WaveEC + radius]), 0, 9);
			int const step = intensity_steps[amplitude];
			int const sx = std::clamp(x + step * step_dx, sample_x_lo, sample_x_hi);
			int const sy = std::clamp(y + step * step_dy, sample_y_lo, sample_y_hi);
			unsigned short const color = *view.Target_Row_16(sx, sy);
			int const mult = IntensityTable[amplitude];
			RGBClass const rgb = DSurface::Deconstruct_Hicolor_Pixel(color);
			int red = rgb.Get_Red();
			int const green = rgb.Get_Green();
			int blue = rgb.Get_Blue();
			red += (red * (mult / 2)) >> 8;
			blue += (blue * mult * 4) >> 8;
			*dest = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(
				std::min(255, red), green, std::min(255, blue)));
		} else {
			int const amplitude = std::clamp(std::abs(SineTable[cmd.WaveEC + radius]), 0, 12);
			int const step = intensity_steps[amplitude];
			int const sx = std::clamp(x + step * step_dx, sample_x_lo, sample_x_hi);
			int const sy = std::clamp(y + step * step_dy, sample_y_lo, sample_y_hi);
			unsigned short const color = *view.Target_Row_16(sx, sy);
			int const mult = IntensityTable[amplitude];
			RGBClass const rgb = DSurface::Deconstruct_Hicolor_Pixel(color);
			int const red = rgb.Get_Red();
			int green = rgb.Get_Green();
			int blue = rgb.Get_Blue();
			green += (green * mult) >> 8;
			blue += (blue * mult) >> 8;
			*dest = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(
				red, std::min(255, green), std::min(255, blue)));
		}
	};

	std::uint8_t const * span_bytes = arena.data() + static_cast<std::size_t>(cmd.ArenaOffset);
	bool const top_down = (cmd.Direction > FACING_NE && cmd.Direction < FACING_W);

	if (top_down) {
		for (int y = y_lo; y <= y_hi; ++y) {
			Point2D span;
			std::memcpy(&span, span_bytes + static_cast<std::size_t>(y - cmd.StartY) * sizeof(Point2D), sizeof(Point2D));
			int const xleft = std::max(span.X + cmd.XOff, left);
			int const xstop = std::min(span.Y + cmd.XOff, right);
			if (xleft > xstop) {
				continue;
			}
			unsigned short const zval = static_cast<unsigned short>(cmd.StartZVal - static_cast<unsigned short>(y - cmd.StartY));
			int const ypos = std::abs(y - cmd.YOff - cmd.WaveStartMiddleY);
			unsigned short * dest = view.Target_Row_16(xleft, y);
			for (int x = xleft; x <= xstop; ++x, ++dest) {
				if (*reinterpret_cast<unsigned short const *>(view.Z_Addr(x, y - cmd.TacticalY)) > zval) {
					apply_pixel(x, y, ypos, dest);
				}
			}
		}
	} else {
		for (int y = y_hi; y >= y_lo; --y) {
			Point2D span;
			std::memcpy(&span, span_bytes + static_cast<std::size_t>(y - cmd.StartY) * sizeof(Point2D), sizeof(Point2D));
			int const xleft = std::max(span.X + cmd.XOff, left);
			int const xstop = std::min(span.Y + cmd.XOff, right);
			if (xleft > xstop) {
				continue;
			}
			unsigned short const zval = static_cast<unsigned short>(cmd.StartZVal + static_cast<unsigned short>(cmd.EndY - y));
			int const ypos = std::abs(y - cmd.YOff - cmd.WaveStartMiddleY);
			unsigned short * dest = view.Target_Row_16(xstop, y);
			for (int x = xstop; x >= xleft; --x, --dest) {
				if (*reinterpret_cast<unsigned short const *>(view.Z_Addr(x, y - cmd.TacticalY)) > zval) {
					apply_pixel(x, y, ypos, dest);
				}
			}
		}
	}
}

void Execute_Spot_Light(SpotLightPayload const & cmd, RenderViewState const & view, int band_y0, int band_y1)
{
	int const row_begin = std::max(0, band_y0 - cmd.AbsY);
	int const row_end = std::min<int>(cmd.Height, band_y1 - cmd.AbsY);
	if (row_begin >= row_end) {
		return;
	}

	unsigned char const * sptr = cmd.SrcBase + static_cast<std::ptrdiff_t>(cmd.SrcY + row_begin) * cmd.SrcStride + cmd.SrcX;
	unsigned short * dptr = view.Target_Row_16(cmd.AbsX, cmd.AbsY + row_begin);
	int const rows = row_end - row_begin;
	if (cmd.DisableFlags == 0 && static_cast<unsigned>(cmd.ColorMode) <= static_cast<unsigned>(COLORMODE_655)) {
		auto * src = const_cast<unsigned char *>(sptr);
		switch (cmd.ColorMode) {
		case COLORMODE_555:
			RA2_Brighten_Color_555(src, dptr, cmd.SrcStride, view.TargetPitch, cmd.Width, rows);
			return;
		case COLORMODE_556:
			RA2_Brighten_Color_556(src, dptr, cmd.SrcStride, view.TargetPitch, cmd.Width, rows);
			return;
		case COLORMODE_565:
			RA2_Brighten_Color_565(src, dptr, cmd.SrcStride, view.TargetPitch, cmd.Width, rows);
			return;
		case COLORMODE_655:
			RA2_Brighten_Color_655(src, dptr, cmd.SrcStride, view.TargetPitch, cmd.Width, rows);
			return;
		}
	}

	for (int row = 0; row < rows; ++row) {
		for (int x = 0; x < cmd.Width; ++x) {
			int const spixel = sptr[x];
			if (spixel == 0) {
				continue;
			}
			RGBClass const rgb = DSurface::Deconstruct_Hicolor_Pixel(dptr[x]);
			int rr = rgb.Get_Red();
			int gg = rgb.Get_Green();
			int bb = rgb.Get_Blue();
			if (cmd.DisableFlags & 1) {
				int const scale = 256 - spixel;
				rr = (rr * scale) >> 8;
				gg = (gg * scale) >> 8;
				bb = (bb * scale) >> 8;
			} else if (cmd.DisableFlags & 0xE) {
				int const scale = 256 + spixel;
				if (!(cmd.DisableFlags & 2)) rr = std::min(255, (rr * scale) >> 8);
				if (!(cmd.DisableFlags & 4)) gg = std::min(255, (gg * scale) >> 8);
				if (!(cmd.DisableFlags & 8)) bb = std::min(255, (bb * scale) >> 8);
			} else {
				int const scale = 256 + spixel;
				rr = std::min(255, (rr * scale) >> 8);
				gg = std::min(255, (gg * scale) >> 8);
				bb = std::min(255, (bb * scale) >> 8);
			}
			dptr[x] = static_cast<unsigned short>(DSurface::Build_Hicolor_Pixel(rr, gg, bb));
		}
		sptr += cmd.SrcStride;
		dptr = reinterpret_cast<unsigned short *>(reinterpret_cast<unsigned char *>(dptr) + view.TargetPitch);
	}
}

void Execute_Band_Command(
	RenderCommand const & cmd,
	RenderViewState const & view,
	MTRenderState const & st,
	int band_y0,
	int band_y1)
{
	switch (cmd.Kind) {
	case RenderCmdKind::SpotLight:
		Execute_Spot_Light(cmd.SpotLight, view, band_y0, band_y1);
		break;
	case RenderCmdKind::IsoDiamond:
		Execute_Iso_Diamond(cmd.IsoDiamond, view, band_y0, band_y1);
		break;
	case RenderCmdKind::IsoExtra:
		Execute_Iso_Extra(cmd.IsoExtra, view, band_y0, band_y1);
		break;
	case RenderCmdKind::RleSprite:
		Execute_Rle_Sprite(cmd, view, st, band_y0, band_y1);
		break;
	case RenderCmdKind::BitSprite:
		Execute_Bit_Sprite(cmd, view, st.ScratchArena, band_y0, band_y1);
		break;
	case RenderCmdKind::VoxelComposite:
		Execute_Voxel_Composite(cmd, view, st, band_y0, band_y1);
		break;
	case RenderCmdKind::DepthAlphaPixel:
		Execute_Depth_Alpha_Pixel(cmd.DepthAlphaPixel, view, band_y0, band_y1);
		break;
	case RenderCmdKind::DepthShadedLine:
		Execute_Depth_Shaded_Line(cmd.DepthShadedLine, view, band_y0, band_y1);
		break;
	case RenderCmdKind::FillRect:
		Execute_Fill_Rect(cmd.FillRect, view, band_y0, band_y1);
		break;
	case RenderCmdKind::DashedLine:
		Execute_Dashed_Line(cmd.DashedLine, view, band_y0, band_y1);
		break;
	case RenderCmdKind::Ellipse:
		Execute_Ellipse(cmd.Ellipse, view, band_y0, band_y1);
		break;
	case RenderCmdKind::WaveLaser:
		Execute_Wave_Laser(cmd.WaveLaser, view, st.ScratchArena, band_y0, band_y1);
		break;
	case RenderCmdKind::WaveDistort:
		Execute_Wave_Distort(cmd.WaveDistort, view, st.ScratchArena, band_y0, band_y1);
		break;
	case RenderCmdKind::DepthAntialiasedLine:
		break;
	}
}

void Execute_Cross_Band_Command(RenderCommand const & cmd, MTRenderState & st)
{
	int const y0 = st.Viewport.Y;
	int const y1 = st.Viewport.Y + st.Viewport.Height;
	switch (cmd.Kind) {
	case RenderCmdKind::RleSprite:
		Execute_Rle_Sprite(cmd, st.View, st, y0, y1);
		break;
	case RenderCmdKind::BitSprite:
		Execute_Bit_Sprite(cmd, st.View, st.ScratchArena, y0, y1);
		break;
	case RenderCmdKind::VoxelComposite:
		Execute_Voxel_Composite(cmd, st.View, st, y0, y1);
		break;
	case RenderCmdKind::WaveDistort:
		Execute_Wave_Distort(cmd.WaveDistort, st.View, st.ScratchArena, y0, y1);
		break;
	case RenderCmdKind::DepthAntialiasedLine: {
		DepthAntialiasedLinePayload const & p = cmd.DepthAntialiasedLine;
		InternalLockScope guard;
		RGBClass color(p.Red, p.Green, p.Blue);
		st.TargetSurface->Draw_Depth_Antialiased_Line(
			Rect(p.ClipX, p.ClipY, p.ClipW, p.ClipH),
			Point2D(p.StartX, p.StartY),
			Point2D(p.EndX, p.EndY),
			color,
			p.StartDepth,
			p.EndDepth,
			p.WriteDepth,
			p.BlendRed,
			p.BlendGreen,
			p.BlendBlue,
			p.Intensity);
		break;
	}
	default:
		Execute_Band_Command(cmd, st.View, st, y0, y1);
		break;
	}
}

void Flush_Internal(MTRenderState & st, bool count_as_mid_pass)
{
	if (!g_LocalIsPassOwner || !st.Recording) {
		return;
	}

	std::optional<MTStageProf::ScopedStage> prof_flush;
	if (MTStageProf::Enabled() && (!st.Commands.empty() || count_as_mid_pass)) {
		prof_flush.emplace(count_as_mid_pass ? MTProfStage::Render_FgMidFlush : MTProfStage::Render_FgFinalFlush);
	}
	if (count_as_mid_pass && st.AsyncCaptureArmed) {
		MTStageProf::Add_Counter(MTProfCounter::OptAAbortMidFlush);
		st.AsyncCaptureIncomplete = true;
		if (!st.Ensure_Async_Fallback_Background_Copied()) {
			st.AsyncFallbackFailed = true;
			st.AsyncFallbackMaterialized = false;
		}
	}

	if (!st.TargetLocked || st.View.TargetBase == nullptr) {
		st.AsyncFallbackFailed = true;
		st.AsyncFallbackMaterialized = false;
		if (st.AsyncCaptureArmed) {
			MTStageProf::Add_Counter(MTProfCounter::OptAAbortTargetLost);
			st.AsyncCaptureIncomplete = true;
			st.AsyncCaptureSucceeded = false;
		}
		for (int b = 0; b < st.NumBands; ++b) {
			st.BandBuckets[static_cast<std::size_t>(b)].clear();
		}
		st.CrossBandIndices.clear();
		st.Commands.clear();
		st.CommandMeta.clear();
		st.Reset_Scratch();
		if (st.ClearPoseVectorsOnFlush || st.PoseEntries.size() >= POSE_MAX_ACTIVE) {
			st.Clear_All_Pose_Storage();
		}
		st.LastRemapOffset = -1;
		st.HasVoxelCacheRefs = false;
		st.Release_Light_Remaps();
		return;
	}

	if (st.Commands.empty()) {
		return;
	}

	if (st.CrossBandIndices.empty()) {
		MTRuntime::Render_Parallel_For(st.NumBands, 1, [&](int b_begin, int b_end, int) {
			for (int b = b_begin; b < b_end; ++b) {
				std::vector<int> const & bucket = st.BandBuckets[static_cast<std::size_t>(b)];
				if (bucket.empty()) {
					continue;
				}
				int const band_y0 = st.Viewport.Y + b * st.BandHeight;
				int const band_y1 = std::min(band_y0 + st.BandHeight, st.Viewport.Y + st.Viewport.Height);
				for (std::size_t i = 0; i < bucket.size(); ++i) {
					Execute_Band_Command(
						st.Commands[static_cast<std::size_t>(bucket[i])],
						st.View,
						st,
						band_y0,
						band_y1);
				}
			}
		});
	} else {
		std::vector<std::size_t> band_cursors(static_cast<std::size_t>(st.NumBands), 0u);
		auto run_slice = [&](int up_to_cmd_idx) {
			MTRuntime::Render_Parallel_For(st.NumBands, 1, [&](int b_begin, int b_end, int) {
				for (int b = b_begin; b < b_end; ++b) {
					std::vector<int> const & bucket = st.BandBuckets[static_cast<std::size_t>(b)];
					std::size_t & cur = band_cursors[static_cast<std::size_t>(b)];
					if (cur >= bucket.size() || bucket[cur] >= up_to_cmd_idx) {
						continue;
					}
					int const band_y0 = st.Viewport.Y + b * st.BandHeight;
					int const band_y1 = std::min(band_y0 + st.BandHeight, st.Viewport.Y + st.Viewport.Height);
					while (cur < bucket.size() && bucket[cur] < up_to_cmd_idx) {
						Execute_Band_Command(
							st.Commands[static_cast<std::size_t>(bucket[cur])],
							st.View,
							st,
							band_y0,
							band_y1);
						++cur;
					}
				}
			});
		};

		int prev_end = 0;
		for (std::size_t ci = 0; ci < st.CrossBandIndices.size(); ++ci) {
			int const cb_idx = st.CrossBandIndices[ci];
			if (cb_idx > prev_end) {
				run_slice(cb_idx);
			}
			Execute_Cross_Band_Command(st.Commands[static_cast<std::size_t>(cb_idx)], st);
			prev_end = cb_idx + 1;
		}
		int const total_cmds = static_cast<int>(st.Commands.size());
		if (total_cmds > prev_end) {
			run_slice(total_cmds);
		}
	}

	for (int b = 0; b < st.NumBands; ++b) {
		st.BandBuckets[static_cast<std::size_t>(b)].clear();
	}
	st.CrossBandIndices.clear();
	st.Commands.clear();
	st.CommandMeta.clear();
	st.Reset_Scratch();
	if (st.ClearPoseVectorsOnFlush || st.PoseEntries.size() >= POSE_MAX_ACTIVE) {
		st.Clear_All_Pose_Storage();
	}
	st.LastRemapOffset = -1;
	st.HasVoxelCacheRefs = false;
	st.Release_Light_Remaps();
	st.StatFlushes.fetch_add(1, std::memory_order_relaxed);
	if (count_as_mid_pass) {
		st.StatMidPassFlushes.fetch_add(1, std::memory_order_relaxed);
	}
}

bool Can_Parallel_Copy_Depth(int rows, std::size_t snapshot_bytes)
{
	return rows >= 32 && snapshot_bytes >= 262144 && MTRuntime::Is_Render_Pool_Active()
		&& !MTRuntime::In_Parallel_Region() && MTRuntime::Render_Worker_Count() > 1;
}

bool Predator_Row_Safe(RenderViewState const & view, int abs_x, int width)
{
	return view.TargetPitch > 0 && (abs_x + width + 3) * view.TargetBpp <= view.TargetPitch;
}

} // namespace

unsigned char const * MT_Resolve_Blit_Remap(unsigned char const * const * slot)
{
	if (g_WorkerRemapActive) {
		return g_WorkerRemapPtr;
	}
	return (slot != nullptr) ? *slot : nullptr;
}

void MTRenderQueue::Begin_Pass(Surface * target, Rect const & viewport)
{
	MTRenderState & st_initial = State();
	bool const capture_armed = st_initial.AsyncCaptureArmed;
	if (!capture_armed) {
		End_Pass();
	} else if (st_initial.Recording) {
		return;
	}

	auto abort_armed_capture = [&](bool target_unusable) {
		if (st_initial.AsyncCaptureArmed) {
			MTStageProf::Add_Counter(MTProfCounter::OptAAbortBeginPass);
			if (target_unusable || st_initial.AsyncFallbackFailed) {
				st_initial.AsyncFallbackFailed = true;
				st_initial.AsyncFallbackMaterialized = false;
			} else if (!st_initial.AsyncFallbackBgCopied) {
				if (st_initial.AsyncFallbackTileSurface != nullptr && target != nullptr) {
					InternalLockScope guard;
					bool const ok = target->Blit_From(
						st_initial.AsyncFallbackTileRect,
						*st_initial.AsyncFallbackTileSurface,
						st_initial.AsyncFallbackTileRect);
					void * const probe = ok ? target->Lock(Point2D(0, 0)) : nullptr;
					if (probe != nullptr) {
						target->Unlock();
						st_initial.AsyncFallbackBgCopied = true;
						st_initial.AsyncFallbackMaterialized = true;
					} else {
						st_initial.AsyncFallbackFailed = true;
						st_initial.AsyncFallbackMaterialized = false;
					}
				} else {
					st_initial.AsyncFallbackFailed = true;
					st_initial.AsyncFallbackMaterialized = false;
				}
			}
			st_initial.AsyncCaptureArmed = false;
			st_initial.AsyncCaptureIncomplete = true;
			st_initial.AsyncCaptureSucceeded = false;
		} else if (target_unusable) {
			st_initial.AsyncFallbackFailed = true;
			st_initial.AsyncFallbackMaterialized = false;
		}
	};

	bool const can_record = capture_armed
		? (MTRuntime::Render_Enabled() && !MTRuntime::Is_Current_Thread_Sim_Role())
		: (MTRuntime::Is_Render_Pool_Active() && !st_initial.AsyncFallbackFailed);
	if (!can_record || target == nullptr || DepthBuffer == nullptr || AlphaBuffer == nullptr) {
		abort_armed_capture(target == nullptr);
		return;
	}

	Surface * z_surf = DepthBuffer->Get_Surface();
	Surface * a_surf = AlphaBuffer->Get_Surface();
	if (z_surf == nullptr || a_surf == nullptr) {
		abort_armed_capture(false);
		return;
	}

	Rect const surf_rect = target->Get_Rect();
	int origin_x = 0;
	int origin_y = 0;
	if (viewport.X > 0 && viewport.Width <= surf_rect.Width && (viewport.X + viewport.Width) > surf_rect.Width) {
		origin_x = viewport.X;
	}
	if (viewport.Y > 0 && viewport.Height <= surf_rect.Height && (viewport.Y + viewport.Height) > surf_rect.Height) {
		origin_y = viewport.Y;
	}
	Rect const local_viewport(viewport.X - origin_x, viewport.Y - origin_y, viewport.Width, viewport.Height);
	Rect clamped = Intersect(local_viewport, surf_rect);
	if (!clamped.Is_Valid() || target->Bytes_Per_Pixel() != 2) {
		abort_armed_capture(!clamped.Is_Valid());
		return;
	}

	int const z_w = static_cast<int>(DepthBuffer->Get_Buffer_Width());
	int const z_h = DepthBuffer->Get_Buffer_Height();
	int const z_by = DepthBuffer->Bounds.Y;
	int const a_w = static_cast<int>(AlphaBuffer->Get_Buffer_Width());
	int const a_by = AlphaBuffer->Bounds.Y;

	if (z_w <= 0 || a_w <= 0
		|| clamped.X < 0 || clamped.Y < z_by || clamped.Y < a_by
		|| (clamped.X + clamped.Width) > 32767
		|| (clamped.Y + clamped.Height) > 32767
		|| (clamped.X + clamped.Width) > z_w
		|| (clamped.X + clamped.Width) > a_w
		|| (clamped.Y - z_by + clamped.Height) > z_h) {
		abort_armed_capture(false);
		return;
	}

	MTRenderState & st = State();
	if (st.Recording) {
		return;
	}
	st.Release_Pinned_Snapshot();

	void * locked_target = nullptr;
	void * locked_a = nullptr;
	{
		InternalLockScope guard;
		locked_target = target->Lock(Point2D(0, 0));
		if (locked_target == nullptr) {
			abort_armed_capture(true);
			return;
		}
		if (z_surf->Lock(Point2D(0, 0)) == nullptr) {
			target->Unlock();
			abort_armed_capture(false);
			return;
		}
		locked_a = a_surf->Lock(Point2D(0, 0));
		if (locked_a == nullptr) {
			z_surf->Unlock();
			target->Unlock();
			abort_armed_capture(false);
			return;
		}
	}

	std::uintptr_t const a_start = reinterpret_cast<std::uintptr_t>(locked_a);
	std::uintptr_t const a_end = AlphaBuffer->Get_Buffer_End();
	if (a_end <= a_start) {
		InternalLockScope guard;
		a_surf->Unlock();
		z_surf->Unlock();
		target->Unlock();
		abort_armed_capture(false);
		return;
	}
	int const a_h = static_cast<int>((a_end - a_start) / static_cast<unsigned int>(a_w * 2));
	if ((clamped.Y - a_by + clamped.Height) > a_h) {
		InternalLockScope guard;
		a_surf->Unlock();
		z_surf->Unlock();
		target->Unlock();
		abort_armed_capture(false);
		return;
	}

	st.TargetSurface = target;
	st.TargetLocked = true;
	st.ZSurface = z_surf;
	st.ASurface = a_surf;
	st.Viewport = clamped;
	st.SurfaceOriginX = origin_x;
	st.SurfaceOriginY = origin_y;
	st.View.TargetBase = static_cast<unsigned char *>(locked_target);
	st.View.TargetPitch = target->Stride();
	st.View.TargetBpp = target->Bytes_Per_Pixel();
	st.View.TargetWidth = target->Get_Width();
	st.View.TargetHeight = target->Get_Height();
	if (st.View.TargetHeight > 0) {
		std::uintptr_t const t_first = reinterpret_cast<std::uintptr_t>(st.View.TargetBase);
		std::uintptr_t const t_last = reinterpret_cast<std::uintptr_t>(
			st.View.TargetBase + (st.View.TargetHeight - 1) * st.View.TargetPitch);
		std::size_t const t_row = static_cast<std::size_t>(st.View.TargetWidth * st.View.TargetBpp);
		st.TargetMemLo = std::min(t_first, t_last);
		st.TargetMemHi = std::max(t_first, t_last) + t_row;
	} else {
		st.TargetMemLo = 0;
		st.TargetMemHi = 0;
	}
	st.Refresh_Ring_Origins();

	st.NumBands = (clamped.Height + st.BandHeight - 1) / st.BandHeight;
	st.Commands.clear();
	st.CommandMeta.clear();
	g_CurrentCmdMeta = RenderCmdMeta{};
	st.CrossBandIndices.clear();
	st.Reset_Scratch();
	st.Reset_Xlat_Mru();
	st.Sync_Pose_Cache_Epoch();
	st.LastRemapOffset = -1;
	st.HasVoxelCacheRefs = false;
	st.ResolvingMultipart = false;
	if (st.BandBuckets.size() < static_cast<std::size_t>(st.NumBands)) {
		st.BandBuckets.resize(static_cast<std::size_t>(st.NumBands));
	}
	for (int b = 0; b < st.NumBands; ++b) {
		st.BandBuckets[static_cast<std::size_t>(b)].clear();
	}
	st.Recording = true;
	g_LocalRecordingSurface = target;
	g_LocalIsPassOwner = true;
}

#ifdef _MSC_VER
__declspec(noinline)
#endif
void MTRenderQueue::Flush(void)
{
	if (!g_LocalIsPassOwner) {
		return;
	}
	if (MTStageProf::Enabled()) {
#if defined(_M_X64) || defined(_M_IX86)
		MTStageProf::Record_Mid_Flush_Caller(_ReturnAddress());
#elif defined(__GNUC__)
		MTStageProf::Record_Mid_Flush_Caller(__builtin_return_address(0));
#else
		MTStageProf::Record_Mid_Flush_Caller();
#endif
	}
	Flush_Internal(State(), true);
}

void MTRenderQueue::End_Pass(void)
{
	if (!g_LocalIsPassOwner) {
		return;
	}
	MTRenderState & st = State();
	if (!st.Recording) {
		g_LocalRecordingSurface = nullptr;
		g_LocalIsPassOwner = false;
		return;
	}

	if (st.AsyncCaptureArmed) {
		MTStageProf::ScopedStage const prof_snap(MTProfStage::Render_EndPassSnap);
		if (!st.AsyncCaptureIncomplete) {
			st.PinnedSnapshot.Valid = true;
			st.PinnedSnapshot.RecordedViewport = st.Viewport;
			st.PinnedSnapshot.RecordedTargetWidth = st.View.TargetWidth;
			st.PinnedSnapshot.RecordedTargetHeight = st.View.TargetHeight;
			st.PinnedSnapshot.Commands.swap(st.Commands);
			st.PinnedSnapshot.CommandMeta.swap(st.CommandMeta);
			st.PinnedSnapshot.ScratchArena.assign(
				st.ScratchArena.data(),
				st.ScratchArena.data() + st.ScratchUsed);
			st.PinnedSnapshot.RetainedLightRemaps.swap(st.RetainedLightRemaps);

			bool need_pose_copy = false;
			bool has_depth_writes = false;
			for (std::size_t ci = 0; ci < st.PinnedSnapshot.Commands.size(); ++ci) {
				RenderCommand const & sc = st.PinnedSnapshot.Commands[ci];
				if (sc.Kind == RenderCmdKind::VoxelComposite
					|| (sc.Kind == RenderCmdKind::RleSprite && (sc.CmdFlags & CMD_FLAG_RLE_ARENA) == 0 && sc.RleSprite.PoseRowsBase != POSE_NONE_U32)) {
					need_pose_copy = true;
				}
				if ((sc.Kind == RenderCmdKind::DepthShadedLine && sc.DepthShadedLine.WriteDepth)
					|| (sc.Kind == RenderCmdKind::DepthAntialiasedLine && sc.DepthAntialiasedLine.WriteDepth)
					|| (sc.Kind == RenderCmdKind::BitSprite && sc.KernelKind == static_cast<std::uint8_t>(BlitKernelKind::Generic)
						&& Blitter_Writes_Depth(sc.BitSprite.BlitterPtr))
					|| (sc.Kind == RenderCmdKind::RleSprite && sc.KernelKind == static_cast<std::uint8_t>(RleKernelKind::Generic)
						&& Rle_Blitter_Writes_Depth(sc.RleSprite.BlitterPtr))
					|| (sc.Kind == RenderCmdKind::VoxelComposite && sc.KernelKind == static_cast<std::uint8_t>(BlitKernelKind::Generic)
						&& Blitter_Writes_Depth(sc.VoxelComposite.BlitterPtr))
					|| (sc.Kind == RenderCmdKind::IsoDiamond && sc.IsoDiamond.UseZ)
					|| (sc.Kind == RenderCmdKind::IsoExtra && sc.IsoExtra.UseZ)) {
					has_depth_writes = true;
				}
			}

			if (need_pose_copy) {
				st.PinnedSnapshot.PoseEntries = st.PoseEntries;
				for (std::size_t pi = 0; pi < st.PinnedSnapshot.PoseEntries.size(); ++pi) {
					st.PinnedSnapshot.PoseEntries[pi].Packed = nullptr;
				}
				st.PinnedSnapshot.PoseRowOffsets = st.PoseRowOffsets;
				st.PinnedSnapshot.PoseSpanRows = st.PoseSpanRows;
				st.PinnedSnapshot.PoseSpanData = st.PoseSpanData;
			}

			st.PinnedSnapshot.HasDepthWrites = has_depth_writes;
			st.PinnedSnapshot.DepthDirty = false;
			if (has_depth_writes && st.ZSurface != nullptr && DepthBuffer != nullptr) {
				int const zw = static_cast<int>(DepthBuffer->Get_Buffer_Width());
				int const zh = DepthBuffer->Get_Buffer_Height();
				int const row_bytes = zw * 2;
				if (row_bytes > 0 && zh > 0 && st.ZMemLo != 0) {
					int const z_pitch = st.ZSurface->Stride();
					auto const * z_src = reinterpret_cast<std::uint8_t const *>(st.ZMemLo);
					st.PinnedSnapshot.CleanDepthRowBytes = row_bytes;
					st.PinnedSnapshot.CleanDepthRows = zh;
					std::size_t const snapshot_bytes = static_cast<std::size_t>(row_bytes) * zh;
					st.PinnedSnapshot.CleanDepthBytes.resize(snapshot_bytes);
					auto * const dst = st.PinnedSnapshot.CleanDepthBytes.data();
					auto copy_rows = [&](int r0, int r1, int) {
						for (int r = r0; r < r1; ++r) {
							std::memcpy(
								dst + static_cast<std::size_t>(r) * row_bytes,
								z_src + static_cast<std::ptrdiff_t>(r) * z_pitch,
								static_cast<std::size_t>(row_bytes));
						}
					};
					if (Can_Parallel_Copy_Depth(zh, snapshot_bytes)) {
						MTRuntime::Render_Parallel_For(zh, 32, copy_rows);
					} else {
						copy_rows(0, zh, 0);
					}
					MTStageProf::Add_Counter(MTProfCounter::CleanDepthCopied);
				}
			}

			if (st.ClearPoseVectorsOnFlush || st.PoseEntries.size() >= POSE_MAX_ACTIVE) {
				st.Clear_All_Pose_Storage();
			}
			for (int b = 0; b < st.NumBands; ++b) {
				st.BandBuckets[static_cast<std::size_t>(b)].clear();
			}
			st.AsyncCaptureArmed = false;
			st.AsyncCaptureSucceeded = true;
			st.AsyncFallbackMaterialized = false;
			st.AsyncFallbackTileSurface = nullptr;
		} else {
			bool const bg_ok = st.Ensure_Async_Fallback_Background_Copied();
			Flush_Internal(st, false);
			st.AsyncFallbackMaterialized = bg_ok && !st.AsyncFallbackFailed && st.TargetLocked && (st.View.TargetBase != nullptr);
			if (!st.AsyncFallbackMaterialized) {
				st.AsyncFallbackFailed = true;
			}
			st.AsyncCaptureArmed = false;
			st.AsyncCaptureSucceeded = false;
			st.AsyncFallbackTileSurface = nullptr;
		}
	} else {
		Flush_Internal(st, false);
	}

	st.Release_Light_Remaps();
	st.Commands.clear();
	st.CommandMeta.clear();
	g_CurrentCmdMeta = RenderCmdMeta{};
	st.CrossBandIndices.clear();
	st.Reset_Scratch();
	st.LastRemapOffset = -1;
	st.HasVoxelCacheRefs = false;
	st.ResolvingMultipart = false;
	st.Recording = false;
	st.SurfaceOriginX = 0;
	st.SurfaceOriginY = 0;
	g_LocalRecordingSurface = nullptr;
	g_LocalIsPassOwner = false;

	{
		InternalLockScope guard;
		if (st.ASurface != nullptr) {
			st.ASurface->Unlock();
		}
		if (st.ZSurface != nullptr) {
			st.ZSurface->Unlock();
		}
		if (st.TargetSurface != nullptr && st.TargetLocked) {
			st.TargetSurface->Unlock();
		}
	}

	st.TargetLocked = false;
	st.TargetSurface = nullptr;
	st.ZSurface = nullptr;
	st.ASurface = nullptr;
	st.TargetMemLo = 0;
	st.TargetMemHi = 0;
	st.ZMemLo = 0;
	st.ZMemHi = 0;
	st.AMemLo = 0;
	st.AMemHi = 0;
}

bool MTRenderQueue::Is_Recording(Surface const * surface)
{
	if (g_InInternalLock || surface == nullptr || surface != g_LocalRecordingSurface) {
		return false;
	}
	return !MTRuntime::In_Parallel_Region();
}

Rect MTRenderQueue::Normalize_Recording_Clip(Surface const * surface, Rect const & cliprect)
{
	if (!Is_Recording(surface)) {
		return cliprect;
	}
	return State().Normalize_Surface_Rect(cliprect);
}

bool MTRenderQueue::In_Internal_Lock(void)
{
	return g_InInternalLock;
}

bool MTRenderQueue::Should_Auto_Flush(Surface const * surface, void const * storage, int bytes)
{
	if (!g_LocalIsPassOwner || g_InInternalLock || surface == nullptr) {
		return false;
	}
	if (MTRuntime::In_Parallel_Region()) {
		return false;
	}
	MTRenderState const & st = State();
	if (!st.Recording) {
		return false;
	}
	bool const armed_watch = st.AsyncCaptureArmed && !st.AsyncCaptureIncomplete;
	if (st.Commands.empty() && !armed_watch) {
		return false;
	}
	if (surface == st.TargetSurface || surface == st.ZSurface || surface == st.ASurface) {
		return true;
	}
	auto const begin = reinterpret_cast<std::uintptr_t>(storage);
	return storage != nullptr && bytes > 0 && st.Overlaps_Pass_Storage(begin, begin + bytes);
}

bool RLE_Blit(Surface & dest, Rect const & dcliprect, Rect const & ddrect,
	BSurface const & source, Rect const & scliprect, Rect const & ssrect, RLEBlitter const & blitter,
	int zdepth, ZGradientType zgrad, int alpha, int warp, Surface * zshape, Point2D zpoint, unsigned short tint)
{
	if (dynamic_cast<ColorOnlyRLEBlitter const *>(&blitter) == nullptr) {
		return RLE_Blit(dest, dcliprect, ddrect, static_cast<Surface const &>(source), scliprect, ssrect,
			blitter, zdepth, zgrad, alpha, warp, zshape, zpoint, tint);
	}

	Rect drect = ddrect;
	Rect srect = ssrect;
	if (!Blit_Clip(drect, dcliprect, srect, scliprect)) {
		return false;
	}
	auto * out = static_cast<unsigned char *>(dest.Lock(dcliprect.Top_Left() + drect.Top_Left()));
	if (out == nullptr) {
		return false;
	}
	auto const * row = static_cast<unsigned char const *>(source.Lock());
	if (row == nullptr) {
		dest.Unlock();
		return false;
	}
	auto row_size = [](unsigned char const * data) {
		unsigned short size;
		std::memcpy(&size, data, sizeof(size));
		return size;
	};
	for (int skip = srect.Y - scliprect.Y; skip > 0; --skip) {
		row += row_size(row);
	}
	int const lead = srect.X - scliprect.X;
	int const stride = dest.Stride();
	int const height = std::min(srect.Height, drect.Height);
	for (int y = 0; y < height; ++y) {
		if (tint != 0) {
			blitter.Blit_Copy_Tinted(out, row + sizeof(unsigned short), srect.Width, lead,
				0, nullptr, nullptr, alpha, 0, nullptr, tint);
		} else {
			blitter.Blit(out, row + sizeof(unsigned short), srect.Width, lead);
		}
		row += row_size(row);
		out += stride;
	}
	dest.Unlock();
	source.Unlock();
	return true;
}

void MTRenderQueue::Set_Band_Height_For_Test(int band_height)
{
	MTRenderState & st = State();
	st.BandHeight = (band_height > 0) ? band_height : DEFAULT_BAND_HEIGHT;
}

int MTRenderQueue::Band_Height(void)
{
	return State().BandHeight;
}

bool MTRenderQueue::Try_Enqueue_Iso_Tile(
	LightConvertClass * drawer,
	AlphaLightingRemapClass * aremap,
	unsigned short const * light_remap,
	unsigned short const * pixel_translate,
	IsoTileRecord const * record,
	int tile_set_height,
	Surface & surface,
	int x,
	int y,
	Rect const & cliprect_in,
	int height,
	bool use_z,
	bool fill,
	bool depth_only,
	bool fog,
	int fog_color)
{
	if (!Is_Recording(&surface) || drawer == nullptr || record == nullptr) {
		return false;
	}

	MTRenderState & st = State();
	Rect const cliprect = st.Normalize_Surface_Rect(cliprect_in);
	x -= st.SurfaceOriginX;
	y -= st.SurfaceOriginY;
	Rect const eff_clip = Intersect(cliprect, st.Viewport);
	if (eff_clip.Width != cliprect.Width || eff_clip.Height != cliprect.Height || eff_clip.X != cliprect.X || eff_clip.Y != cliprect.Y) {
		if (!st.Viewport.Is_Point_Within(cliprect.Top_Left())
			|| (cliprect.X + cliprect.Width) > (st.Viewport.X + st.Viewport.Width)
			|| (cliprect.Y + cliprect.Height) > (st.Viewport.Y + st.Viewport.Height)) {
			return false;
		}
	}

	st.Retain_Light_Remap(aremap);

	unsigned short base_depth = 0;
	if (use_z) {
		base_depth = static_cast<unsigned short>(
			LOWORD(DepthBuffer->Bounds.Y) + LOWORD(DepthBuffer->Get_Scroll()) - y - LOWORD(tile_set_height));
		base_depth = static_cast<unsigned short>(base_depth + (height * tile_set_height / -2));
	}

	int lock_x = x;
	int lock_y = y;
	int span_w = ISO_W;
	int span_h = ISO_H;
	int clip_left = 0;
	int clip_top = 0;
	bool clipped_out = false;

	if (x < cliprect.X) {
		span_w = x - cliprect.X + span_w;
		clip_left = cliprect.X - x;
		lock_x = cliprect.X;
		if (span_w <= 0) {
			clipped_out = true;
		}
	}
	if (y < cliprect.Y) {
		span_h = y - cliprect.Y + span_h;
		clip_top = cliprect.Y - y;
		lock_y = cliprect.Y;
		if (span_h <= 0) {
			clipped_out = true;
		}
	}

	int right_clip = ISO_W - 1;
	if (lock_x + span_w > (cliprect.Width + cliprect.X)) {
		int const overhang = span_w - cliprect.Width - cliprect.X + lock_x;
		span_w -= overhang;
		right_clip -= overhang;
		if (span_w <= 0) {
			clipped_out = true;
		}
	}
	int const clip_bottom = cliprect.Y + cliprect.Height;
	if (span_h + lock_y > clip_bottom) {
		span_h = cliprect.Height - lock_y + cliprect.Y;
		if (span_h <= 0) {
			clipped_out = true;
		}
	}

	bool diamond_use_z = use_z && (record->IsHasZData != 0);
	unsigned short const halfbright = DSurface::Get_Halfbright_Mask();
	bool skip_extra = false;

	if (!clipped_out) {
		if (lock_x < 0 || lock_y < 0) {
			skip_extra = true;
		} else {
			if (clip_left > ISO_W - 1) {
				clip_left = ISO_W - 1;
			}
			if (clip_top > ISO_H - 1) {
				clip_top = ISO_H - 1;
			}

			RenderCommand & cmd = st.Record_Command(RenderCmdKind::IsoDiamond, lock_y, lock_y + span_h);
			cmd.IsoDiamond.ImageBase = reinterpret_cast<unsigned char const *>(record + 1);
			cmd.IsoDiamond.DepthBase = diamond_use_z
				? (reinterpret_cast<unsigned char const *>(record) + record->ZDataOffset)
				: nullptr;
			cmd.IsoDiamond.LightRemap = light_remap;
			cmd.IsoDiamond.PixelTranslate = pixel_translate;
			cmd.IsoDiamond.LockX = static_cast<std::int16_t>(lock_x);
			cmd.IsoDiamond.LockY = static_cast<std::int16_t>(lock_y);
			cmd.IsoDiamond.SpanWidth = static_cast<std::uint8_t>(span_w);
			cmd.IsoDiamond.SpanHeight = static_cast<std::uint8_t>(span_h);
			cmd.IsoDiamond.ClipTop = static_cast<std::uint8_t>(clip_top);
			cmd.IsoDiamond.TableOffset = static_cast<std::uint16_t>(clip_left + ISO_W * clip_top);
			cmd.IsoDiamond.RightClipIndex = static_cast<std::uint8_t>(std::max(0, right_clip));
			cmd.IsoDiamond.BaseDepth = base_depth;
			cmd.IsoDiamond.FillDepth = static_cast<std::uint16_t>((fill || fog) ? 0u : 0xFFFFu);
			cmd.IsoDiamond.FogColor = static_cast<std::uint16_t>(halfbright & static_cast<unsigned int>(fog_color >> 1));
			cmd.IsoDiamond.HalfbrightMask = halfbright;
			cmd.IsoDiamond.UseZ = diamond_use_z;
			cmd.IsoDiamond.Fill = fill;
			cmd.IsoDiamond.DepthOnly = depth_only;
			cmd.IsoDiamond.Fog = fog;
			cmd.IsoDiamond.BlendedFog = (Rule != nullptr) ? Rule->IsBlendedFog : false;
		}
	}

	if (!skip_extra && record->IsHasExtraData && record->ExtraWidth > 0 && record->ExtraHeight > 0
		&& !fill && !depth_only && !fog) {
		int ex_x = record->ExtraX - record->X + x;
		int ex_y = record->ExtraY - record->Y + y;
		int ex_w = record->ExtraWidth;
		int ex_h = record->ExtraHeight;
		int ex_clip_left = 0;
		int ex_clip_top = 0;
		bool extra_ok = true;

		if (ex_x < cliprect.X) {
			ex_w = ex_x - cliprect.X + ex_w;
			ex_clip_left = cliprect.X - ex_x;
			ex_x = cliprect.X;
			if (ex_w <= 0) {
				extra_ok = false;
			}
		}
		if (extra_ok && ex_y < cliprect.Y) {
			ex_h = ex_y - cliprect.Y + ex_h;
			ex_clip_top = cliprect.Y - ex_y;
			ex_y = cliprect.Y;
			if (ex_h <= 0) {
				extra_ok = false;
			}
		}
		if (extra_ok && ex_w + ex_x > (cliprect.Width + cliprect.X)) {
			ex_w = cliprect.Width - ex_x + cliprect.X;
			if (ex_w <= 0) {
				extra_ok = false;
			}
		}
		if (extra_ok && ex_h + ex_y > clip_bottom) {
			ex_h = cliprect.Height - ex_y + cliprect.Y;
			if (ex_h <= 0) {
				extra_ok = false;
			}
		}

		if (extra_ok && ex_x >= 0 && ex_y >= 0 && record->ExtraWidth <= 32767) {
			bool const extra_use_z = clipped_out ? use_z : diamond_use_z;
			RenderCommand & cmd = st.Record_Command(RenderCmdKind::IsoExtra, ex_y, ex_y + ex_h);
			cmd.IsoExtra.SrcPixel0 = reinterpret_cast<unsigned char const *>(record)
				+ record->ExtraOffset + ex_clip_left + ex_clip_top * record->ExtraWidth;
			cmd.IsoExtra.SrcDepth0 = extra_use_z
				? (reinterpret_cast<unsigned char const *>(record) + record->ExtraZOffset + ex_clip_left + ex_clip_top * record->ExtraWidth)
				: nullptr;
			cmd.IsoExtra.LightRemap = light_remap;
			cmd.IsoExtra.PixelTranslate = pixel_translate;
			cmd.IsoExtra.LockX = static_cast<std::int16_t>(ex_x);
			cmd.IsoExtra.LockY = static_cast<std::int16_t>(ex_y);
			cmd.IsoExtra.SpanWidth = static_cast<std::int16_t>(ex_w);
			cmd.IsoExtra.SpanHeight = static_cast<std::int16_t>(ex_h);
			cmd.IsoExtra.ExtraWidth = static_cast<std::int16_t>(record->ExtraWidth);
			cmd.IsoExtra.BaseDepth = base_depth;
			cmd.IsoExtra.UseZ = extra_use_z;
		}
	}

	return true;
}

bool MTRenderQueue::Try_Enqueue_Shape(
	Surface & surface,
	ConvertClass & convert,
	Rect const & bounds_in,
	Rect const & ddrect,
	Rect const & shape_full_rect,
	Rect const & srect_in,
	void const * pixels,
	bool compressed,
	ShapeFlags_Type flags,
	unsigned char const * remap,
	int height_offset,
	ZGradientType zgrad,
	int intensity,
	unsigned short tint_color,
	void const * z_pixels,
	Rect const & z_rect,
	Point2D const & z_point)
{
	if (!Is_Recording(&surface) || pixels == nullptr || zgrad < ZGRAD_FIRST || zgrad >= ZGRAD_COUNT) {
		return false;
	}

	MTRenderState & st = State();
	Rect const bounds = st.Normalize_Surface_Rect(bounds_in);
	Rect drect = ddrect;
	Rect srect = srect_in;
	Rect const scliprect = compressed ? srect_in : shape_full_rect;

	if (!Blit_Clip(drect, bounds, srect, scliprect)) {
		return true;
	}

	int const abs_x = bounds.X + drect.X;
	int const abs_y = bounds.Y + drect.Y;
	int const height = std::min(srect.Height, drect.Height);
	int const width = srect.Width;
	if (height <= 0 || width <= 0) {
		return true;
	}

	if (abs_x < st.Viewport.X || abs_y < st.Viewport.Y
		|| (abs_x + width) > (st.Viewport.X + st.Viewport.Width)
		|| (abs_y + height) > (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}

	bool const is_predator = (flags & SHAPE_PREDATOR) != 0;
	bool const cross_band = is_predator && !Predator_Row_Safe(st.View, abs_x, width);

	ZGradStruct const & grad = ZGradients[zgrad];
	int const z_step_den = grad.StepDenominator;
	int const z_step_num = grad.StepNumerator;
	int const z_step_ratio = z_step_num / z_step_den;
	Point2D const z_pt(abs_x, abs_y - DepthBuffer->Bounds.Y);
	Point2D const a_pt(abs_x, abs_y - AlphaBuffer->Bounds.Y);
	int warp = ((a_pt.Y ^ a_pt.X) & 1) | ((a_pt.Y & 1) << 1);

	if (compressed) {
		RLEBlitter const * blitter = convert.RLEBlitter_From_Flags(flags);
		if (blitter == nullptr) {
			return true;
		}
		if (z_pixels == nullptr && width > static_cast<int>(sizeof(kZeroZShape))) {
			return false;
		}

		int const leftmargin = srect.X - scliprect.X;
		int topmargin = srect.Y - scliprect.Y;
		int current_z = 0;
		int z_fraction = 0;

		if (grad.IsTopDown) {
			current_z = static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(z_pt.Y));
			current_z += height_offset;
			current_z = (current_z / grad.LineIncrement) * grad.LineIncrement;
		} else {
			current_z = static_cast<unsigned short>(
				DepthBuffer->Get_Scroll_Delta(bounds.Y + ddrect.Y + ddrect.Height - 1 - DepthBuffer->Bounds.Y));
			current_z += height_offset;
			if (z_pixels == nullptr) {
				current_z = (current_z / z_step_ratio) * z_step_ratio;
				int const zy = ddrect.Y + ddrect.Height - drect.Y;
				current_z -= zy / z_step_ratio;
				z_fraction = z_step_num - (zy % z_step_ratio);
				if (z_fraction == z_step_num) {
					z_fraction = 0;
					current_z += grad.WrapIncrement;
				}
			}
		}

		char const * zshape_row0 = nullptr;
		int zshape_stride = 0;
		if (z_pixels != nullptr) {
			zshape_stride = z_rect.Width;
			Point2D const zlock_pt = Point2D(0, 0) + z_point + Point2D(leftmargin, topmargin);
			zshape_row0 = static_cast<char const *>(z_pixels) + zlock_pt.Y * zshape_stride + zlock_pt.X;
		}

		if (leftmargin < -32768 || leftmargin > 32767 || zshape_stride < -32768 || zshape_stride > 32767) {
			return false;
		}

		unsigned char const * sbuffer = static_cast<unsigned char const *>(pixels);
		while (topmargin > 0) {
			warp ^= 3;
			sbuffer += *reinterpret_cast<unsigned short const *>(sbuffer);
			--topmargin;
		}

		int const remap_offset = st.Intern_Remap(remap);
		RenderCommand & cmd = st.Record_Command(RenderCmdKind::RleSprite, abs_y, abs_y + height, cross_band);
		cmd.KernelKind = static_cast<std::uint8_t>(Classify_Rle_Kernel(*blitter, &convert));
		cmd.CmdFlags = static_cast<std::uint8_t>(
			((z_pixels != nullptr) ? CMD_FLAG_HAS_ZSHAPE : 0u)
			| ((static_cast<unsigned int>(warp) & CMD_WARP_MASK) << CMD_WARP_SHIFT));
		cmd.RleSprite.BlitterPtr = blitter;
		cmd.RleSprite.Row0Src = sbuffer;
		cmd.RleSprite.PoseRowsBase = POSE_NONE_U32;
		cmd.RleSprite.RemapOffset = remap_offset;
		cmd.RleSprite.ZShapeRow0 = zshape_row0;
		cmd.RleSprite.AbsX = static_cast<std::int16_t>(abs_x);
		cmd.RleSprite.AbsY = static_cast<std::int16_t>(abs_y);
		cmd.RleSprite.Width = static_cast<std::int16_t>(width);
		cmd.RleSprite.Height = static_cast<std::int16_t>(height);
		cmd.RleSprite.LeftMargin = static_cast<std::int16_t>(leftmargin);
		cmd.RleSprite.Row0Z = current_z;
		cmd.RleSprite.Row0ZFraction = static_cast<std::uint8_t>(z_fraction);
		cmd.RleSprite.ZGrad = static_cast<std::uint8_t>(zgrad);
		cmd.RleSprite.ZShapeStride = static_cast<std::int16_t>(zshape_stride);
		cmd.RleSprite.Alpha = intensity;
		cmd.RleSprite.Tint = tint_color;
		return true;
	}

	Blitter const * blitter = convert.Blitter_From_Flags(flags);
	if (blitter == nullptr) {
		return true;
	}

	int const src_stride = shape_full_rect.Width;
	if (drect.Width * st.View.TargetBpp == st.View.TargetPitch && st.View.TargetPitch == src_stride) {
		return false;
	}

	int current_z = 0;
	int z_fraction = 0;
	if (grad.IsTopDown) {
		current_z = static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(z_pt.Y));
		current_z += height_offset;
		current_z = (current_z / grad.LineIncrement) * grad.LineIncrement;
	} else {
		current_z = static_cast<unsigned short>(
			DepthBuffer->Get_Scroll_Delta(bounds.Y + drect.Y + drect.Height - 1 - DepthBuffer->Bounds.Y));
		current_z += height_offset;
		current_z = (current_z / z_step_ratio) * z_step_ratio;
		current_z -= drect.Height / z_step_ratio;
		z_fraction = z_step_num - (drect.Height % z_step_ratio);
		if (z_fraction == z_step_num) {
			z_fraction = 0;
			current_z += grad.WrapIncrement;
		}
	}

	unsigned char const * sbuffer = static_cast<unsigned char const *>(pixels) + srect.Y * src_stride + srect.X;

	int const remap_offset = st.Intern_Remap(remap);
	RenderCommand & cmd = st.Record_Command(RenderCmdKind::BitSprite, abs_y, abs_y + height, cross_band);
	cmd.KernelKind = static_cast<std::uint8_t>(Classify_Blit_Kernel(*blitter, &convert));
	cmd.BitSprite.BlitterPtr = blitter;
	cmd.BitSprite.SrcRow0 = sbuffer;
	cmd.BitSprite.ArenaOffset = -1;
	cmd.BitSprite.RemapOffset = remap_offset;
	cmd.BitSprite.AbsX = static_cast<std::int16_t>(abs_x);
	cmd.BitSprite.AbsY = static_cast<std::int16_t>(abs_y);
	cmd.BitSprite.Width = static_cast<std::int16_t>(width);
	cmd.BitSprite.Height = static_cast<std::int16_t>(height);
	cmd.BitSprite.SrcStride = src_stride;
	cmd.BitSprite.Row0Z = current_z;
	cmd.BitSprite.Row0ZFraction = static_cast<std::uint8_t>(z_fraction);
	cmd.BitSprite.ZGrad = static_cast<std::uint8_t>(zgrad);
	cmd.BitSprite.Row0Warp = static_cast<std::uint8_t>(warp);
	cmd.BitSprite.Alpha = intensity;
	cmd.BitSprite.Tint = tint_color;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Blit_Block(
	Surface & surface,
	ConvertClass & convert,
	Surface const & source,
	Rect const & sourcerect,
	Point2D const & point,
	Rect const & clipwindow,
	unsigned char const * remap,
	Blitter const * blitter,
	int height_offset,
	ZGradientType zgrad,
	int intensity,
	unsigned short tint)
{
	if (!Is_Recording(&surface) || &source == &surface) {
		return false;
	}
	if (blitter == nullptr) {
		blitter = convert.Blitter_From_Flags((remap != nullptr) ? SHAPE_REMAP : SHAPE_NORMAL);
	}
	if (blitter == nullptr) {
		return true;
	}
	return Try_Enqueue_Bit_Blit(
		surface,
		clipwindow,
		Rect(point.X, point.Y, sourcerect.Width, sourcerect.Height),
		source,
		source.Get_Rect(),
		sourcerect,
		*blitter,
		height_offset,
		zgrad,
		intensity,
		tint,
		convert.Is_Predator_Blitter(blitter),
		remap);
}

bool MTRenderQueue::Try_Enqueue_Spot_Light(
	Surface & dest,
	Rect const & dcliprect_in,
	Rect const & ddrect,
	Surface const & source,
	Rect const & scliprect,
	Rect const & ssrect,
	int colormode,
	unsigned char disable_flags)
{
	if (!Is_Recording(&dest) || &source == &dest || source.Bytes_Per_Pixel() != 1) {
		return false;
	}
	MTRenderState & st = State();
	Rect const dcliprect = st.Normalize_Surface_Rect(dcliprect_in);
	Rect drect = ddrect;
	Rect srect = ssrect;
	if (!Blit_Clip(drect, dcliprect, srect, scliprect)) {
		return true;
	}
	int const abs_x = dcliprect.X + drect.X;
	int const abs_y = dcliprect.Y + drect.Y;
	int const width = std::min(srect.Width, drect.Width);
	int const height = std::min(srect.Height, drect.Height);
	if (width <= 0 || height <= 0) {
		return true;
	}
	if (abs_x < st.Viewport.X || abs_y < st.Viewport.Y
		|| abs_x > st.Viewport.X + st.Viewport.Width - width
		|| abs_y > st.Viewport.Y + st.Viewport.Height - height) {
		return false;
	}
	int const src_x = scliprect.X + srect.X;
	int const src_y = scliprect.Y + srect.Y;
	if (src_x < 0 || src_y < 0 || src_x > 32768 - width || src_y > 32767
		|| src_x > source.Get_Width() - width || src_y > source.Get_Height() - height) {
		return false;
	}

	// Spotlight masks remain immutable and allocated through snapshot replay.
	InternalLockScope guard;
	unsigned char const * src_base = static_cast<unsigned char const *>(source.Lock(Point2D(0, 0)));
	if (src_base == nullptr) {
		return false;
	}
	int const src_stride = source.Stride();
	source.Unlock();

	RenderCommand & cmd = st.Record_Command(RenderCmdKind::SpotLight, abs_y, abs_y + height, false);
	cmd.SpotLight.SrcBase = src_base;
	cmd.SpotLight.SrcStride = src_stride;
	cmd.SpotLight.AbsX = static_cast<std::int16_t>(abs_x);
	cmd.SpotLight.AbsY = static_cast<std::int16_t>(abs_y);
	cmd.SpotLight.SrcX = static_cast<std::int16_t>(src_x);
	cmd.SpotLight.SrcY = static_cast<std::int16_t>(src_y);
	cmd.SpotLight.Width = static_cast<std::int16_t>(width);
	cmd.SpotLight.Height = static_cast<std::int16_t>(height);
	cmd.SpotLight.ColorMode = static_cast<std::int8_t>(colormode);
	cmd.SpotLight.DisableFlags = disable_flags & 0xF;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Bit_Blit(
	Surface & dest,
	Rect const & dcliprect_in,
	Rect const & ddrect,
	Surface const & source,
	Rect const & scliprect,
	Rect const & ssrect,
	Blitter const & blitter,
	int zdepth,
	ZGradientType zgrad,
	int alpha,
	unsigned short tint,
	bool is_predator,
	unsigned char const * remap)
{
	if (!Is_Recording(&dest) || &source == &dest || zgrad < ZGRAD_FIRST || zgrad >= ZGRAD_COUNT) {
		return false;
	}

	MTRenderState & st = State();
	Rect const dcliprect = st.Normalize_Surface_Rect(dcliprect_in);
	Rect drect = ddrect;
	Rect srect = ssrect;
	if (!drect.Is_Valid() || !dcliprect.Is_Valid() || !srect.Is_Valid() || !scliprect.Is_Valid()) {
		return true;
	}
	if (!Blit_Clip(drect, dcliprect, srect, scliprect)) {
		return true;
	}

	int const abs_x = dcliprect.X + drect.X;
	int const abs_y = dcliprect.Y + drect.Y;
	int const height = std::min(srect.Height, drect.Height);
	int const width = srect.Width;
	if (height <= 0 || width <= 0) {
		return true;
	}

	if (abs_x < st.Viewport.X || abs_y < st.Viewport.Y
		|| (abs_x + width) > (st.Viewport.X + st.Viewport.Width)
		|| (abs_y + height) > (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}

	int const src_bpp = source.Bytes_Per_Pixel();
	int const copy_row_bytes = width * src_bpp;
	if (drect.Width * st.View.TargetBpp == st.View.TargetPitch && st.View.TargetPitch == source.Stride()) {
		return false;
	}

	if (Should_Auto_Flush(&source)) {
		Flush();
	}

	int arena_offset = -1;
	bool aliased_pass_storage = false;
	{
		InternalLockScope guard;
		void const * src_locked = source.Lock(scliprect.Top_Left() + srect.Top_Left());
		if (src_locked == nullptr) {
			return true;
		}
		int const src_stride = source.Stride();
		unsigned char const * src_row = static_cast<unsigned char const *>(src_locked);
		std::uintptr_t const s_first = reinterpret_cast<std::uintptr_t>(src_row);
		std::uintptr_t const s_last = reinterpret_cast<std::uintptr_t>(src_row + (height - 1) * src_stride);
		std::uintptr_t const s_lo = std::min(s_first, s_last);
		std::uintptr_t const s_hi = std::max(s_first, s_last) + static_cast<std::size_t>(copy_row_bytes);

		if (!st.Commands.empty() && st.Overlaps_Pass_Storage(s_lo, s_hi)) {
			aliased_pass_storage = true;
		} else {
			std::size_t const bytes = static_cast<std::size_t>(copy_row_bytes) * height;
			arena_offset = static_cast<int>(st.Allocate_Scratch(bytes));
			std::uint8_t * dst_copy = st.ScratchArena.data() + static_cast<std::size_t>(arena_offset);
			if (src_stride == copy_row_bytes) {
				std::memcpy(dst_copy, src_row, bytes);
			} else {
				for (int r = 0; r < height; ++r) {
					std::memcpy(dst_copy + r * copy_row_bytes, src_row + r * src_stride, static_cast<std::size_t>(copy_row_bytes));
				}
			}
		}
		source.Unlock();
	}
	if (aliased_pass_storage) {
		Flush();
		return false;
	}

	ZGradStruct const & grad = ZGradients[zgrad];
	int const z_step_den = grad.StepDenominator;
	int const z_step_num = grad.StepNumerator;
	int const z_step_ratio = z_step_num / z_step_den;
	Point2D const z_pt(abs_x, abs_y - DepthBuffer->Bounds.Y);
	Point2D const a_pt(abs_x, abs_y - AlphaBuffer->Bounds.Y);
	int const warp = ((a_pt.Y ^ a_pt.X) & 1) | ((a_pt.Y & 1) << 1);

	int current_z = 0;
	int z_fraction = 0;
	if (grad.IsTopDown) {
		current_z = static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(z_pt.Y));
		current_z += zdepth;
		current_z = (current_z / grad.LineIncrement) * grad.LineIncrement;
	} else {
		current_z = static_cast<unsigned short>(
			DepthBuffer->Get_Scroll_Delta(dcliprect.Y + drect.Y + drect.Height - 1 - DepthBuffer->Bounds.Y));
		current_z += zdepth;
		current_z = (current_z / z_step_ratio) * z_step_ratio;
		current_z -= drect.Height / z_step_ratio;
		z_fraction = z_step_num - (drect.Height % z_step_ratio);
		if (z_fraction == z_step_num) {
			z_fraction = 0;
			current_z += grad.WrapIncrement;
		}
	}

	bool const cross_band = is_predator && !Predator_Row_Safe(st.View, abs_x, width);
	int const remap_offset = st.Intern_Remap(remap);
	RenderCommand & cmd = st.Record_Command(RenderCmdKind::BitSprite, abs_y, abs_y + height, cross_band);
	cmd.KernelKind = static_cast<std::uint8_t>(Classify_Blit_Kernel(blitter));
	cmd.BitSprite.BlitterPtr = &blitter;
	cmd.BitSprite.SrcRow0 = nullptr;
	cmd.BitSprite.ArenaOffset = arena_offset;
	cmd.BitSprite.RemapOffset = remap_offset;
	cmd.BitSprite.AbsX = static_cast<std::int16_t>(abs_x);
	cmd.BitSprite.AbsY = static_cast<std::int16_t>(abs_y);
	cmd.BitSprite.Width = static_cast<std::int16_t>(width);
	cmd.BitSprite.Height = static_cast<std::int16_t>(height);
	cmd.BitSprite.SrcStride = copy_row_bytes;
	cmd.BitSprite.Row0Z = current_z;
	cmd.BitSprite.Row0ZFraction = static_cast<std::uint8_t>(z_fraction);
	cmd.BitSprite.ZGrad = static_cast<std::uint8_t>(zgrad);
	cmd.BitSprite.Row0Warp = static_cast<std::uint8_t>(warp);
	cmd.BitSprite.Alpha = alpha;
	cmd.BitSprite.Tint = tint;
	return true;
}

bool MTRenderQueue::Can_Enqueue_Clipped_Sprite(
	Surface const & dest,
	Rect const & dcliprect_in,
	Rect const & ddrect,
	Rect const & scliprect,
	Rect const & ssrect,
	bool check_zero_z_limit)
{
	if (!Is_Recording(&dest)) {
		return false;
	}
	MTRenderState const & st = State();
	Rect const dcliprect = st.Normalize_Surface_Rect(dcliprect_in);
	Rect drect = ddrect;
	Rect srect = ssrect;
	if (!drect.Is_Valid() || !dcliprect.Is_Valid() || !srect.Is_Valid() || !scliprect.Is_Valid()) {
		return true;
	}
	if (!Blit_Clip(drect, dcliprect, srect, scliprect)) {
		return true;
	}
	int const abs_x = dcliprect.X + drect.X;
	int const abs_y = dcliprect.Y + drect.Y;
	int const height = std::min(srect.Height, drect.Height);
	int const width = srect.Width;
	if (height <= 0 || width <= 0) {
		return true;
	}
	if (check_zero_z_limit && width > static_cast<int>(sizeof(kZeroZShape))) {
		return false;
	}
	if (abs_x < st.Viewport.X || abs_y < st.Viewport.Y
		|| (abs_x + width) > (st.Viewport.X + st.Viewport.Width)
		|| (abs_y + height) > (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}
	if (!check_zero_z_limit && drect.Width * st.View.TargetBpp == st.View.TargetPitch && st.View.TargetPitch == 256) {
		return false;
	}
	return true;
}

bool MTRenderQueue::Try_Enqueue_Voxel_Composite(
	Surface & dest,
	Rect const & dcliprect_in,
	Rect const & ddrect,
	Rect const & ssrect,
	StaticBufferClass::Entry const * const * parts,
	int part_count,
	ConvertClass const & eight_bit_convert,
	ConvertClass const & target_convert,
	Blitter const & blitter,
	int zdepth,
	ZGradientType zgrad,
	int alpha,
	unsigned short tint,
	bool is_predator)
{
	if (!Is_Recording(&dest) || parts == nullptr || part_count <= 0 || part_count > 3
		|| eight_bit_convert.Bytes_Per_Pixel() != 1
		|| zgrad < ZGRAD_FIRST || zgrad >= ZGRAD_COUNT) {
		return false;
	}
	auto const * xlat8 = static_cast<unsigned char const *>(eight_bit_convert.Get_Translate_Table());
	if (xlat8 == nullptr) {
		return false;
	}

	MTRenderState & st = State();
	Rect const dcliprect = st.Normalize_Surface_Rect(dcliprect_in);
	Rect drect = ddrect;
	Rect srect = ssrect;
	Rect const scliprect(0, 0, 256, 256);
	if (!drect.Is_Valid() || !dcliprect.Is_Valid() || !srect.Is_Valid()) {
		return true;
	}
	if (!Blit_Clip(drect, dcliprect, srect, scliprect)) {
		return true;
	}

	int const abs_x = dcliprect.X + drect.X;
	int const abs_y = dcliprect.Y + drect.Y;
	int const height = std::min(srect.Height, drect.Height);
	int const width = srect.Width;
	if (height <= 0 || width <= 0) {
		return true;
	}
	if (width > 256 || abs_x < st.Viewport.X || abs_y < st.Viewport.Y
		|| (abs_x + width) > (st.Viewport.X + st.Viewport.Width)
		|| (abs_y + height) > (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}
	if (drect.Width * st.View.TargetBpp == st.View.TargetPitch && st.View.TargetPitch == 256) {
		return false;
	}

	VoxelCompositePart cmd_parts[3]{};
	try {
		if (!st.Reserve_Pose_Capacity(part_count)) {
			return false;
		}
		struct MultipartScope {
			bool & Flag;
			~MultipartScope() { Flag = false; }
		} scope{st.ResolvingMultipart};
		st.ResolvingMultipart = true;
		for (int p = 0; p < part_count; ++p) {
			StaticBufferClass::Entry const * const e = parts[p];
			if (e == nullptr || e->Data == nullptr || e->Width == 0 || e->Height == 0
				|| e->Width > 256u || e->Height > 256u) {
				return false;
			}
			std::uint16_t const pose_idx = st.Find_Or_Create_Pose(e->Data, e->Width, e->Height, xlat8);
			if (pose_idx == POSE_SLOT_EMPTY || !st.Ensure_Pose_Opaque_Spans(pose_idx)) {
				return false;
			}
			cmd_parts[p].PoseIndex = pose_idx;
			cmd_parts[p].CompX = static_cast<std::int16_t>(128 + e->X);
			cmd_parts[p].CompY = static_cast<std::int16_t>(128 + e->Y);
		}
	} catch (std::bad_alloc const &) {
		return false;
	}

	ZGradStruct const & grad = ZGradients[zgrad];
	int const z_step_den = grad.StepDenominator;
	int const z_step_num = grad.StepNumerator;
	int const z_step_ratio = z_step_num / z_step_den;
	Point2D const z_pt(abs_x, abs_y - DepthBuffer->Bounds.Y);
	Point2D const a_pt(abs_x, abs_y - AlphaBuffer->Bounds.Y);
	int const warp = ((a_pt.Y ^ a_pt.X) & 1) | ((a_pt.Y & 1) << 1);

	int current_z = 0;
	int z_fraction = 0;
	if (grad.IsTopDown) {
		current_z = static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(z_pt.Y));
		current_z += zdepth;
		current_z = (current_z / grad.LineIncrement) * grad.LineIncrement;
	} else {
		current_z = static_cast<unsigned short>(
			DepthBuffer->Get_Scroll_Delta(dcliprect.Y + drect.Y + drect.Height - 1 - DepthBuffer->Bounds.Y));
		current_z += zdepth;
		current_z = (current_z / z_step_ratio) * z_step_ratio;
		current_z -= drect.Height / z_step_ratio;
		z_fraction = z_step_num - (drect.Height % z_step_ratio);
		if (z_fraction == z_step_num) {
			z_fraction = 0;
			current_z += grad.WrapIncrement;
		}
	}

	st.HasVoxelCacheRefs = true;
	bool const cross_band = is_predator && !Predator_Row_Safe(st.View, abs_x, width);
	RenderCommand & cmd = st.Record_Command(RenderCmdKind::VoxelComposite, abs_y, abs_y + height, cross_band);
	cmd.KernelKind = static_cast<std::uint8_t>(Classify_Blit_Kernel(blitter, &target_convert));
	cmd.VoxelComposite.BlitterPtr = &blitter;
	cmd.VoxelComposite.Row0Z = current_z;
	cmd.VoxelComposite.Alpha = alpha;
	cmd.VoxelComposite.AbsX = static_cast<std::int16_t>(abs_x);
	cmd.VoxelComposite.AbsY = static_cast<std::int16_t>(abs_y);
	cmd.VoxelComposite.Width = static_cast<std::int16_t>(width);
	cmd.VoxelComposite.Height = static_cast<std::int16_t>(height);
	cmd.VoxelComposite.SrcX = static_cast<std::int16_t>(srect.X);
	cmd.VoxelComposite.SrcY = static_cast<std::int16_t>(srect.Y);
	for (int p = 0; p < part_count; ++p) {
		cmd.VoxelComposite.Parts[p] = cmd_parts[p];
	}
	cmd.VoxelComposite.Tint = tint;
	cmd.VoxelComposite.Row0ZFraction = static_cast<std::uint8_t>(z_fraction);
	cmd.VoxelComposite.ZGrad = static_cast<std::uint8_t>(zgrad);
	cmd.VoxelComposite.Row0Warp = static_cast<std::uint8_t>(warp);
	cmd.VoxelComposite.PartCount = static_cast<std::uint8_t>(part_count);
	return true;
}

bool MTRenderQueue::Try_Enqueue_Rle_Blit(
	Surface & dest,
	Rect const & dcliprect_in,
	Rect const & ddrect,
	void const * rle_pixels,
	Rect const & scliprect,
	Rect const & ssrect,
	RLEBlitter const & blitter,
	int zdepth,
	ZGradientType zgrad,
	int alpha,
	unsigned short tint,
	bool is_predator,
	bool from_voxel_cache,
	ConvertClass const * convert_hint)
{
	if (!Is_Recording(&dest) || rle_pixels == nullptr || zgrad < ZGRAD_FIRST || zgrad >= ZGRAD_COUNT) {
		return false;
	}

	MTRenderState & st = State();
	Rect const dcliprect = st.Normalize_Surface_Rect(dcliprect_in);
	Rect drect = ddrect;
	Rect srect = ssrect;
	if (!drect.Is_Valid() || !dcliprect.Is_Valid() || !srect.Is_Valid() || !scliprect.Is_Valid()) {
		return true;
	}
	if (!Blit_Clip(drect, dcliprect, srect, scliprect)) {
		return true;
	}

	int const abs_x = dcliprect.X + drect.X;
	int const abs_y = dcliprect.Y + drect.Y;
	int const height = std::min(srect.Height, drect.Height);
	int const width = srect.Width;
	if (height <= 0 || width <= 0) {
		return true;
	}
	if (width > static_cast<int>(sizeof(kZeroZShape))) {
		return false;
	}
	if (abs_x < st.Viewport.X || abs_y < st.Viewport.Y
		|| (abs_x + width) > (st.Viewport.X + st.Viewport.Width)
		|| (abs_y + height) > (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}

	int const leftmargin = srect.X - scliprect.X;
	if (leftmargin < -32768 || leftmargin > 32767) {
		return false;
	}

	ZGradStruct const & grad = ZGradients[zgrad];
	int const z_step_den = grad.StepDenominator;
	int const z_step_num = grad.StepNumerator;
	int const z_step_ratio = z_step_num / z_step_den;
	Point2D const z_pt(abs_x, abs_y - DepthBuffer->Bounds.Y);
	Point2D const a_pt(abs_x, abs_y - AlphaBuffer->Bounds.Y);
	int warp = ((a_pt.Y ^ a_pt.X) & 1) | ((a_pt.Y & 1) << 1);

	int const topmargin = std::max(0, srect.Y - scliprect.Y);
	int current_z = 0;
	int z_fraction = 0;
	if (grad.IsTopDown) {
		current_z = static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(z_pt.Y));
		current_z += zdepth;
		current_z = (current_z / grad.LineIncrement) * grad.LineIncrement;
	} else {
		current_z = static_cast<unsigned short>(
			DepthBuffer->Get_Scroll_Delta(dcliprect.Y + ddrect.Y + ddrect.Height - 1 - DepthBuffer->Bounds.Y));
		current_z += zdepth;
		current_z = (current_z / z_step_ratio) * z_step_ratio;
		int const zy = ddrect.Y + ddrect.Height - drect.Y;
		current_z -= zy / z_step_ratio;
		z_fraction = z_step_num - (zy % z_step_ratio);
		if (z_fraction == z_step_num) {
			z_fraction = 0;
			current_z += grad.WrapIncrement;
		}
	}

	unsigned char const * sbuffer = static_cast<unsigned char const *>(rle_pixels);
	std::uint32_t rows_base = POSE_NONE_U32;
	std::uint8_t extra_cmd_flags = 0;
	warp ^= (topmargin & 1) * 3;
	if (from_voxel_cache && st.AsyncCaptureArmed) {
		st.Sync_Pose_Cache_Epoch();
		std::uint32_t const ptr = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(rle_pixels));
		std::uint32_t const hash = (ptr * 0x9E3779B1u) ^ (topmargin * 0x85EBCA6Bu) ^ (height * 0xC2B2AE35u);
		auto & slot = st.RleArenaDedup[hash >> 24];
		if (slot.Stamp == st.RleArenaDedupStamp && slot.KeyPtr == rle_pixels
			&& slot.TopMargin == topmargin && slot.Height == height) {
			rows_base = slot.ArenaOffset;
		} else {
			for (int i = 0; i < topmargin; ++i) {
				sbuffer += Rle_Row_Size(sbuffer);
			}
			unsigned char const * end_ptr = sbuffer;
			for (int r = 0; r < height; ++r) {
				end_ptr += Rle_Row_Size(end_ptr);
			}
			std::size_t const slice_bytes = static_cast<std::size_t>(end_ptr - sbuffer);
			try {
				std::size_t const arena_off = st.Allocate_Scratch(slice_bytes);
				if (arena_off > 0xFFFFFFFFu) {
					return false;
				}
				std::memcpy(st.ScratchArena.data() + arena_off, sbuffer, slice_bytes);
				rows_base = static_cast<std::uint32_t>(arena_off);
			} catch (std::bad_alloc const &) {
				return false;
			}
			if (topmargin <= 65535 && height <= 65535) {
				slot = {st.RleArenaDedupStamp, rle_pixels, static_cast<std::uint16_t>(topmargin),
					static_cast<std::uint16_t>(height), rows_base};
			}
		}
		sbuffer = nullptr;
		extra_cmd_flags = CMD_FLAG_RLE_ARENA;
	} else if (from_voxel_cache && topmargin <= scliprect.Height - height) {
		try {
			std::uint16_t const pose_idx = st.Find_Or_Create_Pose(sbuffer, scliprect.Width, scliprect.Height, nullptr);
			if (pose_idx != POSE_SLOT_EMPTY) {
				rows_base = st.Ensure_Pose_Row_Offsets(pose_idx) + static_cast<std::uint32_t>(topmargin);
			} else {
				for (int i = 0; i < topmargin; ++i) {
					sbuffer += Rle_Row_Size(sbuffer);
				}
			}
		} catch (std::bad_alloc const &) {
			return false;
		}
		st.HasVoxelCacheRefs = true;
	} else {
		for (int i = 0; i < topmargin; ++i) {
			sbuffer += Rle_Row_Size(sbuffer);
		}
		st.HasVoxelCacheRefs |= from_voxel_cache;
	}

	bool const cross_band = is_predator && !Predator_Row_Safe(st.View, abs_x, width);
	RenderCommand & cmd = st.Record_Command(RenderCmdKind::RleSprite, abs_y, abs_y + height, cross_band);
	cmd.KernelKind = static_cast<std::uint8_t>(Classify_Rle_Kernel(blitter, convert_hint));
	cmd.CmdFlags = static_cast<std::uint8_t>(
		extra_cmd_flags | ((static_cast<unsigned int>(warp) & CMD_WARP_MASK) << CMD_WARP_SHIFT));
	cmd.RleSprite.BlitterPtr = &blitter;
	cmd.RleSprite.Row0Src = sbuffer;
	cmd.RleSprite.PoseRowsBase = rows_base;
	cmd.RleSprite.RemapOffset = -1;
	cmd.RleSprite.ZShapeRow0 = nullptr;
	cmd.RleSprite.AbsX = static_cast<std::int16_t>(abs_x);
	cmd.RleSprite.AbsY = static_cast<std::int16_t>(abs_y);
	cmd.RleSprite.Width = static_cast<std::int16_t>(width);
	cmd.RleSprite.Height = static_cast<std::int16_t>(height);
	cmd.RleSprite.LeftMargin = static_cast<std::int16_t>(leftmargin);
	cmd.RleSprite.Row0Z = current_z;
	cmd.RleSprite.Row0ZFraction = static_cast<std::uint8_t>(z_fraction);
	cmd.RleSprite.ZGrad = static_cast<std::uint8_t>(zgrad);
	cmd.RleSprite.ZShapeStride = 0;
	cmd.RleSprite.Alpha = alpha;
	cmd.RleSprite.Tint = tint;
	return true;
}

void MTRenderQueue::Flush_For_Voxel_Cache_Reset(void)
{
	if (MTRuntime::Is_Current_Thread_Sim_Role()) {
		return;
	}
	MTRenderState & st = State();
	if (!st.Recording) {
		st.Clear_All_Pose_Storage();
		return;
	}
	if (!g_LocalIsPassOwner) {
		return;
	}
	if (st.HasVoxelCacheRefs && !st.Commands.empty()) {
		MTStageProf::Add_Counter(MTProfCounter::OptAAbortVoxelReset);
		if (MTStageProf::Enabled()) MTStageProf::Record_Mid_Flush_Caller();
		Flush_Internal(st, true);
		st.StatVoxelCacheResetFlushes.fetch_add(1, std::memory_order_relaxed);
	}
	st.Clear_All_Pose_Storage();
}

MTRenderCheckpoint MTRenderQueue::Save_Checkpoint(void)
{
	if (!g_LocalIsPassOwner) {
		return {0u, false};
	}
	MTRenderState const & st = State();
	return {st.Commands.size(), st.HasVoxelCacheRefs};
}

void MTRenderQueue::Rollback_Checkpoint(MTRenderCheckpoint const & cp)
{
	if (!g_LocalIsPassOwner || MTRuntime::In_Parallel_Region()) {
		return;
	}
	MTRenderState & st = State();
	if (!st.Recording) {
		return;
	}
	st.Rollback_Commands_From(cp.CommandCount, cp.HasVoxelCacheRefs);
}

bool MTRenderQueue::Try_Blit_Cached_Voxel_Color(Surface & dest, Rect const & clip, Rect const & destination,
	unsigned char const * packed, ConvertClass const & convert, RLEBlitter const & blitter)
{
	if (!g_LocalIsPassOwner || MTRuntime::In_Parallel_Region()) {
		return false;
	}
	MTRenderState & st = State();
	if (!st.Recording || &dest == st.TargetSurface || packed == nullptr || convert.Bytes_Per_Pixel() != 1
		|| !convert.Is_Normal_RLE_Blitter(&blitter) || dest.Bytes_Per_Pixel() != 1) {
		return false;
	}
	Rect draw = destination;
	Rect const bounds(0, 0, draw.Width, draw.Height);
	Rect source = bounds;
	if (!Blit_Clip(draw, clip, source, bounds)) {
		return true;
	}
	if (bounds.Width > 256 || bounds.Height > 256) {
		return false;
	}
	auto const * table = static_cast<unsigned char const *>(convert.Get_Translate_Table());
	if (table == nullptr) {
		return false;
	}

	std::uint16_t pose_idx;
	try {
		pose_idx = st.Find_Or_Create_Pose(packed, bounds.Width, bounds.Height, table);
		if (pose_idx == POSE_SLOT_EMPTY || !st.Ensure_Pose_Opaque_Spans(pose_idx)) {
			return false;
		}
	} catch (std::bad_alloc const &) {
		return false;
	}

	auto * out = static_cast<unsigned char *>(dest.Lock(clip.Top_Left() + draw.Top_Left()));
	if (out == nullptr) {
		return true;
	}

	int const stride = dest.Stride();
	int const height = std::min(source.Height, draw.Height);
	int const width = source.Width;
	PoseEntry const & pose = st.PoseEntries[pose_idx];
	PoseSpanRow const * const span_rows = st.PoseSpanRows.data() + pose.SpanRowsBase + source.Y;
	std::uint8_t const * const span_data = st.PoseSpanData.data();

	for (int y = 0; y < height; ++y) {
		PoseSpanRow const & srow = span_rows[y];
		std::uint8_t const * ptr = span_data + srow.DataBegin;
		std::uint8_t const * const end = span_data + srow.DataEnd;
		while (ptr < end) {
			int const sx = ptr[0];
			int const slen = ptr[1];
			std::uint8_t const * const spx = ptr + 2;
			ptr = spx + slen;

			int dst_x0 = sx - source.X;
			if (dst_x0 >= width) {
				break;
			}
			int dst_x1 = dst_x0 + slen;
			if (dst_x1 <= 0) {
				continue;
			}
			int skip_left = 0;
			if (dst_x0 < 0) {
				skip_left = -dst_x0;
				dst_x0 = 0;
			}
			if (dst_x1 > width) {
				dst_x1 = width;
			}
			std::memcpy(out + dst_x0, spx + skip_left, static_cast<std::size_t>(dst_x1 - dst_x0));
		}
		out += stride;
	}
	dest.Unlock();
	return true;
}

bool MTRenderQueue::Try_Enqueue_Depth_Alpha_Pixel(
	Surface & surface,
	Rect const & cliprect_in,
	Point2D const & pixel_in,
	int zdepth,
	int red,
	int green,
	int blue)
{
	if (!Is_Recording(&surface)) {
		return false;
	}
	MTRenderState & st = State();
	Rect const cliprect = st.Normalize_Surface_Rect(cliprect_in);
	Point2D const pixel = (cliprect.X != cliprect_in.X || cliprect.Y != cliprect_in.Y)
		? st.Normalize_Surface_Point(pixel_in)
		: pixel_in;
	if (!cliprect.Is_Point_Within(pixel)) {
		return true;
	}
	if (!st.Viewport.Is_Point_Within(pixel)) {
		return false;
	}

	RenderCommand & cmd = st.Record_Command(RenderCmdKind::DepthAlphaPixel, pixel.Y, pixel.Y + 1);
	cmd.DepthAlphaPixel.X = pixel.X;
	cmd.DepthAlphaPixel.Y = pixel.Y;
	cmd.DepthAlphaPixel.ZDepth = zdepth;
	cmd.DepthAlphaPixel.Red = red;
	cmd.DepthAlphaPixel.Green = green;
	cmd.DepthAlphaPixel.Blue = blue;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Depth_Shaded_Line(
	Surface & surface,
	Rect const & cliprect_in,
	Point2D const & startpoint,
	Point2D const & endpoint,
	unsigned color,
	int start_depth,
	int end_depth,
	bool write_depth)
{
	if (!Is_Recording(&surface)) {
		return false;
	}

	MTRenderState & st = State();
	Rect const cliprect = st.Normalize_Surface_Rect(cliprect_in);
	Rect const clipped_rect = Intersect(cliprect, surface.Get_Rect());
	if (clipped_rect.Width == 0 && clipped_rect.Height == 0) {
		return true;
	}

	Point2D start = Bias_To(startpoint, clipped_rect);
	Point2D end = Bias_To(endpoint, clipped_rect);
	int zfirst = start_depth;
	int zlast = end_depth;
	if (start.X > end.X) {
		std::swap(start, end);
		zfirst = end_depth;
		zlast = start_depth;
	}

	Point2D const unclipped = end;
	int const px = start.X;
	int const py = start.Y;
	if (!Clip_Line_To_Rect(start, end, clipped_rect)) {
		return true;
	}

	int zend = zlast;
	int zstart = zfirst;
	if (end.X != unclipped.X || end.Y != unclipped.Y) {
		Point2D const cp(px - end.X, py - end.Y);
		int const clipped = static_cast<int>(fastmath::sqrt(
			static_cast<double>(cp.Y) * static_cast<double>(cp.Y)
			+ static_cast<double>(cp.X) * static_cast<double>(cp.X)));
		Point2D const fp(px - unclipped.X, py - unclipped.Y);
		int const full = static_cast<int>(fastmath::sqrt(
			static_cast<double>(fp.Y) * static_cast<double>(fp.Y)
			+ static_cast<double>(fp.X) * static_cast<double>(fp.X)));
		int const amount = std::abs(static_cast<int>(
			static_cast<double>(clipped) / static_cast<double>(full) * static_cast<double>(zfirst - zlast)));
		zend = (zfirst < zlast) ? (zfirst + amount) : (zfirst - amount);
	}
	if (start.X != px || start.Y != py) {
		Point2D const cp(start.X - unclipped.X, start.Y - unclipped.Y);
		int const clipped = static_cast<int>(fastmath::sqrt(
			static_cast<double>(cp.Y) * static_cast<double>(cp.Y)
			+ static_cast<double>(cp.X) * static_cast<double>(cp.X)));
		Point2D const fp(px - unclipped.X, py - unclipped.Y);
		int const full = static_cast<int>(fastmath::sqrt(
			static_cast<double>(fp.Y) * static_cast<double>(fp.Y)
			+ static_cast<double>(fp.X) * static_cast<double>(fp.X)));
		int const amount = std::abs(static_cast<int>(
			static_cast<double>(clipped) / static_cast<double>(full) * static_cast<double>(zfirst - zlast)));
		zstart = (zlast > zfirst) ? (zlast - amount) : (zlast + amount);
	}

	int const min_x = std::min(start.X, end.X);
	int const max_x = std::max(start.X, end.X);
	int const min_y = std::min(start.Y, end.Y);
	int const max_y = std::max(start.Y, end.Y);
	if (min_x < st.Viewport.X || max_x >= (st.Viewport.X + st.Viewport.Width)
		|| min_y < st.Viewport.Y || max_y >= (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}

	RenderCommand & cmd = st.Record_Command(RenderCmdKind::DepthShadedLine, min_y, max_y + 1);
	cmd.DepthShadedLine.StartX = start.X;
	cmd.DepthShadedLine.StartY = start.Y;
	cmd.DepthShadedLine.EndX = end.X;
	cmd.DepthShadedLine.EndY = end.Y;
	cmd.DepthShadedLine.ZStart = zstart;
	cmd.DepthShadedLine.ZEnd = zend;
	cmd.DepthShadedLine.InitialZ = static_cast<unsigned short>(
		zstart + static_cast<short>(DepthBuffer->Get_Scroll_Delta(start.Y + clipped_rect.Y - DepthBuffer->Get_Bounds().Y)));
	cmd.DepthShadedLine.Color = static_cast<unsigned short>(color);
	cmd.DepthShadedLine.WriteDepth = write_depth;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Depth_Antialiased_Line(
	Surface & surface,
	Rect const & cliprect_in,
	Point2D const & startpoint,
	Point2D const & endpoint,
	RGBClass const & color,
	int start_depth,
	int end_depth,
	bool write_depth,
	bool blend_red,
	bool blend_green,
	bool blend_blue,
	float intensity)
{
	if (!Is_Recording(&surface)) {
		return false;
	}
	MTRenderState & st = State();
	Rect const cliprect = st.Normalize_Surface_Rect(cliprect_in);
	RenderCommand & cmd = st.Record_Command(RenderCmdKind::DepthAntialiasedLine, st.Viewport.Y, st.Viewport.Y + st.Viewport.Height, true);
	cmd.DepthAntialiasedLine.ClipX = cliprect.X;
	cmd.DepthAntialiasedLine.ClipY = cliprect.Y;
	cmd.DepthAntialiasedLine.ClipW = cliprect.Width;
	cmd.DepthAntialiasedLine.ClipH = cliprect.Height;
	cmd.DepthAntialiasedLine.StartX = startpoint.X;
	cmd.DepthAntialiasedLine.StartY = startpoint.Y;
	cmd.DepthAntialiasedLine.EndX = endpoint.X;
	cmd.DepthAntialiasedLine.EndY = endpoint.Y;
	cmd.DepthAntialiasedLine.StartDepth = start_depth;
	cmd.DepthAntialiasedLine.EndDepth = end_depth;
	cmd.DepthAntialiasedLine.Intensity = intensity;
	cmd.DepthAntialiasedLine.Red = color.Get_Red();
	cmd.DepthAntialiasedLine.Green = color.Get_Green();
	cmd.DepthAntialiasedLine.Blue = color.Get_Blue();
	cmd.DepthAntialiasedLine.WriteDepth = write_depth;
	cmd.DepthAntialiasedLine.BlendRed = blend_red;
	cmd.DepthAntialiasedLine.BlendGreen = blend_green;
	cmd.DepthAntialiasedLine.BlendBlue = blend_blue;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Fill_Rect(
	Surface & surface,
	Rect const & rect,
	unsigned short color)
{
	if (!Is_Recording(&surface)) {
		return false;
	}
	MTRenderState & st = State();
	Rect const clipped = Intersect(rect, surface.Get_Rect());
	if (!clipped.Is_Valid()) {
		return true;
	}
	if (clipped.X < st.Viewport.X || clipped.Y < st.Viewport.Y
		|| (clipped.X + clipped.Width) > (st.Viewport.X + st.Viewport.Width)
		|| (clipped.Y + clipped.Height) > (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}

	RenderCommand & cmd = st.Record_Command(RenderCmdKind::FillRect, clipped.Y, clipped.Y + clipped.Height);
	cmd.FillRect.X = clipped.X;
	cmd.FillRect.Y = clipped.Y;
	cmd.FillRect.Width = clipped.Width;
	cmd.FillRect.Height = clipped.Height;
	cmd.FillRect.Color = color;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Dashed_Line(
	Surface & surface,
	Point2D const & startpoint,
	Point2D const & endpoint,
	unsigned short color,
	bool const pattern[16],
	int offset)
{
	if (!Is_Recording(&surface) || pattern == nullptr) {
		return false;
	}

	MTRenderState & st = State();
	Point2D start = st.Normalize_Surface_Point(startpoint);
	Point2D end = st.Normalize_Surface_Point(endpoint);
	int initial_offset = 1;
	if (start.X > end.X) {
		std::swap(start, end);
		int norm = std::abs(start.X - end.X);
		if (norm < std::abs(start.Y - end.Y) + 1) {
			norm = std::abs(start.Y - end.Y) + 1;
		}
		offset = (offset + norm) % 16;
		initial_offset = -1;
	}

	int const min_x = std::min(start.X, end.X);
	int const max_x = std::max(start.X, end.X);
	int const min_y = std::min(start.Y, end.Y);
	int const max_y = std::max(start.Y, end.Y);
	if (min_x < st.Viewport.X || max_x >= (st.Viewport.X + st.Viewport.Width)
		|| min_y < st.Viewport.Y || max_y >= (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}

	std::uint16_t mask = 0;
	for (int i = 0; i < 16; ++i) {
		if (pattern[i]) {
			mask = static_cast<std::uint16_t>(mask | (1u << i));
		}
	}

	RenderCommand & cmd = st.Record_Command(RenderCmdKind::DashedLine, min_y, max_y + 1);
	cmd.DashedLine.StartX = start.X;
	cmd.DashedLine.StartY = start.Y;
	cmd.DashedLine.EndX = end.X;
	cmd.DashedLine.EndY = end.Y;
	cmd.DashedLine.Offset = offset;
	cmd.DashedLine.InitialOffset = initial_offset;
	cmd.DashedLine.Color = color;
	cmd.DashedLine.PatternMask = mask;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Ellipse(
	Surface & surface,
	Point2D point,
	int radx,
	int rady,
	Rect const & cliprect_in,
	unsigned short color)
{
	if (!Is_Recording(&surface) || radx <= 0 || rady <= 0) {
		return false;
	}
	MTRenderState & st = State();
	Rect const cliprect = st.Normalize_Surface_Rect(cliprect_in);
	if (cliprect.X != cliprect_in.X || cliprect.Y != cliprect_in.Y) {
		point = st.Normalize_Surface_Point(point);
	}
	if (cliprect.X < st.Viewport.X || cliprect.Y < st.Viewport.Y
		|| (cliprect.X + cliprect.Width) > (st.Viewport.X + st.Viewport.Width)
		|| (cliprect.Y + cliprect.Height) > (st.Viewport.Y + st.Viewport.Height)) {
		return false;
	}
	int const y0 = std::max(cliprect.Y, point.Y - rady);
	int const y1 = std::min(cliprect.Y + cliprect.Height, point.Y + rady + 1);
	if (y0 >= y1) {
		return true;
	}

	RenderCommand & cmd = st.Record_Command(RenderCmdKind::Ellipse, y0, y1);
	cmd.Ellipse.CenterX = point.X;
	cmd.Ellipse.CenterY = point.Y;
	cmd.Ellipse.RadX = radx;
	cmd.Ellipse.RadY = rady;
	cmd.Ellipse.ClipX = cliprect.X;
	cmd.Ellipse.ClipY = cliprect.Y;
	cmd.Ellipse.ClipW = cliprect.Width;
	cmd.Ellipse.ClipH = cliprect.Height;
	cmd.Ellipse.Color = color;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Wave_Laser(
	Surface & surface,
	Rect const & cliprect_in,
	Point2D const * spans,
	int span_count,
	int start_y,
	int end_y,
	int xoff,
	int zpix,
	int laser_ec,
	int tactical_y)
{
	if (!Is_Recording(&surface)) {
		return false;
	}
	if (spans == nullptr || span_count <= 0 || end_y < start_y) {
		return true;
	}
	MTRenderState & st = State();
	Rect const cliprect = st.Normalize_Surface_Rect(cliprect_in);
	if (cliprect.X != cliprect_in.X) {
		xoff -= st.SurfaceOriginX;
	}
	if (cliprect.Y != cliprect_in.Y) {
		start_y -= st.SurfaceOriginY;
		end_y -= st.SurfaceOriginY;
		tactical_y -= st.SurfaceOriginY;
	}

	std::uintptr_t zoff = 0;
	{
		InternalLockScope guard;
		zoff = DepthBuffer->Get_Buffer_Offset(Point2D(0, start_y - tactical_y));
	}
	bool const z_unwrapped = (zoff + static_cast<unsigned int>(
		2 * (surface.Get_Width() + (end_y - start_y + 1) * static_cast<int>(DepthBuffer->Get_Buffer_Width())))
		< DepthBuffer->Get_Buffer_End());

	int const top = z_unwrapped ? cliprect.Y : (cliprect.Y + 2);
	int const bottom = z_unwrapped ? (cliprect.Y + cliprect.Height) : (cliprect.Y + cliprect.Height - 2);
	int const left = z_unwrapped ? cliprect.X : (cliprect.X + 2);
	int const right = z_unwrapped ? (cliprect.X + cliprect.Width) : (cliprect.X + cliprect.Width - 2);

	int const y_lo = std::max(start_y, top);
	int const y_hi = std::min(end_y, bottom);
	if (y_lo > y_hi) {
		return true;
	}
	if ((y_hi - start_y) >= span_count) {
		return false;
	}

	int active_y0 = y_hi + 1;
	int active_y1 = y_lo;
	for (int y = y_lo; y <= y_hi; ++y) {
		Point2D const & sp = spans[y - start_y];
		int const xs = std::max(sp.X + xoff, left);
		int const xe = std::min(sp.Y + xoff, right);
		if (xs <= xe) {
			if (xs < st.Viewport.X || xe >= (st.Viewport.X + st.Viewport.Width)
				|| y < st.Viewport.Y || y >= (st.Viewport.Y + st.Viewport.Height)
				|| (y - tactical_y) < 0 || (y - tactical_y) >= st.View.ZHeight) {
				return false;
			}
			active_y0 = std::min(active_y0, y);
			active_y1 = std::max(active_y1, y + 1);
		}
	}
	if (active_y0 >= active_y1) {
		return true;
	}

	std::size_t const span_bytes = static_cast<std::size_t>(span_count) * sizeof(Point2D);
	int const arena_offset = static_cast<int>(st.Allocate_Scratch(span_bytes));
	std::memcpy(st.ScratchArena.data() + static_cast<std::size_t>(arena_offset), spans, span_bytes);

	RenderCommand & cmd = st.Record_Command(RenderCmdKind::WaveLaser, active_y0, active_y1);
	cmd.WaveLaser.ArenaOffset = arena_offset;
	cmd.WaveLaser.SpanCount = span_count;
	cmd.WaveLaser.StartY = start_y;
	cmd.WaveLaser.EndY = end_y;
	cmd.WaveLaser.ClipX = cliprect.X;
	cmd.WaveLaser.ClipY = cliprect.Y;
	cmd.WaveLaser.ClipW = cliprect.Width;
	cmd.WaveLaser.ClipH = cliprect.Height;
	cmd.WaveLaser.XOff = xoff;
	cmd.WaveLaser.TacticalY = tactical_y;
	cmd.WaveLaser.LaserEC = laser_ec;
	cmd.WaveLaser.Row0Depth = static_cast<unsigned short>(
		static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(start_y)) - static_cast<unsigned short>(zpix) - 2);
	cmd.WaveLaser.ZUnwrapped = z_unwrapped;
	return true;
}

bool MTRenderQueue::Try_Enqueue_Wave_Distort(
	Surface & surface,
	Rect const & cliprect_in,
	Point2D const * spans,
	int span_count,
	int start_y,
	int end_y,
	int xoff,
	int yoff,
	int zpix,
	int direction,
	int wave_ec,
	Point2D const & wave_start_middle,
	int const intensity_offsets[13],
	bool is_magnetic,
	int tactical_y)
{
	if (!Is_Recording(&surface) || intensity_offsets == nullptr) {
		return false;
	}
	if (spans == nullptr || span_count <= 0 || end_y < start_y) {
		return true;
	}
	MTRenderState & st = State();
	Rect const cliprect = st.Normalize_Surface_Rect(cliprect_in);
	if (cliprect.X != cliprect_in.X) {
		xoff -= st.SurfaceOriginX;
	}
	if (cliprect.Y != cliprect_in.Y) {
		start_y -= st.SurfaceOriginY;
		end_y -= st.SurfaceOriginY;
		yoff -= st.SurfaceOriginY;
		tactical_y -= st.SurfaceOriginY;
	}

	std::uintptr_t zoff = 0;
	{
		InternalLockScope guard;
		zoff = DepthBuffer->Get_Buffer_Offset(Point2D(0, start_y - tactical_y));
	}
	bool const z_unwrapped = (zoff + static_cast<unsigned int>(
		2 * (surface.Get_Width() + static_cast<int>(DepthBuffer->Get_Buffer_Width()) * (end_y - start_y + 1)))
		< DepthBuffer->Get_Buffer_End());

	int const top = z_unwrapped ? (cliprect.Y + 3) : (cliprect.Y + 2);
	int const bottom = z_unwrapped ? (cliprect.Y + cliprect.Height - 3) : (cliprect.Y + cliprect.Height - 2);
	int const left = z_unwrapped ? (cliprect.X + 3) : (cliprect.X + 2);
	int const right = z_unwrapped ? (cliprect.X + cliprect.Width - 3) : (cliprect.X + cliprect.Width - 2);

	int const y_lo = std::max(start_y, top);
	int const y_hi = std::min(end_y, bottom);
	if (y_lo > y_hi) {
		return true;
	}
	if ((y_hi - start_y) >= span_count) {
		return false;
	}

	int active_y0 = y_hi + 1;
	int active_y1 = y_lo;
	int active_min_x = st.Viewport.X + st.Viewport.Width;
	int active_max_x = st.Viewport.X - 1;
	for (int y = y_lo; y <= y_hi; ++y) {
		Point2D const & sp = spans[y - start_y];
		int const xs = std::max(sp.X + xoff, left);
		int const xe = std::min(sp.Y + xoff, right);
		if (xs <= xe) {
			if (xs < st.Viewport.X || xe >= (st.Viewport.X + st.Viewport.Width)
				|| y < st.Viewport.Y || y >= (st.Viewport.Y + st.Viewport.Height)
				|| (y - tactical_y) < 0 || (y - tactical_y) >= st.View.ZHeight) {
				return false;
			}
			active_y0 = std::min(active_y0, y);
			active_y1 = std::max(active_y1, y + 1);
			active_min_x = std::min(active_min_x, xs);
			active_max_x = std::max(active_max_x, xe);
		}
	}
	if (active_y0 >= active_y1) {
		return true;
	}

	int min_off = 0;
	int max_off = 0;
	for (int k = 0; k < 13; ++k) {
		min_off = std::min(min_off, intensity_offsets[k]);
		max_off = std::max(max_off, intensity_offsets[k]);
	}
	bool const row_local = (direction == FACING_E || direction == FACING_W)
		&& st.View.TargetPitch > 0
		&& min_off >= -3 && max_off <= 3
		&& (active_min_x + min_off) >= 0
		&& (active_max_x + max_off + 1) * st.View.TargetBpp <= st.View.TargetPitch;

	if (start_y < -32768 || end_y > 32767
		|| cliprect.X < -32768 || cliprect.Y < -32768 || cliprect.Width > 32767 || cliprect.Height > 32767
		|| xoff < -32768 || xoff > 32767 || yoff < -32768 || yoff > 32767
		|| tactical_y < -32768 || tactical_y > 32767
		|| wave_start_middle.X < -32768 || wave_start_middle.X > 32767
		|| wave_start_middle.Y < -32768 || wave_start_middle.Y > 32767
		|| direction < 0 || direction > 255) {
		return false;
	}

	std::size_t const span_bytes = static_cast<std::size_t>(span_count) * sizeof(Point2D);
	std::size_t const off_bytes = sizeof(int) * 13u;
	int const arena_offset = static_cast<int>(st.Allocate_Scratch(span_bytes + off_bytes));
	int const offsets_arena_offset = arena_offset + static_cast<int>(span_bytes);
	std::memcpy(st.ScratchArena.data() + static_cast<std::size_t>(arena_offset), spans, span_bytes);
	std::memcpy(st.ScratchArena.data() + static_cast<std::size_t>(offsets_arena_offset), intensity_offsets, off_bytes);

	bool const top_down = (direction > FACING_NE && direction < FACING_W);
	unsigned short const start_zval = top_down
		? static_cast<unsigned short>(static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(zpix)) - static_cast<unsigned short>(start_y) - 2)
		: static_cast<unsigned short>(static_cast<unsigned short>(DepthBuffer->Get_Scroll_Delta(end_y)) - static_cast<unsigned short>(zpix) - 2);

	RenderCommand & cmd = st.Record_Command(RenderCmdKind::WaveDistort, active_y0, active_y1, !row_local);
	cmd.WaveDistort.ArenaOffset = arena_offset;
	cmd.WaveDistort.OffsetsArenaOffset = offsets_arena_offset;
	cmd.WaveDistort.SpanCount = span_count;
	cmd.WaveDistort.StartY = static_cast<std::int16_t>(start_y);
	cmd.WaveDistort.EndY = static_cast<std::int16_t>(end_y);
	cmd.WaveDistort.ClipX = static_cast<std::int16_t>(cliprect.X);
	cmd.WaveDistort.ClipY = static_cast<std::int16_t>(cliprect.Y);
	cmd.WaveDistort.ClipW = static_cast<std::int16_t>(cliprect.Width);
	cmd.WaveDistort.ClipH = static_cast<std::int16_t>(cliprect.Height);
	cmd.WaveDistort.SampleX0 = static_cast<std::int16_t>(cliprect.X);
	cmd.WaveDistort.SampleY0 = static_cast<std::int16_t>(cliprect.Y);
	cmd.WaveDistort.SampleX1 = static_cast<std::int16_t>(cliprect.X + cliprect.Width - 1);
	cmd.WaveDistort.SampleY1 = static_cast<std::int16_t>(cliprect.Y + cliprect.Height - 1);
	cmd.WaveDistort.XOff = static_cast<std::int16_t>(xoff);
	cmd.WaveDistort.YOff = static_cast<std::int16_t>(yoff);
	cmd.WaveDistort.TacticalY = static_cast<std::int16_t>(tactical_y);
	cmd.WaveDistort.WaveStartMiddleX = static_cast<std::int16_t>(wave_start_middle.X);
	cmd.WaveDistort.WaveStartMiddleY = static_cast<std::int16_t>(wave_start_middle.Y);
	cmd.WaveDistort.Direction = static_cast<std::uint8_t>(direction);
	cmd.WaveDistort.WaveEC = wave_ec;
	cmd.WaveDistort.StartZVal = start_zval;
	cmd.WaveDistort.ZUnwrapped = z_unwrapped;
	cmd.WaveDistort.IsMagnetic = is_magnetic;
	cmd.WaveDistort.PreInset = false;
	return true;
}

bool MTRenderQueue::Try_Parallel_Fill_Rect(
	Surface & surface,
	void * locked_top_left,
	int width,
	int height,
	int pitch,
	int bpp,
	int color)
{
	if (!MTRuntime::Is_Render_Pool_Active() || MTRuntime::In_Parallel_Region() || locked_top_left == nullptr) {
		return false;
	}
	if (MTRuntime::Render_Worker_Count() <= 1 || height < 32 || (width * height) < PARALLEL_FILL_MIN_PIXELS) {
		return false;
	}
	if (Should_Auto_Flush(&surface)) {
		Flush();
	}

	unsigned char * const base = static_cast<unsigned char *>(locked_top_left);
	if (bpp == 1) {
		MTRuntime::Render_Parallel_For(height, 32, [&](int y0, int y1, int) {
			for (int y = y0; y < y1; ++y) {
				std::memset(base + y * pitch, color, static_cast<std::size_t>(width));
			}
		});
		return true;
	}

	if (bpp == 2) {
		unsigned short const val16 = static_cast<unsigned short>(color);
		std::uint32_t const val32 = (static_cast<std::uint32_t>(val16) << 16) | val16;
		MTRuntime::Render_Parallel_For(height, 32, [&](int y0, int y1, int) {
			for (int y = y0; y < y1; ++y) {
				unsigned short * row = reinterpret_cast<unsigned short *>(base + y * pitch);
				int rem = width;
				if ((reinterpret_cast<std::uintptr_t>(row) & 2u) != 0 && rem > 0) {
					*row++ = val16;
					--rem;
				}
				std::uint32_t * row32 = reinterpret_cast<std::uint32_t *>(row);
				int pairs = rem >> 1;
				while (pairs-- > 0) {
					*row32++ = val32;
				}
				if ((rem & 1) != 0) {
					*reinterpret_cast<unsigned short *>(row32) = val16;
				}
			}
		});
		return true;
	}

	return false;
}

bool MTRenderQueue::Try_Parallel_Blit_Plain(
	Surface & dest,
	Rect const & dcliprect,
	Rect const & ddrect,
	Surface const & source,
	Rect const & scliprect,
	Rect const & ssrect)
{
	if (!MTRuntime::Is_Render_Pool_Active() || MTRuntime::In_Parallel_Region() || &dest == &source) {
		return false;
	}
	if (MTRuntime::Render_Worker_Count() <= 1) {
		return false;
	}

	int const bpp = dest.Bytes_Per_Pixel();
	if (bpp != source.Bytes_Per_Pixel() || (bpp != 1 && bpp != 2)) {
		return false;
	}

	Rect drect = ddrect;
	Rect srect = ssrect;
	if (!drect.Is_Valid() || !dcliprect.Is_Valid() || !srect.Is_Valid() || !scliprect.Is_Valid()) {
		return false;
	}
	if (!Blit_Clip(drect, dcliprect, srect, scliprect)) {
		return false;
	}
	if (srect.Width != drect.Width) {
		return false;
	}

	int const height = std::min(srect.Height, drect.Height);
	int const width = srect.Width;
	if (height < 32 || (width * height) < PARALLEL_BLIT_MIN_PIXELS) {
		return false;
	}

	if (Should_Auto_Flush(&dest) || Should_Auto_Flush(&source)) {
		Flush();
	}

	void * dbuf = nullptr;
	void const * sbuf = nullptr;
	{
		InternalLockScope guard;
		dbuf = dest.Lock(dcliprect.Top_Left() + drect.Top_Left());
		if (dbuf == nullptr) {
			return false;
		}
		sbuf = source.Lock(scliprect.Top_Left() + srect.Top_Left());
		if (sbuf == nullptr) {
			dest.Unlock();
			return false;
		}
	}

	int const dpitch = dest.Stride();
	int const spitch = source.Stride();
	std::size_t const row_bytes = static_cast<std::size_t>(width * bpp);
	unsigned char * const dbase = static_cast<unsigned char *>(dbuf);
	unsigned char const * const sbase = static_cast<unsigned char const *>(sbuf);

	std::uintptr_t const d_first = reinterpret_cast<std::uintptr_t>(dbase);
	std::uintptr_t const d_last = reinterpret_cast<std::uintptr_t>(dbase + (height - 1) * dpitch);
	std::uintptr_t const d_lo = std::min(d_first, d_last);
	std::uintptr_t const d_hi = std::max(d_first, d_last) + row_bytes;

	std::uintptr_t const s_first = reinterpret_cast<std::uintptr_t>(sbase);
	std::uintptr_t const s_last = reinterpret_cast<std::uintptr_t>(sbase + (height - 1) * spitch);
	std::uintptr_t const s_lo = std::min(s_first, s_last);
	std::uintptr_t const s_hi = std::max(s_first, s_last) + row_bytes;

	if (d_lo < s_hi && s_lo < d_hi) {
		InternalLockScope guard;
		dest.Unlock();
		source.Unlock();
		return false;
	}

	MTRuntime::Render_Parallel_For(height, 32, [&](int y0, int y1, int) {
		for (int y = y0; y < y1; ++y) {
			std::memcpy(dbase + y * dpitch, sbase + y * spitch, row_bytes);
		}
	});

	{
		InternalLockScope guard;
		dest.Unlock();
		source.Unlock();
	}
	return true;
}

void MTRenderQueue::Set_Current_Command_Meta(RenderCmdMeta const & meta)
{
	g_CurrentCmdMeta = meta;
}

RenderCmdMeta MTRenderQueue::Current_Command_Meta(void)
{
	return g_CurrentCmdMeta;
}

void MTRenderQueue::Clear_Current_Command_Meta(void)
{
	g_CurrentCmdMeta = RenderCmdMeta{};
}

void MTRenderQueue::Begin_Committed_Frame(void)
{
	if (MTRuntime::Is_Current_Thread_Sim_Role()) {
		return;
	}
	End_Pass();
	MTRenderState & st = State();
	st.AsyncCaptureArmed = false;
	st.AsyncCaptureIncomplete = false;
	st.AsyncCaptureSucceeded = false;
	st.AsyncFallbackBgCopied = false;
	st.AsyncFallbackFailed = false;
	st.AsyncFallbackMaterialized = true;
	st.AsyncFallbackTileSurface = nullptr;
	st.Release_Pinned_Snapshot();
}

void MTRenderQueue::Notify_Committed_Background_Blit(bool succeeded)
{
	if (MTRuntime::Is_Current_Thread_Sim_Role()) {
		return;
	}
	MTRenderState & st = State();
	if (succeeded) {
		st.AsyncFallbackFailed = false;
		st.AsyncFallbackMaterialized = true;
	} else {
		st.AsyncFallbackFailed = true;
		st.AsyncFallbackMaterialized = false;
	}
}

void MTRenderQueue::Arm_Async_Snapshot_Capture(Surface * fallback_tile_surface, Rect const & fallback_tile_rect)
{
	if (MTRuntime::Is_Current_Thread_Sim_Role()) {
		return;
	}
	End_Pass();
	MTRenderState & st = State();
	st.AsyncCaptureArmed = true;
	st.AsyncCaptureIncomplete = false;
	st.AsyncCaptureSucceeded = false;
	st.AsyncFallbackBgCopied = false;
	st.AsyncFallbackFailed = false;
	st.AsyncFallbackMaterialized = false;
	st.AsyncFallbackTileSurface = fallback_tile_surface;
	st.AsyncFallbackTileRect = fallback_tile_rect;
}

void MTRenderQueue::Mark_Async_Fallback_Materialized(void)
{
	if (MTRuntime::Is_Current_Thread_Sim_Role()) {
		return;
	}
	MTRenderState & st = State();
	st.AsyncFallbackFailed = false;
	st.AsyncFallbackMaterialized = true;
}

bool MTRenderQueue::Last_Async_Snapshot_Captured(void)
{
	return State().AsyncCaptureSucceeded;
}

bool MTRenderQueue::Last_Async_Fallback_Valid(void)
{
	MTRenderState const & st = State();
	return !st.AsyncFallbackFailed && st.AsyncFallbackMaterialized;
}

bool MTRenderQueue::Has_Async_Snapshot(void)
{
	return State().PinnedSnapshot.Valid;
}

std::size_t MTRenderQueue::Async_Snapshot_Command_Count(void)
{
	MTRenderState const & st = State();
	return st.PinnedSnapshot.Valid ? st.PinnedSnapshot.Commands.size() : 0u;
}

void MTRenderQueue::Clear_Async_Snapshot(void)
{
	if (MTRuntime::Is_Current_Thread_Sim_Role()) {
		return;
	}
	MTRenderState & st = State();
	st.AsyncCaptureArmed = false;
	st.AsyncCaptureIncomplete = false;
	st.AsyncCaptureSucceeded = false;
	st.AsyncFallbackBgCopied = false;
	st.AsyncFallbackTileSurface = nullptr;
	st.Release_Pinned_Snapshot();
}

bool MTRenderQueue::Replay_Async_Snapshot(
	Surface & dest_surface,
	Rect const & dest_clip,
	float alpha,
	int cam_dx,
	int cam_dy,
	int dest_bias_x,
	int dest_bias_y)
{
	if (MTRuntime::Is_Current_Thread_Sim_Role() || MTRuntime::In_Parallel_Region()) {
		return false;
	}
	MTRenderState & st = State();
	if (st.Recording || !st.PinnedSnapshot.Valid || DepthBuffer == nullptr || AlphaBuffer == nullptr) {
		return false;
	}
	if (dest_surface.Bytes_Per_Pixel() != 2) {
		return false;
	}

	Surface * const z_surf = DepthBuffer->Get_Surface();
	Surface * const a_surf = AlphaBuffer->Get_Surface();
	if (z_surf == nullptr || a_surf == nullptr) {
		return false;
	}

	int const z_offset_x = cam_dx - dest_bias_x;
	int const z_offset_y = cam_dy - dest_bias_y;
	Rect const vp = st.PinnedSnapshot.RecordedViewport;
	Rect const valid_z_on_dest(vp.X - z_offset_x, vp.Y - z_offset_y, vp.Width, vp.Height);
	Rect const eff_clip = Intersect(Intersect(dest_clip, dest_surface.Get_Rect()), valid_z_on_dest);
	if (!eff_clip.Is_Valid()) {
		return true;
	}

	int const band_h = (st.BandHeight > 0) ? st.BandHeight : DEFAULT_BAND_HEIGHT;
	int const num_bands = (eff_clip.Height + band_h - 1) / band_h;
	if (num_bands <= 0) {
		return true;
	}

	void * locked_dest = nullptr;
	void * locked_z = nullptr;
	void * locked_a = nullptr;
	{
		InternalLockScope guard;
		locked_dest = dest_surface.Lock(Point2D(0, 0));
		if (locked_dest == nullptr) {
			return false;
		}
		locked_z = z_surf->Lock(Point2D(0, 0));
		if (locked_z == nullptr) {
			dest_surface.Unlock();
			return false;
		}
		locked_a = a_surf->Lock(Point2D(0, 0));
		if (locked_a == nullptr) {
			z_surf->Unlock();
			dest_surface.Unlock();
			return false;
		}
	}

	struct UnlockGuard {
		Surface * Dest;
		Surface * Z;
		Surface * A;
		~UnlockGuard(void)
		{
			InternalLockScope guard;
			A->Unlock();
			Z->Unlock();
			Dest->Unlock();
		}
	} unlock_guard{&dest_surface, z_surf, a_surf};

	std::uintptr_t const a_start = reinterpret_cast<std::uintptr_t>(locked_a);
	std::uintptr_t const a_end = AlphaBuffer->Get_Buffer_End();
	if (a_end <= a_start) {
		return false;
	}

	RenderViewState replay_view;
	replay_view.TargetBase = static_cast<unsigned char *>(locked_dest);
	replay_view.TargetPitch = dest_surface.Stride();
	replay_view.TargetBpp = 2;
	replay_view.TargetWidth = dest_surface.Get_Width();
	replay_view.TargetHeight = dest_surface.Get_Height();
	{
		InternalLockScope guard;
		replay_view.ZOrigin = DepthBuffer->Get_Buffer_Offset(Point2D(0, 0));
		replay_view.ZEnd = DepthBuffer->Get_Buffer_End();
		replay_view.ZWidth = static_cast<int>(DepthBuffer->Get_Buffer_Width());
		replay_view.ZHeight = DepthBuffer->Get_Buffer_Height();
		replay_view.ZSize = static_cast<std::size_t>(replay_view.ZWidth) * replay_view.ZHeight * 2;
		replay_view.ZBoundsY = DepthBuffer->Bounds.Y - z_offset_y;
		replay_view.ZBiasX = z_offset_x;

		replay_view.AOrigin = AlphaBuffer->Get_Buffer_Offset(Point2D(0, 0));
		replay_view.AEnd = AlphaBuffer->Get_Buffer_End();
		replay_view.AWidth = static_cast<int>(AlphaBuffer->Get_Buffer_Width());
		replay_view.ABoundsY = AlphaBuffer->Bounds.Y - z_offset_y;
		replay_view.ABiasX = z_offset_x;
		replay_view.ASize = a_end - a_start;
	}
	replay_view.ClipX0 = eff_clip.X;
	replay_view.ClipX1 = eff_clip.X + eff_clip.Width;

	auto & snap = st.PinnedSnapshot;
	if (snap.Commands.empty()) {
		return true;
	}

	snap.ReplayCommands.clear();
	snap.ReplayCommands.reserve(snap.Commands.size());
	snap.ReplayCrossBandIndices.clear();
	if (snap.ReplayBandBuckets.size() < static_cast<std::size_t>(num_bands)) {
		snap.ReplayBandBuckets.resize(static_cast<std::size_t>(num_bands));
	}
	for (int b = 0; b < num_bands; ++b) {
		snap.ReplayBandBuckets[static_cast<std::size_t>(b)].clear();
	}

	int const clip_x0 = eff_clip.X;
	int const clip_x1 = eff_clip.X + eff_clip.Width;
	int const clip_y0 = eff_clip.Y;
	int const clip_y1 = eff_clip.Y + eff_clip.Height;
	float const clamped_alpha = std::clamp(alpha, 0.0f, 1.0f);
	float const interp_t = clamped_alpha - 1.0f;

	std::size_t const cmd_count = snap.Commands.size();
	for (std::size_t i = 0; i < cmd_count; ++i) {
		RenderCommand c = snap.Commands[i];
		RenderCmdMeta const meta = (i < snap.CommandMeta.size()) ? snap.CommandMeta[i] : RenderCmdMeta{};

		int ent_dx = 0;
		int ent_dy = 0;
		int ent_dz = 0;
		if ((meta.Flags & RCMD_META_MOVING) != 0) {
			ent_dx = static_cast<int>(std::lround(interp_t * static_cast<float>(meta.VelX)));
			ent_dy = static_cast<int>(std::lround(interp_t * static_cast<float>(meta.VelY)));
			ent_dz = static_cast<int>(std::lround(interp_t * static_cast<float>(meta.VelZRow0)));
		} else if ((meta.Flags & RCMD_META_SCREEN_FIXED) != 0) {
			ent_dx = cam_dx;
			ent_dy = cam_dy;
		}

		int const sx = ent_dx - cam_dx + dest_bias_x;
		int const sy = ent_dy - cam_dy + dest_bias_y;
		int by0 = 0;
		int by1 = 0;
		bool is_cross_band = false;

		switch (c.Kind) {
		case RenderCmdKind::SpotLight: {
			int x = c.SpotLight.AbsX + sx;
			int const y = c.SpotLight.AbsY + sy;
			int w = c.SpotLight.Width;
			int const h = c.SpotLight.Height;
			if (x + w <= clip_x0 || x >= clip_x1 || y + h <= clip_y0 || y >= clip_y1) {
				continue;
			}
			if (x < clip_x0) {
				int const cut = clip_x0 - x;
				c.SpotLight.SrcX = static_cast<std::int16_t>(c.SpotLight.SrcX + cut);
				x = clip_x0;
				w -= cut;
			}
			w = std::min(w, clip_x1 - x);
			c.SpotLight.AbsX = static_cast<std::int16_t>(x);
			c.SpotLight.AbsY = static_cast<std::int16_t>(y);
			c.SpotLight.Width = static_cast<std::int16_t>(w);
			by0 = std::max(y, clip_y0);
			by1 = std::min(y + h, clip_y1);
			break;
		}
		case RenderCmdKind::RleSprite: {
			int x = c.RleSprite.AbsX + sx;
			int const y = c.RleSprite.AbsY + sy;
			int w = c.RleSprite.Width;
			int const h = c.RleSprite.Height;
			if (x + w <= clip_x0 || x >= clip_x1 || y + h <= clip_y0 || y >= clip_y1) {
				continue;
			}
			if (x < clip_x0) {
				int const cut = clip_x0 - x;
				c.RleSprite.LeftMargin = static_cast<std::int16_t>(c.RleSprite.LeftMargin + cut);
				if ((c.CmdFlags & CMD_FLAG_HAS_ZSHAPE) != 0 && c.RleSprite.ZShapeRow0 != nullptr) {
					c.RleSprite.ZShapeRow0 += cut;
				}
				int warp = (c.CmdFlags >> CMD_WARP_SHIFT) & CMD_WARP_MASK;
				warp ^= (cut & 1);
				c.CmdFlags = static_cast<std::uint8_t>(
					(c.CmdFlags & (CMD_FLAG_HAS_ZSHAPE | CMD_FLAG_RLE_ARENA))
					| ((static_cast<unsigned>(warp) & CMD_WARP_MASK) << CMD_WARP_SHIFT));
				x = clip_x0;
				w -= cut;
			}
			if (x + w > clip_x1) {
				w = clip_x1 - x;
			}
			if (w <= 0) {
				continue;
			}
			c.RleSprite.AbsX = static_cast<std::int16_t>(x);
			c.RleSprite.AbsY = static_cast<std::int16_t>(y);
			c.RleSprite.Width = static_cast<std::int16_t>(w);
			c.RleSprite.Row0Z += ent_dz;
			by0 = std::max(y, clip_y0);
			by1 = std::min(y + h, clip_y1);
			if (c.KernelKind == static_cast<std::uint8_t>(RleKernelKind::Generic) && !Predator_Row_Safe(replay_view, x, w)) {
				is_cross_band = true;
			}
			break;
		}
		case RenderCmdKind::BitSprite: {
			int x = c.BitSprite.AbsX + sx;
			int const y = c.BitSprite.AbsY + sy;
			int w = c.BitSprite.Width;
			int const h = c.BitSprite.Height;
			if (x + w <= clip_x0 || x >= clip_x1 || y + h <= clip_y0 || y >= clip_y1) {
				continue;
			}
			if (x < clip_x0) {
				int const cut = clip_x0 - x;
				if (c.BitSprite.ArenaOffset >= 0) {
					c.BitSprite.ArenaOffset += cut;
				} else if (c.BitSprite.SrcRow0 != nullptr) {
					c.BitSprite.SrcRow0 += cut;
				}
				c.BitSprite.Row0Warp ^= static_cast<std::uint8_t>(cut & 1);
				x = clip_x0;
				w -= cut;
			}
			if (x + w > clip_x1) {
				w = clip_x1 - x;
			}
			if (w <= 0) {
				continue;
			}
			c.BitSprite.AbsX = static_cast<std::int16_t>(x);
			c.BitSprite.AbsY = static_cast<std::int16_t>(y);
			c.BitSprite.Width = static_cast<std::int16_t>(w);
			c.BitSprite.Row0Z += ent_dz;
			by0 = std::max(y, clip_y0);
			by1 = std::min(y + h, clip_y1);
			if (c.KernelKind == static_cast<std::uint8_t>(BlitKernelKind::Generic) && !Predator_Row_Safe(replay_view, x, w)) {
				is_cross_band = true;
			}
			break;
		}
		case RenderCmdKind::VoxelComposite: {
			int x = c.VoxelComposite.AbsX + sx;
			int const y = c.VoxelComposite.AbsY + sy;
			int w = c.VoxelComposite.Width;
			int const h = c.VoxelComposite.Height;
			if (x + w <= clip_x0 || x >= clip_x1 || y + h <= clip_y0 || y >= clip_y1) {
				continue;
			}
			if (x < clip_x0) {
				int const cut = clip_x0 - x;
				c.VoxelComposite.SrcX = static_cast<std::int16_t>(c.VoxelComposite.SrcX + cut);
				c.VoxelComposite.Row0Warp ^= static_cast<std::uint8_t>(cut & 1);
				x = clip_x0;
				w -= cut;
			}
			if (x + w > clip_x1) {
				w = clip_x1 - x;
			}
			if (w <= 0) {
				continue;
			}
			c.VoxelComposite.AbsX = static_cast<std::int16_t>(x);
			c.VoxelComposite.AbsY = static_cast<std::int16_t>(y);
			c.VoxelComposite.Width = static_cast<std::int16_t>(w);
			c.VoxelComposite.Row0Z += ent_dz;
			by0 = std::max(y, clip_y0);
			by1 = std::min(y + h, clip_y1);
			if (c.KernelKind == static_cast<std::uint8_t>(BlitKernelKind::Generic) && !Predator_Row_Safe(replay_view, x, w)) {
				is_cross_band = true;
			}
			break;
		}
		case RenderCmdKind::FillRect: {
			Rect const r = Intersect(Rect(c.FillRect.X + sx, c.FillRect.Y + sy, c.FillRect.Width, c.FillRect.Height), eff_clip);
			if (!r.Is_Valid()) {
				continue;
			}
			c.FillRect.X = r.X;
			c.FillRect.Y = r.Y;
			c.FillRect.Width = r.Width;
			c.FillRect.Height = r.Height;
			by0 = r.Y;
			by1 = r.Y + r.Height;
			break;
		}
		case RenderCmdKind::DepthAlphaPixel: {
			c.DepthAlphaPixel.X += sx;
			c.DepthAlphaPixel.Y += sy;
			c.DepthAlphaPixel.ZDepth += ent_dz;
			if (!eff_clip.Is_Point_Within(Point2D(c.DepthAlphaPixel.X, c.DepthAlphaPixel.Y))) {
				continue;
			}
			by0 = c.DepthAlphaPixel.Y;
			by1 = by0 + 1;
			break;
		}
		case RenderCmdKind::DepthShadedLine: {
			c.DepthShadedLine.StartX += sx;
			c.DepthShadedLine.StartY += sy;
			c.DepthShadedLine.EndX += sx;
			c.DepthShadedLine.EndY += sy;
			c.DepthShadedLine.InitialZ = static_cast<unsigned short>(c.DepthShadedLine.InitialZ + ent_dz);
			int const min_x = std::min(c.DepthShadedLine.StartX, c.DepthShadedLine.EndX);
			int const max_x = std::max(c.DepthShadedLine.StartX, c.DepthShadedLine.EndX);
			int const min_y = std::min(c.DepthShadedLine.StartY, c.DepthShadedLine.EndY);
			int const max_y = std::max(c.DepthShadedLine.StartY, c.DepthShadedLine.EndY);
			if (max_x < clip_x0 || min_x >= clip_x1 || max_y < clip_y0 || min_y >= clip_y1) {
				continue;
			}
			by0 = std::max(min_y, clip_y0);
			by1 = std::min(max_y + 1, clip_y1);
			break;
		}
		case RenderCmdKind::DashedLine: {
			c.DashedLine.StartX += sx;
			c.DashedLine.StartY += sy;
			c.DashedLine.EndX += sx;
			c.DashedLine.EndY += sy;
			int const min_x = std::min(c.DashedLine.StartX, c.DashedLine.EndX);
			int const max_x = std::max(c.DashedLine.StartX, c.DashedLine.EndX);
			int const min_y = std::min(c.DashedLine.StartY, c.DashedLine.EndY);
			int const max_y = std::max(c.DashedLine.StartY, c.DashedLine.EndY);
			if (max_x < clip_x0 || min_x >= clip_x1 || max_y < clip_y0 || min_y >= clip_y1) {
				continue;
			}
			by0 = std::max(min_y, clip_y0);
			by1 = std::min(max_y + 1, clip_y1);
			break;
		}
		case RenderCmdKind::Ellipse: {
			Rect const rc = Intersect(Rect(c.Ellipse.ClipX + sx, c.Ellipse.ClipY + sy, c.Ellipse.ClipW, c.Ellipse.ClipH), eff_clip);
			if (!rc.Is_Valid()) {
				continue;
			}
			c.Ellipse.CenterX += sx;
			c.Ellipse.CenterY += sy;
			c.Ellipse.ClipX = rc.X;
			c.Ellipse.ClipY = rc.Y;
			c.Ellipse.ClipW = rc.Width;
			c.Ellipse.ClipH = rc.Height;
			by0 = std::max(rc.Y, c.Ellipse.CenterY - c.Ellipse.RadY);
			by1 = std::min(rc.Y + rc.Height, c.Ellipse.CenterY + c.Ellipse.RadY + 1);
			if (by0 >= by1) {
				continue;
			}
			break;
		}
		case RenderCmdKind::WaveLaser: {
			Rect const orig_box = c.WaveLaser.ZUnwrapped
				? Rect(c.WaveLaser.ClipX + sx, c.WaveLaser.ClipY + sy, c.WaveLaser.ClipW, c.WaveLaser.ClipH)
				: Rect(c.WaveLaser.ClipX + 2 + sx, c.WaveLaser.ClipY + 2 + sy, c.WaveLaser.ClipW - 3, c.WaveLaser.ClipH - 3);
			if (!orig_box.Is_Valid()) {
				continue;
			}
			Rect const rc = Intersect(orig_box, eff_clip);
			if (!rc.Is_Valid()) {
				continue;
			}
			c.WaveLaser.StartY += sy;
			c.WaveLaser.EndY += sy;
			c.WaveLaser.XOff += sx;
			c.WaveLaser.TacticalY = replay_view.ZBoundsY;
			c.WaveLaser.ClipX = rc.X;
			c.WaveLaser.ClipY = rc.Y;
			c.WaveLaser.ClipW = rc.Width - 1;
			c.WaveLaser.ClipH = rc.Height - 1;
			c.WaveLaser.ZUnwrapped = true;
			by0 = std::max(c.WaveLaser.StartY, rc.Y);
			by1 = std::min(c.WaveLaser.EndY + 1, rc.Y + rc.Height);
			if (by0 >= by1) {
				continue;
			}
			break;
		}
		case RenderCmdKind::WaveDistort: {
			int const orig_cx = c.WaveDistort.ClipX + sx;
			int const orig_cy = c.WaveDistort.ClipY + sy;
			int const orig_cw = c.WaveDistort.ClipW;
			int const orig_ch = c.WaveDistort.ClipH;
			Rect const sample_rc = Intersect(Rect(orig_cx, orig_cy, orig_cw, orig_ch), eff_clip);
			if (!sample_rc.Is_Valid()) {
				continue;
			}
			int const margin = c.WaveDistort.ZUnwrapped ? 3 : 2;
			int const wx0 = orig_cx + margin;
			int const wx1 = orig_cx + orig_cw - margin;
			int const wy0 = orig_cy + margin;
			int const wy1 = orig_cy + orig_ch - margin;
			if (wx0 > wx1 || wy0 > wy1) {
				continue;
			}
			Rect const rc = Intersect(Rect(wx0, wy0, wx1 - wx0 + 1, wy1 - wy0 + 1), eff_clip);
			if (!rc.Is_Valid()) {
				continue;
			}
			c.WaveDistort.StartY = static_cast<std::int16_t>(c.WaveDistort.StartY + sy);
			c.WaveDistort.EndY = static_cast<std::int16_t>(c.WaveDistort.EndY + sy);
			c.WaveDistort.XOff = static_cast<std::int16_t>(c.WaveDistort.XOff + sx);
			c.WaveDistort.YOff = static_cast<std::int16_t>(c.WaveDistort.YOff + sy);
			c.WaveDistort.TacticalY = static_cast<std::int16_t>(replay_view.ZBoundsY);
			c.WaveDistort.ClipX = static_cast<std::int16_t>(rc.X);
			c.WaveDistort.ClipY = static_cast<std::int16_t>(rc.Y);
			c.WaveDistort.ClipW = static_cast<std::int16_t>(rc.Width);
			c.WaveDistort.ClipH = static_cast<std::int16_t>(rc.Height);
			c.WaveDistort.SampleX0 = static_cast<std::int16_t>(sample_rc.X);
			c.WaveDistort.SampleY0 = static_cast<std::int16_t>(sample_rc.Y);
			c.WaveDistort.SampleX1 = static_cast<std::int16_t>(sample_rc.X + sample_rc.Width - 1);
			c.WaveDistort.SampleY1 = static_cast<std::int16_t>(sample_rc.Y + sample_rc.Height - 1);
			c.WaveDistort.PreInset = true;
			by0 = std::max<int>(c.WaveDistort.StartY, clip_y0);
			by1 = std::min<int>(c.WaveDistort.EndY + 1, clip_y1);
			if (by0 >= by1) {
				continue;
			}
			is_cross_band = (c.WaveDistort.Direction != FACING_E && c.WaveDistort.Direction != FACING_W);
			break;
		}
		case RenderCmdKind::DepthAntialiasedLine: {
			if (replay_view.TargetWidth <= 2 || replay_view.TargetHeight <= 2) {
				continue;
			}
			int const cap_w = (snap.RecordedTargetWidth > 2) ? snap.RecordedTargetWidth : (vp.X + vp.Width);
			int const cap_h = (snap.RecordedTargetHeight > 2) ? snap.RecordedTargetHeight : (vp.Y + vp.Height);
			if (cap_w <= 2 || cap_h <= 2) {
				continue;
			}
			Rect const shrunk_cap_rect(1, 1, cap_w - 2, cap_h - 2);
			DepthAntialiasedLinePayload & p = c.DepthAntialiasedLine;
			Rect const orig_clip = Intersect(Rect(p.ClipX, p.ClipY, p.ClipW, p.ClipH), shrunk_cap_rect);
			if (!orig_clip.Is_Valid()) {
				continue;
			}
			Rect const shrunk_dest_rect(1, 1, replay_view.TargetWidth - 2, replay_view.TargetHeight - 2);
			Rect const safe_dest = Intersect(eff_clip, shrunk_dest_rect);
			Rect const new_clip = Intersect(
				Rect(orig_clip.X + sx, orig_clip.Y + sy, orig_clip.Width, orig_clip.Height),
				safe_dest);
			if (!new_clip.Is_Valid()) {
				continue;
			}
			int const abs_sx = orig_clip.X + p.StartX + sx;
			int const abs_sy = orig_clip.Y + p.StartY + sy;
			int const abs_ex = orig_clip.X + p.EndX + sx;
			int const abs_ey = orig_clip.Y + p.EndY + sy;
			int const min_x = std::min(abs_sx, abs_ex);
			int const max_x = std::max(abs_sx, abs_ex);
			int const min_y = std::min(abs_sy, abs_ey);
			int const max_y = std::max(abs_sy, abs_ey);
			if (max_x < new_clip.X || min_x >= new_clip.X + new_clip.Width
				|| max_y < new_clip.Y || min_y >= new_clip.Y + new_clip.Height) {
				continue;
			}
			int const depth_delta = ent_dz + (new_clip.Y - orig_clip.Y) + sy;
			p.ClipX = new_clip.X;
			p.ClipY = new_clip.Y;
			p.ClipW = new_clip.Width;
			p.ClipH = new_clip.Height;
			p.StartX = abs_sx - new_clip.X;
			p.StartY = abs_sy - new_clip.Y;
			p.EndX = abs_ex - new_clip.X;
			p.EndY = abs_ey - new_clip.Y;
			p.StartDepth += depth_delta;
			p.EndDepth += depth_delta;
			by0 = std::max(min_y, new_clip.Y);
			by1 = std::min(max_y + 1, new_clip.Y + new_clip.Height);
			is_cross_band = true;
			break;
		}
		default:
			continue;
		}

		if (by0 >= by1) {
			continue;
		}
		c.Y0 = static_cast<std::int16_t>(by0);
		c.Y1 = static_cast<std::int16_t>(by1);
		int const out_idx = static_cast<int>(snap.ReplayCommands.size());
		snap.ReplayCommands.push_back(c);
		if (is_cross_band) {
			snap.ReplayCrossBandIndices.push_back(out_idx);
		} else {
			int const b0 = (by0 - clip_y0) / band_h;
			int const b1 = (by1 - 1 - clip_y0) / band_h;
			for (int b = b0; b <= b1; ++b) {
				snap.ReplayBandBuckets[static_cast<std::size_t>(b)].push_back(out_idx);
			}
		}
	}

	auto restore_clean_depth = [&]() {
		if (!snap.HasDepthWrites || snap.CleanDepthBytes.empty() || locked_z == nullptr) {
			return;
		}
		int const z_pitch = z_surf->Stride();
		int const rows = std::min(snap.CleanDepthRows, DepthBuffer->Get_Buffer_Height());
		int const row_bytes = std::min(snap.CleanDepthRowBytes, static_cast<int>(DepthBuffer->Get_Buffer_Width()) * 2);
		auto * z_dst = static_cast<std::uint8_t *>(locked_z);
		std::uint8_t const * const z_src = snap.CleanDepthBytes.data();
		int const src_stride = snap.CleanDepthRowBytes;
		auto copy_rows = [&](int r0, int r1, int) {
			for (int r = r0; r < r1; ++r) {
				std::memcpy(
					z_dst + static_cast<std::ptrdiff_t>(r) * z_pitch,
					z_src + static_cast<std::size_t>(r) * src_stride,
					static_cast<std::size_t>(row_bytes));
			}
		};
		if (Can_Parallel_Copy_Depth(rows, static_cast<std::size_t>(snap.CleanDepthRowBytes) * snap.CleanDepthRows)) {
			MTRuntime::Render_Parallel_For(rows, 32, copy_rows);
		} else {
			copy_rows(0, rows, 0);
		}
		snap.DepthDirty = false;
	};

	if (snap.DepthDirty) {
		restore_clean_depth();
	}

	if (snap.ReplayCommands.empty()) {
		return true;
	}

	struct DepthRestoreExitGuard {
		decltype(restore_clean_depth) & RestoreFn;
		bool Armed;
		~DepthRestoreExitGuard(void)
		{
			if (Armed) {
				RestoreFn();
			}
		}
	} depth_restore_guard{restore_clean_depth, snap.HasDepthWrites};
	if (snap.HasDepthWrites) {
		snap.DepthDirty = true;
	}

	struct SnapshotStorageSwapGuard {
		MTRenderState & St;
		MTRenderState::PinnedAsyncSnapshot & Snap;
		SnapshotStorageSwapGuard(MTRenderState & st_ref, MTRenderState::PinnedAsyncSnapshot & snap_ref)
			: St(st_ref), Snap(snap_ref)
		{
			St.ScratchArena.swap(Snap.ScratchArena);
			St.PoseEntries.swap(Snap.PoseEntries);
			St.PoseRowOffsets.swap(Snap.PoseRowOffsets);
			St.PoseSpanRows.swap(Snap.PoseSpanRows);
			St.PoseSpanData.swap(Snap.PoseSpanData);
		}
		~SnapshotStorageSwapGuard(void)
		{
			St.PoseSpanData.swap(Snap.PoseSpanData);
			St.PoseSpanRows.swap(Snap.PoseSpanRows);
			St.PoseRowOffsets.swap(Snap.PoseRowOffsets);
			St.PoseEntries.swap(Snap.PoseEntries);
			St.ScratchArena.swap(Snap.ScratchArena);
		}
	} storage_guard(st, snap);

	auto execute_replay_aa_line = [&](DepthAntialiasedLinePayload const & p) {
		InternalLockScope guard;
		RGBClass color(p.Red, p.Green, p.Blue);
		MT_Rasterize_Depth_Antialiased_Line(
			dest_surface,
			Rect(p.ClipX, p.ClipY, p.ClipW, p.ClipH),
			Point2D(p.StartX, p.StartY),
			Point2D(p.EndX, p.EndY),
			color,
			p.StartDepth,
			p.EndDepth,
			p.WriteDepth,
			p.BlendRed,
			p.BlendGreen,
			p.BlendBlue,
			p.Intensity,
			replay_view.ZBiasX,
			replay_view.ZBoundsY,
			replay_view.ABiasX,
			replay_view.ABoundsY,
			&eff_clip);
	};

	if (snap.ReplayCrossBandIndices.empty()) {
		MTRuntime::Render_Parallel_For(num_bands, 1, [&](int b_begin, int b_end, int) {
			for (int b = b_begin; b < b_end; ++b) {
				std::vector<int> const & bucket = snap.ReplayBandBuckets[static_cast<std::size_t>(b)];
				if (bucket.empty()) {
					continue;
				}
				int const band_y0 = clip_y0 + b * band_h;
				int const band_y1 = std::min(band_y0 + band_h, clip_y1);
				for (std::size_t k = 0; k < bucket.size(); ++k) {
					Execute_Band_Command(
						snap.ReplayCommands[static_cast<std::size_t>(bucket[k])],
						replay_view,
						st,
						band_y0,
						band_y1);
				}
			}
		});
	} else {
		std::vector<std::size_t> cursors(static_cast<std::size_t>(num_bands), 0u);
		auto run_slice = [&](int up_to_idx) {
			MTRuntime::Render_Parallel_For(num_bands, 1, [&](int b_begin, int b_end, int) {
				for (int b = b_begin; b < b_end; ++b) {
					std::vector<int> const & bucket = snap.ReplayBandBuckets[static_cast<std::size_t>(b)];
					std::size_t & cur = cursors[static_cast<std::size_t>(b)];
					if (cur >= bucket.size() || bucket[cur] >= up_to_idx) {
						continue;
					}
					int const band_y0 = clip_y0 + b * band_h;
					int const band_y1 = std::min(band_y0 + band_h, clip_y1);
					while (cur < bucket.size() && bucket[cur] < up_to_idx) {
						Execute_Band_Command(
							snap.ReplayCommands[static_cast<std::size_t>(bucket[cur])],
							replay_view,
							st,
							band_y0,
							band_y1);
						++cur;
					}
				}
			});
		};

		int prev_end = 0;
		for (std::size_t ci = 0; ci < snap.ReplayCrossBandIndices.size(); ++ci) {
			int const cb_idx = snap.ReplayCrossBandIndices[ci];
			if (cb_idx > prev_end) {
				run_slice(cb_idx);
			}
			RenderCommand const & cb_cmd = snap.ReplayCommands[static_cast<std::size_t>(cb_idx)];
			if (cb_cmd.Kind == RenderCmdKind::DepthAntialiasedLine) {
				execute_replay_aa_line(cb_cmd.DepthAntialiasedLine);
			} else {
				Execute_Band_Command(
					cb_cmd,
					replay_view,
					st,
					clip_y0,
					clip_y1);
			}
			prev_end = cb_idx + 1;
		}
		int const total_replay = static_cast<int>(snap.ReplayCommands.size());
		if (total_replay > prev_end) {
			run_slice(total_replay);
		}
	}

	return true;
}

std::size_t MTRenderQueue::Command_Byte_Size(void)
{
	return sizeof(RenderCommand);
}

std::uint64_t MTRenderQueue::Stat_Enqueued_Commands(void)
{
	MTRenderState & st = State();
	std::uint64_t const baseline = st.EnqueuedAtReset.load(std::memory_order_acquire);
	return st.StatEnqueued.load(std::memory_order_relaxed) - baseline;
}

std::uint64_t MTRenderQueue::Stat_Flush_Count(void)
{
	return State().StatFlushes.load(std::memory_order_relaxed);
}

std::uint64_t MTRenderQueue::Stat_Mid_Pass_Flush_Count(void)
{
	return State().StatMidPassFlushes.load(std::memory_order_relaxed);
}

std::uint64_t MTRenderQueue::Stat_Voxel_Cache_Reset_Flushes(void)
{
	return State().StatVoxelCacheResetFlushes.load(std::memory_order_relaxed);
}

std::uint64_t MTRenderQueue::Stat_Cross_Band_Commands(void)
{
	return State().StatCrossBandCommands.load(std::memory_order_relaxed);
}

std::uint64_t MTRenderQueue::Stat_Pose_Cache_Hits(void)
{
	return State().StatPoseCacheHits.load(std::memory_order_relaxed);
}

std::uint64_t MTRenderQueue::Stat_Pose_Cache_Decodes(void)
{
	return State().StatPoseCacheDecodes.load(std::memory_order_relaxed);
}

void MTRenderQueue::Reset_Stats(void)
{
	MTRenderState & st = State();
	st.EnqueuedAtReset.store(st.StatEnqueued.load(std::memory_order_relaxed), std::memory_order_release);
	st.StatFlushes.store(0, std::memory_order_relaxed);
	st.StatMidPassFlushes.store(0, std::memory_order_relaxed);
	st.StatVoxelCacheResetFlushes.store(0, std::memory_order_relaxed);
	st.StatCrossBandCommands.store(0, std::memory_order_relaxed);
	st.StatPoseCacheHits.store(0, std::memory_order_relaxed);
	st.StatPoseCacheDecodes.store(0, std::memory_order_relaxed);
}

#endif // RA2_MODERN_BUILD
