#!/usr/bin/env python3
"""Compare two-minute double-click logs including timer records.

Normalizes only values that legitimately differ between the two runs: timestamps, PIDs, log
file names, test ports, pointer values and startup milliseconds. Records keep their order.
"""
import re, sys, difflib

def load(path):
    out = []
    for line in open(path, encoding='utf-8', errors='replace'):
        line = line.rstrip('\r\n')
        if not line:
            continue
        line = re.sub(r'^\d{4}/\d\d/\d\d-\d\d:\d\d:\d\d\.\d\d\d,', '', line)
        line = re.sub(r'21300|21340', 'PORT', line)
        line = re.sub(r'31300|31340', 'MPORT', line)
        line = re.sub(r'loading time: \d+', 'loading time: MS', line)
        line = re.sub(r'0x[0-9A-Fa-f]{5,}', '0xPTR', line)
        line = line.replace('C:\\serverside_re\\marketdealer\\tests\\', 'TESTDIR\\')
        out.append(line)
    return out

a, b = load(sys.argv[1]), load(sys.argv[2])
# Timer cadence depends on the exact launch instant and on when the client closes the process;
# compare the common prefix up to the first difference, then report the remainder counts.
n = 0
while n < min(len(a), len(b)) and a[n] == b[n]:
    n += 1
print(f'identical leading records: {n} of {len(a)} original / {len(b)} reconstruction')
if n < min(len(a), len(b)):
    print('--- first difference ---')
    for line in list(difflib.unified_diff(a[max(0,n-3):n+12], b[max(0,n-3):n+12],
                                          'original', 'reconstruction', lineterm='')):
        print(line)
# Multiset comparison: timer records occur a different number of times near the 120 s boundary.
ca, cb = {}, {}
for line in a: ca[line] = ca.get(line, 0) + 1
for line in b: cb[line] = cb.get(line, 0) + 1
missing = [(k, ca[k]-cb.get(k,0)) for k in ca if ca[k] > cb.get(k,0)]
extra = [(k, cb[k]-ca.get(k,0)) for k in cb if cb[k] > ca.get(k,0)]
print('records present only in original:', missing[:6])
print('records present only in reconstruction:', extra[:6])
sys.exit(0 if not missing and not extra else 1)
