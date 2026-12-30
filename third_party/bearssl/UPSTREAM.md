# BearSSL integer cryptography subset

Upstream project: https://bearssl.org/ (Thomas Pornin, MIT license).
Source snapshot: https://github.com/kapricorn-media/BearSSL/tree/3c040368f6791553610e362401db1efff4b4c5b8
Fetched files verified against their Git blob hashes. Unmodified subset;
all copyright and license notices retained. See LICENSE.txt and
SOURCE-SHA256.txt. Includes public headers for compilation, but only
the selected constant-time AES, CCM, SHA-1 and HMAC implementation files,
plus endian helpers, are compiled. No TLS, RSA, EC, entropy or platform
code is linked by this subset. Ninja build flags explicitly disable SSE,
AES-NI and unaligned word casts; the byte-wise paths avoid undefined
alignment behavior. SHA-1 is only for WPA2's legacy HMAC/PBKDF2 protocol
requirements, not a general-purpose security recommendation.
