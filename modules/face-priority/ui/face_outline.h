/* SPDX-License-Identifier: GPL-3.0-only
 * Scalar outline rasterizer. The builder verifies each HIF record against
 * the exact stock image and optional supplemental font before linking.
 * No heap, GUI calls, shared cache or floating point on the drawing thread.
 */
#ifdef Z8_FACE_HIF
#include "face_hif.h"
#if defined(__ELF__) && defined(__aarch64__)
#define FACE_DRAW __attribute__((section(".face_ux_font.draw"),noinline,minsize))
#endif
#endif
#ifndef FACE_DRAW
#define FACE_DRAW
#endif

/* A glyph is traced in bands of eight rows, so the mask fits on the drawing
 * thread's stack at the full size of the stock popup text. */
#define FACE_MAX_EM 40
#define HIF_DRAW FACE_DRAW
#define HIF_COLS FACE_MAX_EM
#define HIF_ROWS 8
#ifdef Z8_FACE_HIF
#include "../../../core/include/z8_hif_raster.h"
typedef HifMask FaceMask;
#else
typedef struct { int16_t area[HIF_ROWS][HIF_COLS]; } FaceMask;
#endif

static void face_dot(FaceMask *m,int size,int x,int y) {
    if(x>=0 && x<size && (unsigned)y<HIF_ROWS) m->area[y][x]=255;
}

static FACE_DRAW void face_glyph(FaceMask *m,const Z8EnrollGlyph20 *g,int size,int top) {
    memset(m,0,sizeof(*m));
#ifdef Z8_FACE_HIF
    unsigned idx=(unsigned)(g-k_z8_enroll_font20_table);
    unsigned count=face_index[idx].count;
    if(count) {
        hif_trace(m,FACE_RECORD(face_index[idx].at),count,size,top);
        for(int y=0;y<HIF_ROWS;y++) {
            int sum=0;
            for(int x=0;x<size;x++) {
                sum+=m->area[y][x];
                m->area[y][x]=hif_alpha(sum);
            }
        }
        return;
    }
#endif
    if(!g->bw || !g->bh) return;
    if(g->codepoint==0x2713u) {
        /* Procedural clean-room checkmark (no third-party glyph data). */
        int x0=(size*2)/10, y0=(size*55)/100;
        int x1=(size*42)/100, y1=(size*78)/100;
        int x2=(size*85)/100, y2=(size*22)/100;
        for(int t=0;t<=16;t++) {
            int px=x0+((x1-x0)*t)/16, py=y0+((y1-y0)*t)/16-top;
            face_dot(m,size,px,py);
            face_dot(m,size,px,py+1);
        }
        for(int t=0;t<=24;t++) {
            int px=x1+((x2-x1)*t)/24, py=y1+((y2-y1)*t)/24-top;
            face_dot(m,size,px,py);
            face_dot(m,size,px,py+1);
        }
        return;
    }
    /* Minimal .notdef hollow box fallback (only used in --skip-fontzh or non-HIF host builds). */
    int x0=(g->xoff*size)/20, y0=(g->yoff*size)/20;
    int x1=((g->xoff+g->bw)*size+19)/20 - 1;
    int y1=((g->yoff+g->bh)*size+19)/20 - 1;
    if(x1>=size) x1=size-1;
    if(y1>=size) y1=size-1;
    for(int y=y0;y<=y1;y++) for(int x=x0;x<=x1;x++) {
        if(x==x0 || x==x1 || y==y0 || y==y1) face_dot(m,size,x,y-top);
    }
}

/* CJK glyphs take a full em, as in the stock menus. */
static int face_advance(const Z8EnrollGlyph20 *gl,int size) {
    return gl && gl->codepoint>=0x3000u ? size : ((gl?gl->advance:10)*size+10)/20;
}

static FACE_DRAW void face_text(uint8_t *rgba,uint32_t w,uint32_t h,int x,int y,int limit,
                                const char *s,int track,uint8_t r,uint8_t g,uint8_t b,
                                int size,int rotation) {
    if(!rgba || !s || size<1 || size>FACE_MAX_EM) return;
    FaceMask m;
    while(*s) {
        const Z8EnrollGlyph20 *gl=font20_find(utf8_next_cp(&s));
        int step=face_advance(gl,size);
        if(x+step>limit) break;
        for(int top=0;gl && gl->bw && top<size;top+=HIF_ROWS) {
            face_glyph(&m,gl,size,top);
            for(int j=0;j<HIF_ROWS && top+j<size;j++) for(int i=0;i<size && x+i<limit;i++) {
                uint8_t a=(uint8_t)m.area[j][i];
                if(!a) continue;
                if(rotation>=0) hud_blend_px(rgba,rotation,x+i,y+top+j,r,g,b,a);
                else font20_blend_buf_px(rgba,w,h,x+i,y+top+j,r,g,b,a);
            }
        }
        x+=step+track<4 ? 4 : step+track;
    }
}

FACE_DRAW void z8_face_text_rgb(uint8_t *rgba,uint32_t w,uint32_t h,int x,int y,int limit,
                                const char *s,int size,uint8_t r,uint8_t g,uint8_t b) {
    face_text(rgba,w,h,x,y,limit,s,0,r,g,b,size,-1);
}

FACE_DRAW void z8_face_text(uint8_t *rgba,uint32_t w,uint32_t h,int x,int y,int limit,
                            const char *s,int size,uint8_t ink) {
    face_text(rgba,w,h,x,y,limit,s,0,ink,ink,ink,size,-1);
}

FACE_DRAW int z8_face_width(const char *s,int size) {
    int width=0;
    while(*s) {
        const Z8EnrollGlyph20 *gl=font20_find(utf8_next_cp(&s));
        width+=face_advance(gl,size);
    }
    return width;
}

FACE_DRAW int z8_face_icon_width(unsigned id) {
#ifdef Z8_FACE_STOCK_ICONS
    if(id < (unsigned)(sizeof(face_icon_meta)/sizeof(*face_icon_meta))) {
        return (int)face_icon_meta[id].w;
    }
#else
    (void)id;
#endif
    return 0;
}

FACE_DRAW int z8_face_icon(uint8_t *rgba,uint32_t w,uint32_t h,int x,int y,unsigned id,
                           uint8_t r,uint8_t g,uint8_t b) {
#ifdef Z8_FACE_STOCK_ICONS
    if(!rgba || id >= (unsigned)(sizeof(face_icon_meta)/sizeof(*face_icon_meta))) return 0;
    unsigned iw=face_icon_meta[id].w, ih=face_icon_meta[id].h;
    const uint8_t *p=face_icon_rle+face_icon_meta[id].off;
    unsigned total=iw*ih, pos=0;
    while(pos<total) {
        uint8_t code=*p++;
        uint8_t a=(uint8_t)((code>>4)*17u);
        unsigned run=(code&15u)+1u;
        if(a) {
            for(unsigned k=0;k<run && pos<total;++k,++pos) {
                font20_blend_buf_px(rgba,w,h,x+(int)(pos%iw),y+(int)(pos/iw),r,g,b,a);
            }
        } else {
            pos+=run;
        }
    }
    return 1;
#else
    (void)rgba; (void)w; (void)h; (void)x; (void)y; (void)id; (void)r; (void)g; (void)b;
    return 0;
#endif
}

/* Replace square corners with an antialiased arc over black or the LV scrim.
 * The straight edges and interior have already been drawn by the caller. */
FACE_DRAW void z8_face_corners(uint8_t *rgba,int w,int h,int x,int y,int bw,int bh,
                               int radius,int border,uint32_t color) {
    if(radius<=border || border<0 || radius>bw/2 || radius>bh/2) return;
    int inner=radius-border;
    for(int j=0;j<radius;j++) for(int i=0;i<radius;i++) {
        int dx=2*i+1,dy=2*j+1;
        int d=dx*dx+dy*dy;
        int outer=128+(4*radius*radius-d)*32/radius;
        int inside=128+(4*inner*inner-d)*32/inner;
        if(inside>=255) continue;
        if(outer>255) outer=255;
        if(outer<0) outer=0;
        if(inside<0) inside=0;
        for(int k=0;k<4;k++) {
            unsigned px=x+(k&1 ? bw-radius+i : radius-1-i);
            unsigned py=y+(k&2 ? bh-radius+j : radius-1-j);
            if(px>=(unsigned)w || py>=(unsigned)h) continue;
            uint8_t *q=rgba+4*(py*w+px);
            for(int c=0;c<4;c++) {
                int bg=c==3 ? (color&255) : 0;
                int fg=c==3 ? 255 : ((color>>(24-8*c))&255);
                q[c]=(q[c]*inside+fg*(outer-inside)+bg*(255-outer)+127)/255;
            }
        }
    }
}

/* ---- Stock popup parts -----------------------------------------------------
 * Measured on the playback popups of firmware 3.11. One canvas pixel is one
 * line of a 480 line screen. The key guides are not touch targets, so they are
 * drawn without boxes, as the camera does in the viewfinder. */

static void face_blend(uint8_t *rgba,uint32_t w,uint32_t h,int x,int y,uint32_t rgb,unsigned a) {
    font20_blend_buf_px(rgba,w,h,x,y,(uint8_t)(rgb>>16),(uint8_t)(rgb>>8),(uint8_t)rgb,(uint8_t)a);
}

FACE_DRAW void z8_face_fill(uint8_t *rgba,uint32_t w,uint32_t h,int x,int y,int bw,int bh,uint32_t rgb) {
    for(int j=0;j<bh;j++) for(int i=0;i<bw;i++) face_blend(rgba,w,h,x+i,y+j,rgb,255);
}

static int face_part(int v) { return v<0 ? 0 : v>16 ? 16 : v; }

/* Black box with the soft grey outline of the stock popups. Radius 9, the line
 * covers 4/8 to 19/8 pixels from the edge. Everything outside stays untouched. */
FACE_DRAW void z8_face_box(uint8_t *rgba,uint32_t w,uint32_t h,int l,int t,int r,int b,unsigned alpha) {
    for(int y=t;y<b;y++) for(int x=l;x<r;x++) {
        int i=x-l<r-1-x ? x-l : r-1-x, j=y-t<b-1-y ? y-t : b-1-y;
        int outer,inner,d=8*(i<j?i:j);
        if(i<9 && j<9) {
            outer=inner=0;
            for(int sy=1;sy<8;sy+=2) for(int sx=1;sx<8;sx+=2) {
                int u=(9-i)*8-sx, v=(9-j)*8-sy;
                outer+=u*u+v*v<=68*68;
                inner+=u*u+v*v<=53*53;
            }
        } else {
            outer=face_part((d+4)*2);
            inner=face_part((d-11)*2);
        }
        face_blend(rgba,w,h,x,y,0,alpha*(unsigned)outer/16u);
        face_blend(rgba,w,h,x,y,0x787878,255u*(unsigned)(outer-inner)/16u);
    }
}

FACE_DRAW void z8_face_line(uint8_t *rgba,uint32_t w,uint32_t h,int left,int right,int cy,
                            const char *s,int size,uint32_t rgb) {
    while(size>16 && z8_face_width(s,size)>right-left) --size;
    face_text(rgba,w,h,left,cy-size/2,right,s,0,(uint8_t)(rgb>>16),(uint8_t)(rgb>>8),(uint8_t)rgb,size,-1);
}

static const char *face_key_name(unsigned id) {
    return id==Z8_FACE_ICON_OK ? "OK" : id==Z8_FACE_ICON_DISP ? "DISP" :
           id==Z8_FACE_ICON_TRASH ? "DEL" : "MENU";
}

/* Right aligned key guide. Returns the right edge for the next one. */
FACE_DRAW int z8_face_hint(uint8_t *rgba,uint32_t w,uint32_t h,int right,int cy,unsigned icon,const char *text) {
    int cap=z8_face_icon_width(icon), drawn=cap>0;
    if(!drawn) cap=z8_face_width(face_key_name(icon),24);
    int x=right-cap-4-z8_face_width(text,Z8_FACE_EM);
    if(drawn) z8_face_icon(rgba,w,h,x,cy-16,icon,191,191,191);
    else z8_face_line(rgba,w,h,x,right,cy,face_key_name(icon),24,0xbfbfbf);
    z8_face_line(rgba,w,h,x+cap+4,right,cy,text,Z8_FACE_EM,0xbfbfbf);
    return x-18;
}

/* One row of the stock list popup. */
FACE_DRAW void z8_face_row(uint8_t *rgba,uint32_t w,uint32_t h,int l,int t,int r,const char *text,
                           int selected,int next) {
    uint32_t ink=selected ? 0 : 0xffffff;
    z8_face_fill(rgba,w,h,l,t,r-l,56,selected ? 0xfbd624 : 0x222222);
    z8_face_line(rgba,w,h,l+8,r-32,t+28,text,Z8_FACE_EM,ink);
    if(next) {
        uint8_t v=(uint8_t)ink;
        z8_face_icon(rgba,w,h,r-14-z8_face_icon_width(Z8_FACE_ICON_NEXT)/2,t+19,Z8_FACE_ICON_NEXT,v,v,v);
    }
}

/* A tick in the ring of the stock (!) icon, 47 pixels across. */
static FACE_DRAW void face_tick(uint8_t *rgba,uint32_t w,uint32_t h,int cx,int cy) {
    for(int j=-24;j<=24;j++) for(int i=-24;i<=24;i++) {
        unsigned hits=0;
        for(int sy=-3;sy<=3;sy+=2) for(int sx=-3;sx<=3;sx+=2) {
            int x=i*8+sx, y=j*8+sy, d=x*x+y*y;
            int u=x+80, v=y-8, p=x+24, q=y-64;
            int left=(u-v)*(u-v)<=2*16*16 && u+v>=0 && u+v<=112;
            int cross=p*120+q*104, along=p*104-q*120;
            int right=cross>=-2540 && cross<=2540 && along>=0 && along<=25216;
            hits+=(d>=170*170 && d<=190*190) || left || right || p*p+q*q<=256;
        }
        face_blend(rgba,w,h,cx+i,cy+j,0xbfbfbf,(hits*255u+8u)/16u);
    }
}

/* The framed person of the live view icon in one colour. */
static FACE_DRAW void face_mark(uint8_t *rgba,uint32_t w,uint32_t h,int cx,int cy) {
    for(int j=0;j<52;j++) for(int i=0;i<52;i++) {
        unsigned hits=0;
        for(int sy=1;sy<8;sy+=2) for(int sx=1;sx<8;sx+=2)
            hits+=z8_face_mark_at((i*8+sx)*240/416,(j*8+sy)*240/416)!=0u;
        face_blend(rgba,w,h,cx-26+i,cy-26+j,0xbfbfbf,(hits*255u+8u)/16u);
    }
}

/* Message box over the live view or photo. " · " in the text starts a new line.
 * The first key guide is the rightmost one. An empty guide text omits it. */
FACE_DRAW void z8_face_dialog(uint8_t *rgba,uint32_t w,uint32_t h,int icon,const char *text,const char *more,
                              unsigned key,const char *hint,unsigned key2,const char *hint2) {
    char first[64];
    unsigned n=0;
    while(text[n] && n<sizeof(first)-1 &&
          !(text[n]==' ' && text[n+1]=='\xc2' && text[n+2]=='\xb7' && text[n+3]==' ')) {
        first[n]=text[n];
        ++n;
    }
    first[n]=0;
    if(text[n]==' ' && !more[0]) more=text+n+4;
    int lines=more[0] ? 2 : 1, bw=w>=504 ? 480 : (int)w-24, bh=117+48*lines;
    int l=((int)w-bw)/2, t=(int)h/2-1-bh/2, cx=(int)w/2;
    /* Stock boxes show the picture at one fifth. Over a list they are solid. */
    int solid=rgba[4u*(w*(h/2u)+w/2u)+3u]==255u;
    z8_face_box(rgba,w,h,l,t,l+bw,t+bh,solid ? 255 : 204);
    if(icon==Z8_FACE_DLG_DONE) face_tick(rgba,w,h,cx,t+28);
    else if(icon==Z8_FACE_DLG_FACE) face_mark(rgba,w,h,cx,t+28);
    else {
        uint32_t ink=icon==Z8_FACE_DLG_ERROR ? 0xf04749 : 0xbfbfbf;
        if(!z8_face_icon(rgba,w,h,cx-z8_face_icon_width(Z8_FACE_ICON_WARN)/2,t+5,Z8_FACE_ICON_WARN,
                         (uint8_t)(ink>>16),(uint8_t)(ink>>8),(uint8_t)ink))
            z8_face_fill(rgba,w,h,cx-3,t+10,6,36,ink);
    }
    z8_face_line(rgba,w,h,l+22,l+bw-22,t+80,first,Z8_FACE_EM,0xffffff);
    if(lines==2) z8_face_line(rgba,w,h,l+22,l+bw-22,t+128,more,Z8_FACE_EM,0xffffff);
    int right=l+bw-12;
    if(hint[0]) right=z8_face_hint(rgba,w,h,right,t+bh-26,key,hint);
    if(hint2[0]) z8_face_hint(rgba,w,h,right,t+bh-26,key2,hint2);
}

/* One name on every page. The default labels of older galleries count people in
 * the order they were added, which is not the order shown on screen. */
FACE_DRAW const char *z8_face_person(char out[24],unsigned person,const char *label) {
    unsigned n=0;
    if(label && label[0] && !(label[0]=='V' && label[1]=='I' && label[2]=='P')) {
        while(n<15 && label[n]) { out[n]=label[n]; ++n; }
    } else {
        const char *name="人物 ";
        while(*name) out[n++]=*name++;
        out[n++]=(char)('0'+person%10u);
    }
    out[n]=0;
    return out;
}
