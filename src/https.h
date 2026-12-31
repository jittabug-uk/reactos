#ifndef NINJA_HTTPS_H
#define NINJA_HTTPS_H
#include <stddef.h>
#include <stdint.h>
#include "network.h"
/* TLS engine integration, not a crypto implementation. The provider is
 * trusted kernel code: TLS >=1.2, peer certificate chain, trusted time,
 * hostname verification, CSPRNG, no early data or anonymous/PSK fallback.
 * The native provider uses a bounded BearSSL TLS 1.2 profile. */
enum { HTTPS_IO_WAIT=-2, HTTPS_IO_ERROR=-1 };
struct https_io {
    void *context;
    int (*send)(void *,const uint8_t *,size_t);
    int (*recv)(void *,uint8_t *,size_t); /* 0 raw TCP EOF, NOT authenticated EOF */
};
struct https_provider {
    void *context;
    int (*begin)(void *,const char *,const struct https_io *);
    int (*handshake)(void *); /* 1 done, 0 wait, negative error */
    int (*verified)(void *); /* exactly 1 only after policy + chain/name/time verification */
    int (*write)(void *,const uint8_t *,size_t);
    int (*read)(void *,uint8_t *,size_t); /* WAIT, ERROR, positive bytes, 0 ONLY close_notify */
    void (*end)(void *); /* release and wipe all provider session state */
};
enum https_phase { HTTPS_IDLE, HTTPS_HANDSHAKE, HTTPS_SEND, HTTPS_RECEIVE, HTTPS_DONE, HTTPS_FAILED, HTTPS_REDIRECT };
struct https_session {
    enum https_phase phase;
    struct https_provider provider;
    struct https_io io;
    uint32_t start,timeout;
    unsigned begun,request_len,sent,used,body_offset,body_len;
    char host[254],request[1024];
    uint8_t response[NETWORK_HTTP_HEADER_MAX+NETWORK_HTTP_BODY_MAX];
};
int https_target_valid(const char *,const char *);
int https_provider_valid(const struct https_provider *);
int https_start(struct https_session *,const struct https_provider *,const struct https_io *,
                const char *,const char *,uint32_t,uint32_t);
enum https_phase https_poll(struct https_session *,uint32_t);
void https_cancel(struct https_session *);
#endif
