// BloodLib - reference-counted wire buffer (original: PacketBuffer.cpp / the TLS packet-buffer pool
// in source\Packet.cpp).  A buffer is never returned to the OS while the daemon runs: Acquire()
// recycles a block from a thread-local free list using placement new.
#include <new>
#include <vector>

#include "PacketBuffer.h"

SOURCE_FILE("PacketBuffer.cpp");

namespace blood {

namespace {

// One pool per thread; blocks are malloc'ed once and reused for the lifetime of the process.
thread_local std::vector<PacketBuffer*> t_freeList;

} // namespace

PacketBuffer* PacketBuffer::Acquire() {
    void* raw = NULL;
    if (!t_freeList.empty()) {
        PacketBuffer* recycled = t_freeList.back();
        t_freeList.pop_back();
        raw = recycled->raw_;             // the block the object was constructed in
    } else {
        raw = malloc(sizeof(PacketBuffer));
        if (!raw) return NULL;
    }

    // Placement new resets the vptr and the reference count (RefCntObject starts at 1).
    PacketBuffer* b = new (raw) PacketBuffer();
    b->raw_ = raw;
    b->size = 2;                          // the length word counts itself
    b->next = NULL;
    b->encryptedData = NULL;
    b->encryptedSize = 0;
    return b;
}

void PacketBuffer::Destroy() {
    void* raw = raw_;
    // Return the object to its unconstructed state; the block itself stays in the pool.
    this->~PacketBuffer();
    if (t_freeList.empty() && !raw) {
        // Original invariant: an empty free list must have a zero count (PacketBuffer.cpp:0x407).
        CRASH(0x407,
              L"== CRASH == [PacketBuffer], _list\ub294 NULL\uc774\uc9c0\ub9cc _count(%d)\ub294 0\uc774 \uc544\ub2d9\ub2c8\ub2e4.",
              NULL, NULL, 0);
    }
    t_freeList.push_back(static_cast<PacketBuffer*>(raw));
}

} // namespace blood
