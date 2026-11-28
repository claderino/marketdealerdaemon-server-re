// BloodLib - listening/client port and its session pool (original: source\Port.cpp).
#include "NetworkInternal.h"
#include <vector>

SOURCE_FILE("Port.cpp");

namespace blood {

struct Port::Impl {
    Session** slots;
    u32 nextSlot;
    u32 liveCount;
    std::vector<Session*> pool;   // recycled sessions (the original uses a VirtualAlloc arena)
};

Port::Port()
    : id_(0), listenPort_(0), iocp_(INVALID_HANDLE_VALUE), opened(false),
      initialized(false), noDelayDisabled(false), capacity_(0), type_(0),
      manager(NULL), impl_(new Impl), listener_(NULL) {
    impl_->slots = NULL;
    impl_->nextSlot = 0;
    impl_->liveCount = 0;
    InitializeCriticalSection(&lock);
}

Port::~Port() {
    Clear();
    DeleteCriticalSection(&lock);
    delete impl_;
    impl_ = NULL;
}

bool Port::Initialize(u32 id, u16 listenPort, u32 maxSessions, u32 type,
                      HANDLE iocp, ChannelManager* mgr) {
    if (initialized || capacity_ != 0) {
        CRASH(0xD8, L"== CRASH == ASSERT CRASH", L"port", L"Port::Initialize", (int)id_);
    }
    if (maxSessions == 0) {
        CRASH(0xEF, L"== CRASH == ASSERT CRASH", L"port", L"Port::Initialize", (int)id);
        return false;
    }
    id_ = id;
    listenPort_ = listenPort;
    iocp_ = iocp;
    capacity_ = maxSessions;
    type_ = type;
    manager = mgr;
    if (manager) manager->AddRef();
    impl_->slots = new Session*[capacity_];
    memset(impl_->slots, 0, sizeof(Session*) * capacity_);
    impl_->nextSlot = 0;
    impl_->liveCount = 0;
    initialized = true;
    if (listenPort != 0) {
        Listener* l = new Listener(this);
        l->AddRef();
        if (!l->Initialize(iocp, listenPort)) {
            LOG(0, 0x14A, L"Initialize first!", L"port", L"Port::Initialize", (int)id_);
            l->Release();
            return false;
        }
        listener_ = l;   // one reference owned by the port
    }
    return true;
}

void Port::Clear() {
    opened = false;
    if (listener_ != NULL) {
        listener_->CloseListenSocket();
        listener_->Release();
        listener_ = NULL;
    }
    if (impl_->slots != NULL) {
        for (u32 i = 0; i < capacity_; ++i) {
            Session* s = impl_->slots[i];
            if (s != NULL) {
                impl_->slots[i] = NULL;
                s->Release();
            }
        }
    }
    if (manager != NULL) {
        manager->Release();
        manager = NULL;
    }
    for (size_t i = 0; i < impl_->pool.size(); ++i) delete impl_->pool[i];
    impl_->pool.clear();
    delete[] impl_->slots;
    impl_->slots = NULL;
    impl_->liveCount = 0;
    impl_->nextSlot = 0;
    capacity_ = 0;
    initialized = false;
}

bool Port::Start() { opened = true; return true; }
bool Port::Stop() { opened = false; return true; }

Session* Port::AllocSlot(u64* outId) {
    if (impl_->liveCount >= capacity_) {
        LOG(0, 0x25D, L"Session List if full, %d", L"port", L"Port::AllocSlot", (int)capacity_);
        return NULL;
    }
    Session* s = NULL;
    if (!impl_->pool.empty()) {
        s = impl_->pool.back();
        impl_->pool.pop_back();
    } else {
        s = new Session(this, manager);
    }
    if (s == NULL) {
        LOG(0, 0x59, L"[port], cannot make session, id: %d", L"port", L"Port::AllocSlot", (int)id_);
        return NULL;
    }
    u64 id = 0;
    EnterCriticalSection(&lock);
    for (u32 n = 0; n < capacity_; ++n) {
        u32 slot = impl_->nextSlot;
        impl_->nextSlot = (slot + 1) % capacity_;
        if (slot < capacity_ && impl_->slots[slot] == NULL) {
            impl_->slots[slot] = s;
            ++impl_->liveCount;
            id = ((u64)id_ << 32) | slot;
            break;
        }
    }
    LeaveCriticalSection(&lock);
    if (id == 0) {
        impl_->pool.push_back(s);
        LOG(0, 0x283, L"[port], Cannot find empty slot in session list, id: %d",
            L"port", L"Port::AllocSlot", (int)id_);
        return NULL;
    }
    if (outId) *outId = id;
    // The reference created with the session is the one held by the slot array.
    LOG(1, 0x288, L"[session], created, port-id:%u, session-id:%I64x, session:%p",
        L"session", L"Port::AllocSlot", id_, id, s);
    return s;
}

Session* Port::CreateSession(u64* id, in_addr ip, u16 port, u32 option) {
    return CreateSession(id, INVALID_SOCKET, ip, port, option);
}

Session* Port::CreateSession(u64* id, SOCKET accepted, in_addr ip, u16 port, u32 option) {
    u64 sessionId = 0;
    Session* s = AllocSlot(&sessionId);
    if (s == NULL) return NULL;
    s->AddRef();
    if (accepted != INVALID_SOCKET) s->SetSocket(accepted);
    if (!s->OnAccept(sessionId, ip, port, option)) {
        s->Release();
        RemoveBySession(s);
        return NULL;
    }
    if (id) *id = sessionId;
    return s;   // ADDed reference for the caller (Listener::CompleteAccept releases it)
}

bool Port::RemoveBySession(Session* s) {
    if (s == NULL) {
        CRASH(0x1C2, L"== CRASH == ASSERT CRASH", L"port", L"Port::RemoveBySession");
        return false;
    }
    u32 slot = (u32)s->id;
    if (slot >= capacity_) {
        CRASH(0x1C5, L"== CRASH == ASSERT CRASH", L"port", L"Port::RemoveBySession");
        return false;
    }
    bool removed = false;
    EnterCriticalSection(&lock);
    if (impl_->slots[slot] == s) {
        impl_->slots[slot] = NULL;
        if (impl_->liveCount > 0) --impl_->liveCount;
        s->Release();       // drop the array's reference
        removed = true;
    }
    LeaveCriticalSection(&lock);
    if (removed) {
        LOG(1, 0x1DC, L"[session], removed, port-id:%u, session-id:%I64x, session:%p",
            L"session", L"Port::RemoveBySession", id_, s->id, s);
    }
    return removed;
}

void Port::RemoveSession(Session* s) { RemoveBySession(s); }

} // namespace blood
