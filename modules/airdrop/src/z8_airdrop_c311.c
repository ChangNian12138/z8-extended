/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Nikon Z8 C3.11 Platform Binding, Dual-Screen engine1548 YYUV+Alpha Canvas,
 * and Feature-Zone Lifecycle Adapter for AirDrop (z8_airdrop_c311.c).
 *
 * Pure freestanding scalar C11:
 *   - Zero .data, zero .ai_ext, zero FP/NEON instructions (-mgeneral-regs-only)
 *   - Zero custom DRAM or ROM bank literals (only stock Nikon Z8 C3.11 symbols)
 *   - Supports both Z8 Rear LCD (0x15484000, 1024x682) and Z8 EVF (0x15480000, 1280x960)
 */
#include <stdint.h>
#include <stddef.h>
#include "z8_features.h"
#include "z8_airdrop_ui.h"

/* Assembly trampoline gate: 0 = Off (stock), 1 = On (HW). Simulation is host-only. */
uint32_t z8_ad_gate;
static uint32_t g_ad_bound_epoch;
static uint32_t g_ad_shape;

/* ---- Low-level volatile memory & stock function call helpers ---- */

static inline uint8_t  c311_ld8(uint64_t a)  { return *(const volatile uint8_t  *)(uintptr_t)a; }
static inline uint16_t c311_ld16(uint64_t a) { return *(const volatile uint16_t *)(uintptr_t)a; }
static inline uint32_t c311_ld32(uint64_t a) { return *(const volatile uint32_t *)(uintptr_t)a; }
static inline uint64_t c311_ld64(uint64_t a) { return *(const volatile uint64_t *)(uintptr_t)a; }

#define C311_FN(va, ret_t, ...) ((ret_t (*)(__VA_ARGS__))(uintptr_t)UINT64_C(va))
#define C311_OG_PARAMS uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t

/* Verified stock Nikon Z8 C3.11 DRAM / ROM / MMIO addresses */
#define C311_OSD_RAM_LO            UINT64_C(0xa00000000)
#define C311_OSD_RAM_HI            UINT64_C(0xa40000000)
#define C311_DMA_RAM_HI            UINT64_C(0xa80000000)

#define C311_SLEEP_INHIBIT_VA      UINT64_C(0xa02f20e68)
#define C311_LINUX_CH0_READY_VA    UINT64_C(0xa02e920c4)
#define C311_LINUX_SHM_POOL_BASE   UINT64_C(0xa0f000000)
#define C311_LINUX_SHM_POOL_BYTES  0x7ff000u
#define C311_LINUX_CH0_MSG_CTX     UINT64_C(0xa02e93218)
#define C311_LINUX_CH0_TX_RING_PTR UINT64_C(0xa02e91010)
#define C311_LINUX_CH0_NOTIFY_PTR  UINT64_C(0xa02e91018)

#define C311_BLE_RDY1_VA           UINT64_C(0xa04b259c0)
#define C311_BLE_RDY2_VA           UINT64_C(0xa04b259e4)
#define C311_BLE_RDY3_VA           UINT64_C(0xa04b259f8)
#define C311_BLE_ADV_STATE_VA      UINT64_C(0xa04b263a0)

#define C311_WM_MOD_ON_VA          UINT64_C(0xa031bc9a0)
#define C311_NMS_RUNNING_VA        UINT64_C(0xa031bc9ab)
#define C311_NAS_SRC_VA            UINT64_C(0x440cfb41)
#define C311_DSID_BD_ADDR          0x3b06u
#define C311_DSID_SDIO_CAL_PHASE   0x3b09u

#define C311_PB153_MRAP_VA         UINT64_C(0xa04616208)
#define C311_PB153_FS_VA           UINT64_C(0xa049c5218)
#define C311_OG_MEDIA_DETECT_VA    UINT64_C(0xa02f29020)
#define C311_OG_MEDIA_DCF_VA       UINT64_C(0xa04822d40)

#define C311_PB_APP_PTR_VA         UINT64_C(0xa032280c8)
#define C311_PB_APP_VA             UINT64_C(0xa0284a0e0)
#define C311_PB_APP_STATE_VA       UINT64_C(0xa0284a1b0)
#define C311_PB_VIEW_VA            UINT64_C(0xa033808dc)
#define C311_PB_DISPLAY_EVF_VA     UINT64_C(0xa03229eb0) /* u8: 0=Rear LCD (0x40398570->1), !=0=EVF (0x40398570->4) */
#define C311_PB_PAGES_VA           UINT64_C(0xa032b5160)
#define C311_PB_REC_VA             UINT64_C(0xa032cda00)

#define C311_MOVIE_REC_ACTIVE_VA   UINT64_C(0xa04613594)
#define C311_SEQ_BUSY_FLAGS_VA     UINT64_C(0xa03bc7500)
#define C311_SEQ_INFLIGHT_A_VA     UINT64_C(0xa03bc5fb4)
#define C311_SEQ_INFLIGHT_B_VA     UINT64_C(0xa03bc5fc0)

#define C311_MMIO_EVF_UNIT0        UINT64_C(0x15480000)
#define C311_MMIO_LCD_UNIT1        UINT64_C(0x15484000)

/* ---- Timer wake stub ---- */
static void c311_timer_wake_stub(void)
{
    __asm__ volatile("" ::: "memory");
}

/* ---- Cache & timer HAL callbacks ---- */

static uint64_t c311_now_us(void *ctx)
{
    (void)ctx;
    /* Must use cntpct_el0 / 24 to match Nikon Z8 C3.11's 0x40c06b88 OG_MEDIA_* journal clock */
    uint64_t cnt = 0;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(cnt));
    return cnt / 24ull;
}

static void c311_sleep_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    C311_FN(0x40d2d654, void, uint32_t)(ms);
}

static void c311_arm_ui_timer(void *ctx, uint32_t delay_ms)
{
    (void)ctx;
    C311_FN(0x403d7084, uint64_t, C311_OG_PARAMS)(
        0xcu, (uint64_t)delay_ms, (uint64_t)(uintptr_t)&c311_timer_wake_stub,
        0u, 0u, 0u, 0u, 0u);
}

static void *c311_alloc_general(void *ctx, uint32_t size)
{
    (void)ctx;
    return C311_FN(0x40d2c408, void *, uint32_t, uint32_t)(size, 0u);
}

static void c311_free_general(void *ctx, void *ptr)
{
    (void)ctx;
    if (ptr) {
        C311_FN(0x40d2c448, void, void *)(ptr);
    }
}

static void c311_dcache_clean(void *ctx, const void *addr, uint32_t len)
{
    (void)ctx;
    if (!addr || !len) return;
    uint64_t at = (uint64_t)(uintptr_t)addr & ~UINT64_C(63);
    uint64_t end = (uint64_t)(uintptr_t)addr + (uint64_t)len;
    for (; at < end; at += 64u) {
        __asm__ volatile("dc cvac, %0" :: "r"(at) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void c311_dcache_inval(void *ctx, void *addr, uint32_t len)
{
    (void)ctx;
    if (!addr || !len) return;
    uint64_t at = (uint64_t)(uintptr_t)addr & ~UINT64_C(63);
    uint64_t end = (uint64_t)(uintptr_t)addr + (uint64_t)len;
    for (; at < end; at += 64u) {
        __asm__ volatile("dc ivac, %0" :: "r"(at) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

/* ---- Playback page, record & media epoch probes ---- */

static int c311_pb_ram_ok(uint64_t p, uint32_t n)
{
    return p >= C311_OSD_RAM_LO && p < C311_OSD_RAM_HI - (uint64_t)n;
}

static uint64_t c311_pb_top_page(void)
{
    uint64_t head = c311_ld64(C311_PB_PAGES_VA);
    if (c311_ld32(C311_PB_VIEW_VA) != 0u || !c311_pb_ram_ok(head, 24u)) {
        return 0u;
    }
    uint32_t n = c311_ld32(head + 8u);
    uint32_t stride = c311_ld32(head);
    uint64_t base = c311_ld64(head + 16u);
    if (!n || stride < 8u || !c311_pb_ram_ok(base, 8u) ||
        (uint64_t)(n - 1u) > (C311_OSD_RAM_HI - 8u - base) / (uint64_t)stride) {
        return 0u;
    }
    uint64_t slot = base + (uint64_t)stride * (uint64_t)(n - 1u);
    uint64_t page = c311_ld64(slot);
    if (!c311_pb_ram_ok(page, 8u) ||
        c311_ld64(C311_PB_PAGES_VA) != head ||
        c311_ld32(head + 8u) != n) {
        return 0u;
    }
    return page;
}

static int c311_pb_is_still_page(uint64_t *out_page)
{
    if (c311_ld64(C311_PB_APP_PTR_VA) != C311_PB_APP_VA ||
        c311_ld32(C311_PB_APP_STATE_VA) != 1u) {
        return 0;
    }
    uint64_t page = c311_pb_top_page();
    if (!page || c311_ld16(page) != 3u) {
        return 0;
    }
    uint32_t id = c311_ld16(page + 2u);
    if (id < 0x552u || id > 0x563u) {
        return 0;
    }
    uint32_t kinds = c311_ld32(C311_PB_REC_VA + 12u);
    if ((kinds & Z8_AD_KIND_MOVIE_MASK) != 0u && c311_ld32(C311_PB_REC_VA + 0x58u) == 1u) {
        return 0;
    }
    if (out_page) *out_page = page;
    return 1;
}

static uint64_t c311_pb_rec_fp(void)
{
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    const uint64_t p = UINT64_C(0x100000001b3);
    h = (h ^ c311_ld32(C311_PB_REC_VA)) * p;
    h = (h ^ c311_ld32(C311_PB_REC_VA + 12u)) * p;
    for (uint32_t off = 0x14u; off < 0x34u; off += 4u) {
        h = (h ^ c311_ld32(C311_PB_REC_VA + off)) * p;
    }
    for (uint32_t off = 0x3cu; off < 0x50u; off += 4u) {
        h = (h ^ c311_ld32(C311_PB_REC_VA + off)) * p;
    }
    h = (h ^ c311_ld32(C311_PB_REC_VA + 0x750u)) * p;
    h = (h ^ c311_ld16(C311_PB_REC_VA + 0x1e10u)) * p;
    h = (h ^ c311_ld16(C311_PB_REC_VA + 0x1e12u)) * p;
    h = (h ^ c311_ld16(C311_PB_REC_VA + 0x1e14u)) * p;
    h = (h ^ c311_ld32(C311_PB_REC_VA + 0x1e78u)) * p;
    h = (h ^ c311_ld32(C311_PB_REC_VA + 0x1e94u)) * p;
    h = (h ^ c311_ld32(C311_PB_REC_VA + 0x1e98u)) * p;
    return h;
}

static void c311_request_ui_redraw(void *ctx)
{
    Z8AirDropSession *sess = (Z8AirDropSession *)ctx;
    /* A progress update repaints the same box. Opening, closing or changing the
     * box also needs the stock page, or the previous box would stay around it. */
    uint32_t shape = z8_airdrop_ui_shape(sess);
    int opened = shape && shape == g_ad_shape;
    g_ad_shape = shape;
    uint64_t page = 0u;
    if (!opened && c311_pb_is_still_page(&page) && page) {
        C311_FN(0x403db82c, void, uint64_t)(page);
    }
    C311_FN(0x403efed8, uint64_t, C311_OG_PARAMS)(
        opened ? 0u : UINT64_C(0x403efe74), 3u, 7u, 0u, 0u, 0u, 0u, 0u);
}

static uint32_t c311_is_recording_or_halfpress(void *ctx)
{
    (void)ctx;
    return (c311_ld32(C311_MOVIE_REC_ACTIVE_VA) != 0u ||
            (c311_ld32(C311_SEQ_BUSY_FLAGS_VA) & 16u) != 0u ||
            (int32_t)c311_ld32(C311_SEQ_INFLIGHT_A_VA) > 0 ||
            (int32_t)c311_ld32(C311_SEQ_INFLIGHT_B_VA) > 0) ? 1u : 0u;
}

static uint32_t c311_card_is_ok(void *ctx, uint32_t slot)
{
    (void)ctx;
    if (slot > 1u) return 0u;
    uint64_t p = C311_PB153_MRAP_VA + 4u * (uint64_t)slot;
    if (c311_ld32(p) != 1u || !c311_ld32(C311_PB153_FS_VA)) {
        return 0u;
    }
    uint32_t found = 0u;
    for (uint32_t i = 0u; i < 2u; ++i) {
        uint64_t v = C311_PB153_FS_VA + 0x38u + 0xc0u * (uint64_t)i;
        uint32_t want = ((uint32_t)'A' + slot) | ((uint32_t)':' << 8);
        if ((c311_ld32(v + 0x10u) & 0xffffffu) != want) {
            continue;
        }
        if (found || c311_ld8(v + 0x50u) != 1u) {
            return 0u;
        }
        found = 1u;
    }
    return (found && c311_ld32(p) == 1u) ? 1u : 0u;
}

static uint32_t c311_journal_clean(uint64_t base, uint32_t want_id, uint32_t ch,
                                   uint32_t slot, uint64_t since_us)
{
    if (c311_ld32(base) != want_id) return 0u;
    uint64_t grp = base + 8u + (uint64_t)ch * 168u;
    for (uint32_t i = 0u; i < 5u; ++i) {
        uint64_t e = grp + 8u + (uint64_t)i * 32u;
        if (c311_ld32(e) == 0u) continue;
        if (c311_ld32(e + 8u) != slot) continue;
        if (c311_ld64(e + 16u) >= since_us) return 0u;
    }
    return 1u;
}

static uint32_t c311_media_same_epoch(void *ctx, uint32_t slot, uint64_t epoch)
{
    if (!c311_card_is_ok(ctx, slot)) return 0u;
    if (!c311_journal_clean(C311_OG_MEDIA_DETECT_VA, 0x10u, 0u, slot, epoch)) return 0u;
    if (!c311_journal_clean(C311_OG_MEDIA_DCF_VA, 0x11u, 0xau, slot, epoch)) return 0u;
    if (!c311_journal_clean(C311_OG_MEDIA_DCF_VA, 0x11u, 0xcu, slot, epoch)) return 0u;
    return c311_card_is_ok(ctx, slot);
}

static uint32_t c311_get_active_display_target(void *ctx)
{
    (void)ctx;
    /* Stock 0x40398570 reads *(u8 *)0xa03229eb0: returns 1 for Rear LCD, 4 for EVF. */
    return C311_FN(0x40398570, uint32_t, void)() == 1u ? Z8_AD_TARGET_LCD : Z8_AD_TARGET_EVF;
}

static int c311_get_playback_item(void *ctx, Z8AdPbItem *out_item)
{
    (void)ctx;
    if (!out_item) return -1;
    for (uint32_t i = 0u; i < sizeof(*out_item); ++i) {
        ((uint8_t *)out_item)[i] = 0u;
    }
    if (!c311_pb_is_still_page(NULL)) {
        return -1;
    }
    uint32_t handle = c311_ld32(C311_PB_REC_VA);
    uint32_t valid  = c311_ld32(C311_PB_REC_VA + 0x58u);
    uint32_t kinds  = c311_ld32(C311_PB_REC_VA + 12u);
    if (!handle || (handle >> 31) || valid != 1u) {
        return -1;
    }
    out_item->handle      = handle;
    out_item->kinds       = kinds;
    out_item->view_active = 1u;
    out_item->fingerprint = c311_pb_rec_fp();

    char path_buf[64];
    for (uint32_t i = 0u; i < sizeof(path_buf); ++i) {
        path_buf[i] = '\0';
    }
    if (C311_FN(0x407b95e4, uint32_t, uint32_t, char *)(handle, path_buf) == 0u &&
        path_buf[0] != '\0') {
        uint32_t n = 0u;
        while (n < 47u && path_buf[n] != '\0') {
            out_item->dcf_path[n] = path_buf[n];
            ++n;
        }
        out_item->dcf_path[n] = '\0';
        if (n >= 4u && out_item->dcf_path[n - 4u] == '.') {
            char e0 = out_item->dcf_path[n - 3u];
            char e1 = out_item->dcf_path[n - 2u];
            char e2 = out_item->dcf_path[n - 1u];
            if ((e0 == 'J' || e0 == 'j') && (e1 == 'P' || e1 == 'p') && (e2 == 'G' || e2 == 'g')) {
                out_item->kinds |= Z8_AD_KIND_JPEG;
            } else if ((e0 == 'H' || e0 == 'h') && (e1 == 'I' || e1 == 'i') && (e2 == 'F' || e2 == 'f')) {
                out_item->kinds |= Z8_AD_KIND_HEIF;
            } else if ((e0 == 'N' || e0 == 'n') && (e1 == 'E' || e1 == 'e') && (e2 == 'F' || e2 == 'f')) {
                out_item->kinds |= Z8_AD_KIND_NEF;
            }
        }
    }
    return 0;
}

/* ---- VFS & RTOS Task HAL callbacks ---- */

#ifdef Z8_INTERNAL_FWEXT
#include "../../../core/include/fwext_store.h"
static int c311_internal_payload(void *ctx, uint64_t offset, void *buf, uint32_t len, uint32_t *got)
{
    (void)ctx;
    return fx_airdrop_read(offset, buf, len, got);
}
#endif

static int32_t c311_vfs_open(void *ctx, const char *path, uint32_t flags)
{
    (void)ctx;
    int32_t fd = C311_FN(0x402dd4f8, int32_t, const char *, uint32_t, uint32_t)(path, flags, 0x20u);
    if (fd < 0 || (uint32_t)fd == 0x7fff0000u) return -1;
    return fd;
}

static int c311_vfs_close(void *ctx, int32_t fd)
{
    (void)ctx;
    return C311_FN(0x402dd558, uint32_t, int32_t)(fd) == 0u ? 0 : -1;
}

static int c311_vfs_read(void *ctx, int32_t fd, void *buf, uint32_t len, uint32_t *out_got)
{
    (void)ctx;
    uint32_t got = 0u;
    uint32_t rc = C311_FN(0x402dd6c8, uint32_t, int32_t, void *, uint32_t, uint32_t *)(
        fd, buf, len, &got);
    if (out_got) *out_got = got;
    return rc == 0u ? 0 : -1;
}

static int c311_vfs_seek64(void *ctx, int32_t fd, int64_t offset, uint32_t whence, uint64_t *out_pos)
{
    (void)ctx;
    uint64_t pos = 0ull;
    uint32_t ok = C311_FN(0x402dd8e8, uint32_t, int32_t, int64_t, uint32_t, uint64_t *)(
        fd, offset, whence, &pos);
    if (!ok) return -1;
    if (out_pos) *out_pos = pos;
    return 0;
}

static int c311_vfs_stat_size(void *ctx, const char *path, uint64_t *out_size)
{
    int32_t fd = c311_vfs_open(ctx, path, 0u);
    if (fd < 0) return -1;
    uint64_t sz = 0ull;
    int rc = c311_vfs_seek64(ctx, fd, 0, 2u, &sz);
    int crc = c311_vfs_close(ctx, fd);
    if (rc != 0 || crc != 0) return -1;
    if (out_size) *out_size = sz;
    return 0;
}

static int32_t c311_rtos_create_task(void *ctx, const struct z8_ad_task_desc *desc)
{
    (void)ctx;
    return C311_FN(0x40185064, int32_t, const struct z8_ad_task_desc *)(desc);
}

static int32_t c311_rtos_delete_task(void *ctx, int32_t task_id)
{
    (void)ctx;
    return C311_FN(0x4018543c, int32_t, int32_t)(task_id);
}

/* ---- Power, Wireless Manager, WL_REG_ON, AIC BLE & LinuxCh0 IPC ---- */

static uint32_t c311_get_sleep_inhibit_mask(void *ctx)
{
    (void)ctx;
    return c311_ld32(C311_SLEEP_INHIBIT_VA);
}

static void c311_sleep_inhibit(void *ctx, uint32_t mask)
{
    (void)ctx;
    C311_FN(0x40caa548, void, uint32_t)(mask);
}

static void c311_sleep_allow(void *ctx, uint32_t mask)
{
    (void)ctx;
    C311_FN(0x40caa4f8, void, uint32_t)(mask);
}

static uint32_t c311_get_calibrated_sdio_phase(void *ctx)
{
    (void)ctx;
    return C311_FN(0x41012c84, uint32_t, uint32_t, uint64_t, uint32_t)(
        C311_DSID_SDIO_CAL_PHASE, C311_NAS_SRC_VA, 0x1aa4u) & 0xffu;
}

static uint8_t c311_wm_is_mod_on(void *ctx)
{
    (void)ctx;
    return c311_ld8(C311_WM_MOD_ON_VA);
}

static uint8_t c311_wm_nms_running(void *ctx)
{
    (void)ctx;
    return c311_ld8(C311_NMS_RUNNING_VA);
}

static uint32_t c311_wm_set_module(void *ctx, uint32_t mode_off)
{
    (void)ctx;
    volatile uint32_t mode = mode_off;
    return C311_FN(0x40d0c1a8, uint32_t, const volatile uint32_t *, uint64_t)(&mode, 0u);
}

static uint32_t c311_wm_radio_on_bt_only(void *ctx)
{
    (void)ctx;
    union {
        volatile uint64_t d[5];
        volatile uint32_t w[10];
        volatile uint8_t  b[40];
    } cfg;
    for (uint32_t i = 0u; i < 5u; ++i) {
        cfg.d[i] = 0u;
    }
    volatile uint8_t fallback_bd[8];
    fallback_bd[0] = 0x02u; fallback_bd[1] = 0x4eu; fallback_bd[2] = 0x4bu;
    fallback_bd[3] = 0x5au; fallback_bd[4] = 0x38u; fallback_bd[5] = 0x01u;
    fallback_bd[6] = 0u;    fallback_bd[7] = 0u;
    volatile uint64_t bd_ptr = 0u;
    (void)C311_FN(0x41012fcc, uint32_t, uint32_t, volatile uint64_t *, uint64_t, uint32_t)(
        C311_DSID_BD_ADDR, &bd_ptr, C311_NAS_SRC_VA, 0x1aa1u);
    if (!bd_ptr) {
        bd_ptr = (uint64_t)(uintptr_t)fallback_bd;
    }
    cfg.b[0]  = 1u;          /* BT/BLE on */
    cfg.b[1]  = 0u;          /* Wi-Fi managed directly via WL_REG_ON + Nexmon */
    cfg.w[1]  = 0u;          /* Standalone BLE mode */
    cfg.w[4]  = 0xffffffffu; /* Default regulatory domain length */
    cfg.b[20] = 0u;
    cfg.b[21] = 0u;
    cfg.d[3]  = bd_ptr;
    cfg.b[32] = 0u;          /* MUST be 0: 1 invokes SnapBridge GATT NULL deref @ 0x40d10510 */
    return C311_FN(0x40d0c320, uint32_t, const volatile void *, uint64_t)(cfg.b, 0u);
}

static uint32_t c311_wm_radio_off(void *ctx, uint8_t bt_off, uint8_t wifi_off)
{
    (void)ctx;
    volatile uint8_t req[4];
    req[0] = bt_off;
    req[1] = wifi_off;
    req[2] = 0u;
    req[3] = 0u;
    return C311_FN(0x40d0c358, uint32_t, const volatile void *, uint64_t)(req, 0u);
}

static void c311_wl_regon(void *ctx, uint32_t on)
{
    (void)ctx;
    C311_FN(0x40d0ec68, void, uint32_t)(on);
}

static void c311_ble_enable_real_hci(void *ctx, uint32_t mock_loopback)
{
    (void)ctx;
    C311_FN(0x411ad868, void, uint32_t)(mock_loopback);
}

static uint32_t c311_ble_is_ready(void *ctx)
{
    (void)ctx;
    return ((int32_t)c311_ld32(C311_BLE_RDY1_VA) >= 1 &&
            c311_ld8(C311_BLE_RDY2_VA) != 0u &&
            c311_ld32(C311_BLE_RDY3_VA) != 0u) ? 1u : 0u;
}

static uint32_t c311_ble_get_adv_state(void *ctx)
{
    (void)ctx;
    return c311_ld32(C311_BLE_ADV_STATE_VA);
}

static int c311_ble_set_privacy(void *ctx, uint32_t enable, uint32_t timeout_sec)
{
    (void)ctx;
    return C311_FN(0x411b5cf8, uint64_t, uint32_t, uint32_t)(enable, timeout_sec) == 0u ? 0 : -1;
}

static int c311_ble_set_adv_data(void *ctx, const uint8_t *ad, uint32_t len)
{
    (void)ctx;
    return C311_FN(0x411b3d94, uint64_t, const void *, uint32_t)(ad, len) == 0u ? 0 : -1;
}

static int c311_ble_set_adv_parms(void *ctx, const uint8_t *parms20)
{
    (void)ctx;
    return C311_FN(0x411b3f7c, uint64_t, const void *)(parms20) == 0u ? 0 : -1;
}

static int c311_ble_start_adv(void *ctx)
{
    (void)ctx;
    uint64_t r = C311_FN(0x411b4158, uint64_t, void)();
    return (r == 0u || r == 2u) ? 0 : -1;
}

static int c311_ble_stop_adv(void *ctx)
{
    (void)ctx;
    return C311_FN(0x411b4200, uint64_t, void)() == 0u ? 0 : -1;
}

static uint32_t c311_linux_ch0_ready(void *ctx)
{
    (void)ctx;
    return (C311_FN(0x40c9cc38, uint32_t, void *)(NULL) != 0u &&
            c311_ld8(C311_LINUX_CH0_READY_VA) != 0u) ? 1u : 0u;
}

static void *c311_linux_shm_alloc(void *ctx, uint32_t bytes, uint64_t *out_phys_addr)
{
    (void)ctx;
    void *p = C311_FN(0x40c9e48c, void *, uint32_t)(bytes);
    if (p && out_phys_addr) {
        /* Return raw unaligned physical address (EL1 VA == PA in 0xA0F000000 pool);
         * z8_airdrop_ctrl.c adds (aln_va - raw_va) once to page-align both VA and PA. */
        *out_phys_addr = (uint64_t)(uintptr_t)p;
    }
    return p;
}

static void c311_linux_shm_free(void *ctx, void *ptr)
{
    (void)ctx;
    if (ptr) {
        C311_FN(0x40c9e63c, void, void *)(ptr);
    }
}

/* Non-blocking fenestra-z8 LinuxCh0 shell command submission */
static int c311_linux_send_sh(void *ctx, const char *sh_cmd)
{
    if (!sh_cmd) return -1;
    uint32_t len = 0u;
    while (len < 4000u && sh_cmd[len] != '\0') {
        ++len;
    }
    if (!len || len >= 4000u) return -1;

    uint64_t queue = c311_ld64(C311_LINUX_CH0_TX_RING_PTR);
    if (queue < C311_OSD_RAM_LO || queue > C311_OSD_RAM_HI - 16u) {
        return -1;
    }
    uint64_t block = c311_ld64(queue + 8u);
    if (block < C311_LINUX_SHM_POOL_BASE ||
        block >= C311_LINUX_SHM_POOL_BASE + C311_LINUX_SHM_POOL_BYTES - 64u) {
        return -1;
    }
    void *lock = (void *)(uintptr_t)(block + 0x30u);

    const char *body = sh_cmd;
    if (body[0] == 's' && body[1] == 'h' && body[2] == ' ') {
        body += 3;
        len -= 3u;
    }
    uint8_t *input = (uint8_t *)C311_FN(0x40c9e48c, void *, uint32_t)(len + 4u);
    if (!input) return -1;

    input[0] = 's'; input[1] = 'h'; input[2] = ' ';
    for (uint32_t i = 0u; i < len; ++i) {
        input[3u + i] = (uint8_t)body[i];
    }
    input[3u + len] = 0u;

    int32_t offset = C311_FN(0x40c9e794, int32_t, const void *)(input);
    if (offset < 0 || C311_FN(0x41278778, int32_t, void *)(lock) != 0) {
        C311_FN(0x40c9e63c, void, void *)(input);
        return -1;
    }

    uint8_t msg[36];
    for (uint32_t i = 0u; i < 36u; ++i) msg[i] = 0u;
    msg[6] = 3u;
    msg[8]  = (uint8_t)((uint32_t)offset & 0xffu);
    msg[9]  = (uint8_t)(((uint32_t)offset >> 8) & 0xffu);
    msg[10] = (uint8_t)(((uint32_t)offset >> 16) & 0xffu);
    msg[11] = (uint8_t)(((uint32_t)offset >> 24) & 0xffu);

    c311_dcache_clean(ctx, input, len + 4u);
    int32_t rc = C311_FN(0x41278210, int32_t, uint64_t, const void *, uint32_t)(queue, msg, 0u);
    if (rc == 0) {
        (void)C311_FN(0x41277808, int32_t, uint64_t)(queue);
    }
    (void)C311_FN(0x41278838, int32_t, void *)(lock);
    if (rc != 0) {
        C311_FN(0x40c9e63c, void, void *)(input);
        return -1;
    }
    return 0;
}

int z8_ad_c311_bind_hal(Z8AdHal *out_hal)
{
    if (!out_hal) return -1;
    for (uint32_t i = 0u; i < sizeof(*out_hal); ++i) {
        ((uint8_t *)out_hal)[i] = 0u;
    }
    out_hal->backend_mode = Z8_AD_BACKEND_HW;
    out_hal->is_real_hw   = 1u;

    z8_ad_keymap_init_default(&out_hal->keymap);

    out_hal->now_us                    = c311_now_us;
    out_hal->sleep_ms                  = c311_sleep_ms;
    out_hal->arm_ui_timer              = c311_arm_ui_timer;
    out_hal->request_ui_redraw         = c311_request_ui_redraw;
    out_hal->alloc_general             = c311_alloc_general;
    out_hal->free_general              = c311_free_general;
    out_hal->dcache_clean              = c311_dcache_clean;
    out_hal->dcache_inval              = c311_dcache_inval;
    out_hal->get_playback_item         = c311_get_playback_item;
    out_hal->is_recording_or_halfpress = c311_is_recording_or_halfpress;
    out_hal->card_is_ok                = c311_card_is_ok;
    out_hal->media_same_epoch          = c311_media_same_epoch;
    out_hal->get_active_display_target = c311_get_active_display_target;
#ifdef Z8_INTERNAL_FWEXT
    out_hal->nand_read_payload         = c311_internal_payload;
#endif
    out_hal->vfs_open                  = c311_vfs_open;
    out_hal->vfs_close                 = c311_vfs_close;
    out_hal->vfs_read                  = c311_vfs_read;
    out_hal->vfs_seek64                = c311_vfs_seek64;
    out_hal->vfs_stat_size             = c311_vfs_stat_size;
    out_hal->rtos_create_task          = c311_rtos_create_task;
    out_hal->rtos_delete_task          = c311_rtos_delete_task;
    out_hal->get_sleep_inhibit_mask    = c311_get_sleep_inhibit_mask;
    out_hal->sleep_inhibit             = c311_sleep_inhibit;
    out_hal->sleep_allow               = c311_sleep_allow;
    out_hal->get_calibrated_sdio_phase = c311_get_calibrated_sdio_phase;
    out_hal->wm_is_mod_on              = c311_wm_is_mod_on;
    out_hal->wm_nms_running            = c311_wm_nms_running;
    out_hal->wm_set_module             = c311_wm_set_module;
    out_hal->wm_radio_on_bt_only       = c311_wm_radio_on_bt_only;
    out_hal->wm_radio_off              = c311_wm_radio_off;
    out_hal->wl_regon                  = c311_wl_regon;
    out_hal->ble_enable_real_hci       = c311_ble_enable_real_hci;
    out_hal->ble_is_ready              = c311_ble_is_ready;
    out_hal->ble_get_adv_state         = c311_ble_get_adv_state;
    out_hal->ble_set_privacy           = c311_ble_set_privacy;
    out_hal->ble_set_adv_data          = c311_ble_set_adv_data;
    out_hal->ble_set_adv_parms         = c311_ble_set_adv_parms;
    out_hal->ble_start_adv             = c311_ble_start_adv;
    out_hal->ble_stop_adv              = c311_ble_stop_adv;
    out_hal->linux_ch0_ready           = c311_linux_ch0_ready;
    out_hal->linux_shm_alloc           = c311_linux_shm_alloc;
    out_hal->linux_shm_free            = c311_linux_shm_free;
    out_hal->linux_send_sh             = c311_linux_send_sh;
    return 0;
}

static Z8AirDropSession *c311_ensure_session(void)
{
    uint32_t mode = __atomic_load_n(&z8_ad_gate, __ATOMIC_ACQUIRE);
    if (!mode || z8_system_state() != Z8_SYSTEM_READY) {
        return NULL;
    }
    Z8AirDropSession *sess = z8_airdrop_default_session();
    if (!sess->initialized) {
        Z8AdHal hal;
        (void)z8_ad_c311_bind_hal(&hal);
        hal.ctx = sess;
        z8_airdrop_session_init(sess, &hal);
        g_ad_bound_epoch = 1u;
    }
    uint32_t cur_tgt = c311_get_active_display_target(sess);
    if (cur_tgt != __atomic_load_n(&sess->output_target, __ATOMIC_ACQUIRE)) {
        z8_airdrop_ui_set_output(sess, cur_tgt, ++g_ad_bound_epoch);
    }
    return sess;
}

/* ---- Feature-Zone manifest callbacks ---- */

void z8_airdrop_apply(const uint8_t *values)
{
    uint32_t mode = values && values[0] == 1u;
    __atomic_store_n(&z8_ad_gate, mode, __ATOMIC_RELEASE);

    Z8AirDropSession *sess = z8_airdrop_default_session();
    if (!mode && sess->initialized) z8_airdrop_close(sess);
}

void z8_airdrop_on_shutdown(void)
{
    Z8AirDropSession *sess = z8_airdrop_default_session();
    if (sess->initialized) {
        z8_airdrop_on_system_event(sess, Z8_AD_SYS_EVENT_SHUTDOWN);
    }
}

void z8_airdrop_on_resume(void)
{
    Z8AirDropSession *sess = z8_airdrop_default_session();
    if (sess->initialized) {
        z8_airdrop_on_system_event(sess, Z8_AD_SYS_EVENT_RESUME_DONE);
    }
}

void z8_airdrop_on_card(void)
{
    Z8AirDropSession *sess = z8_airdrop_default_session();
    if (sess->initialized) {
        z8_airdrop_on_system_event(sess, Z8_AD_SYS_EVENT_CARD_MIN);
    }
}

/* ---- Dual-Screen engine1548 YYUV + Alpha Hardware Scanout Canvas ---- */

typedef struct C311YyuvCanvas {
    uint8_t *yyuv;
    uint8_t *alpha;
    uint32_t width;
    uint32_t height;
    int32_t  dirty_x0;
    int32_t  dirty_y0;
    int32_t  dirty_x1;
    int32_t  dirty_y1;
} C311YyuvCanvas;

static inline void c311_rgb_to_yuv(uint32_t rgba, uint8_t *out_y, uint8_t *out_u, uint8_t *out_v)
{
    int32_t r = (int32_t)((rgba >> 24) & 0xffu);
    int32_t g = (int32_t)((rgba >> 16) & 0xffu);
    int32_t b = (int32_t)((rgba >> 8)  & 0xffu);
    int32_t y = (77 * r + 150 * g + 29 * b + 128) >> 8;
    int32_t u = ((-43 * r - 85 * g + 128 * b + 128) >> 8) + 128;
    int32_t v = ((128 * r - 107 * g - 21 * b + 128) >> 8) + 128;
    if (y < 0) y = 0; else if (y > 255) y = 255;
    if (u < 0) u = 0; else if (u > 255) u = 255;
    if (v < 0) v = 0; else if (v > 255) v = 255;
    *out_y = (uint8_t)y;
    *out_u = (uint8_t)u;
    *out_v = (uint8_t)v;
}

static void c311_yyuv_mark_dirty(C311YyuvCanvas *st, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (x0 < st->dirty_x0) st->dirty_x0 = x0;
    if (y0 < st->dirty_y0) st->dirty_y0 = y0;
    if (x1 > st->dirty_x1) st->dirty_x1 = x1;
    if (y1 > st->dirty_y1) st->dirty_y1 = y1;
}

static void c311_yyuv_begin(void *ctx, uint32_t clear_rgba, int keep_backdrop)
{
    (void)ctx; (void)clear_rgba; (void)keep_backdrop;
}

static void c311_yyuv_fill_rect(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t rgba)
{
    C311YyuvCanvas *st = (C311YyuvCanvas *)ctx;
    uint32_t a = rgba & 0xffu;
    if (!st || !a || w <= 0 || h <= 0) return;

    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int32_t x1 = (x + w > (int32_t)st->width)  ? (int32_t)st->width  : (x + w);
    int32_t y1 = (y + h > (int32_t)st->height) ? (int32_t)st->height : (y + h);
    if (x0 >= x1 || y0 >= y1) return;
    c311_yyuv_mark_dirty(st, x0, y0, x1, y1);

    uint8_t yv = 0, uv = 128, vv = 128;
    c311_rgb_to_yuv(rgba, &yv, &uv, &vv);

    for (int32_t py = y0; py < y1; ++py) {
        uint8_t *arow = st->alpha + (uint64_t)py * st->width;
        uint8_t *crow = st->yyuv + (uint64_t)py * st->width * 2u;
        for (int32_t px = x0; px < x1; ++px) {
            uint8_t *pair = crow + (uint32_t)(px & ~1) * 2u;
            uint32_t lane = (uint32_t)(px & 1);
            if (a >= 200u) {
                pair[lane] = yv;
                pair[2]    = uv;
                pair[3]    = vv;
                arow[px]   = (uint8_t)a;
            } else {
                pair[lane] = (uint8_t)(((uint32_t)pair[lane] * (255u - a) + (uint32_t)yv * a + 127u) / 255u);
                if (a >= 96u) {
                    pair[2] = uv;
                    pair[3] = vv;
                }
                if (arow[px] < (uint8_t)a) {
                    arow[px] = (uint8_t)a;
                }
            }
        }
    }
}

static void c311_yyuv_blit_rgba(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h,
                                const uint8_t *rgba_pixels, int32_t stride_bytes)
{
    C311YyuvCanvas *st = (C311YyuvCanvas *)ctx;
    if (!st || !rgba_pixels || w <= 0 || h <= 0 || stride_bytes < w * 4) return;

    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int32_t x1 = (x + w > (int32_t)st->width)  ? (int32_t)st->width  : (x + w);
    int32_t y1 = (y + h > (int32_t)st->height) ? (int32_t)st->height : (y + h);
    if (x0 >= x1 || y0 >= y1) return;
    c311_yyuv_mark_dirty(st, x0, y0, x1, y1);

    for (int32_t py = y0; py < y1; ++py) {
        const uint8_t *srow = rgba_pixels + (py - y) * stride_bytes;
        uint8_t *arow = st->alpha + (uint64_t)py * st->width;
        uint8_t *crow = st->yyuv + (uint64_t)py * st->width * 2u;
        for (int32_t px = x0; px < x1; ++px) {
            const uint8_t *sp = srow + (px - x) * 4;
            uint32_t a = sp[3];
            if (!a) continue;
            uint32_t rgba = ((uint32_t)sp[0] << 24) | ((uint32_t)sp[1] << 16) |
                            ((uint32_t)sp[2] << 8)  | a;
            uint8_t yv = 0, uv = 128, vv = 128;
            c311_rgb_to_yuv(rgba, &yv, &uv, &vv);
            uint8_t *pair = crow + (uint32_t)(px & ~1) * 2u;
            uint32_t lane = (uint32_t)(px & 1);
            pair[lane] = (uint8_t)(((uint32_t)pair[lane] * (255u - a) + (uint32_t)yv * a + 127u) / 255u);
            if (a >= 128u) {
                pair[2] = uv;
                pair[3] = vv;
            }
            if (arow[px] < (uint8_t)a) {
                arow[px] = (uint8_t)a;
            }
        }
    }
}

static void c311_yyuv_end(void *ctx)
{
    (void)ctx;
}

static const Z8AdCanvasOps g_c311_yyuv_ops = {
    c311_yyuv_begin,
    c311_yyuv_fill_rect,
    c311_yyuv_blit_rgba,
    c311_yyuv_end
};

/* ---- 4 Assembly Hook C Handlers ---- */

uint32_t z8_ad_c311_on_touch(uint64_t touch_ev)
{
    Z8AirDropSession *sess = c311_ensure_session();
    if (!sess || !touch_ev || !c311_pb_is_still_page(NULL)) {
        return 0u;
    }
    uint32_t down    = c311_ld8(touch_ev + 12u);
    uint32_t gesture = c311_ld8(touch_ev + 13u);
    /* Stock 0x4061869C receives raw 720x480 panel coordinates at +22/+24 and scales
     * them to 1024x682 via 0x403e7fd8 (`(raw * dst + src/2) / src`). */
    int32_t  raw_x   = (int32_t)(int16_t)c311_ld16(touch_ev + 22u);
    int32_t  raw_y   = (int32_t)(int16_t)c311_ld16(touch_ev + 24u);
    int32_t  tx      = (raw_x * (int32_t)Z8_AD_LCD_PHYS_W + 360) / 720;
    int32_t  ty      = (raw_y * (int32_t)Z8_AD_LCD_PHYS_H + 240) / 480;
    return (uint32_t)z8_airdrop_ui_touch(
        sess, sess->output_epoch, down, gesture, tx, ty,
        Z8_AD_LCD_PHYS_W, Z8_AD_LCD_PHYS_H);
}

uint32_t z8_ad_c311_on_key(uint64_t raw_key, uint64_t out_flag)
{
    /* Do not claim ordinary playback keys, including OK-J and remapped zoom. */
    Z8AirDropSession *sess = z8_airdrop_default_session();
    if (!z8_airdrop_is_open(sess) || !c311_ensure_session()) return 0u;
    if (!c311_pb_is_still_page(NULL)) {
        z8_airdrop_close(sess);
        return 0u;
    }
    uint32_t consumed = (uint32_t)z8_airdrop_ui_key(sess, (uint32_t)raw_key);
    if (consumed && out_flag && c311_pb_ram_ok(out_flag, 2u)) {
        /* Signal consumed to 0x4065cf50 (`ldrb w8, [sp, #13]; cbz w8`) */
        *(volatile uint8_t *)(uintptr_t)(out_flag + 1u) = 1u;
    }
    return consumed;
}

void z8_ad_c311_on_loop(void)
{
    if (!__atomic_load_n(&z8_ad_gate, __ATOMIC_ACQUIRE)) {
        return;
    }
    Z8AirDropSession *sess = z8_airdrop_default_session();
    if (!sess->initialized) {
        return;
    }
    if (!c311_pb_is_still_page(NULL) && z8_airdrop_is_open(sess)) {
        z8_airdrop_close(sess);
    }
    z8_airdrop_step(sess);
}

void z8_ad_c311_on_draw_l0_c2(uint64_t color_ea, uint64_t ctx)
{
    Z8AirDropSession *sess = c311_ensure_session();
    if (!sess || !ctx || !c311_pb_is_still_page(NULL)) {
        return;
    }
    uint64_t unit_base = c311_ld64(ctx + 8u);
    uint32_t target = Z8_AD_TARGET_LCD;
    if (unit_base == C311_MMIO_LCD_UNIT1) {
        target = Z8_AD_TARGET_LCD;
    } else if (unit_base == C311_MMIO_EVF_UNIT0) {
        target = Z8_AD_TARGET_EVF;
    } else {
        return;
    }

    uint32_t dim = c311_ld32(unit_base + 0x2400u);
    uint32_t w = dim & 0x7fffu;
    uint32_t h = (dim >> 16) & 0x7fffu;
    if (w < 640u || w > 1920u || (w & 1u) || h < 480u || h > 1080u) {
        return;
    }

    color_ea &= UINT64_C(0xfffffffff);
    if ((color_ea >> 34) != 3u) {
        return;
    }
    uint64_t count = (uint64_t)w * (uint64_t)h;
    uint64_t c_pa = color_ea - UINT64_C(0x400000000);
    /* Each double-buffered OSD L0 C2 frame stores its 8-bit alpha plane
     * contiguously after its 16-bit YYUV plane (c_pa + w * h * 2). Do NOT
     * read unit_base + 0x2500 here: 0x402ab0dc fires before 0x402acee8 updates
     * +0x2500, so +0x2500 still points to the previous bank's alpha plane! */
    uint64_t a_pa = c_pa + count * 2u;
    if (c_pa < C311_OSD_RAM_LO || c_pa + count * 2u > C311_DMA_RAM_HI ||
        a_pa < C311_OSD_RAM_LO || a_pa + count > C311_DMA_RAM_HI) {
        return;
    }

    if (!z8_airdrop_is_open(sess)) {
        if (target != Z8_AD_TARGET_LCD) return;
        Z8AdPbItem item;
        if (c311_get_playback_item(sess, &item) != 0 ||
            !z8_airdrop_can_open_item(sess, &item)) {
            return;
        }
    }

    C311YyuvCanvas st;
    st.yyuv     = (uint8_t *)(uintptr_t)c_pa;
    st.alpha    = (uint8_t *)(uintptr_t)a_pa;
    st.width    = w;
    st.height   = h;
    st.dirty_x0 = (int32_t)w;
    st.dirty_y0 = (int32_t)h;
    st.dirty_x1 = 0;
    st.dirty_y1 = 0;

    Z8AdCanvas canvas;
    canvas.ctx           = &st;
    canvas.ops           = &g_c311_yyuv_ops;
    canvas.width         = w;
    canvas.height        = h;
    canvas.language      = C311_FN(0x4032db54, uint32_t, void)();
    canvas.keep_backdrop = 1;
    z8_airdrop_ui_default_viewport(target, w, h, &canvas.viewport);

    z8_airdrop_ui_render(sess, &canvas);

    if (st.dirty_x0 < st.dirty_x1 && st.dirty_y0 < st.dirty_y1) {
        uint32_t dx0 = (uint32_t)(st.dirty_x0 & ~1);
        uint32_t dx1 = (uint32_t)((st.dirty_x1 + 1) & ~1);
        for (int32_t y = st.dirty_y0; y < st.dirty_y1; ++y) {
            uint64_t crow0 = (c_pa + ((uint64_t)y * w + dx0) * 2u) & ~UINT64_C(63);
            uint64_t crow1 = c_pa + ((uint64_t)y * w + dx1) * 2u;
            for (uint64_t q = crow0; q < crow1; q += 64u) {
                __asm__ volatile("dc cvac, %0" :: "r"(q) : "memory");
            }
            uint64_t arow0 = (a_pa + (uint64_t)y * w + dx0) & ~UINT64_C(63);
            uint64_t arow1 = a_pa + (uint64_t)y * w + dx1;
            for (uint64_t q = arow0; q < arow1; q += 64u) {
                __asm__ volatile("dc cvac, %0" :: "r"(q) : "memory");
            }
        }
        __asm__ volatile("dsb sy" ::: "memory");
    }
}
