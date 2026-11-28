// BloodLib - one TCP session (original: source\Session.cpp, Packet.cpp receive/send helpers).
#include "NetworkInternal.h"
#include "PacketBufferHandler.h"
#include "Log.h"
#include <stddef.h>

SOURCE_FILE("Session.cpp");

namespace blood {

struct Session::Impl {
    Connection connection;
    RecvContext recv;
    SendContext send;
    SessionSendBuffer buffers;
    ConnectionCtx* reconnectCtx;
    Timer* reconnectTimer;
    bool reconnectInProgress;
    bool connectCtxBusy;
    u32 connectCount;
};

Session::Session(Port* port, ChannelManager* manager)
    : id(0), portId(0), port(port), manager(manager), channel(NULL), unbound(false),
      peerPort(0), state(Idle), option(0), recvPending(false), sendPending(false),
      lastActivity(0), concatenater(NULL), impl_(new Impl) {
    InitializeCriticalSection(&lock);
    impl_->connection.owner_ = this;
    // OVERLAPPED must start zeroed; otherwise Winsock can reject an otherwise valid socket.
    memset(&impl_->recv, 0, sizeof(impl_->recv));
    memset(&impl_->send, 0, sizeof(impl_->send));
    impl_->recv.context = kOpRecv;
    impl_->send.context = kOpSend;
    impl_->send.desc = NULL;
    impl_->buffers.Initialize();
    impl_->reconnectCtx = NULL;
    impl_->reconnectTimer = NULL;
    impl_->reconnectInProgress = false;
    impl_->connectCtxBusy = false;
    impl_->connectCount = 0;
    peerAddress.S_un.S_addr = INADDR_ANY;
}

Session::~Session() {
    if (channel != NULL) {
        if (channel->session == this) channel->session = NULL;
        channel->Release();
        channel = NULL;
    }
    impl_->connection.Close();
    ClearSendBuffers();
    if (concatenater != NULL) {
        delete concatenater;
        concatenater = NULL;
    }
    if (impl_->reconnectTimer != NULL) {
        impl_->reconnectTimer->Release();
        impl_->reconnectTimer = NULL;
    }
    delete impl_->reconnectCtx;
    impl_->reconnectCtx = NULL;
    delete impl_;
    impl_ = NULL;
    DeleteCriticalSection(&lock);
}

void Session::SetSocket(SOCKET s) { impl_->connection.pendingSocket_ = s; }
SOCKET Session::Socket() const { return impl_->connection.socket; }
RecvContext* Session::recvContext() const { return &impl_->recv; }
SendContext* Session::sendContext() { return &impl_->send; }
SessionSendBuffer* Session::sendBuffers() const { return &impl_->buffers; }
void Session::ClearSendBuffers() { impl_->buffers.Clear(); }

Channel* Session::GetChannel() { return GetBoundChannel(this); }

Channel* Session::GetBoundChannel(Session* s) {
    if (s == NULL || s->channel == NULL || s->unbound) return NULL;
    s->channel->AddRef();
    return s->channel;
}

bool Session::OnAccept(u64 sessionId, in_addr ip, u16 peer, u32 opt) {
    id = sessionId;
    portId = (u32)(sessionId >> 32);
    peerAddress = ip;
    peerPort = peer;
    option = opt;
    state = Connected;
    lastActivity = DaemonMillis();
    if (!impl_->connection.Accept((ULONG_PTR)this, port != NULL ? port->iocp_ : NetIocp(),
                                  ip.S_un.S_addr, peer)) {
        int err = WSAGetLastError();
        LOG(0, 0x1C0, L"[session], Connection::Accept failed, id:%I64x, this:%p, error:%d",
            L"session", L"Session::OnAccept", id, this, err);
        state = Idle;
        return false;
    }
    if (manager != NULL && !manager->OnAccept(this)) {
        impl_->connection.Close();
        state = Idle;
        LOG(0, 0x1CC, L"[session], OnAccept failed, id:%I64x, this:%p",
            L"session", L"Session::OnAccept", id, this);
        return false;
    }
    // Diagnostic bitmap update of the original is informational only (UNVERIFIED meaning).
    LOG(1, 0x1D7,
        L"[session], accepted from, port id: %u, session id:%I64x, this:%p, ip:%s, port:%d, socket:%p",
        L"session", L"Session::OnAccept", portId, id, this,
        IpToWideString(ip.S_un.S_addr), (int)peer, (void*)(ULONG_PTR)Socket());
    return true;
}

bool Session::StartRecv() {
    if (state != Connected || Socket() == INVALID_SOCKET) {
        LOG(1, 0x2C8, L"[session], recv error, not connected, id:%I64x, this:%p, state:%d",
            L"session", L"Session::StartRecv", id, this, (int)state);
        return false;
    }
    RecvContext* ctx = &impl_->recv;
    ctx->buf.len = kRecvCapacity - ctx->bytesReceived;
    ctx->buf.buf = reinterpret_cast<char*>(ctx->data + ctx->bytesReceived);
    if (!impl_->connection.AsyncRecv(&ctx->overlapped)) {
        LOG(0, 0x2D3,
            L"[session], recv error; Connection::AsyncRecv failed, id:%I64x, this:%p, error:%d",
            L"session", L"Session::StartRecv", id, this, WSAGetLastError());
        return false;
    }
    recvPending = true;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Receive path: the first u16 is the total wire length (2..4000), then the command.
// ---------------------------------------------------------------------------------------------
bool Session::ProcessRecv() {
    RecvContext* ctx = &impl_->recv;
    u32 used = ctx->bytesReceived;
    u32 consumed = 0;
    TrustedPacketBufferHandler validator;
    while (kMinPacketSize <= used - consumed) {
        u16* hdr = reinterpret_cast<u16*>(ctx->data + consumed);
        u16* out = NULL;
        int n = validator.Validate(this, hdr, (int)(used - consumed), &out);
        if (n < 0) return false;
        if (n == 0) break;   // wait for the remaining bytes
        if (out == NULL) {
            CRASH(0x235, L"== CRASH == ASSERT CRASH", L"session", L"Session::ProcessRecv");
            return false;
        }
        (void)out;
        // Non-owning view into the receive buffer. The original casts (u8*)hdr - 0x20 so that
        // current->size aliases the length word; use our PacketBuffer's real offset to the
        // same effect. Never AddRef/Release or write through this object.
        Packet view;
        view.splitter = NULL;
        view.current = reinterpret_cast<PacketBuffer*>((u8*)hdr - offsetof(PacketBuffer, size));
        view.first = view.current;
        view.last = view.current;
        if (manager == NULL || !manager->PacketHandler(this, &view)) {
            LOG(0, 0x3C4,
                L"[session], packet handler failed, id:%I64x, this:%p, port-running:%s",
                L"session", L"Session::ProcessRecv", id, this,
                port != NULL && port->IsOpened() ? L"true" : L"false");
            return false;
        }
        consumed += (u32)n;
    }
    if (used < consumed) {
        LOG(0, 0x3D2, L"[session], clear recv buffer error, id:%I64x, this:%p",
            L"session", L"Session::ProcessRecv", id, this);
        return false;
    }
    if (consumed < used) memmove(ctx->data, ctx->data + consumed, used - consumed);
    ctx->bytesReceived = used - consumed;
    return true;
}

bool Session::HandleEvent(OVERLAPPED* ov, u32 bytes) {
    if (ov == NULL) return false;
    u32 context = *reinterpret_cast<u32*>((u8*)ov + 0x20);
    if (context == kOpConnect) {
        ConnectionCtx* ctx = impl_->reconnectCtx;
        if (!impl_->connection.CompleteAsyncConnect(ctx)) {
            LOG(0, 0x324,
                L"[session], CompleteAsyncConnect failed, id:%I64x, this:%p, error:%d",
                L"session", L"Session::HandleEvent", id, this, WSAGetLastError());
            return false;
        }
        state = Connected;
        impl_->connectCtxBusy = false;
        ++impl_->connectCount;
        if (manager == NULL || !manager->OnConnect(this)) {
            if (manager) manager->OnClose(this);
            LOG(0, 0x332, L"[session], OnConnect failed, id:%I64x, this:%p",
                L"session", L"Session::HandleEvent", id, this);
            return false;
        }
        EnterCriticalSection(&lock);
        bool ok = StartRecv();
        if (ok) impl_->reconnectInProgress = false;
        LeaveCriticalSection(&lock);
        if (!ok) {
            if (manager) manager->OnClose(this);
            LOG(0, 0x342, L"[session], first recv error, id:%I64x, this:%p, error:%d",
                L"session", L"Session::HandleEvent", id, this, WSAGetLastError());
            return false;
        }
    } else if (context == kOpRecv) {
        if (bytes == 0) {
            LOG(0, 0x2F8, L"[session], recv zero; socket has closed, id:%I64x, this:%p",
                L"session", L"Session::HandleEvent", id, this);
            return false;
        }
        RecvContext* ctx = &impl_->recv;
        u32 total = ctx->bytesReceived + bytes;
        if (total > kRecvCapacity || total == 0) {
            LOG(0, 0x2FD, L"[session], invalid received size, id:%I64x, this:%p, bytes:%d",
                L"session", L"Session::HandleEvent", id, this, (int)total);
            return false;
        }
        ctx->bytesReceived = total;
        if (!ProcessRecv()) {
            LOG(1, 0x303, L"[session], handle packet failed, id:%I64x, this:%p",
                L"session", L"Session::HandleEvent", id, this);
            return false;
        }
        EnterCriticalSection(&lock);
        bool ok = StartRecv();
        LeaveCriticalSection(&lock);
        if (!ok) {
            LOG(1, 0x308, L"[session], next recv error, id:%I64x, this:%p, error:%d",
                L"session", L"Session::HandleEvent", id, this, WSAGetLastError());
            return false;
        }
        lastActivity = DaemonMillis();
    } else if (context == kOpSend) {
        EnterCriticalSection(&lock);
        bool ok = impl_->connection.OnSendComplete();
        LeaveCriticalSection(&lock);
        if (!ok) {
            LOG(1, 0x31A, L"[session], next send error, id:%I64x, this:%p, error:%d",
                L"session", L"Session::HandleEvent", id, this, WSAGetLastError());
            return false;
        }
    } else {
        CRASH(0x34A,
              L"== CRASH == [session], invalid event, id:%I64x, this:%p, context:%d",
              L"session", L"Session::HandleEvent", id, this, (int)context);
        return false;
    }
    return true;
}

bool Session::OnFailedEvent(OVERLAPPED* ov) {
    u32 context = ov != NULL ? *reinterpret_cast<u32*>((u8*)ov + 0x20) : 0;
    EnterCriticalSection(&lock);
    if (context == kOpConnect) impl_->reconnectInProgress = false;
    else if (context == kOpRecv) recvPending = false;
    else if (context == kOpSend) {
        sendPending = false;
        ClearSendBuffers();
    } else {
        CRASH(0x38C,
              L"== CRASH == [session], invalid event, id:%I64x, this:%p, context:%d",
              L"session", L"Session::OnFailedEvent", id, this, (int)context);
    }
    LeaveCriticalSection(&lock);
    if (manager) manager->OnClose(this);
    Close(false);
    RemoveFromPort();
    return true;
}

// ---------------------------------------------------------------------------------------------
// Send path (2E0F0 / 2E090 / 2E4E0).
// ---------------------------------------------------------------------------------------------
bool Session::QueueAndSend(Packet* packet) {
    if (state != Connected || Socket() == INVALID_SOCKET) {
        LOG(0, 0x4E6,
            L"[session], cannot send packet; not connected, id:%I64x, this:%p, state:%d, socket:%I32x",
            L"session", L"Session::QueueAndSend", id, this, (int)state, (int)(i32)Socket());
        return false;
    }
    SendBufferDesc* d = impl_->buffers.Add(this, packet);
    if (d == NULL) return true;
    impl_->send.context = kOpSend;
    impl_->send.desc = d;
    if (!impl_->connection.AsyncSend(&impl_->send.overlapped)) {
        impl_->send.desc = NULL;
        LOG(0, 0x4F0,
            L"[session], cannot send packet; async send failed, id:%I64x, this:%p, state:%d, "
            L"socket:%I32x, error:%d",
            L"session", L"Session::QueueAndSend", id, this, (int)state,
            (int)(i32)Socket(), WSAGetLastError());
        return false;
    }
    sendPending = true;
    return true;
}

void Session::SendPacket(Session* s, const char* fmt, va_list ap) {
    if (fmt == NULL) {
        CRASH(0x46D, L"== CRASH == ASSERT CRASH", L"session", L"Session::SendPacket");
        return;
    }
    PacketBuffer* buf = PacketBuffer::Acquire();
    if (buf == NULL) return;
    buf->size = 2;
    u16 n = ComposeFormatV(buf->Fields(), 0xF9E, fmt, 0, ap);
    buf->size = (u16)(buf->size + n);
    Packet p;
    p.splitter = NULL;
    p.current = p.first = p.last = buf;
    EnterCriticalSection(&s->lock);
    s->QueueAndSend(&p);
    LeaveCriticalSection(&s->lock);
    buf->Release();
}

void Session::SendFmt(Session* s, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    SendPacket(s, fmt, ap);
    va_end(ap);
}

void Session::SendPacketPtr(Session* s, Packet* packet) {
    if (s == NULL || packet == NULL || packet->first == NULL) return;
    EnterCriticalSection(&s->lock);
    s->QueueAndSend(packet);   // AddSendBuffers takes one reference on every buffer
    LeaveCriticalSection(&s->lock);
}

void Session::SetFragmentConcatenater(FragmentPacketConcatenater* prototype) {
    if (prototype == NULL) {
        CRASH(0x495,
              L"== CRASH == [session], packet concatenater parameter is NULL, id:%I64x, this:%p",
              L"session", L"Session::SetFragmentConcatenater", id, this);
        return;
    }
    if (concatenater != NULL) {
        CRASH(0x49B,
              L"== CRASH == [session], packet concatenater is already set, id:%I64x, this:%p",
              L"session", L"Session::SetFragmentConcatenater", id, this);
        return;
    }
    FragmentPacketConcatenater* copy = new FragmentPacketConcatenater;
    if (copy->Clone(prototype)) concatenater = copy;
    else delete copy;
}

void Session::RemoveFromPort() {
    if (port != NULL) port->RemoveSession(this);
}

// ---------------------------------------------------------------------------------------------
// Close / reconnect (2D170, 2D370, 2D560).
// ---------------------------------------------------------------------------------------------
bool Session::TryReconnect1() {
    if (impl_->reconnectCtx == NULL) {
        impl_->reconnectCtx = new ConnectionCtx;
        memset(impl_->reconnectCtx, 0, sizeof(ConnectionCtx));
        impl_->reconnectCtx->socket = INVALID_SOCKET;
        impl_->reconnectCtx->address.sin_family = AF_INET;
        impl_->reconnectCtx->address.sin_addr = peerAddress;
        impl_->reconnectCtx->address.sin_port = htons(peerPort);
    }
    ConnectionCtx* ctx = impl_->reconnectCtx;
    LOG(1, 0x203,
        L"[session], trying to reconnect after %d msec, id:%I64x, this:%p, addr:(%s:%d)",
        L"session", L"Session::TryReconnect1", 5000, id, this,
        IpToWideString(ctx->address.sin_addr.S_un.S_addr), (int)ntohs(ctx->address.sin_port));
    if (!IsNetRunning()) {
        LOG(0, 0x207, L"[session], network module is terminated; cancel reconnect, id:%I64x, this:%p",
            L"session", L"Session::TryReconnect1", id, this);
        return false;
    }
    if (option != 2 || impl_->reconnectTimer == NULL) {
        LOG(0, 0x20D,
            L"[session], cannot reconnect session; option is not set or no timer, id:%I64x, this:%p",
            L"session", L"Session::TryReconnect1", id, this);
        return false;
    }
    if (state != Idle) {
        LOG(0, 0x213,
            L"[session], connect is alive; cannot reconnect, id:%I64x, this:%p, state:%d",
            L"session", L"Session::TryReconnect1", id, this, (int)state);
        return false;
    }
    if (ctx->deadline > 0 && (i64)(ctx->deadline - DaemonMillis()) < 1) {
        LOG(1, 0x219, L"[session], connect timeout, id:%I64x, this:%p",
            L"session", L"Session::TryReconnect1", id, this);
        return false;
    }
    state = ReconnectWait;
    if (impl_->connectCount == 0) return TryReconnect2();
    TimerQueue* timers = DaemonTimers();
    if (timers != NULL && timers->Add(5000, impl_->reconnectTimer)) return true;
    LOG(0, 0x224,
        L"[session], reconnect failed; add to global timer error, id:%I64x, this:%p",
        L"session", L"Session::TryReconnect1", id, this);
    return false;
}

bool Session::TryReconnect2() {
    if (!IsNetRunning()) {
        LOG(0, 0x23A, L"[session], network module is terminated; cancel reconnect, id:%I64x, this:%p",
            L"session", L"Session::TryReconnect2", id, this);
        return false;
    }
    if (state != ReconnectWait) {
        LOG(0, 0x240,
            L"[session], invalid state; cancel reconnect, id:%I64x, this:%p, state:%d",
            L"session", L"Session::TryReconnect2", id, this, (int)state);
        return false;
    }
    ConnectionCtx* ctx = impl_->reconnectCtx;
    if (ctx == NULL) return false;
    ++ctx->retryCount;
    if (ctx->retryCount > 6) {
        if (ctx->socket != INVALID_SOCKET) closesocket(ctx->socket);
        ctx->socket = INVALID_SOCKET;
        ctx->retryCount = 0;
    }
    state = Connecting;
    impl_->reconnectInProgress = true;
    ctx->connected = 0;
    bool noDelay = port != NULL && !port->noDelayDisabled;
    if (impl_->connection.ConnectAndAssociate(ctx, noDelay)) return true;
    state = ReconnectWait;
    impl_->reconnectInProgress = false;
    LOG(1, 0x254,
        L"[session], trying to reconnect after %d msec, id:%I64x, this:%p, addr:(%s:%d)",
        L"session", L"Session::TryReconnect2", 5000, id, this,
        IpToWideString(ctx->address.sin_addr.S_un.S_addr), (int)ntohs(ctx->address.sin_port));
    TimerQueue* timers = DaemonTimers();
    if (timers != NULL && impl_->reconnectTimer != NULL &&
        timers->Add(5000, impl_->reconnectTimer)) return true;
    LOG(0, 0x25A,
        L"[session], reconnect failed; add to global timer error, id:%I64x, this:%p, error:%d",
        L"session", L"Session::TryReconnect2", id, this, WSAGetLastError());
    return false;
}

bool Session::Close(bool force) {
    if (state == Closed || force) {
        state = Closed;
        impl_->connection.Close();
    } else {
        state = Closing;
        if (!sendPending) impl_->connection.Close();
        else LOG(1, 0x281, L"[session], something remain to send, id:%I64x, this:%p",
                 L"session", L"Session::Close", id, this);
    }
    if (state == ReconnectWait) {
        if (impl_->reconnectTimer != NULL) {
            TimerQueue* timers = DaemonTimers();
            bool ok = timers != NULL && timers->Remove(impl_->reconnectTimer);
            LOG(1, 0x292,
                L"[session], close called; stop reconnect, id:%I64x, this:%p, state:%d, result:%s",
                L"session", L"Session::Close", id, this, (int)state, ok ? L"true" : L"false");
            return ok;
        }
    } else if (state != Idle && !recvPending && !sendPending &&
               !impl_->reconnectInProgress && Socket() == INVALID_SOCKET) {
        impl_->recv.bytesReceived = 0;
        ClearSendBuffers();
        state = Idle;
        if (option == 2 && TryReconnect1()) return true;
        LOG(1, 0x2B1, L"[session], close called; remove session, id:%I64x, this:%p, state:%d",
            L"session", L"Session::Close", id, this, (int)state);
        return true;
    }
    LOG(1, 0x2B6, L"[session], close called; don\'t remove session, id:%I64x, this:%p, state:%d",
        L"session", L"Session::Close", id, this, (int)state);
    return false;
}

} // namespace blood
