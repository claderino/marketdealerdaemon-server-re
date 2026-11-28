// BloodLib - base class of a server daemon (original: source\Daemon.cpp + the process entry in Memory.cpp).
//
// One Daemon object exists per process (Daemon::Instance()). The framework owns the command line,
// the console (text / window / Windows service), logging, the network, timers, the named-pipe
// control interface, crash handling and performance counters; the derived class implements the
// life-cycle:
//
//     initLog()      register log media (log file path etc.)        - first call
//     initialize()   load data, connect the database
//     initNetwork()  open the listen ports
//     onStart()      last step before the state becomes RUNNING
//     reload()       reload configuration ("reload-req")
//     cooldown()     prepare for shutdown ("cooldown-req")
//     shutdown()     release everything
//
// Life-cycle states (original daemon state numbers; see Daemon.cpp for the full table):
//     3 STARTING, 4 RUNNING, 7 COOLDOWNING, 8 COOLDOWNEND, 9 RELOADING
#pragma once
#include "BloodLib.h"
#include "Timer.h"
#include "XmlReader.h"

namespace blood {

class Daemon;
class Log;
class DaemonConfig;

// The console used by the framework. The original has text / window / service implementations;
// all of them also act as a LogMedia (the "console media" log lines in Daemon.cpp).
class Console {
public:
    virtual ~Console() {}
    virtual bool Open() = 0;
    virtual void Close() = 0;
    virtual void SetState(int state) = 0;
    virtual void SetTitle(const wchar_t* title) = 0;
    virtual void Print(int level, const wchar_t* fmt, ...) = 0;
    virtual bool IsWindowConsole() const { return false; }
    virtual HWND Hwnd() const { return NULL; }
};

Console* CreateConsole(int runMode);            // 0 service, 1 text, 2 window
Console* CreateWindowConsole();                  // WindowConsole.cpp
Console* CreateServiceConsole();                 // WinServiceConsole.cpp
bool runAsServiceConsole(Daemon* daemon);        // StartServiceCtrlDispatcherW
void ServiceMainEntry(Daemon* daemon);          // SERVICE_TABLE_ENTRYW callback
bool InstallService(Daemon* daemon, const wchar_t* postfix, const wchar_t* confDir);
bool UninstallService(Daemon* daemon, const wchar_t* postfix);
void StartPipeConsole(Daemon* daemon);
void StopPipeConsole();
void AlertSender_Startup();
void AlertSender_Shutdown();
bool AlertSender_Open(const wchar_t* ip, unsigned short port);
bool CrashHandler_Init(const wchar_t* logPath, int dumpType);
void StartPerfCounters(Daemon* daemon);
void StopPerfCounters();
void SetPerfCounterValue(int id, u64 value);

// Packed daemon configuration (original: market_dealerd options, 5 groups + 18 options).
extern const XmlConfigDef kDaemonConfigDefs[23];
const int kDaemonConfigDefCount = 23;
const size_t kDaemonConfigSize = 0x58;

class DaemonConfig {
public:
    DaemonConfig();
    ~DaemonConfig();
    bool Load(const wchar_t* configPathOrFile, XmlReaderApi* xml);
    void PrintAll();
    const DaemonConfigData* Data() const { return data_; }

    const wchar_t* RootPath() const;
    const wchar_t* LogPath() const;
    const wchar_t* DataPath() const;
    const wchar_t* CertFile() const;
    int WorkerThread() const;
    int MaxAgentSessionCount() const;
    int DumpType() const;
    int TimeoutCheckInterval() const;
    int DeliveryCheckInterval() const;
    int AgentListenPort() const;
    int ManagerListenPort() const;
    int ServiceWorldId() const;
    int RuleResetTime() const;
    int ConcurrentSaleCount() const;
    int AccumulatedSaleCount() const;
    int ConcurrentBidCount() const;
    int BidPriceUnitRatio() const;
    int SearchPageSize() const;

    // Legacy aliases kept for compatibility with the shared framework code.
    const wchar_t* ConfigPath() const;
    const wchar_t* TransactionLogPath() const;
    int ListenPort() const;      // == AgentListenPort()
    int ManagePort() const;      // == ManagerListenPort()
    int MaxSearchCount() const;  // == SearchPageSize()

private:
    DaemonConfig(const DaemonConfig&);
    DaemonConfig& operator=(const DaemonConfig&);
    void* buffer_;
    DaemonConfigData* data_;

public:
    void* RawData() const { return buffer_; }   // the packed config buffer returned by the XML DLL
};

class Daemon {
public:
    Daemon();
    virtual ~Daemon();

    // --- identity (vtable +0x08 .. +0x20) --------------------------------------------------------
    virtual const wchar_t* GetServiceName() = 0;        // "BnS market dealer daemon"
    virtual const wchar_t* GetLogTag() = 0;             // "market_dealerd" (Daemon.cpp records)
    virtual const wchar_t* GetName() = 0;               // "Blade&Soul Market Dealer Daemon"
    virtual const wchar_t* GetDescription() = 0;        // "Blade&Soul Market Dealer Daemon"

    // --- framework parameters (vtable +0x28 .. +0x38) -------------------------------------------
    virtual int GetTimerInterval();                     // timer resolution, msec (1000)
    virtual int GetTimerMaxTime();                      // longest timer, seconds (30)
    virtual int GetWorkerThreadCount();                 // 0 = 2 x processor count

    // --- life cycle (vtable +0x40 .. +0x78) ------------------------------------------------------
    virtual bool initLog() = 0;
    virtual void setStatus(int status);                 // console / state notification
    virtual bool initialize() = 0;
    virtual bool initNetwork() = 0;
    virtual bool onStart() = 0;
    virtual void shutdown() = 0;
    virtual bool reload(const wchar_t* what, int kind) = 0;
    virtual bool cooldown() = 0;

    // --- services for the derived class ---------------------------------------------------------
    static Daemon* Instance();
    bool Reload(const wchar_t* what, int kind);         // sub_294B0: RUNNING -> RELOADING -> reload()
    bool Cooldown();                                    // sub_295D0: -> COOLDOWNING -> cooldown()
    int State() const { return state_; }
    void SetState(int state);
    const wchar_t* Version() const { return version_; }                 // "0.0.210.358"
    time_t StartTime() const { return startTime_; }
    HANDLE StopEvent() const { return stopEvent_; }                      // signalled when the daemon must stop
    void RequestStop();                                 // signals the stop event
    const wchar_t* PublicAddress() const { return publicAddress_; }
    const wchar_t* InternalAddress() const { return internalAddress_; }
    const wchar_t* ConfigPath() const { return configPath_; }           // directory or file of market_dealerd.config.xml
    void SetConfigPath(const wchar_t* path);
    const wchar_t* ExeDirectory() const { return exeDirectory_; }
    TimerQueue* Timers() { return timers_; }
    bool IsTerminated() const { return terminated_; }

    // Framework-owned objects (added for the reconstruction; the original kept them at the
    // offsets listed in REPORT_daemon.md 3.1). The derived application uses the accessors.
    bool start(Console* console, bool asService);
    bool run();
    void timerLoop(bool withTimers);
    void selectNetworkAddresses();
    void readVersion();
    void setCwdToExeDir();
    Console* GetConsole() const { return console_; }
    Log* GetLog() const { return log_; }
    DaemonConfig* GetConfig() const { return config_; }
    void SetConfig(DaemonConfig* config) { config_ = config; }
    const wchar_t* HostName() const { return hostname_; }

    Console* console_;
    Log* log_;
    DaemonConfig* config_;
    wchar_t hostname_[256];
    CRITICAL_SECTION stateLock_;

    int state_;                                         // +0x20
    time_t startTime_;                                  // +0x48
    u64 baseTick_;                                      // +0x38 GetTickCount64() at construction
    wchar_t version_[32];                               // +0x58
    wchar_t configPath_[260];                           // +0x5e
    wchar_t exeDirectory_[260];
    wchar_t publicAddress_[20];                         // +0x29c
    wchar_t internalAddress_[20];
    in_addr publicAddressNumber_;                       // +0x2c4
    in_addr internalAddressNumber_;                     // +0x53
    HANDLE stopEvent_;                                  // +0x28
    TimerQueue* timers_;                                // +0x718
    bool terminated_;

private:
    Daemon(const Daemon&);
    Daemon& operator=(const Daemon&);
};

// The original main() (sub_28C80): command line, run mode, console, Daemon::start/run.
// Returns the process exit code.
int DaemonMain(Daemon* daemon, int argc, wchar_t** argv);

} // namespace blood
