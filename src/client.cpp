#include <winsock2.h>

#include <iostream>
#include <stdexcept>
#include <string>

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

bool sendTextMessage(SOCKET sock, const std::string& message) {
    std::size_t totalSent = 0;
    while (totalSent < message.size()) {
        int remaining = static_cast<int>(message.size() - totalSent);
        int sent = send(sock, message.data() + totalSent, remaining, 0);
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
    std::string serverIp = (argc >= 2) ? argv[1] : "127.0.0.1";
    std::string message = (argc >= 3) ? argv[2] : "Hello from wifi-share!";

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

        if (!sendTextMessage(sock.get(), message)) {
            return 1;
        }

        std::cout << "Sent: " << message << '\n';
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }

    return 0;
}
