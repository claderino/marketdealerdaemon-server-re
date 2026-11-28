#!/usr/bin/env python3
"""Ground truth for the program's own IAT (0x5F000..): each slot holds the address an API had in
the original process. Map address -> loaded module (mem/modules.txt) -> RVA -> export name by
parsing that module's export table. Writes mem/iat_truth.tsv (rva, dll, name, how).
"""
import os
import struct
import sys

import pefile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe_image import Image, HERE, MEM_DIR  # noqa: E402

img = Image()
mods = []
for line in open(os.path.join(MEM_DIR, "modules.txt"), encoding="utf-8"):
    parts = line.split(None, 4)
    base = int(parts[0], 16)
    size = int(parts[1].split("=")[1], 16)
    path = parts[3].strip()
    mods.append((base, size, path))

cache = {}


def exports(path):
    if path in cache:
        return cache[path]
    by_rva = {}
    try:
        pe = pefile.PE(path, fast_load=True)
        pe.parse_data_directories([pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
        for s in pe.DIRECTORY_ENTRY_EXPORT.symbols:
            if s.name:
                by_rva.setdefault(s.address, []).append(s.name.decode("latin1"))
    except Exception as ex:
        print("  (cannot parse %s: %s)" % (path, ex))
    cache[path] = by_rva
    return by_rva


rows = []
for r in range(0x5F000, 0x5F770, 8):
    q = img.u64(r)
    if q == 0:
        continue
    mod = next((m for m in mods if m[0] <= q < m[0] + m[1]), None)
    stub = img.addr2imp.get(q, "?")
    if mod is None:
        rows.append((r, q, "?", "?", "nomodule", stub))
        continue
    rva = q - mod[0]
    names = exports(mod[2]).get(rva)
    if names:
        rows.append((r, q, os.path.basename(mod[2]), names[0], ("exact" if len(names) == 1 else "alias:" + "|".join(names[1:])), stub))
    else:
        # not an export start: maybe a forwarded export thunk or a data export; try the forwarded chain
        fwd = None
        try:
            pe = pefile.PE(mod[2], fast_load=True)
            fwd_rva = pe.get_rva_from_offset(rva) if False else None
        except Exception:
            pass
        rows.append((r, q, os.path.basename(mod[2]), "?rva_%x" % rva, "notfound", stub))

with open(os.path.join(MEM_DIR, "iat_truth.tsv"), "w", encoding="utf-8") as fh:
    for r, q, dll, name, how, stub in rows:
        fh.write("%05X\t%016X\t%s\t%s\t%s\t%s\n" % (r, q, dll, name, how, stub))

bad = [x for x in rows if x[4] in ("notfound", "nomodule") or (x[4] == "exact" and x[5] != "?") and x[5].split("!")[1].lower() != x[3].lower()]
print("slots:", len(rows), "disagreements with the stub table / unresolved:", len(bad))
for r, q, dll, name, how, stub in bad:
    print("  %05X %016x %-16s %-32s %-8s stub=%s" % (r, q, dll, name, how, stub))
