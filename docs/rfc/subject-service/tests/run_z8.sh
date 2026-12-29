#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Optional. Supply a local z8-extended checkout as argument 1 (defaults to ../../.. in-tree).
set -eu
D=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
if [ $# -ge 1 ]; then
  Z=$1
elif [ -f "$D/../../../modules/bird-af/rules/bird_rules.c" ]; then
  Z=$(CDPATH='' cd "$D/../../.." && pwd)
else
  echo "supply z8-extended source root" >&2
  exit 1
fi
T=$(mktemp -d)
trap 'rm -f "$T/bridge"; rmdir "$T"' EXIT
cd "$Z"
"${CC:-clang}" -std=gnu11 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -DV71R7_HOST_TEST=1 -DZ8_BODYNP_HOST_TEST=1 -DZ8_BHC_STANDALONE_NEON=1 \
  -I"$D/include" -Icore/include -Imodules/bird-af/rules -Imodules/ai-af \
  -Imodules/face-priority -Imodules/face-priority/bodynp -Imodules/face-priority/include \
  "$D/tests/z8_bridge.c" modules/bird-af/rules/bird_rules.c modules/bird-af/rules/bird_focus.c \
  modules/face-priority/p0_reid_body_fsm.c modules/face-priority/bodynp/z8_bodynp_runtime.c \
  modules/face-priority/bodynp/z8_bodynp_neon.c modules/ai-af/z8_hd_crop.c \
  modules/ai-af/z8_hd_crop_neon.c -lm -o "$T/bridge"
"$T/bridge"
