# Double-click window comparison (visual)

Both executables were launched with **no command-line arguments** from their private test
directories (double-click semantics: console present → runMode 2 → window console) and left idle
for 120 s. Clean window images were captured with `PrintWindow`:

- `tests/window_original_clean.png` — original `MarketDealerDaemon.exe`
- `tests/window_ours_clean.png` — reconstruction (`release\MarketDealerDaemon.exe`)

Captures: `tests/e2e/doubleclick_test.py` (2-minute logs) and `tests/e2e/doubleclick_capture.py`
(window images).

## Result

- Both windows are class `BnS Console:Main`, **1024×480**, with the same title bar layout.
- Both show the same 8 log records (initialize, initNetwork, two tax-rate notices, database load,
  agent/manager ports, service ready) at the same 16-pixel row pitch and the same blue text.
- The control panel geometry, counter/filter/button rows and `RUNNING` status bar now line up
  closely. Title: `Blade&Soul Market Dealer Daemon 0.0.210.358` (the original is racy — repeated
  launches alternate between this title and `BnS Console`; the reconstruction uses the product
  title consistently).
- Final pixel diff over the whole 1024×480 window: **15.2%** of pixels (down from 33.3% before
  matching the panel background/font/geometry). Remaining differences are font antialiasing, the
  live wall-clock timestamps/test port numbers in the log lines, and the original's racy title.

Fixes applied (all verified by re-capture):
1. `WindowConsole.cpp` — pass the product name + version as the console caption instead of
   `BnS Console`, and keep ignoring later `SetTitle` calls.
2. `bsConsole_sv64/ConsoleWindow.cpp` — control panel background `COLOR_BTNFACE` (RGB 240)
   instead of white; 10pt Courier New log font with a fixed 16px line pitch; counter/filter/button
   positions measured from the original window.
