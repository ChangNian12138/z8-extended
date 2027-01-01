/* SPDX-License-Identifier: GPL-3.0-only */
/* Portable Android Motion Photo (MP02) packer.
 * Freestanding C11, zero fixed addresses, zero dynamic allocation, no SIMD. */
#include "mp_pack.h"
#include <string.h>

#if defined(__aarch64__) && !defined(__APPLE__) && !defined(LIVE_HOST_TEST)
#define MP_PACK_A_SEC __attribute__((section(".reserve_slot_a"), noinline, minsize))
#define MP_PACK_B_SEC __attribute__((section(".reserve_slot_b"), noinline, minsize))
#define MP_PACK_C_SEC __attribute__((section(".reserve_slot_c"), noinline, minsize))
#else
#define MP_PACK_A_SEC
#define MP_PACK_B_SEC
#define MP_PACK_C_SEC
#endif

typedef uint8_t B;
typedef uint64_t U;
typedef live_file_ops Ops;

static int mp_stopped(const Ops *f) {
    return f->cancelled && f->cancelled(f->opaque);
}

static int mp_get(const Ops *f, int fd, B *p, size_t n) {
    size_t got = 0;
    return f->read(f->opaque, fd, p, n, &got) || got != n;
}

static int mp_put(const Ops *f, int fd, const B *p, size_t n) {
    size_t got = 0;
    return f->write(f->opaque, fd, p, n, &got) || got != n;
}

static int mp_at(const Ops *f, int fd, U pos) {
    U actual = ~pos;
    return f->seek(f->opaque, fd, pos, &actual) || actual != pos;
}

static MP_PACK_A_SEC int mp_pump(const Ops *f, int in, int out, B *p, size_t cap, size_t n) {
    while (n) {
        if (mp_stopped(f)) return -2;
        size_t k = n < cap ? n : cap;
        if (mp_get(f, in, p, k) || mp_put(f, out, p, k)) return -1;
        if (f->yield) f->yield(f->opaque);
        n -= k;
    }
    return 0;
}

static unsigned mp_be32(const B *p) {
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3];
}

static unsigned mp_le32(const B *p) {
    return ((unsigned)p[3] << 24) | ((unsigned)p[2] << 16) | ((unsigned)p[1] << 8) | p[0];
}

static int mp_finish(const Ops *f, int *fd) {
    int n = *fd;
    *fd = -1;
    return n >= 0 && f->close(f->opaque, n);
}

static B *mp_decimal(B *p, unsigned x) {
    B d[10];
    unsigned i = 0;
    do {
        d[i++] = (B)('0' + x % 10u);
        x /= 10u;
    } while (x);
    while (i) *p++ = d[--i];
    return p;
}

/* The Nikon XMP packet has space between </x:xmpmeta> and the packet trailer PI.
 * Insert the GCamera/Container rdf:Description first while keeping APP1 length
 * and all MPF preview offsets strictly unchanged. */
static MP_PACK_B_SEC unsigned mp_packet(B *p, unsigned n, unsigned ts) {
    B *start = p;
#define MP_APP(t) do { memcpy(p, (t), sizeof(t) - 1u); p += sizeof(t) - 1u; } while (0)
    MP_APP("<rdf:Description rdf:about=\"\" xmlns:GCamera=\"http://ns.google.com/photos/1.0/camera/\" "
           "xmlns:Container=\"http://ns.google.com/photos/1.0/container/\" "
           "xmlns:Item=\"http://ns.google.com/photos/1.0/container/item/\" "
           "GCamera:MotionPhoto=\"1\" GCamera:MotionPhotoVersion=\"1\" GCamera:MotionPhotoPresentationTimestampUs=\"");
    p = mp_decimal(p, ts);
    MP_APP("\"><Container:Directory><rdf:Seq><rdf:li rdf:parseType=\"Resource\"><Container:Item "
           "Item:Mime=\"image/jpeg\" Item:Semantic=\"Primary\"/></rdf:li><rdf:li rdf:parseType=\"Resource\">"
           "<Container:Item Item:Mime=\"video/quicktime\" Item:Semantic=\"MotionPhoto\" Item:Length=\"");
    p = mp_decimal(p, n);
    MP_APP("\"/></rdf:li></rdf:Seq></Container:Directory></rdf:Description>");
#undef MP_APP
    return (unsigned)(p - start);
}

static unsigned mp_find(const B *b, unsigned n, const char *s, unsigned k) {
    for (unsigned i = 0; i + k <= n; i++) {
        if (b[i] == (B)s[0] && !memcmp(b + i, s, k)) return i;
    }
    return n;
}
#define MP_FIND(b, n, t) mp_find((b), (n), (t), (unsigned)(sizeof(t) - 1u))

static unsigned mp_seg(const B *b) {
    return (unsigned)b[2] * 256u + (unsigned)b[3] + 2u;
}

static MP_PACK_B_SEC int mp_patch_xmp(B *b, unsigned n, unsigned file, unsigned m, unsigned ts) {
    if (n < 131072u || memcmp(b, "\xff\xd8\xff\xe1", 4) || memcmp(b + 6, "Exif\0\0", 6)) return -1;
    unsigned a = 2u + mp_seg(b + 2);
    B *x = b + a;
    if (a > 66000u || memcmp(x, "\xff\xe1", 2) || memcmp(x + 4, "http://ns.adobe.com/xap/1.0/\0", 29)) return -1;
    unsigned z = mp_seg(x);
    if (z < 1200u || a + z + 108u > n - 1024u) return -1;
    unsigned i = MP_FIND(x, z, "<rdf:Description");
    unsigned j = MP_FIND(x, z, "</x:xmpmeta>");
    if (i >= 800u || j <= i || j + 1024u > z || MP_FIND(x, z, "GCamera:MotionPhoto=") != z) return -1;
    j += 12u;
    unsigned k = mp_packet(b + n - 1024u, m, ts);
    for (unsigned t = 0; t < k; t++) {
        if (x[j + t] != ' ') return -1;
    }
    memmove(x + i + k, x + i, j - i);
    memcpy(x + i, b + n - 1024u, k);
    B *v = x + z + 4u;
    if (memcmp(v - 4, "\xff\xe2", 2) || memcmp(v, "MPF\0II*\0", 8) ||
        mp_le32(v + 46) != 50u || mp_le32(v + 34) != 3u) return -1;
    unsigned end = mp_le32(v + 58);
    unsigned base = (unsigned)(v + 4u - b);
    if (end < base || end >= file ||
        mp_le32(v + 78) < end - base || mp_le32(v + 78) > file - base ||
        mp_le32(v + 74) > file - base - mp_le32(v + 78) ||
        mp_le32(v + 94) < mp_le32(v + 78) + mp_le32(v + 74) ||
        mp_le32(v + 94) > file - base ||
        mp_le32(v + 90) > file - base - mp_le32(v + 94)) return -1;
    return 0;
}

MP_PACK_C_SEC int mp_check_mov_slice(const Ops *f, int fd, B *b, const char id[36],
                                   U off, U len, unsigned *ts) {
    if (!f || !b || !id || !ts) return -1;
    if (len < 1024u || len > 0x10000000u || mp_at(f, fd, off) || mp_get(f, fd, b, 32) ||
        mp_be32(b) != 24u || memcmp(b + 4, "ftypqt  ", 8) || memcmp(b + 28, "mdat", 4)) return -1;
    U q = 24ull + mp_be32(b + 24);
    if (q <= 32u || q + 1024u > len || mp_at(f, fd, off + q) || mp_get(f, fd, b, 8) ||
        mp_be32(b) != len - q || memcmp(b + 4, "moov", 4)) return -1;
    unsigned nikon = 0, w = 0, h = 0;
    q += 8u;
    for (unsigned j = 0; j < 48u && q + 16u <= len; j++) {
        if (mp_at(f, fd, off + q) || mp_get(f, fd, b, 16)) return -1;
        unsigned n = mp_be32(b);
        if (n < 8u || n > len - q) return -1;
        if (mp_be32(b + 4) == 0x7472616bu && !w) {
            unsigned tk = mp_be32(b + 8);
            if (tk < 92u || tk > n - 8u || mp_be32(b + 12) != 0x746b6864u ||
                mp_at(f, fd, off + q + tk) || mp_get(f, fd, b, 8)) return -1;
            w = mp_be32(b) >> 16;
            h = mp_be32(b + 4) >> 16;
        }
        if (mp_be32(b + 4) == 0x75647461u && n >= 4096u &&
            mp_be32(b + 12) == 0x4e434454u && mp_be32(b + 8) <= n - 8u) nikon = 1u;
        q += n;
    }
    if (q != len || !nikon || !w || !h || w > 1920u || h > 1088u ||
        mp_at(f, fd, off + len - 1024u) || mp_get(f, fd, b, 1024)) return -1;
    unsigned i = MP_FIND(b, 1024u, "com.apple.quicktime.content.identifier");
    if (i + 106u > 1024u || memcmp(b + i + 70u, id, 36)) return -1;
    for (i += 106u; i + 36u <= 1024u; i++) {
        if (mp_be32(b + i) == 0x656c7374u && mp_be32(b + i - 4) == 40u &&
            mp_be32(b + i + 4) == 0u && mp_be32(b + i + 8) == 2u &&
            mp_be32(b + i + 16) == 0xffffffffu) {
            *ts = mp_be32(b + i + 12);
            return (*ts > 60000000u ||
                    MP_FIND(b + i, 1024u - i, "com.apple.quicktime.still-image-time") == 1024u - i)
                   ? -1 : 0;
        }
    }
    return -1;
}

static MP_PACK_A_SEC int mp_compare_data(const Ops *f, int fd, int in, U len, B *b, size_t cap) {
    size_t half = (cap >> 1) & ~(size_t)63u;
    while (len) {
        size_t n = len < half ? (size_t)len : half;
        if (mp_stopped(f)) return -2;
        if (mp_get(f, in, b, n) || mp_get(f, fd, b + half, n) || memcmp(b, b + half, n)) return -1;
        len -= n;
        if (f->yield) f->yield(f->opaque);
    }
    return 0;
}

static MP_PACK_A_SEC int mp_verify_tail(const Ops *f, int fd, int in, U offset,
                                      U base, U len, B *b, size_t cap,
                                      const char id[36], unsigned ts) {
    U z = 0;
    unsigned stamp = 0;
    if (f->file_size(f->opaque, fd, &z) || z != base + len ||
        mp_check_mov_slice(f, fd, b, id, base, len, &stamp) || ts != stamp ||
        mp_at(f, fd, base - 2u) || mp_get(f, fd, b, 2) || b[0] != 255u || b[1] != 217u ||
        mp_at(f, in, offset)) return -1;
    return mp_compare_data(f, fd, in, len, b, cap);
}

MP_PACK_A_SEC int mp_pack_from_tail(const Ops *f, const char *src, U len,
                                  const char *mov_src, U mov_tail_bytes,
                                  const char *dst, const char id[36],
                                  B *b, size_t cap, unsigned *rm) {
    if (rm) *rm = 0;
    if (!f || !src || !mov_src || !dst || !id || !f->open_read || !f->create_exclusive ||
        !f->seek || !f->read || !f->write || !f->close || !f->remove_owned || !f->file_size) return -1;
    if (cap < 262144u || !b || ((uintptr_t)b & 7u) || len < 131072u || len > 0x20000000u) return -1;
    int in = -1, out = -1, video = -1, rc = -1, own = 0;
    U m = 0, total = 0, off = 0, s = 0;
    unsigned ts = 0;
    if (mp_stopped(f)) return -2;
    if (f->open_read(f->opaque, mov_src, &video) || f->file_size(f->opaque, video, &total) ||
        total < mov_tail_bytes) goto done;
    m = mov_tail_bytes ? mov_tail_bytes : total;
    off = total - m;
    if (mp_check_mov_slice(f, video, b, id, off, m, &ts) || mp_at(f, video, off)) goto done;
    if (f->open_read(f->opaque, src, &in) || f->file_size(f->opaque, in, &s) || s != len ||
        mp_at(f, in, len - 2u) || mp_get(f, in, b, 2) || b[0] != 255u || b[1] != 217u ||
        mp_at(f, in, 0) || mp_get(f, in, b, 131072u) ||
        mp_patch_xmp(b, 131072u, (unsigned)len, (unsigned)m, ts)) goto done;
    /* Last 1 KiB of the 128 KiB window was scratch; stream from 130048 onward. */
    if (mp_stopped(f)) { rc = -2; goto done; }
    if (mp_at(f, in, 130048u) || f->create_exclusive(f->opaque, dst, &out)) goto done;
    own = 1;
    if (mp_put(f, out, b, 130048u)) goto done;
    rc = mp_pump(f, in, out, b, cap, (size_t)(len - 130048u));
    if (rc) goto done;
    rc = mp_pump(f, video, out, b, cap, (size_t)m);
    if (rc) goto done;
    rc = -1;
    if (mp_finish(f, &in) || mp_finish(f, &out) || f->open_read(f->opaque, dst, &out)) goto done;
    /* Byte-by-byte readback verification: modified header + full JPEG body + MOV tail. */
    if (f->open_read(f->opaque, src, &in) || mp_at(f, in, 0) || mp_at(f, out, 0) ||
        mp_get(f, in, b, 131072u) || mp_patch_xmp(b, 131072u, (unsigned)len, (unsigned)m, ts) ||
        mp_get(f, out, b + 131072u, 130048u) || memcmp(b, b + 131072u, 130048u) ||
        mp_at(f, in, 130048u)) goto done;
    rc = mp_compare_data(f, out, in, len - 130048u, b, cap);
    if (rc) goto done;
    if (mp_finish(f, &in)) { rc = -1; goto done; }
    rc = mp_verify_tail(f, out, video, off, len, m, b, cap, id, ts);
    if (!rc && mp_stopped(f)) rc = -2;
done:
    if (mp_finish(f, &video)) rc = -1;
    if (mp_finish(f, &in)) rc = -1;
    if (mp_finish(f, &out)) rc = -1;
    if (rc && own && f->remove_owned(f->opaque, dst) && rm) *rm = 1u;
    return rc;
}

MP_PACK_A_SEC int mp_pack_keep_sources(const Ops *f, const char *jpg, U jpg_bytes,
                                     const char *mov, const char *new_jpg, const char uuid[36],
                                     B *io, size_t cap, unsigned *cleanup_failed) {
    return mp_pack_from_tail(f, jpg, jpg_bytes, mov, 0u, new_jpg, uuid, io, cap, cleanup_failed);
}
