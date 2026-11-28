// BloodLib - central logging entry (original: source\Log.cpp).
#include "BloodLib.h"

SOURCE_FILE("Log.cpp");

namespace blood {

// The original's level-name table (.rdata 0x9E280). Levels 6..11 are "undef", 12 has no name.
const wchar_t* LogLevelName(int level) {
    static const wchar_t* const kNames[12] = {
        L"error", L"debug", L"trace", L"notice", L"resource", L"archive",
        L"undef", L"undef", L"undef", L"undef", L"undef", L"undef"
    };
    if (level < 0) return L"";
    if (level >= 12) return L"";
    return kNames[level];
}

// The single daemon-wide log object (sub_2BAB0 stores it in the daemon).
static Log* g_log = NULL;
Log* TheLog() { return g_log; }

struct Log::Impl {
    CRITICAL_SECTION lock;
    LogMedia* media[9];
    int count;
    Impl() : count(0) {
        memset(media, 0, sizeof(media));
        InitializeCriticalSectionAndSpinCount(&lock, 4000);
    }
    ~Impl() { DeleteCriticalSection(&lock); }
};

Log::Log() : enabled(true), impl_(new Impl) {
    memset(levelCount, 0, sizeof(levelCount));
}

Log::~Log() {
    if (g_log == this) g_log = NULL;
    Flush();
    delete impl_;
    impl_ = NULL;
}

bool Log::Init() {
    g_log = this;
    return true;
}

bool Log::AddMedia(LogMedia* media) {
    if (!media) return false;
    Impl* p = impl_;
    EnterCriticalSection(&p->lock);
    bool ok = false;
    if (p->count < 9) {
        p->media[p->count++] = media;
        unsigned levels = media->Levels();
        for (int i = 0; i < LogLevelCount; ++i) {
            if (levels & (1u << i)) ++levelCount[i];
        }
        ok = true;
    }
    LeaveCriticalSection(&p->lock);
    return ok;
}

void Log::Flush() {
    Impl* p = impl_;
    EnterCriticalSection(&p->lock);
    for (int i = 0; i < p->count; ++i) {
        if (p->media[i]) p->media[i]->Flush();
    }
    LeaveCriticalSection(&p->lock);
}

void Log::FlushAndStop() {
    Flush();
    enabled = false;
}

void Log::SignalFlush() {
    Flush();
}

void LogWriteV(int level, const wchar_t* file, int line, const wchar_t* fmt, va_list args) {
    Log* log = TheLog();
    // The original returns immediately when nothing accepts this level (sub_2BE80).
    if (!log || !log->enabled || level < 0 || level >= LogLevelCount || log->levelCount[level] <= 0)
        return;

    // The original's LogWrite is (level, file, line, fmt, ...): the tag and function name are
    // simply the first two varargs of formats that start with "[%s], %s; ". Peek at the format to
    // record them in the LogBuffer metadata (the console DLL reads fixed offsets), without
    // consuming them from the list used for formatting.
    va_list metadata;
    va_copy(metadata, args);
    const wchar_t* tag = NULL;
    const wchar_t* func = NULL;
    if (fmt && wcsncmp(fmt, L"[%s]", 4) == 0) {
        tag = va_arg(metadata, const wchar_t*);
        func = va_arg(metadata, const wchar_t*);
    }
    va_end(metadata);

    LogBuffer* record = new LogBuffer;
    record->SetRecord(level, file, line, tag, func);
    if (fmt) {
        // Most original records spell out their tag/function as the leading [%s], %s fields.
        // A few reconstruction helpers use a fixed tag and pass tag/function only as metadata.
        va_list formatArgs;
        va_copy(formatArgs, args);
        if (!wcsstr(fmt, L"[%s]")) {
            (void)va_arg(formatArgs, const wchar_t*);
            (void)va_arg(formatArgs, const wchar_t*);
        }
        if (vswprintf_s(record->text, 0x7B8, fmt, formatArgs) < 0) record->text[0x7B7] = L'\0';
        va_end(formatArgs);
    } else {
        record->text[0] = L'\0';
    }

    Log::Impl* p = log->impl_;
    bool needFlush = false;
    EnterCriticalSection(&p->lock);
    for (int i = 0; i < p->count; ++i) {
        LogMedia* m = p->media[i];
        if (m && (m->Levels() & (1u << level))) {
            if (!m->WriteRecord(record)) needFlush = true;
        }
    }
    LeaveCriticalSection(&p->lock);
    record->Release();
    if (needFlush) log->Flush();
}

void LogWrite(int level, const wchar_t* file, int line, const wchar_t* fmt,
               const wchar_t* tag, const wchar_t* func, ...) {
    // MSVC x64 ABI: `tag`, `func` and the variable arguments occupy consecutive 8-byte stack
    // slots, so &tag is the va_list of (tag, func, ...) - the original's idiom.
    (void)func;
    LogWriteV(level, file, line, fmt, (va_list)(void*)&tag);
}

void LogWrite0(int level, const wchar_t* file, int line, const wchar_t* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    DWORD code = va_arg(ap, DWORD);      // LOG0: error code is the first value
    wchar_t body[0x800];
    if (vswprintf_s(body, 0x800, fmt ? fmt : L"", ap) < 0) body[0x7FF] = L'\0';
    va_end(ap);

    wchar_t sysMsg[512];
    sysMsg[0] = L'\0';
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL,
                   code, 0, sysMsg, 512, NULL);
    for (wchar_t* p = sysMsg; *p; ++p) {
        if (*p == L'\r' || *p == L'\n') { *p = L' '; }
    }
    wchar_t full[0x1000];
    if (swprintf_s(full, 0x1000, L"%s, error: %d, msg: %s", body, (int)code, sysMsg) < 0)
        full[0xFFF] = L'\0';
    LogWrite(level, file, line, L"%s", L"", L"LogWrite0", full);
}

} // namespace blood
