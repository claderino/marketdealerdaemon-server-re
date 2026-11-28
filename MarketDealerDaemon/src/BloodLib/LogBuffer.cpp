// BloodLib - thread-local formatted log record (original: source\LogBuffer.cpp).
// The first 0x8E bytes are the binary record layout bsConsole_sv64.dll reads in place.
#include "BloodLib.h"
#include <stddef.h>

SOURCE_FILE("LogBuffer.cpp");

namespace blood {

struct LogBuffer::EmbeddedRef : public ILogBufferRef {
    LogBuffer* owner;
    explicit EmbeddedRef(LogBuffer* b) : owner(b) {}
    int AddRef() override { return owner->AddRef(), owner->refCount; }
    void Release() override { owner->Release(); }
    // The console DLL accepts records whose level getter returns 1..5; the original's levels
    // 0..3 (error/debug/trace/notice) are mapped to 1..4 here.
    // UNVERIFIED: exact getter mapping in the original (Ghidra resolved it into unrelated code).
    int GetLevel() override { return owner->level + 1; }
    bool IsEnabled() override { return owner->enabled != 0; }
};

namespace {
struct LogBufferVtbl { void (*destroy)(LogBuffer*); };
void DestroyThunk(LogBuffer* b) { delete b; }
LogBufferVtbl kVtbl = { &DestroyThunk };
}

static_assert(offsetof(LogBuffer, sizeTag) == 0x08, "LogBuffer ABI");
static_assert(offsetof(LogBuffer, iface) == 0x18, "LogBuffer ABI");
static_assert(offsetof(LogBuffer, enabledFlags) == 0x70, "LogBuffer ABI");
static_assert(offsetof(LogBuffer, level) == 0x78, "LogBuffer ABI");
static_assert(offsetof(LogBuffer, tag) == 0x80, "LogBuffer ABI");
static_assert(offsetof(LogBuffer, enabled) == 0x8C, "LogBuffer ABI");
static_assert(offsetof(LogBuffer, text) == 0x8E, "LogBuffer ABI");

LogBuffer::LogBuffer()
    : vt(&kVtbl), sizeTag(0x10A), refCount(1), iface(NULL), level(LogError),
      reserved7C(0), tag(L""), line(0), enabled(true), func(L""), file(L""), embedded_(NULL) {
    memset(reserved10, 0, sizeof(reserved10));
    memset(reserved20, 0, sizeof(reserved20));
    memset(enabledFlags, 0, sizeof(enabledFlags));
    memset(reserved8D, 0, sizeof(reserved8D));
    memset(text, 0, sizeof(text));
    memset(&stamp, 0, sizeof(stamp));
    embedded_ = new EmbeddedRef(this);
    iface = embedded_;
    GetLocalTime(&stamp);
}

LogBuffer::~LogBuffer() {
    delete embedded_;
    embedded_ = NULL;
    iface = NULL;
    vt = NULL;
}

void LogBuffer::AddRef() { InterlockedIncrement((volatile long*)&refCount); }

void LogBuffer::Release() {
    if (InterlockedDecrement((volatile long*)&refCount) == 0) delete this;
}

void LogBuffer::SetRecord(int lvl, const wchar_t* sourceFile, int sourceLine,
                          const wchar_t* recordTag, const wchar_t* function) {
    level = lvl;
    file = sourceFile ? sourceFile : L"";
    line = sourceLine;
    tag = recordTag ? recordTag : L"";
    func = function ? function : L"";
    GetLocalTime(&stamp);
}

} // namespace blood
