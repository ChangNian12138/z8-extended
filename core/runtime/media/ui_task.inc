/* SPDX-License-Identifier: GPL-3.0-only */
/* Common C3.11 RTOS task creation and stack checks. */
struct task_record {
    uint32_t attributes,reserved;uintptr_t context,entry;
    uint32_t priority,reserved2;uint64_t stack_bytes;uintptr_t stack;
    uint32_t processor,affinity;
};
_Static_assert(sizeof(struct task_record)==56,"C3.11 task ABI");
_Static_assert(offsetof(struct task_record,processor)==48,"processor ABI");
int la_native_task_start(struct la_native_task *s,void (*entry)(void *),void *context,
        void *stack,uint32_t bytes,uint32_t priority,uint32_t processor,uint32_t affinity) {
    if(!s || s->phase || !entry || ((uintptr_t)entry&3) || !stack ||
       ((uintptr_t)stack&15) || (bytes&15) || bytes<4096 ||
       (uintptr_t)stack>UINTPTR_MAX-bytes || processor<1 || processor>3 ||
       !(affinity&(1u<<(processor-1))))return 0;
    struct task_record r={0,0,(uintptr_t)context,(uintptr_t)entry,priority,0,
                          bytes,(uintptr_t)stack,processor,affinity};
    s->id=FN(UINT64_C(0x40185064),int32_t (*)(const struct task_record *))(&r);
    if(s->id<1){s->native_error=s->id;s->phase=3;return 0;}
    s->phase=1;
    s->native_error=FN(UINT64_C(0x401855e0),int32_t (*)(int32_t))(s->id);
    if(s->native_error){s->phase=3;return 0;}
    s->phase=2;return 1;
}
int la_native_cpu2_start(struct la_native_task *s,void (*entry)(void *),void *context,
                        void *stack,uint32_t bytes,uint32_t priority) {
    return la_native_task_start(s,entry,context,stack,bytes,priority,3,4);
}
void la_native_yield(void) {FN(UINT64_C(0x40187b00),int32_t (*)(uint32_t))(0);}
