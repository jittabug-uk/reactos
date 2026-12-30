# BearSSL integer cryptography subset

Upstream project: https://bearssl.org/ (Thomas Pornin, MIT license).
Source snapshot: https://github.com/kapricorn-media/BearSSL/tree/3c040368f6791553610e362401db1efff4b4c5b8
Fetched files verified against their Git blob hashes. Unmodified subset;
all copyright and license notices retained. See LICENSE.txt and
SOURCE-SHA256.txt. Includes public headers for compilation, but only
the selected constant-time AES, CCM, SHA-1, SHA-256, HMAC and HMAC_DRBG implementation files,
plus endian helpers, are compiled. No TLS, RSA, EC or upstream platform entropy code is linked by this subset. Ninja explicitly supplies trusted entropy. Ninja build flags explicitly disable SSE,
AES-NI and unaligned word casts; the byte-wise paths avoid undefined
alignment behavior. SHA-1 is only for WPA2's legacy HMAC/PBKDF2 protocol
requirements, not a general-purpose security recommendation.
