#include "animation_player.hpp"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <list>
#include <mutex>
#ifdef __SWITCH__
#include <switch.h>
#endif

struct AnimationPlayer::Stream {
    std::unique_ptr<FrameSource> source; // Used only by the worker.
    size_t framesInPass = 1;
    uint32_t passes = 0;
    std::deque<AnimationFrame> ready;
    bool finished = false;
};

struct AnimationPlayer::Shared {
    std::mutex mutex;
    std::condition_variable wake;
    std::list<std::shared_ptr<Stream>> streams;
    bool stopping = false;
};

AnimationPlayer::AnimationPlayer() : shared_(std::make_shared<Shared>()) {}

AnimationPlayer::~AnimationPlayer() {
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->stopping = true;
    }
    shared_->wake.notify_all();
    if (worker_.joinable()) worker_.join();
}

std::unique_ptr<AnimationPlayer::Clip> AnimationPlayer::play(std::unique_ptr<FrameSource> source, int firstDelay) {
    if (!worker_.joinable()) {
        try {
            worker_ = std::thread(work, shared_);
        } catch (...) {
            return nullptr;
        }
    }
    auto clip = std::make_unique<Clip>();
    clip->shared_ = shared_;
    clip->stream_ = std::make_shared<Stream>();
    clip->stream_->source = std::move(source);
    clip->firstDelay_ = firstDelay;
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->streams.push_back(clip->stream_);
    }
    shared_->wake.notify_all();
    return clip;
}

void AnimationPlayer::work(const std::shared_ptr<Shared>& shared) {
#ifdef __SWITCH__
    // Decode away from the core that draws the screen.
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, (1 << 1) | (1 << 2));
#endif
    std::unique_lock<std::mutex> lock(shared->mutex);
    while (true) {
        std::shared_ptr<Stream> stream;
        shared->wake.wait(lock, [&]() {
            if (shared->stopping) return true;
            const auto next = std::find_if(shared->streams.begin(), shared->streams.end(), [](const auto& candidate) {
                return !candidate->finished && candidate->ready.size() < framesAhead;
            });
            if (next == shared->streams.end()) return false;
            stream = *next;
            // Take turns, so one heavy animation does not hold up the others.
            shared->streams.splice(shared->streams.end(), shared->streams, next);
            return true;
        });
        if (shared->stopping) return;

        lock.unlock();
        AnimationFrame frame;
        bool decoded = false;
        try {
            decoded = stream->source->next(frame);
            if (decoded) {
                ++stream->framesInPass;
            } else {
                const auto loops = stream->source->loops;
                const bool playAgain = stream->framesInPass > 1 && (loops == 0 || ++stream->passes < loops);
                stream->framesInPass = 0;
                if (playAgain) {
                    stream->source->rewind();
                    decoded = stream->source->next(frame);
                    stream->framesInPass = 1;
                }
            }
        } catch (...) { // Out of memory: keep the frame that is on screen.
            decoded = false;
        }
        lock.lock();
        if (decoded) stream->ready.push_back(std::move(frame));
        else stream->finished = true;
    }
}

AnimationPlayer::Clip::~Clip() {
    if (!shared_) return;
    std::lock_guard<std::mutex> lock(shared_->mutex);
    shared_->streams.remove(stream_);
}

bool AnimationPlayer::Clip::advance(uint64_t now, AnimationFrame& out) {
    if (endsAt_ == 0) endsAt_ = now + firstDelay_;
    if (now < endsAt_) return false;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        // After a pause (hidden page, dark screen) continue from here instead of rushing to catch up.
        if (now - endsAt_ > 250) endsAt_ = now;
        while (now >= endsAt_ && !stream_->ready.empty()) {
            out = std::move(stream_->ready.front());
            stream_->ready.pop_front();
            endsAt_ += out.delayMs;
            changed = true;
        }
    }
    if (changed) shared_->wake.notify_all();
    return changed;
}

bool AnimationPlayer::Clip::playing() const {
    std::lock_guard<std::mutex> lock(shared_->mutex);
    return !stream_->finished || !stream_->ready.empty();
}
