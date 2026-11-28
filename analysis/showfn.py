#!/usr/bin/env python3
"""Print the annotated assembly of one function.

    python showfn.py 05710              main exe (unpacked image), by RVA (hex)
    python showfn.py HelloReq           main exe, by (partial) function name
    python showfn.py --dll XmlReader_sv64 CreateXmlReader      a DLL, by name or RVA
    python showfn.py 05710 300           also include up to N extra bytes

Each instruction line:  RVA   mnemonic operands   ; comment
Comments resolve RIP-relative operands to string literals (L".." wide, ".." ascii),
imports (__imp_KERNEL32.dll!X), other functions (recovered name or sub_XXXXX)
and what a pointer slot points at ("-> name").
"""
import bisect
import os
import re
import sys

import capstone
from capstone import x86

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
try:                                   # literals contain non-ASCII; never fail on console code pages
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass
import analyze                                   # noqa: E402
from pe_image import Image, BIN_DIR              # noqa: E402

args = sys.argv[1:]
img = Image()
tsv = os.path.join(HERE, "functions.tsv")
if args and args[0] == "--dll":
    dll = args[1]
    args = args[2:]
    img = Image(file=os.path.join(BIN_DIR, dll + ".dll"))
    tsv = os.path.join(HERE, "dll", dll + "_functions.tsv")
elif args and args[0] == "--exe":
    args = args[1:]

rows = []
with open(tsv, encoding="utf-8") as fh:
    for line in fh:
        p = line.rstrip("\n").split("\t")
        rows.append((int(p[0], 16), p[1], p[2] if len(p) > 2 else "-"))
starts = [r[0] for r in rows]
TEXT_LO, TEXT_HI = 0x1000, 0x1000 + 0x5D11C
if not img.is_dump:
    t = [s for s in img.sections if s[0] == ".text"][0]
    TEXT_LO, TEXT_HI = t[1], t[1] + t[2]


def find(arg):
    if re.fullmatch(r"[0-9A-Fa-f]+", arg):
        rva = int(arg, 16)
        i = bisect.bisect_right(starts, rva) - 1
        if i < 0:
            sys.exit("no function at %#x" % rva)
        return rows[i]
    for r in rows:
        if arg.lower() in r[2].lower():
            return r
    sys.exit("no function whose name contains %r" % arg)


def name_of(rva):
    i = bisect.bisect_right(starts, rva) - 1
    if i >= 0 and rows[i][0] == rva:
        return rows[i][2] if rows[i][2] != "-" else "sub_%05X" % rva
    return "sub_%05X" % rva


def main():
    if not args:
        print(__doc__)
        return
    b, module, name = find(args[0])
    i = bisect.bisect_right(starts, b)
    e = min(rows[i][0] if i < len(rows) else TEXT_HI, TEXT_HI)
    extra = int(args[1], 0) if len(args) > 1 else 0
    print("; %s  sub_%05X  module=%s  (ends before sub_%05X)" % (name if name != "-" else "(unnamed)", b, module, e))
    for kind, a, sx in analyze.decode(img, b, e + extra):
        if kind == "table":
            n = min(sx, 64)
            print("  %05X   dd " % a + ", ".join("%08X" % img.u32(a + k * 4) for k in range(n // 4)))
            continue
        if kind == "byte":
            print("  %05X   db %02X" % (a, img.data[a]))
            continue
        insn = a
        notes = []
        ops = insn.operands
        if insn.mnemonic in ("call", "jmp") and ops and ops[0].type == x86.X86_OP_IMM:
            t = ops[0].imm
            if not (b <= t < e):
                notes.append(name_of(t))
        for op in ops:
            if op.type == x86.X86_OP_MEM and op.mem.base == x86.X86_REG_RIP:
                t = insn.address + insn.size + op.mem.disp
                if t == 0x9E1C0 and img.is_dump:
                    notes.append("__security_cookie")
                    continue
                d = img.describe(t)
                if t not in img.iat and img.sec_of(t) in (".rdata", ".data"):
                    q = img.u64(t)
                    if img.base <= q < img.base + TEXT_HI:
                        d += " -> " + name_of(q - img.base)
                    elif TEXT_LO <= q < TEXT_HI and not img.is_dump:
                        d += " -> " + name_of(q)
                notes.append(d)
            elif op.type == x86.X86_OP_IMM and op.size == 64 and TEXT_LO <= op.imm - img.base < TEXT_HI:
                notes.append("=&" + name_of(op.imm - img.base))
        print("  %05X   %-8s %-46s%s" % (insn.address, insn.mnemonic, insn.op_str,
                                         ("   ; " + " | ".join(notes)) if notes else ""))


if __name__ == "__main__":
    main()
