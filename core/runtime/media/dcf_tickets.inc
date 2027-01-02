/* SPDX-License-Identifier: GPL-3.0-only */
/* Open, finalize, event and close may arrive on different tasks. Publish
 * completed JPEG notifications only after releasing the ticket lock.
 * The photo-only build needs no Live Photo jobs or capture buffers. */
static inline int dcf_has_continuous_capture(const DcfState *r) {
#ifdef Z8_NO_LIVE_PHOTO
 (void)r;
 return 0;
#else
 return cont_enabled(r)!=0;
#endif
}

/* V71.7-r16: Bounded TTAS spin (<= 30 us / 256 polls) eliminates single-CAS ticket_drops
 * when Nikon's file/event hooks collide with Model 2A's 2 ms mux_worker poll. */
static __attribute__((noinline,minsize)) int ticket_lock(DcfState *r){
 uint32_t z=0u;
 if(__atomic_compare_exchange_n(&r->ticket_lock,&z,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return 1;
 uint64_t t0=now_us();
 for(unsigned k=0u;k<256u;k++){
  if(LOAD(&r->ticket_lock)==0u){
   z=0u;
   if(__atomic_compare_exchange_n(&r->ticket_lock,&z,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return 1;
  }
#ifdef __aarch64__
  __asm__ volatile("yield":::"memory");
#endif
  uint64_t tn=now_us();
  if(tn>=t0 && tn-t0>=30u)break;
 }
 return 0;
}
static void ticket_unlock(DcfState *r){STORE(&r->ticket_lock,0);}
static struct live_ticket *ticket_table(DcfState *r,unsigned *cap_out) {
#ifdef Z8_NO_LIVE_PHOTO
 *cap_out=sizeof(r->tickets)/sizeof(r->tickets[0]);
 return r->tickets;
#else
 struct live_cont_state *cs=cont_enabled(r);
 if(cs){*cap_out=LIVE_CONT_MAX_TICKETS;return cs->ext_tickets;}
 *cap_out=8u;return r->tickets;
#endif
}
static __attribute__((noinline,minsize)) int ticket_ext_kind(const char *s,uint32_t n) {
 if(n<4u || s[n-4u]!='.')return 0;
 uint32_t e=((uint32_t)(uint8_t)s[n-3u]&~0x20u)
  |(((uint32_t)(uint8_t)s[n-2u]&~0x20u)<<8)
  |(((uint32_t)(uint8_t)s[n-1u]&~0x20u)<<16);
 return e==0x47504au?1:(e==0x464948u?2:(e==0x46454eu?3:0));
}
static __attribute__((minsize)) uint32_t ticket_evict_floor(const DcfState *r) {
#ifdef Z8_NO_LIVE_PHOTO
 return LOAD(&r->ticket_generation);
#else
 const struct live_cont_state *cs=cont_enabled(r);
 if(!cs){
  if(!LOAD(&r->capture.requested) ||
     (LOAD(&r->stream.job)==0u && LOAD(&r->capture.press_mailbox)==0u))
   return LOAD(&r->ticket_generation);
  return LOAD(&r->press_ticket_floor);
 }
 uint32_t floor=UINT32_MAX;
 for(unsigned i=0u;i<LIVE_CONT_MAX_JOBS;i++)
  if(LOAD(&cs->jobs[i].state)!=LIVE_JOB_FREE && cs->jobs[i].ticket_floor<floor)
   floor=cs->jobs[i].ticket_floor;
 uint32_t h=LOAD(&cs->press_head),t=LOAD(&cs->press_tail);
 for(uint32_t k=h;k!=t && k-h<LIVE_CONT_MAX_JOBS;k++)
  if(cs->press_q[k%LIVE_CONT_MAX_JOBS].ticket_floor<floor)
   floor=cs->press_q[k%LIVE_CONT_MAX_JOBS].ticket_floor;
 return floor==UINT32_MAX?LOAD(&r->ticket_generation):floor;
#endif
}
struct live_async_jpg_note {
 char path[32];
 uint64_t size;
 uint32_t epoch;
 uint32_t gen;
 uint32_t file_id;
};

static __attribute__((section(".r463_ext.hdf"),noinline,minsize))
void live_async_jpg_collect(const struct live_ticket *q,
                            struct live_async_jpg_note *notes, unsigned *n_notes, unsigned cap) {
 if(!q || !q->size || *n_notes>=cap) return;
 uint32_t plen=0u;
 while(plen<31u && q->path[plen]) plen++;
 if(ticket_ext_kind(q->path,plen)!=1) return;
 struct live_async_jpg_note *dst=&notes[(*n_notes)++];
 rt_copy(dst->path,q->path,32);
 dst->path[31]=0;
 dst->size=q->size;
 dst->epoch=q->card_epoch;
 dst->gen=q->generation;
 dst->file_id=q->file_id;
}

static __attribute__((section(".r463_ext.hdf"),noinline,minsize))
void live_async_jpg_flush(const struct live_async_jpg_note *notes, unsigned n_notes) {
 for(unsigned i=0u;i<n_notes;i++)
  filmsim_async_notify_dcf_closed(notes[i].path,notes[i].size,notes[i].epoch,
                                  notes[i].gen,notes[i].file_id);
}

static __attribute__((noinline,minsize)) void ticket_recount(DcfState *r,const struct live_ticket *tab,unsigned cap){
 uint32_t n=0u;
 for(unsigned i=0u;i<cap;i++)if(tab[i].open && !tab[i].closed)n++;
 STORE(&r->ticket_active_cnt,n);
}

static __attribute__((noinline,minsize)) void live_ticket_open(DcfState *r,void *file) {
 const uint8_t *p=file;uint32_t fd=*(const uint32_t *)(p+12),id=*(const uint32_t *)(p+0x28),n=*(const uint32_t *)(p+0x94);
 uint32_t disk=fd>>16,slot=fd&0xffff;
 if(disk>1||slot>=30||!n||n>=32||p[0x74+n])return;
#ifdef Z8_NO_LIVE_PHOTO
 if(ticket_ext_kind((const char *)(p+0x74),n)!=1)return;
#else
 struct live_cont_state *cs=cont_enabled(r);
 int k=ticket_ext_kind((const char *)(p+0x74),n);
 /* Model 2A: accept .JPG/.HIF, plus primary A: .NEF when Primary CFB 100LIVE_ is active.
  * When Live Photo is OFF and idle, only track .JPG (needed by HDA1 async HDF): skip .NEF/.HIF
  * so 20 fps dual-card NEF bursts incur zero ticket_lock contention inside Nikon's ExFAT mutex! */
 if(cs){
  if(!k || (k==3 && (!live_storage_primary_100live() || p[0x74]!='A')))return;
 } else if(!LOAD(&r->requested) && !LOAD(&r->stream.job)) {
  if(k!=1)return;
 }
#endif
 uint64_t d=UINT64_C(0xa049d55b0)+(uint64_t)disk*0x3f570+(uint64_t)slot*0x21c8;
 if(!ticket_lock(r)){__atomic_add_fetch(&r->ticket_drops,1,__ATOMIC_RELAXED);return;}
 unsigned cap=0u;struct live_ticket *tab=ticket_table(r,&cap);
 struct live_ticket *t=0;
 struct live_async_jpg_note notes[2];unsigned n_notes=0u;
 /* Native file slots are recycled: a closed ticket on this descriptor is an
  * earlier file a pending Live may still need, so only an in-flight one is reused.
  * V71.7-r28: If an unclosed slot on this descriptor ALREADY finalized (size && success),
  * Nikon's reuse of descriptor d proves the previous file is closed (burst writer delayed
  * 0x408b7c1c teardown) — mark it closed instead of overwriting & dropping its Live Photo! */
 for(unsigned i=0;i<cap;i++)if(tab[i].open && !tab[i].closed && tab[i].descriptor==d){
  if(tab[i].card_epoch!=LOAD(&r->card_epoch)){t=&tab[i];break;}
  if(tab[i].size && tab[i].success){
   tab[i].closed=1;
   live_async_jpg_collect(&tab[i],notes,&n_notes,2u);
   continue;
  }
  t=&tab[i];break;
 }
 if(!t)for(unsigned i=0;i<cap;i++)if(!tab[i].open){t=&tab[i];break;}
 if(!t){uint32_t efloor=ticket_evict_floor(r);
  for(unsigned i=0;i<cap;i++){struct live_ticket *q=&tab[i];
   if(q->closed && q->generation<=efloor && (!t || q->generation<t->generation))t=q;}
  if(!t)for(unsigned i=0;i<cap;i++){struct live_ticket *q=&tab[i];
   if(q->generation<=efloor && (!t || q->generation<t->generation))t=q;}}
 if(t){*t=(struct live_ticket){0};t->descriptor=d;t->fd=fd;t->file_id=id;t->card_epoch=LOAD(&r->card_epoch);t->generation=++r->ticket_generation;
#ifndef Z8_NO_LIVE_PHOTO
  struct live_cont_state *raw_cs=LOAD(&r->cont);
  if(raw_cs)STORE(&raw_cs->cur_ticket_gen,r->ticket_generation);
#endif
  rt_copy(t->path,p+0x74,32);t->open=1;}
 else r->ticket_drops++;
 ticket_recount(r,tab,cap);
 ticket_unlock(r);
 if(n_notes) live_async_jpg_flush(notes,n_notes);
}
__attribute__((minsize))
uint32_t live_finalize_wrap(void *file,uint64_t size) {
 DcfState *r=dcf_state();
 if(file) {
  if(r) STORE(&r->dcf_last_act_us,now_us());
  p0_dcf_cap_on_finalize(file,size);
 }
 if(r && file && LOAD(&r->ticket_active_cnt)!=0u) {
  if(!ticket_lock(r)){__atomic_add_fetch(&r->ticket_drops,1,__ATOMIC_RELAXED);}
  else {
   uint32_t fd=*(uint32_t *)((uint8_t *)file+12);
   uint32_t id=*(uint32_t *)((uint8_t *)file+0x28),epoch=LOAD(&r->card_epoch),count=0;
   unsigned cap=0u;struct live_ticket *tab=ticket_table(r,&cap),*match=0;
   for(unsigned i=0;i<cap;i++) {
    struct live_ticket *q=&tab[i];
    if(q->open && !q->closed && q->fd==fd && q->file_id==id && q->card_epoch==epoch){match=q;count++;}
   }
   if(count==1)match->size=size;else if(count>1 || !dcf_has_continuous_capture(r))r->ticket_drops++;
   ticket_unlock(r);
  }
 }
 return FN(0x4085b6d4,uint32_t (*)(void *,uint64_t))(file,size);
}
__attribute__((minsize))
uint32_t live_event_wrap(uint32_t event,void *payload) {
 uint32_t result=FN(0x406bd954,uint32_t (*)(uint32_t,void *))(event,payload);
 if(event==0x04180002 && payload) p0_dcf_cap_on_event(*(const uint32_t *)payload);
 DcfState *r=dcf_state();if(!r||event!=0x04180002||!payload)return result;
 STORE(&r->dcf_last_act_us,now_us());
 if(
#ifndef Z8_NO_LIVE_PHOTO
    !LOAD(&r->requested) && !LOAD(&r->stream.job) &&
#endif
    LOAD(&r->ticket_active_cnt)==0u && !filmsim_runtime_async_is_busy())
  return result;
 if(!ticket_lock(r)){__atomic_add_fetch(&r->ticket_drops,1,__ATOMIC_RELAXED);return result;}
 uint32_t id=*(uint32_t *)payload,epoch=LOAD(&r->card_epoch);
 unsigned cap=0u,count=0;struct live_ticket *tab=ticket_table(r,&cap);
 uint64_t ts=now_us();
 struct live_async_jpg_note notes[4];unsigned n_notes=0u;
 /* V71.7-r18: Accept dual-card duplicate file_id (Slot A + Slot B) instead of dropping
  * 0x04180002 when count > 1, eliminating the 1.50 s fallback penalty on dual-card shots! */
 for(unsigned i=0;i<cap;i++)if(tab[i].open && tab[i].file_id==id && tab[i].card_epoch==epoch){
  int newly_ok=!tab[i].success;
  if(newly_ok){tab[i].success_us=ts;tab[i].success=1;}
#ifndef Z8_NO_LIVE_PHOTO
  if(newly_ok && tab[i].closed && tab[i].size) live_async_jpg_collect(&tab[i],notes,&n_notes,4u);
#endif
  count++;
 }
 if(!count && !dcf_has_continuous_capture(r))r->ticket_drops++;
 ticket_unlock(r);
 if(n_notes) live_async_jpg_flush(notes,n_notes);
 return result;
}
__attribute__((minsize))
void live_closed_notify(uintptr_t descriptor) {
 DcfState *r=dcf_state();
 live_dcf_note_close(r,descriptor);
 p0_dcf_cap_on_close(descriptor);
 if(!r || LOAD(&r->ticket_active_cnt)==0u)return;
 if(!ticket_lock(r)){__atomic_add_fetch(&r->ticket_drops,1,__ATOMIC_RELAXED);return;}
 unsigned cap=0u;struct live_ticket *tab=ticket_table(r,&cap);uint32_t epoch=LOAD(&r->card_epoch);
 uint64_t tclose=now_us();
 struct live_async_jpg_note notes[4];unsigned n_notes=0u;
 for(unsigned i=0;i<cap;i++)if(tab[i].open && !tab[i].closed && tab[i].descriptor==descriptor && tab[i].card_epoch==epoch){
  tab[i].closed=1;
  if(!tab[i].success && !tab[i].success_us)tab[i].success_us=tclose;
  if(tab[i].size) live_async_jpg_collect(&tab[i],notes,&n_notes,4u);
 }
 ticket_recount(r,tab,cap);
 ticket_unlock(r);
 if(n_notes) live_async_jpg_flush(notes,n_notes);
}
