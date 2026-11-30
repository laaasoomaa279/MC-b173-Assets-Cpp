#include "ogg_internal.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace as::ogg {

namespace {

uint32_t lookup1_values(uint32_t entries, uint32_t dimensions) noexcept {
    if (dimensions == 0u || entries == 0u) return 0u;
    uint32_t r = static_cast<uint32_t>(
        std::floor(std::pow(static_cast<double>(entries), 1.0 / static_cast<double>(dimensions)))
    );

    auto pow_leq = [&](uint32_t base) -> bool {
        uint64_t acc = 1u;
        for (uint32_t d = 0; d < dimensions; ++d) {
            if (base > 0u && acc > entries / base) return false;
            acc *= base;
        }
        return acc <= entries;
    };

    while (pow_leq(r + 1u)) ++r;
    while (r > 0u && !pow_leq(r)) --r;
    return r;
}

uint32_t bit_reverse_n(uint32_t code, uint8_t len) noexcept {
    uint32_t rev = 0u;
    for (uint8_t i = 0; i < len; ++i) {
        rev = (rev << 1) | (code & 1u);
        code >>= 1;
    }
    return rev;
}

bool build_huffman_tree(VorbisCodebook& cb, const std::vector<uint8_t>& lengths) {
    cb.huff_nodes.clear();
    cb.fast_sym.fill(-1);
    cb.fast_len.fill(0u);

    uint32_t used_count = 0u;
    uint32_t single_sym = 0u;
    uint8_t  single_len = 0u;
    for (uint32_t i = 0; i < lengths.size(); ++i) {
        if (lengths[i] > 0u) {
            if (lengths[i] > 32u) {
                set_error("Vorbis codebook codeword length exceeds 32 bits");
                return false;
            }
            ++used_count;
            single_sym = i;
            single_len = lengths[i];
        }
    }

    if (used_count == 0u) {
        return true; // Unused codebook is legal if never referenced
    }

    // Special Vorbis I §3.2.1 case: single-entry codebook with length 1
    if (used_count == 1u) {
        if (single_len != 1u) {
            set_error("Vorbis single-entry codebook must have length 1");
            return false;
        }
        cb.huff_nodes.push_back(HuffNode{-(static_cast<int32_t>(single_sym) + 2), -1});
        for (uint32_t idx = 0; idx < (1u << VorbisCodebook::kFastBits); idx += 2u) {
            cb.fast_sym[idx] = static_cast<int32_t>(single_sym);
            cb.fast_len[idx] = 1u;
        }
        return true;
    }

    std::array<uint32_t, 33> marker{};
    std::vector<uint32_t> codewords(lengths.size(), 0u);

    for (uint32_t sym = 0; sym < lengths.size(); ++sym) {
        const uint8_t len = lengths[sym];
        if (len == 0u) continue;

        uint32_t entry = marker[len];
        if (len < 32u && (entry >> len) != 0u) {
            set_error("Vorbis codebook Huffman tree is oversubscribed");
            return false;
        }
        codewords[sym] = entry;

        for (int j = len; j > 0; --j) {
            if ((marker[static_cast<size_t>(j)] & 1u) != 0u) {
                if (j == 1) {
                    ++marker[1];
                } else {
                    marker[static_cast<size_t>(j)] = marker[static_cast<size_t>(j - 1)] << 1;
                }
                break;
            }
            ++marker[static_cast<size_t>(j)];
        }
        for (int j = len + 1; j <= 32; ++j) {
            if ((marker[static_cast<size_t>(j)] >> 1) == entry) {
                entry = marker[static_cast<size_t>(j)];
                marker[static_cast<size_t>(j)] = marker[static_cast<size_t>(j - 1)] << 1;
            } else {
                break;
            }
        }
    }

    // Verify tree is not underpopulated (all branches closed)
    for (int j = 1; j <= 32; ++j) {
        const uint32_t mask = (j == 32) ? 0xFFFFFFFFu : ((1u << j) - 1u);
        if ((marker[static_cast<size_t>(j)] & mask) != 0u) {
            set_error("Vorbis codebook Huffman tree is underpopulated/invalid");
            return false;
        }
    }

    cb.huff_nodes.clear();
    cb.huff_nodes.push_back(HuffNode{-1, -1});

    for (uint32_t sym = 0; sym < lengths.size(); ++sym) {
        const uint8_t len = lengths[sym];
        if (len == 0u) continue;
        const uint32_t code = codewords[sym];

        // Insert into binary tree (MSB of codeword is first bit read from BitReader)
        int32_t node = 0;
        for (int b = static_cast<int>(len) - 1; b >= 0; --b) {
            const uint32_t bit = (code >> b) & 1u;
            int32_t& child = (bit == 0u) ? cb.huff_nodes[static_cast<size_t>(node)].left
                                         : cb.huff_nodes[static_cast<size_t>(node)].right;
            if (b == 0) {
                if (child != -1) {
                    set_error("Vorbis codebook Huffman prefix collision");
                    return false;
                }
                child = -(static_cast<int32_t>(sym) + 2);
            } else {
                if (child == -1) {
                    const int32_t next_idx = static_cast<int32_t>(cb.huff_nodes.size());
                    child = next_idx;
                    cb.huff_nodes.push_back(HuffNode{-1, -1});
                    node = next_idx;
                } else if (child < -1) {
                    set_error("Vorbis codebook Huffman prefix collision");
                    return false;
                } else {
                    node = child;
                }
            }
        }

        // Populate fast lookup table for short codes (<= kFastBits)
        if (len <= VorbisCodebook::kFastBits) {
            const uint32_t rev  = bit_reverse_n(code, len);
            const uint32_t step = 1u << len;
            for (uint32_t idx = rev; idx < (1u << VorbisCodebook::kFastBits); idx += step) {
                cb.fast_sym[idx] = static_cast<int32_t>(sym);
                cb.fast_len[idx] = len;
            }
        }
    }

    return true;
}

} // namespace

float float32_unpack(uint32_t x) {
    int32_t        mantissa = static_cast<int32_t>(x & 0x1FFFFFu);
    const uint32_t sign     = x & 0x80000000u;
    const int32_t  exponent = static_cast<int32_t>((x & 0x7FE00000u) >> 21);
    if (sign != 0u) {
        mantissa = -mantissa;
    }
    return std::ldexp(static_cast<float>(mantissa), exponent - 788);
}

bool parse_vorbis_codebook(BitReader& br, VorbisCodebook& cb) {
    cb = VorbisCodebook{};

    const uint32_t sync = br.read_bits(24);
    if (br.overflow || sync != 0x564342u) { // "BCV"
        set_error("Vorbis codebook sync pattern mismatch");
        return false;
    }

    cb.dimensions = static_cast<uint16_t>(br.read_bits(16));
    cb.entries    = br.read_bits(24);
    if (br.overflow || cb.entries > (1u << 20)) {
        set_error("Vorbis codebook dimensions/entries invalid");
        return false;
    }

    std::vector<uint8_t> lengths(cb.entries, 0u);
    const uint32_t ordered = br.read_bit();

    if (ordered == 0u) {
        const uint32_t sparse = br.read_bit();
        for (uint32_t i = 0; i < cb.entries; ++i) {
            if (sparse != 0u) {
                if (br.read_bit() != 0u) {
                    lengths[i] = static_cast<uint8_t>(br.read_bits(5) + 1u);
                } else {
                    lengths[i] = 0u;
                }
            } else {
                lengths[i] = static_cast<uint8_t>(br.read_bits(5) + 1u);
            }
            if (br.overflow) {
                set_error("Vorbis truncated unordered codebook lengths");
                return false;
            }
        }
    } else {
        uint32_t cur_len   = br.read_bits(5) + 1u;
        uint32_t cur_entry = 0u;
        while (cur_entry < cb.entries) {
            const int      bits = ilog(static_cast<int32_t>(cb.entries - cur_entry));
            const uint32_t num  = br.read_bits(bits);
            if (br.overflow || cur_len > 32u || cur_entry + num > cb.entries) {
                set_error("Vorbis invalid ordered codebook length run");
                return false;
            }
            for (uint32_t j = 0; j < num; ++j) {
                lengths[cur_entry++] = static_cast<uint8_t>(cur_len);
            }
            ++cur_len;
        }
    }

    if (!build_huffman_tree(cb, lengths)) {
        return false;
    }

    cb.lookup_type = static_cast<uint8_t>(br.read_bits(4));
    if (br.overflow || cb.lookup_type > 2u) {
        set_error("Vorbis unsupported codebook lookup type");
        return false;
    }

    if (cb.lookup_type == 1u || cb.lookup_type == 2u) {
        const float    min_val    = float32_unpack(br.read_bits(32));
        const float    delta_val  = float32_unpack(br.read_bits(32));
        const uint32_t value_bits = br.read_bits(4) + 1u;
        const bool     seq_p      = (br.read_bit() != 0u);

        if (br.overflow || cb.dimensions == 0u) {
            set_error("Vorbis invalid codebook VQ header");
            return false;
        }

        const uint32_t lookup_vals = (cb.lookup_type == 1u)
            ? lookup1_values(cb.entries, cb.dimensions)
            : (cb.entries * static_cast<uint32_t>(cb.dimensions));

        std::vector<uint32_t> multiplicands(lookup_vals, 0u);
        for (uint32_t i = 0; i < lookup_vals; ++i) {
            multiplicands[i] = br.read_bits(static_cast<int>(value_bits));
            if (br.overflow) {
                set_error("Vorbis truncated codebook multiplicands");
                return false;
            }
        }

        const size_t total_floats = static_cast<size_t>(cb.entries) * static_cast<size_t>(cb.dimensions);
        cb.vq_values.assign(total_floats, 0.0f);

        if (cb.lookup_type == 1u) {
            if (lookup_vals == 0u) {
                set_error("Vorbis codebook lookup1_values is zero");
                return false;
            }
            for (uint32_t e = 0; e < cb.entries; ++e) {
                float    last = 0.0f;
                uint32_t div  = 1u;
                for (uint32_t d = 0; d < cb.dimensions; ++d) {
                    const uint32_t off = (e / div) % lookup_vals;
                    const float    val = static_cast<float>(multiplicands[off]) * delta_val + min_val + last;
                    cb.vq_values[static_cast<size_t>(e) * cb.dimensions + d] = val;
                    if (seq_p) last = val;
                    div *= lookup_vals;
                }
            }
        } else {
            for (uint32_t e = 0; e < cb.entries; ++e) {
                float last = 0.0f;
                const size_t base = static_cast<size_t>(e) * cb.dimensions;
                for (uint32_t d = 0; d < cb.dimensions; ++d) {
                    const float val = static_cast<float>(multiplicands[base + d]) * delta_val + min_val + last;
                    cb.vq_values[base + d] = val;
                    if (seq_p) last = val;
                }
            }
        }
    }

    return true;
}

int32_t codebook_decode_scalar(const VorbisCodebook& cb, BitReader& br) {
    if (br.overflow || cb.huff_nodes.empty()) {
        br.overflow = true;
        return -1;
    }

    br.refill();
    if (br.bit_cnt == 0) {
        br.overflow = true;
        return -1;
    }

    const uint32_t peek = static_cast<uint32_t>(br.bit_buf & ((1u << VorbisCodebook::kFastBits) - 1u));
    const uint8_t  flen = cb.fast_len[peek];
    if (flen > 0u) {
        if (br.bit_cnt < static_cast<int>(flen)) {
            br.overflow = true;
            return -1;
        }
        br.bit_buf >>= flen;
        br.bit_cnt -= flen;
        return cb.fast_sym[peek];
    }

    int32_t node = 0;
    for (;;) {
        const uint32_t bit = br.read_bit();
        if (br.overflow) return -1;
        const int32_t child = (bit == 0u) ? cb.huff_nodes[static_cast<size_t>(node)].left
                                          : cb.huff_nodes[static_cast<size_t>(node)].right;
        if (child == -1) {
            br.overflow = true;
            return -1;
        }
        if (child <= -2) {
            return -(child + 2);
        }
        node = child;
    }
}

const float* codebook_decode_vq(const VorbisCodebook& cb, BitReader& br) {
    const int32_t sym = codebook_decode_scalar(cb, br);
    if (sym < 0 || br.overflow || cb.vq_values.empty()) {
        return nullptr;
    }
    const size_t off = static_cast<size_t>(sym) * static_cast<size_t>(cb.dimensions);
    if (off + cb.dimensions > cb.vq_values.size()) {
        return nullptr;
    }
    return cb.vq_values.data() + off;
}

} // namespace as::ogg
