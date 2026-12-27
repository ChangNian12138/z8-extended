/* SPDX-License-Identifier: GPL-3.0-only
 * Host ASan+UBSan unit test for the DX-lens FX switch config codec (DXFX0/1.CFG, 'ZDX1'):
 * ext_dxfx_cfg_finalize / ext_dxfx_cfg_valid. Pure codec functions only; nothing
 * here touches the DRAM gate word Z8_NF_DXFX_GATE_VA.
 */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ext_menu.h"

/* Recompute the on-media CRC of an already-tampered record so ext_dxfx_cfg_valid()
 * rejects it on the field check under test, not on a stale CRC. */
static void refix_crc(ExtDxFxCfg *c) {
    uint8_t raw[EXT_DXFX_CFG_BYTES];
    memcpy(raw, c, sizeof(raw));
    memset(raw + offsetof(ExtDxFxCfg, crc32), 0, sizeof(c->crc32));
    c->crc32 = ext_crc32_ieee(raw, EXT_DXFX_CFG_BYTES);
}

static void test_roundtrip(void) {
    for (uint32_t on = 0u; on <= 1u; ++on) {
        ExtDxFxCfg c;
        memset(&c, 0, sizeof(c));
        c.dx_fx_on = (uint8_t)on;
        ext_dxfx_cfg_finalize(&c, 7u);
        assert(ext_dxfx_cfg_valid(&c));
        assert(c.seq == 7u);
        assert(c.dx_fx_on == on);
    }
}

static void test_finalize_normalizes(void) {
    ExtDxFxCfg c;
    memset(&c, 0, sizeof(c));
    c.dx_fx_on = 2u;
    memset(c.reserved, 0xAA, sizeof(c.reserved));
    ext_dxfx_cfg_finalize(&c, 0u);
    assert(c.dx_fx_on == 1u);
    for (uint32_t i = 0u; i < sizeof(c.reserved); ++i)
        assert(c.reserved[i] == 0u);
    assert(ext_dxfx_cfg_valid(&c));
}

static void test_valid_rejects(void) {
    ExtDxFxCfg base;
    memset(&base, 0, sizeof(base));
    base.dx_fx_on = 1u;
    ext_dxfx_cfg_finalize(&base, 1u);
    assert(ext_dxfx_cfg_valid(&base));

    /* dx_fx_on > 1 (CRC corrected, so only the field check can reject it) */
    {
        ExtDxFxCfg c = base;
        c.dx_fx_on = 2u;
        refix_crc(&c);
        assert(!ext_dxfx_cfg_valid(&c));
    }
    /* reserved[3] != 0 (CRC corrected) */
    {
        ExtDxFxCfg c = base;
        c.reserved[3] = 1u;
        refix_crc(&c);
        assert(!ext_dxfx_cfg_valid(&c));
    }
    /* wrong magic (CRC corrected) */
    {
        ExtDxFxCfg c = base;
        c.magic = EXT_PT_CFG_MAGIC;
        refix_crc(&c);
        assert(!ext_dxfx_cfg_valid(&c));
    }
    /* version = 2 (CRC corrected) */
    {
        ExtDxFxCfg c = base;
        c.version = 2u;
        refix_crc(&c);
        assert(!ext_dxfx_cfg_valid(&c));
    }
    /* bytes = 31 (CRC corrected) */
    {
        ExtDxFxCfg c = base;
        c.bytes = 31u;
        refix_crc(&c);
        assert(!ext_dxfx_cfg_valid(&c));
    }
    /* crc32 + 1 */
    {
        ExtDxFxCfg c = base;
        c.crc32 += 1u;
        assert(!ext_dxfx_cfg_valid(&c));
    }
    /* NULL record */
    assert(!ext_dxfx_cfg_valid(NULL));
}

static void test_crc_covers_payload(void) {
    ExtDxFxCfg c;
    memset(&c, 0, sizeof(c));
    c.dx_fx_on = 1u;
    ext_dxfx_cfg_finalize(&c, 7u);
    assert(ext_dxfx_cfg_valid(&c));
    c.seq = 8u; /* payload edited, not re-finalized */
    assert(!ext_dxfx_cfg_valid(&c));
}

int main(void) {
    test_roundtrip();
    test_finalize_normalizes();
    test_valid_rejects();
    test_crc_covers_payload();
    printf("PASS: test_dx_fx_cfg_host (ExtDxFxCfg finalize/valid roundtrip, normalize, rejects, CRC coverage)\n");
    return 0;
}
