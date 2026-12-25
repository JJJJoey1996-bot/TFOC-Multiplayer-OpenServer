import struct, re, subprocess, json, os

exe = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe"
dumpbin = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.43.34808\bin\Hostx64\x86\dumpbin.exe"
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
tname, tva, tvsz, trptr, trsz = next(s for s in secs if s[0] == ".text")
text = data[trptr:trptr + min(tvsz, trsz)]

# 1. Map ALL calls to 0x00F2C000 (Demonware initTask(buf, service_id)) in 0x00F21B00..0x00F28500!
# Pattern: `6A XX` (push imm8 service_id) or `68 XX XX 00 00` followed within 12 bytes by `E8 rel32` -> 0x00F2C000
def find_calls_to(target, start_va=0x00F21A00, end_va=0x00F28600):
    res = []
    s = max(0, start_va - tva); e = min(len(text), end_va - tva)
    for p in range(s, e - 5):
        if text[p] == 0xE8:
            rel = struct.unpack_from("<i", text, p + 1)[0]
            if tva + p + 5 + rel == target:
                res.append(tva + p)
    return res

def disasm_range(va, length=0x50):
    r = subprocess.run([dumpbin, "/DISASM:NOBYTES", f"/RANGE:{va},{va+length}", exe],
                       capture_output=True, text=True, errors="replace")
    return [l.strip() for l in r.stdout.splitlines() if re.match(r"^\s+[0-9A-Fa-f]{8}:", l)]

init_calls = find_calls_to(0x00F2C000)
print(f"initTask(0x00F2C000) calls in bd* region: {len(init_calls)}")
# Pair each with nearest bd*:: string VA after it!
rpc_addrs = []
for m in re.finditer(rb"bd(?:Counter|MatchMaking|TitleUtilities|Group|Stats|Storage|KeyArchive|Messaging|Friends|Presence|Content|Bandwidth|Marketing|ObjectStore|EventLog|CrossPlatform|Auth)[A-Za-z0-9_]*::[A-Za-z0-9_]+", data):
    s = m.group(0).decode("ascii")
    for sn, sva, vsz, rptr, rsz in secs:
        if rptr <= m.start() < rptr + rsz:
            va = sva + (m.start() - rptr)
            for xm in re.finditer(re.escape(struct.pack("<I", va)), text):
                rpc_addrs.append((tva + xm.start(), s))
                break
rpc_addrs.sort()

mapped = []
for ca in init_calls:
    ls = disasm_range(ca - 0x16, 0x20)
    # Grab push imm before call 00F2C000
    svc_match = None
    for l in reversed(ls):
        if f"{ca:08X}:" in l: continue
        m = re.search(r"push\s+([0-9A-Fa-f]+)h?\b", l)
        if m:
            svc_match = int(m.group(1), 16)
            break
    # Nearest RPC name after ca (within 0x200 bytes)
    name = next((s for a, s in rpc_addrs if ca <= a < ca + 0x220), "unknown")
    # Also find task_id passed right after or before (look for call 00F2B... or 00F1BE...)
    mapped.append({"call_va": hex(ca), "service_id": svc_match, "rpc": name})

# Group by service_id
by_svc = {}
for m in mapped:
    by_svc.setdefault(m["service_id"], []).append(f"{m['rpc']}@{m['call_va']}")
print("\n=== VERIFIED Demonware Service ID Map (from initTask 0x00F2C000) ===")
for sid in sorted(by_svc.keys(), key=lambda x: x if x is not None else 999):
    print(f"  svc={sid}: {by_svc[sid]}")
open(os.path.join(out_dir, "dw_service_map.json"), "w", encoding="utf-8").write(json.dumps(mapped, indent=2))

# 2. Check all calls to 0x00F21400 (task timeout / send?) & 0x00F2CFC0 (send/register task!)
# 3. Check 0x0085FD30 callers (Coalesced.ini loader!)
c_callers = find_calls_to(0x0085FD30, tva, tva + len(text))
print(f"\nCallers of Coalesced loader 0x0085FD30: {[hex(x) for x in c_callers]}")

# 4. Also check callers of 0x00F45E40 / 0x00F45FA0 / 0x00F45FC0 or bdQoS packet 0x0E!
# Search for `b.push(0x0E)` / `mov byte ptr ..., 0Eh` in 0x00F30000..0x00F50000
print("\n=== Demonware UDP STUN/NAT/QoS opcode constants near 0x00F44000..0x00F47000 ===")
for nm in ("bdIPDiscovery", "bdNATType", "bdQoS"):
    for m in re.finditer(nm.encode(), data):
        for sn, sva, vsz, rptr, rsz in secs:
            if rptr <= m.start() < rptr + rsz:
                va = sva + (m.start() - rptr)
                if "RDATA" in sn.upper() or sn == ".rdata":
                    pass
print("Done dw_service_map.")

# 5. Check SetThreadAffinityMask / SetProcessAffinityMask / timeBeginPeriod xrefs in TFOC.exe!
# Read IAT VAs from pe_info.json
pe_info = json.load(open(os.path.join(out_dir, "pe_info.json")))
for dll_sub, target_fn in [("KERNEL32", "SetThreadAffinityMask"), ("KERNEL32", "SetProcessAffinityMask"), ("WINMM", "timeBeginPeriod"), ("WINMM", "timeGetTime"), ("KERNEL32", "Sleep")]:
    for dll, fns in pe_info["imports"].items():
        if dll_sub.lower() in dll.lower() and target_fn in fns:
            # Scan IAT in data via pe headers
            opt = pe + 24
            imp_rva, _ = struct.unpack_from("<II", data, opt + 96 + 8)
            def rva2o(rva):
                for sn, sva, vsz, rptr, rsz in secs:
                    va = sva - ib
                    if va <= rva < va + max(vsz, rsz): return rptr + (rva - va)
                return None
            io = rva2o(imp_rva)
            while io:
                oft, _, _, nr, ft = struct.unpack_from("<IIIII", data, io)
                if not nr: break
                dname = data[rva2o(nr):data.find(b"\x00", rva2o(nr))].decode("ascii", "ignore")
                if dname.lower() == dll.lower():
                    idx = fns.index(target_fn)
                    iat_va = ib + ft + idx * 4
                    xr = [hex(tva + xm.start()) for xm in re.finditer(re.escape(struct.pack("<I", iat_va)), text)]
                    print(f"API {dll}!{target_fn} IAT={hex(iat_va)} xrefs({len(xr)}): {xr[:8]}")
                    break
                io += 20
