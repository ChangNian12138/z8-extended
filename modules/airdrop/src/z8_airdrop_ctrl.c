/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Nikon Z8 AirDrop Multi-Session & Shutdown-Safe Controller + External
 * FWEXT\AIRDROP.BIN Streaming Loader (z8_airdrop_ctrl.c).
 *
 * Freestanding C11 (-ffreestanding -fno-builtin -mgeneral-regs-only):
 *   - Zero .data, zero .ai_ext, zero floating-point instructions
 *   - Zero 1.2 MiB embedded NOR blob: streams tar_gz in 128 KiB chunks
 *     directly from A:\FWEXT\AIRDROP.BIN, B:\FWEXT\AIRDROP.BIN, or NAND
 *   - Supports Z8 8-char DCF folders (100NCZ_8): .JPG, NEF+JPEG, .HIF, NEF+HEIF
 *   - Fixes upstream pt181 Bug #1 (multi-session SDIO phase, E_OBJ -41 task
 *     reap + pending_reopen, monotonic non-colliding cmd_seq)
 *   - Fixes upstream pt181 Bug #2 (System Event 7 shutdown & shutter half-press
 *     bounded <= 400 ms ZR_AD_CMD_SHUTDOWN_EXIT = 5 + sleep inhibit release)
 */
#include "z8_airdrop_state.h"

/* Opt in only with a v2 reader that accepts the entire shared data slot.
 * Keep loader, CRC and burst reads on the original stream cap. */
#ifndef Z8_AD_BODY_CHUNK_KIB
#define Z8_AD_BODY_CHUNK_KIB 192u
#endif
#if (Z8_AD_BODY_CHUNK_KIB) != 128 && (Z8_AD_BODY_CHUNK_KIB) != 160 && (Z8_AD_BODY_CHUNK_KIB) != 192
#error "Z8_AD_BODY_CHUNK_KIB must be 128, 160 or 192"
#endif
#define Z8_AD_BODY_CHUNK_BYTES ((Z8_AD_BODY_CHUNK_KIB) * 1024u)
_Static_assert(Z8_AD_BODY_CHUNK_BYTES <= ZR_AD_DATA_MAX &&
               ZR_AD_DATA_OFFSET + Z8_AD_BODY_CHUNK_BYTES <= ZR_AD_SHM_SIZE,
               "AirDrop body chunk exceeds the single data slot");

/* Uninitialized static default session -> placed strictly in .bss (0 B .data) */
static Z8AirDropSession g_z8_ad_default_sess;

/* ---- Freestanding byte/string helpers (no libc dependency, strict-align safe) ---- */

static void ad_memzero(void *dst, size_t n)
{
    volatile uint8_t *p = (volatile uint8_t *)dst;
    for (size_t i = 0u; i < n; ++i) {
        p[i] = 0u;
    }
}

static void ad_memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0u; i < n; ++i) {
        d[i] = s[i];
    }
}

static size_t ad_strnlen(const char *s, size_t cap)
{
    if (!s) return 0u;
    size_t i = 0u;
    while (i < cap && s[i] != '\0') {
        ++i;
    }
    return i;
}

static void ad_strlcpy(char *dst, const char *src, size_t cap)
{
    if (!dst || cap == 0u) return;
    size_t i = 0u;
    if (src) {
        while (i + 1u < cap && src[i] != '\0') {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

/* Single producer, single consumer. If a write overlaps the copy, the GUI
 * retains the last complete string until its next poll. Never wait on the
 * worker from the rendering or shutdown paths. */
static void ad_publish(Z8AdPublishedText *out, const char *src)
{
    uint32_t gen = __atomic_load_n(&out->generation, __ATOMIC_RELAXED);
    __atomic_store_n(&out->generation, gen + 1u, __ATOMIC_SEQ_CST);
    uint32_t i = 0;
    while (i < 16u && src[i]) {
        __atomic_store_n(&out->bytes[i], src[i], __ATOMIC_RELEASE);
        ++i;
    }
    __atomic_store_n(&out->bytes[i], 0, __ATOMIC_RELEASE);
    __atomic_store_n(&out->generation, gen + 2u, __ATOMIC_RELEASE);
}

static void ad_collect(char dst[17], const Z8AdPublishedText *in)
{
    char tmp[17];
    uint32_t gen = __atomic_load_n(&in->generation, __ATOMIC_ACQUIRE);
    if (gen & 1u) return;
    for (uint32_t i = 0; i < 16u; ++i) {
        tmp[i] = __atomic_load_n(&in->bytes[i], __ATOMIC_ACQUIRE);
        if (tmp[i] == 0) break;
    }
    tmp[16] = 0;
    if (gen == __atomic_load_n(&in->generation, __ATOMIC_ACQUIRE))
        ad_strlcpy(dst, tmp, 17u);
}

static int ad_streq16(const char *a, const char *b)
{
    for (uint32_t i = 0u; i < 16u; ++i) {
        if (a[i] != b[i]) return 0;
        if (a[i] == '\0') return 1;
    }
    return 1;
}

static void ad_read_shm_text_once(char dst[17], volatile const ZR_AD_SHARED(char) *src)
{
    uint32_t i = 0u;
    for (; i < 16u; ++i) {
        char c = src[i];
        dst[i] = c;
        if (c == '\0') break;
    }
    dst[i] = '\0';
}

/* Snapshot a fixed-ABI SHM ASCII string without changing struct zr_ad_linux_stat.
 * Retrying until two consecutive snapshots match prevents exposing torn strings
 * during concurrent Linux status updates. */
static void ad_read_shm_text(char dst[17], volatile const ZR_AD_SHARED(char) *src)
{
    char check[17];
    for (uint32_t attempt = 0u; attempt < 4u; ++attempt) {
        ad_read_shm_text_once(dst, src);
        ad_read_shm_text_once(check, src);
        if (ad_streq16(dst, check)) return;
    }
}

/* Publish the whole list before exposing any selectable rows. A busy
 * producer may defer a GUI refresh, but cannot expose a partially copied
 * name or associate the next generation's count with old rows. */
static void ad_publish_list(Z8AirDropSession *s,
                            volatile const struct zr_ad_linux_stat *ls,
                            uint32_t count, uint32_t diagnostic)
{
    uint32_t gen = __atomic_load_n(&s->names_sequence, __ATOMIC_RELAXED);
    __atomic_store_n(&s->names_sequence, gen + 1u, __ATOMIC_SEQ_CST);
    for (uint32_t i = 0; i < count; ++i) {
        char label[17];
        ad_read_shm_text(label, ls->peers[i].display_upper);
        for (uint32_t k = 0; k < 16u; ++k) {
            char c = label[k];
            __atomic_store_n(&s->names[i][k], c, __ATOMIC_RELEASE);
            if (c == 0) break;
        }
    }
    __atomic_store_n(&s->names_count, count | (diagnostic << 8), __ATOMIC_RELEASE);
    __atomic_store_n(&s->names_sequence, gen + 2u, __ATOMIC_RELEASE);
}

static int ad_collect_list(Z8AirDropSession *s)
{
    char tmp[Z8_AD_MAX_PEERS][17];
    uint32_t gen = __atomic_load_n(&s->names_sequence, __ATOMIC_ACQUIRE);
    if (gen & 1u) return 0;
    uint32_t value = __atomic_load_n(&s->names_count, __ATOMIC_ACQUIRE);
    uint32_t count = value & 255u;
    if (count > Z8_AD_MAX_PEERS) return 0;
    for (uint32_t i = 0; i < count; ++i) {
        for (uint32_t k = 0; k < 16u; ++k) {
            tmp[i][k] = __atomic_load_n(&s->names[i][k], __ATOMIC_ACQUIRE);
            if (tmp[i][k] == 0) break;
        }
        tmp[i][16] = 0;
    }
    if (gen != __atomic_load_n(&s->names_sequence, __ATOMIC_ACQUIRE)) return 0;
    int changed = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!ad_streq16(tmp[i], s->peers[i])) changed = 1;
        ad_strlcpy(s->peers[i], tmp[i], 17u);
    }
    __atomic_store_n(&s->diag_cnt, value >> 8 ? count : 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&s->peer_cnt, value >> 8 ? 0u : count, __ATOMIC_RELEASE);
    return changed;
}

static uint32_t ad_hash_str16(const char *s)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0u; i < 16u && s[i] != '\0'; ++i) {
        h ^= (uint32_t)(uint8_t)s[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t ad_load_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static char ad_upper(char c)
{
    if (c >= 'a' && c <= 'z') return (char)(c - ('a' - 'A'));
    return c;
}

static int ad_is_dcf_char(char c)
{
    return (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') ||
           (c == '_');
}

static uint32_t ad_crc32_update(uint32_t crc, const uint8_t *buf, uint32_t len)
{
    /* Reflected CRC-32. Row j advances nibble n through 4*(j+1)
     * zero bits using polynomial 0xedb88320. Keep the running state
     * uncomplemented until the caller has processed the final chunk. */
    static const uint32_t table[8][16] = {
        {
            0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
            0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
            0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
            0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu,
        },
        {
            0x00000000u, 0x77073096u, 0xee0e612cu, 0x990951bau,
            0x076dc419u, 0x706af48fu, 0xe963a535u, 0x9e6495a3u,
            0x0edb8832u, 0x79dcb8a4u, 0xe0d5e91eu, 0x97d2d988u,
            0x09b64c2bu, 0x7eb17cbdu, 0xe7b82d07u, 0x90bf1d91u,
        },
        {
            0x00000000u, 0x4ac21251u, 0x958424a2u, 0xdf4636f3u,
            0xf0794f05u, 0xbabb5d54u, 0x65fd6ba7u, 0x2f3f79f6u,
            0x3b83984bu, 0x71418a1au, 0xae07bce9u, 0xe4c5aeb8u,
            0xcbfad74eu, 0x8138c51fu, 0x5e7ef3ecu, 0x14bce1bdu,
        },
        {
            0x00000000u, 0x191b3141u, 0x32366282u, 0x2b2d53c3u,
            0x646cc504u, 0x7d77f445u, 0x565aa786u, 0x4f4196c7u,
            0xc8d98a08u, 0xd1c2bb49u, 0xfaefe88au, 0xe3f4d9cbu,
            0xacb54f0cu, 0xb5ae7e4du, 0x9e832d8eu, 0x87981ccfu,
        },
        {
            0x00000000u, 0x1c26a370u, 0x384d46e0u, 0x246be590u,
            0x709a8dc0u, 0x6cbc2eb0u, 0x48d7cb20u, 0x54f16850u,
            0xe1351b80u, 0xfd13b8f0u, 0xd9785d60u, 0xc55efe10u,
            0x91af9640u, 0x8d893530u, 0xa9e2d0a0u, 0xb5c473d0u,
        },
        {
            0x00000000u, 0x01c26a37u, 0x0384d46eu, 0x0246be59u,
            0x0709a8dcu, 0x06cbc2ebu, 0x048d7cb2u, 0x054f1685u,
            0x0e1351b8u, 0x0fd13b8fu, 0x0d9785d6u, 0x0c55efe1u,
            0x091af964u, 0x08d89353u, 0x0a9e2d0au, 0x0b5c473du,
        },
        {
            0x00000000u, 0x5019579fu, 0xa032af3eu, 0xf02bf8a1u,
            0x9b14583du, 0xcb0d0fa2u, 0x3b26f703u, 0x6b3fa09cu,
            0xed59b63bu, 0xbd40e1a4u, 0x4d6b1905u, 0x1d724e9au,
            0x764dee06u, 0x2654b999u, 0xd67f4138u, 0x866616a7u,
        },
        {
            0x00000000u, 0xb8bc6765u, 0xaa09c88bu, 0x12b5afeeu,
            0x8f629757u, 0x37def032u, 0x256b5fdcu, 0x9dd738b9u,
            0xc5b428efu, 0x7d084f8au, 0x6fbde064u, 0xd7018701u,
            0x4ad6bfb8u, 0xf26ad8ddu, 0xe0df7733u, 0x58631056u,
        },
    };
    while (len >= 4u) {
        /* Assemble in byte order without an aligned or host-endian load. */
        uint32_t word = (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) |
                        ((uint32_t)buf[2] << 16) | ((uint32_t)buf[3] << 24);
        uint32_t v = crc ^ word;
        crc = table[7][v & 15u] ^ table[6][(v >> 4) & 15u]
            ^ table[5][(v >> 8) & 15u] ^ table[4][(v >> 12) & 15u]
            ^ table[3][(v >> 16) & 15u] ^ table[2][(v >> 20) & 15u]
            ^ table[1][(v >> 24) & 15u] ^ table[0][v >> 28];
        buf += 4;
        len -= 4u;
    }
    while (len) {
        uint32_t v = crc ^ *buf++;
        crc = (crc >> 8) ^ table[1][v & 15u] ^ table[0][(v >> 4) & 15u];
        --len;
    }
    return crc;
}

/* ---- HAL safe wrappers ---- */

static uint64_t ad_now_us(const Z8AirDropSession *s)
{
    return (s && s->hal.now_us) ? s->hal.now_us(s->hal.ctx) : 1000ull;
}

static void ad_sleep_ms(const Z8AirDropSession *s, uint32_t ms)
{
    if (s && s->hal.sleep_ms) {
        s->hal.sleep_ms(s->hal.ctx, ms);
    }
}

static void ad_dcache_clean(const Z8AirDropSession *s, const void *p, uint32_t n)
{
    if (s && s->hal.dcache_clean && p && n) {
        s->hal.dcache_clean(s->hal.ctx, p, n);
    }
}

static void ad_dcache_inval(const Z8AirDropSession *s, void *p, uint32_t n)
{
    if (s && s->hal.dcache_inval && p && n) {
        s->hal.dcache_inval(s->hal.ctx, p, n);
    }
}

static uint32_t ad_is_preempted(const Z8AirDropSession *s)
{
    if (!s) return 1u;
    if (__atomic_load_n(&s->shutdown_req, __ATOMIC_ACQUIRE) != 0u) return 1u;
    if (s->hal.is_recording_or_halfpress &&
        s->hal.is_recording_or_halfpress(s->hal.ctx) != 0u) {
        return 1u;
    }
    return 0u;
}

static uint32_t ad_should_abort_worker(const Z8AirDropSession *s)
{
    if (!s) return 1u;
    if (__atomic_load_n(&s->want_run, __ATOMIC_ACQUIRE) == 0u) return 1u;
    return ad_is_preempted(s);
}

static void ad_notify_ui(Z8AirDropSession *s)
{
    if (!s) return;
    s->ui_refresh_again = 1u;
    if (s->hal.arm_ui_timer) {
        s->hal.arm_ui_timer(s->hal.ctx, Z8_AD_TICK_MS);
    }
    if (s->hal.request_ui_redraw) {
        s->hal.request_ui_redraw(s->hal.ctx);
    }
}

static void ad_release_sleep_inhibit_once(Z8AirDropSession *s)
{
    if (!s) return;
    if (__atomic_exchange_n(&s->sleep_inhibited, 0u, __ATOMIC_ACQ_REL) != 0u) {
        if (s->hal.sleep_allow) {
            s->hal.sleep_allow(s->hal.ctx, Z8_AD_SLEEP_BIT);
        }
    }
}

/* ---- Pure state machine core transitions ---- */

static int core_open(Z8AdCore *c, uint32_t handle, uint32_t kinds,
                     uint64_t fp, uint64_t epoch, uint64_t size)
{
    if (!c || c->state != Z8_AD_UI_OFF || !handle || !epoch) return 0;
    c->req.handle = handle;
    c->req.kinds  = kinds;
    c->req.fp     = fp;
    c->req.epoch  = epoch;
    c->req.size   = size;
    c->req.id     = 0u;
    c->sent       = 0ull;
    c->focus      = 0u;
    c->peer       = 0u;
    c->result     = Z8_AD_RES_NONE;
    __atomic_store_n(&c->state, (uint8_t)Z8_AD_UI_PICK, __ATOMIC_RELEASE);
    return 1;
}

static void core_finish(Z8AdCore *c, uint8_t result)
{
    c->result = result;
    c->focus  = 0u;
    __atomic_store_n(&c->state, (uint8_t)Z8_AD_UI_END, __ATOMIC_RELEASE);
}

static void core_pick(Z8AdCore *c, uint32_t peer)
{
    if (c->state != Z8_AD_UI_PICK || peer >= Z8_AD_MAX_PEERS) return;
    c->peer  = (uint8_t)peer;
    c->focus = 0u; /* Cancel focused first on D-pad for safety */
    __atomic_store_n(&c->state, (uint8_t)Z8_AD_UI_ASK, __ATOMIC_RELEASE);
}

static uint32_t core_confirm(Z8AdCore *c, uint64_t now)
{
    if (c->state != Z8_AD_UI_ASK) return 0u;
    if (c->live != 0u) {
        core_finish(c, Z8_AD_RES_BUSY);
        return 0u;
    }
    ++c->last;
    if (c->last == 0u) ++c->last;
    c->req.id = c->last;
    c->live   = c->last;
    c->cancel = 0u;
    c->sent   = 0ull;
    c->mark   = now;
    c->focus  = 0u;
    __atomic_store_n(&c->state, (uint8_t)Z8_AD_UI_WAIT, __ATOMIC_RELEASE);
    return c->req.id;
}

static void core_stop(Z8AdCore *c, uint8_t result)
{
    if (z8_airdrop_core_running(c)) {
        c->cancel = c->live;
        core_finish(c, result);
    } else if (c->state == Z8_AD_UI_PICK || c->state == Z8_AD_UI_ASK) {
        core_finish(c, result);
    }
}

static void core_back(Z8AdCore *c)
{
    if (z8_airdrop_core_running(c)) {
        core_stop(c, Z8_AD_RES_CANCELLED);
    } else if (c->state == Z8_AD_UI_ASK) {
        c->focus = c->peer;
        __atomic_store_n(&c->state, (uint8_t)Z8_AD_UI_PICK, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(&c->state, (uint8_t)Z8_AD_UI_OFF, __ATOMIC_RELEASE);
    }
}

static void core_leave(Z8AdCore *c, uint8_t reason)
{
    core_stop(c, reason);
    __atomic_store_n(&c->state, (uint8_t)Z8_AD_UI_OFF, __ATOMIC_RELEASE);
}

static void core_event(Z8AdCore *c, uint32_t id, uint32_t ev, uint64_t val, uint64_t now)
{
    if (!id || id != c->live) return;
    if (ev == Z8_AD_EV_RETIRED) {
        c->live   = 0u;
        c->cancel = 0u;
        if (z8_airdrop_core_running(c)) {
            core_finish(c, Z8_AD_RES_ERROR);
        }
        return;
    }
    if (!z8_airdrop_core_running(c) || c->cancel != 0u || id != c->req.id) return;
    if (ev == Z8_AD_EV_DECLINE) {
        core_finish(c, Z8_AD_RES_DECLINED);
        return;
    }
    if (ev == Z8_AD_EV_NEEDS_LIVE_PAYLOAD) {
        core_finish(c, Z8_AD_RES_NEEDS_LIVE_PAYLOAD);
        return;
    }
    if (ev == Z8_AD_EV_LINK) {
        core_finish(c, Z8_AD_RES_LINK);
        return;
    }
    if (ev == Z8_AD_EV_SYNTH && c->state == Z8_AD_UI_WAIT) {
        /* Only the UI thread owns the timeout clock. */
        c->mark = now;
        return;
    }
    if (ev == Z8_AD_EV_ACCEPT && c->state == Z8_AD_UI_WAIT) {
        if (val == 0ull || (c->req.size != 0ull && c->req.size != val)) {
            c->cancel = id;
            core_finish(c, Z8_AD_RES_ERROR);
            return;
        }
        c->req.size = val;
        c->mark     = now;
        __atomic_store_n(&c->state, (uint8_t)Z8_AD_UI_SEND, __ATOMIC_RELEASE);
        return;
    }
    if (c->state == Z8_AD_UI_SEND && ev == Z8_AD_EV_PROGRESS) {
        if (val < c->sent) return;
        if (val <= c->req.size) {
            if (val > c->sent) c->mark = now;
            c->sent = val;
            return;
        }
    }
    if (c->state == Z8_AD_UI_SEND && ev == Z8_AD_EV_DONE && c->sent == c->req.size) {
        core_finish(c, Z8_AD_RES_DONE);
        return;
    }
    c->cancel = id;
    core_finish(c, Z8_AD_RES_ERROR);
}

static void core_tick(Z8AdCore *c, uint64_t now, uint32_t media_same)
{
    if (c->state == Z8_AD_UI_OFF || c->state == Z8_AD_UI_END) return;
    if (!media_same) {
        core_stop(c, Z8_AD_RES_CARD);
        return;
    }
    if ((c->state == Z8_AD_UI_WAIT && (now - c->mark) >= Z8_AD_ACCEPT_TIMEOUT_US) ||
        (c->state == Z8_AD_UI_SEND && (now - c->mark) >= Z8_AD_STALL_TIMEOUT_US)) {
        core_stop(c, Z8_AD_RES_TIMEOUT);
    }
}

/* ---- Lock-free SPSC event queue (worker -> GUI) ---- */

/* The worker is the only producer. A delayed GUI can only make more
 * space after this check. Never edit events it might already be reading. */
static int ad_room_for_update(const Z8AirDropSession *s, uint32_t reserve)
{
    uint32_t head = __atomic_load_n(&s->ev_head, __ATOMIC_RELAXED);
    uint32_t tail = __atomic_load_n(&s->ev_tail, __ATOMIC_ACQUIRE);
    return head - tail < Z8_AD_EV_RING_CAP - reserve;
}

static void ad_post_event(Z8AirDropSession *s, uint32_t id, uint32_t kind, uint64_t value)
{
    for (uint32_t spin = 0u; spin < 40u; ++spin) {
        uint32_t head = __atomic_load_n(&s->ev_head, __ATOMIC_RELAXED);
        uint32_t tail = __atomic_load_n(&s->ev_tail, __ATOMIC_ACQUIRE);
        /* Only one request can be live. Reserve a slot for its retirement
         * instead of overwriting an unread event when the GUI is busy. */
        uint32_t limit = Z8_AD_EV_RING_CAP - (kind != Z8_AD_EV_RETIRED);
        if ((head - tail) < limit) {
            uint32_t slot = head & (Z8_AD_EV_RING_CAP - 1u);
            s->ev_ring[slot].id    = id;
            s->ev_ring[slot].kind  = kind;
            s->ev_ring[slot].value = value;
            __atomic_store_n(&s->ev_head, head + 1u, __ATOMIC_RELEASE);
            return;
        }
        if (ad_is_preempted(s)) break;
        ad_sleep_ms(s, 5u);
    }
}

/* Publish the result and release of a job in ONE queue entry, after the
 * photo descriptor is closed. Otherwise a GUI poll can present Done before
 * the old request retires, and a rapid close/reopen sees a live request. */
static void ad_retire_job(Z8AirDropSession *s, uint32_t id, uint32_t result)
{
    __atomic_store_n(&s->req_id, 0u, __ATOMIC_RELEASE);
    ad_post_event(s, id, Z8_AD_EV_RETIRED, result);
}

static void ad_drain_events(Z8AirDropSession *s, uint64_t now)
{
    for (uint32_t n = 0u; n < Z8_AD_EV_RING_CAP; ++n) {
        uint32_t tail = __atomic_load_n(&s->ev_tail, __ATOMIC_RELAXED);
        uint32_t head = __atomic_load_n(&s->ev_head, __ATOMIC_ACQUIRE);
        if (tail == head) break;
        uint32_t slot = tail & (Z8_AD_EV_RING_CAP - 1u);
        Z8AdEventSlot ev;
        ev.id    = s->ev_ring[slot].id;
        ev.kind  = s->ev_ring[slot].kind;
        ev.value = s->ev_ring[slot].value;
        __atomic_store_n(&s->ev_tail, tail + 1u, __ATOMIC_RELEASE);
        if (ev.kind == Z8_AD_EV_RETIRED && ev.value)
            core_event(&s->core, ev.id, (uint32_t)ev.value, 0ull, now);
        core_event(&s->core, ev.id, ev.kind, ev.value, now);
    }
}

/* ---- Monotonic non-colliding shared-memory command issuer (Fixes Bug #1) ---- */

static void ad_cmd_lock_acquire(Z8AirDropSession *s)
{
    while (__atomic_exchange_n(&s->cmd_lock, 1u, __ATOMIC_ACQUIRE) != 0u) {
        /* short spin between GUI shutdown hook and worker thread */
    }
}

static void ad_cmd_lock_release(Z8AirDropSession *s)
{
    __atomic_store_n(&s->cmd_lock, 0u, __ATOMIC_RELEASE);
}

static void ad_bump_heartbeat(volatile struct zr_ad_main_ctrl *mc)
{
    mc->main_heartbeat += 1ull;
}

static void ad_set_abort_flag(Z8AirDropSession *s,
                              volatile struct zr_ad_main_ctrl *mc)
{
    ad_cmd_lock_acquire(s);
    mc->abort_flag = 1u;
    ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
    ad_cmd_lock_release(s);
}

static uint32_t ad_issue_shm_cmd(Z8AirDropSession *s,
                                 volatile struct zr_ad_main_ctrl *mc,
                                 volatile struct zr_ad_linux_stat *ls,
                                 uint32_t cmd,
                                 uint32_t set_abort)
{
    ad_cmd_lock_acquire(s);
    /* A half-press can reach the worker and the GUI in either order.
     * Reuse the published EXIT and its ACK for this worker. A second EXIT
     * may never be acknowledged once the daemon has already exited. */
    if (cmd == ZR_AD_CMD_SHUTDOWN_EXIT) {
        uint32_t prev = s->last_shutdown_cmd_seq;
        if (prev && mc->cmd_seq == prev && mc->cmd == cmd && mc->abort_flag) {
            ad_cmd_lock_release(s);
            return prev;
        }
    } else if (__atomic_load_n(&s->shutdown_req, __ATOMIC_ACQUIRE) ||
               mc->cmd == ZR_AD_CMD_SHUTDOWN_EXIT ||
               (cmd == ZR_AD_CMD_SEND_FILE &&
                __atomic_load_n(&s->cancel_id, __ATOMIC_ACQUIRE)) ||
               (cmd != ZR_AD_CMD_STOP_RESTORE &&
                !__atomic_load_n(&s->want_run, __ATOMIC_ACQUIRE))) {
        /* Neither a late scan/send nor normal close may supersede EXIT. */
        ad_cmd_lock_release(s);
        return 0u;
    }
    if (ls) {
        ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
    }
    uint32_t ack = ls ? ls->cmd_ack_seq : 0u;
    uint32_t seq = s->next_cmd_seq;
    if (seq < mc->cmd_seq) {
        seq = mc->cmd_seq;
    }
    ++seq;
    if (seq == 0u) seq = 1u;
    if (seq == ack) {
        ++seq;
        if (seq == 0u) seq = 1u;
    }
    s->next_cmd_seq = seq;

    if (cmd == ZR_AD_CMD_SHUTDOWN_EXIT) s->last_shutdown_cmd_seq = seq;
    mc->abort_flag = set_abort;
    mc->cmd = cmd;
    /* Clean full command payload struct BEFORE publishing cmd_seq */
    ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
    __atomic_thread_fence(__ATOMIC_RELEASE);

    mc->cmd_seq = seq;
    ad_bump_heartbeat(mc);
    ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
    ad_cmd_lock_release(s);
    return seq;
}

/* ---- Session initialization ---- */

Z8AirDropSession *z8_airdrop_default_session(void)
{
    return &g_z8_ad_default_sess;
}

void z8_airdrop_session_init(Z8AirDropSession *sess, const Z8AdHal *hal)
{
    if (!sess) return;
    ad_memzero(sess, sizeof(*sess));
    if (hal) {
        ad_memcpy(&sess->hal, hal, sizeof(*hal));
    } else {
        sess->hal.backend_mode = Z8_AD_DEFAULT_BACKEND_MODE;
        sess->hal.is_real_hw   = Z8_AD_DEFAULT_IS_REAL_HW;
        z8_ad_keymap_init_default(&sess->hal.keymap);
    }
    if (sess->hal.keymap.up == 0u && sess->hal.keymap.ok_primary == 0u) {
        z8_ad_keymap_init_default(&sess->hal.keymap);
    }
    __atomic_store_n(&sess->output_target,
                     sess->hal.get_active_display_target
                         ? sess->hal.get_active_display_target(sess->hal.ctx)
                         : Z8_AD_TARGET_LCD,
                     __ATOMIC_RELEASE);
    sess->output_epoch  = 1u;
    sess->next_cmd_seq  = 0u;

    /* Default realistic QEMU 11.1.1 SIM_BACKEND peers & timings */
    sess->sim.scan_ready_us      = 300000u;
    sess->sim.ask_answer_us      = 500000u;
    sess->sim.upload_duration_us = 1600000u;
    sess->sim.peer_count         = 4u;
    ad_strlcpy(sess->sim.peer_names[0], "MACBOOK PRO", 17u);
    ad_strlcpy(sess->sim.peer_names[1], "MAC STUDIO",  17u);
    ad_strlcpy(sess->sim.peer_names[2], "IMAC M4",     17u);
    ad_strlcpy(sess->sim.peer_names[3], "MAC MINI",    17u);
    sess->sim.peer_mode[0] = Z8_AD_SIM_PEER_ACCEPT;
    sess->sim.peer_mode[1] = Z8_AD_SIM_PEER_ACCEPT;
    sess->sim.peer_mode[2] = Z8_AD_SIM_PEER_DECLINE;
    sess->sim.peer_mode[3] = Z8_AD_SIM_PEER_LINK_LOSS;

    sess->initialized = 1u;
}

int z8_airdrop_is_open(const Z8AirDropSession *sess)
{
    if (!sess || !sess->initialized) return 0;
    return __atomic_load_n(&sess->core.state, __ATOMIC_ACQUIRE) != Z8_AD_UI_OFF;
}

int z8_airdrop_can_open_item(const Z8AirDropSession *sess, const Z8AdPbItem *item)
{
    if (!sess || !sess->initialized || !item) return 0;
    if (__atomic_load_n(&sess->standby_latched, __ATOMIC_ACQUIRE) != 0u) return 0;
    if (ad_is_preempted(sess)) return 0;
    if (!item->view_active || !item->handle || (item->handle >> 31) != 0u) return 0;
    if (!z8_airdrop_kinds_ok(item->kinds)) return 0;
    uint32_t slot = (item->handle >> 29) & 3u;
    if (slot > 1u) return 0;
    if (sess->hal.card_is_ok && !sess->hal.card_is_ok(sess->hal.ctx, slot)) return 0;
    return 1;
}

/* ---- Z8 DCF Path Validation & Sibling Format Resolution (.JPG, NEF+JPEG, .HIF) ---- */

static int ad_stat_file_size(const Z8AirDropSession *sess, const char *path, uint64_t *out_sz)
{
    if (sess->hal.vfs_stat_size) {
        uint64_t sz = 0ull;
        if (sess->hal.vfs_stat_size(sess->hal.ctx, path, &sz) == 0 && sz > 0ull) {
            *out_sz = sz;
            return 0;
        }
        return -1;
    }
    if (!sess->hal.vfs_open || !sess->hal.vfs_seek64 || !sess->hal.vfs_close) {
        return -1;
    }
    int32_t fd = sess->hal.vfs_open(sess->hal.ctx, path, Z8_AD_VFS_O_RDONLY);
    if (fd < 0) return -1;
    uint64_t sz = 0ull;
    int rc = sess->hal.vfs_seek64(sess->hal.ctx, fd, 0, Z8_AD_VFS_SEEK_END, &sz);
    (void)sess->hal.vfs_close(sess->hal.ctx, fd);
    if (rc != 0 || sz == 0ull) return -1;
    *out_sz = sz;
    return 0;
}

int z8_airdrop_resolve_dcf_file(const Z8AirDropSession *sess,
                                uint32_t handle,
                                uint32_t kinds,
                                uint64_t epoch,
                                const char *raw_dcf_path,
                                char out_resolved_path[48],
                                char out_basename[32],
                                uint8_t *out_format,
                                uint64_t *out_file_size)
{
    if (!sess || !raw_dcf_path || !out_resolved_path ||
        !out_basename || !out_format || !out_file_size) {
        return -1;
    }
    *out_format = Z8_AD_FMT_NONE;
    *out_file_size = 0ull;
    out_resolved_path[0] = '\0';
    out_basename[0] = '\0';

    uint32_t slot = (handle >> 29) & 3u;
    if (slot > 1u || !z8_airdrop_kinds_ok(kinds) || ad_is_preempted(sess)) {
        return -1;
    }
    if (sess->hal.card_is_ok && !sess->hal.card_is_ok(sess->hal.ctx, slot)) {
        return -1;
    }
    if (sess->hal.media_same_epoch &&
        !sess->hal.media_same_epoch(sess->hal.ctx, slot, epoch)) {
        return -1;
    }

    char path[48];
    size_t n = ad_strnlen(raw_dcf_path, 47u);
    if (n < 27u || n >= 47u) return -1;
    for (size_t i = 0u; i < n; ++i) {
        path[i] = raw_dcf_path[i];
    }
    path[n] = '\0';

    /* Validate "<A|B>:\DCIM\<100..999><3..5 DCF chars>\<8 DCF stem>.<EXT>"
     * Standard Nikon Z8 8-char DCF folder: "A:\DCIM\100NCZ_8\DSC_0001.JPG" */
    if (ad_upper(path[0]) != (char)('A' + slot) ||
        path[1] != ':' || path[2] != '\\' ||
        ad_upper(path[3]) != 'D' || ad_upper(path[4]) != 'C' ||
        ad_upper(path[5]) != 'I' || ad_upper(path[6]) != 'M' ||
        path[7] != '\\') {
        return -1;
    }
    path[0] = (char)('A' + slot);
    path[3] = 'D'; path[4] = 'C'; path[5] = 'I'; path[6] = 'M';

    uint32_t folder = 0u;
    for (uint32_t i = 8u; i < 11u; ++i) {
        if (path[i] < '0' || path[i] > '9') return -1;
        folder = folder * 10u + (uint32_t)(path[i] - '0');
    }
    uint32_t expected_folder = (handle >> 19) & 0x3FFu;
    if (folder < 100u || folder > 999u) return -1;
    if (expected_folder >= 100u && folder != expected_folder) return -1;

    uint32_t slash = 0u;
    for (uint32_t i = 11u; i <= 16u && i < (uint32_t)n; ++i) {
        if (path[i] == '\\') {
            slash = i;
            break;
        }
        char uc = ad_upper(path[i]);
        if (!ad_is_dcf_char(uc)) return -1;
        path[i] = uc;
    }
    if (slash < 14u || slash > 16u) return -1;

    if ((uint32_t)n != slash + 13u || path[n - 4u] != '.') return -1;
    for (uint32_t i = slash + 1u; i < (uint32_t)n - 4u; ++i) {
        char uc = ad_upper(path[i]);
        if (!ad_is_dcf_char(uc)) return -1;
        path[i] = uc;
    }

    char e0 = ad_upper(path[n - 3u]);
    char e1 = ad_upper(path[n - 2u]);
    char e2 = ad_upper(path[n - 1u]);
    uint8_t fmt = Z8_AD_FMT_NONE;

    if (e0 == 'J' && e1 == 'P' && e2 == 'G') {
        if ((kinds & Z8_AD_KIND_JPEG) == 0u) return -1;
        path[n - 3u] = 'J'; path[n - 2u] = 'P'; path[n - 1u] = 'G';
        fmt = Z8_AD_FMT_JPEG;
    } else if (e0 == 'H' && e1 == 'I' && e2 == 'F') {
        if ((kinds & Z8_AD_KIND_HEIF) == 0u) return -1;
        path[n - 3u] = 'H'; path[n - 2u] = 'I'; path[n - 1u] = 'F';
        fmt = Z8_AD_FMT_HEIF;
    } else if (e0 == 'N' && e1 == 'E' && e2 == 'F') {
        if ((kinds & Z8_AD_KIND_JPEG) != 0u) {
            path[n - 3u] = 'J'; path[n - 2u] = 'P'; path[n - 1u] = 'G';
            fmt = Z8_AD_FMT_JPEG;
        } else if ((kinds & Z8_AD_KIND_HEIF) != 0u) {
            path[n - 3u] = 'H'; path[n - 2u] = 'I'; path[n - 1u] = 'F';
            fmt = Z8_AD_FMT_HEIF;
        } else {
            return -1;
        }
    } else {
        return -1;
    }

    uint64_t fsz = 0ull;
    if (ad_stat_file_size(sess, path, &fsz) != 0 || fsz == 0ull) {
        return -1;
    }
    if (sess->hal.media_same_epoch &&
        !sess->hal.media_same_epoch(sess->hal.ctx, slot, epoch)) {
        return -1;
    }

    ad_strlcpy(out_resolved_path, path, 48u);
    ad_strlcpy(out_basename, path + slash + 1u, 32u);
    *out_format = fmt;
    *out_file_size = fsz;
    return 0;
}

/* ---- Dual-Source Live Photo & Scheme A Burst Detector ---- */

static uint16_t ad_tiff_u16(const uint8_t *p, int le)
{
    return le ? (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8))
              : (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t ad_tiff_u32(const uint8_t *p, int le)
{
    return le ? ((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24))
              : (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                 ((uint32_t)p[2] << 8) | (uint32_t)p[3]);
}

static int ad_is_valid_uuid36(const char *u)
{
    if (!u) return 0;
    for (uint32_t i = 0u; i < 36u; ++i) {
        char c = u[i];
        if (i == 8u || i == 13u || i == 18u || i == 23u) {
            if (c != '-') return 0;
        } else {
            int hex = (c >= '0' && c <= '9') ||
                      (c >= 'a' && c <= 'f') ||
                      (c >= 'A' && c <= 'F');
            if (!hex) return 0;
        }
    }
    return 1;
}

static int ad_read_file_slice(const Z8AirDropSession *s,
                              const char *path,
                              uint64_t off,
                              void *buf,
                              uint32_t cap,
                              uint32_t *out_got)
{
    if (!s || !s->hal.vfs_open || !s->hal.vfs_read || !s->hal.vfs_close) return -1;
    int32_t fd = s->hal.vfs_open(s->hal.ctx, path, Z8_AD_VFS_O_RDONLY);
    if (fd < 0) return -1;
    if (off > 0ull) {
        uint64_t pos = 0ull;
        if (!s->hal.vfs_seek64 ||
            s->hal.vfs_seek64(s->hal.ctx, fd, (int64_t)off, Z8_AD_VFS_SEEK_SET, &pos) != 0 ||
            pos != off) {
            (void)s->hal.vfs_close(s->hal.ctx, fd);
            return -1;
        }
    }
    uint32_t got = 0u;
    int rc = s->hal.vfs_read(s->hal.ctx, fd, buf, cap, &got);
    (void)s->hal.vfs_close(s->hal.ctx, fd);
    if (rc != 0 || got > cap) return -1;
    if (out_got) *out_got = got;
    return 0;
}

static int ad_bytes_equal(const void *a, const void *b, size_t n)
{
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (size_t i = 0; i < n; ++i) if (x[i] != y[i]) return 0;
    return 1;
}

static int ad_matches_path(const char *field, size_t n, const char *expected)
{
    if (ad_strnlen(expected, 48u) != n) return 0;
    for (size_t j = 0u; j < n; ++j) {
        char c = field[j] == '/' ? '\\' : ad_upper(field[j]);
        if (c != expected[j]) return 0;
    }
    return 1;
}

/* Bind to the selected DCF object. The manifest is evidence, never a path
 * to open. Older and twin-card transactions omit mov= and use LIVE\. */
static int ad_parse_manifest_text(const Z8AirDropSession *s,
                                  const char *txt, uint32_t len,
                                  const char *still, uint64_t still_size,
                                  const char *mov_100, char out_uuid[40])
{
    uint32_t seen = 0u;
    uint64_t expected_size = still_size, size = 0u;
    if (!len || txt[len - 1u] != '\n') return -1;
    for (uint32_t i = 0u; i < len;) {
        uint32_t ls = i;
        while (i < len && txt[i] != '\n' && txt[i] != '\r') ++i;
        uint32_t ll = i - ls;
        while (i < len && (txt[i] == '\n' || txt[i] == '\r')) ++i;
        const char *line = txt + ls;
        uint32_t bit;
        if (ll >= 7u && ad_bytes_equal(line, "native=", 7u)) {
            bit = 1u;
            if (!ad_matches_path(line + 7u, ll - 7u, still)) {
                /* NEF-triggered capture may register a companion JPEG. */
                char nef[48];
                size_t n = ad_strnlen(still, sizeof(nef));
                if (n < 4u || n >= sizeof(nef)) return -1;
                ad_memcpy(nef, still, n - 3u);
                ad_memcpy(nef + n - 3u, "NEF", 4u);
                if (!ad_matches_path(line + 7u, ll - 7u, nef) ||
                    ad_stat_file_size(s, nef, &expected_size)) return -1;
            }
        } else if (ll > 5u && ll <= 25u && ad_bytes_equal(line, "size=", 5u)) {
            bit = 2u;
            for (uint32_t j = 5u; j < ll; ++j) {
                unsigned d = (unsigned)(line[j] - '0');
                if (d > 9u || size > (UINT64_MAX - d) / 10u) return -1;
                size = size * 10u + d;
            }
        } else if (ll == 41u && ad_bytes_equal(line, "uuid=", 5u) &&
                   ad_is_valid_uuid36(line + 5u)) {
            bit = 4u;
            ad_memcpy(out_uuid, line + 5u, 36u);
            out_uuid[36] = '\0';
        } else if (ll > 4u && ad_bytes_equal(line, "mov=", 4u) &&
                   ad_matches_path(line + 4u, ll - 4u, mov_100)) {
            bit = 8u;
        } else if (ll > 18u && ad_bytes_equal(line, "volume_generation=", 18u)) {
            bit = 16u;
            for (uint32_t j = 18u; j < ll; ++j)
                if (line[j] < '0' || line[j] > '9') return -1;
        } else {
            return -1;
        }
        if (seen & bit) return -1;
        seen |= bit;
    }
    if ((seen & 7u) != 7u || size != expected_size) return -1;
    return (seen & 8u) ? 1 : 0;
}

/* Match the content.identifier and metadata track emitted by live_mov.c.
 * A filename can be reused after DCF rollover, even on the same card. */
static int ad_match_mov_tail(const Z8AirDropSession *s, const char *path,
                             uint64_t size, const char *uuid, uint64_t *still_us)
{
    static const char ident[] = "com.apple.quicktime.content.identifier";
    uint8_t tail[1024];
    uint64_t off = size > sizeof(tail) ? size - sizeof(tail) : 0ull;
    uint32_t got = 0u;
    if (size > UINT32_MAX || ad_read_file_slice(s, path, off, tail, sizeof(tail), &got) ||
        got != size - off) return 0;
    for (uint32_t i = 0u; i + 106u <= got; ++i) {
        if (tail[i] != 'c' || !ad_bytes_equal(tail + i, ident, sizeof(ident) - 1u)) continue;
        if (ad_tiff_u32(tail + i + 54u, 0) != 52u ||
            !ad_bytes_equal(tail + i + 58u, "data", 4u) ||
            ad_tiff_u32(tail + i + 62u, 0) != 1u ||
            !ad_bytes_equal(tail + i + 70u, uuid, 36u)) return 0;
        for (i += 106u; i + 28u <= got; ++i) {
            if (!ad_bytes_equal(tail + i + 4u, "elst", 4u) ||
                ad_tiff_u32(tail + i + 8u, 0) != 0u) continue;
            uint32_t count = ad_tiff_u32(tail + i + 12u, 0);
            if (count == 1u && ad_tiff_u32(tail + i, 0) == 28u &&
                ad_tiff_u32(tail + i + 20u, 0) == 0u) {
                *still_us = 0u;
                return 1;
            }
            if (count == 2u && i + 40u <= got && ad_tiff_u32(tail + i, 0) == 40u &&
                ad_tiff_u32(tail + i + 20u, 0) == UINT32_MAX) {
                *still_us = ad_tiff_u32(tail + i + 16u, 0);
                return *still_us <= 60000000u;
            }
            return 0;
        }
        return 0;
    }
    return 0;
}

static int ad_parse_2d(const char *p, uint32_t *out)
{
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return -1;
    *out = (uint32_t)(p[0] - '0') * 10u + (uint32_t)(p[1] - '0');
    return 0;
}

static int ad_parse_exif_datetime_ms(const char *dt20,
                                     const char *subsec,
                                     uint32_t subsec_cnt,
                                     int64_t *out_ms)
{
    /* "YYYY:MM:DD HH:MM:SS" -> pure integer civil days * 86400000 + ms */
    uint32_t yh = 0u, yl = 0u, mo = 0u, dy = 0u, hh = 0u, mm = 0u, ss = 0u;
    if (ad_parse_2d(dt20 + 0, &yh) != 0 || ad_parse_2d(dt20 + 2, &yl) != 0 ||
        dt20[4] != ':' || ad_parse_2d(dt20 + 5, &mo) != 0 ||
        dt20[7] != ':' || ad_parse_2d(dt20 + 8, &dy) != 0 ||
        (dt20[10] != ' ' && dt20[10] != 'T') ||
        ad_parse_2d(dt20 + 11, &hh) != 0 || dt20[13] != ':' ||
        ad_parse_2d(dt20 + 14, &mm) != 0 || dt20[16] != ':' ||
        ad_parse_2d(dt20 + 17, &ss) != 0) {
        return -1;
    }
    int32_t y = (int32_t)(yh * 100u + yl);
    if (y < 2000 || y > 2100 || mo < 1u || mo > 12u || dy < 1u || dy > 31u ||
        hh > 23u || mm > 59u || ss > 59u) {
        return -1;
    }
    static const uint8_t month_days[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int leap = (y % 4 == 0) && (y % 100 != 0 || y % 400 == 0);
    if (dy > (uint32_t)month_days[mo - 1u] + (mo == 2u && leap)) return -1;
    int32_t adj_y = y - (mo <= 2u ? 1 : 0);
    int32_t era   = (adj_y >= 0 ? adj_y : adj_y - 399) / 400;
    uint32_t yoe  = (uint32_t)(adj_y - era * 400);
    uint32_t mp   = mo + (mo > 2u ? (uint32_t)-3 : 9u);
    uint32_t doy  = (153u * mp + 2u) / 5u + dy - 1u;
    uint32_t doe  = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    int64_t days  = (int64_t)era * 146097ll + (int64_t)doe - 719468ll;
    int64_t sec   = days * 86400ll + (int64_t)hh * 3600ll + (int64_t)mm * 60ll + (int64_t)ss;

    uint32_t sms = 0u, digits = 0u;
    if (subsec) {
        for (uint32_t i = 0u; i < subsec_cnt && i < 3u; ++i) {
            char c = subsec[i];
            if (c < '0' || c > '9') break;
            sms = sms * 10u + (uint32_t)(c - '0');
            ++digits;
        }
    }
    if (!digits || (digits < 3u && digits < subsec_cnt && subsec[digits])) return -1;
    if (digits == 1u) sms *= 100u;
    else if (digits == 2u) sms *= 10u;
    *out_ms = sec * 1000ll + (int64_t)sms;
    return 0;
}

static int ad_jpeg_read_exif_info(const Z8AirDropSession *s,
                                  const char *jpg_path,
                                  uint8_t *buf,
                                  uint32_t buf_cap,
                                  int64_t *out_ms,
                                  uint8_t *out_orient,
                                  int *out_has_makernote)
{
    uint32_t got = 0u;
    if (!buf || buf_cap < 64u ||
        ad_read_file_slice(s, jpg_path, 0ull, buf, buf_cap, &got) != 0 ||
        got < 64u || buf[0] != 0xFFu || buf[1] != 0xD8u) {
        return -1;
    }

    *out_orient = 1u;
    *out_has_makernote = 0;

    uint32_t pos = 2u;
    while (pos + 4u <= got) {
        if (buf[pos] != 0xFFu) return -1;
        while (pos < got && buf[pos] == 0xFFu) ++pos;
        if (pos >= got) return -1;
        uint8_t m = buf[pos++];
        if (m == 0xDAu || m == 0xD9u) break;
        if (m == 0x00u || (m >= 0xD0u && m <= 0xD8u)) continue;
        if (pos + 2u > got) return -1;
        uint32_t slen = ((uint32_t)buf[pos] << 8) | buf[pos + 1u];
        if (slen < 2u) return -1;
        if (m == 0xE1u && slen >= 8u && pos + 8u < got &&
            buf[pos + 2u] == 'E' && buf[pos + 3u] == 'x' &&
            buf[pos + 4u] == 'i' && buf[pos + 5u] == 'f' &&
            buf[pos + 6u] == 0u  && buf[pos + 7u] == 0u) {
            uint32_t tbase = pos + 8u;
            uint32_t tcap  = (pos + slen <= got) ? (slen - 8u) : (got - tbase);
            if (tcap < 16u) return -1;
            const uint8_t *t = buf + tbase;
            int le = (t[0] == 'I' && t[1] == 'I');
            if (!le && !(t[0] == 'M' && t[1] == 'M')) return -1;
            if (ad_tiff_u16(t + 2u, le) != 42u) return -1;
            uint32_t ifd0 = ad_tiff_u32(t + 4u, le);
            if (ifd0 > tcap - 2u) return -1;
            uint32_t cnt0 = ad_tiff_u16(t + ifd0, le);
            uint32_t exif_off = 0u;
            for (uint32_t i = 0u; i < cnt0 && ifd0 + 2u + 12u * (i + 1u) <= tcap; ++i) {
                const uint8_t *e = t + ifd0 + 2u + 12u * i;
                uint16_t tag = ad_tiff_u16(e, le);
                if (tag == 0x0112u && ad_tiff_u16(e + 2u, le) == 3u) {
                    uint16_t o = ad_tiff_u16(e + 8u, le);
                    if (o < 1u || o > 8u) return -1;
                    *out_orient = (uint8_t)o;
                } else if (tag == 0x8769u) {
                    exif_off = ad_tiff_u32(e + 8u, le);
                }
            }
            if (!exif_off || exif_off > tcap - 2u) return -1;
            uint32_t ecnt = ad_tiff_u16(t + exif_off, le);
            const char *dt_ptr = (const char *)0;
            const char *ss_ptr = (const char *)0;
            uint32_t ss_cnt = 0u;
            for (uint32_t i = 0u; i < ecnt && exif_off + 2u + 12u * (i + 1u) <= tcap; ++i) {
                const uint8_t *e = t + exif_off + 2u + 12u * i;
                uint16_t tag = ad_tiff_u16(e, le);
                uint16_t typ = ad_tiff_u16(e + 2u, le);
                uint32_t cnt = ad_tiff_u32(e + 4u, le);
                uint32_t val = ad_tiff_u32(e + 8u, le);
                if (tag == 0x9003u && typ == 2u && cnt >= 19u && val <= tcap && cnt <= tcap - val) {
                    dt_ptr = (const char *)(t + val);
                } else if (tag == 0x9291u && typ == 2u && cnt >= 1u) {
                    if (cnt <= 4u) {
                        ss_ptr = (const char *)(e + 8u);
                        ss_cnt = cnt;
                    } else if (val <= tcap && cnt <= tcap - val) {
                        ss_ptr = (const char *)(t + val);
                        ss_cnt = cnt;
                    }
                } else if (tag == 0x927Cu && typ == 7u && cnt >= 69u &&
                           val <= tcap - 6u && ad_bytes_equal(t + val, "Nikon", 6u)) {
                    *out_has_makernote = 1;
                }
            }
            if (!dt_ptr) return -1;
            return ad_parse_exif_datetime_ms(dt_ptr, ss_ptr, ss_cnt, out_ms);
        }
        if (pos + slen > got) break;
        pos += slen;
    }
    return -1;
}

static void ad_build_burst_path(const char *folder_prefix, uint32_t num, char out_path[48])
{
    size_t plen = ad_strnlen(folder_prefix, 36u);
    ad_memcpy(out_path, folder_prefix, plen);
    out_path[plen + 0u] = (char)('0' + ((num / 1000u) % 10u));
    out_path[plen + 1u] = (char)('0' + ((num / 100u) % 10u));
    out_path[plen + 2u] = (char)('0' + ((num / 10u) % 10u));
    out_path[plen + 3u] = (char)('0' + (num % 10u));
    out_path[plen + 4u] = '.';
    out_path[plen + 5u] = 'J';
    out_path[plen + 6u] = 'P';
    out_path[plen + 7u] = 'G';
    out_path[plen + 8u] = '\0';
}

/* Locate MPF[1] 640x424 (preferred) or MPF[2] 1620x1080 sub-JPEG inside a Z8 .JPG */
static void ad_find_mpf_subjpeg(const uint8_t *hdr,
                                uint32_t hdr_len,
                                uint64_t total_file_sz,
                                uint64_t *out_off,
                                uint64_t *out_sz)
{
    *out_off = 0ull;
    *out_sz  = total_file_sz;
    if (!hdr || hdr_len < 64u || hdr[0] != 0xFFu || hdr[1] != 0xD8u) return;

    uint32_t pos = 2u;
    while (pos + 4u <= hdr_len) {
        if (hdr[pos] != 0xFFu) break;
        while (pos < hdr_len && hdr[pos] == 0xFFu) ++pos;
        if (pos >= hdr_len) break;
        uint8_t m = hdr[pos++];
        if (m == 0xDAu || m == 0xD9u) break;
        if (m == 0x00u || (m >= 0xD0u && m <= 0xD8u)) continue;
        if (pos + 2u > hdr_len) break;
        uint32_t slen = ((uint32_t)hdr[pos] << 8) | hdr[pos + 1u];
        if (slen < 2u || pos + slen > hdr_len) break;
        if (m == 0xE2u && slen >= 24u &&
            hdr[pos + 2u] == 'M' && hdr[pos + 3u] == 'P' &&
            hdr[pos + 4u] == 'F' && hdr[pos + 5u] == 0u) {
            uint32_t mbase = pos + 6u;
            uint32_t mlen  = slen - 6u;
            const uint8_t *mp = hdr + mbase;
            int le = (mp[0] == 'I' && mp[1] == 'I');
            if ((le || (mp[0] == 'M' && mp[1] == 'M')) && ad_tiff_u16(mp + 2u, le) == 42u) {
                uint32_t ifd = ad_tiff_u32(mp + 4u, le);
                if (ifd <= mlen - 2u) {
                    uint32_t cnt = ad_tiff_u16(mp + ifd, le);
                    for (uint32_t i = 0u; i < cnt && ifd + 2u + 12u * (i + 1u) <= mlen; ++i) {
                        const uint8_t *e = mp + ifd + 2u + 12u * i;
                        if (ad_tiff_u16(e, le) == 0xB002u) {
                            uint32_t nbytes = ad_tiff_u32(e + 4u, le);
                            uint32_t eoff   = ad_tiff_u32(e + 8u, le);
                            uint32_t nimgs  = nbytes / 16u;
                            if (eoff <= mlen && nbytes <= mlen - eoff &&
                                nbytes % 16u == 0u && nimgs >= 2u) {
                                /* Prefer MPF[1] (640x424 ~200 KiB), fallback MPF[2] (1620x1080) */
                                for (uint32_t k = 1u; k < nimgs && k <= 2u; ++k) {
                                    const uint8_t *me = mp + eoff + k * 16u;
                                    uint32_t isz  = ad_tiff_u32(me + 4u, le);
                                    uint32_t ioff = ad_tiff_u32(me + 8u, le);
                                    uint64_t foff = (uint64_t)mbase + (uint64_t)ioff;
                                    if (ioff > 0u && isz >= 512u && isz <= 2621440u &&
                                        foff + (uint64_t)isz <= total_file_sz) {
                                        *out_off = foff;
                                        *out_sz  = (uint64_t)isz;
                                        return;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        pos += slen;
    }
}

static int ad_probe_live_info_with_scratch(const Z8AirDropSession *sess,
                                           uint32_t handle,
                                           uint64_t epoch,
                                           const char *resolved_still_path,
                                           uint8_t fmt,
                                           uint64_t still_size,
                                           Z8AdLiveInfo *out_live,
                                           Z8AdProbeScratch *scratch)
{
    if (!out_live) return 0;
    ad_memzero(out_live, sizeof(*out_live));
    if (!sess || !resolved_still_path || still_size == 0ull) return 0;

    uint32_t slot = (handle >> 29) & 3u;
    if (slot > 1u) return 0;
    if (sess->hal.media_same_epoch &&
        !sess->hal.media_same_epoch(sess->hal.ctx, slot, epoch)) {
        return 0;
    }

    /* Parse "<DRV>:\DCIM\<FOLDER>\<STEM8>.<EXT3>" */
    size_t n = ad_strnlen(resolved_still_path, 47u);
    if (n < 27u || resolved_still_path[7] != '\\' || resolved_still_path[n - 4u] != '.') {
        return 0;
    }
    uint32_t slash = 0u;
    for (uint32_t i = 11u; i <= 16u && i < (uint32_t)n; ++i) {
        if (resolved_still_path[i] == '\\') {
            slash = i;
            break;
        }
    }
    if (slash < 14u || (uint32_t)n != slash + 13u) return 0;

    char drv = resolved_still_path[0];
    char folder[12];
    char stem[12];
    uint32_t flen = slash - 8u;
    ad_memcpy(folder, resolved_still_path + 8u, flen);
    folder[flen] = '\0';
    ad_memcpy(stem, resolved_still_path + slash + 1u, 8u);
    stem[8] = '\0';

    /* ---- 1. Check native z8-extended modules/live-photo (100LIVE_ / LIVE\ / LIVEDATA) ---- */
    char man_path[48];
    {
        uint32_t p = 0u;
        man_path[p++] = drv; man_path[p++] = ':'; man_path[p++] = '\\';
        ad_memcpy(man_path + p, "LIVEDATA\\", 9u); p += 9u;
        ad_memcpy(man_path + p, folder, flen); p += flen;
        man_path[p++] = '\\';
        ad_memcpy(man_path + p, stem, 8u); p += 8u;
        ad_memcpy(man_path + p, ".MAN", 5u);
    }

    char mov_100[48], mov_leg[48];
    {
        uint32_t p = 0u;
        mov_100[p++] = drv; mov_100[p++] = ':'; mov_100[p++] = '\\';
        ad_memcpy(mov_100 + p, "DCIM\\100LIVE_\\", 14u); p += 14u;
        ad_memcpy(mov_100 + p, stem, 8u); p += 8u;
        ad_memcpy(mov_100 + p, ".MOV", 5u);

        p = 0u;
        mov_leg[p++] = drv; mov_leg[p++] = ':'; mov_leg[p++] = '\\';
        ad_memcpy(mov_leg + p, "LIVE\\", 5u); p += 5u;
        ad_memcpy(mov_leg + p, folder, flen); p += flen;
        mov_leg[p++] = '\\';
        ad_memcpy(mov_leg + p, stem, 8u); p += 8u;
        ad_memcpy(mov_leg + p, ".MOV", 5u);
    }

    uint64_t man_size = 0u;
    if (ad_stat_file_size(sess, man_path, &man_size) == 0) {
        char mbuf[256], uuid[40];
        uint32_t got = 0u;
        if (man_size > sizeof(mbuf) ||
            ad_read_file_slice(sess, man_path, 0u, mbuf, sizeof(mbuf), &got) ||
            got != man_size) return 0;
        int layout = ad_parse_manifest_text(sess, mbuf, got, resolved_still_path,
                                            still_size, mov_100, uuid);
        if (layout < 0) return 0;
        const char *mov = layout ? mov_100 : mov_leg;
        uint64_t sz = 0u, us = 0u;
        if (ad_stat_file_size(sess, mov, &sz) ||
            !ad_match_mov_tail(sess, mov, sz, uuid, &us) ||
            (sess->hal.media_same_epoch &&
             !sess->hal.media_same_epoch(sess->hal.ctx, slot, epoch))) return 0;

        /* Pair the selected original in flight. A cached 100LIVE_ still may
         * belong to another DCIM folder with the same eight-character stem. */
        ad_strlcpy(out_live->still_path, resolved_still_path, sizeof(out_live->still_path));
        out_live->still_size = still_size;
        out_live->patch_still_exif = 1u;
        out_live->kind = Z8_AD_LIVE_NATIVE;
        out_live->send_as_live = 1u;
        out_live->orient = 1u;
        out_live->mov_size = sz;
        out_live->still_time_us = us;
        ad_strlcpy(out_live->mov_path, mov, sizeof(out_live->mov_path));
        ad_strlcpy(out_live->uuid, uuid, sizeof(out_live->uuid));
        return 1;
    }

    /* ---- 2. Scheme A: Probe contiguous C30/C60/C120/CH JPEG burst (>= 5 frames) ---- */
    if (fmt != Z8_AD_FMT_JPEG) return 0;
    uint32_t center_num = 0u;
    for (uint32_t i = 4u; i < 8u; ++i) {
        if (stem[i] < '0' || stem[i] > '9') return 0;
        center_num = center_num * 10u + (uint32_t)(stem[i] - '0');
    }
    if (center_num == 0u || center_num > 9999u) return 0;

    if (!scratch) return 0;

    int64_t center_ms = 0ll;
    uint8_t center_orient = 1u;
    int has_mn = 0;
    if (ad_jpeg_read_exif_info(sess, resolved_still_path,
                               scratch->exif_buf, (uint32_t)sizeof(scratch->exif_buf),
                               &center_ms, &center_orient, &has_mn) != 0 ||
        !has_mn) {
        return 0;
    }

    char prefix[32];
    uint32_t pfx_len = slash + 5u; /* "<DRV>:\DCIM\<FOLDER>\<PFX4>" */
    if (pfx_len >= sizeof(prefix)) return 0;
    ad_memcpy(prefix, resolved_still_path, pfx_len);
    prefix[pfx_len] = '\0';

    int64_t *back_ms = scratch->back_ms;
    int64_t *fwd_ms  = scratch->fwd_ms;
    uint32_t back_cnt = 0u, fwd_cnt = 0u;

    int64_t prev_ms = center_ms;
    for (uint32_t step = 1u; step <= 60u && center_num > step; ++step) {
        char npath[48];
        ad_build_burst_path(prefix, center_num - step, npath);
        int64_t t_ms = 0ll;
        uint8_t dummy_o = 1u;
        int dummy_mn = 0;
        if (ad_jpeg_read_exif_info(sess, npath,
                                   scratch->exif_buf, (uint32_t)sizeof(scratch->exif_buf),
                                   &t_ms, &dummy_o, &dummy_mn) != 0 ||
            !dummy_mn || dummy_o != center_orient) break;
        int64_t dt = prev_ms - t_ms;
        if (dt < 0ll || dt > 400ll || (center_ms - t_ms) > 1800ll) break;
        back_ms[back_cnt++] = t_ms;
        prev_ms = t_ms;
    }

    prev_ms = center_ms;
    for (uint32_t step = 1u; step <= 60u && center_num + step <= 9999u; ++step) {
        char npath[48];
        ad_build_burst_path(prefix, center_num + step, npath);
        int64_t t_ms = 0ll;
        uint8_t dummy_o = 1u;
        int dummy_mn = 0;
        if (ad_jpeg_read_exif_info(sess, npath,
                                   scratch->exif_buf, (uint32_t)sizeof(scratch->exif_buf),
                                   &t_ms, &dummy_o, &dummy_mn) != 0 ||
            !dummy_mn || dummy_o != center_orient) break;
        int64_t dt = t_ms - prev_ms;
        if (dt < 0ll || dt > 400ll || (t_ms - center_ms) > 1800ll) break;
        fwd_ms[fwd_cnt++] = t_ms;
        prev_ms = t_ms;
    }

    uint32_t raw_total = back_cnt + 1u + fwd_cnt;
    if (raw_total < 5u) return 0;

    uint32_t stride = (raw_total > Z8_AD_MAX_BURST_FRAMES) ? 2u : 1u;
    uint32_t start_i = (stride == 2u) ? (back_cnt & 1u) : 0u;
    uint32_t out_cnt = 0u;
    uint16_t key_idx = 0u;
    int64_t base_ms = 0ll;

    for (uint32_t ri = start_i; ri < raw_total && out_cnt < Z8_AD_MAX_BURST_FRAMES; ri += stride) {
        int64_t t_ms = (ri < back_cnt)
                     ? back_ms[back_cnt - 1u - ri]
                     : ((ri == back_cnt) ? center_ms : fwd_ms[ri - back_cnt - 1u]);
        if (out_cnt == 0u) {
            base_ms = t_ms;
            out_live->burst_pts_us[0] = 0u;
        } else {
            uint32_t pus = (t_ms > base_ms) ? (uint32_t)((t_ms - base_ms) * 1000ll) : 0u;
            if (pus <= out_live->burst_pts_us[out_cnt - 1u]) {
                pus = out_live->burst_pts_us[out_cnt - 1u] + 8333u;
            }
            out_live->burst_pts_us[out_cnt] = pus;
        }
        if (ri == back_cnt) {
            key_idx = (uint16_t)out_cnt;
        }
        ++out_cnt;
    }
    if (out_cnt < 5u || prev_ms == base_ms || (sess->hal.media_same_epoch &&
        !sess->hal.media_same_epoch(sess->hal.ctx, slot, epoch))) {
        ad_memzero(out_live, sizeof(*out_live));
        return 0;
    }

    out_live->kind             = Z8_AD_LIVE_BURST;
    out_live->send_as_live     = 0u; /* Adjacent frames require an explicit opt-in. */
    out_live->patch_still_exif = 1u;
    out_live->orient           = center_orient;
    out_live->burst_first_num  = (uint16_t)((center_num - back_cnt) + start_i);
    out_live->burst_stride     = (uint16_t)stride;
    out_live->burst_count      = (uint16_t)out_cnt;
    out_live->burst_key_idx    = key_idx;
    out_live->still_size       = still_size;
    out_live->still_time_us    = (uint64_t)out_live->burst_pts_us[key_idx];
    ad_strlcpy(out_live->still_path, resolved_still_path, sizeof(out_live->still_path));
    ad_strlcpy(out_live->folder_prefix, prefix, sizeof(out_live->folder_prefix));
    return 1;
}

int z8_airdrop_probe_live_info(const Z8AirDropSession *sess,
                               uint32_t handle,
                               uint64_t epoch,
                               const char *resolved_still_path,
                               uint8_t fmt,
                               uint64_t still_size,
                               Z8AdLiveInfo *out_live)
{
    Z8AdProbeScratch scratch;
    return ad_probe_live_info_with_scratch(sess, handle, epoch,
                                           resolved_still_path, fmt,
                                           still_size, out_live, &scratch);
}

int z8_airdrop_toggle_live_mode(Z8AirDropSession *sess)
{
    if (!sess || !sess->initialized) return 0;
    if (sess->live.kind == Z8_AD_LIVE_NONE) return 0;
    uint8_t st = __atomic_load_n(&sess->core.state, __ATOMIC_ACQUIRE);
    if (st != Z8_AD_UI_PICK && st != Z8_AD_UI_ASK) return 0;
    sess->live.send_as_live = sess->live.send_as_live ? 0u : 1u;
    if (st == Z8_AD_UI_ASK) sess->core.focus = 0u;
    if (sess->hal.backend_mode == Z8_AD_BACKEND_SIM) {
        sess->sim_file_size = (sess->live.send_as_live && sess->live.kind == Z8_AD_LIVE_NATIVE)
                            ? (sess->live.still_size + sess->live.mov_size)
                            : sess->live.still_size;
    }
    ad_notify_ui(sess);
    return 1;
}

#ifdef Z8_INTERNAL_FWEXT
#include "../../../core/include/fwext_store.h"
#endif
/* ---- External Payload Loader: A:\FWEXT\AIRDROP.BIN -> B:\ -> NAND (<4 KiB RAM) ---- */

static int ad_payload_read_at(const Z8AirDropSession *s,
                              uint8_t source_kind,
                              int32_t fd,
                              uint64_t offset,
                              void *buf,
                              uint32_t len)
{
    if (len == 0u) return 0;
    if (source_kind == Z8_AD_PAYLOAD_NAND) {
        if (!s->hal.nand_read_payload) return -1;
        uint32_t got = 0u;
        if (s->hal.nand_read_payload(s->hal.ctx, offset, buf, len, &got) != 0 || got != len) {
            return -1;
        }
        return 0;
    }
    if (!s->hal.vfs_seek64 || !s->hal.vfs_read || fd < 0) return -1;
    uint64_t pos = 0ull;
    if (s->hal.vfs_seek64(s->hal.ctx, fd, (int64_t)offset, Z8_AD_VFS_SEEK_SET, &pos) != 0 ||
        pos != offset) {
        return -1;
    }
    uint8_t *dst = (uint8_t *)buf;
    uint32_t done = 0u;
    while (done < len) {
        uint32_t got = 0u;
        if (s->hal.vfs_read(s->hal.ctx, fd, dst + done, len - done, &got) != 0 || got == 0u) {
            return -1;
        }
        done += got;
    }
    return 0;
}

static int ad_boot_sh_has_phys_marker(const char *sh, uint32_t len)
{
    if (len < 6u || len > Z8_AD_BLOB_MAX_BOOT_SH) return 0;
    uint32_t markers = 0u;
    uint32_t expanded = 3u; /* "sh " prefix */
    const uint32_t cap = Z8_AD_BLOB_MAX_BOOT_SH + 64u;
    for (uint32_t i = 0u; i < len; ) {
        if (i + 6u <= len &&
            sh[i] == '@' && sh[i + 1u] == 'P' && sh[i + 2u] == 'H' &&
            sh[i + 3u] == 'Y' && sh[i + 4u] == 'S' && sh[i + 5u] == '@') {
            if (expanded + 16u + 1u > cap) return 0;
            expanded += 16u;
            ++markers;
            i += 6u;
        } else {
            if (expanded + 1u + 1u > cap) return 0;
            ++expanded;
            ++i;
        }
    }
    return markers > 0u;
}

uint32_t z8_airdrop_load_external_payload(Z8AirDropSession *sess)
{
    if (!sess) return Z8_AD_STAGE_ERR_NO_PAYLOAD;

    ad_memzero(&sess->payload, sizeof(sess->payload));
    int32_t fd = -1;
    uint8_t src_kind = Z8_AD_PAYLOAD_NONE;
    uint64_t total_size = 0ull;

    static const char k_path_a[] = "A:\\FWEXT\\AIRDROP.BIN";
    static const char k_path_b[] = "B:\\FWEXT\\AIRDROP.BIN";

    int probe_cards = 1;
#ifdef Z8_INTERNAL_FWEXT
    probe_cards = !fx_internal();
#endif
    if (probe_cards && sess->hal.vfs_open) {
        if (!sess->hal.card_is_ok || sess->hal.card_is_ok(sess->hal.ctx, 0u)) {
            fd = sess->hal.vfs_open(sess->hal.ctx, k_path_a, Z8_AD_VFS_O_RDONLY);
            if (fd >= 0) {
                src_kind = Z8_AD_PAYLOAD_CARD_A;
                ad_strlcpy(sess->payload.path, k_path_a, sizeof(sess->payload.path));
            }
        }
        if (fd < 0 && (!sess->hal.card_is_ok || sess->hal.card_is_ok(sess->hal.ctx, 1u))) {
            fd = sess->hal.vfs_open(sess->hal.ctx, k_path_b, Z8_AD_VFS_O_RDONLY);
            if (fd >= 0) {
                src_kind = Z8_AD_PAYLOAD_CARD_B;
                ad_strlcpy(sess->payload.path, k_path_b, sizeof(sess->payload.path));
            }
        }
    }

    if (src_kind == Z8_AD_PAYLOAD_CARD_A || src_kind == Z8_AD_PAYLOAD_CARD_B) {
        if (sess->hal.vfs_seek64) {
            if (sess->hal.vfs_seek64(sess->hal.ctx, fd, 0, Z8_AD_VFS_SEEK_END, &total_size) != 0) {
                (void)sess->hal.vfs_close(sess->hal.ctx, fd);
                return Z8_AD_STAGE_ERR_HDR;
            }
        } else if (sess->hal.vfs_stat_size) {
            if (sess->hal.vfs_stat_size(sess->hal.ctx, sess->payload.path, &total_size) != 0) {
                (void)sess->hal.vfs_close(sess->hal.ctx, fd);
                return Z8_AD_STAGE_ERR_HDR;
            }
        }
    } else if (sess->hal.nand_read_payload) {
        uint8_t probe[48];
        uint32_t got = 0u;
        if (sess->hal.nand_read_payload(sess->hal.ctx, 0ull, probe, 48u, &got) == 0 && got == 48u) {
            src_kind = Z8_AD_PAYLOAD_NAND;
            ad_strlcpy(sess->payload.path, "NAND:AIRDROP.BIN", sizeof(sess->payload.path));
            total_size = (uint64_t)ad_load_le32(probe + 32u) + (uint64_t)ad_load_le32(probe + 36u);
        }
    }

    if (src_kind == Z8_AD_PAYLOAD_NONE) {
        ad_publish(&sess->detail, "NO AIRDROP.BIN");
        return Z8_AD_STAGE_ERR_NO_PAYLOAD;
    }

    uint8_t raw_hdr[48];
    if (total_size < 48ull ||
        ad_payload_read_at(sess, src_kind, fd, 0ull, raw_hdr, 48u) != 0) {
        if (fd >= 0) (void)sess->hal.vfs_close(sess->hal.ctx, fd);
        ad_publish(&sess->detail, "BAD BLOB HDR");
        return Z8_AD_STAGE_ERR_HDR;
    }

    struct share55_nor_blob_hdr hdr;
    hdr.magic         = ad_load_le32(raw_hdr + 0u);
    hdr.version       = ad_load_le32(raw_hdr + 4u);
    hdr.ble_adv_off   = ad_load_le32(raw_hdr + 8u);
    hdr.ble_adv_len   = ad_load_le32(raw_hdr + 12u);
    hdr.ble_parms_off = ad_load_le32(raw_hdr + 16u);
    hdr.ble_parms_len = ad_load_le32(raw_hdr + 20u);
    hdr.boot_sh_off   = ad_load_le32(raw_hdr + 24u);
    hdr.boot_sh_len   = ad_load_le32(raw_hdr + 28u);
    hdr.tar_gz_off    = ad_load_le32(raw_hdr + 32u);
    hdr.tar_gz_len    = ad_load_le32(raw_hdr + 36u);
    hdr.crc32         = ad_load_le32(raw_hdr + 40u);
    hdr.blob_flags    = ad_load_le32(raw_hdr + 44u);

    if (hdr.magic != ZR_AD_SHM_MAGIC || hdr.version != Z8_AD_BLOB_VERSION ||
        hdr.ble_adv_len < 27u || hdr.ble_adv_len > Z8_AD_BLOB_MAX_BLE_ADV ||
        hdr.ble_parms_len != Z8_AD_BLOB_BLE_PARMS_LEN ||
        hdr.boot_sh_len == 0u || hdr.boot_sh_len > Z8_AD_BLOB_MAX_BOOT_SH ||
        hdr.tar_gz_len == 0u || hdr.tar_gz_len > (16u * 1024u * 1024u) ||
        hdr.ble_adv_off < 48u || hdr.ble_parms_off < 48u ||
        hdr.boot_sh_off < 48u || hdr.tar_gz_off < 48u ||
        (uint64_t)hdr.ble_adv_off + hdr.ble_adv_len > total_size ||
        (uint64_t)hdr.ble_parms_off + hdr.ble_parms_len > total_size ||
        (uint64_t)hdr.boot_sh_off + hdr.boot_sh_len > total_size ||
        (uint64_t)hdr.tar_gz_off + hdr.tar_gz_len > total_size) {
        if (fd >= 0) (void)sess->hal.vfs_close(sess->hal.ctx, fd);
        ad_publish(&sess->detail, "BAD BLOB MAGIC");
        return Z8_AD_STAGE_ERR_HDR;
    }

    /* Refuse placeholder radio bit on real Z8 silicon! */
    if ((hdr.blob_flags & Z8_AD_BLOB_FLAG_PLACEHOLDER_RADIO) != 0u &&
        sess->hal.is_real_hw != 0u) {
        if (fd >= 0) (void)sess->hal.vfs_close(sess->hal.ctx, fd);
        ad_publish(&sess->detail, "PLACEHOLDER FW");
        return Z8_AD_STAGE_ERR_PLACEHOLDER;
    }

    if (ad_payload_read_at(sess, src_kind, fd, hdr.ble_adv_off,
                           sess->payload.ble_adv, hdr.ble_adv_len) != 0 ||
        ad_payload_read_at(sess, src_kind, fd, hdr.ble_parms_off,
                           sess->payload.ble_parms, hdr.ble_parms_len) != 0 ||
        ad_payload_read_at(sess, src_kind, fd, hdr.boot_sh_off,
                           sess->payload.boot_sh, hdr.boot_sh_len) != 0) {
        if (fd >= 0) (void)sess->hal.vfs_close(sess->hal.ctx, fd);
        ad_publish(&sess->detail, "META READ ERR");
        return Z8_AD_STAGE_ERR_HDR;
    }
    sess->payload.boot_sh[hdr.boot_sh_len] = '\0';
    if (!ad_boot_sh_has_phys_marker(sess->payload.boot_sh, hdr.boot_sh_len)) {
        if (fd >= 0) (void)sess->hal.vfs_close(sess->hal.ctx, fd);
        ad_publish(&sess->detail, "NO PHYS MARKER");
        return Z8_AD_STAGE_ERR_HDR;
    }

    /* Stream-verify full tar_gz CRC-32 without allocating a 1.2 MiB buffer */
    uint8_t stack_buf[2048];
    uint8_t *crc_buf = sess->shm_aligned ? ZR_AD_DATA_PTR(sess->shm_aligned) : stack_buf;
    uint32_t crc_cap = sess->shm_aligned ? Z8_AD_STREAM_CHUNK_BYTES : (uint32_t)sizeof(stack_buf);

    if (src_kind != Z8_AD_PAYLOAD_NAND) {
        uint64_t pos = 0ull;
        if (!sess->hal.vfs_seek64 ||
            sess->hal.vfs_seek64(sess->hal.ctx, fd, (int64_t)hdr.tar_gz_off,
                                 Z8_AD_VFS_SEEK_SET, &pos) != 0 ||
            pos != hdr.tar_gz_off) {
            (void)sess->hal.vfs_close(sess->hal.ctx, fd);
            return Z8_AD_STAGE_ERR_HDR;
        }
    }

    uint32_t crc = 0xFFFFFFFFu;
    uint32_t rem = hdr.tar_gz_len;
    uint64_t cur_off = hdr.tar_gz_off;
    while (rem > 0u) {
        if ((sess->worker.id != 0 && ad_should_abort_worker(sess)) ||
            ad_is_preempted(sess)) {
            if (fd >= 0) (void)sess->hal.vfs_close(sess->hal.ctx, fd);
            return Z8_AD_STAGE_ERR_CANCEL;
        }
        uint32_t ask = (rem > crc_cap) ? crc_cap : rem;
        uint32_t got = 0u;
        int rrc = -1;
        if (src_kind == Z8_AD_PAYLOAD_NAND) {
            rrc = sess->hal.nand_read_payload(sess->hal.ctx, cur_off, crc_buf, ask, &got);
        } else {
            rrc = sess->hal.vfs_read(sess->hal.ctx, fd, crc_buf, ask, &got);
        }
        if (rrc != 0 || got == 0u) {
            if (fd >= 0) (void)sess->hal.vfs_close(sess->hal.ctx, fd);
            ad_publish(&sess->detail, "TAR READ ERR");
            return Z8_AD_STAGE_ERR_HDR;
        }
        crc = ad_crc32_update(crc, crc_buf, got);
        cur_off += got;
        rem -= got;
    }

    if (fd >= 0) {
        (void)sess->hal.vfs_close(sess->hal.ctx, fd);
    }

    if ((~crc) != hdr.crc32) {
        ad_publish(&sess->detail, "BAD PAYLOAD CRC");
        return Z8_AD_STAGE_ERR_CRC;
    }

    sess->payload.hdr             = hdr;
    sess->payload.blob_total_size = total_size;
    sess->payload.source_kind     = src_kind;
    sess->payload.verified        = 1u;
    return 0u;
}

/* ---- Hardware Backend Helpers (BLE, WL_REG_ON, LinuxCh0, 128 KiB tar stream) ---- */

static void ad_hex16(char dst[16], uint64_t val)
{
    for (uint32_t i = 0u; i < 16u; ++i) {
        uint32_t nib = (uint32_t)((val >> (60u - 4u * i)) & 0xFu);
        dst[i] = (char)(nib < 10u ? ('0' + nib) : ('a' + (nib - 10u)));
    }
}

static void ad_ble_stop_fast(Z8AirDropSession *s, uint32_t max_wait_loops)
{
    if (s->hal.ble_enable_real_hci) {
        s->hal.ble_enable_real_hci(s->hal.ctx, 0u);
    }
    if (s->hal.ble_is_ready && s->hal.ble_is_ready(s->hal.ctx) &&
        s->hal.ble_get_adv_state && s->hal.ble_get_adv_state(s->hal.ctx) != 1u &&
        s->hal.ble_stop_adv) {
        (void)s->hal.ble_stop_adv(s->hal.ctx);
        for (uint32_t w = 0u; w < max_wait_loops; ++w) {
            if (s->hal.ble_get_adv_state(s->hal.ctx) == 1u) break;
            ad_sleep_ms(s, 10u);
        }
    }
}

static void ad_ble_pulse(Z8AirDropSession *s, uint32_t priv_ok)
{
    if (!s->payload.verified || !s->hal.ble_is_ready || !s->hal.ble_is_ready(s->hal.ctx)) {
        return;
    }
    uint8_t parms[20];
    uint8_t adv[32];
    ad_memzero(adv, sizeof(adv));
    ad_memcpy(parms, s->payload.ble_parms, 20u);
    if (!priv_ok) {
        parms[1] = 0u;
    }
    ad_memcpy(adv, s->payload.ble_adv, s->payload.hdr.ble_adv_len);

    if (s->hal.ble_enable_real_hci) {
        s->hal.ble_enable_real_hci(s->hal.ctx, 0u);
    }
    if (s->hal.ble_get_adv_state && s->hal.ble_get_adv_state(s->hal.ctx) != 1u) {
        if (s->hal.ble_stop_adv) (void)s->hal.ble_stop_adv(s->hal.ctx);
        for (uint32_t w = 0u; w < 30u; ++w) {
            if (ad_should_abort_worker(s)) return;
            if (s->hal.ble_get_adv_state(s->hal.ctx) == 1u) break;
            ad_sleep_ms(s, 10u);
        }
        if (s->hal.ble_get_adv_state(s->hal.ctx) != 1u) return;
    }
    if (s->hal.ble_set_adv_data) {
        (void)s->hal.ble_set_adv_data(s->hal.ctx, adv, s->payload.hdr.ble_adv_len);
    }
    ad_sleep_ms(s, 10u);
    int rp = s->hal.ble_set_adv_parms ? s->hal.ble_set_adv_parms(s->hal.ctx, parms) : 0;
    ad_sleep_ms(s, 10u);
    int rs = s->hal.ble_start_adv ? s->hal.ble_start_adv(s->hal.ctx) : 0;
    if (rp == 0 && (rs == 0 || rs == 2)) {
        for (uint32_t w = 0u; w < 25u; ++w) {
            if (ad_should_abort_worker(s)) return;
            if (!s->hal.ble_get_adv_state || s->hal.ble_get_adv_state(s->hal.ctx) == 3u) return;
            ad_sleep_ms(s, 10u);
        }
    }
    if (s->hal.ble_get_adv_state && s->hal.ble_get_adv_state(s->hal.ctx) != 3u && parms[1] != 0u) {
        ad_ble_stop_fast(s, 20u);
        parms[1] = 0u;
        if (s->hal.ble_set_adv_parms) (void)s->hal.ble_set_adv_parms(s->hal.ctx, parms);
        ad_sleep_ms(s, 10u);
        if (s->hal.ble_start_adv) (void)s->hal.ble_start_adv(s->hal.ctx);
        for (uint32_t w = 0u; w < 25u; ++w) {
            if (ad_should_abort_worker(s)) return;
            if (s->hal.ble_get_adv_state(s->hal.ctx) == 3u) break;
            ad_sleep_ms(s, 10u);
        }
    }
}

static void ad_service_wl_regon(Z8AirDropSession *s,
                                volatile struct zr_ad_main_ctrl *mc,
                                volatile struct zr_ad_linux_stat *ls,
                                uint32_t *last_wl_req,
                                uint32_t fast_shutdown)
{
    uint32_t wreq = ls->wl_regon_req;
    if (wreq != *last_wl_req) {
        uint32_t wmode = ls->wl_regon_mode;
        *last_wl_req = wreq;
        if (s->hal.wl_regon) {
            s->hal.wl_regon(s->hal.ctx, 0u);
        }
        if (wmode && !fast_shutdown) {
            ad_sleep_ms(s, 35u);
            if (s->hal.wl_regon) s->hal.wl_regon(s->hal.ctx, 1u);
            for (uint32_t i = 0u; i < 16u; ++i) {
                if (ad_is_preempted(s)) break;
                ad_sleep_ms(s, 10u);
            }
        } else {
            ad_sleep_ms(s, fast_shutdown ? 5u : 20u);
        }
        mc->wl_regon_acked = wreq;
        ad_bump_heartbeat(mc);
        ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);
    }
}

static int ad_launch_linux_boot(Z8AirDropSession *s)
{
    if (!s->payload.verified || !s->hal.linux_send_sh) return 0;
    const char *tmpl = s->payload.boot_sh;
    uint32_t len = s->payload.hdr.boot_sh_len;
    if (len == 0u || len > Z8_AD_BLOB_MAX_BOOT_SH) return 0;

    char cmd_buf[Z8_AD_BLOB_MAX_BOOT_SH + 64u];
    cmd_buf[0] = 's';
    cmd_buf[1] = 'h';
    cmd_buf[2] = ' ';
    uint32_t o = 3u;
    for (uint32_t i = 0u; i < len; ) {
        if (i + 6u <= len &&
            tmpl[i] == '@' && tmpl[i + 1u] == 'P' && tmpl[i + 2u] == 'H' &&
            tmpl[i + 3u] == 'Y' && tmpl[i + 4u] == 'S' && tmpl[i + 5u] == '@') {
            if (o + 16u + 1u > (uint32_t)sizeof(cmd_buf)) return 0;
            ad_hex16(cmd_buf + o, s->shm_phys);
            o += 16u;
            i += 6u;
        } else {
            if (o + 1u + 1u > (uint32_t)sizeof(cmd_buf)) return 0;
            cmd_buf[o++] = tmpl[i++];
        }
    }
    cmd_buf[o] = '\0';
    return (s->hal.linux_send_sh(s->hal.ctx, cmd_buf) == 0) ? 1 : 0;
}

static int ad_stream_external_tar(Z8AirDropSession *s)
{
    if (!s->shm_aligned || !s->payload.verified) return 0;
    const uint32_t total    = s->payload.hdr.tar_gz_len;
    const uint32_t base_off = s->payload.hdr.tar_gz_off;
    const uint8_t  src_kind = s->payload.source_kind;

    int32_t fd = -1;
    if (src_kind != Z8_AD_PAYLOAD_NAND) {
        if (!s->hal.vfs_open || !s->hal.vfs_seek64 || !s->hal.vfs_read || !s->hal.vfs_close) {
            return 0;
        }
        fd = s->hal.vfs_open(s->hal.ctx, s->payload.path, Z8_AD_VFS_O_RDONLY);
        if (fd < 0) return 0;
        uint64_t pos = 0ull;
        if (s->hal.vfs_seek64(s->hal.ctx, fd, (int64_t)base_off,
                              Z8_AD_VFS_SEEK_SET, &pos) != 0 ||
            pos != base_off) {
            (void)s->hal.vfs_close(s->hal.ctx, fd);
            return 0;
        }
    } else if (!s->hal.nand_read_payload) {
        return 0;
    }

    volatile struct zr_ad_main_ctrl *mc = ZR_AD_MAIN_PTR(s->shm_aligned);
    volatile struct zr_ad_linux_stat *ls = ZR_AD_LINUX_PTR(s->shm_aligned);
    uint8_t *dbuf = ZR_AD_DATA_PTR(s->shm_aligned);

    uint32_t off = 0u;
    uint32_t seq = 0u;
    uint32_t streamed_crc = 0xFFFFFFFFu;
    while (off < total) {
        if (ad_should_abort_worker(s)) {
            if (fd >= 0) (void)s->hal.vfs_close(s->hal.ctx, fd);
            return 0;
        }
        uint32_t chunk = total - off;
        if (chunk > Z8_AD_STREAM_CHUNK_BYTES) {
            chunk = Z8_AD_STREAM_CHUNK_BYTES; /* 128 KiB straight into ZR_AD_DATA_PTR */
        }

        uint32_t done = 0u;
        while (done < chunk) {
            uint32_t got = 0u;
            int rrc = (src_kind == Z8_AD_PAYLOAD_NAND)
                    ? s->hal.nand_read_payload(s->hal.ctx, (uint64_t)base_off + off + done,
                                               dbuf + done, chunk - done, &got)
                    : s->hal.vfs_read(s->hal.ctx, fd, dbuf + done, chunk - done, &got);
            if (rrc != 0 || got == 0u) {
                if (fd >= 0) (void)s->hal.vfs_close(s->hal.ctx, fd);
                return 0;
            }
            done += got;
        }
        /* The source is reopened after verification. Never commit an EOF
         * for different bytes. This uses the existing cold bootstrap reads
         * and never runs on a warm reopen or a photo transfer. */
        streamed_crc = ad_crc32_update(streamed_crc, dbuf, chunk);
        if (ad_should_abort_worker(s) ||
            (off + chunk == total && ~streamed_crc != s->payload.hdr.crc32)) {
            if (fd >= 0) (void)s->hal.vfs_close(s->hal.ctx, fd);
            return 0;
        }
        ad_dcache_clean(s, dbuf, chunk);

        ++seq;
        mc->prod_offset = off;
        mc->prod_len    = chunk;
        mc->prod_eof    = (off + chunk >= total) ? 1u : 0u;
        ad_bump_heartbeat(mc);
        ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        mc->prod_seq = seq;
        ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);

        uint32_t wait = 0u;
        for (; wait < 300u; ++wait) {
            ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
            if (ls->cons_seq == seq) break;
            if (ls->linux_state == ZR_AD_ST_ERROR || ad_should_abort_worker(s)) {
                if (fd >= 0) (void)s->hal.vfs_close(s->hal.ctx, fd);
                return 0;
            }
            ad_sleep_ms(s, 10u);
        }
        if (wait >= 300u) {
            if (fd >= 0) (void)s->hal.vfs_close(s->hal.ctx, fd);
            return 0;
        }
        off += chunk;
    }

    if (fd >= 0) {
        (void)s->hal.vfs_close(s->hal.ctx, fd);
    }
    return 1;
}

static int ad_copy_err_detail(Z8AirDropSession *s,
                              volatile const ZR_AD_SHARED(char) *src,
                              int skip_empty)
{
    char tmp[17];
    ad_read_shm_text(tmp, src);
    if (skip_empty && tmp[0] == '\0') return 0;
    ad_publish(&s->detail, tmp);
    return 1;
}

/* The verified header includes the archive CRC. Cover the source, flags and
 * bootstrap metadata as well, without reading the archive a second time. */
static uint32_t ad_payload_meta_crc(const Z8AdPayloadMeta *p)
{
    return ~ad_crc32_update(0xFFFFFFFFu, (const uint8_t *)p, (uint32_t)sizeof(*p));
}

static int ad_same_resident(const Z8AirDropSession *s, uint32_t generation,
                            uint32_t meta_crc)
{
    uint32_t source = s->payload.source_kind;
    if (s->resident_source != source || s->resident_generation != generation ||
        s->resident_meta_crc != meta_crc) return 0;
    if (source == Z8_AD_PAYLOAD_NAND || !s->hal.media_same_epoch) return 1;
    uint32_t slot = (source == Z8_AD_PAYLOAD_CARD_B) ? 1u : 0u;
    return s->hal.media_same_epoch(s->hal.ctx, slot, s->resident_epoch) != 0u;
}

/* Only retire our own acknowledged EXIT. A status snapshot alone is not a
 * handoff: wait for the heartbeat to stop before reusing the same page. */
static int ad_wait_retired(Z8AirDropSession *s, volatile struct zr_ad_linux_stat *ls,
                           uint32_t seq, uint32_t already_silent)
{
    if (!seq) return 0;
    /* Match the 15 x 20 ms heartbeat probe. Allow another 350 ms for ACK. */
    const uint32_t quiet_ticks = 30u;
    uint32_t quiet = already_silent ? quiet_ticks : 0u;
    uint64_t hb = ls->linux_heartbeat;
    for (uint32_t n = 0u; n < quiet_ticks + 35u; ++n) {
        if (ad_should_abort_worker(s)) return 0;
        ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
        if (ls->cmd_ack_seq != seq ||
            (ls->linux_state != ZR_AD_ST_IDLE_STOCK && ls->linux_state != ZR_AD_ST_UNINIT) ||
            ls->linux_heartbeat != hb) {
            quiet = 0u;
            hb = ls->linux_heartbeat;
        } else if (quiet >= quiet_ticks) {
            return 1;
        } else {
            ++quiet;
        }
        ad_sleep_ms(s, 10u);
    }
    return 0;
}

static void ad_hw_worker_body(Z8AirDropSession *s)
{
    ad_publish(&s->detail, "");
    ad_publish_list(s, NULL, 0u, 0u);
    __atomic_store_n(&s->stage, Z8_AD_STAGE_STARTING, __ATOMIC_RELEASE);

    /* 0. Verify external FWEXT\AIRDROP.BIN (or NAND fallback) without 1.2 MiB RAM bloat */
    uint32_t generation = __atomic_load_n(&s->media_generation, __ATOMIC_ACQUIRE);
    uint64_t payload_epoch = ad_now_us(s);
    uint32_t check = z8_airdrop_load_external_payload(s);
    if (check != 0u) {
        __atomic_store_n(&s->stage, check, __ATOMIC_RELEASE);
        return;
    }

    if (ad_should_abort_worker(s)) return;
    uint32_t meta_crc = ad_payload_meta_crc(&s->payload);
    uint8_t orig_mod_on = s->hal.wm_is_mod_on ? s->hal.wm_is_mod_on(s->hal.ctx) : 1u;
    uint8_t orig_run    = s->hal.wm_nms_running ? s->hal.wm_nms_running(s->hal.ctx) : 1u;

    if (s->hal.sleep_inhibit) {
        uint32_t cur_mask = s->hal.get_sleep_inhibit_mask
                          ? s->hal.get_sleep_inhibit_mask(s->hal.ctx)
                          : 0u;
        if ((cur_mask & Z8_AD_SLEEP_BIT) == 0u) {
            s->hal.sleep_inhibit(s->hal.ctx, Z8_AD_SLEEP_BIT);
            __atomic_store_n(&s->sleep_inhibited, 1u, __ATOMIC_RELEASE);
        }
    }

    /* 1. Power wireless PMIC + BT-only BLE & persist factory-calibrated SDIO phase (Bug #1 fix) */
    if ((orig_run & 2u) != 0u && s->hal.wm_radio_off) {
        (void)s->hal.wm_radio_off(s->hal.ctx, 0u, 1u);
    }
    if (!orig_mod_on && s->hal.wm_set_module) {
        (void)s->hal.wm_set_module(s->hal.ctx, 0u);
    }
    if (!s->calibrated_phase_valid && s->hal.get_calibrated_sdio_phase) {
        uint32_t raw_ph = s->hal.get_calibrated_sdio_phase(s->hal.ctx);
        if (raw_ph != 0xFFFFFFFFu && (raw_ph & 0xFFu) < 255u) {
            s->calibrated_phase       = raw_ph & 0xFFu;
            s->calibrated_phase_valid = 1u;
        }
    }
    uint32_t cal_phase = s->calibrated_phase_valid ? s->calibrated_phase : 0xFFu;

    if ((!s->hal.ble_is_ready || !s->hal.ble_is_ready(s->hal.ctx)) &&
        s->hal.wm_radio_on_bt_only) {
        (void)s->hal.wm_radio_on_bt_only(s->hal.ctx);
    }
    if (s->hal.ble_enable_real_hci) {
        s->hal.ble_enable_real_hci(s->hal.ctx, 0u);
    }

    uint32_t ble_rdy = 0u;
    for (uint32_t i = 0u; i < 250u; ++i) {
        if (ad_should_abort_worker(s)) goto cleanup_power;
        if (!s->hal.ble_is_ready || s->hal.ble_is_ready(s->hal.ctx)) {
            ble_rdy = 1u;
            break;
        }
        ad_sleep_ms(s, 10u);
    }
    uint32_t ble_priv_ok = 0u;
    if (ble_rdy && (!s->hal.ble_set_privacy ||
                    s->hal.ble_set_privacy(s->hal.ctx, 1u, 900u) == 0)) {
        ble_priv_ok = 1u;
    }

    uint32_t linux_ok = 0u;
    for (uint32_t i = 0u; i < 400u; ++i) {
        if (ad_should_abort_worker(s)) goto cleanup_power;
        if (!s->hal.linux_ch0_ready || s->hal.linux_ch0_ready(s->hal.ctx)) {
            linux_ok = 1u;
            break;
        }
        ad_sleep_ms(s, 25u);
    }
    if (!linux_ok) {
        __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_LNX_OFF, __ATOMIC_RELEASE);
        goto cleanup_power;
    }

    /* 2. Allocate persistent 4 KiB-aligned 256 KiB oscom window once across boot */
    if (!s->shm_aligned) {
        if (!s->hal.linux_shm_alloc) {
            __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_SHM, __ATOMIC_RELEASE);
            goto cleanup_power;
        }
        uint64_t raw_phys = 0ull;
        void *raw = s->hal.linux_shm_alloc(s->hal.ctx, ZR_AD_SHM_SIZE + 4096u, &raw_phys);
        if (!raw) {
            __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_SHM, __ATOMIC_RELEASE);
            goto cleanup_power;
        }
        uintptr_t raw_va  = (uintptr_t)raw;
        uintptr_t aln_va  = (raw_va + 4095u) & ~(uintptr_t)4095u;
        uintptr_t pad_off = aln_va - raw_va;
        s->shm_raw     = raw;
        s->shm_phys    = (raw_phys != 0ull) ? (raw_phys + (uint64_t)pad_off) : (uint64_t)aln_va;
        /* A shutdown callback may already be polling. It must never see a
         * half-initialized page or have its abort request zeroed here. */
        ad_memzero((void *)aln_va, 0x1000u);
        ad_dcache_clean(s, (void *)aln_va, 0x1000u);
        s->shm_aligned = (uint8_t *)aln_va;
    }

    uint8_t *shm = s->shm_aligned;
    volatile struct zr_ad_main_ctrl *mc = ZR_AD_MAIN_PTR(shm);
    volatile struct zr_ad_linux_stat *ls = ZR_AD_LINUX_PTR(shm);

    ad_cmd_lock_acquire(s);
    mc->magic            = ZR_AD_SHM_MAGIC;
    mc->version          = ZR_AD_SHM_VERSION;
    mc->prod_seq         = 0u;
    mc->calibrated_phase = cal_phase;
    if (mc->cmd != ZR_AD_CMD_STOP_RESTORE && mc->cmd != ZR_AD_CMD_SHUTDOWN_EXIT) {
        mc->abort_flag = 0u;
        mc->cmd        = ZR_AD_CMD_NONE;
    }
    ad_bump_heartbeat(mc);
    ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);
    ad_cmd_lock_release(s);

    /* 3. Probe whether Linux daemon is already running from a previous session */
    ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
    uint64_t hb0 = ls->linux_heartbeat;
    uint32_t alive = 0u;
    uint32_t boot_in_progress = 0u;
    for (uint32_t w = 0u; w < 15u; ++w) {
        if (ad_should_abort_worker(s)) goto teardown;
        ad_sleep_ms(s, 20u);
        ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
        if (ls->linux_heartbeat != hb0) {
            alive = 1u;
            break;
        }
    }

    /* A newly verified file describes what we intend to run. Only a prior
     * completed bootstrap can describe the instance answering heartbeats. */
    uint32_t exit_seq = 0u;
    uint32_t pending_exit = mc->cmd == ZR_AD_CMD_SHUTDOWN_EXIT;
    if (pending_exit || ((alive || s->resident_source) &&
                         !ad_same_resident(s, generation, meta_crc))) {
        if (ad_should_abort_worker(s)) goto cleanup_power;
        exit_seq = ad_issue_shm_cmd(s, mc, ls, ZR_AD_CMD_SHUTDOWN_EXIT, 1u);
        if (!ad_wait_retired(s, ls, exit_seq, pending_exit && !alive)) {
            if (!ad_should_abort_worker(s)) {
                __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_BOOT, __ATOMIC_RELEASE);
            }
            /* Never send a normal STOP over the pending retirement. */
            goto cleanup_power;
        }
        alive = 0u;
    }

    if (alive && (ls->linux_state != ZR_AD_ST_IDLE_STOCK ||
                  (mc->cmd == ZR_AD_CMD_STOP_RESTORE && ls->cmd_ack_seq != mc->cmd_seq))) {
        uint32_t pending_wl = ls->wl_regon_req;
        uint32_t stop_seq = ad_issue_shm_cmd(s, mc, ls, ZR_AD_CMD_STOP_RESTORE, 1u);
        for (uint32_t i = 0u; i < 250u; ++i) {
            if (ad_should_abort_worker(s)) goto teardown;
            ad_bump_heartbeat(mc);
            ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);
            ad_sleep_ms(s, 20u);
            ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
            ad_service_wl_regon(s, mc, ls, &pending_wl, 0u);
            if (ls->cmd_ack_seq == stop_seq && ls->linux_state == ZR_AD_ST_IDLE_STOCK) {
                break;
            }
        }
        if (ls->cmd_ack_seq != stop_seq || ls->linux_state != ZR_AD_ST_IDLE_STOCK) {
            __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_WIFI_NOT_RDY, __ATOMIC_RELEASE);
            goto teardown;
        }
    }

    if (!alive) {
        /* Neutralise a retired command before the next BOOT_READY. Keep
         * sequence numbers monotonic and never clear a concurrent shutdown. */
        ad_cmd_lock_acquire(s);
        if (__atomic_load_n(&s->shutdown_req, __ATOMIC_ACQUIRE) ||
            !__atomic_load_n(&s->want_run, __ATOMIC_ACQUIRE) ||
            (mc->cmd == ZR_AD_CMD_SHUTDOWN_EXIT &&
             (!exit_seq || mc->cmd_seq != exit_seq || s->last_shutdown_cmd_seq != exit_seq))) {
            ad_cmd_lock_release(s);
            goto cleanup_power;
        }
        s->resident_source = Z8_AD_PAYLOAD_NONE;
        s->last_shutdown_cmd_seq = 0u;
        mc->cmd = ZR_AD_CMD_NONE;
        mc->abort_flag = 0u;
        ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);
        ad_cmd_lock_release(s);
        if (ad_should_abort_worker(s)) goto cleanup_power;
        if (!ad_launch_linux_boot(s)) {
            __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_SH, __ATOMIC_RELEASE);
            goto cleanup_power;
        }
        boot_in_progress = 1u;
        uint32_t booted = 0u;
        uint32_t tar_sent = 0u;
        for (uint32_t i = 0u; i < 400u; ++i) {
            if (ad_should_abort_worker(s)) goto teardown;
            ad_bump_heartbeat(mc);
            ad_dcache_clean(s, (const void *)(uintptr_t)mc, 64u);
            ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
            uint32_t st = ls->linux_state;
            if (st == ZR_AD_ST_BOOT_READY && !tar_sent) {
                tar_sent = 1u;
                if (!ad_stream_external_tar(s)) {
                    if (!ad_should_abort_worker(s)) {
                        __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_TAR, __ATOMIC_RELEASE);
                    }
                    goto teardown;
                }
            } else if (st == ZR_AD_ST_IDLE_STOCK && tar_sent) {
                booted = 1u;
                break;
            } else if (st == ZR_AD_ST_ERROR) {
                __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_TAR, __ATOMIC_RELEASE);
                goto teardown;
            }
            ad_sleep_ms(s, 20u);
        }
        if (!booted) {
            __atomic_store_n(&s->stage,
                             tar_sent ? Z8_AD_STAGE_ERR_TAR : Z8_AD_STAGE_ERR_BOOT,
                             __ATOMIC_RELEASE);
            goto teardown;
        }
        boot_in_progress = 0u;
        s->resident_source = s->payload.source_kind;
        s->resident_generation = generation;
        s->resident_epoch = payload_epoch;
        s->resident_meta_crc = meta_crc;
    }

    if (ad_should_abort_worker(s)) goto teardown;

    /* 4. Start Nexmon + OWL + AirDrop mDNS scan with monotonic cmd_seq */
    ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
    uint32_t last_ble_req = ls->ble_pulse_req;
    uint32_t last_wl_req  = ls->wl_regon_req;

    ad_cmd_lock_acquire(s);
    mc->ble_pulsed_seq    = last_ble_req;
    mc->wl_regon_acked    = last_wl_req;
    mc->calibrated_phase  = cal_phase;
    mc->preferred_channel = 6u;
    ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);
    ad_cmd_lock_release(s);

    __atomic_store_n(&s->stage, Z8_AD_STAGE_LOADING, __ATOMIC_RELEASE);
    uint32_t scan_seq = ad_issue_shm_cmd(s, mc, ls, ZR_AD_CMD_START_SCAN, 0u);

    uint32_t active_job_id = 0u;
    uint32_t load_ticks = 0u, retry = 0u, idle_ticks = 0u, total_ticks = 0u;
    uint64_t scan_hb = ls->linux_heartbeat;

    /* 5. Main session loop while SHARE sheet is open */
    while (!ad_should_abort_worker(s)) {
        mc->ble_adv_state = s->hal.ble_get_adv_state
                          ? s->hal.ble_get_adv_state(s->hal.ctx)
                          : 1u;
        ad_bump_heartbeat(mc);
        ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);
        ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));

        ad_service_wl_regon(s, mc, ls, &last_wl_req, 0u);

        uint32_t breq = ls->ble_pulse_req;
        if (breq != last_ble_req) {
            last_ble_req = breq;
            ad_ble_pulse(s, ble_priv_ok);
            mc->ble_pulsed_seq = breq;
            ad_dcache_clean(s, (const void *)(uintptr_t)mc, 128u);
        }

        uint32_t lst  = ls->linux_state;
        uint32_t lerr = ls->err_code;

        if (__atomic_load_n(&s->stage, __ATOMIC_ACQUIRE) == Z8_AD_STAGE_LOADING) {
            if (ls->cmd_ack_seq != scan_seq ||
                (lst != ZR_AD_ST_SCANNING && lst != ZR_AD_ST_ERROR)) {
                if (ls->cmd_ack_seq == scan_seq) {
                    char prev[17];
                    ad_collect(prev, &s->detail);
                    if (ad_copy_err_detail(s, ls->err_detail, 1)) {
                        char next[17];
                        ad_collect(next, &s->detail);
                        if (!ad_streq16(prev, next)) {
                            load_ticks = 0u;
                        }
                    }
                }
                if (lst == ZR_AD_ST_IDLE_STOCK) ++idle_ticks; else idle_ticks = 0u;
                if (!retry && idle_ticks >= 50u && ls->linux_heartbeat != scan_hb) {
                    retry = 1u;
                    scan_seq = ad_issue_shm_cmd(s, mc, ls, ZR_AD_CMD_START_SCAN, 0u);
                }
                if (++load_ticks >= 1250u || ++total_ticks >= 2250u) {
                    uint32_t reason = (ls->cmd_ack_seq != scan_seq) ? Z8_AD_STAGE_ERR_SCAN_ACK
                                    : (lst == ZR_AD_ST_IDLE_STOCK)  ? Z8_AD_STAGE_ERR_WIFI_NOT_RDY
                                                                    : Z8_AD_STAGE_LOAD_TMO;
                    __atomic_store_n(&s->stage, reason, __ATOMIC_RELEASE);
                    goto teardown;
                }
                ad_sleep_ms(s, 10u);
                continue;
            }
        }

        if (lst == ZR_AD_ST_ERROR) {
            uint32_t stg = Z8_AD_STAGE_ERR_BOOT;
            if (lerr == ZR_AD_ERR_FW_HALT)          stg = Z8_AD_STAGE_ERR_FWHALT;
            else if (lerr == ZR_AD_ERR_NO_WLAN)     stg = Z8_AD_STAGE_ERR_NOWLAN;
            else if (lerr == ZR_AD_ERR_INSMOD_FAIL) stg = Z8_AD_STAGE_ERR_INSMOD;
            else if (lerr == ZR_AD_ERR_MON_FAIL)    stg = Z8_AD_STAGE_ERR_MON;
            else if (lerr == ZR_AD_ERR_OWL_FAIL)    stg = Z8_AD_STAGE_ERR_OWL;
            else if (lerr == ZR_AD_ERR_SSL_FAIL)    stg = Z8_AD_STAGE_ERR_SSL;
            else if (lerr == ZR_AD_ERR_NO_TMPFS)    stg = Z8_AD_STAGE_ERR_TAR;

            (void)ad_copy_err_detail(s, ls->err_detail, 1);
            uint32_t dcnt = ls->peer_count;
            if (dcnt > Z8_AD_MAX_PEERS) dcnt = Z8_AD_MAX_PEERS;
            ad_publish_list(s, ls, dcnt, 1u);
            __atomic_store_n(&s->stage, stg, __ATOMIC_RELEASE);
            if (active_job_id != 0u) {
                ad_retire_job(s, active_job_id, Z8_AD_EV_ERROR);
                active_job_id = 0u;
            }
        } else if (lst == ZR_AD_ST_SCANNING) {
            uint32_t pcnt = ls->peer_count;
            if (pcnt > Z8_AD_MAX_PEERS) pcnt = Z8_AD_MAX_PEERS;
            if (pcnt == 0u) {
                (void)ad_copy_err_detail(s, ls->err_detail, 1);
            } else {
                ad_publish(&s->detail, "");
            }
            ad_publish_list(s, ls, pcnt, 0u);
            __atomic_store_n(&s->stage,
                             pcnt ? Z8_AD_STAGE_READY : Z8_AD_STAGE_SCANNING,
                             __ATOMIC_RELEASE);
        }

        /* 6. Service confirmed send request (.JPG, NEF+JPEG->.JPG, .HIF, NEF+HEIF->.HIF) */
        uint32_t req_id = __atomic_load_n(&s->req_id, __ATOMIC_ACQUIRE);
        if (req_id != 0u && req_id != active_job_id) {
            active_job_id = req_id;
            char resolved_path[48];
            char fname[32];
            uint8_t fmt = Z8_AD_FMT_NONE;
            uint64_t fsize = 0ull;

            if (z8_airdrop_resolve_dcf_file(s, s->req_handle, s->req_kinds,
                                            s->req_epoch, s->req_dcf_path,
                                            resolved_path, fname, &fmt, &fsize) != 0 ||
                !s->hal.vfs_open || !s->hal.vfs_read || !s->hal.vfs_close) {
                __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_FILE, __ATOMIC_RELEASE);
                ad_retire_job(s, active_job_id, Z8_AD_EV_ERROR);
                active_job_id = 0u;
                continue;
            }

            int32_t fd = -1;
            int32_t mov_fd = -1;
            int32_t burst_fd = -1;
            uint32_t xfer_mode = ZR_AD_XFER_STILL;
            uint64_t still_sz = fsize;
            uint64_t mov_sz = 0ull;
            uint64_t total_ui_bytes = fsize;
            const char *open_still_path = resolved_path;

            /* Protocol v2 was also used by still-only companions. Do not
             * publish a live request unless the verified file opts in. */
            if (s->live.send_as_live) {
                if (!(s->payload.hdr.blob_flags & Z8_AD_BLOB_FLAG_LIVE_PHOTO)) {
                    ad_retire_job(s, active_job_id, Z8_AD_EV_NEEDS_LIVE_PAYLOAD);
                    active_job_id = 0u;
                    continue;
                }
                /* Re-read the same card object after device selection. A
                 * deferred writer may have replaced the manifest meanwhile. */
                Z8AdLiveInfo current;
                int ok = z8_airdrop_probe_live_info(s, s->req_handle, s->req_epoch,
                                                   resolved_path, fmt, fsize, &current);
                current.send_as_live = 1u;
                if (!ok || !ad_bytes_equal(&current, &s->live, sizeof(current))) {
                    __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_FILE, __ATOMIC_RELEASE);
                    ad_retire_job(s, active_job_id, Z8_AD_EV_ERROR);
                    active_job_id = 0u;
                    continue;
                }
            }

            if (s->live.kind == Z8_AD_LIVE_NATIVE && s->live.send_as_live != 0u &&
                s->live.still_path[0] != '\0' && s->live.mov_path[0] != '\0') {
                mov_fd = s->hal.vfs_open(s->hal.ctx, s->live.mov_path, Z8_AD_VFS_O_RDONLY);
                if (mov_fd >= 0) {
                    xfer_mode = ZR_AD_XFER_LIVE_NATIVE;
                    open_still_path = s->live.still_path;
                    still_sz = s->live.still_size;
                    mov_sz = s->live.mov_size;
                    total_ui_bytes = still_sz + mov_sz;
                } else {
                    __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_FILE, __ATOMIC_RELEASE);
                    ad_retire_job(s, active_job_id, Z8_AD_EV_ERROR);
                    active_job_id = 0u;
                    continue;
                }
            } else if (s->live.kind == Z8_AD_LIVE_BURST && s->live.send_as_live != 0u &&
                       s->live.burst_count >= 2u) {
                xfer_mode = ZR_AD_XFER_LIVE_BURST;
                still_sz = fsize;
                total_ui_bytes = fsize;
            }

            fd = s->hal.vfs_open(s->hal.ctx, open_still_path, Z8_AD_VFS_O_RDONLY);
            if (fd < 0) {
                if (mov_fd >= 0) (void)s->hal.vfs_close(s->hal.ctx, mov_fd);
                __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_FILE, __ATOMIC_RELEASE);
                ad_retire_job(s, active_job_id, Z8_AD_EV_ERROR);
                active_job_id = 0u;
                continue;
            }

            /* The card read can outlast a cancellation or an updated discovery list. */
            ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
            uint32_t target = s->req_peer;
            int match = target < Z8_AD_MAX_PEERS && target < ls->peer_count &&
                        ls->peers[target].valid && ls->linux_state == ZR_AD_ST_SCANNING;
            if (match) {
                char live_name[17];
                ad_read_shm_text(live_name, ls->peers[target].display_upper);
                match = ad_streq16(s->selected_name, live_name);
            }
            if (!match || __atomic_load_n(&s->cancel_id, __ATOMIC_ACQUIRE) == active_job_id ||
                ad_should_abort_worker(s)) {
                if (mov_fd >= 0) s->hal.vfs_close(s->hal.ctx, mov_fd);
                s->hal.vfs_close(s->hal.ctx, fd);
                ad_retire_job(s, active_job_id, Z8_AD_EV_LINK);
                active_job_id = 0u;
                continue;
            }


            ad_cmd_lock_acquire(s);
            mc->target_peer_idx      = s->req_peer;
            mc->file_size            = still_sz;
            for (uint32_t i = 0u; i < 32u; ++i) {
                mc->file_name[i] = fname[i];
            }
            mc->prod_seq             = 0u;
            mc->xfer_mode            = xfer_mode;
            mc->stream_stage         = (xfer_mode == ZR_AD_XFER_LIVE_BURST)
                                     ? ZR_AD_STREAM_BURST_FRAME
                                     : ZR_AD_STREAM_STILL;
            mc->mov_size             = mov_sz;
            mc->live_still_time_us   = s->live.still_time_us;
            for (uint32_t i = 0u; i < 40u; ++i) {
                mc->live_uuid[i] = (xfer_mode == ZR_AD_XFER_LIVE_NATIVE) ? s->live.uuid[i] : '\0';
            }
            mc->live_patch_still_exif = (xfer_mode != ZR_AD_XFER_STILL) ? s->live.patch_still_exif : 0u;
            mc->live_orient           = s->live.orient ? s->live.orient : 1u;
            mc->burst_frame_count     = (xfer_mode == ZR_AD_XFER_LIVE_BURST) ? s->live.burst_count : 0u;
            mc->burst_key_idx         = (xfer_mode == ZR_AD_XFER_LIVE_BURST) ? s->live.burst_key_idx : 0u;
            mc->burst_frame_idx       = 0u;
            mc->burst_frame_size      = 0u;
            mc->burst_frame_pts_us    = 0ull;
            ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
            ad_cmd_lock_release(s);

            ad_publish(&s->detail, "");
            uint32_t send_seq = ad_issue_shm_cmd(s, mc, ls, ZR_AD_CMD_SEND_FILE, 0u);

            uint32_t accepted = 0u, pseq = 0u, still_eof = 0u, mov_eof = 0u;
            uint64_t still_off = 0ull, mov_off = 0ull, last_sent = 0ull;
            uint32_t cur_bfi = 0xFFFFFFFFu, synth_seen = 0u;
            uint64_t b_sub_off = 0ull, b_sub_sz = 0ull, b_sent = 0ull;
            uint8_t *dbuf = ZR_AD_DATA_PTR(shm);

            uint32_t term_ev = 0u;
#ifdef Z8_AD_EARLY_CREDIT
            uint32_t credit_probe = 0u;
#endif
            for (;;) {
                uint32_t cancel = __atomic_load_n(&s->cancel_id, __ATOMIC_ACQUIRE);
                uint32_t slot = (s->req_handle >> 29) & 3u;
                uint32_t card_same = (!s->hal.media_same_epoch)
                                   ? 1u
                                   : s->hal.media_same_epoch(s->hal.ctx, slot, s->req_epoch);
                if (cancel == active_job_id || !card_same || ad_should_abort_worker(s)) {
                    ad_set_abort_flag(s, mc);
                    break;
                }

                ad_bump_heartbeat(mc);
                ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                ad_dcache_inval(s, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));

                ad_service_wl_regon(s, mc, ls, &last_wl_req, 0u);
                if (ls->ble_pulse_req != last_ble_req) {
                    last_ble_req = ls->ble_pulse_req;
                    ad_ble_pulse(s, ble_priv_ok);
                    mc->ble_pulsed_seq = last_ble_req;
                    ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                }

                /* A scan or a previous transfer can still own the status page
                 * until the companion acknowledges this exact send. */
                if (!send_seq) break;
                if (ls->cmd_ack_seq != send_seq) {
                    ad_sleep_ms(s, 10u);
                    continue;
                }
                __atomic_thread_fence(__ATOMIC_ACQUIRE);
                uint32_t st = ls->linux_state;
                if (st != ZR_AD_ST_SCANNING) {
                    (void)ad_copy_err_detail(s, ls->err_detail, 1);
                }

                /* Scheme A pre-Ask burst sub-JPEG streaming */
                if (st == ZR_AD_ST_SYNTH_LIVE && xfer_mode == ZR_AD_XFER_LIVE_BURST) {
                    uint32_t want_fi = ls->synth_ready_frame;
                    /* A stalled encoder must not extend the deadline forever. */
                    /* An unread synthesis update can wait. Reserve ACCEPT,
                     * final PROGRESS and RETIRED even for a long burst. */
                    if (want_fi > synth_seen && want_fi <= s->live.burst_count &&
                        ad_room_for_update(s, 3u)) {
                        synth_seen = want_fi;
                        ad_post_event(s, active_job_id, Z8_AD_EV_SYNTH, want_fi);
                    }
                    if (want_fi < s->live.burst_count) {
                        if (cur_bfi != want_fi) {
                            if (burst_fd >= 0) {
                                (void)s->hal.vfs_close(s->hal.ctx, burst_fd);
                                burst_fd = -1;
                            }
                            uint32_t fnum = (uint32_t)s->live.burst_first_num +
                                            want_fi * (uint32_t)s->live.burst_stride;
                            char bpath[48];
                            ad_build_burst_path(s->live.folder_prefix, fnum, bpath);
                            burst_fd = s->hal.vfs_open(s->hal.ctx, bpath, Z8_AD_VFS_O_RDONLY);
                            uint64_t btot = 0ull;
                            uint64_t bpos0 = 0ull;
                            uint32_t hgot = 0u;
                            if (burst_fd < 0 || !s->hal.vfs_seek64 ||
                                s->hal.vfs_seek64(s->hal.ctx, burst_fd, 0, Z8_AD_VFS_SEEK_END, &btot) != 0 ||
                                btot < 64ull ||
                                s->hal.vfs_seek64(s->hal.ctx, burst_fd, 0, Z8_AD_VFS_SEEK_SET, &bpos0) != 0 ||
                                bpos0 != 0ull ||
                                s->hal.vfs_read(s->hal.ctx, burst_fd, dbuf,
                                                (btot < Z8_AD_STREAM_CHUNK_BYTES) ? (uint32_t)btot : Z8_AD_STREAM_CHUNK_BYTES,
                                                &hgot) != 0) {
                                ad_set_abort_flag(s, mc);
                                term_ev = Z8_AD_EV_ERROR;
                                break;
                            }
                            ad_find_mpf_subjpeg(dbuf, hgot, btot, &b_sub_off, &b_sub_sz);
                            uint64_t spos = 0ull;
                            if (s->hal.vfs_seek64(s->hal.ctx, burst_fd, (int64_t)b_sub_off,
                                                  Z8_AD_VFS_SEEK_SET, &spos) != 0 ||
                                spos != b_sub_off) {
                                ad_set_abort_flag(s, mc);
                                term_ev = Z8_AD_EV_ERROR;
                                break;
                            }
                            cur_bfi = want_fi;
                            b_sent  = 0ull;
                        }

                        if (burst_fd >= 0 && b_sent < b_sub_sz && ls->cons_seq == pseq) {
                            uint32_t to_read = ((b_sub_sz - b_sent) > Z8_AD_STREAM_CHUNK_BYTES)
                                             ? Z8_AD_STREAM_CHUNK_BYTES
                                             : (uint32_t)(b_sub_sz - b_sent);
                            uint32_t got = 0u;
                            if (s->hal.vfs_read(s->hal.ctx, burst_fd, dbuf, to_read, &got) != 0 || got == 0u) {
                                ad_set_abort_flag(s, mc);
                                term_ev = Z8_AD_EV_ERROR;
                                break;
                            }
                            ad_dcache_clean(s, dbuf, got);
                            b_sent += got;
                            uint32_t beof = (b_sent >= b_sub_sz) ? 1u : 0u;
                            ++pseq;
                            mc->stream_stage       = ZR_AD_STREAM_BURST_FRAME;
                            mc->burst_frame_idx    = (uint16_t)want_fi;
                            mc->burst_frame_size   = (uint32_t)b_sub_sz;
                            mc->burst_frame_pts_us = (uint64_t)s->live.burst_pts_us[want_fi];
                            mc->prod_offset        = b_sent - got;
                            mc->prod_len           = got;
                            mc->prod_eof           = beof;
                            ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                            __atomic_thread_fence(__ATOMIC_RELEASE);
                            mc->prod_seq = pseq;
                            ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                            if (beof) {
                                (void)s->hal.vfs_close(s->hal.ctx, burst_fd);
                                burst_fd = -1;
                            }
                        }
                    }
                    ad_sleep_ms(s, 4u);
                    continue;
                }

                if (burst_fd >= 0) {
                    (void)s->hal.vfs_close(s->hal.ctx, burst_fd);
                    burst_fd = -1;
                }

                uint32_t poll_ms = 10u;
                if (st == ZR_AD_ST_UPLOADING) {
                    if (!accepted) {
                        accepted = 1u;
                        /* Reset producer sequence to match Linux's post-Accept cons_seq = 0 */
                        pseq = 0u;
                        mc->prod_seq = 0u;
                        ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                        ad_post_event(s, active_job_id, Z8_AD_EV_ACCEPT, total_ui_bytes);
                    }
#ifdef Z8_AD_EARLY_CREDIT
                    const uint32_t before_seq = pseq;
#endif
                    if (!still_eof && ls->cons_seq == pseq) {
                        const uint32_t cap = (xfer_mode == ZR_AD_XFER_STILL ||
                                              xfer_mode == ZR_AD_XFER_LIVE_NATIVE)
                                           ? Z8_AD_BODY_CHUNK_BYTES : Z8_AD_STREAM_CHUNK_BYTES;
                        uint32_t to_read = ((still_sz - still_off) > cap)
                                         ? cap
                                         : (uint32_t)(still_sz - still_off);
                        uint32_t got = 0u;
                        int rrc = to_read
                                ? s->hal.vfs_read(s->hal.ctx, fd, dbuf, to_read, &got)
                                : 0;
                        if (rrc != 0 || (to_read != 0u && got == 0u)) {
                            ad_set_abort_flag(s, mc);
                            term_ev = Z8_AD_EV_ERROR;
                            break;
                        }
                        if (got > 0u) {
                            ad_dcache_clean(s, dbuf, got);
                        }
                        still_off += got;
                        still_eof = (still_off >= still_sz) ? 1u : 0u;
                        ++pseq;
                        mc->stream_stage = ZR_AD_STREAM_STILL;
                        mc->prod_offset  = still_off - got;
                        mc->prod_len     = got;
                        mc->prod_eof     = still_eof;
                        ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                        __atomic_thread_fence(__ATOMIC_RELEASE);
                        mc->prod_seq = pseq;
                        ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                    } else if (still_eof && xfer_mode == ZR_AD_XFER_LIVE_NATIVE &&
                               mov_fd >= 0 && !mov_eof && ls->cons_seq == pseq) {
                        uint32_t to_read = ((mov_sz - mov_off) > Z8_AD_BODY_CHUNK_BYTES)
                                         ? Z8_AD_BODY_CHUNK_BYTES
                                         : (uint32_t)(mov_sz - mov_off);
                        uint32_t got = 0u;
                        int rrc = to_read
                                ? s->hal.vfs_read(s->hal.ctx, mov_fd, dbuf, to_read, &got)
                                : 0;
                        if (rrc != 0 || (to_read != 0u && got == 0u)) {
                            ad_set_abort_flag(s, mc);
                            term_ev = Z8_AD_EV_ERROR;
                            break;
                        }
                        if (got > 0u) {
                            ad_dcache_clean(s, dbuf, got);
                        }
                        mov_off += got;
                        mov_eof = (mov_off >= mov_sz) ? 1u : 0u;
                        ++pseq;
                        mc->stream_stage = ZR_AD_STREAM_NATIVE_MOV;
                        mc->prod_offset  = mov_off - got;
                        mc->prod_len     = got;
                        mc->prod_eof     = mov_eof;
                        ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                        __atomic_thread_fence(__ATOMIC_RELEASE);
                        mc->prod_seq = pseq;
                        ad_dcache_clean(s, (const void *)(uintptr_t)mc, (uint32_t)sizeof(*mc));
                    }
#ifdef Z8_AD_EARLY_CREDIT
                    /* Split only the first 10 ms after publishing a nonfinal slot.
                     * On a miss, wait the other 6 ms, then resume 10 ms polls. */
                    const uint32_t more = !still_eof || (xfer_mode == ZR_AD_XFER_LIVE_NATIVE &&
                                                         mov_fd >= 0 && !mov_eof);
                    if (more && pseq != before_seq) poll_ms = 4u;
                    else if (more && credit_probe) poll_ms = 6u;
                    credit_probe = more && pseq != before_seq;
#endif

                    /* Preserve room for final PROGRESS and RETIRED. A deferred value
                     * is sampled again on the next poll. Never rewrite a queued event. */
                    uint64_t bsent = ls->bytes_sent;
                    if (bsent > last_sent && bsent < total_ui_bytes &&
                        ad_room_for_update(s, 2u)) {
                        last_sent = bsent;
                        ad_post_event(s, active_job_id, Z8_AD_EV_PROGRESS, bsent);
                    }
                } else if (st == ZR_AD_ST_DONE) {
                    /* DONE can only close an accepted stream. Every byte and
                     * the last producer slot must belong to this command. */
                    if (!accepted || !still_eof ||
                        (xfer_mode == ZR_AD_XFER_LIVE_NATIVE && !mov_eof) ||
                        ls->cons_seq != pseq || ls->bytes_sent != total_ui_bytes) {
                        term_ev = Z8_AD_EV_ERROR;
                        break;
                    }
                    ad_post_event(s, active_job_id, Z8_AD_EV_PROGRESS, total_ui_bytes);
                    term_ev = Z8_AD_EV_DONE;
                    break;
                } else if (st == ZR_AD_ST_DECLINED) {
                    term_ev = Z8_AD_EV_DECLINE;
                    break;
                } else if (st == ZR_AD_ST_LINK_LOST) {
                    term_ev = Z8_AD_EV_LINK;
                    break;
                } else if (st == ZR_AD_ST_ERROR) {
                    if (ls->err_code == ZR_AD_ERR_FW_HALT) {
                        __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_FWHALT, __ATOMIC_RELEASE);
                    }
                    term_ev = Z8_AD_EV_ERROR;
                    break;
                }
                ad_sleep_ms(s, poll_ms);
            }

            if (burst_fd >= 0) (void)s->hal.vfs_close(s->hal.ctx, burst_fd);
            if (mov_fd >= 0)   (void)s->hal.vfs_close(s->hal.ctx, mov_fd);
            (void)s->hal.vfs_close(s->hal.ctx, fd);
            ad_retire_job(s, active_job_id, term_ev);
            active_job_id = 0u;
        }

        ad_sleep_ms(s, (lst == ZR_AD_ST_LOADING_NEXMON || lst == ZR_AD_ST_RESTORING) ? 10u : 20u);
    }

teardown:
    {
        uint32_t gui_owns_shutdown = __atomic_load_n(&s->shutdown_req, __ATOMIC_ACQUIRE);
        uint32_t fast_preempt      = gui_owns_shutdown || ad_is_preempted(s);
        if (!gui_owns_shutdown) {
            ad_ble_stop_fast(s, fast_preempt ? 2u : 25u);
        }

        if (s->shm_aligned && !gui_owns_shutdown) {
            volatile struct zr_ad_main_ctrl *mc2 = ZR_AD_MAIN_PTR(s->shm_aligned);
            volatile struct zr_ad_linux_stat *ls2 = ZR_AD_LINUX_PTR(s->shm_aligned);
            ad_dcache_inval(s, (void *)(uintptr_t)ls2, (uint32_t)sizeof(*ls2));
            uint32_t td_wl_req = ls2->wl_regon_req;

            if (fast_preempt || boot_in_progress) {
                /* An incomplete bootstrap cannot be kept as a warm owner.
                 * Use the same bounded EXIT as a worker preemption. */
                uint64_t t_exit0 = ad_now_us(s);
                uint32_t exit_seq = ad_issue_shm_cmd(s, mc2, ls2, ZR_AD_CMD_SHUTDOWN_EXIT, 1u);
                for (uint32_t i = 0u; i < 32u; ++i) {
                    if (__atomic_load_n(&s->shutdown_req, __ATOMIC_ACQUIRE) != 0u) break;
                    if ((ad_now_us(s) - t_exit0) + 50000ull >= Z8_AD_SHUTDOWN_BUDGET_US) break;
                    ad_dcache_inval(s, (void *)(uintptr_t)ls2, (uint32_t)sizeof(*ls2));
                    ad_service_wl_regon(s, mc2, ls2, &td_wl_req, 1u);
                    if (ls2->cmd_ack_seq == exit_seq &&
                        (ls2->linux_state == ZR_AD_ST_IDLE_STOCK ||
                         ls2->linux_state == ZR_AD_ST_UNINIT)) {
                        break;
                    }
                    ad_sleep_ms(s, 10u);
                }
            } else if (mc2->cmd != ZR_AD_CMD_SHUTDOWN_EXIT) {
                /* Normal close: restore stock brcmfmac & keep daemon in IDLE_STOCK */
                uint32_t stop_seq = ad_issue_shm_cmd(s, mc2, ls2, ZR_AD_CMD_STOP_RESTORE, 1u);
                for (uint32_t i = 0u; i < 200u; ++i) {
                    if (ad_is_preempted(s)) break;
                    ad_bump_heartbeat(mc2);
                    ad_dcache_clean(s, (const void *)(uintptr_t)mc2, 128u);
                    ad_dcache_inval(s, (void *)(uintptr_t)ls2, (uint32_t)sizeof(*ls2));
                    ad_service_wl_regon(s, mc2, ls2, &td_wl_req, 0u);
                    if (ls2->cmd_ack_seq == stop_seq &&
                        ls2->linux_state == ZR_AD_ST_IDLE_STOCK) {
                        break;
                    }
                    ad_sleep_ms(s, 20u);
                }
            }
        }

        if (__atomic_load_n(&s->want_run, __ATOMIC_ACQUIRE) == 0u) {
            ad_publish(&s->detail, "");
            ad_publish_list(s, NULL, 0u, 0u);
            __atomic_store_n(&s->stage, Z8_AD_STAGE_IDLE, __ATOMIC_RELEASE);
        }
    }

cleanup_power:
    if (s->hal.wl_regon) {
        s->hal.wl_regon(s->hal.ctx, 0u);
    }
    if (s->hal.ble_enable_real_hci) {
        s->hal.ble_enable_real_hci(s->hal.ctx, 0u);
    }
    if (!ad_is_preempted(s)) {
        if ((orig_run & 1u) == 0u && s->hal.wm_radio_off) {
            (void)s->hal.wm_radio_off(s->hal.ctx, 1u, 0u);
            for (uint32_t w = 0u; w < 30u; ++w) {
                if (ad_is_preempted(s)) break;
                if (!s->hal.wm_nms_running ||
                    (s->hal.wm_nms_running(s->hal.ctx) & 1u) == 0u) {
                    break;
                }
                ad_sleep_ms(s, 10u);
            }
        }
        if (!orig_mod_on && s->hal.wm_set_module &&
            (!s->hal.wm_nms_running || s->hal.wm_nms_running(s->hal.ctx) == 0u)) {
            (void)s->hal.wm_set_module(s->hal.ctx, 1u);
        }
    }
    ad_release_sleep_inhibit_once(s);
}

void z8_airdrop_worker_entry(struct z8_ad_worker *w)
{
    if (!w) return;
    Z8AirDropSession *s = (Z8AirDropSession *)w->argument;
    if (s) {
        ad_hw_worker_body(s);
        /* Close/card removal may win before the worker picks up the job. */
        uint32_t pending = __atomic_load_n(&s->req_id, __ATOMIC_ACQUIRE);
        if (pending) ad_retire_job(s, pending, Z8_AD_EV_ERROR);
    }
    w->result = 0;
    __atomic_store_n(&w->done, 1u, __ATOMIC_RELEASE);
}

static void ad_hw_ensure_worker_started(Z8AirDropSession *s)
{
    if (!s) return;
    if (s->worker.id != 0) {
        /* Previous worker still draining or awaiting -41 E_OBJ reap:
         * queue pending_reopen instead of dropping the user's open request! */
        __atomic_store_n(&s->want_run, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&s->peer_cnt, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&s->stage, Z8_AD_STAGE_DRAIN, __ATOMIC_RELEASE);
        s->pending_reopen = 1u;
        return;
    }

    s->pending_reopen = 0u;
    s->names_count = 0u;
    s->names_sequence = 0u;
    ad_memzero(&s->detail, sizeof(s->detail));
    s->req_id         = 0u;
    s->cancel_id      = 0u;
    s->ev_head        = 0u;
    s->ev_tail        = 0u;
    s->peer_cnt       = 0u;
    s->diag_cnt       = 0u;
    s->err_detail[0]  = '\0';
    /* The preceding EXIT may still own the page across a reopen. */
    if (ad_is_preempted(s) || __atomic_load_n(&s->standby_latched, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&s->stage, Z8_AD_STAGE_STARTING, __ATOMIC_RELEASE);
    __atomic_store_n(&s->want_run, 1u, __ATOMIC_RELEASE);

    s->worker.argument = s;
    s->worker.done     = 0u;
    s->worker.result   = 0;

    if (!s->hal.rtos_create_task) {
        __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_TASK, __ATOMIC_RELEASE);
        return;
    }

    struct z8_ad_task_desc d;
    ad_memzero(&d, sizeof(d));
    d.attr     = 2u; /* TA_ACT */
    d.arg      = &s->worker;
    d.entry    = z8_airdrop_worker_entry;
    d.priority = 77u;
    d.bytes    = 16384u;
    d.stack    = (void *)0;
    d.cpu      = 1u;
    d.mask     = 0xFFFFFFFFu;

    int32_t tid = s->hal.rtos_create_task(s->hal.ctx, &d);
    if (tid > 0) {
        s->worker.id = tid;
    } else {
        __atomic_store_n(&s->want_run, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&s->stage, Z8_AD_STAGE_ERR_TASK, __ATOMIC_RELEASE);
    }
}

static void ad_hw_poll(Z8AirDropSession *s, uint64_t now)
{
    ad_collect(s->err_detail, &s->detail);
    if (!s->pending_reopen && ad_collect_list(s)) s->painted_hw_hash = 0xffffffffu;
    ad_drain_events(s, now);

    if (s->core.cancel != 0u) {
        __atomic_store_n(&s->cancel_id, s->core.cancel, __ATOMIC_RELEASE);
    }
    if (s->core.state == Z8_AD_UI_OFF && s->core.live == 0u) {
        __atomic_store_n(&s->want_run, 0u, __ATOMIC_RELEASE);
        s->pending_reopen = 0u;
    }

    /* Reap finished RTOS worker; retry cleanly on -41 (E_OBJ) dormancy lag! */
    if (s->worker.id > 0 && __atomic_load_n(&s->worker.done, __ATOMIC_ACQUIRE) != 0u) {
        int32_t rc = s->hal.rtos_delete_task
                   ? s->hal.rtos_delete_task(s->hal.ctx, s->worker.id)
                   : 0;
        if (rc == Z8_AD_RTOS_E_OBJ) {
            ++s->worker_reap_eobj_retries;
        } else {
            s->worker.id   = 0;
            s->worker.done = 0u;
            /* Resume/cancel can precede an E_OBJ-delayed task reap. */
            if (!__atomic_load_n(&s->standby_latched, __ATOMIC_ACQUIRE)) {
                __atomic_store_n(&s->shutdown_req, 0u, __ATOMIC_RELEASE);
            }
            if ((s->pending_reopen || s->core.state == Z8_AD_UI_PICK) &&
                !ad_is_preempted(s) &&
                __atomic_load_n(&s->want_run, __ATOMIC_ACQUIRE) == 0u) {
                ad_hw_ensure_worker_started(s);
            }
        }
    }
}

/* ---- QEMU 11.1.1 SIM_BACKEND Progression (real VFS + simulated radio) ---- */

static void ad_sim_step(Z8AirDropSession *s, uint64_t now)
{
    if (s->core.state == Z8_AD_UI_OFF) {
        s->peer_cnt          = 0u;
        s->stage             = Z8_AD_STAGE_IDLE;
        s->sim_active_job_id = 0u;
        return;
    }

    /* If external payload check failed on open(), keep error stage visible */
    if (s->stage >= Z8_AD_STAGE_ERR_TASK && s->stage != Z8_AD_STAGE_DRAIN) {
        return;
    }

    uint64_t open_dt = (now >= s->sim_open_us) ? (now - s->sim_open_us) : 0ull;
    if (open_dt < (uint64_t)s->sim.scan_ready_us / 2ull) {
        s->stage    = Z8_AD_STAGE_LOADING;
        s->peer_cnt = 0u;
    } else if (open_dt < (uint64_t)s->sim.scan_ready_us) {
        s->stage    = Z8_AD_STAGE_SCANNING;
        s->peer_cnt = 0u;
        ad_strlcpy(s->err_detail, "B3 R08 N1 M2 C6", 17u);
    } else {
        uint32_t cnt = s->sim.peer_count;
        if (cnt > Z8_AD_MAX_PEERS) cnt = Z8_AD_MAX_PEERS;
        for (uint32_t i = 0u; i < cnt; ++i) {
            ad_strlcpy(s->peers[i], s->sim.peer_names[i], 17u);
        }
        s->peer_cnt      = cnt;
        s->stage         = cnt ? Z8_AD_STAGE_READY : Z8_AD_STAGE_SCANNING;
        s->err_detail[0] = '\0';
    }

    uint32_t id = s->core.live;
    if (!id) return;
    if (s->core.cancel == id || !z8_airdrop_core_running(&s->core)) {
        core_event(&s->core, id, Z8_AD_EV_RETIRED, 0ull, now);
        s->sim_active_job_id = 0u;
        return;
    }

    uint64_t dt = (now >= s->sim_job_start_us) ? (now - s->sim_job_start_us) : 0ull;
    uint8_t mode = (s->core.peer < Z8_AD_MAX_PEERS)
                 ? s->sim.peer_mode[s->core.peer]
                 : Z8_AD_SIM_PEER_ACCEPT;

    if (dt < (uint64_t)s->sim.ask_answer_us || mode == Z8_AD_SIM_PEER_NO_ANSWER) {
        return;
    }

    uint64_t fsz = s->sim_file_size ? s->sim_file_size : 8388608ull;
    if (s->core.state == Z8_AD_UI_WAIT) {
        if (mode == Z8_AD_SIM_PEER_DECLINE) {
            core_event(&s->core, id, Z8_AD_EV_DECLINE, 0ull, now);
            core_event(&s->core, id, Z8_AD_EV_RETIRED, 0ull, now);
            s->sim_active_job_id = 0u;
        } else {
            core_event(&s->core, id, Z8_AD_EV_ACCEPT, fsz, now);
        }
        return;
    }

    uint64_t up_dt = dt - (uint64_t)s->sim.ask_answer_us;
    uint64_t dur   = s->sim.upload_duration_us ? (uint64_t)s->sim.upload_duration_us : 1000000ull;

    if (mode == Z8_AD_SIM_PEER_LINK_LOSS && up_dt >= (dur / 2ull)) {
        core_event(&s->core, id, Z8_AD_EV_LINK, 0ull, now);
        core_event(&s->core, id, Z8_AD_EV_RETIRED, 0ull, now);
        s->sim_active_job_id = 0u;
        return;
    }

    if (up_dt >= dur) {
        core_event(&s->core, id, Z8_AD_EV_PROGRESS, fsz, now);
        core_event(&s->core, id, Z8_AD_EV_DONE, 0ull, now);
        core_event(&s->core, id, Z8_AD_EV_RETIRED, 0ull, now);
        s->sim_active_job_id = 0u;
    } else {
        uint64_t sent = (fsz / 1024ull) * up_dt / (dur / 1024ull ? dur / 1024ull : 1ull);
        if (sent > fsz) sent = fsz;
        core_event(&s->core, id, Z8_AD_EV_PROGRESS, sent, now);
    }
}

/* ---- Public Session Lifecycle & Input Actions ---- */

/* A card event can also arrive with the sheet already closed, or with a
 * playback fingerprint that is identical on the replacement card. */
static void ad_card_changed(Z8AirDropSession *s)
{
    __atomic_add_fetch(&s->media_generation, 1u, __ATOMIC_RELEASE);
    s->seen_epoch = 0ull;
    s->pending_reopen = 0u;
    core_stop(&s->core, Z8_AD_RES_CARD);
    if (s->core.cancel) {
        __atomic_store_n(&s->cancel_id, s->core.cancel, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&s->want_run, 0u, __ATOMIC_RELEASE);
}

int z8_airdrop_open(Z8AirDropSession *sess)
{
    if (!sess || !sess->initialized || !sess->hal.get_playback_item) return 0;
    ad_drain_events(sess, ad_now_us(sess));
    if (z8_airdrop_is_open(sess) || sess->core.live != 0u) return 0;

    Z8AdPbItem item;
    ad_memzero(&item, sizeof(item));
    if (sess->hal.get_playback_item(sess->hal.ctx, &item) != 0) return 0;
    if (!z8_airdrop_can_open_item(sess, &item)) return 0;

    uint64_t now = ad_now_us(sess);
    uint64_t epoch = (sess->seen_fp == item.fingerprint && sess->seen_epoch != 0ull)
                   ? sess->seen_epoch
                   : now;
    sess->seen_fp    = item.fingerprint;
    sess->seen_epoch = epoch;

    uint32_t slot = (item.handle >> 29) & 3u;
    if (sess->hal.media_same_epoch &&
        !sess->hal.media_same_epoch(sess->hal.ctx, slot, epoch)) {
        /* Reject the stale selection and let a later open observe new media. */
        ad_card_changed(sess);
        return 0;
    }

    /* Pre-resolve DCF format (.JPG, NEF+JPEG->.JPG, .HIF, NEF+HEIF->.HIF) */
    char resolved_path[48];
    char basename[32];
    uint8_t fmt = Z8_AD_FMT_NONE;
    uint64_t fsz = 0ull;
    if (z8_airdrop_resolve_dcf_file(sess, item.handle, item.kinds, epoch,
                                    item.dcf_path, resolved_path, basename,
                                    &fmt, &fsz) != 0) {
        return 0;
    }

    if (!core_open(&sess->core, item.handle, item.kinds, item.fingerprint, epoch, 0ull)) {
        return 0;
    }

    sess->selected_name[0] = 0;
    __atomic_store_n(&sess->touch_press_token, 0u, __ATOMIC_RELEASE);
    ++sess->session_open_count;
    sess->active_format   = fmt;
    sess->painted_hw_hash = 0xFFFFFFFFu;
    ad_strlcpy(sess->active_file_name, basename, sizeof(sess->active_file_name));
    ad_strlcpy(sess->req_dcf_path, item.dcf_path, sizeof(sess->req_dcf_path));
    (void)ad_probe_live_info_with_scratch(sess, item.handle, epoch, resolved_path,
                                          fmt, fsz, &sess->live, &sess->probe_scratch);

    if (sess->hal.backend_mode == Z8_AD_BACKEND_SIM) {
        sess->err_detail[0] = '\0';
        sess->peer_cnt      = 0u;
        sess->diag_cnt      = 0u;
        uint32_t check = z8_airdrop_load_external_payload(sess);
        ad_collect(sess->err_detail, &sess->detail);
        if (check != 0u) {
            sess->stage = check;
        } else {
            sess->sim_open_us   = now;
            sess->sim_file_size = (sess->live.send_as_live && sess->live.kind == Z8_AD_LIVE_NATIVE)
                                ? (sess->live.still_size + sess->live.mov_size)
                                : fsz;
            sess->stage         = Z8_AD_STAGE_LOADING;
        }
    } else {
        ad_hw_ensure_worker_started(sess);
    }

    ad_notify_ui(sess);
    return 1;
}

void z8_airdrop_activate_item(Z8AirDropSession *sess, uint32_t item)
{
    if (!sess || !sess->initialized) return;
    uint64_t now = ad_now_us(sess);

    if (sess->core.state == Z8_AD_UI_WAIT &&
        (now - sess->confirm_t0) < Z8_AD_BOUNCE_GUARD_US) {
        return;
    }

    uint32_t pcnt = __atomic_load_n(&sess->peer_cnt, __ATOMIC_ACQUIRE);
    if (sess->core.state == Z8_AD_UI_PICK && item < Z8_AD_MAX_PEERS && item >= pcnt) {
        return;
    }

    if (item >= z8_airdrop_items(&sess->core)) {
        return;
    }

    if (sess->core.state == Z8_AD_UI_PICK && item < Z8_AD_MAX_PEERS) {
        ad_strlcpy(sess->selected_name, sess->peers[item], sizeof sess->selected_name);
        if (!sess->selected_name[0]) return;
        core_pick(&sess->core, item);
        sess->confirm_t0 = now; /* The same OK press must not also send. */
        ad_notify_ui(sess);
        return;
    }

    if (sess->core.state == Z8_AD_UI_ASK && item == 1u) {
        if (sess->core.peer >= pcnt || sess->core.peer >= Z8_AD_MAX_PEERS ||
            !ad_streq16(sess->selected_name, sess->peers[sess->core.peer])) {
            core_stop(&sess->core, Z8_AD_RES_PEER_CHANGED);
            ad_notify_ui(sess);
            return;
        }
        Z8AdPbItem cur;
        ad_memzero(&cur, sizeof(cur));
        int pb_ok = (sess->hal.get_playback_item &&
                     sess->hal.get_playback_item(sess->hal.ctx, &cur) == 0 &&
                     z8_airdrop_can_open_item(sess, &cur));
        uint32_t slot = (sess->core.req.handle >> 29) & 3u;
        uint32_t same = (!sess->hal.media_same_epoch)
                      ? 1u
                      : sess->hal.media_same_epoch(sess->hal.ctx, slot, sess->core.req.epoch);

        if (!pb_ok || cur.fingerprint != sess->core.req.fp || !same) {
            core_stop(&sess->core, ad_is_preempted(sess) ? Z8_AD_RES_MODE : Z8_AD_RES_CARD);
            ad_notify_ui(sess);
            return;
        }

        char resolved_path[48];
        char basename[32];
        uint8_t fmt = Z8_AD_FMT_NONE;
        uint64_t fsz = 0ull;
        if (z8_airdrop_resolve_dcf_file(sess, sess->core.req.handle, sess->core.req.kinds,
                                        sess->core.req.epoch, cur.dcf_path,
                                        resolved_path, basename, &fmt, &fsz) != 0) {
            core_stop(&sess->core, Z8_AD_RES_CARD);
            ad_notify_ui(sess);
            return;
        }

        uint32_t started = core_confirm(&sess->core, now);
        if (started != 0u) {
            sess->confirm_t0    = now;
            sess->active_format = fmt;
            ad_strlcpy(sess->active_file_name, basename, sizeof(sess->active_file_name));

            if (sess->hal.backend_mode == Z8_AD_BACKEND_SIM) {
                sess->sim_job_start_us  = now;
                sess->sim_file_size     = (sess->live.send_as_live && sess->live.kind == Z8_AD_LIVE_NATIVE)
                                        ? (sess->live.still_size + sess->live.mov_size)
                                        : fsz;
                sess->sim_active_job_id = started;
            } else {
                sess->req_handle = sess->core.req.handle;
                sess->req_kinds  = sess->core.req.kinds;
                sess->req_epoch  = sess->core.req.epoch;
                sess->req_peer   = sess->core.peer;
                ad_strlcpy(sess->req_dcf_path, cur.dcf_path, sizeof(sess->req_dcf_path));
                __atomic_store_n(&sess->cancel_id, 0u, __ATOMIC_RELEASE);
                __atomic_store_n(&sess->req_id, started, __ATOMIC_RELEASE);
            }
        }
        ad_notify_ui(sess);
        return;
    }

    z8_airdrop_back(sess);
}

void z8_airdrop_back(Z8AirDropSession *sess)
{
    if (!sess || !sess->initialized) return;
    __atomic_store_n(&sess->touch_press_token, 0u, __ATOMIC_RELEASE);
    core_back(&sess->core);
    if (sess->core.cancel != 0u) {
        __atomic_store_n(&sess->cancel_id, sess->core.cancel, __ATOMIC_RELEASE);
    }
    if (sess->core.state == Z8_AD_UI_OFF) {
        __atomic_store_n(&sess->want_run, 0u, __ATOMIC_RELEASE);
        sess->pending_reopen = 0u;
    }
    ad_notify_ui(sess);
}

void z8_airdrop_close(Z8AirDropSession *sess)
{
    if (!sess || !sess->initialized) return;
    core_leave(&sess->core, Z8_AD_RES_MODE);
    __atomic_store_n(&sess->touch_press_token, 0u, __ATOMIC_RELEASE);
    sess->pending_reopen    = 0u;
    __atomic_store_n(&sess->want_run, 0u, __ATOMIC_RELEASE);
    if (sess->core.cancel != 0u) {
        __atomic_store_n(&sess->cancel_id, sess->core.cancel, __ATOMIC_RELEASE);
    }
    if (sess->hal.backend_mode == Z8_AD_BACKEND_SIM) {
        ad_sim_step(sess, ad_now_us(sess));
    }
    ad_notify_ui(sess);
}

void z8_airdrop_step(Z8AirDropSession *sess)
{
    if (!sess || !sess->initialized) return;

    uint64_t now = ad_now_us(sess);
    Z8AdPbItem cur;
    ad_memzero(&cur, sizeof(cur));
    int has_item = (sess->hal.get_playback_item &&
                    sess->hal.get_playback_item(sess->hal.ctx, &cur) == 0 &&
                    cur.view_active);
    if (has_item && sess->seen_fp != cur.fingerprint) {
        sess->seen_fp    = cur.fingerprint;
        sess->seen_epoch = now;
    }

    /* Shutter half-press / movie record immediate preemption -> bounded <= 400 ms exit */
    if (sess->hal.is_recording_or_halfpress &&
        sess->hal.is_recording_or_halfpress(sess->hal.ctx) != 0u &&
        (sess->core.state != Z8_AD_UI_OFF || sess->worker.id != 0)) {
        z8_airdrop_on_system_event(sess, Z8_AD_SYS_EVENT_MODE_SWITCH);
        return;
    }

    uint32_t again = sess->ui_refresh_again;
    sess->ui_refresh_again = 0u;

    if (sess->core.state == Z8_AD_UI_OFF && sess->core.live == 0u &&
        (sess->hal.backend_mode == Z8_AD_BACKEND_SIM || sess->worker.id == 0)) {
        if (again && has_item && sess->hal.request_ui_redraw) {
            sess->hal.request_ui_redraw(sess->hal.ctx);
        }
        return;
    }

    uint32_t before = (uint32_t)sess->core.state | (z8_airdrop_percent(&sess->core) << 8);
    uint32_t slot   = (sess->core.req.handle >> 29) & 3u;
    uint32_t same   = (!sess->hal.media_same_epoch || !sess->core.req.epoch)
                    ? 1u
                    : sess->hal.media_same_epoch(sess->hal.ctx, slot, sess->core.req.epoch);
    if (sess->hal.card_is_ok && !sess->hal.card_is_ok(sess->hal.ctx, slot)) {
        same = 0u;
    }

    if (sess->core.state != Z8_AD_UI_OFF) {
        if (!same) {
            if (sess->core.state != Z8_AD_UI_END) ad_card_changed(sess);
        } else if (!has_item) {
            core_stop(&sess->core, Z8_AD_RES_MODE);
        } else if (cur.fingerprint != sess->core.req.fp) {
            core_leave(&sess->core, Z8_AD_RES_MODE);
        } else {
            core_tick(&sess->core, now, same);
        }
    }

    if (sess->hal.backend_mode == Z8_AD_BACKEND_SIM) {
        ad_sim_step(sess, now);
        uint32_t after = (uint32_t)sess->core.state | (z8_airdrop_percent(&sess->core) << 8) |
                         (sess->stage << 16) | (sess->peer_cnt << 24);
        if (sess->core.live != 0u ||
            (sess->core.state != Z8_AD_UI_OFF && sess->core.state != Z8_AD_UI_END)) {
            if (sess->hal.arm_ui_timer) sess->hal.arm_ui_timer(sess->hal.ctx, Z8_AD_TICK_MS);
        }
        if (after != sess->painted_hw_hash || before != (after & 0xFFFFu)) {
            sess->painted_hw_hash = after;
            ad_notify_ui(sess);
        } else if (again && sess->hal.request_ui_redraw) {
            sess->hal.request_ui_redraw(sess->hal.ctx);
        }
        return;
    }

    int32_t had_worker = sess->worker.id;
    ad_hw_poll(sess, now);
    if (had_worker != 0 && sess->worker.id == 0 && sess->core.state == Z8_AD_UI_OFF) {
        if (sess->hal.request_ui_redraw) sess->hal.request_ui_redraw(sess->hal.ctx);
    }

    uint32_t cur_hw = __atomic_load_n(&sess->stage, __ATOMIC_ACQUIRE) |
                      (__atomic_load_n(&sess->peer_cnt, __ATOMIC_ACQUIRE) << 8) |
                      (__atomic_load_n(&sess->diag_cnt, __ATOMIC_ACQUIRE) << 12) |
                      ((ad_hash_str16(sess->err_detail) & 0xFFFFu) << 16);
    int hw_changed = (cur_hw != sess->painted_hw_hash);
    sess->painted_hw_hash = cur_hw;

    /* Keep timer armed while worker.id != 0 so -41 E_OBJ reap retries always complete! */
    if (sess->core.live != 0u || sess->worker.id != 0 ||
        (sess->core.state != Z8_AD_UI_OFF && sess->core.state != Z8_AD_UI_END)) {
        if (sess->hal.arm_ui_timer) {
            sess->hal.arm_ui_timer(sess->hal.ctx, Z8_AD_TICK_MS);
        }
    }

    uint32_t after = (uint32_t)sess->core.state | (z8_airdrop_percent(&sess->core) << 8);
    if (has_item && (before != after || hw_changed)) {
        ad_notify_ui(sess);
    } else if (again && has_item && sess->hal.request_ui_redraw) {
        sess->hal.request_ui_redraw(sess->hal.ctx);
    }
}

/* ---- System Event 7 Shutdown & Mode Preempt Handler (Fixes Bug #2: <= 400 ms) ---- */

void z8_airdrop_on_system_event(Z8AirDropSession *sess, uint32_t event_id)
{
    if (!sess || !sess->initialized) return;

    if (event_id == Z8_AD_SYS_EVENT_SHUTDOWN_CANCEL ||
        event_id == Z8_AD_SYS_EVENT_RESUME_DONE) {
        __atomic_store_n(&sess->standby_latched, 0u, __ATOMIC_RELEASE);
        if (sess->worker.id == 0) {
            __atomic_store_n(&sess->shutdown_req, 0u, __ATOMIC_RELEASE);
        }
        return;
    }

    if (event_id >= Z8_AD_SYS_EVENT_CARD_MIN && event_id <= Z8_AD_SYS_EVENT_CARD_MAX) {
        ad_card_changed(sess);
        ad_notify_ui(sess);
        return;
    }

    if (event_id != Z8_AD_SYS_EVENT_SHUTDOWN &&
        event_id != Z8_AD_SYS_EVENT_MODE_SWITCH) {
        return;
    }

    uint64_t t0 = ad_now_us(sess);
    if (event_id == Z8_AD_SYS_EVENT_SHUTDOWN) {
        __atomic_store_n(&sess->standby_latched, 1u, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&sess->shutdown_req, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&sess->want_run, 0u, __ATOMIC_RELEASE);
    sess->pending_reopen    = 0u;
    __atomic_store_n(&sess->touch_press_token, 0u, __ATOMIC_RELEASE);

    core_leave(&sess->core, Z8_AD_RES_MODE);
    if (sess->core.cancel != 0u) {
        __atomic_store_n(&sess->cancel_id, sess->core.cancel, __ATOMIC_RELEASE);
    }

    if (sess->hal.backend_mode == Z8_AD_BACKEND_SIM) {
        ad_sim_step(sess, t0);
        ad_release_sleep_inhibit_once(sess);
        sess->last_shutdown_elapsed_us = ad_now_us(sess) - t0;
        if (sess->hal.request_ui_redraw) sess->hal.request_ui_redraw(sess->hal.ctx);
        return;
    }

    /* Immediately set abort_flag = 1 and issue ZR_AD_CMD_SHUTDOWN_EXIT = 5 to Linux */
    uint32_t exit_seq = 0u;
    if (sess->shm_aligned) {
        volatile struct zr_ad_main_ctrl *mc = ZR_AD_MAIN_PTR(sess->shm_aligned);
        volatile struct zr_ad_linux_stat *ls = ZR_AD_LINUX_PTR(sess->shm_aligned);
        exit_seq = ad_issue_shm_cmd(sess, mc, ls, ZR_AD_CMD_SHUTDOWN_EXIT, 1u);

        uint32_t last_wl = ls->wl_regon_req;
        for (uint32_t step = 0u; step < 34u; ++step) {
            uint64_t elapsed = ad_now_us(sess) - t0;
            if (elapsed + 45000ull >= Z8_AD_SHUTDOWN_BUDGET_US) break;

            ad_dcache_inval(sess, (void *)(uintptr_t)ls, (uint32_t)sizeof(*ls));
            ad_service_wl_regon(sess, mc, ls, &last_wl, 1u);

            int linux_acked = (ls->cmd_ack_seq == exit_seq) &&
                              (ls->linux_state == ZR_AD_ST_IDLE_STOCK ||
                               ls->linux_state == ZR_AD_ST_UNINIT);
            int worker_done = (sess->worker.id == 0) ||
                              (__atomic_load_n(&sess->worker.done, __ATOMIC_ACQUIRE) != 0u);
            if (linux_acked && worker_done) {
                break;
            }
            ad_sleep_ms(sess, 10u);
        }
    } else if (sess->worker.id > 0) {
        for (uint32_t step = 0u; step < 34u; ++step) {
            if ((ad_now_us(sess) - t0) + 45000ull >= Z8_AD_SHUTDOWN_BUDGET_US) break;
            if (__atomic_load_n(&sess->worker.done, __ATOMIC_ACQUIRE) != 0u) break;
            ad_sleep_ms(sess, 10u);
        }
    }

    /* Stop BLE advertising quickly within remaining budget, pull WL_REG_ON low, release sleep inhibit */
    uint32_t ble_loops = ((ad_now_us(sess) - t0) + 25000ull < Z8_AD_SHUTDOWN_BUDGET_US) ? 2u : 0u;
    ad_ble_stop_fast(sess, ble_loops);
    if (sess->hal.wl_regon) {
        sess->hal.wl_regon(sess->hal.ctx, 0u);
    }
    ad_release_sleep_inhibit_once(sess);

    /* Attempt clean task reap if worker reached dormancy */
    if (sess->worker.id > 0 &&
        __atomic_load_n(&sess->worker.done, __ATOMIC_ACQUIRE) != 0u &&
        sess->hal.rtos_delete_task) {
        int32_t rc = sess->hal.rtos_delete_task(sess->hal.ctx, sess->worker.id);
        if (rc != Z8_AD_RTOS_E_OBJ) {
            sess->worker.id   = 0;
            sess->worker.done = 0u;
        } else {
            ++sess->worker_reap_eobj_retries;
        }
    }

    /* If this was a mode-switch / half-press preempt (not power-off), clear shutdown_req once worker reaped */
    if (event_id == Z8_AD_SYS_EVENT_MODE_SWITCH && sess->worker.id == 0) {
        __atomic_store_n(&sess->shutdown_req, 0u, __ATOMIC_RELEASE);
    }

    sess->last_shutdown_elapsed_us = ad_now_us(sess) - t0;
    if (sess->hal.request_ui_redraw) {
        sess->hal.request_ui_redraw(sess->hal.ctx);
    }
}

void z8_airdrop_system_event_global(uint32_t event_id)
{
    z8_airdrop_on_system_event(&g_z8_ad_default_sess, event_id);
}
