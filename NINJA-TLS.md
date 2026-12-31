# Native HTTPS development support

The browser and `HTTPSGET host /path` use the same bounded native HTTP
transport, with BearSSL TLS 1.2 (ECDHE-RSA or ECDHE-ECDSA, AES-128-GCM).
The transport refuses invalid chains, names, dates, unsupported protocol
versions, missing kernel entropy, and unauthenticated TCP closure.
It never retries with plaintext HTTP. Only text/HTML previews are rendered;
scripts, forms, cookies, compression, chunked transfers and general web compatibility
are outside this implementation. The desktop follows at most five explicitly
framed HTTP redirects with absolute HTTP(S) or origin-relative URLs; HTTPS
never downgrades to HTTP and each new TLS connection is validated independently.
The console reports redirects without following them. Bare desktop addresses
default to HTTPS. The browser identifies missing UTC and entropy separately.

Before testing, confirm **actual current UTC** from a trusted clock:
`TLSUTC YYYY MM DD HH MM SS`. Do not use the example date from a build log.
The confirmation expires after 24 hours and is not persisted. A system with
no hardware CSPRNG also requires the existing private `RNGSEED` procedure.
The selected certificate roots are a compact subset only; TLS 1.3, revocation,
a maintained comprehensive root store and secure automatic time are not yet
implemented. Do not use the development browser for sensitive transactions.

The native provider is tested against a real independent OpenSSL peer, using
separate fixture CA keys, not the shipped trust store. The same provider code
is compiled into the freestanding kernel. Physical Internet operation is
unverified. Wi-Fi still requires a physical duplex driver; this feature does
not grant transmit permission or change the Ethernet or Wi-Fi hardware code.
