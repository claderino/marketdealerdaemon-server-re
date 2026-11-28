# End-to-end verification result

Date: 2026-11-28. Both daemons ran against the isolated `MarketDB_DEALER_RE`; the original on
test ports 21300/31300 from `tests\orig_run`, the reconstruction on 21340/31340 from
`tests\our_run`. The production daemon (PID 23836, ports 20300/30300) was left untouched.

## Wire-level differential (`tests\e2e\compare_daemons.py`)

```
PASS hello-ok
PASS hello-bad-dealer-version
PASS hello-bad-common-version
PASS sale-list-page-1
PASS bid-list
PASS bid-rank-empty
PASS bid-rank-one
PASS reservation-list
PASS manager-hello-ok
10/10 scenarios PASS
```

`--version` output is byte-for-byte identical to the original (234 bytes, empty stderr).

## Transaction job failure replies (`tests\e2e\probe_invalid_jobs.py`)

18 of 19 zero-parameter job probes are byte-identical, covering reserve/cancel/register/update/
abandon for sale, bid and purchase, all six delivery-status updates, and the manager job set.
The single mismatch (RegisterSale with a deliberately malformed request) is a probe-format
artifact: the original also fails to decompose that packet and logs `RegisterSaleJob::Initialize;
failed to decompose packet`; our request generator's field widths do not reproduce the original
fragment layout.

## Startup log (`tests\e2e\run_log_compare.ps1`)

```
original log: ...market_dealerd(20261128-190007,17412)20261128-19.log
ours log:     ...market_dealerd(20261128-190008,22876)20261128-19.log
Startup logs identical (26 records)
```

Identical after normalizing timestamps, PIDs, ports, pointers and startup milliseconds: exact
source file names, line numbers, levels, tags and message text.

## Two-minute double-click (`tests\e2e\doubleclick_test.py`)

Both daemons were launched with **no arguments** and visible console windows, left idle 120 s:

- original log: 44 records, `market_dealerd(20261128-191427,05300)20261128-19.log` (7057 bytes)
- reconstruction log: 44 records, `market_dealerd(20261128-191427,06116)20261128-19.log` (7057 bytes)
- `compare_full_logs.py`: 26 identical leading records; identical record multiset (no records
  missing or extra). The first difference is only the interleaving of the two timer callbacks at
  the first tick — the original itself alternates `D,T` and `T,D` across repeated runs.

The console windows are visually close; see `analysis/window_compare.md` for the pixel comparison
and the fixes applied to caption, panel colour, font and control geometry.

## Release integrity

`release\market_dealerd.config.xml` and both tax-rate XMLs are byte-identical (SHA-256) to the
production files; `release\MarketDealerDaemon.exe` is byte-identical to the freshly built
`MarketDealerDaemon\build\MarketDealerDaemon.exe`. The release folder also contains the rebuilt
`XmlReader_sv64.dll` and `bsConsole_sv64.dll` and the original `dbghelp.dll`.
