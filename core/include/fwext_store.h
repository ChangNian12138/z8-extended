// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

enum {
    FX_USE_CARD = 1,
    FX_USE_BODY,
    FX_IMPORT,
    FX_IMPORT_FACES,
    FX_COLLECT,
    FX_PURGE,
    FX_RESUME,
    FX_INSPECT,
    FX_IMPORT_APPS,
    FX_IMPORT_ALL
};
enum {
    FX_IDLE,
    FX_COPY,
    FX_DONE,
    FX_RESTART,
    FX_FULL,
    FX_FAILED,
    FX_NEED_CARD,
    FX_NEED_IMPORT,
    FX_CHECK,
    FX_UNAVAILABLE,
    FX_MAINTAINING,
    FX_PENDING,
    FX_RECOVERED,
    FX_PURGED,
    FX_BLANK,
    FX_PRESENT,
    FX_READ_ONLY,
    FX_STATES
};
int fx_mount(void);
void fx_detach(void);
void fx_request(uint32_t action);
void fx_step(void);
uint32_t fx_status(void);
uint32_t fx_maintenance(void);
uint32_t fx_source(void);
int fx_internal(void);
int fx_boot_drive(uint32_t slot, void *buf);
int fx_airdrop_read(uint64_t offset, void *buf, uint32_t len, uint32_t *got);
int32_t fx_open(const char *, uint32_t, uint32_t);
uint32_t fx_close(int32_t);
uint32_t fx_read(int32_t, void *, uint32_t, uint32_t *);
uint32_t fx_write(int32_t, const void *, uint32_t, uint32_t *, void *);
uint32_t fx_remove(const char *);
uint32_t fx_rename(const char *, const char *);
uint32_t fx_dir_open(const char *, int32_t *);
uint32_t fx_dir_next(int32_t, void *);
uint32_t fx_dir_close(int32_t);
