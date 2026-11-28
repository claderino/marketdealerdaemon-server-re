// BloodLib - session channels (original: source\Channel.cpp).
#include "Channel.h"
#include "NetworkInternal.h"
#include "Log.h"

SOURCE_FILE("Channel.cpp");

namespace blood {

ChannelManager::ChannelManager() {}
ChannelManager::~ChannelManager() {}

Channel::Channel() : session(NULL), sessionInvalid(false), useDelayedRelease_(true) {}
Channel::~Channel() {
    if (session != NULL) {
        if (session->channel == this) {
            session->channel = NULL;
            Release();
        }
        session->Release();
        session = NULL;
    }
}

void Channel::Bind(Session* s) {
    if (s == NULL || session != NULL) {
        CRASH(0x35, L"== CRASH == ASSERT CRASH", L"channel", L"Channel::Bind");
        return;
    }
    s->AddRef();
    session = s;
    sessionInvalid = false;
    if (s->channel == NULL) {
        s->channel = this;
        AddRef();
    }
}

void Channel::Detach(Session* s, bool immediate) {
    if (s != NULL && s != session) {
        LOG(0, 0x44,
            L"Channel(%p, %I64X), session(%p, %I64X), removing session(%p, %I64X)",
            L"channel", L"Channel::Detach", this, GetChannelValue(), s, s->id,
            session, session ? session->id : (u64)0);
    }
    if (!immediate && useDelayedRelease_ && s != NULL) {
        // The original defers the actual unbind so the session is never touched from inside
        // the completion callback that is executing its handler.
        sessionInvalid = true;
        s->unbound = true;
        TheDelayedRelease().Enqueue(DaemonMillis(), &Channel::DelayedUnbind, this, s);
        return;
    }
    Session* old = session;
    session = NULL;
    sessionInvalid = true;
    if (old != NULL) {
        if (old->channel == this) {
            old->channel = NULL;
            Release();
        }
        old->Release();
    }
}

void Channel::DelayedUnbind(RefCntObject* channel, RefCntObject* s) {
    UnbindIfEqual(static_cast<Channel*>(channel), static_cast<Session*>(s));
}

void Channel::UnbindIfEqual(Channel* channel, Session* s) {
    if (channel == NULL) return;
    Session* bound = channel->session;
    if (bound != NULL) {
        channel->session = NULL;
        if (bound->channel == channel) {
            bound->channel = NULL;
            channel->Release();
        }
        bound->Release();
    }
    channel->sessionInvalid = true;
}

Session* Channel::GetSession() {
    if (session == NULL || sessionInvalid) return NULL;
    session->AddRef();
    return session;
}

bool Channel::SendFmt(const char* fmt, ...) {
    Session* s = GetSession();
    if (s == NULL) return false;
    va_list ap;
    va_start(ap, fmt);
    Session::SendPacket(s, fmt, ap);
    va_end(ap);
    s->Release();
    return true;
}

bool Channel::SendPacketPtr(Packet* packet) {
    Session* s = GetSession();
    if (s == NULL) return false;
    Session::SendPacketPtr(s, packet);
    s->Release();
    return true;
}

void Channel::CloseSession() {
    Session* s = GetSession();
    if (s == NULL) return;
    s->Close(true);
    s->RemoveFromPort();
    Detach(s, true);
    s->Release();
}

} // namespace blood
