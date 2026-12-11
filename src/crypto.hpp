#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class ChaCha20 {
public:
    ChaCha20(const std::array<std::uint8_t, 32>& key,
             const std::array<std::uint8_t, 12>& nonce,
             std::uint32_t counter = 0);

    void process(std::uint8_t* data, std::size_t length);

private:
    void generateBlock(std::uint32_t counter, std::uint8_t out[64]);

    std::array<std::uint32_t, 8> key_;
    std::array<std::uint32_t, 3> nonce_;
    std::uint32_t counter_;
    std::array<std::uint8_t, 64> keystream_;
    std::size_t keystreamPos_;
};

std::string generateRandomHex(std::size_t byteCount);
std::uint64_t generateRandomUint64();
std::uint64_t dhPublicKey(std::uint64_t privateKey);
std::uint64_t dhSharedSecret(std::uint64_t peerPublicKey, std::uint64_t privateKey);

std::array<std::uint8_t, 32> deriveSessionKey(std::uint64_t sharedSecret,
                                              const std::string& pairingCode,
                                              const std::string& nonceHex);
std::array<std::uint8_t, 12> deriveNonce(const std::string& nonceHex);
