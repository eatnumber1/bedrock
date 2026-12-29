// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What has no bitcode: it returns the number after the one that it is given.
    .text
    .globl next_number
next_number:
    leal 1(%rdi), %eax
    ret
    .section .note.GNU-stack,"",@progbits
