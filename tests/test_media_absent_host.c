/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <string.h>
#include "filmsim_runtime.h"
#include "sq_engine.h"
#include "z8_p0_dcf_cap.h"

#define Z8_MEDIA_HOST_TEST 1
#define LIVE_EXT_SEC
#define LOAD(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
typedef struct {
    uint64_t dcf_last_act_us, dcf_open_mask;
} DcfState;
static DcfState observer;
static DcfState *dcf_state(void) { return &observer; }
static uint64_t clock_us = 1;
static uint64_t now_us(void) { return clock_us; }
Z8P0DcfCapMbox z8_p0_dcf_cap_host_mbox;
#include "../core/runtime/media/dcf_observer.inc"

static unsigned suspends, resumes, stops, changes;
int v71r7_layer0_pool_suspend(void) { ++suspends; return 2; }
void v71r7_layer0_pool_resume(void) { ++resumes; }
void v71r7_layer0_lifecycle_stop(void) { ++stops; }
void v71r7_photo_menu_on_card_change(void) { ++changes; }

static void check_dcf(void)
{
    /* Simulate a dual-card burst while the capture engine is absent. */
    uint32_t file[40] = {0};
    char *path = (char *)file + 0x74;
    memcpy(path, "B:\\DCIM\\100NIKON\\DSC_0001.JPG", 30);
    file[0x94 / 4] = 29;
    file[0x28 / 4] = 5;
    file[12 / 4] = 0x1001d; /* card B, slot 29 */
    assert(!live_dcf_burst_active(0, 1500));
    live_dcf_note_open(&observer, file);
    assert(observer.dcf_open_mask == (UINT64_C(1) << 59));
    assert(live_dcf_burst_active(1600000, 1500));
    assert(!live_dcf_burst_active(8000001, 1500));

    Z8P0DcfCapMbox *dc = &z8_p0_dcf_cap_host_mbox;
    dc->c0.magic = Z8_P0_DCF_CAP_MAGIC;
    dc->c0.arm_active = 1;
    dc->c0.arm_seq = 9;
    p0_dcf_cap_on_open(file);
    assert(dc->dcf.open_req_seq == 9 && dc->dcf.open_file_id == 5);
    p0_dcf_cap_on_event(5);
    p0_dcf_cap_on_finalize(file, 1000000);
    p0_dcf_cap_on_close(dc->dcf.open_desc + 1);
    assert(!dc->dcf.closed_req_seq);
    p0_dcf_cap_on_close(dc->dcf.open_desc);
    p0_dcf_cap_on_close(dc->dcf.open_desc);
    assert(dc->dcf.closed_req_seq == 9 && dc->dcf.total_closed == 1);
    path[24] = '2';
    p0_dcf_cap_on_open(file);
    assert(dc->dcf.burst_extra_cnt == 1 && dc->dcf.path[24] == '1');

    clock_us = 2000001;
    live_dcf_note_close(&observer, dc->dcf.open_desc);
    assert(observer.dcf_open_mask == 0);
    assert(live_dcf_burst_active(3500000, 1500));
    assert(!live_dcf_burst_active(3500001, 1500));
}

int main(void)
{
    check_dcf();
    ExtSqCfg cfg;
    memset(&cfg, 0xff, sizeof(cfg));
    ext_sq_cfg_default(&cfg);
    assert(!cfg.master_on && !z8_sq_is_enabled() && !z8_sq_osd_status());
    z8_sq_runtime_set_master(1);
    assert(!z8_sq_is_enabled() && !z8_sq_g2_btn_info(1));

    uint32_t bytes = 42;
    assert(filmsim_runtime_service_call(0, NULL, 0, NULL, &bytes) == -3 && !bytes);
    assert(!filmsim_runtime_async_is_busy() && !filmsim_runtime_live_is_busy());
    assert(filmsim_runtime_live_mode() == FILMSIM_LIVE_MODE_OFF);
    assert(filmsim_runtime_live_begin_submit_nv12(4, 4, NULL, NULL, NULL, NULL) == -1);
    assert(!filmsim_runtime_live_acquire_nv12(NULL, NULL, NULL, NULL, NULL, NULL));
    assert(filmsim_runtime_pool_suspend() == 0x20);
    filmsim_runtime_pool_resume();
    filmsim_runtime_playback_enter();
    filmsim_runtime_playback_exit();
    filmsim_runtime_on_stop();
    filmsim_runtime_on_card_change();
    assert(suspends == 2 && resumes == 2 && stops == 1 && changes == 1);
    return 0;
}
