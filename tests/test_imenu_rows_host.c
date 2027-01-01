/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise both passes and every transition using bounded mock C3.11 arrays. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IMENU_HOST_TEST
static uintptr_t address(uintptr_t a);
static void *function(uintptr_t a);
#define ADDRESS(a) address(a)
#define FN(a, result, ...) ((result (*)(__VA_ARGS__))function(a))
#include "../modules/imenu-rows/grid.c"

static Page factory, *grid = &factory;
static Row factory_rows[12];
static Label factory_labels[9];
static Bounds factory_bounds;
static Rect regions[3][12];
static View original, *current = &original;
static Block groups[15];
static Tile widgets[12];
static Entry items[12];
static uint32_t mode, slot, page_id = 0x05d70005, orientation, system_state;

uint32_t z8_system_state(void)
{
    return system_state;
}
static uint32_t actions[12], draws, refreshes;
static uint16_t disabled[12];
static uint64_t children[12][32];
static void *root;

static Page edit_factory[2], *edit_desc[2] = {&edit_factory[0], &edit_factory[1]};
static Label edit_labels[2][42];
static Info info[FUNCTIONS];
static uint32_t mapping[2][55][2];
static uint16_t cursor;
static unsigned bank;
static uint64_t pick_page[2][12];
static Action template_actions[2][15];
static const Action *pick_actions[2][55];
static Row pick_rows[2][55];
static Page pick_factory[2];
static Settings files[2];
static unsigned reads, writes, fail;
uint32_t ext_crc32_ieee(const uint8_t *p, uint32_t n)
{
    uint32_t crc = ~0u;
    while (n--) {
        crc ^= *p++;
        for (unsigned j = 0; j < 8; j++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}
uint32_t z8_file_read(const char *name, void *to, uint32_t n)
{
    assert(n == sizeof(Settings));
    reads++;
    memcpy(to, &files[name[6] - '0'], n);
    return n;
}
int z8_file_write(const char *name, const void *from, uint32_t n)
{
    assert(n == sizeof(Settings));
    if (fail)
        return 0;
    memcpy(&files[name[6] - '0'], from, n);
    writes++;
    return 1;
}
static uint32_t setting(uint32_t key)
{
    return key == 0x02001613 ? bank : 99;
}
static uintptr_t address(uintptr_t a)
{
    switch (a) {
    case 0xa028ffab0:
        return (uintptr_t)&edit_desc[0];
    case 0xa02900890:
        return (uintptr_t)&edit_desc[1];
    case 0xa028b9e70:
        return (uintptr_t)&edit_factory[0];
    case 0xa028baa00:
        return (uintptr_t)&edit_factory[1];
    case 0x43aa89a8:
        return (uintptr_t)edit_labels[0];
    case 0x43ab1298:
        return (uintptr_t)edit_labels[1];
    case 0x42b0b600:
        return (uintptr_t)info;
    case 0x42b02ae0:
        return (uintptr_t)mapping[0];
    case 0x42b02cc8:
        return (uintptr_t)mapping[1];
    case 0xa032fa108:
        return (uintptr_t)&cursor;
    case 0xa028ffac0:
        return (uintptr_t)pick_page[0];
    case 0xa029008a0:
        return (uintptr_t)pick_page[1];
    case 0xa02917e10:
        return (uintptr_t)&grid;
    case 0xa028b02f0:
        return (uintptr_t)&factory;
    case 0x43a2c810:
        return (uintptr_t)factory_rows;
    case 0x43a2c5ac:
        return (uintptr_t)factory_labels;
    case 0x43ed3b78:
        return (uintptr_t)&factory_bounds;
    case 0x43ed0d60:
        return (uintptr_t)regions[0];
    case 0x43ed0dc0:
        return (uintptr_t)regions[1];
    case 0x43ed0e20:
        return (uintptr_t)regions[2];
    case 0xa032f80d0:
        return (uintptr_t)&current;
    case 0xa032f8098:
        return (uintptr_t)&root;
    case 0xa032f82a4:
        return (uintptr_t)&mode;
    case 0xa032f84ac:
        return (uintptr_t)disabled;
    case 0xa032f84e0:
        return (uintptr_t)actions;
    case 0xa034126d8:
        return (uintptr_t)children;
    default:
        abort();
    }
}

static uint32_t *top(void)
{
    return &page_id;
}
static uint32_t focus(void)
{
    return slot;
}
static uint32_t count(void)
{
    return 12;
}
static uint32_t layout(void)
{
    return orientation;
}
static uint32_t limit(uint32_t group)
{
    return group ? 3 : 24;
}
static unsigned found_id;
static void *find(uint32_t id, void *parent)
{
    if (page_id == F1 || page_id == G1) {
        assert(id - BG < 12 || id - ICON < 12 || id == 0xa59);
        return NULL;
    }
    found_id = id;
    assert((id - FIRST < 12 || id - EXTRA < 12) && parent == root);
    return NULL;
}
static void assign(uint32_t m)
{
    assert(m == mode);
    for (unsigned i = 0; i < 12; i++)
        actions[i] = 1000 + i;
}
static void flag(uint32_t i)
{
    assert(i < 12);
    disabled[i] = 1;
}
static void values(uint32_t m)
{
    assert(m == mode);
}
static void select_tile(uint32_t group, uint32_t i, uint32_t sub, uint32_t opt)
{
    assert(!group && !sub && !opt && i < 12);
    slot = i;
}
static void draw(void)
{
    draws++;
    unsigned n = count();
    assert(n == 12);
    for (unsigned i = 0; i < n; i++) {
        uint32_t id = (current != &original ? EXTRA : FIRST) + i;
        assert(grid->rows[i][6] == id && current->blocks[i + 1].entry->tile->id == id);
        assert(z8_imenu_overlay(i) == (current != &original));
        children[i][0] = id;
    }
}
static void refresh(void)
{
    refreshes++;
    for (unsigned i = 0; i < 12; i++) {
        uint32_t id = active ? EXTRA + i : FIRST + i;
        assert(children[i][0] == id && current->blocks[i + 1].entry->tile->id == id);
    }
}
static void hit(uint32_t *widget, Hit *out)
{
    out->type = 9;
}
static void paint_stock(uint16_t *at, uint32_t i, void *pg)
{
    assert(*at <= 12 && i < 12 && pg == &page_id);
}
static void redraw(void *pg)
{
    assert(pg == &page_id);
}
static void sound(uintptr_t addr, unsigned a, unsigned b)
{
    assert(addr == 0x403efe74 && a == 3 && b == 7);
}
static void *function(uintptr_t a)
{
    switch (a) {
    case 0x40523d50:
        return paint_stock;
    case 0x40523e18:
    case 0x403db750:
        return redraw;
    case 0x403efed8:
        return sound;
    case 0x403ec398:
        return setting;
    case 0x403dbdb4:
        return top;
    case 0x404d9bf8:
        return focus;
    case 0x404d9ccc:
        return count;
    case 0x40398570:
        return layout;
    case 0x404d9d70:
        return limit;
    case 0x4039e810:
        return find;
    case 0x404d89dc:
        return assign;
    case 0x404d8b10:
    case 0x404d8cfc:
        return flag;
    case 0x404d8d58:
        return values;
    case 0x404c6c9c:
        return select_tile;
    case 0x404d29ac:
        return draw;
    case 0x404c9b50:
        return refresh;
    case 0x404cb9a0:
        return hit;
    default:
        abort();
    }
}

static void setup(void)
{
    for (unsigned m = 0; m < 2; m++) {
        edit_factory[m].labels = edit_labels[m];
        for (unsigned i = 0; i < 55; i++)
            pick_actions[m][i] = template_actions[m];
        template_actions[m][14][0] = 0x3bb;
        template_actions[m][5][3] = template_actions[m][8][3] = template_actions[m][10][3] = (m ? G1 : F1) >> 16;
        pick_factory[m] =
            (Page){.rows = pick_rows[m], .actions = (uintptr_t)pick_actions[m], .count = m ? 40 : 55};
        *picker_slot(picker_page(m)) = &pick_factory[m];
        edit_factory[m].count = 1;
        for (unsigned i = 0; i < 39; i++) {
            mapping[m][i][0] = i;
            mapping[m][i][1] = 100 * m + 80 + i;
            info[i].value = i;
            info[i].item[m] = 200 + 50 * m + i;
        }
        for (unsigned i = 0; i < 12; i++) {
            unsigned x = i % 6 * 120, y = 196 + i / 6 * 72;
            edit_labels[m][14 + i][6] = (y << 16) + x;
            edit_labels[m][14 + i][7] = ((y + 68) << 16) + x + 116;
        }
    }
    factory.count = factory.total = factory_bounds.count = 12;
    factory.top = 280;
    factory.bounds = &factory_bounds;
    factory.labels = factory_labels;
    factory.rows = factory_rows;
    original.blocks = groups;
    original.count = 15;
    for (unsigned i = 0; i < 3; i++)
        factory_bounds.boxes[i] = regions[i];
    for (unsigned i = 0; i < 12; i++) {
        groups[i + 1] = (Block){&items[i], 1};
        items[i].tile = &widgets[i];
        factory_rows[i][6] = widgets[i].id = FIRST + i;
        unsigned y = 284 + i / 6 * 72;
        regions[0][i] = (Rect){4, y, 117, y + 66};
        factory_rows[i][8] = y << 16;
    }
    imenu_tick();
    assert(grid == &factory);
    system_state = Z8_SYSTEM_STOCK;
    imenu_tick();
    assert(grid == &factory);
    system_state = Z8_SYSTEM_READY;
    page_id = SHOOTING_PAGE;
    imenu_tick();
    assert(grid == &factory);
    page_id = 0x05d70005;
    factory_rows[11][6] = 0;
    imenu_tick();
    assert(grid == &factory);
    factory_rows[11][6] = FIRST + 11;
    template_actions[1][14][0] = 0;
    imenu_tick();
    assert(grid == &factory && edit_desc[0] == &edit_factory[0]);
    template_actions[1][14][0] = 0x3bb;
    imenu_tick();
    imenu_tick();
    page_id = SHOOTING_PAGE;
    assert(grid != &factory && grid->count == 24 && grid->total == 24 && grid->bounds->count == 24 &&
           grid->top == 136);
    for (unsigned i = 0; i < 24; i++) {
        int y = 140 + i / 6 * 72;
        assert(grid->rows[i][8] == (unsigned)y << 16 && grid->bounds->boxes[0][i].y == y &&
               grid->bounds->boxes[0][i].b == y + 66);
    }
    assert(factory.top == 280 && regions[0][0].y == 284 && factory_rows[0][8] == 284u << 16);
}
static uint32_t stock_move(uint32_t dir)
{
    if (dir >= 4 || page_id != SHOOTING_PAGE)
        return 42;
    if (dir == 0 && slot >= 6)
        slot -= 6;
    if (dir == 1 && slot < 6)
        slot += 6;
    if (dir == 2)
        slot = (slot + 1) % 12;
    if (dir == 3)
        slot = (slot + 11) % 12;
    return 1;
}
static void check(unsigned target)
{
    assert(slot == target % 12 && active == (target >= 12 ? mode : 0));
    imenu_pressed_widget(FIRST + slot, root);
    assert(found_id == (active ? EXTRA : FIRST) + slot);
    imenu_refresh();
    assert(current == &original && grid->rows == rows);
    for (unsigned i = 0; i < 12; i++) {
        int more = target >= 12;
        assert(children[i][0] == FIRST + i && z8_imenu_overlay(i) == more);
        assert(actions[i] == (more ? action_for(mode == MOVIE, get_value(0, mode == MOVIE, i)) : 1000 + i));
    }
}
static void exercise(uint32_t m)
{
    mode = original.mode = m;
    slot = 0;
    draws = refreshes = 0;
    imenu_assign(mode);
    imenu_draw();
    assert(draws == 2 && imenu_limit(0) == 12 && imenu_limit(1) == 3);
    check(0);
    for (unsigned i = 0; i < 24; i++) {
        uint32_t id = i < 12 ? FIRST + i : EXTRA + i - 12;
        unsigned expected[] = {i < 6 ? i : i - 6, i < 18 ? i + 6 : i, (i + 1) % 24, (i + 23) % 24};
        for (unsigned dir = 0; dir < 4; dir++) {
            Hit h = {9, 99, 99};
            if (i >= 12) {
                imenu_hit(&id, &h);
                assert(!h.type && !h.group && h.index == i - 12);
            }
            imenu_touch(&id, &h);
            assert(!h.type && !h.group && h.index == i % 12);
            slot = h.index;
            check(i);
            assert(imenu_move(dir, stock_move) == 1);
            check(expected[dir]);
        }
    }
    assert(refreshes == 193 && imenu_move(4, stock_move) == 42);
    imenu_assign(mode);
    imenu_draw();
    check(22);
    page_id = 0x061f0005;
    orientation = 4;
    imenu_assign(mode);
    imenu_draw();
    assert(!active && !z8_imenu_overlay(0) && draws == 5 && imenu_limit(0) == 24);
    assert(imenu_move(1, stock_move) == 42);
    Hit h = {0};
    uint32_t id = EXTRA;
    imenu_touch(&id, &h);
    assert(h.type == 9);
    orientation = 0;
    page_id = SHOOTING_PAGE;
}

/* Test logical rows and the actual callback entries used by the picker.
 * The selector has a scroll offset of one and a row offset of one. */
static void exercise_editor(unsigned m)
{
    page_id = m ? G1 : F1;
    cursor = 0;
    unsigned key = m ? 0x1777 : 0x1739;
    assert(imenu_pick_read(key) == 99 && !z8_imenu_editing());
    assert(edit_desc[m] == &editors[m] && edit_desc[m]->labels == artwork[m]);
    for (unsigned i = 0; i < TOTAL; i++) {
        uint16_t event[16] = {0};
        event[6] = 0x101;
        event[11] = i % 6 * 120 + 40;
        event[12] = 124 + i / 6 * 72 + 30;
        imenu_editor_touch((uint8_t *)event, &cursor, &page_id);
        assert(editor_index(m) == i && cursor < 12);
        int deltas[] = {-6, 6, -1, 1};
        unsigned expected[] = {i < 6 ? i : i - 6, i < 18 ? i + 6 : i, (i + 23) % 24, (i + 1) % 24};
        for (unsigned d = 0; d < 4; d++) {
            imenu_editor_move(&cursor, (uint16_t)deltas[d], d >= 2);
            assert(editor_index(m) == expected[d] && cursor < 12);
            imenu_editor_touch((uint8_t *)event, &cursor, &page_id);
            assert(editor_index(m) == i && cursor < 12);
        }
    }
    Action *events = template_actions[m];
    Row *opts = pick_rows[m];
    opts[2][6] = info[15].item[m];
    opts[3][6] = module_item(m);
    uint8_t *pg = picker_page(m);
    *(uint16_t *)(pg + 50) = 1;
    *(uint16_t *)(pg + 88) = 1;
    bank = 3;
    for (unsigned i = 0; i < SLOTS; i++) {
        editor_select(&page_id, SLOTS + i);
        unsigned before = get_value(0, m, i), other = get_value(3, !m, i);
        assert(imenu_pick_read(key + i) == before && z8_imenu_editing() == Z8_IMENU_NATIVE);
        assert(*picker_slot(pg) == &choices && !events[5][1]);
        const Action *const *ops = (const Action *const *)(uintptr_t)choices.actions;
        assert(ops[2][5][1] == ops[2][8][1] && ops[2][5][1] == ops[2][10][1]);
        ((int (*)(void *))(uintptr_t)ops[2][5][1])(NULL);
        assert(get_value(3, m, i) == 15 && get_value(0, m, i) == before && get_value(3, !m, i) == other);
        imenu_pick_close();
        assert(!z8_imenu_editing() && *picker_slot(pg) == &pick_factory[m]);
    }
    assert(imenu_pick_read(key + 11) == 15);
    *(uint16_t *)(pg + 88) = 2;
    choose(NULL);
    imenu_pick_close();
    assert(imenu_pick_read(key + 11) == NONE && z8_imenu_editing() == Z8_IMENU_MODULE);
    imenu_pick_close();
    assert(get_value(3, m, 11) == MODULE_VALUE);
    editor_select(&page_id, 11);
    assert(imenu_pick_read(key + 11) == 99 && *picker_slot(pg) == &pick_factory[m]);
    assert(!writes);
    *picker_slot(pg) = NULL;
    bank = 0;
}
static void persistence(void)
{
    fail = 1;
    settings_tick();
    assert(!writes && dirty);
    fail = 0;
    settings_tick();
    assert(writes == 1 && generation == 1 && !dirty);
    put_value(3, 0, 0, 8);
    settings_tick();
    assert(writes == 2 && generation == 2 && !dirty);
    loaded = 0;
    settings_tick();
    assert(get_value(3, 0, 0) == 8 && get_value(3, 1, 11) == MODULE_VALUE);
    files[latest].crc ^= 1;
    loaded = 0;
    settings_tick();
    assert(generation == 1 && get_value(3, 0, 0) == 15 && get_value(3, 1, 11) == MODULE_VALUE);
    Settings *bad = &files[latest];
    bad->values[3][0][0] = 201;
    bad->crc = 0;
    bad->crc = ext_crc32_ieee((const uint8_t *)bad, sizeof(*bad));
    loaded = 0;
    settings_tick();
    assert(get_value(3, 0, 0) == 7 && get_value(3, 1, 0) == 11 && writes == 2);
}
#include "imenu_nand_host.h"

int main(void)
{
    imenu_nand_tick();
    assert(!body_store);
    imenu_bind_storage();
    setup();
    exercise(PHOTO);
    exercise(MOVIE);
    exercise_editor(0);
    exercise_editor(1);
    persistence();
    put_value(3, 0, 0, 8);
    z8_nf_host_ctrl.card_change_seen++;
    imenu_tick();
    assert(!dirty && writes == 2 && get_value(3, 0, 0) == 7);
    test_body();
    puts("PASS: 24 tiles, f1/g1, all grid transitions, touch, portrait, bank isolation and card recovery");
}
