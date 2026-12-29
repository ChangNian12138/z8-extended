#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d)
trap 'rm -f "$T/contracts" "$T/eyes" "$T/furrykon" "$T/switching"; rmdir "$T"' EXIT
for h in include/*.h; do
    printf '#include "%s"\n' "$h" | clang -std=c11 -Werror -Wall -Wextra -pedantic -x c -fsyntax-only -
    printf '#include "%s"\n' "$h" | clang --target=aarch64-none-elf -ffreestanding -std=c11 -Werror -Wall -Wextra -pedantic -x c -fsyntax-only -
done
for name in contracts eyes furrykon switching; do
    clang -std=c11 -Werror -Wall -Wextra -pedantic -Iinclude -fsanitize=address,undefined \
        -fno-sanitize-recover=all "tests/$name.c" -o "$T/$name"
    "$T/$name"
done
echo 'PASS: seven C11 headers, host and AArch64 syntax, contracts, eye pairs, FurryKON and switching'
