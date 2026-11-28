// BloodLib - channels (original: Channel.h / Channel.cpp).
//
// A Channel is the object a Session is attached to once the peer has authenticated (a game world
// entry, an InfoGate entry, the manager session object). A ChannelManager ("port handler") is the
// per-port dispatcher the network calls:
//
//   vtable +0x18 OnAccept(session)        +0x20 OnConnect(session)
//          +0x28 OnClose(session)         +0x30 PacketHandler(session, packet)
//
// Packet handlers have the fixed signature   bool Handler(Session* session, Packet* packet)
#pragma once
#include "BloodLib.h"

namespace blood {

class Session;
struct Packet;

class Channel : public RefCntObject {
public:
    Channel();
    virtual ~Channel();

    // Attaches `session` to this channel (vtable +0x20). Asserts that no session is bound.
    void Bind(Session* session);                               // sub_31A20
    // Removes the binding (vtable +0x28). With immediate == false the actual unbind is deferred
    // (DelayedRelease) so that the session is not touched from inside a completion callback.
    void Detach(Session* session, bool immediate);             // sub_31AE0
    Session* GetSession();                                     // sub_31C90 (+0x30, AddRef; NULL if unbound)
    bool SendFmt(const char* fmt, ...);                        // sub_31CD0
    bool SendPacketPtr(Packet* packet);                        // sub_31D30
    void CloseSession();                                       // sub_31DC0: detach, close the session, remove it from its port

    // vtable +0x38: abstract in the base. Game channel: idle time (ms since daemon start);
    // InfoGate channel: its world id. The dispatcher logs it as the second value of every record.
    virtual u64 GetChannelValue() = 0;

    Session* session;          // +0x18 bound session (one reference held while bound)
    bool sessionInvalid;       // +0x21 "unbound" flag: GetSession returns NULL when set

private:
    static void UnbindIfEqual(Channel* channel, Session* session);   // sub_31C30
    static void DelayedUnbind(RefCntObject* channel, RefCntObject* session);
    bool useDelayedRelease_;   // original Channel+0x28
};

// bool Handler(Session*, Packet*) - one entry of a port's handler table.
typedef bool (*PacketHandlerFn)(Session* session, Packet* packet);

class ChannelManager : public RefCntObject {
public:
    ChannelManager();
    virtual ~ChannelManager();

    virtual bool OnAccept(Session* session) { return true; }            // +0x18
    virtual bool OnConnect(Session* session) { return false; }          // +0x20 (a listen-only port)
    virtual void OnClose(Session* session) {}                            // +0x28
    virtual bool PacketHandler(Session* session, Packet* packet) = 0;   // +0x30
};

} // namespace blood
