/* CPU exceptions and legacy hardware interrupts. */
.section .text,"ax"
.code64
.macro ISR number, error=0
.global isr_\number
isr_\number:
    .if !\error
        pushq $0
    .endif
    pushq $\number
    jmp exception_common
.endm
ISR 0
ISR 1
ISR 2
ISR 3
ISR 4
ISR 5
ISR 6
ISR 7
ISR 8,1
ISR 9
ISR 10,1
ISR 11,1
ISR 12,1
ISR 13,1
ISR 14,1
ISR 15
ISR 16
ISR 17,1
ISR 18
ISR 19
ISR 20
ISR 21,1
ISR 22
ISR 23
ISR 24
ISR 25
ISR 26
ISR 27
ISR 28
ISR 29,1
ISR 30,1
ISR 31
exception_common:
    cli
    cld
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    mov %rsp,%rdi
    and $-16,%rsp
    call kernel_exception
1:  hlt
    jmp 1b


.macro IRQ number
.global irq_\number
irq_\number:
    pushq $\number
    jmp irq_common
.endm
IRQ 0
IRQ 1
IRQ 2
IRQ 3
IRQ 4
IRQ 5
IRQ 6
IRQ 7
IRQ 8
IRQ 9
IRQ 10
IRQ 11
IRQ 12
IRQ 13
IRQ 14
IRQ 15
irq_common:
    cld
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    mov 120(%rsp),%rdi
    mov %rsp,%r12
    and $-16,%rsp
    call hardware_irq
    mov %r12,%rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    add $8,%rsp
    iretq

.section .rodata,"a"
.balign 8
.global exception_stubs
exception_stubs:
.quad isr_0,isr_1,isr_2,isr_3,isr_4,isr_5,isr_6,isr_7
.quad isr_8,isr_9,isr_10,isr_11,isr_12,isr_13,isr_14,isr_15
.quad isr_16,isr_17,isr_18,isr_19,isr_20,isr_21,isr_22,isr_23
.quad isr_24,isr_25,isr_26,isr_27,isr_28,isr_29,isr_30,isr_31
.balign 8
.global irq_stubs
irq_stubs:
.quad irq_0,irq_1,irq_2,irq_3,irq_4,irq_5,irq_6,irq_7,irq_8,irq_9,irq_10,irq_11,irq_12,irq_13,irq_14,irq_15
.section .note.GNU-stack,"",@progbits
