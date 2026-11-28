// BloodLib - ODBC access to SQL Server (original: source\Db.cpp).
//
// Every stored-procedure call of the daemon follows the same skeleton:
//
//     DbTransaction* tx = Db::AcquireTransaction(dbId);            // NULL -> "failed to acquire transaction"
//     if (!tx->Prepare(L"{?=call dbo.usp_...(?, ...)}")) ...
//     tx->BindParam(1, SQL_PARAM_OUTPUT, &ret, 0, 0, SQL_INTEGER, SQL_C_SLONG, &ind);    // ?=1 return value
//     tx->BindParam(2, SQL_PARAM_INPUT, &value, sizeof(value), colSize, sqlType, cType, &ind);
//     tx->BindCol(1, SQL_C_SLONG, &column, sizeof(column), &ind);
//     tx->Execute();
//     while (tx->Fetch() == 1) { ... }                              // 1 = row, 0 = no data, -1 = error
//     Db::ReleaseTransaction(tx);
//
// The connection string comes from the "cert-file" option (plain text) and is passed to
// SQLDriverConnectW. All errors are logged by the wrapper with "%s: [%d] %s, %s".
#pragma once
#include <time.h>

#include "BloodLib.h"     // first: defines WIN32_LEAN_AND_MEAN and includes Winsock2 before <windows.h>

#include <sql.h>
#include <sqlext.h>

namespace blood {

class DbTransaction {
public:
    DbTransaction() : stmt(NULL), hdbc(NULL), prepared(false), colsBound(false), paramReset(false) {}

    bool Prepare(const wchar_t* sql);     // sub_2D70: SQLPrepareW(stmt, sql, SQL_NTS)
    // sub_2E20: SQLBindParameter(stmt, index, ioType, cType, sqlType, columnSize, 0, value, bufferLen, indicator)
    bool BindParam(int index, int ioType, void* value, int bufferLen, int columnSize, int sqlType, int cType,
                   SQLLEN* indicator);
    bool BindCol(int column, int cType, void* buffer, int bufferLen, SQLLEN* indicator);
    bool Execute();                       // sub_2F60: SQLExecute
    int Fetch();                          // sub_2FE0: 1 = row, 0 = SQL_NO_DATA, -1 = error

    SQLHSTMT stmt;
    SQLHDBC hdbc;
    bool prepared;
    bool colsBound;
    bool paramReset;

private:
    DbTransaction(const DbTransaction&);
    DbTransaction& operator=(const DbTransaction&);
};

namespace Db {
// Allocates the ODBC environment (ODBC 3) and stores the connection string. (DbEnv::init / open)
bool Init(const wchar_t* connectionString);
// Closes every pooled connection. dbId 0 = all.
void CloseAll(unsigned dbId = 0);
// sub_27B0: a transaction with a connected statement handle, or NULL (invalid id / connect failed).
DbTransaction* AcquireTransaction(int dbId);
// sub_28D0: closes/unbinds the statement and returns the transaction to the pool.
void ReleaseTransaction(DbTransaction* tx);
// sub_29A0: SQL_TIMESTAMP_STRUCT -> local time (__time64), or -1.
time_t TimestampToTime(const SQL_TIMESTAMP_STRUCT& ts);
// Fills `ts` from a local __time64 (the inverse used to bind timestamp parameters).
void TimeToTimestamp(time_t t, SQL_TIMESTAMP_STRUCT* ts);
// The connection string given to Init().
const wchar_t* ConnectionString();
} // namespace Db

} // namespace blood
