import struct, re, subprocess, os, json, zipfile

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

def off_to_va(off):
    for _, sva, vsz, rptr, rsz in secs:
        if rptr <= off < rptr + rsz: return sva + (off - rptr)
    return 0
tname, tva, tvsz, trptr, trsz = next(s for s in secs if s[0] == ".text")
text = data[trptr:trptr + min(tvsz, trsz)]

def find_str_xrefs(needle, wide=False, max_hits=10):
    pat = needle.encode("utf-16le") if wide else needle.encode("ascii")
    out = []
    for m in re.finditer(re.escape(pat), data):
        va = off_to_va(m.start())
        ctx = data[max(0, m.start()-16):m.start()+len(pat)+48]
        xr = [hex(tva + x.start()) for x in re.finditer(re.escape(struct.pack("<I", va)), text)]
        if xr or max_hits <= 3:
            out.append({"str_va": hex(va), "xrefs": xr[:8], "ctx": repr(ctx[:80])})
        if len(out) >= max_hits: break
    return out

def disasm_range(va, length=0xC0):
    r = subprocess.run([dumpbin, "/DISASM:NOBYTES", f"/RANGE:{va},{va+length}", exe],
                       capture_output=True, text=True, errors="replace")
    return [l for l in r.stdout.splitlines() if re.match(r"^\s+[0-9A-Fa-f]{8}:", l)]

# 1. Coalesced.ini string & decryptor!
print("=== Coalesced.ini xrefs ===")
c_xr = find_str_xrefs("Coalesced.ini", wide=False)
print(c_xr)
c_xrw = find_str_xrefs("Coalesced", wide=True)
print("wide:", c_xrw)
# Also search for key decryption loop near Coalesced.ini or ".." / xor!
for k in ("MaxClientRate", "NetServerMaxTickRate", "SmoothCorrection", "FPS=", "BENCHMARK", "ONETHREAD"):
    print(f"STR {k} (w): {find_str_xrefs(k, wide=True, max_hits=3)}")

# Dump ALL ASCII Demonware / bd* / Teletraan / CustomChar / Entitlement / Unlock context strings
interesting_ascii = {}
for label, pat in [
    ("bd_storage", rb"[\x20-\x7E]{0,30}bdStorage[\x20-\x7E]{0,60}"),
    ("bd_keyarchive", rb"[\x20-\x7E]{0,30}bdKeyArchive[\x20-\x7E]{0,60}"),
    ("bd_stats", rb"[\x20-\x7E]{0,30}bdStats[\x20-\x7E]{0,60}"),
    ("bd_counter", rb"[\x20-\x7E]{0,30}bdCounter[\x20-\x7E]{0,60}"),
    ("bd_mm", rb"[\x20-\x7E]{0,30}bdMatchMaking[\x20-\x7E]{0,60}"),
    ("bd_qos", rb"[\x20-\x7E]{0,30}bdQoS[\x20-\x7E]{0,60}"),
    ("bd_group", rb"[\x20-\x7E]{0,30}bdGroup[\x20-\x7E]{0,60}"),
    ("bd_msg", rb"[\x20-\x7E]{0,30}bdMessaging[\x20-\x7E]{0,60}"),
    ("bd_title", rb"[\x20-\x7E]{0,30}bdTitleUtilities[\x20-\x7E]{0,60}"),
    ("entitlement", rb"[\x20-\x7E]{0,20}Entitlement[\x20-\x7E]{0,40}"),
    ("customchar", rb"[\x20-\x7E]{0,20}CustomChar[\x20-\x7E]{0,40}"),
    ("unlock", rb"[\x20-\x7E]{0,20}Unlock[\x20-\x7E]{0,40}"),
    ("demonware_url", rb"[\x20-\x7E]{0,20}demonware\.net[\x20-\x7E]{0,30}"),
]:
    vals = sorted(set(m.group(0).decode("ascii", "ignore") for m in re.finditer(pat, data)))
    interesting_ascii[label] = vals[:50]
    print(f"  {label:16s}: {len(vals)} unique (sample: {vals[:3]})")

# Check UTF-16 "Communicating" / "Teletraan" / "Coalesced" / "DLC" / "UNLOCK"
interesting_wide = {}
for label, kw in [("teletraan", "Teletraan"), ("communicating", "Communicating"), ("dlc", "DLC"), ("unlock", "Unlock"), ("fps", "FrameRate"), ("net", "NetSpeed"), ("transprofile", "transprofile")]:
    pat = re.compile(rb"(?:[\x20-\x7E]\x00){0,25}" + re.escape(kw.encode("utf-16le")) + rb"(?:[\x20-\x7E]\x00){0,45}", re.I)
    vals = sorted(set(m.group(0).decode("utf-16le", "ignore") for m in pat.finditer(data)))
    interesting_wide[label] = vals[:50]
    print(f"  W:{label:14s}: {len(vals)} unique (sample: {vals[:3]})")

open(os.path.join(out_dir, "tfoc_strings_categorized.json"), "w", encoding="utf-8").write(json.dumps({"ascii": interesting_ascii, "wide": interesting_wide}, indent=2))

# Disassemble Coalesced loader if xref found!
for item in c_xr + c_xrw:
    for xa in item["xrefs"][:2]:
        va = int(xa, 16)
        print(f"\n=== Disasm near Coalesced xref {hex(va)} ===")
        for l in disasm_range(va - 0x40, 0x100): print(l)

# Check original TFOC.exe LAA flag in backup zip (if present)
bak = r"<FOC_ROOT>\TRANSFORMERS.Fall.of.Cybertron原版备份.zip"
if os.path.exists(bak):
    try:
        with zipfile.ZipFile(bak) as zf:
            names = [n for n in zf.namelist() if n.lower().endswith("tfoc.exe")]
            if names:
                with zf.open(names[0]) as f:
                    hdr = f.read(4096)
                pe2 = struct.unpack_from("<I", hdr, 0x3C)[0]
                chars2 = struct.unpack_from("<H", hdr, pe2 + 22)[0]
                print(f"\nBackup original {names[0]}: Characteristics=0x{chars2:04X}, LAA_4GB={bool(chars2 & 0x20)}")
    except Exception as e:
        print("Backup zip check err:", e)
