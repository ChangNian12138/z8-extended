// SPDX-License-Identifier: GPL-3.0-only
#define main fwext_base_suite
#include "test_fwext_store.c"
#undef main
#define ROM_CARD_OPEN fx_open
#define ROM_CARD_READ fx_read
#define ROM_CARD_WRITE fx_write
#define ROM_CARD_CLOSE fx_close
#define cfg_epoch fx_epoch
#define cfg_writable fx_permitted
static void nf_dcache_clean(const void *p, U n) {
    (void)p;
    (void)n;
}
static void make_fen_path(char out[64], char drive, const char *name) {
    snprintf(out, 64, "%c:\\FWEXT\\%s", drive, name);
}
static int legacy_read(const char *name, void *dst, U cap, U *got) {
    I fd = fx_open(name, 0, 32);
    if (fd < 0)
        return 0;
    U rc = fx_read(fd, dst, cap, got);
    return !fx_close(fd) && !rc;
}
#include "../core/runtime/ext_menu/settings.inc"
int main(void) {
    init_controller();
    card = 1;
    add("AFOPT0.CFG", 64);
    add("FACE_C2.BIN", 8192);
    CfgStore store = {0};
    CfgImage *img = &store.current;
    img->magic = CFG_MAGIC;
    memset(buf, 17, 108);
    assert(cfg_key("IMGRID1.CFG") && cfg_put(img, "IMGRID1.CFG", buf, 108));
    img->crc = cfg_crc(img);
    add("Z8SET0.CFG", cfg_bytes(img));
    memcpy(items[2].data, img, cfg_bytes(img));
    add("LUTS\\Warm\\soft.cube", 4000);
    restart_store(0);
    run(FX_IMPORT, FX_DONE);
    run(FX_USE_BODY, FX_RESTART);
    card = 0;
    restart_store(1);
    check("FACE_C2.BIN", items[1].data, 8192);
    U n;
    assert(cfg_mount(&store, 'B'));
    assert(cfg_store_get(&store, "B:\\FWEXT\\IMGRID1.CFG", buf, 108, &n) && n == 108 && buf[0] == 17);
    assert(cfg_store_get(&store, "B:\\FWEXT\\AFOPT0.CFG", buf, 64, &n) && n == 64);
    memset(buf, 83, 64);
    assert(cfg_store_save(&store, "B:\\FWEXT\\GYROFLO1.CFG", buf, 64));
    assert(cfg_store_save(&store, "B:\\FWEXT\\SQ0.CFG", buf, 32));
    restart_store(1);
    memset(&store, 0, sizeof store);
    assert(cfg_mount(&store, 'B') && store.current.count == 4);
    assert(cfg_store_get(&store, "B:\\FWEXT\\GYROFLO1.CFG", buf, 64, &n) && n == 64 && buf[0] == 83);
    assert(cfg_store_get(&store, "B:\\FWEXT\\IMGRID1.CFG", buf, 108, &n) && buf[0] == 17);
    assert(find(s.files, s.root.count, "GYROFLO1.CFG") < 0 && find(s.files, s.root.count, "SQ0.CFG") < 0);
    puts("PASS: internal import, model, legacy AF and shared settings through cardless restart");
}
