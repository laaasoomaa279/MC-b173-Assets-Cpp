#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "assets.h"

/*
This internal vertical file is the common backbone of everything within src/
This component defines the actual structures underlying the opaque C handles declared in the `assets.h` file
Also.. it exposes a thread-local error-handling system and provides shared utility tools for handling binary data and checksums (such as `ByteReader`, `CRC32`, `Adler32`, and `UTF-8`)
Furthermore... it links each subsystem—including `DEFLATE`, `ZIP/JAR`, `PNG`, `FX`, `Sound Bank`, `Ogg bridge`, `Font`, and `Lang`—to the `api.cpp` file
We have intentionally excluded low-level Ogg/Vorbis digital signal processing structures from this file, providing only forward declarations, so that non-audio files do not incur any overhead or gain visibility into the internal details of Vorbis
We hope that what we have done is correct... and free of any hidden errors that might otherwise surface... We also hope that the code is clear and understandable to you...
*/

namespace as::ogg {
struct VorbisDecoder;
}

struct as_archive {
    struct Entry {
        std::string name;
        uint16_t    compression_method = 0;
        uint32_t    crc32              = 0;
        uint32_t    compressed_size    = 0;
        uint32_t    uncompressed_size  = 0;
        uint32_t    local_header_off   = 0;
    };

    struct Layer {
        std::vector<uint8_t>                    raw_bytes;
        std::vector<Entry>                      entries;
        std::unordered_map<std::string, size_t> index_by_name;
    };

    Layer base;
    bool  has_overlay = false;
    Layer overlay;

    std::vector<std::string> merged_names;
};

struct as_sound_bank {
    std::unordered_map<std::string, std::string> logical_to_disk;
    std::vector<std::string>                     logical_names;
};

struct as_audio_stream {
    std::vector<uint8_t>                    raw_ogg_bytes;
    as_stream_info                          info{};
    std::unique_ptr<as::ogg::VorbisDecoder> decoder;

    std::vector<float>                      pcm_stash;
    size_t                                  pcm_stash_frame_pos = 0;

    as_audio_stream();
    ~as_audio_stream();
    as_audio_stream(const as_audio_stream&)            = delete;
    as_audio_stream& operator=(const as_audio_stream&) = delete;
};

struct as_lang {
    std::unordered_map<std::string, std::string> entries;
};

struct as_fx_state {
    int32_t tile_res = 16;

    std::vector<float> water_still_cur, water_still_next, water_still_heat, water_still_heat_d;
    std::vector<float> water_flow_cur,  water_flow_next,  water_flow_heat,  water_flow_heat_d;
    int32_t            water_flow_tick = 0;

    std::vector<float> lava_still_cur, lava_still_next, lava_still_heat, lava_still_heat_d;
    std::vector<float> lava_flow_cur,  lava_flow_next,  lava_flow_heat,  lava_flow_heat_d;
    int32_t            lava_flow_tick = 0;

    std::vector<float> fire0_cur, fire0_next;
    std::vector<float> fire1_cur, fire1_next;
    uint64_t           rng_state = 0x5DEECE66DULL;

    std::vector<std::vector<uint8_t>> portal_frames;
    int32_t                           portal_tick = 0;

    std::vector<uint8_t> compass_base_rgba;
    double               compass_angle       = 0.0;
    double               compass_angle_delta = 0.0;

    std::vector<uint8_t> clock_base_rgba;
    std::vector<uint8_t> clock_dial_rgba;
    int32_t              clock_dial_w      = 0;
    int32_t              clock_dial_h      = 0;
    double               clock_angle       = 0.0;
    double               clock_angle_delta = 0.0;

    std::array<std::vector<uint8_t>, AS_FX_COUNT> rgba_frames;
};

namespace as {

void        clear_error(); // <- clears the calling thread's last error string
void        set_error(std::string_view message); // <- records an error message in thread-local storage
const char* last_error(); // <- returns the latest thread-local error message

uint8_t* alloc_bytes(size_t count); // <- allocates a raw byte buffer compatible with as_release_bytes
void     release_bytes(void* ptr); // <- frees a raw byte buffer created by alloc_bytes

struct ByteReader {
    const uint8_t* data = nullptr;
    size_t         size = 0;
    size_t         pos  = 0;

    explicit ByteReader(std::span<const uint8_t> buf)
        : data(buf.data()), size(buf.size()), pos(0) {}

    [[nodiscard]] size_t remaining() const { return (pos <= size) ? (size - pos) : 0; }
    [[nodiscard]] bool   can_read(size_t n) const { return remaining() >= n; }

    bool skip(size_t n) {
        if (!can_read(n)) return false;
        pos += n;
        return true;
    }

    bool seek(size_t offset) {
        if (offset > size) return false;
        pos = offset;
        return true;
    }

    bool read_u8(uint8_t& out) {
        if (!can_read(1)) return false;
        out = data[pos++];
        return true;
    }

    bool read_u16_le(uint16_t& out) {
        if (!can_read(2)) return false;
        out = static_cast<uint16_t>(data[pos]) |
              (static_cast<uint16_t>(data[pos + 1]) << 8);
        pos += 2;
        return true;
    }

    bool read_u32_le(uint32_t& out) {
        if (!can_read(4)) return false;
        out = static_cast<uint32_t>(data[pos]) |
              (static_cast<uint32_t>(data[pos + 1]) << 8) |
              (static_cast<uint32_t>(data[pos + 2]) << 16) |
              (static_cast<uint32_t>(data[pos + 3]) << 24);
        pos += 4;
        return true;
    }

    bool read_u16_be(uint16_t& out) {
        if (!can_read(2)) return false;
        out = (static_cast<uint16_t>(data[pos]) << 8) |
              static_cast<uint16_t>(data[pos + 1]);
        pos += 2;
        return true;
    }

    bool read_u32_be(uint32_t& out) {
        if (!can_read(4)) return false;
        out = (static_cast<uint32_t>(data[pos]) << 24) |
              (static_cast<uint32_t>(data[pos + 1]) << 16) |
              (static_cast<uint32_t>(data[pos + 2]) << 8) |
              static_cast<uint32_t>(data[pos + 3]);
        pos += 4;
        return true;
    }

    std::span<const uint8_t> read_span(size_t n) {
        if (!can_read(n)) return {};
        auto s = std::span<const uint8_t>(data + pos, n);
        pos += n;
        return s;
    }
};

bool        read_entire_file(std::string_view path, std::vector<uint8_t>& out); // <- loads a whole disk file into a byte vector
std::string normalize_entry_path(std::string_view path); // <- converts slashes and strips leading "./" or "/" for archive lookups
uint32_t    crc32_ieee(std::span<const uint8_t> data); // <- computes IEEE 802.3 CRC-32 for ZIP and PNG chunk validation
uint32_t    adler32(std::span<const uint8_t> data); // <- computes Adler-32 checksum for zlib streams
bool        utf8_next_codepoint(const char*& p, const char* end, uint32_t& out_cp); // <- decodes the next Unicode codepoint from a UTF-8 range

bool inflate_raw(std::span<const uint8_t> src, std::vector<uint8_t>& out); // <- decompresses a raw RFC 1951 DEFLATE stream
bool inflate_zlib(std::span<const uint8_t> src, std::vector<uint8_t>& out); // <- validates zlib header/Adler-32 and inflates payload

as_archive* archive_open_file(std::string_view file_path); // <- opens and indexes a ZIP/JAR archive from disk
as_archive* archive_open_memory(std::span<const uint8_t> data); // <- parses and indexes a ZIP/JAR archive from memory
void        archive_close(as_archive* arc);
bool        archive_set_overlay_file(as_archive* arc, std::string_view pack_path); // <- mounts a texture-pack ZIP from disk over the base archive
bool        archive_set_overlay_memory(as_archive* arc, std::span<const uint8_t> data); // <- mounts a texture-pack ZIP from memory over the base archive
bool        archive_has(const as_archive* arc, std::string_view entry_path);
size_t      archive_count(const as_archive* arc);
const char* archive_name(const as_archive* arc, size_t index);
bool        archive_read_vec(const as_archive* arc, std::string_view entry_path, std::vector<uint8_t>& out); // <- extracts an archive entry (checking overlay first, then base)

bool     image_decode_png(std::span<const uint8_t> png_data, as_image& out_image); // <- decodes PNG bytes into a top-down RGBA8 image
bool     image_load_file(std::string_view file_path, as_image& out_image);
bool     image_load_archive(const as_archive* arc, std::string_view entry_path, as_image& out_image);
bool     image_crop_tile(const as_image& atlas, int32_t tile_index, int32_t grid_cols, int32_t grid_rows, as_image& out_tile); // <- extracts a single tile from a grid atlas like terrain.png
void     image_destroy(as_image& image);
as_color colormap_sample(const as_image& colormap, double temperature, double humidity); // <- samples grasscolor.png or foliagecolor.png using b173 biome math

as_fx_state* fx_create(const as_image* items_atlas, const as_image* dial_image, int32_t tile_resolution); // <- initializes all 9 procedural b173 animated texture states
void         fx_destroy(as_fx_state* fx);
void         fx_step(as_fx_state* fx, float compass_angle_rad, float celestial_angle, bool is_nether); // <- advances liquid, fire, portal, compass, and clock simulations by one tick
bool         fx_get_frame(const as_fx_state* fx, as_fx_kind kind, as_fx_frame& out_frame); // <- retrieves the current RGBA8 buffer and atlas slot for an effect
bool         fx_blit_to_image(const as_fx_state* fx, as_fx_kind kind, as_image& dst_atlas); // <- patches an effect's current frame directly into a destination atlas

as_sound_bank* sound_bank_open(std::string_view root_dir); // <- scans a legacy resources/ folder tree into logical sound paths
as_sound_bank* sound_bank_open_index(std::string_view index_json_path, std::string_view objects_dir); // <- parses launcher index JSON to map logical paths to hashed objects
void           sound_bank_close(as_sound_bank* bank);
bool           sound_bank_has(const as_sound_bank* bank, std::string_view logical_path);
size_t         sound_bank_count(const as_sound_bank* bank);
const char*    sound_bank_name(const as_sound_bank* bank, size_t index);
size_t         sound_bank_resolve_path(const as_sound_bank* bank, std::string_view logical_path, char* out_buf, size_t out_cap); // <- maps a logical sound key to its physical disk path
bool           sound_bank_read_raw_vec(const as_sound_bank* bank, std::string_view logical_path, std::vector<uint8_t>& out);
bool           mus_decrypt(std::span<const uint8_t> mus_data, std::string_view filename, uint8_t* out_ogg_data); // <- runs Paul Lamb's XOR stream cipher to turn .mus bytes into raw .ogg

bool             sound_decode_ogg(std::span<const uint8_t> ogg_data, as_sound& out_sound); // <- decodes an entire Ogg Vorbis buffer into interleaved float PCM
bool             sound_decode_mus(std::span<const uint8_t> mus_data, std::string_view filename, as_sound& out_sound); // <- decrypts .mus data and decodes it to interleaved float PCM
bool             sound_load_file(std::string_view file_path, as_sound& out_sound);
bool             sound_bank_load(const as_sound_bank* bank, std::string_view logical_path, as_sound& out_sound);
void             sound_destroy(as_sound& sound);

as_audio_stream* stream_open_file(std::string_view file_path); // <- opens an incremental Ogg Vorbis stream from disk
as_audio_stream* stream_open_memory(std::span<const uint8_t> ogg_data); // <- opens an incremental Ogg Vorbis stream from memory
as_audio_stream* stream_open_bank(const as_sound_bank* bank, std::string_view logical_path); // <- opens a streaming music/sound entry directly from a sound bank
void             stream_close(as_audio_stream* stream);
void             stream_info_get(const as_audio_stream* stream, as_stream_info& out_info);
uint32_t         stream_read_frames(as_audio_stream* stream, float* out_pcm, uint32_t max_frames); // <- pulls up to max_frames of interleaved float PCM from the stream
bool             stream_rewind(as_audio_stream* stream); // <- resets the stream back to the first audio packet

bool    font_build(const as_image& font_image, std::string_view font_txt_utf8, as_font& out_font); // <- computes per-glyph widths from default.png and maps font.txt codepoints
bool    font_load_archive(const as_archive* arc, as_font& out_font);
int32_t font_find_glyph(const as_font& font, uint32_t codepoint); // <- looks up the 0..255 atlas index for a Unicode codepoint
int32_t font_measure_text(const as_font& font, std::string_view utf8_text); // <- measures pixel width of a UTF-8 string (ignoring '§' color codes)

bool        lines_parse(std::string_view utf8_text, as_lines& out_lines); // <- splits splashes.txt or similar text into trimmed lines
bool        lines_load_archive(const as_archive* arc, std::string_view entry_path, as_lines& out_lines);
void        lines_destroy(as_lines& lines);

as_lang*    lang_create();
bool        lang_parse(as_lang* lang, std::string_view utf8_text); // <- parses key=value pairs from .lang files into the table
bool        lang_load_archive(as_lang* lang, const as_archive* arc, std::string_view entry_path);
const char* lang_get(const as_lang* lang, std::string_view key); // <- retrieves the localized string for a given translation key
size_t      lang_count(const as_lang* lang);
void        lang_destroy(as_lang* lang);

} // namespace as