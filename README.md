# wifi-share

A lightweight C++17 command-line tool for transferring files and folders between Windows laptops over a local WiFi network using Winsock2.

## Requirements

- Windows 10/11
- `g++` (MinGW-w64 / MinGW) with C++17 support
- Winsock2 (`-lws2_32`)

## Build

```powershell
g++ -std=c++17 -Wall -Wextra src/server.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp -o server.exe -lws2_32
g++ -std=c++17 -Wall -Wextra src/client.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp -o client.exe -lws2_32
```

## Usage

1. On the receiving laptop, start the server (it prints a 4-digit pairing code and listens for UDP discovery on port `5001`):

```powershell
.\server.exe received
```

2. On the sending laptop, list nearby laptops or discover and pick one interactively:

```powershell
.\client.exe --list
.\client.exe --discover .\my_folder
```

Or connect directly by IP:

```powershell
.\client.exe 192.168.1.42 photo.png notes.txt
```

3. Enter the 4-digit pairing code on the sender, then confirm `[y/N]` on the receiver to start the transfer.

Every file is streamed in 64 KB chunks (supporting large files > 4 GB), supports resuming interrupted transfers via `.part` files, and is verified on arrival with SHA-256.

## Configuration & Logging

Create an optional `wifi-share.conf` file in the working directory (or pass `--config <path>`):

```ini
port=5000
discovery_port=5001
output_dir=received
log_file=wifi-share.log
auto_accept=false
```

Command-line flags (`-p`, `--code`, `--auto-accept`) override config file values. Transfer events and errors are appended with timestamps to `wifi-share.log`.

## Windows Firewall

If another laptop on the same WiFi network cannot discover or connect to your server:

1. Ensure your WiFi network profile on both laptops is set to **Private** (Settings > Network & internet > Wi-Fi > Properties).
2. Allow TCP port `5000` (file transfer) and UDP port `5001` (device discovery) in an **Administrator PowerShell**:

```powershell
New-NetFirewallRule -DisplayName "wifi-share TCP" -Direction Inbound -Protocol TCP -LocalPort 5000 -Action Allow -Profile Private
New-NetFirewallRule -DisplayName "wifi-share UDP Discovery" -Direction Inbound -Protocol UDP -LocalPort 5001 -Action Allow -Profile Private
```

3. Or allow the executables directly when Windows Defender Firewall prompts on first run.

## Tests

Build and run the unit and loopback protocol tests:

```powershell
g++ -std=c++17 -Wall -Wextra tests/test_main.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp -o tests.exe -lws2_32
.\tests.exe
```
