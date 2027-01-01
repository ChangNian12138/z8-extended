/* SPDX-License-Identifier: GPL-3.0-only */
/* Keep the person that was chosen when AF was pressed.
 *
 * The camera's own tracker mixes up people who come close to each other: the
 * number stays, the boxes under it belong to somebody else. Here everybody in
 * the picture is followed by position, size, torso geometry, and session-only
 * 64-D Q7 clothing memory (e5-R10) before the tracker sees the boxes, so a
 * neighbour keeps his own boxes and crossing swaps can be reclaimed cleanly.
 * Integers only. */
#ifndef Z8_PEOPLE_KEEP_H
#define Z8_PEOPLE_KEEP_H

#include <stdint.h>

enum {
    KEEP_TRACKS     = 16,
    KEEP_HEADS      = 24,
    KEEP_HITS       = 10,
    KEEP_GROUPS     = 26,
    KEEP_BODY_DIM   = 64,
    KEEP_BODY_SLOTS = 5
};
enum keep_part { KEEP_FACE, KEEP_TORSO, KEEP_HEAD, KEEP_PARTS };
enum { KEEP_NO_OPINION = -1, KEEP_NOBODY = -2 };

struct keep_hit { int32_t x, y, w, h, score; };
struct keep_hits { struct keep_hit hit[KEEP_PARTS][KEEP_HITS]; uint8_t n[KEEP_PARTS]; };
struct keep_group { int32_t gid; uint8_t live[KEEP_PARTS]; struct keep_hit part[KEEP_PARTS]; };

struct keep_head { int32_t x, y, z, score; int8_t part[KEEP_PARTS]; };

/* Session-only 64-D Q7 clothing memory slot separating immutable pre-crossing
 * anchor_q7 from rolling 2-sample live_q7 ring (e5-R10). Never persisted. */
struct keep_body_slot {
    uint32_t live_ms[2];
    uint32_t last_ms;
    uint16_t anchor_n;
    uint8_t  live_n;
    uint8_t  in_use;
    int8_t   anchor_q7[KEEP_BODY_DIM];
    int8_t   live_q7[2][KEEP_BODY_DIM];
};

struct keep_track {
    int32_t  x, y, z, vx, vy, px, py, last_x, last_y;
    int32_t  torso_of[4], torso[4];
    int32_t  anchor_z;
    uint32_t number, look, ms, born_ms, torso_ms;
    uint16_t seen, torso_seen;
    uint8_t  on, beside, weak, knows_torso;
    int8_t   head;
    int8_t   body_slot;
    uint8_t  conf, freeze, risk, same, certain;
};

struct keep_body_obs {
    int32_t  x, y, z;
    uint32_t ms;
    uint8_t  valid;
    int8_t   emb_q7[KEEP_BODY_DIM];
};

struct keep_state {
    struct keep_track track[KEEP_TRACKS];
    struct keep_head head[KEEP_HEADS];
    struct keep_hits hits;
    struct keep_body_slot body_pool[KEEP_BODY_SLOTS];
    struct keep_body_obs body_obs[3];
    int32_t first_x, first_y, first_z;
    uint32_t look, ms, before_ms, numbers, tries, unseen;
    int16_t cost[KEEP_HEADS][KEEP_HEADS];
    int32_t u[KEEP_HEADS + 1], v[KEEP_HEADS + 1], least[KEEP_HEADS + 1];
    uint8_t row[KEEP_HEADS + 1], way[KEEP_HEADS + 1], used[KEEP_HEADS + 1];
    int8_t me;
    uint8_t heads, starts, running;
    uint32_t swap_reclaims, late_cold_blocks, cross_reads;
};

/* Boxes are centre and size, in pixels of a picture that is `width` wide. */
void z8_keep_forget(struct keep_state *s);
void z8_keep_start(struct keep_state *s, int32_t x, int32_t y, int32_t size, int32_t width);
/* Feed a fresh session-only 64-D Q7 BODYNP crop observation in picture coordinates. */
void z8_keep_feed_body(struct keep_state *s, int32_t x, int32_t y, int32_t w, int32_t h,
                       const int8_t emb_q7[KEEP_BODY_DIM], int32_t width, uint32_t ms);
/* A new detector result. Returns the parts of the chosen person as a bit per part, with their index in `at`. */
uint32_t z8_keep_look(struct keep_state *s, const struct keep_hits *hits, int32_t width, uint32_t ms, int8_t at[KEEP_PARTS]);
/* The number to use instead of `gid`, KEEP_NO_OPINION, or KEEP_NOBODY while the person is hidden and `gid` is somebody else. */
int32_t z8_keep_choose(struct keep_state *s, const struct keep_group *groups, uint32_t n, int32_t gid, int32_t width);

#endif
