import ctypes
import json
import os
import struct
import subprocess
import time
from ctypes import wintypes

EXE = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe"
CWD = os.path.dirname(EXE)
OUT = r"<FOC_ROOT>\TFOC_RE_DB\evidence\items_1_4_live.json"

GNAMES = 0x019B1D20
GOBJECTS = 0x019B1D5C
GENGINE = 0x019D1FDC
BOOL_VTBL = 0x01724DC0
FUNC_VTBL = 0x01722658

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
k32.OpenProcess.restype = wintypes.HANDLE
k32.ReadProcessMemory.argtypes = [wintypes.HANDLE, wintypes.LPCVOID, wintypes.LPVOID, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.ReadProcessMemory.restype = wintypes.BOOL
k32.CloseHandle.argtypes = [wintypes.HANDLE]

PROCESS_VM_READ = 0x0010
PROCESS_QUERY_INFORMATION = 0x0400

def read_mem(h, addr, size):
    buf = (ctypes.c_char * size)()
    n = ctypes.c_size_t(0)
    if not k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, size, ctypes.byref(n)):
        return None
    return bytes(buf[:n.value])

def u32(h, addr):
    b = read_mem(h, addr, 4)
    return struct.unpack("<I", b)[0] if b and len(b) == 4 else 0

def u64(h, addr):
    b = read_mem(h, addr, 8)
    return struct.unpack("<Q", b)[0] if b and len(b) == 8 else 0

def f32(h, addr):
    b = read_mem(h, addr, 4)
    return struct.unpack("<f", b)[0] if b and len(b) == 4 else 0.0

def valid_byte_ptr(p):
    return 0x10000 <= p < 0xFFF00000

def gname_at(h, data_ptr, num, idx):
    if idx >= num:
        return ""
    ent = u32(h, data_ptr + idx * 4)
    if not valid_byte_ptr(ent):
        return ""
    raw = read_mem(h, ent + 8, 96)
    if not raw:
        raw = bytearray()
        for k in range(95):
            ch = read_mem(h, ent + 8 + k, 1)
            if not ch or ch == b"\x00":
                break
            raw.extend(ch)
        raw = bytes(raw)
    return raw.split(b"\x00", 1)[0].decode("ascii", "ignore")

def read_fstr(h, addr):
    b = read_mem(h, addr, 12)
    if not b or len(b) < 12:
        return ""
    ptr, num, mx = struct.unpack("<III", b)
    if not valid_byte_ptr(ptr) or num == 0 or num > 1024:
        return ""
    raw = read_mem(h, ptr, num * 2)
    if not raw:
        return ""
    return raw.decode("utf-16le", "ignore").rstrip("\x00")

def obj_name(h, gn_data, gn_num, obj):
    if not valid_byte_ptr(obj):
        return ""
    packed = u32(h, obj + 4)
    return gname_at(h, gn_data, gn_num, packed >> 14)

def main():
    p = subprocess.Popen([EXE], cwd=CWD)
    h = None
    try:
        h = k32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, p.pid)
        if not h:
            raise RuntimeError("OpenProcess failed")
        t0 = time.time()
        ge = 0
        go_num = 0
        while time.time() - t0 < 25:
            ge = u32(h, GENGINE)
            go_num = u32(h, GOBJECTS + 4)
            if valid_byte_ptr(ge) and go_num > 50000:
                break
            time.sleep(0.5)
        time.sleep(2.5)
        gn_data = u32(h, GNAMES)
        gn_num = u32(h, GNAMES + 4)
        go_data = u32(h, GOBJECTS)
        go_num = u32(h, GOBJECTS + 4)
        print(f"GEngine=0x{ge:x} GNames={gn_num} GObjects={go_num}")

        raw_objs = read_mem(h, go_data, go_num * 4)
        objs = struct.unpack(f"<{go_num}I", raw_objs)

        target_classes = {
            "TnDataProvider_Part", "TnDataProvider_ArmorSet", "TnDataProvider_Weapon",
            "TnDataProvider_MapInfo", "TnDataProvider_OnlinePlaylist",
            "TnProfileSettings", "PlayerInput", "HmPlayerInput", "TnPlayerInput",
            "UIInteraction", "HmStatisticsPublisherHttp", "TnStoreUnlockHelper",
            "OnlineSubsystemDemonware", "DemonwareLobbyService",
            "TnLoadProfileStatusMessageBox", "TnCustomCharacterOptions",
            "GameEngine", "Engine",
        }
        wanted_default_prefixes = (
            "Default__TnProfileSettings",
            "Default__PlayerInput",
            "Default__HmPlayerInput",
            "Default__TnPlayerInput",
            "Default__UIInteraction",
            "Default__HmStatisticsPublisherHttp",
            "Default__TnStoreUnlockHelper",
            "Default__TnLoadProfileStatusMessageBox",
            "Default__DemonwareLobbyService",
            "Default__GameEngine",
            "Default__Engine",
        )
        wanted_funcs = {
            "IsDLCInstalled", "IsLockedForDLC", "IsCharacterDLCAvailable",
            "IsAlternateCharacterLockedForDLC", "AnyWeaponsLockedByDLC",
            "OptionIsUnlockedByDefault", "NonPurchasedItemIsUnlocked",
            "DXP_UnlockPrimeMode", "UnlockPrimeMode", "UnlockStore",
            "IsItemUnlocked", "GetDLCCategory", "HasDLC",
        }

        classes = {}
        defaults = {}
        funcs = []
        dp_instances = {"TnDataProvider_Weapon": [], "TnDataProvider_Part": [], "TnDataProvider_ArmorSet": [], "TnDataProvider_MapInfo": [], "TnDataProvider_OnlinePlaylist": []}

        # Map class pointer -> class name for fast instance identification
        cls_ptr_map = {}
        for obj in objs:
            if not valid_byte_ptr(obj):
                continue
            vt = u32(h, obj)
            nm = obj_name(h, gn_data, gn_num, obj)
            if vt == 0x01723070 and nm in target_classes:
                classes[nm] = obj
                cls_ptr_map[obj] = nm
            elif nm in wanted_default_prefixes:
                defaults[nm] = f"0x{obj:x}"
            elif vt == FUNC_VTBL and (nm in wanted_funcs or "dlc" in nm.lower() or "unlock" in nm.lower() and "achievement" not in nm.lower()):
                func_ptr = u32(h, obj + 0x68)
                outer_idx = (u64(h, obj + 0x20) >> 36) & 0x3FFFF
                outer_nm = obj_name(h, gn_data, gn_num, objs[outer_idx - 1]) if 0 < outer_idx <= go_num else ""
                funcs.append({"name": nm, "outer": outer_nm, "obj": f"0x{obj:x}", "func_va": f"0x{func_ptr:x}"})

        # Walk properties + BitMasks for target classes
        class_props = {}
        for cname, cobj in sorted(classes.items()):
            props = []
            # Find Children pointer on UStruct (check +0x38/+0x3C/+0x40 - in dump_ue3_mega let's inspect UField links)
            cand_children = 0
            for off in (0x34, 0x38, 0x3C, 0x40, 0x44, 0x48):
                val = u32(h, cobj + off)
                if valid_byte_ptr(val) and (u32(h, val) in (0x01724DC0, 0x017240B0, 0x01723EE0, 0x01724A20, 0x017217E8, 0x01721618, 0x017256D0, 0x01724BF0, 0x01724280, 0x01722658)):
                    cand_children = val
                    break
            cur = cand_children
            seen = set()
            while valid_byte_ptr(cur) and cur not in seen and len(props) < 300:
                seen.add(cur)
                cvt = u32(h, cur)
                pnm = obj_name(h, gn_data, gn_num, cur)
                if cvt != FUNC_VTBL:
                    poff = u32(h, cur + 0x30) >> 20
                    entry = {"name": pnm, "off": f"0x{poff:x}", "vt": f"0x{cvt:x}"}
                    if cvt == BOOL_VTBL:
                        # Dump words +0x44..+0x60 so we can read exact BitMask!
                        entry["bool_words"] = [f"0x{u32(h, cur + o):08x}" for o in (0x44, 0x48, 0x4C, 0x50, 0x54, 0x58, 0x5C, 0x60)]
                    props.append(entry)
                cur = u32(h, cur + 0x2C)
            class_props[cname] = props

        # Find instances of TnDataProvider_* by exact class name (in UE3 instance+0x14/0x1C? Check via Outer/Name!)
        # Actually inspect UObject header of Default__TnProfileSettings to confirm exact Class offset if needed.
        d_prof = int(defaults.get("Default__TnProfileSettings", "0"), 16)
        hdr_words = {}
        if d_prof:
            hdr_words["Default__TnProfileSettings_hdr"] = [f"0x{u32(h, d_prof + o):08x}" for o in range(0, 0x40, 4)]
        d_pl = [f"{obj_name(h, gn_data, gn_num, o)}@0x{o:x}" for o in objs if valid_byte_ptr(o) and ("PlaylistData" in obj_name(h, gn_data, gn_num, o) or obj_name(h, gn_data, gn_num, o) in ("ShockwaveGun", "RetroScopedPistol", "ScoutArmorSet7", "Default__UIInteraction", "Default__HmStatisticsPublisherHttp"))]

        # Inspect KbdBindings on Default__TnPlayerInput (+0x204)
        kbd_sample = []
        d_tpi = int(defaults.get("Default__TnPlayerInput", "0"), 16)
        if d_tpi:
            kb_data = u32(h, d_tpi + 0x204)
            kb_num = u32(h, d_tpi + 0x208)
            kbd_sample.append({"kb_data": hex(kb_data), "kb_num": kb_num})
            # Check raw memory of first 4 entries to find stride (FKeyBind: Name(8B) + Command(12B) + 4B flags = 24B/28B)
            if valid_byte_ptr(kb_data) and kb_num > 0:
                for i in range(min(kb_num, 5)):
                    # Try stride 28 or 24? Let's dump raw hex of first 64 bytes
                    pass
                kbd_sample.append({"raw0_128": read_mem(h, kb_data, min(128, kb_num * 32)).hex()})

        # Inspect Default__PlayerInput +0xC4 and Default__TnProfileSettings +0xC0
        cdo_vals = {}
        for nm, addr_s in defaults.items():
            a = int(addr_s, 16)
            if nm == "Default__PlayerInput":
                cdo_vals[nm] = {"+0xC4": hex(u32(h, a + 0xC4)), "+0xD4_MouseSens": f32(h, a + 0xD4)}
            elif nm == "Default__TnProfileSettings":
                cdo_vals[nm] = {"+0xC0": hex(u32(h, a + 0xC0))}
            elif nm == "Default__TnLoadProfileStatusMessageBox":
                cdo_vals[nm] = {"+0x11C_MinDur": f32(h, a + 0x11C)}
            elif nm == "Default__DemonwareLobbyService":
                cdo_vals[nm] = {"+0x88_Delay": f32(h, a + 0x88), "+0xA0_CheckTimeout": f32(h, a + 0xA0)}
            elif nm == "Default__UIInteraction":
                # dump +0x80..+0x200 searching for ~0.96f!
                hits = []
                for o in range(0x28, 0x240, 4):
                    v = f32(h, a + o)
                    if 0.95 < v < 0.97:
                        hits.append({"off": hex(o), "val": v})
                cdo_vals[nm] = {"deadzone_096_candidates": hits}
            elif nm == "Default__HmStatisticsPublisherHttp":
                cdo_vals[nm] = {"words_28_80": [hex(u32(h, a + o)) for o in range(0x28, 0x80, 4)]}

        out = {
            "GEngine": hex(ge),
            "defaults": defaults,
            "cdo_vals": cdo_vals,
            "hdr_words": hdr_words,
            "interesting_objs": d_pl[:60],
            "funcs": funcs[:80],
            "class_props": class_props,
            "kbd_sample": kbd_sample,
        }
        open(OUT, "w", encoding="utf-8").write(json.dumps(out, indent=2))
        print("Wrote", OUT)
        print("defaults:", defaults)
        print("cdo_vals:", cdo_vals)
        print("interesting_objs:", d_pl[:20])
        print("unlock/dlc funcs:", len(funcs), funcs[:15])
    finally:
        if h:
            k32.CloseHandle(h)
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=5)
            except Exception:
                p.kill()

if __name__ == "__main__":
    main()
