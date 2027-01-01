# Integrating z8-ui

**English** · [简体中文](ui-integration.zh-CN.md) · [SDK and plugins](https://github.com/YCX81/z8-ui) · [Draw Unit guide](https://github.com/YCX81/z8-ui/blob/main/docs/ui-backend.md) · [Issue #11](https://github.com/YCX81/z8-extended/issues/11)

The [ui submodule](../ui) records one tested z8-ui commit. A normal firmware build and the stock table preview still work without it. Initialize the dependency for UI development and the full host test suite.

Default firmware uses the native 15-row controller. The snapshot uses seven example modules and opens the options, feature and More views through their parents. Host tests cover 0, 5, 6, 7 and 20 modules and both bypass modes. The plugin picker lists 12 entries per page and stores LCD and EVF choices separately. The `--ui-direct-paint` flag builds the drawing interface. Plugin selection, card loading and LVGL each require separate runtime integration.

## Reproduce a pinned build

```sh
git submodule update --init -- ui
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

## Building the native paint path

Add `--ui-direct-paint` to the regular `build.py` command to enable the flag for the display, Live Photo, extension menu and playback. The builder retains the two painter entry points and exposes them to the payload linker. It records the selection in `manifest.json`. Use `--main-only` for development. A consumer built separately must use the same flag and SDK revision.

The embedded display stays at 6,072 bytes in both configurations. With direct paint enabled, one 32-byte quad slot holds the painter fields. Scene batches then flush at 127 rectangles instead of 128. Existing Live Photo and playback offsets stay fixed. Run `bash tests/ui/abi.sh` with Clang to compile both consumers and compare the two pairs of AArch64 objects.

The OpenVG function table is a separate read-only structure. The [new entries](https://github.com/YCX81/z8-ui/blob/main/docs/ui-backend.md#scissor-rectangles-and-child-images) follow `vgSetPixels`. The linker defines the start of code after the table. Treat the table and the host as a matched build. The driver saves up to 32 scissor rectangles in inactive path scratch space and restores the list before the enable flag.

After building, run `bash tests/ui/target.sh path/to/output` with Clang, ld.lld and llvm-nm. This also links the marker, presenter and scene fallback against the actual `stage1/payload.ld` exports. A missing driver export fails the link even if the regular partial link passed.

## Deferred Follow-Up Items

### Host the Registered Faces Grid Inside Setup Page 0x5D5

Selecting Registered People in the Face Priority subpage currently exits to LiveView and displays a centered 600x380 grid overlay. The target behavior is:

- Display the 2x4 avatar grid and the sample inspector inside Page 0x5D5 without exiting to LiveView.
- Fill the full 480 px screen height and keep the 644 px menu region at x=76 so the stock Nikon category bar stays visible on the left.
- Exit the setup menu to LiveView or Playback only when the user selects Take a Photo or Choose from Photos.

This change requires updates to the face-priority input path (`z8_ai_bluebox.c`, `z8_p0_ux_bridge.c`, and `p0_face_grid.c`). The controller must separate menu-hosted input from the LiveView f2 hotkey path and handle directional, OK, DISP, Delete, and MENU events inside Page 0x5D5. This item is deferred to a dedicated face-priority follow-up phase.

### Full Visual QA for Populated Face Scenes, 4 Languages, and Portrait Rotation (Stage B)

Initial verification on an empty card covers Page 0x5D5, the empty 2x4 avatar grid, the source picker, and the transparent framing guide. The following manual checks are deferred:

- Mount a virtual card with enrolled face samples and inspect the populated 2x4 grid, quick action bar, delete modal, and sample inspector wall (64x64 thumbnails and 128x128 preview).
- Verify all direct-capture and album confirmation states (extracting, confirm, saved, and error) and the 384x96 multi-angle enrollment card.
- Inspect text layout across English, Simplified Chinese, Traditional Chinese, and Japanese, and verify 90/270 degree vertical rotation.
