#include "ogg_internal.hpp"

#include <algorithm>
#include <cstring>

namespace as::ogg {

bool vorbis_decode_floor(
    const VorbisDecoder& dec,
    const VorbisFloor&   floor,
    BitReader&           br,
    uint16_t             n2,
    float*               out_floor
);

void vorbis_decode_residue(
    const VorbisDecoder&      dec,
    const VorbisResidue&      res,
    BitReader&                br,
    uint16_t                  n2,
    std::span<float* const>   ch_ptrs,
    std::span<const uint8_t>  do_not_decode
);

namespace {

void apply_vorbis_window(
    const VorbisDecoder& dec,
    const MdctPlan&      plan,
    bool                 is_long,
    bool                 prev_flag,
    bool                 next_flag,
    float*               samples
) {
    const size_t n   = plan.n;
    const size_t n2  = n / 2u;
    const size_t bs0 = dec.ident.blocksize_0;

    // Left half [0 .. n/2 - 1]
    if (is_long && !prev_flag) {
        const size_t left_start = n / 4u - bs0 / 4u;
        const size_t left_end   = n / 4u + bs0 / 4u;
        for (size_t i = 0; i < left_start; ++i) {
            samples[i] = 0.0f;
        }
        for (size_t i = left_start; i < left_end; ++i) {
            samples[i] *= dec.mdct_short.window[i - left_start];
        }
        // [left_end .. n2 - 1] multiplied by 1.0f
    } else {
        for (size_t i = 0; i < n2; ++i) {
            samples[i] *= plan.window[i];
        }
    }

    // Right half [n/2 .. n - 1]
    if (is_long && !next_flag) {
        const size_t right_start = 3u * n / 4u - bs0 / 4u;
        const size_t right_end   = 3u * n / 4u + bs0 / 4u;
        // [n2 .. right_start - 1] multiplied by 1.0f
        for (size_t i = right_start; i < right_end; ++i) {
            samples[i] *= dec.mdct_short.window[bs0 / 2u - 1u - (i - right_start)];
        }
        for (size_t i = right_end; i < n; ++i) {
            samples[i] = 0.0f;
        }
    } else {
        for (size_t i = n2; i < n; ++i) {
            samples[i] *= plan.window[n - 1u - i];
        }
    }
}

} // namespace

bool vorbis_decoder_init(VorbisDecoder& dec, std::span<const uint8_t> raw_ogg) {
    dec = VorbisDecoder{};
    dec.demux.init(raw_ogg);

    // Packet #1: Identification header
    if (!ogg_next_packet(dec.demux, dec.packet_buf)) {
        set_error("Ogg Vorbis missing identification header packet");
        return false;
    }
    if (!vorbis_parse_ident(dec.packet_buf, dec.ident)) {
        return false;
    }

    // Packet #2: Comment header
    if (!ogg_next_packet(dec.demux, dec.packet_buf)) {
        set_error("Ogg Vorbis missing comment header packet");
        return false;
    }
    if (!vorbis_parse_comment(dec.packet_buf)) {
        return false;
    }

    // Packet #3: Setup header
    if (!ogg_next_packet(dec.demux, dec.packet_buf)) {
        set_error("Ogg Vorbis missing setup header packet");
        return false;
    }
    if (!vorbis_parse_setup(dec.packet_buf, dec)) {
        return false;
    }

    dec.first_audio_cursor = dec.demux.cursor;
    dec.total_frames       = ogg_scan_total_samples(raw_ogg, dec.demux.target_serial);

    mdct_init(dec.mdct_short, dec.ident.blocksize_0);
    mdct_init(dec.mdct_long,  dec.ident.blocksize_1);

    const size_t ch      = dec.ident.channels;
    dec.channel_stride   = dec.ident.blocksize_1;
    const size_t half_bs = static_cast<size_t>(dec.channel_stride) / 2u;

    dec.prev_right_half.assign(ch * half_bs, 0.0f);
    dec.channel_buf.assign(ch * dec.channel_stride, 0.0f);
    dec.floor_buf.assign(ch * half_bs, 0.0f);
    dec.no_residue.assign(ch, 0u);
    dec.mdct_scratch.assign(dec.channel_stride, 0.0f);

    dec.has_prev_window = false;
    dec.prev_blocksize  = 0u;
    dec.decoded_frames  = 0u;
    dec.initialized     = true;
    dec.eof             = false;
    return true;
}

bool vorbis_decoder_rewind(VorbisDecoder& dec) {
    if (!dec.initialized) {
        set_error("Vorbis decoder is not initialized");
        return false;
    }

    dec.demux.reset();
    // Skip the 3 Vorbis header packets (handles both page-aligned and mid-page audio start)
    for (int i = 0; i < 3; ++i) {
        if (!ogg_next_packet(dec.demux, dec.packet_buf)) {
            set_error("Failed to skip Vorbis headers during rewind");
            return false;
        }
    }

    std::fill(dec.prev_right_half.begin(), dec.prev_right_half.end(), 0.0f);
    dec.has_prev_window = false;
    dec.prev_blocksize  = 0u;
    dec.decoded_frames  = 0u;
    dec.eof             = false;
    return true;
}

bool vorbis_decode_next_packet(VorbisDecoder& dec, std::vector<float>& out_interleaved_pcm) {
    out_interleaved_pcm.clear();
    if (!dec.initialized || dec.eof) {
        return false;
    }

    for (;;) {
        if (!ogg_next_packet(dec.demux, dec.packet_buf)) {
            dec.eof = true;
            return false;
        }
        if (dec.packet_buf.empty()) {
            continue;
        }

        BitReader br(dec.packet_buf);
        // Leading packet type bit must be 0 for audio packets
        if (br.read_bit() != 0u || br.overflow) {
            continue;
        }

        const int mode_bits = ilog(static_cast<int32_t>(dec.modes.size()) - 1);
        const uint32_t mode_num = br.read_bits(mode_bits);
        if (br.overflow || mode_num >= dec.modes.size()) {
            continue;
        }

        const auto& mode = dec.modes[mode_num];
        const auto& map  = dec.mappings[mode.mapping];
        const bool  is_long = mode.blockflag;
        const uint16_t n    = is_long ? dec.ident.blocksize_1 : dec.ident.blocksize_0;
        const uint16_t n2   = static_cast<uint16_t>(n / 2u);
        const auto& plan    = is_long ? dec.mdct_long : dec.mdct_short;

        bool prev_window_flag = false;
        bool next_window_flag = false;
        if (is_long) {
            prev_window_flag = (br.read_bit() != 0u);
            next_window_flag = (br.read_bit() != 0u);
            if (br.overflow) continue;
        }

        const uint8_t channels = dec.ident.channels;

        // 1. Floor decode per channel
        for (uint8_t ch = 0; ch < channels; ++ch) {
            const uint8_t submap    = map.mux[ch];
            const uint8_t floor_idx = map.submap_floor[submap];
            float* fl_out = dec.floor_data(ch);
            std::memset(fl_out, 0, sizeof(float) * n2);

            if (vorbis_decode_floor(dec, dec.floors[floor_idx], br, n2, fl_out)) {
                dec.no_residue[ch] = 0u;
            } else {
                dec.no_residue[ch] = 1u;
                std::memset(fl_out, 0, sizeof(float) * n2);
            }
        }

        // Propagate nonzero floor across coupled channel pairs (Vorbis I §4.3.4)
        for (size_t i = 0; i < map.coupling_mag.size(); ++i) {
            const uint8_t mag = map.coupling_mag[i];
            const uint8_t ang = map.coupling_ang[i];
            if (dec.no_residue[mag] == 0u || dec.no_residue[ang] == 0u) {
                dec.no_residue[mag] = 0u;
                dec.no_residue[ang] = 0u;
            }
        }

        // Zero working spectrum buffers
        for (uint8_t ch = 0; ch < channels; ++ch) {
            std::memset(dec.channel_data(ch), 0, sizeof(float) * n2);
        }

        // 2. Residue decode per submap
        std::vector<float*>  bundle_ptrs;
        std::vector<uint8_t> bundle_dnd;
        bundle_ptrs.reserve(channels);
        bundle_dnd.reserve(channels);

        for (uint8_t s = 0; s < map.submaps; ++s) {
            bundle_ptrs.clear();
            bundle_dnd.clear();
            for (uint8_t ch = 0; ch < channels; ++ch) {
                if (map.mux[ch] == s) {
                    bundle_ptrs.push_back(dec.channel_data(ch));
                    bundle_dnd.push_back(dec.no_residue[ch]);
                }
            }
            if (!bundle_ptrs.empty()) {
                const uint8_t res_idx = map.submap_residue[s];
                vorbis_decode_residue(dec, dec.residues[res_idx], br, n2, bundle_ptrs, bundle_dnd);
            }
        }

        // 3. Inverse channel coupling (reverse order)
        for (size_t i = map.coupling_mag.size(); i > 0u; --i) {
            float* mag_buf = dec.channel_data(map.coupling_mag[i - 1u]);
            float* ang_buf = dec.channel_data(map.coupling_ang[i - 1u]);
            for (uint16_t k = 0; k < n2; ++k) {
                const float m = mag_buf[k];
                const float a = ang_buf[k];
                if (m > 0.0f) {
                    if (a > 0.0f) {
                        ang_buf[k] = m - a;
                    } else {
                        ang_buf[k] = m;
                        mag_buf[k] = m + a;
                    }
                } else {
                    if (a > 0.0f) {
                        ang_buf[k] = m + a;
                    } else {
                        ang_buf[k] = m;
                        mag_buf[k] = m - a;
                    }
                }
            }
        }

        // 4. Dot product (floor * residue), IMDCT, and windowing per channel
        for (uint8_t ch = 0; ch < channels; ++ch) {
            float* spec = dec.channel_data(ch);
            const float* fl = dec.floor_data(ch);
            for (uint16_t k = 0; k < n2; ++k) {
                dec.mdct_scratch[k] = spec[k] * fl[k];
            }
            mdct_inverse(plan, dec.mdct_scratch.data(), spec);
            apply_vorbis_window(dec, plan, is_long, prev_window_flag, next_window_flag, spec);
        }

        // 5. Overlap-add with previous right half and interleave output PCM
        if (!dec.has_prev_window) {
            for (uint8_t ch = 0; ch < channels; ++ch) {
                std::memcpy(dec.prev_data(ch), dec.channel_data(ch) + n2, sizeof(float) * n2);
            }
            dec.prev_blocksize  = n;
            dec.has_prev_window = true;
            // First audio packet primes the overlap buffer and produces 0 frames
            continue;
        }

        const size_t prev_n     = dec.prev_blocksize;
        const size_t out_frames = (prev_n + n) / 4u;
        out_interleaved_pcm.resize(out_frames * channels);

        if (prev_n == n) {
            for (uint8_t ch = 0; ch < channels; ++ch) {
                const float* prev = dec.prev_data(ch);
                const float* cur  = dec.channel_data(ch);
                for (size_t i = 0; i < out_frames; ++i) {
                    out_interleaved_pcm[i * channels + ch] = prev[i] + cur[i];
                }
            }
        } else if (prev_n < n) {
            // Short -> Long transition
            const size_t left_start = (n - prev_n) / 4u;
            const size_t prev_half  = prev_n / 2u;
            for (uint8_t ch = 0; ch < channels; ++ch) {
                const float* prev = dec.prev_data(ch);
                const float* cur  = dec.channel_data(ch);
                for (size_t i = 0; i < prev_half; ++i) {
                    out_interleaved_pcm[i * channels + ch] = prev[i] + cur[left_start + i];
                }
                for (size_t i = prev_half; i < out_frames; ++i) {
                    out_interleaved_pcm[i * channels + ch] = cur[left_start + i];
                }
            }
        } else {
            // Long -> Short transition
            const size_t prev_skip = (prev_n - n) / 4u;
            for (uint8_t ch = 0; ch < channels; ++ch) {
                const float* prev = dec.prev_data(ch);
                const float* cur  = dec.channel_data(ch);
                for (size_t i = 0; i < prev_skip; ++i) {
                    out_interleaved_pcm[i * channels + ch] = prev[i];
                }
                for (size_t i = 0; i < n2; ++i) {
                    out_interleaved_pcm[(prev_skip + i) * channels + ch] = prev[prev_skip + i] + cur[i];
                }
            }
        }

        for (uint8_t ch = 0; ch < channels; ++ch) {
            std::memcpy(dec.prev_data(ch), dec.channel_data(ch) + n2, sizeof(float) * n2);
        }
        dec.prev_blocksize = n;

        // Trim trailing padding frames beyond the final Ogg granule_pos (Vorbis I §A.2)
        if (dec.total_frames > 0u) {
            if (dec.decoded_frames >= dec.total_frames) {
                dec.eof = true;
                out_interleaved_pcm.clear();
                return false;
            }
            const uint64_t remaining = dec.total_frames - dec.decoded_frames;
            if (out_frames > remaining) {
                out_interleaved_pcm.resize(static_cast<size_t>(remaining) * channels);
                dec.decoded_frames = dec.total_frames;
                dec.eof            = true;
            } else {
                dec.decoded_frames += out_frames;
            }
        }
        return true;
    }
}

} // namespace as::ogg
