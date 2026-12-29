// Writes the files of a sample HOME Menu shortcut to a folder. check_shortcut.py inspects them.
#include "nca_builder.hpp"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>

static nca::Hash sha256(const uint8_t* data, size_t size) {
    static const uint32_t k[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    const auto rot = [](uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    std::vector<uint8_t> m(data, data + size);
    m.push_back(0x80);
    while (m.size() % 64 != 56) m.push_back(0);
    for (int i = 7; i >= 0; --i) m.push_back(uint8_t((uint64_t(size) * 8) >> (8 * i)));
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    for (size_t at = 0; at < m.size(); at += 64) {
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; ++i) w[i] = uint32_t(m[at+i*4]) << 24 | uint32_t(m[at+i*4+1]) << 16 | uint32_t(m[at+i*4+2]) << 8 | m[at+i*4+3];
        for (int i = 16; i < 64; ++i) w[i] = w[i-16] + w[i-7] + (rot(w[i-15],7) ^ rot(w[i-15],18) ^ (w[i-15] >> 3)) + (rot(w[i-2],17) ^ rot(w[i-2],19) ^ (w[i-2] >> 10));
        std::copy(h, h + 8, v);
        for (int i = 0; i < 64; ++i) {
            const uint32_t a = v[7] + (rot(v[4],6) ^ rot(v[4],11) ^ rot(v[4],25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t b = (rot(v[0],2) ^ rot(v[0],13) ^ rot(v[0],22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            std::copy_backward(v, v + 7, v + 8);
            v[4] += a;
            v[0] = a + b;
        }
        for (int i = 0; i < 8; ++i) h[i] += v[i];
    }
    nca::Hash out;
    for (int i = 0; i < 32; ++i) out[i] = uint8_t(h[i / 4] >> (24 - 8 * (i % 4)));
    return out;
}

static nca::Bytes read(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return nca::Bytes(std::istreambuf_iterator<char>(file), {});
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const std::string in = argv[1], out = argv[2];
    const auto write = [&](const char* name, const nca::Bytes& data) {
        std::ofstream(out + "/" + name, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), data.size());
    };
    constexpr uint64_t id = 0x05A53D7C1E4B0000;
    nca::Crypto crypto;
    crypto.sha256 = sha256;
    // The checker looks for the signed hash and expects a readable header.
    crypto.sign = [](const nca::Hash& hash, uint8_t* signature) { std::copy(hash.begin(), hash.end(), signature); return true; };
    crypto.encryptHeader = [](uint8_t*) { return true; };

    auto npdm = read(in + "/exefs/main.npdm");
    std::array<uint8_t, 256> modulus;
    for (size_t i = 0; i < modulus.size(); ++i) modulus[i] = uint8_t(i);
    assert(nca::setNpdmPublicKey(npdm, modulus));
    nca::Bytes damaged(npdm.begin(), npdm.begin() + 0x80);
    assert(!nca::setNpdmPublicKey(damaged, modulus));
    damaged.resize(8);
    assert(!nca::setNpdmPublicKey(damaged, modulus));
    write("main.npdm", npdm);

    const auto exefs = nca::buildPartition({{"main", read(in + "/exefs/main")}, {"main.npdm", read(in + "/exefs/main.npdm")}});
    write("exefs.pfs0", exefs);
    const auto romFs = nca::buildRomFs({{"path", read(in + "/romfs/path")}});
    write("path.romfs", romFs);
    const auto controlFs = nca::buildRomFs({{"control.nacp", read(in + "/control/control.nacp")},
        {"icon_AmericanEnglish.dat", read(in + "/control/icon_AmericanEnglish.dat")}});
    write("control.romfs", controlFs);
    const auto program = nca::buildContent(nca::ContentType::Program, id, exefs, 0x10000, romFs, true, crypto);
    const auto control = nca::buildContent(nca::ContentType::Control, id, {}, 0, controlFs, false, crypto);
    const auto meta = nca::buildContent(nca::ContentType::Meta, id,
        nca::buildPartition({{"Application_05a53d7c1e4b0000.cnmt", nca::buildApplicationMeta(id, program, control)}}), 0x1000, {}, false, crypto);
    write("program.nca", program.data);
    write("control.nca", control.data);
    write("meta.nca", meta.data);

    crypto.sign = [](const nca::Hash&, uint8_t*) { return false; };
    assert(nca::buildContent(nca::ContentType::Program, id, exefs, 0x10000, romFs, true, crypto).data.empty());
}
