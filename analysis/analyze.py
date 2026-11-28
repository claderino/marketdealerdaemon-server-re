#!/usr/bin/env python3
"""Build the function database of the unpacked image (analysis/functions.json).

  * Function table = the exception directory registered by the packer stub (the original
    .pdata bytes remain encrypted in memory). Chained RUNTIME_FUNCTION entries (code after
    noreturn calls, funclets) are merged into their root function.
  * Leaf functions (no unwind info) are discovered from direct call targets and code
    pointers stored in .rdata/.data (vtables, handler tables).
  * Per function: referenced string literals (exact literal starts), imports, callees,
    data references, pointers-to-function slots.

usage: python analyze.py [--disasm out.txt]
"""
import bisect
import collections
import json
import os
import re
import struct
import sys

import capstone
from capstone import x86

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe_image import Image, HERE  # noqa: E402

TEXT_SEC = ".text"
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
md.detail = True

# Object-file layout of the framework region (MarketDealerDaemon.exe 0.0.210.92), verified against
# the functions that name their own source file in their log/assert calls.
FRAMEWORK_LAYOUT = [
    (0x01000, "DataReaderLib_StlMemory.h"),
    (0x013F0, "ThreadFreePacketPump.cpp"),
    (0x02110, "PacketUtil.h"),
    (0x022A0, "FragmentPacket.cpp"),
    (0x024F0, "PacketUtil.cpp"),
    (0x02910, "AccumulateSeasonInterimScoreJobTimer.cpp"),
    (0x02CC0, "DataManager.cpp"),
    (0x03460, "GameChannel.cpp"),
    (0x05710, "GamePacketHandler.cpp"),
    (0x06F00, "InfoGateChannel.cpp"),
    (0x08F00, "InfoGatePacketHandler.cpp"),
    (0x0A830, "JobContext.cpp"),
    (0x10250, "ManageChannel.cpp"),
    (0x109C0, "PlayerManager.cpp"),
    (0x12850, "MarketDealerBoardManager.cpp"),
    (0x15310, "MarketDealerDaemon.cpp"),
    (0x17C40, "MarketDealerDB.cpp"),
    (0x1E650, "MarketDealerList.cpp"),
    (0x1F6F0, "MarketDealerSeason.cpp"),
    (0x23750, "SkipListEx.cpp"),
    (0x26EE0, "SkipListExNodePool.cpp"),
    (0x28420, "ManagePacketHandler.cpp"),
    (0x28980, "UpdatePerfCounter.cpp"),
    (0x28B30, "Daemon.cpp"),
    (0x2AC70, "RefCntObject.cpp"),
    (0x2B070, "AlertSender.cpp"),
    (0x2BA20, "Memory.cpp"),
    (0x2BAB0, "Log.cpp"),
    (0x2C170, "Packet.cpp"),
    (0x2C990, "Session.cpp"),
    (0x2DE00, "Packet.cpp"),
    (0x2E010, "Session.cpp"),
    (0x2E0F0, "Packet.cpp"),
    (0x2E290, "Session.cpp"),
    (0x2E410, "Connection.cpp"),
    (0x2E4E0, "Session.cpp"),
    (0x2E5F0, "PacketUtil.cpp"),
    (0x2F0A0, "CrashHandler.cpp"),
    (0x30960, "Network.cpp"),
    (0x31990, "Channel.cpp"),
    (0x31CD0, "Channel.h"),
    (0x31E50, "Channel.cpp"),
    (0x32220, "DaemonConfig.cpp"),
    (0x32530, "Db.cpp"),
    (0x333E0, "UpdatePerfCounter.cpp"),
    (0x33800, "LogFile.cpp"),
    (0x34930, "PacketBufferHandler.cpp"),
    (0x34A90, "Thread.cpp"),
    (0x34EF0, "DelayedRelease.cpp"),
    (0x35CC0, "PacketBuffer.cpp"),
    (0x36D00, "PipeConsole.cpp"),
    (0x38290, "Timer.cpp"),
    (0x38E50, "LogBuffer.cpp"),
    (0x39440, "WindowConsole.cpp"),
    (0x39CF0, "WinServiceConsole.cpp"),
    (0x3A820, "MemoryManager.h"),
    (0x3AA70, "MemoryManager.cpp"),
    (0x3ADB0, "LogMedia.cpp"),
    (0x3AF20, "SessionBuffer.cpp"),
    (0x3B870, "Port.cpp"),
    (0x3C9A0, "Connection.cpp"),
    (0x3D050, "IoWorkerThread.cpp"),
    (0x3D430, "Listener.cpp"),
]


def decode(img, start, end):
    """Linear sweep [start,end) that is aware of int3 padding and switch jump tables.
    Yields ("insn", insn, None) | ("table", addr, nbytes) | ("byte", addr, 1)."""
    a = start
    while a < end:
        if img.data[a] == 0xCC:
            while a < end and img.data[a] == 0xCC:
                a += 1
            if a >= end:
                break
        cnt_rel = 0
        while a + (cnt_rel + 1) * 4 <= end:
            d = struct.unpack_from("<i", img.data, a + cnt_rel * 4)[0]
            if d != 0 and start <= a + d < end:
                cnt_rel += 1
            else:
                break
        cnt_abs = 0
        while a + (cnt_abs + 1) * 4 <= end:
            d = struct.unpack_from("<I", img.data, a + cnt_abs * 4)[0]
            if start <= d < end:
                cnt_abs += 1
            else:
                break
        if max(cnt_rel, cnt_abs) >= 2:
            cnt = max(cnt_rel, cnt_abs)
            yield ("table", a, cnt * 4)
            a += cnt * 4
            continue
        insn = next(md.disasm(img.data[a:end], a, count=1), None)
        if insn is None:
            yield ("byte", a, 1)
            a += 1
            continue
        yield ("insn", insn, None)
        a += insn.size


class FuncDB:
    def __init__(self, img, prefix="", out_dir=None):
        self.img = img
        self.prefix = prefix
        self.out_dir = out_dir or (HERE if not prefix else os.path.join(HERE, "dll"))
        os.makedirs(self.out_dir, exist_ok=True)
        t = [s for s in img.sections if s[0] == TEXT_SEC][0]
        self.text_lo, self.text_hi = t[1], t[1] + t[2]
        self.funcs = []
        self.names = {}
        self._build_table()
        self._sweep()
        self.derive_names()
        self._load_names()
        if not img.is_dump:      # ordinary PE: the export table gives trustworthy names
            for s in getattr(img.pe, "DIRECTORY_ENTRY_EXPORT", []).symbols:
                self.names[s.address] = s.name.decode("latin1") if s.name else "ordinal_%d" % s.ordinal

    NAME_RE = re.compile(r"^[A-Za-z_~?][\w~?:.<>*/=&+\-!]{2,119}$")
    FILE_RE = re.compile(r"([A-Za-z0-9_\-\.]+\.(?:cpp|h|hpp|inl))$", re.I)

    def _log_site(self, f, regs, target):
        """At a call: recognise the diagnostics calling conventions and note the __FILE__ literal.
             LogWrite(level, file, line, fmt, ...)  -> file in rdx, a literal format in r9
             assert / crash reporters(file, line, ...) -> file in rcx, a small int in rdx"""
        def litfile(r):
            v = regs.get(r)
            if v and v[0] == "lit":
                m = self.FILE_RE.search(v[1].replace("/", "\\").split("\\")[-1])
                if m and m.group(1).lower().endswith(".cpp"):
                    return m.group(1)
            return None

        rdx = litfile("rdx")
        r9 = regs.get("r9")
        if rdx is not None and r9 and r9[0] == "lit":
            f["logfiles"].append(rdx)
            return
        rcx = litfile("rcx")
        rdxv = regs.get("rdx")
        if rcx is not None and rdxv and rdxv[0] == "int" and rdxv[1] < 100000:
            f["logfiles"].append(rcx)

    def derive_names(self):
        """Function names from the logging macro (the __FUNCTION__ literal is its 6th argument)
        and module (= source file) attribution from the __FILE__ literals."""
        named = 0
        for f in self.funcs:
            nm = None
            for c in f.get("name_cand", []):
                if " " not in c and "%" not in c and self.NAME_RE.match(c):
                    nm = c
                    break
            f["name"] = nm
            files = []
            for t in f["strings"]:
                s = self.img.str_at(t)
                if not s:
                    continue
                m = re.search(r"([A-Za-z0-9_\-\.]+\.(?:cpp|h|hpp|inl))$", s[1])
                if m:
                    files.append(m.group(1))
            f["files"] = files
            named += nm is not None
        # module attribution, pass 1: a function belongs to the .cpp it logs/asserts with. The
        # datareader library (and the DLLs) trace through a different helper, so there the
        # referenced .cpp literal is used directly.
        for f in self.funcs:
            cpps = f.get("logfiles") or []
            src = "explicit" if cpps else None
            if not cpps:
                refd = [x for x in f["files"] if x.endswith(".cpp")]
                if refd and (not self.img.is_dump or 0x49660 <= f["begin"] < 0x5BB40):
                    cpps, src = refd, "literals"
            f["module"] = max(set(cpps), key=cpps.count) if cpps else None
            f["_module_src"] = src
        # pass 2: the remaining functions. The linker lays object files out contiguously; the
        # boundaries below were verified against the anchor functions (see modules.txt history):
        #   0x01000..0x02910 / 0x28B30..0x3DCB3 = hand-checked table, elsewhere = nearest previous anchor.
        for f in self.funcs:
            if f["module"] is not None:
                continue
            b = f["begin"]
            mod = None
            if b >= 0x5BB40:
                mod = "CRT.cpp"
            elif 0x3DCB3 <= b < 0x49660:
                mod = "Crypto.cpp"
            elif (0x01000 <= b < 0x02910) or (0x28B30 <= b < 0x3DCB3):
                mod = FRAMEWORK_LAYOUT[0][1]
                for lo, m in FRAMEWORK_LAYOUT:
                    if b >= lo:
                        mod = m
                    else:
                        break
            elif 0x109C0 <= b < 0x12850:          # PlayerManager.cpp never logs its own file name
                mod = "PlayerManager.cpp"
            if mod is None:
                f["_module_src"] = "pending"
            else:
                f["module"] = mod
                f["_module_src"] = "region"
        cur = None
        for f in self.funcs:
            if f.get("_module_src") == "pending":
                f["module"] = cur or "?"
            if f["_module_src"] in ("explicit", "literals", "pending"):
                cur = f["module"]
        # smoothing: a function without its own .cpp literal that sits between two functions of
        # the same other module belongs to that neighbour's object file
        for _ in range(3):
            fs = self.funcs
            for i in range(1, len(fs) - 1):
                a, b, c = fs[i - 1], fs[i], fs[i + 1]
                if a["module"] == c["module"] and b["module"] != a["module"] and \
                        b.get("_module_src") != "explicit" and not b.get("name"):
                    b["module"] = a["module"]
        for f in self.funcs:
            if f["module"] is None:
                f["module"] = "?"
            f.pop("_module_src", None)
        # unique names: same literal used by several functions -> suffix #2, #3...
        seen = collections.Counter(f["name"] for f in self.funcs if f["name"])
        cnt = collections.Counter()
        for f in self.funcs:
            if f["name"]:
                cnt[f["name"]] += 1
                if seen[f["name"]] > 1:
                    f["name"] = "%s#%d" % (f["name"], cnt[f["name"]])
        self.named_count = named

    # ---- table -----------------------------------------------------------------------------------
    def _unwind_root(self, b, e, u, depth=0):
        """Follow UNW_FLAG_CHAININFO to the root function; returns (rb, re)."""
        while depth < 16:
            if u + 4 >= len(self.img.data):
                break
            try:
                flags = self.img.data[u] >> 3          # UNW_FLAG_EHANDLER=1 UHANDLER=2 CHAININFO=4
                n_codes = self.img.data[u + 2]
            except IndexError:
                break
            if flags & 0x4 == 0:
                break                                 # not chained: this is the root
            off = u + 4 + ((n_codes + 1) & ~1) * 2
            if off + 12 > len(self.img.data):
                break
            pb, pe, pu = struct.unpack_from("<III", self.img.data, off)
            if pb == 0 or (pb, pe) == (b, e):
                break
            b, e, u = pb, pe, pu
            depth += 1
        return b, e

    def _build_table(self):
        img = self.img
        d3 = img.pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
        ents = []
        for i in range(d3.Size // 12):
            b, e, u = struct.unpack_from("<III", img.data, d3.VirtualAddress + i * 12)
            if self.text_lo <= b < e <= self.text_hi:
                ents.append((b, e, u))
        groups = collections.OrderedDict()
        for b, e, u in ents:
            rb, _re = self._unwind_root(b, e, u)
            groups.setdefault(rb, []).append((b, e, u))
        for rb, members in groups.items():
            end = max(e for b, e, u in members)
            f = {"begin": rb, "end": end, "leaf": False, "fragments": len(members),
                 "strings": [], "imps": [], "calls": [], "data": [], "codeptr": [],
                 "other": [], "bad": 0, "tables": 0}
            self.funcs.append(f)
        self.funcs.sort(key=lambda f: f["begin"])
        # sanity: overlapping functions
        for a, b in zip(self.funcs, self.funcs[1:]):
            if a["end"] > b["begin"]:
                a["end"] = b["begin"]

    def _sweep_one(self, f):
        img = self.img
        b, e = f["begin"], f["end"]
        regs = {}       # 64-bit register -> ("lit", text) | ("int", value) currently held
        f["name_cand"] = []
        f["tag_cand"] = []
        f["lines"] = []
        f["logfiles"] = []

        def r64(insn, op):
            n = insn.reg_name(op.reg)
            fam = {"al": "rax", "ax": "rax", "eax": "rax", "cl": "rcx", "cx": "rcx", "ecx": "rcx",
                   "dl": "rdx", "dx": "rdx", "edx": "rdx", "bl": "rbx", "bx": "rbx", "ebx": "rbx",
                   "sil": "rsi", "si": "rsi", "esi": "rsi", "dil": "rdi", "di": "rdi", "edi": "rdi",
                   "bpl": "rbp", "bp": "rbp", "ebp": "rbp", "spl": "rsp", "sp": "rsp", "esp": "rsp"}
            for i in range(8, 16):
                for suf in ("b", "w", "d"):
                    fam["r%d%s" % (i, suf)] = "r%d" % i
            return fam.get(n, n)

        for kind, a, extra in decode(img, b, e):
            if kind != "insn":
                if kind == "byte":
                    f["bad"] += 1
                else:
                    f["tables"] += 1
                continue
            insn = a
            ops = insn.operands
            m = insn.mnemonic
            if (m == "call" or m.startswith("j")) and ops and ops[0].type == x86.X86_OP_IMM:
                if m == "call":
                    f["calls"].append(ops[0].imm)
                    self._log_site(f, regs, ops[0].imm)
                    for r in ("rax", "rcx", "rdx", "r8", "r9", "r10", "r11"):
                        regs.pop(r, None)
                continue
            if m == "call":
                self._log_site(f, regs, None)
                for r in ("rax", "rcx", "rdx", "r8", "r9", "r10", "r11"):
                    regs.pop(r, None)
            # literal tracking
            if m == "lea" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG and \
                    ops[1].type == x86.X86_OP_MEM and ops[1].mem.base == x86.X86_REG_RIP:
                t = insn.address + insn.size + ops[1].mem.disp
                s = img.str_at(t) if img.sec_of(t) in (".rdata", ".data") else None
                if s is not None:
                    regs[r64(insn, ops[0])] = ("lit", s[1])
                else:
                    regs.pop(r64(insn, ops[0]), None)
            elif m == "xor" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG and ops[1].type == x86.X86_OP_REG and \
                    r64(insn, ops[0]) == r64(insn, ops[1]):
                regs[r64(insn, ops[0])] = ("int", 0)
            elif m == "mov" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG and ops[1].type == x86.X86_OP_IMM:
                regs[r64(insn, ops[0])] = ("int", ops[1].imm)
            elif m == "lea" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG and ops[1].type == x86.X86_OP_MEM and \
                    ops[1].mem.index == 0:
                bv = regs.get(insn.reg_name(ops[1].mem.base))
                if bv and bv[0] == "int":
                    regs[r64(insn, ops[0])] = ("int", bv[1] + ops[1].mem.disp)
                else:
                    regs.pop(r64(insn, ops[0]), None)
            elif m == "mov" and len(ops) == 2 and ops[0].type == x86.X86_OP_REG and ops[1].type == x86.X86_OP_REG:
                src = r64(insn, ops[1])
                dst = r64(insn, ops[0])
                if src in regs:
                    regs[dst] = regs[src]
                else:
                    regs.pop(dst, None)
            elif m == "mov" and len(ops) == 2 and ops[0].type == x86.X86_OP_MEM and ops[1].type == x86.X86_OP_REG and \
                    ops[0].mem.base == x86.X86_REG_RSP and ops[0].mem.index == 0:
                v = regs.get(r64(insn, ops[1]))
                if v is not None and v[0] == "lit":
                    lit = v[1]
                    if ops[0].mem.disp == 0x28 and lit not in f["name_cand"]:
                        f["name_cand"].append(lit)
                    elif ops[0].mem.disp == 0x20 and lit not in f["tag_cand"]:
                        f["tag_cand"].append(lit)
            elif ops and ops[0].type == x86.X86_OP_REG and m not in ("cmp", "test", "push"):
                regs.pop(r64(insn, ops[0]), None)
            for op in ops:
                if op.type == x86.X86_OP_MEM and op.mem.base == x86.X86_REG_RIP:
                    t = insn.address + insn.size + op.mem.disp
                    self._classify(f, t)
                elif op.type == x86.X86_OP_IMM and op.size == 64:
                    t = op.imm
                    if self.text_lo <= t < self.text_hi:
                        f["codeptr"].append(t)

    def _classify(self, f, t):
        img = self.img
        if t in img.iat or t in img.ptr_imports:
            f["imps"].append(t)
        elif self.text_lo <= t < self.text_hi:
            f["codeptr"].append(t)
        elif img.sec_of(t) in (".rdata", ".data"):
            if img.str_at(t) is not None:
                f["strings"].append(t)
            else:
                f["data"].append(t)
        else:
            f["other"].append(t)

    def _sweep(self):
        call_targets = set()
        codeptr = set()
        for f in self.funcs:
            self._sweep_one(f)
            call_targets.update(t for t in f["calls"])
            codeptr.update(f["codeptr"])
        # code pointers stored in data (.rdata/.data): vtables, handler tables
        self.dataptr_slots = collections.defaultdict(list)
        for secname, sva, svsize, ch in self.img.sections:
            if secname not in (".rdata", ".data"):
                continue
            for r in range((sva + 7) & ~7, sva + svsize - 7, 8):
                q = self.img.u64(r)
                if self.text_lo <= q < self.text_hi:
                    self.dataptr_slots[q].append(r)
        starts = [f["begin"] for f in self.funcs]
        leaf = []
        for t in sorted(call_targets | codeptr | set(self.dataptr_slots)):
            if self.text_lo <= t < self.text_hi:
                i = bisect.bisect_right(starts, t) - 1
                if i < 0 or not (self.funcs[i]["begin"] <= t < self.funcs[i]["end"]):
                    leaf.append(t)
        allb = sorted(set(starts) | set(leaf))
        by = {f["begin"]: f for f in self.funcs}
        for t in leaf:
            i = bisect.bisect_right(allb, t)
            e = allb[i] if i < len(allb) else self.text_hi
            f = {"begin": t, "end": e, "leaf": True, "fragments": 1, "strings": [], "imps": [],
                 "calls": [], "data": [], "codeptr": [], "other": [], "bad": 0, "tables": 0}
            self._sweep_one(f)
            # trim: leaf ends at the first ret / indirect jmp followed by int3 padding
            for kind, a, extra in decode(self.img, t, e):
                if kind != "insn":
                    continue
                indirect = a.mnemonic == "jmp" and not (a.operands and a.operands[0].type == x86.X86_OP_IMM)
                if a.mnemonic == "ret" or indirect:
                    nxt = a.address + a.size
                    if nxt < e and self.img.data[nxt] == 0xCC:
                        f["end"] = nxt
                        break
            by[t] = f
            self.funcs.append(f)
        self.funcs.sort(key=lambda f: f["begin"])
        self.by_begin = {f["begin"]: f for f in self.funcs}
        for f in self.funcs:
            for k in ("strings", "imps", "calls", "data", "codeptr", "other"):
                f[k] = list(collections.OrderedDict.fromkeys(f[k]))
        self._starts = [f["begin"] for f in self.funcs]

    def func_at(self, rva):
        i = bisect.bisect_right(self._starts, rva) - 1
        if i >= 0:
            f = self.funcs[i]
            if f["begin"] <= rva < f["end"]:
                return f
        return None

    def _load_names(self):
        """names.json (manual overrides, rva -> name) wins over the automatic names."""
        p = os.path.join(HERE, ((self.prefix + "_") if self.prefix else "") + "names.json")
        manual = {}
        if os.path.exists(p):
            manual = {int(k, 16): v for k, v in json.load(open(p, encoding="utf-8")).items()}
        self.names = {}
        for f in self.funcs:
            if f["begin"] in manual:
                self.names[f["begin"]] = manual[f["begin"]]
            elif f.get("name"):
                self.names[f["begin"]] = f["name"]

    def _out(self, name):
        return os.path.join(self.out_dir, ((self.prefix + "_") if self.prefix else "") + name)

    def name(self, rva):
        if rva in self.names:
            return self.names[rva]
        return "sub_%05X" % rva

    def describe(self, rva):
        if self.text_lo <= rva < self.text_hi:
            return self.name(rva)
        return self.img.describe(rva)

    def save(self):
        out = []
        for f in self.funcs:
            rec = dict(f)
            rec["size"] = f["end"] - f["begin"]
            rec["strings"] = [[t, self.img.str_at(t)] for t in f["strings"]]
            rec["imps"] = [self.img.iat.get(t) or self.img.ptr_imports.get(t) for t in f["imps"]]
            rec["other"] = [[t, self.img.sec_of(t) or "?"] for t in f["other"]]
            rec["dataptr_slots"] = self.dataptr_slots.get(f["begin"], [])
            rec["name"] = self.names.get(f["begin"])
            out.append(rec)
        json.dump({"base": self.img.base, "text": [self.text_lo, self.text_hi], "funcs": out},
                  open(self._out("functions.json"), "w", encoding="utf-8"), ensure_ascii=False)
        # module index
        mods = collections.OrderedDict()
        for f in self.funcs:
            mods.setdefault(f.get("module", "?"), []).append("%05X" % f["begin"])
        with open(self._out("modules.txt"), "w", encoding="utf-8") as fh:
            for m, lst in mods.items():
                n = sum(1 for b in lst if self.names.get(int(b, 16)))
                fh.write("%-34s funcs=%4d named=%3d  %s .. %s\n" % (m, len(lst), n, lst[0], lst[-1]))
        # function table for Ghidra: hex rva <TAB> module <TAB> name
        with open(self._out("functions.tsv"), "w", encoding="utf-8") as fh:
            for f in self.funcs:
                fh.write("%05X\t%s\t%s\n" % (f["begin"], f.get("module", "?"), self.names.get(f["begin"], "-")))
        return out


def write_xrefs(db, path):
    img = db.img
    with open(path, "w", encoding="utf-8") as f:
        for r in db.funcs:
            f.write("=== %s  (sub_%05X size %d%s)\n" % (db.name(r["begin"]), r["begin"], r["end"] - r["begin"],
                                                   ", leaf" if r["leaf"] else ""))
            for t in r["strings"]:
                s = (img.str_at(t) or ("", ""))[1].replace("\n", "\\n")
                f.write("    str   %s\n" % (s if len(s) < 600 else s[:600] + "..."))
            for s in r["data"]:
                f.write("    data  %s\n" % img.describe(s))
            for s in r["other"]:
                f.write("    EXT   rva_%08X (%s)\n" % (s, img.sec_of(s)))
            for t in r["imps"]:
                f.write("    imp   %s\n" % (img.iat.get(t) or img.ptr_imports.get(t)))
            f.write("    calls " + " ".join(db.name(t) for t in r["calls"]) + "\n")
            if r.get("dataptr_slots"):
                f.write("    ptr-slots " + " ".join("rdata_%05X" % s for s in r["dataptr_slots"][:8]) + "\n")


def write_disasm(db, path):
    img = db.img
    with open(path, "w", encoding="utf-8") as f:
        for r in db.funcs:
            b, e = r["begin"], r["end"]
            f.write("\n; ======== %s  (sub_%05X) size=%d%s ========================================\n" % (
                db.name(b), b, e - b, " leaf" if r["leaf"] else ""))
            if r.get("dataptr_slots"):
                f.write("; ptr slots: " + " ".join("%s(%s)" % (img.describe(s), img.describe(s - 8)) for s in r["dataptr_slots"][:12]) + "\n")
            for kind, a, extra in decode(img, b, e):
                if kind == "table":
                    f.write("  %05X   dd " % a + ", ".join("%08X" % img.u32(a + k * 4) for k in range(extra // 4)) + "\n")
                    continue
                if kind == "byte":
                    f.write("  %05X   db %02X\n" % (a, img.data[a]))
                    continue
                insn = a
                notes = []
                ops = insn.operands
                if (insn.mnemonic in ("call", "jmp")) and ops and ops[0].type == x86.X86_OP_IMM:
                    t = ops[0].imm
                    if not (b <= t < e):
                        notes.append(db.name(t))
                for op in ops:
                    if op.type == x86.X86_OP_MEM and op.mem.base == x86.X86_REG_RIP:
                        t = insn.address + insn.size + op.mem.disp
                        if t not in img.iat and t not in img.ptr_imports and img.sec_of(t) in (".rdata", ".data"):
                            # also show what the slot points at (vtable entry / pointer table)
                            q = img.u64(t)
                            extra_note = ""
                            if db.text_lo <= q < db.text_hi:
                                extra_note = " -> " + db.name(q)
                            notes.append(img.describe(t) + extra_note)
                        else:
                            notes.append(db.describe(t))
                f.write("  %05X   %-8s %-46s%s\n" % (insn.address, insn.mnemonic, insn.op_str,
                                                      ("   ; " + " | ".join(notes)) if notes else ""))


if __name__ == "__main__":
    # default: the dumped MarketDealerDaemon image.   --file <pe> --prefix <name>: any PE (the DLLs)
    file = sys.argv[sys.argv.index("--file") + 1] if "--file" in sys.argv else None
    prefix = sys.argv[sys.argv.index("--prefix") + 1] if "--prefix" in sys.argv else ""
    img = Image(file=file)
    db = FuncDB(img, prefix=prefix)
    out = db.save()
    write_xrefs(db, db._out("xrefs.txt"))
    frag = sum(1 for r in out if r.get("fragments", 1) > 1)
    print("functions: %d  (leaf %d, multi-fragment %d, named %d)  code bytes: %d" % (
        len(out), sum(1 for r in out if r["leaf"]), frag, db.named_count, sum(r["size"] for r in out)))
    bad = [(r["begin"], r["bad"]) for r in out if r["bad"]]
    print("functions with undecodable bytes:", [("sub_%05X" % b, n) for b, n in bad])
    oth = collections.Counter(t for r in out for t, s in r["other"])
    print("refs outside text/rdata/data:", ["%08X(%s)" % (t, img.sec_of(t)) for t in sorted(oth)][:20])
    if "--disasm" in sys.argv:
        write_disasm(db, sys.argv[sys.argv.index("--disasm") + 1])
        print("wrote disassembly")
    print("wrote functions.json, xrefs.txt")
