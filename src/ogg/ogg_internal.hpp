#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace as::ogg {

// ============================================================================
// 1. Ogg Container Layer (RFC 3533) — src/ogg/ogg_demux.cpp
// ============================================================================

struct OggPage {
    uint8_t  header_type   = 0; // 0x01=continued, 0x02=BOS, 0x04=EOS
    int64_t  granule_pos   = 0;
    uint32_t serial_number = 0;
    uint32_t page_sequence = 0;
    uint32_t checksum      = 0;
    std::vector<uint8_t> segment_table;
    size_t   payload_offset = 0;
    size_t   payload_size   = 0;
};

struct OggDemuxer {
    const uint8_t* data           = nullptr;
    size_t         size           = 0;
    size_t         cursor         = 0;
    uint32_t       target_serial  = 0;
    bool           has_serial     = false;

    // Active page lacing state
    OggPage        current_page{};
    size_t         seg_index      = 0;
    size_t         seg_payload_pos = 0;
    bool           has_page       = false;
    bool           eos_reached    = false;

    void init(std::span<const uint8_t> raw_bytes);
    void reset();
};

// Direct (non-reflected) CRC-32 with polynomial 0x04C11DB7 per RFC 3533
uint32_t ogg_crc32(std::span<const uint8_t> bytes);
bool     ogg_next_packet(OggDemuxer& demux, std::vector<uint8_t>& out_packet, int64_t* out_granule = nullptr);
uint64_t ogg_scan_total_samples(std::span<const uint8_t> raw_bytes, uint32_t serial_number);

// ============================================================================
// 2. Vorbis Bitpacker (LSB-First) — used across setup & decode
// ============================================================================

struct BitReader {
    const uint8_t* data     = nullptr;
    size_t         size     = 0;
    size_t         byte_pos = 0;
    uint64_t       bit_buf  = 0;
    int            bit_cnt  = 0;
    bool           overflow = false;

    explicit BitReader(std::span<const uint8_t> packet)
        : data(packet.data()), size(packet.size()) {}

    void refill() {
        while (bit_cnt <= 56 && byte_pos < size) {
            bit_buf |= static_cast<uint64_t>(data[byte_pos++]) << bit_cnt;
            bit_cnt += 8;
        }
    }

    uint32_t read_bits(int n) {
        if (n <= 0) return 0;
        if (n > 32) { overflow = true; return 0; }
        refill();
        if (bit_cnt < n) {
            overflow = true;
            uint32_t val = static_cast<uint32_t>(bit_buf);
            bit_buf = 0;
            bit_cnt = 0;
            return val;
        }
        const uint64_t mask = (n == 32) ? 0xFFFFFFFFULL : ((1ULL << n) - 1ULL);
        const uint32_t val  = static_cast<uint32_t>(bit_buf & mask);
        bit_buf >>= n;
        bit_cnt -= n;
        return val;
    }

    uint32_t read_bit() { return read_bits(1); }

    [[nodiscard]] size_t bits_left() const {
        return static_cast<size_t>(bit_cnt) + (size - byte_pos) * 8;
    }
};

// Vorbis I Spec helper functions (inline for speed)
inline int ilog(int32_t v) {
    int ret = 0;
    while (v > 0) { ++ret; v >>= 1; }
    return ret;
}

float float32_unpack(uint32_t x); // Defined in src/ogg/vorbis_setup.cpp

// ============================================================================
// 3. Vorbis I Codec Configuration Structures — src/ogg/vorbis_setup.cpp
// ============================================================================

struct VorbisIdent {
    uint32_t version         = 0;
    uint8_t  channels        = 0;
    uint32_t sample_rate     = 0;
    int32_t  bitrate_max     = 0;
    int32_t  bitrate_nominal = 0;
    int32_t  bitrate_min     = 0;
    uint16_t blocksize_0     = 0; // Short window (64..8192, power of 2)
    uint16_t blocksize_1     = 0; // Long window  (>= blocksize_0, <= 8192)
};

struct HuffNode {
    int32_t left  = -1; // >= 0: child node index, < 0: leaf = -(symbol + 1)
    int32_t right = -1;
};

struct VorbisCodebook {
    uint16_t dimensions  = 0;
    uint32_t entries     = 0;
    uint8_t  lookup_type = 0; // 0 = scalar only, 1 = lattice VQ, 2 = explicit VQ

    // Canonical Huffman tree + fast 10-bit prefix lookup table
    static constexpr int kFastBits = 10;
    std::vector<HuffNode> huff_nodes;
    std::array<int32_t, 1 << kFastBits> fast_sym{};  // -1 if needs tree walk
    std::array<uint8_t, 1 << kFastBits> fast_len{};

    // Pre-expanded VQ vectors: size = entries * dimensions (when lookup_type != 0)
    std::vector<float> vq_values;
};

struct VorbisFloor0 {
    uint8_t  order           = 0;
    uint16_t rate            = 0;
    uint16_t bark_map_size   = 0;
    uint8_t  amplitude_bits  = 0;
    uint8_t  amplitude_offset = 0;
    std::vector<uint8_t> book_list;
};

struct VorbisFloor1 {
    uint8_t  partitions = 0;
    std::array<uint8_t, 32>  partition_class_list{};
    std::array<uint8_t, 16>  class_dimensions{};
    std::array<uint8_t, 16>  class_subclasses{};
    std::array<uint8_t, 16>  class_masterbooks{};
    std::array<std::array<int16_t, 8>, 16> subclass_books{};

    uint8_t  multiplier = 1; // 1, 2, 3, or 4
    uint8_t  range_bits = 0;
    uint32_t values     = 2; // Number of X points (max 65)
    std::array<uint16_t, 65> x_list{};
    std::array<uint8_t,  65> sorted_order{}; // Indices sorting x_list ascending
    std::array<uint8_t,  65> low_neighbor{};
    std::array<uint8_t,  65> high_neighbor{};
};

struct VorbisFloor {
    uint16_t     type = 0; // 0 or 1
    VorbisFloor0 f0{};
    VorbisFloor1 f1{};
};

struct VorbisResidue {
    uint16_t type            = 0; // 0, 1, or 2
    uint32_t begin           = 0;
    uint32_t end             = 0;
    uint32_t partition_size  = 0;
    uint8_t  classifications = 0;
    uint8_t  classbook       = 0;
    std::array<uint8_t, 64> cascades{};
    std::array<std::array<int16_t, 8>, 64> books{}; // -1 if unused
};

struct VorbisMapping {
    uint8_t submaps = 1;
    std::vector<uint8_t> coupling_mag;
    std::vector<uint8_t> coupling_ang;
    std::vector<uint8_t> mux; // Length = channels
    std::array<uint8_t, 16> submap_floor{};
    std::array<uint8_t, 16> submap_residue{};
};

struct VorbisMode {
    bool     blockflag     = false; // false = blocksize_0, true = blocksize_1
    uint16_t windowtype    = 0;
    uint16_t transformtype = 0;
    uint8_t  mapping       = 0;
};

// ============================================================================
// 4. IMDCT & Windowing State — src/ogg/vorbis_dsp.cpp
// ============================================================================

struct MdctPlan {
    uint16_t n = 0; // Window size (64..8192)
    std::vector<float> trig_a;  // Precomputed cos/sin tables for split-radix/FFT IMDCT
    std::vector<float> trig_b;
    std::vector<float> trig_c;
    std::vector<uint32_t> bitrev;
    std::vector<float> window;  // Vorbis slope: sin(pi/2 * sin^2((i + 0.5)/n * pi/2))
};

void mdct_init(MdctPlan& plan, uint16_t n);
void mdct_inverse(const MdctPlan& plan, const float* in_freq, float* out_time);

// ============================================================================
// 5. Complete Vorbis I Decoder Instance — src/ogg/vorbis_decode.cpp
// ============================================================================

struct VorbisDecoder {
    OggDemuxer  demux{};
    VorbisIdent ident{};

    std::vector<VorbisCodebook> codebooks;
    std::vector<VorbisFloor>    floors;
    std::vector<VorbisResidue>  residues;
    std::vector<VorbisMapping>  mappings;
    std::vector<VorbisMode>     modes;

    MdctPlan mdct_short{};
    MdctPlan mdct_long{};

    // Overlap-add state between consecutive audio packets
    bool     has_prev_window = false;
    uint16_t prev_blocksize  = 0;
    std::vector<std::vector<float>> prev_right_half; // [channel][blocksize/2]

    // Reusable per-packet scratch buffers (zero heap churn during playback)
    std::vector<uint8_t>            packet_buf;
    std::vector<std::vector<float>> channel_buf;     // [channel][blocksize_1]
    std::vector<std::vector<float>> floor_buf;       // [channel][blocksize_1 / 2]
    std::vector<bool>               no_residue;      // [channel]
    std::vector<float>              mdct_scratch;    // [blocksize_1]

    uint64_t total_frames      = 0;
    size_t   first_audio_cursor = 0; // Byte offset in Ogg stream after Setup header (for fast rewind)
    bool     initialized       = false;
    bool     eof               = false;
};

// Setup parsers (src/ogg/vorbis_setup.cpp)
bool vorbis_parse_ident(std::span<const uint8_t> packet, VorbisIdent& out);
bool vorbis_parse_comment(std::span<const uint8_t> packet);
bool vorbis_parse_setup(std::span<const uint8_t> packet, VorbisDecoder& dec);
int32_t codebook_decode_scalar(const VorbisCodebook& cb, BitReader& br);
const float* codebook_decode_vq(const VorbisCodebook& cb, BitReader& br);

// Packet synthesis & streaming (src/ogg/vorbis_decode.cpp)
bool vorbis_decoder_init(VorbisDecoder& dec, std::span<const uint8_t> raw_ogg);
bool vorbis_decoder_rewind(VorbisDecoder& dec);
// Decodes the next audio packet into interleaved float PCM frames; returns false on EOF/error
bool vorbis_decode_next_packet(VorbisDecoder& dec, std::vector<float>& out_interleaved_pcm);

} // namespace as::ogg