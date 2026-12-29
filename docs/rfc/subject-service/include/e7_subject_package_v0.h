/* SPDX-License-Identifier: GPL-3.0-only
 * EXPEED 7 Subject Package | RFC v0.2, source revision 5 | internal C11 view.
 * Created only by a trusted resolver. Never serialize pointers onto a card.
 */
#ifndef E7_SUBJECT_PACKAGE_V0_H
#define E7_SUBJECT_PACKAGE_V0_H
#include <stdint.h>
#include <stddef.h>
#define E7_PACKAGE_REV 5u
enum { E7_APPEND=1, E7_ENHANCE=2 };
enum { E7_PHOTO=1u, E7_MOVIE=2u };
/* INTERNAL: writable storage in the body that can be rebuilt from a card. It is
 * checked like a card file and is never the recovery source. */
enum { E7_SOURCE_CARD=1, E7_SOURCE_NATIVE=2, E7_SOURCE_FACTORY=3, E7_SOURCE_INTERNAL=4 };
enum { E7_IN_NATIVE=0, E7_IN_GLOBAL=1, E7_IN_CROP=2, E7_IN_LAYER0=3 };
enum { E7_ENGINE_NATIVE=0, E7_ENGINE_IPU=1, E7_ENGINE_CORE2=2 };
typedef struct {
    const char *role, *format, *layout, *semantics;
    uint32_t engine, input, width, height;  /* 0x0 only for E7_IN_NATIVE (incl. pure-data tables) */
    uint32_t source, required;
    uint64_t asset;             /* resolved immutable handle (file or verified sub-entry); 0 if optional & absent */
    uint64_t bytes;             /* resolved asset size, not a trusted card length */
} E7Model;
typedef struct {
    const char *id, *revision;  /* display only. NULL if the source carries no text (ZSP2) */
    const char *base, *runtime;
    uint32_t id_key;            /* CRC32 of the stable ID. A lookup key, not an identity proof */
    uint64_t content;           /* resolver tag of the exact asset set. Changes with any weight update */
    uint32_t presentation, modes, model_count;
    const E7Model *models;      /* all roles including absent optional roles */
    uint64_t display, policy;   /* opaque local handles, 0 inherits native defaults */
    uint64_t generation;        /* snapshot identity, includes policy and model set */
} E7Package;
typedef struct {
    uint32_t revision, bytes, max_models;
    int32_t (*validate_role)(void *, const E7Model *);
    int32_t (*validate_set)(void *, const E7Package *, uint32_t mode);
    void *ctx;
} E7Validator;

static inline int e7_text(const char *s) { return s && *s; }
static inline int e7_model_ok(const E7Model *m) {
    if (!m || !e7_text(m->role) || !e7_text(m->format) || !e7_text(m->layout) ||
        !e7_text(m->semantics) || m->engine>E7_ENGINE_CORE2 || m->input>E7_IN_LAYER0 ||
        m->required>1 || m->source<E7_SOURCE_CARD || m->source>E7_SOURCE_INTERNAL) return 0;
    if (m->input==E7_IN_NATIVE ? !m->width!=!m->height : !m->width || !m->height) return 0;
    return m->asset ? m->bytes!=0 : !m->required && !m->bytes;
}
/* Structural gate plus registered validators. validate_set enforces the
 * complete required role list, pairing and policy. */
static inline int e7_package_ok(const E7Package *p, uint32_t mode, const E7Validator *v) {
    if (!p || !v || v->revision!=E7_PACKAGE_REV || v->bytes!=sizeof(*v) ||
        !v->validate_role || !v->validate_set || !p->generation || !p->id_key || !p->content ||
        (p->id && !*p->id) || (p->revision && !*p->revision) ||
        !e7_text(p->runtime) || !e7_text(p->base) ||
        (p->presentation!=E7_APPEND && p->presentation!=E7_ENHANCE) ||
        (mode!=E7_PHOTO && mode!=E7_MOVIE) || !(p->modes & mode) ||
        (p->modes & ~(E7_PHOTO|E7_MOVIE)) || p->model_count>v->max_models ||
        (p->model_count && !p->models)) return 0;
    for (uint32_t i=0; i<p->model_count; ++i) {
        const E7Model *m=&p->models[i];
        if (!e7_model_ok(m) || (m->asset && v->validate_role(v->ctx,m)!=0)) return 0;
    }
    return v->validate_set(v->ctx,p,mode)==0;
}
#endif
