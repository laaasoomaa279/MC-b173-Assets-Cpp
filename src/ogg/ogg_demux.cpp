#include "ogg_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace as::ogg {

namespace {

constexpr std::array<uint32_t, 256> make_ogg_crc_table() noexcept {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256u; ++i) {
        uint32_t r = i << 24;
        for (int j = 0; j < 8; ++j) {
            r = (r & 0x80000000u) ? ((r << 1) ^ 0x04C11DB7u) : (r << 1);
        }
        table[i] = r;
    }
    return table;
}

constexpr auto kOggCrcTable = make_ogg_crc_table();

uint32_t read_u32_le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

int64_t read_i64_le(const uint8_t* p) noexcept {
    const uint64_t lo = read_u32_le(p);
    const uint64_t hi = read_u32_le(p + 4);
    return static_cast<int64_t>(lo | (hi << 32));
}

bool verify_page_crc(const uint8_t* page_ptr, size_t page_total_len, uint32_t expected_crc) noexcept {
    uint32_t crc = 0u;
    for (size_t i = 0; i < page_total_len; ++i) {
        // Bytes 22..25 hold the CRC field itself and are zeroed during computation
        const uint8_t b = (i >= 22u && i < 26u) ? 0u : page_ptr[i];
        crc = (crc << 8) ^ kOggCrcTable[((crc >> 24) ^ b) & 0xFFu];
    }
    return crc == expected_crc;
}

bool parse_page_at(
    const uint8_t* data,
    size_t         size,
    size_t         pos,
    OggPage&       out_page,
    size_t&        out_page_end
) {
    if (pos + 27u > size) return false;
    const uint8_t* p = data + pos;

    if (p[0] != 'O' || p[1] != 'g' || p[2] != 'g' || p[3] != 'S') return false;
    if (p[4] != 0u) return false; // Ogg stream_structure_version must be 0

    const uint8_t  header_type   = p[5];
    const int64_t  granule_pos   = read_i64_le(p + 6);
    const uint32_t serial_number = read_u32_le(p + 14);
    const uint32_t page_sequence = read_u32_le(p + 18);
    const uint32_t checksum      = read_u32_le(p + 22);
    const uint8_t  num_segments  = p[26];

    const size_t header_len = 27u + static_cast<size_t>(num_segments);
    if (pos + header_len > size) return false;

    size_t payload_size = 0u;
    for (size_t i = 0; i < num_segments; ++i) {
        payload_size += p[27u + i];
    }

    const size_t total_len = header_len + payload_size;
    if (pos + total_len > size) return false;

    if (!verify_page_crc(p, total_len, checksum)) {
        return false;
    }

    out_page.header_type    = header_type;
    out_page.granule_pos    = granule_pos;
    out_page.serial_number  = serial_number;
    out_page.page_sequence  = page_sequence;
    out_page.checksum       = checksum;
    out_page.segment_table.assign(p + 27u, p + 27u + num_segments);
    out_page.payload_offset = pos + header_len;
    out_page.payload_size   = payload_size;
    out_page_end            = pos + total_len;
    return true;
}

bool load_next_page(OggDemuxer& demux) {
    demux.has_page = false;
    if (demux.eos_reached || !demux.data) return false;

    while (demux.cursor + 27u <= demux.size) {
        // Scan forward for "OggS" capture pattern
        if (demux.data[demux.cursor] != 'O' ||
            demux.data[demux.cursor + 1u] != 'g' ||
            demux.data[demux.cursor + 2u] != 'g' ||
            demux.data[demux.cursor + 3u] != 'S') {
            ++demux.cursor;
            continue;
        }

        OggPage page;
        size_t  page_end = 0u;
        if (!parse_page_at(demux.data, demux.size, demux.cursor, page, page_end)) {
            ++demux.cursor;
            continue;
        }

        demux.cursor = page_end;

        if (!demux.has_serial) {
            demux.target_serial = page.serial_number;
            demux.has_serial    = true;
        } else if (page.serial_number != demux.target_serial) {
            // Skip pages belonging to other multiplexed logical bitstreams
            continue;
        }

        if ((page.header_type & 0x04u) != 0u) {
            demux.eos_reached = true;
        }

        demux.current_page    = std::move(page);
        demux.seg_index       = 0u;
        demux.seg_payload_pos = demux.current_page.payload_offset;
        demux.has_page        = true;
        return true;
    }

    demux.eos_reached = true;
    return false;
}

} // namespace

void OggDemuxer::init(std::span<const uint8_t> raw_bytes) {
    data          = raw_bytes.data();
    size          = raw_bytes.size();
    target_serial = 0u;
    has_serial    = false;
    reset();
}

void OggDemuxer::reset() {
    cursor          = 0u;
    current_page    = OggPage{};
    seg_index       = 0u;
    seg_payload_pos = 0u;
    has_page        = false;
    eos_reached     = false;
}

uint32_t ogg_crc32(std::span<const uint8_t> bytes) {
    uint32_t crc = 0u;
    for (uint8_t b : bytes) {
        crc = (crc << 8) ^ kOggCrcTable[((crc >> 24) ^ b) & 0xFFu];
    }
    return crc;
}

bool ogg_next_packet(OggDemuxer& demux, std::vector<uint8_t>& out_packet, int64_t* out_granule) {
    out_packet.clear();
    if (out_granule) *out_granule = -1;

    bool in_packet = false;

    for (;;) {
        if (!demux.has_page || demux.seg_index >= demux.current_page.segment_table.size()) {
            if (!load_next_page(demux)) {
                if (in_packet && !out_packet.empty()) {
                    return true;
                }
                out_packet.clear();
                return false;
            }

            // If we are NOT continuing a packet, skip any stray continued segments on a fresh page
            if (!in_packet && (demux.current_page.header_type & 0x01u) != 0u) {
                while (demux.seg_index < demux.current_page.segment_table.size()) {
                    const uint8_t lacing = demux.current_page.segment_table[demux.seg_index++];
                    demux.seg_payload_pos += lacing;
                    if (lacing < 255u) break;
                }
                continue;
            }
        }

        while (demux.seg_index < demux.current_page.segment_table.size()) {
            const uint8_t lacing = demux.current_page.segment_table[demux.seg_index++];
            in_packet = true;

            if (lacing > 0u) {
                const uint8_t* seg_ptr = demux.data + demux.seg_payload_pos;
                out_packet.insert(out_packet.end(), seg_ptr, seg_ptr + lacing);
                demux.seg_payload_pos += lacing;
            }

            // A segment length < 255 terminates the current logical packet
            if (lacing < 255u) {
                if (out_granule) {
                    *out_granule = demux.current_page.granule_pos;
                }
                return true;
            }
        }
    }
}

uint64_t ogg_scan_total_samples(std::span<const uint8_t> raw_bytes, uint32_t serial_number) {
    if (raw_bytes.size() < 27u) return 0u;

    for (size_t pos = raw_bytes.size() - 27u;; --pos) {
        if (raw_bytes[pos] == 'O' &&
            raw_bytes[pos + 1u] == 'g' &&
            raw_bytes[pos + 2u] == 'g' &&
            raw_bytes[pos + 3u] == 'S') {
            OggPage page;
            size_t  page_end = 0u;
            if (parse_page_at(raw_bytes.data(), raw_bytes.size(), pos, page, page_end)) {
                if (page.serial_number == serial_number && page.granule_pos >= 0) {
                    return static_cast<uint64_t>(page.granule_pos);
                }
            }
        }
        if (pos == 0u) break;
    }

    return 0u;
}

} // namespace as::ogg
