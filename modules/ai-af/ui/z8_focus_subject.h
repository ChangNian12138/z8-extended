/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_FOCUS_SUBJECT_H
#define Z8_FOCUS_SUBJECT_H
#include "z8_output.h"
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

/* Value copy for the handoff from the CV commit to the GUI. The host owns
 * synchronization. No pointer into a CV bank survives the capture. */
typedef struct {
    ZfTarget target;
    uint32_t frame_id;
    int32_t generation_id, selected_part_cat;
    uint16_t source_width, source_height;
} ZfSubjectSample;

int zf_subject_capture(const z8_subject_db_t *db, uint16_t width, uint16_t height,
                       ZfSubjectSample *sample);

/* A head can remain primary while the firmware displays a child eye.
 * Supply the single native eye marker (centre X/Y, width, height) in
 * detector coordinates from the same immutable frame. Only the unique
 * primary group's linked children are eligible, even in a crowd. The
 * primary category is preserved. Reject ambiguous or unpaired markers. */
int zf_subject_capture_osd_eye(const z8_subject_db_t *db, uint16_t width, uint16_t height,
                               uint32_t frame, z8_rect16_t marker, ZfSubjectSample *sample);

/* The current GUI owner must independently confirm the selection and focus
 * state. On mismatch, emit removal damage only. Stage history until the
 * native transparent layer accepts the batch. */
int zf_subject_render(const ZfSubjectSample *sample, const ZfSubjectSelection *owner,
                      const ZpOutput *output, const ZfPlugin *plugin,
                      ZfHistory *history, ZpFrame *frame, ZfDamage *damage);
#endif
