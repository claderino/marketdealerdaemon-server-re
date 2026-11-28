// MarketDB - clean-room ODBC access to the MarketDB stored procedures.
// Original: MarketDB.cpp.  The SQL text, parameter order, C/SQL bind types, log strings and
// original source line numbers are preserved; the free functions drive BloodLib's DbTransaction
// wrapper (the same skeleton as the proven MarketReader implementation).
#include "MarketDB.h"
#include "../BloodLib/Log.h"

#include <algorithm>
#include <climits>

SOURCE_FILE("MarketDB.cpp");

namespace market {

namespace {

const wchar_t* const kTag = L"market db";
const int kMarketDbId = 1;   // the daemon opens one database connection pool (as MarketReader does)

// Original MarketDB.cpp line numbers for each procedure's failure logs.
struct LogLines {
    const wchar_t* func;
    int acquire, prepare, bind, execute, fetch;
};

const LogLines& LinesFor(const wchar_t* procName) {
    static const LogLines kFallback = {L"MarketDB::Call", 0, 0, 0, 0, 0};
    static const struct Entry { const wchar_t* proc; LogLines lines; } kEntries[] = {
        {L"usp_LoadSaleList",                 {L"MarketDB::LoadSaleList",                 0x098, 0x09e, 0x113, 0x0d5, 0x0e6}},
        {L"usp_LoadBidList",                  {L"MarketDB::LoadBidList",                  0x11b, 0x121, 0x17f, 0x13e, 0x14d}},
        {L"usp_LoadPurchaseList",             {L"MarketDB::LoadPurchaseList",             0x187, 0x18d, 0x1e0, 0x1aa, 0x1b9}},
        {L"usp_LoadDeliveryList",             {L"MarketDB::LoadDeliveryList",             0x1e8, 0x1ee, 0x253, 0x220, 0x230}},
        {L"usp_RetrieveSaleList",             {L"MarketDB::RetrieveSaleList",             0x25b, 0x261, 0x2a7, 0x288, 0x295}},
        {L"usp_RetrieveBidList",              {L"MarketDB::RetrieveBidList",              0x2af, 0x2b5, 0x2fa, 0x2db, 0x2e8}},
        {L"usp_RetrieveReservationList",      {L"MarketDB::RetrieveReservationList",      0x302, 0x308, 0x338, 0x31c, 0x328}},
        {L"usp_SetSaleIncomeTaxRate",         {L"MarketDB::SetSaleIncomeTaxRateTable",    0x022, 0x032, 0x055, 0x04b, 0}},
        {L"usp_SetGrossIncomeTaxRate",        {L"MarketDB::SetGrossIncomeTaxRateTable",   0x05d, 0x06d, 0x090, 0x086, 0}},
        {L"usp_ResetUncompletedDeliveryStatus",{L"MarketDB::ResetUncompletedDeliveryStatus",0x7a6, 0x7ac, 0x7c9, 0x7bf, 0}},
    };
    for (const Entry& e : kEntries) {
        if (procName && wcscmp(e.proc, procName) == 0) return e.lines;
    }
    return kFallback;
}

// A transaction is reused from the pool; the wrapper resets these flags on release, but we also
// clear them on entry so a borrowed transaction whose previous call failed can be prepared again.
void ResetStatement(blood::DbTransaction* tx) {
    if (!tx) return;
    tx->prepared = false;
    tx->colsBound = false;
}

bool Finish(blood::DbTransaction* tx, int dbRet) {
    ResetStatement(tx);
    blood::Db::ReleaseTransaction(tx);
    return dbRet == 0;
}

// SqlValue has no explicit NULL kind (the header is frozen).  The original binds SQL_NULL_DATA
// with a -1 indicator for absent tax-rate entries; callers use Int(INT_MIN) as the sentinel.
bool IsNullSentinel(const SqlValue& v) {
    return v.kind == SqlValue::I32 && v.i == INT_MIN;
}

// nvarchar declaration sizes of the captured procedure parameters.  These are the SQL type's
// columnSize passed to SQLBindParameter for SQL_WVARCHAR inputs/outputs.
int StringParamChars(const wchar_t* procName, int paramIndex) {
    struct Entry { const wchar_t* proc; int index; int chars; };
    static const Entry kStrings[] = {
        {L"usp_ReserveSale",      7, 32},   // @SellerWorldName
        {L"usp_ReserveSale",      8, 32},   // @SellerName
        {L"usp_ReserveBid",       5, 32},   // @BidderWorldName
        {L"usp_ReserveBid",       6, 32},   // @BidderName
        {L"usp_ReservePurchase",  4, 32},   // @PurchaserWorldName
        {L"usp_ReservePurchase",  5, 32},   // @PurchaserName
        {L"usp_RegisterSale",    18, 1024}, // @ItemXmlData
        {L"usp_AbandonBid",       4, 64},   // @MarketStatementTitle  OUTPUT
        {L"usp_AbandonBid",       5, 512},  // @MarketStatementBody   OUTPUT
        {L"usp_ExpireSale",       2, 64},   // @MarketStatementTitle  OUTPUT
        {L"usp_ExpireSale",       3, 512},  // @MarketStatementBody   OUTPUT
        {L"usp_RegisterPurchase", 7, 64},   // @MoneyMarketStatementTitle  OUTPUT
        {L"usp_RegisterPurchase", 8, 512},  // @MoneyMarketStatementBody   OUTPUT
        {L"usp_RegisterPurchase",11, 64},   // @ItemMarketStatementTitle   OUTPUT
        {L"usp_RegisterPurchase",12, 512},  // @ItemMarketStatementBody    OUTPUT
    };
    for (const Entry& e : kStrings) {
        if (e.index == paramIndex && procName && wcscmp(e.proc, procName) == 0) return e.chars;
    }
    return 1024;   // the largest nvarchar declaration used by these procedures
}

// Binds one parameter.  `indicator` MUST be a distinct SQLLEN owned by the caller for every
// parameter (the driver keeps the pointer until SQLExecute / SQLResetParams).
bool BindValue(blood::DbTransaction* tx, int index, int io, SqlValue& v,
               int stringChars, SQLLEN* indicator) {
    switch (v.kind) {
    case SqlValue::I32:
        return tx->BindParam(index, io, &v.i, (int)sizeof(v.i), 10,
                             SQL_INTEGER, SQL_C_SLONG, indicator);
    case SqlValue::U64:
        return tx->BindParam(index, io, &v.u, (int)sizeof(v.u), 20,
                             SQL_BIGINT, SQL_C_SBIGINT, indicator);
    case SqlValue::Str:
        if (v.s.empty()) v.s.resize(256, L'\0');   // output buffer
        return tx->BindParam(index, io, &v.s[0], (int)(v.s.size() * sizeof(wchar_t)),
                             stringChars, SQL_WVARCHAR, SQL_C_WCHAR, indicator);
    case SqlValue::Guid:
        return tx->BindParam(index, io, v.guid, (int)sizeof(v.guid), 16,
                             SQL_GUID, SQL_C_GUID, indicator);
    case SqlValue::Ts:
        return tx->BindParam(index, io, &v.ts, (int)sizeof(v.ts), 23,
                             SQL_TIMESTAMP, SQL_C_TYPE_TIMESTAMP, indicator);
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
// Generic row extraction: SQLDescribeCol selects the C type, SQLGetData copies the value.
// ---------------------------------------------------------------------------------------------
struct ColumnBuffer {
    SQLSMALLINT cType;
    SqlValue::Kind kind;
    SQLLEN bytes;          // byte capacity of `data`
    SQLLEN indicator;
    std::vector<char> data;
};

bool DescribeColumns(blood::DbTransaction* tx, std::vector<ColumnBuffer>* cols) {
    SQLSMALLINT count = 0;
    if (!SQL_SUCCEEDED(SQLNumResultCols(tx->stmt, &count))) return false;
    cols->resize((size_t)(count > 0 ? count : 0));
    for (int i = 0; i < count; ++i) {
        SQLWCHAR name[256];
        SQLSMALLINT nameLen = 0, sqlType = 0, decimalDigits = 0, nullable = 0;
        SQLULEN colSize = 0;
        if (!SQL_SUCCEEDED(SQLDescribeColW(tx->stmt, (SQLUSMALLINT)(i + 1), name, 256,
                                           &nameLen, &sqlType, &colSize,
                                           &decimalDigits, &nullable))) {
            return false;
        }
        ColumnBuffer& c = (*cols)[(size_t)i];
        c.indicator = 0;
        switch (sqlType) {
        case SQL_INTEGER:
        case SQL_SMALLINT:
        case SQL_TINYINT:
        case SQL_BIT:
            c.kind = SqlValue::I32; c.cType = SQL_C_SLONG; c.bytes = sizeof(i32); break;
        case SQL_BIGINT:
            c.kind = SqlValue::U64; c.cType = SQL_C_SBIGINT; c.bytes = sizeof(u64); break;
        case SQL_WCHAR:
        case SQL_WVARCHAR:
        case SQL_WLONGVARCHAR:
        case SQL_CHAR:
        case SQL_VARCHAR:
        case SQL_LONGVARCHAR: {
            SQLULEN chars = colSize;
            if (chars == 0) chars = 1;
            if (chars > 2048) chars = 2048;        // 1024 for ItemXmlData, generous otherwise
            c.kind = SqlValue::Str;
            c.cType = SQL_C_WCHAR;
            c.bytes = (SQLLEN)((chars + 1) * sizeof(wchar_t));
            break;
        }
        case SQL_GUID:
            c.kind = SqlValue::Guid; c.cType = SQL_C_GUID; c.bytes = 16; break;
        case SQL_TYPE_TIMESTAMP:
        case SQL_DATETIME:
        case SQL_TIMESTAMP:
            c.kind = SqlValue::Ts; c.cType = SQL_C_TYPE_TIMESTAMP;
            c.bytes = sizeof(SQL_TIMESTAMP_STRUCT); break;
        default:
            if (colSize <= 4) {
                c.kind = SqlValue::I32; c.cType = SQL_C_SLONG; c.bytes = sizeof(i32);
            } else {
                c.kind = SqlValue::Str; c.cType = SQL_C_WCHAR;
                c.bytes = (SQLLEN)(1025 * sizeof(wchar_t));
            }
            break;
        }
        c.data.assign((size_t)c.bytes, 0);
    }
    return true;
}

bool ReadColumns(blood::DbTransaction* tx, std::vector<ColumnBuffer>* cols, SqlRow* row) {
    row->cols.clear();
    row->cols.reserve(cols->size());
    for (size_t i = 0; i < cols->size(); ++i) {
        ColumnBuffer& c = (*cols)[i];
        void* buf = c.data.empty() ? NULL : &c.data[0];
        SQLLEN ind = 0;
        SQLRETURN r = SQLGetData(tx->stmt, (SQLUSMALLINT)(i + 1), c.cType, buf, c.bytes, &ind);
        if (c.kind == SqlValue::Str && r == SQL_SUCCESS_WITH_INFO) {
            // Character data did not fit: keep pulling the remainder in repeated SQLGetData calls.
            std::wstring text;
            const wchar_t* chunk = (const wchar_t*)buf;
            size_t chunkChars = (size_t)c.bytes / sizeof(wchar_t);
            size_t take = chunkChars ? chunkChars - 1 : 0;
            text.assign(chunk, wcsnlen(chunk, take));
            while (r == SQL_SUCCESS_WITH_INFO) {
                r = SQLGetData(tx->stmt, (SQLUSMALLINT)(i + 1), c.cType, buf, c.bytes, &ind);
                chunk = (const wchar_t*)buf;
                take = chunkChars ? chunkChars - 1 : 0;
                text.append(chunk, wcsnlen(chunk, take));
            }
            if (!SQL_SUCCEEDED(r)) return false;
            SqlValue v = SqlValue::Text(text.c_str());
            row->cols.push_back(v);
            continue;
        }
        if (!SQL_SUCCEEDED(r)) return false;
        SqlValue v;
        v.kind = c.kind;
        if (ind == SQL_NULL_DATA) {
            // Leave the tagged value zeroed.
        } else if (c.kind == SqlValue::I32) {
            v.i = *reinterpret_cast<const i32*>(buf);
        } else if (c.kind == SqlValue::U64) {
            v.u = *reinterpret_cast<const u64*>(buf);
        } else if (c.kind == SqlValue::Str) {
            const wchar_t* s = (const wchar_t*)buf;
            size_t n = ind >= 0 ? (size_t)(ind / (SQLLEN)sizeof(wchar_t)) : 0;
            if (n > (size_t)c.bytes / sizeof(wchar_t)) n = (size_t)c.bytes / sizeof(wchar_t);
            v.s.assign(s, wcsnlen(s, n));
        } else if (c.kind == SqlValue::Guid) {
            memcpy(v.guid, buf, 16);
        } else if (c.kind == SqlValue::Ts) {
            memcpy(&v.ts, buf, sizeof(SQL_TIMESTAMP_STRUCT));
        }
        row->cols.push_back(v);
    }
    return true;
}

// Accessors used by the loaders; tolerate short/unexpected result sets.
i32 ColI(const SqlRow& r, size_t idx) {
    if (idx >= r.cols.size()) return 0;
    const SqlValue& v = r.cols[idx];
    if (v.kind == SqlValue::U64) return (i32)v.u;
    return v.i;
}

u64 ColU(const SqlRow& r, size_t idx) {
    if (idx >= r.cols.size()) return 0;
    const SqlValue& v = r.cols[idx];
    if (v.kind == SqlValue::U64) return v.u;
    return (u64)(unsigned long long)v.i;
}

std::wstring ColS(const SqlRow& r, size_t idx) {
    if (idx >= r.cols.size()) return std::wstring();
    return r.cols[idx].s;
}

time_t ColT(const SqlRow& r, size_t idx) {
    if (idx >= r.cols.size()) return 0;
    const SqlValue& v = r.cols[idx];
    if (v.kind == SqlValue::Ts) return blood::Db::TimestampToTime(v.ts);
    return (time_t)ColU(r, idx);
}

} // namespace

// ------------------------------------------------------------------------------------------------
// Public interface
// ------------------------------------------------------------------------------------------------

namespace MarketDB {

bool Init(const wchar_t* connectionString) {
    return blood::Db::Init(connectionString);
}

void Close() {
    blood::Db::CloseAll(0);
}

bool Call(const wchar_t* procName, const std::vector<SqlValue>& params,
          std::vector<SqlValue>* outputs, std::vector<SqlRow>* rows, int* ret) {
    const LogLines& lines = LinesFor(procName);
    const wchar_t* func = lines.func;

    int dbRet = 0;
    if (ret) *ret = 0;

    blood::DbTransaction* tx = blood::Db::AcquireTransaction(kMarketDbId);
    if (!tx) {
        dbRet = 1;
        LOG(blood::LogError, lines.acquire,
            L"[%s], %s; failed to acquire transaction, dbId:%d", kTag, func, kMarketDbId);
        if (ret) *ret = dbRet;
        return false;
    }
    ResetStatement(tx);

    // {?=CALL dbo.usp_X(?,?,...)} - one placeholder per declared parameter plus the leading
    // return value.  The procedures with no parameters use the original "{?=CALL dbo.usp_X}".
    std::wstring sql = L"{?=CALL dbo.";
    sql += procName ? procName : L"";
    if (!params.empty()) {
        sql += L"(";
        for (size_t i = 0; i < params.size(); ++i) {
            if (i) sql += L",";
            sql += L"?";
        }
        sql += L")";
    }
    sql += L"}";
    if (!tx->Prepare(sql.c_str())) {
        LOG(blood::LogError, lines.prepare,
            L"[%s], %s; failed to prepare sql, query:%s", kTag, func, sql.c_str());
        return Finish(tx, dbRet);
    }

    const size_t nOut = outputs ? outputs->size() : 0;
    const size_t nParams = params.size();
    std::vector<SQLLEN> indicators(1 + nParams + nOut + 1, 0); // every bind owns its indicator
    size_t nextInd = 0;

    bool bound = tx->BindParam(1, SQL_PARAM_OUTPUT, &dbRet, 0, 0,
                               SQL_INTEGER, SQL_C_SLONG, &indicators[nextInd++]);

    // Input parameters (up to the position where the OUTPUT parameters start).
    const size_t firstOutput = nParams >= nOut ? nParams - nOut : 0;
    for (size_t i = 0; i < firstOutput && bound; ++i) {
        SqlValue& v = const_cast<SqlValue&>(params[i]);
        if (IsNullSentinel(v)) {
            indicators[nextInd] = SQL_NULL_DATA;
            bound = tx->BindParam((int)(i + 2), SQL_PARAM_INPUT, &v.i, sizeof(v.i), 10,
                                  SQL_INTEGER, SQL_C_SLONG, &indicators[nextInd]);
        } else {
            indicators[nextInd] = 0;
            bound = BindValue(tx, (int)(i + 2), SQL_PARAM_INPUT, v,
                              StringParamChars(procName, (int)i), &indicators[nextInd]);
        }
        ++nextInd;
    }
    // OUTPUT parameters occupy the trailing placeholders of the procedure signature.
    for (size_t i = 0; i < nOut && bound; ++i) {
        SqlValue& v = (*outputs)[i];
        indicators[nextInd] = 0;
        bound = BindValue(tx, (int)(firstOutput + i + 2), SQL_PARAM_OUTPUT, v,
                          StringParamChars(procName, (int)(firstOutput + i)), &indicators[nextInd]);
        ++nextInd;
    }
    if (!bound) {
        LOG(blood::LogError, lines.bind, L"[%s], %s; failed to bind parameter", kTag, func);
        return Finish(tx, dbRet);
    }

    if (!tx->Execute()) {
        LOG(blood::LogError, lines.execute,
            L"[%s], %s; failed to execute stored procedure, dbRetValue:%d",
            kTag, func, dbRet);
        return Finish(tx, dbRet);
    }

    if (rows) {
        std::vector<ColumnBuffer> cols;
        if (!DescribeColumns(tx, &cols)) {
            LOG(blood::LogError, lines.fetch, L"[%s], %s; failed to fetch", kTag, func);
            return Finish(tx, dbRet);
        }
        for (;;) {
            int rc = tx->Fetch();
            if (rc == 0) break;
            if (rc != 1) {
                LOG(blood::LogError, lines.fetch, L"[%s], %s; failed to fetch", kTag, func);
                return Finish(tx, 1);
            }
            SqlRow row;
            if (!ReadColumns(tx, &cols, &row)) {
                LOG(blood::LogError, lines.fetch, L"[%s], %s; failed to fetch", kTag, func);
                return Finish(tx, 1);
            }
            rows->push_back(row);
        }
    }

    if (ret) *ret = dbRet;
    return Finish(tx, dbRet);
}

// ------------------------------------------------------------------------------------------------
// Startup / management helpers
// ------------------------------------------------------------------------------------------------

bool ResetUncompletedDeliveryStatus(int* resetCount) {
    if (resetCount) *resetCount = 0;
    std::vector<SqlValue> params(1);                 // the single @ResetCount placeholder
    std::vector<SqlValue> outputs;
    outputs.push_back(SqlValue::Int(0));             // @ResetCount INT OUTPUT
    int ret = 0;
    if (!Call(L"usp_ResetUncompletedDeliveryStatus", params, &outputs, NULL, &ret)) return false;
    if (resetCount) *resetCount = outputs[0].i;
    return true;
}

bool SetTaxRateTable(bool gross, const std::vector<std::pair<i64, i32> >& table) {
    std::vector<SqlValue> params;
    params.reserve(20);
    for (int i = 0; i < 10; ++i) {
        if ((size_t)i < table.size()) {
            params.push_back(SqlValue::Big((u64)table[(size_t)i].first));
            params.push_back(SqlValue::Int(table[(size_t)i].second));
        } else {
            // Original binds SQL_NULL_DATA (indicator -1) for an unused interval/rate pair.
            params.push_back(SqlValue::Int(INT_MIN));
            params.push_back(SqlValue::Int(INT_MIN));
        }
    }
    return Call(gross ? L"usp_SetGrossIncomeTaxRate" : L"usp_SetSaleIncomeTaxRate",
                params, NULL, NULL, NULL);
}

// ------------------------------------------------------------------------------------------------
// Startup loaders.  Column indices are 0-based here and match the SELECT lists in the captured
// procedure bodies (1-based there).
// ------------------------------------------------------------------------------------------------

bool LoadSaleList(std::vector<SaleRow>* rows) {
    if (!rows) return false;
    std::vector<SqlRow> fetched;
    int ret = 0;
    if (!Call(L"usp_LoadSaleList", std::vector<SqlValue>(), NULL, &fetched, &ret)) return false;

    for (const SqlRow& r : fetched) {
        SaleRow s;
        s.saleId                 = ColU(r, 0);    // SaleID
        s.pawnId                 = ColU(r, 1);    // PawnID
        s.saleType               = (u16)ColI(r, 2);  // SaleType
        s.sellerWid              = (u16)ColI(r, 3);  // SellerWID
        s.sellerPcId             = ColU(r, 4);    // SellerPCID
                                                  // 5: SellerAccountID (unused)
        s.sellerWorldName        = ColS(r, 6);    // SellerWorldName
        s.sellerName             = ColS(r, 7);    // SellerName
        s.salePrice              = ColU(r, 8);    // SalePrice
        s.unitPrice              = ColU(r, 9);    // UnitPrice
        s.bidUnitPrice           = ColU(r, 10);   // BidUnitPrice
                                                  // 11..15: TopBidID / TopBidder* (unused)
        s.topBidPrice            = ColU(r, 16);   // TopBidPrice
        s.saleStatus             = ColI(r, 17);   // SaleStatus
        s.saleExpirationTime     = ColT(r, 18);   // SaleExpirationTime
        s.itemCommonCategory     = ColI(r, 19);   // CommonCategory
        s.itemFirstCategory      = ColI(r, 20);   // FirstCategory
        s.itemSecondCategory     = ColI(r, 21);   // SecondCategory
        s.itemThirdCategory      = ColI(r, 22);   // ThirdCategory
        s.itemType               = ColI(r, 23);   // ItemType
        s.itemInstanceId         = ColU(r, 24);   // InstanceID
        s.itemDataId             = ColI(r, 25);   // DataID
        s.itemLevel              = ColI(r, 26);   // [Level]
        s.itemExp                = ColI(r, 27);   // [Exp]
        s.itemAmount             = ColI(r, 28);   // Amount
        s.itemGrade              = ColI(r, 29);   // Grade
        s.itemEquipLevel         = ColI(r, 30);   // EquipLevel
        s.itemXmlData            = ColS(r, 31);   // ItemXmlData
        rows->push_back(s);
    }
    return true;
}

bool LoadBidList(std::vector<BidRow>* rows) {
    if (!rows) return false;
    std::vector<SqlRow> fetched;
    int ret = 0;
    if (!Call(L"usp_LoadBidList", std::vector<SqlValue>(), NULL, &fetched, &ret)) return false;

    for (const SqlRow& r : fetched) {
        BidRow b;
        b.saleId           = ColU(r, 0);    // SaleID
        b.bidId            = ColU(r, 1);    // BidID
        b.pawnId           = ColU(r, 2);    // PawnID
        b.bidderWid        = (u16)ColI(r, 3); // BidderWID
        b.bidderPcId       = ColU(r, 4);    // BidderPCID
                                            // 5: BidderAccountID (unused)
        b.bidderWorldName  = ColS(r, 6);    // BidderWorldName
        b.bidderName       = ColS(r, 7);    // BidderName
        b.bidPrice         = ColU(r, 8);    // BidPrice
                                            // 9: BidStatus (unused)
        rows->push_back(b);
    }
    return true;
}

bool LoadPurchaseList(std::vector<PurchaseRow>* rows) {
    if (!rows) return false;
    std::vector<SqlRow> fetched;
    int ret = 0;
    if (!Call(L"usp_LoadPurchaseList", std::vector<SqlValue>(), NULL, &fetched, &ret)) return false;

    for (const SqlRow& r : fetched) {
        PurchaseRow p;
        p.saleId             = ColU(r, 0);  // SaleID
        p.purchaseId         = ColU(r, 1);  // PurchaseID
        p.pawnId             = ColU(r, 2);  // PawnID
        p.purchaserWid       = (u16)ColI(r, 3); // PurchaserWID
        p.purchaserPcId      = ColU(r, 4);  // PurchaserPCID
                                            // 5: PurchaserAccountID (unused)
        p.purchaserWorldName = ColS(r, 6);  // PurchaserWorldName
        p.purchaserName      = ColS(r, 7);  // PurchaserName
        p.purchasePrice      = ColU(r, 8);  // PurchasePrice
                                            // 9: PurchaseStatus (unused)
        rows->push_back(p);
    }
    return true;
}

bool LoadDeliveryList(std::vector<DeliveryRow>* rows) {
    if (!rows) return false;
    std::vector<SqlRow> fetched;
    int ret = 0;
    if (!Call(L"usp_LoadDeliveryList", std::vector<SqlValue>(), NULL, &fetched, &ret)) return false;

    for (const SqlRow& r : fetched) {
        DeliveryRow d;
        d.deliveryId   = ColU(r, 0);   // DeliveryID
                                       // 1: DeliveryReason (unused)
        d.saleId       = ColU(r, 2);   // SaleID
                                       // 3: PawnID (unused)
        d.serviceId    = ColU(r, 4);   // PawnOwnerServiceID
                                       // 5..7: PawnOwnerWID / PCID / Name (unused)
                                       // 8: RecipientWID (unused)
        d.recipientPcId= ColU(r, 9);   // RecipientPCID
                                       // 10: RecipientName, 11..12: statement text (unused)
        d.status       = ColI(r, 13);  // JobStatus
        d.moneyAmount  = ColU(r, 14);  // MoneyAmount
                                       // 15..27: SaleItem columns (unused)
        rows->push_back(d);
    }
    return true;
}

// ------------------------------------------------------------------------------------------------
// Search helpers
// ------------------------------------------------------------------------------------------------

bool RetrieveSaleList(u64 sellerPcId, int searchCount, i32 searchType, i32 orderType,
                      u64 searchKey, std::vector<SaleRow>* rows) {
    if (!rows) return false;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(sellerPcId));   // @SellerPCID
    params.push_back(SqlValue::Int(searchCount));  // @SearchCount
    params.push_back(SqlValue::Int(searchType));   // @SearchType
    params.push_back(SqlValue::Int(orderType));    // @OrderType
    params.push_back(SqlValue::Big(searchKey));    // @SearchKey
    std::vector<SqlRow> fetched;
    int ret = 0;
    if (!Call(L"usp_RetrieveSaleList", params, NULL, &fetched, &ret)) return false;

    for (const SqlRow& r : fetched) {
        SaleRow s;
        s.saleId             = ColU(r, 0);   // SaleID
        s.saleType           = (u16)ColI(r, 1); // SaleType
        s.salePrice          = ColU(r, 2);   // SalePrice
        s.unitPrice          = ColU(r, 3);   // UnitPrice
        s.topBidPrice        = ColU(r, 4);   // TopBidPrice
        s.saleExpirationTime = ColT(r, 5);   // SaleExpirationTime
        s.itemType           = ColI(r, 6);   // ItemType
        s.itemDataId         = ColI(r, 7);   // DataID
        s.itemLevel          = ColI(r, 8);   // [Level]
        s.itemExp            = ColI(r, 9);   // [Exp]
        s.itemAmount         = ColI(r, 10);  // Amount
        s.itemXmlData        = ColS(r, 11);  // ItemXmlData
        rows->push_back(s);
    }
    return true;
}

bool RetrieveBidList(u64 bidderPcId, std::vector<BidRow>* rows) {
    if (!rows) return false;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(bidderPcId));   // @BidderPCID
    std::vector<SqlRow> fetched;
    int ret = 0;
    if (!Call(L"usp_RetrieveBidList", params, NULL, &fetched, &ret)) return false;

    for (const SqlRow& r : fetched) {
        BidRow b;
        b.bidId          = ColU(r, 0);      // BidID
        b.saleId         = ColU(r, 1);      // SaleID
        b.bidPrice       = ColU(r, 2);      // BidPrice
        b.bidderWid      = (u16)ColI(r, 3); // SellerWID (the sale's seller, as in the original)
        b.bidderName     = ColS(r, 4);      // SellerName
        b.newUnitPrice   = ColU(r, 5);      // BidUnitPrice
        // 6..13: TopBidPrice, SaleExpirationTime and the SaleItem columns - BidRow has no slots.
        rows->push_back(b);
    }
    return true;
}

bool RetrieveReservationList(u64 pcId, std::vector<DeliveryRow>* rows) {
    if (!rows) return false;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(pcId));        // @PCID
    std::vector<SqlRow> fetched;
    int ret = 0;
    if (!Call(L"usp_RetrieveReservationList", params, NULL, &fetched, &ret)) return false;

    for (const SqlRow& r : fetched) {
        DeliveryRow d;
        d.serviceType = ColI(r, 0);   // ServiceType (1=sale, 2=bid, 3=purchase)
        d.saleId      = ColU(r, 1);   // SaleID
        d.serviceId   = ColU(r, 2);   // ServiceID
        rows->push_back(d);
    }
    return true;
}

} // namespace MarketDB
} // namespace market
