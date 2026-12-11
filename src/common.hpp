#pragma once

#include <winsock2.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

constexpr unsigned short kDefaultPort = 5000;
constexpr std::size_t kChunkSize = 65536;
constexpr std::size_t kSha256HexLen = 64;

enum class RecvStatus {
    Ok,
    Closed,
    Error
};

struct FileEntry {
    std::string fullPath;
    std::string relativePath;
    std::uint64_t size;
};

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
bool isDisconnectError(int errorCode);
void tuneTcpSocket(SOCKET sock);

bool sendAll(SOCKET sock, const char* data, std::size_t size);
RecvStatus recvAll(SOCKET sock, char* data, std::size_t size);

bool sendFramedString(SOCKET sock, const std::string& text);
RecvStatus recvFramedString(SOCKET sock, std::string& textOut, std::size_t maxLen = 4096);

bool sendBatchHeader(SOCKET sock, std::uint32_t fileCount);
RecvStatus recvBatchHeader(SOCKET sock, std::uint32_t& fileCount);

bool sendFileHeader(SOCKET sock, const std::string& relativePath,
                    std::uint64_t fileSize, const std::string& sha256Hex);
RecvStatus recvFileHeader(SOCKET sock, std::string& relativePath,
                          std::uint64_t& fileSize, std::string& sha256Hex);

bool getLargeFileSize(const std::string& path, std::uint64_t& sizeOut);
bool isDirectory(const std::string& path);
bool collectFiles(const std::string& inputPath, std::vector<FileEntry>& outEntries);
bool ensureDirectoryExists(const std::string& dirPath);
std::string sanitizeRelativePath(const std::string& rawPath);
std::string joinWindowsPath(const std::string& base, const std::string& rel);
std::string extractBaseName(const std::string& path);
std::string formatBytes(std::uint64_t bytes);
void printProgressBar(std::uint64_t transferred,
                      std::uint64_t total,
                      const std::string& label,
                      double bytesPerSec = 0.0);
