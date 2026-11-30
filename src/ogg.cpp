#include "ogg/ogg_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <new>

as_audio_stream::as_audio_stream()  = default;
as_audio_stream::~as_audio_stream() = default;

namespace as {

namespace {

bool ends_with_mus(std::string_view path) noexcept {
    if (path.size() < 4u) return false;
    const size_t n = path.size();
    return path[n - 4u] == '.' &&
           std::tolower(static_cast<unsigned char>(path[n - 3u])) == 'm' &&
           std::tolower(static_cast<unsigned char>(path[n - 2u])) == 'u' &&
           std::tolower(static_cast<unsigned char>(path[n - 1u])) == 's';
}

as_audio_stream* create_stream_from_ogg_vec(std::vector<uint8_t>&& raw_ogg) {
    auto stream = std::make_unique<as_audio_stream>();
    stream->raw_ogg_bytes = std::move(raw_ogg);
    stream->decoder       = std::make_unique<ogg::VorbisDecoder>();

    if (!ogg::vorbis_decoder_init(*stream->decoder, stream->raw_ogg_bytes)) {
        return nullptr;
    }

    stream->info.sample_rate  = stream->decoder->ident.sample_rate;
    stream->info.channels     = stream->decoder->ident.channels;
    stream->info.total_frames = stream->decoder->total_frames;
    stream->pcm_stash_frame_pos = 0u;
    return stream.release();
}

} // namespace

bool sound_decode_ogg(std::span<const uint8_t> ogg_data, as_sound& out_sound) {
    clear_error();
    out_sound = as_sound{nullptr, 0u, 0u, 0u};

    if (ogg_data.empty()) {
        set_error("Ogg audio buffer is empty");
        return false;
    }

    ogg::VorbisDecoder dec;
    if (!ogg::vorbis_decoder_init(dec, ogg_data)) {
        return false;
    }

    const uint16_t channels = dec.ident.channels;
    std::vector<float> all_pcm;
    if (dec.total_frames > 0u) {
        all_pcm.reserve(static_cast<size_t>(dec.total_frames) * channels);
    }

    std::vector<float> pkt_pcm;
    while (ogg::vorbis_decode_next_packet(dec, pkt_pcm)) {
        all_pcm.insert(all_pcm.end(), pkt_pcm.begin(), pkt_pcm.end());
    }

    size_t total_frames = all_pcm.size() / channels;
    if (dec.total_frames > 0u && total_frames > dec.total_frames) {
        total_frames = static_cast<size_t>(dec.total_frames);
        all_pcm.resize(total_frames * channels);
    }

    float* samples = nullptr;
    if (!all_pcm.empty()) {
        samples = new (std::nothrow) float[all_pcm.size()];
        if (!samples) {
            set_error("Out of memory allocating decoded PCM buffer");
            return false;
        }
        std::memcpy(samples, all_pcm.data(), all_pcm.size() * sizeof(float));
    }

    out_sound.samples     = samples;
    out_sound.frames      = static_cast<uint32_t>(total_frames);
    out_sound.sample_rate = dec.ident.sample_rate;
    out_sound.channels    = channels;
    return true;
}

bool sound_decode_mus(std::span<const uint8_t> mus_data, std::string_view filename, as_sound& out_sound) {
    clear_error();
    out_sound = as_sound{nullptr, 0u, 0u, 0u};

    if (mus_data.empty()) {
        set_error("MUS audio buffer is empty");
        return false;
    }

    std::vector<uint8_t> decrypted(mus_data.size());
    if (!mus_decrypt(mus_data, filename, decrypted.data())) {
        return false;
    }

    return sound_decode_ogg(decrypted, out_sound);
}

bool sound_load_file(std::string_view file_path, as_sound& out_sound) {
    clear_error();
    out_sound = as_sound{nullptr, 0u, 0u, 0u};

    std::vector<uint8_t> raw;
    if (!read_entire_file(file_path, raw)) {
        return false;
    }

    if (ends_with_mus(file_path)) {
        return sound_decode_mus(raw, file_path, out_sound);
    }
    return sound_decode_ogg(raw, out_sound);
}

bool sound_bank_load(const as_sound_bank* bank, std::string_view logical_path, as_sound& out_sound) {
    clear_error();
    out_sound = as_sound{nullptr, 0u, 0u, 0u};

    std::vector<uint8_t> raw;
    if (!sound_bank_read_raw_vec(bank, logical_path, raw)) {
        return false;
    }

    if (ends_with_mus(logical_path)) {
        return sound_decode_mus(raw, logical_path, out_sound);
    }
    return sound_decode_ogg(raw, out_sound);
}

void sound_destroy(as_sound& sound) {
    delete[] sound.samples;
    sound.samples     = nullptr;
    sound.frames      = 0u;
    sound.sample_rate = 0u;
    sound.channels    = 0u;
}

as_audio_stream* stream_open_file(std::string_view file_path) {
    clear_error();
    std::vector<uint8_t> raw;
    if (!read_entire_file(file_path, raw)) {
        return nullptr;
    }

    if (ends_with_mus(file_path)) {
        std::vector<uint8_t> decrypted(raw.size());
        if (!mus_decrypt(raw, file_path, decrypted.data())) {
            return nullptr;
        }
        raw = std::move(decrypted);
    }

    return create_stream_from_ogg_vec(std::move(raw));
}

as_audio_stream* stream_open_memory(std::span<const uint8_t> ogg_data) {
    clear_error();
    if (ogg_data.empty()) {
        set_error("Ogg stream memory buffer is empty");
        return nullptr;
    }

    std::vector<uint8_t> copy(ogg_data.begin(), ogg_data.end());
    return create_stream_from_ogg_vec(std::move(copy));
}

as_audio_stream* stream_open_bank(const as_sound_bank* bank, std::string_view logical_path) {
    clear_error();
    std::vector<uint8_t> raw;
    if (!sound_bank_read_raw_vec(bank, logical_path, raw)) {
        return nullptr;
    }

    if (ends_with_mus(logical_path)) {
        std::vector<uint8_t> decrypted(raw.size());
        if (!mus_decrypt(raw, logical_path, decrypted.data())) {
            return nullptr;
        }
        raw = std::move(decrypted);
    }

    return create_stream_from_ogg_vec(std::move(raw));
}

void stream_close(as_audio_stream* stream) {
    delete stream;
}

void stream_info_get(const as_audio_stream* stream, as_stream_info& out_info) {
    if (!stream) {
        out_info = as_stream_info{0u, 0u, 0u};
        return;
    }
    out_info = stream->info;
}

uint32_t stream_read_frames(as_audio_stream* stream, float* out_pcm, uint32_t max_frames) {
    if (!stream || !stream->decoder || !out_pcm || max_frames == 0u || stream->info.channels == 0u) {
        return 0u;
    }

    const size_t channels = stream->info.channels;
    uint32_t frames_written = 0u;

    while (frames_written < max_frames) {
        const size_t stashed_frames = stream->pcm_stash.size() / channels;
        if (stream->pcm_stash_frame_pos < stashed_frames) {
            const size_t avail   = stashed_frames - stream->pcm_stash_frame_pos;
            const size_t to_copy = std::min<size_t>(avail, max_frames - frames_written);
            std::memcpy(
                out_pcm + static_cast<size_t>(frames_written) * channels,
                stream->pcm_stash.data() + stream->pcm_stash_frame_pos * channels,
                to_copy * channels * sizeof(float)
            );
            stream->pcm_stash_frame_pos += to_copy;
            frames_written += static_cast<uint32_t>(to_copy);
            continue;
        }

        stream->pcm_stash.clear();
        stream->pcm_stash_frame_pos = 0u;
        if (!ogg::vorbis_decode_next_packet(*stream->decoder, stream->pcm_stash)) {
            break;
        }
    }

    return frames_written;
}

bool stream_rewind(as_audio_stream* stream) {
    clear_error();
    if (!stream || !stream->decoder) {
        set_error("Audio stream handle is null");
        return false;
    }

    stream->pcm_stash.clear();
    stream->pcm_stash_frame_pos = 0u;
    return ogg::vorbis_decoder_rewind(*stream->decoder);
}

} // namespace as
