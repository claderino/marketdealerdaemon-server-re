// Jobs.cpp - agent/manager request handlers and the transaction jobs they drive.
// Original modules: AgentPacketHandler.cpp, ManagerPacketHandler.cpp, JobContext.cpp,
// ManagementJobContext.cpp and PacketUtil.cpp (PDR repeat blocks).
// Wire formats, command ids, fail reasons, log strings and original line numbers are kept.
#include "Jobs.h"
#include "../BloodLib/Daemon.h"
#include "../BloodLib/Log.h"

#include <algorithm>
#include <climits>
#include <cstring>
#include <string>
#include <vector>

// Log records must show the original source file, so use explicit-file variants below.
SOURCE_FILE("AgentPacketHandler.cpp");

namespace market {

namespace {

const wchar_t* const kAgentTag   = L"agent packet handler";
const wchar_t* const kJobTag     = L"job context";
const wchar_t* const kMgrTag     = L"manager packet handler";
const wchar_t* const kMgmtJobTag = L"management job context";

const wchar_t* const kFileAgent   = L"AgentPacketHandler.cpp";
const wchar_t* const kFileJob     = L"JobContext.cpp";
const wchar_t* const kFileMgr     = L"ManagerPacketHandler.cpp";
const wchar_t* const kFileMgmtJob = L"ManagementJobContext.cpp";

const int kAgentTagId   = 0x48;   // original tag pointer passed to LogWrite from AgentPacketHandler.cpp
const int kJobTagId     = 0x30;
const int kMgrTagId     = 0xb8;
const int kMgmtJobTagId = 0xd8;

#define LOGA(level, line, ...)   blood::LogWrite((level), kFileAgent,   (line), __VA_ARGS__)
#define LOGR(level, line, ...)   blood::LogWrite((level), kFileJob,     (line), __VA_ARGS__)
#define LOGM(level, line, ...)   blood::LogWrite((level), kFileMgr,     (line), __VA_ARGS__)
#define LOGMR(level, line, ...)  blood::LogWrite((level), kFileMgmtJob, (line), __VA_ARGS__)

} // namespace (constants/macros)

namespace {
// Plain (non-fragmented) replies: the original's bid-rank and reservation-list replies have no
// 4-byte fragment header. Build them one field at a time; PacketComposer always installs a
// FragmentPacketSplitter, which would add the header of a large list reply.
void AppendField(blood::Packet* p, const void* value, int bytes) {
    blood::Packet_AddBytes(p, value, static_cast<u16>(bytes));
}
void SendPlainReplyHead(blood::Packet* p, u16 cmd, u64 tid, u16 wid, u64 pcId) {
    AppendField(p, &cmd, 2); AppendField(p, &tid, 8);
    AppendField(p, &wid, 2); AppendField(p, &pcId, 8);
}
void SubmitPlainPacket(blood::Session* session, blood::PacketBuffer* buf, blood::Packet* p) {
    blood::Session::SendPacketPtr(session, p);
    buf->Release();
}
} // namespace

// RawPacketReader (declared in Jobs.h): walk the body of a received packet starting just after
// the command word. The first two bytes of PacketBuffer::fields are the command.
RawPacketReader::RawPacketReader(blood::Packet* packet, size_t startOffset)
    : bytes_(NULL), off_(startOffset), len_(0) {
    if (packet && packet->current) {
        bytes_ = packet->current->fields;
        len_ = packet->current->size >= 2 ? (size_t)packet->current->size - 2 : 0;
    }
}
bool RawPacketReader::Has(size_t bytes) const {
    return bytes_ && off_ <= len_ && bytes <= len_ - off_;
}
u8 RawPacketReader::U8() {
    if (!Has(1)) { off_ = len_; return 0; }
    return bytes_[off_++];
}
u16 RawPacketReader::U16() {
    if (!Has(2)) { off_ = len_; return 0; }
    u16 v = (u16)bytes_[off_] | ((u16)bytes_[off_ + 1] << 8);
    off_ += 2;
    return v;
}
u32 RawPacketReader::U32() {
    u32 v = (u32)U16() | ((u32)U16() << 16);
    return v;
}
u64 RawPacketReader::U64() {
    u64 lo = U32(), hi = U32();
    return lo | (hi << 32);
}
void RawPacketReader::Guid(unsigned char out[16]) {
    if (!Has(16)) { off_ = len_; if (out) memset(out, 0, 16); return; }
    if (out) memcpy(out, bytes_ + off_, 16);
    off_ += 16;
}
std::wstring RawPacketReader::String() {
    u16 n = U16();
    std::wstring s;
    if (n == 0) return s;
    if (!Has((size_t)n * 2)) { off_ = len_; return s; }
    s.resize(n);
    memcpy(&s[0], bytes_ + off_, (size_t)n * 2);
    off_ += (size_t)n * 2;
    while (!s.empty() && s.back() == L'\0') s.erase(s.size() - 1);
    return s;
}

namespace {

// ---------------------------------------------------------------------------------------------
// Local helpers (the shared headers do not expose these)
// ---------------------------------------------------------------------------------------------
DealerJobConfig LoadJobConfig() {
    DealerJobConfig c;
    blood::Daemon* daemon = blood::Daemon::Instance();
    blood::DaemonConfig* cfg = daemon ? daemon->GetConfig() : NULL;
    c.serviceWorldId = cfg && cfg->ServiceWorldId() > 0 ? cfg->ServiceWorldId()
                                                         : DealerConfigInt(L"service-world-id", 1);
    c.ruleResetTime = DealerConfigInt(L"rule-reset-time", 6);
    c.concurrentSaleCount = DealerConfigInt(L"concurrent-sale-count", 0);
    c.accumulatedSaleCount = DealerConfigInt(L"accumulated-sale-count", 0);
    c.concurrentBidCount = DealerConfigInt(L"concurrent-bid-count", 0);
    c.bidPriceUnitRatio = DealerConfigInt(L"bid-price-unit-ratio", 10);
    return c;
}

int MaxListRows() {
    blood::Daemon* daemon = blood::Daemon::Instance();
    blood::DaemonConfig* cfg = daemon ? daemon->GetConfig() : NULL;
    int n = cfg ? cfg->MaxSearchCount() : 0;
    return n > 0 ? n : 8;
}

// unitPrice = salePrice / itemAmount (at least 1); bidUnitPrice = ratio% of salePrice.
u64 DetermineUnitPrice(u64 salePrice, i32 amount) {
    if (salePrice < 1 || amount < 1) return 1;
    u64 v = salePrice / (u64)amount;
    return v < 1 ? 1 : v;
}
u64 DetermineBidUnitPrice(u64 salePrice, int ratioPercent) {
    if (salePrice < 1) return 1;
    double v = ((double)ratioPercent / 100.0) * (double)salePrice;
    u64 result = v < 1.0 ? 1 : (u64)v;
    return result;
}

bool TryCall(const wchar_t* proc, const std::vector<SqlValue>& params,
             std::vector<SqlValue>* outputs, int* dbRet) {
    int ret = 0;
    bool ok = MarketDB::Call(proc, params, outputs, NULL, &ret);
    if (dbRet) *dbRet = ret;
    return ok && ret == 0;
}
u64 OutBig(const std::vector<SqlValue>& outputs, size_t index) {
    return index < outputs.size() && outputs[index].kind == SqlValue::U64 ? outputs[index].u : 0ULL;
}
wchar_t* W(const std::wstring& s) { return const_cast<wchar_t*>(s.c_str()); }

void SendOk(blood::Session* s, int cmd, u64 tid) {
    blood::Session::SendFmt(s, "hq", cmd, tid);
}
void SendOkId(blood::Session* s, int cmd, u64 tid, u64 id) {
    blood::Session::SendFmt(s, "hqq", cmd, tid, id);
}
void SendFail(blood::Session* s, int cmd, u64 tid, int reason) {
    blood::Session::SendFmt(s, "hqE", cmd, tid, (int)(u16)reason);
}

// Map an ODBC return value to the original's fail reason (3 = stored procedure failure).
int DbReason(int dbRet) {
    return dbRet ? 3 : 3;
}

// Refresh the derived indexes after a mutation of the in-memory contexts.
void RefreshState() { DealerState::Instance()->Index(); }

} // namespace

DealerJobConfig JobConfig() { return LoadJobConfig(); }

// =============================================================================================
// Retrieve sale list (cmd 4; OK 5 "hiqhqQQqcCqQqqqiQihiis;", FAIL 6 "hqhqQQqcE")
// =============================================================================================
bool HandleMarketDealerRetrieveSaleListReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x86, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRetrieveSaleListReq");
    u16 cmd = 0, wid = 0;
    u64 tid = 0, sellerPcId = 0, searchKey = 0;
    u8 searchType = 0, orderType = 0, pageNo = 0;
    if (blood::Packet_Decompose(packet, "hqhqQQqc", &cmd, &tid, &wid, &sellerPcId,
                                &searchType, &orderType, &searchKey, &pageNo) == 0) {
        LOGR(0, 0x51, L"[%s], %s; failed to decompose packet", kJobTag,
             L"RetrieveSaleListJob::Initialize");
        blood::Session::SendFmt(session, "hqhqQQqcE", 6, tid, (int)wid, sellerPcId,
                                (int)searchType, (int)orderType, searchKey,
                                (int)pageNo, (int)2);
        LOGA(1, 0x97, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveSaleListReq");
        return true;
    }
    LOGR(1, 0x54,
         L"[%s], %s; decomposed packet, tid:0x%I64X, wid:%d, sellerPcId:0x%I64X, searchType:%d, orderType:%d, searchKey:0x%I64X, pageNo:%d",
         kJobTag, L"RetrieveSaleListJob::Initialize", tid, (int)wid, sellerPcId,
         (int)searchType, (int)orderType, searchKey, (int)pageNo);

    int reason = 0;
    if (sellerPcId < 1 || searchType < 1 || searchType > 3 || orderType < 1 || orderType > 2 ||
        (searchType != 1 && searchKey < 1)) {
        LOGR(0, 0x91,
             L"[%s], %s; invalid parameter, tid:0x%I64X, wid:%d, sellerPcId:0x%I64X, searchType:%d, orderType:%d, searchKey:0x%I64X, pageNo:%d",
             kJobTag, L"RetrieveSaleListJob::verifyParameter", tid, (int)wid, sellerPcId,
             (int)searchType, (int)orderType, searchKey, (int)pageNo);
        reason = 6;
    }

    std::vector<MarketDB::SaleRow> rows;
    if (!reason && !MarketDB::RetrieveSaleList(sellerPcId, MaxListRows(), (i32)searchType,
                                                (i32)orderType, searchKey, &rows)) {
        LOGR(0, 0xa5,
             L"[%s], %s; failed to retrieve sale list, dbRetValue:%d, tid:0x%I64X, wid:%d, sellerPcId:0x%I64X, searchType:%d, orderType:%d, searchKey:0x%I64X, pageNo:%d",
             kJobTag, L"RetrieveSaleListJob::handleJob", 1, tid, (int)wid, sellerPcId,
             (int)searchType, (int)orderType, searchKey, (int)pageNo);
        reason = 3;
    }

    if (reason) {
        blood::Session::SendFmt(session, "hqhqQQqcE", 6, tid, (int)wid, sellerPcId,
                                (int)searchType, (int)orderType, searchKey,
                                (int)pageNo, (int)(u16)reason);
        LOGR(3, 0x89,
             L"[%s], %s; sent retrieve sale list failure ack, tid:0x%I64X, wid:%d, sellerPcId:0x%I64X, searchType:%d, orderType:%d, searchKey:0x%I64X, pageNo:%d, failReason:%d",
             kJobTag, L"RetrieveSaleListJob::ReplyFailure", tid, (int)wid, sellerPcId,
             (int)searchType, (int)orderType, searchKey, (int)pageNo, reason);
        LOGA(1, 0x97, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveSaleListReq");
        return true;
    }

    // "hi" is the fragment header written by PacketComposer, hence startIndex = 2.
    blood::PacketComposer composer(5, "hiqhqQQqcCqQqqqiQihiis;", 2);
    if (!composer.NewBuffer()) {
        LOGR(0, 0x69,
             L"[%s], %s; failed to compose my sale list packet, tid:0x%I64X, wid:%d, sellerPcId:0x%I64X, searchType:%d, orderType:%d, searchKey:0x%I64X, pageNo:%d",
             kJobTag, L"RetrieveSaleListJob::ReplySuccess", tid, (int)wid, sellerPcId,
             (int)searchType, (int)orderType, searchKey, (int)pageNo);
        blood::Session::SendFmt(session, "hqhqQQqcE", 6, tid, (int)wid, sellerPcId,
                                (int)searchType, (int)orderType, searchKey, (int)pageNo, (int)2);
        LOGA(1, 0x97, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveSaleListReq");
        return true;
    }
    composer.Compose(7, tid, (int)wid, sellerPcId, (int)searchType, (int)orderType,
                     searchKey, (int)pageNo);
    composer.BeginRepeat();
    const bool reverse = (searchType == 3);
    for (size_t i = 0; i < rows.size(); ++i) {
        const MarketDB::SaleRow& r = rows[reverse ? rows.size() - 1 - i : i];
        if (composer.Free() < 0x80) composer.NewBuffer();
        std::wstring name = r.sellerName;
        composer.Compose(12,
            r.saleId, (int)r.saleType, r.sellerPcId, r.salePrice, r.unitPrice,
            (i32)r.itemAmount, (int)r.saleType, r.itemDataId, (int)r.sellerWid,
            r.itemLevel, r.itemType, W(name));
        composer.util.NextElement();
    }
    composer.util.EndRepeat();
    composer.Finalize();
    blood::Session::SendPacketPtr(session, &composer.packet);
    LOGR(3, 0x7c,
         L"[%s], %s; sent retrieve sale list success ack, tid:0x%I64X, wid:%d, sellerPcId:0x%I64X, searchType:%d, orderType:%d, searchKey:0x%I64X, pageNo:%d",
         kJobTag, L"RetrieveSaleListJob::ReplySuccess", tid, (int)wid, sellerPcId,
         (int)searchType, (int)orderType, searchKey, (int)pageNo);
    LOGA(1, 0x97, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRetrieveSaleListReq");
    return true;
}

// =============================================================================================
// Retrieve bid list (cmd 7; OK 8 "hiqhqCqqqhsqqiQihiis;", FAIL 9 "hqhqE")
// =============================================================================================
bool HandleMarketDealerRetrieveBidListReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x9d, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRetrieveBidListReq");
    u16 cmd = 0, wid = 0;
    u64 tid = 0, bidderPcId = 0;
    if (blood::Packet_Decompose(packet, "hqhq", &cmd, &tid, &wid, &bidderPcId) == 0) {
        LOGR(0, 0x153, L"[%s], %s; failed to decompose packet", kJobTag,
             L"RetrieveBidListJob::Initialize");
        blood::Session::SendFmt(session, "hqhqE", 9, tid, (int)wid, bidderPcId, (int)2);
        LOGA(1, 0xae, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveBidListReq");
        return true;
    }
    LOGR(1, 0x156,
         L"[%s], %s; decomposed packet, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X",
         kJobTag, L"RetrieveBidListJob::Initialize", tid, (int)wid, bidderPcId);

    int reason = 0;
    if (bidderPcId < 1) {
        LOGR(0, 0x185,
             L"[%s], %s; invalid parameter, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X",
             kJobTag, L"RetrieveBidListJob::verifyParameter", tid, (int)wid, bidderPcId);
        reason = 7;
    }
    std::vector<MarketDB::BidRow> rows;
    if (!reason && !MarketDB::RetrieveBidList(bidderPcId, &rows)) {
        LOGR(0, 0x191,
             L"[%s], %s; failed to retrieve bid list, dbRetValue:%d, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X",
             kJobTag, L"RetrieveBidListJob::handleJob", 1, tid, (int)wid, bidderPcId);
        reason = 3;
    }
    if (reason) {
        blood::Session::SendFmt(session, "hqhqE", 9, tid, (int)wid, bidderPcId, (int)(u16)reason);
        LOGR(3, 0x17f,
             L"[%s], %s; sent retrieve bid list failure ack, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X, failReason:%d",
             kJobTag, L"RetrieveBidListJob::ReplyFailure", tid, (int)wid, bidderPcId, reason);
        LOGA(1, 0xae, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveBidListReq");
        return true;
    }

    blood::PacketComposer composer(8, "hiqhqCqqqhsqqiQihiis;", 2);
    if (!composer.NewBuffer()) {
        blood::Session::SendFmt(session, "hqhqE", 9, tid, (int)wid, bidderPcId, (int)2);
        LOGA(1, 0xae, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveBidListReq");
        return true;
    }
    composer.Compose(3, tid, (int)wid, bidderPcId);
    composer.BeginRepeat();
    for (size_t i = 0; i < rows.size(); ++i) {
        const MarketDB::BidRow& r = rows[i];
        if (composer.Free() < 0x80) composer.NewBuffer();
        std::wstring name = r.bidderName;
        composer.Compose(14,
            r.saleId, r.bidId, r.bidderPcId, (int)r.bidderWid, W(name),
            r.bidPrice, r.newUnitPrice, (i32)0, (int)r.saleId,
            r.pawnId, (int)r.bidderWid, (int)r.bidId, (int)r.bidPrice, W(name));
        composer.util.NextElement();
    }
    composer.util.EndRepeat();
    composer.Finalize();
    blood::Session::SendPacketPtr(session, &composer.packet);
    LOGR(3, 0x172,
         L"[%s], %s; sent retrieve bid list success ack, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X",
         kJobTag, L"RetrieveBidListJob::ReplySuccess", tid, (int)wid, bidderPcId);
    LOGA(1, 0xae, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRetrieveBidListReq");
    return true;
}

// =============================================================================================
// Retrieve bid rank status (cmd 10; OK 11 "hqhqCqQ;", FAIL 12 "hqhqE")
// Note: cmd 11 is an outbound reply only - the original has no inbound handler for it.
// =============================================================================================
bool HandleMarketDealerRetrieveBidRankStatusReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0xb4, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRetrieveBidRankStatusReq");
    u16 cmd = 0, wid = 0, count = 0;
    u64 tid = 0, bidderPcId = 0;
    if (blood::Packet_Decompose(packet, "hqhq", &cmd, &tid, &wid, &bidderPcId) == 0) {
        LOGR(0, 0x208, L"[%s], %s; failed to decompose packet", kJobTag,
             L"RetrieveBidRankStatusJob::Initialize");
        blood::Session::SendFmt(session, "hqhqE", 12, tid, (int)wid, bidderPcId, (int)2);
        LOGA(1, 0xc5, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveBidRankStatusReq");
        return true;
    }
    LOGR(1, 0x20b,
         L"[%s], %s; decomposed packet, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X",
         kJobTag, L"RetrieveBidRankStatusJob::Initialize", tid, (int)wid, bidderPcId);

    // "Cq;" is a PDR repeat block read with a local cursor (BloodLib has no decode cursor).
    // After "hqhq" the cursor is 2+8+2+8 = 20 bytes into the packet body.
    RawPacketReader reader(packet, 20);
    count = reader.U16();
    int maxRows = MaxListRows();
    int reason = 0;
    std::vector<u64> saleIds;
    if (count == 0) {
        // Live oracle: an empty bid-rank request produces no reply at all.
        LOGA(1, 0xc5, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveBidRankStatusReq");
        return true;
    }
    if (count > (u16)maxRows) {
        LOGR(0, 0x211,
             L"[%s], %s; invalid repeat count, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X, saleIdCount:%d, concurrentBidCount:%d",
             kJobTag, L"RetrieveBidRankStatusJob::Initialize", tid, (int)wid, bidderPcId,
             (int)count, maxRows);
        reason = 8;
    } else {
        for (u16 i = 0; i < count; ++i) saleIds.push_back(reader.U64());
        for (size_t i = 0; i < saleIds.size(); ++i) {
            if (saleIds[i] < 1) {
                LOGR(0, 0x25a,
                     L"[%s], %s; invalid parameter, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X, saleId:0x%I64X",
                     kJobTag, L"RetrieveBidRankStatusJob::verifyParameter", tid, (int)wid,
                     bidderPcId, saleIds[i]);
                reason = 8;
                break;
            }
        }
    }
    if (reason) {
        blood::Session::SendFmt(session, "hqhqE", 12, tid, (int)wid, bidderPcId, (int)(u16)reason);
        LOGR(3, 0x24c,
             L"[%s], %s; sent retrieve bid rank status failure ack, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X, failReason:%d",
             kJobTag, L"RetrieveBidRankStatusJob::ReplyFailure", tid, (int)wid, bidderPcId, reason);
        LOGA(1, 0xc5, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveBidRankStatusReq");
        return true;
    }

    blood::PacketBuffer* buf = blood::PacketBuffer::Acquire();
    if (!buf) {
        blood::Session::SendFmt(session, "hqhqE", 12, tid, (int)wid, bidderPcId, (int)2);
        LOGA(1, 0xc5, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveBidRankStatusReq");
        return true;
    }
    buf->size = 2;
    blood::Packet reply;
    blood::Packet_Init(&reply);
    reply.current = reply.first = reply.last = buf;
    SendPlainReplyHead(&reply, 11, tid, (u16)wid, bidderPcId);
    u16 rankCount = static_cast<u16>(saleIds.size());
    AppendField(&reply, &rankCount, 2);
    DealerState* state = DealerState::Instance();
    for (size_t i = 0; i < saleIds.size(); ++i) {
        const MarketDB::SaleRow* sale = state->FindSale(saleIds[i]);
        // Status: 1 = no sale, 2 = other seller, 3 = the bidder is the top bidder.
        u8 status = 1;
        if (sale) status = (sale->sellerPcId == bidderPcId) ? 2 : 3;
        AppendField(&reply, &saleIds[i], 8);
        AppendField(&reply, &status, 1);
    }
    SubmitPlainPacket(session, buf, &reply);
    LOGR(3, 0x23f,
         L"[%s], %s; sent retrieve bid rank status success ack, tid:0x%I64X, wid:%d, bidderPcId:0x%I64X",
         kJobTag, L"RetrieveBidRankStatusJob::ReplySuccess", tid, (int)wid, bidderPcId);
    LOGA(1, 0xc5, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRetrieveBidRankStatusReq");
    return true;
}

// =============================================================================================
// Reserve sale (cmd 13), CancelSaleReservation (16), RegisterSale (19), UpdateSalePrice (22),
// AbandonSale (25)
// =============================================================================================
bool HandleMarketDealerReserveSaleReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0xcb, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag, L"HandleMarketDealerReserveSaleReq");
    u16 cmd = 0, sellerWid = 0;
    u64 tid = 0, sellerPcId = 0, salePrice = 0;
    u8 saleType = 0;
    unsigned char account[16] = {0};
    u32 concurrentBonus = 0, accumulatedBonus = 0;
    // 's' fields need a caller buffer AND its capacity as two varargs (PacketFormat::Decompose).
    wchar_t worldName[64] = {0}, sellerName[64] = {0};
    u16 n = blood::Packet_Decompose(packet, "hqQhqossqii", &cmd, &tid, &saleType,
                                    &sellerWid, &sellerPcId, account,
                                    worldName, 64, sellerName, 64,
                                    &salePrice, &concurrentBonus, &accumulatedBonus);
    if (n == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"ReserveSaleJob::Initialize");
        SendFail(session, 15, tid, 2);
        LOGA(1, 0xdd, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerReserveSaleReq");
        return true;
    }
    LOGR(1, 0x2ae,
         L"[%s], %s; decomposed packet, tid:0x%I64X, saleType:%d, participantWid:%d, participantPcId:0x%I64X, salePrice:%I64d, bonus:(%d/%d)",
         kJobTag, L"ReserveSaleJob::Initialize", tid, (int)saleType, (int)sellerWid,
         sellerPcId, (i64)salePrice, (int)concurrentBonus, (int)accumulatedBonus);

    int reason = 0;
    if (saleType < 1 || saleType > 2 || sellerWid < 1 || sellerPcId < 1 ||
        salePrice < 1 || !worldName[0] || !sellerName[0]) {
        LOGR(0, 0x2da,
             L"[%s], %s; invalid parameter, tid:0x%I64X, saleType:%d, participantWid:%d, participantPcId:0x%I64X, salePrice:%I64d",
             kJobTag, L"ReserveSaleJob::verifyParameter", tid, (int)saleType,
             (int)sellerWid, sellerPcId, (i64)salePrice);
        reason = 9;
    }

    DealerJobConfig cfg = JobConfig();
    u64 unitPrice = DetermineUnitPrice(salePrice, 1);
    u64 bidUnitPrice = saleType == 1 ? DetermineBidUnitPrice(salePrice, cfg.bidPriceUnitRatio) : 0;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Int(cfg.concurrentSaleCount + (int)concurrentBonus));
    params.push_back(SqlValue::Int(cfg.accumulatedSaleCount + (int)accumulatedBonus));
    params.push_back(SqlValue::Int(cfg.ruleResetTime));
    params.push_back(SqlValue::Int((int)saleType));
    params.push_back(SqlValue::Int(sellerWid > 0 ? sellerWid : cfg.serviceWorldId));
    params.push_back(SqlValue::Big(sellerPcId));
    params.push_back(SqlValue::GuidVal(account));
    params.push_back(SqlValue::Text(worldName, 32));
    params.push_back(SqlValue::Text(sellerName, 32));
    params.push_back(SqlValue::Big(salePrice));
    params.push_back(SqlValue::Big(unitPrice));
    params.push_back(SqlValue::Big(bidUnitPrice));
    params.push_back(SqlValue::Big(0));                     // @NewSaleID OUTPUT placeholder
    std::vector<SqlValue> outputs;
    outputs.push_back(SqlValue::Big(0));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_ReserveSale", params, &outputs, &dbRet)) {
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to reserve sale, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, salePrice:%I64d",
             kJobTag, L"ReserveSaleJob::handleJob", dbRet, tid, (u64)0, sellerPcId, (i64)salePrice);
        reason = dbRet == 2 ? 10 : (dbRet == 3 ? 11 : 3);
    }
    if (reason) {
        SendFail(session, 15, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent reserve sale failure ack, tid:0x%I64X, sellerPcId:0x%I64X, salePrice:%I64d, failReason:%d",
             kJobTag, L"ReserveSaleJob::ReplyFailure", tid, sellerPcId, (i64)salePrice, reason);
    } else {
        u64 saleId = OutBig(outputs, 0);
        MarketDB::SaleRow row;
        row.saleId = saleId; row.saleType = saleType; row.sellerWid = sellerWid;
        row.sellerPcId = sellerPcId; row.sellerWorldName = worldName; row.sellerName = sellerName;
        row.salePrice = salePrice; row.unitPrice = unitPrice; row.bidUnitPrice = bidUnitPrice;
        row.saleStatus = 1; row.registrationTime = time(NULL);
        row.lastStatusUpdateTime = row.registrationTime;
        DealerState::Instance()->sales.push_back(row);
        RefreshState();
        SendOkId(session, 14, tid, saleId);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent reserve sale success ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, salePrice:%I64d",
             kJobTag, L"ReserveSaleJob::ReplySuccess", tid, saleId, sellerPcId, (i64)salePrice);
    }
    LOGA(1, 0xdd, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerReserveSaleReq");
    return true;
}

bool HandleMarketDealerCancelSaleReservationReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0xe3, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerCancelSaleReservationReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, sellerPcId = 0;
    if (blood::Packet_Decompose(packet, "hqqq", &cmd, &tid, &saleId, &sellerPcId) == 0) {
        LOGR(0, 0x32c, L"[%s], %s; failed to decompose packet", kJobTag,
             L"CancelSaleReservationJob::Initialize");
        SendFail(session, 18, tid, 2);
        LOGA(1, 0xf3, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerCancelSaleReservationReq");
        return true;
    }
    LOGR(1, 0x32f,
         L"[%s], %s; decomposed packet, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
         kJobTag, L"CancelSaleReservationJob::Initialize", tid, saleId, sellerPcId);
    int reason = 0;
    if (tid < 1 || saleId < 1) reason = 12;
    DealerState* state = DealerState::Instance();
    const MarketDB::SaleRow* sale = state->FindSale(saleId);
    if (!reason && !sale) reason = 13;
    if (!reason && sale && sale->sellerPcId != sellerPcId) reason = 13;
    int dbRet = 0;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Big(sellerPcId));
    if (!reason && !TryCall(L"usp_CancelSaleReservation", params, NULL, &dbRet)) {
        LOGR(0, 0x370,
             L"[%s], %s; failed to cancel sale reservation, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
             kJobTag, L"CancelSaleReservationJob::handleJob", dbRet, tid, saleId, sellerPcId);
        reason = DbReason(dbRet);
    }
    if (reason) {
        SendFail(session, 18, tid, reason);
        LOGR(3, 0x347,
             L"[%s], %s; sent cancel sale reservation failure ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, failReason:%d",
             kJobTag, L"CancelSaleReservationJob::ReplyFailure", tid, saleId, sellerPcId, reason);
    } else {
        for (size_t i = 0; i < state->sales.size(); ++i)
            if (state->sales[i].saleId == saleId) { state->sales.erase(state->sales.begin() + i); break; }
        RefreshState();
        SendOk(session, 17, tid);
        LOGR(3, 0x33c,
             L"[%s], %s; sent cancel sale reservation success ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
             kJobTag, L"CancelSaleReservationJob::ReplySuccess", tid, saleId, sellerPcId);
    }
    LOGA(1, 0xf3, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerCancelSaleReservationReq");
    return true;
}

bool HandleMarketDealerRegisterSaleReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0xf9, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag, L"HandleMarketDealerRegisterSaleReq");
    u16 cmd = 0, flag = 0, itemLevel = 0;
    u64 tid = 0, saleId = 0, sellerPcId = 0, pawnId = 0, itemInstanceId = 0;
    i32 saleDuration = 0, itemDataId = 0, itemExp = 0, itemAmount = 0;
    u8 itemCommon = 0, itemFirst = 0, itemSecond = 0, itemThird = 0, itemType = 0,
       itemGrade = 0, itemEquip = 0;
    wchar_t itemXml[1024] = {0};
    // "hi..." : the 'i' is the 4-byte fragment flag from the sender; skip it explicitly.
    u16 n = blood::Packet_Decompose(packet, "hiqqqqiQcccQqihiiccs", &cmd, &flag,
                                    &tid, &saleId, &sellerPcId, &pawnId, &saleDuration,
                                    &itemCommon, &itemFirst, &itemSecond, &itemThird,
                                    &itemType, &itemInstanceId, &itemDataId, &itemLevel,
                                    &itemExp, &itemAmount, &itemGrade, &itemEquip,
                                    itemXml, 1024);
    if (n == 0) {
        LOGR(0, 0x3b2, L"[%s], %s; failed to decompose packet", kJobTag,
             L"RegisterSaleJob::Initialize");
        // The original sends no reply when this packet cannot be decomposed.
        LOGA(1, 0x127, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRegisterSaleReq");
        return true;
    }
    LOGR(1, 0x3b5,
         L"[%s], %s; decomposed packet, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, pawnId:0x%I64X, saleDuration:%d, itemDataId:%d, itemAmount:%d",
         kJobTag, L"RegisterSaleJob::Initialize", tid, saleId, sellerPcId, pawnId,
         saleDuration, itemDataId, itemAmount);

    int reason = 0;
    if (tid < 1 || saleId < 1 || sellerPcId < 1 || pawnId < 1 || saleDuration < 1 ||
        itemCommon < 1 || itemDataId < 1 || itemAmount < 1) {
        LOGR(0, 0x3d6,
             L"[%s], %s; invalid parameter, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, pawnId:0x%I64X, saleDuration:%d, itemDataId:%d, itemAmount:%d",
             kJobTag, L"RegisterSaleJob::verifyParameter", tid, saleId, sellerPcId, pawnId,
             saleDuration, itemDataId, itemAmount);
        reason = 14;
    }
    DealerState* state = DealerState::Instance();
    const MarketDB::SaleRow* sale = state->FindSale(saleId);
    if (!reason && !sale) reason = 15;
    if (!reason && sale && sale->sellerPcId != sellerPcId) reason = 16;
    u64 unitPrice = sale ? DetermineUnitPrice(sale->salePrice, itemAmount) : 1;

    // usp_RegisterSale's @SaleExpirationTime is an OUTPUT in the middle of the signature;
    // MarketDB::Call binds trailing outputs, so it is passed here as an input timestamp slot.
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Big(sellerPcId));
    params.push_back(SqlValue::Big(pawnId));
    params.push_back(SqlValue::Big(unitPrice));
    params.push_back(SqlValue::Int(saleDuration));
    params.push_back(SqlValue::Time(time(NULL) + saleDuration));   // @SaleExpirationTime slot
    params.push_back(SqlValue::Int((int)itemCommon));
    params.push_back(SqlValue::Int((int)itemFirst));
    params.push_back(SqlValue::Int((int)itemSecond));
    params.push_back(SqlValue::Int((int)itemThird));
    params.push_back(SqlValue::Int((int)itemType));
    params.push_back(SqlValue::Big(itemInstanceId));
    params.push_back(SqlValue::Int(itemDataId));
    params.push_back(SqlValue::Int((int)itemLevel));
    params.push_back(SqlValue::Int(itemExp));
    params.push_back(SqlValue::Int(itemAmount));
    params.push_back(SqlValue::Int((int)itemGrade));
    params.push_back(SqlValue::Int((int)itemEquip));
    params.push_back(SqlValue::Text(itemXml, 1024));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_RegisterSale", params, NULL, &dbRet)) {
        LOGR(0, 0x415,
             L"[%s], %s; failed to register sale, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
             kJobTag, L"RegisterSaleJob::handleJob", dbRet, tid, saleId, sellerPcId);
        reason = DbReason(dbRet);
    }
    if (reason) {
        SendFail(session, 21, tid, reason);
        LOGR(3, 0x3cd,
             L"[%s], %s; sent register sale failure ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, failReason:%d",
             kJobTag, L"RegisterSaleJob::ReplyFailure", tid, saleId, sellerPcId, reason);
    } else {
        for (size_t i = 0; i < state->sales.size(); ++i) {
            MarketDB::SaleRow& r = state->sales[i];
            if (r.saleId != saleId) continue;
            r.saleStatus = 2; r.pawnId = pawnId; r.unitPrice = unitPrice;
            r.itemAmount = itemAmount; r.itemDataId = itemDataId; r.itemXmlData = itemXml;
            r.itemCommonCategory = itemCommon; r.itemFirstCategory = itemFirst;
            r.itemSecondCategory = itemSecond; r.itemThirdCategory = itemThird;
            r.itemType = itemType; r.itemInstanceId = itemInstanceId;
            r.itemLevel = itemLevel; r.itemExp = itemExp; r.itemGrade = itemGrade;
            r.itemEquipLevel = itemEquip;
            r.saleExpirationTime = time(NULL) + saleDuration;
            break;
        }
        RefreshState();
        SendOk(session, 20, tid);
        LOGR(3, 0x3c2,
             L"[%s], %s; sent register sale success ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
             kJobTag, L"RegisterSaleJob::ReplySuccess", tid, saleId, sellerPcId);
    }
    LOGA(1, 0x127, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerRegisterSaleReq");
    return true;
}

bool HandleMarketDealerUpdateSalePriceReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x12d, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerUpdateSalePriceReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, sellerPcId = 0, newPrice = 0;
    if (blood::Packet_Decompose(packet, "hqqqq", &cmd, &tid, &saleId, &sellerPcId, &newPrice) == 0) {
        LOGR(0, 0x450, L"[%s], %s; failed to decompose packet", kJobTag,
             L"UpdateSalePriceJob::Initialize");
        SendFail(session, 24, tid, 2);
        LOGA(1, 0x13d, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerUpdateSalePriceReq");
        return true;
    }
    LOGR(1, 0x453,
         L"[%s], %s; decomposed packet, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, newSalePrice:%I64d",
         kJobTag, L"UpdateSalePriceJob::Initialize", tid, saleId, sellerPcId, (i64)newPrice);
    int reason = 0;
    if (tid < 1 || saleId < 1 || newPrice < 1) reason = 22;
    DealerState* state = DealerState::Instance();
    const MarketDB::SaleRow* sale = state->FindSale(saleId);
    if (!reason && !sale) reason = 23;
    if (!reason && sale && sale->sellerPcId != sellerPcId) reason = 24;
    if (!reason && sale && sale->saleStatus != 2) reason = 25;

    u64 unitPrice = sale ? DetermineUnitPrice(newPrice, sale->itemAmount) : 1;
    u64 bidUnitPrice = sale && sale->saleType == 1
                       ? DetermineBidUnitPrice(newPrice, JobConfig().bidPriceUnitRatio) : 0;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Int(sale ? (int)sale->saleType : 1));
    params.push_back(SqlValue::Big(sellerPcId));
    params.push_back(SqlValue::Big(newPrice));
    params.push_back(SqlValue::Big(unitPrice));
    params.push_back(sale && sale->saleType == 1 ? SqlValue::Big(bidUnitPrice)
                                                 : SqlValue::Int(INT_MIN));  // SQL NULL
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_UpdateSalePrice", params, NULL, &dbRet)) {
        LOGR(0, 0x4aa,
             L"[%s], %s; failed to update sale price, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, newSalePrice:%I64d",
             kJobTag, L"UpdateSalePriceJob::handleJob", dbRet, tid, saleId, sellerPcId,
             (i64)newPrice);
        reason = dbRet == 2 ? 26 : DbReason(dbRet);
    }
    if (reason) {
        SendFail(session, 24, tid, reason);
        LOGR(3, 0x46b,
             L"[%s], %s; sent update sale price failure ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, newSalePrice:%I64d, failReason:%d",
             kJobTag, L"UpdateSalePriceJob::ReplyFailure", tid, saleId, sellerPcId,
             (i64)newPrice, reason);
    } else {
        for (size_t i = 0; i < state->sales.size(); ++i) {
            MarketDB::SaleRow& r = state->sales[i];
            if (r.saleId != saleId) continue;
            r.salePrice = newPrice; r.unitPrice = unitPrice;
            if (r.saleType == 1) r.bidUnitPrice = bidUnitPrice;
            break;
        }
        RefreshState();
        SendOk(session, 23, tid);
        LOGR(3, 0x460,
             L"[%s], %s; sent update sale price success ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, newSalePrice:%I64d",
             kJobTag, L"UpdateSalePriceJob::ReplySuccess", tid, saleId, sellerPcId, (i64)newPrice);
    }
    LOGA(1, 0x13d, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerUpdateSalePriceReq");
    return true;
}

bool HandleMarketDealerAbandonSaleReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x143, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag, L"HandleMarketDealerAbandonSaleReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, sellerPcId = 0;
    if (blood::Packet_Decompose(packet, "hqqq", &cmd, &tid, &saleId, &sellerPcId) == 0) {
        LOGR(0, 0x4e6, L"[%s], %s; failed to decompose packet", kJobTag,
             L"AbandonSaleJob::Initialize");
        SendFail(session, 27, tid, 2);
        LOGA(1, 0x153, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerAbandonSaleReq");
        return true;
    }
    LOGR(1, 0x4e9,
         L"[%s], %s; decomposed packet, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
         kJobTag, L"AbandonSaleJob::Initialize", tid, saleId, sellerPcId);
    int reason = 0;
    if (tid < 1 || saleId < 1) reason = 27;
    DealerState* state = DealerState::Instance();
    const MarketDB::SaleRow* sale = state->FindSale(saleId);
    if (!reason && !sale) reason = 28;
    if (!reason && sale && sale->sellerPcId != sellerPcId) reason = 27;

    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Int(sale ? (int)sale->saleType : 1));
    params.push_back(SqlValue::Big(sellerPcId));
    params.push_back(SqlValue::Big(0));                       // @DeliveryID OUTPUT
    std::vector<SqlValue> outputs;
    outputs.push_back(SqlValue::Big(0));
    outputs.push_back(SqlValue::Text(L"", 64));
    outputs.push_back(SqlValue::Text(L"", 512));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_AbandonSale", params, &outputs, &dbRet)) {
        LOGR(0, 0x54b,
             L"[%s], %s; failed to abandon sale, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
             kJobTag, L"AbandonSaleJob::handleJob", dbRet, tid, saleId, sellerPcId);
        reason = DbReason(dbRet);
    }
    if (reason) {
        SendFail(session, 27, tid, reason);
        LOGR(3, 0x501,
             L"[%s], %s; sent abandon sale failure ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, failReason:%d",
             kJobTag, L"AbandonSaleJob::ReplyFailure", tid, saleId, sellerPcId, reason);
    } else {
        for (size_t i = 0; i < state->sales.size(); ++i)
            if (state->sales[i].saleId == saleId) { state->sales[i].saleStatus = 6; break; }
        RefreshState();
        SendOk(session, 26, tid);
        LOGR(3, 0x4f6,
             L"[%s], %s; sent abandon sale success ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
             kJobTag, L"AbandonSaleJob::ReplySuccess", tid, saleId, sellerPcId);
    }
    LOGA(1, 0x153, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerAbandonSaleReq");
    return true;
}

// =============================================================================================
// ReserveBid (28), CancelBidReservation (31), RegisterBid (34), UpdateBidPrice (37),
// AbandonBid (40)
// =============================================================================================
bool HandleMarketDealerReserveBidReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x159, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag, L"HandleMarketDealerReserveBidReq");
    u16 cmd = 0, bidderWid = 0;
    u64 tid = 0, saleId = 0, bidderPcId = 0, bidPrice = 0;
    unsigned char account[16] = {0};
    wchar_t worldName[64] = {0}, bidderName[64] = {0};
    if (blood::Packet_Decompose(packet, "hqqhqossq", &cmd, &tid, &saleId, &bidderWid,
                                &bidderPcId, account, worldName, 64, bidderName, 64,
                                &bidPrice) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"ReserveBidJob::Initialize");
        SendFail(session, 30, tid, 2);
        LOGA(1, 0x169, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerReserveBidReq");
        return true;
    }
    LOGR(1, 0x2ae,
         L"[%s], %s; decomposed packet, tid:0x%I64X, saleId:0x%I64X, bidderWid:%d, bidderPcId:0x%I64X, bidPrice:%I64d",
         kJobTag, L"ReserveBidJob::Initialize", tid, saleId, (int)bidderWid, bidderPcId,
         (i64)bidPrice);
    int reason = 0;
    if (saleId < 1 || bidderWid < 1 || bidderPcId < 1 || bidPrice < 1 ||
        !worldName[0] || !bidderName[0]) {
        reason = 0x20;   // ReserveBidJob::verifyParameter
        LOGR(0, 0x2da,
             L"[%s], %s; invalid parameter, tid:0x%I64X, saleId:0x%I64X, bidderPcId:0x%I64X, bidPrice:%I64d",
             kJobTag, L"ReserveBidJob::verifyParameter", tid, saleId, bidderPcId, (i64)bidPrice);
    }
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Int(JobConfig().concurrentBidCount));
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Int(bidderWid));
    params.push_back(SqlValue::Big(bidderPcId));
    params.push_back(SqlValue::GuidVal(account));
    params.push_back(SqlValue::Text(worldName, 32));
    params.push_back(SqlValue::Text(bidderName, 32));
    params.push_back(SqlValue::Big(bidPrice));
    params.push_back(SqlValue::Big(0));                       // @NewBidID OUTPUT
    std::vector<SqlValue> outputs;
    outputs.push_back(SqlValue::Big(0));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_ReserveBid", params, &outputs, &dbRet)) {
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to reserve bid, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, bidderPcId:0x%I64X, bidPrice:%I64d",
             kJobTag, L"ReserveBidJob::handleJob", dbRet, tid, saleId, bidderPcId, (i64)bidPrice);
        reason = dbRet == 2 ? 10 : (dbRet == 3 ? 11 : DbReason(dbRet));
    }
    if (reason) {
        SendFail(session, 30, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent reserve bid failure ack, tid:0x%I64X, saleId:0x%I64X, bidderPcId:0x%I64X, failReason:%d",
             kJobTag, L"ReserveBidJob::ReplyFailure", tid, saleId, bidderPcId, reason);
    } else {
        u64 bidId = OutBig(outputs, 0);
        MarketDB::BidRow row;
        row.saleId = saleId; row.bidId = bidId; row.bidderPcId = bidderPcId;
        row.bidderWid = bidderWid; row.bidderWorldName = worldName; row.bidderName = bidderName;
        row.bidPrice = bidPrice;
        DealerState::Instance()->bids.push_back(row);
        RefreshState();
        SendOkId(session, 29, tid, bidId);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent reserve bid success ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"ReserveBidJob::ReplySuccess", tid, saleId, bidId);
    }
    LOGA(1, 0x169, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerReserveBidReq");
    return true;
}

bool HandleMarketDealerCancelBidReservationReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x16f, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerCancelBidReservationReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, bidId = 0, bidderPcId = 0;
    if (blood::Packet_Decompose(packet, "hqqqq", &cmd, &tid, &saleId, &bidId, &bidderPcId) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"CancelBidReservationJob::Initialize");
        SendFail(session, 33, tid, 2);
        LOGA(1, 0x17f, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerCancelBidReservationReq");
        return true;
    }
    int reason = 0;
    if (tid < 1 || saleId < 1 || bidId < 1) reason = 0x28;
    DealerState* state = DealerState::Instance();
    const MarketDB::BidRow* bid = state->FindBid(saleId, bidId);
    if (!reason && !bid) reason = 13;
    if (!reason && bid && bid->bidderPcId != bidderPcId) reason = 13;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(bidId));
    params.push_back(SqlValue::Big(bidderPcId));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_CancelBidReservation", params, NULL, &dbRet)) {
        reason = DbReason(dbRet);
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to cancel bid reservation, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"CancelBidReservationJob::handleJob", dbRet, tid, saleId, bidId);
    }
    if (reason) {
        SendFail(session, 33, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent cancel bid reservation failure ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X, failReason:%d",
             kJobTag, L"CancelBidReservationJob::ReplyFailure", tid, saleId, bidId, reason);
    } else {
        for (size_t i = 0; i < state->bids.size(); ++i)
            if (state->bids[i].saleId == saleId && state->bids[i].bidId == bidId) {
                state->bids.erase(state->bids.begin() + i); break;
            }
        RefreshState();
        SendOk(session, 32, tid);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent cancel bid reservation success ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"CancelBidReservationJob::ReplySuccess", tid, saleId, bidId);
    }
    LOGA(1, 0x17f, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerCancelBidReservationReq");
    return true;
}

bool HandleMarketDealerRegisterBidReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x185, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag, L"HandleMarketDealerRegisterBidReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, bidId = 0, bidderPcId = 0, pawnId = 0;
    if (blood::Packet_Decompose(packet, "hqqqqq", &cmd, &tid, &saleId, &bidId,
                                &bidderPcId, &pawnId) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"RegisterBidJob::Initialize");
        SendFail(session, 36, tid, 2);
        LOGA(1, 0x195, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerRegisterBidReq");
        return true;
    }
    int reason = 0;
    if (tid < 1 || saleId < 1 || bidId < 1 || bidderPcId < 1 || pawnId < 1) reason = 0x2c;
    DealerState* state = DealerState::Instance();
    const MarketDB::BidRow* bid = state->FindBid(saleId, bidId);
    if (!reason && !bid) reason = 15;
    if (!reason && bid && bid->bidderPcId != bidderPcId) reason = 16;
    const MarketDB::SaleRow* sale = state->FindSale(saleId);
    u64 newUnitPrice = DetermineBidUnitPrice(sale ? sale->salePrice : 1,
                                              JobConfig().bidPriceUnitRatio);
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Big(bidId));
    params.push_back(SqlValue::Big(bidderPcId));
    params.push_back(SqlValue::Big(pawnId));
    params.push_back(SqlValue::Big(bid ? bid->bidPrice : 1));
    params.push_back(SqlValue::Big(newUnitPrice));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_RegisterBid", params, NULL, &dbRet)) {
        reason = DbReason(dbRet);
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to register bid, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"RegisterBidJob::handleJob", dbRet, tid, saleId, bidId);
    }
    if (reason) {
        SendFail(session, 36, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent register bid failure ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X, failReason:%d",
             kJobTag, L"RegisterBidJob::ReplyFailure", tid, saleId, bidId, reason);
    } else {
        for (size_t i = 0; i < state->bids.size(); ++i)
            if (state->bids[i].saleId == saleId && state->bids[i].bidId == bidId) {
                state->bids[i].pawnId = pawnId; state->bids[i].newUnitPrice = newUnitPrice;
                break;
            }
        RefreshState();
        SendOk(session, 35, tid);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent register bid success ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"RegisterBidJob::ReplySuccess", tid, saleId, bidId);
    }
    LOGA(1, 0x195, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerRegisterBidReq");
    return true;
}

bool HandleMarketDealerUpdateBidPriceReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x19b, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag, L"HandleMarketDealerUpdateBidPriceReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, bidId = 0, bidderPcId = 0, maxPrice = 0, extra = 0;
    if (blood::Packet_Decompose(packet, "hqqqqqq", &cmd, &tid, &saleId, &bidId,
                                &bidderPcId, &maxPrice, &extra) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"UpdateBidPriceJob::Initialize");
        SendFail(session, 39, tid, 2);
        LOGA(1, 0x1ab, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerUpdateBidPriceReq");
        return true;
    }
    int reason = 0;
    if (tid < 1 || saleId < 1 || bidId < 1 || maxPrice < 1) reason = 0x34;
    DealerState* state = DealerState::Instance();
    const MarketDB::BidRow* bid = state->FindBid(saleId, bidId);
    if (!reason && !bid) reason = 23;
    if (!reason && bid && bid->bidderPcId != bidderPcId) reason = 24;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Big(bidId));
    params.push_back(SqlValue::Big(bidderPcId));
    params.push_back(SqlValue::Big(maxPrice));
    params.push_back(SqlValue::Big(extra));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_UpdateBidPrice", params, NULL, &dbRet)) {
        reason = DbReason(dbRet);
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to update bid price, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"UpdateBidPriceJob::handleJob", dbRet, tid, saleId, bidId);
    }
    if (reason) {
        SendFail(session, 39, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent update bid price failure ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X, failReason:%d",
             kJobTag, L"UpdateBidPriceJob::ReplyFailure", tid, saleId, bidId, reason);
    } else {
        for (size_t i = 0; i < state->bids.size(); ++i)
            if (state->bids[i].saleId == saleId && state->bids[i].bidId == bidId) {
                state->bids[i].bidPrice = maxPrice; state->bids[i].newUnitPrice = extra;
                break;
            }
        RefreshState();
        SendOk(session, 38, tid);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent update bid price success ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"UpdateBidPriceJob::ReplySuccess", tid, saleId, bidId);
    }
    LOGA(1, 0x1ab, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerUpdateBidPriceReq");
    return true;
}

bool HandleMarketDealerAbandonBidReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x1b1, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag, L"HandleMarketDealerAbandonBidReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, bidId = 0, bidderPcId = 0;
    if (blood::Packet_Decompose(packet, "hqqqq", &cmd, &tid, &saleId, &bidId, &bidderPcId) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"AbandonBidJob::Initialize");
        SendFail(session, 42, tid, 2);
        LOGA(1, 0x1c1, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerAbandonBidReq");
        return true;
    }
    int reason = 0;
    if (tid < 1 || saleId < 1 || bidId < 1) reason = 0x3e;
    DealerState* state = DealerState::Instance();
    const MarketDB::BidRow* bid = state->FindBid(saleId, bidId);
    if (!reason && !bid) reason = 28;
    if (!reason && bid && bid->bidderPcId != bidderPcId) reason = 27;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Big(bidId));
    params.push_back(SqlValue::Big(bidderPcId));
    params.push_back(SqlValue::Big(0));
    std::vector<SqlValue> outputs;
    outputs.push_back(SqlValue::Big(0));
    outputs.push_back(SqlValue::Text(L"", 64));
    outputs.push_back(SqlValue::Text(L"", 512));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_AbandonBid", params, &outputs, &dbRet)) {
        reason = DbReason(dbRet);
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to abandon bid, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"AbandonBidJob::handleJob", dbRet, tid, saleId, bidId);
    }
    if (reason) {
        SendFail(session, 42, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent abandon bid failure ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X, failReason:%d",
             kJobTag, L"AbandonBidJob::ReplyFailure", tid, saleId, bidId, reason);
    } else {
        for (size_t i = 0; i < state->bids.size(); ++i)
            if (state->bids[i].saleId == saleId && state->bids[i].bidId == bidId) {
                state->bids.erase(state->bids.begin() + i); break;
            }
        RefreshState();
        SendOk(session, 41, tid);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent abandon bid success ack, tid:0x%I64X, saleId:0x%I64X, bidId:0x%I64X",
             kJobTag, L"AbandonBidJob::ReplySuccess", tid, saleId, bidId);
    }
    LOGA(1, 0x1c1, L"[%s], %s; <END PACKET HANDLER>", kAgentTag, L"HandleMarketDealerAbandonBidReq");
    return true;
}

// =============================================================================================
// ReservePurchase (43), CancelPurchaseReservation (46), RegisterPurchase (49)
// =============================================================================================
bool HandleMarketDealerReservePurchaseReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x1c7, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerReservePurchaseReq");
    u16 cmd = 0, purchaserWid = 0;
    u64 tid = 0, saleId = 0, purchaserPcId = 0, purchasePrice = 0;
    unsigned char account[16] = {0};
    wchar_t worldName[64] = {0}, purchaserName[64] = {0};
    if (blood::Packet_Decompose(packet, "hqqhqossq", &cmd, &tid, &saleId, &purchaserWid,
                                &purchaserPcId, account, worldName, 64, purchaserName, 64,
                                &purchasePrice) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"ReservePurchaseJob::Initialize");
        SendFail(session, 45, tid, 2);
        LOGA(1, 0x1d7, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerReservePurchaseReq");
        return true;
    }
    int reason = 0;
    if (saleId < 1 || purchaserWid < 1 || purchaserPcId < 1 || purchasePrice < 1) reason = 0x46;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Int(purchaserWid));
    params.push_back(SqlValue::Big(purchaserPcId));
    params.push_back(SqlValue::GuidVal(account));
    params.push_back(SqlValue::Text(worldName, 32));
    params.push_back(SqlValue::Text(purchaserName, 32));
    params.push_back(SqlValue::Big(purchasePrice));
    params.push_back(SqlValue::Big(0));                       // @NewPurchaseID OUTPUT
    std::vector<SqlValue> outputs;
    outputs.push_back(SqlValue::Big(0));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_ReservePurchase", params, &outputs, &dbRet)) {
        reason = dbRet == 2 ? 10 : (dbRet == 3 ? 11 : DbReason(dbRet));
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to reserve purchase, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, purchaserPcId:0x%I64X",
             kJobTag, L"ReservePurchaseJob::handleJob", dbRet, tid, saleId, purchaserPcId);
    }
    if (reason) {
        SendFail(session, 45, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent reserve purchase failure ack, tid:0x%I64X, saleId:0x%I64X, purchaserPcId:0x%I64X, failReason:%d",
             kJobTag, L"ReservePurchaseJob::ReplyFailure", tid, saleId, purchaserPcId, reason);
    } else {
        u64 purchaseId = OutBig(outputs, 0);
        MarketDB::PurchaseRow row;
        row.saleId = saleId; row.purchaseId = purchaseId; row.purchaserPcId = purchaserPcId;
        row.purchaserWid = purchaserWid; row.purchaserWorldName = worldName;
        row.purchaserName = purchaserName; row.purchasePrice = purchasePrice;
        DealerState::Instance()->purchases.push_back(row);
        RefreshState();
        SendOkId(session, 44, tid, purchaseId);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent reserve purchase success ack, tid:0x%I64X, saleId:0x%I64X, purchaseId:0x%I64X",
             kJobTag, L"ReservePurchaseJob::ReplySuccess", tid, saleId, purchaseId);
    }
    LOGA(1, 0x1d7, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerReservePurchaseReq");
    return true;
}

bool HandleMarketDealerCancelPurchaseReservationReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x1dd, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerCancelPurchaseReservationReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, purchaseId = 0, purchaserPcId = 0;
    if (blood::Packet_Decompose(packet, "hqqqq", &cmd, &tid, &saleId, &purchaseId,
                                &purchaserPcId) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"CancelPurchaseReservationJob::Initialize");
        SendFail(session, 48, tid, 2);
        LOGA(1, 0x1ed, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerCancelPurchaseReservationReq");
        return true;
    }
    int reason = 0;
    if (tid < 1 || saleId < 1 || purchaseId < 1) reason = 0x4d;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(purchaseId));
    params.push_back(SqlValue::Big(purchaserPcId));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_CancelPurchaseReservation", params, NULL, &dbRet)) {
        reason = DbReason(dbRet);
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to cancel purchase reservation, dbRetValue:%d, tid:0x%I64X, purchaseId:0x%I64X",
             kJobTag, L"CancelPurchaseReservationJob::handleJob", dbRet, tid, purchaseId);
    }
    if (reason) {
        SendFail(session, 48, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent cancel purchase reservation failure ack, tid:0x%I64X, saleId:0x%I64X, purchaseId:0x%I64X, failReason:%d",
             kJobTag, L"CancelPurchaseReservationJob::ReplyFailure", tid, saleId,
             purchaseId, reason);
    } else {
        DealerState* state = DealerState::Instance();
        for (size_t i = 0; i < state->purchases.size(); ++i)
            if (state->purchases[i].purchaseId == purchaseId) {
                state->purchases.erase(state->purchases.begin() + i); break;
            }
        RefreshState();
        SendOk(session, 47, tid);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent cancel purchase reservation success ack, tid:0x%I64X, saleId:0x%I64X, purchaseId:0x%I64X",
             kJobTag, L"CancelPurchaseReservationJob::ReplySuccess", tid, saleId, purchaseId);
    }
    LOGA(1, 0x1ed, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerCancelPurchaseReservationReq");
    return true;
}

bool HandleMarketDealerRegisterPurchaseReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 499, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRegisterPurchaseReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, purchaseId = 0, purchaserPcId = 0, pawnId = 0;
    if (blood::Packet_Decompose(packet, "hqqqqq", &cmd, &tid, &saleId, &purchaseId,
                                &purchaserPcId, &pawnId) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"RegisterPurchaseJob::Initialize");
        SendFail(session, 51, tid, 2);
        LOGA(1, 0x203, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRegisterPurchaseReq");
        return true;
    }
    int reason = 0;
    if (tid < 1 || saleId < 1 || purchaseId < 1 || purchaserPcId < 1 || pawnId < 1) reason = 0x52;
    DealerState* state = DealerState::Instance();
    bool found = false;
    u64 purchasePrice = 0, purchaserWid = 0;
    std::wstring purchaserName;
    for (size_t i = 0; i < state->purchases.size(); ++i) {
        const MarketDB::PurchaseRow& r = state->purchases[i];
        if (r.saleId == saleId && r.purchaseId == purchaseId) {
            found = true; purchasePrice = r.purchasePrice;
            purchaserWid = r.purchaserWid; purchaserName = r.purchaserName;
            break;
        }
    }
    if (!reason && !found) reason = 15;

    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Big(purchaseId));
    params.push_back(SqlValue::Big(purchaserPcId));
    params.push_back(SqlValue::Big(pawnId));
    params.push_back(SqlValue::Big(purchasePrice));
    params.push_back(SqlValue::Int(JobConfig().ruleResetTime));
    for (int i = 0; i < 7; ++i)
        params.push_back(i == 0 || i == 3 || i == 4 ? SqlValue::Big(0)
                                                    : SqlValue::Text(L"", i % 2 ? 512 : 64));
    std::vector<SqlValue> outputs;
    outputs.push_back(SqlValue::Big(0));
    outputs.push_back(SqlValue::Text(L"", 64));
    outputs.push_back(SqlValue::Text(L"", 512));
    outputs.push_back(SqlValue::Big(0));
    outputs.push_back(SqlValue::Big(0));
    outputs.push_back(SqlValue::Text(L"", 64));
    outputs.push_back(SqlValue::Text(L"", 512));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_RegisterPurchase", params, &outputs, &dbRet)) {
        reason = DbReason(dbRet);
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to register purchase, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, purchaseId:0x%I64X",
             kJobTag, L"RegisterPurchaseJob::handleJob", dbRet, tid, saleId, purchaseId);
    }
    if (reason) {
        SendFail(session, 51, tid, reason);
        LOGR(3, 0x2c8,
             L"[%s], %s; sent register purchase failure ack, tid:0x%I64X, saleId:0x%I64X, purchaseId:0x%I64X, failReason:%d",
             kJobTag, L"RegisterPurchaseJob::ReplyFailure", tid, saleId, purchaseId, reason);
    } else {
        for (size_t i = 0; i < state->purchases.size(); ++i)
            if (state->purchases[i].purchaseId == purchaseId) {
                state->purchases.erase(state->purchases.begin() + i); break;
            }
        for (size_t i = 0; i < state->sales.size(); ++i)
            if (state->sales[i].saleId == saleId) { state->sales[i].saleStatus = 4; break; }
        MarketDB::DeliveryRow delivery;
        delivery.deliveryId = OutBig(outputs, 0);
        delivery.saleId = saleId; delivery.serviceId = purchaseId;
        delivery.recipientPcId = purchaserPcId; delivery.moneyAmount = purchasePrice;
        delivery.serviceType = 2; delivery.status = 1;
        state->deliveries.push_back(delivery);
        MarketDB::DeliveryRow item = delivery;
        item.deliveryId = OutBig(outputs, 4); item.moneyAmount = 0; item.serviceType = 4;
        state->deliveries.push_back(item);
        RefreshState();
        SendOk(session, 50, tid);
        LOGR(3, 0x2bd,
             L"[%s], %s; sent register purchase success ack, tid:0x%I64X, saleId:0x%I64X, purchaseId:0x%I64X",
             kJobTag, L"RegisterPurchaseJob::ReplySuccess", tid, saleId, purchaseId);
    }
    LOGA(1, 0x203, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRegisterPurchaseReq");
    return true;
}

// =============================================================================================
// Delivery status jobs: PawnRemovalFailure (55), PawnRemovalSuccess (58),
// PostRegistrationFailure (61), PostRegistrationSuccess (64), RetryReady (67)
// =============================================================================================
namespace {
bool SimpleDeliveryStatusJob(blood::Session* session, blood::Packet* packet,
                             const wchar_t* jobName, const wchar_t* proc,
                             const wchar_t* okFunc, const wchar_t* failFunc,
                             int reqCmd, int okCmd, int failCmd, int invalidReason,
                             bool withReceipt, int logLineBegin, int logLineEnd,
                             int logLineOk, int logLineFail, int status) {
    LOGA(1, logLineBegin, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerUpdateStatusReq");
    u16 cmd = 0; u64 tid = 0, deliveryId = 0, receiptId = 0;
    const char* fmt = withReceipt ? "hqqq" : "hqq";
    u16 n = withReceipt ? blood::Packet_Decompose(packet, fmt, &cmd, &tid, &deliveryId, &receiptId)
                        : blood::Packet_Decompose(packet, fmt, &cmd, &tid, &deliveryId);
    if (n == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag, jobName);
        SendFail(session, failCmd, tid, 2);
        LOGA(1, logLineEnd, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerUpdateStatusReq");
        return true;
    }
    LOGR(1, 0x2ae,
         L"[%s], %s; decomposed packet, tid:0x%I64X, deliveryId:0x%I64X",
         kJobTag, jobName, tid, deliveryId);
    int reason = 0;
    if (tid < 1 || deliveryId < 1) reason = invalidReason;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(deliveryId));
    if (withReceipt) params.push_back(SqlValue::Big(receiptId));
    int dbRet = 0;
    if (!reason && !TryCall(proc, params, NULL, &dbRet)) {
        reason = DbReason(dbRet);
        LOGR(0, 0x2ef,
             L"[%s], %s; failed to update job status, dbRetValue:%d, tid:0x%I64X, deliveryId:0x%I64X",
             kJobTag, jobName, dbRet, tid, deliveryId);
    }
    if (reason) {
        SendFail(session, failCmd, tid, reason);
        LOGR(3, logLineFail,
             L"[%s], %s; sent job status update failure ack, tid:0x%I64X, deliveryId:0x%I64X, failReason:%d",
             kJobTag, failFunc, tid, deliveryId, reason);
    } else {
        DealerState* state = DealerState::Instance();
        for (size_t i = 0; i < state->deliveries.size(); ++i)
            if (state->deliveries[i].deliveryId == deliveryId) {
                state->deliveries[i].status = status; break;
            }
        RefreshState();
        SendOk(session, okCmd, tid);
        LOGR(3, logLineOk,
             L"[%s], %s; sent job status update success ack, tid:0x%I64X, deliveryId:0x%I64X",
             kJobTag, okFunc, tid, deliveryId);
    }
    (void)reqCmd;
    LOGA(1, logLineEnd, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerUpdateStatusReq");
    return true;
}
} // namespace

bool HandleMarketDealerUpdateStatusToReportSuccessReq(blood::Session* session, blood::Packet* packet) {
    return SimpleDeliveryStatusJob(session, packet, L"UpdateStatusToReportSuccessJob",
        L"usp_UpdateStatusToReportSuccess", L"UpdateStatusToReportSuccessJob::ReplySuccess",
        L"UpdateStatusToReportSuccessJob::ReplyFailure", 52, 53, 54, 0x5a, false,
        0x1f9, 0x209, 0xb37, 0xb37, 4);
}

bool HandleMarketDealerUpdateStatusToRetryReadyReq(blood::Session* session, blood::Packet* packet) {
    bool r = SimpleDeliveryStatusJob(session, packet, L"UpdateStatusToRetryReadyJob",
        L"usp_UpdateStatusToRetryReady", L"UpdateStatusToRetryReadyJob::ReplySuccess",
        L"UpdateStatusToRetryReadyJob::ReplyFailure", 67, 68, 69, 0x61, false,
        0x277, 0x288, 0xcd4, 0xcd4, 1);
    return r;
}
bool HandleMarketDealerUpdateStatusToPawnRemovalFailureReq(blood::Session* session, blood::Packet* packet) {
    return SimpleDeliveryStatusJob(session, packet, L"UpdateStatusToPawnRemovalFailureJob",
        L"usp_UpdateStatusToPawnRemovalFailure", L"UpdateStatusToPawnRemovalFailureJob::ReplySuccess",
        L"UpdateStatusToPawnRemovalFailureJob::ReplyFailure", 55, 56, 57, 0x5d, false,
        0x21f, 0x22f, 0xb89, 0xb89, 5);
}
bool HandleMarketDealerUpdateStatusToPawnRemovalSuccessReq(blood::Session* session, blood::Packet* packet) {
    return SimpleDeliveryStatusJob(session, packet, L"UpdateStatusToPawnRemovalSuccessJob",
        L"usp_UpdateStatusToPawnRemovalSuccess", L"UpdateStatusToPawnRemovalSuccessJob::ReplySuccess",
        L"UpdateStatusToPawnRemovalSuccessJob::ReplyFailure", 58, 59, 60, 0x5e, false,
        0x235, 0x245, 0xbdb, 0xbdb, 6);
}
bool HandleMarketDealerUpdateStatusToPostRegistrationFailureReq(blood::Session* session, blood::Packet* packet) {
    return SimpleDeliveryStatusJob(session, packet, L"UpdateStatusToPostRegistrationFailureJob",
        L"usp_UpdateStatusToPostRegistrationFailure", L"UpdateStatusToPostRegistrationFailureJob::ReplySuccess",
        L"UpdateStatusToPostRegistrationFailureJob::ReplyFailure", 61, 62, 63, 0x5f, false,
        0x24b, 0x25b, 0xc2d, 0xc2d, 5);
}
bool HandleMarketDealerUpdateStatusToPostRegistrationSuccessReq(blood::Session* session, blood::Packet* packet) {
    return SimpleDeliveryStatusJob(session, packet, L"UpdateStatusToPostRegistrationSuccessJob",
        L"usp_UpdateStatusToPostRegistrationSuccess", L"UpdateStatusToPostRegistrationSuccessJob::ReplySuccess",
        L"UpdateStatusToPostRegistrationSuccessJob::ReplyFailure", 64, 65, 66, 0x60, true,
        0x261, 0x271, 0xc81, 0xc81, 6);
}

// =============================================================================================
// Reservation list (cmd 0x46/70), CancelReservationList (cmd 0x49/73)
// =============================================================================================
bool HandleMarketDealerRetrieveReservationListReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x28e, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRetrieveReservationListReq");
    u16 cmd = 0, wid = 0; u64 tid = 0, pcId = 0;
    if (blood::Packet_Decompose(packet, "hqhq", &cmd, &tid, &wid, &pcId) == 0) {
        LOGR(0, 0x2ab, L"[%s], %s; failed to decompose packet", kJobTag,
             L"RetrieveReservationListJob::Initialize");
        blood::Session::SendFmt(session, "hqhqE", 72, tid, (int)wid, pcId, (int)2);
        LOGA(1, 0x29f, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveReservationListReq");
        return true;
    }
    LOGR(1, 0x2ae,
         L"[%s], %s; decomposed packet, tid:0x%I64X, wid:%d, pcId:0x%I64X",
         kJobTag, L"RetrieveReservationListJob::Initialize", tid, (int)wid, pcId);
    int reason = 0;
    if (pcId < 1) reason = 98;
    std::vector<MarketDB::DeliveryRow> rows;
    if (!reason && !MarketDB::RetrieveReservationList(pcId, &rows)) reason = 3;
    if (reason) {
        blood::Session::SendFmt(session, "hqhqE", 72, tid, (int)wid, pcId, (int)(u16)reason);
        LOGR(3, 0xd5a,
             L"[%s], %s; sent retrieve reservation list failure ack, tid:0x%I64X, wid:%d, pcId:0x%I64X, failReason:%d",
             kJobTag, L"RetrieveReservationListJob::ReplyFailure", tid, (int)wid, pcId, reason);
        LOGA(1, 0x29f, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveReservationListReq");
        return true;
    }
    blood::PacketBuffer* buf = blood::PacketBuffer::Acquire();
    if (!buf) {
        blood::Session::SendFmt(session, "hqhqE", 72, tid, (int)wid, pcId, (int)2);
        LOGA(1, 0x29f, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerRetrieveReservationListReq");
        return true;
    }
    buf->size = 2;
    blood::Packet reply;
    blood::Packet_Init(&reply);
    reply.current = reply.first = reply.last = buf;
    SendPlainReplyHead(&reply, 71, tid, (u16)wid, pcId);
    u16 rowCount = static_cast<u16>(rows.size());
    AppendField(&reply, &rowCount, 2);
    for (size_t i = 0; i < rows.size(); ++i) {
        const MarketDB::DeliveryRow& r = rows[i];
        u8 type = static_cast<u8>(r.serviceType);
        AppendField(&reply, &type, 1);
        AppendField(&reply, &r.serviceId, 8);
        AppendField(&reply, &r.saleId, 8);
    }
    SubmitPlainPacket(session, buf, &reply);
    LOGR(3, 0xd4d,
         L"[%s], %s; sent retrieve reservation list success ack, tid:0x%I64X, wid:%d, pcId:0x%I64X, contextCount:%d",
         kJobTag, L"RetrieveReservationListJob::ReplySuccess", tid, (int)wid, pcId,
         (int)rows.size());
    LOGA(1, 0x29f, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerRetrieveReservationListReq");
    return true;
}

bool HandleMarketDealerCancelReservationListReq(blood::Session* session, blood::Packet* packet) {
    LOGA(1, 0x2a5, L"[%s], %s; <BEGIN PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerCancelReservationListReq");
    u16 cmd = 0, wid = 0, count = 0;
    u64 tid = 0, pcId = 0;
    if (blood::Packet_Decompose(packet, "hqhq", &cmd, &tid, &wid, &pcId) == 0) {
        LOGR(0, 0xdd1, L"[%s], %s; failed to decompose packet", kJobTag,
             L"CancelReservationListJob::Initialize");
        blood::Session::SendFmt(session, "hqhqE", 75, tid, (int)wid, pcId, (int)2);
        LOGA(1, 0x2b5, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
             L"HandleMarketDealerCancelReservationListReq");
        return true;
    }
    LOGR(1, 0xdd4,
         L"[%s], %s; decomposed packet, tid:0x%I64X, wid:%d, pcId:0x%I64X",
         kJobTag, L"CancelReservationListJob::Initialize", tid, (int)wid, pcId);
    RawPacketReader reader(packet, 20);
    count = reader.U16();
    int reason = 0;
    if (count == 0 || count > (u16)MaxListRows()) {
        LOGR(0, 0xdd8,
             L"[%s], %s; invalid reservation count, tid:0x%I64X, wid:%d, pcId:0x%I64X, reservationCount:%d",
             kJobTag, L"CancelReservationListJob::verifyParameter", tid, (int)wid, pcId,
             (int)count);
        reason = 5;
    }
    DealerState* state = DealerState::Instance();
    for (u16 i = 0; !reason && i < count; ++i) {
        u8 type = reader.U8();
        u64 serviceId = reader.U64();
        u64 saleId = reader.U64();
        (void)type;
        std::vector<SqlValue> params;
        params.push_back(SqlValue::Big(serviceId));
        params.push_back(SqlValue::Big(saleId));
        params.push_back(SqlValue::Big(pcId));
        int dbRet = 0;
        if (!TryCall(L"usp_SuspendSaleByManager", params, NULL, &dbRet)) reason = DbReason(dbRet);
        for (size_t k = 0; k < state->deliveries.size(); ++k)
            if (state->deliveries[k].serviceId == serviceId) {
                state->deliveries[k].status = 5; break;
            }
    }
    RefreshState();
    if (reason) {
        blood::Session::SendFmt(session, "hqhqE", 75, tid, (int)wid, pcId, (int)(u16)reason);
        LOGR(3, 0xdc3,
             L"[%s], %s; sent cancel reservation list failure ack, tid:0x%I64X, wid:%d, pcId:0x%I64X, failReason:%d",
             kJobTag, L"CancelReservationListJob::ReplyFailure", tid, (int)wid, pcId, reason);
    } else {
        blood::Session::SendFmt(session, "hqhq", 74, tid, (int)wid, pcId);
        LOGR(3, 0xdbe,
             L"[%s], %s; sent cancel reservation list success ack, tid:0x%I64X, wid:%d, pcId:0x%I64X",
             kJobTag, L"CancelReservationListJob::ReplySuccess", tid, (int)wid, pcId);
    }
    LOGA(1, 0x2b5, L"[%s], %s; <END PACKET HANDLER>", kAgentTag,
         L"HandleMarketDealerCancelReservationListReq");
    return true;
}

// =============================================================================================
// Manager port
// =============================================================================================
bool HandleMarketManagerSuspendSaleReq(blood::Session* session, blood::Packet* packet) {
    LOGM(1, 0x57, L"[%s], %s; <BEGIN PACKET HANDLER>", kMgrTag, L"HandleMarketManagerSuspendSaleReq");
    u16 cmd = 0; u64 tid = 0, saleId = 0, sellerPcId = 0;
    if (blood::Packet_Decompose(packet, "hqqq", &cmd, &tid, &saleId, &sellerPcId) == 0) {
        LOGMR(0, 0x2f, L"[%s], %s; failed to decompose packet", kMgmtJobTag,
              L"SuspendSaleManagementJob::Initialize");
        blood::Session::SendFmt(session, "hqqE", 6, tid, saleId, (int)2);
        LOGM(1, 0x6f, L"[%s], %s; <END PACKET HANDLER>", kMgrTag,
             L"HandleMarketManagerSuspendSaleReq");
        return true;
    }
    LOGMR(1, 0x32,
         L"[%s], %s; decomposed packet, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
         kMgmtJobTag, L"SuspendSaleManagementJob::Initialize", tid, saleId, sellerPcId);
    int reason = 0;
    if (tid < 1 || saleId < 1) reason = 5;
    DealerState* state = DealerState::Instance();
    const MarketDB::SaleRow* sale = state->FindSale(saleId);
    if (!reason && !sale) reason = 6;
    if (!reason && sale && sale->sellerPcId != sellerPcId) reason = 8;
    std::vector<SqlValue> params;
    params.push_back(SqlValue::Big(saleId));
    params.push_back(SqlValue::Big(sellerPcId));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_SuspendSaleByManager", params, NULL, &dbRet)) {
        reason = DbReason(dbRet);
        LOGMR(0, 0x74,
              L"[%s], %s; failed to suspend sale by manager, dbRetValue:%d, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
              kMgmtJobTag, L"SuspendSaleManagementJob::handleJob", dbRet, tid, saleId, sellerPcId);
    }
    if (reason) {
        blood::Session::SendFmt(session, "hqqE", 6, tid, saleId, (int)(u16)reason);
        LOGMR(3, 0x4a,
              L"[%s], %s; sent suspend sale failure ack, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X, failReason:%d",
              kMgmtJobTag, L"SuspendSaleManagementJob::ReplyFailure", tid, saleId, sellerPcId, reason);
    } else {
        for (size_t i = 0; i < state->sales.size(); ++i)
            if (state->sales[i].saleId == saleId) { state->sales.erase(state->sales.begin() + i); break; }
        RefreshState();
        blood::Session::SendFmt(session, "hqq", 5, tid, saleId);
        LOGMR(3, 0x8c,
              L"[%s], %s; succeeded to suspend sale by manager, tid:0x%I64X, saleId:0x%I64X, sellerPcId:0x%I64X",
              kMgmtJobTag, L"SuspendSaleManagementJob::handleJob", tid, saleId, sellerPcId);
    }
    LOGM(1, 0x6f, L"[%s], %s; <END PACKET HANDLER>", kMgrTag, L"HandleMarketManagerSuspendSaleReq");
    return true;
}

bool HandleMarketManagerRetrySingleDeliveryFailureReq(blood::Session* session, blood::Packet* packet) {
    LOGM(1, 0x75, L"[%s], %s; <BEGIN PACKET HANDLER>", kMgrTag,
         L"HandleMarketManagerRetrySingleDeliveryFailureReq");
    u16 cmd = 0; u64 tid = 0, deliveryId = 0, saleId = 0, recipientPcId = 0;
    if (blood::Packet_Decompose(packet, "hqqqq", &cmd, &tid, &deliveryId, &saleId,
                                &recipientPcId) == 0) {
        LOGMR(0, 0xb3, L"[%s], %s; failed to decompose packet", kMgmtJobTag,
              L"RetrySingleDeliveryFailureManagementJob::Initialize");
        blood::Session::SendFmt(session, "hqqqqE", 9, tid, deliveryId, saleId, recipientPcId,
                                (int)2);
        LOGM(1, 0x85, L"[%s], %s; <END PACKET HANDLER>", kMgrTag,
             L"HandleMarketManagerRetrySingleDeliveryFailureReq");
        return true;
    }
    LOGMR(1, 0xb6,
         L"[%s], %s; decomposed packet, tid:0x%I64X, deliveryId:0x%I64X, saleId:0x%I64X, recipientPcId:0x%I64X",
         kMgmtJobTag, L"RetrySingleDeliveryFailureManagementJob::Initialize", tid, deliveryId,
         saleId, recipientPcId);
    int reason = 0;
    if (tid < 1 || deliveryId < 1 || recipientPcId < 1) reason = 9;
    DealerState* state = DealerState::Instance();
    bool exists = false;
    for (size_t i = 0; i < state->deliveries.size(); ++i)
        if (state->deliveries[i].deliveryId == deliveryId) { exists = true; break; }
    if (!reason && exists) reason = 10;
    std::vector<SqlValue> p;
    p.push_back(SqlValue::Big(deliveryId));
    p.push_back(SqlValue::Big(saleId));
    p.push_back(SqlValue::Big(recipientPcId));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_ResetDeliveryFailureByManager", p, NULL, &dbRet)) reason = 3;
    std::vector<SqlValue> p2;
    p2.push_back(SqlValue::Big(deliveryId));
    if (!reason && !TryCall(L"usp_LoadRetryReadySingleDelivery", p2, NULL, &dbRet)) reason = 3;
    if (reason) {
        blood::Session::SendFmt(session, "hqqqqE", 9, tid, deliveryId, saleId, recipientPcId,
                                (int)(u16)reason);
        LOGMR(3, 0xce,
              L"[%s], %s; sent retry single delivery failure failure ack, tid:0x%I64X, deliveryId:0x%I64X, saleId:0x%I64X, recipientPcId:0x%I64X, failReason:%d",
              kMgmtJobTag, L"RetrySingleDeliveryFailureManagementJob::ReplyFailure", tid,
              deliveryId, saleId, recipientPcId, reason);
    } else {
        for (size_t i = 0; i < state->deliveries.size(); ++i)
            if (state->deliveries[i].deliveryId == deliveryId) {
                state->deliveries[i].status = 1; break;
            }
        RefreshState();
        blood::Session::SendFmt(session, "hqqqq", 8, tid, deliveryId, saleId, recipientPcId);
        LOGMR(3, 0xc3,
              L"[%s], %s; sent retry single delivery failure success ack, tid:0x%I64X, deliveryId:0x%I64X, saleId:0x%I64X, recipientPcId:0x%I64X",
              kMgmtJobTag, L"RetrySingleDeliveryFailureManagementJob::ReplySuccess", tid,
              deliveryId, saleId, recipientPcId);
    }
    LOGM(1, 0x85, L"[%s], %s; <END PACKET HANDLER>", kMgrTag,
         L"HandleMarketManagerRetrySingleDeliveryFailureReq");
    return true;
}

bool HandleMarketManagerRetryAllDeliveryFailureReq(blood::Session* session, blood::Packet* packet) {
    LOGM(1, 0x8b, L"[%s], %s; <BEGIN PACKET HANDLER>", kMgrTag,
         L"HandleMarketManagerRetryAllDeliveryFailureReq");
    u16 cmd = 0; u64 tid = 0;
    if (blood::Packet_Decompose(packet, "hq", &cmd, &tid) == 0) {
        LOGMR(0, 0x116, L"[%s], %s; failed to decompose packet", kMgmtJobTag,
              L"RetryAllDeliveryFailureManagementJob::Initialize");
        blood::Session::SendFmt(session, "hqE", 12, tid, (int)2);
        LOGM(1, 0x9b, L"[%s], %s; <END PACKET HANDLER>", kMgrTag,
             L"HandleMarketManagerRetryAllDeliveryFailureReq");
        return true;
    }
    LOGMR(1, 0x119, L"[%s], %s; decomposed packet, tid:0x%I64X",
          kMgmtJobTag, L"RetryAllDeliveryFailureManagementJob::Initialize", tid);
    int reason = 0;
    std::vector<SqlValue> none;
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_ResetAllDeliveryFailureByManager", none, NULL, &dbRet)) reason = 3;
    if (!reason && !TryCall(L"usp_LoadRetryReadyDeliveryList", none, NULL, &dbRet)) reason = 3;
    if (reason) {
        blood::Session::SendFmt(session, "hqE", 12, tid, (int)(u16)reason);
        LOGMR(3, 0x131,
              L"[%s], %s; sent retry all delivery failure failure ack, tid:0x%I64X, failReason:%d",
              kMgmtJobTag, L"RetryAllDeliveryFailureManagementJob::ReplyFailure", tid, reason);
    } else {
        for (size_t i = 0; i < DealerState::Instance()->deliveries.size(); ++i)
            DealerState::Instance()->deliveries[i].status = 1;
        RefreshState();
        SendOk(session, 11, tid);
        LOGMR(3, 0x126,
              L"[%s], %s; sent retry all delivery failure success ack, tid:0x%I64X",
              kMgmtJobTag, L"RetryAllDeliveryFailureManagementJob::ReplySuccess", tid);
    }
    LOGM(1, 0x9b, L"[%s], %s; <END PACKET HANDLER>", kMgrTag,
         L"HandleMarketManagerRetryAllDeliveryFailureReq");
    return true;
}

bool HandleMarketManagerUpdateStatusToReportFailureReq(blood::Session* session, blood::Packet* packet) {
    LOGM(1, 0xa1, L"[%s], %s; <BEGIN PACKET HANDLER>", kMgrTag,
         L"HandleMarketManagerUpdateStatusToReportFailureReq");
    u16 cmd = 0; u64 tid = 0, deliveryId = 0, saleId = 0, recipientPcId = 0;
    if (blood::Packet_Decompose(packet, "hqqqq", &cmd, &tid, &deliveryId, &saleId,
                                &recipientPcId) == 0) {
        LOGMR(0, 0x168, L"[%s], %s; failed to decompose packet", kMgmtJobTag,
              L"UpdateStatusToReportFailureManagementJob::Initialize");
        blood::Session::SendFmt(session, "hqqqqE", 15, tid, deliveryId, saleId, recipientPcId,
                                (int)2);
        LOGM(1, 0xb1, L"[%s], %s; <END PACKET HANDLER>", kMgrTag,
             L"HandleMarketManagerUpdateStatusToReportFailureReq");
        return true;
    }
    LOGMR(1, 0x16b,
         L"[%s], %s; decomposed packet, tid:0x%I64X, deliveryId:0x%I64X, saleId:0x%I64X, recipientPcId:0x%I64X",
         kMgmtJobTag, L"UpdateStatusToReportFailureManagementJob::Initialize", tid,
         deliveryId, saleId, recipientPcId);
    int reason = 0;
    if (tid < 1 || deliveryId < 1 || recipientPcId < 1) reason = 11;
    std::vector<SqlValue> p;
    p.push_back(SqlValue::Big(deliveryId));
    int dbRet = 0;
    if (!reason && !TryCall(L"usp_UpdateStatusToReportFailure", p, NULL, &dbRet)) reason = 3;
    if (reason) {
        blood::Session::SendFmt(session, "hqqqqE", 15, tid, deliveryId, saleId, recipientPcId,
                                (int)(u16)reason);
        LOGMR(3, 0x183,
              L"[%s], %s; sent job status update failure ack [report failure status], tid:0x%I64X, deliveryId:0x%I64X, saleId:0x%I64X, recipientPcId:0x%I64X, failReason:%d",
              kMgmtJobTag, L"UpdateStatusToReportFailureManagementJob::ReplyFailure", tid,
              deliveryId, saleId, recipientPcId, reason);
    } else {
        for (size_t i = 0; i < DealerState::Instance()->deliveries.size(); ++i)
            if (DealerState::Instance()->deliveries[i].deliveryId == deliveryId) {
                DealerState::Instance()->deliveries[i].status = 7; break;
            }
        RefreshState();
        blood::Session::SendFmt(session, "hqqqq", 14, tid, deliveryId, saleId, recipientPcId);
        LOGMR(3, 0x178,
              L"[%s], %s; sent job status update success ack [report failure status], tid:0x%I64X, deliveryId:0x%I64X, saleId:0x%I64X, recipientPcId:0x%I64X",
              kMgmtJobTag, L"UpdateStatusToReportFailureManagementJob::ReplySuccess", tid,
              deliveryId, saleId, recipientPcId);
    }
    LOGM(1, 0xb1, L"[%s], %s; <END PACKET HANDLER>", kMgrTag,
         L"HandleMarketManagerUpdateStatusToReportFailureReq");
    return true;
}

} // namespace market
