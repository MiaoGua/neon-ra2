// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#pragma once

#include <cstddef>
#include <cstdint>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace ra2mt {

inline bool CpuHasSse3() noexcept {
    static const bool available = []() noexcept {
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
        int regs[4];
        __cpuid(regs, 1);
        return (regs[2] & 1) != 0;
#else
        return false;
#endif
    }();
    return available;
}

inline bool CpuHasAvx2() noexcept {
    static const bool available = []() noexcept {
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
        int regs[4];
        __cpuid(regs, 0);
        if (regs[0] < 7) return false;

        __cpuid(regs, 1);
        constexpr unsigned required = (1u << 27) | (1u << 28);
        if ((regs[2] & required) != required) return false;
        auto const xcr0 = _xgetbv(0);
        if ((xcr0 & 6u) != 6u) return false;

        __cpuidex(regs, 7, 0);
        return (regs[1] & (1u << 5)) != 0;
#else
        return false;
#endif
    }();
    return available;
}

// Call these kernels only after a successful capability check.
void Avx2StreamCopyRows(unsigned char *dst, int dpitch, const unsigned char *src, int spitch,
                        std::size_t row_bytes, int height) noexcept;
void Avx2FillBytes(unsigned char *dst, std::size_t bytes, std::uint8_t value) noexcept;
void Avx2FillRow16(unsigned char *dst, int count, std::uint16_t value) noexcept;
bool Avx2IsAllZero(const std::uint8_t *src, int length) noexcept;
int Avx2FindPtr32(const std::uint32_t *items, int count, std::uint32_t target) noexcept;

// Only a false result rules out a reference. Foot leaf kinds: 0 Infantry, 1 Unit, 2 Aircraft.
bool Avx2PgiMayReferenceFoot(const void *self, std::uintptr_t dead_ptr, std::uint8_t removed, int leaf_kind) noexcept;
bool Avx2PgiMayReferenceAnim(const void *self, std::uintptr_t dead_ptr) noexcept;
bool Avx2PgiMayReferenceFootAnim(const void *self, std::uintptr_t dead_ptr) noexcept;
bool Avx2PgiMayReferenceFootBullet(const void *self, std::uintptr_t dead_ptr) noexcept;

void __cdecl Avx2AlphaLightRect(const std::uint8_t *alpha, std::uint16_t *dst, int alpha_pitch,
                                int dst_pitch, int width, int height, const std::uint32_t *lut) noexcept;
void Avx2SpotLightBlendRect(const std::uint8_t *alpha, std::uint16_t *dst, int alpha_pitch,
                            int dst_pitch_bytes, int width, int height, std::uint32_t spot_flags,
                            const std::uint32_t *channel_shifts) noexcept;
void Avx2CopyKey0_8_Span(std::uint8_t *dst, const std::uint8_t *src, int length) noexcept;
void Avx2CopyKey0_8_Rect(std::uint8_t *first_row, int dest_stride, const std::uint8_t *decoded,
                         int src_width, const std::uint16_t *row_x0, const std::uint16_t *row_x1,
                         int src_x, int src_y, int src_w, int src_h, int end_high) noexcept;
void Avx2PlainKey0_8_RemapSpan(std::uint8_t *dst, const std::uint8_t *src, int length,
                               const std::uint8_t *remap) noexcept;
void Avx2BitTransXlatAlphaZRead16(std::uint16_t *dst, const unsigned char *src, int length, int z_min,
                                  std::uint16_t *zb, std::uint16_t *ab, std::uintptr_t z_end, std::size_t z_size,
                                  std::uintptr_t a_end, std::size_t a_size, const std::uint16_t *xlat,
                                  const std::uint16_t *aLUT) noexcept;
void Avx2RleTransXlatAlphaZRead16(std::uint16_t *dst, const unsigned char *src, int length, int leadskip, int z_min,
                                  std::uint16_t *zb, std::uint16_t *ab, std::uintptr_t z_end, std::size_t z_size,
                                  std::uintptr_t a_end, std::size_t a_size, const signed char *zs,
                                  const std::uint16_t *xlat, const std::uint16_t *aLUT) noexcept;

void __fastcall Avx2PlainKey0_8_Remap(const void *blitter, void *edx_unused, void *dest,
                                     const std::uint8_t *src, int length, int zmin, std::uint16_t *zbuf,
                                     std::uint16_t *abuf, int zbase, int alvl) noexcept;
void __fastcall Avx2RleKey0_8_Remap(const void *blitter, void *edx_unused, void *dest,
                                   const std::uint8_t *src, int length, int leadskip, int zmin,
                                   std::uint16_t *zbuf, std::uint16_t *abuf, int zbase, int alvl,
                                   const std::int8_t *zshape) noexcept;

}
