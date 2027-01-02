/* SPDX-License-Identifier: GPL-3.0-only */
/* Standalone photo services with both Live capture and FilmSim absent. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "live_stream.h"
#include "z8_filmsim_pipeline.h"
#include "z8_zf_grain.h"
#include "z8_zf_grain_kernels.h"

#if !defined(Z8_NO_LIVE_PHOTO) || !defined(Z8_NO_FILMSIM_HDF) || !defined(Z8_PHOTO_PIPELINE)
#error "Use the standalone photo-service configuration"
#endif

typedef struct {
    struct live_ticket tickets[60];
    uint32_t ticket_lock, ticket_generation, ticket_active_cnt, ticket_drops, card_epoch;
    uint64_t dcf_last_act_us, dcf_open_mask;
} DcfState;

static DcfState state;
static DcfState *dcf_state(void) { return &state; }
static uint64_t now_us(void) { static uint64_t t; return ++t; }
#define LIVE_EXT_SEC
#define LOAD(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p,v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define rt_copy memcpy
#define FN(address,type) stock_##address
static uint32_t stock_0x4085b6d4(void *file, uint64_t size) { assert(file && size); return 17; }
static uint32_t stock_0x406bd954(uint32_t event, void *payload) { assert(event && payload); return 23; }
static int filmsim_runtime_async_is_busy(void) { return 1; }

static unsigned delivered[2];
static void filmsim_async_notify_dcf_closed(const char *path, uint64_t size, uint32_t epoch,
                                            uint32_t gen, uint32_t file_id)
{
    (void)file_id;
    assert(!state.ticket_lock && epoch == state.card_epoch);
    assert(path[0] == 'A' || path[0] == 'B');
    unsigned drive = path[0] - 'A';
    assert(gen == drive + 1 && size == 123456 + drive);
    ++delivered[drive];
}

#include "../core/runtime/media/dcf_observer.inc"
#include "../core/runtime/media/dcf_tickets.inc"

static void check_photo_tickets(void)
{
    uint32_t file[40] = {0}, id = 5;
    char *path = (char *)file + 0x74;
    memcpy(path, "A:\\DCIM\\100NIKON\\DSC_0001.NEF", 30);
    file[0x94 / 4] = 29;
    file[0x28 / 4] = id;
    live_ticket_open(&state, file);
    memcpy(path + 26, "HIF", 3);
    live_ticket_open(&state, file);
    assert(!state.ticket_generation);

    /* The two native descriptors have the same file ID. Card A closes
     * before the event, card B after. Neither event order can double-submit. */
    memcpy(path + 26, "JPG", 3);
    for (unsigned drive = 0; drive < 2; ++drive) {
        path[0] = 'A' + drive;
        file[3] = (drive << 16) | 29;
        live_dcf_note_open(&state, file);
        live_ticket_open(&state, file);
        assert(live_finalize_wrap(file, 123456 + drive) == 17);
    }
    assert(state.ticket_active_cnt == 2 && live_dcf_burst_active(0, 1500));
    live_closed_notify(state.tickets[0].descriptor);
    assert(live_event_wrap(0x04180002, &id) == 23);
    assert(live_event_wrap(0x04180002, &id) == 23);
    live_closed_notify(state.tickets[1].descriptor);
    live_closed_notify(state.tickets[1].descriptor);
    assert(delivered[0] == 1 && delivered[1] == 1);
    assert(!state.ticket_active_cnt && !state.dcf_open_mask && !state.ticket_drops);

    /* Never apply the previous card's pending close to a reused descriptor. */
    live_ticket_open(&state, file);
    assert(live_finalize_wrap(file, 999) == 17);
    assert(live_event_wrap(0x04180002, &id) == 23);
    ++state.card_epoch;
    live_ticket_open(&state, file);
    assert(state.ticket_active_cnt == 1 && state.ticket_generation == 4);
    assert(delivered[0] == 1 && delivered[1] == 1);
}

static void check_stale_config(void)
{
    uint32_t stages = UINT32_MAX;
    z8_filmsim_job job = {.abi = Z8_FILMSIM_PIPELINE_ABI, .stages_applied_out = &stages};
    z8_filmsim_cfg_default(&job.cfg);
    job.cfg.film_style = Z8_STYLE_NIKON_ZF;
    job.cfg.zf_intensity = 3;
    job.cfg.hdf_level = Z8_HDF_STRONG;
    z8_filmsim_cfg_finalize(&job.cfg, 1);
    assert(z8_filmsim_cfg_validate(&job.cfg));
    assert(!z8_filmsim_cfg_needs_hdf(&job.cfg) && !z8_filmsim_cfg_needs_grain(&job.cfg));
    assert(z8_filmsim_apply_group(&job, NULL, 0) == Z8_FS_BYPASS && !stages);
}

int main(void)
{
    check_photo_tickets();
    check_stale_config();
    uint8_t src[159], dst[160];
    for (unsigned i = 0; i < sizeof(src); ++i) src[i] = i;
    memset(dst, 0, sizeof(dst));
    zf_grain_copy_u8_fast(dst + 1, src, sizeof(src));
    assert(!memcmp(dst + 1, src, sizeof(src)));
    zf_grain_copy_u8_nontemporal(dst, src, sizeof(src));
    assert(!memcmp(dst, src, sizeof(src)));
    assert(z8_zf_grain_crc32_update(0, "123456789", 9) == 0xcbf43926);
    return 0;
}
