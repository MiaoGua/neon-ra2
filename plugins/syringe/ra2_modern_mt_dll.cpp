// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors

#include "syringe_plugin.h"
#include "mt_blit_avx2.h"
#include "mt_runtime.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <ddraw.h>
#include <cmath>
#include <vector>
#include "always.h"
#include "ini.h"

using namespace ra2mt;
using Address = std::uintptr_t;
static_assert(sizeof(Address) == 4);

// The worker pool's engine-INI overload reads game-owned INI objects through their retail methods.
int INIClass::Get_Int(const char *section, const char *key, int fallback) const {
    using Get = int (__thiscall *)(const INIClass *, const char *, const char *, int);
    return reinterpret_cast<Get>(0x5276D0)(this, section, key, fallback);
}

bool INIClass::Get_Bool(const char *section, const char *key, bool fallback) const {
    using Get = bool (__thiscall *)(const INIClass *, const char *, const char *, bool);
    return reinterpret_cast<Get>(0x5295F0)(this, section, key, fallback);
}

namespace SyringeFeatures {
extern "C" {
    __declspec(dllexport) bool ESPModification = false;
    __declspec(dllexport) bool ZFPreservation = false;
    __declspec(dllexport) bool ReladdrInstructionFixup = false;
}
}

#pragma section(".syhks00", read)
#pragma section(".syexe00", read)
extern "C" {
    extern __declspec(allocate(".syhks00")) const SyringeHook MTSyringeHooks[] = {
        {ground_hook, 6, "MTGroundScan"},
        {ground_spiral_hook, 6, "MTGroundSpiralSkip"},
        {sidebar_hook, 6, "MTSidebarPresent"},
        {dsurface_blit_hook, 8, "MTDSurfaceBlit"},
        {xsurface_blit_hook, 7, "MTXSurfaceBlit"},
        {xsurface_fill_hook, 7, "MTXSurfaceFillRect"},
        {voxel_blit_hook, 6, "MTVoxelCacheBlit"},
        {voxel_reset_hook, 5, "MTVoxelCacheReset"},
        {layer_sort_hook, 7, "MTLayerSort"},
        {reveal_area1_hook, 5, "MTRevealArea1"},
        {reveal_area3_hook, 6, "MTRevealArea3"},
        {bullet_create_hook, 6, "MTBulletCreateFast"},
        {bullet_voxel_hook, 6, "MTBulletDrawVoxel"},
        {bullet_voxel_store_hook, 6, "MTBulletDrawVoxelStore"},
        {detach_bullet_hook, 5, "MTDetachBulletFast"},
        {ionblast_draw_hook, 5, "MTIonBlastDrawAll"},
        {infantry_draw_hook, 6, "MTInfantryDrawFast"},
        {outlist_mission4_hook, 10, "MTOutListMission4"},
        {outlist_mission6_hook, 10, "MTOutListMission6"},
        {outlist_techno_hook, 10, "MTOutListTechno"},
        {queue_ai_normal_hook, 7, "MTQueueAINormal"},
        {queue_ai_multi_hook, 5, "MTQueueAIMulti"},
        {add_selectable_hook, 6, "MTAddSelectable"},
        {detach_selectable_hook, 5, "MTDetachSelectable"},
        {rubber_band_extra_hook, 6, "MTRubberBandExtra"},
        {select_at_extra_hook, 5, "MTSelectAtExtra"},
        {select_these_extra_hook, 10, "MTSelectTheseExtra"},
        {selectable_count_hook, 6, "MTSelectableCount"},
        {selectable_object_hook, 7, "MTSelectableObject"},
        {calc_pitch_hook, 7, "MTCalcProjectilePitch"},
        {arcing_fire_hook, 7, "MTArcingFireFix"},
        {walk_arrive_hook, 9, "MTWalkArrive"},
        {walk_clamp_hook, 7, "MTWalkStepClamp"},
        {mech_arrive_hook, 9, "MTMechArrive"},
        {mech_clamp_hook, 7, "MTMechStepClamp"},
        {reset_selectables_hook, 10, "MTResetSelectables"},
        {find_path_start_hook, 5, "MTFindPathStart"},
        {find_path_end1_hook, 6, "MTFindPathEnd1"},
        {find_path_end2_hook, 7, "MTFindPathEnd2"},
        {walk_path_delay1_hook, 6, "MTWalkPathDelay1"},
        {walk_path_delay2_hook, 6, "MTWalkPathDelay2"},
        {drive_path_delay1_hook, 6, "MTDrivePathDelay1"},
        {drive_path_delay2_hook, 6, "MTDrivePathDelay2"},
        {bit_blit_hook, 7, "MTBitBlitFast"},
        {rle_blit_hook, 7, "MTRLEBlitFast"},
        {detach_anim_hook, 5, "MTDetachAnimFast"},
        {select_band_pre_hook, 6, "MTSelectBandPre"},
        {select_band_post_hook, 6, "MTSelectBandPost"},
        {zbuffer_set_hook, 5, "MTZBufferSet"},
        {abuffer_set_hook, 5, "MTABufferSet"},
        {register_dirty_area_hook, 9, "MTRegisterDirtyArea"},
        {begin_object_pass_hook, 6, "MTBeginObjectPass"},
        {flush_object_layer_hook, 6, "MTFlushObjectLayer"},
        {flush_object_post_hook, 5, "MTFlushObjectPost"},
        {auto_flush_fill_hook, 6, "MTAutoFlushFill"},
        {auto_flush_line_hook, 7, "MTAutoFlushLine"},
        {fast_rgb_line_hook, 7, "MTFastRGBLine"},
        {radar_background_hook, 6, "MTRadarBackground"},
        {alpha_shape_draw_hook, 5, "MTAlphaShapeDraw"},
        {vector_find_ptr_hook, 6, "MTVectorFindPtr"},
        {astar_reset_hook, 8, "MTAStarReset"},
        {unreg_subzone_hook, 7, "MTUnregSubzone"},
        {reg_subzone_hook, 7, "MTRegSubzone"},
        {find_path_hier_hook, 6, "MTFastHierPath"},
        {basic_path_reuse_hook, 7, "MTBasicPathReuse"},
        {basic_path_store_hook, 9, "MTBasicPathStore"},
        {adjust_threat_hook, 6, "MTAdjustThreatSafe"},
        {find_path_regular_hook, 7, "MTFastFindPathRegular"},
        {team_ai_unstuck_hook, 6, "MTTeamAIUnstuck"},
        {drive_ai_unstuck_hook, 10, "MTDriveAIUnstuck"},
        {foot_override_mission_hook, 7, "MTFootOverrideMission"},
        {foot_docked_repair_hook, 9, "MTFootDockedRepair"},
        {unit_enter_idle_hook, 6, "MTUnitEnterIdle"},
        {basic_path_keep_hunt_hook, 6, "MTBasicPathKeepHunt"},
        {techno_guard_keep_hunt_hook, 6, "MTTechnoGuardKeepHunt"}
    };
    static_assert(std::size(MTSyringeHooks) == 75);
    extern __declspec(allocate(".syexe00")) const SyringeHost MTRetailHost = {0x098465B3, "gamemd"};
}
#pragma comment(linker, "/include:_MTSyringeHooks")
#pragma comment(linker, "/include:_MTRetailHost")

namespace {

template<class T>
T Read(Address address, unsigned offset = 0) {
    T result;
    std::memcpy(&result, reinterpret_cast<const void *>(address + offset), sizeof(T));
    return result;
}

template<class T>
void Write(Address address, const T &value, unsigned offset = 0) {
    std::memcpy(reinterpret_cast<void *>(address + offset), &value, sizeof(T));
}

template<class Function>
Function Method(Address object, unsigned slot) {
    return Read<Function>(Read<Address>(object), slot);
}

PluginSettings ReadSettings() {
    constexpr auto section = L"MultiThreading";
    constexpr auto md = L".\\RA2MD.INI", mo = L".\\RA2MO.INI", mt = L".\\RA2ModernMT.ini";
    auto flag = [&](const wchar_t *name, bool fallback) {
        wchar_t mo_value[32]{}, md_value[32]{}, value[32]{};
        GetPrivateProfileStringW(section, name, L"", mo_value, 32, mo);
        GetPrivateProfileStringW(section, name, mo_value, md_value, 32, md);
        GetPrivateProfileStringW(section, name, md_value, value, 32, mt);
        if (!_wcsicmp(value, L"true") || !_wcsicmp(value, L"yes") || !wcscmp(value, L"1")) return true;
        if (!_wcsicmp(value, L"false") || !_wcsicmp(value, L"no") || !wcscmp(value, L"0")) return false;
        return fallback;
    };
    PluginSettings s;
    s.allow_unknown = flag(L"AllowUnknownHost", false);
    s.auto_multicore = flag(L"EnableAutoMultiCore", true);
    s.enable_combat = flag(L"EnableMultithreadedCombat", true);
    s.enable_render = flag(L"EnableMultithreadedRender", true);
    s.enable_parallel_sight = flag(L"EnableParallelSight", true);
    s.targeting = flag(L"EnableSyringeTargeting", true);
    s.owner_check = flag(L"EnableSyringeOwnerCheck", false);
    s.present = flag(L"EnableSyringeCoalescePresent", true);
    s.surface_blit = flag(L"EnableSyringeSurfaceBlit", true);
    s.dsurface_blit = flag(L"EnableSyringeDSurfaceBlit", true);
    s.xsurface_blit = flag(L"EnableSyringeXSurfaceBlit", true);
    s.surface_fill = flag(L"EnableSyringeSurfaceFill", true);
    s.voxel_cache = flag(L"EnableSyringeVoxelCache", true);
    s.layer_sort = flag(L"EnableSyringeLayerSort", true);
    s.reveal = flag(L"EnableSyringeReveal", true);
    s.bullet_voxel_cache = flag(L"EnableSyringeBulletVoxelCache", true);
    s.detach_bullet_fast = flag(L"EnableSyringeDetachBulletFast", true);
    s.ionblast_draw = flag(L"EnableSyringeIonBlastDraw", true);
    s.bullet_create_fast = flag(L"EnableSyringeBulletCreateFast", true);
    s.infantry_draw_fast = flag(L"EnableInfantryDrawFast", true);
    s.unlimited_control = flag(L"EnableUnlimitedControl", true);
    s.unlimited_select = flag(L"EnableUnlimitedSelect", true);
    s.arcing_fix = flag(L"EnableArcingFix", true);
    s.fast_walk_fix = flag(L"EnableFastWalkFix", true);
    s.ground_frame_cache = flag(L"EnableGroundFrameCache", true);
    s.ground_spiral_fast = flag(L"EnableGroundSpiralFast", true);
    s.ground_tile_cache = flag(L"EnableGroundTileCache", true);
    s.smooth_path_budget = flag(L"EnableSmoothPathBudget", false);
    s.fast_blitters = flag(L"EnableFastBlitters", true);
    s.detach_anim_fast = flag(L"EnableDetachAnimFast", true);
    s.enable_fast_buffer_clear = flag(L"EnableFastBufferClear", true);
    s.enable_detach_object_fast = flag(L"EnableDetachObjectFast", true);
    s.enable_fast_dirty_area = flag(L"EnableFastDirtyArea", true);
    s.enable_parallel_blit_queue = flag(L"EnableParallelBlitQueue", true);
    s.enable_fast_lasers = flag(L"EnableFastLasers", true);
    s.enable_fast_radar = flag(L"EnableFastRadar", true);
    s.enable_fx_overdraw_dedup = flag(L"EnableFxOverdrawDedup", true);
    s.enable_fast_alpha_shapes = flag(L"EnableFastAlphaShapes", true);
    s.enable_fast_vector_find = flag(L"EnableFastVectorFind", true);
    s.enable_fast_hier_path = flag(L"EnableFastHierPath", true);
    s.enable_long_route_cache = flag(L"EnableLongRouteCache", true);
    s.enable_threat_bounds_fix = flag(L"EnableThreatBoundsFix", true);
    s.enable_fast_syringe_hooks = flag(L"EnableFastSyringeHooks", true);
    s.enable_fast_regular_path = flag(L"EnableFastRegularPath", true);
    s.enable_ai_unstuck_fix = flag(L"EnableAIUnstuckFix", false);
    s.enable_hunt_retention_fix = flag(L"EnableHuntRetentionFix", true);
    for (auto file : {mo, md, mt}) {
        s.workers = static_cast<int>(GetPrivateProfileIntW(section, L"WorkerThreads", s.workers, file));
        s.path_budget_us = static_cast<int>(GetPrivateProfileIntW(section, L"SmoothPathBudgetUs", s.path_budget_us, file));
        s.path_min_quota = static_cast<int>(GetPrivateProfileIntW(section, L"SmoothPathMinQuota", s.path_min_quota, file));
    }
    s.path_budget_us = std::clamp(s.path_budget_us, 500, 50000);
    s.path_min_quota = std::clamp(s.path_min_quota, 1, 1024);
    return s;
}

std::uint32_t CodeHash(Address begin, Address end, std::uint32_t hash = 2166136261u) {
    while (begin < end) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void *>(begin), &region, sizeof(region))
            || region.State != MEM_COMMIT || (region.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
        Address limit = reinterpret_cast<Address>(region.BaseAddress) + region.RegionSize;
        if (limit > end) limit = end;
        for (; begin < limit; ++begin) hash = (hash ^ Read<unsigned char>(begin)) * 16777619u;
    }
    return hash;
}

bool ValidMappedPe(Address mapped_base, std::uint64_t disk_size, bool allow_unknown) {
    if (!mapped_base) return false;
    MEMORY_BASIC_INFORMATION hdr{};
    if (!VirtualQuery(reinterpret_cast<const void *>(mapped_base), &hdr, sizeof(hdr))
        || hdr.State != MEM_COMMIT || (hdr.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    auto const dos = Read<IMAGE_DOS_HEADER>(mapped_base);
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 0x800) return false;
    auto const nt = Read<IMAGE_NT_HEADERS32>(mapped_base, static_cast<unsigned>(dos.e_lfanew));
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386
        || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return false;
    return CompatibleRetailPe(nt.OptionalHeader.ImageBase, nt.OptionalHeader.SizeOfImage,
        nt.FileHeader.TimeDateStamp, disk_size, allow_unknown);
}

RetailPaths InspectMappedModule(Address mapped_base, std::uint64_t disk_size, const PluginSettings &settings) {
    if (!ValidMappedPe(mapped_base, disk_size, settings.allow_unknown)) return RetailPaths{};
    return InspectRetail(settings,
        [mapped_base](Address begin, Address end, std::uint32_t hash) -> std::uint32_t {
            if (begin < retail_image_base || end < begin) return 0u;
            return CodeHash(mapped_base + (begin - retail_image_base),
                            mapped_base + (end - retail_image_base), hash);
        },
        [mapped_base](Address va) -> Address {
            if (va < retail_image_base) return 0u;
            Address const addr = mapped_base + (va - retail_image_base);
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(reinterpret_cast<const void *>(addr), &region, sizeof(region))
                || region.State != MEM_COMMIT || (region.Protect & (PAGE_NOACCESS | PAGE_GUARD))
                || reinterpret_cast<Address>(region.BaseAddress) + region.RegionSize - addr < sizeof(Address)) {
                return 0u;
            }
            return Read<Address>(addr);
        });
}

static std::atomic<bool> g_AutoMultiCore{true};
static PathBudgetTracker g_PathBudget;
static std::atomic<std::uint64_t> g_MapTopologyEpoch{1};
static thread_local HierPathCache g_HierCache;
static thread_local HierMinHeap g_HierHeap;
static thread_local RegularPathScratch g_RegularScratch;
static thread_local LongRouteCache g_RouteCache;
static thread_local AIUnstuckTracker g_AIUnstuck;
static thread_local FootUnstuckTracker g_FootUnstuck;
static thread_local GroundFrameCache g_GroundCache;
static thread_local GroundTileCache g_TileCache;
static thread_local int g_TileCacheLastFrame = -1;
static thread_local bool g_GroundBusy = false;
static thread_local ParallelBlitQueue g_BlitQueue;
static thread_local FxOverdrawLimiter g_FxDedup;
static thread_local RadarDirtyDeduper g_RadarDedup;

void FlushBlitQueue() {
    if (!g_BlitQueue.HasPending()) return;
    int const workers = MTRuntime::Is_Render_Active() && !MTRuntime::In_Parallel_Region()
        ? MTRuntime::Worker_Count() : 1;
    g_BlitQueue.Flush(workers, [](int n, auto work) {
        MTRuntime::Parallel_For(n, 1, [&](int b0, int b1, int) { work(b0, b1); });
    });
}

void FlushIfTarget(Address surf) {
    if (g_BlitQueue.HasPending() && surf && surf == g_BlitQueue.TargetSurface()) FlushBlitQueue();
}

void FlushIfPointer(const unsigned char *ptr) {
    if (g_BlitQueue.HasPending() && g_BlitQueue.PointerInTarget(ptr)) FlushBlitQueue();
}

struct GroundScanGuard {
    GroundScanGuard() { g_GroundBusy = true; }
    ~GroundScanGuard() { g_GroundBusy = false; }
};

void EnsureMultiCoreAffinity(bool enabled, bool final_pass) {
    static std::atomic<bool> unlocked{false};
    if (!enabled || unlocked.load(std::memory_order_acquire)) return;

    DWORD_PTR proc_mask = 0, sys_mask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &proc_mask, &sys_mask) && sys_mask != 0
        && (proc_mask & (proc_mask - 1)) == 0 && (sys_mask & (sys_mask - 1)) != 0) {
        SetProcessAffinityMask(GetCurrentProcess(), sys_mask);
    }
    // Recheck on the first frame because cnc-ddraw can select a single CPU during DirectDrawCreate.
    if (final_pass) unlocked.store(true, std::memory_order_release);
}

bool IsExecRegion(const MEMORY_BASIC_INFORMATION &region) {
    constexpr DWORD exec = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return region.State == MEM_COMMIT && !(region.Protect & (PAGE_GUARD | PAGE_NOACCESS))
        && (region.Protect & exec) != 0;
}

bool IsExecCode(Address addr, std::size_t len) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(reinterpret_cast<const void *>(addr), &region, sizeof(region)) || !IsExecRegion(region))
        return false;
    auto const region_end = std::uint64_t(reinterpret_cast<Address>(region.BaseAddress)) + region.RegionSize;
    return std::uint64_t(addr) + len <= region_end;
}

void PatchOriginRel32(Address origin, Address target) {
    auto *code = reinterpret_cast<void *>(origin);
    DWORD old{}, ignored{};
    if (!VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &old)) return;
    Write<std::int32_t>(origin + 1u, static_cast<std::int32_t>(target - (origin + 5u)));
    VirtualProtect(code, 5, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), code, 5);
}

void PatchRel32Jump(Address site, Address target) {
    auto *code = reinterpret_cast<std::uint8_t *>(site);
    DWORD old{}, ignored{};
    if (!VirtualProtect(code, 5, PAGE_EXECUTE_READWRITE, &old)) return;
    code[0] = 0xE9;
    Write<std::int32_t>(site + 1u, static_cast<std::int32_t>(target - (site + 5u)));
    VirtualProtect(code, 5, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), code, 5);
}

void PatchInlineCode(Address site, const std::uint8_t *bytes, std::size_t len) {
    auto *code = reinterpret_cast<void *>(site);
    DWORD old{}, ignored{};
    if (!VirtualProtect(code, len, PAGE_EXECUTE_READWRITE, &old)) return;
    std::memcpy(code, bytes, len);
    VirtualProtect(code, len, old, &ignored);
    FlushInstructionCache(GetCurrentProcess(), code, len);
}

void PatchVtableSlot(Address slot_va, Address expected, Address replacement) {
    auto *slot = reinterpret_cast<LONG *>(slot_va);
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(slot, &region, sizeof(region)) || region.State != MEM_COMMIT
        || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) || Read<Address>(slot_va) != expected) return;
    DWORD old{}, ignored{};
    if (!VirtualProtect(slot, sizeof(Address), PAGE_EXECUTE_READWRITE, &old)) return;
    InterlockedCompareExchange(slot, static_cast<LONG>(replacement), static_cast<LONG>(expected));
    VirtualProtect(slot, sizeof(Address), old, &ignored);
}

template<std::size_t N>
bool MatchesCode(Address va, const std::uint8_t (&bytes)[N]) {
    return IsExecCode(va, N) && std::memcmp(reinterpret_cast<const void *>(va), bytes, N) == 0;
}

template<std::size_t N, std::size_t M>
bool MatchesSplitCode(Address va, const std::uint8_t (&head)[N], unsigned tail_offset,
                      const std::uint8_t (&tail)[M]) {
    if (tail_offset < N || !IsExecCode(va, tail_offset + M)) return false;
    auto const *code = reinterpret_cast<const std::uint8_t *>(va);
    return std::memcmp(code, head, N) == 0 && std::memcmp(code + tail_offset, tail, M) == 0;
}

using GetCoordsFn = void (__thiscall *)(Address, std::int32_t *);

std::int32_t SquaredCoordDelta(const std::int32_t *a, const std::int32_t *b) {
    return ClampDist2DSq(static_cast<std::int32_t>(std::uint32_t(a[0]) - std::uint32_t(b[0])),
                         static_cast<std::int32_t>(std::uint32_t(a[1]) - std::uint32_t(b[1])));
}

std::int32_t __fastcall FastDistance2DSquaredCoord(Address self, void *, const std::int32_t *coord) {
    std::int32_t tmp[3];
    Method<GetCoordsFn>(self, 0x48)(self, tmp);
    return SquaredCoordDelta(tmp, coord);
}

std::int32_t __fastcall FastDistance2DSquaredObj(Address self, void *, Address other) {
    std::int32_t c1[3], c2[3];
    Method<GetCoordsFn>(self, 0x48)(self, c1);
    Method<GetCoordsFn>(other, 0x48)(other, c2);
    return SquaredCoordDelta(c1, c2);
}

bool MatchesAresDistanceCoord(Address hook, const std::uint8_t *stolen) {
    static constexpr std::uint8_t head[] = {
        0x83, 0xEC, 0x0C, 0x8B, 0x44, 0x24, 0x10, 0x8D, 0x14, 0x24, 0x53, 0x55, 0x56, 0x8B, 0x48, 0x20,
        0x8B, 0x40, 0x14, 0x57, 0x52, 0x8B, 0x70, 0x04, 0x8B, 0x01, 0xFF, 0x50, 0x48, 0x8B, 0x44, 0x24,
        0x10, 0x2B, 0x06, 0x99, 0x8B, 0xD8, 0x8B, 0xFA, 0x8B, 0x44, 0x24, 0x14, 0x2B, 0x46, 0x04, 0x99,
        0x52, 0x50, 0x52, 0x50
    };
    static constexpr std::uint8_t tail[] = {
        0x8B, 0x44, 0x24, 0x20, 0x5F, 0x5E, 0x89, 0x68, 0x24, 0xB8, 0x9B, 0x65, 0x5F, 0x00, 0x5D, 0x5B,
        0x83, 0xC4, 0x0C, 0xC3, 0x8B, 0x44, 0x24, 0x20, 0x5F, 0x5E, 0x5D, 0xC7, 0x40, 0x24, 0xFF, 0xFF,
        0xFF, 0x7F, 0xB8, 0x9B, 0x65, 0x5F, 0x00, 0x5B, 0x83, 0xC4, 0x0C, 0xC3
    };
    static constexpr std::uint8_t retail[] = {0x83, 0xEC, 0x0C, 0x8B, 0x01};
    static_assert(sizeof(head) == 52 && 0x58u + sizeof(tail) == 0x84u);
    return MatchesSplitCode(hook, head, 0x58u, tail) && std::memcmp(stolen, retail, sizeof(retail)) == 0;
}

bool MatchesAresDistanceObj(Address hook) {
    static constexpr std::uint8_t head[] = {
        0x83, 0xEC, 0x18, 0x8B, 0x44, 0x24, 0x1C, 0x8D, 0x54, 0x24, 0x0C, 0x53, 0x55, 0x56, 0x8B, 0x48,
        0x18, 0x8B, 0x70, 0x20, 0x57, 0x52, 0x8B, 0x01, 0xFF, 0x50, 0x48, 0x8B, 0x06, 0x8D, 0x4C, 0x24,
        0x10, 0x51, 0x8B, 0xCE, 0xFF, 0x50, 0x48, 0x8B, 0x44, 0x24, 0x10, 0x2B, 0x44, 0x24, 0x1C, 0x99,
        0x8B, 0xD8, 0x8B, 0xFA, 0x8B, 0x44, 0x24, 0x14, 0x2B, 0x44, 0x24, 0x20, 0x99, 0x52, 0x50, 0x52,
        0x50
    };
    static constexpr std::uint8_t tail[] = {
        0x8B, 0x44, 0x24, 0x2C, 0x5F, 0x5E, 0x89, 0x68, 0x24, 0xB8, 0x59, 0x65, 0x5F, 0x00, 0x5D, 0x5B,
        0x83, 0xC4, 0x18, 0xC3, 0x8B, 0x44, 0x24, 0x2C, 0x5F, 0x5E, 0x5D, 0xC7, 0x40, 0x24, 0xFF, 0xFF,
        0xFF, 0x7F, 0xB8, 0x59
    };
    static constexpr std::uint8_t prologue[] = {
        0x83, 0xEC, 0x0C, 0x53, 0x8B, 0x5C, 0x24, 0x14, 0x85, 0xDB, 0x75, 0x09, 0x33, 0xC0, 0x5B, 0x83,
        0xC4, 0x0C, 0xC2, 0x04, 0x00
    };
    static_assert(sizeof(head) == 65 && 0x65u + sizeof(tail) == 0x89u);
    return MatchesSplitCode(hook, head, 0x65u, tail) && MatchesCode(0x005F6500u, prologue);
}

// Unrecognized hooks enter the full chain without a guard.
std::size_t EmitAresGuard(std::uint8_t *stub, Address stub_va, Address origin, Address hook,
                          const std::uint8_t *stolen) {
    switch (origin) {
    case 0x007177C0u:
    case 0x007177E0u: {
        static constexpr std::uint8_t head[] = {
            0x56, 0x8B, 0x74, 0x24, 0x08, 0x8B, 0x46, 0x14, 0x8B, 0x48, 0x04, 0x83, 0xF9, 0x12, 0x7C, 0x1B
        };
        static constexpr std::uint8_t zero_ret[] = {0x33, 0xC0, 0x5E, 0xC3};
        static constexpr std::uint8_t retail[] = {
            0x8B, 0x44, 0x24, 0x04, 0x8D, 0x14, 0xC5, 0x00, 0x00, 0x00, 0x00
        };
        static constexpr std::uint8_t lea[] = {0x2B, 0xD0, 0x8D, 0x84, 0x91};
        static constexpr std::uint8_t ret[] = {0xC2, 0x04, 0x00};
        std::int32_t const expect_disp = origin == 0x007177C0u ? 0x898 : 0xA94;
        if (MatchesSplitCode(hook, head, 0x2Bu, zero_ret) && std::memcmp(stolen, retail, sizeof(retail)) == 0
            && MatchesSplitCode(origin + 0x0Bu, lea, 9u, ret) && Read<std::int32_t>(origin, 0x10) == expect_disp)
            return EmitWeaponGuard(stub, stub_va, expect_disp);
        break;
    }
    case 0x00707B09u: {
        static constexpr std::uint8_t body[] = {
            0x8B, 0x4C, 0x24, 0x04, 0x8B, 0x51, 0x0C, 0x8B, 0x82, 0xC0, 0x02, 0x00, 0x00, 0x3B, 0x41, 0x10,
            0x75, 0x0A, 0xC7, 0x82, 0xC0, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x33, 0xC0, 0xC3
        };
        static constexpr std::uint8_t retail[] = {0x8B, 0x8E, 0xBC, 0x02, 0x00, 0x00};
        static constexpr std::uint8_t compare[] = {0x3B, 0xCB};
        if (MatchesCode(hook, body) && std::memcmp(stolen, retail, sizeof(retail)) == 0
            && MatchesCode(0x00707B0Fu, compare))
            return EmitResetMindControlGuard(stub, stub_va, 0x00707B0Fu);
        break;
    }
    case 0x004D99AAu: {
        static constexpr std::uint8_t head[] = {
            0x8B, 0x44, 0x24, 0x04, 0x53, 0x56, 0x57, 0x8B, 0x70, 0x0C, 0x8A, 0x58, 0x18, 0x8B, 0x78, 0x08,
            0x88, 0x5C, 0x24, 0x10, 0x8B, 0x8E, 0x94, 0x06, 0x00, 0x00, 0x85, 0xC9, 0x74, 0x16
        };
        static constexpr std::uint8_t tail[] = {
            0xB8, 0xD3, 0x99, 0x4D, 0x00, 0x84, 0xDB, 0x74, 0x0E, 0x3B, 0xF7, 0x75, 0x0A, 0xC7, 0x86, 0x94,
            0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5F, 0x5E, 0x5B, 0xC3
        };
        static constexpr std::uint8_t load[] = {0x8B, 0x86}, compare[] = {0x3B, 0xC7};
        if (MatchesSplitCode(hook, head, 0x34u, tail) && MatchesSplitCode(0x004D99D3u, load, 6u, compare))
            return EmitPointerNullSkipGuard(stub, stub_va, 0x694, 0x004D99D3u);
        break;
    }
    case 0x00707B19u: {
        static constexpr std::uint8_t body[] = {
            0x8B, 0x4C, 0x24, 0x04, 0x8B, 0x41, 0x0C, 0x8B, 0x90, 0xD0, 0x02, 0x00, 0x00, 0x85, 0xD2, 0x74,
            0x1A, 0x8B, 0x41, 0x14, 0x80, 0x78, 0x28, 0x00, 0x75, 0x08, 0x8B, 0x42, 0x24, 0x3B, 0x41, 0x10,
            0x74, 0x09, 0x89, 0x51, 0x20, 0xB8, 0x23, 0x7B, 0x70, 0x00, 0xC3, 0xB8, 0x29, 0x7B, 0x70, 0x00,
            0xC3
        };
        static constexpr std::uint8_t load[] = {0x8B, 0x8E}, compare[] = {0x3B, 0xCB};
        if (MatchesCode(hook, body) && MatchesSplitCode(0x00707B29u, load, 6u, compare))
            return EmitPointerNullSkipGuard(stub, stub_va, 0x2D0, 0x00707B29u);
        break;
    }
    }
    return 0;
}

void InstallFastSyringeTrampolines() {
    Address cursor = 0x00010000u;
    while (cursor < 0x7FFF0000u) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void *>(cursor), &region, sizeof(region))) break;
        Address const page_va = reinterpret_cast<Address>(region.BaseAddress);
        Address const next = page_va + region.RegionSize;
        if (next <= cursor) break;
        cursor = next;
        if (!IsExecRegion(region) || region.Type != MEM_PRIVATE || region.BaseAddress != region.AllocationBase
            || region.RegionSize < 0x1000u) continue;

        auto *page = static_cast<std::uint8_t *>(region.BaseAddress);
        std::uint32_t origin, first_hook_fn;
        if (!MatchSyringeBlock(page, page_va, 0, origin, first_hook_fn) || !IsExecCode(first_hook_fn, 6)
            || origin < 0x00401000u || origin > 0x007DC000u - 5u || !IsExecCode(origin, 5)
            || Read<unsigned char>(origin) != 0xE9
            || origin + 5u + Read<std::int32_t>(origin + 1u) != page_va) continue;

        std::uint32_t hook_fns[6] = {first_hook_fn};
        int hook_count = 1;
        while (hook_count < 6 && (hook_count + 1) * syringe_block_size <= 0xEAu) {
            unsigned const offset = hook_count * syringe_block_size;
            std::uint32_t next_origin, hook_fn;
            if (!MatchSyringeBlock(page + offset, page_va + offset, origin, next_origin, hook_fn)
                || !IsExecCode(hook_fn, 6)) break;
            hook_fns[hook_count++] = hook_fn;
        }
        // Leave incomplete or oversized hook chains intact.
        unsigned const stolen_offset = hook_count * syringe_block_size;
        if (page[stolen_offset] == 0x60 && page[stolen_offset + 1] == 0x9C) continue;

        if (hook_count == 1 && Read<unsigned char>(hook_fns[0]) == 0xB8
            && Read<unsigned char>(hook_fns[0] + 5u) == 0xC3) {
            auto const target = Read<std::uint32_t>(hook_fns[0] + 1u);
            if (target >= 0x00401000u && target <= 0x007DC000u - 8u && IsExecCode(target, 8)
                && !StartsWithFlagConsumer(reinterpret_cast<const std::uint8_t *>(target))) {
                PatchOriginRel32(origin, target);
                continue;
            }
        }

        auto const *stolen = page + stolen_offset;
        if (hook_count == 1 && origin == 0x005F6560u && MatchesAresDistanceCoord(hook_fns[0], stolen)) {
            PatchOriginRel32(origin, reinterpret_cast<Address>(&FastDistance2DSquaredCoord));
            continue;
        }

        auto *stub = page + fast_syringe_stub_offset;
        if (std::any_of(stub, page + 0x700u, [](std::uint8_t byte) { return byte != 0; })) continue;
        DWORD old_prot{}, ignored{};
        bool const change_prot = region.Protect != PAGE_EXECUTE_READWRITE;
        if (change_prot && !VirtualProtect(stub, 0x600u, PAGE_EXECUTE_READWRITE, &old_prot)) continue;
        Address const stub_va = page_va + fast_syringe_stub_offset;
        std::size_t written = 0;
        if (hook_count == 1 && origin == 0x005F6515u && MatchesAresDistanceObj(hook_fns[0])) {
            written = EmitDist2DObjUnwind(stub, stub_va, reinterpret_cast<Address>(&FastDistance2DSquaredObj));
        } else {
            auto const guard_len = hook_count == 1 ? EmitAresGuard(stub, stub_va, origin, hook_fns[0], stolen) : 0u;
            auto const chain_len = EmitFastSyringeChain(stub + guard_len, stub_va + guard_len, origin,
                                                        hook_fns, hook_count, page_va + stolen_offset);
            if (chain_len) written = guard_len + chain_len;
        }
        if (change_prot) VirtualProtect(stub, 0x600u, old_prot, &ignored);
        if (written && FlushInstructionCache(GetCurrentProcess(), stub, written)) PatchOriginRel32(origin, stub_va);
    }
}

using QueryType = Address (__thiscall *)(Address);

Address __fastcall FastTechnoGetWeapon(Address self, void *, int slot) {
    if (slot == -1) return 0;
    bool const is_elite = Read<float>(self, 0x150) >= Read<float>(0x007E37B4u);
    Address const ttype = Method<QueryType>(self, 0x84)(self);
    if (static_cast<unsigned>(slot) < 18u) {
        unsigned const offset = static_cast<unsigned>(slot) * 28u;
        if (is_elite) {
            Address const elite = ttype + 0xA94u + offset;
            if (Read<Address>(elite)) return elite;
        }
        return ttype + 0x898u + offset;
    }
    using TypeWeaponFn = Address (__thiscall *)(Address, int);
    if (is_elite) {
        Address const elite = reinterpret_cast<TypeWeaponFn>(0x007177E0u)(ttype, slot);
        if (elite && Read<Address>(elite)) return elite;
    }
    return reinterpret_cast<TypeWeaponFn>(0x007177C0u)(ttype, slot);
}

struct CellWord {
    short x, y;
};

int __fastcall FastCellShadow(Address, void *, const CellWord *cell, unsigned char fog) {
    auto const *map_array = Read<const Address *>(0x0087F924u);
    int const count = Read<int>(0x0087F928u);
    auto cell_at = [map_array, count](int x, int y) -> Address {
        if (static_cast<unsigned>(x) < 512u && static_cast<unsigned>(y) < 512u) {
            int const idx = (y << 9) | x;
            if (idx < count && map_array && map_array[idx]) return map_array[idx];
        }
        return 0x00ABDC50u;
    };
    unsigned const off = fog ? 0x140u : 0x12Cu;
    unsigned const visible_bit = fog ? 0x01u : 0x10u;
    unsigned const mapped_bit = fog ? 0x02u : 0x08u;
    std::uint32_t const bits = Read<std::uint32_t>(cell_at(cell->x, cell->y), off);
    if (!(bits & mapped_bit)) return (bits & visible_bit) ? -1 : -2;

    static constexpr unsigned neighbor_bits[8] = {0x80, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40};
    unsigned unmapped_mask = 0;
    for (int face = 0; face < 8; ++face) {
        Address const neighbor = cell_at(cell->x + AdjacentCellDx[face], cell->y + AdjacentCellDy[face]);
        if (!(Read<std::uint32_t>(neighbor, off) & mapped_bit)) unmapped_mask |= neighbor_bits[face];
    }
    return EvalCellShadowFromMask(true, true, unmapped_mask);
}

unsigned char __fastcall FastBSurfaceFillRect(Address self, void *, const BoxRect *cliprect,
                                              const BoxRect *fillrect, int color) {
    using FillRectFn = unsigned char (__thiscall *)(Address, const BoxRect *, const BoxRect *, int);
    auto const retail = reinterpret_cast<FillRectFn>(0x007BB050u);
    FlushIfTarget(self);
    if (!self || !cliprect || !fillrect || Read<Address>(self) != 0x007E2070u)
        return retail(self, cliprect, fillrect, color);

    int const w = Read<int>(self, 4), h = Read<int>(self, 8), bpp = Read<int>(self, 0x10);
    auto *buf = Read<unsigned char *>(self, 0x14);
    FlushIfPointer(buf);
    if (bpp != 1 && bpp != 2) return retail(self, cliprect, fillrect, color);
    BoxRect rect{};
    if (!BSurfaceFillClip(w, h, *cliprect, *fillrect, rect)) return 0;
    if (!buf || w > INT32_MAX / bpp || std::uint64_t(w) * h * bpp > UINTPTR_MAX - reinterpret_cast<Address>(buf))
        return 0;

    int const pitch = w * bpp;
    auto *start = buf + std::size_t(rect.y) * pitch + std::size_t(rect.x) * bpp;
    bool const full_width = rect.width == w;
    int const rows = full_width ? 1 : rect.height;
    std::size_t const pixels = full_width ? std::size_t(w) * rect.height : std::size_t(rect.width);
    bool const avx2 = CpuHasAvx2();
    for (int y = 0; y < rows; ++y) {
        auto *row = start + std::size_t(y) * pitch;
        if (bpp == 1) {
            if (avx2) Avx2FillBytes(row, pixels, static_cast<std::uint8_t>(color));
            else std::memset(row, color, pixels);
        } else {
            auto const value = static_cast<std::uint16_t>(color);
            if (avx2) Avx2FillRow16(row, static_cast<int>(pixels), value);
            else FillRow16(row, static_cast<int>(pixels), value);
        }
    }
    return 1;
}

Address __fastcall FastMapCellByCoord(Address map, void *, const std::int32_t *coord) {
    int const cx = coord[0] / 256, cy = coord[1] / 256;
    int const idx = (cy << 9) + cx;
    if (idx >= 0 && idx < Read<int>(map, 0x140)) {
        auto const *arr = Read<const Address *>(map, 0x13C);
        if (arr && arr[idx]) return arr[idx];
    }
    Write<CellWord>(0x00ABDC74u, CellWord{static_cast<short>(cx), static_cast<short>(cy)});
    return 0x00ABDC50u;
}

Address __fastcall FastMapCellByCell(Address map, void *, const CellWord *cell) {
    int const idx = (static_cast<int>(cell->y) << 9) + static_cast<int>(cell->x);
    if (static_cast<unsigned>(idx) < 0x40000u) {
        auto const *arr = Read<const Address *>(map, 0x13C);
        if (arr && arr[idx]) return arr[idx];
    }
    Write<CellWord>(0x00ABDC74u, *cell);
    return 0x00ABDC50u;
}

int __fastcall FastCellGetHeight(Address cell, void *, const std::int32_t *pt) {
    int const lh = Read<int>(0x0089E7C0u);
    int const ch = static_cast<int>(Read<signed char>(cell, 0x11B));
    unsigned const ramp = Read<unsigned char>(cell, 0x11C);
    return ramp == 0u ? ch * lh : EvalCellHeight(ch, ramp, pt[0], pt[1], lh);
}

__forceinline int MapGetHeightGLInline(int x, int y) {
    int const cx = x / 256, cy = y / 256;
    int const idx = (cy << 9) + cx;
    Address cell = 0;
    if (idx >= 0 && idx < Read<int>(0x0087F928u)) {
        auto const *arr = Read<const Address *>(0x0087F924u);
        if (arr) cell = arr[idx];
    }
    if (!cell) {
        Write<CellWord>(0x00ABDC74u, CellWord{static_cast<short>(cx), static_cast<short>(cy)});
        cell = 0x00ABDC50u;
    }
    int const lh = Read<int>(0x0089E7C0u), ch = static_cast<int>(Read<signed char>(cell, 0x11B));
    unsigned const ramp = Read<unsigned char>(cell, 0x11C);
    return ramp == 0u ? ch * lh : EvalCellHeight(ch, ramp, x, y, lh);
}

int __fastcall FastMapGetHeightGL(Address, void *, const std::int32_t *coord) {
    return MapGetHeightGLInline(coord[0], coord[1]);
}

int __fastcall FastObjectGetHeight(Address self) {
    int const x = Read<int>(self, 0x9C), y = Read<int>(self, 0xA0), z = Read<int>(self, 0xA4);
    int agl = z - MapGetHeightGLInline(x, y);
    if (Read<unsigned char>(self, 0x8C) != 0) agl -= Read<int>(0x00AC13BCu);
    return agl;
}

// On x86, sqrt, sin and cos can return retail float results in ST(0) without widening them.
float __cdecl FastSqrtHook(double v) {
    return FastMathSqrtRetailF(v, reinterpret_cast<const std::uint32_t *>(0x008650BCu));
}

double __cdecl FastAtan2Hook(double y, double x) {
    return FastMathAtan2Retail(y, x, Read<float>(0x008650B8u), reinterpret_cast<const float *>(0x008610B4u),
                               Read<float>(0x007E897Cu), Read<float>(0x007E8980u), Read<double>(0x007E44D0u));
}

float __cdecl FastSinHook(double rad) {
    return FastMathSinCosRetailF(rad, Read<float>(0x008223B0u), reinterpret_cast<const float *>(0x0084F084u), false);
}

float __cdecl FastCosHook(double rad) {
    return FastMathSinCosRetailF(rad, Read<float>(0x008223B4u), reinterpret_cast<const float *>(0x0084F084u), true);
}

void __fastcall FastSpotLightDispatch(Address spot_self, const std::uint8_t *sp) {
    auto const *alpha_src = *reinterpret_cast<const std::uint8_t *const *>(sp + 0x1Cu);
    auto *const dst = *reinterpret_cast<std::uint16_t *const *>(sp + 0x18u);
    int const dst_pitch = *reinterpret_cast<const std::int32_t *>(sp + 0x24u);
    int const width = *reinterpret_cast<const std::int32_t *>(sp + 0x5Cu);
    int const height = *reinterpret_cast<const std::int32_t *>(sp + 0x60u);
    std::uint32_t const spot_flags = Read<std::uint32_t>(spot_self, 0x14);
    constexpr int alpha_pitch = 256;
    auto const *channel_shifts = reinterpret_cast<const std::uint32_t *>(0x008A0DD0u);
    FlushIfPointer(reinterpret_cast<const unsigned char *>(dst));
    if (CpuHasAvx2()) {
        Avx2SpotLightBlendRect(alpha_src, dst, alpha_pitch, dst_pitch, width, height, spot_flags, channel_shifts);
    } else {
        Sse2SpotLightBlendRect(alpha_src, dst, alpha_pitch, dst_pitch, width, height, spot_flags, channel_shifts);
    }
}

void InstallDirectFastPaths(const RetailPaths &paths) {
    static constexpr std::uint8_t get_weapon[] = {
        0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C, 0x8B, 0xF1, 0x83, 0xFF, 0xFF, 0x75, 0x07, 0x5F, 0x33, 0xC0
    };
    static constexpr std::uint8_t cell_shadow[] = {
        0x53, 0x55, 0x56, 0x8B, 0x74, 0x24, 0x10, 0x57, 0x56, 0xB9, 0xE8, 0xF7, 0x87, 0x00, 0x33, 0xED
    };
    static constexpr std::uint8_t alpha_light[] = {
        0x55, 0x8B, 0xEC, 0x83, 0xC4, 0xDC, 0x53, 0x51, 0x52, 0x56, 0x57, 0x33, 0xC0, 0x89, 0x45, 0xEC
    };
    if (paths.fast_syringe_hooks) {
        if (MatchesCode(0x0070E140u, get_weapon))
            PatchRel32Jump(0x0070E140u, reinterpret_cast<Address>(&FastTechnoGetWeapon));

        static constexpr std::uint8_t ftol[] = {
            0x83, 0xEC, 0x0C, 0xD9, 0x3C, 0x24, 0x8D, 0x44, 0x24, 0x04, 0x8B, 0x14, 0x24, 0x81, 0xE2, 0xFF
        };
        if (MatchesCode(0x007C5F00u, ftol) && CpuHasSse3()
            && (Read<std::uint32_t>(0x00822D80u) & 0x0C00u) == 0x0C00u) {
            std::uint8_t buf[17];
            EmitFtolSse3(buf);
            PatchInlineCode(0x007C5F00u, buf, sizeof(buf));
        }

        static constexpr std::uint8_t cell_height[] = {
            0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC, 0x0C, 0xA0, 0x70, 0xE7, 0x89, 0x00, 0x56, 0xA8
        };
        static constexpr std::uint8_t map_height_gl[] = {
            0x83, 0xEC, 0x08, 0x8B, 0x4C, 0x24, 0x0C, 0x56, 0x8B, 0x01, 0x8B, 0x51, 0x04, 0x89, 0x44, 0x24
        };
        static constexpr std::uint8_t object_height[] = {
            0x83, 0xEC, 0x0C, 0x56, 0x8B, 0xF1, 0x8D, 0x86, 0x9C, 0x00, 0x00, 0x00, 0x8B, 0x8E, 0x9C, 0x00
        };
        if (MatchesCode(0x0047B3A0u, cell_height))
            PatchRel32Jump(0x0047B3A0u, reinterpret_cast<Address>(&FastCellGetHeight));
        if (MatchesCode(0x00578080u, map_height_gl))
            PatchRel32Jump(0x00578080u, reinterpret_cast<Address>(&FastMapGetHeightGL));
        if (MatchesCode(0x005F5F40u, object_height))
            PatchRel32Jump(0x005F5F40u, reinterpret_cast<Address>(&FastObjectGetHeight));

        static constexpr std::uint8_t math_sqrt[] = {
            0xDD, 0x44, 0x24, 0x04, 0xD8, 0x15, 0x48, 0x17, 0x7E, 0x00, 0xDF, 0xE0, 0xF6, 0xC4, 0x40, 0x74
        };
        static constexpr std::uint8_t math_atan2[] = {
            0x51, 0xDD, 0x44, 0x24, 0x10, 0xD9, 0x5C, 0x24, 0x00, 0xDD, 0x44, 0x24, 0x08, 0xD9, 0x5C, 0x24
        };
        static constexpr std::uint8_t math_sin[] = {
            0xDD, 0x44, 0x24, 0x04, 0xD8, 0x0D, 0xB0, 0x23, 0x82, 0x00, 0xE8, 0x41, 0xB2, 0x2F, 0x00, 0x8A
        };
        static constexpr std::uint8_t math_cos[] = {
            0xDD, 0x44, 0x24, 0x04, 0xD8, 0x0D, 0xB4, 0x23, 0x82, 0x00, 0xE8, 0xF1, 0xB1, 0x2F, 0x00, 0x8A
        };
        if (MatchesCode(0x004CAC40u, math_sqrt))
            PatchRel32Jump(0x004CAC40u, reinterpret_cast<Address>(&FastSqrtHook));
        if (MatchesCode(0x004CAE30u, math_atan2))
            PatchRel32Jump(0x004CAE30u, reinterpret_cast<Address>(&FastAtan2Hook));
        if (MatchesCode(0x004CACB0u, math_sin))
            PatchRel32Jump(0x004CACB0u, reinterpret_cast<Address>(&FastSinHook));
        if (MatchesCode(0x004CAD00u, math_cos))
            PatchRel32Jump(0x004CAD00u, reinterpret_cast<Address>(&FastCosHook));

        static constexpr std::uint8_t map_by_coord[] = {
            0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C, 0x8B, 0x07, 0x99, 0x81, 0xE2, 0xFF, 0x00, 0x00, 0x00, 0x03
        };
        static constexpr std::uint8_t map_by_cell[] = {
            0x8B, 0x54, 0x24, 0x04, 0x56, 0x0F, 0xBF, 0x42, 0x02, 0x0F, 0xBF, 0x32, 0xC1, 0xE0, 0x09, 0x03
        };
        if (MatchesCode(0x00565730u, map_by_coord))
            PatchRel32Jump(0x00565730u, reinterpret_cast<Address>(&FastMapCellByCoord));
        if (MatchesCode(0x005657A0u, map_by_cell))
            PatchRel32Jump(0x005657A0u, reinterpret_cast<Address>(&FastMapCellByCell));
    }
    if ((paths.fast_blitters || paths.reveal_area1) && MatchesCode(0x006D8700u, cell_shadow))
        PatchRel32Jump(0x006D8700u, reinterpret_cast<Address>(&FastCellShadow));
    if (paths.xsurface_fill)
        PatchVtableSlot(0x007E2080u, 0x007BB050u, reinterpret_cast<Address>(&FastBSurfaceFillRect));
    if (paths.fast_blitters) {
        static constexpr std::uint8_t spot_light[] = {
            0x8B, 0x45, 0x14, 0xA8, 0x01, 0x0F, 0x84, 0x49, 0x01, 0x00, 0x00, 0x8B, 0x44, 0x24, 0x60, 0x89
        };
        static constexpr std::uint8_t spot_resume[] = {
            0x8B, 0x4C, 0x24, 0x30, 0x8B, 0x11, 0xFF, 0x52, 0x60, 0x8B, 0x4C, 0x24, 0x34, 0x8B, 0x01, 0xFF
        };
        if (MatchesCode(0x005FFB1Cu, spot_light) && MatchesCode(0x005FFF65u, spot_resume)) {
            std::uint8_t buf[14];
            EmitSpotLightTrampoline(buf, 0x005FFB1Cu, reinterpret_cast<Address>(&FastSpotLightDispatch), 0x005FFF65u);
            PatchInlineCode(0x005FFB1Cu, buf, sizeof(buf));
        }
        bool const avx2 = CpuHasAvx2();
        if (MatchesCode(0x007DF280u, alpha_light)) {
            PatchRel32Jump(0x007DF280u, avx2 ? reinterpret_cast<Address>(&Avx2AlphaLightRect)
                                              : reinterpret_cast<Address>(&Sse2AlphaLightRect));
        }
        if (avx2) {
            PatchVtableSlot(0x007E5B04u, 0x00491820u, reinterpret_cast<Address>(&Avx2RleKey0_8_Remap));
            PatchVtableSlot(0x007E5B5Cu, 0x004914C0u, reinterpret_cast<Address>(&Avx2PlainKey0_8_Remap));
        }
    }
}

const RetailPaths &Features() {
    static const RetailPaths features = [] {
        auto settings = ReadSettings();
        g_AutoMultiCore.store(settings.auto_multicore, std::memory_order_relaxed);
        Address const image = reinterpret_cast<Address>(GetModuleHandleW(nullptr));
        if (image != retail_image_base) return RetailPaths{};
        wchar_t path[MAX_PATH];
        DWORD const length = GetModuleFileNameW(nullptr, path, MAX_PATH);
        WIN32_FILE_ATTRIBUTE_DATA file{};
        if (!length || length >= MAX_PATH || !GetFileAttributesExW(path, GetFileExInfoStandard, &file)) {
            return RetailPaths{};
        }
        std::uint64_t const disk_size = (static_cast<std::uint64_t>(file.nFileSizeHigh) << 32) | file.nFileSizeLow;
        auto paths = InspectMappedModule(image, disk_size, settings);
        if (paths.targeting || paths.AnyParallel() || paths.voxel_cache || paths.reveal_area1 || paths.reveal_area3
            || paths.bullet_voxel_cache || paths.detach_bullet_fast || paths.ionblast_draw
            || paths.bullet_create_fast || paths.infantry_draw_fast
            || paths.unlimited_control || paths.unlimited_select || paths.arcing_fix || paths.fast_walk_fix
            || paths.ground_frame_cache || paths.ground_spiral_fast || paths.ground_tile_cache
            || paths.smooth_path_budget || paths.fast_blitters || paths.detach_anim_fast || paths.fast_buffer_clear
            || paths.detach_object_fast || paths.fast_dirty_area || paths.parallel_blit_queue
            || paths.fast_lasers || paths.fast_radar || paths.fx_overdraw_dedup || paths.fast_alpha_shapes
            || paths.fast_vector_find || paths.fast_hier_path || paths.long_route_cache || paths.threat_bounds_fix
            || paths.fast_syringe_hooks || paths.fast_regular_path || paths.ai_unstuck_fix
            || paths.hunt_retention_fix) {
            HMODULE pinned{};
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(&MTSyringeHooks), &pinned)) {
                return RetailPaths{};
            }
            if (paths.fast_syringe_hooks) InstallFastSyringeTrampolines();
            InstallDirectFastPaths(paths);
            if (paths.smooth_path_budget) {
                LARGE_INTEGER frequency{};
                if (QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0) {
                    g_PathBudget.Configure(frequency.QuadPart, settings.path_budget_us, settings.path_min_quota);
                } else {
                    paths.smooth_path_budget = false;
                }
            }
            if (settings.auto_multicore) {
                if (HMODULE const winmm = GetModuleHandleW(L"winmm.dll")) {
                    using BeginPeriod = UINT (WINAPI *)(UINT);
                    auto const begin_period = reinterpret_cast<BeginPeriod>(GetProcAddress(winmm, "timeBeginPeriod"));
                    if (begin_period) begin_period(1);
                }
            }
            if (paths.AnyParallel()) {
                EnsureMultiCoreAffinity(settings.auto_multicore, false);
                MTRuntime::Configure(settings.workers, settings.enable_render, false, settings.enable_combat);
            }
        }
        return paths;
    }();
    return features;
}

bool OfflineAIGame() {
    int const stype = Read<int>(0x00A8B238);
    return stype == 0 || stype == 5;
}

bool SkirmishAIGame() {
    return Read<int>(0x00A8B238) == 5;
}

bool IsHumanHouse(Address house) {
    return !house || reinterpret_cast<bool (__thiscall *)(Address)>(0x0050B730)(house);
}

int FootHouseId(Address foot) {
    Address const house = foot ? Read<Address>(foot, 0x21C) : 0;
    return house ? Read<int>(house, 0x30) : -1;
}

void TryDeferPathDelay(Address foot, bool no_path) {
    if (!foot) return;
    int const st = Read<int>(0x00A8B238);
    if (st != 0 && st != 5) return;
    int const frame = Read<int>(0x00A8ED84);
    int const started = Read<int>(foot, 0x640);
    int const timer = Read<int>(foot, 0x648);
    if ((started == -1 && timer > 0) || (started != -1 && std::int64_t(frame) - started < timer)) return;
    bool const is_new_navcom = Read<unsigned char>(foot, 0x68A) != 0;
    int delay = 0;
    if (!g_PathBudget.EvaluateDefer(foot, frame, is_new_navcom, FootHouseId(foot), no_path, delay)) return;
    Write<int>(foot, frame, 0x640);
    Write<int>(foot, 0, 0x644);
    Write<int>(foot, delay, 0x648);
}

HMODULE CncDDrawWrapper() {
    static HMODULE const wrapper = []() -> HMODULE {
        HMODULE mod = GetModuleHandleW(L"ddraw.dll");
        if (mod && GetProcAddress(mod, "GameHandlesClose") && GetProcAddress(mod, "pvBmpBits")) return mod;
        return nullptr;
    }();
    return wrapper;
}

bool IsWrapperVtable(const void *vt, HMODULE wrapper) {
    static std::atomic<const void *> cached_vt{nullptr};
    if (vt && vt == cached_vt.load(std::memory_order_relaxed)) return true;
    MEMORY_BASIC_INFORMATION region{};
    if (!vt || !VirtualQuery(vt, &region, sizeof(region)) || region.AllocationBase != wrapper) return false;
    cached_vt.store(vt, std::memory_order_relaxed);
    return true;
}

bool Describe(Address surface, DDSURFACEDESC &desc, HMODULE wrapper) {
    if (!surface || !wrapper || Read<Address>(surface) != 0x7E85D4) return false;
    auto dd = Read<IDirectDrawSurface *>(surface, 0x1C);
    if (!dd || !IsWrapperVtable(*reinterpret_cast<void **>(dd), wrapper)) return false;
    if (dd->IsLost() != DD_OK || dd->GetSurfaceDesc(&desc) != DD_OK) return false;
    return desc.lpSurface && desc.lPitch > 0 && desc.ddpfPixelFormat.dwFlags == DDPF_RGB
        && desc.ddpfPixelFormat.dwRGBBitCount == 16 && !(desc.ddsCaps.dwCaps & (DDSCAPS_FLIP | DDSCAPS_BACKBUFFER))
        && desc.dwWidth == Read<unsigned>(surface, 4) && desc.dwHeight == Read<unsigned>(surface, 8);
}

struct CpuSurfaceView {
    unsigned char *base = nullptr;
    int width = 0, height = 0, pitch = 0, bpp = 0;
};

bool LockedDSurface16(Address surface, CpuSurfaceView &view) {
    if (!surface || Read<Address>(surface) != 0x7E85D4 || Read<int>(surface, 0x0C) <= 0
        || Read<int>(surface, 0x10) != 2) return false;
    Address const desc = Read<Address>(surface, 0x20);
    view = {Read<unsigned char *>(surface, 0x14), Read<int>(surface, 4), Read<int>(surface, 8),
            desc ? Read<int>(desc, 0x10) : 0, 2};
    return view.base && view.width > 0 && view.height > 0 && view.pitch / 2 >= view.width
        && std::uint64_t(view.pitch) * view.height <= UINTPTR_MAX - reinterpret_cast<Address>(view.base);
}

struct ScopedDDrawLock {
    IDirectDrawSurface *dd = nullptr;
    void *bits = nullptr;
    DDSURFACEDESC desc{};

    ScopedDDrawLock() = default;
    ScopedDDrawLock(const ScopedDDrawLock &) = delete;
    ScopedDDrawLock &operator=(const ScopedDDrawLock &) = delete;
    ~ScopedDDrawLock() {
        if (dd) dd->Unlock(bits);
    }

    bool Acquire(Address surface, HMODULE wrapper) {
        if (!surface || !wrapper || Read<Address>(surface) != 0x7E85D4) return false;
        if (Read<unsigned char>(surface, 0x18) || Read<int>(surface, 0x0C) != 0) return false;
        auto *surf = Read<IDirectDrawSurface *>(surface, 0x1C);
        if (!surf || !IsWrapperVtable(*reinterpret_cast<void **>(surf), wrapper)) return false;
        if (surf->IsLost() != DD_OK) return false;
        desc = {};
        desc.dwSize = sizeof(desc);
        if (surf->Lock(nullptr, &desc, DDLOCK_WAIT, nullptr) != DD_OK) return false;
        dd = surf;
        bits = desc.lpSurface;
        return desc.lpSurface && desc.lPitch > 0 && desc.ddpfPixelFormat.dwFlags == DDPF_RGB
            && desc.ddpfPixelFormat.dwRGBBitCount == 16
            && !(desc.ddsCaps.dwCaps & (DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_BACKBUFFER))
            && desc.dwWidth == Read<unsigned>(surface, 4) && desc.dwHeight == Read<unsigned>(surface, 8);
    }
};

struct ScopedCpuSurface {
    ScopedDDrawLock dd_lock{};
    CpuSurfaceView view{};

    bool Acquire(Address surface) {
        if (!surface) return false;
        Address const vt = Read<Address>(surface);
        if (vt == 0x7E2070) {
            int const w = Read<int>(surface, 0x04);
            int const h = Read<int>(surface, 0x08);
            int const bpp = Read<int>(surface, 0x10);
            auto *buf = Read<unsigned char *>(surface, 0x14);
            int const bsize = Read<int>(surface, 0x18);
            if (w <= 0 || h <= 0 || (bpp != 1 && bpp != 2) || !buf) return false;
            if (bsize > 0 && static_cast<std::int64_t>(bsize) < static_cast<std::int64_t>(w) * h * bpp) return false;
            view = {buf, w, h, w * bpp, bpp};
            return true;
        }
        if (vt == 0x7E85D4) {
            if (!dd_lock.Acquire(surface, CncDDrawWrapper())) return false;
            view = {static_cast<unsigned char *>(dd_lock.desc.lpSurface),
                    static_cast<int>(dd_lock.desc.dwWidth), static_cast<int>(dd_lock.desc.dwHeight),
                    static_cast<int>(dd_lock.desc.lPitch), 2};
            return true;
        }
        return false;
    }
};

bool ParallelSurfaceCopy(unsigned char *dst, int dpitch, const unsigned char *src, int spitch,
                         const BoxRect &drect, int bpp) {
    auto parallel = [](int h, auto work) {
        MTRuntime::Parallel_For(h, 32, [&](int y0, int y1, int) { work(y0, y1); });
    };
    if (std::uint64_t(drect.width) * drect.height * bpp >= 524288ull && CpuHasAvx2()) {
        return ParallelBlitRowsWith(dst, dpitch, src, spitch, drect.width, drect.height, bpp,
                                    parallel, Avx2StreamCopyRows);
    }
    return ParallelBlitRows(dst, dpitch, src, spitch, drect.width, drect.height, bpp, parallel);
}

constexpr Address technos = 0xA8EC78;

bool RetailTechnoTable(Address object) {
    auto table = Read<Address>(object);
    return table >= 0x7E1608 && table <= 0x811074 - 0x3FC;
}

GroundCandidate ReadCandidate(Address object) {
    if (!object || !RetailTechnoTable(object) || Method<Address>(object, 0x3C) != 0x6F9DC0) return {-1};
    auto house = Read<Address>(object, 0x21C);
    if (!house) return {-1};
    return {Read<int>(house, 0x30), Read<int>(object, 0x9C), Read<int>(object, 0xA0),
            Read<int>(object, 0x94) == 2, Read<unsigned char>(object, 0x81) != 0, Read<int>(object, 0x6C) == 0};
}

std::uint8_t GroundRTTI(Address object) {
    switch (Read<Address>(object)) {
    case 0x7F5C70: return 1;
    case 0x7E22A4: return 2;
    case 0x7E3EBC: return 6;
    case 0x7EB058: return 15;
    default: return 0;
    }
}

bool InvisibleBuilding(Address object, std::uint8_t rtti) {
    if (rtti != 6) return false;
    Address const btype = Read<Address>(object, 0x520);
    return btype && Read<unsigned char>(btype, 0x1701);
}

bool BuildingTracksAnim(Address bldg, Address target) {
    return FastFindBuildingAnim32(reinterpret_cast<const unsigned char *>(bldg), static_cast<std::uint32_t>(target));
}

GroundFrameEntry ReadGroundFrameEntry(Address vec, int index) {
    Address const object = Read<Address>(vec, static_cast<unsigned>(index) * 4u);
    GroundFrameEntry const invalid{index, object, 0, 0, 32, 0, 0};
    if (!object || !RetailTechnoTable(object) || Method<Address>(object, 0x3C) != 0x6F9DC0) return invalid;
    if (Read<int>(object, 0x94) != 2 || Read<unsigned char>(object, 0x81) || Read<int>(object, 0x6C) <= 0
        || !Read<unsigned char>(object, 0x3D5)) return {-1};
    auto const rtti = GroundRTTI(object);
    if (InvisibleBuilding(object, rtti)) return {-1};
    Address const house = Read<Address>(object, 0x21C);
    if (!house) return invalid;
    int const owner = Read<int>(house, 0x30);
    if (static_cast<unsigned>(owner) >= 32) return invalid;
    std::uint8_t flags = Read<unsigned char>(object, 0x8C) ? 1u : 0u;
    if (Read<unsigned char>(object, 0x41A) || Read<unsigned char>(object, 0x41B)) flags |= 2u;
    return {index, object, Read<int>(object, 0x9C), Read<int>(object, 0xA0),
            static_cast<std::uint8_t>(owner), rtti, flags};
}

template<class Work>
void ParallelGround(int count, int workers, Work work) {
    if (workers > 1 && !MTRuntime::In_Parallel_Region()) {
        MTRuntime::Parallel_For(count, GroundGrain(count, workers), [&](int begin, int end, int) {
            work(begin, end);
        });
    } else {
        work(0, count);
    }
}

Address EnsureGroundFrameCache(int frame, int count, int workers) {
    if (frame < g_TileCacheLastFrame) g_TileCache.Clear();
    g_TileCacheLastFrame = frame;
    Address const vec = Read<Address>(technos, 4);
    if (!vec || count <= 0 || Read<int>(technos, 0x10) != count) {
        g_GroundCache.Invalidate();
        return 0;
    }
    Address const first = Read<Address>(vec);
    Address const mid = Read<Address>(vec, static_cast<unsigned>(count / 2) * 4u);
    Address const last = Read<Address>(vec, static_cast<unsigned>(count - 1) * 4u);
    if (g_GroundCache.Matches(frame, count, vec, first, mid, last)) return vec;
    bool const ready = g_GroundCache.Build(frame, count, vec, first, mid, last,
        [vec](int i) { return ReadGroundFrameEntry(vec, i); },
        [workers](int n, auto work) {
            if (n >= 256) ParallelGround(n, workers, work);
            else work(0, n);
        });
    return ready ? vec : 0;
}

using QueryInt = int (__thiscall *)(Address);
using CombatDamage = int (__thiscall *)(Address, int);
using HumanPlayer = bool (__thiscall *)(Address);
using CanTarget = bool (__thiscall *)(Address, int, int, int, Address, int &, int, Address);

struct GroundZoneView {
    int zone_stride, zone_count;
    const std::uint16_t *cell_zones, *mzone_table;

    bool Load(int mzone) {
        constexpr Address map = 0x0087F7E8u;
        zone_stride = Read<int>(map, 0xF4) + Read<int>(map, 0xF8) + 1;
        zone_count = Read<int>(map, 0x6C);
        cell_zones = Read<const std::uint16_t *>(map, 0x68);
        mzone_table = Read<const std::uint16_t *>(map, 0x18u + static_cast<unsigned>(mzone) * 4u);
        return zone_stride > 0 && zone_count > 0 && cell_zones && mzone_table;
    }

    __forceinline int Lookup(int x, int y) const {
        int const idx = std::clamp((y >> 8) * zone_stride + (x >> 8), 0, zone_count - 1);
        // The second word of each cell selects the zone for the attacker's movement type.
        return static_cast<int>(mzone_table[cell_zones[static_cast<std::size_t>(idx) * 2u + 1u]]);
    }
};

struct GroundScan {
    Address attacker, stack, attacker_tclass;
    int method, mask, zone, range;
    Address coord;
    bool controlled, enemy_only;
    bool check_rtti, require_discovered, check_zone;
    int attacker_mzone;
    BestTarget<Address> best;

    explicit GroundScan(const SyringeRegisters &r, Address spiral_type = 0, Address spiral_coord = 0)
        : attacker(r.ESI), stack(r.ESP),
          attacker_tclass(spiral_type ? spiral_type : Method<QueryType>(attacker, 0x84)(attacker)),
          method(Read<int>(stack, 0x70)), mask(Read<int>(stack, 0x14)),
          zone(spiral_type ? -1 : Read<int>(stack, 0x3C)), range(spiral_type ? Read<int>(stack, 0x2C) : -1),
          coord(spiral_type ? spiral_coord : r.EBP),
          controlled(Read<unsigned char>(stack, 0x13) != 0), enemy_only(Read<unsigned char>(stack, 0x78) != 0),
          best{Read<Address>(stack, 0x20), Read<int>(stack, 0x1C)} {
        check_rtti = (mask & 2) == 0;
        Address const attacker_house = Read<Address>(attacker, 0x21C);
        require_discovered = Read<int>(0x00A8B238) == 0 && attacker_house
            && reinterpret_cast<HumanPlayer>(0x0050B6F0)(attacker_house);
        check_zone = Features().zone_filter && zone >= 0 && attacker_tclass;
        attacker_mzone = check_zone ? Read<int>(attacker_tclass, 0x5B4) : -1;
        if (static_cast<unsigned>(attacker_mzone) >= 12u) check_zone = false;
    }

    static int Count() { return Read<int>(technos, 0x10); }
    static Address ObjectAt(int i) { return Read<const Address *>(technos, 4)[i]; }

    int QueryZone(int x, int y) const {
        GroundZoneView zones{};
        if (check_zone && zones.Load(attacker_mzone)) return zones.Lookup(x, y);
        return QueryRetailZone(x, y);
    }

    int QueryRetailZone(int x, int y) const {
        short cell[2] = {static_cast<short>(x >> 8), static_cast<short>(y >> 8)};
        using QueryZoneFn = int (__thiscall *)(Address, const short *, int, bool);
        return reinterpret_cast<QueryZoneFn>(0x0056D230)(0x0087F7E8, cell, attacker_mzone, false);
    }

    GroundCandidate Describe(Address object) const {
        GroundCandidate c = ReadCandidate(object);
        if (c.owner < 0 || !c.ground) return c;
        if (object == attacker || Read<unsigned char>(object, 0x3D5) == 0) {
            c.skip = true;
            return c;
        }

        auto const rtti = GroundRTTI(object);
        if (check_rtti && rtti != 0 && ((1u << rtti) & static_cast<unsigned>(mask)) == 0) {
            c.skip = true;
            return c;
        }
        if (require_discovered && rtti != 2 && !Read<unsigned char>(object, 0x41A)
            && !Read<unsigned char>(object, 0x41B)) {
            c.skip = true;
            return c;
        }
        if (InvisibleBuilding(object, rtti)) {
            c.skip = true;
            return c;
        }
        if (check_zone && (rtti == 1 || rtti == 15) && Read<unsigned char>(object, 0x8C) == 0) {
            c.skip = QueryZone(c.x, c.y) != zone;
        }
        return c;
    }

    bool AllowsFriendly() const {
        if (controlled || Read<unsigned char>(attacker, 0x298)) return true;
        if (!attacker_tclass || Read<unsigned char>(attacker_tclass, 0x6C0)) return true;
        if (reinterpret_cast<CombatDamage>(0x6F3970)(attacker, -1) < 0) return true;
        return !reinterpret_cast<HumanPlayer>(0x50B730)(Read<Address>(attacker, 0x21C))
            && Method<QueryInt>(attacker, 0x2C)(attacker) == 15
            && Read<unsigned char>(Read<Address>(attacker, 0x6C0), 0xEC3);
    }

    std::optional<GroundRelations> Relations() const {
        auto house = Read<Address>(attacker, 0x21C);
        if (!house) return {};
        int id = Read<int>(house, 0x30);
        if (static_cast<unsigned>(id) >= 32) return {};
        return GroundRelations::For(id, Read<std::uint32_t>(house, 0x5788),
                                   (method & 0x4000) != 0, enemy_only, Read<int>(house, 0x5600));
    }

    void Score(Address object);

    unsigned Finish() const {
        Write(stack, best.object, 0x20);
        Write(stack, best.score, 0x1C);
        return 0x006F9DA1u;
    }

    unsigned Resume(SyringeRegisters &r, int index) const {
        Finish();
        if (index >= Read<int>(technos, 0x10)) return 0x6F9DA1;
        r.EBX = index;
        r.EBP = coord;
        return 0x6F9C7A;
    }
};

void ScoreWithTop(GroundScan &scan, Address object, GroundTileCache::TopCollector *top, int index = -1) {
    int val = 0;
    if (!reinterpret_cast<CanTarget>(0x6F7CA0)(scan.attacker, scan.method, scan.mask, scan.range,
                                               object, val, scan.zone, scan.coord)) return;
    if (val > scan.best.score) scan.best = {object, val};
    if (top) top->Add(object, val, index);
}

void GroundScan::Score(Address object) {
    ScoreWithTop(*this, object, nullptr);
}

unsigned ScanGroundFrame(SyringeRegisters &r, GroundScan &scan, Address vec, int frame, int count,
                         int pad_radius = -1) {
    auto const relations = scan.Relations();
    if (!relations) return 0;
    auto const owners = relations->permitted & (scan.AllowsFriendly() ? ~0u : ~relations->allied);
    bool const spiral = pad_radius >= 0;
    int const cx = spiral ? Read<short>(r.ESP, 0x58) : Read<int>(scan.attacker, 0x9C) >> 8;
    int const cy = spiral ? Read<short>(r.ESP, 0x5A) : Read<int>(scan.attacker, 0xA0) >> 8;
    auto unchanged = [&] { return GroundScan::Count() == count && Read<Address>(technos, 4) == vec; };
    if (!unchanged()) {
        g_GroundCache.Invalidate();
        return 0;
    }
    if (spiral && !g_GroundCache.HasAnyInCellBox(owners, cx, cy, pad_radius)) return 0x006F9DA1u;

    bool const check_range = spiral && scan.range > 0;
    int const ax = check_range ? Read<int>(scan.attacker, 0x9C) : 0;
    int const ay = check_range ? Read<int>(scan.attacker, 0xA0) : 0;
    int const attacker_rtti = check_range ? GroundRTTI(scan.attacker) : 0;
    std::int64_t const range_lim = check_range
        ? std::int64_t(scan.range) + ((attacker_rtti == 1 || attacker_rtti == 15) ? 256 : 1024) : 0;
    std::int64_t const range_lim_sq = range_lim * range_lim;
    GroundZoneView zones{};
    bool const direct_zone = scan.check_zone && zones.Load(scan.attacker_mzone);

    auto eligible = [&](const GroundFrameEntry &e) {
        if (e.object == scan.attacker) return false;
        if (spiral && (std::abs((e.x >> 8) - cx) > pad_radius || std::abs((e.y >> 8) - cy) > pad_radius)) return false;
        if (check_range && (e.rtti == 1 || e.rtti == 15)) {
            std::int64_t const dx = std::int64_t(e.x) - ax, dy = std::int64_t(e.y) - ay;
            if (dx * dx + dy * dy > range_lim_sq) return false;
        }
        if (scan.check_rtti && e.rtti && ((1u << e.rtti) & static_cast<unsigned>(scan.mask)) == 0) return false;
        if (scan.require_discovered && e.rtti != 2 && (e.flags & 2u) == 0) return false;
        if (!spiral && (scan.method & 0x9000) != 0 && e.rtti != 6) return false;
        if (scan.check_zone && (e.rtti == 1 || e.rtti == 15) && (e.flags & 1u) == 0) {
            if (direct_zone) return zones.Lookup(e.x, e.y) == scan.zone;
            return g_GroundCache.CachedZone(scan.attacker_mzone, e.index, e.x, e.y,
                [&](int x, int y) { return scan.QueryRetailZone(x, y); }) == scan.zone;
        }
        return true;
    };
    auto current = [&](const GroundFrameEntry &e) {
        return unchanged() && Read<Address>(vec, static_cast<unsigned>(e.index) * 4u) == e.object;
    };
    auto live = [](Address object) {
        return Read<int>(object, 0x6C) > 0 && !Read<unsigned char>(object, 0x81)
            && Read<unsigned char>(object, 0x3D5) != 0;
    };

    int const st = Read<int>(0x00A8B238);
    bool const use_tile = Features().ground_tile_cache && (st == 0 || st == 5) && scan.attacker_tclass
        && !Read<unsigned char>(scan.attacker_tclass, 0x6B0) && (spiral || !scan.best.object);
    GroundTileCache::Key key{};
    GroundTileCache::TopCollector top;
    if (use_tile) {
        Address const house = Read<Address>(scan.attacker, 0x21C);
        if (!house) return 0;
        key = {Read<int>(house, 0x30), scan.attacker_tclass, scan.method, scan.mask, scan.zone,
               scan.range, cx >> 2, cy >> 2, scan.enemy_only, spiral};
        auto const *hit = scan.best.object ? nullptr : g_TileCache.Find(key, frame);
        if (hit) {
            auto const previous = scan.best;
            auto const &indices = g_TileCache.TargetIndices(key);
            for (unsigned i = 0; i < hit->count; ++i) {
                // A target must still occupy its original Technos slot before it can be read.
                auto const *e = g_GroundCache.EntryAt(indices[i]);
                if (!e || e->object != hit->targets[i] || !(owners & (1u << e->owner)) || !eligible(*e)) continue;
                if (!current(*e)) {
                    g_GroundCache.Invalidate();
                    return 0;
                }
                if (!live(e->object)) continue;
                ScoreWithTop(scan, e->object, nullptr);
                if (!current(*e)) {
                    g_GroundCache.Invalidate();
                    return 0;
                }
            }
            Address const tclass = scan.attacker_tclass;
            int const vhp_scan = Read<int>(tclass, 0x394);
            Address const best_obj = scan.best.object;
            if (best_obj && scan.best.score > previous.score
                && (vhp_scan == 0 || Read<int>(best_obj, 0x70) > 0)) {
                return spiral ? scan.Finish() : scan.Resume(r, count);
            }
            scan.best = previous;
        }
    }

    bool mutated = false, resume_current = false;
    int next = g_GroundCache.VisitHousesOrdered(owners, [&](const GroundFrameEntry &e) {
        if (!eligible(e)) return true;
        if (!current(e)) {
            mutated = resume_current = true;
            return false;
        }
        if (!live(e.object)) return true;
        ScoreWithTop(scan, e.object, use_tile ? &top : nullptr, e.index);
        if (!unchanged()) {
            mutated = true;
            return false;
        }
        return true;
    });
    if (next < 0) return 0;
    if (mutated || !unchanged()) {
        g_GroundCache.Invalidate();
        if (spiral) return 0;
        return scan.Resume(r, next - static_cast<int>(resume_current));
    }
    if (use_tile && top.count) g_TileCache.Store(key, frame, top);
    return spiral ? scan.Finish() : scan.Resume(r, count);
}

// Resume before the native friendship branch so modified friendly-fire and layer rules still run.
unsigned CheckOwner(SyringeRegisters &r) {
    Address object = GroundScan::ObjectAt(r.EBX);
    if (!object || Method<Address>(object, 0x3C) != 0x6F9DC0) return 0;
    auto house = Read<Address>(r.ESI, 0x21C);
    auto owner = Read<Address>(object, 0x21C);
    if (!house || !owner) return 0;
    OwnerResult(r, Read<Address>(technos, 4), object, house, owner, Read<int>(house, 0x30),
                Read<int>(owner, 0x30), Read<unsigned>(house, 0x5788));
    Write<int>(r.ESP, 0, 0x74);
    return 0x6F9C97;
}

std::atomic<std::uint64_t> g_VoxelEpoch{1};

struct PendingBulletVoxel {
    BulletVoxelCache::Key key;
    Address bullet;
    std::uint64_t epoch;
    bool active;
};

static thread_local PendingBulletVoxel pending{};
static thread_local EventOverflowQueue g_OutOverflow;
static thread_local ExtraSelectableList g_ExtraSelect;
static thread_local BoxRect g_PendingBand{};
static thread_local bool g_PendingBandValid = false;
static thread_local bool g_SelectTheseExtraRan = false;

unsigned HandleOutListOverflow(Address ev_ptr, unsigned success_ret) {
    g_OutOverflow.SyncFrame(Read<int>(0x00A8ED84));
    if (!ev_ptr || (Read<int>(0x00A802C8) < 128 && g_OutOverflow.Empty())) return 0;
    auto const get_time = Read<DWORD (__stdcall *)()>(0x007E1530);
    return g_OutOverflow.Push(reinterpret_cast<const void *>(ev_ptr), get_time()) ? success_ret : 0;
}

BulletVoxelCache &BulletCache() {
    static thread_local BulletVoxelCache cache;
    return cache;
}

// Evaluates pure retail Sort_Y implementations directly without virtual dispatch.
bool TryInlineSortY(Address obj, int &out_key) {
    if (!obj) return false;
    Address const vt = Read<Address>(obj);
    if (vt < 0x7E1608 || vt > 0x811074 - 0xC0) return false;
    Address const sort_fn = Read<Address>(vt, 0xB8);
    Address const render_fn = Read<Address>(vt, 0xAC);
    Address const center_fn = Read<Address>(vt, 0x48);
    if (sort_fn == 0x5F6BD0 && render_fn == 0x41BE00 && center_fn == 0x5F65A0) {
        out_key = static_cast<int>(static_cast<std::uint32_t>(Read<int>(obj, 0xA0))
            + static_cast<std::uint32_t>(Read<int>(obj, 0x9C)));
        return true;
    }
    if (sort_fn == 0x449410 && render_fn == 0x459EF0) {
        Address const btype = Read<Address>(obj, 0x520);
        if (!btype) return false;
        std::uint32_t const base = (static_cast<std::uint32_t>(Read<int>(obj, 0xA0)) - 0x80u)
            + (static_cast<std::uint32_t>(Read<int>(obj, 0x9C)) - 0x80u);
        int const adj = (Read<unsigned char>(btype, 0x16C5) ? 32 : 0)
            - (Read<unsigned char>(btype, 0x16B7) ? 16 : 0);
        out_key = static_cast<int>(base + static_cast<std::uint32_t>(adj));
        return true;
    }
    if (sort_fn == 0x422BC0 && render_fn == 0x41BE00 && center_fn == 0x422BE0) {
        Address const owner = Read<Address>(obj, 0xCC);
        std::uint32_t ox = 0, oy = 0;
        if (owner) {
            Address const ovt = Read<Address>(owner);
            if (ovt < 0x7E1608 || ovt > 0x811074 - 0xC0 || Read<Address>(ovt, 0x48) != 0x5F65A0) return false;
            ox = static_cast<std::uint32_t>(Read<int>(owner, 0x9C));
            oy = static_cast<std::uint32_t>(Read<int>(owner, 0xA0));
        }
        std::uint32_t const cx = ox + static_cast<std::uint32_t>(Read<int>(obj, 0x9C));
        std::uint32_t const cy = oy + static_cast<std::uint32_t>(Read<int>(obj, 0xA0));
        out_key = static_cast<int>(cy + cx + static_cast<std::uint32_t>(Read<int>(obj, 0x104)));
        return true;
    }
    return false;
}

Address LongRouteCell(short x, short y) {
    using LookupCell = Address (__thiscall *)(Address, const CellWord *);
    CellWord const cell{x, y};
    Address const cptr = reinterpret_cast<LookupCell>(0x005657A0)(0x0087F7E8, &cell);
    if (!cptr || (Read<std::uint32_t>(cptr, 0x140) & 0x100u) != 0) return 0;
    return cptr;
}

bool EligibleLongRoute(Address foot, int path_offset, int avoidance, short dest_x, short dest_y,
                       int &out_mzone, int &out_speed) {
    int const session = Read<int>(0x00A8B238);
    if ((session != 0 && session != 5) || !foot || path_offset != 0 || avoidance != 0) return false;
    Address const vt = Read<Address>(foot);
    if (vt != 0x7F5C70 && vt != 0x7EB058) return false;
    if (vt == 0x7F5C70 && Read<Address>(foot, 0x6C8) != 0) return false;
    if (Read<unsigned char>(foot, 0x8C) != 0) return false;
    Address const tclass = Method<QueryType>(foot, 0x84)(foot);
    if (!tclass || Read<unsigned char>(tclass, 0xC94) != 0 || !LongRouteCell(dest_x, dest_y)) return false;
    out_mzone = Read<int>(tclass, 0x5B4);
    out_speed = Read<int>(tclass, 0x67C);
    return true;
}

struct SightRingEntry {
    short dx, dy, occ_x, occ_y;
    std::uint8_t req_sight;
};

const SightRingEntry *SightRingTable(int &out_max_occ) {
    static std::array<SightRingEntry, 369> table{};
    static int max_occ = 0;
    static std::atomic<bool> initialized{false};
    if (initialized.load(std::memory_order_acquire)) {
        out_max_occ = max_occ;
        return table.data();
    }
    if (Read<std::uint32_t>(0x00ABD494) == 0) return nullptr;
    int occ_bound = 0;
    for (int i = 0; i < 369; ++i) {
        auto const c = Read<CellWord>(0x00ABD490, static_cast<unsigned>(i * 4));
        CellWord occ{0, 0};
        if (i < 309) {
            occ = Read<CellWord>(0x00ABCF60, static_cast<unsigned>(i * 4));
            occ_bound = std::max({occ_bound, occ.x < 0 ? -occ.x : int(occ.x), occ.y < 0 ? -occ.y : int(occ.y)});
        }
        int const adx = c.x < 0 ? -c.x : c.x;
        int const dist = static_cast<int>(std::sqrt(double(c.x) * c.x + double(c.y) * c.y));
        table[static_cast<std::size_t>(i)] = {c.x, c.y, occ.x, occ.y,
            static_cast<std::uint8_t>(std::max(adx, dist))};
    }
    max_occ = occ_bound;
    initialized.store(true, std::memory_order_release);
    out_max_occ = max_occ;
    return table.data();
}

bool InRadarCell(int x, int y, int play_w, int play_h) {
    return (x + y > play_w) && (x - y < play_w) && (y - x < play_w) && (x + y <= play_w + 2 * play_h);
}

bool SightBoxReady(int cx, int cy, int reach, const Address *array_ptr) {
    int const left = cx - reach, right = cx + reach, top = cy - reach, bottom = cy + reach;
    if (left < 0 || right >= 512 || top < 0 || bottom >= 512) return false;
    for (int y = top; y <= bottom; ++y) {
        const Address *row = array_ptr + (y << 9);
        for (int x = left; x <= right; ++x) {
            if (!row[x]) return false;
        }
    }
    return true;
}

Address LookupCellSerial(const Address *array_ptr, int x, int y) {
    int const idx = (y << 9) + x;
    if (idx >= 0 && idx < 0x40000) {
        Address const c = array_ptr[idx];
        if (c) return c;
    }
    CellWord const raw{static_cast<short>(x), static_cast<short>(y)};
    Write(0x00ABDC74, raw);
    return 0x00ABDC50;
}

}

extern "C" __declspec(dllexport) HRESULT __cdecl SyringeHandshake(SyringeHandshakeInfo *info) {
    if (!info || info->cbSize < static_cast<int>(sizeof(*info))) return E_INVALIDARG;
    if (!RetailFileIdentity(info->exeTimestamp, info->exeFilesize) && !ReadSettings().allow_unknown) return S_FALSE;
    if (info->Message && info->cchMessage > 0) {
        lstrcpynA(info->Message, "RA2ModernMT", info->cchMessage);
    }
    return S_OK;
}

extern "C" __declspec(dllexport) std::uint64_t __cdecl MTSyringeInspectModule(const void *mapped_base,
                                                                              std::uint64_t disk_size) {
    return InspectMappedModule(reinterpret_cast<Address>(mapped_base), disk_size, ReadSettings()).Mask();
}

extern "C" __declspec(dllexport) unsigned __cdecl MTVectorFindPtr(SyringeRegisters *r) {
    if (!r || r->origin != vector_find_ptr_hook || !Features().fast_vector_find || !r->ECX || !r->ESP) return 0;
    int const count = Read<int>(r->ECX, 0x10);
    if (count <= 0) {
        r->EAX = 0xFFFFFFFFu;
        return 0x004E0573u;
    }
    Address const target_ptr = Read<Address>(r->ESP, 4);
    auto const *vec = Read<const std::uint32_t *>(r->ECX, 4);
    if (!target_ptr || !vec) return 0;
    int const idx = FastFindPtr32(vec, count, Read<std::uint32_t>(target_ptr));
    r->EAX = static_cast<unsigned>(idx);
    return 0x004E0573u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTOutListMission4(SyringeRegisters *r) {
    if (!r || r->origin != outlist_mission4_hook || !Features().unlimited_control) return 0;
    return HandleOutListOverflow(r->EAX, 0x00646F4Eu);
}

extern "C" __declspec(dllexport) unsigned __cdecl MTOutListMission6(SyringeRegisters *r) {
    if (!r || r->origin != outlist_mission6_hook || !Features().unlimited_control) return 0;
    return HandleOutListOverflow(r->EAX, 0x0064702Bu);
}

extern "C" __declspec(dllexport) unsigned __cdecl MTOutListTechno(SyringeRegisters *r) {
    if (!r || r->origin != outlist_techno_hook || !Features().unlimited_control) return 0;
    return HandleOutListOverflow(r->ESP + 0x10u, 0x006FFEADu);
}

namespace {

bool IsCombatAIUnit(Address u, int rtti) {
    if (rtti != 1 && rtti != 15) return false;
    if (Read<Address>(u, 0x34) || !Read<unsigned char>(u, 0x90)
        || Read<int>(u, 0x6C) <= 0 || Read<unsigned char>(u, 0x81)) return false;
    using QueryBool = bool (__thiscall *)(Address);
    if (Method<QueryBool>(u, 0x1D4)(u) || Method<QueryBool>(u, 0x1D8)(u)
        || Method<QueryBool>(u, 0x37C)(u) || Method<QueryBool>(u, 0x380)(u)) return false;

    Address const ttype = Method<QueryType>(u, 0x84)(u);
    if (!ttype) return false;
    if (Read<int>(ttype, 0x5E0) > 0 || Read<unsigned char>(ttype, 0x5EC) != 0
        || Read<Address>(ttype, 0x404) != 0) return false;
    if (!Read<Address>(ttype, 0x898) && !Read<Address>(ttype, 0x8B4)) return false;
    if (rtti == 1) {
        if (Read<unsigned char>(ttype, 0xE0C) || Read<unsigned char>(ttype, 0xE0E)
            || Read<unsigned char>(ttype, 0xE0F)) return false;
    } else {
        if (Read<unsigned char>(ttype, 0xEBE) || Read<unsigned char>(ttype, 0xEC1)
            || Read<unsigned char>(ttype, 0xEC2) || Read<unsigned char>(ttype, 0xEC3)
            || Read<unsigned char>(ttype, 0xEC4) || Read<unsigned char>(ttype, 0xEC5)
            || Read<unsigned char>(ttype, 0xEC6)) return false;
    }
    return true;
}

void ScatterAIFoot(Address u) {
    Method<void (__thiscall *)(Address, Address, bool, bool)>(u, 0x174)(u, 0x00B0E968u, true, false);
}

void SweepStuckAIFoot() {
    if (!Features().ai_unstuck_fix || !SkirmishAIGame()) return;
    int const frame = Read<int>(0x00A8ED84);
    if (!g_FootUnstuck.BeginSweep(frame)) return;

    int nudges = 0;
    constexpr int max_nudges = 32;
    auto scan_vec = [&](Address vec_addr, int expected_rtti) {
        auto const *items = Read<const Address *>(vec_addr, 4);
        int const count = Read<int>(vec_addr, 16);
        if (!items || count <= 0 || count > 65536) return;
        for (int i = 0; i < count && nudges < max_nudges; ++i) {
            Address const u = items[i];
            if (!u) continue;
            Address const house = Read<Address>(u, 0x21C);
            if (IsHumanHouse(house)) continue;
            if (!IsCombatAIUnit(u, expected_rtti)) continue;
            int const mission = Method<QueryInt>(u, 0x184)(u);
            if (mission != 1 && mission != 2 && mission != 5 && mission != 11
                && mission != 15 && mission != 25 && mission != 29) continue;

            Address const tar = Read<Address>(u, 0x2B4);
            bool const in_range = tar != 0 && Method<bool (__thiscall *)(Address, Address)>(u, 0x3AC)(u, tar);
            FootSnapshot fs{};
            fs.unit = u;
            fs.uid = Read<int>(u, 0x10);
            fs.frame = frame;
            fs.x = Read<int>(u, 0x9C);
            fs.y = Read<int>(u, 0xA0);
            fs.mission = mission;
            fs.has_team = Read<Address>(u, 0x5D4) != 0;
            fs.has_target = tar != 0;
            fs.has_navcom = Read<Address>(u, 0x5A4) != 0;
            fs.in_weapon_range = in_range;
            fs.is_skirmish = true;

            auto const act = g_FootUnstuck.Evaluate(fs);
            if (act == FootUnstuckAction::None) continue;
            ++nudges;
            Write<unsigned char>(u, 0, 0x688);
            Write<int>(u, 3, 0x64C);
            if (act == FootUnstuckAction::ResetTargetAndScatter) {
                Method<void (__thiscall *)(Address, Address)>(u, 0x3C8)(u, 0);
                Method<void (__thiscall *)(Address, Address, bool)>(u, 0x480)(u, 0, true);
                if (Read<int>(u, 0xB0) != -1) {
                    reinterpret_cast<bool (__thiscall *)(Address)>(0x004D8F80)(u);
                }
            }
            ScatterAIFoot(u);
            if (act == FootUnstuckAction::WakeToHunt) {
                Method<void (__thiscall *)(Address, int, bool)>(u, 0x1E8)(u, 15, false);
            }
        }
    };
    scan_vec(0x008B4108u, 1);
    scan_vec(0x00A83DE8u, 15);
}

}

extern "C" __declspec(dllexport) unsigned __cdecl MTQueueAINormal(SyringeRegisters *r) {
    if (!r || r->origin != queue_ai_normal_hook) return 0;
    SweepStuckAIFoot();
    if (!Features().unlimited_control) return 0;
    g_OutOverflow.SyncFrame(Read<int>(0x00A8ED84));
    if (g_OutOverflow.Empty()) return 0;

    using ExecuteDoList = int (__fastcall *)(int, int, Address, Address, Address);
    using CleanDoList = void (__fastcall *)(Address);
    auto &count = *reinterpret_cast<int *>(0x008B41F8);
    auto &tail = *reinterpret_cast<int *>(0x008B4200);
    constexpr int capacity = 16384;
    while (!g_OutOverflow.Empty()) {
        g_OutOverflow.DrainInto(count, tail, capacity, reinterpret_cast<unsigned char *>(0x008B4204),
                                reinterpret_cast<unsigned long *>(0x00A70204), true);
        if (g_OutOverflow.Empty() || count != capacity) break;

        Address const player = Read<Address>(0x00A83D4C);
        int const base_house = player ? Read<int>(Read<Address>(player, 0x34), 0xB8) : 0;
        int const executed = reinterpret_cast<ExecuteDoList>(0x0064C380)(1, base_house, 0, 0, 0);
        reinterpret_cast<CleanDoList>(0x0064D990)(0);
        if (!executed || count >= capacity) break;
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTQueueAIMulti(SyringeRegisters *r) {
    if (!r || r->origin != queue_ai_multi_hook || !Features().unlimited_control) return 0;
    g_OutOverflow.SyncFrame(Read<int>(0x00A8ED84));
    if (!g_OutOverflow.Empty()) {
        g_OutOverflow.DrainInto(*reinterpret_cast<int *>(0x00A802C8), *reinterpret_cast<int *>(0x00A802D0),
                                128, reinterpret_cast<unsigned char *>(0x00A802D4),
                                reinterpret_cast<unsigned long *>(0x00A83A54), false);
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTResetSelectables(SyringeRegisters *r) {
    if (r && r->origin == reset_selectables_hook && Features().unlimited_select) {
        g_ExtraSelect.Clear();
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTAddSelectable(SyringeRegisters *r) {
    if (!r || r->origin != add_selectable_hook || !Features().unlimited_select || !r->ECX || !r->ESP) return 0;
    int const sel_count = Read<int>(r->ECX, 0xDB0);
    g_ExtraSelect.SyncBaseCount(sel_count);
    if (sel_count < 500) return 0;

    Address const obj = Read<Address>(r->ESP, 4);
    int const px = Read<int>(r->ESP, 8), py = Read<int>(r->ESP, 0x0C);
    int const w = Read<int>(0x00886FA8), h = Read<int>(0x00886FAC);
    bool added = false;
    if (px >= -32 && px <= w + 32 && py >= -32 && py <= h + 32) {
        added = g_ExtraSelect.Add(obj, px + Read<int>(r->ECX, 0xB0), py + Read<int>(r->ECX, 0xB4));
    }
    r->EAX = added ? 1u : 0u;
    return 0x006D9F71u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTDetachSelectable(SyringeRegisters *r) {
    if (r && r->origin == detach_selectable_hook && Features().unlimited_select) {
        g_ExtraSelect.Detach(r->ECX);
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTRubberBandExtra(SyringeRegisters *r) {
    if (!r || r->origin != rubber_band_extra_hook || !Features().unlimited_select || !r->ECX) return 0;
    int const sel_count = Read<int>(r->ECX, 0xDB0);
    g_ExtraSelect.SyncBaseCount(sel_count);
    if (sel_count == 0) return 0;
    int const sx = Read<int>(r->ECX, 0xD90), sy = Read<int>(r->ECX, 0xD94);
    int const ex = Read<int>(r->ECX, 0xD98), ey = Read<int>(r->ECX, 0xD9C);
    int const x0 = std::min(sx, ex), x1 = std::max(sx, ex);
    int const y0 = std::min(sy, ey), y1 = std::max(sy, ey);
    int const tx = Read<int>(r->ECX, 0xB0), ty = Read<int>(r->ECX, 0xB4);
    for (auto const &e : g_ExtraSelect.Entries()) {
        if (!e.object || !Read<unsigned char>(e.object, 0x90)) continue;
        int const px = e.x - tx, py = e.y - ty;
        if (px >= x0 && px <= x1 && py >= y0 && py <= y1) return 0x006DA13Eu;
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTSelectAtExtra(SyringeRegisters *r) {
    if (!r || r->origin != select_at_extra_hook || !Features().unlimited_select || !r->EBP || !r->ESP) return 0;
    int const sel_count = Read<int>(r->EBP, 0xDB0);
    g_ExtraSelect.SyncBaseCount(sel_count);
    if (sel_count == 0) return 0;
    if (g_ExtraSelect.Count() == 0) return 0;

    unsigned bestdist = Read<unsigned>(r->ESP, 0x10);
    Address best = Read<Address>(r->ESP, 0x18);
    int const pixelx = Read<int>(r->ESP, 0x1C), pixely = Read<int>(r->ESP, 0x20);
    using DynCastTechno = Address (__fastcall *)(Address);
    for (auto const &e : g_ExtraSelect.Entries()) {
        if (!e.object) continue;
        Address const tech = reinterpret_cast<DynCastTechno>(0x0040DD20)(e.object);
        bool const pass = tech && Read<unsigned char>(e.object, 0x90) != 0
            && Read<unsigned char>(tech, 0x81) == 0
            && (Read<unsigned char>(tech, 0x41A) != 0 || Read<int>(tech, 0x220) != 2);
        if (!pass) continue;
        int const dx = e.x - pixelx, dy = e.y - pixely;
        unsigned const dist = static_cast<unsigned>(static_cast<int>(double(dx * dx) + double(dy * dy) * 0.5));
        if (dist < bestdist && dist < 200u) {
            bestdist = dist;
            best = e.object;
            Write<unsigned>(r->ESP, bestdist, 0x10);
            Write<Address>(r->ESP, best, 0x18);
        }
    }
    return 0;
}

namespace {

void SelectExtraInRect(Address tactical, const BoxRect &rect, Address callback) {
    if (!tactical || !rect.Valid()) return;
    int const sel_count = Read<int>(tactical, 0xDB0);
    g_ExtraSelect.SyncBaseCount(sel_count);
    if (sel_count == 0 || g_ExtraSelect.Count() == 0) return;
    int const tx = Read<int>(tactical, 0xB0), ty = Read<int>(tactical, 0xB4);

    using IsTypeSelFn = bool (__cdecl *)();
    using TypeSelFn = void (__fastcall *)(Address);
    using IsVehFn = bool (__thiscall *)(Address);
    using QueryBool = bool (__thiscall *)(Address);
    using CallbackFn = void (__fastcall *)(Address);
    for (std::size_t i = 0; i < g_ExtraSelect.Count(); ++i) {
        auto const e = g_ExtraSelect.Entries()[i];
        Address const obj = e.object;
        if (!obj || Read<unsigned char>(obj, 0x90) == 0) continue;
        int const px = e.x - tx, py = e.y - ty;
        if (px < rect.x || px >= rect.x + rect.width || py < rect.y || py >= rect.y + rect.height) continue;
        if (reinterpret_cast<IsTypeSelFn>(0x00732D00)()) {
            Address const cls = Method<QueryType>(obj, 0x88)(obj);
            if (cls) reinterpret_cast<TypeSelFn>(0x007327D0)(cls + 0x24u);
            continue;
        }
        if (callback) {
            reinterpret_cast<CallbackFn>(callback)(obj);
            continue;
        }
        int const rtti = Method<QueryInt>(obj, 0x2C)(obj);
        bool force = false;
        if (rtti == 6) {
            Address const btype = Read<Address>(obj, 0x520);
            if (btype && Read<Address>(btype, 0x408) && reinterpret_cast<IsVehFn>(0x00465D40)(btype)) {
                force = true;
            }
        }
        Address const owner = Method<QueryType>(obj, 0x3C)(obj);
        if (owner && reinterpret_cast<HumanPlayer>(0x0050B6F0)(owner) && Method<QueryBool>(obj, 0x138)(obj)
            && (rtti != 6 || force)) {
            if (Method<QueryBool>(obj, 0x14C)(obj)) Write<unsigned char>(0x00822CF2, 0);
        }
    }
}

}

extern "C" __declspec(dllexport) unsigned __cdecl MTSelectTheseExtra(SyringeRegisters *r) {
    if (!r || r->origin != select_these_extra_hook || !Features().unlimited_select || !r->EBP || !r->ESP) return 0;
    g_SelectTheseExtraRan = true;
    Address const rect_ptr = Read<Address>(r->ESP, 0x18);
    Address const callback = Read<Address>(r->ESP, 0x1C);
    if (!rect_ptr) return 0;
    SelectExtraInRect(r->EBP, Read<BoxRect>(rect_ptr), callback);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTSelectBandPre(SyringeRegisters *r) {
    if (!r || r->origin != select_band_pre_hook || !Features().unlimited_select) return 0;
    g_SelectTheseExtraRan = false;
    g_PendingBandValid = false;
    Address const tac = Read<Address>(0x00887324);
    if (!tac) return 0;
    int const sx = Read<int>(tac, 0xD90), sy = Read<int>(tac, 0xD94);
    int const ex = Read<int>(tac, 0xD98), ey = Read<int>(tac, 0xD9C);
    if (sx != 0 || sy != 0) {
        int const x0 = std::min(sx, ex), x1 = std::max(sx, ex);
        int const y0 = std::min(sy, ey), y1 = std::max(sy, ey);
        g_PendingBand = {x0, y0, x1 - x0 + 1, y1 - y0 + 1};
        g_PendingBandValid = g_PendingBand.Valid();
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTSelectBandPost(SyringeRegisters *r) {
    if (!r || r->origin != select_band_post_hook || !Features().unlimited_select) return 0;
    bool const need_extra = g_PendingBandValid && !g_SelectTheseExtraRan;
    g_PendingBandValid = false;
    g_SelectTheseExtraRan = false;
    if (need_extra) {
        Address const tac = Read<Address>(0x00887324);
        if (tac) SelectExtraInRect(tac, g_PendingBand, 0x004AC2B0u);
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTSelectableCount(SyringeRegisters *r) {
    if (!r || r->origin != selectable_count_hook || !Features().unlimited_select || !r->ECX) return 0;
    int const sel_count = Read<int>(r->ECX, 0xDB0);
    g_ExtraSelect.SyncBaseCount(sel_count);
    r->EAX = static_cast<unsigned>(sel_count + static_cast<int>(g_ExtraSelect.Count()));
    return 0x006DC426u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTSelectableObject(SyringeRegisters *r) {
    if (!r || r->origin != selectable_object_hook || !Features().unlimited_select || !r->ESP) return 0;
    int const idx = Read<int>(r->ESP, 4);
    if (idx < 500) return 0;
    r->EAX = g_ExtraSelect.ObjectAt(static_cast<std::size_t>(idx - 500));
    return 0x006DC43Eu;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTCalcProjectilePitch(SyringeRegisters *r) {
    if (!r || r->origin != calc_pitch_hook || !Features().arcing_fix || !r->ESP) return 0;

    bool const high_arc = (r->ECX & 0xFFu) != 0;
    int const speed = static_cast<int>(r->EDX);
    int const distance = Read<int>(r->ESP, 0x04);
    int const height = Read<int>(r->ESP, 0x08);
    double const gravity = Read<double>(r->ESP, 0x0C);
    Address const pitch_ptr = Read<Address>(r->ESP, 0x14);
    if (!pitch_ptr) return 0;

    double angle = 0.0;
    bool const ok = SolveProjectilePitchRad(high_arc, speed, distance, height, gravity, angle);
    if (ok) Write<short>(pitch_ptr, RadianToRetailDir(angle));
    r->EAX = ok ? 1u : 0u;
    return 0x0048A9CAu;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTArcingFireFix(SyringeRegisters *r) {
    if (!r || r->origin != arcing_fire_hook || !Features().arcing_fix
        || !r->ESI || !r->EBX || !r->EBP || !r->ESP) return 0;
    // Radial fans keep their spread and use MTCalcProjectilePitch.
    if (Read<int>(r->ESP, 0x68) > 0) return 0;
    Address const btype = Read<Address>(r->EBX, 0xAC);
    if (!btype) return 0;
    // Turning, vertical and dropping projectiles also use MTCalcProjectilePitch.
    if (Read<int>(btype, 0x2DC) > 0 || Read<unsigned char>(btype, 0x2C0) != 0
        || Read<unsigned char>(btype, 0x29C) != 0) return 0;

    double const gravity = Read<double>(r->ESP, 0x70);
    int const dx = Read<int>(r->ESP, 0x94), dy = Read<int>(r->ESP, 0x98), dz = static_cast<int>(r->EDI);
    int const max_speed = Read<int>(r->ESP, 0x28);
    int const which = Read<int>(r->EBP, 0x0C);
    using ShouldHighArcFn = bool (__thiscall *)(Address, int);
    bool const high_arc = reinterpret_cast<ShouldHighArcFn>(0x0070D590)(r->ESI, which);
    double vx = 0.0, vy = 0.0, vz = 0.0;
    if (!SolveArcingVelocity(dx, dy, dz, max_speed, gravity, high_arc, vx, vy, vz)) return 0;

    Write(r->ESP, vx, 0x50);
    Write(r->ESP, vy, 0x58);
    Write(r->ESP, vz, 0x60);
    Write<unsigned char>(r->ESP, 1, 0x27);
    return 0x006FF006u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTWalkArrive(SyringeRegisters *r) {
    if (!r || r->origin != walk_arrive_hook) return 0;
    if (!Features().fast_walk_fix || !r->ECX) {
        return static_cast<int>(r->EAX) < 17 ? 0x0075BD79u : 0x0075BF85u;
    }
    using QueryBool = bool (__thiscall *)(Address);
    bool const emp = Method<QueryBool>(r->ECX, 0x37C)(r->ECX);
    int const speed = emp ? 0 : Method<QueryInt>(r->ECX, 0x538)(r->ECX);
    int const dist = static_cast<int>(r->EAX);
    return dist <= WalkArrivalDistance(16, speed, emp) ? 0x0075BD79u : 0x0075BF85u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTWalkStepClamp(SyringeRegisters *r) {
    if (!r || r->origin != walk_clamp_hook || !Features().fast_walk_fix || !r->EBP || !r->EBX) return 0;
    Address const linked = Read<Address>(r->EBP, 0x0C);
    if (!linked) return 0;
    int const speed = static_cast<int>(r->EAX);
    if (speed <= 16) return 0;
    int const dx = Read<int>(r->EBX, 0) - Read<int>(linked, 0x9C);
    int const dy = Read<int>(r->EBX, 4) - Read<int>(linked, 0xA0);
    int const dist = static_cast<int>(std::hypot(double(dx), double(dy)));
    r->EAX = static_cast<unsigned>(ClampWalkStep(speed, dist));
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTMechArrive(SyringeRegisters *r) {
    if (!r || r->origin != mech_arrive_hook) return 0;
    if (!Features().fast_walk_fix || !r->ECX) {
        return static_cast<int>(r->EAX) < 16 ? 0x005B11E6u : 0x005B14AAu;
    }
    using QueryBool = bool (__thiscall *)(Address);
    bool const emp = Method<QueryBool>(r->ECX, 0x37C)(r->ECX);
    int const speed = emp ? 0 : Method<QueryInt>(r->ECX, 0x538)(r->ECX);
    int const dist = static_cast<int>(r->EAX);
    return dist <= WalkArrivalDistance(15, speed, emp) ? 0x005B11E6u : 0x005B14AAu;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTMechStepClamp(SyringeRegisters *r) {
    if (!r || r->origin != mech_clamp_hook || !Features().fast_walk_fix || !r->EBX) return 0;
    Address const linked = Read<Address>(r->EBX, 0x0C);
    if (!linked) return 0;
    int const speed = static_cast<int>(r->EAX);
    if (speed <= 15) return 0;
    int const dx = Read<int>(r->EBX, 0x24) - Read<int>(linked, 0x9C);
    int const dy = Read<int>(r->EBX, 0x28) - Read<int>(linked, 0xA0);
    int const dist = static_cast<int>(std::hypot(double(dx), double(dy)));
    r->EAX = static_cast<unsigned>(ClampWalkStep(speed, dist));
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTAStarReset(SyringeRegisters *) {
    g_MapTopologyEpoch.fetch_add(1, std::memory_order_relaxed);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTUnregSubzone(SyringeRegisters *) {
    g_MapTopologyEpoch.fetch_add(1, std::memory_order_relaxed);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTRegSubzone(SyringeRegisters *) {
    g_MapTopologyEpoch.fetch_add(1, std::memory_order_relaxed);
    return 0;
}

namespace {

struct AvoidanceGuard {
    Address astar, foot;

    AvoidanceGuard(Address search, Address unit, int avoidance)
        : astar(search), foot(avoidance ? unit : 0) { Toggle(); }
    ~AvoidanceGuard() { Toggle(); }

    void Toggle() const {
        if (foot) reinterpret_cast<void (__thiscall *)(Address, Address)>(0x0042ACF0)(astar, foot);
    }
};

struct HierLevel {
    int start, end, entry_count, bound;
    int *final_ids, *working_ids;
    float *costs;
    Address track_vec;
};

struct HierNode {
    int parent, subzone;
    float score;
    int depth;
};
static_assert(sizeof(HierNode) == 16);

int SearchHierLevel(const HierLevel &level, const HierLevel *coarser, int lvl, Address node_pool,
                    int unique_id, const int *pass_table, Address house, double threat_avoidance) {
    static constexpr float kPassScore[8] = {1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f};
    using QueryThreat = int (__thiscall *)(Address, Address, int, int, int);
    auto &heap = g_HierHeap;
    heap.Clear();
    Write(node_pool, HierNode{-1, level.start, 0.0f, 0});
    int node_count = 1;
    level.working_ids[level.start] = unique_id;
    level.costs[level.start] = 0.0f;
    heap.Push(0.0f, 0u);

    while (!heap.Empty()) {
        auto const top = heap.Pop();
        Address const best_node = node_pool + top.node_idx * sizeof(HierNode);
        int const from_sub = Read<int>(best_node, 4);
        if (from_sub == level.end) return static_cast<int>(top.node_idx);
        if (top.score > level.costs[from_sub]) continue;
        int const next_depth = Read<int>(best_node, 12) + 1;
        Address const from_tr = level.track_vec + static_cast<unsigned>(from_sub) * 36u;
        int const conn_count = Read<int>(from_tr, 0x10);
        Address const conn_vec = Read<Address>(from_tr, 0x04);
        if (!conn_vec) continue;
        for (int c = 0; c < conn_count; ++c) {
            Address const connection = conn_vec + c * 8u;
            int const to_sub = Read<int>(connection);
            if (static_cast<unsigned>(to_sub) >= static_cast<unsigned>(level.bound)) continue;
            Address const to_tr = level.track_vec + static_cast<unsigned>(to_sub) * 36u;
            int const pass = Read<int>(to_tr, 0x1C);
            if (static_cast<unsigned>(pass) >= 8u || pass_table[pass] != 1) continue;
            if (coarser && pass != 1) {
                int const parent_sub = Read<short>(to_tr, 0x18);
                if (static_cast<unsigned>(parent_sub) >= static_cast<unsigned>(coarser->entry_count)
                    || coarser->final_ids[parent_sub] != unique_id) continue;
            }
            int threat = 0;
            if (threat_avoidance > 0.00001) {
                threat = static_cast<int>(reinterpret_cast<QueryThreat>(0x00585F40)(
                    0x0087F7E8, house, lvl, from_sub, to_sub) * threat_avoidance);
            }
            double const extra = Read<unsigned char>(connection, 4) ? 0.001 : 0.0;
            float const score = static_cast<float>(kPassScore[pass] + top.score + double(threat) + extra);
            if (level.working_ids[to_sub] != unique_id || level.costs[to_sub] > score) {
                if (node_count >= 10000) break;
                Write(node_pool + node_count * sizeof(HierNode),
                      HierNode{static_cast<int>(top.node_idx), to_sub, score, next_depth});
                heap.Push(score, static_cast<std::uint32_t>(node_count));
                level.working_ids[to_sub] = unique_id;
                level.costs[to_sub] = score;
                ++node_count;
            }
        }
    }
    return -1;
}

}

extern "C" __declspec(dllexport) unsigned __cdecl MTFastHierPath(SyringeRegisters *r) {
    if (!r || r->origin != find_path_hier_hook || !Features().fast_hier_path || !r->ECX || !r->ESP) return 0;
    Address const from_ptr = Read<Address>(r->ESP, 4);
    Address const to_ptr = Read<Address>(r->ESP, 8);
    int const mzone = Read<int>(r->ESP, 12);
    Address const foot = Read<Address>(r->ESP, 16);
    if (!from_ptr || !to_ptr || static_cast<unsigned>(mzone) >= 12u) return 0;
    for (unsigned lvl = 0; lvl < 3; ++lvl) {
        if (Read<int>(r->ECX, 0x84u + lvl * 24u) != 0) return 0;
    }

    double threat_avoidance = 0.0;
    Address house = 0;
    if (foot) {
        threat_avoidance = reinterpret_cast<double (__thiscall *)(Address)>(0x004DC760)(foot);
        house = Read<Address>(foot, 0x21C);
    }
    bool const avoid_threats = threat_avoidance > 0.00001;
    Address const cell_subzones = Read<Address>(0x0087F858);
    Address const node_pool = Read<Address>(r->ECX, 0x64);
    int const unique_id = Read<int>(r->ECX, 0x28);
    if (!cell_subzones || !node_pool) return 0;
    using CellIndex = int (__thiscall *)(Address, Address);
    auto const cell_index = reinterpret_cast<CellIndex>(0x0056D3F0);
    int const from_idx = cell_index(0x0087F7E8, from_ptr);
    int const to_idx = cell_index(0x0087F7E8, to_ptr);
    if (from_idx < 0 || to_idx < 0) return 0;

    // Validate all three levels before changing the retail search state.
    HierLevel levels[3];
    for (unsigned lvl = 0; lvl < 3; ++lvl) {
        auto &level = levels[lvl];
        level.start = Read<std::int16_t>(cell_subzones, from_idx * 10u + lvl * 2u);
        level.end = Read<std::int16_t>(cell_subzones, to_idx * 10u + lvl * 2u);
        level.final_ids = Read<int *>(r->ECX, 0x40u + lvl * 4u);
        level.working_ids = Read<int *>(r->ECX, 0x4Cu + lvl * 4u);
        level.costs = Read<float *>(r->ECX, 0x58u + lvl * 4u);
        level.track_vec = Read<Address>(0x0087F878u + lvl * 24u);
        int const track_count = Read<int>(0x0087F884u + lvl * 24u);
        level.entry_count = Read<int>(0x0087F85Cu + lvl * 4u);
        level.bound = std::min(track_count, level.entry_count);
        if (!level.final_ids || !level.working_ids || !level.costs || !level.track_vec
            || level.start < 0 || level.start >= level.bound || level.end < 0 || level.end >= level.bound) return 0;
    }

    auto const epoch = g_MapTopologyEpoch.load(std::memory_order_relaxed);
    g_HierCache.Sync(epoch, Read<int>(0x00A8ED84));
    auto const *pass_table = reinterpret_cast<const int *>(0x0082A594u + static_cast<unsigned>(mzone) * 32u);
    auto finish = [r](bool ok) {
        r->EAX = ok ? 1u : 0u;
        return 0x0042C8F5u;
    };
    for (int lvl = 2; lvl >= 0; --lvl) {
        auto const &level = levels[lvl];
        int const s_sub = level.start, e_sub = level.end, bound = level.bound;
        auto *final_ids = level.final_ids;
        auto *out_path = reinterpret_cast<std::uint16_t *>(r->ECX + 0xBCu + lvl * 1000u);
        auto *out_count = reinterpret_cast<int *>(r->ECX + 0xC74u + lvl * 4u);
        final_ids[s_sub] = unique_id;
        final_ids[e_sub] = unique_id;
        if (s_sub == e_sub) {
            if (lvl == 0) {
                Write<int>(node_pool, 0, 0x0C);
                Write<int>(node_pool, s_sub, 0x04);
            }
            out_path[0] = static_cast<std::uint16_t>(s_sub);
            *out_count = 1;
            continue;
        }
        if (!avoid_threats) {
            if (auto const *hit = g_HierCache.Find(lvl, epoch, bound, s_sub, e_sub, mzone)) {
                if (!hit->ok) return finish(false);
                for (int k = 0; k < hit->count; ++k) {
                    int const sub = hit->path[k];
                    if (sub >= bound) return finish(false);
                    final_ids[sub] = unique_id;
                    out_path[k] = hit->path[k];
                }
                *out_count = hit->count;
                continue;
            }
        }

        int best_idx = SearchHierLevel(level, lvl < 2 ? &levels[lvl + 1] : nullptr, lvl,
                                       node_pool, unique_id, pass_table, house, threat_avoidance);
        if (best_idx < 0) {
            if (!avoid_threats) g_HierCache.Store(lvl, epoch, bound, s_sub, e_sub, mzone, false, nullptr, 0);
            return finish(false);
        }
        int const path_count = Read<int>(node_pool + best_idx * sizeof(HierNode), 12) + 1;
        if (path_count > 500) return finish(false);
        for (int k = path_count - 1; k >= 0; --k) {
            auto const node = Read<HierNode>(node_pool + best_idx * sizeof(HierNode));
            final_ids[node.subzone] = unique_id;
            out_path[k] = static_cast<std::uint16_t>(node.subzone);
            best_idx = node.parent;
        }
        *out_count = path_count;
        if (!avoid_threats) g_HierCache.Store(lvl, epoch, bound, s_sub, e_sub, mzone, true, out_path, path_count);
    }
    return finish(true);
}

namespace {

__forceinline bool ReadFacingIsRotating(Address f, int cur_frame) {
    return FacingIsRotatingAt(Read<int>(f, 8), Read<int>(f, 0x10), Read<std::int16_t>(f, 0x14), cur_frame);
}

__forceinline std::uint16_t ReadFacingRaw(Address f, int cur_frame) {
    return FacingCurrentRawAt(Read<std::uint16_t>(f, 0), Read<std::uint16_t>(f, 4), Read<int>(f, 8),
                              Read<int>(f, 0x10), Read<std::int16_t>(f, 0x14), cur_frame);
}

__forceinline int Dir8FromRaw(std::uint16_t raw) {
    return static_cast<int>((((static_cast<unsigned>(raw) >> 12) + 1u) >> 1) & 7u);
}

__forceinline bool InMap512(CellWord w) {
    return static_cast<unsigned>(w.x) < 512u && static_cast<unsigned>(w.y) < 512u;
}

// Return -1 when the retail CanEnterCell must decide.
__declspec(noinline) int TryFastAlliedUnitEnter(Address foot, Address occ_obj, Address self_vtbl,
                                               std::uint32_t self_allies, int self_dir8, int cur_frame,
                                               int land, std::uint16_t passable_land_mask) {
    if (occ_obj == foot || Read<Address>(occ_obj, 0x30) != 0 || Read<Address>(occ_obj) != self_vtbl
        || static_cast<unsigned>(land) >= 16u) return -1;
    int const owner = FootHouseId(occ_obj);
    if (static_cast<unsigned>(owner) >= 32u || ((self_allies >> owner) & 1u) == 0u) return -1;
    if (((passable_land_mask >> land) & 1u) == 0) return 7;

    if (!Read<Address>(occ_obj, 0x5A4) && !ReadFacingIsRotating(occ_obj + 0x388u, cur_frame)) {
        Address const loco = Read<Address>(occ_obj, 0x674);
        if (!loco) return -1;
        if (!Method<bool (__stdcall *)(Address)>(loco, 0x10)(loco)) return 6;
    }
    int const other_rev = Dir8FromRaw(static_cast<std::uint16_t>(
        ReadFacingRaw(occ_obj + 0x388u, cur_frame) + 0x7FFFu));
    return other_rev != self_dir8 && Read<unsigned char>(occ_obj, 0x6B6) != 0 ? 2 : -1;
}

__declspec(noinline) bool EvalMovingChainClear(Address ncell, Address self_vtbl, int cur_frame,
                                              const Address *map_array) {
    auto const chain_cell = [map_array](int x, int y) -> Address {
        if (static_cast<unsigned>(x) < 512u && static_cast<unsigned>(y) < 512u) {
            Address const cell = map_array[(y << 9) | x];
            if (cell) return cell;
        }
        return 0x00ABDC50u;
    };

    Address occ = Read<Address>(ncell, 0xE4);
    for (int depth = 0; depth < 10; ++depth) {
        if (!occ) return true;
        if (!(Read<unsigned char>(occ, 0x14) & 4u)) return false;
        int fdir;
        if (Read<double>(occ, 0x578) == 0.0) {
            fdir = Read<int>(occ, 0x5E0);
            if (fdir == -1) return true;
        } else {
            fdir = Dir8FromRaw(ReadFacingRaw(occ + 0x388u, cur_frame));
        }
        CellWord oc{};
        if (Read<Address>(occ) == self_vtbl) {
            oc = {static_cast<short>(Read<int>(occ, 0x9C) / 256),
                  static_cast<short>(Read<int>(occ, 0xA0) / 256)};
        } else {
            Method<void (__thiscall *)(Address, CellWord *)>(occ, 0x1B8)(occ, &oc);
        }
        Address const next_c = chain_cell(oc.x + AdjacentCellDx[fdir & 7], oc.y + AdjacentCellDy[fdir & 7]);
        bool next_br = false;
        if ((Read<std::uint32_t>(next_c, 0x140) & 0x100u) != 0) {
            next_br = Read<unsigned char>(occ, 0x8C) != 0;
            if (!next_br) {
                Address const occ_c = chain_cell(oc.x, oc.y);
                next_br = int(Read<signed char>(occ_c, 0x11B)) - int(Read<signed char>(next_c, 0x11B)) > 2;
            }
        }
        occ = Read<Address>(next_c, next_br ? 0xE8u : 0xE4u);
    }
    return false;
}

}

extern "C" __declspec(dllexport) unsigned __cdecl MTFastFindPathRegular(SyringeRegisters *r) {
    if (!r || r->origin != find_path_regular_hook || !Features().fast_regular_path || !r->ECX || !r->ESP) return 0;
    Address const astar = r->ECX;
    Address const from_ptr = Read<Address>(r->ESP, 4);
    Address const to_ptr = Read<Address>(r->ESP, 8);
    Address const foot = Read<Address>(r->ESP, 12);
    auto *const moves = Read<int *>(r->ESP, 16);
    int max_loops = Read<int>(r->ESP, 20);
    bool const with_hs = Read<unsigned char>(r->ESP, 24) != 0;
    if (!from_ptr || !to_ptr || !foot || !moves) return 0;

    auto const *map_array = Read<const Address *>(0x0087F924);
    int const stride = Read<int>(0x0089C2DC);
    Address const cell_subzones = Read<Address>(0x0087F858);
    int const cell_zone_count = Read<int>(0x0087F854);
    int const play_w = Read<int>(0x0087F8DC);
    int const play_h = Read<int>(0x0087F8E0);
    if (!map_array || Read<int>(0x0087F928) < 0x40000 || stride <= 0 || stride > 1024
        || !cell_subzones || cell_zone_count <= 0 || unsigned(cell_zone_count) > (UINTPTR_MAX - cell_subzones) / 10u
        || play_w <= 0 || play_w > 512 || play_h <= 0 || play_h > 512) return 0;

    auto const from_w = Read<CellWord>(from_ptr);
    auto const to_w = Read<CellWord>(to_ptr);
    if (!InMap512(from_w) || !InMap512(to_w)) return 0;
    auto const *from_slot = &map_array[(from_w.y << 9) + from_w.x];
    auto const *to_slot = &map_array[(to_w.y << 9) + to_w.x];
    Address const from_cell = *from_slot, to_cell = *to_slot;
    auto const no_path = [r] {
        r->EAX = 0;
        return 0x0042A43Bu;
    };
    if (!from_cell || !to_cell) return no_path();
    if (from_w.x >= stride || from_w.y >= stride || to_w.x >= stride || to_w.y >= stride) return 0;

    Address const self_vtbl = Read<Address>(foot);
    if (!self_vtbl) return 0;
    auto const query_rtti = Method<QueryInt>(foot, 0x2C);
    auto const query_type = Method<QueryType>(foot, 0x84);
    if (!query_rtti || !query_type) return 0;
    int const rtti = query_rtti(foot);
    Address const ttype = query_type(foot);
    if (!ttype || Read<unsigned char>(ttype, 0xC94) != 0) return 0;

    int const dest_height = int(Read<signed char>(to_cell, 0x11B))
        + ((rtti == 2 || !(Read<std::uint32_t>(to_cell, 0x140) & 0x100u)) ? 0 : 4);
    int const start_height = int(Read<signed char>(from_cell, 0x11B));
    int cur_height = start_height + ((rtti == 2 || !Read<unsigned char>(foot, 0x8C)) ? 0 : 4);
    Write<int>(astar, dest_height, 0x34);
    Write<int>(astar, cur_height, 0x30);
    Write<int>(astar, Read<int>(ttype, 0x67C), 0x2C);
    Write<int>(astar, 0, 0x6C);
    Write<CellWord>(astar, from_w, 0x70);
    if (from_w.x == to_w.x && from_w.y == to_w.y && cur_height == dest_height) return no_path();

    auto *const reg_vis = Read<int *>(astar, 0x18);
    auto *const br_vis = Read<int *>(astar, 0x1C);
    auto *const br_cost = Read<float *>(astar, 0x20);
    auto *const reg_cost = Read<float *>(astar, 0x24);
    int const unique_id = Read<int>(astar, 0x28);
    auto const *fine_final_ids = Read<const int *>(astar, 0x40);
    int const fine_count = with_hs ? Read<int>(0x0087F85C) : 0;
    int const avoidance = Read<int>(astar, 0x3C);
    float const move_mul = Read<float>(astar, 0x04);
    bool const use_loco = Read<unsigned char>(astar, 0x08) != 0;
    if (!reg_vis || !br_vis || !br_cost || !reg_cost || (with_hs && (!fine_final_ids || fine_count <= 0))) return 0;
    int const grid_cells = stride * stride;
    if (grid_cells <= 0 || grid_cells > 1048576) return 0;

    using CanEnterCellFn = int (__thiscall *)(Address, Address, int, int, Address, bool);
    using GetMoveCostFn = double (__thiscall *)(Address, Address, Address, bool, int, Address);
    auto const can_enter_fn = Method<CanEnterCellFn>(foot, 0x1AC);
    auto const get_cost_fn = reinterpret_cast<GetMoveCostFn>(0x00429830);
    if (!can_enter_fn) return 0;

    AvoidanceGuard guard(astar, foot, avoidance);
    if (!g_RegularScratch.Reset(grid_cells)) return 0;
    static thread_local RetailFastSqrtLut g_RegularSqrtLut;
    auto const *sqrt_table = reinterpret_cast<const std::uint32_t *>(0x008650BCu);
    int const dx0 = from_w.x - to_w.x, dy0 = from_w.y - to_w.y;
    if (g_RegularScratch.AllocNode(reinterpret_cast<Address>(from_slot), -1, cur_height, 1, 0.0f,
                                   g_RegularSqrtLut.Lookup(dx0 * dx0 + dy0 * dy0, sqrt_table), 0) < 0) return 0;
    int const start_idx = from_w.x + stride * from_w.y;
    if (cur_height > start_height) {
        br_vis[start_idx] = unique_id;
        br_cost[start_idx] = 0.0f;
    } else {
        reg_vis[start_idx] = unique_id;
        reg_cost[start_idx] = 0.0f;
    }

    Address const unit_type = rtti == 1 ? Read<Address>(foot, 0x6C4) : 0;
    bool const is_passive = unit_type && Read<unsigned char>(unit_type, 0xE0C) != 0;
    if (max_loops < 0) max_loops = 0xFFF7;
    auto const facing_offsets = Read<std::array<int, 8>>(0x0089A304);
    int const zone_stride = play_w + play_h + 1;
    auto const *tubes = Read<const Address *>(0x008B413C);
    auto const *hier_path0 = reinterpret_cast<const std::uint16_t *>(astar + 0xBCu);
    static constexpr int offsets[8] = {-512, -511, 1, 513, 512, 511, -1, -513};
    static constexpr float facing_costs[8] = {0.001f, 0.005f, 0.002f, 0.006f, 0.003f, 0.007f, 0.004f, 0.008f};

    bool fast_unit_enter = rtti == 1 && unit_type && !use_loco
        && reinterpret_cast<Address>(can_enter_fn) == 0x0073F0A0u
        && Read<int>(unit_type, 0xDFC) == -1 && Read<int>(0x00A8E7ACu) == 0;
    std::uint16_t passable_land_mask = 0;
    LocalRadarBounds radar_bounds{};
    if (fast_unit_enter) {
        int const speed = Read<int>(unit_type, 0x67C);
        if (static_cast<unsigned>(speed) < 9u) {
            for (int land = 0; land < 16; ++land) {
                if (Read<float>(0x0089EA40u + static_cast<unsigned>(land * 9 + speed) * 4u) != 0.0f)
                    passable_land_mask |= static_cast<std::uint16_t>(1u << land);
            }
            radar_bounds = MakeLocalRadarBounds(play_w, Read<int>(0x0087F7E8u, 0xFC), Read<int>(0x0087F7E8u, 0x100),
                                                Read<int>(0x0087F7E8u, 0x104), Read<int>(0x0087F7E8u, 0x108));
        } else {
            fast_unit_enter = false;
        }
    }

    int const cur_frame = Read<int>(0x00A8ED84u);
    Address const self_house = Read<Address>(foot, 0x21C);
    int const self_house_id = self_house ? Read<int>(self_house, 0x30) : -1;
    std::uint32_t const self_allies = (self_house && static_cast<unsigned>(self_house_id) < 32u)
        ? (Read<std::uint32_t>(self_house, 0x5788) | (1u << self_house_id)) : 0u;
    int const self_mission = Read<int>(foot, 0xAC);
    bool const self_simple_occ = fast_unit_enter && self_allies != 0u && self_mission != 7 && self_mission != 11
        && Read<Address>(foot, 0x69C) == 0 && Read<unsigned char>(unit_type, 0xE18) == 0
        && Method<Address>(foot, 0x3C) == 0x006F9DC0u;
    int const self_dir8 = self_simple_occ ? Dir8FromRaw(ReadFacingRaw(foot + 0x388u, cur_frame)) : -1;

    int tries = 0;
    int working_idx = 0;
    while (working_idx >= 0 && tries < max_loops) {
        auto const &working = g_RegularScratch.Node(working_idx);
        if (working.cell_slot == reinterpret_cast<Address>(to_slot) && working.cell_height == dest_height) break;
        auto const *working_from = reinterpret_cast<const Address *>(working.cell_slot);
        Address const cur_cell = working_from[0];
        if (!cur_cell) return no_path();
        auto const cur_w = Read<CellWord>(cur_cell, 0x24);
        int const from_idx = cur_w.x + stride * cur_w.y;
        int const from_height = int(Read<signed char>(cur_cell, 0x11B));
        bool const from_under_bridge = (Read<std::uint32_t>(cur_cell, 0x140) & 0x100u) != 0;
        short const from_tube = Read<short>(cur_cell, 0x116);
        int const face_limit = (from_tube >= 0 && tubes) ? 9 : 8;
        int temp_idx = -1;
        float temp_score = 0.0f;
        for (int face = 0; face < face_limit; ++face) {
            const Address *neighbor_slot;
            if (face < 8) {
                if (static_cast<unsigned>(cur_w.x + AdjacentCellDx[face]) >= 512u
                    || static_cast<unsigned>(cur_w.y + AdjacentCellDy[face]) >= 512u) continue;
                neighbor_slot = working_from + offsets[face];
            } else {
                Address const tube_obj = tubes[from_tube];
                if (!tube_obj) continue;
                auto const exit_w = Read<CellWord>(tube_obj, 0x28);
                if (!InMap512(exit_w)) continue;
                neighbor_slot = &map_array[(exit_w.y << 9) + exit_w.x];
            }
            Address const ncell = *neighbor_slot;
            if (!ncell) continue;
            auto const nw = Read<CellWord>(ncell, 0x24);
            if (!InMap512(nw)) continue;
            int const node_idx = face < 8 ? from_idx + facing_offsets[face] : nw.x + stride * nw.y;
            if (static_cast<unsigned>(node_idx) >= static_cast<unsigned>(grid_cells)) continue;
            std::uint32_t const nflags = Read<std::uint32_t>(ncell, 0x140);
            int const nheight = int(Read<signed char>(ncell, 0x11B));
            bool const base_level = !(nflags & 0x100u) || std::abs(cur_height - nheight) <= 1;
            bool const is_dest_slot = neighbor_slot == to_slot;
            int *const vis_arr = base_level ? reg_vis : br_vis;
            // Only the destination can end the search on a repeat visit.
            if (!is_dest_slot && vis_arr[node_idx] == unique_id) continue;

            int const zone_idx = std::clamp(nw.y * zone_stride + nw.x, 0, cell_zone_count - 1);
            int const subzone_id = int(Read<std::int16_t>(cell_subzones, static_cast<unsigned>(zone_idx) * 10u));
            if (with_hs && base_level
                && (subzone_id < 0 || subzone_id >= fine_count || fine_final_ids[subzone_id] != unique_id)
                && Read<unsigned char>(ncell, 0x122) == 0) continue;
            float *const cost_arr = base_level ? reg_cost : br_cost;
            if (vis_arr[node_idx] == unique_id && working.move_cost + 1.009 > double(cost_arr[node_idx])) continue;

            bool const flat_ground = !from_under_bridge && !(nflags & 0x100u) && from_tube < 0
                && Read<short>(ncell, 0x116) < 0 && cur_height == from_height && cur_height == nheight
                && !is_dest_slot && face < 8;
            if (flat_ground && g_RegularScratch.IsFlatBlocked(node_idx, cur_height)) continue;
            int move = -1;
            if (fast_unit_enter && flat_ground && cur_height != -1 && Read<unsigned char>(ncell, 0x11C) == 0
                && Read<int>(ncell, 0x44) == -1 && InLocalRadarFlat(radar_bounds, nw.x, nw.y, nheight)) {
                int const land = Read<int>(ncell, 0xEC);
                Address const occ_obj = Read<Address>(ncell, 0xE4);
                if (occ_obj == 0) {
                    if (static_cast<unsigned>(land) < 16u) {
                        if (((passable_land_mask >> land) & 1u) == 0) {
                            move = 7;
                        } else {
                            unsigned char const occ = Read<unsigned char>(ncell, 0x124) & 0x3Fu;
                            if (occ == 0) move = 0;
                            else if (occ & 0x20u) move = 2;
                        }
                    }
                } else if (self_simple_occ) {
                    move = TryFastAlliedUnitEnter(foot, occ_obj, self_vtbl, self_allies, self_dir8, cur_frame,
                                                  land, passable_land_mask);
                }
            }
            if (move < 0) move = can_enter_fn(foot, ncell, face, cur_height, cur_cell, use_loco);
            if (move >= 7) {
                if (flat_ground) g_RegularScratch.MarkFlatBlocked(node_idx, cur_height);
                else if (is_dest_slot && !is_passive && std::abs(cur_height - dest_height) <= 1) goto breakout;
                continue;
            }
            if (vis_arr[node_idx] == unique_id) continue;

            float step_cost;
            if (face == 8) {
                step_cost = float(std::max(std::abs(cur_w.x - nw.x), std::abs(cur_w.y - nw.y)));
            } else if (base_level && static_cast<unsigned>(move) < 8u) {
                static constexpr float move_costs[8] = {1.0f, 1000.0f, 1.0f, 1.0f, 60.0f, 20.0f, 8.0f, 10000.0f};
                float raw_cost = move_costs[move];
                if (move == 2) {
                    if (avoidance == 2) {
                        raw_cost = 1000.0f;
                    } else if (avoidance != 0 || !EvalMovingChainClear(ncell, self_vtbl, cur_frame, map_array)) {
                        raw_cost = 4.0f;
                    }
                }
                if ((nflags & 0x40000u) != 0) raw_cost *= 4.0f;
                step_cost = raw_cost * move_mul + facing_costs[face];
            } else {
                step_cost = float(get_cost_fn(astar, working.cell_slot, reinterpret_cast<Address>(neighbor_slot),
                                              !base_level, move, foot)) * move_mul + facing_costs[face];
            }
            int new_height = nheight;
            if ((nflags & 0x100u) && ((from_under_bridge && working.cell_height == from_height + 4)
                || (!from_under_bridge && std::abs((nheight - working.cell_height) + 3) <= 1))) new_height += 4;

            float const new_move_cost = working.move_cost + step_cost;
            int const dx = nw.x - to_w.x, dy = nw.y - to_w.y;
            float const new_score = new_move_cost + g_RegularSqrtLut.Lookup(dx * dx + dy * dy, sqrt_table);
            int const new_idx = g_RegularScratch.AllocNode(reinterpret_cast<Address>(neighbor_slot), working_idx,
                new_height, working.path_len + 1, new_move_cost, new_score, static_cast<std::uint8_t>(face));
            if (new_idx < 0) return no_path();

            // Hold the lowest scoring neighbor for the next heap replacement.
            if (temp_idx < 0 || new_score < temp_score) {
                if (temp_idx >= 0) g_RegularScratch.Heap().Push(temp_score, static_cast<std::uint32_t>(temp_idx));
                temp_idx = new_idx;
                temp_score = new_score;
            } else {
                g_RegularScratch.Heap().Push(new_score, static_cast<std::uint32_t>(new_idx));
            }
            vis_arr[node_idx] = unique_id;
            cost_arr[node_idx] = new_move_cost;
            int const hidx = Read<int>(astar, 0x6C);
            if (hidx >= 0 && hidx < 499 && subzone_id == int(hier_path0[hidx + 1])) {
                Write<int>(astar, hidx + 1, 0x6C);
                Write<CellWord>(astar, nw, 0x70);
            }
        }
        working_idx = g_RegularScratch.Heap().ReplaceOrPop(temp_idx, temp_score);
        if (working_idx >= 0) {
            cur_height = g_RegularScratch.Node(working_idx).cell_height;
            Write<int>(astar, cur_height, 0x30);
        }
        ++tries;
    }

breakout:
    if (tries == 10000 || working_idx < 0 || tries == max_loops
        || g_RegularScratch.Node(working_idx).path_len < 2) return no_path();

    auto const &fin = g_RegularScratch.Node(working_idx);
    int const plen = fin.path_len;
    int cost_i = static_cast<int>(fin.score);
    if (cost_i == 0) cost_i = 1;
    constexpr Address path = 0x0089A2D8u;
    constexpr Address heights = 0x0089A324u;
    Write<int>(path, cost_i, 4);
    Write<int>(path, plen, 8);
    Write<Address>(path, reinterpret_cast<Address>(moves), 12);
    Write<Address>(path, 0, 16);
    Write<Address>(path, heights, 20);
    Write<CellWord>(path, CellWord{0, 0}, 24);

    auto *cell_heights = reinterpret_cast<std::uint32_t *>(heights);
    int cur_i = working_idx;
    for (int i = plen - 2; i >= 0; --i) {
        auto const &cn = g_RegularScratch.Node(cur_i);
        int const p_i = cn.parent;
        if (p_i >= 0) {
            if (i < 2000) cell_heights[i] = static_cast<std::uint32_t>(g_RegularScratch.Node(p_i).cell_height);
            moves[i] = static_cast<int>(cn.step_face);
        }
        cur_i = p_i;
        if (cur_i < 0) break;
    }
    moves[plen - 1] = -1;
    Write<CellWord>(path, from_w, 0);
    using PathPass = void (__thiscall *)(Address, Address, Address);
    reinterpret_cast<PathPass>(0x0042B210)(astar, path, foot);
    reinterpret_cast<PathPass>(0x0042B7F0)(astar, path, foot);
    r->EAX = path;
    return 0x0042A43Bu;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTBasicPathReuse(SyringeRegisters *r) {
    if (!r || r->origin != basic_path_reuse_hook || !Features().long_route_cache || !r->EBP || !r->ESP) return 0;
    Address const foot = r->EBP;
    int const path_offset = static_cast<int>(r->EBX);
    int const avoidance = Read<int>(r->ESP, 0x1FB8);
    auto const dest = Read<CellWord>(r->ESP, 0x1FC0);
    int mzone, speed;
    if (!g_RouteCache.HasUnit(foot)) return 0;
    if (!EligibleLongRoute(foot, path_offset, avoidance, dest.x, dest.y, mzone, speed)) {
        g_RouteCache.Invalidate(foot);
        return 0;
    }

    struct Coord;
    using DestinationCoord = Coord *(__thiscall *)(Address, int *, Address);
    int coord[3]{};
    Method<DestinationCoord>(foot, 0x4C)(foot, coord, 0);
    short const sx = static_cast<short>(coord[0] / 256);
    short const sy = static_cast<short>(coord[1] / 256);
    auto validate_step = [foot](int step_k, short x, short y, int dir) {
        Address const cptr = LongRouteCell(x, y);
        if (!cptr) return false;
        using CanEnterCell = int (__thiscall *)(Address, Address, int, int, Address, bool);
        int const mv = Method<CanEnterCell>(foot, 0x1AC)(foot, cptr, dir, -1, 0, true);
        return step_k == 0 ? (mv == 0) : (mv == 0 || mv == 2 || mv == 6);
    };

    // The 24 direction slots precede FootClass::PathDelayTimer at 0x640.
    auto *out_path24 = reinterpret_cast<int *>(foot + 0x5E0u);
    int const seg_len = g_RouteCache.TryTakeSegment(
        foot, Read<int>(foot, 0x10), g_MapTopologyEpoch.load(std::memory_order_relaxed), Read<int>(0x00A8ED84),
        Read<Address>(foot, 0x5A4), Read<Address>(foot, 0x21C), dest.x, dest.y, mzone, speed,
        sx, sy, out_path24, validate_step);
    if (seg_len <= 0) return 0;

    struct RetailPathStruct {
        CellWord Start;
        int Cost, Length;
        int *Moves;
        unsigned reserved[4];
    };
    static_assert(offsetof(RetailPathStruct, Length) == 8 && sizeof(RetailPathStruct) == 0x20);
    static thread_local RetailPathStruct path{};
    path = {{sx, sy}, 1, seg_len, out_path24, {}};
    Address const sentinel = reinterpret_cast<Address>(&path);
    Write<Address>(r->ESP, sentinel, 0x14);
    r->EDI = sentinel;
    return 0x004D3EA5u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTBasicPathStore(SyringeRegisters *r) {
    if (!r || r->origin != basic_path_store_hook || !Features().long_route_cache || !r->EBP || !r->ESP) return 0;
    int const path1_len = Read<int>(r->ESP, 0x54);
    Address const foot = r->EBP;
    if (path1_len <= 24) {
        if (g_RouteCache.HasUnit(foot)) g_RouteCache.Invalidate(foot);
        return 0;
    }
    int const path_offset = static_cast<int>(r->EBX);
    int const avoidance = Read<int>(r->ESP, 0x1FB8);
    auto const dest = Read<CellWord>(r->ESP, 0x1FC0);
    int mzone, speed;
    if (!EligibleLongRoute(foot, path_offset, avoidance, dest.x, dest.y, mzone, speed)) return 0;
    auto const path1_start = Read<CellWord>(r->ESP, 0x4C);
    auto const *workpath = reinterpret_cast<const int *>(r->ESP + 0x6Cu);
    g_RouteCache.Store(foot, Read<int>(foot, 0x10), g_MapTopologyEpoch.load(std::memory_order_relaxed),
                       Read<int>(0x00A8ED84), Read<Address>(foot, 0x5A4), Read<Address>(foot, 0x21C),
                       dest.x, dest.y, mzone, speed, path1_start.x, path1_start.y, workpath, path1_len);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTAdjustThreatSafe(SyringeRegisters *r) {
    if (!r || r->origin != adjust_threat_hook || !Features().threat_bounds_fix || !r->EBP) return 0;
    auto *regions = reinterpret_cast<int *>(r->EBP + 0x57E4u);
    SafeAdjustThreatRegions(regions, 16900, static_cast<int>(r->EBX), static_cast<int>(r->ESI), r->EDI != 0);
    return 0x004FA343u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTFindPathStart(SyringeRegisters *r) {
    if (r && r->origin == find_path_start_hook && Features().smooth_path_budget) {
        Address const foot = r->ESP ? Read<Address>(r->ESP, 0x0C) : 0;
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        g_PathBudget.BeginPath(Read<int>(0x00A8ED84), t.QuadPart, FootHouseId(foot));
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTFindPathEnd1(SyringeRegisters *r) {
    if (r && r->origin == find_path_end1_hook && Features().smooth_path_budget) {
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        g_PathBudget.EndPath(t.QuadPart);
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTFindPathEnd2(SyringeRegisters *r) {
    if (r && r->origin == find_path_end2_hook && Features().smooth_path_budget) {
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        g_PathBudget.EndPath(t.QuadPart);
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTWalkPathDelay1(SyringeRegisters *r) {
    if (r && r->origin == walk_path_delay1_hook && Features().smooth_path_budget) TryDeferPathDelay(r->ECX, true);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTWalkPathDelay2(SyringeRegisters *r) {
    if (r && r->origin == walk_path_delay2_hook && Features().smooth_path_budget) TryDeferPathDelay(r->ECX, false);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTDrivePathDelay1(SyringeRegisters *r) {
    if (r && r->origin == drive_path_delay1_hook && Features().smooth_path_budget) TryDeferPathDelay(r->EAX, true);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTDrivePathDelay2(SyringeRegisters *r) {
    if (r && r->origin == drive_path_delay2_hook && Features().smooth_path_budget) TryDeferPathDelay(r->ECX, false);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTTeamAIUnstuck(SyringeRegisters *r) {
    if (!r || r->origin != team_ai_unstuck_hook || !r->ECX || !Features().ai_unstuck_fix || !SkirmishAIGame())
        return 0;
    Address const team = r->ECX;
    if (Read<unsigned char>(team, 0x83) != 0 || Read<unsigned char>(team, 0x82) != 0) return 0;
    Address const member_head = Read<Address>(team, 0x54);
    if (!member_head) return 0;
    Address const house = Read<Address>(team, 0x2C);
    if (IsHumanHouse(house)) return 0;
    int const uid = Read<int>(team, 0x10);
    int const frame = Read<int>(0x00A8ED84);
    if (!g_AIUnstuck.ShouldCheck(team, uid, frame)) return 0;

    Address const script = Read<Address>(team, 0x28);
    int tm_pair[2] = {-1, 0};
    if (script) reinterpret_cast<void (__thiscall *)(Address, int *)>(0x00691500)(script, tm_pair);
    int const mission = tm_pair[0];
    Address const rules = Read<Address>(0x008871E0);
    int const stray = std::max(256, rules ? Read<int>(rules,
        (mission == 0x35 || mission == 0x36) ? 0x1720u : 0x171Cu) : 512);

    constexpr int max_members = 128;
    Address members[max_members];
    int playing = 0;
    std::int64_t sum_x = 0, sum_y = 0;
    Address unit = member_head;
    for (int step = 0; unit && step < max_members; ++step, unit = Read<Address>(unit, 0x5D8)) {
        if (!Read<unsigned char>(unit, 0x90) || Read<int>(unit, 0x6C) <= 0 || Read<unsigned char>(unit, 0x81))
            continue;
        sum_x += Read<int>(unit, 0x9C);
        sum_y += Read<int>(unit, 0xA0);
        members[playing++] = unit;
    }
    if (!playing) return 0;

    TeamSnapshot snap{};
    snap.team = team;
    snap.uid = uid;
    snap.frame = frame;
    snap.creation_frame = Read<int>(team, 0x50);
    snap.mission = mission;
    Address const assigned = Read<Address>(team, 0x40);
    Address const target = assigned ? assigned : Read<Address>(team, 0x3C);
    snap.target = target;
    snap.cx = static_cast<int>(sum_x / playing);
    snap.cy = static_cast<int>(sum_y / playing);
    snap.playing_members = playing;
    snap.is_moving = Read<unsigned char>(team, 0x7F) != 0;
    snap.is_full_strength = Read<unsigned char>(team, 0x79) != 0;
    snap.is_forced_active = Read<unsigned char>(team, 0x77) != 0;
    snap.is_reforming = Read<unsigned char>(team, 0x7B) != 0;
    snap.is_lagging = Read<unsigned char>(team, 0x7C) != 0;
    snap.has_tag = Read<Address>(team, 0x70) != 0;
    snap.is_autocreate_or_skirmish = true;
    snap.is_move_mission = IsAIUnstuckMoveMission(mission);
    snap.is_attack_mission = IsAIUnstuckAttackMission(mission);

    Address farthest_straggler = 0;
    bool const regrouping = snap.is_reforming || snap.is_lagging;
    if (snap.is_moving && playing >= 2 && (regrouping || snap.is_move_mission)) {
        Address anchor = target;
        if (regrouping) {
            anchor = Read<Address>(team, 0x34);
            if (!anchor) anchor = Read<Address>(team, 0x38);
        }
        if (anchor) {
            auto const dist_fn = reinterpret_cast<int (__thiscall *)(Address, Address)>(0x005F6360);
            std::int64_t const arrival_range = std::int64_t(stray) * 2;
            std::int64_t farthest_dist = regrouping ? stray : arrival_range;
            int at_target = 0;
            for (int i = 0; i < playing; ++i) {
                Address const u = members[i];
                int const dist = dist_fn(u, anchor);
                if (snap.is_move_mission && dist <= arrival_range) ++at_target;
                if (dist > farthest_dist) {
                    farthest_dist = dist;
                    farthest_straggler = u;
                }
            }
            snap.at_target_members = at_target;
            snap.has_straggler = farthest_straggler != 0 && (regrouping || (at_target >= 1 && at_target * 2 >= playing));
        }
    }

    if (snap.is_moving && !snap.is_reforming && snap.is_attack_mission && target) {
        int target_coord[3]{};
        Method<int *(__thiscall *)(Address, int *)>(target, 0x48)(target, target_coord);
        int ground_count = 0;
        bool any_in_range = false;
        bool any_same_zone = false;
        for (int i = 0; i < playing; ++i) {
            Address const u = members[i];
            if (Method<QueryInt>(u, 0x2C)(u) == 2) continue;
            ++ground_count;
            if (Method<bool (__thiscall *)(Address, Address)>(u, 0x3AC)(u, target)) {
                any_in_range = true;
                any_same_zone = true;
                break;
            } else if (Method<bool (__thiscall *)(Address, int *)>(u, 0x2CC)(u, target_coord)) {
                any_same_zone = true;
            }
        }
        snap.zero_in_range = (ground_count > 0 && !any_in_range);
        snap.all_ground_unreachable = (ground_count > 0 && !any_same_zone);
    }

    auto const action = g_AIUnstuck.Evaluate(snap);
    switch (action) {
    case TeamUnstuckAction::ForceActive:
        Write<unsigned char>(team, 1, 0x77);
        Write<unsigned char>(team, 0, 0x7A);
        break;
    case TeamUnstuckAction::DropStragglerAndResume:
        if (farthest_straggler) {
            using RemoveMember = void (__thiscall *)(Address, Address, int, bool);
            reinterpret_cast<RemoveMember>(0x006EA870)(team, farthest_straggler, -1, false);
            Write<unsigned char>(farthest_straggler, 0, 0x688);
            ScatterAIFoot(farthest_straggler);
            int const rtti = Method<QueryInt>(farthest_straggler, 0x2C)(farthest_straggler);
            if (IsCombatAIUnit(farthest_straggler, rtti)) {
                Method<void (__thiscall *)(Address, int, bool)>(farthest_straggler, 0x1E8)(farthest_straggler, 15, false);
            }
        }
        Write<unsigned char>(team, 0, 0x7B);
        Write<unsigned char>(team, 0, 0x7C);
        break;
    case TeamUnstuckAction::UnjamChokepoint:
        Write<unsigned char>(team, 0, 0x7B);
        Write<unsigned char>(team, 0, 0x7C);
        for (int i = 0, scattered = 0; i < playing && scattered < 3; ++i) {
            Address const u = members[i];
            Write<unsigned char>(u, 0, 0x688);
            Write<int>(u, 3, 0x64C);
            ScatterAIFoot(u);
            ++scattered;
            if (target && !Read<Address>(u, 0x5A4)) {
                Method<void (__thiscall *)(Address, Address, bool)>(u, 0x480)(u, target, true);
            }
        }
        break;
    case TeamUnstuckAction::ClearUnreachableTarget:
        Write<Address>(team, 0, 0x40);
        Write<unsigned char>(team, 1, 0x81);
        for (int i = 0, scattered = 0; i < playing; ++i) {
            Address const u = members[i];
            Write<unsigned char>(u, 0, 0x688);
            if (scattered < 2) {
                ScatterAIFoot(u);
                ++scattered;
            }
        }
        break;
    case TeamUnstuckAction::None:
        break;
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTDriveAIUnstuck(SyringeRegisters *r) {
    if (!r || r->origin != drive_ai_unstuck_hook || !r->EBP || !Features().ai_unstuck_fix || !SkirmishAIGame())
        return 0;
    Address const linked = Read<Address>(r->EBP, 0x0C);
    if (!linked) return 0;
    Address const house = Read<Address>(linked, 0x21C);
    if (IsHumanHouse(house) && Read<int>(linked, 0xAC) != 15 && Read<int>(linked, 0xB0) != 15) return 0;

    Write<int>(linked, 3, 0x64C);
    Method<void (__thiscall *)(Address, Address)>(linked, 0x3C8)(linked, 0);
    if (Read<int>(linked, 0xB0) != -1) {
        reinterpret_cast<bool (__thiscall *)(Address)>(0x004D8F80)(linked);
    }
    if (Read<Address>(linked, 0x5D4) == 0) ScatterAIFoot(linked);
    return 0x004B2EC8u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTFootOverrideMission(SyringeRegisters *r) {
    if (!r || r->origin != foot_override_mission_hook || !r->ECX || !r->ESP
        || !Features().hunt_retention_fix || !OfflineAIGame()) return 0;
    Address const foot = r->ECX;
    bool const is_human = IsHumanHouse(Read<Address>(foot, 0x21C));

    int const mission = Read<int>(r->ESP, 8);
    int const cur_mission = Read<int>(foot, 0xAC);
    int const sus_mission = Read<int>(foot, 0xB0);
    int const queued_mission = Read<int>(foot, 0xB4);
    if (!ShouldPreserveSuspendedRetaliation(mission, cur_mission, sus_mission, queued_mission, is_human)) return 0;

    Address const tarcom = Read<Address>(r->ESP, 12);
    Address const navcom = Read<Address>(r->ESP, 16);
    Address const saved_tar = Read<Address>(foot, 0x2B8);
    Address const saved_nav = Read<Address>(foot, 0x5A8);
    reinterpret_cast<void (__thiscall *)(Address, int, Address, Address)>(0x007013A0)(foot, mission, tarcom, navcom);

    // Repeated retaliation keeps the original suspended mission, target and destination.
    Write<int>(foot, sus_mission, 0xB0);
    Write<Address>(foot, saved_tar, 0x2B8);
    Write<Address>(foot, saved_nav, 0x5A8);
    Method<void (__thiscall *)(Address, Address, bool)>(foot, 0x480)(foot, navcom, true);
    return 0x004D8F74u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTFootDockedRepair(SyringeRegisters *r) {
    if (!r || r->origin != foot_docked_repair_hook || !r->ECX
        || !Features().hunt_retention_fix || !OfflineAIGame()) return 0;
    Address const foot = r->ECX;
    if (Read<Address>(foot, 0x5D4) != 0 || Read<Address>(foot, 0x34) != 0) return 0;
    // Hunt continues when arrival clears NavCom after the target dies.
    if (ShouldKeepHuntOnArrival(Read<int>(foot, 0xAC), Read<int>(foot, 0xB4))) {
        r->EAX = 0;
        return 0x004DBA22u;
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTUnitEnterIdle(SyringeRegisters *r) {
    if (!r || r->origin != unit_enter_idle_hook || !r->ESI
        || !Features().hunt_retention_fix || !OfflineAIGame()) return 0;
    Address const unit = r->ESI;
    if (Read<Address>(unit, 0x5D4) != 0 || Read<Address>(unit, 0x34) != 0) return 0;
    bool const is_human = IsHumanHouse(Read<Address>(unit, 0x21C));
    auto const act = EvaluateUnitEnterIdle(Read<int>(unit, 0xAC), Read<int>(unit, 0xB0),
                                          Read<int>(unit, 0xB4), is_human);
    // Skip the automatic Guard order when Hunt continues or a suspended mission resumes.
    if (act == UnitIdleAction::KeepHunt) return 0x00738D21u;
    if (act == UnitIdleAction::RestoreSuspended) {
        reinterpret_cast<bool (__thiscall *)(Address)>(0x004D8F80)(unit);
        return 0x00738D21u;
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTBasicPathKeepHunt(SyringeRegisters *r) {
    if (!r || r->origin != basic_path_keep_hunt_hook || !r->EBP
        || !Features().ai_unstuck_fix || !SkirmishAIGame()) return 0;
    Address const foot = r->EBP;
    // Hunt continues after Basic_Path fails if no other mission is queued.
    if (ShouldKeepHuntOnArrival(Read<int>(foot, 0xAC), Read<int>(foot, 0xB4))) return 0x004D41E5u;
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTTechnoGuardKeepHunt(SyringeRegisters *r) {
    if (!r || r->origin != techno_guard_keep_hunt_hook || !r->ESI
        || !Features().hunt_retention_fix || !OfflineAIGame()) return 0;
    Address const unit = r->ESI;
    int const rtti = Method<QueryInt>(unit, 0x2C)(unit);
    if (rtti != 1 && rtti != 15) return 0;
    bool const blocked = Read<Address>(unit, 0x5D4) != 0 || Read<Address>(unit, 0x34) != 0
        || Read<Address>(unit, 0x2C0) != 0 || Read<Address>(unit, 0x2CC) != 0
        || Read<Address>(unit, 0x2DC) != 0
        || Read<unsigned char>(unit, 0x81) != 0 || Read<unsigned char>(unit, 0x82) != 0;
    if (!ShouldKeepHuntOnTechnoGuard(Read<int>(unit, 0xAC), Read<int>(unit, 0xB0),
                                     Read<int>(unit, 0xB4), blocked)) return 0;

    Write<Address>(unit, 0, 0x218);
    if (Read<int>(unit, 0xB0) == 15) Write<int>(unit, -1, 0xB0);
    Method<void (__thiscall *)(Address, int)>(unit, 0x1F0)(unit, 15);
    return 0x0070F881u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTGroundSpiralSkip(SyringeRegisters *r) {
    if (!r || r->origin != ground_spiral_hook || !Features().ground_spiral_fast || !r->ESI || !r->ESP) return 0;
    int const crange = Read<int>(r->ESP, 0x38);
    if (crange < 2 || crange > INT32_MAX - 32768 - 6 || g_GroundBusy) return 0;
    Address const attacker = r->ESI;
    if (!RetailTechnoTable(attacker)) return 0;
    GroundScanGuard guard;
    Address const tclass = Method<QueryType>(attacker, 0x84)(attacker);
    if (!tclass || Read<unsigned char>(tclass, 0x6B0) != 0) return 0;

    Address const house = Read<Address>(attacker, 0x21C);
    if (!house) return 0;
    bool const human = reinterpret_cast<HumanPlayer>(0x0050B730)(house);
    if (!human && Read<Address>(r->ESP, 0x20) == 0) {
        Address const rules = Read<Address>(0x008871E0);
        int const diff = Read<int>(house, 0x184);
        if (!rules || static_cast<unsigned>(diff) >= 3u
            || Read<unsigned char>(rules, 0x1581u + static_cast<unsigned>(diff) * 0x50u) != 0) return 0;
    }

    EnsureMultiCoreAffinity(g_AutoMultiCore.load(std::memory_order_relaxed), true);
    int const frame = Read<int>(0x00A8ED84);
    int const count = GroundScan::Count();
    int const workers = MTRuntime::Is_Combat_Enabled() ? MTRuntime::Worker_Count() : 1;
    Address const vec = EnsureGroundFrameCache(frame, count, workers);
    if (!vec) return 0;
    int zero_coord[3]{};
    GroundScan scan(*r, tclass, reinterpret_cast<Address>(zero_coord));
    return ScanGroundFrame(*r, scan, vec, frame, count, crange + 6);
}

extern "C" __declspec(dllexport) unsigned __cdecl MTGroundScan(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != ground_hook || !features.targeting || !r->ESI || !r->ESP) return 0;
    EnsureMultiCoreAffinity(g_AutoMultiCore.load(std::memory_order_relaxed), true);
    if (!features.whole_loop || r->EBX != 0 || !RetailTechnoTable(r->ESI)) {
        return features.owner_check ? CheckOwner(*r) : 0;
    }
    int const count = Read<int>(technos, 0x10);
    if (count <= 0 || (count < 64 && !features.ground_frame_cache) || g_GroundBusy) return 0;
    GroundScanGuard guard;
    GroundScan scan(*r);
    int const workers = MTRuntime::Is_Combat_Enabled() ? MTRuntime::Worker_Count() : 1;
    if (features.ground_frame_cache) {
        int const frame = Read<int>(0x00A8ED84);
        Address const vec = EnsureGroundFrameCache(frame, count, workers);
        if (vec) return ScanGroundFrame(*r, scan, vec, frame, count);
        if (!Read<Address>(technos, 4) || GroundScan::Count() != count) return 0;
    }
    static thread_local GroundIndex snapshot;
    int const next = ScanGround(snapshot, scan, features.stable, features.stable,
        [workers](int n, auto work) { ParallelGround(n, workers, work); });
    return next < 0 ? 0 : scan.Resume(*r, next);
}

extern "C" __declspec(dllexport) unsigned __cdecl MTSidebarPresent(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != sidebar_hook || !features.sidebar) return 0;
    EnsureMultiCoreAffinity(g_AutoMultiCore.load(std::memory_order_relaxed), true);
    HMODULE const wrapper = CncDDrawWrapper();
    if (!wrapper || Read<int>(r->ESP, 0x10) || Read<int>(r->ESP, 0x14)) return 0;
    DDSURFACEDESC src{}, dst{};
    src.dwSize = sizeof(src);
    dst.dwSize = sizeof(dst);
    if (!Describe(Read<Address>(0x887300), src, wrapper) || !Describe(Read<Address>(0x887308), dst, wrapper)
        || !(dst.ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE) || (src.ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE)
        || std::memcmp(&src.ddpfPixelFormat, &dst.ddpfPixelFormat, sizeof(DDPIXELFORMAT))) return 0;
    auto pixels = [](const DDSURFACEDESC &d) -> Pixels16 {
        return {static_cast<const unsigned char *>(d.lpSurface), d.dwWidth, d.dwHeight, static_cast<unsigned>(d.lPitch)};
    };
    unsigned const x = Read<unsigned char>(0xA8EB7C) ? Read<unsigned>(0x886FA8) : 0;
    bool const same = SidebarAlreadyVisible(pixels(src), pixels(dst), x, 0, [](int n, auto work) {
        if (MTRuntime::Is_Render_Active() && !MTRuntime::In_Parallel_Region()) {
            MTRuntime::Parallel_For(n, 64, [&](int b, int e, int) { work(b, e); });
        } else {
            work(0, n);
        }
    });
    return same ? 0x6A7481 : 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTBeginObjectPass(SyringeRegisters *r) {
    if (!r || r->origin != begin_object_pass_hook) return 0;
    FlushBlitQueue();
    g_BlitQueue.EndPass();
    g_FxDedup.BeginFrame();
    if (!Features().parallel_blit_queue) return 0;
    Address const comp = Read<Address>(0x0088731C);
    Address const logical = Read<Address>(0x00887314);
    CpuSurfaceView view;
    if (comp && logical == comp && LockedDSurface16(comp, view)) {
        g_BlitQueue.BeginPass(view.base, view.height, view.pitch, comp);
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTFlushObjectLayer(SyringeRegisters *) {
    FlushBlitQueue();
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTFlushObjectPost(SyringeRegisters *) {
    FlushBlitQueue();
    g_BlitQueue.EndPass();
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTAutoFlushFill(SyringeRegisters *r) {
    if (r) FlushIfTarget(r->ECX);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTAutoFlushLine(SyringeRegisters *r) {
    if (r) FlushIfTarget(r->ECX);
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTFastRGBLine(SyringeRegisters *r) {
    if (r) FlushIfTarget(r->ECX);
    if (!r || r->origin != fast_rgb_line_hook || !Features().fast_lasers || !r->ESP) return 0;
    CpuSurfaceView view;
    if (!LockedDSurface16(r->ECX, view)) return 0;

    auto const *cliprect = Read<const BoxRect *>(r->ESP, 0x04);
    auto const *startpoint = Read<const int *>(r->ESP, 0x08);
    auto const *endpoint = Read<const int *>(r->ESP, 0x0C);
    auto const *color = Read<const unsigned char *>(r->ESP, 0x10);
    if (!cliprect || !startpoint || !endpoint || !color) return 0;

    Address const depth = Read<Address>(0x00887644);
    Address const alpha = Read<Address>(0x0087E8A4);
    if (!depth || !alpha) return 0;
    auto read_ring = [](Address buffer) -> RingBuf16 {
        return {Read<Address>(buffer, 0x18), Read<Address>(buffer, 0x1C), Read<std::size_t>(buffer, 0x20),
                Read<int>(buffer, 0x28), Read<int>(buffer, 0x10), Read<int>(buffer, 0x04), Read<int>(buffer, 0x24)};
    };
    ChannelShifts const sh{Read<int>(0x008A0DD0), Read<int>(0x008A0DD4),
                           Read<int>(0x008A0DE0), Read<int>(0x008A0DE4),
                           Read<int>(0x008A0DD8), Read<int>(0x008A0DDC)};
    bool drew = false;
    if (!FastDrawRGBMultiplyingLine16(view.base, view.width, view.height, view.pitch, *cliprect,
            startpoint[0], startpoint[1], endpoint[0], endpoint[1], color, Read<float>(r->ESP, 0x14),
            Read<int>(r->ESP, 0x18), Read<int>(r->ESP, 0x1C), read_ring(depth), read_ring(alpha), sh, drew))
        return 0;
    r->EAX = drew ? 1u : 0u;
    return 0x004BE9B3u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTRadarBackground(SyringeRegisters *r) {
    if (!r || r->origin != radar_background_hook || !Features().fast_radar || !r->ECX || !r->ESP) return 0;
    Address const cell_ptr = Read<Address>(r->ESP, 4);
    if (!cell_ptr) return 0;
    auto const packed_cell = Read<std::uint32_t>(cell_ptr);
    auto *vec = Read<std::uint32_t *>(r->ECX, 0x1228);
    int const cap = Read<int>(r->ECX, 0x122C);
    int count = Read<int>(r->ECX, 0x1234);
    int const res = g_RadarDedup.TryAdd(r->ECX, vec, count, cap, packed_cell);
    if (res == 1) return 0x00655248u;
    if (res != 2) return 0;
    Write<int>(r->ECX, count, 0x1234);
    Write<unsigned char>(r->ECX, 1, 0x14D9);
    return 0x00655248u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTAlphaShapeDraw(SyringeRegisters *r) {
    if (!r || r->origin != alpha_shape_draw_hook || !Features().fast_alpha_shapes
        || !r->EAX || !r->EDI || !r->ECX || !r->ESP) return 0;
    int const bottom = Read<int>(r->ESP, 0x10);
    int const left = Read<int>(r->ESP, 0x14);
    int const right = Read<int>(r->ESP, 0x18);
    int const top = Read<int>(r->ESP, 0x1C);
    int const shape_skip = Read<int>(r->ESP, 0x20);
    int const alpha_skip = Read<int>(r->ESP, 0x2C);
    int const height = bottom - top, width = right - left;
    if (height <= 0 || width <= 0) return 0x00421690u;
    Address const a_end = Read<Address>(r->ECX, 0x1C);
    auto const a_size = Read<std::size_t>(r->ECX, 0x20);
    if (!a_end || !a_size) return 0;
    FastAlphaShapeDraw16(reinterpret_cast<std::uint16_t *>(r->EAX), reinterpret_cast<const unsigned char *>(r->EDI),
                         width, height, shape_skip, alpha_skip, a_end, a_size,
                         reinterpret_cast<const unsigned char *>(0x0088A118));
    return 0x00421690u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTDSurfaceBlit(SyringeRegisters *r) {
    if (g_BlitQueue.HasPending() && r && r->ESP) {
        FlushIfTarget(Read<Address>(r->ESP, 0x34));
        FlushIfTarget(Read<Address>(r->ESP, 0xA4));
    }
    const auto &features = Features();
    if (!r || r->origin != dsurface_blit_hook || !features.dsurface_blit || !r->ESP) return 0;
    if (!MTRuntime::Is_Render_Active() || MTRuntime::In_Parallel_Region()) return 0;
    HMODULE const wrapper = CncDDrawWrapper();
    if (!wrapper) return 0;

    Address const dst_surf = Read<Address>(r->ESP, 0x34);
    Address const src_surf = Read<Address>(r->ESP, 0xA4);
    if (!dst_surf || !src_surf || dst_surf == src_surf) return 0;
    if (Read<Address>(dst_surf) != 0x7E85D4 || Read<Address>(src_surf) != 0x7E85D4) return 0;
    if (Read<IDirectDrawSurface *>(dst_surf, 0x1C) == Read<IDirectDrawSurface *>(src_surf, 0x1C)) return 0;
    if (Read<unsigned char>(dst_surf, 0x18) || Read<unsigned char>(src_surf, 0x18)) return 0;
    if (Read<int>(dst_surf, 0x0C) || Read<int>(src_surf, 0x0C)) return 0;

    auto const drect = Read<BoxRect>(r->ESP, 0x38);
    auto const srect = Read<BoxRect>(r->ESP, 0x58);
    if (drect.width != srect.width || drect.height != srect.height || drect.width <= 0 || drect.height < 32) return 0;
    if (static_cast<std::size_t>(drect.width) * static_cast<std::size_t>(drect.height) * 2u < parallel_min_bytes) {
        return 0;
    }

    ScopedDDrawLock dst_lock, src_lock;
    bool const locked = (dst_surf < src_surf)
        ? (dst_lock.Acquire(dst_surf, wrapper) && src_lock.Acquire(src_surf, wrapper))
        : (src_lock.Acquire(src_surf, wrapper) && dst_lock.Acquire(dst_surf, wrapper));
    if (!locked) return 0;
    const auto &dst = dst_lock.desc;
    const auto &src = src_lock.desc;
    if (std::memcmp(&src.ddpfPixelFormat, &dst.ddpfPixelFormat, sizeof(DDPIXELFORMAT)) != 0) return 0;

    auto const dwin = Read<BoxRect>(r->ESP, 0x78);
    auto const swin = Read<BoxRect>(r->ESP, 0x68);
    int const dx = dwin.x + drect.x, dy = dwin.y + drect.y;
    int const sx = swin.x + srect.x, sy = swin.y + srect.y;
    if (dx < 0 || dy < 0 || sx < 0 || sy < 0) return 0;
    if (dx + drect.width > static_cast<int>(dst.dwWidth) || dy + drect.height > static_cast<int>(dst.dwHeight)) return 0;
    if (sx + srect.width > static_cast<int>(src.dwWidth) || sy + srect.height > static_cast<int>(src.dwHeight)) return 0;

    auto *dst_ptr = static_cast<unsigned char *>(dst.lpSurface)
        + static_cast<std::size_t>(dy) * static_cast<std::size_t>(dst.lPitch) + static_cast<std::size_t>(dx) * 2u;
    const auto *src_ptr = static_cast<const unsigned char *>(src.lpSurface)
        + static_cast<std::size_t>(sy) * static_cast<std::size_t>(src.lPitch) + static_cast<std::size_t>(sx) * 2u;
    if (!ParallelSurfaceCopy(dst_ptr, static_cast<int>(dst.lPitch), src_ptr, static_cast<int>(src.lPitch),
                             drect, 2)) return 0;
    r->EAX = 0;
    return 0x004BB5C6;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTXSurfaceBlit(SyringeRegisters *r) {
    if (g_BlitQueue.HasPending() && r) {
        FlushIfTarget(r->ESI);
        if (r->ESP) FlushIfTarget(Read<Address>(r->ESP, 0x30));
    }
    const auto &features = Features();
    if (!r || r->origin != xsurface_blit_hook || !features.xsurface_blit || !r->ESP) return 0;
    if (!MTRuntime::Is_Render_Active() || MTRuntime::In_Parallel_Region()) return 0;

    Address const dst_surf = r->ESI;
    Address const src_surf = Read<Address>(r->ESP, 0x30);
    if (!dst_surf || !src_surf || dst_surf == src_surf) return 0;
    if (Read<Address>(dst_surf) == 0x7E85D4 && Read<Address>(src_surf) == 0x7E85D4
        && Read<IDirectDrawSurface *>(dst_surf, 0x1C) == Read<IDirectDrawSurface *>(src_surf, 0x1C)) {
        return 0;
    }

    BoxRect srect = Read<BoxRect>(r->ESP, 0x04);
    BoxRect drect = Read<BoxRect>(r->ESP, 0x14);
    if (drect.width != srect.width || drect.height != srect.height || drect.width <= 0 || drect.height < 32) return 0;
    if (static_cast<std::size_t>(drect.width) * static_cast<std::size_t>(drect.height) * 2u < parallel_min_bytes) {
        return 0;
    }

    ScopedCpuSurface dst_guard, src_guard;
    bool const acquired = (dst_surf < src_surf)
        ? (dst_guard.Acquire(dst_surf) && src_guard.Acquire(src_surf))
        : (src_guard.Acquire(src_surf) && dst_guard.Acquire(dst_surf));
    if (!acquired) return 0;
    const auto &dst_view = dst_guard.view;
    const auto &src_view = src_guard.view;
    if (dst_view.bpp != src_view.bpp) return 0;
    if (!BlitClip(drect, {0, 0, dst_view.width, dst_view.height}, srect, {0, 0, src_view.width, src_view.height})) {
        return 0;
    }
    if (drect.width != srect.width || drect.height != srect.height) return 0;

    auto *dst_ptr = dst_view.base + static_cast<std::size_t>(drect.y) * static_cast<std::size_t>(dst_view.pitch)
        + static_cast<std::size_t>(drect.x) * static_cast<std::size_t>(dst_view.bpp);
    const auto *src_ptr = src_view.base + static_cast<std::size_t>(srect.y) * static_cast<std::size_t>(src_view.pitch)
        + static_cast<std::size_t>(srect.x) * static_cast<std::size_t>(src_view.bpp);
    if (!ParallelSurfaceCopy(dst_ptr, dst_view.pitch, src_ptr, src_view.pitch, drect, dst_view.bpp)) return 0;
    r->EAX = 1;
    return 0x007BBE06;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTXSurfaceFillRect(SyringeRegisters *r) {
    if (g_BlitQueue.HasPending() && r) {
        FlushIfTarget(r->EDI);
        FlushIfPointer(reinterpret_cast<const unsigned char *>(r->ESI));
    }
    const auto &features = Features();
    if (!r || r->origin != xsurface_fill_hook || !features.xsurface_fill) return 0;
    if (!MTRuntime::Is_Render_Active() || MTRuntime::In_Parallel_Region()) return 0;
    if (!r->EDI || !r->ESI || !r->EBP) return 0;

    Address const vt = Read<Address>(r->EDI);
    if (vt != 0x7E2070) {
        if (vt != 0x7E85D4 || Read<unsigned char>(r->EDI, 0x18) || !CncDDrawWrapper()) return 0;
    }
    int const bpp = Read<int>(r->EDI, 0x10);
    int const width = Read<int>(r->EBP - 0x24);
    int const height = Read<int>(r->EBP - 0x20);
    int const pitch = Read<int>(r->EBP, 0x0C);
    int const color = Read<int>(r->EBP, 0x10);
    bool const filled = ParallelFillRows(reinterpret_cast<unsigned char *>(r->ESI), pitch, width, height,
        bpp, color, [](int h, auto work) {
            MTRuntime::Parallel_For(h, 32, [&](int y0, int y1, int) { work(y0, y1); });
        });
    if (filled) return 0x007BB31Cu;
    if (width > 0 && height > 0 && (bpp == 1 || bpp == 2)
        && FastFillRowsSerial(reinterpret_cast<unsigned char *>(r->ESI), pitch, width, height, bpp, color))
        return 0x007BB31Cu;
    return 0;
}

namespace {

unsigned SetBuffer16(SyringeRegisters *r, unsigned hook, unsigned done) {
    if (!r || r->origin != hook || !r->ESP || !Features().fast_buffer_clear) return 0;
    Address const dst = Read<Address>(r->ESP, 4);
    int const size = Read<int>(r->ESP, 8);
    if (size <= 0 || !dst) return done;
    if (size < 16) return 0;
    auto const value = Read<std::uint16_t>(r->ESP, 12);
    FastFill16(reinterpret_cast<std::uint16_t *>(dst), size, value, [](int n, auto work) {
        if (MTRuntime::Is_Render_Active() && !MTRuntime::In_Parallel_Region()) {
            MTRuntime::Parallel_For(n, 16384, [&](int begin, int end, int) { work(begin, end); });
        } else {
            work(0, n);
        }
    });
    return done;
}

}

extern "C" __declspec(dllexport) unsigned __cdecl MTZBufferSet(SyringeRegisters *r) {
    if (g_BlitQueue.HasPending()) FlushBlitQueue();
    return SetBuffer16(r, zbuffer_set_hook, 0x7BCB43u);
}

extern "C" __declspec(dllexport) unsigned __cdecl MTABufferSet(SyringeRegisters *r) {
    if (g_BlitQueue.HasPending()) FlushBlitQueue();
    return SetBuffer16(r, abuffer_set_hook, 0x410EC3u);
}

extern "C" __declspec(dllexport) unsigned __cdecl MTRegisterDirtyArea(SyringeRegisters *r) {
    if (!r || r->origin != register_dirty_area_hook || !r->ESP || !Features().fast_dirty_area) return 0;
    auto const area = Read<BoxRect>(r->ESP, 4);
    bool const refresh = Read<unsigned char>(r->ESP, 0x14) != 0;
    auto *vec = Read<RetailDirtyArea *>(0x00B0CE7C);
    int const cap = Read<int>(0x00B0CE80);
    int count = Read<int>(0x00B0CE88);
    if (!vec && count > 0) return 0;
    bool const handled = TryRegisterDirtyArea(vec, count, cap, area, refresh);
    Write(0x00B0CE88, count);
    return handled ? 0x006D2B3Fu : 0;
}

namespace {

unsigned RetailBlitFallback(const unsigned char *dbuffer) {
    FlushIfPointer(dbuffer);
    return 0;
}

bool LoadBlitDepth(BlitCmd &cmd, const SyringeRegisters &r, bool rle) {
    Address const zinst = Read<Address>(0x00887644);
    if (!zinst) return false;
    cmd.zb = Read<std::uint16_t *>(r.ESP, rle ? 0x14 : 0x18);
    cmd.z_end = Read<Address>(zinst, 0x1C);
    cmd.z_size = Read<std::size_t>(zinst, 0x20);
    if (!cmd.zb || !cmd.z_end || !cmd.z_size) return false;
    cmd.z_pitch = Read<int>(r.ESP, rle ? 0x2C : 0x20);
    cmd.current_z = static_cast<int>(rle ? r.ESI : r.EBP);
    if (rle) {
        cmd.zs = Read<const signed char *>(r.ESP, 0x10);
        if (!cmd.zs) return false;
        cmd.shaped = Read<Address>(r.ESP, 0xA4) != 0;
        if (cmd.shaped) {
            cmd.z_shapew = Read<int>(r.ESP, 0x30);
            return true;
        }
    }
    Address const grad = Read<Address>(r.ESP, rle ? 0x38 : 0x78);
    if (!grad) return false;
    cmd.z_frac = Read<int>(r.ESP, rle ? 0x8C : 0x1C);
    cmd.z_den = Read<int>(r.ESP, rle ? 0x20 : 0x28);
    cmd.z_num = Read<int>(r.ESP, rle ? 0x24 : 0x2C);
    cmd.z_inc = Read<int>(grad, 0x10);
    return true;
}

bool LoadBlitAlpha(BlitCmd &cmd, Address stack, Address blitter, bool rle) {
    Address const ainst = Read<Address>(0x0087E8A4);
    auto const *abase = Read<const std::uint16_t *>(blitter, 8);
    cmd.ab = Read<std::uint16_t *>(stack, rle ? 0x18 : 0x10);
    if (!ainst || !abase || !cmd.ab) return false;
    cmd.a_end = Read<Address>(ainst, 0x1C);
    cmd.a_size = Read<std::size_t>(ainst, 0x20);
    if (!cmd.a_end || !cmd.a_size) return false;
    cmd.a_pitch = Read<int>(stack, rle ? 0x34 : 0x24);
    cmd.aLUT = RetailAlphaRow(abase, Read<int>(stack, rle ? 0x9C : 0x7C));
    return true;
}

enum BlitFlags : unsigned {
    BlitZ = 1, BlitAlpha = 2, BlitDarken = 4, BlitLucent = 8, BlitTint = 16
};

template<bool Rle>
struct BlitRows16 {
    const SyringeRegisters &regs;
    Address blitter;
    int height;
    unsigned char *dbuffer;

    unsigned Run(BlitOp op, unsigned flags = 0) const {
        constexpr unsigned done = Rle ? 0x00437EE0u : 0x0043797Au;
        Address const stack = regs.ESP;
        BlitCmd cmd;
        cmd.op = op;
        cmd.height = height;
        cmd.width = Read<int>(stack, Rle ? 0x74 : 0x54);
        cmd.dbuffer = dbuffer;
        cmd.sbuffer = Rle ? reinterpret_cast<const unsigned char *>(regs.EDI)
                          : Read<const unsigned char *>(stack, 0x60);
        if (cmd.width <= 0 || !cmd.dbuffer || !cmd.sbuffer) return RetailBlitFallback(dbuffer);
        cmd.dstride = Read<int>(stack, Rle ? 0x94 : 0x68);
        if constexpr (Rle) cmd.leadskip = Read<int>(stack, 0x98);
        else cmd.sstride = Read<int>(stack, 0x74);
        cmd.use_z = (flags & BlitZ) != 0;
        cmd.use_alpha = (flags & BlitAlpha) != 0;
        if (flags & BlitDarken) {
            cmd.mask = Read<std::uint16_t>(blitter, 4);
        } else {
            cmd.xlat = Read<const std::uint16_t *>(blitter, 4);
            if (!cmd.xlat) return RetailBlitFallback(dbuffer);
            if (flags & BlitLucent) cmd.mask = Read<std::uint16_t>(blitter, cmd.use_alpha ? 0x0C : 8);
            if (flags & BlitTint) cmd.tint = Read<std::uint16_t>(stack, Rle ? 0xB0 : 0x80);
        }
        if (cmd.use_z && !LoadBlitDepth(cmd, regs, Rle)) return RetailBlitFallback(dbuffer);
        if (cmd.use_alpha && !LoadBlitAlpha(cmd, stack, blitter, Rle)) return RetailBlitFallback(dbuffer);
        if (g_BlitQueue.TargetContains(cmd.dbuffer, cmd.dstride, height, cmd.y0)) {
            auto off_stack = [stack](const void *ptr) {
                auto const address = reinterpret_cast<Address>(ptr);
                return !ptr || (address > stack ? address - stack : stack - address) > 65536u;
            };
            bool const stable_tables = off_stack(cmd.xlat) && off_stack(cmd.aLUT);
            if constexpr (Rle) {
                if ((flags & BlitLucent) && Features().fx_overdraw_dedup) {
                    auto const diff = reinterpret_cast<Address>(cmd.dbuffer) - reinterpret_cast<Address>(g_BlitQueue.Base());
                    int const px = static_cast<int>(diff % cmd.dstride) / 2;
                    if (g_FxDedup.ShouldSkip(reinterpret_cast<Address>(cmd.sbuffer),
                                             reinterpret_cast<Address>(cmd.xlat), px, cmd.y0)) return done;
                }
                if (stable_tables && off_stack(cmd.sbuffer) && off_stack(cmd.zs) && g_BlitQueue.EnqueueRle(cmd))
                    return done;
            } else if (stable_tables && g_BlitQueue.EnqueueBit(cmd, cmd.sbuffer, cmd.sstride)) {
                return done;
            }
        }
        FlushIfPointer(dbuffer);
        g_BlitQueue.ExecuteCmdRange(cmd, 0, height);
        return done;
    }
};

}

extern "C" __declspec(dllexport) unsigned __cdecl MTBitBlitFast(SyringeRegisters *r) {
    if (!r || r->origin != bit_blit_hook || !r->ESP) return 0;
    auto *const dbuffer = Read<unsigned char *>(r->ESP, 0x14);
    if (!Features().fast_blitters) return RetailBlitFallback(dbuffer);
    int const height = static_cast<int>(r->ESI);
    if (height <= 0) return 0x0043797Au;
    Address const blitter = Read<Address>(r->ESP, 0x70);
    if (!blitter || !Read<Address>(blitter)) return RetailBlitFallback(dbuffer);
    BlitRows16<false> const rows{*r, blitter, height, dbuffer};
    switch (Method<Address>(blitter, 4)) {
    case 0x4912B0u: return rows.Run(BlitOp::BitTransXlat);
    case 0x4924C0u: return rows.Run(BlitOp::BitPlainXlat);
    case 0x492670u: return rows.Run(BlitOp::BitTransDarken, BlitDarken);
    case 0x492B00u: return rows.Run(BlitOp::BitTransXlatZRead, BlitZ);
    case 0x492D20u: return rows.Run(BlitOp::BitTransDarkenZRead, BlitZ | BlitDarken);
    case 0x494B60u: return rows.Run(BlitOp::BitTransXlatAlphaZRead, BlitZ | BlitAlpha | BlitTint);
    case 0x4958D0u: return rows.Run(BlitOp::BitTransXlatAlphaZReadWrite, BlitZ | BlitAlpha);
    case 0x494F20u: return rows.Run(BlitOp::BitTransLucent75AlphaZRead, BlitZ | BlitAlpha | BlitLucent);
    case 0x4950C0u: return rows.Run(BlitOp::BitTransLucent50AlphaZRead, BlitZ | BlitAlpha | BlitLucent);
    case 0x495250u: return rows.Run(BlitOp::BitTransLucent25AlphaZRead, BlitZ | BlitAlpha | BlitLucent);
    default: return RetailBlitFallback(dbuffer);
    }
}

extern "C" __declspec(dllexport) unsigned __cdecl MTRLEBlitFast(SyringeRegisters *r) {
    if (!r || r->origin != rle_blit_hook || !r->ESP) return 0;
    auto *const dbuffer = Read<unsigned char *>(r->ESP, 0x88);
    if (!Features().fast_blitters) return RetailBlitFallback(dbuffer);
    int const height = static_cast<int>(r->EAX);
    if (height <= 0) return 0x00437EE0u;
    Address const blitter = Read<Address>(r->ESP, 0x90);
    if (!blitter || !Read<Address>(blitter)) return RetailBlitFallback(dbuffer);
    BlitRows16<true> const rows{*r, blitter, height, dbuffer};
    switch (Method<Address>(blitter, 4)) {
    case 0x4960A0u: return rows.Run(BlitOp::RleTransXlat);
    case 0x496250u: return rows.Run(BlitOp::RleTransDarken, BlitDarken);
    case 0x496310u: return rows.Run(BlitOp::RleTransLucent75, BlitLucent);
    case 0x4963F0u: return rows.Run(BlitOp::RleTransLucent50, BlitLucent);
    case 0x4964D0u: return rows.Run(BlitOp::RleTransLucent25, BlitLucent);
    case 0x4965B0u: return rows.Run(BlitOp::RleTransXlatZRead, BlitZ);
    case 0x496820u: return rows.Run(BlitOp::RleTransDarkenZRead, BlitZ | BlitDarken);
    case 0x496930u: return rows.Run(BlitOp::RleTransLucent75ZRead, BlitZ | BlitLucent);
    case 0x496A80u: return rows.Run(BlitOp::RleTransLucent50ZRead, BlitZ | BlitLucent);
    case 0x496BC0u: return rows.Run(BlitOp::RleTransLucent25ZRead, BlitZ | BlitLucent);
    case 0x4978C0u: return rows.Run(BlitOp::RleTransXlatAlpha, BlitAlpha);
    case 0x497B80u: return rows.Run(BlitOp::RleTransLucent75Alpha, BlitAlpha | BlitLucent);
    case 0x497CF0u: return rows.Run(BlitOp::RleTransLucent50Alpha, BlitAlpha | BlitLucent);
    case 0x497E60u: return rows.Run(BlitOp::RleTransLucent25Alpha, BlitAlpha | BlitLucent);
    case 0x497FD0u: return rows.Run(BlitOp::RleTransXlatAlphaZRead, BlitZ | BlitAlpha | BlitTint);
    case 0x4990E0u: return rows.Run(BlitOp::RleTransXlatAlphaZReadWrite, BlitZ | BlitAlpha | BlitTint);
    case 0x4984D0u: return rows.Run(BlitOp::RleTransLucent75AlphaZRead, BlitZ | BlitAlpha | BlitLucent);
    case 0x4986D0u: return rows.Run(BlitOp::RleTransLucent50AlphaZRead, BlitZ | BlitAlpha | BlitLucent);
    case 0x4988C0u: return rows.Run(BlitOp::RleTransLucent25AlphaZRead, BlitZ | BlitAlpha | BlitLucent);
    default: return RetailBlitFallback(dbuffer);
    }
}

extern "C" __declspec(dllexport) unsigned __cdecl MTVoxelCacheReset(SyringeRegisters *r) {
    if (g_BlitQueue.HasPending()) FlushBlitQueue();
    const auto &features = Features();
    if (r && r->origin == voxel_reset_hook && (features.voxel_cache || features.bullet_voxel_cache)) {
        g_VoxelEpoch.fetch_add(1, std::memory_order_relaxed);
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTVoxelCacheBlit(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != voxel_blit_hook || !features.voxel_cache || MTRuntime::In_Parallel_Region()) return 0;
    if ((Read<unsigned>(r->ESP, 0x10) & ~0x10u) != 0) return 0;

    Address const dest = Read<Address>(0x00887314);
    if (!dest || Read<Address>(dest) != 0x7E2070 || Read<int>(dest, 0x10) != 1) return 0;
    int const surf_w = Read<int>(dest, 0x04);
    int const surf_h = Read<int>(dest, 0x08);
    auto *surf_buf = Read<unsigned char *>(dest, 0x14);
    if (surf_w <= 0 || surf_h <= 0 || !surf_buf) return 0;

    Address const self = r->ECX;
    if (!self || !RetailTechnoTable(self)) return 0;
    Address const entry_addr = Read<Address>(r->ESP, 0x04);
    Address const point_addr = Read<Address>(r->ESP, 0x08);
    Address const clip_addr = Read<Address>(r->ESP, 0x0C);
    if (!entry_addr || !point_addr || !clip_addr) return 0;

    int const ew = Read<std::uint16_t>(entry_addr, 4);
    int const eh = Read<std::uint16_t>(entry_addr, 6);
    const auto *packed = Read<const unsigned char *>(entry_addr, 8);
    if (ew <= 0 || eh <= 0 || !packed || std::uint64_t(ew) * eh > 65536u) return 0;

    const auto *vox_buf = Read<const unsigned char *>(0x00887464);
    const auto *vox_cur = Read<const unsigned char *>(0x00887468);
    if (!vox_buf || !vox_cur || packed < vox_buf || packed >= vox_cur) return 0;

    int const rtti = Method<QueryInt>(self, 0x2C)(self);
    Address const converter = (rtti == 1 && Read<unsigned char>(self, 0x6D3))
        ? Read<Address>(0x00B1D140)
        : Method<QueryType>(self, 0x1E4)(self);
    if (!converter || Read<int>(converter, 0x04) != 1
        || !Read<Address>(converter, 0x08) || !Read<Address>(converter, 0xD0)) return 0;
    const auto *translator = Read<const unsigned char *>(converter, 0x174);
    if (!translator) return 0;

    int const dx = static_cast<int>(Read<short>(entry_addr, 0)) + Read<int>(point_addr, 0);
    int const dy = static_cast<int>(Read<short>(entry_addr, 2)) + Read<int>(point_addr, 4);
    BoxRect const dest_rect{dx, dy, ew, eh};
    BoxRect const clip = Read<BoxRect>(clip_addr);

    static thread_local VoxelPoseCache cache;
    cache.SyncArena(vox_buf, vox_cur, g_VoxelEpoch.load(std::memory_order_relaxed));
    if (!cache.TryBlit(surf_buf, surf_w, surf_h, surf_w, clip, dest_rect, packed, vox_cur, translator)) {
        return 0;
    }
    if (rtti == 1) {
        Write(0x00B1CFC0, WestwoodRectUnion(Read<BoxRect>(0x00B1CFC0), dest_rect));
    }
    return 0x0070774B;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTBulletCreateFast(SyringeRegisters *r) {
    if (!r || r->origin != bullet_create_hook || !Features().bullet_create_fast || !r->ESP) return 0;

    static thread_local IClassFactory *factory = nullptr;
    static thread_local bool probed = false;
    if (!probed) {
        probed = true;
        HMODULE const ole32 = GetModuleHandleW(L"ole32.dll");
        if (!ole32) return 0;
        auto const co_get_class_object = reinterpret_cast<decltype(&CoGetClassObject)>(
            GetProcAddress(ole32, "CoGetClassObject"));
        if (!co_get_class_object) return 0;
        HRESULT const hr = co_get_class_object(*reinterpret_cast<const CLSID *>(0x007E96E0), 7u,
            nullptr, IID_IClassFactory, reinterpret_cast<void **>(&factory));
        if (FAILED(hr)) factory = nullptr;
    }
    if (!factory) return 0;

    void *unk = nullptr;
    HRESULT const hr = factory->CreateInstance(nullptr, *reinterpret_cast<const IID *>(0x007F7C90), &unk);
    if (FAILED(hr) || !unk) return 0;

    using ConstructFn = void (__thiscall *)(void *, Address type, Address target, Address payback,
                                           int strength, Address warhead, int max_speed, int bright);
    reinterpret_cast<ConstructFn>(0x004664C0)(unk, r->ECX, r->EDX, Read<Address>(r->ESP, 0x04),
        Read<int>(r->ESP, 0x08), Read<Address>(r->ESP, 0x0C), Read<int>(r->ESP, 0x10), Read<int>(r->ESP, 0x14));
    r->EAX = reinterpret_cast<Address>(unk);
    return 0x0046B0B1u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTBulletDrawVoxel(SyringeRegisters *r) {
    if (!r || r->origin != bullet_voxel_hook || !Features().bullet_voxel_cache) return 0;
    pending.active = false;
    if (!r->ECX || !r->ESP) return 0;
    Address const voxeldata = Read<Address>(r->ESP, 4);
    Address const transform = Read<Address>(r->ESP, 8);
    Address const drawpoint = Read<Address>(r->ESP, 0x0C);
    Address const cliprect = Read<Address>(r->ESP, 0x10);
    if (!voxeldata || !transform || !drawpoint || !cliprect) return 0;
    BulletVoxelCache::Key key{};
    key.voxlib = Read<Address>(voxeldata);
    if (!key.voxlib) return 0;
    key.motlib = Read<Address>(voxeldata, 4);
    key.frame = Read<int>(r->ESP, 0x14);
    std::memcpy(key.matrix_words, reinterpret_cast<const void *>(transform), sizeof(key.matrix_words));
    std::memcpy(key.light_words, reinterpret_cast<const void *>(0x00887470), sizeof(key.light_words));
    key.cam_hash = 2166136261u;
    for (unsigned i = 0; i < sizeof(key.matrix_words); ++i) {
        key.cam_hash = (key.cam_hash ^ Read<unsigned char>(0x00887430, i)) * 16777619u;
    }
    auto &cache = BulletCache();
    auto const epoch = g_VoxelEpoch.load(std::memory_order_relaxed);
    cache.SyncEpoch(epoch);
    const auto *hit = cache.Find(key);
    if (!hit) {
        pending = {key, r->ECX, epoch, true};
        return 0;
    }

    Address const btype = Read<Address>(r->ECX, 0xAC);
    Address const schemes = Read<Address>(0x00B054D4);
    Address const logical = Read<Address>(0x00887314);
    if (!btype || !schemes || !logical) return 0;
    int const color_idx = Read<int>(btype, 0x2D4);
    if (color_idx < 0 || static_cast<unsigned>(color_idx) > (UINTPTR_MAX - schemes) / 4u) return 0;
    Address const scheme = Read<Address>(schemes, static_cast<unsigned>(color_idx) * 4u);
    Address const converter = scheme ? Read<Address>(scheme, 0x30C) : 0;
    if (!converter) return 0;
    int const flags = Read<int>(r->ESP, 0x18);
    int const brightness = Read<int>(r->ESP, 0x1C);
    bool const flat = Read<unsigned char>(btype, 0x2F7) != 0;
    int const extra = flat ? Read<int>(0x0081AF00) : 0;
    int const f = (flags & ~0x10) | (flat ? 0x2000 : 0);
    int const zgrad = flat ? 0 : 2;
    using BlitterFromFlagsFn = Address (__thiscall *)(Address, int);
    Address const blitter = reinterpret_cast<BlitterFromFlagsFn>(0x00490B90)(converter, f);
    if (!blitter) return 0;
    struct RetailBSurface {
        Address vtable;
        int width, height, lock_count, bpp;
        void *buf;
        int buf_size;
        unsigned char allocated, pad[3];
    } cached_surf{0x007E2070, hit->width, hit->height, 0, 1,
                  const_cast<unsigned char *>(hit->pixels.data()), hit->width * hit->height, 0, {}};
    BoxRect const src_rect{0, 0, hit->width, hit->height};
    struct Point2I { int x, y; } pt{hit->point_x + Read<int>(drawpoint), hit->point_y + Read<int>(drawpoint, 4)};
    using BlitBlockFn = void (__fastcall *)(Address, Address, Address, const BoxRect *, const Point2I *,
                                           Address, Address, Address, int, int, int, unsigned short, int);
    reinterpret_cast<BlitBlockFn>(0x004AF2A0)(logical, converter, reinterpret_cast<Address>(&cached_surf),
        &src_rect, &pt, cliprect, 0, blitter, extra, zgrad, brightness, 0, 0);
    return 0x0046B257u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTBulletDrawVoxelStore(SyringeRegisters *r) {
    if (!r || r->origin != bullet_voxel_store_hook || !Features().bullet_voxel_cache || !pending.active) return 0;
    pending.active = false;
    if (!r->ESP || !r->EAX || Read<Address>(r->ESP, 0x10) != pending.bullet
        || pending.epoch != g_VoxelEpoch.load(std::memory_order_relaxed)) return 0;
    struct SurfaceRegion { int px, py, bx, by, bw, bh; };
    auto const region = Read<SurfaceRegion>(r->EAX);
    using GetSurfaceFn = Address (__cdecl *)();
    Address const surf = reinterpret_cast<GetSurfaceFn>(0x00753C70)();
    if (!surf || Read<Address>(surf) != 0x007E2070 || Read<int>(surf, 0x10) != 1) return 0;
    int const w = Read<int>(surf, 4), h = Read<int>(surf, 8);
    int const size = Read<int>(surf, 0x18);
    if (size > 0 && std::int64_t(w) * h > size) return 0;
    BulletCache().Store(pending.key, region.px, region.py, Read<const unsigned char *>(surf, 0x14),
                        w, h, region.bx, region.by, region.bw, region.bh);
    return 0;
}

namespace {

bool ObjectNeedsDetach(Address obj, Address target, unsigned rtti, bool all) {
    if (!obj || obj == target) return true;
    Address const vt = Read<Address>(obj);
    Address const detach_fn = vt ? Read<Address>(vt, 0x28) : 0;
    auto matches = [&](unsigned off) { return Read<Address>(obj, off) == target; };
    auto obj_base = [&] {
        return matches(0x34) || (all && matches(0x30)) || matches(0x88);
    };
    auto contains = [&](unsigned ptr_off, unsigned count_off) {
        int const n = Read<int>(obj, count_off);
        if (n <= 0) return false;
        auto const *v = Read<const Address *>(obj, ptr_off);
        if (!v) return true;
        for (int k = 0; k < n; ++k) {
            if (v[k] == target) return true;
        }
        return false;
    };
    auto vec_contains = [&](Address base_off) {
        return contains(base_off + 0x04, base_off + 0x10);
    };
    auto radio_contains = [&] { return all && contains(0xE4, 0xE8); };
    auto techno_needs = [&] {
        if (obj_base() || radio_contains()) return true;
        if (all && Read<Address>(obj, 0x118)) return true;
        if (Read<unsigned char>(obj, 0x1D8) || Read<Address>(obj, 0x274) || Read<Address>(obj, 0x294)
            || Read<Address>(obj, 0x2BC) || Read<Address>(obj, 0x2D0)) return true;
        for (unsigned off : techno_detach_ptr_offsets) {
            if (matches(off)) return true;
        }
        for (unsigned slot = 0; slot < 8; ++slot) {
            if (matches(0x304u + slot * 4u)) return true;
        }
        return vec_contains(0x458) || vec_contains(0x470);
    };
    auto foot_needs = [&] {
        if (techno_needs() || Read<Address>(obj, 0x694)) return true;
        return matches(0x5A4) || matches(0x5A8) || matches(0x5C8) || matches(0x5CC)
            || matches(0x5D4) || matches(0x5D8) || vec_contains(0x588) || vec_contains(0x5AC);
    };

    switch (detach_fn) {
    case 0x5F5230u:
        return obj_base();
    case 0x71CFD0u:
        return obj_base() || matches(0xC8);
    case 0x425150u:
        return obj_base() || matches(0xC8) || matches(0xCC) || matches(0x17C) || matches(0x180);
    case 0x62FE90u:
        return obj_base() || matches(0xAC) || matches(0xE0) || matches(0xE4)
            || (rtti == 22 && Read<int>(obj, 0xCC) > 0);
    case 0x51AA10u:
        return foot_needs() || matches(0x6C0);
    case 0x7446E0u:
        return foot_needs() || matches(0x6C4) || matches(0x6C8);
    case 0x44E8F0u:
        if (rtti == 4) return BuildingTracksAnim(obj, target) || techno_needs();
        if (techno_needs()) return true;
        return matches(0x520) || matches(0x524) || matches(0x540) || matches(0x548)
            || matches(0x57C) || matches(0x584) || matches(0x5EC) || matches(0x5F0)
            || matches(0x5F4) || matches(0x600) || matches(0x614)
            || vec_contains(0x66C) || vec_contains(0x684);
    default:
        return true;
    }
}

void DetachTrackedObjects(Address target, unsigned rtti, bool all) {
    using DetachFn = void (__thiscall *)(Address, Address, bool);
    constexpr Address tracker_count = 0x00B0F730, tracker_vec = 0x00B0F724;
    int const count = Read<int>(tracker_count);
    auto const *vec = Read<const Address *>(tracker_vec);
    if (count <= 0 || !vec) return;

    auto serial = [&](int resume_index) {
        for (int i = resume_index; i < Read<int>(tracker_count); ++i) {
            auto const *live = Read<const Address *>(tracker_vec);
            if (!live) break;
            Address const obj = live[i];
            if (obj && ObjectNeedsDetach(obj, target, rtti, all)) {
                Method<DetachFn>(obj, 0x28)(obj, target, all);
            }
        }
    };
    if (count < 2048 || !MTRuntime::Is_Combat_Enabled() || MTRuntime::In_Parallel_Region()) return serial(0);
    int const workers = MTRuntime::Worker_Count();
    if (workers <= 1) return serial(0);

    static thread_local std::array<std::vector<int>, 16> chunks;
    int const chunk_count = std::min(workers, static_cast<int>(chunks.size()));
    int const width = count / chunk_count, extra = count % chunk_count;
    // Workers fill disjoint ranges of the calling thread's scratch storage.
    auto *const results = chunks.data();
    try {
        for (int c = 0; c < chunk_count; ++c) {
            results[c].clear();
            results[c].reserve(width + (c < extra));
        }
        MTRuntime::Parallel_For(chunk_count, 1, [=](int begin, int end, int) {
            for (int c = begin; c < end; ++c) {
                int const first = c * width + std::min(c, extra);
                int const last = first + width + (c < extra);
                auto &indices = results[c];
                for (int i = first; i < last; ++i) {
                    Address const obj = vec[i];
                    if (obj && ObjectNeedsDetach(obj, target, rtti, all)) indices.push_back(i);
                }
            }
        });
    } catch (...) {
        return serial(0);
    }

    auto unchanged = [&] {
        return Read<int>(tracker_count) == count && Read<const Address *>(tracker_vec) == vec;
    };
    int resume_index = 0;
    for (int c = 0; c < chunk_count; ++c) {
        for (int i : results[c]) {
            if (!unchanged()) return serial(resume_index);
            Address const obj = vec[i];
            if (!obj) continue;
            Method<DetachFn>(obj, 0x28)(obj, target, all);
            resume_index = i + 1;
            if (!unchanged()) {
                int const live_count = Read<int>(tracker_count);
                if (live_count < count) {
                    resume_index = std::max(0, resume_index - (count - live_count));
                }
                return serial(resume_index);
            }
        }
    }
}

}

extern "C" __declspec(dllexport) unsigned __cdecl MTDetachBulletFast(SyringeRegisters *r) {
    if (!r || r->origin != detach_bullet_hook || !Features().detach_bullet_fast || !r->ESI) return 0;
    unsigned const rtti = r->EBX;
    bool const specialized = rtti == 8 || rtti == 20 || rtti == 22 || rtti == 24 || rtti == 29 || rtti == 41;
    if (!specialized && !Features().detach_object_fast) return 0;
    static thread_local bool busy = false;
    if (busy) return 0;
    busy = true;
    struct Reset { bool &flag; ~Reset() { flag = false; } } reset{busy};
    Address const target = r->ESI;
    bool const all = (r->EDI & 0xFFu) != 0;
    if (!specialized) {
        DetachTrackedObjects(target, rtti, all);
        return 0x00725961u;
    }
    using DetachFn = void (__thiscall *)(Address, Address, bool);
    auto detach_matching = [&](Address list, auto matches) {
        int remaining = Read<int>(list, 0x10);
        while (remaining > 0) {
            remaining = std::min(remaining, Read<int>(list, 0x10));
            auto const *vec = Read<const Address *>(list, 4);
            if (remaining <= 0 || !vec) break;
            Address const obj = vec[--remaining];
            if (obj && matches(obj)) {
                Method<DetachFn>(obj, 0x28)(obj, target, all);
            }
        }
    };
    auto detach = [&](Address list, unsigned first, unsigned second) {
        detach_matching(list, [&](Address obj) {
            return !first || Read<Address>(obj, first) == target || Read<Address>(obj, second) == target;
        });
    };
    auto detach_anim_attached = [&] {
        if (Read<unsigned char>(target, 0x84) != 0) detach(0x00A8E9A8, 0, 0);
    };
    auto detach_common = [&] {
        detach(0x0088A0F0, 0, 0);
        detach(0x008B40E8, 0, 0);
    };
    if (rtti == 8) {
        detach(0x00A8E9A8, 0x17C, 0xCC);
        detach(0x00A8ED40, 0xB0, 0x10C);
        detach(0x00A80208, 0, 0);
    } else {
        if (rtti == 24) {
            Address const source = Read<Address>(target, 0xE0);
            if (source) {
                Method<DetachFn>(source, 0x28)(source, target, all);
            } else {
                detach_matching(technos, [&](Address obj) {
                    for (unsigned slot = 0; slot < 8; ++slot) {
                        if (Read<Address>(obj, 0x304u + slot * 4u) == target) return true;
                    }
                    return false;
                });
            }
        }
        if (rtti == 22 || rtti == 41) detach(0x00A80208, 0, 0);
        detach_anim_attached();
    }
    detach_common();
    return 0x00725961u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTDetachAnimFast(SyringeRegisters *r) {
    if (!r || r->origin != detach_anim_hook || !Features().detach_anim_fast || !r->ESI) return 0;
    Address const target = r->ESI;
    bool const all = (r->EDI & 0xFFu) != 0;
    using DetachFn = void (__thiscall *)(Address, Address, bool);
    int count = Read<int>(0x00B0F5C8);
    auto const *vec = Read<const Address *>(0x00B0F5BC);
    if (!vec) return 0x00725A47u;
    for (int i = 0; i < count; ++i) {
        if (i + 4 < count && vec[i + 4]) {
            auto const *next = reinterpret_cast<const char *>(vec[i + 4]);
            _mm_prefetch(next + 0x55C, _MM_HINT_T0);
            _mm_prefetch(next + 0x5C8, _MM_HINT_T0);
        }
        Address const obj = vec[i];
        if (!obj) continue;
        if (Read<Address>(obj) == 0x7E3EBC && !BuildingTracksAnim(obj, target)) continue;
        Method<DetachFn>(obj, 0x28)(obj, target, all);
        count = Read<int>(0x00B0F5C8);
        vec = Read<const Address *>(0x00B0F5BC);
        if (!vec) break;
    }
    return 0x00725A47u;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTInfantryDrawFast(SyringeRegisters *r) {
    if (!r || r->origin != infantry_draw_hook || !Features().infantry_draw_fast || !r->EBP) return 0;
    int const height = Method<QueryInt>(r->EBP, 0x1C8)(r->EBP);
    if (height <= 0) {
        Write<Address>(r->ESP, 0, 0x18);
        return 0x00519291u;
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTIonBlastDrawAll(SyringeRegisters *r) {
    if (g_BlitQueue.HasPending()) FlushBlitQueue();
    if (!r || r->origin != ionblast_draw_hook || !Features().ionblast_draw) return 0;
    constexpr unsigned done = 0x0053D8D3u;
    if (Read<int>(0x00A8EB78) != 2) return done;
    int const count = Read<int>(0x00AA0128);
    auto const *items = Read<const Address *>(0x00AA011C);
    if (count <= 0 || !items) return done;
    Address const logical = Read<Address>(0x00887314);
    Address const tactical = Read<Address>(0x00887324);
    Address const zbuf = Read<Address>(0x00887644);
    if (!logical || !tactical || !zbuf || Method<QueryInt>(logical, 0x70)(logical) != 2) return 0;
    int const surf_w = Method<QueryInt>(logical, 0x7C)(logical);
    int const surf_h = Method<QueryInt>(logical, 0x80)(logical);
    int const stride = Method<QueryInt>(logical, 0x74)(logical);
    if (surf_w <= 0 || surf_h <= 0 || stride / 2 < surf_w || std::int64_t(stride) * surf_h > PTRDIFF_MAX) return 0;
    using LockFn = void *(__thiscall *)(Address, int, int);
    using UnlockFn = bool (__thiscall *)(Address);
    auto *base_ptr = static_cast<unsigned char *>(Method<LockFn>(logical, 0x5C)(logical, 0, 0));
    if (!base_ptr) return 0;
    struct UnlockGuard {
        Address surface;
        ~UnlockGuard() { Method<UnlockFn>(surface, 0x60)(surface); }
    } guard{logical};

    BoxRect const dclip = ra2mt::IntersectRect({0, 0, surf_w, surf_h},
        {Read<int>(0x00886FA0), Read<int>(0x00886FA4), Read<int>(0x00886FA8), Read<int>(0x00886FAC) - 7});
    if (!dclip.Valid()) return done;
    auto * const base_u16 = reinterpret_cast<std::uint16_t *>(base_ptr);
    std::ptrdiff_t const total_u16 = (static_cast<std::ptrdiff_t>(stride) * surf_h) / 2;
    auto const *lut = reinterpret_cast<const int *>(0x00A9FAE8);
    auto const z_scroll = Read<std::uint16_t>(zbuf, 0x24);
    int const z_bw = Read<int>(zbuf, 0x28);
    Address const z_end = Read<Address>(zbuf, 0x1C);
    if (z_bw <= 0 || !z_end) return 0;
    using CoordToPixelFn = bool (__thiscall *)(Address, Address, int *);
    using ZLeptonToPixelFn = int (__fastcall *)(int);
    using ZBufOffsetFn = Address (__thiscall *)(Address, int, int);
    auto const offset = reinterpret_cast<ZBufOffsetFn>(0x007BD130);
    static thread_local IonBlastSpanCache span_cache;
    static thread_local IonBlastDedupSet dedup;
    dedup.BeginFrame();
    for (int i = count - 1; i >= 0; --i) {
        Address const blast = items[i];
        if (!blast) continue;
        int const life = Read<int>(blast, 0x0C);
        if (static_cast<unsigned>(life) >= 80u) continue;
        int pt[2]{};
        if (!reinterpret_cast<CoordToPixelFn>(0x006D2140)(tactical, blast, pt)) continue;
        if (count > 12 && dedup.SeenOrInsert(life, pt[0], pt[1])) continue;
        Address const bsurf = Read<Address>(0x00A9FFC8, static_cast<unsigned>(life) * 4u);
        if (!bsurf || Read<Address>(bsurf) != 0x007E2070 || Read<int>(bsurf, 4) != 512
            || Read<int>(bsurf, 8) != 256 || Read<int>(bsurf, 0x10) != 1) continue;
        auto const *src_buf = Read<const signed char *>(bsurf, 0x14);
        if (!src_buf) continue;
        BoxRect drect{pt[0] - 256, pt[1] - 128, 512, 256}, srect{0, 0, 512, 256};
        if (!BlitClip(drect, dclip, srect, {0, 0, 512, 256})) continue;
        int const depth_z = reinterpret_cast<ZLeptonToPixelFn>(0x006D20E0)(Read<int>(blast, 8));
        auto const draw_z0 = static_cast<std::uint16_t>(z_scroll - static_cast<std::uint16_t>(depth_z)
                                                       - static_cast<std::uint16_t>(drect.y) - 3u);
        Address const z_base_addr = offset(zbuf, 0, drect.y);
        bool const fast_z = z_base_addr && z_base_addr
            + (surf_w + std::uint64_t(srect.height + 1) * z_bw) * 2u < z_end;
        const std::vector<IonSpan> *spans;
        try {
            spans = &span_cache.SpansFor(life, src_buf);
        } catch (...) {
            continue;
        }
        for (auto const &span : *spans) {
            if (span.y < srect.y) continue;
            if (span.y >= srect.y + srect.height) break;
            int const sx0 = std::max<int>(span.x0, srect.x);
            int const sx1 = std::min<int>(span.x1, srect.x + srect.width);
            if (sx0 >= sx1) continue;
            int const ry = span.y - srect.y;
            auto const draw_z = static_cast<std::uint16_t>(draw_z0 - ry);
            auto *drow = reinterpret_cast<std::uint16_t *>(base_ptr
                + static_cast<std::ptrdiff_t>(dclip.y + drect.y + ry) * stride) + dclip.x + drect.x;
            auto const *srow = src_buf + static_cast<std::size_t>(span.y) * 512u;
            auto const *zrow = fast_z ? reinterpret_cast<const std::uint16_t *>(z_base_addr)
                + static_cast<std::ptrdiff_t>(ry) * z_bw + drect.x : nullptr;
            for (int sx = sx0; sx < sx1; ++sx) {
                int const rx = sx - srect.x;
                int const idx = srow[sx];
                if (idx <= 0) continue;
                auto const *zp = zrow ? zrow + rx : reinterpret_cast<const std::uint16_t *>(
                    offset(zbuf, drect.x + rx, drect.y + ry));
                if (zp && *zp > draw_z) {
                    std::ptrdiff_t const src_off = (drow + rx - base_u16) + lut[idx];
                    if (src_off >= 0 && src_off < total_u16) drow[rx] = base_u16[src_off];
                }
            }
        }
    }
    return done;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTLayerSort(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != layer_sort_hook || !features.layer_sort || !features.fast_sort_y
        || r->EBX != 0 || !r->EBP) return 0;
    int const count = Read<int>(r->EBP, 0x10);
    Address const vec_addr = Read<Address>(r->EBP, 0x04);
    if (count < 2 || !vec_addr) return 0;

    static thread_local bool busy = false;
    if (busy) return 0;
    busy = true;
    struct Reset { bool &flag; ~Reset() { flag = false; } } reset{busy};

    auto *items = reinterpret_cast<Address *>(vec_addr);
    static thread_local std::vector<int> keys;
    try {
        keys.resize(static_cast<std::size_t>(count));
    } catch (...) {
        return 0;
    }

    bool const parallel = MTRuntime::Is_Render_Active() && !MTRuntime::In_Parallel_Region();
    bool const sorted = TryLayerSort(items, keys.data(), count, parallel, TryInlineSortY,
        [](int n, auto work) {
            MTRuntime::Parallel_For(n, 256, [&](int b, int e, int) { work(b, e); });
        });
    return sorted ? 0x00551A7F : 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTRevealArea1(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != reveal_area1_hook || !features.reveal_area1 || r->EBP != 0x0087F7E8) return 0;
    int const count = static_cast<int>(r->ESI);
    if (count <= 0) return 0x005678B7;
    int const sightrange = Read<int>(r->ESP, 0x5C);
    if (sightrange <= 0 || sightrange > 10 || count > 309) return 0;

    Address const spread_ptr = Read<Address>(r->ESP, 0x10);
    if (spread_ptr < 0x00ABD490 || ((spread_ptr - 0x00ABD490) & 3u) != 0) return 0;
    int const start_idx = static_cast<int>((spread_ptr - 0x00ABD490) >> 2);
    if (start_idx < 0 || start_idx + count > 309) return 0;

    int max_occ = 0;
    const SightRingEntry *ring = SightRingTable(max_occ);
    if (!ring) return 0;

    const auto *array_ptr = Read<const Address *>(r->EBP, 0x13C);
    int const array_len = Read<int>(r->EBP, 0x140);
    Address const rule = Read<Address>(0x008871E0);
    if (!array_ptr || array_len < 0x40000 || !rule) return 0;

    int const cell_x = Read<short>(r->ESP, 0x28);
    int const cell_y = Read<short>(r->ESP, 0x2A);
    int const hoff_x = Read<short>(r->ESP, 0x40);
    int const hoff_y = Read<short>(r->ESP, 0x42);
    int const cell_height = Read<int>(r->ESP, 0x24);
    int const play_w = Read<int>(r->EBP, 0xF4);
    int const play_h = Read<int>(r->EBP, 0xF8);
    Address const house = Read<Address>(r->ESP, 0x60);
    bool const edge = Read<unsigned char>(r->ESP, 0x64) != 0;
    bool const dont_map = Read<unsigned char>(r->ESP, 0x68) != 0;
    bool const unfog = Read<unsigned char>(r->ESP, 0x6C) != 0;
    bool const byheight = Read<unsigned char>(r->ESP, 0x70) != 0;
    bool const increase = Read<unsigned char>(r->ESP, 0x74) != 0;
    bool const check_height = byheight && (Read<unsigned char>(rule, 0x17EE) != 0);

    Address visible[309];
    int const hoff_mag = std::max(hoff_x < 0 ? -hoff_x : hoff_x, hoff_y < 0 ? -hoff_y : hoff_y);
    int const reach = sightrange + (check_height ? hoff_mag + max_occ : 0);
    static thread_local int prev_x = -4096, prev_y = -4096;
    int const dx_prev = cell_x >= prev_x ? (cell_x - prev_x) : (prev_x - cell_x);
    int const dy_prev = cell_y >= prev_y ? (cell_y - prev_y) : (prev_y - cell_y);
    prev_x = cell_x;
    prev_y = cell_y;
    bool const parallel = features.parallel_sight && count >= 309
        && (dx_prev > reach * 2 || dy_prev > reach * 2)
        && MTRuntime::Worker_Count() > 1 && !MTRuntime::In_Parallel_Region()
        && SightBoxReady(cell_x, cell_y, reach, array_ptr);
    if (parallel) {
        MTRuntime::Parallel_For(count, 64, [&](int b, int e, int) {
            for (int i = b; i < e; ++i) {
                const auto &ent = ring[start_idx + i];
                int const nx = cell_x + ent.dx;
                int const ny = cell_y + ent.dy;
                if (ent.req_sight > sightrange || !InRadarCell(nx, ny, play_w, play_h)) {
                    visible[i] = 0;
                    continue;
                }
                if (check_height) {
                    int const ox = nx - hoff_x + ent.occ_x;
                    int const oy = ny - hoff_y + ent.occ_y;
                    Address const occ_ptr = (ox >= 0 && ox < 512 && oy >= 0 && oy < 512)
                        ? array_ptr[(oy << 9) + ox] : 0;
                    if (!occ_ptr || Read<signed char>(occ_ptr, 0x11B) > cell_height + 3) {
                        visible[i] = 0;
                        continue;
                    }
                }
                visible[i] = array_ptr[(ny << 9) + nx];
            }
        });
    }

    using FogCellFn = void (__thiscall *)(Address, const CellWord *, Address);
    using RevealFogFn = bool (__thiscall *)(Address, const CellWord *, Address, int);
    using UnshroudFn = void (__thiscall *)(Address);

    for (int i = 0; i < count; ++i) {
        const auto &ent = ring[start_idx + i];
        int const nx = cell_x + ent.dx;
        int const ny = cell_y + ent.dy;
        Address cellptr = 0;
        if (parallel) {
            cellptr = visible[i];
            if (!cellptr) continue;
        } else {
            if (ent.req_sight > sightrange || !InRadarCell(nx, ny, play_w, play_h)) continue;
            cellptr = LookupCellSerial(array_ptr, nx, ny);
            if (check_height) {
                int const ox = nx - hoff_x + ent.occ_x;
                int const oy = ny - hoff_y + ent.occ_y;
                Address const occ_ptr = LookupCellSerial(array_ptr, ox, oy);
                if (Read<signed char>(occ_ptr, 0x11B) > cell_height + 3) continue;
            }
        }

        std::uint32_t f140 = Read<std::uint32_t>(cellptr, 0x140);
        f140 &= ~0x40u;
        Write(cellptr, f140, 0x140);

        std::uint32_t const f12c = Read<std::uint32_t>(cellptr, 0x12C);
        if (unfog) {
            if (!(f12c & 0x08u) || (f140 & 0x03u) == 0x03u) continue;
        } else if (dont_map || (((f12c & 0x18u) == 0x18u) && ((f140 & 0x03u) == 0x03u))) {
            continue;
        }

        if (edge) {
            int const cx = Read<short>(cellptr, 0x24);
            int const cy = Read<short>(cellptr, 0x26);
            if ((cx == 7 && cy == play_w + 5) || (cx == 13 && cy == play_w + 11)
                || (cx == play_h + 13 && cy == play_w + play_h - 15)) {
                continue;
            }
        }

        CellWord const newcell{static_cast<short>(nx), static_cast<short>(ny)};
        if (unfog) {
            reinterpret_cast<FogCellFn>(0x004A9DD0)(0x0087F7E8, &newcell, house);
        } else if (increase) {
            reinterpret_cast<RevealFogFn>(0x00653830)(0x0087F7E8, &newcell, house, 0);
        } else {
            reinterpret_cast<UnshroudFn>(0x004876F0)(cellptr);
        }
    }
    return 0x005678B7;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTRevealArea3(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != reveal_area3_hook || !features.reveal_area3) return 0;
    Address const map_self = Read<Address>(r->ESP, 0x10);
    if (map_self != 0x0087F7E8) return 0;
    int const count = Read<int>(r->ESP, 0x20);
    if (count <= 0) return 0x00567F5C;
    if (count > 369) return 0;

    Address const tactical = Read<Address>(0x00887324);
    Address const spread_ptr = r->EBP;
    if (!tactical || spread_ptr < 0x00ABD490 || ((spread_ptr - 0x00ABD490) & 3u) != 0) return 0;
    int const start_idx = static_cast<int>((spread_ptr - 0x00ABD490) >> 2);
    if (start_idx < 0 || start_idx + count > 369) return 0;

    const auto *array_ptr = Read<const Address *>(map_self, 0x13C);
    int const array_len = Read<int>(map_self, 0x140);
    int const center_x = static_cast<short>(r->ESI);
    int const center_y = static_cast<short>(r->EDI);
    if (!array_ptr || array_len < 0x40000 || !SightBoxReady(center_x, center_y, 12, array_ptr)) return 0;

    using CellShadowFn = char (__thiscall *)(Address, const CellWord *, int);
    using FlagCellFn = void (__thiscall *)(Address, Address);

    char shadows[369];
    bool const parallel = features.parallel_sight && count >= 121
        && MTRuntime::Worker_Count() > 1 && !MTRuntime::In_Parallel_Region();
    if (parallel) {
        MTRuntime::Parallel_For(count, 64, [&](int b, int e, int) {
            for (int i = b; i < e; ++i) {
                auto const off = Read<CellWord>(spread_ptr, static_cast<unsigned>(i * 4));
                CellWord const cell{static_cast<short>(center_x + off.x), static_cast<short>(center_y + off.y)};
                shadows[i] = reinterpret_cast<CellShadowFn>(0x006D8700)(tactical, &cell, 0);
            }
        });
    }

    for (int i = 0; i < count; ++i) {
        auto const off = Read<CellWord>(spread_ptr, static_cast<unsigned>(i * 4));
        CellWord const cell{static_cast<short>(center_x + off.x), static_cast<short>(center_y + off.y)};
        Address const cptr = array_ptr[(static_cast<int>(cell.y) << 9) + static_cast<int>(cell.x)];
        char const occ = parallel ? shadows[i]
            : reinterpret_cast<CellShadowFn>(0x006D8700)(tactical, &cell, 0);
        if (occ != Read<char>(cptr, 0x120)) {
            Write(cptr, occ, 0x120);
            Write<unsigned char>(cptr, 1, 0x138);
            reinterpret_cast<FlagCellFn>(0x006DA7D0)(Read<Address>(0x00887324), cptr);
        }
    }
    return 0x00567F5C;
}
