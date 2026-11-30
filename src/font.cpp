#include "internal.hpp"

#include <algorithm>
#include <cstring>

namespace as {

bool font_build(const as_image& font_image, std::string_view font_txt_utf8, as_font& out_font) {
    clear_error();
    std::memset(&out_font, 0, sizeof(out_font));

    if (!font_image.pixels || font_image.width < 16 || font_image.height < 16) {
        set_error("Font atlas image is invalid or smaller than 16x16");
        return false;
    }

    const int32_t cell_w = font_image.width / 16;
    const int32_t cell_h = font_image.height / 16;
    out_font.cell_size   = cell_w;

    // Scan each 16x16 glyph cell right-to-left for the rightmost non-zero alpha pixel
    for (int32_t glyph = 0; glyph < 256; ++glyph) {
        const int32_t col = glyph % 16;
        const int32_t row = glyph / 16;
        const int32_t bx  = col * cell_w;
        const int32_t by  = row * cell_h;

        int32_t last_col = cell_w - 1;
        for (; last_col >= 0; --last_col) {
            bool column_empty = true;
            for (int32_t cy = 0; cy < cell_h; ++cy) {
                const size_t idx = (static_cast<size_t>(by + cy) * static_cast<size_t>(font_image.width) +
                                    static_cast<size_t>(bx + last_col)) * 4u;
                if (font_image.pixels[idx + 3u] > 0u) {
                    column_empty = false;
                    break;
                }
            }
            if (!column_empty) {
                break;
            }
        }

        if (glyph == 32) {
            // Space character width rule in Beta 1.7.3 (4px at 8x8 cell size)
            out_font.widths[glyph] = static_cast<uint8_t>(std::clamp(cell_w / 2, 1, 255));
        } else if (last_col < 0) {
            out_font.widths[glyph] = 0u;
        } else {
            // Width is (last_col + 1) visible columns + 1px kerning gap
            out_font.widths[glyph] = static_cast<uint8_t>(std::clamp(last_col + 2, 1, 255));
        }
    }

    // Default identity mapping for standard ASCII before applying font.txt overrides
    for (uint32_t i = 0; i < 256u; ++i) {
        out_font.codepoints[i] = i;
    }

    if (!font_txt_utf8.empty()) {
        // Strip UTF-8 BOM if present
        if (font_txt_utf8.size() >= 3u &&
            static_cast<uint8_t>(font_txt_utf8[0]) == 0xEFu &&
            static_cast<uint8_t>(font_txt_utf8[1]) == 0xBBu &&
            static_cast<uint8_t>(font_txt_utf8[2]) == 0xBFu) {
            font_txt_utf8.remove_prefix(3u);
        }

        std::vector<uint32_t> mapped;
        mapped.reserve(224u);

        size_t pos = 0;
        while (pos < font_txt_utf8.size()) {
            size_t eol = font_txt_utf8.find('\n', pos);
            if (eol == std::string_view::npos) {
                eol = font_txt_utf8.size();
            }

            std::string_view line = font_txt_utf8.substr(pos, eol - pos);
            if (!line.empty() && line.back() == '\r') {
                line.remove_suffix(1u);
            }

            pos = (eol < font_txt_utf8.size()) ? (eol + 1u) : font_txt_utf8.size();

            if (line.empty() || line.front() == '#') {
                continue;
            }

            const char* p   = line.data();
            const char* end = line.data() + line.size();
            while (p < end) {
                uint32_t cp = 0;
                if (utf8_next_codepoint(p, end, cp)) {
                    mapped.push_back(cp);
                } else {
                    ++p;
                }
            }
        }

        if (!mapped.empty()) {
            // Beta 1.7.3 font.txt begins at slot 32 (' '), or slot 33 if leading space was omitted
            size_t slot = (mapped[0] == static_cast<uint32_t>('!')) ? 33u : 32u;
            for (uint32_t cp : mapped) {
                if (slot >= 256u) break;
                out_font.codepoints[slot++] = cp;
            }
        }
    }

    return true;
}

bool font_load_archive(const as_archive* arc, as_font& out_font) {
    clear_error();
    std::memset(&out_font, 0, sizeof(out_font));

    if (!arc) {
        set_error("Archive handle is null");
        return false;
    }

    as_image font_img{};
    if (!image_load_archive(arc, "font/default.png", font_img)) {
        return false;
    }

    std::vector<uint8_t> font_txt_raw;
    std::string_view     font_txt_view;
    if (archive_has(arc, "font.txt")) {
        if (!archive_read_vec(arc, "font.txt", font_txt_raw)) {
            image_destroy(font_img);
            return false;
        }
        font_txt_view = std::string_view(
            reinterpret_cast<const char*>(font_txt_raw.data()),
            font_txt_raw.size()
        );
    }

    const bool ok = font_build(font_img, font_txt_view, out_font);
    image_destroy(font_img);
    return ok;
}

int32_t font_find_glyph(const as_font& font, uint32_t codepoint) {
    for (int32_t i = 0; i < 256; ++i) {
        if (font.codepoints[i] == codepoint) {
            return i;
        }
    }
    return -1;
}

int32_t font_measure_text(const as_font& font, std::string_view utf8_text) {
    int32_t width = 0;
    const char* p   = utf8_text.data();
    const char* end = utf8_text.data() + utf8_text.size();

    while (p < end) {
        uint32_t cp = 0;
        if (!utf8_next_codepoint(p, end, cp)) {
            ++p;
            continue;
        }

        // Skip Minecraft Beta 1.7.3 section-sign ('§', U+00A7) color code + following char
        if (cp == 0x00A7u) {
            uint32_t ignored = 0;
            if (p < end && !utf8_next_codepoint(p, end, ignored)) {
                ++p;
            }
            continue;
        }

        const int32_t glyph = font_find_glyph(font, cp);
        if (glyph >= 0) {
            width += static_cast<int32_t>(font.widths[glyph]);
        }
    }

    return width;
}

} // namespace as
