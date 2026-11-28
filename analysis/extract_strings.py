#!/usr/bin/env python3
"""Extract ASCII and UTF-16LE strings from the unpacked memory image with RVAs."""
import re
import struct
import sys

EXE = sys.argv[1] if len(sys.argv) > 1 else r"C:\serverside_re\marketdealer\analysis\mem\MarketDealerDaemon.mem.exe"
OUT = sys.argv[2] if len(sys.argv) > 2 else r"C:\serverside_re\marketdealer\analysis\strings_with_rva.txt"

data = open(EXE, "rb").read()
pe_off = struct.unpack_from("<I", data, 0x3C)[0]
nsec = struct.unpack_from("<H", data, pe_off + 6)[0]
opt_size = struct.unpack_from("<H", data, pe_off + 20)[0]
sec_off = pe_off + 24 + opt_size
secs = []
for i in range(nsec):
    s = sec_off + i * 40
    name = data[s:s + 8].rstrip(b"\x00").decode()
    vsize, vaddr, rawsize, rawptr = struct.unpack_from("<IIII", data, s + 8)
    secs.append((name, vaddr, vsize, rawptr, rawsize))


def off2rva(off):
    for name, vaddr, vsize, rawptr, rawsize in secs:
        if rawptr <= off < rawptr + rawsize:
            return name, vaddr + (off - rawptr)
    return None, None


ascii_re = re.compile(rb"[\x20-\x7e]{5,}")
utf16_re = re.compile(rb"(?:[\x20-\x7e]\x00){4,}")

rows = []
for m in ascii_re.finditer(data):
    sec, rva = off2rva(m.start())
    if rva is None:
        continue
    rows.append((rva, sec, "A", m.group().decode("ascii")))
for m in utf16_re.finditer(data):
    sec, rva = off2rva(m.start())
    if rva is None:
        continue
    rows.append((rva, sec, "W", m.group().decode("utf-16-le")))
rows.sort()
with open(OUT, "w", encoding="utf-8", errors="replace") as out:
    out.write("; RVA       SEC     TYPE TEXT\n")
    for rva, sec, t, txt in rows:
        out.write(f"0x{rva:08X}  {sec:<8s} {t}  {txt}\n")
print(len(rows), "strings ->", OUT)
