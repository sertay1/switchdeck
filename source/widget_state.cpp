#include "deck_state.hpp"
#include "server_clock.hpp"
#include "deck_state_internal.hpp"
#include "widget_localization.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <set>
#include <sstream>

// ============================================================================
// Macro Deck 3 Live Widget UI Tree & Patch Engine
// ============================================================================

void DeckState::registerWidgetSession(const std::string& widgetId, const std::string& sessionId) {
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

struct UiWalkContext {
    bool inHeader = false;
    bool inProvider = false;
    bool inProviderLabels = false;
    bool inTrailing = false;
    bool inBadgeText = false;
    bool inBadgeIcon = false;
    bool inCoverGate = false;
    bool inCoverPlaceholder = false;
    bool inTitleGate = false;
    bool inArtistGate = false;
    bool inAlbumGate = false;
    bool inTimelineGate = false;
    bool inSliderHeader = false;
    bool inSliderValue = false;
    bool inClockTime = false;
    bool inClockDate = false;
    bool inClockZone = false;
    bool inWeatherForecast = false;
    bool inCountdownTime = false;
    bool inCountdownCaption = false;
    bool inCalendarEvent = false;
    bool inCalendarAgenda = false;
    bool inTimerFinished = false;
};

static std::string leafId(const std::string& id) {
    size_t dot = id.find_last_of("./:");
    return (dot == std::string::npos) ? id : id.substr(dot + 1);
}

static bool isHandledLeafType(const std::string& type) {
    return type == "ui.slider" || type == "macrodeck.slider" ||
           type == "ui.gauge" || type == "ui.range-bar" ||
           type == "ui.chart" || type == "ui.icon" ||
           type == "ui.image" || type == "ui.text" ||
           type == "macrodeck.progress-text" || type == "macrodeck.progress-bar";
}

static bool isInternalMusicPlayerSvg(const std::string& rid) {
    if (rid.find("app.macro-deck.music-player.provider.") == 0) return true;
    if (rid == "app.macro-deck.music-player.playing") return true;
    if (rid == "app.macro-deck.music-player.paused") return true;
    if (rid == "app.macro-deck.music-player.disc-spinning") return true;
    if (rid == "app.macro-deck.music-player.warning") return true;
    if (rid == "app.macro-deck.music-player.disc") return true;
    if (rid == "app.macro-deck.music-player.music-note") return true;
    return false;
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

// Convert an ISO 8601 UTC anchor into elapsed milliseconds using the device clock.
static double elapsedFromUtcAnchor(const std::string& anchor) {
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0, used = 0;
    if (std::sscanf(anchor.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%n",
                    &year, &month, &day, &hour, &minute, &second, &used) != 6 ||
        used != 19 || year < 2000 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) return 0;

    double milliseconds = 0;
    if (anchor.size() > 19 && anchor[19] == '.') {
        ++used;
        for (double place = 100; used < static_cast<int>(anchor.size()) &&
             anchor[used] >= '0' && anchor[used] <= '9'; ++used, place *= 0.1) {
            milliseconds += (anchor[used] - '0') * place;
        }
    }
    const auto zone = anchor.substr(used);
    if (zone != "Z" && zone != "+00:00") return 0;
    const double days = static_cast<double>(daysFromCivil(year, month, day));
    const double anchorMs = ((days * 24.0 + hour) * 3600 + minute * 60 + second) * 1000 + milliseconds;
    // The anchor is in the computer's time, and the console's clock may be wrong.
    const double age = static_cast<double>(ServerClock::localNow() + serverClock().offset()) - anchorMs;
    return std::abs(age) <= 86400000 ? age : 0;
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

static void walkUiTreeContextual(
    const nlohmann::json& node,
    DeckButton& btn,
    UiWalkContext ctx,
    std::vector<std::string>& genericTexts,
    int depth)
{
    if (!node.is_object()) return;

    // Unwrap outer {"root": {...}} wrapper if present
    if (!node.contains("type") && !node.contains("children") && node.contains("root") && node["root"].is_object()) {
        walkUiTreeContextual(node["root"], btn, ctx, genericTexts, depth);
        return;
    }

    std::string id = jsonStr(node, "id", "");
    std::string leaf = leafId(id);
    std::string type = jsonStr(node, "type", "");
    const nlohmann::json props = (node.contains("properties") && node["properties"].is_object())
                                 ? node["properties"] : nlohmann::json::object();

    bool hasChildren = (node.contains("children") && node["children"].is_array() && !node["children"].empty());

    // Update ancestor flags based on Macro Deck 3 Widget View leaf node IDs (composed ids use dot paths)
    if (props.contains("coverStyle") && props["coverStyle"].is_string()) {
        btn.musicCoverStyle = props["coverStyle"].get<std::string>();
    }
    if ((leaf == "smallCoverGate" && hasChildren) || leaf == "smallCover") {
        btn.musicCoverStyle = "small";
    } else if ((leaf == "fullCoverGate" && hasChildren) || leaf == "fullCover" || leaf == "artworkLayer") {
        btn.musicCoverStyle = "full";
    } else if (leaf == "headerGate" || leaf == "header") {
        if (btn.widgetType == "MusicPlayer") ctx.inHeader = true;
        if (btn.widgetType == "Slider") ctx.inSliderHeader = true;
    } else if (leaf == "provider" || leaf == "providerNameGate" || leaf == "providerName") {
        ctx.inProvider = true;
    } else if (leaf == "labelsGate" || leaf == "labels" || leaf == "sourceGate") {
        if (ctx.inProvider || btn.widgetType == "MusicPlayer") ctx.inProviderLabels = true;
    } else if (leaf == "trailingGate" || leaf == "trailing") {
        ctx.inTrailing = true;
    } else if (leaf == "badgeTextGate" || leaf == "badgeText") {
        ctx.inBadgeText = true;
    } else if (leaf == "badgeGate") {
        ctx.inBadgeIcon = true;
    } else if (leaf == "coverGate" || leaf == "artworkGate" || leaf == "artworkLayer" || leaf == "cover") {
        ctx.inCoverGate = true;
        if (btn.widgetType == "MusicPlayer" && hasChildren) {
            if (leaf == "artworkLayer") btn.musicCoverStyle = "full";
            else if (leaf == "coverGate") btn.musicCoverStyle = "small";
        }
    } else if (leaf == "coverPlaceholderGate" || leaf == "coverPlaceholder" || leaf == "placeholderGate" || leaf == "placeholder" || leaf == "placeholderLayer") {
        ctx.inCoverPlaceholder = true;
        if (btn.widgetType == "MusicPlayer" && hasChildren) {
            if (leaf == "placeholderLayer") btn.musicCoverStyle = "full";
            else if (leaf == "coverPlaceholderGate") btn.musicCoverStyle = "small";
        }
    } else if (leaf == "titleGate" || leaf == "title") {
        if (btn.widgetType == "MusicPlayer") ctx.inTitleGate = true;
    } else if (leaf == "artistGate" || leaf == "artist") {
        if (btn.widgetType == "MusicPlayer") ctx.inArtistGate = true;
    } else if (leaf == "albumGate" || leaf == "album") {
        if (btn.widgetType == "MusicPlayer") ctx.inAlbumGate = true;
    } else if (leaf == "timelineGate" || leaf == "timeline" || leaf == "times") {
        ctx.inTimelineGate = true;
    } else if (leaf == "value" || leaf == "lead") {
        if (btn.widgetType == "Slider") ctx.inSliderValue = true;
    }

    // Clock node detection
    if (btn.widgetType == "Clock") {
        if (type == "macrodeck.clock-dial" || (leaf == "analogGate" && hasChildren) || leaf == "analogFace") {
            btn.clockIsAnalog = true;
        } else if ((leaf == "digitalGate" && hasChildren) || leaf == "digitalStack") {
            btn.clockIsAnalog = false;
        } else if (leaf == "time" || leaf == "timeLocalized") {
            ctx.inClockTime = true;
        } else if (leaf == "dateGate" || leaf == "date" || leaf == "dateFallback") {
            ctx.inClockDate = true;
        } else if (leaf == "zoneGate" || leaf == "zone") {
            ctx.inClockZone = true;
        }
    }

    // Countdown & Stopwatch timer node detection
    if (btn.widgetType == "Countdown" || btn.widgetType == "Stopwatch") {
        if (leaf == "finished" || leaf == "finishedTime") {
            btn.countdownIsFinished = true;
            ctx.inTimerFinished = true;
        } else if ((leaf == "clockGate" || leaf == "ringFrame" || leaf == "readout") && hasChildren) {
            btn.countdownIsFinished = false;
        } else if (leaf == "time" || leaf == "timeGate") {
            ctx.inCountdownTime = true;
        } else if (leaf == "captionGate" || leaf == "caption") {
            ctx.inCountdownCaption = true;
        }
    }

    // Weather forecast & style node detection
    if (btn.widgetType == "Weather") {
        if (leaf == "compact" && hasChildren) {
            btn.weatherStyle = "compact";
        } else if ((leaf == "current" || leaf == "forecast") && hasChildren) {
            btn.weatherStyle = "forecast";
        }
        if (leaf == "forecastGate" || leaf == "forecast" || leaf == "days" || leaf == "forecastDays") {
            ctx.inWeatherForecast = true;
        }
        if (ctx.inWeatherForecast && hasChildren &&
            leaf != "forecastGate" && leaf != "forecast" && leaf != "days" && leaf != "forecastDays" && leaf != "label") {
            WeatherForecastDay fday;
            auto inspectForecastNode = [&](auto& self, const nlohmann::json& fn) -> void {
                if (!fn.is_object()) return;
                std::string fid = leafId(jsonStr(fn, "id", ""));
                std::string ftype = jsonStr(fn, "type", "");
                nlohmann::json fprops = (fn.contains("properties") && fn["properties"].is_object()) ? fn["properties"] : nlohmann::json::object();
                if (ftype == "ui.image" || fprops.contains("source")) {
                    std::string frid;
                    if (fprops.contains("source") && fprops["source"].is_object()) {
                        frid = jsonStr(fprops["source"], "resourceId", jsonStr(fprops["source"], "reference", ""));
                    } else if (fprops.contains("source") && fprops["source"].is_string()) {
                        frid = fprops["source"].get<std::string>();
                    } else {
                        frid = jsonStr(fprops, "resourceId", jsonStr(fprops, "reference", ""));
                    }
                    if (!frid.empty()) {
                        fday.resourceId = frid;
                        if (std::find(btn.treeResourceIds.begin(), btn.treeResourceIds.end(), frid) == btn.treeResourceIds.end()) {
                            btn.treeResourceIds.push_back(frid);
                        }
                    }
                }
                std::string ftxt = widgetNodeText(fn, fprops);
                if (!ftxt.empty()) {
                    if (fid == "day" || (fday.label.empty() && fid != "min" && fid != "max")) {
                        fday.label = ftxt;
                    } else if (fid == "min") {
                        fday.minTemp = ftxt;
                    } else if (fid == "max") {
                        fday.maxTemp = ftxt;
                    }
                }
                if (fn.contains("children") && fn["children"].is_array()) {
                    for (const auto& fch : fn["children"]) self(self, fch);
                }
            };
            inspectForecastNode(inspectForecastNode, node);
            if (!fday.label.empty() || !fday.maxTemp.empty() || !fday.minTemp.empty()) {
                btn.weatherForecast.push_back(std::move(fday));
                return;
            }
        }
    }

    // Gauges item detection (cN-grid, g0, g1, g2, rings-grid, bars-rows, gauge-0, ...)
    if (btn.widgetType == "Gauges") {
        if (leaf == "rings" || leaf == "rings-grid" || leaf == "arcGrid" || leaf.find("-grid") != std::string::npos || (leaf == "arcGate" && hasChildren)) {
            btn.gaugeIsArc = true;
        } else if (leaf == "bars" || leaf == "bars-rows" || leaf == "barStack" || leaf == "singleBar" || (leaf == "barGate" && hasChildren)) {
            btn.gaugeIsArc = false;
        }

        auto parseSingleGaugeNode = [&](const nlohmann::json& gRoot) {
            GaugeItem item;
            std::string valPart;
            std::string unitPart;
            std::string readingPart;
            auto inspectGaugeSubtree = [&](auto& self, const nlohmann::json& gnode) -> void {
                if (!gnode.is_object()) return;
                std::string gid = jsonStr(gnode, "id", "");
                std::string gleaf = leafId(gid);
                std::string gtype = jsonStr(gnode, "type", "");
                nlohmann::json gprops = (gnode.contains("properties") && gnode["properties"].is_object()) ? gnode["properties"] : nlohmann::json::object();
                if (gtype == "ui.image" || (gtype == "ui.button" && gprops.contains("source")) || gprops.contains("source")) {
                    std::string grid;
                    if (gprops.contains("source") && gprops["source"].is_object()) {
                        grid = jsonStr(gprops["source"], "resourceId", jsonStr(gprops["source"], "reference", ""));
                    } else if (gprops.contains("source") && gprops["source"].is_string()) {
                        grid = gprops["source"].get<std::string>();
                    } else {
                        grid = jsonStr(gprops, "resourceId", jsonStr(gprops, "reference", ""));
                    }
                    if (!grid.empty()) {
                        item.resourceId = grid;
                        if (std::find(btn.treeResourceIds.begin(), btn.treeResourceIds.end(), grid) == btn.treeResourceIds.end()) {
                            btn.treeResourceIds.push_back(grid);
                        }
                    }
                }
                if (gtype == "ui.gauge" || gleaf == "ring" || gleaf == "dial") {
                    btn.gaugeIsArc = true;
                    double rVal = jsonDouble(gprops, "level", jsonDouble(gprops, "value", item.level));
                    float lvl = static_cast<float>(rVal);
                    if (lvl > 1.0f && lvl <= 100.0f) lvl /= 100.0f;
                    item.level = std::clamp(lvl, 0.0f, 1.0f);
                    std::string col = jsonStr(gprops, "levelColor", jsonStr(gprops, "color", ""));
                    if (!col.empty() && parseHexColor(col, item.r, item.g, item.b)) item.hasColor = true;
                    std::string lbl = jsonStr(gprops, "label", "");
                    std::string val = jsonStr(gprops, "valueText", jsonStr(gprops, "reading", ""));
                    if (!lbl.empty() && item.name.empty()) item.name = lbl;
                    if (!val.empty() && readingPart.empty()) readingPart = val;
                } else if (gtype == "ui.range-bar" || gleaf == "bar" || gleaf.find("-bar") != std::string::npos) {
                    double rVal = jsonDouble(gprops, "end", jsonDouble(gprops, "level", jsonDouble(gprops, "value", item.level)));
                    float lvl = static_cast<float>(rVal);
                    if (lvl > 1.0f && lvl <= 100.0f) lvl /= 100.0f;
                    item.level = std::clamp(lvl, 0.0f, 1.0f);
                    std::string col = jsonStr(gprops, "startColor", jsonStr(gprops, "levelColor", jsonStr(gprops, "color", "")));
                    if (!col.empty() && parseHexColor(col, item.r, item.g, item.b)) item.hasColor = true;
                }
                std::string gtxt = widgetNodeText(gnode, gprops);
                if (!gtxt.empty()) {
                    if (gleaf == "name" || gleaf == "label") {
                        item.name = gtxt;
                    } else if (gleaf == "value") {
                        valPart = gtxt;
                    } else if (gleaf == "unit") {
                        unitPart = gtxt;
                    } else if (gleaf == "reading") {
                        readingPart = gtxt;
                    } else if (gtxt.find('%') != std::string::npos || gtxt.find("GB") != std::string::npos || gtxt.find("MB") != std::string::npos || gtxt.find("°") != std::string::npos || gtxt.find("\xc2\xb0") != std::string::npos || (!gtxt.empty() && isdigit(static_cast<unsigned char>(gtxt[0])))) {
                        if (valPart.empty()) valPart = gtxt;
                        else if (unitPart.empty() && gtxt.size() <= 4) unitPart = gtxt;
                    } else if (item.name.empty()) {
                        item.name = gtxt;
                    }
                }
                if (gnode.contains("children") && gnode["children"].is_array()) {
                    for (const auto& gch : gnode["children"]) self(self, gch);
                }
                if (!isHandledLeafType(gtype) && gnode.contains("fallback") && gnode["fallback"].is_object()) {
                    self(self, gnode["fallback"]);
                }
            };
            inspectGaugeSubtree(inspectGaugeSubtree, gRoot);
            if (!valPart.empty()) {
                item.reading = valPart + unitPart;
            } else if (!readingPart.empty()) {
                item.reading = readingPart;
            }
            if (item.reading.empty() || item.reading == "--") {
                item.reading = std::to_string(static_cast<int>(std::round(item.level * 100.0f))) + "%";
            }
            if (item.name.empty()) {
                size_t gIdx = btn.gauges.size();
                item.name = (gIdx == 0 ? "CPU" : (gIdx == 1 ? "RAM" : (gIdx == 2 ? "GPU" : ("G" + std::to_string(gIdx + 1)))));
            }
            btn.gauges.push_back(std::move(item));
        };

        bool isGridContainer = (leaf == "rings" || leaf == "rings-grid" || leaf == "bars" || leaf == "bars-rows" ||
                                leaf == "arcGrid" || leaf == "barStack" || leaf == "grid" ||
                                leaf.find("-grid") != std::string::npos || leaf.find("-rows") != std::string::npos ||
                                type == "ui.grid");
        if (isGridContainer && hasChildren) {
            bool parsedAny = false;
            for (const auto& gChild : node["children"]) {
                if (gChild.is_object()) {
                    std::string ctype = jsonStr(gChild, "type");
                    std::string cleaf = leafId(jsonStr(gChild, "id"));
                    nlohmann::json chProps = (gChild.contains("properties") && gChild["properties"].is_object()) ? gChild["properties"] : nlohmann::json::object();
                    bool isCell = (ctype == "ui.stack" || ctype == "ui.gauge" || ctype == "ui.dial" || ctype == "ui.range-bar" ||
                                   chProps.contains("level") || chProps.contains("value") ||
                                   (cleaf.size() >= 2 && cleaf[0] == 'g' && isdigit(static_cast<unsigned char>(cleaf[1]))) ||
                                   cleaf.find("gauge") != std::string::npos || cleaf.find("bar") != std::string::npos ||
                                   cleaf.find("ring") != std::string::npos || cleaf == "cpu" || cleaf == "ram" || cleaf == "gpu");
                    if (isCell) {
                        parseSingleGaugeNode(gChild);
                        parsedAny = true;
                    }
                }
            }
            if (parsedAny) return;
        }
        bool isDirectGaugeCell = ((leaf.size() >= 2 && leaf[0] == 'g' && isdigit(static_cast<unsigned char>(leaf[1]))) ||
                                  leaf.rfind("gauge-", 0) == 0 || leaf == "singleBar" || leaf == "dial" ||
                                  leaf == "cpu" || leaf == "ram" || leaf == "gpu" || type == "ui.gauge" || type == "ui.dial");
        if (isDirectGaugeCell) {
            parseSingleGaugeNode(node);
            return;
        }
    }

    // Battery device cell detection (single square/wide/tall/singleBar or multi rows/cols cells)
    if (btn.widgetType == "Battery") {
        auto parseBatteryDeviceNode = [&](const nlohmann::json& bRoot) {
            BatteryDeviceItem dev;
            std::string valPart;
            std::string unitPart;
            auto inspectBatterySubtree = [&](auto& self, const nlohmann::json& bnode) -> void {
                if (!bnode.is_object()) return;
                std::string bid = leafId(jsonStr(bnode, "id", ""));
                std::string btype = jsonStr(bnode, "type", "");
                nlohmann::json bprops = (bnode.contains("properties") && bnode["properties"].is_object()) ? bnode["properties"] : nlohmann::json::object();

                if (btype == "ui.icon") {
                    std::string ic = widgetIconName(bprops);
                    if (bid == "bolt" || ic == "zap" || ic == "battery-charging") {
                        dev.isCharging = true;
                        if (dev.iconName.empty() && ic == "battery-charging") dev.iconName = ic;
                    } else if (!ic.empty() && bid != "glyphFallback") {
                        dev.iconName = ic;
                    }
                }
                if (btype == "ui.icon" && bprops.contains("icon") && bprops["icon"].is_object() &&
                    dev.resourceId.empty()) {
                    dev.resourceId = jsonStr(bprops["icon"], "resourceId");
                }
                if (btype == "ui.image" && bid != "glyphFallback" && dev.resourceId.empty()) {
                    dev.resourceId = widgetArtworkKey(bprops);
                }
                if (btype == "ui.gauge" || bid == "ring") {
                    double rVal = jsonDouble(bprops, "level", jsonDouble(bprops, "value", -1.0));
                    if (rVal >= 0.0) {
                        float lvl = static_cast<float>(rVal);
                        if (lvl > 1.0f && lvl <= 100.0f) lvl /= 100.0f;
                        dev.level = std::clamp(lvl, 0.0f, 1.0f);
                    }
                    std::string col = jsonStr(bprops, "levelColor", jsonStr(bprops, "color", ""));
                    if (!col.empty() && parseHexColor(col, dev.r, dev.g, dev.b)) dev.hasColor = true;
                } else if (btype == "ui.range-bar" || bid == "bar") {
                    double rVal = jsonDouble(bprops, "end", jsonDouble(bprops, "level", jsonDouble(bprops, "value", -1.0)));
                    if (rVal >= 0.0) {
                        float lvl = static_cast<float>(rVal);
                        if (lvl > 1.0f && lvl <= 100.0f) lvl /= 100.0f;
                        dev.level = std::clamp(lvl, 0.0f, 1.0f);
                    }
                    std::string col = jsonStr(bprops, "startColor", jsonStr(bprops, "levelColor", jsonStr(bprops, "color", "")));
                    if (!col.empty() && parseHexColor(col, dev.r, dev.g, dev.b)) dev.hasColor = true;
                }
                std::string btxt = widgetNodeText(bnode, bprops);
                if (!btxt.empty()) {
                    if (bid == "name") dev.name = btxt;
                    else if (bid == "value") valPart = btxt;
                    else if (bid == "unit") unitPart = btxt;
                    else if (bid == "state") dev.stateText = btxt;
                    else if (bid == "hintText" && dev.stateText.empty()) dev.stateText = btxt;
                }
                if (bnode.contains("children") && bnode["children"].is_array()) {
                    for (const auto& bch : bnode["children"]) self(self, bch);
                }
            };
            inspectBatterySubtree(inspectBatterySubtree, bRoot);
            if (!valPart.empty()) dev.valueText = valPart + unitPart;
            else if (dev.level >= 0.0f) dev.valueText = std::to_string(static_cast<int>(std::round(dev.level * 100.0f))) + "%";
            if (!dev.name.empty() || !dev.valueText.empty() || !dev.iconName.empty() || !dev.resourceId.empty() || dev.level >= 0.0f) {
                btn.batteryDevices.push_back(std::move(dev));
            }
        };

        if (leaf == "square" || leaf == "wide" || leaf == "tall" || leaf == "singleBar" ||
            (type == "ui.grid" && hasChildren) || leaf.find("-grid") != std::string::npos || leaf.find("-rows") != std::string::npos) {
            if (leaf == "square" || leaf == "wide" || leaf == "tall" || leaf == "singleBar") {
                parseBatteryDeviceNode(node);
                return;
            }
            if (hasChildren) {
                bool parsedAny = false;
                for (const auto& bChild : node["children"]) {
                    if (bChild.is_object()) {
                        parseBatteryDeviceNode(bChild);
                        parsedAny = true;
                    }
                }
                if (parsedAny) return;
            }
        }
    }

    // Calendar Agenda & NextEvent row detection
    if (btn.widgetType == "Calendar") {
        if (leaf == "event" || leaf == "eventNarrow") ctx.inCalendarEvent = true;
        if (leaf == "glanceRows" || leaf == "compactRows" || leaf == "days" || leaf == "sections") ctx.inCalendarAgenda = true;
        if ((leaf == "glanceRows" || leaf == "compactRows") && hasChildren) {
            for (const auto& row : node["children"]) {
                if (!row.is_object()) continue;
                CalendarEventItem ev;
                auto inspectEvRow = [&](auto& self, const nlohmann::json& rn) -> void {
                    if (!rn.is_object()) return;
                    std::string rl = leafId(jsonStr(rn, "id", ""));
                    nlohmann::json rprops = (rn.contains("properties") && rn["properties"].is_object()) ? rn["properties"] : nlohmann::json::object();
                    std::string rtxt = widgetNodeText(rn, rprops);
                    if (!rtxt.empty()) {
                        if (rl == "title" && ev.title.empty()) ev.title = rtxt;
                        else if (rl == "time" && ev.timeText.empty()) ev.timeText = rtxt;
                        else if (rl == "location" && ev.location.empty()) ev.location = rtxt;
                    }
                    if (rn.contains("children") && rn["children"].is_array()) {
                        for (const auto& ch : rn["children"]) self(self, ch);
                    }
                };
                inspectEvRow(inspectEvRow, row);
                if (!ev.title.empty() || !ev.timeText.empty()) {
                    btn.calendarEvents.push_back(std::move(ev));
                }
            }
        }
    }

    // Handle ui.responsive by picking the active variant for (btn.width, btn.height)
    if (type == "ui.responsive") {
        const nlohmann::json* chosenChild = selectResponsiveChild(node, btn.width, btn.height);
        if (chosenChild) {
            walkUiTreeContextual(*chosenChild, btn, ctx, genericTexts, depth + 1);
        }
        return;
    }

    // Extract events (check both node["events"] and props["events"])
    std::vector<std::string> evs;
    if (node.contains("events") && node["events"].is_array()) {
        for (const auto& e : node["events"]) {
            if (e.is_string()) evs.push_back(e.get<std::string>());
        }
    }
    if (props.contains("events") && props["events"].is_array()) {
        for (const auto& e : props["events"]) {
            if (e.is_string()) evs.push_back(e.get<std::string>());
        }
    }

    if (!id.empty()) {
        bool hasSliderEv = std::find(evs.begin(), evs.end(), "change") != evs.end() ||
                           std::find(evs.begin(), evs.end(), "adjust") != evs.end() ||
                           std::find(evs.begin(), evs.end(), "slide") != evs.end();
        bool isActualSlider = (type == "ui.slider" || type == "macrodeck.slider" ||
                              ((type == "ui.range-bar" || hasSliderEv) && type != "ui.shape" && leaf != "trackFallback"));
        if (isActualSlider && (btn.sliderNodeId.empty() || type == "ui.slider" || hasSliderEv)) {
            btn.sliderNodeId = id;
        }
        if ((btn.primaryNodeId.empty() || ((btn.widgetType == "Countdown" || btn.widgetType == "Stopwatch") && leaf == "timer")) &&
            !hasSliderEv && !isActualSlider) {
            btn.primaryNodeId = id;
            btn.primaryNodeEvents = evs;
        }
    }

    if (type == "ui.button" && !evs.empty() && !id.empty()) {
        // Deduplicate by nodeId
        bool exists = false;
        for (const auto& existingSb : btn.subButtons) {
            if (existingSb.nodeId == id) { exists = true; break; }
        }
        if (!exists) {
            SubButtonNode sb;
            sb.nodeId = id;
            if (node.contains("children") && node["children"].is_array()) {
                for (const auto& ch : node["children"]) {
                    if (ch.is_object() && ch.contains("properties") && ch["properties"].is_object()) {
                        if (jsonStr(ch, "type") == "ui.icon") {
                            sb.iconName = jsonStr(ch["properties"], "icon");
                        } else if (jsonStr(ch, "type") == "ui.text") {
                            sb.label = trimText(jsonStr(ch["properties"], "text"));
                        }
                    }
                }
            }
            btn.subButtons.push_back(sb);
        }
    }

    if (!props.empty()) {
        // Root or primary container / ActionButton background & border
        if (depth <= 1 || leaf == "root" || leaf == "actionButton" || leaf == "musicPlayer" || leaf == "slider" ||
            leaf == "weather" || leaf == "gauges" || leaf == "timer" || leaf == "battery" ||
            leaf == "calendarAgenda" || leaf == "calendarNextEvent" || leaf == "historyGraph" ||
            (btn.widgetType == "ActionButton" && type == "ui.button")) {
            std::string bg = jsonStr(props, "backgroundColor", jsonStr(props, "background", ""));
            if (bg == "transparent" || bg == "none") {
                btn.hasBgColor = false;
            } else if (!bg.empty() && leaf != "finished") {
                uint8_t r, g, b;
                if (parseHexColor(bg, r, g, b)) {
                    btn.bgR = r; btn.bgG = g; btn.bgB = b;
                    btn.hasBgColor = true;
                }
            }
            applyButtonBorder(btn, props);
            if (btn.widgetType == "ActionButton" && (leaf == "actionButton" || type == "ui.button")) {
                std::string just = jsonStr(props, "justify", jsonStr(props, "justifyContent", ""));
                if (just == "start") btn.labelPosition = "top";
                else if (just == "center") btn.labelPosition = "center";
                else if (just == "end") btn.labelPosition = "bottom";
            }
        }

        // Handle built-in vector icon node (ui.icon)
        if (type == "ui.icon") {
            std::string ic = widgetIconName(props);
            if ((btn.widgetType == "Countdown" || btn.widgetType == "Stopwatch") && leaf == "state") {
                if (ic == "play") {
                    btn.countdownIsPaused = true;
                    btn.countdownIsRunning = false;
                    btn.stopwatchIsPaused = true;
                    btn.stopwatchIsRunning = false;
                } else if (ic == "pause") {
                    btn.countdownIsPaused = false;
                    btn.countdownIsRunning = true;
                    btn.stopwatchIsPaused = false;
                    btn.stopwatchIsRunning = true;
                }
            } else if (!ic.empty() && btn.iconName.empty() && leaf != "glyphFallback") {
                btn.iconName = ic;
            }
        }

        // Handle text nodes (including macrodeck.dynamic-text and macrodeck.progress-text with fallback)
        std::string txt = widgetNodeText(node, props);
        if (!txt.empty()) {
            if (btn.widgetType == "MusicPlayer") {
                if (ctx.inProviderLabels || ctx.inProvider) {
                    if (btn.musicProviderName.empty()) btn.musicProviderName = txt;
                    else if (btn.musicSourceName.empty() && txt != btn.musicProviderName) btn.musicSourceName = txt;
                } else if (ctx.inBadgeText || ctx.inTrailing) {
                    btn.musicBadgeText = txt;
                } else if (ctx.inTitleGate) {
                    btn.musicTitle = txt;
                } else if (ctx.inArtistGate) {
                    btn.musicArtist = txt;
                } else if (ctx.inAlbumGate) {
                    btn.musicAlbum = txt;
                } else if (!ctx.inTimelineGate) {
                    genericTexts.push_back(txt);
                }
            } else if (btn.widgetType == "Slider") {
                bool isValText = ctx.inSliderValue || leaf == "value" || (txt.find('%') != std::string::npos) ||
                                 startsWithSliderNumber(txt);
                if (isValText && leaf != "label") {
                    btn.sliderValueText = txt;
                } else if (ctx.inSliderHeader || leaf == "label") {
                    btn.labelText = txt;
                    btn.sliderShowLabel = true;
                } else {
                    genericTexts.push_back(txt);
                }
            } else if (btn.widgetType == "Clock") {
                bool isDynamicTimePlaceholder = (type == "macrodeck.dynamic-text") ||
                                                (props.contains("text") && props["text"].is_object() && props["text"].contains("$time")) ||
                                                (leaf == "timeFallback" || leaf == "dateFallback") ||
                                                (txt == "20:34");
                if (!isDynamicTimePlaceholder) {
                    if (ctx.inClockTime || leaf == "time" || leaf == "timeLocalized") {
                        btn.clockTimeText = txt;
                    } else if (ctx.inClockDate || leaf == "date") {
                        btn.clockDateText = txt;
                    } else if (ctx.inClockZone || leaf == "zone") {
                        btn.clockZoneText = txt;
                    }
                }
            } else if (btn.widgetType == "Weather") {
                auto isDeg = [](const std::string& s) {
                    return (s.find("°") != std::string::npos || s.find("\xc2\xb0") != std::string::npos ||
                            s.find("°C") != std::string::npos || s.find("°F") != std::string::npos);
                };
                bool isPureTemp = !txt.empty() && (isdigit(static_cast<unsigned char>(txt[0])) || txt[0] == '-') && (txt.size() <= 5);
                if (!ctx.inWeatherForecast && (leaf == "high" || leaf == "max" || leaf == "highTemp" ||
                    leaf == "maxTemp" || leaf == "highLabel" || txt.rfind("H:", 0) == 0 || txt.rfind("Y:", 0) == 0)) {
                    btn.weatherHigh = txt;
                } else if (!ctx.inWeatherForecast && (leaf == "low" || leaf == "min" || leaf == "lowTemp" ||
                    leaf == "minTemp" || leaf == "lowLabel" || txt.rfind("L:", 0) == 0 || txt.rfind("D:", 0) == 0)) {
                    btn.weatherLow = txt;
                } else if (leaf == "highLow" || leaf == "minMax" || leaf == "range" || txt.find('/') != std::string::npos) {
                    btn.weatherHighLow = txt;
                } else if (leaf == "temp" || leaf == "temperature" || isDeg(txt) || isPureTemp) {
                    btn.weatherTemp = isDeg(txt) ? txt : (txt + "\xc2\xb0");
                } else if (leaf == "condition" || leaf == "description" || leaf == "summary") {
                    btn.weatherCondition = txt;
                } else if (leaf == "location" || leaf == "city" || leaf == "title") {
                    btn.weatherLocation = txt;
                } else if (leaf == "hint" && btn.weatherCondition.empty()) {
                    btn.weatherCondition = txt;
                } else {
                    genericTexts.push_back(txt);
                }
            } else if (btn.widgetType == "Countdown") {
                if (leaf == "finishedTime") {
                    btn.countdownTimeText = txt;
                    btn.countdownIsFinished = true;
                } else if (leaf == "time" && type == "macrodeck.progress-text") {
                    // Only use static text fallback when not overridden by live $progress
                    if (btn.countdownTimeText.empty()) btn.countdownTimeText = txt;
                } else if ((leaf == "timeFallback" || ctx.inCountdownTime) && leaf != "dismissHint" && leaf != "caption") {
                    if (btn.countdownTimeText.empty()) btn.countdownTimeText = txt;
                } else if (ctx.inCountdownCaption || leaf == "caption") {
                    btn.countdownCaption = txt;
                }
            } else if (btn.widgetType == "Battery") {
                if (leaf == "hintText" && btn.batteryStateText.empty()) {
                    btn.batteryStateText = txt;
                } else if (txt.find('%') != std::string::npos && btn.batteryText.empty()) {
                    btn.batteryText = txt;
                } else {
                    genericTexts.push_back(txt);
                }
            } else if (btn.widgetType == "Stopwatch") {
                if ((leaf == "time" || ctx.inCountdownTime) && (txt.find(':') != std::string::npos || txt.find('.') != std::string::npos)) {
                    if (btn.stopwatchTimeText.empty()) btn.stopwatchTimeText = txt;
                }
            } else if (btn.widgetType == "Calendar") {
                if (leaf == "weekday") btn.calendarWeekdayText = txt;
                else if (leaf == "dayNumber") btn.calendarDayText = txt;
                else if (leaf == "heading") btn.calendarAgendaHeading = txt;
                else if (leaf == "dateLine") btn.calendarNextDate = txt;
                else if (ctx.inCalendarEvent || !ctx.inCalendarAgenda) {
                    if (leaf == "title") btn.calendarNextTitle = txt;
                    else if (leaf == "when") btn.calendarNextWhen = txt;
                    else if (leaf == "range" && btn.calendarNextWhen.empty()) btn.calendarNextWhen = txt;
                    else if (leaf == "location") btn.calendarNextLocation = txt;
                    else genericTexts.push_back(txt);
                }
            } else if (btn.widgetType == "HistoryGraph") {
                if (leaf == "title") {
                    btn.graphTitle = txt;
                    btn.labelText = txt;
                } else if (leaf == "subtitle") {
                    btn.subLabelText = txt;
                } else if (leaf == "value") {
                    btn.sliderValueText = txt;
                } else if (leaf == "unit") {
                    btn.graphUnit = txt;
                } else {
                    genericTexts.push_back(txt);
                }
            } else {
                if (txt.find("şuna değiştir") == std::string::npos && txt.find("Change folder") == std::string::npos) {
                    if (genericTexts.empty() || genericTexts.back() != txt) {
                        genericTexts.push_back(txt);
                    }
                }
                std::string tCol = jsonStr(props, "color", "");
                if (!tCol.empty() && parseHexColor(tCol, btn.textR, btn.textG, btn.textB)) {
                    btn.hasTextColor = true;
                }
                std::string align = jsonStr(props, "textAlign", "");
                if (!align.empty()) btn.textAlign = align;
                int fSize = jsonInt(props, "fontSize", 0);
                if (fSize > 0) btn.fontSize = fSize;
            }
        }

        // Handle image nodes (ui.image) and button artwork (ui.button with source)
        if (type == "ui.image" || props.contains("source")) {
            std::string fit = jsonStr(props, "fit", "");
            if (!fit.empty()) btn.iconFit = fit;

            if (props.contains("zoom") && props["zoom"].is_number()) {
                double z = props["zoom"].get<double>();
                int zoomPct = (z <= 10.0) ? static_cast<int>(std::round(z * 100.0)) : static_cast<int>(std::round(z));
                btn.iconZoom = std::clamp(zoomPct, 25, 250);
            }
            if (props.contains("offsetX") && props["offsetX"].is_number()) {
                double ox = props["offsetX"].get<double>();
                int oxPct = (std::fabs(ox) <= 1.0) ? static_cast<int>(std::round(ox * 100.0)) : static_cast<int>(std::round(ox));
                btn.iconOffsetX = std::clamp(oxPct, -50, 50);
            }
            if (props.contains("offsetY") && props["offsetY"].is_number()) {
                double oy = props["offsetY"].get<double>();
                int oyPct = (std::fabs(oy) <= 1.0) ? static_cast<int>(std::round(oy * 100.0)) : static_cast<int>(std::round(oy));
                btn.iconOffsetY = std::clamp(oyPct, -50, 50);
            }
            if (props.contains("opacity") && props["opacity"].is_number()) {
                double op = props["opacity"].get<double>();
                int opPct = (op <= 1.0) ? static_cast<int>(std::round(op * 100.0)) : static_cast<int>(std::round(op));
                btn.iconOpacity = std::clamp(opPct, 5, 100);
            }

            const std::string sourceId = widgetArtworkId(props);
            std::string rid = widgetArtworkKey(props);

            if (!rid.empty()) {
                if (std::find(btn.treeResourceIds.begin(), btn.treeResourceIds.end(), rid) == btn.treeResourceIds.end()) {
                    btn.treeResourceIds.push_back(rid);
                }
                if (btn.widgetType == "MusicPlayer") {
                    if (ctx.inBadgeIcon || ctx.inTrailing) {
                        if (rid.find("playing") != std::string::npos || rid.find("disc-spinning") != std::string::npos) {
                            btn.musicIsPlaying = true;
                        } else if (rid.find("paused") != std::string::npos) {
                            btn.musicIsPaused = true;
                        } else if (rid.find("warning") != std::string::npos) {
                            btn.musicHasWarning = true;
                        }
                    }
                    if (!isInternalMusicPlayerSvg(sourceId) &&
                        (ctx.inCoverGate || sourceId.find("artwork") != std::string::npos || leaf == "cover")) {
                        btn.resourceId = rid;
                        btn.musicArtworkId = sourceId;
                    } else if (btn.resourceId.empty() && !ctx.inProvider && !ctx.inBadgeIcon && !ctx.inTrailing &&
                               !isInternalMusicPlayerSvg(sourceId)) {
                        btn.resourceId = rid;
                        btn.musicArtworkId = sourceId;
                    }
                } else {
                    if (btn.widgetType == "Weather") {
                        if (!ctx.inWeatherForecast && (btn.resourceId.empty() || leaf == "icon" || leaf == "weatherIcon")) btn.resourceId = rid;
                    } else if (btn.resourceId.empty() || !isInternalMusicPlayerSvg(sourceId)) {
                        btn.resourceId = rid;
                    }
                }
            }
        }

        // Handle Countdown / Stopwatch ring / gauge node
        if ((btn.widgetType == "Countdown" || btn.widgetType == "Stopwatch") &&
            (type == "ui.gauge" || leaf == "ring") && leaf != "ringFallback") {
            double lvl = jsonDouble(props, "level", jsonDouble(props, "value", -1.0));
            if (lvl >= 0.0) {
                btn.countdownRingLevel = std::clamp(static_cast<float>(lvl), 0.0f, 1.0f);
            }
            std::string col = jsonStr(props, "levelColor", jsonStr(props, "color", ""));
            uint8_t cr = 0, cg = 0, cb = 0;
            if (!col.empty() && parseHexColor(col, cr, cg, cb)) {
                if (cr == 138 && cg == 138 && cb == 138) {
                    // #8a8a8a = TimerWidgetView paused tint; keep accentR/G/B clean
                    btn.countdownIsPaused = true;
                    btn.stopwatchIsPaused = true;
                } else {
                    btn.countdownIsPaused = false;
                    btn.stopwatchIsPaused = false;
                    btn.accentR = cr;
                    btn.accentG = cg;
                    btn.accentB = cb;
                    btn.hasAccentColor = true;
                }
            }
        }

        // Handle ui.chart (Macro Deck HistoryGraph)
        if ((type == "ui.chart" || leaf == "chart") && leaf != "chartFallback") {
            if (props.contains("points") && props["points"].is_array()) {
                btn.graphHistory.clear();
                for (const auto& pt : props["points"]) {
                    if (pt.is_number()) {
                        btn.graphHistory.push_back(std::clamp(pt.get<float>(), 0.0f, 1.0f));
                    }
                }
            }
            double lvl = jsonDouble(props, "level", jsonDouble(props, "value", -1.0));
            if (lvl >= 0.0) {
                float fLvl = static_cast<float>(lvl);
                if (fLvl > 1.0f && fLvl <= 100.0f) fLvl /= 100.0f;
                btn.sliderLevel = std::clamp(fLvl, 0.0f, 1.0f);
            }
            std::string col = jsonStr(props, "color", jsonStr(props, "strokeColor", ""));
            if (!col.empty() && parseHexColor(col, btn.accentR, btn.accentG, btn.accentB)) {
                btn.hasAccentColor = true;
            }
        }

        // Handle macrodeck.progress-bar and macrodeck.progress-text ($progress live interpolation)
        if (type == "macrodeck.progress-bar" || type == "macrodeck.progress-text" || type == "ui.range-bar" || leaf == "progress") {
            btn.hasProgressBar = true;
            std::string barColor = jsonStr(props, "startColor", jsonStr(props, "endColor", jsonStr(props, "color", "")));
            if (!barColor.empty()) {
                if (parseHexColor(barColor, btn.accentR, btn.accentG, btn.accentB)) {
                    btn.hasAccentColor = true;
                }
            }

            const nlohmann::json* progObj = nullptr;
            if (props.contains("value") && props["value"].is_object() && props["value"].contains("$progress")) {
                progObj = &props["value"]["$progress"];
            } else if (props.contains("$progress") && props["$progress"].is_object()) {
                progObj = &props["$progress"];
            }

            if (progObj && progObj->is_object()) {
                btn.treeHasProgress = true;
                double newPos = jsonDouble(*progObj, "positionMs", 0.0);
                double newDur = jsonDouble(*progObj, "durationMs", 0.0);
                double newRate = jsonDouble(*progObj, "rate", 1.0);
                std::string newAnchor = jsonStr(*progObj, "anchor", "");

                bool changed = (newAnchor != btn.progressAnchorStr) ||
                               (std::fabs(newPos - (btn.progressPositionMs - btn.progressAnchorOffsetMs)) > 50.0) ||
                               (std::fabs(newRate - btn.progressRate) > 1e-4) ||
                               (std::fabs(newDur - btn.progressDurationMs) > 50.0);

                if (changed || btn.progressAnchorTicks == 0) {
                    btn.progressAnchorOffsetMs = btn.widgetType == "MusicPlayer"
                        ? elapsedFromUtcAnchor(newAnchor) * newRate : 0.0;
                }
                btn.progressPositionMs = newPos + btn.progressAnchorOffsetMs;
                btn.progressDurationMs = newDur;
                btn.progressRate = newRate;
                if (changed || btn.progressAnchorTicks == 0) {
                    btn.progressAnchorStr = newAnchor;
                    btn.progressAnchorTicks = SDL_GetTicks64();
                }

                if (btn.widgetType == "Countdown") {
                    if (newRate > 0.0) {
                        btn.countdownIsRunning = true;
                        btn.countdownIsPaused = false;
                        btn.countdownIsFinished = false;
                    } else if (newPos > 0.0 && newDur > 0.0 && newPos < newDur) {
                        btn.countdownIsRunning = false;
                        btn.countdownIsPaused = true;
                    } else if (newPos <= 0.0) {
                        btn.countdownIsRunning = false;
                        btn.countdownIsPaused = false;
                    }
                } else if (btn.widgetType == "Stopwatch") {
                    btn.stopwatchIsRunning = (newRate > 0.0);
                    btn.stopwatchIsPaused = (newRate == 0.0 && newPos > 0.0);
                }
            } else if (props.contains("value") && props["value"].is_number()) {
                if (SDL_GetTicks() - btn.lastLocalSlideTick >= 350) {
                    float v = props["value"].get<float>();
                    if (v > 1.0f && v <= 100.0f) v /= 100.0f;
                    btn.sliderLevel = std::clamp(v, 0.0f, 1.0f);
                }
            }
        }

        // Handle Slider node (ui.slider)
        bool isSliderNode = (type == "ui.slider" || type == "macrodeck.slider" ||
                            ((type == "ui.range-bar" || type.find("slider") != std::string::npos) && type != "ui.shape" && leaf != "trackFallback"));
        if (isSliderNode && leaf != "trackFallback") {
            if (!id.empty()) {
                if (btn.sliderNodeId.empty() || type == "ui.slider" || leaf == "track") {
                    btn.sliderNodeId = id;
                }
                if (btn.primaryNodeId.empty()) btn.primaryNodeId = id;
            }
            for (const char* name : {"level", "value", "current", "percent", "position"}) {
                const auto property = props.find(name);
                if (property == props.end()) continue;
                double value = 0;
                if (property->is_number()) {
                    value = property->get<double>();
                } else if (property->is_string()) {
                    const auto number = findSliderNumber(property->get_ref<const std::string&>());
                    if (!number.found()) continue;
                    value = number.value;
                } else {
                    continue;
                }
                // Range bars always describe their fill as a fraction, whatever the property is called.
                const std::string meaning = type == "ui.range-bar" ? "level" : name;
                if (SDL_GetTicks() - btn.lastLocalSlideTick >= 350) {
                    btn.sliderLevel = sliderLevelForProperty(meaning, value, btn.sliderMin, btn.sliderMax);
                }
                btn.sliderLevelFromTree = true;
                btn.hasProgressBar = true;
                break;
            }
            std::string lvlCol = jsonStr(props, "levelColor", jsonStr(props, "color", ""));
            if (!lvlCol.empty() && parseHexColor(lvlCol, btn.accentR, btn.accentG, btn.accentB)) {
                btn.hasAccentColor = true;
            }
            std::string dir = jsonStr(props, "direction", "");
            if (!dir.empty()) {
                btn.sliderIsVertical = (dir == "vertical" || dir == "Vertical");
            }
            std::string inter = jsonStr(props, "interaction", "");
            if (!inter.empty()) {
                btn.sliderIsRelative = (inter == "relative" || inter == "Relative");
            }
            if (props.contains("step") && props["step"].is_number()) {
                btn.sliderLevelStep = props["step"].get<double>();
            }
        }
    }

    // For ui.first-fit, children are alternative density candidates of the SAME content;
    // walk only children[0] (the primary full-fidelity layout) so texts and subButtons are never duplicated!
    if (type == "ui.first-fit") {
        if (hasChildren) {
            walkUiTreeContextual(node["children"][0], btn, ctx, genericTexts, depth + 1);
        }
        return;
    }

    if (hasChildren) {
        for (const auto& child : node["children"]) {
            walkUiTreeContextual(child, btn, ctx, genericTexts, depth + 1);
        }
    }

    // Only walk fallback if this node isn't an already-handled native component
    if (!hasChildren && !isHandledLeafType(type) && node.contains("fallback") && node["fallback"].is_object()) {
        walkUiTreeContextual(node["fallback"], btn, ctx, genericTexts, depth + 1);
    }
}

static void addTreeArtwork(const nlohmann::json& node, std::set<std::string>& resources, int depth = 0) {
    if (!node.is_object() || depth > 48 || resources.size() >= 96) return;
    const auto props = node.find("properties");
    if (props != node.end() && props->is_object()) {
        const auto face = jsonStr(*props, "fontFace");
        if (!face.empty() && face.size() <= 160) resources.insert("font:" + face);
    }
    if (props != node.end() && props->is_object()) {
        auto id = widgetArtworkKey(*props);
        if (!id.empty()) resources.insert(std::move(id));
    }
    if (node.contains("children") && node["children"].is_array()) {
        for (const auto& child : node["children"]) addTreeArtwork(child, resources, depth + 1);
    }
    if (node.contains("fallback")) addTreeArtwork(node["fallback"], resources, depth + 1);
}

void DeckState::extractStateFromUiTree(DeckButton& btn) {
    if (btn.uiTree.is_null() || !btn.uiTree.is_object()) return;

    btn.primaryNodeId.clear();
    btn.primaryNodeEvents.clear();
    btn.sliderNodeId.clear();
    btn.subButtons.clear();
    btn.treeResourceIds.clear();
    btn.treeHasProgress = false;
    btn.hasAccentColor = false;

    std::vector<GaugeItem> prevGauges;
    std::vector<WeatherForecastDay> prevWeatherForecast;
    if (btn.widgetType == "MusicPlayer") {
        btn.musicProviderName.clear();
        btn.musicSourceName.clear();
        btn.musicBadgeText.clear();
        btn.musicTitle.clear();
        btn.musicArtist.clear();
        btn.musicAlbum.clear();
        btn.musicIsPlaying = false;
        btn.musicIsPaused = false;
        btn.musicHasWarning = false;
        btn.musicArtworkId.clear();
        btn.musicArtworkKey.clear();
        btn.resourceId.clear();
    } else if (btn.widgetType == "Slider") {
        btn.sliderValueText.clear();
        btn.sliderLevelFromTree = false;
        btn.labelText = btn.staticLabel;
    } else if (btn.widgetType == "Clock") {
        btn.clockIsAnalog = btn.clockConfiguredAnalog;
        btn.clockTimeText.clear();
        btn.clockDateText.clear();
    } else if (btn.widgetType == "Weather") {
        btn.weatherHigh.clear();
        btn.weatherLow.clear();
        prevWeatherForecast = btn.weatherForecast;
        btn.weatherTemp.clear();
        btn.weatherCondition.clear();
        btn.weatherHighLow.clear();
        btn.weatherForecast.clear();
    } else if (btn.widgetType == "Gauges") {
        prevGauges = btn.gauges;
        btn.gauges.clear();
    } else if (btn.widgetType == "Countdown") {
        btn.countdownTimeText.clear();
        btn.countdownIsFinished = false;
        btn.countdownIsPaused = false;
        btn.countdownIsRunning = false;
        btn.hasAccentColor = false;
        btn.accentR = 33; btn.accentG = 150; btn.accentB = 243;
    } else if (btn.widgetType == "Stopwatch") {
        btn.stopwatchTimeText.clear();
        btn.stopwatchIsRunning = false;
        btn.stopwatchIsPaused = false;
    } else if (btn.widgetType == "Battery") {
        btn.batteryDevices.clear();
        btn.batteryText.clear();
        btn.batteryStateText.clear();
        btn.batteryLevel = -1.0f;
        btn.batteryIsCharging = false;
        btn.iconName.clear();
    } else if (btn.widgetType == "Calendar") {
        btn.calendarWeekdayText.clear();
        btn.calendarDayText.clear();
        btn.calendarAgendaHeading.clear();
        btn.calendarEvents.clear();
        btn.calendarNextDate.clear();
        btn.calendarNextTitle.clear();
        btn.calendarNextWhen.clear();
        btn.calendarNextLocation.clear();
    }

    std::vector<std::string> genericTexts;
    UiWalkContext ctx;
    walkUiTreeContextual(btn.uiTree, btn, ctx, genericTexts, 0);
    if (btn.widgetType == "Weather") fillWeatherDetails(btn.uiTree, btn, false);
    std::set<std::string> artwork(btn.treeResourceIds.begin(), btn.treeResourceIds.end());
    addTreeArtwork(btn.uiTree, artwork);
    btn.treeResourceIds.assign(artwork.begin(), artwork.end());

    if (btn.widgetType == "Battery") {
        for (const auto& device : btn.batteryDevices) {
            if (!device.resourceId.empty()) artwork.insert(device.resourceId);
        }
        btn.treeResourceIds.assign(artwork.begin(), artwork.end());
    }

    if (btn.widgetType == "Gauges") {
        if (btn.gauges.empty() && !prevGauges.empty()) {
            btn.gauges = prevGauges;
        } else {
            for (size_t i = 0; i < btn.gauges.size() && i < prevGauges.size(); ++i) {
                if (btn.gauges[i].name.empty() && !prevGauges[i].name.empty()) {
                    btn.gauges[i].name = prevGauges[i].name;
                }
                if (btn.gauges[i].resourceId.empty() && !prevGauges[i].resourceId.empty()) {
                    btn.gauges[i].resourceId = prevGauges[i].resourceId;
                }
                if ((btn.gauges[i].reading.empty() || btn.gauges[i].reading == "--") && !prevGauges[i].reading.empty() && prevGauges[i].reading != "--") {
                    btn.gauges[i].reading = prevGauges[i].reading;
                }
                if (!btn.gauges[i].hasColor && prevGauges[i].hasColor) {
                    btn.gauges[i].r = prevGauges[i].r;
                    btn.gauges[i].g = prevGauges[i].g;
                    btn.gauges[i].b = prevGauges[i].b;
                    btn.gauges[i].hasColor = true;
                }
            }
        }
        static const SDL_Color defaultGaugeColors[4] = {
            {59, 130, 246, 255},  // Blue (CPU)
            {168, 85, 247, 255},  // Purple (RAM)
            {34, 197, 94, 255},   // Green (GPU)
            {245, 158, 11, 255}   // Amber
        };
        for (size_t i = 0; i < btn.gauges.size(); ++i) {
            auto& gi = btn.gauges[i];
            if (!gi.hasColor) {
                const auto& dc = defaultGaugeColors[i % 4];
                gi.r = dc.r; gi.g = dc.g; gi.b = dc.b;
                gi.hasColor = true;
            }
            if (gi.reading.empty() || gi.reading == "--") {
                gi.reading = std::to_string(static_cast<int>(std::round(gi.level * 100.0f))) + "%";
            }
            if (!gi.resourceId.empty()) {
                if (std::find(btn.treeResourceIds.begin(), btn.treeResourceIds.end(), gi.resourceId) == btn.treeResourceIds.end()) {
                    btn.treeResourceIds.push_back(gi.resourceId);
                }
            }
        }
    }

    if (btn.widgetType == "MusicPlayer") {
        if (btn.musicProviderName.empty()) btn.musicProviderName = "Spotify";
        if (btn.musicTitle.empty() && !genericTexts.empty()) {
            if (genericTexts.size() >= 2 && (genericTexts[0] == "Spotify" || genericTexts[0] == "Music")) {
                btn.musicTitle = genericTexts[1];
                if (genericTexts.size() > 2) btn.musicArtist = genericTexts[2];
                if (genericTexts.size() > 3) btn.musicAlbum = genericTexts[3];
            } else {
                btn.musicTitle = genericTexts[0];
                if (genericTexts.size() > 1) btn.musicArtist = genericTexts[1];
                if (genericTexts.size() > 2) btn.musicAlbum = genericTexts[2];
            }
        }
        const auto nothingPlaying = localizedWidgetText({{"scope", "macrodeck.app"}, {"key", "Widgets.MusicPlayer.NothingPlaying"}});
        btn.musicHasTrack = !btn.musicTitle.empty() &&
                            btn.musicTitle != nothingPlaying &&
                            btn.musicTitle != "Nothing playing" &&
                            btn.musicTitle != "No media session";
        if (!btn.treeHasProgress || !btn.musicHasTrack) {
            btn.progressPositionMs = 0;
            btn.progressDurationMs = 0;
            btn.progressRate = 0;
            btn.progressAnchorTicks = 0;
            btn.progressAnchorOffsetMs = 0;
            btn.progressAnchorStr.clear();
        } else if (btn.musicIsPaused || btn.musicHasWarning) {
            btn.progressPositionMs = std::max(0.0, btn.progressPositionMs - btn.progressAnchorOffsetMs);
            btn.progressAnchorOffsetMs = 0;
            btn.progressRate = 0;
        }
        btn.musicIsPlaying = btn.musicHasTrack && btn.progressRate > 0;
        if (btn.musicHasTrack && !btn.musicArtworkId.empty() && btn.resourceId == btn.musicArtworkId) {
            const auto identity = btn.musicTitle + "\n" + btn.musicArtist + "\n" + btn.musicAlbum;
            btn.musicArtworkKey = btn.musicArtworkId + "\ntrack:" + std::to_string(std::hash<std::string>{}(identity));
            artwork.erase(btn.resourceId);
            btn.resourceId = btn.musicArtworkKey;
            artwork.insert(btn.resourceId);
            btn.treeResourceIds.assign(artwork.begin(), artwork.end());
        }
        btn.labelText = btn.musicTitle;
        btn.subLabelText = btn.musicArtist;
        btn.thirdLabelText = btn.musicAlbum;
    } else if (btn.widgetType == "Slider") {
        if (btn.sliderValueText.empty()) {
            for (auto it = genericTexts.begin(); it != genericTexts.end(); ) {
                if (it->find('%') != std::string::npos || startsWithSliderNumber(*it)) {
                    btn.sliderValueText = *it;
                    it = genericTexts.erase(it);
                    break;
                } else {
                    ++it;
                }
            }
        }
        if (btn.labelText.empty() && !btn.staticLabel.empty()) {
            btn.labelText = btn.staticLabel;
        }
        if (btn.labelText.empty() && !genericTexts.empty()) {
            btn.labelText = genericTexts[0];
        }
        // The readout is rounded and formatted, so it only sets the position when the widget sends no level.
        if (!btn.sliderLevelFromTree && SDL_GetTicks() - btn.lastLocalSlideTick >= 350) {
            if (const auto number = findSliderNumber(btn.sliderValueText); number.found()) {
                const bool percentOfUnit = btn.sliderMin == 0 && btn.sliderMax == 1 &&
                                           btn.sliderValueText.find('%') != std::string::npos;
                btn.sliderLevel = sliderLevelForValue(percentOfUnit ? number.value / 100 : number.value,
                                                      btn.sliderMin, btn.sliderMax);
            }
        }
    } else if (btn.widgetType == "Clock") {
        if (btn.clockTimeText.empty() && !genericTexts.empty()) {
            btn.clockTimeText = genericTexts[0];
            if (btn.clockDateText.empty() && genericTexts.size() > 1) btn.clockDateText = genericTexts[1];
            if (btn.clockZoneText.empty() && genericTexts.size() > 2) btn.clockZoneText = genericTexts[2];
        }
        btn.labelText = btn.clockTimeText;
        btn.subLabelText = btn.clockDateText;
        btn.thirdLabelText = btn.clockZoneText;
    } else if (btn.widgetType == "Weather") {
        for (const auto& gt : genericTexts) {
            bool hasDeg = (gt.find("°") != std::string::npos || gt.find("\xc2\xb0") != std::string::npos ||
                           gt.find("°C") != std::string::npos || gt.find("°F") != std::string::npos);
            bool isDigitStart = !gt.empty() && (isdigit(static_cast<unsigned char>(gt[0])) || gt[0] == '-');
            bool isHighLow = (gt.find('/') != std::string::npos);

            if (isHighLow) {
                btn.weatherHighLow = gt;
            } else if (btn.weatherTemp.empty() && (hasDeg || (isDigitStart && gt.size() <= 6))) {
                btn.weatherTemp = hasDeg ? gt : (gt + "\xc2\xb0");
            } else if (btn.weatherLocation.empty() && (gt == "Istanbul" || gt == "İstanbul" || gt.size() >= 10)) {
                btn.weatherLocation = gt;
            } else if (btn.weatherCondition.empty()) {
                btn.weatherCondition = gt;
            } else if (btn.weatherLocation.empty()) {
                btn.weatherLocation = gt;
            } else if (btn.weatherHighLow.empty()) {
                btn.weatherHighLow = gt;
            }
        }
        if (btn.weatherTemp.empty() && !btn.staticLabel.empty() &&
            btn.staticLabel.find_first_of("0123456789") == 0) {
            std::string sl = btn.staticLabel;
            btn.weatherTemp = (sl.find("°") != std::string::npos || sl.find("\xc2\xb0") != std::string::npos) ? sl : (sl + "\xc2\xb0");
        }
        if (btn.weatherForecast.empty() && !prevWeatherForecast.empty()) {
            btn.weatherForecast = prevWeatherForecast;
        }
        if (!btn.weatherForecast.empty()) {
            if (btn.weatherHigh.empty()) btn.weatherHigh = btn.weatherForecast.front().maxTemp;
            if (btn.weatherLow.empty()) btn.weatherLow = btn.weatherForecast.front().minTemp;
        }
        if (btn.weatherHighLow.empty() && (!btn.weatherHigh.empty() || !btn.weatherLow.empty())) {
            const auto pointed = [](const std::string& value, const char* prefix) {
                return value.empty() || value.find(':') != std::string::npos ? value : prefix + value;
            };
            const auto high = pointed(btn.weatherHigh, "H: ");
            const auto low = pointed(btn.weatherLow, "L: ");
            btn.weatherHighLow = high + (!high.empty() && !low.empty() ? " / " : "") + low;
        }
        btn.labelText = btn.weatherTemp;
        btn.subLabelText = btn.weatherCondition;
        btn.thirdLabelText = btn.weatherLocation;
    } else if (btn.widgetType == "Countdown") {
        if (btn.countdownTimeText.empty() && !genericTexts.empty()) {
            btn.countdownTimeText = genericTexts[0];
        }
        btn.labelText = btn.countdownTimeText;
        btn.subLabelText = btn.countdownCaption;
    } else if (btn.widgetType == "Battery") {
        if (!btn.batteryDevices.empty()) {
            const auto& d0 = btn.batteryDevices[0];
            btn.batteryLevel = d0.level;
            btn.batteryIsCharging = d0.isCharging;
            if (!d0.valueText.empty()) btn.batteryText = d0.valueText;
            if (!d0.stateText.empty()) btn.batteryStateText = d0.stateText;
            if (btn.iconName.empty() && !d0.iconName.empty()) btn.iconName = d0.iconName;
        } else if (!genericTexts.empty() && btn.batteryText.empty()) {
            for (const auto& gt : genericTexts) {
                if (gt.find('%') != std::string::npos) {
                    btn.batteryText = gt;
                    break;
                }
            }
        }
    } else if (btn.widgetType == "Stopwatch") {
        if (btn.stopwatchTimeText.empty() && !genericTexts.empty()) {
            btn.stopwatchTimeText = genericTexts[0];
        }
    } else if (btn.widgetType == "Calendar") {
        if (btn.calendarWeekdayText.empty() && genericTexts.size() >= 2) {
            btn.calendarMonthText = genericTexts[0];
            btn.calendarDayText = genericTexts[1];
            if (genericTexts.size() >= 3) btn.calendarWeekdayText = genericTexts[2];
        }
    } else if (btn.widgetType == "HistoryGraph") {
        for (const auto& gt : genericTexts) {
            if (gt.find('%') != std::string::npos || (!gt.empty() && isdigit(static_cast<unsigned char>(gt[0])) && gt.size() <= 7)) {
                btn.sliderValueText = gt;
            } else if (btn.labelText.empty()) {
                btn.labelText = gt;
            } else if (btn.subLabelText.empty()) {
                btn.subLabelText = gt;
            }
        }
        if (btn.labelText.empty() && !btn.staticLabel.empty()) {
            btn.labelText = btn.staticLabel;
        }
        if (btn.sliderValueText.empty()) {
            if (!btn.graphHistory.empty()) {
                int pct = static_cast<int>(std::round(btn.graphHistory.back() * 100.0f));
                btn.sliderValueText = std::to_string(pct) + " %";
            } else if (btn.sliderLevel > 0.0f) {
                int pct = static_cast<int>(std::round(btn.sliderLevel * 100.0f));
                btn.sliderValueText = std::to_string(pct) + " %";
            }
        }
    } else {
        if (!genericTexts.empty()) {
            btn.labelText = genericTexts[0];
            btn.subLabelText = (genericTexts.size() > 1) ? genericTexts[1] : btn.staticSubLabel;
            btn.thirdLabelText = (genericTexts.size() > 2) ? genericTexts[2] : "";
        } else {
            btn.labelText = btn.staticLabel;
            btn.subLabelText = btn.staticSubLabel;
            btn.thirdLabelText.clear();
        }
    }

    if (!btn.resourceId.empty() || !btn.loadedResourceId.empty()) bindResourceIcon(btn);
}

void DeckState::handleUiSessionTreeUpdated(const std::string& sessionId, int revision, const nlohmann::json& tree) {
    std::string wid;
    auto it = sessionToWidget_.find(sessionId);
    if (it != sessionToWidget_.end()) {
        wid = it->second;
    } else {
        for (const auto& b : buttons_) {
            if (b.sessionId == sessionId) {
                wid = b.widgetId;
                sessionToWidget_[sessionId] = wid;
                break;
            }
        }
    }
    if (wid.empty()) return;

    nlohmann::json rootTree = (tree.is_object() && tree.contains("root") && tree["root"].is_object())
                              ? tree["root"] : tree;

    if (DeckButton* btn = getButtonById(wid)) {
        if (btn->sessionId == sessionId && revision < btn->revision) return;
        btn->sessionId = sessionId;
        btn->revision = revision;
        btn->uiTree = rootTree;
        extractStateFromUiTree(*btn);
    }

    for (auto& f : folders_) {
        for (auto& w : f.widgets) {
            if (w.widgetId == wid) {
                w.sessionId = sessionId;
                w.revision = revision;
                w.uiTree = rootTree;
                extractStateFromUiTree(w);
            }
        }
    }
}

static bool patchSetProperties(nlohmann::json& node, const std::string& targetId, const nlohmann::json& props, const nlohmann::json& removedProps) {
    if (!node.is_object()) return false;
    if (jsonStr(node, "id", "") == targetId) {
        if (!node.contains("properties") || !node["properties"].is_object()) {
            node["properties"] = nlohmann::json::object();
        }
        if (props.is_object()) {
            for (auto it = props.begin(); it != props.end(); ++it) {
                node["properties"][it.key()] = it.value();
            }
        }
        if (removedProps.is_array()) {
            for (const auto& rm : removedProps) {
                if (rm.is_string()) {
                    node["properties"].erase(rm.get<std::string>());
                }
            }
        }
        return true;
    }
    if (node.contains("children") && node["children"].is_array()) {
        for (auto& child : node["children"]) {
            if (patchSetProperties(child, targetId, props, removedProps)) return true;
        }
    }
    if (node.contains("fallback") && node["fallback"].is_object()) {
        if (patchSetProperties(node["fallback"], targetId, props, removedProps)) return true;
    }
    return false;
}

static bool patchInsertNode(nlohmann::json& node, const std::string& parentId, int index, const nlohmann::json& newNode) {
    if (!node.is_object()) return false;
    if (jsonStr(node, "id", "") == parentId) {
        if (!node.contains("children") || !node["children"].is_array()) {
            node["children"] = nlohmann::json::array();
        }
        auto& children = node["children"];
        if (index < 0 || index >= static_cast<int>(children.size())) {
            children.push_back(newNode);
        } else {
            children.insert(children.begin() + index, newNode);
        }
        return true;
    }
    if (node.contains("children") && node["children"].is_array()) {
        for (auto& child : node["children"]) {
            if (patchInsertNode(child, parentId, index, newNode)) return true;
        }
    }
    if (node.contains("fallback") && node["fallback"].is_object()) {
        if (patchInsertNode(node["fallback"], parentId, index, newNode)) return true;
    }
    return false;
}

static bool patchRemoveNode(nlohmann::json& node, const std::string& targetId, nlohmann::json* outRemoved = nullptr) {
    if (!node.is_object()) return false;
    if (node.contains("children") && node["children"].is_array()) {
        auto& children = node["children"];
        for (auto it = children.begin(); it != children.end(); ++it) {
            if (jsonStr(*it, "id", "") == targetId) {
                if (outRemoved) *outRemoved = *it;
                children.erase(it);
                return true;
            }
            if (patchRemoveNode(*it, targetId, outRemoved)) return true;
        }
    }
    if (node.contains("fallback") && node["fallback"].is_object()) {
        if (patchRemoveNode(node["fallback"], targetId, outRemoved)) return true;
    }
    return false;
}

static bool patchReplaceNode(nlohmann::json& node, const std::string& targetId, const nlohmann::json& replacement) {
    if (!node.is_object()) return false;
    if (jsonStr(node, "id", "") == targetId) {
        node = replacement;
        return true;
    }
    if (node.contains("children") && node["children"].is_array()) {
        for (auto& child : node["children"]) {
            if (patchReplaceNode(child, targetId, replacement)) return true;
        }
    }
    if (node.contains("fallback") && node["fallback"].is_object()) {
        if (patchReplaceNode(node["fallback"], targetId, replacement)) return true;
    }
    return false;
}

bool DeckState::handleUiSessionPatched(const std::string& sessionId, const nlohmann::json& patch) {
    std::string wid;
    auto it = sessionToWidget_.find(sessionId);
    if (it != sessionToWidget_.end()) {
        wid = it->second;
    } else {
        for (const auto& b : buttons_) {
            if (b.sessionId == sessionId) {
                wid = b.widgetId;
                sessionToWidget_[sessionId] = wid;
                break;
            }
        }
    }
    if (wid.empty()) return false;

    DeckButton* targetBtn = getButtonById(wid);
    if (!targetBtn) {
        for (auto& f : folders_) {
            for (auto& w : f.widgets) {
                if (w.widgetId == wid) {
                    targetBtn = &w;
                    break;
                }
            }
            if (targetBtn) break;
        }
    }
    if (!targetBtn || targetBtn->uiTree.is_null() || !targetBtn->uiTree.is_object()) return false;

    int fromRev = jsonInt(patch, "fromRevision", jsonInt(patch, "baseRevision", -1));
    int toRev = jsonInt(patch, "toRevision", jsonInt(patch, "nextRevision", targetBtn->revision + 1));
    if (targetBtn->sessionId != sessionId) return false;
    if (toRev <= targetBtn->revision) return true;
    if (fromRev != -1 && fromRev != targetBtn->revision) return false;

    if (!patch.contains("operations") || !patch["operations"].is_array()) return false;
    auto updatedTree = targetBtn->uiTree;
    for (const auto& op : patch["operations"]) {
        if (!op.is_object()) return false;
        std::string type = jsonStr(op, "op", jsonStr(op, "type", ""));
        if (type == "set-properties" || type == "updateProperties") {
            std::string nodeId = jsonStr(op, "nodeId", "");
            nlohmann::json props = op.contains("properties") ? op["properties"] : nlohmann::json::object();
            nlohmann::json removed = op.contains("removedProperties") ? op["removedProperties"] : nlohmann::json::array();
            if (!patchSetProperties(updatedTree, nodeId, props, removed)) return false;
        } else if (type == "insert-node") {
            std::string parentId = jsonStr(op, "parentId", "");
            int idx = jsonInt(op, "index", -1);
            if (!op.contains("node") || !patchInsertNode(updatedTree, parentId, idx, op["node"])) return false;
        } else if (type == "remove-node") {
            std::string nodeId = jsonStr(op, "nodeId", "");
            if (!patchRemoveNode(updatedTree, nodeId, nullptr)) return false;
        } else if (type == "replace-node" || type == "replaceNode") {
            std::string nodeId = jsonStr(op, "nodeId", "");
            if (!op.contains("node") || !patchReplaceNode(updatedTree, nodeId, op["node"])) return false;
        } else if (type == "move-node") {
            std::string nodeId = jsonStr(op, "nodeId", "");
            std::string parentId = jsonStr(op, "parentId", "");
            int idx = jsonInt(op, "index", -1);
            nlohmann::json removedNode;
            if (!patchRemoveNode(updatedTree, nodeId, &removedNode)) return false;
            if (!patchInsertNode(updatedTree, parentId, idx, removedNode)) return false;
        } else {
            return false;
        }
    }

    targetBtn->uiTree = std::move(updatedTree);
    targetBtn->revision = toRev;
    extractStateFromUiTree(*targetBtn);

    // Sync patched uiTree and extracted state to all matching instances in folders_
    for (auto& f : folders_) {
        for (auto& w : f.widgets) {
            if (w.widgetId == wid && &w != targetBtn) {
                w.revision = toRev;
                w.uiTree = targetBtn->uiTree;
                extractStateFromUiTree(w);
            }
        }
    }
    return true;
}
