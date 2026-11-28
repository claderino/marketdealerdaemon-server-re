#!/usr/bin/env python3
"""Capture clean console-window images (PrintWindow) from both daemons, no CLI args."""
import ctypes, os, subprocess, time
from ctypes import wintypes
from PIL import Image, ImageChops

ROOT = r'C:\serverside_re\marketdealer'
ORIG = os.path.join(ROOT, 'tests', 'orig_run')
OURS = os.path.join(ROOT, 'tests', 'our_run')
u32, g32 = ctypes.WinDLL('user32'), ctypes.WinDLL('gdi32')

class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [('biSize', wintypes.DWORD), ('biWidth', ctypes.c_long),
                ('biHeight', ctypes.c_long), ('biPlanes', wintypes.WORD),
                ('biBitCount', wintypes.WORD), ('biCompression', wintypes.DWORD),
                ('biSizeImage', wintypes.DWORD), ('biXPelsPerMeter', ctypes.c_long),
                ('biYPelsPerMeter', ctypes.c_long), ('biClrUsed', wintypes.DWORD),
                ('biClrImportant', wintypes.DWORD)]
class BITMAPINFO(ctypes.Structure):
    _fields_ = [('bmiHeader', BITMAPINFOHEADER), ('bmiColors', wintypes.DWORD * 3)]

def find_window(pid):
    found = []
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def cb(hwnd, _):
        p = wintypes.DWORD()
        u32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value == pid:
            cls = ctypes.create_unicode_buffer(128)
            u32.GetClassNameW(hwnd, cls, 128)
            if cls.value == 'BnS Console:Main':
                found.append(hwnd)
        return True
    u32.EnumWindows(cb, 0)
    return found[0] if found else None

def capture(hwnd, path):
    rect = wintypes.RECT()
    u32.GetWindowRect(hwnd, ctypes.byref(rect))
    w, h = rect.right - rect.left, rect.bottom - rect.top
    hdc = u32.GetWindowDC(hwnd)
    mem = g32.CreateCompatibleDC(hdc)
    bmp = g32.CreateCompatibleBitmap(hdc, w, h)
    g32.SelectObject(mem, bmp)
    ok = u32.PrintWindow(hwnd, mem, 2)
    bi = BITMAPINFO()
    bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.bmiHeader.biWidth, bi.bmiHeader.biHeight = w, -h
    bi.bmiHeader.biPlanes, bi.bmiHeader.biBitCount = 1, 32
    buf = ctypes.create_string_buffer(w * h * 4)
    got = g32.GetDIBits(mem, bmp, 0, h, buf, ctypes.byref(bi), 0)
    img = Image.frombytes('RGB', (w, h), buf.raw, 'raw', 'BGRX')
    img.save(path)
    g32.DeleteObject(bmp); g32.DeleteDC(mem); u32.ReleaseDC(hwnd, hdc)
    return img, ok, got, (w, h)

CREATE_NEW_CONSOLE = 0x10
procs = [(n, subprocess.Popen([os.path.join(d, 'MarketDealerDaemon.exe')], cwd=d,
                              creationflags=CREATE_NEW_CONSOLE))
         for n, d in (('original', ORIG), ('ours', OURS))]
time.sleep(15)
imgs = {}
report = []
for name, p in procs:
    hwnd = find_window(p.pid)
    title = ctypes.create_unicode_buffer(512)
    if hwnd:
        u32.GetWindowTextW(hwnd, title, 512)
        img, ok, got, size = capture(hwnd, os.path.join(ROOT, 'tests', f'window_{name}_clean.png'))
        imgs[name] = img
        report.append(f'{name}: pid={p.pid} hwnd={hwnd:#x} title={title.value!r} '
                      f'printwindow={ok} getdibits={got} size={size}')
    else:
        report.append(f'{name}: pid={p.pid} NO WINDOW')
for name, p in procs:
    if p.poll() is None:
        p.terminate()
        try: p.wait(10)
        except Exception: p.kill()
if len(imgs) == 2:
    a, b = imgs['original'], imgs['ours']
    if a.size == b.size:
        diff = ImageChops.difference(a, b)
        bbox = diff.getbbox()
        changed = sum(1 for px in diff.getdata() if px != (0, 0, 0))
        report.append(f'pixel diff bbox={bbox} changed={changed}/{a.size[0]*a.size[1]} '
                      f'({changed*100/(a.size[0]*a.size[1]):.1f}%)')
    else:
        report.append(f'size mismatch {a.size} vs {b.size}')
out = '\n'.join(report) + '\n'
open(os.path.join(ROOT, 'analysis', 'window_compare.md'), 'w', encoding='utf-8').write(
    '# Double-click window comparison (visual)\n\n' + out + '\n')
print(out)
