#include "common.hpp"
#include "config.hpp"
#include "crypto.hpp"
#include "discovery.hpp"
#include "logger.hpp"
#include "sha256.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

const std::string kVersion = "1.0.0";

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

std::string parentDirectory(const std::string& filePath) {
    std::size_t pos = filePath.find_last_of("\\/");
    if (pos == std::string::npos) {
        return "";
    }
    return filePath.substr(0, pos);
}

void advanceCipher(ChaCha20& cipher, std::uint64_t offset) {
    std::uint64_t rem = offset % 64ULL;
    if (rem > 0) {
        std::vector<std::uint8_t> pad(static_cast<std::size_t>(rem), 0);
        cipher.process(pad.data(), pad.size());
    }
}

bool receiveFileWithResume(SOCKET clientSock,
                           const std::string& outputPath,
                           std::uint64_t fileSize,
                           const std::string& expectedSha256,
                           bool encrypt,
                           std::uint64_t sharedSecret,
                           const std::string& pairingCode,
                           const std::string& nonceHex,
                           std::size_t fileIndex,
                           Logger& logger) {
    std::string dir = parentDirectory(outputPath);
    if (!ensureDirectoryExists(dir)) {
        return false;
    }

    std::uint64_t existingSize = 0;
    if (getLargeFileSize(outputPath, existingSize) && existingSize == fileSize) {
        std::string existingSha;
        if (computeFileSha256(outputPath, existingSha) && existingSha == expectedSha256) {
            if (!sendFramedString(clientSock, "SKIP")) {
                return false;
            }
            std::cout << "Already exists (verified), skipping.\n";
            logger.info("Skipped existing verified file: " + outputPath);
            return true;
        }
    }

    const std::string partPath = outputPath + ".part";
    std::uint64_t startOffset = 0;
    std::uint64_t partSize = 0;
    if (getLargeFileSize(partPath, partSize) && partSize > 0 && partSize < fileSize) {
        startOffset = partSize;
    }

    if (!sendFramedString(clientSock, "RESUME|" + std::to_string(startOffset))) {
        return false;
    }

    if (startOffset > 0) {
        std::cout << "Resuming from " << formatBytes(startOffset) << "...\n";
        logger.info("Resuming " + outputPath + " from offset " + std::to_string(startOffset));
    }

    std::unique_ptr<ChaCha20> fileCipher;
    if (encrypt) {
        auto key = deriveSessionKey(sharedSecret, pairingCode + "|" + std::to_string(fileIndex), nonceHex);
        auto nonce = deriveNonce(nonceHex);
        fileCipher.reset(new ChaCha20(key, nonce, static_cast<std::uint32_t>(startOffset / 64ULL)));
        advanceCipher(*fileCipher, startOffset);
    }

    {
        std::ios::openmode mode = std::ios::binary | (startOffset > 0 ? std::ios::app : std::ios::trunc);
        std::ofstream outFile(partPath, mode);
        if (!outFile) {
            std::cerr << "Failed to open partial file: " << partPath << '\n';
            return false;
        }

        std::vector<char> buffer(kChunkSize);
        std::uint64_t totalReceived = startOffset;
        std::uint64_t receivedNow = 0;
        int lastPercent = -1;
        DWORD startTick = GetTickCount();

        if (fileSize == 0) {
            printProgressBar(0, 0, "Receiving");
        }

        while (totalReceived < fileSize) {
            int toRead = static_cast<int>(
                std::min<std::uint64_t>(kChunkSize, fileSize - totalReceived));
            int bytesRead = recv(clientSock, buffer.data(), toRead, 0);
            if (bytesRead == SOCKET_ERROR) {
                int err = WSAGetLastError();
                std::cerr << '\n';
                if (isDisconnectError(err)) {
                    std::cerr << "Client disconnected mid-transfer. Kept partial file for resume.\n";
                    logger.error("Disconnect mid-transfer for " + outputPath + " at " + std::to_string(totalReceived));
                } else {
                    printWsaError("recv()", err);
                }
                return false;
            }
            if (bytesRead == 0) {
                std::cerr << "\nClient disconnected mid-transfer. Kept partial file for resume.\n";
                logger.error("EOF mid-transfer for " + outputPath + " at " + std::to_string(totalReceived));
                return false;
            }

            if (fileCipher != nullptr) {
                fileCipher->process(reinterpret_cast<std::uint8_t*>(buffer.data()),
                                    static_cast<std::size_t>(bytesRead));
            }

            outFile.write(buffer.data(), bytesRead);
            if (!outFile) {
                std::cerr << "\nFailed to write to partial file: " << partPath << '\n';
                return false;
            }

            totalReceived += static_cast<std::uint64_t>(bytesRead);
            receivedNow += static_cast<std::uint64_t>(bytesRead);

            DWORD elapsedMs = GetTickCount() - startTick;
            double speed = (elapsedMs > 0)
                               ? (static_cast<double>(receivedNow) * 1000.0 / static_cast<double>(elapsedMs))
                               : 0.0;

            int percent = static_cast<int>((totalReceived * 100) / fileSize);
            if (percent != lastPercent || totalReceived == fileSize) {
                printProgressBar(totalReceived, fileSize, "Receiving", speed);
                lastPercent = percent;
            }
        }
    }

    std::string actualSha256;
    if (!computeFileSha256(partPath, actualSha256)) {
        std::cerr << "Failed to hash completed file: " << partPath << '\n';
        return false;
    }

    if (actualSha256 != expectedSha256) {
        std::cerr << "SHA-256 mismatch for " << outputPath << " (expected "
                  << expectedSha256 << ", got " << actualSha256
                  << "). Removing corrupted partial file.\n";
        logger.error("SHA-256 mismatch for " + outputPath);
        DeleteFileA(partPath.c_str());
        return false;
    }

    if (MoveFileExA(partPath.c_str(), outputPath.c_str(), MOVEFILE_REPLACE_EXISTING) == 0) {
        std::cerr << "Failed to finalize file: " << outputPath << '\n';
        return false;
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

std::string generatePairingCode() {
    DWORD seed = GetTickCount() ^ (GetCurrentProcessId() << 16);
    unsigned int code = 1000U + (seed % 9000U);
    return std::to_string(code);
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

    if (pairingCode.empty()) {
        pairingCode = generatePairingCode();
    }

    if (!ensureDirectoryExists(outputDir)) {
        return 1;
    }

    Logger logger(config.logFile);

    try {
        WsaGuard wsa;

        SocketGuard listenSock = createListenSocket(port);
        if (!listenSock.valid()) {
            return 1;
        }

        DiscoveryResponder responder(port, config.discoveryPort);
        if (!responder.start()) {
            std::cerr << "Warning: UDP discovery responder failed to start.\n";
            logger.error("UDP discovery responder failed to start");
        }

        std::cout << "Device name: " << getLocalHostName() << '\n';
        std::cout << "Listening on TCP port " << port
                  << " (UDP discovery port " << config.discoveryPort << ")...\n";
        std::cout << "Pairing code: " << pairingCode << '\n';
        logger.info("Server listening on TCP " + std::to_string(port) + ", outputDir=" + outputDir);

        std::string clientIp;
        SocketGuard clientSock = acceptClient(listenSock.get(), clientIp);
        if (!clientSock.valid()) {
            return 1;
        }

        tuneTcpSocket(clientSock.get());
        std::cout << "Client connected from " << clientIp << '\n';
        logger.info("Client connected from " + clientIp);

        std::string receivedCode;
        if (recvFramedString(clientSock.get(), receivedCode, 64) != RecvStatus::Ok) {
            std::cerr << "Client disconnected before sending pairing code.\n";
            return 1;
        }

        std::uint32_t fileCount = 0;
        if (recvBatchHeader(clientSock.get(), fileCount) != RecvStatus::Ok) {
            std::cerr << "Client disconnected before sending batch header.\n";
            return 1;
        }

        std::string encMode;
        std::string clientPubStr;
        std::string nonceHex;
        if (recvFramedString(clientSock.get(), encMode, 16) != RecvStatus::Ok ||
            recvFramedString(clientSock.get(), clientPubStr, 64) != RecvStatus::Ok ||
            recvFramedString(clientSock.get(), nonceHex, 64) != RecvStatus::Ok) {
            std::cerr << "Client disconnected during crypto handshake.\n";
            return 1;
        }

        if (receivedCode != pairingCode) {
            std::cerr << "Rejected " << clientIp << ": invalid pairing code.\n";
            logger.error("Rejected " + clientIp + ": invalid pairing code");
            sendFramedString(clientSock.get(), "REJECT|Invalid pairing code");
            return 1;
        }

        if (!autoAccept && !promptAcceptTransfer(clientIp, fileCount)) {
            std::cout << "Transfer declined.\n";
            logger.info("Transfer from " + clientIp + " declined by user");
            sendFramedString(clientSock.get(), "REJECT|Declined by receiver");
            return 0;
        }

        bool encrypt = (encMode == "ENC");
        std::uint64_t sharedSecret = 0;
        if (encrypt) {
            std::uint64_t clientPub = std::stoull(clientPubStr);
            std::uint64_t serverPriv = generateRandomUint64() | 1ULL;
            std::uint64_t serverPub = dhPublicKey(serverPriv);
            sharedSecret = dhSharedSecret(clientPub, serverPriv);
            if (!sendFramedString(clientSock.get(), "ACCEPT|" + std::to_string(serverPub))) {
                return 1;
            }
        } else {
            if (!sendFramedString(clientSock.get(), "ACCEPT")) {
                return 1;
            }
        }

        std::cout << "Incoming batch: " << fileCount << " file(s) ("
                  << (encrypt ? "ChaCha20 encrypted" : "unencrypted") << ")\n";
        logger.info("Accepted batch of " + std::to_string(fileCount) + " file(s) from " + clientIp);

        for (std::uint32_t i = 0; i < fileCount; ++i) {
            std::string relPath;
            std::uint64_t fileSize = 0;
            std::string expectedSha256;

            RecvStatus headerStatus = recvFileHeader(clientSock.get(), relPath, fileSize, expectedSha256);
            if (headerStatus != RecvStatus::Ok) {
                if (headerStatus == RecvStatus::Closed) {
                    std::cerr << "Client disconnected before file " << (i + 1) << ".\n";
                }
                return 1;
            }

            std::string outputPath = joinWindowsPath(outputDir, relPath);
            std::cout << "[" << (i + 1) << "/" << fileCount << "] "
                      << relPath << " (" << formatBytes(fileSize) << ")\n";

            if (!receiveFileWithResume(clientSock.get(), outputPath, fileSize, expectedSha256,
                                       encrypt, sharedSecret, pairingCode, nonceHex, i, logger)) {
                return 1;
            }

            std::cout << "Saved and verified (SHA-256: " << expectedSha256.substr(0, 12) << "...)\n";
            logger.info("Saved and verified " + outputPath);
        }

        std::cout << "Batch complete.\n";
        logger.info("Batch complete from " + clientIp);
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        logger.error(ex.what());
        return 1;
    }

    return 0;
}
