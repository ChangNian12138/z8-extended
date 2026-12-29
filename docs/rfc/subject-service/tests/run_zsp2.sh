#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Optional. $1 = directory with the ZSP2 reader (zsp2.h), $2 = FurryKON .ZSP with the stable ID.
set -eu
D=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d)
trap 'rm -f "$T/zsp2"; rmdir "$T"' EXIT
clang -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$D/include" -I"${1:?reader directory}" "$D/tests/zsp2_file.c" -o "$T/zsp2"
"$T/zsp2" "${2:?ZSP file}"
