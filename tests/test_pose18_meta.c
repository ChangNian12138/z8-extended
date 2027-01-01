/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>

#include "z8_pose_meta.h"

typedef struct {
    uint8_t header[Z8_M1U384_HEADER_BYTES];
    Z8M1U384PoseExtHeader extension;
} Bundle;

static const Z8M1U384PoseExtHeader shape = {
    .ext_magic=Z8_M1U384_POSE_EXT_MAGIC, .ext_version=1, .ext_bytes=256,
    .pose_w=48, .pose_h=32, .pose_c=120, .pose_flags=1,
    .pose_out_scale_q24=8585, .off_pose_out=897024, .pose_peak_bytes=1377792,
};

static void check(const Bundle *bundle, size_t bytes, uint32_t q24, int valid) {
    uint32_t c=13, offset=10, scale=41, peak=0;
    assert(z8_pose_meta(bundle, bytes, q24, &c, &offset, &scale, &peak) == valid);
    if (valid) {
        assert(c == 120 && offset == 897024 && scale == 8585 && peak == 1377792);
    } else {
        assert(!c && !offset && !scale && !peak);
    }
}

int main(void) {
    _Static_assert(sizeof(Bundle) == 1280, "v7 header size");
    Bundle bundle = {.extension=shape};
    check(&bundle, sizeof(bundle), 8585, 1);
    check(NULL, sizeof(bundle), 8585, 0);
    check(&bundle, sizeof(bundle)-1, 8585, 0);
    check(&bundle, sizeof(bundle), 8584, 0);
#define INVALID(field, value) do {              \
    bundle.extension.field = (value);           \
    check(&bundle, sizeof(bundle), 8585, 0);    \
    bundle.extension = shape;                   \
} while (0)
    INVALID(ext_magic, 0);
    INVALID(ext_version, 2);
    INVALID(ext_bytes, 128);
    INVALID(pose_c, 121);
    INVALID(pose_w, 12);
    INVALID(pose_h, 31);
    INVALID(pose_flags, 0);
    INVALID(pose_out_scale_q24, 0);
    INVALID(pose_out_scale_q24, 32769);
    INVALID(off_pose_out, 0);
    INVALID(off_pose_out, 897025);
    INVALID(off_pose_out, 0xffffffc0);
    INVALID(off_pose_out, 892864);
    INVALID(off_pose_out, 1377792-64);
    INVALID(pose_peak_bytes, 0);
    INVALID(pose_peak_bytes, 3335872);
    INVALID(off_pose_stem, 0xFFFFFFE0u);
    INVALID(off_pose_down1, 1377792u);
    INVALID(off_pose_down2, 1377792u);
    INVALID(off_pose_sum24, 1377792u);
    INVALID(off_pose_up1, 1377792u);
    INVALID(off_pose_sum48, 0xFFFFFFE0u);
    INVALID(off_pose_stem, 16u);
#undef INVALID
    /* Verify NULL peak pointer is handled safely */
    {
        uint32_t c = 0, offset = 0, scale = 0;
        assert(z8_pose_meta(&bundle, sizeof(bundle), 8585, &c, &offset, &scale, NULL) == 1);
    }
    check(&bundle, sizeof(bundle), 8585, 1);
    puts("Pose18 extension shape, scale and workspace checks passed");
    return 0;
}
