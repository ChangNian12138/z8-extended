# SPDX-License-Identifier: GPL-3.0-only
"""Adapt a temporary upstream tree for callback ownership across a re-probe."""
from __future__ import annotations

import json
from pathlib import Path

from .livefix import _replace_once, _sha


def _patch(text, changes):
    for key, value in changes:
        text = _replace_once(text, key, value, key[:50])
    return text


def _adapter(src, live):
    helpers = Path(__file__).with_suffix('.inc').read_text(encoding='utf-8')
    if live is not None:
        prefix = ''.join(f'#define WAV_{name.upper()} {live[name]:#x}\n'
                         for name in ('runtime', 'wanted', 'live_shutter_buffer'))
        helpers = prefix + helpers
    layout = 'reserved_live' if live is not None else 'reserved_regular'
    anchor = 'void m2_notice_slot(uint32_t slot,uint32_t code,const void *data) {'
    return _patch(src, [
        ('cxx_tail_bytes,cxx_tail_requests;\n};',
         'cxx_tail_bytes,cxx_tail_requests;\n'
         ' uint32_t ' + layout + '[2],selection_seq,selected_epoch,io_busy,io_epoch;\n};'),
        (anchor, helpers + '\n' + anchor),
        (' if(w[0]!=s->kind)', ''' if(ACQUIRE(s->completed)){p->duplicates++;return;}
 if(p->current!=slot+1){p->stale++;return;}
 if(w[0]!=s->kind)'''),
        ('if(w[1]){p->rejects++;if(p->current==slot+1){p->active=p->armed=0;p->cxx_enabled=p->cxx_tail_pending=p->cxx_tail_active=0;p->route=0;}}',
         'if(w[1]){p->rejects++;RELEASE(s->completed,1);end_route(p);}'),
        ('if(p->current==slot+1)p->active=p->armed=0;else {p->stale++;return;}',
         'p->armed=0;RELEASE(p->active,0);'),
        ('  if(s->bootstrap){', '''  if(!current_pcm() || w[1]){end_route(p);return;}
  if(s->bootstrap){'''),
        ('if(p->slots[i].completed==1)', 'if(ACQUIRE(p->slots[i].completed)==1)'),
        ('NATIVE_U32(0xa038febb4ULL))return;',
         'NATIVE_U32(0xa038febb4ULL) || NATIVE_U32(0xa038febb8ULL))return;'),
        (' if(args[3]==0x40f9d194u && !p->selected)m2_restore_for_audio();',
         ''' args[10]=0; /* hook_api allocates an uninitialized stack frame */
 if(!enabled() || args[3]!=0x40f9d194u)return 0;
 if(!current_pcm() && !p->active){
  end_route(p);
  /* A built-in Type was explicitly selected in SAFE. No profile write
   * was permitted, so suppress automatic restore for this card epoch. */
  if(ACQUIRE(p->selected)!=2 || ACQUIRE(p->selected_epoch)!=CARD_EPOCH)m2_restore_for_audio();
 }
 if(!current_pcm())return 0;'''),
        (' p->magic=0x4d325313u;p->route=1;', ''' /* A captured Live request borrows no registration. Keep the stock
  * callback, the full selection length, and the one-segment request. */
 if(!bootstrap && !p->cxx_enabled && !p->cxx_tail_pending && !p->cxx_tail_active &&
    live_wanted()){args[1]=1;return 0;}
 p->magic=0x4d325313u;'''),
        ('p->inputs++;args[10]=p->inputs;', 'if(!++p->inputs)++p->inputs;args[10]=p->inputs;'),
        (' if(slot==p->used || args[10]!=p->inputs)return;',
         ''' if(!args[10] || slot==p->used || args[10]!=p->inputs ||
    p->current!=slot+1 || ACQUIRE(p->slots[slot].completed))return;
 args[10]=0;'''),
        ('  if(p->current==slot+1){p->active=p->armed=0;p->cxx_enabled=p->cxx_tail_pending=p->cxx_tail_active=0;p->route=0;}',
         '''  /* Native enqueue failed. No callback registration escaped. */
  end_route(p);RELEASE(p->slots[slot].completed,2);'''),
        ('void m2_pcm(uint64_t *args) {', 'void m2_pcm(uint64_t *args) {\n if(!current_pcm())return;'),
        *[(sig, sig + '\n if(!current_pcm())return 0;') for sig in (
            'uint32_t m2_flags(uint32_t flags) {', 'uint32_t m2_terminal(uintptr_t caller){',
            'uint32_t m2_fast_timer(uintptr_t timer) {')],
        *[(sig, sig + '\n if(!current_pcm())return;') for sig in (
            'void m2_composite(void) {', 'void m2_cxx_stop(void) {')],
        ('static void cxx_tail_request(void){',
         'static void cxx_tail_request(void){\n if(!current_pcm()){end_route(P);return;}'),
        (' struct state *p=P;\n if(!pcm ||', ' struct state *p=P;\n if(!p->active && !current_pcm())end_route(p);\n if(!pcm ||'),
        (' p->pcm=pcm;p->pcm_bytes=bytes;p->selected_file=file;p->route=0;',
         ''' uint32_t epoch=CARD_EPOCH;
 if(!enabled() || (ACQUIRE(p->io_busy) && !m2_io_allowed()))return 1;
 __atomic_fetch_add(&p->selection_seq,1,__ATOMIC_ACQ_REL);
 __atomic_store_n(&p->pcm,pcm,__ATOMIC_RELAXED);
 __atomic_store_n(&p->pcm_bytes,bytes,__ATOMIC_RELAXED);
 p->selected_file=file;p->route=0;RELEASE(p->selected_epoch,epoch);
 if(!enabled() || CARD_EPOCH!=epoch){
  RELEASE(p->selected,0);
  __atomic_store_n(&p->pcm,0,__ATOMIC_RELAXED);
  __atomic_store_n(&p->pcm_bytes,0,__ATOMIC_RELAXED);
  __atomic_fetch_add(&p->selection_seq,1,__ATOMIC_RELEASE);return 1;
 }
 __atomic_fetch_add(&p->selection_seq,1,__ATOMIC_RELEASE);'''),
        ('return __atomic_load_n(&P->selected,__ATOMIC_ACQUIRE);', 'return (uint32_t)current_pcm();'),
    ])


def _picker(src):
    src = _patch(src, [
        ('uint16_t diagnostic_label[20];', 'uint16_t diagnostic_label[20];uint32_t card_epoch;'),
        ('static void file_path(char path[128],const struct file *f){',
         '_Static_assert(offsetof(struct picker,count)==12,"picker row count");\n'
         'static void file_path(char path[128],const struct file *f){'),
        ('void m2_restore_for_audio(void){', 'static void restore_inner(void){'),
        ('void mark2_discovery_submit(void **outer){', 'static void submit_inner(void **outer){'),
        (' f->root=mount[0];', ' if(!mount || !m2_io_allowed())return 0;f->root=mount[0];'),
        ('static int ensure_directory(char root){',
         'static int ensure_directory(char root){\n if(!m2_io_allowed())return 1;'),
        (' p->directory_create_attempts++;', ' if(!m2_io_allowed())return 1;\n p->directory_create_attempts++;'),
        (' p->directory_seen=0;\n rc=FN(0x402db09c', ' p->directory_seen=0;\n if(!m2_io_allowed())return 1;\n rc=FN(0x402db09c'),
        ('   p->errors[storage]=FN(0x402db09c', '   if(!m2_io_allowed())break;\n   p->errors[storage]=FN(0x402db09c'),
        ('*(uint8_t **)(HOLDER+0x10)=(uint8_t *)p->rows;',
         'if(!m2_io_allowed())return;*(uint8_t **)(HOLDER+0x10)=(uint8_t *)p->rows;__atomic_thread_fence(__ATOMIC_RELEASE);'),
        ('p->active=0;publish_rows();return;', 'p->active=0;if(m2_io_allowed())publish_rows();return;'),
        ('   FN(0x405a5878,void(*)(void **))(outer);', '   if(m2_io_allowed())FN(0x405a5878,void(*)(void **))(outer);'),
    ])
    mount = 'FN(0x4031bee0,const char *(*)(uint32_t))'
    if src.count(mount) != 5:
        raise ValueError('Unexpected WAV mount access')
    src = src.replace(mount, 'checked_mount')
    src = src.replace('#define K ', '''extern int m2_io_begin(void);
extern void m2_io_end(void);
extern uint32_t m2_epoch(void);
static const char *checked_mount(uint32_t card){
 return m2_io_allowed()?FN(0x4031bee0,const char *(*)(uint32_t))(card):0;
}
#define K ''')
    return src + '''
static void picker_enter(void **outer,int restore){
 if(!m2_io_begin())return;
 if(m2_io_allowed()){
  struct picker *p=K;
  if(p->card_epoch!=m2_epoch()){
   p->count=p->published=p->restore_attempted=0;
   p->import_status=p->persist_status=0;
   __atomic_store_n(&p->card_epoch,m2_epoch(),__ATOMIC_RELEASE);
  }
  if(restore)restore_inner();else submit_inner(outer);
 }
 m2_io_end();
}
void m2_restore_for_audio(void){picker_enter(0,1);}
void mark2_discovery_submit(void **outer){picker_enter(outer,0);}
'''


def _native(src):
    return _patch(src, [
        ('    struct native_file *f=ctx;', '    if(!m2_io_allowed()){*owned=0;return 1;}\n    struct native_file *f=ctx;'),
        ('    uint32_t status=CALL(', '    if(!m2_io_allowed()){*owned=0;return 1;}\n    uint32_t status=CALL('),
        ('    *bytes=CALL(', '    if(!m2_io_allowed())return 1;\n    *bytes=CALL('),
        ('    return CALL(0x40863b38', '    if(!m2_io_allowed())return 1;\n    return CALL(0x40863b38'),
    ])


def _profile(src):
    if src.count('struct file f;init(&f,path);uint32_t status=') != 2:
        raise ValueError('Unexpected WAV profile file handles')
    src = src.replace('struct file f;init(&f,path);uint32_t status=',
                      'if(!m2_io_allowed())return 1;\n struct file f;init(&f,path);\n'
                      ' if(!m2_io_allowed())return 1;\n uint32_t status=')
    src = _patch(src, [
        ('if(!bad && FN(', 'if(!bad && !m2_io_allowed())bad=1;\n if(!bad && FN('),
        ('if(bad)return 1;', 'if(bad || !m2_io_allowed())return 1;'),
    ])
    if src.count('if(!bad)bad=FN(') != 2:
        raise ValueError('Unexpected WAV profile transfer')
    return src.replace('if(!bad)bad=FN(', 'if(!bad)bad=!m2_io_allowed() || FN(')


def patch_source(root: Path, live: dict[str, int] | None):
    z8 = root / 'z8cardwav'
    path = z8 / 'source-provenance.json'
    prov = json.loads(path.read_text(encoding='utf-8'))
    changes = {}
    for file, update in (('adapter.c', lambda text: _adapter(text, live)), ('picker.c', _picker),
                         ('mark2_native_file.c', _native), ('profile_native.c', _profile)):
        src = z8 / 'firmware' / file
        raw = src.read_bytes()
        if _sha(raw) != prov['files'][file]['adapted_sha256']:
            raise ValueError(f'Upstream source identity changed: {file}')
        text = update(raw.decode('utf-8'))
        if file != 'adapter.c':
            text = 'extern int m2_io_allowed(void);\n' + text
        changes[src] = text.encode('utf-8')
        prov['files'][file]['adapted_sha256'] = _sha(changes[src])
    for src, raw in changes.items():
        src.write_bytes(raw)
    path.write_text(json.dumps(prov, indent=2) + '\n', encoding='utf-8')
