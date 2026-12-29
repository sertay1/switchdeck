#include "deck_state.hpp"
#include "base64.hpp"
#include <SDL2/SDL_image.h>
#include <algorithm>
#include <cmath>
#include <set>
#include <string_view>

static void applyRoundedCornersToSurface(SDL_Surface* surf, float radiusRatio) {
    if (!surf || surf->w <= 0 || surf->h <= 0) return;
    if (SDL_MUSTLOCK(surf)) SDL_LockSurface(surf);

    int w = surf->w;
    int h = surf->h;
    float radius = std::min(w, h) * radiusRatio;
    if (radius < 2.0f) {
        if (SDL_MUSTLOCK(surf)) SDL_UnlockSurface(surf);
        return;
    }

    int rCeil = static_cast<int>(std::ceil(radius)) + 1;
    Uint32* pixels = static_cast<Uint32*>(surf->pixels);
    int pitchPixels = surf->pitch / 4;

    auto processPixel = [&](int x, int y, float cx, float cy) {
        float dx = (x + 0.5f) - cx;
        float dy = (y + 0.5f) - cy;
        float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > radius - 0.5f) {
            float alphaFactor = 1.0f - (dist - (radius - 0.5f));
            if (alphaFactor < 0.0f) alphaFactor = 0.0f;
            if (alphaFactor > 1.0f) alphaFactor = 1.0f;
            Uint32 px = pixels[y * pitchPixels + x];
            Uint8 a = static_cast<Uint8>((px >> 24) & 0xFF);
            Uint8 newA = static_cast<Uint8>(a * alphaFactor);
            pixels[y * pitchPixels + x] = (px & 0x00FFFFFFu) | (static_cast<Uint32>(newA) << 24);
        }
    };

    for (int y = 0; y < std::min(rCeil, h); ++y) {
        for (int x = 0; x < std::min(rCeil, w); ++x) {
            processPixel(x, y, radius, radius);
        }
        for (int x = std::max(0, w - rCeil); x < w; ++x) {
            processPixel(x, y, w - radius, radius);
        }
    }
    for (int y = std::max(0, h - rCeil); y < h; ++y) {
        for (int x = 0; x < std::min(rCeil, w); ++x) {
            processPixel(x, y, radius, h - radius);
        }
        for (int x = std::max(0, w - rCeil); x < w; ++x) {
            processPixel(x, y, w - radius, h - radius);
        }
    }

    if (SDL_MUSTLOCK(surf)) SDL_UnlockSurface(surf);
}

SDL_Texture* DeckState::createTextureFromBytes(const uint8_t* data, size_t len, SDL_Renderer* renderer, int& outW, int& outH, bool roundCorners) {
    if (!data || len == 0 || !renderer) return nullptr;

    // Preprocess SVG payloads so nanosvg renders currentColor as white (#ffffff) and rasterizes at crisp 256x256
    std::string svgModified;
    const uint8_t* actualData = data;
    size_t actualLen = len;
    if (len < 262144) {
        std::string_view sv(reinterpret_cast<const char*>(data), len);
        size_t svgPos = sv.find("<svg");
        if (svgPos != std::string_view::npos) {
            svgModified.assign(reinterpret_cast<const char*>(data), len);
            size_t pos = 0;
            while ((pos = svgModified.find("currentColor", pos)) != std::string::npos) {
                svgModified.replace(pos, 12, "#ffffff");
                pos += 7;
            }
            size_t tagStart = svgModified.find("<svg");
            size_t tagEnd = (tagStart != std::string::npos) ? svgModified.find('>', tagStart) : std::string::npos;
            if (tagStart != std::string::npos && tagEnd != std::string::npos) {
                std::string openTag = svgModified.substr(tagStart, tagEnd - tagStart + 1);
                bool hasViewBox = (openTag.find("viewBox=") != std::string::npos);
                auto extractAttr = [&](const char* attrName) -> std::string {
                    size_t ap = openTag.find(attrName);
                    if (ap == std::string::npos) return "";
                    size_t q1 = openTag.find_first_of("\"'", ap);
                    if (q1 == std::string::npos) return "";
                    char qc = openTag[q1];
                    size_t q2 = openTag.find(qc, q1 + 1);
                    if (q2 == std::string::npos) return "";
                    return openTag.substr(q1 + 1, q2 - q1 - 1);
                };
                std::string origW = extractAttr("width=");
                std::string origH = extractAttr("height=");
                auto stripAttr = [&](std::string& tag, const char* attrName) {
                    size_t ap = tag.find(attrName);
                    if (ap == std::string::npos) return;
                    size_t q1 = tag.find_first_of("\"'", ap);
                    if (q1 == std::string::npos) return;
                    char qc = tag[q1];
                    size_t q2 = tag.find(qc, q1 + 1);
                    if (q2 == std::string::npos) return;
                    tag.erase(ap, q2 - ap + 1);
                };
                stripAttr(openTag, "width=");
                stripAttr(openTag, "height=");
                std::string inject = " width=\"256\" height=\"256\"";
                if (!hasViewBox) {
                    std::string vw = origW.empty() ? "24" : origW;
                    std::string vh = origH.empty() ? "24" : origH;
                    inject += " viewBox=\"0 0 " + vw + " " + vh + "\"";
                }
                openTag.insert(4, inject);
                svgModified.replace(tagStart, tagEnd - tagStart + 1, openTag);
            }
            actualData = reinterpret_cast<const uint8_t*>(svgModified.data());
            actualLen = svgModified.size();
        }
    }

    SDL_RWops* rw = SDL_RWFromConstMem(actualData, static_cast<int>(actualLen));
    if (!rw) return nullptr;

    SDL_Surface* surf = IMG_Load_RW(rw, 1);
    if (!surf) {
        return nullptr;
    }

    if (roundCorners) {
        SDL_Surface* argbSurf = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ARGB8888, 0);
        SDL_FreeSurface(surf);
        if (!argbSurf) return nullptr;
        surf = argbSurf;
        applyRoundedCornersToSurface(surf, 0.14f);
    }

    outW = surf->w;
    outH = surf->h;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, surf);
    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    }
    SDL_FreeSurface(surf);
    return tex;
}

SDL_Texture* DeckState::createTextureFromBase64(const std::string& b64, SDL_Renderer* renderer, int& outW, int& outH, bool roundCorners) {
    if (b64.empty() || !renderer) return nullptr;
    std::vector<uint8_t> raw = base64_decode(b64);
    if (raw.empty()) return nullptr;
    return createTextureFromBytes(raw.data(), raw.size(), renderer, outW, outH, roundCorners);
}

void DeckState::removeCachedResource(const std::string& key) {
    const auto entry = resourceCache_.find(key);
    if (entry == resourceCache_.end()) return;
    const auto releaseBorrow = [&](DeckButton& button) {
        if (button.iconTexture == entry->second.texture) {
            button.iconTexture = nullptr;
            button.iconWidth = button.iconHeight = 0;
            button.loadedResourceId.clear();
        }
    };
    for (auto& button : buttons_) releaseBorrow(button);
    for (auto& folder : folders_) {
        for (auto& widget : folder.widgets) releaseBorrow(widget);
    }
    SDL_DestroyTexture(entry->second.texture);
    resourceCacheBytes_ -= entry->second.bytes;
    resourceCache_.erase(entry);
}

bool DeckState::makeRoom(size_t bytes) {
    constexpr size_t cacheBudget = 64 * 1024 * 1024;
    if (bytes > cacheBudget) return false;
    if (resourceCacheBytes_ <= cacheBudget - bytes) return true;
    std::set<std::string> visible;
    for (const auto& button : buttons_) {
        visible.insert(button.resourceId);
        visible.insert(inlineIconKey(button));
        visible.insert(button.treeResourceIds.begin(), button.treeResourceIds.end());
    }
    while (resourceCacheBytes_ > cacheBudget - bytes) {
        auto oldest = resourceCache_.end();
        for (auto it = resourceCache_.begin(); it != resourceCache_.end(); ++it) {
            if (!visible.count(it->first) &&
                (oldest == resourceCache_.end() || it->second.insertionOrder < oldest->second.insertionOrder)) {
                oldest = it;
            }
        }
        if (oldest == resourceCache_.end()) return false;
        removeCachedResource(oldest->first);
    }
    return true;
}

// Decodes an image into the cache. Animations continue on a background thread after their first frame.
DeckState::ImageResult DeckState::cacheImage(const std::string& key, const std::string& bytes, size_t hash, SDL_Renderer* renderer) {
    removeCachedResource(key);
    CachedResource entry;
    entry.contentHash = hash;
    AnimationFrame first;
    auto source = openAnimatedWebP(bytes);
    if (!source) source = openGif(bytes);
    if (source && source->next(first)) {
        entry.width = source->width;
        entry.height = source->height;
        entry.texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, entry.width, entry.height);
        if (entry.texture) {
            SDL_SetTextureBlendMode(entry.texture, SDL_BLENDMODE_BLEND);
            SDL_UpdateTexture(entry.texture, nullptr, first.rgba.data(), entry.width * 4);
        }
    } else {
        source.reset();
        entry.texture = createTextureFromBytes(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), renderer,
                                               entry.width, entry.height);
    }
    if (!entry.texture) return ImageResult::Unreadable;

    entry.bytes = static_cast<size_t>(entry.width) * entry.height * 4;
    if (source && source->frameCount > 1 && std::max(entry.width, entry.height) <= 1024) {
        // The texture, the waiting frames and about two canvases inside the decoder.
        const size_t animatedBytes = entry.bytes * (3 + AnimationPlayer::framesAhead);
        if (makeRoom(animatedBytes)) entry.clip = animationPlayer_.play(std::move(source), first.delayMs);
        if (entry.clip) entry.bytes = animatedBytes;
    }
    if (!entry.clip && !makeRoom(entry.bytes)) {
        SDL_DestroyTexture(entry.texture);
        return ImageResult::NoRoom;
    }
    entry.insertionOrder = nextResourceOrder_++;
    resourceCacheBytes_ += entry.bytes;
    resourceCache_.emplace(key, std::move(entry));
    return ImageResult::Ready;
}

void DeckState::bindResourceIcon(DeckButton& btn) {
    btn.iconTexture = nullptr;
    btn.iconWidth = btn.iconHeight = 0;
    btn.loadedResourceId.clear();
    if (!btn.resourceId.empty()) {
        btn.iconTexture = getResourceTexture(btn.resourceId, &btn.iconWidth, &btn.iconHeight);
        if (btn.iconTexture) btn.loadedResourceId = btn.resourceId;
    }
}

std::string DeckState::inlineIconKey(const DeckButton& btn) {
    if (btn.iconBase64.empty()) return {};
    return "b64:" + (btn.widgetId.empty() ? std::to_string(btn.posY) + ":" + std::to_string(btn.posX) : btn.widgetId);
}

std::string DeckState::iconKey(const DeckButton& btn) const {
    return btn.resourceId.empty() || !resourceCache_.count(btn.resourceId) ? inlineIconKey(btn) : btn.resourceId;
}

void DeckState::bindButtonIcon(DeckButton& btn, SDL_Renderer* renderer) {
    bindResourceIcon(btn);
    if (btn.iconTexture || btn.iconBase64.empty() || !renderer) return;

    const std::string key = inlineIconKey(btn);
    const auto hash = std::hash<std::string>{}(btn.iconBase64);
    auto cached = resourceCache_.find(key);
    if (cached == resourceCache_.end() || cached->second.contentHash != hash) {
        const auto raw = base64_decode(btn.iconBase64);
        if (cacheImage(key, std::string(raw.begin(), raw.end()), hash, renderer) != ImageResult::Ready) return;
        cached = resourceCache_.find(key);
    }
    btn.iconTexture = cached->second.texture;
    btn.iconWidth = cached->second.width;
    btn.iconHeight = cached->second.height;
}

DeckState::ImageResult DeckState::setWidgetImageBytes(const std::string& resourceId, const std::string& rawBytes, SDL_Renderer* renderer) {
    if (!renderer || rawBytes.empty() || resourceId.empty()) return ImageResult::Unreadable;
    const auto needsImage = [&](const DeckButton& btn) {
        return btn.resourceId == resourceId ||
               std::find(btn.treeResourceIds.begin(), btn.treeResourceIds.end(), resourceId) != btn.treeResourceIds.end();
    };
    if (std::none_of(buttons_.begin(), buttons_.end(), needsImage)) return ImageResult::Ready;

    if (!getResourceTexture(resourceId)) {
        const auto result = cacheImage(resourceId, rawBytes, 0, renderer);
        if (result != ImageResult::Ready) return result;
    }
    for (auto& button : buttons_) {
        if (button.resourceId == resourceId) bindResourceIcon(button);
    }
    return ImageResult::Ready;
}

bool DeckState::isAnimating(const std::string& resourceId) const {
    const auto found = resourceCache_.find(resourceId);
    return found != resourceCache_.end() && found->second.clip && found->second.clip->playing();
}

SDL_Texture* DeckState::getResourceTexture(const std::string& resourceId, int* outW, int* outH, Uint64 now) const {
    if (resourceId.empty()) return nullptr;
    auto it = resourceCache_.find(resourceId);
    if (it != resourceCache_.end() && it->second.texture) {
        if (outW) *outW = it->second.width;
        if (outH) *outH = it->second.height;
        AnimationFrame frame;
        if (now > 0 && it->second.clip && it->second.clip->advance(now, frame)) {
            SDL_UpdateTexture(it->second.texture, nullptr, frame.rgba.data(), it->second.width * 4);
        }
        return it->second.texture;
    }
    return nullptr;
}

std::vector<std::pair<std::string, std::string>> DeckState::getPendingResourceRequests() const {
    std::vector<std::pair<std::string, std::string>> reqs;
    for (const auto& b : buttons_) {
        if (b.widgetId.empty()) continue;
        if (!b.resourceId.empty()) {
            if (!resourceCache_.count(b.resourceId) || !resourceCache_.at(b.resourceId).texture) {
                if (b.resourceId != b.loadedResourceId) {
                    reqs.push_back({b.widgetId, b.resourceId});
                }
            }
        }
        for (const auto& rid : b.treeResourceIds) {
            if (rid.empty() || rid == b.resourceId) continue;
            if (!resourceCache_.count(rid) || !resourceCache_.at(rid).texture) {
                reqs.push_back({b.widgetId, rid});
            }
        }
    }
    return reqs;
}
