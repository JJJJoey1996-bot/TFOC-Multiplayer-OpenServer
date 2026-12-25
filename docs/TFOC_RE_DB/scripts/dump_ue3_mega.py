import ctypes, os, struct, subprocess, time, json
from ctypes import wintypes

k32 = ctypes.windll.kernel32
k32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.OpenProcess.restype = wintypes.HANDLE

game = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries"
out_dir = r"<FOC_ROOT>\TFOC_RE_DB\evidence"
p = subprocess.Popen([os.path.join(game, "TFOC.exe"), "-windowed", "-resx=1280", "-resy=720"], cwd=game)
time.sleep(16)
h = k32.OpenProcess(0x0410, False, p.pid)

def rd(addr, sz):
    if not addr or addr < 0x10000: return None
    buf = (ctypes.c_ubyte * sz)()
    n = ctypes.c_size_t(0)
    return bytes(buf) if k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, sz, ctypes.byref(n)) and n.value == sz else None
def rdu32(a): b = rd(a, 4); return struct.unpack("<I", b)[0] if b else 0
def rdf32(a): b = rd(a, 4); return struct.unpack("<f", b)[0] if b else 0.0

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
    gn_cache[idx] = s
    return s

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
    if 0 < oidx <= go_num:
        outers[i] = allp[oidx - 1]

# Build property type name map from known vtables
VT_TYPE = {
    0x1724A20: "Object",
    0x17256D0: "Struct",
    0x1724DC0: "Bool",
    0x17240B0: "Float",
    0x17217E8: "Array",
    0x1723EE0: "Int",
    0x1724BF0: "Byte",
    0x1724280: "Name",
    0x1721618: "Str",
    0x17258A0: "Delegate",
    0x1722658: "Function",
}

# Collect ALL UClass objects & Default__ objects
classes = {}
defaults = {}
for i, o in enumerate(allp):
    if not o: continue
    if vts[i] == 0x1723070:
        classes[names[i]] = (i, o)
    elif names[i].startswith("Default__"):
        defaults[names[i][9:]] = o

ptr_to_name = {o: names[i] for i, o in enumerate(allp) if o}
by_outer = {}
for i, o in enumerate(allp):
    if o and outers[i]:
        by_outer.setdefault(outers[i], []).append((i, o))

def dump_cls(cn, with_defaults=True):
    if cn not in classes: return None
    _, c = classes[cn]
    sup = rdu32(c + 0x28)
    d_obj = defaults.get(cn, 0)
    props = []
    funcs = []
    for i, o in by_outer.get(c, []):
        vt = vts[i]
        nm = names[i]
        tname = VT_TYPE.get(vt, "")
        if not tname: continue
        b = rd(o, 0x80)
        if not b: continue
        if tname == "Function":
            cp = 0
            for off in (0x68, 0x6C, 0x64, 0x70, 0x5C, 0x60):
                w = struct.unpack_from("<I", b, off)[0]
                if 0x00401000 <= w < 0x01360000:
                    cp = w; break
            funcs.append({"name": nm, "obj": hex(o), "func_va": hex(cp) if cp else None})
        else:
            u30 = struct.unpack_from("<I", b, 0x30)[0]
            off = u30 >> 20
            rec = {"off": off, "off_hex": f"0x{off:X}", "name": nm, "type": tname}
            if with_defaults and d_obj and off < 0x1000:
                if tname == "Float":
                    rec["default"] = round(rdf32(d_obj + off), 6)
                elif tname == "Int":
                    rec["default"] = struct.unpack("<i", rd(d_obj + off, 4))[0] if rd(d_obj + off, 4) else None
                elif tname == "Bool":
                    rec["default_u32"] = hex(rdu32(d_obj + off))
                elif tname == "Byte":
                    bb = rd(d_obj + off, 1)
                    rec["default"] = bb[0] if bb else None
                elif tname == "Name":
                    np = rdu32(d_obj + off)
                    rec["default"] = gname(np >> 14) if np else ""
                elif tname == "Array":
                    arr = rd(d_obj + off, 12)
                    if arr:
                        ad, an, am = struct.unpack("<III", arr)
                        rec["default_num"] = an
            props.append(rec)
    props.sort(key=lambda x: (x["off"], x["name"]))
    funcs.sort(key=lambda x: x["name"])
    return {
        "class": cn, "addr": hex(c), "super": ptr_to_name.get(sup, ""),
        "default_obj": hex(d_obj) if d_obj else None,
        "default_vt": hex(rdu32(d_obj)) if d_obj else None,
        "props": props, "funcs": funcs
    }

# Target groups
core_targets = [
    # Engine / FPS / Tick / GC / Window
    "Engine", "GameEngine", "GameViewportClient", "WorldInfo", "Actor", "Controller",
    "PlayerController", "HmPlayerController", "TnPlayerController",
    # Netcode / Replication / P2P / Lag Comp / Jitter
    "NetDriver", "IpNetDriver", "TcpNetDriver", "NetConnection", "IpConnection", "Channel", "ActorChannel",
    "SavedMove", "PlayerReplicationInfo", "GameReplicationInfo", "TnPlayerReplicationInfo", "TnGameReplicationInfo",
    "Pawn", "HmPawn", "TnPawn", "TnPlayerPawn", "SkeletalMeshComponent", "MeshComponent", "PrimitiveComponent",
    "RB_BodyInstance", "PhysicsAssetInstance", "AnimNodeSlot", "SkelControlBase",
    "TnVehicle", "TnCarForm", "TnFlyingForm", "TnTurret",
    # Online / Demonware / Save / Teletraan / Profile / Unlock / DLC
    "OnlineSubsystem", "OnlineSubsystemCommonImpl", "OnlineSubsystemDemonware", "OnlineGameInterfaceImpl",
    "OnlinePlayerInterfaceImpl", "OnlineStatsRead", "OnlineStatsWrite", "OnlineProfileSettings",
    "HmProfileSettings", "TnProfileSettings", "TnOnlineSubsystem", "HmOnlineSubsystem",
    "TnMarketplace", "TnCustomization", "TnCustomChar", "TnDataStore_MenuItems",
    "TnTeletraan", "TnProgression", "TnUnlock", "GameInfo", "TnGameInfo", "HmGameInfo",
]

# Also discover ALL classes matching keywords!
kw = ("NetDriver", "NetConnection", "IpNet", "IpConn", "SavedMove", "Unlock", "Teletraan", "Profile",
      "Save", "CustomChar", "Customization", "Progression", "Store", "Market", "Entitlement",
      "DLC", "Demonware", "OnlineSubsystem", "KeyArchive", "Storage", "Stats", "Counter",
      "Playlist", "Loadout", "Challenge", "Perk", "Ability", "WeaponUnlock", "XP", "Rank",
      "Prestige", "Escalation", "ReplicationInfo", "Lag", "Interp", "Smoother", "Network",
      "Match", "Session", "Lobby", "Party", "Voice", "Telemetry", "Hotfix", "Title")
discovered = sorted([cn for cn in classes if any(k.lower() in cn.lower() for k in kw)])

full_set = sorted(set(core_targets) | set([cn for cn in discovered if any(p in cn for p in ("Online", "Demonware", "NetDriver", "NetConnection", "IpNet", "IpConn", "Profile", "Teletraan", "Unlock", "CustomChar", "Progression", "Escalation", "ReplicationInfo", "Playlist", "Loadout", "Prestige", "Entitlement", "Save", "Storage", "KeyArchive", "Marketplace", "SavedMove", "GameEngine", "WorldInfo"))]))

dumps = {}
for cn in full_set:
    d = dump_cls(cn, with_defaults=True)
    if d: dumps[cn] = d

open(os.path.join(out_dir, "ue3_classes_dump.json"), "w", encoding="utf-8").write(json.dumps(dumps, indent=2))
open(os.path.join(out_dir, "ue3_discovered_classes.json"), "w", encoding="utf-8").write(json.dumps({"total_classes": len(classes), "total_objects": go_num, "total_names": gn_num, "matched": discovered}, indent=2))

# Also dump live GEngine defaults & NetDriver config values!
eng = rdu32(0x019D1FDC)
eng_info = {"GEngine_ptr": hex(eng), "vtable": hex(rdu32(eng)) if eng else None}
if eng:
    for off in (0x588, 0x58C, 0x590, 0x594, 0x65C, 0x660, 0x664, 0x668, 0x66C, 0x670, 0x674, 0x678, 0x67C, 0x680):
        eng_info[f"+0x{off:X}"] = {"u32": hex(rdu32(eng+off)), "f32": round(rdf32(eng+off), 4)}
open(os.path.join(out_dir, "live_engine_snapshot.json"), "w", encoding="utf-8").write(json.dumps(eng_info, indent=2))

# Dump ALL Default__IpNetDriver / Default__GameEngine / Default__WorldInfo / Default__OnlineSubsystemDemonware key summary
print(f"Total GObjects={go_num}, GNames={gn_num}, UClasses={len(classes)}, Dumped={len(dumps)}, MatchedKW={len(discovered)}")
print("Sample matched classes:", discovered[:60])

# Also search GNames for Teletraan / Communicating / Unlock / MaxClientRate / NetServerMaxTickRate / SmoothCorrection
interesting_names = [gname(i) for i in range(gn_num) if any(k in gname(i).lower() for k in ("teletraan", "communicat", "unlock", "customchar", "keyarchive", "saveslot", "profile", "dlc", "entitle", "maxclientrate", "netservermaxtickrate", "clientside", "authoritative", "smoothcorrection", "netupdatefreq", "prestige", "escalation", "transprofile", "mp_save"))]
open(os.path.join(out_dir, "interesting_gnames.json"), "w", encoding="utf-8").write(json.dumps(sorted(set(interesting_names)), indent=2))
print(f"Interesting GNames: {len(set(interesting_names))}")

k32.CloseHandle(h)
p.terminate()
p.wait(timeout=5)
