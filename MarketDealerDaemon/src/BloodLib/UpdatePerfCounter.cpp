// BloodLib - user-mode performance counters (original: source\UpdatePerfCounter.cpp).
// Provider/counter-set GUIDs come from RankingDaemon.man; advapi32 is resolved at run time.
#include "BloodLib.h"
#include "Daemon.h"
#include "Timer.h"

SOURCE_FILE("UpdatePerfCounter.cpp");

namespace blood {

class UpdatePerfCounter;

typedef DWORD (WINAPI *PFN_PerfStartProviderEx)(GUID*, void*, HANDLE*);
typedef DWORD (WINAPI *PFN_PerfStopProvider)(HANDLE);
typedef DWORD (WINAPI *PFN_PerfSetCounterSetInfo)(HANDLE, GUID*, ULONG);
typedef DWORD (WINAPI *PFN_PerfCreateInstance)(HANDLE, GUID*, LPCWSTR, ULONG, void**);
typedef DWORD (WINAPI *PFN_PerfDeleteInstance)(HANDLE, void*);
typedef DWORD (WINAPI *PFN_PerfSetULongLong)(HANDLE, void*, ULONG, ULONGLONG);

namespace {
const GUID kProviderGuid = { 0x37C2A0FB, 0x1E4E, 0x49E4, { 0xA3, 0xC3, 0x63, 0x4F, 0x80, 0x70, 0x42, 0xDE } };
const GUID kCounterSetGuid = { 0x488D65D1, 0xBF0E, 0x4563, { 0xB1, 0x09, 0xB0, 0x9A, 0x13, 0x48, 0x26, 0xE1 } };

// Layout of PERF_PROVIDER_CONTEXT (winperf.h), declared locally to avoid a heavy SDK header.
struct ProviderContext {
    ULONG ContextSize;
    ULONG Reserved;
    void* ControlCallback;
    void* MemAllocCallback;
    void* MemFreeCallback;
};

HMODULE g_advapi = NULL;
PFN_PerfStartProviderEx pStart = NULL;
PFN_PerfStopProvider pStop = NULL;
PFN_PerfSetCounterSetInfo pSetInfo = NULL;
PFN_PerfCreateInstance pCreate = NULL;
PFN_PerfDeleteInstance pDelete = NULL;
PFN_PerfSetULongLong pSetUlonglong = NULL;
HANDLE g_provider = NULL;
void* g_instance = NULL;
u64 g_counters[11] = { 0 };
UpdatePerfCounter* g_timer = NULL;
bool g_running = false;

bool LoadPerfApi() {
    g_advapi = LoadLibraryW(L"advapi32.dll");
    if (!g_advapi) return false;
    pStart = (PFN_PerfStartProviderEx)GetProcAddress(g_advapi, "PerfStartProviderEx");
    pStop = (PFN_PerfStopProvider)GetProcAddress(g_advapi, "PerfStopProvider");
    pSetInfo = (PFN_PerfSetCounterSetInfo)GetProcAddress(g_advapi, "PerfSetCounterSetInfo");
    pCreate = (PFN_PerfCreateInstance)GetProcAddress(g_advapi, "PerfCreateInstance");
    pDelete = (PFN_PerfDeleteInstance)GetProcAddress(g_advapi, "PerfDeleteInstance");
    pSetUlonglong = (PFN_PerfSetULongLong)GetProcAddress(g_advapi, "PerfSetULongLongCounterValue");
    return pStart && pStop && pSetInfo && pCreate && pDelete && pSetUlonglong;
}
} // anonymous namespace

class UpdatePerfCounter : public Timer {
public:
    void HandleEvent() override {
        Daemon* d = Daemon::Instance();
        if (d && (d->State() == 1 || d->State() == 2 || d->State() == 7 || d->State() == 8)) {
            LOG(1, 0x16, L"[%s], %s; finish update perf counter, ",
                L"update perf timer", L"UpdatePerfCounter::HandleEvent");
            StopPerfCounters();
            return;
        }
        if (g_provider && g_instance && pSetUlonglong) {
            for (int id = 1; id <= 10; ++id) {
                pSetUlonglong(g_provider, g_instance, (ULONG)id, (ULONGLONG)g_counters[id]);
            }
        }
        if (DaemonTimers()) DaemonTimers()->Add(1000, this);
    }
};

// UNVERIFIED: the original reads the ten values from globals at 0xA0B80..0xA0F00. The
// application must push them here; our array starts at zero.
void SetPerfCounterValue(int id, u64 value) {
    if (id >= 1 && id <= 10) g_counters[id] = value;
}

void StartPerfCounters(Daemon* daemon) {
    (void)daemon;
    // The MarketReader original does not emit perf-counter diagnostics; keep this framework
    // hook silent so its log file stays comparable line by line.
    return;
    if (g_running) return;
    if (!LoadPerfApi()) {
        LOG(0, 0x199, L"[perf-counter], cannot initialize performance counter",
            L"perf-counter", L"UpdatePerfCounter::initPerfProvider");
        return;
    }
    ProviderContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ContextSize = sizeof(ctx);
    if (pStart((GUID*)&kProviderGuid, &ctx, &g_provider) != ERROR_SUCCESS || !g_provider) {
        LOG(0, 0x199, L"[perf-counter], cannot initialize performance counter",
            L"perf-counter", L"UpdatePerfCounter::initPerfProvider");
        FreeLibrary(g_advapi); g_advapi = NULL;
        return;
    }
    pSetInfo(g_provider, (GUID*)&kCounterSetGuid, 1);
    wchar_t instanceName[64];
    swprintf_s(instanceName, 64, L"ranking_%d", (int)GetCurrentProcessId());
    if (pCreate(g_provider, (GUID*)&kCounterSetGuid, instanceName, 0, &g_instance) != ERROR_SUCCESS
        || !g_instance) {
        LOG(0, 0x199, L"[perf-counter], cannot create performance counter instance, name:%s",
            L"perf-counter", L"UpdatePerfCounter::initPerfProvider", instanceName);
        pStop(g_provider); g_provider = NULL;
        FreeLibrary(g_advapi); g_advapi = NULL;
        return;
    }
    g_running = true;
    g_timer = new UpdatePerfCounter;
    if (DaemonTimers()) DaemonTimers()->Add(1000, g_timer);
}

void StopPerfCounters() {
    if (!g_running) return;
    g_running = false;
    if (g_timer) { g_timer->Release(); g_timer = NULL; }
    if (g_instance && pDelete) { pDelete(g_provider, g_instance); g_instance = NULL; }
    if (g_provider && pStop) { pStop(g_provider); g_provider = NULL; }
    if (g_advapi) { FreeLibrary(g_advapi); g_advapi = NULL; }
}

} // namespace blood
