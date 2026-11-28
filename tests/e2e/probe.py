#!/usr/bin/env python3
"""Send raw dealer protocol packets to a running daemon and print replies in hex.
Usage: python probe.py <port> <spec> [spec ...]
spec is Python struct-like field values, e.g. 'hello', 'h4i7', 'hiq...'.
"""
import socket, struct, sys, time

PORT = int(sys.argv[1])
SPECS = sys.argv[2:] or ['hello']

def pkt(fmt, *vals):
    body = struct.pack('<' + fmt, *vals)
    return struct.pack('<H', len(body) + 2) + body

def hello(good=True):
    return pkt('HHHHHQ', 1, 14 if good else 13, 8, 10, 11030, 1)

def recv_all(s, seconds=1.0):
    s.settimeout(seconds)
    out = b''
    end = time.time() + seconds
    while time.time() < end:
        try:
            chunk = s.recv(8192)
            if not chunk: break
            out += chunk
        except socket.timeout:
            break
    return out

def run(specs):
    s = socket.create_connection(('127.0.0.1', PORT), timeout=5)
    time.sleep(0.2)
    print('hello ->', hello().hex(), 'reply:', recv_all(s, 0.4).hex())
    for spec in specs:
        if spec == 'hello':
            data = hello()
        elif spec == 'badhello':
            data = hello(False)
        else:
            # spec: fmt=value,value,... ; first value is the command
            fmt, vals = spec.split('=', 1)
            vals = [int(x, 0) for x in vals.split(',')]
            data = pkt('H' + fmt, *vals)
        print(spec, '->', data.hex(), 'reply:', recv_all(s, 0.6).hex())
    s.close()

if __name__ == '__main__':
    run(SPECS)
