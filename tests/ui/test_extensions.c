/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_extensions.h"
#include "z8_present_scene.h"
#include <assert.h>
#include <stdio.h>

static int text(void *ctx, const ZpCommand *c, uint8_t *dst) {
    const ZpItem *item = ctx;
    assert(c->kind == ZP_TEXT && c->key == item->label);
    dst[3] = 255;
    return 1;
}

int main(void) {
    ZpSession s;
    ZpFrame frame;
    ZpItem row = {.id = 67, .label = 104};
    ZpView v = {.page = 0x5d5, .count = 1, .items = &row, .generation = 1,
                .width = 632, .height = 56, .focus = 67};
    FxSceneCommand cmd[3];
    static uint8_t data[108000];
    FxScene scene = {.commands = cmd, .capacity = 3, .data = data, .data_capacity = sizeof(data)};
    /* The row is composed off screen before the display route is known.
     * It must not install input handlers or drive the list clock. */
    assert(!zp_extensions_row.event && !zp_extensions_row.duration_ms);
    for (int selected = 0; selected <= 1; ++selected) {
        v.focus = selected ? row.id : 0;
        for (int disabled = 0; disabled <= 1; ++disabled) {
            row.flags = disabled ? ZP_DISABLED : 0;
            assert(zp_open(&s, &zp_extensions_row, &v));
            assert(zp_compose(&s, &v, &frame, 0));
            assert(!frame.targets && frame.used == 2);
            assert(frame.commands[0].kind == ZP_FILL);
            assert(frame.commands[0].rgb == (selected ? 0xffd629 : 0x212225));
            assert(frame.commands[1].key == row.label);
            assert(zp_scene(&s, &v, &frame, &scene, text, &row));
            assert(scene.count == 3 && scene.commands[2].kind == FX_SCENE_IMAGE);
            /* The host commits nothing on a resource failure. */
            assert(!zp_scene(&s, &v, &frame, &scene, NULL, NULL));
            assert(s.failed && !scene.count && !scene.data_bytes);
            zp_close(&s);
        }
    }
    v.bypass = 1;
    assert(!zp_open(&s, &zp_extensions_row, &v));
    v.bypass = 0;
    v.page = 0x297;
    assert(!zp_open(&s, &zp_extensions_row, &v));
    v.page = 0x5d5;
    v.width--;
    assert(!zp_open(&s, &zp_extensions_row, &v));
    v.width++;
    v.height++;
    assert(!zp_open(&s, &zp_extensions_row, &v));
    v.height--;
    ZpItem page[2] = {row, {.id = 68, .label = 105}};
    v.items = page;
    v.count = 2;
    assert(!zp_open(&s, &zp_extensions_row, &v));
    v.items = &row;
    v.count = 1;
    row.label = 0;
    assert(!zp_open(&s, &zp_extensions_row, &v));
    puts("Extensions presenter ok");
    return 0;
}
