/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
/* Caller selects a bounded scanline tile. The same winding, baseline,
 * curve subdivision and coverage apply to both playback overlays. */
typedef struct { int16_t area[HIF_ROWS][HIF_COLS]; } HifMask;
static inline uint8_t hif_alpha(int sum) {
    int a=sum<0?-sum:sum;
    return a>=64 ? 255 : (a*4+(a*(64-a))/32);
}

typedef struct { int x,y; } HifPoint;
static HifPoint hif_mid(HifPoint a, HifPoint b) {
    return (HifPoint){(a.x+b.x)/2,(a.y+b.y)/2};
}

/* Signed scanline differences. Four vertical samples per pixel with
 * fractional horizontal coverage. Horizontal edges do not contribute. */
static HIF_DRAW void hif_edge(HifMask *m, HifPoint a, HifPoint b) {
    int sign=1;
    if(a.y>b.y) { HifPoint t=a; a=b; b=t; sign=-1; }
    int dy=b.y-a.y;
    if(!dy) return;
    for(int y=((a.y+1)&~3)+2;y<b.y;y+=4) {
        if((unsigned)y>=HIF_ROWS*16) continue;
        int x=a.x+(b.x-a.x)*(y-a.y)/dy;
        if(x<0) x=0;
        if(x>=HIF_COLS*16) continue;
        int16_t *row=m->area[y>>4];
        row[x>>4]+=sign*(16-(x&15));
        if(x<(HIF_COLS-1)*16) row[(x>>4)+1]+=sign*(x&15);
    }
}

static int hif_delta(const uint8_t **p,int small) {
    int v=*(*p)++;
    return small ? (int8_t)v : (int16_t)(v+(*(*p)++ << 8));
}

static HIF_DRAW void hif_trace(HifMask *m,const uint8_t *data,unsigned count,int size,int top) {
    unsigned n=data[0],start=0,kind=0,left=0;
    const uint8_t *ends=data+2,*on=ends+count-1,*runs=on+(n+7)/8;
    const uint8_t *p=runs+2+runs[0]+256*runs[1];
    runs+=2;
    int x=0,y=0;
    for(unsigned c=0;c<count;c++) {
        unsigned end=c+1<count ? ends[c]+1u : n;
        HifPoint first={0,0},last=first,ctrl=first;
        int pending=0;
        for(unsigned i=start;i<=end;i++) {
            HifPoint q=first;
            int curve=0;
            if(i<end) {
                if(!left) { kind=*runs++; left=(kind&63)+1; }
                --left;
                x+=hif_delta(&p,kind&128);
                y+=hif_delta(&p,kind&64);
                q.x=(x*size+64)/128;
                q.y=((1680-y)*size+64)/128 - 16*top;
                curve=!(on[i>>3]&(1u<<(i&7)));
            }
            if(i==start) { first=last=q; continue; }
            HifPoint dest=curve ? hif_mid(ctrl,q) : q;
            if(pending) {
                HifPoint a=last;
                for(int k=1;k<=4;k++) {
                    int u=4-k;
                    HifPoint b={(last.x*u*u+2*ctrl.x*u*k+dest.x*k*k)/16,
                                 (last.y*u*u+2*ctrl.y*u*k+dest.y*k*k)/16};
                    hif_edge(m,a,b);
                    a=b;
                }
                last=dest;
            } else if(!curve) {
                hif_edge(m,last,q);
                last=q;
            }
            pending=curve;
            ctrl=q;
        }
        start=end;
    }
}
