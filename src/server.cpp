#include "common.hpp"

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

std::string buildOutputPath(const std::string& outputDir, const std::string& fileName) {
    if (outputDir.empty() || outputDir == ".") {
        return fileName;
    }
    char lastChar = outputDir.back();
    if (lastChar == '/' || lastChar == '\\') {
        return outputDir + fileName;
    }
    return outputDir + "\\" + fileName;
}

bool receiveFileInChunks(SOCKET clientSock, const std::string& outputPath, std::uint64_t fileSize) {
    std::ofstream outFile(outputPath, std::ios::binary);
    if (!outFile) {
        std::cerr << "Failed to open output file: " << outputPath << '\n';
        return false;
    }

    std::vector<char> buffer(kChunkSize);
    std::uint64_t totalReceived = 0;
    int lastPercent = -1;

    if (fileSize == 0) {
        printProgressBar(0, 0, "Receiving");
        return true;
    }

    while (totalReceived < fileSize) {
        int toRead = static_cast<int>(
            std::min<std::uint64_t>(kChunkSize, fileSize - totalReceived));
        int bytesRead = recv(clientSock, buffer.data(), toRead, 0);
        if (bytesRead == SOCKET_ERROR) {
            std::cerr << '\n';
            printWsaError("recv()", WSAGetLastError());
            return false;
        }
        if (bytesRead == 0) {
            std::cerr << "\nClient disconnected before transfer finished.\n";
            return false;
        }

        outFile.write(buffer.data(), bytesRead);
        if (!outFile) {
            std::cerr << "\nFailed to write to output file: " << outputPath << '\n';
            return false;
        }

        totalReceived += static_cast<std::uint64_t>(bytesRead);
        int percent = static_cast<int>((totalReceived * 100) / fileSize);
        if (percent != lastPercent || totalReceived == fileSize) {
            printProgressBar(totalReceived, fileSize, "Receiving");
            lastPercent = percent;
        }
    }

    return true;
}

}

int main(int argc, char* argv[]) {
    std::string outputDir = (argc >= 2) ? argv[1] : ".";
    unsigned short port = kDefaultPort;

    if (argc >= 3) {
        try {
            int parsed = std::stoi(argv[2]);
            if (parsed <= 0 || parsed > 65535) {
                std::cerr << "Port must be between 1 and 65535.\n";
                return 1;
            }
            port = static_cast<unsigned short>(parsed);
        } catch (const std::exception&) {
            std::cerr << "Invalid port number: " << argv[2] << '\n';
            return 1;
        }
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

        std::string fileName;
        std::uint64_t fileSize = 0;
        if (!recvFileHeader(clientSock.get(), fileName, fileSize)) {
            return 1;
        }

        std::string outputPath = buildOutputPath(outputDir, fileName);
        std::cout << "Incoming file: " << fileName << " (" << formatBytes(fileSize) << ")\n";

        if (!receiveFileInChunks(clientSock.get(), outputPath, fileSize)) {
            return 1;
        }

        std::cout << "Saved to " << outputPath << '\n';
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }

    return 0;
}
