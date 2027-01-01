// SPDX-License-Identifier: GPL-3.0-only
/* Drive the production C64 protocol through the FWEXT controller fixture. */
#define main fwext_base_suite
#include "test_fwext_store.c"
#undef main
#include "../modules/c64-slots/src/slotcard_cfg.h"

static Sc slots;
static void drive_slots(void) {
    ScIo io;
    ScReply reply = {0};
    I fd = -1;
    for (U step = 0; step < 8192; step++) {
        if (sc_next(&slots, &reply, &io) == SC_DONE) {
            assert(fd == -1);
            return;
        }
        memset(&reply, 0, sizeof reply);
        reply.result = SC_R_OK;
        char leaf[16], full[80];
        switch (io.op) {
        case SC_IO_SCAN: {
            B entry[0x280];
            I dir = -1;
            assert(!fx_dir_open("B:\\FWEXT", &dir) && VIRTUAL(dir));
            U rc;
            while (!(rc = fx_dir_next(dir, entry))) {
                U n = 0;
                while (n < 15 && entry[14 + n * 2]) {
                    leaf[n] = entry[14 + n * 2];
                    n++;
                }
                leaf[n] = 0;
                if (generation(leaf) > reply.value)
                    reply.value = generation(leaf);
            }
            assert(rc == EOF_DIR && !fx_dir_close(dir));
            break;
        }
        case SC_IO_OPEN_READ:
        case SC_IO_CREATE:
            sc_name(io.gen, leaf);
            assert(fd == -1 && path(full, leaf));
            fd = fx_open(full, io.op == SC_IO_CREATE ? 0x101 : 0, 32);
            if (fd < 0) {
                reply.result = (U)fd == MISS ? SC_R_MISSING : SC_R_FAILED;
                fd = -1;
            } else
                assert(VIRTUAL(fd));
            break;
        case SC_IO_READ:
            assert(!fx_read(fd, io.read, io.bytes, &reply.done));
            break;
        case SC_IO_WRITE:
            assert(!fx_write(fd, io.write, io.bytes, &reply.done, NULL));
            break;
        case SC_IO_CLOSE:
            if (fx_close(fd))
                reply.result = SC_R_FAILED;
            fd = -1;
            break;
        default:
            abort();
        }
    }
    abort();
}
static void load_slots(U expected) {
    sc_init(&slots, 0x1357, 1);
    sc_begin_load(&slots);
    drive_slots();
    assert(slots.status == (expected ? SC_OK : SC_EMPTY_STORE) && slots.head == expected &&
           !slots.bad_slots);
}
static void commit_slots(void) {
    slots.next_limit = 64;
    slots.next_flags = SC_FLAG_HIDE_C20;
    slots.next_selection[0] = 0x1009;
    slots.next_selection[1] = 0x200b;
    sc_begin_commit(&slots);
    drive_slots();
    assert(slots.status == SC_OK);
}
static void slot_data(U idx, B value) {
    B record[1024];
    memset(record, value, sizeof record);
    U keys[4] = {1};
    for (U k = 0; k < 3; k++)
        keys[k + 1] = (k == 1 ? 0 : 0x01000000u) | ((0x7cu + idx / 64) << 8) | ((idx % 64) << 2) | k;
    memcpy(record, keys, sizeof keys);
    sc_put_record(&slots, idx, record);
}
static void export_head(void) {
    char leaf[16];
    sc_name(slots.head, leaf);
    int ix = find(s.files, s.root.count, leaf);
    assert(ix >= 0);
    File *f = &s.files[ix];
    add(leaf, f->size);
    U got;
    char full[80];
    assert(path(full, leaf));
    I fd = fx_open(full, 0, 32);
    assert(VIRTUAL(fd) && !fx_read(fd, items[count - 1].data, f->size, &got) && got == f->size &&
           !fx_close(fd));
}
int main(void) {
    init_controller();
    card = 1;
    add("AFOPT0.CFG", 64);
    add("LUTS\\Warm\\soft.cube", 4000);
    restart_store(0);
    run(FX_IMPORT, FX_DONE);
    run(FX_USE_BODY, FX_RESTART);
    card = 0;
    restart_store(1);
    load_slots(0);
    /* Build three generations with the same writer as the on-camera menu.
     * Generation 3 still needs 2, but supersedes 1. */
    slot_data(9, 0x15);
    commit_slots();
    export_head();
    slot_data(75, 0x22);
    commit_slots();
    export_head();
    slot_data(9, 0x33);
    commit_slots();
    export_head();
    assert(find(s.files, s.root.count, items[2].name) < 0);
    assert(fx_open("A:\\FWEXT\\SC80000000.REC", 0x101, 32) < 0);
    assert(fx_open("A:\\FWEXT\\SC00000003.REC", 0x101, 32) < 0);
    assert(fx_remove("A:\\FWEXT\\SC00000003.REC") == FAIL);
    assert(fx_remove("a:\\fwext\\SC00000003.REC") == FAIL);
    assert(find(s.files, s.root.count, "SC00000003.REC") >= 0);
    assert(!generation("SC00000000.rec") && !generation("SC0000000g.rec") &&
           generation("SC000000aF.Rec") == 175);

    SlotCardSelCfg sel;
    sc_sel_finalize(&sel, 4, 3, slots.store_id, 0x1009, 0x200b, 0x258, 0);
    add("SCSEL1.CFG", sizeof sel);
    memcpy(items[count - 1].data, &sel, sizeof sel);
    SlotCardDriveCfg pref;
    sc_cfg_finalize(&pref, 1, SC_DRIVE_B);
    add("SLTCARD0.CFG", sizeof pref);
    memcpy(items[count - 1].data, &pref, sizeof pref);
    add("FLMREC0.CFG", 776);
    add("ZF_GRAIN.BIN", 27588);
    add("UI32.ZUI", 128);
    add("PRIVATE.CFG", 100);
    add("AIRDROP.BIN", 74000);
    Item *air = &items[count - 1];
    U range[2] = {128, air->size - 128};
    memcpy(air->data + 32, range, sizeof range);
    add("FACEPRIO.CFG", 128);
    add("FACEMDL.BIN", 39152);
    assert(!size_ok("FACEPRIO.CFG", 256) && !size_ok("FACEMDL.BIN", 39153));
    /* The mock presents the last item in LUTS/Warm. */
    add("LUTS\\Warm\\soft.cube", 4000);
    strcpy(items[1].name, "SAFE.FLAG");
    run(FX_USE_CARD, FX_RESTART);
    card = 1;
    restart_store(0);
    U before = programs, old = s.root.generation;
    strcpy(items[3].name, "MISSING");
    run(FX_IMPORT, FX_FAILED);
    strcpy(items[3].name, "SC00000002.REC");
    items[3].data[SC_HEADER + 17] ^= 1;
    run(FX_IMPORT, FX_FAILED);
    items[3].data[SC_HEADER + 17] ^= 1;
    items[4].data[16] ^= 1;
    run(FX_IMPORT, FX_FAILED);
    items[4].data[16] ^= 1;
    U saved_size = air->size;
    air->size = 47;
    assert(!size_ok("AIRDROP.BIN", air->size));
    run(FX_IMPORT_APPS, FX_FAILED);
    air->size = saved_size;
    assert(programs == before && s.root.generation == old);
    run(FX_IMPORT, FX_DONE);
    assert(find(s.files, s.root.count, "SC00000001.REC") == -1);
    for (U k = 10; k <= 11; k++)
        assert(find(s.files, s.root.count, items[k].name) < 0);
    run(FX_USE_BODY, FX_RESTART);
    assert(!fx_internal());
    restart_store(1);
    assert(fx_internal());
    /* A stale card must not override the legacy mode or model. */
    for (U k = 12; k < 14; k++) {
        B *original = malloc(items[k].size);
        assert(original);
        memcpy(original, items[k].data, items[k].size);
        items[k].data[0] ^= 1;
        check(items[k].name, original, items[k].size);
        free(original);
        items[k].data[0] ^= 1;
    }
    /* An inserted card cannot replace an excluded companion. */
    assert((U)fx_open("B:\\FWEXT\\AIRDROP.BIN", 0, 32) == MISS);
    U got;
    assert(fx_airdrop_read(0, buf, 48, &got) && !got);
    run(FX_USE_CARD, FX_RESTART);
    restart_store(0);
    run(FX_IMPORT_APPS, FX_DONE);
    run(FX_USE_BODY, FX_RESTART);
    card = 0;
    restart_store(1);
    load_slots(3);
    assert(slots.used[9] && slots.used[75] && slots.records[9][100] == 0x33 &&
           slots.records[75][100] == 0x22);
    assert(slots.limit == 64 && slots.flags == SC_FLAG_HIDE_C20 && slots.selection[1] == 0x200b);
    assert(fx_boot_drive(0, buf) && !memcmp(buf, &pref, 32) && !fx_boot_drive(1, buf));
    assert(find(s.files, s.root.count, "PRIVATE.CFG") == -1 &&
           find(s.files, s.root.count, "SAFE.FLAG") == -1);
    for (U k = 5; k < count; k++)
        if (k != 10)
            check(items[k].name, items[k].data, items[k].size);
    assert(!fx_airdrop_read(0, buf, 48, &got) && got == 48 && !memcmp(buf, air->data, 48));
    assert(!fx_airdrop_read(2010, buf, 6512, &got) && got == 6512 &&
           !memcmp(buf, air->data + 2010, 6512));
    assert(fx_airdrop_read(UINT64_MAX, buf, 20, &got) && !got);
    assert(fx_airdrop_read(air->size - 2, buf, 3, &got) && !got);

    /* Edit enough slots to span two files, then remove both original slots. */
    for (U i = 10; i < 50; i++)
        slot_data(i, (B)i);
    commit_slots();
    assert(slots.head == 5);
    sc_delete_record(&slots, 9);
    sc_delete_record(&slots, 75);
    commit_slots();
    assert(slots.head == 6 && find(s.files, s.root.count, "sc00000002.rec") == -1 &&
           find(s.files, s.root.count, "sc00000003.rec") == -1);
    sc_sel_finalize(&sel, 5, 6, slots.store_id, 0x100a, 0, 0x258, 0);
    memcpy(buf, &sel, sizeof sel);
    save_file("SCSEL0.CFG", sizeof sel);
    memset(buf, 0x83, 32);
    save_file("UISET1.CFG", 32);
    run(FX_USE_CARD, FX_RESTART);
    card = 1;
    restart_store(0);
    run(FX_COLLECT, FX_RECOVERED);
    run(FX_PURGE, FX_PURGED);
    run(FX_USE_BODY, FX_RESTART);
    card = 0;
    restart_store(1);
    load_slots(6);
    assert(!slots.used[9] && !slots.used[75]);
    for (U i = 10; i < 50; i++)
        assert(slots.used[i] && slots.records[i][100] == i);
    check("SCSEL0.CFG", (B *)&sel, sizeof sel);
    B ui[32];
    memset(ui, 0x83, sizeof ui);
    check("UISET1.CFG", ui, sizeof ui);
    assert(!allowed("GYROJOB.BIN") && !allowed("UI00.ZUI") && !allowed("UI33.ZUI"));
    check("AIRDROP.BIN", air->data, air->size);
    /* Failed publication cannot retire the complete previous state. */
    fault = programs + 2;
    slot_data(10, 0x55);
    sc_begin_commit(&slots);
    drive_slots();
    assert(slots.status == SC_WRITE_FAILED);
    restart_store(1);
    load_slots(6);
    assert(slots.records[10][100] == 10);
    for (U i = 0; i < count; i++)
        free(items[i].data);
    puts("C64 cardless: generation import, two banks, 40 edits, deletion, selection, GC and write "
         "failure OK");
    puts("FWEXT: drive preference, recipes, grain, UI, opt-in companions, offset reads and exclusions "
         "OK");
    return 0;
}
