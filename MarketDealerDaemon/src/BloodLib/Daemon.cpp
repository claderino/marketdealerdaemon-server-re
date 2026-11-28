// BloodLib - daemon base class and process entry (original: source\Daemon.cpp, main in Memory.cpp).
// The original's real main() is sub_28C80 in Memory.cpp; it lives here because the reconstruction's
// process entry belongs to the framework. All line numbers below are the ORIGINAL Daemon.cpp lines.
#include "Daemon.h"
#include "DelayedRelease.h"
#include "Network.h"
#include <iphlpapi.h>
#include <winver.h>
#include <shlwapi.h>
#include <time.h>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ws2_32.lib")

SOURCE_FILE("Daemon.cpp");

namespace blood {

static Daemon* g_instance = NULL;
static TimerQueue* g_timers = NULL;
static DelayedRelease* g_delayedRelease = NULL;
static u64 g_processBaseTick = 0;          // process-wide uptime base (usable before Daemon exists)

Daemon* Daemon::Instance() { return g_instance; }

u64 DaemonMillis() {
    if (!g_processBaseTick) g_processBaseTick = GetTickCount64();
    u64 now = GetTickCount64();
    return now >= g_processBaseTick ? now - g_processBaseTick : 0;
}

TimerQueue* DaemonTimers() { return g_timers; }
DelayedRelease& TheDelayedRelease() {
    if (!g_delayedRelease) g_delayedRelease = new DelayedRelease;
    return *g_delayedRelease;
}

// ------------------------------------------------------------------------------------------------
// Daemon object
// ------------------------------------------------------------------------------------------------

Daemon::Daemon()
    : console_(NULL), log_(NULL), config_(NULL), state_(0), timers_(NULL), terminated_(false) {
    g_instance = this;
    startTime_ = (time_t)_time64(NULL);
    baseTick_ = GetTickCount64();
    if (!g_processBaseTick) g_processBaseTick = baseTick_;
    memset(version_, 0, sizeof(version_));
    memset(configPath_, 0, sizeof(configPath_));
    memset(exeDirectory_, 0, sizeof(exeDirectory_));
    memset(publicAddress_, 0, sizeof(publicAddress_));
    memset(internalAddress_, 0, sizeof(internalAddress_));
    memset(&publicAddressNumber_, 0, sizeof(publicAddressNumber_));
    memset(&internalAddressNumber_, 0, sizeof(internalAddressNumber_));
    memset(hostname_, 0, sizeof(hostname_));
    InitializeCriticalSectionAndSpinCount(&stateLock_, 4000);
    stopEvent_ = CreateEventW(NULL, FALSE, FALSE, NULL);
    readVersion();

    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (slash) slash[1] = L'\0';
    wcscpy_s(exeDirectory_, 260, exe);
}

Daemon::~Daemon() {
    if (g_instance == this) g_instance = NULL;
    delete config_;
    config_ = NULL;
    if (stopEvent_) CloseHandle(stopEvent_);
    stopEvent_ = NULL;
    DeleteCriticalSection(&stateLock_);
}

void Daemon::readVersion() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    DWORD dummy = 0;
    DWORD size = GetFileVersionInfoSizeW(path, &dummy);
    if (!size) { wcscpy_s(version_, 32, L"0.0.210.353"); return; }
    void* info = malloc(size);
    if (!info) { wcscpy_s(version_, 32, L"0.0.210.353"); return; }
    if (GetFileVersionInfoW(path, 0, size, info)) {
        VS_FIXEDFILEINFO* fixed = NULL;
        UINT len = 0;
        if (VerQueryValueW(info, L"\\", (void**)&fixed, &len) && fixed) {
            swprintf_s(version_, 32, L"%d.%d.%d.%d",
                       HIWORD(fixed->dwFileVersionMS), LOWORD(fixed->dwFileVersionMS),
                       HIWORD(fixed->dwFileVersionLS), LOWORD(fixed->dwFileVersionLS));
        }
    }
    free(info);
    if (!version_[0]) wcscpy_s(version_, 32, L"0.0.210.353");
}

void Daemon::setCwdToExeDir() {
    SetCurrentDirectoryW(exeDirectory_);
}

int Daemon::GetTimerInterval() { return 1000; }
int Daemon::GetTimerMaxTime() { return 30; }
int Daemon::GetWorkerThreadCount() { return 0; }
void Daemon::setStatus(int) {}

void Daemon::RequestStop() { if (stopEvent_) SetEvent(stopEvent_); }

void Daemon::SetConfigPath(const wchar_t* path) {
    if (!path) { configPath_[0] = L'\0'; return; }
    wcscpy_s(configPath_, 260, path);
}

void Daemon::SetState(int state) {
    EnterCriticalSection(&stateLock_);
    state_ = state;
    LeaveCriticalSection(&stateLock_);
    setStatus(state);
    if (console_) console_->SetState(state);
}

bool Daemon::Reload(const wchar_t* what, int kind) {
    if (state_ != 4) {
        LOG(0, 0x16a, L"[%s], reload failed; not running", GetLogTag(), L"Daemon::reload");
        return false;
    }
    SetState(9);
    bool ok = reload(what, kind);
    if (ok) SetState(4);
    return ok;
}

bool Daemon::Cooldown() {
    if (state_ != 4) {
        LOG(0, 399, L"[%s], cooldown failed; not running", GetLogTag(), L"Daemon::cooldown");
        return false;
    }
    SetState(7);
    bool ok = cooldown();
    if (ok) SetState(8);
    return ok;
}

namespace {
void CopyAddressText(u32 addrNetworkOrder, wchar_t* dst, size_t cap) {
    struct in_addr a;
    a.S_un.S_addr = addrNetworkOrder;
    if (!InetNtopW(AF_INET, &a, dst, (ULONG)cap)) dst[0] = L'\0';
}
}

void Daemon::selectNetworkAddresses() {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    char ansiHost[256] = "";
    gethostname(ansiHost, (int)sizeof(ansiHost));
    MultiByteToWideChar(CP_ACP, 0, ansiHost, -1, hostname_, 256);
    hostname_[255] = L'\0';

    ULONG size = 0;
    GetAdaptersAddresses(AF_UNSPEC, 0, NULL, NULL, &size);
    IP_ADAPTER_ADDRESSES* adapters = (IP_ADAPTER_ADDRESSES*)malloc(size ? size : 0x1000);
    if (adapters) {
        ULONG rc = GetAdaptersAddresses(AF_UNSPEC, 0, NULL, adapters, &size);
        if (rc == NO_ERROR) {
            u32 bestPrivate = 0;
            int bestClass = 0;
            u32 any = 0;
            for (IP_ADAPTER_ADDRESSES* a = adapters; a; a = a->Next) {
                for (IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next) {
                    if (u->Address.iSockaddrLength < sizeof(sockaddr_in)) continue;
                    sockaddr_in* sa = (sockaddr_in*)u->Address.lpSockaddr;
                    if (sa->sin_family != AF_INET || sa->sin_addr.S_un.S_addr == 0) continue;
                    u32 hostAddr = ntohl(sa->sin_addr.S_un.S_addr);
                    if ((hostAddr & 0xFFFF0000) == 0xA9FE0000) continue;     // 169.254/16
                    if ((hostAddr >> 24) == 127 || (hostAddr >> 24) >= 224) continue;
                    if (!any) any = sa->sin_addr.S_un.S_addr;
                    int cls = 0;
                    if ((hostAddr & 0xFF000000) == 0x0A000000) cls = 3;
                    else if ((hostAddr & 0xFFF00000) == 0xAC100000) cls = 2;
                    else if ((hostAddr & 0xFFFF0000) == 0xC0A80000) cls = 1;
                    if (cls > bestClass) { bestClass = cls; bestPrivate = sa->sin_addr.S_un.S_addr; }
                }
            }
            internalAddressNumber_.S_un.S_addr = bestPrivate ? bestPrivate : any;
            publicAddressNumber_.S_un.S_addr = bestPrivate ? 0 : any;
            // The original does NOT fall back to the internal address for public
            // ("public address is not found" is logged and public stays 0.0.0.0).
        }
        free(adapters);
    }
    CopyAddressText(publicAddressNumber_.S_un.S_addr, publicAddress_, 20);
    CopyAddressText(internalAddressNumber_.S_un.S_addr, internalAddress_, 20);
    if (!internalAddress_[0] && publicAddress_[0]) {
        wcscpy_s(internalAddress_, 20, publicAddress_);
        internalAddressNumber_ = publicAddressNumber_;
        LOG(0, 0x349, L"[%s], internal address is not found; set public address",
            GetLogTag(), L"Daemon::selectNetworkAddresses");
    }
    if (!publicAddress_[0]) {
        LOG(0, 0x34d, L"[%s], public address is not found",
            GetLogTag(), L"Daemon::selectNetworkAddresses");
    }
}

// ------------------------------------------------------------------------------------------------
// The text console (original run mode 1). It is also a log medium and prints with vwprintf.
// ------------------------------------------------------------------------------------------------
class TextConsole : public Console, public LogMedia {
public:
    TextConsole() { enabled_ = true; }
    ~TextConsole() { Close(); }
    bool Open() override { enabled_ = true; return true; }
    void Close() override { enabled_ = false; }
    void SetState(int state) override {
        state_ = state;
        Print(1, L"[console], state:%d", state);
    }
    void SetTitle(const wchar_t* title) override {
        if (title) SetConsoleTitleW(title);
    }
    void Print(int level, const wchar_t* fmt, ...) override {
        if (!fmt || !enabled_) return;
        wchar_t buf[0x900];
        va_list ap;
        va_start(ap, fmt);
        if (vswprintf_s(buf, 0x900, fmt, ap) < 0) buf[0x8FF] = L'\0';
        va_end(ap);
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        static const int kColors[4] = { 2, 3, 5, 4 };   // original colour table 0x692F8
        WORD old = 7;
        CONSOLE_SCREEN_BUFFER_INFO info;
        if (GetConsoleScreenBufferInfo(h, &info)) old = info.wAttributes;
        if (level >= 0 && level < 4) SetConsoleTextAttribute(h, (WORD)kColors[level]);
        wprintf(L"%s\n", buf);
        SetConsoleTextAttribute(h, old);
    }
    bool WriteLog(int level, const wchar_t* timestamp, const wchar_t* file, int line,
                  const wchar_t* text) override {
        if (!enabled_) return true;
        wchar_t buf[0x1000];
        swprintf_s(buf, 0x1000, L"%s%s,%d,(%s),%s", timestamp ? timestamp : L"",
                   file ? file : L"", line, LogLevelName(level), text ? text : L"");
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD written = 0;
        WriteConsoleW(h, buf, (DWORD)wcslen(buf), &written, NULL);
        return true;
    }
private:
    bool enabled_;
    int state_;
};

Console* CreateConsole(int runMode) {
    switch (runMode) {
    case 1: return new TextConsole;
    case 2: return CreateWindowConsole();
    case 0: return CreateServiceConsole();
    }
    CRASH(0x7d, L"== CRASH == [daemon], invalid run mode", L"daemon", L"Daemon::createConsole");
    return NULL;
}

// ------------------------------------------------------------------------------------------------
// Daemon::start / run
// ------------------------------------------------------------------------------------------------
bool Daemon::start(Console* console, bool asService) {
    // The config loader refines the log path / dump type later; this default keeps crashes
    // reportable even when initLog() does not use blood::DaemonConfig.
    CrashHandler_Init(L".\\log\\", 1);
    Log* log = new Log;
    log->Init();
    log_ = log;
    console_ = console;
    if (!console || !console->Open()) {
        LOG(0, 0x143, L"[%s], cannot open console, daemon: %s", GetLogTag(), GetName());
        if (console) console->Close();
        return false;
    }
    if (!asService) return run();
    return runAsServiceConsole(this);
}

void Daemon::timerLoop(bool withTimers) {
    int interval = GetTimerInterval();
    if (interval <= 0) interval = 1000;
    u64 lastHousekeeping = DaemonMillis();
    wchar_t tag[64];
    swprintf_s(tag, 64, L"[%s]", GetLogTag());
    for (;;) {
        DWORD wait = WaitForSingleObject(stopEvent_, (DWORD)interval);
        if (wait == WAIT_OBJECT_0) break;
        if (withTimers && timers_) timers_->Update();
        TheDelayedRelease().Flush(DaemonMillis());
        if (TheLog()) TheLog()->Flush();
        if (DaemonMillis() - lastHousekeeping >= 600000) {
            lastHousekeeping = DaemonMillis();
        }
        (void)tag;
    }
}

bool Daemon::run() {
    srand((unsigned)time(NULL));
    ULONGLONG tickAtStart = GetTickCount64();
    if (!stopEvent_) stopEvent_ = CreateEventW(NULL, FALSE, FALSE, NULL);
    wchar_t title[512];
    swprintf_s(title, 512, L"%s %s", GetLogTag(), GetName());
    if (console_) console_->SetTitle(title);
    SetState(3);
    if (false && console_) console_->Print(1, L"[%s], starting, daemon: %s, version: %s",
                                  GetLogTag(), GetDescription(), Version());
    if (!initLog()) {
        LOG(0, 0x1e7, L"[%s], log initialize failed, daemon: %s", GetLogTag(), GetName());
        return false;
    }
    selectNetworkAddresses();
    LOG(1, 483, L"[%s], Starting, daemon: %s, version: %s, desc: %s",
        GetLogTag(), GetDescription(), Version(), GetDescription());
    LOG(1, 484, L"[%s], Network Configuration, daemon: %s, hostname: %s, public: %s, internal: %s",
        GetLogTag(), GetDescription(), HostName(), PublicAddress(), InternalAddress());
    if (!initialize()) {
        LOG(0, 0x1ee, L"[%s], initialize error, daemon: %s", GetLogTag(), GetName());
        return false;
    }

    int interval = GetTimerInterval();
    int workers = GetWorkerThreadCount();
    if (interval > 0) {
        g_timers = new TimerQueue;
        g_timers->Initialize((u32)interval, (u32)(workers * (1000 / interval) + 1));
        timers_ = g_timers;
    }
    Network* network = Network::Instance();
    if (!network) network = Network::Create();
    if (!network || !network->Initialize((u32)workers)) {
        LOG(0, 0x203, L"[%s], network initialize error, daemon: %s", GetLogTag(), GetName());
        return false;
    }
    if (!initNetwork()) {
        LOG(0, 0x203, L"[%s], network initialize error, daemon: %s", GetLogTag(), GetName());
        if (TheLog()) TheLog()->Flush();
        return false;
    }
    if (!onStart()) {
        LOG(0, 0x20a, L"[%s], onStart fail, daemon: %s", GetLogTag(), GetName());
        if (TheLog()) TheLog()->Flush();
        return false;
    }

    SetState(4);
    LOG(1, 0x212, L"[%s], start, daemon: %s, version: %s, loading time: %I64d",
        GetLogTag(), GetDescription(), Version(), (i64)(GetTickCount64() - tickAtStart));
    if (false && console_) console_->Print(1, L"[%s], start, daemon: %s, version: %s",
                                  GetLogTag(), GetDescription(), Version());
    StartPipeConsole(this);
    StartPerfCounters(this);

    timerLoop(interval > 0);

    LOG(1, 0x21a, L"[%s], stop, daemon: %s, version: %s", GetLogTag(), GetDescription(), Version());
    if (false && console_) console_->Print(1, L"[%s], stopping, daemon: %s, version: %s",
                                  GetLogTag(), GetDescription(), Version());
    SetState(2);
    StopPerfCounters();
    StopPipeConsole();
    shutdown();
    if (network) network->Finalize();
    if (timers_) { timers_->Finalize(); delete timers_; timers_ = NULL; g_timers = NULL; }
    if (TheLog()) TheLog()->FlushAndStop();
    SetState(1);
    if (false && console_) console_->Print(1, L"[%s], stopped, daemon: %s, version: %s",
                                  GetLogTag(), GetDescription(), Version());
    terminated_ = true;
    return true;
}

// ------------------------------------------------------------------------------------------------
// Process entry (the original main in Memory.cpp, sub_28C80)
// ------------------------------------------------------------------------------------------------
static void printUsage(const wchar_t* exe) {
    wprintf(L"Usage: %s [<option>]\n", exe);
    wprintf(L"      %s\n", L"--help");
    wprintf(L"        : this screen.\n          (for --help)\n");
    wprintf(L"      %s\n", L"--version");
    wprintf(L"        : version.\n              (for --version)\n");
    wprintf(L"      %s\n", L"--window");
    wprintf(L"        : window console mode. DEFAULT\n   (for --window)\n");
    wprintf(L"      %s\n", L"--window-exitcmd");
    wprintf(L"        : window console mode and exit cmd\n  (for --window-exitcmd)\n");
    wprintf(L"      %s\n", L"--text");
    wprintf(L"        : text console mode.\n    (for --text)\n");
    wprintf(L"      %s [<postfix>] [<confdir>]\n", L"--install");
    wprintf(L"        : install service [with service name <postfix>] [with config dir <confdir>].\n");
    wprintf(L"      %s [<postfix>]\n", L"--uninstall");
    wprintf(L"        : uninstall service [with service name <postfix>].\n");
}

int DaemonMain(Daemon* daemon, int argc, wchar_t** argv) {
    if (!daemon) return 1;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--version") == 0) {
            wprintf(L"%s\n", daemon->GetName());
            wprintf(L"%s %s %s / PlatformBinary server %s\n", L"MarketReaderDaemon", L"service",
                    daemon->Version(), L"0.0.210.359");
            wprintf(L"packet market reader %d.0\n", 11);
            wprintf(L"packet economy-common %d.0\n", 10);
            wprintf(L"lib xmlreader %s.0\n", L"13");
            return 0;
        }
    }
    // NOTE: the original (sub_28C80) parses the command line ONLY when a console window exists
    // (GetConsoleWindow() != NULL); without one it goes straight to service mode. --version is the
    // only option handled before that check. Do not add an early --help scan: it would deviate.
    daemon->SetConfigPath(daemon->ExeDirectory());
    AlertSender_Startup();
    int runMode = GetConsoleWindow() ? 2 : 0;
    if (GetConsoleWindow()) {
        for (int i = 1; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"--help") == 0) { printUsage(argv[0] ? argv[0] : L""); return 1; }
            else if (_wcsicmp(argv[i], L"--text") == 0) runMode = 1;
            else if (_wcsicmp(argv[i], L"--window") == 0) runMode = 2;
            else if (_wcsicmp(argv[i], L"--install") == 0) {
                InstallService(daemon, i + 1 < argc ? argv[i + 1] : NULL,
                               i + 2 < argc ? argv[i + 2] : NULL);
                return 0;
            }
            else if (_wcsicmp(argv[i], L"--uninstall") == 0) {
                UninstallService(daemon, i + 1 < argc ? argv[i + 1] : NULL);
                return 0;
            }
            else if (_wcsnicmp(argv[i], L"--conf", 6) == 0) {
                daemon->SetConfigPath(argv[i] + 7);   // "--conf=<path>"
            }
            else { printUsage(argv[0] ? argv[0] : L""); return 1; }
        }
    }
    Console* console = CreateConsole(runMode);
    if (!console) return 1;
    // Run modes are 0 = service, 1 = text, 2 = window; only mode 0 uses the service wrapper.
    bool ok = daemon->start(console, runMode == 0);
    AlertSender_Shutdown();
    return ok ? 0 : 1;
}

} // namespace blood
