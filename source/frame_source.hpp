#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct AnimationFrame {
    std::vector<uint8_t> rgba; // Whole canvas, 4 bytes per pixel.
    int delayMs = 0;
};

// Decodes an animated image one frame at a time.
class FrameSource {
public:
    virtual ~FrameSource() = default;
    // Returns false after the last frame, or when the rest of the file is damaged.
    virtual bool next(AnimationFrame& out) = 0;
    virtual void rewind() = 0;

    int width = 0;
    int height = 0;
    size_t frameCount = 0;
    uint32_t loops = 0; // 0 = forever
};

// Both return null for anything that is not a readable image of that format.
std::unique_ptr<FrameSource> openGif(std::string bytes);
std::unique_ptr<FrameSource> openAnimatedWebP(std::string bytes);
