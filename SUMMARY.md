# MarketDealerDaemon reconstruction (C++17) — SUMMARY

## What the original is

`D:\service\MarketDealerDaemon\bin\MarketDealerDaemon.exe` (NCSoft Blade & Soul, version
0.0.210.358, x64, VS2010 CRT, IOCP + ODBC) is the market **transaction** daemon. It listens on two
TCP ports: the market-agent port (production 20300) and the manager port (production 30300).
It authenticates agents/managers with hello packets, loads tax-rate tables from two XML files and
all sale/bid/purchase/delivery lists from SQL Server `MarketDB`, then executes sale/bid/purchase
reservations, registration, price updates, abandonments and delivery-status reports through ODBC
stored procedures. Two periodic timers (20 s timeout check, 60 s delivery check) run alongside the
packet handlers.

The debug/manager port is a real listener (unlike the MarketReader daemon, whose debug port was not
opened): the original was verified listening on both 20300 and 30300.

## How it was reverse engineered

- The exe is packed with the same custom `.bns0/.bns1` packer as the sibling daemons (`.text`
  raw size 0). A **read-only in-memory snapshot** of the already running production process
  (PID 23836) was taken with `analysis/dump_process.py` (VirtualQueryEx + ReadProcessMemory only);
  `analysis/rebuild_pe.py` rebuilt a loadable PE with the original imports, pdata and relocations
  (`analysis/MarketDealerDaemon.unpacked.exe`, plus `MarketDealerDaemon.oracle.dll`).
- Ghidra 12.2 headless decompiled 1026 functions into `analysis/decomp/*.c` with names recovered
  from the original literals and exception table. `analysis/analyze.py` / `showfn.py` recovered
  the 861-function table and all referenced strings.
- All 53 stored procedures were captured read-only from `localhost\SQLEXPRESS\MarketDB` into
  `analysis/db/procs/`. The test database `MarketDB_DEALER_RE` was restored from a backup copy.
- The original was also run from a private test directory with test ports 21300/31300 and a plain
  ODBC connection-string certificate (never from `D:\service\`, never on production ports). Its
  startup log and raw wire replies are the oracle in `analysis/e2e_oracle.json`.
- The sibling reconstructions `marketreader/` and `marketreaderagent/` supplied the proven
  BloodLib framework (`IOCP`, packets, logging, timers, ODBC, consoles, config reader) and the
  exact dealer wire protocol (cmd IDs, format strings, job event ids).

## Reconstruction layout (`C:\serverside_re\marketdealer`)

- `MarketDealerDaemon/src/BloodLib` — shared framework from the `marketreader` reconstruction,
  adapted to the dealer's 0x58-byte configuration layout, 18 options and five groups.
- `MarketDealerDaemon/src/MarketDealer` — `MarketDealerDaemon` (life cycle), `AgentChannel` /
  `ManagerChannel` (two ports), `JobContext` (request decode/reply compose), `MarketDB` (stored
  procedures), the data/context managers and the two timers.
- `MarketDealerDaemon/build.bat` — MSVC 14.44 / C++17 / /O2 /MT -> `build/MarketDealerDaemon.exe`.
- `bsConsole_sv64/` — the window-console DLL source, adapted to the dealer's title/log layout.
- `release/` — finished exe, rebuilt `XmlReader_sv64.dll` + `bsConsole_sv64.dll`, `dbghelp.dll`,
  both data XML files, and a byte-identical copy of the production `market_dealerd.config.xml`
  (absolute `D:\` paths make it self-locating).
- `tests/e2e/compare_daemons.py` — differential client against the original (21300/31300) and the
  reconstruction (21340/31340), both on `MarketDB_DEALER_RE`.

## Verification

See `analysis/verification.md` and `analysis/e2e_result.md` for the test table and results.

## Safety

`D:\service\` was read-only throughout: the live MarketDealerDaemon (PID 23836) was never stopped
or restarted, production ports 20300/30300 were never bound by a test process, and production
`MarketDB` was never written to. All test runs used `MarketDB_DEALER_RE` and the test ports above.
