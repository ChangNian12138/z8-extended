/* SPDX-License-Identifier: GPL-3.0-only */
/* Standalone test of the exact publication used by the core probe worker. */
#include <assert.h>
#define V71R7_HOST_TEST 1
#define Z8_CARD_WAV 1
#include "z8_nf_shared.h"

static void card_edges(uint32_t first) {
    Z8NfControlState c = {.safe_bypass = 1, .card_change_seen = 7,
                          .save_dirty_mask = Z8_NF_ACT_C64_SEL_FLUSH};
    const uint32_t selected = c.card_change_seen;
    volatile uint32_t published = ~selected;

    z8_nf_wav_card_edge(&c, first); /* removal, or insertion without a prior removal */
    uint32_t stopped = c.card_change_seen;
    assert(stopped != selected && published != ~stopped);
    assert(c.safe_bypass == 1 && c.save_dirty_mask == Z8_NF_ACT_C64_SEL_FLUSH);
    for (uint32_t event = 22; event <= 23; ++event) {
        z8_nf_wav_card_edge(&c, event);
        assert(c.card_change_seen == stopped);
        assert(!z8_nf_wav_publish_probe(&c, selected, &published));
        /* Even a late store from an old probe must not release the gate. */
        published = ~selected;
        assert(z8_nf_wav_publish_probe(&c, stopped, &published));
        assert(published != ~stopped);
    }
    z8_nf_wav_card_mounted(&c);
    assert(c.card_change_seen == selected + 1 && published != ~c.card_change_seen);
    c.save_dirty_mask |= Z8_NF_ACT_REPROBE;
    assert(!z8_nf_wav_publish_probe(&c, c.card_change_seen, &published));
    c.save_dirty_mask &= ~Z8_NF_ACT_REPROBE;
    assert(!z8_nf_wav_publish_probe(&c, stopped, &published));
    assert(z8_nf_wav_publish_probe(&c, c.card_change_seen, &published));
    assert(published == ~c.card_change_seen && c.card_change_seen != selected);
    assert(c.safe_bypass == 1 && c.save_dirty_mask == Z8_NF_ACT_C64_SEL_FLUSH);
}

int main(void) {
    card_edges(22);
    card_edges(23);
    Z8NfControlState c = {0};
    volatile uint32_t published = 0;
    for (uint32_t event = 0; event < 64; ++event)
        if (event != 22 && event != 23) z8_nf_wav_card_edge(&c, event);
    assert(c.card_change_seen == 0 && !c.save_dirty_mask);
    assert(published != ~c.card_change_seen);
    assert(z8_nf_wav_publish_probe(&c, 0, &published));
    assert(published == UINT32_MAX);
    c.card_change_seen = 1;
    assert(!z8_nf_wav_publish_probe(&c, 0, &published));
    assert(published != ~c.card_change_seen);
    c.save_dirty_mask = Z8_NF_ACT_REPROBE;
    assert(!z8_nf_wav_publish_probe(&c, 1, &published));
    assert(published == UINT32_MAX);
    c.save_dirty_mask = Z8_NF_ACT_C64_SEL_FLUSH;
    assert(z8_nf_wav_publish_probe(&c, 1, &published));
    assert(published == ~c.card_change_seen);
    c.card_change_seen = 3;
    assert(!z8_nf_wav_publish_probe(&c, 2, &published));
    assert(published != ~c.card_change_seen);
    assert(z8_nf_wav_publish_probe(&c, 3, &published));
    assert(published == ~c.card_change_seen);
    /* A cold zero must not become a valid publication at the counter limit. */
    c.card_change_seen = Z8_NF_WAV_LAST_EPOCH - 1u;
    z8_nf_wav_card_mounted(&c);
    assert(c.card_change_seen == Z8_NF_WAV_LAST_EPOCH);
    published = 0;
    z8_nf_wav_card_edge(&c, 23);
    for (int i = 0; i < 3; ++i) {
        assert(c.card_change_seen & Z8_NF_WAV_WAIT_MOUNT);
        assert(z8_nf_wav_publish_probe(&c, c.card_change_seen, &published));
        assert(!published && published != ~c.card_change_seen);
        z8_nf_wav_card_mounted(&c);
    }
    return 0;
}
