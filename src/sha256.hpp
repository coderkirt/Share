#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

class Sha256 {
public:
    Sha256();
    void update(const std::uint8_t* data, std::size_t length);
    std::string finalHex();

private:
    void transform(const std::uint8_t block[64]);

    std::array<std::uint32_t, 8> state_;
    std::array<std::uint8_t, 64> buffer_;
    std::size_t bufferLen_;
    std::uint64_t totalBits_;
};

bool computeFileSha256(const std::string& path, std::string& hexOut);
