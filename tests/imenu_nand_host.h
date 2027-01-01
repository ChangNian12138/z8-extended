// SPDX-License-Identifier: GPL-3.0-only
/* In-memory controller below the production page and erase driver. */
#include "z8_nf_shared.h"
Z8NfControlState z8_nf_host_ctrl;
#define IMENU_NAND_TEST
typedef uint8_t B;
typedef uint32_t U;
static int mock_read(U, U, U, U, uint16_t *);
static int mock_program(U, U, U, U);
static int mock_erase(U);
static _Alignas(64) B workspace[0x10000];
static U chip[32], block_map[2048], locked, correction, ecc_mode, raw_fault, bad_oob, stuck;
#define FRAME ((uintptr_t)workspace + 8192)
#define CHIP chip
#define ROM(a, t) BIND_##a
#define BIND_0x40c5d8d8 mock_config
#define BIND_0x40c5d614 mock_read
#define BIND_0x40c5d780 mock_program
#define BIND_0x40c5d9dc mock_erase
#define BIND_0x40d2b940 mock_cache
#define BIND_0x40d2b8b8 mock_cache
#define BIND_0x40d2c674 mock_lock
#define BIND_0x40d2c660 mock_unlock
static int mock_lock(void *p)
{
    assert(!locked && p == workspace + 2048);
    locked = 1;
    return 1;
}
static void mock_unlock(void *p)
{
    assert(locked && ecc_mode && p == workspace + 2048);
    locked = 0;
}
static int mock_config(const U *a)
{
    assert(locked && a[1] == 2048 && a[4] == 24);
    ecc_mode = a[0] == 0xffff0002u;
    assert((ecc_mode && a[2] == 1 && a[3] == 3) || (!ecc_mode && a[0] == 0xffff0000u && !a[2] && !a[3]));
    return 0;
}
static int mock_cache(uintptr_t addr, U n)
{
    assert(locked && addr == (uintptr_t)workspace + 6144 && n == 2072);
    return 0;
}
static U mapped(U b)
{
    assert(locked && b < 2048 && block_map[b]);
    return block_map[b] - 1;
}
#include "../modules/imenu-nand/store.c"
static B written[PAGES], flash[PAGES][PAGE], buf[PAGE];
static U programs, erases, fault, fail_erase, torn, partial, safe, torn_done, race;
static int mock_read(U b, U p, U n, U bus, uint16_t *ecc)
{
    assert(p < BLOCK && n == 1 && bus == 0x44aef800);
    U row = mapped(b) * BLOCK + p;
    *ecc = correction;
    B *dma = workspace + 6144;
    if (!ecc_mode && raw_fault)
        return ERROR;
    if (!written[row] && ecc_mode)
        return 7;
    memset(dma, 255, 2072);
    if (written[row])
        memcpy(dma, flash[row], PAGE);
    if (bad_oob)
        dma[2071] = 0;
    return 0;
}
static int mock_program(U b, U p, U n, U bus)
{
    assert(ecc_mode && !safe && p < BLOCK && n == 1 && bus == 0x44aef800);
    U row = mapped(b) * BLOCK + p;
    assert(!written[row]);
    if (++programs == fault)
        return ERROR;
    written[row] = 1;
    assert(!ring.newest.magic || row / BLOCK != ring.last / BLOCK);
    memcpy(flash[row], workspace + 6144, torn ? 64 : PAGE);
    if (race)
        put_value(1, 1, 7, 13);
    if (torn || torn_done)
        return ERROR;
    return 0;
}
static int mock_erase(U b)
{
    U block = mapped(b);
    assert(ecc_mode && !safe && grid_erase_allowed(block));
    if (++erases == fail_erase)
        return ERROR;
    assert(block != ring.last / BLOCK);
    if (partial) {
        memset(written + block * BLOCK, 0, 21);
        memset(flash[block * BLOCK], 255, PAGE * 21);
        return ERROR;
    }
    memset(written + block * BLOCK, 0, BLOCK);
    memset(flash[block * BLOCK], 255, PAGE * BLOCK);
    if (stuck) {
        written[block * BLOCK + 63] = 1;
        flash[block * BLOCK + 63][PAGE - 1] = 0;
    }
    return 0;
}

static void init_controller(void)
{
    for (U n = 0; n < BLOCKS; n++) {
        assert(block_number(n) == 1200 + n);
        block_map[1200 + n] = n + 1;
    }
    assert(BLOCKS == 3 && !block_number(BLOCKS) && !block_number(UINT32_MAX));
    chip[0] = chip[12] = chip[15] = 1;
    chip[2] = 0x0800aac8;
    chip[9] = 0xc8;
    chip[10] = 0xaa;
    chip[13] = chip[16] = chip[17] = 2048;
    chip[14] = 64;
    chip[18] = 128;
    AT(B, -0xfd4) = 1;
    AT(uintptr_t, 0x68) = AT(uintptr_t, 0x40) = FRAME + 0xb94c;
    AT(U, 0xb94c) = 0x415f5f2e;
    AT(U, 0xb978) = 1024;
    AT(uint16_t, 0xb988) = 2048;
    AT(uint16_t, 0xb98a) = 64;
    AT(U, 0x74) = AT(U, 0xba2c) = 55104;
    AT(U, 0x9738) = AT(U, 0x78) = AT(U, 0xba24) = 1;
    AT(U, 0x973c) = 51;
    AT(uint16_t, 0xb996) = 10;
    assert(medium(PAGES, buf, 1) == ERROR && recycle_block(0) == ERROR && recycle_block(BLOCKS) == ERROR);
    chip[9] = 0;
    assert(medium(0, buf, 1) == ERROR);
    chip[9] = 0xc8;
    raw_fault = 1;
    assert(medium(0, buf, 1) == ERROR);
    raw_fault = 0;
    bad_oob = 1;
    assert(medium(0, buf, 0) == ERROR);
    bad_oob = 0;
    assert(!programs && !erases);
}

static void cold_start(void)
{
    memset(&ring, 0, sizeof(ring));
    memset(&assignments, 0, sizeof(assignments));
    loaded = latest = generation = dirty = 0;
    body_store = NULL;
    for (unsigned k = 0; k < PAGES / 8; k++) {
        imenu_nand_tick();
        imenu_tick();
    }
    assert(!locked);
}

static void new_flash(void)
{
    memset(flash, 255, sizeof(flash));
    memset(written, 0, sizeof(written));
    programs = erases = fault = fail_erase = torn = torn_done = partial = stuck = 0;
    cold_start();
    assert(loaded && !generation && !programs && !erases);
}
static void edit_all(unsigned n)
{
    for (unsigned b = 0; b < 4; b++)
        for (unsigned m = 0; m < 2; m++)
            for (unsigned i = 0; i < 12; i++)
                put_value(b, m, i, (n + b * 24 + m * 12 + i) % 39);
    imenu_nand_tick();
    imenu_tick();
}
static void check_all(U n)
{
    assert(loaded && generation == n && !dirty && !ring.failed);
    for (unsigned b = 0; b < 4; b++)
        for (unsigned m = 0; m < 2; m++)
            for (unsigned i = 0; i < 12; i++)
                assert(get_value(b, m, i) == (n + b * 24 + m * 12 + i) % 39);
}
static void test_body(void)
{
    U card_reads = reads, card_writes = writes;
    Z8NfControlState *c = &z8_nf_host_ctrl;
    c->magic = Z8_NF_CTRL_MAGIC;
    c->safe_bypass = 1;
    c->boot_phase = Z8_NF_BOOT_BYPASS;
    c->bypass_reason = Z8_NF_BYPASS_NO_CARD;
    init_controller();
    new_flash();
    for (U i = 1; i <= 2048; i++) {
        edit_all(i);
        check_all(i);
        if (i % 31 == 0 || i == 63 || i == 192 || i == 193 || i == 2048) {
            cold_start();
            check_all(i);
        }
    }
    assert(programs == 2048 && erases == 30);
    printf("PASS: %u snapshots of 96 f1/g1 assignments, %u automatic erases\n", programs, erases);
    /* Simultaneous edit, saved by the next tick. */
    race = 1;
    put_value(0, 0, 0, MODULE_VALUE);
    imenu_nand_tick();
    assert(dirty);
    race = 0;
    imenu_nand_tick();
    cold_start();
    assert(get_value(0, 0, 0) == MODULE_VALUE && get_value(1, 1, 7) == 13);
    /* SAFE and pending reprobe do not issue I/O or switch to card storage. */
    safe = 1;
    c->bypass_reason = Z8_NF_BYPASS_SAFE_FLAG;
    edit_all(2051);
    assert(dirty && programs == 2050);
    c->bypass_reason = Z8_NF_BYPASS_NONE;
    c->safe_bypass = 0;
    c->boot_phase = Z8_NF_BOOT_ACTIVE;
    c->save_dirty_mask = Z8_NF_ACT_REPROBE;
    imenu_nand_tick();
    assert(dirty && programs == 2050);
    safe = 0;
    c->save_dirty_mask = 0;
    imenu_nand_tick();
    cold_start();
    check_all(2051);
    /* Program never started, lost its footer, or completed without an ACK. */
    fault = programs + 1;
    edit_all(2052);
    assert(dirty && ring.failed);
    imenu_nand_tick();
    assert(programs == fault);
    cold_start();
    check_all(2051);
    torn = 1;
    edit_all(2052);
    torn = 0;
    cold_start();
    check_all(2051);
    assert(ring.retired);
    for (U i = 2052; i <= 2310; i++)
        edit_all(i);
    cold_start();
    check_all(2310);
    torn_done = 1;
    edit_all(2311);
    torn_done = 0;
    assert(dirty);
    cold_start();
    check_all(2311);
    /* A full victim is revalidated under lock, including the final page. */
    new_flash();
    for (U i = 1; i <= PAGES; i++)
        edit_all(i);
    flash[63][PAGE - 5] = 0;
    edit_all(193);
    assert(!erases && ring.failed);
    flash[63][PAGE - 5] = 255;
    cold_start();
    check_all(192);
    fail_erase = 1;
    edit_all(193);
    assert(erases == 1 && programs == 192 && ring.failed);
    cold_start();
    check_all(192);
    partial = 1;
    edit_all(193);
    partial = 0;
    cold_start();
    check_all(192);
    assert(ring.retired == 1);
    edit_all(193);
    cold_start();
    check_all(193);
    /* Erase finished but programming failed. Recover and reuse the blank block. */
    new_flash();
    for (U i = 1; i <= PAGES; i++)
        edit_all(i);
    fault = 193;
    edit_all(193);
    assert(erases == 1 && ring.failed);
    cold_start();
    check_all(192);
    edit_all(193);
    assert(erases == 1);
    stuck = 1;
    edit_all(194);
    assert(erases == 2 && ring.failed && programs == 194);
    /* A foreign page, wrong geometry and ECC errors all fail closed. */
    cold_start();
    assert(!loaded && ring.failed);
    new_flash();
    edit_all(1);
    correction = 2;
    cold_start();
    assert(!loaded && ring.failed && programs == 1);
    correction = 0;
    cold_start();
    check_all(1);
    edit_all(2);
    flash[ring.last][16] ^= 1;
    cold_start();
    check_all(1);
    assert(ring.retired && programs == 2);
    assert(card_reads == reads && card_writes == writes);
    puts("PASS: body-only saves, card and SAFE gates, torn writes, interrupted GC, CRC, ECC and foreign pages");
}
