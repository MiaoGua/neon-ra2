// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors

#include "syringe_plugin.h"
#include "mt_runtime.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ddraw.h>
#include <cmath>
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
        {sidebar_hook, 6, "MTSidebarPresent"},
        {dsurface_blit_hook, 8, "MTDSurfaceBlit"},
        {xsurface_blit_hook, 7, "MTXSurfaceBlit"},
        {xsurface_fill_hook, 7, "MTXSurfaceFillRect"},
        {voxel_blit_hook, 6, "MTVoxelCacheBlit"},
        {voxel_reset_hook, 5, "MTVoxelCacheReset"},
        {layer_sort_hook, 7, "MTLayerSort"},
        {reveal_area1_hook, 5, "MTRevealArea1"},
        {reveal_area3_hook, 6, "MTRevealArea3"}
    };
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
    constexpr auto md = L".\\RA2MD.INI", mo = L".\\RA2MO.INI";
    auto flag = [&](const wchar_t *name, bool fallback) {
        wchar_t inherited[32]{}, value[32]{};
        GetPrivateProfileStringW(section, name, L"", inherited, 32, mo);
        GetPrivateProfileStringW(section, name, inherited, value, 32, md);
        if (!_wcsicmp(value, L"true") || !_wcsicmp(value, L"yes") || !wcscmp(value, L"1")) return true;
        if (!_wcsicmp(value, L"false") || !_wcsicmp(value, L"no") || !wcscmp(value, L"0")) return false;
        return fallback;
    };
    PluginSettings s;
    s.allow_unknown = flag(L"AllowUnknownHost", false);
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
    s.workers = static_cast<int>(GetPrivateProfileIntW(section, L"WorkerThreads",
        GetPrivateProfileIntW(section, L"WorkerThreads", 0, mo), md));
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

const RetailPaths &Features() {
    static const RetailPaths features = [] {
        auto settings = ReadSettings();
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
        if (paths.targeting || paths.AnyParallel() || paths.voxel_cache || paths.reveal_area1 || paths.reveal_area3) {
            HMODULE pinned{};
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(&MTSyringeHooks), &pinned)) {
                return RetailPaths{};
            }
            if (paths.AnyParallel()) {
                MTRuntime::Configure(settings.workers, settings.enable_render, false, settings.enable_combat);
            }
        }
        return paths;
    }();
    return features;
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

using QueryInt = int (__thiscall *)(Address);
using QueryType = Address (__thiscall *)(Address);
using CombatDamage = int (__thiscall *)(Address, int);
using HumanPlayer = bool (__thiscall *)(Address);
using CanTarget = bool (__thiscall *)(Address, int, int, int, Address, int &, int, Address);

struct GroundScan {
    Address attacker, stack;
    int method, mask, zone;
    Address coord;
    bool controlled, enemy_only;
    BestTarget<Address> best;

    explicit GroundScan(const SyringeRegisters &r)
        : attacker(r.ESI), stack(r.ESP), method(Read<int>(stack, 0x70)), mask(Read<int>(stack, 0x14)),
          zone(Read<int>(stack, 0x3C)), coord(r.EBP),
          controlled(Read<unsigned char>(stack, 0x13) != 0), enemy_only(Read<unsigned char>(stack, 0x78) != 0),
          best{Read<Address>(stack, 0x20), Read<int>(stack, 0x1C)} {}

    static int Count() { return Read<int>(technos, 0x10); }
    static Address ObjectAt(int i) { return Read<const Address *>(technos, 4)[i]; }
    static GroundCandidate Describe(Address object) { return ReadCandidate(object); }

    bool AllowsFriendly() const {
        if (controlled || Read<unsigned char>(attacker, 0x298)) return true;
        auto type = Method<QueryType>(attacker, 0x84)(attacker);
        if (Read<unsigned char>(type, 0x6C0)) return true;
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

    void Score(Address object) {
        best.Consider(object, [&](Address candidate, int &value) {
            return reinterpret_cast<CanTarget>(0x6F7CA0)(attacker, method, mask, -1, candidate, value, zone, coord);
        });
    }

    unsigned Resume(SyringeRegisters &r, int index) const {
        Write(stack, best.object, 0x20);
        Write(stack, best.score, 0x1C);
        if (index >= Read<int>(technos, 0x10)) return 0x6F9DA1;
        r.EBX = index;
        r.EBP = coord;
        return 0x6F9C7A;
    }
};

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

struct CellWord {
    short x, y;
};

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

extern "C" __declspec(dllexport) std::uint32_t __cdecl MTSyringeInspectModule(const void *mapped_base,
                                                                              std::uint64_t disk_size) {
    return InspectMappedModule(reinterpret_cast<Address>(mapped_base), disk_size, ReadSettings()).Mask();
}

extern "C" __declspec(dllexport) unsigned __cdecl MTGroundScan(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != ground_hook || !features.targeting) return 0;
    if (!features.whole_loop || r->EBX != 0 || !RetailTechnoTable(r->ESI)) {
        return features.owner_check ? CheckOwner(*r) : 0;
    }
    int count = Read<int>(technos, 0x10);
    if (count < 64) return 0;
    static thread_local bool busy = false;
    if (busy) return 0;
    busy = true;
    struct Reset { bool &flag; ~Reset() { flag = false; } } reset{busy};
    GroundScan scan(*r);
    static thread_local GroundIndex snapshot;
    int const workers = MTRuntime::Is_Combat_Enabled() ? MTRuntime::Worker_Count() : 1;
    int const grain = GroundGrain(count, workers);
    int next = ScanGround(snapshot, scan, features.stable, features.stable, [&](int n, auto work) {
        if (workers > 1 && !MTRuntime::In_Parallel_Region()) {
            MTRuntime::Parallel_For(n, grain, [&](int begin, int end, int) { work(begin, end); });
        } else {
            work(0, n);
        }
    });
    return next < 0 ? 0 : scan.Resume(*r, next);
}

extern "C" __declspec(dllexport) unsigned __cdecl MTSidebarPresent(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != sidebar_hook || !features.sidebar) return 0;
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

extern "C" __declspec(dllexport) unsigned __cdecl MTDSurfaceBlit(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != dsurface_blit_hook || !features.dsurface_blit) return 0;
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
    bool const copied = ParallelBlitRows(dst_ptr, static_cast<int>(dst.lPitch), src_ptr, static_cast<int>(src.lPitch),
        drect.width, drect.height, 2, [](int h, auto work) {
            MTRuntime::Parallel_For(h, 32, [&](int y0, int y1, int) { work(y0, y1); });
        });
    if (!copied) return 0;
    r->EAX = 0;
    return 0x004BB5C6;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTXSurfaceBlit(SyringeRegisters *r) {
    const auto &features = Features();
    if (!r || r->origin != xsurface_blit_hook || !features.xsurface_blit) return 0;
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
    bool const copied = ParallelBlitRows(dst_ptr, dst_view.pitch, src_ptr, src_view.pitch,
        drect.width, drect.height, dst_view.bpp, [](int h, auto work) {
            MTRuntime::Parallel_For(h, 32, [&](int y0, int y1, int) { work(y0, y1); });
        });
    if (!copied) return 0;
    r->EAX = 1;
    return 0x007BBE06;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTXSurfaceFillRect(SyringeRegisters *r) {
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
    return filled ? 0x007BB31C : 0;
}

extern "C" __declspec(dllexport) unsigned __cdecl MTVoxelCacheReset(SyringeRegisters *r) {
    if (r && r->origin == voxel_reset_hook) {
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
