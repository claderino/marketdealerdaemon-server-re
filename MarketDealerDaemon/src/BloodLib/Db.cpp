// BloodLib - thin ODBC wrapper (original: source\Db.cpp).
//
// The original keeps an array of 40 database pools. A pool owns a critical section and a
// circular free list of DbTransaction objects. Each transaction owns its own SQLHDBC and
// SQLHSTMT: the handles are allocated on first use and survive ReleaseTransaction(), so a
// transaction returning to the free list can be reused without reconnecting. Every call of
// RankingDB follows the Prepare/BindParam/BindCol/Execute/Fetch skeleton documented in Db.h.
#include "Db.h"   // includes BloodLib.h (Winsock2 before windows.h), sql.h and sqlext.h

#pragma comment(lib, "odbc32.lib")
#pragma comment(lib, "odbccp32.lib")

SOURCE_FILE("Db.cpp");

namespace blood {
namespace {

const int kMaxDbId = 40;                        // original: pools 1..0x28

SQLHENV g_env = SQL_NULL_HANDLE;
wchar_t* g_connectionString = NULL;

// Guards pool creation/destruction and the active-transaction side table. Lock order is always
// g_lock -> pool.cs; we never take g_lock while holding a pool critical section.
CRITICAL_SECTION g_lock;
bool g_lockReady = false;

struct FreeNode {
    DbTransaction* tx;
    FreeNode* next;
};

struct DbPool {
    CRITICAL_SECTION cs;
    FreeNode* freeList;
};

DbPool* g_pools[kMaxDbId + 1] = { 0 };

// The frozen DbTransaction header has no dbId member. Remember which pool a checked-out
// transaction came from so ReleaseTransaction() can push it onto the right free list.
struct ActiveNode {
    DbTransaction* tx;
    int dbId;
    ActiveNode* next;
};
ActiveNode* g_active = NULL;

bool Ok(SQLRETURN r) { return r == SQL_SUCCESS || r == SQL_SUCCESS_WITH_INFO; }

void EnsureLock() {
    if (!g_lockReady) {
        InitializeCriticalSectionAndSpinCount(&g_lock, 4000);
        g_lockReady = true;
    }
}

// --------------------------------------------------------------------------------------------
// Diagnostics (original sub_2A30 / sub_32A30): every failed ODBC call logs its SQLGetDiagRecW
// records at level 0, source\Db.cpp line 0xba, as "%s: [%d] %s, %s". The first argument is the
// context (the verbatim ODBC call string, optionally formatted with %d/%p placeholders).
// --------------------------------------------------------------------------------------------
void Diag(SQLSMALLINT handleType, SQLHANDLE handle, const wchar_t* context) {
    SQLWCHAR state[SQL_SQLSTATE_SIZE + 1];
    SQLWCHAR message[SQL_MAX_MESSAGE_LENGTH + 1];
    SQLINTEGER nativeError = 0;
    SQLSMALLINT length = 0;
    state[0] = 0;
    message[0] = 0;
    for (SQLSMALLINT rec = 1; ; ++rec) {
        SQLRETURN r = SQLGetDiagRecW(handleType, handle, rec, state, &nativeError,
                                     message, SQL_MAX_MESSAGE_LENGTH, &length);
        if (!Ok(r)) break;   // SQL_NO_DATA (100) ends the loop; never spin on an invalid handle
        message[SQL_MAX_MESSAGE_LENGTH] = 0;
        LOG(0, 0xba, L"%s: [%d] %s, %s", L"db", L"Db::diag",
            context ? context : L"", (int)nativeError,
            (const wchar_t*)state, (const wchar_t*)message);
    }
}

void DiagFmt(SQLSMALLINT handleType, SQLHANDLE handle, const wchar_t* fmt, ...) {
    wchar_t context[0x400];
    va_list ap;
    va_start(ap, fmt);
    int n = vswprintf_s(context, 0x400, fmt ? fmt : L"", ap);
    va_end(ap);
    if (n < 0) context[0x3ff] = L'\0';
    Diag(handleType, handle, context);
}

DbPool* GetPool(int dbId) {
    // Called with g_lock held.
    DbPool* pool = g_pools[dbId];
    if (!pool) {
        pool = new DbPool;
        InitializeCriticalSectionAndSpinCount(&pool->cs, 4000);
        pool->freeList = NULL;
        g_pools[dbId] = pool;
    }
    return pool;
}

void RememberActive(DbTransaction* tx, int dbId) {
    // Called with g_lock held.
    ActiveNode* node = new ActiveNode;
    node->tx = tx;
    node->dbId = dbId;
    node->next = g_active;
    g_active = node;
}

int ForgetActive(DbTransaction* tx) {
    // Called with g_lock held. Returns 0 when the transaction is not checked out.
    ActiveNode** link = &g_active;
    while (*link) {
        ActiveNode* node = *link;
        if (node->tx == tx) {
            int dbId = node->dbId;
            *link = node->next;
            delete node;
            return dbId;
        }
        link = &node->next;
    }
    return 0;
}

void ResetFlags(DbTransaction* tx) {
    tx->prepared = false;
    tx->colsBound = false;
    tx->paramReset = false;
}

void DropHandles(DbTransaction* tx) {
    if (tx->stmt != SQL_NULL_HANDLE) {
        SQLFreeStmt(tx->stmt, SQL_CLOSE);
        SQLFreeHandle(SQL_HANDLE_STMT, tx->stmt);
        tx->stmt = SQL_NULL_HANDLE;
    }
    if (tx->hdbc != SQL_NULL_HANDLE) {
        SQLDisconnect(tx->hdbc);
        SQLFreeHandle(SQL_HANDLE_DBC, tx->hdbc);
        tx->hdbc = SQL_NULL_HANDLE;
    }
    ResetFlags(tx);
}

bool Connect(DbTransaction* tx) {
    // sql_3120 (DbConnection::connect). The DBC handle and the statement are allocated lazily
    // and kept for the lifetime of the pooled transaction.
    if (tx->hdbc != SQL_NULL_HANDLE) {
        SQLUINTEGER dead = 0;
        SQLINTEGER len = 0;
        SQLRETURN r = SQLGetConnectAttrW(tx->hdbc, 0x4b9 /* SQL_ATTR_CONNECTION_DEAD */,
                                         &dead, sizeof(dead), &len);
        if (Ok(r) && dead == 0 /* SQL_CD_FALSE */) return true;
        DropHandles(tx);   // stale connection: reconnect from scratch
    }
    if (g_env == SQL_NULL_HANDLE) {
        LOG(0, 0x1fc, L"DbConnection::connect(%p), Environment is not initialized",
            L"db", L"DbConnection::connect", (void*)tx);
        return false;
    }
    if (!g_connectionString) return false;

    SQLRETURN r = SQLAllocHandle(SQL_HANDLE_DBC, g_env, &tx->hdbc);
    if (!Ok(r)) {
        DiagFmt(SQL_HANDLE_ENV, g_env, L"SQLAllocHandle(SQL_HANDLE_DBC, %p)", (void*)tx);
        tx->hdbc = SQL_NULL_HANDLE;
        return false;
    }
    r = SQLDriverConnectW(tx->hdbc, NULL, (SQLWCHAR*)g_connectionString, SQL_NTS,
                          NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
    if (!Ok(r)) {
        DiagFmt(SQL_HANDLE_DBC, tx->hdbc, L"SQLDriverConnect()");
        SQLFreeHandle(SQL_HANDLE_DBC, tx->hdbc);
        tx->hdbc = SQL_NULL_HANDLE;
        return false;
    }
    return true;
}

bool InitStatement(DbTransaction* tx) {
    // sql_32C0 (DbConnection::initStatement). Verified in the annotated assembly at RVA 0x3334C:
    // SQLSetStmtAttrW(stmt, 7, (SQLPOINTER)1, 0) and SQLSetStmtAttrW(stmt, 0, (SQLPOINTER)10, 0).
    if (tx->hdbc == SQL_NULL_HANDLE) {
        LOG(0, 0x226, L"DbConnection::initStatement(), Connection is not initialized",
            L"db", L"DbConnection::initStatement");
        return false;
    }
    if (tx->stmt != SQL_NULL_HANDLE) return true;
    SQLRETURN r = SQLAllocHandle(SQL_HANDLE_STMT, tx->hdbc, &tx->stmt);
    if (!Ok(r)) {
        DiagFmt(SQL_HANDLE_DBC, tx->hdbc, L"SQLAllocHandle(SQL_HANDLE_STMT, %p)",
                (void*)tx->hdbc);
        tx->stmt = SQL_NULL_HANDLE;
        return false;
    }
    SQLSetStmtAttrW(tx->stmt, 7, (SQLPOINTER)1, 0);
    SQLSetStmtAttrW(tx->stmt, 0, (SQLPOINTER)10, 0);
    return true;
}

// Returns a checked-out transaction to its pool. Called with g_lock already held; caller
// must also hold pool->cs (or be in a context where no other thread can see the pool).
void PushFree(DbPool* pool, DbTransaction* tx) {
    ResetFlags(tx);
    FreeNode* node = new FreeNode;
    node->tx = tx;
    node->next = pool->freeList;
    pool->freeList = node;
}

} // anonymous namespace

// --------------------------------------------------------------------------------------------
// DbTransaction - original RVAs 0x2D70 / 0x2E20 / 0x2F60 / 0x2FE0 (BindCol was inlined).
// --------------------------------------------------------------------------------------------
bool DbTransaction::Prepare(const wchar_t* sql) {
    if (stmt == SQL_NULL_HANDLE) {
        LOG(0, 0x147, L"DbTransaction::Prepare(), Not initialized",
            L"db", L"DbTransaction::Prepare");
        return false;
    }
    if (prepared) {
        LOG(0, 0x14b, L"DbTransaction::Prepare(), Already called",
            L"db", L"DbTransaction::Prepare");
        return false;
    }
    if (!Ok(SQLPrepareW(stmt, (SQLWCHAR*)sql, SQL_NTS))) {
        DiagFmt(SQL_HANDLE_STMT, stmt, L"SQLPrepare(%s)", sql ? sql : L"");
        return false;
    }
    prepared = true;
    return true;
}

bool DbTransaction::BindParam(int index, int ioType, void* value, int bufferLen, int columnSize,
                              int sqlType, int cType, SQLLEN* indicator) {
    if (stmt == SQL_NULL_HANDLE) {
        LOG(0, 0x175, L"DbTransaction::BindParam(), Not initialized",
            L"db", L"DbTransaction::BindParam");
        return false;
    }
    if (!prepared) {
        LOG(0, 0x179, L"DbTransaction::BindParam(), Not prepared",
            L"db", L"DbTransaction::BindParam");
        return false;
    }
    SQLRETURN r = SQLBindParameter(stmt, (SQLUSMALLINT)index, (SQLSMALLINT)ioType,
                                   (SQLSMALLINT)cType, (SQLSMALLINT)sqlType,
                                   (SQLULEN)columnSize, 0 /* decimal digits */,
                                   value, (SQLLEN)bufferLen, indicator);
    if (!Ok(r)) {
        DiagFmt(SQL_HANDLE_STMT, stmt,
                L"SQLBindParameter(%d, %d, %d, %d, %d, %d, %p, %d, %p)",
                index, ioType, cType, sqlType, columnSize, 0, value, bufferLen, indicator);
        return false;
    }
    paramReset = true;
    return true;
}

bool DbTransaction::BindCol(int column, int cType, void* buffer, int bufferLen, SQLLEN* indicator) {
    if (stmt == SQL_NULL_HANDLE) {
        LOG(0, 0x11e, L"DbTransaction::BindCol(), Not initialized",
            L"db", L"DbTransaction::BindCol");
        return false;
    }
    SQLRETURN r = SQLBindCol(stmt, (SQLUSMALLINT)column, (SQLSMALLINT)cType, buffer,
                             (SQLLEN)bufferLen, indicator);
    if (!Ok(r)) {
        DiagFmt(SQL_HANDLE_STMT, stmt, L"SQLBindCol(%d, %d, %d, %p, %p)",
                column, cType, bufferLen, buffer, indicator);
        return false;
    }
    colsBound = true;
    return true;
}

bool DbTransaction::Execute() {
    if (stmt == SQL_NULL_HANDLE || !prepared) {
        LOG(0, 0x19f, L"DbTransaction::Execute(), Not initialized",
            L"db", L"DbTransaction::Execute");
        return false;
    }
    if (!Ok(SQLExecute(stmt))) {
        DiagFmt(SQL_HANDLE_STMT, stmt, L"SQLExecute()");
        return false;
    }
    return true;
}

int DbTransaction::Fetch() {
    if (stmt == SQL_NULL_HANDLE) {
        LOG(0, 0x1b1, L"DbTransaction::Fetch(), Not initialized",
            L"db", L"DbTransaction::Fetch");
        return -1;
    }
    SQLRETURN r = SQLFetch(stmt);
    if (r == SQL_SUCCESS || r == SQL_SUCCESS_WITH_INFO) return 1;
    if (r == SQL_NO_DATA) return 0;
    DiagFmt(SQL_HANDLE_STMT, stmt, L"SQLFetch()");
    return -1;
}

// --------------------------------------------------------------------------------------------
// Db namespace - environment, pools, timestamp conversion.
// --------------------------------------------------------------------------------------------
namespace Db {

bool Init(const wchar_t* connectionString) {
    EnsureLock();
    if (g_env == SQL_NULL_HANDLE) {
        SQLRETURN r = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &g_env);
        if (!Ok(r)) {
            LOG(0, 0xcf, L"SQLAllocHandle(SQL_HANDLE_ENV)", L"db", L"Db::Init");
            g_env = SQL_NULL_HANDLE;
            return false;
        }
        r = SQLSetEnvAttr(g_env, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
        if (!Ok(r)) {
            DiagFmt(SQL_HANDLE_ENV, g_env, L"SQLSetEnvAttr(SQL_ATTR_ODBC_VERSION, %d)",
                    (int)SQL_OV_ODBC3);
            SQLFreeHandle(SQL_HANDLE_ENV, g_env);
            g_env = SQL_NULL_HANDLE;
            return false;
        }
    }

    free(g_connectionString);
    g_connectionString = NULL;
    if (connectionString) {
        size_t chars = wcslen(connectionString) + 1;
        g_connectionString = (wchar_t*)malloc(chars * sizeof(wchar_t));
        if (g_connectionString) wcscpy_s(g_connectionString, chars, connectionString);
    }
    return true;
}

void CloseAll(unsigned dbId) {
    EnsureLock();
    EnterCriticalSection(&g_lock);
    unsigned first = (dbId == 0) ? 1 : dbId;
    unsigned last = (dbId == 0) ? kMaxDbId : dbId;
    for (unsigned i = first; i <= last && i <= (unsigned)kMaxDbId; ++i) {
        DbPool* pool = g_pools[i];
        if (!pool) continue;
        g_pools[i] = NULL;   // no new AcquireTransaction() can enter this pool now
        EnterCriticalSection(&pool->cs);
        FreeNode* node = pool->freeList;
        pool->freeList = NULL;
        LeaveCriticalSection(&pool->cs);
        while (node) {
            FreeNode* next = node->next;
            DropHandles(node->tx);
            delete node->tx;
            delete node;
            node = next;
        }
        DeleteCriticalSection(&pool->cs);
        delete pool;
    }
    LeaveCriticalSection(&g_lock);

    // closeAll(0) also releases the ODBC environment (original sub_326B0).
    if (dbId == 0 && g_env != SQL_NULL_HANDLE) {
        SQLFreeHandle(SQL_HANDLE_ENV, g_env);
        g_env = SQL_NULL_HANDLE;
    }
}

DbTransaction* AcquireTransaction(int dbId) {
    if (dbId < 1 || dbId > kMaxDbId) {
        LOG(0, 0x55, L"Invalid DB ID, %d, %p", L"db", L"Db::AcquireTransaction",
            dbId, NULL);
        return NULL;
    }
    EnsureLock();
    EnterCriticalSection(&g_lock);
    DbPool* pool = GetPool(dbId);
    EnterCriticalSection(&pool->cs);
    DbTransaction* tx = NULL;
    if (pool->freeList) {
        FreeNode* node = pool->freeList;
        pool->freeList = node->next;
        tx = node->tx;
        delete node;
    } else {
        tx = new DbTransaction;
    }
    RememberActive(tx, dbId);
    LeaveCriticalSection(&pool->cs);
    LeaveCriticalSection(&g_lock);

    bool connected = Connect(tx) && InitStatement(tx);
    if (!connected) {
        EnterCriticalSection(&g_lock);
        ForgetActive(tx);
        EnterCriticalSection(&pool->cs);
        DropHandles(tx);
        PushFree(pool, tx);   // original releases even a failed transaction back to the pool
        LeaveCriticalSection(&pool->cs);
        LeaveCriticalSection(&g_lock);
        return NULL;
    }
    return tx;
}

void ReleaseTransaction(DbTransaction* tx) {
    if (!tx) return;
    if (!g_lockReady) { delete tx; return; }
    EnterCriticalSection(&g_lock);
    int dbId = ForgetActive(tx);
    DbPool* pool = (dbId >= 1 && dbId <= kMaxDbId) ? g_pools[dbId] : NULL;
    if (tx->stmt != SQL_NULL_HANDLE) {
        SQLFreeStmt(tx->stmt, SQL_CLOSE);                       // 0
        if (tx->colsBound) SQLFreeStmt(tx->stmt, SQL_UNBIND);    // 2
        if (tx->paramReset) SQLFreeStmt(tx->stmt, SQL_RESET_PARAMS); // 3
    }
    if (pool) {
        EnterCriticalSection(&pool->cs);
        PushFree(pool, tx);
        LeaveCriticalSection(&pool->cs);
    } else {
        DropHandles(tx);
        delete tx;
    }
    LeaveCriticalSection(&g_lock);
}

time_t TimestampToTime(const SQL_TIMESTAMP_STRUCT& ts) {
    struct tm local;
    memset(&local, 0, sizeof(local));
    local.tm_year = (int)ts.year - 1900;
    local.tm_mon = (int)ts.month - 1;
    local.tm_mday = (int)ts.day;
    local.tm_hour = (int)ts.hour;
    local.tm_min = (int)ts.minute;
    local.tm_sec = (int)ts.second;
    local.tm_isdst = 0;   // matches the original's zeroed tm
    return (time_t)_mktime64(&local);
}

void TimeToTimestamp(time_t t, SQL_TIMESTAMP_STRUCT* ts) {
    if (!ts) return;
    memset(ts, 0, sizeof(*ts));
    __time64_t when = (__time64_t)t;
    struct tm local;
    memset(&local, 0, sizeof(local));
    if (_localtime64_s(&local, &when) != 0) return;
    ts->year = (SQLSMALLINT)(local.tm_year + 1900);
    ts->month = (SQLUSMALLINT)(local.tm_mon + 1);
    ts->day = (SQLUSMALLINT)local.tm_mday;
    ts->hour = (SQLUSMALLINT)local.tm_hour;
    ts->minute = (SQLUSMALLINT)local.tm_min;
    ts->second = (SQLUSMALLINT)local.tm_sec;
    ts->fraction = 0;
}

const wchar_t* ConnectionString() {
    return g_connectionString ? g_connectionString : L"";
}

} // namespace Db
} // namespace blood
