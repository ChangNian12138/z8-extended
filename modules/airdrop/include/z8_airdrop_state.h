/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Upgraded Nikon Z8 AirDrop State Machine & Multi-Session / Shutdown-Safe
 * Session State (z8_airdrop_state.h).
 */
#ifndef Z8_AIRDROP_STATE_H
#define Z8_AIRDROP_STATE_H

#include "z8_ad_shm.h"
#include "z8_airdrop_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* UI dialog states (pure share55 progression) */
enum {
    Z8_AD_UI_OFF  = 0u,
    Z8_AD_UI_PICK = 1u,
    Z8_AD_UI_ASK  = 2u,
    Z8_AD_UI_WAIT = 3u,
    Z8_AD_UI_SEND = 4u,
    Z8_AD_UI_END  = 5u
};

/* Transfer completion / stop results */
enum {
    Z8_AD_RES_NONE      = 0u,
    Z8_AD_RES_DONE      = 1u,
    Z8_AD_RES_DECLINED  = 2u,
    Z8_AD_RES_TIMEOUT   = 3u,
    Z8_AD_RES_CANCELLED = 4u,
    Z8_AD_RES_LINK      = 5u,
    Z8_AD_RES_CARD      = 6u,
    Z8_AD_RES_MODE      = 7u,
    Z8_AD_RES_BUSY      = 8u,
    Z8_AD_RES_ERROR     = 9u,
    Z8_AD_RES_PEER_CHANGED = 10u,
    Z8_AD_RES_NEEDS_LIVE_PAYLOAD = 11u
};

/* Worker -> GUI lock-free events */
enum {
    Z8_AD_EV_ACCEPT   = 1u,
    Z8_AD_EV_PROGRESS = 2u,
    Z8_AD_EV_DONE     = 3u,
    Z8_AD_EV_DECLINE  = 4u,
    Z8_AD_EV_LINK     = 5u,
    Z8_AD_EV_ERROR    = 6u,
    Z8_AD_EV_RETIRED  = 7u,
    Z8_AD_EV_SYNTH    = 8u,
    Z8_AD_EV_NEEDS_LIVE_PAYLOAD = 9u
};

/* Resolved still photo format */
enum {
    Z8_AD_FMT_NONE = 0u,
    Z8_AD_FMT_JPEG = 1u, /* Standalone .JPG or sibling .JPG of NEF+JPEG pair */
    Z8_AD_FMT_HEIF = 2u  /* Standalone 10-bit .HIF or sibling .HIF of NEF+HEIF pair */
};

/* Dual-source Apple Live Photo capability */
enum {
    Z8_AD_LIVE_NONE   = 0u, /* Standalone still photo (.JPG or .HIF) */
    Z8_AD_LIVE_NATIVE = 1u, /* z8-extended modules/live-photo paired still + .MOV */
    Z8_AD_LIVE_BURST  = 2u  /* Scheme A: C30/C60/C120/CH burst synthesized Live Photo */
};

/* Resolved Live Photo / Burst Synthesis metadata for active playback item */
typedef struct Z8AdLiveInfo {
    uint8_t  kind;             /* Z8_AD_LIVE_NONE / NATIVE / BURST */
    uint8_t  send_as_live;     /* 1 = send .pvt Live Photo (default only for native pairs), 0 = Still */
    uint8_t  patch_still_exif; /* 1 = Linux patches MakerNote 0x0011 in-flight */
    uint8_t  orient;           /* EXIF Orientation 1..8 */
    uint16_t burst_first_num;  /* First 4-digit DCF number in burst (1..9999) */
    uint16_t burst_stride;     /* 1 (<=90 frames) or 2 (>90 frames C120) */
    uint16_t burst_count;      /* Selected burst frames (5..90) */
    uint16_t burst_key_idx;    /* Index of active still photo in burst (0..burst_count-1) */
    uint32_t reserved0;
    uint64_t still_size;       /* Byte size of still_path */
    uint64_t mov_size;         /* Byte size of mov_path (for Z8_AD_LIVE_NATIVE) */
    uint64_t still_time_us;    /* Display time in us for metadata.plist */
    char     still_path[48];   /* The selected DCIM original, paired in flight. */
    char     mov_path[48];     /* Paired .MOV path for Z8_AD_LIVE_NATIVE */
    char     folder_prefix[32];/* e.g. "A:\\DCIM\\100NCZ_8\\DSC_" for Scheme A */
    char     uuid[40];         /* 36-char Apple ContentIdentifier UUID + NUL */
    uint32_t burst_pts_us[Z8_AD_MAX_BURST_FRAMES]; /* Monotonic relative timestamps (us) */
} Z8AdLiveInfo;

/* External payload source */
enum {
    Z8_AD_PAYLOAD_NONE   = 0u,
    Z8_AD_PAYLOAD_CARD_A = 1u, /* A:\FWEXT\AIRDROP.BIN */
    Z8_AD_PAYLOAD_CARD_B = 2u, /* B:\FWEXT\AIRDROP.BIN */
    Z8_AD_PAYLOAD_NAND   = 3u  /* hal->nand_read_payload callback */
};

/* Worker & diagnostic stage codes */
enum {
    Z8_AD_STAGE_IDLE             = 0u,
    Z8_AD_STAGE_STARTING         = 1u,
    Z8_AD_STAGE_LOADING          = 2u,
    Z8_AD_STAGE_SCANNING         = 3u,
    Z8_AD_STAGE_READY            = 4u,
    Z8_AD_STAGE_ERR_TASK         = 5u,
    Z8_AD_STAGE_ERR_LNX_OFF      = 6u,
    Z8_AD_STAGE_ERR_SHM          = 7u,
    Z8_AD_STAGE_ERR_SH           = 8u,
    Z8_AD_STAGE_ERR_BOOT         = 9u,
    Z8_AD_STAGE_ERR_TAR          = 10u,
    Z8_AD_STAGE_ERR_NOWLAN       = 11u,
    Z8_AD_STAGE_ERR_INSMOD       = 12u,
    Z8_AD_STAGE_ERR_MON          = 13u,
    Z8_AD_STAGE_ERR_OWL          = 14u,
    Z8_AD_STAGE_ERR_SSL          = 15u,
    Z8_AD_STAGE_ERR_FWHALT       = 16u,
    Z8_AD_STAGE_ERR_FILE         = 17u,
    Z8_AD_STAGE_DRAIN            = 18u,
    Z8_AD_STAGE_LOAD_TMO         = 19u,
    Z8_AD_STAGE_ERR_NO_PAYLOAD   = 20u,
    Z8_AD_STAGE_ERR_CRC          = 21u,
    Z8_AD_STAGE_ERR_CANCEL       = 22u,
    Z8_AD_STAGE_ERR_HDR          = 23u,
    Z8_AD_STAGE_ERR_SCAN_ACK     = 24u,
    Z8_AD_STAGE_ERR_WIFI_NOT_RDY = 25u,
    Z8_AD_STAGE_ERR_PLACEHOLDER  = 26u
};

/* Simulated peer behavior in Z8_AIRDROP_SIM_BACKEND (QEMU 11.1.1) */
enum {
    Z8_AD_SIM_PEER_ACCEPT    = 0u,
    Z8_AD_SIM_PEER_DECLINE   = 1u,
    Z8_AD_SIM_PEER_LINK_LOSS = 2u,
    Z8_AD_SIM_PEER_NO_ANSWER = 3u
};

#define Z8_AD_ACCEPT_TIMEOUT_US 35000000ull /* 35 s /Ask accept window */
#define Z8_AD_STALL_TIMEOUT_US  20000000ull /* 20 s /Upload progress stall window */
#define Z8_AD_BOUNCE_GUARD_US     600000ull /* 600 ms post-Send bounce guard */
#define Z8_AD_TICK_MS                100u
#ifndef Z8_AD_MAX_PEERS
#define Z8_AD_MAX_PEERS                4u
#endif
#define Z8_AD_EV_RING_CAP              8u

/* Pure GUI state machine core (upgraded share55) */
typedef struct Z8AdReq {
    uint64_t fp;
    uint64_t epoch;
    uint64_t size;
    uint32_t handle;
    uint32_t kinds;
    uint32_t id;
} Z8AdReq;

typedef struct Z8AdCore {
    Z8AdReq  req;
    uint64_t sent;
    uint64_t mark;
    uint32_t live;
    uint32_t cancel;
    uint32_t last;
    uint8_t  state;
    uint8_t  result;
    uint8_t  focus;
    uint8_t  peer;
} Z8AdCore;

/* RTOS worker handle */
struct z8_ad_worker {
    void    *argument;
    ZR_AD_SHARED(int32_t) id;
    uint32_t done;
    int32_t  result;
};

/* SPSC worker->GUI event slot */
typedef struct Z8AdEventSlot {
    uint32_t id;
    uint32_t kind;
    uint64_t value;
} Z8AdEventSlot;

/* External FWEXT\AIRDROP.BIN small metadata (< 4 KiB; zero 1.2 MiB RAM bloat!) */
typedef struct Z8AdPayloadMeta {
    struct share55_nor_blob_hdr hdr;
    uint64_t blob_total_size;
    uint8_t  source_kind; /* Z8_AD_PAYLOAD_* */
    uint8_t  verified;
    uint8_t  ble_adv[32];
    uint8_t  ble_parms[20];
    char     path[32];
    char     boot_sh[3904];
} Z8AdPayloadMeta;

/* Configurable QEMU 11.1.1 simulation parameters */
typedef struct Z8AdSimConfig {
    uint32_t scan_ready_us;
    uint32_t ask_answer_us;
    uint32_t upload_duration_us;
    uint8_t  peer_count;
    uint8_t  peer_mode[Z8_AD_MAX_PEERS];
    char     peer_names[Z8_AD_MAX_PEERS][17];
} Z8AdSimConfig;

/* Boot-lifetime Nikon Z8 AirDrop controller & UI session */
/* The worker publishes a complete label. Only the GUI writes the copy
 * passed to the renderer, which stays valid for the whole draw call. */
typedef struct Z8AdPublishedText {
    uint32_t generation;
    char bytes[17];
} Z8AdPublishedText;

typedef struct Z8AdProbeScratch {
    uint8_t exif_buf[4096];
    int64_t back_ms[60];
    int64_t fwd_ms[60];
} Z8AdProbeScratch;

typedef struct Z8AirDropSession {
    uint32_t initialized;
    Z8AdHal  hal;
    Z8AdCore core;

    /* Media fingerprint tracking */
    uint64_t seen_fp;
    uint64_t seen_epoch;
    uint64_t confirm_t0;
    uint32_t painted_hw_hash;
    uint32_t ui_refresh_again;

    /* Dual-screen output & touch tracking */
    uint32_t output_target;      /* Z8_AD_TARGET_LCD or Z8_AD_TARGET_EVF */
    uint32_t output_epoch;       /* Nonzero monotonic display target epoch */
    uint32_t touch_press_token;  /* Down-hit identity; cleared on target switch */

    /* Fix Bug #1: Multi-session persistence & monotonic command sequencing */
    uint32_t calibrated_phase;
    uint8_t  calibrated_phase_valid;
    uint8_t  pending_reopen;     /* Queues worker relaunch while draining/reaping */
    uint16_t reserved0;
    uint32_t next_cmd_seq;       /* Strictly monotonic across all sessions */
    uint32_t cmd_lock;           /* Atomic spinlock serializing mc->cmd_seq */
    uint32_t session_open_count;
    uint32_t worker_reap_eobj_retries;

    /* Fix Bug #2: System Event 7 shutdown & shutter half-press preemption */
    uint32_t shutdown_req;
    uint32_t standby_latched;
    uint32_t sleep_inhibited;    /* Atomic 0/1: guarantees single sleep_allow() */
    uint32_t last_shutdown_cmd_seq;
    uint64_t last_shutdown_elapsed_us;

    /* Persistent 4 KiB-aligned 256 KiB oscom window */
    void    *shm_raw;
    ZR_AD_SHARED(uint8_t *) shm_aligned;
    uint64_t shm_phys;

    /* RTOS worker task & job handoff */
    struct z8_ad_worker worker;
    uint32_t want_run;
    uint32_t req_id;
    uint32_t req_handle;
    uint32_t req_kinds;
    uint32_t req_peer;
    uint32_t cancel_id;
    uint64_t req_epoch;
    char     req_dcf_path[48];

    /* Lock-free 8-slot SPSC event ring (worker -> GUI) */
    uint32_t      ev_head;
    uint32_t      ev_tail;
    Z8AdEventSlot ev_ring[Z8_AD_EV_RING_CAP];

    /* Live peer list, resolved file info & diagnostic strings */
    uint32_t stage;
    uint32_t peer_cnt;
    uint32_t diag_cnt;
    uint8_t  active_format;      /* Z8_AD_FMT_JPEG or Z8_AD_FMT_HEIF */
    char     active_file_name[32];
    char     peers[Z8_AD_MAX_PEERS][17];
    char     err_detail[17];

    /* QEMU SIM_BACKEND state */
    Z8AdSimConfig sim;
    uint64_t      sim_open_us;
    uint64_t      sim_job_start_us;
    uint64_t      sim_file_size;
    uint32_t      sim_active_job_id;

    /* External FWEXT\AIRDROP.BIN / NAND header + metadata (< 4 KiB) */
    Z8AdPayloadMeta payload;

    /* Keep the name shown for confirmation stable while discovery continues. */
    char selected_name[17];
    /* Count and labels share one publication boundary. */
    uint32_t names_sequence;
    uint32_t names_count;
    char names[Z8_AD_MAX_PEERS][17];
    Z8AdPublishedText detail;
    Z8AdLiveInfo live;

    /* Controller-private identity of the last completed bootstrap. Keep the
     * public status prefix and both shared control pages unchanged. */
    uint32_t media_generation;       /* GUI publishes card invalidations */
    uint32_t resident_generation;    /* remaining fields owned by worker */
    uint64_t resident_epoch;
    uint32_t resident_meta_crc;
    uint8_t  resident_source;        /* NONE until all bytes are consumed */
    Z8AdProbeScratch probe_scratch;  /* GUI-side scratch for z8_airdrop_open() */
} Z8AirDropSession;

/* ---- Format & pure state helpers ---- */

static inline uint32_t z8_airdrop_kinds_ok(uint32_t kinds)
{
    if ((kinds & Z8_AD_KIND_MOVIE_MASK) != 0u) return 0u;
    return (kinds & (Z8_AD_KIND_JPEG | Z8_AD_KIND_HEIF)) != 0u ? 1u : 0u;
}

static inline uint32_t z8_airdrop_core_running(const Z8AdCore *c)
{
    return (c->state == Z8_AD_UI_WAIT || c->state == Z8_AD_UI_SEND) ? 1u : 0u;
}

static inline uint32_t z8_airdrop_percent(const Z8AdCore *c)
{
    if (!c || !c->req.size) return 0u;
    if (c->sent >= c->req.size) return 100u;
    if (c->req.size < 100u) return (uint32_t)((c->sent * 100u) / c->req.size);
    uint64_t p = c->sent / (c->req.size / 100u);
    return (p > 99u) ? 99u : (uint32_t)p;
}

static inline uint32_t z8_airdrop_items(const Z8AdCore *c)
{
    if (!c || c->state == Z8_AD_UI_OFF) return 0u;
    if (c->state == Z8_AD_UI_PICK) return Z8_AD_MAX_PEERS + 1u;
    if (c->state == Z8_AD_UI_ASK)  return 2u;
    return 1u;
}

/* ---- Controller public API (z8_airdrop_ctrl.c) ---- */

void z8_airdrop_session_init(Z8AirDropSession *sess, const Z8AdHal *hal);
Z8AirDropSession *z8_airdrop_default_session(void);

int z8_airdrop_is_open(const Z8AirDropSession *sess);
int z8_airdrop_can_open_item(const Z8AirDropSession *sess, const Z8AdPbItem *item);

/* Resolve & validate Z8 DCF path (100NCZ_8, .JPG, NEF+JPEG->.JPG, .HIF, NEF+HEIF->.HIF) */
int z8_airdrop_resolve_dcf_file(const Z8AirDropSession *sess,
                                uint32_t handle,
                                uint32_t kinds,
                                uint64_t epoch,
                                const char *raw_dcf_path,
                                char out_resolved_path[48],
                                char out_basename[32],
                                uint8_t *out_format,
                                uint64_t *out_file_size);

/* Probe whether resolved still has native z8-extended Live Photo (.MOV/.MAN) or
 * Scheme A contiguous C30/C60/C120/CH JPEG burst neighbors (>= 5 frames). */
int z8_airdrop_probe_live_info(const Z8AirDropSession *sess,
                               uint32_t handle,
                               uint64_t epoch,
                               const char *resolved_still_path,
                               uint8_t fmt,
                               uint64_t still_size,
                               Z8AdLiveInfo *out_live);

/* Toggle between Live Photo (.pvt) and Still-only mode when live.kind != Z8_AD_LIVE_NONE */
int z8_airdrop_toggle_live_mode(Z8AirDropSession *sess);

/* Stream-verify external FWEXT\AIRDROP.BIN (A:\ then B:\ then NAND) into payload meta */
uint32_t z8_airdrop_load_external_payload(Z8AirDropSession *sess);

/* Session lifecycle & UI actions */
int z8_airdrop_open(Z8AirDropSession *sess);
void z8_airdrop_activate_item(Z8AirDropSession *sess, uint32_t item);
void z8_airdrop_back(Z8AirDropSession *sess);
void z8_airdrop_close(Z8AirDropSession *sess);
void z8_airdrop_step(Z8AirDropSession *sess);

/* System Event 7 shutdown / card change / mode preempt handler (bounded <= 400 ms) */
void z8_airdrop_on_system_event(Z8AirDropSession *sess, uint32_t event_id);
void z8_airdrop_system_event_global(uint32_t event_id);

/* Worker entry exposed for synchronous/threaded host test runners */
void z8_airdrop_worker_entry(struct z8_ad_worker *w);

#ifdef __cplusplus
}
#endif

#endif /* Z8_AIRDROP_STATE_H */
