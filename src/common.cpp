#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <new>

namespace as {

namespace {

thread_local std::string g_last_error;

constexpr std::array<uint32_t, 256> make_crc32_table() noexcept {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        table[i] = c;
    }
    return table;
}

constexpr auto kCrc32Table = make_crc32_table();

} // namespace

void clear_error() {
    g_last_error.clear();
}

void set_error(std::string_view message) {
    g_last_error.assign(message.data(), message.size());
}

const char* last_error() {
    return g_last_error.c_str();
}

uint8_t* alloc_bytes(size_t count) {
    const size_t alloc_size = (count == 0) ? 1u : count;
    auto* ptr = new (std::nothrow) uint8_t[alloc_size];
    if (!ptr) {
        set_error("Out of memory allocating byte buffer");
        return nullptr;
    }
    if (count == 0) {
        ptr[0] = 0;
    }
    return ptr;
}

void release_bytes(void* ptr) {
    delete[] static_cast<uint8_t*>(ptr);
}

bool read_entire_file(std::string_view path, std::vector<uint8_t>& out) {
    clear_error();
    out.clear();

    if (path.empty()) {
        set_error("File path is empty");
        return false;
    }

    std::string path_str(path);
    std::ifstream file(path_str, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        set_error("Failed to open file: " + path_str);
        return false;
    }

    const std::streampos end_pos = file.tellg();
    if (end_pos < 0) {
        set_error("Failed to determine file size: " + path_str);
        return false;
    }

    const auto file_size = static_cast<size_t>(end_pos);
    file.seekg(0, std::ios::beg);
    if (!file.good()) {
        set_error("Failed to seek to beginning of file: " + path_str);
        return false;
    }

    out.resize(file_size);
    if (file_size > 0) {
        file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(file_size));
        if (!file || static_cast<size_t>(file.gcount()) != file_size) {
            out.clear();
            set_error("Failed to read entire file: " + path_str);
            return false;
        }
    }

    return true;
}

std::string normalize_entry_path(std::string_view path) {
    std::string result;
    result.reserve(path.size());

    for (char ch : path) {
        result.push_back((ch == '\\') ? '/' : ch);
    }

    // Collapse repeated slashes
    std::string collapsed;
    collapsed.reserve(result.size());
    bool prev_slash = false;
    for (char ch : result) {
        if (ch == '/') {
            if (!prev_slash) {
                collapsed.push_back(ch);
            }
            prev_slash = true;
        } else {
            collapsed.push_back(ch);
            prev_slash = false;
        }
    }

    // Strip leading "/" and "./" prefixes repeatedly
    size_t start = 0;
    while (start < collapsed.size()) {
        if (collapsed[start] == '/') {
            ++start;
        } else if (start + 1 < collapsed.size() && collapsed[start] == '.' && collapsed[start + 1] == '/') {
            start += 2;
        } else {
            break;
        }
    }

    return collapsed.substr(start);
}

uint32_t crc32_ieee(std::span<const uint8_t> data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint8_t b : data) {
        crc = kCrc32Table[(crc ^ b) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

uint32_t adler32(std::span<const uint8_t> data) {
    constexpr uint32_t kModAdler = 65521u;
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;

    size_t i = 0;
    const size_t n = data.size();
    while (i < n) {
        // Process up to 5552 bytes before modulo to avoid uint32_t overflow
        const size_t chunk = std::min<size_t>(n - i, 5552u);
        for (size_t j = 0; j < chunk; ++j) {
            s1 += data[i + j];
            s2 += s1;
        }
        s1 %= kModAdler;
        s2 %= kModAdler;
        i += chunk;
    }

    return (s2 << 16) | s1;
}

bool utf8_next_codepoint(const char*& p, const char* end, uint32_t& out_cp) {
    if (!p || !end || p >= end) {
        return false;
    }

    const auto b0 = static_cast<uint8_t>(*p);
    if (b0 < 0x80u) {
        out_cp = b0;
        ++p;
        return true;
    }

    if ((b0 & 0xE0u) == 0xC0u) {
        if (end - p < 2) return false;
        const auto b1 = static_cast<uint8_t>(p[1]);
        if ((b1 & 0xC0u) != 0x80u) return false;
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x1Fu) << 6) |
                            static_cast<uint32_t>(b1 & 0x3Fu);
        if (cp < 0x80u) return false; // overlong
        out_cp = cp;
        p += 2;
        return true;
    }

    if ((b0 & 0xF0u) == 0xE0u) {
        if (end - p < 3) return false;
        const auto b1 = static_cast<uint8_t>(p[1]);
        const auto b2 = static_cast<uint8_t>(p[2]);
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return false;
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                            (static_cast<uint32_t>(b1 & 0x3Fu) << 6) |
                            static_cast<uint32_t>(b2 & 0x3Fu);
        if (cp < 0x800u) return false;                       // overlong
        if (cp >= 0xD800u && cp <= 0xDFFFu) return false;    // UTF-16 surrogate
        out_cp = cp;
        p += 3;
        return true;
    }

    if ((b0 & 0xF8u) == 0xF0u) {
        if (end - p < 4) return false;
        const auto b1 = static_cast<uint8_t>(p[1]);
        const auto b2 = static_cast<uint8_t>(p[2]);
        const auto b3 = static_cast<uint8_t>(p[3]);
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) {
            return false;
        }
        const uint32_t cp = (static_cast<uint32_t>(b0 & 0x07u) << 18) |
                            (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
                            (static_cast<uint32_t>(b2 & 0x3Fu) << 6) |
                            static_cast<uint32_t>(b3 & 0x3Fu);
        if (cp < 0x10000u || cp > 0x10FFFFu) return false; // overlong or out of Unicode range
        out_cp = cp;
        p += 4;
        return true;
    }

    return false;
}

} // namespace as
