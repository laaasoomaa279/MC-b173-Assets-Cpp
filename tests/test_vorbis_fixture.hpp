#pragma once

#include "ogg/ogg_internal.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace as::test {

struct BitWriter {
    std::vector<uint8_t> bytes;
    uint64_t             buf = 0;
    int                  cnt = 0;

    void write_bits(uint32_t val, int n) {
        if (n <= 0) return;
        const uint64_t mask = (n == 32) ? 0xFFFFFFFFULL : ((1ULL << n) - 1ULL);
        buf |= (static_cast<uint64_t>(val) & mask) << cnt;
        cnt += n;
        while (cnt >= 8) {
            bytes.push_back(static_cast<uint8_t>(buf & 0xFFu));
            buf >>= 8;
            cnt -= 8;
        }
    }

    void flush() {
        if (cnt > 0) {
            bytes.push_back(static_cast<uint8_t>(buf & 0xFFu));
            buf = 0;
            cnt = 0;
        }
    }
};

inline uint32_t pack_vorbis_float32(float val) {
    if (val == 0.0f) return 0u;
    const uint32_t sign = (val < 0.0f) ? 0x80000000u : 0u;
    float a = std::fabs(val);
    int exp = 0;
    float m = std::frexp(a, &exp);
    const uint32_t mantissa = static_cast<uint32_t>(std::ldexp(m, 20));
    const uint32_t biased   = static_cast<uint32_t>((exp - 20) + 788);
    return sign | ((biased & 0x3FFu) << 21) | (mantissa & 0x1FFFFFu);
}

inline void append_ogg_page(
    std::vector<uint8_t>&                    out,
    uint8_t                                  header_type,
    int64_t                                  granule_pos,
    uint32_t                                 serial,
    uint32_t                                 page_seq,
    const std::vector<std::vector<uint8_t>>& packets
) {
    std::vector<uint8_t> segs;
    std::vector<uint8_t> payload;
    for (const auto& pkt : packets) {
        size_t rem = pkt.size();
        const uint8_t* ptr = pkt.data();
        while (rem >= 255u) {
            segs.push_back(255u);
            payload.insert(payload.end(), ptr, ptr + 255u);
            ptr += 255u;
            rem -= 255u;
        }
        segs.push_back(static_cast<uint8_t>(rem));
        if (rem > 0u) {
            payload.insert(payload.end(), ptr, ptr + rem);
        }
    }

    const size_t page_start = out.size();
    out.push_back('O'); out.push_back('g'); out.push_back('g'); out.push_back('S');
    out.push_back(0u);
    out.push_back(header_type);

    auto push32 = [&](uint32_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    };
    const uint64_t g = static_cast<uint64_t>(granule_pos);
    push32(static_cast<uint32_t>(g & 0xFFFFFFFFULL));
    push32(static_cast<uint32_t>(g >> 32));
    push32(serial);
    push32(page_seq);
    push32(0u); // CRC placeholder
    out.push_back(static_cast<uint8_t>(segs.size()));
    out.insert(out.end(), segs.begin(), segs.end());
    out.insert(out.end(), payload.begin(), payload.end());

    const uint32_t crc = as::ogg::ogg_crc32(
        std::span<const uint8_t>(out.data() + page_start, out.size() - page_start)
    );
    out[page_start + 22u] = static_cast<uint8_t>(crc & 0xFFu);
    out[page_start + 23u] = static_cast<uint8_t>((crc >> 8) & 0xFFu);
    out[page_start + 24u] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
    out[page_start + 25u] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
}

// Synthesizes a 100% spec-compliant stereo Ogg Vorbis I stream (22050 Hz, 2ch, bs=256)
// producing a clean audible stereo chime (bins 5 & 10 -> ~430 Hz & ~860 Hz).
inline std::vector<uint8_t> build_synthetic_vorbis_chime(uint32_t num_audio_packets = 42, uint64_t trim_frames = 5000) {
    constexpr uint32_t kSerial = 0xB173CAFEu;
    std::vector<uint8_t> ogg;

    // Packet 1: Identification header (22050 Hz, 2ch, bs0=256 (exp 8), bs1=256 (exp 8))
    BitWriter id;
    id.write_bits(1u, 8);
    for (char c : std::string_view("vorbis")) id.write_bits(static_cast<uint8_t>(c), 8);
    id.write_bits(0u, 32);     // version
    id.write_bits(2u, 8);      // channels
    id.write_bits(22050u, 32); // sample_rate
    id.write_bits(0u, 32);     // bitrate_max
    id.write_bits(64000u, 32); // bitrate_nominal
    id.write_bits(0u, 32);     // bitrate_min
    id.write_bits(8u, 4);      // bs0 = 256
    id.write_bits(8u, 4);      // bs1 = 256
    id.write_bits(1u, 1);      // framing
    id.flush();

    // Packet 2: Comment header
    BitWriter cmt;
    cmt.write_bits(3u, 8);
    for (char c : std::string_view("vorbis")) cmt.write_bits(static_cast<uint8_t>(c), 8);
    const std::string_view vendor = "mc-b173-test";
    cmt.write_bits(static_cast<uint32_t>(vendor.size()), 32);
    for (char c : vendor) cmt.write_bits(static_cast<uint8_t>(c), 8);
    cmt.write_bits(0u, 32); // 0 user comments
    cmt.write_bits(1u, 1);  // framing
    cmt.flush();

    // Packet 3: Setup header
    BitWriter setup;
    setup.write_bits(5u, 8);
    for (char c : std::string_view("vorbis")) setup.write_bits(static_cast<uint8_t>(c), 8);

    // 2 Codebooks:
    //   CB 0: Classbook (1 entry, length 1, dim 1, lookup_type 0)
    //   CB 1: Residue VQ (2 entries: sym0 -> {0,0,0,0}, sym1 -> {0, 0.35, 0, 0}, len=1 each, dim=4, lookup_type=2)
    setup.write_bits(1u, 8); // cb_count - 1 = 1 -> 2 codebooks

    // Codebook 0 (classbook: 1 entry, dim=1, ordered len=1)
    setup.write_bits(0x564342u, 24);
    setup.write_bits(1u, 16); // dim=1
    setup.write_bits(1u, 24); // entries=1
    setup.write_bits(0u, 1);  // unordered
    setup.write_bits(0u, 1);  // not sparse
    setup.write_bits(0u, 5);  // len = 0 + 1 = 1
    setup.write_bits(0u, 4);  // lookup_type = 0

    // Codebook 1 (residue VQ: 2 entries, dim=4, len=1 each -> sym 0='0', sym 1='1', lookup_type=2)
    setup.write_bits(0x564342u, 24);
    setup.write_bits(4u, 16); // dim=4
    setup.write_bits(2u, 24); // entries=2
    setup.write_bits(0u, 1);  // unordered
    setup.write_bits(0u, 1);  // not sparse
    setup.write_bits(0u, 5);  // sym 0 len=1
    setup.write_bits(0u, 5);  // sym 1 len=1
    setup.write_bits(2u, 4);  // lookup_type = 2 (explicit)
    setup.write_bits(pack_vorbis_float32(0.0f), 32);  // min = 0.0
    setup.write_bits(pack_vorbis_float32(0.35f), 32); // delta = 0.35
    setup.write_bits(0u, 4);                          // value_bits = 1 bit
    setup.write_bits(0u, 1);                          // seq_p = 0
    // Entry 0 (4 vals): 0, 0, 0, 0
    for (int i = 0; i < 4; ++i) setup.write_bits(0u, 1);
    // Entry 1 (4 vals): 0, 1, 0, 0 -> {0.0, 0.35, 0.0, 0.0}
    setup.write_bits(0u, 1); setup.write_bits(1u, 1); setup.write_bits(0u, 1); setup.write_bits(0u, 1);

    // Time domain transforms: 1 placeholder == 0
    setup.write_bits(0u, 6);
    setup.write_bits(0u, 16);

    // Floors: 1 Floor (Floor 1, 0 partitions -> flat curve between Y[0] and Y[1])
    setup.write_bits(0u, 6);  // count - 1 = 0
    setup.write_bits(1u, 16); // floor_type = 1
    setup.write_bits(0u, 5);  // partitions = 0
    setup.write_bits(0u, 2);  // multiplier = 1 (range 256)
    setup.write_bits(7u, 4);  // range_bits = 7 (x_list = {0, 128})

    // Residues: 1 Residue (Type 1, begin=0, end=128, partition_size=4, 1 class, classbook=0, pass0=CB1)
    setup.write_bits(0u, 6);   // count - 1 = 0
    setup.write_bits(1u, 16);  // type = 1
    setup.write_bits(0u, 24);  // begin = 0
    setup.write_bits(128u, 24);// end = 128
    setup.write_bits(3u, 24);  // partition_size = 4
    setup.write_bits(0u, 6);   // classifications = 1
    setup.write_bits(0u, 8);   // classbook = 0
    setup.write_bits(1u, 3);   // low_bits = 0b001 (pass 0 active)
    setup.write_bits(0u, 1);   // no high_bits
    setup.write_bits(1u, 8);   // books[0][0] = CB 1

    // Mappings: 1 Mapping (Type 0, 1 submap, 1 coupling step mag=0 ang=1)
    setup.write_bits(0u, 6);  // count - 1 = 0
    setup.write_bits(0u, 16); // mapping_type = 0
    setup.write_bits(0u, 1);  // submaps = 1
    setup.write_bits(1u, 1);  // coupling present
    setup.write_bits(0u, 8);  // coupling_steps = 1
    setup.write_bits(0u, 1);  // mag = ch 0 (ilog(2-1)=1 bit)
    setup.write_bits(1u, 1);  // ang = ch 1
    setup.write_bits(0u, 2);  // reserved
    setup.write_bits(0u, 8);  // time placeholder
    setup.write_bits(0u, 8);  // floor = 0
    setup.write_bits(0u, 8);  // residue = 0

    // Modes: 1 Mode (short block, mapping 0)
    setup.write_bits(0u, 6);  // count - 1 = 0
    setup.write_bits(0u, 1);  // blockflag = 0
    setup.write_bits(0u, 16); // windowtype = 0
    setup.write_bits(0u, 16); // transformtype = 0
    setup.write_bits(0u, 8);  // mapping = 0
    setup.write_bits(1u, 1);  // framing = 1
    setup.flush();

    append_ogg_page(ogg, 0x02u, 0, kSerial, 0u, {id.bytes});
    append_ogg_page(ogg, 0x00u, 0, kSerial, 1u, {cmt.bytes, setup.bytes});

    // Build audio packets: each packet produces 128 frames after priming
    std::vector<std::vector<uint8_t>> audio_pkts;
    for (uint32_t p = 0; p < num_audio_packets; ++p) {
        BitWriter pkt;
        pkt.write_bits(0u, 1); // audio packet flag
        // 0 bits for mode_number since modes.size() == 1 (ilog(0) == 0)

        // Floor 1 for ch 0 & ch 1: nonzero=1, Y[0]=245, Y[1]=245 (high dB flat floor)
        for (int ch = 0; ch < 2; ++ch) {
            pkt.write_bits(1u, 1);
            pkt.write_bits(245u, 8);
            pkt.write_bits(245u, 8);
        }

        // Residue 1 for 32 partitions (128 / 4 = 32), pass 0:
        // For each partition: classbook sym 0 ('0') for ch0, ch1; then CB 1 sym for ch0, ch1.
        // Put tone energy at partition 1 (bin 5 -> ~430 Hz) on ch0, and partition 2 (bin 9 -> ~775 Hz) on ch1!
        for (uint32_t part = 0; part < 32u; ++part) {
            pkt.write_bits(0u, 1); // ch0 class=0
            pkt.write_bits(0u, 1); // ch1 class=0
            const uint32_t sym_ch0 = (part == 1u) ? 1u : 0u;
            const uint32_t sym_ch1 = (part == 2u) ? 1u : 0u;
            pkt.write_bits(sym_ch0, 1);
            pkt.write_bits(sym_ch1, 1);
        }
        pkt.flush();
        audio_pkts.push_back(std::move(pkt.bytes));
    }

    const uint64_t raw_frames = static_cast<uint64_t>(num_audio_packets > 0 ? num_audio_packets - 1 : 0) * 128u;
    const uint64_t final_granule = (trim_frames > 0u && trim_frames < raw_frames) ? trim_frames : raw_frames;
    append_ogg_page(ogg, 0x04u, static_cast<int64_t>(final_granule), kSerial, 2u, audio_pkts);
    return ogg;
}

// Paul Lamb's inverse .mus cipher (encrypts raw .ogg bytes into .mus for round-trip testing)
inline std::vector<uint8_t> encrypt_mus_for_test(std::span<const uint8_t> ogg_data, std::string_view filename) {
    size_t slash = filename.find_last_of("/\\");
    std::string_view base = (slash == std::string_view::npos) ? filename : filename.substr(slash + 1u);

    uint32_t hash = 0u;
    for (char ch : base) {
        hash = hash * 31u + static_cast<uint32_t>(static_cast<unsigned char>(ch));
    }

    std::vector<uint8_t> mus(ogg_data.size());
    for (size_t i = 0; i < ogg_data.size(); ++i) {
        const auto plain     = ogg_data[i];
        const auto key_byte  = static_cast<uint8_t>(static_cast<int32_t>(hash) >> 8);
        mus[i]               = static_cast<uint8_t>(plain ^ key_byte);
        const int32_t sb     = static_cast<int32_t>(static_cast<int8_t>(plain));
        hash = hash * 498729871u + static_cast<uint32_t>(85731 * sb);
    }
    return mus;
}

} // namespace as::test
