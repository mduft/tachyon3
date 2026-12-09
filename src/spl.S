# Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
# This file is part of the 'tachyon' operating system.

#include <defs.h>

.global spl_init
.global spl_lock
.global spl_try_lock
.global spl_unlock
.global spl_lock_noirq
.global spl_unlock_noirq
.global spl_locked
.global spl_mine

.type spl_init, @function
.type spl_lock, @function
.type spl_lock_noirq, @function
.type spl_try_lock, @function
.type spl_unlock, @function
.type spl_unlock_noirq, @function
.type spl_locked, @function
.type spl_mine, @function

.size spl_init, .spl_init_end - spl_init
.size spl_lock, .spl_lock_end - spl_lock
.size spl_lock_noirq, .spl_lock_noirq_end - spl_lock_noirq
.size spl_try_lock, .spl_try_lock_end - spl_try_lock
.size spl_unlock, .spl_unlock_end - spl_unlock
.size spl_unlock_noirq, .spl_unlock_noirq_end - spl_unlock_noirq
.size spl_locked, .spl_locked_end - spl_locked
.size spl_mine, .spl_mine_end - spl_mine

spl_init:
    movq $0x0, (%rdi)
    ret
.spl_init_end:

spl_lock:
    push %rdi
    call intr_disable
    pop %rdi
    sub $8, %rsp
    call spl_lock_noirq
    add $8, %rsp
    jmp spl_record_lock
.spl_lock_end:

spl_lock_noirq:
    push %rbx
    push %r12
    sub $8, %rsp
    mov %rdi, %r12
    call cpu_current_id
    add $1, %rax                # argl... cpu with id 0...?
    mov %rax, %rbx              # target value (current cpu's id)

    1:                          # TODO: limit loop count and sleep on every N iterations
    mov $0x0, %rax              # check whether lock is free.
    lock cmpxchg %rbx, (%r12)   # compare and exchange.
    jz 2f                       # if zero, we've got the lock
    call tlb_poll
    pause                       # hint the cpu to improve performance
    jmp 1b                      # and loop back

    2:
    add $8, %rsp
    pop %r12
    pop %rbx
    ret
.spl_lock_noirq_end:

spl_try_lock:
    push %rbx
    push %r12
    sub $8, %rsp
    mov %rdi, %r12
    call intr_disable
    call cpu_current_id
    add $1, %rax                # see above.
    mov %rax, %rbx              # target value (current cpu's id)
    mov $0x0, %rax              # check whether lock is free.
    lock cmpxchg %rbx, (%r12)   # compare and exchange locked
    jnz 1f                      # is not zero, lock was not free.
    call spl_record_lock
    mov $0x1, %rax              # zero, so success, return = true.
    add $8, %rsp
    pop %r12
    pop %rbx
    ret
    1:
    mov $0x1, %rdi
    call intr_enable
    xor %eax, %eax
    add $8, %rsp
    pop %r12
    pop %rbx
    ret
.spl_try_lock_end:

spl_unlock:
    push %rdi
    call spl_record_unlock
    pop %rdi
    movq $0x0, (%rdi)           # a simple mov should suffice on newer cpus.
    mov $0x1, %rdi
    jmp intr_enable
.spl_unlock_end:

spl_unlock_noirq:
    movq $0x0, (%rdi)
    ret
.spl_unlock_noirq_end:

spl_locked:
    mov $0x0, %rax
    cmp %rax, (%rdi)            # test whether locked.
    je 1f                       # free, return false (already in rax).
    mov $0x1, %rax              # locked, return true.
    1:
    ret
.spl_locked_end:
    
spl_mine:
    push %rdi
    call cpu_current_id
    pop %rdi
    add $1, %rax                # see above.
    cmp %rax, (%rdi)            # check whether our ID is in there...
    je 1f                       # we have it! return true;
    mov $0x0, %rax              # it's somebody else's
    ret
    1:
    mov $0x1, %rax              # it's ours.
    ret
.spl_mine_end:

