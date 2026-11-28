// BloodLib - packet field engine (original: Program\Server\BloodLib\source\PacketBuffer.cpp,
// functions sub_35CC0 "Compose" and sub_36050 "Decompose"; verified byte-exact against the
// original code by tests\diff_packetformat). Format characters: see PacketFormat.h.
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>

#include "Log.h"
#include "PacketFormat.h"

namespace blood {

static const wchar_t* const kFile = L"source\\PacketBuffer.cpp";
static const wchar_t* const kTag = L"packet";

// ---------------------------------------------------------------------------------------------
// Compose:  unsigned short Compose(void* dest, int size, const char* fmt, int len, ...)
// varargs in format order:  int (c Q h E U C i d), double (f), u64 (q), const void* (o),
// const wchar_t* (s), (const void* data, int len) (b K), (int type, int id, const void* data, int len) (P)
// ---------------------------------------------------------------------------------------------
unsigned short ComposeFormat(void* dest, int size, const char* fmt, int len, ...) {
    va_list ap;
    va_start(ap, len);
    unsigned short r = ComposeFormatV(dest, size, fmt, len, ap);
    va_end(ap);
    return r;
}

unsigned short ComposeFormatV(void* dest, int size, const char* fmt, int len, va_list ap) {
    char* w = static_cast<char*>(dest);
    const char* end = w + size;
    const char* start = w;

    if (len == 0) len = static_cast<int>(strlen(fmt));     // 0 = NUL terminated format
    for (int i = 0; i < len; ++i) {
        int width = 0;
        switch (fmt[i]) {
            case 'c': case 'Q': width = 1; break;
            case 'h': case 'E': case 'U': case 'C': case 'u': width = 2; break;
            case 'i': case 'd': case 'f': width = 4; break;
            case 'q': width = 8; break;
            case 'o': width = 16; break;
            case ';': continue;                             // block end: no field
            case 's': case 'b': case 'K': case 'P': break;
            default:
                LogWrite(LogError, kFile, 0xb1, L"Unknown type %C", kTag, L"Compose", (int)(unsigned char)fmt[i]);
                return 0;
        }
        if (width) {
            if (w + width > end) goto overflow;
            switch (fmt[i]) {
                case 'c': case 'Q':
                    *reinterpret_cast<unsigned char*>(w) = static_cast<unsigned char>(va_arg(ap, int)); break;
                case 'h': case 'E': case 'U': case 'C': case 'u':
                    *reinterpret_cast<uint16_t*>(w) = static_cast<uint16_t>(va_arg(ap, int)); break;
                case 'i': case 'd':
                    *reinterpret_cast<uint32_t*>(w) = static_cast<uint32_t>(va_arg(ap, int)); break;
                case 'f': {
                    float f = static_cast<float>(va_arg(ap, double));
                    memcpy(w, &f, 4);
                    break;
                }
                case 'q':
                    *reinterpret_cast<uint64_t*>(w) = va_arg(ap, uint64_t); break;
                case 'o': {
                    const void* p = va_arg(ap, const void*);
                    memcpy(w, p, 16);
                    break;
                }
            }
            w += width;
        } else if (fmt[i] == 's') {                         // NUL terminated wide string
            const wchar_t* s = va_arg(ap, const wchar_t*);
            size_t n = wcslen(s);
            int bytes = static_cast<int16_t>(static_cast<uint16_t>(n)) * 2;   // original: movsx rax, cx
            if (w + 2 + bytes > end) goto overflow;
            *reinterpret_cast<uint16_t*>(w) = static_cast<uint16_t>(n);
            memcpy(w + 2, s, static_cast<size_t>(bytes));
            w += 2 + bytes;
        } else if (fmt[i] == 'b' || fmt[i] == 'K') {         // counted byte string
            const char* data = va_arg(ap, const char*);
            int count = static_cast<int16_t>(static_cast<uint16_t>(va_arg(ap, int)));
            if (w + 2 + count > end) goto overflow;
            *reinterpret_cast<uint16_t*>(w) = static_cast<uint16_t>(count);
            memcpy(w + 2, data, static_cast<size_t>(count));
            w += 2 + count;
        } else {                                            // 'P' property
            unsigned char type = static_cast<unsigned char>(va_arg(ap, int));
            uint16_t id = static_cast<uint16_t>(va_arg(ap, int));
            const char* data = va_arg(ap, const char*);
            int count = static_cast<int16_t>(static_cast<uint16_t>(va_arg(ap, int)));
            if (w + 1 > end) goto overflow;
            *w = type;
            if (w + 3 > end) goto overflow;
            *reinterpret_cast<uint16_t*>(w + 1) = id;
            if (w + 5 + count > end) goto overflow;
            *reinterpret_cast<uint16_t*>(w + 3) = static_cast<uint16_t>(count);
            memcpy(w + 5, data, static_cast<size_t>(count));
            w += 5 + count;
        }
    }
    return static_cast<unsigned short>(w - start);

overflow:
    // The original follows its trace with a "== CRASH == ASSERT CRASH" (a fatal assert); the
    // reconstruction reports the overflow and fails the call instead of terminating the daemon.
    LogWrite(LogError, kFile, 0xbc, L"Compose overflow.", kTag, L"Compose");
    return 0;
}

// ---------------------------------------------------------------------------------------------
// Decompose:  unsigned short Decompose(const void* src, int size, const char* fmt, ...)
// varargs are output pointers, one per field (two for s / b / K, four for P).
// ---------------------------------------------------------------------------------------------
unsigned short DecomposeFormat(const void* src, int size, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    unsigned short r = DecomposeFormatV(src, size, fmt, ap);
    va_end(ap);
    return r;
}

unsigned short DecomposeFormatV(const void* src, int size, const char* fmt, va_list ap) {
    const unsigned char* start = static_cast<const unsigned char*>(src);
    const unsigned char* r = start;
    const unsigned char* end = start + size;

    for (int i = 0; fmt[i]; ++i) {
        int width = 0;
        switch (fmt[i]) {
            case 'c': case 'Q': width = 1; break;
            case 'h': case 'E': case 'U': case 'C': case 'u': width = 2; break;
            case 'i': case 'd': case 'f': width = 4; break;
            case 'q': width = 8; break;
            case 'o': width = 16; break;
            case ';': continue;
            case 's': case 'b': case 'K': case 'P': break;
            default:
                LogWrite(LogError, kFile, 0x193, L"Unknown type %C", kTag, L"Decompose", (int)(unsigned char)fmt[i]);
                return 0;
        }
        if (width) {
            if (r + width > end) goto overflow;
            memcpy(va_arg(ap, void*), r, static_cast<size_t>(width));
            r += width;
        } else if (fmt[i] == 's') {                         // wide string into a caller buffer
            wchar_t* buf = va_arg(ap, wchar_t*);
            short cap = static_cast<int16_t>(static_cast<uint16_t>(va_arg(ap, int)));   // signed (original: cwde)
            if (r + 2 > end) goto overflow;               // checked before the buffer is touched
            int count = static_cast<int16_t>(*reinterpret_cast<const uint16_t*>(r));
            *buf = 0;
            if (count < 0) { LogWrite(LogError, kFile, 0x10c, L"length underflow", kTag, L"Decompose"); return 0; }
            if (cap < count + 1) { LogWrite(LogError, kFile, 0x111, L"string buffer is too small", kTag, L"Decompose"); return 0; }
            if (r + 2 + count * 2 > end) { LogWrite(LogError, kFile, 0x116, L"length overflow", kTag, L"Decompose"); return 0; }
            memcpy(buf, r + 2, static_cast<size_t>(count * 2));
            buf[count] = 0;
            r += 2 + count * 2;
        } else if (fmt[i] == 'b' || fmt[i] == 'K') {         // counted byte string
            char* buf = va_arg(ap, char*);
            short* lenInOut = va_arg(ap, short*);
            if (r + 2 > end) goto overflow;
            int count = static_cast<int16_t>(*reinterpret_cast<const uint16_t*>(r));
            if (count < 0) { LogWrite(LogError, kFile, 0x12c, L"src size underflow", kTag, L"Decompose"); return 0; }
            if (*lenInOut < count) { LogWrite(LogError, kFile, 0x131, L"not enough buffer", kTag, L"Decompose"); return 0; }
            if (r + 2 + count > end) { LogWrite(LogError, kFile, 0x136, L"buffer overflow", kTag, L"Decompose"); return 0; }
            memcpy(buf, r + 2, static_cast<size_t>(count));
            *lenInOut = static_cast<short>(count);
            r += 2 + count;
        } else {                                            // 'P' property
            unsigned char* typeOut = va_arg(ap, unsigned char*);
            uint16_t* idOut = va_arg(ap, uint16_t*);
            char* buf = va_arg(ap, char*);
            short* capInOut = va_arg(ap, short*);
            if (r + 5 > end) goto overflow;
            int type = r[0];
            int id = *reinterpret_cast<const uint16_t*>(r + 1);
            int count = static_cast<int16_t>(*reinterpret_cast<const uint16_t*>(r + 3));
            if (type <= 0) { LogWrite(LogError, kFile, 0x150, L"invalid property type id", kTag, L"Decompose"); return 0; }
            if (static_cast<int16_t>(id) < 0) { LogWrite(LogError, kFile, 0x155, L"src count underflow", kTag, L"Decompose"); return 0; }
            if (count < 0) { LogWrite(LogError, kFile, 0x15a, L"src size underflow", kTag, L"Decompose"); return 0; }
            if (*capInOut < count) { LogWrite(LogError, kFile, 0x15f, L"not enough buffer", kTag, L"Decompose"); return 0; }
            // the original demands four spare bytes behind the property (quirk, kept for parity)
            if (r + 5 + count + 4 > end) { LogWrite(LogError, kFile, 0x164, L"buffer overflow", kTag, L"Decompose"); return 0; }
            memcpy(buf, r + 5, static_cast<size_t>(count));
            *typeOut = static_cast<unsigned char>(type);
            *capInOut = static_cast<short>(count);
            *idOut = static_cast<uint16_t>(id);
            r += 5 + count;
        }
    }
    return static_cast<unsigned short>(r - start);

overflow:
    LogWrite(LogError, kFile, 0x19d, L"Decompose overflow.", kTag, L"Decompose");
    return 0;
}

} // namespace blood
