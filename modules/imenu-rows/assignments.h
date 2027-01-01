/* SPDX-License-Identifier: GPL-3.0-only */
/* Values are Nikon f1/g1 setting values, not display strings or action IDs. */
typedef struct {
    uint32_t value, title, icon, item[2];
} Info;
#define INFO ((const Info *)ADDRESS(0x42b0b600))
/* One module-specific picker row per mode. It uses None in the native
 * action map. Retain its assignment if that module is switched off. */
#define MODULE_VALUE 255u
#define NONE 38u
#define FUNCTIONS 69u
#define BANKS 4u
#define GET(key) FN(0x403ec398, uint32_t, uint32_t)(key)
static unsigned bank_now(void)
{
    /* C3.11 reads the selector at 0x405182e4. The 0x17xx group holds banked settings. */
    return GET(0x02001613) & 3;
}
static const Info *option(unsigned movie, unsigned value)
{
    for (unsigned i = 0; i < FUNCTIONS; i++)
        if (INFO[i].value == value && INFO[i].item[movie] != 0x4b99)
            return INFO + i;
    return NULL;
}

static unsigned action_for(unsigned movie, unsigned value)
{
    const uint32_t (*map)[2] = (const uint32_t (*)[2])ADDRESS(movie ? 0x42b02cc8 : 0x42b02ae0);
    if (value == 35 && !(FN(movie ? 0x403ace14 : 0x403acda4, unsigned, void)() & 1))
        return movie ? 194 : 110;
    for (unsigned i = 0; i < (movie ? 39u : 55u); i++)
        if (map[i][0] == value)
            return map[i][1];
    return movie ? 209 : 128;
}

/* Only the worker performs I/O. An edit during a save leaves dirty set. */
#include "z8_imenu_store.h"
static ImenuStore body_store;
extern uint32_t ext_crc32_ieee(const uint8_t *, uint32_t);
static Assignments assignments;
static uint32_t dirty, generation;
static unsigned loaded, latest;
static unsigned get_value(unsigned bank, unsigned movie, unsigned i)
{
    return __atomic_load_n(&assignments[bank][movie][i], __ATOMIC_ACQUIRE);
}
static void put_value(unsigned bank, unsigned movie, unsigned i, uint8_t value)
{
    if (__atomic_exchange_n(&assignments[bank][movie][i], value, __ATOMIC_ACQ_REL) != value)
        __atomic_store_n(&dirty, 1, __ATOMIC_RELEASE);
}
static const char *filename(unsigned which)
{
    return which ? "IMGRID1.CFG" : "IMGRID0.CFG";
}
static int imenu_valid(Settings *s)
{
    if (s->magic != GRID_MAGIC)
        return 0;
    uint32_t crc = s->crc;
    s->crc = 0;
    uint32_t actual = ext_crc32_ieee((const uint8_t *)s, sizeof(*s));
    s->crc = crc;
    if (crc != actual)
        return 0;
    for (unsigned b = 0; b < BANKS; b++)
        for (unsigned m = 0; m < 2; m++)
            for (unsigned i = 0; i < SLOTS; i++)
                if (s->values[b][m][i] != MODULE_VALUE && !option(m, s->values[b][m][i]))
                    return 0;
    return 1;
}
static int settings_tick(void)
{
    static const uint8_t defaults[2][SLOTS] = {{7, 24, 11, 27, 0, 3, 29, 17, 33, 32, 8, 30},
                                               {11, 24, 30, 20, 37, 18, 7, 0, 27, 16, 28, 33}};
    Settings s;
    if (!loaded) {
        for (unsigned b = 0; b < BANKS; b++)
            copy(assignments[b], defaults, sizeof(defaults));
        generation = 0;
        if (body_store) {
            int found = body_store(&s, 0);
            if (found < 0)
                return 0;
            if (found) {
                copy(assignments, s.values, sizeof(assignments));
                generation = s.seq;
            }
        } else {
            for (unsigned j = 0; j < 2; j++)
                if (z8_file_read(filename(j), &s, sizeof(s)) == sizeof(s) && imenu_valid(&s) &&
                    (!loaded || (int32_t)(s.seq - generation) > 0)) {
                    copy(assignments, s.values, sizeof(assignments));
                    generation = s.seq;
                    latest = j;
                    loaded = 1;
                }
        }
        loaded = 1;
    }
    if (!__atomic_exchange_n(&dirty, 0, __ATOMIC_ACQ_REL))
        return 1;
    s.magic = GRID_MAGIC;
    s.seq = generation + 1;
    s.crc = 0;
    for (unsigned b = 0; b < BANKS; b++)
        for (unsigned m = 0; m < 2; m++)
            for (unsigned i = 0; i < SLOTS; i++)
                s.values[b][m][i] = get_value(b, m, i);
    s.crc = ext_crc32_ieee((const uint8_t *)&s, sizeof(s));
    int saved = body_store ? body_store(&s, 1) : z8_file_write(filename(latest ^ 1), &s, sizeof(s));
    if (saved > 0) {
        if (!body_store)
            latest ^= 1;
        generation = s.seq;
    } else {
        __atomic_store_n(&dirty, 1, __ATOMIC_RELEASE);
    }
    return 1;
}
