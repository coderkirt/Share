# wifi-share

A fast, lightweight C++17 command-line tool for securely transferring files and folders between Windows laptops on the same WiFi network using Winsock2.

## Features

- **Zero-config LAN discovery**: Automatically find nearby laptops via UDP broadcast (`--list` / `--discover`).
- **Pairing & approval**: 4-digit pairing code and interactive `[y/N]` receiver confirmation before any bytes are written.
- **End-to-end encryption**: Ephemeral Diffie-Hellman key exchange + ChaCha20 stream encryption (`--no-encrypt` available for benchmarks).
- **Integrity & resume**: Streaming SHA-256 verification on every file and automatic resume of interrupted transfers via `.part` files.
- **Large files & folders**: 64-bit file size support (> 4 GB) and recursive folder transfers preserving relative paths.
- **Live progress & logging**: Real-time progress bar with transfer speed (`MB/s`), `wifi-share.conf` support, and timestamped logs.

## Demo

![wifi-share demo](docs/demo.gif)

*(Record a terminal session transferring a folder between two laptops and save it as `docs/demo.gif`.)*

## Architecture

See [docs/architecture.md](docs/architecture.md) for the component diagram, protocol sequence, and module breakdown.

## Requirements

- Windows 10/11
- `g++` (MinGW-w64 / MinGW) with C++17 support
- Winsock2 (`-lws2_32`)

## Build

```powershell
g++ -std=c++17 -Wall -Wextra src/gui_main.cpp src/transfer.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp src/crypto.cpp -o wifi-share-gui.exe -lws2_32 -lcomdlg32 -lcomctl32 -lshell32 -lole32 -lgdi32 -mwindows
g++ -std=c++17 -Wall -Wextra src/server.cpp src/transfer.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp src/crypto.cpp -o server.exe -lws2_32
g++ -std=c++17 -Wall -Wextra src/client.cpp src/transfer.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp src/crypto.cpp -o client.exe -lws2_32
```

## GUI App (Recommended)

Double-click `wifi-share-gui.exe` (or run `.\wifi-share-gui.exe` once) — no terminal commands required:

1. On the receiving laptop, click **RECEIVE FILES** to start listening immediately and view the 4-digit pairing code.
2. On the sending laptop, click **SEND FILES**, select the receiver from **Nearby Laptops** (or enter its IP), enter the pairing code, click **+ Add Files** / **+ Add Folder** (or drag & drop), and click **SEND NOW**.

## CLI Usage

1. On the **receiving** laptop, start the server:

```powershell
.\server.exe received
```

2. On the **sending** laptop, discover nearby devices and send files or folders:

```powershell
.\client.exe --list
.\client.exe --discover .\my_folder
```

Or connect directly by IP:

```powershell
.\client.exe 192.168.1.42 photo.png notes.txt
```

3. Enter the 4-digit pairing code shown on the receiver, then confirm `[y/N]` on the receiver.

## Configuration & Logging

Create an optional `wifi-share.conf` file (or pass `--config <path>`):

```ini
port=5000
discovery_port=5001
output_dir=received
log_file=wifi-share.log
auto_accept=false
```

Command-line flags (`-p`, `--code`, `--auto-accept`, `--no-encrypt`) override config values. Events and errors are logged to `wifi-share.log`.

## Windows Firewall

If another laptop on the same WiFi network cannot discover or connect to your server:

1. Set the WiFi network profile on both laptops to **Private**.
2. Allow TCP port `5000` and UDP port `5001` in an **Administrator PowerShell**:

```powershell
New-NetFirewallRule -DisplayName "wifi-share TCP" -Direction Inbound -Protocol TCP -LocalPort 5000 -Action Allow -Profile Private
New-NetFirewallRule -DisplayName "wifi-share UDP Discovery" -Direction Inbound -Protocol UDP -LocalPort 5001 -Action Allow -Profile Private
```

## Tests & Benchmarks

Run the unit and loopback protocol test suite:

```powershell
g++ -std=c++17 -Wall -Wextra tests/test_main.cpp src/transfer.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp src/crypto.cpp -o tests.exe -lws2_32
.\tests.exe
```

Run the 50 MB local benchmark against `Copy-Item`:

```powershell
.\benchmarks\benchmark.ps1
```

## Two-Laptop Final Verification Checklist

1. Build `server.exe` on Laptop A and `client.exe` on Laptop B (or copy the compiled `.exe` files).
2. Connect both laptops to the same WiFi network and ensure both profiles are set to **Private**.
3. Run `.\server.exe received` on Laptop A and note the 4-digit pairing code.
4. Run `.\client.exe --discover .\test_folder` on Laptop B, select Laptop A, and enter the pairing code.
5. Confirm `y` on Laptop A, verify the progress bar, SHA-256 verification, and received folder contents.
6. Test interrupted resume by pressing `Ctrl+C` mid-transfer on a large file, then re-running the same command.

## License

MIT — see [LICENSE](LICENSE). Contributions are welcome; see [CONTRIBUTING.md](CONTRIBUTING.md).
