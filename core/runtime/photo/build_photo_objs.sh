#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Standalone builder for the common EL1 photo pipeline and optional FilmSim.
# The command line accepts the same selection flags as the core objects.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
SRC="${FILMSIM_SRC:-$REPO_ROOT/modules/filmsim-hdf/src}"
SRC_FIX37="${SRC_FIX37_DIR:-$REPO_ROOT/modules/live-photo/src}"
LAYER0_DIR="${LAYER0_DIR:-$REPO_ROOT/core/layer0}"
LUT_CORE_DIR="${LUT_CORE_DIR:-$REPO_ROOT/core/runtime/lut}"
LUT_MENU_DIR="${LUT_MENU_DIR:-$REPO_ROOT/modules/lut-3d/lut_menu}"
CORE_INC="${CORE_INC_DIR:-$REPO_ROOT/core/include}"
DISPLAY_INC="${DISPLAY_INC_DIR:-$REPO_ROOT/core/display/include}"
OUT="${OUT_DIR:-$REPO_ROOT/build/photo-objects}"
CC="${CC:-clang-21}"

mkdir -p "$OUT"

COMMON_FLAGS=(
  -DZ8_PHOTO_PIPELINE=1
  "$@"
  --target=aarch64-none-elf
  -Os
  -std=c11
  -ffreestanding
  -fno-builtin
  -fno-stack-protector
  -fno-unwind-tables
  -fno-asynchronous-unwind-tables
  -ffunction-sections
  -fdata-sections
  -mstrict-align
  -mno-outline-atomics
  -Wall
  -Wextra
  -Werror
  -I"$SRC_FIX37"
  -I"$SRC_FIX37/codec/freestanding"
  -I"$CORE_INC"
  -I"$DISPLAY_INC"
  -I"$LAYER0_DIR"
  -I"$LUT_CORE_DIR"
  -I"$LUT_MENU_DIR"
  -I"$SRC/include"
  -I"$SRC/hdf"
  -I"$SRC/zf_grain"
  -I"$SRC/pipeline"
  -I"$SRC/photo"
  -I"$SRC/runtime"
  -I"$SRC/xm6"
)

SCALAR_FLAGS=(
  "${COMMON_FLAGS[@]}"
  -mcpu=cortex-a53
  -Oz
  -moutline
  -mgeneral-regs-only
  -DHDF_SCALAR
  -DZF_GRAIN_SCALAR
)

PHOTO="$SCRIPT_DIR"
SCALAR_UNITS=(
  "03:$PHOTO/photo_crc.c"
  "08:$PHOTO/z8_filmsim_pipeline.c"
  "10:$PHOTO/z8_hdf_async.c"
  "13:$PHOTO/z8_photo_source.c"
  "14:$PHOTO/filmsim_runtime.c"
  "15:$PHOTO/z8_native_filmsim_photo.c"
  "16:$PHOTO/z8_native_photo_platform.c"
  "17:$PHOTO/photo_hooks.c"
  "18:$PHOTO/photo_hooks.S"
  "20:$PHOTO/z8_xm6_bridge.c"
)
NEON_UNITS=("04:$PHOTO/photo_copy.c")
film=1
for flag in "$@"; do
  [[ "$flag" != "-DZ8_NO_FILMSIM_HDF=1" ]] || film=0
done
if [[ "$film" == 1 ]]; then
  SCALAR_UNITS+=(
    "01:$SRC/hdf/z8_hdf.c"
    "06:$SRC/zf_grain/z8_zf_grain.c"
    "09:$SRC/pipeline/z8_filmsim_stage_hdf.c"
    "11:$SRC/pipeline/z8_filmsim_stage_grain.c"
    "12:$SRC/pipeline/z8_filmsim_assets.c"
  )
  NEON_UNITS+=("02:$SRC/hdf/z8_hdf_kernels.c" "07:$SRC/zf_grain/z8_zf_grain_kernels.c")
fi

pids=()
: >"$OUT/filmsim.list"
for entry in "${SCALAR_UNITS[@]}" "${NEON_UNITS[@]}"; do
  idx="${entry%%:*}"
  src="${entry#*:}"
  prefix=filmsim
  if [[ "$src" == "$PHOTO/"* ]]; then prefix=photo; fi
  object="${prefix}_${idx}-${src##*/}.o"
  printf '%s\n' "$object" >>"$OUT/filmsim.list"
  case "$idx" in
    02|04|07) flags=("${COMMON_FLAGS[@]}" -mcpu=cortex-a53 -moutline) ;;
    14|20) flags=("${SCALAR_FLAGS[@]}" -mllvm -inline-threshold=0) ;;
    *) flags=("${SCALAR_FLAGS[@]}") ;;
  esac
  "$CC" "${flags[@]}" -c "$src" -o "$OUT/$object" &
  pids+=($!)
done

fail=0
for pid in "${pids[@]}"; do
  wait "$pid" || fail=1
done
if [[ "$fail" -ne 0 ]]; then exit 1; fi
echo "Built ${#pids[@]} photo pipeline objects in $OUT (FilmSim=$film)"
