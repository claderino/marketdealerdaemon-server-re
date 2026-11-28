// BloodLib - reference-counted wire buffer (original: the 4000-byte packet buffer object that the
// TLS pool in Packet.cpp / PacketBuffer.cpp hands out; allocated 0x1000 bytes in the original).
//
// Layout on the wire (what the peer receives) is the byte range [size word .. size word + size):
//
//   plain packet          : [u16 size][u16 command][fields...]            size starts at 2
//   fragmented-capable    : [u16 size][u16 command][u32 total/flag][fields...]   (FragmentPacketSplitter)
//
// `size` includes itself. The buffer object carries a reference count and a `next` link so that a
// chain of buffers forms one logical (possibly large) outgoing packet: struct Packet.
#pragma once
#include "BloodLib.h"

namespace blood {

class PacketBuffer : public RefCntObject {
public:
    // Capacity for fields (everything after the size word).
    static const int kCapacity = kMaxPacketSize - 2;

    // A new buffer with one reference and size = 2. Comes from a per-thread pool.
    static PacketBuffer* Acquire();

    // Number of bytes still available for fields.
    int FreeSize() const { return kCapacity - size; }
    u8* Fields() { return fields; }
    const u8* Fields() const { return fields; }
    // Address of the first free byte.
    u8* End() { return fields + (size - 2); }
    const u8* End() const { return fields + (size - 2); }

    u16 size;                       // wire size including this word's 2 bytes (never odd, starts at 2)
    u8  fields[kCapacity];          // composed bytes
    PacketBuffer* next;             // next buffer of the same logical packet / pool link
    u8* encryptedData;              // unused by this daemon (no crypto): always NULL
    u32 encryptedSize;

protected:
    ~PacketBuffer() {}
    void Destroy() override;        // returns the block to the per-thread pool instead of freeing it

private:
    void* raw_;                     // the pool block this object lives in
};

} // namespace blood
