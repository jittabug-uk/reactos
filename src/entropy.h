#ifndef NINJA_ENTROPY_H
#define NINJA_ENTROPY_H
#include <stdint.h>
#include <stddef.h>
#define NINJA_ENTROPY_SEED_HEX 96u
#define NINJA_ENTROPY_MAX 256u
#define NINJA_ENTROPY_LIMIT 4096u
enum { NINJA_RNG_RDSEED=1,NINJA_RNG_RDRAND=2,NINJA_RNG_EXTERNAL=4 };
/* Advertised CPU support is not proof that an instruction succeeds.
 * This interface is for serialized kernel-thread use only. */
unsigned ninja_entropy_sources(void);
int ninja_entropy_fill(void *,size_t);
int ninja_entropy_nonce(void *,uint64_t,uint8_t [32]);
/* Exactly 48 bytes of fresh secret CSPRNG output from a trusted machine.
 * Caller supplies a writable, private 96-byte hex buffer. It is erased
 * even on failure (up to 96 bytes). One import per boot; never a password or reused seed.
 * No statistical test can establish that an operator's seed is random. */
int ninja_entropy_seed_hex(char *,size_t);
void ninja_entropy_forget(void);
/* Testable CPU boundary: word() returns 1 iff carry was set, 0 retry.
 * This is direct hardware output, not an RDRAND seed for another DRBG. */
int ninja_entropy_collect(unsigned,void *,int (*)(void *,unsigned,uint64_t *),void *,size_t);
#endif
