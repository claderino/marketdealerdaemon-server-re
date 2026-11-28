// Private implementation details shared by the IOCP core sources.
// Not part of the public BloodLib contract - only the twelve network files include this.
#pragma once
#include "Network.h"
#include "Session.h"
#include "Timer.h"
#include "DelayedRelease.h"
#include "PacketBuffer.h"

namespace blood {

// Completion-context codes stored in OVERLAPPED +0x20 (original: OP_CONNECT / OP_RECV / OP_SEND).
const u32 kOpConnect = 0x03;
const u32 kOpRecv    = 0x10;
const u32 kOpSend    = 0x12;
const u32 kAcceptContext = 2;
// Some SDK configurations hide these legacy Winsock constants.
#ifndef SO_UPDATE_ACCEPT_CONTEXT
#define SO_UPDATE_ACCEPT_CONTEXT 0x700B
#endif
#ifndef SO_UPDATE_CONNECT_CONTEXT
#define SO_UPDATE_CONNECT_CONTEXT 0x7010
#endif

const u32 kPumpEventClass = 0x80;
const int kRecvCapacity = 0xFA8;      // 4008 bytes including the framing word
const int kMinPacketSize = 2;         // Session+0x78 is the handler's *minimum* packet size

// Winsock extension pointers resolved by Network::Initialize (SIO_GET_EXTENSION_FUNCTION_POINTER).
// The SDK's LPFN_* typedefs are gated by NTDDI_VERSION in some headers, so spell them out.
typedef BOOL (PASCAL *BloodAcceptExFn)(SOCKET, SOCKET, PVOID, DWORD, DWORD, DWORD,
                                       LPDWORD, LPOVERLAPPED);
typedef void (PASCAL *BloodGetAcceptExSockaddrsFn)(PVOID, DWORD, DWORD, DWORD,
                                                   LPSOCKADDR*, LPINT, LPSOCKADDR*, LPINT);
typedef BOOL (PASCAL *BloodConnectExFn)(SOCKET, const sockaddr*, int, PVOID, DWORD,
                                        LPDWORD, LPOVERLAPPED);
typedef BOOL (PASCAL *BloodDisconnectExFn)(SOCKET, LPOVERLAPPED, DWORD, DWORD);

extern BloodAcceptExFn             g_acceptEx;
extern BloodGetAcceptExSockaddrsFn g_getAcceptExSockaddrs;
extern BloodConnectExFn            g_connectEx;
extern BloodDisconnectExFn         g_disconnectEx;

// True between Network::Initialize and Network::Finalize (original global at 0xA0BB0).
bool IsNetRunning();
// IOCP of the singleton network (NULL until Initialize).
HANDLE NetIocp();

// ---------------------------------------------------------------------------------------------
// OVERLAPPED layouts. The original overlays the completion context on the first dword after the
// OVERLAPPED (offset 0x20) and keeps the operation data at fixed offsets after it.
// ---------------------------------------------------------------------------------------------

// One of the 128 AcceptEx slots of a Listener (stride 0xC8 in the original).
struct OVERLAPPED_EX {
    OVERLAPPED overlapped;      // +0x00
    u32 context;                // +0x20: kAcceptContext
    u32 reserved0;              // +0x24
    u32 index;                  // +0x28 accept-slot index
    u32 reserved1;              // +0x2C
    SOCKET socket;              // +0x30 accept socket (u64 on x64)
    u8 address[0x80];           // +0x38 local(0x20) + remote(0x20) address buffer
    u32 localLength;            // +0xB8
    u32 remoteLength;           // +0xBC
};

// Receive completion context (Session+0x1000 in the original). The OVERLAPPED handed to IOCP is
// the first member; WSARecv receives &buf at +0x28 relative to that OVERLAPPED.
struct RecvContext {
    OVERLAPPED overlapped;      // +0x00 passed to WSARecv / IOCP
    u32 context;                // +0x20: kOpRecv
    u32 reserved0;              // +0x24
    WSABUF buf;                 // +0x28 (16 bytes on x64): len + pointer
    u64 reserved1;              // +0x38
    u32 bytesReceived;          // +0x40 (original SessionBuffer+0x48)
    u8 data[kRecvCapacity];     // +0x44 (original SessionBuffer+0x4C)
};

// A send descriptor: 42 gathered buffers initially, doubled on growth. The 16-byte entries are
// WSABUFs; the parallel 8-byte entries own one reference to each PacketBuffer.
struct SendBufferDesc {
    u32 capacity;
    u32 count;
    WSABUF* buffers;
    PacketBuffer** packets;
    SendBufferDesc* next;
};

// Reconnect context (original ConnectionCtx, Session+0xD8).
struct ConnectionCtx {
    OVERLAPPED overlapped;      // +0x00 completion for ConnectEx
    u32 context;                // +0x20: kOpConnect
    u32 reserved0;              // +0x24
    u32 reserved1;              // +0x28
    u32 reserved2;              // +0x2C
    SOCKET socket;              // +0x30
    sockaddr_in address;        // +0x38
    u8 connected;               // +0x48
    u8 reserved3[7];
    u64 deadline;               // +0x50
    u32 retryCount;             // +0x58
};

// Send completion context (Session+0x1A0 in the original).
struct SendContext {
    OVERLAPPED overlapped;      // +0x00 passed to WSASend / IOCP
    u32 context;                // +0x20: kOpSend
    u32 reserved0;              // +0x24
    u64 reserved1;              // +0x28
    SendBufferDesc* desc;       // +0x30 group being sent
};

// session buffer side of the send queue (original: SessionBuffer.cpp).
class SessionSendBuffer {
public:
    SessionSendBuffer();
    ~SessionSendBuffer();

    void Initialize();
    void Clear();
    // Adds one reference to every buffer of the packet chain and fills the current descriptor.
    // Returns the descriptor to pass to WSASend, or NULL when nothing was queued.
    SendBufferDesc* Add(Session* session, Packet* packet);
    // Releases the packets of the completed group and returns the next group, if any.
    SendBufferDesc* RemoveSent();

private:
    static void Grow(SendBufferDesc* desc);
    static void ReleasePackets(SendBufferDesc* desc);
    SendBufferDesc descs_[2];
    SendBufferDesc* current_;
};

// The global termination completion key (original: the event object posted by Finalize).
class TerminationEvent : public EventObject {
public:
    u32 EventClass() override { return 0; }
    bool HandleEvent(OVERLAPPED*, u32) override { return false; }
};
TerminationEvent* NetTerminationEvent();

// Simple refcounted IOCP job. The creator's reference is the one held by the completion port;
// HandleEvent implementations call Release() after running the callback (as the original jobs do).
class DelegateJob : public EventObject {
public:
    typedef bool (*Handler)(DelegateJob* job, OVERLAPPED* ov, u32 bytes);
    DelegateJob(u32 eventClass, u64 id, Handler handler, void* context);

    u32 EventClass() override { return eventClass_; }
    bool HandleEvent(OVERLAPPED* ov, u32 bytes) override;

    u64 id() const { return id_; }
    void* context() const { return context_; }

private:
    u32 eventClass_;
    u64 id_;
    Handler handler_;
    void* context_;
};

} // namespace blood
