/* SPDX-License-Identifier: GPL-3.0-only */
/* Reject disabled model families before any file or staging access. */
#include <assert.h>
#include <stddef.h>
#include "z8_ai_async_loader.h"

int main(void) {
    Z8AiHubState hub = {.magic = Z8_AI_HUB_MAGIC};
    for (unsigned sid = 0; sid <= Z8_AI_SLOT_VEHICLE750; ++sid) {
        int allowed = 0;
#ifdef Z8_WITH_BIRD_AF
        if (sid == Z8_AI_SLOT_BIRD744) allowed = 1;
#endif
#ifndef Z8_NO_AI_AF
        if (sid >= Z8_AI_SLOT_LEGACY_COUNT) allowed = 1;
#endif
#ifndef Z8_NO_FACE_PRIORITY
        if (sid > Z8_AI_SLOT_BIRD744 && sid < Z8_AI_SLOT_LEGACY_COUNT) allowed = 1;
#endif
        /* The hub has no staging allocation. Only a selected model is
         * allowed to get as far as checking its DMA buffer. */
        int rc = z8_ai_loader_start_slot(&hub, NULL, (z8_ai_slot_id_t)sid, 'A', 0, 0);
        assert(rc == -(int)(allowed ? Z8_AI_ERR_BOUNCE_UNALIGNED : Z8_AI_ERR_BAD_ARG));
        assert(hub.loader_state == Z8_AI_LDR_IDLE);
    }
    return 0;
}
