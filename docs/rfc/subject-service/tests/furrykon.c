/* SPDX-License-Identifier: GPL-3.0-only
 * FurryKON V3.3C from ZSP2 header values to E7Package. No weights needed. */
#include "e7_zsp2_adapter_v0.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t crc(const char *s) {
    uint32_t c=UINT32_MAX;
    for (;*s;++s) { c^=(uint8_t)*s; for (int j=0;j<8;++j) c=(c>>1)^((0u-(c&1u))&UINT32_C(0xedb88320)); }
    return ~c;
}
static int32_t role(void *ctx,const E7Model *m) { (void)ctx; return strcmp(m->layout,"pcnnp754-v1") || m->bytes!=1506336; }
static int32_t set(void *ctx,const E7Package *p,uint32_t mode) { (void)ctx; (void)mode; return p->model_count!=1 || p->presentation!=E7_APPEND; }
int main(void) {
    /* body<-body_alt, head<-head, eye_left<-eye_left */
    const uint32_t parts=(2u<<3)|(3u<<6)|(5u<<15), key=crc("ye602a.furrykon");
    assert(key==0x6fd05601 && parts==0x000280d0);
    const E7Zsp2Layout port[]={{754,1506336,384,256,"pcnnp754-v1","airplane"}};
    const E7Binding built_in[]={{key,parts,754,"bh-02d"}};
    const E7Validator v={E7_PACKAGE_REV,sizeof(v),4,role,set,NULL};
    E7Zsp2 z={key,0x11111111,0x0ecc1cda,1506336,parts,754};
    E7Model m={0};
    E7Package p={0};
    assert(e7_zsp2_package(&z,port,1,built_in,1,9,1,1,1,&m,&p) && !p.id && !p.revision);
    assert(e7_package_ok(&p,E7_PHOTO,&v) && e7_package_ok(&p,E7_MOVIE,&v) && !strcmp(p.runtime,"bh-02d"));
    uint64_t v33c=p.content;
    /* New weights: same subject and strategy, different content. */
    z.header_crc=0x22222222; z.parameter_crc=0x33333333;
    assert(e7_zsp2_package(&z,port,1,built_in,1,9,1,1,2,&m,&p) && p.id_key==key && p.content!=v33c);
    assert(!strcmp(p.runtime,"bh-02d"));
    /* Another subject on the same network, and a changed output meaning, stay basic. */
    z.id_key=crc("ye602a.kiger");
    assert(e7_zsp2_package(&z,port,1,built_in,1,9,1,1,3,&m,&p) && !strcmp(p.runtime,E7_RUNTIME_BASIC));
    assert(e7_package_ok(&p,E7_PHOTO,&v));
    const E7Binding both[]={{key,parts,754,"bh-02d"},{z.id_key,parts,754,"bh-02d"}};
    assert(!strcmp(e7_zsp2_runtime(&z,both,2),"bh-02d"));
    z.id_key=key; z.parts=0;
    assert(!strcmp(e7_zsp2_runtime(&z,built_in,1),E7_RUNTIME_BASIC));
    /* A layout this Port has not qualified leaves the last good view alone. */
    z.parts=parts; z.model=744; p.generation=77;
    assert(!e7_zsp2_package(&z,port,1,built_in,1,9,1,1,4,&m,&p) && p.generation==77);
    z.model=754; --z.parameter_bytes;
    assert(!e7_zsp2_package(&z,port,1,built_in,1,9,1,1,4,&m,&p));
    m.engine=99; assert(!e7_model_ok(&m));
    m.engine=E7_ENGINE_IPU; m.width=0; assert(!e7_model_ok(&m));
    puts("PASS: FurryKON header to package, weight update, second subject, changed parts, unknown layout");
    return 0;
}
