/* SPDX-License-Identifier: GPL-3.0-only
 * A real FurryKON ZSP2 through the existing reader and the proposed adapter. */
#include "zsp2.h"
#include "e7_zsp2_adapter_v0.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv) {
    assert(argc==2);
    const size_t n=256+1506336;
    uint8_t *raw=malloc(n);
    FILE *f=fopen(argv[1],"rb");
    assert(raw && f && fread(raw,1,n,f)==n && fgetc(f)==EOF);
    fclose(f);
    const zsp2_layout ok={754,1506336};
    zsp2_view v;
    assert(zsp2_read(raw,n,&ok,1,&v));
    const E7Zsp2 z={v.id,v.header_crc,v.parameter_crc,v.size,v.parts,v.model};
    const E7Zsp2Layout port={754,1506336,384,256,"pcnnp754-v1","airplane"};
    const E7Binding b={0x6fd05601,0x000280d0,754,"bh-02d"};
    E7Model m; E7Package p;
    assert(e7_zsp2_package(&z,&port,1,&b,1,1,1,1,1,&m,&p));
    assert(p.id_key==0x6fd05601 && !strcmp(p.runtime,"bh-02d") && e7_model_ok(&m));
    printf("PASS: ZSP2 file to package, id %08x, content %016llx, runtime %s\n",
           p.id_key,(unsigned long long)p.content,p.runtime);
    free(raw);
    return 0;
}
