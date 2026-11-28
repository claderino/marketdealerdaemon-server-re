// Shared dealer state, startup DB loader and the small local configuration helpers used by
// DataManagers.cpp / Timers.cpp.  The shared headers are intentionally left untouched.
#include "DealerState.h"
#include "../BloodLib/Daemon.h"

#include <cwctype>
#include <fstream>
#include <io.h>
#include <iterator>
#include <map>
#include <string>
#include <utility>

// The loader logs come from MarketDealerDaemon.cpp in the original daemon.
SOURCE_FILE("MarketDealerDaemon.cpp");

namespace market {

// ---------------------------------------------------------------------------------------------
// Local helpers (declared locally in the other two translation units; no shared header changed).
// ---------------------------------------------------------------------------------------------
bool DealerConfigValue(const wchar_t* name, std::wstring* out);
bool DealerDataPath(std::wstring* out);
int  DealerConfigInt(const wchar_t* name, int defaultValue);
bool LoadAllDataFromDB();

namespace {

// The shared DealerState header has no index members, so the derived indexes live here next to
// the singleton.  Index() rebuilds them whenever the vectors are replaced by the DB loaders.
typedef std::map<u64, const MarketDB::SaleRow*> SaleIndex;
typedef std::map<std::pair<u64, u64>, const MarketDB::BidRow*> BidIndex;

SaleIndex& SaleById() { static SaleIndex m; return m; }
BidIndex& BidByKey() { static BidIndex m; return m; }

bool EqualsNoCase(const std::wstring& a, const wchar_t* b) {
    return _wcsicmp(a.c_str(), b) == 0;
}

size_t FindNoCase(const std::wstring& haystack, const wchar_t* needle, size_t from) {
    size_t n = wcslen(needle);
    if (n == 0) return from;
    for (size_t i = from; i + n <= haystack.size(); ++i) {
        bool same = true;
        for (size_t j = 0; j < n; ++j) {
            if (towlower(haystack[i + j]) != towlower(needle[j])) { same = false; break; }
        }
        if (same) return i;
    }
    return std::wstring::npos;
}

// Extract attribute="value" (or attribute='value') from a single XML tag.
bool FindAttr(const std::wstring& tag, const wchar_t* attr, std::wstring* value) {
    size_t n = wcslen(attr);
    size_t pos = 0;
    while (true) {
        size_t p = FindNoCase(tag, attr, pos);
        if (p == std::wstring::npos) return false;
        bool leftOk = (p == 0) || iswspace(tag[p - 1]) || tag[p - 1] == L'<';
        size_t e = p + n;
        bool rightOk = (e >= tag.size()) || iswspace(tag[e]) || tag[e] == L'=';
        if (leftOk && rightOk) {
            size_t q = e;
            while (q < tag.size() && iswspace(tag[q])) ++q;
            if (q < tag.size() && tag[q] == L'=') {
                ++q;
                while (q < tag.size() && iswspace(tag[q])) ++q;
                if (q < tag.size() && (tag[q] == L'\'' || tag[q] == L'"')) {
                    wchar_t quote = tag[q++];
                    size_t end = tag.find(quote, q);
                    if (end == std::wstring::npos) return false;
                    *value = tag.substr(q, end - q);
                    return true;
                }
            }
        }
        pos = p + 1;
    }
}

bool ReadTextFile(const wchar_t* path, std::wstring* text) {
    if (!path || !text) return false;
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    // The data/config files are ASCII-compatible UTF-8; byte -> wchar_t is sufficient for the
    // option and record names used here.
    text->assign(bytes.begin(), bytes.end());
    return true;
}

bool IsXmlPath(const std::wstring& path) {
    return path.size() >= 4 && _wcsicmp(path.c_str() + path.size() - 4, L".xml") == 0;
}

bool FileExists(const std::wstring& path) {
    return !path.empty() && _waccess(path.c_str(), 0) == 0;
}

std::wstring ConfigFilePath() {
    std::wstring dir;
    blood::Daemon* daemon = blood::Daemon::Instance();
    if (daemon && daemon->ConfigPath()) dir = daemon->ConfigPath();

    const wchar_t* names[] = { L"market_dealerd.config.xml", L"market_readerd.config.xml" };
    if (!dir.empty() && IsXmlPath(dir) && FileExists(dir)) return dir;
    for (int i = 0; i < 2; ++i) {
        std::wstring full = dir.empty() ? names[i] : dir + L"\\" + names[i];
        if (FileExists(full)) return full;
        std::wstring local = std::wstring(L".\\") + names[i];
        if (FileExists(local)) return local;
    }
    return std::wstring();
}

void EnsureTrailingSlash(std::wstring* path) {
    if (path->empty()) return;
    wchar_t last = path->back();
    if (last != L'\\' && last != L'/') path->push_back(L'\\');
}

} // namespace

DealerState* DealerState::Instance() {
    static DealerState state;
    return &state;
}

void DealerState::Index() {
    SaleById().clear();
    BidByKey().clear();
    deliveryByTid.clear();

    for (size_t i = 0; i < sales.size(); ++i) SaleById()[sales[i].saleId] = &sales[i];
    for (size_t i = 0; i < bids.size(); ++i)
        BidByKey()[std::make_pair(bids[i].saleId, bids[i].bidId)] = &bids[i];
    // The original keyed the reply lookup by the low 32 bits of the pawn/service id (its "tid").
    for (size_t i = 0; i < deliveries.size(); ++i)
        deliveryByTid[(u32)(deliveries[i].serviceId & 0xffffffffULL)] = deliveries[i].serviceId;
}

const MarketDB::SaleRow* DealerState::FindSale(u64 saleId) const {
    if (SaleById().empty() && !sales.empty()) const_cast<DealerState*>(this)->Index();
    SaleIndex::const_iterator it = SaleById().find(saleId);
    return it == SaleById().end() ? NULL : it->second;
}

const MarketDB::BidRow* DealerState::FindBid(u64 saleId, u64 bidId) const {
    if (BidByKey().empty() && !bids.empty()) const_cast<DealerState*>(this)->Index();
    BidIndex::const_iterator it = BidByKey().find(std::make_pair(saleId, bidId));
    return it == BidByKey().end() ? NULL : it->second;
}

// ---------------------------------------------------------------------------------------------
// Local configuration access.  The shared DaemonConfig is the reader daemon's 15-option layout
// and does not expose data-path / timeout-check-interval / delivery-check-interval, so the dealer
// options are read straight from market_dealerd.config.xml here.
// ---------------------------------------------------------------------------------------------
bool DealerConfigValue(const wchar_t* name, std::wstring* out) {
    if (!name || !out) return false;
    std::wstring path = ConfigFilePath();
    std::wstring text;
    if (path.empty() || !ReadTextFile(path.c_str(), &text)) return false;

    // Drop XML comments so a commented-out option cannot win.
    while (true) {
        size_t begin = text.find(L"<!--");
        if (begin == std::wstring::npos) break;
        size_t end = text.find(L"-->", begin + 4);
        if (end == std::wstring::npos) { text.erase(begin); break; }
        text.erase(begin, end + 3 - begin);
    }

    size_t pos = 0;
    while (true) {
        size_t start = FindNoCase(text, L"<option", pos);
        if (start == std::wstring::npos) return false;
        size_t end = text.find(L'>', start);
        if (end == std::wstring::npos) return false;
        std::wstring tag = text.substr(start, end - start + 1);
        std::wstring tagName, tagValue;
        if (FindAttr(tag, L"name", &tagName) && FindAttr(tag, L"value", &tagValue) &&
            EqualsNoCase(tagName, name)) {
            *out = tagValue;
            return true;
        }
        pos = end + 1;
    }
}

int DealerConfigInt(const wchar_t* name, int defaultValue) {
    std::wstring value;
    if (!DealerConfigValue(name, &value) || value.empty()) return defaultValue;
    int result = _wtoi(value.c_str());
    return result > 0 ? result : defaultValue;
}

bool DealerDataPath(std::wstring* out) {
    if (!out) return false;
    std::wstring path;
    if (DealerConfigValue(L"data-path", &path) && !path.empty()) {
        EnsureTrailingSlash(&path);
        *out = path;
        return true;
    }

    blood::Daemon* daemon = blood::Daemon::Instance();
    blood::DaemonConfig* cfg = daemon ? daemon->GetConfig() : NULL;
    if (cfg && cfg->DataPath() && cfg->DataPath()[0]) {
        path = cfg->DataPath();
        EnsureTrailingSlash(&path);
        *out = path;
        return true;
    }
    if (cfg && cfg->RootPath() && cfg->RootPath()[0]) {
        path = cfg->RootPath();
        EnsureTrailingSlash(&path);
        path += L"data\\";
        *out = path;
        return true;
    }
    // No configuration loaded: the data files are copied next to the executable.
    *out = L".\\data\\";
    return true;
}

u64 SecondsUntil(time_t expiration) {
    time_t now = time(NULL);
    if (expiration <= now) return 0;
    return (u64)(expiration - now);
}

// ---------------------------------------------------------------------------------------------
// MarketDealerDaemon::loadAllDataFromDB (original lines 366-418).
// ---------------------------------------------------------------------------------------------
bool LoadAllDataFromDB() {
    const wchar_t* const kTag = L"market dealerd";
    const wchar_t* const kFunc = L"MarketDealerDaemon::loadAllDataFromDB";
    time_t started = time(NULL);
    DealerState* state = DealerState::Instance();
    int count = 0;

    if (!MarketDB::ResetUncompletedDeliveryStatus(&count)) {
        LOG(0, 366, L"[%s], %s; failed to reset uncompleted delivery status, dbRetValue:%d",
            kTag, kFunc, 1);
        return false;
    }
    LOG(1, 369, L"[%s], %s; finished to reset uncompleted delivery status, resetCount:%d",
        kTag, kFunc, count);

    state->sales.clear();
    if (!MarketDB::LoadSaleList(&state->sales)) {
        LOG(0, 377, L"[%s], %s; failed to load sale list, dbRetValue:%d", kTag, kFunc, 1);
        return false;
    }
    LOG(1, 380, L"[%s], %s; finished to load sale list, sale-count:%d",
        kTag, kFunc, (int)state->sales.size());

    state->bids.clear();
    if (!MarketDB::LoadBidList(&state->bids)) {
        LOG(0, 388, L"[%s], %s; failed to load bid list, dbRetValue:%d", kTag, kFunc, 1);
        return false;
    }
    LOG(1, 391, L"[%s], %s; finished to load bid list", kTag, kFunc);

    state->purchases.clear();
    if (!MarketDB::LoadPurchaseList(&state->purchases)) {
        LOG(0, 399, L"[%s], %s; failed to load purchase list, dbRetValue:%d", kTag, kFunc, 1);
        return false;
    }
    LOG(1, 402, L"[%s], %s; finished to load purchase list", kTag, kFunc);

    state->deliveries.clear();
    if (!MarketDB::LoadDeliveryList(&state->deliveries)) {
        LOG(0, 410, L"[%s], %s; failed to load delivery list, dbRetValue:%d", kTag, kFunc, 1);
        return false;
    }
    LOG(1, 413, L"[%s], %s; finished to load delivery list, delivery-count:%d",
        kTag, kFunc, (int)state->deliveries.size());

    state->Index();
    LOG(3, 418, L"[%s], %s; database loading time:%I64dsec",
        kTag, kFunc, (i64)(time(NULL) - started));
    return true;
}

} // namespace market
