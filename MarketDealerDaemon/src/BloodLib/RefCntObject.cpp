// BloodLib - reference counting and fatal assertions (original: RefCntObject.cpp/.h, the assert
// helpers of AlertSender.cpp / CrashHandler.cpp).
//
// Original behaviour:
//   RefCnt_AddRef / RefCnt_Release assert that the counter is >= 1; the object is destroyed
//   ("virtual +8") when the last reference is released.
//   Assert_FailW queues an alert record, Assert_FailA raises 0xC000FFFF ("USER_ASSERT_FAILED"),
//   signals the daemon stop event and waits a moment; the unhandled-exception filter of the crash
//   handler then writes the dump/report and the process ends.
#include "BloodLib.h"

SOURCE_FILE("RefCntObject.cpp");

namespace blood {

// Set by the daemon when the alert sender is available (AlertSender::enqueue).
static AssertFailHandler g_assertHandler = NULL;

void SetAssertFailHandler(AssertFailHandler handler) { g_assertHandler = handler; }

void RefCntObject::Release() {
    LONG refs = InterlockedDecrement(&refs_);
    if (refs == 0) {
        Destroy();
    } else if (refs < 0) {
        // RefCntObject.h,167: releasing an object that has no reference left
        CRASH_NOLOG(0xa7, L"== CRASH == [ref obj], cannot remove reference count, this:0x%p, ref:%d, tag:0x%08x, file:%s, line:%d",
                    this, refs, 0u, kSourceFile, __LINE__);
    }
}

void Assert_FailW(const wchar_t* file, int line, const wchar_t* fmt, ...) {
    if (g_assertHandler) {
        va_list ap;
        va_start(ap, fmt);
        g_assertHandler(file, line, fmt, ap);
        va_end(ap);
    }
}

void Assert_FailA(const wchar_t* file, int line, const wchar_t* fmt, ...) {
    wchar_t text[0x208];
    va_list ap;
    va_start(ap, fmt);
    if (vswprintf_s(text, 0x208, fmt ? fmt : L"", ap) < 0) text[0x207] = 0;
    va_end(ap);

    ULONG_PTR info[3] = { (ULONG_PTR)file, (ULONG_PTR)line, (ULONG_PTR)text };
    RaiseException(kAssertExceptionCode, EXCEPTION_MAXIMUM_PARAMETERS, 3, info);
    // Never reached unless a debugger or a handler swallowed the exception.
    Sleep(1000);
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(kAssertExceptionCode));
}

} // namespace blood
