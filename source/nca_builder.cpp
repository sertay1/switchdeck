#include "nca_builder.hpp"
#include <algorithm>
#include <cstring>

namespace nca {
namespace {
constexpr size_t headerSize = 0xC00;
constexpr size_t sectorSize = 0x200;
constexpr size_t integrityBlock = 0x4000;
constexpr uint32_t none = 0xFFFFFFFF;

size_t alignUp(size_t value, size_t alignment) { return (value + alignment - 1) / alignment * alignment; }

template <class T> void put(Bytes& out, size_t offset, T value) {
    for (size_t i = 0; i < sizeof(T); ++i) out[offset + i] = static_cast<uint8_t>(static_cast<uint64_t>(value) >> (8 * i));
}
template <class T> void append(Bytes& out, T value) {
    out.resize(out.size() + sizeof(T));
    put(out, out.size() - sizeof(T), value);
}
void append(Bytes& out, const Bytes& data) { out.insert(out.end(), data.begin(), data.end()); }
void pad(Bytes& out, size_t alignment) { out.resize(alignUp(out.size(), alignment)); }

uint32_t romFsBuckets(uint32_t entries) {
    if (entries < 3) return 3;
    if (entries < 19) return entries | 1;
    while (entries % 2 == 0 || entries % 3 == 0 || entries % 5 == 0 || entries % 7 == 0 ||
           entries % 11 == 0 || entries % 13 == 0 || entries % 17 == 0) ++entries;
    return entries;
}

uint32_t romFsHash(uint32_t parent, const std::string& name) {
    uint32_t hash = parent ^ 123456789;
    for (const char ch : name) hash = ((hash >> 5) | (hash << 27)) ^ static_cast<uint8_t>(ch);
    return hash;
}

// One hash for each block of data. The last block is hashed as it is, or filled with zeros first.
Bytes hashBlocks(const Bytes& data, size_t block, bool fill, const Crypto& crypto) {
    Bytes out;
    for (size_t at = 0; at < data.size(); at += block) {
        const size_t size = std::min(block, data.size() - at);
        Hash hash;
        if (fill && size < block) {
            Bytes last(data.begin() + at, data.end());
            last.resize(block);
            hash = crypto.sha256(last.data(), last.size());
        } else {
            hash = crypto.sha256(data.data() + at, size);
        }
        out.insert(out.end(), hash.begin(), hash.end());
    }
    return out;
}

struct Section {
    Bytes data;
    Bytes header = Bytes(sectorSize);
};

Section partitionSection(const Bytes& partition, uint32_t block, const Crypto& crypto) {
    Section section;
    auto& header = section.header;
    section.data = hashBlocks(partition, block, false, crypto);
    const size_t tableSize = section.data.size();
    const auto master = crypto.sha256(section.data.data(), tableSize);
    pad(section.data, sectorSize);
    const size_t partitionAt = section.data.size();
    append(section.data, partition);
    pad(section.data, sectorSize);

    put<uint16_t>(header, 0, 2); // Version
    header[2] = 1;               // Partition file system
    header[3] = 2;               // Hierarchical SHA-256
    header[4] = 1;               // Not encrypted
    std::copy(master.begin(), master.end(), header.begin() + 8);
    put<uint32_t>(header, 0x28, block);
    put<uint32_t>(header, 0x2C, 2); // Layers
    put<uint64_t>(header, 0x30, 0);
    put<uint64_t>(header, 0x38, tableSize);
    put<uint64_t>(header, 0x40, partitionAt);
    put<uint64_t>(header, 0x48, partition.size());
    return section;
}

Section romFsSection(const Bytes& romFs, const Crypto& crypto) {
    // Level 6 is the data; every level above holds the hashes of the one below.
    std::array<Bytes, 6> levels;
    levels[5] = romFs;
    pad(levels[5], integrityBlock);
    for (int i = 4; i >= 0; --i) {
        levels[i] = hashBlocks(levels[i + 1], integrityBlock, true, crypto);
        pad(levels[i], integrityBlock);
    }
    const auto master = hashBlocks(levels[0], integrityBlock, true, crypto);

    Section section;
    auto& header = section.header;
    put<uint16_t>(header, 0, 2);
    header[2] = 0; // RomFS
    header[3] = 3; // Hierarchical integrity
    header[4] = 1; // Not encrypted
    std::memcpy(header.data() + 8, "IVFC", 4);
    put<uint32_t>(header, 0x0C, 0x20000);
    put<uint32_t>(header, 0x10, 0x20); // Master hash size
    put<uint32_t>(header, 0x14, 7);    // Levels, including the master hash
    for (size_t i = 0; i < levels.size(); ++i) {
        const size_t at = 0x18 + i * 0x18;
        put<uint64_t>(header, at, section.data.size());
        put<uint64_t>(header, at + 8, levels[i].size());
        put<uint32_t>(header, at + 16, 14); // log2 of the block size
        append(section.data, levels[i]);
    }
    std::copy(master.begin(), master.begin() + 32, header.begin() + 0xC8);
    return section;
}
}

Bytes buildPartition(const Files& files) {
    Bytes names;
    for (const auto& file : files) {
        names.insert(names.end(), file.first.begin(), file.first.end());
        names.push_back(0);
    }
    const size_t fixed = 0x10 + files.size() * 0x18;
    names.resize(alignUp(fixed + names.size(), 0x20) - fixed);

    Bytes out{'P', 'F', 'S', '0'};
    append<uint32_t>(out, files.size());
    append<uint32_t>(out, names.size());
    append<uint32_t>(out, 0);
    uint64_t dataAt = 0;
    uint32_t nameAt = 0;
    for (const auto& file : files) {
        append<uint64_t>(out, dataAt);
        append<uint64_t>(out, file.second.size());
        append<uint32_t>(out, nameAt);
        append<uint32_t>(out, 0);
        dataAt += file.second.size();
        nameAt += file.first.size() + 1;
    }
    append(out, names);
    for (const auto& file : files) append(out, file.second);
    return out;
}

Bytes buildRomFs(const Files& files) {
    constexpr size_t dataAt = 0x200;
    const uint32_t buckets = romFsBuckets(files.size());
    std::vector<uint32_t> fileHash(buckets, none);
    std::vector<uint32_t> directoryHash(romFsBuckets(1), none);
    Bytes data, entries;
    for (size_t i = 0; i < files.size(); ++i) {
        const auto& [name, content] = files[i];
        pad(data, 0x10);
        const uint32_t self = entries.size();
        const uint32_t next = self + 0x20 + alignUp(name.size(), 4);
        auto& bucket = fileHash[romFsHash(0, name) % buckets];
        append<uint32_t>(entries, 0); // Parent: the root directory
        append<uint32_t>(entries, i + 1 < files.size() ? next : none);
        append<uint64_t>(entries, data.size());
        append<uint64_t>(entries, content.size());
        append<uint32_t>(entries, bucket);
        append<uint32_t>(entries, name.size());
        entries.insert(entries.end(), name.begin(), name.end());
        pad(entries, 4);
        bucket = self;
        append(data, content);
    }

    Bytes root;
    append<uint32_t>(root, 0);    // Parent
    append<uint32_t>(root, none); // Next directory
    append<uint32_t>(root, none); // First directory inside
    append<uint32_t>(root, files.empty() ? none : 0);
    append<uint32_t>(root, none); // Next in bucket
    append<uint32_t>(root, 0);    // Name length
    directoryHash[romFsHash(0, "") % directoryHash.size()] = 0;

    Bytes out(dataAt);
    append(out, data);
    pad(out, 4);
    put<uint64_t>(out, 0, 0x50);
    size_t field = 8;
    const auto describe = [&](size_t size) {
        put<uint64_t>(out, field, out.size());
        put<uint64_t>(out, field + 8, size);
        field += 16;
    };
    describe(directoryHash.size() * 4);
    for (const auto value : directoryHash) append(out, value);
    describe(root.size());
    append(out, root);
    describe(fileHash.size() * 4);
    for (const auto value : fileHash) append(out, value);
    describe(entries.size());
    append(out, entries);
    put<uint64_t>(out, field, dataAt);
    return out;
}

Content buildContent(ContentType type, uint64_t programId, const Bytes& partition, uint32_t partitionBlock,
                     const Bytes& romFs, bool sign, const Crypto& crypto) {
    std::vector<Section> sections;
    if (!partition.empty()) sections.push_back(partitionSection(partition, partitionBlock, crypto));
    if (!romFs.empty()) sections.push_back(romFsSection(romFs, crypto));

    Content content;
    Bytes out(headerSize);
    std::memcpy(out.data() + 0x200, "NCA3", 4);
    out[0x205] = static_cast<uint8_t>(type);
    put<uint64_t>(out, 0x210, programId);
    put<uint32_t>(out, 0x21C, 0x000C1100); // SDK version
    for (size_t i = 0; i < sections.size(); ++i) {
        const auto& section = sections[i];
        put<uint32_t>(out, 0x240 + i * 0x10, out.size() / sectorSize);
        append(out, section.data);
        put<uint32_t>(out, 0x244 + i * 0x10, out.size() / sectorSize);
        put<uint32_t>(out, 0x248 + i * 0x10, 1);
        const auto hash = crypto.sha256(section.header.data(), section.header.size());
        std::copy(hash.begin(), hash.end(), out.begin() + 0x280 + i * 0x20);
        std::copy(section.header.begin(), section.header.end(), out.begin() + 0x400 + i * sectorSize);
    }
    put<uint64_t>(out, 0x208, out.size());
    if (sign && !crypto.sign(crypto.sha256(out.data() + 0x200, 0x200), out.data() + 0x100)) return content;
    if (!crypto.encryptHeader(out.data())) return content;
    content.hash = crypto.sha256(out.data(), out.size());
    content.data = std::move(out);
    return content;
}

Bytes buildApplicationMeta(uint64_t programId, const Content& program, const Content& control) {
    Bytes out;
    append<uint64_t>(out, programId);
    append<uint32_t>(out, 0);    // Version
    append<uint8_t>(out, 0x80);  // Application
    append<uint8_t>(out, 0);     // Platform
    append<uint16_t>(out, 0x10); // Extended header size
    append<uint16_t>(out, 2);    // Contents
    out.resize(0x20);
    append<uint64_t>(out, programId + 0x1000); // Update ID
    append<uint64_t>(out, 0);                  // Required system and application versions
    const auto describe = [&](const Content& content, uint8_t type) {
        out.insert(out.end(), content.hash.begin(), content.hash.end());
        out.insert(out.end(), content.hash.begin(), content.hash.begin() + 16); // Content ID
        append<uint32_t>(out, content.data.size());
        append<uint16_t>(out, 0);
        append<uint8_t>(out, type);
        append<uint8_t>(out, 0);
    };
    describe(program, 1);
    describe(control, 3);
    out.resize(out.size() + 0x20); // Digest
    return out;
}

bool setNpdmPublicKey(Bytes& npdm, const std::array<uint8_t, 256>& modulus) {
    if (npdm.size() < 0x80 || std::memcmp(npdm.data(), "META", 4) != 0) return false;
    size_t descriptor = 0;
    for (int i = 0; i < 4; ++i) descriptor |= size_t{npdm[0x78 + i]} << (8 * i);
    if (descriptor > npdm.size() || npdm.size() - descriptor < 0x204 ||
        std::memcmp(npdm.data() + descriptor + 0x200, "ACID", 4) != 0) return false;
    std::copy(modulus.begin(), modulus.end(), npdm.begin() + descriptor + 0x100);
    return true;
}
}
