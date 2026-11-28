// BloodLib - one TCP connection of a port (original: Session.cpp, SessionBuffer.cpp).
//
// Session object (the fields application code uses):
//   id          ((u64)portId << 32) | slot index      e.g. 0x0000000200000001
//   channel     the Channel the peer authenticated as; NULL until then
//   unbound     set when the channel detached the session ("+0xD0"); a session is authenticated
//               iff channel != NULL && !unbound
//   peerAddress / peerPort   the remote IPv4 address (network byte order) and port
//
// Receiving: bytes are accumulated in a 4008-byte buffer; every complete packet (u16 length,
// 2..4000, including the length word) is handed to the port's ChannelManager::PacketHandler with
// the raw packet   [u16 length][u16 command][fields...].
// Sending:   Session::SendFmt builds a plain packet from a format string; Session::SendPacketPtr
// queues a packet composed with PacketComposer; both send as soon as possible.
#pragma once
#include "Channel.h"
#include "FragmentPacket.h"
#include "Packet.h"
#include "Thread.h"

namespace blood {

class Port;
struct RecvContext;
struct SendContext;
class SessionSendBuffer;

class Session : public EventObject {
public:
    enum State { Idle = 0, Closing = 1, Closed = 2, Connecting = 3, ReconnectWait = 4, Connected = 5 };
    static const u32 kEventClass = 3;

    Session(Port* port, ChannelManager* manager);
    virtual ~Session();

    // --- data ----------------------------------------------------------------------------------
    u64 id;                      // +0x68
    u32 portId;                  // high dword of id
    Port* port;                  // +0xB8 owning port (one reference held)
    ChannelManager* manager;     // port handler
    Channel* channel;            // +0xC0 bound channel (one reference held while bound)
    bool unbound;                // +0xD0
    in_addr peerAddress;         // remote IPv4 (network byte order)
    u16 peerPort;                // remote port (host byte order)
    u32 state;                   // +0x50 see enum State
    u32 option;                  // +0x100 option word from the port
    bool recvPending;            // +0x58
    bool sendPending;            // +0x59
    u64 lastActivity;            // +0x80 daemon tick of the last accepted packet
    CRITICAL_SECTION lock;       // +0x18 serialises send / receive start
    FragmentPacketConcatenater* concatenater;   // +0xF0 reassembler for fragmented requests (may be NULL)

    // --- API used by application code -----------------------------------------------------------
    Channel* GetChannel();                            // bound channel with an added reference, or NULL
    bool IsAuthed() const { return channel != NULL && !unbound; }
    u64 IdleTime() const { return DaemonMillis() - lastActivity; }
    SOCKET Socket() const;

    bool OnAccept(u64 sessionId, in_addr ip, u16 port, u32 option);   // sub_2CF20
    bool StartRecv();                                                 // sub_2D780
    bool Close(bool force);                                           // sub_2D560
    void RemoveFromPort();                                            // sub_2E3D0
    void SetFragmentConcatenater(FragmentPacketConcatenater* prototype);   // sub_2E290

    // Sub_2E060: compose the whole format (first field = command) and send it.
    static void SendFmt(Session* s, const char* fmt, ...);
    // Sub_2E0F0
    static void SendPacket(Session* s, const char* fmt, va_list ap);
    // Sub_2E090: queue a packet built with PacketComposer (plain or fragment-capable).
    static void SendPacketPtr(Session* s, Packet* packet);
    // Sub_2E010: the authenticated channel of `s` with an added reference, or NULL.
    static Channel* GetBoundChannel(Session* s);

    // --- IOCP event object ---------------------------------------------------------------------
    u32 EventClass() override { return kEventClass; }
    bool HandleEvent(OVERLAPPED* ov, u32 bytes) override;             // sub_2D870
    bool OnFailedEvent(OVERLAPPED* ov) override;                      // sub_2DC80

private:
    Session(const Session&);
    Session& operator=(const Session&);
    friend class Connection;
    friend class Port;
    friend class SessionSendBuffer;

    void SetSocket(SOCKET s);                          // accepted socket for Connection::Accept
    RecvContext* recvContext() const;                 // sub_2D780 completion context
    SendContext* sendContext();                       // persistent WSASend completion context
    SessionSendBuffer* sendBuffers() const;           // two-buffer send queue
    bool ProcessRecv();                               // sub_2DE00 framing loop
    bool QueueAndSend(Packet* packet);                // sub_2E4E0 (called under lock)
    bool TryReconnect1();                             // sub_2D170
    bool TryReconnect2();                             // sub_2D370
    void ClearSendBuffers();

    struct Impl;
    Impl* impl_;
};

} // namespace blood
