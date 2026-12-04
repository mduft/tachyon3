.section .boot_text
.global bootstrap_x86_64
bootstrap_x86_64:
    ret

.section .text
.global x86_64_idt
x86_64_idt:
    ret

.macro test_section section, symbol
    .section \section, "aw", @nobits
    .global \symbol
    .type \symbol, @object
\symbol:
    .space 64
    .size \symbol, . - \symbol
.endm

test_section .bss, layout_bss
test_section .bss.test, layout_bss_subsection
test_section .lbss, layout_lbss
test_section .lbss.test, layout_lbss_subsection
