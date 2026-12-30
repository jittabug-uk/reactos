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

## Native TLS client extension
Additional unmodified upstream integer EC/RSA, X.509, TLS client,
AES-GCM and hash files from the same pinned source snapshot. Every new
file was checked against its Git blob hash and included in SOURCE-SHA256.txt.
The kernel selects only TLS 1.2 ECDHE RSA/ECDSA AES-128-GCM SHA-256,
with explicit trusted UTC and kernel entropy. Platform time/random
backends are disabled. The compact selected root store is not a complete
system trust database and no TLS 1.3 or revocation service is provided.
