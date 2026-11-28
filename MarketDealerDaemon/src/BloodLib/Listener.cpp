// BloodLib - AcceptEx listener (original: source\Listener.cpp).
#include "NetworkInternal.h"
#include "Log.h"

SOURCE_FILE("Listener.cpp");

namespace blood {

struct Listener::Impl {
    OVERLAPPED_EX slots[128];
};

Listener::Listener(Port* port)
    : port_(port), listenSocket(INVALID_SOCKET), impl_(new Impl) {
    if (port_) port_->AddRef();
}

Listener::~Listener() {
    CloseListenSocket();
    delete impl_;
    impl_ = NULL;
    if (port_) {
        port_->Release();
        port_ = NULL;
    }
}

void Listener::CloseListenSocket() {
    if (listenSocket != INVALID_SOCKET) {
        closesocket(listenSocket);
        listenSocket = INVALID_SOCKET;
        if (port_) port_->Release();
        port_ = NULL;
    }
    // The pending AcceptEx operations belong to the listen socket; close their sockets too.
    if (impl_ != NULL) {
        for (int i = 0; i < 128; ++i) {
            OVERLAPPED_EX& slot = impl_->slots[i];
            if (slot.socket != INVALID_SOCKET) {
                closesocket(slot.socket);
                slot.socket = INVALID_SOCKET;
            }
        }
    }
}

bool Listener::Initialize(HANDLE iocp, u16 portNumber) {
    if (listenSocket != INVALID_SOCKET) {
        CRASH(0x22, L"== CRASH == ASSERT CRASH", L"listener", L"Listener::Initialize");
        return false;
    }
    memset(impl_->slots, 0, sizeof(impl_->slots));
    SOCKET s = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
    if (s == INVALID_SOCKET) {
        LOG0(0, 0x29, L"WSASocket()", (u32)WSAGetLastError());
        return false;
    }
    sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(portNumber);
    sin.sin_addr.S_un.S_addr = INADDR_ANY;
    if (bind(s, (sockaddr*)&sin, sizeof(sin)) == SOCKET_ERROR) {
        LOG0(0, 0x34, L"bind()", (u32)WSAGetLastError());
        closesocket(s);
        return false;
    }
    if (port_ != NULL && !port_->noDelayDisabled) {
        BOOL one = TRUE;
        if (setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one)) == SOCKET_ERROR) {
            LOG0(0, 0x3E, L"setsockopt(), TCP_NODELAY, TRUE", (u32)WSAGetLastError());
            closesocket(s);
            return false;
        }
    }
    listenSocket = s;
    // The original keeps a separate port reference for the live listen socket.
    if (port_) port_->AddRef();
    if (CreateIoCompletionPort((HANDLE)s, iocp, (ULONG_PTR)this, 0) == NULL) {
        LOG0(0, 0x4B, L"CreateIoCompletionPort()", (u32)GetLastError());
        CloseListenSocket();
        return false;
    }
    if (listen(s, 128) == SOCKET_ERROR) {
        LOG0(0, 0x52, L"bind()", (u32)WSAGetLastError());
        CloseListenSocket();
        return false;
    }
    for (int i = 0; i < 128; ++i) {
        OVERLAPPED_EX& slot = impl_->slots[i];
        memset(&slot, 0, sizeof(slot));
        slot.context = kAcceptContext;
        slot.index = (u32)i;
        slot.socket = INVALID_SOCKET;
        slot.localLength = 0x20;
        slot.remoteLength = 0x20;
        if (!PostAccept(i)) return false;
    }
    return true;
}

bool Listener::PostAccept(int slotIndex) {
    if (slotIndex < 0 || slotIndex > 0x7F) {
        CRASH(0xBA, L"== CRASH == ASSERT CRASH", L"listener", L"Listener::PostAccept");
        return false;
    }
    OVERLAPPED_EX& slot = impl_->slots[slotIndex];
    if (slot.socket == INVALID_SOCKET) {
        slot.socket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
        if (slot.socket == INVALID_SOCKET) {
            LOG0(0, 0xA0, L"WSASocket()", (u32)WSAGetLastError());
            return false;
        }
    }
    DWORD received = 0;
    BOOL ok = g_acceptEx(listenSocket, slot.socket, slot.address, 0, 0x20, 0x20,
                         &received, &slot.overlapped);
    if (ok == FALSE) {
        int err = WSAGetLastError();
        if (err != WSA_IO_PENDING) {
            LOG0(0, 0xAE, L"AcceptEx()", (u32)err);
            closesocket(slot.socket);
            slot.socket = INVALID_SOCKET;
            return false;
        }
    }
    return true;
}

bool Listener::CompleteAccept(OVERLAPPED* ov) {
    OVERLAPPED_EX* slot = reinterpret_cast<OVERLAPPED_EX*>(ov);
    if (slot == NULL || slot->index > 0x7F) {
        CRASH(0xBA, L"== CRASH == ASSERT CRASH", L"listener", L"Listener::CompleteAccept");
        return false;
    }
    if (port_ == NULL || !port_->IsOpened()) {
        LOG(0, 0xBE, L"[listener], port is not opened, id:%d, port:%d",
            L"listener", L"Listener::CompleteAccept",
            port_ ? (int)port_->id_ : 0, port_ ? (int)port_->listenPort_ : 0);
        return false;
    }
    if (setsockopt(slot->socket, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT,
                   (const char*)&listenSocket, sizeof(listenSocket)) == SOCKET_ERROR) {
        LOG0(0, 0xC5, L"setsockopt()", (u32)WSAGetLastError());
        return false;
    }
    // UNVERIFIED: the original applies SO_DONTROUTE/SO_BROADCAST to Listener+0x58, which is inside
    // the accept-slot array; they do not affect the accepted socket and are omitted here.
    sockaddr* local = NULL;
    sockaddr* remote = NULL;
    int localLen = 0x20;
    int remoteLen = 0x20;
    g_getAcceptExSockaddrs(slot->address, 0, 0x20, 0x20, &local, &localLen, &remote, &remoteLen);
    sockaddr_in* peer = reinterpret_cast<sockaddr_in*>(remote);
    u16 peerPort = 0;
    in_addr peerIp;
    peerIp.S_un.S_addr = INADDR_ANY;
    if (peer != NULL) {
        peerIp = peer->sin_addr;
        peerPort = ntohs(peer->sin_port);
    }
    u64 id = 0;
    Session* s = port_->CreateSession(&id, slot->socket, peerIp, peerPort, 0);
    if (s == NULL) {
        LOG(0, 0xE0, L"[listener], cannot make new session, port:%d, remote-address:(%s:%d)",
            L"listener", L"Listener::CompleteAccept",
            (int)port_->id_, IpToWideString(peerIp.S_un.S_addr), (int)peerPort);
        return false;
    }
    EnterCriticalSection(&s->lock);
    bool ok = s->StartRecv();
    LeaveCriticalSection(&s->lock);
    if (!ok) {
        s->Release();
        port_->RemoveBySession(s);
        return false;
    }
    s->Release();
    return true;
}

bool Listener::OnAccept(OVERLAPPED* ov) {
    if (ov == NULL || reinterpret_cast<OVERLAPPED_EX*>(ov)->context != kAcceptContext) {
        CRASH(0x77, L"== CRASH == ASSERT CRASH", L"listener", L"Listener::OnAccept");
        return false;
    }
    OVERLAPPED_EX* slot = reinterpret_cast<OVERLAPPED_EX*>(ov);
    bool ok = CompleteAccept(ov);
    if (!ok && slot->socket != INVALID_SOCKET) closesocket(slot->socket);
    slot->socket = INVALID_SOCKET;
    return PostAccept((int)slot->index);
}

bool Listener::OnFailedEvent(OVERLAPPED* ov) {
    OVERLAPPED_EX* slot = reinterpret_cast<OVERLAPPED_EX*>(ov);
    LOG0(0, 0x90,
         L"[listener], handle failed event received, port:%d, id:%u, socket:%I64x, internal:%I64x",
         (u32)WSAGetLastError(), port_ ? (int)port_->id_ : 0,
         slot ? slot->index : 0u,
         slot ? (u64)slot->socket : (u64)0,
         (u64)ov);
    if (slot != NULL && slot->socket != INVALID_SOCKET) closesocket(slot->socket);
    if (slot != NULL) slot->socket = INVALID_SOCKET;
    return slot != NULL && PostAccept((int)slot->index);
}

bool Listener::HandleEvent(OVERLAPPED* ov, u32 /*bytes*/) { return OnAccept(ov); }

} // namespace blood
