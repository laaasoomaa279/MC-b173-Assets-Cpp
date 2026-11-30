#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace as {

namespace {

constexpr std::array<uint8_t, 8> kPngSig = {
    0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au
};

constexpr uint32_t kMaxPngDim = 16384u;

constexpr uint32_t make_chunk_type(char a, char b, char c, char d) noexcept {
    return (static_cast<uint32_t>(static_cast<uint8_t>(a)) << 24) |
           (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 8) |
           static_cast<uint32_t>(static_cast<uint8_t>(d));
}

constexpr uint32_t kChunkIHDR = make_chunk_type('I', 'H', 'D', 'R');
constexpr uint32_t kChunkPLTE = make_chunk_type('P', 'L', 'T', 'E');
constexpr uint32_t kChunkTRNS = make_chunk_type('t', 'R', 'N', 'S');
constexpr uint32_t kChunkIDAT = make_chunk_type('I', 'D', 'A', 'T');
constexpr uint32_t kChunkIEND = make_chunk_type('I', 'E', 'N', 'D');

uint8_t paeth_predictor(uint8_t a, uint8_t b, uint8_t c) noexcept {
    const int p  = static_cast<int>(a) + static_cast<int>(b) - static_cast<int>(c);
    const int pa = std::abs(p - static_cast<int>(a));
    const int pb = std::abs(p - static_cast<int>(b));
    const int pc = std::abs(p - static_cast<int>(c));
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

uint8_t scale_sample_to_u8(uint32_t v, uint8_t bit_depth) noexcept {
    switch (bit_depth) {
        case 1: return v ? 255u : 0u;
        case 2: return static_cast<uint8_t>(v * 85u);
        case 4: return static_cast<uint8_t>(v * 17u);
        case 8: return static_cast<uint8_t>(v);
        default: return static_cast<uint8_t>(v >> 8);
    }
}

uint32_t read_subbyte_sample(const uint8_t* row, uint32_t x, uint8_t bit_depth) noexcept {
    const uint32_t bit_index = x * bit_depth;
    const uint8_t  byte      = row[bit_index >> 3];
    const uint32_t shift     = 8u - bit_depth - (bit_index & 7u);
    const uint32_t mask      = (1u << bit_depth) - 1u;
    return (static_cast<uint32_t>(byte) >> shift) & mask;
}

bool validate_ihdr_format(uint8_t color_type, uint8_t bit_depth, uint32_t& out_channels) {
    switch (color_type) {
        case 0: // Grayscale
            out_channels = 1;
            return bit_depth == 1 || bit_depth == 2 || bit_depth == 4 || bit_depth == 8 || bit_depth == 16;
        case 2: // Truecolor RGB
            out_channels = 3;
            return bit_depth == 8 || bit_depth == 16;
        case 3: // Indexed palette
            out_channels = 1;
            return bit_depth == 1 || bit_depth == 2 || bit_depth == 4 || bit_depth == 8;
        case 4: // Grayscale + Alpha
            out_channels = 2;
            return bit_depth == 8 || bit_depth == 16;
        case 6: // Truecolor RGBA
            out_channels = 4;
            return bit_depth == 8 || bit_depth == 16;
        default:
            return false;
    }
}

bool unfilter_scanlines(
    std::span<const uint8_t> raw,
    uint32_t                 height,
    size_t                   stride,
    size_t                   bpp,
    std::vector<uint8_t>&    unfiltered
) {
    const size_t expected = static_cast<size_t>(height) * (stride + 1u);
    if (raw.size() < expected) {
        set_error("PNG decompressed image data is truncated");
        return false;
    }

    unfiltered.assign(static_cast<size_t>(height) * stride, 0u);

    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* src_row  = raw.data() + static_cast<size_t>(y) * (stride + 1u);
        const uint8_t  filter   = src_row[0];
        const uint8_t* filt     = src_row + 1u;
        uint8_t*       cur      = unfiltered.data() + static_cast<size_t>(y) * stride;
        const uint8_t* prev     = (y > 0) ? (cur - stride) : nullptr;

        switch (filter) {
            case 0: // None
                std::memcpy(cur, filt, stride);
                break;
            case 1: // Sub
                for (size_t i = 0; i < stride; ++i) {
                    const uint8_t left = (i >= bpp) ? cur[i - bpp] : 0u;
                    cur[i] = static_cast<uint8_t>(filt[i] + left);
                }
                break;
            case 2: // Up
                for (size_t i = 0; i < stride; ++i) {
                    const uint8_t up = prev ? prev[i] : 0u;
                    cur[i] = static_cast<uint8_t>(filt[i] + up);
                }
                break;
            case 3: // Average
                for (size_t i = 0; i < stride; ++i) {
                    const uint8_t left = (i >= bpp) ? cur[i - bpp] : 0u;
                    const uint8_t up   = prev ? prev[i] : 0u;
                    cur[i] = static_cast<uint8_t>(filt[i] + ((static_cast<unsigned>(left) + up) >> 1));
                }
                break;
            case 4: // Paeth
                for (size_t i = 0; i < stride; ++i) {
                    const uint8_t left    = (i >= bpp) ? cur[i - bpp] : 0u;
                    const uint8_t up      = prev ? prev[i] : 0u;
                    const uint8_t up_left = (prev && i >= bpp) ? prev[i - bpp] : 0u;
                    cur[i] = static_cast<uint8_t>(filt[i] + paeth_predictor(left, up, up_left));
                }
                break;
            default:
                set_error("PNG encountered unknown scanline filter type");
                return false;
        }
    }

    return true;
}

} // namespace

bool image_decode_png(std::span<const uint8_t> png_data, as_image& out_image) {
    clear_error();
    out_image = as_image{nullptr, 0, 0};

    if (png_data.size() < kPngSig.size() ||
        std::memcmp(png_data.data(), kPngSig.data(), kPngSig.size()) != 0) {
        set_error("Invalid PNG signature");
        return false;
    }

    ByteReader br(png_data);
    (void)br.skip(kPngSig.size());

    bool     has_ihdr    = false;
    bool     has_iend    = false;
    uint32_t width       = 0;
    uint32_t height      = 0;
    uint8_t  bit_depth   = 0;
    uint8_t  color_type  = 0;
    uint32_t channels    = 0;

    std::vector<uint8_t> plte;
    std::vector<uint8_t> trns;
    std::vector<uint8_t> idat;

    while (br.can_read(12u)) {
        uint32_t chunk_len  = 0;
        uint32_t chunk_type = 0;
        if (!br.read_u32_be(chunk_len)) break;

        const size_t type_pos = br.pos;
        if (!br.read_u32_be(chunk_type)) break;

        auto chunk_data = br.read_span(chunk_len);
        if (chunk_data.size() != chunk_len) {
            set_error("PNG truncated chunk data");
            return false;
        }

        uint32_t expected_crc = 0;
        if (!br.read_u32_be(expected_crc)) {
            set_error("PNG truncated chunk CRC");
            return false;
        }

        const auto crc_span = std::span<const uint8_t>(png_data.data() + type_pos, 4u + chunk_len);
        if (crc32_ieee(crc_span) != expected_crc) {
            set_error("PNG chunk CRC-32 mismatch");
            return false;
        }

        if (chunk_type == kChunkIHDR) {
            if (has_ihdr || chunk_len != 13u) {
                set_error("PNG invalid or duplicate IHDR chunk");
                return false;
            }
            ByteReader ihdr_br(chunk_data);
            uint8_t comp = 0, filt = 0, interlace = 0;
            (void)ihdr_br.read_u32_be(width);
            (void)ihdr_br.read_u32_be(height);
            (void)ihdr_br.read_u8(bit_depth);
            (void)ihdr_br.read_u8(color_type);
            (void)ihdr_br.read_u8(comp);
            (void)ihdr_br.read_u8(filt);
            (void)ihdr_br.read_u8(interlace);

            if (width == 0 || height == 0 || width > kMaxPngDim || height > kMaxPngDim) {
                set_error("PNG dimensions out of supported range");
                return false;
            }
            if (comp != 0 || filt != 0 || interlace != 0) {
                set_error("PNG unsupported compression, filter, or interlace method");
                return false;
            }
            if (!validate_ihdr_format(color_type, bit_depth, channels)) {
                set_error("PNG invalid color type / bit depth combination");
                return false;
            }
            has_ihdr = true;
        } else if (chunk_type == kChunkPLTE) {
            if (chunk_len == 0 || (chunk_len % 3u) != 0 || chunk_len > 768u) {
                set_error("PNG invalid PLTE chunk length");
                return false;
            }
            plte.assign(chunk_data.begin(), chunk_data.end());
        } else if (chunk_type == kChunkTRNS) {
            trns.assign(chunk_data.begin(), chunk_data.end());
        } else if (chunk_type == kChunkIDAT) {
            if (!has_ihdr) {
                set_error("PNG IDAT appeared before IHDR");
                return false;
            }
            idat.insert(idat.end(), chunk_data.begin(), chunk_data.end());
        } else if (chunk_type == kChunkIEND) {
            has_iend = true;
            break;
        }
    }

    if (!has_ihdr || !has_iend || idat.empty()) {
        set_error("PNG missing required IHDR, IDAT, or IEND chunks");
        return false;
    }
    if (color_type == 3u && plte.empty()) {
        set_error("PNG indexed color image missing PLTE chunk");
        return false;
    }

    std::vector<uint8_t> inflated;
    if (!inflate_zlib(idat, inflated)) {
        return false;
    }

    const size_t bits_per_pixel = static_cast<size_t>(channels) * bit_depth;
    const size_t stride         = (static_cast<size_t>(width) * bits_per_pixel + 7u) / 8u;
    const size_t bpp            = std::max<size_t>(1u, bits_per_pixel / 8u);

    std::vector<uint8_t> scanlines;
    if (!unfilter_scanlines(inflated, height, stride, bpp, scanlines)) {
        return false;
    }

    const size_t total_bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    uint8_t* rgba = alloc_bytes(total_bytes);
    if (!rgba) {
        return false;
    }

    const bool has_trns_gray = (color_type == 0u && trns.size() >= 2u);
    const uint16_t trns_gray = has_trns_gray
        ? static_cast<uint16_t>((static_cast<uint16_t>(trns[0]) << 8) | trns[1])
        : 0u;

    const bool has_trns_rgb = (color_type == 2u && trns.size() >= 6u);
    const uint16_t trns_r = has_trns_rgb ? static_cast<uint16_t>((trns[0] << 8) | trns[1]) : 0u;
    const uint16_t trns_g = has_trns_rgb ? static_cast<uint16_t>((trns[2] << 8) | trns[3]) : 0u;
    const uint16_t trns_b = has_trns_rgb ? static_cast<uint16_t>((trns[4] << 8) | trns[5]) : 0u;

    const size_t plte_entries = plte.size() / 3u;

    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* row = scanlines.data() + static_cast<size_t>(y) * stride;
        uint8_t*       dst = rgba + static_cast<size_t>(y) * width * 4u;

        for (uint32_t x = 0; x < width; ++x) {
            uint8_t r = 0, g = 0, b = 0, a = 255u;

            if (color_type == 0u) {
                uint32_t raw_v = 0;
                if (bit_depth < 8u) {
                    raw_v = read_subbyte_sample(row, x, bit_depth);
                } else if (bit_depth == 8u) {
                    raw_v = row[x];
                } else {
                    raw_v = (static_cast<uint32_t>(row[x * 2u]) << 8) | row[x * 2u + 1u];
                }
                const uint8_t v = scale_sample_to_u8(raw_v, bit_depth);
                r = g = b = v;
                if (has_trns_gray && raw_v == trns_gray) a = 0u;
            } else if (color_type == 2u) {
                if (bit_depth == 8u) {
                    const uint8_t* p = row + x * 3u;
                    r = p[0]; g = p[1]; b = p[2];
                    if (has_trns_rgb && r == trns_r && g == trns_g && b == trns_b) a = 0u;
                } else {
                    const uint8_t* p = row + x * 6u;
                    const uint16_t r16 = static_cast<uint16_t>((p[0] << 8) | p[1]);
                    const uint16_t g16 = static_cast<uint16_t>((p[2] << 8) | p[3]);
                    const uint16_t b16 = static_cast<uint16_t>((p[4] << 8) | p[5]);
                    r = p[0]; g = p[2]; b = p[4];
                    if (has_trns_rgb && r16 == trns_r && g16 == trns_g && b16 == trns_b) a = 0u;
                }
            } else if (color_type == 3u) {
                const uint32_t idx = (bit_depth < 8u)
                    ? read_subbyte_sample(row, x, bit_depth)
                    : static_cast<uint32_t>(row[x]);
                if (idx < plte_entries) {
                    r = plte[idx * 3u + 0u];
                    g = plte[idx * 3u + 1u];
                    b = plte[idx * 3u + 2u];
                    a = (idx < trns.size()) ? trns[idx] : 255u;
                } else {
                    r = g = b = 0u;
                    a = 255u;
                }
            } else if (color_type == 4u) {
                if (bit_depth == 8u) {
                    const uint8_t* p = row + x * 2u;
                    r = g = b = p[0];
                    a = p[1];
                } else {
                    const uint8_t* p = row + x * 4u;
                    r = g = b = p[0];
                    a = p[2];
                }
            } else { // color_type == 6
                if (bit_depth == 8u) {
                    const uint8_t* p = row + x * 4u;
                    r = p[0]; g = p[1]; b = p[2]; a = p[3];
                } else {
                    const uint8_t* p = row + x * 8u;
                    r = p[0]; g = p[2]; b = p[4]; a = p[6];
                }
            }

            dst[x * 4u + 0u] = r;
            dst[x * 4u + 1u] = g;
            dst[x * 4u + 2u] = b;
            dst[x * 4u + 3u] = a;
        }
    }

    out_image.pixels = rgba;
    out_image.width  = static_cast<int32_t>(width);
    out_image.height = static_cast<int32_t>(height);
    return true;
}

bool image_load_file(std::string_view file_path, as_image& out_image) {
    clear_error();
    out_image = as_image{nullptr, 0, 0};

    std::vector<uint8_t> raw;
    if (!read_entire_file(file_path, raw)) {
        return false;
    }
    return image_decode_png(raw, out_image);
}

bool image_load_archive(const as_archive* arc, std::string_view entry_path, as_image& out_image) {
    clear_error();
    out_image = as_image{nullptr, 0, 0};

    std::vector<uint8_t> raw;
    if (!archive_read_vec(arc, entry_path, raw)) {
        return false;
    }
    return image_decode_png(raw, out_image);
}

bool image_crop_tile(
    const as_image& atlas,
    int32_t         tile_index,
    int32_t         grid_cols,
    int32_t         grid_rows,
    as_image&       out_tile
) {
    clear_error();
    if (!atlas.pixels || atlas.width <= 0 || atlas.height <= 0) {
        out_tile = as_image{nullptr, 0, 0};
        set_error("Source atlas image is empty or invalid");
        return false;
    }
    if (grid_cols <= 0 || grid_rows <= 0) {
        out_tile = as_image{nullptr, 0, 0};
        set_error("Atlas grid dimensions must be positive");
        return false;
    }
    if (tile_index < 0 || tile_index >= grid_cols * grid_rows) {
        out_tile = as_image{nullptr, 0, 0};
        set_error("Tile index out of atlas grid range");
        return false;
    }

    const int32_t tile_w = atlas.width / grid_cols;
    const int32_t tile_h = atlas.height / grid_rows;
    if (tile_w <= 0 || tile_h <= 0) {
        out_tile = as_image{nullptr, 0, 0};
        set_error("Atlas dimensions smaller than grid subdivisions");
        return false;
    }

    const int32_t col = tile_index % grid_cols;
    const int32_t row = tile_index / grid_cols;
    const int32_t sx  = col * tile_w;
    const int32_t sy  = row * tile_h;

    const size_t row_bytes = static_cast<size_t>(tile_w) * 4u;
    uint8_t* dst = alloc_bytes(row_bytes * static_cast<size_t>(tile_h));
    if (!dst) {
        out_tile = as_image{nullptr, 0, 0};
        return false;
    }

    for (int32_t y = 0; y < tile_h; ++y) {
        const uint8_t* src_row = atlas.pixels +
            (static_cast<size_t>(sy + y) * static_cast<size_t>(atlas.width) + static_cast<size_t>(sx)) * 4u;
        std::memcpy(dst + static_cast<size_t>(y) * row_bytes, src_row, row_bytes);
    }

    out_tile.pixels = dst;
    out_tile.width  = tile_w;
    out_tile.height = tile_h;
    return true;
}

void image_destroy(as_image& image) {
    release_bytes(image.pixels);
    image.pixels = nullptr;
    image.width  = 0;
    image.height = 0;
}

as_color colormap_sample(const as_image& colormap, double temperature, double humidity) {
    if (!colormap.pixels || colormap.width <= 0 || colormap.height <= 0) {
        return as_color{255u, 255u, 255u, 255u};
    }

    const double temp = std::clamp(temperature, 0.0, 1.0);
    const double hum  = std::clamp(humidity, 0.0, 1.0);
    const double adj_hum = hum * temp;

    int32_t x = static_cast<int32_t>((1.0 - temp) * 255.0);
    int32_t y = static_cast<int32_t>((1.0 - adj_hum) * 255.0);

    x = std::clamp<int32_t>(x, 0, colormap.width - 1);
    y = std::clamp<int32_t>(y, 0, colormap.height - 1);

    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(colormap.width) + static_cast<size_t>(x)) * 4u;
    return as_color{
        colormap.pixels[idx + 0u],
        colormap.pixels[idx + 1u],
        colormap.pixels[idx + 2u],
        colormap.pixels[idx + 3u]
    };
}

} // namespace as
