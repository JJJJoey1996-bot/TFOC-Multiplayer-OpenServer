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
        nl = struct.unpack_from("<i", raw, pos)[0]; pos += 4
        nb = (-nl) * 2 if nl < 0 else nl
        nraw = raw[pos:pos + nb]; pos += nb
        nul_n = 2 if nl < 0 else 1
        nd = bytearray(nb)
        if nl < 0:
            for i in range(0, max(0, nb - 2), 2):
                nd[i] = nraw[i] ^ KEY[kidx % kl]; kidx += 1
                nd[i+1] = nraw[i+1] ^ KEY[kidx % kl]; kidx += 1
        else:
            for i in range(max(0, nb - 1)):
                nd[i] = nraw[i] ^ KEY[kidx % kl]; kidx += 1
        name = bytes(nd[:-nul_n]).decode("utf-16le" if nl < 0 else "latin1", "replace") if nb >= nul_n else ""

        bl = struct.unpack_from("<i", raw, pos)[0]; pos += 4
        bb = (-bl) * 2 if bl < 0 else bl
        braw = raw[pos:pos + bb]; pos += bb
        nul_b = 2 if bl < 0 else 1
        bd = bytearray(bb)
        if bb >= nul_b:
            if bl < 0:
                # Test if UTF-16LE XORs per byte incl NUL? Note Subtitles had tail R\x00\x00\x00 -> try exact char XOR or byte XOR with trailing 1x NUL
                for i in range(bb - 2):
                    bd[i] = braw[i] ^ KEY[kidx % kl]; kidx += 1
            else:
                for i in range(bb - 1):
                    bd[i] = braw[i] ^ KEY[kidx % kl]; kidx += 1
            text = bytes(bd[:-nul_b]).decode("utf-16le" if bl < 0 else "latin1", "replace")
        else:
            text = ""
        out[name] = text
    return out

# Check Subtitles.int specifically!
r = open(r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Localization\Cooked\PC\Coalesced.int", "rb").read()
p = 4; ki = 0; kl = len(KEY)
for i in range(11):
    nl = struct.unpack_from("<i", r, p)[0]; p += 4; nb = (-nl)*2 if nl < 0 else nl; nr = r[p:p+nb]; p += nb
    if nl > 0:
        nd = bytes(nr[j] ^ KEY[(ki+j)%kl] for j in range(nb-1)); ki += nb-1
    bl = struct.unpack_from("<i", r, p)[0]; p += 4; bb = (-bl)*2 if bl < 0 else bl; br = r[p:p+bb]; p += bb
    if bl > 0 and bb > 0:
        bd = bytes(br[j] ^ KEY[(ki+j)%kl] for j in range(bb-1)); ki += bb-1
    elif bl < 0:
        # In UE3/High Moon, UTF-16LE high bytes are XORed? Check br[:20]!
        print(f"i={i} UTF16 name={nd} bl={bl} raw[:24]={br[:24].hex()}")
        print("  byte-xor:", bytes(br[j]^KEY[(ki+j)%kl] for j in range(30)).decode("utf-16le","replace"))
        print("  even-byte-xor:", bytes((br[j]^KEY[(ki+j//2)%kl] if j%2==0 else br[j]) for j in range(40)).decode("utf-16le","replace"))
        # Try finding which offset matches "%ROOTDIR%" on i=10!
        p10 = p
        nl10 = struct.unpack_from("<i", r, p10)[0]; nr10 = r[p10+4:p10+4+nl10]
        for off in range(kl):
            if bytes(nr10[j]^KEY[(off+j)%kl] for j in range(9)) == b"%ROOTDIR%":
                print(f"  NEXT FILE (i=10) matches kidx%kl={off}! delta={ (off - (ki%kl)) % kl } (bb={bb}, bb-2={bb-2}, char={-bl-1})")
                print(f"  i=10 name:", bytes(nr10[j]^KEY[(off+j)%kl] for j in range(nl10-1)))
        ki += bb - 2
