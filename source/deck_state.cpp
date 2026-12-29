#include "deck_state.hpp"
#include "deck_state_internal.hpp"
#include <SDL2/SDL_image.h>
#include <algorithm>
#include <set>
#include <cmath>
#include <cstdio>

std::string trimText(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    while (!s.empty() && (s.front() == '\n' || s.front() == '\r' || s.front() == ' ' || s.front() == '\t')) {
        s.erase(0, 1);
    }
    return s;
}

void DeckButton::cleanupTextures() {
    iconTexture = nullptr;
    if (labelTexture) {
        SDL_DestroyTexture(labelTexture);
        labelTexture = nullptr;
    }
    loadedResourceId.clear();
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

void DeckButton::updateAnimations(Uint64 nowTicks, float deltaSec) {
    if (deltaSec <= 0.0f) deltaSec = 0.016f;
    if (deltaSec > 0.1f) deltaSec = 0.1f;

    const float held = std::min(deltaSec, pressFeedbackSeconds);
    pressFeedbackSeconds -= held;
    const float press = isPressed ? deltaSec : held;
    visualPressFraction = std::min(1.0f, visualPressFraction + press / 0.020f);
    if (!isPressed) {
        visualPressFraction = std::max(0.0f, visualPressFraction - (deltaSec - held) / 0.140f);
    }

    // Macro Deck 3 slider transition:
    // When actively sliding or recently released, track instantaneous touch without lag
    if (visualSliderLevel < 0.0f) {
        visualSliderLevel = sliderLevel;
    } else {
        if (lastLocalSlideTick > 0 && (nowTicks >= lastLocalSlideTick) && (nowTicks - lastLocalSlideTick < 350)) {
            visualSliderLevel = sliderLevel;
        } else {
            float diff = sliderLevel - visualSliderLevel;
            if (std::fabs(diff) < 0.002f) {
                visualSliderLevel = sliderLevel;
            } else {
                float maxStep = deltaSec / 0.050f;
                if (diff > 0.0f) {
                    visualSliderLevel = std::min(sliderLevel, visualSliderLevel + maxStep);
                } else {
                    visualSliderLevel = std::max(sliderLevel, visualSliderLevel - maxStep);
                }
            }
        }
    }
    lastAnimUpdateTick = nowTicks;
}

DeckState::DeckState() {
    IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP);
}

DeckState::~DeckState() {
    reset(nullptr);
    IMG_Quit();
}

void DeckState::reset(SDL_Renderer* renderer) {
    (void)renderer;
    for (auto& b : buttons_) {
        b.cleanupTextures();
    }
    buttons_.clear();
    for (auto& f : folders_) {
        for (auto& w : f.widgets) {
            w.cleanupTextures();
        }
    }
    folders_.clear();
    folderHistory_.clear();
    sessionToWidget_.clear();
    currentFolderId_.clear();

    for (auto& kv : resourceCache_) {
        if (kv.second.texture) SDL_DestroyTexture(kv.second.texture);
    }
    resourceCache_.clear();
    resourceCacheBytes_ = 0;
    nextResourceOrder_ = 0;
    profiles_.clear();
    currentProfileId_.clear();
    currentProfileName_ = "Default";
}

bool parseHexColor(const std::string& hexStr, uint8_t& r, uint8_t& g, uint8_t& b) {
    if (hexStr.empty()) return false;
    std::string s = hexStr;
    if (s[0] == '#') s = s.substr(1);
    if (s.size() == 3) {
        std::string expanded;
        expanded.push_back(s[0]); expanded.push_back(s[0]);
        expanded.push_back(s[1]); expanded.push_back(s[1]);
        expanded.push_back(s[2]); expanded.push_back(s[2]);
        s = expanded;
    }
    if (s.size() == 6 || s.size() == 8) {
        try {
            r = static_cast<uint8_t>(std::stoul(s.substr(0, 2), nullptr, 16));
            g = static_cast<uint8_t>(std::stoul(s.substr(2, 2), nullptr, 16));
            b = static_cast<uint8_t>(std::stoul(s.substr(4, 2), nullptr, 16));
            return true;
        } catch (...) {
            return false;
        }
    }
    return false;
}

// ============================================================================
// Macro Deck 2 Legacy Handlers
// ============================================================================

void DeckState::handleConfig(const nlohmann::json& j) {
    if (!folders_.empty()) return; // Never let legacy MD2 GET_CONFIG overwrite modern MD3 folder grid
    rows_ = jsonInt(j, "Rows", 3);
    cols_ = jsonInt(j, "Columns", 6);
    spacing_ = jsonInt(j, "ButtonSpacing", 16);
    radius_ = jsonInt(j, "ButtonRadius", 28);
    if (rows_ < 1) rows_ = 3;
    if (cols_ < 1) cols_ = 6;
}

void DeckState::handleButtons(const nlohmann::json& j, SDL_Renderer* renderer) {
    if (!j.contains("Buttons") || !j["Buttons"].is_array()) return;

    for (auto& b : buttons_) {
        b.cleanupTextures();
    }
    buttons_.clear();

    for (const auto& bJson : j["Buttons"]) {
        updateSingleButton(bJson, renderer);
    }
}

void DeckState::handleUpdateButton(const nlohmann::json& j, SDL_Renderer* renderer) {
    if (j.contains("Buttons") && j["Buttons"].is_array()) {
        for (const auto& item : j["Buttons"]) {
            updateSingleButton(item, renderer);
        }
    } else {
        updateSingleButton(j, renderer);
    }
}

void DeckState::handleUpdateLabel(const nlohmann::json& j, SDL_Renderer* renderer) {
    handleUpdateButton(j, renderer);
}

void DeckState::updateSingleButton(const nlohmann::json& bJson, SDL_Renderer* renderer) {
    int x = jsonInt(bJson, "Position_X", -1);
    int y = jsonInt(bJson, "Position_Y", -1);
    if (x < 0 || y < 0) return;

    DeckButton* target = getButton(y, x);
    if (!target) {
        DeckButton newBtn;
        newBtn.posX = x;
        newBtn.posY = y;
        buttons_.push_back(newBtn);
        target = &buttons_.back();
    }

    std::string hex = jsonStr(bJson, "BackgroundColorHex", jsonStr(bJson, "BackColorHex", ""));
    if (!hex.empty()) {
        target->hasBgColor = parseHexColor(hex, target->bgR, target->bgG, target->bgB);
    }

    std::string lbl = trimText(jsonStr(bJson, "Label", ""));
    if (!lbl.empty()) {
        target->labelText = lbl;
    }

    if (bJson.contains("IconBase64")) {
        std::string newIcon = jsonStr(bJson, "IconBase64", "");
        if (newIcon != target->iconBase64) {
            target->iconBase64 = newIcon;
            bindButtonIcon(*target, renderer);
        }
    }

    if (bJson.contains("LabelBase64")) {
        std::string newLbl = jsonStr(bJson, "LabelBase64", "");
        if (newLbl != target->labelBase64) {
            target->labelBase64 = newLbl;
            if (target->labelTexture) {
                SDL_DestroyTexture(target->labelTexture);
                target->labelTexture = nullptr;
            }
            target->labelTexture = createTextureFromBase64(target->labelBase64, renderer, target->labelWidth, target->labelHeight);
        }
    }
}

// ============================================================================
// Macro Deck 3 Profile / Folder / Widget Parsing
// ============================================================================

std::string DeckState::handleMd3Profiles(const nlohmann::json& j, const std::string& preferredProfileId) {
    const nlohmann::json* arr = nullptr;
    if (j.is_array()) {
        arr = &j;
    } else if (j.is_object() && j.contains("profiles") && j["profiles"].is_array()) {
        arr = &j["profiles"];
    } else if (j.is_object() && j.contains("items") && j["items"].is_array()) {
        arr = &j["items"];
    }

    if (!arr) return currentProfileId_;
    if (arr->empty()) {
        profiles_.clear();
        currentProfileId_.clear();
        currentProfileName_ = "Default";
        return {};
    }

    profiles_.clear();
    for (const auto& p : *arr) {
        if (!p.is_object()) continue;
        ProfileInfo pi;
        pi.id = jsonStr(p, "id", "");
        pi.name = jsonStr(p, "name", "Profile");
        pi.isDefault = jsonBool(p, "isDefault", false);
        if (!pi.id.empty()) {
            profiles_.push_back(std::move(pi));
        }
    }

    const nlohmann::json* chosen = &((*arr)[0]);
    for (const auto& p : *arr) {
        if (!p.is_object()) continue;
        std::string id = jsonStr(p, "id", "");
        bool isDef = jsonBool(p, "isDefault", false);
        if (!preferredProfileId.empty() && id == preferredProfileId) {
            chosen = &p;
            break;
        }
        if (preferredProfileId.empty() && isDef) {
            chosen = &p;
        }
    }

    currentProfileId_ = jsonStr(*chosen, "id", "");
    currentProfileName_ = jsonStr(*chosen, "name", "Main");
    const auto layout = chosen->value("layout", nlohmann::json::object());
    profileDefaultRows_ = jsonInt(*chosen, "defaultRows", jsonInt(layout, "rows", jsonInt(*chosen, "rows", 3)));
    profileDefaultCols_ = jsonInt(*chosen, "defaultColumns", jsonInt(layout, "columns", jsonInt(*chosen, "columns", 6)));
    profileDefaultSpacing_ = jsonInt(*chosen, "defaultWidgetSpacing", jsonInt(*chosen, "widgetSpacing", profileDefaultSpacing_));
    profileDefaultRadius_ = jsonInt(*chosen, "defaultWidgetBorderRadius", jsonInt(*chosen, "widgetBorderRadius", profileDefaultRadius_));

    std::string emptyStyle = jsonStr(*chosen, "defaultEmptyCellStyle", "");
    if (!emptyStyle.empty()) {
        emptyCellsVisible_ = (emptyStyle != "hidden" && emptyStyle != "off");
    } else {
        emptyCellsVisible_ = jsonBool(*chosen, "defaultEmptyCellsVisible", jsonBool(*chosen, "emptyCellsVisible", true));
    }

    if (profileDefaultRows_ <= 0) profileDefaultRows_ = 3;
    if (profileDefaultCols_ <= 0) profileDefaultCols_ = 6;
    if (profileDefaultSpacing_ < 0) profileDefaultSpacing_ = 12;
    if (profileDefaultRadius_ < 0) profileDefaultRadius_ = 28;

    // Only apply profile defaults directly if no folders are loaded yet
    if (folders_.empty()) {
        rows_ = profileDefaultRows_;
        cols_ = profileDefaultCols_;
        spacing_ = profileDefaultSpacing_;
        radius_ = profileDefaultRadius_;
    }

    return currentProfileId_;
}

void DeckState::handleMd3ProfileUpdate(const nlohmann::json& pJson, SDL_Renderer* renderer) {
    const nlohmann::json* p = &pJson;
    if (pJson.contains("profile") && pJson["profile"].is_object()) {
        p = &pJson["profile"];
    }
    std::string id = jsonStr(*p, "id", "");
    if (!id.empty() && !currentProfileId_.empty() && id != currentProfileId_) {
        return;
    }
    std::string name = jsonStr(*p, "name", "");
    if (!name.empty()) currentProfileName_ = name;

    int newRows = jsonInt(*p, "defaultRows", jsonInt(*p, "rows", -1));
    int newCols = jsonInt(*p, "defaultColumns", jsonInt(*p, "columns", -1));
    int newSpacing = jsonInt(*p, "defaultWidgetSpacing", jsonInt(*p, "widgetSpacing", -1));
    int newRadius = jsonInt(*p, "defaultWidgetBorderRadius", jsonInt(*p, "widgetBorderRadius", -1));

    if (newRows > 0) profileDefaultRows_ = newRows;
    if (newCols > 0) profileDefaultCols_ = newCols;
    if (newSpacing >= 0) profileDefaultSpacing_ = newSpacing;
    if (newRadius >= 0) profileDefaultRadius_ = newRadius;

    std::string emptyStyle = jsonStr(*p, "defaultEmptyCellStyle", "");
    if (!emptyStyle.empty()) {
        emptyCellsVisible_ = (emptyStyle != "hidden" && emptyStyle != "off");
    }

    syncActiveFolderToButtons(renderer);
}

void applyButtonBorder(DeckButton& button, const nlohmann::json& props) {
    const auto found = props.find("border");
    const bool nested = found != props.end() && found->is_object();
    const auto& border = nested ? *found : props;
    auto style = jsonStr(border, nested ? "style" : "borderStyle");
    if (nested && style.empty() && border.contains("enabled")) {
        style = jsonBool(border, "enabled") ? "static" : "off";
    }
    if (props.contains("border") && found->is_boolean() && !found->get<bool>()) style = "off";
    if (!style.empty()) {
        for (auto& ch : style) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (style == "hueshift" || style == "hue_shift") style = "hue-shift";
        if (style == "heart-beat") style = "heartbeat";
        if (style == "solid") style = "static";
        button.borderStyle = style;
        button.borderExplicitlyOff = style == "off" || style == "none";
        button.hasBorder = !button.borderExplicitlyOff;
    }
    const auto color = jsonStr(border, nested ? "color" : "borderColor");
    if (!button.borderExplicitlyOff && parseHexColor(color, button.borderR, button.borderG, button.borderB)) {
        button.hasBorder = true;
    }
}

DeckButton DeckState::parseMd3Widget(const nlohmann::json& wJson, const std::string& folderId) {
    DeckButton btn;
    btn.widgetId = jsonStr(wJson, "id", "");
    btn.folderId = folderId;
    btn.widgetType = jsonStr(wJson, "type", jsonStr(wJson, "widgetType", "ActionButton"));
    {
        std::string wtLower = btn.widgetType;
        for (auto& ch : wtLower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (wtLower == "calendar" || wtLower.find("::calendar") != std::string::npos) btn.widgetType = "Calendar";
        else if (wtLower == "musicplayer" || wtLower.find("::music") != std::string::npos) btn.widgetType = "MusicPlayer";
        else if (wtLower == "slider" || wtLower.find("::slider") != std::string::npos) btn.widgetType = "Slider";
        else if (wtLower == "weather" || wtLower.find("::weather") != std::string::npos) btn.widgetType = "Weather";
        else if (wtLower == "gauges" || wtLower.find("::gauges") != std::string::npos) btn.widgetType = "Gauges";
        else if (wtLower == "countdown" || wtLower.find("::countdown") != std::string::npos) btn.widgetType = "Countdown";
        else if (wtLower == "stopwatch" || wtLower.find("::stopwatch") != std::string::npos) btn.widgetType = "Stopwatch";
        else if (wtLower == "battery" || wtLower.find("::battery") != std::string::npos) btn.widgetType = "Battery";
        else if (wtLower == "historygraph" || wtLower.find("history-graph") != std::string::npos || wtLower.find("historygraph") != std::string::npos) btn.widgetType = "HistoryGraph";
        else if (wtLower == "clock" || wtLower.find("::clock") != std::string::npos) btn.widgetType = "Clock";
        else if (wtLower == "actionbutton" || wtLower.find("::action") != std::string::npos) btn.widgetType = "ActionButton";
    }

    if (wJson.contains("positionX") || wJson.contains("positionY")) {
        btn.posX = jsonInt(wJson, "positionX", 0);
        btn.posY = jsonInt(wJson, "positionY", 0);
        btn.width = std::max(1, jsonInt(wJson, "width", 1));
        btn.height = std::max(1, jsonInt(wJson, "height", 1));
    } else if (wJson.contains("gridArea") && wJson["gridArea"].is_object()) {
        const auto& ga = wJson["gridArea"];
        int rowStart = jsonInt(ga, "rowStart", 1);
        int colStart = jsonInt(ga, "columnStart", 1);
        btn.posY = std::max(0, rowStart - 1);
        btn.posX = std::max(0, colStart - 1);
        btn.height = std::max(1, jsonInt(ga, "rowSpan", 1));
        btn.width = std::max(1, jsonInt(ga, "columnSpan", 1));
    } else {
        btn.posX = jsonInt(wJson, "column", jsonInt(wJson, "x", 0));
        btn.posY = jsonInt(wJson, "row", jsonInt(wJson, "y", 0));
        btn.width = std::max(1, jsonInt(wJson, "columnSpan", jsonInt(wJson, "width", 1)));
        btn.height = std::max(1, jsonInt(wJson, "rowSpan", jsonInt(wJson, "height", 1)));
    }

    btn.bgR = 26; btn.bgG = 26; btn.bgB = 26;
    btn.hasBgColor = false;
    btn.accentR = 33; btn.accentG = 150; btn.accentB = 243;
    btn.hasAccentColor = false;

    if (btn.widgetType == "MusicPlayer") {
        btn.bgR = 24; btn.bgG = 34; btn.bgB = 30;
        btn.accentR = 29; btn.accentG = 185; btn.accentB = 84;
        btn.hasAccentColor = true;
        btn.hasProgressBar = true;
    } else if (btn.widgetType == "Slider") {
        btn.hasProgressBar = true;
    }

    nlohmann::json data;
    if (wJson.contains("data")) {
        if (wJson["data"].is_string()) {
            try {
                data = nlohmann::json::parse(wJson["data"].get<std::string>());
            } catch (...) {}
        } else if (wJson["data"].is_object()) {
            data = wJson["data"];
        }
    }

    if (data.is_object()) {
        std::string lbl = trimText(jsonStr(data, "label", jsonStr(data, "title", "")));
        if (lbl.find("şuna değiştir") != std::string::npos || lbl.find("Change folder") != std::string::npos) {
            lbl.clear();
        }
        if (!lbl.empty()) {
            btn.staticLabel = lbl;
        }
        btn.labelPosition = jsonStr(data, "labelPosition", "center");
        btn.textAlign = jsonStr(data, "textAlign", "center");
        btn.fontSize = jsonInt(data, "fontSize", 14);
        btn.labelShadow = jsonBool(data, "labelShadow", true);

        // Background color
        std::string bgHex = jsonStr(data, "backgroundColor", jsonStr(data, "background", ""));
        if (parseHexColor(bgHex, btn.bgR, btn.bgG, btn.bgB)) {
            btn.hasBgColor = true;
        }

        // Label / Text color
        std::string lblColHex = jsonStr(data, "labelColor", jsonStr(data, "textColor", ""));
        if (parseHexColor(lblColHex, btn.textR, btn.textG, btn.textB)) {
            btn.hasTextColor = true;
        }

        // Accent / fill color
        std::string accentHex = jsonStr(data, "color", jsonStr(data, "accentColor", ""));
        if (parseHexColor(accentHex, btn.accentR, btn.accentG, btn.accentB)) {
            btn.hasAccentColor = true;
        }

        applyButtonBorder(btn, data);

        // Static icon & iconDisplay settings
        if (data.contains("icon")) {
            if (data["icon"].is_object()) {
                const auto& iconObj = data["icon"];
                std::string rid = jsonStr(iconObj, "resourceId", "");
                if (rid.empty()) rid = jsonStr(iconObj, "reference", "");
                if (!rid.empty()) btn.resourceId = rid;
                std::string fit = jsonStr(iconObj, "fit", "");
                if (!fit.empty()) btn.iconFit = fit;
                std::string ibytes = jsonStr(iconObj, "iconBytes", jsonStr(iconObj, "iconBase64", ""));
                if (!ibytes.empty()) {
                    btn.iconBase64 = ibytes;
                }
            } else if (data["icon"].is_string()) {
                std::string s = data["icon"].get<std::string>();
                if (s.rfind("data:image", 0) == 0 || s.size() > 100) {
                    btn.iconBase64 = s;
                } else if (!s.empty()) {
                    btn.resourceId = s;
                }
            }
        }
        if (btn.iconBase64.empty()) {
            std::string ibytes = jsonStr(data, "iconBytes", jsonStr(data, "iconBase64", ""));
            if (!ibytes.empty()) btn.iconBase64 = ibytes;
        }
        if (btn.resourceId.empty()) {
            std::string icId = jsonStr(data, "iconId", "");
            if (!icId.empty()) btn.resourceId = icId;
        }

        if (data.contains("iconDisplay") && data["iconDisplay"].is_object()) {
            const auto& idisp = data["iconDisplay"];
            std::string fit = jsonStr(idisp, "fit", "");
            if (!fit.empty()) btn.iconFit = fit;
            btn.iconZoom = std::clamp(jsonInt(idisp, "zoom", 100), 25, 250);
            btn.iconOffsetX = std::clamp(jsonInt(idisp, "offsetX", 0), -50, 50);
            btn.iconOffsetY = std::clamp(jsonInt(idisp, "offsetY", 0), -50, 50);
            btn.iconOpacity = std::clamp(jsonInt(idisp, "opacity", 100), 5, 100);
        }

        // ActionButton State Mode (stateMode: true, activeStateId: "on", states: [...])
        if (jsonBool(data, "stateMode", false) && data.contains("states") && data["states"].is_array() && !data["states"].empty()) {
            std::string activeId = jsonStr(data, "activeStateId", "");
            const nlohmann::json* activeState = &data["states"][0];
            for (const auto& st : data["states"]) {
                if (st.is_object() && jsonStr(st, "id") == activeId) {
                    activeState = &st;
                    break;
                }
            }
            if (activeState && activeState->is_object()) {
                const nlohmann::json& app = (activeState->contains("appearance") && (*activeState)["appearance"].is_object())
                                            ? (*activeState)["appearance"] : *activeState;
                applyButtonBorder(btn, app);
                std::string stLabel = trimText(jsonStr(app, "label", ""));
                if (!stLabel.empty()) {
                    btn.staticLabel = stLabel;
                }
                std::string stBg = jsonStr(app, "backgroundColor", jsonStr(app, "background", ""));
                if (parseHexColor(stBg, btn.bgR, btn.bgG, btn.bgB)) {
                    btn.hasBgColor = true;
                }
                std::string stTextCol = jsonStr(app, "labelColor", jsonStr(app, "textColor", ""));
                if (parseHexColor(stTextCol, btn.textR, btn.textG, btn.textB)) {
                    btn.hasTextColor = true;
                }
                if (app.contains("icon")) {
                    if (app["icon"].is_object()) {
                        const auto& appIcon = app["icon"];
                        std::string rid = jsonStr(appIcon, "resourceId", "");
                        if (rid.empty()) rid = jsonStr(appIcon, "reference", "");
                        if (!rid.empty()) btn.resourceId = rid;
                        std::string ibytes = jsonStr(appIcon, "iconBytes", jsonStr(appIcon, "iconBase64", ""));
                        if (!ibytes.empty()) btn.iconBase64 = ibytes;
                    } else if (app["icon"].is_string()) {
                        std::string s = app["icon"].get<std::string>();
                        if (s.rfind("data:image", 0) == 0 || s.size() > 100) {
                            btn.iconBase64 = s;
                        } else if (!s.empty()) {
                            btn.resourceId = s;
                        }
                    }
                }
                if (btn.iconBase64.empty()) {
                    std::string ibytes = jsonStr(app, "iconBytes", jsonStr(app, "iconBase64", ""));
                    if (!ibytes.empty()) btn.iconBase64 = ibytes;
                }
                if (btn.resourceId.empty()) {
                    std::string icId = jsonStr(app, "iconId", "");
                    if (!icId.empty()) btn.resourceId = icId;
                }
                if (app.contains("iconDisplay") && app["iconDisplay"].is_object()) {
                    const auto& idisp = app["iconDisplay"];
                    std::string fit = jsonStr(idisp, "fit", "");
                    if (!fit.empty()) btn.iconFit = fit;
                    btn.iconZoom = std::clamp(jsonInt(idisp, "zoom", btn.iconZoom), 25, 250);
                    btn.iconOffsetX = std::clamp(jsonInt(idisp, "offsetX", btn.iconOffsetX), -50, 50);
                    btn.iconOffsetY = std::clamp(jsonInt(idisp, "offsetY", btn.iconOffsetY), -50, 50);
                    btn.iconOpacity = std::clamp(jsonInt(idisp, "opacity", btn.iconOpacity), 5, 100);
                }
            }
        }

        // MusicPlayer specific static settings
        if (btn.widgetType == "MusicPlayer") {
            const nlohmann::json* mcfg = &data;
            if (data.contains("configuration") && data["configuration"].is_object()) mcfg = &data["configuration"];
            else if (data.contains("customConfig") && data["customConfig"].is_object()) mcfg = &data["customConfig"];
            else if (data.contains("properties") && data["properties"].is_object()) mcfg = &data["properties"];

            btn.musicInstanceId = jsonStr(*mcfg, "instanceId", jsonStr(data, "instanceId"));
            btn.musicCoverStyle = jsonStr(*mcfg, "coverStyle", jsonStr(data, "coverStyle", "small"));
            btn.musicShowHeader = jsonBool(*mcfg, "showHeader", jsonBool(data, "showHeader", true));
            btn.musicShowTitle = jsonBool(*mcfg, "showTitle", jsonBool(data, "showTitle", true));
            btn.musicShowArtist = jsonBool(*mcfg, "showArtist", jsonBool(data, "showArtist", true));
            btn.musicShowAlbum = jsonBool(*mcfg, "showAlbum", jsonBool(data, "showAlbum", true));
            btn.musicShowTimeline = jsonBool(*mcfg, "showTimeline", jsonBool(data, "showTimeline", true));
            btn.musicShowSource = jsonBool(*mcfg, "showSource", jsonBool(data, "showSource", true));
        }

        // Slider specific static settings
        if (btn.widgetType == "Slider") {
            std::string orient = jsonStr(data, "orientation", jsonStr(data, "direction", "horizontal"));
            btn.sliderIsVertical = (orient == "vertical" || orient == "Vertical");
            std::string inter = jsonStr(data, "interaction", "absolute");
            btn.sliderIsRelative = (inter == "relative" || inter == "Relative");
            btn.sliderShowLabel = jsonBool(data, "showLabel", true);
            btn.sliderShowValue = jsonBool(data, "showValue", false);
            btn.sliderMin = jsonDouble(data, "min", 0.0);
            btn.sliderMax = jsonDouble(data, "max", 100.0);
            btn.sliderStep = jsonDouble(data, "step", 1.0);
            btn.sliderValueVariable = jsonStr(data, "valueVariable", "");
            double curVal = jsonDouble(data, "value", btn.sliderMin);
            if (btn.sliderMax > btn.sliderMin) {
                btn.sliderLevel = static_cast<float>((curVal - btn.sliderMin) / (btn.sliderMax - btn.sliderMin));
                btn.sliderLevel = std::max(0.0f, std::min(1.0f, btn.sliderLevel));
            }
        }

        // Clock specific static settings
        if (btn.widgetType == "Clock") {
            std::string style = jsonStr(data, "style", jsonStr(data, "clockStyle", jsonStr(data, "face", "digital")));
            btn.clockIsAnalog = (style == "analog" || style == "Analog" || jsonBool(data, "isAnalog"));
            btn.clockConfiguredAnalog = btn.clockIsAnalog;
            btn.clockShowSeconds = jsonBool(data, "showSeconds", true);
            btn.clockShowDate = jsonBool(data, "showDate", true);
            btn.clockDatePosition = jsonStr(data, "datePosition", "below");
            btn.clockZoneText = jsonStr(data, "label", "");
        }

        // Weather specific static settings
        if (btn.widgetType == "Weather") {
            btn.weatherStyle = jsonStr(data, "style", "compact");
            btn.weatherLocation = jsonStr(data, "location", "");
        }

        // Gauges specific static settings
        if (btn.widgetType == "Gauges") {
            std::string style = jsonStr(data, "style", "bar");
            btn.gaugeIsArc = (style == "arc" || style == "Arc" || style == "ring" || style == "Ring");
            if (data.contains("gauges") && data["gauges"].is_array()) {
                for (const auto& gItem : data["gauges"]) {
                    if (!gItem.is_object()) continue;
                    GaugeItem gi;
                    gi.name = trimText(jsonStr(gItem, "name", jsonStr(gItem, "label", jsonStr(gItem, "variable", ""))));
                    gi.reading = "--";
                    std::string gCol = jsonStr(gItem, "color", "");
                    if (!gCol.empty() && parseHexColor(gCol, gi.r, gi.g, gi.b)) {
                        gi.hasColor = true;
                    }
                    if (gItem.contains("icon") && gItem["icon"].is_object()) {
                        std::string gRid = jsonStr(gItem["icon"], "resourceId", jsonStr(gItem["icon"], "reference", ""));
                        if (!gRid.empty()) {
                            gi.resourceId = gRid;
                            if (std::find(btn.treeResourceIds.begin(), btn.treeResourceIds.end(), gRid) == btn.treeResourceIds.end()) {
                                btn.treeResourceIds.push_back(gRid);
                            }
                        }
                    }
                    btn.gauges.push_back(std::move(gi));
                }
            }
        }

        // Countdown specific static settings
        if (btn.widgetType == "Countdown") {
            int sec = jsonInt(data, "durationHours", 0) * 3600 +
                      jsonInt(data, "durationMinutes", 0) * 60 +
                      jsonInt(data, "durationSeconds", 0);
            if (sec > 0) {
                btn.countdownConfiguredMs = btn.progressDurationMs = sec * 1000.0;
                btn.countdownTimeText = DeckButton::formatDurationMs(btn.progressDurationMs);
            }
            if (jsonBool(data, "showLabel", false)) {
                btn.countdownCaption = jsonStr(data, "label", "");
            } else {
                btn.countdownCaption.clear();
            }
        }

        // Battery specific static settings
        if (btn.widgetType == "Battery") {
            std::string bLbl = trimText(jsonStr(data, "label", ""));
            if (!bLbl.empty()) btn.labelText = bLbl;
        }

        // Stopwatch specific static settings
        if (btn.widgetType == "Stopwatch") {
            btn.stopwatchTimeText = "0:00";
        }

        // Calendar specific static settings
        if (btn.widgetType == "Calendar") {
            btn.calendarMonthText = "";
            btn.calendarDayText = "";
        }

        // HistoryGraph specific static settings
        if (btn.widgetType == "HistoryGraph") {
            btn.graphTitle = jsonStr(data, "title", "CPU Load");
            btn.graphUnit = jsonStr(data, "unit", "%");
        }

        if (!btn.resourceId.empty()) {
            if (std::find(btn.treeResourceIds.begin(), btn.treeResourceIds.end(), btn.resourceId) == btn.treeResourceIds.end()) {
                btn.treeResourceIds.push_back(btn.resourceId);
            }
        }

        // Parse flows (can be JSON string, array of trigger flows, or object)
        nlohmann::json flowsVal;
        if (data.contains("flows")) {
            if (data["flows"].is_string()) {
                try {
                    flowsVal = nlohmann::json::parse(data["flows"].get<std::string>());
                } catch (...) {}
            } else {
                flowsVal = data["flows"];
            }
        }

        if (flowsVal.is_array()) {
            for (const auto& flow : flowsVal) {
                if (!flow.is_object()) continue;
                std::string trig = jsonStr(flow, "triggerType", jsonStr(flow, "triggerId", ""));

                if (flow.contains("children") && flow["children"].is_array() && !flow["children"].empty()) {
                    if (trig == "onShortPress") btn.hasShortPressFlow = true;
                    else if (trig == "onDoublePress") btn.hasDoublePressFlow = true;
                    else if (trig == "onLongPress") btn.hasLongPressFlow = true;

                    const auto& firstBlock = flow["children"][0];
                    if (firstBlock.is_object()) {
                        std::string blockLabel = trimText(jsonStr(firstBlock, "label", ""));
                        std::string actionId = jsonStr(firstBlock, "actionId", "");
                        std::string blockType = jsonStr(firstBlock, "blockType", "");
                        if ((btn.widgetType == "ActionButton" || btn.widgetType == "MusicPlayer") && trig == "onShortPress" &&
                            flow["children"].size() == 1 && jsonStr(firstBlock, "type") == "action" &&
                            !jsonBool(firstBlock, "disabled") && jsonBool(firstBlock, "enabled", true) &&
                            (blockType == "com.cjhackeryt.spicetifydeck.spicetify-toggle-play" ||
                             (jsonStr(firstBlock, "integrationId") == "com.cjhackeryt.spicetifydeck" &&
                              actionId == "spicetify-toggle-play"))) {
                            btn.spotifyPlayAction = true;
                        }

                        if (actionId == "change-folder" || actionId == "switch-folder" ||
                            blockType.find("change-folder") != std::string::npos ||
                            blockType.find("switch-folder") != std::string::npos) {
                            btn.navCommand = "changeTo";
                            if (firstBlock.contains("parameters") && firstBlock["parameters"].is_array()) {
                                for (const auto& param : firstBlock["parameters"]) {
                                    if (param.is_object() && jsonStr(param, "name") == "folderId") {
                                        std::string fval = jsonStr(param, "value");
                                        if (!fval.empty()) btn.navTargetFolderId = fval;
                                    }
                                }
                            }
                        } else if (actionId == "parent-folder" || blockType.find("parent-folder") != std::string::npos) {
                            btn.navCommand = "parent";
                        } else if (actionId == "previous-folder" || actionId == "back-folder" || blockType.find("back") != std::string::npos) {
                            btn.navCommand = "back";
                        }
                    }
                }
            }
        } else if (flowsVal.is_object()) {
            auto inspectFlow = [&](const char* flowKey, bool& hasFlowFlag) {
                if (!flowsVal.contains(flowKey) || !flowsVal[flowKey].is_object()) return;
                const auto& fl = flowsVal[flowKey];
                if (!fl.contains("nodes") || !fl["nodes"].is_array() || fl["nodes"].empty()) return;
                for (const auto& node : fl["nodes"]) {
                    std::string nType = jsonStr(node, "type", "");
                    if (nType == "start") continue;
                    hasFlowFlag = true;
                    if (node.contains("config") && node["config"].is_object()) {
                        const auto& cfg = node["config"];
                        std::string cmd = jsonStr(cfg, "command", "");
                        if (cmd == "changeTo" || cmd == "parent" || cmd == "back") {
                            btn.navCommand = cmd;
                            btn.navTargetFolderId = jsonStr(cfg, "folderId", jsonStr(cfg, "targetFolderId", ""));
                        }
                    }
                }
            };
            inspectFlow("shortPress", btn.hasShortPressFlow);
            inspectFlow("doublePress", btn.hasDoublePressFlow);
            inspectFlow("longPress", btn.hasLongPressFlow);
        }
    }

    btn.labelText = btn.staticLabel;
    btn.subLabelText = btn.staticSubLabel;
    return btn;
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

void DeckState::handleMd3Folders(const nlohmann::json& j, const std::string& profileId,
                              bool profileChanged, SDL_Renderer* renderer) {
    const nlohmann::json* arr = nullptr;
    if (j.is_array()) {
        arr = &j;
    } else if (j.is_object() && j.contains("folders") && j["folders"].is_array()) {
        arr = &j["folders"];
    } else if (j.is_object() && j.contains("items") && j["items"].is_array()) {
        arr = &j["items"];
    }

    if (!arr) return;

    // Snapshot live runtime state of all widgets (both displayed buttons_ and folder widgets) before refreshing folders
    std::map<std::string, DeckButton> liveById;
    for (const auto& f : folders_) {
        for (const auto& w : f.widgets) {
            if (!w.widgetId.empty()) liveById[w.widgetId] = w;
        }
    }
    for (const auto& b : buttons_) {
        if (!b.widgetId.empty()) liveById[b.widgetId] = b;
    }

    std::string defaultFolderId;
    std::set<std::string> receivedFolders;
    for (const auto& fJson : *arr) {
        if (!fJson.is_object()) continue;
        std::string fid = jsonStr(fJson, "id", "");
        if (fid.empty()) continue;
        const auto owner = jsonStr(fJson, "profileId", profileId);
        if (!profileId.empty() && !owner.empty() && owner != profileId) continue;
        receivedFolders.insert(fid);

        DeckFolder* target = nullptr;
        for (auto& existing : folders_) {
            if (existing.id == fid) {
                target = &existing;
                break;
            }
        }
        if (!target) {
            folders_.emplace_back();
            target = &folders_.back();
            target->id = fid;
        }
        target->profileId = owner.empty() ? profileId : owner;

        std::string fn = jsonStr(fJson, "displayName", "");
        if (fn.empty()) fn = jsonStr(fJson, "name", "");
        if (fn.empty()) fn = jsonStr(fJson, "title", "");
        if (fn.empty()) fn = jsonStr(fJson, "folderName", "");
        if (fn.empty()) fn = target->name;
        if (fn.empty()) fn = target->isDefault ? "Home" : ("Sayfa " + std::to_string(folders_.size()));
        target->name = fn;
        target->parentId = jsonStr(fJson, "parentId", "");
        target->isDefault = jsonBool(fJson, "isDefault", target->isDefault);
        target->rows = jsonInt(fJson, "rows", -1);
        target->cols = jsonInt(fJson, "columns", -1);
        target->widgetSpacing = jsonInt(fJson, "widgetSpacing", -1);
        target->widgetBorderRadius = jsonInt(fJson, "widgetBorderRadius", -1);

        std::string fBg = jsonStr(fJson, "backgroundColor", jsonStr(fJson, "background", ""));
        if (!fBg.empty() && parseHexColor(fBg, target->bgR, target->bgG, target->bgB)) {
            target->hasBgColor = true;
            target->backgroundColor = fBg;
        } else if (fJson.contains("backgroundColor") && fJson["backgroundColor"].is_null()) {
            target->hasBgColor = false;
            target->backgroundColor.clear();
        }

        if (fJson.contains("widgets") && fJson["widgets"].is_array()) {
            for (auto& w : target->widgets) w.cleanupTextures();
            target->widgets.clear();
            for (const auto& wJson : fJson["widgets"]) {
                if (wJson.is_object()) {
                    DeckButton parsed = parseMd3Widget(wJson, target->id);
                    auto lit = liveById.find(parsed.widgetId);
                    if (lit != liveById.end()) {
                        copyRuntimeState(lit->second, parsed);
                        if (!parsed.uiTree.is_null()) {
                            extractStateFromUiTree(parsed);
                        }
                    }
                    target->widgets.push_back(std::move(parsed));
                }
            }
        }

        if (target->isDefault || defaultFolderId.empty()) {
            defaultFolderId = target->id;
        }
    }

    // This is the complete snapshot for the requested profile.
    folders_.erase(std::remove_if(folders_.begin(), folders_.end(), [&](DeckFolder& folder) {
        if ((profileId.empty() || folder.profileId == profileId) && !receivedFolders.count(folder.id)) {
            for (auto& widget : folder.widgets) widget.cleanupTextures();
            return true;
        }
        return false;
    }), folders_.end());

    if (profileChanged || !receivedFolders.count(currentFolderId_)) {
        currentFolderId_ = defaultFolderId;
        folderHistory_.clear();
        for (const auto& folder : folders_) {
            if (receivedFolders.count(folder.id) &&
                (folder.id == preferredInitialFolderId_ || folder.name == preferredInitialFolderId_)) {
                currentFolderId_ = folder.id;
                break;
            }
        }
    } else {
        folderHistory_.erase(std::remove_if(folderHistory_.begin(), folderHistory_.end(),
                            [&](const std::string& id) { return !receivedFolders.count(id); }), folderHistory_.end());
    }

    syncActiveFolderToButtons(renderer);
}

void DeckState::handleMd3FolderUpsert(const nlohmann::json& folderJson, SDL_Renderer* renderer) {
    if (!folderJson.is_object()) return;
    std::string fid = jsonStr(folderJson, "id", "");
    if (fid.empty()) return;

    DeckFolder folder;
    folder.id = fid;
    folder.profileId = jsonStr(folderJson, "profileId", currentProfileId_);
    std::string fn = jsonStr(folderJson, "displayName", "");
    if (fn.empty()) fn = jsonStr(folderJson, "name", "");
    if (fn.empty()) fn = jsonStr(folderJson, "title", "");
    if (fn.empty()) fn = jsonStr(folderJson, "folderName", "");
    if (fn.empty()) fn = folder.isDefault ? "Home" : ("Sayfa " + std::to_string(folders_.size() + 1));
    folder.name = fn;
    folder.parentId = jsonStr(folderJson, "parentId", "");
    folder.isDefault = jsonBool(folderJson, "isDefault", false);
    folder.rows = jsonInt(folderJson, "rows", -1);
    folder.cols = jsonInt(folderJson, "columns", -1);
    folder.widgetSpacing = jsonInt(folderJson, "widgetSpacing", -1);
    folder.widgetBorderRadius = jsonInt(folderJson, "widgetBorderRadius", -1);

    std::string fBg = jsonStr(folderJson, "backgroundColor", jsonStr(folderJson, "background", ""));
    if (!fBg.empty() && parseHexColor(fBg, folder.bgR, folder.bgG, folder.bgB)) {
        folder.hasBgColor = true;
        folder.backgroundColor = fBg;
    }

    if (folderJson.contains("widgets") && folderJson["widgets"].is_array()) {
        for (const auto& wJson : folderJson["widgets"]) {
            if (wJson.is_object()) {
                folder.widgets.push_back(parseMd3Widget(wJson, folder.id));
            }
        }
    }

    bool found = false;
    for (auto& existing : folders_) {
        if (existing.id == fid) {
            if (folder.widgets.empty() && !existing.widgets.empty() && !folderJson.contains("widgets")) {
                folder.widgets = std::move(existing.widgets);
            } else {
                for (auto& w : existing.widgets) w.cleanupTextures();
            }
            if (folder.name.empty()) folder.name = existing.name;
            existing = std::move(folder);
            found = true;
            break;
        }
    }
    if (!found) {
        folders_.push_back(std::move(folder));
    }

    if (currentFolderId_ == fid || currentFolderId_.empty()) {
        if (currentFolderId_.empty()) currentFolderId_ = fid;
        syncActiveFolderToButtons(renderer);
    }
}

void DeckState::handleMd3FolderDelete(const std::string& folderId, SDL_Renderer* renderer) {
    for (auto it = folders_.begin(); it != folders_.end(); ++it) {
        if (it->id == folderId) {
            for (auto& w : it->widgets) w.cleanupTextures();
            folders_.erase(it);
            break;
        }
    }
    if (currentFolderId_ == folderId) {
        currentFolderId_.clear();
        for (const auto& folder : folders_) {
            if (!currentProfileId_.empty() && folder.profileId != currentProfileId_) continue;
            if (currentFolderId_.empty() || folder.isDefault) currentFolderId_ = folder.id;
            if (folder.isDefault) break;
        }
        syncActiveFolderToButtons(renderer);
    }
}

bool DeckState::handleMd3WidgetUpsert(const std::string& folderId, const nlohmann::json& widgetJson, SDL_Renderer* renderer) {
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

const DeckButton* DeckState::findSpotifyPlayAction(const DeckButton& player) const {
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

void DeckState::handleMd3WidgetDelete(const std::string& folderId, const std::string& widgetId, SDL_Renderer* renderer) {
    removeCachedResource("b64:" + widgetId);
    std::string targetFolderId = folderId.empty() ? currentFolderId_ : folderId;
    for (auto& f : folders_) {
        if (f.id == targetFolderId) {
            for (auto it = f.widgets.begin(); it != f.widgets.end(); ++it) {
                if (it->widgetId == widgetId) {
                    it->cleanupTextures();
                    f.widgets.erase(it);
                    break;
                }
            }
            break;
        }
    }
    if (targetFolderId == currentFolderId_) {
        syncActiveFolderToButtons(renderer);
    }
}

void DeckState::handleWidgetsDeleted(const std::string& folderId, const std::vector<std::string>& widgetIds, SDL_Renderer* renderer) {
    for (const auto& wid : widgetIds) removeCachedResource("b64:" + wid);
    std::string targetFolderId = folderId.empty() ? currentFolderId_ : folderId;
    std::set<std::string> toDel(widgetIds.begin(), widgetIds.end());
    for (auto& f : folders_) {
        if (f.id == targetFolderId) {
            for (auto it = f.widgets.begin(); it != f.widgets.end();) {
                if (toDel.count(it->widgetId)) {
                    it->cleanupTextures();
                    it = f.widgets.erase(it);
                } else {
                    ++it;
                }
            }
            break;
        }
    }
    if (targetFolderId == currentFolderId_) {
        syncActiveFolderToButtons(renderer);
    }
}

static void pauseInvalidatedMusic(DeckButton& button) {
    if (button.widgetType != "MusicPlayer") return;
    button.progressPositionMs = button.getCurrentProgressMs(SDL_GetTicks64(), button.progressDurationMs > 0);
    button.progressRate = 0;
    button.progressAnchorTicks = 0;
    button.progressAnchorOffsetMs = 0;
    button.musicIsPlaying = false;
}

void DeckState::handleWidgetStateInvalidated(const std::string& widgetId) {
    if (widgetId.empty()) return;
    auto clearSession = [&](DeckButton& b) {
        if (!b.sessionId.empty()) {
            sessionToWidget_.erase(b.sessionId);
            b.sessionId.clear();
        }
        b.revision = 0;
        b.primaryNodeId.clear();
        b.primaryNodeEvents.clear();
        pauseInvalidatedMusic(b);
    };
    if (DeckButton* btn = getButtonById(widgetId)) {
        clearSession(*btn);
    }
    for (auto& f : folders_) {
        for (auto& w : f.widgets) {
            if (w.widgetId == widgetId) clearSession(w);
        }
    }
}

void DeckState::handleUiSessionClosedOrInvalidated(const std::string& sessionId) {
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

bool DeckState::getCurrentFolderBg(uint8_t& r, uint8_t& g, uint8_t& b) const {
    if (currentFolderHasBgColor_) {
        r = currentFolderBgR_;
        g = currentFolderBgG_;
        b = currentFolderBgB_;
        return true;
    }
    return false;
}

void DeckState::syncActiveFolderToButtons(SDL_Renderer* renderer) {
    // Save live state, then rebuild texture bindings from the current cache keys.
    for (auto& b : buttons_) {
        if (!b.widgetId.empty()) {
            for (auto& f : folders_) {
                for (auto& w : f.widgets) {
                    if (w.widgetId == b.widgetId) copyRuntimeState(b, w);
                }
            }
        }
        b.cleanupTextures();
    }
    buttons_.clear();

    currentFolderHasBgColor_ = false;

    auto findFolderById = [&](const std::string& fid) -> const DeckFolder* {
        if (fid.empty()) return nullptr;
        for (const auto& folder : folders_) {
            if (folder.id == fid) return &folder;
        }
        return nullptr;
    };

    for (auto& f : folders_) {
        if (f.id == currentFolderId_) {
            // 2. Resolve folder grid dimensions & styling: 1:1 Macro Deck 3 resolveFolderGrid algorithm
            // chain = [f, parent, grandparent, ...] -> default (Home) folder of profile -> profile defaults -> 3x6
            int resolvedRows = f.rows;
            int resolvedCols = f.cols;
            int resolvedSpacing = f.widgetSpacing;
            int resolvedRadius = f.widgetBorderRadius;

            std::string curParentId = f.parentId;
            for (int depth = 0; depth < 8 && !curParentId.empty(); ++depth) {
                const DeckFolder* parentFolder = findFolderById(curParentId);
                if (!parentFolder) break;
                if (resolvedRows <= 0 && parentFolder->rows > 0) resolvedRows = parentFolder->rows;
                if (resolvedCols <= 0 && parentFolder->cols > 0) resolvedCols = parentFolder->cols;
                if (resolvedSpacing < 0 && parentFolder->widgetSpacing >= 0) resolvedSpacing = parentFolder->widgetSpacing;
                if (resolvedRadius < 0 && parentFolder->widgetBorderRadius >= 0) resolvedRadius = parentFolder->widgetBorderRadius;
                curParentId = parentFolder->parentId;
            }

            // Fallback to the profile's default (Home) folder if still unset
            for (const auto& defF : folders_) {
                if (defF.isDefault && (defF.profileId == currentProfileId_ || defF.profileId.empty())) {
                    if (resolvedRows <= 0 && defF.rows > 0) resolvedRows = defF.rows;
                    if (resolvedCols <= 0 && defF.cols > 0) resolvedCols = defF.cols;
                    if (resolvedSpacing < 0 && defF.widgetSpacing >= 0) resolvedSpacing = defF.widgetSpacing;
                    if (resolvedRadius < 0 && defF.widgetBorderRadius >= 0) resolvedRadius = defF.widgetBorderRadius;
                    break;
                }
            }

            if (resolvedRows <= 0) resolvedRows = (profileDefaultRows_ > 0) ? profileDefaultRows_ : 3;
            if (resolvedCols <= 0) resolvedCols = (profileDefaultCols_ > 0) ? profileDefaultCols_ : 6;
            if (resolvedSpacing < 0) resolvedSpacing = (profileDefaultSpacing_ >= 0) ? profileDefaultSpacing_ : 16;
            if (resolvedRadius < 0) resolvedRadius = (profileDefaultRadius_ >= 0) ? profileDefaultRadius_ : 28;

            if (resolvedRows <= 0) resolvedRows = 3;
            if (resolvedCols <= 0) resolvedCols = 6;
            if (resolvedSpacing < 0) resolvedSpacing = 16;
            if (resolvedRadius < 0) resolvedRadius = 28;

            // Ensure grid dimensions are at least large enough to fit all widgets placed in this folder
            for (const auto& w : f.widgets) {
                resolvedRows = std::max(resolvedRows, w.posY + std::max(1, w.height));
                resolvedCols = std::max(resolvedCols, w.posX + std::max(1, w.width));
            }

            rows_ = std::max(1, resolvedRows);
            cols_ = std::max(1, resolvedCols);
            spacing_ = std::max(0, resolvedSpacing);
            radius_ = std::max(0, resolvedRadius);

            currentFolderHasBgColor_ = f.hasBgColor;
            currentFolderBgR_ = f.bgR;
            currentFolderBgG_ = f.bgG;
            currentFolderBgB_ = f.bgB;

            for (auto& w : f.widgets) {
                if (w.widgetId.empty()) continue;
                DeckButton copy = w;
                if (!copy.uiTree.is_null()) extractStateFromUiTree(copy);
                bindButtonIcon(copy, renderer);
                buttons_.push_back(std::move(copy));
            }
            break;
        }
    }


}

// ============================================================================
// Folder & Page Navigation Helpers
// ============================================================================

bool DeckState::openFolder(const std::string& folderId, SDL_Renderer* renderer, bool rememberCurrent) {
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

bool DeckState::goParentFolder(SDL_Renderer* renderer) {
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

bool DeckState::goBackFolder(SDL_Renderer* renderer) {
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

static bool belongsToProfile(const DeckFolder& folder, const std::string& profileId) {
    return profileId.empty() || folder.profileId.empty() || folder.profileId == profileId;
}

std::vector<FolderSummary> DeckState::getActiveProfileFolders() const {
    std::vector<FolderSummary> active;
    for (const auto& f : folders_) {
        if (belongsToProfile(f, currentProfileId_)) {
            active.push_back({f.id, f.name, f.isDefault});
        }
    }
    return active;
}

int DeckState::getFolderCount() const {
    return static_cast<int>(std::count_if(folders_.begin(), folders_.end(), [&](const DeckFolder& folder) {
        return belongsToProfile(folder, currentProfileId_);
    }));
}

bool DeckState::switchProfile(const std::string& profileId, SDL_Renderer* renderer) {
    if (profileId.empty() || profileId == currentProfileId_) return false;
    const auto profile = std::find_if(profiles_.begin(), profiles_.end(), [&](const ProfileInfo& item) {
        return item.id == profileId;
    });
    if (profile == profiles_.end()) return false;
    currentProfileId_ = profile->id;
    currentProfileName_ = profile->name;
    auto active = getActiveProfileFolders();
    std::string defFolderId = active.empty() ? "" : active[0].id;
    for (const auto& f : active) {
        if (f.isDefault) {
            defFolderId = f.id;
            break;
        }
    }
    currentFolderId_ = defFolderId;
    folderHistory_.clear();
    syncActiveFolderToButtons(renderer);
    return true;
}

bool DeckState::goHomeFolder(SDL_Renderer* renderer) {
    auto active = getActiveProfileFolders();
    if (active.empty()) return false;
    std::string homeId = active[0].id;
    for (const auto& f : active) {
        if (f.isDefault) {
            homeId = f.id;
            break;
        }
    }
    return openFolder(homeId, renderer);
}

bool DeckState::nextFolder(SDL_Renderer* renderer) {
    auto active = getActiveProfileFolders();
    if (active.size() <= 1) return false;
    int idx = getCurrentFolderIndex();
    int nextIdx = (idx + 1) % static_cast<int>(active.size());
    return openFolder(active[nextIdx].id, renderer, false);
}

bool DeckState::prevFolder(SDL_Renderer* renderer) {
    auto active = getActiveProfileFolders();
    if (active.size() <= 1) return false;
    int idx = getCurrentFolderIndex();
    int prevIdx = (idx - 1 + static_cast<int>(active.size())) % static_cast<int>(active.size());
    return openFolder(active[prevIdx].id, renderer, false);
}

int DeckState::getCurrentFolderIndex() const {
    int index = 0;
    for (const auto& folder : folders_) {
        if (!belongsToProfile(folder, currentProfileId_)) continue;
        if (folder.id == currentFolderId_) return index;
        ++index;
    }
    return 0;
}

bool DeckState::canGoBackOrParent() const {
    if (!folderHistory_.empty()) return true;
    for (const auto& f : folders_) {
        if (f.id == currentFolderId_ && !f.parentId.empty()) return true;
    }
    return false;
}

std::string DeckState::getCurrentFolderName() const {
    for (const auto& f : folders_) {
        if (f.id == currentFolderId_) return f.name;
    }
    return "Home";
}

DeckButton* DeckState::getButton(int y, int x) {
    for (auto& b : buttons_) {
        if (x >= b.posX && x < b.posX + b.width &&
            y >= b.posY && y < b.posY + b.height) {
            return &b;
        }
    }
    return nullptr;
}

const DeckButton* DeckState::getButtonConst(int y, int x) const {
    for (const auto& b : buttons_) {
        if (x >= b.posX && x < b.posX + b.width &&
            y >= b.posY && y < b.posY + b.height) {
            return &b;
        }
    }
    return nullptr;
}

DeckButton* DeckState::getButtonById(const std::string& widgetId) {
    if (widgetId.empty()) return nullptr;
    for (auto& b : buttons_) {
        if (b.widgetId == widgetId) return &b;
    }
    return nullptr;
}

std::vector<std::string> DeckState::getDisplayedWidgetIds() const {
    std::vector<std::string> ids;
    for (const auto& b : buttons_) {
        if (!b.widgetId.empty()) ids.push_back(b.widgetId);
    }
    return ids;
}

void DeckState::setButtonState(int y, int x, bool pressed, int subBtnIdx) {
    DeckButton* btn = getButton(y, x);
    if (btn) {
        btn->isPressed = pressed;
        if (pressed) btn->pressFeedbackSeconds = 0.060f;
        btn->activeSubBtnIndex = pressed ? subBtnIdx : -1;
    }
}

void DeckState::updateFolderLayoutLocally(const std::string& folderId, int rows, int cols, int spacing, int radius, SDL_Renderer* renderer) {
    std::string targetId = folderId.empty() ? currentFolderId_ : folderId;
    for (auto& f : folders_) {
        if (f.id == targetId) {
            if (rows > 0) f.rows = rows;
            if (cols > 0) f.cols = cols;
            if (spacing >= 0) f.widgetSpacing = spacing;
            if (radius >= 0) f.widgetBorderRadius = radius;
            break;
        }
    }
    if (targetId == currentFolderId_) {
        if (rows > 0) rows_ = rows;
        if (cols > 0) cols_ = cols;
        if (spacing >= 0) spacing_ = spacing;
        if (radius >= 0) radius_ = radius;
        syncActiveFolderToButtons(renderer);
    }
}

void DeckState::updateAnimations(Uint64 nowTicks, float deltaSec) {
    for (auto& b : buttons_) {
        b.updateAnimations(nowTicks, deltaSec);
    }
}
