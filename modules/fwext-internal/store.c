// SPDX-License-Identifier: GPL-3.0-only
/* Two hot banks hold the journal, settings, face data and file index.
 * Immutable models and LUTs use a shared pool. Never erase a live block.
 * An import or collection prepares the other bank and publishes its root
 * last. Cleaning the retired bank is independently resumable. */
#include "../c64-slots/src/slotcard.h"
#include "io.h"
#include "z8_features.h"
extern U ext_crc32_ieee(const B *, U);
#define GET(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define SET(x, n) __atomic_store_n(&(x), n, __ATOMIC_RELEASE)
#define MISS 0x80000010u
#define EOF_DIR 0x80000030u
#define FAIL 0x8000ff01u
#define VIRTUAL(fd) (((U)(fd) >> 24) == 0x69)
enum {
    LOG = 2 * BLOCK,
    BANK = 40 * BLOCK,
    POOL = 2 * BANK,
    DATA = PAGE - 12,
    MAX_FILES = 320,
    LIMIT = 545536,
    MAGIC = 0x32495846,
    TAG = 0x32475046
};
enum { PREFLIGHT, INSPECT, PREPARE, COPY_DATA, SWEEP };
typedef struct {
    char name[64];
    U page, size;
} File;
typedef struct {
    U magic, seq, end, index, count, body, generation, pending;
} Root;
typedef struct {
    U id, off, dir, writing, bad;
    File file;
} Handle;
typedef struct {
    U action, at, off, first, pass, cursor, phase, erase_ticket;
    Root next;
    U highest;
    char head_name[16];
    B sc_header[SC_HEADER];
    U original[MAX_FILES];
    B occupied[BLOCKS], clear_block[BLOCKS];
    I fd;
    U crc[MAX_FILES];
} Job;
static struct {
    U lock, request, status, maintenance, active, selected, online, serial, session, writer, readonly;
    Root root;
    File files[MAX_FILES], stage[MAX_FILES];
    U count;
    Handle handles[16];
    Job job;
    _Alignas(64) B page[PAGE], scratch[PAGE], entry[576], writebuf[LIMIT];
} s;
static void copy(void *dst, const void *src, U n) {
    B *d = dst;
    const B *p = src;
    while (n--)
        *d++ = *p++;
}
static void clear(void *v, U n) {
    B *p = v;
    while (n--)
        *p++ = 0;
}
static U len(const char *a) {
    U i = 0;
    while (a[i])
        i++;
    return i;
}
static char fold(char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int prefix(const char *a, const char *b) {
    while (*b)
        if (fold(*a++) != fold(*b++))
            return 0;
    return 1;
}
static int eq(const char *a, const char *b) { return prefix(a, b) && !a[len(b)]; }
static int ends(const char *a, const char *b) {
    U n = len(a), m = len(b);
    return n >= m && eq(a + n - m, b);
}
static int join(char *to, U cap, const char *a, const char *b) {
    U n = len(a), m = len(b);
    if (n + m >= cap)
        return 0;
    copy(to, a, n);
    copy(to + n, b, m + 1);
    return 1;
}
static int valid_name(const char *p) {
    U n = 0;
    for (; *p; p++) {
        if (*p == '\\') {
            if (!n || p[-1] == '.' || p[-1] == ' ')
                return 0;
            n = 0;
            continue;
        }
        if (*p < ' ' || *p > 126 || *p == ':' || *p == '/' || *p == '?' || *p == '*' ||
            (!n && *p == '.') || ++n > 31)
            return 0;
    }
    return n && p[-1] != '.' && p[-1] != ' ';
}
static int maintenance(U a) { return a >= FX_COLLECT && a <= FX_INSPECT; }
static int with_faces(U a) { return a == FX_IMPORT_FACES || a == FX_IMPORT_ALL; }
static int companion(const char *n) {
    return eq(n, "AIRDROP.BIN");
}
static U generation(const char *n) {
    if (!prefix(n, "SC") || len(n) != 14 || !eq(n + 10, ".REC"))
        return 0;
    U g = 0;
    for (U k = 2; k < 10; k++) {
        char c = fold(n[k]);
        if (c >= '0' && c <= '9')
            g = (g << 4) + (c - '0');
        else if (c >= 'A' && c <= 'F')
            g = (g << 4) + (c - 'A' + 10);
        else
            return 0;
    }
    return g <= SC_MAX_GEN ? g : 0;
}
static U word(const B *p) {
    U w;
    copy(&w, p, 4);
    return w;
}
static int referenced(const B *head, U gen) {
    if (gen == word(head + 16))
        return 1;
    for (U i = 0; i < SC_SLOTS; i++)
        if (word(head + 64 + 4 * i) == gen)
            return 1;
    return 0;
}
/* The head's table is the complete set of live Picture Control generations.
 * Reject broken dependencies before dropping superseded files. */
static int sc_valid_file(const B *data, U bytes, U gen, const B *head) {
    if (bytes < SC_HEADER + SC_FOOTER || bytes > SC_FILE_MAX)
        return 0;
    for (U k = 0; k < 8; k++)
        if (data[k] != "Z8SCARD1"[k] || data[24 + k] != head[24 + k])
            return 0;
    U count = word(data + 36);
    if (word(data + 8) != 1 || word(data + 12) != SC_HEADER || word(data + 16) != gen ||
        !(word(data + 24) | word(data + 28)) || count > SC_FILE_RECORDS ||
        bytes != SC_HEADER + count * SC_ENTRY + SC_FOOTER ||
        word(data + SC_HEADER - 4) != ext_crc32_ieee(data, SC_HEADER - 4))
        return 0;
    const B *tail = data + bytes - SC_FOOTER;
    if (word(tail) != 0x4b4f4353u || word(tail + 4) != bytes || word(tail + 8) != gen ||
        word(tail + 12) != word(data + 24) || word(tail + 16) != word(data + 28) ||
        word(tail + 20) != ext_crc32_ieee(data, bytes - 4))
        return 0;
    B found[SC_SLOTS];
    clear(found, sizeof found);
    for (U k = 0; k < count; k++) {
        const B *e = data + SC_HEADER + k * SC_ENTRY;
        if (*e >= SC_SLOTS || found[*e] || word(e + 4) != ext_crc32_ieee(e + 8, SC_RECORD))
            return 0;
        found[*e] = 1;
    }
    for (U i = 0; i < SC_SLOTS; i++)
        if (word(head + 64 + 4 * i) == gen && !found[i])
            return 0;
    return gen != word(head + 16) || word(head + SC_HEADER - 4) == word(data + SC_HEADER - 4);
}
static int sc_complete(const B *head, const File *files, U count) {
    U high = word(head + 16);
    for (U i = 0; i <= SC_SLOTS; i++) {
        U gen = i == SC_SLOTS ? high : word(head + 64 + 4 * i);
        if (!gen)
            continue;
        if (gen > high)
            return 0;
        U k = 0;
        while (k < count && generation(files[k].name) != gen)
            k++;
        if (k == count)
            return 0;
    }
    return 1;
}
static int face(const char *n) {
    return eq(n, "FACEGAL.BIN") || eq(n, "FACEGAL2.BIN") || eq(n, "FACEGAL2.BAK") ||
           eq(n, "FACETHM.BIN") || eq(n, "FACETHM.BAK");
}
static int settings(const char *n) {
    static const char *const fixed[] = {"FLMSIM",  "FXLUT", "FXPHOTO", "PORT",    "PORTRAIT", "SQ",
                                        "FACECFG", "AFOPT", "SCSEL",   "SLTCARD", "FLMREC",   "UISET", "IMGRID", "Z8SET"};
    if (eq(n, "LIVE-Z8.0") || eq(n, "LIVE-Z8.1") || eq(n, "SUBJPOL.CFG"))
        return 1;
    /* Only known settings files. Never take arbitrary .CFG (cloud keys etc.). */
    for (U i = 0; i < sizeof fixed / sizeof *fixed + z8_feature_count; i++) {
        const char *stem = i < sizeof fixed / sizeof *fixed
                               ? fixed[i]
                               : z8_features[i - sizeof fixed / sizeof *fixed].file;
        if (!*stem || !prefix(n, stem))
            continue;
        const char *tail = n + len(stem);
        if (eq(tail, "0.CFG") || eq(tail, "1.CFG"))
            return 1;
    }
    return 0;
}
static int writable(const char *n) {
    return generation(n) || settings(n) || face(n) || eq(n, "FACEPAIR.TXN") || eq(n, "FXPHOTO.TMP");
}
static int lut(const char *n) {
    if (!ends(n, ".CUBE"))
        return 0;
    U dirs = 0;
    for (const char *p = n; *p; p++)
        dirs += *p == '\\';
    return !dirs || (dirs == 2 && prefix(n, "LUTS\\"));
}
static int ui_pack(const char *n) {
    if (!prefix(n, "UI") || len(n) != 8 || !eq(n + 4, ".ZUI") || n[2] < '0' || n[2] > '3' || n[3] < '0' ||
        n[3] > '9')
        return 0;
    U id = (n[2] - '0') * 10 + (n[3] - '0');
    return id >= 1 && id <= 32;
}
static int allowed(const char *n) {
    static const char *const models[] = {
        "BIRDEXAM.BIN",    "BIRDFIND.BIN",  "BODYNP.BIN",    "BODYMDL.BIN",  "M1U384.BIN",
        "FACEMDL_A1A.BIN", "FACEA1A.BIN",   "FACENP.BIN",    "FACE_C2.BIN",  "LAND5MDL.BIN",
        "LAND5.BIN",       "M1U480.BIN",    "PCNNP700.BIN",  "PCNNP740.BIN", "PCNNP750.BIN",
        "PCNNP754.BIN",    "QDATA_ANI.BIN", "QDATA_VEH.BIN", "VOICE.BIN",    "ZF_GRAIN.BIN",
        "ANI_C2.BIN"};
    for (U i = 0; i < sizeof models / sizeof *models; i++)
        if (eq(n, models[i]))
            return 1;
    /* The face worker still probes these legacy inputs before loading
     * the paired settings and newer models. Keep them on the same source. */
    return eq(n, "FACEPRIO.CFG") || eq(n, "FACEMDL.BIN") ||
           ui_pack(n) || companion(n) || writable(n) || lut(n);
}
static int size_ok(const char *n, U size) {
    if (!size)
        return 0;
    if (generation(n))
        return size >= SC_HEADER + SC_FOOTER && size <= SC_FILE_MAX;
    if (eq(n, "FACEPRIO.CFG"))
        return size <= 255;
    if (eq(n, "FACEMDL.BIN"))
        return size == 39152;
    if (ui_pack(n))
        return size >= 80 && size <= 80 + 128 * 32;
    if (eq(n, "IMGRID0.CFG") || eq(n, "IMGRID1.CFG"))
        return size == 108;
    if (eq(n, "Z8SET0.CFG") || eq(n, "Z8SET1.CFG"))
        return size >= 16 && size <= 9232 && (size - 16) % 144 == 0;
    if (eq(n, "UISET0.CFG") || eq(n, "UISET1.CFG"))
        return size == 32;
    if (eq(n, "SCSEL0.CFG") || eq(n, "SCSEL1.CFG"))
        return size == 64;
    if (eq(n, "SLTCARD0.CFG") || eq(n, "SLTCARD1.CFG"))
        return size == 32;
    if (eq(n, "FLMREC0.CFG") || eq(n, "FLMREC1.CFG"))
        return size == 776;
    if (companion(n)) {
        return size >= 48 && size <= 16 * 1024 * 1024;
    }
    if (eq(n, "FACEPAIR.TXN"))
        return size == LIMIT;
    if (prefix(n, "FACETHM."))
        return size == 528448;
    if (prefix(n, "FACEGAL2."))
        return size == 17024;
    return size <= (writable(n) ? 65536u : lut(n) ? 2097152u : 8388608u);
}
static int find(const File *files, U count, const char *name) {
    for (U i = 0; i < count; i++)
        if (eq(files[i].name, name))
            return (int)i;
    return -1;
}
static int try_take(void) { return !__atomic_exchange_n(&s.lock, 1, __ATOMIC_ACQUIRE); }
static int take(void) {
    if (try_take())
        return 1;
#ifndef FWEXT_TEST
    for (U i = 0; i < 500; i++) {
        ROM(0x40187b00, void (*)(U))(2);
        if (try_take())
            return 1;
    }
#endif
    return 0;
}
static void drop(void) { SET(s.lock, 0); }
static int current(void) { return s.online && fx_epoch() == s.session && fx_permitted(); }
static U pages(U n) { return (n + DATA - 1) / DATA; }
static U base(U generation) { return ((generation - 1) & 1u) * BANK; }
static U limit(const Root *r) { return base(r->generation) + BANK; }
int fx_page_owned(U row, const B *p) {
    U tag, mark, crc;
    copy(&tag, p + DATA, 4);
    copy(&mark, p + DATA + 4, 4);
    copy(&crc, p + DATA + 8, 4);
    return row < PAGES && tag == TAG && mark == row && crc == ext_crc32_ieee(p, DATA + 8);
}
static int get(U row) {
    if (row >= PAGES)
        return ERROR;
    int rc = medium(row, s.page, 0);
    return rc ? rc : fx_page_owned(row, s.page) ? 0 : ERROR;
}
static int put(U row, const void *src, U size) {
    if (s.readonly || !current() || row >= PAGES || size > DATA)
        return 0;
    clear(s.page, DATA);
    copy(s.page, src, size);
    U tag = TAG;
    copy(s.page + DATA, &tag, 4);
    copy(s.page + DATA + 4, &row, 4);
    U crc = ext_crc32_ieee(s.page, DATA + 8);
    copy(s.page + DATA + 8, &crc, 4);
    if (medium(row, s.page, 1)) {
        s.readonly = 1;
        SET(s.status, FX_FAILED);
        return 0;
    }
    return 1;
}
static int log_root(const Root *src) {
    Root r;
    copy(&r, src, sizeof r);
    if (!r.generation || r.seq >= LOG || r.end > limit(&r)) {
        SET(s.status, FX_FULL);
        return 0;
    }
    U row = base(r.generation) + r.seq++;
    if (!put(row, &r, sizeof r))
        return 0;
    copy(&s.root, &r, sizeof r);
    SET(s.selected, r.body);
    return 1;
}
static int reserve(U total) {
    Root r;
    copy(&r, &s.root, sizeof r);
    if (r.seq + 2 >= LOG || r.end > limit(&r) || total > limit(&r) - r.end) {
        SET(s.status, FX_FULL);
        return 0;
    }
    r.end += total;
    return log_root(&r);
}
static int publish(const Root *src) {
    Root r;
    copy(&r, src, sizeof r);
    r.count = s.count;
    U bytes = r.count * sizeof(File);
    r.index = r.end - pages(bytes);
    for (U off = 0; off < bytes; off += DATA)
        if (!put(r.index + off / DATA, (B *)s.stage + off, bytes - off < DATA ? bytes - off : DATA))
            return 0;
    if (!log_root(&r))
        return 0;
    copy(s.files, s.stage, bytes);
    return 1;
}
static int valid_root(const Root *r, U start, U seq) {
    return r->magic == MAGIC && r->generation && base(r->generation) == start && r->seq == seq &&
           r->end >= start + LOG && r->end <= start + BANK && r->count <= MAX_FILES &&
           (!r->body || r->count) && r->body <= 1 &&
           (!r->pending || (!r->body && (r->pending == FX_PURGE || r->pending == FX_COLLECT))) &&
           r->index >= start + LOG && r->index <= r->end - pages(r->count * sizeof(File));
}
static int mount_index(void) {
    Root r;
    clear(&r, sizeof r);
    /* A malformed head cannot be ordered against its peer. Do not guess. */
    for (U start = 0; start < POOL; start += BANK) {
        int rc = get(start);
        if (rc == EMPTY)
            continue;
        if (rc)
            return 0;
        Root head;
        copy(&head, s.page, sizeof head);
        if (!valid_root(&head, start, 1))
            return 0;
        if (head.generation > r.generation)
            copy(&r, &head, sizeof r);
    }
    if (!r.generation) {
        copy(&s.root, &r, sizeof r);
        return 1;
    }
    U start = base(r.generation);
    for (U i = 1; i < LOG; i++) {
        int rc = get(start + i);
        if (rc == EMPTY)
            break;
        if (rc) {
            s.readonly = 1;
            break;
        }
        Root next;
        copy(&next, s.page, sizeof next);
        if (!valid_root(&next, start, i + 1) || next.generation != r.generation || next.end < r.end)
            return 0;
        copy(&r, &next, sizeof r);
    }
    U bytes = r.count * sizeof(File);
    for (U off = 0; off < bytes; off += DATA) {
        if (get(r.index + off / DATA))
            return 0;
        copy((B *)s.files + off, s.page, bytes - off < DATA ? bytes - off : DATA);
    }
    for (U i = 0; i < r.count; i++) {
        File *f = &s.files[i];
        if (f->name[63] || !valid_name(f->name) || !allowed(f->name) || !size_ok(f->name, f->size) ||
            find(s.files, i, f->name) >= 0)
            return 0;
        U lo = writable(f->name) ? start + LOG : POOL, hi = writable(f->name) ? r.index : PAGES;
        if (f->page < lo || f->page >= hi || pages(f->size) > hi - f->page)
            return 0;
        for (U k = 0; k < i; k++) {
            File *g = &s.files[k];
            if (f->page < g->page + pages(g->size) && g->page < f->page + pages(f->size))
                return 0;
        }
        if (r.pending == FX_PURGE && (face(f->name) || eq(f->name, "FACEPAIR.TXN")))
            return 0;
    }
    copy(&s.root, &r, sizeof r);
    return 1;
}
static void scrub(void) {
    volatile B *p = s.page;
    for (U k = 0; k < PAGE; k++)
        p[k] = 0;
    p = s.scratch;
    for (U k = 0; k < PAGE; k++)
        p[k] = 0;
}
static void cancel_job(void) {
    scrub();
    if (s.job.action && s.job.fd >= 0)
        card_close(s.job.fd);
    clear(&s.job, sizeof s.job);
    SET(s.request, 0);
}
void fx_detach(void) {
    SET(s.active, 0);
    if (!take())
        return;
    cancel_job();
    if (s.writer)
        clear(s.writebuf, sizeof s.writebuf);
    s.online = s.writer = 0;
    clear(s.handles, sizeof s.handles);
    drop();
}
int fx_mount(void) {
    if (!take())
        return -1;
    cancel_job();
    clear(s.handles, sizeof s.handles);
    if (s.writer)
        clear(s.writebuf, sizeof s.writebuf);
    s.writer = 0;
    s.session = fx_epoch();
    s.readonly = 0;
    s.online = mount_index() && s.session == fx_epoch();
    SET(s.maintenance, s.online && s.root.pending);
    SET(s.status, !s.online        ? FX_UNAVAILABLE
                  : s.readonly     ? FX_FAILED
                  : s.root.pending ? FX_PENDING
                                   : FX_IDLE);
#ifdef FWEXT_INSPECT_ONLY
    if (s.online)
        SET(s.status, FX_READ_ONLY);
    SET(s.active, 0);
#else
    SET(s.active, s.online && s.root.body);
#endif
    SET(s.selected, GET(s.active));
    drop();
    return GET(s.active);
}
int fx_internal(void) { return GET(s.active) != 0; }
/* The normal file API is closed until the boot probe has published ACTIVE.
 * This fixed-size preference is needed to choose the drive before that. */
int fx_boot_drive(U slot, void *buf) {
    if (!buf || slot > 1 || !take())
        return 0;
    int ok = 0;
    if (GET(s.active) && s.online && s.session == fx_epoch()) {
        int i = find(s.files, s.root.count, slot ? "SLTCARD1.CFG" : "SLTCARD0.CFG");
        if (i >= 0 && s.files[i].size == 32 && !get(s.files[i].page) && s.session == fx_epoch()) {
            copy(buf, s.page, 32);
            ok = 1;
        }
    }
    drop();
    return ok;
}
U fx_source(void) { return GET(s.selected); }
U fx_maintenance(void) { return GET(s.maintenance); }
U fx_status(void) { return GET(s.status); }
/* Import is deliberately physical. An absent file must never be supplied
 * by another card, a legacy directory, or an earlier internal snapshot. */
static int path(char out[80], const char *rel) {
    if (!join(out, 80, "A:\\FWEXT\\", rel))
        return 0;
    out[0] = fx_drive();
    if (!*rel)
        out[8] = 0;
    return 1;
}
static int decode(const B *entry, char name[32]) {
    U wide = entry[14] || entry[15];
    for (U i = 0; i < (wide ? 32 : 13); i++) {
        U c = wide ? entry[14 + 2 * i] + 256u * entry[15 + 2 * i] : entry[i];
        if (c > 126 || c == '\\')
            return 0;
        name[i] = (char)c;
        if (!c)
            return valid_name(name);
    }
    return 0;
}
static int scan(const char *dir, U depth, U action) {
    char full[80], leaf[32], rel[64], base[64];
    I fd = -1;
    if (!path(full, dir) || !join(base, 64, dir, depth ? "\\" : ""))
        return 0;
    if (raw_dir_open(full, &fd) || fd < 0) {
        if (fd >= 0)
            card_dir_close(fd);
        return 0;
    }
    int ok = 0;
    for (U k = 0; k < 4096 && current(); k++) {
        clear(s.entry, sizeof s.entry);
        U rc = card_dir_next(fd, s.entry);
        if (rc == EOF_DIR) {
            ok = 1;
            break;
        }
        if (rc)
            break;
        U attr = s.entry[0x20e];
        if ((attr & 8) || !decode(s.entry, leaf))
            continue;
        if (!join(rel, 64, base, leaf))
            break;
        /* Scan the root twice only when a C64 history exists. On the
         * second pass import just the head and the generations it names. */
        U gen = generation(rel);
        if (s.job.sc_header[0]) {
            if (!gen || (attr & 16) || !referenced(s.job.sc_header, gen))
                continue;
        } else if (gen && !(attr & 16)) {
            if (gen > s.job.highest) {
                s.job.highest = gen;
                copy(s.job.head_name, rel, 15);
            }
            continue;
        }
        if (attr & 16) {
            if (((!depth && eq(leaf, "LUTS")) || depth == 1) && !scan(rel, depth + 1, action))
                break;
            continue;
        }
        if (eq(rel, "FACEPAIR.TXN") && with_faces(action))
            break;
        if (!allowed(rel) || eq(rel, "FACEPAIR.TXN") || eq(rel, "FXPHOTO.TMP") ||
            (face(rel) && !with_faces(action)) ||
            (companion(rel) && action != FX_IMPORT_APPS && action != FX_IMPORT_ALL))
            continue;
        U size, hi;
        copy(&size, s.entry + 0x218, 4);
        copy(&hi, s.entry + 0x21c, 4);
        if (hi || !size_ok(rel, size) || s.count == MAX_FILES || find(s.stage, s.count, rel) >= 0)
            break;
        File *f = &s.stage[s.count++];
        clear(f, sizeof *f);
        copy(f->name, rel, len(rel) + 1);
        f->size = size;
        /* A possibly reusable immutable file is compared in full on pass one. */
        int old = find(s.files, s.root.count, rel);
        if (!writable(rel) && old >= 0 && s.files[old].size == size)
            f->page = s.files[old].page;
    }
    return card_dir_close(fd) == 0 && ok;
}
static int scan_slots(U action) {
    Job *j = &s.job;
    if (!j->highest)
        return 1;
    char full[80];
    if (!path(full, j->head_name))
        return 0;
    I fd = raw_open(full, 0, 0x20);
    if (fd < 0 || fd == 0x7fff0000)
        return 0;
    U got = 0;
    int ok = !card_read(fd, j->sc_header, SC_HEADER, &got) && got == SC_HEADER;
    return !card_close(fd) && ok && current() && j->sc_header[0] == 'Z' &&
           word(j->sc_header + 16) == j->highest &&
           word(j->sc_header + SC_HEADER - 4) == ext_crc32_ieee(j->sc_header, SC_HEADER - 4) &&
           scan("", 0, action) && sc_complete(j->sc_header, s.stage, s.count);
}
static int present(const char *name) { return find(s.stage, s.count, name) >= 0; }
static int complete(void) {
    int faceparts = present("FACENP.BIN") + (present("FACEA1A.BIN") || present("FACEMDL_A1A.BIN")) +
                    (present("LAND5.BIN") || present("LAND5MDL.BIN"));
    return s.count && (faceparts == 0 || faceparts == 3) &&
           present("BIRDEXAM.BIN") == present("BIRDFIND.BIN") &&
           present("FACEGAL2.BIN") == present("FACETHM.BIN") &&
           present("FACEGAL2.BAK") == present("FACETHM.BAK");
}
static void finish(U result) {
    cancel_job();
    SET(s.status, result);
}
void fx_request(U action) {
    if (action < FX_USE_CARD || action > FX_IMPORT_ALL || !try_take())
        return;
    if (!s.readonly && !s.job.action && !s.writer && !GET(s.request) && current()) {
        SET(s.maintenance, maintenance(action) || s.root.pending);
#ifdef FWEXT_INSPECT_ONLY
        if (action != FX_INSPECT) {
            SET(s.status, FX_READ_ONLY);
            drop();
            return;
        }
#endif
        SET(s.request, action);
        SET(s.status, FX_CHECK);
    } else if (!s.online || s.readonly)
        SET(s.status, s.online ? FX_FAILED : FX_UNAVAILABLE);
    drop();
}
/* Read twice. Changes, short files, stale media or failed readback abort
 * without publishing. Keep long transfers off the GUI and yield each batch. */
static int transfer(void) {
    Job *j = &s.job;
    File *f = &s.stage[j->at];
    if (j->fd < 0) {
        char full[80];
        if (!path(full, f->name))
            return 0;
        I fd = raw_open(full, 0, 0x20);
        if (fd < 0 || fd == 0x7fff0000)
            return 0;
        j->fd = fd;
    }
    U want = f->size - j->off, got = 0;
    if (want > DATA)
        want = DATA;
    if (card_read(j->fd, s.scratch, want, &got) || got != want || !current())
        return 0;
    U gen = generation(f->name);
    if (gen && !j->pass)
        copy(s.writebuf + j->off, s.scratch, want);
    U crc = ext_crc32_ieee(s.scratch, want);
    j->first = ((j->first << 7) | (j->first >> 25)) ^ crc;
    if (!j->pass && f->page) {
        if (get(f->page + j->off / DATA))
            return 0;
        for (U i = 0; i < want; i++)
            if (s.scratch[i] != s.page[i]) {
                f->page = 0;
                break;
            }
    }
    if (j->pass && !j->original[j->at] && !put(f->page + j->off / DATA, s.scratch, want))
        return 0;
    j->off += want;
    if (j->off == f->size) {
        if (card_read(j->fd, s.scratch, 1, &got) || got)
            return 0;
        I fd = j->fd;
        j->fd = -1;
        if (card_close(fd))
            return 0;
        if (!j->pass && gen && !sc_valid_file(s.writebuf, f->size, gen, j->sc_header))
            return 0;
        if (j->pass && j->crc[j->at] != j->first)
            return 0;
        j->crc[j->at++] = j->first;
        j->first = j->off = 0;
    }
    return 1;
}
/* Independent guard at the erase boundary. The store mutex is held for
 * the whole operation. Never accept an index from a file or menu command. */
int fx_erase_allowed(U b) {
    Job *j = &s.job;
    if (j->action == FX_INSPECT || b >= BLOCKS || j->erase_ticket != b + 1 || !GET(s.request) ||
        !j->action || GET(s.active) || s.root.body || !current() || s.readonly ||
        (j->phase != PREPARE && j->phase != SWEEP))
        return 0;
    if (b < POOL / BLOCK)
        return !s.root.generation || b * BLOCK / BANK != base(s.root.generation) / BANK;
    for (U k = 0; k < s.root.count; k++) {
        File *f = &s.files[k];
        if (f->page < (b + 1) * BLOCK && f->page + pages(f->size) > b * BLOCK)
            return 0;
    }
    return 1;
}
static int clean(U b) {
    s.job.erase_ticket = b + 1;
    int ok = fx_erase_allowed(b) && !recycle_block(b);
    s.job.erase_ticket = 0;
    return ok;
}
static void mark_files(B *used) {
    for (U k = 0; k < s.root.count; k++) {
        File *f = &s.files[k];
        for (U b = f->page / BLOCK; b <= (f->page + pages(f->size) - 1) / BLOCK; b++)
            used[b] = 1;
    }
}
/* Reserve whole free pool blocks, packing adjacent new files together.
 * Files still referenced by the current generation remain untouched even
 * if the new card no longer contains them. */
static int layout(Job *j) {
    if (s.root.generation == UINT32_MAX)
        return 0;
    Root *r = &j->next;
    r->magic = MAGIC;
    r->generation = s.root.generation + 1;
    r->end = base(r->generation) + LOG;
    r->pending = maintenance(j->action) ? j->action : 0;
    U cold = POOL;
    mark_files(j->occupied);
    for (U i = 0; i < s.count; i++) {
        File *f = &s.stage[i];
        U n = pages(f->size);
        if (writable(f->name)) {
            f->page = r->end;
            r->end += n;
        } else if (!f->page) {
            for (U b = cold / BLOCK; b < BLOCKS && b * BLOCK < cold + n; b++)
                if (j->occupied[b])
                    cold = (b + 1) * BLOCK;
            if (cold > PAGES || n > PAGES - cold)
                return 0;
            f->page = cold;
            cold += n;
            for (U b = f->page / BLOCK; b <= (cold - 1) / BLOCK; b++)
                j->clear_block[b] = 1;
        } else
            j->original[i] = f->page;
    }
    r->end += pages(s.count * sizeof(File));
    if (r->end > limit(r))
        return 0;
    j->at = 0;
    j->cursor = 0;
    j->phase = s.root.generation ? PREPARE : INSPECT;
    SET(s.status, maintenance(j->action) ? FX_MAINTAINING : FX_CHECK);
    return 1;
}
static void sweep(Job *j) {
    clear(j->occupied, sizeof j->occupied);
    mark_files(j->occupied);
    j->cursor = 0;
    j->phase = SWEEP;
    SET(s.status, FX_MAINTAINING);
}
/* Erase the unused journal head last. A reset before publication leaves the
 * old root live. After publication a pending record blocks internal boot
 * and further imports until cleanup has been verified. */
static void advance_clean(Job *j) {
    U old = j->phase == PREPARE ? base(j->next.generation) : base(s.root.generation + 1);
    if (j->cursor < BANK / BLOCK) {
        U b = old / BLOCK + BANK / BLOCK - 1 - j->cursor++;
        if (!clean(b))
            finish(FX_FAILED);
        return;
    }
    if (j->cursor < POOL / BLOCK)
        j->cursor = POOL / BLOCK;
    while (j->cursor < BLOCKS) {
        U b = j->cursor++;
        if (j->phase == PREPARE ? !j->clear_block[b] : j->occupied[b])
            continue;
        if (!clean(b))
            finish(FX_FAILED);
        return;
    }
    if (j->phase == PREPARE) {
        j->phase = COPY_DATA;
        j->pass = 1;
        SET(s.status, FX_COPY);
    } else {
        Root r;
        copy(&r, &s.root, sizeof r);
        U result = r.pending == FX_PURGE ? FX_PURGED : FX_RECOVERED;
        r.pending = 0;
        finish(log_root(&r) ? result : FX_FAILED);
    }
}
static int relocate(Job *j) {
    File *f = &s.stage[j->at];
    U n = f->size - j->off;
    if (n > DATA)
        n = DATA;
    U off = j->off / DATA;
    if (get(j->original[j->at] + off))
        return 0;
    if (writable(f->name)) {
        copy(s.scratch, s.page, n);
        if (!put(f->page + off, s.scratch, n))
            return 0;
    }
    j->off += n;
    if (j->off == f->size) {
        j->at++;
        j->off = 0;
    }
    return 1;
}
static void step(void) {
    Job *j = &s.job;
    U action = GET(s.request);
    if (!action)
        return;
    if (!current()) {
        finish(FX_FAILED);
        return;
    }
    if (!j->action && action == FX_INSPECT) {
        j->fd = -1;
        j->action = action;
        j->phase = INSPECT;
    }
    if (j->phase == INSPECT) {
        /* Inspect the entire allocation before the first mutation. Reads
         * include all accessible spare bytes, even for an erased page. */
        for (U i = 0; i < BLOCK; i++) {
            if (!current()) {
                finish(FX_FAILED);
                return;
            }
            int rc = get(j->cursor++);
            if (rc == EMPTY)
                continue;
            if (rc) {
                finish(FX_FAILED);
                return;
            }
            if (action == FX_INSPECT)
                j->first = 1;
        }
        if (j->cursor == PAGES) {
            if (action == FX_INSPECT) {
                finish(j->first ? FX_PRESENT : FX_BLANK);
                return;
            }
            j->cursor = 0;
            j->phase = PREPARE;
        }
        return;
    }
    if (!j->action && s.root.pending) {
        if (action != FX_RESUME) {
            finish(FX_PENDING);
            return;
        }
        j->action = action;
        j->fd = -1;
        sweep(j);
        return;
    }
    if (action <= FX_USE_BODY) {
        Root r;
        copy(&r, &s.root, sizeof r);
        if (action == FX_USE_BODY && !r.count) {
            finish(FX_NEED_IMPORT);
            return;
        }
        r.body = action == FX_USE_BODY;
        if (r.body && s.root.seq + 1 >= LOG) {
            finish(FX_FULL);
            return;
        }
        if (r.body != s.root.body && !log_root(&r)) {
            finish(FX_FAILED);
            return;
        }
        finish(r.body == GET(s.active) ? FX_IDLE : FX_RESTART);
        return;
    }
    if (!j->action) {
        if (GET(s.active) || s.root.body) {
            finish(FX_NEED_CARD);
            return;
        }
        if (action == FX_RESUME) {
            finish(FX_IDLE);
            return;
        }
        j->action = action;
        j->fd = -1;
        s.count = 0;
        if (maintenance(action)) {
            for (U k = 0; k < s.root.count; k++) {
                File *f = &s.files[k];
                if (action == FX_PURGE && (face(f->name) || eq(f->name, "FACEPAIR.TXN")))
                    continue;
                j->original[s.count] = f->page;
                copy(&s.stage[s.count++], f, sizeof *f);
            }
            if (!layout(j))
                finish(FX_FULL);
            return;
        }
        if (!scan("", 0, action) || !scan_slots(action) || !complete()) {
            finish(FX_FAILED);
            return;
        }
    }
    if (j->phase == PREPARE || j->phase == SWEEP) {
        advance_clean(j);
        return;
    }
    for (U k = 0; k < 16 && j->at < s.count; k++) {
        if (!(maintenance(action) ? relocate(j) : transfer())) {
            finish(FX_FAILED);
            return;
        }
    }
    if (j->at != s.count)
        return;
    if (!j->pass) {
        if (!layout(j))
            finish(FX_FULL);
    } else if (!publish(&j->next))
        finish(FX_FAILED);
    else if (s.root.pending)
        sweep(j);
    else
        finish(FX_DONE);
}
void fx_step(void) {
    if (GET(s.request) && take()) {
        step();
        drop();
    }
}

/* Only calls from the extension use this interface. Files outside the
 * allowlist, including SAFE.FLAG, are always physical. */
static const char *relative(const char *p) {
    if (!p || (fold(*p) != 'A' && fold(*p) != 'B') || !prefix(p + 1, ":\\FWEXT"))
        return NULL;
    return !p[8] ? p + 8 : p[8] == '\\' ? p + 9 : NULL;
}
static Handle *handle(I id) {
    Handle *h = &s.handles[(U)id & 15];
    return h->id == (U)id ? h : NULL;
}
static Handle *allocate(void) {
    for (U i = 0; i < 16; i++)
        if (!s.handles[i].id) {
            Handle *h = &s.handles[i];
            clear(h, sizeof *h);
            h->id = 0x69000000 | ((++s.serial & 0xfffff) << 4) | i;
            return h;
        }
    return NULL;
}
I fx_open(const char *p, U flags, U attr) {
    const char *name = relative(p);
    if (GET(s.active) && name && prefix(name, "SC") && ends(name, ".REC") && !generation(name))
        return (I)FAIL;
    if (!GET(s.active) || !name || !allowed(name))
        return card_open(p, flags, attr);
    if (!take())
        return (I)FAIL;
    I result = (I)FAIL;
    if (!current() || !GET(s.active))
        goto out;
    int i = find(s.files, s.root.count, name);
    if (i < 0 && eq(name, "LAND5MDL.BIN"))
        i = find(s.files, s.root.count, "LAND5.BIN");
    if (!flags && i < 0) {
        result = (I)MISS;
        goto out;
    }
    if (flags && generation(name) && flags != 0x101)
        goto out;
    if (flags && (s.readonly || !writable(name) || s.writer || GET(s.request) ||
                  (flags != 0x301 && (flags != 0x101 || i >= 0))))
        goto out;
    Handle *h = allocate();
    if (!h)
        goto out;
    if (!flags)
        copy(&h->file, &s.files[i], sizeof(File));
    else {
        h->writing = 1;
        s.writer = h->id;
        copy(h->file.name, name, len(name) + 1);
    }
    result = (I)h->id;
out:
    drop();
    return result;
}
U fx_read(I id, void *dst, U n, U *got) {
    if (!VIRTUAL(id))
        return card_read(id, dst, n, got);
    if (got)
        *got = 0;
    if (!take())
        return FAIL;
    Handle *h = handle(id);
    U rc = FAIL;
    if (!current() || !GET(s.active) || !h || h->dir || h->writing || (!dst && n))
        goto out;
    if (n > h->file.size - h->off)
        n = h->file.size - h->off;
    for (U done = 0; done < n;) {
        U pos = h->off + done, off = pos % DATA, k = DATA - off;
        if (k > n - done)
            k = n - done;
        if (!current() || get(h->file.page + pos / DATA)) {
            SET(s.status, FX_FAILED);
            goto out;
        }
        copy((B *)dst + done, s.page + off, k);
        done += k;
    }
    h->off += n;
    if (got)
        *got = n;
    rc = 0;
out:
    drop();
    return rc;
}
/* AirDrop uses offset reads for its companion. Do not expose a generic
 * physical read primitive or let a media change fall through to a card. */
int fx_airdrop_read(uint64_t offset, void *buf, U n, U *got) {
    if (!got)
        return -1;
    *got = 0;
    if (!buf || !take())
        return -1;
    int rc = -1;
    if (GET(s.active) && current()) {
        int i = find(s.files, s.root.count, "AIRDROP.BIN");
        if (i >= 0) {
            File *f = &s.files[i];
            if (offset <= f->size && n <= f->size - offset) {
                U done = 0;
                while (done < n) {
                    U pos = (U)offset + done, off = pos % DATA, k = DATA - off;
                    if (!current() || !GET(s.active) || get(f->page + pos / DATA))
                        goto out;
                    if (k > n - done)
                        k = n - done;
                    copy((B *)buf + done, s.page + off, k);
                    done += k;
                }
                if (!offset && n == 48 && (uint64_t)word((B *)buf + 32) + word((B *)buf + 36) != f->size)
                    goto out;
                *got = n;
                rc = 0;
            }
        }
    }
out:
    drop();
    return rc;
}
U fx_write(I id, const void *src, U n, U *done, void *extra) {
    if (!VIRTUAL(id))
        return card_write(id, src, n, done, extra);
    if (done)
        *done = 0;
    if (!take())
        return FAIL;
    Handle *h = handle(id);
    U rc = FAIL;
    if (h && h->writing) {
        if (!GET(s.active) || !current() || !src || n > LIMIT - h->off)
            h->bad = 1;
        else if (!h->bad) {
            copy(s.writebuf + h->off, src, n);
            h->off += n;
            if (done)
                *done = n;
            rc = 0;
        }
    }
    drop();
    return rc;
}
static void stage(void) {
    s.count = s.root.count;
    copy(s.stage, s.files, s.count * sizeof(File));
}
static int save(Handle *h) {
    if (!current() || !GET(s.active) || h->bad || !size_ok(h->file.name, h->off))
        return 0;
    stage();
    U gen = generation(h->file.name);
    if (gen) {
        if (!sc_valid_file(s.writebuf, h->off, gen, s.writebuf))
            return 0;
        /* Prune in the same index commit. Until publish, the previous head
         * and all its slot dependencies remain recoverable. */
        U keep = 0;
        for (U k = 0; k < s.count; k++) {
            U old = generation(s.stage[k].name);
            if (old >= gen)
                return 0;
            if (!old || referenced(s.writebuf, old)) {
                if (keep != k)
                    copy(&s.stage[keep], &s.stage[k], sizeof(File));
                keep++;
            }
        }
        s.count = keep;
    }
    int i = find(s.stage, s.count, h->file.name);
    if (i < 0) {
        if (s.count == MAX_FILES)
            return 0;
        i = (int)s.count++;
    }
    h->file.page = s.root.end;
    h->file.size = h->off;
    copy(&s.stage[i], &h->file, sizeof(File));
    if (gen && !sc_complete(s.writebuf, s.stage, s.count))
        return 0;
    if (!reserve(pages(h->off) + pages(s.count * sizeof(File))))
        return 0;
    for (U off = 0; off < h->off; off += DATA)
        if (!put(h->file.page + off / DATA, s.writebuf + off, h->off - off < DATA ? h->off - off : DATA))
            return 0;
    return publish(&s.root);
}
U fx_close(I id) {
    if (!VIRTUAL(id))
        return card_close(id);
    if (!take())
        return FAIL;
    Handle *h = handle(id);
    U rc = FAIL;
    if (h) {
        rc = 0;
        if (h->writing) {
            if (!save(h))
                rc = FAIL;
            s.writer = 0;
            clear(s.writebuf, h->off);
        }
        h->id = 0;
    }
    drop();
    return rc;
}
static U change(const char *name, const char *dest) {
    if (!take())
        return FAIL;
    U rc = FAIL;
    if (!current() || !GET(s.active) || s.readonly || s.writer || GET(s.request))
        goto out;
    stage();
    int i = find(s.stage, s.count, name);
    if (i < 0) {
        rc = MISS;
        goto out;
    }
    if (dest) {
        if (!eq(name, "FXPHOTO.TMP") || (!eq(dest, "FXPHOTO0.CFG") && !eq(dest, "FXPHOTO1.CFG")) ||
            find(s.stage, s.count, dest) >= 0)
            goto out;
        copy(s.stage[i].name, dest, len(dest) + 1);
    } else
        copy(&s.stage[i], &s.stage[--s.count], sizeof(File));
    if (s.count && reserve(pages(s.count * sizeof(File))) && publish(&s.root))
        rc = 0;
out:
    drop();
    return rc;
}
U fx_remove(const char *p) {
    const char *n = relative(p);
    if (!GET(s.active) || !n || !allowed(n))
        return card_remove(p);
    return writable(n) && !generation(n) ? change(n, NULL) : FAIL;
}
U fx_rename(const char *p, const char *q) {
    const char *n = relative(p), *m = relative(q);
    if (!GET(s.active) || (!(n && allowed(n)) && !(m && allowed(m))))
        return card_rename(p, q);
    return n && m ? change(n, m) : FAIL;
}
/* Synthesize the C3.11 directory records consumed by photo_catalog.c. */
U fx_dir_open(const char *p, I *fd) {
    const char *n = relative(p);
    if (!GET(s.active) || !n || (*n && !eq(n, "LUTS") && !prefix(n, "LUTS\\")))
        return card_dir_open(p, fd);
    if (!fd)
        return FAIL;
    *fd = -1;
    if (len(n) > 62 || !take())
        return FAIL;
    Handle *h = current() && GET(s.active) ? allocate() : NULL;
    if (h) {
        h->dir = 1;
        join(h->file.name, 64, n, *n ? "\\" : "");
        *fd = (I)h->id;
    }
    drop();
    return h ? 0 : FAIL;
}
U fx_dir_next(I fd, void *buf) {
    if (!VIRTUAL(fd))
        return card_dir_next(fd, buf);
    if (!take())
        return FAIL;
    Handle *h = handle(fd);
    U rc = FAIL;
    if (!h || !h->dir || !current() || !GET(s.active) || !buf)
        goto out;
    rc = EOF_DIR;
    while (h->off < s.root.count) {
        File *f = &s.files[h->off++];
        if (!prefix(f->name, h->file.name))
            continue;
        const char *name = f->name + len(h->file.name);
        U k = 0;
        while (name[k] && name[k] != '\\')
            k++;
        if (!k || k > 31)
            continue;
        if (name[k]) {
            char prefix_name[64];
            U used = len(h->file.name) + k + 1;
            copy(prefix_name, f->name, used);
            prefix_name[used] = 0;
            int seen = 0;
            for (U i = 0; i + 1 < h->off; i++)
                if (prefix(s.files[i].name, prefix_name))
                    seen = 1;
            if (seen)
                continue;
        }
        B *d = buf;
        clear(d, 0x220);
        d[0x20e] = name[k] ? 16 : 0;
        if (!name[k])
            copy(d + 0x218, &f->size, 4);
        for (U i = 0; i < k; i++)
            d[14 + 2 * i] = (B)name[i];
        rc = 0;
        break;
    }
out:
    drop();
    return rc;
}
U fx_dir_close(I fd) { return VIRTUAL(fd) ? fx_close(fd) : card_dir_close(fd); }
