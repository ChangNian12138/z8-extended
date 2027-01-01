/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_zf_grain.h"
/* Read-only 16-entry IEEE 802.3 CRC32 nibble table (64 B in .rodata). */
static const uint32_t k_crc32_nibble[16] = {
    0x00000000U, 0x1DB71064U, 0x3B6E20C8U, 0x26D930ACU,
    0x76DC4190U, 0x6B6B51F4U, 0x4DB26158U, 0x5005713CU,
    0xEDB88320U, 0xF00F9344U, 0xD6D6A3E8U, 0xCB61B38CU,
    0x9B64C2B0U, 0x86D3D2D4U, 0xA00AE278U, 0xBDBDF21CU
};

uint32_t z8_zf_grain_crc32_update(uint32_t crc, const void *data, size_t bytes)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c = ~crc;
    for (size_t i = 0U; i < bytes; ++i) {
        uint8_t b = p[i];
        c = k_crc32_nibble[(c ^ b) & 0x0FU] ^ (c >> 4);
        c = k_crc32_nibble[(c ^ (b >> 4)) & 0x0FU] ^ (c >> 4);
    }
    return ~c;
}
