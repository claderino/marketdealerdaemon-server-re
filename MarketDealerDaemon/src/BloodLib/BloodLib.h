// BloodLib - common definitions of the server framework ("PlatformBinary server 0.0.210").
//
// The original server framework lives in Program\Server\BloodLib (source\*.cpp) and is shared by
// the NCSoft server daemons. This reconstruction keeps the original source-file names, class
// names, log format strings, log levels, log line numbers and wire behaviour.
#pragma once
// Windows headers: winsock2.h must come before windows.h, and windows.h must not pull in the
// Winsock 1 headers (WIN32_LEAN_AND_MEAN), otherwise a translation unit that happens to include
// <windows.h> first (e.g. through <sql.h>) would get conflicting definitions.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mstcpip.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "Log.h"

namespace blood {

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;

// Maximum size of a packet on the wire, including the leading u16 length word.
const int kMaxPacketSize = 4000;

// Every source file of the original passes its own name to LogWrite; log files show the base name.
// A reconstruction source file declares it with SOURCE_FILE("Name.cpp") and logs with LOG().
#define SOURCE_FILE(name) static const wchar_t* const kSourceFile = L##name

// LOG(level, line, format, tag, function, values...) - same arguments as the original's
//     LogWrite(level, __FILE__, __LINE__, format, tag, __FUNCTION__, values...)
// `line` is the ORIGINAL source line number so logs stay comparable line by line.
#define LOG(level, line, ...) blood::LogWrite((level), kSourceFile, (line), __VA_ARGS__)
// LOG0(level, line, format, tag, function, errorCode, values...) - the original LogWrite0:
// appends ", error: <code>, msg: <system message>" to the formatted text.
#define LOG0(level, line, ...) blood::LogWrite0((level), kSourceFile, (line), __VA_ARGS__)

// The original's "== CRASH ==" assertions are fatal:
//     LogWrite(0, file, line, "== CRASH == ...")      record in the log
//     Assert_FailW(file, line, msg, args...)          queues an alert (AlertSender)
//     Assert_FailA(file, line, msg, args...)          RaiseException(0xC000FFFF) -> crash handler -> process ends
// The message normally starts with "== CRASH == ". Usage:
//     CRASH(602, L"== CRASH == [%s], %s; handle packet failed; invalid parameter", tag, func);
#define CRASH(line, ...)                                                                      \
    do {                                                                                      \
        blood::LogWrite(blood::LogError, kSourceFile, (line), __VA_ARGS__);                   \
        blood::Assert_FailW(kSourceFile, (line), __VA_ARGS__);                                \
        blood::Assert_FailA(kSourceFile, (line), __VA_ARGS__);                                \
    } while (0)
// Same without the log record (the original uses it for a few asserts that only alert).
#define CRASH_NOLOG(line, ...)                                    \
    do {                                                          \
        blood::Assert_FailW(kSourceFile, (line), __VA_ARGS__);    \
        blood::Assert_FailA(kSourceFile, (line), __VA_ARGS__);    \
    } while (0)

// Queues an alert record (source file, line, formatted text) for the alert sender.
void Assert_FailW(const wchar_t* file, int line, const wchar_t* fmt, ...);
// Raises the fatal "user assert" exception (0xC000FFFF); does not return.
void Assert_FailA(const wchar_t* file, int line, const wchar_t* fmt, ...);
// Fatal exception code of a failed assertion.
const u32 kAssertExceptionCode = 0xC000FFFF;
// Receives (file, line, format, args) of every failed assertion (AlertSender::enqueue).
typedef void (*AssertFailHandler)(const wchar_t* file, int line, const wchar_t* fmt, va_list args);
void SetAssertFailHandler(AssertFailHandler handler);

// ---------------------------------------------------------------------------------------------
// Reference-counted object (original: RefCntObject). The creator owns one reference; the object
// destroys itself when the last reference is released. AddRef/Release are atomic.
// ---------------------------------------------------------------------------------------------
class RefCntObject {
public:
    virtual ~RefCntObject() {}
    void AddRef() { InterlockedIncrement(&refs_); }
    // Drops one reference; the object destroys itself on the last one (calls Destroy()).
    void Release();
    long RefCount() const { return refs_; }

protected:
    RefCntObject() : refs_(1) {}
    // How a nameless object is disposed of. Default: "delete this". Pooled classes override it.
    virtual void Destroy() { delete this; }

private:
    volatile long refs_;
};

// Log with a system error message (original LogWrite0).
void LogWrite0(int level, const wchar_t* file, int line, const wchar_t* fmt, ...);

// Milliseconds since the daemon started (original: GetTickCount64() - base tick). Used for all
// "idle time" values in log records. Implemented by Daemon.cpp.
u64 DaemonMillis();

// Points (x, y) of the original: utilities used by several modules --------------------------------
const wchar_t* IpToWideString(u32 ipv4NetworkOrder);   // Network.cpp: "a.b.c.d" in a thread-local buffer

} // namespace blood
