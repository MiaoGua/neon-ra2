// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#include "mt_blit_avx2.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <emmintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#endif
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <utility>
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
inline constexpr std::uint32_t ground_spiral_hook = 0x6F93A1u;
inline constexpr std::uint32_t sidebar_hook = 0x006A73B1;
inline constexpr std::uint32_t dsurface_blit_hook = 0x004BB52E;
inline constexpr std::uint32_t xsurface_blit_hook = 0x007BBDB4;
inline constexpr std::uint32_t xsurface_fill_hook = 0x007BB161;
inline constexpr std::uint32_t voxel_blit_hook = 0x00707480;
inline constexpr std::uint32_t voxel_reset_hook = 0x005F99E0;
inline constexpr std::uint32_t layer_sort_hook = 0x00551A41;
inline constexpr std::uint32_t reveal_area1_hook = 0x00567602;
inline constexpr std::uint32_t reveal_area3_hook = 0x00567E9A;
inline constexpr std::uint32_t bullet_create_hook = 0x0046B050;
inline constexpr std::uint32_t bullet_voxel_hook = 0x0046B0C0;
inline constexpr std::uint32_t bullet_voxel_store_hook = 0x0046B18C;
inline constexpr std::uint32_t detach_bullet_hook = 0x0072593E;
inline constexpr std::uint32_t ionblast_draw_hook = 0x0053D8B6;
inline constexpr unsigned infantry_draw_hook = 0x5190EB;
inline constexpr std::uint32_t outlist_mission4_hook = 0x646EF5u;
inline constexpr std::uint32_t outlist_mission6_hook = 0x646FD2u;
inline constexpr std::uint32_t outlist_techno_hook = 0x6FFE55u;
inline constexpr std::uint32_t queue_ai_normal_hook = 0x647586u;
inline constexpr std::uint32_t queue_ai_multi_hook = 0x6475F0u;
inline constexpr std::uint32_t reset_selectables_hook = 0x6D3D21u;
inline constexpr std::uint32_t add_selectable_hook = 0x6D9EF0u;
inline constexpr std::uint32_t detach_selectable_hook = 0x6DA564u;
inline constexpr std::uint32_t rubber_band_extra_hook = 0x6DA14Bu;
inline constexpr std::uint32_t select_at_extra_hook = 0x6DA4ABu;
inline constexpr std::uint32_t select_these_extra_hook = 0x6DA71Au;
inline constexpr std::uint32_t select_band_pre_hook = 0x4ABCE0u;
inline constexpr std::uint32_t select_band_post_hook = 0x4ABCF5u;
inline constexpr std::uint32_t selectable_count_hook = 0x6DC420u;
inline constexpr std::uint32_t selectable_object_hook = 0x6DC430u;
inline constexpr std::uint32_t calc_pitch_hook = 0x48A8D0u;
inline constexpr std::uint32_t arcing_fire_hook = 0x6FECD5u;
inline constexpr std::uint32_t walk_arrive_hook = 0x75BD70u;
inline constexpr std::uint32_t walk_clamp_hook = 0x75BFC6u;
inline constexpr std::uint32_t mech_arrive_hook = 0x5B11DDu;
inline constexpr std::uint32_t mech_clamp_hook = 0x5B14C4u;
inline constexpr std::uint32_t find_path_start_hook = 0x42C900u;
inline constexpr std::uint32_t find_path_end1_hook = 0x42CB36u;
inline constexpr std::uint32_t find_path_end2_hook = 0x42CCC4u;
inline constexpr std::uint32_t walk_path_delay1_hook = 0x75AF2Au;
inline constexpr std::uint32_t walk_path_delay2_hook = 0x75B8ECu;
inline constexpr std::uint32_t drive_path_delay1_hook = 0x4B2825u;
inline constexpr std::uint32_t drive_path_delay2_hook = 0x4B3699u;
inline constexpr std::uint32_t bit_blit_hook = 0x437878u;
inline constexpr std::uint32_t rle_blit_hook = 0x437D8Fu;
inline constexpr std::uint32_t detach_anim_hook = 0x725A2Eu;
inline constexpr std::uint32_t zbuffer_set_hook = 0x7BCAF0u;
inline constexpr std::uint32_t abuffer_set_hook = 0x410E70u;
inline constexpr std::uint32_t register_dirty_area_hook = 0x6D2790u;
inline constexpr std::uint32_t begin_object_pass_hook = 0x6D8DB0u;
inline constexpr std::uint32_t flush_object_layer_hook = 0x6D9430u;
inline constexpr std::uint32_t flush_object_post_hook = 0x6D95AFu;
inline constexpr std::uint32_t auto_flush_fill_hook = 0x4BB620u;
inline constexpr std::uint32_t auto_flush_line_hook = 0x4BA770u;
inline constexpr std::uint32_t fast_rgb_line_hook = 0x4BDF00u;
inline constexpr std::uint32_t radar_background_hook = 0x6551C0u;
inline constexpr std::uint32_t alpha_shape_draw_hook = 0x421579u;
inline constexpr std::uint32_t vector_find_ptr_hook = 0x4E0550u;
inline constexpr std::uint32_t astar_reset_hook = 0x42C1C0u;
inline constexpr std::uint32_t unreg_subzone_hook = 0x584E50u;
inline constexpr std::uint32_t reg_subzone_hook = 0x5851B0u;
inline constexpr std::uint32_t find_path_hier_hook = 0x42C290u;
inline constexpr std::uint32_t basic_path_reuse_hook = 0x4D3E2Cu;
inline constexpr std::uint32_t basic_path_store_hook = 0x4D3E7Eu;
inline constexpr std::uint32_t adjust_threat_hook = 0x4FA307u;
inline constexpr unsigned find_path_regular_hook = 0x429A90;
inline constexpr std::uint32_t team_ai_unstuck_hook = 0x6E9140u;
inline constexpr std::uint32_t drive_ai_unstuck_hook = 0x4B2E9Fu;
inline constexpr std::uint32_t foot_override_mission_hook = 0x4D8F45u;
inline constexpr std::uint32_t foot_docked_repair_hook = 0x4DB9B0u;
inline constexpr std::uint32_t unit_enter_idle_hook = 0x738CFAu;
inline constexpr std::uint32_t basic_path_keep_hunt_hook = 0x4D4156u;
inline constexpr std::uint32_t techno_guard_keep_hunt_hook = 0x70F86Bu;

inline constexpr std::uint32_t retail_image_base = 0x00400000;
inline constexpr std::uint32_t retail_min_image_size = 0x00793000;

inline constexpr unsigned techno_detach_ptr_offsets[] = {
    0x11Cu, 0x12Cu, 0x130u, 0x1CCu, 0x1D0u, 0x1D4u, 0x218u, 0x21Cu,
    0x278u, 0x2A8u, 0x2ACu, 0x2B0u, 0x2B4u, 0x2B8u, 0x2C0u, 0x2C8u,
    0x2CCu, 0x2D4u, 0x2DCu, 0x2E0u, 0x2E4u, 0x324u, 0x428u, 0x434u, 0x500u
};

inline constexpr std::size_t parallel_min_bytes = 256u * 1024u;
inline constexpr int layer_sort_parallel_min = 1024;

inline constexpr unsigned syringe_block_size = 0x21u;
inline constexpr unsigned fast_syringe_stub_offset = 0x100u;

inline std::uint32_t Fnv1aSpan(const std::uint8_t *data, std::size_t len,
                              std::uint32_t hash = 0x811C9DC5u) noexcept {
    for (std::size_t i = 0; i < len; ++i) {
        hash ^= data[i];
        hash *= 0x01000193u;
    }
    return hash;
}

inline bool StartsWithFlagConsumer(const std::uint8_t *code) {
    if (!code) return false;
    auto const op = code[0];
    if (op == 0x0F) {
        auto const group = code[1] & 0xF0;
        return group == 0x80 || group == 0x90 || group == 0x40;
    }
    return (op >= 0x70 && op <= 0x7F) || (op >= 0x10 && op <= 0x1D) || op == 0x9C || op == 0x9F;
}

inline bool MatchSyringeBlock(const std::uint8_t *blk, std::uint32_t blk_va, std::uint32_t expected_origin,
                              std::uint32_t &out_origin, std::uint32_t &out_hook_fn) {
    static constexpr std::uint8_t tail[] = {
        0x83, 0xC4, 0x08, 0x89, 0x44, 0x24, 0xFC, 0x9D, 0x61, 0x83, 0x7C, 0x24, 0xD8, 0x00,
        0x74, 0x04, 0xFF, 0x64, 0x24, 0xD8
    };
    static_assert(0x0D + sizeof(tail) == syringe_block_size);
    if (!blk || blk[0] != 0x60 || blk[1] != 0x9C || blk[2] != 0x68 || blk[7] != 0x54 || blk[8] != 0xE8
        || std::memcmp(blk + 0x0D, tail, sizeof(tail)) != 0) return false;

    auto read32 = [](const std::uint8_t *p) {
        return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8)
            | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
    };
    auto const origin = read32(blk + 3);
    if (expected_origin && origin != expected_origin) return false;
    out_origin = origin;
    out_hook_fn = blk_va + 0x0Du + read32(blk + 9);
    return true;
}

namespace syringe_detail {

inline void Store32(std::uint8_t *dst, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) *dst++ = static_cast<std::uint8_t>(value >> shift);
}

template<std::size_t N>
inline std::size_t EmitWithJump(std::uint8_t *dst, std::uint32_t dst_va, const std::uint8_t (&body)[N],
                                std::uint32_t target_va) {
    if (!dst) return 0;
    constexpr std::uint32_t size = static_cast<std::uint32_t>(N) + 5u;
    std::memcpy(dst, body, N);
    dst[N] = 0xE9;
    Store32(dst + N + 1, target_va - (dst_va + size));
    return size;
}

}

inline std::size_t EmitFastSyringeChain(std::uint8_t *dst, std::uint32_t dst_va, std::uint32_t origin,
                                       const std::uint32_t *hook_fns, int hook_count, std::uint32_t stolen_va) {
    if (!dst || !hook_fns || hook_count <= 0) return 0;
    // The hook receives a SyringeRegisters frame at ESP + 4 with the original ESP and arithmetic flags.
    static constexpr std::uint8_t save[] = {
        0x8D, 0x64, 0x24, 0xD4,
        0x89, 0x44, 0x24, 0x28, 0x89, 0x4C, 0x24, 0x24, 0x89, 0x54, 0x24, 0x20,
        0x89, 0x5C, 0x24, 0x1C, 0x89, 0x6C, 0x24, 0x14, 0x89, 0x74, 0x24, 0x10, 0x89, 0x7C, 0x24, 0x0C,
        0x0F, 0x90, 0xC1, 0x9F, 0x0F, 0xB6, 0xC9, 0x0F, 0xB6, 0xC4, 0xC1, 0xE1, 0x0B,
        0x8D, 0x84, 0x08, 0x00, 0x02, 0x20, 0x00, 0x89, 0x44, 0x24, 0x08,
        0x8D, 0x44, 0x24, 0x2C, 0x89, 0x44, 0x24, 0x18,
        0xC7, 0x44, 0x24, 0x04
    };
    static constexpr std::uint8_t call_hook[] = {0x8D, 0x44, 0x24, 0x04, 0x89, 0x04, 0x24, 0xE8};
    static constexpr std::uint8_t test_result[] = {0x85, 0xC0, 0x75};
    // Both exits restore the hook's register values without changing the flags from TEST EAX,EAX.
    static constexpr std::uint8_t restore[] = {
        0x8B, 0x7C, 0x24, 0x0C, 0x8B, 0x74, 0x24, 0x10, 0x8B, 0x6C, 0x24, 0x14, 0x8B, 0x5C, 0x24, 0x1C,
        0x8B, 0x54, 0x24, 0x20, 0x8B, 0x4C, 0x24, 0x24, 0x8B, 0x44, 0x24, 0x28,
        0x8D, 0x64, 0x24, 0x2C
    };
    static constexpr std::uint8_t save_target[] = {0x89, 0x44, 0x24, 0x04};
    static constexpr std::uint8_t jump_target[] = {0xFF, 0x64, 0x24, 0xD8};
    static_assert(sizeof(restore) == 32 && sizeof(save_target) + sizeof(restore) + sizeof(jump_target) == 40);

    std::size_t size = 0;
    auto emit = [&]<std::size_t N>(const std::uint8_t (&bytes)[N]) {
        std::memcpy(dst + size, bytes, N);
        size += N;
    };
    auto emit32 = [&](std::uint32_t value) {
        syringe_detail::Store32(dst + size, value);
        size += sizeof(value);
    };
    auto emit_rel32 = [&](std::uint32_t target) {
        emit32(target - (dst_va + static_cast<std::uint32_t>(size) + 4u));
    };
    for (int i = 0; i < hook_count; ++i) {
        bool const is_last = i + 1 == hook_count;
        emit(save);
        emit32(origin);
        emit(call_hook);
        emit_rel32(hook_fns[i]);
        emit(test_result);
        dst[size++] = is_last ? 0x25 : 0x22;
        emit(restore);
        if (is_last) {
            dst[size++] = 0xE9;
            emit_rel32(stolen_va);
        } else {
            dst[size++] = 0xEB;
            dst[size++] = 0x28;
        }
        emit(save_target);
        emit(restore);
        emit(jump_target);
    }
    return size;
}

// Indices below 18 return the weapon slot directly; other indices enter the hook chain.
inline std::size_t EmitWeaponGuard(std::uint8_t *dst, std::uint32_t dst_va, std::int32_t struct_disp32) {
    (void)dst_va;
    if (!dst) return 0;
    static constexpr std::uint8_t code[] = {
        0x83, 0x7C, 0x24, 0x04, 0x12, 0x7D, 0x17,
        0x8B, 0x44, 0x24, 0x04,
        0x8D, 0x14, 0xC5, 0x00, 0x00, 0x00, 0x00, 0x2B, 0xD0,
        0x8D, 0x84, 0x91, 0x00, 0x00, 0x00, 0x00,
        0xC2, 0x04, 0x00
    };
    static_assert(sizeof(code) == 30);
    std::memcpy(dst, code, sizeof(code));
    syringe_detail::Store32(dst + 23, static_cast<std::uint32_t>(struct_disp32));
    return sizeof(code);
}

// Only a match with EBP enters the hook chain; otherwise resume with ECX restored.
inline std::size_t EmitResetMindControlGuard(std::uint8_t *dst, std::uint32_t dst_va, std::uint32_t resume_va) {
    static constexpr std::uint8_t body[] = {
        0x39, 0xAE, 0xC0, 0x02, 0x00, 0x00, 0x74, 0x0B,
        0x8B, 0x8E, 0xBC, 0x02, 0x00, 0x00
    };
    static_assert(sizeof(body) + 5 == 19);
    return syringe_detail::EmitWithJump(dst, dst_va, body, resume_va);
}

// A null field skips the hook chain.
inline std::size_t EmitPointerNullSkipGuard(std::uint8_t *dst, std::uint32_t dst_va, std::int32_t esi_disp32,
                                            std::uint32_t skip_va) {
    std::uint8_t body[] = {0x83, 0xBE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x75, 0x05};
    static_assert(sizeof(body) + 5 == 14);
    syringe_detail::Store32(body + 2, static_cast<std::uint32_t>(esi_disp32));
    return syringe_detail::EmitWithJump(dst, dst_va, body, skip_va);
}

// Restore EBX and discard 12 bytes of locals before the tail jump.
inline std::size_t EmitDist2DObjUnwind(std::uint8_t *dst, std::uint32_t dst_va, std::uint32_t fn_va) {
    static constexpr std::uint8_t body[] = {0x5B, 0x83, 0xC4, 0x0C};
    static_assert(sizeof(body) + 5 == 9);
    return syringe_detail::EmitWithJump(dst, dst_va, body, fn_va);
}

// Pop ST(0) and return its truncated signed 64-bit value in EDX:EAX.
inline std::size_t EmitFtolSse3(std::uint8_t *dst) {
    if (!dst) return 0;
    static constexpr std::uint8_t code[] = {
        0x83, 0xEC, 0x08, 0xDD, 0x0C, 0x24,
        0x8B, 0x04, 0x24, 0x8B, 0x54, 0x24, 0x04,
        0x83, 0xC4, 0x08, 0xC3
    };
    static_assert(sizeof(code) == 17);
    std::memcpy(dst, code, sizeof(code));
    return sizeof(code);
}

// Flat cells return the signed base height; ramps retain the original point argument.
inline std::size_t EmitCellGetHeightInPlace(std::uint8_t *dst, std::uint32_t site_va, std::uint32_t slow_va) {
    static constexpr std::uint8_t body[] = {
        0x80, 0xB9, 0x1C, 0x01, 0x00, 0x00, 0x00, 0x75, 0x11,
        0x0F, 0xBE, 0x81, 0x1B, 0x01, 0x00, 0x00,
        0x0F, 0xAF, 0x05, 0xC0, 0xE7, 0x89, 0x00, 0xC2, 0x04, 0x00
    };
    static_assert(sizeof(body) + 5 == 31);
    return syringe_detail::EmitWithJump(dst, site_va, body, slow_va);
}

// Missing cells and invalid indices pass the original map and cell pointer to the fallback.
inline std::size_t EmitMapCellByCellInPlace(std::uint8_t *dst, std::uint32_t site_va, std::uint32_t oob_va) {
    if (!dst) return 0;
    static constexpr std::uint8_t index[] = {
        0x8B, 0x44, 0x24, 0x04, 0x0F, 0xBF, 0x50, 0x02, 0x0F, 0xBF, 0x00,
        0xC1, 0xE2, 0x09, 0x03, 0xC2, 0x3D, 0x00, 0x00, 0x04, 0x00, 0x73, 0x00
    };
    static constexpr std::uint8_t array[] = {0x8B, 0x91, 0x3C, 0x01, 0x00, 0x00, 0x85, 0xD2, 0x74, 0x00};
    static constexpr std::uint8_t cell[] = {0x8B, 0x04, 0x82, 0x85, 0xC0, 0x74, 0x00};
    static constexpr std::uint8_t done[] = {0xC2, 0x04, 0x00};
    constexpr auto size = sizeof(index) + sizeof(array) + sizeof(cell) + sizeof(done) + 5;
    static_assert(size == 48 && size <= 56);
    std::size_t pos = 0;
    auto emit = [&]<std::size_t N>(const std::uint8_t (&bytes)[N]) {
        std::memcpy(dst + pos, bytes, N);
        pos += N;
        return pos;
    };
    std::size_t const branches[] = {emit(index), emit(array), emit(cell)};
    emit(done);
    for (auto after : branches) dst[after - 1] = static_cast<std::uint8_t>(pos - after);
    dst[pos++] = 0xE9;
    syringe_detail::Store32(dst + pos, oob_va - (site_va + static_cast<std::uint32_t>(size)));
    return size;
}

// Both coordinates truncate toward zero and the call returns the caller's output pointer.
inline std::size_t EmitObjectGetMapCoordsInPlace(std::uint8_t *dst) {
    if (!dst) return 0;
    static constexpr std::uint8_t code[] = {
        0x8B, 0x81, 0x9C, 0x00, 0x00, 0x00, 0x99, 0x81, 0xE2, 0xFF, 0x00, 0x00, 0x00,
        0x03, 0xC2, 0xC1, 0xF8, 0x08, 0x0F, 0xB7, 0xC0, 0x50,
        0x8B, 0x81, 0xA0, 0x00, 0x00, 0x00, 0x99, 0x81, 0xE2, 0xFF, 0x00, 0x00, 0x00,
        0x03, 0xC2, 0xC1, 0xF8, 0x08, 0xC1, 0xE0, 0x10, 0x5A, 0x0B, 0xC2,
        0x8B, 0x54, 0x24, 0x04, 0x89, 0x02, 0x8B, 0xC2, 0xC2, 0x04, 0x00
    };
    static_assert(sizeof(code) == 57);
    std::memcpy(dst, code, sizeof(code));
    return sizeof(code);
}

// Flat cells return Z minus terrain and bridge height. Every fallback receives the original this in ECX.
inline std::size_t EmitObjectGetHeightInPlace(std::uint8_t *dst, std::uint32_t site_va, std::uint32_t slow_va) {
    if (!dst) return 0;
    // EAX holds this + 127; a nonzero (X | Y) >> 17 rejects either coordinate.
    static constexpr std::uint8_t bounds[] = {
        0x8D, 0x41, 0x7F, 0x8B, 0x48, 0x1D, 0x8B, 0x50, 0x21,
        0x09, 0xD1, 0xC1, 0xE9, 0x11, 0x75, 0x00
    };
    // EDX indexes the map as (Y & ~255) * 2 | (X >> 8).
    static constexpr std::uint8_t map[] = {
        0x30, 0xD2, 0x01, 0xD2, 0x66, 0x0B, 0x50, 0x1E,
        0x8B, 0x0D, 0x24, 0xF9, 0x87, 0x00, 0xE3, 0x00
    };
    static constexpr std::uint8_t cell[] = {0x8B, 0x0C, 0x91, 0xE3, 0x00};
    static constexpr std::uint8_t ramp[] = {0x8B, 0x91, 0x1B, 0x01, 0x00, 0x00, 0x84, 0xF6, 0x75, 0x00};
    // DL is signed height and DH is zero on the flat path.
    static constexpr std::uint8_t ground[] = {
        0x0F, 0xBE, 0xCA, 0x0F, 0xAF, 0x0D, 0xC0, 0xE7, 0x89, 0x00,
        0x38, 0x70, 0x0D, 0x8B, 0x40, 0x25, 0x74, 0x00
    };
    static constexpr std::uint8_t bridge[] = {0x2B, 0x05, 0xBC, 0x13, 0xAC, 0x00};
    static constexpr std::uint8_t done[] = {0x2B, 0xC1, 0xC3};
    static constexpr std::uint8_t slow[] = {0x8D, 0x48, 0x81, 0xE9};
    constexpr auto size = sizeof(bounds) + sizeof(map) + sizeof(cell) + sizeof(ramp) + sizeof(ground)
        + sizeof(bridge) + sizeof(done) + sizeof(slow) + 4;
    static_assert(size <= 82);
    std::size_t pos = 0;
    auto emit = [&]<std::size_t N>(const std::uint8_t (&bytes)[N]) {
        std::memcpy(dst + pos, bytes, N);
        pos += N;
        return pos;
    };
    auto bind = [&](std::size_t after) {
        assert(pos >= after && pos - after <= 127);
        dst[after - 1] = static_cast<std::uint8_t>(pos - after);
    };
    auto const outside = emit(bounds);
    auto const no_map = emit(map);
    auto const no_cell = emit(cell);
    auto const on_ramp = emit(ramp);
    auto const no_bridge = emit(ground);
    emit(bridge);
    bind(no_bridge);
    emit(done);
    bind(outside);
    bind(no_map);
    bind(no_cell);
    bind(on_ramp);
    emit(slow);
    assert(pos + 4 == size);
    syringe_detail::Store32(dst + pos, slow_va - (site_va + static_cast<std::uint32_t>(size)));
    return size;
}

// Possible rounding carries and exponents outside the normal float range use the retail conversion.
inline std::size_t EmitFastSqrtInPlace(std::uint8_t *dst, std::uint32_t site_va, std::uint32_t fallback_va) {
    if (!dst) return 0;
    static constexpr std::uint8_t carry_check[] = {
        0x8B, 0x44, 0x24, 0x08, 0x25, 0xFF, 0xFF, 0xFF, 0x7F,
        0x8B, 0xC8, 0x83, 0xE1, 0x7F, 0x83, 0xF9, 0x7F, 0x74, 0x00
    };
    static constexpr std::uint8_t exponent_check[] = {
        0x8B, 0xC8, 0xC1, 0xE8, 0x14, 0x2D, 0x81, 0x03, 0x00, 0x00,
        0x3D, 0xFE, 0x00, 0x00, 0x00, 0x73, 0x00
    };
    static constexpr std::uint8_t lookup[] = {
        0x83, 0xE8, 0x7E, 0xC1, 0xE9, 0x07, 0x81, 0xE1, 0xFF, 0x1F, 0x00, 0x00,
        0xA8, 0x01, 0x74, 0x06, 0x81, 0xC9, 0x00, 0x20, 0x00, 0x00,
        0xD1, 0xF8, 0x83, 0xC0, 0x7F, 0x8B, 0x0C, 0x8D, 0xBC, 0x50, 0x86, 0x00,
        0xC1, 0xE0, 0x17, 0x03, 0xC8, 0x89, 0x4C, 0x24, 0x04, 0xD9, 0x44, 0x24, 0x04, 0xC3
    };
    static_assert(sizeof(carry_check) + sizeof(exponent_check) + sizeof(lookup) + 5 <= 105);
    std::size_t p = 0;
    auto emit = [&]<std::size_t N>(const std::uint8_t (&bytes)[N]) {
        std::memcpy(dst + p, bytes, N);
        p += N;
    };
    emit(carry_check);
    auto const je = p - 1;
    emit(exponent_check);
    auto const jae = p - 1;
    emit(lookup);
    auto const slow = p;
    dst[je] = static_cast<std::uint8_t>(slow - (je + 1));
    dst[jae] = static_cast<std::uint8_t>(slow - (jae + 1));
    dst[p++] = 0xE9;
    syringe_detail::Store32(dst + p, fallback_va - (site_va + static_cast<std::uint32_t>(p) + 4u));
    return p + 4;
}

// Pass EBP and the original ESP to the spotlight dispatcher, then resume drawing.
inline std::size_t EmitSpotLightTrampoline(std::uint8_t *dst, std::uint32_t dst_va,
                                           std::uint32_t dispatch_va, std::uint32_t resume_va) {
    if (!dst) return 0;
    dst[0] = 0x8B;
    dst[1] = 0xD4;
    dst[2] = 0x8B;
    dst[3] = 0xCD;
    dst[4] = 0xE8;
    syringe_detail::Store32(dst + 5, dispatch_va - (dst_va + 9u));
    dst[9] = 0xE9;
    syringe_detail::Store32(dst + 10, resume_va - (dst_va + 14u));
    return 14;
}

inline std::array<std::uint8_t, 13> WakeTrampoline(std::uint32_t start, std::uint32_t end,
                                                   std::uint32_t spawn, std::uint8_t interval) noexcept {
    std::array<std::uint8_t, 13> code{0x56, 0x6A, interval, 0xE8, 0, 0, 0, 0, 0xE9};
    syringe_detail::Store32(code.data() + 4, spawn - (start + 8u));
    syringe_detail::Store32(code.data() + 9, end - (start + 13u));
    return code;
}

inline std::array<std::uint8_t, 20> LandTargeting2Trampoline(std::uint32_t start, std::uint32_t pass_va,
                                                            std::uint32_t fail_va, std::uint32_t check_fn) noexcept {
    std::array<std::uint8_t, 20> code{
        0x56, 0x57, 0xE8, 0, 0, 0, 0, 0x84, 0xC0, 0x0F, 0x84, 0, 0, 0, 0, 0xE9
    };
    syringe_detail::Store32(code.data() + 3, check_fn - (start + 7u));
    syringe_detail::Store32(code.data() + 11, fail_va - (start + 15u));
    syringe_detail::Store32(code.data() + 16, pass_va - (start + 20u));
    return code;
}

inline std::array<std::uint8_t, 11> HuntNoTargetTrampoline(std::uint32_t start, std::uint32_t resume_va,
                                                          std::uint32_t handler_fn) noexcept {
    std::array<std::uint8_t, 11> code{0x56, 0xE8, 0, 0, 0, 0, 0xE9};
    syringe_detail::Store32(code.data() + 2, handler_fn - (start + 6u));
    syringe_detail::Store32(code.data() + 7, resume_va - (start + 11u));
    return code;
}

inline std::int32_t ClampDist2DSq(std::int32_t dx, std::int32_t dy) noexcept {
    std::uint64_t const u = static_cast<std::uint64_t>(std::int64_t(dx) * dx)
        + static_cast<std::uint64_t>(std::int64_t(dy) * dy);
    return u > 0x7FFFFFFFULL ? INT32_MAX : static_cast<std::int32_t>(u);
}

inline bool IsEliteFloatBits(std::uint32_t float_bits) noexcept {
    return static_cast<std::uint32_t>(float_bits - 0x40000000u) <= 0x3F800000u;
}

inline bool IsOutOfRange2DSafe(std::int32_t cx, std::int32_t cy, std::int32_t sx, std::int32_t sy,
                               std::int32_t max_range) noexcept {
    auto const dx = static_cast<std::uint64_t>(std::abs(std::int64_t(cx) - sx));
    auto const dy = static_cast<std::uint64_t>(std::abs(std::int64_t(cy) - sy));
    auto const dx_sq = dx * dx;
    auto const sq = dx_sq + dy * dy;
    auto const range = static_cast<std::uint32_t>(max_range);
    std::uint64_t const r_safe = range + (range >> 12) + 2u;
    // A squared distance that overflows 64 bits exceeds every positive padded range.
    return (max_range > 0) & ((sq < dx_sq) | (sq > r_safe * r_safe));
}

inline std::int32_t MatchLocoInterfaceSse2(void *self, const std::uint32_t *riid, bool allow_piggyback,
                                           void **out_obj) noexcept {
    constexpr auto no_interface = static_cast<std::int32_t>(0x80004002u);
    if (!out_obj) return no_interface;
    void *p = nullptr;
    if (self && riid) {
        __m128i const iid = _mm_loadu_si128(reinterpret_cast<const __m128i *>(riid));
        auto const mask = [iid](__m128i target) {
            return _mm_movemask_epi8(_mm_cmpeq_epi32(iid, target));
        };
        constexpr int tail = static_cast<int>(0xD1AFDD24u);
        __m128i const locomotion = _mm_setr_epi32(0x070F3290, 0x11D19841, static_cast<int>(0xA00009B7u), tail);
        __m128i const piggyback = _mm_setr_epi32(static_cast<int>(0x92FEA800u), 0x11D1A184,
                                                 static_cast<int>(0xA0000AB7u), tail);
        __m128i const com = _mm_setr_epi32(0, 0, 0x000000C0, 0x46000000);
        auto *const base = static_cast<std::uint8_t *>(self);
        if (mask(locomotion) == 0xFFFF) {
            p = base + 4;
        } else if (allow_piggyback && mask(piggyback) == 0xFFFF) {
            p = base + 0x18;
        } else if ((mask(com) & 0xFFF0) == 0xFFF0) {
            int const first = _mm_cvtsi128_si32(iid);
            if (first == 0) p = base + 4;
            else if (first == 0x109 || first == 0x10C) p = self;
        }
    }
    *out_obj = p;
    return p ? 0 : no_interface;
}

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
    bool auto_multicore = true;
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
    bool bullet_voxel_cache = true;
    bool detach_bullet_fast = true;
    bool ionblast_draw = true;
    bool bullet_create_fast = true;
    bool infantry_draw_fast = true;
    bool unlimited_control = true;
    bool unlimited_select = true;
    bool arcing_fix = true;
    bool fast_walk_fix = true;
    int workers = 0;
    bool ground_frame_cache = true;
    bool smooth_path_budget = false;
    int path_budget_us = 4000;
    int path_min_quota = 12;
    bool ground_spiral_fast = true;
    bool ground_tile_cache = true;
    bool fast_blitters = true;
    bool detach_anim_fast = true;
    bool enable_fast_buffer_clear = true;
    bool enable_detach_object_fast = true;
    bool enable_fast_dirty_area = true;
    bool enable_parallel_blit_queue = true;
    bool enable_fast_lasers = true;
    bool enable_fast_radar = true;
    bool enable_fx_overdraw_dedup = true;
    bool enable_fast_alpha_shapes = true;
    bool enable_fast_vector_find = true;
    bool enable_fast_hier_path = true;
    bool enable_long_route_cache = true;
    bool enable_threat_bounds_fix = true;
    bool enable_fast_syringe_hooks = true;
    bool enable_fast_regular_path = true;
    bool enable_ai_unstuck_fix = false;
    bool enable_hunt_retention_fix = true;
    bool smart_hunt_targeting = true;
    int wake_throttle = 1;

    bool EffectiveTargeting() const { return enable_combat && targeting; }
    bool EffectiveOwnerCheck() const { return EffectiveTargeting() && owner_check; }
    bool EffectiveSidebar() const { return enable_render && present; }
    bool EffectiveDSurfaceBlit() const { return enable_render && surface_blit && dsurface_blit; }
    bool EffectiveXSurfaceBlit() const { return enable_render && surface_blit && xsurface_blit; }
    bool EffectiveXSurfaceFill() const { return enable_render && surface_fill; }
    bool EffectiveVoxelCache() const { return enable_render && voxel_cache; }
    bool EffectiveLayerSort() const { return enable_render && layer_sort; }
    bool EffectiveReveal() const { return reveal; }
    bool EffectiveBulletVoxelCache() const { return enable_render && bullet_voxel_cache; }
    bool EffectiveDetachBulletFast() const { return enable_combat && detach_bullet_fast; }
    bool EffectiveIonBlastDraw() const { return enable_render && ionblast_draw; }
    bool EffectiveBulletCreateFast() const { return enable_combat && bullet_create_fast; }
    bool EffectiveInfantryDrawFast() const { return enable_render && infantry_draw_fast; }
    bool EffectiveUnlimitedControl() const { return unlimited_control; }
    bool EffectiveUnlimitedSelect() const { return unlimited_select; }
    bool EffectiveArcingFix() const { return arcing_fix; }
    bool EffectiveFastWalkFix() const { return fast_walk_fix; }
    bool EffectiveGroundFrameCache() const { return enable_combat && targeting && ground_frame_cache; }
    bool EffectiveGroundSpiralFast() const { return EffectiveGroundFrameCache() && ground_spiral_fast; }
    bool EffectiveGroundTileCache() const { return EffectiveGroundFrameCache() && ground_tile_cache; }
    bool EffectiveSmoothPathBudget() const { return smooth_path_budget; }
    bool EffectiveFastBlitters() const { return enable_render && fast_blitters; }
    bool EffectiveDetachAnimFast() const { return enable_combat && detach_anim_fast; }
    bool EffectiveFastBufferClear() const { return enable_render && enable_fast_buffer_clear; }
    bool EffectiveDetachObjectFast() const { return enable_combat && enable_detach_object_fast; }
    bool EffectiveFastDirtyArea() const { return enable_render && enable_fast_dirty_area; }
    bool EffectiveParallelBlitQueue() const { return enable_render && fast_blitters && enable_parallel_blit_queue; }
    bool EffectiveFastLasers() const { return enable_render && enable_fast_lasers; }
    bool EffectiveFastRadar() const { return enable_render && enable_fast_radar; }
    bool EffectiveFxOverdrawDedup() const { return enable_render && fast_blitters && enable_fx_overdraw_dedup; }
    bool EffectiveFastAlphaShapes() const { return enable_render && enable_fast_alpha_shapes; }
    bool EffectiveFastVectorFind() const { return enable_combat && enable_fast_vector_find; }
    bool EffectiveFastHierPath() const { return enable_fast_hier_path; }
    bool EffectiveLongRouteCache() const { return enable_long_route_cache; }
    bool EffectiveThreatBoundsFix() const { return enable_threat_bounds_fix; }
    bool EffectiveFastSyringeHooks() const { return enable_fast_syringe_hooks; }
    bool EffectiveFastRegularPath() const { return enable_fast_regular_path; }
    bool EffectiveAIUnstuckFix() const { return enable_ai_unstuck_fix; }
    bool EffectiveHuntRetentionFix() const { return enable_hunt_retention_fix; }
};

struct RetailPaths {
    bool targeting = false, owner_check = false, whole_loop = false, stable = false;
    bool sidebar = false, dsurface_blit = false, xsurface_blit = false, xsurface_fill = false;
    bool voxel_cache = false, layer_sort = false, fast_sort_y = false;
    bool reveal_area1 = false, reveal_area3 = false, parallel_sight = false;
    bool bullet_voxel_cache = false, detach_bullet_fast = false, ionblast_draw = false;
    bool bullet_create_fast = false;
    bool infantry_draw_fast = false, zone_filter = false;
    bool unlimited_control = false;
    bool unlimited_select = false;
    bool arcing_fix = false;
    bool fast_walk_fix = false;
    bool ground_frame_cache = false;
    bool smooth_path_budget = false;
    bool ground_spiral_fast = false;
    bool ground_tile_cache = false;
    bool fast_blitters = false;
    bool detach_anim_fast = false;
    bool fast_buffer_clear = false;
    bool detach_object_fast = false;
    bool fast_dirty_area = false;
    bool parallel_blit_queue = false;
    bool fast_lasers = false;
    bool fast_radar = false;
    bool fx_overdraw_dedup = false;
    bool fast_alpha_shapes = false;
    bool fast_vector_find = false;
    bool fast_hier_path = false;
    bool long_route_cache = false;
    bool threat_bounds_fix = false;
    bool fast_syringe_hooks = false;
    bool fast_regular_path = false;
    bool ai_unstuck_fix = false;
    bool hunt_retention_fix = false;
    bool smart_hunt_targeting = true;
    int wake_throttle = 1;

    bool AnyParallel() const {
        return whole_loop || sidebar || dsurface_blit || xsurface_blit || xsurface_fill
            || layer_sort || parallel_sight || fast_buffer_clear || detach_object_fast || parallel_blit_queue;
    }

    std::uint64_t Mask() const {
        return (std::uint64_t(targeting) << 0) | (std::uint64_t(owner_check) << 1)
            | (std::uint64_t(whole_loop) << 2) | (std::uint64_t(stable) << 3)
            | (std::uint64_t(sidebar) << 4) | (std::uint64_t(dsurface_blit) << 5)
            | (std::uint64_t(xsurface_blit) << 6) | (std::uint64_t(xsurface_fill) << 7)
            | (std::uint64_t(voxel_cache) << 8) | (std::uint64_t(layer_sort) << 9)
            | (std::uint64_t(fast_sort_y) << 10) | (std::uint64_t(reveal_area1) << 11)
            | (std::uint64_t(reveal_area3) << 12) | (std::uint64_t(parallel_sight) << 13)
            | (std::uint64_t(bullet_voxel_cache) << 14) | (std::uint64_t(detach_bullet_fast) << 15)
            | (std::uint64_t(ionblast_draw) << 16) | (std::uint64_t(bullet_create_fast) << 17)
            | (std::uint64_t(infantry_draw_fast) << 18) | (std::uint64_t(zone_filter) << 19)
            | (std::uint64_t(unlimited_control) << 20) | (std::uint64_t(unlimited_select) << 21)
            | (std::uint64_t(arcing_fix) << 22) | (std::uint64_t(fast_walk_fix) << 23)
            | (std::uint64_t(ground_frame_cache) << 24) | (std::uint64_t(smooth_path_budget) << 25)
            | (std::uint64_t(ground_spiral_fast) << 26) | (std::uint64_t(ground_tile_cache) << 27)
            | (std::uint64_t(fast_blitters) << 28) | (std::uint64_t(detach_anim_fast) << 29)
            | (std::uint64_t(fast_buffer_clear) << 30) | (std::uint64_t(detach_object_fast) << 31)
            | (std::uint64_t(fast_dirty_area) << 32) | (std::uint64_t(parallel_blit_queue) << 33)
            | (std::uint64_t(fast_lasers) << 34) | (std::uint64_t(fast_radar) << 35)
            | (std::uint64_t(fx_overdraw_dedup) << 36) | (std::uint64_t(fast_alpha_shapes) << 37)
            | (std::uint64_t(fast_vector_find) << 38) | (std::uint64_t(fast_hier_path) << 39)
            | (std::uint64_t(long_route_cache) << 40) | (std::uint64_t(threat_bounds_fix) << 41)
            | (std::uint64_t(fast_syringe_hooks) << 42) | (std::uint64_t(fast_regular_path) << 43)
            | (std::uint64_t(ai_unstuck_fix) << 44) | (std::uint64_t(hunt_retention_fix) << 45)
            | (std::uint64_t(smart_hunt_targeting && ground_frame_cache) << 46)
            | (std::uint64_t(fast_syringe_hooks ? wake_throttle : 0) << 47);
    }
};

struct SortYIntegrity {
    bool object, animation, building;
};

template<class Span>
SortYIntegrity InspectSortY(Span span) {
    bool const render_41be00 = span(0x0041BE00u, 0x0041BE2Du) == 0x6E60E629u;
    // Attached animations also read the owner's center coordinates.
    bool const center = render_41be00 && span(0x005F65A0u, 0x005F65C1u) == 0xEBE84254u;
    return {
        center && span(0x005F6BD0u, 0x005F6C06u) == 0xD9916A06u,
        center && span(0x00422BC0u, 0x00422BD2u) == 0xF24D022Fu
            && span(0x00422BE0u, 0x00422C65u) == 0x81221A75u,
        span(0x00449410u, 0x0044943Eu) == 0x29EBEAE9u && span(0x00459EF0u, 0x00459F1Bu) == 0x0A83266Du
    };
}

inline constexpr std::uint32_t layer_sort_entry_hash = 0x4EB1C684u, layer_sort_tail_hash = 0x2B1BD7DEu;

// Excludes patched hook spans so runtime code hashes remain stable after installation.
template<class Hash, class Word>
RetailPaths InspectRetail(const PluginSettings &s, Hash hash, Word word) {
    auto span = [&](unsigned begin, unsigned end) { return hash(begin, end, 2166136261u); };
    RetailPaths p;
    p.targeting = s.EffectiveTargeting() && span(ground_hook + 6, 0x6F9C97) == 0x82A8E039
        && span(0x4F9A50, 0x4F9AE0) == 0xF4E3BE9C && span(0x6F9DC0, 0x6F9DC7) == 0x45E101CC;
    p.owner_check = p.targeting && s.EffectiveOwnerCheck();
    p.whole_loop = p.targeting && span(ground_hook + 6, 0x6F9DA1) == 0x3964124D;
    p.ground_frame_cache = p.whole_loop && s.EffectiveGroundFrameCache();
    p.smart_hunt_targeting = s.smart_hunt_targeting && p.ground_frame_cache;
    p.ground_spiral_fast = p.ground_frame_cache && s.EffectiveGroundSpiralFast()
        && span(0x6F9388u, ground_spiral_hook) == 0x65A1375Fu
        && span(ground_spiral_hook + 6, 0x6F93D0u) == 0x04EB7F01u;
    p.ground_tile_cache = p.ground_frame_cache && s.EffectiveGroundTileCache();
    p.zone_filter = p.whole_loop && span(0x56D230u, 0x56D385u) == 0x838A4DD5u;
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
        && span(0x551A30, layer_sort_hook) == layer_sort_entry_hash
        && span(layer_sort_hook + 7, 0x551A85) == layer_sort_tail_hash;
    if (p.layer_sort) {
        auto const sort = InspectSortY(span);
        p.fast_sort_y = sort.object && sort.animation && sort.building;
    }

    bool const map_idx_ok = span(0x5657A0, 0x5657D8) == 0x636B2071;
    p.reveal_area1 = s.EffectiveReveal() && map_idx_ok
        && span(0x5673A0, reveal_area1_hook) == 0xF11B6D56
        && span(reveal_area1_hook + 5, 0x5678D9) == 0x04C3DA22;
    p.reveal_area3 = s.EffectiveReveal() && map_idx_ok
        && span(0x567DA0, reveal_area3_hook) == 0x89B85298
        && span(reveal_area3_hook + 6, 0x567F64) == 0x18A2F715
        && span(0x6D8700, 0x6D8ADD) == 0x99D52497;
    p.parallel_sight = s.enable_parallel_sight && (p.reveal_area1 || p.reveal_area3);
    p.bullet_voxel_cache = s.EffectiveBulletVoxelCache() && bsurf_ok
        && span(bullet_voxel_hook + 6, bullet_voxel_store_hook) == 0x3E47A95Du
        && span(bullet_voxel_store_hook + 6, 0x46B25Au) == 0x6C602E74u
        && span(0x4AF2A0u, 0x4AF310u) == 0x65A4817Eu
        && span(0x753C70u, 0x753C76u) == 0xB9524A37u;
    p.detach_bullet_fast = s.EffectiveDetachBulletFast()
        && span(0x725917u, detach_bullet_hook) == 0x5D47727Du
        && span(detach_bullet_hook + 5, 0x725961u) == 0xA2EE58B1u;
    p.detach_object_fast = p.detach_bullet_fast && s.EffectiveDetachObjectFast()
        && span(0x5F5230u, 0x5F527Du) == 0xA2FF8963u
        && span(0x65AAC0u, 0x65AB0Bu) == 0x98EA3E31u
        && span(0x51AA10u, 0x51AA3Au) == 0x3378D3CFu
        && span(0x7446E0u, 0x744718u) == 0xEFCEC6D6u
        && span(0x44E8F0u, 0x44EB08u) == 0x4539A713u
        && span(0x425150u, 0x4251E7u) == 0xEB2F6B06u
        && span(0x71CFD0u, 0x71CFFAu) == 0x38FC31A8u
        && span(0x62FE90u, 0x62FF1Fu) == 0x06EC2FF3u
        // Ares 3.0 can hook three sites in Techno::Detach and two in Foot::Detach.
        && span(0x7077C0u, 0x707A47u) == 0x3AAE094Fu
        && span(0x707A51u, 0x707B09u) == 0x1152A3BCu
        && span(0x707B0Fu, 0x707B19u) == 0xA8E46B74u
        && span(0x707B1Fu, 0x707CAEu) == 0x8C0C4BBCu
        && span(0x4D9960u, 0x4D99AAu) == 0x4B847120u
        && span(0x4D99B0u, 0x4D9A83u) == 0xFA879AC3u
        && span(0x4D9A89u, 0x4D9BF5u) == 0xB18AB5CFu;
    p.ionblast_draw = s.EffectiveIonBlastDraw() && bsurf_ok
        && span(0x53D850u, ionblast_draw_hook) == 0xBD8738C3u
        && span(ionblast_draw_hook + 5, 0x53D8D8u) == 0x7DBCF62Eu
        && span(0x53D580u, 0x53D84Au) == 0x1B1470DBu;
    p.bullet_create_fast = s.EffectiveBulletCreateFast()
        && span(bullet_create_hook + 6, 0x46B0B4u) == 0x2DC93F7Au;
    p.infantry_draw_fast = s.EffectiveInfantryDrawFast()
        && span(0x5190DFu, infantry_draw_hook) == 0xE231477Du
        && span(infantry_draw_hook + 6, 0x519166u) == 0xA2E9A46Eu
        && span(0x519291u, 0x5192B5u) == 0x24963C36u;
    p.unlimited_control = s.EffectiveUnlimitedControl()
        && span(0x646E90u, outlist_mission4_hook) == 0xA0E08D68u
        && span(outlist_mission4_hook + 10, 0x646F61u) == 0x4A78C35Fu
        && span(0x646F70u, outlist_mission6_hook) == 0x5BC5BDF3u
        && span(outlist_mission6_hook + 10, 0x64703Eu) == 0x1DCC37BFu
        && span(outlist_techno_hook + 10, 0x6FFEB6u) == 0x9EED31E4u
        && span(0x6474DCu, queue_ai_normal_hook) == 0x41C7977Cu
        && span(queue_ai_normal_hook + 7, 0x6475D6u) == 0xBEE637B1u
        && span(queue_ai_multi_hook + 5, 0x647610u) == 0x19CBA493u;
    p.unlimited_select = s.EffectiveUnlimitedSelect()
        // Phobos can redirect the Select_Rubber_Band call without disabling selection.
        && span(0x4ABCC0u, select_band_pre_hook) == 0x9F120F7Eu
        && span(select_band_pre_hook + 6, 0x4ABCEBu) == 0x4C1D8587u
        && span(select_band_post_hook + 6, 0x4ABD15u) == 0xF736D093u
        && span(0x6D3D10u, reset_selectables_hook) == 0x3D062DD7u
        && span(reset_selectables_hook + 10, 0x6D3D40u) == 0x85BC1C8Cu
        && span(add_selectable_hook + 6, 0x6D9F7Bu) == 0x1BC1DEEEu
        && span(0x6DA560u, detach_selectable_hook) == 0x2D77A712u
        && span(detach_selectable_hook + 5, 0x6DA5B0u) == 0xE8F5D1C3u
        && span(0x6DA080u, rubber_band_extra_hook) == 0x6C9AB73Cu
        && span(0x6DA380u, select_at_extra_hook) == 0x513E6723u
        && span(select_at_extra_hook + 5, 0x6DA510u) == 0x088A0847u
        // Ares 3.0 can replace the ten GroupAs bytes without disabling selection.
        && span(0x6DA5C0u, 0x6DA665u) == 0x8E466AC1u
        && span(0x6DA66Fu, select_these_extra_hook) == 0xC30DD1B8u
        && span(selectable_count_hook + 6, 0x6DC427u) == 0x460B3072u
        && span(selectable_object_hook + 7, 0x6DC441u) == 0x2A6194B7u;
    p.arcing_fix = s.EffectiveArcingFix()
        && span(calc_pitch_hook + 7, 0x48A9CDu) == 0x2DEE1F3Du
        && span(0x6FEC90u, 0x6FECB2u) == 0x9D47D3E9u
        && span(0x6FECB8u, arcing_fire_hook) == 0xBEACFE2Eu
        && span(arcing_fire_hook + 7, 0x6FED2Eu) == 0xEC4CB042u
        && span(0x70D590u, 0x70D650u) == 0xEC5DFD0Eu;
    p.fast_walk_fix = s.EffectiveFastWalkFix()
        && span(0x75BD30u, walk_arrive_hook) == 0xC90456DDu
        && span(walk_arrive_hook + 9, walk_clamp_hook) == 0xF50C39A7u
        && span(walk_clamp_hook + 7, 0x75C050u) == 0xD28CD264u
        && span(0x5B11A0u, mech_arrive_hook) == 0x7AC60864u
        && span(mech_arrive_hook + 9, mech_clamp_hook) == 0x24660C5Bu
        && span(mech_clamp_hook + 7, 0x5B1550u) == 0x9DC9CD5Cu;
    p.smooth_path_budget = s.EffectiveSmoothPathBudget()
        && span(find_path_start_hook + 5, 0x42C920u) == 0xEDD9D2A7u
        && span(find_path_end1_hook + 6, 0x42CB42u) == 0x4255AC50u
        && span(find_path_end2_hook + 7, 0x42CCCEu) == 0x93A97641u
        && span(0x75AF16u, walk_path_delay1_hook) == 0xD8578A1Au
        && span(walk_path_delay1_hook + 6, 0x75AF68u) == 0x44832E07u
        && span(0x75B8E2u, walk_path_delay2_hook) == 0xB8386042u
        && span(walk_path_delay2_hook + 6, 0x75B910u) == 0x4E0C41F2u
        && span(0x4B281Bu, drive_path_delay1_hook) == 0xF7A450C2u
        && span(drive_path_delay1_hook + 6, 0x4B284Cu) == 0x1569127Eu
        && span(0x4B3690u, drive_path_delay2_hook) == 0x9D32DA14u
        && span(drive_path_delay2_hook + 6, 0x4B36BCu) == 0xB258439Eu;
    p.fast_blitters = s.EffectiveFastBlitters()
        && span(0x437858u, bit_blit_hook) == 0x88BB7BF6u
        && span(bit_blit_hook + 7, 0x4378F0u) == 0xBD7AE02Au
        && span(0x437D70u, rle_blit_hook) == 0x0F635E7Cu
        && span(rle_blit_hook + 7, 0x437E24u) == 0xEA1F8D83u;
    p.detach_anim_fast = s.EffectiveDetachAnimFast()
        && span(0x725A24u, detach_anim_hook) == 0xFEEC9F6Bu
        && span(detach_anim_hook + 5, 0x725A4Du) == 0x6D3EA122u;
    p.fast_buffer_clear = s.EffectiveFastBufferClear()
        && span(zbuffer_set_hook + 5, 0x7BCB46u) == 0xBE5DBD08u
        && span(abuffer_set_hook + 5, 0x410EC6u) == 0xBE5DBD08u;
    p.fast_dirty_area = s.EffectiveFastDirtyArea()
        && span(register_dirty_area_hook + 9, 0x6D2B42u) == 0xA5C9289Bu;
    p.parallel_blit_queue = p.fast_blitters && s.EffectiveParallelBlitQueue()
        && span(begin_object_pass_hook + 6, 0x6D9427u) == 0x49A28189u
        && span(flush_object_layer_hook + 6, flush_object_post_hook) == 0x0444C8E2u
        && span(flush_object_post_hook + 5, 0x6D97BBu) == 0x1DCF4FD0u
        && span(auto_flush_fill_hook + 6, 0x4BB650u) == 0x64C027A4u
        && span(auto_flush_line_hook + 7, 0x4BA7A0u) == 0x7BDB0FB8u;
    p.fast_lasers = s.EffectiveFastLasers() && span(fast_rgb_line_hook + 7, 0x4BE9B7u) == 0x2D8AA7B7u;
    p.fast_radar = s.EffectiveFastRadar() && span(radar_background_hook + 6, 0x65524Au) == 0xFE15D9F4u;
    p.fx_overdraw_dedup = p.fast_blitters && s.EffectiveFxOverdrawDedup();
    p.fast_alpha_shapes = s.EffectiveFastAlphaShapes()
        && span(0x421534u, alpha_shape_draw_hook) == 0xF17788FBu
        && span(alpha_shape_draw_hook + 5, 0x421699u) == 0x91524D7Au;
    p.fast_vector_find = s.EffectiveFastVectorFind() && span(vector_find_ptr_hook + 6, 0x4E0576u) == 0x7EC09A71u;
    bool const topo_ok = span(astar_reset_hook + 8, 0x42C280u) == 0x1FAC4429u
        && span(unreg_subzone_hook + 7, 0x584E90u) == 0x73871307u
        && span(reg_subzone_hook + 7, 0x5851F0u) == 0x8D1B19BBu;
    p.fast_hier_path = s.EffectiveFastHierPath() && topo_ok
        && span(find_path_hier_hook + 6, 0x42C8F8u) == 0xCA00999Du;
    p.long_route_cache = s.EffectiveLongRouteCache() && topo_ok && map_idx_ok
        && span(0x4D3E10u, basic_path_reuse_hook) == 0x5B998210u
        && span(basic_path_reuse_hook + 7, basic_path_store_hook) == 0xDFAE0F61u
        && span(basic_path_store_hook + 9, 0x4D3ED8u) == 0x429048FBu;
    p.threat_bounds_fix = s.EffectiveThreatBoundsFix()
        && span(0x4FA2E7u, adjust_threat_hook) == 0xF7E21837u
        && span(adjust_threat_hook + 6, 0x4FA34Au) == 0xF2823C4Fu;
    p.fast_syringe_hooks = s.EffectiveFastSyringeHooks();
    p.wake_throttle = p.fast_syringe_hooks ? std::clamp(s.wake_throttle, 0, 2) : 0;
    p.fast_regular_path = s.EffectiveFastRegularPath()
        && span(find_path_regular_hook + 7, 0x42A45Eu) == 0x883C7D39u
        && span(0x429830u, 0x429A8Au) == 0x4DF5A2EAu
        && span(0x42ACF0u, 0x42B070u) == 0x823C45A2u
        && span(0x42B210u, 0x42B415u) == 0xE3DE472Du
        && span(0x42B7F0u, 0x42BC95u) == 0x89089421u
        && word(0x4CAC9Cu) == 0x008650BCu;
    p.ai_unstuck_fix = s.EffectiveAIUnstuckFix()
        && span(team_ai_unstuck_hook + 6, 0x6E9443u) == 0xB84C8780u
        && span(0x6EA870u, 0x6EA8A0u) == 0x01420278u
        && span(0x4B2E85u, drive_ai_unstuck_hook) == 0x5079A8D0u
        && span(drive_ai_unstuck_hook + 10, 0x4B2EC8u) == 0x63EAAABDu
        && span(basic_path_keep_hunt_hook + 6, 0x4D41F3u) == 0xE58BFC38u;
    p.hunt_retention_fix = s.EffectiveHuntRetentionFix()
        && span(foot_override_mission_hook + 7, 0x4D8F78u) == 0x09B0203Bu
        && span(0x5B3650u, 0x5B36A3u) == 0x4AD2B345u
        && span(foot_docked_repair_hook + 9, 0x4DBA27u) == 0x3187D880u
        && span(unit_enter_idle_hook + 6, 0x738D2Au) == 0x408418E7u
        && span(0x70F850u, techno_guard_keep_hunt_hook) == 0x4BBC7D2Eu
        && span(techno_guard_keep_hunt_hook + 6, 0x70F883u) == 0xA594E339u;
    return p;
}

template<class Hash, class Word>
RetailPaths InspectRetail(bool target, bool present, Hash hash, Word word) {
    PluginSettings s;
    s.targeting = target;
    s.present = present;
    return InspectRetail(s, hash, word);
}

inline bool IsAIUnstuckMoveMission(int mission) {
    return mission == 3 || mission == 4 || mission == 16 || mission == 22 || mission == 47
        || mission == 48 || mission == 0x35 || mission == 0x36 || mission == 0x3A;
}

inline bool IsAIUnstuckAttackMission(int mission) {
    return mission == 0 || mission == 1 || mission == 46 || mission == 0x3B;
}

inline bool ShouldKeepHuntOnArrival(int cur_mission, int queued_mission) {
    return cur_mission == 15 && queued_mission == -1;
}

inline bool ShouldKeepHuntOnTechnoGuard(int cur_mission, int sus_mission, int queued_mission, bool blocked_context) {
    return !blocked_context && queued_mission == -1 && (cur_mission == 15 || (cur_mission == 1 && sus_mission == 15));
}

enum class UnitIdleAction { Default, KeepHunt, RestoreSuspended };

inline UnitIdleAction EvaluateUnitEnterIdle(int cur_mission, int sus_mission, int queued_mission, bool is_human) {
    if (queued_mission != -1) return UnitIdleAction::Default;
    if (cur_mission == 15) return UnitIdleAction::KeepHunt;
    if (cur_mission == 1 && sus_mission != -1 && sus_mission != 1 && (!is_human || sus_mission == 15))
        return UnitIdleAction::RestoreSuspended;
    return UnitIdleAction::Default;
}

inline bool ShouldPreserveSuspendedRetaliation(int new_mission, int cur_mission, int sus_mission,
                                               int queued_mission, bool is_human = false) {
    return new_mission == 1 && cur_mission == 1 && queued_mission == -1
        && (is_human ? sus_mission == 15 : sus_mission != 1);
}

struct TaskForceSlot {
    std::int32_t amount;
    std::uint32_t type;
};

// The first slot matching the unit type decides capacity, even if later slots have the same type.
inline bool CanUnitPassRecruitPreFilter(
    std::uint32_t unit_owner, std::uint32_t team_owner, bool is_aircraft,
    std::uint32_t unit_type, std::uint32_t wanted_type, std::uint32_t cur_team, std::uint32_t team,
    bool alive, std::int32_t health, bool in_scenario_init, bool in_limbo,
    bool recruitable, bool recruitable_override, std::int32_t cur_team_priority, std::int32_t team_priority,
    std::uint32_t blocked_or, const TaskForceSlot *slots, const std::int32_t *team_counts,
    std::int32_t num_entries) noexcept {
    if (unit_owner != team_owner || (is_aircraft && unit_type != wanted_type) || cur_team == team) return false;
    if (!alive || health == 0 || (!in_scenario_init && in_limbo)) return false;
    if (!recruitable && !recruitable_override) return false;
    if (cur_team != 0 && cur_team_priority >= team_priority) return false;
    if (blocked_or != 0 || !slots || !team_counts) return false;
    for (std::int32_t k = 0; k < num_entries; ++k) {
        if (slots[k].type == unit_type) return team_counts[k] < slots[k].amount;
    }
    return false;
}

enum class TeamUnstuckAction { None, ForceActive, DropStragglerAndResume, UnjamChokepoint, ClearUnreachableTarget };

struct TeamSnapshot {
    std::uintptr_t team = 0;
    int uid = 0;
    int frame = 0;
    int creation_frame = 0;
    int mission = -1;
    std::uintptr_t target = 0;
    int cx = 0, cy = 0;
    int playing_members = 0;
    int at_target_members = 0;
    bool has_straggler = false;
    bool is_moving = false;
    bool is_full_strength = false;
    bool is_forced_active = false;
    bool is_reforming = false;
    bool is_lagging = false;
    bool has_tag = false;
    bool is_autocreate_or_skirmish = false;
    bool is_move_mission = false;
    bool is_attack_mission = false;
    bool all_ground_unreachable = false;
    bool zero_in_range = false;
};

struct TeamProgress {
    std::uintptr_t team = 0;
    int uid = 0;
    int last_checked = -1;
    int stuck_since = -1;
    int last_action = -1;
    int last_mission = -1;
    std::uintptr_t last_target = 0;
    int last_cx = 0, last_cy = 0;
    int last_member_count = 0;
};

class AIUnstuckTracker {
    static constexpr unsigned Slots = 256;
    static constexpr int CheckInterval = 15;
    static constexpr int MaxAge = 900;
    std::vector<TeamProgress> slots_;
    int last_frame_ = -1;

    static std::uintptr_t TeamHash(std::uintptr_t team, int uid) {
        return (team >> 4) ^ (team >> 14) ^ (static_cast<unsigned>(uid) * 0x9E3779B9u);
    }

    TeamProgress &Lookup(const TeamSnapshot &s) {
        if (slots_.empty()) slots_.resize(Slots);
        auto const hash = TeamHash(s.team, s.uid);
        TeamProgress *replacement = nullptr;
        for (unsigned probe = 0; probe < Slots; ++probe) {
            auto &slot = slots_[(hash + probe) & (Slots - 1u)];
            if (slot.last_checked < 0) {
                if (!replacement || s.frame - replacement->last_checked <= MaxAge) replacement = &slot;
                break;
            }
            if (slot.team == s.team && slot.uid == s.uid) {
                if (s.frame - slot.last_checked <= MaxAge) return slot;
                replacement = &slot;
                break;
            }
            if (!replacement || slot.last_checked < replacement->last_checked) replacement = &slot;
        }
        *replacement = {s.team, s.uid};
        return *replacement;
    }

public:
    bool ShouldCheck(std::uintptr_t team, int uid, int frame) const {
        if (slots_.empty() || frame < last_frame_) return true;
        auto const hash = TeamHash(team, uid);
        for (unsigned probe = 0; probe < Slots; ++probe) {
            auto const &slot = slots_[(hash + probe) & (Slots - 1u)];
            if (slot.last_checked < 0) break;
            if (slot.team == team && slot.uid == uid) {
                int const age = frame - slot.last_checked;
                if (age > MaxAge) break;
                return age >= CheckInterval;
            }
        }
        return true;
    }

    TeamUnstuckAction Evaluate(const TeamSnapshot &s) {
        if (s.frame < last_frame_) std::fill(slots_.begin(), slots_.end(), TeamProgress{});
        last_frame_ = s.frame;
        auto &slot = Lookup(s);
        if (slot.last_checked >= 0 && s.frame - slot.last_checked < CheckInterval) return TeamUnstuckAction::None;
        slot.last_checked = s.frame;

        if (slot.stuck_since < 0 || std::abs(std::int64_t(s.cx) - slot.last_cx) > 256
            || std::abs(std::int64_t(s.cy) - slot.last_cy) > 256 || s.mission != slot.last_mission
            || s.target != slot.last_target || s.playing_members != slot.last_member_count) {
            slot.last_cx = s.cx;
            slot.last_cy = s.cy;
            slot.last_mission = s.mission;
            slot.last_target = s.target;
            slot.last_member_count = s.playing_members;
            slot.stuck_since = s.frame;
            return TeamUnstuckAction::None;
        }
        if (slot.last_action >= 0 && s.frame - slot.last_action < 240) return TeamUnstuckAction::None;

        int const stalled = s.frame - slot.stuck_since;
        TeamUnstuckAction action;
        if (!s.is_moving && !s.is_full_strength && !s.is_forced_active && !s.has_tag
            && s.is_autocreate_or_skirmish && s.playing_members > 0
            && std::int64_t(s.frame) - s.creation_frame >= 450 && stalled >= 300) {
            action = TeamUnstuckAction::ForceActive;
        } else if (s.is_moving && s.playing_members >= 2
                   && (s.is_reforming || s.is_lagging || (s.is_move_mission && s.has_straggler))
                   && stalled >= 180) {
            action = TeamUnstuckAction::DropStragglerAndResume;
        } else if (s.is_moving && s.is_move_mission && !s.has_straggler
                   && s.playing_members >= 1 && stalled >= 240) {
            action = TeamUnstuckAction::UnjamChokepoint;
        } else if (s.is_moving && !s.is_reforming && s.is_attack_mission && s.target != 0
                   && s.zero_in_range && ((s.all_ground_unreachable && stalled >= 180) || stalled >= 240)) {
            action = TeamUnstuckAction::ClearUnreachableTarget;
        } else {
            return TeamUnstuckAction::None;
        }
        slot.last_action = slot.stuck_since = s.frame;
        return action;
    }
};

enum class FootUnstuckAction { None, ScatterOnly, ResetTargetAndScatter, WakeToHunt };

struct FootSnapshot {
    std::uintptr_t unit = 0;
    int uid = 0;
    int frame = 0;
    int x = 0, y = 0;
    int mission = -1;
    bool has_team = false;
    bool has_target = false;
    bool has_navcom = false;
    bool in_weapon_range = false;
    bool is_skirmish = false;
};

struct FootProgress {
    std::uintptr_t unit = 0;
    int uid = 0;
    int first_x = 0, first_y = 0;
    int last_x = 0, last_y = 0;
    int last_seen = -1;
    int stuck_since = -1;
    int last_action = -1;
    bool ever_active = false;
};

class FootUnstuckTracker {
    static constexpr unsigned Slots = 4096;
    static constexpr int MaxAge = 600;
    std::vector<FootProgress> slots_;
    int last_sweep_frame_ = -1;

    static bool IsActiveOrder(int m) {
        return m == 1 || m == 2 || m == 15 || m == 25 || m == 29;
    }

    static bool IsGuardOrder(int m) {
        return m == 5 || m == 11;
    }

    FootProgress &Lookup(const FootSnapshot &s) {
        auto const hash = (s.unit >> 4) ^ (s.unit >> 14) ^ (static_cast<unsigned>(s.uid) * 0x9E3779B9u);
        FootProgress *replacement = nullptr;
        for (unsigned probe = 0; probe < 8; ++probe) {
            auto &slot = slots_[(hash + probe) & (Slots - 1u)];
            if (slot.last_seen < 0) {
                if (!replacement || s.frame - replacement->last_seen <= MaxAge) replacement = &slot;
                break;
            }
            if (slot.unit == s.unit && slot.uid == s.uid) {
                if (s.frame - slot.last_seen <= MaxAge) return slot;
                replacement = &slot;
                break;
            }
            if (!replacement || slot.last_seen < replacement->last_seen) replacement = &slot;
        }
        *replacement = {s.unit, s.uid};
        return *replacement;
    }

public:
    bool BeginSweep(int frame) {
        if (slots_.empty()) slots_.resize(Slots);
        if (frame < last_sweep_frame_) {
            std::fill(slots_.begin(), slots_.end(), FootProgress{});
        } else if (last_sweep_frame_ >= 0 && frame - last_sweep_frame_ < 30) {
            return false;
        }
        last_sweep_frame_ = frame;
        return true;
    }

    FootUnstuckAction Evaluate(const FootSnapshot &s) {
        if (slots_.empty()) slots_.resize(Slots);
        auto &slot = Lookup(s);
        if (slot.last_seen < 0) {
            slot.first_x = slot.last_x = s.x;
            slot.first_y = slot.last_y = s.y;
            slot.last_seen = slot.stuck_since = s.frame;
            slot.ever_active = s.has_team || IsActiveOrder(s.mission);
            return FootUnstuckAction::None;
        }
        slot.last_seen = s.frame;
        if (!slot.ever_active && (s.has_team || IsActiveOrder(s.mission)
            || std::abs(std::int64_t(s.x) - slot.first_x) >= 512
            || std::abs(std::int64_t(s.y) - slot.first_y) >= 512)) {
            slot.ever_active = true;
        }
        if (std::abs(std::int64_t(s.x) - slot.last_x) > 128
            || std::abs(std::int64_t(s.y) - slot.last_y) > 128 || s.in_weapon_range) {
            slot.last_x = s.x;
            slot.last_y = s.y;
            slot.stuck_since = s.frame;
            return FootUnstuckAction::None;
        }
        if (slot.last_action >= 0 && s.frame - slot.last_action < 240) return FootUnstuckAction::None;

        int const stalled = s.frame - slot.stuck_since;
        if (IsActiveOrder(s.mission) && !s.in_weapon_range) {
            if (s.has_target && stalled >= 300) {
                slot.last_action = slot.stuck_since = s.frame;
                return FootUnstuckAction::ResetTargetAndScatter;
            }
            if (stalled >= 180) {
                // A failed scatter leaves the stall timer running for a target reset after cooldown.
                slot.last_action = s.frame;
                return FootUnstuckAction::ScatterOnly;
            }
        }
        if (IsGuardOrder(s.mission) && !s.has_team && !s.has_target && !s.has_navcom
            && (s.is_skirmish || slot.ever_active) && stalled >= 300) {
            slot.last_action = slot.stuck_since = s.frame;
            return FootUnstuckAction::WakeToHunt;
        }
        return FootUnstuckAction::None;
    }
};

inline void SafeAdjustThreatRegions(int *regions, int region_count, int region, int abs_threat, bool neg) {
    static constexpr int offsets[9] = {-131, -130, -129, -1, 0, 1, 129, 130, 131};
    static constexpr int shifts[9] = {2, 1, 2, 1, 0, 1, 2, 1, 2};
    if (!regions || region_count <= 0) return;
    for (int lp = 0; lp < 9; ++lp) {
        std::int64_t const idx = std::int64_t(region) + offsets[lp];
        if (idx < 0 || idx >= region_count) continue;
        int const delta = abs_threat >> shifts[lp];
        int val = regions[idx] + (neg ? -delta : delta);
        if (val < 0) val = 0;
        regions[idx] = val;
    }
}

inline float FastMathSqrtRetailF(double value, const std::uint32_t *sqrt_table) noexcept {
    if (value == 0.0) return 0.0f;
    if (value < 0.0) value = -value;
    // Keep the narrowed float bits in registers on x86 MSVC.
    std::uint32_t const bits = static_cast<std::uint32_t>(
        _mm_cvtsi128_si32(_mm_castps_si128(_mm_cvtsd_ss(_mm_setzero_ps(), _mm_set_sd(value)))));
    int exp = static_cast<int>(bits >> 23) - 127;
    std::uint32_t mant = bits & 0x7FFFFFu;
    if (exp & 1) mant |= 0x800000u;
    exp >>= 1;
    std::uint32_t const out = sqrt_table[mant >> 10] + (static_cast<std::uint32_t>(exp + 127) << 23);
    return std::bit_cast<float>(out);
}

inline double FastMathSqrtRetail(double value, const std::uint32_t *sqrt_table) noexcept {
    return static_cast<double>(FastMathSqrtRetailF(value, sqrt_table));
}

inline double FastMathAtan2Retail(double y_d, double x_d, float scale, const float *atan_table,
                                  float half_pi, float neg_half_pi, double pi) noexcept {
    float const x = static_cast<float>(x_d);
    float const y = static_cast<float>(y_d);
    if (x == 0.0f) {
        if (y == 0.0f) return 0.0;
        return y > 0.0f ? static_cast<double>(half_pi) : static_cast<double>(neg_half_pi);
    }
    float const ratio = std::fabs(y / x) * (1.0f / scale);
    double res = ratio < 4097.0f ? double(atan_table[static_cast<int>(ratio)]) : double(half_pi);
    if (x < 0.0f) res = pi - res;
    if (y < 0.0f) res = -res;
    return res;
}

// Odd samples advance one entry unless already at the end of the sine or cosine range.
inline float FastMathSinCosRetailF(double rad, float scale, const float *sin_table, bool is_cos) noexcept {
    int const raw = static_cast<int>(rad * static_cast<double>(scale));
    bool const odd = (raw & 1) != 0;
    int idx = (raw / 2) % 8192;
    if (idx < 0) idx += 8192;
    if (is_cos) idx += 2048;
    if (odd && idx < (is_cos ? 0x27FF : 0x1FFF)) ++idx;
    return sin_table[idx];
}

inline double FastMathSinCosRetail(double rad, float scale, const float *sin_table, bool is_cos) noexcept {
    return static_cast<double>(FastMathSinCosRetailF(rad, scale, sin_table, is_cos));
}

inline float RetailFastSqrtFromTable(std::uint32_t d2, const std::uint32_t *tab) {
    if (d2 == 0) return 0.0f;
    float f = static_cast<float>(static_cast<double>(d2));
    std::uint32_t bits;
    std::memcpy(&bits, &f, sizeof(bits));
    std::int16_t expo = static_cast<std::int16_t>((bits >> 23) - 127);
    bits &= 0x007FFFFFu;
    if (expo & 1) bits |= 0x00800000u;
    expo >>= 1;
    std::uint32_t const out = tab[bits >> 10] + (static_cast<std::uint32_t>(static_cast<int>(expo) + 127) << 23);
    std::memcpy(&f, &out, sizeof(f));
    return f;
}

class RetailFastSqrtLut {
    std::array<float, 4096> small_{};
    bool ready_ = false;

public:
    float Lookup(int d2, const std::uint32_t *tab) {
        if (!ready_) {
            for (std::uint32_t i = 0; i < small_.size(); ++i)
                small_[i] = RetailFastSqrtFromTable(i, tab);
            ready_ = true;
        }
        if (static_cast<unsigned>(d2) < 4096u) return small_[d2];
        return RetailFastSqrtFromTable(static_cast<std::uint32_t>(d2), tab);
    }
};

// A start frame of -1 keeps the remaining rotation time fixed.
inline bool FacingIsRotatingAt(int start_frame, int timer_frames, std::int16_t rot, int cur_frame) noexcept {
    if (rot <= 0) return false;
    int rem = timer_frames;
    if (start_frame != -1) {
        int const elapsed = cur_frame - start_frame;
        if (elapsed >= rem) return false;
        rem -= elapsed;
    }
    return rem != 0;
}

inline std::uint16_t FacingCurrentRawAt(std::uint16_t desired, std::uint16_t start, int start_frame,
                                        int timer_frames, std::int16_t rot, int cur_frame) noexcept {
    if (rot <= 0) return desired;
    int rem = timer_frames;
    if (start_frame != -1) {
        int const elapsed = cur_frame - start_frame;
        if (elapsed >= rem) return desired;
        rem -= elapsed;
    }
    if (rem == 0) return desired;
    int const diff = static_cast<int>(static_cast<std::int16_t>(desired - start));
    int const abs_diff = diff < 0 ? -diff : diff;
    int const steps = static_cast<std::int16_t>(abs_diff / static_cast<int>(rot));
    if (steps <= 0) return desired;
    return static_cast<std::uint16_t>(desired - static_cast<std::uint16_t>((diff / steps) * rem));
}

struct RegularPathNode {
    std::uint32_t cell_slot;
    int parent;
    int cell_height;
    int path_len;
    float move_cost;
    float score;
    std::uint8_t step_face;
};

class RegularMinHeap {
public:
    static constexpr int MaxNodes = 65536;
    struct Item {
        std::uint32_t key;
        std::uint32_t node_idx;
    };

    static constexpr std::uint32_t FloatOrderKey(float s) noexcept {
        std::uint32_t const b = std::bit_cast<std::uint32_t>(s);
        return (b & 0x80000000u) ? ~b : (b ^ 0x80000000u);
    }

    void Clear() {
        if (items_.empty()) items_.resize(MaxNodes + 1);
        size_ = 0;
    }
    bool Empty() const { return size_ == 0; }
    int Size() const { return size_; }

    void Push(float score, std::uint32_t idx) {
        if (size_ >= MaxNodes) return;
        if (items_.empty()) Clear();
        auto const key = FloatOrderKey(score);
        int pos = ++size_;
        while (pos > 1) {
            int const parent = pos / 2;
            if (items_[parent].key <= key) break;
            items_[pos] = items_[parent];
            pos = parent;
        }
        items_[pos] = {key, idx};
    }

    int Pop() {
        if (Empty()) return -1;
        int const result = static_cast<int>(items_[1].node_idx);
        auto const tail = items_[size_--];
        if (!Empty()) SiftDown(tail);
        return result;
    }

    int ReplaceOrPop(int candidate_idx, float candidate_score) {
        if (candidate_idx < 0) return Pop();
        auto const key = FloatOrderKey(candidate_score);
        if (Empty() || key < items_[1].key) return candidate_idx;
        int const result = static_cast<int>(items_[1].node_idx);
        SiftDown({key, static_cast<std::uint32_t>(candidate_idx)});
        return result;
    }

private:
    std::vector<Item> items_;
    int size_ = 0;

    void SiftDown(Item item) {
        int pos = 1;
        while (pos * 2 <= size_) {
            int child = pos * 2;
            if (child < size_ && items_[child + 1].key < items_[child].key) ++child;
            if (item.key <= items_[child].key) break;
            items_[pos] = items_[child];
            pos = child;
        }
        items_[pos] = item;
    }
};

class RegularPathScratch {
    std::vector<RegularPathNode> nodes_;
    int active_nodes_ = 0;
    std::vector<std::uint32_t> blocked_stamp_;
    std::vector<std::int16_t> blocked_height_;
    std::uint32_t stamp_ = 0;

public:
    RegularMinHeap heap_;

    bool Reset(int grid_cells) {
        if (grid_cells < 0) return false;
        try {
            if (nodes_.empty()) nodes_.resize(RegularMinHeap::MaxNodes);
            heap_.Clear();
            blocked_height_.resize(static_cast<std::size_t>(grid_cells));
            blocked_stamp_.resize(static_cast<std::size_t>(grid_cells));
        } catch (...) {
            return false;
        }
        active_nodes_ = 0;
        if (++stamp_ == 0) {
            std::fill(blocked_stamp_.begin(), blocked_stamp_.end(), 0u);
            stamp_ = 1;
        }
        return true;
    }

    int AllocNode(const RegularPathNode &node = {}) {
        if (active_nodes_ >= static_cast<int>(nodes_.size())) return -1;
        nodes_[active_nodes_] = node;
        return active_nodes_++;
    }

    int AllocNode(std::uint32_t cell_slot, int parent, int cell_height, int path_len,
                  float move_cost, float score, std::uint8_t step_face) {
        return AllocNode({cell_slot, parent, cell_height, path_len, move_cost, score, step_face});
    }

    RegularPathNode &Node(int idx) { return nodes_[idx]; }
    const RegularPathNode &Node(int idx) const { return nodes_[idx]; }
    RegularMinHeap &Heap() { return heap_; }

    bool IsFlatBlocked(int idx, int height) const {
        return static_cast<std::size_t>(idx) < blocked_stamp_.size()
            && blocked_stamp_[idx] == stamp_ && blocked_height_[idx] == height;
    }

    void MarkFlatBlocked(int idx, int height) {
        if (static_cast<std::size_t>(idx) >= blocked_stamp_.size() || height < INT16_MIN || height > INT16_MAX) return;
        blocked_stamp_[idx] = stamp_;
        blocked_height_[idx] = static_cast<std::int16_t>(height);
    }
};

struct HierHeapItem {
    float score;
    std::uint32_t node_idx;
};

class HierMinHeap {
    std::array<HierHeapItem, 10001> items_;
    unsigned size_ = 0;

public:
    void Clear() { size_ = 0; }
    bool Empty() const { return size_ == 0; }

    void Push(float score, std::uint32_t idx) {
        if (size_ == items_.size()) return;
        unsigned pos = size_++;
        while (pos) {
            unsigned const parent = (pos - 1) / 2;
            if (!(score < items_[parent].score)) break;
            items_[pos] = items_[parent];
            pos = parent;
        }
        items_[pos] = {score, idx};
    }

    HierHeapItem Pop() {
        if (Empty()) return {};
        auto const top = items_[0];
        auto const tail = items_[--size_];
        unsigned pos = 0;
        while (pos * 2 + 1 < size_) {
            unsigned child = pos * 2 + 1;
            if (child + 1 < size_ && items_[child + 1].score < items_[child].score) ++child;
            if (!(items_[child].score < tail.score)) break;
            items_[pos] = items_[child];
            pos = child;
        }
        items_[pos] = tail;
        return top;
    }
};

class HierPathCache {
public:
    static constexpr unsigned Slots = 512;

    struct Entry {
        std::uint64_t epoch = 0;
        int level_count = 0;
        int start = -1, end = -1, mzone = -1;
        int count = 0;
        bool ok = false;
        std::array<std::uint16_t, 500> path{};
    };

    void Sync(std::uint64_t epoch, int frame) {
        if (frame < last_frame_) ++local_epoch_;
        last_frame_ = frame;
        auto const key_epoch = KeyEpoch(epoch);
        if (key_epoch != current_epoch_) {
            current_epoch_ = key_epoch;
            next_.fill(0);
        }
    }

    const Entry *Find(int level, std::uint64_t epoch, int level_count, int start, int end, int mzone) const {
        if (static_cast<unsigned>(level) >= levels_.size() || levels_[level].empty()) return nullptr;
        auto const key_epoch = KeyEpoch(epoch);
        if (key_epoch != current_epoch_) return nullptr;
        unsigned const index = Index(start, end, mzone);
        for (unsigned probe = 0; probe < 2; ++probe) {
            auto const &slot = levels_[level][(index + probe) & (Slots - 1u)];
            if (slot.epoch == key_epoch && slot.level_count == level_count
                && slot.start == start && slot.end == end && slot.mzone == mzone) return &slot;
        }
        return nullptr;
    }

    void Store(int level, std::uint64_t epoch, int level_count, int start, int end, int mzone,
               bool ok, const std::uint16_t *path, int count) {
        if (static_cast<unsigned>(level) >= levels_.size() || level_count <= 0
            || (ok && (!path || count <= 0 || count > 500))) return;
        Sync(epoch, last_frame_);
        auto &slots = levels_[level];
        if (slots.empty()) {
            try {
                slots.resize(Slots);
            } catch (...) {
                return;
            }
        }
        unsigned const index = Index(start, end, mzone);
        Entry *target = nullptr;
        for (unsigned probe = 0; probe < 2; ++probe) {
            auto &slot = slots[(index + probe) & (Slots - 1u)];
            if (slot.start == start && slot.end == end && slot.mzone == mzone && slot.level_count == level_count) {
                target = &slot;
                break;
            }
            if (!target && (slot.epoch != current_epoch_ || !slot.level_count)) target = &slot;
        }
        if (!target) {
            target = &slots[(index + next_[level]) & (Slots - 1u)];
            next_[level] ^= 1u;
        }
        target->epoch = current_epoch_;
        target->level_count = level_count;
        target->start = start;
        target->end = end;
        target->mzone = mzone;
        target->ok = ok;
        target->count = ok ? count : 0;
        if (ok) std::copy_n(path, count, target->path.data());
    }

private:
    std::array<std::vector<Entry>, 3> levels_;
    std::array<unsigned, 3> next_{};
    std::uint64_t local_epoch_ = 0, current_epoch_ = 0;
    int last_frame_ = -1;

    std::uint64_t KeyEpoch(std::uint64_t epoch) const { return epoch ^ (local_epoch_ << 32); }

    static unsigned Index(int start, int end, int mzone) {
        return ((start * 73856093u) ^ (end * 19349663u) ^ (mzone * 83492791u)) & (Slots - 1u);
    }
};

static constexpr short AdjacentCellDx[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static constexpr short AdjacentCellDy[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

inline constexpr int Dir8TurnDistance(int dir, int facing) noexcept {
    return std::min((dir - facing) & 7, (facing - dir) & 7);
}

struct FlowFieldKey {
    std::int16_t goal_bx, goal_by, base_height;
    std::uint16_t land_mask;
    std::uint32_t allies;
    std::uint8_t coarse_shift = 2;
    std::uint8_t mode = 0; // Bit 0 separates armed paths; bit 1 separates infantry paths.
    bool operator==(const FlowFieldKey &) const = default;
};

class FlowFieldCache {
public:
    static constexpr int Window = 192, Half = Window / 2, Cells = Window * Window;
    static constexpr int Buckets = 32, MaxDist = 720, MaxMoves = 48;
    static constexpr int NumSlots = 128, TriggerHits = 2, HitWindow = 24, TtlFrames = 40;

private:
    static constexpr std::uint16_t Unvisited = 0xFFFFu, Blocked = 0xFFFEu;
    static constexpr int FirstSeedRow = (Half - 2) * Window;
    static constexpr int NeighborDelta[8] = {-Window, -Window + 1, 1, Window + 1, Window, Window - 1, -1, -Window - 1};
    static_assert(Window <= 256 && Cells <= 65536 && MaxDist < Blocked);

    struct Slot {
        FlowFieldKey key{};
        std::uint64_t epoch = 0;
        int first_hit_frame = -1, built_frame = -1, last_used_frame = -1, hits = 0;
        int origin_x = 0, origin_y = 0;
        std::vector<std::uint16_t> dist;
        std::vector<std::uint8_t> next_dir;

        int Index(int x, int y) const {
            auto const dx = static_cast<unsigned>(x) - static_cast<unsigned>(origin_x);
            auto const dy = static_cast<unsigned>(y) - static_cast<unsigned>(origin_y);
            if (dx >= Window || dy >= Window) return -1;
            return static_cast<int>(dy * Window + dx);
        }
    };
    struct Storage {
        std::array<Slot, NumSlots> slots;
        std::array<std::vector<std::uint32_t>, Buckets> buckets_;
    };
    std::unique_ptr<Storage> storage_;

    Slot *Lookup(const FlowFieldKey &key, std::uint64_t epoch, int frame, bool create) {
        if (!storage_) {
            if (!create) return nullptr;
            storage_ = std::make_unique<Storage>();
        }
        Slot *victim = &storage_->slots.front();
        for (auto &s : storage_->slots) {
            if (!create && s.built_frame < 0) continue;
            if (s.last_used_frame >= 0) {
                bool const stale = s.built_frame < 0 ? frame - s.first_hit_frame > HitWindow
                                                    : frame - s.built_frame > TtlFrames;
                if (s.epoch != epoch || frame < s.last_used_frame || stale) {
                    if (create) s.last_used_frame = -1;
                } else if (s.key == key) {
                    s.last_used_frame = frame;
                    return &s;
                }
            }
            if (create && s.last_used_frame < victim->last_used_frame) victim = &s;
        }
        if (!create) return nullptr;
        victim->key = key;
        victim->epoch = epoch;
        victim->first_hit_frame = victim->last_used_frame = frame;
        victim->built_frame = -1;
        victim->hits = 0;
        int const shift = key.coarse_shift;
        int const block_size = 1 << shift;
        int const center_x = (key.goal_bx << shift) + (block_size >> 1);
        int const center_y = (key.goal_by << shift) + (block_size >> 1);
        victim->origin_x = center_x - Half;
        victim->origin_y = center_y - Half;
        return victim;
    }

    template<class EvalCost>
    void Build(Slot &s, int target, int target_x, int target_y, EvalCost &eval_cost) {
        s.dist.assign(Cells, Unvisited);
        if (s.next_dir.size() != Cells) s.next_dir.resize(Cells);
        auto &buckets = storage_->buckets_;
        for (auto &bucket : buckets) {
            bucket.clear();
            bucket.reserve(512);
        }
        int queued = 0;
        auto enqueue = [&](int i, int x, int y, int d) {
            s.dist[i] = static_cast<std::uint16_t>(d);
            auto const packed = (std::uint32_t(y) << 24) | (std::uint32_t(x) << 16) | std::uint32_t(i);
            buckets[d & (Buckets - 1)].push_back(packed);
            ++queued;
        };
        auto seed = [&](int i, int x, int y) {
            s.next_dir[i] = 0xFFu;
            enqueue(i, x, y, 0);
        };
        // The exact destination always attracts paths; both block sizes share only the passable 4x4 core.
        seed(target, target_x, target_y);
        for (int y = Half - 2, row = FirstSeedRow; y < Half + 2; ++y, row += Window) {
            for (int x = Half - 2; x < Half + 2; ++x) {
                int const i = row + x;
                if (i == target) continue;
                int const c = eval_cost(s.origin_x + x, s.origin_y + y);
                if (c <= 0 || c >= Buckets) s.dist[i] = Blocked;
                else seed(i, x, y);
            }
        }
        for (int d = 0; d <= MaxDist; ++d) {
            auto &bucket = buckets[d & (Buckets - 1)];
            for (auto const packed : bucket) {
                int const u = packed & 0xFFFFu, ux = (packed >> 16) & 0xFFu, uy = packed >> 24;
                bool const interior = ux > 0 && ux < Window - 1 && uy > 0 && uy < Window - 1;
                for (int face = 0; face < 8; ++face) {
                    int const vx = ux + AdjacentCellDx[face], vy = uy + AdjacentCellDy[face];
                    if (!interior && (static_cast<unsigned>(vx) >= Window || static_cast<unsigned>(vy) >= Window))
                        continue;
                    int const v = u + NeighborDelta[face];
                    if (s.dist[v] != Unvisited) continue;
                    int const c = eval_cost(s.origin_x + vx, s.origin_y + vy);
                    // Later arrivals cannot bring an over-budget cell back within reach.
                    if (c <= 0 || c >= Buckets || d + c > MaxDist) {
                        s.dist[v] = Blocked;
                        continue;
                    }
                    enqueue(v, vx, vy, d + c);
                    s.next_dir[v] = static_cast<std::uint8_t>((face + 4) & 7);
                }
            }
            queued -= static_cast<int>(bucket.size());
            bucket.clear();
            if (queued == 0) break;
        }
    }

    struct AllowAnyStep {
        bool operator()(int, int) const { return true; }
    };

    template<bool MayBuild, class EvalCost, class CheckTail>
    bool TryTrace(const FlowFieldKey &key, std::uint64_t epoch, int frame,
                  int from_x, int from_y, int to_x, int to_y, EvalCost &eval_cost,
                  int *out_moves, int max_moves, int &out_steps, int &out_cost, CheckTail &check_tail,
                  int trigger_hits = TriggerHits) {
        out_steps = out_cost = 0;
        if (!out_moves || max_moves <= 0 || frame < 0) return false;
        if (key.coarse_shift != 2 && key.coarse_shift != 3) return false;
        try {
            auto *slot = Lookup(key, epoch, frame, MayBuild);
            if (!slot) return false;
            auto &s = *slot;
            int const start = s.Index(from_x, from_y), target = s.Index(to_x, to_y);
            if (start < 0 || target < 0) return false;
            if constexpr (MayBuild) {
                if (s.built_frame < 0) {
                    if (++s.hits < trigger_hits) return false;
                    Build(s, target, to_x - s.origin_x, to_y - s.origin_y, eval_cost);
                    s.built_frame = frame;
                }
            }
            if (start == target || s.dist[start] >= Blocked) return false;
            int const first_dir = s.next_dir[start];
            if (first_dir >= 8) return false;
            int const nx0 = from_x + AdjacentCellDx[first_dir], ny0 = from_y + AdjacentCellDy[first_dir];
            int best_v = s.Index(nx0, ny0);
            if (best_v < 0 || s.dist[best_v] >= s.dist[start]) return false;
            int const c0 = eval_cost(nx0, ny0);
            int best_dir = c0 > 0 ? first_dir : -1;
            if (c0 != 1) {
                // Only the first move may leave the downhill path to use an empty lane.
                int best_dist = s.dist[start] + 6, best_turn = 5;
                for (int d = 0; d < 8; ++d) {
                    int const vx = from_x + AdjacentCellDx[d], vy = from_y + AdjacentCellDy[d];
                    int const v = s.Index(vx, vy);
                    if (v < 0 || s.dist[v] >= Blocked || s.dist[v] > best_dist) continue;
                    int const turn = Dir8TurnDistance(d, first_dir);
                    if (s.dist[v] == best_dist && turn >= best_turn) continue;
                    if ((d == first_dir ? c0 : eval_cost(vx, vy)) != 1) continue;
                    best_dir = d;
                    best_v = v;
                    best_dist = s.dist[v];
                    best_turn = turn;
                }
                if (best_dir < 0) return false;
            }

            int const limit = std::min(max_moves, MaxMoves);
            int moves[MaxMoves];
            moves[0] = best_dir;
            from_x += AdjacentCellDx[best_dir];
            from_y += AdjacentCellDy[best_dir];
            int cur = best_v, steps = 1;
            while (steps < limit && cur != target && s.dist[cur] != 0) {
                int const dir = s.next_dir[cur];
                if (dir >= 8) return false;
                from_x += AdjacentCellDx[dir];
                from_y += AdjacentCellDy[dir];
                int const next = s.Index(from_x, from_y);
                if (next < 0 || next == start || s.dist[next] >= s.dist[cur]) return false;
                if (steps == 1 ? eval_cost(from_x, from_y) <= 0 : !check_tail(from_x, from_y)) return false;
                moves[steps++] = dir;
                cur = next;
            }
            std::copy_n(moves, steps, out_moves);
            out_steps = steps;
            out_cost = std::max<int>(1, s.dist[start]);
            return true;
        } catch (const std::bad_alloc &) {
            return false;
        }
    }

public:
    template<class EvalCost>
    static bool OpenOrBoxedIn(int x, int y, int first_dir, EvalCost eval_cost) {
        if (static_cast<unsigned>(first_dir) >= 8u) return false;
        auto open = [&](int d) { return eval_cost(x + AdjacentCellDx[d], y + AdjacentCellDy[d]) == 1; };
        if (open(first_dir)) return true;
        for (int d = 0; d < 8; ++d) {
            if (d != first_dir && open(d)) return false;
        }
        return true;
    }

    template<class EvalCost, class CheckTail = AllowAnyStep>
    bool TryBuildOrTrace(const FlowFieldKey &key, std::uint64_t epoch, int frame,
                         int from_x, int from_y, int to_x, int to_y, EvalCost eval_cost,
                         int *out_moves, int max_moves, int &out_steps, int &out_cost, CheckTail check_tail = {},
                         int trigger_hits = TriggerHits) {
        return TryTrace<true>(key, epoch, frame, from_x, from_y, to_x, to_y, eval_cost,
                              out_moves, max_moves, out_steps, out_cost, check_tail, trigger_hits);
    }

    template<class EvalCost, class CheckTail = AllowAnyStep>
    bool TryTraceExisting(const FlowFieldKey &key, std::uint64_t epoch, int frame,
                          int from_x, int from_y, int to_x, int to_y, EvalCost eval_cost,
                          int *out_moves, int max_moves, int &out_steps, int &out_cost, CheckTail check_tail = {}) {
        return TryTrace<false>(key, epoch, frame, from_x, from_y, to_x, to_y, eval_cost,
                               out_moves, max_moves, out_steps, out_cost, check_tail);
    }
};

struct DriveStallSlot {
    std::uintptr_t foot = 0;
    int uid = 0;
    std::int16_t cell_x = 0, cell_y = 0, prev_x = -1, prev_y = -1;
    int stuck_since = -1, last_nudge = -1, last_frame = -1;
};

class DriveStallTracker {
public:
    static constexpr std::size_t NumSlots = 4096;

private:
    using Slots = std::array<DriveStallSlot, NumSlots>;
    std::unique_ptr<Slots> slots_;

    static std::size_t Index(std::uintptr_t foot, int uid) noexcept {
        return ((foot >> 4) ^ (foot >> 14) ^ static_cast<std::uint32_t>(uid)) & (NumSlots - 1u);
    }

public:
    int UpdateAndStuckFrames(std::uintptr_t foot, int uid, int frame, int cx, int cy,
                             int &out_prev_x, int &out_prev_y, int &out_since_nudge) noexcept {
        if (!slots_) {
            slots_.reset(new (std::nothrow) Slots);
            if (!slots_) return 0;
        }
        auto &slot = (*slots_)[Index(foot, uid)];
        bool const reset = slot.last_frame < 0 || frame < slot.last_frame || slot.foot != foot || slot.uid != uid;
        if (reset || cx != slot.cell_x || cy != slot.cell_y) {
            slot.foot = foot;
            slot.uid = uid;
            slot.prev_x = reset ? std::int16_t(-1) : slot.cell_x;
            slot.prev_y = reset ? std::int16_t(-1) : slot.cell_y;
            slot.cell_x = static_cast<std::int16_t>(cx);
            slot.cell_y = static_cast<std::int16_t>(cy);
            slot.stuck_since = frame;
            slot.last_nudge = -1000;
        }
        slot.last_frame = frame;
        out_prev_x = slot.prev_x;
        out_prev_y = slot.prev_y;
        out_since_nudge = static_cast<int>(std::min<std::int64_t>(std::int64_t(frame) - slot.last_nudge, INT32_MAX));
        return frame - slot.stuck_since;
    }

    void MarkNudge(std::uintptr_t foot, int uid, int frame) noexcept {
        if (!slots_) return;
        auto &slot = (*slots_)[Index(foot, uid)];
        if (slot.foot == foot && slot.uid == uid) slot.last_nudge = frame;
    }

    static int PickOpenSideStep(int cur_x, int cur_y, int dest_x, int dest_y, int blocked_dir,
                                int prev_x, int prev_y, int facing_dir8, int stuck_frames, auto &&is_open) {
        auto distance_sq = [dest_x, dest_y](int x, int y) {
            std::int64_t const dx = std::int64_t(x) - dest_x, dy = std::int64_t(y) - dest_y;
            return dx * dx + dy * dy;
        };
        auto best_dist_sq = distance_sq(cur_x, cur_y) + (stuck_frames >= 20 ? 16 : 6);
        int best_dir = -1, best_turn = 5;
        for (int dir = 0; dir < 8; ++dir) {
            if (dir == blocked_dir) continue;
            int const nx = cur_x + AdjacentCellDx[dir], ny = cur_y + AdjacentCellDy[dir];
            if (nx == prev_x && ny == prev_y && stuck_frames < 20) continue;
            auto const ndist_sq = distance_sq(nx, ny);
            if (ndist_sq > best_dist_sq) continue;
            int const turn = Dir8TurnDistance(dir, facing_dir8);
            if (ndist_sq == best_dist_sq && turn >= best_turn) continue;
            if (!is_open(dir, nx, ny)) continue;
            best_dir = dir;
            best_dist_sq = ndist_sq;
            best_turn = turn;
        }
        return best_dir;
    }
};

struct LongRouteEntry {
    std::uintptr_t unit = 0, navcom = 0, house = 0;
    int unique_id = 0, mzone = -1, speed = -1, last_frame = -1;
    std::uint64_t epoch = 0;
    short dest_x = 0, dest_y = 0;
    int length = 0, cursor = 0;
    std::array<std::int8_t, 512> steps{};
    std::array<short, 512> cx{}, cy{};
};

class LongRouteCache {
public:
    static constexpr unsigned Slots = 1024;

    void SyncFrame(int frame) {
        if (frame < last_frame_) Clear();
        last_frame_ = frame;
    }

    void Clear() {
        for (auto &slot : slots_) slot.unit = 0;
        last_frame_ = -1;
    }

    bool HasUnit(std::uintptr_t unit) const {
        if (!unit || slots_.empty()) return false;
        auto const index = ((unit >> 4) ^ (unit >> 14)) & (Slots - 1u);
        for (unsigned probe = 0; probe < 4; ++probe) {
            auto const &slot = slots_[(index + probe) & (Slots - 1u)];
            if (slot.unit == unit) return true;
        }
        return false;
    }

    void Invalidate(std::uintptr_t unit) {
        if (auto *entry = Lookup(unit, false)) entry->unit = 0;
    }

    void Store(std::uintptr_t unit, int unique_id, std::uint64_t epoch, int frame, std::uintptr_t navcom,
               std::uintptr_t house, short dest_x, short dest_y, int mzone, int speed,
               short start_x, short start_y, const int *workpath, int max_len) {
        SyncFrame(frame);
        if (!unit) return;
        int const limit = workpath ? std::min(max_len, 511) : 0;
        int valid = 0;
        while (valid < limit && static_cast<unsigned>(workpath[valid]) < 8u) ++valid;
        if (valid < 24) {
            Invalidate(unit);
            return;
        }
        if (slots_.empty()) {
            try {
                slots_.resize(Slots);
            } catch (...) {
                return;
            }
        }
        auto &entry = *Lookup(unit, true);
        entry.unit = unit;
        entry.unique_id = unique_id;
        entry.epoch = epoch;
        entry.last_frame = frame;
        entry.navcom = navcom;
        entry.house = house;
        entry.dest_x = dest_x;
        entry.dest_y = dest_y;
        entry.mzone = mzone;
        entry.speed = speed;
        entry.length = valid;
        entry.cursor = 0;
        entry.cx[0] = start_x;
        entry.cy[0] = start_y;
        for (int k = 0; k < valid; ++k) {
            int const dir = workpath[k];
            entry.steps[k] = static_cast<std::int8_t>(dir);
            entry.cx[k + 1] = static_cast<short>(entry.cx[k] + AdjacentCellDx[dir]);
            entry.cy[k + 1] = static_cast<short>(entry.cy[k] + AdjacentCellDy[dir]);
        }
    }

    template<class ValidateStep>
    int TryTakeSegment(std::uintptr_t unit, int unique_id, std::uint64_t epoch, int frame,
                       std::uintptr_t navcom, std::uintptr_t house, short dest_x, short dest_y,
                       int mzone, int speed, short cur_x, short cur_y, int *out_path24, ValidateStep validate_step) {
        SyncFrame(frame);
        auto *slot = Lookup(unit, false);
        if (!slot) return 0;
        auto &entry = *slot;
        auto reject = [&] {
            entry.unit = 0;
            return 0;
        };
        if (!out_path24 || entry.unique_id != unique_id || entry.epoch != epoch || entry.navcom != navcom
            || entry.house != house || entry.dest_x != dest_x || entry.dest_y != dest_y
            || entry.mzone != mzone || entry.speed != speed || std::int64_t(frame) - entry.last_frame > 240)
            return reject();

        int match = -1;
        int const last = std::min(entry.length - 1, entry.cursor + 32);
        for (int i = entry.cursor + 1; i <= last; ++i) {
            if (entry.cx[i] != cur_x || entry.cy[i] != cur_y) continue;
            if (match != -1) return reject();
            match = i;
        }
        if (match == -1) return reject();
        int const remaining = entry.length - match;
        if (remaining < 1) return reject();
        int const segment = std::min(remaining, 23);
        for (int k = 0; k < segment; ++k) {
            int const i = match + k;
            if (!validate_step(k, entry.cx[i + 1], entry.cy[i + 1], int(entry.steps[i]))) return reject();
        }
        std::copy_n(entry.steps.data() + match, segment, out_path24);
        out_path24[segment] = -1;
        entry.cursor = match;
        entry.last_frame = frame;
        return segment + 1;
    }

private:
    std::vector<LongRouteEntry> slots_;
    int last_frame_ = -1;

    LongRouteEntry *Lookup(std::uintptr_t unit, bool for_store) {
        if (!unit || slots_.empty()) return nullptr;
        auto const index = ((unit >> 4) ^ (unit >> 14)) & (Slots - 1u);
        LongRouteEntry *replacement = nullptr;
        for (unsigned probe = 0; probe < 4; ++probe) {
            auto &slot = slots_[(index + probe) & (Slots - 1u)];
            if (slot.unit == unit) return &slot;
            if (for_store && (!replacement || (replacement->unit
                && (!slot.unit || slot.last_frame < replacement->last_frame)))) replacement = &slot;
        }
        return replacement;
    }
};

class PathBudgetTracker {
public:
    static constexpr unsigned Slots = 8192;

private:
    struct RetrySlot {
        std::uintptr_t unit = 0;
        int last_granted = -1;
    };
    struct HouseState {
        int paths = 0;
        std::int64_t spent_ticks = 0;
        std::int64_t ewma_ticks = 0;
        int stride_no_path = 1;
        int stride_block = 1;
        bool active_this_frame = false;
    };
    struct HouseLimits {
        std::int64_t budget;
        int quota;
    };
    static constexpr unsigned MaxHouses = 32;

    std::array<RetrySlot, Slots> retry_slots_{};
    std::array<HouseState, MaxHouses> houses_{};
    int active_houses_prev_ = 1;
    int active_house_ = -1;
    int paths_ = 0, depth_ = 0, last_frame_ = -1;
    std::int64_t spent_ticks_ = 0, start_tick_ = 0;
    std::int64_t qpc_freq_ = 0, budget_ticks_ = INT64_MAX;
    int min_quota_ = 1;

    HouseLimits LimitsPerHouse() const {
        int const active = std::max(1, active_houses_prev_);
        return {std::max<std::int64_t>(1, budget_ticks_ / active),
                std::max(4, (min_quota_ + active - 1) / active)};
    }

    static std::uint32_t UnitHash(std::uintptr_t unit) {
        std::uint32_t x = static_cast<std::uint32_t>(unit >> 4);
        x ^= x >> 16;
        x *= 0x7FEB352Du;
        x ^= x >> 15;
        x *= 0x846CA68Bu;
        x ^= x >> 16;
        return x;
    }

public:
    void Configure(std::int64_t qpc_freq, int budget_us, int min_quota) {
        *this = PathBudgetTracker{};
        qpc_freq_ = qpc_freq;
        if (qpc_freq_ > 0) budget_ticks_ = (qpc_freq_ * budget_us + 999999) / 1000000;
        min_quota_ = min_quota;
    }

    void SyncFrame(int frame) {
        if (frame == last_frame_) return;
        if (frame < last_frame_) {
            retry_slots_.fill({});
            houses_.fill({});
            active_houses_prev_ = 1;
        } else {
            bool const consecutive = frame == last_frame_ + 1;
            int active = 0;
            for (auto const &h : houses_) {
                if (h.active_this_frame) ++active;
            }
            active_houses_prev_ = (consecutive && active > 0) ? active : 1;
            auto const [h_budget, h_quota] = LimitsPerHouse();
            for (auto &h : houses_) {
                if (!consecutive) {
                    h.ewma_ticks = 0;
                    h.stride_no_path = 1;
                    h.stride_block = 1;
                } else {
                    h.ewma_ticks = h.ewma_ticks == 0 ? h.spent_ticks : (h.ewma_ticks * 3 + h.spent_ticks) / 4;
                    if (h.paths >= h_quota && h.spent_ticks > h_budget) {
                        int const step = static_cast<int>(std::min<std::int64_t>(3, (h.spent_ticks - 1) / h_budget));
                        h.stride_block = std::clamp(h.stride_block + step, 2, 12);
                    } else if (h.stride_block > 1 && h.spent_ticks < h_budget - h_budget / 4) {
                        --h.stride_block;
                    }
                    h.stride_no_path = std::clamp((h.stride_block + 2) / 3, 1, 4);
                }
                h.paths = 0;
                h.spent_ticks = 0;
                h.active_this_frame = false;
            }
        }
        paths_ = 0;
        spent_ticks_ = 0;
        depth_ = 0;
        active_house_ = -1;
        last_frame_ = frame;
    }

    void BeginPath(int frame, std::int64_t now_tick, int house_id = -1) {
        SyncFrame(frame);
        ++paths_;
        int const hid = (static_cast<unsigned>(house_id) < MaxHouses) ? house_id : -1;
        if (hid >= 0) {
            ++houses_[hid].paths;
            houses_[hid].active_this_frame = true;
        }
        if (depth_++ == 0) {
            start_tick_ = now_tick;
            active_house_ = hid;
        }
    }

    void EndPath(std::int64_t now_tick) {
        if (depth_ > 0 && --depth_ == 0 && now_tick > start_tick_) {
            auto const dt = now_tick - start_tick_;
            spent_ticks_ += dt;
            if (active_house_ >= 0) houses_[active_house_].spent_ticks += dt;
        }
    }

    bool ShouldDefer(int frame) const {
        return frame == last_frame_ && paths_ >= min_quota_ && spent_ticks_ >= budget_ticks_;
    }

    bool HouseBudgetFull(int frame, int house_id) const {
        if (frame != last_frame_) return false;
        if (static_cast<unsigned>(house_id) >= MaxHouses) return ShouldDefer(frame);
        auto const [h_budget, h_quota] = LimitsPerHouse();
        auto const &h = houses_[house_id];
        return h.paths >= h_quota && h.spent_ticks >= h_budget;
    }

    bool EvaluateDefer(std::uintptr_t unit, int frame, bool is_new_navcom, int house_id,
                       bool no_path, int &out_delay) {
        SyncFrame(frame);
        int const hid = (static_cast<unsigned>(house_id) < MaxHouses) ? house_id : 0;
        auto &h = houses_[hid];
        h.active_this_frame = true;

        auto const hash = UnitHash(unit);
        unsigned const start = (hash >> 16) & (Slots - 1u);
        RetrySlot *slot = &retry_slots_[start];
        for (unsigned probe = 0; probe < 4; ++probe) {
            auto &candidate = retry_slots_[(start + probe * (hash | 1u)) & (Slots - 1u)];
            if (candidate.last_granted != frame) {
                slot = &candidate;
                break;
            }
            if (candidate.unit == unit) return false;
        }

        int k = no_path ? h.stride_no_path : h.stride_block;
        if (k == 1) {
            auto const [h_budget, h_quota] = LimitsPerHouse();
            if (h.paths >= h_quota && h.spent_ticks / 2 >= h_budget) k = no_path ? 2 : 4;
        }
        if (is_new_navcom && k > 2) k = 2;
        if (k > 1) {
            unsigned const phase = (hash + static_cast<unsigned>(frame)) % static_cast<unsigned>(k);
            if (phase != 0) {
                out_delay = k - static_cast<int>(phase);
                return true;
            }
        }
        *slot = {unit, frame};
        return false;
    }

    bool EvaluateDefer(std::uintptr_t unit, int frame, bool is_new_navcom, bool is_human, int &out_delay) {
        return EvaluateDefer(unit, frame, is_new_navcom, is_human ? 0 : 1, true, out_delay);
    }

    static int StaggerDelay(std::uintptr_t unit_key, int frame) {
        return 1 + static_cast<int>(((unit_key >> 4) ^ static_cast<std::uintptr_t>(frame)) & 7u);
    }
};

inline int WalkArrivalDistance(int base_dist, int speed, bool under_emp) {
    return under_emp ? base_dist : std::min(std::max(base_dist, speed), 127);
}

inline int ClampWalkStep(int speed, int dist) {
    return (speed > dist && dist > 0) ? dist : speed;
}

inline bool SolveProjectilePitchRad(bool high_arc, int speed, int distance, int height,
                                    double gravity, double &angle_rad) {
    if (gravity <= 0.0 || speed <= 0) return false;
    if (distance <= 0) {
        angle_rad = (height >= 0) ? 1.5707963267948966 : -1.5707963267948966;
        return true;
    }
    double const v = double(speed), d = double(distance), h = double(height);
    double const vsq = v * v;
    double const disc = vsq * vsq - gravity * (gravity * d * d + 2.0 * h * vsq);
    if (disc < 0.0) return false;
    double const root = std::sqrt(disc);
    angle_rad = std::atan2(high_arc ? (vsq + root) : (vsq - root), gravity * d);
    return true;
}

inline short RadianToRetailDir(double rad) {
    return static_cast<short>(static_cast<int>((rad - 1.5707963267948966) * -10430.060040584269));
}

inline bool SolveArcingVelocity(int dx, int dy, int dz, int speed, double gravity, bool high_arc,
                               double &vx, double &vy, double &vz) {
    double const d = std::hypot(double(dx), double(dy));
    if (gravity <= 1e-6) {
        double const length = std::hypot(d, double(dz));
        double const v = double(std::max(1, speed));
        if (length == 0.0) {
            vx = 0.0;
            vy = 0.0;
            vz = v;
        } else {
            double const scale = v / length;
            vx = dx * scale;
            vy = dy * scale;
            vz = dz * scale;
        }
        return true;
    }
    if (d < 1e-3) {
        vx = 0.0;
        vy = 0.0;
        vz = std::max(double(std::max(1, speed)), std::sqrt(std::max(0.0, 2.0 * gravity * std::max(0, dz))) + gravity);
        return true;
    }

    double vsq = double(std::max(1, speed));
    vsq *= vsq;
    double const min_vsq = gravity * (double(dz) + std::hypot(d, double(dz))) * 1.08;
    if (vsq < min_vsq) vsq = min_vsq;
    double const disc = std::max(0.0, vsq * vsq - 2.0 * vsq * double(dz) * gravity - gravity * gravity * d * d);
    double const base = vsq - gravity * double(dz);
    double const t2 = 2.0 * (high_arc ? (base + std::sqrt(disc)) : (base - std::sqrt(disc))) / (gravity * gravity);
    double t_real = std::sqrt(std::max(1.0, t2));
    if (dz > 0) {
        // Uphill shots should reach the target on the descending part of the arc.
        double const n_desc = 0.5 * (1.0 + std::sqrt(1.0 + 8.0 * double(dz) / gravity));
        double const margin = std::min(3.0, std::max(1.5, 0.25 * n_desc));
        if (t_real < n_desc + margin) t_real = n_desc + margin;
    }

    int const n = std::max(1, static_cast<int>(std::llround(t_real)));
    vx = std::floor(double(dx) / n + 0.5);
    vy = std::floor(double(dy) / n + 0.5);
    if (vx == 0.0 && vy == 0.0) {
        vx = double(dx) / n;
        vy = double(dy) / n;
    }
    // Ballistic_Move applies gravity before each vertical step.
    vz = double(dz) / n + 0.5 * gravity * (n + 1);
    return true;
}

struct RetailEventBytes {
    unsigned char data[111];
    unsigned long timing;
};

class EventOverflowQueue {
    std::deque<RetailEventBytes> events_;
    int last_frame_ = -1;

public:
    bool Push(const RetailEventBytes &event) {
        try {
            events_.push_back(event);
        } catch (...) {
            return false;
        }
        return true;
    }

    bool Push(const void *data, unsigned long timing) {
        if (!data) return false;
        RetailEventBytes event;
        std::memcpy(event.data, data, sizeof(event.data));
        event.timing = timing;
        return Push(event);
    }

    void Clear() { events_.clear(); }
    bool Empty() const { return events_.empty(); }
    std::size_t Size() const { return events_.size(); }

    void SyncFrame(int frame) {
        if (frame < last_frame_) Clear();
        last_frame_ = frame;
    }

    int DrainInto(int &count, int &tail, int capacity, unsigned char *array_base,
                  unsigned long *timings_base, bool clear_executed) {
        if (!array_base || !timings_base || count < 0 || count >= capacity || tail < 0 || tail >= capacity) {
            return 0;
        }
        int const initial_count = count;
        while (count < capacity && !Empty()) {
            auto const &event = events_.front();
            auto *slot = array_base + static_cast<std::size_t>(tail) * sizeof(event.data);
            std::memcpy(slot, event.data, sizeof(event.data));
            if (clear_executed) slot[1] = 0;
            timings_base[tail] = event.timing;
            if (++tail == capacity) tail = 0;
            ++count;
            events_.pop_front();
        }
        return count - initial_count;
    }
};

struct SelectableEntry {
    std::uintptr_t object;
    int x, y;
};

class ExtraSelectableList {
    std::vector<SelectableEntry> entries_;
    int last_base_ = 0;

public:
    static constexpr std::size_t MaxExtra = 32268;

    void Clear() {
        entries_.clear();
        last_base_ = 0;
    }

    void SyncBaseCount(int base_count) {
        if (base_count == 0 || base_count < last_base_) Clear();
        last_base_ = base_count;
    }

    bool Add(std::uintptr_t object, int x, int y) {
        if (!object || entries_.size() >= MaxExtra) return false;
        try {
            entries_.push_back({object, x, y});
        } catch (...) {
            return false;
        }
        return true;
    }

    void Detach(std::uintptr_t target) {
        std::erase_if(entries_, [target](const SelectableEntry &e) { return e.object == target; });
    }

    std::size_t Count() const { return entries_.size(); }
    std::uintptr_t ObjectAt(std::size_t idx) const {
        return idx < entries_.size() ? entries_[idx].object : 0;
    }
    const std::vector<SelectableEntry> &Entries() const { return entries_; }
};

inline int GroundGrain(int count, int workers) {
    int denom = (workers > 1 ? workers : 1) * 4;
    int aligned = ((count / denom) + 63) & ~63;
    return std::clamp(aligned, 64, 256);
}

struct GroundFrameEntry {
    int index;
    std::uintptr_t object;
    int x, y;
    std::uint8_t owner, rtti, flags;
    std::int8_t z_bucket = 0;
};

class GroundFrameCache {
    int cached_frame_ = -1, cached_count_ = -1;
    std::uintptr_t cached_vec_ = 0, cached_first_ = 0, cached_mid_ = 0, cached_last_ = 0;
    bool valid_ = false;
    std::array<std::vector<GroundFrameEntry>, 32> by_house_;
    std::vector<GroundFrameEntry> scratch_;
    struct TileGrid {
        std::array<std::array<std::uint64_t, 16>, 32> tile_mask_{};
        std::array<std::uint32_t, 1025> tile_offsets_{};
        std::vector<GroundFrameEntry> by_tile_;
        std::uint32_t active_owners = 0;
        std::uint32_t building_owners = 0;
        int min_z_bucket = 127;
    };
    std::unique_ptr<TileGrid> grid_;
    mutable std::array<std::vector<std::int16_t>, 12> zone_cache_;
    mutable std::uint16_t zone_ready_mask_ = 0;

    static int TileId(const GroundFrameEntry &entry) {
        int const tx = std::clamp(entry.x >> 11, 0, 31);
        int const ty = std::clamp(entry.y >> 11, 0, 31);
        return (ty << 5) | tx;
    }

    struct TileWindow {
        int ty0, ty1;
        std::uint64_t row_mask;
    };

    static TileWindow CellBoxWindow(int cx, int cy, std::int64_t pad_radius) {
        auto tile = [](std::int64_t cell) { return std::clamp(static_cast<int>(cell >> 3), 0, 31); };
        int const tx0 = tile(cx - pad_radius), tx1 = tile(cx + pad_radius);
        int const ty0 = tile(cy - pad_radius), ty1 = tile(cy + pad_radius);
        return {ty0, ty1, ((UINT64_C(1) << (tx1 - tx0 + 1)) - 1) << tx0};
    }

public:
    bool ValidForFrame(int frame) const noexcept { return valid_ && cached_frame_ == frame; }
    std::uint32_t BuildingOwners() const noexcept { return valid_ && grid_ ? grid_->building_owners : 0u; }
    int MinZLowerBound() const noexcept { return valid_ && grid_ ? (grid_->min_z_bucket << 6) : INT32_MIN; }

    bool Matches(int frame, int count, std::uintptr_t vec, std::uintptr_t first,
                 std::uintptr_t mid, std::uintptr_t last) const {
        return ValidForFrame(frame) && cached_count_ == count && cached_vec_ == vec
            && cached_first_ == first && cached_mid_ == mid && cached_last_ == last;
    }

    void Invalidate() {
        valid_ = false;
        zone_ready_mask_ = 0;
    }

    const GroundFrameEntry *EntryAt(int index) const {
        if (!valid_ || index < 0 || index >= cached_count_) return nullptr;
        auto const &entry = scratch_[static_cast<std::size_t>(index)];
        return entry.index == index ? &entry : nullptr;
    }

    template<class Read, class Parallel>
    bool Build(int frame, int count, std::uintptr_t vec, std::uintptr_t first, std::uintptr_t mid,
               std::uintptr_t last, Read read, Parallel parallel) {
        Invalidate();
        if (count < 0) return false;
        try {
            scratch_.resize(static_cast<std::size_t>(count));
            std::atomic<bool> abort{false};
            if (count > 0) {
                parallel(count, [&](int begin, int end) {
                    if (abort.load(std::memory_order_relaxed)) return;
                    for (int i = begin; i < end; ++i) {
                        std::optional<GroundFrameEntry> const entry = read(i);
                        if (!entry || entry->index < 0) {
                            scratch_[i].index = -1;
                        } else if (entry->owner >= 32) {
                            abort.store(true, std::memory_order_relaxed);
                            return;
                        } else {
                            scratch_[i] = *entry;
                        }
                    }
                });
            }
            if (abort.load(std::memory_order_relaxed)) return false;

            // Scattering after the workers finish keeps each house in Technos order.
            for (auto &house : by_house_) house.clear();
            if (!grid_) grid_ = std::make_unique<TileGrid>();
            auto &grid = *grid_;
            auto &offsets = grid.tile_offsets_;
            grid.tile_mask_.fill({});
            grid.active_owners = 0;
            grid.building_owners = 0;
            grid.min_z_bucket = 127;
            offsets.fill(0);
            for (auto const &entry : scratch_) {
                if (entry.index < 0) continue;
                by_house_[entry.owner].push_back(entry);
                int const tile = TileId(entry);
                auto const owner_bit = 1u << entry.owner;
                grid.active_owners |= owner_bit;
                if (entry.rtti == 6) grid.building_owners |= owner_bit;
                grid.min_z_bucket = std::min<int>(grid.min_z_bucket, entry.z_bucket);
                grid.tile_mask_[entry.owner][tile >> 6] |= UINT64_C(1) << (tile & 63);
                ++offsets[tile];
            }
            if (!grid.active_owners) grid.min_z_bucket = 0;
            for (std::size_t i = 1; i < offsets.size(); ++i) offsets[i] += offsets[i - 1];
            grid.by_tile_.resize(offsets.back());
            // Filling from each tile's end preserves Technos order and leaves its start offset.
            for (auto it = scratch_.rbegin(); it != scratch_.rend(); ++it) {
                if (it->index >= 0) grid.by_tile_[--offsets[TileId(*it)]] = *it;
            }
        } catch (...) {
            return false;
        }
        cached_frame_ = frame;
        cached_count_ = count;
        cached_vec_ = vec;
        cached_first_ = first;
        cached_mid_ = mid;
        cached_last_ = last;
        valid_ = true;
        return true;
    }

    bool HasAnyInCellBox(std::uint32_t owner_mask, int cx, int cy, int pad_radius) const {
        if (!valid_ || !owner_mask || pad_radius < 0) return false;
        auto const &grid = *grid_;
        auto const [ty0, ty1, row_mask] = CellBoxWindow(cx, cy, pad_radius);
        for (owner_mask &= grid.active_owners; owner_mask; owner_mask &= owner_mask - 1) {
            auto const &tiles = grid.tile_mask_[std::countr_zero(owner_mask)];
            for (int ty = ty0; ty <= ty1; ++ty) {
                if (tiles[ty >> 1] & (row_mask << ((ty & 1) * 32))) return true;
            }
        }
        return false;
    }

    template<class Visit>
    bool VisitCellBox(std::uint32_t owner_mask, int cx, int cy, int pad_radius, Visit visit) const {
        if (!valid_) return false;
        auto const &grid = *grid_;
        owner_mask &= grid.active_owners;
        if (!owner_mask || pad_radius < 0) return true;
        auto const [ty0, ty1, row_mask] = CellBoxWindow(cx, cy, pad_radius);
        std::array<std::uint64_t, 16> combined{};
        for (auto houses = owner_mask; houses; houses &= houses - 1) {
            auto const &tiles = grid.tile_mask_[std::countr_zero(houses)];
            for (std::size_t i = 0; i < combined.size(); ++i) combined[i] |= tiles[i];
        }
        auto const &offsets = grid.tile_offsets_;
        for (int ty = ty0; ty <= ty1; ++ty) {
            auto bits = combined[ty >> 1] & (row_mask << ((ty & 1) * 32));
            for (; bits; bits &= bits - 1) {
                int const tid = ((ty >> 1) << 6) + std::countr_zero(bits);
                for (auto i = offsets[tid]; i < offsets[tid + 1]; ++i) {
                    auto const &e = grid.by_tile_[i];
                    if (((owner_mask >> e.owner) & 1u) && !visit(e)) return false;
                }
            }
        }
        return true;
    }

    template<class Query>
    int CachedZone(int mzone, int index, int x, int y, Query query) const {
        if (!valid_ || static_cast<unsigned>(mzone) >= 12u
            || static_cast<unsigned>(index) >= static_cast<unsigned>(cached_count_)) return query(x, y);
        if ((zone_ready_mask_ & (1u << mzone)) == 0) {
            try {
                zone_cache_[mzone].assign(static_cast<std::size_t>(cached_count_), std::int16_t(-2));
            } catch (...) {
                return query(x, y);
            }
            zone_ready_mask_ |= static_cast<std::uint16_t>(1u << mzone);
        }
        std::int16_t &slot = zone_cache_[mzone][static_cast<std::size_t>(index)];
        if (slot == -2) slot = static_cast<std::int16_t>(query(x, y));
        return slot;
    }

    template<class Visit>
    bool VisitHousesUnordered(std::uint32_t owner_mask, Visit visit) const {
        if (!valid_) return false;
        if (grid_) owner_mask &= grid_->active_owners;
        for (; owner_mask; owner_mask &= owner_mask - 1) {
            int const h = std::countr_zero(owner_mask);
            for (auto const &e : by_house_[h]) {
                if (!visit(e)) return false;
            }
        }
        return true;
    }

    template<class Visit>
    int VisitHousesOrdered(std::uint32_t owner_mask, Visit visit) const {
        if (!valid_) return -1;
        struct Cursor { const GroundFrameEntry *current, *end; };
        Cursor cursors[32];
        int active = 0;
        for (; owner_mask; owner_mask &= owner_mask - 1) {
            auto const &house = by_house_[std::countr_zero(owner_mask)];
            if (!house.empty()) cursors[active++] = {house.data(), house.data() + house.size()};
        }
        while (active > 0) {
            int lowest = 0;
            for (int i = 1; i < active; ++i) {
                if (cursors[i].current->index < cursors[lowest].current->index) lowest = i;
            }
            auto &cursor = cursors[lowest];
            auto const &entry = *cursor.current;
            if (!visit(entry)) return entry.index + 1;
            if (++cursor.current == cursor.end) cursor = cursors[--active];
        }
        return cached_count_;
    }
};

class TargetLockTable {
public:
    static constexpr std::size_t NumSlots = 8192;

private:
    struct Slot {
        std::uintptr_t target = 0;
        std::uint8_t house = 0;
        std::uint16_t count = 0;
        std::uint32_t stamp = 0;
    };
    struct Storage {
        std::array<Slot, NumSlots> slots_{};
        std::uint32_t stamp_ = 1;

        Slot *Lookup(int house, std::uintptr_t target, bool create) noexcept {
            auto const hash = (target >> 4) ^ (target >> 14) ^ (std::uint32_t(house) * 2654435761u);
            for (unsigned probe = 0; probe < 32; ++probe) {
                auto &slot = slots_[(hash + probe) & (NumSlots - 1u)];
                if (slot.stamp != stamp_) {
                    if (!create) return nullptr;
                    slot = {target, static_cast<std::uint8_t>(house), 0, stamp_};
                    return &slot;
                }
                if (slot.target == target && slot.house == house) return &slot;
            }
            return nullptr;
        }
    };
    std::unique_ptr<Storage> storage_;

public:
    void BeginFrame() noexcept {
        if (storage_ && ++storage_->stamp_ == 0) {
            storage_->slots_.fill({});
            storage_->stamp_ = 1;
        }
    }

    void Inc(int house, std::uintptr_t target) noexcept {
        if (static_cast<unsigned>(house) >= 32u || !target) return;
        if (!storage_) {
            storage_.reset(new (std::nothrow) Storage);
            if (!storage_) return;
        }
        auto *slot = storage_->Lookup(house, target, true);
        if (slot && slot->count < UINT16_MAX) ++slot->count;
    }

    void Dec(int house, std::uintptr_t target) noexcept {
        if (!storage_) return;
        auto *slot = storage_->Lookup(house, target, false);
        if (slot && slot->count) --slot->count;
    }

    int Count(int house, std::uintptr_t target) const noexcept {
        auto const *slot = storage_ ? storage_->Lookup(house, target, false) : nullptr;
        return slot ? slot->count : 0;
    }
};

template<class ZoneAt>
inline bool HasZoneFiringCell(int tx, int ty, int target_zone, int r_cells, ZoneAt &&zone_at) noexcept {
    if (r_cells <= 0) return false;
    auto match = [&](int ox, int oy) { return zone_at(tx + ox, ty + oy) == target_zone; };
    auto cardinals = [&](int radius) {
        return match(radius, 0) || match(-radius, 0) || match(0, radius) || match(0, -radius);
    };
    int const r = r_cells, d = std::max(1, (r * 181) >> 8);
    return cardinals(r) || match(d, d) || match(d, -d) || match(-d, d) || match(-d, -d)
        || (r >= 4 && cardinals(r >> 1)) || (r >= 6 && cardinals(std::max(1, r >> 2)));
}

class CrossZoneReachCache {
    struct Entry {
        std::uint64_t key = 0;
        int frame = -1;
        std::uint8_t value = 0;
    };
    std::unique_ptr<Entry[]> entries_;
    int last_frame_ = -1;

public:
    static constexpr unsigned Slots = 2048u;

    // A rollback or a rebuilt snapshot can put a different target at the same index.
    void BeginSnapshot(int frame) noexcept {
        if (entries_ && frame <= last_frame_) std::fill_n(entries_.get(), Slots, Entry{});
        last_frame_ = frame;
    }

    template<class Compute>
    bool Query(int frame, int target_index, int mzone, int zone, int r_cells, Compute &&compute) noexcept {
        if (frame != last_frame_) BeginSnapshot(frame);
        if (frame < 0 || static_cast<unsigned>(target_index) >= (1u << 20) || static_cast<unsigned>(mzone) >= 32u
            || static_cast<unsigned>(zone) >= (1u << 24) || static_cast<unsigned>(r_cells) >= 32u) return compute();
        if (!entries_) {
            entries_.reset(new (std::nothrow) Entry[Slots]);
            if (!entries_) return compute();
        }
        std::uint64_t const key = std::uint64_t(target_index) | (std::uint64_t(mzone) << 20)
            | (std::uint64_t(zone) << 25) | (std::uint64_t(r_cells) << 49);
        auto const hash = static_cast<std::uint32_t>(key ^ (key >> 32)) * 2654435761u;
        auto &entry = entries_[hash >> (32 - std::countr_zero(Slots))];
        if (entry.frame == frame && entry.key == key) return entry.value != 0;
        bool const result = compute();
        entry = {key, frame, static_cast<std::uint8_t>(result)};
        return result;
    }
};
static_assert(sizeof(CrossZoneReachCache) <= 24);

inline bool HuntTargetInRange(int dist_leptons, int weapon_range_leptons) noexcept {
    return weapon_range_leptons > 0 && dist_leptons <= std::int64_t(weapon_range_leptons) + 128;
}

#ifdef _MSC_VER
__forceinline
#else
inline
#endif
int AdjustThreatScoreForCrowding(int retail_val, int dist_leptons, int weapon_range_leptons,
                                 int lock_count, bool spiral) noexcept {
    if (retail_val <= 0) return retail_val;
    auto const base = static_cast<std::uint32_t>(std::clamp(retail_val, 1000, 250000));
    // Even a heavily crowded shot in reach outranks pursuit.
    if (HuntTargetInRange(dist_leptons, weapon_range_leptons)) {
        std::uint32_t bonus = base * 4u;
        if (dist_leptons >= 256) {
            auto const cells = static_cast<std::uint32_t>(std::min<int>(dist_leptons >> 8, 500000));
            bonus = (bonus * 32u) / (32u + cells);
        }
        if (lock_count > 6) {
            auto const extra = std::uint32_t(lock_count) - 6u;
            bonus = extra >= 3000000u ? 1u : (bonus * 6u) / (6u + extra * 2u);
        }
        return static_cast<int>(1000000u + std::max(1u, bonus));
    }
    std::uint32_t score = base;
    auto const diff = std::int64_t(dist_leptons) - weapon_range_leptons;
    if (diff >= 256) {
        auto const excess = static_cast<std::uint32_t>(std::min<std::int64_t>(diff >> 8, 500000));
        score = (score * 8u) / (8u + excess * 4u);
    }
    std::uint32_t const cap = spiral ? 6u : 4u;
    if (lock_count > static_cast<int>(cap)) {
        auto const extra = std::uint32_t(lock_count) - cap;
        score = extra >= 750000u ? 0u : (score * cap) / (cap + extra * 2u);
    }
    return static_cast<int>(std::max(1u, score));
}

#ifdef _MSC_VER
__forceinline
#else
inline
#endif
int AdjustThreatScoreUpperBound(int dist_leptons, int weapon_range_leptons, int lock_count,
                                bool spiral) noexcept {
    return AdjustThreatScoreForCrowding(250000, dist_leptons, weapon_range_leptons, lock_count, spiral);
}

class GroundTileCache {
public:
    static constexpr std::size_t TopK = 32;

    struct Key {
        int house;
        std::uintptr_t tclass;
        int method, mask, zone, range;
        int tx, ty;
        bool enemy_only, spiral;
        bool operator==(const Key &) const = default;
    };

    struct Slot {
        Key key;
        int frame = -1000;
        std::uint8_t count = 0;
        std::array<std::uintptr_t, TopK> targets{};
    };

    struct TopCollector {
        std::uint8_t count = 0;
        std::array<std::uintptr_t, TopK> targets{};
        std::array<int, TopK> scores{};
        std::array<int, TopK> indices{};

        template<std::size_t Goal>
        int CutoffFixed() const noexcept {
            static_assert(Goal >= 1 && Goal <= TopK);
            return count < Goal ? 0 : scores[Goal - 1];
        }

        int CutoffAt(std::size_t goal) const noexcept {
            return count < goal || !goal ? 0 : scores[std::min(goal, TopK) - 1];
        }
        int Cutoff() const noexcept { return CutoffAt(TopK); }

        void Add(std::uintptr_t target, int score, int index = -1) {
            if (!target || (count == targets.size() && score <= scores.back())) return;
            std::size_t pos = 0;
            while (pos < count && targets[pos] != target) ++pos;
            if (pos < count) {
                if (score <= scores[pos]) return;
            } else if (pos == targets.size()) {
                --pos;
            } else {
                ++count;
            }
            while (pos > 0 && score > scores[pos - 1]) {
                targets[pos] = targets[pos - 1];
                scores[pos] = scores[pos - 1];
                indices[pos] = indices[pos - 1];
                --pos;
            }
            targets[pos] = target;
            scores[pos] = score;
            indices[pos] = index;
        }
    };

    const Slot *Find(const Key &key, int frame, int max_age = 2) const {
        if (!storage_) return nullptr;
        auto const &slot = storage_->slots_[Index(key)];
        return slot.count > 0 && frame >= slot.frame && std::int64_t(frame) - slot.frame <= max_age
            && slot.key == key ? &slot : nullptr;
    }

    const std::array<int, TopK> &TargetIndices(const Key &key) const {
        static constexpr std::array<int, TopK> empty{};
        return storage_ ? storage_->indices_[Index(key)] : empty;
    }

    void Store(const Key &key, int frame, const TopCollector &top) {
        if (!top.count) return;
        if (!storage_) {
            storage_.reset(new (std::nothrow) Storage);
            if (!storage_) return;
        }
        auto const index = Index(key);
        storage_->slots_[index] = {key, frame, top.count, top.targets};
        storage_->indices_[index] = top.indices;
    }

    void Clear() {
        if (!storage_) return;
        storage_->slots_.fill({});
        storage_->indices_.fill({});
    }

private:
    struct Storage {
        std::array<Slot, 2048> slots_{};
        std::array<std::array<int, TopK>, 2048> indices_{};
    };
    std::unique_ptr<Storage> storage_;

    static unsigned Index(const Key &key) {
        auto hash = static_cast<std::uint32_t>(key.tclass);
        auto mix = [&](int value) { hash = (hash ^ static_cast<std::uint32_t>(value)) * 16777619u; };
        mix(key.house);
        mix(key.method);
        mix(key.mask);
        mix(key.zone);
        mix(key.range);
        mix(key.tx);
        mix(key.ty);
        mix(static_cast<int>(key.enemy_only) | (static_cast<int>(key.spiral) << 1));
        return (hash ^ (hash >> 16)) & 2047u;
    }
};

struct HuntCandidate {
    int index, dist_lep, locks, max_possible;
};

inline constexpr auto higher_hunt_bound = [](const HuntCandidate &a, const HuntCandidate &b) {
    if (a.max_possible != b.max_possible) return a.max_possible > b.max_possible;
    if (a.dist_lep != b.dist_lep) return a.dist_lep < b.dist_lep;
    return a.index < b.index;
};

template<class Visit>
bool VisitTileCacheSmart(std::span<HuntCandidate> cands, const int &best_score, const int &best_locks, Visit visit) {
    if (cands.empty()) return true;
    int const previous_score = best_score;
    std::sort(cands.begin(), cands.end(), higher_hunt_bound);
    bool const in_range = cands.front().max_possible > 1000000;
    std::size_t const limit = in_range ? 8u : 4u;
    for (std::size_t i = 0; i < cands.size(); ++i) {
        if (in_range && cands[i].max_possible <= best_score) break;
        if (!visit(cands[i])) return false;
        if (i + 1 >= limit && best_score > previous_score && best_locks <= 6) break;
    }
    return true;
}

template<bool Spiral, std::size_t Limit = Spiral ? 32u : 64u, std::size_t MinTile = Spiral ? 8u : 16u, class Visit>
bool VisitHuntShortlistSpecialized(std::vector<HuntCandidate> &cands, const int &best_score, const int &best_locks,
                                   const GroundTileCache::TopCollector *top, Visit visit) {
    auto cutoff = [&] { return top ? std::min(best_score, top->CutoffFixed<MinTile>()) : best_score; };
    auto const split = cands.begin() + std::min(Limit, cands.size());
    if constexpr (Limit != 0) {
        if (split != cands.end()) std::nth_element(cands.begin(), split, cands.end(), higher_hunt_bound);
        std::sort(cands.begin(), split, higher_hunt_bound);
        for (auto it = cands.begin(); it != split; ++it) {
            if (it->max_possible <= cutoff()) return true;
            if (!visit(*it)) return false;
            if constexpr (Spiral) {
                if (it - cands.begin() + 1 >= 12 && best_score > 1000000 && best_locks <= 6
                    && (!top || top->count >= MinTile)) return true;
            }
        }
        if (split == cands.end()) return true;
        if constexpr (Spiral) {
            if (best_score > 1000000) return true;
        }
        if (!top || top->count >= MinTile) {
            int const tail_bound = cands[Limit - 1].max_possible;
            if (best_score >= tail_bound || (tail_bound <= 250000 && best_score > 0)) return true;
        }
    }
    for (auto it = split; it != cands.end(); ++it) {
        if (it->max_possible > cutoff() && !visit(*it)) return false;
    }
    return true;
}

template<class Visit>
bool VisitHuntShortlist(std::vector<HuntCandidate> &cands, const int &best_score, const int &best_locks,
                        const GroundTileCache::TopCollector *top, Visit visit,
                        std::size_t limit = 64, bool cap_in_range_tail = false,
                        std::size_t min_tile = GroundTileCache::TopK) {
    auto cutoff = [&] { return top ? std::min(best_score, top->CutoffAt(min_tile)) : best_score; };
    auto const split = cands.begin() + std::min(limit, cands.size());
    if (limit && split != cands.end()) std::nth_element(cands.begin(), split, cands.end(), higher_hunt_bound);
    std::sort(cands.begin(), split, higher_hunt_bound);
    for (auto it = cands.begin(); it != split; ++it) {
        if (it->max_possible <= cutoff()) return true;
        if (!visit(*it)) return false;
        if (cap_in_range_tail && it - cands.begin() + 1 >= 12 && best_score > 1000000
            && best_locks <= 6 && (!top || top->count >= min_tile)) return true;
    }
    if (split == cands.end()) return true;
    if (limit && cap_in_range_tail && best_score > 1000000) return true;
    if (limit && (!top || top->count >= min_tile)) {
        int const tail_bound = cands[limit - 1].max_possible;
        if (best_score >= tail_bound || (tail_bound <= 250000 && best_score > 0)) return true;
    }
    for (auto it = split; it != cands.end(); ++it) {
        if (it->max_possible > cutoff() && !visit(*it)) return false;
    }
    return true;
}

// With no lock count, the spiral waits for the full shortlist before capping in-range visits.
template<class Visit>
bool VisitHuntShortlist(std::vector<HuntCandidate> &cands, const int &best_score,
                        const GroundTileCache::TopCollector *top, Visit visit,
                        std::size_t limit = 64, bool cap_in_range_tail = false,
                        std::size_t min_tile = GroundTileCache::TopK) {
    return VisitHuntShortlist(cands, best_score, INT32_MAX, top, std::move(visit), limit, cap_in_range_tail, min_tile);
}

struct GroundCandidate {
    int owner;
    int x, y;
    bool ground, limbo, zero_strength;
    bool skip = false;

    bool Eligible(bool early_health) const {
        return ground && !skip && (!early_health || (!limbo && !zero_strength));
    }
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
                    if (c.Eligible(early_health)) {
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
            if (c.Eligible(early_health) && (owners & (1u << c.owner))) {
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
            if (!candidate.Eligible(early_health)) continue;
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
    bool operator==(const BoxRect &) const = default;
    bool Valid() const { return width > 0 && height > 0; }

    bool Covers(const BoxRect &r) const noexcept {
        return x <= r.x && y <= r.y
            && std::int64_t(x) + width >= std::int64_t(r.x) + r.width
            && std::int64_t(y) + height >= std::int64_t(r.y) + r.height;
    }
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

struct VoxelPoseView {
    const unsigned char *decoded = nullptr;
    int src_width = 0;
    const std::uint16_t *row_x0 = nullptr, *row_x1 = nullptr;
    int end_high = 0;
    BoxRect clip{}, draw{}, source{}, drawn_box{};

    std::pair<int, int> RowSpan(int sy) const noexcept {
        return {std::max<int>(source.x, row_x0[sy]),
                std::min(source.x + source.width, row_x1[sy] + end_high)};
    }
};

struct VoxelSurfacePendingLayers {
    static constexpr int MaxLayers = 8;
    unsigned char *buf = nullptr;
    int w = 0, h = 0;
    bool active = false, deferred_zero = false;
    bool backing_is_zero = false;
    int count = 0;
    std::array<VoxelPoseView, MaxLayers> layers{};

    void Reset() noexcept {
        active = deferred_zero = backing_is_zero = false;
        count = 0;
    }

    void BeginDeferredClear(unsigned char *p, int sw, int sh) noexcept {
        buf = p;
        w = sw;
        h = sh;
        active = deferred_zero = true;
        backing_is_zero = false;
        count = 0;
    }

    void BeginZeroBacking(unsigned char *p, int sw, int sh) noexcept {
        buf = p;
        w = sw;
        h = sh;
        active = backing_is_zero = true;
        deferred_zero = false;
        count = 0;
    }

    bool Matches(const unsigned char *p, int sw, int sh) const noexcept {
        return active && p && p == buf && w == sw && h == sh;
    }

    bool CoveredBy(const BoxRect &r) const noexcept {
        for (int i = 0; i < count; ++i) {
            if (!r.Covers(layers[i].drawn_box)) return false;
        }
        return true;
    }

    bool TryDiscardCovered(const unsigned char *p, int sw, int sh, const BoxRect &r) noexcept {
        if (!Matches(p, sw, sh) || !CoveredBy(r)) return false;
        count = 0;
        return true;
    }

    bool Contains(const unsigned char *p) const noexcept {
        auto const base = reinterpret_cast<std::uintptr_t>(buf);
        auto const a = reinterpret_cast<std::uintptr_t>(p);
        return active && buf && a >= base && a - base < std::size_t(w) * h;
    }

    bool AddLayer(const VoxelPoseView &v) noexcept {
        if (!active || count >= MaxLayers) return false;
        if (v.decoded && v.drawn_box.Valid()) layers[count++] = v;
        return true;
    }
};

struct VoxelSurfaceDirtyTracker {
    const unsigned char *buf = nullptr;
    int w = 0, h = 0;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool valid = false;

    void Invalidate(const unsigned char *p = nullptr) noexcept {
        if (!p || p == buf) valid = false;
    }

    bool Matches(const unsigned char *p, int sw, int sh) const noexcept {
        return valid && p && p == buf && sw == w && sh == h;
    }

    bool Contains(const unsigned char *p) const noexcept {
        auto const base = reinterpret_cast<std::uintptr_t>(buf);
        auto const addr = reinterpret_cast<std::uintptr_t>(p);
        return valid && buf && addr >= base && addr - base < std::size_t(w) * h;
    }

    BoxRect DirtyBox() const noexcept {
        return valid && x0 < x1 && y0 < y1 ? BoxRect{x0, y0, x1 - x0, y1 - y0} : BoxRect{};
    }

    void BeginZeroClear(const unsigned char *p, int sw, int sh) noexcept {
        buf = p;
        w = x0 = sw;
        h = y0 = sh;
        x1 = y1 = 0;
        valid = true;
    }

    void Expand(const unsigned char *p, int sw, int sh, const BoxRect &r) noexcept {
        if (!Matches(p, sw, sh) || !r.Valid()) return;
        auto const clipped = IntersectRect({0, 0, w, h}, r);
        if (!clipped.Valid()) return;
        x0 = std::min(x0, clipped.x);
        y0 = std::min(y0, clipped.y);
        x1 = std::max(x1, clipped.x + clipped.width);
        y1 = std::max(y1, clipped.y + clipped.height);
    }
};

// Fill coordinates are relative to the original clip origin, even when it lies outside the surface.
inline bool BSurfaceFillClip(int surf_w, int surf_h, const BoxRect &cliprect, const BoxRect &fillrect,
                             BoxRect &out_rect) {
    if (!fillrect.Valid() || surf_w <= 0 || surf_h <= 0) return false;
    BoxRect const clip = IntersectRect({0, 0, surf_w, surf_h}, cliprect);
    BoxRect const translated{cliprect.x + fillrect.x, cliprect.y + fillrect.y, fillrect.width, fillrect.height};
    out_rect = IntersectRect(clip, translated);
    return out_rect.Valid();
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

struct RetailDirtyArea {
    BoxRect area;
    unsigned char refresh;
    unsigned char pad[3];
};
static_assert(sizeof(RetailDirtyArea) == 20);

inline bool TryRegisterDirtyArea(RetailDirtyArea *vec, int &count, int cap, BoxRect area, bool refresh) {
    if (!area.Valid() || !vec || count < 0) return false;
    int const ax1 = area.x + area.width, ay1 = area.y + area.height;
    int best = INT32_MAX, best_index = -1;
    for (int i = 0; i < count; ++i) {
        auto const &r = vec[i].area;
        if (!r.Valid() || r.x >= ax1 || area.x >= r.x + r.width
            || r.y >= ay1 || area.y >= r.y + r.height) continue;
        auto const inter = IntersectRect(r, area);
        if (inter.x == area.x && inter.y == area.y && inter.width == area.width && inter.height == area.height) {
            if (!refresh || vec[i].refresh != 0) return true;
        } else if (inter.x == r.x && inter.y == r.y && inter.width == r.width && inter.height == r.height) {
            if (refresh || vec[i].refresh == 0) {
                std::memmove(vec + i, vec + i + 1, (count - i - 1) * sizeof(*vec));
                --count;
                --i;
            }
        } else {
            auto const whole = WestwoodRectUnion(r, area);
            int const size = whole.width * whole.height;
            if (size < r.width * r.height + area.width * area.height && size < best) {
                best = size;
                best_index = i;
            }
        }
    }
    if (best_index >= 0) {
        auto &entry = vec[best_index];
        entry.area = WestwoodRectUnion(area, entry.area);
        entry.refresh = static_cast<unsigned char>(refresh || entry.refresh != 0);
        return true;
    }
    if (count >= cap) return false;
    vec[count++] = {area, static_cast<unsigned char>(refresh), {}};
    return true;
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

template<class Parallel, class CopyBlock>
bool ParallelBlitRowsWith(unsigned char *dst, int dpitch, const unsigned char *src, int spitch,
                          int width, int height, int bpp, Parallel parallel, CopyBlock copy_block) {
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
        copy_block(dst + std::size_t(y0) * dpitch, dpitch, src + std::size_t(y0) * spitch, spitch,
                   row_bytes, y1 - y0);
    });
    return true;
}

template<class Parallel>
bool ParallelBlitRows(unsigned char *dst, int dpitch, const unsigned char *src, int spitch,
                      int width, int height, int bpp, Parallel parallel) {
    auto copy_block = [](unsigned char *d, int dp, const unsigned char *s, int sp, std::size_t row_bytes, int rows) {
        for (int y = 0; y < rows; ++y) {
            std::memcpy(d + std::size_t(y) * dp, s + std::size_t(y) * sp, row_bytes);
        }
    };
    return ParallelBlitRowsWith<Parallel &>(dst, dpitch, src, spitch, width, height, bpp, parallel, copy_block);
}

inline void FillRow16(unsigned char *dst, int count, std::uint16_t value) {
    __m128i const pixels = _mm_set1_epi16(static_cast<short>(value));
    while (count >= 8) {
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst), pixels);
        dst += 16;
        count -= 8;
    }
    for (int i = 0; i < count; ++i) {
        std::memcpy(dst + 2 * i, &value, sizeof(value));
    }
}

inline bool FastFillRowsSerial(unsigned char *dst, int pitch, int width, int height, int bpp, int color) {
    if (!dst || width <= 0 || width > 65536 || height <= 0 || height > 65536
        || (bpp != 1 && bpp != 2) || pitch < width * bpp) return false;
    auto const row_bytes = static_cast<std::size_t>(width * bpp);
    auto const span = static_cast<std::uint64_t>(height - 1) * pitch + row_bytes;
    if (span > UINTPTR_MAX - reinterpret_cast<std::uintptr_t>(dst)) return false;

    for (int y = 0; y < height; ++y) {
        auto *row = dst + static_cast<std::size_t>(y) * pitch;
        if (bpp == 1) std::memset(row, color, row_bytes);
        else FillRow16(row, width, static_cast<std::uint16_t>(color));
    }
    return true;
}

template<class Parallel>
inline void FastFill16(std::uint16_t *dst, int count, std::uint16_t value, Parallel parallel) {
    if (!dst || count <= 0) return;
    auto fill = [dst, value](int begin, int end) {
        FillRow16(reinterpret_cast<unsigned char *>(dst + begin), end - begin, value);
    };
    if (count >= 65536) parallel(count, fill);
    else fill(0, count);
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
    parallel(height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto *row = dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(pitch);
            FillRow16(row, width, val16);
        }
    });
    return true;
}

inline const std::uint16_t *RetailAlphaRow(const std::uint16_t *alpha_base, int alpha_level) {
    int lvl = alpha_level <= 0 ? 0 : ((alpha_level * 261) >> 11);
    if (lvl > 254) lvl = 254;
    return alpha_base + static_cast<std::size_t>(lvl) * 256u;
}

inline int RleSkipLeading(const unsigned char *&sptr, int count) {
    while (count > 0) {
        unsigned char const v = *sptr++;
        if (v == 0) count -= *sptr++;
        else --count;
    }
    return -count;
}

inline std::uint16_t *WrapBuf16(std::uint16_t *p, std::uintptr_t end_addr, std::size_t byte_size) {
    if (reinterpret_cast<std::uintptr_t>(p) >= end_addr) {
        p = reinterpret_cast<std::uint16_t *>(reinterpret_cast<std::uintptr_t>(p) - byte_size);
    }
    return p;
}

inline void FastAlphaShapeDraw16(std::uint16_t *alphaptr, const unsigned char *shapeptr,
                                 int width, int height, int shape_skip, int alpha_skip,
                                 std::uintptr_t a_end, std::size_t a_size, const unsigned char *brightness_table) {
    if (!alphaptr || !shapeptr || width <= 0 || height <= 0 || !a_end || !a_size) return;
    auto draw_pixel = [](std::uint16_t &a, unsigned char p, const unsigned char *table) {
        if (p == 127 && a <= 255) return;
        if (table) a = table[(unsigned(p) << 8) + a];
        else a = static_cast<std::uint16_t>(std::min(255, int(p) * int(a) / 127));
    };

    auto const start = reinterpret_cast<std::uintptr_t>(alphaptr);
    auto const pitch = static_cast<std::uint64_t>(width) + alpha_skip;
    if (alpha_skip >= 0 && start < a_end && (std::uint64_t(height) * pitch + 2u) * 2u < a_end - start) {
        __m128i const zero = _mm_setzero_si128();
        __m128i const neutral = _mm_set1_epi8(127);
        __m128i const reciprocal = _mm_set1_epi16(static_cast<short>(0x8103));
        __m128i const limit = _mm_set1_epi16(255);
        for (int y = 0; y < height; ++y) {
            int x = 0;
            for (; width - x >= 8; x += 8) {
                __m128i const s8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(shapeptr + x));
                __m128i const eq = _mm_cmpeq_epi8(s8, neutral);
                if ((_mm_movemask_epi8(eq) & 0xFF) == 0xFF) continue;

                auto *out = reinterpret_cast<__m128i *>(alphaptr + x);
                __m128i const a16 = _mm_loadu_si128(out);
                if (_mm_movemask_epi8(_mm_cmpeq_epi16(_mm_srli_epi16(a16, 8), zero)) == 0xFFFF) {
                    __m128i const p16 = _mm_unpacklo_epi8(s8, zero);
                    __m128i const prod = _mm_mullo_epi16(p16, a16);
                    __m128i const q = _mm_srli_epi16(_mm_mulhi_epu16(prod, reciprocal), 6);
                    _mm_storeu_si128(out, _mm_min_epi16(q, limit));
                } else {
                    for (int i = x; i < x + 8; ++i) draw_pixel(alphaptr[i], shapeptr[i], brightness_table);
                }
            }
            for (; x < width; ++x) draw_pixel(alphaptr[x], shapeptr[x], brightness_table);
            if (y + 1 < height) {
                shapeptr = shapeptr + width + shape_skip;
                alphaptr = alphaptr + width + alpha_skip;
            }
        }
        return;
    }

    alphaptr = WrapBuf16(alphaptr, a_end, a_size);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            draw_pixel(*alphaptr, *shapeptr++, nullptr);
            alphaptr = WrapBuf16(alphaptr + 1, a_end, a_size);
        }
        alphaptr = WrapBuf16(alphaptr + alpha_skip, a_end, a_size);
        if (y + 1 < height) shapeptr += shape_skip;
    }
}

// Returns the index of the lowest set bit in a nonzero mask.
inline int FastCtz32(unsigned mask) {
#ifdef _MSC_VER
    unsigned long idx;
    _BitScanForward(&idx, mask);
    return static_cast<int>(idx);
#else
    return std::countr_zero(mask);
#endif
}

// Both pitches are in bytes. The LUT expands RGB565 pixels to 0x00RRGGBB.
inline void __cdecl Sse2AlphaLightRect(const std::uint8_t *alpha, std::uint16_t *dst, int alpha_pitch,
                                       int dst_pitch, int width, int height, const std::uint32_t *lut) noexcept {
    if (!alpha || !dst || !lut || width <= 0 || height <= 0) return;
    __m128i const zero = _mm_setzero_si128();
    for (int y = 0; y < height; ++y) {
        auto const *arow = alpha + std::ptrdiff_t(y) * alpha_pitch;
        auto *drow = reinterpret_cast<std::uint8_t *>(dst) + std::ptrdiff_t(y) * dst_pitch;
        auto brighten = [&](int x) {
            unsigned const a = arow[x];
            auto *pixel = drow + std::size_t(x) * sizeof(*dst);
            std::uint16_t color;
            std::memcpy(&color, pixel, sizeof(color));
            auto const entry = lut[color];
            auto light = [a](unsigned c) { return std::min(255u, c + ((c * a) >> 8)); };
            unsigned const b = light(entry & 0xFFu);
            unsigned const g = light((entry >> 8) & 0xFFu);
            unsigned const r = light((entry >> 16) & 0xFFu);
            color = static_cast<std::uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
            std::memcpy(pixel, &color, sizeof(color));
        };
        int x = 0;
        for (; width - x >= 16; x += 16) {
            __m128i const chunk = _mm_loadu_si128(reinterpret_cast<const __m128i *>(arow + x));
            int const zeros = _mm_movemask_epi8(_mm_cmpeq_epi8(chunk, zero));
            if (zeros == 0xFFFF) continue;
            for (unsigned lanes = 0xFFFFu ^ static_cast<unsigned>(zeros); lanes; lanes &= lanes - 1) {
                brighten(x + FastCtz32(lanes));
            }
        }
        for (; x < width; ++x) {
            if (arow[x]) brighten(x);
        }
    }
}

// Zero alpha leaves pixels untouched. Darkening affects all channels regardless of the brighten flags.
inline void Sse2SpotLightBlendRect(const std::uint8_t *alpha, std::uint16_t *dst, int alpha_pitch,
                                   int dst_pitch_bytes, int width, int height, std::uint32_t spot_flags,
                                   const std::uint32_t *channel_shifts) noexcept {
    if (!alpha || !dst || !channel_shifts || width <= 0 || height <= 0) return;

    unsigned const shRPos = channel_shifts[0] & 31u, shRLoss = channel_shifts[1] & 31u;
    unsigned const shBPos = channel_shifts[2] & 31u, shBLoss = channel_shifts[3] & 31u;
    unsigned const shGPos = channel_shifts[4] & 31u, shGLoss = channel_shifts[5] & 31u;
    bool const darken = (spot_flags & 1u) != 0;
    bool const brighten_r = (spot_flags & 2u) == 0;
    bool const brighten_g = (spot_flags & 4u) == 0;
    bool const brighten_b = (spot_flags & 8u) == 0;

    const std::uint8_t *arow = alpha;
    unsigned char *drow = reinterpret_cast<unsigned char *>(dst);
    auto const blend_scalar = [&](int x, int end) noexcept {
        for (; x < end; ++x) {
            std::uint8_t const a = arow[x];
            if (!a) continue;
            auto *out = drow + std::size_t(x) * 2u;
            std::uint16_t px;
            std::memcpy(&px, out, sizeof(px));
            std::int32_t const sc = darken ? 256 - a : 256 + a;
            auto const channel = [=](unsigned pos, unsigned loss, bool brighten) noexcept {
                std::uint32_t const bits = static_cast<std::uint8_t>(px >> pos);
                std::int32_t c = static_cast<std::uint8_t>(bits << loss);
                if (darken) c = (c * sc) >> 8;
                else if (brighten) c = std::min(255, (c * sc) >> 8);
                return (static_cast<std::uint32_t>(c) >> loss) << pos;
            };
            px = static_cast<std::uint16_t>(channel(shRPos, shRLoss, brighten_r) |
                                            channel(shGPos, shGLoss, brighten_g) |
                                            channel(shBPos, shBLoss, brighten_b));
            std::memcpy(out, &px, sizeof(px));
        }
    };

    __m128i const zero = _mm_setzero_si128();
    for (int y = 0; y < height; ++y) {
        int x = 0;
        for (; width - x >= 16; x += 16) {
            __m128i const chunk = _mm_loadu_si128(reinterpret_cast<const __m128i *>(arow + x));
            if (_mm_movemask_epi8(_mm_cmpeq_epi8(chunk, zero)) == 0xFFFF) continue;
            blend_scalar(x, x + 16);
        }
        blend_scalar(x, width);
        if (y + 1 < height) {
            arow += alpha_pitch;
            drow += dst_pitch_bytes;
        }
    }
}

inline int FastFindPtr32(const std::uint32_t *vec, int count, std::uint32_t target) {
    __m128i const needle = _mm_set1_epi32(static_cast<int>(target));
    int i = 0;
    for (; count - i >= 8; i += 8) {
        __m128i const v0 = _mm_cmpeq_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(vec + i)), needle);
        __m128i const v1 = _mm_cmpeq_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(vec + i + 4)), needle);
        if (_mm_movemask_epi8(_mm_or_si128(v0, v1)) != 0) {
            unsigned const m0 = _mm_movemask_epi8(v0);
            if (m0) return i + (FastCtz32(m0) >> 2);
            return i + 4 + (FastCtz32(_mm_movemask_epi8(v1)) >> 2);
        }
    }
    for (; i < count; ++i) {
        if (vec[i] == target) return i;
    }
    return -1;
}

inline bool FastFindBuildingAnim32(const unsigned char *bldg, std::uint32_t target) {
    auto field = [bldg](unsigned offset) {
        std::uint32_t value;
        std::memcpy(&value, bldg + offset, sizeof(value));
        return value;
    };
    __m128i const needle = _mm_set1_epi32(static_cast<int>(target));
    auto match4 = [&](unsigned offset) {
        return _mm_cmpeq_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(bldg + offset)), needle);
    };
    int const tracked = static_cast<int>(field(0x548));
    int const last = static_cast<int>(field(0x5AC));
    __m128i const singles = _mm_cmpeq_epi32(_mm_setr_epi32(tracked, last, tracked, last), needle);
    __m128i const anims0 = _mm_or_si128(match4(0x55C), match4(0x56C));
    __m128i const anims1 = _mm_or_si128(match4(0x57C), match4(0x58C));
    __m128i const anims2 = _mm_or_si128(match4(0x59C), singles);
    __m128i const fires = _mm_or_si128(match4(0x5C8), match4(0x5D8));
    __m128i const matches = _mm_or_si128(_mm_or_si128(anims0, anims1), _mm_or_si128(anims2, fires));
    if (_mm_movemask_epi8(matches) != 0) return true;
    return field(0x12C) == target || field(0x130) == target || field(0x1D4) == target || field(0x2C8) == target;
}

namespace blit_detail {

template<class WritePixel>
inline void WriteEight(WritePixel write) {
    write(0);
    write(1);
    write(2);
    write(3);
    write(4);
    write(5);
    write(6);
    write(7);
}

enum class Encoding { Plain, Transparent, RLE };
enum class Color { Translate, Darken, Alpha, TintedAlpha };
enum class Depth { None, Read, Write };

struct Buffer16 {
    std::uint16_t *ptr;
    std::uintptr_t end;
    std::size_t bytes;

    bool Fits(int length) const {
        auto const start = reinterpret_cast<std::uintptr_t>(ptr);
        return start <= end && static_cast<std::size_t>(length) <= (end - start) / 2u;
    }

    void Advance(int count) {
        auto const remaining = end - reinterpret_cast<std::uintptr_t>(ptr);
        auto const step = static_cast<std::size_t>(count) * 2u;
        if (step < remaining) {
            ptr += count;
        } else {
            auto const extra = step - remaining;
            ptr = reinterpret_cast<std::uint16_t *>(end - bytes + (extra < bytes ? extra : extra % bytes));
        }
    }
};

struct DepthRow {
    int minimum;
    Buffer16 buffer;
    const signed char *shape = nullptr;
};

struct AlphaRow {
    Buffer16 buffer;
    const std::uint16_t *lut;
    std::uint16_t tint = 0;
};

inline __m128i Select8(__m128i pass, __m128i replacement, __m128i original) {
    return _mm_or_si128(_mm_and_si128(pass, replacement), _mm_andnot_si128(pass, original));
}

template<int Pct>
inline std::uint16_t Lucent(std::uint16_t d, std::uint16_t s, std::uint16_t mask) {
    static_assert(Pct == 25 || Pct == 50 || Pct == 75);
    constexpr int shift = Pct == 50 ? 1 : 2;
    int const dest = (d >> shift) & mask, source = (s >> shift) & mask;
    return static_cast<std::uint16_t>((Pct == 75 ? 3 : 1) * dest + (Pct == 25 ? 3 : 1) * source);
}

template<int Pct>
inline __m128i Lucent8(__m128i d, __m128i s, __m128i mask) {
    constexpr int shift = Pct == 50 ? 1 : 2;
    __m128i const dest = _mm_and_si128(_mm_srli_epi16(d, shift), mask);
    __m128i const source = _mm_and_si128(_mm_srli_epi16(s, shift), mask);
    __m128i const sum = _mm_add_epi16(dest, source);
    if constexpr (Pct == 50) return sum;
    return _mm_add_epi16(sum, _mm_slli_epi16(Pct == 75 ? dest : source, 1));
}

inline bool RleOpaque8(const unsigned char *src) {
    // Six literals guarantee at least two more encoded bytes for the remaining pixels.
    if (!src[0] || !src[1] || !src[2] || !src[3] || !src[4] || !src[5]) return false;
    __m128i const s8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src));
    return _mm_movemask_epi8(_mm_cmpeq_epi8(s8, _mm_setzero_si128())) == 0xFF00;
}

inline bool ConstantAlpha8(const std::uint16_t *ab) {
    __m128i const a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(ab));
    return _mm_movemask_epi8(_mm_cmpeq_epi16(a, _mm_set1_epi16(static_cast<short>(ab[0])))) == 0xFFFF;
}

inline __m128i ShapeDepth8(const signed char *zs, __m128i zmin_v) {
    __m128i const zs8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(zs));
    __m128i const zs16 = _mm_srai_epi16(_mm_unpacklo_epi8(_mm_setzero_si128(), zs8), 8);
    return _mm_sub_epi16(zmin_v, zs16);
}

template<Color Mode, int Pct>
#ifdef _MSC_VER
__forceinline
#else
inline
#endif
void Paint8(std::uint16_t *dst, const unsigned char *src, __m128i pass,
            const std::uint16_t *xlat, __m128i mask, const AlphaRow &alpha) {
    int const lanes = _mm_movemask_epi8(pass);
    if (!lanes) return;
    auto *out = reinterpret_cast<__m128i *>(dst);
    if constexpr (Mode == Color::Darken) {
        __m128i const d = _mm_loadu_si128(out);
        __m128i const dark = _mm_and_si128(_mm_srli_epi16(d, 1), mask);
        _mm_storeu_si128(out, Select8(pass, dark, d));
    } else {
        auto const *ab = alpha.buffer.ptr;
        bool const const_alpha = Mode != Color::Translate && ConstantAlpha8(ab) && (alpha.lut[ab[0]] & 0xFFu) == 0;
        const std::uint16_t *const pal = const_alpha ? xlat + alpha.lut[ab[0]] : nullptr;
        auto fetch = [&](int k) -> std::uint16_t {
            if constexpr (Mode == Color::Translate) {
                return xlat[src[k]];
            } else {
                auto color = const_alpha ? pal[src[k]] : xlat[src[k] | alpha.lut[ab[k]]];
                if constexpr (Mode == Color::TintedAlpha) color |= alpha.tint;
                return color;
            }
        };
        if (lanes == 0xFFFF) {
            if constexpr (Pct == 0) {
                WriteEight([&](int k) { dst[k] = fetch(k); });
            } else {
                auto const c0 = fetch(0), c1 = fetch(1), c2 = fetch(2), c3 = fetch(3);
                auto const c4 = fetch(4), c5 = fetch(5), c6 = fetch(6), c7 = fetch(7);
                __m128i const s = _mm_set_epi16(c7, c6, c5, c4, c3, c2, c1, c0);
                _mm_storeu_si128(out, Lucent8<Pct>(_mm_loadu_si128(out), s, mask));
            }
        } else {
            auto const mask_scalar = static_cast<std::uint16_t>(_mm_cvtsi128_si32(mask));
            for (unsigned bits = static_cast<unsigned>(lanes) & 0x5555u; bits; bits &= bits - 1) {
                int const k = FastCtz32(bits) >> 1;
                if constexpr (Pct == 0) dst[k] = fetch(k);
                else dst[k] = Lucent<Pct>(dst[k], fetch(k), mask_scalar);
            }
        }
    }
}

template<Encoding Input, Color Mode, Depth Z = Depth::None, int Pct = 0>
inline void Draw16(std::uint16_t *dst, const unsigned char *src, int length, int leadskip,
                   const std::uint16_t *xlat, std::uint16_t mask = 0, DepthRow z = {}, AlphaRow alpha = {}) {
    constexpr bool rle = Input == Encoding::RLE;
    constexpr bool use_z = Z != Depth::None;
    constexpr bool use_alpha = Mode == Color::Alpha || Mode == Color::TintedAlpha;
    if (length <= 0) return;
    if constexpr (rle) {
        if (leadskip > 0) {
            int const extra = RleSkipLeading(src, leadskip);
            if (extra >= length) return;
            dst += extra;
            length -= extra;
            if constexpr (use_z) z.buffer.Advance(extra);
            if constexpr (use_alpha) alpha.buffer.Advance(extra);
        }
    } else if constexpr (use_z) {
        if (z.minimum >= 65535) return;
    }

    auto paint = [&](unsigned char v, int i) {
        int depth = z.minimum;
        if constexpr (use_z) {
            if constexpr (rle) depth -= int(z.shape[i]);
            if (depth >= int(z.buffer.ptr[i])) return;
        }
        if constexpr (Mode == Color::Darken) {
            dst[i] = static_cast<std::uint16_t>((dst[i] >> 1) & mask);
        } else {
            unsigned index = v;
            if constexpr (use_alpha) index |= alpha.lut[alpha.buffer.ptr[i]];
            auto color = xlat[index];
            if constexpr (Mode == Color::TintedAlpha) color |= alpha.tint;
            if constexpr (Pct != 0) color = Lucent<Pct>(dst[i], color, mask);
            dst[i] = color;
        }
        if constexpr (Z == Depth::Write) z.buffer.ptr[i] = static_cast<std::uint16_t>(depth);
    };

    if ((use_z && !z.buffer.Fits(length)) || (use_alpha && !alpha.buffer.Fits(length))) {
        while (length > 0) {
            unsigned char const v = *src++;
            int const run = rle && !v ? *src++ : 1;
            if (v || Input == Encoding::Plain) paint(v, 0);
            if (run >= length) break;
            length -= run;
            dst += run;
            if constexpr (use_z) z.buffer.Advance(run);
            if constexpr (use_z && rle) z.shape += run;
            if constexpr (use_alpha) alpha.buffer.Advance(run);
        }
        return;
    }

    bool const vector_z = !use_z || !rle || (z.minimum >= 128 && z.minimum <= 65407);
    __m128i const zero = _mm_setzero_si128();
    __m128i const full = _mm_set1_epi16(-1);
    __m128i const sign = _mm_set1_epi16(static_cast<short>(0x8000));
    __m128i const zmin = _mm_set1_epi16(static_cast<short>(z.minimum));
    __m128i const mask8 = _mm_set1_epi16(static_cast<short>(mask));
    for (int i = 0; i < length;) {
        if (length - i >= 8 && vector_z && (!rle || RleOpaque8(src))) {
            auto const *block = src;
            src += 8;
            __m128i pass = full;
            if constexpr (Input == Encoding::Transparent) {
                __m128i const v = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(block));
                __m128i const empty = _mm_cmpeq_epi8(v, zero);
                if (_mm_movemask_epi8(empty) == 0xFFFF) {
                    i += 8;
                    continue;
                }
                pass = _mm_andnot_si128(_mm_unpacklo_epi8(empty, empty), full);
            }
            if constexpr (use_z) {
                auto *zb = reinterpret_cast<__m128i *>(z.buffer.ptr + i);
                __m128i depth = zmin;
                if constexpr (rle) depth = ShapeDepth8(z.shape + i, zmin);
                __m128i const old = _mm_loadu_si128(zb);
                if (rle || z.minimum >= 0) {
                    __m128i const closer = _mm_cmpgt_epi16(_mm_xor_si128(old, sign), _mm_xor_si128(depth, sign));
                    pass = _mm_and_si128(pass, closer);
                }
                if constexpr (Z == Depth::Write) _mm_storeu_si128(zb, Select8(pass, depth, old));
            }
            auto row = alpha;
            if constexpr (use_alpha) row.buffer.ptr += i;
            Paint8<Mode, Pct>(dst + i, block, pass, xlat, mask8, row);
            i += 8;
        } else {
            unsigned char const v = *src++;
            if constexpr (rle) {
                if (!v) {
                    int const run = *src++;
                    if (run >= length - i) break;
                    i += run;
                    continue;
                }
            }
            if (v || Input == Encoding::Plain) paint(v, i);
            ++i;
        }
    }
}

}

inline void FastBlitPlainXlat16(std::uint16_t *dst, const unsigned char *src, int length,
                                const std::uint16_t *xlat) {
    using namespace blit_detail;
    Draw16<Encoding::Plain, Color::Translate>(dst, src, length, 0, xlat);
}

inline void FastBlitTransXlat16(std::uint16_t *dst, const unsigned char *src, int length,
                                const std::uint16_t *xlat) {
    using namespace blit_detail;
    Draw16<Encoding::Transparent, Color::Translate>(dst, src, length, 0, xlat);
}

inline void FastBlitTransDarken16(std::uint16_t *dst, const unsigned char *src, int length,
                                  std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::Transparent, Color::Darken>(dst, src, length, 0, nullptr, mask);
}

inline void FastBlitTransXlatZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                     int z_min, std::uint16_t *zb, std::uintptr_t z_end, std::size_t z_size,
                                     const std::uint16_t *xlat) {
    using namespace blit_detail;
    Draw16<Encoding::Transparent, Color::Translate, Depth::Read>(
        dst, src, length, 0, xlat, 0, {z_min, {zb, z_end, z_size}});
}

inline void FastBlitTransDarkenZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                       int z_min, std::uint16_t *zb, std::uintptr_t z_end, std::size_t z_size,
                                       std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::Transparent, Color::Darken, Depth::Read>(
        dst, src, length, 0, nullptr, mask, {z_min, {zb, z_end, z_size}});
}

inline void FastBlitTransXlatAlphaZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                          int z_min, std::uint16_t *zb, std::uint16_t *ab,
                                          std::uintptr_t z_end, std::size_t z_size,
                                          std::uintptr_t a_end, std::size_t a_size,
                                          const std::uint16_t *xlat, const std::uint16_t *aLUT,
                                          std::uint16_t tint = 0) {
    using namespace blit_detail;
    DepthRow const z{z_min, {zb, z_end, z_size}};
    AlphaRow const alpha{{ab, a_end, a_size}, aLUT, tint};
    if (tint) {
        Draw16<Encoding::Transparent, Color::TintedAlpha, Depth::Read>(dst, src, length, 0, xlat, 0, z, alpha);
    } else {
        Draw16<Encoding::Transparent, Color::Alpha, Depth::Read>(dst, src, length, 0, xlat, 0, z, alpha);
    }
}

inline void FastBlitTransXlatAlphaZReadWrite16(std::uint16_t *dst, const unsigned char *src, int length,
                                               int z_min, std::uint16_t *zb, std::uint16_t *ab,
                                               std::uintptr_t z_end, std::size_t z_size,
                                               std::uintptr_t a_end, std::size_t a_size,
                                               const std::uint16_t *xlat, const std::uint16_t *aLUT) {
    using namespace blit_detail;
    Draw16<Encoding::Transparent, Color::Alpha, Depth::Write>(
        dst, src, length, 0, xlat, 0, {z_min, {zb, z_end, z_size}}, {{ab, a_end, a_size}, aLUT});
}

template<int Pct>
inline void FastBlitTransLucentAlphaZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                            int z_min, std::uint16_t *zb, std::uint16_t *ab,
                                            std::uintptr_t z_end, std::size_t z_size,
                                            std::uintptr_t a_end, std::size_t a_size,
                                            const std::uint16_t *xlat, const std::uint16_t *aLUT,
                                            std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::Transparent, Color::Alpha, Depth::Read, Pct>(
        dst, src, length, 0, xlat, mask, {z_min, {zb, z_end, z_size}}, {{ab, a_end, a_size}, aLUT});
}

inline void FastRLEBlitTransXlat16(std::uint16_t *dst, const unsigned char *src, int length,
                                   int leadskip, const std::uint16_t *xlat) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Translate>(dst, src, length, leadskip, xlat);
}

inline void FastRLEBlitTransDarken16(std::uint16_t *dst, const unsigned char *src, int length,
                                     int leadskip, std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Darken>(dst, src, length, leadskip, nullptr, mask);
}

template<int Pct>
inline void FastRLEBlitTransLucent16(std::uint16_t *dst, const unsigned char *src, int length,
                                     int leadskip, const std::uint16_t *xlat, std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Translate, Depth::None, Pct>(dst, src, length, leadskip, xlat, mask);
}

inline void FastRLEBlitTransXlatZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                        int leadskip, int z_min, std::uint16_t *zb,
                                        std::uintptr_t z_end, std::size_t z_size,
                                        const signed char *zs, const std::uint16_t *xlat) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Translate, Depth::Read>(
        dst, src, length, leadskip, xlat, 0, {z_min, {zb, z_end, z_size}, zs});
}

inline void FastRLEBlitTransDarkenZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                          int leadskip, int z_min, std::uint16_t *zb,
                                          std::uintptr_t z_end, std::size_t z_size,
                                          const signed char *zs, std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Darken, Depth::Read>(
        dst, src, length, leadskip, nullptr, mask, {z_min, {zb, z_end, z_size}, zs});
}

template<int Pct>
inline void FastRLEBlitTransLucentZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                          int leadskip, int z_min, std::uint16_t *zb,
                                          std::uintptr_t z_end, std::size_t z_size, const signed char *zs,
                                          const std::uint16_t *xlat, std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Translate, Depth::Read, Pct>(
        dst, src, length, leadskip, xlat, mask, {z_min, {zb, z_end, z_size}, zs});
}

inline void FastRLEBlitTransXlatAlpha16(std::uint16_t *dst, const unsigned char *src, int length,
                                        int leadskip, std::uint16_t *ab, std::uintptr_t a_end, std::size_t a_size,
                                        const std::uint16_t *xlat, const std::uint16_t *aLUT) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Alpha>(dst, src, length, leadskip, xlat, 0, {}, {{ab, a_end, a_size}, aLUT});
}

template<int Pct>
inline void FastRLEBlitTransLucentAlpha16(std::uint16_t *dst, const unsigned char *src, int length,
                                          int leadskip, std::uint16_t *ab, std::uintptr_t a_end, std::size_t a_size,
                                          const std::uint16_t *xlat, const std::uint16_t *aLUT, std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Alpha, Depth::None, Pct>(
        dst, src, length, leadskip, xlat, mask, {}, {{ab, a_end, a_size}, aLUT});
}

inline void FastRLEBlitTransXlatAlphaZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                             int leadskip, int z_min, std::uint16_t *zb, std::uint16_t *ab,
                                             std::uintptr_t z_end, std::size_t z_size,
                                             std::uintptr_t a_end, std::size_t a_size, const signed char *zs,
                                             const std::uint16_t *xlat, const std::uint16_t *aLUT,
                                             std::uint16_t tint = 0) {
    using namespace blit_detail;
    DepthRow const z{z_min, {zb, z_end, z_size}, zs};
    AlphaRow const alpha{{ab, a_end, a_size}, aLUT, tint};
    if (tint) {
        Draw16<Encoding::RLE, Color::TintedAlpha, Depth::Read>(dst, src, length, leadskip, xlat, 0, z, alpha);
    } else {
        Draw16<Encoding::RLE, Color::Alpha, Depth::Read>(dst, src, length, leadskip, xlat, 0, z, alpha);
    }
}

inline void FastRLEBlitTransXlatAlphaZReadWrite16(std::uint16_t *dst, const unsigned char *src, int length,
                                                  int leadskip, int z_min, std::uint16_t *zb, std::uint16_t *ab,
                                                  std::uintptr_t z_end, std::size_t z_size,
                                                  std::uintptr_t a_end, std::size_t a_size, const signed char *zs,
                                                  const std::uint16_t *xlat, const std::uint16_t *aLUT,
                                                  std::uint16_t tint = 0) {
    using namespace blit_detail;
    DepthRow const z{z_min, {zb, z_end, z_size}, zs};
    AlphaRow const alpha{{ab, a_end, a_size}, aLUT, tint};
    if (tint) {
        Draw16<Encoding::RLE, Color::TintedAlpha, Depth::Write>(dst, src, length, leadskip, xlat, 0, z, alpha);
    } else {
        Draw16<Encoding::RLE, Color::Alpha, Depth::Write>(dst, src, length, leadskip, xlat, 0, z, alpha);
    }
}

template<int Pct>
inline void FastRLEBlitTransLucentAlphaZRead16(std::uint16_t *dst, const unsigned char *src, int length,
                                               int leadskip, int z_min, std::uint16_t *zb, std::uint16_t *ab,
                                               std::uintptr_t z_end, std::size_t z_size,
                                               std::uintptr_t a_end, std::size_t a_size, const signed char *zs,
                                               const std::uint16_t *xlat, const std::uint16_t *aLUT,
                                               std::uint16_t mask) {
    using namespace blit_detail;
    Draw16<Encoding::RLE, Color::Alpha, Depth::Read, Pct>(
        dst, src, length, leadskip, xlat, mask, {z_min, {zb, z_end, z_size}, zs}, {{ab, a_end, a_size}, aLUT});
}

enum class BlitOp : std::uint8_t {
    BitPlainXlat, BitTransXlat, BitTransDarken, BitTransXlatZRead, BitTransDarkenZRead,
    BitTransXlatAlphaZRead, BitTransXlatAlphaZReadWrite, BitTransLucent75AlphaZRead,
    BitTransLucent50AlphaZRead, BitTransLucent25AlphaZRead,
    RleTransXlat, RleTransDarken, RleTransLucent75, RleTransLucent50, RleTransLucent25,
    RleTransXlatZRead, RleTransDarkenZRead, RleTransLucent75ZRead, RleTransLucent50ZRead,
    RleTransLucent25ZRead, RleTransXlatAlpha, RleTransLucent75Alpha, RleTransLucent50Alpha,
    RleTransLucent25Alpha, RleTransXlatAlphaZRead, RleTransXlatAlphaZReadWrite,
    RleTransLucent75AlphaZRead, RleTransLucent50AlphaZRead, RleTransLucent25AlphaZRead
};

struct BlitCmd {
    BlitOp op{};
    int y0 = 0, height = 0, width = 0, leadskip = 0;
    unsigned char *dbuffer = nullptr;
    int dstride = 0;
    const unsigned char *sbuffer = nullptr;
    std::size_t scratch_offset = 0;
    int sstride = 0;
    const std::uint16_t *xlat = nullptr, *aLUT = nullptr;
    std::uint16_t mask = 0, tint = 0;
    bool use_z = false, use_alpha = false, shaped = false, copied_bit = false;
    std::uint16_t *zb = nullptr, *ab = nullptr;
    std::uintptr_t z_end = 0, a_end = 0;
    std::size_t z_size = 0, a_size = 0;
    int z_pitch = 0, a_pitch = 0;
    const signed char *zs = nullptr;
    int z_shapew = 0;
    int current_z = 0, z_frac = 0, z_den = 0, z_num = 0, z_inc = 0;
};

inline bool Sse2IsAllZero(const std::uint8_t *src, int length) noexcept {
    __m128i const zero = _mm_setzero_si128();
    int i = 0;
    for (; length - i >= 16; i += 16) {
        __m128i const chunk = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        if (_mm_movemask_epi8(_mm_cmpeq_epi8(chunk, zero)) != 0xFFFF) return false;
    }
    for (; i < length; ++i) {
        if (src[i]) return false;
    }
    return true;
}

inline bool RowIsAllZero(const std::uint8_t *src, int length, bool avx2) noexcept {
    return avx2 ? Avx2IsAllZero(src, length) : Sse2IsAllZero(src, length);
}

inline bool BytesAreAllZero(const unsigned char *p, int len) noexcept {
    return len == 0 || (p && len > 0 && RowIsAllZero(p, len, CpuHasAvx2()));
}

class ParallelBlitQueue {
    static constexpr std::size_t ScratchLimit = 16u * 1024u * 1024u;
    std::vector<BlitCmd> cmds_;
    std::vector<std::uint32_t> band_cmds_;
    std::unique_ptr<unsigned char[]> scratch_buf_;
    std::size_t scratch_cap_ = 0;
    std::size_t scratch_size_ = 0;
    unsigned char *base_ = nullptr;
    std::uintptr_t target_surface_ = 0;
    int height_ = 0, stride_ = 0, min_y_ = 0, max_y_ = 0;
    bool active_ = false, has_direct_bit_ = false;
    std::uint64_t pass_id_ = 1;

    void Clear() {
        cmds_.clear();
        has_direct_bit_ = false;
        scratch_size_ = 0;
        min_y_ = height_;
        max_y_ = 0;
    }

    bool FitsRow(const BlitCmd &cmd) const {
        int y0;
        if (cmd.width <= 0 || !TargetContains(cmd.dbuffer, cmd.dstride, cmd.height, y0) || y0 != cmd.y0)
            return false;
        auto const x = reinterpret_cast<std::uintptr_t>(cmd.dbuffer)
            - reinterpret_cast<std::uintptr_t>(base_) - std::size_t(y0) * stride_;
        return std::size_t(cmd.width) <= (std::size_t(stride_) - x) / 2;
    }

    bool Push(const BlitCmd &cmd) {
        try {
            cmds_.push_back(cmd);
        } catch (...) {
            return false;
        }
        min_y_ = std::min(min_y_, cmd.y0);
        max_y_ = std::max(max_y_, cmd.y0 + cmd.height);
        return true;
    }

    // A writable Z ring must map distinct screen rows to disjoint depth samples.
    bool IndependentDepthRows() const {
        auto const writer = std::find_if(cmds_.begin(), cmds_.end(), [](const BlitCmd &c) {
            return c.op == BlitOp::BitTransXlatAlphaZReadWrite || c.op == BlitOp::RleTransXlatAlphaZReadWrite;
        });
        if (writer == cmds_.end()) return true;
        auto const size = writer->z_size;
        if (writer->z_pitch <= 0 || size > writer->z_end
            || std::uint64_t(max_y_ - min_y_) * writer->z_pitch * 2 > size) return false;
        auto const start = writer->z_end - size;
        auto const pitch = std::size_t(writer->z_pitch) * 2;
        std::optional<std::size_t> origin;
        for (auto const &c : cmds_) {
            if (!c.use_z) continue;
            if (c.z_end != writer->z_end || c.z_size != size || c.z_pitch != writer->z_pitch) return false;
            auto const pos = reinterpret_cast<std::uintptr_t>(c.zb) - start;
            auto const x = reinterpret_cast<std::uintptr_t>(c.dbuffer)
                - reinterpret_cast<std::uintptr_t>(base_) - std::size_t(c.y0) * stride_;
            if (pos >= size || x + std::size_t(c.width) * 2 > pitch) return false;
            auto const offset = std::size_t(c.y0 - min_y_) * pitch + x;
            auto const first = pos >= offset ? pos - offset : size - (offset - pos);
            if (origin && *origin != first) return false;
            origin = first;
        }
        return true;
    }

    static std::uint16_t *NextRow(std::uint16_t *ptr, int pitch, std::uintptr_t end, std::size_t size) {
        auto const next = reinterpret_cast<std::uintptr_t>(ptr) + std::size_t(pitch) * sizeof(*ptr);
        return WrapBuf16(reinterpret_cast<std::uint16_t *>(next), end, size);
    }

    static void Advance(BlitCmd &c) {
        c.dbuffer += c.dstride;
        if (c.op >= BlitOp::RleTransXlat) {
            std::uint16_t bytes;
            std::memcpy(&bytes, c.sbuffer, sizeof(bytes));
            c.sbuffer += bytes;
        } else {
            c.sbuffer += c.sstride;
        }
        if (c.use_z) {
            c.zb = NextRow(c.zb, c.z_pitch, c.z_end, c.z_size);
            if (c.shaped) {
                c.zs += c.z_shapew;
            } else {
                c.z_frac += c.z_den;
                if (c.z_frac >= c.z_num) {
                    c.current_z += c.z_inc;
                    c.z_frac -= c.z_num;
                }
            }
        }
        if (c.use_alpha) c.ab = NextRow(c.ab, c.a_pitch, c.a_end, c.a_size);
    }

public:
    void BeginPass(unsigned char *base, int height, int stride, std::uintptr_t target_surface = 0) {
        if (++pass_id_ == 0) ++pass_id_;
        base_ = base;
        target_surface_ = target_surface;
        height_ = height;
        stride_ = stride;
        active_ = base && height > 0 && stride > 0
            && std::uint64_t(height) * stride <= UINTPTR_MAX - reinterpret_cast<std::uintptr_t>(base);
        Clear();
    }

    void EndPass() {
        active_ = false;
        target_surface_ = 0;
    }
    bool Active() const { return active_; }
    std::uint64_t PassId() const noexcept { return pass_id_; }
    bool HasPending() const { return !cmds_.empty(); }
    bool HasDirectBit() const noexcept { return has_direct_bit_; }
    unsigned char *Base() const { return base_; }
    std::uintptr_t TargetSurface() const { return active_ ? target_surface_ : 0u; }

    bool PointerInTarget(const unsigned char *ptr) const {
        auto const address = reinterpret_cast<std::uintptr_t>(ptr);
        auto const base = reinterpret_cast<std::uintptr_t>(base_);
        return active_ && ptr && address >= base
            && address - base < static_cast<std::size_t>(height_) * static_cast<std::size_t>(stride_);
    }

    bool TargetContains(const unsigned char *dbuffer, int dstride, int height, int &out_y0) const {
        if (!active_ || dstride != stride_ || dstride <= 0 || height <= 0 || height > height_) return false;
        auto const dst = reinterpret_cast<std::uintptr_t>(dbuffer);
        auto const base = reinterpret_cast<std::uintptr_t>(base_);
        if (dst < base) return false;
        auto const diff = dst - base;
        auto const y0 = diff / std::size_t(dstride);
        if (y0 > std::size_t(height_ - height) || diff % dstride >= std::size_t(dstride)) return false;
        out_y0 = static_cast<int>(y0);
        return true;
    }

    // Skipped rows advance both rings and the depth gradient at the original pitch.
    static void AdvanceBlitCmd(BlitCmd &cmd, int dx, int dy, int width, int height) {
        for (int k = 0; k < dy; ++k) Advance(cmd);
        cmd.y0 += dy;
        if (dx > 0) {
            cmd.dbuffer += std::ptrdiff_t(dx) * 2;
            cmd.sbuffer += dx;
            auto advance_words = [dx](blit_detail::Buffer16 ring) {
                ring.Advance(dx);
                return ring.ptr;
            };
            if (cmd.zb) cmd.zb = advance_words({cmd.zb, cmd.z_end, cmd.z_size});
            if (cmd.ab) cmd.ab = advance_words({cmd.ab, cmd.a_end, cmd.a_size});
        }
        cmd.width = width;
        cmd.height = height;
    }

private:
    static bool CropBit(BlitCmd &cmd, const unsigned char *src, int src_stride, const BoxRect *known_nonzero_src) {
        cmd.sbuffer = src;
        cmd.sstride = src_stride;
        if (cmd.op == BlitOp::BitPlainXlat) return true;
        BoxRect crop{0, 0, cmd.width, cmd.height};
        if (known_nonzero_src) {
            crop = IntersectRect(crop, *known_nonzero_src);
            if (!crop.Valid()) return false;
        } else {
            bool const avx2 = CpuHasAvx2();
            int top = 0;
            while (top < cmd.height && RowIsAllZero(src + std::ptrdiff_t(top) * src_stride, cmd.width, avx2))
                ++top;
            if (top == cmd.height) return false;
            int bottom = cmd.height;
            while (bottom > top && RowIsAllZero(src + std::ptrdiff_t(bottom - 1) * src_stride, cmd.width, avx2))
                --bottom;
            crop.y = top;
            crop.height = bottom - top;
        }
        AdvanceBlitCmd(cmd, crop.x, crop.y, crop.width, crop.height);
        return true;
    }

public:
    bool EnqueueDirectBit(BlitCmd cmd, const unsigned char *src, int src_stride,
                          const BoxRect *known_nonzero_src = nullptr) {
        if (!src || cmd.op >= BlitOp::RleTransXlat || !FitsRow(cmd)) return false;
        if (!CropBit(cmd, src, src_stride, known_nonzero_src)) return true;
        cmd.copied_bit = false;
        if (!Push(cmd)) return false;
        has_direct_bit_ = true;
        return true;
    }

    bool EnqueueVoxelLayers(const BlitCmd &cmd, const VoxelSurfacePendingLayers &pending) {
        if (!pending.Contains(cmd.sbuffer) || cmd.sstride != pending.w || !FitsRow(cmd)
            || cmd.op == BlitOp::BitPlainXlat || cmd.op >= BlitOp::RleTransXlat) return false;
        bool const z_write = cmd.op == BlitOp::BitTransXlatAlphaZReadWrite;
        if (pending.count > 1 && z_write) return false;
        if (!pending.count) return true;
        auto const off = reinterpret_cast<std::uintptr_t>(cmd.sbuffer) - reinterpret_cast<std::uintptr_t>(pending.buf);
        int const sx = int(off % pending.w), sy = int(off / pending.w);
        if (cmd.width > pending.w - sx || cmd.height > pending.h - sy) return false;
        BoxRect const window{sx, sy, cmd.width, cmd.height};
        // Overlapping shadows and translucent pixels must blend with the destination only once.
        if (cmd.op == BlitOp::BitTransDarken || cmd.op == BlitOp::BitTransDarkenZRead
            || cmd.op >= BlitOp::BitTransLucent75AlphaZRead) {
            for (int i = 1; i < pending.count; ++i) {
                auto const box = IntersectRect(window, pending.layers[i].drawn_box);
                for (int j = 0; j < i; ++j)
                    if (IntersectRect(box, pending.layers[j].drawn_box).Valid()) return false;
            }
        }
        auto const start = cmds_.size();
        int const old_min = min_y_, old_max = max_y_;
        bool const had_direct = has_direct_bit_;
        for (int i = 0; i < pending.count; ++i) {
            auto const &layer = pending.layers[i];
            auto const inter = IntersectRect(window, layer.drawn_box);
            if (!inter.Valid()) continue;
            int const lx = layer.source.x + (inter.x - (layer.clip.x + layer.draw.x));
            int const ly = layer.source.y + (inter.y - (layer.clip.y + layer.draw.y));
            auto const *src = layer.decoded + std::size_t(ly) * layer.src_width + lx;
            BlitCmd sub = cmd;
            AdvanceBlitCmd(sub, inter.x - sx, inter.y - sy, inter.width, inter.height);
            BoxRect const sub_box{0, 0, sub.width, sub.height};
            if (!EnqueueDirectBit(sub, src, layer.src_width, inter == layer.drawn_box ? &sub_box : nullptr)) {
                // A failed submission leaves no partial sprite ahead of the fallback.
                cmds_.resize(start);
                min_y_ = old_min;
                max_y_ = old_max;
                has_direct_bit_ = had_direct;
                return false;
            }
        }
        return true;
    }

    bool EnqueueBit(BlitCmd cmd, const unsigned char *src, int src_stride,
                    const BoxRect *known_nonzero_src = nullptr) {
        if (!src || cmd.op >= BlitOp::RleTransXlat || !FitsRow(cmd)) return false;
        if (!CropBit(cmd, src, src_stride, known_nonzero_src)) return true;
        src = cmd.sbuffer;
        auto const width = std::size_t(cmd.width);
        if (std::size_t(cmd.height) > (ScratchLimit - scratch_size_) / width) return false;
        auto const offset = scratch_size_;
        auto const need = scratch_size_ + width * cmd.height;
        if (need > scratch_cap_) {
            std::size_t new_cap = scratch_cap_ ? scratch_cap_ : 1024u * 1024u;
            while (new_cap < need) new_cap = std::min(new_cap * 2, ScratchLimit);
            std::unique_ptr<unsigned char[]> grown(new (std::nothrow) unsigned char[new_cap]);
            if (!grown) return false;
            if (scratch_size_) std::memcpy(grown.get(), scratch_buf_.get(), scratch_size_);
            scratch_buf_.swap(grown);
            scratch_cap_ = new_cap;
        }
        scratch_size_ = need;
        auto *out = scratch_buf_.get() + offset;
        if (src_stride == cmd.width) {
            std::memcpy(out, src, width * cmd.height);
        } else {
            for (int y = 0; y < cmd.height; ++y) {
                std::memcpy(out + y * width, src, width);
                if (y + 1 < cmd.height) src += src_stride;
            }
        }
        cmd.copied_bit = true;
        cmd.sbuffer = nullptr;
        cmd.scratch_offset = offset;
        cmd.sstride = cmd.width;
        if (Push(cmd)) return true;
        scratch_size_ = offset;
        return false;
    }

    bool EnqueueRle(BlitCmd cmd) {
        if (!cmd.sbuffer || cmd.op < BlitOp::RleTransXlat || !FitsRow(cmd)) return false;
        cmd.copied_bit = false;
        return Push(cmd);
    }

    void ExecuteCmdRange(const BlitCmd &cmd, int ry0, int ry1) const {
        if (ry0 < 0 || ry0 >= ry1 || ry1 > cmd.height) return;
        BlitCmd c = cmd;
        if (c.copied_bit) c.sbuffer = scratch_buf_.get() + c.scratch_offset;
        for (int y = 0; y < ry0; ++y) Advance(c);
        int const n = c.width, skip = c.leadskip;
        auto const *xlat = c.xlat;
        auto rows = [&](auto draw) {
            int const header = c.op >= BlitOp::RleTransXlat ? 2 : 0;
            for (int y = ry0;;) {
                draw(reinterpret_cast<std::uint16_t *>(c.dbuffer), c.sbuffer + header);
                if (++y == ry1) break;
                Advance(c);
            }
        };
        auto bit_lucent = [&]<int Pct>() {
            rows([&](auto *d, auto *s) {
                FastBlitTransLucentAlphaZRead16<Pct>(d, s, n, c.current_z, c.zb, c.ab, c.z_end, c.z_size,
                                                     c.a_end, c.a_size, xlat, c.aLUT, c.mask);
            });
        };
        auto rle_lucent = [&]<int Pct, bool Z, bool Alpha>() {
            rows([&](auto *d, auto *s) {
                if constexpr (Z && Alpha) {
                    FastRLEBlitTransLucentAlphaZRead16<Pct>(d, s, n, skip, c.current_z, c.zb, c.ab,
                        c.z_end, c.z_size, c.a_end, c.a_size, c.zs, xlat, c.aLUT, c.mask);
                } else if constexpr (Z) {
                    FastRLEBlitTransLucentZRead16<Pct>(d, s, n, skip, c.current_z, c.zb, c.z_end,
                                                       c.z_size, c.zs, xlat, c.mask);
                } else if constexpr (Alpha) {
                    FastRLEBlitTransLucentAlpha16<Pct>(d, s, n, skip, c.ab, c.a_end, c.a_size, xlat, c.aLUT, c.mask);
                } else {
                    FastRLEBlitTransLucent16<Pct>(d, s, n, skip, xlat, c.mask);
                }
            });
        };
        switch (c.op) {
        case BlitOp::BitPlainXlat:
            return rows([&](auto *d, auto *s) { FastBlitPlainXlat16(d, s, n, xlat); });
        case BlitOp::BitTransXlat:
            return rows([&](auto *d, auto *s) { FastBlitTransXlat16(d, s, n, xlat); });
        case BlitOp::BitTransDarken:
            return rows([&](auto *d, auto *s) { FastBlitTransDarken16(d, s, n, c.mask); });
        case BlitOp::BitTransXlatZRead:
            return rows([&](auto *d, auto *s) {
                FastBlitTransXlatZRead16(d, s, n, c.current_z, c.zb, c.z_end, c.z_size, xlat);
            });
        case BlitOp::BitTransDarkenZRead:
            return rows([&](auto *d, auto *s) {
                FastBlitTransDarkenZRead16(d, s, n, c.current_z, c.zb, c.z_end, c.z_size, c.mask);
            });
        case BlitOp::BitTransXlatAlphaZRead:
            if (c.tint == 0 && CpuHasAvx2()) {
                return rows([&](auto *d, auto *s) {
                    Avx2BitTransXlatAlphaZRead16(d, s, n, c.current_z, c.zb, c.ab, c.z_end, c.z_size,
                                                  c.a_end, c.a_size, xlat, c.aLUT);
                });
            }
            return rows([&](auto *d, auto *s) {
                FastBlitTransXlatAlphaZRead16(d, s, n, c.current_z, c.zb, c.ab, c.z_end, c.z_size,
                                              c.a_end, c.a_size, xlat, c.aLUT, c.tint);
            });
        case BlitOp::BitTransXlatAlphaZReadWrite:
            return rows([&](auto *d, auto *s) {
                FastBlitTransXlatAlphaZReadWrite16(d, s, n, c.current_z, c.zb, c.ab, c.z_end, c.z_size,
                                                   c.a_end, c.a_size, xlat, c.aLUT);
            });
        case BlitOp::BitTransLucent75AlphaZRead: return bit_lucent.operator()<75>();
        case BlitOp::BitTransLucent50AlphaZRead: return bit_lucent.operator()<50>();
        case BlitOp::BitTransLucent25AlphaZRead: return bit_lucent.operator()<25>();
        case BlitOp::RleTransXlat:
            return rows([&](auto *d, auto *s) { FastRLEBlitTransXlat16(d, s, n, skip, xlat); });
        case BlitOp::RleTransDarken:
            return rows([&](auto *d, auto *s) { FastRLEBlitTransDarken16(d, s, n, skip, c.mask); });
        case BlitOp::RleTransLucent75: return rle_lucent.operator()<75, false, false>();
        case BlitOp::RleTransLucent50: return rle_lucent.operator()<50, false, false>();
        case BlitOp::RleTransLucent25: return rle_lucent.operator()<25, false, false>();
        case BlitOp::RleTransXlatZRead:
            return rows([&](auto *d, auto *s) {
                FastRLEBlitTransXlatZRead16(d, s, n, skip, c.current_z, c.zb, c.z_end, c.z_size, c.zs, xlat);
            });
        case BlitOp::RleTransDarkenZRead:
            return rows([&](auto *d, auto *s) {
                FastRLEBlitTransDarkenZRead16(d, s, n, skip, c.current_z, c.zb, c.z_end, c.z_size, c.zs, c.mask);
            });
        case BlitOp::RleTransLucent75ZRead: return rle_lucent.operator()<75, true, false>();
        case BlitOp::RleTransLucent50ZRead: return rle_lucent.operator()<50, true, false>();
        case BlitOp::RleTransLucent25ZRead: return rle_lucent.operator()<25, true, false>();
        case BlitOp::RleTransXlatAlpha:
            return rows([&](auto *d, auto *s) {
                FastRLEBlitTransXlatAlpha16(d, s, n, skip, c.ab, c.a_end, c.a_size, xlat, c.aLUT);
            });
        case BlitOp::RleTransLucent75Alpha: return rle_lucent.operator()<75, false, true>();
        case BlitOp::RleTransLucent50Alpha: return rle_lucent.operator()<50, false, true>();
        case BlitOp::RleTransLucent25Alpha: return rle_lucent.operator()<25, false, true>();
        case BlitOp::RleTransXlatAlphaZRead:
            if (c.tint == 0 && CpuHasAvx2()) {
                return rows([&](auto *d, auto *s) {
                    Avx2RleTransXlatAlphaZRead16(d, s, n, skip, c.current_z, c.zb, c.ab, c.z_end, c.z_size,
                                                  c.a_end, c.a_size, c.zs, xlat, c.aLUT);
                });
            }
            return rows([&](auto *d, auto *s) {
                FastRLEBlitTransXlatAlphaZRead16(d, s, n, skip, c.current_z, c.zb, c.ab, c.z_end, c.z_size,
                                                 c.a_end, c.a_size, c.zs, xlat, c.aLUT, c.tint);
            });
        case BlitOp::RleTransXlatAlphaZReadWrite:
            return rows([&](auto *d, auto *s) {
                FastRLEBlitTransXlatAlphaZReadWrite16(d, s, n, skip, c.current_z, c.zb, c.ab, c.z_end, c.z_size,
                                                      c.a_end, c.a_size, c.zs, xlat, c.aLUT, c.tint);
            });
        case BlitOp::RleTransLucent75AlphaZRead: return rle_lucent.operator()<75, true, true>();
        case BlitOp::RleTransLucent50AlphaZRead: return rle_lucent.operator()<50, true, true>();
        case BlitOp::RleTransLucent25AlphaZRead: return rle_lucent.operator()<25, true, true>();
        }
    }

    template<class Parallel>
    void Flush(int workers, Parallel parallel) {
        if (cmds_.empty()) return;
        struct Reset {
            ParallelBlitQueue &queue;
            ~Reset() { queue.Clear(); }
        } reset{*this};
        constexpr int MaxBands = 64;
        int const span = max_y_ - min_y_;
        auto serial = [&] {
            for (auto const &cmd : cmds_) ExecuteCmdRange(cmd, 0, cmd.height);
        };
        if (cmds_.size() < 24 || workers <= 1 || span < 64 || cmds_.size() > UINT32_MAX / MaxBands
            || !IndependentDepthRows()) return serial();

        int const bands = std::min({MaxBands, std::max(1, span / 32)});
        std::array<int, MaxBands + 1> boundary{};
        for (int b = 0; b <= bands; ++b)
            boundary[b] = min_y_ + static_cast<int>(std::int64_t(span) * b / bands);
        auto band_for_row = [&](int y) {
            int b = std::clamp(static_cast<int>(std::int64_t(y - min_y_) * bands / span), 0, bands - 1);
            while (b > 0 && boundary[b] > y) --b;
            while (b + 1 < bands && boundary[b + 1] <= y) ++b;
            return b;
        };
        auto visit_overlaps = [&](auto visit) {
            for (std::uint32_t idx = 0; idx < cmds_.size(); ++idx) {
                auto const &cmd = cmds_[idx];
                int const b_first = band_for_row(cmd.y0);
                int const end = cmd.y0 + cmd.height;
                int const b_last = end <= boundary[b_first + 1] ? b_first : band_for_row(end - 1);
                for (int b = b_first; b <= b_last; ++b) visit(b, idx);
            }
        };

        std::array<std::uint32_t, MaxBands + 1> offsets{};
        visit_overlaps([&](int b, std::uint32_t) { ++offsets[b + 1]; });
        for (int b = 0; b < bands; ++b) offsets[b + 1] += offsets[b];
        if (band_cmds_.size() < offsets[bands]) {
            try {
                band_cmds_.resize(offsets[bands]);
            } catch (...) {
                return serial();
            }
        }
        auto cursor = offsets;
        visit_overlaps([&](int b, std::uint32_t idx) { band_cmds_[cursor[b]++] = idx; });

        parallel(bands, [&](int b0, int b1) {
            for (int b = b0; b < b1; ++b) {
                int const by0 = boundary[b], by1 = boundary[b + 1];
                for (auto i = offsets[b]; i < offsets[b + 1]; ++i) {
                    auto const &cmd = cmds_[band_cmds_[i]];
                    int const first = std::max(0, by0 - cmd.y0);
                    int const last = std::min(cmd.height, by1 - cmd.y0);
                    ExecuteCmdRange(cmd, first, last);
                }
            }
        });
    }
};

struct WakeParticle {
    std::int32_t x, y, z, spawn_frame;
};
static_assert(sizeof(WakeParticle) == 16);

inline bool WakePhaseDue(int frame, std::uint32_t unit_key, int eff_interval) noexcept {
    std::uint32_t const phase = (unit_key >> 4) * 2654435761u;
    return (static_cast<std::uint32_t>(frame) + phase) % static_cast<std::uint32_t>(std::max(1, eff_interval)) == 0u;
}

inline int WakeStageAt(int elapsed, int rate) noexcept {
    if (elapsed <= 1) return 0;
    return rate <= 1 ? elapsed - 1 : elapsed / rate;
}

inline int WakeDurationFrames(int end_frame, int rate) noexcept {
    if (end_frame <= 0) return 0;
    return rate <= 1 ? end_frame + 1 : end_frame * rate;
}

inline int WakeTranslucencyFlags(int stage, int end_frame, bool translucent, int translucency,
                                 bool allow_translucency) noexcept {
    int flags = 0x600 | 0x800 | 0x2000;
    if (allow_translucency) {
        if (translucent && end_frame > 0) {
            auto const scaled = std::int64_t(stage) * 5;
            if (scaled > std::int64_t(end_frame) * 3) flags |= 6;
            else if (scaled > std::int64_t(end_frame) * 2) flags |= 4;
            else if (scaled > end_frame) flags |= 2;
        } else if (translucency == 25) flags |= 2;
        else if (translucency == 50) flags |= 4;
        else if (translucency == 75) flags |= 6;
    }
    return flags;
}

inline bool WakeProjectToScreen(int x, int y, int z_px, int tac_x, int tac_y, int view_w, int view_h,
                                int &px, int &py) noexcept {
    if (view_w <= 0 || view_h <= 0) return false;
    px = static_cast<int>(((std::int64_t(x) - y) * 30) / 256 - tac_x);
    py = static_cast<int>(((std::int64_t(x) + y) * 15) / 256 - z_px - tac_y);
    return px >= -120 && px <= std::int64_t(view_w) + 120 && py >= -90 && py <= std::int64_t(view_h) + 90;
}

class FastWakePool {
    std::unique_ptr<WakeParticle[]> ring_;
    unsigned head_ = 0, count_ = 0;
    int last_frame_ = -1;

public:
    static constexpr unsigned Capacity = 16384u, Mask = Capacity - 1u;

    bool Empty() const noexcept { return count_ == 0; }
    unsigned Count() const noexcept { return count_; }
    int LastFrame() const noexcept { return last_frame_; }

    void Clear() noexcept {
        head_ = count_ = 0;
        last_frame_ = -1;
    }

    void Push(int x, int y, int z, int frame) noexcept {
        if (frame < last_frame_) Clear();
        if (!ring_) {
            ring_.reset(new (std::nothrow) WakeParticle[Capacity]);
            if (!ring_) return;
        }
        last_frame_ = frame;
        if (count_ == Capacity) {
            head_ = (head_ + 1u) & Mask;
            --count_;
        }
        ring_[(head_ + count_) & Mask] = {x, y, z, frame};
        ++count_;
    }

    void PruneExpired(int cur_frame, int duration_frames) noexcept {
        if (cur_frame < last_frame_ || duration_frames <= 0) {
            Clear();
            return;
        }
        last_frame_ = cur_frame;
        while (count_ && std::int64_t(cur_frame) - ring_[head_].spawn_frame >= duration_frames) {
            head_ = (head_ + 1u) & Mask;
            --count_;
        }
    }

    template<class Fn>
    void ForEach(Fn &&fn) const {
        auto const *ring = ring_.get();
        for (unsigned i = 0; i < count_; ++i) fn(ring[(head_ + i) & Mask]);
    }
};
static_assert(sizeof(FastWakePool) <= 32);

class FxOverdrawLimiter {
    struct Slot {
        std::uint32_t stamp;
        std::uintptr_t src, xlat;
        std::int16_t bx, by;
        std::uint16_t count;
    };
    std::array<Slot, 4096> slots_{};
    std::uint32_t stamp_ = 1;

public:
    void BeginFrame() {
        if (++stamp_ == 0) {
            slots_.fill({});
            stamp_ = 1;
        }
    }

    bool ShouldSkip(std::uintptr_t src, std::uintptr_t xlat, int px, int py, std::uint16_t max_layers = 6) {
        int const bx = px >> 2, by = py >> 2;
        if (bx < INT16_MIN || bx > INT16_MAX || by < INT16_MIN || by > INT16_MAX) return false;
        auto hash = static_cast<unsigned>(src) ^ std::rotl(static_cast<unsigned>(xlat), 13);
        hash = (hash ^ static_cast<unsigned>(bx)) * 16777619u;
        hash = (hash ^ static_cast<unsigned>(by)) * 16777619u;
        hash ^= hash >> 16;
        for (unsigned probe = 0; probe < 4; ++probe) {
            auto &slot = slots_[(hash + probe) & 4095u];
            if (slot.stamp != stamp_) {
                slot = {stamp_, src, xlat, static_cast<std::int16_t>(bx), static_cast<std::int16_t>(by), 0};
            } else if (slot.src != src || slot.xlat != xlat || slot.bx != bx || slot.by != by) {
                continue;
            }
            if (slot.count >= max_layers) return true;
            ++slot.count;
            return false;
        }
        return false;
    }
};

inline constexpr signed char cell_shadow_lut[256] = {
    -1, 33,  2,  2, 34, 37,  2,  2,  4, 26,  6,  6,  4, 26,  6,  6,
    35, 45, 17, 17, 38, 41, 17, 17,  4, 26,  6,  6,  4, 26,  6,  6,
     8, 21, 10, 10, 27, 31, 10, 10, 12, 23, 14, 14, 12, 23, 14, 14,
     8, 21, 10, 10, 27, 31, 10, 10, 12, 23, 14, 14, 12, 23, 14, 14,
    32, 36, 25, 25, 44, 40, 25, 25, 19, 30, 20, 20, 19, 30, 20, 20,
    39, 43, 29, 29, 42, 46, 29, 29, 19, 30, 20, 20, 19, 30, 20, 20,
     8, 21, 10, 10, 27, 31, 10, 10, 12, 23, 14, 14, 12, 23, 14, 14,
     8, 21, 10, 10, 27, 31, 10, 10, 12, 23, 14, 14, 12, 23, 14, 14,
     1,  1,  3,  3, 16, 16,  3,  3,  5,  5,  7,  7,  5,  5,  7,  7,
    24, 24, 18, 18, 28, 28, 18, 18,  5,  5,  7,  7,  5,  5,  7,  7,
     9,  9, 11, 11, 22, 22, 11, 11, 13, 13, -2, -2, 13, 13, -2, -2,
     9,  9, 11, 11, 22, 22, 11, 11, 13, 13, -2, -2, 13, 13, -2, -2,
     1,  1,  3,  3, 16, 16,  3,  3,  5,  5,  7,  7,  5,  5,  7,  7,
    24, 24, 18, 18, 28, 28, 18, 18,  5,  5,  7,  7,  5,  5,  7,  7,
     9,  9, 11, 11, 22, 22, 11, 11, 13, 13, -2, -2, 13, 13, -2, -2,
     9,  9, 11, 11, 22, 22, 11, 11, 13, 13, -2, -2, 13, 13, -2, -2
};

inline int EvalCellShadowFromMask(bool visible, bool mapped, unsigned unmapped_neighbor_mask) {
    if (!mapped) return visible ? -1 : -2;
    return static_cast<int>(cell_shadow_lut[unmapped_neighbor_mask & 0xFFu]);
}

// Add the clamped ramp height to the cell base before truncating toward zero.
inline int EvalCellHeight(int cell_height, unsigned ramp, int rx, int ry, int level_height) noexcept {
    int const base = cell_height * level_height;
    if (ramp == 0u || ramp > 20u) return base;

    struct RampControl {
        int xc, yc;
        double base_m, max_m, extra_m;
    };
    static constexpr RampControl _ramp_control[20] = {
        {1, 0, 0, 1, 0},  {0, 1, 0, 1, 0},  {-1, 0, 1, 1, 0},  {0, -1, 1, 1, 0},
        {1, 1, -1, 1, 0}, {-1, 1, 0, 1, 0}, {-1, -1, 1, 1, 0}, {1, -1, 0, 1, 0},
        {1, 1, 0, 1, 0},  {-1, 1, 0, 1, 0}, {-1, -1, 2, 1, 0}, {1, -1, 1, 1, 0},
        {1, 1, 0, 2, 0},  {-1, 1, 1, 2, 0}, {-1, -1, 2, 2, 0}, {1, -1, 1, 2, 0},
        {0, 0, 0, 0.5, 0.5}, {0, 0, 1, 0.5, -0.5}, {0, 0, 0, 0.5, 0.5}, {0, 0, 1, 0.5, -0.5}
    };
    auto const &rc = _ramp_control[ramp - 1u];
    double const lh = static_cast<double>(level_height), slope = lh * (1.0 / 256.0);
    double rh = (rx & 255) * rc.xc * slope + (ry & 255) * rc.yc * slope + rc.base_m * lh + rc.extra_m * lh;
    double const max_h = rc.max_m * lh;
    if (rh < 0.0) rh = 0.0;
    else if (rh > max_h) rh = max_h;
    return static_cast<int>(static_cast<double>(base) + rh);
}

struct LocalRadarBounds {
    int min_s_base, max_s_base, min_d, max_d;
};

inline LocalRadarBounds MakeLocalRadarBounds(int play_w, int local_x, int local_y, int local_w, int local_h) {
    return {play_w + 2 * local_y, play_w + 2 * (local_y + local_h) + 2,
            2 * local_x - play_w, 2 * (local_x + local_w) - play_w};
}

inline bool InLocalRadarFlat(const LocalRadarBounds &b, int x, int y, int height) {
    int const s = x + y, d = x - y;
    return s > b.min_s_base + height && s <= b.max_s_base + height && d < b.max_d && d > b.min_d;
}

class RadarDirtyDeduper {
    std::vector<std::uint16_t> stamps_;
    std::uint16_t gen_ = 1;
    int last_count_ = 0;
    std::uintptr_t last_radar_ = 0;

    static int Index(std::uint32_t cell) {
        auto const cx = static_cast<std::int16_t>(cell & 0xFFFFu);
        auto const cy = static_cast<std::int16_t>(cell >> 16);
        if (static_cast<unsigned>(cx) >= 512u || static_cast<unsigned>(cy) >= 512u) return -1;
        return (int(cy) << 9) | int(cx);
    }

public:
    int TryAdd(std::uintptr_t radar, std::uint32_t *vec, int &count, int cap, std::uint32_t packed_cell) {
        int const idx = Index(packed_cell);
        if (idx < 0) return -1;
        if (!vec || count < 0 || count > cap) {
            last_count_ = INT32_MAX;
            return -1;
        }
        if (stamps_.empty()) {
            try {
                stamps_.resize(512u * 512u);
            } catch (...) {
                return -1;
            }
        }
        if (radar != last_radar_ || count == 0 || count < last_count_) {
            if (++gen_ == 0) {
                std::fill(stamps_.begin(), stamps_.end(), std::uint16_t(0));
                gen_ = 1;
            }
            last_radar_ = radar;
            last_count_ = 0;
        }
        for (; last_count_ < count; ++last_count_) {
            int const prior = Index(vec[last_count_]);
            if (prior >= 0) stamps_[prior] = gen_;
        }
        if (stamps_[idx] == gen_) return 1;
        if (count == cap) {
            last_count_ = INT32_MAX;
            return -1;
        }
        vec[count++] = packed_cell;
        stamps_[idx] = gen_;
        last_count_ = count;
        return 2;
    }
};

struct ChannelShifts {
    int r_right, r_left, g_right, g_left, b_right, b_left;
};

struct RingBuf16 {
    std::uintptr_t start, end;
    std::size_t size;
    int width, offset, bounds_y, scroll;

    bool Valid() const {
        return start && start < end && end - start == size && width > 0
            && size >= static_cast<std::size_t>(width) * 2u;
    }

    std::uintptr_t WrapOverflow(std::uintptr_t p) const {
        if (p >= end) p -= size;
        return p;
    }

    std::uintptr_t WrapUnderflow(std::uintptr_t p) const {
        if (p < start) p += size;
        return p;
    }

    std::uint16_t *OffsetAt(int x, int y) const {
        auto const py = static_cast<std::int64_t>(y) - bounds_y;
        if (!Valid() || py < 0 || x < 0 || x >= width) return nullptr;
        auto const bytes = (static_cast<std::uint64_t>(py) * width + x) * 2u;
        if (bytes >= size) return nullptr;
        auto const addr = WrapOverflow(start + static_cast<std::uintptr_t>(bytes) + offset);
        if (addr < start || addr >= end) return nullptr;
        return reinterpret_cast<std::uint16_t *>(addr);
    }
};

inline int ComputeCode(double x, double y, const BoxRect &r) {
    int code = 0;
    if (x < r.x) code |= 1;
    if (x >= double(r.x) + r.width) code |= 2;
    if (y < r.y) code |= 4;
    if (y >= double(r.y) + r.height) code |= 8;
    return code;
}

inline bool ClipLineToRect(int &x0_out, int &y0_out, int &x1_out, int &y1_out, const BoxRect &rect) {
    if (!rect.Valid()) return false;
    double x0 = x0_out, y0 = y0_out, x1 = x1_out, y1 = y1_out;
    int code0 = ComputeCode(x0, y0, rect), code1 = ComputeCode(x1, y1, rect);
    if ((code0 | code1) == 0) return true;
    if ((code0 & code1) != 0) return false;

    double const slope_y = y1 != y0 ? (x1 - x0) / (y1 - y0) : 0.0;
    double const slope_x = x1 != x0 ? (y1 - y0) / (x1 - x0) : 0.0;
    for (int i = 0; i < 16; ++i) {
        int const code = code0 ? code0 : code1;
        double x, y;
        if (code & 4) {
            y = rect.y;
            x = x0 + (y - y0) * slope_y;
        } else if (code & 8) {
            y = double(rect.y) + rect.height - 1;
            x = x0 + (y - y0) * slope_y;
        } else if (code & 2) {
            x = double(rect.x) + rect.width - 1;
            y = y0 + (x - x0) * slope_x;
        } else {
            x = rect.x;
            y = y0 + (x - x0) * slope_x;
        }
        if (code0) {
            x0 = x;
            y0 = y;
            code0 = ComputeCode(x, y, rect);
        } else {
            x1 = x;
            y1 = y;
            code1 = ComputeCode(x, y, rect);
        }
        if ((code0 | code1) == 0) {
            x0_out = static_cast<int>(x0);
            y0_out = static_cast<int>(y0);
            x1_out = static_cast<int>(x1);
            y1_out = static_cast<int>(y1);
            return true;
        }
        if ((code0 & code1) != 0) return false;
    }
    return false;
}

inline bool ClipRGBLineWithDepth(int &sx, int &sy, int &ex, int &ey, int &start_depth, int &end_depth,
                                 const BoxRect &clipped) {
    sx += clipped.x;
    sy += clipped.y;
    ex += clipped.x;
    ey += clipped.y;
    if (sx > ex) {
        std::swap(sx, ex);
        std::swap(sy, ey);
        std::swap(start_depth, end_depth);
    }
    int const px = sx, py = sy, ux = ex, uy = ey, z1 = start_depth, z2 = end_depth;
    if (!ClipLineToRect(sx, sy, ex, ey, clipped)) return false;
    if (sx == px && sy == py && ex == ux && ey == uy) return true;

    // Both depths use truncated distances measured from the opposite original endpoint.
    auto distance = [](int x0, int y0, int x1, int y1) {
        double const dx = double(x0) - x1, dy = double(y0) - y1;
        return static_cast<int>(std::sqrt(dy * dy + dx * dx));
    };
    int const full = distance(px, py, ux, uy);
    if (full > 0) {
        auto amount = [&](int length) {
            return std::abs(static_cast<int>(double(length) / double(full) * double(z1 - z2)));
        };
        if (ex != ux || ey != uy) {
            int const amt = amount(distance(px, py, ex, ey));
            end_depth = z1 < z2 ? z1 + amt : z1 - amt;
        }
        if (sx != px || sy != py) {
            int const amt = amount(distance(sx, sy, ux, uy));
            start_depth = z2 > z1 ? z2 - amt : z2 + amt;
        }
    }
    return true;
}

inline std::uint16_t BrightenPixel16(std::uint16_t pixel, int red_add, int green_add, int blue_add,
                                     const ChannelShifts &sh) {
    int red = ((pixel >> sh.r_right) << sh.r_left) & 0xFF;
    int green = ((pixel >> sh.g_right) << sh.g_left) & 0xFF;
    int blue = ((pixel >> sh.b_right) << sh.b_left) & 0xFF;
    red += red_add;
    green += green_add;
    blue += blue_add;

    int excess = 0, full = 0;
    if (red >= 255) {
        full = 1;
        excess = red - 255;
    }
    if (green >= 255) {
        ++full;
        excess += green - 255;
    }
    if (blue >= 255) {
        ++full;
        excess += blue - 255;
    }
    if (full != 0 && full < 3) {
        if (full == 1) excess >>= 1;
        if (red < 255) red += excess;
        if (green < 255) green += excess;
        if (blue < 255) blue += excess;
    }
    if (blue > 255) blue = 255;
    if (green > 255) green = 255;
    if (red > 255) red = 255;
    return static_cast<std::uint16_t>(((red >> sh.r_left) << sh.r_right)
        | ((green >> sh.g_left) << sh.g_right) | ((blue >> sh.b_left) << sh.b_right));
}

inline bool FastDrawRGBMultiplyingLine16(unsigned char *base, int width, int height, int pitch,
                                         const BoxRect &cliprect, int sx, int sy, int ex, int ey,
                                         const unsigned char *color, float intensity, int zstart, int zend,
                                         const RingBuf16 &zring, const RingBuf16 &aring,
                                         const ChannelShifts &sh, bool &drew) {
    drew = false;
    if (!base || !color || width <= 0 || height <= 0 || pitch / 2 < width
        || (reinterpret_cast<std::uintptr_t>(base) & 1u) || (pitch & 1)
        || std::uint64_t(pitch) * height > UINTPTR_MAX - reinterpret_cast<std::uintptr_t>(base)
        || !std::isfinite(intensity) || intensity < 0.0f || intensity > (INT32_MAX / UINT16_MAX) / 255.0f)
        return false;
    auto valid_shifts = [](int right, int left) {
        return right >= 0 && right <= 15 && left >= 0 && left <= 8;
    };
    if (!valid_shifts(sh.r_right, sh.r_left) || !valid_shifts(sh.g_right, sh.g_left)
        || !valid_shifts(sh.b_right, sh.b_left)) return false;
    auto valid_ring = [](const RingBuf16 &ring) {
        auto const row_bytes = std::size_t(ring.width) * 2u;
        return ring.Valid() && !(ring.start & 1u) && !(ring.end & 1u) && !(ring.offset & 1)
            && ring.start >= row_bytes && UINTPTR_MAX - ring.end >= row_bytes;
    };
    if (!valid_ring(zring) || !valid_ring(aring) || aring.width != zring.width) return false;

    int const r = static_cast<int>(color[0] * intensity);
    int const g = static_cast<int>(color[1] * intensity);
    int const b = static_cast<int>(color[2] * intensity);
    if (r < 8 && g < 8 && b < 8) return true;

    if (!cliprect.Valid()) return true;
    if (cliprect.x == INT32_MIN || cliprect.y == INT32_MIN
        || std::int64_t(cliprect.x) + cliprect.width > INT32_MAX
        || std::int64_t(cliprect.y) + cliprect.height > INT32_MAX) return false;
    BoxRect const clipped = IntersectRect({0, 0, width, height}, cliprect);
    if (!clipped.Valid()) return true;
    auto safe_coord = [](int v) { return v >= -INT32_MAX / 4 && v <= INT32_MAX / 4; };
    if (!safe_coord(sx) || !safe_coord(sy) || !safe_coord(ex) || !safe_coord(ey)
        || clipped.x > INT32_MAX / 2 || clipped.y > INT32_MAX / 2
        || std::abs(std::int64_t(zend) - zstart) > INT32_MAX / 2) return false;
    if (!ClipRGBLineWithDepth(sx, sy, ex, ey, zstart, zend, clipped)) return true;

    auto *zb = zring.OffsetAt(sx, sy);
    auto *ab = aring.OffsetAt(sx, sy);
    if (!zb || !ab) return false;
    auto *buffer = base + std::size_t(sy) * pitch + std::size_t(sx) * 2u;
    int const dx = ex - sx, dy = ey - sy, dz = zend - zstart;
    int row_pitch = pitch, zwidth = zring.width, zwrap = -1;
    if (dy < 0) {
        row_pitch = -row_pitch;
        zwidth = -zwidth;
        zwrap = 1;
    }
    int const zstep = dz < 0 ? -1 : 1, abs_dy = std::abs(dy), abs_dz = std::abs(dz);
    int const dx2 = 2 * dx, dy2 = 2 * abs_dy, dz2 = 2 * abs_dz;
    auto z = static_cast<std::uint16_t>(std::int64_t(zstart)
        + static_cast<short>(std::int64_t(zring.bounds_y) + zring.scroll) - sy - clipped.y);

    auto wrap_y = [zwidth](std::uint16_t *&p, const RingBuf16 &ring) {
        auto const next = reinterpret_cast<std::uintptr_t>(p) + static_cast<std::uintptr_t>(zwidth) * 2u;
        p = reinterpret_cast<std::uint16_t *>(zwidth > 0 ? ring.WrapOverflow(next) : ring.WrapUnderflow(next));
    };
    // Alpha stays in the starting column as depth advances horizontally.
    auto step_x = [&] {
        zb = reinterpret_cast<std::uint16_t *>(zring.WrapOverflow(reinterpret_cast<std::uintptr_t>(zb) + 2u));
    };
    auto plot = [&](std::uint16_t *dst) {
        int const alpha = *ab;
        if (z < *zb && alpha != 0)
            *dst = BrightenPixel16(*dst, (alpha * r) >> 7, (alpha * g) >> 7, (alpha * b) >> 7, sh);
    };

    if (abs_dz > dx && abs_dz > abs_dy) {
        int xdelta = dy2 - abs_dz;
        int ydelta = dx2 - abs_dz;
        int offset = 0;
        for (int i = abs_dz; i != 0; --i) {
            plot(reinterpret_cast<std::uint16_t *>(buffer + offset));
            if (xdelta > 0) {
                buffer += row_pitch;
                xdelta -= dz2;
                wrap_y(zb, zring);
                wrap_y(ab, aring);
                z += zwrap;
            }
            if (ydelta > 0) {
                step_x();
                offset += 2;
                ydelta -= dz2;
            }
            z += zstep;
            ydelta += dx2;
            xdelta += dy2;
        }
    } else if (dx > abs_dy) {
        int ydelta = dy2 - dx;
        int zdelta = dz2 - dx;
        for (int i = 0; i < dx; ++i) {
            plot(reinterpret_cast<std::uint16_t *>(buffer) + i);
            if (ydelta > 0) {
                buffer += row_pitch;
                ydelta -= dx2;
                wrap_y(zb, zring);
                wrap_y(ab, aring);
                z += zwrap;
            }
            if (zdelta > 0) {
                z += zstep;
                zdelta -= dx2;
            }
            step_x();
            ydelta += dy2;
            zdelta += dz2;
        }
    } else {
        int xdelta = dx2 - abs_dy;
        int zdelta = dz2 - abs_dy;
        int offset = 0;
        for (int i = abs_dy; i != 0; --i) {
            plot(reinterpret_cast<std::uint16_t *>(buffer + offset));
            if (xdelta > 0) {
                step_x();
                offset += 2;
                xdelta -= dy2;
            }
            if (zdelta > 0) {
                z += zstep;
                zdelta -= dy2;
            }
            xdelta += dx2;
            zdelta += dz2;
            buffer += row_pitch;
            wrap_y(zb, zring);
            wrap_y(ab, aring);
            z += zwrap;
        }
    }
    drew = true;
    return true;
}

class BulletVoxelCache {
public:
    struct Key {
        std::uintptr_t voxlib, motlib;
        int frame;
        std::uint32_t matrix_words[12], light_words[3], cam_hash;
        bool operator==(const Key &) const = default;
    };
    struct Entry {
        int point_x, point_y, width, height;
        std::vector<unsigned char> pixels;
    };

private:
    struct Slot {
        Key key;
        std::uint64_t epoch;
        Entry entry;
    };
    static constexpr unsigned Slots = 2048;
    std::array<Slot, Slots> slots_{};
    std::uint64_t epoch_ = 1, external_ = 0;

    static unsigned Index(const Key &key) {
        auto hash = static_cast<unsigned>(key.voxlib) ^ std::rotl(static_cast<unsigned>(key.motlib), 13);
        auto mix = [&](std::uint32_t word) { hash = std::rotl(hash ^ word, 7) * 16777619u; };
        mix(static_cast<unsigned>(key.frame));
        for (auto word : key.matrix_words) mix(word);
        for (auto word : key.light_words) mix(word);
        mix(key.cam_hash);
        return (hash ^ (hash >> 16)) & (Slots - 1u);
    }

public:
    void SyncEpoch(std::uint64_t external_epoch) {
        if (external_epoch != external_) {
            external_ = external_epoch;
            ++epoch_;
        }
    }

    const Entry *Find(const Key &key) const {
        const auto &slot = slots_[Index(key)];
        return slot.epoch == epoch_ && slot.key == key ? &slot.entry : nullptr;
    }

    bool Store(const Key &key, int point_x, int point_y, const unsigned char *surf_buf,
               int surf_w, int surf_h, int bx, int by, int bw, int bh) {
        if (!surf_buf || surf_w <= 0 || surf_h <= 0 || bx < 0 || by < 0 || bw <= 0 || bh <= 0
            || bw > surf_w - bx || bh > surf_h - by || std::uint64_t(bw) * bh > 65536u
            || std::uint64_t(surf_w) * surf_h > UINTPTR_MAX - reinterpret_cast<std::uintptr_t>(surf_buf)) {
            return false;
        }
        auto &slot = slots_[Index(key)];
        auto &entry = slot.entry;
        try {
            entry.pixels.resize(static_cast<std::size_t>(bw) * bh);
        } catch (...) {
            return false;
        }
        for (int y = 0; y < bh; ++y) {
            std::memcpy(entry.pixels.data() + y * bw,
                        surf_buf + static_cast<std::size_t>(by + y) * surf_w + bx, bw);
        }
        entry.point_x = point_x;
        entry.point_y = point_y;
        entry.width = bw;
        entry.height = bh;
        slot.key = key;
        slot.epoch = epoch_;
        return true;
    }
};

struct IonSpan { std::uint16_t y, x0, x1; };

class IonBlastSpanCache {
    struct Frame {
        const signed char *source;
        std::vector<IonSpan> spans;
    };
    std::array<Frame, 80> frames_{};

public:
    const std::vector<IonSpan> &SpansFor(int lifetime, const signed char *src) {
        static const std::vector<IonSpan> empty;
        if (!src || static_cast<unsigned>(lifetime) >= frames_.size()) return empty;
        auto &frame = frames_[lifetime];
        if (frame.source == src) return frame.spans;
        frame.source = nullptr;
        frame.spans.clear();
        for (std::uint16_t y = 0; y < 256; ++y) {
            const auto *row = src + y * 512;
            std::uint16_t x = 0;
            while (x < 512) {
                while (x < 512 && row[x] <= 0) ++x;
                auto const start = x;
                while (x < 512 && row[x] > 0) ++x;
                if (start < x) frame.spans.push_back({y, start, x});
            }
        }
        frame.source = src;
        return frame.spans;
    }
};

class IonBlastDedupSet {
    struct Slot { unsigned stamp; int life, x, y; };
    std::array<Slot, 256> slots_{};
    unsigned stamp_ = 1;

public:
    void BeginFrame() {
        if (++stamp_ == 0) {
            slots_.fill({});
            stamp_ = 1;
        }
    }

    bool SeenOrInsert(int lifetime, int px, int py) {
        int const x = px >> 4, y = py >> 4;
        unsigned const h = unsigned(x) * 73u ^ unsigned(y) * 151u ^ unsigned(lifetime) * 37u;
        for (unsigned i = 0; i < slots_.size(); ++i) {
            auto &slot = slots_[(h + i) & 255u];
            if (slot.stamp != stamp_) {
                slot = {stamp_, lifetime, x, y};
                return false;
            }
            if (slot.life == lifetime && slot.x == x && slot.y == y) return true;
        }
        return false;
    }
};

inline void Sse2CopyKey0_8_Span(std::uint8_t *dst, const std::uint8_t *src, int length) noexcept {
    int i = 0;
    for (; length - i >= 16; i += 16) {
        __m128i const v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        __m128i const zmask = _mm_cmpeq_epi8(v, _mm_setzero_si128());
        int const zbits = _mm_movemask_epi8(zmask);
        if (zbits == 0xFFFF) continue;
        auto *d = reinterpret_cast<__m128i *>(dst + i);
        if (!zbits) _mm_storeu_si128(d, v);
        else _mm_storeu_si128(d, blit_detail::Select8(zmask, _mm_loadu_si128(d), v));
    }
    for (; i < length; ++i) {
        if (src[i]) dst[i] = src[i];
    }
}

// Decoded 8-bit RLE voxel poses are invalidated by epoch changes or arena rollback.
class VoxelPoseCache {
    static constexpr unsigned Ways = 4, Sets = 2048;

    struct Pose {
        const unsigned char *packed = nullptr;
        const unsigned char *translator = nullptr;
        int width = 0, height = 0;
        int min_x = 0, min_y = 0, max_x = 0, max_y = 0;
        std::uint64_t epoch = 0;
        std::uint64_t pinned_pass = 0;
        std::vector<unsigned char> decoded;
        std::vector<std::uint16_t> row_x0, row_x1;
    };
    struct TranslatorInfo {
        const unsigned char *translator = nullptr;
        bool zero_free = false;
    };
    std::vector<std::array<Pose, Ways>> sets_;
    std::vector<std::uint8_t> next_way_;
    Pose scratch_pose_;
    std::uint64_t active_pin_pass_ = 0;
    std::array<TranslatorInfo, 16> translators_{};
    unsigned next_translator_ = 0;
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
        translators_.fill({});
        next_translator_ = 0;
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
        if (invalidate) Reset();
        last_buf_ = buf;
        last_cur_ = cur;
    }

private:
    bool TranslatorZeroFree(const unsigned char *translator) noexcept {
        for (auto const &entry : translators_) {
            if (entry.translator == translator) return entry.zero_free;
            if (!entry.translator) break;
        }
        auto &entry = translators_[next_translator_];
        next_translator_ = (next_translator_ + 1u) & 15u;
        entry = {translator, false};
        for (int i = 1; i < 256; ++i) {
            if (translator[i] == 0) return false;
        }
        entry.zero_free = true;
        return true;
    }

    const Pose *DecodePose(const unsigned char *packed, const unsigned char *arena_end, int width, int height,
                           const unsigned char *remap_on_decode, std::uint64_t pin_pass, bool pinned_active) {
        if (!packed || width <= 0 || height <= 0 || std::uint64_t(width) * height > 65536u) return nullptr;
        if (arena_end && packed >= arena_end) return nullptr;
        if (sets_.empty() || next_way_.empty()) {
            try {
                sets_.resize(Sets);
                next_way_.resize(Sets);
            } catch (...) {
                return nullptr;
            }
        }
        auto const key = reinterpret_cast<std::uintptr_t>(packed);
        auto const palette = reinterpret_cast<std::uintptr_t>(remap_on_decode);
        auto const hash = (key >> 4) ^ (key >> 14) ^ (palette >> 8) ^ (palette >> 19);
        auto const set = hash & (Sets - 1u);
        auto &ways = sets_[set];
        auto use_way = [&](unsigned i) {
            auto &pose = ways[i];
            if (pin_pass != 0) {
                pose.pinned_pass = pin_pass;
                active_pin_pass_ = pin_pass;
            }
            next_way_[set] = static_cast<std::uint8_t>((i + 1u) & (Ways - 1u));
            return &pose;
        };
        for (unsigned i = 0; i < Ways; ++i) {
            auto const &pose = ways[i];
            if (pose.epoch == generation_ && pose.packed == packed && pose.translator == remap_on_decode
                && pose.width == width && pose.height == height && !pose.decoded.empty()) return use_way(i);
        }

        unsigned way = Ways;
        for (unsigned offset = 0; offset < Ways; ++offset) {
            unsigned const i = (next_way_[set] + offset) & (Ways - 1u);
            auto const &candidate = ways[i];
            // Queued pixels remain live across arena resets.
            if (pinned_active && active_pin_pass_ != 0 && candidate.pinned_pass == active_pin_pass_) continue;
            if (candidate.epoch != generation_ || candidate.decoded.empty()) {
                way = i;
                break;
            }
            if (way == Ways) way = i;
        }
        if (way == Ways && pin_pass != 0) return nullptr;
        Pose &pose = way == Ways ? scratch_pose_ : ways[way];
        pose.pinned_pass = 0;

        auto fail = [&pose]() -> const Pose * {
            pose.packed = nullptr;
            pose.decoded.clear();
            pose.row_x0.clear();
            pose.row_x1.clear();
            return nullptr;
        };
        try {
            pose.decoded.assign(std::size_t(width) * height, 0);
            pose.row_x0.resize(height);
            pose.row_x1.resize(height);
        } catch (...) {
            return fail();
        }
        pose.min_x = width;
        pose.min_y = height;
        pose.max_x = pose.max_y = 0;
        unsigned char *out = pose.decoded.data();
        const unsigned char *row = packed;
        for (int y = 0; y < height; ++y) {
            if (arena_end && static_cast<std::size_t>(arena_end - row) < sizeof(std::uint16_t)) return fail();
            int const bytes = RowBytes(row);
            if (bytes < static_cast<int>(sizeof(std::uint16_t)) || (arena_end && arena_end - row < bytes))
                return fail();
            const unsigned char *in = row + sizeof(std::uint16_t);
            const unsigned char *end = row + bytes;
            int x0 = width, x1 = 0;
            for (int x = 0; x < width;) {
                if (in == end) return fail();
                unsigned char const val = *in++;
                if (val) {
                    if (x1 == 0) x0 = x;
                    out[x++] = remap_on_decode ? remap_on_decode[val] : val;
                    x1 = x;
                } else {
                    if (in == end || *in == 0) return fail();
                    x += std::min<int>(*in++, width - x);
                }
            }
            if (x0 < x1) {
                pose.min_x = std::min(pose.min_x, x0);
                pose.min_y = std::min(pose.min_y, y);
                pose.max_x = std::max(pose.max_x, x1);
                pose.max_y = y + 1;
            }
            pose.row_x0[y] = static_cast<std::uint16_t>(x0);
            pose.row_x1[y] = static_cast<std::uint16_t>(x1);
            out += width;
            row = end;
        }
        pose.packed = packed;
        pose.translator = remap_on_decode;
        pose.width = width;
        pose.height = height;
        pose.epoch = generation_;
        return way == Ways ? &pose : use_way(way);
    }

    static bool ValidBlit(int dest_w, int dest_h, const BoxRect &clip, const BoxRect &destination,
                          const unsigned char *packed, const unsigned char *translator) noexcept {
        if (!translator || !packed || dest_w <= 0 || dest_h <= 0) return false;
        if (clip.x < 0 || clip.y < 0 || !clip.Valid()
            || clip.width > dest_w - clip.x || clip.height > dest_h - clip.y) return false;
        return destination.Valid() && std::uint64_t(destination.width) * destination.height <= 65536u
            && destination.x >= -1048576 && destination.x <= 1048576
            && destination.y >= -1048576 && destination.y <= 1048576;
    }

    bool AcquireClipped(const BoxRect &clip, const BoxRect &destination, const unsigned char *packed,
                        const unsigned char *arena_end, const unsigned char *remap, std::uint64_t pin_pass,
                        bool pinned_active, bool need_bounds, VoxelPoseView &out) {
        BoxRect draw = destination;
        BoxRect const bounds{0, 0, destination.width, destination.height};
        BoxRect source = bounds;
        if (!BlitClip(draw, clip, source, bounds)) return true;
        auto const *pose = DecodePose(packed, arena_end, bounds.width, bounds.height, remap, pin_pass, pinned_active);
        if (!pose) return false;
        if (!pose->max_y) return true;
        // Only a 65536x1 pose can wrap a nonempty exclusive end to zero.
        int const end_high = pose->max_x == 65536 ? 65536 : 0;
        out = {pose->decoded.data(), bounds.width, pose->row_x0.data(), pose->row_x1.data(),
               end_high, clip, draw, source, {}};
        if (!need_bounds) return true;
        if (source == bounds) {
            out.drawn_box = {clip.x + draw.x + pose->min_x, clip.y + draw.y + pose->min_y,
                             pose->max_x - pose->min_x, pose->max_y - pose->min_y};
            return true;
        }
        int min_x = source.x + source.width, max_x = source.x;
        int min_y = source.height, max_y = 0;
        for (int y = 0; y < source.height; ++y) {
            int const sy = source.y + y;
            auto [x0, x1] = out.RowSpan(sy);
            if (x0 >= x1) continue;
            if (source.width != bounds.width) {
                auto const *row = out.decoded + std::size_t(sy) * bounds.width;
                while (x0 < x1 && !row[x0]) ++x0;
                while (x0 < x1 && !row[x1 - 1]) --x1;
                if (x0 == x1) continue;
            }
            min_x = std::min(min_x, x0);
            max_x = std::max(max_x, x1);
            min_y = std::min(min_y, y);
            max_y = y + 1;
        }
        if (min_x >= max_x || min_y >= max_y) out = {};
        else out.drawn_box = {clip.x + draw.x + (min_x - source.x), clip.y + draw.y + min_y,
                              max_x - min_x, max_y - min_y};
        return true;
    }

public:
    const unsigned char *Decode(const unsigned char *packed, const unsigned char *arena_end, int width, int height) {
        auto const *pose = DecodePose(packed, arena_end, width, height, nullptr, 0, false);
        return pose ? pose->decoded.data() : nullptr;
    }

    bool TryAcquireRemapped(int dest_w, int dest_h, const BoxRect &clip, const BoxRect &destination,
                            const unsigned char *packed, const unsigned char *arena_end,
                            const unsigned char *translator, std::uint64_t pass_id, bool pinned_active,
                            VoxelPoseView &out) {
        out = {};
        if (!pass_id || !ValidBlit(dest_w, dest_h, clip, destination, packed, translator)
            || !TranslatorZeroFree(translator)) return false;
        return AcquireClipped(clip, destination, packed, arena_end, translator, pass_id, pinned_active, true, out);
    }

    bool TryBlit(unsigned char *dest_base, int dest_w, int dest_h, int dest_stride,
                 const BoxRect &clip, const BoxRect &destination,
                 const unsigned char *packed, const unsigned char *arena_end,
                 const unsigned char *translator, bool pinned_active, BoxRect *out_drawn = nullptr) {
        if (out_drawn) *out_drawn = {};
        if (!dest_base || dest_stride < dest_w || !ValidBlit(dest_w, dest_h, clip, destination, packed, translator))
            return false;
        bool const zero_free = TranslatorZeroFree(translator);
        VoxelPoseView view;
        if (!AcquireClipped(clip, destination, packed, arena_end, zero_free ? translator : nullptr,
                            0, pinned_active, out_drawn != nullptr, view)) return false;
        if (out_drawn) *out_drawn = view.drawn_box;
        BlitView(dest_base, dest_stride, view, zero_free ? nullptr : translator);
        return true;
    }

    static void BlitView(unsigned char *dest_base, int dest_stride, const VoxelPoseView &view,
                         const unsigned char *translator = nullptr) noexcept {
        if (!view.decoded) return;
        auto const &source = view.source;
        auto *const first_row = dest_base + std::size_t(view.clip.y + view.draw.y) * dest_stride
            + (view.clip.x + view.draw.x);
        bool const avx2 = CpuHasAvx2();
        if (!translator && avx2) {
            Avx2CopyKey0_8_Rect(first_row, dest_stride, view.decoded, view.src_width, view.row_x0, view.row_x1,
                                source.x, source.y, source.width, source.height, view.end_high);
            return;
        }
        for (int y = 0; y < source.height; ++y) {
            int const sy = source.y + y;
            auto const [x0, x1] = view.RowSpan(sy);
            if (x0 >= x1) continue;

            int const span_len = x1 - x0;
            auto *out = first_row + std::size_t(y) * dest_stride;
            auto *__restrict dst_row = out + (x0 - source.x);
            auto const *__restrict src_row = view.decoded + std::size_t(sy) * view.src_width + x0;
            if (!translator) {
                Sse2CopyKey0_8_Span(dst_row, src_row, span_len);
                continue;
            }
            if (avx2) {
                Avx2PlainKey0_8_RemapSpan(dst_row, src_row, span_len, translator);
                continue;
            }

            int remaining = span_len;
            for (; remaining >= 16; remaining -= 16, src_row += 16, dst_row += 16) {
                __m128i const chunk = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src_row));
                unsigned const zeros = _mm_movemask_epi8(_mm_cmpeq_epi8(chunk, _mm_setzero_si128()));
                if (zeros == 0xFFFF) continue;
                if (zeros == 0) {
                    for (int k = 0; k < 16; k += 4) {
                        dst_row[k] = translator[src_row[k]];
                        dst_row[k + 1] = translator[src_row[k + 1]];
                        dst_row[k + 2] = translator[src_row[k + 2]];
                        dst_row[k + 3] = translator[src_row[k + 3]];
                    }
                } else {
                    for (unsigned lanes = ~zeros & 0xFFFFu; lanes; lanes &= lanes - 1) {
                        int const k = FastCtz32(lanes);
                        dst_row[k] = translator[src_row[k]];
                    }
                }
            }
            for (int k = 0; k < remaining; ++k) {
                if (src_row[k]) dst_row[k] = translator[src_row[k]];
            }
        }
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
