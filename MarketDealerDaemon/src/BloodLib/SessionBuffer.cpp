// BloodLib - outgoing send queue (original: source\SessionBuffer.cpp).
#include "NetworkInternal.h"

SOURCE_FILE("SessionBuffer.cpp");

namespace blood {

SessionSendBuffer::SessionSendBuffer() {
    memset(descs_, 0, sizeof(descs_));
    current_ = NULL;
}

SessionSendBuffer::~SessionSendBuffer() { Clear(); }

void SessionSendBuffer::Initialize() {
    for (int i = 0; i < 2; ++i) {
        SendBufferDesc& d = descs_[i];
        d.capacity = 42;
        d.count = 0;
        d.buffers = new WSABUF[42];
        d.packets = new PacketBuffer*[42];
        memset(d.buffers, 0, sizeof(WSABUF) * 42);
        memset(d.packets, 0, sizeof(PacketBuffer*) * 42);
        d.next = &descs_[(i + 1) & 1];
    }
    current_ = NULL;
}

void SessionSendBuffer::Grow(SendBufferDesc* d) {
    u32 oldCap = d->capacity;
    u32 newCap = oldCap * 2;
    WSABUF* buffers = new WSABUF[newCap];
    PacketBuffer** packets = new PacketBuffer*[newCap];
    memset(buffers, 0, sizeof(WSABUF) * newCap);
    memset(packets, 0, sizeof(PacketBuffer*) * newCap);
    memcpy(buffers, d->buffers, sizeof(WSABUF) * d->count);
    memcpy(packets, d->packets, sizeof(PacketBuffer*) * d->count);
    delete[] d->buffers;
    delete[] d->packets;
    d->buffers = buffers;
    d->packets = packets;
    d->capacity = newCap;
}

void SessionSendBuffer::ReleasePackets(SendBufferDesc* d) {
    for (u32 i = 0; i < d->count; ++i) {
        if (d->packets[i] != NULL) {
            d->packets[i]->Release();
            d->packets[i] = NULL;
        }
        memset(&d->buffers[i], 0, sizeof(WSABUF));
    }
    d->count = 0;
}

void SessionSendBuffer::Clear() {
    for (int i = 0; i < 2; ++i) {
        ReleasePackets(&descs_[i]);
        delete[] descs_[i].buffers;
        delete[] descs_[i].packets;
        descs_[i].buffers = NULL;
        descs_[i].packets = NULL;
        descs_[i].capacity = 0;
    }
    current_ = NULL;
}

SendBufferDesc* SessionSendBuffer::Add(Session* session, Packet* packet) {
    if (packet == NULL || packet->first == NULL) {
        CRASH(0x5E,
              L"== CRASH == [session], send parameter is invalid, count %d, pbufferList: %p",
              L"session", L"SessionBuffer::AddSendBuffers", 1, packet);
        return NULL;
    }
    SendBufferDesc* d = current_ != NULL ? current_ : &descs_[0];
    if (d->buffers == NULL) Initialize();
    for (PacketBuffer* b = packet->first; b != NULL; b = b->next) {
        if (d->count + 1 >= d->capacity) Grow(d);
        b->AddRef();
        // The wire buffer starts at its size word: [u16 len][fields...].
        d->buffers[d->count].len = b->size;
        d->buffers[d->count].buf = reinterpret_cast<char*>(&b->size);
        d->packets[d->count] = b;
        ++d->count;
    }
    if (current_ == NULL && d->count != 0) current_ = d;
    return d->count != 0 ? d : NULL;
}

SendBufferDesc* SessionSendBuffer::RemoveSent() {
    if (current_ == NULL) {
        CRASH(0xA3,
              L"== CRASH == [session], cannot remove send buffer; curSendingList is NULL, "
              L"session-id:%I64X, sent-size:%u, context-buffer:0x%p, context-buffer-count:%d",
              L"session", L"SessionBuffer::RemoveSentBuffers", (u64)0, 0u, (void*)NULL, 0);
        return NULL;
    }
    SendBufferDesc* d = current_;
    ReleasePackets(d);
    SendBufferDesc* next = d->next;
    if (next == NULL || next->count == 0) {
        current_ = NULL;
        return NULL;
    }
    current_ = next;
    return next;
}

} // namespace blood
