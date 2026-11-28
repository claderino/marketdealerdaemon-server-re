// BloodLib - rotating file log medium (original: source\LogFile.cpp).
// Filename: <tag>(<start YYYYMMDD-HHMMSS>,<pid>)<YYYYMMDD-HH>.log  (hourly rotation by default).
#include "BloodLib.h"
#include <time.h>

SOURCE_FILE("LogFile.cpp");

namespace blood {

namespace {

void EnsureDirectory(const wchar_t* path) {
    if (!path || !*path) return;
    wchar_t dir[MAX_PATH];
    size_t n = wcslen(path);
    if (n >= MAX_PATH) n = MAX_PATH - 1;
    memcpy(dir, path, n * sizeof(wchar_t));
    dir[n] = L'\0';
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

} // anonymous namespace

struct LogFile::Impl {
    wchar_t* tag;
    wchar_t* logPath;
    wchar_t base[256];
    wchar_t currentName[MAX_PATH];
    wchar_t* buffer;
    size_t used;
    size_t capacity;
    int rotationMode;
    CRITICAL_SECTION lock;

    Impl(const wchar_t* tag_, const wchar_t* path, time_t start, unsigned pid)
        : tag(NULL), logPath(NULL), buffer(NULL), used(0), capacity(0x2000), rotationMode(2) {
        size_t n = wcslen(tag_ ? tag_ : L"log") + 1;
        tag = new wchar_t[n];
        wcscpy_s(tag, n, tag_ ? tag_ : L"log");
        n = wcslen(path ? path : L".") + 1;
        logPath = new wchar_t[n];
        wcscpy_s(logPath, n, path ? path : L".");
        buffer = new wchar_t[capacity];
        memset(buffer, 0, capacity * sizeof(wchar_t));
        memset(base, 0, sizeof(base));
        memset(currentName, 0, sizeof(currentName));
        InitializeCriticalSectionAndSpinCount(&lock, 4000);

        __time64_t t = (__time64_t)(start ? start : time(NULL));
        struct tm tm;
        _localtime64_s(&tm, &t);
        swprintf_s(base, 256, L"%s(%04d%02d%02d-%02d%02d%02d,%05d)", tag,
                   tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                   tm.tm_hour, tm.tm_min, tm.tm_sec, (int)pid);
    }

    ~Impl() {
        DeleteCriticalSection(&lock);
        delete[] tag;
        delete[] logPath;
        delete[] buffer;
    }

    // Called with `lock` held.
    void FlushLocked() {
        if (!used) return;
        int bytes = WideCharToMultiByte(CP_UTF8, 0, buffer, (int)used, NULL, 0, NULL, NULL);
        if (bytes > 0 && currentName[0]) {
            char* data = new char[(size_t)bytes + 4];
            memset(data, 0, (size_t)bytes + 4);
            WideCharToMultiByte(CP_UTF8, 0, buffer, (int)used, data, bytes, NULL, NULL);
            EnsureDirectory(logPath);
            for (int attempt = 0; attempt < 100; ++attempt) {
                HANDLE h = CreateFileW(currentName, GENERIC_WRITE,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                       OPEN_ALWAYS,
                                       FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
                if (h != INVALID_HANDLE_VALUE) {
                    SetFilePointer(h, 0, NULL, FILE_END);
                    DWORD written = 0;
                    WriteFile(h, data, (DWORD)bytes, &written, NULL);
                    CloseHandle(h);
                    break;
                }
                Sleep(100);
            }
            delete[] data;
        }
        used = 0;
        if (buffer) buffer[0] = L'\0';
    }
};

LogFile::LogFile(const wchar_t* tag, const wchar_t* logPath, time_t startTime, unsigned pid)
    : impl_(new Impl(tag, logPath, startTime, pid)) {
}

LogFile::~LogFile() {
    Flush();
    delete impl_;
    impl_ = NULL;
}

void LogFile::Flush() {
    Impl* p = impl_;
    EnterCriticalSection(&p->lock);
    p->FlushLocked();
    LeaveCriticalSection(&p->lock);
}

bool LogFile::WriteLog(int level, const wchar_t* timestamp, const wchar_t* file, int line,
                       const wchar_t* text) {
    Impl* p = impl_;
    wchar_t lineBuf[0x900];
    // Record = timestamp + "file," + "line," + "(level)," + message + CRLF.
    int n = swprintf_s(lineBuf, 0x900, L"%s%s,%d,(%s),%s",
                       timestamp ? timestamp : L"", file ? file : L"", line,
                       LogLevelName(level), text ? text : L"");
    if (n < 0) return true;
    if (n + 2 > 0x900) n = 0x900 - 2;
    lineBuf[n] = L'\r';
    lineBuf[n + 1] = L'\n';
    size_t need = (size_t)n + 2; // include CRLF; the original writes no NUL between records
    if (need > 0x900) need = 0x900;

    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t rotation[80];
    if (p->rotationMode == 0) {
        swprintf_s(rotation, 80, L"%04d%02d%02d-%02d_%02d", now.wYear, now.wMonth, now.wDay,
                   now.wHour, (now.wMinute / 15) * 15);
    } else if (p->rotationMode == 1) {
        swprintf_s(rotation, 80, L"%04d%02d%02d-%02d_%02d", now.wYear, now.wMonth, now.wDay,
                   now.wHour, (now.wMinute / 30) * 30);
    } else if (p->rotationMode == 4) {
        swprintf_s(rotation, 80, L"%04d%02d%02d-%02d%02d%02d", now.wYear, now.wMonth,
                   now.wDay, now.wHour, now.wMinute, now.wSecond);
    } else {
        swprintf_s(rotation, 80, L"%04d%02d%02d-%02d", now.wYear, now.wMonth, now.wDay, now.wHour);
    }
    wchar_t name[MAX_PATH];
    swprintf_s(name, MAX_PATH, L"%s\\%s%s.log", p->logPath, p->base, rotation);

    EnterCriticalSection(&p->lock);
    if (wcscmp(name, p->currentName) != 0) {
        p->FlushLocked();           // flush the previous hour into its own file
        wcscpy_s(p->currentName, MAX_PATH, name);
    }
    while (p->capacity < p->used + need + 1) {
        wchar_t* bigger = new wchar_t[p->capacity * 2];
        memcpy(bigger, p->buffer, p->used * sizeof(wchar_t));
        delete[] p->buffer;
        p->buffer = bigger;
        p->capacity *= 2;
    }
    memcpy(p->buffer + p->used, lineBuf, need * sizeof(wchar_t));
    p->used += need;
    p->buffer[p->used] = L'\0';
    LeaveCriticalSection(&p->lock);
    return true;
}

} // namespace blood
