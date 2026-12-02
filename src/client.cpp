#include "common.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

SocketGuard createTcpSocket() {
    SOCKET raw = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (raw == INVALID_SOCKET) {
        printWsaError("socket()", WSAGetLastError());
        return SocketGuard{};
    }
    return SocketGuard{raw};
}

bool connectToServer(SOCKET sock, const std::string& ip, unsigned short port) {
    sockaddr_in addr{};
    int addrSize = sizeof(addr);
    if (WSAStringToAddressA(const_cast<char*>(ip.c_str()), AF_INET, nullptr,
                            reinterpret_cast<sockaddr*>(&addr), &addrSize) != 0) {
        printWsaError("WSAStringToAddressA(" + ip + ")", WSAGetLastError());
        return false;
    }

    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        printWsaError("connect()", WSAGetLastError());
        return false;
    }

    return true;
}

bool getFileSize(const std::string& path, std::uint64_t& sizeOut) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        std::cerr << "Failed to open file: " << path << '\n';
        return false;
    }

    std::streamoff endPos = file.tellg();
    if (endPos < 0) {
        std::cerr << "Failed to determine file size: " << path << '\n';
        return false;
    }

    sizeOut = static_cast<std::uint64_t>(endPos);
    return true;
}

bool sendFileInChunks(SOCKET sock, const std::string& path, std::uint64_t fileSize) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::cerr << "Failed to open file for reading: " << path << '\n';
        return false;
    }

    std::vector<char> buffer(kChunkSize);
    std::uint64_t totalSent = 0;
    int lastPercent = -1;

    if (fileSize == 0) {
        printProgressBar(0, 0, "Sending");
        return true;
    }

    while (totalSent < fileSize) {
        std::size_t toRead = static_cast<std::size_t>(
            std::min<std::uint64_t>(kChunkSize, fileSize - totalSent));

        file.read(buffer.data(), static_cast<std::streamsize>(toRead));
        std::streamsize bytesRead = file.gcount();
        if (bytesRead <= 0) {
            std::cerr << "\nFailed while reading file: " << path << '\n';
            return false;
        }

        if (!sendAll(sock, buffer.data(), static_cast<std::size_t>(bytesRead))) {
            std::cerr << '\n';
            return false;
        }

        totalSent += static_cast<std::uint64_t>(bytesRead);
        int percent = static_cast<int>((totalSent * 100) / fileSize);
        if (percent != lastPercent || totalSent == fileSize) {
            printProgressBar(totalSent, fileSize, "Sending");
            lastPercent = percent;
        }
    }

    return true;
}

}

int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " <server_ip> <file_path> [port]\n";
        return 1;
    }

    std::string serverIp = argv[1];
    std::string filePath = argv[2];
    unsigned short port = kDefaultPort;

    if (argc >= 4) {
        try {
            int parsed = std::stoi(argv[3]);
            if (parsed <= 0 || parsed > 65535) {
                std::cerr << "Port must be between 1 and 65535.\n";
                return 1;
            }
            port = static_cast<unsigned short>(parsed);
        } catch (const std::exception&) {
            std::cerr << "Invalid port number: " << argv[3] << '\n';
            return 1;
        }
    }

    std::string fileName = extractFileName(filePath);
    if (fileName.empty()) {
        std::cerr << "Invalid file path: " << filePath << '\n';
        return 1;
    }

    std::uint64_t fileSize = 0;
    if (!getFileSize(filePath, fileSize)) {
        return 1;
    }

    try {
        WsaGuard wsa;

        SocketGuard sock = createTcpSocket();
        if (!sock.valid()) {
            return 1;
        }

        if (!connectToServer(sock.get(), serverIp, port)) {
            return 1;
        }

        std::cout << "Connected to " << serverIp << ":" << port << '\n';
        std::cout << "Transferring " << fileName << " (" << formatBytes(fileSize) << ")\n";

        if (!sendFileHeader(sock.get(), fileName, fileSize)) {
            return 1;
        }

        if (!sendFileInChunks(sock.get(), filePath, fileSize)) {
            return 1;
        }

        if (shutdown(sock.get(), SD_SEND) == SOCKET_ERROR) {
            printWsaError("shutdown()", WSAGetLastError());
            return 1;
        }

        std::cout << "Transfer complete.\n";
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }

    return 0;
}
