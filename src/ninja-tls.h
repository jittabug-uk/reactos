#ifndef NINJA_TLS_H
#define NINJA_TLS_H
#include "https.h"
/* Serialized kernel TLS 1.2 singleton. Clock is explicitly confirmed by
 * operator in UTC; never trust an unverified RTC or unauthenticated NTP. */
int ninja_tls_set_utc(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
enum ninja_tls_readiness { NINJA_TLS_READY,NINJA_TLS_CLOCK_REQUIRED,NINJA_TLS_ENTROPY_REQUIRED,NINJA_TLS_BUSY };
enum ninja_tls_readiness ninja_tls_readiness(void);
const struct https_provider *ninja_tls_provider(void);
#ifdef NINJA_TLS_TEST
#include "bearssl.h"
void ninja_tls_test_anchors(const br_x509_trust_anchor *,size_t);
#endif
#endif
