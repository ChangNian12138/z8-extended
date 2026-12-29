#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Compile the portable runtime with the freestanding camera adapter. No ROM needed.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/ui_paths.sh"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT

flags=(--target=aarch64-none-elf -mcpu=cortex-a53 -ffreestanding -fno-builtin
       -mno-outline-atomics -mstrict-align -Oz -DZ8_UI_DIRECT_PAINT=1
       -I"$UI_ROOT/sdk" -I"$ROOT/core/ui" -I"$ROOT/core/display/include"
       -I"$ROOT/core/include" -I"$ROOT/core/overlays")
sources=("$UI_ROOT"/runtime/*.c "$UI_ROOT"/plugins/*/*.c "$UI_ROOT/examples/marker.c"
         "$ROOT"/core/ui/z8_present_{native,scene}.c "$ROOT/core/overlays/z8_focus_scene.c"
         "$ROOT"/core/display/{display_profile,fx_glyph_export,memory,native_display,scene}.c)
for src in "${sources[@]}"; do
    "${CC:-clang}" "${flags[@]}" -std=c11 -mgeneral-regs-only -Wall -Wextra -Werror \
        -c "$src" -o "$out/$(basename "$src").o"
done
"${CC:-clang}" "${flags[@]}" -c "$ROOT/core/display/native_vg_call.S" -o "$out/path.o"
"${LD_LLD:-ld.lld}" -r "$out"/*.o -o "$out/combined.elf"
"${LLVM_NM:-llvm-nm}" --undefined-only "$out/combined.elf" >"$out/imports"
# A full firmware link supplies playback surface selection and libc primitives.
if grep -Ev ' (pb_output_[a-z_]+|memcpy|memset|memmove|memcmp)$' "$out/imports"; then
    echo "Unexpected AArch64 imports" >&2
    exit 1
fi
echo "AArch64 UI runtime, plugins and native OpenVG adapter linked"
