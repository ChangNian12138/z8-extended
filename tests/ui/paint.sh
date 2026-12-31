#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Exercise both layouts of the native display structs without a firmware file.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/ui_paths.sh"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

test_display_cleanroom() {
  local exe="$work/test_display_$1"
  shift
  "${CC:-clang}" -std=c11 -D_POSIX_C_SOURCE=200809L -O1 -g \
    -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer \
    -Wall -Wextra -Wno-unused-function -Wno-unused-parameter ${1+"$@"} \
    -include "$ROOT/tests/ui/test_painter.inc" \
    -I"$UI_ROOT/sdk" "$UI_ROOT/runtime/z8_refresh.c" "$UI_ROOT/examples/marker.c" \
    -I"$ROOT/core/display/include" -I"$ROOT/core/include" -I"$ROOT/core/ui" \
    "$UI_ROOT/runtime/z8_present.c" "$ROOT/core/ui/z8_present_scene.c" \
    "$ROOT/core/ui/z8_present_native.c" "$UI_ROOT/runtime/z8_output.c" \
    "$ROOT/tests/test_display_cleanroom_host.c" \
    "$ROOT/core/display/memory.c" "$ROOT/core/display/scene.c" \
    "$ROOT/core/display/fx_glyph_export.c" "$ROOT/core/display/native_display.c" \
    -o "$exe"
  "$exe"
}

test_display_cleanroom scene
test_display_cleanroom pb_scene -DTEST_PB_ICON32
test_display_cleanroom direct -DZ8_UI_DIRECT_PAINT=1
