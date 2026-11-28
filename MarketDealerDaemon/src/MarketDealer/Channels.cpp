// Channels.cpp - agent/manager session handlers and the packet dispatch tables.
// Original modules: AgentChannel.cpp, ManagerChannel.cpp, AgentPacketHandler.cpp,
// ManagerPacketHandler.cpp. Log records keep the original file names, line numbers and tags.
#include "Jobs.h"
#include "../BloodLib/Daemon.h"
#include "../BloodLib/Log.h"

SOURCE_FILE("AgentChannel.cpp");

namespace market {

namespace {
AgentChannelMgr* g_agentMgr = NULL;
ManagerChannelMgr* g_managerMgr = NULL;

const wchar_t* const kAgentTag     = L"agent channel";
const wchar_t* const kPacketTag    = L"agent packet handler";
const wchar_t* const kManagerTag   = L"manager channel";
const wchar_t* const kMgrPacketTag = L"manager packet handler";

// hello packets are logged as AgentPacketHandler.cpp / ManagerPacketHandler.cpp
const wchar_t* const kFileAgentPacket = L"AgentPacketHandler.cpp";
const wchar_t* const kFileMgrPacket   = L"ManagerPacketHandler.cpp";

const u16 kMarketDealerPacketVersion = 14;
const u16 kMarketAgentPacketVersion  = 8;
const u16 kEconomyCommonVersion      = 10;
const u16 kMarketManagerPacketVersion = 4;

#define LOGHELLO(level, file, line, ...) blood::LogWrite((level), (file), (line), __VA_ARGS__)

u32 SessionIndex(const blood::Session* s) {
    return s ? (u32)(s->id & 0xffffffff) : 0;
}
}

// =============================================================================================
// Agent channel manager
// =============================================================================================
AgentChannelMgr::AgentChannelMgr() : unauthCmd_(1) {
    memset(handlers_, 0, sizeof(handlers_));
    handlers_[1]  = &HandleMarketDealerHelloReq;

    // Retrieve jobs. Reply commands 5/6, 8/9 and 11/12 are OUTBOUND only - the original has no
    // inbound handler on cmd 11 (it logs "invalid packet command of marketdealer, command:11").
    handlers_[4]  = &HandleMarketDealerRetrieveSaleListReq;
    handlers_[7]  = &HandleMarketDealerRetrieveBidListReq;
    handlers_[10] = &HandleMarketDealerRetrieveBidRankStatusReq;

    // Transaction jobs (JOBS.md table).
    handlers_[13] = &HandleMarketDealerReserveSaleReq;
    handlers_[16] = &HandleMarketDealerCancelSaleReservationReq;
    handlers_[19] = &HandleMarketDealerRegisterSaleReq;
    handlers_[22] = &HandleMarketDealerUpdateSalePriceReq;
    handlers_[25] = &HandleMarketDealerAbandonSaleReq;
    handlers_[28] = &HandleMarketDealerReserveBidReq;
    handlers_[31] = &HandleMarketDealerCancelBidReservationReq;
    handlers_[34] = &HandleMarketDealerRegisterBidReq;
    handlers_[37] = &HandleMarketDealerUpdateBidPriceReq;
    handlers_[40] = &HandleMarketDealerAbandonBidReq;
    handlers_[43] = &HandleMarketDealerReservePurchaseReq;
    handlers_[46] = &HandleMarketDealerCancelPurchaseReservationReq;
    handlers_[49] = &HandleMarketDealerRegisterPurchaseReq;

    // Delivery status jobs (OK/FAIL replies are +1/+2).
    handlers_[52] = &HandleMarketDealerUpdateStatusToReportSuccessReq;
    handlers_[55] = &HandleMarketDealerUpdateStatusToPawnRemovalFailureReq;
    handlers_[58] = &HandleMarketDealerUpdateStatusToPawnRemovalSuccessReq;
    handlers_[61] = &HandleMarketDealerUpdateStatusToPostRegistrationFailureReq;
    handlers_[64] = &HandleMarketDealerUpdateStatusToPostRegistrationSuccessReq;
    handlers_[67] = &HandleMarketDealerUpdateStatusToRetryReadyReq;

    // Reservation lists.
    handlers_[70] = &HandleMarketDealerRetrieveReservationListReq;
    handlers_[73] = &HandleMarketDealerCancelReservationListReq;
}

AgentChannelMgr* TheAgentChannelMgr() {
    if (!g_agentMgr) g_agentMgr = new AgentChannelMgr();
    return g_agentMgr;
}

bool AgentChannelMgr::OnAccept(blood::Session* session) {
    LOG(3, 0x70,
        L"[%s], %s; accepted agent session, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
        kAgentTag, L"AgentSessionHandler::OnAccept", session ? session->id : 0,
        session ? session->portId : 0, SessionIndex(session));
    return true;
}

bool AgentChannelMgr::OnConnect(blood::Session* session) {
    LOG(0, 0x76,
        L"[%s], %s; cannot use AgentSessionHandler::OnConnect handler, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
        kAgentTag, L"AgentSessionHandler::OnConnect", session ? session->id : 0,
        session ? session->portId : 0, SessionIndex(session));
    return false;
}

void AgentChannelMgr::OnClose(blood::Session* session) {
    if (!session) return;
    blood::Channel* channel = session->GetChannel();
    if (channel && !session->unbound) {
        AgentChannel* agent = static_cast<AgentChannel*>(channel);
        LOG(3, 0x8b,
            L"[%s], %s; closed connection with client agent session, agentWid:%u, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
            kAgentTag, L"AgentSessionHandler::OnClose", agent->agentWid, session->id,
            session->portId, SessionIndex(session));
        channel->Detach(session, false);
        channel->Release();
    } else {
        if (channel) channel->Release();
        LOG(3, 0x8f,
            L"[%s], %s; closed connection with unknown agent session, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
            kAgentTag, L"AgentSessionHandler::OnClose", session->id, session->portId,
            SessionIndex(session));
    }
}

bool AgentChannelMgr::PacketHandler(blood::Session* session, blood::Packet* packet) {
    if (!packet || !packet->current) {
        LOG(0, 0x97,
            L"[%s], %s; invalid packet; packet command is null, cmd:0x%p, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
            kAgentTag, L"AgentSessionHandler::PacketHandler", (void*)0,
            session ? session->id : 0, session ? session->portId : 0, SessionIndex(session));
        return false;
    }
    u16 cmd = blood::Packet_GetCommand(packet);
    blood::Channel* channel = session ? session->GetChannel() : NULL;
    if (channel && !session->unbound) {
        AgentChannel* agent = static_cast<AgentChannel*>(channel);
        bool result = false;
        if (cmd >= 1 && cmd < 0x50 && handlers_[cmd]) {
            result = handlers_[cmd](session, packet);
        } else {
            LOG(0, 0xbc,
                L"[%s], %s; invalid packet command of marketdealer, command:%d, agentWid:%u, connectionType:%d, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
                kAgentTag, L"AgentSessionHandler::PacketHandler", (int)cmd, agent->agentWid, 1,
                session ? session->id : 0, session ? session->portId : 0, SessionIndex(session));
        }
        channel->Release();
        return result;
    }
    if (channel) channel->Release();
    if (cmd == unauthCmd_ && handlers_[cmd]) return handlers_[cmd](session, packet);
    LOG(0, 0xaa,
        L"[%s], %s; invalid packet command of not authorized session, command:%d, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
        kAgentTag, L"AgentSessionHandler::PacketHandler", (int)cmd,
        session ? session->id : 0, session ? session->portId : 0, SessionIndex(session));
    return false;
}

// ---------------------------------------------------------------------------------------------
// Agent hello (cmd 1): "hhhhhQ" = cmd, dealer version, agent version, common version,
// agentWid, connectionType(u8). Success "h" (2); failure "hh" (3, reason).
// ---------------------------------------------------------------------------------------------
bool HandleMarketDealerHelloReq(blood::Session* session, blood::Packet* packet) {
    LOGHELLO(1, kFileAgentPacket, 0x27, L"[%s], %s; <BEGIN PACKET HANDLER>",
             kPacketTag, L"HandleMarketDealerHelloReq");
    u16 cmd = 0, dealerVersion = 0, agentVersion = 0, commonVersion = 0, agentWid = 0;
    u8 connectionType = 0;
    u16 reason = 0;
    if (blood::Packet_Decompose(packet, "hhhhhQ", &cmd, &dealerVersion, &agentVersion,
                                &commonVersion, &agentWid, &connectionType) == 0) {
        LOGHELLO(0, kFileAgentPacket, 0x39, L"[%s], %s; failed to decompose packet",
                 kPacketTag, L"HandleMarketDealerHelloReq");
        reason = 2;
    } else {
        LOGHELLO(1, kFileAgentPacket, 0x3e,
            L"[%s], %s; decomposed packet, marketdealer-packet-version:%d, marketagent-packet-version:%d, economy-common-packet-version:%d, agentWid:%u, connectionType:%d",
            kPacketTag, L"HandleMarketDealerHelloReq", (int)dealerVersion, (int)agentVersion,
            (int)commonVersion, (int)agentWid, (int)connectionType);
        if (dealerVersion != kMarketDealerPacketVersion || agentVersion != kMarketAgentPacketVersion ||
            commonVersion != kEconomyCommonVersion) {
            LOGHELLO(0, kFileAgentPacket, 0x4a,
                L"[%s], %s; invalid packet version, my marketdealer-packet-version:%d, client version:%d, my economy-common-packet-version:%d, client version:%d",
                kPacketTag, L"HandleMarketDealerHelloReq", (int)kMarketDealerPacketVersion,
                (int)dealerVersion, (int)kEconomyCommonVersion, (int)commonVersion);
            reason = 5;
        } else if (connectionType > 1) {
            // Defensive: the decomp only checks versions; an unknown connection type cannot be
            // dispatched by the channel handler table, so reject it here with reason 6.
            reason = 6;
        }
    }
    if (reason) {
        blood::Session::SendFmt(session, "hh", 3, (int)reason);
        LOGHELLO(3, kFileAgentPacket, 0x7b,
            L"[%s], %s; sent hello failure ack, agentWid:%u, failReason:%d",
            kPacketTag, L"HandleMarketDealerHelloReq", (int)agentWid, (int)reason);
        LOGHELLO(1, kFileAgentPacket, 0x80, L"[%s], %s; <END PACKET HANDLER>",
                 kPacketTag, L"HandleMarketDealerHelloReq");
        return false;
    }
    AgentChannel* channel = new AgentChannel(agentWid);
    channel->Bind(session);
    blood::Session::SendFmt(session, "h", 2);
    LOGHELLO(3, kFileAgentPacket, 0x74, L"[%s], %s; sent hello success ack, agentWid:%u",
             kPacketTag, L"HandleMarketDealerHelloReq", (int)agentWid);
    LOGHELLO(1, kFileAgentPacket, 0x76, L"[%s], %s; <END PACKET HANDLER>",
             kPacketTag, L"HandleMarketDealerHelloReq");
    return true;
}

// =============================================================================================
// Manager channel manager
// =============================================================================================
ManagerChannelMgr::ManagerChannelMgr() : unauthCmd_(1) {
    memset(handlers_, 0, sizeof(handlers_));
    handlers_[1]  = &HandleMarketManagerHelloReq;
    handlers_[4]  = &HandleMarketManagerSuspendSaleReq;
    handlers_[7]  = &HandleMarketManagerRetrySingleDeliveryFailureReq;
    handlers_[10] = &HandleMarketManagerRetryAllDeliveryFailureReq;
    handlers_[13] = &HandleMarketManagerUpdateStatusToReportFailureReq;
}

ManagerChannelMgr* TheManagerChannelMgr() {
    if (!g_managerMgr) g_managerMgr = new ManagerChannelMgr();
    return g_managerMgr;
}

bool ManagerChannelMgr::OnAccept(blood::Session* session) {
    LOG(3, 0x20,
        L"[%s], %s; accepted manager session, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
        kManagerTag, L"ManagerSessionHandler::OnAccept", session ? session->id : 0,
        session ? session->portId : 0, SessionIndex(session));
    return true;
}

bool ManagerChannelMgr::OnConnect(blood::Session* session) {
    LOG(0, 0x26,
        L"[%s], %s; cannot use ManagerSessionHandler::OnConnect handler, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
        kManagerTag, L"ManagerSessionHandler::OnConnect", session ? session->id : 0,
        session ? session->portId : 0, SessionIndex(session));
    return false;
}

void ManagerChannelMgr::OnClose(blood::Session* session) {
    if (!session) return;
    blood::Channel* channel = session->GetChannel();
    if (channel && !session->unbound) {
        ManagerChannel* manager = static_cast<ManagerChannel*>(channel);
        LOG(3, 0x33,
            L"[%s], %s; closed connection with manager session, wid:%u, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
            kManagerTag, L"ManagerSessionHandler::OnClose", manager->managerWid, session->id,
            session->portId, SessionIndex(session));
        channel->Detach(session, false);
        channel->Release();
    } else {
        if (channel) channel->Release();
        LOG(3, 0x36,
            L"[%s], %s; closed connection with unknown manager session, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
            kManagerTag, L"ManagerSessionHandler::OnClose", session->id, session->portId,
            SessionIndex(session));
    }
}

bool ManagerChannelMgr::PacketHandler(blood::Session* session, blood::Packet* packet) {
    if (!packet || !packet->current) {
        LOG(0, 0x3e,
            L"[%s], %s; invalid packet; command is null, cmd:0x%p, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
            kManagerTag, L"ManagerSessionHandler::PacketHandler", (void*)0,
            session ? session->id : 0, session ? session->portId : 0, SessionIndex(session));
        return false;
    }
    u16 cmd = blood::Packet_GetCommand(packet);
    blood::Channel* channel = session ? session->GetChannel() : NULL;
    if (channel && !session->unbound) {
        ManagerChannel* manager = static_cast<ManagerChannel*>(channel);
        bool result = false;
        if (cmd >= 1 && cmd < 0x10 && handlers_[cmd]) {
            result = handlers_[cmd](session, packet);
        } else {
            LOG(0, 0x5b,
                L"[%s], %s; invalid manager packet command, command:%d, managerWid:%u, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
                kManagerTag, L"ManagerSessionHandler::PacketHandler", (int)cmd,
                manager->managerWid, session ? session->id : 0, session ? session->portId : 0,
                SessionIndex(session));
        }
        channel->Release();
        return result;
    }
    if (channel) channel->Release();
    if (cmd == unauthCmd_ && handlers_[cmd]) return handlers_[cmd](session, packet);
    LOG(0, 0x4f,
        L"[%s], %s; invalid packet command of not authorized session, command:%d, sessionId:0x%I64X, portId:%u, sessionIndex:%u",
        kManagerTag, L"ManagerSessionHandler::PacketHandler", (int)cmd,
        session ? session->id : 0, session ? session->portId : 0, SessionIndex(session));
    return false;
}

// ---------------------------------------------------------------------------------------------
// Manager hello (cmd 1): "hhhh" = cmd, manager version, common version, managerWid.
// Success "h" (2); failure "hh" (3, reason 2 / 4).
// ---------------------------------------------------------------------------------------------
bool HandleMarketManagerHelloReq(blood::Session* session, blood::Packet* packet) {
    LOGHELLO(1, kFileMgrPacket, 0x21, L"[%s], %s; <BEGIN PACKET HANDLER>",
             kMgrPacketTag, L"HandleMarketManagerHelloReq");
    u16 cmd = 0, myVersion = 0, commonVersion = 0, managerWid = 0;
    u16 reason = 0;
    if (blood::Packet_Decompose(packet, "hhhh", &cmd, &myVersion, &commonVersion, &managerWid) == 0) {
        LOGHELLO(0, kFileMgrPacket, 0x2f, L"[%s], %s; failed to decompose packet",
                 kMgrPacketTag, L"HandleMarketManagerHelloReq");
        reason = 2;
    } else {
        LOGHELLO(1, kFileMgrPacket, 0x34,
            L"[%s], %s; decomposed packet, marketmanager-packet-version:%d, economy-common-packet-version:%d, managerWid:%u",
            kMgrPacketTag, L"HandleMarketManagerHelloReq", (int)myVersion,
            (int)commonVersion, (int)managerWid);
        if (myVersion != kMarketManagerPacketVersion || commonVersion != kEconomyCommonVersion) {
            LOGHELLO(0, kFileMgrPacket, 0x39,
                L"[%s], %s; invalid packet version, my marketmanager-packet-version:%d, client version:%d, my economy-common-packet-version:%d, client version:%d",
                kMgrPacketTag, L"HandleMarketManagerHelloReq", (int)kMarketManagerPacketVersion,
                (int)myVersion, (int)kEconomyCommonVersion, (int)commonVersion);
            reason = 4;
        }
    }
    if (reason) {
        blood::Session::SendFmt(session, "hh", 3, (int)reason);
        LOGHELLO(3, kFileMgrPacket, 0x4c,
            L"[%s], %s; sent hello failure ack, managerWid:%u, failReason:%d",
            kMgrPacketTag, L"HandleMarketManagerHelloReq", (int)managerWid, (int)reason);
        LOGHELLO(1, kFileMgrPacket, 0x51, L"[%s], %s; <END PACKET HANDLER>",
                 kMgrPacketTag, L"HandleMarketManagerHelloReq");
        return false;
    }
    ManagerChannel* channel = new ManagerChannel(managerWid);
    channel->Bind(session);
    blood::Session::SendFmt(session, "h", 2);
    LOGHELLO(3, kFileMgrPacket, 0x44, L"[%s], %s; sent hello success ack, managerWid:%u",
             kMgrPacketTag, L"HandleMarketManagerHelloReq", (int)managerWid);
    LOGHELLO(1, kFileMgrPacket, 0x47, L"[%s], %s; <END PACKET HANDLER>",
             kMgrPacketTag, L"HandleMarketManagerHelloReq");
    return true;
}

} // namespace market
