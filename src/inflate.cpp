#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace as {

namespace {

constexpr int kMaxBits    = 15;
constexpr int kMaxLitLens = 288;
constexpr int kMaxDists   = 32;

constexpr std::array<uint16_t, 29> kLenBase = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};

constexpr std::array<uint8_t, 29> kLenExtra = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};

constexpr std::array<uint16_t, 30> kDistBase = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};

constexpr std::array<uint8_t, 30> kDistExtra = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

constexpr std::array<uint8_t, 19> kCodeLenOrder = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

struct BitReader {
    const uint8_t* data     = nullptr;
    size_t         size     = 0;
    size_t         byte_pos = 0;
    uint64_t       bit_buf  = 0;
    int            bit_cnt  = 0;

    explicit BitReader(std::span<const uint8_t> src)
        : data(src.data()), size(src.size()) {}

    void refill() {
        while (bit_cnt <= 56 && byte_pos < size) {
            bit_buf |= static_cast<uint64_t>(data[byte_pos++]) << bit_cnt;
            bit_cnt += 8;
        }
    }

    bool read_bits(int n, uint32_t& out) {
        if (n == 0) {
            out = 0;
            return true;
        }
        if (bit_cnt < n) {
            refill();
            if (bit_cnt < n) {
                return false;
            }
        }
        out = static_cast<uint32_t>(bit_buf & ((1ULL << n) - 1ULL));
        bit_buf >>= n;
        bit_cnt -= n;
        return true;
    }

    void align_to_byte() {
        const int discard = bit_cnt & 7;
        bit_buf >>= discard;
        bit_cnt -= discard;
    }

    bool read_aligned_u16(uint16_t& out) {
        uint32_t v = 0;
        if (!read_bits(16, v)) return false;
        out = static_cast<uint16_t>(v);
        return true;
    }

    bool read_aligned_bytes(uint8_t* dst, size_t count) {
        // Drain any whole bytes already sitting in bit_buf first
        size_t i = 0;
        while (i < count && bit_cnt >= 8) {
            dst[i++] = static_cast<uint8_t>(bit_buf & 0xFFu);
            bit_buf >>= 8;
            bit_cnt -= 8;
        }
        const size_t rem = count - i;
        if (rem > 0) {
            if (byte_pos + rem > size) return false;
            std::memcpy(dst + i, data + byte_pos, rem);
            byte_pos += rem;
        }
        return true;
    }
};

struct HuffmanTable {
    std::array<uint16_t, kMaxBits + 1> count{};
    std::array<uint16_t, kMaxLitLens>  symbols{};
    int                                max_len = 0;

    bool build(std::span<const uint8_t> lengths) {
        count.fill(0);
        max_len = 0;

        for (uint8_t len : lengths) {
            if (len > kMaxBits) {
                set_error("DEFLATE Huffman code length exceeds 15 bits");
                return false;
            }
            if (len > 0) {
                ++count[len];
                if (len > max_len) max_len = len;
            }
        }

        if (max_len == 0) {
            return true; // Empty table (e.g., unused distance tree)
        }

        // Check for oversubscribed tree
        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= count[len];
            if (left < 0) {
                set_error("DEFLATE Huffman tree is oversubscribed");
                return false;
            }
        }

        std::array<uint16_t, kMaxBits + 1> offsets{};
        for (int len = 1; len < kMaxBits; ++len) {
            offsets[len + 1] = static_cast<uint16_t>(offsets[len] + count[len]);
        }

        for (size_t sym = 0; sym < lengths.size(); ++sym) {
            const uint8_t len = lengths[sym];
            if (len != 0) {
                symbols[offsets[len]++] = static_cast<uint16_t>(sym);
            }
        }

        return true;
    }

    bool decode(BitReader& br, uint16_t& out_sym) const {
        if (max_len == 0) {
            set_error("DEFLATE attempted decode from empty Huffman table");
            return false;
        }

        int code  = 0;
        int first = 0;
        int index = 0;

        for (int len = 1; len <= max_len; ++len) {
            uint32_t bit = 0;
            if (!br.read_bits(1, bit)) {
                set_error("DEFLATE unexpected end of bitstream during Huffman decode");
                return false;
            }
            code |= static_cast<int>(bit);
            const int cnt = count[len];
            if (code - cnt < first) {
                out_sym = symbols[static_cast<size_t>(index + (code - first))];
                return true;
            }
            index += cnt;
            first = (first + cnt) << 1;
            code <<= 1;
        }

        set_error("DEFLATE invalid Huffman code");
        return false;
    }
};

void build_fixed_tables(HuffmanTable& litlen_table, HuffmanTable& dist_table) {
    std::array<uint8_t, kMaxLitLens> lit_lens{};
    for (int i = 0; i <= 143; ++i) lit_lens[i] = 8;
    for (int i = 144; i <= 255; ++i) lit_lens[i] = 9;
    for (int i = 256; i <= 279; ++i) lit_lens[i] = 7;
    for (int i = 280; i <= 287; ++i) lit_lens[i] = 8;

    std::array<uint8_t, kMaxDists> dist_lens{};
    dist_lens.fill(5);

    (void)litlen_table.build(lit_lens);
    (void)dist_table.build(dist_lens);
}

bool decode_dynamic_tables(BitReader& br, HuffmanTable& litlen_table, HuffmanTable& dist_table) {
    uint32_t hlit  = 0;
    uint32_t hdist = 0;
    uint32_t hclen = 0;
    if (!br.read_bits(5, hlit) || !br.read_bits(5, hdist) || !br.read_bits(4, hclen)) {
        set_error("DEFLATE truncated dynamic block header");
        return false;
    }

    const size_t num_lit   = hlit + 257u;
    const size_t num_dist  = hdist + 1u;
    const size_t num_clen  = hclen + 4u;

    if (num_lit > 286u || num_dist > 30u) {
        set_error("DEFLATE invalid dynamic Huffman table counts");
        return false;
    }

    std::array<uint8_t, 19> clen_lengths{};
    for (size_t i = 0; i < num_clen; ++i) {
        uint32_t v = 0;
        if (!br.read_bits(3, v)) {
            set_error("DEFLATE truncated code-length alphabet");
            return false;
        }
        clen_lengths[kCodeLenOrder[i]] = static_cast<uint8_t>(v);
    }

    HuffmanTable clen_table;
    if (!clen_table.build(clen_lengths)) {
        return false;
    }

    const size_t total_codes = num_lit + num_dist;
    std::array<uint8_t, kMaxLitLens + kMaxDists> all_lengths{};
    size_t idx = 0;

    while (idx < total_codes) {
        uint16_t sym = 0;
        if (!clen_table.decode(br, sym)) {
            return false;
        }

        if (sym < 16u) {
            all_lengths[idx++] = static_cast<uint8_t>(sym);
        } else if (sym <= 18u) {
            if (sym == 16u && idx == 0u) {
                set_error("DEFLATE repeat code 16 with no previous length");
                return false;
            }
            const int    extra_bits = (sym == 16u) ? 2 : (sym == 17u ? 3 : 7);
            const size_t base_rep   = (sym == 18u) ? 11u : 3u;
            uint32_t     extra      = 0;
            if (!br.read_bits(extra_bits, extra)) {
                set_error("DEFLATE truncated repeat count in dynamic header");
                return false;
            }
            const size_t repeat = base_rep + extra;
            if (idx + repeat > total_codes) {
                set_error("DEFLATE code-length repeat exceeds table size");
                return false;
            }
            const uint8_t fill_val = (sym == 16u) ? all_lengths[idx - 1u] : 0u;
            for (size_t r = 0; r < repeat; ++r) {
                all_lengths[idx++] = fill_val;
            }
        } else {
            set_error("DEFLATE invalid code-length symbol");
            return false;
        }
    }

    if (all_lengths[256] == 0) {
        set_error("DEFLATE missing end-of-block symbol (256)");
        return false;
    }

    if (!litlen_table.build(std::span<const uint8_t>(all_lengths.data(), num_lit))) {
        return false;
    }
    if (!dist_table.build(std::span<const uint8_t>(all_lengths.data() + num_lit, num_dist))) {
        return false;
    }
    return true;
}

bool decode_huffman_block(
    BitReader&          br,
    const HuffmanTable& litlen_table,
    const HuffmanTable& dist_table,
    std::vector<uint8_t>& out
) {
    for (;;) {
        uint16_t sym = 0;
        if (!litlen_table.decode(br, sym)) {
            return false;
        }

        if (sym < 256u) {
            out.push_back(static_cast<uint8_t>(sym));
        } else if (sym == 256u) {
            return true; // End of block
        } else {
            if (sym > 285u) {
                set_error("DEFLATE invalid length symbol");
                return false;
            }
            const size_t len_idx = sym - 257u;
            uint32_t extra_len = 0;
            if (!br.read_bits(kLenExtra[len_idx], extra_len)) {
                set_error("DEFLATE truncated length extra bits");
                return false;
            }
            const size_t match_len = static_cast<size_t>(kLenBase[len_idx]) + extra_len;

            uint16_t dist_sym = 0;
            if (!dist_table.decode(br, dist_sym)) {
                return false;
            }
            if (dist_sym >= 30u) {
                set_error("DEFLATE invalid distance symbol");
                return false;
            }

            uint32_t extra_dist = 0;
            if (!br.read_bits(kDistExtra[dist_sym], extra_dist)) {
                set_error("DEFLATE truncated distance extra bits");
                return false;
            }
            const size_t distance = static_cast<size_t>(kDistBase[dist_sym]) + extra_dist;
            if (distance == 0 || distance > out.size()) {
                set_error("DEFLATE LZ77 back-reference out of bounds");
                return false;
            }

            const size_t base_pos = out.size();
            out.resize(base_pos + match_len);
            for (size_t i = 0; i < match_len; ++i) {
                out[base_pos + i] = out[base_pos + i - distance];
            }
        }
    }
}

bool inflate_stream(std::span<const uint8_t> src, std::vector<uint8_t>& out, size_t* out_consumed_bytes) {
    out.clear();
    BitReader br(src);

    bool is_final = false;
    while (!is_final) {
        uint32_t bfinal = 0;
        uint32_t btype  = 0;
        if (!br.read_bits(1, bfinal) || !br.read_bits(2, btype)) {
            set_error("DEFLATE truncated block header");
            return false;
        }
        is_final = (bfinal != 0);

        if (btype == 0u) {
            br.align_to_byte();
            uint16_t len  = 0;
            uint16_t nlen = 0;
            if (!br.read_aligned_u16(len) || !br.read_aligned_u16(nlen)) {
                set_error("DEFLATE truncated stored block header");
                return false;
            }
            if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) {
                set_error("DEFLATE stored block LEN/NLEN mismatch");
                return false;
            }
            const size_t old_size = out.size();
            out.resize(old_size + len);
            if (len > 0 && !br.read_aligned_bytes(out.data() + old_size, len)) {
                set_error("DEFLATE truncated stored block payload");
                return false;
            }
        } else if (btype == 1u) {
            HuffmanTable litlen_table;
            HuffmanTable dist_table;
            build_fixed_tables(litlen_table, dist_table);
            if (!decode_huffman_block(br, litlen_table, dist_table, out)) {
                return false;
            }
        } else if (btype == 2u) {
            HuffmanTable litlen_table;
            HuffmanTable dist_table;
            if (!decode_dynamic_tables(br, litlen_table, dist_table)) {
                return false;
            }
            if (!decode_huffman_block(br, litlen_table, dist_table, out)) {
                return false;
            }
        } else {
            set_error("DEFLATE reserved block type (3)");
            return false;
        }
    }

    if (out_consumed_bytes) {
        br.align_to_byte();
        const size_t buffered_bytes = static_cast<size_t>(br.bit_cnt / 8);
        *out_consumed_bytes = br.byte_pos - buffered_bytes;
    }

    return true;
}

} // namespace

bool inflate_raw(std::span<const uint8_t> src, std::vector<uint8_t>& out) {
    clear_error();
    return inflate_stream(src, out, nullptr);
}

bool inflate_zlib(std::span<const uint8_t> src, std::vector<uint8_t>& out) {
    clear_error();
    out.clear();

    if (src.size() < 6u) {
        set_error("Zlib stream too short");
        return false;
    }

    const uint8_t cmf = src[0];
    const uint8_t flg = src[1];

    const uint8_t cm    = cmf & 0x0Fu;
    const uint8_t cinfo = (cmf >> 4) & 0x0Fu;
    const bool    fdict = (flg & 0x20u) != 0;

    if (cm != 8u) {
        set_error("Zlib unsupported compression method (expected DEFLATE=8)");
        return false;
    }
    if (cinfo > 7u) {
        set_error("Zlib invalid window size (CINFO > 7)");
        return false;
    }
    if (((static_cast<uint32_t>(cmf) << 8) | flg) % 31u != 0u) {
        set_error("Zlib header checksum failed");
        return false;
    }
    if (fdict) {
        set_error("Zlib preset dictionary (FDICT) is not supported");
        return false;
    }

    const std::span<const uint8_t> deflate_payload = src.subspan(2u, src.size() - 6u);
    size_t consumed = 0;
    if (!inflate_stream(deflate_payload, out, &consumed)) {
        out.clear();
        return false;
    }

    // Trailing big-endian Adler-32 sits immediately after the DEFLATE stream
    // (or at the last 4 bytes of src if there is no trailing padding)
    const size_t adler_off = 2u + consumed;
    if (adler_off + 4u > src.size()) {
        out.clear();
        set_error("Zlib truncated Adler-32 trailer");
        return false;
    }

    const uint32_t expected_adler =
        (static_cast<uint32_t>(src[adler_off]) << 24) |
        (static_cast<uint32_t>(src[adler_off + 1]) << 16) |
        (static_cast<uint32_t>(src[adler_off + 2]) << 8) |
        static_cast<uint32_t>(src[adler_off + 3]);

    const uint32_t actual_adler = adler32(out);
    if (actual_adler != expected_adler) {
        out.clear();
        set_error("Zlib Adler-32 checksum mismatch");
        return false;
    }

    return true;
}

} // namespace as
