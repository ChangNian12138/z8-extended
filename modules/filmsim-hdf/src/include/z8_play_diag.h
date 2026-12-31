/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_PLAY_DIAG_H
#define Z8_PLAY_DIAG_H

#include <stddef.h>
#include <stdint.h>
#include "z8_af_photo_layout.h"

#define Z8_PLAY_DIAG_VA            UINT64_C(0x0A1171D600)
#define Z8_PLAY_DIAG_MAGIC         UINT32_C(0x31474450) /* 'PDG1' */
#define Z8_PLAY_DIAG_VERSION       2u
#define Z8_PLAY_DIAG_PLAY_SLOTS    8u
#define Z8_PLAY_DIAG_PHOTO_SLOTS   12u

enum {
    Z8_PDG_PLAY_NONE          = 0u,
    Z8_PDG_PLAY_ACCEPT        = 1u,
    Z8_PDG_PLAY_REJECT_BUSY   = 2u,
    Z8_PDG_PLAY_REJECT_SETTLE = 3u,
    Z8_PDG_PLAY_REJECT_HDA    = 4u,
    Z8_PDG_PLAY_EARLY_VIEW    = 5u,
    Z8_PDG_PLAY_PENDING       = 6u,
    Z8_PDG_PLAY_REAL_PB       = 7u,
    Z8_PDG_PLAY_NO_CTX        = 8u,
    Z8_PDG_PLAY_ENTER_BEGIN   = 9u,
    Z8_PDG_PLAY_ENTER_DONE    = 10u,
    Z8_PDG_PLAY_ENTER_DUP     = 11u,
    Z8_PDG_PLAY_MARK          = 12u,
    Z8_PDG_PLAY_EXIT_ACCEPT   = 13u,
    Z8_PDG_PLAY_EXIT_DEFER    = 14u,
    Z8_PDG_PLAY_WAIT_TIMEOUT  = 15u,

    Z8_PDG_PHOTO_RESIZE_ENTER     = 0x10u,
    Z8_PDG_PHOTO_RESIZE_EXIT      = 0x11u,
    Z8_PDG_PHOTO_SLOT_WAIT_ENTER  = 0x12u,
    Z8_PDG_PHOTO_SLOT_WAIT_EXIT   = 0x13u,
    Z8_PDG_PHOTO_SLOT_WAIT_SKIP   = 0x14u,
    Z8_PDG_PHOTO_THUMB_WAIT_ENTER = 0x15u,
    Z8_PDG_PHOTO_THUMB_WAIT_EXIT  = 0x16u,
    Z8_PDG_PHOTO_CLEANUP_ENTER    = 0x17u,
    Z8_PDG_PHOTO_CLEANUP_EXIT     = 0x18u
};

typedef struct {
    uint32_t t_us;
    uint32_t kind;
    uint32_t arg0;
    uint32_t arg1;
    uint32_t arg2;
} Z8PlayDiagEntry;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t struct_bytes;
    uint32_t play_head;
    uint32_t photo_head;

    uint32_t play_press;
    uint32_t play_accept;
    uint32_t play_busy;
    uint32_t play_settle;
    uint32_t play_hda;
    uint32_t play_early;
    uint32_t play_pending;
    uint32_t play_last_age_us;
    uint32_t play_last_view_gate;
    uint32_t play_last_nextseq;
    uint32_t play_last_phases;
    uint32_t play_last_active;
    uint32_t play_last_cleanup;

    uint32_t photo_resize;
    uint32_t photo_cleanup;
    uint32_t slot_wait;
    uint32_t slot_timeout;
    uint32_t slot_last_wait_us;
    uint32_t slot_max_wait_us;
    uint32_t slot_last_phases;
    uint32_t slot_last_skip;

    uint32_t last_play_kind;
    uint32_t last_photo_kind;

    Z8PlayDiagEntry play[Z8_PLAY_DIAG_PLAY_SLOTS];
    Z8PlayDiagEntry photo[Z8_PLAY_DIAG_PHOTO_SLOTS];
} Z8PlayDiag;

_Static_assert(sizeof(Z8PlayDiagEntry) == 20u, "PDG1 entry ABI");
_Static_assert(sizeof(Z8PlayDiag) == 512u, "PDG1 must fit D600..D7FF");
_Static_assert((Z8_PLAY_DIAG_VA & 3u) == 0u, "PDG1 alignment");

struct z8_native_filmsim_photo;

#if defined(FILMSIM_HOST_TEST) || defined(V71R7_HOST_TEST)
static inline uint32_t z8_play_diag_phases8(struct z8_native_filmsim_photo **slots)
{
    (void)slots;
    return 0u;
}
static inline uint32_t z8_play_diag_state4(struct z8_native_filmsim_photo **slots)
{
    (void)slots;
    return 0u;
}
static inline void z8_play_diag_photo(uint32_t kind, uint32_t arg0,
                                      uint32_t arg1, uint32_t arg2)
{
    (void)kind; (void)arg0; (void)arg1; (void)arg2;
}
static inline void z8_play_diag_slot_begin(struct z8_native_filmsim_photo **slots,
                                           uint32_t seq, uint32_t phases, uint32_t flags)
{
    (void)slots; (void)seq; (void)phases; (void)flags;
}
static inline void z8_play_diag_slot_end(struct z8_native_filmsim_photo **slots,
                                         struct z8_native_filmsim_photo *chosen,
                                         uint32_t wait_us, uint32_t skip_why)
{
    (void)slots; (void)chosen; (void)wait_us; (void)skip_why;
}
#else
uint32_t z8_play_diag_phases8(struct z8_native_filmsim_photo **slots);
uint32_t z8_play_diag_state4(struct z8_native_filmsim_photo **slots);
void z8_play_diag_photo(uint32_t kind, uint32_t arg0, uint32_t arg1, uint32_t arg2);
void z8_play_diag_slot_begin(struct z8_native_filmsim_photo **slots,
                             uint32_t seq, uint32_t phases, uint32_t flags);
void z8_play_diag_slot_end(struct z8_native_filmsim_photo **slots,
                           struct z8_native_filmsim_photo *chosen,
                           uint32_t wait_us, uint32_t skip_why);
#endif

#if defined(FILMSIM_HOST_TEST) || defined(V71R7_HOST_TEST)
__attribute__((weak)) Z8PlayDiag g_z8_play_diag_host;
static inline volatile Z8PlayDiag *z8_play_diag_telem(void)
{
    return &g_z8_play_diag_host;
}
#else
static inline volatile Z8PlayDiag *z8_play_diag_telem(void)
{
    return (volatile Z8PlayDiag *)(uintptr_t)Z8_PLAY_DIAG_VA;
}
#endif

static inline void z8_play_diag_touch(volatile Z8PlayDiag *p)
{
    if (!p) {
        return;
    }
    if (__atomic_load_n(&p->magic, __ATOMIC_ACQUIRE) == Z8_PLAY_DIAG_MAGIC) {
        return;
    }
    __atomic_store_n(&p->version, Z8_PLAY_DIAG_VERSION, __ATOMIC_RELAXED);
    __atomic_store_n(&p->struct_bytes, (uint32_t)sizeof(Z8PlayDiag), __ATOMIC_RELAXED);
    __atomic_store_n(&p->magic, Z8_PLAY_DIAG_MAGIC, __ATOMIC_RELEASE);
}

static inline uint32_t z8_play_diag_inc(volatile uint32_t *field)
{
    uint32_t v;
    if (!field) {
        return 0u;
    }
    v = __atomic_load_n(field, __ATOMIC_RELAXED) + 1u;
    __atomic_store_n(field, v, __ATOMIC_RELAXED);
    return v;
}

static inline void z8_play_diag_push(volatile Z8PlayDiag *p, int photo,
                                     uint32_t t_us, uint32_t kind,
                                     uint32_t arg0, uint32_t arg1, uint32_t arg2)
{
    if (!p) {
        return;
    }
    z8_play_diag_touch(p);
    if (photo) {
        uint32_t h = __atomic_load_n(&p->photo_head, __ATOMIC_RELAXED);
        volatile Z8PlayDiagEntry *e = &p->photo[h % Z8_PLAY_DIAG_PHOTO_SLOTS];
        e->t_us = t_us;
        e->kind = kind;
        e->arg0 = arg0;
        e->arg1 = arg1;
        e->arg2 = arg2;
        __atomic_store_n(&p->last_photo_kind, kind, __ATOMIC_RELAXED);
        __atomic_store_n(&p->photo_head, h + 1u, __ATOMIC_RELEASE);
    } else {
        uint32_t h = __atomic_load_n(&p->play_head, __ATOMIC_RELAXED);
        volatile Z8PlayDiagEntry *e = &p->play[h % Z8_PLAY_DIAG_PLAY_SLOTS];
        e->t_us = t_us;
        e->kind = kind;
        e->arg0 = arg0;
        e->arg1 = arg1;
        e->arg2 = arg2;
        __atomic_store_n(&p->last_play_kind, kind, __ATOMIC_RELAXED);
        __atomic_store_n(&p->play_head, h + 1u, __ATOMIC_RELEASE);
    }
}

#endif /* Z8_PLAY_DIAG_H */
