#!/usr/bin/env python3
"""Compare startup log records of the original and the reconstruction.

Normalizes timestamp, port numbers, process id, startup milliseconds and the test run
directory. Usage: compare_logs.py <original.log> <ours.log>
"""
import re, sys

def normalize(path):
    out = []
    for line in open(path, encoding='utf-8', errors='replace'):
        line = line.rstrip('\n')
        line = re.sub(r'^\d{4}/\d\d/\d\d-\d\d:\d\d:\d\d\.\d\d\d,', '', line)
        line = re.sub(r'\(2026\d{4}-\d{6},\d+\)2026\d{4}-\d{2}\.log', '', line)
        line = re.sub(r'21300|21340', 'PORT', line)
        line = re.sub(r'31300|31340', 'MPORT', line)
        line = re.sub(r'loading time: \d+', 'loading time: MS', line)
        line = re.sub(r'0x[0-9A-Fa-f]{6,}', '0xPTR', line)
        line = line.replace('C:\\serverside_re\\marketdealer\\tests\\', 'TESTDIR\\')
        if 'TimeoutTimer' in line or 'DeliveryTimer' in line:
            continue  # timer cadence depends on when the comparison was started
        out.append(line)
    return out

a, b = normalize(sys.argv[1]), normalize(sys.argv[2])
import difflib
diff = list(difflib.unified_diff(a, b, 'original', 'reconstruction', lineterm=''))
print('\n'.join(diff) if diff else 'Startup logs identical (%d records)' % len(a))
sys.exit(1 if diff else 0)
