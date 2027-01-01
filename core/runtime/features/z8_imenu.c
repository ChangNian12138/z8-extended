/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_imenu.h"

/* Keep DRAM access in the same code model as the other feature state.
 * Some consumers are compiled for a short address range. */
static uint32_t overlay_mask;
static int editing;

void z8_imenu_set_editing(int kind)
{
    __atomic_store_n(&editing, kind, __ATOMIC_RELEASE);
}

int z8_imenu_editing(void)
{
    return __atomic_load_n(&editing, __ATOMIC_ACQUIRE);
}

/* The native cache is restored to the upper twelve between redraws.
 * Retain the extra S&Q icon handles for the deferred GUI repaint. */
static uintptr_t video_icons[12];

void z8_imenu_set_video_icon(unsigned index, uintptr_t icon)
{
    if (index < 12)
        __atomic_store_n(video_icons + index, icon, __ATOMIC_RELEASE);
}

uintptr_t z8_imenu_video_icon(unsigned index)
{
    return index < 12 ? __atomic_load_n(video_icons + index, __ATOMIC_ACQUIRE) : 0;
}

void z8_imenu_set_overlay(uint32_t mask, uint32_t modules)
{
    __atomic_store_n(&overlay_mask, mask | ((modules & mask) << 16), __ATOMIC_RELEASE);
}

int z8_imenu_overlay(uint32_t index)
{
    uint32_t bits = __atomic_load_n(&overlay_mask, __ATOMIC_ACQUIRE);
    if (index >= 12 || !(bits & (1u << index)))
        return Z8_IMENU_ORIGINAL;
    return bits & (1u << (16 + index)) ? Z8_IMENU_MODULE : Z8_IMENU_NATIVE;
}

#include "z8_imenu_store.h"

static ImenuValidate check_settings;
static ImenuUpdate update_grid;

void z8_imenu_bind(ImenuValidate validate, ImenuUpdate update)
{
    check_settings = validate;
    update_grid = update;
}

int z8_imenu_validate(Settings *settings)
{
    return check_settings && check_settings(settings);
}

void z8_imenu_update(ImenuStore store)
{
    /* No consumer means no controller access, even on a cardless boot. */
    if (update_grid && check_settings)
        update_grid(store);
}
