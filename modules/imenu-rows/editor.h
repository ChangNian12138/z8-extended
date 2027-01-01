/* SPDX-License-Identifier: GPL-3.0-only */
/* The f1 and g1 grids are a single menu action with a set of label
 * widgets. Keep their shared ROM cursor in range, including on exit. */
#define F1 0x01cf0002u
#define G1 0x01f40002u
#define CURSOR MEM(uint16_t, 0xa032fa108ull)
#define BG 0x5da0u
#define ICON 0x5db0u
#define PITCH (72u << 16)
static Page editors[2];
static Label artwork[2][68];
static unsigned lower[2];
static int is_editor(uint32_t id)
{
    return id == F1 || id == G1 || id == F1 + 0x10000 || id == G1 + 0x10000;
}
static Page **editor_slot(unsigned movie)
{
    return (Page **)ADDRESS(movie ? 0xa02900890ull : 0xa028ffab0ull);
}
static int valid_picker(unsigned m);
static int install_editors(void)
{
    for (unsigned m = 0; m < 2; m++) {
        Page *s = *editor_slot(m);
        if ((uintptr_t)s != ADDRESS(m ? 0xa028baa00ull : 0xa028b9e70ull) ||
            (uintptr_t)s->labels != ADDRESS(m ? 0x43ab1298 : 0x43aa89a8) || s->count != 1 || !valid_picker(m))
            return 0;
        const Label *l = s->labels;
        Label *a = artwork[m];
        copy(&editors[m], s, sizeof(Page));
        editors[m].labels = a;
        copy(a, l, 38 * sizeof(Label));
        /* Heading, seven vertical rules, three horizontal rules and
         * the original two rows. Footer stays at its native location. */
        for (unsigned j = 6; j < 10; j++)
            a[3][j] -= PITCH;
        for (unsigned i = 4; i < 38; i++) {
            a[i][6] -= PITCH;
            if (i < 11)
                a[i][7] += PITCH;
            else
                a[i][7] -= PITCH;
        }
        for (unsigned i = 0; i < 26; i++) {
            copy(a[38 + i], l[12 + i], sizeof(Label));
            a[38 + i][6] += PITCH;
            a[38 + i][7] += PITCH;
            a[38 + i][14] = i < 2 ? BG - 2 + i : i < 14 ? BG + i - 2 : ICON + i - 14;
        }
        copy(a + 64, l + 38, 4 * sizeof(Label));
    }
    for (unsigned m = 0; m < 2; m++)
        __atomic_store_n(editor_slot(m), &editors[m], __ATOMIC_RELEASE);
    return 1;
}
static int editing_grid(uint32_t *pg)
{
    if (!pg || (*pg != F1 && *pg != G1))
        return 0;
    unsigned m = *pg == G1;
    return __atomic_load_n(editor_slot(m), __ATOMIC_ACQUIRE) == &editors[m] && CURSOR < SLOTS;
}

/* A picker row has a 15-entry dispatch list. All native rows have
 * identical navigation, predicates and targets. Replace only the three
 * confirmation callbacks, never invoking the factory NVRAM setter for
 * a lower slot. Restore the original descriptor on dismissal. */
typedef uint64_t Action[4];
static Page choices, *original_choices;
static Action dispatch[15];
static const Action *actions_by_row[55];
static uint8_t *picker;
static unsigned pick_movie, pick_bank, pick_slot;
static Page **picker_slot(uint8_t *pg)
{
    return (Page **)(pg + 80);
}
static uint8_t *picker_page(unsigned m)
{
    return (uint8_t *)ADDRESS(m ? 0xa029008a0ull : 0xa028ffac0ull);
}
/* Verify the shared action template before installing either grid.
 * The two optional modules append at most one item to each list. */
static int valid_picker(unsigned m)
{
    const Page *s = *picker_slot(picker_page(m));
    unsigned count = m ? 39 : 54;
    if (!s || !s->rows || !s->actions || (s->count != count && s->count != count + 1))
        return 0;
    const Action *a = *(const Action *const *)(uintptr_t)s->actions;
    unsigned target = m ? G1 >> 16 : F1 >> 16;
    return a && a[14][0] == 0x3bb && a[5][3] == target && a[8][3] == target && a[10][3] == target;
}
static unsigned module_item(unsigned m)
{
    return m ? 0x3011 : 0x3013;
}
/* Resolve icon and title from the installed picker. Builds without
 * Select LUT or S&Q should not display an unavailable resource. */
static const Info *editor_option(unsigned m, unsigned value)
{
    static Info custom[2];
    if (value == MODULE_VALUE) {
        Page *s = *picker_slot(picker_page(m));
        if (s && s->rows && s->count && s->count <= 55) {
            const uint32_t *last = s->rows[s->count - 1];
            if (last[6] == module_item(m)) {
                custom[m].title = last[0];
                custom[m].icon = last[5];
                return custom + m;
            }
        }
        value = NONE;
    }
    return option(m, value);
}
static int choose(void *unused)
{
    (void)unused;
    if (!picker || *picker_slot(picker) != &choices)
        return 0;
    unsigned i = *(uint16_t *)(picker + 50) + *(uint16_t *)(picker + 88);
    if (i >= choices.count)
        return 0;
    unsigned item = choices.rows[i][6];
    if (item == module_item(pick_movie)) {
        put_value(pick_bank, pick_movie, pick_slot, MODULE_VALUE);
        return 0;
    }
    for (unsigned j = 0; j < FUNCTIONS; j++)
        if (item != 0x4b99 && INFO[j].item[pick_movie] == item) {
            put_value(pick_bank, pick_movie, pick_slot, INFO[j].value);
            break;
        }
    return 0;
}
void imenu_pick_close(void)
{
    if (picker && *picker_slot(picker) == &choices)
        *picker_slot(picker) = original_choices;
    picker = NULL;
    z8_imenu_set_editing(0);
}
uint32_t imenu_pick_read(uint32_t key)
{
    unsigned m = key >= 0x1777, slot = key - (m ? 0x1777 : 0x1739);
    imenu_pick_close();
    if (slot >= SLOTS || !lower[m] || __atomic_load_n(editor_slot(m), __ATOMIC_ACQUIRE) != &editors[m])
        return GET(key);
    uint8_t *pg = picker_page(m);
    Page *s = *picker_slot(pg);
    /* Only the validated stock and augmented lists are installed by
     * C3.11, lut-dial and sq-video. */
    if (!valid_picker(m))
        return GET(key);
    copy(&choices, s, sizeof(Page));
    copy(dispatch, *(const Action *const *)(uintptr_t)s->actions, sizeof(dispatch));
    for (unsigned i = 0; i < 15; i++)
        if (dispatch[i][3] == (m ? 0x1f4 : 0x1cf))
            dispatch[i][1] = (uintptr_t)choose;
    for (unsigned i = 0; i < s->count; i++)
        actions_by_row[i] = dispatch;
    choices.actions = (uintptr_t)actions_by_row;
    original_choices = s;
    picker = pg;
    pick_bank = bank_now();
    pick_movie = m;
    pick_slot = slot;
    *picker_slot(pg) = &choices;
    unsigned value = get_value(pick_bank, m, slot);
    z8_imenu_set_editing(value == MODULE_VALUE ? Z8_IMENU_MODULE : Z8_IMENU_NATIVE);
    return value == MODULE_VALUE ? NONE : value;
}

static void *widget(void *pg, unsigned id)
{
    return FN(0x4039e810, void *, uint32_t, void *)(id, (uint8_t *)pg + 24);
}
static void paint(uint32_t *pg, unsigned index, int on)
{
    if (index < SLOTS) {
        uint16_t selected = on ? index : SLOTS;
        FN(0x40523d50, void, uint16_t *, uint32_t, void *)(&selected, index, pg);
        return;
    }
    unsigned i = index - SLOTS;
    void *rect = widget(pg, BG + i), *icon = widget(pg, ICON + i);
    if (!rect || !icon)
        return;
    FN(0x403f1854, void, void *, unsigned, unsigned)(rect, 0, on ? 60 : 0);
    FN(0x403f1854, void, void *, unsigned, unsigned)(icon, 0, on ? 0 : 56);
    FN(0x403f1864, void, void *, unsigned, unsigned)(icon, 0, on ? 60 : 0);
}
static void editor_title(uint32_t *pg)
{
    unsigned m = *pg == G1;
    if (!lower[m]) {
        FN(0x40523e18, void, void *)(pg);
        return;
    }
    void *w = widget(pg, 0xa59);
    const Info *info = editor_option(m, get_value(bank_now(), m, CURSOR));
    if (w && info)
        FN(0x403f645c, void, void *, uint32_t)(w, !m && info == INFO + 9 ? 0x615 : info->title);
}
void imenu_editor_draw(uint32_t *pg)
{
    if (!editing_grid(pg)) {
        FN(0x40523e18, void, void *)(pg);
        return;
    }
    imenu_pick_close();
    unsigned m = *pg == G1, bank = bank_now();
    if (lower[m])
        paint(pg, CURSOR, 0);
    for (unsigned i = 0; i < SLOTS; i++) {
        void *rect = widget(pg, BG + i), *icon = widget(pg, ICON + i);
        const Info *info = editor_option(m, get_value(bank, m, i));
        if (!rect || !icon || !info)
            continue;
        FN(0x403f1804, void, void *, uint32_t)(icon, info->icon);
        FN(0x403d9624, void, void *, uint32_t, uint32_t, uint32_t)(rect, 0x05890302, 0, 0);
        *(uintptr_t *)((uint8_t *)rect + 0xa0) = 0x405241a0;
        paint(pg, SLOTS + i, lower[m] && CURSOR == i);
    }
    editor_title(pg);
}
static unsigned editor_index(unsigned m)
{
    return CURSOR + lower[m] * SLOTS;
}
static void editor_select(uint32_t *pg, unsigned to)
{
    unsigned m = *pg == G1;
    paint(pg, editor_index(m), 0);
    CURSOR = to % SLOTS;
    lower[m] = to >= SLOTS;
    paint(pg, to, 1);
    editor_title(pg);
}
void imenu_editor_move(uint16_t *cursor, uint32_t delta, uint32_t wrap)
{
    uint32_t *pg = FN(0x403dbdb4, uint32_t *, void)();
    if (!editing_grid(pg)) {
        FN(0x40523ef4, void, uint16_t *, uint32_t, uint32_t)(cursor, delta, wrap);
        return;
    }
    int to = (int)editor_index(*pg == G1) + (int16_t)delta;
    if ((unsigned)to >= TOTAL && !(wrap & 1))
        return;
    editor_select(pg, (unsigned)(((to % (int)TOTAL) + (int)TOTAL) % (int)TOTAL));
    FN(0x403db750, void, void *)(pg);
    FN(0x403efed8, void, uintptr_t, unsigned, unsigned)(0x403efe74, 3, 7);
}
uint32_t imenu_editor_touch(uint8_t *event, uint16_t *cursor, uint32_t *pg)
{
    if (!editing_grid(pg))
        return FN(0x40524040, uint32_t, uint8_t *, uint16_t *, void *)(event, cursor, pg);
    if (!event || event[12] != 1 || event[13] != 1)
        return 0;
    unsigned m = *pg == G1, x = *(uint16_t *)(event + 22), y = *(uint16_t *)(event + 24);
    for (unsigned i = 0; i < TOTAL; i++) {
        const uint32_t *l = artwork[m][i < SLOTS ? 14 + i : 40 + i - SLOTS];
        if (x >= (uint16_t)l[6] && x <= (uint16_t)l[7] && y >= l[6] >> 16 && y <= l[7] >> 16 &&
            i != editor_index(m)) {
            editor_select(pg, i);
            return 1;
        }
    }
    return 0;
}
