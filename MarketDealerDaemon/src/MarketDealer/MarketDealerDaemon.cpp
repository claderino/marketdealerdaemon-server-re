// Blade&Soul Market Dealer Daemon - application entry point and life cycle.
// Original: MarketDealerDaemon.cpp (MarketDealerDaemon service 0.0.210.358).
// All log records below keep the original source file name, line numbers, tags and
// function names so they can be compared with the production log line by line.
#include "../BloodLib/Daemon.h"
#include "../BloodLib/Db.h"
#include "../BloodLib/Log.h"
#include "../BloodLib/Network.h"
#include "../BloodLib/XmlReader.h"
#include "Channels.h"
#include "DealerState.h"
#include "MarketDB.h"

#include <stdio.h>

SOURCE_FILE("MarketDealerDaemon.cpp");

namespace market {

using blood::u16;
using blood::u32;
using blood::u64;
using blood::i64;

namespace {
// The daemon's own records use the short tag "market dealerd" (see the production log);
// framework (Daemon.cpp) records use GetLogTag() == "market_dealerd".
const wchar_t* const kTag = L"market dealerd";
const wchar_t* const kFuncFailed = L"MarketDealerDaemon::FailedEventObjectHandler";
const wchar_t* const kFuncInitLog = L"MarketDealerDaemon::initLog";
const wchar_t* const kFuncInitialize = L"MarketDealerDaemon::initialize";
const wchar_t* const kFuncInitNetwork = L"MarketDealerDaemon::initNetwork";
const wchar_t* const kFuncInitChannelManager = L"MarketDealerDaemon::initChannelManager";
const wchar_t* const kFuncInitContextManager = L"MarketDealerDaemon::initContextManager";
const wchar_t* const kFuncInitDataManager = L"MarketDealerDaemon::initDataManager";
const wchar_t* const kFuncLoadAllDataFromDB = L"MarketDealerDaemon::loadAllDataFromDB";
const wchar_t* const kFuncOpenListenPort = L"MarketDealerDaemon::openListenPort";
const wchar_t* const kFuncStartTimer = L"MarketDealerDaemon::startTimer";
const wchar_t* const kFuncOnStart = L"MarketDealerDaemon::onStart";
const wchar_t* const kFuncShutdown = L"MarketDealerDaemon::shutdown";
const wchar_t* const kFuncCooldown = L"MarketDealerDaemon::cooldown";
}

class MarketDealerDaemon : public blood::Daemon {
public:
    MarketDealerDaemon();
    ~MarketDealerDaemon() override;

    const wchar_t* GetServiceName() override { return L"BnS market dealer daemon"; }
    const wchar_t* GetLogTag() override { return L"market_dealerd"; }
    const wchar_t* GetName() override { return L"Blade&Soul Market Dealer Daemon"; }
    const wchar_t* GetDescription() override { return L"Blade&Soul Market Dealer Daemon"; }
    int GetTimerInterval() override { return 1000; }
    int GetTimerMaxTime() override { return 30; }
    int GetWorkerThreadCount() override {
        return GetConfig() ? GetConfig()->WorkerThread() : 0;
    }

    bool initLog() override;
    bool initialize() override;
    bool initNetwork() override;
    bool onStart() override;
    void shutdown() override;
    bool reload(const wchar_t* /*what*/, int /*kind*/) override { return true; }
    bool cooldown() override;
    void setStatus(int status) override;

    static bool FailedEventObjectHandler(blood::EventObject* obj, OVERLAPPED* ov);

private:
    bool initContextManager();
    bool initDataManager();
    bool loadAllDataFromDB();
    bool openListenPort();
    bool startTimer();
    bool validConfig() const;

    blood::XmlReaderApi xmlApi_;
    blood::LogFile* logFile_;
    AgentChannelMgr* agentManager_;
    ManagerChannelMgr* managerManager_;
};

MarketDealerDaemon::MarketDealerDaemon()
    : logFile_(NULL), agentManager_(NULL), managerManager_(NULL) {
    memset(&xmlApi_, 0, sizeof(xmlApi_));
    // The reconstructed image has no version resource; the original's resource reports
    // exactly this version (Daemon.cpp lines 483/484/530 and --version).
    wcscpy_s(version_, 32, L"0.0.210.358");
}

MarketDealerDaemon::~MarketDealerDaemon() { shutdown(); }

void MarketDealerDaemon::setStatus(int status) {
    blood::Console* console = GetConsole();
    if (console) console->SetState(status);
}

bool MarketDealerDaemon::FailedEventObjectHandler(blood::EventObject* obj, OVERLAPPED* ov) {
    if (!obj) {
        blood::LogWrite(0, kSourceFile, 0x6f,
            L"== CRASH == [%s], %s; invalid parameter, eventObject:0x%p",
            kTag, kFuncFailed, (void*)obj);
        blood::Assert_FailW(kSourceFile, 0x6f,
            L"== CRASH == [%s], %s; invalid parameter, eventObject:0x%p",
            kTag, kFuncFailed, (void*)obj);
        blood::Assert_FailA(kSourceFile, 0x6f,
            L"== CRASH == [%s], %s; invalid parameter, eventObject:0x%p",
            kTag, kFuncFailed, (void*)obj);
        return false;
    }
    const u32 id = obj->EventClass();
    if (id != 3 && id != 5) {
        obj->OnFailedEvent(ov);
        LOG(0, 0x7a, L"[%s], %s; unknown event object id, id:%u, object:0x%p",
            kTag, kFuncFailed, id, (void*)obj);
    }
    return false;
}

// Original MarketDealerDaemon.cpp lines 0x82 .. 0xb7.
bool MarketDealerDaemon::validConfig() const {
    const blood::DaemonConfig* c = GetConfig();
    if (!c) return false;
    return c->WorkerThread() >= 0 &&
           c->MaxAgentSessionCount() >= 0 &&
           c->TimeoutCheckInterval() > 0 &&
           c->DeliveryCheckInterval() > 0 &&
           c->ServiceWorldId() > 0 &&
           c->RuleResetTime() >= 0 && c->RuleResetTime() < 0x18 &&
           c->ConcurrentSaleCount() > 0 &&
           c->AccumulatedSaleCount() > 0 &&
           c->ConcurrentBidCount() > 0 &&
           c->BidPriceUnitRatio() > 0 &&
           c->SearchPageSize() > 0;
}

bool MarketDealerDaemon::initLog() {
    if (GetConfig()) {
        CRASH(0x82, L"== CRASH == [%s], %s; config is already initialized, config:0x%p",
              kTag, kFuncInitLog, (void*)GetConfig());
        return false;
    }
    memset(&xmlApi_, 0, sizeof(xmlApi_));
    if (!blood::XmlReader_Open(&xmlApi_)) {
        LOG(0, 0x88, L"[%s], %s; failed to load config, config:0x%p",
            kTag, kFuncInitLog, (void*)NULL);
        return false;
    }
    blood::DaemonConfig* config = new blood::DaemonConfig();
    if (!config->Load(ConfigPath(), &xmlApi_)) {
        LOG(0, 0x88, L"[%s], %s; failed to load config, config:0x%p",
            kTag, kFuncInitLog, (void*)config);
        delete config;
        blood::XmlReader_Close(&xmlApi_);
        return false;
    }
    SetConfig(config);

    // The original validates the dump type here (0 = none, 1 = minimal, 2 = full).
    const int dumpType = config->DumpType();
    if (dumpType < 0 || (dumpType > 1 && dumpType != 2)) {
        blood::XmlReader_Close(&xmlApi_);
        return false;
    }
    if (config->RootPath() && config->RootPath()[0]) SetCurrentDirectoryW(config->RootPath());

    logFile_ = new blood::LogFile(GetLogTag(),
        config->LogPath() ? config->LogPath() : L".\\log\\", StartTime(), GetCurrentProcessId());
    blood::Log* log = GetLog();
    blood::LogMedia* consoleMedia = dynamic_cast<blood::LogMedia*>(GetConsole());
    if (!log || !consoleMedia || !log->AddMedia(consoleMedia)) {
        LOG(0, 0xae, L"[%s], %s; failed to initialize console media", kTag, kFuncInitLog);
        return false;
    }
    if (!log->AddMedia(logFile_)) {
        LOG(0, 0xb2, L"[%s], %s; failed to initialize log file media", kTag, kFuncInitLog);
        return false;
    }
    if (!validConfig()) {
        LOG(0, 0xb7, L"[%s], %s; invalid configuration", kTag, kFuncInitLog);
        return false;
    }
    return true;
}

// Original MarketDealerDaemon.cpp lines 0xbd .. 0xe1.
bool MarketDealerDaemon::initialize() {
    blood::DaemonConfig* config = GetConfig();
    const wchar_t* certFile = config ? config->CertFile() : NULL;
    int error = 0;
    FILE* file = NULL;
    char raw[1001];
    wchar_t connectionString[1001];
    raw[0] = 0;
    connectionString[0] = 0;
    if (!config || !certFile || !certFile[0]) {
        error = 2;
    } else if (_wfopen_s(&file, certFile, L"rb") != 0 || !file) {
        error = 3;
    } else {
        size_t count = fread(raw, 1, 1000, file);
        fclose(file);
        raw[count] = 0;
        int converted = MultiByteToWideChar(CP_ACP, 0, raw, (int)count, connectionString, 1000);
        connectionString[converted > 0 ? converted : 0] = 0;
    }
    if (error != 0) {
        LOG(0, 0xcd, L"[%s], %s; cannot execute, error:%d", kTag, kFuncInitialize, error);
        return false;
    }

    // The original's DaemonConfig::PrintAll writes to the console media only; its records
    // are not present in the daemon's log file (verified against the production log), so
    // calling it here would add 23 lines that the original never writes to the log.
    SecureZeroMemory(raw, sizeof(raw));

    const bool ok = blood::Db::Init(connectionString);
    SecureZeroMemory(connectionString, sizeof(connectionString));
    if (!ok) {
        LOG(0, 0xdd, L"[%s], %s; failed to initialize db, dbId:%d", kTag, kFuncInitialize, 1);
        return false;
    }
    LOG(3, 0xe1, L"[%s], %s; daemon initialization success", kTag, kFuncInitialize);
    return true;
}

// Original MarketDealerDaemon.cpp lines 0xe4 .. 0x107.
bool MarketDealerDaemon::initNetwork() {
    blood::DaemonConfig* config = GetConfig();
    blood::Network* network = blood::Network::Instance();
    if (!config || !network ||
        !network->Initialize(static_cast<u32>(config->WorkerThread()))) {
        LOG(0, 0xe9, L"[%s], %s; failed to initialize network", kTag, kFuncInitNetwork);
        return false;
    }
    network->SetFailedEventHandler(&MarketDealerDaemon::FailedEventObjectHandler);
    agentManager_ = TheAgentChannelMgr();
    if (!agentManager_) {
        LOG(0, 0x12c, L"[%s], %s; failed to initialize agent channel manager",
            kTag, kFuncInitChannelManager);
        return false;
    }
    managerManager_ = TheManagerChannelMgr();

    const u16 agentPort = static_cast<u16>(config->AgentListenPort());
    if (!network->OpenPort(1, agentPort, 2, agentManager_,
                           static_cast<u32>(config->MaxAgentSessionCount()))) {
        LOG(0, 0xf8, L"[%s], %s; failed to open agent port, portId:%u, portNumber:%u",
            kTag, kFuncInitNetwork, 1u, (u32)agentPort);
        return false;
    }
    const u16 managerPort = static_cast<u16>(config->ManagerListenPort());
    if (!network->OpenPort(2, managerPort, 2, managerManager_, 0)) {
        LOG(0, 0x102, L"[%s], %s; failed to open manager port, portId:%u, portNumber:%u",
            kTag, kFuncInitNetwork, 2u, (u32)managerPort);
        return false;
    }
    LOG(3, 0x107, L"[%s], %s; network initialization success", kTag, kFuncInitNetwork);
    return true;
}

// The original keeps three in-memory context managers (sale / saletime / delivery).
// The reconstruction aggregates them in DealerState::Instance().
bool MarketDealerDaemon::initContextManager() {
    if (!DealerState::Instance()) {
        LOG(0, 0x148, L"[%s], %s; failed to initialize delivery context manager",
            kTag, kFuncInitContextManager);
        return false;
    }
    return true;
}

// Original MarketDealerDaemon.cpp lines 0x151 .. 0x15d.
bool MarketDealerDaemon::initDataManager() {
    if (!TaxRateDataInit()) {
        LOG(0, 0x153, L"[%s], %s; failed to initialize tax rate data manager",
            kTag, kFuncInitDataManager);
        return false;
    }
    DealerState* state = DealerState::Instance();
    if (state->saleTaxTable.empty()) {
        LOG(0, 0x159, L"[%s], %s; failed to set sale income tax rate table",
            kTag, kFuncInitDataManager);
        return false;
    }
    if (state->grossTaxTable.empty()) {
        LOG(0, 0x15d, L"[%s], %s; failed to set gross income tax rate table",
            kTag, kFuncInitDataManager);
        return false;
    }
    return true;
}

// Original MarketDealerDaemon.cpp lines 0x16e .. 0x1a2 (production log lines
// 369/380/391/402/413/418).
bool MarketDealerDaemon::loadAllDataFromDB() {
    const u64 started = blood::DaemonMillis();
    if (!DealerState::Instance()) return false;

    DealerState* state = DealerState::Instance();
    int resetCount = 0;
    if (!MarketDB::ResetUncompletedDeliveryStatus(&resetCount)) {
        LOG(0, 0x16e,
            L"[%s], %s; failed to reset uncompleted delivery status, dbRetValue:%d",
            kTag, kFuncLoadAllDataFromDB, -1);
        return false;
    }
    LOG(1, 0x171, L"[%s], %s; finished to reset uncompleted delivery status, resetCount:%d",
        kTag, kFuncLoadAllDataFromDB, resetCount);

    state->sales.clear();
    if (!MarketDB::LoadSaleList(&state->sales)) {
        LOG(0, 0x179, L"[%s], %s; failed to load sale list, dbRetValue:%d",
            kTag, kFuncLoadAllDataFromDB, -1);
        return false;
    }
    LOG(1, 0x17c, L"[%s], %s; finished to load sale list, sale-count:%d",
        kTag, kFuncLoadAllDataFromDB, (int)state->sales.size());

    state->bids.clear();
    if (!MarketDB::LoadBidList(&state->bids)) {
        LOG(0, 0x184, L"[%s], %s; failed to load bid list, dbRetValue:%d",
            kTag, kFuncLoadAllDataFromDB, -1);
        return false;
    }
    LOG(1, 0x187, L"[%s], %s; finished to load bid list", kTag, kFuncLoadAllDataFromDB);

    state->purchases.clear();
    if (!MarketDB::LoadPurchaseList(&state->purchases)) {
        LOG(0, 399, L"[%s], %s; failed to load purchase list, dbRetValue:%d",
            kTag, kFuncLoadAllDataFromDB, -1);
        return false;
    }
    LOG(1, 0x192, L"[%s], %s; finished to load purchase list", kTag, kFuncLoadAllDataFromDB);

    state->deliveries.clear();
    if (!MarketDB::LoadDeliveryList(&state->deliveries)) {
        LOG(0, 0x19a, L"[%s], %s; failed to load delivery list, dbRetValue:%d",
            kTag, kFuncLoadAllDataFromDB, -1);
        return false;
    }
    LOG(1, 0x19d, L"[%s], %s; finished to load delivery list, delivery-count:%d",
        kTag, kFuncLoadAllDataFromDB, (int)state->deliveries.size());

    state->Index();
    LOG(3, 0x1a2, L"[%s], %s; database loading time:%I64dsec",
        kTag, kFuncLoadAllDataFromDB, (i64)((blood::DaemonMillis() - started) / 1000));
    return true;
}

// Original MarketDealerDaemon.cpp lines 0x1aa .. 0x1b3 (log lines 429/435).
bool MarketDealerDaemon::openListenPort() {
    blood::Network* network = blood::Network::Instance();
    blood::DaemonConfig* config = GetConfig();
    if (!network || !config) return false;
    const u32 agentPort = (u32)config->AgentListenPort();
    if (!network->StartPort(1)) {
        LOG(0, 0x1aa, L"[%s], %s; failed to open agent port, portId:%u, portNumber:%u",
            kTag, kFuncOpenListenPort, 1u, agentPort);
        return false;
    }
    LOG(3, 0x1ad, L"[%s], %s; opened agent port successfully, portId:%u, portNumber:%u",
        kTag, kFuncOpenListenPort, 1u, agentPort);
    const u32 managerPort = (u32)config->ManagerListenPort();
    if (!network->StartPort(2)) {
        LOG(0, 0x1b0, L"[%s], %s; failed to open manager port, portId:%u, portNumber:%u",
            kTag, kFuncOpenListenPort, 2u, managerPort);
        return false;
    }
    LOG(3, 0x1b3, L"[%s], %s; opened manager port successfully, portId:%u, portNumber:%u",
        kTag, kFuncOpenListenPort, 2u, managerPort);
    return true;
}

bool MarketDealerDaemon::startTimer() {
    if (!StartDealerTimers()) {
        LOG(0, 0x1bd, L"[%s], %s; failed to add timeout timer", kTag, kFuncStartTimer);
        return false;
    }
    return true;
}

// Original MarketDealerDaemon.cpp lines 0x117 .. 0x11e (log line 286).
bool MarketDealerDaemon::onStart() {
    if (!initContextManager()) return false;
    if (!initDataManager()) return false;
    if (!loadAllDataFromDB()) return false;
    if (!openListenPort()) return false;
    if (!startTimer()) return false;
    LOG(3, 0x11e, L"[%s], %s; service ready", kTag, kFuncOnStart);
    return true;
}

// Original MarketDealerDaemon.cpp line 0x1cf.
void MarketDealerDaemon::shutdown() {
    LOG(3, 0x1cf, L"[%s], %s; service shutdown", kTag, kFuncShutdown);
    StopDealerTimers();
    blood::Network* network = blood::Network::Instance();
    if (network) {
        network->StopPort(1);
        network->StopPort(2);
    }
    blood::Db::CloseAll(0);
    delete logFile_;
    logFile_ = NULL;
    if (xmlApi_.IsOpen()) blood::XmlReader_Close(&xmlApi_);
}

// Original MarketDealerDaemon.cpp lines 0x1df / 0x1e3.
bool MarketDealerDaemon::cooldown() {
    LOG(3, 0x1df, L"[%s], %s; cooldown start; stop delivery report", kTag, kFuncCooldown);
    LOG(3, 0x1e3, L"[%s], %s; cooldown completion", kTag, kFuncCooldown);
    return true;
}

} // namespace market

// The original's --version output (byte for byte, ASCII plus CRLF on Windows).
int wmain(int argc, wchar_t** argv) {
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && _wcsicmp(argv[i], L"--version") == 0) {
            printf("Blade&Soul Market Dealer Daemon\n");
            printf("MarketDealerDaemon service 0.0.210.358 / PlatformBinary server 0.0.210.359\n");
            printf("packet marketdealer 14.0\n");
            printf("packet market-agent 8.0\n");
            printf("packet marketmanager 4.0\n");
            printf("packet economy-common 10.0\n");
            printf("lib xmlreader 13.0\n");
            return 0;
        }
    }
    market::MarketDealerDaemon* daemon = new market::MarketDealerDaemon();
    return blood::DaemonMain(daemon, argc, argv);
}
