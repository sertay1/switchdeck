#pragma once
#include <string>
#include "update_package.hpp"
#ifndef SWITCHDECK_VERSION
#define SWITCHDECK_VERSION "1.0.2"
#endif
#define SWITCHDECK_VERSION_TAG "v" SWITCHDECK_VERSION

struct UpdateCheckResult {
    bool hasUpdate = false;
    bool error = false;
    std::string currentVersion = SWITCHDECK_VERSION_TAG;
    std::string latestVersion;
    std::string releaseNotes;
    UpdatePackage package;
    std::string message;
};

struct UpdateInstall {
    enum class State { None, Available, Downloading, Ready, Failed };
    enum class Error { None, NotOnSdCard, Download, Storage, Damaged };
    State state = State::None;
    Error error = Error::None;
    int percent = 0;
    std::string version;
};

class AppUpdater {
public:
    static void init();
    static void requestCheck(const std::string& currentVersion);
    static bool poll(UpdateCheckResult& outResult);
    static bool pollNewQr();
    static bool isChecking();
    // Downloads and checks the release found last. nroPath is where this app was started from.
    static void requestInstall(const std::string& nroPath);
    static UpdateInstall installStatus();
    // Swaps the NRO when a download is ready, and returns the path of the new one.
    // Call it last: the running NRO stays open until RomFS is closed.
    static std::string applyInstall();
    static void cleanup();
};
