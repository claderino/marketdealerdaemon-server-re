#!/usr/bin/env python3
"""Double-click comparison: no CLI args, visible console windows, 2 minutes idle.

Launches both daemons from their private test directories (test ports / test DB), waits two
minutes, captures their console windows and records which log files were produced.
"""
import ctypes, glob, os, subprocess, time
from ctypes import wintypes
from PIL import ImageGrab

ROOT = r'C:\serverside_re\marketdealer'
ORIG = os.path.join(ROOT, 'tests', 'orig_run')
OURS = os.path.join(ROOT, 'tests', 'our_run')
SECONDS = 120

u32 = ctypes.WinDLL('user32', use_last_error=True)
EnumWindows = u32.EnumWindows
EnumWindows.argtypes = [ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM), wintypes.LPARAM]
GetWindowThreadProcessId = u32.GetWindowThreadProcessId
GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
GetWindowTextW = u32.GetWindowTextW
GetWindowTextW.argtypes = [wintypes.HWND, ctypes.c_wchar_p, ctypes.c_int]
GetClassNameW = u32.GetClassNameW
GetClassNameW.argtypes = [wintypes.HWND, ctypes.c_wchar_p, ctypes.c_int]
GetWindowRect = u32.GetWindowRect
GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
SetForegroundWindow = u32.SetForegroundWindow
ShowWindow = u32.ShowWindow
IsWindowVisible = u32.IsWindowVisible


def windows_of(pid):
    found = []
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def cb(hwnd, _):
        p = wintypes.DWORD()
        GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value == pid:
            title = ctypes.create_unicode_buffer(512)
            cls = ctypes.create_unicode_buffer(256)
            GetWindowTextW(hwnd, title, 512)
            GetClassNameW(hwnd, cls, 256)
            rect = wintypes.RECT()
            GetWindowRect(hwnd, ctypes.byref(rect))
            found.append((hwnd, title.value, cls.value,
                          (rect.left, rect.top, rect.right, rect.bottom), bool(IsWindowVisible(hwnd))))
        return True
    EnumWindows(cb, 0)
    return found


before = set(glob.glob(os.path.join(ROOT, 'tests', 'market_dealerd*.log')))
CREATE_NEW_CONSOLE = 0x00000010
procs = [
    ('original', subprocess.Popen([os.path.join(ORIG, 'MarketDealerDaemon.exe')], cwd=ORIG,
                                  creationflags=CREATE_NEW_CONSOLE)),
    ('ours', subprocess.Popen([os.path.join(OURS, 'MarketDealerDaemon.exe')], cwd=OURS,
                              creationflags=CREATE_NEW_CONSOLE)),
]
print('launched (no arguments):', [(n, p.pid) for n, p in procs], flush=True)
time.sleep(SECONDS)
report = []
for name, proc in procs:
    wins = windows_of(proc.pid)
    report.append(f'=== {name} pid={proc.pid} alive={proc.poll() is None}')
    for hwnd, title, cls, rect, visible in wins:
        report.append(f'window hwnd={hwnd:#x} class={cls!r} visible={visible} rect={rect} title={title!r}')
        if visible and rect[2] > rect[0] and rect[3] > rect[1]:
            ShowWindow(hwnd, 9)      # SW_RESTORE
            SetForegroundWindow(hwnd)
            time.sleep(0.6)
            img = ImageGrab.grab(bbox=rect)
            path = os.path.join(ROOT, 'tests', f'doubleclick_{name}.png')
            img.save(path)
            report.append(f'  screenshot {path} size={img.size}')
for name, proc in procs:
    if proc.poll() is None:
        proc.terminate()
        try: proc.wait(10)
        except Exception: proc.kill()
after = set(glob.glob(os.path.join(ROOT, 'tests', 'market_dealerd*.log')))
report.append('new logs:')
for f in sorted(after - before):
    report.append(f'  {os.path.basename(f)} ({os.path.getsize(f)} bytes)')
out = os.path.join(ROOT, 'analysis', 'doubleclick_window_report.txt')
open(out, 'w', encoding='utf-8').write('\n'.join(report) + '\n')
print('\n'.join(report), flush=True)
