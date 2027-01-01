/* Original bounded test export; not Microsoft's ntoskrnl or a driver runtime.
 * The fixture runs only in a controlled CPL3 test. x64 UNICODE_STRING has 16-byte layout. */
#include "user-abi.h"
.text
.global RtlInitUnicodeString
RtlInitUnicodeString:
    xor %eax,%eax
    test %rdx,%rdx
    jz done
scan:
    cmpw $0,(%rdx,%rax)
    je done
    add $2,%eax
    cmp $65532,%eax
    jb scan
done:
    mov %ax,(%rcx)
    test %rdx,%rdx
    jz store
    add $2,%eax
store:
    mov %ax,2(%rcx)
    movl $0,4(%rcx)
    mov %rdx,8(%rcx)
    ret

.global IoCreateDevice
IoCreateDevice:
    mov $NINJA_SYS_NT_DEVICE_CREATE,%eax
    int $0x80
    ret
.global IoDeleteDevice
IoDeleteDevice:
    mov $NINJA_SYS_NT_DEVICE_DELETE,%eax
    int $0x80
    ret

.global IofCompleteRequest
IofCompleteRequest:
    mov $NINJA_SYS_NT_IRP_COMPLETE,%eax
    int $0x80
    ret

.global ExAllocatePool2
ExAllocatePool2:
    mov %r8d,%r8d
    mov $NINJA_SYS_NT_POOL_ALLOC,%eax
    int $0x80
    ret
.global ExFreePoolWithTag
ExFreePoolWithTag:
    mov %edx,%edx
    mov $NINJA_SYS_NT_POOL_FREE,%eax
    int $0x80
    ret

.global IoCreateSymbolicLink
IoCreateSymbolicLink:
    mov $NINJA_SYS_NT_LINK_CREATE,%eax
    int $0x80
    ret
.global IoDeleteSymbolicLink
IoDeleteSymbolicLink:
    mov $NINJA_SYS_NT_LINK_DELETE,%eax
    int $0x80
    ret
