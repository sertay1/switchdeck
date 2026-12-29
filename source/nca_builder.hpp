#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// Builds the content files of a HOME Menu shortcut in memory. Knows only the file formats, not the console.
namespace nca {
using Bytes = std::vector<uint8_t>;
using Hash = std::array<uint8_t, 32>;
using Files = std::vector<std::pair<std::string, Bytes>>; // In alphabetical order.

struct Crypto {
    std::function<Hash(const uint8_t* data, size_t size)> sha256;
    // Signs a SHA-256 hash with RSA-2048-PSS. Returns false on failure.
    std::function<bool(const Hash& hash, uint8_t* signature)> sign;
    // Encrypts the 0xC00 byte header in place.
    std::function<bool(uint8_t* header)> encryptHeader;
};

enum class ContentType : uint8_t { Program = 0, Meta = 1, Control = 2 };

struct Content {
    Bytes data; // Empty when building failed.
    Hash hash{};
};

Bytes buildPartition(const Files& files);
Bytes buildRomFs(const Files& files);

// Sections are plain (not encrypted). Pass an empty partition or RomFS to leave it out.
Content buildContent(ContentType type, uint64_t programId, const Bytes& partition, uint32_t partitionBlock,
                     const Bytes& romFs, bool sign, const Crypto& crypto);

// The metadata file that lists the program and control contents of an application.
Bytes buildApplicationMeta(uint64_t programId, const Content& program, const Content& control);

// Stores a public key in an NPDM's access control descriptor, for checking the program's signature.
bool setNpdmPublicKey(Bytes& npdm, const std::array<uint8_t, 256>& modulus);
}
