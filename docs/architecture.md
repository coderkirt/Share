# Architecture & Protocol

`wifi-share` consists of a UDP discovery responder, a TCP file-transfer server, and a CLI client built on Winsock2.

## Component Overview

```text
+-------------------+       UDP Broadcast (5001)       +-------------------+
|   client.exe      | --------------------------------> |   server.exe      |
|  (Sender Laptop)  | <-------------------------------- | (Receiver Laptop) |
|                   |    WIFISHARE_HERE|HOST|5000       |                   |
|  - Discovery      |                                   |  - Discovery      |
|  - DH + ChaCha20  |       TCP Connection (5000)       |  - Pairing Code   |
|  - SHA-256        | ================================> |  - Resume (.part) |
|  - Chunked Reader | <================================ |  - SHA-256 Verify |
+-------------------+   ACCEPT / SKIP / RESUME|<offset> +-------------------+
```

## Transfer Sequence

```mermaid
sequenceDiagram
    participant C as client.exe (Sender)
    participant S as server.exe (Receiver)

    Note over C,S: 1. Optional LAN Discovery (UDP 5001)
    C->>S: WIFISHARE_DISCOVER_V1 (Broadcast)
    S-->>C: WIFISHARE_HERE|<hostname>|<tcp_port>

    Note over C,S: 2. Pairing & Key Exchange (TCP 5000)
    C->>S: PairingCode, FileCount, Mode(ENC/PLAIN), ClientDHPub, Nonce
    S->>S: Verify PairingCode & Prompt User [y/N]
    S-->>C: ACCEPT|<ServerDHPub> (or REJECT|<reason>)

    Note over C,S: 3. Per-File Resume & Encrypted Streaming
    loop For each file
        C->>S: FileHeader(RelativePath, FileSize64, SHA256)
        S-->>C: SKIP or RESUME|<offset>
        C->>S: ChaCha20-encrypted 64 KB chunks from <offset>
        S->>S: Write to <file>.part, verify SHA-256, rename to <file>
    end
```

## Module Breakdown

- `src/common.hpp`, `src/common.cpp`: Winsock RAII guards, error formatting, framed I/O, 64-bit file sizes, recursive folder collection, path sanitization, and progress bar.
- `src/discovery.hpp`, `src/discovery.cpp`: UDP broadcast scanner and background responder thread.
- `src/crypto.hpp`, `src/crypto.cpp`: Ephemeral Diffie-Hellman key exchange, SHA-256 session key derivation, and ChaCha20 stream cipher.
- `src/sha256.hpp`, `src/sha256.cpp`: Streaming SHA-256 implementation for file integrity verification.
- `src/config.hpp`, `src/config.cpp`: `wifi-share.conf` parser.
- `src/logger.hpp`, `src/logger.cpp`: Timestamped file logger.
