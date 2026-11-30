#include "internal.hpp"

#include <cstring>
#include <exception>

namespace {

uint8_t* copy_vec_to_owned_bytes(const std::vector<uint8_t>& vec, size_t* out_size) {
    uint8_t* buf = as::alloc_bytes(vec.size());
    if (!buf) {
        if (out_size) *out_size = 0u;
        return nullptr;
    }
    if (!vec.empty()) {
        std::memcpy(buf, vec.data(), vec.size());
    }
    if (out_size) *out_size = vec.size();
    return buf;
}

bool make_byte_span(const uint8_t* data, size_t size, std::span<const uint8_t>& out_span) {
    if (size > 0u && !data) {
        as::set_error("Null data pointer with non-zero size");
        return false;
    }
    out_span = (size > 0u) ? std::span<const uint8_t>(data, size) : std::span<const uint8_t>{};
    return true;
}

bool make_text_view(const char* text, size_t size, std::string_view& out_view) {
    if (size > 0u && !text) {
        as::set_error("Null text pointer with non-zero size");
        return false;
    }
    out_view = (size > 0u) ? std::string_view(text, size) : std::string_view{};
    return true;
}

} // namespace

extern "C" {

as_sound_bank* as_sound_bank_open(const char* root_dir) {
    try {
        if (!root_dir) {
            as::set_error("Sound bank root directory is null");
            return nullptr;
        }
        return as::sound_bank_open(std::string_view(root_dir));
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

as_sound_bank* as_sound_bank_open_index(const char* index_json_path, const char* objects_dir) {
    try {
        if (!index_json_path || !objects_dir) {
            as::set_error("Sound bank index path or objects directory is null");
            return nullptr;
        }
        return as::sound_bank_open_index(std::string_view(index_json_path), std::string_view(objects_dir));
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

void as_sound_bank_close(as_sound_bank* bank) {
    try {
        as::sound_bank_close(bank);
    } catch (...) {
    }
}

bool as_sound_bank_has(const as_sound_bank* bank, const char* logical_path) {
    try {
        if (!bank || !logical_path) return false;
        return as::sound_bank_has(bank, std::string_view(logical_path));
    } catch (...) {
        return false;
    }
}

size_t as_sound_bank_count(const as_sound_bank* bank) {
    return as::sound_bank_count(bank);
}

const char* as_sound_bank_name(const as_sound_bank* bank, size_t index) {
    return as::sound_bank_name(bank, index);
}

size_t as_sound_bank_resolve_path(
    const as_sound_bank* bank,
    const char*          logical_path,
    char*                out_buf,
    size_t               out_cap
) {
    try {
        if (!bank || !logical_path) return 0u;
        return as::sound_bank_resolve_path(bank, std::string_view(logical_path), out_buf, out_cap);
    } catch (...) {
        return 0u;
    }
}

uint8_t* as_sound_bank_read_raw(const as_sound_bank* bank, const char* logical_path, size_t* out_size) {
    if (out_size) *out_size = 0u;
    try {
        if (!logical_path) {
            as::set_error("Logical sound path is null");
            return nullptr;
        }
        std::vector<uint8_t> raw;
        if (!as::sound_bank_read_raw_vec(bank, std::string_view(logical_path), raw)) return nullptr;
        return copy_vec_to_owned_bytes(raw, out_size);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

bool as_mus_decrypt(const uint8_t* mus_data, size_t size, const char* filename, uint8_t* out_ogg_data) {
    try {
        std::span<const uint8_t> span;
        if (!make_byte_span(mus_data, size, span)) return false;
        if (!filename) {
            as::set_error("Filename for mus_decrypt is null");
            return false;
        }
        return as::mus_decrypt(span, std::string_view(filename), out_ogg_data);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

// Note: Ogg/Vorbis audio C ABI bindings (as_sound_bank_load, as_sound_decode_*,
// as_sound_load_file, as_sound_destroy, as_stream_*) are deferred to the ogg phase.

bool as_font_build(const as_image* font_image, const char* font_txt_utf8, size_t font_txt_size, as_font* out_font) {
    try {
        if (!font_image || !out_font) {
            as::set_error("Font image or output font pointer is null");
            return false;
        }
        std::string_view txt_view;
        if (!make_text_view(font_txt_utf8, font_txt_size, txt_view)) return false;
        return as::font_build(*font_image, txt_view, *out_font);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_font_load_archive(const as_archive* arc, as_font* out_font) {
    try {
        if (!out_font) {
            as::set_error("Output font pointer is null");
            return false;
        }
        return as::font_load_archive(arc, *out_font);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

int32_t as_font_find_glyph(const as_font* font, uint32_t codepoint) {
    if (!font) return -1;
    return as::font_find_glyph(*font, codepoint);
}

int32_t as_font_measure_text(const as_font* font, const char* utf8_text) {
    try {
        if (!font || !utf8_text) return 0;
        return as::font_measure_text(*font, std::string_view(utf8_text));
    } catch (...) {
        return 0;
    }
}

bool as_lines_parse(const char* utf8_text, size_t size, as_lines* out_lines) {
    try {
        if (!out_lines) {
            as::set_error("Output lines pointer is null");
            return false;
        }
        std::string_view view;
        if (!make_text_view(utf8_text, size, view)) {
            *out_lines = as_lines{nullptr, 0u};
            return false;
        }
        return as::lines_parse(view, *out_lines);
    } catch (const std::exception& e) {
        if (out_lines) *out_lines = as_lines{nullptr, 0u};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_lines) *out_lines = as_lines{nullptr, 0u};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_lines_load_archive(const as_archive* arc, const char* entry_path, as_lines* out_lines) {
    try {
        if (!out_lines) {
            as::set_error("Output lines pointer is null");
            return false;
        }
        if (!entry_path) {
            *out_lines = as_lines{nullptr, 0u};
            as::set_error("Archive entry path is null");
            return false;
        }
        return as::lines_load_archive(arc, std::string_view(entry_path), *out_lines);
    } catch (const std::exception& e) {
        if (out_lines) *out_lines = as_lines{nullptr, 0u};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_lines) *out_lines = as_lines{nullptr, 0u};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

void as_lines_destroy(as_lines* lines) {
    if (!lines) return;
    as::lines_destroy(*lines);
}

as_lang* as_lang_create(void) {
    try {
        return as::lang_create();
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

bool as_lang_parse(as_lang* lang, const char* utf8_text, size_t size) {
    try {
        std::string_view view;
        if (!make_text_view(utf8_text, size, view)) return false;
        return as::lang_parse(lang, view);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_lang_load_archive(as_lang* lang, const as_archive* arc, const char* entry_path) {
    try {
        if (!entry_path) {
            as::set_error("Archive entry path is null");
            return false;
        }
        return as::lang_load_archive(lang, arc, std::string_view(entry_path));
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

const char* as_lang_get(const as_lang* lang, const char* key) {
    try {
        if (!lang || !key) return nullptr;
        return as::lang_get(lang, std::string_view(key));
    } catch (...) {
        return nullptr;
    }
}

size_t as_lang_count(const as_lang* lang) {
    return as::lang_count(lang);
}

void as_lang_destroy(as_lang* lang) {
    try {
        as::lang_destroy(lang);
    } catch (...) {
    }
}

as_fx_state* as_fx_create(const as_image* items_atlas, const as_image* dial_image, int32_t tile_resolution) {
    try {
        return as::fx_create(items_atlas, dial_image, tile_resolution);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

void as_fx_destroy(as_fx_state* fx) {
    try {
        as::fx_destroy(fx);
    } catch (...) {
    }
}

void as_fx_step(as_fx_state* fx, float compass_angle_rad, float celestial_angle, bool is_nether) {
    try {
        as::fx_step(fx, compass_angle_rad, celestial_angle, is_nether);
    } catch (...) {
    }
}

bool as_fx_get_frame(const as_fx_state* fx, as_fx_kind kind, as_fx_frame* out_frame) {
    try {
        if (!out_frame) {
            as::set_error("Output FX frame pointer is null");
            return false;
        }
        return as::fx_get_frame(fx, kind, *out_frame);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_fx_blit_to_image(const as_fx_state* fx, as_fx_kind kind, as_image* dst_atlas) {
    try {
        if (!dst_atlas) {
            as::set_error("Destination atlas pointer is null");
            return false;
        }
        return as::fx_blit_to_image(fx, kind, *dst_atlas);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

} // extern "C"
