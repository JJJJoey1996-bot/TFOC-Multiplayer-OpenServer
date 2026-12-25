import ctypes, os, struct, subprocess, time, json
from ctypes import wintypes

k32 = ctypes.windll.kernel32
k32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.OpenProcess.restype = wintypes.HANDLE

game = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries"
out_dir = r"<FOC_ROOT>\TFOC_RE_DB\evidence"
p = subprocess.Popen([os.path.join(game, "TFOC.exe"), "-windowed", "-resx=1280", "-resy=720"], cwd=game)
time.sleep(15)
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

gn_data, gn_num, _ = struct.unpack("<III", rd(0x19b1d20, 12))
gn_ptrs = struct.unpack("<" + "I" * gn_num, rd(gn_data, gn_num * 4))
gn_cache = {}
def gname(idx):
    if idx in gn_cache: return gn_cache[idx]
    if not (0 <= idx < gn_num): return ""
    ep = gn_ptrs[idx]
    if not ep: gn_cache[idx] = ""; return ""
    b = rd(ep + 8, 96)
    s = b.split(b"\x00", 1)[0].decode("ascii", "ignore") if b else ""
    gn_cache[idx] = s; return s

go_data, go_num, _ = struct.unpack("<III", rd(0x19B1D5C, 12))
allp = struct.unpack("<" + "I" * go_num, rd(go_data, go_num * 4))

names = [""] * go_num
outers = [0] * go_num
vts = [0] * go_num
for i, o in enumerate(allp):
    if not o: continue
    b = rd(o, 0x34)
    if not b: continue
    vt, nm_p = struct.unpack_from("<II", b, 0)
    vts[i] = vt
    names[i] = gname(nm_p >> 14)
    q = struct.unpack_from("<Q", b, 0x20)[0]
    oidx = (q >> 36) & 0x3FFFF
    if 0 < oidx <= go_num: outers[i] = allp[oidx - 1]

defaults = {names[i][9:]: o for i, o in enumerate(allp) if o and names[i].startswith("Default__")}

# 1. Inspect LIVE GEngine + LIVE NetDriver + Default__TDwNetDriver + Default__TcpNetDriver + Default__OnlineSubsystemDemonware strings!
eng = rdu32(0x019D1FDC)
live = {"GEngine": hex(eng)}
if eng:
    live["GEngine.bSmoothFrameRate_raw(+0x660)"] = hex(rdu32(eng + 0x660))
    live["GEngine.MaxSmoothedFrameRate(+0x664)"] = rdf32(eng + 0x664)
    live["GEngine.MinSmoothedFrameRate(+0x668)"] = rdf32(eng + 0x668)
    live["GEngine.MaxFPSInt(+0x590)"] = rdi32(eng + 0x590)
    live["GEngine.OnlineSubsystem(+0x65C)"] = hex(rdu32(eng + 0x65C))
    live["GEngine.Client(+0x??)"] = ""
    nd_def = defaults.get("NetDriver", 0)
    tdw_def = defaults.get("TDwNetDriver", 0)
    tcp_def = defaults.get("TcpNetDriver", 0)
    for label, o in [("Default__NetDriver", nd_def), ("Default__TDwNetDriver", tdw_def), ("Default__TcpNetDriver", tcp_def)]:
        if o:
            live[label] = {
                "addr": hex(o),
                "ConnectionTimeout(+0x50)": rdf32(o + 0x50),
                "InitialConnectTimeout(+0x54)": rdf32(o + 0x54),
                "KeepAliveTime(+0x58)": rdf32(o + 0x58),
                "RelevantTimeout(+0x5C)": rdf32(o + 0x5C),
                "SpawnPrioritySeconds(+0x60)": rdf32(o + 0x60),
                "ServerTravelPause(+0x64)": rdf32(o + 0x64),
                "MaxClientRate(+0x68)": rdi32(o + 0x68),
                "MaxInternetClientRate(+0x6C)": rdi32(o + 0x6C),
                "NetServerMaxTickRate(+0x70)": rdi32(o + 0x70),
                "bClampListenServerTickRate(+0x74)": hex(rdu32(o + 0x74)),
                "NetConnectionClassName(+0x120)": rdfstr(o + 0x120),
            }
    oss = rdu32(eng + 0x65C)
    if oss:
        live["OnlineSubsystemDemonware"] = {
            "addr": hex(oss),
            "ProfileDataFilename(+0x22C)": rdfstr(oss + 0x22C),
        }
    tp = defaults.get("TnProfileSettings", 0)
    if tp:
        live["Default__TnProfileSettings"] = {
            "addr": hex(tp),
            "CharacterCustomizationFilename(+0xA4)": rdfstr(tp + 0xA4),
            "AchievementMappings_num(+0x9C)": rdi32(tp + 0x9C),
            "CampaignMapOrder_num(+0xB8)": rdi32(tp + 0xB8),
            "EnableDevelopmentStore(+0xC0)": hex(rdu32(tp + 0xC0)),
        }
    # Dump ALL strings inside live OnlineSubsystemDemonware (+0x170..+0x380) & TnOnlinePlaylistManager & Default__TnStoreUnlockHelper!
    if oss:
        strs = {}
        for off in range(0x170, 0x380, 4):
            s = rdfstr(oss + off)
            if s and all(32 <= ord(c) < 127 for c in s) and len(s) >= 2:
                strs[f"+0x{off:X}"] = s
        live["OSS_strings"] = strs

# 2. Check live WorldInfo + Actor/Pawn NetUpdateFrequency defaults!
d = json.load(open(os.path.join(out_dir, "ue3_classes_dump.json"), encoding="utf-8"))
def prop_off(cn, pname):
    for p_ in d.get(cn, {}).get("props", []):
        if p_["name"] == pname: return p_["off"]
    return None

actor_def = defaults.get("Actor", 0)
pawn_def = defaults.get("Pawn", 0)
tnpawn_def = defaults.get("TnPawn", 0)
tnpp_def = defaults.get("TnPlayerPawn", 0)
actor_net = {}
for pname in ("NetUpdateFrequency", "NetPriority", "NetCullDistanceSquared", "NetTag", "MinNetUpdateFrequency", "bAlwaysRelevant", "bReplicateMovement", "bNetTemporary"):
    o = prop_off("Actor", pname)
    if o:
        actor_net[pname] = {
            "off": hex(o),
            "Actor": round(rdf32(actor_def + o), 3) if actor_def else None,
            "Pawn": round(rdf32(pawn_def + o), 3) if pawn_def else None,
            "TnPawn": round(rdf32(tnpawn_def + o), 3) if tnpawn_def else None,
            "TnPlayerPawn": round(rdf32(tnpp_def + o), 3) if tnpp_def else None,
        }
live["Actor_NetProps"] = actor_net

# 3. Check ALL strings inside live Config (GEngine->NetDriver? No, inspect Default__TnLoadProfileStatusMessageBox, Default__TnStoreUnlockHelper, Default__DemonwareKeyArchiveKeySet)
# Also dump ALL objects named *KeySet* or *Playlist* or *Store* or *Unlock* (just counts & names)
keysets = sorted(set(names[i] for i, o in enumerate(allp) if o and ("KeySet" in names[i] or "Teletraan" in names[i] or "LoadProfile" in names[i] or "LoadCustomChar" in names[i] or "StoreUnlock" in names[i])))
live["keyset_and_teletraan_objects"] = keysets[:80]

# Dump exact PlayerController / TnPlayerController / Actor / Pawn / SkeletalMeshComponent jitter/net props from ue3_classes_dump.json
# Also dump ALL props of TDwNetDriver & TcpNetDriver & TnOnlinePlaylistManager & TnLoadProfileStatusMessageBox
for cn in ("TDwNetDriver", "TcpNetDriver", "OnlineSubsystemDemonware", "TnPlayerReplicationInfo", "TnPlayerReplicationInfoSurvival", "TnGameReplicationInfoMultiplayer", "TnLoadProfileStatusMessageBox", "TnCustomCharacterOptions"):
    if cn in d:
        live[f"props_{cn}"] = [p_ for p_ in d[cn]["props"] if any(k in p_["name"].lower() for k in ("net", "tick", "rate", "time", "wait", "file", "save", "char", "unlock", "dlc", "store", "smooth", "jitter", "lag", "qos", "ping", "timeout", "retry", "delay", "profile", "key", "stats", "counter", "status", "msg", "max", "min", "freq", "prio", "error", "corr", "pos", "move", "interp", "sync", "server", "client", "peer", "host", "allow"))]

# Check ALL Default__ values for floats/ints inside Default__DemonwareLobbyService, Default__TnPlayerController (Wait: check ClientAdjustPosition / MaxPosError!)
pc_def = defaults.get("PlayerController", 0)
tpc_def = defaults.get("TnPlayerController", 0)
if pc_def:
    pc_net = {}
    for p_ in d.get("PlayerController", {}).get("props", []):
        if any(k in p_["name"].lower() for k in ("net", "err", "pos", "move", "smooth", "time", "rate", "freq", "update", "lag", "ack", "corr", "client", "server", "tick", "ping", "timeout")):
            off = p_["off"]
            if p_["type"] == "Float" and off < 0x800:
                pc_net[f"+0x{off:X} {p_['name']}"] = round(rdf32(pc_def + off), 5)
            elif p_["type"] == "Int" and off < 0x800:
                pc_net[f"+0x{off:X} {p_['name']}"] = rdi32(pc_def + off)
    live["PC_net_props"] = pc_net

# Also dump all Default__WorldInfo MaxPhysicsSubsteps / Physics / Time props!
wi_def = defaults.get("WorldInfo", 0)
if wi_def:
    wi_p = {}
    for p_ in d.get("WorldInfo", {}).get("props", []):
        if any(k in p_["name"].lower() for k in ("phys", "time", "step", "substep", "tick", "net", "rate", "fps", "frame", "gravity", "stall", "lag", "delta", "double")):
            off = p_["off"]
            if p_["type"] == "Float" and off < 0x800: wi_p[f"+0x{off:X} {p_['name']}"] = round(rdf32(wi_def + off), 5)
            elif p_["type"] == "Int" and off < 0x800: wi_p[f"+0x{off:X} {p_['name']}"] = rdi32(wi_def + off)
            elif p_["type"] == "Bool" and off < 0x800: wi_p[f"+0x{off:X} {p_['name']}"] = hex(rdu32(wi_def + off))
    live["WorldInfo_physics_time"] = wi_p

# Check TnCustomization / TnStoreUnlockHelper / TnDataProvider / Unlock strings in GObjects (count + sample Default__ values)
# Check ALL DemonwareStorageReaderWriter live strings / instances
open(os.path.join(out_dir, "live_domain_details.json"), "w", encoding="utf-8").write(json.dumps(live, indent=2))
print(json.dumps({k: live[k] for k in ("GEngine", "GEngine.MaxSmoothedFrameRate(+0x664)", "GEngine.MinSmoothedFrameRate(+0x668)", "GEngine.MaxFPSInt(+0x590)", "Default__NetDriver", "Default__TDwNetDriver", "Default__TcpNetDriver", "OnlineSubsystemDemonware", "Default__TnProfileSettings", "Actor_NetProps")}, indent=2))

k32.CloseHandle(h); p.terminate(); p.wait(timeout=5)
