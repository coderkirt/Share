#include "common.hpp"
#include "config.hpp"
#include "discovery.hpp"
#include "logger.hpp"
#include "transfer.hpp"

#include <cctype>
#include <iostream>
#include <string>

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

bool promptAcceptTransfer(const std::string& clientIp, std::uint32_t fileCount) {
    std::cout << "Accept " << fileCount << " file(s) from " << clientIp << "? [y/N]: ";
    std::string answer;
    if (!std::getline(std::cin, answer) || answer.empty()) {
        return false;
    }
    char first = static_cast<char>(std::tolower(static_cast<unsigned char>(answer[0])));
    return first == 'y';
}

void printUsage(const char* progName) {
    std::cout << "wifi-share server v" << kVersion << "\n\n"
              << "Usage:\n"
              << "  " << progName << " [output_dir] [-p <port>] [--code <code>] [--auto-accept] [--config <file>]\n";
}

}

int main(int argc, char* argv[]) {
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

    std::string outputDir = config.outputDir;
    unsigned short port = config.port;
    std::string pairingCode;
    bool autoAccept = config.autoAccept;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--config") {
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
        } else if (arg == "--auto-accept" || arg == "-y") {
            autoAccept = true;
        } else {
            outputDir = arg;
        }
    }

    if (!ensureDirectoryExists(outputDir)) {
        return 1;
    }

    Logger logger(config.logFile);

    try {
        WsaGuard wsa;

        if (pairingCode.empty()) {
            pairingCode = generateRandomPairingCode();
        }

        DiscoveryResponder responder(port, config.discoveryPort);
        if (!responder.start()) {
            std::cerr << "Warning: UDP discovery responder failed to start.\n";
            logger.error("UDP discovery responder failed to start");
        }

        std::cout << "Device name: " << getLocalHostName() << '\n';
        std::cout << "Local IP: " << getPrimaryLocalIp() << '\n';
        std::cout << "Listening on TCP port " << port
                  << " (UDP discovery port " << config.discoveryPort << ")...\n";
        std::cout << "Pairing code: " << pairingCode << '\n';

        ServerSessionOptions options;
        options.outputDir = outputDir;
        options.pairingCode = pairingCode;
        options.autoAccept = autoAccept;

        TransferCallbacks callbacks;
        callbacks.onLog = [](const std::string& msg) {
            std::cout << msg << '\n';
        };
        callbacks.onProgress = [](std::uint64_t transferred, std::uint64_t total,
                                  double speed, const std::string& label) {
            printProgressBar(transferred, total, label, speed);
        };
        callbacks.onConfirmAccept = [](const std::string& clientIp, std::uint32_t fileCount) {
            return promptAcceptTransfer(clientIp, fileCount);
        };

        if (!runServerListenLoop(port, options, logger, callbacks, true)) {
            return 1;
        }
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        logger.error(ex.what());
        return 1;
    }

    return 0;
}
