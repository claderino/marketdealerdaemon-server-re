// BloodLib - Windows service console (original: source\WinServiceConsole.cpp).
#include "BloodLib.h"
#include "Daemon.h"
#include <winsvc.h>
#include <shellapi.h>

#pragma comment(lib, "shell32.lib")

SOURCE_FILE("WinServiceConsole.cpp");

namespace blood {

namespace {
SERVICE_STATUS_HANDLE g_status = NULL;
SERVICE_STATUS g_statusData;
Console* g_serviceConsole = NULL;

void ReportStatus(DWORD state, DWORD exitCode = 0) {
    if (!g_status) return;
    g_statusData.dwCurrentState = state;
    g_statusData.dwWin32ExitCode = exitCode;
    g_statusData.dwCheckPoint = 0;
    g_statusData.dwWaitHint = state == SERVICE_START_PENDING ? 5000 : 0;
    SetServiceStatus(g_status, &g_statusData);
}

void WriteEventLog(bool isError, const wchar_t* msg) {
    HANDLE h = RegisterEventSourceW(NULL, L"RankingDaemon");
    if (!h) return;
    const wchar_t* lines[1] = { msg ? msg : L"" };
    ReportEventW(h, isError ? EVENTLOG_ERROR_TYPE : EVENTLOG_INFORMATION_TYPE,
                 0, 0, NULL, 1, 0, lines, NULL);
    CloseEventLog(h);
}

void WINAPI ServiceControlHandler(DWORD control) {
    Daemon* d = Daemon::Instance();
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        if (d) d->RequestStop();
        ReportStatus(SERVICE_STOP_PENDING);
    } else {
        ReportStatus(g_statusData.dwCurrentState);
    }
}

class ServiceConsole : public Console, public LogMedia {
public:
    bool Open() override { return true; }
    void Close() override {}
    void SetState(int state) override {
        if (state == 4) ReportStatus(SERVICE_RUNNING);
        else if (state == 2) ReportStatus(SERVICE_STOP_PENDING);
        else if (state == 1) ReportStatus(SERVICE_STOPPED);
    }
    void SetTitle(const wchar_t*) override {}
    void Print(int level, const wchar_t* fmt, ...) override {
        wchar_t buf[0x800];
        va_list ap;
        va_start(ap, fmt);
        if (vswprintf_s(buf, 0x800, fmt ? fmt : L"", ap) < 0) buf[0x7ff] = L'\0';
        va_end(ap);
        WriteEventLog(level == 0, buf);
    }
    bool WriteLog(int level, const wchar_t* timestamp, const wchar_t* file, int line,
                  const wchar_t* text) override {
        wchar_t buf[0x900];
        swprintf_s(buf, 0x900, L"%s%s,%d,(%s),%s", timestamp ? timestamp : L"",
                   file ? file : L"", line, LogLevelName(level), text ? text : L"");
        WriteEventLog(level == 0, buf);
        return true;
    }
};

void WINAPI ServiceMainThunk(DWORD, LPWSTR*) { ServiceMainEntry(Daemon::Instance()); }
} // anonymous namespace

Console* CreateServiceConsole() {
    g_serviceConsole = new ServiceConsole;
    return g_serviceConsole;
}

bool runAsServiceConsole(Daemon* daemon) {
    SERVICE_TABLE_ENTRYW table[2];
    table[0].lpServiceName = (LPWSTR)daemon->GetServiceName();
    table[0].lpServiceProc = ServiceMainThunk;
    table[1].lpServiceName = NULL;
    table[1].lpServiceProc = NULL;
    if (!StartServiceCtrlDispatcherW(table)) {
        DWORD err = GetLastError();
        wchar_t code[32];
        swprintf_s(code, 32, L"%d", (int)err);
        LOG(0, 0x1ab, L"[%s], service control dispatcher faild, daemon: %s, code: %s",
            daemon->GetLogTag(), daemon->GetName(), code);
        return false;
    }
    return true;
}

void ServiceMainEntry(Daemon* daemon) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i) {
        if (_wcsnicmp(argv[i], L"--conf", 6) == 0) {
            daemon->SetConfigPath(argv[i] + 7);
        }
    }
    if (argv) LocalFree(argv);

    g_statusData.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_statusData.dwCurrentState = SERVICE_START_PENDING;
    g_statusData.dwControlsAccepted = SERVICE_ACCEPT_STOP;
    g_statusData.dwWin32ExitCode = 0;
    g_statusData.dwServiceSpecificExitCode = 0;
    g_statusData.dwCheckPoint = 1;
    g_statusData.dwWaitHint = 5000;
    g_status = RegisterServiceCtrlHandlerW(daemon->GetServiceName(), ServiceControlHandler);
    if (!g_status) {
        WriteEventLog(true, L"RegisterServiceCtrlHandler failed");
        return;
    }
    if (!SetServiceStatus(g_status, &g_statusData)) {
        WriteEventLog(true, L"reportStatusToSCManager(SERVICE_START_PENDING) failed");
        return;
    }
    if (!g_serviceConsole) g_serviceConsole = CreateServiceConsole();
    daemon->SetState(3);
    bool ok = daemon->run();
    ReportStatus(ok ? SERVICE_STOPPED : SERVICE_STOPPED, ok ? 0 : 1);
}

bool InstallService(Daemon* daemon, const wchar_t* postfix, const wchar_t* confDir) {
    wchar_t name[256];
    wchar_t display[256];
    swprintf_s(name, 256, L"%s%s", daemon->GetServiceName(), postfix ? postfix : L"");
    swprintf_s(display, 256, L"%s%s", daemon->GetDescription(), postfix ? postfix : L"");
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t binaryPath[1024];
    swprintf_s(binaryPath, 1024, L"\"%s\" \"--conf=%s\"", exe, confDir ? confDir : L"");
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, 0xf003f);
    if (!scm) {
        wprintf(L"OpenSCManager failed - %s\n", L"error");
        return false;
    }
    SC_HANDLE svc = CreateServiceW(scm, name, display, 0xf01ff, SERVICE_WIN32_OWN_PROCESS,
                                   SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, binaryPath,
                                   NULL, NULL, L"", NULL, NULL);
    if (!svc) {
        wprintf(L"CreateService failed - %s\n", L"error");
        wprintf(L"Unable to register [%s] - %s\n", name, L"error");
        CloseServiceHandle(scm);
        return false;
    }
    wprintf(L"[%s] was registered.\n", name);
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return true;
}

bool UninstallService(Daemon* daemon, const wchar_t* postfix) {
    wchar_t name[256];
    swprintf_s(name, 256, L"%s%s", daemon->GetServiceName(), postfix ? postfix : L"");
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, 0xf003f);
    if (!scm) {
        wprintf(L"OpenSCManager failed - %s\n", L"error");
        return false;
    }
    SC_HANDLE svc = OpenServiceW(scm, name, 0xf01ff);
    if (!svc) {
        wprintf(L"OpenService failed - %s\n", L"error");
        CloseServiceHandle(scm);
        return false;
    }
    SERVICE_STATUS status;
    memset(&status, 0, sizeof(status));
    wprintf(L"Stopping [%s]...", name);
    ControlService(svc, SERVICE_CONTROL_STOP, &status);
    Sleep(1000);
    for (int i = 0; i < 60; ++i) {
        if (!QueryServiceStatus(svc, &status) || status.dwCurrentState != SERVICE_STOP_PENDING) break;
        Sleep(1000);
    }
    bool stopped = status.dwCurrentState == SERVICE_STOPPED;
    wprintf(stopped ? L"\n[%s] was stopped.\n" : L"\nFailed to stop [%s].\n", name);
    bool deleted = DeleteService(svc) != 0;
    if (deleted) wprintf(L"[%s] was unregistered.\n", name);
    else wprintf(L"DeleteService failed - %s\n", L"error");
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return stopped && deleted;
}

} // namespace blood
