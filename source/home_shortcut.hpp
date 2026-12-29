#pragma once
#include <cstdint>
#include <string>

// Adds SwitchDeck to the HOME Menu by installing a small title that starts the NRO.
class HomeShortcut {
public:
    enum class State { Idle, Working, Added, RunningFromShortcut, NotOnSdCard, Failed };
    struct Status {
        State state = State::Idle;
        std::string error; // Console error code (2XXX-YYYY). Can be empty.
    };

    // nroPath is where this app was started from.
    static void requestInstall(const std::string& nroPath);
    static Status status();
    static void cleanup();
};
