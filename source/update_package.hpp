#pragma once
#include <cstdint>
#include <json.hpp>
#include <string>

// Finding, checking and swapping the NRO of a new release.
struct UpdatePackage {
    std::string url;    // Empty when the release has no file the app can install.
    std::string sha256; // Lowercase hex
    uint64_t size = 0;
};

// Picks SwitchDeck.nro from a GitHub release.
UpdatePackage findUpdatePackage(const nlohmann::json& release);
// Checks the size and the NRO header of a downloaded file.
bool isCompleteNro(const std::string& path, uint64_t expectedSize);
// Puts "incoming" in place of "current". On failure, the current file is kept.
bool replaceFile(const std::string& current, const std::string& incoming);
// The SD card path of the running NRO, or empty when it was not started from the SD card.
std::string sdCardPath(const std::string& nroPath);
