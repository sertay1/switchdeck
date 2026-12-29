#pragma once
#include <algorithm>
#include <cstdint>

// How often the picture has to change right now.
enum class Motion { Still, Frames, Smooth };

// Chooses the time between two drawn frames and backs off when the console cannot keep up with 60 per second.
class FramePacer {
public:
    uint32_t interval(Motion motion, uint64_t now) const {
        if (motion == Motion::Still) return 100;
        return motion == Motion::Smooth && now >= slowUntil_ ? 15 : 33; // The display adds the rest of 16.7 ms.
    }

    void rendered(Motion motion, uint64_t started, uint64_t finished) {
        if (motion != Motion::Smooth || started < slowUntil_) {
            frames_ = late_ = 0;
            return;
        }
        ++frames_;
        if (finished - started > 20) ++late_;
        if (frames_ < 30) return;
        if (late_ > 8) {
            slowUntil_ = finished + penaltyMs_;
            penaltyMs_ = std::min<uint64_t>(penaltyMs_ * 2, 600000);
        }
        frames_ = late_ = 0;
    }

private:
    int frames_ = 0;
    int late_ = 0;
    uint64_t slowUntil_ = 0;
    uint64_t penaltyMs_ = 30000;
};

struct MarqueeStep {
    int offset = 0;
    bool moving = false;
};

// Text that is too wide waits, slides to its end, waits, and slides back.
inline MarqueeStep marqueeStep(int overflow, uint64_t elapsedMs) {
    constexpr uint64_t pauseMs = 1500;
    constexpr uint64_t pixelsPerSecond = 40;
    if (overflow <= 0) return {};
    const uint64_t slideMs = std::max<uint64_t>(1, overflow * uint64_t{1000} / pixelsPerSecond);
    uint64_t t = elapsedMs % (2 * (pauseMs + slideMs));
    const auto slid = [&](uint64_t ms) { return static_cast<int>(overflow * ms / slideMs); };
    if (t < pauseMs) return {0, false};
    t -= pauseMs;
    if (t < slideMs) return {slid(t), true};
    t -= slideMs;
    if (t < pauseMs) return {overflow, false};
    return {overflow - slid(t - pauseMs), true};
}
