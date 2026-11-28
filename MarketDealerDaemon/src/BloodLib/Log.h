// BloodLib - logging interface (original: Program\Server\BloodLib\source\Log.cpp, LogBuffer.cpp,
// LogMedia.cpp, LogFile.cpp).
//
// Every diagnostic of the original server goes through one variadic entry point:
//
//     LogWrite(level, __FILE__, __LINE__, format, tag, __FUNCTION__, args...)
//
// A record is written as     <file>,<line>,(<level>),<message>
// e.g.  GamePacketHandler.cpp,70,(debug),[game], HandleRankingGame_HelloReq; decomposed packet, ...
// (most message formats start with "[%s], %s; " whose first two arguments are the tag and the
// function name, so the prefix is in fact produced by the message format itself).
//
// The reconstruction keeps the ORIGINAL file names, line numbers, tags and function names in its
// log calls so that its logs are comparable line by line with the original's.
#pragma once
#include <stdarg.h>
#include <wchar.h>
#include <windows.h>

namespace blood {

class LogBuffer;

// The level is an index into the name table at .rdata 0x9E280 of the original:
//   [0] L"error"  [1] L"debug"  [2] L"trace"  [3] L"notice"
// (verified against the real logs: "Db.cpp,186,(error)", "GamePacketHandler.cpp,70,(debug)",
//  "GameChannel.cpp,128,(notice)").
enum LogLevel {
    LogError = 0,    // 0  printed as "(error)"   - also used for every "== CRASH ==" assert
    LogDebug = 1,    // 1  printed as "(debug)"
    LogTrace = 2,    // 2  printed as "(trace)"
    LogNotice = 3,   // 3  printed as "(notice)"
    LogLevelCount = 4
};

// Name printed between parentheses.
const wchar_t* LogLevelName(int level);

// Core writer: `args` is positioned at the tag (tag, function name, format arguments...).
void LogWriteV(int level, const wchar_t* file, int line, const wchar_t* fmt, va_list args);

// The entry point (out of line: it reinterprets its own stack parameters, see Log.cpp).
void LogWrite(int level, const wchar_t* file, int line, const wchar_t* fmt,
              const wchar_t* tag, const wchar_t* func, ...);

// ---------------------------------------------------------------------------------------------
// The formatted log record (original: LogBuffer.cpp). Its first 0x8E bytes are a BINARY INTERFACE
// with bsConsole_sv64.dll (see BsConsole.h / REPORT_bsConsole.md 3.5): the DLL reads the embedded
// interface at +0x18 and the message at +0x8E directly, possibly on its GUI thread. Do not move or
// resize any of the fields below; the extra fields used by our media come after the message.
// ---------------------------------------------------------------------------------------------
class ILogBufferRef {
public:
    // Slot 0 = AddRef (returns the new count so the console DLL's truth test succeeds),
    // slot 1 = Release, slot 2 = level (1..5, the range the DLL accepts), slot 3 = enabled.
    virtual int AddRef() = 0;
    virtual void Release() = 0;
    virtual int GetLevel() = 0;
    virtual bool IsEnabled() = 0;
protected:
    ILogBufferRef() {}
    ~ILogBufferRef() {}
};

class LogBuffer {
public:
    // ---- fields shared with bsConsole_sv64.dll (exact original offsets) ----
    void* vt;                            // +0x00 vtable, slot 0 = destructor thunk
    int sizeTag;                         // +0x08 0x10A (original size tag)
    int refCount;                        // +0x0C reference count
    unsigned char reserved10[8];         // +0x10 .. +0x17
    ILogBufferRef* iface;                // +0x18 embedded AddRef/Release interface
    unsigned char reserved20[0x50];      // +0x20 .. +0x6F (RefCnt history etc.)
    // UNVERIFIED: the brief says "16 bytes" at +0x70, but +0x78 must hold the level: only 8 bytes
    // can be flags without overlapping it. Keep the documented offsets of all later fields.
    unsigned char enabledFlags[8];       // +0x70 per-tag enabled flags (8 usable bytes)
    int level;                           // +0x78 log level
    int reserved7C;                      // +0x7C
    const wchar_t* tag;                  // +0x80 tag ("[rankingd]")
    // REPORT_bsConsole calls +0x88 the function name, but that would overlap the +0x8C enabled
    // byte; REPORT_daemon 3.4 has the original line number here. Keep the original layout - the
    // console DLL never reads either field.
    int line;                            // +0x88 original source line number
    bool enabled;                        // +0x8C record is visible to the console DLL
    unsigned char reserved8D[1];         // +0x8D
    wchar_t text[0x7B8];                 // +0x8E formatted message, NUL terminated

    // ---- fields used by our own media (not part of the DLL interface) ----
    const wchar_t* func;                 // function name (record +0x88 in the newer build)
    const wchar_t* file;                 // source file name (base name is taken when writing)
    SYSTEMTIME stamp;                    // local time of the record

    LogBuffer();
    ~LogBuffer();
    void AddRef();
    void Release();
    void SetRecord(int lvl, const wchar_t* sourceFile, int sourceLine,
                   const wchar_t* recordTag, const wchar_t* function);

private:
    struct EmbeddedRef;
    EmbeddedRef* embedded_;              // object behind iface (kept alive by this LogBuffer)
    LogBuffer(const LogBuffer&);
    LogBuffer& operator=(const LogBuffer&);
};

// ---------------------------------------------------------------------------------------------
// Log media (original: LogMedia / LogFile / the console objects). LogWrite formats a record into
// a thread-local buffer and hands it to every media registered for the record's level; a medium
// may queue records and flush them later (the log thread signals/flushes once per second).
// ---------------------------------------------------------------------------------------------
class LogMedia {
public:
    LogMedia();
    virtual ~LogMedia() {}
    // Writes (or queues) one complete record. `timestamp` is "YYYY/MM/DD-HH:MM:SS.mmm" (local time),
    // `text` is the formatted message without the record prefix. Returns false when the medium
    // wants a flush.
    virtual bool WriteLog(int level, const wchar_t* timestamp, const wchar_t* file, int line, const wchar_t* text) = 0;
    virtual void Flush() {}
    // Levels the medium accepts: bit mask (1 << level).
    virtual unsigned Levels() const { return 0xF; }
    // A medium that needs the original record (bsConsole) overrides this. The default builds the
    // textual record from the LogBuffer and forwards it to WriteLog().
    virtual bool WriteRecord(LogBuffer* record);

protected:
    // The standard media queue (original LogMedia::addRecord / flushQueue): owned records are kept
    // until the next flush so that log I/O never happens on the logging thread.
    bool AddRecord(LogBuffer* record);
    void FlushQueue();
    struct QueueNode { LogBuffer* record; QueueNode* next; };
    QueueNode* queueHead_;
    QueueNode* queueTail_;
    CRITICAL_SECTION queueLock_;
};

class Log {
public:
    Log();
    ~Log();

    bool Init();                                   // sub_2BAB0
    bool AddMedia(LogMedia* media);                // sub_2BBC0
    void FlushAndStop();                           // sub_2BC90
    void SignalFlush();                            // sub_2BCD0
    void Flush();                                  // flush all media (log thread / shutdown)

    bool enabled;
    int levelCount[LogLevelCount];

    friend void LogWriteV(int level, const wchar_t* file, int line, const wchar_t* fmt, va_list args);

private:
    Log(const Log&);
    Log& operator=(const Log&);
    struct Impl;
    Impl* impl_;
};

// The daemon-wide log object (owned by Daemon.cpp; NULL before Daemon::start).
Log* TheLog();

// File medium (original: LogFile.cpp): writes to <logPath>\<name>(<start time>,<pid>)<date>-<hour>.log
class LogFile : public LogMedia {
public:
    LogFile(const wchar_t* tag, const wchar_t* logPath, time_t startTime, unsigned pid);
    virtual ~LogFile();

    bool WriteLog(int level, const wchar_t* timestamp, const wchar_t* file, int line, const wchar_t* text) override;
    void Flush() override;

private:
    LogFile(const LogFile&);
    LogFile& operator=(const LogFile&);
    struct Impl;
    Impl* impl_;
};

} // namespace blood
