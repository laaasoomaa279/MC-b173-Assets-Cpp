#include "assets.h"

#include <stddef.h>
#include <stdint.h>

/* Pure C11 ABI validation: verifies every public struct, enum, and function symbol */
int as_run_c11_abi_smoke(void) {
    /* Verify every public function pointer matches its exact C11 signature */
    const char* (*fn_err)(void)                                          = as_last_error;
    void        (*fn_rel)(void*)                                         = as_release_bytes;
    uint8_t*    (*fn_inf_raw)(const uint8_t*, size_t, size_t*)           = as_inflate_raw;
    uint8_t*    (*fn_inf_z)(const uint8_t*, size_t, size_t*)             = as_inflate_zlib;

    as_archive* (*fn_arc_open)(const char*)                              = as_archive_open;
    as_archive* (*fn_arc_mem)(const uint8_t*, size_t)                    = as_archive_open_memory;
    void        (*fn_arc_close)(as_archive*)                             = as_archive_close;
    bool        (*fn_arc_ov)(as_archive*, const char*)                   = as_archive_set_overlay;
    bool        (*fn_arc_ovm)(as_archive*, const uint8_t*, size_t)       = as_archive_set_overlay_memory;
    bool        (*fn_arc_has)(const as_archive*, const char*)            = as_archive_has;
    size_t      (*fn_arc_cnt)(const as_archive*)                         = as_archive_count;
    const char* (*fn_arc_nam)(const as_archive*, size_t)                 = as_archive_name;
    uint8_t*    (*fn_arc_rd)(const as_archive*, const char*, size_t*)    = as_archive_read;

    bool        (*fn_img_png)(const uint8_t*, size_t, as_image*)         = as_image_decode_png;
    bool        (*fn_img_fl)(const char*, as_image*)                     = as_image_load_file;
    bool        (*fn_img_ar)(const as_archive*, const char*, as_image*)  = as_image_load_archive;
    bool        (*fn_img_cr)(const as_image*, int32_t, int32_t, int32_t, as_image*) = as_image_crop_tile;
    void        (*fn_img_ds)(as_image*)                                  = as_image_destroy;
    as_color    (*fn_cmap)(const as_image*, double, double)              = as_colormap_sample;

    as_sound_bank* (*fn_sb_op)(const char*)                              = as_sound_bank_open;
    as_sound_bank* (*fn_sb_idx)(const char*, const char*)                = as_sound_bank_open_index;
    void           (*fn_sb_cl)(as_sound_bank*)                           = as_sound_bank_close;
    bool           (*fn_sb_has)(const as_sound_bank*, const char*)       = as_sound_bank_has;
    size_t         (*fn_sb_cnt)(const as_sound_bank*)                    = as_sound_bank_count;
    const char*    (*fn_sb_nam)(const as_sound_bank*, size_t)            = as_sound_bank_name;
    size_t         (*fn_sb_res)(const as_sound_bank*, const char*, char*, size_t) = as_sound_bank_resolve_path;
    uint8_t*       (*fn_sb_raw)(const as_sound_bank*, const char*, size_t*)       = as_sound_bank_read_raw;
    bool           (*fn_sb_ld)(const as_sound_bank*, const char*, as_sound*)      = as_sound_bank_load;

    bool        (*fn_mus)(const uint8_t*, size_t, const char*, uint8_t*) = as_mus_decrypt;
    bool        (*fn_s_ogg)(const uint8_t*, size_t, as_sound*)           = as_sound_decode_ogg;
    bool        (*fn_s_mus)(const uint8_t*, size_t, const char*, as_sound*) = as_sound_decode_mus;
    bool        (*fn_s_fl)(const char*, as_sound*)                       = as_sound_load_file;
    void        (*fn_s_ds)(as_sound*)                                    = as_sound_destroy;

    as_audio_stream* (*fn_st_fl)(const char*)                            = as_stream_open_file;
    as_audio_stream* (*fn_st_mm)(const uint8_t*, size_t)                 = as_stream_open_memory;
    as_audio_stream* (*fn_st_bk)(const as_sound_bank*, const char*)      = as_stream_open_bank;
    void             (*fn_st_cl)(as_audio_stream*)                       = as_stream_close;
    void             (*fn_st_in)(const as_audio_stream*, as_stream_info*) = as_stream_info_get;
    uint32_t         (*fn_st_rd)(as_audio_stream*, float*, uint32_t)     = as_stream_read_frames;
    bool             (*fn_st_rw)(as_audio_stream*)                       = as_stream_rewind;

    bool        (*fn_f_bd)(const as_image*, const char*, size_t, as_font*) = as_font_build;
    bool        (*fn_f_ld)(const as_archive*, as_font*)                  = as_font_load_archive;
    int32_t     (*fn_f_fg)(const as_font*, uint32_t)                     = as_font_find_glyph;
    int32_t     (*fn_f_ms)(const as_font*, const char*)                  = as_font_measure_text;

    bool        (*fn_l_ps)(const char*, size_t, as_lines*)               = as_lines_parse;
    bool        (*fn_l_ld)(const as_archive*, const char*, as_lines*)    = as_lines_load_archive;
    void        (*fn_l_ds)(as_lines*)                                    = as_lines_destroy;

    as_lang*    (*fn_lg_cr)(void)                                        = as_lang_create;
    bool        (*fn_lg_ps)(as_lang*, const char*, size_t)               = as_lang_parse;
    bool        (*fn_lg_ld)(as_lang*, const as_archive*, const char*)    = as_lang_load_archive;
    const char* (*fn_lg_gt)(const as_lang*, const char*)                 = as_lang_get;
    size_t      (*fn_lg_cn)(const as_lang*)                              = as_lang_count;
    void        (*fn_lg_ds)(as_lang*)                                    = as_lang_destroy;

    as_fx_state* (*fn_fx_cr)(const as_image*, const as_image*, int32_t)  = as_fx_create;
    void         (*fn_fx_ds)(as_fx_state*)                               = as_fx_destroy;
    void         (*fn_fx_st)(as_fx_state*, float, float, bool)           = as_fx_step;
    bool         (*fn_fx_gf)(const as_fx_state*, as_fx_kind, as_fx_frame*) = as_fx_get_frame;
    bool         (*fn_fx_bl)(const as_fx_state*, as_fx_kind, as_image*)  = as_fx_blit_to_image;

    if (!fn_err || !fn_rel || !fn_inf_raw || !fn_inf_z ||
        !fn_arc_open || !fn_arc_mem || !fn_arc_close || !fn_arc_ov || !fn_arc_ovm ||
        !fn_arc_has || !fn_arc_cnt || !fn_arc_nam || !fn_arc_rd ||
        !fn_img_png || !fn_img_fl || !fn_img_ar || !fn_img_cr || !fn_img_ds || !fn_cmap ||
        !fn_sb_op || !fn_sb_idx || !fn_sb_cl || !fn_sb_has || !fn_sb_cnt || !fn_sb_nam ||
        !fn_sb_res || !fn_sb_raw || !fn_sb_ld ||
        !fn_mus || !fn_s_ogg || !fn_s_mus || !fn_s_fl || !fn_s_ds ||
        !fn_st_fl || !fn_st_mm || !fn_st_bk || !fn_st_cl || !fn_st_in || !fn_st_rd || !fn_st_rw ||
        !fn_f_bd || !fn_f_ld || !fn_f_fg || !fn_f_ms ||
        !fn_l_ps || !fn_l_ld || !fn_l_ds ||
        !fn_lg_cr || !fn_lg_ps || !fn_lg_ld || !fn_lg_gt || !fn_lg_cn || !fn_lg_ds ||
        !fn_fx_cr || !fn_fx_ds || !fn_fx_st || !fn_fx_gf || !fn_fx_bl) {
        return 1;
    }

    /* Exercise null-safety across C ABI */
    if (as_archive_count(NULL) != 0) return 2;
    if (as_archive_has(NULL, "terrain.png")) return 3;
    if (as_archive_open(NULL) != NULL) return 4;
    if (as_last_error()[0] == '\0') return 5;
    if (as_sound_bank_count(NULL) != 0) return 6;
    if (as_lang_count(NULL) != 0) return 7;
    if (as_font_find_glyph(NULL, 'A') != -1) return 8;
    as_release_bytes(NULL);
    as_image_destroy(NULL);
    as_sound_destroy(NULL);
    as_lines_destroy(NULL);
    as_stream_close(NULL);
    as_fx_destroy(NULL);
    return 0;
}
