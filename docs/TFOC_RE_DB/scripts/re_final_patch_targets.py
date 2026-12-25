import ctypes
import json
import os
import re
import struct
import subprocess
import time
from ctypes import wintypes

EXE = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe"
DUMPBIN = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.43.34808\bin\Hostx64\x86\dumpbin.exe"
OUT = r"<FOC_ROOT>\TFOC_RE_DB\evidence\final_patch_targets.json"

data = open(EXE, "rb").read()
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

def dis(s, e):
    r = subprocess.run([DUMPBIN, "/DISASM:NOBYTES", f"/RANGE:0x{s:X},0x{e:X}", EXE], capture_output=True, text=True, errors="replace")
    return [l.strip() for l in r.stdout.splitlines() if re.match(r"^\s+[0-9A-Fa-f]{8}:", l)]

# 1. Static: check bdKeyArchive::write/read result deserialization + bdStorage::getPublisherFile/getFile result deserialization
# Check xrefs to bdFileData / bdStorage / bdKeyArchive in OnlineSubsystemDemonware (UnrealScript native wrappers!)
# And disassemble 0x0054D990 (IsAlternateCharacterLockedForDLC), 0x00F2CFC0 (sendTask), 0x00F21400 callers
# Search SteamApps IAT slot: find import thunk calling SteamApps
static_dis = {
    "IsAlternateCharacterLockedForDLC_0x54D990": dis(0x0054D990, 0x0054DA00),
    "bdKeyArchive_read_start_0xF24A10": dis(0x00F24A10, 0x00F24A90),
    "OneFrameThreadLag_0x6F4260": dis(0x006F4260, 0x006F4320),
}

# Find all RTTI / vtable strings for bdTaskResult / bdFileData / bdKeyArchive / bdCounter / bdStats / bdStorage
# Look for ".?AVbd" in .data/.rdata!
rtti = sorted(set(m.group(0).decode("ascii", "ignore") for m in re.finditer(rb"\.\?AVbd[A-Za-z0-9_]+@@", data)))
print("bd RTTI classes:", len(rtti), rtti[:40])

# Search for bdKeyArchive::deserialize or bdKeyValuePair or similar
def find_str_xrefs_ascii(s):
    out = []
    tva, tvsz, trptr, trsz = next((x[1], x[2], x[3], x[4]) for x in secs if x[0] == ".text")
    text = data[trptr:trptr + min(tvsz, trsz)]
    for m in re.finditer(re.escape(s.encode("ascii")), data):
        va = 0
        for _, sva, vsz, rptr, rsz in secs:
            if rptr <= m.start() < rptr + rsz:
                va = sva + (m.start() - rptr)
                break
        if va:
            xr = [hex(tva + x.start()) for x in re.finditer(re.escape(struct.pack("<I", va)), text)]
            if xr:
                out.append({"str_va": hex(va), "xrefs": xr[:6]})
    return out

# Check Demonware RTTI vtables -> find ::deserialize method on bdFileData / bdKeyValue / bdCounterValue / bdStatsInfo / bdPublisherFile!
dw_deser_strs = sorted(set(m.group(0).decode("ascii", "ignore") for m in re.finditer(rb"bd[A-Za-z0-9_]+::deserialize", data)))
print("bd ::deserialize strings:", dw_deser_strs)

# Disasm every bd*::deserialize we care about!
for fn in ("bdKeyValuePair::deserialize", "bdFileInfo::deserialize", "bdFileData::deserialize", "bdCounterValue::deserialize", "bdStorageFileData::deserialize", "bdKeyArchive::deserialize", "bdFile::deserialize"):
    if fn in dw_deser_strs:
        xr = find_str_xrefs_ascii(fn)
        if xr and xr[0]["xrefs"]:
            xv = int(xr[0]["xrefs"][0], 16)
            static_dis[f"{fn}_{hex(xv)}"] = dis(xv - 0x60, xv + 0x50)

# Find all occurrences of "DLC" or "IsLocked" or "GetDLC" or "PublisherFile" in RTTI/strings
rtti_dlc = [s for s in rtti if any(k in s.lower() for k in ("key", "stor", "file", "count", "stat", "arch", "pub"))]
print("bd relevant RTTI:", rtti_dlc)

# Find SteamApps() thunk in TFOC.exe via import table
r_imp = subprocess.run([DUMPBIN, "/IMPORTS:steam_api.dll", EXE], capture_output=True, text=True, errors="replace")
steam_imp = r_imp.stdout

# Live check of UBoolProperty BitMasks, offsets, and TnDataProvider_* instances
k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
k32.OpenProcess.restype = wintypes.HANDLE
k32.ReadProcessMemory.argtypes = [wintypes.HANDLE, wintypes.LPCVOID, wintypes.LPVOID, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.ReadProcessMemory.restype = wintypes.BOOL
k32.CloseHandle.argtypes = [wintypes.HANDLE]

def rm(h, addr, sz):
    b = (ctypes.c_char * sz)()
    n = ctypes.c_size_t(0)
    return bytes(b[:n.value]) if k32.ReadProcessMemory(h, ctypes.c_void_p(addr), b, sz, ctypes.byref(n)) else None

def ru32(h, a):
    b = rm(h, a, 4)
    return struct.unpack("<I", b)[0] if b and len(b) == 4 else 0

def ru64(h, a):
    b = rm(h, a, 8)
    return struct.unpack("<Q", b)[0] if b and len(b) == 8 else 0

def rf32(h, a):
    b = rm(h, a, 4)
    return struct.unpack("<f", b)[0] if b and len(b) == 4 else 0.0

def valid_b(p): return 0x10000 <= p < 0xFFF00000

p = subprocess.Popen([EXE], cwd=os.path.dirname(EXE))
h = None
live_out = {}
try:
    h = k32.OpenProcess(0x0410, False, p.pid)
    t0 = time.time()
    while time.time() - t0 < 25:
        if valid_b(ru32(h, 0x019D1FDC)) and ru32(h, 0x019B1D5C + 4) > 50000:
            break
        time.sleep(0.5)
    time.sleep(2.5)
    gn_d, gn_n = ru32(h, 0x019B1D20), ru32(h, 0x019B1D24)
    go_d, go_n = ru32(h, 0x019B1D5C), ru32(h, 0x019B1D60)
    objs = struct.unpack(f"<{go_n}I", rm(h, go_d, go_n * 4))

    def gn(idx):
        if idx >= gn_n: return ""
        e = ru32(h, gn_d + idx * 4)
        if not valid_b(e): return ""
        raw = rm(h, e + 8, 96) or b""
        return raw.split(b"\x00", 1)[0].decode("ascii", "ignore")

    def on(o):
        return gn(ru32(h, o + 4) >> 14) if valid_b(o) else ""

    # Inspect UObject of Default__PlayerInput + Default__TnProfileSettings to find exact BitMask field of UBoolProperty
    # In dump_ue3_mega, let's scan Children offset on UClass `PlayerInput`!
    wanted_cls = {"PlayerInput", "HmPlayerInput", "TnPlayerInput", "UIInteraction", "HmStatisticsPublisherHttp",
                  "TnProfileSettings", "TnDataProvider_OnlinePlaylist", "TnDataProvider_Weapon",
                  "TnDataProvider_Part", "TnDataProvider_ArmorSet", "TnDataProvider_MapInfo",
                  "TnDataProvider_CustomizationItem", "TnDataProvider_DlcItem", "OnlineSubsystemDemonware"}
    cls_objs = {}
    for o in objs:
        if valid_b(o) and ru32(h, o) == 0x01723070:
            nm = on(o)
            if nm in wanted_cls:
                cls_objs[nm] = o

    # Dump UClass header of PlayerInput (+0x20..+0x60) to find exact Children offset
    pi_cls = cls_objs.get("PlayerInput", 0)
    if pi_cls:
        live_out["PlayerInput_cls_hdr"] = {hex(off): f"0x{ru32(h, pi_cls + off):08x} ({on(ru32(h, pi_cls + off))})" for off in range(0x20, 0x64, 4)}

    # Walk properties via by_outer (exact High Moon UE3 technique from dump_ue3_mega.py!)
    prop_vts = {0x01721618, 0x017217E8, 0x01722658, 0x01723EE0, 0x017240B0, 0x01724280, 0x01724A20, 0x01724BF0, 0x01724DC0, 0x017256D0, 0x017258A0}
    by_outer = {}
    for o in objs:
        if not valid_b(o): continue
        oi = (ru64(h, o + 0x20) >> 36) & 0x3FFFF
        if 0 < oi <= go_n:
            by_outer.setdefault(objs[oi - 1], []).append(o)

    def walk_props(cobj):
        out = []
        for cur in by_outer.get(cobj, []):
            vt = ru32(h, cur)
            nm = on(cur)
            if vt in prop_vts and vt != 0x01722658:
                off = ru32(h, cur + 0x30) >> 20
                rec = {"name": nm, "off": hex(off), "vt": hex(vt)}
                if vt == 0x01724DC0: # BoolProperty
                    rec["words"] = {hex(wo): hex(ru32(h, cur + wo)) for wo in range(0x30, 0x70, 4)}
                out.append(rec)
        return out

    live_out["props"] = {}
    for nm, co in sorted(cls_objs.items()):
        pr = walk_props(co)
        # Filter high-signal props
        filt = [x for x in pr if any(k in x["name"].lower() for k in ("smooth", "dlc", "lock", "visible", "dev", "dead", "enab", "store", "bind", "mouse", "alt"))]
        if filt:
            live_out["props"][nm] = filt

    # Also search ALL UObjects for `TnDataProvider_OnlinePlaylist`, `ShockwaveGun`, `RetroScopedPistol`, `ScoutArmorSet7`, `Default__TnPlayerInput`
    # Check raw words +0x28..+0x120 of DeathmatchPlaylistData vs CivilWarPlaylistData to spot VisibleInMenu!
    pl_map = {}
    for o in objs:
        if not valid_b(o): continue
        nm = on(o)
        if nm in ("CivilWarPlaylistData", "DeathmatchPlaylistData", "ConquestPlaylistData", "PowerStrugglePlaylistData", "CaptureTheFlagPlaylistData", "HeadHunterPlaylistData", "SurvivalPlaylistData"):
            pl_map[nm] = {"addr": hex(o), "words_28_80": [hex(ru32(h, o + k)) for k in range(0x28, 0x80, 4)]}
        elif nm in ("ShockwaveGun", "RetroScopedPistol", "ScoutArmorSet7"):
            pl_map[nm] = {"addr": hex(o), "words_28_90": [hex(ru32(h, o + k)) for k in range(0x28, 0x90, 4)]}
    live_out["instances"] = pl_map

    # Also check ALL UFunction objects matching IsDLC / Locked / Installed / Entitlement / BuyDLC
    dlc_funcs = []
    for o in objs:
        if not valid_b(o) or ru32(h, o) != 0x01722658: continue
        nm = on(o)
        if any(k in nm.lower() for k in ("dlc", "lockedfor", "unlockstore", "unlockall", "optionisunlocked", "nonpurchased", "isitemunlocked")):
            oi = (ru64(h, o + 0x20) >> 36) & 0x3FFFF
            onm = on(objs[oi - 1]) if 0 < oi <= go_n else ""
            dlc_funcs.append({"name": nm, "outer": onm, "obj": hex(o), "func_va": hex(ru32(h, o + 0x68))})
    live_out["dlc_funcs"] = dlc_funcs

    # Inspect Default__TnPlayerInput KbdBindings stride by checking first 4 FString pointers
    d_tpi = next((o for o in objs if valid_b(o) and on(o) == "Default__TnPlayerInput"), 0)
    if d_tpi:
        kb_d, kb_n = ru32(h, d_tpi + 0x204), ru32(h, d_tpi + 0x208)
        kb_entries = []
        # In raw0_128: stride looks like 0x14 (20 bytes)! Check:
        # 0x00: FName(8B) [00 40 5c 21 00...]? Wait: 0x00: u32 packed_name(0x215c4000) | 0x04: ptr(0x1b86fc00) | 0x08: num(0x1c) | 0x0C: max(0x1c) | 0x10: flags(0)
        # Stride = 0x14 (20 bytes)!
        for i in range(kb_n):
            base = kb_d + i * 20
            nm_packed = ru32(h, base)
            s_ptr, s_num, s_max = struct.unpack("<III", rm(h, base + 4, 12))
            fl = ru32(h, base + 16)
            cmd = (rm(h, s_ptr, min(s_num * 2, 512)) or b"").decode("utf-16le", "ignore").rstrip("\x00") if valid_b(s_ptr) and s_num < 512 else ""
            knm = gn(nm_packed >> 14)
            if knm in ("MouseX", "MouseY") or "aTurn" in cmd:
                kb_entries.append({"idx": i, "addr": hex(base), "key": knm, "cmd": cmd, "num": s_num, "max": s_max, "flags": hex(fl)})
        live_out["kbd_mouse_entries"] = kb_entries

finally:
    if h: k32.CloseHandle(h)
    if p.poll() is None:
        p.terminate()
        try: p.wait(timeout=5)
        except Exception: p.kill()

out = {"rtti_relevant": rtti_dlc, "bd_deserializers": dw_deser_strs, "static_dis": static_dis, "steam_imports": steam_imp, "live": live_out}
open(OUT, "w", encoding="utf-8").write(json.dumps(out, indent=2))
print("Wrote", OUT)
print("children_off:", live_out.get("children_off"))
print("kbd_mouse_entries:", live_out.get("kbd_mouse_entries"))
print("dlc_funcs:", len(live_out.get("dlc_funcs", [])), live_out.get("dlc_funcs", [])[:12])
print("instances keys:", sorted(live_out.get("instances", {}).keys()))
