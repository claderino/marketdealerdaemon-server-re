// BloodLib - the configuration definitions of market_dealerd (original: the XmlConfigDef table
// next to DaemonConfig.cpp, recovered from MarketDealerDaemon 0.0.210.358).
// 5 group headers (offset -1) + 18 options; the packed config prefix is 0x58 bytes.
// Field order is the original XmlConfigDef binary layout.  Types: 1 = int32,
// 7 = path string, 8 = file path string.  Flags: 1 = required.
#include "BloodLib.h"
#include "Daemon.h"
#include <stddef.h>

SOURCE_FILE("ConfigOptions.cpp");

namespace blood {

static_assert(offsetof(XmlConfigDef, offset) == 0x00, "XmlConfigDef ABI");
static_assert(offsetof(XmlConfigDef, name) == 0x08, "XmlConfigDef ABI");
static_assert(offsetof(XmlConfigDef, type) == 0x10, "XmlConfigDef ABI");
static_assert(offsetof(XmlConfigDef, flags) == 0x14, "XmlConfigDef ABI");
static_assert(offsetof(XmlConfigDef, defaultValue) == 0x18, "XmlConfigDef ABI");
static_assert(offsetof(XmlConfigDef, description) == 0x20, "XmlConfigDef ABI");
static_assert(sizeof(XmlConfigDef) == 0x28, "XmlConfigDef ABI");

const XmlConfigDef kDaemonConfigDefs[23] = {
    { -1, L"", 0, 0, NULL, L"path" },
    {  0x00, L"root-path", 7, 1, NULL, L"full root path" },
    {  0x08, L"log-path", 7, 1, NULL, L"full log path" },
    {  0x10, L"data-path", 7, 1, NULL, L"full data path" },
    { -1, L"", 0, 0, NULL, L"certification" },
    {  0x18, L"cert-file", 6, 1, NULL, L"certification file path" },
    { -1, L"", 0, 0, NULL, L"system configuration" },
    {  0x20, L"worker-thread", 1, 0, NULL, L"0 is system recommend" },
    {  0x24, L"max-agent-session-count", 1, 0, NULL, L"0 is default" },
    {  0x28, L"dump-type", 1, 0, L"2", L"0: no dump, 1: minimal dump(default), 2: full dump" },
    {  0x2c, L"timeout-check-interval", 1, 0, L"20", L"timeout check interval(sec). default = 20" },
    {  0x30, L"delivery-check-interval", 1, 0, L"60", L"delivery check interval(sec). default = 60" },
    { -1, L"", 0, 0, NULL, L"network configuration" },
    {  0x34, L"agent-listen-port", 1, 0, L"20300", L"agent listen port" },
    {  0x38, L"manager-listen-port", 1, 0, L"30300", L"manager listen port" },
    { -1, L"", 0, 0, NULL, L"economy service configuration" },
    {  0x3c, L"service-world-id", 1, 1, L"10030", L"service world id" },
    {  0x40, L"rule-reset-time", 1, 0, L"6", L"rule reset time (hour)" },
    {  0x44, L"concurrent-sale-count", 1, 0, L"10", L"concurrent sale count. (0 is no limit)" },
    {  0x48, L"accumulated-sale-count", 1, 0, L"100", L"accumulated sale count. (0 is no limit)" },
    {  0x4c, L"concurrent-bid-count", 1, 0, L"10", L"concurrent bid count. (0 is no limit)" },
    {  0x50, L"bid-price-unit-ratio", 1, 0, L"10", L"bid price unit ratio (percent)" },
    {  0x54, L"search-page-size", 1, 0, L"10", L"search page size" },
};

} // namespace blood
