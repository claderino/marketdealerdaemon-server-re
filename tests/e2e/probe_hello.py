#!/usr/bin/env python3
import socket, struct, sys, time
port = int(sys.argv[1])
variants = [
    ('HHHHHQ', (1,14,8,10,11030,1)),
    ('HHHHQ',  (1,14,8,10,11030,1)),
    ('HHHHHI', (1,14,8,10,11030,1)),
    ('HHHHH',  (1,14,8,10,11030)),
    ('HHHHQ',  (1,14,10,11030,1)),
    ('HHHH',   (1,14,10,11030)),
    ('HHHHH',  (1,4,10,10010,1)),
]
for fmt, vals in variants:
    body = struct.pack('<'+fmt, *vals)
    data = struct.pack('<H', len(body)+2) + body
    s = socket.create_connection(('127.0.0.1', port), timeout=3)
    s.sendall(data)
    time.sleep(0.25)
    out = b''
    s.setblocking(False)
    try: out = s.recv(4096)
    except Exception: pass
    s.close()
    print(fmt, vals, 'wire', data.hex(), 'reply', out.hex())
