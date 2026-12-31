/* SPDX-License-Identifier: GPL-3.0-only
 * PDG1 PLAY/photo timeline helpers kept out of the tight .filmsim bank. */
#include "z8_play_diag.h"
#include "z8_native_filmsim_photo.h"
#include "filmsim_runtime.h"

#if !defined(FILMSIM_HOST_TEST) && !defined(V71R7_HOST_TEST)

#define Z8_PDG_SECT __attribute__((section(".r463_ext"), noinline, minsize))
#if FILMSIM_HDA_ENABLED
#define Z8_PDG_SLOT_WAIT_MS 1500u
#else
#define Z8_PDG_SLOT_WAIT_MS 8000u
#endif

static Z8_PDG_SECT
uint32_t z8_pdg_phases4(struct z8_native_filmsim_photo **slots)
{
    uint32_t mask = 0u;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT && i < 4u; ++i) {
        uint32_t ph = slots[i] ? __atomic_load_n(&slots[i]->phase, __ATOMIC_ACQUIRE) : 0xFu;
        mask |= (ph & 0xFu) << (i * 4u);
    }
    return mask;
}

static Z8_PDG_SECT
uint32_t z8_pdg_bits4(struct z8_native_filmsim_photo **slots, int cleanup)
{
    uint32_t mask = 0u;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT && i < 4u; ++i) {
        uint32_t v = 0u;
        if (slots[i]) {
            v = cleanup
                    ? __atomic_load_n(&slots[i]->cleanup_active, __ATOMIC_ACQUIRE)
                    : __atomic_load_n(&slots[i]->active_engines, __ATOMIC_ACQUIRE);
        }
        if (v) {
            mask |= 1u << i;
        }
    }
    return mask;
}

Z8_PDG_SECT
uint32_t z8_play_diag_phases8(struct z8_native_filmsim_photo **slots)
{
    uint32_t mask = 0u;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        uint32_t ph = slots[i] ? __atomic_load_n(&slots[i]->phase, __ATOMIC_ACQUIRE) : 0xFFu;
        mask |= (ph & 0xFFu) << (i * 8u);
    }
    if (Z8_NFSP_SLOT_COUNT < 4u) {
        mask |= 0xFFu << (Z8_NFSP_SLOT_COUNT * 8u);
    }
    return mask;
}

Z8_PDG_SECT
uint32_t z8_play_diag_state4(struct z8_native_filmsim_photo **slots)
{
    return z8_pdg_phases4(slots) |
           (z8_pdg_bits4(slots, 0) << 16) |
           (z8_pdg_bits4(slots, 1) << 20);
}

Z8_PDG_SECT
void z8_play_diag_photo(uint32_t kind, uint32_t arg0, uint32_t arg1, uint32_t arg2)
{
    volatile Z8PlayDiag *d = z8_play_diag_telem();
    if (d) {
        z8_play_diag_push(d, 1, (uint32_t)filmsim_runtime_time_us(),
                          kind, arg0, arg1, arg2);
    }
}

Z8_PDG_SECT
void z8_play_diag_slot_begin(struct z8_native_filmsim_photo **slots,
                             uint32_t seq, uint32_t phases, uint32_t flags)
{
    (void)slots;
    volatile Z8PlayDiag *d = z8_play_diag_telem();
    if (d) {
        (void)z8_play_diag_inc(&d->slot_wait);
        __atomic_store_n(&d->slot_last_phases, phases, __ATOMIC_RELAXED);
    }
    z8_play_diag_photo(Z8_PDG_PHOTO_SLOT_WAIT_ENTER, seq, phases,
                       flags | ((uint32_t)(Z8_PDG_SLOT_WAIT_MS & 0xFFFFu) << 16));
}

Z8_PDG_SECT
void z8_play_diag_slot_end(struct z8_native_filmsim_photo **slots,
                           struct z8_native_filmsim_photo *chosen,
                           uint32_t wait_us, uint32_t skip_why)
{
    uint32_t end_phases = z8_play_diag_phases8(slots);
    volatile Z8PlayDiag *d = z8_play_diag_telem();
    if (d) {
        __atomic_store_n(&d->slot_last_phases, end_phases, __ATOMIC_RELAXED);
        __atomic_store_n(&d->slot_last_wait_us, wait_us, __ATOMIC_RELAXED);
        uint32_t max_wait = __atomic_load_n(&d->slot_max_wait_us, __ATOMIC_RELAXED);
        if (wait_us > max_wait) {
            __atomic_store_n(&d->slot_max_wait_us, wait_us, __ATOMIC_RELAXED);
        }
    }
    if (chosen) {
        unsigned chosen_idx = 0u;
        for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
            if (slots[i] == chosen) {
                chosen_idx = i;
                break;
            }
        }
        z8_play_diag_photo(Z8_PDG_PHOTO_SLOT_WAIT_EXIT, chosen_idx, wait_us, end_phases);
    } else {
        if (d) {
            __atomic_store_n(&d->slot_last_skip, skip_why, __ATOMIC_RELAXED);
            if (skip_why == 2u) {
                (void)z8_play_diag_inc(&d->slot_timeout);
            }
        }
        z8_play_diag_photo(Z8_PDG_PHOTO_SLOT_WAIT_SKIP, skip_why, wait_us, end_phases);
    }
}

#endif
