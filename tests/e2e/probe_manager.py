#!/usr/bin/env python3
import socket, struct, time
port = 31300
variants = [
    ('HHHH', (1,4,10,10010)),
    ('HHHHH', (1,4,10,10010,1)),
    ('HHHHQ', (1,4,10,10010,1)),
    ('HHHH', (1,14,8,10)),
]
for fmt, vals in variants:
    body = struct.pack('<'+fmt, *vals)
    data = struct.pack('<H', len(body)+2) + body
    s = socket.create_connection(('127.0.0.1', port), timeout=3)
    s.sendall(data)
    s.settimeout(0.7)
    out = b''
    try: out = s.recv(4096)
    except Exception: pass
    s.close()
    print(fmt, vals, data.hex(), '->', out.hex())
