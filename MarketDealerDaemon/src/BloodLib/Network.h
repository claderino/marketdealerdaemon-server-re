// BloodLib - IOCP network core (original: Network.cpp, Port.cpp, Listener.cpp, Connection.cpp).
//
// One global IOCP with N worker threads. A port (id 1..24) is either a listener or a client port:
//
//   Network::OpenPort(id, listenPort, type, manager, maxSessions)   - create
//   Network::StartPort(id) / StopPort(id)                           - accept / stop accepting
//
// Listening uses AcceptEx on 128 pending accept sockets per port; receives WSARecv into the
// session's 4008-byte buffer; sends WSASend with gathered WSABUFs. Every completion is dispatched
// through the completion key's EventObject interface (see Thread.h).
#pragma once
#include "Channel.h"
#include "Session.h"
#include "Thread.h"

namespace blood {

class Port;
class Listener;

// A socket (original: Connection.cpp; embedded in Session).
class Connection {
public:
    Connection();
    ~Connection();

    bool Accept(ULONG_PTR completionKey, HANDLE iocp, u32 ip, u16 port);   // sub_3C9A0
    // The original Accept receives the accepted socket as its first argument.
    bool Accept(SOCKET accepted, ULONG_PTR completionKey, HANDLE iocp, u32 ip, u16 port);
    // sub_3CB00 / sub_3CCF0 / sub_3CEB0: outgoing (reconnect) path.
    bool ConnectAndAssociate(struct ConnectionCtx* ctx, bool noDelay);
    bool CompleteAsyncConnect(struct ConnectionCtx* ctx);
    static SOCKET CreateConnectSocket(bool noDelay);
    bool AsyncRecv(OVERLAPPED* ov);                                        // sub_3CDB0
    bool AsyncSend(OVERLAPPED* ov);                                        // sub_3CE30
    bool OnSendComplete();                                                 // sub_2E410
    void Close();

    SOCKET socket;            // +0x08 INVALID_SOCKET when closed
    in_addr address;          // +0x10 remote IPv4 (network byte order)
    u16 port;                 // +0x14 remote port (network order in the original; host order here)
    HANDLE iocp;

private:
    Connection(const Connection&);
    Connection& operator=(const Connection&);
    friend class Session;
    SOCKET pendingSocket_;   // accepted/connect socket handed over by Session before Accept
    Session* owner_;         // the Session this connection is embedded in (used by OnSendComplete)
};

// The listening socket of a port (original: Listener.cpp).
class Listener : public EventObject {
public:
    explicit Listener(Port* port);
    virtual ~Listener();

    bool Initialize(HANDLE iocp, u16 portNumber);      // sub_3D4A0: socket, bind, listen, 128 AcceptEx
    void CloseListenSocket();                         // sub_3D740
    bool PostAccept(int slotIndex);                   // sub_3D8C0
    bool CompleteAccept(OVERLAPPED* ov);              // sub_3D9E0
    bool OnAccept(OVERLAPPED* ov);                    // sub_3D780

    u32 EventClass() override { return 2; }
    bool HandleEvent(OVERLAPPED* ov, u32 bytes) override;
    bool OnFailedEvent(OVERLAPPED* ov) override;      // sub_3D830

    Port* port_;              // +0x18
    SOCKET listenSocket;      // +0x20

private:
    Listener(const Listener&);
    Listener& operator=(const Listener&);
    struct Impl;
    Impl* impl_;
};

// A port with its session pool (original: Port.cpp).
class Port : public RefCntObject {
public:
    Port();
    virtual ~Port();

    // sub_3BDE0. listenPort == 0 creates a client port (outgoing connections).
    bool Initialize(u32 id, u16 listenPort, u32 maxSessions, u32 type, HANDLE iocp, ChannelManager* manager);
    void Clear();                                              // sub_3C060
    bool Start();                                              // opened = true
    bool Stop();                                               // opened = false
    bool IsOpened() const { return opened; }
    Session* CreateSession(u64* id, in_addr ip, u16 port, u32 option);   // sub_3C1B0
    // Listener overload: hands the accepted socket to the new session before OnAccept.
    Session* CreateSession(u64* id, SOCKET accepted, in_addr ip, u16 port, u32 option);
    bool RemoveBySession(Session* session);                    // sub_3C280
    void RemoveSession(Session* session);                      // sub_3BCA0
    Listener* listener() const { return listener_; }

    u32 id_;                   // +0x00 1..24
    u16 listenPort_;           // +0x04
    HANDLE iocp_;              // +0x08
    bool opened;               // +0x10
    bool initialized;          // +0x11
    bool noDelayDisabled;      // +0x12
    u32 capacity_;             // +0x18 max sessions
    u32 type_;                 // +0x20
    ChannelManager* manager;   // +0x70 (one reference held)
    CRITICAL_SECTION lock;     // +0x28 protects the session array

private:
    Port(const Port&);
    Port& operator=(const Port&);
    Session* AllocSlot(u64* outId);                  // sub_3C3F0
    struct Impl;
    Impl* impl_;
    Listener* listener_;       // +0x60
};

class Network : public RefCntObject {
public:
    static Network* Instance();

    static Network* Create();                                  // sub_313D0: WSAStartup(2.2)
    bool Initialize(u32 workerCount);                          // sub_30A50 (0 = 2 x processor count)
    void Finalize();                                           // sub_30B90
    // sub_30E80. `type` 2 or 3; maxSessions 0 = default max(workerCount * 2 + 1, 16).
    bool OpenPort(u32 id, u16 listenPort, u32 type, ChannelManager* manager, u32 maxSessions);
    bool StartPort(u32 id);                                    // sub_31170
    bool StopPort(u32 id);                                     // sub_31240
    Port* FindPort(u32 id);                                    // NULL if not open
    void SetFailedEventHandler(FailedEventObjectHandler handler) { failedHandler_ = handler; }

    HANDLE iocp() const { return iocp_; }
    bool IsTerminated() const { return terminated_; }
    u32 WorkerCount() const { return workerCount_; }

private:
    Network();
    virtual ~Network();
    Network(const Network&);
    Network& operator=(const Network&);
    bool InitWorkers(u32 count);

    struct Impl;
    Impl* impl_;
    HANDLE iocp_;              // +0xD8
    bool terminated_;
    u32 workerCount_;
    FailedEventObjectHandler failedHandler_;

    friend class Listener;
};

// True when TCP_NODELAY etc. extension pointers are available (Network::Initialize did it).
bool WideToInetAddr(const wchar_t* ip, in_addr* out);          // sub_312D0

} // namespace blood
