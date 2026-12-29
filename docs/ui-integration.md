# Integrating z8-ui

**English** · [简体中文](ui-integration.zh-CN.md) · [SDK and plugins](https://github.com/YCX81/z8-ui) · [Draw Unit guide](https://github.com/YCX81/z8-ui/blob/main/docs/ui-backend.md) · [Issue #11](https://github.com/YCX81/z8-extended/issues/11)

The [ui submodule](../ui) records one tested z8-ui commit. A normal firmware build and the stock table preview still work without it. Initialize the dependency for UI development and the full host test suite.

## Reproduce a pinned build

```sh
git clone -b feat/ui-framework --recurse-submodules https://github.com/YCX81/z8-extended.git
cd z8-extended
git submodule status -- ui
bash tests/ui/paint.sh
bash tests/ui/menu.sh check
```

For an existing checkout run `git submodule update --init -- ui` after switching to this branch or pulling a new pin. The [resolver](../tools/ui_paths.sh) checks the gitlink and local tracked edits. It never downloads dependencies during a build. The scripts fail early on a missing or mismatched checkout. Run `bash tests/ui/target.sh` with Clang, ld.lld and llvm-nm on PATH for an optional freestanding AArch64 partial link. This requires no camera image and creates no update package.

## Develop against a local checkout

From the firmware root, with a sibling z8-ui repository, use an explicit override.

```sh
export Z8_UI_ROOT="$(cd ../z8-ui && pwd)"
bash tests/ui/paint.sh
bash tests/ui/menu.sh check
unset Z8_UI_ROOT
```

This selects the local source for these tests without changing the gitlink. Keep work in the portable repository until the SDK passes its own tests. To update the pin, publish that commit first, check out that exact commit in `ui`, stage `git add ui` and rerun the host suite with the override unset. Commit the gitlink with any corresponding adapter changes. Keep the two repositories on compatible revisions.

## Ownership and build inputs

| z8-ui | z8-extended |
| --- | --- |
| `sdk/` and `runtime/` for page sessions, input, clocks, selection, settings, package decoding and focus overlays | [Controller and page tables](ui-framework.md), native events, camera state and card I/O |
| `plugins/` for layouts, card data, row and overlay plugins | [Menu bridge](../core/ui/z8_present_menu.c), [scene bridge](../core/ui/z8_present_scene.c) and [subject adapter](../modules/ai-af/ui/z8_focus_subject.c) |
| `sdk/z8_backend.h` and `examples/marker.c` for a direct VG backend | [Native presenter](../core/ui/z8_present_native.c), [hardware clock](../core/ui/z8_present_native.h), [GUI and OpenVG driver](../core/display/native_display.c) |

Add the resolved `sdk` directory to the include path and compile runtime sources once. The [target test](../tests/ui/target.sh) shows the freestanding source list. The [menu test](../tests/ui/menu.sh) exercises the optional `Z8_UI_PLUGIN_MANAGER` controller with the real page tables. The [paint test](../tests/ui/paint.sh) links the SDK marker into a simulated native page and checks both build modes.

Set `Z8_UI_DIRECT_PAINT=1` consistently across the host and display translation units for direct painting. The presenter binds the SDK's typed VG functions. The firmware retains addresses, target validation, lock ordering, state restoration, compositor submission and fallback. The owner must request repaint after navigation and keep each backend alive until a successful release. The opt-in tests do not enable UI packages or LVGL in default firmware.
