// SPDX-License-Identifier: MIT

#include "syringe_plugin.h"
#include "mt_runtime.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>

#ifdef _M_IX86
#include "always.h"
#include "vectornorm.h"
#include "dialog.h"
#include "geometry.h"
#include "techno.h"
#include "infantry.h"
#include "infatype.h"
#include "unit.h"
#include "anim.h"
#include "building.h"
#include "builtype.h"
#include "convert.h"
#include "bsurface.h"
#include "dsurface.h"
#include "stbuffer.h"
#include "layer.h"
#include "cell.h"
#include "map.h"
#include "rules.h"

struct ConvertLayoutProbe : ConvertClass {
    static constexpr std::size_t OffBBP() { return offsetof(ConvertLayoutProbe, BBP); }
    static constexpr std::size_t OffPlain() { return offsetof(ConvertLayoutProbe, PlainBlitter); }
    static constexpr std::size_t OffRLETrans() { return offsetof(ConvertLayoutProbe, RLETransBlitter); }
    static constexpr std::size_t OffTranslator() { return offsetof(ConvertLayoutProbe, Translator); }
};

struct BSurfaceLayoutProbe : BSurface {
    static constexpr std::size_t OffWidth() { return offsetof(BSurfaceLayoutProbe, Width); }
    static constexpr std::size_t OffHeight() { return offsetof(BSurfaceLayoutProbe, Height); }
    static constexpr std::size_t OffLockCount() { return offsetof(BSurfaceLayoutProbe, LockCount); }
    static constexpr std::size_t OffBBP() { return offsetof(BSurfaceLayoutProbe, BBP); }
    static constexpr std::size_t OffBuff() { return offsetof(BSurfaceLayoutProbe, Buff); }
};

struct DSurfaceLayoutProbe : DSurface {
    static constexpr std::size_t OffBPP() { return offsetof(DSurfaceLayoutProbe, BytesPerPixel); }
    static constexpr std::size_t OffLockPtr() { return offsetof(DSurfaceLayoutProbe, LockPtr); }
    static constexpr std::size_t OffIsPrimary() { return offsetof(DSurfaceLayoutProbe, IsPrimary); }
    static constexpr std::size_t OffSurfacePtr() { return offsetof(DSurfaceLayoutProbe, SurfacePtr); }
    static constexpr std::size_t OffDesc() { return offsetof(DSurfaceLayoutProbe, Description); }
};

struct LayerLayoutProbe : LayerClass {
    static constexpr std::size_t OffVector() { return offsetof(LayerLayoutProbe, Vector); }
    static constexpr std::size_t OffActiveCount() { return offsetof(LayerLayoutProbe, ActiveCount); }
};

static_assert(offsetof(ObjectClass, Strength) == 0x6C && offsetof(ObjectClass, IsInLimbo) == 0x81);
static_assert(offsetof(ObjectClass, Layer) == 0x94 && offsetof(ObjectClass, Position) == 0x9C);
static_assert(offsetof(TechnoClass, House) == 0x21C && offsetof(TechnoClass, Berzerk) == 0x298);
static_assert(offsetof(TechnoTypeClass, AttackFriendlies) == 0x6C0 && offsetof(InfantryClass, Class) == 0x6C0);
static_assert(offsetof(InfantryTypeClass, IsEngineer) == 0xEC3);
static_assert(offsetof(HouseClass, HeapID) == 0x30 && offsetof(HouseClass, Enemy) == 0x5600);
static_assert(offsetof(UnitClass, TerrainPalette) == 0x6D3);
static_assert(offsetof(AnimClass, OwnerObject) == 0xCC && offsetof(AnimClass, YSortAdjust) == 0x104);
static_assert(offsetof(BuildingClass, Class) == 0x520);
static_assert(offsetof(BuildingTypeClass, IsGate) == 0x16B7 && offsetof(BuildingTypeClass, IsTurretAnimAVoxel) == 0x16C5);
static_assert(sizeof(StaticBufferClass::Entry) == 12);
static_assert(offsetof(StaticBufferClass::Entry, X) == 0 && offsetof(StaticBufferClass::Entry, Y) == 2);
static_assert(offsetof(StaticBufferClass::Entry, Width) == 4 && offsetof(StaticBufferClass::Entry, Height) == 6);
static_assert(offsetof(StaticBufferClass::Entry, Data) == 8);
static_assert(ConvertLayoutProbe::OffBBP() == 0x04 && ConvertLayoutProbe::OffPlain() == 0x08);
static_assert(ConvertLayoutProbe::OffRLETrans() == 0xD0 && ConvertLayoutProbe::OffTranslator() == 0x174);
static_assert(BSurfaceLayoutProbe::OffWidth() == 0x04 && BSurfaceLayoutProbe::OffHeight() == 0x08);
static_assert(BSurfaceLayoutProbe::OffLockCount() == 0x0C && BSurfaceLayoutProbe::OffBBP() == 0x10);
static_assert(BSurfaceLayoutProbe::OffBuff() == 0x14);
static_assert(DSurfaceLayoutProbe::OffBPP() == 0x10 && DSurfaceLayoutProbe::OffLockPtr() == 0x14);
static_assert(DSurfaceLayoutProbe::OffIsPrimary() == 0x18 && DSurfaceLayoutProbe::OffSurfacePtr() == 0x1C);
static_assert(DSurfaceLayoutProbe::OffDesc() == 0x20);
static_assert(LayerLayoutProbe::OffVector() == 0x04 && LayerLayoutProbe::OffActiveCount() == 0x10);
static_assert(offsetof(CellClass, CellID) == 0x24 && offsetof(CellClass, Height) == 0x11B);
static_assert(offsetof(CellClass, ShadowFrame) == 0x120 && offsetof(CellClass, VisibilityChanged) == 0x138);
static_assert(offsetof(MapClass, PlayRect) + offsetof(Rect, Width) == 0xF4);
static_assert(offsetof(MapClass, PlayRect) + offsetof(Rect, Height) == 0xF8);
static_assert(offsetof(RulesClass, IsRevealByHeight) == 0x17EE);
#endif

namespace fs = std::filesystem;
using namespace ra2mt;

namespace {

void Require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

struct House { int id; };
struct Techno {
    int house, layer, strength, x, y, threat;
    bool limbo;
};

struct Battle {
    std::array<House, 4> houses{{{0}, {1}, {2}, {3}}};
    std::vector<Techno> units;
    int enemy = 2;
    unsigned allies = 2;
    bool healing = false, engineer = false, attack_friends = false, berserk = false, controlled = false;
    bool allies_only = false, enemy_only = false, hooked = false, mutate = false;
    BestTarget<int> best{-2, 4};
    std::vector<int> calls;
    std::thread::id main = std::this_thread::get_id();

    int Count() const { return static_cast<int>(units.size()); }
    int ObjectAt(int i) const { return i; }
    GroundCandidate Describe(int i) const {
        auto &u = units[i];
        return {houses[u.house].id, u.x, u.y, u.layer == 2, u.limbo, u.strength == 0};
    }
    std::optional<GroundRelations> Relations() const {
        return GroundRelations::For(0, allies, allies_only, enemy_only, enemy);
    }
    bool AllowsFriendly() const {
        return healing || engineer || attack_friends || berserk || controlled;
    }
    void Score(int i) {
        Require(std::this_thread::get_id() == main, "scoring callback ran on a worker");
        calls.push_back(i);
        best.Consider(i, [&](int j, int &value) {
            auto u = units[j];
            if (mutate && calls.size() == 1) {
                units[4].house = 2;
                units[6].layer = 3;
                allies |= 1u << 3;
                units.push_back({2, 2, 1, 0, 0, 200, false});
            }
            if (!hooked && (u.limbo || u.strength == 0)) return false;
            value = hooked && u.limbo ? 100 : u.threat;
            return value >= 0;
        });
    }

    void RetailLoop() {
        for (int i = 0; i < Count(); ++i) {
            auto &u = units[i];
            int owner = houses[u.house].id;
            bool ally = owner == 0 || (allies & (1u << owner));
            if (ally && !healing && !engineer && !attack_friends && !berserk && !controlled) continue;
            if (u.layer != 2 || (enemy_only && owner != enemy) || (allies_only && !ally)) continue;
            Score(i);
        }
    }
};

void Targeting() {
    Require(GroundGrain(100, 8) == 64 && GroundGrain(4096, 8) == 128 && GroundGrain(16384, 4) == 256,
            "unexpected dynamic ground scan grain");

    SyringeRegisters regs{};
    OwnerResult(regs, 100, 200, 0x3710, 0x3710, 3, 3, 0);
    Require(regs.EAX == 0x3701 && regs.ECX == 200 && regs.EDX == 100 && regs.EDI == 200, "own house registers");
    OwnerResult(regs, 100, 200, 1, 2, 3, 3, 0);
    Require(regs.EAX == 1 && regs.ECX == 3 && regs.EDX == 100, "equal house IDs");
    OwnerResult(regs, 100, 200, 1, 2, 3, -1, ~0u);
    Require(regs.EAX == 0xFFFFFF00 && regs.ECX == 3 && regs.EDX == 100, "neutral house");
    OwnerResult(regs, 100, 200, 1, 2, 3, 31, 0x80004000);
    Require(regs.EAX == 0x80004001 && regs.ECX == 31 && regs.EDX == 0x80000000, "high alliance bit");
    OwnerResult(regs, 100, 200, 1, 2, 3, 30, 0x80004000);
    Require(regs.EAX == 0x80004000 && regs.ECX == 30 && regs.EDX == 0x40000000, "hostile house");
    Battle setup;
    for (int i = 0; i < 4096; ++i) {
        setup.units.push_back({i % 4, i % 11 == 0 ? 3 : 2, i % 31 == 0 ? 1 : 0,
                               ((i / 8) % 520 - 1) * 256, (i % 300) * 256, (i % 17) - 1, i % 5 == 0});
    }
    GroundIndex index;
    auto serial = [](int n, auto work) { work(0, n); };
    MTRuntime::Configure(4, true, false);
    auto parallel = [](int n, auto work) {
        int const grain = GroundGrain(n, MTRuntime::Worker_Count());
        MTRuntime::Parallel_For(n, grain, [&](int begin, int end, int) { work(begin, end); });
    };
    for (int mode = 0; mode < 96; ++mode) {
        auto game = setup;
        game.healing = mode % 6 == 1;
        game.engineer = mode % 6 == 2;
        game.attack_friends = mode % 6 == 3;
        game.berserk = mode % 6 == 4;
        game.controlled = mode % 6 == 5;
        game.enemy_only = (mode / 6 & 1) != 0;
        game.allies_only = (mode / 6 & 2) != 0;
        game.hooked = (mode / 6 & 4) != 0;
        if (mode / 6 & 8) game.enemy = -1;
        auto reference = game;
        reference.RetailLoop();
        Require(ScanGround(index, game, !game.hooked, !game.hooked, parallel) == game.Count(), "scan incomplete");
        Require(game.best.object == reference.best.object && game.best.score == reference.best.score, "target mismatch");
        auto expected = reference.calls;
        if (!game.hooked) std::erase_if(expected, [&](int i) { return game.units[i].limbo || !game.units[i].strength; });
        Require(game.calls == expected, "scorer order or eligibility mismatch");
        if (!mode) {
            Require(game.calls.size() * 10 < reference.calls.size(), "sparse workload did not reduce scorer calls");
            std::printf("Sparse ground scan: %zu -> %zu scorer calls, winning index %d, score %d\n",
                        reference.calls.size(), game.calls.size(), game.best.object, game.best.score);
        }
    }

    auto unaligned_game = setup;
    auto unaligned_ref = setup;
    unaligned_ref.RetailLoop();
    auto unaligned_parallel = [](int n, auto work) {
        MTRuntime::Parallel_For(n, 17, [&](int begin, int end, int) { work(begin, end); });
    };
    Require(ScanGround(index, unaligned_game, false, false, unaligned_parallel) == unaligned_game.Count(),
            "unaligned slab scan incomplete");
    Require(unaligned_game.calls == unaligned_ref.calls && unaligned_game.best.object == unaligned_ref.best.object,
            "unaligned slab bitset mismatch");
    Require((index.HouseWord(2, 0) & (UINT64_C(1) << 2)) != 0, "flat house bitset missing expected unit");

    Battle shrink_hi, shrink_lo;
    shrink_hi.units.assign(110, {2, 2, 1, 0, 0, 10, false});
    shrink_lo.units.assign(75, {2, 2, 1, 0, 0, 10, false});
    auto grain10 = [](int n, auto work) {
        MTRuntime::Parallel_For(n, 10, [&](int begin, int end, int) { work(begin, end); });
    };
    Require(ScanGround(index, shrink_hi, true, true, grain10) == 110, "shrink prefill scan incomplete");
    Require(ScanGround(index, shrink_lo, true, true, grain10) == 75, "shrink unaligned scan incomplete");
    Require(shrink_lo.calls.size() == 75 && shrink_lo.calls.back() == 74, "unaligned shrink visited stale tail bits");
    for (int h = 0; h < 32; ++h) {
        Require((index.HouseWord(h, 1) >> (75 - 64)) == 0, "unaligned shrink left stale house bits");
    }

    Require(CompatibleRetailPe(0x00400000, 0x00793000, 0x3BDF544E, 4813072, false),
            "retail 0x793000 SizeOfImage rejected");
    Require(!CompatibleRetailPe(0x00400000, 0x00792FFF, 0x3BDF544E, 4813072, true),
            "undersized PE image accepted");
    Require(!CompatibleRetailPe(0x10000000, 0x00793000, 0x3BDF544E, 4813072, true),
            "non-0x400000 ImageBase accepted");

    Battle tied;
    tied.units.assign(8, {2, 2, 1, 0, 0, 4, false});
    ScanGround(index, tied, true, true, serial);
    Require(tied.best.object == -2, "equal ground score displaced prior aircraft winner");
    tied.units[1].threat = tied.units[7].threat = 10;
    ScanGround(index, tied, true, true, serial);
    Require(tied.best.object == 1, "later equal ground score won");
    tied.calls.clear();
    tied.best = {-2, 4};
    tied.hooked = tied.mutate = true;
    tied.units[4].house = 1;
    tied.units[2].limbo = true;
    auto ref = tied;
    ref.RetailLoop();
    ScanGround(index, tied, false, false, serial);
    Require(tied.calls == ref.calls && tied.best.object == 8 && ref.best.object == 8,
            "mod callback changed a later candidate or vector allocation");
    Battle sparse;
    sparse.hooked = sparse.mutate = true;
    sparse.units.assign(128, {2, 3, 1, 0, 0, 10, false});
    sparse.units.back().layer = 2;
    auto sparse_ref = sparse;
    sparse_ref.RetailLoop();
    ScanGround(index, sparse, false, false, parallel);
    Require(sparse.calls == sparse_ref.calls && sparse.best.object == 128, "snapshot missed appended candidate");
    MTRuntime::Shutdown();
}

void Presentation() {
    constexpr unsigned w = 168, h = 2160, pitch = 3840 * 2;
    constexpr unsigned x = 3840 - w;
    std::vector<unsigned char> sidebar((w * 2 + 8) * h, 71), primary(pitch * h, 17);
    Pixels16 src{sidebar.data(), w, h, w * 2 + 8}, dst{primary.data(), 3840, h, pitch};
    MTRuntime::Configure(4, true, false);
    auto parallel = [](int n, auto work) {
        MTRuntime::Parallel_For(n, 64, [&](int b, int e, int) { work(b, e); });
    };
    unsigned submitted = 0;
    auto start = std::chrono::steady_clock::now();
    for (int frame = 0; frame < 120; ++frame) {
        if (frame == 20) sidebar[0]++;
        if (frame == 40) sidebar[6 * src.pitch + 16]++;
        if (frame == 60) sidebar[(h - 1) * src.pitch + w * 2 - 1]++;
        if (frame == 80) primary[50 * pitch + x * 2]++;
        bool changed = frame == 0 || frame == 20 || frame == 40 || frame == 60 || frame == 80;
        bool skip_parallel = SidebarAlreadyVisible(src, dst, x, 0, parallel);
        bool skip_serial = SidebarAlreadyVisible(src, dst, x, 0);
        Require(skip_parallel == skip_serial && skip_parallel != changed, "sidebar change, expose or cursor pixel lost");
        if (!skip_parallel) {
            ++submitted;
            for (unsigned y = 0; y < h; ++y)
                std::memcpy(primary.data() + y * pitch + x * 2, sidebar.data() + y * src.pitch, w * 2);
        }
    }
    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    MTRuntime::Shutdown();
    Require(submitted == 5 && !SidebarAlreadyVisible(src, dst, x + 1, 0), "unexpected clipped copy");
    Require(!SidebarAlreadyVisible({nullptr, w, h, 0}, dst, 0, 0), "unreadable surface accepted");
    std::printf("3840x2160 CPU surfaces, 120 ticks: %u sidebar copies, 115 skipped, %.2f ms\n", submitted, ms);
}

void SurfaceBlitAndFill() {
    BoxRect const u = WestwoodRectUnion({10, 20, 30, 40}, {25, 30, 30, 40});
    Require(u.x == 10 && u.y == 20 && u.width == 46 && u.height == 51, "Westwood dirty rect union +1 mismatch");
    BoxRect const u_empty = WestwoodRectUnion({0, 0, 0, 0}, {5, 6, 7, 8});
    Require(u_empty.x == 5 && u_empty.y == 6 && u_empty.width == 7 && u_empty.height == 8, "empty dirty rect union failed");

    BoxRect d{-4, -2, 20, 16}, s{2, 3, 20, 16};
    Require(BlitClip(d, {0, 0, 18, 15}, s, {0, 0, 24, 24}), "valid unscaled BlitClip rejected");
    Require(d.x == 0 && d.y == 0 && d.width == 16 && d.height == 14 && s.x == 6 && s.y == 5, "BlitClip coordinates wrong");

    MTRuntime::Configure(4, true, false);
    auto parallel = [](int h, auto work) {
        MTRuntime::Parallel_For(h, 32, [&](int y0, int y1, int) { work(y0, y1); });
    };

    std::vector<unsigned char> small_a(64 * 64 * 2, 3), small_b(64 * 64 * 2, 0);
    Require(!ParallelBlitRows(small_b.data(), 128, small_a.data(), 128, 64, 64, 2, parallel),
            "sub-256KB blit accepted");
    Require(!ParallelFillRows(small_b.data(), 128, 64, 64, 2, 0x1234, parallel),
            "sub-256KB fill accepted");

    constexpr int w = 1025, h = 260, pitch16 = 2064;
    std::vector<unsigned char> src16(static_cast<std::size_t>(pitch16) * h);
    std::vector<unsigned char> dst16(static_cast<std::size_t>(pitch16) * h, 0xAA);
    for (std::size_t i = 0; i < src16.size(); ++i) src16[i] = static_cast<unsigned char>((i * 37u + 11u) & 0xFFu);

    Require(!ParallelBlitRows(src16.data() + pitch16, pitch16, src16.data(), pitch16, w, h - 1, 2, parallel),
            "overlapping surface memory accepted");
    Require(ParallelBlitRows(dst16.data(), pitch16, src16.data(), pitch16, w, h, 2, parallel),
            "large 16-bit parallel blit rejected");
    for (int y = 0; y < h; ++y) {
        Require(std::memcmp(dst16.data() + y * pitch16, src16.data() + y * pitch16, w * 2) == 0,
                "parallel 16-bit row copy mismatch");
        Require(dst16[y * pitch16 + w * 2] == 0xAA, "parallel blit overwrote pitch padding");
    }

    Require(ParallelFillRows(dst16.data() + 2, pitch16, w - 1, h, 2, 0x5A3C, parallel),
            "unaligned 16-bit parallel fill rejected");
    for (int y = 0; y < h; ++y) {
        const auto *row = dst16.data() + y * pitch16 + 2;
        for (int px = 0; px < w - 1; ++px) {
            std::uint16_t val = 0;
            std::memcpy(&val, row + px * 2, sizeof(val));
            Require(val == 0x5A3C, "parallel 16-bit fill value mismatch");
        }
    }

    std::vector<unsigned char> dst8(static_cast<std::size_t>(1040) * 300, 0x11);
    Require(ParallelFillRows(dst8.data(), 1040, 1024, 300, 1, 0x7E, parallel), "8-bit parallel fill rejected");
    for (int y = 0; y < 300; ++y) {
        for (int px = 0; px < 1024; ++px) Require(dst8[y * 1040 + px] == 0x7E, "8-bit fill byte mismatch");
        Require(dst8[y * 1040 + 1024] == 0x11, "8-bit fill overwrote stride padding");
    }
    MTRuntime::Shutdown();
}

void VoxelCacheAndSort() {
    std::array<unsigned char, 256> xlat{};
    for (int i = 0; i < 256; ++i) xlat[static_cast<std::size_t>(i)] = static_cast<unsigned char>((i * 3 + 7) & 0xFF);

    // Encode a 4x3 RLE sprite: row0=[0,0,5,6], row1=[9,0,0,0], row2=[1,2,3,4].
    std::vector<unsigned char> arena;
    auto push_row = [&](std::initializer_list<unsigned char> payload) {
        auto const bytes = static_cast<std::uint16_t>(2 + payload.size());
        arena.push_back(static_cast<unsigned char>(bytes & 0xFF));
        arena.push_back(static_cast<unsigned char>(bytes >> 8));
        arena.insert(arena.end(), payload.begin(), payload.end());
    };
    push_row({0, 2, 5, 6});
    push_row({9, 0, 3});
    push_row({1, 2, 3, 4});

    VoxelPoseCache cache;
    cache.SyncArena(arena.data(), arena.data() + arena.size(), 1);
    std::vector<unsigned char> surf(16 * 16, 0xEE);
    Require(cache.TryBlit(surf.data(), 16, 16, 16, {2, 2, 12, 12}, {1, 1, 4, 3},
                          arena.data(), arena.data() + arena.size(), xlat.data()),
            "cached voxel blit failed");
    Require(surf[3 * 16 + 3] == 0xEE && surf[3 * 16 + 5] == xlat[5] && surf[3 * 16 + 6] == xlat[6],
            "voxel row 0 transparency or translation mismatch");
    Require(surf[4 * 16 + 3] == xlat[9] && surf[4 * 16 + 4] == 0xEE, "voxel row 1 mismatch");
    Require(surf[5 * 16 + 3] == xlat[1] && surf[5 * 16 + 6] == xlat[4], "voxel row 2 mismatch");

    // Mutate arena bytes in-place: cached decode remains active until epoch reset or cursor rollback.
    arena[4] = 42;
    std::fill(surf.begin(), surf.end(), 0xEE);
    Require(cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 3},
                          arena.data(), arena.data() + arena.size(), xlat.data()),
            "second cached voxel blit failed");
    Require(surf[2] == xlat[5], "decoded voxel cache missed on repeat draw");
    cache.Reset();
    Require(cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 3},
                          arena.data(), arena.data() + arena.size(), xlat.data()),
            "post-reset voxel blit failed");
    Require(surf[2] == xlat[42], "voxel cache reset did not invalidate stale pose");

    VoxelPoseCache epoch_cache;
    arena[4] = 7;
    epoch_cache.SyncArena(arena.data(), arena.data() + arena.size(), 1);
    std::fill(surf.begin(), surf.end(), 0xEE);
    Require(epoch_cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 3},
                                arena.data(), arena.data() + arena.size(), xlat.data())
            && surf[2] == xlat[7], "initial epoch voxel blit mismatch");
    arena[4] = 99;
    epoch_cache.SyncArena(arena.data(), arena.data() + arena.size(), 2);
    std::fill(surf.begin(), surf.end(), 0xEE);
    Require(epoch_cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 3},
                                arena.data(), arena.data() + arena.size(), xlat.data())
            && surf[2] == xlat[99], "first external epoch bump collided with initial arena bind");

    std::vector<unsigned char> broken = {3, 0, 0};
    Require(!cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 1},
                           broken.data(), broken.data() + broken.size(), xlat.data()),
            "malformed RLE row accepted");

    constexpr int n = 2048;
    std::vector<int> items(n), orig_items(n), ref_items(n), keys(n), key_buf(n);
    for (int i = 0; i < n; ++i) {
        items[static_cast<std::size_t>(i)] = orig_items[static_cast<std::size_t>(i)] = ref_items[static_cast<std::size_t>(i)] = i;
        keys[static_cast<std::size_t>(i)] = ((i * 73) % 113) - 50;
    }
    for (int i = 0; i < n - 1; ++i) {
        int const o1 = ref_items[static_cast<std::size_t>(i + 1)];
        int const o2 = ref_items[static_cast<std::size_t>(i)];
        if (keys[static_cast<std::size_t>(o1)] < keys[static_cast<std::size_t>(o2)]) {
            ref_items[static_cast<std::size_t>(i + 1)] = o2;
            ref_items[static_cast<std::size_t>(i)] = o1;
        }
    }
    MTRuntime::Configure(4, true, false);
    auto sort_parallel = [](int count, auto work) {
        MTRuntime::Parallel_For(count, 256, [&](int b, int e, int) { work(b, e); });
    };
    Require(!TryLayerSort(items.data(), key_buf.data(), n, true,
                          [&](int id, int &out) {
                              if (id == 1337) return false;
                              out = keys[static_cast<std::size_t>(id)];
                              return true;
                          }, sort_parallel),
            "unknown Sort_Y override did not trigger native fallback");
    Require(items == orig_items, "aborted TryLayerSort mutated item vector");
    Require(TryLayerSort(items.data(), key_buf.data(), n, true,
                         [&](int id, int &out) {
                             out = keys[static_cast<std::size_t>(id)];
                             return true;
                         }, sort_parallel),
            "parallel TryLayerSort failed");
    MTRuntime::Shutdown();
    Require(items == ref_items, "TryLayerSort order diverged from retail LayerClass::Sort");
}

#ifdef _M_IX86
struct FixtureDirectory {
    fs::path original = fs::current_path();
    fs::path path = fs::temp_directory_path() / (L"ra2mt-" + std::to_wstring(GetCurrentProcessId())
                                                 + L"-" + std::to_wstring(GetTickCount64()));
    FixtureDirectory() {
        Require(fs::create_directory(path), "could not create isolated INI directory");
        fs::current_path(path);
    }
    ~FixtureDirectory() {
        fs::current_path(original);
        fs::remove(path / L"RA2MD.INI");
        fs::remove(path / L"RA2MO.INI");
        fs::remove(path);
    }
};

struct Signature {
    unsigned address, size;
    const char *name;
    std::array<unsigned char, 8> bytes;
};
constexpr Signature signatures[] = {
    {ground_hook,        6, "MTGroundScan",       {0x8B, 0x15, 0x7C, 0xEC, 0xA8, 0x00}},
    {sidebar_hook,       6, "MTSidebarPresent",   {0x8B, 0x0D, 0x00, 0x73, 0x88, 0x00}},
    {dsurface_blit_hook, 8, "MTDSurfaceBlit",     {0x8B, 0x44, 0x24, 0x78, 0x8B, 0x4C, 0x24, 0x38}},
    {xsurface_blit_hook, 7, "MTXSurfaceBlit",     {0x8B, 0x06, 0x8B, 0xCE, 0xFF, 0x50, 0x70}},
    {xsurface_fill_hook, 7, "MTXSurfaceFillRect", {0x8B, 0x07, 0x8B, 0xCF, 0xFF, 0x50, 0x70}},
    {voxel_blit_hook,    6, "MTVoxelCacheBlit",   {0x83, 0xEC, 0x50, 0x53, 0x55, 0x56}},
    {voxel_reset_hook,   5, "MTVoxelCacheReset",  {0xA1, 0x28, 0x14, 0xAC, 0x00}},
    {layer_sort_hook,    7, "MTLayerSort",        {0x8B, 0x45, 0x04, 0x8B, 0x74, 0x98, 0x04}},
    {reveal_area1_hook,  5, "MTRevealArea1",      {0x8B, 0xC6, 0x4E, 0x85, 0xC0}},
    {reveal_area3_hook,  6, "MTRevealArea3",      {0x8B, 0x44, 0x24, 0x20, 0x8B, 0xC8}}
};

struct Interval { unsigned begin, end; };
constexpr Interval protected_sites[] = {
    {0x40F271, 0x40F276}, {0x429E9B, 0x42C370},
    {0x4BA61B, 0x4BA621}, {0x4BD096, 0x4BD09C},
    {0x551A30, 0x551A36}, {0x552F79, 0x552F7F}, {0x55B5FF, 0x55B606},
    {0x5673A0, 0x5673A5}, {0x5678E0, 0x5678E6}, {0x567DA0, 0x567DA5}, {0x568413, 0x568419},
    {0x5F96B0, 0x5F96B6}, {0x5FACDF, 0x5FACE5},
    {0x6A6EB1, 0x6A6EB7}, {0x6A75B9, 0x6A75BF}, {0x6A7619, 0x6A761F},
    {0x6F398E, 0x6F3994}, {0x6F7CA0, 0x6F8960},
    {0x6F8EE3, 0x6F8EE9}, {0x6F8F1F, 0x6F8F25}, {0x6F90F8, 0x6F90FE},
    {0x6F9039, 0x6F903E}, {0x6F9AF4, 0x6F9AFA}, {0x6F9B7E, 0x6F9B83}, {0x6F9BAE, 0x6F9BB8},
    {0x6F9C67, 0x6F9C6C}, {0x6F9CE9, 0x6F9CF3}, {0x6F9D13, 0x6F9D1A},
    {0x7072A1, 0x7072A7}, {0x7077EE, 0x7077F4},
    {0x70CD10, 0x70D0D0}, {0x71C730, 0x71C900}, {0x73B4A0, 0x73C144},
    {0x7B9510, 0x7B9516}, {0x7BB445, 0x7BB44B}, {0x7C89D4, 0x7C89DA}
};

template<class T>
T FileRecord(const std::vector<char> &file, std::size_t offset) {
    Require(offset <= file.size() && sizeof(T) <= file.size() - offset, "truncated PE image");
    T value;
    std::memcpy(&value, file.data() + offset, sizeof(T));
    return value;
}

unsigned CheckExternalHookSection(const std::vector<char> &file, const char *label) {
    auto dos = FileRecord<IMAGE_DOS_HEADER>(file, 0);
    Require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0, "invalid external PE DOS header");
    auto pe = FileRecord<IMAGE_NT_HEADERS32>(file, static_cast<std::size_t>(dos.e_lfanew));
    Require(pe.Signature == IMAGE_NT_SIGNATURE && pe.FileHeader.Machine == IMAGE_FILE_MACHINE_I386,
            "external plugin is not PE32 x86");
    std::size_t const table = static_cast<std::size_t>(dos.e_lfanew)
        + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) + pe.FileHeader.SizeOfOptionalHeader;
    unsigned checked = 0;
    for (unsigned n = 0; n < pe.FileHeader.NumberOfSections; ++n) {
        auto s = FileRecord<IMAGE_SECTION_HEADER>(file, table + n * sizeof(IMAGE_SECTION_HEADER));
        if (std::memcmp(s.Name, ".syhks00", 8) != 0) continue;
        unsigned const limit = std::min<unsigned>(s.Misc.VirtualSize, s.SizeOfRawData);
        Require(s.PointerToRawData <= file.size() && limit <= file.size() - s.PointerToRawData,
                "truncated external .syhks00 section");
        for (unsigned off = 0; off + 16 <= limit; off += 16) {
            auto const addr = FileRecord<std::uint32_t>(file, s.PointerToRawData + off);
            auto const raw_size = FileRecord<std::uint32_t>(file, s.PointerToRawData + off + 4);
            if (!addr && !raw_size) continue;
            unsigned const span = std::max<unsigned>(raw_size, 5u);
            for (const auto &our : signatures) {
                if (our.address < addr + span && addr < our.address + our.size) {
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), "hook overlap with %s at 0x%08X (%s @ 0x%08X)",
                                  label, addr, our.name, our.address);
                    throw std::runtime_error(msg);
                }
            }
            ++checked;
        }
    }
    Require(checked > 0, "external DLL contains no .syhks00 hook records");
    return checked;
}

void VerifyExternalHookBufferSelfTest() {
    std::vector<char> mock(0x400, 0);
    IMAGE_DOS_HEADER dos{};
    dos.e_magic = IMAGE_DOS_SIGNATURE;
    dos.e_lfanew = 0x80;
    std::memcpy(mock.data(), &dos, sizeof(dos));
    IMAGE_NT_HEADERS32 nt{};
    nt.Signature = IMAGE_NT_SIGNATURE;
    nt.FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
    nt.FileHeader.NumberOfSections = 1;
    nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER32);
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    nt.OptionalHeader.ImageBase = 0x10000000;
    std::memcpy(mock.data() + 0x80, &nt, sizeof(nt));
    IMAGE_SECTION_HEADER sec{};
    std::memcpy(sec.Name, ".syhks00", 8);
    sec.VirtualAddress = 0x1000;
    sec.Misc.VirtualSize = 32;
    sec.PointerToRawData = 0x200;
    sec.SizeOfRawData = 32;
    std::memcpy(mock.data() + 0x80 + sizeof(nt), &sec, sizeof(sec));

    auto write_rec = [&](std::size_t slot, std::uint32_t addr, std::uint32_t sz) {
        std::memcpy(mock.data() + 0x200 + slot * 16, &addr, 4);
        std::memcpy(mock.data() + 0x200 + slot * 16 + 4, &sz, 4);
    };
    write_rec(0, 0x00551A30, 6);
    write_rec(1, 0x006F398E, 6);
    Require(CheckExternalHookSection(mock, "mock-clean") == 2, "clean external .syhks00 rejected");

    write_rec(1, dsurface_blit_hook + 4, 5);
    bool caught = false;
    try {
        CheckExternalHookSection(mock, "mock-collide");
    } catch (const std::runtime_error &) {
        caught = true;
    }
    Require(caught, "colliding external .syhks00 was not rejected");
}

bool RetailBytes(const fs::path &path) {
    if (!fs::exists(path)) {
        std::puts("Retail image absent, skipped on-disk signatures");
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    std::vector<char> file{std::istreambuf_iterator<char>(in), {}};
    auto dos = FileRecord<IMAGE_DOS_HEADER>(file, 0);
    Require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0, "invalid DOS header");
    auto pe = FileRecord<IMAGE_NT_HEADERS32>(file, dos.e_lfanew);
    Require(pe.Signature == IMAGE_NT_SIGNATURE && pe.FileHeader.Machine == IMAGE_FILE_MACHINE_I386
            && CompatibleRetailPe(pe.OptionalHeader.ImageBase, pe.OptionalHeader.SizeOfImage,
                                  pe.FileHeader.TimeDateStamp, file.size(), false),
            "unexpected retail PE");
    std::size_t table = dos.e_lfanew + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) + pe.FileHeader.SizeOfOptionalHeader;
    for (unsigned n = 0; n < pe.FileHeader.NumberOfSections; ++n) {
        auto s = FileRecord<IMAGE_SECTION_HEADER>(file, table + n * sizeof(IMAGE_SECTION_HEADER));
        if (std::memcmp(s.Name, ".text\0\0\0", 8)) continue;
        for (const auto &sig : signatures) {
            unsigned off = sig.address - pe.OptionalHeader.ImageBase - s.VirtualAddress;
            Require(off < s.Misc.VirtualSize && sig.size <= s.Misc.VirtualSize - off && off < s.SizeOfRawData
                    && sig.size <= s.SizeOfRawData - off, "hook outside retail .text");
            auto pos = static_cast<std::uint64_t>(s.PointerToRawData) + off;
            Require(pos + sig.size <= file.size() && !std::memcmp(file.data() + pos, sig.bytes.data(), sig.size),
                    "retail hook instructions differ");
        }
        Require(s.Misc.VirtualSize <= s.SizeOfRawData && s.PointerToRawData < file.size()
                && s.Misc.VirtualSize <= file.size() - s.PointerToRawData, "truncated retail code");
        std::uint32_t hash = 2166136261u;
        for (unsigned i = 0; i < s.Misc.VirtualSize; ++i)
            hash = (hash ^ static_cast<unsigned char>(file[s.PointerToRawData + i])) * 16777619u;
        return hash == 0x42056010 || hash == 0x177F7D86;
    }
    throw std::runtime_error("retail .text missing");
}

// Exercise the retail scorer's early exits with small, resource-free virtual methods.
struct alignas(4) MockRetailTechno {
    std::array<std::uintptr_t, 0x400 / 4> words{};
    std::array<unsigned char, 0xD30> static inline type{};
    static inline void *weapon = nullptr;
    static inline int scored = 0;
    static int __fastcall BuildingType() { return 6; }
    static void *__fastcall Type() { return type.data(); }
    static bool __fastcall Renovator() { ++scored; return false; }
    static int __fastcall SelectWeapon(void *, void *, void *) { return 0; }
    static void *__fastcall WeaponSlot(void *, void *, int) { return &weapon; }
};

void RetailBenchmark(const fs::path &path) {
    auto image = LoadLibraryExW(path.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    Require(image != nullptr, "could not map the retail benchmark image");
    auto base = reinterpret_cast<std::uintptr_t>(image);
    auto inspect_cfg = [&](const PluginSettings &cfg, unsigned changed, bool patch_our_hooks = false) {
        auto bytes = reinterpret_cast<const unsigned char *>(image);
        return InspectRetail(cfg, [&](unsigned begin, unsigned end, unsigned hash) {
            for (unsigned i = begin; i < end; ++i) {
                unsigned char b = bytes[i - 0x400000] ^ static_cast<unsigned char>(i == changed);
                if (patch_our_hooks) {
                    for (const auto &sig : signatures) {
                        if (i >= sig.address && i < sig.address + sig.size) b = 0xE9;
                    }
                }
                hash = (hash ^ b) * 16777619u;
            }
            return hash;
        }, [&](unsigned va) { return *reinterpret_cast<const unsigned *>(bytes + (va - 0x400000)); });
    };
    PluginSettings defaults{};
    auto original_paths = inspect_cfg(defaults, 0, false);
    auto hooked_paths = inspect_cfg(defaults, 0, true);
    Require(original_paths.stable && original_paths.whole_loop && original_paths.sidebar
            && original_paths.dsurface_blit && original_paths.xsurface_blit && original_paths.xsurface_fill
            && original_paths.voxel_cache && original_paths.layer_sort && original_paths.fast_sort_y
            && original_paths.reveal_area1 && original_paths.reveal_area3 && original_paths.parallel_sight
            && !original_paths.owner_check, "retail Stage-4 paths disabled");
    Require(hooked_paths.stable && hooked_paths.whole_loop && hooked_paths.sidebar
            && hooked_paths.dsurface_blit && hooked_paths.xsurface_blit && hooked_paths.xsurface_fill
            && hooked_paths.voxel_cache && hooked_paths.layer_sort && hooked_paths.fast_sort_y
            && hooked_paths.reveal_area1 && hooked_paths.reveal_area3,
            "installed Syringe hook bytes invalidated InspectRetail split hashes");

    auto scorer_patch = inspect_cfg(defaults, 0x6F7D3D);
    auto layer_patch = inspect_cfg(defaults, 0x6F9D13);
    auto combat_dmg_patch = inspect_cfg(defaults, 0x6F398E);
    auto ext_text_patch = inspect_cfg(defaults, 0x410000);
    auto ares_sort_patch = inspect_cfg(defaults, 0x551A30);
    auto ares_rev1_patch = inspect_cfg(defaults, 0x5673A0);
    auto ares_rev3_patch = inspect_cfg(defaults, 0x567DA0);
    Require(!scorer_patch.stable && scorer_patch.whole_loop && scorer_patch.sidebar, "patched scorer bypassed");
    Require(!layer_patch.whole_loop && layer_patch.targeting && layer_patch.sidebar, "patched layer bypassed");
    Require(combat_dmg_patch.whole_loop && combat_dmg_patch.stable, "Combat_Damage hook killed whole_loop");
    Require(ext_text_patch.whole_loop && ext_text_patch.stable, "external .text hook killed stable path");
    Require(!ares_sort_patch.layer_sort && ares_sort_patch.voxel_cache, "LayerClass::Sort entry hook not detected");
    Require(!ares_rev1_patch.reveal_area1 && ares_rev1_patch.reveal_area3, "RevealArea1 entry hook not detected");
    Require(!ares_rev3_patch.reveal_area3 && ares_rev3_patch.reveal_area1, "RevealArea3 entry hook not detected");

    PluginSettings no_render{};
    no_render.enable_render = false;
    no_render.enable_combat = false;
    no_render.enable_parallel_sight = false;
    auto gated = inspect_cfg(no_render, 0);
    Require(!gated.targeting && !gated.sidebar && !gated.dsurface_blit && !gated.xsurface_blit
            && !gated.xsurface_fill && !gated.voxel_cache && !gated.layer_sort && !gated.parallel_sight
            && gated.reveal_area1 && gated.reveal_area3, "subsystem INI gating mismatch");

    using Unit = MockRetailTechno;
    using IsAlly = bool (__thiscall *)(const void *, Unit *);
    using Damage = int (__thiscall *)(Unit *, int);
    using Evaluate = bool (__thiscall *)(Unit *, int, int, int, Unit *, int &, int, const int *);
    std::array<std::uintptr_t, 256> methods{};
    methods[0x2C / 4] = reinterpret_cast<std::uintptr_t>(&Unit::BuildingType);
    methods[0x3C / 4] = base + (0x6F9DC0 - 0x400000);
    methods[0x84 / 4] = reinterpret_cast<std::uintptr_t>(&Unit::Type);
    methods[0x330 / 4] = reinterpret_cast<std::uintptr_t>(&Unit::Renovator);
    methods[0x2E4 / 4] = reinterpret_cast<std::uintptr_t>(&Unit::SelectWeapon);
    methods[0x3F8 / 4] = reinterpret_cast<std::uintptr_t>(&Unit::WeaponSlot);
    std::array<std::array<unsigned, 0x5790 / 4>, 2> houses{};
    houses[1][0x30 / 4] = 1;
    constexpr int count = 4096, rounds = 80;
    std::vector<Unit> units(count);
    std::vector<Unit *> objects(count);
    for (int i = 0; i < count; ++i) {
        auto &words = units[i].words;
        words[0] = reinterpret_cast<std::uintptr_t>(methods.data());
        words[0x21C / 4] = reinterpret_cast<std::uintptr_t>(houses[i % 2].data());
        words[0x94 / 4] = 2;
        words[0x9C / 4] = (i % 256) * 256;
        words[0xA0 / 4] = (i / 256) * 256;
        words[0x6C / 4] = i % 31 == 0;
        objects[i] = &units[i];
    }
    const int coord[3]{};
    constexpr int method = 0x18200, mask = 1 << 6;
    auto ally = reinterpret_cast<IsAlly>(base + (0x4F9A90 - 0x400000));
    auto damage = reinterpret_cast<Damage>(base + (0x6F3970 - 0x400000));
    struct RetailScan {
        std::vector<Unit *> &objects;
        const int *coord;
        Evaluate evaluate;
        Damage damage;
        int Count() const { return static_cast<int>(objects.size()); }
        Unit *ObjectAt(int i) const { return objects[i]; }
        GroundCandidate Describe(Unit *u) const {
            auto &w = u->words;
            auto h = reinterpret_cast<int *>(w[0x21C / 4]);
            return {h[0x30 / 4], static_cast<int>(w[0x9C / 4]), static_cast<int>(w[0xA0 / 4]),
                    w[0x94 / 4] == 2, reinterpret_cast<const unsigned char *>(u)[0x81] != 0, !w[0x6C / 4]};
        }
        std::optional<GroundRelations> Relations() const { return GroundRelations::For(0, 0, false, false, 1); }
        bool AllowsFriendly() const { return damage(objects.front(), -1) < 0; }
        void Score(Unit *u) {
            int value = 0;
            Require(!evaluate(objects.front(), method, mask, -1, u, value, -1, coord),
                    "retail accepted an off-playfield unit");
        }
    } scan{objects, coord, reinterpret_cast<Evaluate>(base + (0x6F7CA0 - 0x400000)), damage};
    auto measure = [](auto run) {
        auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < rounds; ++i) run();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    Unit::scored = 0;
    auto original = measure([&] {
        for (auto u : objects) {
            if ((!ally(houses[0].data(), u) || scan.AllowsFriendly()) && u->words[0x94 / 4] == 2)
                scan.Score(u);
        }
    });
    auto original_calls = Unit::scored;
    GroundIndex index;
    Unit::scored = 0;
    MTRuntime::Configure(4, true, false);
    auto parallel = [](int n, auto work) {
        MTRuntime::Parallel_For(n, GroundGrain(n, 4), [&](int b, int e, int) { work(b, e); });
    };
    auto filtered = measure([&] {
        Require(ScanGround(index, scan, true, true, parallel) == count, "retail benchmark scan incomplete");
    });
    Require(original_calls == rounds * count / 2 && Unit::scored == rounds * 66, "retail scorer count mismatch");
    std::printf("Retail predicates and scorer vs flat-bitset ground scan: %d scans x %d units, %d -> %d real scorer calls, "
                "%.2f -> %.2f ms (4 workers, synthetic objects)\n", rounds, count, original_calls, Unit::scored,
                original, filtered);
    Unit::scored = 0;
    auto mutable_time = measure([&] {
        Require(ScanGround(index, scan, false, false, parallel) == count, "mutable benchmark scan incomplete");
    });
    MTRuntime::Shutdown();
    Require(Unit::scored == original_calls, "mutable path elided a retail scorer invocation");
    std::printf("Mutable-scorer mode on same CPU fixture: %d calls in %.2f ms\n", Unit::scored, mutable_time);
    FreeLibrary(image);
}

void Module(const fs::path &dll, const fs::path &retail, const std::vector<fs::path> &external_dlls) {
    VerifyExternalHookBufferSelfTest();
    FixtureDirectory fixture;
    HMODULE handle = LoadLibraryW(dll.c_str());
    Require(handle != nullptr, "LoadLibraryW failed");
    const auto base = reinterpret_cast<const unsigned char *>(handle);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32 *>(base + dos->e_lfanew);
    Require(dos->e_magic == IMAGE_DOS_SIGNATURE && nt->Signature == IMAGE_NT_SIGNATURE
            && nt->FileHeader.Machine == IMAGE_FILE_MACHINE_I386 && nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC,
            "invalid plugin PE32");
    auto string_is = [&](const char *p, const char *expected) {
        auto off = reinterpret_cast<std::uintptr_t>(p) - reinterpret_cast<std::uintptr_t>(base);
        auto len = std::strlen(expected) + 1;
        return off < nt->OptionalHeader.SizeOfImage && len <= nt->OptionalHeader.SizeOfImage - off
            && !std::memcmp(p, expected, len);
    };
    unsigned found = 0, hosts = 0;
    auto sections = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const auto &s = sections[i];
        bool hooks = !std::memcmp(s.Name, ".syhks00", 8);
        if (!hooks && std::memcmp(s.Name, ".syexe00", 8)) continue;
        Require(s.Misc.VirtualSize && !(s.VirtualAddress % 16) && !(s.Misc.VirtualSize % 16)
                && s.VirtualAddress < nt->OptionalHeader.SizeOfImage
                && s.Misc.VirtualSize <= nt->OptionalHeader.SizeOfImage - s.VirtualAddress, "bad section extent");
        for (unsigned j = 0; j < s.Misc.VirtualSize; j += 16) {
            auto record = base + s.VirtualAddress + j;
            if (hooks) {
                auto &h = *reinterpret_cast<const SyringeHook *>(record);
                auto sig = std::find_if(std::begin(signatures), std::end(signatures),
                                        [&](const auto &v) { return v.address == h.hook_addr; });
                Require(sig != std::end(signatures) && sig->size == h.hook_size && h.hook_size >= 5
                        && string_is(h.hook_name, sig->name), "unknown hook descriptor");
                auto entry = GetProcAddress(handle, sig->name);
                Require(entry != nullptr, "hook export missing");
                SyringeRegisters regs{};
                regs.origin = sig->address;
                Require(reinterpret_cast<unsigned (__cdecl *)(SyringeRegisters *)>(entry)(&regs) == 0,
                        "hook touched non-game process");
                unsigned bit = 1u << (sig - signatures);
                Require(!(found & bit), "duplicate hook");
                found |= bit;
                for (auto v : protected_sites)
                    Require(h.hook_addr >= v.end || h.hook_addr + h.hook_size <= v.begin, "hook collision");
            } else {
                auto &host = *reinterpret_cast<const SyringeHost *>(record);
                Require(host.host_checksum == 0x098465B3 && string_is(host.host_name, "gamemd"), "bad host descriptor");
                ++hosts;
            }
        }
    }
    constexpr unsigned expected_mask = (1u << std::size(signatures)) - 1u;
    Require(found == expected_mask && hosts == 1, "missing Syringe sections or descriptors");
    for (auto name : {"ESPModification", "ZFPreservation", "ReladdrInstructionFixup"}) {
        auto flag = reinterpret_cast<const bool *>(GetProcAddress(handle, name));
        Require(flag && !*flag, "loader feature flag missing or preset");
    }
    auto handshake = reinterpret_cast<HRESULT (__cdecl *)(SyringeHandshakeInfo *)>(GetProcAddress(handle, "SyringeHandshake"));
    Require(handshake && handshake(nullptr) == E_INVALIDARG, "invalid handshake ABI");
    char message[3] = {'?', '?', '!'};
    SyringeHandshakeInfo info{};
    Require(handshake(&info) == E_INVALIDARG, "short handshake accepted");
    info.cbSize = sizeof(info);
    info.exeTimestamp = 0x3BDF544E;
    info.Message = message;
    info.cchMessage = 2;
    for (unsigned size : {4813072u, 4816864u, 5286208u}) {
        info.exeFilesize = size;
        Require(handshake(&info) == S_OK && !message[1] && message[2] == '!', "retail handshake or buffer mismatch");
    }
    info.exeFilesize = 123;
    Require(handshake(&info) != S_OK, "unknown size accepted");
    info.exeTimestamp = 0;
    info.exeFilesize = 4813072;
    Require(handshake(&info) != S_OK, "unknown timestamp accepted");
    auto ini = [](const wchar_t *path, const wchar_t *value) {
        Require(WritePrivateProfileStringW(L"MultiThreading", L"AllowUnknownHost", value, path) != FALSE, "INI write failed");
    };
    ini(L".\\RA2MO.INI", L"true");
    Require(handshake(&info) == S_OK, "MO override missing");
    Require(WritePrivateProfileStringW(L"MultiThreading", L"WorkerThreads", L"4", L".\\RA2MD.INI") != FALSE
            && WritePrivateProfileStringW(L"MultiThreading", L"EnableMultithreadedRender", L"true", L".\\RA2MD.INI") != FALSE
            && WritePrivateProfileStringW(L"MultiThreading", L"EnableMultithreadedCombat", L"true", L".\\RA2MD.INI") != FALSE
            && WritePrivateProfileStringW(L"MultiThreading", L"EnableParallelSight", L"true", L".\\RA2MD.INI") != FALSE
            && handshake(&info) == S_OK, "missing MD key hid MO override");
    ini(L".\\RA2MD.INI", L"false");
    Require(handshake(&info) != S_OK, "MD did not take precedence");
    ini(L".\\RA2MD.INI", L"true");
    Require(handshake(&info) == S_OK, "MD override missing");
    auto inspect_mod = reinterpret_cast<std::uint32_t (__cdecl *)(const void *, std::uint64_t)>(
        GetProcAddress(handle, "MTSyringeInspectModule"));
    Require(inspect_mod != nullptr && inspect_mod(nullptr, 0) == 0, "MTSyringeInspectModule export missing");
    fs::remove(L".\\RA2MD.INI");
    fs::remove(L".\\RA2MO.INI");
    bool const has_retail = RetailBytes(retail);
    if (has_retail) {
        auto mapped = LoadLibraryExW(retail.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
        Require(mapped != nullptr, "could not map retail image for DLL inspection");
        auto const mapped_base = reinterpret_cast<const void *>(reinterpret_cast<std::uintptr_t>(mapped) & ~3u);
        auto const disk_bytes = fs::file_size(retail);
        RetailPaths expected{};
        expected.targeting = expected.whole_loop = expected.stable = true;
        expected.sidebar = expected.dsurface_blit = expected.xsurface_blit = expected.xsurface_fill = true;
        expected.voxel_cache = expected.layer_sort = expected.fast_sort_y = true;
        expected.reveal_area1 = expected.reveal_area3 = expected.parallel_sight = true;
        Require(inspect_mod(mapped_base, disk_bytes) == expected.Mask(),
                "DLL MTSyringeInspectModule disabled retail gamemd.exe features");
        Require(inspect_mod(mapped_base, 123) == 0, "DLL MTSyringeInspectModule accepted wrong file size");
        Require(WritePrivateProfileStringW(L"MultiThreading", L"EnableMultithreadedRender", L"false", L".\\RA2MD.INI") != FALSE,
                "INI render disable write failed");
        RetailPaths no_render_expected = expected;
        no_render_expected.sidebar = no_render_expected.dsurface_blit = no_render_expected.xsurface_blit = false;
        no_render_expected.xsurface_fill = no_render_expected.voxel_cache = no_render_expected.layer_sort = false;
        no_render_expected.fast_sort_y = false;
        Require(inspect_mod(mapped_base, disk_bytes) == no_render_expected.Mask(),
                "DLL MTSyringeInspectModule ignored RA2MD.INI render gate");
        fs::remove(L".\\RA2MD.INI");
        FreeLibrary(mapped);
    }
    Require(FreeLibrary(handle) != FALSE, "DLL unload failed");
    if (has_retail) RetailBenchmark(retail);
    for (const auto &ext : external_dlls) {
        Require(fs::exists(ext), "external Syringe plugin DLL not found");
        std::ifstream in(ext, std::ios::binary);
        std::vector<char> ext_bytes{std::istreambuf_iterator<char>(in), {}};
        auto const label = ext.filename().string();
        unsigned const n = CheckExternalHookSection(ext_bytes, label.c_str());
        std::printf("Verified 0 hook overlaps against %s (%u .syhks00 entries)\n", label.c_str(), n);
    }
}
#endif
}

int __cdecl wmain(int argc, wchar_t **argv) {
    try {
        Targeting();
        Presentation();
        SurfaceBlitAndFill();
        VoxelCacheAndSort();
#ifdef _M_IX86
        if (argc >= 3) {
            std::vector<fs::path> ext;
            for (int i = 3; i < argc; ++i) ext.push_back(fs::absolute(argv[i]));
            Module(fs::absolute(argv[1]), fs::absolute(argv[2]), ext);
        } else {
            Require(argc == 1, "expected DLL and retail image paths");
        }
#endif
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
