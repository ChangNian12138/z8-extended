/* SPDX-License-Identifier: GPL-3.0-only
 * Zero-overhead scalar stub linked when the optional `video-dual-card`
 * module is disabled (such as `bird-only` builds).
 *
 * Guarantees zero movie recording ROM hooks (0x40728304, 0x4071f7d8,
 * 0x4072986c remain 100% stock Nikon C3.11) while resolving optional
 * presence queries with zero writable globals.
 */
#include <stdint.h>

int z8_vdc_enabled(void) {
    return 0;
}
