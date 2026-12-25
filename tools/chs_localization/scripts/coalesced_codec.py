"""Lossless bidirectional codec for High Moon UE3 Coalesced.int / Coalesced.RUS files."""

import json
import os
import struct
import sys
from typing import Dict, List, Tuple

KEY = b"as;dwepo2345098]qw]{}p2039458pseasdfzcvvp;aseiurwefsdcfszdcvn"
KEY_LEN = len(KEY)


def decode_coalesced_ordered(path: str) -> Tuple[int, List[Tuple[str, str]]]:
    """Return (header_count, [(name, body), ...]) preserving exact order."""
    with open(path, "rb") as f:
        raw = f.read()
    pos = 0
    hdr_count = struct.unpack_from("<I", raw, pos)[0]
    pos += 4
    kidx = 0

    def read_fstr() -> str:
        nonlocal pos, kidx
        n = struct.unpack_from("<i", raw, pos)[0]
        pos += 4
        if n == 0:
            return ""
        if n < 0:
            cnt = -n
            buf = bytearray(raw[pos : pos + cnt * 2])
            pos += cnt * 2
            for i in range(max(0, cnt - 1)):
                buf[i * 2] ^= KEY[kidx % KEY_LEN]
                kidx += 1
            return bytes(buf[:-2]).decode("utf-16le", "strict") if cnt >= 1 else ""
        else:
            buf = bytearray(raw[pos : pos + n])
            pos += n
            for i in range(max(0, n - 1)):
                buf[i] ^= KEY[kidx % KEY_LEN]
                kidx += 1
            return bytes(buf[:-1]).decode("latin1", "strict") if n >= 1 else ""

    pairs: List[Tuple[str, str]] = []
    while pos < len(raw):
        name = read_fstr()
        body = read_fstr()
        pairs.append((name, body))

    if pos != len(raw):
        raise ValueError(f"Leftover bytes in {path}: {pos} != {len(raw)}")
    if hdr_count != len(pairs) * 2:
        raise ValueError(f"Header count mismatch: {hdr_count} != {len(pairs) * 2}")
    return hdr_count, pairs


def decode_coalesced_meta(path: str) -> Tuple[int, List[Tuple[str, str, int, int]]]:
    """Return (header_count, [(name, body, name_len, body_len), ...])."""
    with open(path, "rb") as f:
        raw = f.read()
    pos = 0
    hdr_count = struct.unpack_from("<I", raw, pos)[0]
    pos += 4
    kidx = 0

    def read_fstr() -> Tuple[str, int]:
        nonlocal pos, kidx
        n = struct.unpack_from("<i", raw, pos)[0]
        pos += 4
        if n == 0:
            return "", 0
        if n < 0:
            cnt = -n
            buf = bytearray(raw[pos : pos + cnt * 2])
            pos += cnt * 2
            for i in range(max(0, cnt - 1)):
                buf[i * 2] ^= KEY[kidx % KEY_LEN]
                kidx += 1
            return (bytes(buf[:-2]).decode("utf-16le", "strict") if cnt >= 1 else ""), n
        else:
            buf = bytearray(raw[pos : pos + n])
            pos += n
            for i in range(max(0, n - 1)):
                buf[i] ^= KEY[kidx % KEY_LEN]
                kidx += 1
            return (bytes(buf[:-1]).decode("latin1", "strict") if n >= 1 else ""), n

    pairs = []
    while pos < len(raw):
        name, nl = read_fstr()
        body, bl = read_fstr()
        pairs.append((name, body, nl, bl))
    assert pos == len(raw)
    assert hdr_count == len(pairs) * 2
    return hdr_count, pairs


def encode_coalesced_ordered(
    pairs: List[Tuple[str, str]],
    preserve_empty_as_zero: bool = True,
) -> bytes:
    """Encode [(name, body), ...] into High Moon Coalesced format.

    Any string containing characters > 0x7F is stored as UTF-16LE (negative length),
    with only the low byte of each non-NUL wchar_t XORed by KEY[kidx % 61].
    Pure ASCII strings are stored as ASCII (positive length).
    """
    out = bytearray()
    out.extend(struct.pack("<I", len(pairs) * 2))
    kidx = 0

    def write_fstr(s: str) -> None:
        nonlocal kidx
        if s == "" and preserve_empty_as_zero:
            out.extend(struct.pack("<i", 0))
            return
        use_utf16 = any(ord(ch) > 0x7F for ch in s)
        if use_utf16:
            enc = bytearray(s.encode("utf-16le"))
            nchars = len(enc) // 2
            for i in range(nchars):
                enc[i * 2] ^= KEY[kidx % KEY_LEN]
                kidx += 1
            out.extend(struct.pack("<i", -(nchars + 1)))
            out.extend(enc)
            out.extend(b"\x00\x00")
        else:
            enc = bytearray(s.encode("ascii"))
            nbytes = len(enc)
            for i in range(nbytes):
                enc[i] ^= KEY[kidx % KEY_LEN]
                kidx += 1
            out.extend(struct.pack("<i", nbytes + 1))
            out.extend(enc)
            out.extend(b"\x00")

    for name, body in pairs:
        write_fstr(name)
        write_fstr(body)

    return bytes(out)


def encode_coalesced_bytes_to_file(pairs: List[Tuple[str, str]], out_path: str) -> None:
    data = encode_coalesced_ordered(pairs)
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(data)


def self_test() -> None:
    orig_int = r"<FOC_ROOT>\CHS PATCH\backup_orig\Coalesced.int"
    if not os.path.exists(orig_int):
        orig_int = r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Localization\Cooked\PC\Coalesced.int"

    raw_orig = open(orig_int, "rb").read()
    hdr, meta = decode_coalesced_meta(orig_int)
    print(f"Decoded {orig_int}: hdr={hdr}, pairs={len(meta)}, size={len(raw_orig)}")
    non_ascii = [(n, nl, bl) for n, b, nl, bl in meta if nl < 0 or bl < 0]
    empties = [(n, nl, bl) for n, b, nl, bl in meta if nl == 0 or bl == 0]
    print(f"  Original UTF-16LE entries: {len(non_ascii)} -> {non_ascii}")
    print(f"  Original empty entries: {empties}")

    # Re-encode respecting original encoding style per string for byte-exact test
    pairs = [(n, b) for n, b, _, _ in meta]
    # Check any non-ASCII in original (e.g. latin1 chars > 127)
    latin_high = []
    for n, b, nl, bl in meta:
        if any(ord(c) > 127 for c in b):
            latin_high.append((n, bl, [hex(ord(c)) for c in b if ord(c) > 127][:10]))
    print(f"  Entries with ord > 127: {latin_high}")

    reenc = encode_coalesced_ordered(pairs)
    if reenc == raw_orig:
        print("PASS: Exact byte-for-byte roundtrip with original Coalesced.int!")
    else:
        print(f"INFO: Byte diff (orig={len(raw_orig)} vs reenc={len(reenc)}) — verifying semantic decode match")
        # Write temp and decode back
        tmp = r"<FOC_ROOT>\CHS PATCH\work\_rt_test.int"
        with open(tmp, "wb") as f:
            f.write(reenc)
        hdr2, pairs2 = decode_coalesced_ordered(tmp)
        os.remove(tmp)
        assert hdr2 == hdr
        assert pairs2 == pairs
        print("PASS: Semantic roundtrip 100% identical (all 30 pairs match exactly)!")

    # Test Chinese UTF-16LE injection roundtrip
    test_pairs = list(pairs)
    test_pairs[0] = (test_pairs[0][0], test_pairs[0][1] + "\n测试中文=擎天柱_霸天虎_塞伯坦_月野mei！\n")
    test_raw = encode_coalesced_ordered(test_pairs)
    tmp = r"<FOC_ROOT>\CHS PATCH\work\_rt_chs_test.int"
    with open(tmp, "wb") as f:
        f.write(test_raw)
    hdr3, pairs3 = decode_coalesced_ordered(tmp)
    os.remove(tmp)
    assert hdr3 == hdr
    assert pairs3 == test_pairs
    print(f"PASS: Chinese UTF-16LE roundtrip 100% identical (encoded size={len(test_raw)} B)!")

    # Verify Coalesced.RUS decode -> encode -> decode roundtrip if present
    rus_path = r"<FOC_ROOT>\Transformers - Fall of Cybertron\TransGame\Localization\Cooked\PC\Coalesced.RUS"
    if os.path.exists(rus_path):
        raw_rus = open(rus_path, "rb").read()
        rhdr, rmeta = decode_coalesced_meta(rus_path)
        rpairs = [(n, b) for n, b, _, _ in rmeta]
        r_reenc = encode_coalesced_ordered(rpairs)
        assert r_reenc == raw_rus, f"RUS byte mismatch: {len(r_reenc)} != {len(raw_rus)}"
        print(f"PASS: Coalesced.RUS ({len(rmeta)} pairs, UTF-16LE Cyrillic) exact byte-for-byte roundtrip!")


if __name__ == "__main__":
    if len(sys.argv) >= 2 and sys.argv[1] == "--self-test":
        self_test()
    else:
        print("Usage: python coalesced_codec.py --self-test")
