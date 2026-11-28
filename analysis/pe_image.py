"""Minimal image helpers shared by the analysis tools.

Two kinds of images are supported with the same interface (a flat, RVA-indexed byte buffer):
  * the dumped (unpacked-in-memory) MarketDealerDaemon image   -> Image() / Image(mem_raw=...)
  * any ordinary PE file on disk (the DLLs)                -> Image(file=path)
"""
import os
import struct

import pefile

HERE = os.path.dirname(os.path.abspath(__file__))
MEM_DIR = os.path.join(HERE, "mem")
MEM_EXE = os.path.join(MEM_DIR, "MarketDealerDaemon.mem.exe")
MEM_RAW = os.path.join(MEM_DIR, "image.raw")
PACKED_EXE = r"D:\service\MarketDealerDaemon\bin\MarketDealerDaemon.exe"
BIN_DIR = r"D:\service\MarketDealerDaemon\bin"

DIR_NAMES = {1: "IMPORT", 2: "RESOURCE", 3: "EXCEPTION", 5: "BASERELOC", 9: "TLS", 12: "IAT"}


class Image:
    def __init__(self, mem_exe=MEM_EXE, mem_raw=MEM_RAW, file=None):
        if file:
            self._load_file(file)
        else:
            self._load_dump(mem_exe, mem_raw)
        self.iat = {}          # rva of a pointer slot -> "DLL!Name" (calls go through these)
        self.ptr_imports = {}  # other pointer slots holding a resolved API address
        self._load_iat()
        self._load_ptr_imports()

    # ---- loading ---------------------------------------------------------------------------------
    def _load_dump(self, mem_exe, mem_raw):
        self.data = open(mem_raw, "rb").read()
        self.pe = pefile.PE(mem_exe, fast_load=True)
        self.base = self.pe.OPTIONAL_HEADER.ImageBase
        self.size = self.pe.OPTIONAL_HEADER.SizeOfImage
        self.sections = [(s.Name.rstrip(b"\x00").decode("latin1"), s.VirtualAddress,
                          s.Misc_VirtualSize, s.Characteristics) for s in self.pe.sections]
        self.is_dump = True

    def _load_file(self, path):
        pe = pefile.PE(path)                       # full parse (imports, exports, ...)
        self.path = path
        self.pe = pe
        self.base = pe.OPTIONAL_HEADER.ImageBase
        self.size = pe.OPTIONAL_HEADER.SizeOfImage
        self.sections = [(s.Name.rstrip(b"\x00").decode("latin1"), s.VirtualAddress,
                          s.Misc_VirtualSize, s.Characteristics) for s in pe.sections]
        data = bytearray(self.size)
        raw = open(path, "rb").read()
        data[:pe.OPTIONAL_HEADER.SizeOfHeaders] = raw[:pe.OPTIONAL_HEADER.SizeOfHeaders]
        for s in pe.sections:
            n = min(s.SizeOfRawData, self.size - s.VirtualAddress)
            if s.PointerToRawData and n > 0:
                data[s.VirtualAddress:s.VirtualAddress + n] = raw[s.PointerToRawData:s.PointerToRawData + n]
        self.data = bytes(data)
        self.is_dump = False

    # ---- addresses -------------------------------------------------------------------------------
    def sec_of(self, rva):
        for name, va, vs, ch in self.sections:
            if va <= rva < va + max(vs, 0x1000):
                return name
        return None

    def rva2off(self, rva):
        # both representations are flat images: file offset == rva
        if 0 <= rva < len(self.data):
            return rva
        return None

    def u8(self, rva):
        return self.data[rva]

    def u16(self, rva):
        return struct.unpack_from("<H", self.data, rva)[0]

    def u32(self, rva):
        return struct.unpack_from("<I", self.data, rva)[0]

    def u64(self, rva):
        return struct.unpack_from("<Q", self.data, rva)[0]

    # ---- imports ---------------------------------------------------------------------------------
    @staticmethod
    def _ordinal_names(dll_path):
        """ordinal -> export name of a system DLL (for imports that were bound by ordinal)."""
        try:
            pe = pefile.PE(dll_path, fast_load=True)
            pe.parse_data_directories([pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
            return {s.ordinal: s.name.decode("ascii") for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name}
        except Exception:
            return {}

    def _load_iat(self):
        sysdir = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32")
        if not self.is_dump:
            # ordinary file: the import directory names every IAT slot
            for d in getattr(self.pe, "DIRECTORY_ENTRY_IMPORT", []):
                dll = d.dll.decode("latin1")
                for i in d.imports:
                    name = i.name.decode("latin1") if i.name else "ordinal_%d" % i.ordinal
                    self.iat[i.address - self.base] = "%s!%s" % (dll, name)
            return
        d = self.pe.OPTIONAL_HEADER.DATA_DIRECTORY[1]      # the packer stub's import directory
        off = d.VirtualAddress
        ordnames = {}
        while True:
            oft, _ts, _fc, name_rva, ft = struct.unpack_from("<IIIII", self.data, off)
            if not any((oft, name_rva, ft)):
                break
            dll = self.cstr_a(name_rva)
            k = 0
            while True:
                t = self.u64(oft + k * 8)
                if t == 0:
                    break
                if t >> 63:
                    o = t & 0xFFFF
                    if dll not in ordnames:
                        ordnames[dll] = self._ordinal_names(os.path.join(sysdir, dll))
                    nm = ordnames[dll].get(o, "ordinal_%d" % o)
                else:
                    nm = self.cstr_a((t & 0x7FFFFFFF) + 2)
                self.iat[ft + k * 8] = "%s!%s" % (dll, nm)
                k += 1
            off += 20
        self.addr2imp = {}
        for rva, nm in self.iat.items():
            self.addr2imp.setdefault(self.u64(rva), nm)

    def _load_ptr_imports(self):
        """The program's own IAT (start of .rdata) and cached GetProcAddress results hold plain
        resolved API addresses; name them by matching against the stub IAT values."""
        if not self.is_dump:
            return
        for name, va, vs, ch in self.sections:
            if name not in (".rdata", ".data", ".tls"):
                continue
            for r in range((va + 7) & ~7, va + vs - 7, 8):
                nm = self.addr2imp.get(self.u64(r))
                if nm is not None and r not in self.iat:
                    self.ptr_imports[r] = nm

    # ---- strings ---------------------------------------------------------------------------------
    def cstr_a(self, rva, maxlen=300):
        if not (0 <= rva < len(self.data)):
            return None
        e = self.data.find(b"\x00", rva)
        if e < 0 or e - rva > maxlen:
            return None
        b = self.data[rva:e]
        if any(c < 0x20 or c > 0x7E for c in b):
            return None
        return b.decode("ascii")

    def cstr_w(self, rva, maxlen=2000):
        """UTF-16LE string starting exactly at rva (must be NUL terminated within maxlen chars)."""
        if not (0 <= rva < len(self.data) - 2):
            return None
        n = 0
        while n < maxlen and self.u16(rva + n * 2) != 0:
            n += 1
        if n == 0 or n >= maxlen:
            return None
        for i in range(n):
            c = self.u16(rva + i * 2)
            if 0xD800 <= c <= 0xDFFF or c == 0xFFFD or (c < 0x20 and c not in (9, 10, 13)):
                return None
        return self.data[rva:rva + n * 2].decode("utf-16-le")

    def str_at(self, rva):
        """(kind, text) of the string literal starting exactly at rva, or None.
        ASCII wins when the bytes are printable: MSVC tail-merges the ASCII assert file names
        (e.g. "...\\Lock.h" with the suffix "h"), so a 1-char ASCII hit falls through to UTF-16."""
        a = self.cstr_a(rva)
        if a is not None and len(a) >= 2:
            return ("A", a)
        w = self.cstr_w(rva)
        if w is not None:
            return ("W", w)
        if a:
            return ("A", a)
        return None

    def describe(self, rva):
        """Human readable description of a data address referenced by code."""
        if rva in self.iat:
            return "__imp_" + self.iat[rva]
        if rva in self.ptr_imports:
            return "__imp_" + self.ptr_imports[rva]
        sec = self.sec_of(rva)
        if sec is None:
            return "rva_%08X(??)" % rva
        if sec in (".rdata", ".data", ".tls"):
            s = self.str_at(rva)
            if s is not None:
                return ('L"%s"' if s[0] == "W" else '"%s"') % s[1]
        return "%s_%08X" % (sec.strip("."), rva)
