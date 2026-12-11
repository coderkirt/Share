#include "crypto.hpp"
#include "sha256.hpp"

#include <windows.h>

#include <iomanip>
#include <sstream>

namespace {

constexpr std::uint64_t kDhPrime = 0xFFFFFFFFFFFFFFC5ULL;
constexpr std::uint64_t kDhGenerator = 5ULL;

inline std::uint32_t rotl32(std::uint32_t v, int n) {
    return (v << n) | (v >> (32 - n));
}

inline std::uint32_t loadLe32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

inline void storeLe32(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v & 0xFFU);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFU);
    p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFU);
    p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFU);
}

inline void quarterRound(std::uint32_t& a, std::uint32_t& b,
                         std::uint32_t& c, std::uint32_t& d) {
    a += b; d ^= a; d = rotl32(d, 16);
    c += d; b ^= c; b = rotl32(b, 12);
    a += b; d ^= a; d = rotl32(d, 8);
    c += d; b ^= c; b = rotl32(b, 7);
}

std::uint64_t mulMod64(std::uint64_t a, std::uint64_t b, std::uint64_t mod) {
    std::uint64_t res = 0;
    a %= mod;
    while (b > 0) {
        if ((b & 1ULL) != 0) {
            res = (res >= mod - a) ? (res - (mod - a)) : (res + a);
        }
        b >>= 1;
        if (b > 0) {
            a = (a >= mod - a) ? (a - (mod - a)) : (a + a);
        }
    }
    return res;
}

std::uint64_t powMod64(std::uint64_t base, std::uint64_t exp, std::uint64_t mod) {
    std::uint64_t res = 1;
    base %= mod;
    while (exp > 0) {
        if ((exp & 1ULL) != 0) {
            res = mulMod64(res, base, mod);
        }
        base = mulMod64(base, base, mod);
        exp >>= 1;
    }
    return res;
}

std::uint8_t hexNibble(char ch) {
    if (ch >= '0' && ch <= '9') return static_cast<std::uint8_t>(ch - '0');
    if (ch >= 'a' && ch <= 'f') return static_cast<std::uint8_t>(ch - 'a' + 10);
    if (ch >= 'A' && ch <= 'F') return static_cast<std::uint8_t>(ch - 'A' + 10);
    return 0;
}

}

ChaCha20::ChaCha20(const std::array<std::uint8_t, 32>& key,
                   const std::array<std::uint8_t, 12>& nonce,
                   std::uint32_t counter)
    : key_{}, nonce_{}, counter_(counter), keystream_{}, keystreamPos_(64) {
    for (std::size_t i = 0; i < 8; ++i) {
        key_[i] = loadLe32(key.data() + i * 4);
    }
    for (std::size_t i = 0; i < 3; ++i) {
        nonce_[i] = loadLe32(nonce.data() + i * 4);
    }
}

void ChaCha20::generateBlock(std::uint32_t counter, std::uint8_t out[64]) {
    std::array<std::uint32_t, 16> state = {
        0x61707865U, 0x3320646eU, 0x79622d32U, 0x6b206574U,
        key_[0], key_[1], key_[2], key_[3],
        key_[4], key_[5], key_[6], key_[7],
        counter, nonce_[0], nonce_[1], nonce_[2]
    };

    std::array<std::uint32_t, 16> working = state;
    for (int i = 0; i < 10; ++i) {
        quarterRound(working[0], working[4], working[8], working[12]);
        quarterRound(working[1], working[5], working[9], working[13]);
        quarterRound(working[2], working[6], working[10], working[14]);
        quarterRound(working[3], working[7], working[11], working[15]);

        quarterRound(working[0], working[5], working[10], working[15]);
        quarterRound(working[1], working[6], working[11], working[12]);
        quarterRound(working[2], working[7], working[8], working[13]);
        quarterRound(working[3], working[4], working[9], working[14]);
    }

    for (std::size_t i = 0; i < 16; ++i) {
        storeLe32(out + i * 4, working[i] + state[i]);
    }
}

void ChaCha20::process(std::uint8_t* data, std::size_t length) {
    for (std::size_t i = 0; i < length; ++i) {
        if (keystreamPos_ == 64) {
            generateBlock(counter_++, keystream_.data());
            keystreamPos_ = 0;
        }
        data[i] ^= keystream_[keystreamPos_++];
    }
}

std::uint64_t generateRandomUint64() {
    LARGE_INTEGER perf{};
    QueryPerformanceCounter(&perf);
    std::uint64_t seed = static_cast<std::uint64_t>(perf.QuadPart) ^
                         (static_cast<std::uint64_t>(GetTickCount()) << 32) ^
                         (static_cast<std::uint64_t>(GetCurrentProcessId()) << 16) ^
                         static_cast<std::uint64_t>(GetCurrentThreadId());
    seed ^= seed >> 30;
    seed *= 0xbf58476d1ce4e5b9ULL;
    seed ^= seed >> 27;
    seed *= 0x94d049bb133111ebULL;
    seed ^= seed >> 31;
    return seed;
}

std::string generateRandomHex(std::size_t byteCount) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    while (oss.str().size() < byteCount * 2) {
        std::uint64_t val = generateRandomUint64();
        oss << std::setw(16) << val;
    }
    return oss.str().substr(0, byteCount * 2);
}

std::uint64_t dhPublicKey(std::uint64_t privateKey) {
    return powMod64(kDhGenerator, privateKey, kDhPrime);
}

std::uint64_t dhSharedSecret(std::uint64_t peerPublicKey, std::uint64_t privateKey) {
    return powMod64(peerPublicKey, privateKey, kDhPrime);
}

std::array<std::uint8_t, 32> deriveSessionKey(std::uint64_t sharedSecret,
                                              const std::string& pairingCode,
                                              const std::string& nonceHex) {
    Sha256 hasher;
    std::string material = std::to_string(sharedSecret) + "|" + pairingCode + "|" + nonceHex;
    hasher.update(reinterpret_cast<const std::uint8_t*>(material.data()), material.size());
    std::string hex = hasher.finalHex();

    std::array<std::uint8_t, 32> key{};
    for (std::size_t i = 0; i < 32; ++i) {
        key[i] = static_cast<std::uint8_t>((hexNibble(hex[i * 2]) << 4) |
                                           hexNibble(hex[i * 2 + 1]));
    }
    return key;
}

std::array<std::uint8_t, 12> deriveNonce(const std::string& nonceHex) {
    std::array<std::uint8_t, 12> nonce{};
    for (std::size_t i = 0; i < 12 && (i * 2 + 1) < nonceHex.size(); ++i) {
        nonce[i] = static_cast<std::uint8_t>((hexNibble(nonceHex[i * 2]) << 4) |
                                             hexNibble(nonceHex[i * 2 + 1]));
    }
    return nonce;
}
