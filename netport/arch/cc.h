#ifndef NINJA_LWIP_CC_H
#define NINJA_LWIP_CC_H
#include <stdint.h>
#include <stddef.h>
/* x86-64. Keep packed network headers and exact-width types. */
#define BYTE_ORDER LITTLE_ENDIAN
#define LWIP_NO_CTYPE_H 1
#define PACK_STRUCT_STRUCT __attribute__((packed))
#define LWIP_PLATFORM_DIAG(x) do { } while (0)
void ninja_net_assert(const char *message);
#define LWIP_PLATFORM_ASSERT(x) ninja_net_assert(x)
uint32_t ninja_net_rand(void);
#define LWIP_RAND() ninja_net_rand()
#endif
