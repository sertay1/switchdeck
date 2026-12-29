#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <optional>
#include <string>

// Days between 1970-01-01 and a calendar date.
inline int64_t daysFromCivil(int year, int month, int day) {
    year -= month <= 2;
    const int era = year / 400;
    const int yearOfEra = year - era * 400;
    const int dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    return int64_t{era} * 146097 + yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear - 719468;
}

// Reads an HTTP date such as "Wed, 23 Dec 2026 06:18:00 GMT" as milliseconds since 1970.
inline std::optional<int64_t> parseHttpDate(const std::string& text) {
    int day = 0, year = 0, hour = 0, minute = 0, second = 0;
    char name[4]{};
    if (std::sscanf(text.c_str(), "%*3s, %2d %3s %4d %2d:%2d:%2d GMT", &day, name, &year, &hour, &minute, &second) != 6) return std::nullopt;
    static const std::string months = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const auto found = months.find(name);
    if (std::string(name).size() != 3 || found == std::string::npos || found % 3 != 0 || year < 2000 ||
        day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60) return std::nullopt;
    const auto days = daysFromCivil(year, static_cast<int>(found / 3) + 1, day);
    return (((days * 24 + hour) * 60 + minute) * 60 + second) * 1000;
}

// Learns how far the console's clock is from the computer's, from the Date header of ordinary replies.
class ServerClock {
public:
    static int64_t localNow() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    }

    void addSample(int64_t serverDate, int64_t sent, int64_t received) {
        if (received < sent) return; // The local clock was changed meanwhile.
        // The header has whole seconds and the server renews it once a second, so it may be 2 s old.
        const int64_t low = serverDate - received;
        const int64_t high = serverDate + 2000 - sent;
        std::lock_guard<std::mutex> lock(mutex_);
        if (known_ && std::max(low, low_) <= std::min(high, high_)) {
            low_ = std::max(low, low_);
            high_ = std::min(high, high_);
        } else { // First reply, or one of the clocks was set.
            low_ = low;
            high_ = high;
        }
        known_ = true;
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        known_ = false;
    }

    // Milliseconds to add to the console's clock. 0 until the server has answered.
    int64_t offset() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return known_ ? low_ + (high_ - low_) / 2 : 0;
    }

private:
    mutable std::mutex mutex_;
    bool known_ = false;
    int64_t low_ = 0;
    int64_t high_ = 0;
};

inline ServerClock& serverClock() {
    static ServerClock clock;
    return clock;
}
