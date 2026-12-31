#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# These two firmware units share playback offsets and embed FxNativeDisplay.
# Compile their actual ABI assertions for the camera, without a ROM or SDK.
set -euo pipefail
cd "$(dirname "$0")/../.."
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT

flags=(--target=aarch64-none-elf -mcpu=cortex-a53 -Oz -ffreestanding -fno-builtin
       -mgeneral-regs-only -mstrict-align -mno-outline-atomics -Wall -Wextra -Werror
       -Icore/display/include -Icore/include)
live=modules/live-photo/src
filmsim=modules/filmsim-hdf/src
for mode in 0 1; do
    "${CC:-clang}" "${flags[@]}" -DZ8_UI_DIRECT_PAINT="$mode" \
        -I"$live" -I"$live/capture" -I"$live/ui" -I"$live/audio" \
        -I"$filmsim/runtime" -I"$filmsim/include" \
        -c "$live/ui/live_ui.c" -o "$out/live_$mode.o"
    "${CC:-clang}" "${flags[@]}" -DZ8_UI_DIRECT_PAINT="$mode" -DPB_SETTINGS_DISABLED \
        -c core/runtime/pb-fix37/runtime.c -o "$out/pb_$mode.o"
done

# Neither consumer draws through the painter. Their code and exported
# offset tables must stay identical with both settings of the display flag.
cmp "$out/live_0.o" "$out/live_1.o"
cmp "$out/pb_0.o" "$out/pb_1.o"
echo "AArch64 Live Photo and playback ABI unchanged across both paint modes"
