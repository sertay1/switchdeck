from pathlib import Path
root=Path(__file__).resolve().parents[1]
state='\n'.join((root/'source'/name).read_text(encoding='utf-8') for name in ('deck_state.cpp','widget_state.cpp','resource_cache.cpp'))
tree=(root/'source/widget_tree.cpp').read_text(encoding='utf-8')
ui=(root/'source/ui_renderer.cpp').read_text(encoding='utf-8')
ws=(root/'source/ws_client.cpp').read_text(encoding='utf-8')
updater=(root/'source/updater.cpp').read_text(encoding='utf-8')
def function(src,signature):
    a=src.index(signature)
    return src[a:src.index('\n}',a)+2]+'\n'
parts=['''#include "deck_state.hpp"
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
''']
for sig in ['std::string trimText','double DeckButton::getCurrentProgressMs','float DeckButton::getCurrentProgressFraction','std::string DeckButton::formatDurationMs','bool DeckButton::countdownIsIdle','std::string DeckButton::countdownReadout','static std::string leafId','static std::string resolveWidgetText','std::string widgetNodeText','std::string widgetIconName','static void fillWeatherDetails','const nlohmann::json* selectResponsiveChild']:
    # The responsive helper's declaration can use the Json alias in the source.
    if sig not in state and 'selectResponsiveChild' in sig:
        import re
        m=re.search(r'^.*selectResponsiveChild\([^;]+\{',state,re.M)
        sig=m.group(0).split('{')[0].rstrip()
    parts.append(function(state,sig))
parts.append(function(tree,'std::string formatClockDate'))
for sig in ['void UIRenderer::drawText','void UIRenderer::drawWrappedText','void UIRenderer::drawVectorIcon']:
    parts.append(function(ui,sig).replace('UIRenderer::','FakeUi::'))
parts.append(function(state,'static void copyRuntimeState'))
parts.append(function(updater,'static std::optional<std::array<int, 3>> parseReleaseVersion'))
parts.append('''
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
''')
parts.append(function(ws,'bool WebSocketClient::readFrame').replace('WebSocketClient::','ConnectionTest::')
             .replace('timeval ', 'TestTimeout ').replace('recv(', 'readSocket('))
parts.append('''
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
''')
for sig in ['void WebSocketClient::syncWidgetSessions', 'void WebSocketClient::queueSessionAttach',
            'void WebSocketClient::queueSessionClose', 'void WebSocketClient::retryWidgetSession',
            'void WebSocketClient::resyncWidgetSession', 'bool WebSocketClient::hasWidgetSession',
            'bool WebSocketClient::handleUiSessionMessage', 'void WebSocketClient::sendUiEvent']:
    parts.append(function(ws,sig).replace('WebSocketClient::','WidgetConnectionTest::'))
parts.append('''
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
''')
for sig in ['std::string widgetArtworkId', 'std::string widgetArtworkKey']:
    parts.append(function(state,sig))
parts.append('''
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
''')
artwork = tree.index('    void artwork(')
parts.append(tree[artwork:tree.index('\n    }', artwork)+6].replace('void artwork(', 'void ArtworkTest::artwork(', 1))
parts.append('''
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
''')
parts.append(r'''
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
''')
turn=(root/'source/ui_renderer.hpp').read_text(encoding='utf-8')
turn=turn[turn.index('        struct Turn {'):turn.index('} turn;')]+'};\n'
parts.append('constexpr double turnRadians = 3.14159265358979323846 / 180;\n'+turn)
parts.append(function(tree,'UIRenderer::LevelControl::Turn UIRenderer::LevelControl::Turn::undo')
             .replace('UIRenderer::LevelControl::','').replace('radians','turnRadians'))
parts.append('''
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
''')
parts.append(r'''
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
''')
for sig in ['static std::string cleanJsonString','bool WebSocketClient::httpRequest','WebSocketClient::RefreshResult WebSocketClient::tryRefreshToken']:
    parts.append(function(ws,sig).replace('WebSocketClient::','SessionRenewalTest::'))
parts.append(r'''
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
''')
for sig in ['bool DeckState::openFolder','bool DeckState::goParentFolder','bool DeckState::goBackFolder']:
    parts.append(function(state,sig).replace('DeckState::','FolderTest::'))
parts.append('''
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
''')
parts.append('''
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
''')
parts.append(function(state,'static void pauseInvalidatedMusic'))
parts.insert(1, 'Uint64 SDL_GetTicks64() { return 1000; }\n')
for sig in ['bool DeckState::handleMd3WidgetUpsert','const DeckButton* DeckState::findSpotifyPlayAction',
            'void DeckState::registerWidgetSession','void DeckState::handleUiSessionClosedOrInvalidated']:
    parts.append(function(state,sig).replace('DeckState::','SessionState::'))
for sig in ['const Json& object','const Json& children','int alignedOffset','SDL_Rect inset','bool textComponent','bool levelComponent']:
    parts.append(function(tree,sig))
# Compile the production layout engine with deterministic font metrics; no GPU or Switch is emulated.
a=tree.index('struct UIRenderer::WidgetTree {')
b=tree.index('    SDL_Color accent()',a)
layout=tree[a:b].replace('struct UIRenderer::WidgetTree','struct Layout').replace('UIRenderer& ui','FakeUi& ui')+'};\n'
parts.append(layout)
parts.append(r'''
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
 alignas(DeckState) unsigned char stateStorage[sizeof(DeckState)]{};
 auto& mockState=*reinterpret_cast<DeckState*>(stateStorage);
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
''')
# Avoid forming an unconstructed DeckState: the layout reference is replaced with an empty test type.
parts=[p.replace('const DeckState& state;', 'const int& state;') for p in parts]
parts[-1]=parts[-1].replace('alignas(DeckState) unsigned char stateStorage[sizeof(DeckState)]{};\n auto& mockState=*reinterpret_cast<DeckState*>(stateStorage);','const int mockState=0;')
(root/'tests/generated.cpp').write_text('\n'.join(parts),encoding='utf-8')
print('Generated tests from production functions')
