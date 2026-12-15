#include "common.hpp"
#include "config.hpp"
#include "discovery.hpp"
#include "logger.hpp"
#include "transfer.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

const std::string kVersion = "1.0.0";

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
    std::cout << "wifi-share v" << kVersion << " - LAN file & folder transfer\n\n"
              << "Usage:\n"
              << "  " << progName << " --list [--config <file>]\n"
              << "  " << progName << " --discover [--code <code>] [--no-encrypt] <file_or_folder>...\n"
              << "  " << progName << " <server_ip> [-p <port>] [--code <code>] [--no-encrypt] <file_or_folder>...\n";
}

}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        printUsage(argv[0]);
        return 1;
    }

    std::string configPath = "wifi-share.conf";
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "wifi-share v" << kVersion << '\n';
            return 0;
        }
        if (arg == "--config" && i + 1 < argc) {
            configPath = argv[i + 1];
        }
    }

    AppConfig config;
    loadConfigFile(configPath, config);

    bool listOnly = false;
    bool useDiscover = false;
    bool encrypt = true;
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
        } else if (arg == "--no-encrypt") {
            encrypt = false;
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

        ClientTransferOptions options;
        options.serverIp = serverIp;
        options.port = port;
        options.pairingCode = pairingCode;
        options.encrypt = encrypt;
        options.files = std::move(files);

        TransferCallbacks callbacks;
        callbacks.onLog = [](const std::string& msg) {
            std::cout << msg << '\n';
        };
        callbacks.onProgress = [](std::uint64_t transferred, std::uint64_t total,
                                  double speed, const std::string& label) {
            printProgressBar(transferred, total, label, speed);
        };

        if (!runClientTransfer(options, logger, callbacks)) {
            return 1;
        }
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        logger.error(ex.what());
        return 1;
    }

    return 0;
}
