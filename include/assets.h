#ifndef ASSETS_H
#define ASSETS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
We created this header file to serve as a clean, isolated boundary between raw disk assets and the rest of the modular engine reconstruction
Everything within src/ is implemented in C++20, encompassing algorithms such as RFC 1951 DEFLATE, PNG scanline filtering, Ogg container decoding, Vorbis I synthesis, and custom hash-based archive indexing
Also... this file exposes C ABI with zero dependencies (we hope we can keep it that way)
C++ STL containers, standard library headers, like <vector> or <string>, operating system identifiers, and graphics APIs do not cross this translation boundary
This design has helped us eliminate macro pollution. and it ensures binary compatibility across different compilers and maintains near-instant compilation speeds for high-level simulation and other modules
The prefix as_ stands for "Assets," acting as a uniform namespace to prevent symbol collisions...
We hope you find this file useful, whether in the context of this repository or for the game in general... Thank you
*/

typedef struct as_archive      as_archive;
typedef struct as_sound_bank   as_sound_bank;
typedef struct as_audio_stream as_audio_stream;
typedef struct as_lang         as_lang;
typedef struct as_fx_state     as_fx_state;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} as_color;

typedef struct {
    uint8_t* pixels;
    int32_t  width;
    int32_t  height;
} as_image;

typedef struct {
    float*   samples;
    uint32_t frames;
    uint32_t sample_rate;
    uint16_t channels;
} as_sound;

typedef struct {
    uint32_t sample_rate;
    uint16_t channels;
    uint64_t total_frames;
} as_stream_info;

typedef struct {
    uint8_t  widths[256];
    uint32_t codepoints[256];
    int32_t  cell_size;
} as_font;

typedef struct {
    char** items;
    size_t count;
} as_lines;

typedef enum {
    AS_FX_WATER_STILL = 0,
    AS_FX_WATER_FLOW  = 1,
    AS_FX_LAVA_STILL  = 2,
    AS_FX_LAVA_FLOW   = 3,
    AS_FX_FIRE_0      = 4,
    AS_FX_FIRE_1      = 5,
    AS_FX_PORTAL      = 6,
    AS_FX_COMPASS     = 7,
    AS_FX_CLOCK       = 8,
    AS_FX_COUNT
} as_fx_kind;

typedef struct {
    const uint8_t* pixels;
    int32_t        width;
    int32_t        height;
    int32_t        tile_index;
    int32_t        tile_span;
    bool           is_item_atlas;
} as_fx_frame;

const char* as_last_error(void); // <- borrowed thread-local string, valid until next error on this thread, do NOT free
void        as_release_bytes(void* data); // <- frees raw buffers returned by as_inflate_*, as_archive_read, and as_sound_bank_read_raw

uint8_t* as_inflate_raw(const uint8_t* src, size_t src_size, size_t* out_size); // <- returns owned heap buffer, free with as_release_bytes()
uint8_t* as_inflate_zlib(const uint8_t* src, size_t src_size, size_t* out_size); // <- returns owned heap buffer, free with as_release_bytes()

as_archive* as_archive_open(const char* file_path); // <- returns owned handle, close with as_archive_close()
as_archive* as_archive_open_memory(const uint8_t* data, size_t size); // <- returns owned handle, close with as_archive_close()
void        as_archive_close(as_archive* arc); // <- destroys handle and frees all internal archive memory
bool        as_archive_set_overlay(as_archive* arc, const char* pack_path); // <- no ownership transfer (arc manages overlay internally)
bool        as_archive_set_overlay_memory(as_archive* arc, const uint8_t* data, size_t size); // <- no ownership transfer (arc manages overlay internally)
bool        as_archive_has(const as_archive* arc, const char* entry_path); // <- read-only query, no allocation
size_t      as_archive_count(const as_archive* arc); // <- read-only query, no allocation
const char* as_archive_name(const as_archive* arc, size_t index); // <- borrowed string owned by arc, valid until as_archive_close(), do NOT free
uint8_t*    as_archive_read(const as_archive* arc, const char* entry_path, size_t* out_size); // <- returns owned heap buffer, free with as_release_bytes()

bool     as_image_decode_png(const uint8_t* png_data, size_t png_size, as_image* out_image); // <- allocates out_image->pixels (caller owns), free with as_image_destroy()
bool     as_image_load_file(const char* file_path, as_image* out_image); // <- allocates out_image->pixels (caller owns), free with as_image_destroy()
bool     as_image_load_archive(const as_archive* arc, const char* entry_path, as_image* out_image); // <- allocates out_image->pixels (caller owns), free with as_image_destroy()
bool     as_image_crop_tile(const as_image* atlas, int32_t tile_index, int32_t grid_cols, int32_t grid_rows, as_image* out_tile); // <- allocates out_tile->pixels (caller owns), free with as_image_destroy()
void     as_image_destroy(as_image* image); // <- frees image->pixels and zeroes struct
as_color as_colormap_sample(const as_image* colormap, double temperature, double humidity); // <- returns value by copy, no allocation

as_sound_bank* as_sound_bank_open(const char* root_dir); // <- returns owned handle, close with as_sound_bank_close()
as_sound_bank* as_sound_bank_open_index(const char* index_json_path, const char* objects_dir); // <- returns owned handle, close with as_sound_bank_close()
void           as_sound_bank_close(as_sound_bank* bank); // <- destroys handle and frees all internal bank memory
bool           as_sound_bank_has(const as_sound_bank* bank, const char* logical_path); // <- read-only query, no allocation
size_t         as_sound_bank_count(const as_sound_bank* bank); // <- read-only query, no allocation
const char*    as_sound_bank_name(const as_sound_bank* bank, size_t index); // <- borrowed string owned by bank, valid until as_sound_bank_close(), do NOT free
size_t         as_sound_bank_resolve_path(const as_sound_bank* bank, const char* logical_path, char* out_buf, size_t out_cap); // <- writes into caller-provided out_buf, no heap allocation
uint8_t*       as_sound_bank_read_raw(const as_sound_bank* bank, const char* logical_path, size_t* out_size); // <- returns owned heap buffer, free with as_release_bytes()
bool           as_sound_bank_load(const as_sound_bank* bank, const char* logical_path, as_sound* out_sound); // <- allocates out_sound->samples (caller owns), free with as_sound_destroy()

bool as_mus_decrypt(const uint8_t* mus_data, size_t size, const char* filename, uint8_t* out_ogg_data); // <- writes into caller-provided out_ogg_data (>= size bytes), no allocation
bool as_sound_decode_ogg(const uint8_t* ogg_data, size_t ogg_size, as_sound* out_sound); // <- allocates out_sound->samples (caller owns), free with as_sound_destroy()
bool as_sound_decode_mus(const uint8_t* mus_data, size_t mus_size, const char* filename, as_sound* out_sound); // <- allocates out_sound->samples (caller owns), free with as_sound_destroy()
bool as_sound_load_file(const char* file_path, as_sound* out_sound); // <- allocates out_sound->samples (caller owns), free with as_sound_destroy()
void as_sound_destroy(as_sound* sound); // <- frees sound->samples and zeroes struct

as_audio_stream* as_stream_open_file(const char* file_path); // <- returns owned handle, close with as_stream_close()
as_audio_stream* as_stream_open_memory(const uint8_t* ogg_data, size_t ogg_size); // <- returns owned handle, close with as_stream_close()
as_audio_stream* as_stream_open_bank(const as_sound_bank* bank, const char* logical_path); // <- returns owned handle, close with as_stream_close()
void             as_stream_close(as_audio_stream* stream); // <- destroys stream handle and frees decoder state
void             as_stream_info_get(const as_audio_stream* stream, as_stream_info* out_info); // <- writes into caller-provided out_info struct, no allocation
uint32_t         as_stream_read_frames(as_audio_stream* stream, float* out_pcm, uint32_t max_frames); // <- writes into caller-provided out_pcm buffer, no allocation
bool             as_stream_rewind(as_audio_stream* stream); // <- resets stream cursor in-place, no allocation

bool    as_font_build(const as_image* font_image, const char* font_txt_utf8, size_t font_txt_size, as_font* out_font); // <- fills caller-provided out_font POD struct, nothing to destroy
bool    as_font_load_archive(const as_archive* arc, as_font* out_font); // <- fills caller-provided out_font POD struct, nothing to destroy
int32_t as_font_find_glyph(const as_font* font, uint32_t codepoint); // <- read-only lookup, no allocation
int32_t as_font_measure_text(const as_font* font, const char* utf8_text); // <- read-only calculation, no allocation

bool     as_lines_parse(const char* utf8_text, size_t size, as_lines* out_lines); // <- allocates out_lines->items & strings (caller owns), free with as_lines_destroy()
bool     as_lines_load_archive(const as_archive* arc, const char* entry_path, as_lines* out_lines); // <- allocates out_lines->items & strings (caller owns), free with as_lines_destroy()
void     as_lines_destroy(as_lines* lines); // <- frees every string in lines->items, the array itself, and zeroes struct

as_lang*    as_lang_create(void); // <- returns owned handle, destroy with as_lang_destroy()
bool        as_lang_parse(as_lang* lang, const char* utf8_text, size_t size); // <- lang allocates & owns parsed key/value strings internally
bool        as_lang_load_archive(as_lang* lang, const as_archive* arc, const char* entry_path); // <- lang allocates & owns parsed key/value strings internally
const char* as_lang_get(const as_lang* lang, const char* key); // <- borrowed string owned by lang, valid until as_lang_destroy(), do NOT free
size_t      as_lang_count(const as_lang* lang); // <- read-only query, no allocation
void        as_lang_destroy(as_lang* lang); // <- destroys lang handle and frees all stored strings

as_fx_state* as_fx_create(const as_image* items_atlas, const as_image* dial_image, int32_t tile_resolution); // <- returns owned handle (copies needed atlas data), destroy with as_fx_destroy()
void         as_fx_destroy(as_fx_state* fx); // <- destroys handle and frees all internal frame buffers
void         as_fx_step(as_fx_state* fx, float compass_angle_rad, float celestial_angle, bool is_nether); // <- updates internal pixel buffers in-place, no external allocation
bool         as_fx_get_frame(const as_fx_state* fx, as_fx_kind kind, as_fx_frame* out_frame); // <- out_frame->pixels is a borrowed pointer owned by fx (valid until next step/destroy), do NOT free
bool         as_fx_blit_to_image(const as_fx_state* fx, as_fx_kind kind, as_image* dst_atlas); // <- copies pixels into caller-owned dst_atlas->pixels, no allocation

#ifdef __cplusplus
}
#endif

#endif