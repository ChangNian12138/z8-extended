/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared DCF write observer. DcfState supplies the last activity timestamp
 * and the 60-bit open-file mask. P0 uses a separate shared mailbox. */
/* r4: Independent Shoot-Photo DCF write-complete observer (0 LL/SC, runs even when
 * Live Photo is OFF and Picture Review is OFF; strictly 1 atomic load when idle). */
#if defined(Z8_MEDIA_HOST_TEST) || (defined(__aarch64__) && !defined(__APPLE__) && !defined(LIVE_HOST_TEST) && !defined(V71R7_HOST_TEST) && !defined(Z8_NO_FACE_PRIORITY))
static LIVE_EXT_SEC int p0_dcf_is_photo_path(const char *s, uint32_t n) {
 if (!s || n != 29u || s[29] != 0) return 0;
 if ((s[0] != 'A' && s[0] != 'B') || s[1] != ':' || s[2] != '\\' ||
     s[3] != 'D' || s[4] != 'C' || s[5] != 'I' || s[6] != 'M' || s[7] != '\\' ||
     s[16] != '\\' || s[25] != '.') return 0;
 if ((s[26] == 'J' && s[27] == 'P' && s[28] == 'G') ||
     (s[26] == 'H' && s[27] == 'I' && s[28] == 'F') ||
     (s[26] == 'N' && s[27] == 'E' && s[28] == 'F')) return 1;
 return 0;
}

static LIVE_EXT_SEC int p0_dcf_same_stem(const volatile char *a, const char *b) {
 for (uint32_t i = 17u; i < 25u; ++i) {
  if (a[i] != b[i]) return 0;
 }
 return 1;
}

static LIVE_EXT_SEC void p0_dcf_cap_publish_done(volatile Z8P0DcfCapMbox *dc, uint32_t req) {
 if (LOAD(&dc->dcf.closed_req_seq) == req) return;
 uint64_t t = now_us();
 dc->dcf.closed_us = t;
 STORE(&dc->dcf.last_activity_us, t);
 dc->dcf.total_closed = dc->dcf.total_closed + 1u;
 __atomic_thread_fence(__ATOMIC_RELEASE);
 STORE(&dc->dcf.closed_req_seq, req);
}

static LIVE_EXT_SEC void p0_dcf_cap_on_open(const void *file) {
 volatile Z8P0DcfCapMbox *dc = z8_p0_dcf_cap_mbox();
 if (LOAD(&dc->c0.magic) != Z8_P0_DCF_CAP_MAGIC || !LOAD(&dc->c0.arm_active)) return;
 uint32_t req = LOAD(&dc->c0.arm_seq);
 if (!req || !file) return;
 const uint8_t *p = (const uint8_t *)file;
 uint32_t fd = *(const uint32_t *)(p + 12u);
 uint32_t id = *(const uint32_t *)(p + 0x28u);
 uint32_t n  = *(const uint32_t *)(p + 0x94u);
 uint32_t disk = fd >> 16u, slot = fd & 0xffffu;
 const char *fpath = (const char *)(p + 0x74u);
 if (disk > 1u || slot >= 30u || !p0_dcf_is_photo_path(fpath, n)) return;
 STORE(&dc->dcf.last_activity_us, now_us());
 if (LOAD(&dc->dcf.closed_req_seq) == req) {
  if (!p0_dcf_same_stem(dc->dcf.path, fpath)) {
   STORE(&dc->dcf.burst_extra_cnt, dc->dcf.burst_extra_cnt + 1u);
  }
  return;
 }
 /* Same req already open: keep shot 1 intact on burst shot 2+, allow same-shot .JPG/.HIF over .NEF */
 if (dc->dcf.open_req_seq == req) {
  if (!p0_dcf_same_stem(dc->dcf.path, fpath)) {
   STORE(&dc->dcf.burst_extra_cnt, dc->dcf.burst_extra_cnt + 1u);
   return;
  }
  char old_ext = dc->dcf.path[26];
  char new_ext = fpath[26];
  if (old_ext == 'J' || (new_ext != 'J' && !(new_ext == 'H' && old_ext == 'N'))) return;
 } else {
  STORE(&dc->dcf.burst_extra_cnt, 0u);
 }
 dc->dcf.open_fd      = fd;
 dc->dcf.open_file_id = id;
 dc->dcf.open_desc    = UINT64_C(0xa049d55b0) + (uint64_t)disk * 0x3f570u + (uint64_t)slot * 0x21c8u;
 dc->dcf.file_size    = 0u;
 dc->dcf.open_flags   = 0u;
 for (uint32_t i = 0u; i < 30u; ++i) dc->dcf.path[i] = fpath[i];
 dc->dcf.path[30] = 0; dc->dcf.path[31] = 0;
 __atomic_thread_fence(__ATOMIC_RELEASE);
 STORE(&dc->dcf.open_req_seq, req);
}

static LIVE_EXT_SEC void p0_dcf_cap_on_finalize(const void *file, uint64_t size) {
 volatile Z8P0DcfCapMbox *dc = z8_p0_dcf_cap_mbox();
 if (LOAD(&dc->c0.magic) != Z8_P0_DCF_CAP_MAGIC || !LOAD(&dc->c0.arm_active) || !file) return;
 uint32_t req = LOAD(&dc->c0.arm_seq);
 if (!req) return;
 const uint8_t *p = (const uint8_t *)file;
 if (p0_dcf_is_photo_path((const char *)(p + 0x74u), *(const uint32_t *)(p + 0x94u))) {
  STORE(&dc->dcf.last_activity_us, now_us());
 }
 if (dc->dcf.open_req_seq != req || LOAD(&dc->dcf.closed_req_seq) == req) return;
 uint32_t fd = *(const uint32_t *)(p + 12u);
 uint32_t id = *(const uint32_t *)(p + 0x28u);
 if (fd == dc->dcf.open_fd && id == dc->dcf.open_file_id) {
  dc->dcf.file_size = size;
  dc->dcf.open_flags |= 1u;
  if ((dc->dcf.open_flags & 4u) && size >= 4096u) p0_dcf_cap_publish_done(dc, req);
 }
}

static LIVE_EXT_SEC void p0_dcf_cap_on_event(uint32_t file_id) {
 volatile Z8P0DcfCapMbox *dc = z8_p0_dcf_cap_mbox();
 if (LOAD(&dc->c0.magic) != Z8_P0_DCF_CAP_MAGIC || !LOAD(&dc->c0.arm_active)) return;
 uint32_t req = LOAD(&dc->c0.arm_seq);
 if (!req) return;
 STORE(&dc->dcf.last_activity_us, now_us());
 if (dc->dcf.open_req_seq != req || LOAD(&dc->dcf.closed_req_seq) == req) return;
 if (file_id == dc->dcf.open_file_id) {
  dc->dcf.open_flags |= 2u;
  if ((dc->dcf.open_flags & 4u) && dc->dcf.file_size >= 4096u) p0_dcf_cap_publish_done(dc, req);
 }
}

static LIVE_EXT_SEC void p0_dcf_cap_on_close(uintptr_t descriptor) {
 volatile Z8P0DcfCapMbox *dc = z8_p0_dcf_cap_mbox();
 if (LOAD(&dc->c0.magic) != Z8_P0_DCF_CAP_MAGIC || !LOAD(&dc->c0.arm_active)) return;
 uint32_t req = LOAD(&dc->c0.arm_seq);
 if (!req || dc->dcf.open_req_seq != req || LOAD(&dc->dcf.closed_req_seq) == req) return;
 if (descriptor == (uintptr_t)dc->dcf.open_desc) {
  STORE(&dc->dcf.last_activity_us, now_us());
  dc->dcf.open_flags |= 4u;
  if (dc->dcf.file_size >= 4096u) p0_dcf_cap_publish_done(dc, req);
 }
}
#else
static inline void p0_dcf_cap_on_open(const void *file) { (void)file; }
static inline void p0_dcf_cap_on_finalize(const void *file, uint64_t size) { (void)file; (void)size; }
static inline void p0_dcf_cap_on_event(uint32_t file_id) { (void)file_id; }
static inline void p0_dcf_cap_on_close(uintptr_t descriptor) { (void)descriptor; }
#endif

static LIVE_EXT_SEC void dcf_mask_set(uint64_t *p, uint64_t bit) {
 (void)__atomic_fetch_or(p, bit, __ATOMIC_ACQ_REL);
}
static LIVE_EXT_SEC void dcf_mask_clr(uint64_t *p, uint64_t bit) {
 (void)__atomic_fetch_and(p, ~bit, __ATOMIC_ACQ_REL);
}
static LIVE_EXT_SEC void live_dcf_note_open(DcfState *r, const void *file) {
 if (!r || !file) return;
 const uint8_t *p = (const uint8_t *)file;
 uint32_t fd = *(const uint32_t *)(p + 12u);
 uint32_t disk = fd >> 16u, slot = fd & 0xffffu;
 if (disk <= 1u && slot < 30u) {
  dcf_mask_set(&r->dcf_open_mask, UINT64_C(1) << (disk * 30u + slot));
 }
 STORE(&r->dcf_last_act_us, now_us());
}
static LIVE_EXT_SEC void live_dcf_note_close(DcfState *r, uintptr_t descriptor) {
 if (!r) return;
 if (descriptor >= UINT64_C(0xa049d55b0)) {
  uint64_t off = (uint64_t)descriptor - UINT64_C(0xa049d55b0);
  uint32_t disk = (off >= UINT64_C(0x3f570)) ? 1u : 0u;
  if (disk) off -= UINT64_C(0x3f570);
  if (off < UINT64_C(0x3f570)) {
   uint32_t slot = (uint32_t)(off / 0x21c8u);
   if (slot < 30u && (uint64_t)slot * 0x21c8u == off) {
    dcf_mask_clr(&r->dcf_open_mask, UINT64_C(1) << (disk * 30u + slot));
   }
  }
 }
 STORE(&r->dcf_last_act_us, now_us());
}
LIVE_EXT_SEC int live_dcf_burst_active(uint64_t now_us_in, uint32_t quiet_ms) {
 DcfState *r = dcf_state();
 if (!r) return 0;
 uint64_t last = LOAD(&r->dcf_last_act_us);
 if (!last) return 0;
 uint64_t now = now_us_in ? now_us_in : now_us();
 if (now <= last || (now - last) < (uint64_t)quiet_ms * UINT64_C(1000)) return 1;
 if (LOAD(&r->dcf_open_mask) != 0u && (now - last) < UINT64_C(8000000)) return 1;
 return 0;
}
