// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"

#ifdef RA2_MODERN_BUILD

#include "mt_interp.h"
#include "_map.h"
#include "_rand.h"
#include "_tactica.h"
#include "aircraft.h"
#include "anim.h"
#include "bullet.h"
#include "infantry.h"
#include "ini.h"
#include "mouse.h"
#include "mt_combat.h"
#include "mt_runtime.h"
#include "scenario.h"
#include "tactical.h"
#include "unit.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
using Pose = MTInterp::Pose;

struct Entry {
	ObjectClass * Object;
	Pose Current;
	int CurrentSlot;
	int PreviousSlot;
	Coord Original{0, 0, 0};
	int PaintedPrimary{-1}, PaintedSecondary{-1};
	int OffsetX{}, OffsetY{};
	bool Applied{}, HasOffset{};
};

struct FacingBinding {
	FacingClass const * Facing;
	Entry * Owner;
	int const * Heading;
};

std::vector<FacingBinding> facing_bindings;
bool facing_bindings_ready = false;

struct CaptureChunk {
	std::vector<Entry> Entries;
	int Next{}, End{};
};

struct History {
	std::vector<Pose> Previous;
	mutable std::vector<std::pair<int, int>> PreviousByID;
	mutable bool PreviousByIDReady{false};
	std::vector<Entry> Entries;
	std::array<CaptureChunk, 16> Chunks;

	void Ensure_Previous_Index() const
	{
		if (PreviousByIDReady) return;
		PreviousByID.clear();
		PreviousByID.reserve(Previous.size());
		for (size_t i = 0; i < Previous.size(); ++i) {
			if (Previous[i].UniqueID <= 0) continue;
			PreviousByID.emplace_back(Previous[i].UniqueID, static_cast<int>(i));
		}
		std::sort(PreviousByID.begin(), PreviousByID.end());
		PreviousByIDReady = true;
	}

	int Find_Previous_ReadOnly(int slot, int id) const
	{
		if (static_cast<size_t>(slot) < Previous.size() && Previous[slot].UniqueID == id) return slot;
		if (!PreviousByIDReady) return -1;
		const auto match = std::lower_bound(PreviousByID.begin(), PreviousByID.end(), id,
			[](auto const & indexed, int key) { return indexed.first < key; });
		return match != PreviousByID.end() && match->first == id ? match->second : -1;
	}

	int Find_Previous(int slot, int id) const
	{
		int const match = Find_Previous_ReadOnly(slot, id);
		if (match >= 0 || PreviousByIDReady) return match;
		Ensure_Previous_Index();
		return Find_Previous_ReadOnly(slot, id);
	}
};

std::array<History, 4> histories;
struct AnimVisibility {
	AnimClass * Anim;
	int UniqueID;
	bool Invisible;
};
std::vector<AnimVisibility> saved_visibility;
bool enabled = true;
int max_fps = 144;
float fraction;
unsigned render_depth;
thread_local unsigned pose_depth;
bool offsets_valid;
ScenarioClass * captured_scene;
Random2Class * saved_generator;
static_assert(std::is_trivially_copyable_v<Random2Class>);
std::array<std::byte, sizeof(Random2Class)> saved_random;
std::array<std::byte, sizeof(Random2Class)> saved_visual_random;

template<typename Visit>
void Visit_Registries(Visit visit)
{
	visit(histories[0], RTTI_UNIT, Units);
	visit(histories[1], RTTI_INFANTRY, Infantry);
	visit(histories[2], RTTI_AIRCRAFT, Aircraft);
	visit(histories[3], RTTI_BULLET, Bullets);
}

Pose Read_Pose(ObjectClass const & object, RTTIType type)
{
	Pose pose;
	pose.Type = type;
	pose.UniqueID = object.ID;
	pose.X = object.Position.X;
	pose.Y = object.Position.Y;
	pose.Z = object.Position.Z;
	pose.Height = object.Get_Height();
	pose.Layer = object.In_Which_Layer();
	pose.InLimbo = object.IsInLimbo;
	pose.Health = object.Strength;
	pose.OnBridge = object.IsOnBridge;
	pose.Falling = object.IsFalling;
	if (type != RTTI_BULLET) {
		auto const & techno = static_cast<TechnoClass const &>(object);
		pose.Primary = static_cast<std::uint16_t>(techno.PrimaryFacing.Current().Facing);
		pose.Secondary = static_cast<std::uint16_t>(techno.SecondaryFacing.Current().Facing);
		pose.Sinking = techno.IsSinking;
		pose.WarpingIn = techno.IsWarpingIn();
		pose.WarpingOut = techno.IsBeingWarpedOut();
	}
	return pose;
}

bool Trackable(ObjectClass const * object)
{
	return object && object->IsActive && !object->IsInLimbo && object->ID > 0;
}

bool Can_Parallel_Capture(int n)
{
	return n >= 512 && !MTRuntime::In_Parallel_Region() && MTRuntime::Worker_Count() > 1;
}

template<typename T>
bool Still_Registered(Entry & entry, DynamicVectorClass<T *> const & objects)
{
	int slot = entry.CurrentSlot;
	if (slot >= objects.Count() || objects[slot] != entry.Object) {
		for (slot = 0; slot < objects.Count() && objects[slot] != entry.Object; ++slot) {}
		if (slot == objects.Count()) return false;
		entry.CurrentSlot = slot;
	}
	return objects[slot]->ID == entry.Current.UniqueID;
}

void Ensure_Facing_Bindings_Ready()
{
	if (facing_bindings_ready) return;
	facing_bindings.clear();
	Visit_Registries([](History & history, RTTIType type, auto const & objects) {
		if (type == RTTI_BULLET) return;
		for (Entry & entry : history.Entries) {
			if (!Still_Registered(entry, objects)) continue;
			auto const & techno = static_cast<TechnoClass const &>(*entry.Object);
			facing_bindings.push_back({&techno.PrimaryFacing, &entry, &entry.PaintedPrimary});
			facing_bindings.push_back({&techno.SecondaryFacing, &entry, &entry.PaintedSecondary});
		}
	});
	std::ranges::sort(facing_bindings, {}, &FacingBinding::Facing);
	facing_bindings_ready = true;
}

void Apply(Entry & entry, Pose const & previous, RTTIType type)
{
	auto & object = *entry.Object;
	Pose live = Read_Pose(object, type);
	Pose endpoint = entry.Current;
	// Frame-based rotation timers advance when the completed tick increments Frame.
	endpoint.Primary = live.Primary;
	endpoint.Secondary = live.Secondary;
	if (!(live == endpoint)) return;

	Pose painted = MTInterp::Interpolate(&previous, endpoint, fraction);
	bool moved = painted.X != live.X || painted.Y != live.Y || painted.Z != live.Z;
	if (!moved && painted.Primary == live.Primary && painted.Secondary == live.Secondary) return;

	Coord position(painted.X, painted.Y, painted.Z);
	if (moved && Scen && Scen->Special.IsFogOfWar &&
		(Map.Is_Fogged(object.Position) || Map.Is_Fogged(position) ||
		 Map.Is_Fogged(Coord(previous.X, previous.Y, previous.Z)))) return;

	Point2D committed_pixel(0, 0);
	if (TacticalMap) committed_pixel = TacticalMap->Coord_To_Pixel_Absolute(object.Render_Coord());
	entry.Original = object.Position;
	entry.PaintedPrimary = painted.Primary != live.Primary ? painted.Primary : -1;
	entry.PaintedSecondary = painted.Secondary != live.Secondary ? painted.Secondary : -1;
	entry.Applied = true;
	object.Position = position;
	if (TacticalMap) {
		Point2D pixel = TacticalMap->Coord_To_Pixel_Absolute(object.Render_Coord());
		entry.OffsetX = pixel.X - committed_pixel.X;
		entry.OffsetY = pixel.Y - committed_pixel.Y;
		entry.HasOffset = true;
	}
}
}

void MTInterp::Configure_From_INI(INIClass const & ini)
{
	Set_Enabled(ini.Get_Bool("MultiThreading", "EnableRenderInterpolation", true));
	int fps = ini.Get_Int("MultiThreading", "MaxRenderFPS", 144);
	if (char const * env_fps = std::getenv("RA2_MAX_RENDER_FPS"); env_fps != nullptr && env_fps[0] != '\0') {
		char * end = nullptr;
		long const parsed = std::strtol(env_fps, &end, 10);
		if (end != env_fps && *end == '\0') {
			fps = static_cast<int>(parsed);
		}
	}
	Set_Max_Render_FPS(fps);
}

void MTInterp::Set_Enabled(bool value)
{
	enabled = value;
	if (!enabled && !render_depth) Reset();
}

bool MTInterp::Is_Enabled() { return enabled; }
void MTInterp::Set_Max_Render_FPS(int fps) { max_fps = Normalize_FPS(fps); }
int MTInterp::Max_Render_FPS() { return max_fps; }
bool MTInterp::Is_Subframe_Render() { return render_depth != 0; }

void MTInterp::Reset()
{
	while (render_depth) End_Subframe_Render();
	facing_bindings.clear();
	facing_bindings_ready = false;
	for (History & history : histories) {
		history.Previous.clear();
		history.PreviousByID.clear();
		history.PreviousByIDReady = false;
		history.Entries.clear();
	}
	offsets_valid = false;
	captured_scene = nullptr;
}

void MTInterp::Capture_Previous()
{
	facing_bindings.clear();
	facing_bindings_ready = false;
	captured_scene = Scen;
	offsets_valid = false;
	Visit_Registries([](History & history, RTTIType type, auto const & objects) {
		int const n = objects.Count();
		history.Entries.clear();
		history.Previous.resize(n);
		history.PreviousByIDReady = false;
		auto capture = [&](int begin, int end, int) {
			for (int i = begin; i < end; ++i) {
				auto * object = objects[i];
				history.Previous[i] = Trackable(object) ? Read_Pose(*object, type) : Pose{};
			}
		};
		if (Can_Parallel_Capture(n)) MTRuntime::Parallel_For(n, 256, capture);
		else capture(0, n, 0);
	});
}

void MTInterp::Capture_Current()
{
	facing_bindings.clear();
	facing_bindings_ready = false;
	Visit_Registries([](History & history, RTTIType type, auto const & objects) {
		history.Entries.clear();
		if (captured_scene != Scen) return;
		int const n = objects.Count();
		history.Entries.reserve(n);
		bool const parallel = Can_Parallel_Capture(n);
		auto capture = [&](int begin, int end, std::vector<Entry> & entries) {
			for (int i = begin; i < end; ++i) {
				ObjectClass * object = objects[i];
				if (!Trackable(object)) continue;
				int const previous_slot = parallel ? history.Find_Previous_ReadOnly(i, object->ID)
				                                   : history.Find_Previous(i, object->ID);
				if (previous_slot < 0) {
					if (!history.PreviousByIDReady) return i;
					continue;
				}
				Pose current = Read_Pose(*object, type);
				if (current == history.Previous[previous_slot]) {
					if (type == RTTI_BULLET) continue;
					auto const * techno = static_cast<TechnoClass const *>(object);
					if (!techno->PrimaryFacing.Is_Rotating() && !techno->SecondaryFacing.Is_Rotating()) continue;
				}
				entries.push_back(Entry{object, current, i, previous_slot});
			}
			return end;
		};
		if (!parallel) {
			capture(0, n, history.Entries);
			return;
		}

		int const num_chunks = std::clamp(n / 256, 1, static_cast<int>(history.Chunks.size()));
		int const chunk_size = n / num_chunks;
		for (int c = 0; c < num_chunks; ++c) {
			auto & chunk = history.Chunks[c];
			chunk.Next = c * chunk_size;
			chunk.End = c + 1 == num_chunks ? n : chunk.Next + chunk_size;
			chunk.Entries.clear();
			chunk.Entries.reserve(chunk.End - chunk.Next);
		}
		auto capture_chunks = [&](int begin, int end, int) {
			for (int c = begin; c < end; ++c) {
				auto & chunk = history.Chunks[c];
				if (chunk.Next == chunk.End) continue;
				chunk.Next = capture(chunk.Next, chunk.End, chunk.Entries);
			}
		};
		MTRuntime::Parallel_For(num_chunks, 1, capture_chunks);
		// Chunks resume at the first unmatched slot after the caller builds the ID index.
		if (std::any_of(history.Chunks.begin(), history.Chunks.begin() + num_chunks,
			[](CaptureChunk const & chunk) { return chunk.Next < chunk.End; })) {
			history.Ensure_Previous_Index();
			MTRuntime::Parallel_For(num_chunks, 1, capture_chunks);
		}
		for (int c = 0; c < num_chunks; ++c) {
			auto const & entries = history.Chunks[c].Entries;
			history.Entries.insert(history.Entries.end(), entries.begin(), entries.end());
		}
	});
}

void MTInterp::Begin_Subframe_Render(float alpha)
{
	if (render_depth++ != 0) return;
	saved_visibility.resize(Anims.Count());
	for (int i = 0; i < Anims.Count(); ++i) {
		AnimClass * anim = Anims[i];
		saved_visibility[i] = {anim, anim ? anim->ID : 0, anim && anim->Invisible};
	}
	fraction = alpha;
	saved_generator = Scen ? &Scen->RandomNumber : nullptr;
	if (saved_generator) std::memcpy(saved_random.data(), saved_generator, saved_random.size());
	std::memcpy(saved_visual_random.data(), &Randomizer::Global, saved_visual_random.size());
}

void MTInterp::End_Subframe_Render()
{
	if (!render_depth || --render_depth) return;
	while (pose_depth) Restore_Subframe_Poses();
	for (size_t i = 0; i < saved_visibility.size(); ++i) {
		auto const & saved = saved_visibility[i];
		if (!saved.Anim) continue;
		if ((i >= static_cast<size_t>(Anims.Count()) || Anims[static_cast<int>(i)] != saved.Anim) &&
			Anims.ID(saved.Anim) < 0) continue;
		if (saved.Anim->ID == saved.UniqueID) saved.Anim->Invisible = saved.Invisible;
	}
	saved_visibility.clear();
	std::memcpy(&Randomizer::Global, saved_visual_random.data(), saved_visual_random.size());
	if (saved_generator) {
		std::memcpy(saved_generator, saved_random.data(), saved_random.size());
		saved_generator = nullptr;
	}
}

void MTInterp::Apply_Subframe_Poses()
{
	if (!render_depth || captured_scene != Scen) {
		offsets_valid = false;
		return;
	}
	if (pose_depth++ != 0) return;
	Ensure_Facing_Bindings_Ready();
	offsets_valid = true;
	Visit_Registries([](History & history, RTTIType type, auto const & objects) {
		for (Entry & entry : history.Entries) {
			entry.HasOffset = false;
			if (!Still_Registered(entry, objects) || !Trackable(entry.Object)) continue;
			Apply(entry, history.Previous[entry.PreviousSlot], type);
		}
	});
}

void MTInterp::Restore_Subframe_Poses()
{
	if (!pose_depth || --pose_depth) return;
	Visit_Registries([](History & history, RTTIType, auto const & objects) {
		for (Entry & entry : history.Entries) {
			if (!entry.Applied) continue;
			if (Still_Registered(entry, objects)) {
				entry.Object->Position = entry.Original;
			}
			entry.Applied = false;
		}
	});
}

bool MTInterp::Painted_Facing(FacingClass const & facing, std::uint16_t & heading)
{
	if (!pose_depth) return false;
	const auto it = std::ranges::lower_bound(facing_bindings, &facing, {}, &FacingBinding::Facing);
	if (it == facing_bindings.end() || it->Facing != &facing || !it->Owner->Applied || *it->Heading < 0) return false;

	Entry & entry = *it->Owner;
	switch (entry.Current.Type) {
	case RTTI_UNIT:     if (!Still_Registered(entry, Units)) return false; break;
	case RTTI_INFANTRY: if (!Still_Registered(entry, Infantry)) return false; break;
	case RTTI_AIRCRAFT: if (!Still_Registered(entry, Aircraft)) return false; break;
	default: return false;
	}
	heading = static_cast<std::uint16_t>(*it->Heading);
	return true;
}

bool MTInterp::Painted_Offset(ObjectClass const & object, int & dx, int & dy)
{
	dx = dy = 0;
	if (!offsets_valid || !Trackable(&object) || captured_scene != Scen) return false;
	for (auto const & history : histories) {
		for (auto const & entry : history.Entries) {
			if (entry.Object == &object && entry.Current.UniqueID == object.ID && entry.HasOffset) {
				dx = entry.OffsetX;
				dy = entry.OffsetY;
				return true;
			}
		}
	}
	return false;
}

bool MTInterp::Compute_Async_Velocity(ObjectClass const & object, int & out_vel_x, int & out_vel_y, int & out_vel_z_row0)
{
	out_vel_x = 0;
	out_vel_y = 0;
	out_vel_z_row0 = 0;
	if (!enabled || !TacticalMap || captured_scene != Scen || !Trackable(&object)) {
		return false;
	}

	RTTIType const type = object.Fetch_RTTI();
	History const * hist = nullptr;
	switch (type) {
	case RTTI_UNIT:     hist = &histories[0]; break;
	case RTTI_INFANTRY: hist = &histories[1]; break;
	case RTTI_AIRCRAFT: hist = &histories[2]; break;
	case RTTI_BULLET:   hist = &histories[3]; break;
	default:            return false;
	}

	int const prev_slot = hist->Find_Previous(0, object.ID);
	if (prev_slot < 0 || static_cast<std::size_t>(prev_slot) >= hist->Previous.size()) {
		return false;
	}
	Pose const & prev = hist->Previous[static_cast<std::size_t>(prev_slot)];
	if (prev.Type != type || prev.UniqueID != object.ID || prev.InLimbo || object.IsInLimbo
		|| prev.Layer != object.In_Which_Layer() || prev.OnBridge != object.IsOnBridge
		|| prev.Falling || object.IsFalling) {
		return false;
	}
	if (type != RTTI_BULLET) {
		if (prev.Health <= 0 || object.Strength <= 0 || prev.Sinking || prev.WarpingIn || prev.WarpingOut) {
			return false;
		}
		auto const & techno = static_cast<TechnoClass const &>(object);
		if (techno.IsSinking || techno.IsWarpingIn() || techno.IsBeingWarpedOut()) {
			return false;
		}
	}

	Coord const pos_curr = object.Position;
	double const wx = static_cast<double>(pos_curr.X) - prev.X;
	double const wy = static_cast<double>(pos_curr.Y) - prev.Y;
	double const wz = static_cast<double>(pos_curr.Z) - prev.Z;
	if (wx * wx + wy * wy + wz * wz > 512.0 * 512.0) {
		return false;
	}
	if ((wx != 0.0 || wy != 0.0 || wz != 0.0) && Scen && Scen->Special.IsFogOfWar) {
		if (Map.Is_Fogged(pos_curr) || Map.Is_Fogged(Coord(prev.X, prev.Y, prev.Z))) {
			return false;
		}
	}

	Coord const render_curr = object.Render_Coord();
	Coord const render_bias = render_curr - pos_curr;
	Coord const render_prev(prev.X + render_bias.X, prev.Y + render_bias.Y, prev.Z + render_bias.Z);

	Point2D const px_curr = TacticalMap->Coord_To_Pixel_Absolute(render_curr);
	Point2D const px_prev = TacticalMap->Coord_To_Pixel_Absolute(render_prev);
	int const vx = px_curr.X - px_prev.X;
	int const vy = px_curr.Y - px_prev.Y;
	if ((vx == 0 && vy == 0) || std::abs(vx) > 96 || std::abs(vy) > 96) {
		return false;
	}

	Point2D const flat_curr = TacticalMap->Coord_To_Pixel_Absolute(Coord(render_curr.X, render_curr.Y, 0));
	Point2D const flat_prev = TacticalMap->Coord_To_Pixel_Absolute(Coord(render_prev.X, render_prev.Y, 0));
	out_vel_x = vx;
	out_vel_y = vy;
	out_vel_z_row0 = -(flat_curr.Y - flat_prev.Y);
	return true;
}

#endif
