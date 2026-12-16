// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#ifdef RA2_MODERN_BUILD
#include "mt_stage_prof.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <windows.h>

namespace MTStageProf {
namespace {
constexpr unsigned StageCount = static_cast<unsigned>(MTProfStage::Count);
constexpr unsigned CounterCount = static_cast<unsigned>(MTProfCounter::Count);
constexpr char const * StageNames[] = {
	"Main_MapInput", "Main_RenderCommitted", "Main_LayerSort", "Main_InterpPrev", "Main_InterpCurr", "Main_DeferredDel",
	"Render_Pan", "Render_Bg", "Render_Sidebar", "Render_PanHistory", "Render_Fg", "Render_Hud1", "Render_Hud2",
	"Render_Hud3", "Render_BlitDisplay", "Render_EndPassSnap",
	"Sim_PrecomputeTotal", "Sim_PrecomputeScan", "Sim_PrecomputeResolve", "Sim_PrecomputeFlow", "Sim_PrecomputeAStar",
	"Sim_BeginWave", "Sim_UnitLoop", "Sim_PostUnitLoop", "Sim_ApproachTarget", "Sim_ScanGround",
	"Subframe_Total", "Subframe_BgBlit", "Subframe_Replay", "Subframe_VisBlit", "Subframe_Present",
	"Render_FgMidFlush", "Render_FgFinalFlush", "Flow_BuildReverse", "Flow_TracePaths",
	"Scan_Validate", "Scan_Changed", "Scan_Fallback"
};
constexpr char const * CounterNames[] = {
	"PanHistorySkipped", "PanHistoryCopied", "Hud1Touched", "Hud2Touched", "Hud3Touched", "CleanDepthCopied",
	"WalkCacheHits", "WalkCacheMisses", "FlowClusters", "FlowSolved", "AStarRuns", "WaveCaptures", "WaveRequests",
	"SubframeCount", "TickCount",
	"OptAAbortMidFlush", "OptAAbortBeginPass", "OptAAbortTargetLost", "OptAAbortVoxelReset",
	"FlowEligHardAvoid", "FlowEligOther", "FlowFallbackSpecial", "FlowFallbackLocal", "FlowFallbackNoCluster",
	"ScanZeroHits", "WorldOptSkipped"
};
static_assert(sizeof(StageNames) / sizeof(*StageNames) == StageCount);
static_assert(sizeof(CounterNames) / sizeof(*CounterNames) == CounterCount);
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
std::atomic<std::uint64_t> TotalQpc[StageCount]{};
std::atomic<std::uint64_t> Calls[StageCount]{};
std::atomic<std::uint64_t> Counters[CounterCount]{};
using MidFlushStack = std::array<std::uintptr_t, MidFlushStackDepth>;
struct MidFlushCaller {
	MidFlushStack Rvas{};
	std::uint64_t Count{0};
};
SRWLOCK MidFlushLock = SRWLOCK_INIT;
std::array<MidFlushCaller, 16> MidFlushCallers{};
std::string OutputPath;
void __cdecl Dump_AtExit() { Dump(); }
}

namespace Detail {
bool const Active = [] {
	char const * path = std::getenv("RA2_STAGE_PROFILE");
	if (!path || !*path) return false;
	OutputPath = path;
	return std::atexit(Dump_AtExit) == 0;
}();

std::uint64_t Now() noexcept
{
	LARGE_INTEGER value;
	QueryPerformanceCounter(&value);
	return static_cast<std::uint64_t>(value.QuadPart);
}

void Record(MTProfStage stage, std::uint64_t start) noexcept
{
	auto const elapsed = Now() - start;
	unsigned const i = static_cast<unsigned>(stage);
	TotalQpc[i].fetch_add(elapsed, std::memory_order_relaxed);
	Calls[i].fetch_add(1, std::memory_order_relaxed);
}

void Increment(MTProfCounter counter, std::uint64_t delta) noexcept
{
	auto const next = Counters[static_cast<unsigned>(counter)].fetch_add(delta, std::memory_order_relaxed) + delta;
	if (counter == MTProfCounter::TickCount && (next == 1 || (next % 30) == 0)) {
		Dump();
	}
}
}

#ifdef _MSC_VER
__declspec(noinline)
#endif
void Record_Mid_Flush_Caller(void const * ret_addr) noexcept
{
	if (!Enabled()) return;
	static auto const base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
	void * frames[8]{};
	unsigned const captured = CaptureStackBackTrace(0, 8, frames, nullptr);
	MidFlushStack stack{};
	unsigned first = 2;
	if (ret_addr) {
		for (unsigned i = 0; i < captured; ++i) {
			if (frames[i] == ret_addr) {
				first = i;
				break;
			}
		}
	}
	for (unsigned i = 0; i < stack.size() && first + i < captured; ++i) {
		stack[i] = reinterpret_cast<std::uintptr_t>(frames[first + i]) - base;
	}
	if (ret_addr) stack[0] = reinterpret_cast<std::uintptr_t>(ret_addr) - base;
	else if (captured <= first) return;

	AcquireSRWLockExclusive(&MidFlushLock);
	for (auto & entry : MidFlushCallers) {
		if (!entry.Count) entry.Rvas = stack;
		if (entry.Rvas == stack) {
			++entry.Count;
			break;
		}
	}
	ReleaseSRWLockExclusive(&MidFlushLock);
}

void Dump()
{
	if (!Enabled()) return;
	LARGE_INTEGER frequency;
	if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) return;
	auto * file = std::fopen(OutputPath.c_str(), "w");
	if (!file) return;

	auto const ticks = Counters[static_cast<unsigned>(MTProfCounter::TickCount)].load(std::memory_order_relaxed);
	double const ms_per_count = 1000.0 / frequency.QuadPart;
	std::fprintf(file, "%-26s %14s %16s %14s\n", "Stage", "Calls", "TotalMs", "MsPerTick");
	for (unsigned i = 0; i < StageCount; ++i) {
		double const ms = TotalQpc[i].load(std::memory_order_relaxed) * ms_per_count;
		std::fprintf(file, "%-26s %14llu %16.3f %14.6f\n", StageNames[i],
			static_cast<unsigned long long>(Calls[i].load(std::memory_order_relaxed)), ms, ticks ? ms / ticks : 0.0);
	}
	std::fprintf(file, "\n%-26s %14s\n", "Counters", "Value");
	for (unsigned i = 0; i < CounterCount; ++i) {
		std::fprintf(file, "%-26s %14llu\n", CounterNames[i],
			static_cast<unsigned long long>(Counters[i].load(std::memory_order_relaxed)));
	}
	AcquireSRWLockShared(&MidFlushLock);
	auto const callers = MidFlushCallers;
	ReleaseSRWLockShared(&MidFlushLock);
	std::fprintf(file, "\n%-18s %-18s %-18s %-18s %-18s %-18s %14s\n",
		"MidFlushCallerRVA", "RVA2", "RVA3", "RVA4", "RVA5", "RVA6", "Calls");
	for (auto const & entry : callers) {
		if (!entry.Count) break;
		for (auto rva : entry.Rvas) {
			std::fprintf(file, "0x%-16llX ", static_cast<unsigned long long>(rva));
		}
		std::fprintf(file, "%14llu\n", static_cast<unsigned long long>(entry.Count));
	}
	std::fclose(file);
}
}
#endif
