#pragma once

#include <winsock2.h>

#include <cstddef>
#include <cstdint>
#include <string>

constexpr unsigned short kDefaultPort = 5000;
constexpr std::size_t kChunkSize = 65536;

class WsaGuard {
public:
    WsaGuard();
    ~WsaGuard();

    WsaGuard(const WsaGuard&) = delete;
    WsaGuard& operator=(const WsaGuard&) = delete;
};

class SocketGuard {
public:
    explicit SocketGuard(SOCKET sock = INVALID_SOCKET);
    ~SocketGuard();

    SocketGuard(const SocketGuard&) = delete;
    SocketGuard& operator=(const SocketGuard&) = delete;

    SocketGuard(SocketGuard&& other) noexcept;
    SocketGuard& operator=(SocketGuard&& other) noexcept;

    SOCKET get() const;
    bool valid() const;
    void reset(SOCKET sock = INVALID_SOCKET);

private:
    SOCKET sock_;
};

std::string formatWsaError(int errorCode);
void printWsaError(const std::string& context, int errorCode);

bool sendAll(SOCKET sock, const char* data, std::size_t size);
bool recvAll(SOCKET sock, char* data, std::size_t size);

bool sendFileHeader(SOCKET sock, const std::string& fileName, std::uint64_t fileSize);
bool recvFileHeader(SOCKET sock, std::string& fileName, std::uint64_t& fileSize);

std::string extractFileName(const std::string& path);
std::string sanitizeFileName(const std::string& name);
std::string formatBytes(std::uint64_t bytes);
void printProgressBar(std::uint64_t transferred, std::uint64_t total, const std::string& label);
