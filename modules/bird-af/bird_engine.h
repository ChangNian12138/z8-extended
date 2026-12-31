/* SPDX-License-Identifier: GPL-3.0-only */

#ifndef BIRD_ENGINE_H
#define BIRD_ENGINE_H

#include <stdint.h>
#include "rules/bird.h"

struct bird_engine { uintptr_t mem, file; uint32_t mem_dsp, file_dsp; };

uint32_t bird_engine_finder(void);
int bird_engine_open(struct bird_engine *e, uint32_t room);
int bird_engine_run(const struct bird_engine *e, int part, const struct bird_net_part *p);
void bird_engine_close(void);

static inline uint32_t bird_engine_part(uintptr_t file, int part) { return ((const volatile uint32_t *)file)[32 + 16 * part]; }

#endif
