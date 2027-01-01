// SPDX-License-Identifier: GPL-3.0-only
/* In-memory controller below the production page and erase driver. */
static _Alignas(64) B workspace[0x10000];
static U chip[32], mapping[2048], locked, correction, ecc_mode, raw_fault, bad_oob, stuck;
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
static int mock_lock(void *p) {
    assert(!locked && p == workspace + 2048);
    locked = 1;
    return 1;
}
static void mock_unlock(void *p) {
    assert(locked && ecc_mode && p == workspace + 2048);
    locked = 0;
}
static int mock_config(const U *a) {
    assert(locked && a[1] == 2048 && a[4] == 24);
    ecc_mode = a[0] == 0xffff0002u;
    assert((ecc_mode && a[2] == 1 && a[3] == 3) || (!ecc_mode && a[0] == 0xffff0000u && !a[2] && !a[3]));
    return 0;
}
static int mock_cache(uintptr_t addr, U n) {
    assert(locked && addr == (uintptr_t)workspace + 6144 && n == 2072);
    return 0;
}
static U mapped(U b) {
    assert(locked && b < 2048 && mapping[b]);
    return mapping[b] - 1;
}
static int mock_read(U b, U p, U n, U bus, uint16_t *ecc) {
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
static int mock_program(U b, U p, U n, U bus) {
    assert(ecc_mode && !safe && p < BLOCK && n == 1 && bus == 0x44aef800);
    U row = mapped(b) * BLOCK + p;
    assert(!written[row]);
    if (++programs == fault)
        return ERROR;
    written[row] = 1;
    memcpy(flash[row], workspace + 6144, PAGE);
    return 0;
}
static int mock_erase(U b) {
    U block = mapped(b);
    assert(ecc_mode && !safe && fx_erase_allowed(block));
    if (++erases == fail_erase)
        return ERROR;
    memset(written + block * BLOCK, 0, BLOCK);
    memset(flash[block * BLOCK], 255, PAGE * BLOCK);
    if (stuck) {
        written[block * BLOCK + 63] = 1;
        flash[block * BLOCK + 63][PAGE - 1] = 0;
    }
    return 0;
}
#include "../modules/fwext-internal/nand.c"
static void init_controller(void) {
    U n = 0;
    for (U b = 0; b < 2048; b++) {
        if ((b >= 1385 && b <= 1535 && b != 1488) || (b >= 1898 && b <= 2036 && b != 2004)) {
            assert(block_number(n) == b);
            mapping[b] = ++n;
        }
    }
    assert(n == 288 && n == BLOCKS && !block_number(n) && !block_number(UINT32_MAX));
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
