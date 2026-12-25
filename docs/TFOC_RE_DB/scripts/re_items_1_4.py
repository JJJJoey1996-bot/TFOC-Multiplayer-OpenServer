import json
import os
import re
import struct
import subprocess

EXE = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe"
DUMPBIN = r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.43.34808\bin\Hostx64\x86\dumpbin.exe"
OUT = r"<FOC_ROOT>\TFOC_RE_DB\evidence\items_1_4_static.json"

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

tva, tvsz, trptr, trsz = next((s[1], s[2], s[3], s[4]) for s in secs if s[0] == ".text")
text = data[trptr:trptr + min(tvsz, trsz)]

def disasm(s, e):
    r = subprocess.run([DUMPBIN, "/DISASM:NOBYTES", f"/RANGE:0x{s:X},0x{e:X}", EXE],
                       capture_output=True, text=True, errors="replace")
    return [l.strip() for l in r.stdout.splitlines() if re.match(r"^\s+[0-9A-Fa-f]{8}:", l)]

# Find RTTI/strings for bdFileData, bdFileInfo, bdKeyValue, bdCounterValue, bdStatsInfo, bdStorage, bdKeyArchive
str_hits = {}
for kw in [
    b"bdFileData", b"bdFileInfo", b"bdKeyValue", b"bdKeyArchive", b"bdCounterValue",
    b"bdStatsInfo", b"bdPublisher", b"bdStorage::getPublisherFile", b"bdStorage::getFile",
    b"bdStorage::listFilesByOwner", b"bdKeyArchive::read", b"bdKeyArchive::write",
    b"BIsDlcInstalled", b"IsDLCInstalled", b"IsLockedForDLC",
    b"OneFrameThreadLag", b"PoolSize", b"UIJoystickDeadZone", b"bEnableMouseSmoothing",
]:
    hits = []
    for m in re.finditer(re.escape(kw), data):
        va = off_to_va(m.start())
        xr = [hex(tva + x.start()) for x in re.finditer(re.escape(struct.pack("<I", va)), text)]
        if xr:
            hits.append({"str_va": hex(va), "xrefs": xr[:8], "ctx": data[max(0,m.start()-8):m.start()+len(kw)+32].decode("ascii", "ignore")})
        if len(hits) >= 6:
            break
    # Also UTF-16LE for UE3 config names
    if not hits:
        wkw = kw.decode("ascii").encode("utf-16le")
        for m in re.finditer(re.escape(wkw), data):
            va = off_to_va(m.start())
            xr = [hex(tva + x.start()) for x in re.finditer(re.escape(struct.pack("<I", va)), text)]
            if xr:
                hits.append({"str_va_w": hex(va), "xrefs": xr[:8]})
            if len(hits) >= 6:
                break
    str_hits[kw.decode()] = hits

# Find bdTaskResult::deserialize / bdFileData::deserialize / bdKeyArchive::read deserialize
dis = {
    "bdStorage_getPublisherFile_tail": disasm(0x00F241F0, 0x00F24290),
    "bdStorage_getFile_tail": disasm(0x00F23E80, 0x00F23F40),
    "bdStorage_listFilesByOwner": disasm(0x00F23FE0, 0x00F24070),
    "bdKeyArchive_write_full": disasm(0x00F24860, 0x00F24990),
    "bdKeyArchive_read_full": disasm(0x00F24AB0, 0x00F24BD0),
    "bdCounter_getCounterTotals": disasm(0x00F21D90, 0x00F21E20),
    "bdStats_readStatsByEntityID": disasm(0x00F238F0, 0x00F23970),
}

# Disasm any xref of bdFileData::deserialize / bdCounterValue::deserialize / bdStatsInfo::deserialize / bdKeyValue
for k in ("bdFileData", "bdFileInfo", "bdKeyValue", "bdCounterValue", "bdStatsInfo"):
    for h in str_hits.get(k, [])[:2]:
        if "ctx" in h and "deserialize" in h["ctx"].lower() and h["xrefs"]:
            xv = int(h["xrefs"][0], 16)
            dis[f"{k}_deser_{hex(xv)}"] = disasm(xv - 0x40, xv + 0x90)

# Find bdTaskResult subclasses vtables? Actually check what SteamApps call sites exist
steam_iat = []
for m in re.finditer(b"SteamApps", data):
    va = off_to_va(m.start())
    if va:
        steam_iat.append({"off": hex(m.start()), "va": hex(va)})

out = {"str_hits": str_hits, "disasms": dis, "steam_apps_str": steam_iat[:10]}
open(OUT, "w", encoding="utf-8").write(json.dumps(out, indent=2))
print("Wrote", OUT)
for k, v in str_hits.items():
    if v:
        print(f"  {k}: {v[:2]}")
