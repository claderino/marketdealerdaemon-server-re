#!/usr/bin/env python3
"""Differential end-to-end test: original vs reconstructed MarketDealerDaemon.

Both daemons run against the same isolated copy MarketDB_DEALER_RE:
  original : 127.0.0.1:21300 (tests/orig_run)
  ours     : 127.0.0.1:21340 (tests/our_run)
Production ports 20300/30300 and the production DB are never touched.
"""
import socket, struct, sys, time

ORIG = 21300
OURS = 21340
TID = 0x1122334455667788

def pkt(body): return struct.pack('<H', len(body) + 2) + body

def exchange(port, packets, settle=0.5):
    s = socket.create_connection(('127.0.0.1', port), 3)
    s.settimeout(1.5)
    replies = []
    for body in packets:
        s.sendall(pkt(body))
        time.sleep(settle)
        data = b''
        while True:
            try:
                chunk = s.recv(65535)
            except Exception:
                break
            if not chunk: break
            data += chunk
            if len(data) >= 2:
                n = struct.unpack_from('<H', data)[0]
                if n >= 2 and len(data) >= n: break
        replies.append(data)
    s.close()
    return replies

def hello(vd=14, va=8, vc=10, wid=11030, conn=1):
    return struct.pack('<HHHHHB', 1, vd, va, vc, wid, conn)

def mhello(v1=4, v2=10, wid=10010):
    return struct.pack('<HHHH', 1, v1, v2, wid)

def sale_list(st=1, ot=1, key=0, page=1, tid=TID, wid=7801, pcid=5555):
    return struct.pack('<HqhqBBqB', 4, tid, wid, pcid, st, ot, key, page)

def bid_list(tid=TID, wid=7801, pcid=5555):
    return struct.pack('<Hqhq', 7, tid, wid, pcid)

def bid_rank(ids, tid=TID, wid=7801, pcid=5555):
    return struct.pack('<HqhqH', 10, tid, wid, pcid, len(ids)) + b''.join(
        struct.pack('<Q', x) for x in ids)

def reservation(pcid=5555, wid=7801, tid=TID):
    return struct.pack('<Hqhq', 0x46, tid, wid, pcid)

SCENARIOS = [
    ('hello-ok', [hello()]),
    ('hello-bad-dealer-version', [hello(vd=13)]),
    ('hello-bad-common-version', [hello(vc=11)]),
    ('sale-list-page-1', [hello(), sale_list()]),
    ('sale-list-invalid', [hello(), sale_list(st=0)]),
    ('bid-list', [hello(), bid_list()]),
    ('bid-rank-empty', [hello(), bid_rank([])]),
    ('bid-rank-one', [hello(), bid_rank([0])]),
    ('reservation-list', [hello(), reservation()]),
    ('manager-hello-ok', [mhello()], True),
]

if __name__ == '__main__':
    port_orig = int(sys.argv[1]) if len(sys.argv) > 1 else ORIG
    port_ours = int(sys.argv[2]) if len(sys.argv) > 2 else OURS
    failures = 0
    for case in SCENARIOS:
        name, packets = case[0], case[1]
        manager_port = len(case) > 2 and case[2]
        po = port_orig + 10000 if manager_port else port_orig
        pc = port_ours + 10000 if manager_port else port_ours
        a = exchange(po, packets)
        b = exchange(pc, packets)
        ok = a == b
        print(f"{'PASS' if ok else 'FAIL'} {name}")
        if not ok:
            failures += 1
            for i, (x, y) in enumerate(zip(a, b)):
                print(f'  [{i}] orig {x.hex()}')
                print(f'      ours {y.hex()}')
            if len(a) != len(b): print('  reply count differs', len(a), len(b))
    print(f'{len(SCENARIOS) - failures}/{len(SCENARIOS)} scenarios PASS')
    sys.exit(1 if failures else 0)
