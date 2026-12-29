#include "deck_state.hpp"
#include "widget_localization.hpp"
#include "config.hpp"
#include "http_response.hpp"
#include "slider_value.hpp"
#include "base64.hpp"
#include "animation_player.hpp"
#include "motion.hpp"
#include "server_clock.hpp"
#include <thread>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <cassert>
#include <sstream>
#include <array>
#include <chrono>
#include <cstring>
#include <charconv>
#include <optional>
#include <queue>
#include <set>
#include <mutex>
#include <filesystem>
#include <random>
using Json=nlohmann::json;
const Json emptyObject=Json::object(), emptyArray=Json::array();
struct TTF_Font {};
int TTF_FontLineSkip(TTF_Font*) {return 12;}
int TTF_FontHeight(TTF_Font*) {return 12;}
std::vector<SDL_Rect> drawn;
int iconDraws=0;
const int SDL_BLENDMODE_BLEND=1;
void SDL_SetRenderDrawBlendMode(SDL_Renderer*,int){}
void SDL_SetRenderDrawColor(SDL_Renderer*,int,int,int,int){}
void SDL_RenderFillRect(SDL_Renderer*,const SDL_Rect*){++iconDraws;}
template<class... T> void filledTrigonRGBA(T...){++iconDraws;}
template<class... T> void thickLineRGBA(T...){++iconDraws;}
template<class... T> void boxRGBA(T...){++iconDraws;}
template<class... T> void arcRGBA(T...){++iconDraws;}
void SDL_SetTextureColorMod(SDL_Texture*,int,int,int){}
void SDL_SetTextureAlphaMod(SDL_Texture*,int){}
void SDL_RenderCopy(SDL_Renderer*,SDL_Texture*,void*,SDL_Rect* r){drawn.push_back(*r);}
SDL_Texture* getCachedTextTexture(SDL_Renderer*,TTF_Font*,const std::string& t,int& w,int& h){static SDL_Texture tex;w=int(t.size())*6;h=12;return &tex;}
struct FakeUi {TTF_Font font; SDL_Renderer renderer;SDL_Renderer* renderer_=&renderer;
std::string fontFace;
TTF_Font* widgetFont(int,bool,const std::string& face={}){fontFace=face;return &font;} int getTextWidth(TTF_Font*,const std::string& t){return int(t.size())*6;}
std::string ellipsizeText(TTF_Font*,const std::string& s,int){return s;}
void drawText(TTF_Font*,const std::string&,int,int,SDL_Color,bool=false,int=0,bool=false,bool=false,bool=false);
void drawWrappedText(TTF_Font*,const std::string&,const SDL_Rect&,const std::string&,const std::string&,SDL_Color,bool=false);
void drawVectorIcon(const std::string&,int,int,int,SDL_Color);
static void drawFilledCircleAA(SDL_Renderer*,int,int,int,SDL_Color,SDL_Color={},int=0){++iconDraws;}
static void drawRoundedBox(SDL_Renderer*,const SDL_Rect&,int,SDL_Color){++iconDraws;}
static void drawRoundedBorder(SDL_Renderer*,const SDL_Rect&,int,int,SDL_Color){++iconDraws;}
};
std::string dynamicLabel(const Json&,const DeckButton&,int){return "12:00";}

Uint64 SDL_GetTicks64() { return 1000; }

std::string trimText(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    while (!s.empty() && (s.front() == '\n' || s.front() == '\r' || s.front() == ' ' || s.front() == '\t')) {
        s.erase(0, 1);
    }
    return s;
}

double DeckButton::getCurrentProgressMs(Uint64 nowTicks, bool clampToDuration) const {
    if (clampToDuration && progressDurationMs <= 0.0) return 0.0;
    double pos = progressPositionMs;
    if (progressRate != 0.0 && progressAnchorTicks > 0 && nowTicks > progressAnchorTicks) {
        double elapsedMs = static_cast<double>(nowTicks - progressAnchorTicks);
        pos += elapsedMs * progressRate;
    }
    if (pos < 0.0) pos = 0.0;
    if (clampToDuration && progressDurationMs > 0.0 && pos > progressDurationMs) {
        pos = progressDurationMs;
    }
    return pos;
}

float DeckButton::getCurrentProgressFraction(Uint64 nowTicks) const {
    if (progressDurationMs <= 0.0) return 0.0f;
    double pos = getCurrentProgressMs(nowTicks);
    float frac = static_cast<float>(pos / progressDurationMs);
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    return frac;
}

std::string DeckButton::formatDurationMs(double ms, bool roundUp) {
    if (!std::isfinite(ms) || ms < 0.0) ms = 0.0;
    const double secondsValue = std::min(ms / 1000.0, 3155760000.0);
    const auto totalSeconds = static_cast<long long>(roundUp ? std::ceil(secondsValue) : std::floor(secondsValue));
    long long hours = totalSeconds / 3600;
    long long minutes = (totalSeconds % 3600) / 60;
    long long seconds = totalSeconds % 60;
    char buf[32];
    if (hours > 0) {
        std::snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", hours, minutes, seconds);
    } else {
        std::snprintf(buf, sizeof(buf), "%lld:%02lld", minutes, seconds);
    }
    return std::string(buf);
}

bool DeckButton::countdownIsIdle() const {
    return !countdownIsRunning && !countdownIsFinished && progressRate <= 0 &&
           progressPositionMs <= 0 && (countdownConfiguredMs > 0 || progressDurationMs > 0);
}

std::string DeckButton::countdownReadout(Uint64 nowTicks) const {
    if (countdownIsIdle()) {
        const double duration = countdownConfiguredMs > 0 ? countdownConfiguredMs : progressDurationMs;
        return formatDurationMs(std::round(duration / 1000.0) * 1000.0);
    }
    // Macro Deck adds up to 999 ms for clients that display whole seconds by truncation.
    const double duration = countdownConfiguredMs > 0 && progressDurationMs >= countdownConfiguredMs &&
                            progressDurationMs - countdownConfiguredMs < 1000
        ? countdownConfiguredMs : progressDurationMs;
    return formatDurationMs(duration - getCurrentProgressMs(nowTicks), true);
}

static std::string leafId(const std::string& id) {
    size_t dot = id.find_last_of("./:");
    return (dot == std::string::npos) ? id : id.substr(dot + 1);
}

static std::string resolveWidgetText(const nlohmann::json& value, int depth = 0) {
    if (depth > 5) return {};
    if (value.is_string()) return value.get<std::string>();
    if (value.is_number()) return value.dump();
    if (value.is_array()) {
        std::string result;
        for (const auto& part : value) result += resolveWidgetText(part, depth + 1);
        return result;
    }
    if (!value.is_object()) return {};
    const auto localized = value.find("$localized");
    if (localized != value.end()) {
        auto text = localizedWidgetText(*localized);
        if (!text.empty()) return text;
    }
    for (const char* key : {"text", "fallback", "value", "$localized", "default", "literal", "content", "runs"}) {
        const auto item = value.find(key);
        if (item == value.end()) continue;
        auto text = resolveWidgetText(*item, depth + 1);
        if (!text.empty()) return text;
    }
    return {};
}

std::string widgetNodeText(const nlohmann::json& node, const nlohmann::json& properties) {
    auto text = resolveWidgetText(properties);
    if (!text.empty()) return trimText(std::move(text));
    const auto fallback = node.find("fallback");
    if (fallback == node.end() || !fallback->is_object()) return {};
    const auto fallbackProps = fallback->find("properties");
    return fallbackProps != fallback->end() ? trimText(resolveWidgetText(*fallbackProps)) : std::string{};
}

std::string widgetIconName(const nlohmann::json& props) {
    const auto icon = props.find("icon");
    if (icon != props.end() && icon->is_object()) {
        return jsonStr(*icon, "name", jsonStr(*icon, "reference", jsonStr(*icon, "id")));
    }
    return jsonStr(props, "icon", jsonStr(props, "name", jsonStr(props, "reference")));
}

static void fillWeatherDetails(const nlohmann::json& node, DeckButton& btn, bool forecast, int depth = 0) {
    if (!node.is_object() || depth > 28) return;
    static const nlohmann::json empty = nlohmann::json::object();
    const auto propsIt = node.find("properties");
    const auto& props = propsIt != node.end() && propsIt->is_object() ? *propsIt : empty;
    auto key = leafId(jsonStr(node, "id", jsonStr(node, "key")));
    std::transform(key.begin(), key.end(), key.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (key == "forecastgate" || key == "forecastdays" || key == "days" ||
        key == "hours" || key == "hourly" || key == "daily" || key == "forecastlist") forecast = true;

    if (!forecast) {
        const auto type = jsonStr(node, "type");
        const auto text = type == "ui.text" ? widgetNodeText(node, props) : std::string{};
        auto assign = [](std::string& dest, const std::string& value) {
            if (dest.empty() && !value.empty()) dest = value;
        };
        if (key == "temp" || key == "temperature" || key == "currenttemp" || key == "currenttemperature" ||
            key == "temptext" || key == "tempvalue" || key == "temperaturevalue" || key == "temperaturetext") {
            assign(btn.weatherTemp, text);
        } else if (key == "condition" || key == "conditiontext" || key == "currentcondition" ||
                   key == "conditions" || key == "conditionlabel" || key == "summary" || key == "description") {
            assign(btn.weatherCondition, text);
        } else if (key == "high" || key == "max" || key == "hightemp" || key == "maxtemp" || key == "highlabel") {
            if (!text.empty() && text.back() != ':') assign(btn.weatherHigh, text);
        } else if (key == "low" || key == "min" || key == "lowtemp" || key == "mintemp" || key == "lowlabel") {
            if (!text.empty() && text.back() != ':') assign(btn.weatherLow, text);
        } else if (key == "highlow" || key == "minmax" || key == "range" || key == "highlowtext") {
            if (text.find_first_of("0123456789") != std::string::npos) assign(btn.weatherHighLow, text);
        } else if (key == "location" || key == "locationname" || key == "city") {
            assign(btn.weatherLocation, text);
        }

        for (const auto* snapshot : {&props, &node}) {
            for (const char* field : {"weather", "snapshot", "current"}) {
                const auto nested = snapshot->find(field);
                if (nested == snapshot->end() || !nested->is_object() ||
                    (nested->contains("isAvailable") && !jsonBool(*nested, "isAvailable"))) continue;
                auto metric = [&](const char* name) {
                    auto value = nested->find(name);
                    return value == nested->end() ? std::string{} : resolveWidgetText(*value);
                };
                assign(btn.weatherTemp, metric("temperature"));
                assign(btn.weatherCondition, metric("condition"));
                assign(btn.weatherHigh, metric("high"));
                assign(btn.weatherLow, metric("low"));
                assign(btn.weatherLocation, metric("locationName"));
            }
        }
    }
    const auto children = node.find("children");
    if (children != node.end() && children->is_array()) {
        for (const auto& child : *children) fillWeatherDetails(child, btn, forecast, depth + 1);
    }
    const auto fallback = node.find("fallback");
    if (fallback != node.end()) fillWeatherDetails(*fallback, btn, forecast, depth + 1);
}

const nlohmann::json* selectResponsiveChild(const nlohmann::json& node, double widthCells, double heightCells) {
    if (!node.contains("children") || !node["children"].is_array() || node["children"].empty()) {
        return nullptr;
    }
    const auto& children = node["children"];
    if (!node.contains("properties") || !node["properties"].is_object()) {
        return &children[0];
    }
    const auto& props = node["properties"];
    if (!props.contains("variants") || !props["variants"].is_array()) {
        return &children[0];
    }
    const auto& variants = props["variants"];
    const double w = std::max(0.001, widthCells);
    const double h = std::max(0.001, heightCells);
    double aspect = w / h;
    const double eps = 1e-4;

    for (size_t i = 0; i < variants.size() && (i + 1) < children.size(); ++i) {
        const auto& cond = variants[i];
        if (!cond.is_object()) continue;
        bool match = true;
        if (cond.contains("minWidth") && cond["minWidth"].is_number()) {
            if (w < cond["minWidth"].get<double>() - eps) match = false;
        }
        if (match && cond.contains("maxWidth") && cond["maxWidth"].is_number()) {
            if (w >= cond["maxWidth"].get<double>() - eps) match = false;
        }
        if (match && cond.contains("minHeight") && cond["minHeight"].is_number()) {
            if (h < cond["minHeight"].get<double>() - eps) match = false;
        }
        if (match && cond.contains("maxHeight") && cond["maxHeight"].is_number()) {
            if (h >= cond["maxHeight"].get<double>() - eps) match = false;
        }
        if (match && cond.contains("minAspect") && cond["minAspect"].is_number()) {
            if (aspect < cond["minAspect"].get<double>() - eps) match = false;
        }
        if (match && cond.contains("maxAspect") && cond["maxAspect"].is_number()) {
            if (aspect >= cond["maxAspect"].get<double>() - eps) match = false;
        }
        if (match) {
            return &children[i + 1];
        }
    }
    return &children[0];
}

std::string formatClockDate(const std::tm& date, const std::string& format, int language) {
    char output[96]{};
    const char* pattern = nullptr;
    if (format == "date-iso") pattern = "%Y-%m-%d";
    else if (format == "date-day-first") pattern = "%d/%m/%y";
    else if (format == "date-month-first") pattern = "%m/%d/%y";
    else if (language == 1) pattern = format == "date-long" ? "%A, %B %d" : "%a, %b %d";
    if (pattern) {
        std::strftime(output, sizeof(output), pattern, &date);
        return output;
    }

    static constexpr const char* months[] = {u8"Ocak", u8"\u015eubat", u8"Mart", u8"Nisan", u8"May\u0131s",
        u8"Haziran", u8"Temmuz", u8"A\u011fustos", u8"Eyl\u00fcl", u8"Ekim", u8"Kas\u0131m", u8"Aral\u0131k"};
    static constexpr const char* shortMonths[] = {u8"Oca", u8"\u015eub", u8"Mar", u8"Nis", u8"May", u8"Haz",
        u8"Tem", u8"A\u011fu", u8"Eyl", u8"Eki", u8"Kas", u8"Ara"};
    static constexpr const char* days[] = {u8"Pazar", u8"Pazartesi", u8"Sal\u0131",
        u8"\u00c7ar\u015famba", u8"Per\u015fembe", u8"Cuma", u8"Cumartesi"};
    static constexpr const char* shortDays[] = {u8"Paz", u8"Pzt", u8"Sal", u8"\u00c7ar", u8"Per", u8"Cum", u8"Cmt"};
    const int month = std::clamp(date.tm_mon, 0, 11);
    const int day = std::clamp(date.tm_wday, 0, 6);
    const bool full = format == "date-long";
    return std::to_string(date.tm_mday) + " " + (full ? months[month] : shortMonths[month]) +
           " " + (full ? days[day] : shortDays[day]);
}

void FakeUi::drawText(TTF_Font* font, const std::string& text, int x, int y, SDL_Color color, bool center, int maxWidth, bool rightAlign, bool dropShadow, bool vCenter) {
    if (!font || text.empty() || !renderer_) return;

    std::string displayStr = (maxWidth > 0) ? ellipsizeText(font, text, maxWidth) : text;
    if (displayStr.empty()) return;

    int texW = 0, texH = 0;
    SDL_Texture* tex = getCachedTextTexture(renderer_, font, displayStr, texW, texH);
    if (!tex || texW <= 0 || texH <= 0) return;

    int drawX = x;
    int drawY = y;
    if (center) {
        drawX = x - texW / 2;
        drawY = y - texH / 2;
    } else if (rightAlign) {
        drawX = x - texW;
    }
    if (vCenter && !center) {
        drawY = y - texH / 2;
    }

    if (dropShadow) {
        SDL_SetTextureColorMod(tex, 0, 0, 0);
        SDL_SetTextureAlphaMod(tex, static_cast<Uint8>(color.a * 0.72f));
        SDL_Rect shDst = { drawX + 1, drawY + 2, texW, texH };
        SDL_RenderCopy(renderer_, tex, nullptr, &shDst);
    }

    SDL_SetTextureColorMod(tex, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(tex, color.a);
    SDL_Rect dst = { drawX, drawY, texW, texH };
    SDL_RenderCopy(renderer_, tex, nullptr, &dst);
}

void FakeUi::drawWrappedText(TTF_Font* font, const std::string& text, const SDL_Rect& area, const std::string& vPos, const std::string& hAlign, SDL_Color color, bool dropShadow) {
    if (!font || text.empty() || area.w <= 8 || area.h <= 8) return;

    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string paragraph;
    while (std::getline(stream, paragraph, '\n')) {
        std::istringstream wordStream(paragraph);
        std::string word;
        std::string currentLine;
        while (wordStream >> word) {
            std::string testLine = currentLine.empty() ? word : (currentLine + " " + word);
            if (getTextWidth(font, testLine) <= area.w) {
                currentLine = testLine;
            } else {
                if (!currentLine.empty()) {
                    lines.push_back(currentLine);
                    currentLine = word;
                } else {
                    lines.push_back(ellipsizeText(font, word, area.w));
                    currentLine.clear();
                }
            }
        }
        if (!currentLine.empty()) {
            lines.push_back(currentLine);
        }
    }

    if (lines.empty()) return;

    int lineH = TTF_FontLineSkip(font);
    if (lineH <= 0) lineH = 20;
    int maxLines = std::max(1, area.h / lineH);
    if (static_cast<int>(lines.size()) > maxLines) {
        lines.resize(maxLines);
        lines.back() = ellipsizeText(font, lines.back() + "...", area.w);
    }

    int totalH = static_cast<int>(lines.size()) * lineH;
    int startY = area.y + (area.h - totalH) / 2;
    if (vPos == "top") {
        startY = area.y + 2;
    } else if (vPos == "bottom") {
        startY = area.y + area.h - totalH - 2;
    }

    for (size_t i = 0; i < lines.size(); ++i) {
        int y = startY + static_cast<int>(i) * lineH + lineH / 2;
        if (hAlign == "left") {
            drawText(font, lines[i], area.x, y, color, false, area.w, false, dropShadow, true);
        } else if (hAlign == "right") {
            drawText(font, lines[i], area.x + area.w, y, color, false, area.w, true, dropShadow, true);
        } else {
            drawText(font, lines[i], area.x + area.w / 2, y, color, true, area.w, false, dropShadow);
        }
    }
}

void FakeUi::drawVectorIcon(const std::string& iconName, int cx, int cy, int size, SDL_Color color) {
    if (!renderer_) return;

    const auto named = [&](const std::string& name) {
        return iconName == name || iconName == "player-" + name ||
               iconName == "player-" + name + "-filled";
    };
    const bool previous = named("track-prev") || named("skip-back") || named("previous") || named("skip-previous");
    const bool next = named("track-next") || named("skip-forward") || named("next") || named("skip-next");
    if (named("play") || named("pause") || previous || next) {
        if (size < 3) return;
        const int half = std::max(2, size / 3);
        const int stroke = std::max(1, size / 8);
        SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
        if (named("pause")) {
            const SDL_Rect left{cx - half, cy - half, stroke * 2, half * 2};
            const SDL_Rect right{cx + half - stroke * 2, cy - half, stroke * 2, half * 2};
            SDL_RenderFillRect(renderer_, &left);
            SDL_RenderFillRect(renderer_, &right);
        } else {
            const int direction = previous ? -1 : 1;
            const int side = cx - direction * half;
            const int tip = cx + direction * half;
            filledTrigonRGBA(renderer_, side, cy - half, side, cy + half, tip, cy,
                             color.r, color.g, color.b, color.a);
            if (previous || next) {
                const SDL_Rect bar{tip - (previous ? stroke : 0), cy - half, stroke, half * 2};
                SDL_RenderFillRect(renderer_, &bar);
            }
        }
        return;
    }

    if (iconName == "settings") {
        int rOuter = size / 2;
        int rInner = std::max(3, size / 4);
        for (int i = 0; i < 4; ++i) {
            double angle = i * (3.14159265 / 4.0);
            int x1 = cx + static_cast<int>(std::round(std::cos(angle) * (rOuter + 2)));
            int y1 = cy + static_cast<int>(std::round(std::sin(angle) * (rOuter + 2)));
            int x2 = cx - static_cast<int>(std::round(std::cos(angle) * (rOuter + 2)));
            int y2 = cy - static_cast<int>(std::round(std::sin(angle) * (rOuter + 2)));
            thickLineRGBA(renderer_, x1, y1, x2, y2, 3, color.r, color.g, color.b, color.a);
        }
        drawFilledCircleAA(renderer_, cx, cy, rOuter - 1, color);
        drawFilledCircleAA(renderer_, cx, cy, rInner, {26, 26, 26, 255});
    } else if (iconName == "refresh") {
        int r = size / 2;
        arcRGBA(renderer_, cx, cy, r, 35, 330, color.r, color.g, color.b, color.a);
        arcRGBA(renderer_, cx, cy, r - 1, 35, 330, color.r, color.g, color.b, color.a);
        filledTrigonRGBA(renderer_, cx + r - 3, cy - 5, cx + r + 3, cy - 5, cx + r, cy + 1, color.r, color.g, color.b, color.a);
    } else if (iconName == "back") {
        int s = size / 2;
        thickLineRGBA(renderer_, cx + s / 2, cy - s, cx - s / 2, cy, 2, color.r, color.g, color.b, color.a);
        thickLineRGBA(renderer_, cx - s / 2, cy, cx + s / 2, cy + s, 2, color.r, color.g, color.b, color.a);
        thickLineRGBA(renderer_, cx - s / 2, cy, cx + s, cy, 2, color.r, color.g, color.b, color.a);
    } else if (iconName == "folder") {
        SDL_Rect body = { cx - size / 2, cy - size / 3 + 3, size, (size * 2) / 3 };
        SDL_Rect tab  = { cx - size / 2, cy - size / 3 - 2, size / 2 - 2, 7 };
        drawRoundedBox(renderer_, tab, 3, color);
        drawRoundedBox(renderer_, body, 4, color);
    } else if (iconName == "music") {
        int r = std::max(3, size / 4);
        drawFilledCircleAA(renderer_, cx - r, cy + r, r, color);
        thickLineRGBA(renderer_, cx, cy + r, cx, cy - size / 2, 2, color.r, color.g, color.b, color.a);
        thickLineRGBA(renderer_, cx, cy - size / 2, cx + r + 2, cy - size / 3, 3, color.r, color.g, color.b, color.a);
    } else if (iconName == "cpu") {
        int coreSz = std::max(6, (size * 3) / 5);
        SDL_Rect core = { cx - coreSz / 2, cy - coreSz / 2, coreSz, coreSz };
        drawRoundedBox(renderer_, core, 2, color);
        drawRoundedBorder(renderer_, core, 2, 1, {255, 255, 255, 160});
        int pinLen = std::max(2, size / 7);
        int step = std::max(2, coreSz / 3);
        for (int p = -coreSz / 3; p <= coreSz / 3; p += step) {
            thickLineRGBA(renderer_, cx + p, core.y - pinLen, cx + p, core.y, 1, color.r, color.g, color.b, color.a);
            thickLineRGBA(renderer_, cx + p, core.y + core.h, cx + p, core.y + core.h + pinLen, 1, color.r, color.g, color.b, color.a);
            thickLineRGBA(renderer_, core.x - pinLen, cy + p, core.x, cy + p, 1, color.r, color.g, color.b, color.a);
            thickLineRGBA(renderer_, core.x + core.w, cy + p, core.x + core.w + pinLen, cy + p, 1, color.r, color.g, color.b, color.a);
        }
    } else if (iconName == "ram") {
        int w = size;
        int h = std::max(6, (size * 5) / 10);
        SDL_Rect stick = { cx - w / 2, cy - h / 2, w, h };
        drawRoundedBox(renderer_, stick, 2, color);
        int chipW = std::max(2, w / 5);
        int chipH = std::max(3, h - 4);
        int step = std::max(3, w / 3);
        for (int offset = -w / 3; offset <= w / 3; offset += step) {
            SDL_Rect chip = { cx + offset - chipW / 2, cy - chipH / 2, chipW, chipH };
            drawRoundedBox(renderer_, chip, 1, {25, 30, 42, 255});
        }
        thickLineRGBA(renderer_, stick.x + 2, stick.y + stick.h, stick.x + w - 2, stick.y + stick.h, 2, 234, 179, 8, 220);
    } else if (iconName == "gpu") {
        int w = size;
        int h = std::max(7, (size * 6) / 10);
        SDL_Rect card = { cx - w / 2 + 2, cy - h / 2, w - 4, h };
        drawRoundedBox(renderer_, card, 2, color);
        thickLineRGBA(renderer_, card.x - 2, card.y - 2, card.x - 2, card.y + h + 2, 2, 200, 210, 225, 255);
        int fanR = std::max(3, h / 3);
        drawFilledCircleAA(renderer_, cx, cy, fanR, {20, 25, 35, 255});
        drawFilledCircleAA(renderer_, cx, cy, 2, color);
        thickLineRGBA(renderer_, card.x + 4, card.y + h, card.x + w / 2, card.y + h, 2, 234, 179, 8, 220);
    } else if (iconName == "battery-charging" || iconName == "zap") {
        const int x = std::max(2, size / 4);
        const int y = std::max(3, size / 2);
        if (iconName == "battery-charging") {
            drawRoundedBorder(renderer_, {cx - size / 2, cy - y * 2 / 3, size - 1, y * 4 / 3}, 2, 1, color);
        }
        filledTrigonRGBA(renderer_, cx + 1, cy - y, cx - x, cy + 1, cx + x, cy + 1,
                         color.r, color.g, color.b, color.a);
        filledTrigonRGBA(renderer_, cx - 1, cy + y, cx + x, cy - 1, cx - x, cy - 1,
                         color.r, color.g, color.b, color.a);
    } else if (iconName == "battery") {
        int bw = std::max(8, (size * 7) / 10);
        int bh = std::max(6, (size * 4) / 9);
        SDL_Rect body = { cx - bw / 2, cy - bh / 2, bw, bh };
        drawRoundedBorder(renderer_, body, 2, 2, color);
        SDL_Rect fill = { body.x + 3, body.y + 3, std::max(2, (bw - 6) * 2 / 3), std::max(2, bh - 6) };
        drawRoundedBox(renderer_, fill, 1, color);
        boxRGBA(renderer_, body.x + bw, cy - 2, body.x + bw + 2, cy + 2, color.r, color.g, color.b, color.a);
    } else if (iconName.find("mouse") != std::string::npos) {
        int mw = std::max(8, size / 2);
        int mh = std::max(10, (size * 4) / 5);
        drawRoundedBorder(renderer_, {cx - mw / 2, cy - mh / 2, mw, mh}, mw / 2, 2, color);
        thickLineRGBA(renderer_, cx, cy - mh / 2 + 2, cx, cy - 1, 2, color.r, color.g, color.b, color.a);
    } else if (iconName == "device-laptop" || iconName == "device-desktop") {
        const int w = std::max(6, size - 2);
        const int h = std::max(4, size * 3 / 5);
        drawRoundedBorder(renderer_, {cx - w / 2, cy - h / 2 - 1, w, h}, 2, 1, color);
        const int foot = iconName == "device-laptop" ? size / 2 : size / 4;
        if (iconName == "device-desktop")
            thickLineRGBA(renderer_, cx, cy + h / 2 - 1, cx, cy + h / 2 + 2, 1, color.r, color.g, color.b, color.a);
        thickLineRGBA(renderer_, cx - foot, cy + h / 2 + 2, cx + foot, cy + h / 2 + 2, 2,
                      color.r, color.g, color.b, color.a);
    } else if (iconName == "device-watch") {
        const int w = std::max(5, size * 3 / 5);
        drawRoundedBorder(renderer_, {cx - w / 2, cy - w / 2, w, w}, 2, 1, color);
        thickLineRGBA(renderer_, cx, cy - size / 2, cx, cy - w / 2, 2, color.r, color.g, color.b, color.a);
        thickLineRGBA(renderer_, cx, cy + w / 2, cx, cy + size / 2, 2, color.r, color.g, color.b, color.a);
    } else if (iconName == "device-speaker") {
        const int w = std::max(5, size * 3 / 5);
        drawRoundedBorder(renderer_, {cx - w / 2, cy - size / 2, w, size}, 2, 1, color);
        drawFilledCircleAA(renderer_, cx, cy - size / 4, 1, color);
        drawFilledCircleAA(renderer_, cx, cy + size / 5, std::max(1, w / 4), color);
    } else if (iconName.find("headphone") != std::string::npos) {
        int r = std::max(5, size / 3);
        arcRGBA(renderer_, cx, cy, r, 180, 360, color.r, color.g, color.b, color.a);
        arcRGBA(renderer_, cx, cy, r - 1, 180, 360, color.r, color.g, color.b, color.a);
        drawRoundedBox(renderer_, {cx - r - 2, cy - 1, 4, 7}, 2, color);
        drawRoundedBox(renderer_, {cx + r - 2, cy - 1, 4, 7}, 2, color);
    } else if (iconName.find("gamepad") != std::string::npos || iconName.find("controller") != std::string::npos) {
        int gw = std::max(10, (size * 4) / 5);
        int gh = std::max(6, size / 2);
        drawRoundedBox(renderer_, {cx - gw / 2, cy - gh / 2, gw, gh}, 4, color);
        drawFilledCircleAA(renderer_, cx - gw / 4, cy, 2, {20, 24, 32, 255});
        drawFilledCircleAA(renderer_, cx + gw / 4, cy, 2, {20, 24, 32, 255});
    } else if (iconName.find("keyboard") != std::string::npos) {
        int kw = std::max(10, (size * 4) / 5);
        int kh = std::max(6, size / 2);
        drawRoundedBorder(renderer_, {cx - kw / 2, cy - kh / 2, kw, kh}, 2, 2, color);
        boxRGBA(renderer_, cx - kw / 3, cy + 1, cx + kw / 3, cy + 2, color.r, color.g, color.b, color.a);
    } else if (iconName.find("phone") != std::string::npos || iconName.find("tablet") != std::string::npos || iconName.find("watch") != std::string::npos) {
        int pw = std::max(7, size / 2);
        int ph = std::max(10, (size * 4) / 5);
        drawRoundedBorder(renderer_, {cx - pw / 2, cy - ph / 2, pw, ph}, 2, 2, color);
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
}

static void copyRuntimeState(const DeckButton& src, DeckButton& dst) {
    if (!src.sessionId.empty()) dst.sessionId = src.sessionId;
    if (src.revision > 0) dst.revision = src.revision;
    if (!src.uiTree.is_null()) dst.uiTree = src.uiTree;
    if (!src.primaryNodeId.empty()) dst.primaryNodeId = src.primaryNodeId;
    if (!src.primaryNodeEvents.empty()) dst.primaryNodeEvents = src.primaryNodeEvents;
    if (!src.sliderNodeId.empty()) dst.sliderNodeId = src.sliderNodeId;
    if (!src.subButtons.empty()) dst.subButtons = src.subButtons;
    if (!src.treeResourceIds.empty()) dst.treeResourceIds = src.treeResourceIds;

    // Slider state
    dst.sliderLevel = src.sliderLevel;
    dst.visualSliderLevel = src.visualSliderLevel;
    if (dst.sliderShowValue && !src.sliderValueText.empty()) dst.sliderValueText = src.sliderValueText;
    dst.lastLocalSlideTick = src.lastLocalSlideTick;
    dst.sliderIsVertical = src.sliderIsVertical;

    // Progress / Timeline state
    dst.progressPositionMs = src.progressPositionMs;
    dst.progressDurationMs = src.progressDurationMs;
    dst.progressRate = src.progressRate;
    dst.progressAnchorStr = src.progressAnchorStr;
    dst.progressAnchorOffsetMs = src.progressAnchorOffsetMs;
    dst.progressAnchorTicks = src.progressAnchorTicks;

    // Countdown state
    dst.countdownRingLevel = src.countdownRingLevel;
    dst.countdownIsFinished = src.countdownIsFinished;
    dst.countdownIsPaused = src.countdownIsPaused;
    dst.countdownIsRunning = src.countdownIsRunning;
    if (!src.countdownTimeText.empty()) dst.countdownTimeText = src.countdownTimeText;
    if (!src.countdownCaption.empty()) dst.countdownCaption = src.countdownCaption;

    // Stopwatch state
    if (!src.stopwatchTimeText.empty()) dst.stopwatchTimeText = src.stopwatchTimeText;
    dst.stopwatchIsRunning = src.stopwatchIsRunning;
    dst.stopwatchIsPaused = src.stopwatchIsPaused;

    // Weather state
    if (!src.weatherTemp.empty()) dst.weatherTemp = src.weatherTemp;
    if (!src.weatherCondition.empty()) dst.weatherCondition = src.weatherCondition;
    if (!src.weatherLocation.empty()) dst.weatherLocation = src.weatherLocation;
    if (!src.weatherHighLow.empty()) dst.weatherHighLow = src.weatherHighLow;
    if (!src.weatherForecast.empty()) dst.weatherForecast = src.weatherForecast;
    if (!src.weatherStyle.empty()) dst.weatherStyle = src.weatherStyle;

    // Gauges state
    if (!src.gauges.empty()) dst.gauges = src.gauges;
    dst.gaugeIsArc = src.gaugeIsArc;

    // Battery state
    dst.batteryLevel = src.batteryLevel;
    dst.batteryIsCharging = src.batteryIsCharging;
    if (!src.batteryText.empty()) dst.batteryText = src.batteryText;
    if (!src.batteryStateText.empty()) dst.batteryStateText = src.batteryStateText;
    if (!src.batteryDevices.empty()) dst.batteryDevices = src.batteryDevices;

    // Calendar state
    if (!src.calendarMonthText.empty()) dst.calendarMonthText = src.calendarMonthText;
    if (!src.calendarDayText.empty()) dst.calendarDayText = src.calendarDayText;
    if (!src.calendarWeekdayText.empty()) dst.calendarWeekdayText = src.calendarWeekdayText;
    if (!src.calendarAgendaHeading.empty()) dst.calendarAgendaHeading = src.calendarAgendaHeading;
    if (!src.calendarEvents.empty()) dst.calendarEvents = src.calendarEvents;
    if (!src.calendarNextDate.empty()) dst.calendarNextDate = src.calendarNextDate;
    if (!src.calendarNextTitle.empty()) dst.calendarNextTitle = src.calendarNextTitle;
    if (!src.calendarNextWhen.empty()) dst.calendarNextWhen = src.calendarNextWhen;
    if (!src.calendarNextLocation.empty()) dst.calendarNextLocation = src.calendarNextLocation;

    // MusicPlayer state
    if (!src.musicCoverStyle.empty()) dst.musicCoverStyle = src.musicCoverStyle;
    if (!src.musicProviderName.empty()) dst.musicProviderName = src.musicProviderName;
    if (!src.musicSourceName.empty()) dst.musicSourceName = src.musicSourceName;
    if (!src.musicBadgeText.empty()) dst.musicBadgeText = src.musicBadgeText;
    if (!src.musicTitle.empty()) dst.musicTitle = src.musicTitle;
    if (!src.musicArtist.empty()) dst.musicArtist = src.musicArtist;
    if (!src.musicAlbum.empty()) dst.musicAlbum = src.musicAlbum;
    dst.musicIsPlaying = src.musicIsPlaying;
    dst.musicIsPaused = src.musicIsPaused;
    dst.musicHasWarning = src.musicHasWarning;
    dst.musicHasTrack = src.musicHasTrack;

    // Accent / Colors
    if (src.hasAccentColor) {
        dst.hasAccentColor = true;
        dst.accentR = src.accentR;
        dst.accentG = src.accentG;
        dst.accentB = src.accentB;
    }

    // Graph history
    if (!src.graphHistory.empty()) dst.graphHistory = src.graphHistory;

    // Resource & Textures
    if (dst.resourceId.empty() && !src.resourceId.empty()) dst.resourceId = src.resourceId;
    if (!src.loadedResourceId.empty()) dst.loadedResourceId = src.loadedResourceId;
}

static std::optional<std::array<int, 3>> parseReleaseVersion(const std::string& tag) {
    std::array<int, 3> version{};
    const char* part = tag.data() + (!tag.empty() && tag.front() == 'v');
    const char* end = tag.data() + tag.size();
    for (size_t i = 0; i < version.size(); ++i) {
        const auto result = std::from_chars(part, end, version[i]);
        if (result.ec != std::errc{} || version[i] < 0) return std::nullopt;
        if (i + 1 == version.size()) return result.ptr == end ? std::optional{version} : std::nullopt;
        if (result.ptr == end || *result.ptr != '.') return std::nullopt;
        part = result.ptr + 1;
    }
    return std::nullopt;
}


struct TestTimeout { long tv_sec, tv_usec; };
constexpr int SOL_SOCKET = 0, SO_RCVTIMEO = 0;
void setsockopt(int, int, int, const void*, size_t) {}
std::string serverBytes;
int readSocket(int, char* data, size_t requested, int) {
    const auto count = std::min(requested, serverBytes.size());
    std::memcpy(data, serverBytes.data(), count);
    serverBytes.erase(0, count);
    return static_cast<int>(count);
}
struct ConnectionTest {
    bool running_ = true, awaitingPong_ = true;
    uint64_t pingSequence_ = 1;
    int pingMs_ = -1;
    std::array<int, 3> pingSamples_{};
    size_t nextPingSample_ = 0;
    std::chrono::steady_clock::time_point lastPingSentTime_;
    bool sendFrame(int, uint8_t, const uint8_t*, size_t) { return true; }
    bool readFrame(int, std::string&, int);
    void pong(uint64_t sequence, int millisecondsAgo) {
        serverBytes = {char(0x8A), char(sizeof(sequence))};
        serverBytes.append(reinterpret_cast<const char*>(&sequence), sizeof(sequence));
        lastPingSentTime_ = std::chrono::steady_clock::now() - std::chrono::milliseconds(millisecondsAgo);
        std::string message;
        assert(readFrame(0, message, 0) && message.empty());
    }
};

bool ConnectionTest::readFrame(int sock, std::string& outMessage, int headerTimeoutMs) {
    outMessage.clear();
    constexpr size_t maxMessageBytes = 4 * 1024 * 1024;
    TestTimeout headerTimeout{headerTimeoutMs / 1000, (headerTimeoutMs % 1000) * 1000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &headerTimeout, sizeof(headerTimeout));
    uint8_t header[2];
    if (readSocket(sock, reinterpret_cast<char*>(header), 1, 0) != 1) return false;

    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::seconds(3);
    const auto receiveExact = [&](void* destination, size_t remaining) {
        auto* bytes = static_cast<char*>(destination);
        while (remaining > 0 && running_) {
            const auto us = std::chrono::duration_cast<std::chrono::microseconds>(deadline - Clock::now()).count();
            if (us <= 0) return false;
            TestTimeout timeout{static_cast<long>(us / 1000000), static_cast<long>(us % 1000000)};
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
            const auto received = readSocket(sock, bytes, remaining, 0);
            if (received <= 0) return false;
            bytes += received;
            remaining -= static_cast<size_t>(received);
        }
        return remaining == 0;
    };
    if (!receiveExact(header + 1, 1)) return false;

    uint8_t messageOpcode = 0;
    while (running_) {
        const bool final = (header[0] & 0x80) != 0;
        const uint8_t opcode = header[0] & 0x0F;
        const bool control = (opcode & 0x08) != 0;
        if ((header[0] & 0x70) || (header[1] & 0x80)) return false;
        uint64_t length = header[1] & 0x7F;
        if (control && (!final || length > 125)) return false;
        if (length >= 126) {
            const size_t extendedSize = length == 126 ? 2 : 8;
            uint8_t extended[8];
            if (!receiveExact(extended, extendedSize)) return false;
            length = 0;
            for (size_t i = 0; i < extendedSize; ++i) length = (length << 8) | extended[i];
            if (length < (extendedSize == 2 ? 126 : 65536)) return false;
        }

        if (control) {
            uint8_t payload[125];
            if (!receiveExact(payload, static_cast<size_t>(length))) return false;
            if (opcode == 0x8) {
                if (length != 1) sendFrame(sock, 0x8, payload, static_cast<size_t>(length));
                return false;
            }
            if (opcode == 0x9) {
                if (!sendFrame(sock, 0xA, payload, static_cast<size_t>(length))) return false;
            } else if (opcode == 0xA) {
                if (awaitingPong_ && length == sizeof(pingSequence_) &&
                    std::memcmp(payload, &pingSequence_, sizeof(pingSequence_)) == 0) {
                    awaitingPong_ = false;
                    const auto rtt = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - lastPingSentTime_).count();
                    const int sample = std::max(1, static_cast<int>(rtt));
                    if (pingSamples_[0] == 0) pingSamples_.fill(sample);
                    pingSamples_[nextPingSample_] = sample;
                    nextPingSample_ = (nextPingSample_ + 1) % pingSamples_.size();
                    auto ordered = pingSamples_;
                    std::sort(ordered.begin(), ordered.end());
                    pingMs_ = ordered[1];
                }
            } else {
                return false;
            }
            if (messageOpcode == 0) return true;
        } else {
            if (opcode == 0x1 || opcode == 0x2) {
                if (messageOpcode != 0) return false;
                messageOpcode = opcode;
            } else if (opcode != 0 || messageOpcode == 0) {
                return false;
            }
            if (length > maxMessageBytes - outMessage.size()) return false;
            const auto offset = outMessage.size();
            outMessage.resize(offset + static_cast<size_t>(length));
            if (!receiveExact(outMessage.data() + offset, static_cast<size_t>(length))) return false;
            if (final) {
                if (messageOpcode == 0x2) outMessage.clear();
                return true;
            }
        }
        if (!receiveExact(header, sizeof(header))) return false;
    }
    return false;
}


struct WidgetConnectionTest {
    enum class WsState { Connected };
    WsState state_ = WsState::Connected;
    struct WidgetSessionAttempt {
        std::string requestId;
        std::chrono::steady_clock::time_point deadline;
    };
    std::set<std::string> displayedWidgets_;
    std::map<std::string, WidgetSessionAttempt> widgetSessionAttempts_;
    std::map<std::string, std::string> sessionToWidget_;
    std::queue<std::string> outgoingQueue_, incomingQueue_;
    std::mutex queueMutex_;
    uint64_t reqSeq_ = 0;
    void syncWidgetSessions();
    void queueSessionAttach(const std::string&, const std::string&);
    void queueSessionClose(const std::string&);
    void retryWidgetSession(const std::string&, const std::string&);
    void resyncWidgetSession(const std::string&);
    bool hasWidgetSession(const std::string&);
    bool handleUiSessionMessage(const Json&);
    bool isConnected() const { return true; }
    std::string actionError;
    void reportActionError(const std::string& error) { actionError = error; }
    void sendUiEvent(const std::string&, const std::string&, const std::string&, const Json&, int);
    Json nextRequest() {
        assert(!outgoingQueue_.empty());
        auto request = Json::parse(outgoingQueue_.front());
        outgoingQueue_.pop();
        return request;
    }
    void expire(const std::string& widget) { widgetSessionAttempts_.at(widget).deadline = {}; }
};

void WidgetConnectionTest::syncWidgetSessions() {
    const auto now = std::chrono::steady_clock::now();
    std::set<std::string> sessions;
    for (auto it = sessionToWidget_.begin(); it != sessionToWidget_.end();) {
        const auto attempt = widgetSessionAttempts_.find(it->second);
        if (attempt != widgetSessionAttempts_.end() && now >= attempt->second.deadline) {
            const auto sessionId = it->first;
            const auto widgetId = it->second;
            ++it;
            retryWidgetSession(widgetId, sessionId);
        } else {
            sessions.insert(it->second);
            ++it;
        }
    }
    for (auto it = widgetSessionAttempts_.begin(); it != widgetSessionAttempts_.end();) {
        if (!displayedWidgets_.count(it->first) || now >= it->second.deadline) {
            it = widgetSessionAttempts_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& widgetId : displayedWidgets_) {
        if (widgetId.empty() || sessions.count(widgetId) || widgetSessionAttempts_.count(widgetId)) continue;
        const std::string id = "open-" + std::to_string(++reqSeq_);
        widgetSessionAttempts_[widgetId] = {id, now + std::chrono::seconds(5)};
        nlohmann::json request = {
            {"protocolVersion", 1}, {"kind", "request"}, {"type", "OpenWidgetUiSession"}, {"id", id},
            {"payload", nlohmann::json::array({{{"widgetId", widgetId}}})}
        };
        outgoingQueue_.push(request.dump());
    }
}

void WidgetConnectionTest::queueSessionAttach(const std::string& widgetId, const std::string& sessionId) {
    const std::string id = "attach-" + std::to_string(++reqSeq_);
    widgetSessionAttempts_[widgetId] = {id, std::chrono::steady_clock::now() + std::chrono::seconds(5)};
    nlohmann::json request = {
        {"protocolVersion", 1}, {"kind", "request"}, {"type", "AttachUiSession"}, {"id", id},
        {"payload", nlohmann::json::array({{{"sessionId", sessionId}}})}
    };
    outgoingQueue_.push(request.dump());
}

void WidgetConnectionTest::queueSessionClose(const std::string& sessionId) {
    nlohmann::json request = {
        {"protocolVersion", 1}, {"kind", "request"}, {"type", "CloseUiSession"},
        {"id", "close-" + std::to_string(++reqSeq_)}, {"payload", nlohmann::json::array({sessionId})}
    };
    outgoingQueue_.push(request.dump());
}

void WidgetConnectionTest::retryWidgetSession(const std::string& widgetId, const std::string& sessionId) {
    if (!sessionId.empty()) {
        queueSessionClose(sessionId);
        sessionToWidget_.erase(sessionId);
        const nlohmann::json ended = {{"_internal", "MD3_WIDGET_SESSION_ENDED"}, {"sessionId", sessionId}};
        incomingQueue_.push(ended.dump());
    }
    widgetSessionAttempts_[widgetId] = {{}, std::chrono::steady_clock::now() + std::chrono::seconds(2)};
}

void WidgetConnectionTest::resyncWidgetSession(const std::string& sessionId) {
    std::lock_guard<std::mutex> lock(queueMutex_);
    const auto session = sessionToWidget_.find(sessionId);
    if (state_ != WsState::Connected || session == sessionToWidget_.end() ||
        widgetSessionAttempts_.count(session->second)) return;
    queueSessionAttach(session->second, sessionId);
}

bool WidgetConnectionTest::hasWidgetSession(const std::string& widgetId) {
    std::lock_guard<std::mutex> lock(queueMutex_);
    return std::any_of(sessionToWidget_.begin(), sessionToWidget_.end(), [&](const auto& session) {
        return session.second == widgetId;
    });
}

bool WidgetConnectionTest::handleUiSessionMessage(const nlohmann::json& envelope) {
    const auto kind = jsonStr(envelope, "kind");
    const auto type = jsonStr(envelope, "type");
    if (kind == "message") {
        const auto body = envelope.find("payload");
        if (body == envelope.end() || !body->is_object()) return false;
        if (type == "UiSessionTreeUpdatedEvent" && body->contains("tree")) {
            const auto session = sessionToWidget_.find(jsonStr(*body, "sessionId"));
            if (session != sessionToWidget_.end()) widgetSessionAttempts_.erase(session->second);
        } else if (type == "UiSessionClosedEvent" || type == "UiSessionInvalidatedEvent") {
            const auto session = sessionToWidget_.find(jsonStr(*body, "sessionId"));
            if (session != sessionToWidget_.end()) {
                widgetSessionAttempts_[session->second] = {{}, std::chrono::steady_clock::now() + std::chrono::seconds(2)};
                sessionToWidget_.erase(session);
            }
        }
        return false;
    }
    if (kind != "response" && kind != "error") return false;

    const auto id = jsonStr(envelope, "correlationId", jsonStr(envelope, "id"));
    const bool opening = id.rfind("open-", 0) == 0;
    const bool uiEvent = id.rfind("ev-", 0) == 0;
    if (!uiEvent && !opening && id.rfind("attach-", 0) != 0) return false;
    const auto payload = envelope.find("payload");
    const nlohmann::json* body = payload == envelope.end() ? nullptr : &*payload;
    if (body && body->is_array()) body = body->empty() ? nullptr : &(*body)[0];
    const bool accepted = kind == "response" && body && jsonBool(*body, "accepted", false);
    if (uiEvent) {
        if (accepted) return true;
        const auto separator = id.find(':');
        if (separator == std::string::npos) return true;
        const auto session = sessionToWidget_.find(id.substr(separator + 1));
        if (session == sessionToWidget_.end()) return true;
        const bool synchronizing = widgetSessionAttempts_.count(session->second) != 0;
        if (synchronizing && id.rfind("ev-quiet-", 0) == 0) return true;

        const auto error = envelope.find("error");
        const auto code = body ? jsonStr(*body, "code")
                               : error == envelope.end() ? std::string{} : jsonStr(*error, "code");
        reportActionError(code == "HOST_LOCKED" ? "host-locked" : "widget-rejected");
        // Refresh before the next press. Repeating the original command could trigger it twice.
        if (code != "HOST_LOCKED" && !synchronizing) {
            queueSessionAttach(session->second, session->first);
        }
        return true;
    }

    const auto attempt = std::find_if(widgetSessionAttempts_.begin(), widgetSessionAttempts_.end(),
        [&](const auto& entry) { return entry.second.requestId == id; });
    const std::string sessionId = body ? jsonStr(*body, "sessionId") : std::string{};

    if (attempt == widgetSessionAttempts_.end()) {
        // A page change or timeout can retire an open request before the reply arrives.
        if (opening && !sessionId.empty() && !sessionToWidget_.count(sessionId)) queueSessionClose(sessionId);
        return true;
    }
    const auto widgetId = attempt->first;
    if (opening && accepted && !sessionId.empty()) {
        sessionToWidget_[sessionId] = widgetId;
        const nlohmann::json opened = {
            {"_internal", "MD3_WIDGET_SESSION"}, {"widgetId", widgetId}, {"sessionId", sessionId}
        };
        incomingQueue_.push(opened.dump());
        queueSessionAttach(widgetId, sessionId);
    } else if (opening) {
        retryWidgetSession(widgetId, {});
    } else if (!accepted) {
        const auto session = std::find_if(sessionToWidget_.begin(), sessionToWidget_.end(),
            [&](const auto& entry) { return entry.second == widgetId; });
        retryWidgetSession(widgetId, session == sessionToWidget_.end() ? std::string{} : session->first);
    }
    return true;
}

void WidgetConnectionTest::sendUiEvent(const std::string& sessionId, const std::string& nodeId, const std::string& eventName, const nlohmann::json& data, int revision) {
    if (sessionId.empty() || nodeId.empty()) return;
    if (!isConnected()) {
        reportActionError("disconnected");
        return;
    }
    nlohmann::json evObj;
    evObj["sessionId"] = sessionId;
    evObj["nodeId"] = nodeId;
    evObj["name"] = eventName;
    if (!data.is_null()) {
        evObj["data"] = data;
    }
    evObj["revision"] = revision;

    nlohmann::json req;
    req["protocolVersion"] = 1;
    req["kind"] = "request";
    req["type"] = "SendUiEvent";
    const bool quiet = eventName == "adjust" || eventName == "press-end";
    req["id"] = (quiet ? "ev-quiet-" : "ev-") + std::to_string(++reqSeq_) + ":" + sessionId;
    req["payload"] = nlohmann::json::array({ evObj });
    std::lock_guard<std::mutex> lock(queueMutex_);
    if (state_ == WsState::Connected && sessionToWidget_.count(sessionId)) {
        outgoingQueue_.push(req.dump());
    } else if (!quiet) {
        reportActionError(state_ == WsState::Connected ? "widget-reconnecting" : "disconnected");
    }
}


void testWidgetSessionRecovery() {
    WidgetConnectionTest connection;
    connection.displayedWidgets_ = {"widget"};
    connection.syncWidgetSessions();
    const auto reply = [&](const Json& request, bool accepted, const char* sid) {
        assert(connection.handleUiSessionMessage({
            {"kind", "response"}, {"correlationId", request.at("id")},
            {"payload", {{"accepted", accepted}, {"sessionId", sid}}}
        }));
    };
    const auto original = connection.nextRequest();
    assert(original.at("type") == "OpenWidgetUiSession");
    connection.expire("widget");
    connection.syncWidgetSessions();
    const auto retry = connection.nextRequest();
    assert(retry.at("id") != original.at("id"));
    reply(original, true, "late");
    assert(connection.nextRequest().at("type") == "CloseUiSession");
    assert(!connection.hasWidgetSession("widget"));

    reply(retry, true, "first");
    auto attach = connection.nextRequest();
    assert(attach.at("type") == "AttachUiSession");
    reply(attach, false, "");
    assert(!connection.hasWidgetSession("widget"));
    assert(connection.nextRequest().at("payload").at(0) == "first");
    connection.sendUiEvent("first", "play", "press", nullptr, 1);
    assert(connection.actionError == "widget-reconnecting");
    connection.actionError.clear();
    connection.syncWidgetSessions();
    assert(connection.outgoingQueue_.empty());

    connection.expire("widget");
    connection.syncWidgetSessions();
    reply(connection.nextRequest(), true, "reopened");
    attach = connection.nextRequest();
    reply(attach, true, "reopened");
    const Json tree = {{"kind", "message"}, {"type", "UiSessionTreeUpdatedEvent"},
        {"payload", {{"sessionId", "reopened"}, {"tree", Json::object()}}}};
    assert(!connection.handleUiSessionMessage(tree));
    assert(connection.widgetSessionAttempts_.empty());
    assert(!connection.handleUiSessionMessage({{"kind", "message"}, {"type", "WidgetStateInvalidatedEvent"},
        {"payload", {{"widgetId", "widget"}}}}));
    assert(connection.hasWidgetSession("widget"));
    connection.syncWidgetSessions();
    assert(connection.outgoingQueue_.empty());

    connection.sendUiEvent("reopened", "action", "press", nullptr, 2);
    connection.sendUiEvent("reopened", "volume", "change", 0.5, 2);
    connection.sendUiEvent("reopened", "spotify-next", "press", nullptr, 2);
    assert(connection.nextRequest().at("payload").at(0).at("nodeId") == "action");
    assert(connection.nextRequest().at("payload").at(0).at("data") == 0.5);
    const auto nextTrack = connection.nextRequest();
    assert(nextTrack.at("payload").at(0).at("nodeId") == "spotify-next");
    reply(nextTrack, true, "");
    assert(connection.actionError.empty() && connection.outgoingQueue_.empty());

    connection.sendUiEvent("reopened", "volume", "change", 0.75, 2);
    const auto changeVolume = connection.nextRequest();
    assert(connection.handleUiSessionMessage({{"kind", "response"}, {"correlationId", changeVolume.at("id")},
                                              {"payload", {{"accepted", false}, {"code", "HOST_LOCKED"}}}}));
    assert(connection.actionError == "host-locked" && connection.outgoingQueue_.empty());
    connection.actionError.clear();

    connection.sendUiEvent("reopened", "spotify-next", "press", nullptr, 2);
    reply(connection.nextRequest(), false, "");
    assert(connection.actionError == "widget-rejected");
    connection.resyncWidgetSession("reopened");
    assert(connection.nextRequest().at("type") == "AttachUiSession");

    connection.actionError.clear();
    connection.sendUiEvent("reopened", "volume", "adjust", 0.75, 2);
    reply(connection.nextRequest(), false, "");
    assert(connection.actionError.empty() && connection.outgoingQueue_.empty());
    assert(!connection.handleUiSessionMessage(tree));

    connection.sendUiEvent("reopened", "volume", "adjust", 0.75, 2);
    reply(connection.nextRequest(), false, "");
    assert(connection.actionError == "widget-rejected");
    assert(connection.nextRequest().at("type") == "AttachUiSession");
    assert(connection.outgoingQueue_.empty());
    connection.expire("widget");
    connection.syncWidgetSessions();
    assert(connection.nextRequest().at("type") == "CloseUiSession");
    assert(!connection.hasWidgetSession("widget"));
    connection.expire("widget");
    connection.syncWidgetSessions();
    reply(connection.nextRequest(), true, "latest");
    assert(connection.nextRequest().at("type") == "AttachUiSession");
    assert(!connection.handleUiSessionMessage({{"kind", "message"}, {"type", "UiSessionClosedEvent"},
        {"payload", {{"sessionId", "latest"}}}}));
    assert(!connection.hasWidgetSession("widget"));
    connection.expire("widget");
    connection.syncWidgetSessions();
    assert(connection.nextRequest().at("type") == "OpenWidgetUiSession");
}

std::string widgetArtworkId(const nlohmann::json& props) {
    const auto source = props.find("source");
    if (source != props.end() && source->is_object()) {
        return jsonStr(*source, "resourceId", jsonStr(*source, "reference", jsonStr(*source, "id")));
    }
    return jsonStr(props, "source", jsonStr(props, "resourceId", jsonStr(props, "reference")));
}

std::string widgetArtworkKey(const nlohmann::json& props) {
    auto id = widgetArtworkId(props);
    const auto source = props.find("source");
    if (id.empty() || source == props.end() || !source->is_object()) return id;
    const auto hash = jsonStr(*source, "contentHash");
    if (!hash.empty()) id += '\n' + hash;
    return id;
}


struct ArtworkTest {
    struct Transition {
        std::string shownId, previousId;
        Json shownStyle, previousStyle;
        Uint64 started = 0, lastSeen = 0;
    };
    struct Renderer {
        std::map<std::pair<std::string, std::string>, Transition> artworkTransitions_;
        bool animate_ = true;
        void needsMotion(Motion) {}
    } ui;
    struct TextureCache {
        std::set<std::string> ready;
        const void* getResourceTexture(const std::string& id) const { return ready.count(id) ? this : nullptr; }
    } state;
    DeckButton button;
    Uint64 now = 1000;
    std::vector<std::string> drawnIds;
    void artwork(const Json&, const Json&, SDL_Rect, double);
    void image(const std::string& id, const Json&, SDL_Rect, double, double = 1) {
        if (!id.empty()) drawnIds.push_back(id);
    }
};

    void ArtworkTest::artwork(const Json& node, const Json& props, SDL_Rect area, double inheritedOpacity) {
        const auto styleOpacity = [&](const Json& style) {
            return inheritedOpacity * std::clamp(jsonDouble(style, "opacity", 1), 0.0, 1.0);
        };
        const double opacity = styleOpacity(props);
        const auto source = widgetArtworkId(props);
        auto id = source == button.musicArtworkId && !button.musicArtworkKey.empty()
            ? button.musicArtworkKey : widgetArtworkKey(props);
        if (id.empty()) {
            if (jsonStr(node, "type") == "ui.button") image(id, props, area, opacity);
            return;
        }
        const bool cover = button.widgetType == "MusicPlayer" && !source.empty() && source == button.musicArtworkId;
        if ((!cover && jsonStr(props, "transition") != "crossfade") || jsonStr(node, "id").empty()) {
            image(id, props, area, opacity);
            return;
        }
        auto& animation = ui.artworkTransitions_[{button.widgetId, jsonStr(node, "id")}];
        const auto* texture = state.getResourceTexture(id);
        if (cover && id != animation.shownId && !texture) animation = {};
        animation.lastSeen = now;
        if (id != animation.shownId && texture) {
            animation.previousId = std::move(animation.shownId);
            animation.previousStyle = std::move(animation.shownStyle);
            animation.shownId = id;
            animation.started = now;
        }
        if (id == animation.shownId && animation.shownStyle != props) animation.shownStyle = props;
        const double phase = ui.animate_ ? std::min(1.0, (now - animation.started) / 220.0) : 1.0;
        if (phase < 1) ui.needsMotion(Motion::Smooth);
        const double eased = 1.0 - std::pow(1.0 - phase, 3);
        if (!animation.previousId.empty() && phase < 1 &&
            state.getResourceTexture(animation.previousId)) {
            image(animation.previousId, animation.previousStyle, area, styleOpacity(animation.previousStyle));
            image(animation.shownId, animation.shownStyle, area, opacity * eased, 1 + 0.02 * (1 - eased));
        } else {
            image(animation.shownId, animation.shownStyle, area, styleOpacity(animation.shownStyle));
            if (phase >= 1) animation.previousId.clear();
        }
    }

void testMusicArtwork() {
    ArtworkTest cover;
    cover.button.widgetType = "MusicPlayer";
    cover.button.widgetId = "music";
    cover.button.musicArtworkId = "cover";
    const Json node = {{"id", "album-cover"}, {"type", "ui.image"}};
    const Json props = {{"source", {{"resourceId", "cover"}}}};
    cover.button.musicArtworkKey = "first";
    cover.state.ready = {"first"};
    cover.artwork(node, props, {0, 0, 100, 100}, 1);
    assert(cover.drawnIds == std::vector<std::string>{"first"});

    cover.button.musicArtworkKey = "second";
    cover.drawnIds.clear();
    cover.artwork(node, props, {0, 0, 100, 100}, 1);
    assert(cover.drawnIds.empty());
    cover.state.ready.insert("second");
    cover.artwork(node, props, {0, 0, 100, 100}, 1);
    assert(cover.drawnIds == std::vector<std::string>{"second"});
}

void testConfigRecovery() {
    namespace fs = std::filesystem;
    const auto originalDirectory = fs::current_path();
    const auto testDirectory = fs::temp_directory_path() / ("switchdeck-config-test-" + std::to_string(std::random_device{}()));
    assert(fs::create_directory(testDirectory));
    fs::current_path(testDirectory);
    AppConfig config;
    config.client_id = "test-client";
    config.refresh_cookie = "test-cookie";
    config.show_status_bar = false;
    ConfigManager::save(config);
    assert(!ConfigManager::load().show_status_bar);

    fs::rename("config.ini", "config.ini.bak");
    std::ofstream("config.ini.tmp") << "partial write";
    assert(ConfigManager::load().refresh_cookie == "test-cookie");
    config.theme = 2;
    ConfigManager::save(config);
    const auto recovered = ConfigManager::load();
    assert(recovered.theme == 2 && recovered.refresh_cookie == "test-cookie");
    assert(!fs::exists("config.ini.bak") && !fs::exists("config.ini.tmp"));

    assert(fs::create_directory("config.ini.tmp"));
    config.refresh_cookie.clear();
    ConfigManager::save(config);
    assert(ConfigManager::load().refresh_cookie == "test-cookie");
    fs::remove("config.ini.tmp");

    for (int brightness = 10; brightness <= 100; ++brightness) {
        config.brightness_pct = brightness;
        ConfigManager::saveLater(config);
    }
    ConfigManager::flush();
    assert(ConfigManager::load().brightness_pct == 100);
    config.brightness_pct = 20;
    ConfigManager::saveLater(config);
    config.brightness_pct = 30;
    ConfigManager::save(config);
    ConfigManager::flush();
    assert(ConfigManager::load().brightness_pct == 30);
    fs::current_path(originalDirectory);
    fs::remove_all(testDirectory);
}


void testGif() {
    // Written by Pillow: 3 frames, 40x40, colour index (x*7 + y*13 + x*y + frame*5) % 256.
    const auto raw = base64_decode(
    "R0lGODlhKAAoAIcAAAD/AAH+AAL9AQP8AQT7AgX6Agb5Awf4Awj3BAn2BAr1BQv0BQzzBg3yBg7xBw/wBxDvCBHuCBLtCRPsCRTrChXqChbpCx"
    "foCxjnDBnmDBrlDRvkDRzjDh3iDh7hDx/gDyDfECHeECLdESPcESTbEiXaEibZEyfYEyjXFCnWFCrVFSvUFSzTFi3SFi7RFy/QFzDPGDHOGDLN"
    "GTPMGTTLGjXKGjbJGzfIGzjHHDnGHDrFHTvEHTzDHj3CHj7BHz/AH0C/IEG+IEK9IUO8IUS7IkW6Ika5I0e4I0i3JEm2JEq1JUu0JUyzJk2yJk"
    "6xJ0+wJ1CvKFGuKFKtKVOsKVSrKlWqKlapK1eoK1inLFmmLFqlLVukLVyjLl2iLl6hL1+gL2CfMGGeMGKdMWOcMWSbMmWaMmaZM2eYM2iXNGmW"
    "NGqVNWuUNWyTNm2SNm6RN2+QN3CPOHGOOHKNOXOMOXSLOnWKOnaJO3eIO3iHPHmGPHqFPXuEPXyDPn2CPn6BP3+AP4B/QIF+QIJ9QYN8QYR7Qo"
    "V6QoZ5Q4d4Q4h3RIl2RIp1RYt0RYxzRo1yRo5xR49wR5BvSJFuSJJtSZNsSZRrSpVqSpZpS5doS5hnTJlmTJplTZtkTZxjTp1iTp5hT59gT6Bf"
    "UKFeUKJdUaNcUaRbUqVaUqZZU6dYU6hXVKlWVKpVVatUVaxTVq1SVq5RV69QV7BPWLFOWLJNWbNMWbRLWrVKWrZJW7dIW7hHXLlGXLpFXbtEXb"
    "xDXr1CXr5BX79AX8A/YME+YMI9YcM8YcQ7YsU6YsY5Y8c4Y8g3ZMk2ZMo1Zcs0ZcwzZs0yZs4xZ88wZ9AvaNEuaNItadMsadQratUqatYpa9co"
    "a9gnbNkmbNolbdskbdwjbt0ibt4hb98gb+AfcOEecOIdceMcceQbcuUacuYZc+cYc+gXdOkWdOoVdesUdewTdu0Sdu4Rd+8Qd/APePEOePINef"
    "MMefQLevUKevYJe/cIe/gHfPkGfPoFffsEffwDfv0Cfv4Bf/8AfyH/C05FVFNDQVBFMi4wAwEAAAAh+QQABAAAACwAAAAAKAAoAAAI/wABHHBQ"
    "gcMIFTFw/DDShMoWMWng3PFTiNEkTaFQvbLVi9gyadnAnXNXj98ABREaVOhQokWNHkWaVOlSpk2dPoUaVepUqlWtXsWaVetWrl29fgVUsnQJU8"
    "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"
    "yNyEU5ItCDNFTCHRtAQh1E8Qx+pMAKg4BFNxRwAzJEwhfrwEAR5PAJZuTDBFMARCu0cQAahMERu0BHBYTwBk4kYx8puEIhZhGOB/RgDZk4Rj1G"
    "EIU/tGIbCbhBGSYRjHd0YAl5OEU1BhCDLzRiF+m4QBHmEIpn9CMgACH5BAAEAAAALAAAAAAoACgAhwD/AAH+AAL9AQP8AQT7AgX6Agb5Awf4Aw"
    "j3BAn2BAr1BQv0BQzzBg3yBg7xBw/wBxDvCBHuCBLtCRPsCRTrChXqChbpCxfoCxjnDBnmDBrlDRvkDRzjDh3iDh7hDx/gDyDfECHeECLdESPc"
    "ESTbEiXaEibZEyfYEyjXFCnWFCrVFSvUFSzTFi3SFi7RFy/QFzDPGDHOGDLNGTPMGTTLGjXKGjbJGzfIGzjHHDnGHDrFHTvEHTzDHj3CHj7BHz"
    "/AH0C/IEG+IEK9IUO8IUS7IkW6Ika5I0e4I0i3JEm2JEq1JUu0JUyzJk2yJk6xJ0+wJ1CvKFGuKFKtKVOsKVSrKlWqKlapK1eoK1inLFmmLFql"
    "LVukLVyjLl2iLl6hL1+gL2CfMGGeMGKdMWOcMWSbMmWaMmaZM2eYM2iXNGmWNGqVNWuUNWyTNm2SNm6RN2+QN3CPOHGOOHKNOXOMOXSLOnWKOn"
    "aJO3eIO3iHPHmGPHqFPXuEPXyDPn2CPn6BP3+AP4B/QIF+QIJ9QYN8QYR7QoV6QoZ5Q4d4Q4h3RIl2RIp1RYt0RYxzRo1yRo5xR49wR5BvSJFu"
    "SJJtSZNsSZRrSpVqSpZpS5doS5hnTJlmTJplTZtkTZxjTp1iTp5hT59gT6BfUKFeUKJdUaNcUaRbUqVaUqZZU6dYU6hXVKlWVKpVVatUVaxTVq"
    "1SVq5RV69QV7BPWLFOWLJNWbNMWbRLWrVKWrZJW7dIW7hHXLlGXLpFXbtEXbxDXr1CXr5BX79AX8A/YME+YMI9YcM8YcQ7YsU6YsY5Y8c4Y8g3"
    "ZMk2ZMo1Zcs0ZcwzZs0yZs4xZ88wZ9AvaNEuaNItadMsadQratUqatYpa9coa9gnbNkmbNolbdskbdwjbt0ibt4hb98gb+AfcOEecOIdceMcce"
    "QbcuUacuYZc+cYc+gXdOkWdOoVdesUdewTdu0Sdu4Rd+8Qd/APePEOePINefMMefQLevUKevYJe/cIe/gHfPkGfPoFffsEffwDfv0Cfv4Bf/8A"
    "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"
    "GCAGXDiELLqBgBl4IRG0+IYCagCGRdgiHAy4gRgagYtxOCAHZHiELsoBgR2YwRwS8IEaLCEMd2jACHLwhDLsIQIn6MEU0vCHCqwgCFdowwAy8I"
    "IibCEOB+jADJLwhTosIAQ3aGIeIGiCHk5BjQC4YAuIqIU4HsCDNFhiGPDogBLuQIpo+GMFWCiELL7BgByYYRLAaIcGjkCHUDgDAC7ggiJwYQ4K"
    "CAEOnmCGPlBgBULIAhwO4IEaMGEMeogACn5ghTYQYAMySAIY7uCAEvBgCmoIICAAIfkEAAQAAAAsAAAAACgAKACHAP8AAf4AAv0BA/wBBPsCBf"
    "oCBvkDB/gDCPcECfYECvUFC/QFDPMGDfIGDvEHD/AHEO8IEe4IEu0JE+wJFOsKFeoKFukLF+gLGOcMGeYMGuUNG+QNHOMOHeIOHuEPH+APIN8Q"
    "Id4QIt0RI9wRJNsSJdoSJtkTJ9gTKNcUKdYUKtUVK9QVLNMWLdIWLtEXL9AXMM8YMc4YMs0ZM8wZNMsaNcoaNskbN8gbOMccOcYcOsUdO8QdPM"
    "MePcIePsEfP8AfQL8gQb4gQr0hQ7whRLsiRboiRrkjR7gjSLckSbYkSrUlS7QlTLMmTbImTrEnT7AnUK8oUa4oUq0pU6wpVKsqVaoqVqkrV6gr"
    "WKcsWaYsWqUtW6QtXKMuXaIuXqEvX6AvYJ8wYZ4wYp0xY5wxZJsyZZoyZpkzZ5gzaJc0aZY0apU1a5Q1bJM2bZI2bpE3b5A3cI84cY44co05c4"
    "w5dIs6dYo6dok7d4g7eIc8eYY8eoU9e4Q9fIM+fYI+foE/f4A/gH9AgX5Agn1Bg3xBhHtChXpChnlDh3hDiHdEiXZEinVFi3RFjHNGjXJGjnFH"
    "j3BHkG9IkW5Ikm1Jk2xJlGtKlWpKlmlLl2hLmGdMmWZMmmVNm2RNnGNOnWJOnmFPn2BPoF9QoV5Qol1Ro1xRpFtSpVpSpllTp1hTqFdUqVZUql"
    "VVq1RVrFNWrVJWrlFXr1BXsE9YsU5Ysk1Zs0xZtEtatUpatklbt0hbuEdcuUZcukVdu0RdvENevUJevkFfv0BfwD9gwT5gwj1hwzxhxDtixTpi"
    "xjljxzhjyDdkyTZkyjVlyzRlzDNmzTJmzjFnzzBn0C9o0S5o0i1p0yxp1Ctq1Spq1ilr1yhr2Cds2SZs2iVt2yRt3CNu3SJu3iFv3yBv4B9w4R"
    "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");
    const std::string file(raw.begin(), raw.end());
    auto gif = openGif(file);
    assert(gif && gif->width == 40 && gif->height == 40 && gif->frameCount == 3 && gif->loops == 0);
    for (int round = 0; round < 2; ++round) {
        AnimationFrame frame;
        for (int f = 0; f < 3; ++f) {
            assert(gif->next(frame) && frame.delayMs == 40);
            for (int y = 0; y < 40; ++y) for (int x = 0; x < 40; ++x) {
                const int index = (x * 7 + y * 13 + x * y + f * 5) % 256;
                const auto* pixel = &frame.rgba[(y * 40 + x) * 4];
                assert(pixel[0] == index && pixel[1] == 255 - index && pixel[2] == index / 2 && pixel[3] == 255);
            }
        }
        assert(!gif->next(frame));
        gif->rewind();
    }
    // A cut file still plays the frames that arrived whole.
    auto cut = openGif(file.substr(0, file.size() * 3 / 4));
    assert(cut && cut->frameCount == 2);
    assert(!openGif("") && !openGif("GIF89a") && !openGif(std::string(200, 'x')));
}

struct CountingSource : FrameSource {
    int at = 0;
    CountingSource(size_t count, uint32_t repeat) { width = height = 1; frameCount = count; loops = repeat; }
    bool next(AnimationFrame& out) override {
        if (at >= static_cast<int>(frameCount)) return false;
        out.rgba.assign(4, static_cast<uint8_t>(at++));
        out.delayMs = 40;
        return true;
    }
    void rewind() override { at = 0; }
};

void testAnimationPlayer() {
    AnimationPlayer player;
    const auto start = [&](size_t frames, uint32_t loops) {
        auto source = std::make_unique<CountingSource>(frames, loops);
        AnimationFrame first;
        assert(source->next(first));
        return player.play(std::move(source), first.delayMs);
    };
    const auto nextFrame = [](AnimationPlayer::Clip& clip, uint64_t now, AnimationFrame& out) {
        for (int i = 0; i < 2000; ++i) {
            if (clip.advance(now, out)) return true;
            if (!clip.playing()) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    };
    // The old limit was 12 frames at 256x256. Two clips share the worker.
    auto endless = start(75, 0);
    auto twice = start(20, 2);
    AnimationFrame frame;
    assert(!endless->advance(1000, frame) && !endless->advance(1039, frame) && !twice->advance(1000, frame));
    uint64_t now = 1000;
    for (int i = 1; i < 200; ++i) {
        now += 40;
        assert(nextFrame(*endless, now, frame) && frame.rgba[0] == i % 75);
        const bool shown = nextFrame(*twice, now, frame);
        assert(shown == (i < 40));
        if (shown) assert(frame.rgba[0] == i % 20);
    }
    assert(!twice->playing() && endless->playing());
    // After a long pause it continues with the next frame.
    assert(nextFrame(*endless, now + 60000, frame) && frame.rgba[0] == 200 % 75);
    assert(!endless->advance(now + 60010, frame));
    endless.reset();
    // Damaged after its first frame: stays on it.
    auto single = start(1, 0);
    single->advance(1, frame);
    assert(!nextFrame(*single, 100, frame) && !single->playing());
}

void testServerClock() {
    assert(parseHttpDate("Thu, 01 Jan 2026 00:00:00 GMT") == int64_t{1767225600000});
    assert(parseHttpDate("Sun, 29 Feb 2032 23:59:59 GMT") == int64_t{1961711999000});
    assert(!parseHttpDate("") && !parseHttpDate("Thu, 01 Foo 2026 00:00:00 GMT"));
    for (const int64_t error : {int64_t{-20000}, int64_t{0}, int64_t{7200000}}) {
        ServerClock clock;
        assert(clock.offset() == 0);
        for (int i = 0; i < 40; ++i) {
            const int64_t server = 1767225600000 + i * 730;
            clock.addSample(server / 1000 * 1000, server + error - 5, server + error + 5);
        }
        assert(std::abs(clock.offset() + error) <= 1050);
        // The console's clock is set while running.
        clock.addSample(1767225700000, 1767225700400 + 500000, 1767225700410 + 500000);
        assert(std::abs(clock.offset() + 500000) <= 1050);
        clock.reset();
        assert(clock.offset() == 0);
    }
}

void testMotion() {
    FramePacer pacer;
    assert(pacer.interval(Motion::Still, 0) == 100 && pacer.interval(Motion::Frames, 0) == 33 && pacer.interval(Motion::Smooth, 0) == 15);
    uint64_t now = 1000;
    for (int i = 0; i < 300; ++i, now += 17) pacer.rendered(Motion::Smooth, now, now + (i % 10 == 0 ? 33 : 16));
    assert(pacer.interval(Motion::Smooth, now) == 15); // A few late frames are fine.
    for (int i = 0; i < 30; ++i, now += 33) pacer.rendered(Motion::Smooth, now, now + 33);
    assert(pacer.interval(Motion::Smooth, now) == 33 && pacer.interval(Motion::Smooth, now + 31000) == 15);

    assert(marqueeStep(0, 5000).offset == 0);
    assert(marqueeStep(80, 1000).offset == 0 && !marqueeStep(80, 1000).moving);
    assert(marqueeStep(80, 2500).offset == 40 && marqueeStep(80, 2500).moving);
    assert(marqueeStep(80, 4000).offset == 80 && !marqueeStep(80, 4000).moving);
    assert(marqueeStep(80, 6000).offset == 40 && marqueeStep(80, 7000).offset == 0);
}

constexpr double turnRadians = 3.14159265358979323846 / 180;
        struct Turn {
            double c = 1, s = 0, x = 0, y = 0;
            SDL_Point operator()(SDL_Point p) const {
                return {static_cast<int>(std::lround(c * p.x - s * p.y + x)), static_cast<int>(std::lround(s * p.x + c * p.y + y))};
            }
            // Additionally undoes a clockwise rotation about a point.
            Turn undo(double degrees, SDL_FPoint pivot) const;
        };

Turn Turn::undo(double degrees, SDL_FPoint pivot) const {
    const double cosine = std::cos(degrees * turnRadians), sine = std::sin(degrees * turnRadians);
    // On screen (y down) a clockwise turn is [cos -sin; sin cos]; this applies its inverse after the current one.
    Turn next;
    next.c = cosine * c + sine * s;
    next.s = cosine * s - sine * c;
    const double dx = x - pivot.x, dy = y - pivot.y;
    next.x = pivot.x + cosine * dx + sine * dy;
    next.y = pivot.y - sine * dx + cosine * dy;
    return next;
}


void testRotatedTouch() {
    const auto same = [](SDL_Point a, SDL_Point b) { return std::abs(a.x - b.x) <= 1 && std::abs(a.y - b.y) <= 1; };
    const Turn straight;
    assert(same(straight({7, 9}), {7, 9}));
    // Turned 90 degrees clockwise about (100, 100), the point right of the centre is drawn below it.
    const auto quarter = straight.undo(90, {100, 100});
    assert(same(quarter({100, 150}), {150, 100}) && same(quarter({50, 100}), {100, 150}));
    // An inner box turned back by 90 degrees about the same point ends up straight again.
    const auto undone = quarter.undo(-90, {100, 100});
    assert(same(undone({30, 170}), {30, 170}));
    // Nested turn about another point: the inner pivot (150, 100) is drawn at (100, 150).
    assert(same(quarter.undo(45, {150, 100})({100, 150}), {150, 100}));
}


bool near(double a, double b) { return std::abs(a - b) < 1e-4; }

void testSliderRange() {
    // GitHub issue #1: a slider from -12 to 12 in steps of 0.5.
    const std::pair<double, double> expected[] = {{-12, 0}, {-6, 0.25}, {0, 0.5}, {6, 0.75}, {12, 1}, {0.5, 12.5 / 24}, {-0.5, 11.5 / 24}};
    for (const auto& [value, level] : expected) {
        assert(near(sliderLevelForValue(value, -12, 12), level));
        assert(near(sliderLevelForProperty("value", value, -12, 12), level));
        assert(near(sliderLevelForProperty("level", level, -12, 12), level));
        const auto text = sliderTextForLevel(static_cast<float>(level), -12, 12, 0.5, "3 dB");
        assert(near(findSliderNumber(text).value, value) && text.find(" dB") != std::string::npos);
    }
    assert(findSliderNumber("-6 dB").value == -6);
    assert(findSliderNumber("\xE2\x88\x92" "2,5 dB").value == -2.5);
    assert(findSliderNumber("Gain: -.5").value == -0.5);
    assert(findSliderNumber("EQ-6").value == 6);
    assert(!findSliderNumber("dB").found() && !findSliderNumber("").found());
    assert(startsWithSliderNumber("-6") && !startsWithSliderNumber("Bass -6"));
    assert(sliderTextForLevel(0.25f, -12, 12, 0.5, "") == "-6");
    assert(sliderTextForLevel(0.5f, -12, 12, 0.5, "-0.5 dB") == "0 dB");
    assert(sliderTextForLevel(0.4791667f, -12, 12, 0.5, "1,5 dB") == "-0,5 dB");
    assert(sliderTextForLevel(0.75f, 0, 100, 1, "10 %") == "75 %");
    // Ordinary 0..100 sliders keep their behaviour.
    assert(near(sliderLevelForProperty("value", 26, 0, 100), 0.26));
    assert(near(sliderLevelForProperty("value", 0.26, 0, 100), 0.26));
    assert(near(nudgeSliderLevel(0.5f, 1, 0.01), 0.55) && nudgeSliderLevel(0.99f, 1, 0.01) == 1);
    assert(near(nudgeSliderLevel(0.5f, -1, 1.0 / 48), 0.5 - 2.0 / 48));

    DeckButton slider;
    slider.sliderMin = -12; slider.sliderMax = 12; slider.sliderStep = 0.5; slider.sliderLevel = 0.25f;
    assert(sliderReadout(slider) == "-6");
    slider.sliderValueText = "-6 dB";
    assert(sliderReadout(slider) == "-6 dB");
}

void testHttpResponse() {
    HttpResponse response;
    const std::string head = "HTTP/1.1 200 OK\r\nSet-Cookie: a=b; Path=/\r\n";
    assert(!parseHttpResponse(head, true, response));
    assert(parseHttpResponse(head + "Content-Length: 5\r\n\r\nhel", true, response));
    assert(!response.complete && response.status == 200 && response.headers[0].first == "set-cookie");
    assert(parseHttpResponse(head + "Content-Length: 5\r\n\r\nhello", false, response));
    assert(response.complete && response.body == "hello");
    assert(parseHttpResponse(head + "\r\nhello", true, response) && response.complete);
    assert(parseHttpResponse(head + "\r\nhel", false, response) && !response.complete);
    const std::string chunked = head + "Transfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n";
    assert(parseHttpResponse(chunked, true, response) && !response.complete);
    assert(parseHttpResponse(chunked + "0\r\n\r\n", true, response) && response.complete && response.body == "hello");
    assert(parseHttpResponse("HTTP/1.1 204 No Content\r\n\r\n", false, response) && response.complete);
    assert(!parseHttpResponse("garbage\r\n\r\n", true, response));
}

struct SessionRenewalTest {
    enum class RefreshResult { Ready, Rejected, Unavailable };
    static constexpr int responsePending = -1;
    struct Reply { std::string raw; bool closed = true, timedOut = false; };
    bool running_ = true;
    std::mutex configMutex_, refreshMutex_;
    AppConfig config_;
    std::queue<Reply> replies;
    std::vector<std::string> requests;
    // Hides the real one: these checks must not write files.
    struct ConfigManager { static void save(const AppConfig&) {} };
    AppConfig getCurrentConfig() { return config_; }
    bool exchangeHttp(const std::string&, int, const std::string& request, int, std::string& raw, bool& closed, bool& timedOut) {
        requests.push_back(request);
        assert(!replies.empty());
        raw = replies.front().raw; closed = replies.front().closed; timedOut = replies.front().timedOut;
        replies.pop();
        return true;
    }
    bool httpRequest(const std::string&, const std::string&, int, const std::string&, bool, const std::string&,
                     const std::string&, int&, std::string&, int responseTimeoutMs = 1500);
    RefreshResult tryRefreshToken(const std::string& rejectedToken = {});
    bool ticket(int& status) {
        std::string body;
        requests.clear();
        return httpRequest("POST", "pc", 8193, "/api/ui-websocket/tickets", true, "", "{}", status, body);
    }
};

static std::string cleanJsonString(const std::string& s) {
    size_t firstBrace = s.find('{');
    size_t firstBracket = s.find('[');
    size_t start = std::string::npos;
    char closeChar = '}';
    if (firstBrace != std::string::npos && (firstBracket == std::string::npos || firstBrace < firstBracket)) {
        start = firstBrace;
        closeChar = '}';
    } else if (firstBracket != std::string::npos) {
        start = firstBracket;
        closeChar = ']';
    }
    if (start == std::string::npos) return s;
    size_t end = s.rfind(closeChar);
    if (end != std::string::npos && end >= start) {
        return s.substr(start, end - start + 1);
    }
    return s.substr(start);
}

bool SessionRenewalTest::httpRequest(const std::string& method, const std::string& host, int port, const std::string& path,
                                  bool useAuth, const std::string& extraHeaders, const std::string& body,
                                  int& outStatusCode, std::string& outBody, int responseTimeoutMs) {
    outStatusCode = 0;
    outBody.clear();

    AppConfig cfg = getCurrentConfig();

    // Use HTTP/1.0 so Kestrel does not use chunked encoding and closes immediately after sending body
    std::ostringstream req;
    req << method << " " << path << " HTTP/1.0\r\n";
    req << "Host: " << host << ":" << port << "\r\n";
    req << "User-Agent: SwitchDeck/2.0\r\n";
    if (method == "POST" || !body.empty()) {
        req << "Content-Type: application/json\r\n";
        req << "Content-Length: " << body.length() << "\r\n";
    }
    if (useAuth && !cfg.access_token.empty()) {
        req << "Authorization: Bearer " << cfg.access_token << "\r\n";
    }
    if (!cfg.refresh_cookie.empty()) {
        req << "Cookie: " << cfg.refresh_cookie << "\r\n";
    }
    if (!extraHeaders.empty()) {
        req << extraHeaders << "\r\n";
    }
    req << "Connection: close\r\n\r\n";
    if (!body.empty()) {
        req << body;
    }

    std::string raw;
    bool peerClosed = false;
    bool timedOut = false;
    const auto sent = ServerClock::localNow();
    if (!exchangeHttp(host, port, req.str(), responseTimeoutMs, raw, peerClosed, timedOut)) return false;
    const auto received = ServerClock::localNow();

    HttpResponse response;
    if (!parseHttpResponse(raw, peerClosed, response)) {
        if (timedOut && raw.empty()) outStatusCode = responsePending;
        return false;
    }

    for (const auto& header : response.headers) {
        if (header.first != "date") continue;
        if (const auto date = parseHttpDate(header.second)) serverClock().addSample(*date, sent, received);
    }

    // Keep a rotated cookie even when the rest of the response was lost.
    if (response.status == 200 && (path == "/api/auth/refresh" || path == "/api/auth/device-enrollment/redeem")) {
        for (const auto& header : response.headers) {
            if (header.first != "set-cookie") continue;
            const auto cookie = header.second.substr(0, header.second.find(';'));
            if (cookie.find('=') == std::string::npos) continue;
            std::lock_guard<std::mutex> lock(configMutex_);
            config_.refresh_cookie = cookie;
            ConfigManager::save(config_);
        }
    }

    // Automatically refresh JWT access token if an authenticated request returns 401
    if (useAuth && response.status == 401) {
        const auto result = tryRefreshToken(cfg.access_token);
        if (result == RefreshResult::Ready) {
            return httpRequest(method, host, port, path, false /* prevent infinite recursion */,
                               "Authorization: Bearer " + getCurrentConfig().access_token +
                               (extraHeaders.empty() ? "" : ("\r\n" + extraHeaders)),
                               body, outStatusCode, outBody, responseTimeoutMs);
        }
        // An expired token is only final once the server refuses to renew it.
        if (result == RefreshResult::Unavailable) return false;
    }

    outStatusCode = response.status;
    outBody = std::move(response.body);
    return response.complete;
}

SessionRenewalTest::RefreshResult SessionRenewalTest::tryRefreshToken(const std::string& rejectedToken) {
    std::lock_guard<std::mutex> refreshLock(refreshMutex_);
    const AppConfig cfg = getCurrentConfig();
    if (!cfg.access_token.empty() && cfg.access_token != rejectedToken) return RefreshResult::Ready;
    if (!running_) return RefreshResult::Unavailable;
    if (cfg.refresh_cookie.empty()) return RefreshResult::Rejected;

    int code = 0;
    std::string body;
    if (!httpRequest("POST", cfg.host, cfg.port, "/api/auth/refresh", false, "", "", code, body, 5000)) {
        return RefreshResult::Unavailable;
    }
    if (code == 401 || code == 403) return RefreshResult::Rejected;
    if (code != 200) return RefreshResult::Unavailable;

    try {
        auto j = nlohmann::json::parse(cleanJsonString(body));
        std::string newToken = jsonStr(j, "accessToken");
        if (!newToken.empty()) {
            std::lock_guard<std::mutex> lock(configMutex_);
            config_.access_token = newToken;
            if (j.is_object() && j.contains("device") && j["device"].is_object()) {
                std::string did = jsonStr(j["device"], "deviceId");
                std::string dsec = jsonStr(j["device"], "deviceSecret");
                std::string spid = jsonStr(j["device"], "startupProfileId");
                if (!did.empty()) config_.device_id = did;
                if (!dsec.empty()) config_.device_secret = dsec;
                if (config_.startup_profile_id.empty()) config_.startup_profile_id = spid;
            }
            ConfigManager::save(config_);
            return RefreshResult::Ready;
        }
    } catch (...) {}
    return RefreshResult::Unavailable;
}


void testSessionRenewal() {
    const std::string expired = "HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\n\r\n";
    const std::string ok = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}";
    int status = 0;
    const auto start = [](SessionRenewalTest& client) {
        client.config_.access_token = "old";
        client.config_.refresh_cookie = "r=1";
    };
    // The caller drops the pairing on a completed 401, so a failed renewal must never look like one.
    const SessionRenewalTest::Reply temporary[] = {
        {"", false, true}, {"", true, false}, {"HTTP/1.1 503 Busy\r\nContent-Length: 0\r\n\r\n"},
        {"HTTP/1.1 429 Slow\r\nContent-Length: 0\r\n\r\n"}};
    for (const auto& failure : temporary) {
        SessionRenewalTest client;
        start(client);
        client.replies.push({expired});
        client.replies.push(failure);
        assert(!client.ticket(status) && status != 401);
        assert(client.config_.refresh_cookie == "r=1");
    }
    {
        SessionRenewalTest client;
        start(client);
        client.replies.push({expired});
        client.replies.push({expired});
        assert(client.ticket(status) && status == 401);
    }
    {
        SessionRenewalTest client;
        start(client);
        client.replies.push({expired});
        client.replies.push({"HTTP/1.1 200 OK\r\nSet-Cookie: r=2; Path=/\r\nContent-Length: 21\r\n\r\n{\"accessToken\":\"new\"}"});
        client.replies.push({ok});
        assert(client.ticket(status) && status == 200 && client.requests.size() == 3);
        assert(client.config_.access_token == "new" && client.config_.refresh_cookie == "r=2");
        assert(client.requests[2].find("Bearer new") != std::string::npos);
    }
    SessionRenewalTest slow;
    slow.replies.push({"", false, true});
    assert(!slow.ticket(status) && status == SessionRenewalTest::responsePending);
}

struct FolderTest {
    std::vector<DeckFolder> folders_;
    std::vector<std::string> folderHistory_;
    std::string currentFolderId_ = "home";
    void syncActiveFolderToButtons(SDL_Renderer*) {}
    bool openFolder(const std::string&, SDL_Renderer*, bool rememberCurrent = true);
    bool goParentFolder(SDL_Renderer*);
    bool goBackFolder(SDL_Renderer*);
};

bool FolderTest::openFolder(const std::string& folderId, SDL_Renderer* renderer, bool rememberCurrent) {
    if (folderId.empty() || folderId == currentFolderId_) return false;
    for (const auto& f : folders_) {
        if (f.id == folderId || f.name == folderId) {
            if (!rememberCurrent) {
                folderHistory_.clear();
            } else if (!currentFolderId_.empty()) {
                if (folderHistory_.size() >= 32) folderHistory_.erase(folderHistory_.begin());
                folderHistory_.push_back(currentFolderId_);
            }
            currentFolderId_ = f.id;
            syncActiveFolderToButtons(renderer);
            return true;
        }
    }
    return false;
}

bool FolderTest::goParentFolder(SDL_Renderer* renderer) {
    for (const auto& f : folders_) {
        if (f.id == currentFolderId_ && !f.parentId.empty()) {
            std::string parent = f.parentId;
            for (const auto& pf : folders_) {
                if (pf.id == parent || pf.name == parent) {
                    folderHistory_.clear();
                    currentFolderId_ = pf.id;
                    syncActiveFolderToButtons(renderer);
                    return true;
                }
            }
        }
    }
    return false;
}

bool FolderTest::goBackFolder(SDL_Renderer* renderer) {
    while (!folderHistory_.empty()) {
        const auto previous = folderHistory_.back();
        folderHistory_.pop_back();
        const bool exists = std::any_of(folders_.begin(), folders_.end(),
                                        [&](const DeckFolder& folder) { return folder.id == previous; });
        if (!exists || previous == currentFolderId_) continue;
        currentFolderId_ = previous;
        syncActiveFolderToButtons(renderer);
        return true;
    }
    return goParentFolder(renderer);
}


void testFolderHistory() {
    FolderTest nav;
    for (const char* id : {"home", "media", "lights", "scenes"}) {
        nav.folders_.emplace_back();
        nav.folders_.back().id = id;
    }
    nav.folders_[3].parentId = "home";
    assert(!nav.goBackFolder(nullptr));
    assert(nav.openFolder("media", nullptr) && nav.openFolder("lights", nullptr));
    nav.folders_.erase(nav.folders_.begin() + 1);
    assert(nav.goBackFolder(nullptr) && nav.currentFolderId_ == "home"); // Skips the deleted page.
    assert(!nav.goBackFolder(nullptr));
    assert(nav.openFolder("lights", nullptr) && nav.openFolder("scenes", nullptr, false));
    assert(nav.goBackFolder(nullptr) && nav.currentFolderId_ == "home"); // No history: use the parent.
}


struct SessionState {
std::vector<DeckFolder> folders_;std::vector<DeckButton> buttons_;std::string currentFolderId_="folder";int invalidated=0;
std::map<std::string,std::string> sessionToWidget_;
DeckButton* getButtonById(const std::string& id){for(auto& b:buttons_)if(b.widgetId==id)return &b;return nullptr;}
DeckButton parseMd3Widget(const Json& j,const std::string& folder){DeckButton b;b.widgetId=jsonStr(j,"id");b.folderId=folder;b.widgetType=jsonStr(j,"type");b.clockConfiguredAnalog=jsonStr(j,"style")=="analog";b.clockIsAnalog=b.clockConfiguredAnalog;return b;}
void handleWidgetStateInvalidated(const std::string&){++invalidated;}
void registerWidgetSession(const std::string&,const std::string&);
void handleUiSessionClosedOrInvalidated(const std::string&);
void extractStateFromUiTree(DeckButton&){}
void syncActiveFolderToButtons(SDL_Renderer*){buttons_=folders_[0].widgets;}
bool handleMd3WidgetUpsert(const std::string&,const Json&,SDL_Renderer*);
const DeckButton* findSpotifyPlayAction(const DeckButton&) const;
};
void DeckButton::cleanupTextures(){}

static void pauseInvalidatedMusic(DeckButton& button) {
    if (button.widgetType != "MusicPlayer") return;
    button.progressPositionMs = button.getCurrentProgressMs(SDL_GetTicks64(), button.progressDurationMs > 0);
    button.progressRate = 0;
    button.progressAnchorTicks = 0;
    button.progressAnchorOffsetMs = 0;
    button.musicIsPlaying = false;
}

bool SessionState::handleMd3WidgetUpsert(const std::string& folderId, const nlohmann::json& widgetJson, SDL_Renderer* renderer) {
    if (!widgetJson.is_object()) return false;
    std::string wid = jsonStr(widgetJson, "id", "");
    if (wid.empty()) return false;
    bool reopen = false;

    // Also check if the widget is currently active in buttons_ so we don't lose its live uiTree/sessionId
    DeckButton* liveBtn = getButtonById(wid);

    std::string targetFolderId = folderId.empty() ? currentFolderId_ : folderId;
    for (auto& f : folders_) {
        if (f.id == targetFolderId) {
            DeckButton newBtn = parseMd3Widget(widgetJson, f.id);
            bool found = false;
            for (auto& w : f.widgets) {
                if (w.widgetId == wid) {
                    const DeckButton& src = (liveBtn && !liveBtn->uiTree.is_null()) ? *liveBtn : w;
                    const bool clockModeChanged = newBtn.widgetType == "Clock" && w.widgetType == "Clock" &&
                                                  w.clockConfiguredAnalog != newBtn.clockConfiguredAnalog;
                    const bool sliderValueVisibilityChanged = newBtn.widgetType == "Slider" && w.widgetType == "Slider" &&
                        w.sliderShowValue != newBtn.sliderShowValue;
                    if (clockModeChanged || sliderValueVisibilityChanged) {
                        if (liveBtn && liveBtn->folderId == f.id) {
                            liveBtn->uiTree = nullptr;
                            handleWidgetStateInvalidated(wid);
                            reopen = true;
                        }
                    } else {
                        copyRuntimeState(src, newBtn);
                    }
                    w.cleanupTextures();
                    w = std::move(newBtn);
                    if (!w.uiTree.is_null()) extractStateFromUiTree(w);
                    found = true;
                    break;
                }
            }
            if (!found) {
                f.widgets.push_back(std::move(newBtn));
            }
            break;
        }
    }

    if (targetFolderId == currentFolderId_) {
        syncActiveFolderToButtons(renderer);
    }
    return reopen;
}

const DeckButton* SessionState::findSpotifyPlayAction(const DeckButton& player) const {
    if (player.widgetType != "MusicPlayer" || player.musicHasTrack) return nullptr;
    std::string source = player.musicInstanceId + " " + player.musicProviderName + " " + player.musicSourceName;
    std::transform(source.begin(), source.end(), source.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    const bool spotifySource = source.find("spotify") != std::string::npos || source.find("spicetify") != std::string::npos;
    if (!player.musicInstanceId.empty() && !spotifySource) return nullptr;
    if (player.spotifyPlayAction) return &player;
    for (const auto& button : buttons_) {
        if (button.folderId == player.folderId && button.spotifyPlayAction) return &button;
    }
    return nullptr;
}

void SessionState::registerWidgetSession(const std::string& widgetId, const std::string& sessionId) {
    if (widgetId.empty() || sessionId.empty()) return;
    for (auto it = sessionToWidget_.begin(); it != sessionToWidget_.end();) {
        if (it->second == widgetId && it->first != sessionId) it = sessionToWidget_.erase(it);
        else ++it;
    }
    sessionToWidget_[sessionId] = widgetId;
    const auto registerSession = [&](DeckButton& button) {
        if (button.sessionId == sessionId) return;
        button.sessionId = sessionId;
        button.revision = 0;
        button.primaryNodeId.clear();
        button.primaryNodeEvents.clear();
    };
    if (DeckButton* btn = getButtonById(widgetId)) {
        registerSession(*btn);
    }
    for (auto& f : folders_) {
        for (auto& w : f.widgets) {
            if (w.widgetId == widgetId) {
                registerSession(w);
            }
        }
    }
}

void SessionState::handleUiSessionClosedOrInvalidated(const std::string& sessionId) {
    if (sessionId.empty()) return;
    auto it = sessionToWidget_.find(sessionId);
    if (it != sessionToWidget_.end()) {
        std::string wid = it->second;
        sessionToWidget_.erase(it);
        if (DeckButton* btn = getButtonById(wid); btn && btn->sessionId == sessionId) {
            btn->sessionId.clear();
            btn->revision = 0;
            btn->primaryNodeId.clear();
            btn->primaryNodeEvents.clear();
            pauseInvalidatedMusic(*btn);
        }
        for (auto& f : folders_) {
            for (auto& w : f.widgets) {
                if (w.widgetId == wid && w.sessionId == sessionId) {
                    w.sessionId.clear();
                    w.revision = 0;
                    w.primaryNodeId.clear();
                    w.primaryNodeEvents.clear();
                    pauseInvalidatedMusic(w);
                }
            }
        }
    }
}

const Json& object(const Json& value, const char* key) {
    const auto it = value.find(key);
    return it != value.end() && it->is_object() ? *it : emptyObject;
}

const Json& children(const Json& value) {
    const auto it = value.find("children");
    return it != value.end() && it->is_array() ? *it : emptyArray;
}

int alignedOffset(const std::string& align, int free) {
    if (align == "center") return free / 2;
    return align == "end" || align == "right" || align == "bottom" ? free : 0;
}

SDL_Rect inset(SDL_Rect box, int padding) {
    const int x = std::min(box.w / 2, padding);
    const int y = std::min(box.h / 2, padding);
    return {box.x + x, box.y + y, box.w - x * 2, box.h - y * 2};
}

bool textComponent(const std::string& type) {
    return type == "ui.text" || type == "macrodeck.progress-text" || type == "macrodeck.dynamic-text";
}

bool levelComponent(const std::string& type) {
    return type == "ui.slider" || type == "macrodeck.slider" || type == "ui.dial";
}

struct Layout {
    struct Box {
        const Json* node = nullptr;
        SDL_Rect area{};
        std::vector<Box> child;
        bool supported = true;
        bool textFits = true;
        int parentCross = 0;
        // A rotated box draws its children inside content and then turns them about the pivot.
        double rotation = 0;
        SDL_FPoint pivot{};
        SDL_Rect content{};
    };

    FakeUi& ui;
    const DeckButton& button;
    const int& state;
    const AppConfig& config;
    const int basis;
    const double cellScale;
    const Uint64 now;
    int tileRadius = 0;
    int remainingNodes = 1200;

    int length(const Json& props, const char* key, SDL_Rect parent, int fallback = 0, int cross = 0) const {
        const auto it = props.find(key);
        if (it == props.end()) return fallback;
        double pixels = fallback;
        if (it->is_number()) {
            pixels = it->get<double>() * basis;
        } else if (it->is_object()) {
            pixels = jsonDouble(*it, "basis", fallback / static_cast<double>(basis)) * basis;
            const double parentFraction = jsonDouble(*it, "ofParent", -1);
            if (parentFraction >= 0) pixels = parentFraction * std::min(parent.w, parent.h);
            const double maxCross = jsonDouble(*it, "maxOfCross", -1);
            const double maxCell = jsonDouble(*it, "maxOfCell", -1);
            if (maxCross >= 0 && cross > 0) pixels = std::min(pixels, maxCross * cross);
            if (maxCell >= 0) pixels = std::min(pixels, maxCell * 120 * cellScale);
        }
        return std::isfinite(pixels) ? static_cast<int>(std::lround(std::clamp(pixels, 0.0, 2560.0))) : fallback;
    }

    std::string label(const Json& node, const Json& props, const std::string& type) const {
        if (type == "macrodeck.dynamic-text") {
            const auto& culture = widgetCulture();
            const int language = culture.rfind("tr", 0) == 0 ? 0 : culture.rfind("en", 0) == 0 ? 1 : config.language;
            return dynamicLabel(props, button, language);
        }
        const auto id = jsonStr(node, "id");
        const auto key = id.substr(id.find_last_of("./:") + 1);
        if (button.widgetType == "Countdown" && button.countdownIsIdle() &&
            (type == "macrodeck.progress-text" || key == "time" || key == "timeFallback" ||
             key == "remaining" || key == "readout" || key == "countdownTime")) {
            return button.countdownReadout(now);
        }
        if (button.widgetType == "Slider" &&
            (key == "value" || key == "lead" || key == "valueText" || key == "percent")) {
            if (!button.sliderShowValue) return {};
            return sliderReadout(button);
        }
        if (type == "macrodeck.progress-text") {
            if (button.widgetType == "MusicPlayer" && !button.musicHasTrack) return {};
            const auto timer = button.widgetType == "Countdown" || button.widgetType == "Stopwatch";
            if (timer && !button.treeHasProgress) {
                const auto text = widgetNodeText(node, props);
                if (!text.empty()) return text;
            }
            auto format = jsonStr(props, "format", "elapsed");
            if (format == "duration" && button.progressDurationMs > 0) {
                return DeckButton::formatDurationMs(button.progressDurationMs);
            }
            if (format == "remaining" && button.progressDurationMs > 0) {
                if (button.widgetType == "Countdown") return button.countdownReadout(now);
                return DeckButton::formatDurationMs(button.progressDurationMs - button.getCurrentProgressMs(now));
            }
            if (format == "elapsed") {
                const bool bounded = button.widgetType == "MusicPlayer" && button.progressDurationMs > 0;
                return DeckButton::formatDurationMs(button.getCurrentProgressMs(now, bounded));
            }
            return {};
        }
        return widgetNodeText(node, props);
    }

    bool bold(const Json& props) const {
        const auto weight = jsonStr(props, "weight");
        return weight == "bold" || weight == "semibold" || weight == "semi-bold" || jsonInt(props, "weight") >= 600;
    }

    int fontSize(const Json& props, SDL_Rect box, int parentCross = 0) const {
        return std::clamp(length(props, "size", box, std::max(8, basis / 8), parentCross), 4, 160);
    }

    const Json* responsiveChild(const Json& node, const SDL_Rect& box) const {
        const double cellPixels = 120 * cellScale;
        return selectResponsiveChild(node, box.w / cellPixels, box.h / cellPixels);
    }

    SDL_Point measure(const Json& node, SDL_Rect bounds, int depth = 0, int parentCross = 0) {
        if (depth > 25 || --remainingNodes < 0 || !node.is_object()) return {};
        const auto type = jsonStr(node, "type");
        const auto& props = object(node, "properties");
        if (type == "ui.responsive") {
            const auto* choice = responsiveChild(node, bounds);
            return choice ? measure(*choice, bounds, depth + 1, parentCross) : SDL_Point{};
        }
        const auto& items = children(node);
        if (type == "ui.first-fit" && !items.empty()) return measure(items.back(), bounds, depth + 1, parentCross);
        if (textComponent(type)) {
            const int size = fontSize(props, bounds, parentCross);
            auto* font = ui.widgetFont(size, bold(props), jsonStr(props, "fontFace"));
            const auto text = label(node, props, type);
            const int line = font ? TTF_FontLineSkip(font) : size;
            const int width = ui.getTextWidth(font, text);
            const int wrappedRows = jsonBool(props, "wrap") ?
                std::clamp((width + std::max(1, bounds.w) - 1) / std::max(1, bounds.w), 1,
                           std::clamp(jsonInt(props, "maxLines", 4), 1, 12)) : 1;
            return {jsonBool(props, "wrap") ? std::min(width, bounds.w) : width, text.empty() ? 0 : line * wrappedRows};
        }
        if (type == "ui.icon" || type == "ui.image") {
            const int size = length(props, "size", bounds, basis / 4);
            return {size, size};
        }
        if (type == "ui.range-bar" || type == "macrodeck.progress-bar" || (levelComponent(type) && type != "ui.dial")) {
            const int thickness = length(props, "thickness", bounds, std::max(2, basis / 22));
            return jsonStr(props, "direction") == "vertical" ? SDL_Point{thickness, 0} : SDL_Point{0, thickness};
        }
        if (type == "ui.gauge" || type == "ui.dial" || type == "macrodeck.clock-dial" || type == "ui.chart") {
            const int natural = type == "macrodeck.clock-dial" ? basis * 4 / 5 :
                                (type == "ui.gauge" || type == "ui.dial" ? basis / 2 : 0);
            return {natural, natural};
        }
        if (type == "ui.grid") {
            const int min = length(props, "minCellSize", bounds);
            const int columns = gridColumns(props, bounds, min);
            const int statedRows = jsonInt(props, "rows");
            const int rows = min == 0 && statedRows > 0 ? std::clamp(statedRows, 1, 32) :
                             std::max(1, (static_cast<int>(items.size()) + columns - 1) / columns);
            const int gap = length(props, "gap", bounds);
            int rowHeight = min;
            int columnWidth = min;
            for (const auto& item : items) {
                const auto size = measure(item, bounds, depth + 1);
                columnWidth = std::max(columnWidth, size.x);
                rowHeight = std::max(rowHeight, size.y);
            }
            const int padding = length(props, "padding", bounds);
            return {std::min(2560, columns * columnWidth + (columns - 1) * gap + 2 * padding),
                    std::min(2560, rows * rowHeight + (rows - 1) * gap + 2 * padding)};
        }
        const bool stack = type == "ui.stack" || type == "ui.button" || type == "ui.list";
        const bool across = jsonStr(props, "direction") == "horizontal";
        const int padding = length(props, "padding", bounds);
        const int gap = length(props, "gap", bounds);
        const auto inner = inset(bounds, padding);
        SDL_Point size{};
        for (const auto& item : items) {
            auto child = measure(item, inner, depth + 1, stack ? (across ? inner.h : inner.w) : 0);
            const auto& style = object(item, "properties");
            if (across) child.x = length(style, "mainSize", inner, child.x, inner.h);
            else child.y = length(style, "mainSize", inner, child.y, inner.w);
            size.x = stack && across ? size.x + child.x : std::max(size.x, child.x);
            size.y = stack && !across ? size.y + child.y : std::max(size.y, child.y);
        }
        if (stack && !items.empty()) {
            (across ? size.x : size.y) += gap * static_cast<int>(items.size() - 1);
        }
        if (type == "ui.button" && items.empty()) size = {basis / 4, basis / 4};
        return {std::min(size.x + padding * 2, 2560), std::min(size.y + padding * 2, 2560)};
    }

    Box layout(const Json& node, SDL_Rect area, int depth = 0, int parentCross = 0) {
        Box box{&node, area, {}, true, true, parentCross};
        if (depth > 28 || --remainingNodes < 0 || !node.is_object()) {
            box.supported = false;
            return box;
        }
        const auto type = jsonStr(node, "type");
        const auto& props = object(node, "properties");
        const auto& items = children(node);
        if (type == "ui.responsive") {
            const auto* choice = responsiveChild(node, area);
            if (choice) return layout(*choice, area, depth + 1, parentCross);
            box.supported = false;
            return box;
        }
        if (type == "ui.first-fit") {
            for (const auto& item : items) {
                box = layout(item, area, depth + 1, parentCross);
                if (box.supported && box.textFits) return box;
            }
            if (items.empty()) box.supported = false;
            return box;
        }
        const bool stack = type == "ui.stack" || type == "ui.button" || type == "ui.list";
        const bool layer = type == "ui.layer";
        const bool modifier = type == "ui.modifier" && !props.contains("mask");
        const bool transform = type == "ui.transform";
        const bool text = textComponent(type);
        const bool grid = type == "ui.grid";
        const bool leaf = text || type == "ui.image" || type == "ui.icon" ||
                          type == "ui.range-bar" || type == "macrodeck.progress-bar" || type == "ui.spacer" ||
                          type == "ui.shape" || type == "ui.gauge" || type == "ui.chart" ||
                          type == "macrodeck.clock-dial" || levelComponent(type);
        const int maxVersion = type == "macrodeck.dynamic-text" || type == "ui.stack" || type == "ui.button" || type == "ui.icon" ? 2 : 1;
        const bool version = jsonInt(node, "requiredComponentVersion", 1) <= maxVersion;
        if (!version || (!stack && !layer && !modifier && !transform && !grid && !leaf)) {
            if (node.contains("fallback")) return layout(node["fallback"], area, depth + 1, parentCross);
            box.supported = false;
            return box;
        }
        if (text) {
            const int size = fontSize(props, area, parentCross);
            const int smallest = std::clamp(length(props, "minSize", area, size, parentCross), 4, size);
            auto* font = ui.widgetFont(smallest, bold(props), jsonStr(props, "fontFace"));
            box.textFits = ui.getTextWidth(font, label(node, props, type)) <= area.w && (!font || TTF_FontHeight(font) <= area.h + 1);
        }
        if (leaf || items.empty()) return box;
        if (grid) return layoutGrid(node, area, depth);

        if (modifier) {
            const auto& frame = object(props, "frame");
            const int width = std::min(area.w, length(frame, "width", area,
                             length(frame, "maxWidth", area, area.w)));
            const int height = std::min(area.h, length(frame, "height", area,
                              length(frame, "maxHeight", area, area.h)));
            const double ratio = jsonDouble(frame, "aspectRatio");
            const int fittedW = ratio > 0 ? std::min(width, static_cast<int>(std::min(width * 1.0, height * ratio))) : width;
            const int fittedH = ratio > 0 ? std::min(height, static_cast<int>(std::min(height * 1.0, fittedW / ratio))) : height;
            area = {area.x + (area.w - fittedW) / 2, area.y + (area.h - fittedH) / 2, fittedW, fittedH};
            box.area = area;
        }
        if (transform) {
            const auto zoom = jsonDouble(props, "zoom", jsonDouble(props, "scale", 1));
            const double scale = zoom <= 0 ? 1 : std::clamp(zoom, 0.1, 4.0);
            const int w = static_cast<int>(std::lround(std::min(4096.0, area.w * scale)));
            const int h = static_cast<int>(std::lround(std::min(4096.0, area.h * scale)));
            const double pivotX = std::clamp(jsonDouble(props, "originX", 0.5), -2.0, 3.0);
            const double pivotY = std::clamp(jsonDouble(props, "originY", 0.5), -2.0, 3.0);
            const double offsetX = std::clamp(jsonDouble(props, "offsetX"), -4.0, 4.0);
            const double offsetY = std::clamp(jsonDouble(props, "offsetY"), -4.0, 4.0);
            const int x = area.x + static_cast<int>(std::lround((area.w - w) * pivotX + area.w * offsetX));
            const int y = area.y + static_cast<int>(std::lround((area.h - h) * pivotY + area.h * offsetY));
            area = {x, y, w, h};
            const double rotation = jsonDouble(props, "rotation", jsonDouble(props, "rotate", 0));
            if (std::isfinite(rotation)) box.rotation = std::remainder(rotation, 360.0);
            box.pivot = {static_cast<float>(x + w * pivotX), static_cast<float>(y + h * pivotY)};
            box.content = area;
        }
        const SDL_Rect inner = inset(area, length(props, "padding", area));
        const bool across = jsonStr(props, "direction") == "horizontal";
        const int span = across ? inner.w : inner.h;
        const int cross = across ? inner.h : inner.w;
        int gap = length(props, "gap", inner);
        if (items.size() > 1) gap = std::min(gap, span / static_cast<int>(items.size() - 1));
        const int available = span - gap * static_cast<int>(items.size() - 1);
        const bool list = type == "ui.list";
        const bool clipStart = jsonStr(props, "overflow") == "clip-start" || (list && jsonStr(props, "anchor") == "end");
        std::vector<int> extents;
        std::vector<int> crossExtents;
        int fixed = 0;
        int fills = 0;
        if (stack) {
            for (const auto& item : items) {
                const auto& style = object(item, "properties");
                const auto natural = measure(item, inner, depth + 1, cross);
                const auto childType = jsonStr(item, "type");
                const bool autoFill = !style.contains("mainSize") && !style.contains("fill") &&
                    (childType == "macrodeck.clock-dial" || (button.widgetType == "Gauges" && childType == "ui.grid"));
                const bool fill = !list && !clipStart &&
                    (autoFill || (jsonBool(style, "fill") && !style.contains("mainSize")));
                const int contentExtent = across ? natural.x : natural.y;
                const int extent = list ? contentExtent : length(style, "mainSize", inner, contentExtent, cross);
                extents.push_back(fill ? -1 : extent);
                crossExtents.push_back(across ? natural.y : natural.x);
                if (fill) ++fills;
                else fixed += extent;
            }
        }
        if (stack && fixed > available) box.textFits = false;
        const auto justify = jsonStr(props, "justify", "start");
        const auto align = jsonStr(props, "align", "stretch");
        const int leftover = std::max(0, available - fixed);
        int offset = clipStart && fixed > available ? available - fixed :
                     (fills == 0 ? alignedOffset(justify, leftover) : 0);
        if (fills == 0 && justify == "space-between" && items.size() > 1) {
            gap += leftover / static_cast<int>(items.size() - 1);
        }
        int consumed = 0;
        int shrinkSum = 0;
        size_t index = 0;
        for (const auto& item : items) {
            SDL_Rect position = inner;
            if (stack) {
                int extent = extents[index];
                if (extent < 0) {
                    extent = fills > 0 ? leftover / fills : 0;
                } else if (!list && !clipStart && fixed > available) {
                    shrinkSum += extent;
                    const int scaledEnd = static_cast<int>((static_cast<int64_t>(shrinkSum) * available) / fixed);
                    extent = scaledEnd - consumed;
                    consumed = scaledEnd;
                }
                const bool childFills = jsonBool(object(item, "properties"), "fill");
                const int width = align == "stretch" || childFills ? cross : std::min(cross, crossExtents[index]);
                const int insetCross = alignedOffset(across && align == "baseline" ? "end" : align, cross - width);
                position = across ? SDL_Rect{inner.x + offset, inner.y + insetCross, extent, width}
                                  : SDL_Rect{inner.x + insetCross, inner.y + offset, width, extent};
                offset += extent + gap;
            }
            auto sub = layout(item, position, depth + 1, stack ? cross : 0);
            box.supported = box.supported && sub.supported;
            box.textFits = box.textFits && sub.textFits;
            box.child.push_back(std::move(sub));
            ++index;
        }
        return box;
    }

    int gridColumns(const Json& props, SDL_Rect inner, int minCell) const {
        if (minCell <= 0) return std::clamp(jsonInt(props, "columns", 1), 1, 32);
        const int gap = length(props, "gap", inner);
        return std::clamp((inner.w + gap) / (minCell + gap), 1, 32);
    }

    Box layoutGrid(const Json& node, SDL_Rect area, int depth) {
        Box result{&node, area, {}, true, true};
        const auto& props = object(node, "properties");
        const auto inner = inset(area, length(props, "padding", area));
        const int minCell = length(props, "minCellSize", inner);
        const int columns = gridColumns(props, inner, minCell);
        const int fixedRows = minCell > 0 ? 0 : std::clamp(jsonInt(props, "rows"), 0, 32);
        const int limit = fixedRows > 0 ? fixedRows : 32;
        struct Slot { const Json* item; int x, y, w, h; };
        std::vector<Slot> placed;
        std::array<uint32_t, 32> occupied{};
        int usedRows = 0;
        for (const auto& item : children(node)) {
            const auto& style = object(item, "properties");
            const int width = std::clamp(jsonInt(style, "columnSpan", 1), 1, columns);
            const int height = std::clamp(jsonInt(style, "rowSpan", 1), 1, limit);
            bool found = false;
            for (int y = 0; y + height <= limit && !found; ++y) {
                for (int x = 0; x + width <= columns && !found; ++x) {
                    const uint32_t bits = static_cast<uint32_t>(((uint64_t{1} << width) - 1) << x);
                    if (std::any_of(occupied.begin() + y, occupied.begin() + y + height,
                                    [&](uint32_t row) { return (row & bits) != 0; })) continue;
                    for (int row = y; row < y + height; ++row) occupied[row] |= bits;
                    placed.push_back({&item, x, y, width, height});
                    usedRows = std::max(usedRows, y + height);
                    found = true;
                }
            }
            if (!found) result.textFits = false;
        }
        const int rows = std::max(1, fixedRows > 0 ? fixedRows : usedRows);
        int gap = length(props, "gap", inner);
        if (columns > 1) gap = std::min(gap, inner.w / (columns - 1));
        if (rows > 1) gap = std::min(gap, inner.h / (rows - 1));
        const auto start = [gap](int index, int total, int count) {
            return index * (total - (count - 1) * gap) / count + index * gap;
        };
        for (const auto& slot : placed) {
            const int x = start(slot.x, inner.w, columns);
            const int y = start(slot.y, inner.h, rows);
            const int width = start(slot.x + slot.w, inner.w, columns) - x - gap;
            const int height = start(slot.y + slot.h, inner.h, rows) - y - gap;
            auto child = layout(*slot.item, {inner.x + x, inner.y + y, width, height}, depth + 1);
            result.supported = result.supported && child.supported;
            result.textFits = result.textFits && child.textFits;
            result.child.push_back(std::move(child));
        }
        return result;
    }

};


Json read(const char* path){std::ifstream f(path);assert(f);Json j;f>>j;return j;}
const Json* find(const Json& n,const std::string& leaf){if(jsonStr(n,"id")==leaf)return &n;for(const auto& c:children(n))if(auto p=find(c,leaf))return p;return nullptr;}
const Layout::Box* findBox(const Layout::Box& b,const std::string& id){if(b.node&&jsonStr(*b.node,"id")==id)return &b;for(const auto& c:b.child)if(auto p=findBox(c,id))return p;return nullptr;}
int main(){
 testWidgetSessionRecovery();
 testMusicArtwork();
 testConfigRecovery();
 testSliderRange();
 testGif();
 testAnimationPlayer();
 testServerClock();
 testMotion();
 testRotatedTouch();
 testHttpResponse();
 testSessionRenewal();
 testFolderHistory();
 assert(*parseReleaseVersion("v1.0.1") > *parseReleaseVersion("v1.0.0"));
 assert(*parseReleaseVersion("v1.10.0") > *parseReleaseVersion("v1.9.9"));
 assert(parseReleaseVersion("1.0.1")==parseReleaseVersion("v1.0.1"));
 assert(!parseReleaseVersion("v1.0") && !parseReleaseVersion("v1.0.1-rc1"));
 ConnectionTest connection;
 connection.pong(0,2500);assert(connection.pingMs_==-1 && connection.awaitingPong_);
 connection.pong(1,10);assert(connection.pingMs_>=10 && !connection.awaitingPong_);
 connection.pong(1,2500);assert(connection.pingMs_<100);
 connection.pingSequence_=2;connection.awaitingPong_=true;
 connection.pong(2,1800);assert(connection.pingMs_<100);
 connection.pingSequence_=3;connection.awaitingPong_=true;
 connection.pong(3,1800);assert(connection.pingMs_>=1800);
 setWidgetLocalization(read("tests/fixtures/catalog.json"));
 assert(widgetCulture()=="tr-TR");
 SessionState sessions;DeckFolder folder;folder.id="folder";
 DeckButton clock;clock.widgetId="clock";clock.folderId="folder";clock.widgetType="Clock";clock.clockConfiguredAnalog=true;clock.clockIsAnalog=true;clock.sessionId="old";clock.uiTree={{"id","old-dial"}};
 folder.widgets.push_back(clock);sessions.folders_.push_back(folder);sessions.buttons_.push_back(clock);
 assert(sessions.handleMd3WidgetUpsert("folder",{{"id","clock"},{"type","Clock"},{"style","digital"}},nullptr));
 assert(sessions.invalidated==1);assert(!sessions.buttons_[0].clockIsAnalog);assert(sessions.buttons_[0].uiTree.is_null());assert(sessions.buttons_[0].sessionId.empty());
 sessions.buttons_[0].sessionId="new";sessions.buttons_[0].uiTree={{"id","digital"}};
 assert(!sessions.handleMd3WidgetUpsert("folder",{{"id","clock"},{"type","Clock"},{"style","digital"}},nullptr));
 assert(sessions.buttons_[0].sessionId=="new");
 sessions.registerWidgetSession("clock","new");sessions.buttons_[0].revision=12;
 sessions.registerWidgetSession("clock","new");assert(sessions.buttons_[0].revision==12);
 sessions.registerWidgetSession("clock","reopened");
 sessions.handleUiSessionClosedOrInvalidated("new");
 assert(sessions.buttons_[0].sessionId=="reopened" && sessions.buttons_[0].revision==0);
 DeckButton player;player.widgetType="MusicPlayer";player.musicProviderName="Spotify";player.spotifyPlayAction=true;
 assert(sessions.findSpotifyPlayAction(player)==&player);player.musicHasTrack=true;assert(!sessions.findSpotifyPlayAction(player));
 player.musicHasTrack=false;player.musicInstanceId="other";player.musicProviderName="Other";assert(!sessions.findSpotifyPlayAction(player));
 const auto weather=read("tests/fixtures/Weather-tree.json")["tree"]["root"];
 DeckButton w;fillWeatherDetails(weather,w,false);
 assert(w.weatherTemp=="15°");assert(!w.weatherCondition.empty());assert(w.weatherHighLow=="Y: 17° D: 14°");
 const auto slider=read("tests/fixtures/Slider-tree.json")["tree"]["root"];
 const auto* value=find(slider,"slider.value");assert(value);assert(widgetNodeText(*value,(*value)["properties"])=="100 %");
 assert(localizedWidgetText({{"scope","missing"},{"key","missing"}}).empty());
 setWidgetLocalization({{"culture","en"},{"translations",{{"test:braces","{a}/{b}"}}}});
 assert(localizedWidgetText({{"scope","test"},{"key","braces"},{"arguments",{{"a","{b}"},{"b",5}}}})=="{b}/5");
 setWidgetLocalization(read("tests/fixtures/catalog.json"));
 DeckButton timer;timer.countdownConfiguredMs=600000;timer.progressDurationMs=600999;timer.progressRate=0;
 assert(timer.countdownIsIdle());assert(timer.countdownReadout(1000)=="10:00");
 timer.countdownIsRunning=true;timer.progressRate=1;timer.progressAnchorTicks=1000;
 assert(timer.countdownReadout(1000)=="10:00");assert(timer.countdownReadout(1999)=="10:00");
 assert(timer.countdownReadout(2000)=="9:59");
 timer.progressPositionMs=2000;
 assert(timer.countdownReadout(2000)=="9:57");
 timer.countdownIsRunning=false;timer.countdownIsPaused=true;timer.progressRate=0;
 assert(!timer.countdownIsIdle());assert(timer.countdownReadout(5000)=="9:58");
 DeckButton stopwatch;stopwatch.progressRate=0;stopwatch.progressPositionMs=0;assert(stopwatch.getCurrentProgressMs(900000,false)==0);
 stopwatch.progressAnchorTicks=1000;stopwatch.progressRate=1;assert(stopwatch.getCurrentProgressMs(1123,false)==123);
 std::tm date{};date.tm_year=126;date.tm_mon=10;date.tm_mday=21;date.tm_wday=6;
 assert(formatClockDate(date,"date-long",0)=="21 Kasım Cumartesi");assert(formatClockDate(date,"date-iso",0)=="2026-11-21");
 FakeUi fake;AppConfig cfg;
 for(const auto& icon:{"device-desktop","device-laptop","device-phone","device-tablet","device-watch","device-headphones","device-gamepad","device-mouse","device-keyboard","device-speaker","battery","battery-charging"}){int before=iconDraws;fake.drawVectorIcon(icon,30,30,24,{255,255,255,255});assert(iconDraws>before);}
 fake.drawText(&fake.font,"LABEL",50,6,{255,255,255,255},true,100,false,false,true);
 assert(drawn.back().y==0);assert(drawn.back().h==12);
 for(const auto& align:{"left","center","right"}){drawn.clear();fake.drawWrappedText(&fake.font,"LABEL",{0,0,100,30},"top",align,{255,255,255,255});assert(!drawn.empty());assert(drawn.back().y>=0);assert(drawn.back().y+drawn.back().h<=30);}
 // Layout holds the state reference but does not access it during these geometry checks.
 const int mockState=0;
 DeckButton s;s.widgetType="Slider";s.sliderShowValue=true;s.sliderMin=0;s.sliderMax=100;s.sliderLevel=1;
 Layout sl{fake,s,mockState,cfg,100,1.0,1000};auto sb=sl.layout(slider,{0,0,100,300});
 auto* track=findBox(sb,"slider.track");auto* percent=findBox(sb,"slider.value");assert(track&&percent);assert(percent->area.y>=track->area.y+track->area.h);assert(percent->area.y+percent->area.h<=300);
 s.sliderShowValue=false;s.sliderValueText="100 %";
 assert(sl.label(*value,(*value)["properties"],"ui.text").empty());
 auto gauges=read("tests/fixtures/Gauges-tree.json")["tree"]["root"];DeckButton g;g.widgetType="Gauges";g.width=2;g.height=1;
 Layout gl{fake,g,mockState,cfg,100,1.0,1000};auto gb=gl.layout(gauges,{0,0,220,100});
 auto* ring=findBox(gb,"gauges.layout.c3-grid.g0.dial.ring");assert(ring);assert(ring->area.w>50);assert(ring->area.h>30);
 auto* last=findBox(gb,"gauges.layout.c3-grid.g2.dial.ring");assert(last);assert(last->area.y==ring->area.y);assert(last->area.w==ring->area.w||std::abs(last->area.w-ring->area.w)<=1);
 g.width=1;g.height=2;
 Layout tall{fake,g,mockState,cfg,100,100.0/120,1000};auto tallBox=tall.layout(gauges,{0,0,100,213});
 const auto* topGauge=findBox(tallBox,"gauges.layout.c1-grid.g0.dial.ring");
 const auto* bottomGauge=findBox(tallBox,"gauges.layout.c1-grid.g2.dial.ring");
 assert(topGauge && bottomGauge && topGauge->area.x==bottomGauge->area.x && topGauge->area.y<bottomGauge->area.y);
 const Json fontProps={{"size",{{"basis",0.28},{"maxOfCross",0.50}}},{"fontFace","arial-400-5-upright"},{"text","Test"}};
 assert(tall.fontSize(fontProps,{0,0,100,80})==28);
 assert(tall.fontSize(fontProps,{0,0,100,12},40)==20);
 tall.measure({{"type","ui.text"},{"properties",fontProps}},{0,0,100,80});
 assert(fake.fontFace=="arial-400-5-upright");
 auto battery=read("tests/fixtures/Battery-tree.json")["tree"]["root"];auto* glyph=find(battery,"battery.single.square.dial.centre.glyph");assert(glyph);assert(widgetIconName((*glyph)["properties"])=="device-laptop");
 std::cout<<"PASS: widget recovery and command feedback, artwork, config recovery, sliders, HTTP, navigation, animations, clock offset, motion, rotation, ping, widget timing and layout\n";
}
