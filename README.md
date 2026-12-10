# wifi-share

A lightweight C++17 command-line tool for transferring files and folders between Windows laptops over a local WiFi network using Winsock2.

## Requirements

- Windows 10/11
- `g++` (MinGW-w64 / MinGW) with C++17 support
- Winsock2 (`-lws2_32`)

## Build

```powershell
g++ -std=c++17 -Wall -Wextra src/server.cpp src/common.cpp src/sha256.cpp src/discovery.cpp -o server.exe -lws2_32
g++ -std=c++17 -Wall -Wextra src/client.cpp src/common.cpp src/sha256.cpp src/discovery.cpp -o client.exe -lws2_32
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

Every file is streamed in 64 KB chunks (supporting large files > 4 GB) and verified on arrival with SHA-256.

## Tests

Build and run the unit and loopback protocol tests:

```powershell
g++ -std=c++17 -Wall -Wextra tests/test_main.cpp src/common.cpp src/sha256.cpp src/discovery.cpp -o tests.exe -lws2_32
.\tests.exe
```
