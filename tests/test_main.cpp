#include "../src/common.hpp"
#include "../src/config.hpp"
#include "../src/crypto.hpp"
#include "../src/discovery.hpp"
#include "../src/logger.hpp"
#include "../src/sha256.hpp"
#include "../src/transfer.hpp"

#include <windows.h>

#include <cassert>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool condition, const std::string& name) {
    if (condition) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << name << '\n';
    }
}

void writeTextFile(const std::string& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    assert(static_cast<bool>(out));
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    assert(static_cast<bool>(out));
}

void testSha256Vectors() {
    {
        Sha256 hasher;
        check(hasher.finalHex() ==
                  "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
              "sha256 empty string");
    }
    {
        Sha256 hasher;
        const std::string msg = "abc";
        hasher.update(reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size());
        check(hasher.finalHex() ==
                  "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
              "sha256 abc");
    }
    {
        Sha256 hasher;
        const std::string msg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        hasher.update(reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size());
        check(hasher.finalHex() ==
                  "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
              "sha256 multi-block");
    }
}

void testPathHelpers() {
    check(sanitizeRelativePath("folder/sub/file.txt") == "folder/sub/file.txt",
          "sanitize normal relative path");
    check(sanitizeRelativePath("folder\\sub\\file.txt") == "folder/sub/file.txt",
          "sanitize backslash path");
    check(sanitizeRelativePath("../secret.txt").empty(),
          "reject parent traversal");
    check(sanitizeRelativePath("a/../b.txt").empty(),
          "reject nested parent traversal");
    check(sanitizeRelativePath("/abs/path.txt").empty(),
          "reject leading slash");
    check(sanitizeRelativePath("bad:name*.txt") == "bad_name_.txt",
          "replace invalid windows chars");

    check(extractBaseName("C:\\Users\\demo\\photo.png") == "photo.png",
          "extractBaseName windows");
    check(extractBaseName("dir/file.bin") == "file.bin",
          "extractBaseName unix");
    check(joinWindowsPath("received", "sub/file.txt") == "received\\sub\\file.txt",
          "joinWindowsPath");
}

void testFormatBytes() {
    check(formatBytes(0) == "0 B", "formatBytes 0");
    check(formatBytes(512) == "512 B", "formatBytes 512");
    check(formatBytes(1024) == "1.0 KB", "formatBytes 1 KB");
    check(formatBytes(1572864) == "1.5 MB", "formatBytes 1.5 MB");
    check(formatBytes(2147483648ULL) == "2.0 GB", "formatBytes 2 GB");
}

void testDirectoryAndFileCollection() {
    const std::string root = "test_tmp_dir";
    const std::string sub = root + "\\nested";
    check(ensureDirectoryExists(sub), "ensureDirectoryExists nested");

    const std::string file1 = root + "\\a.txt";
    const std::string file2 = sub + "\\b.txt";
    writeTextFile(file1, "alpha");
    writeTextFile(file2, "beta-gamma");

    std::vector<FileEntry> entries;
    check(collectFiles(root, entries), "collectFiles directory");
    check(entries.size() == 2, "collectFiles count");

    std::string digest;
    check(computeFileSha256(file1, digest), "computeFileSha256 a.txt");
    check(digest == "8ed3f6ad685b959ead7022518e1af76cd816f8e8ec7ccdda1ed4018e8f2223f8",
          "computeFileSha256 known digest");

    DeleteFileA(file2.c_str());
    DeleteFileA(file1.c_str());
    RemoveDirectoryA(sub.c_str());
    RemoveDirectoryA(root.c_str());
}

struct LoopbackServerArgs {
    SOCKET listenSock;
    bool ok;
    std::uint32_t fileCount;
    std::string relPath;
    std::uint64_t fileSize;
    std::string sha256;
    std::string payload;
};

DWORD WINAPI loopbackServerThread(LPVOID param) {
    auto* args = static_cast<LoopbackServerArgs*>(param);
    args->ok = false;

    sockaddr_in clientAddr{};
    int addrLen = sizeof(clientAddr);
    SocketGuard client(accept(args->listenSock, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen));
    if (!client.valid()) {
        return 1;
    }

    if (recvBatchHeader(client.get(), args->fileCount) != RecvStatus::Ok) {
        return 1;
    }
    if (recvFileHeader(client.get(), args->relPath, args->fileSize, args->sha256) != RecvStatus::Ok) {
        return 1;
    }

    args->payload.assign(static_cast<std::size_t>(args->fileSize), '\0');
    if (args->fileSize > 0 &&
        recvAll(client.get(), &args->payload[0], static_cast<std::size_t>(args->fileSize)) != RecvStatus::Ok) {
        return 1;
    }

    args->ok = true;
    return 0;
}

void testLoopbackProtocol() {
    WsaGuard wsa;

    SocketGuard listenSock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    check(listenSock.valid(), "loopback create listen socket");

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;

    check(bind(listenSock.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0,
          "loopback bind");
    check(listen(listenSock.get(), 1) == 0, "loopback listen");

    sockaddr_in boundAddr{};
    int boundLen = sizeof(boundAddr);
    check(getsockname(listenSock.get(), reinterpret_cast<sockaddr*>(&boundAddr), &boundLen) == 0,
          "loopback getsockname");

    LoopbackServerArgs serverArgs{};
    serverArgs.listenSock = listenSock.get();

    HANDLE threadHandle = CreateThread(nullptr, 0, loopbackServerThread, &serverArgs, 0, nullptr);
    check(threadHandle != nullptr, "loopback CreateThread");

    SocketGuard clientSock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    check(clientSock.valid(), "loopback create client socket");
    check(connect(clientSock.get(), reinterpret_cast<sockaddr*>(&boundAddr), sizeof(boundAddr)) == 0,
          "loopback connect");

    const std::string payload = "wifi-share loopback test payload";
    Sha256 hasher;
    hasher.update(reinterpret_cast<const std::uint8_t*>(payload.data()), payload.size());
    const std::string expectedSha = hasher.finalHex();

    check(sendBatchHeader(clientSock.get(), 1), "loopback sendBatchHeader");
    check(sendFileHeader(clientSock.get(), "demo/test.txt", payload.size(), expectedSha),
          "loopback sendFileHeader");
    check(sendAll(clientSock.get(), payload.data(), payload.size()), "loopback sendAll");

    WaitForSingleObject(threadHandle, 5000);
    CloseHandle(threadHandle);

    check(serverArgs.ok, "loopback server received ok");
    check(serverArgs.fileCount == 1, "loopback fileCount");
    check(serverArgs.relPath == "demo/test.txt", "loopback relPath");
    check(serverArgs.fileSize == payload.size(), "loopback fileSize");
    check(serverArgs.sha256 == expectedSha, "loopback sha256");
    check(serverArgs.payload == payload, "loopback payload");
}

void testDiscoveryParsing() {
    std::string reply = formatDiscoveryReply("MY-LAPTOP", 5000);
    check(reply == "WIFISHARE_HERE|MY-LAPTOP|5000", "formatDiscoveryReply");

    std::string host;
    unsigned short port = 0;
    check(parseDiscoveryReply(reply, host, port), "parseDiscoveryReply valid");
    check(host == "MY-LAPTOP", "parseDiscoveryReply host");
    check(port == 5000, "parseDiscoveryReply port");

    check(!parseDiscoveryReply("OTHER|MY-LAPTOP|5000", host, port), "parseDiscoveryReply bad prefix");
    check(!parseDiscoveryReply("WIFISHARE_HERE|MY-LAPTOP|99999", host, port), "parseDiscoveryReply bad port");
}

void testConfigAndLogger() {
    const std::string confPath = "test_tmp.conf";
    writeTextFile(confPath,
                  "# sample config\n"
                  "port = 5555\n"
                  "discovery_port = 5556\n"
                  "output_dir = inbox\n"
                  "log_file = test_tmp.log\n"
                  "auto_accept = true\n");

    AppConfig cfg;
    check(loadConfigFile(confPath, cfg), "loadConfigFile");
    check(cfg.port == 5555, "config port");
    check(cfg.discoveryPort == 5556, "config discoveryPort");
    check(cfg.outputDir == "inbox", "config outputDir");
    check(cfg.logFile == "test_tmp.log", "config logFile");
    check(cfg.autoAccept, "config autoAccept");

    {
        Logger logger("test_tmp.log");
        logger.info("hello log");
    }

    std::ifstream logIn("test_tmp.log");
    std::string line;
    std::getline(logIn, line);
    logIn.close();
    check(line.find("[INFO] hello log") != std::string::npos, "logger wrote info line");

    DeleteFileA(confPath.c_str());
    DeleteFileA("test_tmp.log");
}

void testCrypto() {
    std::uint64_t privA = 123456789ULL;
    std::uint64_t privB = 987654321ULL;
    std::uint64_t pubA = dhPublicKey(privA);
    std::uint64_t pubB = dhPublicKey(privB);

    std::uint64_t secretA = dhSharedSecret(pubB, privA);
    std::uint64_t secretB = dhSharedSecret(pubA, privB);
    check(secretA == secretB && secretA != 0, "DH shared secret matches");

    std::string nonceHex = "000102030405060708090a0b";
    auto key = deriveSessionKey(secretA, "4829", nonceHex);
    auto nonce = deriveNonce(nonceHex);

    const std::string original = "Secret wifi-share payload 1234567890!";
    std::vector<std::uint8_t> data(original.begin(), original.end());

    ChaCha20 enc(key, nonce);
    enc.process(data.data(), data.size());
    check(std::string(data.begin(), data.end()) != original, "ChaCha20 encrypts data");

    ChaCha20 dec(key, nonce);
    dec.process(data.data(), data.size());
    check(std::string(data.begin(), data.end()) == original, "ChaCha20 decrypts back to original");

    std::string code = generateRandomPairingCode();
    check(code.size() == 4, "pairing code is 4 digits");

    WsaGuard wsa;
    check(!getPrimaryLocalIp().empty(), "getPrimaryLocalIp non-empty");
}

}

int main() {
    testSha256Vectors();
    testPathHelpers();
    testFormatBytes();
    testDirectoryAndFileCollection();
    testLoopbackProtocol();
    testDiscoveryParsing();
    testConfigAndLogger();
    testCrypto();

    std::cout << "Tests passed: " << gPassed << ", failed: " << gFailed << '\n';
    return (gFailed == 0) ? 0 : 1;
}
