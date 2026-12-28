// SPDX-FileCopyrightText: Copyright 2026 STORM SOFT Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "storm_switch/common/storm_webp_decoder.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

#include <QByteArray>
#include <QImage>
#include <QPixmap>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#endif

namespace StormImage {
namespace {

constexpr uint32_t kMaxWebpDim = 8192;
constexpr uint64_t kMaxWebpPixels = 64ULL * 1024ULL * 1024ULL;
constexpr int kMaxHuffmanBits = 15;
constexpr int kFastLutBits = 8;
constexpr int kFastLutSize = 1 << kFastLutBits;

inline uint32_t ReadLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint32_t ReadLe24(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16);
}

inline uint32_t DivRoundUp(uint32_t num, uint32_t den) {
    return (num + den - 1U) / den;
}

inline uint8_t ClampU8(int v) {
    return static_cast<uint8_t>(std::clamp(v, 0, 255));
}

bool IsWebpBuffer(const QByteArray& data) {
    return data.size() >= 16 && std::memcmp(data.constData(), "RIFF", 4) == 0 &&
           std::memcmp(data.constData() + 8, "WEBP", 4) == 0;
}

struct WebpChunks {
    const uint8_t* vp8_ptr = nullptr;
    size_t vp8_sz = 0;
    const uint8_t* vp8l_ptr = nullptr;
    size_t vp8l_sz = 0;
    const uint8_t* alph_ptr = nullptr;
    size_t alph_sz = 0;
    bool has_vp8x = false;
    uint32_t canvas_w = 0;
    uint32_t canvas_h = 0;
};

void ScanChunkStream(const uint8_t* base, size_t start_pos, size_t end_pos, WebpChunks& out) {
    size_t pos = start_pos;
    while (pos + 8 <= end_pos) {
        const uint8_t* hdr = base + pos;
        const uint32_t chunk_sz = ReadLe32(hdr + 4);
        const size_t payload_pos = pos + 8;
        if (payload_pos > end_pos || chunk_sz > end_pos - payload_pos) {
            break;
        }
        const uint8_t* payload = base + payload_pos;
        if (std::memcmp(hdr, "VP8X", 4) == 0 && chunk_sz >= 10) {
            out.has_vp8x = true;
            out.canvas_w = ReadLe24(payload + 4) + 1U;
            out.canvas_h = ReadLe24(payload + 7) + 1U;
        } else if (std::memcmp(hdr, "ALPH", 4) == 0 && chunk_sz >= 1 && !out.alph_ptr) {
            out.alph_ptr = payload;
            out.alph_sz = chunk_sz;
        } else if (std::memcmp(hdr, "VP8 ", 4) == 0 && chunk_sz >= 10 && !out.vp8_ptr) {
            out.vp8_ptr = payload;
            out.vp8_sz = chunk_sz;
        } else if (std::memcmp(hdr, "VP8L", 4) == 0 && chunk_sz >= 5 && !out.vp8l_ptr) {
            out.vp8l_ptr = payload;
            out.vp8l_sz = chunk_sz;
        } else if (std::memcmp(hdr, "ANMF", 4) == 0 && chunk_sz > 16 &&
                   !out.vp8_ptr && !out.vp8l_ptr) {
            // Decode first animation frame if static chunks are absent.
            ScanChunkStream(base, payload_pos + 16, payload_pos + chunk_sz, out);
        }
        const size_t padded = static_cast<size_t>(chunk_sz) + (chunk_sz & 1U);
        if (padded > end_pos - payload_pos) {
            break;
        }
        pos = payload_pos + padded;
    }
}

WebpChunks ParseWebpChunks(const QByteArray& data) {
    WebpChunks chunks;
    const auto* bytes = reinterpret_cast<const uint8_t*>(data.constData());
    const size_t total = static_cast<size_t>(data.size());
    ScanChunkStream(bytes, 12, total, chunks);
    return chunks;
}

// -----------------------------------------------------------------------------
// Self-contained, bounds-checked WebP Lossless (VP8L) + ALPH decoder (RFC 9649)
// -----------------------------------------------------------------------------

class Vp8lBitReader {
public:
    Vp8lBitReader(const uint8_t* data, size_t size)
        : m_data(data), m_size(size) {}

    bool HasError() const { return m_error; }

    uint32_t ReadBits(int n_bits) {
        if (n_bits == 0) {
            return 0;
        }
        if (n_bits < 0 || n_bits > 24 || m_error) {
            m_error = true;
            return 0;
        }
        while (m_bit_count < n_bits) {
            if (m_byte_pos >= m_size) {
                m_error = true;
                return 0;
            }
            m_bit_buf |= static_cast<uint64_t>(m_data[m_byte_pos++]) << m_bit_count;
            m_bit_count += 8;
        }
        const uint32_t val = static_cast<uint32_t>(m_bit_buf & ((1ULL << n_bits) - 1ULL));
        m_bit_buf >>= n_bits;
        m_bit_count -= n_bits;
        return val;
    }

    uint32_t PeekBits(int n_bits) {
        while (m_bit_count < n_bits && m_byte_pos < m_size) {
            m_bit_buf |= static_cast<uint64_t>(m_data[m_byte_pos++]) << m_bit_count;
            m_bit_count += 8;
        }
        if (m_bit_count < n_bits) {
            return static_cast<uint32_t>(m_bit_buf & ((1ULL << n_bits) - 1ULL));
        }
        return static_cast<uint32_t>(m_bit_buf & ((1ULL << n_bits) - 1ULL));
    }

    void ConsumeBits(int n_bits) {
        if (n_bits > m_bit_count) {
            m_error = true;
            return;
        }
        m_bit_buf >>= n_bits;
        m_bit_count -= n_bits;
    }

    int AvailableBits() const { return m_bit_count; }

private:
    const uint8_t* m_data = nullptr;
    size_t m_size = 0;
    size_t m_byte_pos = 0;
    uint64_t m_bit_buf = 0;
    int m_bit_count = 0;
    bool m_error = false;
};

struct Vp8lHuffmanTree {
    struct LutEntry {
        uint16_t symbol = 0;
        uint8_t bits = 0; // 0 means fall back to trie
    };

    struct TrieNode {
        int32_t children[2] = {-1, -1};
        int32_t symbol = -1;
    };

    bool is_single = false;
    uint16_t single_symbol = 0;
    std::array<LutEntry, kFastLutSize> lut{};
    std::vector<TrieNode> nodes;

    bool Build(const std::vector<uint8_t>& code_lengths) {
        const size_t alphabet_size = code_lengths.size();
        int non_zero = 0;
        uint16_t last_sym = 0;
        std::array<int, kMaxHuffmanBits + 1> count{};
        int max_len = 0;

        for (size_t i = 0; i < alphabet_size; ++i) {
            const uint8_t len = code_lengths[i];
            if (len > kMaxHuffmanBits) {
                return false;
            }
            if (len > 0) {
                ++non_zero;
                last_sym = static_cast<uint16_t>(i);
                ++count[len];
                if (len > max_len) {
                    max_len = len;
                }
            }
        }

        if (non_zero == 0) {
            return false;
        }
        if (non_zero == 1) {
            is_single = true;
            single_symbol = last_sym;
            return true;
        }

        // Compute canonical MSB codes and verify Kraft inequality.
        std::array<uint32_t, kMaxHuffmanBits + 1> next_code{};
        uint32_t code = 0;
        int remaining = 1;
        for (int len = 1; len <= kMaxHuffmanBits; ++len) {
            code = (code + static_cast<uint32_t>(count[len - 1])) << 1;
            next_code[len] = code;
            remaining = (remaining << 1) - count[len];
            if (remaining < 0) {
                return false;
            }
        }

        nodes.clear();
        nodes.emplace_back(); // root at index 0

        for (size_t sym = 0; sym < alphabet_size; ++sym) {
            const uint8_t len = code_lengths[sym];
            if (len == 0) {
                continue;
            }
            const uint32_t msb_code = next_code[len]++;
            // Reverse bits so LSB-first bitstream matches directly.
            uint32_t rev = 0;
            for (int b = 0; b < len; ++b) {
                rev = (rev << 1) | ((msb_code >> b) & 1U);
            }

            if (len <= kFastLutBits) {
                const uint32_t step = 1U << len;
                for (uint32_t slot = rev; slot < kFastLutSize; slot += step) {
                    lut[slot].symbol = static_cast<uint16_t>(sym);
                    lut[slot].bits = len;
                }
            }

            // Always populate trie as well for uniform fallback on > 8-bit codes.
            int32_t node_idx = 0;
            for (int b = 0; b < len; ++b) {
                const uint32_t bit = (rev >> b) & 1U;
                if (nodes[node_idx].children[bit] < 0) {
                    const int32_t next_idx = static_cast<int32_t>(nodes.size());
                    nodes[node_idx].children[bit] = next_idx;
                    nodes.emplace_back();
                }
                node_idx = nodes[node_idx].children[bit];
            }
            nodes[node_idx].symbol = static_cast<int32_t>(sym);
        }

        return true;
    }

    uint16_t ReadSymbol(Vp8lBitReader& br) const {
        if (is_single) {
            return single_symbol;
        }
        const uint32_t peek = br.PeekBits(kFastLutBits);
        const LutEntry& e = lut[peek];
        if (e.bits > 0 && br.AvailableBits() >= e.bits) {
            br.ConsumeBits(e.bits);
            return e.symbol;
        }
        int32_t node_idx = 0;
        while (node_idx >= 0 && static_cast<size_t>(node_idx) < nodes.size()) {
            if (nodes[node_idx].symbol >= 0) {
                return static_cast<uint16_t>(nodes[node_idx].symbol);
            }
            const uint32_t bit = br.ReadBits(1);
            if (br.HasError()) {
                return 0;
            }
            node_idx = nodes[node_idx].children[bit];
        }
        return 0;
    }
};

struct HTreeGroup {
    std::array<Vp8lHuffmanTree, 5> trees; // 0: Green+Len+Cache, 1: Red, 2: Blue, 3: Alpha, 4: Dist
};

bool ReadHuffmanCodeLengths(Vp8lBitReader& br, const Vp8lHuffmanTree& code_len_tree,
                            size_t alphabet_size, uint32_t max_symbol_limit,
                            std::vector<uint8_t>& out_lengths) {
    out_lengths.assign(alphabet_size, 0);
    size_t sym = 0;
    uint8_t prev_code_len = 8;
    uint32_t max_sym = max_symbol_limit;

    while (sym < alphabet_size) {
        if (max_sym-- == 0) {
            break;
        }
        const uint16_t code = code_len_tree.ReadSymbol(br);
        if (br.HasError()) {
            return false;
        }
        if (code < 16) {
            out_lengths[sym++] = static_cast<uint8_t>(code);
            if (code != 0) {
                prev_code_len = static_cast<uint8_t>(code);
            }
        } else {
            uint8_t repeat_val = 0;
            uint32_t repeat_count = 0;
            if (code == 16) {
                repeat_val = prev_code_len;
                repeat_count = 3U + br.ReadBits(2);
            } else if (code == 17) {
                repeat_val = 0;
                repeat_count = 3U + br.ReadBits(3);
            } else if (code == 18) {
                repeat_val = 0;
                repeat_count = 11U + br.ReadBits(7);
            } else {
                return false;
            }
            if (br.HasError() || sym + repeat_count > alphabet_size) {
                return false;
            }
            for (uint32_t r = 0; r < repeat_count; ++r) {
                out_lengths[sym++] = repeat_val;
            }
        }
    }
    return true;
}

bool ReadHuffmanCode(Vp8lBitReader& br, size_t alphabet_size, Vp8lHuffmanTree& out_tree) {
    if (alphabet_size == 0 || alphabet_size > 4096) {
        return false;
    }
    const uint32_t simple_code = br.ReadBits(1);
    if (br.HasError()) {
        return false;
    }

    if (simple_code == 1) {
        const uint32_t num_symbols = br.ReadBits(1) + 1U;
        const uint32_t is_first_8bits = br.ReadBits(1);
        const uint32_t sym0 = br.ReadBits(is_first_8bits ? 8 : 1);
        if (br.HasError() || sym0 >= alphabet_size) {
            return false;
        }
        std::vector<uint8_t> lengths(alphabet_size, 0);
        if (num_symbols == 1) {
            lengths[sym0] = 1;
            return out_tree.Build(lengths);
        }
        const uint32_t sym1 = br.ReadBits(8);
        if (br.HasError() || sym1 >= alphabet_size || sym0 == sym1) {
            return false;
        }
        lengths[sym0] = 1;
        lengths[sym1] = 1;
        return out_tree.Build(lengths);
    }

    static constexpr std::array<uint8_t, 19> kCodeLengthCodeOrder = {
        17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    const uint32_t num_code_lengths = br.ReadBits(4) + 4U;
    if (br.HasError() || num_code_lengths > kCodeLengthCodeOrder.size()) {
        return false;
    }

    std::vector<uint8_t> code_len_code_lengths(19, 0);
    for (uint32_t i = 0; i < num_code_lengths; ++i) {
        code_len_code_lengths[kCodeLengthCodeOrder[i]] = static_cast<uint8_t>(br.ReadBits(3));
    }
    if (br.HasError()) {
        return false;
    }

    Vp8lHuffmanTree code_len_tree;
    if (!code_len_tree.Build(code_len_code_lengths)) {
        return false;
    }

    uint32_t max_symbol = static_cast<uint32_t>(alphabet_size);
    const uint32_t use_max_symbol = br.ReadBits(1);
    if (br.HasError()) {
        return false;
    }
    if (use_max_symbol == 1) {
        const uint32_t length_nbits = 2U + 2U * br.ReadBits(3);
        max_symbol = 2U + br.ReadBits(static_cast<int>(length_nbits));
        if (br.HasError() || max_symbol > alphabet_size) {
            return false;
        }
    }

    std::vector<uint8_t> lengths;
    if (!ReadHuffmanCodeLengths(br, code_len_tree, alphabet_size, max_symbol, lengths)) {
        return false;
    }
    return out_tree.Build(lengths);
}

inline uint32_t GetCopyLengthOrDistance(Vp8lBitReader& br, uint32_t symbol) {
    if (symbol < 4U) {
        return symbol + 1U;
    }
    const uint32_t extra_bits = (symbol - 2U) >> 1;
    const uint32_t offset = (2U + (symbol & 1U)) << extra_bits;
    return offset + br.ReadBits(static_cast<int>(extra_bits)) + 1U;
}

int PlaneCodeToDistance(uint32_t width, uint32_t plane_code) {
    static constexpr std::array<int8_t, 120 * 2> kDistanceMap = {
        0, 1,   1, 0,   1, 1,   -1, 1,  0, 2,   2, 0,   1, 2,   -1, 2,  2, 1,   -2, 1,
        2, 2,   -2, 2,  0, 3,   3, 0,   1, 3,   -1, 3,  3, 1,   -3, 1,  2, 3,   -2, 3,
        3, 2,   -3, 2,  0, 4,   4, 0,   1, 4,   -1, 4,  4, 1,   -4, 1,  3, 3,   -3, 3,
        2, 4,   -2, 4,  4, 2,   -4, 2,  0, 5,   3, 4,   -3, 4,  4, 3,   -4, 3,  5, 0,
        1, 5,   -1, 5,  5, 1,   -5, 1,  2, 5,   -2, 5,  5, 2,   -5, 2,  4, 4,   -4, 4,
        3, 5,   -3, 5,  5, 3,   -5, 3,  0, 6,   6, 0,   1, 6,   -1, 6,  6, 1,   -6, 1,
        2, 6,   -2, 6,  6, 2,   -6, 2,  4, 5,   -4, 5,  5, 4,   -5, 4,  3, 6,   -3, 6,
        6, 3,   -6, 3,  0, 7,   7, 0,   1, 7,   -1, 7,  5, 5,   -5, 5,  7, 1,   -7, 1,
        4, 6,   -4, 6,  6, 4,   -6, 4,  2, 7,   -2, 7,  7, 2,   -7, 2,  3, 7,   -3, 7,
        7, 3,   -7, 3,  5, 6,   -5, 6,  6, 5,   -6, 5,  8, 0,   4, 7,   -4, 7,  7, 4,
        -7, 4,  8, 1,   8, 2,   6, 6,   -6, 6,  8, 3,   5, 7,   -5, 7,  7, 5,   -7, 5,
        8, 4,   6, 7,   -6, 7,  7, 6,   -7, 6,  8, 5,   7, 7,   -7, 7,  8, 6,   8, 7};
    if (plane_code > 120U) {
        return static_cast<int>(plane_code - 120U);
    }
    const uint32_t idx = (plane_code - 1U) * 2U;
    const int dx = kDistanceMap[idx];
    const int dy = kDistanceMap[idx + 1U];
    const int dist = dx + dy * static_cast<int>(width);
    return dist < 1 ? 1 : dist;
}

inline uint32_t AddPixels(uint32_t a, uint32_t b) {
    const uint32_t alpha = ((a >> 24) + (b >> 24)) & 0xFFU;
    const uint32_t red = (((a >> 16) & 0xFFU) + ((b >> 16) & 0xFFU)) & 0xFFU;
    const uint32_t green = (((a >> 8) & 0xFFU) + ((b >> 8) & 0xFFU)) & 0xFFU;
    const uint32_t blue = ((a & 0xFFU) + (b & 0xFFU)) & 0xFFU;
    return (alpha << 24) | (red << 16) | (green << 8) | blue;
}

inline uint32_t Average2(uint32_t a, uint32_t b) {
    return (a & b) + (((a ^ b) & 0xFEFEFEFEU) >> 1);
}

inline uint32_t SelectPredictor(uint32_t left, uint32_t top, uint32_t top_left) {
    const int pa0 = std::abs(static_cast<int>(top & 0xFFU) - static_cast<int>(top_left & 0xFFU));
    const int pa1 = std::abs(static_cast<int>((top >> 8) & 0xFFU) -
                             static_cast<int>((top_left >> 8) & 0xFFU));
    const int pa2 = std::abs(static_cast<int>((top >> 16) & 0xFFU) -
                             static_cast<int>((top_left >> 16) & 0xFFU));
    const int pa3 = std::abs(static_cast<int>(top >> 24) - static_cast<int>(top_left >> 24));

    const int pb0 = std::abs(static_cast<int>(left & 0xFFU) - static_cast<int>(top_left & 0xFFU));
    const int pb1 = std::abs(static_cast<int>((left >> 8) & 0xFFU) -
                             static_cast<int>((top_left >> 8) & 0xFFU));
    const int pb2 = std::abs(static_cast<int>((left >> 16) & 0xFFU) -
                             static_cast<int>((top_left >> 16) & 0xFFU));
    const int pb3 = std::abs(static_cast<int>(left >> 24) - static_cast<int>(top_left >> 24));

    return (pa0 + pa1 + pa2 + pa3) <= (pb0 + pb1 + pb2 + pb3) ? left : top;
}

inline uint32_t ClampAddSubtractFull(uint32_t left, uint32_t top, uint32_t top_left) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 24; shift += 8) {
        const int l = static_cast<int>((left >> shift) & 0xFFU);
        const int t = static_cast<int>((top >> shift) & 0xFFU);
        const int tl = static_cast<int>((top_left >> shift) & 0xFFU);
        out |= static_cast<uint32_t>(ClampU8(l + t - tl)) << shift;
    }
    return out;
}

inline uint32_t ClampAddSubtractHalf(uint32_t a, uint32_t b) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 24; shift += 8) {
        const int av = static_cast<int>((a >> shift) & 0xFFU);
        const int bv = static_cast<int>((b >> shift) & 0xFFU);
        out |= static_cast<uint32_t>(ClampU8(av + (av - bv) / 2)) << shift;
    }
    return out;
}

inline int8_t ColorTransformDelta(int8_t t, int8_t c) {
    return static_cast<int8_t>((static_cast<int>(t) * static_cast<int>(c)) >> 5);
}

struct Vp8lTransform {
    enum class Type : uint8_t {
        Predictor = 0,
        CrossColor = 1,
        SubtractGreen = 2,
        ColorIndexing = 3,
    };

    Type type = Type::SubtractGreen;
    uint32_t bits = 0;
    uint32_t xsize = 0; // original width before this transform
    uint32_t ysize = 0;
    std::vector<uint32_t> data;
};

bool DecodeImageStream(Vp8lBitReader& br, uint32_t width, uint32_t height, bool is_level0,
                       std::vector<uint32_t>& out_pixels) {
    if (width == 0 || height == 0 || width > kMaxWebpDim || height > kMaxWebpDim) {
        return false;
    }
    if (static_cast<uint64_t>(width) * height > kMaxWebpPixels) {
        return false;
    }

    uint32_t coded_width = width;
    std::vector<Vp8lTransform> transforms;
    uint32_t seen_transforms_mask = 0;

    while (is_level0) {
        const uint32_t has_transform = br.ReadBits(1);
        if (br.HasError()) {
            return false;
        }
        if (has_transform == 0) {
            break;
        }
        const uint32_t type_val = br.ReadBits(2);
        if (br.HasError() || (seen_transforms_mask & (1U << type_val)) != 0) {
            return false;
        }
        seen_transforms_mask |= (1U << type_val);

        Vp8lTransform tr;
        tr.type = static_cast<Vp8lTransform::Type>(type_val);
        tr.xsize = coded_width;
        tr.ysize = height;

        if (tr.type == Vp8lTransform::Type::Predictor ||
            tr.type == Vp8lTransform::Type::CrossColor) {
            tr.bits = br.ReadBits(3) + 2U;
            if (br.HasError()) {
                return false;
            }
            const uint32_t bw = DivRoundUp(coded_width, 1U << tr.bits);
            const uint32_t bh = DivRoundUp(height, 1U << tr.bits);
            if (!DecodeImageStream(br, bw, bh, false, tr.data)) {
                return false;
            }
        } else if (tr.type == Vp8lTransform::Type::ColorIndexing) {
            const uint32_t palette_size = br.ReadBits(8) + 1U;
            if (br.HasError()) {
                return false;
            }
            std::vector<uint32_t> palette;
            if (!DecodeImageStream(br, palette_size, 1U, false, palette)) {
                return false;
            }
            for (uint32_t i = 1; i < palette_size; ++i) {
                palette[i] = AddPixels(palette[i], palette[i - 1U]);
            }
            tr.data = std::move(palette);
            if (palette_size <= 2U) {
                tr.bits = 3;
            } else if (palette_size <= 4U) {
                tr.bits = 2;
            } else if (palette_size <= 16U) {
                tr.bits = 1;
            } else {
                tr.bits = 0;
            }
            coded_width = DivRoundUp(coded_width, 1U << tr.bits);
        }

        transforms.push_back(std::move(tr));
    }

    const uint32_t use_color_cache = br.ReadBits(1);
    if (br.HasError()) {
        return false;
    }
    uint32_t color_cache_bits = 0;
    std::vector<uint32_t> color_cache;
    if (use_color_cache == 1) {
        color_cache_bits = br.ReadBits(4);
        if (br.HasError() || color_cache_bits < 1U || color_cache_bits > 11U) {
            return false;
        }
        color_cache.assign(size_t{1} << color_cache_bits, 0U);
    }

    uint32_t huff_bits = 0;
    uint32_t huff_w = 1;
    std::vector<uint32_t> huff_image;
    uint32_t num_htree_groups = 1;

    if (is_level0) {
        const uint32_t use_meta_huffman = br.ReadBits(1);
        if (br.HasError()) {
            return false;
        }
        if (use_meta_huffman == 1) {
            huff_bits = br.ReadBits(3) + 2U;
            if (br.HasError()) {
                return false;
            }
            huff_w = DivRoundUp(coded_width, 1U << huff_bits);
            const uint32_t huff_h = DivRoundUp(height, 1U << huff_bits);
            if (!DecodeImageStream(br, huff_w, huff_h, false, huff_image)) {
                return false;
            }
            uint32_t max_group = 0;
            for (const uint32_t px : huff_image) {
                const uint32_t gid = (px >> 8) & 0xFFFFU;
                if (gid > max_group) {
                    max_group = gid;
                }
            }
            num_htree_groups = max_group + 1U;
            if (num_htree_groups > 65536U) {
                return false;
            }
        }
    }

    const size_t green_alphabet_size = 256U + 24U + color_cache.size();
    std::vector<HTreeGroup> htree_groups(num_htree_groups);
    for (uint32_t g = 0; g < num_htree_groups; ++g) {
        if (!ReadHuffmanCode(br, green_alphabet_size, htree_groups[g].trees[0]) ||
            !ReadHuffmanCode(br, 256U, htree_groups[g].trees[1]) ||
            !ReadHuffmanCode(br, 256U, htree_groups[g].trees[2]) ||
            !ReadHuffmanCode(br, 256U, htree_groups[g].trees[3]) ||
            !ReadHuffmanCode(br, 40U, htree_groups[g].trees[4])) {
            return false;
        }
    }

    const size_t total_pixels = static_cast<size_t>(coded_width) * height;
    std::vector<uint32_t> pixels(total_pixels, 0U);

    auto insert_cache = [&](uint32_t argb) {
        if (!color_cache.empty()) {
            const uint32_t hash = (0x1E35A7BDU * argb) >> (32U - color_cache_bits);
            color_cache[hash] = argb;
        }
    };

    size_t pos = 0;
    uint32_t x = 0;
    uint32_t y = 0;
    const uint32_t huff_mask = huff_image.empty() ? 0U : ((1U << huff_bits) - 1U);
    size_t current_group_idx = 0;

    while (pos < total_pixels) {
        if (!huff_image.empty() && ((x & huff_mask) == 0U || pos == 0U)) {
            const size_t h_idx =
                static_cast<size_t>(y >> huff_bits) * huff_w + (x >> huff_bits);
            current_group_idx = (h_idx < huff_image.size())
                                    ? ((huff_image[h_idx] >> 8) & 0xFFFFU)
                                    : 0U;
            if (current_group_idx >= htree_groups.size()) {
                return false;
            }
        }

        const HTreeGroup& grp = htree_groups[current_group_idx];
        const uint16_t sym = grp.trees[0].ReadSymbol(br);
        if (br.HasError()) {
            return false;
        }

        if (sym < 256U) {
            const uint32_t red = grp.trees[1].ReadSymbol(br);
            const uint32_t blue = grp.trees[2].ReadSymbol(br);
            const uint32_t alpha = grp.trees[3].ReadSymbol(br);
            if (br.HasError()) {
                return false;
            }
            const uint32_t argb =
                (alpha << 24) | (red << 16) | (static_cast<uint32_t>(sym) << 8) | blue;
            pixels[pos++] = argb;
            insert_cache(argb);
            if (++x == coded_width) {
                x = 0;
                ++y;
            }
        } else if (sym < 256U + 24U) {
            const uint32_t len = GetCopyLengthOrDistance(br, sym - 256U);
            const uint16_t dist_sym = grp.trees[4].ReadSymbol(br);
            if (br.HasError()) {
                return false;
            }
            const uint32_t plane_code = GetCopyLengthOrDistance(br, dist_sym);
            if (br.HasError()) {
                return false;
            }
            const int dist = PlaneCodeToDistance(coded_width, plane_code);
            if (dist <= 0 || static_cast<size_t>(dist) > pos || len == 0 ||
                pos + len > total_pixels) {
                return false;
            }
            for (uint32_t k = 0; k < len; ++k) {
                const uint32_t px = pixels[pos - static_cast<size_t>(dist)];
                pixels[pos++] = px;
                insert_cache(px);
            }
            x += len;
            while (x >= coded_width) {
                x -= coded_width;
                ++y;
            }
        } else {
            const size_t cache_idx = static_cast<size_t>(sym) - (256U + 24U);
            if (cache_idx >= color_cache.size()) {
                return false;
            }
            const uint32_t argb = color_cache[cache_idx];
            pixels[pos++] = argb;
            insert_cache(argb);
            if (++x == coded_width) {
                x = 0;
                ++y;
            }
        }
    }

    // Apply inverse transforms in reverse order.
    for (auto it = transforms.rbegin(); it != transforms.rend(); ++it) {
        const Vp8lTransform& tr = *it;
        if (tr.type == Vp8lTransform::Type::SubtractGreen) {
            for (uint32_t& px : pixels) {
                const uint32_t g = (px >> 8) & 0xFFU;
                const uint32_t r = (((px >> 16) & 0xFFU) + g) & 0xFFU;
                const uint32_t b = ((px & 0xFFU) + g) & 0xFFU;
                px = (px & 0xFF00FF00U) | (r << 16) | b;
            }
        } else if (tr.type == Vp8lTransform::Type::CrossColor) {
            const uint32_t tw = tr.xsize;
            const uint32_t th = tr.ysize;
            const uint32_t bw = DivRoundUp(tw, 1U << tr.bits);
            for (uint32_t py = 0; py < th; ++py) {
                const size_t row_off = static_cast<size_t>(py) * tw;
                const size_t block_row = static_cast<size_t>(py >> tr.bits) * bw;
                for (uint32_t px_x = 0; px_x < tw; ++px_x) {
                    const size_t b_idx = block_row + (px_x >> tr.bits);
                    if (b_idx >= tr.data.size()) {
                        return false;
                    }
                    const uint32_t elem = tr.data[b_idx];
                    const int8_t g2r = static_cast<int8_t>(elem & 0xFFU);
                    const int8_t g2b = static_cast<int8_t>((elem >> 8) & 0xFFU);
                    const int8_t r2b = static_cast<int8_t>((elem >> 16) & 0xFFU);

                    const uint32_t orig = pixels[row_off + px_x];
                    const uint32_t a = orig & 0xFF000000U;
                    const uint32_t r = (orig >> 16) & 0xFFU;
                    const uint32_t g = (orig >> 8) & 0xFFU;
                    const uint32_t b = orig & 0xFFU;

                    const uint32_t new_r = (r + static_cast<uint32_t>(
                        ColorTransformDelta(g2r, static_cast<int8_t>(g)))) & 0xFFU;
                    uint32_t new_b = (b + static_cast<uint32_t>(
                        ColorTransformDelta(g2b, static_cast<int8_t>(g)))) & 0xFFU;
                    new_b = (new_b + static_cast<uint32_t>(
                        ColorTransformDelta(r2b, static_cast<int8_t>(new_r)))) & 0xFFU;

                    pixels[row_off + px_x] = a | (new_r << 16) | (g << 8) | new_b;
                }
            }
        } else if (tr.type == Vp8lTransform::Type::Predictor) {
            const uint32_t tw = tr.xsize;
            const uint32_t th = tr.ysize;
            const uint32_t bw = DivRoundUp(tw, 1U << tr.bits);
            if (pixels.size() < static_cast<size_t>(tw) * th) {
                return false;
            }
            pixels[0] = AddPixels(pixels[0], 0xFF000000U);
            for (uint32_t px_x = 1; px_x < tw; ++px_x) {
                pixels[px_x] = AddPixels(pixels[px_x], pixels[px_x - 1U]);
            }
            for (uint32_t py = 1; py < th; ++py) {
                const size_t row_off = static_cast<size_t>(py) * tw;
                const size_t prev_off = static_cast<size_t>(py - 1U) * tw;
                const size_t block_row = static_cast<size_t>(py >> tr.bits) * bw;
                pixels[row_off] = AddPixels(pixels[row_off], pixels[prev_off]);
                for (uint32_t px_x = 1; px_x < tw; ++px_x) {
                    const size_t b_idx = block_row + (px_x >> tr.bits);
                    if (b_idx >= tr.data.size()) {
                        return false;
                    }
                    const uint32_t mode = (tr.data[b_idx] >> 8) & 0xFFU;
                    const uint32_t L = pixels[row_off + px_x - 1U];
                    const uint32_t T = pixels[prev_off + px_x];
                    const uint32_t TL = pixels[prev_off + px_x - 1U];
                    // When px_x == tw - 1, RFC 9649 defines TR as pixels[row_off] = pixels[p - tw + 1].
                    const uint32_t TR = pixels[prev_off + px_x + 1U];
                    uint32_t pred = 0;
                    switch (mode) {
                    case 0: pred = 0xFF000000U; break;
                    case 1: pred = L; break;
                    case 2: pred = T; break;
                    case 3: pred = TR; break;
                    case 4: pred = TL; break;
                    case 5: pred = Average2(Average2(L, TR), T); break;
                    case 6: pred = Average2(L, TL); break;
                    case 7: pred = Average2(L, T); break;
                    case 8: pred = Average2(TL, T); break;
                    case 9: pred = Average2(T, TR); break;
                    case 10: pred = Average2(Average2(L, TL), Average2(T, TR)); break;
                    case 11: pred = SelectPredictor(L, T, TL); break;
                    case 12: pred = ClampAddSubtractFull(L, T, TL); break;
                    case 13: pred = ClampAddSubtractHalf(Average2(L, T), TL); break;
                    default: return false;
                    }
                    pixels[row_off + px_x] = AddPixels(pixels[row_off + px_x], pred);
                }
            }
        } else if (tr.type == Vp8lTransform::Type::ColorIndexing) {
            const uint32_t tw = tr.xsize;
            const uint32_t th = tr.ysize;
            const uint32_t packed_w = DivRoundUp(tw, 1U << tr.bits);
            const uint32_t bits_per_pixel = 8U >> tr.bits;
            const uint32_t mask = (1U << bits_per_pixel) - 1U;
            std::vector<uint32_t> expanded(static_cast<size_t>(tw) * th, 0U);
            for (uint32_t py = 0; py < th; ++py) {
                const size_t src_row = static_cast<size_t>(py) * packed_w;
                const size_t dst_row = static_cast<size_t>(py) * tw;
                if (tr.bits == 0) {
                    for (uint32_t px_x = 0; px_x < tw; ++px_x) {
                        const uint32_t idx = (pixels[src_row + px_x] >> 8) & 0xFFU;
                        expanded[dst_row + px_x] =
                            (idx < tr.data.size()) ? tr.data[idx] : 0U;
                    }
                } else {
                    for (uint32_t px_x = 0; px_x < tw; ++px_x) {
                        const uint32_t packed_idx = px_x >> tr.bits;
                        const uint32_t sub_idx = px_x & ((1U << tr.bits) - 1U);
                        const uint32_t packed_green =
                            (pixels[src_row + packed_idx] >> 8) & 0xFFU;
                        const uint32_t idx =
                            (packed_green >> (sub_idx * bits_per_pixel)) & mask;
                        expanded[dst_row + px_x] =
                            (idx < tr.data.size()) ? tr.data[idx] : 0U;
                    }
                }
            }
            pixels = std::move(expanded);
        }
    }

    out_pixels = std::move(pixels);
    return true;
}

QImage ArgbPixelsToQImage(const std::vector<uint32_t>& pixels, uint32_t width, uint32_t height) {
    if (pixels.size() != static_cast<size_t>(width) * height) {
        return {};
    }
    QImage result(static_cast<int>(width), static_cast<int>(height), QImage::Format_RGBA8888);
    if (result.isNull()) {
        return {};
    }
    for (uint32_t y = 0; y < height; ++y) {
        uint8_t* dst = result.scanLine(static_cast<int>(y));
        const uint32_t* src = pixels.data() + static_cast<size_t>(y) * width;
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t argb = src[x];
            dst[x * 4U + 0U] = static_cast<uint8_t>((argb >> 16) & 0xFFU);
            dst[x * 4U + 1U] = static_cast<uint8_t>((argb >> 8) & 0xFFU);
            dst[x * 4U + 2U] = static_cast<uint8_t>(argb & 0xFFU);
            dst[x * 4U + 3U] = static_cast<uint8_t>((argb >> 24) & 0xFFU);
        }
    }
    return result;
}

QImage DecodeVp8lChunk(const uint8_t* vp8l_data, size_t vp8l_size) {
    if (!vp8l_data || vp8l_size < 5 || vp8l_data[0] != 0x2F) {
        return {};
    }
    const uint32_t header = ReadLe32(vp8l_data + 1);
    const uint32_t width = (header & 0x3FFFU) + 1U;
    const uint32_t height = ((header >> 14) & 0x3FFFU) + 1U;
    const uint32_t version = (header >> 29) & 0x7U;
    if (version != 0U || width == 0 || height == 0 || width > kMaxWebpDim ||
        height > kMaxWebpDim) {
        return {};
    }

    Vp8lBitReader br(vp8l_data + 5, vp8l_size - 5);
    std::vector<uint32_t> pixels;
    if (!DecodeImageStream(br, width, height, true, pixels)) {
        return {};
    }
    return ArgbPixelsToQImage(pixels, width, height);
}

bool DecodeAlphChunk(const uint8_t* alph_data, size_t alph_size, uint32_t width, uint32_t height,
                     std::vector<uint8_t>& out_alpha) {
    if (!alph_data || alph_size < 1 || width == 0 || height == 0 || width > kMaxWebpDim ||
        height > kMaxWebpDim) {
        return false;
    }
    const size_t total = static_cast<size_t>(width) * height;
    const uint8_t flags = alph_data[0];
    const uint8_t compression = flags & 0x03U;
    const uint8_t filter = (flags >> 2) & 0x03U;

    out_alpha.resize(total);
    if (compression == 0U) {
        if (alph_size - 1U < total) {
            return false;
        }
        std::memcpy(out_alpha.data(), alph_data + 1, total);
    } else if (compression == 1U) {
        // Compressed ALPH stores a raw VP8L stream without the 5-byte VP8L header;
        // alpha values live in the green channel of the decoded pixels.
        Vp8lBitReader br(alph_data + 1, alph_size - 1U);
        std::vector<uint32_t> pixels;
        if (!DecodeImageStream(br, width, height, true, pixels) || pixels.size() != total) {
            return false;
        }
        for (size_t i = 0; i < total; ++i) {
            out_alpha[i] = static_cast<uint8_t>((pixels[i] >> 8) & 0xFFU);
        }
    } else {
        return false;
    }

    if (filter == 0U) {
        return true;
    }
    if (filter == 1U) {
        for (uint32_t y = 0; y < height; ++y) {
            const size_t row = static_cast<size_t>(y) * width;
            if (y > 0) {
                out_alpha[row] = static_cast<uint8_t>(out_alpha[row] + out_alpha[row - width]);
            }
            for (uint32_t x = 1; x < width; ++x) {
                out_alpha[row + x] =
                    static_cast<uint8_t>(out_alpha[row + x] + out_alpha[row + x - 1U]);
            }
        }
    } else if (filter == 2U) {
        for (uint32_t x = 1; x < width; ++x) {
            out_alpha[x] = static_cast<uint8_t>(out_alpha[x] + out_alpha[x - 1U]);
        }
        for (uint32_t y = 1; y < height; ++y) {
            const size_t row = static_cast<size_t>(y) * width;
            const size_t prev = row - width;
            for (uint32_t x = 0; x < width; ++x) {
                out_alpha[row + x] =
                    static_cast<uint8_t>(out_alpha[row + x] + out_alpha[prev + x]);
            }
        }
    } else if (filter == 3U) {
        for (uint32_t x = 1; x < width; ++x) {
            out_alpha[x] = static_cast<uint8_t>(out_alpha[x] + out_alpha[x - 1U]);
        }
        for (uint32_t y = 1; y < height; ++y) {
            const size_t row = static_cast<size_t>(y) * width;
            const size_t prev = row - width;
            out_alpha[row] = static_cast<uint8_t>(out_alpha[row] + out_alpha[prev]);
            for (uint32_t x = 1; x < width; ++x) {
                const int pred = static_cast<int>(out_alpha[row + x - 1U]) +
                                 static_cast<int>(out_alpha[prev + x]) -
                                 static_cast<int>(out_alpha[prev + x - 1U]);
                out_alpha[row + x] =
                    static_cast<uint8_t>(out_alpha[row + x] + ClampU8(pred));
            }
        }
    }
    return true;
}

void ApplyAlphaPlaneToRgba8888(QImage& img, const std::vector<uint8_t>& alpha) {
    if (img.isNull() || img.format() != QImage::Format_RGBA8888) {
        return;
    }
    const uint32_t w = static_cast<uint32_t>(img.width());
    const uint32_t h = static_cast<uint32_t>(img.height());
    if (alpha.size() != static_cast<size_t>(w) * h) {
        return;
    }
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t* line = img.scanLine(static_cast<int>(y));
        const uint8_t* a_row = alpha.data() + static_cast<size_t>(y) * w;
        for (uint32_t x = 0; x < w; ++x) {
            line[x * 4U + 3U] = a_row[x];
        }
    }
}

QImage DecodeVp8WithFfmpeg(const uint8_t* vp8_data, size_t vp8_size) {
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_VP8);
    if (!codec) {
        return {};
    }
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    if (!ctx) {
        return {};
    }
    ctx->thread_count = 1;

    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    SwsContext* sws = nullptr;
    QImage result;

    auto cleanup = [&]() {
        if (sws) {
            sws_freeContext(sws);
        }
        if (pkt) {
            av_packet_free(&pkt);
        }
        if (frame) {
            av_frame_free(&frame);
        }
        if (ctx) {
            avcodec_free_context(&ctx);
        }
    };

    if (!frame || !pkt || avcodec_open2(ctx, codec, nullptr) < 0) {
        cleanup();
        return {};
    }

    // Allocate padded buffer per FFmpeg AV_INPUT_BUFFER_PADDING_SIZE requirement.
    std::vector<uint8_t> padded(vp8_size + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    std::memcpy(padded.data(), vp8_data, vp8_size);
    pkt->data = padded.data();
    pkt->size = static_cast<int>(vp8_size);

    int ret = avcodec_send_packet(ctx, pkt);
    if (ret == 0) {
        ret = avcodec_receive_frame(ctx, frame);
    }
    if (ret != 0 || frame->width <= 0 || frame->height <= 0 ||
        static_cast<uint32_t>(frame->width) > kMaxWebpDim ||
        static_cast<uint32_t>(frame->height) > kMaxWebpDim) {
        cleanup();
        return {};
    }

    result = QImage(frame->width, frame->height, QImage::Format_RGBA8888);
    if (result.isNull()) {
        cleanup();
        return {};
    }

    sws = sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                         frame->width, frame->height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr,
                         nullptr, nullptr);
    if (!sws) {
        cleanup();
        return {};
    }

    uint8_t* dst_data[4] = {result.bits(), nullptr, nullptr, nullptr};
    int dst_linesize[4] = {static_cast<int>(result.bytesPerLine()), 0, 0, 0};
    sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dst_data, dst_linesize);

    cleanup();
    return result;
}

#ifdef _WIN32
QImage DecodeWebpWithWic(const QByteArray& data) {
    const HRESULT hr_co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool need_uninit = SUCCEEDED(hr_co);

    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    QImage result;

    auto release_all = [&]() {
        if (converter) converter->Release();
        if (frame) frame->Release();
        if (decoder) decoder->Release();
        if (stream) stream->Release();
        if (factory) factory->Release();
        if (need_uninit) CoUninitialize();
    };

    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        !factory) {
        release_all();
        return {};
    }
    if (FAILED(factory->CreateStream(&stream)) || !stream) {
        release_all();
        return {};
    }
    if (FAILED(stream->InitializeFromMemory(
            reinterpret_cast<WICInProcPointer>(const_cast<char*>(data.constData())),
            static_cast<DWORD>(data.size())))) {
        release_all();
        return {};
    }
    if (FAILED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand,
                                                &decoder)) ||
        !decoder) {
        release_all();
        return {};
    }
    if (FAILED(decoder->GetFrame(0, &frame)) || !frame) {
        release_all();
        return {};
    }
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || w > kMaxWebpDim ||
        h > kMaxWebpDim) {
        release_all();
        return {};
    }
    if (FAILED(factory->CreateFormatConverter(&converter)) || !converter) {
        release_all();
        return {};
    }
    if (FAILED(converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        release_all();
        return {};
    }

    result = QImage(static_cast<int>(w), static_cast<int>(h), QImage::Format_RGBA8888);
    if (!result.isNull()) {
        if (FAILED(converter->CopyPixels(nullptr, static_cast<UINT>(result.bytesPerLine()),
                                         static_cast<UINT>(result.sizeInBytes()), result.bits()))) {
            result = QImage();
        }
    }

    release_all();
    return result;
}
#endif

} // namespace

QImage DecodeImageBytes(const QByteArray& data) {
    if (data.size() < 16) {
        return {};
    }

    // Fast path: native Qt formats (JPEG, PNG, GIF, BMP, ICO) and system qwebp plugin if installed.
    {
        QImage img;
        if (img.loadFromData(data)) {
            return img;
        }
    }

    if (IsWebpBuffer(data)) {
        const WebpChunks chunks = ParseWebpChunks(data);
        QImage img;
        if (chunks.vp8l_ptr) {
            img = DecodeVp8lChunk(chunks.vp8l_ptr, chunks.vp8l_sz);
        }
        if (img.isNull() && chunks.vp8_ptr) {
            img = DecodeVp8WithFfmpeg(chunks.vp8_ptr, chunks.vp8_sz);
            if (!img.isNull() && chunks.alph_ptr) {
                std::vector<uint8_t> alpha;
                if (DecodeAlphChunk(chunks.alph_ptr, chunks.alph_sz,
                                    static_cast<uint32_t>(img.width()),
                                    static_cast<uint32_t>(img.height()), alpha)) {
                    ApplyAlphaPlaneToRgba8888(img, alpha);
                }
            }
        }
        if (!img.isNull()) {
            return img;
        }

#ifdef _WIN32
        // Windows WIC fallback if WebP Image Extension is installed on the host.
        QImage wic_img = DecodeWebpWithWic(data);
        if (!wic_img.isNull()) {
            return wic_img;
        }
#endif
    }

    return {};
}

QPixmap DecodePixmapBytes(const QByteArray& data) {
    const QImage img = DecodeImageBytes(data);
    return img.isNull() ? QPixmap() : QPixmap::fromImage(img);
}

} // namespace StormImage
