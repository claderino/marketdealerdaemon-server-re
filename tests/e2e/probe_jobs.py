#!/usr/bin/env python3
import socket, struct, sys, time
port = int(sys.argv[1]) if len(sys.argv) > 1 else 21300

def wire(body): return struct.pack('<H', len(body)+2) + body
hello = wire(struct.pack('<HHHHHQ', 1,14,8,10,11030,1))
cases = [
 ('sale-list', wire(struct.pack('<HqhqQQqB', 4,100,7801,5555,1,1,0,1))),
 ('bid-list',  wire(struct.pack('<Hqhq', 7,101,7801,5555))),
 ('bid-rank',  wire(struct.pack('<Hqhq', 11,102,7801,5555))),
 ('sale-list-bad', wire(struct.pack('<HqhqQQqB', 4,0,0,0,0,0,0,0))),
 ('unknown',   wire(struct.pack('<Hqhq', 0x1234,103,7801,5555))),
]
s = socket.create_connection(('127.0.0.1', port), timeout=3)
s.sendall(hello); time.sleep(0.35)
try: print('hello ->', s.recv(4096).hex())
except Exception: pass
for name, data in cases:
    s.sendall(data); time.sleep(0.4)
    out=b''
    s.setblocking(False)
    try: out=s.recv(8192)
    except Exception: pass
    print(name, data.hex(), '->', out.hex())
s.close()
