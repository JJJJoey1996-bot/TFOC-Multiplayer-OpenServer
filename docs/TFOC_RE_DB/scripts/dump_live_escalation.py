import ctypes, os, struct, subprocess, time, json
from ctypes import wintypes

k32 = ctypes.windll.kernel32
k32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.OpenProcess.restype = wintypes.HANDLE

game = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries"
out_dir = r"<FOC_ROOT>\TFOC_RE_DB\evidence"
p = subprocess.Popen([os.path.join(game, "TFOC.exe"), "ESC_Ark_BASE_m", "-windowed", "-resx=1280", "-resy=720"], cwd=game)
h = k32.OpenProcess(0x0410, False, p.pid)

def rd(addr, sz):
    if not addr or addr < 0x10000: return None
    buf = (ctypes.c_ubyte * sz)()
    n = ctypes.c_size_t(0)
    return bytes(buf) if k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, sz, ctypes.byref(n)) and n.value == sz else None
def rdu32(a): b = rd(a, 4); return struct.unpack("<I", b)[0] if b else 0
def rdi32(a): b = rd(a, 4); return struct.unpack("<i", b)[0] if b else 0
def rdf32(a): b = rd(a, 4); return struct.unpack("<f", b)[0] if b else 0.0
def rdfstr(a):
    b = rd(a, 12)
    if not b: return ""
    ptr, num, mx = struct.unpack("<III", b)
    if not ptr or num <= 0 or num > 256: return ""
    wb = rd(ptr, num * 2)
    if not wb: return ""
    return wb.decode("utf-16le", "ignore").rstrip("\x00")

def gn(idx):
    gd, gnum, _ = struct.unpack("<III", rd(0x19B1D20, 12))
    if not gd or idx >= gnum: return ""
    ep = rdu32(gd + idx * 4)
    if not ep: return ""
    b = rd(ep + 8, 96)
    return b.split(b"\x00", 1)[0].decode("ascii", "ignore") if b else ""
def oname(o):
    if not o or o < 0x10000 or o >= 0xFFF00000 or (o & 3): return ""
    b = rd(o + 4, 4); return gn(struct.unpack("<I", b)[0] >> 14) if b else ""

pc = cam = pi = pawn = wi = ge = 0
for t in range(30):
    time.sleep(1)
    if p.poll() is not None: break
    ge = rdu32(0x019D1FDC)
    pl = rdu32(ge + 0x428) if ge else 0
    lp = rdu32(pl) if pl else 0
    pc = rdu32(lp + 0x2C) if lp else 0
    wi = rdu32(pc + 0x0A4) if pc else 0
    pawn = rdu32(pc + 0x1D0) if pc else 0
    if pawn and t >= 5:
        time.sleep(2)
        break

d = json.load(open(os.path.join(out_dir, "ue3_classes_dump.json"), encoding="utf-8"))
def po(cn, pname):
    for pr in d.get(cn, {}).get("props", []):
        if pr["name"] == pname: return pr["off"]
    return None

snap = {
    "map": "ESC_Ark_BASE_m",
    "PC": hex(pc), "PC_name": oname(pc),
    "Pawn": hex(pawn), "Pawn_name": oname(pawn),
    "WorldInfo": hex(wi), "WorldInfo_name": oname(wi),
    "GEngine": hex(ge),
}

# Read live WorldInfo timing/physics/net
if wi:
    snap["live_WorldInfo"] = {
        "NetMode": "note: inspect +0x380..+0x520",
        "TimeDilation(+0x37C)": rdf32(wi + 0x37C),
        "TimeSeconds(+0x380)": rdf32(wi + 0x380),
        "DeltaSeconds(+0x38C)": rdf32(wi + 0x38C),
        "bPlayersOnly_flags(+0x1E0)": hex(rdu32(wi + 0x1E0)),
        "TimeStepSeconds(+0x458)": rdf32(wi + 0x458),
        "CameraTimeStepSeconds(+0x45C)": rdf32(wi + 0x45C),
        "DefaultGravityZ(+0x418)": rdf32(wi + 0x418),
        "MaxPhysicsDeltaTime(+0x508)": rdf32(wi + 0x508),
    }

# Read live Pawn & SkeletalMeshComponent!
if pawn:
    # Check MeshComponent on Pawn (scan Pawn props for "Mesh")
    mesh_off = po("Pawn", "Mesh")
    mesh = rdu32(pawn + mesh_off) if mesh_off else 0
    snap["live_Pawn"] = {
        "Role(+0x6E)": rd(pawn + 0x6E, 1)[0] if rd(pawn + 0x6E, 1) else None,
        "RemoteRole(+0x6D)": rd(pawn + 0x6D, 1)[0] if rd(pawn + 0x6D, 1) else None,
        "NetUpdateFrequency(+0x94)": rdf32(pawn + 0x94),
        "NetPriority(+0x98)": rdf32(pawn + 0x98),
        "CustomTimeDilation(+0x68)": rdf32(pawn + 0x68),
        "Mesh_off": hex(mesh_off) if mesh_off else None,
        "Mesh_ptr": hex(mesh),
        "Mesh_name": oname(mesh),
    }
    if mesh:
        mprops = {}
        for pr in d.get("SkeletalMeshComponent", {}).get("props", []):
            nm = pr["name"]
            if any(k in nm.lower() for k in ("anim", "tick", "phys", "skel", "mesh", "interp", "sync", "rate", "offset", "udp", "update", "joint", "bone", "root")):
                off = pr["off"]
                if off and off < 0x800:
                    if pr["type"] == "Float": mprops[f"+0x{off:X} {nm}"] = round(rdf32(mesh + off), 4)
                    elif pr["type"] == "Byte": mprops[f"+0x{off:X} {nm}"] = rd(mesh + off, 1)[0]
                    elif pr["type"] == "Bool": mprops[f"+0x{off:X} {nm}"] = hex(rdu32(mesh + off))
        snap["live_MeshComponent"] = mprops

# Read live GEngine + GameEngine->NamedNetDrivers (+0x6C4) + GObjects for KeySets / UnlockHelper / CustomChar / Profile!
go_data, go_num, _ = struct.unpack("<III", rd(0x19B1D5C, 12))
allp = struct.unpack("<" + "I" * go_num, rd(go_data, go_num * 4))

# Find Default__TnStoreUnlockHelper & dump StoreUnlockEntries count & sample entry size/strings!
su = next((o for o in allp if o and oname(o) == "Default__TnStoreUnlockHelper"), 0)
if su:
    sd, sn, sm = struct.unpack("<III", rd(su + 0x28, 12))
    snap["Default__TnStoreUnlockHelper"] = {"addr": hex(su), "data": hex(sd), "num": sn, "max": sm}
    if sd and sn > 0:
        sample = rd(sd, min(sn * 16, 256))
        snap["StoreUnlockEntries_hex_head"] = sample.hex()

# Find live DemonwareStorageReaderWriter, DemonwareKeyArchiveReaderWriter, DemonwareLobbyService!
for target in ("DemonwareStorageReaderWriter", "DemonwareKeyArchiveReaderWriter", "DemonwareLobbyService", "TnLoadProfileStatusMessageBox", "TnLoadCustomCharactersStatusMessageBox", "TnOnlinePlaylistManager"):
    insts = [o for o in allp if o and oname(o) == target and rdu32(o) != 0x1723070]
    snap[f"instances_{target}"] = [{"addr": hex(o), "vt": hex(rdu32(o))} for o in insts[:5]]
    if target == "DemonwareLobbyService" and insts:
        o = insts[0]
        snap["live_DemonwareLobbyService"] = {
            "DelayForNextLogin(+0x88)": rdf32(o + 0x88),
            "MaxReconnectInterval(+0x94)": rdf32(o + 0x94),
            "BandwidthTestingEnabled(+0x9C)": hex(rdu32(o + 0x9C)),
            "CheckConnectionStatusTimeout(+0xA0)": rdf32(o + 0xA0),
            "AutoConnectInitialState(+0x98)": gn(rdu32(o + 0x98) >> 14),
        }

# Check live ProcessAffinityMask of TFOC.exe & threads!
pmask, smask = ctypes.c_size_t(0), ctypes.c_size_t(0)
k32.GetProcessAffinityMask(h, ctypes.byref(pmask), ctypes.byref(smask))
snap["process_affinity_mask"] = hex(pmask.value)
snap["system_affinity_mask"] = hex(smask.value)

open(os.path.join(out_dir, "live_escalation_snapshot.json"), "w", encoding="utf-8").write(json.dumps(snap, indent=2))
print(json.dumps({k: snap[k] for k in ("map", "PC_name", "Pawn_name", "live_WorldInfo", "live_Pawn", "Default__TnStoreUnlockHelper", "live_DemonwareLobbyService", "process_affinity_mask", "system_affinity_mask") if k in snap}, indent=2))

k32.CloseHandle(h); p.terminate(); p.wait(timeout=5)
