// Checks how an update is chosen, verified and swapped in. Works in the current folder.
#include "update_package.hpp"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
using Json = nlohmann::json;

static void write(const std::string& path, const std::string& data) { std::ofstream(path, std::ios::binary) << data; }
static std::string read(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}
// Parses the text again, because GitHub's answer also arrives as text.
static UpdatePackage findIn(const Json& release) { return findUpdatePackage(Json::parse(release.dump())); }
static bool exists(const std::string& path) { return std::ifstream(path).good(); }

int main() {
    const std::string hash(64, 'a');
    const Json nro = {{"name", "SwitchDeck.nro"}, {"size", 12103511}, {"digest", "sha256:" + hash},
        {"browser_download_url", "https://github.com/sertay1/switchdeck/releases/download/v1.0.3/SwitchDeck.nro"}};
    const auto find = [](const Json& asset) { return findIn({{"assets", Json::array({asset})}}); };
    const auto changed = [&](const char* key, const Json& value) { auto copy = nro; copy[key] = value; return copy; };

    const auto found = findIn({{"assets", {{{"name", "SwitchDeck_v1.0.3.zip"}}, nro}}});
    assert(found.url == nro["browser_download_url"] && found.sha256 == hash && found.size == 12103511);
    assert(findIn(Json::object()).url.empty() && findIn({{"assets", nullptr}}).url.empty());
    assert(find("text").url.empty());
    assert(find(changed("name", "Other.nro")).url.empty());
    for (const char* url : {"http://github.com/sertay1/switchdeck/releases/download/v1/SwitchDeck.nro",
                            "https://github.com/other/switchdeck/releases/download/v1/SwitchDeck.nro", ""})
        assert(find(changed("browser_download_url", url)).url.empty());
    for (const Json& digest : {Json(nullptr), Json("sha256:abc"), Json("sha256:" + std::string(64, 'g')), Json("md5:" + hash)})
        assert(find(changed("digest", digest)).url.empty());
    for (const Json& size : {Json(0), Json(-5), Json("big"), Json(100 * 1024 * 1024)})
        assert(find(changed("size", size)).url.empty());

    std::string file(0x2000, '\0');
    file.replace(0x10, 4, "NRO0");
    file[0x19] = 0x10; // Code size 0x1000
    write("update.new", file);
    assert(isCompleteNro("update.new", file.size()));
    assert(!isCompleteNro("update.new", file.size() + 1) && !isCompleteNro("missing", 0));
    file[0x1A] = 0x10; // Larger than the file
    write("update.bad", file);
    assert(!isCompleteNro("update.bad", file.size()));
    write("update.bad", std::string(0x2000, 'x'));
    assert(!isCompleteNro("update.bad", 0x2000));

    write("app.nro", "old");
    write("app.nro.old", "left over");
    assert(!replaceFile("app.nro", "missing") && read("app.nro") == "old");
    write("app.nro.new", "new");
    assert(replaceFile("app.nro", "app.nro.new") && read("app.nro") == "new");
    assert(!exists("app.nro.new") && !exists("app.nro.old"));
    assert(!replaceFile("missing", "app.nro") && read("app.nro") == "new");
    for (const char* name : {"app.nro", "update.new", "update.bad"}) std::remove(name);

    assert(sdCardPath("sdmc:/switch/a b.nro") == "sdmc:/switch/a b.nro" && sdCardPath("/switch/a.nro") == "sdmc:/switch/a.nro");
    assert(sdCardPath("").empty() && sdCardPath("a.nro").empty() && sdCardPath("nxlink:/a.nro").empty());
    std::cout << "PASS: update package\n";
}
