/* SPDX-License-Identifier: GPL-3.0-only */
/* Experimental C3.11 storage for the extra i-menu assignments only.
 * No filesystem, general-purpose journal or diagnostic records. Each edit
 * appends a complete snapshot to the next usable block. The last good block
 * is never the target of a program or erase. */
#include <stddef.h>
#include <stdint.h>
#include "z8_imenu_store.h"
#include "z8_features.h"
typedef uint32_t U;
typedef uint8_t B;
enum { PAGE = 2048, BLOCK = 64, BLOCKS = 3, PAGES = BLOCKS * BLOCK, EMPTY = 1, ERROR = -1 };
#define TAG 0x354e4d49u /* IMN5 */
typedef struct {
    U tag, row;
    Settings settings;
} Snapshot;
_Static_assert(sizeof(Snapshot) == 116, "IMN5 header");

static struct {
    U scan, used[BLOCKS], retired, last, epoch;
    int failed;
    Settings newest;
    B data[PAGE];
} ring;

static int grid_permitted(void)
{
    return !ring.failed && z8_body_permitted(ring.epoch);
}
static void transfer(void *to, const volatile void *from, U n)
{
    for (U i = 0; i < n; i++)
        ((B *)to)[i] = ((const volatile B *)from)[i];
}

/* A row number and its inverse footer distinguish a torn snapshot from
 * unrecognized data. Only complete, valid pages are eligible for erase. */
static int decode(U row, const volatile B *p, Settings *out)
{
    Snapshot s;
    transfer(&s, p, sizeof(s));
    if (s.tag != TAG || s.row != row)
        return ERROR;
    U footer;
    transfer(&footer, p + PAGE - sizeof(U), sizeof(U));
    if (footer != ~(TAG ^ row ^ s.settings.seq) || !z8_imenu_validate(&s.settings))
        return 0;
    for (U i = sizeof(s); i < PAGE - sizeof(U); i++)
        if (p[i] != 255)
            return ERROR;
    transfer(out, &s.settings, sizeof(*out));
    return 1;
}
static int grid_page_owned(U row, const volatile B *p)
{
    Settings s;
    return decode(row, p, &s) == 1 && (int32_t)(ring.newest.seq - s.seq) > 0;
}
static int grid_erase_allowed(U b)
{
    return b < BLOCKS && ring.scan == PAGES && ring.used[b] == BLOCK && ring.newest.magic == GRID_MAGIC &&
           ring.last / BLOCK != b && !(ring.retired & (1u << b)) && grid_permitted();
}
#include "controller.h"

static int stop_io(void)
{
    if (!ring.failed)
        z8_body_result(0);
    ring.failed = 1;
    return ERROR;
}

/* Limit startup work per tick. A hole in an old block (interrupted
 * erase) or a torn program retires the block. Never fill a hole. */
static int restore(Settings *out)
{
    for (U budget = 8; budget && ring.scan < PAGES; budget--) {
        U row = ring.scan, b = row / BLOCK;
        int r = medium(row, ring.data, 0);
        if (r == ERROR)
            return stop_io();
        ring.scan++;
        if (r == EMPTY)
            continue;
        Settings s;
        int valid = decode(row, ring.data, &s);
        if (valid < 0)
            return stop_io();
        if (!valid || ring.used[b] != row % BLOCK)
            ring.retired |= 1u << b;
        ring.used[b]++;
        if (valid && (!ring.newest.magic || (int32_t)(s.seq - ring.newest.seq) > 0)) {
            transfer(&ring.newest, &s, sizeof(s));
            ring.last = row;
        }
    }
    if (ring.scan < PAGES)
        return ERROR;
    if (ring.retired & (ring.retired - 1))
        return stop_io();
    if (!ring.newest.magic)
        return 0;
    transfer(out, &ring.newest, sizeof(*out));
    return 1;
}

static int append(Settings *s)
{
    if (ring.scan != PAGES || !z8_imenu_validate(s) || s->seq != ring.newest.seq + 1)
        return stop_io();
    U b = ring.newest.magic ? (ring.last / BLOCK + 1) % BLOCKS : 0;
    if (ring.retired & (1u << b))
        b = (b + 1) % BLOCKS;
    if (ring.newest.magic && b == ring.last / BLOCK)
        return stop_io();
    if (ring.used[b] == BLOCK) {
        /* Check the survivor on media immediately before reclamation.
         * The controller rechecks every victim page under the stock lock. */
        Settings survivor;
        if (medium(ring.last, ring.data, 0) || decode(ring.last, ring.data, &survivor) != 1 ||
            survivor.seq != ring.newest.seq || survivor.crc != ring.newest.crc || recycle_block(b))
            return stop_io();
        ring.used[b] = 0;
    }
    U row = b * BLOCK + ring.used[b];
    Snapshot snap;
    snap.tag = TAG;
    snap.row = row;
    transfer(&snap.settings, s, sizeof(*s));
    transfer(ring.data, &snap, sizeof(snap));
    for (U i = sizeof(snap); i < PAGE - sizeof(U); i++)
        ring.data[i] = 255;
    U footer = ~(TAG ^ row ^ s->seq);
    transfer(ring.data + PAGE - sizeof(U), &footer, sizeof(footer));
    if (medium(row, ring.data, 1))
        return stop_io();
    ring.used[b]++;
    ring.last = row;
    transfer(&ring.newest, s, sizeof(*s));
    z8_body_result(1);
    return 1;
}

static int access_settings(Settings *s, int write)
{
    ring.epoch = z8_body_epoch();
    if (!grid_permitted())
        return ERROR;
    return write ? append(s) : restore(s);
}
void imenu_nand_tick(void)
{
    if (!ring.failed)
        z8_imenu_update(access_settings);
}
