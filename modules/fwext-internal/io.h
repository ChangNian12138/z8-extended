// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "fwext_store.h"
#include <stddef.h>
typedef uint32_t U;
typedef uint8_t B;
typedef int32_t I;
enum { PAGE = 2048, BLOCK = 64, BLOCKS = 288, PAGES = BLOCKS * BLOCK, EMPTY = 1, ERROR = -1 };
/* Page read returns 0, EMPTY (verified erased) or ERROR. Only relative indices are accepted. */
int medium(U page, B *data, int program);
int recycle_block(U block);
int fx_erase_allowed(U block);
int fx_page_owned(U row, const B *data);
int fx_permitted(void);
U fx_epoch(void);
char fx_drive(void);
#ifdef FWEXT_TEST
I card_open(const char *, U, U);
U card_close(I);
U card_read(I, void *, U, U *);
U card_write(I, const void *, U, U *, void *);
U card_remove(const char *);
U card_rename(const char *, const char *);
U card_dir_open(const char *, I *);
U card_dir_next(I, void *);
U card_dir_close(I);
#define raw_open card_open
#define raw_dir_open card_dir_open
#else
#define ROM(addr, type) ((type)(uintptr_t)(addr))
#define card_open ROM(0x402dd4f8, I (*)(const char *, U, U))
#define card_close ROM(0x402dd558, U (*)(I))
#define card_read ROM(0x402dd6c8, U (*)(I, void *, U, U *))
#define card_write ROM(0x402dd78c, U (*)(I, const void *, U, U *, void *))
#define card_remove ROM(0x402dda4c, U (*)(const char *))
#define card_rename ROM(0x402dd9fc, U (*)(const char *, const char *))
#define card_dir_open ROM(0x402ddc6c, U (*)(const char *, I *))
#define card_dir_next ROM(0x402ddd1c, U (*)(I, void *))
#define card_dir_close ROM(0x402ddd6c, U (*)(I))
/* Physical paths only for import and veto. Checked against cave.elf by builder. */
I fx_raw_open(const char *, U, U);
U fx_raw_dir(const char *, I *);
#define raw_open fx_raw_open
#define raw_dir_open fx_raw_dir
#endif
