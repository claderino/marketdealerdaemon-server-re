// BloodLib - thread-free packet handler dispatch (original: ..\Economy\Shared\ThreadFreePacketPump.cpp).
#include "ThreadFreePacketPump.h"
#include "NetworkInternal.h"
#include "Log.h"

SOURCE_FILE("ThreadFreePacketPump.cpp");

namespace blood {

static u64 g_pumpSequence = 0;

namespace {

class PumpJobBase : public EventObject {
public:
    PumpJobBase() : id_(++g_pumpSequence), session_(NULL), handler_(NULL) {}
    ~PumpJobBase() {
        if (session_ != NULL) session_->Release();
    }

    u32 EventClass() override { return kPumpEventClass; }
    u64 id() const { return id_; }
    Session* session() const { return session_; }
    PacketHandlerFn handler() const { return handler_; }

protected:
    bool SetHandler(Session* session, PacketHandlerFn handler) {
        u64 sid = session != NULL ? session->id : 0;
        if (session == NULL || handler == NULL) {
            CRASH(0x26,
                  L"== CRASH == [packet-pump], 0x%016I64X, invalid parameter, "
                  L"session:0x%p, handler:0x%p",
                  L"packet-pump", L"PumpJob::SetHandler", sid, session, handler);
            return false;
        }
        session_ = session;
        handler_ = handler;
        session->AddRef();
        return true;
    }

    u64 id_;
    Session* session_;
    PacketHandlerFn handler_;
};

class PacketPumpJob : public PumpJobBase {
public:
    PacketPumpJob() { Packet_Init(&packet_); }
    ~PacketPumpJob() { Packet_Release(&packet_); }

    bool Init(Session* session, Packet* packet, PacketHandlerFn handler) {
        u64 sid = session != NULL ? session->id : 0;
        if (packet == NULL || !SetHandler(session, handler)) {
            CRASH(0x46,
                  L"== CRASH == [packet-pump], 0x%016I64X, invalid parameter, "
                  L"session:0x%p, packet:0x%p, handler:0x%p",
                  L"packet-pump", L"PacketPumpJob::Init", sid, session, packet, handler);
            return false;
        }
        packet_ = *packet;
        return true;
    }

    bool HandleEvent(OVERLAPPED*, u32) override {
        int cmd = Packet_GetCommand(&packet_);
        LOG(1, 0x57,
            L"[packet-pump], handle start, %I64u, session:0x%016I64X, command:%d",
            L"packet-pump", L"PacketPumpJob::Handle", id_, session_->id, cmd);
        handler_(session_, &packet_);
        LOG(1, 0x5D,
            L"[packet-pump], handle end, %I64u, session:0x%016I64X, command:%d",
            L"packet-pump", L"PacketPumpJob::Handle", id_, session_->id, cmd);
        Release();   // the completion key's reference
        return true;
    }

private:
    Packet packet_;
};

class FragmentPumpJob : public PumpJobBase {
public:
    FragmentPumpJob() : fragment_(NULL) {}
    ~FragmentPumpJob() { delete fragment_; }

    bool Init(Session* session, FragmentPacketConcatenater* fpc, PacketHandlerFn handler) {
        u64 sid = session != NULL ? session->id : 0;
        if (fpc == NULL || !SetHandler(session, handler)) {
            CRASH(0x79,
                  L"== CRASH == [packet-pump], 0x%016I64X, invalid parameter, "
                  L"session:0x%p, fpc:0x%p, handler:0x%p",
                  L"packet-pump", L"FragmentPumpJob::Init", sid, session, fpc, handler);
            return false;
        }
        fragment_ = fpc;
        return true;
    }

    bool HandleEvent(OVERLAPPED*, u32) override {
        int cmd = fragment_ != NULL ? (int)fragment_->command_ : 0;
        LOG(1, 0x8A,
            L"[packet-pump], handle start, %I64u, session:0x%016I64X, command:%d",
            L"packet-pump", L"FragmentPumpJob::Handle", id_, session_->id, cmd);
        handler_(session_, reinterpret_cast<Packet*>(fragment_));
        LOG(1, 0x90,
            L"[packet-pump], handle end, %I64u, session:0x%016I64X, command:%d",
            L"packet-pump", L"FragmentPumpJob::Handle", id_, session_->id, cmd);
        Release();
        return true;
    }

private:
    FragmentPacketConcatenater* fragment_;
};

bool PostPacket(HANDLE iocp, Session* session, Packet* packet, int cmd,
                PacketHandlerFn handler) {
    Packet copy;
    Packet_Init(&copy);
    Packet_CopyBody(packet, &copy);
    PacketPumpJob* job = new PacketPumpJob;
    if (!job->Init(session, &copy, handler)) {
        LOG(0, 0xB3,
            L"[packet-pump], pump packet fail; init pump fail, event-id:%u, iocp:%I64u, "
            L"session:0x%016I64X, cmd:%d",
            L"packet-pump", L"ThreadFreePacketPump::PostPacket", 0x80u,
            (u64)(ULONG_PTR)iocp, session ? session->id : (u64)0, cmd);
        Packet_Release(&copy);
        job->Release();
        return false;
    }
    LOG(1, 0xBB, L"[packet-pump], post, %I64u",
        L"packet-pump", L"ThreadFreePacketPump::PostPacket", job->id());
    if (PostQueuedCompletionStatus(iocp, 0, (ULONG_PTR)job, NULL) == FALSE) {
        LOG(0, 0xC0,
            L"[packet-pump], post packet pump fail; switch to dedicated thread handing, "
            L"event-id:%u, iocp:%I64u, session:0x%016I64X, cmd:%d",
            L"packet-pump", L"ThreadFreePacketPump::PostPacket", 0x80u,
            (u64)(ULONG_PTR)iocp, session ? session->id : (u64)0, cmd);
        bool ok = handler(session, &copy);
        job->Release();
        return ok;
    }
    return true;
}

bool PostFragment(HANDLE iocp, Session* session, Packet* packet, int cmd,
                  PacketHandlerFn handler) {
    if (session->concatenater == NULL) {
        FragmentPacketConcatenater proto;
        session->SetFragmentConcatenater(&proto);
    }
    FragmentPacketConcatenater* concat = session->concatenater;
    bool complete = false;
    if (concat == NULL || !concat->SessionAdd(packet->current, &complete)) {
        LOG(0, 0xD9,
            L"[packet-pump], concatenate fragment packet fail, event-id:%u, iocp:%I64u, "
            L"session:0x%016I64X, cmd:%d",
            L"packet-pump", L"ThreadFreePacketPump::PostFragmentPacket", 0x80u,
            (u64)(ULONG_PTR)iocp, session->id, cmd);
        if (concat) concat->Reset();
        return true;
    }
    if (!complete) return true;
    FragmentPacketConcatenater* copy = new FragmentPacketConcatenater;
    if (!copy->Clone(concat)) {
        LOG(0, 0xE3,
            L"[packet-pump], fragment packet concatenater copy fail, event-id:%u, iocp:%I64u, "
            L"session:0x%016I64X, cmd:%d",
            L"packet-pump", L"ThreadFreePacketPump::PostFragmentPacket", 0x80u,
            (u64)(ULONG_PTR)iocp, session->id, cmd);
        delete copy;
        concat->Reset();
        return true;
    }
    concat->Reset();
    FragmentPumpJob* job = new FragmentPumpJob;
    if (!job->Init(session, copy, handler)) {
        LOG(0, 0xEC,
            L"[packet-pump], pump fragment packet fail; init pump fail, event-id:%u, iocp:%I64u, "
            L"session:0x%016I64X, cmd:%d",
            L"packet-pump", L"ThreadFreePacketPump::PostFragmentPacket", 0x80u,
            (u64)(ULONG_PTR)iocp, session->id, cmd);
        delete copy;
        job->Release();
        return true;
    }
    LOG(1, 0xF4, L"[packet-pump], post, %I64u",
        L"packet-pump", L"ThreadFreePacketPump::PostFragmentPacket", job->id());
    if (PostQueuedCompletionStatus(iocp, 0, (ULONG_PTR)job, NULL) == FALSE) {
        LOG(0, 0xF9,
            L"[packet-pump], post fragment packet pump fail; switch to dedicated thread handing, "
            L"event-id:%u, iocp:%I64u, session:0x%016I64X, cmd:%d",
            L"packet-pump", L"ThreadFreePacketPump::PostFragmentPacket", 0x80u,
            (u64)(ULONG_PTR)iocp, session->id, cmd);
        bool ok = handler(session, reinterpret_cast<Packet*>(copy));
        job->Release();
        return ok;
    }
    return true;
}

} // namespace

bool PacketPumpDispatch(HANDLE iocp, Session* session, Packet* packet, int cmd, int cmdOffset,
                        PacketHandlerFn* handlers, PacketHandlerFn* fragmentHandlers) {
    int index = cmd - cmdOffset;
    if (iocp == INVALID_HANDLE_VALUE || session == NULL || packet == NULL ||
        handlers == NULL || fragmentHandlers == NULL || index < 0) {
        CRASH(0x106,
              L"== CRASH == [packet-pump], invalid parameter, event-id:%u, iocp:%I64u, "
              L"session:0x%p, packet:0x%p, cmd:%d, offset:%d, PH:0x%p, fragmentPH:0x%p",
              L"packet-pump", L"ThreadFreePacketPump::Dispatch", 0x80u,
              (u64)(ULONG_PTR)iocp, session, packet, cmd, cmdOffset, handlers, fragmentHandlers);
        return false;
    }
    if (fragmentHandlers[index] != NULL) {
        return PostFragment(iocp, session, packet, cmd, fragmentHandlers[index]);
    }
    return PostPacket(iocp, session, packet, cmd, handlers[index]);
}

} // namespace blood
