#include "internal.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <memory>

namespace as {

namespace {

namespace fs = std::filesystem;

struct JsonCursor {
    std::string_view src;
    size_t           pos = 0;

    void skip_ws() noexcept {
        while (pos < src.size()) {
            const char c = src[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos;
            } else {
                break;
            }
        }
    }

    bool consume(char expected) noexcept {
        skip_ws();
        if (pos < src.size() && src[pos] == expected) {
            ++pos;
            return true;
        }
        return false;
    }

    bool parse_hex4(uint32_t& out) noexcept {
        if (pos + 4u > src.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = src[pos++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out = v;
        return true;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parse_string(std::string& out) {
        out.clear();
        skip_ws();
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;

        while (pos < src.size()) {
            const char c = src[pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos >= src.size()) return false;
                const char esc = src[pos++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) return false;
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool skip_value(int depth = 0) {
        if (depth > 32) return false;
        skip_ws();
        if (pos >= src.size()) return false;

        const char c = src[pos];
        if (c == '"') {
            std::string dummy;
            return parse_string(dummy);
        }
        if (c == '{') {
            ++pos;
            if (consume('}')) return true;
            for (;;) {
                std::string key;
                if (!parse_string(key) || !consume(':') || !skip_value(depth + 1)) return false;
                if (consume('}')) return true;
                if (!consume(',')) return false;
            }
        }
        if (c == '[') {
            ++pos;
            if (consume(']')) return true;
            for (;;) {
                if (!skip_value(depth + 1)) return false;
                if (consume(']')) return true;
                if (!consume(',')) return false;
            }
        }
        // Number, true, false, or null
        const size_t start = pos;
        while (pos < src.size()) {
            const char ch = src[pos];
            if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '+' || ch == '.') {
                ++pos;
            } else {
                break;
            }
        }
        return pos > start;
    }
};

bool parse_object_entry_hash(JsonCursor& cur, std::string& out_hash) {
    out_hash.clear();
    if (!cur.consume('{')) return false;
    if (cur.consume('}')) return true;

    for (;;) {
        std::string field;
        if (!cur.parse_string(field) || !cur.consume(':')) return false;

        if (field == "hash") {
            if (!cur.parse_string(out_hash)) return false;
        } else {
            if (!cur.skip_value()) return false;
        }

        if (cur.consume('}')) return true;
        if (!cur.consume(',')) return false;
    }
}

bool parse_mojang_objects_map(
    std::string_view json_text,
    const fs::path&  objects_root,
    as_sound_bank&   bank
) {
    JsonCursor cur{json_text, 0u};
    if (!cur.consume('{')) {
        set_error("Sound bank index JSON must start with '{'");
        return false;
    }

    bool found_objects = false;
    if (!cur.consume('}')) {
        for (;;) {
            std::string top_key;
            if (!cur.parse_string(top_key) || !cur.consume(':')) {
                set_error("Sound bank index JSON syntax error");
                return false;
            }

            if (top_key == "objects") {
                found_objects = true;
                if (!cur.consume('{')) {
                    set_error("Sound bank index JSON 'objects' must be an object");
                    return false;
                }
                if (!cur.consume('}')) {
                    for (;;) {
                        std::string logical_raw;
                        if (!cur.parse_string(logical_raw) || !cur.consume(':')) {
                            set_error("Sound bank index JSON malformed entry under 'objects'");
                            return false;
                        }

                        std::string hash;
                        if (!parse_object_entry_hash(cur, hash)) {
                            set_error("Sound bank index JSON malformed object metadata");
                            return false;
                        }

                        if (hash.size() >= 2u) {
                            const std::string logical = normalize_entry_path(logical_raw);
                            if (!logical.empty()) {
                                const fs::path disk = objects_root / hash.substr(0u, 2u) / hash;
                                const auto [it, inserted] = bank.logical_to_disk.emplace(logical, disk.string());
                                if (inserted) {
                                    bank.logical_names.push_back(logical);
                                } else {
                                    it->second = disk.string();
                                }
                            }
                        }

                        if (cur.consume('}')) break;
                        if (!cur.consume(',')) {
                            set_error("Sound bank index JSON expected ',' or '}' in 'objects'");
                            return false;
                        }
                    }
                }
            } else {
                if (!cur.skip_value()) {
                    set_error("Sound bank index JSON failed skipping top-level value");
                    return false;
                }
            }

            if (cur.consume('}')) break;
            if (!cur.consume(',')) {
                set_error("Sound bank index JSON expected ',' or '}' at root");
                return false;
            }
        }
    }

    if (!found_objects) {
        set_error("Sound bank index JSON missing required 'objects' map");
        return false;
    }

    std::sort(bank.logical_names.begin(), bank.logical_names.end());
    return true;
}

} // namespace

as_sound_bank* sound_bank_open(std::string_view root_dir) {
    clear_error();
    if (root_dir.empty()) {
        set_error("Sound bank root directory is empty");
        return nullptr;
    }

    std::error_code ec;
    const fs::path root_path{std::string(root_dir)};
    if (!fs::exists(root_path, ec) || !fs::is_directory(root_path, ec)) {
        set_error("Sound bank root directory does not exist: " + std::string(root_dir));
        return nullptr;
    }

    auto bank = std::make_unique<as_sound_bank>();
    fs::recursive_directory_iterator it(root_path, fs::directory_options::skip_permission_denied, ec);
    fs::recursive_directory_iterator end;

    for (; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const fs::path rel = fs::relative(it->path(), root_path, ec);
        if (ec) {
            ec.clear();
            continue;
        }
        const std::string logical = normalize_entry_path(rel.generic_string());
        if (logical.empty()) continue;

        const auto [map_it, inserted] = bank->logical_to_disk.emplace(logical, it->path().string());
        if (inserted) {
            bank->logical_names.push_back(logical);
        } else {
            map_it->second = it->path().string();
        }
    }

    std::sort(bank->logical_names.begin(), bank->logical_names.end());
    return bank.release();
}

as_sound_bank* sound_bank_open_index(std::string_view index_json_path, std::string_view objects_dir) {
    clear_error();
    if (index_json_path.empty() || objects_dir.empty()) {
        set_error("Sound bank index JSON path or objects directory is empty");
        return nullptr;
    }

    std::vector<uint8_t> raw_json;
    if (!read_entire_file(index_json_path, raw_json)) {
        return nullptr;
    }

    std::string_view text(reinterpret_cast<const char*>(raw_json.data()), raw_json.size());
    if (text.size() >= 3u &&
        static_cast<uint8_t>(text[0]) == 0xEFu &&
        static_cast<uint8_t>(text[1]) == 0xBBu &&
        static_cast<uint8_t>(text[2]) == 0xBFu) {
        text.remove_prefix(3u);
    }

    auto bank = std::make_unique<as_sound_bank>();
    const fs::path objects_root{std::string(objects_dir)};
    if (!parse_mojang_objects_map(text, objects_root, *bank)) {
        return nullptr;
    }
    return bank.release();
}

void sound_bank_close(as_sound_bank* bank) {
    delete bank;
}

bool sound_bank_has(const as_sound_bank* bank, std::string_view logical_path) {
    if (!bank) return false;
    const std::string key = normalize_entry_path(logical_path);
    return bank->logical_to_disk.find(key) != bank->logical_to_disk.end();
}

size_t sound_bank_count(const as_sound_bank* bank) {
    return bank ? bank->logical_names.size() : 0u;
}

const char* sound_bank_name(const as_sound_bank* bank, size_t index) {
    if (!bank || index >= bank->logical_names.size()) {
        return nullptr;
    }
    return bank->logical_names[index].c_str();
}

size_t sound_bank_resolve_path(
    const as_sound_bank* bank,
    std::string_view     logical_path,
    char*                out_buf,
    size_t               out_cap
) {
    if (!bank) return 0u;
    const std::string key = normalize_entry_path(logical_path);
    auto it = bank->logical_to_disk.find(key);
    if (it == bank->logical_to_disk.end()) {
        return 0u;
    }

    const std::string& disk = it->second;
    if (out_buf && out_cap > 0u) {
        const size_t copy_len = std::min<size_t>(disk.size(), out_cap - 1u);
        if (copy_len > 0u) {
            std::memcpy(out_buf, disk.data(), copy_len);
        }
        out_buf[copy_len] = '\0';
    }
    return disk.size();
}

bool sound_bank_read_raw_vec(
    const as_sound_bank*  bank,
    std::string_view      logical_path,
    std::vector<uint8_t>& out
) {
    clear_error();
    out.clear();

    if (!bank) {
        set_error("Sound bank handle is null");
        return false;
    }

    const std::string key = normalize_entry_path(logical_path);
    auto it = bank->logical_to_disk.find(key);
    if (it == bank->logical_to_disk.end()) {
        set_error("Sound bank entry not found: " + key);
        return false;
    }

    return read_entire_file(it->second, out);
}

bool mus_decrypt(std::span<const uint8_t> mus_data, std::string_view filename, uint8_t* out_ogg_data) {
    clear_error();
    if (mus_data.empty()) {
        return true;
    }
    if (!out_ogg_data) {
        set_error("Output buffer for mus_decrypt is null");
        return false;
    }
    if (filename.empty()) {
        set_error("Filename for mus_decrypt is empty");
        return false;
    }

    // Paul Lamb's MusInputStream hashes the basename (after the last '/' or '\')
    size_t slash = filename.find_last_of("/\\");
    std::string_view base = (slash == std::string_view::npos) ? filename : filename.substr(slash + 1u);
    if (base.empty()) {
        set_error("Filename basename for mus_decrypt is empty");
        return false;
    }

    // Java String.hashCode() using unsigned 32-bit wrapping arithmetic
    uint32_t hash = 0u;
    for (char ch : base) {
        hash = hash * 31u + static_cast<uint32_t>(static_cast<unsigned char>(ch));
    }

    for (size_t i = 0; i < mus_data.size(); ++i) {
        const auto key_byte  = static_cast<uint8_t>(static_cast<int32_t>(hash) >> 8);
        const auto decrypted = static_cast<uint8_t>(mus_data[i] ^ key_byte);
        out_ogg_data[i]      = decrypted;

        const int32_t signed_byte = static_cast<int32_t>(static_cast<int8_t>(decrypted));
        hash = hash * 498729871u + static_cast<uint32_t>(85731 * signed_byte);
    }

    return true;
}

} // namespace as
