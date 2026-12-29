#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Try the Z8 Extensions menu on a computer: no camera, no firmware file.
#
#   tests/ui/menu.sh show FILMSIM   print one page in all languages (IDs: core/ui/pages.def)
#   tests/ui/menu.sh check          engine test, table check, compare with menu_snapshot.txt
#   tests/ui/menu.sh update         accept the current menu as the new menu_snapshot.txt
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
SNAPSHOT="$ROOT/tests/ui/menu_snapshot.txt"

FLAGS=(
  -std=c11 -D_POSIX_C_SOURCE=200809L -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
  -fno-omit-frame-pointer -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter
)
# Output routing and custom overlays must link without the camera AF module.
UI_FLAGS=("${FLAGS[@]}" "-I$ROOT/core/ui")
FLAGS+=(-DV71R7_HOST_TEST=1 -DZ8_MENU_SIM -DZ8_BIRD_AF)
# Mach-O has other section names.
[[ "$(uname -s)" == "Darwin" ]] && FLAGS+=("-Dsection(x)=unused")
for dir in tests/ui core/ui core/include core/display/include core/layer0 core/runtime/ext_menu \
  modules/c64-slots/src modules/sq-video/src modules/filmsim-hdf/src/include modules/live-photo/src/ui \
  modules/ai-af modules/ai-af/include modules/face-priority modules/face-priority/include \
  modules/face-priority/integration modules/face-priority/reid_engine modules/face-priority/ui; do
  FLAGS+=("-I$ROOT/$dir")
done
SOURCES=("$ROOT/core/ui/z8_ui.c")
while IFS= read -r file; do SOURCES+=("$ROOT/$file"); done \
  < <(sed -n 's/^Z8UI_PAGE(.*"\([^"]*\)")$/\1/p' "$ROOT/core/ui/pages.def" | sort -u)

build() { "${CC:-clang}" "${FLAGS[@]}" "$ROOT/tests/ui/menu_sim.c" "$@" "${SOURCES[@]}" \
  "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" -o "$OUT/menu_sim"; }

case "${1:-}" in
  show)   build; "$OUT/menu_sim" show "${2:?page ID, see core/ui/pages.def}" ;;
  update) build; "$OUT/menu_sim" snapshot > "$OUT/now.txt"; cp "$OUT/now.txt" "$SNAPSHOT" ;;
  check)
    build
    # The table check needs the pages' apply functions, which the simulator provides.
    "${CC:-clang}" "${FLAGS[@]}" -Dmain=menu_sim_main -c "$ROOT/tests/ui/menu_sim.c" -o "$OUT/menu_sim.o"
    "${CC:-clang}" "${FLAGS[@]}" "$ROOT/tests/ui/test_z8_ui.c" "$OUT/menu_sim.o" "${SOURCES[@]}" \
      "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" -o "$OUT/test_z8_ui"
    "$OUT/test_z8_ui"
    "${CC:-clang}" "${FLAGS[@]}" "$ROOT/tests/ui/test_present.c" "$OUT/menu_sim.o" "${SOURCES[@]}" \
      "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" "$ROOT/core/ui/z8_present.c" \
      "$ROOT/core/ui/z8_present_menu.c" "$ROOT/core/ui/z8_present_scene.c" \
      "$ROOT/core/display/scene.c" "$ROOT/core/display/memory.c" -o "$OUT/test_present"
    "$OUT/test_present"
    ui=("$ROOT/core/ui/z8_present.c" "$ROOT/core/ui/z8_output.c" "$ROOT/core/ui/z8_registry.c")
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_extensions.c" "$ROOT/core/ui/z8_present.c" \
      "-I$ROOT/plugins/extensions" "$ROOT/plugins/extensions/z8_extensions.c" \
      "$ROOT/core/ui/z8_present_scene.c" "-I$ROOT/core/display/include" \
      "$ROOT/core/display/scene.c" "$ROOT/core/display/memory.c" -o "$OUT/test_extensions"
    "$OUT/test_extensions"
    overlay=("-I$ROOT/core/overlays" "$ROOT/core/overlays/z8_focus.c")
    crosshair=("-I$ROOT/plugins/crosshair" "$ROOT/plugins/crosshair/z8_crosshair.c")
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_output.c" "${ui[@]}" -o "$OUT/test_output"
    "$OUT/test_output"
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_registry.c" \
      "${ui[@]}" "${overlay[@]}" "${crosshair[@]}" \
      "-I$ROOT/plugins/extensions" "$ROOT/plugins/extensions/z8_extensions.c" -o "$OUT/test_registry"
    "$OUT/test_registry"
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_plugin_settings.c" \
      "$ROOT/core/ui/z8_plugin_settings.c" -o "$OUT/test_plugin_settings"
    "$OUT/test_plugin_settings"
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_slate.c" "${ui[@]}" \
      "-I$ROOT/plugins/slate" "$ROOT/plugins/slate/z8_slate.c" -o "$OUT/test_slate"
    "$OUT/test_slate"
    python3 -B "$ROOT/tools/ui_pack.py" "$ROOT/plugins/slate/slate.json" "$OUT/FWEXT"
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_ui_pack.c" "$ROOT/core/ui/z8_present.c" \
      "$ROOT/core/ui/z8_ui_pack.c" "-I$ROOT/plugins/slate" "$ROOT/plugins/slate/z8_slate.c" -o "$OUT/test_ui_pack"
    "$OUT/test_ui_pack" "$OUT/FWEXT/UI04.ZUI"
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_pack_boot.c" "$ROOT/core/ui/z8_controls.c" "${ui[@]}" \
      "$ROOT/core/ui/z8_ui_pack.c" "$ROOT/core/ui/z8_plugin_store.c" "$ROOT/core/ui/z8_plugin_settings.c" \
      -o "$OUT/test_pack_boot"
    python3 -B "$ROOT/tests/ui/pack_boot.py" "$OUT/test_pack_boot"
    # The opt-in build exercises the real native menu controller and its
    # simulator with a two-slot memory card. Keep the default snapshot intact.
    "${CC:-clang}" "${FLAGS[@]}" -DZ8_UI_PLUGIN_MANAGER "$ROOT/tests/ui/test_plugin_menu.c" \
      "${SOURCES[@]}" "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" \
      "$ROOT/core/ui/z8_plugin_settings.c" "$ROOT/core/ui/z8_plugin_store.c" -o "$OUT/test_plugin_menu"
    "$OUT/test_plugin_menu"
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_focus_plugin.c" \
      "${ui[@]}" "${overlay[@]}" -o "$OUT/test_focus_plugin"
    "$OUT/test_focus_plugin"
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_focus.c" \
      "${ui[@]}" "${overlay[@]}" "${crosshair[@]}" "$ROOT/core/overlays/z8_focus_scene.c" \
      "-I$ROOT/core/display/include" "$ROOT/core/display/scene.c" "$ROOT/core/display/memory.c" \
      -o "$OUT/test_focus"
    "$OUT/test_focus"
    "${CC:-clang}" "${FLAGS[@]}" "$ROOT/tests/ui/test_focus_subject.c" \
      "${ui[@]}" "${overlay[@]}" "${crosshair[@]}" "$ROOT/modules/ai-af/ui/z8_focus_subject.c" \
      -o "$OUT/test_focus_subject"
    "$OUT/test_focus_subject"
    "$OUT/menu_sim" fuzz 60 > /dev/null
    "$OUT/menu_sim" snapshot > "$OUT/now.txt"
    if ! diff -u "$SNAPSHOT" "$OUT/now.txt"; then
      echo "The menu changed. If this is what you want: tests/ui/menu.sh update" >&2
      exit 1
    fi
    echo "menu snapshot ok" ;;
  *) sed -n '3,8s/^# \{0,1\}//p' "${BASH_SOURCE[0]}"; exit 2 ;;
esac
