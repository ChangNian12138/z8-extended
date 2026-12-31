#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Source from a Bash build or test driver. An explicit override is for development.
z8_extended_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ui_path="${Z8_UI_ROOT:-$z8_extended_root/ui}"
if [[ ! -f "$ui_path/sdk/z8_backend.h" || ! -f "$ui_path/runtime/z8_refresh.c" ]]; then
    echo "Missing z8-ui SDK. Run git submodule update --init -- ui or set Z8_UI_ROOT." >&2
    return 1
fi
UI_ROOT="$(cd "$ui_path" && pwd)"
if [[ -z "${Z8_UI_ROOT:-}" ]]; then
    pin="$(git -C "$z8_extended_root" ls-files --stage -- ui | awk '$1=="160000" {print $2}')"
    actual="$(git -C "$UI_ROOT" rev-parse --verify HEAD)"
    if [[ -z "$pin" || "$actual" != "$pin" ]] ||
       ! git -C "$UI_ROOT" diff --quiet HEAD --; then
        echo "The UI checkout differs from the pinned commit. For local edits set Z8_UI_ROOT explicitly." >&2
        return 1
    fi
fi
