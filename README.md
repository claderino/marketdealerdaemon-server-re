# MarketDealerDaemon clean-room reconstruction

Feature-equivalent C++17 rebuild of `D:\service\MarketDealerDaemon\bin\MarketDealerDaemon.exe`
(Blade & Soul, version 0.0.210.358). See `SUMMARY.md` for the RE process, `analysis/` for the
raw analysis and `release/` for the runnable deliverable.

## Build

```
MarketDealerDaemon\build.bat
```
Requires MSVC 14.44 + Windows SDK 10.0.26100.0 (the script auto-detects other installed versions).
Output: `MarketDealerDaemon\build\MarketDealerDaemon.exe`.

## Run

Copy `release\*` into a private directory and edit `market_dealerd.config.xml` (or pass
`--conf=<dir>`). The shipped config is a byte-identical copy of the production file; it points at
the production paths and ports. For local testing use the configs in `tests\orig_run` and
`tests\our_run`, which point at test ports 21300/31300 and 21340/31340 and the isolated
`MarketDB_DEALER_RE` database. **Never** run a test daemon on the production ports 20300/30300
or against production `MarketDB`.

## Verify

```
powershell tests\e2e\run_compare.ps1 -StartOriginal -StartOurs
```
Runs the differential client against both daemons on the test DB. Startup logs can be compared
with `tests\e2e\compare_logs.py`.

## Layout

- `MarketDealerDaemon/src/BloodLib` — shared server framework (IOCP, packets, ODBC, logging, timers, consoles, XML config).
- `MarketDealerDaemon/src/MarketDealer` — dealer application: lifecycle, two channels, jobs, DB procedures, data managers, timers.
- `bsConsole_sv64` — window-console DLL.
- `analysis` — memory dump tools, Ghidra decompilation, function/string database, captured procedures, oracle replies, verification notes.
- `tests` — private run directories and differential/raw wire probes.
- `release` — finished exe, DLLs, config and data XML files.
