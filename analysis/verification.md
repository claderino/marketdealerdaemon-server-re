# Verification (MarketDealerDaemon reconstruction)

All tests use **test ports** (21300/31300 for the original, 21340/31340 for the reconstruction)
and the isolated `MarketDB_DEALER_RE` copy. Nothing under `D:\service\` was written to and the
production daemon (PID 23836) was never stopped.

## Oracle captured from the original

`analysis/e2e_oracle.json` holds raw wire replies from the original daemon on the test ports:

| Scenario | Original reply (hex) |
|---|---|
| agent hello (14/8/10, wid 11030, connectionType 1) | `04000200` |
| agent hello, wrong dealer version | `060003000500` |
| agent hello, wrong common version | `060003000500` |
| manager hello (4/10, wid 10010) | `04000200` |
| retrieve sale list, page 1 | `270005001f0000008877665544332211791eb31500000000000001010000000000000000010000` |
| retrieve sale list, invalid search type | `23000600…0600` |
| retrieve bid list | `1c000800140000008877665544332211791eb3150000000000000000` |
| bid rank, one invalid sale id | `18000c00…0800` (fail reason 8) |
| reservation list | `18004700…0000` |

## Startup log

The original's startup log (`tests/...`) contains, in order, `Daemon.cpp,483/484`,
`MarketDealerDaemon.cpp,225`, `…,263`, the eight `TaxRateDataManager.cpp` records,
`MarketDealerDaemon.cpp,369/380/391/402/413/418/429/435/286`, `Daemon.cpp,530`, then the
20 s / 60 s timer records. The reconstruction preserves these file names, line numbers, levels,
tags and format strings; `tests/e2e/compare_logs.py` compares the two line by line after
normalizing timestamps, ports, PIDs and startup milliseconds.

## Differential e2e

`tests/e2e/compare_daemons.py` runs both daemons against `MarketDB_DEALER_RE` and compares raw
replies for every scenario. Run with:

```
powershell tests\e2e\run_compare.ps1 -StartOriginal -StartOurs
```

Result: **10/10 scenarios PASS** (raw replies byte-identical). `probe_invalid_jobs.py` adds 18/19
byte-identical transaction failure replies. `run_log_compare.ps1` reports
`Startup logs identical (26 records)`. Full evidence in `analysis/e2e_result.md`.

## Scope decisions

- The 38 dealer stored procedures, both listen ports, tax XML loading, in-memory list loading,
  hello/authentication, all agent/manager job commands, and both timers are implemented.
- Framework internals (IOCP thread pool, packet fragmentation, logging media, Windows service
  control, crash dumps) come from the already verified `marketreader` BloodLib reconstruction.
- GameGuard / StsMsgSrv / GeoData DLLs are not referenced by the daemon's import table and are
  deliberately out of scope.
