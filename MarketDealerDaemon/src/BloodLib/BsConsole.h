// BloodLib - interface of bsConsole_sv64.dll (NCSoft server console window).
//
// The daemon does not link the DLL: in window mode it LoadLibrary()s "bsConsole_sv64.dll",
// resolves GetInterfaceVersion / CreateConsoleWindow / DestroyConsoleWindow and talks to the
// returned object through the vtable below. The declaration order of the virtual functions of
// IConsoleWindow IS the slot order of the original DLL's vtable (binary interface, 17 slots).
//
//   obj = CreateConsoleWindow(hModule);                 // only the module handle is passed
//   obj->Create(NULL, L"Blade&Soul Ranking Daemon", L"RankingDaemon", NULL, ExitCallback,
//               &reloadEnabled, &shutdownEnabled, NULL, HookStub);
//   ... obj->EnqueueLogRecord(&record) for every log record ...
//   obj->ShowRun();                                     // creates the window and runs its message loop
//   obj->Destroy();  DestroyConsoleWindow(obj);
#pragma once
#include "BloodLib.h"

namespace blood {

// The host's log record (class LogBuffer in LogBuffer.cpp). The DLL reads only these fields of
// it, at these offsets (original layout):
//     +0x00 vtable (slot 0 = destructor thunk)      +0x0C int  reference count
//     +0x18 embedded reference-count interface (vtable: slot 0 = AddRef, slot 1 = Release)
//     +0x78 int  log level                          +0x8C bool enabled (false -> record is ignored)
//     +0x8E wchar_t[0x7B8] formatted message, NUL-terminated
class LogBuffer;

class IConsoleWindow {
public:
    // NOTE: no C++ virtual destructor (it would occupy slot 0): the object is disposed of through
    // Destroy() / DestroyConsoleWindow(). The 17 methods below are slots 0x00 .. 0x80 of the
    // original vtable in this exact order.

    // +0x00. `title` is also the suffix of the registry key HKCU\Software\Bloodlust\<title>.
    // `exitCallback` is called when the user closes the window; `reloadEnabled` /
    // `shutdownEnabled` are the host's flags the toolbar buttons act on. Returns true.
    virtual bool Create(HINSTANCE hInstance, const wchar_t* title, const wchar_t* daemonName, void* callback1,
                        void (*exitCallback)(void), bool* reloadEnabled, bool* shutdownEnabled, void* param9,
                        void* hook) = 0;
    virtual void Destroy() = 0;                                           // +0x08
    virtual void ShowRun() = 0;                                           // +0x10 window + message loop
    virtual HWND GetHwnd() = 0;                                            // +0x18
    virtual void SetTitle(const wchar_t* title) = 0;                       // +0x20
    virtual void SetConnected(bool connected) = 0;                         // +0x28
    virtual void EnableConnect(bool enable) = 0;                           // +0x30
    virtual void EnableReload(bool enable) = 0;                            // +0x38
    virtual void EnableShutdown(bool enable) = 0;                          // +0x40
    virtual void Connect() = 0;                                            // +0x48
    virtual void Disconnect() = 0;                                         // +0x50
    virtual void SetStateText(const wchar_t* text) = 0;                    // +0x58 status bar
    virtual void SetBusyText(const wchar_t* text, UINT timeoutMs) = 0;     // +0x60
    virtual void ShowMessage(const wchar_t* text, UINT timeoutMs) = 0;     // +0x68
    virtual void EnqueueLogRecord(LogBuffer* record) = 0;                  // +0x70
    virtual void SetCounters(int a, int b, int c, int d, int e, int f) = 0;// +0x78
    virtual IConsoleWindow* ResetAndDestroy() = 0;                         // +0x80 (no caller in this daemon)

protected:
    IConsoleWindow() {}
    ~IConsoleWindow() {}
};

const wchar_t* const kConsoleDllName = L"bsConsole_sv64.dll";
const wchar_t* const kConsoleRequiredVersion = L"1";

// The three exports, resolved by ConsoleDll_Open().
struct ConsoleDll {
    HMODULE module;
    const wchar_t* (*GetInterfaceVersion)();
    IConsoleWindow* (*CreateConsoleWindow)(HMODULE module);
    void (*DestroyConsoleWindow)(IConsoleWindow* window);

    bool IsOpen() const { return module != NULL; }
};

// LoadLibrary + GetProcAddress of the three exports; false (and `dll` zeroed) if anything is missing.
bool ConsoleDll_Open(ConsoleDll* dll, const wchar_t* dllName = kConsoleDllName);
void ConsoleDll_Close(ConsoleDll* dll);

} // namespace blood
