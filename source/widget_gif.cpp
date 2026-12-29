#include "frame_source.hpp"
#include <algorithm>
#include <array>

namespace {
constexpr int maxSide = 2048;

class GifSource : public FrameSource {
public:
    explicit GifSource(std::string bytes) : bytes_(std::move(bytes)) {}

    bool open() {
        if (bytes_.size() < 14 || (bytes_.compare(0, 6, "GIF89a") != 0 && bytes_.compare(0, 6, "GIF87a") != 0)) return false;
        width = wordAt(6);
        height = wordAt(8);
        if (width < 1 || height < 1 || width > maxSide || height > maxSide) return false;
        firstBlock_ = 13 + paletteBytes(byteAt(10));
        loops = 1; // Files without a loop extension play once.
        cursor_ = firstBlock_;
        Image image;
        while (nextImage(image)) ++frameCount;
        rewind();
        return frameCount > 0;
    }

    void rewind() override {
        cursor_ = firstBlock_;
        disposal_ = 0;
        canvas_.assign(static_cast<size_t>(width) * height * 4, 0);
    }

    bool next(AnimationFrame& out) override {
        Image image;
        if (!nextImage(image)) return false;

        // The previous frame decides what this one is drawn on.
        if (disposal_ == 2) {
            for (int y = drawn_.y; y < std::min(height, drawn_.y + drawn_.h); ++y) {
                const int left = std::min(width, drawn_.x);
                const int right = std::min(width, drawn_.x + drawn_.w);
                std::fill(canvas_.begin() + offsetOf(left, y), canvas_.begin() + offsetOf(right, y), 0);
            }
        } else if (disposal_ == 3) {
            canvas_ = saved_;
        }
        if (image.disposal == 3) saved_ = canvas_;
        disposal_ = image.disposal;
        drawn_ = image.area;

        drawPixels(image);
        out.rgba = canvas_;
        out.delayMs = image.delayMs <= 10 ? 100 : image.delayMs;
        return true;
    }

private:
    struct Area { int x = 0, y = 0, w = 0, h = 0; };
    struct Image {
        Area area;
        size_t palette = 0;
        int colors = 0;
        size_t data = 0;
        bool interlaced = false;
        int transparent = -1;
        int disposal = 0;
        int delayMs = 0;
    };

    unsigned byteAt(size_t offset) const { return static_cast<unsigned char>(bytes_[offset]); }
    int wordAt(size_t offset) const { return static_cast<int>(byteAt(offset) | (byteAt(offset + 1) << 8)); }
    static size_t paletteBytes(unsigned flags) { return (flags & 0x80) ? size_t{3} << ((flags & 7) + 1) : 0; }
    size_t offsetOf(int x, int y) const { return (static_cast<size_t>(y) * width + x) * 4; }

    bool skipSubBlocks(size_t& offset) const {
        while (offset < bytes_.size()) {
            const size_t count = byteAt(offset++);
            if (count == 0) return true;
            if (count > bytes_.size() - offset) return false;
            offset += count;
        }
        return false;
    }

    // Moves past the next complete image and describes it.
    bool nextImage(Image& image) {
        image = {};
        while (cursor_ < bytes_.size()) {
            const size_t start = cursor_;
            const unsigned marker = byteAt(cursor_++);
            if (marker == 0x21) {
                if (cursor_ >= bytes_.size()) break;
                const unsigned label = byteAt(cursor_++);
                if (!skipSubBlocks(cursor_)) break;
                if (label == 0xf9 && cursor_ - start == 8 && byteAt(start + 2) == 4) {
                    const unsigned flags = byteAt(start + 3);
                    image.disposal = (flags >> 2) & 7;
                    image.delayMs = wordAt(start + 4) * 10;
                    image.transparent = (flags & 1) ? static_cast<int>(byteAt(start + 6)) : -1;
                } else if (label == 0xff && cursor_ - start >= 19 &&
                           (bytes_.compare(start + 3, 11, "NETSCAPE2.0") == 0 || bytes_.compare(start + 3, 11, "ANIMEXTS1.0") == 0) &&
                           byteAt(start + 14) == 3 && byteAt(start + 15) == 1) {
                    const int count = wordAt(start + 16);
                    loops = count == 0 ? 0 : count + 1;
                }
                continue;
            }
            if (marker != 0x2c || bytes_.size() - start < 11) break;
            image.area = {wordAt(start + 1), wordAt(start + 3), wordAt(start + 5), wordAt(start + 7)};
            const unsigned flags = byteAt(start + 9);
            const size_t local = paletteBytes(flags);
            image.palette = local ? start + 10 : 13;
            image.colors = static_cast<int>((local ? local : firstBlock_ - 13) / 3);
            image.interlaced = (flags & 0x40) != 0;
            image.data = start + 10 + local;
            cursor_ = image.data + 1; // After the LZW code size.
            if (cursor_ >= bytes_.size() || !skipSubBlocks(cursor_)) break;
            return true;
        }
        cursor_ = bytes_.size();
        return false;
    }

    // Draws one LZW-compressed image on the canvas. Damaged data ends the image early, as in browsers.
    void drawPixels(const Image& image) {
        const int minBits = static_cast<int>(byteAt(image.data));
        if (minBits < 1 || minBits > 11) return;
        const int clearCode = 1 << minBits;
        const int endCode = clearCode + 1;
        int bits = minBits + 1;
        int available = clearCode + 2;
        int previous = -1;
        uint8_t first = 0;

        size_t block = image.data + 1;
        size_t left = 0;
        uint32_t pending = 0;
        int pendingBits = 0;

        const Area& area = image.area;
        const size_t total = static_cast<size_t>(area.w) * area.h;
        size_t done = 0;
        int column = 0;
        int row = 0;
        int pass = image.interlaced ? 0 : -1;
        const auto put = [&](uint8_t index) {
            if (done >= total) return;
            const int x = area.x + column;
            const int y = area.y + row;
            if (index != image.transparent && index < image.colors && x < width && y < height) {
                const size_t color = image.palette + index * size_t{3};
                auto* pixel = &canvas_[offsetOf(x, y)];
                for (int i = 0; i < 3; ++i) pixel[i] = static_cast<uint8_t>(bytes_[color + i]);
                pixel[3] = 255;
            }
            ++done;
            if (++column < area.w) return;
            column = 0;
            if (pass < 0) {
                ++row;
                return;
            }
            static constexpr int starts[] = {0, 4, 2, 1};
            static constexpr int steps[] = {8, 8, 4, 2};
            row += steps[pass];
            while (row >= area.h && pass < 3) row = starts[++pass];
        };

        while (done < total) {
            while (pendingBits < bits) {
                if (left == 0) {
                    left = byteAt(block++);
                    if (left == 0) return;
                }
                pending |= byteAt(block++) << pendingBits;
                pendingBits += 8;
                --left;
            }
            const int code = static_cast<int>(pending & ((1u << bits) - 1));
            pending >>= bits;
            pendingBits -= bits;

            if (code == endCode) return;
            if (code == clearCode) {
                bits = minBits + 1;
                available = clearCode + 2;
                previous = -1;
                continue;
            }
            if (code > available || (code == available && previous < 0) || (previous < 0 && code >= clearCode)) return;

            size_t depth = 0;
            int walk = code;
            if (code == available) {
                stack_[depth++] = first;
                walk = previous;
            }
            while (walk >= clearCode) {
                stack_[depth++] = suffix_[walk];
                walk = prefix_[walk];
            }
            first = static_cast<uint8_t>(walk);
            put(first);
            while (depth > 0) put(stack_[--depth]);

            if (previous >= 0 && available < 4096) {
                prefix_[available] = static_cast<uint16_t>(previous);
                suffix_[available] = first;
                ++available;
                if (available == (1 << bits) && bits < 12) ++bits;
            }
            previous = code;
        }
    }

    const std::string bytes_;
    size_t firstBlock_ = 0;
    size_t cursor_ = 0;
    int disposal_ = 0;
    Area drawn_;
    std::vector<uint8_t> canvas_;
    std::vector<uint8_t> saved_;
    std::array<uint16_t, 4096> prefix_{};
    std::array<uint8_t, 4096> suffix_{};
    std::array<uint8_t, 4097> stack_{};
};
}

std::unique_ptr<FrameSource> openGif(std::string bytes) {
    auto source = std::make_unique<GifSource>(std::move(bytes));
    if (!source->open()) return nullptr;
    return source;
}
