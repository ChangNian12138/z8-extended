/* SPDX-License-Identifier: GPL-3.0-only
 * Optional same-frame eye profile, RFC v0.2 split draft, source revision 2.
 * Trusted, build-time callbacks only. No wire ABI or ZSP code loading.
 * Recompile all users. Never cast the earlier pick() function pointer.
 */
#ifndef E7_AF_STRATEGY_V0_H
#define E7_AF_STRATEGY_V0_H
#include <stdint.h>

#define E7_AF_API_V0 0u
#define E7_AF_REVISION 2u
#define E7_AF_MAX_CANDIDATES 32u
#define E7_AF_MAX_INPUTS 4u
#define E7_AF_NO_INDEX UINT16_MAX
#define E7_AF_NO_PARENT UINT8_MAX

enum { E7_AF_OK = 0, E7_AF_PASS = 1, E7_AF_FAULT = -1 };
enum {
    E7_AF_SCORE = 1u, E7_AF_PICK = 2u, E7_AF_ROI = 4u, E7_AF_INPUT = 8u,
    E7_AF_PAIR = 16u, E7_AF_PARENT = 32u, E7_AF_EYE_ADMISSION = 64u,
    E7_AF_TWO_BANKS = 128u, E7_AF_DETECT_CROP = 256u /* reserved here. Use E7_CROP on the event adapter. */
};
#define E7_AF_SUPPORTED_MASK 255u
enum { E7_AF_PREV_EYE = 1, E7_AF_NEXT_EYE = 2, E7_AF_CANCEL = 3 };
enum { E7_PART_FACE, E7_PART_HEAD, E7_PART_EYE_LEFT, E7_PART_EYE_RIGHT,
       E7_PART_BODY_ALT, E7_PART_BODY };
enum { E7_SIDE_UNKNOWN, E7_SIDE_LEFT, E7_SIDE_RIGHT };
enum { E7_STOP_SWITCH, E7_STOP_BYPASS, E7_STOP_MEDIA, E7_STOP_FAULT, E7_STOP_SHUTDOWN };

/* Half-open endpoints on the same image plane, 0..65535. */
typedef struct { uint16_t x0, y0, x1, y1; } E7Box;
typedef struct {
    E7Box box;
    uint32_t track_id;       /* 0 if unknown */
    uint16_t score;
    uint8_t bank, head;      /* source tags, never parent indices */
    uint8_t part, eye_side;
    uint8_t parent_index;    /* same-frame HEAD or E7_AF_NO_PARENT, never default to 0 */
    uint8_t flags;           /* zero in revision 2 */
} E7Candidate;

typedef struct {
    uint32_t epoch, subject_id, header_crc, parameter_crc;
    uint32_t enabled;        /* negotiated capabilities */
    uint16_t model;
    uint8_t scene, style, options;
    int8_t source[6];        /* destination -> source, -1 disables */
    uint8_t min_eye_px;      /* effective min(width,height) in each detector input, 0 = stock */
} E7Session;

typedef struct {
    uint32_t epoch, frame_id;
    uint64_t timestamp_us;
    uint16_t count, default_index;
    uint16_t width, height;  /* common image plane before any Port crop */
    const E7Candidate *candidates;
} E7Frame;

typedef struct {
    uint32_t epoch, sequence;
    uint16_t action, reserved;
} E7Input;

typedef struct {
    uint16_t score[E7_AF_MAX_CANDIDATES];
    uint32_t keep;           /* bit i admits candidate i */
} E7Ranking;

typedef struct {
    uint16_t primary;        /* E7_AF_NO_INDEX means no selection */
    uint16_t secondary;      /* optional same-subject eye, never a second focus command */
} E7Pick;

typedef struct {
    uint32_t api, bytes, capabilities, context_bytes;
    uint32_t revision, required;  /* required subset of capabilities */
    uint8_t requested_min_eye_px; /* 0 for stock, negotiated before candidate filtering */
    uint8_t reserved[3];
    int32_t (*on_activate)(void *ctx, const E7Session *session);
    void (*on_deactivate)(void *ctx, uint32_t reason);
    /* Borrowed snapshots. All frame results and context changes are provisional. */
    int32_t (*on_input)(void *ctx, const E7Input *event);
    int32_t (*on_frame)(void *ctx, const E7Frame *frame);
    int32_t (*score)(void *ctx, const E7Frame *frame, E7Ranking *rank);
    int32_t (*pick)(void *ctx, const E7Frame *frame, const E7Ranking *rank,
                    E7Pick *out);
    int32_t (*roi)(void *ctx, const E7Frame *frame, uint16_t primary, E7Box *box);
} E7AfStrategyV0;

_Static_assert(sizeof(E7Box)==8 && sizeof(E7Candidate)==20, "candidate layout");
_Static_assert(sizeof(E7Session)==32 && sizeof(E7Input)==12, "session and input");
_Static_assert(sizeof(E7Pick)==4 && sizeof(E7Ranking)==68, "pick and ranking");
#endif
