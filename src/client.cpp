#include "common.hpp"
#include "config.hpp"
#include "discovery.hpp"
#include "logger.hpp"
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

bool sendFileFromOffset(SOCKET sock,
                        const FileEntry& entry,
                        std::uint64_t offset,
                        const std::string& label) {
    std::ifstream file(entry.fullPath, std::ios::binary);
    if (!file) {
        std::cerr << "Failed to open file for reading: " << entry.fullPath << '\n';
        return false;
    }

    if (offset > 0) {
        file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        if (!file) {
            std::cerr << "Failed to seek file to offset " << offset << '\n';
            return false;
        }
    }

    std::vector<char> buffer(kChunkSize);
    std::uint64_t totalSent = offset;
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

bool parseResumeResponse(const std::string& response, bool& skipOut, std::uint64_t& offsetOut) {
    if (response == "SKIP") {
        skipOut = true;
        offsetOut = 0;
        return true;
    }

    const std::string prefix = "RESUME|";
    if (response.compare(0, prefix.size(), prefix) == 0) {
        try {
            offsetOut = std::stoull(response.substr(prefix.size()));
            skipOut = false;
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }

    return false;
}

void printDevices(const std::vector<DiscoveredDevice>& devices) {
    if (devices.empty()) {
        std::cout << "No nearby laptops found.\n";
        return;
    }

    std::cout << "Nearby laptops:\n";
    for (std::size_t i = 0; i < devices.size(); ++i) {
        std::cout << "  " << (i + 1) << ". " << devices[i].hostName
                  << " (" << devices[i].ip << ":" << devices[i].tcpPort << ")\n";
    }
}

bool pickDevice(const std::vector<DiscoveredDevice>& devices, DiscoveredDevice& chosen) {
    printDevices(devices);
    if (devices.empty()) {
        return false;
    }

    std::cout << "Select device number (or 0 to cancel): ";
    std::string input;
    if (!std::getline(std::cin, input)) {
        return false;
    }

    try {
        int index = std::stoi(input);
        if (index == 0) {
            std::cout << "Cancelled.\n";
            return false;
        }
        if (index < 1 || static_cast<std::size_t>(index) > devices.size()) {
            std::cerr << "Invalid selection.\n";
            return false;
        }
        chosen = devices[static_cast<std::size_t>(index - 1)];
        return true;
    } catch (const std::exception&) {
        std::cerr << "Invalid number.\n";
        return false;
    }
}

void printUsage(const char* progName) {
    std::cerr << "Usage:\n"
              << "  " << progName << " --list [--config <file>]\n"
              << "  " << progName << " --discover [--code <code>] [--config <file>] <file_or_folder>...\n"
              << "  " << progName << " <server_ip> [-p <port>] [--code <code>] [--config <file>] <file_or_folder>...\n";
}

}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        printUsage(argv[0]);
        return 1;
    }

    std::string configPath = "wifi-share.conf";
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--config" && i + 1 < argc) {
            configPath = argv[i + 1];
            break;
        }
    }

    AppConfig config;
    loadConfigFile(configPath, config);

    bool listOnly = false;
    bool useDiscover = false;
    std::string serverIp;
    unsigned short port = config.port;
    std::string pairingCode;
    std::vector<std::string> inputPaths;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--list" || arg == "-l") {
            listOnly = true;
        } else if (arg == "--discover" || arg == "-d") {
            useDiscover = true;
        } else if (arg == "--config") {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for --config\n";
                return 1;
            }
            ++i;
        } else if (arg == "-p" || arg == "--port") {
            if (i + 1 >= argc || !parsePort(argv[++i], port)) {
                return 1;
            }
        } else if (arg == "--code" || arg == "-c") {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << arg << '\n';
                return 1;
            }
            pairingCode = argv[++i];
        } else if (!useDiscover && serverIp.empty() && !listOnly) {
            serverIp = arg;
        } else {
            inputPaths.push_back(arg);
        }
    }

    Logger logger(config.logFile);

    try {
        WsaGuard wsa;

        if (listOnly) {
            std::cout << "Scanning local network...\n";
            std::vector<DiscoveredDevice> devices = discoverDevices(config.discoveryPort);
            printDevices(devices);
            return 0;
        }

        if (inputPaths.empty()) {
            printUsage(argv[0]);
            return 1;
        }

        if (useDiscover) {
            std::cout << "Scanning local network...\n";
            std::vector<DiscoveredDevice> devices = discoverDevices(config.discoveryPort);
            DiscoveredDevice chosen{};
            if (!pickDevice(devices, chosen)) {
                return 1;
            }
            serverIp = chosen.ip;
            port = chosen.tcpPort;
        } else if (serverIp.empty()) {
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

        if (pairingCode.empty()) {
            std::cout << "Enter pairing code shown on receiver: ";
            if (!std::getline(std::cin, pairingCode) || pairingCode.empty()) {
                std::cerr << "Pairing code is required.\n";
                return 1;
            }
        }

        SocketGuard sock = createTcpSocket();
        if (!sock.valid()) {
            return 1;
        }

        if (!connectToServer(sock.get(), serverIp, port)) {
            logger.error("Failed to connect to " + serverIp + ":" + std::to_string(port));
            return 1;
        }

        std::cout << "Connected to " << serverIp << ":" << port << '\n';
        logger.info("Connected to " + serverIp + ":" + std::to_string(port));

        if (!sendFramedString(sock.get(), pairingCode)) {
            return 1;
        }

        if (!sendBatchHeader(sock.get(), static_cast<std::uint32_t>(files.size()))) {
            return 1;
        }

        std::cout << "Waiting for receiver approval...\n";
        std::string response;
        if (recvFramedString(sock.get(), response) != RecvStatus::Ok) {
            std::cerr << "Did not receive approval response from server.\n";
            return 1;
        }

        if (response != "ACCEPT") {
            std::cerr << "Transfer rejected: " << response << '\n';
            logger.error("Transfer rejected: " + response);
            return 1;
        }

        std::cout << "Approved. Preparing " << files.size() << " file(s)...\n";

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

            std::string resumeMsg;
            if (recvFramedString(sock.get(), resumeMsg, 128) != RecvStatus::Ok) {
                std::cerr << "Did not receive resume status from server.\n";
                return 1;
            }

            bool skipFile = false;
            std::uint64_t offset = 0;
            if (!parseResumeResponse(resumeMsg, skipFile, offset) || offset > entry.size) {
                std::cerr << "Invalid resume response: " << resumeMsg << '\n';
                return 1;
            }

            if (skipFile) {
                std::cout << "Already exists on receiver (verified), skipping.\n";
                logger.info("Skipped existing file: " + entry.relativePath);
                continue;
            }

            if (offset > 0) {
                std::cout << "Resuming from " << formatBytes(offset) << "...\n";
                logger.info("Resuming " + entry.relativePath + " at offset " + std::to_string(offset));
            }

            if (!sendFileFromOffset(sock.get(), entry, offset, "Sending")) {
                logger.error("Failed sending " + entry.relativePath);
                return 1;
            }

            logger.info("Sent " + entry.relativePath + " (" + std::to_string(entry.size) + " bytes)");
        }

        if (shutdown(sock.get(), SD_SEND) == SOCKET_ERROR) {
            int err = WSAGetLastError();
            if (!isDisconnectError(err)) {
                printWsaError("shutdown()", err);
                return 1;
            }
        }

        std::cout << "All " << files.size() << " file(s) sent.\n";
        logger.info("Batch complete (" + std::to_string(files.size()) + " files)");
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        logger.error(ex.what());
        return 1;
    }

    return 0;
}
