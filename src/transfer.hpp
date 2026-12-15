#pragma once

#include "common.hpp"
#include "logger.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct TransferCallbacks {
    std::function<void(const std::string&)> onLog;
    std::function<void(std::uint64_t, std::uint64_t, double, const std::string&)> onProgress;
    std::function<bool(const std::string&, std::uint32_t)> onConfirmAccept;
    std::function<bool()> isCancelled;
};

struct ClientTransferOptions {
    std::string serverIp;
    unsigned short port = kDefaultPort;
    std::string pairingCode;
    bool encrypt = true;
    std::vector<FileEntry> files;
};

struct ServerSessionOptions {
    std::string outputDir = ".";
    std::string pairingCode;
    bool autoAccept = false;
};

bool runClientTransfer(const ClientTransferOptions& options,
                       Logger& logger,
                       const TransferCallbacks& callbacks);

bool runServerListenLoop(unsigned short port,
                         const ServerSessionOptions& options,
                         Logger& logger,
                         const TransferCallbacks& callbacks,
                         bool singleSession);

std::string getPrimaryLocalIp();
std::string generateRandomPairingCode();
