#include "common.hpp"
#include "sha256.hpp"

#include <windows.h>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

SocketGuard createListenSocket(unsigned short port) {
    SOCKET raw = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (raw == INVALID_SOCKET) {
        printWsaError("socket()", WSAGetLastError());
        return SocketGuard{};
    }

    SocketGuard sock{raw};

    BOOL reuse = TRUE;
    if (setsockopt(sock.get(), SOL_SOCKET, SO_REUSEADDR,
                   reinterpret_cast<const char*>(&reuse), sizeof(reuse)) == SOCKET_ERROR) {
        printWsaError("setsockopt(SO_REUSEADDR)", WSAGetLastError());
        return SocketGuard{};
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(sock.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        printWsaError("bind()", WSAGetLastError());
        return SocketGuard{};
    }

    if (listen(sock.get(), SOMAXCONN) == SOCKET_ERROR) {
        printWsaError("listen()", WSAGetLastError());
        return SocketGuard{};
    }

    return sock;
}

SocketGuard acceptClient(SOCKET listenSock, std::string& clientIp) {
    sockaddr_in clientAddr{};
    int addrLen = sizeof(clientAddr);

    SOCKET raw = accept(listenSock, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
    if (raw == INVALID_SOCKET) {
        printWsaError("accept()", WSAGetLastError());
        return SocketGuard{};
    }

    const char* ipText = inet_ntoa(clientAddr.sin_addr);
    clientIp = (ipText != nullptr) ? ipText : "unknown";
    return SocketGuard{raw};
}

std::string parentDirectory(const std::string& filePath) {
    std::size_t pos = filePath.find_last_of("\\/");
    if (pos == std::string::npos) {
        return "";
    }
    return filePath.substr(0, pos);
}

bool receiveFileInChunks(SOCKET clientSock,
                         const std::string& outputPath,
                         std::uint64_t fileSize,
                         const std::string& expectedSha256) {
    std::string dir = parentDirectory(outputPath);
    if (!ensureDirectoryExists(dir)) {
        return false;
    }

    {
        std::ofstream outFile(outputPath, std::ios::binary | std::ios::trunc);
        if (!outFile) {
            std::cerr << "Failed to open output file: " << outputPath << '\n';
            return false;
        }

        Sha256 hasher;
        std::vector<char> buffer(kChunkSize);
        std::uint64_t totalReceived = 0;
        int lastPercent = -1;

        if (fileSize == 0) {
            printProgressBar(0, 0, "Receiving");
        }

        while (totalReceived < fileSize) {
            int toRead = static_cast<int>(
                std::min<std::uint64_t>(kChunkSize, fileSize - totalReceived));
            int bytesRead = recv(clientSock, buffer.data(), toRead, 0);
            if (bytesRead == SOCKET_ERROR) {
                int err = WSAGetLastError();
                std::cerr << '\n';
                if (isDisconnectError(err)) {
                    std::cerr << "Client disconnected mid-transfer. Removing incomplete file.\n";
                } else {
                    printWsaError("recv()", err);
                }
                outFile.close();
                DeleteFileA(outputPath.c_str());
                return false;
            }
            if (bytesRead == 0) {
                std::cerr << "\nClient disconnected mid-transfer. Removing incomplete file.\n";
                outFile.close();
                DeleteFileA(outputPath.c_str());
                return false;
            }

            outFile.write(buffer.data(), bytesRead);
            if (!outFile) {
                std::cerr << "\nFailed to write to output file: " << outputPath << '\n';
                outFile.close();
                DeleteFileA(outputPath.c_str());
                return false;
            }

            hasher.update(reinterpret_cast<const std::uint8_t*>(buffer.data()),
                          static_cast<std::size_t>(bytesRead));
            totalReceived += static_cast<std::uint64_t>(bytesRead);

            int percent = static_cast<int>((totalReceived * 100) / fileSize);
            if (percent != lastPercent || totalReceived == fileSize) {
                printProgressBar(totalReceived, fileSize, "Receiving");
                lastPercent = percent;
            }
        }

        std::string actualSha256 = hasher.finalHex();
        if (actualSha256 != expectedSha256) {
            std::cerr << "SHA-256 mismatch for " << outputPath << " (expected "
                      << expectedSha256 << ", got " << actualSha256
                      << "). Removing corrupted file.\n";
            outFile.close();
            DeleteFileA(outputPath.c_str());
            return false;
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

}

int main(int argc, char* argv[]) {
    std::string outputDir = ".";
    unsigned short port = kDefaultPort;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-p" || arg == "--port") {
            if (i + 1 >= argc || !parsePort(argv[++i], port)) {
                return 1;
            }
        } else {
            outputDir = arg;
        }
    }

    if (!ensureDirectoryExists(outputDir)) {
        return 1;
    }

    try {
        WsaGuard wsa;

        SocketGuard listenSock = createListenSocket(port);
        if (!listenSock.valid()) {
            return 1;
        }

        std::cout << "Listening on port " << port << "...\n";

        std::string clientIp;
        SocketGuard clientSock = acceptClient(listenSock.get(), clientIp);
        if (!clientSock.valid()) {
            return 1;
        }

        std::cout << "Client connected from " << clientIp << '\n';

        std::uint32_t fileCount = 0;
        RecvStatus batchStatus = recvBatchHeader(clientSock.get(), fileCount);
        if (batchStatus != RecvStatus::Ok) {
            if (batchStatus == RecvStatus::Closed) {
                std::cerr << "Client disconnected before sending batch header.\n";
            }
            return 1;
        }

        std::cout << "Incoming batch: " << fileCount << " file(s)\n";

        for (std::uint32_t i = 0; i < fileCount; ++i) {
            std::string relPath;
            std::uint64_t fileSize = 0;
            std::string expectedSha256;

            RecvStatus headerStatus = recvFileHeader(clientSock.get(), relPath, fileSize, expectedSha256);
            if (headerStatus != RecvStatus::Ok) {
                if (headerStatus == RecvStatus::Closed) {
                    std::cerr << "Client disconnected before file " << (i + 1) << ".\n";
                }
                return 1;
            }

            std::string outputPath = joinWindowsPath(outputDir, relPath);
            std::cout << "[" << (i + 1) << "/" << fileCount << "] "
                      << relPath << " (" << formatBytes(fileSize) << ")\n";

            if (!receiveFileInChunks(clientSock.get(), outputPath, fileSize, expectedSha256)) {
                return 1;
            }

            std::cout << "Saved and verified (SHA-256: " << expectedSha256.substr(0, 12) << "...)\n";
        }

        std::cout << "Batch complete.\n";
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }

    return 0;
}
