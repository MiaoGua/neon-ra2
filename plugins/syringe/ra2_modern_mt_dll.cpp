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
#include <initializer_list>
#include <utility>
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
    auto flag = [&](const wchar_t *name, bool fallback, const wchar_t *override_section = nullptr) {
        wchar_t mo_value[32]{}, md_value[32]{}, value[32]{};
        GetPrivateProfileStringW(section, name, L"", mo_value, 32, mo);
        GetPrivateProfileStringW(section, name, mo_value, md_value, 32, md);
        if (override_section) {
            wchar_t legacy[32]{};
            GetPrivateProfileStringW(section, name, md_value, legacy, 32, mt);
            GetPrivateProfileStringW(override_section, name, legacy, value, 32, mt);
        } else {
            GetPrivateProfileStringW(section, name, md_value, value, 32, mt);
        }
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
    s.enable_hunt_retention_fix = flag(L"EnableHuntRetentionFix", true, L"RA2ModernMT");
    s.smart_hunt_targeting = flag(L"EnableSmartHuntTargeting", true, L"RA2ModernMT");
    for (auto file : {mo, md, mt}) {
        s.workers = static_cast<int>(GetPrivateProfileIntW(section, L"WorkerThreads", s.workers, file));
        s.path_budget_us = static_cast<int>(GetPrivateProfileIntW(section, L"SmoothPathBudgetUs", s.path_budget_us, file));
        s.path_min_quota = static_cast<int>(GetPrivateProfileIntW(section, L"SmoothPathMinQuota", s.path_min_quota, file));
        s.wake_throttle = static_cast<int>(GetPrivateProfileIntW(section, L"WakeThrottle", s.wake_throttle, file));
    }
    s.wake_throttle = std::clamp(static_cast<int>(GetPrivateProfileIntW(
        L"RA2ModernMT", L"WakeThrottle", s.wake_throttle, mt)), 0, 2);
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

constexpr RetailPaths kNoRetailPaths{.smart_hunt_targeting = false, .wake_throttle = 0};

RetailPaths InspectMappedModule(Address mapped_base, std::uint64_t disk_size, const PluginSettings &settings) {
    if (!ValidMappedPe(mapped_base, disk_size, settings.allow_unknown)) return kNoRetailPaths;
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
static FastWakePool g_WakePool;
static CrossZoneReachCache g_CrossZoneCache;
static std::atomic<std::uint64_t> g_MapTopologyEpoch{1};
static thread_local HierPathCache g_HierCache;
static thread_local HierMinHeap g_HierHeap;
static thread_local RegularPathScratch g_RegularScratch;
static thread_local FlowFieldCache g_FlowField;
static thread_local DriveStallTracker g_DriveStall;
static thread_local LongRouteCache g_RouteCache;
static thread_local AIUnstuckTracker g_AIUnstuck;
static thread_local FootUnstuckTracker g_FootUnstuck;
static thread_local GroundFrameCache g_GroundCache;
static thread_local std::vector<HuntCandidate> g_HuntCandidates;
static thread_local TargetLockTable g_TargetLocks;
static thread_local GroundTileCache g_TileCache;
static thread_local int g_TileCacheLastFrame = -1;
static thread_local bool g_GroundBusy = false;
static thread_local bool g_AllowLandTargeting2 = false;
static bool g_LandTargeting2Patched = false;
static thread_local ParallelBlitQueue g_BlitQueue;
static thread_local VoxelSurfaceDirtyTracker g_VoxelDirty;
static VoxelSurfacePendingLayers g_VoxelPending;
static bool g_VoxelMissGuard = false;
static bool g_LocoEnterNoopOk = false;
static bool g_SortYObjOk = false, g_SortYAnimOk = false, g_SortYBldgOk = false;
static bool g_SortYFastUnit = false, g_SortYFastInf = false, g_SortYFastAir = false, g_SortYFastAnim = false;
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

void MaterializePendingVoxels() {
    auto &surface = g_VoxelPending;
    if (!surface.active) return;
    if (surface.deferred_zero && !surface.backing_is_zero) {
        auto const bytes = std::size_t(surface.w) * surface.h;
        if (CpuHasAvx2()) Avx2FillBytes(surface.buf, bytes, 0);
        else std::memset(surface.buf, 0, bytes);
    }
    g_VoxelDirty.BeginZeroClear(surface.buf, surface.w, surface.h);
    for (int i = 0; i < surface.count; ++i) {
        auto const &layer = surface.layers[i];
        VoxelPoseCache::BlitView(surface.buf, surface.w, layer);
        g_VoxelDirty.Expand(surface.buf, surface.w, surface.h, layer.drawn_box);
    }
    surface.Reset();
}

void __cdecl FlushPendingVoxelForRender() {
    MaterializePendingVoxels();
    g_VoxelDirty.Invalidate();
}

__declspec(naked) void __cdecl FastRenderVoxelMissThunk() {
    __asm {
        push ecx
        push edx
        call FlushPendingVoxelForRender
        pop edx
        pop ecx
        mov eax, 00706ED0h
        jmp eax
    }
}

void PrepareVoxelBuffers(const unsigned char *dst, const unsigned char *src = nullptr) {
    if (g_VoxelPending.Contains(dst) || g_VoxelPending.Contains(src)) MaterializePendingVoxels();
    if (g_VoxelDirty.Contains(dst)) g_VoxelDirty.Invalidate();
}

void PrepareVoxelSurfaces(Address dst, Address src = 0) {
    if (!g_VoxelDirty.valid && !g_VoxelPending.active) return;
    auto buffer = [](Address surf) -> const unsigned char * {
        if (!surf) return nullptr;
        Address const vt = Read<Address>(surf);
        if (vt != 0x007E2070u && vt != 0x007E85D4u) return nullptr;
        return Read<const unsigned char *>(surf, 0x14u);
    };
    PrepareVoxelBuffers(buffer(dst), g_VoxelPending.active ? buffer(src) : nullptr);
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

struct LandTargeting2Guard {
    bool const previous;
    explicit LandTargeting2Guard(bool allow) : previous(std::exchange(g_AllowLandTargeting2, allow)) {}
    ~LandTargeting2Guard() { g_AllowLandTargeting2 = previous; }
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

bool PatchInlineCode(Address site, const std::uint8_t *bytes, std::size_t len) {
    auto *code = reinterpret_cast<void *>(site);
    DWORD old{}, ignored{};
    if (!VirtualProtect(code, len, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(code, bytes, len);
    VirtualProtect(code, len, old, &ignored);
    return FlushInstructionCache(GetCurrentProcess(), code, len) != FALSE;
}

bool PatchRel32Jump(Address site, Address target) {
    std::uint8_t jump[5] = {0xE9};
    syringe_detail::Store32(jump + 1, target - (site + 5u));
    return PatchInlineCode(site, jump, sizeof(jump));
}

bool MatchesCallRel32(Address callsite, Address expected_target) {
    return IsExecCode(callsite, 5) && Read<std::uint8_t>(callsite) == 0xE8u
        && callsite + 5u + Read<std::int32_t>(callsite + 1u) == expected_target;
}

bool PatchCallRel32(Address callsite, Address expected_target, Address target) {
    if (!MatchesCallRel32(callsite, expected_target)) return false;
    std::uint8_t rel32[4];
    syringe_detail::Store32(rel32, target - (callsite + 5u));
    return PatchInlineCode(callsite + 1u, rel32, sizeof(rel32));
}

bool ReadableSpan(Address start, std::size_t size) {
    MEMORY_BASIC_INFORMATION region{};
    return VirtualQuery(reinterpret_cast<const void *>(start), &region, sizeof(region))
        && region.State == MEM_COMMIT && !(region.Protect & (PAGE_GUARD | PAGE_NOACCESS))
        && std::uint64_t(start) + size <= std::uint64_t(reinterpret_cast<Address>(region.BaseAddress)) + region.RegionSize;
}

std::uint32_t Fnv1aRanges(std::initializer_list<std::pair<Address, Address>> ranges) {
    std::uint32_t h = 0x811C9DC5u;
    for (auto const &[lo, hi] : ranges) {
        if (hi < lo || !ReadableSpan(lo, hi - lo)) return 0;
        h = Fnv1aSpan(reinterpret_cast<const std::uint8_t *>(lo), hi - lo, h);
    }
    return h;
}

std::uint32_t Fnv1aRangesMasked(std::initializer_list<std::pair<Address, Address>> ranges,
                                std::initializer_list<std::pair<Address, Address>> skips) {
    std::uint32_t h = 0x811C9DC5u;
    for (auto const &[lo, hi] : ranges) {
        if (hi < lo || !ReadableSpan(lo, hi - lo)) return 0;
        for (Address va = lo; va < hi; ++va) {
            if (std::ranges::any_of(skips, [va](auto s) { return s.first <= va && va < s.second; })) continue;
            h = (h ^ Read<std::uint8_t>(va)) * 0x01000193u;
        }
    }
    return h;
}

constexpr Address kAircraftVtable = 0x007E22A4u, kBuildingVtable = 0x007E3EBCu;
constexpr Address kInfantryVtable = 0x007EB058u, kUnitVtable = 0x007F5C70u;
constexpr Address kAnimVtable = 0x007E3354u;
constexpr Address kMap = 0x0087F7E8u;

bool RetailTechnoVtablesIntact() {
    auto const intact = [](Address vtbl, Address type) {
        return ReadableSpan(vtbl, 0x8Cu) && Read<Address>(vtbl + 0x3Cu) == 0x006F9DC0u
            && Read<Address>(vtbl + 0x88u) == type;
    };
    return intact(kAircraftVtable, 0x0041C200u) && intact(kBuildingVtable, 0x00459EE0u)
        && intact(kInfantryVtable, 0x0051FAF0u) && intact(kUnitVtable, 0x00741490u);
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

void InstallWakeThrottlePatches();

void InstallFastSyringeTrampolines(const RetailPaths &paths) {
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
    if (paths.wake_throttle != 0) InstallWakeThrottlePatches();
}

using QueryType = Address (__thiscall *)(Address);

static bool g_GetWeaponDirect = false;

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
    if (!self || !cliprect || !fillrect || Read<Address>(self) != 0x007E2070u) {
        PrepareVoxelSurfaces(self);
        return retail(self, cliprect, fillrect, color);
    }

    int const w = Read<int>(self, 4), h = Read<int>(self, 8), bpp = Read<int>(self, 0x10);
    auto *buf = Read<unsigned char *>(self, 0x14);
    FlushIfPointer(buf);
    // Without a verified miss guard, retail rendering always sees the physical backing.
    bool const zero_clear = g_VoxelMissGuard && bpp == 1 && color == 0;
    if (bpp != 1 && bpp != 2) {
        PrepareVoxelBuffers(buf);
        return retail(self, cliprect, fillrect, color);
    }
    BoxRect rect{};
    if (!BSurfaceFillClip(w, h, *cliprect, *fillrect, rect)) return 0;
    if (!buf || w > INT32_MAX / bpp || std::uint64_t(w) * h * bpp > UINTPTR_MAX - reinterpret_cast<Address>(buf))
        return 0;

    BoxRect const orig_rect = rect;
    if (zero_clear && g_VoxelPending.TryDiscardCovered(buf, w, h, orig_rect)) {
        // Outside a pass, resolve only the deferred clear, never the discarded layers.
        if (!g_BlitQueue.Active()) MaterializePendingVoxels();
        return 1;
    }
    bool const full_clear = zero_clear && orig_rect.x == 0 && orig_rect.y == 0
        && orig_rect.width == w && orig_rect.height == h;
    if (full_clear && g_BlitQueue.Active() && !g_VoxelDirty.Matches(buf, w, h)) {
        if (g_VoxelPending.active && g_VoxelPending.buf != buf) MaterializePendingVoxels();
        g_VoxelPending.BeginDeferredClear(buf, w, h);
        g_VoxelDirty.Invalidate(buf);
        return 1;
    }
    if (g_VoxelPending.Contains(buf)) MaterializePendingVoxels();
    bool clears_dirty = false;
    if (zero_clear && g_VoxelDirty.Matches(buf, w, h)) {
        auto const dirty = g_VoxelDirty.DirtyBox();
        clears_dirty = !dirty.Valid() || orig_rect.Covers(dirty);
        if (clears_dirty) rect = dirty;
    } else if (g_VoxelDirty.Contains(buf)) {
        g_VoxelDirty.Invalidate();
    }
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
    bool const bootstrap = zero_clear && !clears_dirty && !full_clear && g_BlitQueue.Active()
        && !g_VoxelPending.active && w > 0 && h > 0 && std::uint64_t(w) * h <= 65536u
        && BytesAreAllZero(buf, w * h);
    if (bootstrap || (clears_dirty && g_BlitQueue.Active())) {
        if (g_VoxelPending.active) MaterializePendingVoxels();
        g_VoxelPending.BeginZeroBacking(buf, w, h);
        g_VoxelDirty.Invalidate(buf);
    } else if (full_clear || clears_dirty) {
        g_VoxelDirty.BeginZeroClear(buf, w, h);
    }
    return 1;
}

unsigned char __fastcall FastBSurfaceFillRect2(Address self, void *, const BoxRect *fillrect, int color) {
    if (!self || !fillrect || Read<Address>(self) != 0x007E2070u) {
        FlushIfTarget(self);
        PrepareVoxelSurfaces(self);
        using FillRectFn = unsigned char (__thiscall *)(Address, const BoxRect *, int);
        return reinterpret_cast<FillRectFn>(0x007BB020u)(self, fillrect, color);
    }
    BoxRect const full{0, 0, Read<int>(self, 4), Read<int>(self, 8)};
    return FastBSurfaceFillRect(self, nullptr, fillrect, &full, color);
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

constexpr int PackedCellIndex(std::int32_t packed) {
    return (packed >> 16) * 512 + static_cast<std::int16_t>(packed);
}

Address LookupCellPacked(Address map, std::int32_t packed) {
    auto const idx = static_cast<unsigned>(PackedCellIndex(packed));
    if (idx < 0x40000u) {
        auto const *arr = Read<const Address *>(map, 0x13Cu);
        if (arr && arr[idx]) return arr[idx];
    }
    Write(0x00ABDC74u, packed);
    return 0x00ABDC50u;
}

Address __fastcall FastMapCellByCell(Address map, void *, const CellWord *cell) {
    return LookupCellPacked(map, std::bit_cast<std::int32_t>(*cell));
}

int __fastcall FastCellGetHeight(Address cell, void *, const std::int32_t *pt) {
    int const lh = Read<int>(0x0089E7C0u);
    int const ch = static_cast<int>(Read<signed char>(cell, 0x11B));
    unsigned const ramp = Read<unsigned char>(cell, 0x11C);
    return ramp == 0u ? ch * lh : EvalCellHeight(ch, ramp, pt[0], pt[1], lh);
}

__forceinline int MapGetHeightGLInline(int x, int y) {
    int idx;
    if ((static_cast<std::uint32_t>(x) | static_cast<std::uint32_t>(y)) < 0x20000u) {
        idx = ((y >> 8) << 9) | (x >> 8);
    } else {
        idx = static_cast<int>((static_cast<unsigned>(y / 256) << 9) + static_cast<unsigned>(x / 256));
    }
    Address cell = 0;
    if (idx >= 0 && idx < Read<int>(0x0087F928u)) {
        auto const *arr = Read<const Address *>(0x0087F924u);
        if (arr) cell = arr[idx];
    }
    if (!cell) {
        Write<CellWord>(0x00ABDC74u, CellWord{static_cast<short>(x / 256), static_cast<short>(y / 256)});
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

HRESULT QueryLocoInterface(void *self, const std::uint32_t *riid, void **ppv, bool allow_piggy) {
    if (!ppv) return static_cast<HRESULT>(0x80004003u);
    void *out = nullptr;
    HRESULT const hr = MatchLocoInterfaceSse2(self, riid, allow_piggy, &out);
    *ppv = out;
    if (hr == S_OK) {
        reinterpret_cast<void (__stdcall *)(void *)>(Read<Address>(Read<Address>(reinterpret_cast<Address>(self)), 4))(self);
    }
    return hr;
}

HRESULT __stdcall FastLocoQI(void *self, const std::uint32_t *riid, void **ppv) {
    return QueryLocoInterface(self, riid, ppv, false);
}

HRESULT __stdcall FastPiggyLocoQI(void *self, const std::uint32_t *riid, void **ppv) {
    return QueryLocoInterface(self, riid, ppv, true);
}

constexpr std::int32_t PackCellCoords(std::int32_t cx, std::int32_t cy) {
    return static_cast<std::int32_t>(std::uint16_t(cx) | (std::uint32_t(std::uint16_t(cy)) << 16));
}

constexpr std::int32_t PackCoordsDiv256(std::int32_t raw_x, std::int32_t raw_y) {
    return PackCellCoords(raw_x / 256, raw_y / 256);
}

std::int32_t PackCoordsDiv256(Address obj) {
    return PackCoordsDiv256(Read<std::int32_t>(obj, 0x9Cu), Read<std::int32_t>(obj, 0xA0u));
}

constexpr std::int32_t AddCellOffsetPacked(std::int32_t base, std::uint32_t off) {
    auto const bits = static_cast<std::uint32_t>(base);
    auto const x = (bits + off) & 0xFFFFu;
    auto const y = (bits & 0xFFFF0000u) + (off & 0xFFFF0000u);
    return static_cast<std::int32_t>(x | y);
}

static_assert(PackCoordsDiv256(-255, 255) == 0);
static_assert(PackCoordsDiv256(-257, 256) == 0x0001FFFF);
static_assert(PackCoordsDiv256(256, -256) == -65535);
static_assert(PackedCellIndex(PackCellCoords(10, 2)) == 2 * 512 + 10);
static_assert(AddCellOffsetPacked(0x0001FFFF, 1u) == 0x00010000);
static_assert(AddCellOffsetPacked(0x00010001, 0xFFFFFFFFu) == 0);
static_assert(PackedCellIndex(0x01FF01FF) == 0x3FFFF && PackedCellIndex(0x02000000) == 0x40000);
static_assert(PackedCellIndex(0x0000FFFF) == -1 && PackedCellIndex(0x0001FFFF) == 511);

using QueryInt = int (__thiscall *)(Address);
using CombatDamage = int (__thiscall *)(Address, int);
using HumanPlayer = bool (__thiscall *)(Address);
using CanTarget = bool (__thiscall *)(Address, int, int, int, Address, int &, int, Address);
using QueryZoneFn = int (__thiscall *)(Address, const short *, int, bool);

std::uint8_t GroundRTTI(Address object) {
    switch (Read<Address>(object)) {
    case kUnitVtable: return 1;
    case kAircraftVtable: return 2;
    case kBuildingVtable: return 6;
    case kInfantryVtable: return 15;
    default: return 0;
    }
}

Address KnownTechnoType(Address object, Address vtbl) {
    switch (vtbl) {
    case kInfantryVtable: return Read<Address>(object, 0x6C0u);
    case kUnitVtable:
    case kAircraftVtable: return Read<Address>(object, 0x6C4u);
    case kBuildingVtable: return Read<Address>(object, 0x520u);
    default: return 0;
    }
}

bool AllowsFriendlyTargets(Address self, Address type, bool controlled, int what = -1) {
    if (controlled || Read<std::uint8_t>(self, 0x298u) || !type || Read<std::uint8_t>(type, 0x6C0u)) return true;
    if (reinterpret_cast<CombatDamage>(0x006F3970u)(self, -1) < 0) return true;
    return !reinterpret_cast<HumanPlayer>(0x0050B730u)(Read<Address>(self, 0x21Cu))
        && (what == -1 ? Method<QueryInt>(self, 0x2Cu)(self) : what) == 15
        && Read<std::uint8_t>(Read<Address>(self, 0x6C0u), 0xEC3u);
}

struct ThreatScanContext {
    Address self = 0;
    std::uint32_t scan = 0;
    int selfWhat = 0;
    Address selfType = 0, selfOwner = 0;
    int selfOwnerIdx = -1;
    std::uint32_t selfAlliesMask = 0;
    bool valid = false, canTargetAllies = true;

    static ThreatScanContext Build(Address s, std::uint32_t stamp) {
        ThreatScanContext ctx{s, stamp};
        ctx.selfWhat = GroundRTTI(s);
        if (!ctx.selfWhat) return ctx;
        ctx.selfType = KnownTechnoType(s, Read<Address>(s));
        ctx.selfOwner = Read<Address>(s, 0x21Cu);
        if (!ctx.selfType || !ctx.selfOwner) return ctx;
        ctx.selfOwnerIdx = Read<int>(ctx.selfOwner, 0x30u);
        if (static_cast<unsigned>(ctx.selfOwnerIdx) >= 32u) return ctx;
        ctx.selfAlliesMask = Read<std::uint32_t>(ctx.selfOwner, 0x5788u) | (1u << ctx.selfOwnerIdx);
        ctx.canTargetAllies = AllowsFriendlyTargets(s, ctx.selfType, Read<Address>(s, 0x2BCu) != 0, ctx.selfWhat);
        ctx.valid = true;
        return ctx;
    }
};

// The four retail threat-scan call sites run on the main thread.
static ThreatScanContext g_ThreatCtx;

std::uint8_t __fastcall FastEvaluateCell(void *self, void *, std::int32_t method, std::int32_t mask,
                                         const short *cell_coord, std::int32_t max_range, void **out_cand,
                                         std::int32_t *out_val, std::int32_t zone) {
    *out_cand = nullptr;
    *out_val = 0;
    auto const retail = [&]() {
        using EvaluateCell = std::uint8_t (__thiscall *)(void *, int, int, const short *, int, void **, int *, int);
        return reinterpret_cast<EvaluateCell>(0x006F8960u)(self, method, mask, cell_coord, max_range, out_cand, out_val, zone);
    };
    auto const s = reinterpret_cast<Address>(self);
    auto const cell = LookupCellPacked(kMap, Read<std::int32_t>(reinterpret_cast<Address>(cell_coord)));
    Address enemy = Read<Address>(cell, 0xE8u);
    if (!enemy) enemy = Read<Address>(cell, 0xE4u);
    if (!enemy) return 0;

    auto &ctx = g_ThreatCtx;
    auto const stamp = Read<std::uint32_t>(0x00A8EC34u);
    if (ctx.self != s || ctx.scan != stamp) ctx = ThreatScanContext::Build(s, stamp);
    if (!ctx.valid || ctx.canTargetAllies || (method & 0x4000)) return retail();
    for (; enemy; enemy = Read<Address>(enemy, 0x30u)) {
        if (enemy == s) continue;
        if ((Read<std::uint8_t>(enemy, 0x14u) & 1u) == 0u) continue;
        if (!GroundRTTI(enemy)) return retail();
        Address const owner = Read<Address>(enemy, 0x21Cu);
        if (owner == ctx.selfOwner) continue;
        if (!owner) return retail();
        int const idx = Read<int>(owner, 0x30u);
        if (static_cast<unsigned>(idx) >= 32u) return retail();
        if (!(ctx.selfAlliesMask & (1u << idx))) break;
    }
    if (!enemy) return 0;
    if (zone != -1) {
        int const mzone = Read<int>(ctx.selfType, 0x5B4u);
        if (static_cast<unsigned>(mzone) >= 12u) return retail();
        if (reinterpret_cast<QueryZoneFn>(0x0056D230u)(kMap, cell_coord, mzone, true) != zone) return 0;
    }
    *out_cand = reinterpret_cast<void *>(enemy);
    return reinterpret_cast<CanTarget>(0x006F7CA0u)(s, method, mask, max_range, enemy, *out_val, -1, 0x00B0EA90u);
}

int __fastcall FastDvcIdAvx2(const void *self, void *, const std::uint32_t *p_item) {
    auto const vec = reinterpret_cast<Address>(self);
    int const count = Read<int>(vec, 0x10u);
    auto const *items = Read<const std::uint32_t *>(vec, 4u);
    if (count <= 0 || !items || !p_item) return -1;
    return Avx2FindPtr32(items, count, *p_item);
}

int __fastcall FastDvcIdSse2(const void *self, void *, const std::uint32_t *p_item) {
    auto const vec = reinterpret_cast<Address>(self);
    int const count = Read<int>(vec, 0x10u);
    auto const *items = Read<const std::uint32_t *>(vec, 4u);
    if (count <= 0 || !items || !p_item) return -1;
    return FastFindPtr32(items, count, *p_item);
}

void InstallDvcIdFastPaths() {
    static constexpr std::uint8_t kDvcIdSig[38] = {
        0x8B, 0x51, 0x10, 0x33, 0xC0, 0x56, 0x85, 0xD2, 0x7E, 0x15, 0x8B, 0x74, 0x24, 0x08, 0x8B, 0x49,
        0x04, 0x8B, 0x36, 0x39, 0x31, 0x74, 0x0B, 0x40, 0x83, 0xC1, 0x04, 0x3B, 0xC2, 0x7C, 0xF4, 0x83,
        0xC8, 0xFF, 0x5E, 0xC2, 0x04, 0x00
    };
    auto const target = reinterpret_cast<Address>(CpuHasAvx2() ? &FastDvcIdAvx2 : &FastDvcIdSse2);
    for (Address page = 0x007E1000u; page < 0x00812000u; page += 0x1000u) {
        if (!ReadableSpan(page, 0x1000u)) continue;
        for (Address slot = page; slot < page + 0x1000u; slot += 4u) {
            Address const fn = Read<Address>(slot);
            if (fn == 0x004E0550u || MatchesCode(fn, kDvcIdSig)) PatchVtableSlot(slot, fn, target);
        }
    }
}

std::int32_t TechnoCellPacked(void *self, Address fn1B8) {
    if (fn1B8 == 0x0041BEA0u) return PackCoordsDiv256(reinterpret_cast<Address>(self));
    short tmp[2];
    auto const *cell = reinterpret_cast<short *(__thiscall *)(void *, short *)>(fn1B8)(self, tmp);
    return Read<std::int32_t>(reinterpret_cast<Address>(cell));
}

std::uint8_t __fastcall FastTechno703B10(void *self, void *) {
    auto const s = reinterpret_cast<Address>(self);
    Address const fn1B8 = Read<Address>(Read<Address>(s), 0x1B8u);
    auto const base_packed = TechnoCellPacked(self, fn1B8);
    Address const c0 = LookupCellPacked(kMap, base_packed);
    if (!c0 || Read<std::uint8_t>(s, 0x8Cu) != 0) return 0;
    auto const neighbor = [base_packed](Address offset_va) {
        return LookupCellPacked(kMap, AddCellOffsetPacked(base_packed, Read<std::uint32_t>(offset_va)));
    };
    Address const c98 = neighbor(0x0089F698u), c88 = neighbor(0x0089F688u);
    Address const c90 = neighbor(0x0089F690u), cA0 = neighbor(0x0089F6A0u);
    return (Read<std::uint32_t>(c0, 0x140u) & 0x100u) != 0
        || (c98 && (Read<std::uint32_t>(c98, 0x140u) & 0x900u) == 0x900u)
        || (cA0 && (Read<std::uint32_t>(cA0, 0x140u) & 0x900u) == 0x100u)
        || (c90 && (Read<std::uint32_t>(c90, 0x140u) & 0x900u) == 0x100u)
        || (c88 && (Read<std::uint32_t>(c88, 0x140u) & 0x900u) == 0x900u);
}

std::int32_t __fastcall FastTechno704240(void *self, void *) {
    auto const s = reinterpret_cast<Address>(self);
    Address const fn1B8 = Read<Address>(Read<Address>(s), 0x1B8u);
    auto base_packed = TechnoCellPacked(self, fn1B8);
    Address const c0 = LookupCellPacked(kMap, base_packed);
    if (!c0 || Read<std::uint8_t>(s, 0x8Cu) != 0) return 0;
    if (fn1B8 != 0x0041BEA0u) base_packed = TechnoCellPacked(self, fn1B8);
    auto const off94 = Read<std::uint32_t>(0x0089F694u);
    Address const c1 = LookupCellPacked(kMap, AddCellOffsetPacked(base_packed, off94));
    if (!c1) return 0;
    int const base_lvl = Read<std::int8_t>(c0, 0x11Bu);
    int const res = Read<std::int8_t>(c1, 0x11Bu) - base_lvl >= 4 ? 2 : 0;
    Address const c2 = LookupCellPacked(kMap, AddCellOffsetPacked(Read<std::int32_t>(c1, 0x24u), off94));
    if (c2 && Read<std::int8_t>(c2, 0x11Bu) - base_lvl >= 4) return 1;
    return res;
}

std::int32_t __fastcall FastCombatDamage(void *self, void *, std::int32_t wpn_idx) {
    auto const s = reinterpret_cast<Address>(self);
    Address const vtbl = Read<Address>(s);
    Address self_type = KnownTechnoType(s, vtbl);
    if (!self_type) self_type = Method<QueryType>(s, 0x84u)(s);
    auto const lookup_weapon = [s, vtbl](int idx) {
        if (g_GetWeaponDirect && (vtbl == kInfantryVtable || vtbl == kUnitVtable || vtbl == kAircraftVtable)
            && Read<Address>(vtbl + 0x3F8u) == 0x0070E140u) return FastTechnoGetWeapon(s, nullptr, idx);
        return Method<Address (__thiscall *)(Address, int)>(s, 0x3F8u)(s, idx);
    };
    auto const dmg_of = [](Address ws) -> std::int32_t {
        if (!ws) return 0;
        Address const wt = Read<Address>(ws);
        return wt ? Read<std::int32_t>(wt, 0xA4u) + Read<std::int32_t>(wt, 0x98u) : 0;
    };
    if (wpn_idx != -1) return dmg_of(lookup_weapon(wpn_idx));
    if (self_type && Read<std::int32_t>(self_type, 0x808u) > 0 && Read<std::uint8_t>(self_type, 0xCD5u) == 0)
        return dmg_of(lookup_weapon(Read<std::int32_t>(s, 0x138u)));

    int sum = 0, cnt = 0;
    for (int i = 0; i < 2; ++i) {
        Address const ws = lookup_weapon(i);
        if (ws && Read<Address>(ws)) {
            sum += dmg_of(ws);
            ++cnt;
        }
    }
    return cnt == 2 ? sum / 2 : (cnt == 1 ? sum : 0);
}

int __fastcall FastTeamRecruit(void *team_ptr, void *, int type_idx) {
    Address const team = reinterpret_cast<Address>(team_ptr);
    if (!team) return 0;
    Address const team_type = Read<Address>(team, 0x24u);
    if (!team_type) return 0;
    Address const task_force = Read<Address>(team_type, 0xE4u);
    if (!task_force) return 0;

    std::int32_t center[3], tmp[3];
    Address const zone = Read<Address>(team, 0x34u);
    auto const *src = zone ? Method<const std::int32_t *(__thiscall *)(Address, std::int32_t *)>(zone, 0x48u)(zone, tmp)
                           : reinterpret_cast<const std::int32_t *>(0x00B0E968u);
    std::memcpy(center, src, sizeof(center));
    auto const get_origin = reinterpret_cast<short *(__thiscall *)(Address, short *)>(0x006F18A0u);
    short cell[2];
    short *c = get_origin(team_type, cell);
    if (c[0] != Read<short>(0x00B0E948u) || c[1] != Read<short>(0x00B0E94Au)) {
        c = get_origin(team_type, cell);
        center[0] = (int(c[0]) << 8) + 0x80;
        center[1] = (int(c[1]) << 8) + 0x80;
        center[2] = 0;
    }

    int const num_entries = Read<int>(task_force, 0x9Cu);
    if (type_idx < 0 || type_idx >= num_entries) return 0;
    if (Read<int>(task_force, type_idx * 8u + 0xA4u) <= Read<int>(team, type_idx * 4u + 0x88u)) return 0;
    int const wanted_group = reinterpret_cast<QueryInt>(0x006F1870u)(team_type);
    Address const wanted_type = Read<Address>(task_force, type_idx * 8u + 0xA8u);
    if (!wanted_type) return 0;
    unsigned const switch_idx = static_cast<unsigned>(Method<QueryInt>(wanted_type, 0x2Cu)(wanted_type)) - 1u;
    if (switch_idx > 0x27u) return 0;
    unsigned const branch = Read<std::uint8_t>(0x006EAE38u + switch_idx);
    if (branch >= 3u) return 0;
    Address const items_va = branch == 0 ? 0x008B410Cu : (branch == 1 ? 0x00A8E394u : 0x00A83DECu);
    Address const count_va = branch == 0 ? 0x008B4118u : (branch == 1 ? 0x00A8E3A0u : 0x00A83DF8u);

    Address const team_owner = Read<Address>(team, 0x2Cu);
    int const team_priority = Read<int>(team_type, 0xB4u);
    auto const allow_other = Read<std::uint8_t>(team_type, 0xA8u);
    bool const recruitable_override = Read<std::uint8_t>(team_type, 0xA9u) != 0;
    bool const in_scenario_init = Read<int>(0x00A8E7ACu) != 0;
    auto const *slots = reinterpret_cast<const TaskForceSlot *>(task_force + 0xA4u);
    auto const *team_counts = reinterpret_cast<const std::int32_t *>(team + 0x88u);
    using CanRecruitFn = std::uint8_t (__thiscall *)(Address, Address, int *, std::uint8_t);
    auto const can_recruit = reinterpret_cast<CanRecruitFn>(0x006EA610u);
    Address best_unit = 0;
    int best_dist = -1;
    for (int i = 0; i < Read<int>(count_va); ++i) {
        Address const u = Read<const Address *>(items_va)[i];
        int const u_group = u ? Read<int>(u, 0x214u) : -1;
        if (wanted_group != -2 && u_group != wanted_group && !allow_other) continue;
        if (!u) continue;
        Address u_type = branch == 0 ? Read<Address>(u, 0x6C4u) : KnownTechnoType(u, Read<Address>(u));
        if (!u_type) u_type = Method<QueryType>(u, 0x88u)(u);
        Address const cur_team = Read<Address>(u, 0x5D4u);
        Address const cur_team_type = cur_team ? Read<Address>(cur_team, 0x24u) : 0;
        int const cur_pri = cur_team_type ? Read<int>(cur_team_type, 0xB4u) : INT32_MIN;
        Address const blocked = Read<Address>(u, 0x1CCu) | Read<Address>(u, 0x2E4u) | Read<Address>(u, 0x2B0u);
        if (!CanUnitPassRecruitPreFilter(Read<Address>(u, 0x21Cu), team_owner, branch == 0, u_type, wanted_type,
                cur_team, team, Read<std::uint8_t>(u, 0x90u) != 0, Read<int>(u, 0x6Cu), in_scenario_init,
                Read<std::uint8_t>(u, 0x81u) != 0, Read<std::uint8_t>(u, 0x421u) != 0, recruitable_override,
                cur_pri, team_priority, blocked, slots, team_counts, num_entries)) continue;

        int dist = FastDistance2DSquaredCoord(u, nullptr, center);
        if (u_group != wanted_group) dist = static_cast<int>(static_cast<std::uint32_t>(dist) + 0x3200u);
        if (best_dist == -1 || dist < best_dist) {
            int local_type_idx = type_idx;
            if (can_recruit(team, u, &local_type_idx, 0)) {
                best_unit = u;
                best_dist = dist;
            }
        }
    }
    if (!best_unit) return 0;

    Method<void (__thiscall *)(Address, int)>(best_unit, 0x3C8u)(best_unit, 0);
    using AddMemberFn = std::uint8_t (__thiscall *)(Address, Address, int);
    auto const add_member = reinterpret_cast<AddMemberFn>(0x006EA500u);
    add_member(team, best_unit, 0);
    if (branch == 0) {
        for (Address p = Read<Address>(best_unit, 0x118u); p;) {
            add_member(team, p, 0);
            p = Read<Address>(p, 0x30u);
            if (!p || !(Read<std::uint8_t>(p, 0x14u) & 4u)) break;
        }
    }
    return 1;
}

std::uint8_t __fastcall FastDriveStartOfMove(void *loco_ptr, void *, std::uint8_t *stop_proc,
                                             std::uint8_t retry, std::uint8_t force_straight);

bool __stdcall FastCheckLandTargeting2(Address attacker, Address target) {
    if (g_AllowLandTargeting2) return true;
    Address const ttype = Method<QueryType>(attacker, 0x84u)(attacker);
    if (ttype && Read<int>(ttype, 0x604u) == 2 && Method<bool (__thiscall *)(Address)>(target, 0x50u)(target)) {
        Address const cell = Method<Address (__thiscall *)(Address)>(target, 0x1BCu)(target);
        if (cell && Read<int>(cell, 0xECu) != 2) return false;
    }
    return true;
}

void __stdcall FastHuntNoTarget(Address foot);
Address __fastcall FastUnitApproachTarget(Address self, void *, std::uint8_t force);
Address __fastcall FastInfantryApproachTarget(Address self, void *, std::uint8_t force);
std::uint8_t __fastcall FastObjectCompareSortY(Address self, void *, Address other);

using PgiFn = void (__thiscall *)(void *, void *, std::uint8_t);
constexpr Address kInfantryPgi = 0x0051AA10u, kUnitPgi = 0x007446E0u;
constexpr Address kAircraftPgi = 0x0041B660u, kAnimPgi = 0x00425150u;

bool FootPgiMayReference(const void *self, Address dead_ptr, std::uint8_t removed, int leaf_kind) {
    if (!dead_ptr) return true;
    // The invalidated object remains alive throughout the broadcast.
    Address const dead_vtbl = Read<Address>(dead_ptr);
    if (dead_vtbl == kAnimVtable || dead_vtbl == 0x007EFB9Cu)
        return Avx2PgiMayReferenceFootAnim(self, dead_ptr);
    if (dead_vtbl == 0x007E46E4u) return Avx2PgiMayReferenceFootBullet(self, dead_ptr);
    return Avx2PgiMayReferenceFoot(self, dead_ptr, removed, leaf_kind);
}

void __fastcall FastInfantryPgi(void *self, void *, void *dead_ptr, std::uint8_t removed) {
    if (FootPgiMayReference(self, reinterpret_cast<Address>(dead_ptr), removed, 0))
        reinterpret_cast<PgiFn>(kInfantryPgi)(self, dead_ptr, removed);
}

void __fastcall FastUnitPgi(void *self, void *, void *dead_ptr, std::uint8_t removed) {
    if (FootPgiMayReference(self, reinterpret_cast<Address>(dead_ptr), removed, 1))
        reinterpret_cast<PgiFn>(kUnitPgi)(self, dead_ptr, removed);
}

void __fastcall FastAircraftPgi(void *self, void *, void *dead_ptr, std::uint8_t removed) {
    if (FootPgiMayReference(self, reinterpret_cast<Address>(dead_ptr), removed, 2))
        reinterpret_cast<PgiFn>(kAircraftPgi)(self, dead_ptr, removed);
}

void __fastcall FastAnimPgi(void *self, void *, void *dead_ptr, std::uint8_t removed) {
    if (Avx2PgiMayReferenceAnim(self, reinterpret_cast<Address>(dead_ptr)))
        reinterpret_cast<PgiFn>(kAnimPgi)(self, dead_ptr, removed);
}

struct PgiSlot {
    Address slot, original;
    decltype(&FastInfantryPgi) replacement;
};

constexpr PgiSlot kPgiSlots[] = {
    {0x007EB080u, kInfantryPgi, &FastInfantryPgi},
    {0x007F5C98u, kUnitPgi, &FastUnitPgi},
    {0x007E22CCu, kAircraftPgi, &FastAircraftPgi},
    {0x007E337Cu, kAnimPgi, &FastAnimPgi}
};

bool ValidatePgiIntegrity() {
    for (auto const &p : kPgiSlots) {
        if (!ReadableSpan(p.slot, sizeof(Address)) || Read<Address>(p.slot) != p.original) return false;
    }
    for (Address vtbl : {kInfantryVtable, kUnitVtable, kAircraftVtable}) {
        if (!ReadableSpan(vtbl + 0xC4u, sizeof(Address)) || Read<Address>(vtbl, 0xC4u) != 0x0041C010u) return false;
    }
    static constexpr std::uint8_t is_disguised[] = {0x8A, 0x81, 0xD8, 0x01, 0x00, 0x00, 0xC3};
    if (!MatchesCode(0x0041C010u, is_disguised)) return false;

    // Exclude only the five Ares 3.0 hook spans in Techno and Foot.
    return Fnv1aRangesMasked({
        {0x005F5230u, 0x005F527Du}, {0x0065AAC0u, 0x0065AB0Bu},
        {0x007077C0u, 0x00707CAEu}, {0x004D9960u, 0x004D9BF5u},
        {0x0051AA10u, 0x0051AA3Au}, {0x007446E0u, 0x00744718u},
        {0x0041B660u, 0x0041B698u}, {0x00425150u, 0x004251E7u}
    }, {
        {0x00707A47u, 0x00707A47u + 10u}, {0x00707B09u, 0x00707B09u + 6u},
        {0x00707B19u, 0x00707B19u + 6u}, {0x004D99AAu, 0x004D99AAu + 6u},
        {0x004D9A83u, 0x004D9A83u + 6u}
    }) == 0xC293EED3u;
}

enum class SortYKind { Unknown, Object, Animation, Building };

SortYKind InspectSortYVtable(Address vt) {
    if (vt < 0x7E1608u || vt > 0x811074u - 0xC0u) return SortYKind::Unknown;
    Address const sort_fn = Read<Address>(vt, 0xB8u);
    Address const render_fn = Read<Address>(vt, 0xACu);
    Address const center_fn = Read<Address>(vt, 0x48u);
    if (g_SortYObjOk && sort_fn == 0x5F6BD0u && render_fn == 0x41BE00u && center_fn == 0x5F65A0u)
        return SortYKind::Object;
    if (g_SortYAnimOk && sort_fn == 0x422BC0u && render_fn == 0x41BE00u && center_fn == 0x422BE0u)
        return SortYKind::Animation;
    if (g_SortYBldgOk && sort_fn == 0x449410u && render_fn == 0x459EF0u) return SortYKind::Building;
    return SortYKind::Unknown;
}

void InstallDirectFastPaths(const RetailPaths &paths) {
    auto const sort = InspectSortY([](Address begin, Address end) { return CodeHash(begin, end); });
    g_SortYObjOk = sort.object;
    g_SortYAnimOk = sort.animation;
    g_SortYBldgOk = sort.building;
    auto const verified = [](Address vt, SortYKind kind) {
        return ReadableSpan(vt, 0xBCu) && InspectSortYVtable(vt) == kind;
    };
    g_SortYFastUnit = verified(kUnitVtable, SortYKind::Object);
    g_SortYFastInf = verified(kInfantryVtable, SortYKind::Object);
    g_SortYFastAir = verified(kAircraftVtable, SortYKind::Object);
    g_SortYFastAnim = verified(kAnimVtable, SortYKind::Animation);
    if (paths.fast_syringe_hooks && CpuHasAvx2() && ValidatePgiIntegrity()) {
        for (auto const &p : kPgiSlots)
            PatchVtableSlot(p.slot, p.original, reinterpret_cast<Address>(p.replacement));
    }
    bool const fast_math_untouched = paths.fast_syringe_hooks && Fnv1aRanges({
        {0x007C5F00u, 0x007C5F3Du}, {0x004CAC40u, 0x004CACAEu}, {0x0055A9B0u, 0x0055AA54u},
        {0x0075C7F0u, 0x0075C84Du}, {0x004AF720u, 0x004AF77Du}
    }) == 0x5DEABED5u;
    bool const fast_cell_untouched = paths.fast_syringe_hooks && Fnv1aRanges({
        {0x00565730u, 0x00565798u}, {0x005657A0u, 0x005657D8u}, {0x0041BEA0u, 0x0041BEDDu},
        {0x00703B10u, 0x00703CB7u}, {0x00704240u, 0x00704343u}
    }) == 0xB7360AEDu;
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
        static constexpr std::uint8_t compare_sort_y[] = {
            0x56, 0x8B, 0xF1, 0x8B, 0x4C, 0x24, 0x08, 0x57, 0x8B, 0x01, 0xFF, 0x90, 0xB8, 0x00, 0x00, 0x00
        };
        if ((paths.fast_sort_y || g_SortYObjOk || g_SortYAnimOk || g_SortYBldgOk)
            && MatchesCode(0x005F6220u, compare_sort_y))
            PatchRel32Jump(0x005F6220u, reinterpret_cast<Address>(&FastObjectCompareSortY));

        if (MatchesCode(0x0070E140u, get_weapon))
            g_GetWeaponDirect = PatchRel32Jump(0x0070E140u, reinterpret_cast<Address>(&FastTechnoGetWeapon));

        static constexpr std::uint8_t combat_damage[] = {
            0x53, 0x8B, 0x5C, 0x24, 0x08, 0x56, 0x57, 0x33, 0xFF, 0x83, 0xFB, 0xFF, 0x8B, 0xF1
        };
        if (MatchesCode(0x006F3970u, combat_damage) && RetailTechnoVtablesIntact())
            PatchRel32Jump(0x006F3970u, reinterpret_cast<Address>(&FastCombatDamage));
        if (Fnv1aRanges({
            {0x006EAA90u, 0x006EAE60u}, {0x006EA610u, 0x006EA862u},
            {0x006EA500u, 0x006EA5D0u}, {0x006F1870u, 0x006F18D9u}
        }) == 0x5572827Eu && RetailTechnoVtablesIntact())
            PatchCallRel32(0x006E9281u, 0x006EAA90u, reinterpret_cast<Address>(&FastTeamRecruit));

        static constexpr std::uint8_t ftol[] = {
            0x83, 0xEC, 0x0C, 0xD9, 0x3C, 0x24, 0x8D, 0x44, 0x24, 0x04, 0x8B, 0x14, 0x24, 0x81, 0xE2, 0xFF
        };
        if (CpuHasSse3() && MatchesCode(0x007C5F00u, ftol)
            && (Read<std::uint32_t>(0x00822D80u) & 0x0C00u) == 0x0C00u) {
            std::uint8_t buf[17];
            auto const len = EmitFtolSse3(buf);
            PatchInlineCode(0x007C5F00u, buf, len);
        }

        if (fast_math_untouched) {
            PatchRel32Jump(0x0055A9B0u, reinterpret_cast<Address>(&FastLocoQI));
            PatchRel32Jump(0x0075C7F0u, reinterpret_cast<Address>(&FastPiggyLocoQI));
            PatchRel32Jump(0x004AF720u, reinterpret_cast<Address>(&FastPiggyLocoQI));
        }

        static constexpr std::uint8_t is_elite[] = {
            0xD9, 0x01, 0xD8, 0x1D, 0xB4, 0x37, 0x7E, 0x00, 0xDF, 0xE0, 0xF6, 0xC4,
            0x01, 0x75, 0x06, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3, 0x33, 0xC0, 0xC3
        };
        static constexpr std::uint8_t elite_bits[] = {
            0x8B, 0x01, 0x2D, 0x00, 0x00, 0x00, 0x40, 0x3D, 0x00, 0x00, 0x80, 0x3F,
            0x0F, 0x96, 0xC0, 0x0F, 0xB6, 0xC0, 0xC3
        };
        static_assert(sizeof(is_elite) == 24 && sizeof(elite_bits) == 19);
        if (MatchesCode(0x00750010u, is_elite) && Read<std::uint32_t>(0x007E37B4u) == 0x40000000u)
            PatchInlineCode(0x00750010u, elite_bits, sizeof(elite_bits));

        static constexpr std::uint8_t cell_height[] = {
            0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC, 0x0C, 0xA0, 0x70, 0xE7, 0x89, 0x00, 0x56, 0xA8
        };
        static constexpr std::uint8_t map_height_gl[] = {
            0x83, 0xEC, 0x08, 0x8B, 0x4C, 0x24, 0x0C, 0x56, 0x8B, 0x01, 0x8B, 0x51, 0x04, 0x89, 0x44, 0x24
        };
        static constexpr std::uint8_t object_height[] = {
            0x83, 0xEC, 0x0C, 0x56, 0x8B, 0xF1, 0x8D, 0x86, 0x9C, 0x00, 0x00, 0x00, 0x8B, 0x8E, 0x9C, 0x00
        };
        if (MatchesCode(0x0047B3A0u, cell_height) && IsExecCode(0x0047B3A0u, 31)) {
            std::uint8_t buf[31];
            auto const len = EmitCellGetHeightInPlace(buf, 0x0047B3A0u, reinterpret_cast<Address>(&FastCellGetHeight));
            PatchInlineCode(0x0047B3A0u, buf, len);
        }
        if (MatchesCode(0x00578080u, map_height_gl))
            PatchRel32Jump(0x00578080u, reinterpret_cast<Address>(&FastMapGetHeightGL));
        if (MatchesCode(0x005F5F40u, object_height) && IsExecCode(0x005F5F40u, 82)) {
            std::uint8_t buf[82];
            auto const len = EmitObjectGetHeightInPlace(buf, 0x005F5F40u, reinterpret_cast<Address>(&FastObjectGetHeight));
            PatchInlineCode(0x005F5F40u, buf, len);
        }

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
        if (MatchesCode(0x004CAC40u, math_sqrt) && IsExecCode(0x004CAC40u, 110)
            && Read<std::uint32_t>(0x004CAC9Cu) == 0x008650BCu) {
            std::uint8_t buf[105];
            auto const len = EmitFastSqrtInPlace(buf, 0x004CAC40u, reinterpret_cast<Address>(&FastSqrtHook));
            PatchInlineCode(0x004CAC40u, buf, len);
        }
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
        if (MatchesCode(0x005657A0u, map_by_cell) && IsExecCode(0x005657A0u, 56)
            && CodeHash(0x005657A0u, 0x005657D8u) == 0x636B2071u) {
            std::uint8_t buf[56];
            auto const len = EmitMapCellByCellInPlace(buf, 0x005657A0u, reinterpret_cast<Address>(&FastMapCellByCell));
            PatchInlineCode(0x005657A0u, buf, len);
        }
        if (fast_cell_untouched && IsExecCode(0x0041BEA0u, 61)) {
            std::uint8_t buf[61];
            auto const len = EmitObjectGetMapCoordsInPlace(buf);
            PatchInlineCode(0x0041BEA0u, buf, len);
            PatchRel32Jump(0x00703B10u, reinterpret_cast<Address>(&FastTechno703B10));
            PatchRel32Jump(0x00704240u, reinterpret_cast<Address>(&FastTechno704240));
        }
    }
    if (paths.targeting || paths.fast_syringe_hooks) {
        static constexpr std::uint8_t eval_cell[] = {0x8B, 0x44, 0x24, 0x14, 0x53};
        static constexpr Address kEvalCellCalls[4] = {0x006F9440u, 0x006F95EDu, 0x006F97CEu, 0x006F9982u};
        if (MatchesCode(0x006F8960u, eval_cell) && RetailTechnoVtablesIntact()
            && std::ranges::all_of(kEvalCellCalls, [](Address cs) { return MatchesCallRel32(cs, 0x006F8960u); })) {
            for (Address cs : kEvalCellCalls)
                PatchCallRel32(cs, 0x006F8960u, reinterpret_cast<Address>(&FastEvaluateCell));
        }
    }
    if (paths.fast_syringe_hooks && paths.smart_hunt_targeting) {
        if (IsExecCode(0x006F7D55u, 51u) && Fnv1aRanges({{0x006F7D55u, 0x006F7D88u}}) == 0x44726479u) {
            auto const code = LandTargeting2Trampoline(0x006F7D55u, 0x006F7D88u, 0x006F894Fu,
                                                       reinterpret_cast<Address>(&FastCheckLandTargeting2));
            g_LandTargeting2Patched = PatchInlineCode(0x006F7D55u, code.data(), code.size());
        }
        if (IsExecCode(0x004D54EEu, 148u) && Fnv1aRanges({{0x004D54EEu, 0x004D5582u}}) == 0x33C820D8u) {
            auto const code = HuntNoTargetTrampoline(0x004D54EEu, 0x004D5582u,
                                                     reinterpret_cast<Address>(&FastHuntNoTarget));
            PatchInlineCode(0x004D54EEu, code.data(), code.size());
        }
    }
    if (paths.smart_hunt_targeting && RetailTechnoVtablesIntact()) {
        PatchVtableSlot(kUnitVtable + 0x53Cu, 0x007414E0u, reinterpret_cast<Address>(&FastUnitApproachTarget));
        PatchVtableSlot(kInfantryVtable + 0x53Cu, 0x00522340u, reinterpret_cast<Address>(&FastInfantryApproachTarget));
    }
    static constexpr std::uint8_t loco_enter[] = {0x33, 0xC0, 0xC2, 0x08, 0x00};
    static constexpr std::uint8_t foot_enter[] = {
        0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x74, 0x06, 0x00, 0x00, 0x85, 0xC0, 0x74, 0x36,
        0x8A, 0x44, 0x24, 0x18, 0x84, 0xC0, 0x74, 0x2E
    };
    g_LocoEnterNoopOk = MatchesCode(0x0055ABF0u, loco_enter) && MatchesCode(0x004D9C10u, foot_enter);
    if (paths.fast_regular_path && MatchesCallRel32(0x004B0647u, 0x004B2630u)
        && MatchesCallRel32(0x004B0A79u, 0x004B2630u) && RetailTechnoVtablesIntact()) {
        auto const target = reinterpret_cast<Address>(&FastDriveStartOfMove);
        PatchCallRel32(0x004B0647u, 0x004B2630u, target);
        PatchCallRel32(0x004B0A79u, 0x004B2630u, target);
    }
    if (paths.fast_vector_find) InstallDvcIdFastPaths();
    if ((paths.fast_blitters || paths.reveal_area1) && MatchesCode(0x006D8700u, cell_shadow))
        PatchRel32Jump(0x006D8700u, reinterpret_cast<Address>(&FastCellShadow));
    if (paths.voxel_cache) {
        static constexpr std::uint8_t render_voxel[] = {0x8B, 0x44, 0x24, 0x0C, 0x81, 0xEC, 0x2C, 0x01, 0x00, 0x00};
        g_VoxelMissGuard = MatchesCode(0x00706ED0u, render_voxel)
            && PatchCallRel32(0x007068BBu, 0x00706ED0u, reinterpret_cast<Address>(&FastRenderVoxelMissThunk));
    }
    if (paths.xsurface_fill) {
        PatchVtableSlot(0x007E2080u, 0x007BB050u, reinterpret_cast<Address>(&FastBSurfaceFillRect));
        PatchVtableSlot(0x007E2084u, 0x007BB020u, reinterpret_cast<Address>(&FastBSurfaceFillRect2));
    }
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
        if (image != retail_image_base) return kNoRetailPaths;
        wchar_t path[MAX_PATH];
        DWORD const length = GetModuleFileNameW(nullptr, path, MAX_PATH);
        WIN32_FILE_ATTRIBUTE_DATA file{};
        if (!length || length >= MAX_PATH || !GetFileAttributesExW(path, GetFileExInfoStandard, &file)) {
            return kNoRetailPaths;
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
            || paths.hunt_retention_fix || paths.smart_hunt_targeting) {
            HMODULE pinned{};
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(&MTSyringeHooks), &pinned)) {
                return kNoRetailPaths;
            }
            if (paths.fast_syringe_hooks) InstallFastSyringeTrampolines(paths);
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

struct WakeRenderSpec {
    Address shapefile, converter;
    int start, end_frame, rate, duration;
    int detail_level, translucency_detail_level, translucency;
    int y_draw_offset, z_adjust;
    bool use_normal_light, flat, translucent;
};

bool BuildWakeRenderSpec(Address wake_type, WakeRenderSpec &spec) {
    if (!wake_type || Read<Address>(wake_type) != 0x007E3608u) return false;
    // Wakes with gameplay effects, sound, chaining or variable timing keep the retail lifecycle.
    int const raw_rate = Read<int>(wake_type, 0x2B0u);
    if (raw_rate <= 0 || Read<double>(wake_type, 0x2A8u) != 0.0
        || Read<int>(wake_type, 0x2C4u) > 1 || Read<Address>(wake_type, 0x2C8u) != 0
        || Read<int>(wake_type, 0x2CCu) != -1 || Read<int>(wake_type, 0x2DCu) != 0
        || Read<int>(wake_type, 0x2E0u) != 0 || Read<int>(wake_type, 0x2E4u) != 0
        || Read<int>(wake_type, 0x2E8u) != 0 || Read<Address>(wake_type, 0x2F0u) != 0
        || Read<int>(wake_type, 0x2F8u) != -1 || Read<int>(wake_type, 0x2FCu) != -1
        || Read<Address>(wake_type, 0x300u) != 0 || Read<Address>(wake_type, 0x304u) != 0
        || Read<Address>(wake_type, 0x308u) != 0 || Read<Address>(wake_type, 0x330u) != 0
        || Read<Address>(wake_type, 0x338u) != 0 || Read<int>(wake_type, 0x33Cu) != 0
        || Read<int>(wake_type, 0x34Cu) != -1) return false;
    if (Read<std::uint32_t>(wake_type, 0x354u) || Read<std::uint32_t>(wake_type, 0x358u)
        || Read<std::uint8_t>(wake_type, 0x360u) || Read<std::uint32_t>(wake_type, 0x36Bu)
        || Read<std::uint32_t>(wake_type, 0x370u)) return false;
    int const layer = Read<int>(wake_type, 0x364u);
    if (layer < 0 || layer > 2) return false;

    Address const shp = Method<Address (__thiscall *)(Address)>(wake_type, 0x9Cu)(wake_type);
    if (!shp) return false;
    int const total_frames = Read<std::int16_t>(shp, 6u);
    int const start = Read<int>(wake_type, 0x2B4u);
    int end_frame = Read<int>(wake_type, 0x2C0u);
    if (end_frame == -1) end_frame = total_frames;
    if (start < 0 || end_frame <= 0 || std::int64_t(start) + end_frame > total_frames) return false;
    int const rate = Read<std::uint8_t>(wake_type, 0x362u)
        ? reinterpret_cast<int (__thiscall *)(Address, int)>(0x005FB2E0u)(0x00A8EB60u, raw_rate) : raw_rate;
    if (rate <= 0 || std::int64_t(end_frame) * rate > INT32_MAX) return false;

    Address converter = Read<Address>(0x0087F6C0u);
    if (Read<std::uint8_t>(wake_type, 0x361u)) {
        Address const schemes = Read<Address>(0x00B054D4u);
        Address const s0 = schemes ? Read<Address>(schemes) : 0;
        converter = s0 ? Read<Address>(s0, 0x30Cu) : 0;
    }
    if (!converter) return false;
    spec.shapefile = shp;
    spec.converter = converter;
    spec.start = start;
    spec.end_frame = end_frame;
    spec.rate = rate;
    spec.duration = WakeDurationFrames(end_frame, rate);
    spec.detail_level = Read<int>(wake_type, 0x2D4u);
    spec.translucency_detail_level = Read<int>(wake_type, 0x2D8u);
    spec.translucency = Read<int>(wake_type, 0x2ECu);
    spec.y_draw_offset = Read<int>(wake_type, 0x344u);
    spec.z_adjust = Read<int>(wake_type, 0x348u);
    spec.use_normal_light = Read<std::uint8_t>(wake_type, 0x35Du) != 0;
    spec.flat = Read<std::uint8_t>(wake_type, 0x369u) != 0;
    spec.translucent = Read<std::uint8_t>(wake_type, 0x36Au) != 0;
    return true;
}

void __stdcall FastTrySpawnWake(int interval, Address loco) {
    int const mode = OfflineAIGame() ? Features().wake_throttle : 0;
    if (mode >= 2) return;
    int const frame = Read<int>(0x00A8ED84u);
    Address const foot = loco ? Read<Address>(loco, 0x08u) : 0;
    if (!foot) return;
    if (mode == 0) {
        if ((frame % interval) != 0) return;
    } else if (!WakePhaseDue(frame, static_cast<std::uint32_t>(foot), interval)) return;

    if (interval == 8) {
        Address const ttype = Method<QueryType>(foot, 0x84u)(foot);
        if (!ttype || Read<std::uint8_t>(ttype, 0xD69u)) return;
    }
    if (Read<std::uint8_t>(foot, 0x8Cu)) return;
    Address const rule = Read<Address>(0x008871E0u);
    Address const wake = rule ? Read<Address>(rule, 0x94u) : 0;
    if (!wake) return;
    std::int32_t coord[3] = {Read<int>(foot, 0x9Cu), Read<int>(foot, 0xA0u), Read<int>(foot, 0xA4u)};
    Address const cell = Method<Address (__thiscall *)(Address)>(foot, 0x1BCu)(foot);
    if (!cell || Read<int>(cell, 0xECu) != 2) return;
    if (mode == 1) {
        static Address cached_wake = 0;
        static int cached_frame = -1;
        static bool cached_pure = false;
        if (cached_wake != wake || cached_frame != frame) {
            WakeRenderSpec spec;
            cached_pure = BuildWakeRenderSpec(wake, spec);
            cached_wake = wake;
            cached_frame = frame;
        }
        if (cached_pure) {
            g_WakePool.Push(coord[0], coord[1], coord[2], frame);
            return;
        }
    }
    Address const mem = reinterpret_cast<Address (__cdecl *)(std::size_t)>(0x007C8E17u)(0x1C8u);
    if (!mem) return;
    reinterpret_cast<Address (__thiscall *)(Address, Address, const std::int32_t *, int, int, int, int, int)>(
        0x00421EA0u)(mem, wake, coord, 0, 1, 0x600, 0, 0);
}

void DrawFastWakes() {
    if (g_WakePool.Empty()) return;
    int const cur_frame = Read<int>(0x00A8ED84u);
    Address const rule = Read<Address>(0x008871E0u);
    Address const wake = rule ? Read<Address>(rule, 0x94u) : 0;
    WakeRenderSpec spec;
    if (!wake || !OfflineAIGame() || Features().wake_throttle != 1 || !BuildWakeRenderSpec(wake, spec)) {
        g_WakePool.Clear();
        return;
    }
    g_WakePool.PruneExpired(cur_frame, spec.duration);
    if (g_WakePool.Empty()) return;
    int const detail_level = Read<int>(0x00A8EB78u);
    if (spec.detail_level > detail_level) return;
    if (spec.detail_level > 1 && Read<unsigned>(0x00ABCD44u) < reinterpret_cast<unsigned (__cdecl *)()>(0x0055AF60u)())
        return;

    Address const surface = Read<Address>(0x00887314u), tac = Read<Address>(0x00887324u);
    int const view_w = Read<int>(0x00B0CE30u), view_h = Read<int>(0x00B0CE34u);
    if (!surface || !tac || view_w <= 0 || view_h <= 0) return;
    int const tac_x = Read<int>(tac, 0xB0u), tac_y = Read<int>(tac, 0xB4u);
    bool const allow_translucency = spec.translucency_detail_level <= detail_level;
    using DrawShapeFn = void (__fastcall *)(Address, Address, Address, int, const int *, Address, int, Address,
                                           int, int, int, int, Address, int, int, int);
    g_WakePool.ForEach([&](const WakeParticle &w) {
        int const stage = WakeStageAt(cur_frame - w.spawn_frame, spec.rate);
        if (stage < 0 || stage >= spec.end_frame) return;
        int const z_px = w.z ? reinterpret_cast<int (__fastcall *)(int)>(0x006D20E0u)(w.z) : 0;
        int px = 0, py = 0;
        if (!WakeProjectToScreen(w.x, w.y, z_px, tac_x, tac_y, view_w, view_h, px, py)) return;
        Address const cell = LookupCellPacked(kMap, PackCellCoords(w.x >> 8, w.y >> 8));
        if (!cell || cell == 0x00ABDC50u || reinterpret_cast<bool (__thiscall *)(Address)>(0x00487950u)(cell)) return;
        int const brightness = spec.use_normal_light ? 1000 : Read<std::int16_t>(cell, 0x10Au);
        int const flags = WakeTranslucencyFlags(stage, spec.end_frame, spec.translucent, spec.translucency,
                                                 allow_translucency);
        int pt[2] = {px, py + spec.y_draw_offset};
        int const z_adjust = spec.y_draw_offset + spec.z_adjust - z_px - (spec.flat ? 3 : 2);
        int const z_grad = spec.flat ? 0 : 2;
        reinterpret_cast<DrawShapeFn>(0x004AED70u)(surface, spec.converter, spec.shapefile, spec.start + stage,
            pt, 0x00886FA0u, flags, 0, z_adjust, z_grad, brightness, 0, 0, 0, 0, 0);
    });
}

void PatchWakeBlock(Address start, Address end, std::uint32_t expected_hash, std::uint8_t interval) {
    if (end <= start || !IsExecCode(start, end - start) || Fnv1aRanges({{start, end}}) != expected_hash) return;
    auto const code = WakeTrampoline(start, end, reinterpret_cast<Address>(&FastTrySpawnWake), interval);
    if (code.size() <= end - start) PatchInlineCode(start, code.data(), code.size());
}

void InstallWakeThrottlePatches() {
    PatchWakeBlock(0x004B079Du, 0x004B0828u, 0x8A20FDABu, 10u);
    PatchWakeBlock(0x00514A32u, 0x00514AC8u, 0x0CAD85FFu, 10u);
    PatchWakeBlock(0x0069FE4Au, 0x0069FEF0u, 0x93391B8Du, 8u);
}

bool IsHumanHouse(Address house) {
    return !house || reinterpret_cast<bool (__thiscall *)(Address)>(0x0050B730)(house);
}

void __stdcall FastHuntNoTarget(Address foot) {
    using AssignDestination = void (__thiscall *)(Address, Address, std::uint8_t);
    Address const house = Read<Address>(foot, 0x21Cu);
    bool const normal_ai = house && !IsHumanHouse(house) && Read<int>(0x00A8B238u) == 0;
    if (normal_ai) {
        Address const player = Read<Address>(0x00A83D4Cu);
        std::uint32_t const cell_val = Read<std::uint32_t>(0x008B3D88u);
        std::uint32_t out_cell = cell_val;
        if (player) {
            using GetBaseCenter = std::uint32_t *(__thiscall *)(Address, std::uint32_t *);
            reinterpret_cast<GetBaseCenter>(0x0050DEF0u)(player, &out_cell);
        }
        if (out_cell != cell_val) {
            if (Address const sm = Read<Address>(foot, 0x2D8u))
                reinterpret_cast<void (__thiscall *)(Address)>(0x006B0C80u)(sm);
            Address const cell_ptr = reinterpret_cast<Address (__thiscall *)(Address, const std::uint32_t *)>(
                0x005657A0u)(kMap, &out_cell);
            Method<AssignDestination>(foot, 0x480u)(foot, cell_ptr, 1);
            Method<void (__thiscall *)(Address, int, bool)>(foot, 0x1E8u)(foot, 2, true);
            return;
        }
    }

    if (OfflineAIGame() && Features().smart_hunt_targeting && !Read<Address>(foot, 0x2B4u)) {
        auto const rtti = GroundRTTI(foot);
        if (rtti == 1 || rtti == 15) {
            if (Read<Address>(foot, 0x5A4u) || Read<Address>(foot, 0x5A0u))
                Method<AssignDestination>(foot, 0x480u)(foot, 0, 1);
            // The locomotor can still be moving after NavCom has cleared.
            reinterpret_cast<bool (__thiscall *)(Address)>(0x004D55C0u)(foot);
        }
    }
    if (!normal_ai) Method<void (__thiscall *)(Address)>(foot, 0x478u)(foot);
}

int FootHouseId(Address foot) {
    Address const house = foot ? Read<Address>(foot, 0x21C) : 0;
    return house ? Read<int>(house, 0x30) : -1;
}

void SetPathDelay(Address foot, int frame, int delay) {
    Write<int>(foot, frame, 0x640u);
    Write<int>(foot, 0, 0x644u);
    Write<int>(foot, delay, 0x648u);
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
    SetPathDelay(foot, frame, delay);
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
            static_cast<std::uint8_t>(owner), rtti, flags,
            static_cast<std::int8_t>(std::clamp(Read<int>(object, 0xA4u) >> 6, -128, 127))};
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
    if (frame < g_WakePool.LastFrame() && OfflineAIGame()) g_WakePool.Clear();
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
    if (!ready) return 0;
    if (Features().smart_hunt_targeting && OfflineAIGame()) {
        g_CrossZoneCache.BeginSnapshot(frame);
        g_TargetLocks.BeginFrame();
        for (int i = 0; i < count; ++i) {
            auto const *entry = g_GroundCache.EntryAt(i);
            if (!entry) continue;
            Address const tar = Read<Address>(entry->object, 0x2B4u);
            if (tar) g_TargetLocks.Inc(entry->owner, tar);
        }
    }
    return vec;
}

Address AttackerWeaponType(Address attacker, int slot, bool direct) {
    Address const ws = direct ? FastTechnoGetWeapon(attacker, nullptr, slot)
                              : Method<Address (__thiscall *)(Address, int)>(attacker, 0x3F8u)(attacker, slot);
    return ws ? Read<Address>(ws) : 0;
}

bool WeaponIsAntiGround(Address weapon) {
    Address const bullet = weapon ? Read<Address>(weapon, 0xA0u) : 0;
    return bullet && Read<std::uint8_t>(bullet, 0x2A5u) != 0;
}

int WeaponRangeLeptons(Address weapon) {
    return weapon ? Read<int>(weapon, 0xB4u) : 0;
}

int AttackerWeaponRangeLeptons(Address attacker, Address ttype, bool *out_dual_ranges = nullptr) {
    if (out_dual_ranges) *out_dual_ranges = false;
    Address const vtbl = Read<Address>(attacker);
    bool const direct = g_GetWeaponDirect && (vtbl == kInfantryVtable || vtbl == kUnitVtable || vtbl == kAircraftVtable);
    bool const multi = ttype && !Read<std::uint8_t>(ttype, 0xCD5u)
        && reinterpret_cast<bool (__thiscall *)(Address)>(0x00717880u)(ttype);
    if (multi) {
        Address const active = AttackerWeaponType(attacker, Read<int>(attacker, 0x138u), direct);
        int const range = WeaponRangeLeptons(active);
        if (range > 0) return range;
    }

    Address const w0 = AttackerWeaponType(attacker, 0, direct);
    Address const w1 = AttackerWeaponType(attacker, 1, direct);
    int const r0 = WeaponRangeLeptons(w0), r1 = WeaponRangeLeptons(w1);
    int const g0 = (r0 > 0 && WeaponIsAntiGround(w0)) ? r0 : 0;
    int const g1 = (r1 > 0 && WeaponIsAntiGround(w1)) ? r1 : 0;
    if (g0 > 0 || g1 > 0) {
        if (out_dual_ranges) *out_dual_ranges = g0 > 0 && g1 > 0 && g0 != g1;
        return std::max(g0, g1);
    }
    if (r0 > 0 || r1 > 0) return std::max(r0, r1);
    return ttype ? Read<int>(ttype, 0x5B8u) : 0;
}

// A zero bound leaves weapon reach to the retail scorer.
int SafeSpiralRangeLeptons(Address attacker, Address ttype, int attacker_rtti) {
    if (!attacker || !ttype || (attacker_rtti != 1 && attacker_rtti != 15)) return 0;
    if (Read<Address>(attacker, 0x2E4u) || Read<std::uint8_t>(attacker, 0x82u)
        || Method<bool (__thiscall *)(Address)>(attacker, 0x400u)(attacker)
        || Read<std::uint8_t>(ttype, 0xCD5u)
        || reinterpret_cast<bool (__thiscall *)(Address)>(0x00717880u)(ttype)) return 0;

    Address const vtbl = Read<Address>(attacker);
    bool const direct = g_GetWeaponDirect && (vtbl == kUnitVtable || vtbl == kInfantryVtable)
        && Read<Address>(vtbl, 0x3F8u) == 0x0070E140u;
    Address const w0 = AttackerWeaponType(attacker, 0, direct);
    Address const w1 = AttackerWeaponType(attacker, 1, direct);
    int const r0 = WeaponRangeLeptons(w0), r1 = WeaponRangeLeptons(w1);
    if (r0 == -512 || r1 == -512) return 0;
    int const eff_range = w0 || w1 ? std::max(r0, r1) : Read<int>(ttype, 0x5B8u);
    if (eff_range <= 0) return 0;

    auto subject_to_elevation = [](Address weapon) {
        Address const bullet = weapon ? Read<Address>(weapon, 0xA0u) : 0;
        return bullet && Read<std::uint8_t>(bullet, 0x297u) != 0;
    };
    int elev_bonus = 0;
    if (subject_to_elevation(w0) || subject_to_elevation(w1)) {
        int const my_z = Read<int>(attacker, 0xA4u);
        int const min_z = g_GroundCache.MinZLowerBound();
        if (min_z == INT32_MIN) return 0;
        if (my_z > min_z + 64) {
            Address const rules = Read<Address>(0x008871E0u);
            if (!rules) return 0;
            int const lh = std::max(1, Read<int>(0x00B0EB34u));
            double const cap = std::max(0.0, Read<double>(rules, 0x1848u));
            if (std::int64_t(my_z) - min_z > INT32_MAX - lh || cap > (INT32_MAX >> 8)) return 0;
            int const max_dh = std::max(1, (my_z - min_z) / lh + 1);
            int const er = static_cast<int>(cap) << 8;
            int const ez = lh * max_dh;
            double const length = std::sqrt(double(er) * er + double(ez) * ez);
            if (length > INT32_MAX - 16) return 0;
            elev_bonus = static_cast<int>(length) + 16;
        }
    }
    // One extra cell covers snapping to the cell center.
    if (eff_range > INT32_MAX - elev_bonus - 256) return 0;
    return eff_range + elev_bonus + 256;
}

struct GroundZoneView {
    int zone_stride, zone_count;
    const std::uint16_t *cell_zones, *mzone_table;

    bool Load(int mzone) {
        zone_stride = Read<int>(kMap, 0xF4) + Read<int>(kMap, 0xF8) + 1;
        zone_count = Read<int>(kMap, 0x6C);
        cell_zones = Read<const std::uint16_t *>(kMap, 0x68);
        mzone_table = Read<const std::uint16_t *>(kMap, 0x18u + static_cast<unsigned>(mzone) * 4u);
        return zone_stride > 0 && zone_count > 0 && cell_zones && mzone_table;
    }

    __forceinline int LookupCell(int cx, int cy) const {
        if (cx < 0 || cy < 0 || cx >= zone_stride) return -1;
        int const idx = cy * zone_stride + cx;
        if (static_cast<unsigned>(idx) >= static_cast<unsigned>(zone_count)) return -1;
        return static_cast<int>(mzone_table[cell_zones[static_cast<std::size_t>(idx) * 2u + 1u]]);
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
        return reinterpret_cast<QueryZoneFn>(0x0056D230u)(kMap, cell, attacker_mzone, false);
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
        return AllowsFriendlyTargets(attacker, attacker_tclass, controlled);
    }

    std::optional<GroundRelations> Relations() const {
        auto house = Read<Address>(attacker, 0x21C);
        if (!house) return {};
        int id = Read<int>(house, 0x30);
        if (static_cast<unsigned>(id) >= 32) return {};
        return GroundRelations::For(id, Read<std::uint32_t>(house, 0x5788),
                                   (method & 0x4000) != 0, enemy_only, Read<int>(house, 0x5600));
    }

    bool EvaluateWithZone(Address object, int &val, int use_zone) const {
        return reinterpret_cast<CanTarget>(0x006F7CA0u)(attacker, method, mask, range, object, val, use_zone, coord);
    }

    bool Evaluate(Address object, int &val) const {
        return EvaluateWithZone(object, val, zone);
    }

    void Score(Address object) {
        int val = 0;
        if (Evaluate(object, val) && val > best.score) best = {object, val};
    }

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

template<bool Spiral>
unsigned ScanGroundFrameImpl(SyringeRegisters &r, GroundScan &scan, Address vec, int frame, int count,
                             int spiral_crange) {
    auto const relations = scan.Relations();
    if (!relations) return 0;
    bool const allows_friendly = scan.AllowsFriendly();
    auto const owners = relations->permitted & (allows_friendly ? ~0u : ~relations->allied);
    int const ax = Read<int>(scan.attacker, 0x9Cu), ay = Read<int>(scan.attacker, 0xA0u);
    int const cx = Spiral ? Read<short>(r.ESP, 0x58) : ax >> 8;
    int const cy = Spiral ? Read<short>(r.ESP, 0x5A) : ay >> 8;
    auto unchanged = [&] { return GroundScan::Count() == count && Read<Address>(technos, 4) == vec; };
    if (!unchanged()) {
        g_GroundCache.Invalidate();
        return 0;
    }
    int const attacker_rtti = GroundRTTI(scan.attacker);
    int const self_house_id = FootHouseId(scan.attacker);
    bool const offline = OfflineAIGame();
    // Allowed_Threats includes THREAT_BOATS for every anti-ground weapon, not just naval attacks.
    bool const smart_hunt = Features().smart_hunt_targeting && offline
        && !allows_friendly && (scan.method & 0x1FE40u) == 0
        && (attacker_rtti == 1 || attacker_rtti == 15)
        && static_cast<unsigned>(self_house_id) < 32u;
    Address const old_tar = smart_hunt ? Read<Address>(scan.attacker, 0x2B4u) : 0;
    auto finish = [&] {
        if (smart_hunt && scan.best.object && scan.best.object != old_tar) {
            if (old_tar) g_TargetLocks.Dec(self_house_id, old_tar);
            g_TargetLocks.Inc(self_house_id, scan.best.object);
        }
        if constexpr (Spiral) return scan.Finish();
        else return scan.Resume(r, count);
    };
    bool const check_buildings = (scan.mask & (1 << 6)) != 0 && (owners & g_GroundCache.BuildingOwners()) != 0;
    int safe_range = 0, box_radius = 0;
    if constexpr (Spiral) {
        if (scan.range > 0 && (attacker_rtti == 1 || attacker_rtti == 15)) safe_range = scan.range;
        else if (scan.range == 0) safe_range = SafeSpiralRangeLeptons(scan.attacker, scan.attacker_tclass, attacker_rtti);
        int const unit_radius = safe_range > 0 ? std::min(spiral_crange - 1, (safe_range >> 8) + 1) : spiral_crange - 1;
        box_radius = check_buildings ? spiral_crange + 6 : unit_radius;
        if (!g_GroundCache.HasAnyInCellBox(owners, cx, cy, box_radius)) return finish();
    }

    bool has_dual_ranges = false;
    int const wpn_range = smart_hunt
        ? AttackerWeaponRangeLeptons(scan.attacker, scan.attacker_tclass, &has_dual_ranges) : 0;
    bool const allow_cross_zone = smart_hunt && scan.check_zone && wpn_range > 0;
    // Without a spiral bound, allow three cells for elevation before checking exact reach.
    int const cross_2d_range = allow_cross_zone
        ? (safe_range > 0 ? safe_range : std::min(wpn_range, INT32_MAX - 768) + 768) : 0;
    int const building_range = std::min(cross_2d_range, INT32_MAX - 6 * 256) + 6 * 256;
    auto within_cross_range = [&](const GroundFrameEntry &e) {
        return !IsOutOfRange2DSafe(e.x, e.y, ax, ay, e.rtti == 6 ? building_range : cross_2d_range);
    };
    GroundZoneView zones{};
    bool const direct_zone = scan.check_zone && zones.Load(scan.attacker_mzone);
    if (smart_hunt && scan.check_zone && !direct_zone) return 0;
    int const approach_r_cells = allow_cross_zone
        ? std::clamp((wpn_range > 256 ? wpn_range - 192 : wpn_range) >> 8, 1, 16) : 0;
    int const lt = scan.attacker_tclass ? Read<int>(scan.attacker_tclass, 0x604u) : 0;
    Address w1 = 0;
    if (smart_hunt && lt == 2 && g_LandTargeting2Patched) {
        bool const direct = g_GetWeaponDirect && Method<Address>(scan.attacker, 0x3F8u) == 0x0070E140u;
        w1 = AttackerWeaponType(scan.attacker, 1, direct);
    }
    int const r1 = WeaponRangeLeptons(w1);
    bool const allow_lt2 = r1 > 0 && WeaponIsAntiGround(w1)
        && (Read<int>(scan.attacker, 0x2F4u) != 2 || Read<int>(scan.attacker, 0xACu) == 15);
    int const lt2_r_cells = allow_lt2 ? std::clamp((r1 > 256 ? r1 - 192 : r1) >> 8, 1, 16) : approach_r_cells;
    auto cross_zone_approachable = [&](const GroundFrameEntry &e) -> bool {
        int const r = lt2_r_cells + (e.rtti == 6 ? 2 : 0);
        return g_CrossZoneCache.Query(frame, e.index, scan.attacker_mzone, scan.zone, r, [&] {
            return HasZoneFiringCell(e.x >> 8, e.y >> 8, scan.zone, r,
                [&](int px, int py) { return zones.LookupCell(px, py); });
        });
    };
    auto same_zone = [&](const GroundFrameEntry &e) -> bool {
        if (!scan.check_zone) return true;
        if (e.flags & 1u) return scan.QueryRetailZone(e.x, e.y) == scan.zone;
        if (direct_zone) return zones.Lookup(e.x, e.y) == scan.zone;
        return g_GroundCache.CachedZone(scan.attacker_mzone, e.index, e.x, e.y,
            [&](int x, int y) { return scan.QueryRetailZone(x, y); }) == scan.zone;
    };
    bool best_in_range = false;
    int best_locks = 0;
    auto estimate = [&](const GroundFrameEntry &e, bool cross = false) {
        int dist_lep;
        if (std::abs(std::int64_t(e.x) - ax) < 16777216 && std::abs(std::int64_t(e.y) - ay) < 16777216) {
            float const dx = float(e.x - ax), dy = float(e.y - ay);
            dist_lep = _mm_cvttss_si32(_mm_sqrt_ss(_mm_set_ss(dx * dx + dy * dy)));
        } else {
            double const dx = double(e.x) - ax, dy = double(e.y) - ay;
            dist_lep = static_cast<int>(std::min(std::sqrt(dx * dx + dy * dy), double(INT32_MAX)));
        }
        int locks = g_TargetLocks.Count(self_house_id, e.object);
        if (e.object == old_tar && locks > 0) --locks;
        // Elevation and building footprints can put a shot beyond nominal center-to-center range.
        int const bound_range = cross ? std::max(wpn_range, dist_lep) : wpn_range;
        return HuntCandidate{e.index, dist_lep, locks, AdjustThreatScoreUpperBound(dist_lep, bound_range, locks, Spiral)};
    };

    bool const shortlist = smart_hunt;

    auto eligible = [&](const GroundFrameEntry &e, bool *out_cross = nullptr) {
        if (out_cross) *out_cross = false;
        if (e.object == scan.attacker) return false;
        if constexpr (Spiral) {
            int const dx = std::abs((e.x >> 8) - cx), dy = std::abs((e.y >> 8) - cy);
            if (e.rtti == 1 || e.rtti == 15) {
                if (dx >= spiral_crange || dy >= spiral_crange) return false;
                if (safe_range > 0 && IsOutOfRange2DSafe(e.x, e.y, ax, ay, safe_range)) return false;
            } else if (dx > box_radius || dy > box_radius) return false;
        }
        if (scan.check_rtti && e.rtti && ((1u << e.rtti) & static_cast<unsigned>(scan.mask)) == 0) return false;
        if (scan.require_discovered && e.rtti != 2 && (e.flags & 2u) == 0) return false;
        if constexpr (!Spiral) {
            if ((scan.method & 0x9000) != 0 && e.rtti != 6) return false;
        }
        if (scan.check_zone && (e.rtti == 1 || e.rtti == 15) && (e.flags & 1u) == 0) {
            if (same_zone(e)) return true;
            if (!allow_cross_zone) return false;
            if (within_cross_range(e)) {
                if (out_cross) *out_cross = true;
                return true;
            }
            return cross_zone_approachable(e);
        } else if (out_cross && e.rtti == 6 && allow_cross_zone && within_cross_range(e) && !same_zone(e)) {
            *out_cross = true;
        }
        return true;
    };
    auto current = [&](const GroundFrameEntry &e) {
        return unchanged() && Read<Address>(vec, static_cast<unsigned>(e.index) * 4u) == e.object;
    };
    auto live = [](Address object) {
        return Read<int>(object, 0x6Cu) > 0 && !Read<std::uint8_t>(object, 0x81u)
            && Read<std::uint8_t>(object, 0x3D5u) != 0;
    };

    bool const use_tile = Features().ground_tile_cache && offline && scan.attacker_tclass
        && !Read<unsigned char>(scan.attacker_tclass, 0x6B0) && (Spiral || !scan.best.object);
    GroundTileCache::Key key{};
    GroundTileCache::TopCollector top;
    auto score_candidate = [&](const GroundFrameEntry &e, const HuntCandidate &c, bool tile_hit = false) {
        int eval_zone = scan.zone;
        bool cross_in_reach = false;
        if (allow_cross_zone && !same_zone(e)) {
            bool const in_reach = within_cross_range(e)
                && Method<bool (__thiscall *)(Address, Address)>(scan.attacker, 0x3ACu)(scan.attacker, e.object);
            if (!current(e)) return false;
            if (in_reach) {
                eval_zone = -1;
                cross_in_reach = true;
            } else if (cross_zone_approachable(e)) {
                eval_zone = -1;
            } else if (e.rtti != 6 && (e.flags & 1u) == 0) return unchanged();
        }
        int val = 0;
        bool accepted;
        {
            LandTargeting2Guard guard(allow_lt2);
            accepted = scan.EvaluateWithZone(e.object, val, eval_zone);
        }
        if ((smart_hunt || tile_hit) && !current(e)) return false;
        if (accepted && (!smart_hunt || live(e.object))) {
            int target_wpn_range = wpn_range;
            if (smart_hunt) {
                // A confirmed cross-shore shot always outranks pursuit.
                if (cross_in_reach) {
                    target_wpn_range = std::max(wpn_range, c.dist_lep);
                } else if (has_dual_ranges) {
                    int const which = reinterpret_cast<int (__thiscall *)(Address, Address)>(0x006F3330u)(
                        scan.attacker, e.object);
                    Address const weapon = AttackerWeaponType(scan.attacker, which, g_GetWeaponDirect);
                    int const selected_range = WeaponRangeLeptons(weapon);
                    target_wpn_range = selected_range > 0 ? selected_range : wpn_range;
                }
                val = AdjustThreatScoreForCrowding(val, c.dist_lep, target_wpn_range, c.locks, Spiral);
            }
            if (val > scan.best.score) {
                scan.best = {e.object, val};
                if (tile_hit) best_in_range = smart_hunt && HuntTargetInRange(c.dist_lep, target_wpn_range);
                if (Spiral || tile_hit) best_locks = c.locks;
            }
            if (use_tile && !tile_hit) top.Add(e.object, val, e.index);
        }
        return unchanged();
    };
    auto evaluate = [&](const HuntCandidate &c, bool tile_hit = false) {
        auto const *e = g_GroundCache.EntryAt(c.index);
        if (!e || !current(*e)) return false;
        return !live(e->object) || score_candidate(*e, c, tile_hit);
    };
    if (use_tile) {
        if (static_cast<unsigned>(self_house_id) >= 32u) return 0;
        constexpr int tile_shift = Spiral ? 2 : 3;
        key = {self_house_id, scan.attacker_tclass, scan.method, scan.mask, scan.zone,
               scan.range, cx >> tile_shift, cy >> tile_shift, scan.enemy_only, Spiral};
        auto const *hit = scan.best.object ? nullptr : g_TileCache.Find(key, frame, Spiral ? 3 : 4);
        if (hit) {
            auto const previous = scan.best;
            auto const &indices = g_TileCache.TargetIndices(key);
            std::array<HuntCandidate, GroundTileCache::TopK> cached;
            std::size_t n = 0;
            for (unsigned i = 0; i < hit->count; ++i) {
                auto const *e = g_GroundCache.EntryAt(indices[i]);
                bool cross = false;
                if (!e || e->object != hit->targets[i] || !(owners & (1u << e->owner))
                    || !eligible(*e, &cross)) continue;
                if (smart_hunt) {
                    cached[n++] = estimate(*e, cross);
                    continue;
                }
                if (!current(*e)) {
                    g_GroundCache.Invalidate();
                    return 0;
                }
                if (!live(e->object)) continue;
                if (!score_candidate(*e, HuntCandidate{}, true)) {
                    g_GroundCache.Invalidate();
                    return 0;
                }
            }
            if (smart_hunt && !VisitTileCacheSmart(std::span(cached).first(n), scan.best.score, best_locks,
                    [&](const HuntCandidate &c) { return evaluate(c, true); })) {
                g_GroundCache.Invalidate();
                return 0;
            }
            Address const tclass = scan.attacker_tclass;
            int const vhp_scan = Read<int>(tclass, 0x394);
            Address const best_obj = scan.best.object;
            if (best_obj && scan.best.score > previous.score
                && (vhp_scan == 0 || Read<int>(best_obj, 0x70) > 0)
                && (!smart_hunt || best_in_range || best_locks <= 6)) {
                return finish();
            }
            scan.best = previous;
            best_in_range = false;
            best_locks = 0;
        }
    }

    if (shortlist) {
        auto &cands = g_HuntCandidates;
        cands.clear();
        try {
            cands.reserve(count);
        } catch (...) {
            return 0;
        }
        auto collect = [&](const GroundFrameEntry &e) {
            bool cross = false;
            if (eligible(e, &cross)) cands.push_back(estimate(e, cross));
            return true;
        };
        if constexpr (Spiral) {
            if (!g_GroundCache.VisitCellBox(owners, cx, cy, box_radius, collect)) return 0;
        } else if (!g_GroundCache.VisitHousesUnordered(owners, collect)) return 0;
        if (!unchanged()) {
            g_GroundCache.Invalidate();
            return 0;
        }
        if (cands.empty()) return finish();
        if (!VisitHuntShortlistSpecialized<Spiral>(cands, scan.best.score, best_locks, use_tile ? &top : nullptr,
                                                   evaluate)) {
            // Reordered scoring has no contiguous prefix to resume after a vector change.
            g_GroundCache.Invalidate();
            return 0;
        }
    } else {
        bool mutated = false, resume_current = false;
        int const next = g_GroundCache.VisitHousesOrdered(owners, [&](const GroundFrameEntry &e) {
            if (!eligible(e)) return true;
            if (!current(e)) {
                mutated = resume_current = true;
                return false;
            }
            if (!live(e.object)) return true;
            mutated = !score_candidate(e, HuntCandidate{});
            return !mutated;
        });
        if (next < 0) return 0;
        if (mutated || !unchanged()) {
            g_GroundCache.Invalidate();
            if constexpr (Spiral) return 0;
            else return scan.Resume(r, next - static_cast<int>(resume_current));
        }
    }
    if (use_tile && top.count) g_TileCache.Store(key, frame, top);
    return finish();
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
    SortYKind kind;
    if ((g_SortYFastUnit && vt == kUnitVtable) || (g_SortYFastInf && vt == kInfantryVtable)
        || (g_SortYFastAir && vt == kAircraftVtable)) kind = SortYKind::Object;
    else if (g_SortYFastAnim && vt == kAnimVtable) kind = SortYKind::Animation;
    else kind = InspectSortYVtable(vt);
    if (kind == SortYKind::Object) {
        out_key = static_cast<int>(static_cast<std::uint32_t>(Read<int>(obj, 0xA0))
            + static_cast<std::uint32_t>(Read<int>(obj, 0x9C)));
        return true;
    }
    if (kind == SortYKind::Building) {
        Address const btype = Read<Address>(obj, 0x520);
        if (!btype) return false;
        std::uint32_t const base = (static_cast<std::uint32_t>(Read<int>(obj, 0xA0)) - 0x80u)
            + (static_cast<std::uint32_t>(Read<int>(obj, 0x9C)) - 0x80u);
        int const adj = (Read<unsigned char>(btype, 0x16C5) ? 32 : 0)
            - (Read<unsigned char>(btype, 0x16B7) ? 16 : 0);
        out_key = static_cast<int>(base + static_cast<std::uint32_t>(adj));
        return true;
    }
    if (kind == SortYKind::Animation) {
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

int FastSortY(Address obj) {
    int key;
    return TryInlineSortY(obj, key) ? key : Method<QueryInt>(obj, 0xB8u)(obj);
}

std::uint8_t __fastcall FastObjectCompareSortY(Address self, void *, Address other) {
    int const other_y = FastSortY(other);
    int const self_y = FastSortY(self);
    return self_y > other_y ? 1u : 0u;
}

Address LongRouteCell(short x, short y) {
    if (static_cast<unsigned>(x) >= 512u || static_cast<unsigned>(y) >= 512u) return 0;
    auto const *map_array = Read<const Address *>(0x0087F924u);
    int const idx = (y << 9) | x;
    if (!map_array || idx >= Read<int>(0x0087F928u)) return 0;
    Address const cptr = map_array[idx];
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

__forceinline bool InMap512(int x, int y) {
    return static_cast<unsigned>(x) < 512u && static_cast<unsigned>(y) < 512u;
}

__forceinline bool InMap512(CellWord w) {
    return InMap512(w.x, w.y);
}

struct PathMapView {
    const Address *map_array = Read<const Address *>(0x0087F924u);
    int stride = Read<int>(0x0089C2DCu);
    Address cell_subzones = Read<Address>(0x0087F858u);
    int cell_zone_count = Read<int>(0x0087F854u);
    int play_w = Read<int>(0x0087F8DCu), play_h = Read<int>(0x0087F8E0u);

    bool Valid() const {
        return map_array && Read<int>(0x0087F928u) >= 0x40000 && stride > 0 && stride <= 1024
            && cell_subzones && cell_zone_count > 0 && unsigned(cell_zone_count) <= (UINTPTR_MAX - cell_subzones) / 10u
            && play_w > 0 && play_w <= 512 && play_h > 0 && play_h <= 512;
    }

    bool FitsStride(CellWord w) const { return w.x < stride && w.y < stride; }
};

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

__forceinline Address PathCellAt(const Address *map_array, int x, int y) {
    return InMap512(x, y) ? map_array[(y << 9) | x] : 0u;
}

std::uint32_t PathAlliesMask(Address foot) {
    Address const house = Read<Address>(foot, 0x21Cu);
    int const id = house ? Read<int>(house, 0x30u) : -1;
    return static_cast<unsigned>(id) < 32u ? Read<std::uint32_t>(house, 0x5788u) | (1u << id) : 0u;
}

std::uint16_t PassableLandMask(unsigned speed) {
    std::uint16_t mask = 0;
    for (unsigned land = 0; land < 16u; ++land) {
        if (Read<float>(0x0089EA40u + (land * 9u + speed) * 4u) != 0.0f)
            mask |= static_cast<std::uint16_t>(1u << land);
    }
    return mask;
}

LocalRadarBounds PathRadarBounds(int play_w) {
    return MakeLocalRadarBounds(play_w, Read<int>(kMap, 0xFCu), Read<int>(kMap, 0x100u),
                                Read<int>(kMap, 0x104u), Read<int>(kMap, 0x108u));
}

int FlowFieldTriggerHits(int frame) {
    static int ff_frame = -1, ff_queries = 0;
    if (ff_frame != frame) {
        ff_frame = frame;
        ff_queries = 0;
    }
    return ++ff_queries >= 96 ? 1 : FlowFieldCache::TriggerHits;
}

bool PathHasWeapon0(Address foot) {
    Address const ws = g_GetWeaponDirect ? FastTechnoGetWeapon(foot, nullptr, 0)
                                         : Method<Address (__thiscall *)(Address, int)>(foot, 0x3F8u)(foot, 0);
    return ws && Read<Address>(ws) != 0;
}

struct GroundFlowContext {
    const Address *map_array;
    LocalRadarBounds radar_bounds;
    Address self_vtbl, skip_target;
    int cur_frame, cur_height;
    std::uint16_t passable_land_mask;
    std::uint32_t self_allies;
    bool armed = false;

    FlowFieldKey Key(int dest_cx, int dest_cy, int dist_c) const {
        std::uint8_t const shift = dist_c >= 10 ? 3u : 2u;
        auto const mode = static_cast<std::uint8_t>((self_vtbl == kInfantryVtable ? 2u : 0u) | (armed ? 1u : 0u));
        return {static_cast<std::int16_t>(dest_cx >> shift), static_cast<std::int16_t>(dest_cy >> shift),
                static_cast<std::int16_t>(cur_height), passable_land_mask, self_allies, shift, mode};
    }

    __forceinline Address PassableCell(int x, int y) const {
        if (!InLocalRadarFlat(radar_bounds, x, y, cur_height)) return 0;
        Address const cell = PathCellAt(map_array, x, y);
        if (!cell || (Read<std::uint32_t>(cell, 0x140u) & 0x100u)
            || Read<signed char>(cell, 0x11Bu) != cur_height || Read<unsigned char>(cell, 0x11Cu)
            || Read<int>(cell, 0x44u) != -1) return 0;
        int const land = Read<int>(cell, 0xECu);
        if (static_cast<unsigned>(land) >= 16u || !(passable_land_mask & (1u << land))) return 0;
        return cell;
    }

    __forceinline int EnemyCellCost(Address obj) const {
        return armed && (!obj || Read<int>(obj, 0x220u) != 2) ? 16 : 0;
    }

    __declspec(noinline) int UnitCellCost(Address obj, int moving, int stationary) const {
        if (!obj || obj == skip_target || Read<Address>(obj, 0x30u)) return 0;
        Address const vt = Read<Address>(obj);
        bool const infantry = vt == kInfantryVtable && self_vtbl != kInfantryVtable;
        if (vt != kUnitVtable && !infantry) return 0;
        int const owner = FootHouseId(obj);
        if (static_cast<unsigned>(owner) >= 32u) return 0;
        if (!((self_allies >> owner) & 1u)) return EnemyCellCost(obj);
        if (infantry) return stationary;
        return Read<Address>(obj, 0x5A4u) || ReadFacingIsRotating(obj + 0x388u, cur_frame) ? moving : stationary;
    }

    // A shared field may cross another unit's Guard Area target, even at the destination seed.
    bool CheckTail(int x, int y) const {
        if (!skip_target) return true;
        Address const cell = PathCellAt(map_array, x, y);
        return cell && Read<Address>(cell, 0xE4u) != skip_target;
    }
};

struct UnitFlowContext : GroundFlowContext {
    __forceinline int Cost(int x, int y) const {
        Address const cell = PassableCell(x, y);
        if (!cell) return 0;
        constexpr int moving_ally_cost = 4, stationary_ally_cost = 10;
        Address const occ_obj = Read<Address>(cell, 0xE4u);
        if (!occ_obj) {
            unsigned const occ = Read<unsigned char>(cell, 0x124u) & 0x3Fu;
            return !occ ? 1 : ((occ & 0x20u) ? moving_ally_cost : 0);
        }
        return UnitCellCost(occ_obj, moving_ally_cost, stationary_ally_cost);
    }
};

struct InfantryFlowContext : GroundFlowContext {
    __forceinline int Cost(int x, int y) const {
        Address const cell = PassableCell(x, y);
        if (!cell) return 0;
        Address const occ_obj = Read<Address>(cell, 0xE4u);
        if (occ_obj && occ_obj == skip_target) return 0;
        unsigned const flag = Read<unsigned char>(cell, 0x124u);
        int const inf_type = Read<int>(cell, 0x54u);
        if (!occ_obj && !(flag & 0x3Fu) && inf_type == -1) return 1;
        if (static_cast<unsigned>(inf_type) < 32u && !(flag & 0x23u)) {
            if ((self_allies >> inf_type) & 1u) return (flag & 0x1Cu) != 0x1Cu ? 2 : 6;
            return EnemyCellCost(occ_obj);
        }
        return UnitCellCost(occ_obj, 10, 12);
    }
};

using CanEnterCellFn = int (__thiscall *)(Address, Address, int, int, Address, bool);

struct PathMover {
    Address vtbl, type, unit_type;
    int rtti;
    CanEnterCellFn can_enter;
    unsigned speed;
    bool use_loco, fast_unit_enter, fast_infantry_enter, simple_occ;
    std::uint32_t allies;
    Address skip_target;

    bool Load(Address astar, Address foot, int mission, bool offline) {
        vtbl = Read<Address>(foot);
        if (!vtbl) return false;
        auto const query_rtti = Method<QueryInt>(foot, 0x2C);
        auto const query_type = Method<QueryType>(foot, 0x84);
        if (!query_rtti || !query_type) return false;
        rtti = query_rtti(foot);
        type = query_type(foot);
        if (!type || Read<unsigned char>(type, 0xC94) != 0) return false;
        can_enter = Method<CanEnterCellFn>(foot, 0x1AC);
        if (!can_enter) return false;
        unit_type = rtti == 1 ? Read<Address>(foot, 0x6C4) : 0;
        speed = Read<unsigned>(unit_type ? unit_type : type, 0x67Cu);
        use_loco = Read<unsigned char>(astar, 0x08) != 0;
        bool loco_enter_noop = !use_loco;
        if (!loco_enter_noop && g_LocoEnterNoopOk) {
            Address const loco = Read<Address>(foot, 0x674u);
            loco_enter_noop = !loco || Method<Address>(loco, 0x1Cu) == 0x0055ABF0u;
        }
        fast_unit_enter = rtti == 1 && unit_type && loco_enter_noop && speed < 9u
            && reinterpret_cast<Address>(can_enter) == 0x0073F0A0u
            && Read<int>(unit_type, 0xDFC) == -1 && Read<int>(0x00A8E7ACu) == 0;
        // Retail infantry ignores the locomotor check flag.
        fast_infantry_enter = offline && rtti == 15 && vtbl == kInfantryVtable
            && reinterpret_cast<Address>(can_enter) == 0x0051BF90u && Read<unsigned char>(foot, 0x418u) == 0
            && Read<int>(0x00A8E7ACu) == 0 && speed < 9u;
        allies = PathAlliesMask(foot);
        skip_target = mission == 11 ? Read<Address>(foot, 0x218u) : 0u;
        simple_occ = fast_unit_enter && allies != 0u && mission != 7
            && Read<Address>(foot, 0x69C) == 0 && Read<unsigned char>(unit_type, 0xE18) == 0
            && Method<Address>(foot, 0x3C) == 0x006F9DC0u;
        return true;
    }
};

int PathDestinationHeight(Address cell, bool aircraft) {
    return int(Read<signed char>(cell, 0x11B)) + ((aircraft || !(Read<std::uint32_t>(cell, 0x140) & 0x100u)) ? 0 : 4);
}

static thread_local bool in_repath = false;

std::uint8_t __fastcall FastDriveStartOfMove(void *loco_ptr, void *, std::uint8_t *stop_proc,
                                             std::uint8_t retry, std::uint8_t force_straight) {
    using StartOfMoveFn = std::uint8_t (__thiscall *)(void *, std::uint8_t *, std::uint8_t, std::uint8_t);
    auto const retail = reinterpret_cast<StartOfMoveFn>(0x004B2630u);
    auto const fallback = [&] { return retail(loco_ptr, stop_proc, retry, force_straight); };
    if (!loco_ptr || in_repath || !OfflineAIGame() || !Features().fast_regular_path) return fallback();

    Address const loco = reinterpret_cast<Address>(loco_ptr);
    Address const foot = Read<Address>(loco, 0x0Cu);
    if (!foot || Read<Address>(foot) != kUnitVtable || Read<int>(loco, 0x58u) != -1
        || Read<std::uint8_t>(foot, 0x8Cu)) return fallback();
    Address const utype = Read<Address>(foot, 0x6C4u);
    if (!utype || Read<std::uint8_t>(utype, 0xC94u) || Read<std::uint8_t>(utype, 0xE18u)
        || Read<Address>(foot, 0x69Cu)) return fallback();
    int const mission = Read<int>(foot, 0xACu);
    if (mission == 7 || mission == 10 || mission == 16 || mission == 20) return fallback();

    int const dest_x = Read<int>(loco, 0x34u), dest_y = Read<int>(loco, 0x38u), dest_z = Read<int>(loco, 0x3Cu);
    if (dest_x == 0 && dest_y == 0 && dest_z == 0) return fallback();
    int const cur_frame = Read<int>(0x00A8ED84u), uid = Read<int>(foot, 0x10u);
    int const pos_x = Read<int>(foot, 0x9Cu), pos_y = Read<int>(foot, 0xA0u);
    int const cur_x = pos_x >> 8, cur_y = pos_y >> 8, dest_cx = dest_x >> 8, dest_cy = dest_y >> 8;
    if (!InMap512(cur_x, cur_y) || !InMap512(dest_cx, dest_cy)) return fallback();
    int prev_x = -1, prev_y = -1, since_nudge = 0;
    int const stuck_frames = g_DriveStall.UpdateAndStuckFrames(foot, uid, cur_frame, cur_x, cur_y,
                                                               prev_x, prev_y, since_nudge);
    if (stuck_frames < 10 || since_nudge < 8 || ReadFacingIsRotating(foot + 0x388u, cur_frame)) return fallback();
    int const dist_c = std::max(std::abs(cur_x - dest_cx), std::abs(cur_y - dest_cy));
    if (dist_c <= 1) return fallback();
    Address const rules = Read<Address>(0x008871E0u);
    int const close_enough = rules ? Read<int>(rules, 0x1718u) : 256;
    std::int64_t const dx = std::int64_t(pos_x) - dest_x, dy = std::int64_t(pos_y) - dest_y;
    if (dx * dx + dy * dy < std::int64_t(close_enough) * close_enough) return fallback();

    auto const *map_array = Read<const Address *>(0x0087F924u);
    if (!map_array || Read<int>(0x0087F928u) < 0x40000) return fallback();
    Address const cur_cell = map_array[(cur_y << 9) | cur_x];
    if (!cur_cell || Read<int>(cur_cell, 0xECu) == 10 || (Read<std::uint32_t>(cur_cell, 0x140u) & 0x100u))
        return fallback();
    int const path0 = Read<int>(foot, 0x5E0u);
    int const cur_h = Read<signed char>(cur_cell, 0x11Bu);
    auto const can_enter_fn = Method<CanEnterCellFn>(foot, 0x1ACu);
    if (!can_enter_fn) return fallback();
    Address const adj = static_cast<unsigned>(path0) < 8u
        ? PathCellAt(map_array, cur_x + AdjacentCellDx[path0], cur_y + AdjacentCellDy[path0]) : 0;
    int const path0_move = adj ? can_enter_fn(foot, adj, path0, cur_h, 0, true) : 7;
    if (path0_move == 0) return fallback();

    auto const is_open = [&](int dir, int nx, int ny) {
        Address const nc = PathCellAt(map_array, nx, ny);
        if (!nc || (Read<std::uint32_t>(nc, 0x140u) & 0x100u) || Read<signed char>(nc, 0x11Bu) != cur_h)
            return false;
        if (Address const obj = Read<Address>(nc, 0xE4u)) {
            Address const vt = Read<Address>(obj);
            if (vt == kUnitVtable || vt == kBuildingVtable) return false;
        }
        // Retail decides whether infantry can be crushed and empty cells are passable.
        return can_enter_fn(foot, nc, dir, cur_h, 0, true) == 0;
    };
    auto const open_step = [&](int dir) {
        return static_cast<unsigned>(dir) < 8u && is_open(dir, cur_x + AdjacentCellDx[dir], cur_y + AdjacentCellDy[dir]);
    };
    bool has_open = false;
    for (int dir = 0; dir < 8; ++dir) {
        if (dir != path0 && open_step(dir)) {
            has_open = true;
            break;
        }
    }
    if (!has_open) {
        if (retry && (path0_move == 6 || (path0_move == 2 && stuck_frames >= 18))) {
            SetPathDelay(foot, cur_frame, 8);
            return retail(loco_ptr, stop_proc, 0, force_straight);
        }
        return fallback();
    }

    auto const start_open_path = [&] {
        g_DriveStall.MarkNudge(foot, uid, cur_frame);
        SetPathDelay(foot, cur_frame, 0);
        return retail(loco_ptr, stop_proc, 0, 0);
    };

    // At 10 frames, reuse a field built by regular pathfinding without triggering a build.
    bool const flow_mission = mission == 1 || mission == 5 || mission == 11 || mission == 15;
    if (flow_mission && dist_c >= 3 && dist_c <= 90 && !Read<unsigned char>(cur_cell, 0x11Cu)
        && reinterpret_cast<Address>(can_enter_fn) == 0x0073F0A0u
        && Read<int>(utype, 0xDFCu) == -1 && Read<int>(0x00A8E7ACu) == 0) {
        Address const dest_cell = PathCellAt(map_array, dest_cx, dest_cy);
        unsigned const speed = Read<unsigned>(utype, 0x67Cu);
        auto const allies = PathAlliesMask(foot);
        if (speed < 9u && allies && dest_cell && PathDestinationHeight(dest_cell, false) == cur_h) {
            Address const skip_target = mission == 11 ? Read<Address>(foot, 0x218u) : 0u;
            UnitFlowContext const ctx{{map_array, PathRadarBounds(Read<int>(kMap, 0xF4u)), kUnitVtable, skip_target,
                                       cur_frame, cur_h, PassableLandMask(speed), allies, PathHasWeapon0(foot)}};
            auto const ff_key = ctx.Key(dest_cx, dest_cy, dist_c);
            auto const epoch = g_MapTopologyEpoch.load(std::memory_order_relaxed);
            auto const eval_cost = [&](int x, int y) { return ctx.Cost(x, y); };
            auto const check_tail = [&](int x, int y) { return ctx.CheckTail(x, y); };
            constexpr int ff_limit = 23; // Reserve the last of the 24 direction slots for -1.
            int ff_moves[ff_limit], steps, cost;
            if (g_FlowField.TryTraceExisting(ff_key, epoch, cur_frame, cur_x, cur_y, dest_cx, dest_cy,
                    eval_cost, ff_moves, ff_limit, steps, cost, check_tail) && steps > 0 && open_step(ff_moves[0])) {
                auto *const out_path = reinterpret_cast<int *>(foot + 0x5E0u);
                std::copy_n(ff_moves, steps, out_path);
                out_path[steps] = -1;
                return start_open_path();
            }
        }
    }

    bool const try_basic = stuck_frames >= 18 && since_nudge >= 18;
    bool repathed = false;
    if (try_basic) {
        in_repath = true;
        struct Reset { ~Reset() { in_repath = false; } } reset;
        repathed = reinterpret_cast<bool (__thiscall *)(Address, CellWord, int, int)>(0x004D3920u)(
            foot, CellWord{static_cast<short>(dest_cx), static_cast<short>(dest_cy)}, 0, 2);
    }
    if (repathed && open_step(Read<int>(foot, 0x5E0u))) return start_open_path();

    int const facing_dir8 = Dir8FromRaw(ReadFacingRaw(foot + 0x388u, cur_frame));
    int const best_dir = DriveStallTracker::PickOpenSideStep(cur_x, cur_y, dest_cx, dest_cy, path0,
                                                             prev_x, prev_y, facing_dir8, stuck_frames, is_open);
    if (best_dir < 0) {
        // Cool down failed Basic_Path calls, not lane probes that would starve the 18-frame fallback.
        if (try_basic) g_DriveStall.MarkNudge(foot, uid, cur_frame);
        return fallback();
    }
    Write<int>(foot, best_dir, 0x5E0u);
    Write<int>(foot, -1, 0x5E4u);
    return start_open_path();
}

// Return -1 when the retail CanEnterCell must decide.
__declspec(noinline) int TryFastAlliedUnitEnter(Address foot, Address occ_obj, Address self_vtbl,
                                               std::uint32_t self_allies, int self_dir8, int cur_frame,
                                               int self_x, int self_y, int land, std::uint16_t passable_land_mask,
                                               Address skip_target, bool self_omni_crusher, bool self_has_weapon0) {
    if (occ_obj == skip_target) return -1;
    if (occ_obj == foot || Read<Address>(occ_obj, 0x30) != 0 || Read<Address>(occ_obj) != self_vtbl
        || static_cast<unsigned>(land) >= 16u) return -1;
    int const owner = FootHouseId(occ_obj);
    if (static_cast<unsigned>(owner) >= 32u) return -1;
    if (((passable_land_mask >> land) & 1u) == 0) return 7;
    if (((self_allies >> owner) & 1u) == 0u) {
        if (Read<int>(occ_obj, 0x220u) != 2 && !self_omni_crusher) {
            Address const occ_type = Read<Address>(occ_obj, 0x6C4u);
            if (occ_type && Read<std::uint8_t>(occ_type, 0x22Du) == 0) return self_has_weapon0 ? 5 : 7;
        }
        return -1;
    }

    if (!Read<Address>(occ_obj, 0x5A4) && !ReadFacingIsRotating(occ_obj + 0x388u, cur_frame)) {
        Address const loco = Read<Address>(occ_obj, 0x674);
        if (!loco) return -1;
        if (!Method<bool (__stdcall *)(Address)>(loco, 0x10)(loco)) return 6;
    }
    int const other_rev = Dir8FromRaw(static_cast<std::uint16_t>(
        ReadFacingRaw(occ_obj + 0x388u, cur_frame) + 0x7FFFu));
    if (other_rev != self_dir8 || std::abs(std::int64_t(self_x) - Read<int>(occ_obj, 0x9Cu)) >= 512
        || std::abs(std::int64_t(self_y) - Read<int>(occ_obj, 0xA0u)) >= 512)
        return Read<unsigned char>(occ_obj, 0x6B6) != 0 ? 2 : -1;
    return -1;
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

    PathMapView const grid;
    if (!grid.Valid()) return 0;
    auto const &[map_array, stride, cell_subzones, cell_zone_count, play_w, play_h] = grid;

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
    if (!grid.FitsStride(from_w) || !grid.FitsStride(to_w)) return 0;
    if (max_loops < 0) max_loops = 0xFFF7;
    int const ff_limit = std::min(max_loops - 1, FlowFieldCache::MaxMoves);
    int const cur_frame = Read<int>(0x00A8ED84u);
    bool const offline = OfflineAIGame();

    constexpr Address path = 0x0089A2D8u, heights = 0x0089A324u;
    auto *const cell_heights = reinterpret_cast<std::uint32_t *>(heights);
    auto prepare_path = [&](int cost_i, int plen) {
        Write<CellWord>(path, from_w);
        Write<int>(path, cost_i, 4);
        Write<int>(path, plen, 8);
        Write<Address>(path, reinterpret_cast<Address>(moves), 12);
        Write<Address>(path, 0, 16);
        Write<Address>(path, heights, 20);
        Write<CellWord>(path, CellWord{0, 0}, 24);
        moves[plen - 1] = -1;
    };

    int const mission = Read<int>(foot, 0xACu);
    PathMover mover;
    if (!mover.Load(astar, foot, mission, offline)) return 0;
    int const dest_height = PathDestinationHeight(to_cell, mover.rtti == 2);
    int const start_height = int(Read<signed char>(from_cell, 0x11B));
    int const avoidance = Read<int>(astar, 0x3C);
    int const dx0 = from_w.x - to_w.x, dy0 = from_w.y - to_w.y;
    auto try_flow = [&](int &steps, int &cost) {
        if (!offline || ff_limit < 1 || avoidance < 0 || avoidance > 2) return false;
        bool const flow_mission = mission == 1 || mission == 5 || mission == 11 || mission == 15;
        int const dist_c = std::max(std::abs(dx0), std::abs(dy0));
        if (!flow_mission || dist_c < 3 || dist_c > 90 || start_height != dest_height) return false;
        if (Read<unsigned char>(foot, 0x8Cu) || Read<unsigned char>(from_cell, 0x11Cu)
            || (Read<std::uint32_t>(from_cell, 0x140u) & 0x100u)) return false;
        bool const infantry_flow = mover.fast_infantry_enter && mover.allies != 0u && Read<Address>(foot, 0x69Cu) == 0;
        if (!mover.simple_occ && !infantry_flow) return false;

        AvoidanceGuard guard(astar, foot, avoidance);
        GroundFlowContext const ctx{grid.map_array, PathRadarBounds(grid.play_w), mover.vtbl, mover.skip_target,
                                    cur_frame, start_height, PassableLandMask(mover.speed), mover.allies, PathHasWeapon0(foot)};
        FlowFieldKey const ff_key = ctx.Key(to_w.x, to_w.y, dist_c);
        auto check_tail = [&](int x, int y) { return ctx.CheckTail(x, y); };
        auto const epoch = g_MapTopologyEpoch.load(std::memory_order_relaxed);
        // A rejected avoidance trace must not change the caller's moves.
        int candidate[FlowFieldCache::MaxMoves];
        int *const ff_moves = avoidance == 2 ? candidate : moves;
        auto trace = [&](const auto &flow) {
            auto eval_cost = [&](int x, int y) { return flow.Cost(x, y); };
            if (!g_FlowField.TryBuildOrTrace(ff_key, epoch, cur_frame, from_w.x, from_w.y, to_w.x, to_w.y,
                    eval_cost, ff_moves, ff_limit, steps, cost, check_tail, FlowFieldTriggerHits(cur_frame))
                || steps < 1) return false;
            return avoidance != 2 || FlowFieldCache::OpenOrBoxedIn(from_w.x, from_w.y, ff_moves[0], eval_cost);
        };
        if (!(infantry_flow ? trace(InfantryFlowContext{ctx}) : trace(UnitFlowContext{ctx}))) return false;
        if (avoidance == 2) std::copy_n(ff_moves, steps, moves);
        return true;
    };
    int ff_steps, ff_cost;
    if (try_flow(ff_steps, ff_cost)) {
        prepare_path(ff_cost, ff_steps + 1);
        std::fill_n(cell_heights, ff_steps + 1, static_cast<std::uint32_t>(start_height));
        r->EAX = path;
        return 0x0042A43Bu;
    }

    int cur_height = start_height + ((mover.rtti == 2 || !Read<unsigned char>(foot, 0x8C)) ? 0 : 4);
    Write<int>(astar, dest_height, 0x34);
    Write<int>(astar, cur_height, 0x30);
    Write<int>(astar, Read<int>(mover.type, 0x67C), 0x2C);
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
    float const move_mul = Read<float>(astar, 0x04);
    if (!reg_vis || !br_vis || !br_cost || !reg_cost || (with_hs && (!fine_final_ids || fine_count <= 0))) return 0;
    int const grid_cells = stride * stride;
    if (grid_cells <= 0 || grid_cells > 1048576) return 0;

    using GetMoveCostFn = double (__thiscall *)(Address, Address, Address, bool, int, Address);
    auto const get_cost_fn = reinterpret_cast<GetMoveCostFn>(0x00429830);

    AvoidanceGuard guard(astar, foot, avoidance);
    Address const unit_type = mover.unit_type;
    bool const is_passive = unit_type && Read<unsigned char>(unit_type, 0xE0C) != 0;
    auto const facing_offsets = Read<std::array<int, 8>>(0x0089A304);
    int const zone_stride = play_w + play_h + 1;
    auto const *tubes = Read<const Address *>(0x008B413C);
    auto const *hier_path0 = reinterpret_cast<const std::uint16_t *>(astar + 0xBCu);
    static constexpr int offsets[8] = {-512, -511, 1, 513, 512, 511, -1, -513};
    static constexpr float facing_costs[8] = {0.001f, 0.005f, 0.002f, 0.006f, 0.003f, 0.007f, 0.004f, 0.008f};

    std::uint16_t passable_land_mask = 0;
    LocalRadarBounds radar_bounds{};
    if (mover.fast_unit_enter || mover.fast_infantry_enter) {
        passable_land_mask = PassableLandMask(mover.speed);
        radar_bounds = PathRadarBounds(play_w);
    }
    int const self_dir8 = mover.simple_occ ? Dir8FromRaw(ReadFacingRaw(foot + 0x388u, cur_frame)) : -1;
    int const self_x = Read<int>(foot, 0x9Cu), self_y = Read<int>(foot, 0xA0u);
    bool const self_has_weapon0 = mover.simple_occ && PathHasWeapon0(foot);

    bool const self_omni_crusher = unit_type && Read<std::uint8_t>(unit_type, 0xD29u) != 0;
    if (!g_RegularScratch.Reset(grid_cells)) return 0;
    static thread_local RetailFastSqrtLut g_RegularSqrtLut;
    auto const *sqrt_table = reinterpret_cast<const std::uint32_t *>(0x008650BCu);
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
            if ((mover.fast_unit_enter || mover.fast_infantry_enter) && flat_ground && cur_height != -1
                && Read<unsigned char>(ncell, 0x11Cu) == 0 && Read<int>(ncell, 0x44u) == -1
                && InLocalRadarFlat(radar_bounds, nw.x, nw.y, nheight)) {
                int const land = Read<int>(ncell, 0xECu);
                Address const occ_obj = Read<Address>(ncell, 0xE4u);
                if (!occ_obj && static_cast<unsigned>(land) < 16u) {
                    unsigned const occ = Read<unsigned char>(ncell, 0x124u) & 0x3Fu;
                    bool const passable = ((passable_land_mask >> land) & 1u) != 0;
                    if (mover.fast_infantry_enter) {
                        if (!occ && Read<int>(ncell, 0x54u) == -1) move = passable ? 0 : 7;
                    } else if (!passable) move = 7;
                    else if (!occ) move = 0;
                    else if (occ & 0x20u) move = 2;
                } else if (occ_obj && mover.simple_occ) {
                    move = TryFastAlliedUnitEnter(foot, occ_obj, mover.vtbl, mover.allies, self_dir8, cur_frame,
                                                  self_x, self_y, land, passable_land_mask, mover.skip_target,
                                                  self_omni_crusher, self_has_weapon0);
                }
            }
            if (move < 0) move = mover.can_enter(foot, ncell, face, cur_height, cur_cell, mover.use_loco);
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
                    } else if (avoidance != 0 || !EvalMovingChainClear(ncell, mover.vtbl, cur_frame, map_array)) {
                        raw_cost = 4.0f;
                    }
                } else if (offline && avoidance == 2 && move == 6) {
                    raw_cost = 200.0f;
                }
                if (working_idx == 0 && offline && avoidance >= 1 && (move == 6 || move == 2)) raw_cost *= 4.0f;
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
    prepare_path(cost_i, plen);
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

namespace {

void TryRetargetHuntInRange(Address self) {
    static thread_local bool in_hunt_retarget = false;
    if (!self || in_hunt_retarget || !Features().smart_hunt_targeting || !OfflineAIGame()) return;

    // Player attacks only retarget while Hunt or Guard Area is suspended.
    int const m = Read<int>(self, 0xACu);
    int const sus = Read<int>(self, 0xB0u);
    Address const house = Read<Address>(self, 0x21Cu);
    bool const is_human = house && IsHumanHouse(house);
    if (!(m == 15 || m == 11 || (m == 1 && (!is_human || sus == 15 || sus == 11)))) return;
    Address const tar = Read<Address>(self, 0x2B4u);
    if (!tar || Read<std::uint8_t>(self, 0x298u) != 0 || Read<Address>(self, 0x2BCu) != 0) return;
    Address const ttype = KnownTechnoType(self, Read<Address>(self));
    if (!ttype || Read<std::uint8_t>(ttype, 0x6C0u) != 0) return;
    if (FastCombatDamage(reinterpret_cast<void *>(self), nullptr, -1) < 0) return;

    auto const in_range_fn = Method<bool (__thiscall *)(Address, Address)>(self, 0x3ACu);
    if (in_range_fn(self, tar)) return;
    int const wpn_range = AttackerWeaponRangeLeptons(self, ttype);
    if (wpn_range <= 0) return;

    int const ax = Read<int>(self, 0x9Cu), ay = Read<int>(self, 0xA0u);
    int const cur_frame = Read<int>(0x00A8ED84u);
    std::uint32_t const allies = PathAlliesMask(self);
    if (allies != 0u && (g_GroundCache.ValidForFrame(cur_frame)
        || EnsureGroundFrameCache(cur_frame, GroundScan::Count(),
                                  MTRuntime::Is_Combat_Enabled() ? MTRuntime::Worker_Count() : 1))) {
        int const cur_cx = ax >> 8, cur_cy = ay >> 8;
        int const safe_r = SafeSpiralRangeLeptons(self, ttype, GroundRTTI(self));
        if (safe_r > 0) {
            int const radius = (safe_r >> 8) + ((~allies & g_GroundCache.BuildingOwners()) ? 6 : 1);
            bool const empty = g_GroundCache.VisitCellBox(~allies, cur_cx, cur_cy, radius,
                [&](const GroundFrameEntry &e) {
                    return e.rtti != 6 && IsOutOfRange2DSafe(e.x, e.y, ax, ay, safe_r);
                });
            if (empty) return;
        } else if (!g_GroundCache.HasAnyInCellBox(~allies, cur_cx, cur_cy, (wpn_range >> 8) + 2)) return;
    }

    std::int32_t coord[3] = {ax, ay, Read<int>(self, 0xA4u)};
    in_hunt_retarget = true;
    struct Reset { ~Reset() { in_hunt_retarget = false; } } reset;
    // Search for boats as well as infantry, vehicles and buildings in range.
    Address const near_target = reinterpret_cast<Address (__thiscall *)(Address, int, const std::int32_t *, bool)>(
        0x006F8DF0u)(self, 0xB9, coord, false);
    if (near_target != 0 && near_target != tar && in_range_fn(self, near_target))
        Method<void (__thiscall *)(Address, Address)>(self, 0x3C8u)(self, near_target);
}

using ApproachTargetFn = Address (__thiscall *)(Address, std::uint8_t);

Address __fastcall FastUnitApproachTarget(Address self, void *, std::uint8_t force) {
    if (!force) TryRetargetHuntInRange(self);
    return reinterpret_cast<ApproachTargetFn>(0x007414E0u)(self, force);
}

Address __fastcall FastInfantryApproachTarget(Address self, void *, std::uint8_t force) {
    if (!force) TryRetargetHuntInRange(self);
    return reinterpret_cast<ApproachTargetFn>(0x00522340u)(self, force);
}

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
    return ScanGroundFrameImpl<true>(*r, scan, vec, frame, count, crange);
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
        if (vec) return ScanGroundFrameImpl<false>(*r, scan, vec, frame, count, -1);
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
    if (Features().parallel_blit_queue) {
        Address const comp = Read<Address>(0x0088731C);
        Address const logical = Read<Address>(0x00887314);
        CpuSurfaceView view;
        if (comp && logical == comp && LockedDSurface16(comp, view)) {
            g_BlitQueue.BeginPass(view.base, view.height, view.pitch, comp);
        }
    }
    DrawFastWakes();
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
    if ((g_VoxelPending.active || g_VoxelDirty.valid) && r && r->origin == dsurface_blit_hook && r->ESP)
        PrepareVoxelSurfaces(Read<Address>(r->ESP, 0x34), Read<Address>(r->ESP, 0xA4));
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
    PrepareVoxelBuffers(static_cast<const unsigned char *>(dst.lpSurface), static_cast<const unsigned char *>(src.lpSurface));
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
    if ((g_VoxelPending.active || g_VoxelDirty.valid) && r && r->origin == xsurface_blit_hook)
        PrepareVoxelSurfaces(r->ESI, r->ESP ? Read<Address>(r->ESP, 0x30) : 0);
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
    PrepareVoxelBuffers(dst_view.base, src_view.base);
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
    if (r) PrepareVoxelBuffers(reinterpret_cast<const unsigned char *>(r->ESI));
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

unsigned RetailBlitFallback(const unsigned char *dbuffer, const unsigned char *sbuffer) {
    PrepareVoxelBuffers(dbuffer, sbuffer);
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
    const unsigned char *sbuffer;

    unsigned Run(BlitOp op, unsigned flags = 0) const {
        constexpr unsigned done = Rle ? 0x00437EE0u : 0x0043797Au;
        Address const stack = regs.ESP;
        BlitCmd cmd;
        cmd.op = op;
        cmd.height = height;
        cmd.width = Read<int>(stack, Rle ? 0x74 : 0x54);
        cmd.dbuffer = dbuffer;
        cmd.sbuffer = sbuffer;
        if (cmd.width <= 0 || !cmd.dbuffer || !cmd.sbuffer) return RetailBlitFallback(dbuffer, sbuffer);
        cmd.dstride = Read<int>(stack, Rle ? 0x94 : 0x68);
        if constexpr (Rle) cmd.leadskip = Read<int>(stack, 0x98);
        else cmd.sstride = Read<int>(stack, 0x74);
        cmd.use_z = (flags & BlitZ) != 0;
        cmd.use_alpha = (flags & BlitAlpha) != 0;
        if (flags & BlitDarken) {
            cmd.mask = Read<std::uint16_t>(blitter, 4);
        } else {
            cmd.xlat = Read<const std::uint16_t *>(blitter, 4);
            if (!cmd.xlat) return RetailBlitFallback(dbuffer, sbuffer);
            if (flags & BlitLucent) cmd.mask = Read<std::uint16_t>(blitter, cmd.use_alpha ? 0x0C : 8);
            if (flags & BlitTint) cmd.tint = Read<std::uint16_t>(stack, Rle ? 0xB0 : 0x80);
        }
        if (cmd.use_z && !LoadBlitDepth(cmd, regs, Rle)) return RetailBlitFallback(dbuffer, sbuffer);
        if (cmd.use_alpha && !LoadBlitAlpha(cmd, stack, blitter, Rle)) return RetailBlitFallback(dbuffer, sbuffer);
        PrepareVoxelBuffers(dbuffer, Rle ? sbuffer : nullptr);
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
            } else if (stable_tables) {
                if (g_VoxelPending.Contains(cmd.sbuffer)) {
                    if (g_BlitQueue.EnqueueVoxelLayers(cmd, g_VoxelPending)) return done;
                    MaterializePendingVoxels();
                }
                auto const &dirty = g_VoxelDirty;
                BoxRect local_dirty;
                const BoxRect *known_nonzero_src = nullptr;
                if (cmd.sstride == dirty.w && dirty.Contains(cmd.sbuffer)) {
                    auto const src_off = reinterpret_cast<Address>(cmd.sbuffer) - reinterpret_cast<Address>(dirty.buf);
                    int const sx = int(src_off % dirty.w), sy = int(src_off / dirty.w);
                    local_dirty = {dirty.x0 - sx, dirty.y0 - sy,
                                   std::max(0, dirty.x1 - dirty.x0), std::max(0, dirty.y1 - dirty.y0)};
                    known_nonzero_src = &local_dirty;
                }
                if (g_BlitQueue.EnqueueBit(cmd, cmd.sbuffer, cmd.sstride, known_nonzero_src)) return done;
            }
        }
        if (g_VoxelPending.Contains(cmd.sbuffer)) MaterializePendingVoxels();
        FlushIfPointer(dbuffer);
        g_BlitQueue.ExecuteCmdRange(cmd, 0, height);
        return done;
    }
};

}

extern "C" __declspec(dllexport) unsigned __cdecl MTBitBlitFast(SyringeRegisters *r) {
    if (!r || r->origin != bit_blit_hook || !r->ESP) return 0;
    auto *const dbuffer = Read<unsigned char *>(r->ESP, 0x14);
    auto const *sbuffer = Read<const unsigned char *>(r->ESP, 0x60);
    if (!Features().fast_blitters) return RetailBlitFallback(dbuffer, sbuffer);
    int const height = static_cast<int>(r->ESI);
    if (height <= 0) return 0x0043797Au;
    Address const blitter = Read<Address>(r->ESP, 0x70);
    if (!blitter || !Read<Address>(blitter)) return RetailBlitFallback(dbuffer, sbuffer);
    BlitRows16<false> const rows{*r, blitter, height, dbuffer, sbuffer};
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
    default: return RetailBlitFallback(dbuffer, sbuffer);
    }
}

extern "C" __declspec(dllexport) unsigned __cdecl MTRLEBlitFast(SyringeRegisters *r) {
    if (!r || r->origin != rle_blit_hook || !r->ESP) return 0;
    auto *const dbuffer = Read<unsigned char *>(r->ESP, 0x88);
    auto const *sbuffer = reinterpret_cast<const unsigned char *>(r->EDI);
    if (!Features().fast_blitters) return RetailBlitFallback(dbuffer, sbuffer);
    int const height = static_cast<int>(r->EAX);
    if (height <= 0) return 0x00437EE0u;
    Address const blitter = Read<Address>(r->ESP, 0x90);
    if (!blitter || !Read<Address>(blitter)) return RetailBlitFallback(dbuffer, sbuffer);
    BlitRows16<true> const rows{*r, blitter, height, dbuffer, sbuffer};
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
    default: return RetailBlitFallback(dbuffer, sbuffer);
    }
}

extern "C" __declspec(dllexport) unsigned __cdecl MTVoxelCacheReset(SyringeRegisters *r) {
    FlushBlitQueue();
    g_VoxelPending.Reset();
    g_VoxelDirty.Invalidate();
    const auto &features = Features();
    if (r && r->origin == voxel_reset_hook && (features.voxel_cache || features.bullet_voxel_cache)) {
        g_VoxelEpoch.fetch_add(1, std::memory_order_relaxed);
    }
    return 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTVoxelCacheBlit(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != voxel_blit_hook) return 0;
    if (!features.voxel_cache || !r->ESP || MTRuntime::In_Parallel_Region()) {
        FlushPendingVoxelForRender();
        return 0;
    }

    Address const dest = Read<Address>(0x00887314);
    if (!dest || Read<Address>(dest) != 0x7E2070) {
        PrepareVoxelSurfaces(dest);
        return 0;
    }
    int const surf_w = Read<int>(dest, 0x04);
    int const surf_h = Read<int>(dest, 0x08);
    auto *surf_buf = Read<unsigned char *>(dest, 0x14);
    auto fallback = [surf_buf] {
        PrepareVoxelBuffers(surf_buf);
        return 0u;
    };
    if (surf_w <= 0 || surf_h <= 0 || !surf_buf || Read<int>(dest, 0x10) != 1
        || (Read<unsigned>(r->ESP, 0x10) & ~0x10u) != 0) return fallback();
    if (surf_buf == g_VoxelDirty.buf && (surf_w != g_VoxelDirty.w || surf_h != g_VoxelDirty.h))
        g_VoxelDirty.Invalidate(surf_buf);

    Address const self = r->ECX;
    if (!self || !RetailTechnoTable(self)) return fallback();
    Address const entry_addr = Read<Address>(r->ESP, 0x04);
    Address const point_addr = Read<Address>(r->ESP, 0x08);
    Address const clip_addr = Read<Address>(r->ESP, 0x0C);
    if (!entry_addr || !point_addr || !clip_addr) return fallback();

    int const ew = Read<std::uint16_t>(entry_addr, 4);
    int const eh = Read<std::uint16_t>(entry_addr, 6);
    const auto *packed = Read<const unsigned char *>(entry_addr, 8);
    if (ew <= 0 || eh <= 0 || !packed || std::uint64_t(ew) * eh > 65536u) return fallback();

    const auto *vox_buf = Read<const unsigned char *>(0x00887464);
    const auto *vox_cur = Read<const unsigned char *>(0x00887468);
    if (!vox_buf || !vox_cur || packed < vox_buf || packed >= vox_cur) return fallback();

    int const rtti = Method<QueryInt>(self, 0x2C)(self);
    Address const converter = (rtti == 1 && Read<unsigned char>(self, 0x6D3))
        ? Read<Address>(0x00B1D140)
        : Method<QueryType>(self, 0x1E4)(self);
    if (!converter || Read<int>(converter, 0x04) != 1
        || !Read<Address>(converter, 0x08) || !Read<Address>(converter, 0xD0)) return fallback();
    const auto *translator = Read<const unsigned char *>(converter, 0x174);
    if (!translator) return fallback();

    int const dx = static_cast<int>(Read<short>(entry_addr, 0)) + Read<int>(point_addr, 0);
    int const dy = static_cast<int>(Read<short>(entry_addr, 2)) + Read<int>(point_addr, 4);
    BoxRect const dest_rect{dx, dy, ew, eh};
    BoxRect const clip = Read<BoxRect>(clip_addr);

    static thread_local VoxelPoseCache cache;
    static thread_local std::uint64_t cache_pass = 0;
    auto const pass_id = g_BlitQueue.PassId();
    if (cache_pass != pass_id) {
        if (g_BlitQueue.HasDirectBit()) FlushBlitQueue();
        if (g_VoxelPending.count > 0) MaterializePendingVoxels();
        cache_pass = pass_id;
    }
    cache.SyncArena(vox_buf, vox_cur, g_VoxelEpoch.load(std::memory_order_relaxed));
    bool const pinned_active = g_BlitQueue.HasDirectBit() || g_VoxelPending.count > 0;
    bool deferred = false;
    if (g_BlitQueue.Active() && g_VoxelPending.Matches(surf_buf, surf_w, surf_h)
        && g_VoxelPending.count < VoxelSurfacePendingLayers::MaxLayers) {
        VoxelPoseView view;
        deferred = cache.TryAcquireRemapped(surf_w, surf_h, clip, dest_rect, packed, vox_cur, translator,
                                            pass_id, pinned_active, view) && g_VoxelPending.AddLayer(view);
    }
    if (!deferred) {
        if (g_VoxelPending.active && g_VoxelPending.buf == surf_buf) MaterializePendingVoxels();
        BoxRect drawn;
        if (!cache.TryBlit(surf_buf, surf_w, surf_h, surf_w, clip, dest_rect, packed, vox_cur,
                           translator, pinned_active, &drawn)) return fallback();
        g_VoxelDirty.Expand(surf_buf, surf_w, surf_h, drawn);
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
    FlushPendingVoxelForRender();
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
    FlushPendingVoxelForRender();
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
        // Keep the parallel scan selective when the vtable points at one of our AVX2 wrappers.
        auto const *self = reinterpret_cast<const void *>(obj);
        if (detach_fn == reinterpret_cast<Address>(&FastInfantryPgi)) return FootPgiMayReference(self, target, all, 0);
        if (detach_fn == reinterpret_cast<Address>(&FastUnitPgi)) return FootPgiMayReference(self, target, all, 1);
        if (detach_fn == reinterpret_cast<Address>(&FastAircraftPgi)) return FootPgiMayReference(self, target, all, 2);
        if (detach_fn == reinterpret_cast<Address>(&FastAnimPgi)) return Avx2PgiMayReferenceAnim(self, target);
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
    if (!r || r->origin != layer_sort_hook || !features.layer_sort
        || !(features.fast_sort_y || g_SortYObjOk || g_SortYAnimOk) || r->EBX != 0 || !r->EBP) return 0;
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
