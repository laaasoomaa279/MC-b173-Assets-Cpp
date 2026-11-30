#include "ogg_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace as::ogg {

namespace {

constexpr std::array<float, 256> kFloor1FromDb = {
    1.0649863e-07f, 1.1341951e-07f, 1.2079015e-07f, 1.2863978e-07f,
    1.3699951e-07f, 1.4590251e-07f, 1.5538408e-07f, 1.6548181e-07f,
    1.7623575e-07f, 1.8768855e-07f, 1.9988561e-07f, 2.1287530e-07f,
    2.2670913e-07f, 2.4144197e-07f, 2.5713223e-07f, 2.7384213e-07f,
    2.9163793e-07f, 3.1059021e-07f, 3.3077411e-07f, 3.5226968e-07f,
    3.7516214e-07f, 3.9954229e-07f, 4.2550680e-07f, 4.5315863e-07f,
    4.8260743e-07f, 5.1396998e-07f, 5.4737065e-07f, 5.8294187e-07f,
    6.2082472e-07f, 6.6116941e-07f, 7.0413592e-07f, 7.4989464e-07f,
    7.9862701e-07f, 8.5052630e-07f, 9.0579828e-07f, 9.6466216e-07f,
    1.0273513e-06f, 1.0941144e-06f, 1.1652161e-06f, 1.2409384e-06f,
    1.3215816e-06f, 1.4074654e-06f, 1.4989305e-06f, 1.5963394e-06f,
    1.7000785e-06f, 1.8105592e-06f, 1.9282195e-06f, 2.0535261e-06f,
    2.1869758e-06f, 2.3290978e-06f, 2.4804557e-06f, 2.6416497e-06f,
    2.8133190e-06f, 2.9961443e-06f, 3.1908506e-06f, 3.3982101e-06f,
    3.6190449e-06f, 3.8542308e-06f, 4.1047004e-06f, 4.3714470e-06f,
    4.6555282e-06f, 4.9580707e-06f, 5.2802740e-06f, 5.6234160e-06f,
    5.9888572e-06f, 6.3780469e-06f, 6.7925283e-06f, 7.2339451e-06f,
    7.7040476e-06f, 8.2047000e-06f, 8.7378876e-06f, 9.3057248e-06f,
    9.9104632e-06f, 1.0554501e-05f, 1.1240392e-05f, 1.1970856e-05f,
    1.2748789e-05f, 1.3577278e-05f, 1.4459606e-05f, 1.5399272e-05f,
    1.6400004e-05f, 1.7465768e-05f, 1.8600792e-05f, 1.9809576e-05f,
    2.1096914e-05f, 2.2467911e-05f, 2.3928002e-05f, 2.5482978e-05f,
    2.7139006e-05f, 2.8902651e-05f, 3.0780908e-05f, 3.2781225e-05f,
    3.4911534e-05f, 3.7180282e-05f, 3.9596466e-05f, 4.2169667e-05f,
    4.4910090e-05f, 4.7828601e-05f, 5.0936773e-05f, 5.4246931e-05f,
    5.7772202e-05f, 6.1526565e-05f, 6.5524908e-05f, 6.9783085e-05f,
    7.4317983e-05f, 7.9147585e-05f, 8.4291040e-05f, 8.9768747e-05f,
    9.5602426e-05f, 0.00010181521f, 0.00010843174f, 0.00011547824f,
    0.00012298267f, 0.00013097477f, 0.00013948625f, 0.00014855085f,
    0.00015820453f, 0.00016848555f, 0.00017943469f, 0.00019109536f,
    0.00020351382f, 0.00021673929f, 0.00023082423f, 0.00024582449f,
    0.00026179955f, 0.00027881276f, 0.00029693158f, 0.00031622787f,
    0.00033677814f, 0.00035866388f, 0.00038197188f, 0.00040679456f,
    0.00043323036f, 0.00046138411f, 0.00049136745f, 0.00052329927f,
    0.00055730621f, 0.00059352311f, 0.00063209358f, 0.00067317058f,
    0.00071691700f, 0.00076350630f, 0.00081312324f, 0.00086596457f,
    0.00092223983f, 0.00098217216f, 0.0010459992f,  0.0011139742f,
    0.0011863665f,  0.0012634633f,  0.0013455702f,  0.0014330129f,
    0.0015261382f,  0.0016253153f,  0.0017309374f,  0.0018434235f,
    0.0019632195f,  0.0020908006f,  0.0022266726f,  0.0023713743f,
    0.0025254795f,  0.0026895994f,  0.0028643847f,  0.0030505286f,
    0.0032487691f,  0.0034598925f,  0.0036847358f,  0.0039241906f,
    0.0041792066f,  0.0044507950f,  0.0047400328f,  0.0050480668f,
    0.0053761186f,  0.0057254891f,  0.0060975636f,  0.0064938176f,
    0.0069158225f,  0.0073652516f,  0.0078438871f,  0.0083536271f,
    0.0088964928f,  0.009474637f,   0.010090352f,   0.010746080f,
    0.011444421f,   0.012188144f,   0.012980198f,   0.013823725f,
    0.014722068f,   0.015678791f,   0.016697687f,   0.017782797f,
    0.018938423f,   0.020169149f,   0.021479854f,   0.022875735f,
    0.024362330f,   0.025945531f,   0.027631618f,   0.029427276f,
    0.031339626f,   0.033376252f,   0.035545228f,   0.037855157f,
    0.040315199f,   0.042935108f,   0.045725273f,   0.048696758f,
    0.051861348f,   0.055231591f,   0.058820850f,   0.062643361f,
    0.066714279f,   0.071049749f,   0.075666962f,   0.080584227f,
    0.085821044f,   0.091398179f,   0.097337747f,   0.10366330f,
    0.11039993f,    0.11757434f,    0.12521498f,    0.13335215f,
    0.14201813f,    0.15124727f,    0.16107617f,    0.17154380f,
    0.18269168f,    0.19456402f,    0.20720788f,    0.22067342f,
    0.23501402f,    0.25028656f,    0.26655159f,    0.28387361f,
    0.30232132f,    0.32196786f,    0.34289114f,    0.36517414f,
    0.38890521f,    0.41417847f,    0.44109412f,    0.46975890f,
    0.50028648f,    0.53279791f,    0.56742212f,    0.60429640f,
    0.64356699f,    0.68538959f,    0.72993007f,    0.77736504f,
    0.82788260f,    0.88168307f,    0.9389798f,     1.0f
};

float bark_scale(float f) noexcept {
    return 13.1f * std::atan(0.00074f * f) +
           2.24f * std::atan(1.85e-8f * f * f) +
           1.0e-4f * f;
}

int32_t render_point(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x) noexcept {
    const int32_t dy  = y1 - y0;
    const int32_t adx = x1 - x0;
    const int32_t ady = (dy < 0) ? -dy : dy;
    const int32_t err = ady * (x - x0);
    const int32_t off = err / adx;
    return (dy < 0) ? (y0 - off) : (y0 + off);
}

void render_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, float* out, int32_t n2) noexcept {
    const int32_t dy   = y1 - y0;
    const int32_t adx  = x1 - x0;
    const int32_t ady  = (dy < 0) ? -dy : dy;
    const int32_t base = dy / adx;
    const int32_t sy   = (dy < 0) ? (base - 1) : (base + 1);
    const int32_t rem  = ady - std::abs(base) * adx;

    int32_t y   = y0;
    int32_t err = 0;

    if (x0 >= 0 && x0 < n2) {
        out[x0] = kFloor1FromDb[static_cast<size_t>(std::clamp(y, 0, 255))];
    }

    const int32_t limit = std::min(x1, n2);
    for (int32_t x = x0 + 1; x < limit; ++x) {
        err += rem;
        if (err >= adx) {
            err -= adx;
            y += sy;
        } else {
            y += base;
        }
        if (x >= 0) {
            out[x] = kFloor1FromDb[static_cast<size_t>(std::clamp(y, 0, 255))];
        }
    }
}

bool decode_floor0(
    const VorbisDecoder& dec,
    const VorbisFloor0&  f0,
    BitReader&           br,
    uint16_t             n2,
    float*               out_floor
) {
    const uint32_t amp = br.read_bits(f0.amplitude_bits);
    if (br.overflow || amp == 0u) {
        return false;
    }

    const uint32_t book_idx = br.read_bits(ilog(static_cast<int32_t>(f0.book_list.size())));
    if (br.overflow || book_idx >= f0.book_list.size()) {
        return false;
    }

    const auto& cb = dec.codebooks[f0.book_list[book_idx]];
    std::vector<float> coeffs(f0.order, 0.0f);
    float last = 0.0f;
    size_t idx = 0u;
    while (idx < f0.order) {
        const float* vec = codebook_decode_vq(cb, br);
        if (!vec || br.overflow) return false;
        for (uint16_t d = 0; d < cb.dimensions && idx < f0.order; ++d) {
            coeffs[idx++] = vec[d] + last;
        }
        last = coeffs[idx - 1u];
    }

    const float amp_scale = static_cast<float>(amp) * static_cast<float>(f0.amplitude_offset) /
                            static_cast<float>((1ULL << f0.amplitude_bits) - 1ULL);
    const float max_bark  = bark_scale(0.5f * static_cast<float>(f0.rate));
    constexpr float kPi   = 3.14159265358979323846f;

    for (uint16_t i = 0; i < n2; ++i) {
        const float freq = 0.5f * static_cast<float>(f0.rate) * static_cast<float>(i) / static_cast<float>(n2);
        const int   fo   = std::min<int>(
            static_cast<int>(f0.bark_map_size) - 1,
            static_cast<int>(std::floor(bark_scale(freq) * static_cast<float>(f0.bark_map_size) / max_bark))
        );
        const float omega     = kPi * static_cast<float>(fo) / static_cast<float>(f0.bark_map_size);
        const float cos_omega = std::cos(omega);

        float p = 1.0f;
        float q = 1.0f;
        for (size_t j = 0; j + 1u < coeffs.size(); j += 2u) {
            const float dp = std::cos(coeffs[j]) - cos_omega;
            const float dq = std::cos(coeffs[j + 1u]) - cos_omega;
            p *= 4.0f * dp * dp;
            q *= 4.0f * dq * dq;
        }
        if ((f0.order & 1u) != 0u) {
            const float dp = std::cos(coeffs.back()) - cos_omega;
            p *= 4.0f * dp * dp;
            q *= (1.0f - cos_omega * cos_omega);
        } else {
            p *= 0.5f * (1.0f - cos_omega);
            q *= 0.5f * (1.0f + cos_omega);
        }

        const float denom = std::sqrt(p + q);
        if (denom <= 0.0f) {
            out_floor[i] = 0.0f;
            continue;
        }
        const float lin = std::exp(0.11512925f * (amp_scale / denom - static_cast<float>(f0.amplitude_offset)));
        out_floor[i] = lin;
    }

    return true;
}

bool decode_floor1(
    const VorbisDecoder& dec,
    const VorbisFloor1&  f1,
    BitReader&           br,
    uint16_t             n2,
    float*               out_floor
) {
    if (br.read_bit() == 0u || br.overflow) {
        return false;
    }

    static constexpr std::array<int32_t, 4> kRangeTable = {256, 128, 86, 64};
    const int32_t range = kRangeTable[static_cast<size_t>(f1.multiplier - 1u)];
    const int     rbits = ilog(range - 1);

    std::array<int32_t, 66> y_vals{};
    y_vals[0] = static_cast<int32_t>(br.read_bits(rbits));
    y_vals[1] = static_cast<int32_t>(br.read_bits(rbits));
    if (br.overflow) return false;

    uint32_t offset = 2u;
    for (uint8_t i = 0; i < f1.partitions; ++i) {
        const uint8_t  cls   = f1.partition_class_list[i];
        const uint8_t  cdim  = f1.class_dimensions[cls];
        const uint8_t  cbits = f1.class_subclasses[cls];
        const uint32_t csub  = (1u << cbits) - 1u;
        uint32_t       cval  = 0u;

        if (cbits > 0u) {
            const int32_t sym = codebook_decode_scalar(dec.codebooks[f1.class_masterbooks[cls]], br);
            if (sym < 0 || br.overflow) return false;
            cval = static_cast<uint32_t>(sym);
        }

        for (uint8_t j = 0; j < cdim; ++j) {
            const int16_t book = f1.subclass_books[cls][cval & csub];
            cval >>= cbits;
            if (book >= 0) {
                const int32_t sym = codebook_decode_scalar(dec.codebooks[static_cast<size_t>(book)], br);
                if (sym < 0 || br.overflow) return false;
                y_vals[offset++] = sym;
            } else {
                y_vals[offset++] = 0;
            }
        }
    }

    std::array<uint8_t, 66> step2_flag{};
    std::array<int32_t, 66> final_y{};
    step2_flag[0] = 1u;
    step2_flag[1] = 1u;
    final_y[0]    = y_vals[0];
    final_y[1]    = y_vals[1];

    for (uint32_t i = 2u; i < f1.values; ++i) {
        const uint8_t lo = f1.low_neighbor[i];
        const uint8_t hi = f1.high_neighbor[i];
        const int32_t pred = render_point(
            f1.x_list[lo], final_y[lo], f1.x_list[hi], final_y[hi], f1.x_list[i]
        );
        const int32_t val      = y_vals[i];
        const int32_t highroom = range - pred;
        const int32_t lowroom  = pred;
        const int32_t room     = std::min(highroom, lowroom) * 2;

        if (val != 0) {
            step2_flag[lo] = 1u;
            step2_flag[hi] = 1u;
            step2_flag[i]  = 1u;
            if (val >= room) {
                final_y[i] = (highroom > lowroom)
                    ? (val - lowroom + pred)
                    : (pred - val + highroom - 1);
            } else {
                final_y[i] = ((val & 1) != 0)
                    ? (pred - (val + 1) / 2)
                    : (pred + val / 2);
            }
        } else {
            step2_flag[i] = 0u;
            final_y[i]    = pred;
        }
    }

    int32_t hx = 0;
    int32_t hy = final_y[0] * static_cast<int32_t>(f1.multiplier);
    for (uint32_t i = 1u; i < f1.values; ++i) {
        const uint8_t idx = f1.sorted_order[i];
        if (step2_flag[idx] != 0u) {
            const int32_t lx = hx;
            const int32_t ly = hy;
            hx = static_cast<int32_t>(f1.x_list[idx]);
            hy = final_y[idx] * static_cast<int32_t>(f1.multiplier);
            render_line(lx, ly, hx, hy, out_floor, n2);
        }
    }

    if (hx < static_cast<int32_t>(n2)) {
        const float tail = kFloor1FromDb[static_cast<size_t>(std::clamp(hy, 0, 255))];
        for (int32_t x = hx; x < static_cast<int32_t>(n2); ++x) {
            out_floor[x] = tail;
        }
    }
    return true;
}

} // namespace

bool vorbis_decode_floor(
    const VorbisDecoder& dec,
    const VorbisFloor&   floor,
    BitReader&           br,
    uint16_t             n2,
    float*               out_floor
) {
    if (floor.type == 0u) {
        return decode_floor0(dec, floor.f0, br, n2, out_floor);
    }
    if (floor.type == 1u) {
        return decode_floor1(dec, floor.f1, br, n2, out_floor);
    }
    return false;
}

void vorbis_decode_residue(
    const VorbisDecoder&      dec,
    const VorbisResidue&      res,
    BitReader&                br,
    uint16_t                  n2,
    std::span<float* const>   ch_ptrs,
    std::span<const uint8_t>  do_not_decode
) {
    const size_t ch_count = ch_ptrs.size();
    if (ch_count == 0u || br.overflow) return;

    // For residue type 2, if ALL channels in the bundle have no residue, skip reading completely
    if (res.type == 2u) {
        bool any_active = false;
        for (size_t c = 0; c < ch_count; ++c) {
            if (do_not_decode[c] == 0u) {
                any_active = true;
                break;
            }
        }
        if (!any_active) return;
    }

    const uint32_t actual_size = (res.type == 2u) ? (static_cast<uint32_t>(ch_count) * n2) : n2;
    const uint32_t limit_begin = std::min(res.begin, actual_size);
    const uint32_t limit_end   = std::min(res.end, actual_size);
    if (limit_end <= limit_begin || res.partition_size == 0u) return;

    const uint32_t part_size     = res.partition_size;
    const uint32_t part_to_read  = (limit_end - limit_begin) / part_size;
    const auto&    classbook     = dec.codebooks[res.classbook];
    const uint32_t classwords    = classbook.dimensions;
    if (part_to_read == 0u || classwords == 0u) return;

    const size_t class_ch = (res.type == 2u) ? 1u : ch_count;
    std::vector<uint8_t> classifications(class_ch * part_to_read, 0u);

    for (int pass = 0; pass < 8; ++pass) {
        uint32_t p_count = 0u;
        while (p_count < part_to_read) {
            if (pass == 0) {
                for (size_t j = 0; j < class_ch; ++j) {
                    if (res.type != 2u && do_not_decode[j] != 0u) continue;
                    const int32_t sym = codebook_decode_scalar(classbook, br);
                    if (sym < 0 || br.overflow) return;

                    uint32_t temp = static_cast<uint32_t>(sym);
                    for (int i = static_cast<int>(classwords) - 1; i >= 0; --i) {
                        const uint32_t p_idx = p_count + static_cast<uint32_t>(i);
                        if (p_idx < part_to_read) {
                            classifications[j * part_to_read + p_idx] =
                                static_cast<uint8_t>(temp % res.classifications);
                        }
                        temp /= res.classifications;
                    }
                }
            }

            for (uint32_t i = 0; i < classwords && p_count < part_to_read; ++i, ++p_count) {
                const uint32_t offset = limit_begin + p_count * part_size;
                for (size_t j = 0; j < class_ch; ++j) {
                    if (res.type != 2u && do_not_decode[j] != 0u) continue;
                    const uint8_t cls  = classifications[j * part_to_read + p_count];
                    const int16_t book = res.books[cls][static_cast<size_t>(pass)];
                    if (book < 0) continue;

                    const auto& cb = dec.codebooks[static_cast<size_t>(book)];
                    const uint32_t dim = cb.dimensions;
                    if (dim == 0u) continue;

                    if (res.type == 0u) {
                        const uint32_t step = part_size / dim;
                        for (uint32_t s = 0; s < step; ++s) {
                            const float* vec = codebook_decode_vq(cb, br);
                            if (!vec || br.overflow) return;
                            for (uint32_t d = 0; d < dim; ++d) {
                                const uint32_t pos = offset + s + d * step;
                                if (pos < n2) ch_ptrs[j][pos] += vec[d];
                            }
                        }
                    } else if (res.type == 1u) {
                        for (uint32_t s = 0; s < part_size; s += dim) {
                            const float* vec = codebook_decode_vq(cb, br);
                            if (!vec || br.overflow) return;
                            for (uint32_t d = 0; d < dim && (s + d) < part_size; ++d) {
                                const uint32_t pos = offset + s + d;
                                if (pos < n2) ch_ptrs[j][pos] += vec[d];
                            }
                        }
                    } else {
                        for (uint32_t s = 0; s < part_size; s += dim) {
                            const float* vec = codebook_decode_vq(cb, br);
                            if (!vec || br.overflow) return;
                            for (uint32_t d = 0; d < dim && (s + d) < part_size; ++d) {
                                const uint32_t interleaved = offset + s + d;
                                const size_t   ch  = interleaved % ch_count;
                                const uint32_t bin = interleaved / static_cast<uint32_t>(ch_count);
                                if (bin < n2) ch_ptrs[ch][bin] += vec[d];
                            }
                        }
                    }
                }
            }
        }
    }
}

} // namespace as::ogg
