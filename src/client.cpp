#include "common.hpp"
#include "sha256.hpp"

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

bool sendFileInChunks(SOCKET sock, const FileEntry& entry, const std::string& label) {
    std::ifstream file(entry.fullPath, std::ios::binary);
    if (!file) {
        std::cerr << "Failed to open file for reading: " << entry.fullPath << '\n';
        return false;
    }

    std::vector<char> buffer(kChunkSize);
    std::uint64_t totalSent = 0;
    int lastPercent = -1;

    if (entry.size == 0) {
        printProgressBar(0, 0, label);
        return true;
    }

    while (totalSent < entry.size) {
        std::size_t toRead = static_cast<std::size_t>(
            std::min<std::uint64_t>(kChunkSize, entry.size - totalSent));

        file.read(buffer.data(), static_cast<std::streamsize>(toRead));
        std::streamsize bytesRead = file.gcount();
        if (bytesRead <= 0) {
            std::cerr << "\nFailed while reading file: " << entry.fullPath << '\n';
            return false;
        }

        if (!sendAll(sock, buffer.data(), static_cast<std::size_t>(bytesRead))) {
            std::cerr << '\n';
            return false;
        }

        totalSent += static_cast<std::uint64_t>(bytesRead);
        int percent = static_cast<int>((totalSent * 100) / entry.size);
        if (percent != lastPercent || totalSent == entry.size) {
            printProgressBar(totalSent, entry.size, label);
            lastPercent = percent;
        }
    }

    return true;
}

bool parsePort(const std::string& text, unsigned short& portOut) {
    try {
        int parsed = std::stoi(text);
        if (parsed <= 0 || parsed > 65535) {
            std::cerr << "Port must be between 1 and 65535.\n";
            return false;
        }
        portOut = static_cast<unsigned short>(parsed);
        return true;
    } catch (const std::exception&) {
        std::cerr << "Invalid port number: " << text << '\n';
        return false;
    }
}

void printUsage(const char* progName) {
    std::cerr << "Usage: " << progName << " <server_ip> [-p <port>] <file_or_folder>...\n";
}

}

int main(int argc, char* argv[]) {
    if (argc < 3) {
        printUsage(argv[0]);
        return 1;
    }

    std::string serverIp = argv[1];
    unsigned short port = kDefaultPort;
    std::vector<std::string> inputPaths;

    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-p" || arg == "--port") {
            if (i + 1 >= argc || !parsePort(argv[++i], port)) {
                return 1;
            }
        } else {
            inputPaths.push_back(arg);
        }
    }

    if (inputPaths.empty()) {
        printUsage(argv[0]);
        return 1;
    }

    std::vector<FileEntry> files;
    for (const std::string& path : inputPaths) {
        if (!collectFiles(path, files)) {
            return 1;
        }
    }

    if (files.empty()) {
        std::cout << "No files found to send.\n";
        return 0;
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
        std::cout << "Preparing " << files.size() << " file(s)...\n";

        if (!sendBatchHeader(sock.get(), static_cast<std::uint32_t>(files.size()))) {
            return 1;
        }

        for (std::size_t i = 0; i < files.size(); ++i) {
            const FileEntry& entry = files[i];
            std::string sha256Hex;
            if (!computeFileSha256(entry.fullPath, sha256Hex)) {
                std::cerr << "Failed to compute SHA-256 for: " << entry.fullPath << '\n';
                return 1;
            }

            std::cout << "[" << (i + 1) << "/" << files.size() << "] "
                      << entry.relativePath << " (" << formatBytes(entry.size) << ")\n";

            if (!sendFileHeader(sock.get(), entry.relativePath, entry.size, sha256Hex)) {
                return 1;
            }

            if (!sendFileInChunks(sock.get(), entry, "Sending")) {
                return 1;
            }
        }

        if (shutdown(sock.get(), SD_SEND) == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (!isDisconnectError(err)) {
                printWsaError("shutdown()", err);
                return 1;
            }
        }

        std::cout << "All " << files.size() << " file(s) sent.\n";
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }

    return 0;
}
