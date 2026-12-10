#pragma once

#include "common.hpp"

#include <cstdint>
#include <string>
#include <vector>

constexpr unsigned short kDiscoveryPort = 5001;

struct DiscoveredDevice {
    std::string ip;
    std::string hostName;
    unsigned short tcpPort;
};

std::string getLocalHostName();
std::string formatDiscoveryReply(const std::string& hostName, unsigned short tcpPort);
bool parseDiscoveryReply(const std::string& message, std::string& hostNameOut, unsigned short& portOut);

std::vector<DiscoveredDevice> discoverDevices(unsigned short discoveryPort = kDiscoveryPort,
                                              int timeoutMs = 1500);

class DiscoveryResponder {
public:
    DiscoveryResponder(unsigned short tcpPort, unsigned short discoveryPort = kDiscoveryPort);
    ~DiscoveryResponder();

    DiscoveryResponder(const DiscoveryResponder&) = delete;
    DiscoveryResponder& operator=(const DiscoveryResponder&) = delete;

    bool start();
    void stop();

private:
    static unsigned long __stdcall threadEntry(void* param);
    void run();

    unsigned short tcpPort_;
    unsigned short discoveryPort_;
    SocketGuard udpSock_;
    void* threadHandle_;
    volatile long running_;
};
