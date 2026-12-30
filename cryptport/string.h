#ifndef NINJA_CRYPTO_STRING_H
#define NINJA_CRYPTO_STRING_H
#include <stddef.h>
/* Freestanding declarations for already-linked netport/runtime.c.
 * Keep hosted libc fortification out of BearSSL kernel objects only. */
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
#endif
