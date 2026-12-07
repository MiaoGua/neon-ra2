// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

struct SyringeRegisters {
    std::uint32_t origin, flags, EDI, ESI, EBP, ESP, EBX, EDX, ECX, EAX;
};

struct SyringeHandshakeInfo {
    std::int32_t cbSize, num_hooks;
    std::uint32_t checksum, exeFilesize, exeTimestamp, exeCRC;
    std::int32_t cchMessage;
    char *Message;
};

struct alignas(16) SyringeHook {
    std::uint32_t hook_addr, hook_size;
    const char *hook_name;
};

struct alignas(16) SyringeHost {
    std::uint32_t host_checksum;
    const char *host_name;
};

#ifdef RA2ModernMT_EXPORTS
#define RA2_SYRINGE_EXPORT __declspec(dllexport)
#else
#define RA2_SYRINGE_EXPORT
#endif

extern "C" RA2_SYRINGE_EXPORT long __cdecl SyringeHandshake(SyringeHandshakeInfo *);

namespace SyringeFeatures {
extern "C" {
    extern RA2_SYRINGE_EXPORT bool ESPModification;
    extern RA2_SYRINGE_EXPORT bool ZFPreservation;
    extern RA2_SYRINGE_EXPORT bool ReladdrInstructionFixup;
}
}
#undef RA2_SYRINGE_EXPORT

static_assert(sizeof(SyringeRegisters) == 40 && offsetof(SyringeRegisters, ESP) == 20);
static_assert(sizeof(SyringeHook) == 16 && sizeof(SyringeHost) == 16);
#ifdef _M_IX86
static_assert(sizeof(SyringeHandshakeInfo) == 32 && offsetof(SyringeHandshakeInfo, Message) == 28);
static_assert(offsetof(SyringeHook, hook_name) == 8 && offsetof(SyringeHost, host_name) == 4);
#endif

namespace ra2mt {

inline constexpr std::uint32_t ground_hook = 0x006F9C7A;
inline constexpr std::uint32_t sidebar_hook = 0x006A73B1;
inline constexpr std::uint32_t dsurface_blit_hook = 0x004BB52E;
inline constexpr std::uint32_t xsurface_blit_hook = 0x007BBDB4;
inline constexpr std::uint32_t xsurface_fill_hook = 0x007BB161;
inline constexpr std::uint32_t voxel_blit_hook = 0x00707480;
inline constexpr std::uint32_t voxel_reset_hook = 0x005F99E0;
inline constexpr std::uint32_t layer_sort_hook = 0x00551A41;
inline constexpr std::uint32_t reveal_area1_hook = 0x00567602;
inline constexpr std::uint32_t reveal_area3_hook = 0x00567E9A;

inline constexpr std::uint32_t retail_image_base = 0x00400000;
inline constexpr std::uint32_t retail_min_image_size = 0x00793000;

inline constexpr std::size_t parallel_min_bytes = 256u * 1024u;
inline constexpr int layer_sort_parallel_min = 1024;

inline bool RetailFileIdentity(std::uint32_t stamp, std::uint64_t size) {
    return stamp == 0x3BDF544E && (size == 4813072 || size == 4816864 || size == 5286208);
}

inline bool CompatibleRetailPe(std::uint32_t image_base, std::uint32_t size_of_image,
                               std::uint32_t stamp, std::uint64_t file_size, bool allow_unknown) {
    return image_base == retail_image_base && size_of_image >= retail_min_image_size
        && (allow_unknown || RetailFileIdentity(stamp, file_size));
}

// Resume at TEST AL,AL with the register values produced by the retail owner lookup.
inline void OwnerResult(SyringeRegisters &r, std::uint32_t items, std::uint32_t object,
                        std::uint32_t house, std::uint32_t owner, int house_id, int owner_id, unsigned allies) {
    r.EDI = object;
    r.EDX = items;
    r.ECX = object;
    r.EAX = owner;
    bool allied = true;
    if (owner != house) {
        r.EAX = owner_id;
        r.ECX = house_id;
        if (house_id != owner_id) {
            allied = false;
            if (owner_id != -1) {
                r.ECX = owner_id;
                r.EDX = 1u << (static_cast<unsigned>(owner_id) & 31);
                r.EAX = allies;
                allied = (allies & r.EDX) != 0;
            }
        }
    }
    r.EAX = (r.EAX & ~0xFFu) | static_cast<unsigned>(allied);
}

struct PluginSettings {
    bool allow_unknown = false;
    bool enable_combat = true;
    bool enable_render = true;
    bool enable_parallel_sight = true;
    bool targeting = true;
    bool owner_check = false;
    bool present = true;
    bool surface_blit = true;
    bool dsurface_blit = true;
    bool xsurface_blit = true;
    bool surface_fill = true;
    bool voxel_cache = true;
    bool layer_sort = true;
    bool reveal = true;
    int workers = 0;

    bool EffectiveTargeting() const { return enable_combat && targeting; }
    bool EffectiveOwnerCheck() const { return EffectiveTargeting() && owner_check; }
    bool EffectiveSidebar() const { return enable_render && present; }
    bool EffectiveDSurfaceBlit() const { return enable_render && surface_blit && dsurface_blit; }
    bool EffectiveXSurfaceBlit() const { return enable_render && surface_blit && xsurface_blit; }
    bool EffectiveXSurfaceFill() const { return enable_render && surface_fill; }
    bool EffectiveVoxelCache() const { return enable_render && voxel_cache; }
    bool EffectiveLayerSort() const { return enable_render && layer_sort; }
    bool EffectiveReveal() const { return reveal; }
};

struct RetailPaths {
    bool targeting = false, owner_check = false, whole_loop = false, stable = false;
    bool sidebar = false, dsurface_blit = false, xsurface_blit = false, xsurface_fill = false;
    bool voxel_cache = false, layer_sort = false, fast_sort_y = false;
    bool reveal_area1 = false, reveal_area3 = false, parallel_sight = false;

    bool AnyParallel() const {
        return whole_loop || sidebar || dsurface_blit || xsurface_blit || xsurface_fill
            || layer_sort || parallel_sight;
    }

    std::uint32_t Mask() const {
        return (std::uint32_t(targeting) << 0) | (std::uint32_t(owner_check) << 1)
            | (std::uint32_t(whole_loop) << 2) | (std::uint32_t(stable) << 3)
            | (std::uint32_t(sidebar) << 4) | (std::uint32_t(dsurface_blit) << 5)
            | (std::uint32_t(xsurface_blit) << 6) | (std::uint32_t(xsurface_fill) << 7)
            | (std::uint32_t(voxel_cache) << 8) | (std::uint32_t(layer_sort) << 9)
            | (std::uint32_t(fast_sort_y) << 10) | (std::uint32_t(reveal_area1) << 11)
            | (std::uint32_t(reveal_area3) << 12) | (std::uint32_t(parallel_sight) << 13);
    }
};

// Excludes patched hook spans so runtime code hashes remain stable after installation.
template<class Hash, class Word>
RetailPaths InspectRetail(const PluginSettings &s, Hash hash, Word word) {
    auto span = [&](unsigned begin, unsigned end) { return hash(begin, end, 2166136261u); };
    RetailPaths p;
    p.targeting = s.EffectiveTargeting() && span(ground_hook + 6, 0x6F9C97) == 0x82A8E039
        && span(0x4F9A50, 0x4F9AE0) == 0xF4E3BE9C && span(0x6F9DC0, 0x6F9DC7) == 0x45E101CC;
    p.owner_check = p.targeting && s.EffectiveOwnerCheck();
    p.whole_loop = p.targeting && span(ground_hook + 6, 0x6F9DA1) == 0x3964124D;
    p.stable = p.whole_loop && span(0x6F7CA0, 0x6F8960) == 0x7F0B39DD
        && span(0x7E1608, 0x811074) == 0x23795907;

    bool const dsurf_ok = span(0x4BB080, 0x4BB0CB) == 0x05DAA5A6
        && span(0x4BB0D0, dsurface_blit_hook) == 0xA75869A0
        && span(dsurface_blit_hook + 8, 0x4BB5E7) == 0x3D0E4C83
        && span(0x411510, 0x411534) == 0x029323A7
        && word(0x7E85D4 + 8) == 0x4BB080 && word(0x7E85D4 + 0xC) == 0x4BB0D0
        && word(0x7E85D4 + 0x78) == 0x411510;
    p.sidebar = s.EffectiveSidebar() && dsurf_ok && span(sidebar_hook + 6, 0x6A7488) == 0x58E63BA8;
    p.dsurface_blit = s.EffectiveDSurfaceBlit() && dsurf_ok;

    bool const clip_ok = span(0x7BBE20, 0x7BBFE5) == 0x1659B940;
    bool const bsurf_ok = span(0x411570, 0x41164E) == 0xEFCE86BA
        && word(0x7E2070 + 0x5C) == 0x4115F0 && word(0x7E2070 + 0x60) == 0x411570
        && word(0x7E2070 + 0x70) == 0x411630;
    p.xsurface_blit = s.EffectiveXSurfaceBlit() && clip_ok && bsurf_ok
        && span(0x7BBCF0, xsurface_blit_hook) == 0xA9A2EC8A
        && span(xsurface_blit_hook + 7, 0x7BBE16) == 0x570AB2F7;
    p.xsurface_fill = s.EffectiveXSurfaceFill() && bsurf_ok
        && span(0x7BB050, xsurface_fill_hook) == 0x3BCA954C
        && span(xsurface_fill_hook + 7, 0x7BB33C) == 0x83422CC7;
    p.voxel_cache = s.EffectiveVoxelCache() && clip_ok && bsurf_ok
        && span(voxel_blit_hook + 6, 0x70774E) == 0xC194E5E0
        && span(0x490E50, 0x4910D0) == 0x9CF0DDF1
        && span(voxel_reset_hook + 5, 0x5F9AD2) == 0x5F29C60F;

    p.layer_sort = s.EffectiveLayerSort()
        && span(0x551A30, layer_sort_hook) == 0x4EB1C684
        && span(layer_sort_hook + 7, 0x551A85) == 0x2B1BD7DE;
    p.fast_sort_y = p.layer_sort
        && span(0x5F6BD0, 0x5F6C06) == 0xD9916A06
        && span(0x422BC0, 0x422BD2) == 0xF24D022F
        && span(0x449410, 0x44943E) == 0x29EBEAE9
        && span(0x41BE00, 0x41BE2D) == 0x6E60E629
        && span(0x459EF0, 0x459F1B) == 0x0A83266D
        && span(0x5F65A0, 0x5F65C1) == 0xEBE84254
        && span(0x422BE0, 0x422C65) == 0x81221A75
        && span(0x7E1608, 0x811074) == 0x23795907;

    bool const map_idx_ok = span(0x5657A0, 0x5657D8) == 0x636B2071;
    p.reveal_area1 = s.EffectiveReveal() && map_idx_ok
        && span(0x5673A0, reveal_area1_hook) == 0xF11B6D56
        && span(reveal_area1_hook + 5, 0x5678D9) == 0x04C3DA22;
    p.reveal_area3 = s.EffectiveReveal() && map_idx_ok
        && span(0x567DA0, reveal_area3_hook) == 0x89B85298
        && span(reveal_area3_hook + 6, 0x567F64) == 0x18A2F715
        && span(0x6D8700, 0x6D8ADD) == 0x99D52497;
    p.parallel_sight = s.enable_parallel_sight && (p.reveal_area1 || p.reveal_area3);
    return p;
}

template<class Hash, class Word>
RetailPaths InspectRetail(bool target, bool present, Hash hash, Word word) {
    PluginSettings s;
    s.targeting = target;
    s.present = present;
    return InspectRetail(s, hash, word);
}

inline int GroundGrain(int count, int workers) {
    int denom = (workers > 1 ? workers : 1) * 4;
    int aligned = ((count / denom) + 63) & ~63;
    return std::clamp(aligned, 64, 256);
}

struct GroundCandidate {
    int owner;
    int x, y;
    bool ground, limbo, zero_strength;
};

struct GroundRelations {
    std::uint32_t allied, permitted;

    static GroundRelations For(int house, std::uint32_t allies, bool allies_only, bool enemy_only, int enemy) {
        allies |= 1u << house;
        std::uint32_t owners = allies_only ? allies : UINT32_MAX;
        if (enemy_only) owners &= static_cast<unsigned>(enemy) < 32 ? 1u << enemy : 0u;
        return {allies, owners};
    }
};

// Flat 32-house bitsets built on 64-unit slabs; scoring visits set bits in vector order.
class GroundIndex {
    std::vector<std::uint64_t> by_house;
    std::vector<std::uint32_t> slab_active;
    std::vector<std::uint64_t> accepted;
    int unit_count = 0;

public:
    template<class Read, class Parallel>
    bool Build(int count, std::uint32_t owners, bool early_health, Read read, Parallel parallel) {
        if (count < 0) return false;
        unit_count = count;
        std::size_t const words = (static_cast<std::size_t>(count) + 63) / 64;
        by_house.resize(words * 32, 0);
        slab_active.resize(words, 0);
        accepted.resize(words, 0);
        if (count == 0) return true;

        std::atomic<bool> invalid{false};
        parallel(count, [&](int begin, int end) {
            if (begin >= end || invalid.load(std::memory_order_relaxed)) return;
            int const first_word = begin >> 6;
            int const last_word = (end - 1) >> 6;
            for (int w = first_word; w <= last_word; ++w) {
                if (invalid.load(std::memory_order_relaxed)) return;
                int const base = w << 6;
                int const limit = std::min(count, base + 64);
                int const sub_begin = std::max(begin, base);
                int const sub_end = std::min(end, limit);
                std::array<std::uint64_t, 32> houses{};
                std::uint32_t active = 0;
                std::uint64_t acc = 0;
                for (int i = sub_begin; i < sub_end; ++i) {
                    GroundCandidate c = read(i);
                    if (static_cast<unsigned>(c.owner) >= 32) {
                        invalid.store(true, std::memory_order_relaxed);
                        return;
                    }
                    if (c.ground && (!early_health || (!c.limbo && !c.zero_strength))) {
                        std::uint32_t const hbit = 1u << c.owner;
                        std::uint64_t const ubit = UINT64_C(1) << (i - base);
                        houses[c.owner] |= ubit;
                        active |= hbit;
                        if (hbit & owners) acc |= ubit;
                    }
                }
                std::uint64_t *slot = &by_house[static_cast<std::size_t>(w) * 32];
                if (sub_begin == base && sub_end == limit) {
                    for (std::uint32_t clear_m = slab_active[w] & ~active; clear_m; clear_m &= clear_m - 1) {
                        slot[std::countr_zero(clear_m)] = 0;
                    }
                    for (std::uint32_t set_m = active; set_m; set_m &= set_m - 1) {
                        int const h = std::countr_zero(set_m);
                        slot[h] = houses[h];
                    }
                    slab_active[w] = active;
                    accepted[w] = acc;
                } else {
                    int const clear_end = (sub_end == limit) ? (base + 64) : sub_end;
                    int const span_bits = clear_end - sub_begin;
                    std::uint64_t const range_mask = (span_bits == 64 ? ~UINT64_C(0) : ((UINT64_C(1) << span_bits) - 1))
                        << (sub_begin - base);
                    for (int h = 0; h < 32; ++h) {
                        std::atomic_ref<std::uint64_t> ref(slot[h]);
                        ref.fetch_and(~range_mask, std::memory_order_relaxed);
                        if (houses[h]) ref.fetch_or(houses[h], std::memory_order_relaxed);
                    }
                    std::atomic_ref<std::uint32_t>(slab_active[w]).fetch_or(active, std::memory_order_relaxed);
                    std::atomic_ref<std::uint64_t> acc_ref(accepted[w]);
                    acc_ref.fetch_and(~range_mask, std::memory_order_relaxed);
                    if (acc) acc_ref.fetch_or(acc, std::memory_order_relaxed);
                }
            }
        });
        return !invalid.load(std::memory_order_relaxed);
    }

    std::uint64_t HouseWord(int house, std::size_t word) const {
        if (static_cast<unsigned>(house) >= 32 || word >= accepted.size()) return 0;
        return by_house[word * 32 + static_cast<std::size_t>(house)];
    }

    template<class Visit>
    int VisitOrdered(Visit visit) const {
        for (std::size_t word = 0; word < accepted.size(); ++word) {
            for (auto bits = accepted[word]; bits; bits &= bits - 1) {
                int i = static_cast<int>(word * 64 + std::countr_zero(bits));
                if (i >= unit_count) return unit_count;
                if (!visit(i)) return i + 1;
            }
        }
        return unit_count;
    }
};

template<class Object>
struct BestTarget {
    Object object;
    int score;

    template<class Evaluate>
    void Consider(Object candidate, Evaluate evaluate) {
        int value = 0;
        if (evaluate(candidate, value) && value > score) {
            object = candidate;
            score = value;
        }
    }
};

template<class Scan, class Parallel>
int ScanGround(GroundIndex &index, Scan &scan, bool early_health, bool stable, Parallel parallel) {
    auto relations = scan.Relations();
    if (!relations) return -1;
    auto owners = relations->permitted;
    if ((owners & relations->allied) && !scan.AllowsFriendly()) owners &= ~relations->allied;
    int next = -1;
    if (!stable) {
        // A near callback invalidates the rest of a speculative snapshot.
        int count = scan.Count();
        for (int i = 0; i < count && i < 64; ++i) {
            auto object = scan.ObjectAt(i);
            auto c = scan.Describe(object);
            if (static_cast<unsigned>(c.owner) >= 32) return -1;
            if (c.ground && (!early_health || (!c.limbo && !c.zero_strength)) && (owners & (1u << c.owner))) {
                scan.Score(object);
                next = i + 1;
                break;
            }
        }
    }
    if (next < 0) {
        try {
            if (!index.Build(scan.Count(), owners, early_health, [&](int i) { return scan.Describe(scan.ObjectAt(i)); },
                             parallel)) return -1;
        } catch (...) {
            return -1;
        }
        next = index.VisitOrdered([&](int i) {
            scan.Score(scan.ObjectAt(i));
            return stable;
        });
    }
    // Re-read the vector and eligibility after a callback that can change the world.
    if (!stable) {
        relations.reset();
        std::optional<bool> allow_friendly;
        for (; next < scan.Count(); ++next) {
            auto object = scan.ObjectAt(next);
            auto candidate = scan.Describe(object);
            if (static_cast<unsigned>(candidate.owner) >= 32) break;
            if (!candidate.ground || (early_health && (candidate.limbo || candidate.zero_strength))) continue;
            if (!relations) relations = scan.Relations();
            if (!relations) break;
            auto bit = 1u << candidate.owner;
            if (!(relations->permitted & bit)) continue;
            if (relations->allied & bit) {
                if (!allow_friendly.has_value()) allow_friendly = scan.AllowsFriendly();
                if (!*allow_friendly) continue;
            }
            scan.Score(object);
            relations.reset();
            allow_friendly.reset();
        }
    }
    return next;
}

struct BoxRect {
    int x = 0, y = 0, width = 0, height = 0;
    bool Valid() const { return width > 0 && height > 0; }
};

inline BoxRect IntersectRect(const BoxRect &bound, const BoxRect &draw) {
    if (!bound.Valid() || !draw.Valid()) return {};
    BoxRect r = draw;
    if (r.x < bound.x) {
        r.width -= bound.x - r.x;
        r.x = bound.x;
    }
    if (r.width < 1) return {};
    if (r.y < bound.y) {
        r.height -= bound.y - r.y;
        r.y = bound.y;
    }
    if (r.height < 1) return {};
    if (r.x + r.width > bound.x + bound.width) {
        r.width -= (r.x + r.width) - (bound.x + bound.width);
    }
    if (r.width < 1) return {};
    if (r.y + r.height > bound.y + bound.height) {
        r.height -= (r.y + r.height) - (bound.y + bound.height);
    }
    if (r.height < 1) return {};
    return r;
}

// Preserves the retail +1 right/bottom expansion when merging dirty bounds.
inline BoxRect WestwoodRectUnion(const BoxRect &rect1, const BoxRect &rect2) {
    if (rect1.Valid()) {
        if (rect2.Valid()) {
            BoxRect res = rect1;
            if (res.x > rect2.x) {
                res.width += res.x - rect2.x;
                res.x = rect2.x;
            }
            if (res.y > rect2.y) {
                res.height += res.y - rect2.y;
                res.y = rect2.y;
            }
            if (res.x + res.width < rect2.x + rect2.width) {
                res.width = (rect2.x + rect2.width - res.x) + 1;
            }
            if (res.y + res.height < rect2.y + rect2.height) {
                res.height = (rect2.y + rect2.height - res.y) + 1;
            }
            return res;
        }
        return rect1;
    }
    return rect2;
}

inline bool BlitClip(BoxRect &drect, const BoxRect &dwindow, BoxRect &srect, const BoxRect &swindow) {
    if (drect.width == srect.width && drect.height == srect.height) {
        if (drect.x < 0) {
            srect.x += -drect.x;
            srect.width -= -drect.x;
            drect.width -= -drect.x;
            drect.x = 0;
        }
        if (drect.y < 0) {
            srect.y += -drect.y;
            srect.height -= -drect.y;
            drect.height -= -drect.y;
            drect.y = 0;
        }
        int rightspill = (drect.x + drect.width) - dwindow.width;
        if (rightspill > 0) {
            srect.width -= rightspill;
            drect.width -= rightspill;
        }
        int bottomspill = (drect.y + drect.height) - dwindow.height;
        if (bottomspill > 0) {
            srect.height -= bottomspill;
            drect.height -= bottomspill;
        }
        if (srect.x < 0) {
            drect.x += -srect.x;
            srect.width -= -srect.x;
            drect.width -= -srect.x;
            srect.x = 0;
        }
        if (srect.y < 0) {
            drect.y += -srect.y;
            srect.height -= -srect.y;
            drect.height -= -srect.y;
            srect.y = 0;
        }
        rightspill = (srect.x + srect.width) - swindow.width;
        if (rightspill > 0) {
            srect.width -= rightspill;
            drect.width -= rightspill;
        }
        bottomspill = (srect.y + srect.height) - swindow.height;
        if (bottomspill > 0) {
            srect.height -= bottomspill;
            drect.height -= bottomspill;
        }
    } else {
        drect = IntersectRect(drect, dwindow);
        srect = IntersectRect(srect, swindow);
    }
    return drect.Valid() && srect.Valid();
}

template<class Parallel>
bool ParallelBlitRows(unsigned char *dst, int dpitch, const unsigned char *src, int spitch,
                      int width, int height, int bpp, Parallel parallel) {
    if (!dst || !src || width <= 0 || width > 65536 || height < 32 || height > 65536
        || (bpp != 1 && bpp != 2)) return false;
    std::size_t const row_bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(bpp);
    if (dpitch < static_cast<int>(row_bytes) || spitch < static_cast<int>(row_bytes)) return false;
    if (static_cast<std::uint64_t>(row_bytes) * static_cast<std::uint64_t>(height) < parallel_min_bytes) return false;

    auto const d_lo = reinterpret_cast<std::uintptr_t>(dst);
    auto const s_lo = reinterpret_cast<std::uintptr_t>(src);
    std::uint64_t const d_span = static_cast<std::uint64_t>(height - 1) * static_cast<std::uint64_t>(dpitch) + row_bytes;
    std::uint64_t const s_span = static_cast<std::uint64_t>(height - 1) * static_cast<std::uint64_t>(spitch) + row_bytes;
    if (d_span > UINTPTR_MAX - d_lo || s_span > UINTPTR_MAX - s_lo) return false;
    auto const d_hi = d_lo + static_cast<std::uintptr_t>(d_span);
    auto const s_hi = s_lo + static_cast<std::uintptr_t>(s_span);
    if (d_lo < s_hi && s_lo < d_hi) return false;

    parallel(height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            std::memcpy(dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(dpitch),
                        src + static_cast<std::size_t>(y) * static_cast<std::size_t>(spitch), row_bytes);
        }
    });
    return true;
}

template<class Parallel>
bool ParallelFillRows(unsigned char *dst, int pitch, int width, int height, int bpp, int color, Parallel parallel) {
    if (!dst || width <= 0 || width > 65536 || height < 32 || height > 65536 || (bpp != 1 && bpp != 2)) return false;
    std::size_t const row_bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(bpp);
    if (pitch < static_cast<int>(row_bytes)
        || static_cast<std::uint64_t>(row_bytes) * static_cast<std::uint64_t>(height) < parallel_min_bytes) {
        return false;
    }
    auto const d_lo = reinterpret_cast<std::uintptr_t>(dst);
    std::uint64_t const d_span = static_cast<std::uint64_t>(height - 1) * static_cast<std::uint64_t>(pitch) + row_bytes;
    if (d_span > UINTPTR_MAX - d_lo) return false;
    if (bpp == 1) {
        parallel(height, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                std::memset(dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(pitch), color, row_bytes);
            }
        });
        return true;
    }
    auto const val16 = static_cast<std::uint16_t>(color);
    std::uint32_t const val32 = (static_cast<std::uint32_t>(val16) << 16) | val16;
    parallel(height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto *row = dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(pitch);
            int rem = width;
            if ((reinterpret_cast<std::uintptr_t>(row) & 2u) != 0 && rem > 0) {
                std::memcpy(row, &val16, sizeof(val16));
                row += sizeof(val16);
                --rem;
            }
            int pairs = rem >> 1;
            for (int p = 0; p < pairs; ++p) {
                std::memcpy(row, &val32, sizeof(val32));
                row += sizeof(val32);
            }
            if ((rem & 1) != 0) {
                std::memcpy(row, &val16, sizeof(val16));
            }
        }
    });
    return true;
}

// 256-slot decoded 8-bit RLE voxel pose cache invalidated by epoch or arena rollback.
class VoxelPoseCache {
    struct Pose {
        const unsigned char *packed = nullptr;
        int width = 0, height = 0;
        std::uint64_t epoch = 0;
        std::vector<unsigned char> decoded;
    };
    std::array<Pose, 256> poses_{};
    std::uint64_t generation_ = 1;
    std::uint64_t last_external_epoch_ = 0;
    bool has_external_epoch_ = false;
    const unsigned char *last_buf_ = nullptr;
    const unsigned char *last_cur_ = nullptr;

    static std::uint16_t RowBytes(const unsigned char *row) {
        std::uint16_t bytes = 0;
        std::memcpy(&bytes, row, sizeof(bytes));
        return bytes;
    }

public:
    void Reset(std::uint64_t external_epoch = 0) noexcept {
        ++generation_;
        if (external_epoch != 0) {
            last_external_epoch_ = external_epoch;
            has_external_epoch_ = true;
        }
    }

    std::uint64_t Epoch() const noexcept { return generation_; }

    void SyncArena(const unsigned char *buf, const unsigned char *cur, std::uint64_t external_epoch) noexcept {
        bool invalidate = false;
        if (!has_external_epoch_ || external_epoch != last_external_epoch_) {
            if (has_external_epoch_) invalidate = true;
            last_external_epoch_ = external_epoch;
            has_external_epoch_ = true;
        }
        if (buf != last_buf_ || (last_cur_ && cur < last_cur_)) {
            if (last_buf_ != nullptr) invalidate = true;
        }
        if (invalidate) ++generation_;
        last_buf_ = buf;
        last_cur_ = cur;
    }

    const unsigned char *Decode(const unsigned char *packed, const unsigned char *arena_end, int width, int height) {
        if (!packed || width <= 0 || height <= 0 || std::uint64_t(width) * height > 65536u) return nullptr;
        if (arena_end && packed >= arena_end) return nullptr;
        auto const key = reinterpret_cast<std::uintptr_t>(packed);
        Pose &pose = poses_[(key ^ (key >> 8)) % poses_.size()];
        if (pose.epoch != generation_ || pose.packed != packed || pose.width != width || pose.height != height) {
            pose.packed = packed;
            pose.width = width;
            pose.height = height;
            pose.epoch = generation_;
            pose.decoded.clear();
        }
        if (pose.decoded.empty()) {
            pose.decoded.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
            unsigned char *out = pose.decoded.data();
            const unsigned char *row = packed;
            for (int y = 0; y < height; ++y) {
                if (arena_end && static_cast<std::size_t>(arena_end - row) < sizeof(std::uint16_t)) {
                    pose.decoded.clear();
                    return nullptr;
                }
                int const bytes = RowBytes(row);
                if (bytes < static_cast<int>(sizeof(std::uint16_t))
                    || (arena_end && static_cast<std::size_t>(arena_end - row) < static_cast<std::size_t>(bytes))) {
                    pose.decoded.clear();
                    return nullptr;
                }
                const unsigned char *in = row + sizeof(std::uint16_t);
                const unsigned char *end = row + bytes;
                for (int x = 0; x < width;) {
                    if (in == end) {
                        pose.decoded.clear();
                        return nullptr;
                    }
                    unsigned char const val = *in++;
                    if (val) {
                        out[x++] = val;
                    } else {
                        if (in == end || *in == 0) {
                            pose.decoded.clear();
                            return nullptr;
                        }
                        int const run = std::min<int>(*in++, width - x);
                        std::memset(out + x, 0, static_cast<std::size_t>(run));
                        x += run;
                    }
                }
                out += width;
                row = end;
            }
        }
        return pose.decoded.data();
    }

    bool TryBlit(unsigned char *dest_base, int dest_w, int dest_h, int dest_stride,
                 const BoxRect &clip, const BoxRect &destination,
                 const unsigned char *packed, const unsigned char *arena_end,
                 const unsigned char *translator) {
        if (!dest_base || !translator || !packed || dest_w <= 0 || dest_h <= 0 || dest_stride < dest_w) return false;
        if (clip.x < 0 || clip.y < 0 || !clip.Valid()
            || clip.width > dest_w - clip.x || clip.height > dest_h - clip.y) return false;
        if (!destination.Valid() || std::uint64_t(destination.width) * destination.height > 65536u
            || destination.x < -1048576 || destination.x > 1048576
            || destination.y < -1048576 || destination.y > 1048576) return false;

        BoxRect draw = destination;
        BoxRect const bounds{0, 0, destination.width, destination.height};
        BoxRect source = bounds;
        if (!BlitClip(draw, clip, source, bounds)) return true;

        const unsigned char *pixels = nullptr;
        try {
            pixels = Decode(packed, arena_end, bounds.width, bounds.height);
        } catch (...) {
            return false;
        }
        if (!pixels) return false;
        pixels += static_cast<std::size_t>(source.y) * static_cast<std::size_t>(bounds.width) + source.x;
        unsigned char *out = dest_base
            + static_cast<std::size_t>(clip.y + draw.y) * static_cast<std::size_t>(dest_stride)
            + static_cast<std::size_t>(clip.x + draw.x);
        for (int y = 0; y < source.height; ++y) {
            for (int x = 0; x < source.width; ++x) {
                if (pixels[x]) out[x] = translator[pixels[x]];
            }
            out += dest_stride;
            pixels += bounds.width;
        }
        return true;
    }
};

// Executes the retail single-pass adjacent bubble comparison with precomputed Sort_Y keys.
template<class Obj>
inline void SinglePassBubble(Obj *items, const int *keys, int count) {
    if (count < 2) return;
    Obj cur_obj = items[0];
    int cur_key = keys[0];
    for (int i = 0; i < count - 1; ++i) {
        Obj next_obj = items[i + 1];
        int next_key = keys[i + 1];
        if (next_key < cur_key) {
            items[i] = next_obj;
            items[i + 1] = cur_obj;
        } else {
            cur_obj = next_obj;
            cur_key = next_key;
        }
    }
}

// Precomputes pure Sort_Y keys into caller-owned storage; aborts cleanly on unknown overrides.
template<class Obj, class EvalKey, class Parallel>
inline bool TryLayerSort(Obj *items, int *key_buf, int count, bool parallel_enabled,
                         EvalKey eval_key, Parallel parallel) {
    if (count < 2 || !items || !key_buf) return false;
    if (parallel_enabled && count >= layer_sort_parallel_min) {
        std::atomic<bool> fallback{false};
        parallel(count, [items, key_buf, &eval_key, &fallback](int b, int e) {
            if (fallback.load(std::memory_order_relaxed)) return;
            for (int i = b; i < e; ++i) {
                if (!eval_key(items[i], key_buf[i])) {
                    fallback.store(true, std::memory_order_relaxed);
                    return;
                }
            }
        });
        if (fallback.load(std::memory_order_relaxed)) return false;
    } else {
        for (int i = 0; i < count; ++i) {
            if (!eval_key(items[i], key_buf[i])) return false;
        }
    }
    SinglePassBubble(items, key_buf, count);
    return true;
}

struct Pixels16 {
    const unsigned char *data;
    unsigned width, height, pitch;

    bool Valid() const {
        return data && width && height && width <= pitch / 2 && height <= PTRDIFF_MAX / pitch;
    }
};

template<class Parallel>
inline bool SidebarAlreadyVisible(Pixels16 src, Pixels16 dst, unsigned x, unsigned y, Parallel parallel) {
    if (!src.Valid() || !dst.Valid() || x > dst.width || y > dst.height
        || src.width > dst.width - x || src.height > dst.height - y) return false;
    std::size_t const row_bytes = static_cast<std::size_t>(src.width) * 2u;
    if (row_bytes * static_cast<std::size_t>(src.height) >= parallel_min_bytes && src.height >= 32) {
        if (std::memcmp(src.data, dst.data + std::size_t(y) * dst.pitch + x * 2, row_bytes) != 0) return false;
        unsigned const last = src.height - 1;
        if (std::memcmp(src.data + std::size_t(last) * src.pitch,
                        dst.data + std::size_t(last + y) * dst.pitch + x * 2, row_bytes) != 0) return false;
        if (src.height <= 2) return true;
        std::atomic<bool> diff{false};
        parallel(static_cast<int>(src.height - 2), [&](int begin, int end) {
            if (diff.load(std::memory_order_relaxed)) return;
            for (int r = begin; r < end; ++r) {
                if ((r & 31) == 0 && diff.load(std::memory_order_relaxed)) return;
                unsigned const row = static_cast<unsigned>(r + 1);
                if (std::memcmp(src.data + std::size_t(row) * src.pitch,
                                dst.data + std::size_t(row + y) * dst.pitch + x * 2, row_bytes) != 0) {
                    diff.store(true, std::memory_order_relaxed);
                    return;
                }
            }
        });
        return !diff.load(std::memory_order_relaxed);
    }
    for (unsigned row = 0; row < src.height; ++row) {
        if (std::memcmp(src.data + std::size_t(row) * src.pitch,
                        dst.data + std::size_t(row + y) * dst.pitch + x * 2,
                        row_bytes) != 0) return false;
    }
    return true;
}

inline bool SidebarAlreadyVisible(Pixels16 src, Pixels16 dst, unsigned x, unsigned y) {
    return SidebarAlreadyVisible(src, dst, x, y, [](int n, auto work) { work(0, n); });
}

}
