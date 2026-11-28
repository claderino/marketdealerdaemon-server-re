// BloodLib - packet object under construction / received (original: source\Packet.cpp).
#include <string.h>

#include "Packet.h"

SOURCE_FILE("Packet.cpp");

namespace blood {

void Packet_Init(Packet* p) {
    if (!p) return;
    p->splitter = NULL;
    p->current = NULL;
    p->first = NULL;
    p->last = NULL;
}

int Packet_GetSize(const Packet* p) {
    return p && p->current ? p->current->size : 0;
}

u16 Packet_GetCommand(const Packet* p) {
    if (!p || !p->current || p->current->size < 4) return 0;
    u16 cmd = 0;
    memcpy(&cmd, p->current->fields, sizeof(cmd));
    return cmd;
}

int Packet_GetFree(const Packet* p) {
    return p && p->current ? kMaxPacketSize - p->current->size : 0;
}

u8* Packet_GetEnd(const Packet* p) {
    // sub_2C140: (u8*)current + *current (current points at the u16 size word).
    if (!p || !p->current) return NULL;
    return reinterpret_cast<u8*>(&p->current->size) + p->current->size;
}

u8* Packet_BeginAppend(Packet* p) {
    if (!p) return NULL;
    PacketBuffer* old = p->current;
    u16* oldHeader = old ? &old->size : NULL;

    PacketBuffer* b = PacketBuffer::Acquire();
    if (!b) return NULL;
    b->size = 2;
    b->next = NULL;
    if (!p->first) p->first = b;
    else p->last->next = b;
    p->last = b;
    p->current = b;

    if (p->splitter && !p->splitter->AddBuffer(oldHeader, &b->size)) {
        return NULL;
    }
    return b->End();
}

u8* Packet_NewBuffer(Packet* p, PacketUtil* f) {
    if (!f) CRASH(0x41, L"== CRASH == ASSERT CRASH", NULL, NULL);
    void* oldEnd = Packet_GetEnd(p);
    u8* result = Packet_BeginAppend(p);
    if (result) f->AdjustCounts(p, oldEnd);
    return result;
}

u16 Packet_ComposeAtV(Packet* p, PacketUtil* f, int fieldCount, va_list ap) {
    if (!p || !f || !p->current) CRASH(0x7a, L"== CRASH == ASSERT CRASH", NULL, NULL);

    int n = fieldCount;
    if (n < 0) n = f->formatLen - f->index;            // all remaining format characters

    u16* wp = &p->current->size;
    int size = *wp;
    const char* cur = f->CurrentFormat();
    u16 written = ComposeFormatV(reinterpret_cast<u8*>(wp) + size,
                                 kMaxPacketSize - size, cur, n, ap);
    // The original advances the cursor by the ORIGINAL fieldCount (sub_2C460 / +0x525):
    // with -1 this deliberately moves the cursor one character back.
    f->AddIndex(fieldCount);
    Packet_Advance(p, static_cast<i16>(written));
    return written;
}

u16 Packet_ComposeAt(Packet* p, PacketUtil* f, int fieldCount, ...) {
    if (!p || !f || !p->current) CRASH(0x8b, L"== CRASH == ASSERT CRASH", NULL, NULL);
    va_list ap;
    va_start(ap, fieldCount);
    u16 written = Packet_ComposeAtV(p, f, fieldCount, ap);
    va_end(ap);
    return written;
}

void Packet_AddBytes(Packet* p, const void* src, u16 len) {
    if (len < 0x8000) {
        u32 avail = p && p->current ? static_cast<u32>(kMaxPacketSize - p->current->size) : 0;
        if (static_cast<int>(static_cast<i16>(len)) <= static_cast<int>(static_cast<u16>(avail))) {
            if (static_cast<i16>(len) > 0 && p && p->current) {
                memmove(p->current->End(), src, static_cast<size_t>(static_cast<i16>(len)));
                p->current->size = static_cast<u16>(p->current->size + len);
            }
            return;
        }
    }
    CRASH(0xe2, L"== CRASH == ASSERT CRASH", NULL, NULL);
}

void Packet_Advance(Packet* p, i16 delta) {
    if (!p || !p->current) {
        CRASH(0xf6, L"== CRASH == ASSERT CRASH", NULL, NULL);
    } else {
        u16 freeBytes = static_cast<u16>(kMaxPacketSize - p->current->size);
        if (freeBytes < static_cast<u16>(delta)) CRASH(0xf6, L"== CRASH == ASSERT CRASH", NULL, NULL);
        p->current->size = static_cast<u16>(p->current->size + delta);
    }
}

short Packet_Decompose(Packet* p, const char* fmt, ...) {
    if (!p || !fmt || !p->current) CRASH(0x1a9, L"== CRASH == ASSERT CRASH", NULL, NULL);
    u8* body = reinterpret_cast<u8*>(&p->current->size) + 2;
    int avail = static_cast<int>(p->current->size) - 2;
    va_list ap;
    va_start(ap, fmt);
    u16 read = DecomposeFormatV(body, avail, fmt, ap);
    va_end(ap);
    return static_cast<short>(read);
}

void Packet_Release(Packet* p) {
    if (!p) return;
    // One reference per buffer. `next` may be shared with a queued chain; only this chain is ours.
    PacketBuffer* b = p->first;
    while (b) {
        PacketBuffer* next = b->next;
        b->Release();
        b = next;
    }
    p->first = NULL;
    p->last = NULL;
    p->current = NULL;
    p->splitter = NULL;
}

void Packet_Finalize(Packet* p) {
    if (p && p->splitter && p->last) {
        p->splitter->Finalize(&p->last->size);
    }
}

void Packet_CopyBody(const Packet* raw, Packet* clone) {
    if (!raw || !clone || !raw->current) return;
    int size = raw->current->size;
    if (size < 2 || size > kMaxPacketSize) return;

    Packet_Release(clone);                  // the clone may be reused
    PacketBuffer* b = PacketBuffer::Acquire();
    if (!b) return;
    b->size = static_cast<u16>(size);
    memcpy(b->fields, raw->current->fields, static_cast<size_t>(size - 2));
    b->next = NULL;
    clone->splitter = NULL;                 // received packets are never fragmented on our side
    clone->current = b;
    clone->first = b;
    clone->last = b;
}

// ---------------------------------------------------------------------------------------------
// PacketComposer: the object the original allocates at sub_02440 (splitter + format cursor).
// ---------------------------------------------------------------------------------------------
PacketComposer::PacketComposer(u16 command, const char* fmt, int startIndex) {
    Packet_Init(&packet);
    splitter.SetCommand(command);
    splitter.Clear();
    packet.splitter = &splitter;
    util.SetFormat(fmt, startIndex);
}

PacketComposer::~PacketComposer() {
    Packet_Release(&packet);
}

u16 PacketComposer::Compose(int fieldCount, ...) {
    va_list ap;
    va_start(ap, fieldCount);
    u16 written = Packet_ComposeAtV(&packet, &util, fieldCount, ap);
    va_end(ap);
    return written;
}

} // namespace blood
