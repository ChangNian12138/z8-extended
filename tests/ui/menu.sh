#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Try the Z8 Extensions menu on a computer: no camera, no firmware file.
#
#   tests/ui/menu.sh show FILMSIM   print one page in all languages (IDs: core/ui/pages.def)
#   tests/ui/menu.sh check          engine test, table check, compare with menu_snapshot.txt
#   tests/ui/menu.sh fwext          check optional internal storage menus and status
#   tests/ui/menu.sh update         accept the current menu as the new menu_snapshot.txt
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# The stock menu preview and snapshot update have no UI package dependency.
if [[ "${1:-}" == check ]]; then
  source "$ROOT/tools/ui_paths.sh"
fi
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
# Exercise both native lists, with zero, partially filled and full profiles.
# The snapshot uses seven menus so it can reach the More page through OK.
(cd "$ROOT" && python3 -B - "$OUT") <<'PYTHON'
import sys
from pathlib import Path
from core.pipeline import features
for n in (0, 5, 6, 7, 20):
    modules = {}
    for i in range(n):
        label = {"title": f"Example {i}", "help": f"Help for example {i}."}
        row = {**label, "key": "mode", "choices": ["Low", "Medium", "High"]}
        modules[f"m{i}"] = {
            "config": {"apply": "demo_apply", "magic": f"M{i:03}", "values": [{"key": "mode", "max": 2}]},
            "menu": {**label, "rows": [row]} if i % 2 == 0 else row,
        }
    Path(sys.argv[1], f"features_{n}.c").write_text(features.generate_c(list(modules), modules), encoding="utf-8")
PYTHON
SOURCES=("$ROOT/core/ui/z8_ui.c" "$ROOT/core/runtime/features/z8_features.c" "$OUT/features_7.c" "$ROOT/modules/bird-af/bird_menu.c")
while IFS= read -r file; do SOURCES+=("$ROOT/$file"); done \
  < <(sed -n 's/^Z8UI_PAGE(.*"\([^"]*\)")$/\1/p' "$ROOT/core/ui/pages.def" | sort -u)

build() { "${CC:-clang}" "${FLAGS[@]}" "$ROOT/tests/ui/menu_sim.c" "$@" "${SOURCES[@]}" \
  "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" -o "$OUT/menu_sim"; }

case "${1:-}" in
  fwext)
    "${CC:-clang}" "${FLAGS[@]}" -DZ8_INTERNAL_FWEXT "$ROOT/tests/ui/test_fwext_menu.c" \
      "${SOURCES[@]}" "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" -o "$OUT/fwext_menu"
    "$OUT/fwext_menu" ;;
  show)   build; "$OUT/menu_sim" show "${2:?page ID, see core/ui/pages.def}" ;;
  update) build; "$OUT/menu_sim" snapshot > "$OUT/now.txt"; cp "$OUT/now.txt" "$SNAPSHOT" ;;
  check)
    UI_FLAGS+=("-I$UI_ROOT/sdk")
    FLAGS+=("-I$UI_ROOT/sdk")
    CC="${CC:-clang}" bash "$UI_ROOT/tests/check.sh"
    build
    # The table check needs the pages' apply functions, which the simulator provides.
    "${CC:-clang}" "${FLAGS[@]}" -Dmain=menu_sim_main -c "$ROOT/tests/ui/menu_sim.c" -o "$OUT/menu_sim.o"
    "${CC:-clang}" "${FLAGS[@]}" "$ROOT/tests/ui/test_z8_ui.c" "$OUT/menu_sim.o" "${SOURCES[@]}" \
      "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" -o "$OUT/test_z8_ui"
    "$OUT/test_z8_ui"
    "${CC:-clang}" "${FLAGS[@]}" "$ROOT/tests/ui/test_present.c" "$OUT/menu_sim.o" "${SOURCES[@]}" \
      "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" "$UI_ROOT/runtime/z8_present.c" \
      "$ROOT/core/ui/z8_present_menu.c" "$ROOT/core/ui/z8_present_scene.c" \
      "$ROOT/core/display/scene.c" "$ROOT/core/display/memory.c" -o "$OUT/test_present"
    "$OUT/test_present"
    ui=("$UI_ROOT/runtime/z8_present.c" "$UI_ROOT/runtime/z8_output.c" "$UI_ROOT/runtime/z8_registry.c")
    "${CC:-clang}" "${UI_FLAGS[@]}" "$ROOT/tests/ui/test_extensions.c" "$UI_ROOT/runtime/z8_present.c" \
      "-I$UI_ROOT/plugins/extensions" "$UI_ROOT/plugins/extensions/z8_extensions.c" \
      "$ROOT/core/ui/z8_present_scene.c" "-I$ROOT/core/display/include" \
      "$ROOT/core/display/scene.c" "$ROOT/core/display/memory.c" -o "$OUT/test_extensions"
    "$OUT/test_extensions"
    overlay=("-I$ROOT/core/overlays" "$UI_ROOT/runtime/z8_focus.c")
    crosshair=("-I$UI_ROOT/plugins/crosshair" "$UI_ROOT/plugins/crosshair/z8_crosshair.c")
    # The opt-in build exercises the real native menu controller and its
    # simulator with a two-slot memory card. Keep the default snapshot intact.
    for n in 0 5 6 7 20; do
      plugin_sources=("${SOURCES[@]}")
      plugin_sources[2]="$OUT/features_$n.c"
      "${CC:-clang}" "${FLAGS[@]}" -DZ8_UI_PLUGIN_MANAGER "$ROOT/tests/ui/test_plugin_menu.c" \
        "${plugin_sources[@]}" "$ROOT/core/runtime/ext_menu/ext_menu_ro_tables.c" \
        "$UI_ROOT/runtime/z8_plugin_settings.c" "$UI_ROOT/runtime/z8_plugin_store.c" -o "$OUT/test_plugin_menu"
      "$OUT/test_plugin_menu"
    done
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
