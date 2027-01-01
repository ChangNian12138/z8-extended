// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#define FWEXT_TEST
#include "../modules/fwext-internal/store.c"
const U z8_feature_count = 1;
const Z8Feature z8_features[] = {{.file = "GYROFLO"}};
static B flash[PAGES][PAGE], written[PAGES], buf[8500000];
static U programs, fault, safe, media, card, mutate, erases, fail_erase;
#include "fwext_controller.h"
U ext_crc32_ieee(const B *p, U n) { return crc32(0, p, n); }
int fx_permitted(void) { return !safe; }
U fx_epoch(void) { return media; }
char fx_drive(void) { return 'B'; }
typedef struct {
    char name[80];
    U size;
    B *data;
} Item;
static Item items[64];
static U count, offset, cursor[3];
static void add(const char *n, U size) {
    Item *f = items + count++;
    assert(strlen(n) < 64);
    strcpy(f->name, n);
    f->size = size;
    f->data = malloc(size);
    for (U j = 0; j < size; j++)
        f->data[j] = (B)(j + count);
}
I card_open(const char *p, U mode, U attr) {
    (void)attr;
    assert(!mode);
    if (!card)
        return (I)MISS;
    assert(!strncmp(p, "B:\\FWEXT\\", 9));
    for (U i = 0; i < count; i++)
        if (eq(p + 9, items[i].name)) {
            offset = 0;
            return i + 3;
        }
    return (I)MISS;
}
U card_read(I id, void *to, U n, U *got) {
    Item *f = items + id - 3;
    assert(offset <= f->size);
    if (n > f->size - offset)
        n = f->size - offset;
    memcpy(to, f->data + offset, n);
    offset += n;
    *got = n;
    if (n && mutate && s.job.pass)
        ((B *)to)[0] ^= 1;
    return 0;
}
U card_close(I id) {
    assert(id >= 3);
    return 0;
}
U card_write(I id, const void *p, U n, U *done, void *x) { abort(); }
U card_rename(const char *a, const char *b) { abort(); }
U card_remove(const char *p) { abort(); }
U card_dir_open(const char *p, I *id) {
    if (!card)
        return MISS;
    *id = eq(p, "B:\\FWEXT") ? 0 : eq(p, "B:\\FWEXT\\LUTS") ? 1 : 2;
    cursor[*id] = 0;
    return 0;
}
U card_dir_next(I id, void *dest) {
    U i = cursor[id]++;
    B *p = dest;
    if ((id && i) || (!id && i >= count))
        return EOF_DIR;
    const char *n;
    if (!id && i < count - 1) {
        n = items[i].name;
        memcpy(p + 0x218, &items[i].size, 4);
    } else if (id == 2) {
        n = "soft.cube";
        memcpy(p + 0x218, &items[count - 1].size, 4);
    } else {
        p[0x20e] = 16;
        n = id ? "Warm" : "LUTS";
    }
    for (U k = 0; n[k]; k++)
        p[14 + 2 * k] = n[k];
    return 0;
}
U card_dir_close(I fd) { return 0; }
static void run(U action, U status) {
    fx_request(action);
    for (U t = 0; t < 5000 && s.request; t++)
        fx_step();
    assert(!s.request && fx_status() == status);
}
static void restart_store(int body) {
    memset(&s, 0, sizeof s);
    assert(fx_mount() == body);
}
static void check(const char *name, const B *data, U size) {
    char p[80];
    assert(path(p, name));
    I fd = fx_open(p, 0, 32);
    assert(VIRTUAL(fd));
    U got = 0;
    assert(!fx_read(fd, buf, size + 1, &got) && got == size && !memcmp(data, buf, got));
    assert(!fx_close(fd) && fx_read(fd, buf, 1, &got));
}
static void save_file(const char *name, U size) {
    char p[80];
    assert(path(p, name));
    I fd = fx_open(p, 0x301, 32);
    assert(VIRTUAL(fd));
    U got;
    for (U j = 0; j < size; j += 4096) {
        U want = size - j > 4096 ? 4096 : size - j;
        assert(!fx_write(fd, buf + j, want, &got, NULL) && got == want);
    }
    assert(!fx_close(fd));
}
int main(int argc, char **argv) {
    init_controller();
    card = 1;
#ifdef FWEXT_INSPECT_ONLY
    restart_store(0);
    assert(fx_status() == FX_READ_ONLY);
    for (U a = FX_USE_CARD; a <= FX_IMPORT_ALL; a++)
        if (a != FX_INSPECT) run(a, FX_READ_ONLY);
    run(FX_INSPECT, FX_BLANK);
    written[PAGES - 1] = 1;
    run(FX_INSPECT, FX_FAILED);
    assert(medium(0, buf, 1) == ERROR && recycle_block(0) == ERROR);
    assert(!programs && !erases && !fx_source());
    puts("Inspection only: all mutations blocked, last-page conflict detected");
    return 0;
#endif
    add("AFOPT0.CFG", 64);
    add("GYROFLO0.CFG", 64);
    add("FACEGAL2.BIN", 17024);
    add("FACETHM.BIN", 528448);
    add("PRIVATE.CFG", 64);
    add("AIRDROP.BIN", 24);
    add("flat.cube", argc == 1 ? 40000 : 9000);
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        assert(f);
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        rewind(f);
        const char *leaf = strrchr(argv[i], '/');
        add(leaf ? leaf + 1 : argv[i], (U)n);
        assert(fread(items[count - 1].data, 1, n, f) == (U)n);
        fclose(f);
    }
    add("LUTS\\Warm\\soft.cube", 12345);
    /* A nonblank, unrecognized first page must not be reclaimed. */
    written[0] = 1;
    restart_store(0);
    assert(fx_status() == FX_UNAVAILABLE);
    run(FX_IMPORT, FX_UNAVAILABLE);
    assert(!programs);
    written[0] = 0;
    restart_store(0);
    run(FX_INSPECT, FX_BLANK);
    written[PAGES - 1] = 1;
    run(FX_INSPECT, FX_FAILED);
    run(FX_IMPORT, FX_FAILED);
    assert(!programs && !erases);
    written[PAGES - 1] = 0;
    run(FX_USE_BODY, FX_NEED_IMPORT);
    assert(!programs);
    safe = 1;
    fx_request(FX_IMPORT);
    fx_step();
    assert(!programs);
    safe = 0;
    fx_request(FX_IMPORT);
    fx_step();
    media++;
    fx_step();
    assert(!programs);
    restart_store(0);
    /* Reject an incomplete gallery or pending transaction before reserving space. */
    strcpy(items[3].name, "OTHER.BIN");
    run(FX_IMPORT_FACES, FX_FAILED);
    strcpy(items[3].name, "FACETHM.BIN");
    strcpy(items[4].name, "FACEPAIR.TXN");
    run(FX_IMPORT_FACES, FX_FAILED);
    strcpy(items[4].name, "PRIVATE.CFG");
    assert(!programs);
    mutate = 1;
    run(FX_IMPORT, FX_FAILED);
    mutate = 0;
    restart_store(0);
    assert(!s.root.count);
    memset(written, 0, sizeof written);
    restart_store(0);
    run(FX_IMPORT, FX_DONE);
    assert(s.root.count == count - 4);
    assert(find(s.files, s.root.count, "FACETHM.BIN") == -1);
    run(FX_USE_BODY, FX_RESTART);
    assert(!s.active);
    card = 0;
    restart_store(1);
    assert((U)fx_open("B:\\FWEXT\\FACEGAL2.BIN", 0, 32) == MISS);
    /* Neither insertion nor a file missing from NAND may mix the two sources. */
    card = 1;
    assert((U)fx_open("B:\\FWEXT\\FACEGAL2.BIN", 0, 32) == MISS);
    run(FX_IMPORT_FACES, FX_NEED_CARD);
    run(FX_USE_CARD, FX_RESTART);
    assert(s.active);
    restart_store(0);
    fault = programs + 3;
    run(FX_IMPORT_FACES, FX_FAILED);
    fault = 0;
    restart_store(0);
    assert(s.root.count == count - 4);
    /* Purge after an interrupted import. Leave a valid face page in the
     * unpublished bank, then verify that both banks lose their old contents. */
    fault = programs + 6;
    run(FX_IMPORT_FACES, FX_FAILED);
    fault = 0;
    restart_store(0);
    U orphan = BANK + LOG + 2;
    assert(written[orphan] && !memcmp(flash[orphan], items[2].data, DATA));
    run(FX_PURGE, FX_PURGED);
    assert(!written[orphan] || memcmp(flash[orphan], items[2].data, DATA));
    assert(!written[0] && s.root.count == count - 4);
    run(FX_IMPORT_FACES, FX_DONE);
    int thumb = find(s.files, s.root.count, "FACETHM.BIN");
    assert(thumb >= 0);
    U prior = s.files[thumb].page + 10;
    run(FX_IMPORT, FX_DONE);
    assert(written[prior]); /* Replacement alone makes no erasure promise. */
    run(FX_PURGE, FX_PURGED);
    assert(!written[prior]);
    for (U row = 0; row < POOL; row++) {
        if (!written[row])
            continue;
        assert(memcmp(flash[row], items[2].data, 64) && memcmp(flash[row], items[3].data, 64));
    }
    /* A new blank fixture for the release-size import. */
    memset(written, 0, sizeof written);
    restart_store(0);
    run(FX_IMPORT_FACES, FX_DONE);
    assert(s.root.count == count - 2);
    run(FX_USE_BODY, FX_RESTART);
    card = 0;
    restart_store(1);
    correction = 1;
    assert(get(s.files[0].page) == 0);
    correction = 2;
    assert(get(s.files[0].page) == ERROR);
    correction = 0;
    U total = 0;
    for (U i = 0; i < count; i++)
        if (i != 4 && i != 5) {
            check(items[i].name, items[i].data, items[i].size);
            total += items[i].size;
        }
    printf("Offline import, no card: %u files, %u bytes identical\n", s.root.count, total);
    I fd;
    B entry[544];
    assert(!fx_dir_open("A:\\FWEXT\\LUTS", &fd) && !fx_dir_next(fd, entry) && entry[14] == 'W' &&
           entry[0x20e] == 16);
    assert(fx_dir_next(fd, entry) == EOF_DIR && !fx_dir_close(fd));
    assert(!fx_dir_open("B:\\FWEXT\\LUTS\\Warm", &fd) && !fx_dir_next(fd, entry) && entry[14] == 's' &&
           !entry[0x20e]);
    assert(!fx_dir_close(fd));
    memset(buf, 55, LIMIT);
    save_file("FACEPAIR.TXN", LIMIT);
    restart_store(1);
    static B txn[LIMIT];
    memset(txn, 55, sizeof txn);
    check("FACEPAIR.TXN", txn, LIMIT);
    assert(!fx_remove("A:\\FWEXT\\FACEPAIR.TXN"));
    save_file("FXPHOTO.TMP", 128);
    assert(!fx_rename("A:\\FWEXT\\FXPHOTO.TMP", "A:\\FWEXT\\FXPHOTO1.CFG"));
    save_file("AFOPT1.CFG", 64);
    restart_store(1);
    B expected[128];
    memset(expected, 55, sizeof expected);
    check("AFOPT1.CFG", expected, 64);
    check("FXPHOTO1.CFG", expected, 128);
    U old = s.root.seq;
    for (U k = 1; k <= 4; k++) {
        fd = fx_open("A:\\FWEXT\\AFOPT1.CFG", 0x301, 32);
        assert(VIRTUAL(fd));
        U got;
        memset(buf, 22, 64);
        assert(!fx_write(fd, buf, 64, &got, NULL));
        fault = programs + k;
        assert(fx_close(fd));
        fault = 0;
        restart_store(1);
        check("AFOPT1.CFG", expected, 64);
    }
    assert(s.root.seq == old + 3);
    U torn = s.root.seq;
    written[torn] = 1;
    memset(flash[torn], 0xaa, PAGE);
    restart_store(1);
    assert(s.readonly && fx_status() == FX_FAILED);
    check("AFOPT1.CFG", expected, 64);
    assert(fx_open("A:\\FWEXT\\AFOPT1.CFG", 0x301, 32) < 0);
    written[torn] = 0;
    restart_store(1);
    U page = s.files[0].page;
    flash[page][1] ^= 1;
    fd = fx_open("A:\\FWEXT\\AFOPT0.CFG", 0, 32);
    U got;
    assert(fx_read(fd, buf, 1, &got) && !got);
    fx_close(fd);
    flash[page][1] ^= 1;
    U before = programs;
    s.root.end = PAGES;
    fd = fx_open("A:\\FWEXT\\AFOPT1.CFG", 0x301, 32);
    assert(!fx_write(fd, buf, 64, &got, NULL));
    assert(fx_close(fd) && fx_status() == FX_FULL && programs == before);
    restart_store(1);
    /* Simulate a complete gallery update plus an unfinished pair transaction. */
    memset(buf, 0xa7, LIMIT);
    save_file("FACEGAL2.BAK", 17024);
    save_file("FACETHM.BAK", 528448);
    save_file("FACEPAIR.TXN", LIMIT);
    save_file("FACEGAL.BIN", 8192);
    run(FX_PURGE, FX_NEED_CARD);
    run(FX_USE_CARD, FX_RESTART);
    run(FX_COLLECT, FX_NEED_CARD);
    card = 1;
    restart_store(0);
    run(FX_INSPECT, FX_PRESENT);
    U gen = s.root.generation;
    assert(!fx_erase_allowed(0) && !fx_erase_allowed(BLOCKS));
    /* A non-store page in the last block of the target must survive. */
    U bad = BANK * 2 - 1;
    written[bad] = 1;
    memset(flash[bad], 0x66, PAGE);
    U e = erases;
    run(FX_COLLECT, FX_FAILED);
    assert(erases == e && written[bad] && s.root.generation == gen);
    written[bad] = 0;
    /* A failed copy must not retire the selected bank. */
    fault = programs + 2;
    run(FX_COLLECT, FX_FAILED);
    fault = 0;
    restart_store(0);
    assert(s.root.generation == gen && !s.root.pending);
    run(FX_COLLECT, FX_RECOVERED);
    assert(s.root.generation == gen + 1 && s.root.seq == 2);
    for (U i = 0; i < BANK; i++)
        assert(!written[i]);
    run(FX_USE_BODY, FX_RESTART);
    card = 0;
    restart_store(1);
    check("AFOPT1.CFG", expected, 64);
    check("FACETHM.BIN", items[3].data, items[3].size);
    memset(txn, 0xa7, LIMIT);
    check("FACEPAIR.TXN", txn, LIMIT);
    /* Consume the journal, and still have space to select card mode. */
    while (s.root.seq + 2 < LOG) {
        memset(buf, 55, 64);
        save_file("AFOPT1.CFG", 64);
    }
    U used = s.root.end - base(s.root.generation);
    run(FX_USE_CARD, FX_RESTART);
    card = 1;
    restart_store(0);
    run(FX_COLLECT, FX_RECOVERED);
    assert(s.root.seq == 2 && used > s.root.end - base(s.root.generation));
    /* Reboot at every maintenance tick, inspecting from a fresh RAM state. */
    static B suspended[sizeof s];
    U steps = 0;
    gen = s.root.generation;
    fx_request(FX_PURGE);
    while (s.request) {
        fx_step();
        assert(++steps < 5000);
        U running = s.request;
        memcpy(suspended, &s, sizeof s);
        restart_store(0);
        assert(s.online && !s.readonly);
        int has_faces = find(s.files, s.root.count, "FACEGAL2.BIN") >= 0;
        assert(has_faces == (s.root.generation == gen));
        assert(has_faces || s.root.pending == FX_PURGE || !running);
        memcpy(&s, suspended, sizeof s);
    }
    assert(fx_status() == FX_PURGED);
    for (U i = 0; i < POOL; i++)
        if (written[i]) {
            assert(i >= BANK);
            assert(memcmp(flash[i], txn, 64));
            assert(memcmp(flash[i], items[2].data, 64));
            assert(memcmp(flash[i], items[3].data, 64));
        }
    restart_store(0);
    for (U k = 0; k < s.root.count; k++)
        assert(!face(s.files[k].name) && !eq(s.files[k].name, "FACEPAIR.TXN"));
    run(FX_USE_BODY, FX_RESTART);
    card = 0;
    restart_store(1);
    check("AFOPT1.CFG", expected, 64);
    check("FXPHOTO1.CFG", expected, 128);
    for (U i = 6; i < count; i++)
        check(items[i].name, items[i].data, items[i].size);
    run(FX_USE_CARD, FX_RESTART);
    card = 1;
    restart_store(0);
    /* Reimport identical static files even when two complete copies would not fit. */
    before = programs;
    run(FX_IMPORT_FACES, FX_DONE);
    assert(programs - before < 300);
    restart_store(0);
    gen = s.root.generation;
    fx_request(FX_PURGE);
    while (!s.root.pending && s.request)
        fx_step();
    assert(s.root.pending == FX_PURGE && s.root.generation == gen + 1);
    fail_erase = erases + 1;
    while (s.request)
        fx_step();
    assert(fx_status() == FX_FAILED);
    fail_erase = 0;
    restart_store(0);
    assert(fx_status() == FX_PENDING);
    run(FX_IMPORT_FACES, FX_PENDING);
    run(FX_USE_BODY, FX_PENDING);
    fx_request(FX_RESUME);
    e = erases;
    safe = 1;
    fx_step();
    assert(erases == e);
    safe = 0;
    restart_store(0);
    run(FX_RESUME, FX_PURGED);
    restart_store(0);
    assert(!s.root.pending && s.root.count == count - 4);
    items[6].data[1] ^= 1;
    run(FX_IMPORT, FX_DONE);
    run(FX_COLLECT, FX_RECOVERED);
    run(FX_USE_BODY, FX_RESTART);
    card = 0;
    restart_store(1);
    check("flat.cube", items[6].data, items[6].size);
    printf("Maintenance: %u reboot checkpoints, block refusal, journal rollover, purge, failed erase and "
           "resume OK\n",
           steps);
    run(FX_USE_CARD, FX_RESTART);
    card = 1;
    restart_store(0);
    fx_request(FX_PURGE);
    while (!s.root.pending && s.request)
        fx_step();
    assert(s.root.pending);
    stuck = 1;
    while (s.request)
        fx_step();
    assert(fx_status() == FX_FAILED);
    stuck = 0;
    restart_store(0);
    assert(fx_status() == FX_PENDING);
    run(FX_RESUME, FX_FAILED);
    assert(!locked && s.root.pending);
    puts("Controller: 288 safe mappings, ECC, nonblank OOB, post-erase stuck bit and pending state OK");
    for (U i = 0; i < count; i++)
        free(items[i].data);
    puts("Source, consent, stale card, mutation, transaction, LUT journal, cuts, CRC and capacity OK");
    return 0;
}
