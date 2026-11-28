// TaxRateDataManager - the two market income-tax XML tables.
// Original source file name, line numbers, tags and function names are preserved in the logs.
#include "DealerState.h"
#include "../BloodLib/Daemon.h"

#include <cwctype>
#include <fstream>
#include <io.h>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

SOURCE_FILE("TaxRateDataManager.cpp");

namespace market {

// Implemented locally in DealerState.cpp (the shared headers are not modified).
bool DealerDataPath(std::wstring* out);

namespace {

const wchar_t* const kTag = L"tax rate data manager";
const wchar_t* const kFuncInit = L"TaxRateDataManager::initDataManager";
const wchar_t* const kFuncSet = L"TaxRateDataManager::SetTaxRateTable";
const wchar_t* const kFuncSale = L"TaxRateDataManager::setSaleIncomeTaxRateTable";
const wchar_t* const kFuncGross = L"TaxRateDataManager::setGrossIncomeTaxRateTable";

size_t FindNoCase(const std::wstring& text, const wchar_t* needle, size_t from) {
    size_t n = wcslen(needle);
    if (n == 0) return from;
    for (size_t i = from; i + n <= text.size(); ++i) {
        bool same = true;
        for (size_t j = 0; j < n; ++j) {
            if (towlower(text[i + j]) != towlower(needle[j])) { same = false; break; }
        }
        if (same) return i;
    }
    return std::wstring::npos;
}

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
    text->assign(bytes.begin(), bytes.end());
    return true;
}

// Parse one tax-rate XML document, log each record with the ORIGINAL line/format and push the
// table into MarketDB.  `gross` selects the gross-income variants of the original messages.
bool LoadTaxRateFile(const wchar_t* path, bool gross) {
    int debugLine  = gross ? 253 : 184;
    int okLine     = gross ? 264 : 195;
    int failLine   = gross ? 260 : 191;
    int rootLine   = gross ? 209 : 140;
    int unknownLine= gross ? 223 : 154;
    int tooManyLine= gross ? 229 : 160;
    int attrLine   = gross ? 237 : 168;
    int emptyLine  = gross ? 241 : 172;
    int valueLine  = gross ? 247 : 178;
    const wchar_t* func = gross ? kFuncGross : kFuncSale;
    const wchar_t* kind = gross ? L"gross" : L"sale";

    std::wstring text;
    if (!ReadTextFile(path, &text) || text.empty()) {
        LOG(0, gross ? 105 : 92,
            L"[%s], %s; failed to read %s income tax rate data file, filePath:%s",
            kTag, kFuncSet, kind, path);
        return false;
    }
    if (FindNoCase(text, L"<table", 0) == std::wstring::npos) {
        LOG(0, rootLine, L"[%s], %s; root element is nothing", kTag, func);
        return false;
    }

    std::vector<std::pair<i64, i32> > table;
    size_t pos = 0;
    while (true) {
        size_t start = FindNoCase(text, L"<record", pos);
        if (start == std::wstring::npos) break;
        size_t end = text.find(L'>', start);
        if (end == std::wstring::npos) break;
        std::wstring tag = text.substr(start, end - start + 1);

        std::wstring intervalStr, taxRateStr;
        if (!FindAttr(tag, L"interval", &intervalStr) || !FindAttr(tag, L"tax-rate", &taxRateStr)) {
            LOG(0, attrLine,
                L"[%s], %s; invalid attribute; attribute string is null, intervalStr:%s, taxRateStr:%s, line:%d",
                kTag, func, intervalStr.empty() ? L"(null)" : intervalStr.c_str(),
                taxRateStr.empty() ? L"(null)" : taxRateStr.c_str(), 0);
            return false;
        }
        if (intervalStr.empty() || taxRateStr.empty()) {
            LOG(0, emptyLine,
                L"[%s], %s; invalid attribute; string length is zero, intervalStr:%s, taxRateStr:%s, line:%d",
                kTag, func, intervalStr.c_str(), taxRateStr.c_str(), 0);
            return false;
        }
        if (table.size() >= 10) {
            LOG(0, tooManyLine,
                L"[%s], %s; too many tax rate interval data, currentCount:%d, maxCount:%d",
                kTag, func, (int)table.size(), 10);
            return false;
        }

        wchar_t* endPtr = NULL;
        i64 interval = _wcstoi64(intervalStr.c_str(), &endPtr, 10);
        if (endPtr && *endPtr != L'\0') interval = -1;
        i32 taxRate = _wtoi(taxRateStr.c_str());
        if (interval < 0 || taxRate < 0) {
            LOG(0, valueLine,
                L"[%s], %s; invalid tax rate data, interval:%I64d, taxRate:%d, line:%d",
                kTag, func, interval, taxRate, 0);
            return false;
        }

        int dataCount = (int)table.size() + 1;
        if (gross) {
            LOG(1, 253, L"[%s], %s; loaded gross income tax rate data, interval:%I64d, taxRate:%d, dataCount:%d",
                kTag, func, interval, taxRate, dataCount);
        } else {
            LOG(1, 184, L"[%s], %s; loaded sale income tax rate data, interval:%I64d, taxRate:%d, dataCount:%d",
                kTag, func, interval, taxRate, dataCount);
        }
        table.push_back(std::make_pair(interval, taxRate));
        pos = end + 1;
    }

    if (!MarketDB::SetTaxRateTable(gross, table)) {
        LOG(0, failLine, L"[%s], %s; failed to set %s income tax rate table, dbRetValue:%d",
            kTag, func, kind, 1);
        return false;
    }
    if (gross) {
        LOG(1, 264, L"[%s], %s; succeeded to set gross income tax rate table", kTag, func);
    } else {
        LOG(1, 195, L"[%s], %s; succeeded to set sale income tax rate table", kTag, func);
    }

    DealerState* state = DealerState::Instance();
    if (gross) {
        state->grossTaxTable = table;
        ++state->taxTableVersionGross;
    } else {
        state->saleTaxTable = table;
        ++state->taxTableVersionSale;
    }
    (void)unknownLine; // the file only contains <record> children in the original data set
    return true;
}

} // namespace

bool TaxRateDataInit() {
    std::wstring dir;
    if (!DealerDataPath(&dir) || dir.empty()) {
        LOG(0, 38, L"[%s], %s; failed to make sale income tax rate data file path",
            kTag, kFuncInit);
        return false;
    }
    std::wstring salePath = dir + L"MarketSaleIncomeTaxRateData.xml";
    std::wstring grossPath = dir + L"MarketGrossIncomeTaxRateData.xml";

    if (_waccess(salePath.c_str(), 0) != 0) {
        LOG(0, 47, L"[%s], %s; there is no sale income tax rate data file, filePath:%s",
            kTag, kFuncInit, salePath.c_str());
        return false;
    }
    if (_waccess(grossPath.c_str(), 0) != 0) {
        LOG(0, 51, L"[%s], %s; there is no gross income tax rate data file, filePath:%s",
            kTag, kFuncInit, grossPath.c_str());
        return false;
    }

    if (!LoadTaxRateFile(salePath.c_str(), false)) return false;
    LOG(3, 100, L"[%s], %s; succeeded to set sale income tax rate table, filePath:%s",
        kTag, kFuncSet, salePath.c_str());

    if (!LoadTaxRateFile(grossPath.c_str(), true)) return false;
    LOG(3, 113, L"[%s], %s; succeeded to set gross income tax rate table, filePath:%s",
        kTag, kFuncSet, grossPath.c_str());
    return true;
}

bool TaxRateDataShutdown() {
    DealerState* state = DealerState::Instance();
    state->saleTaxTable.clear();
    state->grossTaxTable.clear();
    state->taxTableVersionSale = 0;
    state->taxTableVersionGross = 0;
    return true;
}

} // namespace market
