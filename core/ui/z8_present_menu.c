/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_present_menu.h"

int zp_menu_bind(ZpMenu *m, uint32_t generation, uint16_t page, const ExtSnapshot *snapshot,
                 const uint16_t *keys, unsigned key_count, uint16_t focus) {
    if (!m) return 0;
    m->view = (ZpView){0};
    const Z8UiPage *p = z8ui_page(page);
    if (!p || !snapshot || snapshot->safe_bypass || !generation || !keys || p->count != key_count) return 0;
    unsigned visible = 0;
    for (unsigned i = 0; i < key_count; ++i) {
        if (!keys[i]) return 0;
        for (unsigned j = 0; j < i; ++j) if (keys[i] == keys[j]) return 0;
        if (z8ui_state(&p->rows[i], snapshot) != Z8UI_HIDE) ++visible;
    }
    if (visible > EXT_CHILD_ROWS || visible != z8ui_layout(p, snapshot, m->shown)) return 0;
    for (unsigned i = 0; i < visible; ++i) {
        const Z8UiRow *r = &p->rows[m->shown[i]];
        uint16_t id = keys[m->shown[i]];
        uint16_t flags = 0;
        if (r->kind == Z8UI_KIND_LINK) flags |= ZP_LINK;
        if (r->kind == Z8UI_KIND_TOGGLE) flags |= ZP_SWITCH;
        if (r->kind == Z8UI_KIND_INFO || z8ui_state(r, snapshot) != Z8UI_SHOW) flags |= ZP_DISABLED;
        if (z8ui_checked(r, snapshot)) flags |= ZP_CHECKED;
        m->items[i] = (ZpItem){id, flags, id, r->size || r->value ? id : 0, 0};
    }
    m->view = (ZpView){.generation=generation, .page=page, .width=720, .height=480,
                       .count=visible, .items=m->items, .focus=focus};
    if (!zp_item(&m->view, focus)) m->view.focus = visible ? m->items[0].id : 0;
    return 1;
}

const Z8UiRow *zp_menu_row(const ZpMenu *m, uint16_t id) {
    const ZpItem *item = m ? zp_item(&m->view, id) : NULL;
    if (!item) return NULL;
    const Z8UiPage *page = z8ui_page(m->view.page);
    return &page->rows[m->shown[item - m->items]];
}

uint32_t zp_menu_press(const ZpMenu *m, uint32_t generation, ZpReply reply, ExtSnapshot *s) {
    if (!m || !s || s->safe_bypass || !generation || m->view.generation != generation || m->view.bypass ||
        reply.kind != ZP_ACTIVATE) return Z8UI_STAY;
    const Z8UiRow *r = zp_menu_row(m, reply.id);
    if (!r || (zp_item(&m->view, reply.id)->flags & ZP_DISABLED)) return Z8UI_STAY;
    return z8ui_press(r, s);
}
