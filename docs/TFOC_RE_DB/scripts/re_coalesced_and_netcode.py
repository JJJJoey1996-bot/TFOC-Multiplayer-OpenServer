import struct, re, subprocess, os, json

exe = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe"
dumpbin = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.43.34808\bin\Hostx64\x86\dumpbin.exe"
coal = r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Config\PC\Cooked\Coalesced.ini"
out_dir = r"<FOC_ROOT>\TFOC_RE_DB\evidence"

data = open(exe, "rb").read()
pe = struct.unpack_from("<I", data, 0x3C)[0]
nsec = struct.unpack_from("<H", data, pe + 6)[0]
opt_sz = struct.unpack_from("<H", data, pe + 20)[0]
ib = struct.unpack_from("<I", data, pe + 24 + 28)[0]
secs = []
for i in range(nsec):
    o = pe + 24 + opt_sz + i * 40
    nm = data[o:o+8].rstrip(b"\x00").decode()
    vsz, va, rsz, rptr = struct.unpack_from("<IIII", data, o + 8)
    secs.append((nm, ib + va, vsz, rptr, rsz))

def off_to_va(off):
    for _, sva, vsz, rptr, rsz in secs:
        if rptr <= off < rptr + rsz: return sva + (off - rptr)
    return 0
tname, tva, tvsz, trptr, trsz = next(s for s in secs if s[0] == ".text")
text = data[trptr:trptr + min(tvsz, trsz)]

def disasm_range(va, length=0x100):
    r = subprocess.run([dumpbin, "/DISASM:NOBYTES", f"/RANGE:{va},{va+length}", exe],
                       capture_output=True, text=True, errors="replace")
    return [l for l in r.stdout.splitlines() if re.match(r"^\s+[0-9A-Fa-f]{8}:", l)]

# 1. Inspect 0x008B7E40 (Coalesced.ini parser) and check XOR cipher key in Coalesced.ini!
print("=== 0x008B7E40 (Coalesced.ini loader) ===")
for l in disasm_range(0x008B7E40, 0x160): print(l)

# 2. Disasm MaxClientRate / NetServerMaxTickRate (0x00A98500..0x00A98690)
print("\n=== UIpNetDriver MaxClientRate / NetServerMaxTickRate (0x00A98510..0x00A98680) ===")
for l in disasm_range(0x00A98510, 0x170): print(l)

# 3. Disasm FPS= (0x00BB6450..0x00BB6530) & ONETHREAD/BENCHMARK (0x00B76D20..0x00B76E50)
print("\n=== FPS= / BENCHMARKSECONDS= (0x00BB6450..0x00BB6530) ===")
for l in disasm_range(0x00BB6450, 0xE0): print(l)

print("\n=== BENCHMARK / ONETHREAD (0x00B76D20..0x00B76E50) ===")
for l in disasm_range(0x00B76D20, 0x130): print(l)

# 4. Categorize the 17 refs to 0x01511ED0 (60.0f)
print("\n=== 17 refs to 0x01511ED0 (60.0f) ===")
for a in [0x465997, 0x52f38f, 0x52f3cb, 0x52f4a3, 0x75f0d7, 0x75f0ea, 0x8561cc, 0x856208, 0x8562e2, 0x8563ce, 0x99dd15, 0x99dd28, 0x99dd8a, 0x99de27, 0xbb97a7, 0xc33b20, 0xc45b52]:
    ls = disasm_range(a - 0x0C, 0x24)
    print(f"  -- {hex(a)} -- " + " | ".join(l.strip() for l in ls[:5]))

# 5. Find exact Demonware RPC strings & xrefs (bdStorage, bdKeyArchive, bdStats, bdCounter, bdGroup, bdMessaging, bdTitleUtilities)
print("\n=== Demonware RPC service strings ===")
for m in re.finditer(rb"bd(?:Storage|KeyArchive|Stats|Counter|Group|Messaging|TitleUtilities|MatchMaking|Friends|QoS|NATTravClient|IPDiscovery)::[A-Za-z0-9_]+", data):
    s = m.group(0).decode("ascii")
    va = off_to_va(m.start())
    xr = [hex(tva + x.start()) for x in re.finditer(re.escape(struct.pack("<I", va)), text)]
    print(f"  {s:48s} str={hex(va)} xrefs={xr[:4]}")
