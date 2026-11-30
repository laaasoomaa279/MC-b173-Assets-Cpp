#include "internal.hpp"

#include <exception>

namespace {

bool make_byte_span(const uint8_t* data, size_t size, std::span<const uint8_t>& out_span) {
    if (size > 0u && !data) {
        as::set_error("Null data pointer with non-zero size");
        return false;
    }
    out_span = (size > 0u) ? std::span<const uint8_t>(data, size) : std::span<const uint8_t>{};
    return true;
}

} // namespace

extern "C" {

bool as_sound_bank_load(const as_sound_bank* bank, const char* logical_path, as_sound* out_sound) {
    try {
        if (!out_sound) {
            as::set_error("Output sound pointer is null");
            return false;
        }
        if (!logical_path) {
            *out_sound = as_sound{nullptr, 0u, 0u, 0u};
            as::set_error("Logical sound path is null");
            return false;
        }
        return as::sound_bank_load(bank, std::string_view(logical_path), *out_sound);
    } catch (const std::exception& e) {
        if (out_sound) *out_sound = as_sound{nullptr, 0u, 0u, 0u};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_sound) *out_sound = as_sound{nullptr, 0u, 0u, 0u};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_sound_decode_ogg(const uint8_t* ogg_data, size_t ogg_size, as_sound* out_sound) {
    try {
        if (!out_sound) {
            as::set_error("Output sound pointer is null");
            return false;
        }
        std::span<const uint8_t> span;
        if (!make_byte_span(ogg_data, ogg_size, span)) {
            *out_sound = as_sound{nullptr, 0u, 0u, 0u};
            return false;
        }
        return as::sound_decode_ogg(span, *out_sound);
    } catch (const std::exception& e) {
        if (out_sound) *out_sound = as_sound{nullptr, 0u, 0u, 0u};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_sound) *out_sound = as_sound{nullptr, 0u, 0u, 0u};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_sound_decode_mus(const uint8_t* mus_data, size_t mus_size, const char* filename, as_sound* out_sound) {
    try {
        if (!out_sound) {
            as::set_error("Output sound pointer is null");
            return false;
        }
        std::span<const uint8_t> span;
        if (!make_byte_span(mus_data, mus_size, span)) {
            *out_sound = as_sound{nullptr, 0u, 0u, 0u};
            return false;
        }
        if (!filename) {
            *out_sound = as_sound{nullptr, 0u, 0u, 0u};
            as::set_error("Filename for mus decode is null");
            return false;
        }
        return as::sound_decode_mus(span, std::string_view(filename), *out_sound);
    } catch (const std::exception& e) {
        if (out_sound) *out_sound = as_sound{nullptr, 0u, 0u, 0u};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_sound) *out_sound = as_sound{nullptr, 0u, 0u, 0u};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_sound_load_file(const char* file_path, as_sound* out_sound) {
    try {
        if (!out_sound) {
            as::set_error("Output sound pointer is null");
            return false;
        }
        if (!file_path) {
            *out_sound = as_sound{nullptr, 0u, 0u, 0u};
            as::set_error("Sound file path is null");
            return false;
        }
        return as::sound_load_file(std::string_view(file_path), *out_sound);
    } catch (const std::exception& e) {
        if (out_sound) *out_sound = as_sound{nullptr, 0u, 0u, 0u};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_sound) *out_sound = as_sound{nullptr, 0u, 0u, 0u};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

void as_sound_destroy(as_sound* sound) {
    if (!sound) return;
    as::sound_destroy(*sound);
}

as_audio_stream* as_stream_open_file(const char* file_path) {
    try {
        if (!file_path) {
            as::set_error("Audio stream file path is null");
            return nullptr;
        }
        return as::stream_open_file(std::string_view(file_path));
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

as_audio_stream* as_stream_open_memory(const uint8_t* ogg_data, size_t ogg_size) {
    try {
        std::span<const uint8_t> span;
        if (!make_byte_span(ogg_data, ogg_size, span)) return nullptr;
        return as::stream_open_memory(span);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

as_audio_stream* as_stream_open_bank(const as_sound_bank* bank, const char* logical_path) {
    try {
        if (!logical_path) {
            as::set_error("Logical sound path is null");
            return nullptr;
        }
        return as::stream_open_bank(bank, std::string_view(logical_path));
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

void as_stream_close(as_audio_stream* stream) {
    try {
        as::stream_close(stream);
    } catch (...) {
    }
}

void as_stream_info_get(const as_audio_stream* stream, as_stream_info* out_info) {
    if (!out_info) return;
    as::stream_info_get(stream, *out_info);
}

uint32_t as_stream_read_frames(as_audio_stream* stream, float* out_pcm, uint32_t max_frames) {
    try {
        return as::stream_read_frames(stream, out_pcm, max_frames);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return 0u;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return 0u;
    }
}

bool as_stream_rewind(as_audio_stream* stream) {
    try {
        return as::stream_rewind(stream);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

} // extern "C"
