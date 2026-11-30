#include "internal.hpp"

#include <cstring>
#include <new>

namespace as {

namespace {

std::string_view strip_utf8_bom(std::string_view text) noexcept {
    if (text.size() >= 3u &&
        static_cast<uint8_t>(text[0]) == 0xEFu &&
        static_cast<uint8_t>(text[1]) == 0xBBu &&
        static_cast<uint8_t>(text[2]) == 0xBFu) {
        text.remove_prefix(3u);
    }
    return text;
}

std::string_view trim_left_ws(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1u);
    }
    return s;
}

} // namespace

bool lines_parse(std::string_view utf8_text, as_lines& out_lines) {
    clear_error();
    out_lines = as_lines{nullptr, 0u};

    utf8_text = strip_utf8_bom(utf8_text);

    std::vector<std::string_view> parsed;
    size_t pos = 0;
    while (pos < utf8_text.size()) {
        size_t eol = utf8_text.find('\n', pos);
        if (eol == std::string_view::npos) {
            eol = utf8_text.size();
        }

        std::string_view line = utf8_text.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1u);
        }

        pos = (eol < utf8_text.size()) ? (eol + 1u) : utf8_text.size();

        if (!line.empty()) {
            parsed.push_back(line);
        }
    }

    if (parsed.empty()) {
        return true;
    }

    auto** items = new (std::nothrow) char*[parsed.size()];
    if (!items) {
        set_error("Out of memory allocating lines array");
        return false;
    }
    std::memset(items, 0, parsed.size() * sizeof(char*));

    for (size_t i = 0; i < parsed.size(); ++i) {
        const std::string_view sv = parsed[i];
        auto* str = new (std::nothrow) char[sv.size() + 1u];
        if (!str) {
            for (size_t j = 0; j < i; ++j) {
                delete[] items[j];
            }
            delete[] items;
            set_error("Out of memory allocating line string");
            return false;
        }
        std::memcpy(str, sv.data(), sv.size());
        str[sv.size()] = '\0';
        items[i] = str;
    }

    out_lines.items = items;
    out_lines.count = parsed.size();
    return true;
}

bool lines_load_archive(const as_archive* arc, std::string_view entry_path, as_lines& out_lines) {
    clear_error();
    out_lines = as_lines{nullptr, 0u};

    std::vector<uint8_t> raw;
    if (!archive_read_vec(arc, entry_path, raw)) {
        return false;
    }

    const std::string_view text(reinterpret_cast<const char*>(raw.data()), raw.size());
    return lines_parse(text, out_lines);
}

void lines_destroy(as_lines& lines) {
    if (lines.items) {
        for (size_t i = 0; i < lines.count; ++i) {
            delete[] lines.items[i];
        }
        delete[] lines.items;
    }
    lines.items = nullptr;
    lines.count = 0u;
}

as_lang* lang_create() {
    clear_error();
    auto* lang = new (std::nothrow) as_lang();
    if (!lang) {
        set_error("Out of memory allocating as_lang");
    }
    return lang;
}

bool lang_parse(as_lang* lang, std::string_view utf8_text) {
    clear_error();
    if (!lang) {
        set_error("Lang handle is null");
        return false;
    }

    utf8_text = strip_utf8_bom(utf8_text);

    size_t pos = 0;
    while (pos < utf8_text.size()) {
        size_t eol = utf8_text.find('\n', pos);
        if (eol == std::string_view::npos) {
            eol = utf8_text.size();
        }

        std::string_view line = utf8_text.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1u);
        }

        pos = (eol < utf8_text.size()) ? (eol + 1u) : utf8_text.size();

        const std::string_view trimmed = trim_left_ws(line);
        if (trimmed.empty() || trimmed.front() == '#') {
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string_view::npos || eq == 0u) {
            continue;
        }

        const std::string_view key = line.substr(0u, eq);
        const std::string_view val = line.substr(eq + 1u);
        lang->entries[std::string(key)] = std::string(val);
    }

    return true;
}

bool lang_load_archive(as_lang* lang, const as_archive* arc, std::string_view entry_path) {
    clear_error();
    if (!lang) {
        set_error("Lang handle is null");
        return false;
    }

    std::vector<uint8_t> raw;
    if (!archive_read_vec(arc, entry_path, raw)) {
        return false;
    }

    const std::string_view text(reinterpret_cast<const char*>(raw.data()), raw.size());
    return lang_parse(lang, text);
}

const char* lang_get(const as_lang* lang, std::string_view key) {
    if (!lang) return nullptr;
    auto it = lang->entries.find(std::string(key));
    if (it == lang->entries.end()) {
        return nullptr;
    }
    return it->second.c_str();
}

size_t lang_count(const as_lang* lang) {
    return lang ? lang->entries.size() : 0u;
}

void lang_destroy(as_lang* lang) {
    delete lang;
}

} // namespace as
