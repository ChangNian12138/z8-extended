/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_FOCUS_SUBJECT_H
#define Z8_FOCUS_SUBJECT_H
#include "z8_focus.h"
#include "z8_subject_select_abi.h"

/* The host must confirm the displayed selection, CV image extent and focus
 * state for this sample. Leave valid clear when any field is unavailable. */
typedef struct {
    uint32_t frame_id;
    int32_t group_id, generation_id, selected_part_cat;
    uint16_t source_width, source_height;
    uint8_t state, valid;
} ZfSubjectSelection;

/* Optional C3.11 adapter. Supply an immutable, synchronized snapshot for the
 * entire call. Do not pass a live concurrent database or alias out with it.
 * On success use out->id as ZfView.selected_id. On failure out is cleared
 * and the host must leave the original subject drawing enabled. */
int zf_subject_primary(const z8_subject_db_t *db, const ZfSubjectSelection *selection,
                       ZfTarget *out);
#endif
