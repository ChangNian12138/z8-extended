/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_POSE_META_H
#define Z8_POSE_META_H
/* The two processors also declare their own output boxes. Keep the DSP
 * types private here so their names do not collide with Slot 36 on ARM. */
#define z8_elf2_out_box       z8_pose_dsp_out_box
#define Z8Elf2OutBox          Z8PoseDspOutBox
#define z8_m1_u384_dual_result z8_pose_dsp_dual_result
#define Z8M1U384DualResult    Z8PoseDspDualResult
#include "../face-priority/xm6_neupro/src/z8_m1_u384_xm6_runtime.h"
#undef Z8M1U384DualResult
#undef z8_m1_u384_dual_result
#undef Z8Elf2OutBox
#undef z8_elf2_out_box

/* Use the same BC2X record as the DSP. Pose is optional and no guessed
 * output location is valid when this record is missing or malformed. */
static inline int z8_pose_meta(const volatile void *bundle, uint32_t bytes,
                               uint32_t expected_q24, uint32_t *channels,
                               uint32_t *offset, uint32_t *scale, uint32_t *peak)
{
    *channels = *offset = *scale = 0u;
    if (!bundle || bytes < Z8_M1U384_HEADER_BYTES + Z8_M1U384_POSE_EXT_BYTES) return 0;
    const volatile Z8M1U384PoseExtHeader *ext =
        (const volatile Z8M1U384PoseExtHeader *)((uintptr_t)bundle + Z8_M1U384_HEADER_BYTES);
    if (ext->ext_magic != Z8_M1U384_POSE_EXT_MAGIC || ext->ext_version != 1u ||
        ext->ext_bytes != sizeof(*ext) || ext->pose_c != Z8_M1U384_POSE_CHANNELS ||
        ext->pose_w != 48u || ext->pose_h != 32u || ext->pose_flags != 1u) return 0;
    uint32_t q24 = ext->pose_out_scale_q24;
    uint32_t out = ext->off_pose_out;
    uint32_t size = ext->pose_peak_bytes;
    const uint32_t s3_bytes     = 64u * 32u * 48u * 2u;
    const uint32_t stem_bytes   = s3_bytes + 48u * 2u;
    const uint32_t down1_bytes  = 64u * 16u * 24u * 2u + 24u * 2u;
    const uint32_t down2_bytes  = 64u * 8u * 12u * 2u;
    const uint32_t feat24_bytes = 64u * 16u * 24u * 2u;
    const uint32_t output_bytes = Z8_M1U384_POSE_CHANNELS * 48u * 32u * 2u;
    uint32_t off_stem  = ext->off_pose_stem;
    uint32_t off_down1 = ext->off_pose_down1;
    uint32_t off_down2 = ext->off_pose_down2;
    uint32_t off_sum24 = ext->off_pose_sum24;
    uint32_t off_up1   = ext->off_pose_up1;
    uint32_t off_sum48 = ext->off_pose_sum48;
    /* The input plane occupies the overlay through byte 892927. */
    if (q24 == 0u || q24 > 32768u || q24 != expected_q24 ||
        size < Z8_M1_ARENA_REQUIRED_BYTES || size > Z8_M1U384_CDNN_HEAP_BYTES - 64u ||
        ((off_stem | off_down1 | off_down2 | off_sum24 | off_up1 | off_sum48) & 31u) != 0u ||
        off_stem  > size - stem_bytes ||
        off_down1 > size - down1_bytes ||
        off_down2 > size - down2_bytes ||
        off_sum24 > size - feat24_bytes ||
        off_up1   > size - feat24_bytes ||
        off_sum48 > Z8_M1_OFF_BUF_S3_OUT - s3_bytes ||
        (out & 63u) || out < 892928u || out > size - output_bytes) return 0;
    *scale = q24;
    *channels = Z8_M1U384_POSE_CHANNELS;
    *offset = out;
    if (peak && size > *peak) *peak = size;
    return 1;
}
#endif
