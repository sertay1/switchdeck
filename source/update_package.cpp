#include "update_package.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

UpdatePackage findUpdatePackage(const nlohmann::json& release) {
    static const std::string source = "https://github.com/sertay1/switchdeck/releases/download/";
    static const std::string algorithm = "sha256:";
    const auto assets = release.find("assets");
    if (assets == release.end() || !assets->is_array()) return {};
    for (const auto& asset : *assets) {
        const auto text = [&asset](const char* key) {
            const auto it = asset.find(key);
            return it != asset.end() && it->is_string() ? it->get<std::string>() : std::string();
        };
        if (!asset.is_object() || text("name") != "SwitchDeck.nro") continue;
        const auto digest = text("digest");
        const auto size = asset.find("size");
        UpdatePackage package;
        package.url = text("browser_download_url");
        if (package.url.compare(0, source.size(), source) != 0 || size == asset.end() || !size->is_number_unsigned() ||
            digest.compare(0, algorithm.size(), algorithm) != 0) return {};
        package.size = size->get<uint64_t>();
        package.sha256 = digest.substr(algorithm.size());
        const bool validHash = package.sha256.size() == 64 &&
            package.sha256.find_first_not_of("0123456789abcdef") == std::string::npos;
        if (!validHash || package.size < 0x1000 || package.size > 64 * 1024 * 1024) return {};
        return package;
    }
    return {};
}

bool isCompleteNro(const std::string& path, uint64_t expectedSize) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || static_cast<uint64_t>(file.tellg()) != expectedSize) return false;
    unsigned char header[0x1C];
    file.seekg(0);
    file.read(reinterpret_cast<char*>(header), sizeof(header));
    if (!file || std::memcmp(header + 0x10, "NRO0", 4) != 0) return false;
    const uint64_t codeSize = header[0x18] | header[0x19] << 8 | header[0x1A] << 16 | uint64_t{header[0x1B]} << 24;
    return codeSize <= expectedSize;
}

bool replaceFile(const std::string& current, const std::string& incoming) {
    const auto backup = current + ".old";
    std::remove(backup.c_str());
    if (std::rename(current.c_str(), backup.c_str()) != 0) return false;
    if (std::rename(incoming.c_str(), current.c_str()) != 0) {
        std::rename(backup.c_str(), current.c_str());
        return false;
    }
    std::remove(backup.c_str());
    return true;
}

std::string sdCardPath(const std::string& nroPath) {
    const auto path = !nroPath.empty() && nroPath.front() == '/' ? "sdmc:" + nroPath : nroPath;
    return path.compare(0, 6, "sdmc:/") == 0 && path.size() < 500 ? path : std::string();
}
