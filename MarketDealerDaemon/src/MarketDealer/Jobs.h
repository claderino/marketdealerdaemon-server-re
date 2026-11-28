// Jobs.h - job contexts and local helpers shared between Channels.cpp and Jobs.cpp.
// The packet handlers themselves are declared in Channels.h (the original packet dispatch
// table); this header only adds the reconstructed job objects and the few helpers that the
// BloodLib interface does not provide (a cursor for PDR repeat blocks, config access).
#pragma once
#include "Channels.h"
#include "DealerState.h"

#include <string>
#include <vector>

namespace market {

// Implemented in DealerState.cpp - declared here so the job translation unit can use the same
// local configuration reader without touching a shared header.
int DealerConfigInt(const wchar_t* name, int defaultValue);

// Dealer-only options of market_dealerd.config.xml. The shared BloodLib DaemonConfig only
// carries the market-reader option set, so the extra values are read from the config XML.
struct DealerJobConfig {
    int serviceWorldId;
    int ruleResetTime;
    int concurrentSaleCount;
    int accumulatedSaleCount;
    int concurrentBidCount;
    int bidPriceUnitRatio;   // percent, converted to a bid unit price by / 100
};
DealerJobConfig JobConfig();

// Raw field reader for request repeat blocks. Packet_Decompose always starts at the packet
// body (after the command) and BloodLib exposes no decode cursor, so the PDR-style blocks
// ("Cq;", "CQqq;") are walked with this small local helper; all fixed fields are still read
// with blood::Packet_Decompose (the same format engine the original uses).
class RawPacketReader {
public:
    explicit RawPacketReader(blood::Packet* packet, size_t startOffset = 2);
    bool Has(size_t bytes) const;
    u8   U8();
    u16  U16();
    u32  U32();
    u64  U64();
    void Guid(unsigned char out[16]);
    std::wstring String();
    size_t Remaining() const { return bytes_ ? (len_ > off_ ? len_ - off_ : 0) : 0; }
private:
    const u8* bytes_;
    size_t off_;
    size_t len_;
};

} // namespace market
