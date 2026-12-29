/* SPDX-License-Identifier: GPL-3.0-only
 * EXPEED 7 Subject Service | EXPLORATORY, RFC v0.2, source revision 5.
 * Not part of the first version. Bookkeeping for a native runtime that a trusted
 * loader placed in memory after boot. Called from the service worker only.
 * The loader has already checked origin, interface version, digest, relocation
 * and instruction caches on every core. A subject pack can never supply code. */
#ifndef E7_RUNTIME_REGISTRY_V0_H
#define E7_RUNTIME_REGISTRY_V0_H
#include "e7_subject_service_v0.h"
typedef struct {
    const E7Runtime *runtime;   /* NULL: free entry */
    uint64_t image;             /* loader handle of the code, 0 for a built-in runtime */
    uint32_t refs;              /* one per prepared or adopted instance */
    uint32_t retired;           /* no longer offered, still callable by its instances */
} E7Registered;

static inline int e7_same_key(const char *a, const char *b) {
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
/* Adding never activates anything and never replaces a runtime, built-in or not. */
static inline int32_t e7_registry_add(E7Registered *t, uint32_t n, const E7Runtime *r, uint64_t image) {
    E7Registered *slot=NULL;
    if (!t || !e7_runtime_ok(r)) return E7_REJECT;
    for (uint32_t i=0; i<n; ++i) {
        if (!t[i].runtime) { if (!slot) slot=&t[i]; }
        else if (e7_same_key(t[i].runtime->key,r->key) || (image && t[i].image==image)) return E7_REJECT;
    }
    if (!slot) return E7_BUSY;
    *slot=(E7Registered){r,image,0,0};
    return E7_OK;
}
/* Take a reference before prepare or adopt. NULL: unknown or being unloaded. */
static inline E7Registered *e7_registry_hold(E7Registered *t, uint32_t n, const char *key) {
    for (uint32_t i=0; t && key && i<n; ++i)
        if (t[i].runtime && !t[i].retired && t[i].refs!=UINT32_MAX && e7_same_key(t[i].runtime->key,key)) {
            ++t[i].refs;
            return &t[i];
        }
    return NULL;
}
/* After deactivate has returned, or after a prepare that failed. */
static inline void e7_registry_drop(E7Registered *r) { if (r && r->refs) --r->refs; }
/* Stop offering it. The service then switches away as for any other change. */
static inline int32_t e7_registry_retire(E7Registered *r) {
    if (!r || !r->runtime || !r->image) return E7_REJECT;   /* built-in code stays */
    r->retired=1;
    return E7_OK;
}
/* On E7_OK the loader may close the hooks and free *image. */
static inline int32_t e7_registry_remove(E7Registered *r, uint64_t *image) {
    if (!r || !r->runtime || !r->image || !image) return E7_REJECT;
    if (!r->retired || r->refs) return E7_BUSY;
    *image=r->image;
    *r=(E7Registered){0};
    return E7_OK;
}
#endif
