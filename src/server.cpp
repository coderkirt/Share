#include <winsock2.h>

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

class WsaGuard {
public:
    WsaGuard() {
        WSADATA data{};
        int result = WSAStartup(MAKEWORD(2, 2), &data);
        if (result != 0) {
            throw std::runtime_error("WSAStartup failed with error: " + std::to_string(result));
        }
    }

    ~WsaGuard() {
        WSACleanup();
    }

    WsaGuard(const WsaGuard&) = delete;
    WsaGuard& operator=(const WsaGuard&) = delete;
};

class SocketGuard {
public:
    explicit SocketGuard(SOCKET sock = INVALID_SOCKET) : sock_(sock) {}

    ~SocketGuard() {
        if (sock_ != INVALID_SOCKET) {
            closesocket(sock_);
        }
    }

    SocketGuard(const SocketGuard&) = delete;
    SocketGuard& operator=(const SocketGuard&) = delete;

    SocketGuard(SocketGuard&& other) noexcept : sock_(other.sock_) {
        other.sock_ = INVALID_SOCKET;
    }

    SocketGuard& operator=(SocketGuard&& other) noexcept {
        if (this != &other) {
            if (sock_ != INVALID_SOCKET) {
                closesocket(sock_);
            }
            sock_ = other.sock_;
            other.sock_ = INVALID_SOCKET;
        }
        return *this;
    }

    SOCKET get() const {
        return sock_;
    }

    bool valid() const {
        return sock_ != INVALID_SOCKET;
    }

private:
    SOCKET sock_;
};

SocketGuard createListenSocket(unsigned short port) {
    SOCKET raw = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (raw == INVALID_SOCKET) {
        std::cerr << "socket() failed with error: " << WSAGetLastError() << '\n';
        return SocketGuard{};
    }

    SocketGuard sock{raw};

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(sock.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        std::cerr << "bind() failed with error: " << WSAGetLastError() << '\n';
        return SocketGuard{};
    }

    if (listen(sock.get(), SOMAXCONN) == SOCKET_ERROR) {
        std::cerr << "listen() failed with error: " << WSAGetLastError() << '\n';
        return SocketGuard{};
    }

    return sock;
}

SocketGuard acceptClient(SOCKET listenSock, std::string& clientIp) {
    sockaddr_in clientAddr{};
    int addrLen = sizeof(clientAddr);

    SOCKET raw = accept(listenSock, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
    if (raw == INVALID_SOCKET) {
        std::cerr << "accept() failed with error: " << WSAGetLastError() << '\n';
        return SocketGuard{};
    }

    const char* ipText = inet_ntoa(clientAddr.sin_addr);
    clientIp = (ipText != nullptr) ? ipText : "unknown";
    return SocketGuard{raw};
}

bool receiveFile(SOCKET clientSock, const std::string& outputPath, std::size_t& totalBytes) {
    std::ofstream outFile(outputPath, std::ios::binary);
    if (!outFile) {
        std::cerr << "Failed to open output file: " << outputPath << '\n';
        return false;
    }

    std::vector<char> buffer(4096);
    totalBytes = 0;

    while (true) {
        int bytesRead = recv(clientSock, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (bytesRead == SOCKET_ERROR) {
            std::cerr << "recv() failed with error: " << WSAGetLastError() << '\n';
            return false;
        }
        if (bytesRead == 0) {
            break;
        }

        outFile.write(buffer.data(), bytesRead);
        if (!outFile) {
            std::cerr << "Failed to write to output file: " << outputPath << '\n';
            return false;
        }
        totalBytes += static_cast<std::size_t>(bytesRead);
    }

    return true;
}

int main(int argc, char* argv[]) {
    constexpr unsigned short kPort = 5000;
    std::string outputPath = (argc >= 2) ? argv[1] : "received_file";

    try {
        WsaGuard wsa;

        SocketGuard listenSock = createListenSocket(kPort);
        if (!listenSock.valid()) {
            return 1;
        }

        std::cout << "Listening on port " << kPort << "...\n";

        std::string clientIp;
        SocketGuard clientSock = acceptClient(listenSock.get(), clientIp);
        if (!clientSock.valid()) {
            return 1;
        }

        std::cout << "Client connected from " << clientIp << '\n';

        std::size_t totalBytes = 0;
        if (!receiveFile(clientSock.get(), outputPath, totalBytes)) {
            return 1;
        }

        std::cout << "Saved " << totalBytes << " bytes to " << outputPath << '\n';
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }

    return 0;
}
