#include "home_shortcut.hpp"
#include "nca_builder.hpp"
#include <mutex>
#include <thread>
#ifdef __SWITCH__
#include <switch.h>
#include <mbedtls/rsa.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#endif

static std::thread s_thread;
static std::mutex s_mutex;
static HomeShortcut::Status s_status;

#ifdef __SWITCH__
namespace {
constexpr u64 shortcutId = 0x05A53D7C1E4B0000; // Also in forwarder/forwarder.json.

struct ServiceExit {
    void (*exit)();
    ~ServiceExit() { exit(); }
};

nca::Bytes readFile(const char* path) {
    std::ifstream file(path, std::ios::binary);
    return nca::Bytes(std::istreambuf_iterator<char>(file), {});
}

// The icon and the title information come from the NRO itself.
bool readNroAssets(const std::string& path, nca::Bytes& icon, NacpStruct& nacp) {
    std::ifstream file(path, std::ios::binary);
    NroHeader header{};
    NroAssetHeader assets{};
    file.seekg(sizeof(NroStart));
    file.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (!file || header.magic != NROHEADER_MAGIC) return false;
    file.seekg(header.size);
    file.read(reinterpret_cast<char*>(&assets), sizeof(assets));
    if (!file || assets.magic != NROASSETHEADER_MAGIC || assets.nacp.size != sizeof(nacp) ||
        assets.icon.size == 0 || assets.icon.size > 0x20000) return false;
    icon.resize(assets.icon.size);
    file.seekg(header.size + assets.icon.offset);
    file.read(reinterpret_cast<char*>(icon.data()), icon.size());
    file.seekg(header.size + assets.nacp.offset);
    file.read(reinterpret_cast<char*>(&nacp), sizeof(nacp));
    return static_cast<bool>(file);
}

Result loadHeaderKey(std::array<u8, 32>& key) {
    static constexpr u8 kekSource[16] = {
        0x1F, 0x12, 0x91, 0x3A, 0x4A, 0xCB, 0xF0, 0x0D, 0x4C, 0xDE, 0x3A, 0xF6, 0xD5, 0x23, 0x88, 0x2A};
    static constexpr u8 keySource[32] = {
        0x5A, 0x3E, 0xD8, 0x4F, 0xDE, 0xC0, 0xD8, 0x26, 0x31, 0xF7, 0xE2, 0x5D, 0x19, 0x7B, 0xF5, 0xD0,
        0x1C, 0x9B, 0x7B, 0xFA, 0xF6, 0x28, 0x18, 0x3D, 0x71, 0xF6, 0x4D, 0x73, 0xF1, 0x50, 0xB9, 0xD2};
    // The console derives the key; it is not part of the app.
    Result rc = splCryptoInitialize();
    if (R_FAILED(rc)) return rc;
    const ServiceExit exit{splCryptoExit};
    u8 kek[16];
    rc = splCryptoGenerateAesKek(kekSource, 0, 0, kek);
    for (size_t at = 0; R_SUCCEEDED(rc) && at < key.size(); at += 16)
        rc = splCryptoGenerateAesKey(kek, keySource + at, key.data() + at);
    return rc;
}

int randomBytes(void*, unsigned char* out, size_t size) {
    randomGet(out, size);
    return 0;
}

// The key only links the program to its own access control data, so a new one is made every time.
struct SigningKey {
    mbedtls_rsa_context rsa;
    std::array<uint8_t, 256> modulus{};
    bool ready = false;

    SigningKey() {
        mbedtls_rsa_init(&rsa, MBEDTLS_RSA_PKCS_V21, MBEDTLS_MD_SHA256);
        ready = mbedtls_rsa_gen_key(&rsa, randomBytes, nullptr, 2048, 65537) == 0 &&
            mbedtls_rsa_export_raw(&rsa, modulus.data(), modulus.size(), nullptr, 0, nullptr, 0,
                                   nullptr, 0, nullptr, 0) == 0;
    }
    ~SigningKey() { mbedtls_rsa_free(&rsa); }
    SigningKey(const SigningKey&) = delete;
    SigningKey& operator=(const SigningKey&) = delete;

    bool sign(const nca::Hash& hash, uint8_t* signature) {
        return mbedtls_rsa_rsassa_pss_sign(&rsa, randomBytes, nullptr, MBEDTLS_RSA_PRIVATE, MBEDTLS_MD_SHA256,
                                           hash.size(), hash.data(), signature) == 0;
    }
};

struct Package {
    nca::Content program, control, meta;
};

void prepareNacp(NacpStruct& nacp) {
    nacp.startup_user_account = 0; // Do not ask for a user.
    nacp.supported_language_flag = 1; // One icon (American English) serves every language.
    nacp.screenshot = 0;
    nacp.video_capture = 0;
    nacp.save_data_owner_id = 0;
    nacp.user_account_save_data_size = 0;
    nacp.user_account_save_data_journal_size = 0;
    nacp.device_save_data_size = 0;
    nacp.device_save_data_journal_size = 0;
    nacp.presence_group_id = shortcutId;
    nacp.add_on_content_base_id = shortcutId + 0x1000;
    std::fill(std::begin(nacp.local_communication_id), std::end(nacp.local_communication_id), shortcutId);
}

Result buildPackage(const std::string& nroPath, Package& out) {
    constexpr Result failed = MAKERESULT(Module_Libnx, LibnxError_BadInput);
    nca::Bytes icon;
    auto nacp = std::make_unique<NacpStruct>();
    auto loader = readFile("romfs:/forwarder/main");
    auto npdm = readFile("romfs:/forwarder/main.npdm");
    if (loader.empty() || !readNroAssets(nroPath, icon, *nacp)) return failed;
    prepareNacp(*nacp);

    std::array<u8, 32> headerKey{};
    const Result rc = loadHeaderKey(headerKey);
    if (R_FAILED(rc)) return rc;
    SigningKey key;
    if (!key.ready || !nca::setNpdmPublicKey(npdm, key.modulus)) return failed;

    nca::Crypto crypto;
    crypto.sha256 = [](const uint8_t* data, size_t size) {
        nca::Hash hash;
        sha256CalculateHash(hash.data(), data, size);
        return hash;
    };
    crypto.sign = [&key](const nca::Hash& hash, uint8_t* signature) { return key.sign(hash, signature); };
    crypto.encryptHeader = [&headerKey](uint8_t* header) {
        Aes128XtsContext context;
        aes128XtsContextCreate(&context, headerKey.data(), headerKey.data() + 16, true);
        for (u64 sector = 0; sector < 6; ++sector) {
            aes128XtsContextResetSector(&context, sector, true);
            if (aes128XtsEncrypt(&context, header + sector * 0x200, header + sector * 0x200, 0x200) != 0x200) return false;
        }
        return true;
    };

    const auto* nacpBytes = reinterpret_cast<const uint8_t*>(nacp.get());
    out.program = nca::buildContent(nca::ContentType::Program, shortcutId,
        nca::buildPartition({{"main", std::move(loader)}, {"main.npdm", std::move(npdm)}}), 0x10000,
        nca::buildRomFs({{"path", nca::Bytes(nroPath.begin(), nroPath.end())}}), true, crypto);
    out.control = nca::buildContent(nca::ContentType::Control, shortcutId, {}, 0,
        nca::buildRomFs({{"control.nacp", nca::Bytes(nacpBytes, nacpBytes + sizeof(NacpStruct))},
                         {"icon_AmericanEnglish.dat", std::move(icon)}}), false, crypto);
    char metaName[48];
    std::snprintf(metaName, sizeof(metaName), "Application_%016lx.cnmt", shortcutId);
    out.meta = nca::buildContent(nca::ContentType::Meta, shortcutId,
        nca::buildPartition({{metaName, nca::buildApplicationMeta(shortcutId, out.program, out.control)}}), 0x1000,
        {}, false, crypto);
    return out.program.data.empty() || out.control.data.empty() || out.meta.data.empty() ? failed : 0;
}

NcmContentId contentId(const nca::Content& content) {
    NcmContentId id;
    std::copy_n(content.hash.begin(), sizeof(id.c), id.c);
    return id;
}

Result storeContent(NcmContentStorage& storage, const nca::Content& content) {
    const auto id = contentId(content);
    NcmPlaceHolderId placeholder;
    Result rc = ncmContentStorageGeneratePlaceHolderId(&storage, &placeholder);
    if (R_FAILED(rc)) return rc;
    rc = ncmContentStorageCreatePlaceHolder(&storage, &id, &placeholder, content.data.size());
    if (R_FAILED(rc)) return rc;
    for (size_t at = 0; R_SUCCEEDED(rc) && at < content.data.size(); at += 0x40000)
        rc = ncmContentStorageWritePlaceHolder(&storage, &placeholder, at, content.data.data() + at,
                                               std::min<size_t>(0x40000, content.data.size() - at));
    if (R_SUCCEEDED(rc)) rc = ncmContentStorageRegister(&storage, &id, &placeholder);
    if (R_FAILED(rc)) ncmContentStorageDeletePlaceHolder(&storage, &placeholder);
    return rc;
}

NcmContentMetaKey metaKey() {
    NcmContentMetaKey key{};
    key.id = shortcutId;
    key.type = NcmContentMetaType_Application;
    return key;
}

// Lists the stored files, so the system can find them.
Result registerContents(NcmContentMetaDatabase& database, const Package& package) {
    struct {
        NcmContentMetaHeader header;
        NcmApplicationMetaExtendedHeader extended;
        NcmContentInfo contents[3];
    } record{};
    static_assert(sizeof(record) == 8 + 16 + 3 * 24);
    record.header.extended_header_size = sizeof(record.extended);
    record.header.content_count = 3;
    record.extended.patch_id = shortcutId + 0x1000;
    const std::pair<const nca::Content*, NcmContentType> contents[] = {
        {&package.meta, NcmContentType_Meta},
        {&package.program, NcmContentType_Program},
        {&package.control, NcmContentType_Control},
    };
    for (size_t i = 0; i < 3; ++i) {
        record.contents[i].content_id = contentId(*contents[i].first);
        ncmU64ToContentInfoSize(contents[i].first->data.size(), &record.contents[i]);
        record.contents[i].content_type = contents[i].second;
    }
    const auto key = metaKey();
    const Result rc = ncmContentMetaDatabaseSet(&database, &key, &record, sizeof(record));
    return R_SUCCEEDED(rc) ? ncmContentMetaDatabaseCommit(&database) : rc;
}

// Makes the title visible in the HOME Menu.
Result pushApplicationRecord(NcmStorageId storageId) {
    struct {
        NcmContentMetaKey key;
        u8 storageId;
        u8 padding[7];
    } content{metaKey(), static_cast<u8>(storageId), {}};
    struct {
        u8 event;
        u8 padding[7];
        u64 applicationId;
    } input{3 /* Installed */, {}, shortcutId};

    Service manager;
    const bool separate = hosversionAtLeast(3, 0, 0);
    if (separate) {
        const Result rc = nsGetApplicationManagerInterface(&manager);
        if (R_FAILED(rc)) return rc;
    } else {
        manager = *nsGetServiceSession_ApplicationManagerInterface();
    }
    const Result rc = serviceDispatchIn(&manager, 16, input, // PushApplicationRecord
        .buffer_attrs = { SfBufferAttr_HipcMapAlias | SfBufferAttr_In },
        .buffers = { { &content, sizeof(content) } },
    );
    if (separate) serviceClose(&manager);
    return rc;
}

Result installPackage(const Package& package, NcmStorageId storageId) {
    NcmContentStorage storage;
    Result rc = ncmOpenContentStorage(&storage, storageId);
    if (R_FAILED(rc)) return rc;
    NcmContentMetaDatabase database;
    rc = ncmOpenContentMetaDatabase(&database, storageId);
    if (R_SUCCEEDED(rc)) {
        // Fails when there is no earlier shortcut.
        nsDeleteApplicationCompletely(shortcutId);
        const nca::Content* const contents[] = {&package.program, &package.control, &package.meta};
        size_t stored = 0;
        while (stored < 3 && R_SUCCEEDED(rc = storeContent(storage, *contents[stored]))) ++stored;
        if (R_SUCCEEDED(rc)) rc = registerContents(database, package);
        if (R_SUCCEEDED(rc)) rc = pushApplicationRecord(storageId);
        if (R_FAILED(rc)) {
            const auto key = metaKey();
            if (R_SUCCEEDED(ncmContentMetaDatabaseRemove(&database, &key))) ncmContentMetaDatabaseCommit(&database);
            for (size_t i = 0; i < stored; ++i) {
                const auto id = contentId(*contents[i]);
                ncmContentStorageDelete(&storage, &id);
            }
        }
        ncmContentMetaDatabaseClose(&database);
    }
    ncmContentStorageClose(&storage);
    return rc;
}

Result install(const std::string& nroPath) {
    Result rc = ncmInitialize();
    if (R_FAILED(rc)) return rc;
    const ServiceExit ncm{ncmExit};
    rc = nsInitialize();
    if (R_FAILED(rc)) return rc;
    const ServiceExit ns{nsExit};
    auto package = std::make_unique<Package>();
    rc = buildPackage(nroPath, *package);
    return R_SUCCEEDED(rc) ? installPackage(*package, NcmStorageId_SdCard) : rc;
}

bool runningFromShortcut() {
    u64 programId = 0;
    return R_SUCCEEDED(svcGetInfo(&programId, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0)) && programId == shortcutId;
}

HomeShortcut::Status installAndDescribe(const std::string& nroPath) {
    using State = HomeShortcut::State;
    try {
        const Result rc = install(nroPath);
        if (R_SUCCEEDED(rc)) return {State::Added, {}};
        char code[16];
        std::snprintf(code, sizeof(code), "%04u-%04u", 2000 + R_MODULE(rc), R_DESCRIPTION(rc));
        return {State::Failed, code};
    } catch (...) {
        return {State::Failed, {}};
    }
}
}
#endif

void HomeShortcut::requestInstall(const std::string& nroPath) {
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (s_status.state == State::Working) return;
        s_status = {State::Working, {}};
    }
    cleanup(); // The previous attempt has finished.

    Status problem;
#ifdef __SWITCH__
    const std::string path = !nroPath.empty() && nroPath.front() == '/' ? "sdmc:" + nroPath : nroPath;
    if (runningFromShortcut()) {
        problem.state = State::RunningFromShortcut;
    } else if (path.compare(0, 6, "sdmc:/") != 0 || path.size() >= 512) {
        problem.state = State::NotOnSdCard;
    } else {
        s_thread = std::thread([path]() {
            const auto result = installAndDescribe(path);
            std::lock_guard<std::mutex> lock(s_mutex);
            s_status = result;
        });
        return;
    }
#else
    (void)nroPath;
    problem.state = State::Failed;
#endif
    std::lock_guard<std::mutex> lock(s_mutex);
    s_status = problem;
}

HomeShortcut::Status HomeShortcut::status() {
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_status;
}

void HomeShortcut::cleanup() {
    if (s_thread.joinable()) s_thread.join();
}
