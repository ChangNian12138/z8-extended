/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_IMENU_STORE_H
#define Z8_IMENU_STORE_H
#include <stdint.h>

typedef uint8_t Assignments[4][2][12];
typedef struct {
    uint32_t magic, seq, crc;
    Assignments values;
} Settings;
_Static_assert(sizeof(Settings) == 108, "IMGRID v1 record");
#define GRID_MAGIC 0x31474d49u

/* Single worker. Read returns 1 for a validated snapshot, 0 for a blank
 * store and -1 while unavailable. Write returns 1 only after readback. */
typedef int (*ImenuStore)(Settings *s, int write);
/* Registered and invoked only on the feature worker. */
typedef int (*ImenuValidate)(Settings *);
typedef void (*ImenuUpdate)(ImenuStore);
void z8_imenu_bind(ImenuValidate validate, ImenuUpdate update);
int z8_imenu_validate(Settings *settings);
void z8_imenu_update(ImenuStore store);
#endif
