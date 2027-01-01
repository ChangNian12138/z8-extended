/* SPDX-License-Identifier: GPL-3.0-only */
/* Injected in the checked, temporary adapter unit. The shared control block
 * publishes card_change_seen before the worker has finished a new probe. */
#define ACQUIRE(x) __atomic_load_n(&(x),__ATOMIC_ACQUIRE)
#define RELEASE(x,v) __atomic_store_n(&(x),(v),__ATOMIC_RELEASE)
#define CTRL(i) ACQUIRE(((volatile uint32_t *)(uintptr_t)0xa1171b090ULL)[(i)])
#define CARD_EPOCH CTRL(18)
_Static_assert(offsetof(struct state,used)==92 && offsetof(struct state,selected)==1476 &&
               offsetof(struct state,selected_epoch)==1524,"guard field offsets");
static int enabled(void){
 uint32_t epoch=CARD_EPOCH;
 return CTRL(0)==0x31464e5au && CTRL(1)==2 && !CTRL(2) && !(CTRL(13)&512u) &&
        ACQUIRE(*(volatile uint32_t *)(uintptr_t)0xa04b8affcULL)==~epoch && epoch==CARD_EPOCH;
}
static int current_pcm(void){
 uint32_t epoch=CARD_EPOCH;
 return !(ACQUIRE(P->selection_seq)&1u) && ACQUIRE(P->selected)==1 &&
        ACQUIRE(P->selected_epoch)==epoch &&
        enabled() && epoch==CARD_EPOCH;
}
/* Restore and menu submission share the picker's scratch storage. Never
 * wait in the audio task, or resume an operation on a replacement card. */
int m2_io_begin(void){
 uint32_t zero=0,epoch=CARD_EPOCH;
 if(!enabled() || !__atomic_compare_exchange_n(&P->io_busy,&zero,1,0,
      __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 0;
 RELEASE(P->io_epoch,epoch);
 return 1;
}
int m2_io_allowed(void){
 uint32_t epoch=ACQUIRE(P->io_epoch);
 return ACQUIRE(P->io_busy) && epoch==CARD_EPOCH && enabled() && epoch==CARD_EPOCH;
}
void m2_io_end(void){RELEASE(P->io_busy,0);}
uint32_t m2_epoch(void){return ACQUIRE(P->io_epoch);}

#ifdef WAV_RUNTIME
/* Live's two notifications contain a tone and status, not a ticket. Leave
 * all completion and lower-queue ownership with live_shutter_dispatch. */
__attribute__((naked,noinline,used)) void m2_done_hook(uint32_t code,const void *data){
 __asm__ volatile("stp x19, x30, [sp, #-0x10]!; movz x16, #0xd198;"
                  "movk x16, #0x40f9, lsl #16; br x16");
}
static int live_wanted(void){
 void *r=FN(WAV_RUNTIME,void *(*)(void))();
 return r&&FN(WAV_WANTED,int(*)(void *))(r);
}
/* The real Live dispatcher owns the descriptor only while phase != 0 and
 * wake_cancel == 2. Never substitute for a stock fallback or repeated SETUP.
 * Published PCM allocations remain immutable for the whole boot session. */
__attribute__((used,noinline)) static void m2_live_prepare(void *desc){
 struct state *p=P;
 uintptr_t r=(uintptr_t)FN(WAV_RUNTIME,void *(*)(void))();
 uint32_t seq=ACQUIRE(p->selection_seq);
 if(desc && r && !(seq&1u) && current_pcm() && !p->active && !p->cxx_enabled &&
    ACQUIRE(*(uint32_t *)(r+0x5c18)) && NATIVE_U32(r+0x5c2c)==2 &&
    NATIVE_U32(r+0x5c20)<=1 && !(NATIVE_U32(r+0x5c28)&1u)){
  uintptr_t pcm=(uintptr_t)__atomic_load_n(&p->pcm,__ATOMIC_RELAXED);
  uint32_t n=__atomic_load_n(&p->pcm_bytes,__ATOMIC_RELAXED);
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  if(pcm && n && n<=BYTES && !(n&3u) && current_pcm() && seq==ACQUIRE(p->selection_seq)){
   *(uintptr_t *)desc=pcm;
   *(uint32_t *)((uint8_t *)desc+8)=n>262140u?262140u:n;
  }
 }
}
/* Keep the final MOVZ/MOVK/BR adjacent at the true function end, even
 * when the compiler puts cold basic blocks after a C tail call. */
#define WAV_STR_(x) #x
#define WAV_STR(x) WAV_STR_(x)
__attribute__((naked,used,noinline)) uint32_t m2_live_buffer_gate(void *desc){
 __asm__ volatile("stp x0, x30, [sp, #-16]!; bl m2_live_prepare;"
                  "ldp x0, x30, [sp], #16;"
                  "movz w16, #(" WAV_STR(WAV_LIVE_SHUTTER_BUFFER) " & 65535);"
                  "movk w16, #(" WAV_STR(WAV_LIVE_SHUTTER_BUFFER) " >> 16), lsl #16;"
                  "br x16");
}

#else
static int live_wanted(void){return 0;}
#endif

static void end_route(struct state *p){
 p->route=p->armed=p->cxx_pending=p->cxx_enabled=0;
 p->cxx_tail_pending=p->cxx_tail_active=0;
 RELEASE(p->active,0);
}
