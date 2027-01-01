/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Shared 256 KiB (0x40000) physical memory window between Nikon Z8 C3.11
 * RTOS MAIN and Linux userspace (/dev/oscom_memhelper), plus external
 * FWEXT\AIRDROP.BIN 48-byte blob header ABI.
 *
 * Binary-compatible superset of zr_ad_shm.h with:
 *   - ZR_AD_CMD_SHUTDOWN_EXIT = 5 (fast bounded <= 400 ms shutdown / preempt)
 *   - blob_flags bit 0 (Z8_AD_BLOB_FLAG_PLACEHOLDER_RADIO) safety check
 *   - Dual-source Apple Live Photo (.pvt) support:
 *       1) ZR_AD_XFER_LIVE_NATIVE (z8-extended modules/live-photo 100LIVE_/LIVE\)
 *       2) ZR_AD_XFER_LIVE_BURST  (Scheme A C30/C60/C120/CH burst -> H.264 .MOV)
 */
#ifndef Z8_AD_SHM_H
#define Z8_AD_SHM_H
#ifndef ZR_AD_SHM_H
#define ZR_AD_SHM_H
#endif

#include <stddef.h>
#include <stdint.h>

/*
 * Cacheline separation (64 B):
 *   0x00000..0x003ff : MAIN -> Linux control (MAIN cleans with dc cvac)
 *   0x00400..0x00fff : Linux -> MAIN status  (MAIN invalidates with dc ivac)
 *   0x10000..0x3ffff : MAIN -> Linux 192 KiB bulk data buffer (MAIN cleans)
 */
#define ZR_AD_SHM_MAGIC      0x4441525Au /* "ZRAD" */
#define Z8_AD_SHM_MAGIC      ZR_AD_SHM_MAGIC
#define ZR_AD_SHM_VERSION    2u
#define Z8_AD_SHM_VERSION    ZR_AD_SHM_VERSION
#define ZR_AD_SHM_SIZE       0x40000u    /* 256 KiB */
#define Z8_AD_SHM_SIZE       ZR_AD_SHM_SIZE
#define ZR_AD_DATA_OFFSET    0x10000u
#define Z8_AD_DATA_OFFSET    ZR_AD_DATA_OFFSET
#define ZR_AD_DATA_MAX       0x30000u    /* 192 KiB */
#define Z8_AD_DATA_MAX       ZR_AD_DATA_MAX
#define ZR_AD_MAX_PEERS      4u
#define Z8_AD_MAX_PEERS      ZR_AD_MAX_PEERS
#define Z8_AD_MAX_BURST_FRAMES 90u

enum zr_ad_cmd {
    ZR_AD_CMD_NONE          = 0,
    ZR_AD_CMD_BOOTSTRAP_TAR = 1,
    ZR_AD_CMD_START_SCAN    = 2,
    ZR_AD_CMD_SEND_FILE     = 3,
    ZR_AD_CMD_STOP_RESTORE  = 4,
    ZR_AD_CMD_SHUTDOWN_EXIT = 5
};

enum zr_ad_state {
    ZR_AD_ST_UNINIT         = 0,
    ZR_AD_ST_BOOT_READY     = 1,
    ZR_AD_ST_UNPACKED       = 2,
    ZR_AD_ST_LOADING_NEXMON = 3,
    ZR_AD_ST_SCANNING       = 4,
    ZR_AD_ST_ASKING         = 5,
    ZR_AD_ST_UPLOADING      = 6,
    ZR_AD_ST_DONE           = 7,
    ZR_AD_ST_DECLINED       = 8,
    ZR_AD_ST_LINK_LOST      = 9,
    ZR_AD_ST_ERROR          = 10,
    ZR_AD_ST_RESTORING      = 11,
    ZR_AD_ST_IDLE_STOCK     = 12,
    ZR_AD_ST_SYNTH_LIVE     = 13 /* Scheme A: receiving & H.264-encoding burst frames before /Ask */
};

enum zr_ad_err {
    ZR_AD_ERR_OK            = 0,
    ZR_AD_ERR_NO_TMPFS      = 1,
    ZR_AD_ERR_NO_WLAN       = 2,
    ZR_AD_ERR_INSMOD_FAIL   = 3,
    ZR_AD_ERR_MON_FAIL      = 4,
    ZR_AD_ERR_OWL_FAIL      = 5,
    ZR_AD_ERR_FW_HALT       = 6,
    ZR_AD_ERR_CONNECT_FAIL  = 7,
    ZR_AD_ERR_ASK_FAIL      = 8,
    ZR_AD_ERR_UPLOAD_FAIL   = 9,
    ZR_AD_ERR_SSL_FAIL      = 10,
    ZR_AD_ERR_LIVE_SYNTH    = 11
};

enum zr_ad_xfer_mode {
    ZR_AD_XFER_STILL        = 0, /* Single still image (.JPG or .HIF) */
    ZR_AD_XFER_LIVE_NATIVE  = 1, /* Native z8-extended Live Photo (.pvt: still + paired .MOV) */
    ZR_AD_XFER_LIVE_BURST   = 2  /* Scheme A: C30/C60/C120/CH burst synthesized Live Photo (.pvt) */
};

enum zr_ad_stream_stage {
    ZR_AD_STREAM_STILL       = 0, /* Streaming primary still photo [0 .. file_size) */
    ZR_AD_STREAM_NATIVE_MOV  = 1, /* Streaming native .MOV [0 .. mov_size) */
    ZR_AD_STREAM_BURST_FRAME = 2  /* Streaming burst sub-JPEG [0 .. burst_frame_size) */
};

/* Independent RTOS and Linux writers share these naturally aligned words.
 * Use acquire/release-capable accesses in C, including the sequence words
 * that publish a complete chunk. Cache clean/invalidate remains necessary.
 * The C++ view describes the wire format for offline consumers. */
#ifdef __cplusplus
#define ZR_AD_SHARED(T) T
#else
#define ZR_AD_SHARED(T) _Atomic(T)
#endif

struct zr_ad_peer_slot {
    ZR_AD_SHARED(char) display_upper[17]; /* Uppercase ASCII <= 16 chars + NUL for camera LCD */
    ZR_AD_SHARED(uint8_t) valid;
    ZR_AD_SHARED(uint16_t) port;
    ZR_AD_SHARED(uint8_t) ipv6[16];
};

struct zr_ad_main_ctrl {
    /* Legacy v2 prefix (offsets 0..111 unchanged) */
    ZR_AD_SHARED(uint32_t) magic;
    ZR_AD_SHARED(uint32_t) version;
    ZR_AD_SHARED(uint64_t) main_heartbeat;
    ZR_AD_SHARED(uint32_t) cmd;
    ZR_AD_SHARED(uint32_t) cmd_seq;
    ZR_AD_SHARED(uint32_t) abort_flag;
    ZR_AD_SHARED(uint32_t) ble_pulsed_seq;
    ZR_AD_SHARED(uint32_t) target_peer_idx;
    ZR_AD_SHARED(uint32_t) preferred_channel;
    ZR_AD_SHARED(uint64_t) file_size;
    ZR_AD_SHARED(char) file_name[32];
    ZR_AD_SHARED(uint32_t) prod_seq;
    ZR_AD_SHARED(uint32_t) prod_len;
    ZR_AD_SHARED(uint64_t) prod_offset;
    ZR_AD_SHARED(uint32_t) prod_eof;
    ZR_AD_SHARED(uint32_t) calibrated_phase;
    ZR_AD_SHARED(uint32_t) wl_regon_acked;
    ZR_AD_SHARED(uint32_t) ble_adv_state;

    /* Appended Live Photo & Burst Synthesis fields (offsets 112..199) */
    ZR_AD_SHARED(uint32_t) xfer_mode;             /* enum zr_ad_xfer_mode */
    ZR_AD_SHARED(uint32_t) stream_stage;          /* enum zr_ad_stream_stage */
    ZR_AD_SHARED(uint64_t) mov_size;              /* native .MOV byte size for ZR_AD_XFER_LIVE_NATIVE */
    ZR_AD_SHARED(uint64_t) live_still_time_us;    /* still display time in us (metadata.plist & live_mov) */
    ZR_AD_SHARED(char) live_uuid[40];         /* 36-char Apple ContentIdentifier UUID + NUL */
    ZR_AD_SHARED(uint8_t) live_patch_still_exif; /* 1 = patch still MakerNote 0x0011 in-flight with live_uuid */
    ZR_AD_SHARED(uint8_t) live_orient;           /* EXIF Orientation 1..8 for burst .MOV tkhd rotation */
    ZR_AD_SHARED(uint16_t) burst_frame_count;     /* total burst frames (5..90) */
    ZR_AD_SHARED(uint16_t) burst_key_idx;         /* index of selected still photo within burst (0..count-1) */
    ZR_AD_SHARED(uint16_t) burst_frame_idx;       /* current burst frame index being streamed (0..count-1) */
    ZR_AD_SHARED(uint32_t) burst_frame_size;      /* byte size of current burst frame sub-JPEG */
    ZR_AD_SHARED(uint64_t) burst_frame_pts_us;    /* monotonic timestamp (us) of current burst frame */
};

struct zr_ad_linux_stat {
    /* Legacy v2 prefix (offsets 0..215 unchanged) */
    ZR_AD_SHARED(uint64_t) linux_heartbeat;
    ZR_AD_SHARED(uint32_t) linux_state;
    ZR_AD_SHARED(uint32_t) cmd_ack_seq;
    ZR_AD_SHARED(uint32_t) err_code;
    ZR_AD_SHARED(uint32_t) ble_pulse_req;
    ZR_AD_SHARED(uint32_t) cons_seq;
    ZR_AD_SHARED(uint32_t) peer_count;
    ZR_AD_SHARED(uint64_t) bytes_sent;
    ZR_AD_SHARED(char) err_detail[24];    /* Uppercase ASCII <= 16 chars + NUL for camera LCD */
    struct zr_ad_peer_slot peers[ZR_AD_MAX_PEERS];
    ZR_AD_SHARED(uint32_t) wl_regon_req;
    ZR_AD_SHARED(uint32_t) wl_regon_mode;

    /* Appended Live Photo synthesis feedback (offsets 216..223) */
    ZR_AD_SHARED(uint32_t) synth_done_frames;
    ZR_AD_SHARED(uint32_t) synth_ready_frame;
};

#ifndef __cplusplus
_Static_assert(sizeof(struct zr_ad_peer_slot) == 36, "peer ABI");
_Static_assert(sizeof(struct zr_ad_main_ctrl) == 200, "main ABI");
_Static_assert(__builtin_offsetof(struct zr_ad_main_ctrl, xfer_mode) == 112, "transfer mode ABI");
_Static_assert(__builtin_offsetof(struct zr_ad_linux_stat, synth_done_frames) == 216, "synthesis ABI");
_Static_assert(__builtin_offsetof(struct zr_ad_main_ctrl, prod_seq) == 80, "producer ABI");
_Static_assert(__builtin_offsetof(struct zr_ad_linux_stat, cons_seq) == 24, "consumer ABI");
_Static_assert(__builtin_offsetof(struct zr_ad_linux_stat, peers) == 64, "peers ABI");
_Static_assert(sizeof(struct zr_ad_linux_stat) == 224, "status ABI");
#endif

#define ZR_AD_MAIN_PTR(base)  ((volatile struct zr_ad_main_ctrl *)((uint8_t *)(base) + 0x000u))
#define ZR_AD_LINUX_PTR(base) ((volatile struct zr_ad_linux_stat *)((uint8_t *)(base) + 0x400u))
#define ZR_AD_DATA_PTR(base)  ((uint8_t *)(base) + ZR_AD_DATA_OFFSET)

#define Z8_AD_MAIN_PTR(base)  ZR_AD_MAIN_PTR(base)
#define Z8_AD_LINUX_PTR(base) ZR_AD_LINUX_PTR(base)
#define Z8_AD_DATA_PTR(base)  ZR_AD_DATA_PTR(base)

/* AIRDROP.BIN blob constants & flags */
#define Z8_AD_STREAM_CHUNK_BYTES          0x20000u /* 128 KiB streaming chunk */
#define Z8_AD_BLOB_VERSION                1u
#define Z8_AD_BLOB_MAX_BOOT_SH            3900u
#define Z8_AD_BLOB_MAX_BLE_ADV            31u
#define Z8_AD_BLOB_BLE_PARMS_LEN          20u
#define Z8_AD_BLOB_FLAG_PLACEHOLDER_RADIO 1u
#define Z8_AD_BLOB_FLAG_LIVE_PHOTO        2u /* companion understands native and burst commands */
#define Z8_AD_BLOB_PLACEHOLDER_RADIO      Z8_AD_BLOB_FLAG_PLACEHOLDER_RADIO
#define Z8_AD_SHUTDOWN_BUDGET_US          400000u  /* <= 400 ms bounded exit */

struct share55_nor_blob_hdr {
    uint32_t magic;           /* ZR_AD_SHM_MAGIC (0x4441525A) */
    uint32_t version;         /* 1 */
    uint32_t ble_adv_off;     /* offset of BLE AirDrop AD data (27..30 B) */
    uint32_t ble_adv_len;     /* 27..31 */
    uint32_t ble_parms_off;   /* offset of 20-byte AIC_LeSetAdvertParms */
    uint32_t ble_parms_len;   /* 20 */
    uint32_t boot_sh_off;     /* offset of NUL-terminated bootstrap sh template */
    uint32_t boot_sh_len;     /* < 3900 */
    uint32_t tar_gz_off;      /* offset of linux_airdrop_payload.tar.gz */
    uint32_t tar_gz_len;
    uint32_t crc32;           /* CRC-32 of tar_gz payload */
    uint32_t blob_flags;      /* Z8_AD_BLOB_FLAG_* */
};

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(struct share55_nor_blob_hdr) == 48u,
               "share55_nor_blob_hdr must be 48 bytes");
_Static_assert(sizeof(struct zr_ad_main_ctrl) <= 0x400u,
               "zr_ad_main_ctrl must fit in 0x000..0x3ff cacheline region");
_Static_assert(sizeof(struct zr_ad_linux_stat) <= 0xC00u,
               "zr_ad_linux_stat must fit in 0x400..0xfff cacheline region");
#endif

#endif /* Z8_AD_SHM_H */
