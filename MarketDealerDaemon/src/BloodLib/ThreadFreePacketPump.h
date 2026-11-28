// BloodLib - "thread free" execution of packet handlers (original: ..\Economy\Shared\ThreadFreePacketPump.cpp).
//
// The dispatcher of a port does not run a handler on the thread that completed the receive
// operation; it copies the packet, wraps (session, handler, packet) in a job object and posts that
// job to the IOCP as a completion key (event id 0x80). The worker thread that dequeues it calls
// handler(session, packet). If the post fails the handler is called inline
// ("switch to dedicated thread handing").
#pragma once
#include "Channel.h"
#include "Packet.h"

namespace blood {

// sub_1FD0. Looks up handlers[cmd - cmdOffset] (fragmentHandlers first). For the normal route the
// packet body is copied and the handler runs from an IOCP job; returns false only on invalid
// parameters (CRASH record).
bool PacketPumpDispatch(HANDLE iocp, Session* session, Packet* packet, int cmd, int cmdOffset,
                        PacketHandlerFn* handlers, PacketHandlerFn* fragmentHandlers);

} // namespace blood
