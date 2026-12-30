/* SPDX-License-Identifier: GPL-3.0-only
 * Read-only entry table for z8_font (auto-placed in feature_zone).
 */
#include "z8_font.h"

#if defined(__ELF__) && defined(__aarch64__) && !defined(V71R7_HOST_TEST) && !defined(Z8_FONT_HOST_TEST)
__attribute__((section(".z8_font.entry"), used))
#endif
const z8_font_entry_table_t z8_font_entry_table = {
    .magic            = Z8_FONT_ENTRY_MAGIC,
    .version          = Z8_FONT_ENTRY_VERSION,
    .struct_size      = (uint32_t)sizeof(z8_font_entry_table_t),
    .scratch_bytes    = (uint32_t)sizeof(z8_font_scratch_t),
    .face_init        = z8_font_face_init,
    .chain_init       = z8_font_chain_init,
    .chain_add_face   = z8_font_chain_add_face,
    .chain_init_stock = z8_font_chain_init_stock,
    .get_metrics      = z8_font_get_metrics,
    .rasterize_a8     = z8_font_rasterize_a8,
    .measure_utf8     = z8_font_measure_utf8,
};
