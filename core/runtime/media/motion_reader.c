/* SPDX-License-Identifier: GPL-3.0-only */
/* The playback module can read existing Motion Photos regardless of which
 * capture modules are installed. No capture or packing functions live here. */
#include <stdint.h>
#include <string.h>

typedef uint8_t B;
typedef uint64_t U;

static unsigned mp_be32(const B *p) {
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3];
}

static unsigned mp_le32(const B *p) {
    return ((unsigned)p[3] << 24) | ((unsigned)p[2] << 16) | ((unsigned)p[1] << 8) | p[0];
}

#if defined(__aarch64__) && !defined(__APPLE__) && !defined(LIVE_HOST_TEST)
/* Linked into Stage 1 to preserve the playback bank size. */
#define MP_PB_PROBE_SEC __attribute__((noinline, minsize))
#define MP_PB_IO_SEC    __attribute__((noinline, minsize))
#define MP_PB_FN(a, t) ((t)(uintptr_t)(a))

typedef struct {
    uint32_t key;
    uint32_t epoch;
    uint32_t base;
    uint32_t len;
    uint32_t pos;
} MpPbHandle;

MP_PB_IO_SEC int32_t z8_mp_pb_open_tail(void *handles_void, const volatile uint32_t *media_epoch,
                                        uint32_t base, uint32_t len, const char *nb_to, uint32_t b) {
    MpPbHandle *handles = (MpPbHandle *)handles_void;
    uint32_t epoch = __atomic_load_n(media_epoch, __ATOMIC_ACQUIRE);
    int32_t fd = MP_PB_FN(0x402dd4f8, int32_t(*)(const char *, uint32_t, uint32_t))(nb_to, 0u, b);
    if (fd < 0 || (uint32_t)fd == 0x7fff0000u) return fd;
    U end = 0u, pos = 0u;
    if (MP_PB_FN(0x402dd8e8, uint32_t(*)(int32_t, int64_t, uint32_t, U *))(fd, 0, 2u, &end) &&
        end == (U)base + len &&
        MP_PB_FN(0x402dd8e8, uint32_t(*)(int32_t, int64_t, uint32_t, U *))(fd, (int64_t)base, 0u, &pos) &&
        pos == (U)base && epoch == __atomic_load_n(media_epoch, __ATOMIC_ACQUIRE)) {
        for (int i = 0; i < 8; i++) {
            if (!__atomic_load_n(&handles[i].key, __ATOMIC_ACQUIRE)) {
                handles[i].base = base;
                handles[i].len = len;
                handles[i].pos = 0u;
                handles[i].epoch = epoch;
                __atomic_store_n(&handles[i].key, (uint32_t)fd + 1u, __ATOMIC_RELEASE);
                return fd;
            }
        }
    }
    MP_PB_FN(0x402dd558, uint32_t(*)(int32_t))(fd);
    return -1;
}

MP_PB_IO_SEC uint32_t z8_mp_pb_read(void *handle_void, const volatile uint32_t *media_epoch,
                                    int32_t fd, void *p, uint32_t n, uint32_t *got) {
    MpPbHandle *h = (MpPbHandle *)handle_void;
    uint32_t done = 0u;
    if (got) *got = 0u;
    uint32_t ep = h->epoch, pos = h->pos, len = h->len;
    if (ep != __atomic_load_n(media_epoch, __ATOMIC_ACQUIRE) || pos > len) return (uint32_t)-1;
    if (n > len - pos) n = len - pos;
    if (!n) return 0u;
    uint32_t rc = MP_PB_FN(0x402dd6c8, uint32_t(*)(int32_t, void *, uint32_t, uint32_t *))(fd, p, n, &done);
    if (rc || done > n) {
        h->pos = 0xffffffffu;
        return rc ? rc : (uint32_t)-1;
    }
    h->pos = pos + done;
    if (got) *got = done;
    return 0u;
}

MP_PB_IO_SEC uint32_t z8_mp_pb_seek(void *handle_void, const volatile uint32_t *media_epoch,
                                    int32_t fd, int64_t d, uint32_t origin, void *out, int narrow) {
    MpPbHandle *h = (MpPbHandle *)handle_void;
    uint32_t ep = h->epoch, cur = h->pos, len = h->len, base = h->base;
    if (ep != __atomic_load_n(media_epoch, __ATOMIC_ACQUIRE) || origin > 2u || cur > len) return 0u;
    int64_t start = (origin == 2u) ? (int64_t)len : (origin == 1u) ? (int64_t)cur : 0;
    if (d < -start || d > (int64_t)len - start) return 0u;
    U pos = 0u, want = (U)base + (U)(start + d);
    if (!MP_PB_FN(0x402dd8e8, uint32_t(*)(int32_t, int64_t, uint32_t, U *))(fd, (int64_t)want, 0u, &pos) ||
        pos != want) {
        h->pos = 0xffffffffu;
        return 0u;
    }
    uint32_t next = (uint32_t)(start + d);
    h->pos = next;
    if (out) {
        if (narrow) { *(uint32_t *)out = next; }
        else { U v = next; memcpy(out, &v, sizeof(v)); }
    }
    return 1u;
}

static int mp_pb_good(int32_t fd) { return fd >= 0 && (uint32_t)fd != 0x7fff0000u; }
static uint32_t mp_pb_le16(const B *p) { return (uint32_t)p[1] << 8 | p[0]; }
static int mp_pb_readat(int32_t fd, U pos, void *p, uint32_t n) {
    U out = 0u;
    uint32_t done = 0u;
    return MP_PB_FN(0x402dd8e8, uint32_t(*)(int32_t, int64_t, uint32_t, U *))(fd, (int64_t)pos, 0u, &out) &&
           out == pos &&
           !MP_PB_FN(0x402dd6c8, uint32_t(*)(int32_t, void *, uint32_t, uint32_t *))(fd, p, n, &done) &&
           done == n;
}
static const B *mp_pb_find_after(const B *p, uint32_t n, const char *s, uint32_t k) {
    for (uint32_t i = 0u; i + k <= n; i++) {
        if (p[i] == (B)s[0] && !memcmp(p + i, s, k)) return p + i + k;
    }
    return 0;
}
#define MP_PB_FIND(b, n, t) mp_pb_find_after((b), (n), (t), (uint32_t)(sizeof(t) - 1u))
static const B *mp_pb_tag(const B *t, uint32_t off, uint32_t id) {
    if (off < 8u || off > 1500u) return 0;
    uint32_t count = mp_pb_le16(t + off);
    off += 2u;
    if (count > (1524u - off) / 12u) return 0;
    for (uint32_t j = 0u; j < count; j++, off += 12u) {
        if (mp_pb_le16(t + off) == id) return t + off;
    }
    return 0;
}
static MP_PB_PROBE_SEC int mp_pb_capture_dt(int32_t fd, B *b, B out[21]) {
    if (!mp_pb_readat(fd, 0u, b, 1536u) || memcmp(b, "\xff\xd8\xff\xe1", 4) ||
        memcmp(b + 6, "Exif\0\0II*\0", 10)) return 0;
    const B *t = b + 12u;
    const B *v = mp_pb_tag(t, mp_le32(t + 4u), 0x8769u);
    if (!v || mp_pb_le16(v + 2u) != 4u || mp_le32(v + 4u) != 1u) return 0;
    uint32_t a = mp_le32(v + 8u);
    const B *d = mp_pb_tag(t, a, 0x9003u), *s = mp_pb_tag(t, a, 0x9291u);
    if (!d || !s || mp_pb_le16(d + 2u) != 2u || mp_pb_le16(s + 2u) != 2u ||
        mp_le32(d + 4u) != 20u || mp_le32(d + 8u) > 1504u || mp_le32(s + 4u) != 3u) return 0;
    d = t + mp_le32(d + 8u);
    s += 8u;
    if (d[19] || s[2] || s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9') return 0;
    for (uint32_t i = 0u; i < 19u; i++) {
        int c = (i == 10u) ? ' ' : (i == 4u || i == 7u || i == 13u || i == 16u) ? ':' : 0;
        if (c ? (d[i] != c) : (d[i] < '0' || d[i] > '9')) return 0;
    }
    memcpy(out, d, 19u);
    memcpy(out + 19u, s, 2u);
    return 1;
}
MP_PB_PROBE_SEC int z8_mp_pb_probe_clip(int32_t fd, const char *native_path,
                                        const char uuid[36], uint32_t out_clip[4], int changed) {
    B b[1536], t1[21], t2[21];
    U z = 0u;
    if (!MP_PB_FN(0x402dd8e8, uint32_t(*)(int32_t, int64_t, uint32_t, U *))(fd, 0, 2u, &z) ||
        z < 70000u || z > 0x30000000u || !mp_pb_readat(fd, 0u, b, 12u) ||
        memcmp(b, "\xff\xd8\xff\xe1", 4)) return 0;
    uint32_t a = 4u + (uint32_t)b[4] * 256u + b[5];
    if (!mp_pb_readat(fd, a, b, sizeof(b)) || memcmp(b, "\xff\xe1", 2) ||
        memcmp(b + 4, "http://ns.adobe.com/xap/1.0/\0", 29) ||
        !MP_PB_FIND(b, sizeof(b), "GCamera:MotionPhoto=\"1\"")) return 0;
    const B *p = MP_PB_FIND(b, sizeof(b), "Item:Mime=\"video/quicktime\" Item:Semantic=\"MotionPhoto\" Item:Length=\"");
    if (!p || p > b + sizeof(b) - 12u) return -1;
    uint32_t len = 0u;
    while (*p >= '0' && *p <= '9' && len <= 0x10000000u) len = len * 10u + (uint32_t)(*p++ - '0');
    if (*p != '\"' || len < 2048u || len > 0x10000000u || (U)len + a + 700u > z) return -1;
    uint32_t base = (uint32_t)(z - len);
    if (!mp_pb_readat(fd, (U)base - 2u, b, 34u) || memcmp(b, "\xff\xd9", 2) ||
        mp_be32(b + 2) != 24u || memcmp(b + 6, "ftypqt  ", 8) || memcmp(b + 30, "mdat", 4)) return -1;
    U q = 24ull + mp_be32(b + 26);
    if (q <= 32u || q + 1024u > len || !mp_pb_readat(fd, (U)base + q, b, 8u) ||
        mp_be32(b) != len - q || memcmp(b + 4, "moov", 4) || !mp_pb_readat(fd, z - 1024u, b, 1024u)) return -1;
    p = MP_PB_FIND(b, 1024u, "com.apple.quicktime.content.identifier");
    if (!p || p > b + 1024u - 68u || memcmp(p + 32, uuid, 36) ||
        !MP_PB_FIND(b, 1024u, "com.apple.quicktime.still-image-time")) return -1;
    uint32_t w = 0u, h = 0u, nikon = 0u;
    q += 8u;
    for (uint32_t i = 0u; i < 48u && q + 16u <= len; i++) {
        if (!mp_pb_readat(fd, (U)base + q, b, 16u)) return -1;
        uint32_t n = mp_be32(b), k = mp_be32(b + 4);
        if (n < 8u || n > len - q) return -1;
        if (k == 0x7472616bu && !w) {
            uint32_t tk = mp_be32(b + 8);
            if (tk < 92u || tk > n - 8u || mp_be32(b + 12) != 0x746b6864u ||
                !mp_pb_readat(fd, (U)base + q + tk, b, 8u)) return -1;
            w = mp_be32(b) >> 16;
            h = mp_be32(b + 4) >> 16;
        }
        if (k == 0x75647461u && n >= 4096u && mp_be32(b + 12) == 0x4e434454u && mp_be32(b + 8) <= n - 8u) nikon = 1u;
        q += n;
    }
    if (q != len || !w || !h || w > 1920u || h > 1088u || !nikon) return -1;
    if (changed) {
        if (memcmp(native_path + 25, ".JPG", 5) || !mp_pb_capture_dt(fd, b, t1)) return -1;
        int32_t orig = MP_PB_FN(0x402dd4f8, int32_t(*)(const char *, uint32_t, uint32_t))(native_path, 0u, 0x20u);
        if (!mp_pb_good(orig)) return -1;
        int ok = mp_pb_capture_dt(orig, b, t2);
        if (MP_PB_FN(0x402dd558, uint32_t(*)(int32_t))(orig) || !ok || memcmp(t1, t2, 21)) return -1;
    }
    out_clip[0] = base;
    out_clip[1] = len;
    out_clip[2] = w;
    out_clip[3] = h;
    return 1;
}
#endif
