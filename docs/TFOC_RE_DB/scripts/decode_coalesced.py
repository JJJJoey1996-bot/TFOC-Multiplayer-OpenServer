import struct, os, json, re

KEY = b"as;dwepo2345098]qw]{}p2039458pseasdfzcvvp;aseiurwefsdcfszdcvn"
out_dir = r"<FOC_ROOT>\TFOC_RE_DB\evidence"

def xor_dec(buf, key=KEY):
    kl = len(key)
    out = bytearray(len(buf))
    for i, b in enumerate(buf):
        out[i] = b ^ key[i % kl]
    return bytes(out)

def parse_coalesced(path):
    raw = open(path, "rb").read()
    pos = 0
    count = struct.unpack_from("<I", raw, pos)[0]; pos += 4
    files = {}
    for _ in range(count):
        nlen = struct.unpack_from("<i", raw, pos)[0]; pos += 4
        if nlen < 0:
            enc = raw[pos:pos + (-nlen)*2]; pos += (-nlen)*2
            name = xor_dec(enc[:-2]).decode("utf-16le", "replace")
        else:
            enc = raw[pos:pos + nlen]; pos += nlen
            name = xor_dec(enc[:-1]).decode("latin1", "replace")
        blen = struct.unpack_from("<i", raw, pos)[0]; pos += 4
        if blen < 0:
            benc = raw[pos:pos + (-blen)*2]; pos += (-blen)*2
            # check if UTF-16LE NUL is unencrypted
            text = xor_dec(benc).decode("utf-16le", "replace").rstrip("\x00")
        else:
            benc = raw[pos:pos + blen]; pos += blen
            # test XOR on body
            dec = xor_dec(benc)
            if dec.endswith(b"\x00"):
                text = dec[:-1].decode("latin1", "replace")
            else:
                text = dec.decode("latin1", "replace").rstrip("\x00")
        files[name] = text
    return files, pos, len(raw)

ini_path = r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Config\PC\Cooked\Coalesced.ini"
int_path = r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Localization\Cooked\PC\Coalesced.int"

# Check if exact key has trailing byte or starts at 0!
raw = open(ini_path, "rb").read()
nfiles, flen0 = struct.unpack_from("<II", raw, 0)
enc0 = raw[8:8+flen0]
for off in range(0, 62):
    dec = bytes(enc0[i] ^ KEY[(i + off) % len(KEY)] for i in range(flen0 - 1))
    if b"TransGame" in dec:
        print(f"KEY OFFSET MATCH: start_offset={off} -> {dec!r}")
        k_use = KEY[off:] + KEY[:off]
        break
else:
    print("Direct key didn't match TransGame; check raw bytes:")
    for off in range(0, 12):
        print(off, bytes(enc0[i] ^ KEY[(i + off) % len(KEY)] for i in range(25)))
    k_use = KEY

# Check body decoding (does body restart key at 0, or continue across file, or use UTF-16?)
pos = 0
cnt = struct.unpack_from("<I", raw, pos)[0]; pos += 4
files_ini = {}
print(f"\nParsing Coalesced.ini ({cnt} files):")
# Check if key is null-terminated / exact length 61 or 62!
# In the first file, verify `k_use`:
def dec_stream(buf, key_idx=0):
    # Wait: test if key resets per string AND whether NUL is skipped!
    out = bytearray(len(buf))
    kl = len(k_use)
    for i, b in enumerate(buf):
        out[i] = b ^ k_use[(key_idx + i) % kl]
    return bytes(out), (key_idx + len(buf)) % kl

# Check exact file0 name and body under key-reset vs key-continue vs reverse!
l0 = struct.unpack_from("<i", raw, 4)[0]
f0_enc = raw[8:8+l0]
b0_len = struct.unpack_from("<i", raw, 8+l0)[0]
b0_enc = raw[12+l0:12+l0+b0_len]
print("f0 (offset=0, no-nul):", bytes(f0_enc[i] ^ k_use[i % len(k_use)] for i in range(len(f0_enc)-1)))
for ki in (0, l0, l0-1, 1, 2):
    d0 = bytes(b0_enc[i] ^ k_use[(i+ki) % len(k_use)] for i in range(min(80, len(b0_enc))))
    print(f"b0 (ki={ki:2d}): {d0!r}")
# Also try key len 60, 61, 62, 63, 64 (maybe trailing space or NUL in TFOC.exe!)
exe = open(r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries\TFOC.exe", "rb").read()
kp = exe.find("as;dwepo".encode("utf-16le"))
print("EXE raw key bytes:", exe[kp:kp+140].decode("utf-16le", "replace"))
# Find exact key chars in UTF-16LE until NUL or non-ASCII
raw_k = []
for j in range(0, 140, 2):
    ch = struct.unpack_from("<H", exe, kp + j)[0]
    if ch == 0 or ch >= 127: break
    raw_k.append(ch)
print("Exact ASCII key len:", len(raw_k), "key:", repr(bytes(raw_k)))
KEY2 = bytes(raw_k)
# Test decrypting all entries with KEY2 (try reset per string & global stream offset!)
def test_mode(path, key, mode):
    r = open(path, "rb").read()
    pos = 0
    count = struct.unpack_from("<I", r, pos)[0]; pos += 4
    kidx = 0
    out = {}
    ok = 0
    for idx in range(count):
        if pos + 4 > len(r): break
        nl = struct.unpack_from("<i", r, pos)[0]; pos += 4
        if abs(nl) > 500 or nl == 0: return None, 0
        nb = (-nl)*2 if nl < 0 else nl
        nraw = r[pos:pos+nb]; pos += nb
        # decrypt name
        if mode == "per_str_exact":
            nd = bytes(nraw[i] ^ key[i % len(key)] for i in range(len(nraw)))
        elif mode == "continuous":
            nd = bytes(nraw[i] ^ key[(kidx+i) % len(key)] for i in range(len(nraw)))
            kidx = (kidx + len(nraw)) % len(key)
        elif mode == "per_str_no_nul":
            eff = nb - (2 if nl < 0 else 1)
            nd = bytes(nraw[i] ^ key[i % len(key)] for i in range(eff)) + (b"\x00\x00" if nl < 0 else b"\x00")
        elif mode == "per_str_len_minus_idx":
            eff = nb - (2 if nl < 0 else 1)
            nd = bytes(nraw[i] ^ key[(len(key) - (i % len(key)) - 1)] for i in range(eff))
        name = nd.decode("utf-16le" if nl < 0 else "latin1", "replace").rstrip("\x00")
        bl = struct.unpack_from("<i", r, pos)[0]; pos += 4
        if abs(bl) > 10_000_000: return None, 0
        bb = (-bl)*2 if bl < 0 else bl
        braw = r[pos:pos+bb]; pos += bb
        if mode == "per_str_exact":
            bd = bytes(braw[i] ^ key[i % len(key)] for i in range(len(braw)))
        elif mode == "continuous":
            bd = bytes(braw[i] ^ key[(kidx+i) % len(key)] for i in range(len(braw)))
            kidx = (kidx + len(braw)) % len(key)
        elif mode == "per_str_no_nul":
            eff = bb - (2 if bl < 0 else 1)
            bd = bytes(braw[i] ^ key[i % len(key)] for i in range(eff)) + (b"\x00\x00" if bl < 0 else b"\x00")
        elif mode == "per_str_len_minus_idx":
            bd = braw
        txt = bd.decode("utf-16le" if bl < 0 else "latin1", "replace").rstrip("\x00")
        if name.endswith((".ini", ".INT", ".int")) and ("[" in txt or "=" in txt):
            ok += 1
        out[name] = txt
    return (out, ok, pos, len(r))

for mode in ("per_str_no_nul", "per_str_exact", "continuous"):
    res = test_mode(ini_path, KEY2, mode)
    if res and res[0]:
        out, ok, pos, total = res
        print(f"MODE {mode}: ok={ok}/{cnt}, pos={pos}/{total}, first_names={list(out.keys())[:3]}")
        if ok >= 5:
            open(os.path.join(out_dir, "coalesced_ini.json"), "w", encoding="utf-8").write(json.dumps(out, indent=2))
    # Also test KEY2 without trailing space
    if KEY2.endswith(b" "):
        res2 = test_mode(ini_path, KEY2.rstrip(b" "), mode)
        if res2 and res2[0]:
            out, ok, pos, total = res2
            print(f"MODE {mode} (rstrip): ok={ok}/{cnt}, pos={pos}/{total}, first_names={list(out.keys())[:3]}")
            if ok >= 5:
                open(os.path.join(out_dir, "coalesced_ini.json"), "w", encoding="utf-8").write(json.dumps(out, indent=2))
