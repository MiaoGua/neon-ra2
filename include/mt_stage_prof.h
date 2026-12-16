// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#ifdef RA2_MODERN_BUILD
#pragma once

#include <cstdint>

enum class MTProfStage : unsigned {
	Main_MapInput, Main_RenderCommitted, Main_LayerSort, Main_InterpPrev, Main_InterpCurr, Main_DeferredDel,
	Render_Pan, Render_Bg, Render_Sidebar, Render_PanHistory, Render_Fg, Render_Hud1, Render_Hud2,
	Render_Hud3, Render_BlitDisplay, Render_EndPassSnap,
	Sim_PrecomputeTotal, Sim_PrecomputeScan, Sim_PrecomputeResolve, Sim_PrecomputeFlow, Sim_PrecomputeAStar,
	Sim_BeginWave, Sim_UnitLoop, Sim_PostUnitLoop, Sim_ApproachTarget, Sim_ScanGround,
	Subframe_Total, Subframe_BgBlit, Subframe_Replay, Subframe_VisBlit, Subframe_Present,
	Render_FgMidFlush, Render_FgFinalFlush, Flow_BuildReverse, Flow_TracePaths,
	Scan_Validate, Scan_Changed, Scan_Fallback,
	Count
};

enum class MTProfCounter : unsigned {
	PanHistorySkipped, PanHistoryCopied, Hud1Touched, Hud2Touched, Hud3Touched, CleanDepthCopied,
	WalkCacheHits, WalkCacheMisses, FlowClusters, FlowSolved, AStarRuns, WaveCaptures, WaveRequests,
	SubframeCount, TickCount,
	OptAAbortMidFlush, OptAAbortBeginPass, OptAAbortTargetLost, OptAAbortVoxelReset,
	FlowEligHardAvoid, FlowEligOther, FlowFallbackSpecial, FlowFallbackLocal, FlowFallbackNoCluster,
	ScanZeroHits, WorldOptSkipped,
	Count
};

namespace MTStageProf {
namespace Detail {
	extern bool const Active;
	std::uint64_t Now() noexcept;
	void Record(MTProfStage stage, std::uint64_t start) noexcept;
	void Increment(MTProfCounter counter, std::uint64_t delta) noexcept;
}

inline bool Enabled() noexcept { return Detail::Active; }

inline void Add_Counter(MTProfCounter counter, std::uint64_t delta = 1) noexcept
{
	if (Enabled()) Detail::Increment(counter, delta);
}

struct ScopedStage {
	explicit ScopedStage(MTProfStage stage) noexcept : Stage(stage)
	{
		if (Enabled()) Start = Detail::Now();
	}

	~ScopedStage() noexcept
	{
		if (Enabled()) Detail::Record(Stage, Start);
	}

	ScopedStage(ScopedStage const &) = delete;
	ScopedStage & operator=(ScopedStage const &) = delete;

private:
	MTProfStage Stage;
	std::uint64_t Start;
};

constexpr unsigned MidFlushStackDepth = 6;
void Record_Mid_Flush_Caller(void const * ret_addr = nullptr) noexcept;
void Dump();
}
#endif
