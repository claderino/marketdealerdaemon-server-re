// BloodLib - packet object under construction / received (original: source\Packet.cpp).
//
// struct Packet is a chain of PacketBuffers holding ONE logical message:
//
//   struct Packet { FragmentPacketSplitter* splitter; PacketBuffer* current, *first, *last; };
//
//   splitter == NULL : plain message, at most one buffer. Wire: [u16 size][fields...]
//   splitter != NULL : fragment-capable message; a new buffer is appended whenever the current one
//                      is full and each buffer gets the 8-byte fragment header (see FragmentPacket.h).
//                      The command must be passed to the splitter before the first buffer.
//
// The original stores the two together in a base class ("PacketComposer" below):
//   +0x00 vptr | +0x08 Packet (32 bytes) | +0x28 FragmentPacketSplitter | +0x48 PacketUtil
// and the large replies are composed through it:
//
//   RankingListPacketComposer c(10 /*cmd*/, "hihqCihhchiqq;");
//   Packet_NewBuffer(&c.packet, &c.util);                       // [len][cmd][flag]
//   c.Compose(2, (i32)wid, (u64)pcdbid);                        // "hq"
//   ... c.util.BeginRepeat(&c.packet); per element: Compose(...), c.util.NextElement(); EndRepeat
//   c.Finalize();                                               // splitter total / END_DATA
//   Session::SendPacketPtr(session, &c.packet);
//   Packet_Release(&c.packet);
#pragma once
#include "FragmentPacket.h"
#include "PacketBuffer.h"
#include "PacketFormat.h"
#include "PacketUtil.h"

namespace blood {

struct Packet {
    FragmentPacketSplitter* splitter;
    PacketBuffer* current;
    PacketBuffer* first;
    PacketBuffer* last;
};

// --- functions on struct Packet (original free functions in Packet.cpp) ----------------------
void      Packet_Init(Packet* p);                                    // zero
int       Packet_GetSize(const Packet* p);                           // wire size of the current buffer (0 if none)
u16       Packet_GetCommand(const Packet* p);                        // second u16 of the current buffer
int       Packet_GetFree(const Packet* p);                           // 4000 - size (0 if no buffer)
u8*       Packet_GetEnd(const Packet* p);                            // first free byte (sub_2C140)
u8*       Packet_BeginAppend(Packet* p);                            // sub_2C300: new buffer, size = 2, fragment header
u8*       Packet_NewBuffer(Packet* p, PacketUtil* f);               // sub_2C3A0: BeginAppend + f->AdjustCounts
u16       Packet_ComposeAtV(Packet* p, PacketUtil* f, int fieldCount, va_list ap);   // sub_2C560
u16       Packet_ComposeAt(Packet* p, PacketUtil* f, int fieldCount, ...);            // sub_2C460
void      Packet_AddBytes(Packet* p, const void* src, u16 len);      // sub_2C660
void      Packet_Advance(Packet* p, i16 delta);                      // sub_2C730
short     Packet_Decompose(Packet* p, const char* fmt, ...);         // sub_2C7D0: reads cmd onwards
void      Packet_Release(Packet* p);                                 // sub_2C170: releases the buffer chain
void      Packet_Finalize(Packet* p);                                // splitter->Finalize(current) if any

// Copies the bytes [raw + 2, raw + 2 + Packet_GetSize(raw) - 2) of a received packet (the command
// and everything after it) into a fresh plain packet. (ThreadFreePacketPump "clone packet")
void      Packet_CopyBody(const Packet* raw, Packet* clone);

// A reference-counted packet. The ranking-list maker composes one packet per (contents type, job)
// and keeps it in a store; every InfoGate that asks for that list gets the same buffers queued
// (Session::SendPacketPtr takes a reference on each buffer it queues), so the packet must outlive
// the compose call.   (original: the object at listInfo+0x10 with the "packet holder" vtable)
class PacketHolder : public RefCntObject {
public:
    PacketHolder() { Packet_Init(&packet); splitterOwner_ = false; }
    ~PacketHolder() { Packet_Release(&packet); }
    Packet packet;

private:
    bool splitterOwner_;
};

// fieldCount < 0 composes all remaining characters of the format.
class PacketComposer {
public:
    PacketComposer(u16 command, const char* fmt, int startIndex = 2);
    ~PacketComposer();

    u8*  NewBuffer() { return Packet_NewBuffer(&packet, &util); }
    u16  Compose(int fieldCount, ...);
    u16  ComposeV(int fieldCount, va_list ap) { return Packet_ComposeAtV(&packet, &util, fieldCount, ap); }
    void BeginRepeat() { util.BeginRepeat(&packet); }
    void EndRepeat() { util.EndRepeat(); }
    void Finalize() { Packet_Finalize(&packet); }
    int  Free() const { return Packet_GetFree(&packet); }
    // Makes sure at least `bytes` can still be composed, appending a buffer otherwise.
    void EnsureFree(int bytes) { if (Free() < bytes) NewBuffer(); }

    Packet packet;
    FragmentPacketSplitter splitter;
    PacketUtil util;

private:
    PacketComposer(const PacketComposer&);
    PacketComposer& operator=(const PacketComposer&);
};

} // namespace blood
