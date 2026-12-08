// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifdef RA2_MODERN_BUILD

#include "rtti.hh"

#include <cmath>
#include <cstdint>

class FacingClass;
class INIClass;
class ObjectClass;

class MTInterp {
public:
	struct Pose {
		RTTIType Type{};
		int UniqueID{};
		int X{}, Y{}, Z{}, Height{}, Layer{}, Health{1};
		std::uint16_t Primary{}, Secondary{};
		bool OnBridge{}, InLimbo{}, Sinking{}, Falling{}, WarpingIn{}, WarpingOut{};
		bool operator==(Pose const &) const = default;
	};

	static void Configure_From_INI(INIClass const & ini);
	static void Set_Enabled(bool enabled);
	static bool Is_Enabled(void);
	static void Set_Max_Render_FPS(int fps);
	static int Max_Render_FPS(void);
	static void Reset(void);

	static void Capture_Previous(void);
	static void Capture_Current(void);
	static bool Is_Subframe_Render(void);
	static bool Painted_Facing(FacingClass const & facing, std::uint16_t & heading);
	static bool Painted_Offset(ObjectClass const & object, int & dx, int & dy);
	static bool Compute_Async_Velocity(ObjectClass const & object, int & out_vel_x, int & out_vel_y, int & out_vel_z_row0);
	static void Begin_Subframe_Render(float alpha);
	static void End_Subframe_Render(void);
	static void Apply_Subframe_Poses(void);
	static void Restore_Subframe_Poses(void);

	class ScopedSubframeRender {
	public:
		explicit ScopedSubframeRender(float alpha) { Begin_Subframe_Render(alpha); }
		~ScopedSubframeRender() { End_Subframe_Render(); }
		ScopedSubframeRender(ScopedSubframeRender const &) = delete;
		ScopedSubframeRender & operator=(ScopedSubframeRender const &) = delete;
	};

	class ScopedSubframePoseGuard {
	public:
		ScopedSubframePoseGuard() { Apply_Subframe_Poses(); }
		~ScopedSubframePoseGuard() { Restore_Subframe_Poses(); }
		ScopedSubframePoseGuard(ScopedSubframePoseGuard const &) = delete;
		ScopedSubframePoseGuard & operator=(ScopedSubframePoseGuard const &) = delete;
	};

	static constexpr int Normalize_FPS(int fps)
	{
		return fps <= 0 ? 0 : fps < 30 ? 30 : fps > 1000 ? 1000 : fps;
	}

	static std::uint16_t Interpolate_Facing(std::uint16_t from, std::uint16_t to, float alpha)
	{
		auto delta = static_cast<std::int16_t>(to - from);
		return static_cast<std::uint16_t>(from + std::lround(delta * alpha));
	}

	static Pose Interpolate(Pose const * prev, Pose const & curr, float alpha)
	{
		if (!prev || prev->Type != curr.Type ||
			prev->UniqueID != curr.UniqueID || prev->Layer != curr.Layer ||
			prev->OnBridge != curr.OnBridge || prev->InLimbo || curr.InLimbo ||
			(curr.Type != RTTI_BULLET && (prev->Health <= 0 || curr.Health <= 0)) ||
			prev->Sinking || curr.Sinking ||
			prev->Falling || curr.Falling || prev->WarpingIn || curr.WarpingIn ||
			prev->WarpingOut || curr.WarpingOut || !(alpha < 1.0f)) {
			return curr;
		}
		const double dx = static_cast<double>(curr.X) - prev->X;
		const double dy = static_cast<double>(curr.Y) - prev->Y;
		const double dz = static_cast<double>(curr.Z) - prev->Z;
		if (dx * dx + dy * dy + dz * dz > 512.0 * 512.0) return curr;
		if (alpha < 0.0f) alpha = 0.0f;
		Pose pose = curr;
		pose.X = prev->X + std::lround(dx * alpha);
		pose.Y = prev->Y + std::lround(dy * alpha);
		pose.Z = prev->Z + std::lround(dz * alpha);
		pose.Height = static_cast<int>(prev->Height +
			std::round((static_cast<double>(curr.Height) - prev->Height) * alpha));
		pose.Primary = Interpolate_Facing(prev->Primary, curr.Primary, alpha);
		pose.Secondary = Interpolate_Facing(prev->Secondary, curr.Secondary, alpha);
		return pose;
	}
};

#endif
