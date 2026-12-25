import struct, os, json, re

KEY = b"as;dwepo2345098]qw]{}p2039458pseasdfzcvvp;aseiurwefsdcfszdcvn"
out_dir = r"<FOC_ROOT>\TFOC_RE_DB\evidence"

def decode_coalesced_file(path):
    raw = open(path, "rb").read()
    pos = 0
    _ = struct.unpack_from("<I", raw, pos)[0]; pos += 4
    kidx = 0
    kl = len(KEY)
    out = {}
    while pos < len(raw):
        def read_fstr():
            nonlocal pos, kidx
            n = struct.unpack_from("<i", raw, pos)[0]; pos += 4
            if n == 0: return ""
            if n < 0:
                cnt = -n
                buf = bytearray(raw[pos:pos + cnt * 2]); pos += cnt * 2
                for i in range(max(0, cnt - 1)):
                    buf[i * 2] ^= KEY[kidx % kl]
                    kidx += 1
                return bytes(buf[:-2]).decode("utf-16le", "replace") if cnt >= 1 else ""
            else:
                buf = bytearray(raw[pos:pos + n]); pos += n
                for i in range(max(0, n - 1)):
                    buf[i] ^= KEY[kidx % kl]
                    kidx += 1
                return bytes(buf[:-1]).decode("latin1", "replace") if n >= 1 else ""
        name = read_fstr()
        text = read_fstr()
        out[name] = text
    assert pos == len(raw), f"Leftover: {pos} != {len(raw)}"
    return out

ini_files = decode_coalesced_file(r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Config\PC\Cooked\Coalesced.ini")
int_files = decode_coalesced_file(r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Localization\Cooked\PC\Coalesced.int")

open(os.path.join(out_dir, "coalesced_ini.json"), "w", encoding="utf-8").write(json.dumps(ini_files, indent=2))
open(os.path.join(out_dir, "coalesced_int.json"), "w", encoding="utf-8").write(json.dumps(int_files, indent=2))

print(f"Coalesced.ini: {len(ini_files)} files (all clean)")
print(f"Coalesced.int: {len(int_files)} files ->", [k.split("\\")[-1] for k in int_files.keys()])

def clean_line(s):
    return "".join(ch if (32 <= ord(ch) < 127) else " " for ch in s)

report = []
def grep_files(files, pat, title, max_per_file=50):
    report.append(f"\n==================== {title} ====================")
    rx = re.compile(pat, re.I)
    for fn, txt in files.items():
        short = fn.split("\\")[-1]
        hits = []
        sec = ""
        for ln in txt.splitlines():
            s = ln.strip()
            if s.startswith("[") and s.endswith("]"):
                sec = s; continue
            if rx.search(s):
                hits.append(f"{sec} {clean_line(s)}")
        if hits:
            report.append(f"--- {short} ({len(hits)} hits) ---")
            for h in hits[:max_per_file]:
                report.append("  " + h)

grep_files(ini_files, r"MaxClientRate|MaxInternetClientRate|NetServerMaxTickRate|bClampListenServer|ConnectionTimeout|InitialConnectTimeout|KeepAliveTime|RelevantTimeout|MaxDynamicBandwidth|MinDynamicBandwidth|ConfiguredInternetSpeed|ConfiguredLanSpeed|NetSpeed|NetUpdateFreq|bSmoothFrameRate|MaxSmoothedFrameRate|MinSmoothedFrameRate|MinDesiredFrameRate|MaxDeltaTime|TimeStep|MaxPhysicsDelta|Substep|bSupportDoubleBuffered|UseVsync|OneFrameThreadLag|PoolSize|MemoryMargin|MaxObjectsNotConsideredByGC|SizeOfPermanentObjectPool|TimeBetweenPurgingPendingKill|AllowPeerConnections|AllowPeerVoice|AllowPlayerPortUnreach|bEnableMouseSmoothing|bEnableFOVScaling|LookRightScale|LookUpScale|DeadZone|DefaultFOV|ForceNoPrecomputed|bUseTextureStreaming|bUseBackgroundLevelStreaming|MinShadowResolution|ShadowFade|MotionBlur|bAllowD3D10|bAllowMultiCore|PhysX", "INI: ENGINE / FPS / NETCODE / MEMORY / INPUT", 60)
grep_files(ini_files, r"Timeout|Retry|Reconnect|Teletraan|Demonware|OnlineSubsystem|ProfileData|CustomChar|EnableDevelopmentStore|StoreUnlock|DLC|SteamAppId|Playlist|KeyArchive|Storage|TitleFile|hmstelemetry|bUseSteam|NetDriver|GameEngine|TimeMargin|MaxAutonomous|SpawnPriority|ServerTravelPause|DynamicPing|MaxResponseTime", "INI: DEMONWARE / TELETRAAN / SAVE / NETDRIVER / DLC", 60)
grep_files(int_files, r"Teletraan|Communicating|Please wait|DLC|Custom Char|Load.*Profile|Connection Lost|Host Migration|Unlock.*All|Prestige|Server.*Unavailable|Demonware", "INT: TELETRAAN / SAVE / NETWORK / UNLOCK", 40)

open(os.path.join(out_dir, "coalesced_high_signal.txt"), "w", encoding="utf-8").write("\n".join(report))
print("Wrote clean coalesced_high_signal.txt lines:", len(report))
