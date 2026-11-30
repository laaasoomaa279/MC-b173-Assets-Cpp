#include "ogg_internal.hpp"

#include <algorithm>
#include <cstring>

namespace as::ogg {

bool parse_vorbis_codebook(BitReader& br, VorbisCodebook& cb);

namespace {

bool check_vorbis_header_magic(BitReader& br, uint8_t expected_type) {
    const uint32_t pkt_type = br.read_bits(8);
    if (br.overflow || pkt_type != expected_type) return false;

    static constexpr char kMagic[6] = {'v', 'o', 'r', 'b', 'i', 's'};
    for (int i = 0; i < 6; ++i) {
        if (br.read_bits(8) != static_cast<uint8_t>(kMagic[i]) || br.overflow) {
            return false;
        }
    }
    return true;
}

bool parse_floor(BitReader& br, const VorbisDecoder& dec, VorbisFloor& fl) {
    fl = VorbisFloor{};
    fl.type = static_cast<uint16_t>(br.read_bits(16));
    if (br.overflow) return false;

    if (fl.type == 0u) {
        auto& f0 = fl.f0;
        f0.order            = static_cast<uint8_t>(br.read_bits(8));
        f0.rate             = static_cast<uint16_t>(br.read_bits(16));
        f0.bark_map_size    = static_cast<uint16_t>(br.read_bits(16));
        f0.amplitude_bits   = static_cast<uint8_t>(br.read_bits(6));
        f0.amplitude_offset = static_cast<uint8_t>(br.read_bits(8));
        const uint32_t num_books = br.read_bits(4) + 1u;

        if (br.overflow || f0.order == 0u || f0.rate == 0u || f0.bark_map_size == 0u) {
            set_error("Vorbis Floor 0 invalid parameters");
            return false;
        }

        f0.book_list.resize(num_books);
        for (uint32_t i = 0; i < num_books; ++i) {
            const uint32_t bk = br.read_bits(8);
            if (br.overflow || bk >= dec.codebooks.size()) {
                set_error("Vorbis Floor 0 book index out of range");
                return false;
            }
            f0.book_list[i] = static_cast<uint8_t>(bk);
        }
        return true;
    }

    if (fl.type == 1u) {
        auto& f1 = fl.f1;
        f1.partitions = static_cast<uint8_t>(br.read_bits(5));
        if (br.overflow || f1.partitions > 31u) {
            set_error("Vorbis Floor 1 invalid partition count");
            return false;
        }

        int max_class = -1;
        for (uint8_t i = 0; i < f1.partitions; ++i) {
            f1.partition_class_list[i] = static_cast<uint8_t>(br.read_bits(4));
            if (static_cast<int>(f1.partition_class_list[i]) > max_class) {
                max_class = f1.partition_class_list[i];
            }
        }
        if (br.overflow || max_class >= 16) return false;

        for (int c = 0; c <= max_class; ++c) {
            f1.class_dimensions[static_cast<size_t>(c)] = static_cast<uint8_t>(br.read_bits(3) + 1u);
            f1.class_subclasses[static_cast<size_t>(c)] = static_cast<uint8_t>(br.read_bits(2));
            if (f1.class_subclasses[static_cast<size_t>(c)] > 0u) {
                const uint32_t mb = br.read_bits(8);
                if (br.overflow || mb >= dec.codebooks.size()) {
                    set_error("Vorbis Floor 1 masterbook out of range");
                    return false;
                }
                f1.class_masterbooks[static_cast<size_t>(c)] = static_cast<uint8_t>(mb);
            }
            const uint32_t sub_count = 1u << f1.class_subclasses[static_cast<size_t>(c)];
            for (uint32_t s = 0; s < sub_count; ++s) {
                const int32_t sb = static_cast<int32_t>(br.read_bits(8)) - 1;
                if (br.overflow || sb >= static_cast<int32_t>(dec.codebooks.size())) {
                    set_error("Vorbis Floor 1 subclass book out of range");
                    return false;
                }
                f1.subclass_books[static_cast<size_t>(c)][s] = static_cast<int16_t>(sb);
            }
        }

        f1.multiplier = static_cast<uint8_t>(br.read_bits(2) + 1u);
        f1.range_bits = static_cast<uint8_t>(br.read_bits(4));
        if (br.overflow || f1.range_bits > 15u) {
            set_error("Vorbis Floor 1 invalid range_bits");
            return false;
        }

        f1.x_list[0] = 0u;
        f1.x_list[1] = static_cast<uint16_t>(1u << f1.range_bits);
        f1.values    = 2u;

        for (uint8_t i = 0; i < f1.partitions; ++i) {
            const uint8_t cls = f1.partition_class_list[i];
            const uint8_t dim = f1.class_dimensions[cls];
            for (uint8_t j = 0; j < dim; ++j) {
                if (f1.values >= f1.x_list.size()) {
                    set_error("Vorbis Floor 1 x_list exceeds 65/66 entry limit");
                    return false;
                }
                f1.x_list[f1.values++] = static_cast<uint16_t>(br.read_bits(f1.range_bits));
                if (br.overflow) return false;
            }
        }

        // Precompute low/high neighbors and sorted order (Vorbis I §7.2.2)
        for (uint32_t i = 0; i < f1.values; ++i) {
            f1.sorted_order[i] = static_cast<uint8_t>(i);
        }
        std::sort(
            f1.sorted_order.begin(),
            f1.sorted_order.begin() + static_cast<ptrdiff_t>(f1.values),
            [&](uint8_t a, uint8_t b) { return f1.x_list[a] < f1.x_list[b]; }
        );

        for (uint32_t i = 1; i < f1.values; ++i) {
            if (f1.x_list[f1.sorted_order[i]] == f1.x_list[f1.sorted_order[i - 1u]]) {
                set_error("Vorbis Floor 1 duplicate x_list coordinate");
                return false;
            }
        }

        for (uint32_t i = 2; i < f1.values; ++i) {
            uint8_t  lo_idx = 0u;
            uint8_t  hi_idx = 1u;
            uint16_t lo_val = 0u;
            uint16_t hi_val = 0xFFFFu;
            const uint16_t xi = f1.x_list[i];

            for (uint32_t j = 0; j < i; ++j) {
                const uint16_t xj = f1.x_list[j];
                if (xj < xi && xj >= lo_val) {
                    lo_val = xj;
                    lo_idx = static_cast<uint8_t>(j);
                }
                if (xj > xi && xj <= hi_val) {
                    hi_val = xj;
                    hi_idx = static_cast<uint8_t>(j);
                }
            }
            f1.low_neighbor[i]  = lo_idx;
            f1.high_neighbor[i] = hi_idx;
        }
        return true;
    }

    set_error("Vorbis unsupported floor type");
    return false;
}

bool parse_residue(BitReader& br, const VorbisDecoder& dec, VorbisResidue& res) {
    res = VorbisResidue{};
    res.type = static_cast<uint16_t>(br.read_bits(16));
    if (br.overflow || res.type > 2u) {
        set_error("Vorbis unsupported residue type");
        return false;
    }

    res.begin           = br.read_bits(24);
    res.end             = br.read_bits(24);
    res.partition_size  = br.read_bits(24) + 1u;
    res.classifications = static_cast<uint8_t>(br.read_bits(6) + 1u);
    res.classbook       = static_cast<uint8_t>(br.read_bits(8));

    if (br.overflow || res.classifications > 64u || res.classbook >= dec.codebooks.size()) {
        set_error("Vorbis invalid residue header");
        return false;
    }

    for (uint8_t i = 0; i < res.classifications; ++i) {
        const uint32_t low_bits = br.read_bits(3);
        const uint32_t high_bits = (br.read_bit() != 0u) ? br.read_bits(5) : 0u;
        res.cascades[i] = static_cast<uint8_t>((high_bits << 3) | low_bits);
    }
    if (br.overflow) return false;

    for (uint8_t i = 0; i < res.classifications; ++i) {
        for (int s = 0; s < 8; ++s) {
            if ((res.cascades[i] & (1u << s)) != 0u) {
                const uint32_t bk = br.read_bits(8);
                if (br.overflow || bk >= dec.codebooks.size()) {
                    set_error("Vorbis residue book index out of range");
                    return false;
                }
                res.books[i][static_cast<size_t>(s)] = static_cast<int16_t>(bk);
            } else {
                res.books[i][static_cast<size_t>(s)] = -1;
            }
        }
    }

    return true;
}

bool parse_mapping(BitReader& br, const VorbisDecoder& dec, VorbisMapping& map) {
    map = VorbisMapping{};
    const uint32_t type = br.read_bits(16);
    if (br.overflow || type != 0u) {
        set_error("Vorbis unsupported mapping type");
        return false;
    }

    map.submaps = (br.read_bit() != 0u) ? static_cast<uint8_t>(br.read_bits(4) + 1u) : 1u;

    if (br.read_bit() != 0u) {
        const uint32_t steps = br.read_bits(8) + 1u;
        const int ch_bits = ilog(static_cast<int32_t>(dec.ident.channels) - 1);
        map.coupling_mag.resize(steps);
        map.coupling_ang.resize(steps);
        for (uint32_t i = 0; i < steps; ++i) {
            const uint32_t mag = br.read_bits(ch_bits);
            const uint32_t ang = br.read_bits(ch_bits);
            if (br.overflow || mag == ang || mag >= dec.ident.channels || ang >= dec.ident.channels) {
                set_error("Vorbis invalid channel coupling pair");
                return false;
            }
            map.coupling_mag[i] = static_cast<uint8_t>(mag);
            map.coupling_ang[i] = static_cast<uint8_t>(ang);
        }
    }

    if (br.read_bits(2) != 0u || br.overflow) {
        set_error("Vorbis non-zero mapping reserved field");
        return false;
    }

    map.mux.assign(dec.ident.channels, 0u);
    if (map.submaps > 1u) {
        for (uint8_t ch = 0; ch < dec.ident.channels; ++ch) {
            const uint32_t m = br.read_bits(4);
            if (br.overflow || m >= map.submaps) {
                set_error("Vorbis mapping mux out of range");
                return false;
            }
            map.mux[ch] = static_cast<uint8_t>(m);
        }
    }

    for (uint8_t i = 0; i < map.submaps; ++i) {
        (void)br.read_bits(8); // time configuration placeholder
        const uint32_t fl  = br.read_bits(8);
        const uint32_t res = br.read_bits(8);
        if (br.overflow || fl >= dec.floors.size() || res >= dec.residues.size()) {
            set_error("Vorbis mapping floor/residue index out of range");
            return false;
        }
        map.submap_floor[i]   = static_cast<uint8_t>(fl);
        map.submap_residue[i] = static_cast<uint8_t>(res);
    }

    return true;
}

} // namespace

bool vorbis_parse_ident(std::span<const uint8_t> packet, VorbisIdent& out) {
    out = VorbisIdent{};
    BitReader br(packet);

    if (!check_vorbis_header_magic(br, 1u)) {
        set_error("Vorbis identification header magic mismatch");
        return false;
    }

    out.version         = br.read_bits(32);
    out.channels        = static_cast<uint8_t>(br.read_bits(8));
    out.sample_rate     = br.read_bits(32);
    out.bitrate_max     = static_cast<int32_t>(br.read_bits(32));
    out.bitrate_nominal = static_cast<int32_t>(br.read_bits(32));
    out.bitrate_min     = static_cast<int32_t>(br.read_bits(32));

    const uint32_t bs0_exp = br.read_bits(4);
    const uint32_t bs1_exp = br.read_bits(4);
    const uint32_t framing = br.read_bit();

    if (br.overflow || out.version != 0u || out.channels == 0u || out.sample_rate == 0u) {
        set_error("Vorbis invalid identification header fields");
        return false;
    }
    if (bs0_exp < 6u || bs0_exp > 13u || bs1_exp < 6u || bs1_exp > 13u || bs0_exp > bs1_exp) {
        set_error("Vorbis invalid blocksize exponents");
        return false;
    }
    if (framing != 1u) {
        set_error("Vorbis identification header framing bit is 0");
        return false;
    }

    out.blocksize_0 = static_cast<uint16_t>(1u << bs0_exp);
    out.blocksize_1 = static_cast<uint16_t>(1u << bs1_exp);
    return true;
}

bool vorbis_parse_comment(std::span<const uint8_t> packet) {
    BitReader br(packet);
    if (!check_vorbis_header_magic(br, 3u)) {
        set_error("Vorbis comment header magic mismatch");
        return false;
    }

    const uint32_t vendor_len = br.read_bits(32);
    if (br.overflow || static_cast<uint64_t>(vendor_len) * 8u > br.bits_left()) {
        set_error("Vorbis comment vendor string truncated");
        return false;
    }
    for (uint32_t i = 0; i < vendor_len; ++i) {
        (void)br.read_bits(8);
    }

    const uint32_t comment_count = br.read_bits(32);
    if (br.overflow) {
        set_error("Vorbis comment list count truncated");
        return false;
    }
    for (uint32_t i = 0; i < comment_count; ++i) {
        const uint32_t len = br.read_bits(32);
        if (br.overflow || static_cast<uint64_t>(len) * 8u > br.bits_left()) {
            set_error("Vorbis user comment truncated");
            return false;
        }
        for (uint32_t j = 0; j < len; ++j) {
            (void)br.read_bits(8);
        }
    }

    if (br.read_bit() != 1u || br.overflow) {
        set_error("Vorbis comment header framing bit is 0");
        return false;
    }
    return true;
}

bool vorbis_parse_setup(std::span<const uint8_t> packet, VorbisDecoder& dec) {
    BitReader br(packet);
    if (!check_vorbis_header_magic(br, 5u)) {
        set_error("Vorbis setup header magic mismatch");
        return false;
    }

    // 1. Codebooks
    const uint32_t cb_count = br.read_bits(8) + 1u;
    if (br.overflow) return false;
    dec.codebooks.resize(cb_count);
    for (uint32_t i = 0; i < cb_count; ++i) {
        if (!parse_vorbis_codebook(br, dec.codebooks[i])) return false;
    }

    // 2. Time-domain transforms (placeholders must be 0)
    const uint32_t time_count = br.read_bits(6) + 1u;
    for (uint32_t i = 0; i < time_count; ++i) {
        if (br.read_bits(16) != 0u || br.overflow) {
            set_error("Vorbis non-zero time-domain transform placeholder");
            return false;
        }
    }

    // 3. Floors
    const uint32_t floor_count = br.read_bits(6) + 1u;
    dec.floors.resize(floor_count);
    for (uint32_t i = 0; i < floor_count; ++i) {
        if (!parse_floor(br, dec, dec.floors[i])) return false;
    }

    // 4. Residues
    const uint32_t res_count = br.read_bits(6) + 1u;
    dec.residues.resize(res_count);
    for (uint32_t i = 0; i < res_count; ++i) {
        if (!parse_residue(br, dec, dec.residues[i])) return false;
    }

    // 5. Mappings
    const uint32_t map_count = br.read_bits(6) + 1u;
    dec.mappings.resize(map_count);
    for (uint32_t i = 0; i < map_count; ++i) {
        if (!parse_mapping(br, dec, dec.mappings[i])) return false;
    }

    // 6. Modes
    const uint32_t mode_count = br.read_bits(6) + 1u;
    dec.modes.resize(mode_count);
    for (uint32_t i = 0; i < mode_count; ++i) {
        auto& m = dec.modes[i];
        m.blockflag     = (br.read_bit() != 0u);
        m.windowtype    = static_cast<uint16_t>(br.read_bits(16));
        m.transformtype = static_cast<uint16_t>(br.read_bits(16));
        m.mapping       = static_cast<uint8_t>(br.read_bits(8));
        if (br.overflow || m.windowtype != 0u || m.transformtype != 0u || m.mapping >= dec.mappings.size()) {
            set_error("Vorbis invalid mode configuration");
            return false;
        }
    }

    if (br.read_bit() != 1u || br.overflow) {
        set_error("Vorbis setup header framing bit is 0");
        return false;
    }
    return true;
}

} // namespace as::ogg
