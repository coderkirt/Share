# wifi-share

A lightweight C++17 command-line tool for transferring files and folders between Windows laptops over a local WiFi network using Winsock2.

## Requirements

- Windows 10/11
- `g++` (MinGW-w64 / MinGW) with C++17 support
- Winsock2 (`-lws2_32`)

## Build

```powershell
g++ -std=c++17 -Wall -Wextra src/server.cpp src/common.cpp src/sha256.cpp -o server.exe -lws2_32
g++ -std=c++17 -Wall -Wextra src/client.cpp src/common.cpp src/sha256.cpp -o client.exe -lws2_32
```

## Usage

1. On the receiving laptop, start the server (optionally pass an output folder and `-p <port>`):

```powershell
.\server.exe received
```

2. Find the receiver's local WiFi IPv4 address with `ipconfig` (or use `127.0.0.1` when testing on the same machine).

3. On the sending laptop, send one or more files or folders:

```powershell
.\client.exe <server_ip> [-p <port>] <file_or_folder>...
```

Examples:

```powershell
.\client.exe 192.168.1.42 photo.png notes.txt
.\client.exe 192.168.1.42 .\my_folder
```

Every file is streamed in 64 KB chunks (supporting large files > 4 GB) and verified on arrival with SHA-256.

## Tests

Build and run the unit and loopback protocol tests:

```powershell
g++ -std=c++17 -Wall -Wextra tests/test_main.cpp src/common.cpp src/sha256.cpp -o tests.exe -lws2_32
.\tests.exe
```
