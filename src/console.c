/* Copyright (c) 2026 by Markus Duft
 * This file is part of the 'tachyon' operating system. */
#include "console.h"
#include "cga.h"
#include "extp.h"
#include "intr.h"
#include "io.h"
#include "ioapic.h"
#include "ipc.h"
#include "lapic.h"
#include "log.h"
#include "sched.h"
#include "thread.h"

#define KEY_QUEUE_SIZE 128

static char queue[KEY_QUEUE_SIZE];
static size_t head, count;
static bool overflow, left_shift, right_shift, caps, extended;
static bool keyboard_ready;

static char const plain[128] = {
    [2]='1', [3]='2', [4]='3', [5]='4', [6]='5', [7]='6', [8]='7', [9]='8',
    [10]='9', [11]='0', [12]='-', [13]='=', [14]='\b', [15]='\t',
    [16]='q', [17]='w', [18]='e', [19]='r', [20]='t', [21]='y', [22]='u',
    [23]='i', [24]='o', [25]='p', [26]='[', [27]=']', [28]='\n',
    [30]='a', [31]='s', [32]='d', [33]='f', [34]='g', [35]='h', [36]='j',
    [37]='k', [38]='l', [39]=';', [40]='\'', [41]='`', [43]='\\',
    [44]='z', [45]='x', [46]='c', [47]='v', [48]='b', [49]='n', [50]='m',
    [51]=',', [52]='.', [53]='/', [57]=' '
};
static char const shifted[128] = {
    [2]='!', [3]='@', [4]='#', [5]='$', [6]='%', [7]='^', [8]='&', [9]='*',
    [10]='(', [11]=')', [12]='_', [13]='+', [26]='{', [27]='}', [39]=':',
    [40]='"', [41]='~', [43]='|', [51]='<', [52]='>', [53]='?'
};

static void console_key(uint8_t code) {
    if(code == 0xe0 || code == 0xe1) {
        extended = true;
        return;
    }
    if(extended) {
        extended = false;
        return;
    }
    bool release = (code & 0x80) != 0;
    code &= 0x7f;
    if(code == 42) {
        left_shift = !release;
        return;
    }
    if(code == 54) {
        right_shift = !release;
        return;
    }
    if(release)
        return;
    if(code == 58) {
        caps = !caps;
        return;
    }
    char ch = plain[code];
    bool shift = left_shift || right_shift;
    if(ch >= 'a' && ch <= 'z') {
        if(shift != caps)
            ch -= 'a' - 'A';
    } else if(shift && shifted[code]) {
        ch = shifted[code];
    }
    if(!ch)
        return;
    if(count == KEY_QUEUE_SIZE) {
        overflow = true;
    } else {
        queue[(head + count) % KEY_QUEUE_SIZE] = ch;
        ++count;
    }
    sched_wake((uintptr_t)&queue);
}

static bool console_interrupt(interrupt_t* state) {
    (void)state;
    uint8_t status = inb(0x64);
    if(status & 1) {
        uint8_t code = inb(0x60);
        if(!(status & 0x20))
            console_key(code);
    }
    lapic_eoi();
    return true;
}

static bool controller_wait(bool output) {
    for(unsigned int i = 0; i < 100000; ++i) {
        uint8_t status = inb(0x64);
        if(output ? (status & 1) : !(status & 2))
            return true;
        asm volatile("pause");
    }
    return false;
}

void console_init(void) {
    if(!controller_wait(false))
        goto failed;
    outb(0x20, 0x64);
    if(!controller_wait(true))
        goto failed;
    uint8_t config = inb(0x60);
    if(!controller_wait(false))
        goto failed;
    outb(0x60, 0x64);
    if(!controller_wait(false))
        goto failed;
    outb((config | 0x41) & ~0x10, 0x60);
    if(!controller_wait(false))
        goto failed;
    outb(0xae, 0x64);
    intr_add(IRQ_NUM(1), console_interrupt);
    ioapic_enable(1, lapic_cpuid());
    keyboard_ready = true;
    return;
failed:
    error("PS/2 keyboard controller not available\n");
}

static ipc_status_t console_service(ipc_message_t* message) {
    switch(message->method) {
    case IpcConsoleRead:
        if(message->length)
            return IpcInvalidMessage;
        if(!keyboard_ready)
            return IpcUnsupported;
        if(overflow) {
            overflow = false;
            head = count = 0;
            return IpcNoResources;
        }
        if(!count) {
            sched_wait(thr_current(), (uintptr_t)&queue);
            return IpcWouldBlock;
        }
        message->value = (unsigned char)queue[head];
        head = (head + 1) % KEY_QUEUE_SIZE;
        --count;
        return IpcOk;
    case IpcConsoleWrite: {
        char text[IPC_INLINE_MAX + 1];
        for(size_t i = 0; i < message->length; ++i) {
            if(!message->data[i])
                return IpcInvalidMessage;
            text[i] = message->data[i];
        }
        text[message->length] = 0;
        cga_write(text);
        return IpcOk;
    }
    default:
        return IpcUnsupported;
    }
}

static ipc_service_desc_t const console_desc = {
    .endpoint = IpcEndpointConsole,
    .handler = console_service,
};

static ipc_service_desc_t const* console_extp(void) {
    return &console_desc;
}

INSTALL_EXTENSION(EXTP_IPC_SERVICE, console_extp, "console")
