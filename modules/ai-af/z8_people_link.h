/* SPDX-License-Identifier: GPL-3.0-only */
/* z8_people_keep.h on the camera: the boxes before the tracker, the number for the policy after it.
 * Both calls come from the same task, once per picture. */
#ifndef Z8_PEOPLE_LINK_H
#define Z8_PEOPLE_LINK_H

#include "z8_people_keep.h"
#include "z8_subject_select_abi.h"
#include "../face-priority/bodynp/z8_bodynp_abi.h"

#define Z8_PEOPLE_KEEP_VA UINT64_C(0xA11644000)
enum { Z8_PEOPLE_KEEP_BYTES = 0x2000, Z8_PEOPLE_KEEP_MAGIC = 0x3150454B };

struct z8_people_keep {
    uint32_t magic, result, answered;   /* the last detector result, the look that was answered */
    int32_t width, said, has;           /* has: the number that the policy took last */
    uint32_t refused, last_body_seq;    /* deduplicate async P0BD mailbox responses */
    struct keep_state s;
    struct keep_hits hits;
    struct keep_group group[KEEP_GROUPS];
};
_Static_assert(sizeof(struct z8_people_keep) <= Z8_PEOPLE_KEEP_BYTES, "people keep memory");

#if defined(Z8_SUBJ_POLICY_HOST_TEST) || defined(Z8_FACEPRIO_HOST_TEST)
extern struct z8_people_keep z8_people_host_keep;
extern uint32_t z8_people_host_ms;
void z8_people_set_host_body_mbox(const void *mb);
#endif

#ifdef Z8_NO_AI_AF                       /* built without the policy: nobody is held */
static inline void z8_people_hits(uintptr_t in) { (void)in; }
static inline void z8_people_forget(void) {}
static inline int32_t z8_people_number(const z8_subject_db_t *db) { (void)db; return KEEP_NO_OPINION; }
#else
/* `in` is the record that the tracker 0x40FEEDF4 gets. */
void z8_people_hits(uintptr_t in);
void z8_people_forget(void);
/* The number that carries the held person now, KEEP_NO_OPINION or KEEP_NOBODY. */
int32_t z8_people_number(const z8_subject_db_t *db);
/* What the policy decided: takes that person when nobody is held yet, lets go when it decided otherwise.
 * `offered`: the held person was in the list of the camera. `known`: a registered person, who always wins. 0 when that number sits on somebody else while he is hidden. */
int z8_people_decided(const z8_subject_db_t *db, int32_t gid, int offered, int known);
#endif

#endif
