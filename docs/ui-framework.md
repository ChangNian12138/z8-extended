# Menu Framework

**English** | [简体中文](ui-framework.zh-CN.md)

For the LVGL port or custom OpenVG effects, see the [direct paint API and owner loop](https://github.com/YCX81/z8-ui/blob/main/docs/ui-backend.md).

This is the standard for changing the menu behind `Setup → Z8 Extensions`. A page is a table of rows. You write the table and small functions for what is special about your module; the framework counts the rows, draws them, greys and hides them, shows the `?` text, handles `OK` and `LEFT`, and keeps the cursor.

You do not touch `ext_menu_ui.c`, native page or text IDs, ROM addresses or the linker script.

| File | What it is |
| :--- | :--- |
| [`core/ui/pages.def`](../core/ui/pages.def) | The one list of pages: ID, number, source file |
| [`core/ui/z8_ui.h`](../core/ui/z8_ui.h) | Everything a page may use |
| `core/ui/root_page.c`, `modules/<name>/ui/*_page.c` | The pages |
| [`tests/ui/menu.sh`](../tests/ui/menu.sh) | Preview and check on a computer, without a camera or firmware file |

[`lut_page.c`](../modules/lut-3d/ui/lut_page.c) is the simplest page to copy from.

For the pinned SDK and local overrides, see [Integrating z8-ui](ui-integration.md).

## Add a row

The setting has to exist already: a field in `ExtSnapshot` and an `ext_cfg_apply_*` function that uses and saves it (see [below](#a-setting-that-does-not-exist-yet)). Then, in the page file of your module:

```c
static const Z8UiText mute = LABEL4("Mute Sound", "静音", "靜音", "音声オフ");
Z8UI_HELP(h_mute, "Record clips without\nsound.", "录制时不带声音。", "錄製時不帶聲音。", "音声なしで記録します。");

static void apply(ExtSnapshot *s) { ext_cfg_apply_live(s->live_req, s->live_mute, s->live_pb_key); }

    /* in rows[] */
    Z8UI_TOGGLE(mute, h_mute, live_mute, apply),
```

On `OK` the framework writes the new value into a private copy of the settings and hands you that copy. Change dependent fields in it if you must, then call your `ext_cfg_apply_*`.

| Row | On `OK` | Shows |
| :--- | :--- | :--- |
| `Z8UI_BACK` | leaves the page | `< Back` |
| `Z8UI_TOGGLE(label, help, field, apply)` | 0 ↔ 1 | `On` / `Off` |
| `Z8UI_CHOICE(label, help, field, apply, options)` | next option | text of the option |
| `Z8UI_NUMBER(label, help, field, apply, min, max)` | +1, after `max` comes `min` | the number |
| `Z8UI_PICK(label, help, field, apply, value)` | stores `value` and leaves the page | `*` before the current one |
| `Z8UI_LINK(label, help, PAGE)` | opens the page | the label |
| `Z8UI_ACTION(label, help, run)` | calls `run` | the label |
| `Z8UI_INFO(label, help)` | nothing | the label |

Extra members go at the end of any row:

- `.state = fn`: returns `Z8UI_SHOW`, `Z8UI_GREY` (visible, `OK` does nothing) or `Z8UI_HIDE` (the rows below move up).
- `.value = fn`: writes the text after `label: ` with `z8ui_put*`.
- `Z8UI_FIELD(field)` shows a field as `On` / `Off` on a `LINK`, `ACTION` or `INFO` row; add `Z8UI_OPTIONS(options)` for other texts.

`.state` and `.value` run whenever the page is drawn. They only read the snapshot they are given.

## Add a page

1. Create `modules/<name>/ui/<something>_page.c`. The ending `_page.c` matters: the tests and the linker script go by it.

   ```c
   /* SPDX-License-Identifier: GPL-3.0-only
    * Setup -> Z8 Extensions -> Example. */
   #include "z8_ui.h"

   static const Z8UiText used = LABEL4("Slots Used", "已用槽位", "已用槽位", "使用中");
   Z8UI_HELP(h_used, "Number of Picture Control\nslots in use.", "已使用的槽位数量。", "已使用的槽位數量。", "使用中のスロット数です。");

   static void show_used(const ExtSnapshot *s, Z8UiLine *l) { z8ui_put_u32(l, s->c64_used_slots); }

   static const Z8UiRow rows[] = {
       Z8UI_BACK,
       Z8UI_INFO(used, h_used, .value = show_used),
   };
   Z8UI_DEFINE_PAGE(example, ROOT, rows);   /* name, parent page, rows */
   ```

2. Add one line to `core/ui/pages.def` with the next free number:

   ```c
   Z8UI_PAGE(EXAMPLE, 15, example, "modules/<name>/ui/example_page.c")
   ```

3. Add a `Z8UI_LINK(label, help, EXAMPLE, .state = when_awake)` row to the parent page, here `core/ui/root_page.c`.

The build, the tests and the glyph check find the file through `pages.def`. A page is linked in every profile. If your module can be disabled, its stub has to provide the `ext_cfg_apply_*` path as `modules/lut-3d/stub/` does.

## Look at it and check it

```bash
tests/ui/menu.sh show EXAMPLE
tests/ui/menu.sh check
tests/ui/menu.sh update
```

- `show` prints a page in all four languages, with `?` texts. Grey rows have a `-` before the text.
- `check` is part of `tests/run_host_c_tests.sh` and CI. It tests the row engine, checks every table (a text missing in a language, a setting without `apply`, a value that does not fit its field, no way back …), opens all pages with random settings and compares what every page shows and what every `OK` does with `tests/ui/menu_snapshot.txt`.
- `update` accepts the current menu as the new snapshot. Commit the snapshot with your change: its diff shows the reviewer exactly what users will see. After a merge conflict in it, run `update` again instead of merging by hand.

The simulator runs the real menu code, but it draws no pixels: it cannot tell whether a text is too wide for the screen. That needs QEMU or a camera.

## Rules

- **Four languages**, always through `LABEL4` and `Z8UI_HELP`, as plain string literals. No non-ASCII text anywhere else.
- **Row text** is cut after 62 characters. The visible width is less; stay near the length of the existing rows.
- **`?` text**: break lines yourself with `\n`. The existing texts use at most 32 columns and 12 lines (28 columns in Chinese; a Chinese or Japanese character counts as two).
- **Glyphs**: the camera only has the characters in its fonts. A build with the CJK font fails and names each new character that no font has.
- **At most 14 visible rows** on a page. `check` fails if more can show. Split the page.
- **No writable globals and no floating point.** Firmware code has neither `.data` nor `.bss`.
- **Never block.** The callbacks run on the GUI thread. Start card or codec work with `ext_cfg_request_action`.
- **Fields** are 1 or 4 bytes, so `uint8_t` or `uint32_t`.
- **Page numbers** have no gaps and are never reused. If two branches take the same number, the second one to merge takes the next.
- **Space**: a row costs 56 bytes plus its texts. `ld.lld: ... bank exhausted` means a ROM bank is full. Shorten texts first and [open an issue](../CONTRIBUTING.md) before moving anything between banks.

## A setting that does not exist yet

The framework does not store settings. In `core/runtime/ext_menu/`, using `portrait_on` as the example to follow:

1. Add the field to `ExtSnapshot` in `ext_menu.h` and fill it in `ext_cfg_snapshot()`.
2. Declare and write `ext_cfg_apply_<name>()`: it applies the value and queues the save. Load, validate and default it with the other fields of its config record in `ext_cfg.c`.
3. Add the same function to `tests/ui/menu_sim.c` so that it prints its arguments, and give the field a value in `settings_default()` and `settings_random()`.

## What is not covered

The Bird AF settings page (`VIEW_BIRD`, number 16) stays `Z8UI_LEGACY` on purpose. `bird-af` is an optional module and its text lives in the feature zone. `Z8UI_PAGE` links its source file always, so the page cannot use it yet.

| Surface | Where it lives |
| :--- | :--- |
| Extension pages marked `Z8UI_LEGACY` in `pages.def` (C64, diagnostics, S&Q, face priority, AF, Bird AF settings) | `ext_menu_ui.c`. Fix bugs there; move the page to a table before adding much to it |
| LUT browser (`0x5D6`), S&Q page (`0x551`) and their native rows | the generators of `lut-3d` and `sq-video` |
| Custom controls `f2` / `g1` / `g2` and the `i` menu | `modules/face-priority/ui`, `modules/sq-video` |
| Anything drawn over the live view | the module that draws it |

### Move a legacy page to a table

1. Write the page file with the same texts and order, and change its line in `pages.def` from `Z8UI_LEGACY` to `Z8UI_PAGE` with the same number.
2. Delete its cases in `ext_menu_ui.c` and its entries in `ext_help.h` and `ext_help.inc`.
3. Run `tests/ui/menu.sh check` without `update`. An empty diff means that nothing changed for the user.
