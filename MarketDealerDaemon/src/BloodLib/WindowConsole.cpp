// BloodLib - window console (original: source\WindowConsole.cpp).
// Uses the frozen IConsoleWindow / ConsoleDll interface of bsConsole_sv64.dll (BsConsole.h);
// no private DLL interface is defined here.
#include "BloodLib.h"
#include "Daemon.h"
#include "BsConsole.h"

SOURCE_FILE("WindowConsole.cpp");

namespace blood {

namespace {
const wchar_t* StateText(int s) {
    static const wchar_t* const kNames[10] = {
        L"UNKNOWN", L"STOPPED", L"STOPPING", L"STARTING", L"RUNNING",
        L"INVALID", L"FLUSHING", L"COOLDOWNING", L"COOLDOWNEND", L"RELOADING"
    };
    return (s >= 0 && s < 10) ? kNames[s] : kNames[0];
}

void ExitCallback() {
    Daemon* d = Daemon::Instance();
    if (d) d->RequestStop();          // original EXE:0x39590 sets the daemon stop event
}
int HookStub() { return 0; }          // original EXE:0x35450, a "ret 0" stub

struct PendingRecord { LogBuffer* record; PendingRecord* next; };

DWORD WINAPI WindowThread(void* arg);

class WindowConsole : public Console, public LogMedia {
public:
    WindowConsole() : window_(NULL), fallback_(false), reloadEnabled_(true),
                      shutdownEnabled_(true), pendingHead_(NULL), pendingTail_(NULL),
                      windowThread_(NULL), registered_(false) {
        memset(&dll_, 0, sizeof(dll_));
    }
    ~WindowConsole() { Close(); }

    bool Open() override {
        Daemon* d = Daemon::Instance();
        if (!ConsoleDll_Open(&dll_)) {
            LOG(0, 0x20, L"[console], cannot load window console library, file:%s",
                L"console", L"WindowConsole::Open", kConsoleDllName);
            fallback_ = true;
            return true;              // the daemon must still run without bsConsole_sv64.dll
        }
        const wchar_t* version = dll_.GetInterfaceVersion();
        // UNVERIFIED: the original retrieves GetInterfaceVersion but never compares it; we only
        // report a mismatch and continue with the reconstructed DLL.
        if (version && _wcsicmp(version, kConsoleRequiredVersion) != 0) {
            LOG(1, 0x24, L"[console], window console version mismatch, loaded:%s, required:%s",
                L"console", L"WindowConsole::Open", version, kConsoleRequiredVersion);
        }
        window_ = dll_.CreateConsoleWindow(dll_.module);
        if (!window_) {
            LOG0(0, 0x2a, L"[console], cannot create window console, error:%d",
                 L"console", L"WindowConsole::Open", (DWORD)GetLastError());
            ConsoleDll_Close(&dll_);
            fallback_ = true;
            return true;
        }
        // The dealer daemon's window caption is "<Product name> <version>" (verified from a
        // double-clicked original). The reader daemon used "BnS Console"; this reconstruction
        // is dealer-specific, so build the caption from the daemon identity.
        wchar_t caption[256];
        swprintf_s(caption, 256, L"%s %s", d ? d->GetName() : L"Blade&Soul Market Dealer Daemon",
                   d ? d->Version() : L"0.0.210.358");
        window_->Create(NULL, caption,
                         d ? d->GetName() : L"MarketDealerDaemon", NULL, ExitCallback,
                         &reloadEnabled_, &shutdownEnabled_, NULL, (void*)&HookStub);
        FreeConsole();                // the original detaches from the parent console
        // Media registration happens in initLog (sub_31E50 adds the console media there);
        // do not self-register here or the console would be added twice.
        DWORD tid = 0;
        windowThread_ = CreateThread(NULL, 0, WindowThread, this, 0, &tid);
        return true;
    }

    void Close() override {
        if (window_ && !fallback_) {
            HWND hwnd = window_->GetHwnd();
            if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            if (windowThread_) {
                WaitForSingleObject(windowThread_, 3000);
                CloseHandle(windowThread_);
                windowThread_ = NULL;
            }
            window_->Destroy();
            dll_.DestroyConsoleWindow(window_);
            window_ = NULL;
        }
        if (windowThread_) { CloseHandle(windowThread_); windowThread_ = NULL; }
        while (pendingHead_) {
            PendingRecord* n = pendingHead_;
            pendingHead_ = n->next;
            n->record->Release();     // the DLL may have read the record on its GUI thread
            delete n;
        }
        pendingTail_ = NULL;
        if (registered_ && TheLog()) TheLog()->Flush();
        if (dll_.IsOpen()) ConsoleDll_Close(&dll_);
    }

    void SetState(int state) override {
        const wchar_t* text = StateText(state);
        if (!fallback_ && window_) {
            window_->SetStateText(text);
            window_->SetBusyText(text, 3000);
            window_->SetConnected(state == 4);
            window_->EnableReload(state == 4);
            window_->EnableShutdown(state == 4);
        }
    }

    void SetTitle(const wchar_t* title) override {
        // The original window keeps its "BnS Console" caption; it ignores the daemon's title.
        (void)title;
    }

    void Print(int level, const wchar_t* fmt, ...) override {
        if (!fmt) return;
        wchar_t buf[0x900];
        va_list ap;
        va_start(ap, fmt);
        if (vswprintf_s(buf, 0x900, fmt, ap) < 0) buf[0x8FF] = L'\0';
        va_end(ap);
        if (!fallback_ && window_) window_->ShowMessage(buf, 10000);
        else wprintf(L"%s\n", buf);
        (void)level;
    }

    bool WriteLog(int level, const wchar_t* timestamp, const wchar_t* file, int line,
                  const wchar_t* text) override {
        wchar_t buf[0x1000];
        swprintf_s(buf, 0x1000, L"%s%s,%d,(%s),%s", timestamp ? timestamp : L"",
                   file ? file : L"", line, LogLevelName(level), text ? text : L"");
        if (fallback_) wprintf(L"%s\n", buf);
        else OutputDebugStringW(buf);
        return true;
    }

    // bsConsole needs the original LogBuffer object, not a formatted text line.
    bool WriteRecord(LogBuffer* record) override {
        if (!record) return true;
        if (fallback_ || !window_ || !record->enabled) {
            return LogMedia::WriteRecord(record);
        }
        // The MarketReader console window shows notice records and above; debug/trace
        // records stay in the log file only (matches the captured original window).
        if (record->level < 3) return true;
        // The original window prefixes every line with the record timestamp.  The DLL copies
        // the record text synchronously, so a short-lived local copy can carry that prefix
        // without modifying the record that the log-file media will write afterwards.
        LogBuffer line;
        line.level = record->level;
        line.enabled = record->enabled;
        line.tag = record->tag;
        line.line = record->line;
        line.file = record->file;
        line.func = record->func;
        line.stamp = record->stamp;
        const SYSTEMTIME& t = record->stamp;
        wchar_t prefix[64];
        swprintf_s(prefix, 64, L"%04d/%02d/%02d-%02d:%02d:%02d.%03d,",
                   t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        wcsncpy_s(line.text, prefix, _TRUNCATE);
        wcsncat_s(line.text, record->text, _TRUNCATE);
        window_->EnqueueLogRecord(&line);
        return true;
    }

    void Flush() override {
        // Records stay alive until the window is closed: the DLL's ring may read them later.
        LogMedia::Flush();
    }

    bool IsWindowConsole() const override { return !fallback_; }
    HWND Hwnd() const override { return window_ ? window_->GetHwnd() : NULL; }
    void RunWindow() { if (window_ && !fallback_) window_->ShowRun(); }

private:
    ConsoleDll dll_;
    IConsoleWindow* window_;
    bool fallback_;
    bool reloadEnabled_;
    bool shutdownEnabled_;
    PendingRecord* pendingHead_;
    PendingRecord* pendingTail_;
    HANDLE windowThread_;
    bool registered_;
};

DWORD WINAPI WindowThread(void* arg) {
    WindowConsole* self = (WindowConsole*)arg;
    self->RunWindow();
    return 0;
}

} // anonymous namespace

Console* CreateWindowConsole() { return new WindowConsole; }

} // namespace blood
