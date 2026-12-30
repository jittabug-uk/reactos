#ifndef NINJA_TLS_H
#define NINJA_TLS_H
#include "https.h"
/* Serialized kernel TLS 1.2 singleton. Clock is explicitly confirmed by
 * operator in UTC; never trust an unverified RTC or unauthenticated NTP. */
int ninja_tls_set_utc(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
const struct https_provider *ninja_tls_provider(void);
#ifdef NINJA_TLS_TEST
#include "bearssl.h"
void ninja_tls_test_anchors(const br_x509_trust_anchor *,size_t);
#endif
#endif
