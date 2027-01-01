/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Z8 C3.11 landscape shooting page. Only the page descriptor and hit
 * rectangles grow. The action, disabled-state and widget arrays in the
 * firmware have exactly 12 entries, immediately followed by other state.
 * Use two windows of twelve. Never pass indices 12..23 to ROM.
 * The background worker publishes the layout once. The remaining hooks run
 * synchronously on the GUI task.
 */
#include "z8_imenu.h"
#include "z8_features.h"
#include <stdint.h>
#include <stddef.h>

#ifndef IMENU_HOST_TEST
#define ADDRESS(addr) ((uintptr_t)(addr))
#define FN(addr, type, ...) ((type (*)(__VA_ARGS__))(uintptr_t)(addr))
#endif
#define MEM(type, addr) (*(type *)ADDRESS(addr))
#define SLOTS 12u
#define COLS 6u
#define TOTAL (2u * SLOTS)
#define STEP 144
#define PHOTO 79u
#define MOVIE 165u
#define SHOOTING_PAGE 0x05d80005u

typedef uint32_t Row[11];
typedef uint32_t Label[17];
typedef struct {
    int16_t x, y, r, b;
} Rect;
typedef struct {
    uint64_t count;
    const Rect *boxes[3];
} Bounds;
typedef struct {
    uint64_t flags;
    const Label *labels;
    const Row *rows;
    uint64_t actions;
    uint16_t count, left, top, right, bottom;
    uint8_t tail[22];
    const Bounds *bounds;
    uint64_t total;
} Page;
_Static_assert(sizeof(Page) == 80 && offsetof(Page, bounds) == 64, "C3.11 page layout");
typedef struct {
    uint32_t id, type;
    uintptr_t icons;
    uint64_t n;
    Rect *rect[4];
} Tile;
typedef struct {
    uintptr_t head;
    Tile *tile;
    uintptr_t other[3];
} Entry;
typedef struct {
    Entry *entry;
    uint64_t count;
} Block;
typedef struct {
    uint32_t mode, sub;
    Block *blocks;
    uint64_t count;
} View;
_Static_assert(sizeof(View) == 24 && sizeof(Block) == 16 && sizeof(Entry) == 40 && sizeof(Tile) == 56,
               "C3.11 widget layout");

static Page page;
static Label labels[9];
static Row rows[TOTAL];
static Bounds bounds;
static Rect boxes[3][TOTAL];
static Tile tiles[SLOTS];
static Entry entries[SLOTS];
static Block blocks[17];
static View view;
static uint64_t cache[SLOTS][32], added[SLOTS][32];
static View *source;
static Row drawing[TOTAL];

#define GRID_SLOT MEM(Page *, 0xa02917e10ull)
#define GRID __atomic_load_n(&GRID_SLOT, __ATOMIC_ACQUIRE)
#define VIEW MEM(View *, 0xa032f80d0ull)
#define MODE MEM(uint32_t, 0xa032f82a4ull)
#define MAP ((uint32_t *)ADDRESS(0xa032f84e0ull))
#define CACHE ((void *)ADDRESS(0xa034126d8ull))
#define FIRST 0x4899
#define EXTRA 0x5d80

static void copy(void *to, const void *from, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        ((uint8_t *)to)[i] = ((const uint8_t *)from)[i];
}

#include "assignments.h"
#include "editor.h"

static void grid_tick(void);
static void imenu_body_tick(ImenuStore store)
{
    body_store = store;
    grid_tick();
}

void imenu_bind_storage(void)
{
    z8_imenu_bind(imenu_valid, imenu_body_tick);
}

void imenu_tick(void)
{
    static uint32_t last_epoch;
    if (!body_store && z8_system_state() == Z8_SYSTEM_READY) {
        uint32_t epoch = z8_body_epoch();
        if (epoch != last_epoch) {
            last_epoch = epoch;
            loaded = latest = 0;
            __atomic_store_n(&dirty, 0, __ATOMIC_RELEASE);
        }
        grid_tick();
    }
}

/* Copy the ROM descriptors. Move the title and the first two rows up
 * two pitches, preserving the bottom toolbar and the two unused hit maps. */
static void grid_tick(void)
{
    if (!settings_tick())
        return;
    Page *s = GRID;
    if ((uintptr_t)s != ADDRESS(0xa028b02f0ull) || s->count != SLOTS || s->total != SLOTS ||
        (uintptr_t)s->rows != ADDRESS(0x43a2c810) || (uintptr_t)s->labels != ADDRESS(0x43a2c5ac) ||
        (uintptr_t)s->bounds != ADDRESS(0x43ed3b78) || s->bounds->count != SLOTS)
        return;
    for (unsigned j = 0; j < 3; j++)
        if ((uintptr_t)s->bounds->boxes[j] != ADDRESS(0x43ed0d60 + j * SLOTS * sizeof(Rect)))
            return;
    /* A very early press of i may have opened the factory page while
     * the card was being probed. Defer until that page has closed. */
    const uint32_t *top = FN(0x403dbdb4, uint32_t *, void)();
    if (!top || *top == SHOOTING_PAGE || is_editor(*top))
        return;
    copy(&page, s, sizeof(page));
    copy(labels, s->labels, sizeof(labels));
    labels[0][7] -= STEP << 16;
    labels[1][6] -= STEP << 16;
    for (unsigned j = 2; j < 7; j++) {
        labels[j][6] -= STEP << 16;
        labels[j][7] -= STEP << 16;
    }
    page.labels = labels;
    page.count = page.total = bounds.count = TOTAL;
    page.top -= STEP;
    for (unsigned j = 0; j < 3; j++)
        bounds.boxes[j] = boxes[j];
    for (unsigned i = 0; i < TOTAL; i++) {
        unsigned k = i < SLOTS ? i : i - SLOTS;
        if (s->rows[k][6] != FIRST + k)
            return;
        copy(rows[i], s->rows[k], sizeof(Row));
        for (unsigned j = 0; j < 3; j++)
            boxes[j][i] = s->bounds->boxes[j][k];
        if (i < SLOTS) {
            rows[i][8] -= STEP << 16;
            boxes[0][i].y -= STEP;
            boxes[0][i].b -= STEP;
        } else {
            rows[i][6] = EXTRA + i - SLOTS;
        }
    }
    /* Keep all 24 entries valid even during the second draw. */
    copy(drawing, rows + SLOTS, SLOTS * sizeof(Row));
    copy(drawing + SLOTS, rows, SLOTS * sizeof(Row));
    page.rows = rows;
    page.bounds = &bounds;
    /* The tick runs after the boot probe and is suppressed on SAFE.FLAG
     * and no-card boots. Readers see a complete old or new descriptor. */
    if (!install_editors())
        return;
    __atomic_store_n(&GRID_SLOT, &page, __ATOMIC_RELEASE);
}

static uint32_t active; /* mode owning the lower two rows, or zero */
#define FLAGS ((uint16_t *)ADDRESS(0xa032f84acull))
#define SLOT FN(0x404d9bf8, uint32_t, void)()
static int open_grid(void)
{
    uint32_t *pg = FN(0x403dbdb4, uint32_t *, void)();
    return pg && *pg == SHOOTING_PAGE && GRID == &page && (MODE == PHOTO || MODE == MOVIE);
}

static void assign_row(uint32_t mode, int more)
{
    if (!more) {
        FN(0x404d89dc, void, uint32_t)(mode);
        z8_imenu_set_overlay(0, 0);
        return;
    }
    unsigned bank = bank_now(), modules = 0;
    for (unsigned i = 0; i < SLOTS; i++) {
        unsigned value = get_value(bank, mode == MOVIE, i);
        if (value == MODULE_VALUE)
            modules |= 1u << i;
        MAP[i] = action_for(mode == MOVIE, value);
    }
    z8_imenu_set_overlay((1u << SLOTS) - 1, modules);
}

/* A submenu can change the bank or settings. Always ask the firmware
 * for the current twelve actions before applying the temporary row. */
void imenu_assign(uint32_t mode)
{
    if (!active || !open_grid() || mode != active || SLOT >= SLOTS)
        active = 0;
    if (active) {
        FN(0x404d89dc, void, uint32_t)(mode);
        assign_row(mode, 1);
    } else
        assign_row(mode, 0);
}

static void load_row(uint32_t mode, int more)
{
    assign_row(mode, more);
    for (unsigned i = 0; i < SLOTS; i++) {
        FLAGS[i] = 0;
        FN(0x404d8b10, void, uint32_t)(i);
        FN(0x404d8cfc, void, uint32_t)(i);
    }
    FN(0x404d8d58, void, uint32_t)(mode);
}

static int valid_view(View *v, uint32_t mode)
{
    if (!v || !v->blocks || (mode != PHOTO && mode != MOVIE) || v->mode != mode || v->count < 13 ||
        v->count > 17 || FN(0x40398570, uint32_t, void)() == 4 || GRID != &page ||
        FN(0x404d9ccc, uint32_t, void)() != SLOTS)
        return 0;
    for (unsigned i = 1; i <= SLOTS; i++)
        if (v->blocks[i].count != 1 || !v->blocks[i].entry || !v->blocks[i].entry->tile ||
            v->blocks[i].entry->tile->id != FIRST + i - 1)
            return 0;
    return 1;
}

/* Build the twelve assigned tiles, then twelve more with distinct widget
 * IDs. Save both sets of child pointers for later stock redraws. */
void imenu_draw(void)
{
    View *v = VIEW;
    uint32_t mode = MODE;
    source = 0;
    for (unsigned i = 0; i < SLOTS; i++)
        z8_imenu_set_video_icon(i, 0);
    if (!valid_view(v, mode)) {
        if (active)
            assign_row(mode, 0);
        active = 0;
        FN(0x404d29ac, void, void)();
        return;
    }
    if (active) {
        if (active != mode || SLOT >= SLOTS)
            active = 0;
        load_row(mode, 0);
    }
    copy(&view, v, sizeof(view));
    copy(blocks, v->blocks, v->count * sizeof(Block));
    view.blocks = blocks;
    for (unsigned i = 0; i < SLOTS; i++) {
        copy(&entries[i], blocks[1 + i].entry, sizeof(Entry));
        copy(&tiles[i], entries[i].tile, sizeof(Tile));
        tiles[i].id = EXTRA + i;
        tiles[i].rect[0] = tiles[i].rect[1] = &boxes[0][SLOTS + i];
        entries[i].tile = &tiles[i];
        blocks[1 + i].entry = &entries[i];
    }
    FN(0x404d29ac, void, void)();
    copy(cache, CACHE, sizeof(cache));
    load_row(mode, 1);
    VIEW = &view;
    page.rows = drawing;
    FN(0x404d29ac, void, void)();
    page.rows = rows;
    VIEW = v;
    copy(added, CACHE, sizeof(added));
    if (mode == MOVIE)
        for (unsigned i = 0; i < SLOTS; i++)
            if (z8_imenu_overlay(i) == Z8_IMENU_MODULE)
                z8_imenu_set_video_icon(i, added[i][1]);
    copy(CACHE, cache, sizeof(cache));
    source = v;
    if (!active)
        load_row(mode, 0);
}

static int on_grid(void)
{
    return source && VIEW == source && source->mode == MODE && open_grid();
}

/* The native refresh looks up both the current and the previous tile
 * in one view. select_row clears focus across views before the switch. */
void imenu_refresh(void)
{
    if (!active || active != MODE || SLOT >= SLOTS || !on_grid()) {
        FN(0x404c9b50, void, void)();
        return;
    }
    copy(cache, CACHE, sizeof(cache));
    copy(CACHE, added, sizeof(added));
    VIEW = &view;
    FN(0x404c9b50, void, void)();
    VIEW = source;
    copy(CACHE, cache, sizeof(cache));
}

/* Confirmation has its own pressed state, separate from focus. Nikon
 * resolves the native tile ID again when applying and clearing it. */
void *imenu_pressed_widget(uint32_t id, void *parent)
{
    if (id - FIRST < SLOTS && active && active == MODE && on_grid())
        id = EXTRA + (id - FIRST);
    return FN(0x4039e810, void *, uint32_t, void *)(id, parent);
}

static void highlight(unsigned id, unsigned on)
{
    void *w = FN(0x4039e810, void *, uint32_t, void *)(id, MEM(void *, 0xa032f8098ull));
    if (w)
        FN(0x403f6234, void, void *, uint32_t)(w, on);
}

void imenu_focus(void)
{
    if (active && active == MODE && SLOT < SLOTS && on_grid()) {
        highlight(EXTRA + SLOT, 1);
    } else
        FN(0x404d2f1c, void, void)();
}

static void select_row(uint32_t more)
{
    uint32_t mode = MODE;
    if (!!active != !!more) {
        if (SLOT < SLOTS)
            highlight((active ? EXTRA : FIRST) + SLOT, 0);
        active = more ? mode : 0;
        load_row(mode, more);
    }
}

uint32_t imenu_limit(uint32_t group)
{
    uint32_t n = FN(0x404d9d70, uint32_t, uint32_t)(group);
    return !group && n == TOTAL && on_grid() ? SLOTS : n;
}

/* Up/down move a row. Left/right wrap across all twenty-four tiles.
 * Leave movement within the original twelve to the existing handler. */
uint32_t imenu_move(uint32_t dir, uint32_t (*stock)(uint32_t))
{
    if (dir < 4 && on_grid() && SLOT < SLOTS && (!active || active == MODE)) {
        unsigned cur = SLOT + (active ? SLOTS : 0), to = cur;
        if (dir == 0 && cur >= COLS)
            to -= COLS;
        if (dir == 1 && cur < TOTAL - COLS)
            to += COLS;
        if (dir == 2)
            to = (cur + 1) % TOTAL;
        if (dir == 3)
            to = (cur + TOTAL - 1) % TOTAL;
        if (to >= SLOTS || active) {
            select_row(to >= SLOTS);
            FN(0x404c6c9c, void, uint32_t, uint32_t, uint32_t, uint32_t)(0, to % SLOTS, 0, 0);
            return 1;
        }
    }
    return stock(dir);
}

typedef struct {
    uint32_t type;
    uint16_t index, group;
} Hit;

/* The pending-touch lookup only checks flags. Switch rows on the
 * actual event, before the native press/release dispatcher runs. */
void imenu_hit(uint32_t *widget, Hit *out)
{
    if (widget && out && on_grid() && *widget - EXTRA < SLOTS) {
        out->type = 0;
        out->index = *widget - EXTRA;
        out->group = 0;
        return;
    }
    FN(0x404cb9a0, void, uint32_t *, Hit *)(widget, out);
}

void imenu_touch(uint32_t *widget, Hit *out)
{
    if (widget && out && on_grid()) {
        uint32_t id = *widget;
        if (id - EXTRA < SLOTS || id - FIRST < SLOTS) {
            select_row(id - EXTRA < SLOTS);
            out->type = 0;
            out->index = active ? id - EXTRA : id - FIRST;
            out->group = 0;
            return;
        }
    }
    FN(0x404cb9a0, void, uint32_t *, Hit *)(widget, out);
}
