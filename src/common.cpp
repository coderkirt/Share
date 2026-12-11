#include "common.hpp"

#include <windows.h>
#include <winerror.h>

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

void writeUint32BE(std::uint8_t* out, std::uint32_t value) {
    out[0] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    out[1] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    out[2] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    out[3] = static_cast<std::uint8_t>(value & 0xFF);
}

std::uint32_t readUint32BE(const std::uint8_t* in) {
    return (static_cast<std::uint32_t>(in[0]) << 24) |
           (static_cast<std::uint32_t>(in[1]) << 16) |
           (static_cast<std::uint32_t>(in[2]) << 8) |
           static_cast<std::uint32_t>(in[3]);
}

void writeUint64BE(std::uint8_t* out, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        out[i] = static_cast<std::uint8_t>((value >> ((7 - i) * 8)) & 0xFF);
    }
}

std::uint64_t readUint64BE(const std::uint8_t* in) {
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | static_cast<std::uint64_t>(in[i]);
    }
    return value;
}

class HandleGuard {
public:
    explicit HandleGuard(HANDLE handle = INVALID_HANDLE_VALUE) : handle_(handle) {}
    ~HandleGuard() {
        if (handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr) {
            CloseHandle(handle_);
        }
    }
    HandleGuard(const HandleGuard&) = delete;
    HandleGuard& operator=(const HandleGuard&) = delete;
    HANDLE get() const { return handle_; }
    bool valid() const { return handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr; }

private:
    HANDLE handle_;
};

class FindGuard {
public:
    explicit FindGuard(HANDLE handle = INVALID_HANDLE_VALUE) : handle_(handle) {}
    ~FindGuard() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            FindClose(handle_);
        }
    }
    FindGuard(const FindGuard&) = delete;
    FindGuard& operator=(const FindGuard&) = delete;
    HANDLE get() const { return handle_; }
    bool valid() const { return handle_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE handle_;
};

std::string trimTrailingSlashes(std::string path) {
    while (path.size() > 1 && (path.back() == '\\' || path.back() == '/')) {
        if (path.size() == 3 && path[1] == ':') {
            break;
        }
        path.pop_back();
    }
    return path;
}

bool collectDirectoryRecursive(const std::string& diskDir,
                               const std::string& relDir,
                               std::vector<FileEntry>& outEntries) {
    std::string pattern = diskDir + "\\*";
    WIN32_FIND_DATAA findData{};
    FindGuard finder(FindFirstFileA(pattern.c_str(), &findData));
    if (!finder.valid()) {
        std::cerr << "Failed to list directory: " << diskDir << '\n';
        return false;
    }

    do {
        std::string name = findData.cFileName;
        if (name == "." || name == "..") {
            continue;
        }

        std::string childDisk = diskDir + "\\" + name;
        std::string childRel = relDir.empty() ? name : (relDir + "/" + name);

        if ((findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (!collectDirectoryRecursive(childDisk, childRel, outEntries)) {
                return false;
            }
        } else {
            ULARGE_INTEGER largeSize{};
            largeSize.LowPart = findData.nFileSizeLow;
            largeSize.HighPart = findData.nFileSizeHigh;
            outEntries.push_back(FileEntry{childDisk, childRel, largeSize.QuadPart});
        }
    } while (FindNextFileA(finder.get(), &findData) != 0);

    DWORD err = GetLastError();
    if (err != ERROR_NO_MORE_FILES) {
        std::cerr << "Error scanning directory " << diskDir << " (code " << err << ")\n";
        return false;
    }

    return true;
}

}

WsaGuard::WsaGuard() {
    WSADATA data{};
    int result = WSAStartup(MAKEWORD(2, 2), &data);
    if (result != 0) {
        throw std::runtime_error("WSAStartup failed (" + std::to_string(result) + "): " +
                                 formatWsaError(result));
    }
}

WsaGuard::~WsaGuard() {
    WSACleanup();
}

SocketGuard::SocketGuard(SOCKET sock) : sock_(sock) {}

SocketGuard::~SocketGuard() {
    reset();
}

SocketGuard::SocketGuard(SocketGuard&& other) noexcept : sock_(other.sock_) {
    other.sock_ = INVALID_SOCKET;
}

SocketGuard& SocketGuard::operator=(SocketGuard&& other) noexcept {
    if (this != &other) {
        reset(other.sock_);
        other.sock_ = INVALID_SOCKET;
    }
    return *this;
}

SOCKET SocketGuard::get() const {
    return sock_;
}

bool SocketGuard::valid() const {
    return sock_ != INVALID_SOCKET;
}

void SocketGuard::reset(SOCKET sock) {
    if (sock_ != INVALID_SOCKET) {
        closesocket(sock_);
    }
    sock_ = sock;
}

std::string formatWsaError(int errorCode) {
    char* msgBuffer = nullptr;
    DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                  FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD len = FormatMessageA(flags, nullptr, static_cast<DWORD>(errorCode),
                               MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                               reinterpret_cast<LPSTR>(&msgBuffer), 0, nullptr);
    if (len == 0 || msgBuffer == nullptr) {
        return "Unknown error";
    }

    std::string message(msgBuffer, len);
    LocalFree(msgBuffer);

    while (!message.empty() && (message.back() == '\n' || message.back() == '\r')) {
        message.pop_back();
    }
    return message;
}

void printWsaError(const std::string& context, int errorCode) {
    std::cerr << context << " failed (" << errorCode << "): " << formatWsaError(errorCode) << '\n';
}

bool isDisconnectError(int errorCode) {
    return errorCode == WSAECONNRESET || errorCode == WSAECONNABORTED ||
           errorCode == WSAESHUTDOWN || errorCode == WSAENOTCONN;
}

void tuneTcpSocket(SOCKET sock) {
    int bufSize = 262144;
    setsockopt(sock, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&bufSize), sizeof(bufSize));
    setsockopt(sock, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufSize), sizeof(bufSize));
    BOOL noDelay = TRUE;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
}

bool sendAll(SOCKET sock, const char* data, std::size_t size) {
    std::size_t totalSent = 0;
    while (totalSent < size) {
        int chunk = static_cast<int>(std::min<std::size_t>(size - totalSent, kChunkSize));
        int sent = send(sock, data + totalSent, chunk, 0);
        if (sent == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (isDisconnectError(err)) {
                std::cerr << "Peer disconnected during send.\n";
            } else {
                printWsaError("send()", err);
            }
            return false;
        }
        totalSent += static_cast<std::size_t>(sent);
    }
    return true;
}

RecvStatus recvAll(SOCKET sock, char* data, std::size_t size) {
    std::size_t totalRead = 0;
    while (totalRead < size) {
        int remaining = static_cast<int>(std::min<std::size_t>(size - totalRead, kChunkSize));
        int bytesRead = recv(sock, data + totalRead, remaining, 0);
        if (bytesRead == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (isDisconnectError(err)) {
                return RecvStatus::Closed;
            }
            printWsaError("recv()", err);
            return RecvStatus::Error;
        }
        if (bytesRead == 0) {
            return RecvStatus::Closed;
        }
        totalRead += static_cast<std::size_t>(bytesRead);
    }
    return RecvStatus::Ok;
}

bool sendFramedString(SOCKET sock, const std::string& text) {
    if (text.size() > 65535) {
        std::cerr << "Framed string too large.\n";
        return false;
    }
    std::uint8_t lenBuf[4]{};
    writeUint32BE(lenBuf, static_cast<std::uint32_t>(text.size()));
    if (!sendAll(sock, reinterpret_cast<const char*>(lenBuf), sizeof(lenBuf))) {
        return false;
    }
    if (text.empty()) {
        return true;
    }
    return sendAll(sock, text.data(), text.size());
}

RecvStatus recvFramedString(SOCKET sock, std::string& textOut, std::size_t maxLen) {
    std::uint8_t lenBuf[4]{};
    RecvStatus status = recvAll(sock, reinterpret_cast<char*>(lenBuf), sizeof(lenBuf));
    if (status != RecvStatus::Ok) {
        return status;
    }

    std::uint32_t len = readUint32BE(lenBuf);
    if (len > maxLen) {
        std::cerr << "Received framed string exceeding limit: " << len << '\n';
        return RecvStatus::Error;
    }

    textOut.assign(len, '\0');
    if (len == 0) {
        return RecvStatus::Ok;
    }
    return recvAll(sock, &textOut[0], len);
}

bool sendBatchHeader(SOCKET sock, std::uint32_t fileCount) {
    std::uint8_t buf[4]{};
    writeUint32BE(buf, fileCount);
    return sendAll(sock, reinterpret_cast<const char*>(buf), sizeof(buf));
}

RecvStatus recvBatchHeader(SOCKET sock, std::uint32_t& fileCount) {
    std::uint8_t buf[4]{};
    RecvStatus status = recvAll(sock, reinterpret_cast<char*>(buf), sizeof(buf));
    if (status != RecvStatus::Ok) {
        return status;
    }
    fileCount = readUint32BE(buf);
    return RecvStatus::Ok;
}

bool sendFileHeader(SOCKET sock, const std::string& relativePath,
                    std::uint64_t fileSize, const std::string& sha256Hex) {
    if (relativePath.empty() || relativePath.size() > 4096) {
        std::cerr << "Invalid path length for header.\n";
        return false;
    }
    if (sha256Hex.size() != kSha256HexLen) {
        std::cerr << "Invalid SHA-256 digest length.\n";
        return false;
    }

    std::uint8_t meta[12]{};
    writeUint32BE(meta, static_cast<std::uint32_t>(relativePath.size()));
    writeUint64BE(meta + 4, fileSize);

    if (!sendAll(sock, reinterpret_cast<const char*>(meta), sizeof(meta))) {
        return false;
    }
    if (!sendAll(sock, relativePath.data(), relativePath.size())) {
        return false;
    }
    return sendAll(sock, sha256Hex.data(), sha256Hex.size());
}

RecvStatus recvFileHeader(SOCKET sock, std::string& relativePath,
                          std::uint64_t& fileSize, std::string& sha256Hex) {
    std::uint8_t meta[12]{};
    RecvStatus status = recvAll(sock, reinterpret_cast<char*>(meta), sizeof(meta));
    if (status != RecvStatus::Ok) {
        return status;
    }

    std::uint32_t pathLen = readUint32BE(meta);
    fileSize = readUint64BE(meta + 4);

    if (pathLen == 0 || pathLen > 4096) {
        std::cerr << "Received invalid path length: " << pathLen << '\n';
        return RecvStatus::Error;
    }

    std::string rawPath(pathLen, '\0');
    status = recvAll(sock, &rawPath[0], pathLen);
    if (status != RecvStatus::Ok) {
        return status;
    }

    sha256Hex.assign(kSha256HexLen, '\0');
    status = recvAll(sock, &sha256Hex[0], kSha256HexLen);
    if (status != RecvStatus::Ok) {
        return status;
    }

    relativePath = sanitizeRelativePath(rawPath);
    if (relativePath.empty()) {
        std::cerr << "Received unsafe or empty relative path.\n";
        return RecvStatus::Error;
    }

    return RecvStatus::Ok;
}

bool getLargeFileSize(const std::string& path, std::uint64_t& sizeOut) {
    HandleGuard file(CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.valid()) {
        std::cerr << "Failed to open file: " << path << '\n';
        return false;
    }

    LARGE_INTEGER fileSize{};
    if (GetFileSizeEx(file.get(), &fileSize) == 0 || fileSize.QuadPart < 0) {
        std::cerr << "Failed to get file size: " << path << '\n';
        return false;
    }

    sizeOut = static_cast<std::uint64_t>(fileSize.QuadPart);
    return true;
}

bool isDirectory(const std::string& path) {
    DWORD attrs = GetFileAttributesA(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool collectFiles(const std::string& inputPath, std::vector<FileEntry>& outEntries) {
    std::string clean = trimTrailingSlashes(inputPath);
    DWORD attrs = GetFileAttributesA(clean.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        std::cerr << "Path does not exist: " << inputPath << '\n';
        return false;
    }

    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        std::string folderName = extractBaseName(clean);
        if (folderName.empty()) {
            folderName = "folder";
        }
        return collectDirectoryRecursive(clean, folderName, outEntries);
    }

    std::uint64_t size = 0;
    if (!getLargeFileSize(clean, size)) {
        return false;
    }

    std::string baseName = extractBaseName(clean);
    if (baseName.empty()) {
        std::cerr << "Invalid file path: " << inputPath << '\n';
        return false;
    }

    outEntries.push_back(FileEntry{clean, baseName, size});
    return true;
}

bool ensureDirectoryExists(const std::string& dirPath) {
    if (dirPath.empty() || dirPath == ".") {
        return true;
    }

    std::string current;
    for (std::size_t i = 0; i < dirPath.size(); ++i) {
        char ch = dirPath[i];
        current.push_back(ch);
        if (ch == '\\' || ch == '/' || i + 1 == dirPath.size()) {
            if (current.size() == 2 && current[1] == ':') {
                continue;
            }
            if (current.size() == 3 && current[1] == ':' && (current[2] == '\\' || current[2] == '/')) {
                continue;
            }
            DWORD attrs = GetFileAttributesA(current.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES) {
                if (CreateDirectoryA(current.c_str(), nullptr) == 0) {
                    DWORD err = GetLastError();
                    if (err != ERROR_ALREADY_EXISTS) {
                        std::cerr << "Failed to create directory: " << current << '\n';
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

std::string sanitizeRelativePath(const std::string& rawPath) {
    std::string result;
    std::string segment;

    auto flushSegment = [&]() -> bool {
        if (segment.empty() || segment == "." || segment == "..") {
            return false;
        }
        for (char& ch : segment) {
            if (ch == ':' || ch == '*' || ch == '?' || ch == '"' ||
                ch == '<' || ch == '>' || ch == '|') {
                ch = '_';
            }
        }
        if (!result.empty()) {
            result.push_back('/');
        }
        result += segment;
        segment.clear();
        return true;
    };

    for (char ch : rawPath) {
        if (ch == '/' || ch == '\\') {
            if (!segment.empty()) {
                if (!flushSegment()) {
                    return "";
                }
            } else if (result.empty()) {
                return "";
            }
        } else {
            segment.push_back(ch);
        }
    }

    if (!segment.empty()) {
        if (!flushSegment()) {
            return "";
        }
    }

    return result;
}

std::string joinWindowsPath(const std::string& base, const std::string& rel) {
    std::string normalized = rel;
    std::replace(normalized.begin(), normalized.end(), '/', '\\');
    if (base.empty() || base == ".") {
        return normalized;
    }
    if (base.back() == '\\' || base.back() == '/') {
        return base + normalized;
    }
    return base + "\\" + normalized;
}

std::string extractBaseName(const std::string& path) {
    std::size_t pos = path.find_last_of("/\\");
    if (pos == std::string::npos) {
        return path;
    }
    return path.substr(pos + 1);
}

std::string formatBytes(std::uint64_t bytes) {
    const char* units[] = {"B", "KB", "MB", "GB"};
    double value = static_cast<double>(bytes);
    int unitIndex = 0;

    while (value >= 1024.0 && unitIndex < 3) {
        value /= 1024.0;
        ++unitIndex;
    }

    std::ostringstream oss;
    if (unitIndex == 0) {
        oss << bytes << " B";
    } else {
        oss << std::fixed << std::setprecision(1) << value << ' ' << units[unitIndex];
    }
    return oss.str();
}

void printProgressBar(std::uint64_t transferred,
                      std::uint64_t total,
                      const std::string& label,
                      double bytesPerSec) {
    constexpr int kBarWidth = 30;
    double ratio = (total == 0) ? 1.0 : static_cast<double>(transferred) / static_cast<double>(total);
    ratio = std::min(1.0, std::max(0.0, ratio));

    int filled = static_cast<int>(ratio * kBarWidth);
    int percent = static_cast<int>(ratio * 100.0);

    std::cout << '\r' << label << " [";
    for (int i = 0; i < kBarWidth; ++i) {
        if (i < filled) {
            std::cout << '=';
        } else if (i == filled && filled < kBarWidth) {
            std::cout << '>';
        } else {
            std::cout << ' ';
        }
    }
    std::cout << "] " << std::setw(3) << percent << "% ("
              << formatBytes(transferred) << " / " << formatBytes(total) << ")";
    if (bytesPerSec > 0.0) {
        std::cout << " " << formatBytes(static_cast<std::uint64_t>(bytesPerSec)) << "/s";
    }
    std::cout << "   " << std::flush;

    if (transferred >= total) {
        std::cout << '\n';
    }
}
