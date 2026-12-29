#pragma once
#include "frame_source.hpp"
#include <memory>
#include <thread>

// Decodes animations a few frames ahead on one background thread, so their length does not matter.
class AnimationPlayer {
    struct Stream;
    struct Shared;

public:
    // Frames that may wait for each animation.
    static constexpr size_t framesAhead = 3;

    class Clip {
    public:
        ~Clip();
        // Returns true when a new frame has to be shown at this time.
        bool advance(uint64_t now, AnimationFrame& out);
        // False once an animation with a limited number of loops has shown its last frame.
        bool playing() const;

    private:
        friend class AnimationPlayer;
        std::shared_ptr<Shared> shared_;
        std::shared_ptr<Stream> stream_;
        uint64_t endsAt_ = 0;
        int firstDelay_ = 0;
    };

    AnimationPlayer();
    ~AnimationPlayer();
    AnimationPlayer(const AnimationPlayer&) = delete;
    AnimationPlayer& operator=(const AnimationPlayer&) = delete;

    // The caller has already taken the first frame from the source and shows it for firstDelay ms.
    std::unique_ptr<Clip> play(std::unique_ptr<FrameSource> source, int firstDelay);

private:
    static void work(const std::shared_ptr<Shared>& shared);
    std::shared_ptr<Shared> shared_;
    std::thread worker_;
};
