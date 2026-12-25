import struct

ini_p = r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Config\PC\Cooked\Coalesced.ini"
int_p = r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Localization\Cooked\PC\Coalesced.int"
r1 = open(ini_p, "rb").read()
r2 = open(int_p, "rb").read()
_, l1 = struct.unpack_from("<II", r1, 0)
_, l2 = struct.unpack_from("<II", r2, 0)
e1, e2 = r1[8:8+l1], r2[8:8+l2]

p1 = b"..\\..\\..\\TransGame\\Config\\PC\\Cooked\\PC-Trans"
p2 = b"..\\..\\..\\TransGame\\Localization\\PC\\Cooked\\"
k1 = bytes(e1[i] ^ p1[i] for i in range(len(p1)))
k2 = bytes(e2[i] ^ p2[i] for i in range(len(p2)))
print("k1:", k1)
print("k2:", k2)
print("k1 hex:", k1.hex())
print("k2 hex:", k2.hex())

# Notice Coalesced.ini XOR key in High Moon TFOC games is literally repeating ASCII string!
# Check e1[19:] vs Config\ and e2[19:] vs Localization\
for s in range(0, 10):
    print(f"test offset {s}: e1[{19+s}]^'C'={e1[19+s]^0x43:02X}")

# Search TFOC.exe for the actual key prefix derived from k1[19:29]!
exe = open(r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe", "rb").read()
for pat in [b"2039458", b"pseasdf", b"9458", b"2039", b"seas", b"j\x0f(", b"}p20", b"asdf"]:
    idx = exe.find(pat)
    if idx >= 0:
        print("EXE hit", pat, idx, exe[max(0,idx-16):idx+32])
# Try decoding file 0..2 using repeating k1[?] OR check periodicity of k1!
# Wait: compare k1[0..54] vs k2[0..52] against key!
for j in range(1, 20):
    print(f"k1[{j}]={k1[j]:02X} k2[{j}]={k2[j]:02X}")
print("k1[19:40]:", [chr(c) if 32<=c<127 else f"\\x{c:02x}" for c in k1[19:]])
print("k2[19:40]:", [chr(c) if 32<=c<127 else f"\\x{c:02x}" for c in k2[19:]])
# ALSO check if Coalesced.ini uses UTF-8/ANSI XOR starting from 0 OR from a known constant in `TFOC.exe`!
print("body0 len:", struct.unpack_from("<I", r1, 8+l1)[0], "body0[:40]:", r1[12+l1:12+l1+40])
print("body0_int len:", struct.unpack_from("<I", r2, 8+l2)[0], "body0_int[:40]:", r2[12+l2:12+l2+40])
