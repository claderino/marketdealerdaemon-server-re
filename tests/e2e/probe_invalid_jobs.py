#!/usr/bin/env python3
import socket, struct, sys, time

FMT = {
 'h':'H','E':'H','U':'H','C':'H','u':'H','c':'B','Q':'B','i':'I','d':'I','f':'f',
 'q':'Q','o':'16s',
}
def build(cmd, fmt, values=None, strings=()):
    # fmt includes leading 'h' for cmd
    parts = [struct.pack('<H', cmd)]
    si = 0
    for ch in fmt[1:]:
        if ch in ('s',):
            text = strings[si] if si < len(strings) else ''
            si += 1
            enc = text.encode('utf-16-le')
            parts.append(struct.pack('<H', len(text)) + enc)
        elif ch in ('b','K'):
            parts.append(struct.pack('<H', 0))
        elif ch == 'o':
            parts.append(b'\0'*16)
        else:
            parts.append(struct.pack('<' + FMT[ch], 0))
    body = b''.join(parts)
    return struct.pack('<H', len(body)+2) + body

def exchange(port, packets):
    s = socket.create_connection(('127.0.0.1', port), 3)
    s.settimeout(1.0)
    out=[]
    hello = struct.pack('<HHHHHB', 1,14,8,10,11030,1)
    s.sendall(struct.pack('<H', len(hello)+2)+hello)
    time.sleep(0.25)
    try: s.recv(4096)
    except Exception: pass
    for body in packets:
        s.sendall(body); time.sleep(0.35)
        data=b''
        try: data=s.recv(8192)
        except Exception: pass
        out.append(data)
    s.close(); return out

cases = [
 (13,'hqQhqossqii'), (16,'hqqq'), (19,'hiqqqqiQcccQqihiiccs'),
 (22,'hqqqq'), (25,'hqqq'), (28,'hqqhqossq'), (31,'hqqqq'),
 (34,'hqqqqq'), (37,'hqqqqqq'), (40,'hqqqq'), (43,'hqqhqossq'),
 (46,'hqqqq'), (49,'hqqqqq'), (52,'hqq'), (55,'hqq'), (58,'hqq'), (61,'hqq'),
 (64,'hqqq'), (67,'hqq'),
]
packets=[build(c,f, strings=('W','P')) for c,f in cases]
a=exchange(int(sys.argv[1]), packets)
b=exchange(int(sys.argv[2]), packets)
for (c,f),x,y in zip(cases,a,b):
    print(('PASS' if x==y else 'FAIL'), c, f, 'orig',x.hex(),'ours',y.hex())
