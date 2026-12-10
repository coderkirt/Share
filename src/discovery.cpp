#include "discovery.hpp"

#include <windows.h>

#include <algorithm>
#include <iostream>
#include <sstream>

namespace {

const std::string kDiscoverQuery = "WIFISHARE_DISCOVER_V1";
const std::string kDiscoverPrefix = "WIFISHARE_HERE|";

}

std::string getLocalHostName() {
    char buffer[256]{};
    DWORD size = sizeof(buffer);
    if (GetComputerNameA(buffer, &size) != 0 && size > 0) {
        return std::string(buffer, size);
    }
    return "Windows-PC";
}

std::string formatDiscoveryReply(const std::string& hostName, unsigned short tcpPort) {
    return kDiscoverPrefix + hostName + "|" + std::to_string(tcpPort);
}

bool parseDiscoveryReply(const std::string& message, std::string& hostNameOut, unsigned short& portOut) {
    if (message.compare(0, kDiscoverPrefix.size(), kDiscoverPrefix) != 0) {
        return false;
    }

    std::size_t sep = message.find('|', kDiscoverPrefix.size());
    if (sep == std::string::npos) {
        return false;
    }

    std::string host = message.substr(kDiscoverPrefix.size(), sep - kDiscoverPrefix.size());
    std::string portStr = message.substr(sep + 1);
    if (host.empty() || portStr.empty()) {
        return false;
    }

    try {
        int parsed = std::stoi(portStr);
        if (parsed <= 0 || parsed > 65535) {
            return false;
        }
        hostNameOut = host;
        portOut = static_cast<unsigned short>(parsed);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::vector<DiscoveredDevice> discoverDevices(unsigned short discoveryPort, int timeoutMs) {
    std::vector<DiscoveredDevice> devices;

    SocketGuard udpSock(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (!udpSock.valid()) {
        printWsaError("socket(UDP)", WSAGetLastError());
        return devices;
    }

    BOOL broadcast = TRUE;
    if (setsockopt(udpSock.get(), SOL_SOCKET, SO_BROADCAST,
                   reinterpret_cast<const char*>(&broadcast), sizeof(broadcast)) == SOCKET_ERROR) {
        printWsaError("setsockopt(SO_BROADCAST)", WSAGetLastError());
        return devices;
    }

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = INADDR_ANY;
    bindAddr.sin_port = 0;
    if (bind(udpSock.get(), reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) == SOCKET_ERROR) {
        printWsaError("bind(UDP)", WSAGetLastError());
        return devices;
    }

    sockaddr_in bcastAddr{};
    bcastAddr.sin_family = AF_INET;
    bcastAddr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    bcastAddr.sin_port = htons(discoveryPort);

    if (sendto(udpSock.get(), kDiscoverQuery.data(), static_cast<int>(kDiscoverQuery.size()), 0,
               reinterpret_cast<sockaddr*>(&bcastAddr), sizeof(bcastAddr)) == SOCKET_ERROR) {
        printWsaError("sendto(broadcast)", WSAGetLastError());
        return devices;
    }

    DWORD startTick = GetTickCount();
    std::vector<char> buffer(1024);

    while (true) {
        DWORD elapsed = GetTickCount() - startTick;
        if (elapsed >= static_cast<DWORD>(timeoutMs)) {
            break;
        }

        DWORD remainingMs = static_cast<DWORD>(timeoutMs) - elapsed;
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(udpSock.get(), &readSet);

        timeval tv{};
        tv.tv_sec = static_cast<long>(remainingMs / 1000);
        tv.tv_usec = static_cast<long>((remainingMs % 1000) * 1000);

        int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (ready == SOCKET_ERROR) {
            printWsaError("select(UDP)", WSAGetLastError());
            break;
        }
        if (ready == 0) {
            break;
        }

        sockaddr_in fromAddr{};
        int fromLen = sizeof(fromAddr);
        int bytesRead = recvfrom(udpSock.get(), buffer.data(), static_cast<int>(buffer.size()), 0,
                                 reinterpret_cast<sockaddr*>(&fromAddr), &fromLen);
        if (bytesRead == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (err != WSAECONNRESET) {
                printWsaError("recvfrom(UDP)", err);
            }
            continue;
        }

        std::string msg(buffer.data(), static_cast<std::size_t>(bytesRead));
        std::string hostName;
        unsigned short tcpPort = 0;
        if (!parseDiscoveryReply(msg, hostName, tcpPort)) {
            continue;
        }

        const char* ipText = inet_ntoa(fromAddr.sin_addr);
        std::string ip = (ipText != nullptr) ? ipText : "";
        if (ip.empty()) {
            continue;
        }

        bool duplicate = std::any_of(devices.begin(), devices.end(), [&](const DiscoveredDevice& d) {
            return d.ip == ip && d.tcpPort == tcpPort;
        });
        if (!duplicate) {
            devices.push_back(DiscoveredDevice{ip, hostName, tcpPort});
        }
    }

    return devices;
}

DiscoveryResponder::DiscoveryResponder(unsigned short tcpPort, unsigned short discoveryPort)
    : tcpPort_(tcpPort),
      discoveryPort_(discoveryPort),
      udpSock_(),
      threadHandle_(nullptr),
      running_(0) {}

DiscoveryResponder::~DiscoveryResponder() {
    stop();
}

bool DiscoveryResponder::start() {
    if (running_ != 0) {
        return true;
    }

    SocketGuard sock(socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (!sock.valid()) {
        printWsaError("socket(UDP responder)", WSAGetLastError());
        return false;
    }

    BOOL reuse = TRUE;
    setsockopt(sock.get(), SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(discoveryPort_);

    if (bind(sock.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        printWsaError("bind(UDP responder)", WSAGetLastError());
        return false;
    }

    udpSock_ = std::move(sock);
    InterlockedExchange(&running_, 1);

    HANDLE handle = CreateThread(nullptr, 0, &DiscoveryResponder::threadEntry, this, 0, nullptr);
    if (handle == nullptr) {
        InterlockedExchange(&running_, 0);
        udpSock_.reset();
        std::cerr << "Failed to start discovery responder thread.\n";
        return false;
    }

    threadHandle_ = handle;
    return true;
}

void DiscoveryResponder::stop() {
    if (InterlockedExchange(&running_, 0) == 0 && threadHandle_ == nullptr) {
        return;
    }

    udpSock_.reset();
    if (threadHandle_ != nullptr) {
        WaitForSingleObject(static_cast<HANDLE>(threadHandle_), 2000);
        CloseHandle(static_cast<HANDLE>(threadHandle_));
        threadHandle_ = nullptr;
    }
}

unsigned long __stdcall DiscoveryResponder::threadEntry(void* param) {
    auto* self = static_cast<DiscoveryResponder*>(param);
    self->run();
    return 0;
}

void DiscoveryResponder::run() {
    std::string reply = formatDiscoveryReply(getLocalHostName(), tcpPort_);
    std::vector<char> buffer(512);

    while (InterlockedCompareExchange(&running_, 1, 1) == 1) {
        sockaddr_in fromAddr{};
        int fromLen = sizeof(fromAddr);
        int bytesRead = recvfrom(udpSock_.get(), buffer.data(), static_cast<int>(buffer.size()), 0,
                                 reinterpret_cast<sockaddr*>(&fromAddr), &fromLen);
        if (bytesRead == SOCKET_ERROR) {
            break;
        }

        std::string msg(buffer.data(), static_cast<std::size_t>(bytesRead));
        if (msg == kDiscoverQuery) {
            sendto(udpSock_.get(), reply.data(), static_cast<int>(reply.size()), 0,
                   reinterpret_cast<sockaddr*>(&fromAddr), fromLen);
        }
    }
}
