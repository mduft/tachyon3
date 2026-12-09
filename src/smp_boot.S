# Copyright (c) 2026 by Markus Duft
# This file is part of the 'tachyon' operating system.

.section .text
.code16
.global smp_boot_start
.global smp_boot_end
.global smp_boot_gdt
.global smp_boot_gdtr
.global smp_boot_protected
.global smp_boot_far32
.global smp_boot_long
.global smp_boot_far64
.global smp_boot_cr3
.global smp_boot_stack
.global smp_boot_entry
.global smp_boot_argument

smp_boot_start:
    cli
    cld
    mov %cs, %ax
    mov %ax, %ds
    movzwl %ax, %ebx
    shl $4, %ebx
    lgdt (smp_boot_gdtr - smp_boot_start)
    mov %cr0, %eax
    or $1, %eax
    mov %eax, %cr0
    ljmpl *(smp_boot_far32 - smp_boot_start)

.code32
smp_boot_protected:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %cr4, %eax
    or $0x20, %eax
    mov %eax, %cr4
    mov (smp_boot_cr3 - smp_boot_start)(%ebx), %eax
    mov %eax, %cr3
    mov $0xc0000080, %ecx
    rdmsr
    or $0x100, %eax
    wrmsr
    mov %cr0, %eax
    or $0x80010000, %eax
    mov %eax, %cr0
    ljmpl *(smp_boot_far64 - smp_boot_start)(%ebx)

.code64
smp_boot_long:
    mov %cr4, %rax
    or $0x80, %rax
    mov %rax, %cr4
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov smp_boot_stack(%rip), %rsp
    and $-16, %rsp
    xor %ebp, %ebp
    mov smp_boot_argument(%rip), %rdi
    call *smp_boot_entry(%rip)
1:  cli
    hlt
    jmp 1b

.balign 8
smp_boot_gdt:
    .quad 0
    .quad 0x00cf9a000000ffff
    .quad 0x00cf92000000ffff
    .quad 0x00af9a000000ffff
smp_boot_gdtr:
    .word 31
    .long 0
smp_boot_far32:
    .long 0
    .word 0x08
smp_boot_far64:
    .long 0
    .word 0x18
smp_boot_cr3:
    .long 0
.balign 8
smp_boot_stack:
    .quad 0
smp_boot_entry:
    .quad 0
smp_boot_argument:
    .quad 0
smp_boot_end:
