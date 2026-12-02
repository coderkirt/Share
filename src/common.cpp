#include "common.hpp"

#include <windows.h>

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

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

bool sendAll(SOCKET sock, const char* data, std::size_t size) {
    std::size_t totalSent = 0;
    while (totalSent < size) {
        int chunk = static_cast<int>(std::min<std::size_t>(size - totalSent, 65536));
        int sent = send(sock, data + totalSent, chunk, 0);
        if (sent == SOCKET_ERROR) {
            printWsaError("send()", WSAGetLastError());
            return false;
        }
        totalSent += static_cast<std::size_t>(sent);
    }
    return true;
}

bool recvAll(SOCKET sock, char* data, std::size_t size) {
    std::size_t totalRead = 0;
    while (totalRead < size) {
        int remaining = static_cast<int>(std::min<std::size_t>(size - totalRead, 65536));
        int bytesRead = recv(sock, data + totalRead, remaining, 0);
        if (bytesRead == SOCKET_ERROR) {
            printWsaError("recv()", WSAGetLastError());
            return false;
        }
        if (bytesRead == 0) {
            std::cerr << "Connection closed unexpectedly by peer.\n";
            return false;
        }
        totalRead += static_cast<std::size_t>(bytesRead);
    }
    return true;
}

bool sendFileHeader(SOCKET sock, const std::string& fileName, std::uint64_t fileSize) {
    if (fileName.empty() || fileName.size() > 4096) {
        std::cerr << "Invalid file name length for header.\n";
        return false;
    }

    std::uint8_t meta[12]{};
    writeUint32BE(meta, static_cast<std::uint32_t>(fileName.size()));
    writeUint64BE(meta + 4, fileSize);

    if (!sendAll(sock, reinterpret_cast<const char*>(meta), sizeof(meta))) {
        return false;
    }
    return sendAll(sock, fileName.data(), fileName.size());
}

bool recvFileHeader(SOCKET sock, std::string& fileName, std::uint64_t& fileSize) {
    std::uint8_t meta[12]{};
    if (!recvAll(sock, reinterpret_cast<char*>(meta), sizeof(meta))) {
        return false;
    }

    std::uint32_t nameLen = readUint32BE(meta);
    fileSize = readUint64BE(meta + 4);

    if (nameLen == 0 || nameLen > 4096) {
        std::cerr << "Received invalid file name length: " << nameLen << '\n';
        return false;
    }

    std::string rawName(nameLen, '\0');
    if (!recvAll(sock, &rawName[0], nameLen)) {
        return false;
    }

    fileName = sanitizeFileName(rawName);
    if (fileName.empty()) {
        std::cerr << "Received unsafe or empty file name.\n";
        return false;
    }

    return true;
}

std::string extractFileName(const std::string& path) {
    std::size_t pos = path.find_last_of("/\\");
    if (pos == std::string::npos) {
        return path;
    }
    return path.substr(pos + 1);
}

std::string sanitizeFileName(const std::string& name) {
    std::string base = extractFileName(name);
    if (base.empty() || base == "." || base == "..") {
        return "";
    }
    for (char& ch : base) {
        if (ch == ':' || ch == '*' || ch == '?' || ch == '"' ||
            ch == '<' || ch == '>' || ch == '|') {
            ch = '_';
        }
    }
    return base;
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

void printProgressBar(std::uint64_t transferred, std::uint64_t total, const std::string& label) {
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
              << formatBytes(transferred) << " / " << formatBytes(total) << ")   "
              << std::flush;

    if (transferred >= total) {
        std::cout << '\n';
    }
}
