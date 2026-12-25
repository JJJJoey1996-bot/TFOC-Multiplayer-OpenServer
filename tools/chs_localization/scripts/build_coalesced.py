"""Build Coalesced.int from source_entries.json + one or more translation shard JSONs."""

import argparse
import glob
import json
import os
import sys
from typing import Dict

sys.path.insert(0, os.path.dirname(__file__))
from coalesced_codec import decode_coalesced_ordered, encode_coalesced_bytes_to_file
from extract_int_entries import rebuild_ini_body

CHS_ROOT = r"<FOC_ROOT>\CHS PATCH"
SRC_JSON = os.path.join(CHS_ROOT, "work", "source_entries.json")
ORIG_INT = os.path.join(CHS_ROOT, "backup_orig", "Coalesced.int")


def load_translations(paths) -> Dict[int, Dict[str, str]]:
    """Load merged translations as {fi: {str(line_idx): translated_val}}.

    Supports shard format:
      {"entries": [{"fi": 16, "i": 659, "zh": "战役模式"}, ...]}
    or dict format:
      {"16": {"659": "战役模式"}}
    """
    merged: Dict[int, Dict[str, str]] = {}
    for pat in paths:
        for p in sorted(glob.glob(pat)):
            data = json.load(open(p, "r", encoding="utf-8"))
            if isinstance(data, dict) and "entries" in data:
                for e in data["entries"]:
                    zh = e.get("zh")
                    if zh is None or zh == "":
                        continue
                    fi = int(e["fi"])
                    merged.setdefault(fi, {})[str(e["i"])] = zh
            elif isinstance(data, dict):
                for fi_s, kv in data.items():
                    if not fi_s.isdigit():
                        continue
                    fi = int(fi_s)
                    for idx_s, zh in kv.items():
                        if zh is not None and zh != "":
                            merged.setdefault(fi, {})[str(idx_s)] = zh
    return merged


def build(out_path: str, translation_paths, verify_roundtrip: bool = True, font_lib: str = None) -> None:
    src = json.load(open(SRC_JSON, "r", encoding="utf-8"))
    merged = load_translations(translation_paths)
    # Never overwrite SKIP files except optional FontLib redirect in TransGame GFxUI.int
    pairs = []
    translated_count = 0
    for fobj in src["files"]:
        fi = fobj["fi"]
        tr = {} if fobj["prio"] == "SKIP" else merged.get(fi, {})
        translated_count += len(tr)
        body = rebuild_ini_body(fobj["eol"], fobj["had_trailing_nl"], fobj["records"], tr)
        if font_lib and fobj["short"] == "GFxUI.int" and "TransGame" in fobj["name"]:
            old_line = "FontLib=UI_GFxFonts_p.Fonts_EFIGS_GFX"
            new_line = f"FontLib={font_lib}"
            assert old_line in body, f"Expected {old_line!r} in {fobj['name']}"
            body = body.replace(old_line, new_line, 1)
            print(f"Redirected GFxUI.int FontLib -> {font_lib}")
        pairs.append((fobj["name"], body))

    encode_coalesced_bytes_to_file(pairs, out_path)
    sz = os.path.getsize(out_path)
    print(f"Built {out_path}: {sz:,} B, {len(pairs)} files, {translated_count} translated lines")

    if verify_roundtrip:
        hdr2, pairs2 = decode_coalesced_ordered(out_path)
        assert hdr2 == len(pairs) * 2
        assert pairs2 == pairs, "Roundtrip mismatch after build!"
        print(f"[ROUNDTRIP OK] Verified {len(pairs2)} files decoded cleanly from {out_path}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--shards", nargs="*", default=[])
    ap.add_argument("--font-lib", default=None)
    args = ap.parse_args()
    build(args.out, args.shards, font_lib=args.font_lib)


if __name__ == "__main__":
    main()
