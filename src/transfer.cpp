#include "transfer.hpp"
#include "crypto.hpp"
#include "sha256.hpp"

#include <windows.h>

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>

namespace {

void emitLog(const TransferCallbacks& cb, const std::string& msg) {
    if (cb.onLog) {
        cb.onLog(msg);
    }
}

void emitProgress(const TransferCallbacks& cb,
                  std::uint64_t transferred,
                  std::uint64_t total,
                  double speed,
                  const std::string& label) {
    if (cb.onProgress) {
        cb.onProgress(transferred, total, speed, label);
    }
}

bool cancelled(const TransferCallbacks& cb) {
    return cb.isCancelled && cb.isCancelled();
}

SocketGuard createTcpSocket() {
    SOCKET raw = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (raw == INVALID_SOCKET) {
        return SocketGuard{};
    }
    return SocketGuard{raw};
}

bool connectToServer(SOCKET sock, const std::string& ip, unsigned short port, std::string& errOut) {
    sockaddr_in addr{};
    int addrSize = sizeof(addr);
    if (WSAStringToAddressA(const_cast<char*>(ip.c_str()), AF_INET, nullptr,
                            reinterpret_cast<sockaddr*>(&addr), &addrSize) != 0) {
        int err = WSAGetLastError();
        errOut = "Invalid IP address (" + ip + "): " + formatWsaError(err);
        return false;
    }

    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    if (connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        errOut = "connect() failed (" + std::to_string(err) + "): " + formatWsaError(err);
        return false;
    }

    return true;
}

void advanceCipher(ChaCha20& cipher, std::uint64_t offset) {
    std::uint64_t rem = offset % 64ULL;
    if (rem > 0) {
        std::vector<std::uint8_t> pad(static_cast<std::size_t>(rem), 0);
        cipher.process(pad.data(), pad.size());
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

bool sendFileFromOffset(SOCKET sock,
                        const FileEntry& entry,
                        std::uint64_t offset,
                        ChaCha20* cipher,
                        const std::string& label,
                        const TransferCallbacks& cb,
                        std::uint64_t& bytesSentNowOut) {
    bytesSentNowOut = 0;
    std::ifstream file(entry.fullPath, std::ios::binary);
    if (!file) {
        emitLog(cb, "Failed to open file for reading: " + entry.fullPath);
        return false;
    }

    if (offset > 0) {
        file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        if (!file) {
            emitLog(cb, "Failed to seek file to offset " + std::to_string(offset));
            return false;
        }
    }

    std::vector<char> buffer(kChunkSize);
    std::uint64_t totalSent = offset;
    int lastPercent = -1;
    DWORD startTick = GetTickCount();

    if (entry.size == 0) {
        emitProgress(cb, 0, 0, 0.0, label);
        return true;
    }

    while (totalSent < entry.size) {
        if (cancelled(cb)) {
            emitLog(cb, "Transfer cancelled by user.");
            return false;
        }

        std::size_t toRead = static_cast<std::size_t>(
            std::min<std::uint64_t>(kChunkSize, entry.size - totalSent));

        file.read(buffer.data(), static_cast<std::streamsize>(toRead));
        std::streamsize bytesRead = file.gcount();
        if (bytesRead <= 0) {
            emitLog(cb, "Failed while reading file: " + entry.fullPath);
            return false;
        }

        if (cipher != nullptr) {
            cipher->process(reinterpret_cast<std::uint8_t*>(buffer.data()),
                            static_cast<std::size_t>(bytesRead));
        }

        if (!sendAll(sock, buffer.data(), static_cast<std::size_t>(bytesRead))) {
            emitLog(cb, "Network error while sending " + entry.relativePath);
            return false;
        }

        totalSent += static_cast<std::uint64_t>(bytesRead);
        bytesSentNowOut += static_cast<std::uint64_t>(bytesRead);

        DWORD elapsedMs = GetTickCount() - startTick;
        double speed = (elapsedMs > 0)
                           ? (static_cast<double>(bytesSentNowOut) * 1000.0 / static_cast<double>(elapsedMs))
                           : 0.0;

        int percent = static_cast<int>((totalSent * 100) / entry.size);
        if (percent != lastPercent || totalSent == entry.size) {
            emitProgress(cb, totalSent, entry.size, speed, label);
            lastPercent = percent;
        }
    }

    return true;
}

std::string parentDirectory(const std::string& filePath) {
    std::size_t pos = filePath.find_last_of("\\/");
    if (pos == std::string::npos) {
        return "";
    }
    return filePath.substr(0, pos);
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
                           Logger& logger,
                           const TransferCallbacks& cb) {
    std::string dir = parentDirectory(outputPath);
    if (!ensureDirectoryExists(dir)) {
        emitLog(cb, "Failed to create directory: " + dir);
        return false;
    }

    std::uint64_t existingSize = 0;
    if (getLargeFileSize(outputPath, existingSize) && existingSize == fileSize) {
        std::string existingSha;
        if (computeFileSha256(outputPath, existingSha) && existingSha == expectedSha256) {
            if (!sendFramedString(clientSock, "SKIP")) {
                return false;
            }
            emitLog(cb, "Already exists (verified), skipping: " + outputPath);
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
        emitLog(cb, "Resuming from " + formatBytes(startOffset) + "...");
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
            emitLog(cb, "Failed to open partial file: " + partPath);
            return false;
        }

        std::vector<char> buffer(kChunkSize);
        std::uint64_t totalReceived = startOffset;
        std::uint64_t receivedNow = 0;
        int lastPercent = -1;
        DWORD startTick = GetTickCount();

        if (fileSize == 0) {
            emitProgress(cb, 0, 0, 0.0, "Receiving");
        }

        while (totalReceived < fileSize) {
            if (cancelled(cb)) {
                emitLog(cb, "Receive cancelled. Partial file kept for resume.");
                return false;
            }

            int toRead = static_cast<int>(
                std::min<std::uint64_t>(kChunkSize, fileSize - totalReceived));
            int bytesRead = recv(clientSock, buffer.data(), toRead, 0);
            if (bytesRead == SOCKET_ERROR) {
                int err = WSAGetLastError();
                if (isDisconnectError(err)) {
                    emitLog(cb, "Client disconnected mid-transfer. Kept partial file for resume.");
                    logger.error("Disconnect mid-transfer for " + outputPath + " at " + std::to_string(totalReceived));
                } else {
                    emitLog(cb, "recv() failed (" + std::to_string(err) + "): " + formatWsaError(err));
                }
                return false;
            }
            if (bytesRead == 0) {
                emitLog(cb, "Client disconnected mid-transfer. Kept partial file for resume.");
                logger.error("EOF mid-transfer for " + outputPath + " at " + std::to_string(totalReceived));
                return false;
            }

            if (fileCipher != nullptr) {
                fileCipher->process(reinterpret_cast<std::uint8_t*>(buffer.data()),
                                    static_cast<std::size_t>(bytesRead));
            }

            outFile.write(buffer.data(), bytesRead);
            if (!outFile) {
                emitLog(cb, "Failed to write to partial file: " + partPath);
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
                emitProgress(cb, totalReceived, fileSize, speed, "Receiving");
                lastPercent = percent;
            }
        }
    }

    std::string actualSha256;
    if (!computeFileSha256(partPath, actualSha256)) {
        emitLog(cb, "Failed to hash completed file: " + partPath);
        return false;
    }

    if (actualSha256 != expectedSha256) {
        emitLog(cb, "SHA-256 mismatch for " + outputPath + ". Removing corrupted file.");
        logger.error("SHA-256 mismatch for " + outputPath);
        DeleteFileA(partPath.c_str());
        return false;
    }

    if (MoveFileExA(partPath.c_str(), outputPath.c_str(), MOVEFILE_REPLACE_EXISTING) == 0) {
        emitLog(cb, "Failed to finalize file: " + outputPath);
        return false;
    }

    return true;
}

SocketGuard createListenSocket(unsigned short port, std::string& errOut) {
    SOCKET raw = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (raw == INVALID_SOCKET) {
        int err = WSAGetLastError();
        errOut = "socket() failed (" + std::to_string(err) + "): " + formatWsaError(err);
        return SocketGuard{};
    }

    SocketGuard sock{raw};

    BOOL reuse = TRUE;
    if (setsockopt(sock.get(), SOL_SOCKET, SO_REUSEADDR,
                   reinterpret_cast<const char*>(&reuse), sizeof(reuse)) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        errOut = "setsockopt(SO_REUSEADDR) failed (" + std::to_string(err) + "): " + formatWsaError(err);
        return SocketGuard{};
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(sock.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        errOut = "bind() failed (" + std::to_string(err) + "): " + formatWsaError(err);
        return SocketGuard{};
    }

    if (listen(sock.get(), SOMAXCONN) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        errOut = "listen() failed (" + std::to_string(err) + "): " + formatWsaError(err);
        return SocketGuard{};
    }

    return sock;
}

bool handleServerClient(SocketGuard clientSock,
                        const std::string& clientIp,
                        const ServerSessionOptions& options,
                        Logger& logger,
                        const TransferCallbacks& cb) {
    tuneTcpSocket(clientSock.get());
    emitLog(cb, "Client connected from " + clientIp);
    logger.info("Client connected from " + clientIp);

    std::string receivedCode;
    if (recvFramedString(clientSock.get(), receivedCode, 64) != RecvStatus::Ok) {
        emitLog(cb, "Client disconnected before sending pairing code.");
        return false;
    }

    std::uint32_t fileCount = 0;
    if (recvBatchHeader(clientSock.get(), fileCount) != RecvStatus::Ok) {
        emitLog(cb, "Client disconnected before sending batch header.");
        return false;
    }

    std::string encMode;
    std::string clientPubStr;
    std::string nonceHex;
    if (recvFramedString(clientSock.get(), encMode, 16) != RecvStatus::Ok ||
        recvFramedString(clientSock.get(), clientPubStr, 64) != RecvStatus::Ok ||
        recvFramedString(clientSock.get(), nonceHex, 64) != RecvStatus::Ok) {
        emitLog(cb, "Client disconnected during crypto handshake.");
        return false;
    }

    if (receivedCode != options.pairingCode) {
        emitLog(cb, "Rejected " + clientIp + ": invalid pairing code.");
        logger.error("Rejected " + clientIp + ": invalid pairing code");
        sendFramedString(clientSock.get(), "REJECT|Invalid pairing code");
        return false;
    }

    if (!options.autoAccept) {
        bool accepted = cb.onConfirmAccept ? cb.onConfirmAccept(clientIp, fileCount) : false;
        if (!accepted) {
            emitLog(cb, "Transfer from " + clientIp + " declined.");
            logger.info("Transfer from " + clientIp + " declined by user");
            sendFramedString(clientSock.get(), "REJECT|Declined by receiver");
            return true;
        }
    }

    bool encrypt = (encMode == "ENC");
    std::uint64_t sharedSecret = 0;
    if (encrypt) {
        std::uint64_t clientPub = 0;
        try {
            clientPub = std::stoull(clientPubStr);
        } catch (const std::exception&) {
            emitLog(cb, "Invalid DH key from client.");
            return false;
        }
        std::uint64_t serverPriv = generateRandomUint64() | 1ULL;
        std::uint64_t serverPub = dhPublicKey(serverPriv);
        sharedSecret = dhSharedSecret(clientPub, serverPriv);
        if (!sendFramedString(clientSock.get(), "ACCEPT|" + std::to_string(serverPub))) {
            return false;
        }
    } else {
        if (!sendFramedString(clientSock.get(), "ACCEPT")) {
            return false;
        }
    }

    emitLog(cb, "Incoming batch: " + std::to_string(fileCount) + " file(s) (" +
                    (encrypt ? "ChaCha20 encrypted" : "unencrypted") + ")");
    logger.info("Accepted batch of " + std::to_string(fileCount) + " file(s) from " + clientIp);

    for (std::uint32_t i = 0; i < fileCount; ++i) {
        if (cancelled(cb)) {
            emitLog(cb, "Transfer stopped.");
            return false;
        }

        std::string relPath;
        std::uint64_t fileSize = 0;
        std::string expectedSha256;

        RecvStatus headerStatus = recvFileHeader(clientSock.get(), relPath, fileSize, expectedSha256);
        if (headerStatus != RecvStatus::Ok) {
            emitLog(cb, "Client disconnected before file " + std::to_string(i + 1) + ".");
            return false;
        }

        std::string outputPath = joinWindowsPath(options.outputDir, relPath);
        emitLog(cb, "[" + std::to_string(i + 1) + "/" + std::to_string(fileCount) + "] " +
                        relPath + " (" + formatBytes(fileSize) + ")");

        if (!receiveFileWithResume(clientSock.get(), outputPath, fileSize, expectedSha256,
                                   encrypt, sharedSecret, options.pairingCode, nonceHex, i, logger, cb)) {
            return false;
        }

        emitLog(cb, "Saved and verified: " + relPath);
        logger.info("Saved and verified " + outputPath);
    }

    emitLog(cb, "Batch complete! Saved to " + options.outputDir);
    logger.info("Batch complete from " + clientIp);
    return true;
}

}

bool runClientTransfer(const ClientTransferOptions& options,
                       Logger& logger,
                       const TransferCallbacks& cb) {
    if (options.files.empty()) {
        emitLog(cb, "No files selected to send.");
        return false;
    }

    SocketGuard sock = createTcpSocket();
    if (!sock.valid()) {
        int err = WSAGetLastError();
        emitLog(cb, "socket() failed (" + std::to_string(err) + "): " + formatWsaError(err));
        return false;
    }

    std::string connErr;
    if (!connectToServer(sock.get(), options.serverIp, options.port, connErr)) {
        emitLog(cb, connErr);
        logger.error(connErr);
        return false;
    }

    tuneTcpSocket(sock.get());
    emitLog(cb, "Connected to " + options.serverIp + ":" + std::to_string(options.port));
    logger.info("Connected to " + options.serverIp + ":" + std::to_string(options.port));

    std::uint64_t clientPriv = generateRandomUint64() | 1ULL;
    std::uint64_t clientPub = dhPublicKey(clientPriv);
    std::string nonceHex = generateRandomHex(12);

    if (!sendFramedString(sock.get(), options.pairingCode) ||
        !sendBatchHeader(sock.get(), static_cast<std::uint32_t>(options.files.size())) ||
        !sendFramedString(sock.get(), options.encrypt ? "ENC" : "PLAIN") ||
        !sendFramedString(sock.get(), std::to_string(clientPub)) ||
        !sendFramedString(sock.get(), nonceHex)) {
        emitLog(cb, "Failed to send handshake to receiver.");
        return false;
    }

    emitLog(cb, "Waiting for receiver approval...");
    std::string response;
    if (recvFramedString(sock.get(), response) != RecvStatus::Ok) {
        emitLog(cb, "Did not receive approval response from server.");
        return false;
    }

    std::uint64_t sharedSecret = 0;
    if (options.encrypt) {
        const std::string acceptPrefix = "ACCEPT|";
        if (response.compare(0, acceptPrefix.size(), acceptPrefix) != 0) {
            emitLog(cb, "Transfer rejected: " + response);
            logger.error("Transfer rejected: " + response);
            return false;
        }
        try {
            std::uint64_t serverPub = std::stoull(response.substr(acceptPrefix.size()));
            sharedSecret = dhSharedSecret(serverPub, clientPriv);
        } catch (const std::exception&) {
            emitLog(cb, "Invalid DH response from server.");
            return false;
        }
    } else if (response != "ACCEPT") {
        emitLog(cb, "Transfer rejected: " + response);
        logger.error("Transfer rejected: " + response);
        return false;
    }

    emitLog(cb, std::string("Approved (") + (options.encrypt ? "ChaCha20 encrypted" : "unencrypted") +
                    "). Preparing " + std::to_string(options.files.size()) + " file(s)...");

    DWORD batchStart = GetTickCount();
    std::uint64_t batchBytes = 0;

    for (std::size_t i = 0; i < options.files.size(); ++i) {
        if (cancelled(cb)) {
            emitLog(cb, "Transfer cancelled.");
            return false;
        }

        const FileEntry& entry = options.files[i];
        std::string sha256Hex;
        if (!computeFileSha256(entry.fullPath, sha256Hex)) {
            emitLog(cb, "Failed to compute SHA-256 for: " + entry.fullPath);
            return false;
        }

        emitLog(cb, "[" + std::to_string(i + 1) + "/" + std::to_string(options.files.size()) + "] " +
                        entry.relativePath + " (" + formatBytes(entry.size) + ")");

        if (!sendFileHeader(sock.get(), entry.relativePath, entry.size, sha256Hex)) {
            emitLog(cb, "Failed to send file header.");
            return false;
        }

        std::string resumeMsg;
        if (recvFramedString(sock.get(), resumeMsg, 128) != RecvStatus::Ok) {
            emitLog(cb, "Did not receive resume status from server.");
            return false;
        }

        bool skipFile = false;
        std::uint64_t offset = 0;
        if (!parseResumeResponse(resumeMsg, skipFile, offset) || offset > entry.size) {
            emitLog(cb, "Invalid resume response: " + resumeMsg);
            return false;
        }

        if (skipFile) {
            emitLog(cb, "Already exists on receiver (verified), skipping.");
            logger.info("Skipped existing file: " + entry.relativePath);
            continue;
        }

        if (offset > 0) {
            emitLog(cb, "Resuming from " + formatBytes(offset) + "...");
            logger.info("Resuming " + entry.relativePath + " at offset " + std::to_string(offset));
        }

        std::unique_ptr<ChaCha20> fileCipher;
        if (options.encrypt) {
            auto key = deriveSessionKey(sharedSecret, options.pairingCode + "|" + std::to_string(i), nonceHex);
            auto nonce = deriveNonce(nonceHex);
            fileCipher.reset(new ChaCha20(key, nonce, static_cast<std::uint32_t>(offset / 64ULL)));
            advanceCipher(*fileCipher, offset);
        }

        std::uint64_t sentNow = 0;
        if (!sendFileFromOffset(sock.get(), entry, offset, fileCipher.get(), "Sending", cb, sentNow)) {
            logger.error("Failed sending " + entry.relativePath);
            return false;
        }

        batchBytes += sentNow;
        logger.info("Sent " + entry.relativePath + " (" + std::to_string(entry.size) + " bytes)");
    }

    if (shutdown(sock.get(), SD_SEND) == SOCKET_ERROR) {
        int err = WSAGetLastError();
        if (!isDisconnectError(err)) {
            emitLog(cb, "shutdown() error (" + std::to_string(err) + "): " + formatWsaError(err));
            return false;
        }
    }

    double elapsedSec = static_cast<double>(GetTickCount() - batchStart) / 1000.0;
    double avgSpeed = (elapsedSec > 0.0) ? (static_cast<double>(batchBytes) / elapsedSec) : 0.0;

    std::ostringstream summary;
    summary << "Done: " << options.files.size() << " file(s), " << formatBytes(batchBytes)
            << " in " << std::fixed << std::setprecision(2) << elapsedSec << " s";
    if (avgSpeed > 0.0) {
        summary << " (" << formatBytes(static_cast<std::uint64_t>(avgSpeed)) << "/s)";
    }
    emitLog(cb, summary.str());
    logger.info("Batch complete (" + std::to_string(options.files.size()) + " files)");
    return true;
}

bool runServerListenLoop(unsigned short port,
                         const ServerSessionOptions& options,
                         Logger& logger,
                         const TransferCallbacks& cb,
                         bool singleSession) {
    std::string listenErr;
    SocketGuard listenSock = createListenSocket(port, listenErr);
    if (!listenSock.valid()) {
        emitLog(cb, listenErr);
        return false;
    }

    logger.info("Server listening on TCP " + std::to_string(port) + ", outputDir=" + options.outputDir);

    while (!cancelled(cb)) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSock.get(), &readSet);

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 250000;

        int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (ready == SOCKET_ERROR) {
            int err = WSAGetLastError();
            emitLog(cb, "select() failed (" + std::to_string(err) + "): " + formatWsaError(err));
            return false;
        }
        if (ready == 0) {
            continue;
        }

        sockaddr_in clientAddr{};
        int addrLen = sizeof(clientAddr);
        SOCKET raw = accept(listenSock.get(), reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
        if (raw == INVALID_SOCKET) {
            int err = WSAGetLastError();
            emitLog(cb, "accept() failed (" + std::to_string(err) + "): " + formatWsaError(err));
            if (singleSession) {
                return false;
            }
            continue;
        }

        const char* ipText = inet_ntoa(clientAddr.sin_addr);
        std::string clientIp = (ipText != nullptr) ? ipText : "unknown";

        bool ok = handleServerClient(SocketGuard{raw}, clientIp, options, logger, cb);
        if (singleSession) {
            return ok;
        }
        emitLog(cb, "Ready for next transfer...");
    }

    return true;
}

std::string getPrimaryLocalIp() {
    char hostName[256]{};
    if (gethostname(hostName, sizeof(hostName)) != 0) {
        return "127.0.0.1";
    }

    hostent* entry = gethostbyname(hostName);
    if (entry == nullptr || entry->h_addr_list == nullptr) {
        return "127.0.0.1";
    }

    std::string fallback = "127.0.0.1";
    for (int i = 0; entry->h_addr_list[i] != nullptr; ++i) {
        in_addr addr{};
        std::copy_n(entry->h_addr_list[i], sizeof(addr), reinterpret_cast<char*>(&addr));
        const char* text = inet_ntoa(addr);
        if (text != nullptr) {
            std::string ip(text);
            if (ip != "127.0.0.1" && ip.compare(0, 8, "169.254.") != 0) {
                return ip;
            }
            fallback = ip;
        }
    }
    return fallback;
}

std::string generateRandomPairingCode() {
    std::uint64_t val = generateRandomUint64();
    unsigned int code = 1000U + static_cast<unsigned int>(val % 9000ULL);
    return std::to_string(code);
}
