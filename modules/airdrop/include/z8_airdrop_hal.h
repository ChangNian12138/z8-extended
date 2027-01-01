/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Nikon Z8 C3.11 AirDrop Hardware Abstraction Layer (z8_airdrop_hal.h).
 *
 * Decouples all Z8 C3.11 firmware addresses, VFS, RTOS tasks, wireless/BLE,
 * LinuxCh0 oscom shared memory, and playback/key bindings behind Z8AdHal so:
 *   1) Z8_AIRDROP_HOST_TEST runs deterministically on macOS with ASan+UBSan
 *      and full fault injection (card pull, E_OBJ -41 task reap lag, System
 *      Event 7 shutdown, shutter half-press, corrupt AIRDROP.BIN, etc.).
 *   2) Z8_AIRDROP_SIM_BACKEND runs inside QEMU 11.1.1 on Z8 C3.11 (where
 *      physical BCM43455 SDIO radio hardware is absent), reading real
 *      FWEXT\AIRDROP.BIN and real DCF .JPG / NEF+JPEG / .HIF metadata while
 *      simulating realistic peer discovery & transfer progress 0%..100%.
 *   3) Z8_AIRDROP_HW_BACKEND runs the full cross-OS LinuxCh0 + oscom +
 *      AIC_LeSetAdvert* + WL_REG_ON AirDrop worker on real Z8 silicon.
 */
#ifndef Z8_AIRDROP_HAL_H
#define Z8_AIRDROP_HAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Backend execution modes */
enum {
    Z8_AD_BACKEND_HW  = 0u,
    Z8_AD_BACKEND_SIM = 1u
};

#if defined(Z8_AIRDROP_SIM_BACKEND) && !defined(Z8_AIRDROP_HW_BACKEND)
#define Z8_AD_DEFAULT_BACKEND_MODE Z8_AD_BACKEND_SIM
#define Z8_AD_DEFAULT_IS_REAL_HW   0u
#else
#define Z8_AD_DEFAULT_BACKEND_MODE Z8_AD_BACKEND_HW
#define Z8_AD_DEFAULT_IS_REAL_HW   1u
#endif

/* Display output targets (matching z8_output.h ZP_LCD / ZP_EVF) */
enum {
    Z8_AD_TARGET_LCD = 0u, /* Rear LCD: 1024x682 physical, 720x480 logical, touch ON */
    Z8_AD_TARGET_EVF = 1u  /* EVF: 1280x960 physical (0,54 1280x852), 720x480 logical, touch OFF */
};

/* Canonical Z8 geometries */
#define Z8_AD_LOGICAL_W      720u
#define Z8_AD_LOGICAL_H      480u
#define Z8_AD_LCD_PHYS_W     1024u
#define Z8_AD_LCD_PHYS_H     682u
#define Z8_AD_EVF_PHYS_W     1280u
#define Z8_AD_EVF_PHYS_H     960u
#define Z8_AD_EVF_PHOTO_X      0u
#define Z8_AD_EVF_PHOTO_Y     54u
#define Z8_AD_EVF_PHOTO_W   1280u
#define Z8_AD_EVF_PHOTO_H    852u

/* VFS open & seek constants (matching Z8 C3.11 0x402DD4F8 / 0x402DD8E8) */
#define Z8_AD_VFS_O_RDONLY   0x000u
#define Z8_AD_VFS_SEEK_SET   0u
#define Z8_AD_VFS_SEEK_CUR   1u
#define Z8_AD_VFS_SEEK_END   2u

/* Playback DCF record format bitmask (PB_REC + 12) */
#define Z8_AD_KIND_JPEG       0x0001u
#define Z8_AD_KIND_NEF        0x0002u
#define Z8_AD_KIND_HEIF       0x0800u /* 10-bit HLG / PQ .HIF on Nikon Z8 */
#define Z8_AD_KIND_MOVIE_MASK 0x600Cu /* MOV, MP4, N-RAW, R3D */

/* System lifecycle events (Z8 C3.11 PM / pb_system_notify) */
#define Z8_AD_SYS_EVENT_SHUTDOWN        7u  /* BSShutdown / standby / power-off */
#define Z8_AD_SYS_EVENT_SHUTDOWN_CANCEL 8u  /* BSShutdownCancel */
#define Z8_AD_SYS_EVENT_RESUME_DONE     15u /* BSSendPowerDownCancelDone */
#define Z8_AD_SYS_EVENT_CARD_MIN        22u /* Native card mount/unmount/format */
#define Z8_AD_SYS_EVENT_CARD_MAX        31u
#define Z8_AD_SYS_EVENT_MODE_SWITCH     100u /* Explicit mode switch / shutter preempt */

/* Sleep inhibit bit for wireless AirDrop session */
#define Z8_AD_SLEEP_BIT      0x80000u

/* ITRON / EXPEED 7 RTOS task error code when dormancy lags worker epilogue */
#define Z8_AD_RTOS_E_OBJ     (-41)

/* EXPEED 7 RTOS task creation descriptor (0x38 bytes ABI) */
struct z8_ad_worker;
struct z8_ad_task_desc {
    uint32_t attr;
    uint32_t pad;
    struct z8_ad_worker *arg;
    void (*entry)(struct z8_ad_worker *);
    uint32_t priority;
    uint32_t pad2;
    uint64_t bytes;
    void *stack;
    uint32_t cpu;
    uint32_t mask;
};

_Static_assert(sizeof(struct z8_ad_task_desc) == 0x38u &&
               offsetof(struct z8_ad_task_desc, arg) == 0x08u &&
               offsetof(struct z8_ad_task_desc, entry) == 0x10u &&
               offsetof(struct z8_ad_task_desc, priority) == 0x18u &&
               offsetof(struct z8_ad_task_desc, bytes) == 0x20u &&
               offsetof(struct z8_ad_task_desc, stack) == 0x28u &&
               offsetof(struct z8_ad_task_desc, cpu) == 0x30u &&
               offsetof(struct z8_ad_task_desc, mask) == 0x34u,
               "EXPEED 7 RTOS task descriptor ABI mismatch");

/* C3.11 still playback event IDs. The host and camera use the same map.
 * Only an LCD touch can launch the picker. The two reserved fields retain
 * the session offsets used by the existing playback diagnostics. */
#define Z8_AD_DEFAULT_KEY_UP             0x283u
#define Z8_AD_DEFAULT_KEY_DOWN           0x284u
#define Z8_AD_DEFAULT_KEY_LEFT           0x285u
#define Z8_AD_DEFAULT_KEY_RIGHT          0x286u
#define Z8_AD_DEFAULT_KEY_OK             0x28Bu
#define Z8_AD_DEFAULT_KEY_OK_ALT         0x2AEu
#define Z8_AD_DEFAULT_KEY_OK_DECODED     0x8000u
#define Z8_AD_DEFAULT_KEY_BACK_MENU      0x27Eu
#define Z8_AD_DEFAULT_KEY_CANCEL_ALT     0x27Eu

typedef struct Z8AdKeyMap {
    uint32_t up;
    uint32_t down;
    uint32_t left;
    uint32_t right;
    uint32_t ok_primary;
    uint32_t ok_alt;
    uint32_t ok_decoded;
    uint32_t back_menu;
    uint32_t cancel_alt;
    uint32_t reserved[2];
    /* Generic unpositioned touch-notification events ignored by key router */
    uint32_t touch_notify_lo;
    uint32_t touch_notify_hi;
    uint32_t touch_tap_event;
} Z8AdKeyMap;

static inline void z8_ad_keymap_init_default(Z8AdKeyMap *km)
{
    if (!km) return;
    km->up                 = Z8_AD_DEFAULT_KEY_UP;
    km->down               = Z8_AD_DEFAULT_KEY_DOWN;
    km->left               = Z8_AD_DEFAULT_KEY_LEFT;
    km->right              = Z8_AD_DEFAULT_KEY_RIGHT;
    km->ok_primary         = Z8_AD_DEFAULT_KEY_OK;
    km->ok_alt             = Z8_AD_DEFAULT_KEY_OK_ALT;
    km->ok_decoded         = Z8_AD_DEFAULT_KEY_OK_DECODED;
    km->back_menu          = Z8_AD_DEFAULT_KEY_BACK_MENU;
    km->cancel_alt         = Z8_AD_DEFAULT_KEY_CANCEL_ALT;
    km->reserved[0] = km->reserved[1] = 0u;
    km->touch_notify_lo    = 0x3AFu;
    km->touch_notify_hi    = 0x3B2u;
    km->touch_tap_event    = 0x30Au;
}

/* Snapshot of the currently displayed Playback still record */
typedef struct Z8AdPbItem {
    uint32_t handle;       /* bits [30:29] = slot (0='A', 1='B'), bits [28:19] = DCF folder 100..999 */
    uint32_t kinds;        /* Z8_AD_KIND_JPEG | Z8_AD_KIND_NEF | Z8_AD_KIND_HEIF | ... */
    uint32_t view_active;  /* 1 when full-frame still playback page is active */
    uint32_t reserved;
    uint64_t fingerprint;  /* 64-bit FNV-1a record identity fingerprint */
    char dcf_path[48];     /* e.g. "A:\\DCIM\\100NCZ_8\\DSC_0001.JPG" */
} Z8AdPbItem;

/* Complete Hardware Abstraction Layer vtable for Nikon Z8 AirDrop */
typedef struct Z8AdHal {
    void *ctx;
    uint8_t backend_mode; /* Z8_AD_BACKEND_HW or Z8_AD_BACKEND_SIM */
    uint8_t is_real_hw;   /* 1 = reject placeholder radio bit (blob_flags & 1) */
    uint16_t reserved;
    Z8AdKeyMap keymap;

    /* Clocks, timers & UI invalidation */
    uint64_t (*now_us)(void *ctx);
    void (*sleep_ms)(void *ctx, uint32_t ms);
    void (*arm_ui_timer)(void *ctx, uint32_t delay_ms);
    void (*request_ui_redraw)(void *ctx);

    /* General pool=0 memory & AArch64 data-cache maintenance */
    void *(*alloc_general)(void *ctx, uint32_t size);
    void (*free_general)(void *ctx, void *ptr);
    void (*dcache_clean)(void *ctx, const void *addr, uint32_t len);
    void (*dcache_inval)(void *ctx, void *addr, uint32_t len);

    /* Playback state, mode preemption, card epoch & display target probes */
    int (*get_playback_item)(void *ctx, Z8AdPbItem *out_item);
    uint32_t (*is_recording_or_halfpress)(void *ctx);
    uint32_t (*card_is_ok)(void *ctx, uint32_t slot);
    uint32_t (*media_same_epoch)(void *ctx, uint32_t slot, uint64_t epoch);
    uint32_t (*get_active_display_target)(void *ctx);

    /* Card VFS & optional NAND fallback payload reader */
    int32_t (*vfs_open)(void *ctx, const char *path, uint32_t flags);
    int (*vfs_close)(void *ctx, int32_t fd);
    int (*vfs_read)(void *ctx, int32_t fd, void *buf, uint32_t len, uint32_t *out_got);
    int (*vfs_seek64)(void *ctx, int32_t fd, int64_t offset, uint32_t whence, uint64_t *out_pos);
    int (*vfs_stat_size)(void *ctx, const char *path, uint64_t *out_size);
    int (*nand_read_payload)(void *ctx, uint64_t offset, void *buf, uint32_t len, uint32_t *out_got);

    /* RTOS background worker task lifecycle */
    int32_t (*rtos_create_task)(void *ctx, const struct z8_ad_task_desc *desc);
    int32_t (*rtos_delete_task)(void *ctx, int32_t task_id);

    /* Power / Sleep inhibit / Wireless PMIC / BLE / LinuxCh0 oscom bridge */
    uint32_t (*get_sleep_inhibit_mask)(void *ctx);
    void (*sleep_inhibit)(void *ctx, uint32_t mask);
    void (*sleep_allow)(void *ctx, uint32_t mask);
    uint32_t (*get_calibrated_sdio_phase)(void *ctx);
    uint8_t (*wm_is_mod_on)(void *ctx);
    uint8_t (*wm_nms_running)(void *ctx);
    uint32_t (*wm_set_module)(void *ctx, uint32_t mode_off);
    uint32_t (*wm_radio_on_bt_only)(void *ctx);
    uint32_t (*wm_radio_off)(void *ctx, uint8_t bt_off, uint8_t wifi_off);
    void (*wl_regon)(void *ctx, uint32_t on);
    void (*ble_enable_real_hci)(void *ctx, uint32_t mock_loopback);
    uint32_t (*ble_is_ready)(void *ctx);
    uint32_t (*ble_get_adv_state)(void *ctx);
    int (*ble_set_privacy)(void *ctx, uint32_t enable, uint32_t timeout_sec);
    int (*ble_set_adv_data)(void *ctx, const uint8_t *ad, uint32_t len);
    int (*ble_set_adv_parms)(void *ctx, const uint8_t *parms20);
    int (*ble_start_adv)(void *ctx);
    int (*ble_stop_adv)(void *ctx);
    uint32_t (*linux_ch0_ready)(void *ctx);
    void *(*linux_shm_alloc)(void *ctx, uint32_t bytes, uint64_t *out_phys_addr);
    void (*linux_shm_free)(void *ctx, void *ptr);
    int (*linux_send_sh)(void *ctx, const char *sh_cmd);
} Z8AdHal;

/* Optional link-time symbol provider (implemented by Stage 2/4 glue using z8_c311_airdrop_syms.h) */
extern int z8_ad_c311_bind_hal(Z8AdHal *out_hal);

#ifdef __cplusplus
}
#endif

#endif /* Z8_AIRDROP_HAL_H */
