/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared input hooks. Keep the order of the original key handlers. */
#include <stdint.h>
#include "z8_bird_af.h"
#ifndef Z8_NO_SQ_VIDEO
#include "sq_engine.h"
#endif
#ifndef Z8_NO_FACE_PRIORITY
#include "fp_f2_ui.h"
#include "z8_ai_ui_abi.h"
#endif
#ifndef Z8_NO_FILMSIM_HDF
extern int filmsim_play_pressed(void);
#endif

#if !defined(Z8_NO_SQ_VIDEO) || !defined(Z8_NO_FACE_PRIORITY) || !defined(Z8_NO_FILMSIM_HDF) || defined(Z8_WITH_BIRD_AF)
void z8_input_key_decode(const uint8_t *raw_body, uint32_t *decoded_words)
{
    if (!raw_body || !decoded_words) return;
#ifdef Z8_WITH_BIRD_AF
    z8_bird_af_buttons(decoded_words);
#endif
#ifndef Z8_NO_FACE_PRIORITY
    z8_fp_on_key_decode(raw_body, decoded_words);
#endif
#ifndef Z8_NO_FILMSIM_HDF
    if (decoded_words[1] & 2u) (void)filmsim_play_pressed();
#endif
#ifndef Z8_NO_SQ_VIDEO
    sq_on_key_decode(raw_body, decoded_words);
#endif
}
#endif

#if !defined(Z8_NO_SQ_VIDEO) || !defined(Z8_NO_FACE_PRIORITY)
const uint8_t *z8_input_bmp_lookup(uint32_t bmp_id, uint32_t *size_out)
{
#ifndef Z8_NO_FACE_PRIORITY
    if (bmp_id == Z8_FP_F2_MENU_ICON_BMP) return fp_f2_lookup_icon(size_out);
#endif
#ifndef Z8_NO_SQ_VIDEO
    return sq_bmp_lookup(bmp_id, size_out);
#else
    return 0;
#endif
}
#endif
