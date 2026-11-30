#pragma once

#include "../internal.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

/*
This special vertical file isolates the entire Ogg container decoder and the Vorbis I audio decoder inside src/ogg/
It contains Ogg page/packet framing, the LSB-first Vorbis BitReader, header structures (Ident, Codebook, Floor 0/1, Residue, Mapping, Mode), the IMDCT transform plan, and the flattened VorbisDecoder state
Only files inside src/ogg/ and src/ogg.cpp include this header, keeping Vorbis math completely hidden from the rest of the module
We hope that what we have done is correct... and free of any hidden errors that might otherwise surface... We also hope that the code is clear and understandable to you...
*/

namespace as::ogg {

struct OggPage {
    uint8_t              header_type    = 0;
    int64_t              granule_pos    = 0;
    uint32_t             serial_number  = 0;
    uint32_t             page_sequence  = 0;
    uint32_t             checksum       = 0;
    std::vector<uint8_t> segment_table;
    size_t               payload_offset = 0;
    size_t               payload_size   = 0;
};

struct OggDemuxer {
    const uint8_t* data            = nullptr;
    size_t         size            = 0;
    size_t         cursor          = 0;
    uint32_t       target_serial   = 0;
    bool           has_serial      = false;

    OggPage        current_page{};
    size_t         seg_index       = 0;
    size_t         seg_payload_pos = 0;
    bool           has_page        = false;
    bool           eos_reached     = false;

    void init(std::span<const uint8_t> raw_bytes); // <- binds the demuxer to a raw Ogg byte buffer
    void reset(); // <- rewinds the demuxer cursor back to byte 0
};

uint32_t ogg_crc32(std::span<const uint8_t> bytes); // <- computes Ogg's non-reflected polynomial 0x04C11DB7 CRC-32
bool     ogg_next_packet(OggDemuxer& demux, std::vector<uint8_t>& out_packet, int64_t* out_granule = nullptr); // <- reassembles the next complete logical packet across one or more Ogg pages
uint64_t ogg_scan_total_samples(std::span<const uint8_t> raw_bytes, uint32_t serial_number); // <- scans from the end of the Ogg stream to find the final granule position

struct BitReader {
    const uint8_t* data     = nullptr;
    size_t         size     = 0;
    size_t         byte_pos = 0;
    uint64_t       bit_buf  = 0;
    int            bit_cnt  = 0;
    bool           overflow = false; // <- becomes true on end-of-packet (normal during truncated Vorbis residue reads)

    explicit BitReader(std::span<const uint8_t> packet)
        : data(packet.data()), size(packet.size()) {}

    void refill() { // <- pulls bytes into the 64-bit LSB-first accumulator until >= 57 bits are buffered
        while (bit_cnt <= 56 && byte_pos < size) {
            bit_buf |= static_cast<uint64_t>(data[byte_pos++]) << bit_cnt;
            bit_cnt += 8;
        }
    }

    uint32_t read_bits(int n) { // <- reads n LSB-first bits (0..32) and flags overflow if packet ends early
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

inline int ilog(int32_t v) { // <- returns the Vorbis spec integer log2 (bit-width of positive v)
    int ret = 0;
    while (v > 0) { ++ret; v >>= 1; }
    return ret;
}

float float32_unpack(uint32_t x); // <- unpacks Vorbis's custom 32-bit float format used in codebooks

struct VorbisIdent {
    uint32_t version         = 0;
    uint8_t  channels        = 0;
    uint32_t sample_rate     = 0;
    int32_t  bitrate_max     = 0;
    int32_t  bitrate_nominal = 0;
    int32_t  bitrate_min     = 0;
    uint16_t blocksize_0     = 0;
    uint16_t blocksize_1     = 0;
};

struct HuffNode {
    int32_t left  = -1;
    int32_t right = -1;
};

struct VorbisCodebook {
    uint16_t dimensions  = 0;
    uint32_t entries     = 0;
    uint8_t  lookup_type = 0;

    static constexpr int kFastBits = 10;
    std::vector<HuffNode>               huff_nodes;
    std::array<int32_t, 1 << kFastBits> fast_sym{};
    std::array<uint8_t, 1 << kFastBits> fast_len{};
    std::vector<float>                  vq_values;
};

struct VorbisFloor0 {
    uint8_t              order            = 0;
    uint16_t             rate             = 0;
    uint16_t             bark_map_size    = 0;
    uint8_t              amplitude_bits   = 0;
    uint8_t              amplitude_offset = 0;
    std::vector<uint8_t> book_list;
};

struct VorbisFloor1 {
    uint8_t                                partitions = 0;
    std::array<uint8_t, 32>                partition_class_list{};
    std::array<uint8_t, 16>                class_dimensions{};
    std::array<uint8_t, 16>                class_subclasses{};
    std::array<uint8_t, 16>                class_masterbooks{};
    std::array<std::array<int16_t, 8>, 16> subclass_books{};

    uint8_t                  multiplier = 1;
    uint8_t                  range_bits = 0;
    uint32_t                 values     = 2;
    std::array<uint16_t, 66> x_list{};
    std::array<uint8_t,  66> sorted_order{};
    std::array<uint8_t,  66> low_neighbor{};
    std::array<uint8_t,  66> high_neighbor{};
};

struct VorbisFloor {
    uint16_t     type = 0;
    VorbisFloor0 f0{};
    VorbisFloor1 f1{};
};

struct VorbisResidue {
    uint16_t                               type            = 0;
    uint32_t                               begin           = 0;
    uint32_t                               end             = 0;
    uint32_t                               partition_size  = 0;
    uint8_t                                classifications = 0;
    uint8_t                                classbook       = 0;
    std::array<uint8_t, 64>                cascades{};
    std::array<std::array<int16_t, 8>, 64> books{};
};

struct VorbisMapping {
    uint8_t                 submaps = 1;
    std::vector<uint8_t>    coupling_mag;
    std::vector<uint8_t>    coupling_ang;
    std::vector<uint8_t>    mux;
    std::array<uint8_t, 16> submap_floor{};
    std::array<uint8_t, 16> submap_residue{};
};

struct VorbisMode {
    bool     blockflag     = false;
    uint16_t windowtype    = 0;
    uint16_t transformtype = 0;
    uint8_t  mapping       = 0;
};

struct MdctPlan {
    uint16_t              n = 0;
    std::vector<float>    trig_a;
    std::vector<float>    trig_b;
    std::vector<float>    trig_c;
    std::vector<uint32_t> bitrev;
    std::vector<float>    window;
};

void mdct_init(MdctPlan& plan, uint16_t n); // <- precomputes twiddle factors, bit-reversal table, and Vorbis slope window for size n
void mdct_inverse(const MdctPlan& plan, const float* in_freq, float* out_time); // <- transforms n/2 frequency bins into n time-domain samples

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

    bool     has_prev_window    = false;
    uint16_t prev_blocksize     = 0;
    uint16_t channel_stride     = 0; // <- equals ident.blocksize_1; flattens all per-channel buffers for cache locality

    std::vector<float>   prev_right_half; // <- flat [channels * (blocksize_1 / 2)] overlap-add tail
    std::vector<float>   channel_buf;     // <- flat [channels * blocksize_1] working time/freq buffer
    std::vector<float>   floor_buf;       // <- flat [channels * (blocksize_1 / 2)] decoded floor curves
    std::vector<uint8_t> no_residue;      // <- per-channel zero-floor flags (avoids std::vector<bool> bit-proxy)
    std::vector<uint8_t> packet_buf;
    std::vector<float>   mdct_scratch;

    uint64_t total_frames       = 0;
    uint64_t decoded_frames     = 0;
    size_t   first_audio_cursor = 0;
    bool     initialized        = false;
    bool     eof                = false;

    float* channel_data(uint8_t ch) { return channel_buf.data() + static_cast<size_t>(ch) * channel_stride; } // <- returns pointer to channel ch's working buffer
    float* floor_data(uint8_t ch)   { return floor_buf.data() + static_cast<size_t>(ch) * (channel_stride / 2); } // <- returns pointer to channel ch's floor curve
    float* prev_data(uint8_t ch)    { return prev_right_half.data() + static_cast<size_t>(ch) * (channel_stride / 2); } // <- returns pointer to channel ch's previous overlap tail
};

bool         vorbis_parse_ident(std::span<const uint8_t> packet, VorbisIdent& out); // <- parses Vorbis packet #1 (channels, sample rate, blocksizes)
bool         vorbis_parse_comment(std::span<const uint8_t> packet); // <- validates and skips Vorbis packet #2 (metadata comments)
bool         vorbis_parse_setup(std::span<const uint8_t> packet, VorbisDecoder& dec); // <- parses Vorbis packet #3 (codebooks, floors, residues, mappings, modes)
int32_t      codebook_decode_scalar(const VorbisCodebook& cb, BitReader& br); // <- decodes one Huffman symbol index from the bitstream
const float* codebook_decode_vq(const VorbisCodebook& cb, BitReader& br); // <- decodes one symbol and returns its VQ float vector

bool vorbis_decoder_init(VorbisDecoder& dec, std::span<const uint8_t> raw_ogg); // <- parses all 3 headers, builds MDCT plans, and allocates flat channel buffers
bool vorbis_decoder_rewind(VorbisDecoder& dec); // <- resets demuxer and overlap state back to the first audio packet
bool vorbis_decode_next_packet(VorbisDecoder& dec, std::vector<float>& out_interleaved_pcm); // <- decodes one audio packet through floor, residue, coupling, IMDCT, and overlap-add

} // namespace as::ogg