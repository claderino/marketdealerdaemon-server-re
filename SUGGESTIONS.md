# SUGGESTIONS — a general playbook for reverse-engineering the sibling daemons

Lessons proven across `ranking/`, `marketreader/`, `marketreaderagent/` and `marketdealer/` under
`C:\serverside_re\`. Concrete paths/values come from `MarketDealerDaemon.exe 0.0.210.358`, but the
techniques apply to any NCSoft Blade & Soul daemon in `D:\service\<Module>\bin\`.

---

## 1. Safety first (never violate)

- `D:\service\` is **read-only**. Read configs, logs, DLLs and binaries freely; never run, stop,
  patch or overwrite anything there. The production daemon stays alive on its production ports.
- Never bind a production port. Use an offset for both test instances, e.g. dealer 20300/30300 →
  original 21300/31300 and reconstruction 21340/31340.
- Never write to the production DB. Back up / restore a private copy (`MarketDB_DEALER_RE`) on
  `localhost\SQLEXPRESS` and use a raw ODBC string cert, with **no comments**:
  `DRIVER={ODBC Driver 17 for SQL Server};SERVER=localhost\SQLEXPRESS;DATABASE=<copy>;Trusted_Connection=yes;`
- `D:\service\DBConfig\*.cfg` contains `UID=sa;PWD=...`: treat as secret, never print it.
- Kill only test daemons you started from `tests\*`, identified by PID and path. Kill test processes
  before rebuilding or `build.bat` fails with LNK1104 (exe locked).

## 2. Harness / environment quirks

- MSVC 14.44 (`C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207`)
  + SDK 10.0.26100.0. Each module's `build.bat` compiles `src\**\*.cpp` with `/O2 /MT /std:c++17`.
- PowerShell here has **no heredocs, no `&&`/`||`, no `sed`/`grep`**; use `Select-String`/the grep
  tool, absolute paths (.NET ignores `cd`), `$env:PYTHONIOENCODING='utf-8'` before `python`, and the
  write/edit tools instead of shell redirection for source files.
- Processes spawned from this harness have **no console**, so `GetConsoleWindow()==NULL` and the
  daemon silently takes service mode and exits. For normal test runs use
  `Start-Process -WindowStyle Hidden -ArgumentList "--conf=<dir>"`; for a real double-click test
  use `subprocess.Popen(..., creationflags=CREATE_NEW_CONSOLE)` (0x10) with no arguments.
- `--version` is checked before console creation and works in any mode; use it as a free, exact
  oracle for the module's product/version/packet-version strings.

## 3. Reverse-engineering pipeline

### 3.1 On-disk triage

- Inspect PE sections with `pefile`: packed NCSoft exes have `.text`/`.rdata`/`.data`/`.pdata`
  `SizeOfRawData == 0` and a compressed payload in `.bns0`/`.bns1`. On-disk strings will then be
  only the packer's; don't waste time grepping them for app logic.
- Record the import table (DLL set + functions), version resource (`FileVersion`, `ProductName`)
  and manifest. Imports tell you which subsystems are actually referenced (e.g. no GameGuard
  imports → scope those DLLs out).

### 3.2 Read-only memory snapshot → loadable image

- Copy `analysis/dump_process.py` from a sibling, retarget the process name, and dump the **already
  running** production process with `VirtualQueryEx` + `ReadProcessMemory` only.
- `analysis/rebuild_pe.py` rebuilds a PE at the original RVAs: import descriptors on the packer IAT
  slots, root `.pdata` entries, regenerated relocations, contiguous `.rsrc/.imp/.reloc`. Retarget
  its constants: `.text` range, IAT range, and **entry point = the function containing the call to
  `__set_app_type`** (we found dealer mainCRTStartup at RVA 0x51F70 by searching the annotated
  disassembly for that import).
- The same rebuilt image, flagged as a DLL with no DllMain, is an *oracle* you can load in a test
  process and call by RVA for differential tests of individual functions.

### 3.3 Function names and source layout

- Ghidra headless + `ApplyNames.java` / `ExportDecomp.java` with a `functions.tsv` recovered from
  the exception table and literal references gives one `.c` per original source module. Sibling
  `analyze.py`/`showfn.py` build that table; the function names in it are often already the
  original C++ names (e.g. `MarketDB::ReserveSale`, `HandleMarketDealerHelloReq`).
- Literal paths like `...\program\server\bloodlib\include\PacketUtil.h` reveal the original source
  file of a function; group by them.

### 3.4 Database

- `sqlcmd` is not installed; use PowerShell `System.Data.SqlClient.SqlConnection` to query
  `sys.sql_modules` / `sys.procedures` / `sys.parameters` read-only and save each definition to
  `analysis/db/procs/<name>.sql`. Parameter order there is authoritative.
- Bind every `SQLBindParameter` / `SQLBindCol` with its **own** `SQLLEN` indicator; aliasing
  corrupts wide strings and NULL detection. Param count must match `SQLNumParams` exactly (07002).
- Watch for mid-signature OUTPUT parameters: a generic `{?=CALL ...}` wrapper that only binds
  trailing outputs will mishandle them; either special-case the method or compute the value locally.
- Validate stored procedures with realistic values (empty names/prices are often rejected).

### 3.5 Configuration

- The XML config table is daemon-specific. Recover `XmlConfigDef` entries from the binary: stride
  **5 qwords**, the array begins one qword before the first referenced address, and each entry has
  `offset, name, type|flags, default, description`; the *preceding* entry's last qword holds this
  entry's offset when printed via `PrintAll`.
- Reproduce group order, option order, types, flags, defaults and descriptions verbatim; the
  module name in `LoadConfig(file, L"<module>", 0)` must match the XML `config module='...'`.
- Reusing a sibling's BloodLib is fine, but the packed `DaemonConfigData` size/layout must be
  rewritten and all `static_assert(offsetof(...))` updated.
- If a rebuilt XmlReader DLL mishandles a type used by this binary (dealer declares `cert-file`
  type 8 but the rebuilt DLL leaves it empty), use the sibling's working type (6) — it is not
  observable in logs or wire behaviour.

### 3.6 Wire protocol

- Framing: `[u16 length including itself][u16 command][fields...]`, little-endian, max 4000;
  fragments use an 8-byte `[u16 len][u16 cmd][u32 total/flag]` header.
- Field chars: `c Q` = **u8**, `h E U C u` = u16, `i d f` = u32, `q` = u64, `o` = 16 bytes,
  `s` = u16 char count + UTF-16, `b K` = u16 byte count + bytes, `C...;` = repeat block. Getting
  `Q` wrong (thinking it is u64) silently misparses every job.
- `'s'` decompose takes **two varargs**: a `wchar_t*` buffer and its capacity. Passing a
  `std::wstring*` corrupts all following fields.
- List replies beginning `"hi..."` are fragment-capable and use `PacketComposer(..., 2)`; replies
  with no leading `i` (bid-rank, reservation-list) must be **plain** packets built with
  `Packet_AddBytes` — a `PacketComposer` would inject an unwanted 4-byte header.
- Hello packets are the cheapest oracle: replay them with correct/wrong versions to learn cmd IDs,
  fail reasons and session binding. Dispatch tables are in the channel's `PacketHandler`; commands
  outside the table close the session.
- Failure reasons are **per-job constants** from each `verifyParameter` (dealer: ReserveSale 9,
  ReserveBid 32, RegisterBid 44, status jobs 90–97). Extract them from the decompilation instead
  of guessing "2" or "5".
- An agent-side sibling reconstruction is a goldmine: its notes often contain the exact cmd IDs,
  request/reply format strings and event IDs for the daemon you are rebuilding.

### 3.7 Logs

- Preserve the ORIGINAL source file name, line number, level, tag and function string in every log
  call; the record format is `timestamp,file,line,(level),[tag], message`.
- Some original calls (e.g. `DaemonConfig::PrintAll`) dump to the console but **not** to the log
  file. If the production log lacks the config dump, do not call it in the reconstruction's
  init path or your log diff gains ~23 spurious lines.
- Timers started at the same millisecond fire in nondeterministic order; treat timer interleaving
  as noise, not a defect.

### 3.8 Console window ("double-click") fidelity

- Launch with a new console and no arguments: runMode 2 creates `bsConsole_sv64.dll`'s
  `BnS Console:Main` window (typically 1024×480). Capture it with `PrintWindow` into a PNG.
- Compare window class, size, caption, log row positions/pitch, panel background colour, font and
  control rectangles; capture both daemons within seconds of each other.
- Dealer gotchas: caption is `<ProductName> <version>` (the original itself is racy between that
  and `BnS Console`); panel background is `COLOR_BTNFACE` (240,240,240), not white; log font is
  10pt Courier New on a fixed 16px pitch; control positions must be measured from the screenshot.

## 4. Verification methodology

1. **Oracle first.** Run the original from a private test directory with test ports and test DB
   *before* writing the reconstruction. Save raw wire replies for a scenario set to
   `analysis/e2e_oracle.json`; this is the spec when decompilation is ambiguous.
2. **Differential client.** A ~100-line Python script replays the same packets against both ports
   and compares raw bytes. Start with hello, then each retrieve/read command, then invalid-parameter
   transaction jobs, then manager-port commands. Normalize only legitimately dynamic fields
   (seconds-to-expiration, generated IDs, wall-clock timestamps).
3. **Log diff.** Normalize timestamp, PID, log file name, test ports, pointer values and startup
   milliseconds, then diff record-by-record; compare both prefix and multiset to expose ordering
   noise separately from real differences.
4. **Build/release integrity.** Verify the shipped config/data are SHA-256 identical to production,
   and that `release\*.exe` is identical to the fresh `build\*.exe`. Re-run `--version`.
5. **Commit and push.** Follow the siblings' pattern: one descriptive commit, remote
   `https://github.com/claderino/<module>-server-re.git`, clean working tree.

## 5. High-value reusable artifacts

- `C:\serverside_re\marketreader\MarketReaderDaemon\src\BloodLib\*` — IOCP, packets, logging,
  timers, ODBC, consoles, crash handling, XML config: reuse wholesale, then adapt.
- `C:\serverside_re\marketreader\analysis\{dump_process.py,rebuild_pe.py,pe_image.py,analyze.py,showfn.py,run_ghidra.ps1}` — the RE toolchain.
- `C:\serverside_re\marketreaderagent\analysis\notes\*.md` — exact job cmd IDs, format strings,
  event/reply tables for both reader and dealer peers.
- `C:\serverside_re\marketdealer\tests\e2e\*` — differential client, full-log comparator,
  transaction-probe, double-click log/window capture.
- This general playbook is `C:\serverside_re\marketdealer\SUGGESTIONS.md`; per-module details belong
  in each module's own `SUMMARY.md` / `analysis\verification.md`.
