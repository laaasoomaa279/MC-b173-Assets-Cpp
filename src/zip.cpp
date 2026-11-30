#include "internal.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <unordered_set>

namespace as {

namespace {

constexpr uint32_t kSigLocalFileHeader = 0x04034B50u;
constexpr uint32_t kSigCentralDir      = 0x02014B50u;
constexpr uint32_t kSigEndOfCentralDir = 0x06054B50u;
constexpr size_t   kEocdMinSize        = 22u;
constexpr size_t   kMaxZipComment      = 65535u;

uint16_t read_u16_le_at(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32_le_at(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool parse_zip_layer(std::vector<uint8_t>&& raw_data, as_archive::Layer& out_layer) {
    out_layer = as_archive::Layer{};

    if (raw_data.size() < kEocdMinSize) {
        set_error("ZIP archive is too small to contain an EOCD record");
        return false;
    }

    // Scan backwards for End of Central Directory signature
    const size_t max_back = std::min<size_t>(raw_data.size() - kEocdMinSize, kMaxZipComment);
    const size_t min_pos  = raw_data.size() - kEocdMinSize - max_back;
    size_t eocd_pos       = raw_data.size();

    for (size_t pos = raw_data.size() - kEocdMinSize;; --pos) {
        if (read_u32_le_at(raw_data.data() + pos) == kSigEndOfCentralDir) {
            const uint16_t comment_len = read_u16_le_at(raw_data.data() + pos + 20u);
            if (pos + kEocdMinSize + comment_len == raw_data.size()) {
                eocd_pos = pos;
                break;
            }
        }
        if (pos == min_pos) {
            break;
        }
    }

    if (eocd_pos == raw_data.size()) {
        set_error("ZIP End of Central Directory (EOCD) record not found");
        return false;
    }

    ByteReader eocd_br(std::span<const uint8_t>(raw_data.data() + eocd_pos, kEocdMinSize));
    uint32_t sig = 0;
    uint16_t disk_num = 0, cd_disk = 0, disk_entries = 0, total_entries = 0;
    uint32_t cd_size = 0, cd_offset = 0;
    uint16_t comment_len = 0;

    if (!eocd_br.read_u32_le(sig) ||
        !eocd_br.read_u16_le(disk_num) ||
        !eocd_br.read_u16_le(cd_disk) ||
        !eocd_br.read_u16_le(disk_entries) ||
        !eocd_br.read_u16_le(total_entries) ||
        !eocd_br.read_u32_le(cd_size) ||
        !eocd_br.read_u32_le(cd_offset) ||
        !eocd_br.read_u16_le(comment_len)) {
        set_error("ZIP truncated EOCD record");
        return false;
    }

    if (disk_num != 0 || cd_disk != 0) {
        set_error("ZIP multi-disk archives are not supported");
        return false;
    }

    if (static_cast<uint64_t>(cd_offset) + static_cast<uint64_t>(cd_size) > raw_data.size()) {
        set_error("ZIP Central Directory extends past end of file");
        return false;
    }

    ByteReader cd_br(std::span<const uint8_t>(raw_data.data() + cd_offset, cd_size));
    out_layer.entries.reserve(total_entries);
    out_layer.index_by_name.reserve(total_entries);

    for (uint16_t i = 0; i < total_entries; ++i) {
        uint32_t cd_sig = 0;
        uint16_t ver_made = 0, ver_need = 0, flags = 0, method = 0;
        uint16_t mod_time = 0, mod_date = 0;
        uint32_t crc = 0, comp_size = 0, uncomp_size = 0;
        uint16_t name_len = 0, extra_len = 0, cmt_len = 0;
        uint16_t disk_start = 0, int_attr = 0;
        uint32_t ext_attr = 0, local_off = 0;

        if (!cd_br.read_u32_le(cd_sig) || cd_sig != kSigCentralDir ||
            !cd_br.read_u16_le(ver_made) ||
            !cd_br.read_u16_le(ver_need) ||
            !cd_br.read_u16_le(flags) ||
            !cd_br.read_u16_le(method) ||
            !cd_br.read_u16_le(mod_time) ||
            !cd_br.read_u16_le(mod_date) ||
            !cd_br.read_u32_le(crc) ||
            !cd_br.read_u32_le(comp_size) ||
            !cd_br.read_u32_le(uncomp_size) ||
            !cd_br.read_u16_le(name_len) ||
            !cd_br.read_u16_le(extra_len) ||
            !cd_br.read_u16_le(cmt_len) ||
            !cd_br.read_u16_le(disk_start) ||
            !cd_br.read_u16_le(int_attr) ||
            !cd_br.read_u32_le(ext_attr) ||
            !cd_br.read_u32_le(local_off)) {
            set_error("ZIP corrupt Central Directory entry");
            return false;
        }

        auto name_span = cd_br.read_span(name_len);
        if (name_span.size() != name_len) {
            set_error("ZIP truncated entry filename in Central Directory");
            return false;
        }
        if (!cd_br.skip(static_cast<size_t>(extra_len) + static_cast<size_t>(cmt_len))) {
            set_error("ZIP truncated extra/comment field in Central Directory");
            return false;
        }

        std::string_view raw_name(reinterpret_cast<const char*>(name_span.data()), name_span.size());
        std::string norm_name = normalize_entry_path(raw_name);
        if (norm_name.empty() || norm_name.back() == '/') {
            continue; // Skip directory entries
        }

        as_archive::Entry entry;
        entry.name               = std::move(norm_name);
        entry.compression_method = method;
        entry.crc32              = crc;
        entry.compressed_size    = comp_size;
        entry.uncompressed_size  = uncomp_size;
        entry.local_header_off   = local_off;

        const size_t idx = out_layer.entries.size();
        out_layer.index_by_name[entry.name] = idx;
        out_layer.entries.push_back(std::move(entry));
    }

    out_layer.raw_bytes = std::move(raw_data);
    return true;
}

void rebuild_merged_names(as_archive& arc) {
    arc.merged_names.clear();
    std::unordered_set<std::string> seen;

    if (arc.has_overlay) {
        arc.merged_names.reserve(arc.base.entries.size() + arc.overlay.entries.size());
        seen.reserve(arc.base.entries.size() + arc.overlay.entries.size());
        for (const auto& e : arc.overlay.entries) {
            if (seen.insert(e.name).second) {
                arc.merged_names.push_back(e.name);
            }
        }
    } else {
        arc.merged_names.reserve(arc.base.entries.size());
        seen.reserve(arc.base.entries.size());
    }

    for (const auto& e : arc.base.entries) {
        if (seen.insert(e.name).second) {
            arc.merged_names.push_back(e.name);
        }
    }
}

bool extract_entry_from_layer(
    const as_archive::Layer& layer,
    const as_archive::Entry& entry,
    std::vector<uint8_t>&    out
) {
    out.clear();

    if (entry.local_header_off > layer.raw_bytes.size() ||
        layer.raw_bytes.size() - entry.local_header_off < 30u) {
        set_error("ZIP Local File Header offset out of bounds");
        return false;
    }

    ByteReader lfh_br(std::span<const uint8_t>(
        layer.raw_bytes.data() + entry.local_header_off,
        layer.raw_bytes.size() - entry.local_header_off
    ));

    uint32_t lfh_sig = 0;
    uint16_t ver_need = 0, flags = 0, method = 0, mod_time = 0, mod_date = 0;
    uint32_t crc = 0, comp_size = 0, uncomp_size = 0;
    uint16_t name_len = 0, extra_len = 0;

    if (!lfh_br.read_u32_le(lfh_sig) || lfh_sig != kSigLocalFileHeader ||
        !lfh_br.read_u16_le(ver_need) ||
        !lfh_br.read_u16_le(flags) ||
        !lfh_br.read_u16_le(method) ||
        !lfh_br.read_u16_le(mod_time) ||
        !lfh_br.read_u16_le(mod_date) ||
        !lfh_br.read_u32_le(crc) ||
        !lfh_br.read_u32_le(comp_size) ||
        !lfh_br.read_u32_le(uncomp_size) ||
        !lfh_br.read_u16_le(name_len) ||
        !lfh_br.read_u16_le(extra_len)) {
        set_error("ZIP corrupt Local File Header");
        return false;
    }

    if (!lfh_br.skip(static_cast<size_t>(name_len) + static_cast<size_t>(extra_len))) {
        set_error("ZIP truncated Local File Header name/extra field");
        return false;
    }

    auto payload = lfh_br.read_span(entry.compressed_size);
    if (payload.size() != entry.compressed_size) {
        set_error("ZIP truncated compressed entry payload");
        return false;
    }

    if (entry.compression_method == 0u) {
        out.assign(payload.begin(), payload.end());
    } else if (entry.compression_method == 8u) {
        if (!inflate_raw(payload, out)) {
            out.clear();
            return false;
        }
    } else {
        set_error("ZIP unsupported compression method (only Stored=0 and Deflate=8 are supported)");
        return false;
    }

    if (out.size() != entry.uncompressed_size) {
        out.clear();
        set_error("ZIP uncompressed size mismatch");
        return false;
    }

    if (crc32_ieee(out) != entry.crc32) {
        out.clear();
        set_error("ZIP CRC-32 checksum mismatch");
        return false;
    }

    return true;
}

} // namespace

as_archive* archive_open_file(std::string_view file_path) {
    clear_error();
    std::vector<uint8_t> raw;
    if (!read_entire_file(file_path, raw)) {
        return nullptr;
    }

    auto arc = std::make_unique<as_archive>();
    if (!parse_zip_layer(std::move(raw), arc->base)) {
        return nullptr;
    }
    rebuild_merged_names(*arc);
    return arc.release();
}

as_archive* archive_open_memory(std::span<const uint8_t> data) {
    clear_error();
    std::vector<uint8_t> raw(data.begin(), data.end());

    auto arc = std::make_unique<as_archive>();
    if (!parse_zip_layer(std::move(raw), arc->base)) {
        return nullptr;
    }
    rebuild_merged_names(*arc);
    return arc.release();
}

void archive_close(as_archive* arc) {
    delete arc;
}

bool archive_set_overlay_file(as_archive* arc, std::string_view pack_path) {
    clear_error();
    if (!arc) {
        set_error("Archive handle is null");
        return false;
    }

    std::vector<uint8_t> raw;
    if (!read_entire_file(pack_path, raw)) {
        return false;
    }

    as_archive::Layer new_overlay;
    if (!parse_zip_layer(std::move(raw), new_overlay)) {
        return false;
    }

    arc->overlay     = std::move(new_overlay);
    arc->has_overlay = true;
    rebuild_merged_names(*arc);
    return true;
}

bool archive_set_overlay_memory(as_archive* arc, std::span<const uint8_t> data) {
    clear_error();
    if (!arc) {
        set_error("Archive handle is null");
        return false;
    }

    std::vector<uint8_t> raw(data.begin(), data.end());
    as_archive::Layer new_overlay;
    if (!parse_zip_layer(std::move(raw), new_overlay)) {
        return false;
    }

    arc->overlay     = std::move(new_overlay);
    arc->has_overlay = true;
    rebuild_merged_names(*arc);
    return true;
}

bool archive_has(const as_archive* arc, std::string_view entry_path) {
    if (!arc) return false;
    const std::string key = normalize_entry_path(entry_path);
    if (arc->has_overlay && arc->overlay.index_by_name.find(key) != arc->overlay.index_by_name.end()) {
        return true;
    }
    return arc->base.index_by_name.find(key) != arc->base.index_by_name.end();
}

size_t archive_count(const as_archive* arc) {
    return arc ? arc->merged_names.size() : 0u;
}

const char* archive_name(const as_archive* arc, size_t index) {
    if (!arc || index >= arc->merged_names.size()) {
        return nullptr;
    }
    return arc->merged_names[index].c_str();
}

bool archive_read_vec(const as_archive* arc, std::string_view entry_path, std::vector<uint8_t>& out) {
    clear_error();
    out.clear();

    if (!arc) {
        set_error("Archive handle is null");
        return false;
    }

    const std::string key = normalize_entry_path(entry_path);

    if (arc->has_overlay) {
        auto it = arc->overlay.index_by_name.find(key);
        if (it != arc->overlay.index_by_name.end()) {
            return extract_entry_from_layer(arc->overlay, arc->overlay.entries[it->second], out);
        }
    }

    auto it = arc->base.index_by_name.find(key);
    if (it != arc->base.index_by_name.end()) {
        return extract_entry_from_layer(arc->base, arc->base.entries[it->second], out);
    }

    set_error("Archive entry not found: " + key);
    return false;
}

} // namespace as
