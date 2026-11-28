// BloodLib - unhandled exception filter (original: source\CrashHandler.cpp).
// Writes a text report and minidumps into <log path>\fatal\; dbghelp.dll is loaded at run time.
#include "BloodLib.h"
#include "Daemon.h"
#include <time.h>
#include <dbghelp.h>

SOURCE_FILE("CrashHandler.cpp");

#pragma comment(lib, "dbghelp.lib")

namespace blood {

typedef BOOL (WINAPI *PFN_SymInitialize)(HANDLE, PSTR, BOOL);
typedef BOOL (WINAPI *PFN_SymCleanup)(HANDLE);
typedef BOOL (WINAPI *PFN_StackWalk64)(DWORD, HANDLE, HANDLE, STACKFRAME64*, void*, void*,
                                       void*, void*, void*);
typedef void* (WINAPI *PFN_SymFunctionTableAccess64)(HANDLE, DWORD64);
typedef DWORD64 (WINAPI *PFN_SymGetModuleBase64)(HANDLE, DWORD64);
typedef BOOL (WINAPI *PFN_SymGetSymFromAddr64)(HANDLE, DWORD64, PDWORD64, void*);
typedef BOOL (WINAPI *PFN_SymGetLineFromAddr64)(HANDLE, DWORD64, PDWORD, void*);
typedef DWORD (WINAPI *PFN_SymGetOptions)(void);
typedef DWORD (WINAPI *PFN_SymSetOptions)(DWORD);
typedef BOOL (WINAPI *PFN_MiniDumpWriteDump)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                                             PMINIDUMP_EXCEPTION_INFORMATION, void*, void*);

namespace {
struct DbgHelpApi {
    HMODULE module;
    PFN_SymInitialize SymInitialize;
    PFN_SymCleanup SymCleanup;
    PFN_StackWalk64 StackWalk64;
    PFN_SymFunctionTableAccess64 SymFunctionTableAccess64;
    PFN_SymGetModuleBase64 SymGetModuleBase64;
    PFN_SymGetSymFromAddr64 SymGetSymFromAddr64;
    PFN_SymGetLineFromAddr64 SymGetLineFromAddr64;
    PFN_SymGetOptions SymGetOptions;
    PFN_SymSetOptions SymSetOptions;
    PFN_MiniDumpWriteDump MiniDumpWriteDump;
    DbgHelpApi() : module(NULL), SymInitialize(NULL), SymCleanup(NULL), StackWalk64(NULL),
        SymFunctionTableAccess64(NULL), SymGetModuleBase64(NULL), SymGetSymFromAddr64(NULL),
        SymGetLineFromAddr64(NULL), SymGetOptions(NULL), SymSetOptions(NULL), MiniDumpWriteDump(NULL) {}
} g_dbg;

wchar_t g_fatalDir[MAX_PATH];
CRITICAL_SECTION g_crashLock;
LPTOP_LEVEL_EXCEPTION_FILTER g_oldFilter = NULL;
int g_dumpFlags = 0x105;
int g_reportFlags = 3;
bool g_enabled = false;
bool g_initialized = false;
bool g_filterInstalled = false;

void MakeDirs(const wchar_t* path) {
    wchar_t dir[MAX_PATH];
    wcscpy_s(dir, MAX_PATH, path);
    for (wchar_t* p = dir + 1; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            wchar_t save = *p;
            *p = L'\0';
            CreateDirectoryW(dir, NULL);
            *p = save;
        }
    }
    CreateDirectoryW(dir, NULL);
}

const char* ExceptionName(DWORD code) {
    switch (code) {
    case 0xC0000005: return "ACCESS_VIOLATION";
    case 0xC0000006: return "IN_PAGE_ERROR";
    case 0xC0000008: return "INVALID_HANDLE";
    case 0xC000001D: return "ILLEGAL_INSTRUCTION";
    case 0xC0000025: return "NONCONTINUABLE_EXCEPTION";
    case 0xC00000FD: return "STACK_OVERFLOW";
    case 0xC0000135: return "DLL_NOT_FOUND";
    case 0xC000FFFF: return "USER_ASSERT_FAILED";
    default: return "?";
    }
}

void WriteText(HANDLE h, const char* text, int len) {
    if (!h || h == INVALID_HANDLE_VALUE || !text) return;
    DWORD written = 0;
    WriteFile(h, text, (DWORD)(len >= 0 ? len : (int)strlen(text)), &written, NULL);
}
void WriteLine(HANDLE h, const char* fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf_s(buf, 2048, fmt, ap);
    va_end(ap);
    if (n < 0) { buf[2047] = 0; n = 2047; }
    WriteText(h, buf, n);
}

void WriteRegisters(HANDLE h, CONTEXT* ctx) {
    if (!ctx) return;
    WriteText(h, "\r\n\r\nRegisters:\r\n", -1);
#ifdef _M_X64
    WriteLine(h, "RAX=%016I64X RBX=%016I64X RCX=%016I64X RDX=%016I64X\r\n",
              (u64)ctx->Rax, (u64)ctx->Rbx, (u64)ctx->Rcx, (u64)ctx->Rdx);
    WriteLine(h, "RSI=%016I64X RDI=%016I64X RBP=%016I64X RSP=%016I64X\r\n",
              (u64)ctx->Rsi, (u64)ctx->Rdi, (u64)ctx->Rbp, (u64)ctx->Rsp);
    WriteLine(h, "R8 =%016I64X R9 =%016I64X R10=%016I64X R11=%016I64X\r\n",
              (u64)ctx->R8, (u64)ctx->R9, (u64)ctx->R10, (u64)ctx->R11);
    WriteLine(h, "R12=%016I64X R13=%016I64X R14=%016I64X R15=%016I64X\r\n",
              (u64)ctx->R12, (u64)ctx->R13, (u64)ctx->R14, (u64)ctx->R15);
#endif
}

void WriteCallStacks(HANDLE h, EXCEPTION_POINTERS* ep) {
    WriteText(h, "\r\n\r\nCall Stacks:\r\n", -1);
    if (!g_dbg.StackWalk64) return;
    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 frame;
    memset(&frame, 0, sizeof(frame));
    frame.AddrPC.Offset = ctx.Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx.Rsp;
    frame.AddrStack.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx.Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;
    HANDLE process = GetCurrentProcess();
    HANDLE thread = GetCurrentThread();
    for (int i = 0; i < 128; ++i) {
        if (!g_dbg.StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame, &ctx,
                               NULL, g_dbg.SymFunctionTableAccess64, g_dbg.SymGetModuleBase64, NULL))
            break;
        WriteLine(h, "0x%016I64X\r\n", (u64)frame.AddrPC.Offset);
        char symBuf[sizeof(SYMBOL_INFO) + 512];
        memset(symBuf, 0, sizeof(symBuf));
        SYMBOL_INFO* sym = (SYMBOL_INFO*)symBuf;
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 511;
        DWORD64 displacement = 0;
        if (g_dbg.SymGetSymFromAddr64 && g_dbg.SymGetSymFromAddr64(process, frame.AddrPC.Offset,
                                                                  &displacement, sym)) {
            WriteLine(h, "  %s() + %I64d byte(s)\r\n", sym->Name, (i64)displacement);
        }
        IMAGEHLP_LINE64 line;
        memset(&line, 0, sizeof(line));
        line.SizeOfStruct = sizeof(line);
        DWORD lineDisp = 0;
        if (g_dbg.SymGetLineFromAddr64 && g_dbg.SymGetLineFromAddr64(process, frame.AddrPC.Offset,
                                                                    &lineDisp, &line)) {
            WriteLine(h, "\r\n\t{%s, line %d}", line.FileName, line.LineNumber);
        }
        WriteText(h, "\r\n\r\n", -1);
        if (!frame.AddrFrame.Offset) break;
    }
}

void WriteDump(const wchar_t* path, MINIDUMP_TYPE flags, EXCEPTION_POINTERS* ep) {
    if (!g_dbg.MiniDumpWriteDump) return;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    MINIDUMP_EXCEPTION_INFORMATION info;
    info.ThreadId = GetCurrentThreadId();
    info.ExceptionPointers = ep;
    info.ClientPointers = FALSE;
    g_dbg.MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), h, flags, &info, NULL, NULL);
    CloseHandle(h);
}

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep) {
    EnterCriticalSection(&g_crashLock);
    SetUnhandledExceptionFilter(g_oldFilter);
    Log* log = TheLog();
    if (log) log->SignalFlush();

    DWORD code = ep ? ep->ExceptionRecord->ExceptionCode : 0;
    if (code == STATUS_STACK_OVERFLOW) {
        OutputDebugStringW(L"***************************************\n");
        OutputDebugStringW(L"** EXCEPTION_STACK_OVERFLOW occurred **\n");
        OutputDebugStringW(L"***************************************\n");
    }

    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t ts[64];
    swprintf_s(ts, 64, L"%04d%02d%02d-%02d%02d%02d", st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond);
    wchar_t base[MAX_PATH];
    swprintf_s(base, MAX_PATH, L"%sMain(%d),%s", L"rankingd", (int)GetCurrentThreadId(), ts);
    wchar_t reportPath[MAX_PATH];
    wchar_t tinyPath[MAX_PATH];
    wchar_t dumpPath[MAX_PATH];
    swprintf_s(reportPath, MAX_PATH, L"%s%s.log", g_fatalDir, base);
    swprintf_s(tinyPath, MAX_PATH, L"%s%s,tiny.dmp", g_fatalDir, base);
    swprintf_s(dumpPath, MAX_PATH, L"%s%s.dmp", g_fatalDir, base);
    MakeDirs(g_fatalDir);

    if (g_reportFlags & 4) {
        if (g_dumpFlags & 2) WriteDump(tinyPath, (MINIDUMP_TYPE)1, ep);
        WriteDump(dumpPath, (MINIDUMP_TYPE)g_dumpFlags, ep);
    }

    HANDLE h = CreateFileW(reportPath, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS,
                           FILE_FLAG_WRITE_THROUGH, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        SetFilePointer(h, 0, NULL, FILE_END);
        char timeText[64];
        struct tm local;
        __time64_t t = _time64(NULL);
        _localtime64_s(&local, &t);
        strftime(timeText, sizeof(timeText), "%Y/%m/%d %H:%M:%S", &local);
        WriteLine(h, "Time: %s\r\n", timeText);
        WriteLine(h, "Code: %s [%08X]\r\n", ExceptionName(code), code);
        WriteLine(h, "Address: %016p %s [%04X:%016I64X]\r\n",
                  ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : NULL,
                  "?", 0, ep && ep->ExceptionRecord ?
                  (u64)ep->ExceptionRecord->ExceptionAddress : 0);
        if (code == kAssertExceptionCode && ep && ep->ExceptionRecord->NumberParameters >= 3) {
            WriteLine(h, "Assert Failed: %S, %d\r\n",
                      (wchar_t*)ep->ExceptionRecord->ExceptionInformation[0],
                      (int)ep->ExceptionRecord->ExceptionInformation[1]);
            WriteLine(h, "Assert Description: %S\r\n",
                      (wchar_t*)ep->ExceptionRecord->ExceptionInformation[2]);
        } else if (code == 0xC0000005 && ep && ep->ExceptionRecord->NumberParameters >= 2) {
            WriteLine(h, "Access Violataion: %s 0x%Ix\r\n",
                      ep->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
                      ep->ExceptionRecord->ExceptionInformation[1]);
        }
        if (g_reportFlags & 1) WriteRegisters(h, ep ? ep->ContextRecord : NULL);
        if (g_reportFlags & 2) WriteCallStacks(h, ep);
        CloseHandle(h);
    }
    if (g_dbg.SymCleanup) g_dbg.SymCleanup(GetCurrentProcess());
    if (g_dbg.module) { FreeLibrary(g_dbg.module); memset(&g_dbg, 0, sizeof(g_dbg)); }
    LeaveCriticalSection(&g_crashLock);
    return EXCEPTION_EXECUTE_HANDLER;
}

LONG CALLBACK VectoredHandler(EXCEPTION_POINTERS*) {
    // The original registers a vectored handler as well; it never handles the exception, so the
    // unhandled filter above still writes the report.
    return EXCEPTION_CONTINUE_SEARCH;
}

} // anonymous namespace

bool CrashHandler_Init(const wchar_t* logPath, int dumpType) {
    if (!g_initialized) {
        InitializeCriticalSectionAndSpinCount(&g_crashLock, 4000);
        g_initialized = true;
    }
    wchar_t path[MAX_PATH];
    if (logPath && logPath[0]) {
        wcscpy_s(path, MAX_PATH, logPath);
        swprintf_s(g_fatalDir, MAX_PATH, L"%s\\fatal\\", path);
    } else {
        wcscpy_s(g_fatalDir, MAX_PATH, L".\\fatal\\");
    }
    if (dumpType < 0) {
        g_dumpFlags = 5;
        g_reportFlags = 3;                 // registers + call stacks, no dump bit
    } else if (dumpType == 2) {
        g_dumpFlags = 0x147;
        g_reportFlags = 7;                 // .dmp and ,tiny.dmp
    } else {
        g_dumpFlags = 0x105;
        g_reportFlags = 7;                 // .dmp only
    }

    if (!g_dbg.module) g_dbg.module = LoadLibraryW(L"dbghelp.dll");
    if (g_dbg.module) {
        g_dbg.SymInitialize = (PFN_SymInitialize)GetProcAddress(g_dbg.module, "SymInitialize");
        g_dbg.SymCleanup = (PFN_SymCleanup)GetProcAddress(g_dbg.module, "SymCleanup");
        g_dbg.StackWalk64 = (PFN_StackWalk64)GetProcAddress(g_dbg.module, "StackWalk64");
        g_dbg.SymFunctionTableAccess64 = (PFN_SymFunctionTableAccess64)GetProcAddress(g_dbg.module, "SymFunctionTableAccess64");
        g_dbg.SymGetModuleBase64 = (PFN_SymGetModuleBase64)GetProcAddress(g_dbg.module, "SymGetModuleBase64");
        g_dbg.SymGetSymFromAddr64 = (PFN_SymGetSymFromAddr64)GetProcAddress(g_dbg.module, "SymGetSymFromAddr64");
        g_dbg.SymGetLineFromAddr64 = (PFN_SymGetLineFromAddr64)GetProcAddress(g_dbg.module, "SymGetLineFromAddr64");
        g_dbg.SymGetOptions = (PFN_SymGetOptions)GetProcAddress(g_dbg.module, "SymGetOptions");
        g_dbg.SymSetOptions = (PFN_SymSetOptions)GetProcAddress(g_dbg.module, "SymSetOptions");
        g_dbg.MiniDumpWriteDump = (PFN_MiniDumpWriteDump)GetProcAddress(g_dbg.module, "MiniDumpWriteDump");
        if (g_dbg.SymSetOptions && g_dbg.SymGetOptions)
            g_dbg.SymSetOptions(g_dbg.SymGetOptions() | 0x14);
        if (g_dbg.SymInitialize) g_dbg.SymInitialize(GetCurrentProcess(), NULL, TRUE);
    }
    if (!g_filterInstalled) {
        g_oldFilter = SetUnhandledExceptionFilter(CrashFilter);
        AddVectoredExceptionHandler(0, VectoredHandler);
        g_filterInstalled = true;
    }
    g_enabled = true;
    return true;
}

} // namespace blood
