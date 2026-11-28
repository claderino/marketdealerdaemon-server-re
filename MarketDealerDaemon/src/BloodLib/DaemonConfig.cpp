// BloodLib - load and print market_dealerd.config.xml.
#include "BloodLib.h"
#include "Daemon.h"
#include <stdio.h>
#include <stddef.h>

SOURCE_FILE("DaemonConfig.cpp");

namespace blood {

static_assert(sizeof(DaemonConfigData) == 0x58, "packed config size");
static_assert(offsetof(DaemonConfigData, rootPath) == 0x00, "packed config offset");
static_assert(offsetof(DaemonConfigData, logPath) == 0x08, "packed config offset");
static_assert(offsetof(DaemonConfigData, dataPath) == 0x10, "packed config offset");
static_assert(offsetof(DaemonConfigData, certFile) == 0x18, "packed config offset");
static_assert(offsetof(DaemonConfigData, workerThread) == 0x20, "packed config offset");
static_assert(offsetof(DaemonConfigData, maxAgentSessionCount) == 0x24, "packed config offset");
static_assert(offsetof(DaemonConfigData, dumpType) == 0x28, "packed config offset");
static_assert(offsetof(DaemonConfigData, timeoutCheckInterval) == 0x2c, "packed config offset");
static_assert(offsetof(DaemonConfigData, deliveryCheckInterval) == 0x30, "packed config offset");
static_assert(offsetof(DaemonConfigData, agentListenPort) == 0x34, "packed config offset");
static_assert(offsetof(DaemonConfigData, managerListenPort) == 0x38, "packed config offset");
static_assert(offsetof(DaemonConfigData, serviceWorldId) == 0x3c, "packed config offset");
static_assert(offsetof(DaemonConfigData, ruleResetTime) == 0x40, "packed config offset");
static_assert(offsetof(DaemonConfigData, concurrentSaleCount) == 0x44, "packed config offset");
static_assert(offsetof(DaemonConfigData, accumulatedSaleCount) == 0x48, "packed config offset");
static_assert(offsetof(DaemonConfigData, concurrentBidCount) == 0x4c, "packed config offset");
static_assert(offsetof(DaemonConfigData, bidPriceUnitRatio) == 0x50, "packed config offset");
static_assert(offsetof(DaemonConfigData, searchPageSize) == 0x54, "packed config offset");

namespace {
const wchar_t* const kConfigTag = L"marketdealerd config";
const wchar_t* const kConfigFile = L"market_dealerd.config.xml";
const wchar_t* const kConfigModule = L"market_dealerd";

void* ConfigAlloc(size_t bytes) { return malloc(bytes); }
bool IsXmlFile(const wchar_t* path) {
    if (!path) return false;
    size_t n = wcslen(path);
    return n >= 4 && _wcsicmp(path + n - 4, L".xml") == 0;
}
}

DaemonConfig::DaemonConfig() : buffer_(NULL), data_(NULL) {}
DaemonConfig::~DaemonConfig() { free(buffer_); buffer_ = NULL; data_ = NULL; }

bool DaemonConfig::Load(const wchar_t* configPathOrFile, XmlReaderApi* xml) {
    wchar_t file[MAX_PATH];
    if (!configPathOrFile || !configPathOrFile[0]) {
        wcscpy_s(file, MAX_PATH, kConfigFile);
    } else if (IsXmlFile(configPathOrFile)) {
        wcscpy_s(file, MAX_PATH, configPathOrFile);
    } else {
        swprintf_s(file, MAX_PATH, L"%s\\%s", configPathOrFile, kConfigFile);
    }

    XmlReaderApi local;
    memset(&local, 0, sizeof(local));
    if (!xml || !xml->IsOpen()) {
        if (!XmlReader_Open(&local)) {
            LOG0(0, 0x26, L"[%s], cannot load xml reader library, file: %s",
                 kConfigTag, L"DaemonConfig::Load", (DWORD)ERROR_MOD_NOT_FOUND, file);
            Sleep(5000);
            return false;
        }
        xml = &local;
    }
    const wchar_t* loaded = L"";
    if (!XmlReader_CheckVersion(*xml, &loaded)) {
        LOG(0, 0x2a, L"[%s], xml reader check version failed, file: %s, required: %s, loaded: %s, platform binary:%d",
            kConfigTag, L"DaemonConfig::Load", L"XmlReader_sv64.dll", kXmlReaderRequiredVersion,
            loaded, 0);
        Sleep(5000);
        if (local.IsOpen()) XmlReader_Close(&local);
        return false;
    }
    IXmlReader* reader = xml->CreateXmlReader();
    if (!reader) {
        LOG0(0, 0x30, L"[%s], cannot load xml reader library, file: %s",
             kConfigTag, L"DaemonConfig::Load", (DWORD)ERROR_NOT_ENOUGH_MEMORY, file);
        if (local.IsOpen()) XmlReader_Close(&local);
        return false;
    }
    if (!reader->Init(NULL, NULL, 0)) {
        LOG0(0, 0x33, L"[%s], xml reader library initialize failed.",
             kConfigTag, L"DaemonConfig::Load", (DWORD)ERROR_INVALID_PARAMETER);
        xml->DestroyXmlReader(reader);
        if (local.IsOpen()) XmlReader_Close(&local);
        return false;
    }
    IXmlConfigReader* cfg = xml->CreateXmlConfigReader(reader);
    if (!cfg) {
        LOG0(0, 0x3a, L"[%s], cannot create xml config, file: %s",
             kConfigTag, L"DaemonConfig::Load", (DWORD)ERROR_NOT_ENOUGH_MEMORY, file);
        xml->DestroyXmlReader(reader);
        if (local.IsOpen()) XmlReader_Close(&local);
        return false;
    }
    if (!cfg->SetDefinitions(kDaemonConfigDefs, kDaemonConfigDefCount, ConfigAlloc, kDaemonConfigSize)) {
        const wchar_t* err = cfg->GetError();
        LOG(0, 0x40, L"[%s], xml config library initialize failed, file: %s, error: %s",
            kConfigTag, L"DaemonConfig::Load", file, err ? err : L"");
        xml->DestroyXmlConfigReader(cfg);
        xml->DestroyXmlReader(reader);
        if (local.IsOpen()) XmlReader_Close(&local);
        Sleep(5000);
        return false;
    }
    void* packed = cfg->LoadConfig(file, kConfigModule, 0);
    if (!packed) {
        const wchar_t* err = cfg->GetError();
        LOG(0, 0x49, L"[%s], cannot load config, file: %s, error: %s",
            kConfigTag, L"DaemonConfig::Load", file, err ? err : L"");
        xml->DestroyXmlConfigReader(cfg);
        xml->DestroyXmlReader(reader);
        if (local.IsOpen()) XmlReader_Close(&local);
        Sleep(5000);
        return false;
    }

    free(buffer_);
    buffer_ = packed;
    data_ = (DaemonConfigData*)packed;
    CrashHandler_Init(LogPath() ? LogPath() : L".\\log\\", DumpType());
    xml->DestroyXmlConfigReader(cfg);
    xml->DestroyXmlReader(reader);
    if (local.IsOpen()) XmlReader_Close(&local);
    return true;
}

void DaemonConfig::PrintAll() {
    if (!data_) return;
    const char* base = (const char*)data_;
    for (int i = 0; i < kDaemonConfigDefCount; ++i) {
        const XmlConfigDef& def = kDaemonConfigDefs[i];
        if (def.offset < 0) {
            // original DaemonConfig.cpp line 0x84: section header
            LOG(1, 0x84, L"[%s], ==== %s ====", kConfigTag,
                def.description ? def.description : L"");
            continue;
        }
        const void* value = base + def.offset;
        switch (def.type) {
        case 1: // int32
            LOG(1, 0x8d, L"[%s], %s : %d", kConfigTag, def.name, *(const int*)value);
            break;
        case 2: // derived / wide integer
            LOG(1, 0x8e, L"[%s], %s : %I64d", kConfigTag, def.name, *(const i64*)value);
            break;
        case 3: // float
            LOG(1, 0x8f, L"[%s], %s : %f", kConfigTag, def.name, *(const double*)value);
            break;
        case 4: // byte
            LOG(1, 0x90, L"[%s], %s : %s", kConfigTag, def.name,
                *(const wchar_t* const*)value);
            break;
        case 5: // u64
            LOG(1, 0x94, L"[%s], %s : %I64d", kConfigTag, def.name, *(const u64*)value);
            break;
        case 6:
        case 7: // path string
            LOG(1, 0x9c, L"[%s], %s : %s", kConfigTag, def.name,
                *(const wchar_t* const*)value);
            break;
        case 8: // file path; the original prints "N/A" for an empty value
            {
                const wchar_t* text = *(const wchar_t* const*)value;
                LOG(1, 0xa4, L"[%s], %s : %s", kConfigTag, def.name,
                    (text && text[0]) ? text : L"N/A");
            }
            break;
        default:
            break;
        }
    }
}

const wchar_t* DaemonConfig::RootPath() const { return data_ ? data_->rootPath : NULL; }
const wchar_t* DaemonConfig::LogPath() const { return data_ ? data_->logPath : NULL; }
const wchar_t* DaemonConfig::DataPath() const { return data_ ? data_->dataPath : NULL; }
const wchar_t* DaemonConfig::CertFile() const { return data_ ? data_->certFile : NULL; }
int DaemonConfig::WorkerThread() const { return data_ ? data_->workerThread : 0; }
int DaemonConfig::MaxAgentSessionCount() const { return data_ ? data_->maxAgentSessionCount : 0; }
int DaemonConfig::DumpType() const { return data_ ? data_->dumpType : 0; }
int DaemonConfig::TimeoutCheckInterval() const { return data_ ? data_->timeoutCheckInterval : 0; }
int DaemonConfig::DeliveryCheckInterval() const { return data_ ? data_->deliveryCheckInterval : 0; }
int DaemonConfig::AgentListenPort() const { return data_ ? data_->agentListenPort : 0; }
int DaemonConfig::ManagerListenPort() const { return data_ ? data_->managerListenPort : 0; }
int DaemonConfig::ServiceWorldId() const { return data_ ? data_->serviceWorldId : 0; }
int DaemonConfig::RuleResetTime() const { return data_ ? data_->ruleResetTime : 0; }
int DaemonConfig::ConcurrentSaleCount() const { return data_ ? data_->concurrentSaleCount : 0; }
int DaemonConfig::AccumulatedSaleCount() const { return data_ ? data_->accumulatedSaleCount : 0; }
int DaemonConfig::ConcurrentBidCount() const { return data_ ? data_->concurrentBidCount : 0; }
int DaemonConfig::BidPriceUnitRatio() const { return data_ ? data_->bidPriceUnitRatio : 0; }
int DaemonConfig::SearchPageSize() const { return data_ ? data_->searchPageSize : 0; }

const wchar_t* DaemonConfig::ConfigPath() const { return RootPath(); }
const wchar_t* DaemonConfig::TransactionLogPath() const { return LogPath(); }
int DaemonConfig::ListenPort() const { return AgentListenPort(); }
int DaemonConfig::ManagePort() const { return ManagerListenPort(); }
int DaemonConfig::MaxSearchCount() const { return SearchPageSize(); }

} // namespace blood
