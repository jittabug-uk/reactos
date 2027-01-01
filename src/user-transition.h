#ifndef NINJA_USER_TRANSITION_H
#define NINJA_USER_TRANSITION_H
#include "user-image.h"
/* QEMU-only synchronous regression with two isolated copies of the embedded trusted fixture.
 * NOT an API for arbitrary applications. IRQs remain disabled throughout. */
int user_transition_boot_test(struct user_image *image,struct user_image *other,struct user_image *windows,struct user_image *linked,struct user_image api[2],struct user_image *lifecycle,struct user_image *reloc);
/* Only the embedded trusted native-subsystem fixture, at CPL3. */
int user_transition_driver_test(struct user_image *driver);
/* Embedded trusted two-module Win32 fixture only. */
int user_transition_dual_test(struct user_image *dormant,struct user_image *pe);
int user_transition_disk_test(struct user_image *dormant,struct user_image *pe,const uint8_t *data,unsigned length,uint32_t expected,uint8_t *output,unsigned *out_len);
struct user_transition_diag {unsigned stage,mode;uint64_t vector,error,rip,cs,cr2;};
struct user_transition_diag user_transition_diagnostic(void);
#endif
