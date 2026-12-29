/* SPDX-License-Identifier: GPL-3.0-only
 * EXPEED 7 | single-model ZSP2 to E7Package, RFC v0.2, source revision 5.
 * The input is the result of a full ZSP2 check (header CRC, layout, EOF,
 * parameter CRC and FP16 rules). The wire format does not change.
 */
#ifndef E7_ZSP2_ADAPTER_V0_H
#define E7_ZSP2_ADAPTER_V0_H
#include "e7_subject_package_v0.h"
#define E7_RUNTIME_BASIC "basic"
typedef struct {
    uint32_t id_key, header_crc, parameter_crc, parameter_bytes, parts;
    uint16_t model;
} E7Zsp2;
/* One row per layout the Port has qualified. */
typedef struct {
    uint16_t model;
    uint32_t parameter_bytes, width, height;
    const char *layout, *base;
} E7Zsp2Layout;
/* Built-in strategies, listed by the trusted build. No weight digest here:
 * new weights for the same subject, layout and part map keep their strategy. */
typedef struct {
    uint32_t id_key, parts;
    uint16_t model;
    const char *runtime;
} E7Binding;

static inline const char *e7_zsp2_runtime(const E7Zsp2 *z, const E7Binding *b, size_t n) {
    for (size_t i=0; z && b && i<n; ++i)
        if (b[i].id_key==z->id_key && b[i].model==z->model && b[i].parts==z->parts)
            return b[i].runtime;
    return E7_RUNTIME_BASIC;
}
/* m must live as long as p. Returns 1 on success and leaves both untouched otherwise. */
static inline int e7_zsp2_package(const E7Zsp2 *z, const E7Zsp2Layout *l, size_t layouts,
                                  const E7Binding *b, size_t bindings, uint64_t asset,
                                  uint64_t display, uint64_t policy, uint64_t generation,
                                  E7Model *m, E7Package *p) {
    if (!z || !l || !m || !p || !asset || !generation || !z->id_key || !z->parameter_crc) return 0;
    size_t i=0;
    while (i<layouts && (l[i].model!=z->model || l[i].parameter_bytes!=z->parameter_bytes)) ++i;
    if (i==layouts) return 0;
    *m=(E7Model){"main","zsp2-f16",l[i].layout,"zsp2-parts-v1",E7_ENGINE_IPU,E7_IN_GLOBAL,
                 l[i].width,l[i].height,E7_SOURCE_CARD,1,asset,z->parameter_bytes};
    *p=(E7Package){.base=l[i].base,.runtime=e7_zsp2_runtime(z,b,bindings),.id_key=z->id_key,
                   .content=(uint64_t)z->header_crc<<32|z->parameter_crc,
                   .presentation=E7_APPEND,.modes=E7_PHOTO|E7_MOVIE,.model_count=1,.models=m,
                   .display=display,.policy=policy,.generation=generation};
    return 1;
}
#endif
