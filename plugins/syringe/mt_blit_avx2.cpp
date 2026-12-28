// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
#include "mt_blit_avx2.h"

#include <algorithm>
#include <cstring>
#include <immintrin.h>

namespace ra2mt {

void Avx2StreamCopyRows(unsigned char *dst, int dpitch, const unsigned char *src, int spitch,
                        std::size_t row_bytes, int height) noexcept {
    for (int y = 0; y < height && row_bytes != 0; ++y) {
        auto const misalignment = reinterpret_cast<std::uintptr_t>(dst) & 31u;
        std::size_t x = std::min<std::size_t>(row_bytes, (32u - misalignment) & 31u);
        if (x) std::memcpy(dst, src, x);

        for (; row_bytes - x >= 128; x += 128) {
            __m256i const a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + x));
            __m256i const b = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + x + 32));
            __m256i const c = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + x + 64));
            __m256i const d = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + x + 96));
            _mm256_stream_si256(reinterpret_cast<__m256i *>(dst + x), a);
            _mm256_stream_si256(reinterpret_cast<__m256i *>(dst + x + 32), b);
            _mm256_stream_si256(reinterpret_cast<__m256i *>(dst + x + 64), c);
            _mm256_stream_si256(reinterpret_cast<__m256i *>(dst + x + 96), d);
        }
        for (; row_bytes - x >= 32; x += 32) {
            __m256i const v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + x));
            _mm256_stream_si256(reinterpret_cast<__m256i *>(dst + x), v);
        }
        if (x < row_bytes) std::memcpy(dst + x, src + x, row_bytes - x);
        if (y + 1 < height) {
            dst += dpitch;
            src += spitch;
        }
    }
    _mm_sfence();
    _mm256_zeroupper();
}

void Avx2FillBytes(unsigned char *dst, std::size_t bytes, std::uint8_t value) noexcept {
    __m256i const fill = _mm256_set1_epi8(static_cast<char>(value));
    while (bytes >= 128) {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), fill);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 32), fill);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 64), fill);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 96), fill);
        dst += 128;
        bytes -= 128;
    }
    while (bytes >= 32) {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), fill);
        dst += 32;
        bytes -= 32;
    }
    if (bytes) std::memset(dst, value, bytes);
    _mm256_zeroupper();
}

void Avx2FillRow16(unsigned char *dst, int count, std::uint16_t value) noexcept {
    __m256i const pixels = _mm256_set1_epi16(static_cast<short>(value));
    while (count >= 64) {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), pixels);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 32), pixels);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 64), pixels);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 96), pixels);
        dst += 128;
        count -= 64;
    }
    while (count >= 16) {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), pixels);
        dst += 32;
        count -= 16;
    }
    for (int i = 0; i < count; ++i) {
        std::memcpy(dst + 2 * i, &value, sizeof(value));
    }
    _mm256_zeroupper();
}

bool Avx2IsAllZero(const std::uint8_t *src, int length) noexcept {
    int i = 0;
    for (; length - i >= 32; i += 32) {
        __m256i const v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + i));
        if (!_mm256_testz_si256(v, v)) {
            _mm256_zeroupper();
            return false;
        }
    }
    if (length - i >= 16) {
        __m128i const v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        if (!_mm_testz_si128(v, v)) {
            _mm256_zeroupper();
            return false;
        }
        i += 16;
    }
    std::uint32_t tail = 0;
    for (; length - i >= 4; i += 4) {
        std::uint32_t word;
        std::memcpy(&word, src + i, sizeof(word));
        tail |= word;
    }
    for (; i < length; ++i) tail |= src[i];
    _mm256_zeroupper();
    return tail == 0;
}

int Avx2FindPtr32(const std::uint32_t *items, int count, std::uint32_t target) noexcept {
    __m256i const needle = _mm256_set1_epi32(static_cast<int>(target));
    int i = 0;
    for (; count - i >= 32; i += 32) {
        __m256i const a = _mm256_cmpeq_epi32(needle, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(items + i)));
        __m256i const b = _mm256_cmpeq_epi32(needle, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(items + i + 8)));
        __m256i const c = _mm256_cmpeq_epi32(needle, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(items + i + 16)));
        __m256i const d = _mm256_cmpeq_epi32(needle, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(items + i + 24)));
        __m256i const any = _mm256_or_si256(_mm256_or_si256(a, b), _mm256_or_si256(c, d));
        if (_mm256_testz_si256(any, any)) continue;

        unsigned mask = _mm256_movemask_ps(_mm256_castsi256_ps(a));
        if (!mask) { i += 8; mask = _mm256_movemask_ps(_mm256_castsi256_ps(b)); }
        if (!mask) { i += 8; mask = _mm256_movemask_ps(_mm256_castsi256_ps(c)); }
        if (!mask) { i += 8; mask = _mm256_movemask_ps(_mm256_castsi256_ps(d)); }
        unsigned long lane;
        _BitScanForward(&lane, mask);
        _mm256_zeroupper();
        return i + static_cast<int>(lane);
    }
    for (; count - i >= 8; i += 8) {
        __m256i const v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(items + i));
        __m256i const eq = _mm256_cmpeq_epi32(v, needle);
        unsigned const mask = _mm256_movemask_ps(_mm256_castsi256_ps(eq));
        if (!mask) continue;
        unsigned long lane;
        _BitScanForward(&lane, mask);
        _mm256_zeroupper();
        return i + static_cast<int>(lane);
    }
    while (i < count && items[i] != target) ++i;
    _mm256_zeroupper();
    return i < count ? i : -1;
}

namespace {

// YR 1.001 / Ares 3.0 fields use the 32-bit game layout even on a 64-bit test host.
struct PgiFields {
    const std::uint8_t *s;

    std::uint32_t u32(int offset) const noexcept {
        std::uint32_t value;
        std::memcpy(&value, s + offset, sizeof(value));
        return value;
    }

    std::int32_t i32(int offset) const noexcept {
        return static_cast<std::int32_t>(u32(offset));
    }

    bool ScanItems(int items_offset, int count, int limit, std::uint32_t d) const noexcept {
        if (count <= 0) return false;
        if (count > limit) return true;
#if defined(_M_IX86)
        const std::uint32_t *items;
        std::memcpy(&items, s + items_offset, sizeof(items));
        if (!items) return true;
        for (int i = 0; i < count; ++i) {
            if (items[i] == d) return true;
        }
        return false;
#else
        // A nonempty array cannot be ruled out without following a 32-bit game pointer.
        (void)items_offset;
        (void)d;
        return true;
#endif
    }

    bool ScanEmbeddedDvc(int offset, std::uint32_t d) const noexcept {
        return ScanItems(offset + 0x04, i32(offset + 0x10), 64, d);
    }
};

}

bool Avx2PgiMayReferenceFoot(const void *self, std::uintptr_t dead_ptr, std::uint8_t removed, int leaf_kind) noexcept {
    auto const *s = static_cast<const std::uint8_t *>(self);
    PgiFields const f{s};
    if (!self || !dead_ptr || reinterpret_cast<std::uintptr_t>(self) == dead_ptr ||
        static_cast<unsigned>(leaf_kind) > 2u || s[0x1D8] != 0 || (removed && f.u32(0x118) != 0) ||
        (f.u32(0x274) | f.u32(0x294) | f.u32(0x2BC) | f.u32(0x2D0) | f.u32(0x694)) != 0) {
        _mm256_zeroupper();
        return true;
    }

    std::uint32_t const d = static_cast<std::uint32_t>(dead_ptr);
    __m256i const needle = _mm256_set1_epi32(static_cast<int>(d));
    __m256i const a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0x2A8));
    __m256i const b = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0x2C8));
    __m256i const c = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0x304));
    __m256i const e = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0x5BC));
    __m256i const ab = _mm256_or_si256(_mm256_cmpeq_epi32(needle, a), _mm256_cmpeq_epi32(needle, b));
    __m256i const ce = _mm256_or_si256(_mm256_cmpeq_epi32(needle, c), _mm256_cmpeq_epi32(needle, e));
    __m256i hits = _mm256_or_si256(ab, ce);

    __m256i const refs0 = _mm256_setr_epi32(f.i32(0x30), f.i32(0x34), f.i32(0x88), f.i32(0x11C),
                                            f.i32(0x12C), f.i32(0x130), f.i32(0x1CC), f.i32(0x1D0));
    hits = _mm256_or_si256(hits, _mm256_cmpeq_epi32(needle, refs0));
    __m256i const refs1 = _mm256_setr_epi32(f.i32(0x1D4), f.i32(0x218), f.i32(0x21C), f.i32(0x278),
                                            f.i32(0x324), f.i32(0x428), f.i32(0x434), f.i32(0x500));
    hits = _mm256_or_si256(hits, _mm256_cmpeq_epi32(needle, refs1));
    int const leaf1 = f.i32(leaf_kind == 0 ? 0x6C0 : 0x6C4);
    int const leaf2 = leaf_kind == 0 ? 0 : f.i32(leaf_kind == 1 ? 0x6C8 : 0x6CC);
    __m256i const refs2 = _mm256_setr_epi32(f.i32(0x5A4), f.i32(0x5A8), leaf1, leaf2, 0, 0, 0, 0);
    hits = _mm256_or_si256(hits, _mm256_cmpeq_epi32(needle, refs2));
    bool const hit = !_mm256_testz_si256(hits, hits);
    _mm256_zeroupper();
    if (hit) return true;

    if (f.ScanItems(0xE4, f.i32(0xE8), 16, d)) return true;
    if ((f.u32(0x468) | f.u32(0x480) | f.u32(0x5BC) | f.u32(0x598)) == 0) return false;
    return f.ScanEmbeddedDvc(0x458, d) || f.ScanEmbeddedDvc(0x470, d) ||
           f.ScanEmbeddedDvc(0x5AC, d) || f.ScanEmbeddedDvc(0x588, d);
}

bool Avx2PgiMayReferenceAnim(const void *self, std::uintptr_t dead_ptr) noexcept {
    if (!self) {
        _mm256_zeroupper();
        return true;
    }
    PgiFields const f{static_cast<const std::uint8_t *>(self)};
    __m256i const needle = _mm256_set1_epi32(static_cast<int>(dead_ptr));
    int const last = f.i32(0x180);
    __m256i const refs = _mm256_setr_epi32(f.i32(0x30), f.i32(0x34), f.i32(0x88), f.i32(0xC8),
                                           f.i32(0xCC), f.i32(0x17C), last, last);
    __m256i const hits = _mm256_cmpeq_epi32(needle, refs);
    bool const hit = !_mm256_testz_si256(hits, hits);
    _mm256_zeroupper();
    return hit;
}

bool Avx2PgiMayReferenceFootAnim(const void *self, std::uintptr_t dead_ptr) noexcept {
    if (!self) {
        _mm256_zeroupper();
        return true;
    }
    auto const *s = static_cast<const std::uint8_t *>(self);
    PgiFields const f{s};
    __m256i const needle = _mm256_set1_epi32(static_cast<int>(dead_ptr));
    __m256i const refs = _mm256_setr_epi32(f.i32(0x30), f.i32(0x34), f.i32(0x88), f.i32(0x12C),
                                           f.i32(0x130), f.i32(0x1D4), f.i32(0x2C8), f.i32(0x324));
    __m256i const particles = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0x304));
    __m256i const hits = _mm256_or_si256(_mm256_cmpeq_epi32(needle, refs), _mm256_cmpeq_epi32(needle, particles));
    bool const hit = !_mm256_testz_si256(hits, hits);
    _mm256_zeroupper();
    return hit;
}

bool Avx2PgiMayReferenceFootBullet(const void *self, std::uintptr_t dead_ptr) noexcept {
    auto const *s = static_cast<const std::uint8_t *>(self);
    PgiFields const f{s};
    std::uint32_t const d = static_cast<std::uint32_t>(dead_ptr);
    if (!self || f.u32(0x30) == d || f.u32(0x34) == d || f.u32(0x218) == d ||
        (f.u32(0x294) | f.u32(0x2D0)) != 0) {
        _mm256_zeroupper();
        return true;
    }
    __m256i const needle = _mm256_set1_epi32(static_cast<int>(d));
    __m256i const a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0x2A8));
    __m256i const b = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0x2C8));
    __m256i const c = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0x5BC));
    __m256i const ab = _mm256_or_si256(_mm256_cmpeq_epi32(needle, a), _mm256_cmpeq_epi32(needle, b));
    __m256i const hits = _mm256_or_si256(ab, _mm256_cmpeq_epi32(needle, c));
    bool const hit = !_mm256_testz_si256(hits, hits);
    _mm256_zeroupper();
    if (hit || f.u32(0x5A4) == d || f.u32(0x5A8) == d) return true;
    return f.ScanEmbeddedDvc(0x470, d) || f.ScanEmbeddedDvc(0x5AC, d);
}

void __cdecl Avx2AlphaLightRect(const std::uint8_t *alpha, std::uint16_t *dst, int alpha_pitch,
                                int dst_pitch, int width, int height, const std::uint32_t *lut) noexcept {
    if (!alpha || !dst || !lut || width <= 0 || height <= 0) {
        _mm256_zeroupper();
        return;
    }

    const std::uint8_t *arow = alpha;
    unsigned char *drow_bytes = reinterpret_cast<unsigned char *>(dst);
    int const vector_width = width & ~7;
    __m256i const zero = _mm256_setzero_si256();
    __m256i const limit = _mm256_set1_epi32(255);
    for (int y = 0; y < height; ++y) {
        int x = 0;
        while (x < vector_width) {
            int block_end = vector_width;
            if (width - x >= 32) {
                block_end = x + 32;
                __m256i const a32 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(arow + x));
                if (_mm256_testz_si256(a32, a32)) {
                    x = block_end;
                    continue;
                }
            }
            for (; x < block_end; x += 8) {
                __m128i const a8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(arow + x));
                if (_mm_testz_si128(a8, a8)) continue;
                __m256i const a = _mm256_cvtepu8_epi32(a8);
                auto *out = reinterpret_cast<__m128i *>(drow_bytes + std::size_t(x) * 2);
                __m256i const px32 = _mm256_cvtepu16_epi32(_mm_loadu_si128(out));
                __m256i const entry = _mm256_i32gather_epi32(reinterpret_cast<const int *>(lut), px32, 4);

                __m256i b = _mm256_and_si256(entry, limit);
                __m256i g = _mm256_and_si256(_mm256_srli_epi32(entry, 8), limit);
                __m256i r = _mm256_and_si256(_mm256_srli_epi32(entry, 16), limit);
                b = _mm256_add_epi32(b, _mm256_srli_epi32(_mm256_mullo_epi32(b, a), 8));
                g = _mm256_add_epi32(g, _mm256_srli_epi32(_mm256_mullo_epi32(g, a), 8));
                r = _mm256_add_epi32(r, _mm256_srli_epi32(_mm256_mullo_epi32(r, a), 8));
                b = _mm256_srli_epi32(_mm256_min_epu32(b, limit), 3);
                g = _mm256_slli_epi32(_mm256_srli_epi32(_mm256_min_epu32(g, limit), 2), 5);
                r = _mm256_slli_epi32(_mm256_srli_epi32(_mm256_min_epu32(r, limit), 3), 11);
                __m256i const rgb565 = _mm256_or_si256(_mm256_or_si256(r, g), b);
                __m256i const result = _mm256_blendv_epi8(rgb565, px32, _mm256_cmpeq_epi32(a, zero));
                __m128i const packed = _mm_packus_epi32(_mm256_castsi256_si128(result),
                                                        _mm256_extracti128_si256(result, 1));
                _mm_storeu_si128(out, packed);
            }
        }
        for (; x < width; ++x) {
            unsigned const a = arow[x];
            if (!a) continue;
            auto *out = drow_bytes + std::size_t(x) * 2;
            std::uint16_t pixel;
            std::memcpy(&pixel, out, sizeof(pixel));
            std::uint32_t const entry = lut[pixel];
            unsigned b = entry & 0xFFu, g = (entry >> 8) & 0xFFu, r = (entry >> 16) & 0xFFu;
            b = std::min(255u, b + ((b * a) >> 8));
            g = std::min(255u, g + ((g * a) >> 8));
            r = std::min(255u, r + ((r * a) >> 8));
            pixel = static_cast<std::uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
            std::memcpy(out, &pixel, sizeof(pixel));
        }
        if (y + 1 < height) {
            arow += alpha_pitch;
            drow_bytes += dst_pitch;
        }
    }
    _mm256_zeroupper();
}

void Avx2SpotLightBlendRect(const std::uint8_t *alpha, std::uint16_t *dst, int alpha_pitch,
                            int dst_pitch_bytes, int width, int height, std::uint32_t spot_flags,
                            const std::uint32_t *channel_shifts) noexcept {
    if (!alpha || !dst || !channel_shifts || width <= 0 || height <= 0) {
        _mm256_zeroupper();
        return;
    }

    unsigned const shRPos = channel_shifts[0] & 31u, shRLoss = channel_shifts[1] & 31u;
    unsigned const shBPos = channel_shifts[2] & 31u, shBLoss = channel_shifts[3] & 31u;
    unsigned const shGPos = channel_shifts[4] & 31u, shGLoss = channel_shifts[5] & 31u;
    bool const rgb565 = shRPos == 11 && shRLoss == 3 && shBPos == 0 && shBLoss == 3 &&
                        shGPos == 5 && shGLoss == 2;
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

    int const vector_width = width & ~15;
    __m256i const zero = _mm256_setzero_si256();
    __m256i const mask_f8 = _mm256_set1_epi16(0x00F8);
    __m256i const mask_fc = _mm256_set1_epi16(0x00FC);
    __m256i const c255 = _mm256_set1_epi16(255);
    __m256i const c256 = _mm256_set1_epi16(256);
    for (int y = 0; y < height; ++y) {
        int x = 0;
        if (rgb565) {
            while (x < vector_width) {
                int block_end = vector_width;
                if (width - x >= 32) {
                    block_end = x + 32;
                    __m256i const a32 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(arow + x));
                    if (_mm256_testz_si256(a32, a32)) {
                        x = block_end;
                        continue;
                    }
                }
                for (; x < block_end; x += 16) {
                    __m128i const a8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(arow + x));
                    if (_mm_testz_si128(a8, a8)) continue;
                    __m256i const a16 = _mm256_cvtepu8_epi16(a8);
                    auto *out = reinterpret_cast<__m256i *>(drow + std::size_t(x) * 2u);
                    __m256i const px = _mm256_loadu_si256(out);
                    __m256i const r8 = _mm256_and_si256(_mm256_srli_epi16(px, 8), mask_f8);
                    __m256i const g8 = _mm256_and_si256(_mm256_srli_epi16(px, 3), mask_fc);
                    __m256i const b8 = _mm256_and_si256(_mm256_slli_epi16(px, 3), mask_f8);
                    __m256i r, g, b;
                    if (darken) {
                        __m256i const sc = _mm256_sub_epi16(c256, a16);
                        r = _mm256_and_si256(_mm256_srli_epi16(_mm256_mullo_epi16(r8, sc), 8), mask_f8);
                        g = _mm256_and_si256(_mm256_srli_epi16(_mm256_mullo_epi16(g8, sc), 8), mask_fc);
                        b = _mm256_srli_epi16(_mm256_mullo_epi16(b8, sc), 11);
                    } else {
                        auto const brighten = [&](const __m256i &c8) noexcept {
                            __m256i const gain = _mm256_srli_epi16(_mm256_mullo_epi16(c8, a16), 8);
                            return _mm256_min_epu16(_mm256_add_epi16(c8, gain), c255);
                        };
                        r = _mm256_and_si256(brighten_r ? brighten(r8) : r8, mask_f8);
                        g = _mm256_and_si256(brighten_g ? brighten(g8) : g8, mask_fc);
                        b = _mm256_srli_epi16(brighten_b ? brighten(b8) : b8, 3);
                    }
                    __m256i const out_px = _mm256_or_si256(
                        _mm256_or_si256(_mm256_slli_epi16(r, 8), _mm256_slli_epi16(g, 3)), b);
                    __m256i const res = _mm256_blendv_epi8(out_px, px, _mm256_cmpeq_epi16(a16, zero));
                    _mm256_storeu_si256(out, res);
                }
            }
        } else {
            for (; x < vector_width; x += 16) {
                __m128i const a8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(arow + x));
                if (_mm_testz_si128(a8, a8)) continue;
                blend_scalar(x, x + 16);
            }
        }
        blend_scalar(x, width);
        if (y + 1 < height) {
            arow += alpha_pitch;
            drow += dst_pitch_bytes;
        }
    }
    _mm256_zeroupper();
}

namespace {

__forceinline void CopyKey0_8_SpanCore(std::uint8_t *dst, const std::uint8_t *src, int length,
                                       __m256i zero256) noexcept {
    int i = 0;
    for (; length - i >= 32; i += 32) {
        __m256i const v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + i));
        if (_mm256_testz_si256(v, v)) continue;
        __m256i const zmask = _mm256_cmpeq_epi8(v, zero256);
        auto *d = reinterpret_cast<__m256i *>(dst + i);
        __m256i const old = _mm256_loadu_si256(d);
        _mm256_storeu_si256(d, _mm256_blendv_epi8(v, old, zmask));
    }
    __m128i const zero128 = _mm256_castsi256_si128(zero256);
    if (length - i >= 16) {
        __m128i const v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        if (!_mm_testz_si128(v16, v16)) {
            __m128i const zmask = _mm_cmpeq_epi8(v16, zero128);
            auto *d = reinterpret_cast<__m128i *>(dst + i);
            __m128i const old = _mm_loadu_si128(d);
            _mm_storeu_si128(d, _mm_blendv_epi8(v16, old, zmask));
        }
        i += 16;
    }
    if (length - i >= 8) {
        __m128i const v8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + i));
        __m128i const zmask = _mm_cmpeq_epi8(v8, zero128);
        auto *d = reinterpret_cast<__m128i *>(dst + i);
        __m128i const old = _mm_loadl_epi64(d);
        _mm_storel_epi64(d, _mm_blendv_epi8(v8, old, zmask));
        i += 8;
    }
    if (length - i >= 4) {
        std::uint32_t sv, dv;
        std::memcpy(&sv, src + i, sizeof(sv));
        std::memcpy(&dv, dst + i, sizeof(dv));
        __m128i const v4 = _mm_cvtsi32_si128(static_cast<int>(sv));
        __m128i const old = _mm_cvtsi32_si128(static_cast<int>(dv));
        __m128i const zmask = _mm_cmpeq_epi8(v4, zero128);
        dv = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_blendv_epi8(v4, old, zmask)));
        std::memcpy(dst + i, &dv, sizeof(dv));
        i += 4;
    }
    for (; i < length; ++i) {
        std::uint8_t const px = src[i];
        dst[i] = px ? px : dst[i];
    }
}

}

void Avx2CopyKey0_8_Span(std::uint8_t *dst, const std::uint8_t *src, int length) noexcept {
    if (dst && src && length > 0) CopyKey0_8_SpanCore(dst, src, length, _mm256_setzero_si256());
    _mm256_zeroupper();
}

void Avx2CopyKey0_8_Rect(std::uint8_t *first_row, int dest_stride, const std::uint8_t *decoded,
                         int src_width, const std::uint16_t *row_x0, const std::uint16_t *row_x1,
                         int src_x, int src_y, int src_w, int src_h, int end_high) noexcept {
    if (first_row && decoded && row_x0 && row_x1 && src_w > 0) {
        __m256i const zero256 = _mm256_setzero_si256();
        for (int y = 0; y < src_h; ++y) {
            int const sy = src_y + y;
            int const x0 = std::max<int>(src_x, row_x0[sy]);
            int const x1 = std::min<int>(src_x + src_w, row_x1[sy] + end_high);
            if (x0 < x1) {
                CopyKey0_8_SpanCore(first_row + std::size_t(y) * dest_stride + (x0 - src_x),
                                    decoded + std::size_t(sy) * src_width + x0, x1 - x0, zero256);
            }
        }
    }
    _mm256_zeroupper();
}

void Avx2PlainKey0_8_RemapSpan(std::uint8_t *dst, const std::uint8_t *src, int length,
                               const std::uint8_t *remap) noexcept {
    if (length <= 0 || !dst || !src || !remap) {
        _mm256_zeroupper();
        return;
    }

    auto *__restrict d = dst;
    auto const *__restrict s = src;
    auto const *__restrict map = remap;
    __m256i const zero = _mm256_setzero_si256();
    for (; length >= 32; length -= 32, s += 32, d += 32) {
        __m256i const v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s));
        unsigned const zeros = static_cast<unsigned>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, zero)));
        if (zeros == UINT32_MAX) continue;
        if (zeros == 0) {
            for (int k = 0; k < 32; k += 4) {
                d[k] = map[s[k]];
                d[k + 1] = map[s[k + 1]];
                d[k + 2] = map[s[k + 2]];
                d[k + 3] = map[s[k + 3]];
            }
            continue;
        }
        for (unsigned bits = ~zeros; bits; bits &= bits - 1) {
            unsigned long i;
            _BitScanForward(&i, bits);
            d[i] = map[s[i]];
        }
    }
    if (length >= 16) {
        __m128i const v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(s));
        unsigned const zeros = static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(v16, _mm_setzero_si128())));
        if (zeros != 0xFFFFu) {
            if (zeros == 0) {
                for (int k = 0; k < 16; k += 4) {
                    d[k] = map[s[k]];
                    d[k + 1] = map[s[k + 1]];
                    d[k + 2] = map[s[k + 2]];
                    d[k + 3] = map[s[k + 3]];
                }
            } else {
                for (unsigned bits = ~zeros & 0xFFFFu; bits; bits &= bits - 1) {
                    unsigned long i;
                    _BitScanForward(&i, bits);
                    d[i] = map[s[i]];
                }
            }
        }
        s += 16;
        d += 16;
        length -= 16;
    }
    for (int i = 0; i < length; ++i) {
        unsigned const v = s[i];
        if (v) d[i] = map[v];
    }
    _mm256_zeroupper();
}

void __fastcall Avx2PlainKey0_8_Remap(const void *blitter, void *, void *dest, const std::uint8_t *src,
                                     int length, int, std::uint16_t *, std::uint16_t *, int, int) noexcept {
    if (length <= 0 || !blitter || !dest || !src) {
        _mm256_zeroupper();
        return;
    }
    const auto *remap = *reinterpret_cast<const std::uint8_t *const *>(
        reinterpret_cast<const std::uint8_t *>(blitter) + 4);
    Avx2PlainKey0_8_RemapSpan(static_cast<std::uint8_t *>(dest), src, length, remap);
}

namespace {

inline bool FitsWordSpan(const std::uint16_t *p, int length, std::uintptr_t end) noexcept {
    auto const a = reinterpret_cast<std::uintptr_t>(p);
    return a < end && std::size_t(length) * 2u <= end - a;
}

inline void AdvanceWordRing(std::uint16_t *&p, int count, std::uintptr_t end, std::size_t size) noexcept {
    auto next = reinterpret_cast<std::uintptr_t>(p) + std::size_t(count) * 2u;
    if (next >= end) next -= size;
    p = reinterpret_cast<std::uint16_t *>(next);
}

inline int RleSkipLeading(const unsigned char *&src, int skip) noexcept {
    while (skip > 0) {
        unsigned char const v = *src++;
        if (!v) skip -= *src++;
        else --skip;
    }
    return -skip;
}

// A two-byte skip can end the row, so only the last two bytes may be unchecked.
inline bool RleOpaque8(const unsigned char *s) noexcept {
    if (!s[0] || !s[1] || !s[2] || !s[3] || !s[4] || !s[5]) return false;
    __m128i const v = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(s));
    return _mm_movemask_epi8(_mm_cmpeq_epi8(v, _mm_setzero_si128())) == 0xFF00;
}

inline bool RleOpaque16(const unsigned char *s) noexcept {
    if (!RleOpaque8(s) || !s[8] || !s[9] || !s[10] || !s[11] || !s[12] || !s[13]) return false;
    __m128i const v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(s));
    return _mm_movemask_epi8(_mm_cmpeq_epi8(v, _mm_setzero_si128())) == 0;
}

__forceinline void PaintAlpha16(std::uint16_t *__restrict out, const unsigned char *__restrict s,
                                const std::uint16_t *a_row, unsigned pass32, bool uniform_alpha,
                                const std::uint16_t *xlat, const std::uint16_t *aLUT) noexcept {
    bool const const_a = uniform_alpha && (aLUT[a_row[0]] & 0xFFu) == 0;
    auto const *__restrict pal = const_a ? xlat + aLUT[a_row[0]] : nullptr;
    if (pass32 == UINT32_MAX) {
        if (const_a) {
            for (int k = 0; k < 16; k += 4) {
                out[k] = pal[s[k]];
                out[k + 1] = pal[s[k + 1]];
                out[k + 2] = pal[s[k + 2]];
                out[k + 3] = pal[s[k + 3]];
            }
        } else {
            for (int k = 0; k < 16; k += 4) {
                out[k] = xlat[s[k] | aLUT[a_row[k]]];
                out[k + 1] = xlat[s[k + 1] | aLUT[a_row[k + 1]]];
                out[k + 2] = xlat[s[k + 2] | aLUT[a_row[k + 2]]];
                out[k + 3] = xlat[s[k + 3] | aLUT[a_row[k + 3]]];
            }
        }
    } else if (const_a) {
        for (unsigned bits = pass32 & 0x55555555u; bits; bits &= bits - 1) {
            unsigned long b;
            _BitScanForward(&b, bits);
            unsigned const k = b >> 1;
            out[k] = pal[s[k]];
        }
    } else {
        for (unsigned bits = pass32 & 0x55555555u; bits; bits &= bits - 1) {
            unsigned long b;
            _BitScanForward(&b, bits);
            unsigned const k = b >> 1;
            out[k] = xlat[s[k] | aLUT[a_row[k]]];
        }
    }
}

}

void Avx2BitTransXlatAlphaZRead16(std::uint16_t *dst, const unsigned char *src, int length, int z_min,
                                  std::uint16_t *zb, std::uint16_t *ab, std::uintptr_t z_end, std::size_t z_size,
                                  std::uintptr_t a_end, std::size_t a_size, const std::uint16_t *xlat,
                                  const std::uint16_t *aLUT) noexcept {
    if (length <= 0 || z_min >= 65535) {
        _mm256_zeroupper();
        return;
    }
    if (!FitsWordSpan(zb, length, z_end) || !FitsWordSpan(ab, length, a_end)) {
        for (int i = 0; i < length; ++i) {
            unsigned char const v = src[i];
            if (v && z_min < int(*zb)) dst[i] = xlat[v | aLUT[*ab]];
            AdvanceWordRing(zb, 1, z_end, z_size);
            AdvanceWordRing(ab, 1, a_end, a_size);
        }
        _mm256_zeroupper();
        return;
    }

    __m128i const zero128 = _mm_setzero_si128();
    __m256i const sign256 = _mm256_set1_epi16(-32768);
    __m256i const zmin_biased = _mm256_set1_epi16(static_cast<short>(z_min ^ 0x8000));
    int i = 0;
    for (; length - i >= 16; i += 16) {
        __m128i const v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        __m128i const empty = _mm_cmpeq_epi8(v16, zero128);
        int const empty_mask = _mm_movemask_epi8(empty);
        if (empty_mask == 0xFFFF) continue;

        __m256i closer = _mm256_set1_epi16(-1);
        if (z_min >= 0) {
            __m256i const old_z = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(zb + i));
            closer = _mm256_cmpgt_epi16(_mm256_xor_si256(old_z, sign256), zmin_biased);
        }
        __m256i const pass_vec = _mm256_andnot_si256(_mm256_cvtepi8_epi16(empty), closer);
        unsigned const pass32 = static_cast<unsigned>(_mm256_movemask_epi8(pass_vec));
        if (!pass32) continue;

        __m256i const a16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(ab + i));
        __m256i const first = _mm256_set1_epi16(static_cast<short>(ab[i]));
        bool const uniform_alpha = _mm256_movemask_epi8(_mm256_cmpeq_epi16(a16, first)) == -1;
        PaintAlpha16(dst + i, src + i, ab + i, pass32, uniform_alpha, xlat, aLUT);
    }
    for (; i < length; ++i) {
        unsigned char const v = src[i];
        if (v && z_min < int(zb[i])) dst[i] = xlat[v | aLUT[ab[i]]];
    }
    _mm256_zeroupper();
}

void Avx2RleTransXlatAlphaZRead16(std::uint16_t *dst, const unsigned char *src, int length, int leadskip, int z_min,
                                  std::uint16_t *zb, std::uint16_t *ab, std::uintptr_t z_end, std::size_t z_size,
                                  std::uintptr_t a_end, std::size_t a_size, const signed char *zs,
                                  const std::uint16_t *xlat, const std::uint16_t *aLUT) noexcept {
    if (length <= 0) {
        _mm256_zeroupper();
        return;
    }
    if (leadskip > 0) {
        int const extra = RleSkipLeading(src, leadskip);
        if (extra >= length) {
            _mm256_zeroupper();
            return;
        }
        // Leading overshoot moves the output and rings but leaves the shape origin unchanged.
        dst += extra;
        length -= extra;
        AdvanceWordRing(zb, extra, z_end, z_size);
        AdvanceWordRing(ab, extra, a_end, a_size);
    }
    if (!FitsWordSpan(zb, length, z_end) || !FitsWordSpan(ab, length, a_end)) {
        while (length > 0) {
            unsigned char const v = *src++;
            int const run = v ? 1 : *src++;
            if (v && z_min - int(*zs) < int(*zb)) *dst = xlat[v | aLUT[*ab]];
            if (run >= length) break;
            dst += run;
            length -= run;
            zs += run;
            AdvanceWordRing(zb, run, z_end, z_size);
            AdvanceWordRing(ab, run, a_end, a_size);
        }
        _mm256_zeroupper();
        return;
    }

    bool const vector_depth = z_min >= 128 && z_min <= 65407;
    __m256i const zmin_vec = _mm256_set1_epi16(static_cast<short>(z_min));
    __m256i const zmin_biased = _mm256_set1_epi16(static_cast<short>(z_min ^ 0x8000));
    __m256i const sign256 = _mm256_set1_epi16(-32768);
    int i = 0;
    while (i < length) {
        if (vector_depth && length - i >= 16 && RleOpaque16(src)) {
            __m128i const offsets = _mm_loadu_si128(reinterpret_cast<const __m128i *>(zs + i));
            __m256i const old_z = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(zb + i));
            __m256i depth = zmin_vec;
            __m256i z_pass;
            if (_mm_testz_si128(offsets, offsets)) {
                z_pass = _mm256_cmpgt_epi16(_mm256_xor_si256(old_z, sign256), zmin_biased);
            } else {
                depth = _mm256_sub_epi16(depth, _mm256_cvtepi8_epi16(offsets));
                z_pass = _mm256_cmpgt_epi16(_mm256_xor_si256(old_z, sign256), _mm256_xor_si256(depth, sign256));
            }
            unsigned const pass32 = static_cast<unsigned>(_mm256_movemask_epi8(z_pass));
            if (pass32) {
                __m256i const a16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(ab + i));
                __m256i const first = _mm256_set1_epi16(static_cast<short>(ab[i]));
                bool const uniform_alpha = _mm256_movemask_epi8(_mm256_cmpeq_epi16(a16, first)) == -1;
                PaintAlpha16(dst + i, src, ab + i, pass32, uniform_alpha, xlat, aLUT);
            }
            src += 16;
            i += 16;
            continue;
        }

        unsigned char const v = *src++;
        if (!v) {
            int const run = *src++;
            if (run >= length - i) break;
            i += run;
        } else {
            if (z_min - int(zs[i]) < int(zb[i])) dst[i] = xlat[v | aLUT[ab[i]]];
            ++i;
        }
    }
    _mm256_zeroupper();
}

void __fastcall Avx2RleKey0_8_Remap(const void *blitter, void *, void *dest, const std::uint8_t *src,
                                   int length, int leadskip, int, std::uint16_t *, std::uint16_t *,
                                   int, int, const std::int8_t *) noexcept {
    if (!blitter || !dest || !src) return;
    const auto *remap = *reinterpret_cast<const std::uint8_t *const *>(
        reinterpret_cast<const std::uint8_t *>(blitter) + 4);
    if (!remap) return;

    auto *out = static_cast<std::uint8_t *>(dest);
    if (leadskip > 0) {
        int const extra = RleSkipLeading(src, leadskip);
        if (extra >= length) return;
        out += extra;
        length -= extra;
    }

    while (length > 0) {
        std::uint8_t const v0 = *src++;
        if (v0 == 0) {
            int const run = static_cast<int>(*src++);
            if (run >= length) break;
            out += run;
            length -= run;
            continue;
        }
        *out++ = remap[v0];
        --length;

        // A two-byte skip can end the row, so check each literal before reading the next.
        while (length >= 4) {
            std::uint8_t const a = src[0];
            if (!a) break;
            std::uint8_t const b = src[1];
            if (!b) {
                *out++ = remap[a];
                ++src;
                --length;
                break;
            }
            std::uint8_t const c = src[2];
            if (!c) {
                out[0] = remap[a];
                out[1] = remap[b];
                src += 2;
                out += 2;
                length -= 2;
                break;
            }
            std::uint8_t const d = src[3];
            if (!d) {
                out[0] = remap[a];
                out[1] = remap[b];
                out[2] = remap[c];
                src += 3;
                out += 3;
                length -= 3;
                break;
            }
            out[0] = remap[a];
            out[1] = remap[b];
            out[2] = remap[c];
            out[3] = remap[d];
            src += 4;
            out += 4;
            length -= 4;
        }
    }
}

}
