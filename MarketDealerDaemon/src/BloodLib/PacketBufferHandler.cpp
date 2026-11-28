// BloodLib - receive-side framing check (original: source\PacketBufferHandler.cpp,
// TrustedPacketBufferHandler::Validate = sub_349B0).
#include "PacketBufferHandler.h"
#include "Session.h"

SOURCE_FILE("PacketBufferHandler.cpp");

namespace blood {

int TrustedPacketBufferHandler::Validate(Session* s, const u16* hdr, int avail, u16** out) {
    static const wchar_t* const kFile = L"source\\PacketBufferHandler.cpp";
    static const wchar_t* const kMsg =
        L"== CRASH == [session], TrustedPacketBufferHandler; invalid packet size, id:%I64X, header->size:%d";

    if (avail < 2) return 0;
    i16 size = static_cast<i16>(*hdr);
    if (size < 2 || size > kMaxPacketSize) {
        u64 id = s ? s->id : 0;
        LogWrite(LogError, kFile, 0x3f, kMsg, NULL, NULL, id, static_cast<int>(size));
        Assert_FailW(kFile, 0x3f, kMsg, id, static_cast<int>(size));
        // The original only queues the alert - it returns -1 instead of raising a fatal assert.
        return -1;
    }
    if (size > avail) return 0;
    if (out) *out = const_cast<u16*>(hdr);
    return size;
}

} // namespace blood
