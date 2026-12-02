# wifi-share

A lightweight C++17 command-line tool for transferring files between Windows laptops over a local WiFi network using Winsock2.

## Requirements

- Windows 10/11
- `g++` (MinGW-w64 / MinGW) with C++17 support
- Winsock2 (`-lws2_32`)

## Build

```powershell
g++ -std=c++17 -Wall -Wextra src/server.cpp src/common.cpp -o server.exe -lws2_32
g++ -std=c++17 -Wall -Wextra src/client.cpp src/common.cpp -o client.exe -lws2_32
```

## Usage

1. On the receiving laptop, start the server (optionally pass an output directory and port):

```powershell
.\server.exe
```

2. Find the receiver's local WiFi IPv4 address with `ipconfig` (or use `127.0.0.1` when testing on the same machine).

3. On the sending laptop, send a file:

```powershell
.\client.exe <server_ip> <file_path>
```

Example:

```powershell
.\client.exe 192.168.1.42 photo.png
```
