#include "assets.h"
#include "internal.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" int as_run_c11_abi_smoke(void);

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);       \
            ++g_failures;                                                                \
        }                                                                                \
    } while (0)

void push_u16_le(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(static_cast<uint8_t>(x & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFFu));
}

void push_u32_le(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFFu));
}

void push_u32_be(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFFu));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFFu));
    v.push_back(static_cast<uint8_t>(x & 0xFFu));
}

// Build a valid zlib stream containing a single stored DEFLATE block
std::vector<uint8_t> make_zlib_stored(std::span<const uint8_t> payload) {
    std::vector<uint8_t> out;
    out.push_back(0x78u);
    out.push_back(0x01u);
    out.push_back(0x01u); // BFINAL=1, BTYPE=00 (stored)
    const uint16_t len  = static_cast<uint16_t>(payload.size());
    const uint16_t nlen = static_cast<uint16_t>(~len);
    push_u16_le(out, len);
    push_u16_le(out, nlen);
    out.insert(out.end(), payload.begin(), payload.end());
    push_u32_be(out, as::adler32(payload));
    return out;
}

struct ZipEntrySpec {
    std::string          name;
    std::vector<uint8_t> data;
};

std::vector<uint8_t> build_test_zip(const std::vector<ZipEntrySpec>& entries) {
    std::vector<uint8_t> zip;
    std::vector<uint32_t> offsets;

    for (const auto& e : entries) {
        offsets.push_back(static_cast<uint32_t>(zip.size()));
        const uint32_t crc = as::crc32_ieee(e.data);
        push_u32_le(zip, 0x04034B50u);
        push_u16_le(zip, 20u);
        push_u16_le(zip, 0u);
        push_u16_le(zip, 0u); // Stored
        push_u16_le(zip, 0u);
        push_u16_le(zip, 0u);
        push_u32_le(zip, crc);
        push_u32_le(zip, static_cast<uint32_t>(e.data.size()));
        push_u32_le(zip, static_cast<uint32_t>(e.data.size()));
        push_u16_le(zip, static_cast<uint16_t>(e.name.size()));
        push_u16_le(zip, 0u);
        zip.insert(zip.end(), e.name.begin(), e.name.end());
        zip.insert(zip.end(), e.data.begin(), e.data.end());
    }

    const uint32_t cd_off = static_cast<uint32_t>(zip.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        const uint32_t crc = as::crc32_ieee(e.data);
        push_u32_le(zip, 0x02014B50u);
        push_u16_le(zip, 20u);
        push_u16_le(zip, 20u);
        push_u16_le(zip, 0u);
        push_u16_le(zip, 0u);
        push_u16_le(zip, 0u);
        push_u16_le(zip, 0u);
        push_u32_le(zip, crc);
        push_u32_le(zip, static_cast<uint32_t>(e.data.size()));
        push_u32_le(zip, static_cast<uint32_t>(e.data.size()));
        push_u16_le(zip, static_cast<uint16_t>(e.name.size()));
        push_u16_le(zip, 0u);
        push_u16_le(zip, 0u);
        push_u16_le(zip, 0u);
        push_u16_le(zip, 0u);
        push_u32_le(zip, 0u);
        push_u32_le(zip, offsets[i]);
        zip.insert(zip.end(), e.name.begin(), e.name.end());
    }
    const uint32_t cd_size = static_cast<uint32_t>(zip.size()) - cd_off;

    push_u32_le(zip, 0x06054B50u);
    push_u16_le(zip, 0u);
    push_u16_le(zip, 0u);
    push_u16_le(zip, static_cast<uint16_t>(entries.size()));
    push_u16_le(zip, static_cast<uint16_t>(entries.size()));
    push_u32_le(zip, cd_size);
    push_u32_le(zip, cd_off);
    push_u16_le(zip, 0u);
    return zip;
}

void push_png_chunk(std::vector<uint8_t>& png, const char type[4], std::span<const uint8_t> data) {
    push_u32_be(png, static_cast<uint32_t>(data.size()));
    const size_t type_start = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    const uint32_t crc = as::crc32_ieee(std::span<const uint8_t>(png.data() + type_start, 4u + data.size()));
    push_u32_be(png, crc);
}

uint8_t paeth_ref(uint8_t a, uint8_t b, uint8_t c) {
    const int p  = static_cast<int>(a) + static_cast<int>(b) - static_cast<int>(c);
    const int pa = std::abs(p - static_cast<int>(a));
    const int pb = std::abs(p - static_cast<int>(b));
    const int pc = std::abs(p - static_cast<int>(c));
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

std::vector<uint8_t> encode_test_png(
    uint32_t                 w,
    uint32_t                 h,
    uint8_t                  bit_depth,
    uint8_t                  color_type,
    std::span<const uint8_t> raw_scanlines,
    size_t                   stride,
    size_t                   bpp,
    bool                     cycle_filters,
    std::span<const uint8_t> plte = {},
    std::span<const uint8_t> trns = {}
) {
    std::vector<uint8_t> png = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    std::vector<uint8_t> ihdr;
    push_u32_be(ihdr, w);
    push_u32_be(ihdr, h);
    ihdr.push_back(bit_depth);
    ihdr.push_back(color_type);
    ihdr.push_back(0u);
    ihdr.push_back(0u);
    ihdr.push_back(0u);
    push_png_chunk(png, "IHDR", ihdr);
    if (!plte.empty()) push_png_chunk(png, "PLTE", plte);
    if (!trns.empty()) push_png_chunk(png, "tRNS", trns);

    std::vector<uint8_t> filtered;
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t ftype = cycle_filters ? static_cast<uint8_t>(y % 5u) : 0u;
        filtered.push_back(ftype);
        const uint8_t* cur  = raw_scanlines.data() + y * stride;
        const uint8_t* prev = (y > 0) ? (cur - stride) : nullptr;
        for (size_t i = 0; i < stride; ++i) {
            const uint8_t left    = (i >= bpp) ? cur[i - bpp] : 0u;
            const uint8_t up      = prev ? prev[i] : 0u;
            const uint8_t up_left = (prev && i >= bpp) ? prev[i - bpp] : 0u;
            uint8_t out_b = cur[i];
            if (ftype == 1u) out_b = static_cast<uint8_t>(cur[i] - left);
            else if (ftype == 2u) out_b = static_cast<uint8_t>(cur[i] - up);
            else if (ftype == 3u) out_b = static_cast<uint8_t>(cur[i] - ((static_cast<unsigned>(left) + up) >> 1));
            else if (ftype == 4u) out_b = static_cast<uint8_t>(cur[i] - paeth_ref(left, up, up_left));
            filtered.push_back(out_b);
        }
    }
    const auto idat = make_zlib_stored(filtered);
    push_png_chunk(png, "IDAT", idat);
    push_png_chunk(png, "IEND", {});
    return png;
}

void test_deflate_and_zlib() {
    // 1. Stored zlib block
    const std::string msg = "Minecraft Beta 1.7.3 Zero-Dependency DEFLATE Test!";
    const auto z = make_zlib_stored(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(msg.data()), msg.size()
    ));
    size_t out_sz = 0;
    uint8_t* dec = as_inflate_zlib(z.data(), z.size(), &out_sz);
    CHECK(dec != nullptr);
    CHECK(out_sz == msg.size());
    if (dec) {
        CHECK(std::memcmp(dec, msg.data(), msg.size()) == 0);
        as_release_bytes(dec);
    }

    // 2. Corrupted Adler-32 must fail
    auto z_bad = z;
    if (!z_bad.empty()) {
        z_bad.back() ^= 0xFFu;
    }
    uint8_t* bad_dec = as_inflate_zlib(z_bad.data(), z_bad.size(), &out_sz);
    CHECK(bad_dec == nullptr);
    CHECK(as_last_error()[0] != '\0');

    // 3. Fixed Huffman block with overlapping LZ77 match: "ABABABABAB"
    const uint8_t fixed_zlib[] = {
        0x78u, 0x9Cu, 0x73u, 0x74u, 0x72u, 0x84u, 0x42u, 0x00u, 0x0Eu, 0x1Au, 0x02u, 0x90u
    };
    dec = as_inflate_zlib(fixed_zlib, sizeof(fixed_zlib), &out_sz);
    CHECK(dec != nullptr);
    CHECK(out_sz == 10u);
    if (dec) {
        CHECK(std::memcmp(dec, "ABABABABAB", 10u) == 0);
        as_release_bytes(dec);
    }

    // 4. Multi-repeat LZ77 zlib stream ("Minecraft Beta 1.7.3! " x 20 = 440 bytes)
    const uint8_t rep_zlib[] = {
        0x78u, 0xDAu, 0xF3u, 0xCDu, 0xCCu, 0x4Bu, 0x4Du, 0x2Eu, 0x4Au, 0x4Cu, 0x2Bu, 0x51u,
        0x70u, 0x4Au, 0x2Du, 0x49u, 0x54u, 0x30u, 0xD4u, 0x33u, 0xD7u, 0x33u, 0x56u, 0x54u,
        0xF0u, 0x1Du, 0x15u, 0x1Du, 0xE4u, 0xA2u, 0x00u, 0xD3u, 0x1Fu, 0x83u, 0x05u
    };
    dec = as_inflate_zlib(rep_zlib, sizeof(rep_zlib), &out_sz);
    CHECK(dec != nullptr);
    CHECK(out_sz == 440u);
    if (dec) {
        CHECK(std::memcmp(dec, "Minecraft Beta 1.7.3! ", 22u) == 0);
        CHECK(std::memcmp(dec + 418u, "Minecraft Beta 1.7.3! ", 22u) == 0);
        as_release_bytes(dec);
    }
}

void test_zip_and_overlay() {
    const auto base_zip = build_test_zip({
        {"terrain.png", {'B', 'A', 'S', 'E'}},
        {"font.txt",    {'A', 'B', 'C'}}
    });
    const auto pack_zip = build_test_zip({
        {"terrain.png", {'P', 'A', 'C', 'K', '!'}},
        {"pack.txt",    {'H', 'D'}}
    });

    as_archive* arc = as_archive_open_memory(base_zip.data(), base_zip.size());
    CHECK(arc != nullptr);
    CHECK(as_archive_count(arc) == 2u);
    CHECK(as_archive_has(arc, "/terrain.png"));
    CHECK(as_archive_set_overlay_memory(arc, pack_zip.data(), pack_zip.size()));
    CHECK(as_archive_count(arc) == 3u); // deduplicated merged_names

    size_t sz = 0;
    uint8_t* data = as_archive_read(arc, "terrain.png", &sz);
    CHECK(data != nullptr && sz == 5u && std::memcmp(data, "PACK!", 5u) == 0);
    as_release_bytes(data);

    uint8_t* missing = as_archive_read(arc, "does_not_exist.bin", &sz);
    CHECK(missing == nullptr);
    CHECK(as_last_error()[0] != '\0');
    as_archive_close(arc);
}

void test_png_and_colormap() {
    // 1. RGBA8 with all 5 filters cycled across 5 rows
    constexpr uint32_t W = 8, H = 5;
    std::vector<uint8_t> rgba(W * H * 4u);
    for (uint32_t y = 0; y < H; ++y) {
        for (uint32_t x = 0; x < W; ++x) {
            const size_t i = (y * W + x) * 4u;
            rgba[i + 0u] = static_cast<uint8_t>(x * 31u + y * 17u);
            rgba[i + 1u] = static_cast<uint8_t>(y * 45u + 10u);
            rgba[i + 2u] = static_cast<uint8_t>(255u - x * 20u);
            rgba[i + 3u] = static_cast<uint8_t>((x + y) & 1u ? 255u : 128u);
        }
    }
    const auto png_rgba = encode_test_png(W, H, 8, 6, rgba, W * 4u, 4u, true);
    as_image img{};
    CHECK(as_image_decode_png(png_rgba.data(), png_rgba.size(), &img));
    CHECK(img.width == static_cast<int32_t>(W) && img.height == static_cast<int32_t>(H));
    CHECK(std::memcmp(img.pixels, rgba.data(), rgba.size()) == 0);

    // Crop tile check
    as_image tile{};
    CHECK(as_image_crop_tile(&img, 1, 2, 1, &tile));
    CHECK(tile.width == 4 && tile.height == 5);
    as_image_destroy(&tile);
    as_image_destroy(&img);

    // 2. Indexed PLTE + tRNS (color_type=3, bit_depth=8)
    const std::vector<uint8_t> plte = {255, 0, 0, 0, 255, 0};
    const std::vector<uint8_t> trns = {100};
    const std::vector<uint8_t> idx_pixels = {0, 1, 1, 0};
    const auto png_idx = encode_test_png(2, 2, 8, 3, idx_pixels, 2, 1, false, plte, trns);
    CHECK(as_image_decode_png(png_idx.data(), png_idx.size(), &img));
    CHECK(img.pixels[0] == 255 && img.pixels[3] == 100);
    CHECK(img.pixels[4] == 0 && img.pixels[5] == 255 && img.pixels[7] == 255);
    as_image_destroy(&img);

    // 3. Biome colormap sample (rainforest=(1.0,1.0)->(0,0), desert=(1.0,0.0)->(0,255))
    as_image cmap{};
    cmap.width  = 256;
    cmap.height = 256;
    cmap.pixels = as::alloc_bytes(256u * 256u * 4u);
    std::memset(cmap.pixels, 0, 256u * 256u * 4u);
    cmap.pixels[0] = 40; cmap.pixels[1] = 220; cmap.pixels[2] = 60; cmap.pixels[3] = 255; // (0,0) rainforest
    const size_t des = (255u * 256u + 0u) * 4u;
    cmap.pixels[des + 0] = 210; cmap.pixels[des + 1] = 190; cmap.pixels[des + 2] = 90; cmap.pixels[des + 3] = 255;

    const as_color rf = as_colormap_sample(&cmap, 1.0, 1.0);
    const as_color ds = as_colormap_sample(&cmap, 1.0, 0.0);
    CHECK(rf.r == 40 && rf.g == 220 && rf.b == 60);
    CHECK(ds.r == 210 && ds.g == 190 && ds.b == 90);
    as_image_destroy(&cmap);
}

void test_fx_simulation() {
    as_fx_state* fx = as_fx_create(nullptr, nullptr, 16);
    CHECK(fx != nullptr);
    for (int i = 0; i < 40; ++i) {
        as_fx_step(fx, 0.75f, 0.25f, false);
    }

    const as_fx_kind kinds[] = {
        AS_FX_WATER_STILL, AS_FX_WATER_FLOW, AS_FX_LAVA_STILL,
        AS_FX_FIRE_0, AS_FX_PORTAL, AS_FX_COMPASS
    };
    for (as_fx_kind k : kinds) {
        as_fx_frame frame{};
        CHECK(as_fx_get_frame(fx, k, &frame));
        CHECK(frame.pixels != nullptr && frame.width == 16 && frame.height == 16);
        uint64_t sum = 0;
        for (size_t i = 0; i < 16u * 16u * 4u; ++i) sum += frame.pixels[i];
        CHECK(sum > 0u);
    }

    as_image atlas{};
    atlas.width  = 256;
    atlas.height = 256;
    atlas.pixels = as::alloc_bytes(256u * 256u * 4u);
    std::memset(atlas.pixels, 0, 256u * 256u * 4u);
    CHECK(as_fx_blit_to_image(fx, AS_FX_WATER_FLOW, &atlas));
    as_image_destroy(&atlas);
    as_fx_destroy(fx);
}

void test_font_lines_lang() {
    as_image font_img{};
    font_img.width  = 128;
    font_img.height = 128;
    font_img.pixels = as::alloc_bytes(128u * 128u * 4u);
    std::memset(font_img.pixels, 0, 128u * 128u * 4u);

    // Paint glyph 'A' (index 65 -> col=1, row=4) across columns 0..4 (width = 5 + 1 = 6)
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 5; ++x) {
            const size_t idx = (static_cast<size_t>(4 * 8 + y) * 128u + static_cast<size_t>(1 * 8 + x)) * 4u;
            font_img.pixels[idx + 3u] = 255u;
        }
    }

    as_font font{};
    CHECK(as_font_build(&font_img, nullptr, 0u, &font));
    CHECK(font.cell_size == 8);
    CHECK(font.widths[32] == 4);
    CHECK(font.widths[65] == 6);
    // "§aA A" -> skips "§a", measures 'A'(6) + ' '(4) + 'A'(6) = 16
    CHECK(as_font_measure_text(&font, "\xC2\xA7" "aA A") == 16);
    as_image_destroy(&font_img);

    const char* splashes = "Hello Beta!\r\n\r\nZero Deps!\n";
    as_lines lines{};
    CHECK(as_lines_parse(splashes, std::strlen(splashes), &lines));
    CHECK(lines.count == 2u);
    CHECK(std::strcmp(lines.items[0], "Hello Beta!") == 0);
    CHECK(std::strcmp(lines.items[1], "Zero Deps!") == 0);
    as_lines_destroy(&lines);

    as_lang* lang = as_lang_create();
    const char* lang_txt = "# Comment\ntile.stone.name=Stone\nitem.apple.name=Apple\r\n";
    CHECK(as_lang_parse(lang, lang_txt, std::strlen(lang_txt)));
    CHECK(as_lang_count(lang) == 2u);
    CHECK(std::strcmp(as_lang_get(lang, "tile.stone.name"), "Stone") == 0);
    as_lang_destroy(lang);
}

} // namespace

int main() {
    CHECK(as_run_c11_abi_smoke() == 0);
    test_deflate_and_zlib();
    test_zip_and_overlay();
    test_png_and_colormap();
    test_fx_simulation();
    test_font_lines_lang();

    if (g_failures == 0) {
        std::printf("test_core: ALL CHECKS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "test_core: %d FAILURE(S)\n", g_failures);
    return 1;
}
