#!/usr/bin/env python3
"""Inspect the dumped image: data directories, import directory as restored in memory,
and the raw IAT region. Read-only."""
import pefile, struct, sys

p = pefile.PE(r"C:\serverside_re\marketdealer\analysis\mem\MarketDealerDaemon.mem.exe", fast_load=True)
pe = p
print("ImageBase %#x  Entry %#x  SizeOfImage %#x" % (pe.OPTIONAL_HEADER.ImageBase, pe.OPTIONAL_HEADER.AddressOfEntryPoint, pe.OPTIONAL_HEADER.SizeOfImage))
for i, d in enumerate(pe.OPTIONAL_HEADER.DATA_DIRECTORY):
    if d.VirtualAddress or d.Size:
        print("  dir[%2d] %-40s rva=%#08x size=%#x" % (i, d.name, d.VirtualAddress, d.Size))
print("DllCharacteristics %#x" % pe.OPTIONAL_HEADER.DllCharacteristics)

data = open(r"C:\serverside_re\marketdealer\analysis\mem\image.raw", "rb").read()
BASE = 0x7FF6BF9A0000


def rva2off(rva):
    for s in pe.sections:
        if s.VirtualAddress <= rva < s.VirtualAddress + max(s.Misc_VirtualSize, s.SizeOfRawData):
            return s.PointerToRawData + (rva - s.VirtualAddress)
    return None


imp_rva = pe.OPTIONAL_HEADER.DATA_DIRECTORY[1].VirtualAddress
if imp_rva:
    off = rva2off(imp_rva)
    print("import descriptors at rva %#x off %#x" % (imp_rva, off))
    n = 0
    while True:
        d = struct.unpack_from("<IIIII", data, off + n * 20)
        if not any(d):
            break
        oft, ts, fc, name_rva, ft = d
        no = rva2off(name_rva)
        name = data[no:data.index(b"\0", no)].decode("latin1") if no else "?"
        print("  desc %2d: OFT=%#x TimeDate=%#x Fwd=%#x Name=%#x(%s) FT(IAT)=%#x" % (n, oft, ts, fc, name_rva, name, ft))
        thunk_rva = oft or ft
        to = rva2off(thunk_rva)
        k = 0
        while True:
            t = struct.unpack_from("<Q", data, to + k * 8)[0]
            if t == 0:
                break
            iat_slot_value = struct.unpack_from("<Q", data, rva2off(ft) + k * 8)[0]
            hint = ""
            if not (t >> 63):
                ho = rva2off(t & 0x7FFFFFFF)
                hint = data[ho + 2:data.index(b"\0", ho + 2)].decode("latin1")
            else:
                hint = "ordinal %d" % (t & 0xFFFF)
            print("      [%3d] iat_rva=%#08x  %-34s -> value %#018x (rva-in-exe %#x)" % (k, ft + k * 8, hint, iat_slot_value, iat_slot_value - BASE if BASE <= iat_slot_value < BASE + 0x537000 else 0))
            k += 1
        n += 1
    print("total descriptors", n)
else:
    print("no import directory in dumped header")
