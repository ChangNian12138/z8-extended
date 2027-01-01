/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 Feature-Zone Module: Pure-Integer V4 18-Keypoint Pose Decoder.
 * Fixed-point decoder for the 120-channel keypoint tensor.
 * (q24 = 8585, PEAK = 0.24 -> cut[HEAT] = -2252, Q15 fallback clamp).
 * ZERO FP, ZERO SIMD, ZERO .data, ZERO heap, ZERO fixed VAs.
 */
#include "z8_pose18_abi.h"

static const z8_pose18_cfg_t k_pose18_default_cfg = {
    8585,
    { -6210, -2709, 157, 875, 1846, -2252, -4293 },
    {
        16384u, 16640u, 16896u, 17151u, 17407u, 17661u, 17916u, 18169u, 18421u, 18673u, 18923u, 19173u,
        19420u, 19667u, 19912u, 20155u, 20397u, 20636u, 20874u, 21110u, 21344u, 21575u, 21804u, 22031u,
        22255u, 22477u, 22696u, 22913u, 23127u, 23338u, 23547u, 23753u, 23955u, 24155u, 24352u, 24546u,
        24737u, 24925u, 25110u, 25292u, 25471u, 25646u, 25819u, 25988u, 26155u, 26318u, 26479u, 26636u,
        26790u, 26941u, 27090u, 27235u, 27377u, 27516u, 27653u, 27786u, 27917u, 28045u, 28169u, 28292u,
        28411u, 28528u, 28642u, 28753u, 28862u, 28968u, 29072u, 29173u, 29272u, 29368u, 29462u, 29554u,
        29644u, 29731u, 29816u, 29899u, 29979u, 30058u, 30135u, 30210u, 30282u, 30353u, 30422u, 30489u,
        30555u, 30618u, 30680u, 30740u, 30799u, 30856u, 30912u, 30966u, 31018u, 31069u, 31119u, 31167u,
        31214u, 31260u, 31304u, 31347u, 31389u, 31430u, 31469u, 31508u, 31545u, 31581u, 31616u, 31651u,
        31684u, 31716u, 31747u, 31778u, 31807u, 31836u, 31864u, 31891u, 31917u, 31943u, 31968u, 31992u,
        32015u, 32038u, 32060u, 32081u, 32102u, 32122u, 32141u, 32160u, 32179u, 32196u, 32214u, 32231u,
        32247u, 32263u, 32278u, 32293u, 32307u, 32321u, 32335u, 32348u, 32361u, 32373u, 32385u, 32397u,
        32408u, 32419u, 32430u, 32440u, 32450u, 32460u, 32469u, 32478u, 32487u, 32496u, 32504u, 32512u,
        32520u, 32527u, 32535u, 32542u, 32549u, 32555u, 32562u, 32568u, 32574u, 32580u, 32586u, 32592u,
        32597u, 32602u, 32607u, 32612u, 32617u, 32622u, 32626u, 32630u, 32635u, 32639u, 32643u, 32647u,
        32650u, 32654u, 32657u, 32661u, 32664u, 32667u, 32670u, 32673u, 32676u, 32679u, 32682u, 32684u,
        32687u, 32689u, 32692u, 32694u, 32696u, 32699u, 32701u, 32703u, 32705u, 32707u, 32709u, 32711u,
        32712u, 32714u, 32716u, 32717u, 32719u, 32720u, 32722u, 32723u, 32725u, 32726u, 32727u, 32728u,
        32730u, 32731u, 32732u, 32733u, 32734u, 32735u, 32736u, 32737u, 32738u, 32739u, 32740u, 32741u,
        32742u, 32742u, 32743u, 32744u, 32745u, 32745u, 32746u, 32747u, 32747u, 32748u, 32749u, 32749u,
        32750u, 32750u, 32751u, 32752u, 32752u, 32753u, 32753u, 32753u, 32754u, 32754u, 32755u, 32755u,
        32756u, 32756u, 32756u, 32757u, 32757u, 32757u, 32758u, 32758u, 32758u, 32759u, 32759u, 32759u,
        32759u, 32760u, 32760u, 32760u, 32760u, 32761u, 32761u, 32761u, 32761u, 32762u, 32762u, 32762u,
        32762u, 32762u, 32762u, 32763u, 32763u, 32763u, 32763u, 32763u, 32763u, 32764u, 32764u, 32764u,
        32764u, 32764u, 32764u, 32764u, 32764u, 32765u, 32765u, 32765u, 32765u, 32765u, 32765u, 32765u,
        32765u, 32765u, 32765u, 32765u, 32766u, 32766u, 32766u, 32766u, 32766u, 32766u, 32766u, 32766u,
        32766u, 32766u, 32766u, 32766u, 32766u, 32766u, 32766u, 32766u, 32767u, 32767u, 32767u, 32767u,
        32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u,
        32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u,
        32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32767u, 32768u, 32768u, 32768u, 32768u, 32768u,
        32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u,
        32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u, 32768u,
        32768u
    },
    {
        3263u, 3366u, 3473u, 3584u, 3697u, 3815u, 3936u, 4061u, 4190u, 4323u,
        4460u, 4601u, 4747u, 4898u, 5054u, 5214u, 5380u, 5550u, 5726u, 5908u,
        6096u, 6289u, 6489u, 6695u, 6907u, 7127u, 7353u, 7586u, 7827u, 8076u,
        8332u, 8596u, 8869u, 9151u, 9441u, 9741u, 10050u, 10369u, 10698u, 11038u,
        11388u, 11750u, 12123u, 12508u, 12905u, 13314u, 13737u, 14173u, 14623u, 15087u,
        15566u, 16060u, 16570u, 17096u, 17639u, 18199u, 18776u, 19372u, 19987u, 20622u,
        21276u, 21952u, 22649u, 23368u, 24109u, 24875u, 25664u, 26479u, 27319u, 28187u,
        29081u, 30005u, 30957u, 31940u, 32954u, 34000u, 35079u, 36192u, 37341u, 38527u,
        39750u, 41011u, 42313u, 43656u, 45042u, 46472u, 47947u, 49469u, 51039u, 52660u,
        54331u, 56056u, 57835u, 59671u, 61565u, 63520u, 65536u, 67616u, 69763u, 71977u,
        74262u, 76619u, 79052u, 81561u, 84150u, 86821u, 89577u, 92421u, 95354u, 98381u,
        101504u, 104726u, 108051u, 111480u, 115019u, 118670u, 122437u, 126324u, 130334u, 134471u,
        138740u, 143144u, 147688u, 152376u, 157213u, 162203u, 167352u, 172664u, 178145u, 183800u,
        189635u, 195654u, 201865u, 208273u, 214884u, 221705u, 228743u, 236004u, 243496u, 251225u,
        259200u, 267428u, 275917u, 284675u, 293712u, 303035u, 312655u, 322579u, 332819u, 343384u,
        354284u, 365530u, 377134u, 389105u, 401457u, 414200u, 427348u, 440914u, 454910u, 469350u,
        484249u
    }
};

const z8_pose18_cfg_t *z8_pose18_default_cfg(void) {
    return &k_pose18_default_cfg;
}

static inline int32_t d_clamp(int32_t x, int32_t a, int32_t b) { return x < a ? a : (x > b ? b : x); }
static inline int32_t d_abs(int32_t x) { return x < 0 ? -x : x; }
static inline int64_t d_sq(int32_t x) { return (int64_t)x * (int64_t)x; }
static inline int32_t d_grid(int32_t x, int32_t y) { return y * Z8_POSE18_GRID_W + x; }
static inline int32_t d_logit(const z8_pose18_cfg_t *c, int16_t raw) { return ((int32_t)raw * c->q24 + 128) >> 8; }
static inline int32_t d_pixel(int32_t grid16) { return (grid16 + 64) >> 7; } /* 8x and Q16 -> Q6 */
static inline int32_t d_mul(int32_t x, int32_t y) { return (int32_t)(((int64_t)x * (int64_t)y + (Z8_POSE18_Q16 / 2)) >> 16); }
static inline int32_t d_offset(const z8_pose18_cfg_t *c, int16_t r) {
    return d_clamp(d_logit(c, r), -(Z8_POSE18_Q16 / 2), Z8_POSE18_Q16 / 2);
}

static void d_copy_person(z8_pose18_person_t *dst, const z8_pose18_person_t *src) {
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const uint8_t    *s = (const uint8_t *)src;
    for (uint32_t i = 0u; i < (uint32_t)sizeof(*dst); ++i) d[i] = s[i];
}

static uint32_t d_sigmoid(const z8_pose18_cfg_t *c, int16_t raw) {
    int32_t z = d_logit(c, raw), u = d_abs(z), i = u >> 11;
    int32_t y = 32768;
    if (i < 384) {
        y = (int32_t)c->sig[i] + ((((int32_t)c->sig[i + 1] - (int32_t)c->sig[i]) * (u & 2047) + 1024) >> 11);
    }
    return (uint32_t)(z >= 0 ? y : 32768 - y);
}

static int32_t d_exp_grid(const z8_pose18_cfg_t *c, int32_t value) {
    int32_t u = d_clamp(value, -3 * Z8_POSE18_Q16, 2 * Z8_POSE18_Q16) + 3 * Z8_POSE18_Q16;
    int32_t i = u >> 11;
    if (i >= 160) return (int32_t)c->exp[160];
    return (int32_t)(c->exp[i] + (((c->exp[i + 1] - c->exp[i]) * (uint32_t)(u & 2047) + 1024u) >> 11));
}

static int d_peak(const int16_t *map, int32_t x, int32_t y, int first) {
    int32_t p = d_grid(x, y);
    for (int32_t j = y - 1; j <= y + 1; ++j) {
        for (int32_t i = x - 1; i <= x + 1; ++i) {
            if ((uint32_t)i >= Z8_POSE18_GRID_W || (uint32_t)j >= Z8_POSE18_GRID_H) continue;
            int32_t b = d_grid(i, j);
            if (map[b] > map[p] || (first && b < p && map[b] == map[p])) return 0;
        }
    }
    return 1;
}

static int d_centers(const int16_t *z, const z8_pose18_cfg_t *c, z8_pose18_person_t *out) {
    int n = 0;
    for (int32_t i = 0; i < Z8_POSE18_GRID_N; ++i) {
        if (z[i] < c->cut[Z8_POSE18_CUT_LOW] ||
            (n == Z8_POSE18_MAX_DETS && z[i] <= z[out[Z8_POSE18_MAX_DETS - 1].cell])) {
            continue;
        }
        if (!d_peak(z, i % Z8_POSE18_GRID_W, i / Z8_POSE18_GRID_W, 0)) continue;
        int k = (n < Z8_POSE18_MAX_DETS) ? n++ : (Z8_POSE18_MAX_DETS - 1);
        while (k > 0 && z[i] > z[out[k - 1].cell]) {
            out[k].cell = out[k - 1].cell;
            --k;
        }
        out[k].cell = (uint16_t)i;
    }
    return n;
}

static int32_t d_displacement(const int16_t *z, int32_t ch, int32_t p, const z8_pose18_cfg_t *cfg, int32_t start, int32_t side) {
    int32_t delta = d_logit(cfg, z[ch * Z8_POSE18_GRID_N + p]);
    return start + d_mul(delta, side < 2 * Z8_POSE18_Q16 ? 2 * Z8_POSE18_Q16 : side);
}

static void d_search(const int16_t *z, const z8_pose18_cfg_t *c, z8_pose18_person_t *out, z8_pose18_work_t *a, int32_t j) {
    int32_t idx = out->cell, ix = idx % Z8_POSE18_GRID_W, iy = idx / Z8_POSE18_GRID_W;
    int16_t vr = z[(18 + j) * Z8_POSE18_GRID_N + idx];
    out->vis[j] = (uint16_t)d_sigmoid(c, vr);
    a->gx = d_displacement(z, 36 + 2 * j, idx, c, ix * Z8_POSE18_Q16, a->w);
    a->gy = d_displacement(z, 37 + 2 * j, idx, c, iy * Z8_POSE18_Q16, a->h);
    a->claim = -1;
    a->own = 0;
    a->visibility = vr;
    if (vr < c->cut[j < 5 ? Z8_POSE18_CUT_FACE_VIS : Z8_POSE18_CUT_BODY_VIS]) return;
    int32_t u = (a->gx + Z8_POSE18_Q16 / 2) >> 16, v = (a->gy + Z8_POSE18_Q16 / 2) >> 16;
    int core = (j < 7 || j == 11 || j == 12 || j == 17);
    const int16_t *map = z + j * Z8_POSE18_GRID_N;
    for (int32_t y = v - 5; y <= v + 5; ++y) {
        for (int32_t x = u - 5; x <= u + 5; ++x) {
            if ((uint32_t)x >= Z8_POSE18_GRID_W || (uint32_t)y >= Z8_POSE18_GRID_H) continue;
            int32_t k = d_grid(x, y);
            if (map[k] < c->cut[Z8_POSE18_CUT_HEAT]) continue;
            int32_t dx = d_abs(x * Z8_POSE18_Q16 - a->gx), dy = d_abs(y * Z8_POSE18_Q16 - a->gy);
            if ((a->claim >= 0 && dx + dy >= a->dist) || d_sq(dx) + d_sq(dy) > a->r2) continue;
            if (core && (100 * d_abs(x * Z8_POSE18_Q16 - a->x) > 65 * a->w + 35 * Z8_POSE18_Q16 ||
                         100 * d_abs(y * Z8_POSE18_Q16 - a->y) > 65 * a->h + 35 * Z8_POSE18_Q16)) {
                continue;
            }
            if (!d_peak(map, x, y, 1)) continue;
            a->claim = k;
            a->dist = dx + dy;
            a->own = 1;
        }
    }
}

static int d_better(int32_t score1, int32_t score2, const z8_pose18_cfg_t *cfg, const z8_pose18_work_t *a, const z8_pose18_work_t *b) {
    int h1 = score1 >= cfg->cut[Z8_POSE18_CUT_HIGH], h2 = score2 >= cfg->cut[Z8_POSE18_CUT_HIGH];
    if (h1 != h2) return h1;
    if (a->visibility != b->visibility) return a->visibility > b->visibility;
    if (a->dist != b->dist) return a->dist < b->dist;
    return score1 > score2;
}

static void d_resolve(const int16_t *z, const z8_pose18_cfg_t *c, z8_pose18_person_t *p, z8_pose18_work_t *a, int32_t j) {
    int32_t x = a->gx, y = a->gy, k = a->claim;
    p->conf[j] = p->heat[j] = 0;
    p->xy[j][0] = p->xy[j][1] = 0;
    if (a->own) {
        x = (k % Z8_POSE18_GRID_W) * Z8_POSE18_Q16 + d_offset(c, z[(72 + 2 * j) * Z8_POSE18_GRID_N + k]);
        y = (k / Z8_POSE18_GRID_W) * Z8_POSE18_Q16 + d_offset(c, z[(73 + 2 * j) * Z8_POSE18_GRID_N + k]);
    }
    if (x < -(Z8_POSE18_Q16 / 2) || x >= Z8_POSE18_GRID_W * Z8_POSE18_Q16 - (Z8_POSE18_Q16 / 2) ||
        y < -(Z8_POSE18_Q16 / 2) || y >= Z8_POSE18_GRID_H * Z8_POSE18_Q16 - (Z8_POSE18_Q16 / 2)) {
        return;
    }
    if (a->own) {
        p->measured |= (1u << (uint32_t)j);
        p->heat[j] = (uint16_t)d_sigmoid(c, z[j * Z8_POSE18_GRID_N + k]);
        p->conf[j] = (uint16_t)(((uint32_t)p->heat[j] + (uint32_t)p->vis[j] + 1u) / 2u);
        if (j < 5) { a->fx += x; a->fy += y; a->head_count++; }
    } else {
        if (j < 5 || a->visibility < c->cut[Z8_POSE18_CUT_FALLBACK_VIS] ||
            100 * d_abs(x - a->x) > 82 * a->w + 50 * Z8_POSE18_Q16 ||
            100 * d_abs(y - a->y) > 82 * a->h + 50 * Z8_POSE18_Q16) {
            return;
        }
        p->fallback |= (1u << (uint32_t)j);
        p->conf[j] = (uint16_t)d_clamp((int32_t)(((uint32_t)p->vis[j] + 2u) / 4u) - 1966, 0, 6226);
    }
    p->xy[j][0] = (int16_t)d_pixel(x + Z8_POSE18_Q16 / 2);
    p->xy[j][1] = (int16_t)d_pixel(y + Z8_POSE18_Q16 / 2);
}

static inline int32_t d_max(int32_t a, int32_t b) { return a > b ? a : b; }
static inline int32_t d_min(int32_t a, int32_t b) { return a < b ? a : b; }

static void d_faces(
    const int16_t         *z,
    const int16_t         *cent,
    const z8_pose18_cfg_t *c,
    z8_pose18_person_t    *out,
    z8_pose18_work_t      *work,
    int                    n
) {
    for (int i = 0; i < n; ++i) {
        z8_pose18_work_t *a = &work[i];
        int32_t idx = out[i].cell;
        if (a->head_count) {
            a->fx /= a->head_count;
            a->fy /= a->head_count;
        } else {
            a->fx = d_displacement(z, 36, idx, c, (idx % Z8_POSE18_GRID_W) * Z8_POSE18_Q16, a->w);
            a->fy = d_displacement(z, 37, idx, c, (idx / Z8_POSE18_GRID_W) * Z8_POSE18_Q16, a->h);
        }
        a->claim      = -1;
        a->own        = 0;
        a->dist       = 2147483647;
        a->visibility = (z[115 * Z8_POSE18_GRID_N + idx] >= c->cut[Z8_POSE18_CUT_FACE_VIS]) ? 1 : 0;
    }
    const int16_t *map = z + 116 * Z8_POSE18_GRID_N;
    for (int32_t k = 0; k < Z8_POSE18_GRID_N; ++k) {
        if (map[k] < c->cut[Z8_POSE18_CUT_FACE_PEAK] || !d_peak(map, k % Z8_POSE18_GRID_W, k / Z8_POSE18_GRID_W, 1)) {
            continue;
        }
        int32_t x = (k % Z8_POSE18_GRID_W) * Z8_POSE18_Q16 + d_offset(c, z[117 * Z8_POSE18_GRID_N + k]);
        int32_t y = (k / Z8_POSE18_GRID_W) * Z8_POSE18_Q16 + d_offset(c, z[118 * Z8_POSE18_GRID_N + k]);
        for (int i = 0; i < n; ++i) {
            z8_pose18_work_t *a = &work[i];
            int32_t d = d_abs(x - a->fx) + d_abs(y - a->fy);
            if (d >= a->dist || 20 * d_abs(x - a->x) > 13 * a->w || 20 * d_abs(y - a->y) > 13 * a->h) continue;
            a->dist  = d;
            a->claim = k;
            a->own   = 1;
            int32_t *f = out[i].face_peak;
            f[0] = d_pixel(x + Z8_POSE18_Q16 / 2);
            f[1] = d_pixel(y + Z8_POSE18_Q16 / 2);
            int32_t logw = d_logit(c, z[119 * Z8_POSE18_GRID_N + k]);
            f[2] = d_pixel(4 * d_exp_grid(c, logw));
            f[3] = d_pixel(4 * d_exp_grid(c, logw + 9159));
            f[4] = (int32_t)d_sigmoid(c, map[k]);
        }
    }
    /* A7R6 exclusive auxiliary face-peak arbitration: at most one person may own cell k. */
    for (int i = 0; i < n; ++i) {
        if (!work[i].own || work[i].claim < 0) continue;
        for (int k = 0; k < i; ++k) {
            if (work[k].own && work[i].claim == work[k].claim) {
                if (d_better(cent[out[i].cell], cent[out[k].cell], c, &work[i], &work[k])) {
                    work[k].own = 0;
                    for (int j = 0; j < 5; ++j) out[k].face_peak[j] = 0;
                } else {
                    work[i].own = 0;
                    for (int j = 0; j < 5; ++j) out[i].face_peak[j] = 0;
                    break;
                }
            }
        }
    }
}

/* A7R6 duplicate-person merge (0xb0941e4): merge overlapping decoded candidates
 * (IoMin > 0.50 and >50% matching measured keypoints within 0.10 * max(w, h)),
 * transferring non-conflicting measured joints into the stronger candidate. */
static int d_merge_duplicates(z8_pose18_person_t *out, int n) {
    for (int a = 0; a < n; ++a) {
        for (int b = a + 1; b < n; ) {
            z8_pose18_person_t *pa = &out[a];
            const z8_pose18_person_t *pb = &out[b];
            int32_t wa = d_max(0, (int32_t)pa->box[2] - (int32_t)pa->box[0]);
            int32_t ha = d_max(0, (int32_t)pa->box[3] - (int32_t)pa->box[1]);
            int32_t wb = d_max(0, (int32_t)pb->box[2] - (int32_t)pb->box[0]);
            int32_t hb = d_max(0, (int32_t)pb->box[3] - (int32_t)pb->box[1]);
            int64_t area_a = (int64_t)wa * (int64_t)ha;
            int64_t area_b = (int64_t)wb * (int64_t)hb;
            int64_t min_area = (area_a < area_b) ? area_a : area_b;
            int32_t ix0 = d_max(pa->box[0], pb->box[0]);
            int32_t iy0 = d_max(pa->box[1], pb->box[1]);
            int32_t ix1 = d_min(pa->box[2], pb->box[2]);
            int32_t iy1 = d_min(pa->box[3], pb->box[3]);
            int64_t inter = (ix1 > ix0 && iy1 > iy0)
                          ? ((int64_t)(ix1 - ix0) * (int64_t)(iy1 - iy0)) : 0;
            int do_merge = 0;
            if (min_area > 0 && inter * 2 > min_area) {
                uint32_t act_a  = pa->measured | pa->fallback;
                uint32_t act_b  = pb->measured | pb->fallback;
                uint32_t shared = (act_a & act_b) & (pa->measured | pb->measured);
                if (shared != 0u) {
                    int32_t max_wh = d_max(d_max(wa, ha), d_max(wb, hb));
                    int32_t thr_q6 = (max_wh + 5) / 10;
                    int64_t thr2   = d_sq(thr_q6);
                    int32_t shared_cnt = 0, match_cnt = 0;
                    for (uint32_t j = 0u; j < Z8_POSE18_NUM_KPTS; ++j) {
                        if (((shared >> j) & 1u) == 0u) continue;
                        shared_cnt++;
                        int32_t dx = (int32_t)pa->xy[j][0] - (int32_t)pb->xy[j][0];
                        int32_t dy = (int32_t)pa->xy[j][1] - (int32_t)pb->xy[j][1];
                        if (d_sq(dx) + d_sq(dy) <= thr2) match_cnt++;
                    }
                    if (shared_cnt > 0 && match_cnt * 2 > shared_cnt) {
                        do_merge = 1;
                    }
                }
            }
            if (!do_merge) {
                ++b;
                continue;
            }
            for (uint32_t j = 0u; j < Z8_POSE18_NUM_KPTS; ++j) {
                uint32_t bit = (1u << j);
                if ((pb->measured & bit) != 0u && (pa->measured & bit) == 0u) {
                    pa->xy[j][0]  = pb->xy[j][0];
                    pa->xy[j][1]  = pb->xy[j][1];
                    pa->conf[j]   = pb->conf[j];
                    pa->vis[j]    = pb->vis[j];
                    pa->heat[j]   = pb->heat[j];
                    pa->measured |= bit;
                    pa->fallback &= ~bit;
                }
            }
            if (pa->face_peak[4] == 0 && pb->face_peak[4] > 0) {
                for (int k = 0; k < 5; ++k) pa->face_peak[k] = pb->face_peak[k];
            }
            for (int m = b; m + 1 < n; ++m) {
                d_copy_person(&out[m], &out[m + 1]);
            }
            --n;
        }
    }
    return n;
}

int z8_pose18_decode_fixed(
    const int16_t         *z,
    const z8_pose18_cfg_t *c,
    z8_pose18_person_t    *out,
    z8_pose18_work_t      *work_buf
) {
    if (!z || !out || !c || !work_buf || c->q24 <= 0 || c->q24 > 32768) return -1;
    const int16_t *cent = z + 108 * Z8_POSE18_GRID_N;
    int n = d_centers(cent, c, out);
    if (!n) return 0;
    for (int i = 0; i < n; ++i) {
        z8_pose18_work_t *a = &work_buf[i];
        z8_pose18_person_t *p = &out[i];
        int32_t k = p->cell;
        p->measured = p->fallback = 0u;
        p->score = (uint16_t)d_sigmoid(c, cent[k]);
        a->x = (k % Z8_POSE18_GRID_W) * Z8_POSE18_Q16 + d_offset(c, z[109 * Z8_POSE18_GRID_N + k]);
        a->y = (k / Z8_POSE18_GRID_W) * Z8_POSE18_Q16 + d_offset(c, z[110 * Z8_POSE18_GRID_N + k]);
        a->w = d_clamp(8 * d_exp_grid(c, d_logit(c, z[111 * Z8_POSE18_GRID_N + k])), 39322, Z8_POSE18_GRID_W * Z8_POSE18_Q16);
        a->h = d_clamp(8 * d_exp_grid(c, d_logit(c, z[112 * Z8_POSE18_GRID_N + k])), 39322, Z8_POSE18_GRID_H * Z8_POSE18_Q16);
        a->fx = a->fy = a->head_count = 0;
        a->r2 = (d_sq(a->w) + d_sq(a->h)) * 196 / 10000;
        if (a->r2 < d_sq(5 * Z8_POSE18_Q16 / 4)) a->r2 = d_sq(5 * Z8_POSE18_Q16 / 4);
        if (a->r2 > d_sq(5 * Z8_POSE18_Q16))     a->r2 = d_sq(5 * Z8_POSE18_Q16);
        p->box[0] = (int16_t)d_clamp(d_pixel(a->x + Z8_POSE18_Q16 / 2 - a->w / 2), 0, 384 * 64);
        p->box[1] = (int16_t)d_clamp(d_pixel(a->y + Z8_POSE18_Q16 / 2 - a->h / 2), 0, 256 * 64);
        p->box[2] = (int16_t)d_clamp(d_pixel(a->x + Z8_POSE18_Q16 / 2 + a->w / 2), 0, 384 * 64);
        p->box[3] = (int16_t)d_clamp(d_pixel(a->y + Z8_POSE18_Q16 / 2 + a->h / 2), 0, 256 * 64);
        p->face_vec[0] = d_pixel((k % Z8_POSE18_GRID_W) * Z8_POSE18_Q16 + Z8_POSE18_Q16 / 2 + 8 * d_logit(c, z[113 * Z8_POSE18_GRID_N + k]));
        p->face_vec[1] = d_pixel((k / Z8_POSE18_GRID_W) * Z8_POSE18_Q16 + Z8_POSE18_Q16 / 2 + 8 * d_logit(c, z[114 * Z8_POSE18_GRID_N + k]));
        p->face_vec[2] = (int32_t)d_sigmoid(c, z[115 * Z8_POSE18_GRID_N + k]);
        for (int j = 0; j < 5; ++j) p->face_peak[j] = 0;
    }
    for (int32_t j = 0; j < Z8_POSE18_NUM_KPTS; ++j) {
        for (int i = 0; i < n; ++i) {
            d_search(z, c, &out[i], &work_buf[i], j);
            if (!work_buf[i].own) continue;
            for (int k = 0; k < i; ++k) {
                if (work_buf[k].own && work_buf[i].claim == work_buf[k].claim) {
                    if (d_better(cent[out[i].cell], cent[out[k].cell], c, &work_buf[i], &work_buf[k])) work_buf[k].own = 0;
                    else work_buf[i].own = 0;
                    break;
                }
            }
        }
        for (int i = 0; i < n; ++i) d_resolve(z, c, &out[i], &work_buf[i], j);
    }
    d_faces(z, cent, c, out, work_buf, n);
    if (n > 1) {
        n = d_merge_duplicates(out, n);
    }
    return n;
}

/* ============================================================================
 * Multi-Candidate (K=2) Bilateral Kinematic Joint Decoder + Peak/Offset Fusion
 * Strictly freestanding pure-integer C11:
 *   - 0 FP, 0 SIMD, 0 .data, 0 .bss, 0 libc memcpy/memset, < 512 B stack frame.
 *   - Eliminates same-grid-cell bilateral L/R peak steals while recovering 2nd peaks
 *     and kinematically validated center-offset regressions (blocking truncated legs).
 * ============================================================================ */

static uint32_t dj_isqrt64(uint64_t x) {
    if (x == 0u) return 0u;
    uint64_t op = x, res = 0u, one = UINT64_C(1) << 62;
    while (one > op) one >>= 2;
    while (one != 0u) {
        if (op >= res + one) {
            op -= res + one;
            res = (res >> 1) + one;
        } else {
            res >>= 1;
        }
        one >>= 2;
    }
    return (uint32_t)res;
}

static inline int32_t dj_dist(int32_t ax, int32_t ay, int32_t bx, int32_t by) {
    int64_t dx = (int64_t)ax - (int64_t)bx;
    int64_t dy = (int64_t)ay - (int64_t)by;
    return (int32_t)dj_isqrt64((uint64_t)(dx * dx + dy * dy));
}

static inline int dj_inside(int32_t x, int32_t y, int32_t act_h_q6) {
    return (x >= 0 && x < 24576 && y >= 0 && y < act_h_q6) ? 1 : 0;
}

static inline int64_t dj_cross2d(
    int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy
) {
    return (int64_t)(bx - ax) * (int64_t)(cy - ay) - (int64_t)(by - ay) * (int64_t)(cx - ax);
}

static inline int dj_segments_intersect(
    int32_t ax, int32_t ay, int32_t bx, int32_t by,
    int32_t cx, int32_t cy, int32_t dx, int32_t dy
) {
    int64_t o1 = dj_cross2d(ax, ay, bx, by, cx, cy);
    int64_t o2 = dj_cross2d(ax, ay, bx, by, dx, dy);
    if (!((o1 > 0 && o2 < 0) || (o1 < 0 && o2 > 0))) return 0;
    int64_t o3 = dj_cross2d(cx, cy, dx, dy, ax, ay);
    int64_t o4 = dj_cross2d(cx, cy, dx, dy, bx, by);
    return ((o3 > 0 && o4 < 0) || (o3 < 0 && o4 > 0)) ? 1 : 0;
}

static inline void dj_clear_jpt(z8_pose18_jpt_t *p) {
    p->conf  = 0u;
    p->x     = 0;
    p->y     = 0;
    p->cell  = -1;
    p->score = 0;
    p->valid = 0u;
    p->_pad  = 0u;
}

static inline void dj_copy_jpt(z8_pose18_jpt_t *d, const z8_pose18_jpt_t *s) {
    d->conf  = s->conf;
    d->x     = s->x;
    d->y     = s->y;
    d->cell  = s->cell;
    d->score = s->score;
    d->valid = s->valid;
    d->_pad  = 0u;
}

static inline void dj_copy_jtop(z8_pose18_jtop_t *d, const z8_pose18_jtop_t *s) {
    dj_copy_jpt(&d->pt, &s->pt);
    d->md = s->md;
}

static int dj_is_core(int32_t l) {
    return (l < 7 || l == 11 || l == 12 || l == 17) ? 1 : 0;
}

static int dj_rank_better(
    uint8_t h1, uint16_t v1, int32_t md1, uint16_t c1, uint8_t i1,
    const z8_pose18_jowner_t *o
) {
    if (h1 != o->high)   return h1 > o->high;
    if (v1 != o->vis)    return v1 > o->vis;
    if (md1 != o->md)    return md1 < o->md;
    if (c1 != o->center) return c1 > o->center;
    return i1 < o->owner;
}

static void dj_assign_channel(
    const int16_t            *z,
    const z8_pose18_cfg_t    *c,
    const z8_pose18_person_t *io_people,
    z8_pose18_joint_ws_t     *ws,
    int                       m,
    int32_t                   l,
    int32_t                   act_y0_q6,
    int32_t                   act_h_q6,
    z8_pose18_jpt_t           out_cands[Z8_POSE18_MAX_DETS][2],
    uint8_t                   out_cnt[Z8_POSE18_MAX_DETS]
) {
    z8_pose18_jrec_t   *recs   = ws->recs;
    z8_pose18_jtop_t (*tops)[2] = ws->u.assign.tops;
    z8_pose18_jowner_t *owners = ws->u.assign.owners;
    uint8_t            *tcnt   = ws->u.assign.tcnt;
    for (int i = 0; i < m; ++i) {
        tcnt[i]    = 0u;
        out_cnt[i] = 0u;
    }

    const int16_t *map = z + l * Z8_POSE18_GRID_N;
    const int32_t cut_heat = c->cut[Z8_POSE18_CUT_HEAT];

    for (int32_t k = 0; k < Z8_POSE18_GRID_N; ++k) {
        if (map[k] < cut_heat) continue;
        int32_t x = k % Z8_POSE18_GRID_W;
        int32_t y = k / Z8_POSE18_GRID_W;
        if (!d_peak(map, x, y, 1)) continue;

        int32_t gx16 = (x << 16) + d_offset(c, z[(72 + 2 * l) * Z8_POSE18_GRID_N + k]);
        int32_t gy16 = (y << 16) + d_offset(c, z[(73 + 2 * l) * Z8_POSE18_GRID_N + k]);
        int32_t px = (gx16 + 32832) >> 7;
        int32_t py = ((gy16 + 32832) >> 7) - act_y0_q6;
        if (!dj_inside(px, py, act_h_q6)) continue;

        uint16_t heat = (uint16_t)d_sigmoid(c, map[k]);
        int core = dj_is_core(l);

        for (int i = 0; i < m; ++i) {
            z8_pose18_jrec_t *r = &recs[i];
            uint16_t v = r->vis[l];
            if (v < 11469u) continue;
            const z8_pose18_person_t *orig_p = &io_people[ws->p_idx[i]];
            int is_merged_exact = (((orig_p->measured >> (uint32_t)l) & 1u) != 0u &&
                                   orig_p->xy[l][0] == (int16_t)px &&
                                   orig_p->xy[l][1] == (int16_t)(py + act_y0_q6)) ? 1 : 0;
            int32_t u = (int32_t)r->reg_x[l];
            int32_t vr = (int32_t)r->reg_y[l];
            int32_t dx = x * 512 + 256 - u;
            int32_t dy = y * 512 + 256 - act_y0_q6 - vr;
            int in_rad = ((d_sq(dx) + d_sq(dy)) * 16384 <= r->r2) ? 1 : 0;
            if (!is_merged_exact) {
                if (core && (100 * d_abs((x << 16) - r->cx) > 65 * r->w + 35 * Z8_POSE18_Q16 ||
                             100 * d_abs((y << 16) - r->cy) > 65 * r->h + 35 * Z8_POSE18_Q16)) {
                    continue;
                }
                if (!in_rad) continue;
            }

            if (l == 0 && r->base0.valid && r->base0.x == (int16_t)px && r->base0.y == (int16_t)py) {
                r->base0.cell = (int16_t)k;
            } else if (l == 17 && r->base17.valid && r->base17.x == (int16_t)px && r->base17.y == (int16_t)py) {
                r->base17.cell = (int16_t)k;
            }

            if ((int32_t)v * 100 < 32768 * (l < 5 ? 52 : 45)) continue;

            int32_t dist = (dj_dist(px, py, u, vr) * 256) / r->H;
            int32_t dcap = in_rad ? ((dist < 512) ? dist : 512) : 256;
            int32_t score = (((int32_t)heat + (int32_t)v) >> 7) - (96 * dcap) / 256;
            if (score <= 0) continue;

            int32_t beta = 0;
            if (l >= 5 && in_rad) {
                beta = (heat >= 21299u && dist < 96) ? 1 : ((heat >= 13107u && dist < 192) ? 2 : 3);
            }
            int32_t bx = (int32_t)(((int64_t)px * (8 - beta) + (int64_t)u * beta + 4) >> 3);
            int32_t by = (int32_t)(((int64_t)py * (8 - beta) + (int64_t)vr * beta + 4) >> 3);
            if (!dj_inside(bx, by, act_h_q6)) {
                bx = px;
                by = py;
            }

            z8_pose18_jtop_t cand;
            cand.pt.conf  = (uint16_t)(((uint32_t)v + (uint32_t)heat + 1u) >> 1u);
            cand.pt.x     = (int16_t)bx;
            cand.pt.y     = (int16_t)by;
            cand.pt.cell  = (int16_t)k;
            cand.pt.score = (int16_t)score;
            cand.pt.valid = 1u;
            cand.pt._pad  = 0u;
            cand.md       = d_abs(dx) + d_abs(dy);

            /* Top-2 ordered by (-score, cell); k is strictly ascending so ties never displace earlier cell */
            if (tcnt[i] == 0u) {
                dj_copy_jtop(&tops[i][0], &cand);
                tcnt[i] = 1u;
            } else if (cand.pt.score > tops[i][0].pt.score) {
                dj_copy_jtop(&tops[i][1], &tops[i][0]);
                dj_copy_jtop(&tops[i][0], &cand);
                tcnt[i] = 2u;
            } else if (tcnt[i] == 1u || cand.pt.score > tops[i][1].pt.score) {
                dj_copy_jtop(&tops[i][1], &cand);
                tcnt[i] = 2u;
            }
        }
    }

    if (l == 0 || l == 17) return;

    /* Cross-person single-cell pre-arbitration preserving first-insertion key order */
    int n_own = 0;
    for (int i = 0; i < m; ++i) {
        uint8_t high = (recs[i].center >= 6554u) ? 1u : 0u;
        uint16_t v = recs[i].vis[l];
        uint16_t cent = recs[i].center;
        for (uint8_t s = 0u; s < tcnt[i]; ++s) {
            int16_t cell = tops[i][s].pt.cell;
            int32_t md   = tops[i][s].md;
            int found = -1;
            for (int e = 0; e < n_own; ++e) {
                if (owners[e].cell == cell) { found = e; break; }
            }
            if (found < 0) {
                z8_pose18_jowner_t *o = &owners[n_own++];
                dj_copy_jpt(&o->pt, &tops[i][s].pt);
                o->md     = md;
                o->vis    = v;
                o->center = cent;
                o->cell   = cell;
                o->high   = high;
                o->owner  = (uint8_t)i;
            } else if (dj_rank_better(high, v, md, cent, (uint8_t)i, &owners[found])) {
                z8_pose18_jowner_t *o = &owners[found];
                dj_copy_jpt(&o->pt, &tops[i][s].pt);
                o->md     = md;
                o->vis    = v;
                o->center = cent;
                o->high   = high;
                o->owner  = (uint8_t)i;
            }
        }
    }

    for (int e = 0; e < n_own; ++e) {
        uint8_t oi = owners[e].owner;
        if (out_cnt[oi] < 2u) {
            dj_copy_jpt(&out_cands[oi][out_cnt[oi]++], &owners[e].pt);
        }
    }
}

static int32_t dj_max_bone_pct(int32_t i) {
    int32_t base = ((i & 1) == 0) ? (i - 1) : i;
    switch (base) {
        case 5:  return 155;
        case 7:  return 218;
        case 9:  return 215;
        case 11: return 365;
        case 13: return 265;
        default: return 258;
    }
}

static int32_t dj_edge_cost(
    const z8_pose18_jrec_t *r,
    int                     crop,
    int32_t                 i,
    const z8_pose18_jpt_t  *p,
    const z8_pose18_jpt_t  *q
) {
    if (!q->valid) return 0;
    if (!p->valid) {
        if (q->cell < 0 || (crop && i >= 13)) return -1;
        return 0;
    }
    int32_t d = (dj_dist(p->x, p->y, q->x, q->y) * 100) / r->H;
    if (d < 8 || d > dj_max_bone_pct(i)) return -1;

    int32_t j = (i == 5 || i == 6 || i == 11 || i == 12) ? 17 : (i - 2);
    int32_t dx = (int32_t)q->x - (int32_t)p->x;
    int32_t dy = (int32_t)q->y - (int32_t)p->y;
    int32_t rx = (int32_t)r->reg_x[i] - (int32_t)r->reg_x[j];
    int32_t ry = (int32_t)r->reg_y[i] - (int32_t)r->reg_y[j];
    int32_t d_reg = (dj_dist(r->reg_x[i], r->reg_y[i], r->reg_x[j], r->reg_y[j]) * 100) / r->H;
    int32_t pen_len = d_min(96, d_abs(d - d_reg) / 2);
    int32_t pen_dir = (d_reg >= 25 && ((int64_t)dx * (int64_t)rx + (int64_t)dy * (int64_t)ry) < 0) ? 96 : 0;
    return pen_len + pen_dir;
}

static int dj_build_options(
    const z8_pose18_jrec_t *r,
    int32_t                 k,
    int                     crop,
    int32_t                 act_h_q6,
    const z8_pose18_jpt_t   cands[2],
    uint8_t                 ncand,
    z8_pose18_jpt_t         opts[4]
) {
    int n = 0;
    for (uint8_t i = 0u; i < ncand; ++i) {
        dj_copy_jpt(&opts[n++], &cands[i]);
    }
    int32_t rx = (int32_t)r->reg_x[k], ry = (int32_t)r->reg_y[k];
    uint16_t vk = r->vis[k];
    if (k >= 5 && (int32_t)vk * 100 >= 60 * 32768 && dj_inside(rx, ry, act_h_q6)) {
        int32_t m1 = d_min(rx, 24575 - rx);
        int32_t m2 = d_min(ry, act_h_q6 - 1 - ry);
        if (d_min(m1, m2) >= r->H / 10 && !(k >= 11 && crop)) {
            z8_pose18_jpt_t *fb = &opts[n++];
            int32_t cf = (((int32_t)vk + 2) >> 2) - 1966;
            fb->conf  = (uint16_t)d_clamp(cf, 0, 6226);
            fb->x     = (int16_t)rx;
            fb->y     = (int16_t)ry;
            fb->cell  = -1;
            fb->score = (int16_t)(48 + ((int32_t)vk >> 8));
            fb->valid = 1u;
            fb->_pad  = 0u;
        }
    }
    dj_clear_jpt(&opts[n++]);
    return n;
}

static void dj_solve_chain(
    z8_pose18_joint_ws_t   *ws,
    int                     mi,
    int                     crop,
    int32_t                 act_h_q6,
    const int32_t          *chain_k,
    int                     chain_len,
    const z8_pose18_jpt_t  *root_pt
) {
    const z8_pose18_jrec_t *r = &ws->recs[mi];
    const z8_pose18_jpt_t *sho_l = &ws->solved[mi][5];
    const z8_pose18_jpt_t *sho_r = &ws->solved[mi][6];
    int has_sho_axis = (chain_k[0] == 11 && sho_l->valid && sho_r->valid &&
                        100 * dj_dist(sho_l->x, sho_l->y, sho_r->x, sho_r->y) >= 35 * r->H) ? 1 : 0;
    int32_t sho_ux = has_sho_axis ? ((int32_t)sho_l->x - (int32_t)sho_r->x) : 0;
    int32_t sho_uy = has_sho_axis ? ((int32_t)sho_l->y - (int32_t)sho_r->y) : 0;
    z8_pose18_jstate_t *cur_st = ws->u.dp.states;
    z8_pose18_jstate_t *nxt_st = ws->u.dp.next_states;
    int n_states = 1;
    dj_copy_jpt(&cur_st[0].prev_l, root_pt);
    dj_copy_jpt(&cur_st[0].prev_r, root_pt);
    cur_st[0].cost = 0;
    for (int i = 0; i < 6; ++i) {
        dj_clear_jpt(&cur_st[0].path[i]);
    }

    for (int step = 0; step < chain_len; ++step) {
        int32_t k = chain_k[step];
        z8_pose18_jpt_t opt_l[4], opt_r[4];
        int nl = dj_build_options(r, k,     crop, act_h_q6,
                                  ws->group_cands[2 * step][mi],     ws->group_cnt[2 * step][mi],     opt_l);
        int nr = dj_build_options(r, k + 1, crop, act_h_q6,
                                  ws->group_cands[2 * step + 1][mi], ws->group_cnt[2 * step + 1][mi], opt_r);

        int n_next = 0;
        int32_t reg_d100 = 100 * dj_dist(r->reg_x[k], r->reg_y[k], r->reg_x[k + 1], r->reg_y[k + 1]);
        int32_t ux = (int32_t)r->reg_x[k] - (int32_t)r->reg_x[k + 1];
        int32_t uy = (int32_t)r->reg_y[k] - (int32_t)r->reg_y[k + 1];
        int reg_cross = 0;
        if (k == 13 || k == 15) {
            int32_t prev_reg_d100 = 100 * dj_dist(r->reg_x[k - 2], r->reg_y[k - 2],
                                                  r->reg_x[k - 1], r->reg_y[k - 1]);
            if (reg_d100 > 25 * r->H && prev_reg_d100 > 25 * r->H &&
                dj_segments_intersect(r->reg_x[k - 2], r->reg_y[k - 2], r->reg_x[k], r->reg_y[k],
                                      r->reg_x[k - 1], r->reg_y[k - 1], r->reg_x[k + 1], r->reg_y[k + 1])) {
                reg_cross = 1;
            }
        }

        for (int il = 0; il < nl; ++il) {
            const z8_pose18_jpt_t *L = &opt_l[il];
            for (int ir = 0; ir < nr; ++ir) {
                const z8_pose18_jpt_t *B = &opt_r[ir];
                int32_t score = (L->valid ? (int32_t)L->score : 0) + (B->valid ? (int32_t)B->score : 0);
                if (L->valid && B->valid) {
                    if (L->cell >= 0 && L->cell == B->cell) continue;
                    if (k >= 5 && 100 * dj_dist(L->x, L->y, B->x, B->y) < 12 * r->H) {
                        if (L->cell < 0 || B->cell < 0 || reg_d100 >= 24 * r->H) continue;
                        score -= 80;
                    }
                    if (k >= 5 && reg_d100 > 25 * r->H) {
                        int64_t dot = (int64_t)ux * (int64_t)((int32_t)L->x - (int32_t)B->x) +
                                      (int64_t)uy * (int64_t)((int32_t)L->y - (int32_t)B->y);
                        if (dot < 0) score -= 90;
                    }
                    if (k == 11 && has_sho_axis) {
                        int64_t sdot = (int64_t)sho_ux * (int64_t)((int32_t)L->x - (int32_t)B->x) +
                                       (int64_t)sho_uy * (int64_t)((int32_t)L->y - (int32_t)B->y);
                        if (sdot < 0 || dj_segments_intersect(sho_l->x, sho_l->y, L->x, L->y,
                                                              sho_r->x, sho_r->y, B->x, B->y)) {
                            score -= 110;
                        }
                    }
                }

                int has_best = 0;
                int32_t best_val = 0;
                int best_si = 0;
                for (int si = 0; si < n_states; ++si) {
                    const z8_pose18_jpt_t *pl = &cur_st[si].prev_l;
                    const z8_pose18_jpt_t *pr = &cur_st[si].prev_r;
                    int32_t ca = (k >= 5) ? dj_edge_cost(r, crop, k,     pl, L) : 0;
                    if (ca < 0) continue;
                    int32_t cb = (k >= 5) ? dj_edge_cost(r, crop, k + 1, pr, B) : 0;
                    if (cb < 0) continue;
                    int32_t cpen = 0;
                    if ((k == 13 || k == 15) && !reg_cross && L->valid && B->valid && pl->valid && pr->valid) {
                        if (dj_segments_intersect(pl->x, pl->y, L->x, L->y, pr->x, pr->y, B->x, B->y)) {
                            cpen = 110;
                        } else if (reg_d100 <= 25 * r->H && 100 * dj_dist(pl->x, pl->y, pr->x, pr->y) >= 15 * r->H) {
                            int64_t pdot = (int64_t)((int32_t)pl->x - (int32_t)pr->x) * (int64_t)((int32_t)L->x - (int32_t)B->x) +
                                           (int64_t)((int32_t)pl->y - (int32_t)pr->y) * (int64_t)((int32_t)L->y - (int32_t)B->y);
                            int64_t sdot = (int64_t)sho_ux * (int64_t)((int32_t)L->x - (int32_t)B->x) +
                                           (int64_t)sho_uy * (int64_t)((int32_t)L->y - (int32_t)B->y);
                            if (pdot < 0 && (!has_sho_axis || sdot < 0)) {
                                cpen = 75;
                            }
                        }
                    }
                    int32_t val = cur_st[si].cost + score - ca - cb - cpen;
                    if (!has_best || val > best_val) {
                        has_best = 1;
                        best_val = val;
                        best_si  = si;
                    }
                }
                if (has_best && n_next < 16) {
                    z8_pose18_jstate_t *ns = &nxt_st[n_next++];
                    dj_copy_jpt(&ns->prev_l, L);
                    dj_copy_jpt(&ns->prev_r, B);
                    ns->cost = best_val;
                    for (int p = 0; p < 2 * step; ++p) {
                        dj_copy_jpt(&ns->path[p], &cur_st[best_si].path[p]);
                    }
                    dj_copy_jpt(&ns->path[2 * step],     L);
                    dj_copy_jpt(&ns->path[2 * step + 1], B);
                }
            }
        }
        z8_pose18_jstate_t *tmp = cur_st;
        cur_st = nxt_st;
        nxt_st = tmp;
        n_states = n_next;
    }

    if (n_states <= 0) return;
    int best_idx = 0;
    for (int si = 1; si < n_states; ++si) {
        if (cur_st[si].cost > cur_st[best_idx].cost) best_idx = si;
    }
    for (int step = 0; step < chain_len; ++step) {
        int32_t k = chain_k[step];
        if (cur_st[best_idx].path[2 * step].valid) {
            dj_copy_jpt(&ws->solved[mi][k], &cur_st[best_idx].path[2 * step]);
        }
        if (cur_st[best_idx].path[2 * step + 1].valid) {
            dj_copy_jpt(&ws->solved[mi][k + 1], &cur_st[best_idx].path[2 * step + 1]);
        }
    }
}

int z8_pose18_decode_joint_k2_ws(
    const int16_t         *z,
    const z8_pose18_cfg_t *c,
    int32_t                act_y0_q6,
    int32_t                act_y1_q6,
    z8_pose18_person_t    *io_people,
    int                    n_people,
    z8_pose18_joint_ws_t  *ws,
    int16_t               *out_cells_16x18,
    int32_t               *out_H_16
) {
    if (!z || !c || !io_people || !ws || n_people < 0 || n_people > Z8_POSE18_MAX_DETS) return -1;
    if (act_y0_q6 < 0) act_y0_q6 = 0;
    if (act_y1_q6 > 256 * 64) act_y1_q6 = 256 * 64;
    int32_t act_h_q6 = act_y1_q6 - act_y0_q6;
    if (act_h_q6 < 32 * 64) return -1;

    int m = 0;
    for (int i = 0; i < n_people; ++i) {
        if (io_people[i].score < 4588u) continue;
        z8_pose18_jrec_t *r = &ws->recs[m];
        ws->p_idx[m] = (uint8_t)i;
        int32_t k = (int32_t)io_people[i].cell;
        int32_t X = (k % Z8_POSE18_GRID_W) << 16;
        int32_t Y = (k / Z8_POSE18_GRID_W) << 16;
        r->cell   = io_people[i].cell;
        r->center = io_people[i].score;
        r->cx     = X + d_offset(c, z[109 * Z8_POSE18_GRID_N + k]);
        r->cy     = Y + d_offset(c, z[110 * Z8_POSE18_GRID_N + k]);
        r->w      = d_clamp(8 * d_exp_grid(c, d_logit(c, z[111 * Z8_POSE18_GRID_N + k])), 39322, Z8_POSE18_GRID_W * Z8_POSE18_Q16);
        r->h      = d_clamp(8 * d_exp_grid(c, d_logit(c, z[112 * Z8_POSE18_GRID_N + k])), 39322, Z8_POSE18_GRID_H * Z8_POSE18_Q16);
        r->r2     = (d_sq(r->w) + d_sq(r->h)) * 196 / 10000;
        if (r->r2 < d_sq(81920))             r->r2 = d_sq(81920);
        if (r->r2 > d_sq(5 * Z8_POSE18_Q16)) r->r2 = d_sq(5 * Z8_POSE18_Q16);
        r->H      = d_max(384, d_max(r->h / 768, d_min(r->w / 384, r->h / 512)));

        int32_t sw = (r->w < 131072) ? 131072 : r->w;
        int32_t sh = (r->h < 131072) ? 131072 : r->h;
        for (int32_t l = 0; l < Z8_POSE18_NUM_KPTS; ++l) {
            int32_t gx = X + d_mul(d_logit(c, z[(36 + 2 * l) * Z8_POSE18_GRID_N + k]), sw);
            int32_t gy = Y + d_mul(d_logit(c, z[(37 + 2 * l) * Z8_POSE18_GRID_N + k]), sh);
            r->reg_x[l] = (int16_t)((gx + 32832) >> 7);
            r->reg_y[l] = (int16_t)(((gy + 32832) >> 7) - act_y0_q6);
            r->vis[l]   = (uint16_t)d_sigmoid(c, z[(18 + l) * Z8_POSE18_GRID_N + k]);
        }

        dj_clear_jpt(&r->base0);
        dj_clear_jpt(&r->base17);
        if ((io_people[i].measured & 1u) != 0u) {
            int32_t bx = (int32_t)io_people[i].xy[0][0];
            int32_t by = (int32_t)io_people[i].xy[0][1] - act_y0_q6;
            r->base0.conf  = io_people[i].conf[0];
            r->base0.x     = (int16_t)bx;
            r->base0.y     = (int16_t)by;
            r->base0.cell  = (int16_t)((bx / 512) + ((by + act_y0_q6) / 512) * 48);
            r->base0.valid = 1u;
        }
        if (((io_people[i].measured >> 17u) & 1u) != 0u) {
            int32_t bx = (int32_t)io_people[i].xy[17][0];
            int32_t by = (int32_t)io_people[i].xy[17][1] - act_y0_q6;
            r->base17.conf  = io_people[i].conf[17];
            r->base17.x     = (int16_t)bx;
            r->base17.y     = (int16_t)by;
            r->base17.cell  = (int16_t)((bx / 512) + ((by + act_y0_q6) / 512) * 48);
            r->base17.valid = 1u;
        }
        if (out_H_16) out_H_16[m] = r->H;
        ++m;
    }
    if (m == 0) return 0;

    /* Match exact peak cell indices for preserved root joints 0 (Nose) and 17 (Neck) */
    dj_assign_channel(z, c, io_people, ws, m, 0,  act_y0_q6, act_h_q6, ws->group_cands[0], ws->group_cnt[0]);
    dj_assign_channel(z, c, io_people, ws, m, 17, act_y0_q6, act_h_q6, ws->group_cands[0], ws->group_cnt[0]);

    for (int mi = 0; mi < m; ++mi) {
        for (int l = 0; l < Z8_POSE18_NUM_KPTS; ++l) {
            dj_clear_jpt(&ws->solved[mi][l]);
        }
        if (ws->recs[mi].base0.valid && dj_inside(ws->recs[mi].base0.x, ws->recs[mi].base0.y, act_h_q6)) {
            dj_copy_jpt(&ws->solved[mi][0], &ws->recs[mi].base0);
        }
        if (ws->recs[mi].base17.valid && dj_inside(ws->recs[mi].base17.x, ws->recs[mi].base17.y, act_h_q6)) {
            dj_copy_jpt(&ws->solved[mi][17], &ws->recs[mi].base17);
        }
    }

    static const int32_t k_chain0[2] = { 1, 3 };
    static const int32_t k_chain1[3] = { 5, 7, 9 };
    static const int32_t k_chain2[3] = { 11, 13, 15 };
    const int32_t *chains[3] = { k_chain0, k_chain1, k_chain2 };
    const int chain_lens[3]  = { 2, 3, 3 };

    int32_t y84_q6 = (int32_t)(((int64_t)84 * (int64_t)act_h_q6) / 216);

    for (int ci = 0; ci < 3; ++ci) {
        const int32_t *ck = chains[ci];
        int clen = chain_lens[ci];
        for (int s = 0; s < clen; ++s) {
            dj_assign_channel(z, c, io_people, ws, m, ck[s],     act_y0_q6, act_h_q6,
                              ws->group_cands[2 * s],     ws->group_cnt[2 * s]);
            dj_assign_channel(z, c, io_people, ws, m, ck[s] + 1, act_y0_q6, act_h_q6,
                              ws->group_cands[2 * s + 1], ws->group_cnt[2 * s + 1]);
        }
        for (int mi = 0; mi < m; ++mi) {
            const z8_pose18_jrec_t *r = &ws->recs[mi];
            int32_t reach = d_max(2 * r->H, 3 * dj_dist(r->reg_x[17], r->reg_y[17], r->reg_x[0], r->reg_y[0]));
            int crop = ((int32_t)r->reg_y[17] + reach >= act_h_q6 && (int32_t)r->reg_y[17] > y84_q6) ? 1 : 0;
            const z8_pose18_jpt_t *root_pt = (ci == 0) ? &ws->solved[mi][0] : &ws->solved[mi][17];
            dj_solve_chain(ws, mi, crop, act_h_q6, ck, clen, root_pt);
        }
    }

    for (int mi = 0; mi < m; ++mi) {
        z8_pose18_person_t *p = &io_people[ws->p_idx[mi]];
        p->measured = 0u;
        p->fallback = 0u;
        for (int32_t l = 0; l < Z8_POSE18_NUM_KPTS; ++l) {
            p->vis[l]   = ws->recs[mi].vis[l];
            p->conf[l]  = 0u;
            p->heat[l]  = 0u;
            p->xy[l][0] = 0;
            p->xy[l][1] = 0;
            if (out_cells_16x18) out_cells_16x18[mi * 18 + l] = -2;
            const z8_pose18_jpt_t *pt = &ws->solved[mi][l];
            if (!pt->valid) continue;
            p->xy[l][0] = pt->x;
            p->xy[l][1] = (int16_t)((int32_t)pt->y + act_y0_q6);
            p->conf[l]  = pt->conf;
            if (out_cells_16x18) out_cells_16x18[mi * 18 + l] = pt->cell;
            if (pt->cell >= 0) {
                p->measured |= (1u << (uint32_t)l);
                p->heat[l] = (uint16_t)d_sigmoid(c, z[l * Z8_POSE18_GRID_N + (int32_t)pt->cell]);
            } else {
                p->fallback |= (1u << (uint32_t)l);
            }
        }
    }
    return m;
}
