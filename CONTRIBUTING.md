# Contributing to wifi-share

Thank you for your interest in contributing to `wifi-share`!

## Development Setup

1. Install MinGW-w64 (`g++` with C++17 support) on Windows 10/11.
2. Build the server, client, and test suite:

```powershell
g++ -std=c++17 -Wall -Wextra src/server.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp src/crypto.cpp -o server.exe -lws2_32
g++ -std=c++17 -Wall -Wextra src/client.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp src/crypto.cpp -o client.exe -lws2_32
g++ -std=c++17 -Wall -Wextra tests/test_main.cpp src/common.cpp src/sha256.cpp src/discovery.cpp src/config.cpp src/logger.cpp src/crypto.cpp -o tests.exe -lws2_32
```

3. Run the test suite before opening a pull request:

```powershell
.\tests.exe
```

## Coding Guidelines

- Target **C++17** using standard library containers (`std::vector`, `std::string`, `std::array`) rather than raw VLAs.
- Use RAII wrappers (`SocketGuard`, `WsaGuard`) for Winsock and Win32 handles.
- Handle every Winsock error and report clear messages via `printWsaError()`.
- Add unit tests in `tests/test_main.cpp` for any new protocol or utility behavior.

## Submitting Changes

1. Fork the repository and create a feature branch.
2. Keep commits focused on a single change.
3. Verify `tests.exe` passes with `failed: 0`.
4. Open a pull request describing what changed and how it was tested.
