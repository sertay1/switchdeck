#include "frame_source.hpp"
#include <webp/demux.h>

namespace {
class WebPSource : public FrameSource {
public:
    explicit WebPSource(std::string bytes) : bytes_(std::move(bytes)) {}

    bool open() {
        if (bytes_.size() < 16 || bytes_.compare(0, 4, "RIFF") != 0 || bytes_.compare(8, 4, "WEBP") != 0) return false;
        const WebPData data{reinterpret_cast<const uint8_t*>(bytes_.data()), bytes_.size()};
        std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)> demux(WebPDemux(&data), WebPDemuxDelete);
        if (!demux || !(WebPDemuxGetI(demux.get(), WEBP_FF_FORMAT_FLAGS) & ANIMATION_FLAG)) return false;
        frameCount = WebPDemuxGetI(demux.get(), WEBP_FF_FRAME_COUNT);
        loops = WebPDemuxGetI(demux.get(), WEBP_FF_LOOP_COUNT);
        const auto canvasWidth = WebPDemuxGetI(demux.get(), WEBP_FF_CANVAS_WIDTH);
        const auto canvasHeight = WebPDemuxGetI(demux.get(), WEBP_FF_CANVAS_HEIGHT);
        if (frameCount == 0 || canvasWidth < 1 || canvasWidth > 2048 || canvasHeight < 1 || canvasHeight > 2048) return false;
        width = static_cast<int>(canvasWidth);
        height = static_cast<int>(canvasHeight);

        WebPAnimDecoderOptions options{};
        if (!WebPAnimDecoderOptionsInit(&options)) return false;
        options.color_mode = MODE_RGBA;
        decoder_.reset(WebPAnimDecoderNew(&data, &options)); // Keeps pointing into bytes_.
        return decoder_ != nullptr;
    }

    bool next(AnimationFrame& out) override {
        uint8_t* pixels = nullptr;
        int timestamp = 0;
        if (!WebPAnimDecoderHasMoreFrames(decoder_.get()) ||
            !WebPAnimDecoderGetNext(decoder_.get(), &pixels, &timestamp)) return false;
        const int delay = timestamp - previousTimestamp_;
        previousTimestamp_ = timestamp;
        out.rgba.assign(pixels, pixels + static_cast<size_t>(width) * height * 4);
        out.delayMs = delay <= 10 ? 100 : delay;
        return true;
    }

    void rewind() override {
        WebPAnimDecoderReset(decoder_.get());
        previousTimestamp_ = 0;
    }

private:
    const std::string bytes_;
    std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder_{nullptr, WebPAnimDecoderDelete};
    int previousTimestamp_ = 0;
};
}

std::unique_ptr<FrameSource> openAnimatedWebP(std::string bytes) {
    auto source = std::make_unique<WebPSource>(std::move(bytes));
    if (!source->open()) return nullptr;
    return source;
}
