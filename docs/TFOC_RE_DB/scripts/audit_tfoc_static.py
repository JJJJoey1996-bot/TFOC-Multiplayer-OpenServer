import struct, re, json, os

exe = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe"
coal = r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Config\PC\Cooked\Coalesced.ini"
out_dir = r"<FOC_ROOT>\TFOC_RE_DB\evidence"

# 1. Decode Coalesced.ini (try known High Moon XOR derivation from "..\\TransGame\\Config\\" header!)
raw = open(coal, "rb").read()
nfiles, flen0 = struct.unpack_from("<II", raw, 0)
print(f"Coalesced.ini size={len(raw)} u32[0]={nfiles} u32[1]={flen0}")
enc_name = raw[8:8+flen0]
print("enc_name bytes:", enc_name[:32])
# Try guessing plaintext prefix "..\\TransGame\\Config\\"
for prefix in [b"..\\..\\TransGame\\Config\\", b"..\\TransGame\\Config\\", b"TransGame\\Config\\", b"..\\..\\TransGame\\"]:
    if len(prefix) <= len(enc_name):
        key = bytes(enc_name[i] ^ prefix[i] for i in range(len(prefix)))
        print(f"prefix={prefix!r} -> xor={key!r}")

# Check exact ASCII/UTF-16 strings in TFOC.exe near "Coalesced"
data = open(exe, "rb").read()
for s in [b"Coalesced", b"Coalesced.ini", b"TransGame", b"Teletraan", b"Communicating",
          b"bdStorage", b"bdKeyArchive", b"bdStats", b"bdCounter", b"bdMatchMaking", b"bdGroup",
          b"bdMessaging", b"bdTitleUtilities", b"bdDML", b"bdQoS", b"bdNAT", b"bdIPDiscovery",
          b"MaxClientRate", b"NetServerMaxTickRate", b"bSmoothFrameRate", b"ClientAuthoritative",
          b"SmoothCorrection", b"MinSmoothedFrameRate", b"MaxSmoothedFrameRate",
          b"FPS=", b"FIXEDTIME", b"BENCHMARK", b"USEALLAVAILABLECORES", b"ONETHREAD",
          b"wfc2-pc-auth", b"wfc2-pc-lobby", b"hmstelemetry", b"demonware.net",
          b"Software\\Activision", b"DLC", b"Entitlement", b"UNLOCK", b"PhysX", b"APEX",
          b"CustomChar", b"transprofile", b"Saves", b"SaveData"]:
    ws = s.decode("ascii").encode("utf-16le")
    ha = [m.start() for m in re.finditer(re.escape(s), data, re.I)]
    hw = [m.start() for m in re.finditer(re.escape(ws), data, re.I)]
    if ha or hw:
        print(f"STR {s.decode():26s}: ascii={len(ha)} utf16={len(hw)}")

# Parse PE headers & imports
pe = struct.unpack_from("<I", data, 0x3C)[0]
mach, nsec, ts, _, _, opt_sz, chars = struct.unpack_from("<HHIIIHH", data, pe + 4)
opt = pe + 24
magic = struct.unpack_from("<H", data, opt)[0]
entry_rva = struct.unpack_from("<I", data, opt + 16)[0]
img_base = struct.unpack_from("<I", data, opt + 28)[0]
sz_img = struct.unpack_from("<I", data, opt + 56)[0]
dll_chars = struct.unpack_from("<H", data, opt + 70)[0]
laa = bool(chars & 0x0020)
aslr = bool(dll_chars & 0x0040)
dep = bool(dll_chars & 0x0100)

secs = []
for i in range(nsec):
    o = opt + opt_sz + i * 40
    nm = data[o:o+8].rstrip(b"\x00").decode("ascii", "ignore")
    vsz, va, rsz, rptr, _, _, _, _, schars = struct.unpack_from("<IIIIIIHHI", data, o + 8)
    secs.append({"name": nm, "va": hex(img_base + va), "vsize": vsz, "rsize": rsz, "rptr": hex(rptr), "chars": hex(schars)})

def rva_to_off(rva):
    for i in range(nsec):
        o = opt + opt_sz + i * 40
        vsz, va, rsz, rptr = struct.unpack_from("<IIII", data, o + 8)
        if va <= rva < va + max(vsz, rsz):
            return rptr + (rva - va)
    return None

def read_cstr(off):
    if off is None or off >= len(data): return ""
    e = data.find(b"\x00", off, off + 256)
    return data[off:e].decode("ascii", "ignore") if e >= 0 else ""

# Imports
imp_rva, imp_sz = struct.unpack_from("<II", data, opt + 96 + 8)
imp_off = rva_to_off(imp_rva)
imports = {}
while imp_off and imp_off + 20 <= len(data):
    oft, _, _, name_rva, ft = struct.unpack_from("<IIIII", data, imp_off)
    if not name_rva: break
    dll = read_cstr(rva_to_off(name_rva))
    fns = []
    t_off = rva_to_off(oft if oft else ft)
    while t_off and t_off + 4 <= len(data):
        v = struct.unpack_from("<I", data, t_off)[0]
        if not v: break
        if v & 0x80000000: fns.append(f"#{v & 0xFFFF}")
        else: fns.append(read_cstr(rva_to_off(v) + 2))
        t_off += 4
    imports[dll] = fns
    imp_off += 20

pe_info = {
    "machine": hex(mach), "timestamp": ts, "image_base": hex(img_base), "entry_va": hex(img_base + entry_rva),
    "size_of_image": sz_img, "characteristics": hex(chars), "dll_characteristics": hex(dll_chars),
    "LAA_4GB": laa, "ASLR": aslr, "DEP": dep, "sections": secs,
    "import_dll_count": len(imports), "imports": imports,
}
open(os.path.join(out_dir, "pe_info.json"), "w", encoding="utf-8").write(json.dumps(pe_info, indent=2))
print(f"\nPE: base={hex(img_base)} entry={hex(img_base+entry_rva)} LAA={laa} ASLR={aslr} DEP={dep} DLLs={len(imports)}")
for dll, fns in imports.items():
    if any(k in dll.lower() for k in ("wsock", "ws2", "dinput", "xinput", "d3d", "physx", "fmod", "bink", "steam", "winmm", "kernel", "user32", "advapi", "iphlp", "wininet", "winhttp", "ole32")):
        print(f"  {dll:20s} ({len(fns):3d}): {fns[:12]}")

# Find xrefs to 0x01511ED0 (60.0f constant used by GetMaxTickRate)
tva, trptr, trsz = img_base + struct.unpack_from("<I", data, opt + opt_sz + 12)[0], struct.unpack_from("<I", data, opt + opt_sz + 20)[0], struct.unpack_from("<I", data, opt + opt_sz + 16)[0]
text = data[trptr:trptr+trsz]
xr_60 = [hex(tva + m.start()) for m in re.finditer(re.escape(struct.pack("<I", 0x01511ED0)), text)]
print(f"\nRefs to 0x01511ED0 (60.0f) in .text ({len(xr_60)}): {xr_60}")

# Find interesting ASCII/UTF16 strings about Teletraan, Demonware timeouts, Save, Netcode, Jitter
hits_dw = []
for m in re.finditer(rb"bd[A-Z][A-Za-z0-9_]{3,40}\x00", data):
    s = m.group(0)[:-1].decode("ascii", "ignore")
    if s not in hits_dw and any(k in s for k in ("Storage", "KeyArchive", "Stats", "Counter", "MatchMaking", "DML", "QoS", "Title", "Friend", "Group", "Messag", "Auth", "Lobby", "NAT", "IPDisc", "Profile", "File", "Tag", "Content", "DLC", "Unlock", "Time")):
        hits_dw.append(s)
print(f"\nDemonware class/method strings ({len(hits_dw)}): {sorted(hits_dw)[:60]}")
open(os.path.join(out_dir, "dw_strings.json"), "w", encoding="utf-8").write(json.dumps(sorted(hits_dw), indent=2))

# Check key PC-port timing/thread/net APIs in imports
watch = ["timeBeginPeriod", "timeGetTime", "QueryPerformanceCounter", "QueryPerformanceFrequency", "GetTickCount",
         "Sleep", "SwitchToThread", "SetThreadAffinityMask", "SetProcessAffinityMask", "SetThreadPriority",
         "RaiseException", "VirtualAlloc", "HeapAlloc", "GlobalMemoryStatusEx", "CreateThread",
         "Direct3DCreate9", "Direct3DCreate9Ex", "XInputGetState", "DirectInput8Create",
         "gethostbyname", "getaddrinfo", "setsockopt", "ioctlsocket", "select", "WSAStartup"]
found_apis = {}
for dll, fns in imports.items():
    for fn in fns:
        if fn in watch:
            found_apis.setdefault(fn, []).append(dll)
print("\nKey imported APIs:", json.dumps(found_apis, indent=2))
