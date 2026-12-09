/* Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
 * This file is part of the 'tachyon' operating system. */

#include "uapi.h"
#include "vmem.h"
#include "vmem_mgmt.h"
#include "ldsym.h"
#include "paging.h"
#include "log.h"

static ipc_status_t SECTION(SECT_USER_CODE) uapi_log(log_level_t level, char const* text);
static ipc_status_t SECTION(SECT_USER_CODE) uapi_uptime(uapi_word_t* result);

static uapi_desc_t const SECTION(SECT_USER_DATA) uapi_desc = {
    .syscall=uapi_sysc_call,
    .log=uapi_log,
    .uptime=uapi_uptime,
};

static ipc_status_t SECTION(SECT_USER_CODE) uapi_log(log_level_t level, char const* text) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcLogWrite;
    message.value = level;
    message.length = 0;
    while(message.length < IPC_INLINE_MAX && text[message.length]) {
        message.data[message.length] = text[message.length];
        ++message.length;
    }
    if(text[message.length])
        return IpcTooLarge;
    return uapi_sysc_call(SysIpcCall, IpcEndpointLog, (uintptr_t)&message);
}

static ipc_status_t SECTION(SECT_USER_CODE) uapi_uptime(uapi_word_t* result) {
    ipc_message_t message;
    message.version = IPC_MESSAGE_VERSION;
    message.method = IpcTimeUptime;
    message.length = 0;
    message.value = 0;
    ipc_status_t status = uapi_sysc_call(SysIpcCall, IpcEndpointTime, (uintptr_t)&message);
    if(status == IpcOk)
        *result = message.value;
    return status;
}

uintptr_t SECTION(SECT_USER_CODE) uapi_sysc_call(syscall_t call, volatile uintptr_t p0, volatile uintptr_t p1) {
    volatile uintptr_t res;

    // TODO: sysenter, etc.?
    
    asm volatile(
        "\tint %1\n"
        "\tmov %%rax, %0\n"
        : "=a"(res)
        : "i"(SYSC_INTERRUPT), "D"(call), "S"(p0), "d"(p1)
        : "memory");

    return res;
}

void SECTION(SECT_USER_CODE) uapi_thr_trampoline(thread_start_t entry) {
    entry(&uapi_desc);

    uapi_sysc_call(SysThrExit, 0, 0);
    /* never reached - as the thread is aborting, it will never be re-scheduled */
}

static void _uapi_map_from_to(uintptr_t* sv, uintptr_t* sp, uintptr_t* ev, uintptr_t* ep) {
    // attention: keep sv and sp synchronous!
    while(sv < ev && sp < ep) {
        vmem_mgmt_add_global_mapping((uintptr_t)sp, sv, PG_USER | PG_GLOBAL);

        if(!vmem_map(spc_current(), (phys_addr_t)sp, sv, PG_USER | PG_GLOBAL)) {
            fatal("failed to map UAPI in current address space!\n");
        }
        
        sv += PAGE_SIZE_4K / sizeof(*sv);
        sp += PAGE_SIZE_4K / sizeof(*sp);
    }
}

void uapi_init() {
    // copy userspace code to fresh phys memory, and add a mapping /somewhere/.
    size_t uapi_code_sz = ((size_t)&_core_lma_user_ecode) - ((size_t)&_core_lma_user_code);
    size_t uapi_data_sz = ((size_t)&_core_lma_user_edata) - ((size_t)&_core_lma_user_data);

    trace("uapi sz: code: %d bytes, data: %d bytes\n", uapi_code_sz, uapi_data_sz);

    _uapi_map_from_to(&_core_vma_user_code, &_core_lma_user_code, &_core_vma_user_ecode, &_core_lma_user_ecode);
    _uapi_map_from_to(&_core_vma_user_data, &_core_lma_user_data, &_core_vma_user_edata, &_core_lma_user_edata);
}

