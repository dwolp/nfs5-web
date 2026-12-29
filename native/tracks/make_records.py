"""Lap records of the converted tracks (they all come with Monte Carlo 1's): python make_records.py <nfs5.trk> [show]
Place 1 = 0.92 x one computer-driven lap of the '98 911 GT1 (tools/lap_ticks.txt, 1/64 s; test/laps.sh), the author's rule;
names, cars and gaps from a stock track's ladder, a different one for each track."""
import os, struct, sys
P = sys.argv[1]; show = len(sys.argv) > 2
S, AT, PL, N, T = 0x4A8, 0x1B0, 0x4C, 8, 0x48
b = bytearray(open(P, 'rb').read()); n = len(b) // S
name = lambda i: b[i*S+8:i*S+40].split(b'\0')[0].decode('latin1')
time = lambda i, k: struct.unpack_from('<I', b, i*S+AT+k*PL+T)[0]
ident = lambda i: struct.unpack_from('<I', b, i*S+4)[0]
laps = dict(l.split() for l in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lap_ticks.txt')))
stock = [i for i in range(n) if ident(i) < 0x2000]
good = [i for i in stock if all(time(i, k) for k in range(N))]
fmt = lambda t: '%d:%05.2f' % (t // 3840, (t % 3840) / 64)
if show:
    for i in range(n): print(i, name(i), hex(ident(i)), [fmt(time(i, k)) for k in range(N)], [b[i*S+AT+k*PL:i*S+AT+k*PL+T].split(b'\0')[0].decode('latin1') for k in range(3)])
    sys.exit()
done = 0
for i in range(n):
    if i in stock: continue
    src = good[done % len(good)]; first = round(int(laps[name(i)]) * 0.92); t0 = time(src, 0)
    for k in range(N):
        place = bytearray(b[src*S+AT+k*PL:src*S+AT+(k+1)*PL])
        struct.pack_into('<I', place, T, round(time(src, k) * first / t0))
        b[i*S+AT+k*PL:i*S+AT+(k+1)*PL] = place
    done += 1
open(P, 'wb').write(b); print('%d ladders written' % done)
