/* SPDX-License-Identifier: GPL-3.0-only
 * Host stand-ins for the C 3.11 ROM calls and DRAM words used by ext_menu_ui.c.
 * Selected with -DZ8_MENU_SIM. Never part of a firmware build. */
#ifndef Z8_MENU_SIM_H
#define Z8_MENU_SIM_H
#include <stdint.h>
void    *menu_sim_rom(uint64_t address);  /* host function for a ROM entry */
uint64_t menu_sim_mem(uint64_t address);  /* host address for a DRAM word or ROM table */
#define FN(address, type) ((type)menu_sim_rom(UINT64_C(address)))
#define ADDR(address)     menu_sim_mem(UINT64_C(address))
#endif
