// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#ifdef RA2_MODERN_BUILD

#include "draw.hh"
#include "rect.h"
#include "stbuffer.h"
#include "zgrad.hh"

#include <cstdint>

class AlphaLightingRemapClass;
class Blitter;
class ConvertClass;
class LightConvertClass;
class ObjectClass;
class RLEBlitter;
class RGBClass;
class Surface;
class TechnoClass;
class UnitClass;
struct IsoTileRecord;

struct FootZAdjustResult {
	int ZAdjust;
	int ZFudgeColumn;
	bool IsZFudgeBridge;
};

// Computes FootClass Z-adjustment and bridge/column fudge in a single cell neighborhood pass.
FootZAdjustResult MT_Compute_Foot_Z_Adjust(
	TechnoClass const * techno,
	int loco_z_adjust,
	bool read_only_worker = false,
	bool * out_unloaded_tile = nullptr);

enum class GroundUnitPrepState : std::uint8_t {
	NonFoot,
	SkipInvisible,
	DeferredSerialFoot,
	FallbackFoot,
	ReadyVoxel
};

struct PreparedGroundUnitDraw {
	ObjectClass * Obj;
	Point2D Pixel;
	Point2D AdjustedPoint;
	Point2D ShadowPoint;
	Rect CompositeDirty;
	StaticBufferClass::Entry const * Parts[3];
	StaticBufferClass::Entry const * ShadowEntry;
	ConvertClass const * TargetConvert;
	Blitter const * CompositeBlitter;
	RLEBlitter const * ShadowBlitter;
	int ZAdjust;
	int Brightness;
	std::uint16_t Tint;
	std::uint8_t PartCount;
	GroundUnitPrepState State;
	bool BridgeFudge;
	bool NeedsPostRender;
};

// Read-only parallel preparation of a LAYER_GROUND object for Tactical::Draw_Objects.
void MT_Prepare_Ground_Layer_Object(
	ObjectClass * obj,
	Rect const & view,
	Rect const & cliprect,
	bool check_fog,
	bool forced,
	PreparedGroundUnitDraw & out);

// Commits a prepared cached voxel unit on Thread 0 if VoxelStaticBuffer epoch matches expected_epoch.
bool MT_Commit_Prepared_Ground_Unit(
	PreparedGroundUnitDraw const & prep,
	Surface & target_surface,
	Rect const & cliprect,
	std::uint64_t expected_epoch);

struct MTRenderCheckpoint {
	std::size_t CommandCount;
	bool HasVoxelCacheRefs;
};

// Returns worker-local remap table override during parallel sprite blits, or *slot otherwise.
unsigned char const * MT_Resolve_Blit_Remap(unsigned char const * const * slot);

StaticBufferClass::Entry * Reset_And_Add_Voxel_Pose(Surface & source, SurfaceRegion const & region);

template<class Index>
StaticBufferClass::Entry * Index_Voxel_Pose(Index & index, int key, StaticBufferClass::Entry * pose,
	Surface & source, SurfaceRegion const & region)
{
	if (pose != nullptr && index.Add_Index(key, pose)) return pose;
	pose = Reset_And_Add_Voxel_Pose(source, region);
	if (pose != nullptr) index.Add_Index(key, pose);
	return pose;
}

// Band-binned software command queue and parallel blitter for Tactical::Render passes.
class MTRenderQueue
{
public:
	static void Begin_Pass(Surface * target, Rect const & viewport);
	static void Flush(void);
	static void End_Pass(void);

	static bool Is_Recording(Surface const * surface);
	static bool In_Internal_Lock(void);
	static bool Should_Auto_Flush(Surface const * surface, void const * storage = nullptr, int bytes = 0);

	static void Set_Band_Height_For_Test(int band_height);
	static int Band_Height(void);

	static bool Try_Enqueue_Iso_Tile(
		LightConvertClass * drawer,
		AlphaLightingRemapClass * aremap,
		unsigned short const * light_remap,
		unsigned short const * pixel_translate,
		IsoTileRecord const * record,
		int tile_set_height,
		Surface & surface,
		int x,
		int y,
		Rect const & cliprect,
		int height,
		bool use_z,
		bool fill,
		bool depth_only,
		bool fog,
		int fog_color);

	static bool Try_Enqueue_Shape(
		Surface & surface,
		ConvertClass & convert,
		Rect const & bounds,
		Rect const & ddrect,
		Rect const & shape_full_rect,
		Rect const & srect,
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
		Point2D const & z_point);

	static bool Try_Enqueue_Blit_Block(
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
		unsigned short tint);

	static bool Try_Enqueue_Bit_Blit(
		Surface & dest,
		Rect const & dcliprect,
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
		unsigned char const * remap = nullptr);

	static bool Try_Enqueue_Rle_Blit(
		Surface & dest,
		Rect const & dcliprect,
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
		ConvertClass const * convert_hint = nullptr);

	static bool Can_Enqueue_Clipped_Sprite(
		Surface const & dest,
		Rect const & dcliprect,
		Rect const & ddrect,
		Rect const & scliprect,
		Rect const & ssrect,
		bool check_zero_z_limit = false);

	static bool Try_Enqueue_Voxel_Composite(
		Surface & dest,
		Rect const & dcliprect,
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
		bool is_predator);

	static void Flush_For_Voxel_Cache_Reset(void);
	static MTRenderCheckpoint Save_Checkpoint(void);
	static void Rollback_Checkpoint(MTRenderCheckpoint const & cp);

	static bool Try_Blit_Cached_Voxel_Color(Surface & dest, Rect const & clip, Rect const & destination,
		unsigned char const * packed, ConvertClass const & convert, RLEBlitter const & blitter);

	static bool Try_Enqueue_Depth_Alpha_Pixel(
		Surface & surface,
		Rect const & cliprect,
		Point2D const & pixel,
		int zdepth,
		int red,
		int green,
		int blue);

	static bool Try_Enqueue_Depth_Shaded_Line(
		Surface & surface,
		Rect const & cliprect,
		Point2D const & startpoint,
		Point2D const & endpoint,
		unsigned color,
		int start_depth,
		int end_depth,
		bool write_depth);

	static bool Try_Enqueue_Depth_Antialiased_Line(
		Surface & surface,
		Rect const & cliprect,
		Point2D const & startpoint,
		Point2D const & endpoint,
		RGBClass const & color,
		int start_depth,
		int end_depth,
		bool write_depth,
		bool blend_red,
		bool blend_green,
		bool blend_blue,
		float intensity);

	static bool Try_Enqueue_Fill_Rect(
		Surface & surface,
		Rect const & rect,
		unsigned short color);

	static bool Try_Enqueue_Dashed_Line(
		Surface & surface,
		Point2D const & startpoint,
		Point2D const & endpoint,
		unsigned short color,
		bool const pattern[16],
		int offset);

	static bool Try_Enqueue_Ellipse(
		Surface & surface,
		Point2D point,
		int radx,
		int rady,
		Rect const & cliprect,
		unsigned short color);

	static bool Try_Enqueue_Wave_Laser(
		Surface & surface,
		Rect const & cliprect,
		Point2D const * spans,
		int span_count,
		int start_y,
		int end_y,
		int xoff,
		int zpix,
		int laser_ec,
		int tactical_y);

	static bool Try_Enqueue_Wave_Distort(
		Surface & surface,
		Rect const & cliprect,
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
		int tactical_y);

	static bool Try_Parallel_Fill_Rect(
		Surface & surface,
		void * locked_top_left,
		int width,
		int height,
		int pitch,
		int bpp,
		int color);

	static bool Try_Parallel_Blit_Plain(
		Surface & dest,
		Rect const & dcliprect,
		Rect const & ddrect,
		Surface const & source,
		Rect const & scliprect,
		Rect const & ssrect);

	static std::size_t Command_Byte_Size(void);
	static std::uint64_t Stat_Enqueued_Commands(void);
	static std::uint64_t Stat_Flush_Count(void);
	static std::uint64_t Stat_Mid_Pass_Flush_Count(void);
	static std::uint64_t Stat_Voxel_Cache_Reset_Flushes(void);
	static std::uint64_t Stat_Cross_Band_Commands(void);
	static std::uint64_t Stat_Pose_Cache_Hits(void);
	static std::uint64_t Stat_Pose_Cache_Decodes(void);
	static void Reset_Stats(void);
};

#endif // RA2_MODERN_BUILD
