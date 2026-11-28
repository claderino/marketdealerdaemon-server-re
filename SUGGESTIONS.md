# SUGGESTIONS — reverse-engineering NCSoft server daemons (lessons from `marketdealer/`)

Reusable alongside `C:\serverside_re\SUGGESTIONS.md`, `marketreader/SUGGESTIONS.md` and
`marketreaderagent/SUGGESTIONS.md`. Everything below was proven on `MarketDealerDaemon.exe`
0.0.210.358.

## Safety

- `D:\service\` is read-only. Take read-only memory snapshots (`VirtualQueryEx` + `ReadProcessMemory`)
  of the already running production process; never stop it, never write its files.
- Never bind production ports 20300/30300. Test daemons used 21300/31300 (original) and
  21340/31340 (reconstruction), with an isolated `MarketDB_DEALER_RE` restored from a backup copy.
- The cert-file must be a raw ODBC connection string with **no comments**, e.g.
  `DRIVER={ODBC Driver 17 for SQL Server};SERVER=localhost\SQLEXPRESS;DATABASE=<test copy>;Trusted_Connection=yes;`.
  Never print the production cert (it contains `UID=sa;PWD=...`).
- Kill only test daemons started from `tests\*`; the production PID stays running.

## RE workflow that worked

1. The exe is packed (`.text` raw size 0, payload in `.bns0/.bns1`). Dump the *running* process with
   `analysis/dump_process.py`, then rebuild a loadable PE with `analysis/rebuild_pe.py`. For this
   daemon the app image is at base+0x1000..0x528C2, IAT at RVA 0x397000..0x397750 and
   mainCRTStartup at RVA 0x51F70 (found via the `__set_app_type` call).
2. Ghidra headless (`analysis/run_ghidra.ps1`) with the recovered `functions.tsv` names produced
   50 decompiled modules. `analysis/analyze.py` + `showfn.py` supplied strings/xrefs.
3. Capture stored procedures read-only via PowerShell `System.Data.SqlClient` (no `sqlcmd` installed):
   `SELECT name, definition FROM sys.sql_modules m JOIN sys.procedures p ON ...`.
4. The sibling `marketreader` BloodLib framework is directly reusable, but the config table is
   daemon-specific: recover `XmlConfigDef` entries from the binary (stride 5 qwords, offset in the
   preceding entry) and reproduce the exact group/option order and descriptions.
5. **Important XmlReader detail:** the dealer binary declares `cert-file` with type 8, but the
   rebuilt `XmlReader_sv64.dll` leaves a type-8 path empty; use type 6 in the reconstruction.
   Type 8 is not needed for observable behaviour (the daemon opens the cert path itself).

## Wire format

`[u16 len incl. itself][u16 cmd][fields...]`, LE, max 4000. Fragment replies use an 8-byte header
`[u16 len][u16 cmd][u32 total/flag]`; list replies that start with `"hi..."` are fragment-capable
and are composed with `PacketComposer(..., startIndex=2)`. Bid-rank and reservation-list replies
must be **plain** packets (no fragment header) — build them field-by-field with `Packet_AddBytes`.

Field chars: `c Q` = u8; `h E U C u` = u16; `i d f` = u32; `q` = u64; `o` = 16B; `s` = u16 length +
UTF-16 chars; `b K` = u16 length + bytes; `C...;` = repeat block (u16 count). For `'s'` decompose,
pass a **wchar_t buffer and its capacity as two varargs** — passing a `std::wstring*` silently
corrupts the following fields.

Agent hello: cmd 1 `"hhhhhQ"` (dealer ver 14, agent ver 8, common ver 10, wid 11030, connectionType 1)
→ cmd 2; failure cmd 3 `"hh"` reason 2/5. Manager hello: cmd 1 `"hhhh"` (4, 10, wid) on the
manager port. Job fail reasons are *job-specific constants* (e.g. ReserveSale 9, ReserveBid 32,
RegisterBid 44, update-status 90..97) — copy them from each `verifyParameter`, do not guess 2/5.

## Logs

Keep the ORIGINAL source file, line, level and tag in every log call. The dealer's config dump
(`DaemonConfig::PrintAll`) does **not** appear in the log file even though the original calls it;
calling it in the reconstruction adds 23 lines that break log-for-log comparison.

## Verification

Use the original daemon itself as the wire oracle: a tiny Python socket client replaying recorded
requests against both daemons catches field-width and cmd-ID mistakes immediately. Normalize
startup logs (timestamp, PID, ports, pointers, startup ms) and diff them; `compare_logs.py` shows
exactly which log records differ.
