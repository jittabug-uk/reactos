/* Real IMAGE_TLS_DIRECTORY64 produced by GNU PE linker. This fixture
 * statically describes one initialized word and eight zero-fill bytes. */
#include "user-abi.h"
.section .tls,"aw"
.align 8
.global ninja_tls_start,ninja_tls_end
ninja_tls_start: .quad NINJA_WIN_TLS_INIT
ninja_tls_end:
.data
.align 4
.global ninja_tls_index
ninja_tls_index: .long 0xffffffff
.section .rdata,"a"
.align 8
.global _tls_used
_tls_used:
.quad ninja_tls_start,ninja_tls_end,ninja_tls_index,ninja_tls_callbacks
.long 8,0
.global ninja_tls_callbacks
ninja_tls_callbacks: .quad ninja_tls_callback,0
.text
.global ninja_tls_callback
ninja_tls_callback:
    movabs $0x100000000000,%rax
    cmp %rax,%rcx
    jne .Ltls_done
    test %r8,%r8
    jne .Ltls_done
    cmpl $0,ninja_tls_index(%rip)
    jne .Ltls_done
    mov %gs:0x58,%rax
    test %rax,%rax
    jz .Ltls_done
    mov (%rax),%rax
    test %rax,%rax
    jz .Ltls_done
    cmpq $NINJA_WIN_TLS_INIT,(%rax)
    jne .Ltls_done
    cmp $1,%edx
    jne .Ltls_detach
    cmpq $0,8(%rax)
    jne .Ltls_done
    movq $NINJA_WIN_TLS_ATTACHED,8(%rax)
    ret
.Ltls_detach:
    test %edx,%edx
    jne .Ltls_done
    cmpq $NINJA_WIN_TLS_RAN,8(%rax)
    jne .Ltls_done
    movq $NINJA_WIN_TLS_DETACHED,8(%rax)
.Ltls_done:
    ret
.section .note.GNU-stack,"",@progbits
