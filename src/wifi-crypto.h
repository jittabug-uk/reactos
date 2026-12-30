#ifndef NINJA_WIFI_CRYPTO_H
#define NINJA_WIFI_CRYPTO_H
#include "wpa2.h"
#include "wifi-ccmp.h"
/* Kernel-capable pure integer crypto provider. No entropy source,
 * authorization, key storage, RF or protocol state. Caller must supply
 * a fresh unpredictable nonce; do not start WPA2 without one. */
extern const struct wpa2_crypto ninja_wpa2_crypto;
extern const struct wifi_ccmp_crypto ninja_ccmp_crypto;
/* RFC3394 AES-128 unwrap; output exactly n-8 bytes on success.
 * Independent buffers, output capacity n-8. No output on integrity failure. */
int ninja_aes_unwrap(void *,const uint8_t kek[16],const uint8_t *,unsigned,uint8_t *);
#endif
