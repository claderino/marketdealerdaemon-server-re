// Shared dealer state: in-memory contexts loaded from MarketDB at startup.
#pragma once
#include "MarketDB.h"
#include <vector>
#include <map>
#include <time.h>

namespace market {

// The dealer's singleton context store (original: SaleContextManager, BidContextManager,
// DeliveryContextManager, MarketDealerList). A single instance is created at startup.
class DealerState {
public:
    static DealerState* Instance();
    std::vector<MarketDB::SaleRow> sales;
    std::vector<MarketDB::BidRow> bids;
    std::vector<MarketDB::PurchaseRow> purchases;
    std::vector<MarketDB::DeliveryRow> deliveries;
    // service-tid (32-bit low part) -> service id, for delivery-report replies
    std::map<u32, u64> deliveryByTid;
    std::vector<std::pair<i64, i32> > saleTaxTable;
    std::vector<std::pair<i64, i32> > grossTaxTable;
    u64 taxTableVersionSale;
    u64 taxTableVersionGross;

    const MarketDB::SaleRow* FindSale(u64 saleId) const;
    const MarketDB::BidRow* FindBid(u64 saleId, u64 bidId) const;
    void Index();
private:
    DealerState() : taxTableVersionSale(0), taxTableVersionGross(0) {}
};

// TaxRateDataManager.cpp - loads the two XML data files and pushes their tables into MarketDB.
bool TaxRateDataInit();
bool TaxRateDataShutdown();

// TimeoutTimer.cpp / DeliveryTimer.cpp
bool StartDealerTimers();
void StopDealerTimers();
void TimeoutTimerHandleEvent();
void DeliveryTimerHandleEvent();

// helper used by the timers and job replies
u64 SecondsUntil(time_t expiration);

} // namespace market
