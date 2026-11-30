#include "assets.h"
#include "test_vorbis_fixture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

bool write_bmp_rgba(const fs::path& path, const uint8_t* rgba, int32_t w, int32_t h, int32_t scale = 1) {
    if (!rgba || w <= 0 || h <= 0 || scale <= 0) return false;
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;

    const int32_t ow         = w * scale;
    const int32_t oh         = h * scale;
    const uint32_t row_bytes = static_cast<uint32_t>(ow) * 3u;
    const uint32_t row_pad   = (4u - (row_bytes & 3u)) & 3u;
    const uint32_t stride    = row_bytes + row_pad;
    const uint32_t img_size  = stride * static_cast<uint32_t>(oh);
    const uint32_t file_size = 54u + img_size;

    auto w16 = [&](uint16_t v) {
        const uint8_t b[2] = {static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>(v >> 8)};
        out.write(reinterpret_cast<const char*>(b), 2);
    };
    auto w32 = [&](uint32_t v) {
        const uint8_t b[4] = {
            static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>((v >> 8) & 0xFFu),
            static_cast<uint8_t>((v >> 16) & 0xFFu), static_cast<uint8_t>((v >> 24) & 0xFFu)
        };
        out.write(reinterpret_cast<const char*>(b), 4);
    };

    out.write("BM", 2);
    w32(file_size);
    w16(0u);
    w16(0u);
    w32(54u);

    w32(40u);
    w32(static_cast<uint32_t>(ow));
    w32(static_cast<uint32_t>(oh));
    w16(1u);
    w16(24u);
    w32(0u);
    w32(img_size);
    w32(2835u);
    w32(2835u);
    w32(0u);
    w32(0u);

    std::vector<uint8_t> row(stride, 0u);
    for (int32_t y = oh - 1; y >= 0; --y) {
        const int32_t sy = y / scale;
        for (int32_t x = 0; x < ow; ++x) {
            const int32_t sx = x / scale;
            const size_t idx = (static_cast<size_t>(sy) * static_cast<size_t>(w) + static_cast<size_t>(sx)) * 4u;
            const uint8_t a  = rgba[idx + 3u];
            const uint8_t bg = (((x / 4) ^ (y / 4)) & 1) ? 48u : 32u;
            row[static_cast<size_t>(x) * 3u + 0u] = static_cast<uint8_t>((rgba[idx + 2u] * a + bg * (255u - a)) / 255u);
            row[static_cast<size_t>(x) * 3u + 1u] = static_cast<uint8_t>((rgba[idx + 1u] * a + bg * (255u - a)) / 255u);
            row[static_cast<size_t>(x) * 3u + 2u] = static_cast<uint8_t>((rgba[idx + 0u] * a + bg * (255u - a)) / 255u);
        }
        out.write(reinterpret_cast<const char*>(row.data()), static_cast<std::streamsize>(stride));
    }
    return out.good();
}

bool write_wav_pcm16(const fs::path& path, const as_sound& sound) {
    if (!sound.samples || sound.frames == 0u || sound.channels == 0u) return false;
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;

    const uint32_t data_bytes  = sound.frames * sound.channels * 2u;
    const uint32_t riff_size   = 36u + data_bytes;
    const uint32_t byte_rate   = sound.sample_rate * sound.channels * 2u;
    const uint16_t block_align = static_cast<uint16_t>(sound.channels * 2u);

    auto w16 = [&](uint16_t v) {
        const uint8_t b[2] = {static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>(v >> 8)};
        out.write(reinterpret_cast<const char*>(b), 2);
    };
    auto w32 = [&](uint32_t v) {
        const uint8_t b[4] = {
            static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>((v >> 8) & 0xFFu),
            static_cast<uint8_t>((v >> 16) & 0xFFu), static_cast<uint8_t>((v >> 24) & 0xFFu)
        };
        out.write(reinterpret_cast<const char*>(b), 4);
    };

    out.write("RIFF", 4); w32(riff_size); out.write("WAVE", 4);
    out.write("fmt ", 4); w32(16u); w16(1u); w16(sound.channels);
    w32(sound.sample_rate); w32(byte_rate); w16(block_align); w16(16u);
    out.write("data", 4); w32(data_bytes);

    const size_t total = static_cast<size_t>(sound.frames) * sound.channels;
    std::vector<int16_t> pcm16(total);
    for (size_t i = 0; i < total; ++i) {
        const float clamped = std::clamp(sound.samples[i], -1.0f, 1.0f);
        pcm16[i] = static_cast<int16_t>(std::lround(clamped * 32767.0f));
    }
    out.write(reinterpret_cast<const char*>(pcm16.data()), static_cast<std::streamsize>(data_bytes));
    return out.good();
}

bool export_fx_strip(const as_fx_state* fx, const fs::path& out_path) {
    const as_fx_kind kinds[] = {
        AS_FX_WATER_STILL, AS_FX_WATER_FLOW, AS_FX_LAVA_STILL,
        AS_FX_LAVA_FLOW,   AS_FX_FIRE_0,     AS_FX_PORTAL
    };
    constexpr int32_t kCount = 6;
    constexpr int32_t kRes   = 16;
    std::vector<uint8_t> strip(static_cast<size_t>(kRes * kCount) * kRes * 4u, 0u);

    for (int32_t idx = 0; idx < kCount; ++idx) {
        as_fx_frame frame{};
        if (!as_fx_get_frame(fx, kinds[idx], &frame) || !frame.pixels) return false;
        for (int32_t y = 0; y < kRes; ++y) {
            std::memcpy(
                strip.data() + (static_cast<size_t>(y) * (kRes * kCount) + static_cast<size_t>(idx * kRes)) * 4u,
                frame.pixels + static_cast<size_t>(y) * kRes * 4u,
                static_cast<size_t>(kRes) * 4u
            );
        }
    }
    return write_bmp_rgba(out_path, strip.data(), kRes * kCount, kRes, 8);
}

as_sound_bank* open_any_sound_bank(const fs::path& target) {
    std::error_code ec;
    // 1. Direct path to pre-1.6.json
    if (fs::is_regular_file(target, ec) && target.extension() == ".json") {
        const fs::path objects = target.parent_path().parent_path() / "objects";
        return as_sound_bank_open_index(target.string().c_str(), objects.string().c_str());
    }
    // 2. Mojang assets/ directory containing indexes/pre-1.6.json + objects/
    const fs::path idx_json = target / "indexes" / "pre-1.6.json";
    const fs::path objects  = target / "objects";
    if (fs::is_regular_file(idx_json, ec) && fs::is_directory(objects, ec)) {
        return as_sound_bank_open_index(idx_json.string().c_str(), objects.string().c_str());
    }
    // 3. Legacy resources/ directory tree
    return as_sound_bank_open(target.string().c_str());
}

std::string sanitize_filename(std::string_view logical_path) {
    std::string out(logical_path);
    for (char& c : out) {
        if (c == '/' || c == '\\' || c == ':') c = '_';
    }
    return out;
}

void inspect_and_export_music(const fs::path& assets_or_res, const fs::path& out_dir) {
    as_sound_bank* bank = open_any_sound_bank(assets_or_res);
    if (!bank) {
        std::fprintf(stderr, "Failed to open sound bank '%s': %s\n",
                     assets_or_res.string().c_str(), as_last_error());
        return;
    }

    const size_t total = as_sound_bank_count(bank);
    std::printf("Sound bank opened: %zu indexed entries\n", total);

    size_t decoded_ok   = 0;
    size_t decoded_fail = 0;
    size_t music_saved  = 0;
    double total_sec    = 0.0;

    for (size_t i = 0; i < total; ++i) {
        const char* name = as_sound_bank_name(bank, i);
        if (!name) continue;
        const std::string logical(name);
        if (!logical.ends_with(".ogg") && !logical.ends_with(".mus")) {
            continue;
        }

        const bool is_music_or_disc =
            (logical.find("music/") != std::string::npos) ||
            (logical.find("records/") != std::string::npos) ||
            (logical.find("streaming/") != std::string::npos);

        as_sound snd{};
        if (!as_sound_bank_load(bank, name, &snd)) {
            ++decoded_fail;
            std::fprintf(stderr, "  [FAIL] %s -> %s\n", name, as_last_error());
            continue;
        }

        ++decoded_ok;
        const double dur = (snd.sample_rate > 0u)
            ? (static_cast<double>(snd.frames) / static_cast<double>(snd.sample_rate))
            : 0.0;
        total_sec += dur;

        if (is_music_or_disc) {
            const fs::path wav_out = out_dir / (sanitize_filename(logical) + ".wav");
            if (write_wav_pcm16(wav_out, snd)) {
                ++music_saved;
                std::printf("  [MUSIC EXPORTED] %s -> %.1fs (%u Hz, %u ch) => %s\n",
                            name, dur, snd.sample_rate, snd.channels, wav_out.string().c_str());
            }
        }
        as_sound_destroy(&snd);
    }

    std::printf("Audio verification summary: %zu decoded OK, %zu failed, %.1f total seconds, %zu music tracks exported\n",
                decoded_ok, decoded_fail, total_sec, music_saved);
    as_sound_bank_close(bank);
}

int run_synthetic_mode(const fs::path& out_dir) {
    fs::create_directories(out_dir);

    as_fx_state* fx = as_fx_create(nullptr, nullptr, 16);
    if (!fx) {
        std::fprintf(stderr, "Failed to create FX state: %s\n", as_last_error());
        return 1;
    }
    for (int i = 0; i < 40; ++i) {
        as_fx_step(fx, 0.5f, 0.25f, false);
    }

    const fs::path bmp_path = out_dir / "fx_water_lava_portal.bmp";
    if (!export_fx_strip(fx, bmp_path)) {
        std::fprintf(stderr, "Failed writing %s\n", bmp_path.string().c_str());
        as_fx_destroy(fx);
        return 1;
    }
    as_fx_destroy(fx);

    const auto ogg_bytes = as::test::build_synthetic_vorbis_chime(80u, 9900u);
    as_sound sound{};
    if (!as_sound_decode_ogg(ogg_bytes.data(), ogg_bytes.size(), &sound)) {
        std::fprintf(stderr, "Failed decoding synthetic Vorbis chime: %s\n", as_last_error());
        return 1;
    }

    const fs::path wav_path = out_dir / "decoded_chime.wav";
    const bool ok = write_wav_pcm16(wav_path, sound);
    as_sound_destroy(&sound);
    if (!ok) {
        std::fprintf(stderr, "Failed writing %s\n", wav_path.string().c_str());
        return 1;
    }

    std::printf("test_inspect (synthetic): exported %s and %s\n",
                bmp_path.string().c_str(), wav_path.string().c_str());
    return 0;
}

int run_real_jar_mode(const char* jar_path, const char* assets_dir, const fs::path& out_dir) {
    fs::create_directories(out_dir);

    as_archive* arc = as_archive_open(jar_path);
    if (!arc) {
        std::fprintf(stderr, "Failed to open JAR '%s': %s\n", jar_path, as_last_error());
        return 1;
    }
    std::printf("Opened %s (%zu entries)\n", jar_path, as_archive_count(arc));

    as_image terrain{}, items{}, dial{}, font_img{}, grass{}, foliage{};
    const bool has_terrain = as_image_load_archive(arc, "terrain.png", &terrain);
    const bool has_items   = as_image_load_archive(arc, "gui/items.png", &items);
    const bool has_dial    = as_image_load_archive(arc, "misc/dial.png", &dial);
    const bool has_font    = as_image_load_archive(arc, "font/default.png", &font_img);
    const bool has_grass   = as_image_load_archive(arc, "misc/grasscolor.png", &grass);
    const bool has_foliage = as_image_load_archive(arc, "misc/foliagecolor.png", &foliage);

    as_fx_state* fx = as_fx_create(has_items ? &items : nullptr, has_dial ? &dial : nullptr, 16);
    if (fx) {
        for (int i = 0; i < 30; ++i) {
            as_fx_step(fx, 1.0f, 0.35f, false);
        }
        (void)export_fx_strip(fx, out_dir / "fx_water_lava_portal.bmp");

        if (has_terrain) {
            as_fx_blit_to_image(fx, AS_FX_WATER_STILL, &terrain);
            as_fx_blit_to_image(fx, AS_FX_WATER_FLOW,  &terrain);
            as_fx_blit_to_image(fx, AS_FX_LAVA_STILL,  &terrain);
            as_fx_blit_to_image(fx, AS_FX_LAVA_FLOW,   &terrain);
            as_fx_blit_to_image(fx, AS_FX_FIRE_0,      &terrain);
            as_fx_blit_to_image(fx, AS_FX_PORTAL,      &terrain);
            (void)write_bmp_rgba(out_dir / "terrain_animated.bmp", terrain.pixels, terrain.width, terrain.height, 2);
        }
        if (has_items) {
            as_fx_blit_to_image(fx, AS_FX_COMPASS, &items);
            as_fx_blit_to_image(fx, AS_FX_CLOCK,   &items);
            (void)write_bmp_rgba(out_dir / "items_animated.bmp", items.pixels, items.width, items.height, 2);
        }
        as_fx_destroy(fx);
    }

    if (has_font) {
        (void)write_bmp_rgba(out_dir / "font_default.bmp", font_img.pixels, font_img.width, font_img.height, 2);
        as_font font{};
        if (as_font_load_archive(arc, &font)) {
            std::printf("Font loaded (cell=%d, width('Minecraft Beta 1.7.3')=%d px)\n",
                        font.cell_size, as_font_measure_text(&font, "Minecraft Beta 1.7.3"));
        }
    }
    if (has_grass) {
        const as_color c = as_colormap_sample(&grass, 0.8, 0.4);
        std::printf("Grass colormap (0.8, 0.4) -> RGBA(%u,%u,%u,%u)\n", c.r, c.g, c.b, c.a);
    }
    if (has_foliage) {
        const as_color c = as_colormap_sample(&foliage, 0.8, 0.4);
        std::printf("Foliage colormap (0.8, 0.4) -> RGBA(%u,%u,%u,%u)\n", c.r, c.g, c.b, c.a);
    }

    as_lines splashes{};
    if (as_lines_load_archive(arc, "title/splashes.txt", &splashes)) {
        std::printf("Loaded %zu splash lines (first: \"%s\")\n",
                    splashes.count, splashes.count > 0 ? splashes.items[0] : "");
        as_lines_destroy(&splashes);
    }

    as_lang* lang = as_lang_create();
    if (lang && as_lang_load_archive(lang, arc, "lang/en_US.lang")) {
        std::printf("Loaded %zu lang entries (tile.stone.name=\"%s\")\n",
                    as_lang_count(lang), as_lang_get(lang, "tile.stone.name") ? as_lang_get(lang, "tile.stone.name") : "");
    }
    as_lang_destroy(lang);

    as_image_destroy(&terrain);
    as_image_destroy(&items);
    as_image_destroy(&dial);
    as_image_destroy(&font_img);
    as_image_destroy(&grass);
    as_image_destroy(&foliage);
    as_archive_close(arc);

    if (assets_dir && assets_dir[0] != '\0') {
        inspect_and_export_music(fs::path(assets_dir), out_dir);
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        return run_synthetic_mode(fs::path("test_output"));
    }
    const char* jar_path   = argv[1];
    const char* assets_dir = (argc >= 3) ? argv[2] : "";
    const fs::path out_dir = (argc >= 4) ? fs::path(argv[3]) : fs::path("test_output");
    return run_real_jar_mode(jar_path, assets_dir, out_dir);
}