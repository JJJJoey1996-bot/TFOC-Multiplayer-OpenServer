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

def disasm_range(va, length=0xA0):
    r = subprocess.run([dumpbin, "/DISASM:NOBYTES", f"/RANGE:{va},{va+length}", exe],
                       capture_output=True, text=True, errors="replace")
    return [l for l in r.stdout.splitlines() if re.match(r"^\s+[0-9A-Fa-f]{8}:", l)]

# 1. Extract exact Demonware service_id + task_id from 0x00F21CB5..0x00F282F2!
# Each bd*::method starts a task via initTask(service_id, task_id) -> push task_id; push service_id; call ...
dw_rpcs = [
    ("bdCounter::incrementCounters", 0xf21cb5),
    ("bdCounter::getCounterTotals", 0xf21df4),
    ("bdMatchMaking::createSession", 0xf22025),
    ("bdMatchMaking::deleteSession", 0xf2214d),
    ("bdMatchMaking::findSessionFromID", 0xf22270),
    ("bdMatchMaking::findSessions", 0xf223e2),
    ("bdMatchMaking::inviteToSession", 0xf224e1),
    ("bdMatchMaking::submitPerformance", 0xf22762),
    ("bdMatchMaking::getPerformanceValues", 0xf228ea),
    ("bdMatchMaking::startNotifyTask", 0xf22a7a),
    ("bdTitleUtilities::recordEvent", 0xf22bc0),
    ("bdTitleUtilities::recordEventBin", 0xf22cf0),
    ("bdTitleUtilities::getServerTime", 0xf22ea2),
    ("bdGroup::setGroups", 0xf2300e),
    ("bdStats::writeStats", 0xf23533),
    ("bdStats::readStatsByRank", 0xf23666),
    ("bdStats::readStatsByPivot", 0xf237d9),
    ("bdStats::readStatsByEntityID", 0xf2396a),
    ("bdStorage::uploadFile", 0xf23b2f),
    ("bdStorage::removeFile", 0xf23ceb),
    ("bdStorage::getFile", 0xf23e9f),
    ("bdStorage::listFilesByOwner", 0xf24065),
    ("bdStorage::getPublisherFile", 0xf2420b),
    ("bdKeyArchive::write", 0xf249b3),
    ("bdKeyArchive::read", 0xf24b63),
    ("bdMessaging::getNotifications", 0xf24e85),
    ("bdMessaging::createChatChannel", 0xf24fd2),
    ("bdMessaging::subscribeToChannel", 0xf25106),
    ("bdMessaging::unsubscribeFromChannel", 0xf25256),
    ("bdMessaging::sendToChannel", 0xf253b6),
    ("bdMessaging::whisperToChannelMember", 0xf2552a),
    ("bdFriends::proposeFriendship", 0xf27a56),
    ("bdFriends::getIncomingProposals", 0xf27db6),
    ("bdFriends::acceptProposal", 0xf27f16),
    ("bdFriends::rejectProposal", 0xf28066),
    ("bdFriends::removeFriend", 0xf281b6),
    ("bdFriends::removeAllFriends", 0xf282f2),
]

# Look for push imm8 / push imm8 / call pattern BEFORE each log string xref (or scan whole function start)
rpc_table = []
for name, va in dw_rpcs:
    ls = disasm_range(va - 0xB0, 0x100)
    # Grab all `push X` (small hex <= 0x30) + `call` pairs!
    snippet = []
    for l in ls:
        s = l.strip()
        if any(k in s for k in ("push        ", "call        ")):
            # filter stack pushes like push esi/eax/ecx
            if "push        e" not in s and "push        0FFFFFFFFh" not in s:
                snippet.append(s)
    rpc_table.append({"name": name, "log_xref": hex(va), "hints": snippet[-12:]})

# Also check service=11 constructors! Search all .text for bdStorage (0x0A) / service 11 ctor!
print("=== Demonware RPC Disasm Hints ===")
for r in rpc_table:
    print(f"  {r['name']:38s} @{r['log_xref']}: { ' | '.join(x.split(': ',1)[1] for x in r['hints'][:6]) }")
open(os.path.join(out_dir, "dw_rpc_hints.json"), "w", encoding="utf-8").write(json.dumps(rpc_table, indent=2))

# 2. Check Coalesced.ini decryption: inspect all callers of 0x0085FD50 (search prolog) AND check XOR key!
# Also test common Unreal / High Moon Coalesced XOR keys or byte pattern (last byte of flen0 string = '\0'!)
coal = open(r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Config\PC\Cooked\Coalesced.ini", "rb").read()
nfiles, flen0 = struct.unpack_from("<II", coal, 0)
enc0 = coal[8:8+flen0]
print(f"\nCoalesced.ini header: nfiles={nfiles}, flen0={flen0}, enc0[-1]=0x{enc0[-1]:02X}, enc0={enc0!r}")
# Notice enc0 has 55 bytes: ends with ".ini\0" maybe? Check XOR against ".ini\x00" and "Trans" and "PC-"!
for suffix in [b".ini\x00", b".ini"]:
    if len(suffix) <= len(enc0):
        print(f"  last {len(suffix)}B xor {suffix!r} =", bytes(enc0[len(enc0)-len(suffix)+i]^suffix[i] for i in range(len(suffix))).hex())
# Check if it's simple XOR with repeating byte or ASCII string OR LZO/zlib/AES: check entropy / byte freq of coal[8:]!
print("  Next u32 after enc0:", struct.unpack_from("<I", coal, 8 + flen0)[0])
print("  Sample bytes after enc0:", coal[8+flen0:8+flen0+48])

# 3. Search for 'Coalesced' loader via 0x0085FD5B function start & find XOR/AES function calling CreateFile/ReadFile
fn_hits = [hex(tva + m.start()) for m in re.finditer(rb"\x33[\x00-\x3F]\x83|\x30[\x00-\x3F]", text[:100])] # dummy skip
# Better: disassemble 0x0085FD00..0x0085FD60 to get func start, then scan callers of Coalesced loader
print("\n=== Coalesced string 0x014D3088 function start ===")
for l in disasm_range(0x0085FD20, 0x50): print(l)
# Also look at all .rdata strings containing "Coalesced" or "Ini" xor
for m in re.finditer(rb"[\x20-\x7E]{0,30}Config\\PC\\Cooked[\x20-\x7E]{0,30}", data):
    print("  path str:", m.group(0))
for m in re.finditer(rb"(?:[\x20-\x7E]\x00){0,30}" + "Cooked".encode("utf-16le") + rb"(?:[\x20-\x7E]\x00){0,30}", data):
    print("  wpath str:", m.group(0).decode("utf-16le", "ignore"))
# Search for FConfigCacheIni::LoadFile XOR key nearby 0x0085Fxxx / 0x0091xxxx — search for "Coalesced" in .text? No, check callers of 0x0085FD30
# Check FFileManager/Coalesced decryption key: look for 'x' or 'xor' with fixed key near 0x00B7xxxx or "TransGame"
for kw in ("TransGame.ini", "TransEngine.ini", "TransInput.ini", "TransNet", "TransPlaylists", "TransCustomization", "TransWeapons"):
    ws = kw.encode("utf-16le")
    pos = data.find(ws)
    print(f"  {kw:24s} utf16={pos>=0} ascii={data.find(kw.encode())>=0}")

# 4. Also check Demonware service constructors: search for `mov dword ptr [esi+..], 0Bh` or `bdMatchMaking` / `bdLobbyConnection`
# Look at 0x00F25A00..0x00F25B00 & 0x00F24C00..0x00F24DF0? Even better: search .text for "0180F" service strings!
print("\n=== Check `bd` service IDs inside 0x00F21C00..0x00F25600 ===")
for nm, a in [("bdCounter ctor/hdr", 0xF21C60), ("bdStorage::uploadFile", 0xF23AF0), ("bdStorage::getFile", 0xF23E60), ("bdStorage::getPubFile", 0xF241D0), ("bdKeyArchive::write", 0xF24970), ("bdKeyArchive::read", 0xF24B20), ("bdMessaging::getNotif", 0xF24E40)]:
    print(f"  -- {nm} --")
    for l in disasm_range(a, 0x45):
        if any(k in l for k in ("push", "call", "mov         ", "ret")):
            print("   ", l.strip())
