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

} // namespace

extern "C" {

const char* as_last_error(void) {
    return as::last_error();
}

void as_release_bytes(void* data) {
    as::release_bytes(data);
}

uint8_t* as_inflate_raw(const uint8_t* src, size_t src_size, size_t* out_size) {
    if (out_size) *out_size = 0u;
    try {
        std::span<const uint8_t> span;
        if (!make_byte_span(src, src_size, span)) return nullptr;
        std::vector<uint8_t> decoded;
        if (!as::inflate_raw(span, decoded)) return nullptr;
        return copy_vec_to_owned_bytes(decoded, out_size);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

uint8_t* as_inflate_zlib(const uint8_t* src, size_t src_size, size_t* out_size) {
    if (out_size) *out_size = 0u;
    try {
        std::span<const uint8_t> span;
        if (!make_byte_span(src, src_size, span)) return nullptr;
        std::vector<uint8_t> decoded;
        if (!as::inflate_zlib(span, decoded)) return nullptr;
        return copy_vec_to_owned_bytes(decoded, out_size);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

as_archive* as_archive_open(const char* file_path) {
    try {
        if (!file_path) {
            as::set_error("Archive file path is null");
            return nullptr;
        }
        return as::archive_open_file(std::string_view(file_path));
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

as_archive* as_archive_open_memory(const uint8_t* data, size_t size) {
    try {
        std::span<const uint8_t> span;
        if (!make_byte_span(data, size, span)) return nullptr;
        return as::archive_open_memory(span);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

void as_archive_close(as_archive* arc) {
    try {
        as::archive_close(arc);
    } catch (...) {
    }
}

bool as_archive_set_overlay(as_archive* arc, const char* pack_path) {
    try {
        if (!pack_path) {
            as::set_error("Overlay pack path is null");
            return false;
        }
        return as::archive_set_overlay_file(arc, std::string_view(pack_path));
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_archive_set_overlay_memory(as_archive* arc, const uint8_t* data, size_t size) {
    try {
        std::span<const uint8_t> span;
        if (!make_byte_span(data, size, span)) return false;
        return as::archive_set_overlay_memory(arc, span);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return false;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_archive_has(const as_archive* arc, const char* entry_path) {
    try {
        if (!arc || !entry_path) return false;
        return as::archive_has(arc, std::string_view(entry_path));
    } catch (...) {
        return false;
    }
}

size_t as_archive_count(const as_archive* arc) {
    return as::archive_count(arc);
}

const char* as_archive_name(const as_archive* arc, size_t index) {
    return as::archive_name(arc, index);
}

uint8_t* as_archive_read(const as_archive* arc, const char* entry_path, size_t* out_size) {
    if (out_size) *out_size = 0u;
    try {
        if (!entry_path) {
            as::set_error("Archive entry path is null");
            return nullptr;
        }
        std::vector<uint8_t> data;
        if (!as::archive_read_vec(arc, std::string_view(entry_path), data)) return nullptr;
        return copy_vec_to_owned_bytes(data, out_size);
    } catch (const std::exception& e) {
        as::set_error(e.what());
        return nullptr;
    } catch (...) {
        as::set_error("Unhandled C++ exception");
        return nullptr;
    }
}

bool as_image_decode_png(const uint8_t* png_data, size_t png_size, as_image* out_image) {
    try {
        if (!out_image) {
            as::set_error("Output image pointer is null");
            return false;
        }
        std::span<const uint8_t> span;
        if (!make_byte_span(png_data, png_size, span)) {
            *out_image = as_image{nullptr, 0, 0};
            return false;
        }
        return as::image_decode_png(span, *out_image);
    } catch (const std::exception& e) {
        if (out_image) *out_image = as_image{nullptr, 0, 0};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_image) *out_image = as_image{nullptr, 0, 0};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_image_load_file(const char* file_path, as_image* out_image) {
    try {
        if (!out_image) {
            as::set_error("Output image pointer is null");
            return false;
        }
        if (!file_path) {
            *out_image = as_image{nullptr, 0, 0};
            as::set_error("Image file path is null");
            return false;
        }
        return as::image_load_file(std::string_view(file_path), *out_image);
    } catch (const std::exception& e) {
        if (out_image) *out_image = as_image{nullptr, 0, 0};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_image) *out_image = as_image{nullptr, 0, 0};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_image_load_archive(const as_archive* arc, const char* entry_path, as_image* out_image) {
    try {
        if (!out_image) {
            as::set_error("Output image pointer is null");
            return false;
        }
        if (!entry_path) {
            *out_image = as_image{nullptr, 0, 0};
            as::set_error("Archive entry path is null");
            return false;
        }
        return as::image_load_archive(arc, std::string_view(entry_path), *out_image);
    } catch (const std::exception& e) {
        if (out_image) *out_image = as_image{nullptr, 0, 0};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_image) *out_image = as_image{nullptr, 0, 0};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

bool as_image_crop_tile(
    const as_image* atlas,
    int32_t         tile_index,
    int32_t         grid_cols,
    int32_t         grid_rows,
    as_image*       out_tile
) {
    try {
        if (!out_tile) {
            as::set_error("Output tile pointer is null");
            return false;
        }
        if (!atlas) {
            *out_tile = as_image{nullptr, 0, 0};
            as::set_error("Source atlas pointer is null");
            return false;
        }
        return as::image_crop_tile(*atlas, tile_index, grid_cols, grid_rows, *out_tile);
    } catch (const std::exception& e) {
        if (out_tile) *out_tile = as_image{nullptr, 0, 0};
        as::set_error(e.what());
        return false;
    } catch (...) {
        if (out_tile) *out_tile = as_image{nullptr, 0, 0};
        as::set_error("Unhandled C++ exception");
        return false;
    }
}

void as_image_destroy(as_image* image) {
    if (!image) return;
    as::image_destroy(*image);
}

as_color as_colormap_sample(const as_image* colormap, double temperature, double humidity) {
    if (!colormap) return as_color{255u, 255u, 255u, 255u};
    return as::colormap_sample(*colormap, temperature, humidity);
}

} // extern "C"
