#include "assets.h"
#include "ogg/ogg_internal.hpp"
#include "test_vorbis_fixture.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);       \
            ++g_failures;                                                                \
        }                                                                                \
    } while (0)

void build_raw_ogg_page(
    std::vector<uint8_t>&    out,
    uint8_t                  header_type,
    int64_t                  granule,
    uint32_t                 serial,
    uint32_t                 seq,
    std::span<const uint8_t> seg_table,
    std::span<const uint8_t> payload
) {
    const size_t start = out.size();
    out.push_back('O'); out.push_back('g'); out.push_back('g'); out.push_back('S');
    out.push_back(0u);
    out.push_back(header_type);
    auto push32 = [&](uint32_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    };
    const uint64_t g = static_cast<uint64_t>(granule);
    push32(static_cast<uint32_t>(g & 0xFFFFFFFFULL));
    push32(static_cast<uint32_t>(g >> 32));
    push32(serial);
    push32(seq);
    push32(0u);
    out.push_back(static_cast<uint8_t>(seg_table.size()));
    out.insert(out.end(), seg_table.begin(), seg_table.end());
    out.insert(out.end(), payload.begin(), payload.end());

    const uint32_t crc = as::ogg::ogg_crc32(
        std::span<const uint8_t>(out.data() + start, out.size() - start)
    );
    out[start + 22u] = static_cast<uint8_t>(crc & 0xFFu);
    out[start + 23u] = static_cast<uint8_t>((crc >> 8) & 0xFFu);
    out[start + 24u] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
    out[start + 25u] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
}

void test_ogg_crc_and_multipage_framing() {
    CHECK(as::ogg::ogg_crc32({}) == 0u);

    // Multi-page packet #1: 510 bytes (exact multiple of 255) split across 2 pages:
    //   Page 0: segs = [255, 255] (ends on 255 -> packet continues!)
    //   Page 1 (header_type=0x01 continued): segs = [0, 5] (0 terminates pkt #1; 5 is pkt #2)
    std::vector<uint8_t> pkt1_expected(510u);
    for (size_t i = 0; i < pkt1_expected.size(); ++i) {
        pkt1_expected[i] = static_cast<uint8_t>((i * 13u + 7u) & 0xFFu);
    }
    const std::vector<uint8_t> pkt2_expected = {'H', 'E', 'L', 'L', 'O'};

    std::vector<uint8_t> stream;
    const uint8_t segs0[] = {255u, 255u};
    const uint8_t segs1[] = {0u, 5u};
    build_raw_ogg_page(stream, 0x02u, 0, 0x12345678u, 0u, segs0, pkt1_expected);
    build_raw_ogg_page(stream, 0x05u, 1234, 0x12345678u, 1u, segs1, pkt2_expected);

    as::ogg::OggDemuxer demux;
    demux.init(stream);

    std::vector<uint8_t> pkt;
    int64_t granule = -1;
    CHECK(as::ogg::ogg_next_packet(demux, pkt, &granule));
    CHECK(pkt == pkt1_expected);
    CHECK(granule == 1234);

    CHECK(as::ogg::ogg_next_packet(demux, pkt, &granule));
    CHECK(pkt == pkt2_expected);
    CHECK(!as::ogg::ogg_next_packet(demux, pkt, &granule));
    CHECK(as::ogg::ogg_scan_total_samples(stream, 0x12345678u) == 1234u);
}

void test_imdct_accuracy() {
    constexpr double kPi = 3.14159265358979323846;
    for (uint16_t n : {uint16_t(64), uint16_t(256), uint16_t(1024)}) {
        as::ogg::MdctPlan plan;
        as::ogg::mdct_init(plan, n);
        std::vector<float> X(n / 2u), y_fast(n);
        for (size_t k = 0; k < n / 2u; ++k) {
            X[k] = std::sin(static_cast<float>(k) * 0.41f) * 0.4f;
        }
        as::ogg::mdct_inverse(plan, X.data(), y_fast.data());

        double max_err = 0.0;
        for (size_t i = 0; i < n; ++i) {
            double sum = 0.0;
            for (size_t k = 0; k < n / 2u; ++k) {
                sum += static_cast<double>(X[k]) *
                       std::cos(kPi / (2.0 * n) * (2.0 * i + 1.0 + n / 2.0) * (2.0 * k + 1.0));
            }
            const double err = std::abs(static_cast<double>(y_fast[i]) - sum);
            if (err > max_err) max_err = err;
        }
        CHECK(max_err < 1e-4);
    }
}

void test_vorbis_decode_stream_and_mus() {
    // 42 packets -> 41 * 128 = 5248 raw frames, trimmed to 5000 via granule_pos
    const auto ogg_bytes = as::test::build_synthetic_vorbis_chime(42u, 5000u);

    // 1. One-shot decode
    as_sound sound{};
    CHECK(as_sound_decode_ogg(ogg_bytes.data(), ogg_bytes.size(), &sound));
    CHECK(sound.sample_rate == 22050u);
    CHECK(sound.channels == 2u);
    CHECK(sound.frames == 5000u);
    CHECK(sound.samples != nullptr);

    double energy = 0.0;
    bool all_finite = true;
    const size_t total_samples = static_cast<size_t>(sound.frames) * sound.channels;
    for (size_t i = 0; i < total_samples; ++i) {
        const float s = sound.samples[i];
        if (!std::isfinite(s)) all_finite = false;
        energy += static_cast<double>(s) * static_cast<double>(s);
    }
    const double rms = std::sqrt(energy / static_cast<double>(total_samples));
    CHECK(all_finite);
    CHECK(rms > 0.01);

    // 2. Streaming decode in odd 37-frame chunks + rewind
    as_audio_stream* stream = as_stream_open_memory(ogg_bytes.data(), ogg_bytes.size());
    CHECK(stream != nullptr);
    as_stream_info info{};
    as_stream_info_get(stream, &info);
    CHECK(info.sample_rate == 22050u && info.channels == 2u && info.total_frames == 5000u);

    auto read_all_chunked = [&]() {
        std::vector<float> pcm;
        std::vector<float> chunk(37u * info.channels);
        for (;;) {
            const uint32_t got = as_stream_read_frames(stream, chunk.data(), 37u);
            if (got == 0u) break;
            pcm.insert(pcm.end(), chunk.begin(), chunk.begin() + static_cast<ptrdiff_t>(got * info.channels));
        }
        return pcm;
    };

    const auto pass1 = read_all_chunked();
    CHECK(pass1.size() == total_samples);
    if (pass1.size() == total_samples) {
        CHECK(std::memcmp(pass1.data(), sound.samples, total_samples * sizeof(float)) == 0);
    }

    CHECK(as_stream_rewind(stream));
    const auto pass2 = read_all_chunked();
    CHECK(pass2 == pass1);
    as_stream_close(stream);

    // 3. Paul Lamb .mus encryption -> decryption -> Vorbis decode round-trip
    const auto mus_bytes = as::test::encrypt_mus_for_test(ogg_bytes, "newsound/music/calm1.mus");
    as_sound mus_sound{};
    CHECK(as_sound_decode_mus(mus_bytes.data(), mus_bytes.size(), "calm1.mus", &mus_sound));
    CHECK(mus_sound.frames == sound.frames && mus_sound.channels == sound.channels);
    if (mus_sound.frames == sound.frames && mus_sound.samples && sound.samples) {
        CHECK(std::memcmp(mus_sound.samples, sound.samples, total_samples * sizeof(float)) == 0);
    }

    as_sound_destroy(&mus_sound);
    as_sound_destroy(&sound);
}

} // namespace

int main() {
    test_ogg_crc_and_multipage_framing();
    test_imdct_accuracy();
    test_vorbis_decode_stream_and_mus();

    if (g_failures == 0) {
        std::printf("test_audio: ALL CHECKS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "test_audio: %d FAILURE(S)\n", g_failures);
    return 1;
}
