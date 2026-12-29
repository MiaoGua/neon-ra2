// SPDX-License-Identifier: MIT

#include "syringe_plugin.h"
#include "mt_blit_avx2.h"
#include "mt_runtime.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <memory>
#include <queue>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#ifdef _M_IX86
#include <bitset>
#include <objbase.h>
#include <ddraw.h>
#include "always.h"
#include "vectornorm.h"
#include "dialog.h"
#include "geometry.h"
#include "techno.h"
#include "foot.h"
#include "infantry.h"
#include "infatype.h"
#include "unit.h"
#include "anim.h"
#include "terrain.h"
#include "partsys.h"
#include "bullet.h"
#include "bullettype.h"
#include "ionblast.h"
#include "building.h"
#include "builtype.h"
#include "convert.h"
#include "bsurface.h"
#include "dsurface.h"
#include "stbuffer.h"
#include "layer.h"
#include "cell.h"
#include "map.h"
#include "passblty.hh"
#include "sun.h"
#include "astar.h"
#include "rules.h"
#include "event.h"
#include "tactical.h"
#include "zbuffer.h"
#include "abuffer.h"
#include "radar.h"

struct RadarLayoutProbe : RadarClass {
    using RadarClass::BackgroundStack;
};

struct RadarStackLayoutProbe : decltype(RadarLayoutProbe::BackgroundStack) {
    using Stack = decltype(RadarLayoutProbe::BackgroundStack);
    using Stack::Vector;
    using Stack::VectorMax;
    using Stack::ActiveCount;
};

static_assert(offsetof(ZBuffer, Bounds) == 0 && sizeof(ZBuffer) == 0x30
              && offsetof(ABuffer, Bounds) == 0 && sizeof(ABuffer) == 0x30);
static_assert(offsetof(DDSURFACEDESC, lPitch) == 0x10);
constexpr auto radar_stack_offset = offsetof(RadarLayoutProbe, BackgroundStack);
static_assert(radar_stack_offset + offsetof(RadarStackLayoutProbe, Vector) == 0x1228);
static_assert(radar_stack_offset + offsetof(RadarStackLayoutProbe, VectorMax) == 0x122C);
static_assert(radar_stack_offset + offsetof(RadarStackLayoutProbe, ActiveCount) == 0x1234);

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

struct RadioLayoutProbe : RadioClass {
    using RadioClass::RadioLinks;
};

struct RadioLinksLayoutProbe : decltype(RadioLayoutProbe::RadioLinks) {
    static constexpr std::size_t OffVector() { return offsetof(RadioLinksLayoutProbe, Vector); }
    static constexpr std::size_t OffLength() { return offsetof(RadioLinksLayoutProbe, VectorMax); }
};

template<class V>
struct DetachVectorLayoutProbe : V {
    static constexpr std::size_t OffVector() { return offsetof(DetachVectorLayoutProbe, Vector); }
    static constexpr std::size_t OffCount() { return offsetof(DetachVectorLayoutProbe, ActiveCount); }
    static constexpr bool Matches() { return OffVector() == 0x04 && OffCount() == 0x10; }
};

static_assert(offsetof(AbstractClass, ID) == 0x10);
static_assert(offsetof(ObjectClass, Next) == 0x30 && offsetof(ObjectClass, Tag) == 0x34);
static_assert(offsetof(ObjectClass, Parachute) == 0x88);
static_assert(offsetof(RadioLayoutProbe, RadioLinks) + RadioLinksLayoutProbe::OffVector() == 0xE4);
static_assert(offsetof(RadioLayoutProbe, RadioLinks) + RadioLinksLayoutProbe::OffLength() == 0xE8);
static_assert(offsetof(TechnoClass, Cargo) == 0x114 && sizeof(CargoClass) == 8);
static_assert(offsetof(TechnoClass, Transporter) == 0x11C && offsetof(TechnoClass, BehindAnim) == 0x12C);
static_assert(offsetof(TechnoClass, DrainTarget) == 0x1CC && offsetof(TechnoClass, DrainingMe) == 0x1D0);
static_assert(offsetof(TechnoClass, Disguised) == 0x1D8 && offsetof(TechnoClass, ArchivedTarget) == 0x218);
static_assert(offsetof(TechnoClass, TemporalImUsing) == 0x274 && offsetof(TechnoClass, TemporalTargetingMe) == 0x278);
static_assert(offsetof(TechnoClass, Airstrike) == 0x294 && offsetof(TechnoClass, DirectRockerLinkedUnit) == 0x2A8);
static_assert(offsetof(TechnoClass, LocomotorTarget) == 0x2AC && offsetof(TechnoClass, LocomotorSource) == 0x2B0);
static_assert(offsetof(TechnoClass, TarCom) == 0x2B4 && offsetof(TechnoClass, SuspendedTarCom) == 0x2B8);
static_assert(offsetof(TechnoClass, CaptureManager) == 0x2BC && offsetof(TechnoClass, MindControlledByHouse) == 0x2CC);
static_assert(offsetof(TechnoClass, SpawnManager) == 0x2D0 && offsetof(TechnoClass, SpawnOwner) == 0x2D4);
static_assert(offsetof(TechnoClass, OriginallyOwnedByHouse) == 0x2E0 && offsetof(TechnoClass, BunkerLinkedItem) == 0x2E4);
static_assert(offsetof(TechnoClass, ParticleSystems[7]) == 0x320 && offsetof(TechnoClass, Wave) == 0x324);
static_assert(offsetof(TechnoClass, BeingManipulatedBy) == 0x428 && offsetof(TechnoClass, OldTeam) == 0x434);
static_assert(offsetof(TechnoClass, CurrentTargets) == 0x458 && offsetof(TechnoClass, AttackedTargets) == 0x470);
static_assert(offsetof(TechnoClass, QueueUpToEnter) == 0x500);
static_assert(offsetof(FootClass, RouteQueue) == 0x588 && offsetof(FootClass, NavCom) == 0x5A4);
static_assert(offsetof(FootClass, SuspendedNavCom) == 0x5A8 && offsetof(FootClass, NavQueue) == 0x5AC);
static_assert(offsetof(FootClass, MegaDestination) == 0x5C8 && offsetof(FootClass, MegaTarget) == 0x5CC);
static_assert(offsetof(FootClass, Team) == 0x5D4 && offsetof(FootClass, Member) == 0x5D8);
static_assert(offsetof(FootClass, Path) == 0x5E0 && sizeof(FootClass::Path) == 24 * 4);
static_assert(offsetof(FootClass, IsNewNavCom) == 0x68A);
static_assert(offsetof(FootClass, ParasiteEatingMe) == 0x694);
static_assert(offsetof(UnitClass, Class) == 0x6C4 && offsetof(UnitClass, FollowingMe) == 0x6C8);
static_assert(offsetof(BuildingClass, Factory) == 0x524 && offsetof(BuildingClass, WhomToRepay) == 0x540);
static_assert(offsetof(BuildingClass, Anims[BANIM_PRODUCTION]) == 0x57C);
static_assert(offsetof(BuildingClass, Anims[BANIM_SPECIAL_ONE]) == 0x584);
static_assert(offsetof(BuildingClass, Upgrades) == 0x5EC && offsetof(BuildingClass, Upgrades[1]) == 0x5F0
              && offsetof(BuildingClass, Upgrades[2]) == 0x5F4);
static_assert(offsetof(BuildingClass, BuildingLight) == 0x600 && offsetof(BuildingClass, LightSource) == 0x614);
static_assert(offsetof(BuildingClass, Overpowerers) == 0x66C && offsetof(BuildingClass, Occupants) == 0x684);
static_assert(offsetof(AnimClass, Type) == 0xC8 && offsetof(AnimClass, Owner) == 0x180);
static_assert(offsetof(BulletClass, WeaponType) == 0x130 && offsetof(BulletClass, NextAnim) == 0x154);
static_assert(offsetof(TerrainClass, Class) == 0xC8);
static_assert(offsetof(ParticleSystemClass, Class) == 0xAC && offsetof(ParticleSystemClass, SpawnFrames) == 0xE8);
static_assert(DetachVectorLayoutProbe<decltype(TechnoClass::CurrentTargets)>::Matches());
static_assert(DetachVectorLayoutProbe<decltype(TechnoClass::AttackedTargets)>::Matches());
static_assert(DetachVectorLayoutProbe<decltype(FootClass::RouteQueue)>::Matches());
static_assert(DetachVectorLayoutProbe<decltype(FootClass::NavQueue)>::Matches());
static_assert(DetachVectorLayoutProbe<decltype(BuildingClass::Overpowerers)>::Matches());
static_assert(DetachVectorLayoutProbe<decltype(BuildingClass::Occupants)>::Matches());

static_assert(offsetof(ObjectClass, Strength) == 0x6C && offsetof(ObjectClass, IsInLimbo) == 0x81);
static_assert(offsetof(ObjectClass, IsAnimAttached) == 0x84 && offsetof(ObjectClass, IsOnBridge) == 0x8C);
static_assert(offsetof(ObjectClass, IsActive) == 0x90 && offsetof(TechnoClass, Cloak) == 0x220);
static_assert(offsetof(ObjectClass, Layer) == 0x94 && offsetof(ObjectClass, Position) == 0x9C);
static_assert(offsetof(TechnoClass, House) == 0x21C && offsetof(TechnoClass, Berzerk) == 0x298);
static_assert(offsetof(TechnoClass, ParticleSystems) == 0x304);
static_assert(offsetof(TechnoClass, DeployAnim) == 0x130 && offsetof(TechnoClass, DrainAnim) == 0x1D4
              && offsetof(TechnoClass, MindControlRingAnim) == 0x2C8);
static_assert(offsetof(TechnoClass, IsInPlayfield) == 0x3D5 && offsetof(TechnoClass, IsOwnedByPlayer) == 0x41A
              && offsetof(TechnoClass, IsDiscoveredByPlayer) == 0x41B);
static_assert(offsetof(TechnoTypeClass, MZone) == 0x5B4 && offsetof(BuildingTypeClass, IsInvisibleInGame) == 0x1701);
static_assert(offsetof(TechnoTypeClass, Speed) == 0x67C && offsetof(TechnoTypeClass, IsTrain) == 0xC94);
static_assert(offsetof(TechnoTypeClass, AttackFriendlies) == 0x6C0 && offsetof(InfantryClass, Class) == 0x6C0);
static_assert(offsetof(InfantryTypeClass, IsEngineer) == 0xEC3);
static_assert(offsetof(HouseClass, HeapID) == 0x30 && offsetof(HouseClass, Enemy) == 0x5600);
static_assert(MAP_TOTAL_REGIONS == 16900 && offsetof(HouseClass, Regions) == 0x57E4);
static_assert(offsetof(ObjectClass, EstimatedHealth) == 0x70 && offsetof(TechnoTypeClass, VHPScan) == 0x394
              && offsetof(TechnoTypeClass, DistributedFire) == 0x6B0 && offsetof(HouseClass, Difficulty) == 0x184);
static_assert(sizeof(DifficultyClass) == 0x50
              && offsetof(RulesClass, Diff) + offsetof(DifficultyClass, IsWallDestroyer) == 0x1581);
static_assert(offsetof(FootClass, PathDelay) == 0x640);
static_assert(offsetof(UnitClass, TerrainPalette) == 0x6D3);
static_assert(offsetof(AnimClass, OwnerObject) == 0xCC && offsetof(AnimClass, YSortAdjust) == 0x104);
constexpr unsigned anti_ground_threats = unsigned(THREAT_INFANTRY) | THREAT_VEHICLES | THREAT_BOATS | THREAT_BUILDINGS;
constexpr unsigned smart_hunt_objectives = 0x1FE40u;
static_assert(anti_ground_threats == 0x00B8u);
static_assert((smart_hunt_objectives & (anti_ground_threats | THREAT_CIVILIANS)) == 0);
static_assert(smart_hunt_objectives == (unsigned(THREAT_TIBERIUM) | THREAT_CAPTURE | THREAT_FAKES | THREAT_POWER
              | THREAT_FACTORIES | THREAT_BASE_DEFENSE | THREAT_ALLIES | 0x8000u | 0x10000u));
static_assert(RTTI_UNIT == 1 && RTTI_AIRCRAFT == 2 && RTTI_INFANTRY == 15);
static_assert(RTTI_BULLET == 8);
static_assert(RTTI_PARTICLESYSTEM == 24);
static_assert(RTTI_OVERLAY == 20 && RTTI_PARTICLE == 22 && RTTI_SMUDGE == 29 && RTTI_VOXELANIM == 41);
static_assert(offsetof(BulletClass, Class) == 0xAC && offsetof(BulletClass, TarCom) == 0x10C);
static_assert(offsetof(BulletTypeClass, IsFloater) == 0x295 && offsetof(RulesClass, Gravity) == 0x16B8);
static_assert(offsetof(BulletTypeClass, IsDropping) == 0x29C && offsetof(BulletTypeClass, Vertical) == 0x2C0
              && offsetof(BulletTypeClass, ROT) == 0x2DC);
static_assert(offsetof(AnimClass, AttachedBullet) == 0x17C);
static_assert(offsetof(IonBlastClass, DisableIonBeam) == 0x10);
static_assert(offsetof(BuildingClass, Class) == 0x520);
static_assert(offsetof(BuildingClass, AnimToTrack) == 0x548 && offsetof(BuildingClass, Anims) == 0x55C
              && offsetof(BuildingClass, DamageFireAnims) == 0x5C8);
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
static_assert(offsetof(PathStruct, Start) == 0 && offsetof(PathStruct, Cost) == 4 && offsetof(PathStruct, Length) == 8);
static_assert(TRAVERSAL_PASSABLE == 1 && PASSABLE_CRUSH == 1);
static_assert(sizeof(SubzoneTrackingStruct) == 36 && offsetof(SubzoneTrackingStruct, ParentSubzoneID) == 0x18
              && offsetof(SubzoneTrackingStruct, Passability) == 0x1C);
static_assert(sizeof(SubzoneConnectionStruct) == 8 && offsetof(SubzoneConnectionStruct, SubzoneID) == 0
              && offsetof(SubzoneConnectionStruct, IsCrossBlock) == 4);
static_assert(sizeof(CellSubzoneStruct) == 10);

template<class T>
constexpr bool MapSubzoneLayoutMatches() {
    bool matches = true;
    if constexpr (requires { &T::CellSubzones; })
        matches &= offsetof(T, CellSubzones) == 0x70;
    if constexpr (requires { &T::SubzoneTrackingEntryCount; })
        matches &= offsetof(T, SubzoneTrackingEntryCount) == 0x74;
    if constexpr (requires { &T::SubzoneTracking; })
        matches &= offsetof(T, SubzoneTracking) == 0x8C;
    return matches;
}

static_assert(MapSubzoneLayoutMatches<MapClass>());
static_assert(offsetof(MapClass, PlayRect) + offsetof(Rect, Width) == 0xF4);
static_assert(offsetof(MapClass, PlayRect) + offsetof(Rect, Height) == 0xF8);
static_assert(offsetof(RulesClass, IsRevealByHeight) == 0x17EE);
#endif

namespace fs = std::filesystem;
using namespace ra2mt;

namespace {

constexpr bool HasTechnoDetachOffset(unsigned offset) {
    return std::ranges::count(techno_detach_ptr_offsets, offset) == 1;
}

static_assert(HasTechnoDetachOffset(0x2C0u), "Ares ResetMindControl at 0x707B09 requires MindControlledBy");
static_assert(HasTechnoDetachOffset(0x2DCu), "TechnoClass::Detach must check SlaveOwner");
constexpr unsigned other_techno_detach_offsets[] = {
    0x11Cu, 0x12Cu, 0x130u, 0x1CCu, 0x1D0u, 0x1D4u, 0x218u, 0x21Cu,
    0x278u, 0x2A8u, 0x2ACu, 0x2B0u, 0x2B4u, 0x2B8u, 0x2C8u, 0x2CCu,
    0x2D4u, 0x2E0u, 0x2E4u, 0x324u, 0x428u, 0x434u, 0x500u
};
static_assert(std::ranges::all_of(other_techno_detach_offsets, HasTechnoDetachOffset));

void Require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

struct House { int id; };
struct Techno {
    int house, layer, strength, x, y, threat;
    bool limbo;
    bool skip = false;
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
        return {houses[u.house].id, u.x, u.y, u.layer == 2, u.limbo, u.strength == 0, u.skip};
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
            if (u.skip || u.layer != 2 || (enemy_only && owner != enemy) || (allies_only && !ally)) continue;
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

    for (bool stable : {true, false}) {
        Battle filtered;
        filtered.units.assign(130, {2, 2, 1, 0, 0, 100, false, true});
        filtered.units[1].skip = filtered.units[65].skip = false;
        filtered.units[1].threat = 10;
        filtered.units[65].threat = 20;
        Require(ScanGround(index, filtered, stable, stable, parallel) == filtered.Count(),
                "filtered ground scan incomplete");
        Require(filtered.calls == std::vector<int>{1, 65} && filtered.best.object == 65,
                "skipped ground candidate reached the scorer");
        if (stable) {
            Require(index.HouseWord(2, 0) == 2 && index.HouseWord(2, 1) == 2 && index.HouseWord(2, 2) == 0,
                    "skipped ground candidate remained in the house index");
        }
    }

    Battle delayed;
    delayed.units.assign(130, {2, 2, 1, 0, 0, 10, false, true});
    delayed.units[65].skip = delayed.units[129].skip = false;
    Require(ScanGround(index, delayed, false, false, parallel) == delayed.Count()
            && delayed.calls == std::vector<int>{65, 129}, "mutable scan lost filtering after the first slab");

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

void FastSyringeTrampolineTest() {
    constexpr std::uint8_t consumers[][2] = {
        {0x74}, {0x11}, {0x9C}, {0x9F}, {0x0F, 0x84}, {0x0F, 0x94}, {0x0F, 0x44}
    };
    constexpr std::uint8_t independent[][2] = {{0x55}, {0x8B}, {0x83}, {0xE9}};
    for (auto const &op : consumers)
        Require(StartsWithFlagConsumer(op), "Syringe missed a flag consumer");
    for (auto const &op : independent)
        Require(!StartsWithFlagConsumer(op), "Syringe rejected a flag-independent instruction");

    constexpr std::uint32_t block_va = 0x20000000u, origin = 0x429A90u;
    std::uint8_t block[] = {
        0x60, 0x9C, 0x68, 0x90, 0x9A, 0x42, 0x00, 0x54, 0xE8, 0x6B, 0x56, 0x34, 0xF2,
        0x83, 0xC4, 0x08, 0x89, 0x44, 0x24, 0xFC, 0x9D, 0x61, 0x83, 0x7C, 0x24, 0xD8, 0x00,
        0x74, 0x04, 0xFF, 0x64, 0x24, 0xD8
    };
    static_assert(sizeof(block) == 33 && sizeof(block) == syringe_block_size);
    std::uint32_t found_origin = 0, hook_fn = 0;
    Require(MatchSyringeBlock(block, block_va, origin, found_origin, hook_fn)
            && found_origin == origin && hook_fn == 0x12345678u, "incorrect Syringe origin or relative call target");
    Require(!MatchSyringeBlock(block, block_va, origin + 1, found_origin, hook_fn),
            "Syringe block matched a different origin");
    for (std::size_t i = 13; i < sizeof(block); ++i) {
        block[i] ^= 1;
        Require(!MatchSyringeBlock(block, block_va, origin, found_origin, hook_fn),
                "Syringe block accepted a modified tail byte");
        block[i] ^= 1;
    }

    std::array<std::uint8_t, 0x600> buffer{};
    constexpr std::uint32_t targets[] = {0x12345678u, 0x34567890u};
    for (int count : {1, 2}) {
        auto const size = EmitFastSyringeChain(buffer.data(), block_va, origin, targets, count, origin + 7);
        Require(size > 0 && size < buffer.size() / 2, "unexpected fast Syringe chain size");
    }

#if defined(_M_IX86)
    struct Probe {
        SyringeRegisters first{}, last{};
        std::uint32_t jump = 0;
        int calls = 0;
    };
    static Probe probe;
    constexpr std::uint32_t changed_ecx = 0xC0DEC0DEu;
    using Hook = std::uint32_t (__cdecl *)(SyringeRegisters *);
    Hook const mutate = [](SyringeRegisters *r) -> std::uint32_t {
        ++probe.calls;
        probe.first = *r;
        r->ECX = changed_ecx;
        return 0;
    };
    Hook const finish = [](SyringeRegisters *r) -> std::uint32_t {
        ++probe.calls;
        probe.last = *r;
        return probe.jump;
    };

    auto release = [](std::uint8_t *p) { VirtualFree(p, 0, MEM_RELEASE); };
    std::unique_ptr<std::uint8_t, decltype(release)> page(static_cast<std::uint8_t *>(
        VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)), release);
    Require(page != nullptr, "could not allocate executable Syringe test page");
    auto va = [](auto *p) { return reinterpret_cast<std::uint32_t>(p); };
    auto *cursor = page.get();
    auto *const stub = page.get() + fast_syringe_stub_offset;
    auto emit = [&](std::initializer_list<std::uint8_t> bytes) {
        cursor = std::copy(bytes.begin(), bytes.end(), cursor);
    };
    auto emit32 = [&](std::uint32_t value) {
        std::memcpy(cursor, &value, sizeof(value));
        cursor += sizeof(value);
    };

    using Registers = std::array<std::uint32_t, 8>;
    auto registers = [](const SyringeRegisters &r) {
        return Registers{r.EAX, r.ECX, r.EDX, r.EBX, r.ESP, r.EBP, r.ESI, r.EDI};
    };
    constexpr unsigned ecx_index = 1, esp_index = 4;
    Registers input{0x11223344u, 0x55667788u, 0x99AABBCCu, 0xDDEEFF00u,
                    0, 0x1234FEDCu, 0x87654321u, 0xABCDEF01u};
    Registers restored{};

    // PUSHFD and PUSHAD leave the caller's flags argument at ESP + 40.
    emit({0x9C, 0x60, 0x89, 0x25});
    emit32(va(&input[esp_index]));
    for (unsigned reg = 0; reg < input.size(); ++reg) {
        if (reg == esp_index) continue;
        emit({static_cast<std::uint8_t>(0xB8 + reg)});
        emit32(input[reg]);
    }
    emit({0xFF, 0x74, 0x24, 0x28, 0x9D, 0xE9});
    emit32(va(stub) - va(cursor + 4));

    // Each exit records all eight registers before restoring the caller's stack and returning its own marker.
    auto emit_exit = [&](std::uint32_t marker) {
        auto const entry = va(cursor);
        for (unsigned reg = 0; reg < restored.size(); ++reg) {
            emit({0x89, static_cast<std::uint8_t>(0x05 | (reg << 3))});
            emit32(va(&restored[reg]));
        }
        emit({0x8B, 0x25});
        emit32(va(&input[esp_index]));
        emit({0x61, 0x9D, 0xB8});
        emit32(marker);
        emit({0xC3});
        return entry;
    };
    auto const fallthrough = emit_exit(1);
    auto const override_addr = emit_exit(2);
    Require(cursor <= stub, "Syringe caller overlaps its trampoline");
    using Caller = std::uint32_t (__cdecl *)(std::uint32_t);
    auto const call = reinterpret_cast<Caller>(page.get());
    std::uint32_t const hooks[] = {va(mutate), va(finish)};
    constexpr std::uint32_t bits[] = {0x01, 0x04, 0x10, 0x40, 0x80, 0x800};
    constexpr std::uint32_t arithmetic = 0x8D5u;
    for (int count : {1, 2}) {
        auto const size = EmitFastSyringeChain(stub, va(stub), origin, hooks + (2 - count), count, fallthrough);
        Require(size > 0 && size < buffer.size(), "invalid executable Syringe chain size");
        Require(FlushInstructionCache(GetCurrentProcess(), page.get(), 4096) != FALSE,
                "could not flush the Syringe test page");
        for (unsigned pattern = 0; pattern < 64; ++pattern) {
            std::uint32_t flags = 0;
            for (unsigned i = 0; i < std::size(bits); ++i)
                if (pattern & (1u << i)) flags |= bits[i];
            for (bool redirect : {false, true}) {
                probe = {};
                probe.jump = redirect ? override_addr : 0;
                input[esp_index] = 0;
                restored.fill(0);
                auto const marker = call(flags | 0x202u);
                Require(marker == (redirect ? 2u : 1u) && probe.calls == count,
                        "fast Syringe chain took the wrong exit or called the wrong number of hooks");
                auto const &first = count == 1 ? probe.last : probe.first;
                Require(first.origin == origin && input[esp_index] != 0 && registers(first) == input,
                        "fast Syringe hook received the wrong origin, registers or ESP");
                Require((first.flags & arithmetic) == flags, "fast Syringe hook received incorrect arithmetic flags");
                auto expected = input;
                if (count == 2) {
                    expected[ecx_index] = changed_ecx;
                    Require(probe.last.origin == origin && registers(probe.last) == expected,
                            "second Syringe hook lost the ECX edit or changed another register");
                    // TEST EAX,EAX on the first hook's zero result sets PF and ZF and leaves AF undefined.
                    Require((probe.last.flags & (arithmetic & ~0x10u)) == 0x44u,
                            "second Syringe hook missed the first hook's result flags");
                }
                Require(restored == expected, "fast Syringe exit lost a register edit or failed to restore ESP");
            }
        }
    }
#endif
}

auto AllocateTestPages(std::size_t bytes, DWORD protection) {
    auto release = [](std::uint8_t *p) { VirtualFree(p, 0, MEM_RELEASE); };
    std::unique_ptr<std::uint8_t, decltype(release)> pages(static_cast<std::uint8_t *>(
        VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, protection)), release);
    Require(pages != nullptr, "could not allocate accelerator test pages");
    return pages;
}

void AlphaLightRectBitExact() {
    std::vector<std::uint32_t> lut(65536);
    for (unsigned px = 0; px < lut.size(); ++px) {
        unsigned const r = (px >> 11) << 3, g = ((px >> 5) & 0x3F) << 2, b = (px & 0x1F) << 3;
        lut[px] = (r << 16) | (g << 8) | b;
    }

    // Retail 0x007DF280 truncates each channel's gain and saturates before packing RGB565.
    auto reference = [](std::uint16_t px, unsigned a) {
        auto light = [a](unsigned c) { return std::min(255u, c * (256u + a) / 256u); };
        unsigned const r = light((px >> 11) * 8u);
        unsigned const g = light(((px >> 5) & 63) * 4u);
        unsigned const b = light((px & 31) * 8u);
        return static_cast<std::uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    };
    auto check = [&](int width, int height, auto sample) {
        constexpr int guard = 17;
        int const alpha_pitch = width + 11, stride = width + 5;
        std::vector<std::uint8_t> alpha(alpha_pitch * height + 2 * guard, 0xD3);
        std::vector<std::uint16_t> initial(stride * height + 2 * guard, 0xA55A);
        auto expected = initial;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                auto const [px, a] = sample(x, y);
                alpha[guard + y * alpha_pitch + x] = a;
                int const i = guard + y * stride + x;
                initial[i] = px;
                expected[i] = reference(px, a);
            }
        }
        auto compare = [&](auto draw, const char *name) {
            auto actual = initial;
            draw(alpha.data() + guard, actual.data() + guard, alpha_pitch, stride * 2, width, height, lut.data());
            if (actual != expected) {
                auto const diff = std::mismatch(actual.begin(), actual.end(), expected.begin());
                auto const i = diff.first - actual.begin();
                char message[160];
                std::snprintf(message, sizeof(message), "%s width=%d row=%td column=%td pixel=%04X got=%04X expected=%04X",
                              name, width, (i - guard) / stride, (i - guard) % stride, unsigned(initial[i]),
                              unsigned(*diff.first), unsigned(*diff.second));
                throw std::runtime_error(message);
            }
        };
        compare(Sse2AlphaLightRect, "Sse2AlphaLightRect");
        if (CpuHasAvx2()) compare(Avx2AlphaLightRect, "Avx2AlphaLightRect");
    };

    constexpr std::uint8_t levels[] = {0, 1, 2, 17, 64, 127, 128, 191, 254, 255};
    check(65536, static_cast<int>(std::size(levels)), [&](int x, int y) {
        return std::pair{static_cast<std::uint16_t>(x), levels[y]};
    });
    for (int width : {1, 7, 9, 31, 33, 65}) {
        check(width, 5, [&](int x, int y) {
            auto const px = static_cast<std::uint16_t>(7919 * x + 3511 * y + 0x1357);
            bool const zero = y == 1 || (y == 2 && x < 32) || (y == 3 && x >= 8 && x < 16);
            auto const a = zero ? std::uint8_t{0} : levels[(x + 3 * y + 1) % std::size(levels)];
            return std::pair{px, a};
        });
    }
}

void SpotLightBitExact() {
    constexpr std::uint32_t shifts565[] = {11, 3, 0, 3, 5, 2};
    constexpr std::uint32_t shifts555[] = {10, 3, 0, 3, 5, 3};

    // Darkening rounds each channel's loss up regardless of the masks. Zero alpha preserves even the RGB555 spare bit.
    auto reference = [](std::uint16_t px, unsigned a, std::uint32_t flags, bool rgb565) {
        if (!a) return px;
        auto channel = [=](unsigned value, unsigned limit, unsigned disable) {
            if (flags & 1u) return value - (value * a + 255u) / 256u;
            if (flags & disable) return value;
            return std::min(limit, value + value * a / 256u);
        };
        unsigned const red_shift = rgb565 ? 11u : 10u, green_max = rgb565 ? 63u : 31u;
        unsigned const r = channel((px >> red_shift) & 31u, 31u, 2u);
        unsigned const g = channel((px >> 5) & green_max, green_max, 4u);
        unsigned const b = channel(px & 31u, 31u, 8u);
        return static_cast<std::uint16_t>((r << red_shift) | (g << 5) | b);
    };

    auto check = [&](int width, int height, auto sample) {
        constexpr int guard = 33;
        int const alpha_pitch = width + 13, stride = width + 7;
        std::vector<std::uint8_t> alpha(alpha_pitch * height + 2 * guard, 0xD3);
        std::vector<std::uint16_t> initial(stride * height + 2 * guard, 0xA55A);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                auto const [px, a] = sample(x, y);
                alpha[guard + y * alpha_pitch + x] = a;
                initial[guard + y * stride + x] = px;
            }
        }
        auto const original_alpha = alpha;
        auto expected = initial, actual = initial;
        auto check_mode = [&](bool rgb565, std::uint32_t flags) {
            for (int y = 0; y < height; ++y) {
                auto const *row = alpha.data() + guard + y * alpha_pitch;
                for (int x = 0; x < width; ++x) {
                    int const i = guard + y * stride + x;
                    expected[i] = reference(initial[i], row[x], flags, rgb565);
                }
            }
            auto compare = [&](auto blend, const char *name) {
                actual = initial;
                blend(alpha.data() + guard, actual.data() + guard, alpha_pitch, stride * 2, width, height,
                      flags, rgb565 ? shifts565 : shifts555);
                Require(alpha == original_alpha, "spotlight modified alpha or its guards");
                if (actual == expected) return;
                auto const diff = std::mismatch(actual.begin(), actual.end(), expected.begin());
                auto const i = diff.first - actual.begin();
                char message[192];
                std::snprintf(message, sizeof(message),
                    "%s RGB%d flags=%u width=%d row=%td column=%td pixel=%04X got=%04X expected=%04X",
                    name, rgb565 ? 565 : 555, unsigned(flags), width, (i - guard) / stride, (i - guard) % stride,
                    unsigned(initial[i]), unsigned(*diff.first), unsigned(*diff.second));
                throw std::runtime_error(message);
            };
            compare(Sse2SpotLightBlendRect, "Sse2SpotLightBlendRect");
            if (CpuHasAvx2()) compare(Avx2SpotLightBlendRect, "Avx2SpotLightBlendRect");
        };
        for (std::uint32_t flags = 0; flags < 16; ++flags) {
            check_mode(true, flags);
            check_mode(false, flags);
        }
    };

    constexpr std::uint8_t levels[] = {0, 1, 17, 127, 128, 254, 255};
    check(65536, static_cast<int>(std::size(levels)), [&](int x, int y) {
        return std::pair{static_cast<std::uint16_t>(x), levels[y]};
    });
    for (int width : {1, 15, 17, 31, 33, 49}) {
        check(width, 5, [&](int x, int y) {
            auto const px = static_cast<std::uint16_t>(0x8123 + 7919 * x + 3511 * y);
            auto a = y == 0 ? levels[x % std::size(levels)] : static_cast<std::uint8_t>(37 * x + 61 * y + 3);
            if (y == 1 || (y == 2 && x < 32) || (y == 3 && x >= 16 && x < 32)) a = 0;
            return std::pair{px, a};
        });
    }
}

auto MakeGuardedRleEncoder() {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    std::size_t const page_size = info.dwPageSize;
    auto pages = AllocateTestPages(2 * page_size, PAGE_READWRITE);
    DWORD old_protection = 0;
    Require(VirtualProtect(pages.get() + page_size, page_size, PAGE_NOACCESS, &old_protection) != FALSE,
            "could not protect the RLE guard page");

    return [pages = std::move(pages), page_size](const std::vector<std::uint8_t> &pixels) {
        int const count = static_cast<int>(pixels.size());
        std::vector<std::uint8_t> encoded;
        for (int x = 0; x < count;) {
            if (pixels[x]) {
                encoded.push_back(pixels[x++]);
            } else {
                int const start = x;
                while (x < count && !pixels[x] && x - start < 255) ++x;
                encoded.push_back(0);
                encoded.push_back(static_cast<std::uint8_t>(x - start));
            }
        }
        // No byte beyond the last literal or zero-run count may be read.
        Require(encoded.size() <= page_size, "RLE test row exceeds a page");
        auto *const guarded = pages.get() + page_size - encoded.size();
        std::memcpy(guarded, encoded.data(), encoded.size());
        return std::pair{std::move(encoded), guarded};
    };
}

void CopyKey0SpanBitExact() {
    constexpr int guard = 35;
    alignas(32) std::array<std::uint8_t, 97 + 2 * guard> initial{}, source{};
    for (std::size_t i = 0; i < initial.size(); ++i) initial[i] = static_cast<std::uint8_t>(i * 17u + 3u);
    for (int mode : {0, 1, 2, 3}) {
        for (int i = 0; i < 97; ++i) {
            bool const opaque = mode == 1 || (mode == 2 && (i % 5 == 0 || i % 3 == 1))
                || (mode == 3 && (i == 48 || i == 79 || i == 96));
            source[1 + i] = opaque ? static_cast<std::uint8_t>(1 + (i * 73) % 255) : 0;
        }
        auto const original = source;
        for (int length = 0; length <= 97; ++length) {
            auto expected = initial;
            for (int i = 0; i < length; ++i) {
                if (source[1 + i]) expected[guard + i] = source[1 + i];
            }
            auto actual = initial;
            Sse2CopyKey0_8_Span(actual.data() + guard, source.data() + 1, length);
            Require(actual == expected && source == original, "SSE2 key-zero span changed pixels or guards");
            if (CpuHasAvx2()) {
                actual = initial;
                Avx2CopyKey0_8_Span(actual.data() + guard, source.data() + 1, length);
                Require(actual == expected && source == original, "AVX2 key-zero span changed pixels or guards");
            }
        }
    }
}

void Avx2CopyKey0RectBitExact() {
    constexpr int pitch = 113, rows = 9, guard = 35;
    constexpr std::uint16_t x0[rows] = {0, 0, 0, pitch, 13, 0, 81, 27, 0};
    constexpr std::uint16_t x1[rows] = {pitch, pitch, pitch, 0, 79, 3, pitch, 28, pitch};
    std::array<std::uint8_t, pitch * rows> decoded{};
    for (int y = 0; y < rows; ++y) {
        for (int x = x0[y]; x < x1[y]; ++x) {
            if (y == 1 || x == x0[y] || x + 1 == x1[y] || (x + 3 * y) % 5)
                decoded[y * pitch + x] = static_cast<std::uint8_t>(1 + (x * 47 + y * 19) % 255);
        }
    }
    auto const original = decoded;
    for (int width = 1; width <= 97; ++width) {
        for (int sx : {0, 5, pitch - width}) {
            constexpr int sy = 1, height = rows - 2;
            int const stride = width + 17;
            std::vector<std::uint8_t> actual(2 * guard + stride * height, 0xA5);
            auto expected = actual;
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    auto const v = original[(sy + y) * pitch + sx + x];
                    if (v) expected[guard + y * stride + x] = v;
                }
            }
            Avx2CopyKey0_8_Rect(actual.data() + guard, stride, decoded.data(), pitch, x0, x1,
                                sx, sy, width, height, 0);
            Require(actual == expected && decoded == original, "AVX2 key-zero rect changed pixels, padding or guards");
        }
    }

    // The exclusive end of a full-width 65536x1 pose wraps to zero in row_x1.
    std::vector<std::uint8_t> wide(65536);
    wide[65503] = 37;
    wide.back() = 91;
    constexpr std::uint16_t first = 65503, end = 0;
    std::array<std::uint8_t, 2 * guard + 37> actual{};
    actual.fill(0xEA);
    auto expected = actual;
    expected[guard + 4] = 37;
    expected[guard + 36] = 91;
    Avx2CopyKey0_8_Rect(actual.data() + guard, 37, wide.data(), 65536, &first, &end, 65499, 0, 37, 1, 65536);
    Require(actual == expected, "AVX2 key-zero rect lost the wrapped row end");
}

void IsAllZeroTests() {
    bool const avx2 = CpuHasAvx2();
    alignas(32) std::array<std::uint8_t, 192> bytes;
    for (int offset : {32, 35, 63}) {
        auto *src = bytes.data() + offset;
        for (int length = 0; length <= 97; ++length) {
            bytes.fill(0xFF);
            std::fill_n(src, length, 0);
            Require(BytesAreAllZero(src, length), "byte zero check included row padding");
            Require(Sse2IsAllZero(src, length), "SSE2 zero check included row padding");
            if (avx2) Require(Avx2IsAllZero(src, length), "AVX2 zero check included row padding");
            for (int i = 0; i < length; ++i) {
                src[i] = static_cast<std::uint8_t>(1u << (i & 7));
                Require(!BytesAreAllZero(src, length), "byte zero check missed a single set bit");
                Require(!Sse2IsAllZero(src, length), "SSE2 zero check missed a single set bit");
                if (avx2) Require(!Avx2IsAllZero(src, length), "AVX2 zero check missed a single set bit");
                src[i] = 0;
            }
        }
    }
}

void Avx2PgiPreFilterTests() {
    constexpr std::uint32_t dead = 0x1234ABC0u, other = 0x5678ABC0u;
    alignas(32) std::array<std::uint32_t, 0x700 / 4> obj{};
    auto check = [&](const char *name, auto filter, unsigned offset, std::uint32_t value) {
        obj[offset / 4] = value;
        bool const hit = filter();
        obj[offset / 4] = 0;
        if (!hit) {
            char message[112];
            std::snprintf(message, sizeof(message), "%s PGI skipped field 0x%X", name, offset);
            throw std::runtime_error(message);
        }
    };
    for (int leaf : {0, 1, 2}) {
        auto foot = [&] { return Avx2PgiMayReferenceFoot(obj.data(), dead, 1, leaf); };
        Require(!foot(), "empty Foot PGI did not skip");
        for (unsigned off : techno_detach_ptr_offsets) check("Techno", foot, off, dead);
        for (unsigned off : {0x30u, 0x34u, 0x88u, 0x5A4u, 0x5A8u, 0x5C8u, 0x5CCu, 0x5D4u, 0x5D8u})
            check("Foot", foot, off, dead);
        for (unsigned i = 0; i < 8; ++i) check("Foot particle", foot, 0x304u + 4 * i, dead);
        check("Foot type", foot, leaf == 0 ? 0x6C0u : 0x6C4u, dead);
        if (leaf == 1) check("Unit following", foot, 0x6C8u, dead);
        check("Disguised", foot, 0x1D8, 1);
        check("Passenger", foot, 0x118, other);
        for (unsigned off : {0x274u, 0x294u, 0x2BCu, 0x2D0u, 0x694u}) check("Sub-manager", foot, off, other);
        obj[0x2B4 / 4] = other;
        Require(!foot(), "Foot PGI matched only half a pointer");
        obj[0x2B4 / 4] = dead;
        Require(Avx2PgiMayReferenceFoot(obj.data(), dead, 0, leaf), "temporary PGI missed a target");
        obj[0x2B4 / 4] = 0;
#ifdef _M_IX86
        std::array<std::uint32_t, 9> refs{};
        refs.back() = dead;
        for (unsigned off : {0xE0u, 0x458u, 0x470u, 0x588u, 0x5ACu}) {
            unsigned const count = off + (off == 0xE0u ? 8u : 0x10u);
            obj[(off + 4) / 4] = reinterpret_cast<std::uintptr_t>(refs.data());
            check("Foot vector", foot, count, static_cast<std::uint32_t>(refs.size()));
            obj[(off + 4) / 4] = 0;
        }
#endif
    }
    auto anim = [&] { return Avx2PgiMayReferenceAnim(obj.data(), dead); };
    auto foot_anim = [&] { return Avx2PgiMayReferenceFootAnim(obj.data(), dead); };
    auto foot_bullet = [&] { return Avx2PgiMayReferenceFootBullet(obj.data(), dead); };
    Require(!anim() && !foot_anim() && !foot_bullet(), "empty specialized PGI did not skip");
    for (unsigned off : {0x30u, 0x34u, 0x88u, 0xC8u, 0xCCu, 0x17Cu, 0x180u}) check("Anim", anim, off, dead);
    for (unsigned off : {0x88u, 0x12Cu, 0x130u, 0x1D4u, 0x2C8u}) check("Foot anim", foot_anim, off, dead);
    for (unsigned i = 0; i < 8; ++i) check("Foot particle", foot_anim, 0x304u + 4 * i, dead);
    for (unsigned off : {0x218u, 0x2B4u, 0x2B8u, 0x5A4u, 0x5A8u, 0x5C8u, 0x5CCu})
        check("Foot bullet", foot_bullet, off, dead);
}

void Avx2RemapBitExact() {
    std::array<std::uint8_t, 256> remap{};
    for (unsigned i = 0; i < remap.size(); ++i) remap[i] = static_cast<std::uint8_t>(197 * i + 13);
    alignas(8) unsigned char fake_blitter[16]{};
    const std::uint8_t *remap_ptr = remap.data();
    std::memcpy(fake_blitter + 4, &remap_ptr, sizeof(remap_ptr));

    constexpr int guard = 35, max_width = 255;
    std::array<std::uint8_t, max_width + 2 * guard> initial{};
    initial.fill(0xA5);
    auto reference = [&](const std::uint8_t *pixels, int width) {
        auto expected = initial;
        for (int x = 0; x < width; ++x)
            if (pixels[x]) expected[guard + x] = remap[pixels[x]];
        return expected;
    };
    std::array<std::uint8_t, 131> plain{};
    auto check_plain = [&](int width) {
        auto const expected = reference(plain.data(), width);
        auto actual = initial;
        Avx2PlainKey0_8_RemapSpan(actual.data() + guard, plain.data(), width, remap.data());
        Require(actual == expected, "Avx2PlainKey0_8_RemapSpan changed transparency, translation or row guards");
        actual = initial;
        Avx2PlainKey0_8_Remap(fake_blitter, nullptr, actual.data() + guard, plain.data(), width,
                              0, nullptr, nullptr, 0, 0);
        Require(actual == expected, "Avx2PlainKey0_8_Remap changed transparency, translation or row guards");
    };
    std::mt19937 span_rng(0xA208u);
    for (int width = 0; width <= 131; ++width) {
        plain.fill(0xFF);
        check_plain(width);
        for (int density : {0, 1, 15, 16}) {
            for (int x = 0; x < width; ++x) {
                bool const opaque = ((7 * x + width) & 15) < density;
                plain[x] = opaque ? static_cast<std::uint8_t>(1 + (37 * x + 11 * width) % 255) : 0;
            }
            check_plain(width);
        }
        for (auto &v : plain) v = span_rng() & 1u ? static_cast<std::uint8_t>(1 + span_rng() % 255) : 0;
        check_plain(width);
    }

    auto encode = MakeGuardedRleEncoder();
    auto check_rle = [&](const std::vector<std::uint8_t> &pixels) {
        int const count = static_cast<int>(pixels.size());
        auto [encoded, guarded] = encode(pixels);
        for (int leadskip = 0; leadskip <= 32; ++leadskip) {
            int const width = count - leadskip;
            auto const expected = reference(pixels.data() + leadskip, width);
            for (auto *src : {encoded.data(), guarded}) {
                auto actual = initial;
                Avx2RleKey0_8_Remap(fake_blitter, nullptr, actual.data() + guard, src, width, leadskip,
                                    0, nullptr, nullptr, 0, 0, nullptr);
                Require(actual == expected, "Avx2RleKey0_8_Remap changed clipped pixels, transparency or row guards");
            }
        }
    };
    for (int literals = 0; literals <= 4; ++literals) {
        std::vector<std::uint8_t> pixels(33, 0);
        std::fill_n(pixels.begin() + 16, literals, 0xFF);
        check_rle(pixels);
    }
    std::mt19937 rng(0x190u);
    for (int row = 0; row < 512; ++row) {
        int const count = 33 + static_cast<int>(rng() % (max_width - 32));
        std::vector<std::uint8_t> pixels(count, 0);
        for (int x = 0; x < count;) {
            if (rng() % 6 == 0) x += 1 + static_cast<int>(rng() % 31);
            else pixels[x++] = static_cast<std::uint8_t>(1 + rng() % 255);
        }
        check_rle(pixels);
    }
}

void Avx2AlphaZReadBitExact() {
    constexpr int max_width = 127, guard = 17, z_count = 137, a_count = 149;
    std::mt19937 rng(0xA2B117u);
    auto literal = [&] { return static_cast<std::uint8_t>(1 + rng() % 255); };
    std::vector<std::uint16_t> xlat(65536);
    for (std::size_t i = 0; i < xlat.size(); ++i) xlat[i] = static_cast<std::uint16_t>(40503u * i + 0x1357u);
    std::array<std::uint16_t, 256> aLUT{};
    std::array<std::uint16_t, max_width + 2 * guard> initial{};
    for (auto &pixel : initial) pixel = static_cast<std::uint16_t>(rng());
    std::array<std::uint16_t, z_count> zbuf{};
    std::array<std::uint16_t, a_count> abuf{};
    std::array<signed char, max_width> zs{};
    auto const z_end = reinterpret_cast<std::uintptr_t>(zbuf.data() + z_count);
    auto const a_end = reinterpret_cast<std::uintptr_t>(abuf.data() + a_count);
    constexpr auto z_size = z_count * sizeof(std::uint16_t), a_size = a_count * sizeof(std::uint16_t);

    constexpr int alpha_modes[] = {0, 173, -1};
    auto set_inputs = [&](bool aligned, int alpha) {
        // The pixel index is ORed with the LUT entry even when the low byte is nonzero.
        for (int a = 0; a < 256; ++a) {
            int const lvl = (13 * a) & 255;
            aLUT[a] = static_cast<std::uint16_t>((lvl << 8) | (aligned ? 0 : (a | 0x41)));
        }
        for (auto &a : abuf) a = static_cast<std::uint16_t>(alpha < 0 ? int(rng() & 255u) : alpha);
        for (auto &z : zbuf) z = static_cast<std::uint16_t>(rng());
        constexpr std::uint16_t depths[] = {65535, 0, 1, 126, 127, 128, 129, 30000,
                                            32000, 32001, 32767, 32768, 65406, 65407, 65408, 65534};
        std::copy(std::begin(depths), std::end(depths), zbuf.begin() + 1);
        std::fill_n(zbuf.begin() + 17, 16, 65535);
        std::fill_n(zbuf.begin() + 33, 16, 0);
    };
    auto check = [&](int sample, const std::uint8_t *src, int width, int z_min,
                     int leadskip = 0, const std::uint8_t *guarded = nullptr) {
        auto const initial_z = zbuf;
        auto const initial_a = abuf;
        for (int z_start : {1, z_count - std::max(1, width / 2)}) {
            for (int a_start : {3, a_count - std::max(1, width / 3)}) {
                auto expected = initial, actual = initial;
                auto *ref = expected.data() + guard, *dst = actual.data() + guard;
                auto *zb = zbuf.data() + z_start, *ab = abuf.data() + a_start;
                if (guarded) {
                    FastRLEBlitTransXlatAlphaZRead16(ref, src, width, leadskip, z_min, zb, ab, z_end, z_size,
                                                     a_end, a_size, zs.data(), xlat.data(), aLUT.data(), 0);
                    Avx2RleTransXlatAlphaZRead16(dst, guarded, width, leadskip, z_min, zb, ab, z_end, z_size,
                                                  a_end, a_size, zs.data(), xlat.data(), aLUT.data());
                } else {
                    FastBlitTransXlatAlphaZRead16(ref, src, width, z_min, zb, ab, z_end, z_size,
                                                  a_end, a_size, xlat.data(), aLUT.data(), 0);
                    Avx2BitTransXlatAlphaZRead16(dst, src, width, z_min, zb, ab, z_end, z_size,
                                                  a_end, a_size, xlat.data(), aLUT.data());
                }
                Require(zbuf == initial_z && abuf == initial_a, "alpha Z-read blit modified depth or alpha");
                if (actual != expected) {
                    auto const diff = std::mismatch(actual.begin(), actual.end(), expected.begin());
                    char message[224];
                    std::snprintf(message, sizeof(message),
                        "%s sample=%d width=%d skip=%d z_min=%d z=%d a=%d ab0=%u lut0=%04X pixel=%td got=%04X expected=%04X",
                        guarded ? "Avx2RleTransXlatAlphaZRead16" : "Avx2BitTransXlatAlphaZRead16",
                        sample, width, leadskip, z_min, z_start, a_start, unsigned(ab[0]), unsigned(aLUT[0]),
                        diff.first - actual.begin() - guard, unsigned(*diff.first), unsigned(*diff.second));
                    throw std::runtime_error(message);
                }
            }
        }
    };

    std::array<std::uint8_t, 97> bit{};
    for (bool aligned : {true, false}) {
        for (int alpha : alpha_modes) {
            set_inputs(aligned, alpha);
            for (int width = 0; width <= 97; ++width) {
                for (int density : {0, 3, 4}) {
                    for (auto &v : bit) v = int(rng() % 4) < density ? literal() : 0;
                    for (int z_min : {-50, 0, 127, 128, 32000, 65407, 65534, 65535})
                        check(density, bit.data(), width, z_min);
                }
            }
        }
    }

    auto encode = MakeGuardedRleEncoder();
    auto check_rle = [&](int row, const std::vector<std::uint8_t> &pixels) {
        auto [encoded, guarded] = encode(pixels);
        set_inputs(row % 2 == 0, alpha_modes[row % std::size(alpha_modes)]);
        for (auto &offset : zs) offset = static_cast<signed char>(int(rng() & 255u) - 128);
        zs[0] = -128;
        zs[1] = 127;
        for (int leadskip = 0; leadskip <= 16; ++leadskip) {
            int const width = static_cast<int>(pixels.size()) - leadskip;
            for (int z_min : {-20, 127, 128, 30000, 65407, 65408})
                check(row, encoded.data(), width, z_min, leadskip, guarded);
        }
    };
    constexpr int random_rows = 256;
    for (int row = 0; row < random_rows; ++row) {
        int const count = 64 + static_cast<int>(rng() % (max_width - 63));
        std::vector<std::uint8_t> pixels(count, 0);
        for (int x = 0; x < count;) {
            if (rng() % 9 == 0) x += 1 + static_cast<int>(rng() % 23);
            else pixels[x++] = literal();
        }
        if (row % 5 == 0) std::fill_n(pixels.begin(), 16, 0);
        std::generate_n(pixels.begin() + 16, 32, literal);
        check_rle(row, pixels);
    }
    // The final 16 pixels may end in a two-byte skip after any number of literals.
    for (int literals = 0; literals <= 16; ++literals) {
        std::vector<std::uint8_t> pixels(32, 0);
        std::fill_n(pixels.begin() + 16, literals, 0xFF);
        check_rle(random_rows + literals, pixels);
    }
}

void Avx2RowsBitExact() {
    constexpr int height = 5, max_width = 300;
    using Bytes = std::array<std::uint8_t, (2 * max_width + 17) * height + 64>;
    alignas(32) Bytes source{}, actual{};
    Bytes expected{};
    for (std::size_t i = 0; i < source.size(); ++i)
        source[i] = static_cast<std::uint8_t>(37 * i + i / 256 + 11);
    auto reset = [&] {
        actual.fill(0xA5);
        expected = actual;
    };
    for (int offset : {1, 3, 17, 31}) {
        auto const *src = source.data() + offset;
        auto *dst = actual.data() + offset;
        auto *ref = expected.data() + offset;
        for (int width = 1; width <= max_width; ++width) {
            int const spitch = width + 7, dpitch = width + 13, pitch16 = 2 * width + 17;
            reset();
            for (int y = 0; y < height; ++y)
                std::memcpy(ref + y * dpitch, src + y * spitch, width);
            Avx2StreamCopyRows(dst, dpitch, src, spitch, width, height);
            Require(actual == expected, "Avx2StreamCopyRows changed row bytes, pitch padding or guards");

            reset();
            for (int y = 0; y < height; ++y) {
                auto const value = static_cast<std::uint8_t>(0xD1 + y);
                std::memset(ref + y * dpitch, value, width);
                Avx2FillBytes(dst + y * dpitch, width, value);
            }
            Require(actual == expected, "Avx2FillBytes changed fill bytes, pitch padding or guards");

            reset();
            for (int y = 0; y < height; ++y) {
                auto const value = static_cast<std::uint16_t>(0xB435 + 0x103 * y);
                for (int x = 0; x < width; ++x)
                    std::memcpy(ref + y * pitch16 + 2 * x, &value, sizeof(value));
                Avx2FillRow16(dst + y * pitch16, width, value);
            }
            Require(actual == expected, "Avx2FillRow16 changed fill words, pitch padding or guards");
        }
    }
}

void CellHeightAndFastMathTests() {
    constexpr int level_height = 104;
    constexpr int positions[][2] = {{0, 0}, {128, 128}, {255, 0}, {0, 255}, {255, 255}, {37, 201}};
    for (auto const &[x, y] : positions) {
        // Rises in 256ths of a level are clamped before adding the base and truncating the total toward zero.
        int const rises[] = {
            x, y, 256 - x, 256 - y,
            x + y - 256, y - x, 256 - x - y, x - y,
            x + y, y - x, 512 - x - y, 256 + x - y,
            x + y, 256 + y - x, 512 - x - y, 256 + x - y,
            128, 128, 128, 128
        };
        static_assert(std::size(rises) == 20);
        for (int cell_height : {-3, 0, 5}) {
            int const base = cell_height * level_height;
            Require(EvalCellHeight(cell_height, 0, x, y, level_height) == base, "flat cell height differs");
            Require(EvalCellHeight(cell_height, 21, x, y, level_height) == base
                    && EvalCellHeight(cell_height, UINT32_MAX, x, y, level_height) == base,
                    "unknown ramp changed the cell base");
            for (unsigned ramp = 1; ramp <= 20; ++ramp) {
                int const limit = ramp <= 12 ? 256 : (ramp <= 16 ? 512 : 128);
                int const rise = std::clamp(rises[ramp - 1], 0, limit);
                int const expected = (base * 256 + rise * level_height) / 256;
                int const actual = EvalCellHeight(cell_height, ramp, x, y, level_height);
                Require(actual >= base && actual <= base + limit * level_height / 256, "cell ramp exceeded its bounds");
                if (actual != expected) {
                    char message[128];
                    std::snprintf(message, sizeof(message), "cell=%d ramp=%u x=%d y=%d got=%d expected=%d",
                                  cell_height, ramp, x, y, actual, expected);
                    throw std::runtime_error(message);
                }
                Require(EvalCellHeight(cell_height, ramp, x + 256, y - 256, level_height) == expected,
                        "cell ramp used coordinates outside the low byte");
            }
        }
    }

    // The synthetic mantissa represents 1 + index / 16384; odd exponents select the upper half.
    std::vector<std::uint32_t> sqrt_table(16384);
    for (std::uint32_t i = 0; i < sqrt_table.size(); ++i) sqrt_table[i] = i << 9;
    auto root = [&](double value) { return FastMathSqrtRetail(value, sqrt_table.data()); };
    Require(std::bit_cast<std::uint64_t>(root(0.0)) == 0 && std::bit_cast<std::uint64_t>(root(-0.0)) == 0,
            "retail square root did not return positive zero for both zeros");
    Require(root(4.0) == 2.0 && root(-4.0) == root(4.0), "retail square root did not use the magnitude");
    for (int n = -63; n <= 63; ++n) {
        double const scale = std::ldexp(1.0, n);
        double const square = scale * scale;
        Require(root(square) == scale && root(2.0 * square) == 1.5 * scale,
                "retail square root mishandled an even or odd power of two");
    }
    for (int i = 0; i < 8192; ++i) {
        double const value = 1.0 + (i + 0.5) / 8192.0;
        double const expected = 1.0 + i / 16384.0;
        Require(root(value) == expected && root(-2.0 * value) == expected + 0.5,
                "retail square root selected the wrong mantissa bucket");
    }

    constexpr double pi = 3.141592653589793;
    constexpr float half_pi = static_cast<float>(pi / 2);
    std::vector<float> atan_table(4097);
    for (std::size_t i = 0; i < atan_table.size(); ++i) atan_table[i] = static_cast<float>(i) / 4096.0f;
    auto angle = [&](double y, double x) {
        return FastMathAtan2Retail(y, x, 1.0f / 1024.0f, atan_table.data(), half_pi, -half_pi, pi);
    };
    Require(angle(0, 0) == 0.0 && angle(1, 0) == half_pi && angle(-1, 0) == -half_pi,
            "retail atan2 vertical axis differs");
    double const acute = atan_table[682];
    Require(angle(2, 3) == acute && angle(2, -3) == pi - acute
            && angle(-2, -3) == -(pi - acute) && angle(-2, 3) == -acute,
            "retail atan2 quadrant or truncated ratio differs");
    Require(angle(4096.75, 1024) == atan_table.back() && angle(4097, 1024) == half_pi
            && angle(-8, 1) == -half_pi, "retail atan2 last entry or overflow clamp differs");
    Require(angle(1.0, 1e-12) == half_pi && angle(-1.0, -1e-12) == -(pi - half_pi),
            "retail atan2 failed to clamp a ratio beyond the int32 index range");

    constexpr float spacing = 0.01f;
    for (int i = 0; i <= 4096; ++i) atan_table[i] = static_cast<float>(std::atan(i * double(spacing)));
    auto lookup = [&](double y, double x) {
        return FastMathAtan2Retail(y, x, spacing, atan_table.data(), half_pi, -half_pi, pi);
    };
    for (int x : {-319, -71, -3, 3, 71, 319}) {
        for (int y = -120; y <= 120; ++y) {
            Require(std::abs(lookup(y, x) - std::atan2(double(y), double(x))) <= spacing + 1e-6,
                    "atan2 exceeded one table step in an unclamped quadrant");
        }
    }
    Require(lookup(1, 1) == atan_table[100] && lookup(-1, -1) == -(pi - atan_table[100]),
            "atan2 reciprocal scaling lost a table boundary");

    std::vector<float> sin_table(0x2800);
    for (std::size_t i = 0; i < sin_table.size(); ++i) sin_table[i] = static_cast<float>(i) + 0.25f;
    auto check_trig = [&](int raw, int sine, int cosine) {
        double const rad = raw / 8.0;
        Require(FastMathSinCosRetail(rad, 8.0f, sin_table.data(), false) == sin_table[sine],
                "retail sine index differs");
        Require(FastMathSinCosRetail(rad, 8.0f, sin_table.data(), true) == sin_table[cosine],
                "retail cosine index differs");
    };
    check_trig(0, 0, 0x800);
    check_trig(6, 3, 0x803);
    check_trig(7, 4, 0x804);
    check_trig(-1, 1, 0x801);
    check_trig(-6, 0x1FFD, 0x27FD);
    check_trig(-7, 0x1FFE, 0x27FE);
    check_trig(0x3FFD, 0x1FFF, 0x27FF);
    check_trig(0x3FFE, 0x1FFF, 0x27FF);
    check_trig(0x3FFF, 0x1FFF, 0x27FF);
    check_trig(-3, 0x1FFF, 0x27FF);
    check_trig(0x4000, 0, 0x800);
    check_trig(100000 * 0x4000 + 7, 4, 0x804);
    check_trig(-100000 * 0x4000 - 7, 0x1FFE, 0x27FE);

    // The shortest turns between FF00 and 0100 cross zero in opposite directions.
    auto check_facing = [](int start_frame, int frames, std::int16_t rot, int now, bool rotating,
                           std::uint16_t positive, std::uint16_t negative) {
        Require(FacingIsRotatingAt(start_frame, frames, rot, now) == rotating, "facing timer state differs");
        Require(FacingCurrentRawAt(0x0100, 0xFF00, start_frame, frames, rot, now) == positive,
                "positive facing wrap differs");
        Require(FacingCurrentRawAt(0xFF00, 0x0100, start_frame, frames, rot, now) == negative,
                "negative facing wrap differs");
    };
    check_facing(100, 4, 0, 101, false, 0x0100, 0xFF00);
    check_facing(100, 4, -128, 101, false, 0x0100, 0xFF00);
    check_facing(-1, 3, 128, 0, true, 0xFF80, 0x0080);
    check_facing(-1, 3, 128, 1000, true, 0xFF80, 0x0080);
    check_facing(-1, 0, 128, 1000, false, 0x0100, 0xFF00);
    check_facing(100, 4, 128, 100, true, 0xFF00, 0x0100);
    check_facing(100, 4, 128, 101, true, 0xFF80, 0x0080);
    check_facing(100, 4, 128, 102, true, 0, 0);
    check_facing(100, 4, 128, 103, true, 0x0080, 0xFF80);
    check_facing(100, 4, 128, 104, false, 0x0100, 0xFF00);
    check_facing(100, 4, 128, 105, false, 0x0100, 0xFF00);
    check_facing(100, 4, 513, 101, true, 0x0100, 0xFF00);
    Require(FacingCurrentRawAt(11, 0, 100, 3, 3, 101) == 5 && FacingCurrentRawAt(0, 11, 100, 3, 3, 101) == 6,
            "facing did not truncate the signed step before applying the remaining time");
}

#ifdef _M_IX86
struct Dist2DProbe {
    static inline int ecx, arg1;
    static int __fastcall Target(int dx, int, int dy) {
        ecx = dx;
        arg1 = dy;
        return ClampDist2DSq(dx, dy);
    }
};

struct SpotLightProbe {
    static inline std::uint32_t ecx, edx;
    static inline int calls;
    static void __fastcall Target(std::uint32_t frame, std::uint32_t stack) {
        ecx = frame;
        edx = stack;
        ++calls;
    }
};

void TierBGuardTests() {
    auto page = AllocateTestPages(4096, PAGE_EXECUTE_READWRITE);
    auto *const code = page.get();
    auto *cursor = code;
    auto va = [](auto *p) { return reinterpret_cast<std::uint32_t>(p); };
    auto emit = [&](std::initializer_list<std::uint8_t> bytes) {
        cursor = std::copy(bytes.begin(), bytes.end(), cursor);
    };
    auto emit32 = [&](std::uint32_t value) {
        std::memcpy(cursor, &value, sizeof(value));
        cursor += sizeof(value);
    };
    auto flush = [&] {
        Require(FlushInstructionCache(GetCurrentProcess(), code, 4096) != FALSE,
                "could not flush the Tier B guard page");
    };

    std::array<std::uint32_t, 0xD00 / 4> object{};
    using Weapon = std::uint32_t (__thiscall *)(const void *, int);
    auto const weapon = reinterpret_cast<Weapon>(code);
    for (int disp : {0x898, 0xA94}) {
        auto const size = EmitWeaponGuard(code, va(code), disp);
        Require(size == 30, "unexpected weapon guard size");
        cursor = code + size;
        emit({0x8B, 0x44, 0x24, 0x04, 0x0D});
        emit32(0xDEAD0000u);
        emit({0xC2, 0x04, 0x00});
        flush();
        for (int slot = -2; slot <= 25; ++slot) {
            auto const expected = slot < 18 ? va(object.data()) + static_cast<unsigned>(slot * 28 + disp)
                                            : (0xDEAD0000u | static_cast<unsigned>(slot));
            Require(weapon(object.data(), slot) == expected, "weapon guard returned the wrong slot or slow path");
        }
    }

    // A matching owner reaches the chain with the original ECX; a mismatch resumes with CaptureManager.
    constexpr std::uint32_t incoming_ecx = 0x1234ABCDu, slow = 1, resumed = 2;
    std::uint32_t observed_ecx = 0;
    using FieldGuard = std::uint32_t (__fastcall *)(const void *, std::uint32_t);
    auto const call = reinterpret_cast<FieldGuard>(code);
    cursor = code;
    emit({0x56, 0x55, 0x8B, 0xF1, 0x8B, 0xEA, 0xB9});
    emit32(incoming_ecx);
    auto *const guard = cursor;
    auto *const resume = code + 64;
    auto field_exit = [&](std::uint32_t marker) {
        emit({0x89, 0x0D});
        emit32(va(&observed_ecx));
        emit({0xB8});
        emit32(marker);
        emit({0x5D, 0x5E, 0xC3});
    };
    cursor = resume;
    field_exit(resumed);
    auto finish_guard = [&](std::size_t size, std::size_t expected) {
        Require(size == expected, "unexpected field guard size");
        cursor = guard + size;
        field_exit(slow);
        flush();
    };
    finish_guard(EmitResetMindControlGuard(guard, va(guard), va(resume)), 19);
    object[0x2BC / 4] = 0x89ABCDEFu;
    object[0x2C0 / 4] = 0x11223344u;
    Require(call(object.data(), 0x11223344u) == slow && observed_ecx == incoming_ecx,
            "mind control match skipped the chain or changed ECX");
    Require(call(object.data(), 0x91223344u) == resumed && observed_ecx == object[0x2BC / 4],
            "mind control mismatch did not resume with CaptureManager in ECX");

    for (int disp : {0x2DC, 0x500}) {
        finish_guard(EmitPointerNullSkipGuard(guard, va(guard), disp, va(resume)), 14);
        for (auto value : {0u, 1u, 0x80000000u}) {
            object[disp / 4] = value;
            Require(call(object.data(), 0) == (value ? slow : resumed), "pointer guard took the wrong exit");
        }
    }

    // The 0x5F6500 frame must preserve the caller's EBX, stack argument and return address.
    constexpr std::uint32_t saved_ebx = 0x76543210u;
    std::uint32_t before = 0, after = 0, restored_ebx = 0;
    auto *const prologue = code + 64;
    cursor = code;
    emit({0x53, 0xBB});
    emit32(saved_ebx);
    emit({0x89, 0x25});
    emit32(va(&before));
    emit({0x52, 0x33, 0xD2, 0xE8});
    emit32(va(prologue) - va(cursor + 4));
    emit({0x89, 0x25});
    emit32(va(&after));
    emit({0x89, 0x1D});
    emit32(va(&restored_ebx));
    emit({0x5B, 0xC3});
    cursor = prologue;
    emit({0x83, 0xEC, 0x0C, 0x53, 0x33, 0xDB});
    Require(EmitDist2DObjUnwind(cursor, va(cursor), va(&Dist2DProbe::Target)) == 9,
            "unexpected distance unwind size");
    flush();
    using Distance = int (__fastcall *)(int, int);
    auto const distance = reinterpret_cast<Distance>(code);
    auto check_distance = [&](int dx, int dy) {
        before = after = restored_ebx = 0;
        Dist2DProbe::ecx = Dist2DProbe::arg1 = 0;
        int const result = distance(dx, dy);
        Require(before != 0 && before == after && restored_ebx == saved_ebx,
                "distance unwind failed to restore ESP or EBX");
        Require(Dist2DProbe::ecx == dx && Dist2DProbe::arg1 == dy && result == ClampDist2DSq(dx, dy),
                "distance tail jump changed ECX, the stack argument or the result");
    };
    check_distance(3, 4);
    check_distance(12, -35);
    check_distance(-30000, 40000);

    // _ftol consumes ST(0) and returns the truncated integer in EDX:EAX without changing ECX.
    if (CpuHasSse3()) {
        constexpr std::uint32_t sentinel_ecx = 0x5A5AA5A5u;
        volatile std::uint32_t ftol_ecx = 0;
        auto *const ftol_stub = code + 64;
        Require(EmitFtolSse3(ftol_stub) == 17, "unexpected SSE3 _ftol size");
        cursor = code;
        emit({0xB9});
        emit32(sentinel_ecx);
        emit({0xDD, 0x44, 0x24, 0x04, 0xE8});
        emit32(va(ftol_stub) - va(cursor + 4));
        emit({0x89, 0x0D});
        emit32(va(&ftol_ecx));
        emit({0xC3});
        flush();

        using Ftol = std::int64_t (__cdecl *)(double);
        auto const convert = reinterpret_cast<Ftol>(code);
        struct Conversion { double input; std::int64_t expected; };
        constexpr Conversion cases[] = {
            {0.0, 0}, {-0.0, 0}, {1.9, 1}, {-1.9, -1}, {12345.999, 12345}, {-12345.999, -12345},
            {2147483647.9, 2147483647LL}, {-2147483648.9, -2147483648LL},
            {5000000000.75, 5000000000LL}, {-5000000000.75, -5000000000LL}
        };
        for (auto const &[input, expected] : cases) {
            ftol_ecx = 0;
            Require(convert(input) == expected, "SSE3 _ftol returned the wrong signed 64-bit truncation");
            Require(ftol_ecx == sentinel_ecx, "SSE3 _ftol changed ECX");
        }
    }

    // The spotlight dispatcher receives EBP and the pre-call ESP, and drawing resumes with both intact.
    constexpr std::uint32_t spot_ebp = 0x12345678u, spot_marker = 0xC0DEF00Du;
    volatile std::uint32_t expected_esp = 0, resumed_esp = 0, resumed_ebp = 0;
    volatile std::uint32_t entry_ebp = 0, restored_ebp = 0;
    cursor = code;
    emit({0x89, 0x2D});
    emit32(va(&entry_ebp));
    emit({0x55, 0xBD});
    emit32(spot_ebp);
    emit({0x89, 0x25});
    emit32(va(&expected_esp));
    auto const trampoline_size = EmitSpotLightTrampoline(cursor, va(cursor), va(&SpotLightProbe::Target), va(resume));
    Require(trampoline_size == 14, "unexpected spotlight trampoline size");
    cursor += trampoline_size;
    emit({0x33, 0xC0, 0x5D, 0xC3});
    cursor = resume;
    emit({0x89, 0x25});
    emit32(va(&resumed_esp));
    emit({0x89, 0x2D});
    emit32(va(&resumed_ebp));
    emit({0x5D, 0x89, 0x2D});
    emit32(va(&restored_ebp));
    emit({0xB8});
    emit32(spot_marker);
    emit({0xC3});
    flush();

    using SpotCaller = std::uint32_t (__cdecl *)();
    auto const draw = reinterpret_cast<SpotCaller>(code);
    SpotLightProbe::calls = 0;
    SpotLightProbe::ecx = SpotLightProbe::edx = 0;
    auto const marker = draw();
    Require(SpotLightProbe::calls == 1 && SpotLightProbe::ecx == spot_ebp
            && expected_esp != 0 && SpotLightProbe::edx == expected_esp,
            "spotlight dispatcher did not receive the original EBP and ESP exactly once");
    Require(marker == spot_marker && resumed_esp == expected_esp && resumed_ebp == spot_ebp
            && restored_ebp == entry_ebp, "spotlight trampoline missed the resume target or changed ESP or EBP");
}
#endif

void InPlaceStubTests() {
    constexpr std::uint32_t cell_site = 0x0047B3A0u, sqrt_site = 0x004CAC40u, slow = 0x00123456u;
    std::array<std::uint8_t, 110> code;
    auto word = [&](std::size_t offset) {
        std::uint32_t value;
        std::memcpy(&value, code.data() + offset, sizeof(value));
        return value;
    };
    constexpr std::uint8_t cell[] = {
        0x80, 0xB9, 0x1C, 0x01, 0x00, 0x00, 0x00, 0x75, 0x11,
        0x0F, 0xBE, 0x81, 0x1B, 0x01, 0x00, 0x00, 0x0F, 0xAF, 0x05, 0xC0, 0xE7, 0x89, 0x00,
        0xC2, 0x04, 0x00, 0xE9
    };
    code.fill(0xA5);
    Require(EmitCellGetHeightInPlace(nullptr, cell_site, slow) == 0
            && EmitCellGetHeightInPlace(code.data(), cell_site, slow) == 31 && code[31] == 0xA5
            && std::equal(std::begin(cell), std::end(cell), code.begin()) && cell_site + 31u + word(27) == slow,
            "cell height encoding, length or ramp target differs");

    code.fill(0xA5);
    Require(EmitFastSqrtInPlace(nullptr, sqrt_site, slow) == 0, "sqrt stub accepted a null destination");
    auto const size = EmitFastSqrtInPlace(code.data(), sqrt_site, slow);
    Require(size <= 105 && size == 89 && code[size] == 0xA5, "sqrt stub length differs");
    Require(code[17] == 0x74 && 19 + code[18] == 84 && code[34] == 0x73 && 36 + code[35] == 84
            && code[50] == 0x74 && 52 + code[51] == 58 && code[58] == 0xD1 && code[59] == 0xF8,
            "sqrt carry, exponent or parity jump target differs");
    Require(code[63] == 0x8B && code[64] == 0x0C && code[65] == 0x8D && word(66) == 0x008650BCu
            && code[83] == 0xC3 && code[84] == 0xE9 && sqrt_site + 89u + word(85) == slow,
            "sqrt table address, return or fallback target differs");
#ifdef _M_IX86
    static std::array<std::uint32_t, 16384> table{};
    for (unsigned i = 0; i < table.size(); ++i) table[i] = i << 9;
    static bool used_fallback;
    using Root = float (__cdecl *)(double);
    Root const fallback = [](double value) {
        used_fallback = true;
        return FastMathSqrtRetailF(value, table.data());
    };
    auto page = AllocateTestPages(4096, PAGE_EXECUTE_READWRITE);
    auto const va = [](auto *ptr) { return reinterpret_cast<std::uint32_t>(ptr); };
    Require(EmitFastSqrtInPlace(page.get(), va(page.get()), va(fallback)) == size, "relocated sqrt length differs");
    // The executable fixture uses a distinct mantissa for every retail table index.
    auto const table_va = va(table.data());
    std::memcpy(page.get() + 66, &table_va, sizeof(table_va));
    Require(FlushInstructionCache(GetCurrentProcess(), page.get(), size) != FALSE, "could not flush sqrt stub");
    auto const root = reinterpret_cast<Root>(page.get());
    auto check = [&](double value, bool expect_fallback) {
        auto const expected = FastMathSqrtRetailF(value, table.data());
        used_fallback = false;
        float const actual = root(value);
        Require(used_fallback == expect_fallback, "sqrt stub took the wrong path");
        Require(std::bit_cast<std::uint32_t>(actual) == std::bit_cast<std::uint32_t>(expected),
                "sqrt stub differs from FastMathSqrtRetailF");
    };
    for (double value : {1.0, -2.0, -0.375, 9.0, 12345.25, std::ldexp(1.0, -126), std::ldexp(1.0, 127),
                         std::bit_cast<double>(UINT64_C(0x3FF0007EFFFFFFFF))}) check(value, false);
    for (double value : {0.0, -0.0, std::bit_cast<double>(UINT64_C(0x3FF0007F00000000)),
                         std::bit_cast<double>(UINT64_C(0x3FF0007FFFFFFFFF)),
                         std::bit_cast<double>(UINT64_C(0x3FFFFFFFFFFFFFFF)), std::bit_cast<double>(UINT64_C(1)),
                         std::ldexp(1.0, -130), std::ldexp(1.0, 128), 1e300, -1e300}) check(value, true);
    for (int i = 0; i < 8192; ++i) {
        double const v = 1.0 + (i + 0.5) / 8192.0;
        check(v, false);
        check(-2.0 * v, false);
    }
#endif
}

#ifdef _M_IX86
struct MapCellProbe {
    static inline const void *map;
    static inline const short *cell;
    static inline int calls;

    static std::uint32_t __fastcall Miss(const void *self, void *, const short *xy) {
        map = self;
        cell = xy;
        ++calls;
        return 0xABCDEF01u;
    }
};
#endif

void MapCellStubTests() {
    constexpr std::uint32_t site = 0x005657A0u, slow = 0x00123456u;
    std::array<std::uint8_t, 62> code;
    code.fill(0xA5);
    auto const size = EmitMapCellByCellInPlace(code.data(), site, slow);
    Require(!EmitMapCellByCellInPlace(nullptr, site, slow) && size == 48 && size <= 56 && code[size] == 0xA5,
            "map lookup exceeded its retail span");
    for (int pos : {21, 31, 38}) {
        Require(code[pos] == (pos == 21 ? 0x73 : 0x74) && pos + 2 + static_cast<std::int8_t>(code[pos + 1]) == 43,
                "map lookup missed the shared fallback");
    }
    std::uint32_t displacement;
    std::memcpy(&displacement, code.data() + 44, sizeof(displacement));
    Require(code[40] == 0xC2 && code[41] == 4 && !code[42] && code[43] == 0xE9
            && site + 48u + displacement == slow, "map lookup return or fallback target differs");
    code.fill(0xA5);
    Require(!EmitObjectGetMapCoordsInPlace(nullptr) && EmitObjectGetMapCoordsInPlace(code.data()) == 57
            && code[57] == 0xA5 && code[2] == 0x9C && code[24] == 0xA0 && code[21] == 0x50 && code[43] == 0x5A
            && code[54] == 0xC2 && code[55] == 4 && !code[56], "map coordinate stub changed its ABI or size");
#ifdef _M_IX86
    auto page = AllocateTestPages(4096, PAGE_EXECUTE_READWRITE);
    auto va = [](auto *ptr) { return reinterpret_cast<std::uint32_t>(ptr); };
    auto *stub = page.get();
    Require(EmitMapCellByCellInPlace(stub, va(stub), va(&MapCellProbe::Miss)) == size
            && EmitObjectGetMapCoordsInPlace(stub + 64) == 57
            && FlushInstructionCache(GetCurrentProcess(), stub, 128) != FALSE, "could not prepare map stubs");
    auto const lookup = reinterpret_cast<std::uint32_t (__thiscall *)(const void *, const short *)>(stub);
    std::array<std::uint32_t, 0x140 / 4> map{};
    std::vector<std::uint32_t> slots(0x40000);
    auto check = [&](short x, short y, std::uint32_t expected = 0) {
        short const cell[] = {x, y};
        MapCellProbe::calls = 0;
        auto const result = lookup(map.data(), cell);
        if (expected) {
            Require(!MapCellProbe::calls && result == expected, "valid map cell went to the wrong slot or fallback");
        } else {
            Require(result == 0xABCDEF01u && MapCellProbe::calls == 1 && MapCellProbe::map == map.data()
                    && MapCellProbe::cell == cell, "map fallback lost this or the original cell argument");
        }
    };
    check(0, 0);
    map[0x13C / 4] = va(slots.data());
    check(17, 5);
    slots[0] = 1;
    slots[511] = 2;
    slots[5 * 512 + 17] = 3;
    slots.back() = 4;
    check(0, 0, 1);
    check(-1, 1, 2);
    check(17, 5, 3);
    check(511, 511, 4);
    check(-1, 0);
    check(0, -1);
    check(0, 512);
    check(512, 511);

    auto const get_cell = reinterpret_cast<short *(__thiscall *)(const void *, short *)>(stub + 64);
    std::array<int, 0xA4 / 4> obj{};
    constexpr int values[] = {INT32_MIN, -65537, -257, -256, -255, -1, 0, 1, 255, 256, 257, 131071, INT32_MAX};
    for (int x : values) {
        for (int y : values) {
            obj[0x9C / 4] = x;
            obj[0xA0 / 4] = y;
            short out[] = {123, 456, 789, 321};
            Require(get_cell(obj.data(), out + 1) == out + 1 && out[1] == static_cast<short>(x / 256)
                    && out[2] == static_cast<short>(y / 256) && out[0] == 123 && out[3] == 321,
                    "map coordinates lost truncation, half-word packing, guards or result pointer");
        }
    }
#endif
}

void ObjectHeightStubTest() {
    constexpr std::uint32_t site = 0x005F5F40u, slow = 0x00123456u;
    std::array<std::uint8_t, 83> code;
    code.fill(0xA5);
    Require(EmitObjectGetHeightInPlace(nullptr, site, slow) == 0, "object height accepted a null destination");
    auto const size = EmitObjectGetHeightInPlace(code.data(), site, slow);
    Require(size == 82 && code[size] == 0xA5, "object height stub exceeded its retail span");
    auto word = [&](int pos) {
        std::uint32_t v;
        std::memcpy(&v, code.data() + pos, sizeof(v));
        return v;
    };
    auto branch = [&](int pos, int opcode, int target) {
        Require(code[pos] == opcode && pos + 2 + static_cast<std::int8_t>(code[pos + 1]) == target,
                "object height short branch changed condition or destination");
    };
    branch(14, 0x75, 74);
    branch(30, 0xE3, 74);
    branch(35, 0xE3, 74);
    branch(45, 0x75, 74);
    branch(63, 0x74, 71);
    Require(word(26) == 0x0087F924u && word(53) == 0x0089E7C0u && word(67) == 0x00AC13BCu,
            "object height used incorrect map or height globals");
    Require(code[73] == 0xC3 && code[77] == 0xE9 && site + 82u + word(78) == slow,
            "object height return or fallback address differs");
#ifdef _M_IX86
    auto page = AllocateTestPages(4096, PAGE_EXECUTE_READWRITE);
    auto *const stub = page.get();
    auto va = [](auto *ptr) { return reinterpret_cast<std::uint32_t>(ptr); };
    std::array<int, 0xA8 / 4> obj{};
    std::array<unsigned char, 0x120> cell{};
    std::vector<std::uint32_t> slots(512 * 512);
    std::uint32_t map = 0;
    int level = 104, bridge = 416;
    Require(EmitObjectGetHeightInPlace(stub, va(stub), va(stub + 96)) == size, "relocated height size differs");
    syringe_detail::Store32(stub + 26, va(&map));
    syringe_detail::Store32(stub + 53, va(&level));
    syringe_detail::Store32(stub + 67, va(&bridge));
    // The fallback returns the exact object pointer it received.
    stub[96] = 0x8B;
    stub[97] = 0xC1;
    stub[98] = 0xC3;
    Require(FlushInstructionCache(GetCurrentProcess(), stub, 99) != FALSE, "could not flush object height stub");
    auto const height = reinterpret_cast<int (__thiscall *)(const void *)>(stub);
    auto fallback = [&] { return static_cast<std::uint32_t>(height(obj.data())) == va(obj.data()); };
    auto &x = obj[0x9C / 4], &y = obj[0xA0 / 4];
    obj[0xA4 / 4] = 135;
    Require(fallback(), "null map did not preserve this");
    map = va(slots.data());
    Require(fallback(), "null cell did not preserve this");
    for (int px : {0, 255, 256, 0x10000, 0x1FFFF}) {
        for (int py : {0, 255, 256, 0x10000, 0x1FFFF}) {
            x = px;
            y = py;
            auto &slot = slots[(py / 256) * 512 + px / 256];
            slot = va(cell.data());
            for (int h : {-128, -2, 0, 4, 127}) {
                cell[0x11B] = static_cast<unsigned char>(h);
                for (int on_bridge : {0, 1, 255}) {
                    obj[0x8C / 4] = on_bridge;
                    Require(height(obj.data()) == 135 - h * level - (on_bridge ? bridge : 0),
                            "object height indexed the wrong cell or lost sign or bridge height");
                }
            }
            cell[0x11C] = 1;
            Require(fallback(), "ramp did not preserve this");
            cell[0x11C] = 0;
            slot = 0;
        }
    }
    std::fill(slots.begin(), slots.end(), va(cell.data()));
    for (int invalid : {-1, 0x20000, INT32_MIN}) {
        x = invalid;
        y = 0;
        Require(fallback(), "out-of-map X did not preserve this");
        x = 0;
        y = invalid;
        Require(fallback(), "out-of-map Y did not preserve this");
    }
#endif
}

void EliteAndRangeTests() {
    auto elite = [](float value) { return IsEliteFloatBits(std::bit_cast<std::uint32_t>(value)); };
    Require(!elite(0.0f) && !elite(-0.0f) && !elite(-2.0f), "zero or negative veterancy was elite");
    Require(!elite(1.9999999f) && elite(2.0f) && elite(2.5f), "elite veterancy threshold differs");
    Require(IsEliteFloatBits(0x7F800000u) && !IsEliteFloatBits(0xFF800000u), "elite infinity handling differs");
    Require(!IsEliteFloatBits(0x7FC00000u) && !IsEliteFloatBits(0x7F800001u), "quiet or signaling NaN was elite");

    for (int range : {0, -1, INT32_MIN})
        Require(!IsOutOfRange2DSafe(INT32_MIN, 0, INT32_MAX, 0, range), "nonpositive range culled a target");
    Require(!IsOutOfRange2DSafe(4099, 0, 0, 0, 4096) && IsOutOfRange2DSafe(4100, 0, 0, 0, 4096),
            "padded range did not include exactly 4099 for range 4096");
    Require(!IsOutOfRange2DSafe(1, 2, 4, 6, 3) && IsOutOfRange2DSafe(1, 2, 4, 7, 3),
            "negative deltas changed the circular range boundary");
    Require(!IsOutOfRange2DSafe(INT32_MIN, 0, 0, 0, INT32_MAX)
            && IsOutOfRange2DSafe(INT32_MIN, 0, INT32_MAX, 0, INT32_MAX), "large range or coordinate wrapped");
    Require(IsOutOfRange2DSafe(INT32_MIN, 0, INT32_MAX, 100000, INT32_MAX),
            "overflow of the squared distance admitted a distant target");
}

void LocoInterfaceTests() {
    using Iid = std::array<std::uint32_t, 4>;
    constexpr Iid locomotion{0x070F3290u, 0x11D19841u, 0xA00009B7u, 0xD1AFDD24u};
    constexpr Iid piggyback{0x92FEA800u, 0x11D1A184u, 0xA0000AB7u, 0xD1AFDD24u};
    std::uint8_t self[0x20]{};
    auto check = [&](const Iid &iid, bool allow, void *expected, const char *message) {
        void *out = self + 1;
        auto const hr = MatchLocoInterfaceSse2(self, iid.data(), allow, &out);
        Require(hr == (expected ? S_OK : E_NOINTERFACE) && out == expected, message);
    };
    check(locomotion, false, self + 4, "IID_ILocomotion offset differs");
    check(piggyback, true, self + 0x18, "IID_IPiggyback offset differs");
    check(piggyback, false, nullptr, "disabled IID_IPiggyback was not rejected and cleared");
    check({0, 0, 0xC0, 0x46000000}, false, self + 4, "IUnknown offset differs");
    check({0x109, 0, 0xC0, 0x46000000}, false, self, "IPersistStream did not return self");
    check({0x10C, 0, 0xC0, 0x46000000}, false, self, "IPersist did not return self");
    check({0x10D, 0, 0xC0, 0x46000000}, true, nullptr, "unknown COM interface accepted");
    check({0, 0, 0xC0, 0x46000001}, true, nullptr, "IUnknown with a different GUID tail accepted");
    Require(MatchLocoInterfaceSse2(self, locomotion.data(), true, nullptr) == E_NOINTERFACE,
            "locomotion accepted a null output pointer");
}

void RecruitPreFilterTests() {
    static constexpr TaskForceSlot matches[] = {{2, 7}, {3, 7}};
    static constexpr std::int32_t occupied[] = {1, 0};
    struct Candidate {
        std::uint32_t owner = 1;
        bool aircraft = false;
        std::uint32_t wanted = 7, current_team = 0;
        bool alive = true;
        int health = 100;
        bool initializing = false, limbo = false, recruitable = true, override_recruit = false;
        int priority = 0;
        std::uint32_t blocked = 0;
        const TaskForceSlot *slots = matches;
        const std::int32_t *counts = occupied;
    };
    auto pass = [](Candidate c) {
        return CanUnitPassRecruitPreFilter(c.owner, 1, c.aircraft, 7, c.wanted, c.current_team, 9,
            c.alive, c.health, c.initializing, c.limbo, c.recruitable, c.override_recruit,
            c.priority, 5, c.blocked, c.slots, c.counts, 2);
    };
    Require(pass({}), "eligible recruit rejected");
    Require(!pass({.owner = 2}), "foreign recruit accepted");
    Require(pass({.aircraft = true}) && !pass({.aircraft = true, .wanted = 8}) && pass({.wanted = 8}),
            "aircraft type restriction differs");
    Require(!pass({.current_team = 9}), "recruited a member of the same team");
    Require(!pass({.alive = false}) && !pass({.health = 0}), "dead recruit accepted");
    Require(!pass({.limbo = true}) && pass({.initializing = true, .limbo = true}), "limbo recruitment gate differs");
    Require(!pass({.recruitable = false}) && pass({.recruitable = false, .override_recruit = true}),
            "recruitability override differs");
    Require(pass({.current_team = 8, .priority = 4}) && !pass({.current_team = 8, .priority = 5})
            && !pass({.current_team = 8, .priority = 6}) && pass({.priority = 6}), "team priority gate differs");
    Require(!pass({.blocked = 0x80000000u}) && !pass({.slots = nullptr}) && !pass({.counts = nullptr}),
            "blocked recruit or missing task force data accepted");
    constexpr std::int32_t first_full[] = {2, 0};
    constexpr TaskForceSlot second_only[] = {{2, 8}, {3, 7}};
    Require(!pass({.counts = first_full}), "open duplicate slot bypassed a full first match");
    Require(pass({.slots = second_only, .counts = first_full}), "missed the first match in slot two");
}

void Avx2AndFastPathTests() {
    InPlaceStubTests();
    MapCellStubTests();
    ObjectHeightStubTest();
    CopyKey0SpanBitExact();
    IsAllZeroTests();
    EliteAndRangeTests();
    LocoInterfaceTests();
    RecruitPreFilterTests();
    Require(ClampDist2DSq(0, 0) == 0 && ClampDist2DSq(3, 4) == 25, "incorrect squared distance");
    Require(ClampDist2DSq(-30000, 40000) == INT32_MAX && ClampDist2DSq(46340, 0) == 2147395600
            && ClampDist2DSq(46341, 0) == INT32_MAX, "squared distance saturation boundary differs");
    Require(ClampDist2DSq(INT32_MIN, 0) == INT32_MAX && ClampDist2DSq(INT32_MAX, INT32_MAX) == INT32_MAX,
            "extreme squared distance wrapped");

    constexpr BoxRect full{0, 0, 32, 24}, clip{-4, -3, 24, 16};
    BoxRect out{};
    Require(BSurfaceFillClip(32, 24, full, full, out) && out.x == 0 && out.y == 0
            && out.width == 32 && out.height == 24, "full BSurface fill was clipped");
    Require(BSurfaceFillClip(32, 24, clip, {6, 7, 21, 13}, out) && out.x == 2 && out.y == 4
            && out.width == 18 && out.height == 9, "BSurface fill lost the original negative clip origin");
    Require(BSurfaceFillClip(32, 24, clip, {2, 1, 10, 7}, out) && out.x == 0 && out.y == 0
            && out.width == 8 && out.height == 5, "BSurface fill crossed the top or left surface edge");
    Require(!BSurfaceFillClip(32, 24, full, {0, 0, 0, 5}, out)
            && !BSurfaceFillClip(32, 24, full, {0, 0, 5, 0}, out), "empty BSurface fill accepted");
    Require(!BSurfaceFillClip(32, 24, full, {32, 1, 4, 4}, out)
            && !BSurfaceFillClip(32, 24, clip, {24, 4, 2, 2}, out), "out-of-bounds BSurface fill accepted");

    Require(EvalCellShadowFromMask(false, false, 0) == -2 && EvalCellShadowFromMask(true, false, 0xFF) == -1,
            "unmapped cell shadow ignored visibility");
    for (bool visible : {false, true}) {
        Require(EvalCellShadowFromMask(visible, true, 0) == -1 && EvalCellShadowFromMask(visible, true, 0xFF) == -2
                && EvalCellShadowFromMask(visible, true, 0x80) == 1 && EvalCellShadowFromMask(visible, true, 0x01) == 33
                && EvalCellShadowFromMask(visible, true, 0xAA) == -2, "mapped cell shadow frame differs");
    }

    auto const b = MakeLocalRadarBounds(64, 26, 8, 10, 19);
    Require(b.min_s_base == 80 && b.max_s_base == 120 && b.min_d == -12 && b.max_d == 8,
            "local radar diamond bounds differ");
    for (int h : {0, 1, 5}) {
        auto by_sum = [&](int s) { return InLocalRadarFlat(b, s / 2, s - s / 2, h); };
        auto by_diff = [&](int d) { return InLocalRadarFlat(b, 50 + d, 50, h); };
        int const min_s = b.min_s_base + h, max_s = b.max_s_base + h;
        Require(InLocalRadarFlat(b, 50, 50, h) && InLocalRadarFlat(b, 48, 53, h), "radar rejected interior cells");
        Require(by_sum(min_s + 1) && !by_sum(min_s), "radar minimum sum edge differs");
        Require(by_sum(max_s) && !by_sum(max_s + 1), "radar maximum sum edge differs");
        Require(by_diff(b.min_d + 1) && !by_diff(b.min_d), "radar minimum difference edge differs");
        Require(by_diff(b.max_d - 1) && !by_diff(b.max_d), "radar maximum difference edge differs");
    }

    AlphaLightRectBitExact();
    SpotLightBitExact();
    CellHeightAndFastMathTests();
    if (CpuHasAvx2()) {
        Avx2CopyKey0RectBitExact();
        Avx2PgiPreFilterTests();
        Avx2RemapBitExact();
        Avx2AlphaZReadBitExact();
        Avx2RowsBitExact();
    }
#ifdef _M_IX86
    TierBGuardTests();
#endif
}

void FastVectorFind() {
    constexpr std::uint32_t target = 0x89ABCDEFu;
    auto check = [&](const std::uint32_t *vec, int count, int expected) {
        auto verify = [&](int actual, const char *name) {
            if (actual == expected) return;
            char message[112];
            std::snprintf(message, sizeof(message), "%s count=%d got=%d expected=%d", name, count, actual, expected);
            throw std::runtime_error(message);
        };
        verify(FastFindPtr32(vec, count, target), "FastFindPtr32");
        if (CpuHasAvx2()) verify(Avx2FindPtr32(vec, count, target), "Avx2FindPtr32");
    };
    check(nullptr, 0, -1);
    for (int count = 1; count <= 73; ++count) {
        alignas(32) std::uint32_t storage[75]{};
        auto *vec = storage + 1;
        vec[count] = target;
        check(vec, count, -1);
        vec[count] = 0;
        for (int i = 0; i < count; ++i) {
            vec[i] = target;
            check(vec, count, i);
            for (int j = i + 1; j < count; ++j) {
                vec[j] = target;
                check(vec, count, i);
                vec[j] = 0;
            }
            vec[i] = 0;
        }
    }
}

void FastBuildingAnimFind() {
    constexpr std::uint32_t target = 0x89ABCDEFu;
    alignas(std::uint32_t) unsigned char bldg[0x600]{};
    Require(!FastFindBuildingAnim32(bldg, target), "FastFindBuildingAnim32 matched a zero-filled building");
    auto check_offset = [&](int offset, bool expected) {
        std::memcpy(bldg + offset, &target, sizeof(target));
        if (FastFindBuildingAnim32(bldg, target) != expected) {
            char message[96];
            std::snprintf(message, sizeof(message), "FastFindBuildingAnim32 expected %s at offset 0x%X",
                          expected ? "a match" : "no match", unsigned(offset));
            throw std::runtime_error(message);
        }
        std::memset(bldg + offset, 0, sizeof(target));
    };
    for (int offset : {0x12C, 0x130, 0x1D4, 0x2C8, 0x548}) check_offset(offset, true);
    for (int i = 0; i < 21; ++i) check_offset(0x55C + i * 4, true);
    for (int j = 0; j < 8; ++j) check_offset(0x5C8 + j * 4, true);
    for (int offset : {0x128, 0x544, 0x558, 0x5B0, 0x5C4, 0x5E8}) check_offset(offset, false);
}

void AntiStutterBudgetAndCache() {
    PluginSettings const defaults{};
    Require(!defaults.smooth_path_budget && defaults.enable_fast_syringe_hooks && defaults.enable_fast_regular_path,
            "smooth path budget or fast hook defaults changed");
    Require(!defaults.enable_ai_unstuck_fix, "AI unstuck fix enabled by default");
    Require(defaults.enable_hunt_retention_fix, "Hunt retention fix disabled by default");
    Require(defaults.smart_hunt_targeting && RetailPaths{}.smart_hunt_targeting && RetailPaths{}.Mask() == 0,
            "Smart Hunt must default on but require the ground frame cache");
    Require(defaults.path_budget_us == 4000 && defaults.path_min_quota == 12, "path budget defaults changed");
    RetailPaths clears{};
    clears.fast_buffer_clear = defaults.EffectiveFastBufferClear();
    Require(clears.AnyParallel() && clears.Mask() == (1u << 30), "buffer clears did not enable workers");
    RetailPaths detach{};
    detach.detach_object_fast = defaults.EffectiveDetachObjectFast();
    Require(detach.AnyParallel() && detach.Mask() == (1ull << 31), "object detach did not enable workers");
    RetailPaths dirty{};
    dirty.fast_dirty_area = defaults.EffectiveFastDirtyArea();
    Require(!dirty.AnyParallel() && dirty.Mask() == (1ull << 32), "dirty area feature mask or worker gate changed");
    RetailPaths batch{};
    batch.parallel_blit_queue = defaults.EffectiveParallelBlitQueue();
    Require(batch.AnyParallel() && batch.Mask() == (1ull << 33), "blit queue did not enable workers");
    RetailPaths render{};
    render.fast_lasers = defaults.EffectiveFastLasers();
    render.fast_radar = defaults.EffectiveFastRadar();
    render.fx_overdraw_dedup = defaults.EffectiveFxOverdrawDedup();
    Require(!render.AnyParallel() && render.Mask() == (7ull << 34), "serial render feature mask or worker gate changed");
    PluginSettings path_settings{};
    path_settings.enable_render = path_settings.enable_combat = false;
    RetailPaths paths{};
    paths.fast_hier_path = path_settings.EffectiveFastHierPath();
    Require(paths.Mask() == (1ull << 39), "fast hierarchical path mask or subsystem gate changed");
    paths.long_route_cache = path_settings.EffectiveLongRouteCache();
    Require(paths.Mask() == ((1ull << 39) | (1ull << 40)), "long route cache mask or subsystem gate changed");
    PathBudgetTracker budget;
    budget.Configure(1000000, 3500, 4);
    int frame = 42;
    std::int64_t tick = 0;
    auto run_path = [&](int us) {
        budget.BeginPath(frame, tick, 0);
        tick += us;
        budget.EndPath(tick);
    };
    for (int i = 0; i < 3; ++i) {
        run_path(2000);
        Require(!budget.ShouldDefer(frame), "path budget deferred before the minimum quota");
    }
    run_path(100);
    Require(budget.ShouldDefer(frame), "path budget ignored the quota and time limit");
    Require(!budget.ShouldDefer(frame + 1), "path deferral carried into the next frame");

    // Nested work contributes only once to the outer path's 2000 us.
    ++frame;
    budget.BeginPath(frame, tick, 0);
    tick += 500;
    run_path(1000);
    tick += 500;
    budget.EndPath(tick);
    run_path(1000);
    run_path(499);
    Require(!budget.ShouldDefer(frame), "nested path time counted twice at 3499 us");
    run_path(1);
    Require(budget.ShouldDefer(frame), "nested path timing missed the 3500 us threshold");

    unsigned delays = 0;
    for (std::uintptr_t key = 0x1000; key < 0x1080; key += 16) {
        int const delay = PathBudgetTracker::StaggerDelay(key, frame);
        Require(delay >= 1 && delay <= 8, "path delay outside the 1 to 8 frame range");
        delays |= 1u << (delay - 1);
    }
    Require(delays == 0xFFu, "distinct units did not spread across all eight path delays");

    budget.Configure(1000000, defaults.path_budget_us, defaults.path_min_quota);
    frame = 90;
    for (int i = 0; i < 27; ++i) {
        int delay = 0;
        Require(!budget.EvaluateDefer(0x100000 + i * 0x400, frame, false, 0, false, delay),
                "cold frame throttled before twice the house budget");
        run_path(300);
    }
    int burst_deferrals = 0;
    for (int i = 0; i < 100; ++i) {
        int delay = 0;
        bool const deferred = budget.EvaluateDefer(0x100000 + i * 0x400, frame, false, 0, false, delay);
        if (i < 27) Require(!deferred, "burst guard deferred a same-frame retry");
        if (deferred) {
            Require(delay >= 1 && delay <= 3, "cold frame exceeded the four-frame block stride");
            ++burst_deferrals;
        }
    }
    Require(burst_deferrals > 0 && burst_deferrals < 73, "burst guard failed to rotate block requests");

    auto balanced = [](int a, int b) {
        return b > 0 && a * 100 >= b * 75 && a * 100 <= b * 133;
    };
    auto simulate = [&](bool no_path, bool new_orders, bool reverse) {
        budget.Configure(1000000, defaults.path_budget_us, defaults.path_min_quota);
        auto charge_path = [&](int hid) {
            budget.BeginPath(frame, tick, hid);
            tick += 300;
            budget.EndPath(tick);
        };
        // Both houses reach sustained overload before the 800 units spawn.
        for (frame = 96; frame < 100; ++frame) {
            for (int hid : {0, 3}) {
                for (int i = 0; i < 32; ++i) charge_path(hid);
            }
        }

        int const stride = no_path ? 4 : 12;
        std::array<std::uint64_t, 800> grants{};
        std::array<int, 800> wake_frame{};
        std::array<int, 4> half_grants{};
        for (frame = 100; frame < 160; ++frame) {
            for (int offset = 0; offset < 800; ++offset) {
                int const i = reverse ? 799 - offset : offset;
                if (frame < wake_frame[i]) continue;
                int const hid = i < 400 ? 0 : 3;
                std::uintptr_t const unit = 0x400000 + i * 0x400;
                bool const fresh = new_orders && !grants[i];
                int delay = 0;
                if (budget.EvaluateDefer(unit, frame, fresh, hid, no_path, delay)) {
                    Require(frame != wake_frame[i], "unit missed its scheduled retry under sustained overload");
                    Require(delay > 0 && delay < (fresh ? 2 : stride), "path retry exceeded its stride");
                    wake_frame[i] = frame + delay;
                    continue;
                }
                grants[i] |= UINT64_C(1) << (frame - 100);
                ++half_grants[i / 200];
                charge_path(hid);
                Require(!budget.EvaluateDefer(unit, frame, false, hid, false, delay),
                        "same-frame recursive block retry was deferred after a grant");
            }
        }
        auto const [blue_first, blue_second, red_first, red_second] = half_grants;
        Require(balanced(blue_first, blue_second), "Blue path grants favored one half of Logic[]");
        Require(balanced(red_first, red_second), "Red path grants favored one half of Logic[]");
        Require(balanced(blue_first + blue_second, red_first + red_second), "path grants favored one house");
        auto const window = (UINT64_C(1) << stride) - 1;
        for (auto history : grants) {
            Require(std::countr_zero(history) < (new_orders ? 2 : stride), "unit missed its first path deadline");
            for (int start = 0; start + stride <= 60; ++start) {
                Require(((history >> start) & window) != 0, "unit starved for an entire path stride");
            }
            if (!new_orders) Require(std::popcount(history) == 60 / stride, "unexpected overload grant rate");
        }
        for (int i = 0; i < 800; ++i) {
            int delay = 0;
            Require(!budget.EvaluateDefer(0x400000 + i * 0x400, 1, false, i < 400 ? 0 : 3, no_path, delay),
                    "frame rollback retained an overloaded house stride");
        }
        return grants;
    };
    for (bool no_path : {true, false}) {
        for (bool new_orders : {false, true}) {
            auto const forward = simulate(no_path, new_orders, false);
            Require(forward == simulate(no_path, new_orders, true), "Logic[] order changed a unit's grant frames");
        }
    }

    constexpr int count = 320;
    constexpr std::uint8_t houses[] = {0, 1, 2, 5};
    std::vector<GroundFrameEntry> units(count);
    std::vector<int> expected;
    for (int i = 0; i < count; ++i) {
        auto const owner = houses[i % 4];
        std::uintptr_t const object = i % 11 == 3 ? 0 : 0x1000u + 16u * i;
        units[i] = {i % 13 == 5 ? -1 : i, object, i * 2, i * 3, owner, 0, 0};
        if (object && units[i].index >= 0 && (owner == 1 || owner == 5)) expected.push_back(i);
    }
    auto read = [&](int i) -> std::optional<GroundFrameEntry> {
        if (!units[i].object) return std::nullopt;
        return units[i];
    };
    auto ranges = [](int n, auto work) {
        work(n / 2, n);
        work(0, n / 4);
        work(n / 4, n / 2);
    };
    GroundFrameCache cache;
    auto const vec = reinterpret_cast<std::uintptr_t>(units.data());
    auto const first = units.front().object, mid = units[count / 2].object, last = units.back().object;
    Require(!cache.ValidForFrame(-1), "unbuilt ground cache accepted its initial frame");
    Require(cache.Build(frame, count, vec, first, mid, last, read, ranges), "ground frame cache build failed");
    Require(cache.ValidForFrame(frame) && !cache.ValidForFrame(frame + 1), "ground cache frame validity differs");
    Require(cache.Matches(frame, count, vec, first, mid, last), "unchanged ground frame missed the cache");
    Require(!cache.Matches(frame + 1, count, vec, first, mid, last), "ground cache reused a previous frame");
    Require(!cache.Matches(frame, count - 1, vec, first, mid, last), "ground cache ignored a count change");
    Require(!cache.Matches(frame, count, vec + 1, first, mid, last), "ground cache ignored a vector change");
    Require(!cache.Matches(frame, count, vec, first + 16, mid, last), "ground cache ignored a new first unit");
    Require(!cache.Matches(frame, count, vec, first, mid + 16, last), "ground cache ignored a new middle unit");
    Require(!cache.Matches(frame, count, vec, first, mid, last + 16), "ground cache ignored a new last unit");

    constexpr unsigned mask = (1u << 1) | (1u << 5);
    std::vector<int> visited;
    int const end = cache.VisitHousesOrdered(mask, [&](const GroundFrameEntry &entry) {
        Require(entry.owner == 1 || entry.owner == 5, "ground cache visited an unselected house");
        visited.push_back(entry.index);
        return true;
    });
    Require(end == count && visited == expected, "ground cache visits differed from the ordered linear scan");
    visited.clear();
    int const next = cache.VisitHousesOrdered(mask, [&](const GroundFrameEntry &entry) {
        visited.push_back(entry.index);
        return visited.size() < 17;
    });
    Require(visited.size() == 17 && std::equal(visited.begin(), visited.end(), expected.begin())
            && next == visited.back() + 1, "ground cache failed to stop and resume after the selected unit");

    units.resize(2);
    units[0] = {0, 0x1000, 20 * 256, 20 * 256, 1, 0, 0};
    units[1] = {1, 0x1010, 180 * 256, 180 * 256, 5, 0, 0};
    auto build_pair = [&](int at_frame) {
        Require(cache.Build(at_frame, 2, vec, units[0].object, units[1].object, units[1].object, read, ranges),
                "two-unit ground cache build failed");
    };
    build_pair(frame);
    Require(cache.HasAnyInCellBox(1u << 1, 22, 22, 8), "ground box missed nearby house 1");
    Require(!cache.HasAnyInCellBox(1u << 1, 100, 100, 12), "empty ground box reported house 1");
    Require(!cache.HasAnyInCellBox(1u << 5, 22, 22, 8), "ground box ignored the house mask");
    Require(cache.HasAnyInCellBox(mask, 175, 175, 10), "ground box missed house 5 in a combined mask");

    int zone_calls = 0;
    auto zone = [&](int mzone, int i) {
        return cache.CachedZone(mzone, i, units[i].x, units[i].y, [&](int, int) { return ++zone_calls; });
    };
    Require(zone(2, 0) == 1 && zone(2, 0) == 1 && zone_calls == 1, "repeated ground zone lookup missed");
    Require(zone(2, 1) == 2 && zone(2, 1) == 2 && zone_calls == 2, "ground zone cache mixed unit indices");
    Require(zone(3, 0) == 3 && zone(2, 0) == 1 && zone_calls == 3, "ground zone cache mixed movement zones");
    build_pair(++frame);
    Require(zone(2, 0) == 4 && zone(2, 0) == 4 && zone_calls == 4, "ground zone survived a frame rebuild");
    Require(cache.ValidForFrame(frame) && !cache.ValidForFrame(frame - 1), "ground cache kept the old frame");
    cache.Invalidate();
    Require(!cache.ValidForFrame(frame), "invalidated ground cache still matched its frame");

    GroundTileCache::TopCollector top;
    top.Add(11, 30, 0);
    top.Add(22, 60, 1);
    top.Add(33, 10, 2);
    top.Add(44, 50, 3);
    top.Add(55, 20, 4);
    top.Add(66, 40, 5);
    top.Add(66, 70, 5);
    static_assert(GroundTileCache::TopK == 32 && sizeof(GroundTileCache) == sizeof(void *));
    for (int i = 6; i < 34; ++i) {
        Require(top.Cutoff() == (i < 32 ? 0 : (i - 31) * 10), "ground cutoff advanced before eviction");
        top.Add(11u * (i + 1), 10 * (i + 2), i);
    }
    top.Add(385, 30, 34);
    top.Add(66, 60, 35);
    Require(top.count == 32 && top.Cutoff() == 30, "ground collector lost its full-tile cutoff");
    Require(top.CutoffAt(0) == 0 && top.CutoffAt(8) == 280 && top.CutoffAt(16) == 200 && top.CutoffAt(33) == 0,
            "ground collector returned the wrong ranked cutoff");
    constexpr int tail_indices[] = {5, 1, 3, 0}, tail_scores[] = {70, 60, 50, 30};
    for (int i = 0; i < 32; ++i) {
        int const idx = i < 28 ? 33 - i : tail_indices[i - 28];
        int const score = i < 28 ? 350 - 10 * i : tail_scores[i - 28];
        Require(top.indices[i] == idx && top.targets[i] == 11u * (idx + 1) && top.scores[i] == score,
                "ground collector lost the highest distinct targets or their order");
    }

    GroundTileCache tiles;
    GroundTileCache::Key const key{1, 0x2000, 1, 32, 2, 8, 2, 2, true, false};
    tiles.Clear();
    Require(!tiles.Find(key, frame) && tiles.TargetIndices(key) == std::array<int, GroundTileCache::TopK>{},
            "cold ground tile cache returned targets or indices");
    constexpr int max_age = 2;
    tiles.Store(key, frame, top);
    for (int age = 0; age <= max_age; ++age) {
        auto const *hit = tiles.Find(key, frame + age, max_age);
        Require(hit && hit->count == top.count && hit->targets == top.targets && tiles.TargetIndices(key) == top.indices,
                "ground tile cache lost targets or indices within two frames");
    }
    Require(!tiles.Find(key, frame + 3, max_age), "ground tile cache retained expired targets");
    tiles.Store(key, frame + 3, top);
    Require(tiles.Find(key, frame + 3, max_age), "ground tile cache missed a refreshed entry");
    tiles.Clear();
    Require(!tiles.Find(key, frame + 3, max_age), "ground tile cache retained targets after clear");
}

void GroundFrameCacheSpatialTest() {
    static_assert(sizeof(GroundFrameCache) < 4096);
    static_assert(sizeof(GroundFrameEntry) == (sizeof(void *) == 4 ? 20 : 32));
    GroundFrameCache cache;
    constexpr GroundFrameEntry entries[] = {
        {0, 0x1000, 16 * 256, 8 * 256, 1, 1, 0, 3},
        {1, 0x1010, 8 * 256, 7 * 256, 31, 1, 0},
        {2, 0x1020, 16 * 256 - 1, 16 * 256 - 1, 5, 15, 0, -3},
        {3, 0x1030, 8 * 256, 8 * 256, 31, 6, 0, 2},
        {-1, 0x1040, 9 * 256, 9 * 256, 1, 6, 0, -128},
        {5, 0x1050, 8 * 256, 16 * 256, 5, 6, 0, -1},
        {6, 0x1060, 9 * 256, 14 * 256, 1, 1, 0},
        {7, 0x1070, -256, -512, 5, 1, 0},
        {8, 0x1080, 300 * 256, 500 * 256, 31, 1, 0},
        {9, 0x1090, 17 * 256, 15 * 256, 5, 1, 0},
        {10, 0x10A0, 24 * 256, 16 * 256, 1, 1, 0}
    };
    auto build = [&](int frame, int count) {
        return cache.Build(frame, count, reinterpret_cast<std::uintptr_t>(entries), entries[0].object,
            entries[count / 2].object, count ? entries[count - 1].object : 0, [&](int i) { return entries[i]; },
            [](int n, auto work) { work(n / 2, n); work(0, n / 2); });
    };
    auto box = [&](std::uint32_t owners, int cx, int cy, int pad) {
        std::vector<int> visited;
        Require(cache.VisitCellBox(owners, cx, cy, pad, [&](const GroundFrameEntry &e) {
            visited.push_back(e.index);
            return true;
        }), "valid spatial query aborted");
        Require(cache.HasAnyInCellBox(owners, cx, cy, pad) == !visited.empty(), "ground box filters disagree");
        return visited;
    };
    auto reject = [](const GroundFrameEntry &) { return false; };
    Require(!cache.VisitCellBox(0, 0, 0, -1, reject), "unbuilt spatial cache accepted a query");
    Require(!cache.VisitHousesUnordered(0, reject), "unbuilt cache accepted an unordered visit");
    Require(cache.BuildingOwners() == 0 && cache.MinZLowerBound() == INT32_MIN, "cold cache exposed ground bounds");
    Require(build(1, static_cast<int>(std::size(entries))), "spatial cache build failed");
    Require(cache.BuildingOwners() == ((1u << 31) | (1u << 5)) && cache.MinZLowerBound() == -192,
            "ground bounds missed a building owner, lost signed height or included an invalid entry");
    constexpr unsigned mask = (1u << 1) | (1u << 5);
    for (unsigned owners : {0u, 1u, 1u << 31, mask, mask | (1u << 30), ~0u}) {
        std::vector<const GroundFrameEntry *> ordered, flat;
        Require(cache.VisitHousesOrdered(owners, [&](const GroundFrameEntry &e) {
            ordered.push_back(&e);
            return true;
        }) == static_cast<int>(std::size(entries)), "ordered house scan stopped early");
        Require(cache.VisitHousesUnordered(owners, [&](const GroundFrameEntry &e) {
            flat.push_back(&e);
            return true;
        }) && std::ranges::is_permutation(flat, ordered), "flat house scan missed, duplicated or added entries");
        if (!owners) Require(flat.empty(), "empty house mask visited a target");
    }
    Require(box(~0u, 8, 8, 0) == std::vector<int>{2, 3, 6}, "single tile lost its edges or Technos order");
    Require(box(mask, 15, 15, 1) == std::vector<int>{2, 6, 0, 9, 5},
            "multi-house box missed a tile, included another owner or reordered entries");
    Require(box(1u << 31, 8, 8, 1) == std::vector<int>{1, 3}, "paired rows lost the high house bit");
    Require(box(~0u, 100, 100, 2).empty() && box(0, 8, 8, 0).empty() && box(mask, 8, 8, -1).empty(),
            "empty spatial query visited a target");
    Require(box(~0u, INT32_MIN, -8, 2) == std::vector<int>{7}
            && box(~0u, 400, INT32_MAX, 2) == std::vector<int>{8}, "spatial coordinates did not clamp to edge tiles");
    Require(box(~0u, 128, 128, 128) == std::vector<int>{7, 1, 2, 3, 6, 0, 9, 5, 10, 8},
            "full-width box lost a row or visited an invalid entry");
    std::vector<int> stopped;
    Require(!cache.VisitCellBox(mask, 15, 15, 1, [&](const GroundFrameEntry &e) {
        stopped.push_back(e.index);
        return stopped.size() < 3;
    }) && stopped == std::vector<int>{2, 6, 0}, "spatial query ignored early abort");
    stopped.clear();
    auto stop_fourth = [&](const GroundFrameEntry &e) {
        stopped.push_back(e.index);
        return stopped.size() < 4;
    };
    Require(!cache.VisitHousesUnordered(mask, stop_fourth) && stopped == std::vector<int>{0, 6, 10, 2},
            "flat scan merged house vectors or ignored an early abort");
    stopped.clear();
    cache.Invalidate();
    Require(!cache.VisitHousesUnordered(mask, stop_fourth) && stopped.empty(), "invalidated cache exposed house entries");
    Require(!cache.VisitCellBox(mask, 16, 8, 0, reject), "invalidated spatial cache accepted a query");
    Require(cache.BuildingOwners() == 0 && cache.MinZLowerBound() == INT32_MIN, "invalid cache exposed stale bounds");
    Require(build(2, 1) && box(~0u, 128, 128, 128) == std::vector<int>{0}, "spatial cache retained stale tiles");
    Require(cache.BuildingOwners() == 0 && cache.MinZLowerBound() == 192, "rebuilt cache retained old ground bounds");
    Require(build(3, 0) && cache.BuildingOwners() == 0 && cache.MinZLowerBound() == 0,
            "empty ground frame retained a building or elevation");
    Require(cache.VisitHousesUnordered(~0u, reject), "empty ground frame retained a house entry");
}

void TargetLockTableTest() {
    static_assert(TargetLockTable::NumSlots == 8192 && sizeof(TargetLockTable) == sizeof(void *));
    TargetLockTable locks;
    constexpr std::uintptr_t target = 0x1000u;
    locks.BeginFrame();
    locks.Dec(0, target);
    locks.Inc(-1, target);
    locks.Inc(32, target);
    locks.Inc(0, 0);
    Require(!locks.Count(-1, target) && !locks.Count(32, target) && !locks.Count(0, 0) && !locks.Count(0, target),
            "invalid locks changed the cold table");
    locks.Inc(0, target);
    locks.Inc(0, target);
    locks.Inc(31, target);
    Require(locks.Count(0, target) == 2 && locks.Count(31, target) == 1 && !locks.Count(1, target),
            "target locks leaked across houses");
    locks.Dec(0, target);
    Require(locks.Count(0, target) == 1 && locks.Count(31, target) == 1, "lock decrement changed the wrong house");
    locks.BeginFrame();
    Require(!locks.Count(0, target) && !locks.Count(31, target), "locks survived a new frame");

    // Paired bits ten positions apart cancel in the hash, so all 33 keys probe from slot 8191.
    auto collision = [](unsigned i) { return 0x1FF80u ^ (i << 7) ^ (i << 17); };
    for (unsigned i = 0; i < 33; ++i)
        for (unsigned n = 0; n <= i; ++n) locks.Inc(0, collision(i));
    Require(!locks.Count(0, collision(32)), "lock insertion exceeded the 32-probe limit");
    locks.Inc(0, 0xFFC0u);
    Require(locks.Count(0, 0xFFC0u) == 1, "lock table aliased slots 4095 and 8191");
    for (unsigned i = 0; i < 32; ++i)
        Require(locks.Count(0, collision(i)) == int(i + 1), "colliding target inherited another count");
    locks.Dec(0, collision(0));
    locks.Dec(0, collision(0));
    locks.Dec(0, collision(31));
    Require(!locks.Count(0, collision(0)) && locks.Count(0, collision(31)) == 31,
            "empty lock underflowed or hid a later collision");
    locks.BeginFrame();
    for (unsigned i = 0; i <= UINT16_MAX; ++i) locks.Inc(0, collision(32));
    Require(locks.Count(0, collision(32)) == UINT16_MAX && !locks.Count(0, collision(31)),
            "lock count wrapped or stale probe slots survived a frame change");
}

void CrossZoneReachTest() {
    static_assert(CrossZoneReachCache::Slots == 2048u && sizeof(CrossZoneReachCache) <= 24);
    constexpr int land = 7, sea = 11;
    auto coast = [](int x, int) { return x < 100 ? land : sea; };
    Require(HasZoneFiringCell(104, 80, land, 5, coast) && !HasZoneFiringCell(105, 80, land, 5, coast),
            "tank missed a coastal ship or pursued one beyond shore range");
    Require(HasZoneFiringCell(95, 80, sea, 5, coast) && !HasZoneFiringCell(94, 80, sea, 5, coast),
            "ship missed a coastal unit or pursued one too far inland");
    auto island = [](int r, int x, int y) {
        return HasZoneFiringCell(80, 90, land, r, [=](int px, int py) {
            return px == 80 + x && py == 90 + y ? land : sea;
        });
    };
    for (int x : {-5, 5})
        for (int y : {-5, 5}) Require(island(8, x, y), "outer diagonal missed a firing cell");
    Require(island(1, -1, 1) && island(4, 0, -2) && island(8, 4, 0) && island(6, -1, 0) && island(8, 0, 2),
            "narrow peninsula or island missed a middle or inner ring");
    int probes = 0;
    auto miss = [&](int, int) { ++probes; return sea; };
    for (auto [radius, expected] : {std::pair{0, 0}, {-1, 0}, {3, 8}, {4, 12}, {5, 12}, {6, 16}}) {
        probes = 0;
        Require(!HasZoneFiringCell(80, 90, land, radius, miss) && probes == expected,
                "firing cell probe count changed at a ring boundary");
    }

    CrossZoneReachCache cache;
    int target_x = 94;
    probes = 0;
    auto query = [&](int frame) {
        return cache.Query(frame, 42, 3, sea, 6, [&] {
            return HasZoneFiringCell(target_x, 80, sea, 6, [&](int x, int y) {
                ++probes;
                return coast(x, y);
            });
        });
    };
    Require(query(20) && probes == 1 && query(20) && probes == 1, "shore hit did not stop or was probed twice");
    target_x = 93;
    Require(!query(21) && probes == 17 && !query(21) && probes == 17,
            "shore hit survived a frame change or a miss was not cached");
    target_x = 94;
    cache.BeginSnapshot(21);
    Require(query(21) && probes == 18, "rebuilt target vector reused the previous occupant's reach");
    auto yes = [] { return true; };
    auto no = [] { return false; };
    Require(cache.Query(22, 0, 0, 0, 0, yes) && !cache.Query(22, 1 << 19, 0, 0, 0, no)
            && !cache.Query(22, 0, 16, 0, 0, no) && !cache.Query(22, 0, 0, 1 << 23, 0, no)
            && !cache.Query(22, 0, 0, 0, 16, no), "shore cache mixed targets, movement zones, zones or radii");
    Require(cache.Query(23, 5, 1, 1, 5, yes) && !cache.Query(22, 0, 0, 0, 0, no),
            "frame rollback revived a stale shore result");
}

void SmartHuntScoringTest() {
    constexpr int range = 4 * 256, long_range = 12 * 256;
    auto const score = AdjustThreatScoreForCrowding;
    auto reference = [](int retail, int dist, int weapon, int locks, bool spiral) {
        if (retail <= 0) return retail;
        std::int64_t const diff = std::int64_t(dist) - weapon;
        bool const firing = weapon > 0 && diff <= 128;
        std::int64_t value = std::clamp(retail, 1000, 250000);
        auto const cells = std::clamp<std::int64_t>((firing ? dist : diff) / 256, 0, 500000);
        if (firing) value = value * 4 * 32 / (32 + cells);
        else value = value * 8 / (8 + cells * 4);
        std::int64_t const cap = firing || spiral ? 6 : 4;
        if (locks > cap) value = value * cap / (cap + (locks - cap) * 2);
        return static_cast<int>((firing ? 1000000 : 0) + std::clamp<std::int64_t>(value, 1, firing ? 1000000 : 250000));
    };
    Require(score(1, 0, 0, 0, false) == 1000, "zero weapon range qualified for a firing bonus");
    Require(score(1, range + 255, range, 4, false) == 1000
            && score(1, range + 256, range, 4, false) == 666,
            "pursuit must decay the clamped base at the first full excess cell");
    Require(score(INT32_MAX, range + 256, range, 5, false) == 111110
            && score(INT32_MAX, range + 256, range, 7, true) == 124999,
            "pursuit must clamp the base and truncate distance decay before lock tapering");
    Require(score(50000, range + 256, range, 0, false) == 33333
            && score(200000, range + 20 * 256, range, 0, false) == 18181,
            "pursuit distance decay differs at one or twenty excess cells");
    auto pursue = [&](int n) { return score(110000, range + 256, range, n, false); };
    Require(pursue(0) == 73333 && pursue(4) == pursue(0) && pursue(5) == 48888 && pursue(6) == 36666,
            "pursuit locks did not taper after four");
    int const spiral_far = score(200000, range + 20 * 256, range, 6, true);
    Require(spiral_far == 18181 && score(200000, range + 20 * 256, range, 7, true) == 13635,
            "spiral must decay pursuit distance before tapering after six locks");
    Require(score(200000, range + 256, range, 6, true) > spiral_far,
            "spiral must prefer the closer of two equal-value pursuits");
    for (bool spiral : {false, true}) {
        Require(score(50000, 2 * 256, long_range, 0, spiral) > score(50000, 10 * 256, long_range, 0, spiral),
                "the closer of two equal-value shots in range must win");
        for (int weapon : {INT32_MIN, -1, 0, 1, range, INT32_MAX - 129, INT32_MAX - 128, INT32_MAX}) {
            for (int dist : {INT32_MIN, INT32_MIN + 255, INT32_MIN + 256, -1, 0, 1, 255, 256, 257,
                             range + 128, range + 129, range + 255, range + 256, 85 * 256,
                             499999 * 256, 500000 * 256, 500001 * 256, INT32_MAX}) {
                for (int locks : {INT32_MIN, -1, 0, 4, 5, 6, 7, 1000, 749999, 750000, 750003, 750004, 750005,
                                  750006, 750007, 2999999, 3000000, 3000005, 3000006, 3000007, INT32_MAX}) {
                    int const bound = AdjustThreatScoreUpperBound(dist, weapon, locks, spiral);
                    Require(bound == score(250000, dist, weapon, locks, spiral), "loose threat upper bound");
                    if (weapon == range)
                        Require(AdjustThreatScoreUpperBound(dist, long_range, locks, spiral) >= bound,
                                "maximum weapon range underestimated a shorter weapon's score");
                    for (int val : {INT32_MIN, -1, 0, 1, 999, 1000, 1001, 32768, 249999, 250000, 250001, INT32_MAX}) {
                        int const actual = score(val, dist, weapon, locks, spiral);
                        int const expected = reference(val, dist, weapon, locks, spiral);
                        if (actual != expected) {
                            char message[160];
                            std::snprintf(message, sizeof(message),
                                "Hunt val=%d dist=%d weapon=%d locks=%d spiral=%d got=%d expected=%d",
                                val, dist, weapon, locks, int(spiral), actual, expected);
                            throw std::runtime_error(message);
                        }
                        Require(bound >= actual, "threat exceeded upper bound");
                        if (val > 0) {
                            Require(HuntTargetInRange(dist, weapon) ? actual > 1000000 && actual <= 2000000
                                                                   : actual > 0 && actual <= 250000,
                                    "shot or pursuit escaped its score band");
                        }
                    }
                }
            }
        }
        int const firing = score(1, range + 128, range, INT32_MAX, spiral);
        int const vhp = score(INT32_MAX, range + 129, range, 0, spiral);
        Require(firing == 1000001 && vhp == 250000 && firing > vhp
                && score(1, INT32_MAX, INT32_MAX, INT32_MAX, spiral) > vhp,
                "a saturated shot at maximum range must outrank the strongest pursuit");
        Require(score(INT32_MAX, 255, range, 0, spiral) == 2000000
                && score(INT32_MAX, range, range, 0, spiral) == 1888888
                && score(1, range, range, 0, spiral) == 1003555, "in-range retail clamp or distance decay differs");
        Require(score(150000, range, range, 6, spiral) == 1533333
                && score(150000, range, range, 7, spiral) == 1399999,
                "only the distance-scaled firing bonus should taper after six locks");
        Require(score(1, INT32_MAX, 0, UINT16_MAX, spiral) == 1, "saturation discarded a positive pursuit");
        for (int v : {0, -1, INT32_MIN})
            Require(score(v, 0, range, 0, spiral) == v, "nonpositive retail score changed");
    }
}

void HuntShortlistTest() {
    constexpr int range = 1024;
    std::vector<HuntCandidate> cands;
    for (int i = 127; i >= 0; --i) {
        int const dist = i <= 64 ? range : 2 * range, locks = i == 64 ? 7 : 0;
        cands.push_back({i, dist, locks, AdjustThreatScoreUpperBound(dist, range, locks, false)});
    }
    for (bool tile : {false, true}) {
        for (bool strong_first : {false, true}) {
            GroundTileCache::TopCollector top;
            int best = 0, calls = 0;
            auto cutoff = [&] { return tile ? std::min(best, top.Cutoff()) : best; };
            Require(VisitHuntShortlist(cands, best, tile ? &top : nullptr, [&](const HuntCandidate &c) {
                Require(c.index == calls++ && c.max_possible > cutoff(), "unexpected shortlist order or pruning");
                int const retail = (strong_first && !c.index) || c.index == 64 ? 250000 : 1;
                int const value = AdjustThreatScoreForCrowding(retail, c.dist_lep, range, c.locks, false);
                best = std::max(best, value);
                if (tile) top.Add(c.index + 1, value, c.index);
                return true;
            }), "valid shortlist aborted");
            Require(best == (strong_first ? 1888888 : 1666666) && calls == (strong_first ? (tile ? 64 : 1) : 65),
                    "shortlist skipped a winning tail entry or evaluated a dominated target");
            if (tile) Require(top.Cutoff() == 1003555 && top.indices[0] == (strong_first ? 0 : 64)
                              && top.indices[1] == (strong_first ? 1 : 0), "full tile lost the shortlist winner or runner-up");
        }
    }
    cands.clear();
    for (int i = 127; i >= 0; --i) {
        int const dist = range + 129;
        cands.push_back({i, dist, 0, AdjustThreatScoreUpperBound(dist, range, 0, false)});
    }
    for (bool tile : {false, true}) {
        GroundTileCache::TopCollector top;
        int best = 0, calls = 0;
        Require(VisitHuntShortlist(cands, best, tile ? &top : nullptr, [&](const HuntCandidate &c) {
            Require(c.index == calls++, "out-of-range shortlist lost tie order");
            int const value = AdjustThreatScoreForCrowding(1, c.dist_lep, range, c.locks, false);
            best = std::max(best, value);
            if (tile) top.Add(c.index + 1, value, c.index);
            return true;
        }) && calls == 64 && cands[63].max_possible == 250000 && best == 1000
            && (!tile || top.count == GroundTileCache::TopK), "pursuit winner did not stop the full shortlist");
    }
    for (int target : {64, 127}) {
        int specialist = 0, attempts = 0;
        Require(VisitHuntShortlist(cands, specialist, nullptr, [&](const HuntCandidate &c) {
            Require(c.max_possible > specialist, "pursuit scored a dominated tail candidate");
            ++attempts;
            if (c.index == target) specialist = c.max_possible;
            return true;
        }) && specialist == 250000, "failed first 64 hid the only valid pursuit target");
        // The fallback scans the tail in partition order, not sorted index order.
        auto const hit = std::ranges::find(cands.begin() + 64, cands.end(), target, &HuntCandidate::index);
        Require(hit != cands.end() && attempts == hit - cands.begin() + 1,
                "pursuit did not score exactly through the winning tail candidate");
    }

    auto check_pursuit = [&](int valid, int score, int expected_calls) {
        GroundTileCache::TopCollector top;
        int best = 0, calls = 0;
        Require(VisitHuntShortlist(cands, best, 0, &top, [&](const HuntCandidate &c) {
            ++calls;
            if (c.index < valid) {
                best = score;
                top.Add(c.index + 1, score, c.index);
            }
            return true;
        }, 64u, false, 16u) && calls == expected_calls && top.count == valid && !top.Cutoff(),
            "pursuit ignored the 16-target tile goal or its score cutoff");
    };
    check_pursuit(15, 1000, 128);
    check_pursuit(16, 1000, 64);
    check_pursuit(16, 250000, 16);

    auto check_spiral = [&](bool tile, int locks, int rejected, int expected_calls, int expected_score) {
        cands.clear();
        for (int i = 0; i <= 32; ++i) {
            int const dist = range - i;
            cands.push_back({i, dist, locks, AdjustThreatScoreUpperBound(dist, range, locks, true)});
        }
        GroundTileCache::TopCollector top;
        int best = 0, best_locks = 0, calls = 0;
        Require(VisitHuntShortlist(cands, best, best_locks, tile ? &top : nullptr, [&](const HuntCandidate &c) {
            Require(c.index == 32 - calls, "spiral shortlist did not prefer the closest equal bound");
            if (++calls <= rejected) return true;
            int const value = AdjustThreatScoreForCrowding(c.index ? 1 : 250000, c.dist_lep, range, c.locks, true);
            if (value > best) {
                best = value;
                best_locks = c.locks;
            }
            if (tile) top.Add(c.index + 1, value, c.index);
            return true;
        }, 32u, true, 8u), "spiral shortlist aborted");
        Require(calls == expected_calls && best == expected_score && (!tile || top.count == calls - rejected),
                "spiral ignored the lock or tile threshold, overran its cap or missed the only tail target");
    };
    for (bool tile : {false, true}) {
        check_spiral(tile, 6, 0, 12, 1003657);
        check_spiral(tile, 6, 1, 12, 1003657);
        check_spiral(tile, 6, 4, 12, 1003657);
        check_spiral(tile, 6, 5, tile ? 13 : 12, 1003657);
        check_spiral(tile, 6, 31, 32, 1003657);
        check_spiral(tile, 6, 32, 33, 1888888);
        check_spiral(tile, 7, 0, 32, 1002742);
    }

    auto check_fixed = [&](bool spiral, bool tile, int locks, int rejected, int strong_from,
                           int expected_calls, int expected_winner) {
        int const limit = spiral ? 32 : 64;
        cands.clear();
        for (int i = limit; i >= 0; --i)
            cands.push_back({i, range, locks, AdjustThreatScoreUpperBound(range, range, locks, spiral)});
        GroundTileCache::TopCollector top;
        BestTarget<int> best{-1, 0};
        int calls = 0, best_locks = 0;
        auto visit = [&](const HuntCandidate &c) {
            Require(c.index == calls++, "fixed shortlist lost index tie order");
            if (c.index < rejected) return true;
            int const retail = c.index >= strong_from ? 250000 : 1;
            int const value = AdjustThreatScoreForCrowding(retail, c.dist_lep, range, c.locks, spiral);
            if (value > best.score) {
                best = {c.index, value};
                best_locks = c.locks;
            }
            if (tile) top.Add(c.index + 1, value, c.index);
            return true;
        };
        bool const ok = spiral
            ? VisitHuntShortlistSpecialized<true>(cands, best.score, best_locks, tile ? &top : nullptr, visit)
            : VisitHuntShortlistSpecialized<false>(cands, best.score, best_locks, tile ? &top : nullptr, visit);
        Require(ok && calls == expected_calls && best.object == expected_winner
                && (!tile || top.indices[0] == expected_winner), "fixed shortlist changed the winner or visit count");
    };
    for (bool tile : {false, true}) {
        check_fixed(false, tile, 6, 0, 64, 65, 64);
        check_fixed(false, tile, 6, 0, 0, tile ? 16 : 1, 0);
        check_fixed(true, tile, 6, 0, 0, tile ? 8 : 1, 0);
        check_fixed(true, tile, 6, 5, 32, tile ? 13 : 12, 5);
        check_fixed(true, tile, 7, 0, 32, 32, 0);
        check_fixed(true, tile, 6, 32, 32, 33, 32);
    }

    cands.clear();
    for (int i = 0; i <= 64; ++i) cands.push_back({i, 0, 0, 100});
    GroundTileCache::TopCollector partial;
    int best = 0;
    Require(VisitHuntShortlist(cands, best, &partial, [&](const HuntCandidate &c) {
        if (c.index < 31 || c.index == 64) {
            best = c.max_possible;
            partial.Add(c.index + 1, best, c.index);
        }
        return true;
    }) && partial.count == GroundTileCache::TopK && partial.indices.back() == 64,
        "settled winner prevented an incomplete tile from filling in the tail");

    cands = {{1, 0, 0, 10}, {2, 0, 0, 30}, {3, 0, 0, 20}};
    int calls = 0;
    Require(!VisitHuntShortlist(cands, 0, nullptr, [&](const HuntCandidate &c) {
        ++calls;
        return c.index != 2;
    }) && calls == 1, "small shortlist ignored descending bounds or continued after invalidation");
    calls = 0;
    Require(VisitHuntShortlist(cands, 0, nullptr, [&](const HuntCandidate &) {
        ++calls;
        return true;
    }, 0u, true) && calls == 3, "zero shortlist limit skipped the fallback scan");
}

void TileCacheSmartTest() {
    constexpr int range = 1024;
    auto candidate = [](int index, int dist, int locks) {
        return HuntCandidate{index, dist, locks, AdjustThreatScoreUpperBound(dist, range, locks, false)};
    };
    std::array<HuntCandidate, GroundTileCache::TopK> pool;
    for (int i = 1; i <= int(pool.size()); ++i) pool[pool.size() - i] = candidate(i, range + i * 256, 0);
    pool[0] = candidate(32, range + 129, 16);
    auto check = [&](int previous, auto retail, std::vector<int> expected, int winner, const char *message) {
        auto cands = pool;
        BestTarget<int> best{0, previous};
        int best_locks = 0;
        std::vector<int> calls;
        Require(VisitTileCacheSmart(cands, best.score, best_locks, [&](const HuntCandidate &c) {
            calls.push_back(c.index);
            int const val = AdjustThreatScoreForCrowding(retail(c.index), c.dist_lep, range, c.locks, false);
            if (val > best.score) {
                best = {c.index, val};
                best_locks = c.locks;
            }
            return true;
        }) && calls == expected && best.object == winner, message);
    };
    check(0, [](int i) { return i == 4 ? 200000 : 1000; }, {1, 2, 3, 4}, 4,
          "cached pursuit did not pick the best of four unsaturated targets");
    check(100, [](int i) { return i <= 4 ? 0 : 50000; }, {1, 2, 3, 4, 5}, 5,
          "cached pursuit did not stop at the fifth target after four failures");

    pool[0] = candidate(32, range + 129, 7);
    // At the same 100000 bound, the closer target 32 precedes target 3.
    check(0, [](int i) { return i == 32 ? 10000 : (i == 4 ? 200000 : 0); }, {1, 2, 32, 3, 4}, 4,
          "cached pursuit ignored distance or stopped at a saturated winner");
    pool[0] = candidate(32, range, 7);
    pool[1] = candidate(31, range + 128, 0);
    pool[2] = candidate(30, range, 8);
    check(0, [](int i) { return i == 31 ? 1 : 250000; }, {31, 32}, 32,
          "mixed tile scored a dominated shot or an out-of-range target");

    for (int i = 1; i <= int(pool.size()); ++i) pool[i - 1] = candidate(i, range - i, 6);
    pool.back() = candidate(32, range - 31, 6);
    check(0, [](int i) { return i == 25 ? 50000 : (i == 24 ? 250000 : 1); },
          {31, 32, 30, 29, 28, 27, 26, 25}, 25, "cached shots did not stop at eight in distance and index order");
    check(1003657, [](int i) { return i == 24 ? 50000 : 1; },
          {31, 32, 30, 29, 28, 27, 26, 25, 24}, 24, "cached shots stopped without improving the previous score");
    for (int i = 1; i <= int(pool.size()); ++i) pool[i - 1] = candidate(i, range - i, 7);
    check(0, [](int i) { return i == 24 ? 250000 : 1; },
          {32, 31, 30, 29, 28, 27, 26, 25, 24}, 24, "a saturated shot triggered the eight-target cap");
    int calls = 0;
    auto abort = [&](const HuntCandidate &) { ++calls; return false; };
    Require(VisitTileCacheSmart({}, 0, 0, abort) && !VisitTileCacheSmart(pool, 0, 0, abort) && calls == 1,
            "smart tile read an empty span or ignored invalidation");
}

void HuntLockConcentrationTest() {
    constexpr int attackers = 48, range = 4 * 256;
    GroundTileCache::TopCollector top;
    for (int i = 0; i < int(GroundTileCache::TopK); ++i) top.Add(0x1000u + 16u * i, 200000 - 1000 * i, i);
    std::array<int, GroundTileCache::TopK> distances;
    distances.fill(8 * 256);
    auto distribute = [&](bool smart) {
        TargetLockTable locks;
        std::array<int, GroundTileCache::TopK> assigned{};
        int const candidates = smart ? top.count : 4;
        for (int i = 0; i < attackers; ++i) {
            BestTarget<int> best{-1, 0};
            for (int j = 0; j < candidates; ++j) {
                best.Consider(j, [&](int k, int &val) {
                    val = top.scores[k];
                    if (smart) val = AdjustThreatScoreForCrowding(val, distances[k], range,
                                                                 locks.Count(0, top.targets[k]), false);
                    return true;
                });
            }
            Require(best.object >= 0, "pursuer lost all viable targets");
            ++assigned[best.object];
            if (smart) locks.Inc(0, top.targets[best.object]);
        }
        return assigned;
    };
    int const baseline = std::ranges::max(distribute(false)), balanced = std::ranges::max(distribute(true));
    Require(baseline == attackers && balanced == 5, "Smart Hunt did not disperse equal-distance pursuers");
    std::printf("Synthetic tile peak locks: v2.1.0 top-4 %d/%d, Smart Hunt top-%zu %d/%d\n",
                baseline, attackers, GroundTileCache::TopK, balanced, attackers);

    // Only the weakest target is within firing range of all 48 attackers.
    top.scores.back() = 1;
    distances.back() = range;
    int const ready = distribute(true).back();
    std::printf("Synthetic Hunt selections: firing-ready %d/%d, ignored-in-range %d/%d\n",
                ready, attackers, attackers - ready, attackers);
    Require(ready == attackers, "a pursuer ignored the only target in firing range");
}

void AIUnstuckTrackerTest() {
    using Action = TeamUnstuckAction;
    for (int mission : {3, 4, 16, 22, 47, 48, 0x35, 0x36, 0x3A})
        Require(IsAIUnstuckMoveMission(mission) && !IsAIUnstuckAttackMission(mission),
                "AI unstuck misclassified a move mission");
    for (int mission : {0, 1, 46, 0x3B})
        Require(IsAIUnstuckAttackMission(mission) && !IsAIUnstuckMoveMission(mission),
                "AI unstuck misclassified an attack mission");
    for (int mission : {-1, 2, 5, 6, 7, 8, 9, 14})
        Require(!IsAIUnstuckMoveMission(mission) && !IsAIUnstuckAttackMission(mission),
                "AI unstuck accepted an unrelated mission");

    Require(ShouldKeepHuntOnArrival(15, -1), "Hunt must continue on arrival without a queued order");
    Require(!ShouldKeepHuntOnArrival(15, 5), "Hunt must respect a queued player Guard or Stop order");
    Require(!ShouldKeepHuntOnArrival(2, -1), "Move must retain retail arrival behavior");
    Require(!ShouldKeepHuntOnArrival(5, -1), "Guard must retain retail arrival behavior");
    Require(!ShouldKeepHuntOnArrival(7, -1), "Enter must allow docking at a repair bay");

    Require(ShouldKeepHuntOnTechnoGuard(15, -1, -1, false), "TechnoClass::Guard must preserve active Hunt");
    Require(ShouldKeepHuntOnTechnoGuard(1, 15, -1, false), "TechnoClass::Guard must preserve Hunt suspended by Attack");
    Require(!ShouldKeepHuntOnTechnoGuard(15, -1, 5, false), "queued Guard must take precedence over active Hunt");
    Require(!ShouldKeepHuntOnTechnoGuard(1, 15, 5, false), "queued Guard must take precedence over suspended Hunt");
    Require(!ShouldKeepHuntOnTechnoGuard(15, -1, -1, true), "blocked units must not keep active Hunt");
    Require(!ShouldKeepHuntOnTechnoGuard(1, 15, -1, true), "blocked units must not resume suspended Hunt");
    Require(!ShouldKeepHuntOnTechnoGuard(5, -1, -1, false), "Guard must retain retail behavior");
    Require(!ShouldKeepHuntOnTechnoGuard(2, -1, -1, false), "Move must retain retail behavior");
    Require(!ShouldKeepHuntOnTechnoGuard(1, -1, -1, false), "Attack without a suspended mission must not start Hunt");
    Require(!ShouldKeepHuntOnTechnoGuard(1, 2, -1, false), "Attack with a suspended Move must not start Hunt");

    Require(EvaluateUnitEnterIdle(15, -1, -1, true) == UnitIdleAction::KeepHunt,
            "player Hunt must continue on idle without a queued order");
    Require(EvaluateUnitEnterIdle(15, -1, -1, false) == UnitIdleAction::KeepHunt,
            "AI Hunt must continue on idle without a queued order");
    Require(EvaluateUnitEnterIdle(15, -1, 5, true) == UnitIdleAction::Default,
            "a queued player Guard order must take precedence over Hunt");
    Require(EvaluateUnitEnterIdle(1, 15, -1, true) == UnitIdleAction::RestoreSuspended,
            "player units must resume preset Hunt after losing their Attack target");
    Require(EvaluateUnitEnterIdle(1, 2, -1, true) == UnitIdleAction::Default,
            "a suspended player Move must retain retail idle behavior");
    Require(EvaluateUnitEnterIdle(1, 5, -1, true) == UnitIdleAction::Default,
            "a suspended player Guard must retain retail idle behavior");
    Require(EvaluateUnitEnterIdle(1, 2, -1, false) == UnitIdleAction::RestoreSuspended,
            "AI units must resume suspended Move after losing their Attack target");
    Require(EvaluateUnitEnterIdle(2, -1, -1, true) == UnitIdleAction::Default,
            "player Move must retain retail idle behavior");
    Require(EvaluateUnitEnterIdle(5, -1, -1, true) == UnitIdleAction::Default,
            "player Guard must retain retail idle behavior");

    Require(ShouldPreserveSuspendedRetaliation(1, 1, 15, -1),
            "repeated retaliation must preserve suspended Hunt");
    Require(ShouldPreserveSuspendedRetaliation(1, 1, 2, -1),
            "repeated retaliation must preserve suspended Move");
    Require(ShouldPreserveSuspendedRetaliation(1, 1, -1, -1),
            "repeated retaliation must prevent Attack from suspending itself");
    Require(!ShouldPreserveSuspendedRetaliation(1, 15, -1, -1),
            "first retaliation from Hunt must save Hunt normally");
    Require(!ShouldPreserveSuspendedRetaliation(1, 1, 1, -1),
            "retaliation must not preserve a suspended Attack");
    Require(!ShouldPreserveSuspendedRetaliation(1, 1, 15, 2),
            "retaliation must respect a queued Move");
    Require(!ShouldPreserveSuspendedRetaliation(2, 1, 15, -1),
            "a Move override must not preserve suspended Hunt");
    Require(ShouldPreserveSuspendedRetaliation(1, 1, 15, -1, true),
            "repeated retaliation must preserve preset Hunt for a human house");
    Require(!ShouldPreserveSuspendedRetaliation(1, 1, 2, -1, true),
            "a suspended player Move must retain retail retaliation behavior");
    Require(!ShouldPreserveSuspendedRetaliation(1, 1, 5, -1, true),
            "a suspended player Guard must retain retail retaliation behavior");
    Require(!ShouldPreserveSuspendedRetaliation(1, 1, -1, -1, true),
            "player retaliation without a suspended mission must retain retail behavior");

    auto check_stall = [](TeamSnapshot team, int frames, Action expected, const char *message) {
        AIUnstuckTracker tracker;
        int const end = team.frame + frames;
        for (; team.frame < end; ++team.frame)
            Require(tracker.Evaluate(team) == Action::None, message);
        Require(tracker.Evaluate(team) == expected, message);
        if (expected == Action::ForceActive) {
            for (++team.frame; team.frame <= end + 240; ++team.frame)
                Require(tracker.Evaluate(team) == Action::None, "ForceActive repeated during cooldown");
        }
    };

    TeamSnapshot unfilled{.team = 0x1000, .uid = 1, .frame = 90, .creation_frame = 90,
                          .playing_members = 2, .is_autocreate_or_skirmish = true};
    auto tagged = unfilled;
    tagged.has_tag = true;
    check_stall(tagged, 1000, Action::None, "forced a trigger-tagged team active");
    auto campaign = unfilled;
    campaign.is_autocreate_or_skirmish = false;
    check_stall(campaign, 1000, Action::None, "forced a non-autocreated campaign team active");

    // Both the team's age and its time without progress must reach their thresholds.
    check_stall(unfilled, 450, Action::ForceActive, "unfilled team ignored the 450-frame creation delay");
    unfilled.frame = unfilled.creation_frame + 300;
    check_stall(unfilled, 300, Action::ForceActive, "unfilled team ignored the 300-frame stall delay");

    TeamSnapshot guard{.team = 0x2000, .uid = 2, .mission = 5, .playing_members = 3,
                       .has_straggler = true, .is_moving = true};
    guard.is_move_mission = IsAIUnstuckMoveMission(guard.mission);
    check_stall(guard, 1000, Action::None, "guard mission dropped a straggler");
    auto reforming = guard;
    reforming.has_straggler = false;
    reforming.is_reforming = true;
    check_stall(reforming, 180, Action::DropStragglerAndResume, "reforming team missed the 180-frame threshold");
    auto lagging = guard;
    lagging.has_straggler = false;
    lagging.is_lagging = true;
    check_stall(lagging, 180, Action::DropStragglerAndResume, "lagging team missed the 180-frame threshold");

    auto move = guard;
    move.mission = 3;
    move.is_move_mission = IsAIUnstuckMoveMission(move.mission);
    check_stall(move, 180, Action::DropStragglerAndResume, "move straggler missed the 180-frame threshold");
    auto together = move;
    together.has_straggler = false;
    check_stall(together, 240, Action::UnjamChokepoint, "move team without a straggler missed the 240-frame unjam");
    together.is_moving = false;
    check_stall(together, 1000, Action::None, "inactive move team tried to unjam a chokepoint");

    for (auto axis : {&TeamSnapshot::cx, &TeamSnapshot::cy}) {
        AIUnstuckTracker tracker;
        auto advancing = move;
        for (advancing.frame = 0; advancing.frame <= 1200; advancing.frame += 15) {
            if (advancing.frame && advancing.frame % 165 == 0) advancing.*axis += 257;
            Require(tracker.Evaluate(advancing) == Action::None, "centroid progress failed to reset the stall timer");
        }
    }

    TeamSnapshot attack{.team = 0x3000, .uid = 3, .mission = 0, .target = 0x4000,
                        .playing_members = 3, .is_moving = true};
    attack.is_attack_mission = IsAIUnstuckAttackMission(attack.mission);
    check_stall(attack, 1000, Action::None, "attack team cleared a same-landmass target with a member in range");
    attack.all_ground_unreachable = true;
    check_stall(attack, 1000, Action::None, "attack team cleared an unreachable target with a member in range");
    attack.zero_in_range = true;
    check_stall(attack, 180, Action::ClearUnreachableTarget, "unreachable attack missed the 180-frame threshold");
    auto same_landmass = attack;
    same_landmass.all_ground_unreachable = false;
    check_stall(same_landmass, 240, Action::ClearUnreachableTarget, "same-landmass attack missed the 240-frame threshold");

    AIUnstuckTracker tracker;
    auto evaluate_attack = [&](int frame) {
        attack.frame = frame;
        return tracker.Evaluate(attack);
    };
    Require(evaluate_attack(900) == Action::None && evaluate_attack(1080) == Action::ClearUnreachableTarget,
            "attack team failed to clear its target before rollback");
    Require(evaluate_attack(30) == Action::None && evaluate_attack(195) == Action::None
            && evaluate_attack(210) == Action::ClearUnreachableTarget,
            "frame rollback retained the previous stall timer or cooldown");
    Require(evaluate_attack(435) == Action::None && evaluate_attack(450) == Action::ClearUnreachableTarget,
            "attack team failed to resume at the end of the 240-frame cooldown");

    using FootAction = FootUnstuckAction;
    auto feet = std::make_unique<FootUnstuckTracker>();
    auto check_foot_until = [&](FootSnapshot unit, int end, FootAction expected, const char *message) {
        for (; unit.frame < end; ++unit.frame)
            Require(feet->Evaluate(unit) == FootAction::None, message);
        Require(feet->Evaluate(unit) == expected, message);
    };

    FootSnapshot bridge_guard{.unit = 0x5000, .uid = 5, .mission = 5, .has_team = false, .is_skirmish = false};
    check_foot_until(bridge_guard, 1000, FootAction::None, "untouched campaign bridge guard left its post");

    FootSnapshot moved{.unit = 0x6000, .uid = 6, .mission = 5};
    Require(feet->Evaluate(moved) == FootAction::None, "campaign guard woke on first sight");
    moved.frame = 30;
    moved.x += 512;
    check_foot_until(moved, moved.frame + 300, FootAction::WakeToHunt,
                     "campaign guard missed the 300-frame idle threshold after moving 512 leptons");

    FootSnapshot former_member{.unit = 0x7000, .uid = 7, .mission = 5, .has_team = true};
    Require(feet->Evaluate(former_member) == FootAction::None, "campaign guard woke while on a team");
    former_member.frame = 30;
    former_member.has_team = false;
    former_member.x += 256;
    check_foot_until(former_member, former_member.frame + 300, FootAction::WakeToHunt,
                     "former campaign team member missed the 300-frame idle threshold");

    FootSnapshot skirmish{.unit = 0x8000, .uid = 8, .mission = 5, .has_team = false, .is_skirmish = true};
    check_foot_until(skirmish, 300, FootAction::WakeToHunt, "skirmish guard missed the 300-frame idle threshold");

    FootSnapshot attacker{.unit = 0x9000, .uid = 9, .mission = 1, .has_target = true, .in_weapon_range = false};
    check_foot_until(attacker, 180, FootAction::ScatterOnly, "stalled attacker missed the 180-frame scatter");
    attacker.frame = 181;
    check_foot_until(attacker, 420, FootAction::ResetTargetAndScatter,
                     "stalled attacker failed to reset its target at the end of the 240-frame cooldown");

    FootSnapshot firing{.unit = 0xA000, .uid = 10, .mission = 1, .has_target = true, .in_weapon_range = true};
    check_foot_until(firing, 1000, FootAction::None, "attacker in weapon range was interrupted");

    FootSnapshot hunting{.unit = 0xB000, .uid = 11, .mission = 15};
    check_foot_until(hunting, 180, FootAction::ScatterOnly, "stalled Hunt missed the 180-frame scatter");
    FootSnapshot patrolling{.unit = 0xC000, .uid = 12, .mission = 25};
    check_foot_until(patrolling, 180, FootAction::ScatterOnly, "stalled Patrol missed the 180-frame scatter");
    FootSnapshot stopped{.unit = 0xD000, .uid = 13, .mission = 13};
    check_foot_until(stopped, 1000, FootAction::None, "Stop triggered an unstuck action");

    Require(feet->BeginSweep(1000) && !feet->BeginSweep(1000) && !feet->BeginSweep(1029) && feet->BeginSweep(1030),
            "foot sweep ignored the 30-frame interval");
    Require(feet->BeginSweep(0), "foot sweep rejected a frame rollback");
    attacker.frame = 0;
    Require(feet->Evaluate(attacker) == FootAction::None, "attacker acted on the rollback frame");
    Require(!feet->BeginSweep(29) && feet->BeginSweep(30), "foot sweep throttle failed to restart after rollback");
    attacker.frame = 30;
    check_foot_until(attacker, 180, FootAction::ScatterOnly, "rollback retained the attacker's stall or cooldown");
}

void ThreatRegionBounds() {
    constexpr int region_count = 16900, guard = 132, sentinel = 0x55AA55AA;
    std::vector<int> buf(region_count + 2 * guard, sentinel);
    int *const regions = buf.data() + guard;
    auto check_guards = [&] {
        auto intact = [](int value) { return value == sentinel; };
        Require(std::all_of(buf.data(), regions, intact),
                "threat adjustment overwrote HouseClass::AIGeneral or an earlier guard word");
        Require(std::all_of(regions + region_count, buf.data() + buf.size(), intact),
                "threat adjustment overwrote a trailing guard word");
    };

    std::fill_n(regions, region_count, 0);
    SafeAdjustThreatRegions(regions, region_count, 0, 20, false);
    check_guards();
    Require(regions[0] == 20 && regions[1] == 10 && regions[130] == 10
            && regions[131] == 5 && regions[129] == 5, "first region threat weights differ");

    std::fill_n(regions, region_count, 0);
    SafeAdjustThreatRegions(regions, region_count, 16899, 20, false);
    check_guards();
    Require(regions[16899] == 20 && regions[16898] == 10 && regions[16769] == 10
            && regions[16768] == 5 && regions[16770] == 5, "last region threat weights differ");

    std::fill_n(regions, region_count, 0);
    SafeAdjustThreatRegions(regions, region_count, 500, 40, false);
    check_guards();
    std::vector<int> expected(region_count, 0);
    expected[500] = 40;
    expected[370] = expected[499] = expected[501] = expected[630] = 20;
    expected[369] = expected[371] = expected[629] = expected[631] = 10;
    Require(std::equal(expected.begin(), expected.end(), regions), "interior threat stencil differs");
    SafeAdjustThreatRegions(regions, region_count, 500, 100, true);
    check_guards();
    Require(std::all_of(regions, regions + region_count, [](int value) { return value == 0; }),
            "threat subtraction did not clamp the stencil to zero");
}

void RegularPathHeapAndScratchTest() {
    std::vector<std::uint32_t> tab(1u << 14);
    for (std::uint32_t i = 0; i < tab.size(); ++i) tab[i] = i;
    RetailFastSqrtLut lut;
    auto check_sqrt = [&](int d2, std::uint32_t expected) {
        auto const direct = RetailFastSqrtFromTable(static_cast<std::uint32_t>(d2), tab.data());
        Require(std::bit_cast<std::uint32_t>(direct) == expected, "retail square root bits differ");
        Require(std::bit_cast<std::uint32_t>(lut.Lookup(d2, tab.data())) == expected,
                "regular path square root lookup bits differ");
    };
    check_sqrt(0, 0x00000000u);
    check_sqrt(1, 0x3F800000u);
    check_sqrt(2, 0x3F802000u);
    check_sqrt(4, 0x40000000u);
    check_sqrt(5, 0x40000800u);
    check_sqrt(4095, 0x42003FFCu);
    check_sqrt(5000, 0x42800710u);
    tab[0x3FFC] = 0;
    tab[0] = 1;
    Require(std::bit_cast<std::uint32_t>(lut.Lookup(4095, tab.data())) == 0x42003FFCu,
            "regular path lost the last cached square root");
    check_sqrt(4096, 0x42800001u);

    RegularMinHeap heap;
    constexpr std::array scores{4.5f, 1.0f, 3.0f, 1.0f, 7.25f, 2.5f, 3.0f};
    for (std::uint32_t i = 0; i < scores.size(); ++i) heap.Push(scores[i], i);
    auto sorted = scores;
    std::sort(sorted.begin(), sorted.end());
    std::array<bool, scores.size()> seen{};
    for (float expected : sorted) {
        int const idx = heap.Pop();
        Require(idx >= 0 && static_cast<std::size_t>(idx) < scores.size() && !seen[idx],
                "regular heap returned an invalid or duplicate node");
        Require(scores[idx] == expected, "regular heap returned nodes out of score order");
        seen[idx] = true;
    }
    Require(heap.Empty() && heap.Pop() == -1, "regular heap retained nodes after draining");

    constexpr std::array signed_scores{+0.0f, 12.5f, -1.25f, -0.0f, -9.0f, 0.125f};
    for (std::uint32_t i = 0; i < signed_scores.size(); ++i) heap.Push(signed_scores[i], i);
    for (int idx : {4, 2, 3, 0, 5, 1})
        Require(heap.Pop() == idx, "regular heap lost negative or signed-zero key order");
    heap.Push(+0.0f, 0);
    Require(heap.ReplaceOrPop(1, -0.0f) == 1 && heap.Pop() == 0, "negative zero displaced positive zero");
    heap.Push(-0.0f, 1);
    Require(heap.ReplaceOrPop(0, +0.0f) == 1 && heap.Pop() == 0, "positive zero preceded negative zero");

    heap.Push(3.0f, 17);
    heap.Push(5.0f, 8);
    Require(heap.ReplaceOrPop(9, 2.0f) == 9 && heap.Size() == 2,
            "cheaper candidate displaced the regular heap root");
    Require(heap.ReplaceOrPop(13, 7.0f) == 17 && heap.Size() == 2,
            "more expensive candidate failed to replace the regular heap root");
    Require(heap.Pop() == 8 && heap.Pop() == 13 && heap.Empty(), "regular heap lost replacement order");
    Require(heap.ReplaceOrPop(11, 2.0f) == 11 && heap.Empty() && heap.ReplaceOrPop(-1, 0.0f) == -1,
            "empty regular heap mishandled a candidate or missing node");

    heap.Push(0.0f, 0);
    heap.Push(3.0f, 1);
    for (unsigned i = 2; i <= 4; ++i) heap.Push(1.0f, i);
    heap.Push(4.0f, 5);
    // Node 3 overtakes node 1 and becomes the left child, tied with node 2 on the right.
    Require(heap.Pop() == 0 && heap.ReplaceOrPop(6, 1.0f) == 3 && heap.Pop() == 6
            && heap.Pop() == 4 && heap.Pop() == 2 && heap.Pop() == 1 && heap.Pop() == 5 && heap.Empty(),
            "binary heap did not keep the left minimum child or replaced an equal score");
    heap.Clear();
    using ScoredNode = std::pair<float, int>;
    std::priority_queue<ScoredNode, std::vector<ScoredNode>, std::greater<>> reference;
    auto score = [](int i) { return float((733 * i + 91) % 2000) * 0.125f; };
    for (int i = 0; i < 1000; ++i) {
        heap.Push(score(i), static_cast<std::uint32_t>(i));
        reference.emplace(score(i), i);
    }
    auto check_min = [&](int idx) {
        Require(idx == reference.top().second, "regular heap minimum differs from priority_queue");
        reference.pop();
        Require(heap.Size() == static_cast<int>(reference.size()) && heap.Empty() == reference.empty(),
                "regular heap size differs from priority_queue");
    };
    for (int i = 1000; i < 2000; ++i) {
        reference.emplace(score(i), i);
        check_min(heap.ReplaceOrPop(i, score(i)));
    }
    for (int i = 0; i < 1000; ++i) check_min(i % 2 ? heap.Pop() : heap.ReplaceOrPop(-1, 0.0f));
    Require(heap.Pop() == -1, "regular heap retained a node after stress drain");
    for (int i = RegularMinHeap::MaxNodes; i > 0; --i) heap.Push(float(i), static_cast<unsigned>(i));
    heap.Push(0.0f, 0);
    Require(heap.Size() == RegularMinHeap::MaxNodes, "regular heap capacity changed");
    for (int i = 1; i <= RegularMinHeap::MaxNodes; ++i) Require(heap.Pop() == i, "full binary heap lost a node");

    RegularPathScratch scratch;
    constexpr int grid_cells = 128;
    Require(scratch.Reset(grid_cells), "regular path scratch initialization failed");
    scratch.MarkFlatBlocked(42, 7);
    Require(scratch.IsFlatBlocked(42, 7) && !scratch.IsFlatBlocked(42, 8) && !scratch.IsFlatBlocked(43, 7),
            "flat block did not match the exact cell and height");
    scratch.Heap().Push(1.0f, 0);
    Require(scratch.Reset(grid_cells) && !scratch.IsFlatBlocked(42, 7) && scratch.Heap().Empty(),
            "regular path reset retained a blocked cell or heap entry");
    static_assert(RegularMinHeap::MaxNodes == 65536);
    for (int i = 0; i < RegularMinHeap::MaxNodes; ++i)
        Require(scratch.AllocNode() == i, "regular path scratch lost a node before capacity");
    Require(scratch.AllocNode() == -1 && scratch.AllocNode() == -1, "regular path scratch exceeded capacity");
    Require(scratch.Reset(grid_cells) && scratch.AllocNode() == 0, "regular path scratch did not recover after overflow");
}

void FlowFieldCacheTest() {
    static_assert(sizeof(FlowFieldCache) == sizeof(void *));
    static_assert(FlowFieldCache::Window == 192 && FlowFieldCache::Half == 96 && FlowFieldCache::Cells == 36864);
    static_assert(FlowFieldCache::NumSlots == 128 && FlowFieldCache::Buckets == 32);
    static_assert(FlowFieldCache::MaxDist == 720 && FlowFieldCache::MaxMoves == 48);
    static_assert(FlowFieldCache::TriggerHits == 2 && FlowFieldCache::HitWindow == 24 && FlowFieldCache::TtlFrames == 40);
    static_assert(FlowFieldKey{}.coarse_shift == 2 && FlowFieldKey{}.mode == 0);
    static_assert(FlowFieldKey{} != FlowFieldKey{.mode = 1});
    static_assert(FlowFieldKey{} != FlowFieldKey{.mode = 2});
    static_assert(FlowFieldKey{} != FlowFieldKey{.coarse_shift = 3});
    FlowFieldCache cache;
    FlowFieldKey key{16, 16, 2, 0x1234u, 3u, 2};
    std::array<int, FlowFieldCache::MaxMoves + 1> moves;
    int steps, cost;
    std::uint64_t epoch = 7;
    std::vector<int> calls(FlowFieldCache::Cells);
    constexpr int origin = 64 + 2 - FlowFieldCache::Half;
    constexpr int end = origin + FlowFieldCache::Window;
    int blocked_x = origin - 1, blocked_y = origin - 1;
    auto index = [](int x, int y) {
        Require(x >= origin && x < end && y >= origin && y < end, "flow field left its window");
        return (y - origin) * FlowFieldCache::Window + x - origin;
    };
    auto terrain = [](int x, int y) {
        if (x == 52 && y >= 59 && y <= 69) return y == 64 ? 6 : 0;
        return 1;
    };
    auto request = [&](int frame, int x = 40, int limit = FlowFieldCache::MaxMoves, int goal = 64) {
        moves.fill(-2);
        return cache.TryBuildOrTrace(key, epoch, frame, x, 64, goal, goal, [&](int cx, int cy) {
            ++calls[index(cx, cy)];
            return cx == blocked_x && cy == blocked_y ? 0 : terrain(cx, cy);
        }, moves.data(), limit, steps, cost);
    };
    auto cold_hits = [&](int frame) {
        for (int hit = 1; hit < FlowFieldCache::TriggerHits; ++hit) {
            if (request(frame, 42, FlowFieldCache::MaxMoves, 67) || steps || cost || moves[0] != -2) return false;
        }
        return true;
    };
    int probes = 0;
    auto existing = [&](int frame) {
        moves.fill(-2);
        return cache.TryTraceExisting(key, epoch, frame, 40, 64, 64, 64, [&](int cx, int cy) {
            ++probes;
            return terrain(cx, cy);
        }, moves.data(), 24, steps, cost);
    };
    auto miss = [&](int frame) {
        int const before = probes;
        return !existing(frame) && !steps && !cost && moves[0] == -2 && probes == before;
    };
    Require(miss(9) && cold_hits(10) && miss(11) && std::ranges::all_of(calls, [](int n) { return n == 0; }),
            "an isolated request or trace-only miss triggered a flow field build");
    constexpr int built = 12;
    Require(request(built) && steps == 24 && cost == 24 && moves[steps] == -2,
            "triggering block hit missed the shortest open flank");
    Require(terrain(52, 63) == 0 && calls[index(52, 63)] == 1, "flow did not evaluate a blocked neighbor exactly once");
    int x = 40, y = 64;
    std::vector<bool> seen(FlowFieldCache::Cells);
    seen[index(x, y)] = true;
    std::array<std::pair<int, int>, 2> first{};
    for (int i = 0; i < steps; ++i) {
        int const dir = moves[i];
        Require(static_cast<unsigned>(dir) < 8u, "invalid flow direction");
        x += AdjacentCellDx[dir];
        y += AdjacentCellDy[dir];
        int const slot = index(x, y);
        Require(!seen[slot] && terrain(x, y) == 1, "flow looped or crossed a barrier or allied bottleneck");
        seen[slot] = true;
        if (i < 2) {
            first[i] = {x, y};
            Require(calls[slot] == 2, "flow did not recheck the first two live steps");
            --calls[slot];
        }
    }
    Require(x / 4 == 16 && y / 4 == 16 && std::ranges::all_of(calls, [](int n) { return n <= 1; }),
            "flow missed its goal block or evaluated a cell twice during expansion");
    auto const built_moves = moves;
    Require(existing(built) && steps == 24 && cost == 24 && moves == built_moves && probes == 2,
            "trace-only hit rebuilt the field or changed the full 24-step path");
    int const downhill = moves[0];
    blocked_x = first[0].first;
    blocked_y = first[0].second;
    Require(request(13) && steps == 24 && cost == 24 && moves[0] != downhill && moves[steps] == -2,
            "a blocked first step missed the open flank");
    blocked_x = first[1].first;
    blocked_y = first[1].second;
    Require(!request(13) && !steps && !cost && moves[0] == -2, "a blocked second step did not fall back cleanly");
    blocked_x = blocked_y = origin - 1;
    Require(!request(14, origin - 1) && !request(14, end) && !request(14, 64) && !request(14, 40, 0),
            "flow accepted an outside start, zero-distance seed or empty output");
    Require(request(14, 61) && steps == 3 && cost == 3 && moves[steps] == -2, "three-cell approach failed");
    Require(request(14, 4, 100) && steps == FlowFieldCache::MaxMoves && cost == 60 && moves.back() == -2,
            "flow lost the full cost or exceeded its trace limit");
    constexpr int last = built + FlowFieldCache::TtlFrames;
    Require(existing(last) && moves == built_moves && request(last, 40, 3, 67) && steps == 3 && moves[3] == -2
            && miss(last + 1) && cold_hits(last + 1), "flow ignored its construction TTL or exceeded a caller limit");
    blocked_x = 60;
    blocked_y = 64;
    Require(request(last + 2), "expired field did not retrigger");
    Require(!request(last + 2, 60) && !steps && !cost && moves[0] == -2,
            "rebuilt flow followed a stale direction from a blocked start");
    blocked_x = blocked_y = origin - 1;
    ++epoch;
    Require(miss(last + 3) && cold_hits(last + 3) && request(last + 4), "flow survived a topology change");
    ++key.allies;
    constexpr int restart = last + 5 + FlowFieldCache::HitWindow + 1;
    Require(miss(last + 5) && cold_hits(last + 5) && cold_hits(restart) && request(restart + FlowFieldCache::HitWindow),
            "flow mixed alliances or miscounted the trigger window");
    Require(miss(1) && !request(1), "flow survived a frame rollback");

    FlowFieldCache lane;
    FlowFieldKey const lane_key{12, 8, 2, 0x1234u, 3u, 3};
    constexpr int start = 96 - FlowFieldCache::MaxDist / 10;
    auto approach = [&](int from, int guard_x = -1) {
        moves.fill(-2);
        return lane.TryBuildOrTrace(lane_key, epoch, 5, from, 64, 96, 64, [guard_x](int cx, int cy) {
            if (cy != 64 || cx >= 96 || cx == guard_x) return 0;
            return cx >= start ? 10 : 1;
        }, moves.data(), FlowFieldCache::MaxMoves, steps, cost, [guard_x](int cx, int) { return cx != guard_x; });
    };
    for (int hit = 1; hit < FlowFieldCache::TriggerHits; ++hit)
        Require(!approach(start), "weighted flow built before the trigger");
    Require(approach(73) && steps == 23 && moves[steps] == -2 && cost == 23 * 10
            && std::all_of(moves.begin(), moves.begin() + steps, [](int dir) { return dir == 2; }),
            "flow failed to trace 23 stationary ranks at cost 230");
    Require(approach(start) && steps == FlowFieldCache::MaxMoves && cost == FlowFieldCache::MaxDist && moves[steps] == -2
            && !approach(start - 1) && !steps && !cost && moves[0] == -2, "flow missed the 720/721 cost boundary");
    Require(!approach(95), "flow ignored a blocked immediate goal");
    for (int target : {73, 74, 88, 96})
        Require(!approach(72, target) && !steps && !cost && moves[0] == -2,
                "shared flow crossed a Guard Area target or published a partial path");
    Require(approach(72, 97) && steps == 24 && cost == 240, "unrelated Guard Area target disabled shared flow");

    FlowFieldCache front;
    for (int hit = 1; hit <= FlowFieldCache::TriggerHits + 1; ++hit) {
        for (int i = 0; i < FlowFieldCache::NumSlots; ++i) {
            auto sector = key;
            sector.goal_bx = static_cast<std::int16_t>(16 + i);
            int const goal = sector.goal_bx * 4, weight = i % 2 ? 15 : 1;
            int evaluations = 0;
            bool const ok = front.TryBuildOrTrace(sector, epoch, hit, goal - 4, 64, goal, 64, [&](int, int cy) {
                ++evaluations;
                return cy == 64 ? weight : 0;
            }, moves.data(), FlowFieldCache::MaxMoves, steps, cost);
            if (hit < FlowFieldCache::TriggerHits) Require(!ok && !evaluations, "cold sector evaluated terrain");
            else Require(ok && steps == 4 && cost == 4 * weight, "front lost a sector or reused another field's costs");
            if (hit > FlowFieldCache::TriggerHits) Require(evaluations == 2, "active sector was rebuilt");
        }
    }
}

void InfantryFlowFieldTest() {
    FlowFieldCache cache;
    FlowFieldKey const vehicle{12, 12, 2, 0x1234u, 3u, 3};
    auto infantry = vehicle;
    infantry.mode = 2;
    std::array<int, FlowFieldCache::MaxMoves + 1> moves;
    int steps, cost;
    auto trace = [&](const FlowFieldKey &key, int weight, int hits) {
        moves.fill(-2);
        return cache.TryBuildOrTrace(key, 1, 16, 11, 100, 96, 100, [weight](int x, int y) {
            return y == 100 && x <= 96 ? weight : 0;
        }, moves.data(), FlowFieldCache::MaxMoves, steps, cost, {}, hits);
    };
    Require(trace(vehicle, 1, 1) && cost == 85 && steps == 48 && moves.back() == -2,
            "first-hit build missed an 85-cell approach");
    Require(!trace(infantry, 2, 2) && !steps && !cost && moves.front() == -2,
            "infantry inherited the vehicle field");
    Require(trace(infantry, 2, 2) && cost == 170 && steps == 48 && moves.back() == -2
            && std::all_of(moves.begin(), moves.begin() + steps, [](int d) { return d == 2; }),
            "infantry failed to trace a long subcell lane");
    Require(trace(vehicle, 1, 2) && cost == 85, "infantry replaced the vehicle field");
    auto blocked = [](int, int) { return 10; };
    Require(FlowFieldCache::OpenOrBoxedIn(11, 100, 2, blocked), "boxed-in flow rejected an allied step");
    for (int d = 0; d < 8; ++d) {
        auto one_open = [d](int x, int y) {
            return x == 11 + AdjacentCellDx[d] && y == 100 + AdjacentCellDy[d] ? 1 : 2;
        };
        Require(FlowFieldCache::OpenOrBoxedIn(11, 100, 2, one_open) == (d == 2),
                "avoidance missed an open neighbor or rejected the empty first step");
    }
}

void FlowFieldSurroundedTargetTest() {
    FlowFieldCache cache;
    FlowFieldKey key{12, 12, 2, 0x1234u, 3u, 3};
    // A diagonal approach reaches the exact target at the nearest corner of the 4x4 goal core.
    constexpr int goal = 98, ranks = 42, open = 4, start = goal - ranks - open;
    std::array<int, FlowFieldCache::MaxMoves + 1> moves;
    int steps, cost;
    auto terrain = [&](int x, int y) {
        if (std::max(std::abs(x - goal), std::abs(y - goal)) > ranks) return 1;
        return (key.mode & 1u) ? 16 : 0;
    };
    auto trace = [&] {
        moves.fill(-2);
        return cache.TryBuildOrTrace(key, 1, 16, start, start, goal, goal, terrain,
                                     moves.data(), FlowFieldCache::MaxMoves, steps, cost);
    };
    auto check_path = [&](int length, int expected_cost) {
        Require(steps == length && cost == expected_cost && moves[steps] == -2
                && std::all_of(moves.begin(), moves.begin() + steps, [](int d) { return d == 3; }),
                "flow missed the surrounded target or lost the enemy ranks' cost");
    };
    for (int mode : {1, 0, 3, 2}) {
        key.mode = static_cast<std::uint8_t>(mode);
        Require(!trace() && !steps && !cost && moves.front() == -2, "flow inherited another mode's field");
        if (!(mode & 1)) {
            Require(!trace() && !steps && !cost && moves.front() == -2, "unarmed flow crossed enemy ranks");
            continue;
        }
        Require(trace(), "armed flow failed to expand beyond the surrounding enemies");
        check_path(goal - start, ranks * 16 + open);
        moves.fill(-2);
        constexpr int inside = goal - ranks / 2;
        Require(cache.TryTraceExisting(key, 1, 16, inside, inside, goal, goal, terrain,
                                       moves.data(), FlowFieldCache::MaxMoves, steps, cost),
                "cached armed flow failed to trace from inside the formation");
        check_path(goal - inside, (goal - inside) * 16);
    }
}

void FlowFieldOpenStepTest() {
    FlowFieldCache cache;
    FlowFieldKey const key{8, 8, 2, 0x1234u, 3u, 3};
    std::array<int, FlowFieldCache::MaxMoves + 1> moves;
    int steps, cost, frame = 0, tail_calls = 0, guard_x = -1;
    std::uint64_t epoch = 1;
    int east = 1, northeast = 8, southeast = 9, south = 1, west = 0, second = 1;
    auto terrain = [&](int x, int y) {
        if (x == 55 && y == 64) return west;
        if (x == 56 && y == 65) return south;
        if (x == 57 && y == 63) return northeast;
        if (x == 57 && y == 65) return southeast;
        if (y != 64 || x < 56 || x > 64) return 0;
        if (x == 57) return east;
        if (x == 58) return second;
        return 1;
    };
    auto trace = [&](int limit = FlowFieldCache::MaxMoves) {
        moves.fill(-2);
        tail_calls = 0;
        return cache.TryBuildOrTrace(key, epoch, ++frame, 56, 64, 64, 64, terrain, moves.data(), limit, steps, cost,
            [&](int x, int) { ++tail_calls; return x != guard_x; });
    };
    auto check_route = [&](int first_dir, int length) {
        Require(trace() && steps == length && cost == 8 && moves[0] == first_dir && moves[steps] == -2,
                "flow chose the wrong opening, length or cached cost");
        Require(tail_calls == steps - 2, "flow did not validate exactly the tail after the two live steps");
        int x = 56, y = 64;
        std::vector<std::pair<int, int>> seen{{x, y}};
        for (int i = 0; i < steps; ++i) {
            int const dir = moves[i];
            Require(static_cast<unsigned>(dir) < 8u, "invalid detour direction");
            x += AdjacentCellDx[dir];
            y += AdjacentCellDy[dir];
            Require(i == 0 ? terrain(x, y) == 1 : terrain(x, y) > 0, "flow entered a blocked lane");
            Require(std::ranges::find(seen, std::pair{x, y}) == seen.end(), "flow detour revisited a cell");
            seen.emplace_back(x, y);
        }
        Require(x == 64 && y == 64, "flow detour missed the goal");
    };
    auto clean_miss = [&] { return !trace() && !steps && !cost && moves[0] == -2; };
    Require(clean_miss(), "cold detour field produced a path");
    check_route(2, 8);

    // An empty exit six cost units uphill is allowed; seven is too far.
    south = 0;
    northeast = southeast = 1;
    for (int blocker : {0, 6, 15}) {
        east = blocker;
        check_route(1, 8);
    }
    Require(trace(1) && steps == 1 && moves[0] == 1 && moves[1] == -2 && !tail_calls,
            "detour exceeded the one-step limit");
    second = 0;
    Require(clean_miss(), "detour ignored a blocked second step");
    second = 1;
    guard_x = 59;
    Require(clean_miss() && tail_calls == 1, "detour crossed a guarded third step");
    guard_x = -1;
    south = 1;
    check_route(4, 9);
    Require(moves[1] == 1, "lateral exit failed to rejoin the downhill route through an ally");
    south = 0;
    northeast = 6;
    Require(trace() && moves[0] == 2 && steps == 8, "a distant empty exit displaced the only viable allied lane");
    east = 0;
    Require(clean_miss(), "blocked start took an empty exit beyond the detour limit");

    ++epoch;
    east = northeast = 6;
    west = 1;
    Require(clean_miss(), "new detour topology reused a field");
    check_route(3, 8);
    west = 0;
    east = northeast = 1;
    southeast = 15;
    check_route(2, 8);
    west = 1;
    east = northeast = 0;
    Require(clean_miss(), "uphill detour returned to the start cell");
}

void DriveStallTrackerTest() {
    static_assert(DriveStallTracker::NumSlots == 4096 && sizeof(DriveStallTracker) == sizeof(void *));
    DriveStallTracker tracker;
    std::uintptr_t foot = 0x12340u;
    int uid = 37, prev_x = 0, prev_y = 0, since = 0;
    auto update = [&](int frame, int x, int y) {
        return tracker.UpdateAndStuckFrames(foot, uid, frame, x, y, prev_x, prev_y, since);
    };
    Require(update(81, 30, 40) == 0 && update(90, 30, 40) == 9 && update(91, 30, 40) == 10
            && prev_x == -1 && prev_y == -1 && since == 1091, "first drive stall inherited a cell or cooldown");
    tracker.MarkNudge(foot, uid, 91);
    Require(update(91, 30, 40) == 10 && since == 0 && update(98, 30, 40) == 17 && since == 7
            && update(99, 30, 40) == 18 && since == 8 && update(108, 30, 40) == 27 && since == 17
            && update(109, 30, 40) == 28 && since == 18, "nudge restarted the stall timer or lost its cooldown");
    Require(update(110, 31, 40) == 0 && update(111, 31, 40) == 1 && prev_x == 30 && prev_y == 40 && since == 1111,
            "horizontal progress lost the prior cell or kept the cooldown");
    tracker.MarkNudge(foot, uid, 111);
    Require(update(112, 31, 41) == 0 && update(117, 31, 41) == 5 && prev_x == 31 && prev_y == 40 && since == 1117,
            "vertical progress did not replace the previous cell and reset the stall");
    tracker.MarkNudge(foot, uid, 117);
    Require(update(115, 31, 41) == 0 && update(118, 31, 41) == 3 && prev_x == -1 && prev_y == -1 && since == 1118,
            "drive stall survived a frame rollback");
    tracker.MarkNudge(foot, uid, 118);
    uid += 4096;
    Require(update(119, 31, 41) == 0 && update(120, 31, 41) == 1 && since == 1120 && prev_x == -1 && prev_y == -1,
            "colliding unit ID inherited drive history");
    foot += 1u << 26;
    Require(update(121, 31, 41) == 0 && update(126, 31, 41) == 5, "colliding unit address inherited a stall");

    auto open = [](int, int, int) { return true; };
    auto closed = [](int, int, int) { return false; };
    using Drive = DriveStallTracker;
    Require(Drive::PickOpenSideStep(10, 10, 15, 10, -1, -1, -1, 1, 12, open) == 2,
            "drive preferred a smaller turn over a closer cell");
    Require(Drive::PickOpenSideStep(10, 10, 15, 10, 2, -1, -1, 4, 12, open) == 3
            && Drive::PickOpenSideStep(10, 10, 15, 10, 2, -1, -1, 7, 12, open) == 1,
            "drive reused the blocked direction or missed the shortest circular turn");
    Require(Drive::PickOpenSideStep(10, 10, 15, 10, 2, 11, 9, 1, 19, open) == 3
            && Drive::PickOpenSideStep(10, 10, 15, 10, 2, 11, 9, 1, 20, open) == 1,
            "drive ignored the previous-cell exclusion or its 20-frame expiry");
    auto northwest = [](int dir, int x, int y) { return dir == 7 && x == 9 && y == 9; };
    Require(Drive::PickOpenSideStep(10, 10, 12, 10, 2, -1, -1, 2, 12, northwest) == 7
            && Drive::PickOpenSideStep(10, 10, 17, 10, 2, -1, -1, 2, 19, northwest) == -1
            && Drive::PickOpenSideStep(10, 10, 17, 10, 2, -1, -1, 2, 20, northwest) == 7
            && Drive::PickOpenSideStep(10, 10, 18, 10, 2, -1, -1, 2, 20, northwest) == -1,
            "drive did not expand the squared distance allowance from six to sixteen at frame 20");
    auto north = [](int dir, int, int) { return dir == 0; };
    Require(Drive::PickOpenSideStep(10, 10, 50, 12, 2, -1, -1, 2, 12, north) == 0
            && Drive::PickOpenSideStep(10, 10, 50, 13, 2, -1, -1, 2, 19, north) == -1
            && Drive::PickOpenSideStep(10, 10, 50, 17, 2, -1, -1, 2, 20, north) == 0
            && Drive::PickOpenSideStep(10, 10, 50, 18, 2, -1, -1, 2, 20, north) == -1,
            "lateral drive detour crossed its squared distance limit");
    Require(Drive::PickOpenSideStep(10, 10, 15, 10, 2, -1, -1, 2, 30, closed) == -1,
            "boxed drive selected an occupied cell");
}

void FlowFieldCongestionTest() {
    FlowFieldCache cache;
    FlowFieldKey key{12, 12, 2, 0x1234u, 3u, 3};
    std::array<int, FlowFieldCache::MaxMoves + 1> moves{};
    int steps, cost, evaluations = 0, ally_cost = 4;
    std::uint64_t epoch = 7;
    constexpr std::uint16_t occupied_land = 0x4u;
    auto allied = [](int x, int y) { return x >= 88 && x <= 90 && std::abs(y - 100) <= 17; };
    auto trace = [&](int frame) {
        evaluations = 0;
        return cache.TryBuildOrTrace(key, epoch, frame, 80, 100, 100, 100, [&](int x, int y) {
            ++evaluations;
            if (!allied(x, y)) return 1;
            return (key.land_mask & occupied_land) ? ally_cost : 0;
        }, moves.data(), FlowFieldCache::MaxMoves, steps, cost);
    };
    auto crossings = [&] {
        int x = 80, y = 100, count = 0;
        for (int i = 0; i < steps; ++i) {
            int const dir = moves[i];
            Require(static_cast<unsigned>(dir) < 8u, "invalid congestion flow direction");
            x += AdjacentCellDx[dir];
            y += AdjacentCellDy[dir];
            if (allied(x, y)) ++count;
        }
        Require(x >= 98 && x <= 101 && y >= 98 && y <= 101, "distant flow stopped outside the 4x4 core");
        return count;
    };
    Require(!trace(1) && trace(2) && steps == 18 && cost == 27 && crossings() == 3,
            "flow missed the cheaper route through three moving ranks");
    Require(trace(3) && evaluations == 2 && steps == 18 && cost == 27 && crossings() == 3,
            "shared congestion field was rebuilt or changed the allied cost");
    ally_cost = 10;
    ++epoch;
    Require(!trace(4) && trace(5) && steps == 36 && cost == 36 && crossings() == 0,
            "flow pushed through stationary ranks instead of flanking");
    key.land_mask ^= occupied_land;
    Require(!trace(6) && trace(7) && steps == 36 && cost == 36 && crossings() == 0,
            "flow reused a different land mask or crossed impassable terrain");

    key.land_mask |= occupied_land;
    ++epoch;
    auto back_row = [&](int from, int goal) {
        evaluations = 0;
        moves.fill(-2);
        return cache.TryBuildOrTrace(key, epoch, 8, from, 100, goal, 100, [&](int x, int y) {
            ++evaluations;
            if (y != 100 || x == 96) return 0;
            return x >= 48 && x <= 76 ? 4 : 1;
        }, moves.data(), FlowFieldCache::MaxMoves, steps, cost);
    };
    Require(!back_row(36, 96) && !evaluations && back_row(36, 96) && steps == FlowFieldCache::MaxMoves
            && moves.back() == -2 && cost == 29 * 4 + 31
            && std::all_of(moves.begin(), moves.begin() + steps, [](int d) { return d == 2; }),
            "60-cell back row missed the occupied outer goal or lost its full congestion cost");
    Require(back_row(125, 100) && evaluations == 2 && steps == 24 && cost == 24
            && std::all_of(moves.begin(), moves.begin() + steps, [](int d) { return d == 6; }),
            "a different goal in the same 8x8 block did not reuse the central 4x4 seeds");

    ++epoch;
    auto wall = [](int x, int y) {
        if (x < 70) return 0;
        return x >= 71 && x <= 85 && std::abs(y - 100) <= 28 ? 10 : 1;
    };
    auto build = [&](int frame) {
        return cache.TryBuildOrTrace(key, epoch, frame, 70, 100, 100, 100, wall,
                                     moves.data(), FlowFieldCache::MaxMoves, steps, cost);
    };
    Require(!build(9) && build(10) && cost == 70 && steps == 48 && moves[0] == 0,
            "flow missed the lateral start of the 70-cell flank around 15 stationary ranks");
    int x = 70, y = 100;
    auto clear = [&](int cx, int cy) { return wall(cx, cy) == 1 ? 1 : 0; };
    for (int remaining = 70; remaining > 0; remaining -= steps) {
        moves.fill(-2);
        Require(cache.TryTraceExisting(key, epoch, 11, x, y, 100, 100, clear, moves.data(), 24, steps, cost, clear)
                && cost == remaining && steps == std::min(24, remaining) && moves[steps] == -2,
                "cached flank lost a segment or exceeded 24 directions");
        for (int i = 0; i < steps; ++i) {
            int const dir = moves[i];
            Require(static_cast<unsigned>(dir) < 8u, "invalid cached flank direction");
            x += AdjacentCellDx[dir];
            y += AdjacentCellDy[dir];
            Require(clear(x, y) == 1, "cached flank crossed the stationary army");
        }
    }
    Require(x >= 98 && x <= 101 && y >= 98 && y <= 101, "cached flank stopped before the goal block");
}

void PathCaches() {
    auto heap = std::make_unique<HierMinHeap>();
    heap->Push(1.0f, 0);
    heap->Clear();
    Require(heap->Empty(), "cleared hierarchical heap retained a node");
    std::array<bool, 64> seen{};
    auto score = [](std::uint32_t i) { return static_cast<float>((17 * i + 9) % 29) * 0.25f; };
    for (std::uint32_t i = 0; i < seen.size(); ++i) heap->Push(score(i), i);
    float previous = 0.0f;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        Require(!heap->Empty(), "hierarchical heap ran out of nodes");
        auto const item = heap->Pop();
        Require(item.node_idx < seen.size() && !seen[item.node_idx], "invalid or repeated heap node");
        Require(item.score == score(item.node_idx), "heap score detached from its node");
        Require(item.score >= previous, "hierarchical heap scores decreased");
        seen[item.node_idx] = true;
        previous = item.score;
    }
    Require(heap->Empty() && std::all_of(seen.begin(), seen.end(), [](bool visited) { return visited; }),
            "hierarchical heap did not return each node exactly once");

    auto paths = std::make_unique<HierPathCache>();
    std::uint64_t epoch = 7;
    constexpr int frame = 100;
    constexpr std::uint16_t nodes[][3] = {{3, 4, 9}, {3, 5, 9}, {3, 6, 9}};
    paths->Sync(epoch, frame);
    for (int level = 0; level < 3; ++level)
        paths->Store(level, epoch, 32, 3, 9, 2, true, nodes[level], 3);
    for (int level = 0; level < 3; ++level) {
        auto const *hit = paths->Find(level, epoch, 32, 3, 9, 2);
        Require(hit && hit->ok && hit->count == 3
                && std::equal(std::begin(nodes[level]), std::end(nodes[level]), std::begin(hit->path)),
                "hierarchical cache lost a path or mixed levels");
        Require(!paths->Find(level, epoch, 33, 3, 9, 2), "hierarchical cache ignored a level count change");
    }
    paths->Sync(epoch + 1, frame);
    for (int level = 0; level < 3; ++level) {
        Require(!paths->Find(level, epoch, 32, 3, 9, 2) && !paths->Find(level, epoch + 1, 32, 3, 9, 2),
                "hierarchical path survived a topology change");
    }
    ++epoch;
    paths->Store(1, epoch, 32, 9, 3, 2, false, nullptr, 0);
    auto const *miss = paths->Find(1, epoch, 32, 9, 3, 2);
    Require(miss && !miss->ok && miss->count == 0, "hierarchical cache lost a negative result");
    paths->Sync(epoch, frame - 1);
    Require(!paths->Find(1, epoch, 32, 9, 3, 2), "negative path survived a frame rollback");

    struct RouteRequest {
        int unique_id = 42;
        std::uint64_t epoch = 7;
        int frame = 100;
        std::uintptr_t navcom = 0x2000, house = 0x3000;
        short dest_x = 70, dest_y = 10;
        int mzone = 2, speed = 4;
    };
    constexpr RouteRequest route{};
    constexpr std::uintptr_t unit = 0x1000;
    auto routes = std::make_unique<LongRouteCache>();
    std::array<int, 24> out{};
    auto store = [&](const RouteRequest &r, const std::vector<int> &path) {
        routes->Store(unit, r.unique_id, r.epoch, r.frame, r.navcom, r.house, r.dest_x, r.dest_y,
                      r.mzone, r.speed, 10, 10, path.data(), static_cast<int>(path.size()));
    };
    auto take = [&](const RouteRequest &r, short x, auto validate) {
        out.fill(-2);
        return routes->TryTakeSegment(unit, r.unique_id, r.epoch, r.frame, r.navcom, r.house,
                                      r.dest_x, r.dest_y, r.mzone, r.speed, x, 10, out.data(), validate);
    };
    auto accept = [](int, short, short, int) { return true; };
    auto check_east = [&](short x, int steps) {
        int calls = 0;
        int const length = take(route, x, [&](int k, short next_x, short next_y, int dir) {
            Require(k == calls && k < steps && next_x == x + 1 + k && next_y == 10 && dir == 2,
                    "east route validated the wrong step or cell");
            ++calls;
            return true;
        });
        Require(length == steps + 1 && calls == steps, "east route length or validation count differed");
        for (int k = 0; k < steps; ++k) Require(out[k] == 2, "east route changed direction");
        Require(out[steps] == -1, "east route omitted its terminator");
    };

    std::vector<int> short_path(23, 2);
    short_path.push_back(-1);
    constexpr RouteRequest short_route{.dest_x = 33};
    store(short_route, short_path);
    Require(take(short_route, 15, accept) == 0, "cached a route shorter than 24 steps");

    std::vector<int> east(60, 2);
    east.push_back(-1);
    store(route, east);
    check_east(25, 23);
    Require(take(route, 20, accept) == 0, "long route matched a previous cell");
    Require(take(route, 48, accept) == 0, "backward movement left the route reusable");

    // The loop visits (15, 10) at steps 5 and 9.
    auto loop = east;
    loop.insert(loop.begin() + 5, {0, 6, 4, 2});
    store(route, loop);
    Require(take(route, 15, accept) == 0, "long route accepted an ambiguous cell");

    auto reject = [&](const RouteRequest &changed, const char *message) {
        store(route, east);
        Require(take(changed, 25, accept) == 0, message);
        Require(take(route, 25, accept) == 0, "rejected route remained reusable with its original key");
    };
    reject({.unique_id = route.unique_id + 1}, "long route ignored a changed unit ID");
    reject({.epoch = route.epoch + 1}, "long route ignored a topology change");
    reject({.navcom = 0x4000}, "long route ignored a changed navigation command");
    reject({.house = 0x5000}, "long route ignored a changed house");
    reject({.dest_x = 71}, "long route ignored a changed destination X");
    reject({.dest_y = 11}, "long route ignored a changed destination Y");
    reject({.mzone = 3}, "long route ignored a changed movement zone");
    reject({.speed = 5}, "long route ignored a changed speed");
    reject({.frame = route.frame - 1}, "long route survived a frame rollback");
    store(route, east);
    Require(take({.frame = route.frame + 240}, 25, accept) == 24, "long route expired at 240 frames");
    reject({.frame = route.frame + 241}, "long route survived beyond 240 frames");

    for (int blocked : {0, 12}) {
        store(route, east);
        int calls = 0;
        int const length = take(route, 25, [&](int k, short, short, int) {
            Require(k == calls, "long route validated steps out of order");
            ++calls;
            return k != blocked;
        });
        Require(length == 0 && calls == blocked + 1, "long route did not stop at the blocked step");
        Require(take(route, 25, accept) == 0, "blocked step left the route reusable");
    }

    store(route, east);
    check_east(40, 23);
    check_east(65, 5);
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

void DirtyAreas() {
    RetailDirtyArea vec[5]{};
    int count = 0;
    auto add = [&](BoxRect area, bool refresh = false) {
        return TryRegisterDirtyArea(vec, count, static_cast<int>(std::size(vec)), area, refresh);
    };
    auto is_entry = [&](int i, BoxRect expected, bool refresh) {
        auto const &r = vec[i].area;
        return r.x == expected.x && r.y == expected.y && r.width == expected.width
            && r.height == expected.height && vec[i].refresh == static_cast<unsigned char>(refresh);
    };

    BoxRect const center{0, 0, 10, 10};
    Require(!add({0, 0, 0, 10}) && !add({0, 0, 10, -1}) && count == 0,
            "invalid dirty area bypassed retail handling");
    Require(!TryRegisterDirtyArea(nullptr, count, 0, center, false) && count == 0,
            "empty dirty vector bypassed retail allocation");
    Require(add(center) && add({10, 0, 4, 4}) && add({-4, 0, 4, 4}) && add({0, 10, 4, 4})
            && add({0, -4, 4, 4}, true) && count == 5 && is_entry(0, center, false)
            && is_entry(4, {0, -4, 4, 4}, true), "touching dirty rectangles merged");
    Require(!add({40, 40, 2, 2}) && count == 5 && is_entry(4, {0, -4, 4, 4}, true),
            "full dirty vector lost an entry instead of requesting growth");
    Require(add(center) && add({2, 2, 3, 3}) && count == 5, "covered dirty area used another slot");
    Require(!add(center, true) && count == 5 && is_entry(0, center, false),
            "plain dirty area suppressed a shroud refresh");

    count = 0;
    Require(add({1, 1, 2, 2}) && add({5, 5, 2, 2}, true) && add({20, 20, 2, 2})
            && add(center) && count == 3 && is_entry(0, {5, 5, 2, 2}, true)
            && is_entry(1, {20, 20, 2, 2}, false) && is_entry(2, center, false),
            "subsuming redraw lost a shroud refresh or changed survivor order");
    Require(add({-1, -1, 12, 12}, true) && count == 2 && is_entry(0, {20, 20, 2, 2}, false)
            && is_entry(1, {-1, -1, 12, 12}, true) && add(center, true) && count == 2,
            "subsuming shroud refresh failed to replace covered dirty areas");

    count = 0;
    Require(add(center) && add(center, true) && add(center, true) && count == 2
            && is_entry(0, center, false) && is_entry(1, center, true),
            "equal dirty areas lost their distinct refresh flags");
    Require(add({-1, -1, 12, 12}, true) && count == 1 && is_entry(0, {-1, -1, 12, 12}, true),
            "adjacent subsumed dirty areas survived deletion");

    count = 0;
    Require(add(center) && add({9, 0, 10, 10}) && count == 2,
            "dirty union merged without reducing total area");
    for (bool refresh : {false, true}) {
        vec[0] = {center, 0, {}};
        vec[1] = {{8, 0, 10, 10}, static_cast<unsigned char>(!refresh), {}};
        count = 2;
        Require(TryRegisterDirtyArea(vec, count, 2, {5, 0, 10, 10}, refresh) && count == 2
                && is_entry(0, center, false) && is_entry(1, {5, 0, 14, 10}, true),
                "dirty merge lost the smallest union, retail expansion or shroud refresh");
    }
    count = 0;
    Require(add(center) && add({5, 0, 10, 10}) && count == 1 && is_entry(0, {0, 0, 15, 10}, false),
            "dirty merge reversed the retail union operands");
}

void SurfaceBlitAndFill() {
    BoxRect const u = WestwoodRectUnion({10, 20, 30, 40}, {25, 30, 30, 40});
    Require(u.x == 10 && u.y == 20 && u.width == 46 && u.height == 51, "Westwood dirty rect union +1 mismatch");
    BoxRect const u_empty = WestwoodRectUnion({0, 0, 0, 0}, {5, 6, 7, 8});
    Require(u_empty.x == 5 && u_empty.y == 6 && u_empty.width == 7 && u_empty.height == 8, "empty dirty rect union failed");

    BoxRect d{-4, -2, 20, 16}, s{2, 3, 20, 16};
    Require(BlitClip(d, {0, 0, 18, 15}, s, {0, 0, 24, 24}), "valid unscaled BlitClip rejected");
    Require(d.x == 0 && d.y == 0 && d.width == 16 && d.height == 14 && s.x == 6 && s.y == 5, "BlitClip coordinates wrong");

    for (int bpp : {1, 2}) {
        for (int width : {1, 7, 9, 31}) {
            constexpr int height = 5;
            int const pitch = width * bpp + 6;
            std::uint16_t const value = bpp == 1 ? 0x7E : 0x5A3C;
            std::vector<unsigned char> actual(height * pitch, 0xA5);
            auto expected = actual;
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x)
                    std::memcpy(expected.data() + y * pitch + x * bpp, &value, bpp);
            }
            FastFillRowsSerial(actual.data(), pitch, width, height, bpp, value);
            Require(actual == expected, "FastFillRowsSerial changed a fill value or pitch padding");
        }
    }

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

    Require(ParallelFillRows(dst16.data() + 2, pitch16, w, h, 2, 0x5A3C, parallel),
            "unaligned 16-bit parallel fill rejected");
    for (int y = 0; y < h; ++y) {
        const auto *row = dst16.data() + y * pitch16 + 2;
        for (int px = 0; px < w; ++px) {
            std::uint16_t val = 0;
            std::memcpy(&val, row + px * 2, sizeof(val));
            Require(val == 0x5A3C, "parallel 16-bit fill value mismatch");
        }
        Require(row[w * 2] == 0xAA && row[w * 2 + 1] == 0xAA, "16-bit fill overwrote pitch padding");
    }

    std::vector<unsigned char> dst8(static_cast<std::size_t>(1040) * 300, 0x11);
    Require(ParallelFillRows(dst8.data(), 1040, 1024, 300, 1, 0x7E, parallel), "8-bit parallel fill rejected");
    for (int y = 0; y < 300; ++y) {
        for (int px = 0; px < 1024; ++px) Require(dst8[y * 1040 + px] == 0x7E, "8-bit fill byte mismatch");
        Require(dst8[y * 1040 + 1024] == 0x11, "8-bit fill overwrote stride padding");
    }
    MTRuntime::Shutdown();
}

void FastAlphaShapeDraw16BitExact() {
    std::vector<unsigned char> brightness_table(256 * 256), grid(256 * 256);
    std::vector<std::uint16_t> alpha(grid.size() + 4, 0xA5A5);
    for (int p = 0; p < 256; ++p) {
        for (int a = 0; a < 256; ++a) {
            int const i = (p << 8) + a;
            brightness_table[i] = static_cast<unsigned char>(std::min(255, (p * a) / 127));
            grid[i] = static_cast<unsigned char>(p);
            alpha[i] = static_cast<std::uint16_t>(a);
        }
    }

    auto check = [&](int width, int height, int shape_skip, int alpha_skip,
                     const std::vector<unsigned char> &shape, std::vector<std::uint16_t> ring, int start) {
        auto expected = ring;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                int const p = shape[y * (width + shape_skip) + x];
                auto &a = expected[(start + y * (width + alpha_skip) + x) % ring.size()];
                a = brightness_table[(p << 8) + a];
            }
        }

        auto const a_end = reinterpret_cast<std::uintptr_t>(ring.data() + ring.size());
        auto const a_size = ring.size() * sizeof(std::uint16_t);
        FastAlphaShapeDraw16(ring.data() + start, shape.data(), width, height, shape_skip, alpha_skip,
                             a_end, a_size, brightness_table.data());
        auto const diff = std::mismatch(ring.begin(), ring.end(), expected.begin());
        if (diff.first != ring.end()) {
            char message[160];
            std::snprintf(message, sizeof(message),
                "FastAlphaShapeDraw16 width=%d start=%d index=%td got=%u expected=%u",
                width, start, diff.first - ring.begin(), unsigned(*diff.first), unsigned(*diff.second));
            throw std::runtime_error(message);
        }
    };
    check(256, 256, 0, 0, grid, alpha, 0);

    constexpr int height = 6, shape_skip = 3, alpha_skip = 5;
    for (int width : {1, 7, 15, 29}) {
        int const count = height * (width + alpha_skip) + 4;
        std::vector<std::uint16_t> ring(count);
        for (int i = 0; i < count; ++i) ring[i] = static_cast<std::uint16_t>((53 * i + 17) & 255);
        std::vector<unsigned char> shape(height * (width + shape_skip), 0xE3);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                bool const neutral = y == 2 || (y == 3 && x < 16) || (y == 4 && x >= 8 && x < 16);
                shape[y * (width + shape_skip) + x] =
                    neutral ? 127 : static_cast<unsigned char>(37 * x + 61 * y + 11);
            }
        }
        // Alpha can wrap within a row, during its padding or exactly at the next row.
        for (int start : {0, count - 1, count - width - 2, count - width - alpha_skip})
            check(width, height, shape_skip, alpha_skip, shape, ring, start);
    }
}

void FastBlittersBitExact() {
    MTRuntime::Configure(4, true, false);
    for (int count : {0, 1, 7, 8, 9, 15, 16, 31, 65535, 65536, 65543, 131075}) {
        std::vector<std::uint16_t> actual(count + 10, 0xC136);
        auto expected = actual;
        std::uint16_t const value = count % 2 ? 0xFFFF : 0x035A;
        std::fill_n(expected.begin() + 3, count, value);
        int submissions = 0;
        FastFill16(actual.data() + 3, count, value, [&](int n, auto work) {
            ++submissions;
            Require(n == count, "FastFill16 submitted a different number of words");
            MTRuntime::Parallel_For(n, 8191, [&](int begin, int end, int) { work(begin, end); });
        });
        Require(submissions == int(count >= 65536) && actual == expected,
                "FastFill16 dispatch, unaligned stores, tail or guards differ");
    }
    MTRuntime::Shutdown();

    {
        constexpr int width = 53, height = 3, pitch = 63;
        std::array<unsigned char, 256> translator{};
        for (int i = 0; i < 256; ++i) translator[i] = static_cast<unsigned char>(7 + 31 * i);
        std::vector<unsigned char> packed;
        std::vector<unsigned char> actual(pitch * (height + 2), 0xA6);
        auto expected = actual;
        for (int y = 0; y < height; ++y) {
            auto const start = packed.size();
            packed.insert(packed.end(), {0, 0});
            for (int x = 0; x < width; ++x) {
                bool const transparent = y == 1 || (y == 0 && (x <= 16 || (x <= 32 && x % 5 == 0)));
                if (transparent) {
                    packed.insert(packed.end(), {0, 1});
                } else {
                    auto const pixel = static_cast<unsigned char>(1 + (x * 47 + y) % 255);
                    packed.push_back(pixel);
                    if (x > 0) expected[(y + 1) * pitch + 2 + x - 1] = translator[pixel];
                }
            }
            packed[start] = static_cast<unsigned char>(packed.size() - start);
        }
        auto cache = std::make_unique<VoxelPoseCache>();
        for (int pass = 0; pass < 2; ++pass) {
            std::fill(actual.begin(), actual.end(), 0xA6);
            Require(cache->TryBlit(actual.data(), 59, height + 2, pitch, {2, 1, 55, height}, {-1, 0, width, height},
                                  packed.data(), packed.data() + packed.size(), translator.data(), false)
                    && actual == expected, "voxel zero blocks, translated lanes, clipped tail or padding differ");
        }
    }

    std::vector<std::uint16_t> xlat(65536), alpha_base(255 * 256);
    for (std::size_t i = 0; i < xlat.size(); ++i)
        xlat[i] = static_cast<std::uint16_t>(i * 40503u + 0x1357u);
    for (int row = 0; row < 255; ++row) {
        for (int a = 0; a < 256; ++a)
            alpha_base[row * 256 + a] = static_cast<std::uint16_t>(((row + 13 * a) & 255) << 8);
    }
    auto const *alpha_row = RetailAlphaRow(alpha_base.data(), 1024);
    constexpr std::uint16_t mask = 0x7BEF, tint = 0x8421;
    constexpr int max_length = 73, max_skip = 9, max_zero_run = 13, guard = 8;
    constexpr int z_count = 83, a_count = 89;
    constexpr std::uint16_t depths[] = {0, 65535, 127, 128, 30000, 65407, 65408, 32768,
                                        1, 65534, 126, 129, 29999, 30001, 65406, 65409, 32767};
    std::array<std::uint16_t, z_count + max_zero_run> zbuf{};
    std::array<std::uint16_t, a_count + max_zero_run> abuf{};
    for (int i = 0; i < z_count; ++i) zbuf[i] = depths[i % std::size(depths)];
    auto const initial_z = zbuf;
    auto const z_end = reinterpret_cast<std::uintptr_t>(zbuf.data() + z_count);
    auto const a_end = reinterpret_cast<std::uintptr_t>(abuf.data() + a_count);
    constexpr auto z_size = z_count * sizeof(std::uint16_t);
    constexpr auto a_size = a_count * sizeof(std::uint16_t);
    std::array<std::uint16_t, max_length + 2 * guard> initial{};
    for (std::size_t i = 0; i < initial.size(); ++i)
        initial[i] = static_cast<std::uint16_t>(0xA5C3u + i * 7919u);

    for (int first_run = 1; first_run <= 24; ++first_run) {
        std::vector<unsigned char> src, rle;
        for (int run = first_run; src.size() < max_length + max_skip; run = run % 24 + 1) {
            for (int i = 0; i < run; ++i) {
                auto const pixel = static_cast<unsigned char>(1 + (src.size() * 37 + first_run) % 255);
                src.push_back(pixel);
                rle.push_back(pixel);
            }
            auto const zeros = static_cast<unsigned char>(1 + run * 7 % max_zero_run);
            src.insert(src.end(), zeros, 0);
            rle.push_back(0);
            rle.push_back(zeros);
        }
        std::array<signed char, max_length> zshape{};
        for (int i = 0; i < max_length; ++i)
            zshape[i] = static_cast<signed char>((73 * i + 16 * first_run) % 256 - 128);

        auto check_case = [&](int length, int leadskip, int z_min, int z_start, int a_start, bool mixed) {
            auto const *pixels = src.data() + leadskip;
            // A partial leading transparent run advances the destination and buffers before Z-shape reads begin.
            int leading = 0;
            if (leadskip && !src[leadskip - 1]) {
                while (leading < length && !pixels[leading]) ++leading;
            }
            auto plain = initial, trans = initial, dark = initial, trans_alpha = initial;
            auto bit_xlat = initial, bit_dark = initial, bit_alpha = initial, bit_tinted = initial;
            auto rle_xlat = initial, rle_dark = initial, rle_alpha = initial, rle_tinted = initial;
            auto bit_z = initial_z, rle_z = initial_z;
            for (int i = 0; i < length; ++i) {
                auto const pixel = pixels[i];
                int const out = guard + i;
                plain[out] = xlat[pixel];
                if (!pixel) continue;
                int const zi = (z_start + i) % z_count;
                int const z = initial_z[zi];
                int const a = abuf[(a_start + i) % a_count];
                auto const color = xlat[pixel | alpha_base[130 * 256 + a]];
                trans[out] = xlat[pixel];
                dark[out] = static_cast<std::uint16_t>((initial[out] >> 1) & mask);
                trans_alpha[out] = color;
                if (z_min < z) {
                    bit_xlat[out] = trans[out];
                    bit_dark[out] = dark[out];
                    bit_alpha[out] = color;
                    bit_tinted[out] = static_cast<std::uint16_t>(color | tint);
                    bit_z[zi] = static_cast<std::uint16_t>(z_min);
                }
                int const adjusted = z_min - int(zshape[i - leading]);
                if (adjusted < z) {
                    rle_xlat[out] = trans[out];
                    rle_dark[out] = dark[out];
                    rle_alpha[out] = color;
                    rle_tinted[out] = static_cast<std::uint16_t>(color | tint);
                    rle_z[zi] = static_cast<std::uint16_t>(adjusted);
                }
            }

            auto dst_fast = initial;
            auto const initial_a = abuf;
            auto compare = [&](const auto &dst_ref, const char *name, const decltype(zbuf) *written_z = nullptr) {
                auto const &expected_z = written_z ? *written_z : initial_z;
                if (dst_fast != dst_ref || zbuf != expected_z || abuf != initial_a) {
                    auto const diff = std::mismatch(dst_fast.begin(), dst_fast.end(), dst_ref.begin());
                    auto const zdiff = std::mismatch(zbuf.begin(), zbuf.end(), expected_z.begin());
                    char message[224];
                    std::snprintf(message, sizeof(message),
                        "%s mismatch (pixel=%td depth=%td alpha_changed=%d run=%d length=%d skip=%d z_min=%d z=%d a=%d mixed=%d)",
                        name, diff.first - dst_fast.begin() - guard, zdiff.first - zbuf.begin(), int(abuf != initial_a),
                        first_run, length, leadskip, z_min, z_start, a_start, int(mixed));
                    throw std::runtime_error(message);
                }
                dst_fast = initial;
                if (written_z) zbuf = initial_z;
            };
            auto *dst = dst_fast.data() + guard;
            auto *zb = zbuf.data() + z_start;
            auto *ab = abuf.data() + a_start;
            auto const *zs = zshape.data();
            auto const *encoded = rle.data();
            auto const *palette = xlat.data();
            FastBlitPlainXlat16(dst, pixels, length, palette);
            compare(plain, "FastBlitPlainXlat16");
            FastBlitTransXlat16(dst, pixels, length, palette);
            compare(trans, "FastBlitTransXlat16");
            FastBlitTransDarken16(dst, pixels, length, mask);
            compare(dark, "FastBlitTransDarken16");
            FastBlitTransXlatZRead16(dst, pixels, length, z_min, zb, z_end, z_size, palette);
            compare(bit_xlat, "FastBlitTransXlatZRead16");
            FastBlitTransDarkenZRead16(dst, pixels, length, z_min, zb, z_end, z_size, mask);
            compare(bit_dark, "FastBlitTransDarkenZRead16");
            FastBlitTransXlatAlphaZRead16(dst, pixels, length, z_min, zb, ab, z_end, z_size,
                                          a_end, a_size, palette, alpha_row);
            compare(bit_alpha, "FastBlitTransXlatAlphaZRead16");
            FastBlitTransXlatAlphaZRead16(dst, pixels, length, z_min, zb, ab, z_end, z_size,
                                          a_end, a_size, palette, alpha_row, tint);
            compare(bit_tinted, "FastBlitTransXlatAlphaZRead16 tinted");
            FastBlitTransXlatAlphaZReadWrite16(dst, pixels, length, z_min, zb, ab, z_end, z_size,
                                               a_end, a_size, palette, alpha_row);
            compare(bit_alpha, "FastBlitTransXlatAlphaZReadWrite16", &bit_z);

            FastRLEBlitTransXlat16(dst, encoded, length, leadskip, palette);
            compare(trans, "FastRLEBlitTransXlat16");
            FastRLEBlitTransDarken16(dst, encoded, length, leadskip, mask);
            compare(dark, "FastRLEBlitTransDarken16");
            FastRLEBlitTransXlatZRead16(dst, encoded, length, leadskip, z_min, zb, z_end, z_size, zs, palette);
            compare(rle_xlat, "FastRLEBlitTransXlatZRead16");
            FastRLEBlitTransDarkenZRead16(dst, encoded, length, leadskip, z_min, zb, z_end, z_size, zs, mask);
            compare(rle_dark, "FastRLEBlitTransDarkenZRead16");
            FastRLEBlitTransXlatAlpha16(dst, encoded, length, leadskip, ab, a_end, a_size, palette, alpha_row);
            compare(trans_alpha, "FastRLEBlitTransXlatAlpha16");
            FastRLEBlitTransXlatAlphaZRead16(dst, encoded, length, leadskip, z_min, zb, ab,
                                             z_end, z_size, a_end, a_size, zs, palette, alpha_row);
            compare(rle_alpha, "FastRLEBlitTransXlatAlphaZRead16");
            if (CpuHasAvx2()) {
                // With zero shape offsets, the scalar unshaped depth test applies to every decoded literal.
                static constexpr std::array<signed char, max_length> flat_z{};
                Avx2RleTransXlatAlphaZRead16(dst, encoded, length, leadskip, z_min, zb, ab, z_end, z_size,
                                              a_end, a_size, flat_z.data(), palette, alpha_row);
                compare(bit_alpha, "Avx2RleTransXlatAlphaZRead16 flat Z");
                Avx2RleTransXlatAlphaZRead16(dst, encoded, length, leadskip, z_min, zb, ab, z_end, z_size,
                                              a_end, a_size, zs, palette, alpha_row);
                compare(rle_alpha, "Avx2RleTransXlatAlphaZRead16 mixed Z");
            }
            FastRLEBlitTransXlatAlphaZRead16(dst, encoded, length, leadskip, z_min, zb, ab,
                                             z_end, z_size, a_end, a_size, zs, palette, alpha_row, tint);
            compare(rle_tinted, "FastRLEBlitTransXlatAlphaZRead16 tinted");
            FastRLEBlitTransXlatAlphaZReadWrite16(dst, encoded, length, leadskip, z_min, zb, ab,
                                                  z_end, z_size, a_end, a_size, zs, palette, alpha_row);
            compare(rle_alpha, "FastRLEBlitTransXlatAlphaZReadWrite16", &rle_z);
            FastRLEBlitTransXlatAlphaZReadWrite16(dst, encoded, length, leadskip, z_min, zb, ab,
                                                  z_end, z_size, a_end, a_size, zs, palette, alpha_row, tint);
            compare(rle_tinted, "FastRLEBlitTransXlatAlphaZReadWrite16 tinted", &rle_z);

            auto check_lucent = [&]<int Pct>() {
                std::uint16_t const m = Pct == 50 ? (mixed ? 0x3DEF : 0x7BEF) : (mixed ? 0x1CE7 : 0x39E7);
                auto blend = [m](int d, int s) {
                    if constexpr (Pct == 50) return static_cast<std::uint16_t>(((d >> 1) & m) + ((s >> 1) & m));
                    if constexpr (Pct == 25) return static_cast<std::uint16_t>(((d >> 2) & m) + 3 * ((s >> 2) & m));
                    return static_cast<std::uint16_t>(3 * ((d >> 2) & m) + ((s >> 2) & m));
                };
                auto translated = initial, alpha = initial, shaped = initial, shaped_alpha = initial, flat_alpha = initial;
                for (int i = 0; i < length; ++i) {
                    if (!pixels[i]) continue;
                    int const out = i + guard;
                    int const z = initial_z[(z_start + i) % z_count];
                    translated[out] = blend(initial[out], trans[out]);
                    alpha[out] = blend(initial[out], trans_alpha[out]);
                    if (z_min < z) flat_alpha[out] = alpha[out];
                    if (z_min - int(zshape[i - leading]) < z) {
                        shaped[out] = translated[out];
                        shaped_alpha[out] = alpha[out];
                    }
                }
                FastBlitTransLucentAlphaZRead16<Pct>(dst, pixels, length, z_min, zb, ab,
                                                      z_end, z_size, a_end, a_size, palette, alpha_row, m);
                compare(flat_alpha, "FastBlitTransLucentAlphaZRead16");
                FastRLEBlitTransLucent16<Pct>(dst, encoded, length, leadskip, palette, m);
                compare(translated, "FastRLEBlitTransLucent16");
                FastRLEBlitTransLucentZRead16<Pct>(dst, encoded, length, leadskip, z_min, zb,
                                                    z_end, z_size, zs, palette, m);
                compare(shaped, "FastRLEBlitTransLucentZRead16");
                FastRLEBlitTransLucentAlpha16<Pct>(dst, encoded, length, leadskip, ab,
                                                    a_end, a_size, palette, alpha_row, m);
                compare(alpha, "FastRLEBlitTransLucentAlpha16");
                FastRLEBlitTransLucentAlphaZRead16<Pct>(dst, encoded, length, leadskip, z_min, zb, ab,
                                                         z_end, z_size, a_end, a_size, zs, palette, alpha_row, m);
                compare(shaped_alpha, "FastRLEBlitTransLucentAlphaZRead16");
            };
            check_lucent.operator()<75>();
            check_lucent.operator()<50>();
            check_lucent.operator()<25>();
        };

        for (bool mixed : {false, true}) {
            for (int i = 0; i < a_count; ++i)
                abuf[i] = static_cast<std::uint16_t>(mixed && i % 3 ? (i * 53) & 255 : 0);
            for (int z_min : {-10, 0, 127, 128, 30000, 65407, 65408, 65535, 65536})
                for (int leadskip : {0, 3, 9})
                    for (int z_start : {1, z_count - 3})
                        for (int a_start : {3, a_count - 5})
                            for (int length : {1, 7, 8, 9, 31, 64, 73})
                                check_case(length, leadskip, z_min, z_start, a_start, mixed);
        }
    }
}

std::uint16_t RetailBrighten565(std::uint16_t pixel, const std::array<int, 3> &rgb, int alpha) {
    int channels[] = {(pixel >> 11) * 8, ((pixel >> 5) & 63) * 4, (pixel & 31) * 8};
    int overflow = 0, remaining = 3;
    for (int i = 0; i < 3; ++i) {
        channels[i] += rgb[i] * alpha / 128;
        if (channels[i] >= 255) {
            overflow += channels[i] - 255;
            --remaining;
        }
    }
    // Overflow is shared once among the channels still below saturation.
    for (int &value : channels) {
        if (value < 255) value += overflow / remaining;
        value = std::min(value, 255);
    }
    return static_cast<std::uint16_t>(((channels[0] & 0xF8) << 8) | ((channels[1] & 0xFC) << 3)
                                      | (channels[2] >> 3));
}

void FastRGBLineBitExact() {
    struct Point { int x, y, z; };
    struct Line { Point from, to; };
    constexpr ChannelShifts shifts{11, 3, 5, 2, 0, 3};
    constexpr BoxRect clip{2, 2, 9, 9};
    constexpr int width = 13, height = 13, stride = 16;
    constexpr int zn = width * (height - 1), an = width * height;
    // Depth wraps at (6, 6) and alpha wraps at (0, 5) in either vertical direction.
    constexpr int z_origin = zn - 5 * width - 6, a_origin = an - 5 * width;
    std::array<std::uint16_t, zn> depth{};
    std::array<std::uint16_t, an> alpha{};
    auto ring = [](auto &data, int offset, int bounds_y, int scroll) {
        auto const start = reinterpret_cast<std::uintptr_t>(data.data());
        auto const bytes = data.size() * sizeof(data[0]);
        return RingBuf16{start, start + bytes, bytes, width, offset * 2, bounds_y, scroll};
    };
    auto const zring = ring(depth, z_origin, 1, 7);
    auto const aring = ring(alpha, a_origin, 0, 0);
    std::array<std::uint16_t, stride * height> initial{};
    for (std::size_t i = 0; i < initial.size(); ++i)
        initial[i] = static_cast<std::uint16_t>(i * 7919u + 0x1357u);
    constexpr std::uint16_t bloom[] = {0, 0xE000, 0x0700, 0x001C, 0xE700, 0xE01C, 0x071C, 0xE71C};
    std::copy(std::begin(bloom), std::end(bloom), initial.begin() + 6 * stride + clip.x);

    auto reference = [&](auto &pixels, Line line, const std::array<int, 3> &rgb) {
        auto const [sx, sy, sz] = line.from;
        int const dx = line.to.x - sx, dy = line.to.y - sy, dz = line.to.z - sz;
        int const steps = std::max({dx, std::abs(dy), std::abs(dz)});
        // Retail rounds halfway steps toward the start and excludes the final endpoint.
        for (int i = 0; i < steps; ++i) {
            auto advance = [=](int delta) {
                int const distance = (i * std::abs(delta) + (steps - 1) / 2) / steps;
                return delta < 0 ? -distance : distance;
            };
            int const x = clip.x + sx + advance(dx), y = clip.y + sy + advance(dy);
            auto const z = static_cast<std::uint16_t>(sz + advance(dz) + zring.bounds_y + zring.scroll - y - clip.y);
            int const zi = (z_origin + (y - zring.bounds_y) * width + x) % zn;
            // Alpha follows the row but stays in the first column of the clipped line.
            int const ai = (a_origin + y * width + clip.x + sx) % an;
            if (z >= depth[zi] || alpha[ai] == 0) continue;
            auto &pixel = pixels[y * stride + x];
            pixel = RetailBrighten565(pixel, rgb, alpha[ai]);
        }
    };

    auto check = [&](Line input, std::optional<Line> visible,
                     std::array<unsigned char, 3> color = {97, 71, 47}, float intensity = 1.0f) {
        auto actual = initial, expected = initial;
        auto const initial_z = depth;
        auto const initial_a = alpha;
        std::array<int, 3> rgb{};
        for (int i = 0; i < 3; ++i) rgb[i] = static_cast<int>(color[i] * intensity);
        bool const dim = rgb[0] < 8 && rgb[1] < 8 && rgb[2] < 8;
        if (visible && !dim) reference(expected, *visible, rgb);
        auto const [p, q] = input;
        bool drew = !visible;
        Require(FastDrawRGBMultiplyingLine16(reinterpret_cast<unsigned char *>(actual.data()),
                    width, height, stride * 2, clip, p.x, p.y, q.x, q.y, color.data(), intensity,
                    p.z, q.z, zring, aring, shifts, drew), "valid RGB line requested fallback");
        if (!dim) Require(drew == visible.has_value(), "RGB line clipping result differs");
        Require(depth == initial_z && alpha == initial_a, "RGB line modified depth or alpha");
        if (actual != expected) {
            auto const diff = std::mismatch(actual.begin(), actual.end(), expected.begin());
            char message[192];
            std::snprintf(message, sizeof(message),
                "RGB line (%d,%d,%d) to (%d,%d,%d) rgb=(%d,%d,%d) pixel=%td got=%04X expected=%04X",
                p.x, p.y, p.z, q.x, q.y, q.z, rgb[0], rgb[1], rgb[2], diff.first - actual.begin(),
                unsigned(*diff.first), unsigned(*diff.second));
            throw std::runtime_error(message);
        }
    };

    constexpr Line horizontal{{0, 4, 100}, {8, 4, 100}};
    depth.fill(65535);
    alpha.fill(128);
    check(horizontal, horizontal);
    constexpr std::array<unsigned char, 3> threshold[] = {{16, 15, 15}, {15, 16, 15}, {15, 15, 16}};
    for (auto color : threshold)
        check(horizontal, horizontal, color, 0.5f);
    alpha.fill(0);
    check(horizontal, horizontal);
    alpha.fill(128);
    for (int i = 0; i < zn; ++i) depth[i] = static_cast<std::uint16_t>(99 + i % 3);
    check(horizontal, horizontal);

    for (bool mixed : {false, true}) {
        for (int i = 0; i < zn; ++i)
            depth[i] = static_cast<std::uint16_t>(mixed ? 94 + (i * 7) % 15 : 65535);
        for (int i = 0; i < an; ++i)
            alpha[i] = static_cast<std::uint16_t>(mixed ? (i * 53) % 193 : 128);
        for (int dx = 0; dx <= 8; ++dx) {
            for (int dy = -8; dy <= 8; ++dy) {
                int const x = (8 - dx) / 2, y = 4 - dy / 2;
                for (int dz = -10; dz <= 10; ++dz) {
                    Line const line{{x, y, 100}, {x + dx, y + dy, 100 + dz}};
                    check(line, line);
                    if (dx) check({line.to, line.from}, line);
                }
            }
        }
    }

    // Clipped depths use truncated distances from the opposite original endpoints.
    alpha.fill(128);
    for (int limit = 94; limit <= 108; ++limit) {
        depth.fill(static_cast<std::uint16_t>(limit));
        check({{-4, 4, 90}, {6, 4, 105}}, Line{{0, 4, 96}, {6, 4, 105}});
        check({{2, 4, 106}, {12, 4, 91}}, Line{{2, 4, 106}, {8, 4, 97}});
        check({{-4, 4, 94}, {12, 4, 106}}, Line{{0, 4, 97}, {8, 4, 103}});
        check({{4, -4, 108}, {4, 12, 92}}, Line{{4, 0, 104}, {4, 8, 96}});
        check({{13, 9, 111}, {-3, 1, 92}}, Line{{0, 2, 96}, {8, 6, 105}});
        check({{-2, 7, 108}, {10, 1, 92}}, Line{{0, 6, 105}, {8, 2, 95}});
    }
    depth.fill(65535);
    check({{-6, 0, 100}, {-4, 8, 101}}, std::nullopt);
    check({{0, 12, 100}, {8, 14, 97}}, std::nullopt);
    check(horizontal, horizontal, {15, 15, 15}, 0.5f);
}

void ParallelBlitQueueBitExact() {
    constexpr int pitch = 96, height = 288, w = 49, rows = 147, src_pitch = w + 7;
    constexpr int zp = 103, ap = 109, zn = zp * (height + 3), an = ap * (height + 1);
    constexpr int z_origin = zn - 123 * zp - 37, a_origin = an - 114 * ap - 25;
    constexpr std::size_t z_bytes = zn * sizeof(std::uint16_t), a_bytes = an * sizeof(std::uint16_t);
    std::vector<std::uint16_t> pixels(pitch * height), depth(zn), alpha(an), palette(65536);
    std::array<std::uint16_t, 256> lut{};
    for (int i = 0; i < pitch * height; ++i) pixels[i] = static_cast<std::uint16_t>(i * 383 + 47);
    for (int i = 0; i < zn; ++i) depth[i] = static_cast<std::uint16_t>(i % 7 ? 39000 : 50);
    for (int i = 0; i < an; ++i) alpha[i] = static_cast<std::uint16_t>((i * 61) & 255);
    for (int i = 0; i < 65536; ++i) palette[i] = static_cast<std::uint16_t>(i * 137 + 83);
    for (int i = 0; i < 256; ++i) lut[i] = static_cast<std::uint16_t>(((i * 19) & 255) << 8);
    auto expected = pixels, expected_z = depth, reference_alpha = alpha;
    auto const ref_end = reinterpret_cast<std::uintptr_t>(expected_z.data() + zn);
    auto const ref_a_end = reinterpret_cast<std::uintptr_t>(reference_alpha.data() + an);
    auto const *xlat = palette.data(), *alut = lut.data();
    std::vector<signed char> shape(rows * src_pitch);
    for (int i = 0; i < rows * src_pitch; ++i) shape[i] = static_cast<signed char>((i * 39) % 97 - 48);
    std::vector<unsigned char> bit(rows * src_pitch), encoded;
    std::vector<std::size_t> offsets;
    for (int y = 0; y < rows + 9; ++y) {
        offsets.push_back(encoded.size());
        encoded.insert(encoded.end(), {0, 0});
        for (int x = 0; x < src_pitch;) {
            if ((x + y) % 17 == 0) {
                int const run = std::min(2 + y % 6, src_pitch - x);
                encoded.push_back(0);
                encoded.push_back(static_cast<unsigned char>(run));
                x += run;
            } else {
                encoded.push_back(static_cast<unsigned char>(1 + (x * 53 + y * 41) % 255));
                ++x;
            }
        }
        auto const len = static_cast<std::uint16_t>(encoded.size() - offsets.back());
        std::memcpy(encoded.data() + offsets.back(), &len, sizeof(len));
    }
    ParallelBlitQueue queue;
    auto *base = reinterpret_cast<unsigned char *>(pixels.data());
    queue.BeginPass(base, height, pitch * 2);
    static_assert(static_cast<int>(BlitOp::RleTransLucent25AlphaZRead) + 1 == 29);
    auto percentage = [](int pct, auto draw) {
        if (pct == 75) draw.template operator()<75>();
        if (pct == 50) draw.template operator()<50>();
        if (pct == 25) draw.template operator()<25>();
    };
    for (int i = 0; i < 58; ++i) {
        int const mode = (i * 13) % 29;
        int const x = 3 + (i * 11) % 36, y = (i * 37) % 137;
        int const start = i % 9, skip = i % 6;
        bool const rle = mode >= 10;
        int const pct = mode >= 26 ? 75 - 25 * (mode - 26)
            : mode >= 21 && mode <= 23 ? 75 - 25 * (mode - 21)
            : mode >= 17 && mode <= 19 ? 75 - 25 * (mode - 17)
            : mode >= 12 && mode <= 14 ? 75 - 25 * (mode - 12)
            : mode >= 7 && mode <= 9 ? 75 - 25 * (mode - 7) : 0;
        BlitCmd cmd;
        cmd.op = static_cast<BlitOp>(mode);
        cmd.y0 = y;
        cmd.height = rows;
        cmd.width = w;
        cmd.leadskip = rle ? skip : 0;
        cmd.dbuffer = base + 2 * (y * pitch + x);
        cmd.dstride = pitch * 2;
        cmd.xlat = xlat;
        cmd.aLUT = alut;
        cmd.mask = pct == 0 || pct == 50 ? 0x7BEF : 0x39E7;
        cmd.tint = i < 29 ? 0x8421 : 0;
        cmd.use_z = (mode >= 3 && mode <= 9) || (mode >= 15 && mode <= 19) || mode >= 24;
        cmd.use_alpha = (mode >= 5 && mode <= 9) || mode >= 20;
        cmd.shaped = rle && cmd.use_z && i < 29;
        cmd.z_pitch = zp;
        cmd.a_pitch = ap;
        cmd.zb = depth.data() + (z_origin + y * zp + x) % zn;
        cmd.ab = alpha.data() + (a_origin + y * ap + x) % an;
        cmd.z_end = reinterpret_cast<std::uintptr_t>(depth.data() + zn);
        cmd.a_end = reinterpret_cast<std::uintptr_t>(alpha.data() + an);
        cmd.z_size = z_bytes;
        cmd.a_size = a_bytes;
        cmd.zs = shape.data();
        cmd.z_shapew = src_pitch;
        cmd.current_z = 30000 - i * 73;
        cmd.z_frac = i % 7;
        cmd.z_den = 3;
        cmd.z_num = 7;
        cmd.z_inc = (i & 1) ? 2 : -1;
        if (rle) {
            cmd.sbuffer = encoded.data() + offsets[start];
            Require(queue.EnqueueRle(cmd), "queue rejected a valid RLE sprite");
        } else {
            for (int j = 0; j < rows * src_pitch; ++j)
                bit[j] = static_cast<unsigned char>((j + i) % 9 ? (17 * j + 37 * i) % 255 + 1 : 0);
            Require(queue.EnqueueBit(cmd, bit.data(), src_pitch), "queue rejected a valid Bit sprite");
        }
        for (int row = 0; row < rows; ++row) {
            auto *d = expected.data() + (y + row) * pitch + x;
            auto const *s = rle ? encoded.data() + offsets[start + row] + 2 : bit.data() + row * src_pitch;
            auto *z = expected_z.data() + (z_origin + (y + row) * zp + x) % zn;
            auto *a = reference_alpha.data() + (a_origin + (y + row) * ap + x) % an;
            auto const *zs = shape.data() + (cmd.shaped ? row * src_pitch : 0);
            int const depth_at_row = cmd.current_z + (cmd.shaped ? 0 : (i % 7 + row * 3) / 7 * cmd.z_inc);
            auto const m = cmd.mask;
            switch (mode) {
            case 0: FastBlitPlainXlat16(d, s, w, xlat); break;
            case 1: FastBlitTransXlat16(d, s, w, xlat); break;
            case 2: FastBlitTransDarken16(d, s, w, m); break;
            case 3: FastBlitTransXlatZRead16(d, s, w, depth_at_row, z, ref_end, z_bytes, xlat); break;
            case 4: FastBlitTransDarkenZRead16(d, s, w, depth_at_row, z, ref_end, z_bytes, m); break;
            case 5:
                FastBlitTransXlatAlphaZRead16(d, s, w, depth_at_row, z, a, ref_end, z_bytes,
                                              ref_a_end, a_bytes, xlat, alut, cmd.tint);
                break;
            case 6:
                FastBlitTransXlatAlphaZReadWrite16(d, s, w, depth_at_row, z, a, ref_end, z_bytes,
                                                   ref_a_end, a_bytes, xlat, alut);
                break;
            case 7: case 8: case 9:
                percentage(pct, [&]<int P>() {
                    FastBlitTransLucentAlphaZRead16<P>(d, s, w, depth_at_row, z, a, ref_end, z_bytes,
                                                       ref_a_end, a_bytes, xlat, alut, m);
                });
                break;
            case 10: FastRLEBlitTransXlat16(d, s, w, skip, xlat); break;
            case 11: FastRLEBlitTransDarken16(d, s, w, skip, m); break;
            case 12: case 13: case 14:
                percentage(pct, [&]<int P>() { FastRLEBlitTransLucent16<P>(d, s, w, skip, xlat, m); });
                break;
            case 15: FastRLEBlitTransXlatZRead16(d, s, w, skip, depth_at_row, z, ref_end, z_bytes, zs, xlat); break;
            case 16: FastRLEBlitTransDarkenZRead16(d, s, w, skip, depth_at_row, z, ref_end, z_bytes, zs, m); break;
            case 17: case 18: case 19:
                percentage(pct, [&]<int P>() {
                    FastRLEBlitTransLucentZRead16<P>(d, s, w, skip, depth_at_row, z, ref_end, z_bytes, zs, xlat, m);
                });
                break;
            case 20: FastRLEBlitTransXlatAlpha16(d, s, w, skip, a, ref_a_end, a_bytes, xlat, alut); break;
            case 21: case 22: case 23:
                percentage(pct, [&]<int P>() {
                    FastRLEBlitTransLucentAlpha16<P>(d, s, w, skip, a, ref_a_end, a_bytes, xlat, alut, m);
                });
                break;
            case 24:
                FastRLEBlitTransXlatAlphaZRead16(d, s, w, skip, depth_at_row, z, a, ref_end, z_bytes,
                                                 ref_a_end, a_bytes, zs, xlat, alut, cmd.tint);
                break;
            case 25:
                FastRLEBlitTransXlatAlphaZReadWrite16(d, s, w, skip, depth_at_row, z, a, ref_end, z_bytes,
                                                      ref_a_end, a_bytes, zs, xlat, alut, cmd.tint);
                break;
            case 26: case 27: case 28:
                percentage(pct, [&]<int P>() {
                    FastRLEBlitTransLucentAlphaZRead16<P>(d, s, w, skip, depth_at_row, z, a, ref_end, z_bytes,
                                                          ref_a_end, a_bytes, zs, xlat, alut, m);
                });
                break;
            }
        }
        std::fill(bit.begin(), bit.end(), 0);
    }
    Require(queue.HasPending() && pixels != expected && depth != expected_z, "overlapping batch drew before flush");
    int bands = 0;
    MTRuntime::Configure(4, true, false);
    queue.Flush(4, [&](int n, auto work) {
        bands = n;
        MTRuntime::Parallel_For(n, 1, [&](int b, int e, int) { work(b, e); });
    });
    MTRuntime::Shutdown();
    Require(bands == 8 && !queue.HasPending() && queue.Active(), "queue did not dispatch eight bands and reset");
    Require(pixels == expected, "band replay changed pixels or row padding");
    Require(depth == expected_z && alpha == reference_alpha, "band replay changed wrapped Z or A data");
    queue.EndPass();
}

void BlitQueueTrimAndBands(bool known_bounds) {
    constexpr int height = 2160, pitch = 96, width = 67, rows = 137, src_pitch = width + 7;
    constexpr int zp = 103, ap = 109, zn = zp * height, an = ap * height;
    // After three skipped rows the first horizontal crop wraps Z by six words and alpha by four.
    int const first_top = known_bounds ? 3 : 0;
    int const z_origin = known_bounds ? zn - first_top * zp - 5 : zn - 19 * zp - 33;
    int const a_origin = known_bounds ? an - first_top * ap - 7 : an - 23 * ap - 45;
    int const left = known_bounds ? 9 : 0, right = known_bounds ? width - 5 : width;
    std::vector<std::uint16_t> pixels(height * pitch, 0xBEEF), depth(zn), alpha(an), palette(65536);
    std::array<std::uint16_t, 256> lut{};
    for (int i = 0; i < zn; ++i) depth[i] = static_cast<std::uint16_t>(i % 7 ? 31000 : 25000);
    for (int i = 0; i < an; ++i) alpha[i] = static_cast<std::uint16_t>((i * 53) & 255);
    for (int i = 0; i < 65536; ++i) palette[i] = static_cast<std::uint16_t>(i * 37 + 3);
    for (int i = 0; i < 256; ++i) lut[i] = static_cast<std::uint16_t>(i << 8);
    auto expected = pixels, expected_z = depth;
    auto const initial_a = alpha;
    std::vector<std::uint8_t> src(rows * src_pitch, 0xEF);
    auto *base = reinterpret_cast<unsigned char *>(pixels.data());
    ParallelBlitQueue queue;
    queue.BeginPass(base, height, pitch * 2);
    BlitCmd cmd;
    cmd.width = width;
    cmd.height = rows;
    cmd.dstride = pitch * 2;
    cmd.use_z = cmd.use_alpha = true;
    cmd.z_pitch = zp;
    cmd.a_pitch = ap;
    cmd.z_end = reinterpret_cast<std::uintptr_t>(depth.data() + zn);
    cmd.a_end = reinterpret_cast<std::uintptr_t>(alpha.data() + an);
    cmd.z_size = zn * sizeof(std::uint16_t);
    cmd.a_size = an * sizeof(std::uint16_t);
    cmd.xlat = palette.data();
    cmd.aLUT = lut.data();
    cmd.z_den = 3;
    cmd.z_num = 7;
    for (int i = 0; i < 120; ++i) {
        int const position = (37 * i) % 120;
        int const y = 17 * position, x = 2 + (11 * i) % 21;
        int const top = position == 0 ? first_top : (position == 1 ? 16 : 3 + i % 9);
        int const bottom = position == 119 ? rows : (position == 1 ? 17 : rows - 2 - i % 7);
        bool const write = i % 3 == 0;
        cmd.op = write ? BlitOp::BitTransXlatAlphaZReadWrite : BlitOp::BitTransXlatAlphaZRead;
        cmd.y0 = y;
        cmd.dbuffer = base + 2 * (y * pitch + x);
        cmd.zb = depth.data() + (z_origin + y * zp + x) % zn;
        cmd.ab = alpha.data() + (a_origin + y * ap + x) % an;
        cmd.current_z = 30000 - 17 * i;
        cmd.z_frac = i % 7;
        cmd.z_inc = (i & 1) ? 2 : -1;
        for (int r = 0; r < rows; ++r) {
            int const z = cmd.current_z + (cmd.z_frac + r * cmd.z_den) / cmd.z_num * cmd.z_inc;
            for (int c = 0; c < width; ++c) {
                auto &v = src[r * src_pitch + c];
                v = r < top || r >= bottom || c < left || c >= right || r == 56 || (r + c + i) % 9 == 0
                    ? 0 : static_cast<std::uint8_t>(1 + (r * 31 + c * 11 + i * 5) % 255);
                int const zi = (z_origin + (y + r) * zp + x + c) % zn;
                if (!v || z >= expected_z[zi]) continue;
                int const ai = (a_origin + (y + r) * ap + x + c) % an;
                expected[(y + r) * pitch + x + c] = palette[lut[initial_a[ai]] | v];
                if (write) expected_z[zi] = static_cast<std::uint16_t>(z);
            }
        }
        BoxRect const bounds{left, top, right - left, bottom - top};
        Require(queue.EnqueueBit(cmd, src.data(), src_pitch, known_bounds ? &bounds : nullptr),
                "queue rejected an overlapping trimmed sprite");
    }
    std::fill(src.begin(), src.end(), 0);
    Require(queue.EnqueueBit(cmd, src.data(), src_pitch) && queue.HasPending(), "blank sprite disturbed the batch");
    int bands = 0;
    MTRuntime::Configure(4, true, false);
    queue.Flush(4, [&](int n, auto work) {
        bands = n;
        MTRuntime::Parallel_For(n, 1, [&](int first, int last, int) { work(first, last); });
    });
    MTRuntime::Shutdown();
    Require(bands == 64 && !queue.HasPending(), "2160-row batch did not dispatch and clear all 64 bands");
    Require(pixels == expected, "trim or band ordering changed pixels, padding or alpha alignment");
    Require(depth == expected_z && alpha == initial_a, "trim or band replay changed Z/A ring alignment");
    queue.EndPass();
}

void SmartHuntTrampolineTest() {
    auto target = [](std::uint32_t start, const auto &code, unsigned next) {
        std::uint32_t disp;
        std::memcpy(&disp, code.data() + next - 4u, sizeof(disp));
        return start + next + disp;
    };
    constexpr std::uint32_t land_site = 0x006F7D55u, pass = 0x006F7D88u, fail = 0x006F894Fu, check = 0x12345678u;
    constexpr std::array<std::uint8_t, 20> land_bytes{
        0x56, 0x57, 0xE8, 0x1C, 0xD9, 0xC4, 0x11, 0x84, 0xC0, 0x0F, 0x84, 0xEB, 0x0B, 0, 0, 0xE9, 0x1F, 0, 0, 0
    };
    static_assert(pass - land_site == 51u && land_bytes.size() <= pass - land_site);
    auto const land = LandTargeting2Trampoline(land_site, pass, fail, check);
    Require(land == land_bytes, "LandTargeting=2 trampoline bytes differ");
    Require(target(land_site, land, 7) == check && target(land_site, land, 15) == fail
            && target(land_site, land, 20) == pass, "LandTargeting=2 check or branch target differs");

    constexpr std::uint32_t hunt_site = 0x004D54EEu, resume = 0x004D5582u, handler = 0x00123456u;
    constexpr std::array<std::uint8_t, 11> hunt_bytes{0x56, 0xE8, 0x62, 0xDF, 0xC4, 0xFF, 0xE9, 0x89, 0, 0, 0};
    static_assert(resume - hunt_site == 148u && hunt_bytes.size() <= resume - hunt_site);
    auto const hunt = HuntNoTargetTrampoline(hunt_site, resume, handler);
    Require(hunt == hunt_bytes, "Hunt no-target trampoline bytes differ");
    Require(target(hunt_site, hunt, 6) == handler && target(hunt_site, hunt, 11) == resume,
            "Hunt no-target handler or resume target differs");
}

void WakeThrottleTest() {
    Require(PluginSettings{}.wake_throttle == 1 && RetailPaths{}.wake_throttle == 1, "smart wakes not the default");
    static_assert(sizeof(WakeParticle) == 16 && sizeof(FastWakePool) <= 32 && FastWakePool::Capacity == 16384u);
    FastWakePool pool;
    Require(pool.Empty() && !pool.Count() && pool.LastFrame() == -1, "cold wake pool retained particles");
    for (int i = 0; i < 2000; ++i) pool.Push(256, 512, 0, 100);
    Require(pool.Count() == 2000 && pool.LastFrame() == 100, "same-frame or same-cell wakes were dropped");
    pool.Clear();
    Require(pool.Empty() && pool.LastFrame() == -1, "cleared wake pool retained its frame");
    constexpr int end = FastWakePool::Capacity + 7;
    for (int i = 0; i < end; ++i) pool.Push(i, i + 1, -i, i);
    Require(pool.Count() == FastWakePool::Capacity && pool.LastFrame() == end - 1, "wake ring capacity differs");
    auto check_tail = [&](int first) {
        int i = first;
        pool.ForEach([&](const WakeParticle &w) {
            Require(w.x == i && w.y == i + 1 && w.z == -i && w.spawn_frame == i, "wake ring lost FIFO order");
            ++i;
        });
        Require(i == end && pool.Count() == static_cast<unsigned>(end - first), "wake ring lost live particles");
    };
    check_tail(7);
    pool.PruneExpired(end - 1, 10);
    check_tail(end - 10);
    pool.PruneExpired(end + 8, 10);
    check_tail(end - 1);
    pool.PruneExpired(end + 9, 10);
    Require(pool.Empty(), "last wake survived its duration");
    pool.Push(1, 2, 3, 100);
    pool.Push(4, 5, 6, 90);
    Require(pool.Count() == 1 && pool.LastFrame() == 90, "spawn rollback retained old wakes");
    pool.ForEach([](const WakeParticle &w) {
        Require(w.x == 4 && w.y == 5 && w.z == 6 && w.spawn_frame == 90, "rollback discarded the new wake");
    });
    pool.PruneExpired(95, 10);
    Require(pool.Count() == 1 && pool.LastFrame() == 95, "draw advanced a wake past its lifetime");
    pool.PruneExpired(94, 10);
    Require(pool.Empty(), "draw rollback retained wakes");
    pool.Push(1, 2, 3, 100);
    pool.PruneExpired(100, 0);
    Require(pool.Empty(), "zero duration retained wakes");

    constexpr int stages[][10] = {{0, 0, 1, 2, 3, 4, 5, 6, 7, 8},
                                  {0, 0, 1, 1, 2, 2, 3, 3, 4, 4},
                                  {0, 0, 0, 1, 1, 1, 2, 2, 2, 3}};
    constexpr int durations[] = {5, 8, 12};
    for (int rate : {1, 2, 3}) {
        for (int elapsed = 0; elapsed < 10; ++elapsed)
            Require(WakeStageAt(elapsed, rate) == stages[rate - 1][elapsed], "wake stage timing differs");
        int const duration = WakeDurationFrames(4, rate);
        Require(duration == durations[rate - 1] && WakeStageAt(duration - 1, rate) == 3
                && WakeStageAt(duration, rate) == 4, "wake duration missed the final stage boundary");
    }
    Require(WakeDurationFrames(0, 1) == 0 && WakeDurationFrames(-1, 3) == 0 && WakeDurationFrames(1, 0) == 2
            && WakeStageAt(-1, 1) == 0 && WakeStageAt(2, 0) == 1, "wake timing edge cases differ");
    constexpr int base_flags = 0x2E00;
    constexpr int fade[] = {0, 0, 0, 2, 2, 4, 4, 6, 6, 6};
    for (int i = 0; i < 10; ++i) {
        Require(WakeTranslucencyFlags(i, 10, true, 75, true) == (base_flags | fade[i]),
                "wake fade crossed a strict 20/40/60 percent boundary");
        Require(WakeTranslucencyFlags(i, 10, true, 75, false) == base_flags, "low detail allowed wake fading");
    }
    for (int pct : {0, 25, 50, 75, 100}) {
        int const bits = pct == 100 ? 0 : pct / 25 * 2;
        Require(WakeTranslucencyFlags(9, 10, false, pct, true) == (base_flags | bits)
                && WakeTranslucencyFlags(9, 10, false, pct, false) == base_flags, "fixed wake translucency differs");
    }
    Require(WakeTranslucencyFlags(INT32_MAX / 2, INT32_MAX, true, 0, true) == (base_flags | 4),
            "large wake frame counts overflowed fade thresholds");

    Require(WakePhaseDue(17, 0x20u, 0), "invalid wake interval did not fall back to one frame");
    Require(WakePhaseDue(39, 16u, 40) && !WakePhaseDue(0, 16u, 40) && WakePhaseDue(14, 32u, 40),
            "wake phase lost unit alignment or 32-bit wrap");
    for (int interval : {8, 10, 40}) {
        std::array<int, 80> due{};
        for (unsigned unit = 1; unit <= 2000; ++unit) {
            int appearances = 0, last = -1;
            for (int frame = 0; frame < 80; ++frame) {
                if (!WakePhaseDue(frame, unit * 16u, interval)) continue;
                Require(last == -1 || frame - last == interval, "wake cadence changed between spawns");
                last = frame;
                ++due[frame];
                ++appearances;
            }
            Require(appearances == 80 / interval, "staggering changed the per-unit wake rate");
        }
        Require(std::ranges::min(due) >= 1600 / interval && std::ranges::max(due) <= 2400 / interval,
                "wake phases left a gap or synchronized burst");
    }
    int px = 0, py = 0;
    auto visible = [&](int tx, int ty, int z_px = 0) {
        return WakeProjectToScreen(10 * 256, 2 * 256, z_px, tx, ty, 320, 200, px, py);
    };
    Require(visible(80, 80) && px == 160 && py == 100 && visible(80, 80, 25) && px == 160 && py == 75,
            "wake projection lost a tactical offset or pixel height");
    Require(WakeProjectToScreen(255, 512, -12, 0, 0, 320, 200, px, py) && px == -30 && py == 56,
            "wake projection rounded a partial cell or ignored signed height");
    Require(visible(360, 270) && px == -120 && py == -90 && visible(-200, -110) && px == 440 && py == 290,
            "padded viewport excluded a visible wake");
    Require(!visible(361, 270) && !visible(360, 271) && !visible(-201, -110) && !visible(-200, -111),
            "wake survived beyond the padded viewport");
    Require(visible(0, 165, 105) && !visible(0, 166, 105) && visible(0, -215, 105)
            && !visible(0, -215, 0) && !visible(0, -110, -1), "wake height projection differs");
    Require(!WakeProjectToScreen(0, 0, 0, 0, 0, 0, 480, px, py)
            && !WakeProjectToScreen(0, 0, 0, 0, 0, 640, -1, px, py), "uninitialized viewport accepted a wake");

    constexpr std::uint32_t site = 0x0069FE4Au, resume = 0x0069FEF0u, target = 0x00123456u;
    for (std::uint8_t interval : {8u, 10u}) {
        auto const code = WakeTrampoline(site, resume, target, interval);
        std::uint32_t call_disp, jump_disp;
        std::memcpy(&call_disp, code.data() + 4, 4);
        std::memcpy(&jump_disp, code.data() + 9, 4);
        Require(code.size() == 13 && code[0] == 0x56 && code[1] == 0x6A && code[2] == interval
                && code[3] == 0xE8 && site + 8u + call_disp == target && code[8] == 0xE9
                && site + 13u + jump_disp == resume, "wake trampoline changed arguments or control flow");
    }
}

void FxOverdrawLimits() {
    FxOverdrawLimiter limiter;
    limiter.BeginFrame();
    for (int i = 0; i < 6; ++i)
        Require(!limiter.ShouldSkip(0x1000, 0x2000, 12, 20), "FX limiter suppressed an allowed layer");
    Require(limiter.ShouldSkip(0x1000, 0x2000, 12, 20)
            && limiter.ShouldSkip(0x1000, 0x2000, 15, 23), "FX limiter missed the seventh layer or its tile");
    Require(!limiter.ShouldSkip(0x1000, 0x2000, 16, 20) && !limiter.ShouldSkip(0x1000, 0x2000, 12, 24)
            && !limiter.ShouldSkip(0x1001, 0x2000, 12, 20) && !limiter.ShouldSkip(0x1000, 0x2001, 12, 20),
            "FX limiter merged distinct coordinates, sprites or palettes");
    limiter.BeginFrame();
    Require(!limiter.ShouldSkip(0x1000, 0x2000, 12, 20, 1)
            && limiter.ShouldSkip(0x1000, 0x2000, 12, 20, 1), "FX frame reset or custom limit failed");
    Require(!limiter.ShouldSkip(5, 6, -1, -1, 1) && limiter.ShouldSkip(5, 6, -4, -4, 1)
            && !limiter.ShouldSkip(5, 6, 0, 0, 1), "FX negative tile boundary mismatch");
    limiter.BeginFrame();
    for (unsigned i = 0; i < 8192; ++i)
        Require(!limiter.ShouldSkip(i, 7, 8, 9, 1), "FX table collision suppressed an unseen sprite");
}

void RadarDirtyCells() {
    RadarDirtyDeduper radar;
    std::uint32_t vec[6]{};
    int count = 0;
    constexpr std::uint32_t a = 0x00010003u, b = 0x00030001u, c = 0x01FF01FFu;
    auto add = [&](std::uint32_t cell, int cap = 6, std::uintptr_t owner = 1) {
        return radar.TryAdd(owner, vec, count, cap, cell);
    };
    Require(radar.TryAdd(1, nullptr, count, 0, a) == -1 && count == 0, "empty radar vector skipped allocation");
    Require(add(a) == 2 && count == 1 && vec[0] == a && add(a) == 1 && count == 1,
            "duplicate radar cell appended");
    Require(add(b) == 2 && count == 2 && vec[1] == b && add(a, 2) == 1 && add(c, 2) == -1
            && count == 2 && vec[2] == 0, "radar capacity or duplicate at capacity mishandled");
    vec[count++] = c;
    Require(add(c) == 1 && add(b) == 1 && count == 3, "radar lost retail insertion after capacity growth");
    count = 1;
    Require(add(a) == 1 && add(c) == 2 && count == 2 && vec[1] == c, "radar stack shrink retained stale cells");
    count = 0;
    Require(add(c) == 2 && vec[0] == c && count == 1, "radar clear retained a stale stamp");
    vec[0] = a;
    Require(add(a, 6, 2) == 1 && add(c, 6, 2) == 2 && count == 2, "radar instance change lost stack state");
    for (auto invalid : {0x00000200u, 0x02000000u, 0xFFFF0000u, 0x0000FFFFu}) {
        Require(add(invalid, 6, 2) == -1 && count == 2, "out-of-map radar cell bypassed retail handling");
    }
    for (unsigned i = 0; i < 65537u; ++i) {
        count = 0;
        Require(add(i & 511u) == 2 && count == 1, "radar generation wrap retained stale cells");
    }
}

void BlitQueueTargetIsolation() {
    ParallelBlitQueue queue;
    constexpr int height = 128, stride = 32;
    std::array<unsigned char, (height + 2) * stride> storage{};
    auto *base = storage.data() + stride;
    queue.BeginPass(base, height, stride, 0x12340000u);
    Require(queue.TargetSurface() == 0x12340000u, "queue lost the target surface");
    Require(queue.PointerInTarget(base) && queue.PointerInTarget(base + height * stride - 1),
            "queue excluded the first or last target byte");
    Require(!queue.PointerInTarget(base - 1) && !queue.PointerInTarget(base + height * stride),
            "queue accepted a byte outside the target");
    queue.EndPass();
    Require(queue.TargetSurface() == 0, "ended queue retained its target surface");
}

void BlitQueueScratchGrowth() {
    constexpr int width = 1024, height = 1024, stride = width * 2;
    std::vector<std::uint16_t> pixels(width * height, 0xBEEF);
    std::vector<unsigned char> source(width * height);
    std::array<std::uint16_t, 256> palette{};
    ParallelBlitQueue queue;
    BlitCmd cmd;
    cmd.op = BlitOp::BitTransXlat;
    cmd.width = width;
    cmd.height = height;
    cmd.dstride = stride;
    cmd.dbuffer = reinterpret_cast<unsigned char *>(pixels.data());
    cmd.xlat = palette.data();
    queue.BeginPass(cmd.dbuffer, height, stride);
    Require(queue.EnqueueBit(cmd, source.data(), width) && !queue.HasPending(), "all-zero sprite queued work");
    for (int block = 0; block < 16; ++block) {
        palette[block + 1] = static_cast<std::uint16_t>(0x7000 + block);
        for (int y = 0; y < height; ++y) source[y * width + block] = static_cast<unsigned char>(block + 1);
        Require(queue.EnqueueBit(cmd, source.data(), width), "scratch rejected a full MiB before 16 MiB");
        for (int y = 0; y < height; ++y) source[y * width + block] = 0;
    }
    cmd.height = cmd.width = 1;
    Require(queue.EnqueueBit(cmd, source.data(), 1) && queue.HasPending(), "empty sprite needed scratch at capacity");
    source[0] = 16;
    Require(!queue.EnqueueBit(cmd, source.data(), 1) && queue.HasPending(), "scratch accepted byte 16 MiB + 1");
    auto direct = cmd;
    direct.dbuffer += 2 * 17;
    direct.copied_bit = true;
    Require(queue.EnqueueDirectBit(direct, source.data(), 1) && queue.HasDirectBit(),
            "direct source required space in a full scratch buffer");
    source[0] = 7;
    auto serial = [](int count, auto work) { work(0, count); };
    queue.Flush(1, serial);
    Require(pixels[17] == palette[7] && !queue.HasDirectBit(), "direct source was copied or survived flush");
    source[0] = 16;
    for (int y = 0; y < height; ++y) {
        for (int block = 0; block < 16; ++block)
            Require(pixels[y * width + block] == palette[block + 1], "scratch growth lost earlier sprite pixels");
        Require(pixels[y * width + 16] == 0xBEEF, "scratch growth changed transparent pixels");
    }
    Require(queue.EnqueueBit(cmd, source.data(), 1), "flush did not reset scratch usage");
    queue.Flush(1, serial);
    Require(pixels[0] == palette[16] && pixels[1] == palette[2], "reused scratch replayed stale pixels");

    // Each 1 MiB sprite retains exactly 512 KiB, including its interior transparent rows.
    constexpr int top = 173, last = top + 511;
    cmd.width = width;
    cmd.height = height;
    source[0] = 0;
    source[top * width + 17] = 1;
    source[last * width + width - 1] = 2;
    for (int i = 0; i < 32; ++i)
        Require(queue.EnqueueBit(cmd, source.data(), width), "trimmed sprite used more than 512 KiB");
    cmd.height = cmd.width = 1;
    source[0] = 3;
    Require(!queue.EnqueueBit(cmd, source.data(), 1), "trimmed sprites used less than 16 MiB");
    queue.Flush(1, serial);
    Require(pixels[top * width + 17] == palette[1] && pixels[last * width + width - 1] == palette[2]
            && pixels[(top + 1) * width + 17] == 0xBEEF, "empty-row trim shifted the retained rows");

    constexpr BoxRect empty{}, outside{1, 0, 2, 1};
    Require(queue.EnqueueBit(cmd, source.data(), 1, &empty) && queue.EnqueueBit(cmd, source.data(), 1, &outside)
            && !queue.HasPending(), "empty or disjoint source bounds queued work");
    std::fill(source.begin(), source.end(), 0);
    cmd.op = BlitOp::BitPlainXlat;
    palette[0] = 0x1357;
    Require(queue.EnqueueBit(cmd, source.data(), 1, &empty) && queue.HasPending(), "plain zero pixel was cropped");
    queue.Flush(1, serial);
    Require(pixels[0] == palette[0], "plain translation ignored index zero with a known empty box");

    // Each clipped box retains exactly 512 x 512 bytes even when all its rows are zero.
    constexpr BoxRect crops[] = {{512, 512, 600, 600}, {-1, -1, 513, 513}};
    cmd.op = BlitOp::BitTransXlat;
    cmd.width = width;
    cmd.height = height;
    for (int i = 0; i < 64; ++i)
        Require(queue.EnqueueBit(cmd, source.data(), width, &crops[i % 2]), "known bounds exceeded cropped scratch");
    cmd.width = cmd.height = 1;
    source[0] = 1;
    Require(!queue.EnqueueBit(cmd, source.data(), 1) && queue.HasPending(), "known boxes were scanned or overtrimmed");
    queue.Flush(1, serial);
    Require(pixels[0] == palette[0], "cropped transparent scratch changed the destination");
    queue.EndPass();
}

void BlitQueueBounds() {
    ParallelBlitQueue queue;
    constexpr int w = 1024, h = 128, stride = w * 2;
    std::vector<std::uint16_t> pixels(w * h, 0xBEEF);
    auto *base = reinterpret_cast<unsigned char *>(pixels.data());
    int y = -1;
    Require(!queue.Active() && !queue.TargetContains(base, stride, 1, y), "inactive queue accepted a target");
    queue.BeginPass(base, h, stride);
    Require(queue.Active() && queue.Base() == base && queue.TargetContains(base, stride, h, y) && y == 0
            && queue.TargetContains(base + 17 * stride + 8, stride, h - 17, y) && y == 17,
            "queue rejected valid bounds or returned the wrong row");
    Require(!queue.TargetContains(base, 0, 1, y) && !queue.TargetContains(base, stride + 2, 1, y)
            && !queue.TargetContains(base, stride, 0, y) && !queue.TargetContains(base + stride, stride, h, y)
            && !queue.TargetContains(base + h * stride, stride, 1, y)
            && !queue.TargetContains(base, stride, INT32_MAX, y), "queue accepted an invalid target");
    std::array<unsigned char, w> row{};
    std::array<std::uint16_t, 256> palette{};
    palette[0] = 0x1357;
    BlitCmd cmd;
    cmd.height = h;
    cmd.width = w;
    cmd.dbuffer = base + 2;
    cmd.dstride = stride;
    cmd.xlat = palette.data();
    Require(!queue.EnqueueBit(cmd, row.data(), 0), "queue accepted a row that crosses a band boundary");
    cmd.dbuffer = base;
    for (int i = 0; i < 128; ++i)
        Require(queue.EnqueueBit(cmd, row.data(), 0), "queue rejected Bit data below the scratch limit");
    Require(!queue.EnqueueBit(cmd, row.data(), 0) && queue.HasPending() && pixels.front() == 0xBEEF,
            "scratch overflow discarded or executed the pending batch");
    queue.BeginPass(base, h, stride);
    Require(!queue.HasPending() && queue.EnqueueBit(cmd, row.data(), 0), "new pass retained a full scratch buffer");
    auto serial_only = [](int, auto) { Require(false, "serial batch started workers"); };
    queue.Flush(4, serial_only);
    Require(!queue.HasPending() && queue.Active() && pixels.front() == 0x1357 && pixels.back() == 0x1357,
            "small batch did not flush serially");
    cmd.width = 1;
    for (int workers : {1, 4}) {
        cmd.height = workers == 1 ? h : 63;
        for (int i = 0; i < 24; ++i) Require(queue.EnqueueBit(cmd, row.data(), 0), "serial enqueue failed");
        queue.Flush(workers, serial_only);
        Require(!queue.HasPending(), "serial flush retained commands");
    }
    std::uint16_t z = 65535, a = 0, lut = 0;
    cmd.op = BlitOp::BitTransXlatAlphaZReadWrite;
    cmd.height = h;
    cmd.use_alpha = cmd.use_z = true;
    cmd.zb = &z;
    cmd.ab = &a;
    cmd.z_end = reinterpret_cast<std::uintptr_t>(&z + 1);
    cmd.a_end = reinterpret_cast<std::uintptr_t>(&a + 1);
    cmd.z_size = cmd.a_size = 2;
    cmd.z_pitch = cmd.a_pitch = 1;
    cmd.aLUT = &lut;
    row[0] = 1;
    palette[1] = 0x2468;
    for (int i = 0; i < 24; ++i) {
        cmd.current_z = 100 - i;
        Require(queue.EnqueueBit(cmd, row.data(), 0), "wrapped depth enqueue failed");
    }
    queue.Flush(4, serial_only);
    Require(z == 77 && pixels[0] == 0x2468 && pixels[w] == 0x1357 && pixels[(h - 1) * w] == 0x1357,
            "overlapping depth rows lost submission order");
    queue.EndPass();
    Require(!queue.Active() && !queue.TargetContains(base, stride, 1, y), "ended queue retained its target");
}

void BulletVoxels() {
    BulletVoxelCache cache;
    BulletVoxelCache::Key key{};
    key.voxlib = 12;
    key.motlib = 34;
    key.frame = 5;
    key.matrix_words[11] = 0x7FC00001u;
    cache.SyncEpoch(10);
    Require(!cache.Find(key), "cold bullet cache hit");
    unsigned char pixels[]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    Require(cache.Store(key, -7, 3, pixels, 4, 3, 1, 1, 2, 2), "valid bullet crop rejected");
    pixels[5] = 0;
    cache.SyncEpoch(10);
    auto const *hit = cache.Find(key);
    Require(hit && hit->point_x == -7 && hit->point_y == 3 && hit->width == 2 && hit->height == 2
            && hit->pixels == std::vector<unsigned char>{5, 6, 9, 10}, "bullet crop or origin mismatch");
    auto changed = key;
    ++changed.matrix_words[11];
    Require(!cache.Find(changed), "distinct NaN payloads shared a pose");
    changed = key;
    changed.light_words[2] = 0x80000000u;
    Require(!cache.Find(changed), "signed light zero shared a pose");
    changed = key;
    ++changed.cam_hash;
    Require(!cache.Find(changed), "camera change shared a pose");
    changed = key;
    ++changed.frame;
    Require(!cache.Find(changed), "frame change shared a pose");
    Require(!cache.Store(key, 0, 0, pixels, 4, 3, -1, 0, 1, 1)
            && !cache.Store(key, 0, 0, pixels, 4, 3, 3, 2, 2, 1)
            && !cache.Store(key, 0, 0, pixels, 4, 3, 0, 2, 1, 2)
            && !cache.Store(key, 0, 0, pixels, 257, 256, 0, 0, 257, 256)
            && cache.Find(key), "invalid crop changed cache");
    cache.SyncEpoch(11);
    Require(!cache.Find(key), "stale bullet after epoch change");
    cache.SyncEpoch(10);
    Require(!cache.Find(key), "epoch rollback restored stale bullet");
}

void ArcingBallistics() {
    constexpr int speed = 100, distance = 1024, cliff = 104;
    constexpr double gravity = 6.0, half_pi = 1.5707963267948966;
    for (int height : {2 * cliff, 0, -2 * cliff}) {
        double low_angle = 0.0;
        for (bool high_arc : {false, true}) {
            double angle = 0.0;
            Require(SolveProjectilePitchRad(high_arc, speed, distance, height, gravity, angle),
                    "reachable projectile pitch rejected");
            if (height > 0)
                Require(std::abs(angle - 0.785398) > 0.05, "uphill pitch stuck at 45 degrees");
            double const cosine = std::cos(angle);
            double const z = distance * std::tan(angle)
                - gravity * distance * distance / (2.0 * speed * speed * cosine * cosine);
            Require(std::abs(z - height) < 1e-5, "projectile pitch missed target height");
            if (high_arc) Require(angle > low_angle, "high pitch did not exceed low pitch");
            else low_angle = angle;
        }
    }
    double angle = 0.0;
    for (bool high_arc : {false, true}) {
        Require(!SolveProjectilePitchRad(high_arc, speed, 2048, 0, gravity, angle),
                "unreachable projectile pitch accepted");
        Require(SolveProjectilePitchRad(high_arc, speed, 0, cliff, gravity, angle) && angle == half_pi
                && SolveProjectilePitchRad(high_arc, speed, 0, -cliff, gravity, angle) && angle == -half_pi,
                "zero-distance pitch did not point vertically toward the target");
    }
    auto const horizontal = RadianToRetailDir(0.0);
    Require((horizontal == 0x4000 || horizontal == 0x3FFF) && RadianToRetailDir(half_pi) == 0,
            "retail pitch direction mismatch");

    auto impact = [](int dx, int dy, int dz, bool high_arc = false, double g = 6.0) {
        double vx = 0.0, vy = 0.0, vz = 0.0;
        Require(SolveArcingVelocity(dx, dy, dz, speed, g, high_arc, vx, vy, vz),
                "arcing velocity rejected");
        double px = 0.0, py = 0.0, pz = 0.0;
        for (int tick = 1; tick <= 256; ++tick) {
            // Ballistic_Move applies gravity before moving and reports integer coordinates.
            vz -= g;
            px += vx;
            py += vy;
            pz += vz;
            int const ix = static_cast<int>(px), iy = static_cast<int>(py), iz = static_cast<int>(pz);
            if (vz < 0.0 && iz <= dz) {
                Require(std::hypot(ix - dx, iy - dy) < 15.0, "arcing impact missed by 15 or more leptons");
                return tick;
            }
        }
        throw std::runtime_error("arcing projectile never reached target height while descending");
    };
    int const flat_ticks = impact(1024, 0, 0);
    impact(1024, 0, 20);
    for (int levels : {1, 2, 4, 6}) impact(1024, 0, levels * cliff);
    impact(512, 0, 416);
    Require(impact(1024, 0, 0, true) > flat_ticks, "Lobber did not take the higher arc");
    impact(768, 0, -2 * cliff);
    impact(1024, 768, 2 * cliff);
    impact(-1024, -768, 2 * cliff);
    impact(1024, -768, 2 * cliff);
    impact(1024, 0, 2 * cliff, false, 3.0);
}

void FastWalkMovement() {
    Require(ClampWalkStep(0, 18) == 0 && ClampWalkStep(17, 18) == 17 && ClampWalkStep(18, 18) == 18,
            "walk step changed within the remaining distance");
    Require(ClampWalkStep(19, 18) == 18 && ClampWalkStep(2000, 1) == 1 && ClampWalkStep(40, 0) == 40,
            "walk step must clamp only to a positive remaining distance");

    auto move = [](int base, int speed, int cur_speed, int target_x, int target_y) {
        int x = 10000, y = 10000;
        for (int tick = 1; tick <= 512; ++tick) {
            int const dx = target_x - x, dy = target_y - y;
            double const distance = std::hypot(dx, dy);
            int const dist = static_cast<int>(distance);
            if (dist <= WalkArrivalDistance(base, cur_speed, false)) return;

            // A unit starting at rest can reach full speed after the first arrival check.
            int const step = ClampWalkStep(speed, dist);
            Require(step > 0 && step <= dist, "walk step outside the remaining distance");
            x += static_cast<int>(std::lround(dx * step / distance));
            y += static_cast<int>(std::lround(dy * step / distance));
            Require(x <= target_x && y <= target_y, "walk step overshot the destination");
            Require(std::hypot(target_x - x, target_y - y) < distance, "walk step failed to approach the destination");
            cur_speed = speed;
        }
        throw std::runtime_error("walk did not arrive within 512 ticks");
    };

    for (int base : {16, 15}) {
        for (int speed = 0; speed <= 127; ++speed) {
            Require(WalkArrivalDistance(base, speed, false) == (speed <= base ? base : speed),
                    "walk arrival distance did not follow base distance and speed");
        }
        for (int speed : {128, 200, 500, 2000})
            Require(WalkArrivalDistance(base, speed, false) == 127, "walk arrival distance exceeded the cap");
        for (int speed : {1, 10, 16, 17, 34, 40, 80, 127, 200, 500, 2000}) {
            Require(WalkArrivalDistance(base, speed, true) == base, "EMP changed the vanilla arrival distance");
            for (int cur_speed : {speed, 0}) {
                move(base, speed, cur_speed, 10256, 10000);
                move(base, speed, cur_speed, 10256, 10256);
                move(base, speed, cur_speed, 10018, 10000);
            }
        }
    }
}

void IonBlasts() {
    IonBlastSpanCache cache;
    std::vector<signed char> src(512 * 256, 0), replacement(src);
    src[0] = 1;
    src[1] = 127;
    src[2] = -1;
    src[3] = 2;
    src[511] = src[512] = src.back() = 3;
    for (int i = 1024; i < 512 * 255; ++i) src[i] = static_cast<signed char>((i * 53 % 97) - 72);
    auto const &spans = cache.SpansFor(79, src.data());
    Require(spans.size() >= 5 && spans[0].y == 0 && spans[0].x0 == 0 && spans[0].x1 == 2
            && spans[1].x0 == 3 && spans[1].x1 == 4 && spans[2].x1 == 512
            && spans[3].y == 1 && spans[3].x0 == 0 && spans.back().y == 255 && spans.back().x1 == 512,
            "incorrect ion span boundaries");
    std::vector<int> dense, sparse;
    for (int i = 0; i < 512 * 256; ++i) if (src[i] > 0) dense.push_back(i);
    for (auto span : spans) {
        Require(span.x0 < span.x1 && span.x1 <= 512 && span.y < 256, "invalid ion span");
        int const row = span.y * 512;
        Require((!span.x0 || src[row + span.x0 - 1] <= 0)
                && (span.x1 == 512 || src[row + span.x1] <= 0), "nonmaximal ion span");
        for (int x = span.x0; x < span.x1; ++x) sparse.push_back(row + x);
    }
    Require(sparse == dense, "ion spans differ from dense scan");
    Require(cache.SpansFor(0, replacement.data()).empty() && !spans.empty(), "lifetimes shared ion spans");
    Require(cache.SpansFor(79, replacement.data()).empty(), "reallocated ion surface kept stale spans");
    Require(cache.SpansFor(-1, src.data()).empty() && cache.SpansFor(80, src.data()).empty()
            && cache.SpansFor(1, nullptr).empty(), "invalid ion source accepted");

    IonBlastDedupSet seen;
    seen.BeginFrame();
    Require(!seen.SeenOrInsert(7, 0, 16) && seen.SeenOrInsert(7, 15, 31)
            && !seen.SeenOrInsert(8, 0, 16) && !seen.SeenOrInsert(7, 16, 16)
            && !seen.SeenOrInsert(7, 0, 32) && !seen.SeenOrInsert(7, -1, 16)
            && seen.SeenOrInsert(7, -16, 16), "ion lifetime or tile mismatch");
    seen.BeginFrame();
    for (int i = 0; i < 256; ++i) Require(!seen.SeenOrInsert(7, i * 4096, 16), "ion collision lost a ripple");
    for (int i = 0; i < 256; ++i) Require(seen.SeenOrInsert(7, i * 4096, 16), "ion duplicate missed");
    Require(!seen.SeenOrInsert(8, 0, 16), "full ion table suppressed a unique ripple");
}

bool SameBox(const BoxRect &a, const BoxRect &b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

void VoxelSurfaceDirtyTrackerTest() {
    static_assert(sizeof(VoxelSurfaceDirtyTracker) <= (sizeof(void *) == 4 ? 32 : 40));
    VoxelSurfaceDirtyTracker dirty;
    unsigned char buf[80]{}, other[80]{};
    Require(!dirty.Matches(buf, 10, 8) && SameBox(dirty.DirtyBox(), {}), "cold voxel tracker was dirty");
    dirty.BeginZeroClear(buf, 10, 8);
    Require(dirty.Matches(buf, 10, 8) && !dirty.Matches(other, 10, 8) && !dirty.Matches(nullptr, 10, 8)
            && !dirty.Matches(buf, 9, 8) && !dirty.Matches(buf, 10, 7), "voxel tracker mixed surfaces or extents");
    Require(dirty.Contains(buf) && dirty.Contains(buf + 79) && !dirty.Contains(buf + 80)
            && !dirty.Contains(other), "voxel buffer range was not half-open");
    dirty.Expand(other, 10, 8, {0, 0, 10, 8});
    dirty.Expand(buf, 9, 8, {0, 0, 9, 8});
    dirty.Expand(buf, 10, 8, {2, 1, 0, 4});
    Require(dirty.x0 == 10 && dirty.y0 == 8 && !dirty.x1 && !dirty.y1 && SameBox(dirty.DirtyBox(), {}),
            "invalid draw changed a clean voxel surface");
    dirty.Expand(buf, 10, 8, {3, 2, 2, 1});
    dirty.Expand(buf, 10, 8, {5, 4, 3, 2});
    dirty.Expand(buf, 10, 8, {-10, 0, 2, 8});
    dirty.Invalidate(other);
    Require(SameBox(dirty.DirtyBox(), {3, 2, 5, 4}), "voxel union lost its tight half-open bounds");
    dirty.Expand(buf, 10, 8, {-2, 5, 3, 8});
    Require(SameBox(dirty.DirtyBox(), {0, 2, 8, 6}), "voxel union escaped the left or bottom edge");
    dirty.Expand(buf, 10, 8, {9, -3, 9, 6});
    Require(SameBox(dirty.DirtyBox(), {0, 0, 10, 8}), "voxel union escaped the top or right edge");
    dirty.Invalidate(buf);
    dirty.Expand(buf, 10, 8, {2, 2, 1, 1});
    Require(!dirty.valid && !dirty.Contains(buf) && SameBox(dirty.DirtyBox(), {}), "invalidated bounds revived");
    dirty.BeginZeroClear(other, 8, 10);
    Require(dirty.Matches(other, 8, 10) && SameBox(dirty.DirtyBox(), {}), "new clear retained old voxel bounds");
    dirty.Invalidate();
    Require(!dirty.valid, "global invalidation kept a voxel surface");
}

void VoxelDrawnBoundsTest() {
    constexpr unsigned char packed[] = {
        4, 0, 0, 10,
        7, 0, 0, 1, 7, 0, 8,
        10, 0, 0, 4, 1, 2, 3, 4, 0, 2,
        4, 0, 0, 10,
        8, 0, 0, 3, 5, 6, 0, 5,
        7, 0, 0, 8, 9, 0, 1,
        4, 0, 0, 10
    };
    VoxelPoseCache cache;
    std::array<unsigned char, 18 * 14> surface{};
    std::array<unsigned char, 256> palette{};
    for (int i = 0; i < 256; ++i) palette[i] = static_cast<unsigned char>(i);
    auto check = [&](BoxRect clip, int dx, int dy, BoxRect expected, bool success = true) {
        BoxRect drawn{7, 8, 9, 10};
        surface.fill(0xEE);
        Require(cache.TryBlit(surface.data(), 16, 14, 18, clip, {dx, dy, 10, 7}, packed,
                              packed + sizeof(packed), palette.data(), false, &drawn) == success,
                "unexpected voxel bounds draw result");
        Require(SameBox(drawn, expected), "voxel bounds included empty spans or lost a clip offset");
        VoxelPoseView view;
        view.decoded = packed;
        bool const acquired = cache.TryAcquireRemapped(16, 14, clip, {dx, dy, 10, 7}, packed,
            packed + sizeof(packed), palette.data(), 1, false, view);
        Require(acquired == (success && palette[9] != 0) && SameBox(view.drawn_box, acquired ? expected : BoxRect{})
                && bool(view.decoded) == (acquired && expected.Valid()), "voxel acquisition bounds or remap gate differ");
        if (!expected.Valid())
            Require(std::ranges::all_of(surface, [](auto v) { return v == 0xEE; }), "empty voxel wrote pixels");
    };
    for (bool zero_free : {true, false}) {
        cache.Reset();
        palette[9] = zero_free ? 9 : 0;
        check({2, 1, 14, 11}, 1, 2, {4, 4, 8, 5});
        Require(surface[8 * 18 + 11] == palette[9], "voxel bounds lost a literal translated to zero");
        check({4, 3, 5, 5}, -2, -1, {5, 4, 4, 3});
        check({4, 2, 2, 2}, -2, -1, {});
        check({1, 1, 12, 4}, 1, -2, {5, 1, 6, 4});
        check({1, 2, 14, 10}, 3, 1, {5, 4, 8, 5});
        check({2, 2, 3, 3}, 3, 1, {});
        check({-1, 0, 10, 7}, 0, 0, {}, false);
    }

    std::vector<unsigned char> wide{0, 0};
    for (int i = 0; i < 257; ++i) wide.insert(wide.end(), {0, 255});
    wide.push_back(17);
    auto const bytes = static_cast<std::uint16_t>(wide.size());
    std::memcpy(wide.data(), &bytes, sizeof(bytes));
    BoxRect drawn;
    Require(cache.TryBlit(surface.data(), 16, 14, 18, {2, 3, 6, 1}, {-65530, 0, 65536, 1},
                          wide.data(), wide.data() + wide.size(), palette.data(), false, &drawn)
            && SameBox(drawn, {7, 3, 1, 1}) && surface[3 * 18 + 7] == 17,
            "voxel bounds lost the wrapped exclusive end of a 65536-pixel row");
    cache.Reset();
    palette[9] = 9;
    VoxelPoseView view;
    Require(cache.TryAcquireRemapped(16, 14, {2, 3, 6, 1}, {-65530, 0, 65536, 1}, wide.data(),
                                     wide.data() + wide.size(), palette.data(), 2, false, view)
            && view.end_high == 65536 && SameBox(view.drawn_box, drawn) && view.decoded[65535] == 17,
            "acquisition lost the wrapped row end");
    constexpr BoxRect full{0, 0, 65536, 1};
    std::vector<unsigned char> row(full.width, 0xEE);
    Require(cache.TryBlit(row.data(), full.width, 1, full.width, full, full, wide.data(), wide.data() + wide.size(),
                          palette.data(), true, &drawn) && SameBox(drawn, {65535, 0, 1, 1})
            && row[65534] == 0xEE && row.back() == 17
            && cache.TryAcquireRemapped(full.width, 1, full, full, wide.data(), wide.data() + wide.size(),
                                        palette.data(), 2, true, view)
            && view.end_high == 65536 && SameBox(view.drawn_box, drawn), "uncropped bounds truncated the row end");

    constexpr BoxRect empty_row{0, 0, 10, 1};
    surface.fill(0xEE);
    Require(cache.TryBlit(surface.data(), 16, 14, 18, empty_row, empty_row, packed, packed + 4, palette.data(),
                          false, &drawn) && SameBox(drawn, {})
            && std::ranges::all_of(surface, [](auto v) { return v == 0xEE; })
            && cache.TryAcquireRemapped(16, 14, empty_row, empty_row, packed, packed + 4, palette.data(), 2, false, view)
            && !view.decoded && SameBox(view.drawn_box, {}), "fully transparent pose retained nonempty bounds");
}

void VoxelPinTest() {
    VoxelPoseCache cache;
    ParallelBlitQueue queue;
    // Five one-pixel rows in one aligned 16-byte block select the same set.
    alignas(16) unsigned char packed[][3] = {{3, 0, 11}, {3, 0, 12}, {3, 0, 13}, {3, 0, 14}, {3, 0, 15}};
    std::array<unsigned char, 256> remap{};
    std::array<std::uint16_t, 256> palette{};
    for (int i = 0; i < 256; ++i) {
        remap[i] = static_cast<unsigned char>(3 * i);
        palette[i] = static_cast<std::uint16_t>(0x7000 + i);
    }
    std::uint16_t pixels[4]{};
    auto *dst = reinterpret_cast<unsigned char *>(pixels);
    constexpr BoxRect unit{0, 0, 1, 1};
    auto acquire = [&](int i, bool pinned_active, VoxelPoseView &view) {
        return cache.TryAcquireRemapped(1, 1, unit, unit, packed[i], packed[i] + 3, remap.data(),
                                        queue.PassId(), pinned_active, view);
    };
    auto blit = [&](int i, bool pinned_active) {
        unsigned char pixel = 0;
        BoxRect drawn;
        Require(cache.TryBlit(&pixel, 1, 1, 1, unit, unit, packed[i], packed[i] + 3, remap.data(), pinned_active, &drawn)
                && SameBox(drawn, unit), "synchronous voxel lost its pixel bounds");
        return pixel;
    };
    auto const initial = queue.PassId();
    queue.BeginPass(dst, 1, sizeof(pixels));
    auto const first = queue.PassId();
    VoxelPoseView prior, extra;
    Require(first == initial + 1 && blit(0, false) == remap[11] && acquire(1, false, prior) && acquire(4, true, extra),
            "first voxel pass failed to populate colliding ways");
    queue.EndPass();
    queue.BeginPass(dst, 1, sizeof(pixels));
    BlitCmd cmd;
    cmd.op = BlitOp::BitTransXlat;
    cmd.width = cmd.height = 1;
    cmd.dstride = sizeof(pixels);
    cmd.xlat = palette.data();
    std::array<VoxelPoseView, 4> pinned{};
    for (int i = 0; i < 4; ++i) {
        auto &v = pinned[i];
        Require(acquire(i, queue.HasDirectBit(), v) && v.decoded && v.src_width == 1 && SameBox(v.drawn_box, unit),
                "four colliding poses could not coexist");
        cmd.dbuffer = dst + 2 * i;
        Require(queue.EnqueueDirectBit(cmd, v.decoded, v.src_width), "pinned pose could not be queued");
    }
    Require(queue.PassId() == first + 1 && pinned[1].decoded == prior.decoded, "pose hit did not renew its pin");
    auto intact = [&] {
        if (!queue.HasDirectBit() || !queue.HasPending()) return false;
        for (int i = 0; i < 4; ++i) {
            auto const &v = pinned[i];
            if (pixels[i] || v.decoded[0] != remap[11 + i] || v.row_x0[0] != 0 || v.row_x1[0] != 1) return false;
        }
        return true;
    };
    Require(!acquire(4, true, extra) && !extra.decoded && intact(), "fifth pose displaced a live pin or drew early");
    packed[0][2] = 77;
    Require(blit(0, true) == remap[11] && !acquire(4, true, extra) && intact(), "synchronous hit released a pin");
    Require(blit(4, true) == remap[15] && !acquire(4, true, extra) && intact(), "scratch blit replaced a queued pose");
    cache.Reset();
    Require(!acquire(0, true, extra) && blit(0, true) == remap[77] && intact(),
            "arena reset exposed a stale but still queued way");
    queue.Flush(1, [](int n, auto work) { work(0, n); });
    for (int i = 0; i < 4; ++i)
        Require(pixels[i] == palette[remap[11 + i]], "queued voxel replay read a replacement pose");
    Require(!queue.HasDirectBit() && acquire(4, false, extra) && extra.decoded && extra.decoded[0] == remap[15],
            "released ways could not be reused in the same pass");
    queue.EndPass();
}

void VoxelZeroBackingTest() {
    constexpr int w = 256, h = 256;
    constexpr BoxRect full{0, 0, w, h}, clear{97, 111, 62, 34};
    BoxRect rect;
    Require(BSurfaceFillClip(w, h, clear, full, rect) && SameBox(rect, clear),
            "two-argument fill lost the requested sub-rectangle");
    std::vector<unsigned char> backing(w * h);
    auto *buf = backing.data();
    VoxelSurfacePendingLayers layers;
    auto bootstrap = [&] {
        Require(FastFillRowsSerial(buf + rect.y * w + rect.x, w, rect.width, rect.height, 1, 0),
                "voxel sub-rectangle did not clear");
        if (BytesAreAllZero(buf, w * h)) layers.BeginZeroBacking(buf, w, h);
    };
    backing.back() = 1;
    bootstrap();
    Require(!layers.active && backing.back() == 1, "voxel bootstrap ignored a nonzero byte outside the clear");
    backing.back() = 0;
    backing[128 * w + 128] = 7;
    bootstrap();
    Require(layers.Matches(buf, w, h) && layers.backing_is_zero && !layers.deferred_zero && !layers.count,
            "zero backing required a full-surface clear");
    constexpr unsigned char pixel = 9;
    constexpr std::uint16_t left = 0, right = 1;
    constexpr BoxRect draw{128, 128, 1, 1};
    Require(layers.AddLayer({&pixel, 1, &left, &right, 0, full, draw, {0, 0, 1, 1}, draw})
            && layers.count == 1 && BytesAreAllZero(buf, w * h), "deferred hull modified the backing");
    VoxelPoseCache::BlitView(buf, w, layers.layers[0]);
    layers.Reset();
    Require(!layers.active && backing[128 * w + 128] == pixel && !BytesAreAllZero(buf, w * h),
            "materializing a cached hull lost its pixel before a turret miss");
}

void VoxelSubrectClearTest() {
    constexpr int w = 10, h = 8, tanks = 4000;
    constexpr BoxRect full{0, 0, w, h}, cover{2, 1, 6, 5};
    constexpr unsigned char decoded[] = {1, 2};
    constexpr std::uint16_t x0 = 0, x1 = 2;
    auto pose = [&](BoxRect draw) {
        return VoxelPoseView{decoded, 2, &x0, &x1, 0, full, draw, {0, 0, 2, 1}, draw};
    };
    auto const first = pose({2, 1, 2, 1}), last = pose({6, 5, 2, 1});
    std::array<unsigned char, w * h> backing{};
    auto *buf = backing.data();
    VoxelSurfacePendingLayers layers;
    layers.BeginZeroBacking(buf, w, h);
    Require(layers.CoveredBy({}) && layers.AddLayer(first) && layers.AddLayer(last)
            && layers.CoveredBy(cover) && layers.CoveredBy({1, 0, 8, 7}), "cover missed a pending voxel layer");
    constexpr BoxRect partial[] = {{3, 1, 5, 5}, {2, 2, 6, 4}, {2, 1, 5, 5}, {2, 1, 6, 4}};
    for (auto const &r : partial) {
        Require(!layers.CoveredBy(r) && !layers.TryDiscardCovered(buf, w, h, r) && layers.count == 2,
                "partial voxel clear discarded layers needed for replay");
    }
    Require(!layers.TryDiscardCovered(buf + 1, w, h, full) && !layers.TryDiscardCovered(buf, w - 1, h, full)
            && layers.count == 2, "a different surface discarded pending voxels");
    Require(layers.TryDiscardCovered(buf, w, h, cover) && layers.active && !layers.count
            && layers.backing_is_zero && !layers.deferred_zero, "covered clear lost the known-zero backing");

    backing.fill(0xCD);
    auto const untouched = backing;
    layers.BeginDeferredClear(buf, w, h);
    std::array<std::uint16_t, 256> palette{0, 0x1234, 0x5678};
    std::vector<std::uint16_t> pixels(tanks * w * h, 0xBEEF);
    auto *base = reinterpret_cast<unsigned char *>(pixels.data());
    ParallelBlitQueue queue;
    queue.BeginPass(base, tanks * h, w * 2);
    BlitCmd cmd;
    cmd.op = BlitOp::BitTransXlat;
    cmd.width = cmd.sstride = w;
    cmd.height = h;
    cmd.dstride = w * 2;
    cmd.sbuffer = buf;
    cmd.xlat = palette.data();
    for (int i = 0; i < tanks; ++i) {
        cmd.y0 = i * h;
        cmd.dbuffer = base + cmd.y0 * cmd.dstride;
        Require(layers.AddLayer(first) && layers.AddLayer(last) && queue.EnqueueVoxelLayers(cmd, layers),
                "sub-rect reuse lost direct compositing");
        Require(layers.TryDiscardCovered(buf, w, h, cover) && !layers.count && layers.active
                && layers.deferred_zero && !layers.backing_is_zero, "sub-rect clear lost deferred state");
    }
    Require(queue.HasDirectBit() && backing == untouched, "covered clears copied or cleared voxel pixels");
    queue.Flush(1, [](int n, auto work) { work(0, n); });
    queue.EndPass();
    std::array<std::uint16_t, w * h> expected;
    expected.fill(0xBEEF);
    expected[w + 2] = expected[5 * w + 6] = palette[1];
    expected[w + 3] = expected[5 * w + 7] = palette[2];
    for (int i = 0; i < tanks; ++i)
        Require(std::equal(expected.begin(), expected.end(), pixels.begin() + i * w * h),
                "discarding pending layers changed a queued tank");
    layers.Reset();
    Require(!layers.active && !layers.deferred_zero && !layers.backing_is_zero && backing == untouched,
            "pending voxel reset retained state or touched the backing");
}

void VoxelLayersBitExact() {
    constexpr int sw = 49, sh = 28, pitch = 53, height = 32, w = 33, h = 13;
    constexpr BoxRect clip{3, 2, 42, 23};
    constexpr BoxRect places[] = {{-4, -2, w, h}, {9, 4, w, h}, {20, 14, w, h}};
    std::vector<unsigned char> packed;
    for (int y = 0; y < h; ++y) {
        auto const start = packed.size();
        packed.insert(packed.end(), {0, 0});
        for (int x = 0; x < w; ++x) {
            if (!y || y == h - 1 || y == 6 || x < 2 || x >= w - 3 || (x + y) % 5 == 0)
                packed.insert(packed.end(), {0, 1});
            else packed.push_back(static_cast<unsigned char>(1 + (x * 7 + y * 11) % 255));
        }
        packed[start] = static_cast<unsigned char>(packed.size() - start);
    }
    std::array<unsigned char, 256> remap{};
    std::array<std::uint16_t, 256> lut{};
    std::vector<std::uint16_t> palette(65536);
    for (int i = 0; i < 256; ++i) {
        remap[i] = static_cast<unsigned char>(5 * i);
        lut[i] = static_cast<std::uint16_t>(i << 8);
    }
    for (int i = 0; i < 65536; ++i) palette[i] = static_cast<std::uint16_t>(i * 83 + 101);
    VoxelPoseCache cache, reference;
    VoxelSurfacePendingLayers layers;
    static_assert(VoxelSurfacePendingLayers::MaxLayers == 8);
    std::array<unsigned char, sw * sh> deferred{}, surface{}, replay{};
    deferred.fill(0xCD);
    auto const untouched = deferred;
    Require(!layers.AddLayer({}), "inactive surface accepted a layer");
    layers.BeginDeferredClear(deferred.data(), sw, sh);
    Require(layers.Matches(deferred.data(), sw, sh) && !layers.Matches(deferred.data(), sw - 1, sh)
            && !layers.Matches(surface.data(), sw, sh) && layers.Contains(&deferred.back())
            && !layers.Contains(deferred.data() + deferred.size()) && layers.deferred_zero
            && layers.AddLayer({}) && !layers.count, "deferred clear lost its extent or queued an empty layer");
    std::array<std::uint16_t, pitch * height> actual{}, expected{};
    std::array<std::uint16_t, 131> z{}, ref_z{};
    std::array<std::uint16_t, 137> a{};
    for (unsigned i = 0; i < a.size(); ++i) a[i] = static_cast<std::uint16_t>((i * 53) & 255);
    auto const initial_a = a;
    ParallelBlitQueue queue, copied;
    auto *base = reinterpret_cast<unsigned char *>(actual.data());
    auto *ref_base = reinterpret_cast<unsigned char *>(expected.data());
    queue.BeginPass(base, height, pitch * 2);
    copied.BeginPass(ref_base, height, pitch * 2);
    BlitCmd cmd;
    cmd.op = BlitOp::BitTransXlat;
    cmd.y0 = 3;
    cmd.width = 36;
    cmd.height = 19;
    cmd.dbuffer = base + 2 * (cmd.y0 * pitch + 7);
    cmd.dstride = pitch * 2;
    cmd.sbuffer = deferred.data() + 4 * sw + 6;
    cmd.sstride = sw;
    cmd.xlat = palette.data();
    cmd.aLUT = lut.data();
    cmd.zb = z.data() + 129;
    cmd.ab = a.data() + 134;
    cmd.z_size = sizeof(z);
    cmd.a_size = sizeof(a);
    cmd.z_end = reinterpret_cast<std::uintptr_t>(z.data() + z.size());
    cmd.a_end = reinterpret_cast<std::uintptr_t>(a.data() + a.size());
    cmd.z_pitch = 47;
    cmd.a_pitch = 51;
    cmd.current_z = 30000;
    cmd.z_frac = 4;
    cmd.z_den = 3;
    cmd.z_num = 7;
    cmd.z_inc = 2;
    Require(queue.EnqueueVoxelLayers(cmd, layers) && !queue.HasPending(), "empty surface queued stale pixels");
    auto check = [&](BlitOp op) {
        actual.fill(0xBEEF);
        expected = actual;
        for (unsigned i = 0; i < z.size(); ++i) z[i] = static_cast<std::uint16_t>(29999 + (i * 7) % 23);
        ref_z = z;
        cmd.op = op;
        cmd.use_z = op != BlitOp::BitTransXlat;
        cmd.use_alpha = op >= BlitOp::BitTransXlatAlphaZRead;
        auto ref = cmd;
        ref.dbuffer = ref_base + (cmd.dbuffer - base);
        ref.zb = ref_z.data() + 129;
        ref.z_end = reinterpret_cast<std::uintptr_t>(ref_z.data() + ref_z.size());
        auto const *src = surface.data() + (cmd.sbuffer - deferred.data());
        Require(copied.EnqueueBit(ref, src, sw) && queue.EnqueueVoxelLayers(cmd, layers) && queue.HasDirectBit(),
                "clipped layer batch was not borrowed directly");
        auto serial = [](int n, auto work) { work(0, n); };
        copied.Flush(1, serial);
        Require(actual != expected, "layer fixture drew early or had no visible pixels");
        queue.Flush(1, serial);
        Require(actual == expected && z == ref_z && a == initial_a && deferred == untouched,
                "direct layers changed compositing order, clipping, gradient, rings or source pixels");
    };
    for (auto const &place : places) {
        auto const *end = packed.data() + packed.size();
        VoxelPoseView view;
        Require(cache.TryAcquireRemapped(sw, sh, clip, place, packed.data(), end, remap.data(), queue.PassId(),
            queue.HasDirectBit() || layers.count > 0, view) && layers.AddLayer(view),
            "could not acquire a clipped remapped layer");
        BoxRect drawn;
        Require(reference.TryBlit(surface.data(), sw, sh, sw, clip, place, packed.data(), end, remap.data(), false, &drawn)
                && SameBox(view.drawn_box, drawn), "direct and materialized bounds differ");
        VoxelPoseCache::BlitView(replay.data(), sw, view);
        Require(replay == surface, "deferred materialization lost a clipped row or transparent pixel");
        if (layers.count == 1) {
            Require(SameBox(view.source, {4, 2, 29, 11}) && SameBox(view.draw, {0, 0, 29, 11}),
                    "remapped pose lost its clip origin");
            auto blank = cmd;
            blank.sbuffer = deferred.data() + 6 * sw + 6;
            blank.height = 1;
            Require(queue.EnqueueVoxelLayers(blank, layers) && !queue.HasPending() && !queue.HasDirectBit(),
                    "window clipped to an empty interior row queued a direct layer");
            check(BlitOp::BitTransXlatAlphaZReadWrite);
        }
    }
    Require(layers.count == 3, "valid layers were discarded");
    check(BlitOp::BitTransXlat);
    check(BlitOp::BitTransXlatZRead);
    check(BlitOp::BitTransXlatAlphaZRead);
    for (auto op : {BlitOp::BitPlainXlat, BlitOp::BitTransXlatAlphaZReadWrite, BlitOp::BitTransDarken,
                    BlitOp::BitTransLucent50AlphaZRead}) {
        cmd.op = op;
        Require(!queue.EnqueueVoxelLayers(cmd, layers) && !queue.HasPending(), "unsafe overlap left partial work");
    }
    for (int i = layers.count; i < layers.MaxLayers; ++i) Require(layers.AddLayer(layers.layers[0]), "layer cap too low");
    Require(!layers.AddLayer(layers.layers[0]), "ninth voxel layer accepted");
    layers.BeginDeferredClear(deferred.data(), sw, sh);
    Require(!layers.count && layers.deferred_zero, "new clear retained old layers");
    layers.Reset();
    Require(!layers.active && !layers.deferred_zero && !layers.Contains(deferred.data()), "reset retained a surface");
    queue.EndPass();
    copied.EndPass();
}

void VoxelPoseRemapTest() {
    auto cache = std::make_unique<VoxelPoseCache>();
    constexpr int width = 55;
    std::array<unsigned char, width> pixels{};
    std::vector<unsigned char> packed{0, 0};
    for (int x = 0; x < width; ++x) {
        if (x % 6 == 0) {
            packed.insert(packed.end(), {0, 1});
        } else {
            pixels[x] = x == 1 || x == 53 ? 255 : static_cast<unsigned char>(x);
            packed.push_back(pixels[x]);
        }
    }
    packed[0] = static_cast<unsigned char>(packed.size());
    auto const *end = packed.data() + packed.size();
    cache->SyncArena(packed.data(), end, 1);
    using Palette = std::array<unsigned char, 256>;
    Palette first{}, second{};
    for (unsigned i = 0; i < 256; ++i) {
        first[i] = static_cast<unsigned char>(3 * i);
        second[i] = static_cast<unsigned char>(5 * i);
    }
    first[0] = second[0] = 99;
    auto check = [&](const Palette &translator, const Palette &expected_palette) {
        std::array<unsigned char, width + 8> actual;
        actual.fill(0xE5);
        auto expected = actual;
        for (int x = 0; x < width; ++x) {
            if (pixels[x]) expected[3 + x] = expected_palette[pixels[x]];
        }
        Require(cache->TryBlit(actual.data(), width + 6, 1, width + 8, {3, 0, width, 1}, {0, 0, width, 1},
                               packed.data(), end, translator.data(), false) && actual == expected,
                "voxel remap changed a literal, transparent run or row guard");
    };
    auto const original = first;
    check(first, original);
    first[255] = 7;
    check(second, second);
    check(first, original);
    auto const *raw = cache->Decode(packed.data(), end, width, 1);
    Require(raw && std::equal(pixels.begin(), pixels.end(), raw), "raw decode reused pre-remapped pixels");
    first[255] = 0;
    cache->Reset();
    check(first, first);
    check(first, first);
    second[255] = 0;
    check(second, second);
    first[255] = 17;
    cache->SyncArena(packed.data(), end, 2);
    check(first, first);
    first[255] = 33;
    cache->SyncArena(packed.data(), end, 3);
    check(first, first);

    cache->Reset();
    unsigned char row[] = {7, 0, 11, 12, 13, 14, 15};
    auto decode = [&](int w) {
        auto const *data = cache->Decode(row, row + sizeof(row), w, 1);
        Require(data != nullptr, "voxel collision fixture did not decode");
        return data[0];
    };
    Require(decode(1) == 11, "first voxel way missed");
    row[2] = 22;
    Require(decode(2) == 22 && decode(1) == 11, "two voxel dimensions did not coexist");
    row[2] = 33;
    Require(decode(3) == 33 && decode(2) == 22, "voxel eviction skipped an empty way");
    row[2] = 44;
    Require(decode(4) == 44 && decode(1) == 11, "four voxel dimensions did not coexist");
    row[2] = 55;
    Require(decode(5) == 55 && decode(1) == 11 && decode(3) == 33 && decode(4) == 44 && decode(2) == 55,
            "four-way voxel eviction ignored the last hit");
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

    auto cache_storage = std::make_unique<VoxelPoseCache>();
    auto &cache = *cache_storage;
    cache.SyncArena(arena.data(), arena.data() + arena.size(), 1);
    std::vector<unsigned char> surf(16 * 16, 0xEE);
    Require(cache.TryBlit(surf.data(), 16, 16, 16, {2, 2, 12, 12}, {1, 1, 4, 3},
                          arena.data(), arena.data() + arena.size(), xlat.data(), false),
            "cached voxel blit failed");
    Require(surf[3 * 16 + 3] == 0xEE && surf[3 * 16 + 5] == xlat[5] && surf[3 * 16 + 6] == xlat[6],
            "voxel row 0 transparency or translation mismatch");
    Require(surf[4 * 16 + 3] == xlat[9] && surf[4 * 16 + 4] == 0xEE, "voxel row 1 mismatch");
    Require(surf[5 * 16 + 3] == xlat[1] && surf[5 * 16 + 6] == xlat[4], "voxel row 2 mismatch");

    // Mutate arena bytes in-place: cached decode remains active until epoch reset or cursor rollback.
    arena[4] = 42;
    std::fill(surf.begin(), surf.end(), 0xEE);
    Require(cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 3},
                          arena.data(), arena.data() + arena.size(), xlat.data(), false),
            "second cached voxel blit failed");
    Require(surf[2] == xlat[5], "decoded voxel cache missed on repeat draw");
    cache.Reset();
    Require(cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 3},
                          arena.data(), arena.data() + arena.size(), xlat.data(), false),
            "post-reset voxel blit failed");
    Require(surf[2] == xlat[42], "voxel cache reset did not invalidate stale pose");

    auto epoch_storage = std::make_unique<VoxelPoseCache>();
    auto &epoch_cache = *epoch_storage;
    arena[4] = 7;
    epoch_cache.SyncArena(arena.data(), arena.data() + arena.size(), 1);
    std::fill(surf.begin(), surf.end(), 0xEE);
    Require(epoch_cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 3},
                                arena.data(), arena.data() + arena.size(), xlat.data(), false)
            && surf[2] == xlat[7], "initial epoch voxel blit mismatch");
    arena[4] = 99;
    epoch_cache.SyncArena(arena.data(), arena.data() + arena.size(), 2);
    std::fill(surf.begin(), surf.end(), 0xEE);
    Require(epoch_cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 3},
                                arena.data(), arena.data() + arena.size(), xlat.data(), false)
            && surf[2] == xlat[99], "first external epoch bump collided with initial arena bind");

    std::vector<unsigned char> broken = {3, 0, 0};
    Require(!cache.TryBlit(surf.data(), 16, 16, 16, {0, 0, 16, 16}, {0, 0, 4, 1},
                           broken.data(), broken.data() + broken.size(), xlat.data(), false),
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

void UnlimitedControlAndSelect() {
    EventOverflowQueue queue;
    queue.SyncFrame(10);
    Require(!queue.Push(nullptr, 0) && queue.Empty(), "null event entered overflow queue");
    RetailEventBytes first{{11, 1}, 101}, second{{22, 1}, 202}, third{{33, 1}, 303};
    constexpr std::size_t stride = sizeof(first.data);
    first.data[stride - 1] = 41;
    second.data[stride - 1] = 42;
    third.data[stride - 1] = 43;
    Require(queue.Push(first) && queue.Push(second.data, second.timing) && queue.Push(third),
            "could not queue overflow events");
    queue.SyncFrame(10);
    queue.SyncFrame(11);
    Require(queue.Size() == 3, "pending events lost during frame advance");

    constexpr int capacity = 128;
    unsigned char slots[capacity * stride]{};
    unsigned long timings[capacity]{};
    int count = capacity - 2, tail = capacity - 1;
    auto drain = [&](bool clear_executed) {
        return queue.DrainInto(count, tail, capacity, slots, timings, clear_executed);
    };
    Require(drain(true) == 2 && count == capacity && tail == 1 && queue.Size() == 1,
            "overflow drain failed to wrap or stop at capacity");
    first.data[1] = second.data[1] = 0;
    Require(std::memcmp(slots + (capacity - 1) * stride, first.data, stride) == 0
            && std::memcmp(slots, second.data, stride) == 0
            && timings[capacity - 1] == first.timing && timings[0] == second.timing,
            "wrapped events lost FIFO order, payload, timing or executed flag reset");
    Require(drain(false) == 0 && count == capacity && tail == 1 && queue.Size() == 1
            && slots[stride] == 0 && timings[1] == 0, "full ring consumed or overwrote an event");
    --count;
    Require(drain(false) == 1 && count == capacity && tail == 2 && queue.Empty()
            && std::memcmp(slots + stride, third.data, stride) == 0 && timings[1] == third.timing,
            "remaining event or executed flag changed on refill");
    Require(queue.Push(third), "could not queue event before frame rollback");
    queue.SyncFrame(10);
    Require(queue.Empty(), "frame rollback retained stale events");

    ExtraSelectableList extra;
    Require(!extra.Add(0, 1, 2) && extra.Count() == 0 && extra.ObjectAt(0) == 0,
            "null selectable accepted");
    Require(extra.Add(11, 1, 2) && extra.Add(22, -3, 4) && extra.Add(11, 5, 6) && extra.Add(33, 7, -8),
            "could not append extra selectables");
    extra.Detach(11);
    Require(extra.Count() == 2 && extra.ObjectAt(0) == 22 && extra.ObjectAt(1) == 33 && extra.ObjectAt(2) == 0,
            "detach left duplicates or changed selectable order");
    auto const &entries = extra.Entries();
    Require(entries[0].x == -3 && entries[0].y == 4 && entries[1].x == 7 && entries[1].y == -8,
            "detach changed selectable coordinates");
    extra.SyncBaseCount(500);
    Require(extra.Count() == 2, "base count increase dropped extra selectables");
    // Buildings can fill the first 20 slots before MTAddSelectable sees the next frame.
    extra.SyncBaseCount(20);
    Require(extra.Count() == 0 && extra.ObjectAt(0) == 0, "base count decrease retained stale selectables");
    Require(extra.Add(44, 1, 2), "could not add selectable after base count decrease");
    extra.SyncBaseCount(0);
    Require(extra.Count() == 0, "zero base count retained extra selectables");
    Require(extra.Add(55, 3, 4), "could not add selectable before clear");
    extra.Clear();
    Require(extra.Count() == 0 && extra.ObjectAt(0) == 0, "clear retained extra selectables");
    constexpr auto limit = ExtraSelectableList::MaxExtra;
    for (std::size_t i = 0; i < limit; ++i)
        Require(extra.Add(i + 1, 0, 0), "selectable list filled before MaxExtra");
    Require(!extra.Add(limit + 1, 0, 0) && extra.Count() == limit
            && extra.ObjectAt(limit - 1) == limit && extra.ObjectAt(limit) == 0,
            "selectable limit or boundary lookup mismatch");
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
        fs::remove(path / L"RA2ModernMT.ini");
        fs::remove(path);
    }
};

struct Signature {
    unsigned address, size;
    const char *name;
    unsigned char bytes[12];
};
static_assert(infantry_draw_hook == 0x5190EBu);
static_assert(find_path_regular_hook == 0x429A90u);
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
    {reveal_area3_hook,  6, "MTRevealArea3",      {0x8B, 0x44, 0x24, 0x20, 0x8B, 0xC8}},
    {bullet_create_hook, 6, "MTBulletCreateFast", {0x51, 0x53, 0x8D, 0x44, 0x24, 0x04}},
    {bullet_voxel_hook, 6, "MTBulletDrawVoxel", {0x81, 0xEC, 0xE4, 0x00, 0x00, 0x00}},
    {bullet_voxel_store_hook, 6, "MTBulletDrawVoxelStore", {0x8B, 0xF0, 0x8B, 0x44, 0x24, 0x10}},
    {detach_bullet_hook, 5, "MTDetachBulletFast", {0xA1, 0x30, 0xF7, 0xB0, 0x00}},
    {ionblast_draw_hook, 5, "MTIonBlastDrawAll", {0xA1, 0x28, 0x01, 0xAA, 0x00}},
    {infantry_draw_hook, 6, "MTInfantryDrawFast", {0x8B, 0x85, 0x74, 0x06, 0x00, 0x00}},
    {outlist_mission4_hook,  10, "MTOutListMission4",  {0x81, 0x3D, 0xC8, 0x02, 0xA8, 0x00, 0x80, 0x00, 0x00, 0x00}},
    {outlist_mission6_hook,  10, "MTOutListMission6",  {0x81, 0x3D, 0xC8, 0x02, 0xA8, 0x00, 0x80, 0x00, 0x00, 0x00}},
    {outlist_techno_hook,    10, "MTOutListTechno",    {0x81, 0x3D, 0xC8, 0x02, 0xA8, 0x00, 0x80, 0x00, 0x00, 0x00}},
    {queue_ai_normal_hook,    7, "MTQueueAINormal",    {0xF6, 0x05, 0xF8, 0xD5, 0xA8, 0x00, 0x01}},
    {queue_ai_multi_hook,     5, "MTQueueAIMulti",     {0xA1, 0x38, 0xB2, 0xA8, 0x00}},
    {add_selectable_hook,     6, "MTAddSelectable",    {0x8B, 0x81, 0xB0, 0x0D, 0x00, 0x00}},
    {detach_selectable_hook,  5, "MTDetachSelectable", {0xB8, 0xC8, 0xCE, 0xB0, 0x00}},
    {rubber_band_extra_hook,  6, "MTRubberBandExtra",  {0x5F, 0x5E, 0x5D, 0x33, 0xC0, 0x5B}},
    {select_at_extra_hook,    5, "MTSelectAtExtra",    {0x8B, 0x44, 0x24, 0x18, 0x5B}},
    {select_these_extra_hook,10, "MTSelectTheseExtra", {0x5F, 0x5E, 0x5D, 0xC6, 0x05, 0xF2, 0x2C, 0x82, 0x00, 0x01}},
    {selectable_count_hook,   6, "MTSelectableCount",  {0x8B, 0x81, 0xB0, 0x0D, 0x00, 0x00}},
    {selectable_object_hook,  7, "MTSelectableObject", {0x8B, 0x44, 0x24, 0x04, 0x8D, 0x04, 0x40}},
    {calc_pitch_hook,  7, "MTCalcProjectilePitch", {0x83, 0xEC, 0x08, 0x8D, 0x44, 0x24, 0x14}},
    {arcing_fire_hook, 7, "MTArcingFireFix",       {0xDB, 0x84, 0x24, 0x98, 0x00, 0x00, 0x00}},
    {walk_arrive_hook, 9, "MTWalkArrive",    {0x83, 0xF8, 0x11, 0x0F, 0x8D, 0x0C, 0x02, 0x00, 0x00}},
    {walk_clamp_hook,  7, "MTWalkStepClamp", {0x8B, 0x4D, 0x0C, 0x89, 0x44, 0x24, 0x14}},
    {mech_arrive_hook, 9, "MTMechArrive",    {0x83, 0xF8, 0x10, 0x0F, 0x8D, 0xC4, 0x02, 0x00, 0x00}},
    {mech_clamp_hook,  7, "MTMechStepClamp", {0x8B, 0x4B, 0x0C, 0x89, 0x44, 0x24, 0x18}},
    {reset_selectables_hook, 10, "MTResetSelectables", {0xC7, 0x85, 0xB0, 0x0D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {find_path_start_hook,   5, "MTFindPathStart",   {0x83, 0xEC, 0x20, 0x53, 0x55}},
    {find_path_end1_hook,    6, "MTFindPathEnd1",    {0x5F, 0x5E, 0x5D, 0x33, 0xC0, 0x5B}},
    {find_path_end2_hook,    7, "MTFindPathEnd2",    {0x5F, 0x5E, 0x5D, 0x5B, 0x83, 0xC4, 0x20}},
    {walk_path_delay1_hook,  6, "MTWalkPathDelay1",  {0x8B, 0x91, 0x40, 0x06, 0x00, 0x00}},
    {walk_path_delay2_hook,  6, "MTWalkPathDelay2",  {0x8B, 0xB1, 0x40, 0x06, 0x00, 0x00}},
    {drive_path_delay1_hook, 6, "MTDrivePathDelay1", {0x8B, 0x90, 0x40, 0x06, 0x00, 0x00}},
    {drive_path_delay2_hook, 6, "MTDrivePathDelay2", {0x8B, 0xB1, 0x40, 0x06, 0x00, 0x00}},
    {ground_spiral_hook, 6, "MTGroundSpiralSkip", {0x8B, 0x4C, 0x24, 0x38, 0x33, 0xC0}},
    {bit_blit_hook,         7, "MTBitBlitFast",    {0x8B, 0x8C, 0x24, 0x80, 0x00, 0x00, 0x00}},
    {rle_blit_hook,         7, "MTRLEBlitFast",    {0x8B, 0xAC, 0x24, 0x90, 0x00, 0x00, 0x00}},
    {detach_anim_hook,      5, "MTDetachAnimFast", {0xA1, 0xBC, 0xF5, 0xB0, 0x00}},
    {select_band_pre_hook,  6, "MTSelectBandPre",  {0x8B, 0x0D, 0x24, 0x73, 0x88, 0x00}},
    {select_band_post_hook, 6, "MTSelectBandPost", {0x8B, 0x55, 0x00, 0x57, 0x6A, 0x00}},
    {zbuffer_set_hook, 5, "MTZBufferSet", {0x8B, 0x54, 0x24, 0x04, 0x53}},
    {abuffer_set_hook, 5, "MTABufferSet", {0x8B, 0x54, 0x24, 0x04, 0x53}},
    {register_dirty_area_hook, 9, "MTRegisterDirtyArea", {0x83, 0xEC, 0x58, 0x8B, 0x0D, 0x88, 0xCE, 0xB0, 0x00}},
    {begin_object_pass_hook, 6, "MTBeginObjectPass", {0x81, 0xEC, 0xF0, 0x00, 0x00, 0x00}},
    {flush_object_layer_hook, 6, "MTFlushObjectLayer", {0x8B, 0x15, 0x50, 0xEB, 0xA8, 0x00}},
    {flush_object_post_hook, 5, "MTFlushObjectPost", {0xB9, 0x64, 0x03, 0x8A, 0x00}},
    {auto_flush_fill_hook, 6, "MTAutoFlushFill", {0x81, 0xEC, 0xB4, 0x00, 0x00, 0x00}},
    {auto_flush_line_hook, 7, "MTAutoFlushLine", {0x83, 0xEC, 0x0C, 0x53, 0x55, 0x56, 0x57}},
    {fast_rgb_line_hook, 7, "MTFastRGBLine", {0x83, 0xEC, 0x6C, 0x53, 0x55, 0x56, 0x57}},
    {radar_background_hook, 6, "MTRadarBackground", {0x53, 0x56, 0x8B, 0x5C, 0x24, 0x0C}},
    {alpha_shape_draw_hook, 5, "MTAlphaShapeDraw", {0x8B, 0x59, 0x28, 0x2B, 0xD5}},
    {vector_find_ptr_hook, 6, "MTVectorFindPtr", {0x8B, 0x51, 0x10, 0x33, 0xC0, 0x56}},
    {astar_reset_hook,      8, "MTAStarReset",     {0x53, 0x56, 0x57, 0xBF, 0x10, 0xF8, 0x87, 0x00}},
    {unreg_subzone_hook,    7, "MTUnregSubzone",   {0x83, 0xEC, 0x4C, 0x8B, 0x44, 0x24, 0x50}},
    {reg_subzone_hook,      7, "MTRegSubzone",     {0x83, 0xEC, 0x50, 0x8B, 0x44, 0x24, 0x54}},
    {find_path_hier_hook,   6, "MTFastHierPath",   {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8}},
    {basic_path_reuse_hook, 7, "MTBasicPathReuse", {0x8B, 0x8C, 0x24, 0xB8, 0x1F, 0x00, 0x00}},
    {basic_path_store_hook, 9, "MTBasicPathStore", {0x8B, 0x4C, 0x24, 0x14, 0xB8, 0x18, 0x00, 0x00, 0x00}},
    {adjust_threat_hook, 6, "MTAdjustThreatSafe", {0x8B, 0x8A, 0xEC, 0x43, 0x82, 0x00}},
    {find_path_regular_hook, 7, "MTFastFindPathRegular", {0x83, 0xEC, 0x4C, 0x53, 0x55, 0x56, 0x57}},
    {team_ai_unstuck_hook, 6, "MTTeamAIUnstuck", {0x83, 0xEC, 0x28, 0x53, 0x55, 0x56}},
    {drive_ai_unstuck_hook, 10, "MTDriveAIUnstuck", {0x8B, 0x45, 0x0C, 0xC6, 0x80, 0x88, 0x06, 0x00, 0x00, 0x01}},
    {foot_override_mission_hook, 7, "MTFootOverrideMission", {0x57, 0x8B, 0x7C, 0x24, 0x14, 0x8B, 0xF1}},
    {foot_docked_repair_hook, 9, "MTFootDockedRepair", {0x57, 0x8B, 0xF9, 0x8B, 0x87, 0xA4, 0x05, 0x00, 0x00}},
    {unit_enter_idle_hook, 6, "MTUnitEnterIdle", {0x8B, 0x86, 0xAC, 0x00, 0x00, 0x00}},
    {basic_path_keep_hunt_hook, 6, "MTBasicPathKeepHunt", {0x8B, 0x8D, 0x1C, 0x02, 0x00, 0x00}},
    {techno_guard_keep_hunt_hook, 6, "MTTechnoGuardKeepHunt", {0x8B, 0x06, 0x6A, 0x05, 0x8B, 0xCE}}
};
static_assert(std::size(signatures) == 75);

constexpr std::uint64_t smart_wake_mask = 1ull << 47;
struct DirectBlock { unsigned begin, end, hash; };
constexpr DirectBlock land_targeting2_block{0x006F7D55u, 0x006F7D88u, 0x44726479u};
constexpr DirectBlock direct_blocks[] = {
    {0x004B079Du, 0x004B0828u, 0x8A20FDABu},
    {0x004D54EEu, 0x004D5582u, 0x33C820D8u},
    {0x00514A32u, 0x00514AC8u, 0x0CAD85FFu},
    {0x0069FE4Au, 0x0069FEF0u, 0x93391B8Du},
    land_targeting2_block
};

void CheckDirectBlockOverlap(unsigned addr, unsigned size, const char *label) {
    for (auto const &block : direct_blocks) {
        if (!size || addr >= block.end || std::uint64_t(addr) + size <= block.begin) continue;
        char msg[160];
        std::snprintf(msg, sizeof(msg), "%s at 0x%08X overlaps direct patch block 0x%08X", label, addr, block.begin);
        throw std::runtime_error(msg);
    }
}

struct Interval { unsigned begin, end; };
constexpr Interval protected_sites[] = {
    {0x40F271, 0x40F276}, {0x429E9B, 0x42A460},
    {0x4BA61B, 0x4BA621}, {0x4BD096, 0x4BD09C},
    {0x4FA2E0, 0x4FA2E7},
    {0x551A30, 0x551A36}, {0x552F79, 0x552F7F}, {0x55B5FF, 0x55B606},
    {0x5673A0, 0x5673A5}, {0x5678E0, 0x5678E6}, {0x567DA0, 0x567DA5}, {0x568413, 0x568419},
    {0x5F96B0, 0x5F96B6}, {0x5FACDF, 0x5FACE5},
    {0x6A6EB1, 0x6A6EB7}, {0x6A75B9, 0x6A75BF}, {0x6A7619, 0x6A761F},
    {0x6D9427, 0x6D9430},
    {0x6F398E, 0x6F3994},
    // These spans and the direct land-targeting block keep the entire scorer off limits to Syringe hooks.
    {0x6F7CA0, land_targeting2_block.begin}, {land_targeting2_block.end, 0x6F8960},
    {0x6F8EE3, 0x6F8EE9}, {0x6F8F1F, 0x6F8F25}, {0x6F90F8, 0x6F90FE},
    {0x6F9039, 0x6F903E}, {0x6F9AF4, 0x6F9AFA}, {0x6F9B7E, 0x6F9B83}, {0x6F9BAE, 0x6F9BB8},
    {0x6F9C67, 0x6F9C6C}, {0x6F9CE9, 0x6F9CF3}, {0x6F9D13, 0x6F9D1A},
    {0x6FECB2, 0x6FECB8},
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

std::vector<unsigned> CheckExternalHookSection(const std::vector<char> &file, const char *label) {
    auto dos = FileRecord<IMAGE_DOS_HEADER>(file, 0);
    Require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0, "invalid external PE DOS header");
    auto pe = FileRecord<IMAGE_NT_HEADERS32>(file, static_cast<std::size_t>(dos.e_lfanew));
    Require(pe.Signature == IMAGE_NT_SIGNATURE && pe.FileHeader.Machine == IMAGE_FILE_MACHINE_I386,
            "external plugin is not PE32 x86");
    std::size_t const table = static_cast<std::size_t>(dos.e_lfanew)
        + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) + pe.FileHeader.SizeOfOptionalHeader;
    std::vector<unsigned> addresses;
    for (unsigned n = 0; n < pe.FileHeader.NumberOfSections; ++n) {
        auto s = FileRecord<IMAGE_SECTION_HEADER>(file, table + n * sizeof(IMAGE_SECTION_HEADER));
        bool const patches = std::memcmp(s.Name, ".patch", 6) == 0;
        if (!patches && std::memcmp(s.Name, ".syhks00", 8) != 0) continue;
        unsigned const limit = std::min<unsigned>(s.Misc.VirtualSize, s.SizeOfRawData);
        Require(s.PointerToRawData <= file.size() && limit <= file.size() - s.PointerToRawData,
                "truncated external hook or patch section");
        if (patches) {
            // Direct patch records carry a destination and byte count, with optional alignment between records.
            for (unsigned off = 0; off + 8 <= limit; off += 4) {
                auto const addr = FileRecord<std::uint32_t>(file, s.PointerToRawData + off);
                if (addr < retail_image_base || addr >= retail_image_base + retail_min_image_size) continue;
                auto const size = FileRecord<std::uint32_t>(file, s.PointerToRawData + off + 4);
                CheckDirectBlockOverlap(addr, size, label);
            }
            continue;
        }
        for (unsigned off = 0; off + 16 <= limit; off += 16) {
            auto const addr = FileRecord<std::uint32_t>(file, s.PointerToRawData + off);
            auto const raw_size = FileRecord<std::uint32_t>(file, s.PointerToRawData + off + 4);
            if (!addr && !raw_size) continue;
            unsigned const span = std::max<unsigned>(raw_size, 5u);
            CheckDirectBlockOverlap(addr, span, label);
            for (const auto &our : signatures) {
                if (our.address < addr + span && addr < our.address + our.size) {
                    char msg[160];
                    std::snprintf(msg, sizeof(msg), "hook overlap with %s at 0x%08X (%s @ 0x%08X)",
                                  label, addr, our.name, our.address);
                    throw std::runtime_error(msg);
                }
            }
            addresses.push_back(addr);
        }
    }
    Require(!addresses.empty(), "external DLL contains no .syhks00 hook records");
    return addresses;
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
    Require(CheckExternalHookSection(mock, "mock-clean").size() == 2, "clean external .syhks00 rejected");

    write_rec(0, infantry_draw_hook - 5, 5);
    write_rec(1, infantry_draw_hook + 6, 5);
    Require(CheckExternalHookSection(mock, "mock-adjacent").size() == 2, "adjacent infantry hooks collided");
    write_rec(0, 0x6D9427u, 9);
    Require(CheckExternalHookSection(mock, "mock-layer").size() == 2, "adjacent Ares object hook collided");
    auto require_collision = [&](const char *message) {
        try {
            CheckExternalHookSection(mock, "mock-collide");
        } catch (const std::runtime_error &) {
            return;
        }
        throw std::runtime_error(message);
    };
    for (const auto &block : direct_blocks) {
        write_rec(0, block.begin - 5, 5);
        write_rec(1, block.end, 5);
        Require(CheckExternalHookSection(mock, "mock-adjacent").size() == 2, "adjacent direct block hooks collided");
        for (unsigned addr : {block.begin - 4u, block.begin + 40u, block.end - 1u}) {
            write_rec(1, addr, 5);
            require_collision("external .syhks00 overlapped a direct patch block");
        }
    }
    for (unsigned addr : {dsurface_blit_hook + 4u, infantry_draw_hook - 4u, infantry_draw_hook + 5u,
                          find_path_regular_hook + 6u,
                          flush_object_layer_hook - 4u, fast_rgb_line_hook + 6u, radar_background_hook + 5u}) {
        write_rec(1, addr, 5);
        require_collision("colliding external .syhks00 was not rejected");
    }
    nt.FileHeader.NumberOfSections = 2;
    std::memcpy(mock.data() + 0x80, &nt, sizeof(nt));
    std::memcpy(sec.Name, ".patch\0\0", 8);
    sec.PointerToRawData = 0x300;
    sec.Misc.VirtualSize = sec.SizeOfRawData = 12;
    std::memcpy(mock.data() + 0x80 + sizeof(nt) + sizeof(sec), &sec, sizeof(sec));
    for (auto const &block : direct_blocks) {
        write_rec(1, block.end, 5);
        write_rec(16, block.begin - 7, 7);
        Require(CheckExternalHookSection(mock, "mock-patch-adjacent").size() == 2, "adjacent direct patch collided");
        write_rec(16, block.begin - 7, 8);
        require_collision("external .patch crossing the first byte of a direct block was not rejected");
    }
}

std::optional<IMAGE_SECTION_HEADER> RetailBytes(const fs::path &path) {
    auto check_instructions = [](const Signature &sig, const unsigned char *bytes) {
        auto const opcode = bytes[0];
        Require(opcode != 0xE8 && opcode != 0xE9 && opcode != 0xEB, "hook starts with a relative call or jump");
        // Only the arrival hooks resolve their conditional branches directly.
        bool const arrival = sig.address == walk_arrive_hook || sig.address == mech_arrive_hook;
        for (unsigned i = 0; i + 1 < sig.size; ++i) {
            auto const next = bytes[i + 1];
            if (bytes[i] == 0x0F && (next & 0xF0) == 0x80) {
                Require(arrival && i == 3 && (next == 0x8D || next == 0x8E),
                        "unexpected relative conditional branch in hook");
            }
        }
    };
    for (const auto &sig : signatures) {
        Require(sig.size >= 5 && sig.size <= sizeof(sig.bytes), "invalid hook signature size");
        check_instructions(sig, sig.bytes);
    }
    if (!fs::exists(path)) {
        std::puts("Retail image absent, skipped on-disk signatures");
        return {};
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
            Require(pos + sig.size <= file.size(), "truncated retail hook instructions");
            auto const *bytes = reinterpret_cast<const unsigned char *>(file.data() + pos);
            Require(!std::memcmp(bytes, sig.bytes, sig.size), "retail hook instructions differ");
        }
        Require(s.Misc.VirtualSize <= s.SizeOfRawData && s.PointerToRawData < file.size()
                && s.Misc.VirtualSize <= file.size() - s.PointerToRawData, "truncated retail code");
        auto check_return = [&](unsigned address, std::initializer_list<unsigned char> bytes, const char *message) {
            unsigned const off = address - pe.OptionalHeader.ImageBase - s.VirtualAddress;
            Require(off < s.Misc.VirtualSize && bytes.size() <= s.Misc.VirtualSize - off,
                    "return target outside retail .text");
            Require(std::memcmp(file.data() + s.PointerToRawData + off, bytes.begin(), bytes.size()) == 0, message);
        };
        check_return(0x646F4Eu, {0xB0, 0x01, 0x5F, 0x5E, 0x83, 0xC4, 0x70, 0xC2, 0x0C, 0x00},
                     "MTOutListMission4 return instructions differ");
        check_return(0x64702Bu, {0xB0, 0x01, 0x5F, 0x5E, 0x83, 0xC4, 0x70, 0xC2, 0x14, 0x00},
                     "MTOutListMission6 return instructions differ");
        check_return(0x6FFEADu, {0x5F, 0xB0, 0x01, 0x5E, 0x83, 0xC4, 0x78, 0xC2, 0x04, 0x00},
                     "MTOutListTechno return instructions differ");
        check_return(0x6D9F71u, {0xC2, 0x0C, 0x00}, "MTAddSelectable return instructions differ");
        check_return(0x6DA13Eu, {0x5F, 0x5E, 0x5D, 0xB8, 0x01, 0x00, 0x00, 0x00},
                     "MTRubberBandExtra return instructions differ");
        check_return(0x6DA729u, {0x8B, 0xCE, 0xFF, 0xD0},
                     "Tactical::Select_These callback calling convention differs");
        check_return(0x6DC426u, {0xC3}, "MTSelectableCount return instructions differ");
        check_return(0x6DC43Eu, {0xC2, 0x04, 0x00}, "MTSelectableObject return instructions differ");
        check_return(0x48A9CAu, {0xC2, 0x14, 0x00}, "MTCalcProjectilePitch return instructions differ");
        check_return(0x6FF006u, {0x8B, 0x13, 0x8D, 0x44, 0x24, 0x50}, "MTArcingFireFix return instructions differ");
        check_return(0x75BD79u, {0x8B, 0x11, 0x6A, 0x00, 0xFF, 0x92},
                     "MTWalkArrive arrival instructions differ");
        check_return(0x75BF85u, {0x8B, 0x01, 0xFF, 0x90, 0x7C, 0x03, 0x00, 0x00},
                     "MTWalkArrive movement instructions differ");
        check_return(0x5B11E6u, {0x8B, 0x11, 0x6A, 0x00, 0xFF, 0x92},
                     "MTMechArrive arrival instructions differ");
        check_return(0x5B14AAu, {0x8B, 0x01, 0x68, 0x00, 0x00, 0xF0, 0x3F, 0x6A},
                     "MTMechArrive movement instructions differ");
        check_return(0x6F8960u, {0x8B, 0x44, 0x24, 0x14, 0x53}, "Evaluate_Cell retail prologue differs");
        check_return(0x6F9DA1u, {0x8B, 0x44, 0x24, 0x20, 0x5F, 0x5E, 0x5D, 0x5B, 0x83, 0xC4},
                     "MTGroundSpiralSkip return instructions differ");
        check_return(0x43797Au, {0x8B, 0x7C, 0x24, 0x30, 0x8B, 0x17, 0x8B, 0xCF},
                     "MTBitBlitFast return instructions differ");
        check_return(0x437EE0u, {0x8B, 0x6C, 0x24, 0x1C, 0x8B, 0x55, 0x00, 0x8B},
                     "MTRLEBlitFast return instructions differ");
        check_return(0x0072593Eu, {0xA1, 0x30, 0xF7, 0xB0, 0x00},
                     "ObjectPtrTracker count address differs");
        check_return(0x00725947u, {0x8B, 0x0D, 0x24, 0xF7, 0xB0, 0x00},
                     "ObjectPtrTracker vector address differs");
        check_return(0x725A47u, {0x5F, 0x5E, 0x5D, 0x5B, 0x59, 0xC3},
                     "MTDetachAnimFast return instructions differ");
        check_return(0x7BCB43u, {0xC2, 0x0C, 0x00}, "MTZBufferSet return instructions differ");
        check_return(0x410EC3u, {0xC2, 0x0C, 0x00}, "MTABufferSet return instructions differ");
        check_return(0x6D2B3Fu, {0xC2, 0x14, 0x00}, "MTRegisterDirtyArea return instructions differ");
        check_return(0x4BE9B3u, {0xC2, 0x1C, 0x00}, "MTFastRGBLine return instructions differ");
        check_return(0x65523Eu, {0xC6, 0x87, 0xD9, 0x14, 0x00, 0x00, 0x01},
                     "MTRadarBackground redraw flag store at 0x14D9 differs");
        check_return(0x655248u, {0xC2, 0x04, 0x00}, "MTRadarBackground return instructions differ");
        check_return(0x421690u, {0x8B, 0x5C, 0x24, 0x28, 0xA1, 0x00, 0xA1, 0x88, 0x00},
                     "MTAlphaShapeDraw return instructions differ");
        check_return(0x4E0573u, {0xC2, 0x04, 0x00}, "MTVectorFindPtr return instructions differ");
        check_return(0x42C8F5u, {0xC2, 0x10, 0x00}, "MTFastHierPath return instructions differ");
        check_return(0x4D3EA5u, {0x8B, 0x55, 0x00, 0x6A, 0x01, 0x8B, 0xCD, 0xFF, 0x92, 0x24},
                     "MTBasicPathReuse return instructions differ");
        check_return(0x4FA343u, {0x5F, 0x5E, 0x5D, 0x5B, 0xC2, 0x08, 0x00},
                     "MTAdjustThreatSafe return instructions differ");
        check_return(0x4B2EC8u, {0xA1, 0x90, 0x07, 0x8A, 0x00}, "MTDriveAIUnstuck return instructions differ");
        check_return(0x4D8F74u, {0x5E, 0xC2, 0x0C, 0x00}, "MTFootOverrideMission return instructions differ");
        check_return(0x4DBA22u, {0xC3}, "MTFootDockedRepair return instructions differ");
        check_return(0x738D21u, {0x8A, 0x44, 0x24, 0x24, 0x5F}, "MTUnitEnterIdle return instructions differ");
        check_return(0x4D41E5u, {0x5E, 0x5D, 0x32, 0xC0, 0x5B, 0x81},
                     "MTBasicPathKeepHunt return instructions differ");
        check_return(0x70F881u, {0x5E, 0xC3}, "MTTechnoGuardKeepHunt return instructions differ");
        std::uint32_t hash = 2166136261u;
        for (unsigned i = 0; i < s.Misc.VirtualSize; ++i)
            hash = (hash ^ static_cast<unsigned char>(file[s.PointerToRawData + i])) * 16777619u;
        if (hash == 0x42056010 || hash == 0x177F7D86) return s;
        return {};
    }
    throw std::runtime_error("retail .text missing");
}

void CheckPatchedRetail(const void *mapped, const IMAGE_SECTION_HEADER &section,
                        const std::vector<unsigned> &external_hooks, const std::string &label) {
    auto const *image = static_cast<const unsigned char *>(mapped);
    auto const *start = image + section.VirtualAddress;
    unsigned const text_va = retail_image_base + section.VirtualAddress;
    std::vector<unsigned char> code(start, start + section.Misc.VirtualSize);
    auto patch = [&](unsigned va) {
        constexpr unsigned char jump[] = {0xE9, 0x00, 0x00, 0x00, 0x00};
        unsigned const offset = va - text_va;
        Require(offset <= code.size() && sizeof(jump) <= code.size() - offset, "hook outside retail .text");
        std::memcpy(code.data() + offset, jump, sizeof(jump));
    };
    for (auto const &sig : signatures) patch(sig.address);
    for (unsigned va : external_hooks) patch(va);

    auto bytes = [&](unsigned va) -> const unsigned char * {
        unsigned const offset = va - text_va;
        return offset < code.size() ? code.data() + offset : image + (va - retail_image_base);
    };
    auto const sort = InspectSortY([&](unsigned begin, unsigned end) { return Fnv1aSpan(bytes(begin), end - begin); });
    Require(sort.object || sort.animation, ("No verified object or animation sort path with " + label).c_str());
    auto const paths = InspectRetail(PluginSettings{}, [&](unsigned begin, unsigned end, unsigned hash) {
        for (unsigned va = begin; va < end; ++va) hash = (hash ^ *bytes(va)) * 16777619u;
        return hash;
    }, [&](unsigned va) {
        unsigned word;
        std::memcpy(&word, bytes(va), sizeof(word));
        return word;
    });
    Require(paths.targeting && paths.whole_loop && paths.zone_filter && paths.sidebar
            && paths.dsurface_blit && paths.xsurface_blit && paths.xsurface_fill && paths.voxel_cache
            && paths.bullet_voxel_cache && paths.detach_bullet_fast && paths.ionblast_draw
            && paths.bullet_create_fast && paths.infantry_draw_fast && paths.unlimited_control
            && paths.unlimited_select && paths.arcing_fix && paths.fast_walk_fix
            && paths.ground_frame_cache && !paths.smooth_path_budget && paths.fast_syringe_hooks
            && paths.ground_spiral_fast && paths.ground_tile_cache && paths.smart_hunt_targeting
            && paths.fast_blitters && paths.detach_anim_fast && paths.fast_buffer_clear
            && paths.detach_object_fast && paths.fast_dirty_area
            && paths.parallel_blit_queue && paths.fast_lasers && paths.fast_radar && paths.fx_overdraw_dedup
            && paths.fast_alpha_shapes && paths.fast_vector_find
            && paths.fast_hier_path && paths.long_route_cache && paths.threat_bounds_fix,
            ("InspectRetail disabled required features with " + label).c_str());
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

void RetailBenchmark(const fs::path &path, const IMAGE_SECTION_HEADER &text) {
    auto image = LoadLibraryExW(path.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    Require(image != nullptr, "could not map the retail benchmark image");
    auto base = reinterpret_cast<std::uintptr_t>(image);
    auto const *bytes = reinterpret_cast<const unsigned char *>(image);
    auto word = [&](unsigned va) {
        std::uint32_t value;
        std::memcpy(&value, bytes + (va - retail_image_base), sizeof(value));
        return value;
    };
    unsigned previous_end = retail_image_base + text.VirtualAddress;
    for (const auto &block : direct_blocks) {
        Require(previous_end <= block.begin && block.begin < block.end
                && block.end <= retail_image_base + text.VirtualAddress + text.Misc.VirtualSize,
                "direct patch blocks overlap or fall outside retail .text");
        Require(Fnv1aSpan(bytes + (block.begin - retail_image_base), block.end - block.begin) == block.hash,
                "retail direct patch block hash differs");
        previous_end = block.end;
    }
    for (auto const &site : protected_sites) CheckDirectBlockOverlap(site.begin, site.end - site.begin, "protected site");
    for (auto const &sig : signatures) CheckDirectBlockOverlap(sig.address, sig.size, sig.name);
    auto global_access = [&](unsigned address, bool write) {
        auto const *code = bytes + text.VirtualAddress;
        for (unsigned i = 2; i + 4 <= text.Misc.VirtualSize; ++i) {
            if (word(retail_image_base + text.VirtualAddress + i) != address) continue;
            auto const op = code[i - 2], modrm = code[i - 1];
            if (modrm == (write ? 0xA3 : 0xA1)) return true;
            if ((modrm & 0xC7u) != 0x05u) continue;
            if (write ? (op == 0x89 || (op == 0xC7 && modrm == 0x05))
                      : (op == 0x8B || op == 0x3B || op == 0x39 || (op == 0x83 && modrm == 0x3D))) return true;
        }
        return false;
    };
    Require(global_access(0x00887324u, true), "retail TacticalMap write missing");
    Require(global_access(0x00B0CE30u, false) && global_access(0x00B0CE34u, false),
            "retail TacticalDimensions width or height read missing");
    Require(global_access(0x00A8E9B8u, false), "retail Anims ActiveCount read missing");
    Require(global_access(0x0087F6C0u, false), "retail AnimDrawer read missing");
    Require(global_access(0x00A8EB78u, false), "retail Options.DetailLevel read missing");
    Require(global_access(0x00886FA0u, false), "retail TacticalRect read missing");
    constexpr unsigned anim_type_init = 0x00427731u, brightness = 0x0042334Du;
    auto const *vt = bytes + (anim_type_init - retail_image_base);
    Require(vt[0] == 0xC7 && (vt[1] & 0xF8u) == 0 && word(anim_type_init + 2u) == 0x007E3608u,
            "retail AnimTypeClass vtable store differs");
    auto const *light = bytes + (brightness - retail_image_base);
    Require(light[0] == 0x0F && light[1] == 0xBF && (light[2] & 0xC0u) == 0x80u && word(brightness + 3u) == 0x10Au,
            "retail CellClass::Brightness signed word load differs");
    bool draws_shape = false;
    for (unsigned va = 0x00423000u; va < 0x00424000u; ++va) {
        if (bytes[va - retail_image_base] == 0xE8 && va + 5u + word(va + 1u) == 0x004AED70u) {
            draws_shape = true;
            break;
        }
    }
    Require(draws_shape && (word(0x004AF292u) & 0xFFFFFFu) == 0x0038C2u,
            "retail Draw_Shape call or ret 0x38 differs");
    Require(word(0x4CAC9Cu) == 0x008650BCu, "retail square root table address differs");
    constexpr std::uint8_t compare_sort_y[] = {
        0x56, 0x8B, 0xF1, 0x8B, 0x4C, 0x24, 0x08, 0x57, 0x8B, 0x01, 0xFF, 0x90, 0xB8, 0x00, 0x00, 0x00
    };
    Require(std::memcmp(bytes + (0x005F6220u - retail_image_base), compare_sort_y, sizeof(compare_sort_y)) == 0,
            "retail ObjectClass Sort_Y comparison opening bytes differ");
    static_assert(MISSION_HUNT == 15 && MISSION_ATTACK == 1 && MISSION_MOVE == 2 && MISSION_GUARD_AREA == 11);
    auto const *queue_begin = bytes + (0x004D5568u - retail_image_base);
    auto const *queue_end = bytes + (0x004D5578u - retail_image_base);
    constexpr std::uint8_t force[] = {0x6A, 1}, move[] = {0x6A, 2}, queue[] = {0xFF, 0x92, 0xE8, 1, 0, 0};
    auto const *push_force = std::search(queue_begin, queue_end, std::begin(force), std::end(force));
    auto const *push_move = std::search(push_force, queue_end, std::begin(move), std::end(move));
    Require(std::search(push_move, queue_end, std::begin(queue), std::end(queue)) != queue_end,
            "retail Hunt must queue a forced Move to the player base");
    static_assert(0xB9u == (unsigned(THREAT_RANGE) | THREAT_INFANTRY | THREAT_VEHICLES | THREAT_BUILDINGS | THREAT_BOATS));
    Require(word(0x007F61ACu) == 0x007414E0u, "UnitClass Approach_Target slot differs");
    Require(word(0x007EB594u) == 0x00522340u, "InfantryClass Approach_Target slot differs");
    auto check_field = [&](unsigned va, unsigned offset, const char *name) {
        auto const *op = bytes + (va - retail_image_base);
        if ((op[1] & 0xC0u) == 0x80u && word(va + 2u) == offset) return;
        char message[160];
        std::snprintf(message, sizeof(message), "retail %s at 0x%08X: expected +0x%X, got %02X %02X +0x%X",
                      name, va, offset, unsigned(op[0]), unsigned(op[1]), word(va + 2u));
        throw std::runtime_error(message);
    };
    check_field(0x006F7248u, 0xB4u, "WeaponTypeClass::Range");
    check_field(0x00772AA7u, 0x2A5u, "BulletTypeClass::IsAntiGround");
    check_field(0x006F72A2u, 0x2E4u, "BunkerLinkedItem");
    check_field(0x006F72C8u, 0x82u, "InOpenToppedTransport");
    check_field(0x006F706Eu, 0x1848u, "RulesClass::ElevationBonusCap");
    auto check_call = [&](unsigned va, unsigned target) {
        Require(bytes[va - retail_image_base] == 0xE8 && va + 5u + word(va + 1u) == target,
                "direct fast path call has a different retail target");
    };
    Require(word(0x007E2080u) == 0x007BB050u && word(0x007E2084u) == 0x007BB020u,
            "retail BSurface fill slots differ");
    Require(word(0x007EB058u + 0x1ACu) == 0x0051BF90u, "retail infantry CanEnterCell slot differs");
    constexpr std::uint8_t loco_enter[] = {0x33, 0xC0, 0xC2, 0x08, 0x00};
    constexpr std::uint8_t foot_enter[] = {
        0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x74, 0x06, 0x00, 0x00, 0x85, 0xC0, 0x74, 0x36,
        0x8A, 0x44, 0x24, 0x18, 0x84, 0xC0, 0x74, 0x2E
    };
    Require(std::memcmp(bytes + (0x0055ABF0u - retail_image_base), loco_enter, sizeof(loco_enter)) == 0,
            "retail LocomotionClass::Can_Enter_Cell bytes differ");
    Require(std::memcmp(bytes + (0x004D9C10u - retail_image_base), foot_enter, sizeof(foot_enter)) == 0,
            "retail FootClass::Can_Enter_Cell prefix differs");
    Require(word(0x007E7EB0u + 0x1Cu) == 0x0055ABF0u, "DriveLocomotionClass::Can_Enter_Cell slot differs");
    Require(word(0x007EACFCu + 0x1Cu) == 0x0055ABF0u, "HoverLocomotionClass::Can_Enter_Cell slot differs");
    Require(word(0x007F69F8u + 0x1Cu) == 0x0055ABF0u, "WalkLocomotionClass::Can_Enter_Cell slot differs");
    Require(word(0x007EDB6Cu + 0x1Cu) == 0x0055ABF0u, "MechLocomotionClass::Can_Enter_Cell slot differs");
    Require(word(0x007F2D8Cu + 0x1Cu) == 0x0055ABF0u, "ShipLocomotionClass::Can_Enter_Cell slot differs");
    Require(word(0x007ECD68u + 0x1Cu) == 0x0055ABF0u, "JumpjetLocomotionClass::Can_Enter_Cell slot differs");
    Require(word(0x007F5A24u + 0x1Cu) == 0x0072A090u, "TunnelLocomotionClass::Can_Enter_Cell override differs");
    constexpr std::uint8_t render_voxel[] = {0x8B, 0x44, 0x24, 0x0C, 0x81, 0xEC, 0x2C, 0x01, 0x00, 0x00};
    Require(std::memcmp(bytes + (0x00706ED0u - retail_image_base), render_voxel, sizeof(render_voxel)) == 0,
            "retail voxel renderer opening bytes differ");
    check_call(0x007068BBu, 0x00706ED0u);
    check_call(0x006E9281u, 0x006EAA90u);
    check_call(0x004B0647u, 0x004B2630u);
    check_call(0x004B0A79u, 0x004B2630u);
    for (unsigned va : {0x006F9440u, 0x006F95EDu, 0x006F97CEu, 0x006F9982u}) check_call(va, 0x006F8960u);
    for (unsigned va : {0x0046B0F6u, 0x00706F52u, 0x00707331u, 0x00749CBEu, 0x00749DA8u}) check_call(va, 0x00753E00u);
    auto inspect_cfg = [&](const PluginSettings &cfg, unsigned changed, bool patch_our_hooks = false) {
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
        }, [&](unsigned va) {
            unsigned const offset = changed - va;
            return word(va) ^ (offset < 4u ? 1u << (offset * 8u) : 0u);
        });
    };
    PluginSettings defaults{};
    auto original_paths = inspect_cfg(defaults, 0, false);
    auto hooked_paths = inspect_cfg(defaults, 0, true);
    Require(original_paths.stable && original_paths.whole_loop && original_paths.sidebar
            && original_paths.dsurface_blit && original_paths.xsurface_blit && original_paths.xsurface_fill
            && original_paths.voxel_cache && original_paths.layer_sort && original_paths.fast_sort_y
            && original_paths.reveal_area1 && original_paths.reveal_area3 && original_paths.parallel_sight
            && original_paths.bullet_voxel_cache && original_paths.detach_bullet_fast && original_paths.ionblast_draw
            && original_paths.bullet_create_fast && original_paths.infantry_draw_fast && original_paths.zone_filter
            && original_paths.unlimited_control && original_paths.unlimited_select && original_paths.arcing_fix
            && original_paths.fast_walk_fix && original_paths.ground_frame_cache && !original_paths.smooth_path_budget
            && original_paths.ground_spiral_fast && original_paths.ground_tile_cache && original_paths.smart_hunt_targeting
            && original_paths.fast_blitters && original_paths.detach_anim_fast && original_paths.fast_buffer_clear
            && original_paths.detach_object_fast && original_paths.fast_dirty_area
            && original_paths.parallel_blit_queue && original_paths.fast_lasers
            && original_paths.fast_radar && original_paths.fx_overdraw_dedup && original_paths.fast_alpha_shapes
            && original_paths.fast_vector_find && original_paths.fast_hier_path && original_paths.long_route_cache
            && original_paths.threat_bounds_fix && !original_paths.owner_check
            && original_paths.fast_syringe_hooks && original_paths.fast_regular_path
            && !original_paths.ai_unstuck_fix && original_paths.hunt_retention_fix,
            "retail paths disabled");
    Require(hooked_paths.stable && hooked_paths.whole_loop && hooked_paths.sidebar
            && hooked_paths.dsurface_blit && hooked_paths.xsurface_blit && hooked_paths.xsurface_fill
            && hooked_paths.voxel_cache && hooked_paths.layer_sort && hooked_paths.fast_sort_y
            && hooked_paths.reveal_area1 && hooked_paths.reveal_area3
            && hooked_paths.bullet_voxel_cache && hooked_paths.detach_bullet_fast && hooked_paths.ionblast_draw
            && hooked_paths.bullet_create_fast && hooked_paths.infantry_draw_fast && hooked_paths.zone_filter
            && hooked_paths.unlimited_control && hooked_paths.unlimited_select && hooked_paths.arcing_fix
            && hooked_paths.fast_walk_fix && hooked_paths.ground_frame_cache && !hooked_paths.smooth_path_budget
            && hooked_paths.ground_spiral_fast && hooked_paths.ground_tile_cache && hooked_paths.smart_hunt_targeting
            && hooked_paths.fast_blitters && hooked_paths.detach_anim_fast && hooked_paths.fast_buffer_clear
            && hooked_paths.detach_object_fast && hooked_paths.fast_dirty_area
            && hooked_paths.parallel_blit_queue && hooked_paths.fast_lasers
            && hooked_paths.fast_radar && hooked_paths.fx_overdraw_dedup && hooked_paths.fast_alpha_shapes
            && hooked_paths.fast_vector_find && hooked_paths.fast_hier_path && hooked_paths.long_route_cache
            && hooked_paths.threat_bounds_fix && hooked_paths.fast_syringe_hooks && hooked_paths.fast_regular_path
            && !hooked_paths.ai_unstuck_fix && hooked_paths.hunt_retention_fix,
            "installed Syringe hook bytes invalidated InspectRetail split hashes");
    Require(original_paths.wake_throttle == 1 && original_paths.Mask() == (0x6FFFFDFFFFFDull | smart_wake_mask)
            && original_paths.Mask() == hooked_paths.Mask(),
            "default retail feature mask changed after installing hooks");
    auto classic = defaults;
    classic.smart_hunt_targeting = false;
    auto const classic_paths = inspect_cfg(classic, 0);
    Require(!classic_paths.smart_hunt_targeting && classic_paths.Mask() == (0x2FFFFDFFFFFDull | smart_wake_mask),
            "disabling Smart Hunt did not restore the previous feature mask");
    auto budgeted = defaults;
    budgeted.smooth_path_budget = true;
    Require(inspect_cfg(budgeted, 0).Mask() == (0x6FFFFFFFFFFDull | smart_wake_mask)
            && inspect_cfg(budgeted, 0, true).Mask() == (0x6FFFFFFFFFFDull | smart_wake_mask),
            "enabled smooth path budget changed the wrong retail features");
    auto unstuck_cfg = defaults;
    unstuck_cfg.enable_ai_unstuck_fix = true;
    auto const unstuck_paths = inspect_cfg(unstuck_cfg, 0);
    Require(unstuck_paths.ai_unstuck_fix && unstuck_paths.Mask() == (0x7FFFFDFFFFFDull | smart_wake_mask)
            && inspect_cfg(unstuck_cfg, 0, true).Mask() == unstuck_paths.Mask(),
            "enabled AI unstuck fix changed the wrong retail features");
    for (unsigned va : {0x5190DFu, infantry_draw_hook + 6u, 0x519291u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 18)),
                "modified infantry code did not disable just the infantry draw hook");
    Require(inspect_cfg(defaults, 0x56D230u).Mask() == (original_paths.Mask() & ~(1ull << 19)),
            "modified zone lookup did not disable just the zone filter");
    Require(inspect_cfg(defaults, 0x646E90u).Mask() == (original_paths.Mask() & ~(1ull << 20)),
            "modified mission code did not disable just unlimited control");
    for (unsigned va : {0x6DA665u, 0x6DA66Eu})
        Require(inspect_cfg(defaults, va, true).unlimited_select, "Ares GroupAs disabled unlimited selection");
    for (unsigned va = 0x4ABCEBu; va < 0x4ABCF0u; ++va)
        Require(inspect_cfg(defaults, va, true).unlimited_select, "Phobos Select_Rubber_Band disabled unlimited selection");
    for (unsigned va : {0x4ABCC0u, 0x4ABCFBu, 0x6D9EF6u, reset_selectables_hook - 1u,
                        reset_selectables_hook + 10u, 0x6DA664u, 0x6DA66Fu})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 21)),
                "modified selectable code did not disable just unlimited selection");
    for (unsigned va = 0x6FECB2u; va < 0x6FECB8u; ++va)
        Require(inspect_cfg(defaults, va, true).arcing_fix, "Phobos ApplyGravity disabled the arcing fix");
    for (unsigned va : {0x48A8D7u, 0x6FECB1u, 0x6FECB8u, arcing_fire_hook - 1u, arcing_fire_hook + 7u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 22)),
                "modified projectile code did not disable just the arcing fix");
    Require(inspect_cfg(defaults, 0x75BD30u).Mask() == (original_paths.Mask() & ~(1ull << 23)),
            "modified walk code did not disable just the fast walk fix");
    Require(inspect_cfg(budgeted, 0x42C905u).Mask() == original_paths.Mask(),
            "modified pathfinding code did not disable just the smooth path budget");
    Require(inspect_cfg(defaults, 0x6F9388u).Mask() == (original_paths.Mask() & ~(1ull << 26)),
            "modified ground spiral code did not disable just the ground spiral fast path");
    constexpr auto blit_bits = (1ull << 28) | (1ull << 33) | (1ull << 36);
    for (unsigned va : {0x437858u, bit_blit_hook + 7u, 0x437D70u, rle_blit_hook + 7u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~blit_bits),
                "modified blitter code left a dependent render feature enabled");
    Require(inspect_cfg(defaults, 0x725A24u).Mask() == (original_paths.Mask() & ~(1ull << 29)),
            "modified animation detach code did not disable just the fast animation detach path");
    for (unsigned va : {zbuffer_set_hook + 5u, 0x7BCB45u, abuffer_set_hook + 5u, 0x410EC5u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 30)),
                "modified buffer clear code did not disable just the fast buffer clears");
    for (unsigned va : {0x5F5230u, 0x65AAC0u, 0x51AA10u, 0x7446E0u, 0x44E8F0u, 0x425150u,
                        0x71CFD0u, 0x62FE90u, 0x7077C0u, 0x707A46u, 0x707A51u,
                        0x707B08u, 0x707B0Fu, 0x707B18u, 0x707B1Fu, 0x707CADu, 0x4D9960u,
                        0x4D99A9u, 0x4D99B0u, 0x4D9A82u, 0x4D9A89u, 0x4D9BF4u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 31)),
                "modified object detach code did not disable just the object filter");
    for (unsigned va = 0x4684F7u; va <= 0x4684FCu; ++va)
        Require(inspect_cfg(defaults, va, true).detach_object_fast,
                "MOTrainer_MissilePointerExpired disabled fast object detach");
    for (unsigned va : {0x707A47u, 0x707A50u, 0x707B09u, 0x707B0Eu, 0x707B19u, 0x707B1Eu,
                        0x4D99AAu, 0x4D99AFu, 0x4D9A83u, 0x4D9A88u})
        Require(inspect_cfg(defaults, va).Mask() == original_paths.Mask(),
                "Ares detach hook disabled a retail path");
    for (unsigned va : {register_dirty_area_hook + 9u, 0x6D2B3Fu, 0x6D2B41u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 32)),
                "modified dirty area code did not disable just the dirty area hook");
    for (unsigned va : {begin_object_pass_hook + 6u, 0x6D9426u, flush_object_layer_hook + 6u,
                        flush_object_post_hook - 1u, flush_object_post_hook + 5u, 0x6D97BAu,
                        auto_flush_fill_hook + 6u, 0x4BB64Fu, auto_flush_line_hook + 7u, 0x4BA79Fu})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 33)),
                "modified object pass or flush code did not disable just the blit queue");
    for (unsigned va = 0x6D9427u; va < flush_object_layer_hook; ++va)
        Require(inspect_cfg(defaults, va, true).Mask() == original_paths.Mask(),
                "Ares object layer hook disabled a retail path");
    for (unsigned va : {fast_rgb_line_hook + 7u, 0x4BE9B3u, 0x4BE9B6u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 34)),
                "modified laser code did not disable just the laser path");
    for (unsigned va : {radar_background_hook + 6u, 0x655248u, 0x655249u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 35)),
                "modified radar code did not disable just the radar path");
    for (unsigned va : {0x421534u, alpha_shape_draw_hook + 5u, 0x421698u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 37)),
                "modified alpha shape code did not disable just the alpha shape path");
    Require(inspect_cfg(defaults, 0x42152Cu, true).fast_alpha_shapes,
            "Ares hook disabled fast alpha shapes");
    for (unsigned va : {vector_find_ptr_hook + 6u, 0x4E0575u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 38)),
                "modified vector search code did not disable just the fast vector find path");
    for (unsigned va : {astar_reset_hook + 8u, unreg_subzone_hook + 7u, reg_subzone_hook + 7u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~((1ull << 39) | (1ull << 40))),
                "modified topology code did not disable both dependent path features");
    Require(inspect_cfg(defaults, find_path_hier_hook + 6u).Mask() == (original_paths.Mask() & ~(1ull << 39)),
            "modified hierarchical search did not disable just the fast hierarchical path");
    for (unsigned va : {0x4D3E10u, basic_path_reuse_hook + 7u, basic_path_store_hook + 9u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 40)),
                "modified basic path code did not disable just the long route cache");
    for (unsigned va : {0x4FA2E7u, adjust_threat_hook + 6u, 0x4FA349u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~(1ull << 41)),
                "modified threat adjustment code did not disable just the threat bounds fix");
    for (unsigned va : {find_path_regular_hook + 7u, 0x429E9Bu, 0x42A45Du, 0x4CAC9Cu, 0x4CAC9Fu}) {
        auto const changed = inspect_cfg(defaults, va);
        Require(!changed.fast_regular_path && changed.Mask() == (original_paths.Mask() & ~(1ull << 43)),
                "modified regular search did not disable just the fast regular path");
    }
    for (unsigned va = 0x4D8F40u; va < 0x4D8F45u; ++va)
        Require(inspect_cfg(defaults, va, true).hunt_retention_fix,
                "Phobos OverrideMission hook disabled the Hunt retention fix");
    for (unsigned va : {0x4D8F4Cu, 0x4DB9B9u, 0x5B3650u, 0x738D00u, 0x70F850u, 0x70F871u}) {
        auto const changed = inspect_cfg(defaults, va);
        Require(!changed.hunt_retention_fix && changed.Mask() == (original_paths.Mask() & ~(1ull << 45)),
                "modified mission code did not disable just the Hunt retention fix");
        Require(inspect_cfg(unstuck_cfg, va).ai_unstuck_fix,
                "modified Hunt retention code disabled the AI unstuck fix");
    }
    for (unsigned va = 0x6E9443u; va <= 0x6E944Au; ++va)
        Require(inspect_cfg(unstuck_cfg, va, true).ai_unstuck_fix,
                "Ares/Phobos TeamClass::AI hook disabled the AI unstuck fix");
    for (unsigned va : {0x6E9146u, 0x6EA870u, 0x4B2E85u, 0x4B2EA9u, 0x4D415Cu}) {
        auto const changed = inspect_cfg(unstuck_cfg, va);
        Require(!changed.ai_unstuck_fix && changed.Mask() == (unstuck_paths.Mask() & ~(1ull << 44)),
                "modified team, drive or mission code did not disable just the AI unstuck fix");
    }
    for (unsigned va = 0x4FA2E0u; va < 0x4FA2E7u; ++va)
        Require(inspect_cfg(defaults, va, true).threat_bounds_fix,
                "Ares threat adjustment hook disabled the threat bounds fix");
    auto const vtable_patch = inspect_cfg(defaults, 0x7F5C70u, true);
    Require(!vtable_patch.stable && vtable_patch.fast_sort_y && vtable_patch.layer_sort,
            "unrelated vtable edit changed the Sort_Y gate or bypassed the scorer guard");
    Require(!inspect_cfg(defaults, 0x5F6BD0u).fast_sort_y, "modified Sort_Y code accepted");
    auto sort_gate = [&](unsigned changed, bool object, bool animation, bool building) {
        auto const sort = InspectSortY([&](unsigned begin, unsigned end) {
            return Fnv1aSpan(bytes + (begin - retail_image_base), end - begin) ^ unsigned(changed == begin);
        });
        Require(sort.object == object && sort.animation == animation && sort.building == building,
                "Sort_Y validation mixed independent class implementations");
    };
    sort_gate(0x5F6BD0u, false, true, true);
    sort_gate(0x422BC0u, true, false, true);
    sort_gate(0x422BE0u, true, false, true);
    sort_gate(0x449410u, true, true, false);
    sort_gate(0x459EF0u, true, true, false);
    sort_gate(0x41BE00u, false, false, true);
    sort_gate(0x5F65A0u, false, false, true);
    Require(!inspect_cfg(defaults, bullet_create_hook + 6u).bullet_create_fast,
            "modified bullet creation code accepted");
    for (unsigned va : {bullet_voxel_hook + 6u, bullet_voxel_store_hook + 6u, 0x4AF2A0u, 0x753C70u})
        Require(!inspect_cfg(defaults, va).bullet_voxel_cache, "modified bullet voxel code accepted");
    for (unsigned va : {0x725917u, detach_bullet_hook + 5u})
        Require(inspect_cfg(defaults, va).Mask() == (original_paths.Mask() & ~((1ull << 15) | (1ull << 31))),
                "modified shared detach loop did not disable both detach paths");
    for (unsigned va : {0x53D850u, ionblast_draw_hook + 5u, 0x53D580u})
        Require(!inspect_cfg(defaults, va).ionblast_draw, "modified ion code accepted");
    Require(inspect_cfg(defaults, 0x725961u).detach_bullet_fast, "post-detach hook disabled bullet path");

    auto scorer_patch = inspect_cfg(defaults, 0x6F7D3D);
    auto layer_patch = inspect_cfg(defaults, 0x6F9D13);
    auto combat_dmg_patch = inspect_cfg(defaults, 0x6F398E);
    auto ext_text_patch = inspect_cfg(defaults, 0x410000);
    auto ares_sort_patch = inspect_cfg(defaults, 0x551A30);
    auto ares_rev1_patch = inspect_cfg(defaults, 0x5673A0);
    auto ares_rev3_patch = inspect_cfg(defaults, 0x567DA0);
    Require(!scorer_patch.stable && scorer_patch.whole_loop && scorer_patch.sidebar, "patched scorer bypassed");
    Require(!layer_patch.whole_loop && !layer_patch.zone_filter && layer_patch.targeting && layer_patch.sidebar,
            "patched layer bypassed");
    Require(combat_dmg_patch.whole_loop && combat_dmg_patch.stable, "Combat_Damage hook killed whole_loop");
    Require(ext_text_patch.whole_loop && ext_text_patch.stable, "external .text hook killed stable path");
    Require(!ares_sort_patch.layer_sort && ares_sort_patch.voxel_cache, "LayerClass::Sort entry hook not detected");
    Require(!ares_rev1_patch.reveal_area1 && ares_rev1_patch.reveal_area3, "RevealArea1 entry hook not detected");
    Require(!ares_rev3_patch.reveal_area3 && ares_rev3_patch.reveal_area1, "RevealArea3 entry hook not detected");

    PluginSettings no_combat{};
    no_combat.enable_combat = false;
    auto const combat_gated = inspect_cfg(no_combat, 0);
    Require(combat_gated.fast_blitters && combat_gated.fast_buffer_clear && !combat_gated.detach_anim_fast
            && !combat_gated.detach_object_fast && !combat_gated.fast_vector_find && combat_gated.fast_dirty_area
            && combat_gated.parallel_blit_queue && combat_gated.fast_lasers
            && combat_gated.fast_radar && combat_gated.fx_overdraw_dedup && combat_gated.fast_alpha_shapes
            && combat_gated.fast_hier_path && combat_gated.long_route_cache && combat_gated.threat_bounds_fix,
            "combat INI gating mismatch");

    PluginSettings no_render{};
    no_render.enable_render = false;
    auto const render_gated = inspect_cfg(no_render, 0);
    Require(!render_gated.fast_blitters && !render_gated.fast_buffer_clear && render_gated.detach_anim_fast
            && render_gated.detach_object_fast && render_gated.fast_vector_find && !render_gated.fast_dirty_area
            && !render_gated.parallel_blit_queue && !render_gated.fast_lasers
            && !render_gated.fast_radar && !render_gated.fx_overdraw_dedup && !render_gated.fast_alpha_shapes
            && render_gated.fast_hier_path && render_gated.long_route_cache && render_gated.threat_bounds_fix,
            "render INI gating mismatch");
    no_render.enable_combat = false;
    no_render.enable_parallel_sight = false;
    auto gated = inspect_cfg(no_render, 0);
    Require(!gated.targeting && !gated.sidebar && !gated.dsurface_blit && !gated.xsurface_blit
            && !gated.xsurface_fill && !gated.voxel_cache && !gated.layer_sort && !gated.parallel_sight
            && !gated.bullet_voxel_cache && !gated.detach_bullet_fast && !gated.ionblast_draw
            && !gated.bullet_create_fast && !gated.infantry_draw_fast && !gated.zone_filter
            && gated.reveal_area1 && gated.reveal_area3 && gated.unlimited_control && gated.unlimited_select
            && gated.arcing_fix && gated.fast_walk_fix && !gated.ground_frame_cache && !gated.smooth_path_budget
            && gated.fast_hier_path && gated.long_route_cache && gated.threat_bounds_fix
            && gated.fast_syringe_hooks && gated.fast_regular_path
            && !gated.ground_spiral_fast && !gated.ground_tile_cache && !gated.smart_hunt_targeting
            && !gated.fast_blitters && !gated.detach_anim_fast && !gated.fast_buffer_clear
            && !gated.detach_object_fast && !gated.fast_vector_find && !gated.fast_dirty_area && !gated.parallel_blit_queue
            && !gated.fast_lasers && !gated.fast_radar && !gated.fx_overdraw_dedup && !gated.fast_alpha_shapes,
            "subsystem INI gating mismatch");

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
    std::bitset<std::size(signatures)> found;
    unsigned hosts = 0;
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
                auto const hook = reinterpret_cast<unsigned (__cdecl *)(SyringeRegisters *)>(entry);
                if (sig->address == walk_arrive_hook || sig->address == mech_arrive_hook) {
                    bool const walk = sig->address == walk_arrive_hook;
                    unsigned const threshold = walk ? 17u : 16u;
                    for (unsigned distance : {0u, threshold - 1u, 0xFFFFFFFFu}) {
                        regs.EAX = distance;
                        Require(hook(&regs) == (walk ? 0x0075BD79u : 0x005B11E6u),
                                "arrival fallback missed the signed fall-through path");
                    }
                    regs.EAX = threshold;
                    Require(hook(&regs) == (walk ? 0x0075BF85u : 0x005B14AAu),
                            "arrival fallback missed the movement branch at the threshold");
                } else {
                    Require(hook(&regs) == 0, "hook touched non-game process");
                }
                auto const index = static_cast<std::size_t>(sig - signatures);
                Require(!found.test(index), "duplicate hook");
                found.set(index);
                CheckDirectBlockOverlap(h.hook_addr, h.hook_size, sig->name);
                for (auto v : protected_sites)
                    Require(h.hook_addr >= v.end || h.hook_addr + h.hook_size <= v.begin, "hook collision");
            } else {
                auto &host = *reinterpret_cast<const SyringeHost *>(record);
                Require(host.host_checksum == 0x098465B3 && string_is(host.host_name, "gamemd"), "bad host descriptor");
                ++hosts;
            }
        }
    }
    Require(found.all() && hosts == 1, "missing Syringe sections or descriptors");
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
    auto inspect_mod = reinterpret_cast<std::uint64_t (__cdecl *)(const void *, std::uint64_t)>(
        GetProcAddress(handle, "MTSyringeInspectModule"));
    Require(inspect_mod != nullptr && inspect_mod(nullptr, 0) == 0, "MTSyringeInspectModule export missing");
    fs::remove(L".\\RA2MD.INI");
    fs::remove(L".\\RA2MO.INI");
    auto const retail_text = RetailBytes(retail);
    Require(retail_text || external_dlls.empty(), "external hook inspection requires a recognized retail image");
    if (retail_text) {
        auto mapped = LoadLibraryExW(retail.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
        Require(mapped != nullptr, "could not map retail image for DLL inspection");
        auto const mapped_base = reinterpret_cast<const void *>(reinterpret_cast<std::uintptr_t>(mapped) & ~3u);
        auto const disk_bytes = fs::file_size(retail);
        RetailPaths expected{};
        expected.targeting = expected.whole_loop = expected.stable = true;
        expected.sidebar = expected.dsurface_blit = expected.xsurface_blit = expected.xsurface_fill = true;
        expected.voxel_cache = expected.layer_sort = expected.fast_sort_y = true;
        expected.reveal_area1 = expected.reveal_area3 = expected.parallel_sight = true;
        expected.bullet_voxel_cache = expected.detach_bullet_fast = expected.ionblast_draw = true;
        expected.bullet_create_fast = expected.infantry_draw_fast = expected.zone_filter = true;
        expected.unlimited_control = expected.unlimited_select = expected.arcing_fix = expected.fast_walk_fix = true;
        expected.ground_frame_cache = true;
        expected.smooth_path_budget = false;
        expected.ground_spiral_fast = expected.ground_tile_cache = true;
        expected.fast_blitters = expected.detach_anim_fast = expected.fast_buffer_clear = true;
        expected.detach_object_fast = expected.fast_dirty_area = true;
        expected.parallel_blit_queue = expected.fast_lasers = expected.fast_radar = expected.fx_overdraw_dedup = true;
        expected.fast_alpha_shapes = expected.fast_vector_find = true;
        expected.fast_hier_path = expected.long_route_cache = expected.threat_bounds_fix = true;
        expected.fast_syringe_hooks = expected.fast_regular_path = true;
        expected.ai_unstuck_fix = false;
        expected.hunt_retention_fix = expected.smart_hunt_targeting = true;
        Require(expected.Mask() == (0x6FFFFDFFFFFDull | smart_wake_mask) && inspect_mod(mapped_base, disk_bytes) == expected.Mask(),
                "DLL MTSyringeInspectModule disabled retail gamemd.exe features");
        auto check_wake = [&](const wchar_t *file, const wchar_t *section, const wchar_t *value, int mode) {
            Require(WritePrivateProfileStringW(section, L"WakeThrottle", value, file) != FALSE, "wake INI write failed");
            auto const mask = (expected.Mask() & ~smart_wake_mask) | (std::uint64_t(mode) << 47);
            Require(inspect_mod(mapped_base, disk_bytes) == mask, "ReadSettings lost wake mode, precedence or clamp");
        };
        check_wake(L".\\RA2MO.INI", L"MultiThreading", L"0", 0);
        check_wake(L".\\RA2MD.INI", L"MultiThreading", L"2", 2);
        check_wake(L".\\RA2ModernMT.ini", L"MultiThreading", L"1", 1);
        check_wake(L".\\RA2ModernMT.ini", L"RA2ModernMT", L"0", 0);
        check_wake(L".\\RA2ModernMT.ini", L"RA2ModernMT", L"2", 2);
        check_wake(L".\\RA2ModernMT.ini", L"RA2ModernMT", L"-7", 0);
        check_wake(L".\\RA2ModernMT.ini", L"RA2ModernMT", L"99", 2);
        fs::remove(L".\\RA2ModernMT.ini");
        fs::remove(L".\\RA2MD.INI");
        fs::remove(L".\\RA2MO.INI");
        for (const auto &ext : external_dlls) {
            Require(fs::exists(ext), "external Syringe plugin DLL not found");
            std::ifstream in(ext, std::ios::binary);
            std::vector<char> ext_bytes{std::istreambuf_iterator<char>(in), {}};
            auto const label = ext.filename().string();
            auto const hooks = CheckExternalHookSection(ext_bytes, label.c_str());
            CheckPatchedRetail(mapped_base, *retail_text, hooks, label);
            std::printf("Verified 0 hook overlaps against %s (%zu .syhks00 entries)\n", label.c_str(), hooks.size());
        }
        Require(inspect_mod(mapped_base, 123) == 0, "DLL MTSyringeInspectModule accepted wrong file size");
        Require(WritePrivateProfileStringW(L"MultiThreading", L"EnableMultithreadedRender", L"false", L".\\RA2MD.INI") != FALSE,
                "INI render disable write failed");
        RetailPaths no_render_expected = expected;
        no_render_expected.sidebar = no_render_expected.dsurface_blit = no_render_expected.xsurface_blit = false;
        no_render_expected.xsurface_fill = no_render_expected.voxel_cache = no_render_expected.layer_sort = false;
        no_render_expected.fast_sort_y = false;
        no_render_expected.fast_blitters = no_render_expected.fast_buffer_clear = no_render_expected.fast_dirty_area = false;
        no_render_expected.parallel_blit_queue = no_render_expected.fx_overdraw_dedup = false;
        no_render_expected.fast_lasers = no_render_expected.fast_radar = false;
        no_render_expected.fast_alpha_shapes = false;
        no_render_expected.bullet_voxel_cache = no_render_expected.ionblast_draw = no_render_expected.infantry_draw_fast = false;
        Require((no_render_expected.Mask() & (1u << 17)) != 0
                && inspect_mod(mapped_base, disk_bytes) == no_render_expected.Mask(),
                "DLL MTSyringeInspectModule ignored RA2MD.INI render gate");
        fs::remove(L".\\RA2MD.INI");
        auto check_gate = [&](const wchar_t *key, unsigned bit, std::uint64_t dependent_bits = 0) {
            Require(WritePrivateProfileStringW(L"MultiThreading", key, L"false", L".\\RA2MD.INI") != FALSE,
                    "individual hook INI write failed");
            Require(inspect_mod(mapped_base, disk_bytes) == (expected.Mask() & ~((1ull << bit) | dependent_bits)),
                    "individual hook INI gate mismatch");
            fs::remove(L".\\RA2MD.INI");
        };
        check_gate(L"EnableSyringeBulletVoxelCache", 14);
        check_gate(L"EnableSyringeDetachBulletFast", 15, 1ull << 31);
        check_gate(L"EnableSyringeIonBlastDraw", 16);
        check_gate(L"EnableSyringeBulletCreateFast", 17);
        check_gate(L"EnableInfantryDrawFast", 18);
        check_gate(L"EnableUnlimitedControl", 20);
        check_gate(L"EnableUnlimitedSelect", 21);
        check_gate(L"EnableArcingFix", 22);
        check_gate(L"EnableFastWalkFix", 23);
        check_gate(L"EnableGroundFrameCache", 24, (1ull << 26) | (1ull << 27) | (1ull << 46));
        Require(WritePrivateProfileStringW(L"MultiThreading", L"EnableSmoothPathBudget", L"true", L".\\RA2MD.INI") != FALSE
                && inspect_mod(mapped_base, disk_bytes) == (0x6FFFFFFFFFFDull | smart_wake_mask),
                "DLL MTSyringeInspectModule ignored the smooth path budget opt-in");
        fs::remove(L".\\RA2MD.INI");
        check_gate(L"EnableGroundSpiralFast", 26);
        check_gate(L"EnableGroundTileCache", 27);
        check_gate(L"EnableFastBlitters", 28, (1ull << 33) | (1ull << 36));
        check_gate(L"EnableDetachAnimFast", 29);
        check_gate(L"EnableFastBufferClear", 30);
        check_gate(L"EnableDetachObjectFast", 31);
        check_gate(L"EnableFastDirtyArea", 32);
        check_gate(L"EnableParallelBlitQueue", 33);
        check_gate(L"EnableFastLasers", 34);
        check_gate(L"EnableFastRadar", 35);
        check_gate(L"EnableFxOverdrawDedup", 36);
        check_gate(L"EnableFastAlphaShapes", 37);
        check_gate(L"EnableFastVectorFind", 38);
        check_gate(L"EnableFastHierPath", 39);
        check_gate(L"EnableLongRouteCache", 40);
        check_gate(L"EnableThreatBoundsFix", 41);
        check_gate(L"EnableFastSyringeHooks", 42, smart_wake_mask);
        check_gate(L"EnableFastRegularPath", 43);
        Require(WritePrivateProfileStringW(L"MultiThreading", L"EnableAIUnstuckFix", L"true", L".\\RA2MD.INI") != FALSE
                && inspect_mod(mapped_base, disk_bytes) == (0x7FFFFDFFFFFDull | smart_wake_mask),
                "DLL MTSyringeInspectModule ignored the AI unstuck opt-in");
        fs::remove(L".\\RA2MD.INI");
        check_gate(L"EnableHuntRetentionFix", 45);
        check_gate(L"EnableSmartHuntTargeting", 46);
        Require(WritePrivateProfileStringW(L"RA2ModernMT", L"EnableSmartHuntTargeting", L"false", L".\\RA2ModernMT.ini")
                && inspect_mod(mapped_base, disk_bytes) == (0x2FFFFDFFFFFDull | smart_wake_mask),
                "RA2ModernMT.ini did not disable Smart Hunt independently");
        Require(WritePrivateProfileStringW(L"RA2ModernMT", L"EnableHuntRetentionFix", L"false", L".\\RA2ModernMT.ini")
                && inspect_mod(mapped_base, disk_bytes) == (expected.Mask() & ~((1ull << 45) | (1ull << 46))),
                "RA2ModernMT.ini did not disable both Hunt options");
        fs::remove(L".\\RA2ModernMT.ini");
        Require(WritePrivateProfileStringW(L"MultiThreading", L"EnableArcingFix", L"true", L".\\RA2MD.INI") != FALSE
                && WritePrivateProfileStringW(L"MultiThreading", L"EnableArcingFix", L"false", L".\\RA2ModernMT.ini") != FALSE,
                "arcing fix INI writes failed");
        Require(inspect_mod(mapped_base, disk_bytes) == (expected.Mask() & ~(1ull << 22)),
                "RA2ModernMT.ini did not override RA2MD.INI");
        fs::remove(L".\\RA2ModernMT.ini");
        fs::remove(L".\\RA2MD.INI");
        FreeLibrary(mapped);
    }
    Require(FreeLibrary(handle) != FALSE, "DLL unload failed");
    if (retail_text) RetailBenchmark(retail, *retail_text);
}
#endif
}

int __cdecl wmain(int argc, wchar_t **argv) {
    try {
        FastSyringeTrampolineTest();
        Avx2AndFastPathTests();
        Targeting();
        FastVectorFind();
        FastBuildingAnimFind();
        AntiStutterBudgetAndCache();
        GroundFrameCacheSpatialTest();
        TargetLockTableTest();
        CrossZoneReachTest();
        SmartHuntTrampolineTest();
        SmartHuntScoringTest();
        HuntShortlistTest();
        TileCacheSmartTest();
        HuntLockConcentrationTest();
        AIUnstuckTrackerTest();
        ThreatRegionBounds();
        RegularPathHeapAndScratchTest();
        FlowFieldCacheTest();
        InfantryFlowFieldTest();
        FlowFieldSurroundedTargetTest();
        FlowFieldOpenStepTest();
        FlowFieldCongestionTest();
        DriveStallTrackerTest();
        PathCaches();
        Presentation();
        DirtyAreas();
        SurfaceBlitAndFill();
        FastBlittersBitExact();
        FastAlphaShapeDraw16BitExact();
        FastRGBLineBitExact();
        BlitQueueTargetIsolation();
        BlitQueueBounds();
        BlitQueueScratchGrowth();
        ParallelBlitQueueBitExact();
        BlitQueueTrimAndBands(false);
        BlitQueueTrimAndBands(true);
        WakeThrottleTest();
        FxOverdrawLimits();
        RadarDirtyCells();
        VoxelSurfaceDirtyTrackerTest();
        VoxelDrawnBoundsTest();
        VoxelPinTest();
        VoxelZeroBackingTest();
        VoxelSubrectClearTest();
        VoxelLayersBitExact();
        VoxelPoseRemapTest();
        VoxelCacheAndSort();
        BulletVoxels();
        ArcingBallistics();
        FastWalkMovement();
        IonBlasts();
        UnlimitedControlAndSelect();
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
