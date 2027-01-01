/* SPDX-License-Identifier: GPL-3.0-only */
#undef NDEBUG
#include <assert.h>
#include "z8_plugin_store.h"
#include "z8_registry.h"

/* Drive the same native controller, widgets, ROM and language mocks as the
 * menu snapshot test. Only this build enables the optional manager pages. */
#define main plugin_menu_sim_main
#include "menu_sim.c"
#undef main

static ZpStore store;
ZpStore *zp_menu_store(void) { return &store; }

static const ZpRegistration fixtures[] = {
    {.id=1, .scope=ZP_PAGE, .name=u"H22"},
    {.id=2, .scope=ZP_ROW, .name=u"Rows"},
    {.id=3, .scope=ZP_OVERLAY, .name=u"Overlay"},
    {.id=4, .scope=ZP_PAGE, .name=u"Slate"},
    {.id=32, .scope=ZP_PAGE, .name=u"Large"}
};
static ZpRegistry registry = {
    .table=fixtures, .count=5, .available=15 | ZP_BIT(32), .menus=11 | ZP_BIT(32)
};
const ZpRegistry *zp_menu_registry(void) { return &registry; }

enum { GOOD, WRITE_ERROR, TORN, STALE, READ_ERROR, NEWER };
typedef struct {
    uint8_t data[2][ZP_SETTINGS_BYTES + 1];
    unsigned length[2], fault, reads, writes, hidden, last;
} Card;

static void seed(Card *c, unsigned slot, ZpSettings cfg) {
    assert(zp_settings_encode(c->data[slot], &cfg, UINT32_MAX));
    c->length[slot] = ZP_SETTINGS_BYTES;
}

static unsigned card_read(void *ctx, unsigned slot, uint8_t *dst, unsigned cap) {
    Card *c = ctx;
    assert(slot < 2 && cap == sizeof c->data[slot]);
    ++c->reads;
    if (c->hidden & (1u << slot)) return 0;
    memcpy(dst, c->data[slot], c->length[slot]);
    return c->length[slot];
}

static int card_write(void *ctx, unsigned slot, const uint8_t *data, unsigned size) {
    Card *c = ctx;
    assert(slot < 2 && size == ZP_SETTINGS_BYTES);
    ++c->writes;
    c->last = slot;
    if (c->fault == WRITE_ERROR) return 0;
    if (c->fault == STALE) return 1; /* previous valid bytes still on the card */
    memcpy(c->data[slot], data, size);
    c->length[slot] = size;
    if (c->fault == TORN) c->data[slot][10] ^= 1;
    if (c->fault == READ_ERROR) c->hidden = 3;
    if (c->fault == NEWER) {
        ZpSettings other;
        assert(zp_settings_decode(&other, data, size, UINT32_MAX));
        ++other.generation;
        seed(c, 1 - slot, other);
    }
    return 1;
}

static void row_text(unsigned row, const uint16_t *expected) {
    const uint16_t *text = g_text[row];
    while (*expected && *expected == *text) { ++expected; ++text; }
    assert(!*text && !*expected);
}

static void ok(unsigned row, unsigned view) {
    ExtUiCtx *u = ui_ctx_get(0);
    assert(u && u->active && row < u->row_count);
    ExtMenuAction a = {(uint8_t *)&g_page, 0x286u, UI_STAY};
    select_row(row);
    ext_menu_activate(&a);
    assert(a.target == UI_STAY && u->active && u->view == view);
}

static void back(unsigned view) {
    ExtMenuAction a = {(uint8_t *)&g_page, UI_LEFT, EXT_PARENT_PAGE};
    ext_menu_back_action(&a);
    assert(a.target == UI_STAY && ui_ctx_get(0)->view == view);
}

static unsigned manager_row(void) {
    ExtUiCtx *u = ui_ctx_get(0);
    assert(u && u->view == VIEW_ROOT);
    if (!g_snap.safe_bypass && EXT_ROOT_ROW_COUNT == EXT_CHILD_ROWS) {
        assert(u->row_count == EXT_CHILD_ROWS && u->keys[EXT_CHILD_ROWS - 1u] == EXT_ROOT_DIAG_ROW);
        ok(EXT_CHILD_ROWS - 1u, VIEW_DIAG);
    }
    for (unsigned i = 0; i < u->row_count; ++i) {
        const Z8UiRow *r = present_row(u->view, u->keys[i]);
        if (r && r->kind == Z8UI_KIND_LINK && r->arg == VIEW_PLUGINS) return i;
    }
    return EXT_CHILD_ROWS;
}

static void navigation(void) {
    settings_default();
    g_snap.safe_bypass = 1;
    g_snap.bypass_reason = Z8_NF_BYPASS_SAFE_FLAG;
    open_page(VIEW_ROOT, EXT_LANG_EN);
    assert(manager_row() == EXT_CHILD_ROWS);
    settings_default();
    for (unsigned lang = 0; lang < 4; ++lang) {
        ExtUiCtx *u = open_page(VIEW_ROOT, k_langs[lang].id);
        unsigned entry = manager_row();
        ok(entry, VIEW_PLUGINS);
        assert(u->row_count == 5);
        for (unsigned screen = 0; screen < 2; ++screen) {
            ok(1 + screen, screen ? VIEW_PLUGIN_EVF : VIEW_PLUGIN_LCD);
            assert(u->row_count == 6);
            for (unsigned row = 1; row < u->row_count; ++row) {
                const uint16_t *help = NULL;
                uint32_t bytes = 0;
                select_row(row);
                assert(v71nf_ext_menu_lookup_text(g_lang, EXT_ROW_HELP_ID, &help, &bytes));
                assert(help && *help && bytes && g_text[row][0] && g_gray[row]);
            }
            ok(1, u->view);
            assert(!zp_store_get(&store)); /* storage not ready */
            if (screen) back(VIEW_PLUGINS);
            else ok(0, VIEW_PLUGINS);
        }
        back(plugin_parent());
        assert(abs_row(u->page) == entry);
        if (plugin_parent() == VIEW_DIAG) {
            back(VIEW_ROOT);
            assert(abs_row(u->page) == EXT_CHILD_ROWS - 1u);
        }
    }
}

static void reboot(const ZpStorage *io, unsigned effective) {
    zp_store_detach(&store);
    assert(!zp_store_get(&store) && !zp_store_effective(&store));
    memset(&store, 0, sizeof store);
    zp_store_load(&store, io);
    assert(zp_store_get(&store) & ZP_READY);
    assert(zp_store_effective(&store) == effective);
    open_page(VIEW_ROOT, EXT_LANG_EN);
    ok(manager_row(), VIEW_PLUGINS);
}

static void save(unsigned row, const ZpStorage *io, int success) {
    Card *c = io->ctx;
    unsigned writes = c->writes, reads = c->reads;
    unsigned generation = store.generation, slot = store.slot;
    unsigned view = ui_ctx_get(0)->view;
    ok(row, view);
    assert(c->writes == writes && c->reads == reads); /* GUI only queues */
    uint32_t pending = zp_store_get(&store);
    assert(pending & ZP_PENDING);
    row_text(row, u"Save settings: Saving");
    assert(g_gray[row] && g_gray[3]);
    ok(3, view);
    ok(row, view);
    assert(zp_store_get(&store) == pending);
    assert(!zp_store_action(&store, 0, ZP_RESTORE));
    assert(!zp_store_action(&store, 1, ZP_TOGGLE_BYPASS));
    assert(!zp_store_choose(&store, 0, 4));
    assert(zp_store_flush(&store, io) == success);
    assert(c->writes == writes + 1);
    assert(c->reads == reads + (c->fault == WRITE_ERROR ? 2 : 4));
    ext_menu_timer();
    uint32_t status = zp_store_get(&store);
    assert(!(status & ZP_PENDING) && !g_gray[row]);
    if (success) {
        assert((status & ZP_SAVED) && !(status & (ZP_ERROR | ZP_DIRTY)));
        assert(store.slot == c->last + 1);
        ZpSettings disk;
        assert(zp_settings_decode(&disk, c->data[c->last], c->length[c->last], UINT32_MAX));
        assert(disk.generation == store.generation);
        assert(disk.enabled[0] == zp_store_mask(status, 0));
        assert(disk.enabled[1] == zp_store_mask(status, 1));
        row_text(row, u"Save settings: Saved");
    } else {
        assert((status & ZP_ERROR) && (status & ZP_DIRTY));
        assert(store.generation == generation && store.slot == slot);
        row_text(row, u"Save settings: Retry");
    }
}

static void persistence(void) {
    Card card = {0};
    ZpStorage io = {&card, card_read, card_write};
    reboot(&io, 0);
    assert(!store.slot && !store.generation && !card.writes);
    row_text(1, u"Monitor: Default");
    ok(1, VIEW_PLUGIN_LCD);
    row_text(1, u"Choose UI: Default");
    ok(1, VIEW_PICK_LCD);
    assert(ui_ctx_get(0)->row_count == 5);
    row_text(1, u"UI: Default *");
    ok(2, VIEW_PICK_LCD);
    row_text(2, u"UI: H22 *");
    back(VIEW_PLUGIN_LCD);
    row_text(1, u"Choose UI: H22");
    ok(2, VIEW_PLUGIN_LCD);
    ok(3, VIEW_PLUGIN_LCD);
    row_text(5, u"Save settings: Unsaved");
    back(VIEW_PLUGINS);
    row_text(1, u"Monitor: H22 +2");
    ok(2, VIEW_PLUGIN_EVF);
    ok(3, VIEW_PLUGIN_EVF);
    assert(zp_store_effective(&store) == 0x407);
    (void)zp_store_flush(&store, &io);
    assert(!card.writes);
    save(5, &io, 1);
    ok(1, VIEW_PICK_EVF);
    ok(2, VIEW_PICK_EVF); /* an unsaved edit must not survive */
    assert(zp_store_effective(&store) == 0x507);
    reboot(&io, 0x407);
    row_text(2, u"Viewfinder: Default +1");
    ok(4, VIEW_PLUGINS); /* already saved */
    assert(!zp_store_flush(&store, &io) && card.writes == 1);
    ok(3, VIEW_PLUGINS);
    assert(!zp_store_effective(&store));
    card.fault = WRITE_ERROR;
    save(4, &io, 0);
    card.fault = TORN;
    save(4, &io, 0);
    ZpStore fresh = {0};
    zp_store_load(&fresh, &io);
    assert(zp_store_effective(&fresh) == 0x407 && fresh.generation == 1);
    card.fault = GOOD;
    save(4, &io, 1);
    reboot(&io, 0);
    assert(store.generation == 2 && (zp_store_get(&store) & ZP_MENU_BYPASS));
    row_text(1, u"Monitor: H22 +2");
    row_text(2, u"Viewfinder: Default +1");
    ok(3, VIEW_PLUGINS);
    assert(zp_store_effective(&store) == 0x407);
    ok(1, VIEW_PLUGIN_LCD);
    ok(4, VIEW_PLUGIN_LCD);
    assert(zp_store_effective(&store) == 0x400);
    card.fault = STALE;
    save(5, &io, 0);
    card.fault = GOOD;
    save(5, &io, 1);
    reboot(&io, 0x400);
    assert(store.generation == 3);
    ok(2, VIEW_PLUGIN_EVF);
    ok(4, VIEW_PLUGIN_EVF);
    assert(!zp_store_effective(&store));
    ok(5, VIEW_PLUGIN_EVF);
    unsigned writes = card.writes;
    zp_store_detach(&store);
    (void)zp_store_flush(&store, &io);
    assert(!zp_store_get(&store) && card.writes == writes);
    reboot(&io, 0x400);
    card.length[store.slot - 1]++; /* trailing byte invalidates latest slot */
    reboot(&io, 0);
    assert((zp_store_get(&store) & ZP_MENU_BYPASS) && store.generation == 2);
}

/* The write might have succeeded even though readback failed. Returning
 * to the previous selection still needs a verified write in that case. */
static void uncertain_write(void) {
    Card card = {0};
    ZpStorage io = {&card, card_read, card_write};
    reboot(&io, 0);
    ok(1, VIEW_PLUGIN_LCD);
    ok(1, VIEW_PICK_LCD);
    ok(2, VIEW_PICK_LCD);
    back(VIEW_PLUGIN_LCD);
    save(5, &io, 1);
    back(VIEW_PLUGINS);
    ok(3, VIEW_PLUGINS);
    card.fault = READ_ERROR;
    save(4, &io, 0);
    card.fault = GOOD;
    card.hidden = 0;
    ZpStore fresh = {0};
    zp_store_load(&fresh, &io);
    assert(zp_store_get(&fresh) & ZP_MENU_BYPASS);
    ok(3, VIEW_PLUGINS);
    assert(zp_store_effective(&store) == 1);
    assert((zp_store_get(&store) & (ZP_ERROR | ZP_DIRTY)) == (ZP_ERROR | ZP_DIRTY));
    row_text(4, u"Save settings: Retry");
    save(4, &io, 1);
    reboot(&io, 1);
    assert(store.generation == 3);
    assert(!(zp_store_get(&store) & ZP_MENU_BYPASS));
}

static void independent_pages(void) {
    Card card = {0};
    ZpStorage io = {&card, card_read, card_write};
    reboot(&io, 0);
    ok(1, VIEW_PLUGIN_LCD);
    ok(2, VIEW_PLUGIN_LCD);
    ok(1, VIEW_PICK_LCD);
    ok(2, VIEW_PICK_LCD);
    ok(3, VIEW_PICK_LCD);
    row_text(2, u"UI: H22");
    row_text(3, u"UI: Slate *");
    back(VIEW_PLUGIN_LCD);
    back(VIEW_PLUGINS);
    row_text(1, u"Monitor: Slate +1");
    ok(2, VIEW_PLUGIN_EVF);
    ok(3, VIEW_PLUGIN_EVF);
    ok(1, VIEW_PICK_EVF);
    ok(4, VIEW_PICK_EVF);
    row_text(4, u"UI: Large *");
    back(VIEW_PLUGIN_EVF);
    save(5, &io, 1);
    reboot(&io, 0xec0a);
    row_text(2, u"Viewfinder: Large +1");
    assert(zp_store_mask(zp_store_get(&store), 1) == (ZP_BIT(32) | 4));
    ok(1, VIEW_PLUGIN_LCD);
    ok(1, VIEW_PICK_LCD);
    ok(1, VIEW_PICK_LCD); /* Native pages preserve independent row and overlay choices. */
    assert(zp_store_effective(&store) == 0xec02);
    back(VIEW_PLUGIN_LCD);
    ok(4, VIEW_PLUGIN_LCD); /* Restore this display clears its add-ons too. */
    assert(zp_store_effective(&store) == 0xec00);
    save(5, &io, 1);
    reboot(&io, 0xec00);
}

static void catalog_changes(void) {
    Card card = {0};
    ZpStorage io = {&card, card_read, card_write};
    ZpRegistry original = registry;
    ZpRegistration reordered[] = {fixtures[4], fixtures[3], fixtures[0]};
    seed(&card, 0, (ZpSettings){{ZP_BIT(32) | 2, ZP_BIT(4)}, 0, 7});
    registry.table = reordered;
    registry.count = 3;
    reboot(&io, 0x08ea);
    row_text(1, u"Monitor: Large +1");
    ok(1, VIEW_PLUGIN_LCD);
    ok(1, VIEW_PICK_LCD);
    row_text(2, u"UI: Large *"); /* same ID, formerly row 4 */

    registry.table = reordered + 1;
    registry.count = 2;
    registry.available &= ~ZP_BIT(32);
    registry.menus &= ~ZP_BIT(32);
    reboot(&io, 0x08ea);
    row_text(1, u"Monitor: Default +1");
    assert((zp_store_mask(zp_store_effective(&store), 0) & registry.available) == 2);
    ok(1, VIEW_PLUGIN_LCD);
    ok(1, VIEW_PICK_LCD);
    row_text(1, u"UI: Default *");
    back(VIEW_PLUGIN_LCD);
    back(VIEW_PLUGINS);
    ok(2, VIEW_PLUGIN_EVF);
    ok(3, VIEW_PLUGIN_EVF);
    save(5, &io, 1); /* editing the other screen must not erase the missing ID */
    registry = original;
    reboot(&io, 0x0cea);
    row_text(1, u"Monitor: Large +1");
    registry.count = 4;
    registry.available &= ~ZP_BIT(32);
    registry.menus &= ~ZP_BIT(32);
    reboot(&io, 0x0cea);
    ok(1, VIEW_PLUGIN_LCD);
    ok(1, VIEW_PICK_LCD);
    ok(2, VIEW_PICK_LCD);
    row_text(2, u"UI: H22 *");
    assert(zp_store_effective(&store) == 0x0c03);
    registry = original;
}

static void paging(void) {
    Card card = {0};
    ZpStorage io = {&card, card_read, card_write};
    ZpRegistry original = registry;
    ZpRegistration catalog[30];
    for (unsigned i = 0; i < 30; ++i) {
        catalog[i] = (ZpRegistration){.id=i ? i + 3 : 1, .scope=ZP_PAGE, .name=u"Test"};
    }
    catalog[0].name = u"First";
    catalog[12].name = u"Middle";
    catalog[29].name = u"Last";
    registry.table = catalog;
    registry.count = 30;
    registry.available = UINT32_MAX;
    registry.menus = UINT32_MAX & ~ZP_BIT(3);
    reboot(&io, 0);
    ok(1, VIEW_PLUGIN_LCD);
    ok(1, VIEW_PICK_LCD);
    ExtUiCtx *u = ui_ctx_get(0);
    assert(u->row_count == EXT_CHILD_ROWS);
    row_text(2, u"More UIs");
    row_text(3, u"UI: First");
    ok(2, VIEW_PICK_LCD);
    assert(u->row_count == EXT_CHILD_ROWS);
    row_text(3, u"UI: Middle");
    ok(2, VIEW_PICK_LCD);
    assert(u->row_count == 9);
    ok(8, VIEW_PICK_LCD);
    row_text(8, u"UI: Last *");
    assert(zp_store_id(zp_store_get(&store), 0) == 32 && !store.page_offset[1]);
    ok(2, VIEW_PICK_LCD);
    assert(u->row_count == EXT_CHILD_ROWS && !store.page_offset[0]);
    row_text(3, u"UI: First");
    back(VIEW_PLUGIN_LCD);
    back(VIEW_PLUGINS);
    row_text(1, u"Monitor: Last");
    ok(2, VIEW_PLUGIN_EVF);
    ok(1, VIEW_PICK_EVF);
    ok(2, VIEW_PICK_EVF);
    ok(3, VIEW_PICK_EVF);
    assert(!store.page_offset[0] && zp_store_id(zp_store_get(&store), 1) == 15);
    back(VIEW_PLUGIN_EVF);
    save(5, &io, 1);
    reboot(&io, ((15u - 3u) << 11) | ((32u - 3u) << 3));
    row_text(1, u"Monitor: Last");
    row_text(2, u"Viewfinder: Middle");
    registry = original;
}

static void generation_recovery(void) {
    for (unsigned hidden = 1; hidden <= 3; hidden += 2) {
        Card card = {.hidden = hidden};
        ZpStorage io = {&card, card_read, card_write};
        seed(&card, 0, (ZpSettings){{1,2}, 0, 999});
        seed(&card, 1, (ZpSettings){{0,0}, 0, 998});
        reboot(&io, 0); /* startup missed either the newest slot or both */
        card.hidden = 0;
        ok(3, VIEW_PLUGINS);
        save(4, &io, 1);
        assert(card.last == 1 && store.generation == 1000);
        reboot(&io, 0);
        assert(store.slot == 2 && (zp_store_get(&store) & ZP_MENU_BYPASS));
        ok(3, VIEW_PLUGINS);
        card.fault = NEWER;
        save(4, &io, 0); /* exact readback, but a different slot wins at boot */
        card.fault = GOOD;
        save(4, &io, 1);
        assert(store.generation == 1003);
    }
    Card card = {0};
    ZpStorage io = {&card, card_read, card_write};
    seed(&card, 1, (ZpSettings){{ZP_BIT(32) | 7, ZP_BIT(4)}, 0, UINT32_MAX});
    reboot(&io, 0x806); /* two page IDs leave only the native page and both add-ons */
    ok(3, VIEW_PLUGINS);
    save(4, &io, 1);
    assert(!store.generation && store.slot == 1);
    reboot(&io, 0);
    assert(!store.generation && (zp_store_get(&store) & ZP_MENU_BYPASS));
}

static void all_ids(void) {
    Card card = {0};
    ZpStorage io = {&card, card_read, card_write};
    reboot(&io, 0);
    assert(!zp_store_action(&store, 0, 1));
    assert(!zp_store_choose(&store, 0, 2) && !zp_store_choose(&store, 0, 3));
    assert(!zp_store_choose(&store, 2, 1) && !zp_store_choose(&store, 0, 33));
    assert(!zp_store_id(0x707, 2) && !zp_store_mask(0x707, 2));
    assert(!zp_store_id(0x09, 0) && !zp_store_id(0xf8, 0));
    assert(zp_store_action(&store, 0, 2) && zp_store_action(&store, 1, 3));
    for (unsigned i = 0; i <= 30; ++i) {
        unsigned lcd = i < 2 ? i : i + 2;
        assert(zp_store_choose(&store, 0, lcd));
        for (unsigned j = 0; j <= 30; ++j) {
            unsigned evf = j < 2 ? j : j + 2;
            assert(zp_store_choose(&store, 1, evf));
            uint32_t v = zp_store_get(&store);
            assert(zp_store_id(v, 0) == lcd && zp_store_id(v, 1) == evf);
            assert(zp_store_mask(v, 0) == (lcd ? ZP_BIT(lcd) | 2 : 2));
            assert(zp_store_mask(v, 1) == (evf ? ZP_BIT(evf) | 4 : 4));
            assert(zp_store_action(&store, 0, ZP_SAVE));
            assert(zp_store_flush(&store, &io));
            zp_store_load(&store, &io);
            assert(zp_store_effective(&store) == (v & 0xffff));
        }
    }
}

int main(void) {
    navigation();
    persistence();
    uncertain_write();
    independent_pages();
    paging();
    catalog_changes();
    generation_recovery();
    all_ids();
    free((void *)z8_nf_host_ctrl.ext_ui_ctx);
    puts("plugin menu: 961 UI pairs, navigation, readback, recovery and reboot OK");
    return 0;
}
