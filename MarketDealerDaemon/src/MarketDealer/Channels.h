// Agent and manager channel/session handlers (original AgentChannel.cpp / ManagerChannel.cpp /
// AgentPacketHandler.cpp / ManagerPacketHandler.cpp).
#pragma once
#include "../BloodLib/BloodLib.h"
#include "../BloodLib/Channel.h"
#include "../BloodLib/Network.h"
#include "../BloodLib/Packet.h"
#include "../BloodLib/Session.h"

namespace market {

using blood::u8; using blood::u16; using blood::u32; using blood::u64;
using blood::i8; using blood::i16; using blood::i32; using blood::i64;

class AgentChannel : public blood::Channel {
public:
    explicit AgentChannel(u16 wid) : agentWid(wid) {}
    u64 GetChannelValue() override { return agentWid; }
    u16 agentWid;
};

class AgentChannelMgr : public blood::ChannelManager {
public:
    AgentChannelMgr();
    bool OnAccept(blood::Session* session) override;
    bool OnConnect(blood::Session* session) override;
    void OnClose(blood::Session* session) override;
    bool PacketHandler(blood::Session* session, blood::Packet* packet) override;
    blood::PacketHandlerFn handlers_[0x50];
    u16 unauthCmd_;
};
AgentChannelMgr* TheAgentChannelMgr();

class ManagerChannel : public blood::Channel {
public:
    explicit ManagerChannel(u16 wid) : managerWid(wid) {}
    u64 GetChannelValue() override { return managerWid; }
    u16 managerWid;
};

class ManagerChannelMgr : public blood::ChannelManager {
public:
    ManagerChannelMgr();
    bool OnAccept(blood::Session* session) override;
    bool OnConnect(blood::Session* session) override;
    void OnClose(blood::Session* session) override;
    bool PacketHandler(blood::Session* session, blood::Packet* packet) override;
    blood::PacketHandlerFn handlers_[0x10];
    u16 unauthCmd_;
};
ManagerChannelMgr* TheManagerChannelMgr();

// Agent-port handlers (cmd IDs from the original packet dispatch table).
bool HandleMarketDealerHelloReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerRetrieveSaleListReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerRetrieveBidListReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerRetrieveBidRankStatusReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerReserveSaleReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerCancelSaleReservationReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerRegisterSaleReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerUpdateSalePriceReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerAbandonSaleReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerReserveBidReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerCancelBidReservationReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerRegisterBidReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerUpdateBidPriceReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerAbandonBidReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerReservePurchaseReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerCancelPurchaseReservationReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerRegisterPurchaseReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerUpdateStatusToReportSuccessReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerUpdateStatusToRetryReadyReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerUpdateStatusToPawnRemovalFailureReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerUpdateStatusToPawnRemovalSuccessReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerUpdateStatusToPostRegistrationFailureReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerUpdateStatusToPostRegistrationSuccessReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerRetrieveReservationListReq(blood::Session*, blood::Packet*);
bool HandleMarketDealerCancelReservationListReq(blood::Session*, blood::Packet*);

// Manager-port handlers.
bool HandleMarketManagerHelloReq(blood::Session*, blood::Packet*);
bool HandleMarketManagerSuspendSaleReq(blood::Session*, blood::Packet*);
bool HandleMarketManagerRetrySingleDeliveryFailureReq(blood::Session*, blood::Packet*);
bool HandleMarketManagerRetryAllDeliveryFailureReq(blood::Session*, blood::Packet*);
bool HandleMarketManagerUpdateStatusToReportFailureReq(blood::Session*, blood::Packet*);

} // namespace market
