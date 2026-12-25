import json
import os
import re
import struct
import subprocess
from collections import Counter, defaultdict

EXE = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe"
DUMPBIN = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.43.34808\bin\Hostx64\x86\dumpbin.exe"
EV_DIR = r"<FOC_ROOT>\TFOC_RE_DB\evidence"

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

def off_to_va(off):
    for _, sva, vsz, rptr, rsz in secs:
        if rptr <= off < rptr + rsz:
            return sva + (off - rptr)
    return 0

def va_to_off(va):
    for _, sva, vsz, rptr, rsz in secs:
        if sva <= va < sva + rsz:
            return rptr + (va - sva)
    return None

def disasm_range(start_va, end_va):
    r = subprocess.run(
        [DUMPBIN, "/DISASM:NOBYTES", f"/RANGE:0x{start_va:X},0x{end_va:X}", EXE],
        capture_output=True, text=True, errors="replace"
    )
    return [l.strip() for l in r.stdout.splitlines() if re.match(r"^\s+[0-9A-Fa-f]{8}:", l)]

# 1. Analyze coalesced_ini.json for exact DLC / Unlocks / Challenges / Playlists / Engine configs
inis_raw = json.load(open(os.path.join(EV_DIR, "coalesced_ini.json"), "r", encoding="utf-8"))
inis = {os.path.basename(k.replace("\\", "/")): v for k, v in inis_raw.items()}

def parse_ini_sections(text):
    sections = []
    cur_sec = None
    cur_kv = []
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith(";"):
            continue
        if line.startswith("[") and line.endswith("]"):
            if cur_sec is not None:
                sections.append((cur_sec, cur_kv))
            cur_sec = line[1:-1]
            cur_kv = []
        elif "=" in line and cur_sec is not None:
            k, v = line.split("=", 1)
            cur_kv.append((k.strip(), v.strip()))
    if cur_sec is not None:
        sections.append((cur_sec, cur_kv))
    return sections

def summarize_dlc(ini_text, filter_fn=None):
    items = []
    app_counts = Counter()
    cat_counts = Counter()
    pack_counts = Counter()
    for sec, kvs in parse_ini_sections(ini_text):
        d = dict(kvs)
        is_dlc = (
            d.get("LockedForDLC", "").lower() == "true"
            or "DLCSteamAppIdToBuy" in d
            or "AlternateCharacterDLCSteamAppIdToBuy" in d
            or "DLCCategory" in d
            or "AlternateCharacterDLCCategory" in d
        )
        if not is_dlc:
            continue
        app = d.get("DLCSteamAppIdToBuy") or d.get("AlternateCharacterDLCSteamAppIdToBuy") or ""
        cat = d.get("DLCCategory") or d.get("AlternateCharacterDLCCategory") or ""
        packs = d.get("DLCSteamAppIdAlsoInPacks") or d.get("AlternateCharacterDLCSteamAppIdAlsoInPacks") or ""
        item = {
            "section": sec,
            "locked": d.get("LockedForDLC", ""),
            "hidden": d.get("HiddenForDLC", ""),
            "cat": cat,
            "app_id": app,
            "also_in_packs": packs,
            "ps3_na": d.get("PS3DLCProductIdNa") or d.get("AlternateCharacterPS3DLCProductIdNa") or "",
        }
        items.append(item)
        app_counts[app] += 1
        cat_counts[cat] += 1
        if packs:
            pack_counts[packs] += 1
    return {
        "total_dlc_sections": len(items),
        "by_steam_app_id": dict(sorted(app_counts.items())),
        "by_dlc_category": dict(sorted(cat_counts.items())),
        "by_also_in_packs": dict(sorted(pack_counts.items())),
        "sample_items": items[:15],
        "all_section_names": [x["section"] for x in items],
    }

cust_dlc = summarize_dlc(inis["TransCustomization.ini"])
weap_dlc = summarize_dlc(inis["TransWeapons.ini"])
lvl_dlc = summarize_dlc(inis["TransLevels.ini"])

# Challenges summary
ch_secs = parse_ini_sections(inis.get("TransChallenges.ini", ""))
ch_keys = Counter()
ch_unlock_lines = []
for sec, kvs in ch_secs:
    for k, v in kvs:
        if any(tok in k.lower() for tok in ("unlock", "reward", "xp", "key", "tier", "challenge")):
            ch_keys[k] += 1
        if "unlock" in (k + "=" + v).lower():
            ch_unlock_lines.append(f"[{sec}] {k}={v}")

# Playlists full
pl_lines = [l.strip() for l in inis.get("TransPlaylists.ini", "").splitlines() if l.strip() and not l.strip().startswith(";")]

# Extract exact sections from PC-TransEngine.ini
def dump_sections(ini_text, target_prefixes):
    out = {}
    for sec, kvs in parse_ini_sections(ini_text):
        if any(sec == p or sec.startswith(p) for p in target_prefixes):
            out[sec] = [f"{k}={v}" for k, v in kvs]
    return out

pc_eng_secs = dump_sections(inis["PC-TransEngine.ini"], [
    "Engine.GameEngine", "Engine.Engine", "Core.System", "Engine.Client",
    "Engine.Player", "Engine.NetDriver", "IpDrv.TcpNetDriver", "IpDrv.TDwNetDriver",
    "TextureStreaming", "SystemSettings", "Engine.PCSettingManager",
    "Demonware.DemonwareLobbyService", "OnlineSubsystemDemonware.OnlineSubsystemDemonware",
    "OnlineSubsystemDemonware.DemonwareAccountService", "IpDrv.ReservationBeacon",
    "TransGame.TnOnlineStatusMessageBox", "HM_Engine.HmStatisticsUploader",
    "HM_Engine.HmStatisticsPublisherHttp", "CrashReport", "LiveSock",
    "DevOptions.Shaders", "IpDrv.OnlineGameInterfaceImpl",
])

# Key sections in PC-TransGame.ini
pc_game_secs = dump_sections(inis["PC-TransGame.ini"], [
    "Engine.GameInfo", "Engine.PlayerController", "Engine.WorldInfo",
    "TransGame.TnStoreUnlockHelper", "TransGame.TnProfileSettings",
    "TransGame.TnLookScales", "TransContent.TnFrontEndGame",
])

# Key sections in PC-TransInput.ini
pc_inp_secs = dump_sections(inis["PC-TransInput.ini"], [
    "Engine.PlayerInput", "HM_Engine.HmPlayerInput", "TransGame.TnPlayerInput",
])

# 2. Disassemble key TFOC.exe sites
disasms = {
    "bdStorage_uploadFile_0x00F23A80": disasm_range(0x00F23A80, 0x00F23B30),
    "bdStorage_getFile_0x00F23E10": disasm_range(0x00F23E10, 0x00F23EC0),
    "bdStorage_getPublisherFile_0x00F24190": disasm_range(0x00F24190, 0x00F24260),
    "bdKeyArchive_write_0x00F248B0": disasm_range(0x00F248B0, 0x00F24960),
    "bdKeyArchive_read_0x00F24A80": disasm_range(0x00F24A80, 0x00F24B30),
    "bdStats_writeStats_0x00F234B0": disasm_range(0x00F234B0, 0x00F23540),
    "bdCounter_incrementCounters_0x00F21C30": disasm_range(0x00F21C30, 0x00F21CD0),
    "initTask_0x00F2C000": disasm_range(0x00F2C000, 0x00F2C070),
    "SetProcessAffinityMask_0x00D36770": disasm_range(0x00D36770, 0x00D36860),
    "SetThreadAffinityMask_0x009A0B20": disasm_range(0x009A0B20, 0x009A0B80),
    "FPS_CLI_0x00BB6490": disasm_range(0x00BB6490, 0x00BB6530),
    "GetMaxTickRate_0x00C45B40": disasm_range(0x00C45B40, 0x00C45B90),
    "InputKey_0x00677CC0": disasm_range(0x00677CC0, 0x00677D50),
    "UpdateAxisValue_0x00CD7DC0": disasm_range(0x00CD7DC0, 0x00CD7E60),
    "OptionRequirementTest_0x00B2AEB0": disasm_range(0x00B2AEB0, 0x00B2AF10),
    "StatComparator_0x00C88340": disasm_range(0x00C88340, 0x00C883A0),
}

# 3. Search all refs to 0x01511ED0 (60.0f constant used by GetMaxTickRate)
tva, tvsz, trptr, trsz = next((s[1], s[2], s[3], s[4]) for s in secs if s[0] == ".text")
text = data[trptr:trptr + min(tvsz, trsz)]
refs_60f = [hex(tva + m.start()) for m in re.finditer(re.escape(struct.pack("<I", 0x01511ED0)), text)]

# 4. Find bdQoSProbe::handleRequest / acceptPacket / QoS opcode 0x0E clues via string xrefs
qos_xrefs = {}
for needle in (b"bdQoSProbe::handleRequest", b"bdQoSProbe::acceptPacket", b"bdQoSProbe::handleReply", b"bdQoSReplyPacket::setData"):
    for m in re.finditer(re.escape(needle), data):
        sva = off_to_va(m.start())
        xr = [hex(tva + x.start()) for x in re.finditer(re.escape(struct.pack("<I", sva)), text)]
        if xr:
            qos_xrefs[needle.decode()] = {"str_va": hex(sva), "xrefs": xr}

# 5. Check Pawn / TnPawn / TnPlayerPawn Mesh property & SkeletalMeshComponent tick flags in ue3_classes_dump.json
ue3 = json.load(open(os.path.join(EV_DIR, "ue3_classes_dump.json"), "r", encoding="utf-8"))
pawn_mesh_props = {}
for cls in ("Pawn", "HmPawn", "TnPawn", "TnPlayerPawn", "SkeletalMeshComponent", "Actor", "GameEngine", "Engine", "WorldInfo", "PlayerController", "SavedMove", "TnSavedMove", "DemonwareLobbyService", "DemonwareStorageReaderWriter", "DemonwareKeyArchiveReaderWriter", "DemonwareStatsReaderWriter", "DemonwareGlobalCounterReaderWriter", "TnStoreUnlockHelper", "TnProfileSettings", "TnCustomCharacterOptions"):
    c = ue3.get(cls)
    if not c:
        continue
    props = c.get("props", [])
    pawn_mesh_props[cls] = {
        "super": c.get("super", ""),
        "prop_count": len(props),
        "sample_or_key_props": [p for p in props if cls in ("SkeletalMeshComponent", "TnSavedMove", "SavedMove", "DemonwareLobbyService", "DemonwareStorageReaderWriter", "DemonwareKeyArchiveReaderWriter", "DemonwareStatsReaderWriter", "DemonwareGlobalCounterReaderWriter", "TnStoreUnlockHelper") or any(k in p.get("name", "").lower() for k in ("mesh", "tick", "phys", "anim", "interp", "smooth", "rate", "speed", "net", "store", "unlock", "dlc", "profile", "save", "login", "timeout", "reconnect", "duration", "latency", "correction"))][:40]
    }

# 6. Check Coalesced.int WaitingForAsync / Teletraan / Communicating strings
ints_raw = json.load(open(os.path.join(EV_DIR, "coalesced_int.json"), "r", encoding="utf-8"))
ints = {os.path.basename(k.replace("\\", "/")): v for k, v in ints_raw.items()}
ui_msgs = []
for fn in ("UIText.int", "OnlineSubsystemDemonware.int"):
    for l in ints.get(fn, "").splitlines():
        if any(k in l.lower() for k in ("teletraan", "communicat", "waiting", "profile", "corrupt", "demonware", "async", "dlc", "store")):
            ui_msgs.append(f"{fn}: {l.strip()}")

# 7. Check existing patches / logs in scratch for key verified VAs and line summaries
out = {
    "trans_customization_dlc": {k: v for k, v in cust_dlc.items() if k != "all_section_names"},
    "trans_customization_dlc_sections_count": len(cust_dlc["all_section_names"]),
    "trans_customization_dlc_sections": cust_dlc["all_section_names"],
    "trans_weapons_dlc": weap_dlc,
    "trans_levels_dlc": lvl_dlc,
    "trans_challenges_section_count": len(ch_secs),
    "trans_challenges_key_counts": dict(ch_keys.most_common(30)),
    "trans_challenges_unlock_sample": ch_unlock_lines[:25],
    "trans_playlists_lines_count": len(pl_lines),
    "trans_playlists_lines": pl_lines[:40],
    "pc_trans_engine_sections": pc_eng_secs,
    "pc_trans_game_sections": pc_game_secs,
    "pc_trans_input_sections": pc_inp_secs,
    "refs_0x01511ED0_60f": refs_60f,
    "qos_xrefs": qos_xrefs,
    "disasms": disasms,
    "ue3_key_class_props": pawn_mesh_props,
    "ui_msgs": ui_msgs[:80],
}

# Disasm around bdQoSProbe xrefs if found
for k, v in qos_xrefs.items():
    for x in v["xrefs"][:1]:
        xv = int(x, 16)
        out["disasms"][f"qos_{k}_{x}"] = disasm_range(xv - 0x20, xv + 0x40)

out_path = os.path.join(EV_DIR, "final_static_extraction.json")
with open(out_path, "w", encoding="utf-8") as f:
    json.dump(out, f, indent=2)

print("Wrote", out_path)
print("Customization DLC sections:", len(cust_dlc["all_section_names"]), "by app_id:", cust_dlc["by_steam_app_id"], "by cat:", cust_dlc["by_dlc_category"])
print("Weapons DLC sections:", weap_dlc["total_dlc_sections"], "by app_id:", weap_dlc["by_steam_app_id"])
print("Levels DLC sections:", lvl_dlc["total_dlc_sections"], "by app_id:", lvl_dlc["by_steam_app_id"])
print("Challenges sections:", len(ch_secs), "unlock lines:", len(ch_unlock_lines))
print("refs_0x01511ED0:", len(refs_60f), refs_60f)
print("qos_xrefs:", qos_xrefs)
print("ini keys in coalesced_ini:", sorted(inis.keys()))
print("int keys in coalesced_int:", len(ints), sorted(ints.keys()))
