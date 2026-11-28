// MarketDB - clean-room ODBC access to MarketDB (original: MarketDB.cpp / Db.cpp).
// All calls use the same stored procedures and parameter order as the original daemon.
#pragma once
#include "../BloodLib/BloodLib.h"
#include "../BloodLib/Db.h"
#include <string>
#include <vector>
#include <map>

namespace market {

using blood::u8; using blood::u16; using blood::u32; using blood::u64;
using blood::i8; using blood::i16; using blood::i32; using blood::i64;

// A tagged ODBC parameter/result value. `outputs` entries must be pre-filled with the
// desired kind (and, for strings, a sized buffer); Call() binds them as SQL_PARAM_OUTPUT.
struct SqlValue {
    enum Kind { I32 = 0, U64 = 1, Str = 2, Guid = 3, Ts = 4 };
    Kind kind;
    i32 i;
    u64 u;
    std::wstring s;
    unsigned char guid[16];
    SQL_TIMESTAMP_STRUCT ts;
    SqlValue() : kind(I32), i(0), u(0) { memset(guid, 0, sizeof(guid)); memset(&ts, 0, sizeof(ts)); }
    static SqlValue Int(i32 v) { SqlValue x; x.kind = I32; x.i = v; return x; }
    static SqlValue Big(u64 v) { SqlValue x; x.kind = U64; x.u = v; return x; }
    static SqlValue Text(const wchar_t* v, int maxChars = 0) {
        SqlValue x; x.kind = Str; x.s = v ? v : L"";
        if (maxChars > 0 && (int)x.s.size() > maxChars) x.s.resize(maxChars);
        return x;
    }
    static SqlValue GuidVal(const unsigned char* g) {
        SqlValue x; x.kind = Guid; if (g) memcpy(x.guid, g, 16); return x;
    }
    static SqlValue Time(time_t t) {
        SqlValue x; x.kind = Ts; blood::Db::TimeToTimestamp(t, &x.ts); return x;
    }
};

struct SqlRow { std::vector<SqlValue> cols; };

namespace MarketDB {
bool Init(const wchar_t* connectionString);
void Close();
// procName: "usp_ReserveSale" (without the {?=CALL dbo....} wrapper).
// params: the procedure's declared parameters in order (the return value is added as ?1).
// outputs: optional output-parameter slots, in parameter order.
// rows: optional result rows.
// ret: optional returned value from the CALL wrapper.
bool Call(const wchar_t* procName, const std::vector<SqlValue>& params,
          std::vector<SqlValue>* outputs, std::vector<SqlRow>* rows, int* ret);

// Convenience loaders used at startup (they fill the in-memory contexts).
struct SaleRow {
    u64 saleId; u16 saleType; u16 sellerWid; u64 sellerPcId;
    std::wstring sellerWorldName, sellerName;
    u64 salePrice, unitPrice, bidUnitPrice, topBidPrice;
    int saleStatus; time_t registrationTime, lastStatusUpdateTime, saleExpirationTime;
    u64 pawnId;
    i32 itemCommonCategory, itemFirstCategory, itemSecondCategory, itemThirdCategory;
    i32 itemType, itemDataId, itemLevel, itemExp, itemAmount, itemGrade, itemEquipLevel;
    u64 itemInstanceId; std::wstring itemXmlData;
    SaleRow() : saleId(0), saleType(0), sellerWid(0), sellerPcId(0), salePrice(0), unitPrice(0),
                bidUnitPrice(0), topBidPrice(0), saleStatus(0), registrationTime(0),
                lastStatusUpdateTime(0), saleExpirationTime(0), pawnId(0),
                itemCommonCategory(0), itemFirstCategory(0), itemSecondCategory(0),
                itemThirdCategory(0), itemType(0), itemDataId(0), itemLevel(0), itemExp(0),
                itemAmount(0), itemGrade(0), itemEquipLevel(0), itemInstanceId(0) {}
};
struct BidRow {
    u64 saleId, bidId, bidderPcId, pawnId, bidPrice, newUnitPrice;
    u16 bidderWid; std::wstring bidderWorldName, bidderName;
    BidRow() : saleId(0), bidId(0), bidderPcId(0), pawnId(0), bidPrice(0),
               newUnitPrice(0), bidderWid(0) {}
};
struct PurchaseRow {
    u64 saleId, purchaseId, purchaserPcId, pawnId, purchasePrice;
    u16 purchaserWid; std::wstring purchaserWorldName, purchaserName;
    PurchaseRow() : saleId(0), purchaseId(0), purchaserPcId(0), pawnId(0),
                    purchasePrice(0), purchaserWid(0) {}
};
struct DeliveryRow {
    u64 deliveryId, saleId, serviceId, recipientPcId, moneyAmount;
    int serviceType, status;
    DeliveryRow() : deliveryId(0), saleId(0), serviceId(0), recipientPcId(0),
                    moneyAmount(0), serviceType(0), status(0) {}
};

bool ResetUncompletedDeliveryStatus(int* resetCount);
bool LoadSaleList(std::vector<SaleRow>* rows);
bool LoadBidList(std::vector<BidRow>* rows);
bool LoadPurchaseList(std::vector<PurchaseRow>* rows);
bool LoadDeliveryList(std::vector<DeliveryRow>* rows);
bool RetrieveSaleList(u64 sellerPcId, int searchCount, i32 searchType, i32 orderType,
                      u64 searchKey, std::vector<SaleRow>* rows);
bool RetrieveBidList(u64 bidderPcId, std::vector<BidRow>* rows);
bool RetrieveReservationList(u64 pcId, std::vector<DeliveryRow>* rows);
bool SetTaxRateTable(bool gross, const std::vector<std::pair<i64, i32> >& table);
} // namespace MarketDB

} // namespace market
