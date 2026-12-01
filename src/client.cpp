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

SocketGuard createTcpSocket() {
    SOCKET raw = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (raw == INVALID_SOCKET) {
        std::cerr << "socket() failed with error: " << WSAGetLastError() << '\n';
        return SocketGuard{};
    }
    return SocketGuard{raw};
}

bool connectToServer(SOCKET sock, const std::string& ip, unsigned short port) {
    sockaddr_in addr{};
    int addrSize = sizeof(addr);
    if (WSAStringToAddressA(const_cast<char*>(ip.c_str()), AF_INET, nullptr,
                            reinterpret_cast<sockaddr*>(&addr), &addrSize) != 0) {
        std::cerr << "Invalid IPv4 address (" << ip << "), error: " << WSAGetLastError() << '\n';
        return false;
    }

    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        std::cerr << "connect() failed with error: " << WSAGetLastError() << '\n';
        return false;
    }

    return true;
}

bool readSmallFile(const std::string& path, std::vector<char>& data) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        std::cerr << "Failed to open file: " << path << '\n';
        return false;
    }

    std::streamsize size = file.tellg();
    if (size < 0) {
        std::cerr << "Failed to determine file size: " << path << '\n';
        return false;
    }

    file.seekg(0, std::ios::beg);
    data.resize(static_cast<std::size_t>(size));
    if (size > 0 && !file.read(data.data(), size)) {
        std::cerr << "Failed to read file: " << path << '\n';
        return false;
    }

    return true;
}

bool sendAll(SOCKET sock, const char* data, std::size_t size) {
    std::size_t totalSent = 0;
    while (totalSent < size) {
        int remaining = static_cast<int>(size - totalSent);
        int sent = send(sock, data + totalSent, remaining, 0);
        if (sent == SOCKET_ERROR) {
            std::cerr << "send() failed with error: " << WSAGetLastError() << '\n';
            return false;
        }
        totalSent += static_cast<std::size_t>(sent);
    }
    return true;
}

int main(int argc, char* argv[]) {
    constexpr unsigned short kPort = 5000;
    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " <server_ip> <file_path>\n";
        return 1;
    }

    std::string serverIp = argv[1];
    std::string filePath = argv[2];

    std::vector<char> fileData;
    if (!readSmallFile(filePath, fileData)) {
        return 1;
    }

    try {
        WsaGuard wsa;

        SocketGuard sock = createTcpSocket();
        if (!sock.valid()) {
            return 1;
        }

        if (!connectToServer(sock.get(), serverIp, kPort)) {
            return 1;
        }

        std::cout << "Connected to " << serverIp << ":" << kPort << '\n';

        if (!sendAll(sock.get(), fileData.data(), fileData.size())) {
            return 1;
        }

        std::cout << "Sent " << fileData.size() << " bytes from " << filePath << '\n';
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }

    return 0;
}
