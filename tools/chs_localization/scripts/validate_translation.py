"""Automated QA validator for TFOC Simplified Chinese localization shards.

Checks:
1. Key / Section integrity & no missing/duplicate line indices vs source_entries.json
2. Exact placeholder / control tag preservation (%s, %d, {0}, `n, <font>, [BUTTON], etc.)
3. Glossary forbidden variants enforcement (parsed dynamically from GLOSSARY.md `## 禁用混用表`)
4. Zero mojibake / replacement chars / invalid control characters
5. Font glyph coverage check against Sarasa UI SC TTF + built UI_GFxFonts_p.xxx
6. Optional UI button length warning for short P0 UI entries
7. Untranslated English residue detection (ignores pure placeholders/numbers/URLs/brand acronyms)
"""

import argparse
import glob
import json
import os
import re
import struct
import sys
from collections import Counter
from typing import Dict, List, Set, Tuple

CHS_ROOT = r"<FOC_ROOT>\CHS PATCH"
SRC_JSON = os.path.join(CHS_ROOT, "work", "source_entries.json")
GLOSSARY_MD = os.path.join(CHS_ROOT, "GLOSSARY.md")
FONT_PKG = os.path.join(CHS_ROOT, "work", "UI_GFxFonts_p.xxx")

PLACEHOLDER_RE = re.compile(
    r"(?:%[0-9]*\.?[0-9]*[sdifuxXeEgGc%]|\{[A-Za-z0-9_]+\}|`[nrtpcgixmbkuq]|\\n|<<[^>]+>>|<[^>]+>|\[[A-Z0-9_]{2,}\])"
)
HAS_ALPHA_RE = re.compile(r"[A-Za-z]{2,}")
HAS_CJK_RE = re.compile(r"[\u4e00-\u9fff]")

# Whitelisted English-only strings that should stay ASCII
ASCII_WHITELIST_RE = re.compile(
    r"^(?:[\d\s\W_]+|[A-Z0-9_\-\.\:\/\\]+|http\S+|www\.\S+|Xbox.*|PlayStation.*|Windows.*|DirectX.*|Steam.*|NVIDIA.*|AMD.*|Intel.*|PC|OK|FPS|MSAA|FXAA|V-Sync|VSync|FOV|HUD|UI|DLC|PVP|XP|ID|IP|LAN|WAN|NAT|UDP|TCP|DNS|HTTP|SSL|CPU|GPU|RAM|GB|MB|KB|Hz|kHz|dB|X\d+|A\d+|B\d+|C\d+|E\d+|L\d+|M\d+|R\d+|S\d+|T\d+|W\d+|F\d+|Ctrl|Alt|Shift|Tab|Esc|Enter|Space|Del|Ins|Home|End|PgUp|PgDn|WASD|Q|E|R|F|G|C|V|B|X|Z|1|2|3|4|5|6|7|8|9|0|\{[^}]+\}|<[^>]+>|%\w+|`[a-z])$",
    re.I,
)


def parse_forbidden_table(md_path: str) -> List[Tuple[str, List[str], str]]:
    """Parse `## 禁用混用表` markdown table: | 正确译名 | 禁用词（逗号分隔） | 说明 |"""
    rules = []
    if not os.path.exists(md_path):
        return rules
    txt = open(md_path, "r", encoding="utf-8").read()
    m = re.search(r"##\s*禁用混用表.*?\n(.*?)(?:\n##\s|\Z)", txt, re.S)
    if not m:
        return rules
    for ln in m.group(1).splitlines():
        ln = ln.strip()
        if not ln.startswith("|"):
            continue
        cols = [c.strip().strip("`") for c in ln.strip("|").split("|")]
        if len(cols) < 2:
            continue
        if cols[0].startswith("---") or "正确译名" in cols[0]:
            continue
        good = cols[0]
        bad_list = [b.strip().strip("`") for b in re.split(r"[,，、/]", cols[1]) if b.strip()]
        note = cols[2] if len(cols) >= 3 else ""
        if bad_list:
            rules.append((good, bad_list, note))
    return rules


def load_font_codepoints(pkg_path: str) -> Set[int]:
    """Read supported Unicode codepoints from Font id=1 (RegisterDemiBold) in UI_GFxFonts_p.xxx."""
    if not os.path.exists(pkg_path):
        return set()
    raw = open(pkg_path, "rb").read()
    exp_off = struct.unpack_from("<I", raw, 4 + 4 + 20 + 4 + 4 + 5 + 4 + 4 + 4 + 4)[0]
    ssz, soff = struct.unpack_from("<ii", raw, exp_off + 32)
    e1 = raw[soff : soff + ssz]
    ix = e1.find(b"GFX")
    body = e1[ix + 8 :]
    nbits = body[0] >> 3
    rect_bytes = (5 + 4 * nbits + 7) // 8
    tp = rect_bytes + 4
    while tp + 2 <= len(body):
        tc = struct.unpack_from("<H", body, tp)[0]
        tp += 2
        tcode = tc >> 6
        tlen = tc & 0x3F
        if tlen == 0x3F:
            tlen = struct.unpack_from("<I", body, tp)[0]
            tp += 4
        tb = body[tp : tp + tlen]
        tp += tlen
        if tcode == 75:
            fid = struct.unpack_from("<H", tb, 0)[0]
            if fid == 1:
                flags = tb[2]
                fnlen = tb[4]
                p = 5 + fnlen
                ng = struct.unpack_from("<H", tb, p)[0]
                p += 2
                off_base = p
                if flags & 0x08:
                    p += ng * 4
                    ct_off = struct.unpack_from("<I", tb, p)[0]
                else:
                    p += ng * 2
                    ct_off = struct.unpack_from("<H", tb, p)[0]
                ct_pos = off_base + ct_off
                if flags & 0x04:
                    return set(struct.unpack_from(f"<{ng}H", tb, ct_pos))
                return set(tb[ct_pos : ct_pos + ng])
        if tcode == 0:
            break
    return set()


def load_shards(patterns: List[str]) -> Tuple[Dict[Tuple[int, int], str], List[str]]:
    merged: Dict[Tuple[int, int], str] = {}
    dups = []
    for pat in patterns:
        for p in sorted(glob.glob(pat)):
            data = json.load(open(p, "r", encoding="utf-8"))
            if isinstance(data, dict) and "entries" in data:
                for e in data["entries"]:
                    zh = e.get("zh")
                    if zh is None:
                        continue
                    key = (int(e["fi"]), int(e["i"]))
                    if key in merged:
                        dups.append(f"Duplicate {key} in {os.path.basename(p)}")
                    merged[key] = zh
    return merged, dups


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--shards", nargs="+", required=True)
    ap.add_argument("--check-coverage", choices=["none", "P0", "P0P1", "all"], default="none")
    ap.add_argument("--font-pkg", default=FONT_PKG)
    ap.add_argument("--glossary", default=GLOSSARY_MD)
    ap.add_argument("--report", default=None)
    args = ap.parse_args()

    src = json.load(open(SRC_JSON, "r", encoding="utf-8"))
    tr_map, dups = load_shards(args.shards)
    forbidden = parse_forbidden_table(args.glossary)
    font_cps = load_font_codepoints(args.font_pkg)

    errors = list(dups)
    warnings = []
    missing_glyphs: Counter = Counter()
    untranslated = []
    ph_mismatch = []
    term_violations = []
    missing_entries = []

    checked = 0
    translated = 0

    for fobj in src["files"]:
        fi = fobj["fi"]
        short = fobj["short"]
        prio = fobj["prio"]
        if prio == "SKIP":
            continue
        for rec in fobj["records"]:
            if rec["kind"] != "kv":
                continue
            li = rec["i"]
            en = rec["val"]
            key = (fi, li)
            if key not in tr_map:
                if (
                    (args.check_coverage == "P0" and prio == "P0")
                    or (args.check_coverage == "P0P1" and prio in ("P0", "P1"))
                    or (args.check_coverage == "all")
                ):
                    if en.strip() and HAS_ALPHA_RE.search(en) and not ASCII_WHITELIST_RE.match(en.strip()):
                        missing_entries.append(f"[{short}] {rec['section']}.{rec['key']}={en[:80]}")
                continue

            checked += 1
            zh = tr_map[key]
            if zh != en:
                translated += 1

            # 1. Placeholder / control tag exact multiset match
            en_ph = Counter(PLACEHOLDER_RE.findall(en))
            zh_ph = Counter(PLACEHOLDER_RE.findall(zh))
            if en_ph != zh_ph:
                # Allow replacing raw literal \n? No, require exact!
                ph_mismatch.append(
                    f"[{short}] ({fi},{li}) {rec['section']}.{rec['key']}: EN={dict(en_ph)} vs ZH={dict(zh_ph)}"
                )

            # 2. Invalid control / replacement char check
            if "\ufffd" in zh:
                errors.append(f"[{short}] ({fi},{li}) replacement char U+FFFD in: {zh[:60]}")
            for ch in zh:
                if ord(ch) < 0x20 and ch not in ("\r", "\n", "\t"):
                    errors.append(f"[{short}] ({fi},{li}) control char 0x{ord(ch):02X}")

            # 3. Forbidden term variants
            for good, bad_list, note in forbidden:
                for bad in bad_list:
                    if bad and bad in zh:
                        term_violations.append(
                            f"[{short}] ({fi},{li}) {rec['key']}: found forbidden '{bad}' (should be '{good}') in {zh[:60]}"
                        )

            # 4. Missing glyph check
            if font_cps:
                for ch in zh:
                    oc = ord(ch)
                    if oc >= 0x20 and oc not in font_cps:
                        missing_glyphs[ch] += 1

            # 5. Untranslated residue check (warning)
            if zh == en and len(en.strip()) >= 4 and HAS_ALPHA_RE.search(en) and not ASCII_WHITELIST_RE.match(en.strip()):
                # Strip placeholders and re-check
                stripped = PLACEHOLDER_RE.sub("", en).strip()
                if len(stripped) >= 4 and HAS_ALPHA_RE.search(stripped):
                    untranslated.append(f"[{short}] ({fi},{li}) {rec['section']}.{rec['key']}={en[:80]}")

            # 6. UI overflow warning for P0 short labels
            if prio == "P0" and HAS_CJK_RE.search(zh) and len(en) <= 18 and len(zh) > max(12, len(en) * 1.1 + 4):
                warnings.append(f"[OVERFLOW?] [{short}] {rec['section']}.{rec['key']}: EN({len(en)})={en!r} -> ZH({len(zh)})={zh!r}")

    print(f"=== VALIDATION SUMMARY ===")
    print(f"Shards loaded entries: {len(tr_map)} | Checked: {checked} | Modified/Translated: {translated}")
    print(f"Glossary rules loaded: {len(forbidden)} | Font glyphs loaded: {len(font_cps)}")
    print(f"Errors (dups/ctrl/FFFD): {len(errors)}")
    print(f"Placeholder mismatches:  {len(ph_mismatch)}")
    print(f"Term violations:         {len(term_violations)}")
    print(f"Missing coverage:        {len(missing_entries)}")
    print(f"Missing font glyphs:     {len(missing_glyphs)} unique ({sum(missing_glyphs.values())} occurrences)")
    print(f"Untranslated warnings:   {len(untranslated)}")
    print(f"UI length warnings:      {len(warnings)}")

    if errors:
        print("\n--- ERRORS (first 20) ---")
        for x in errors[:20]:
            print(" ", x)
    if ph_mismatch:
        print("\n--- PLACEHOLDER MISMATCHES (first 30) ---")
        for x in ph_mismatch[:30]:
            print(" ", x)
    if term_violations:
        print("\n--- TERM VIOLATIONS (first 30) ---")
        for x in term_violations[:30]:
            print(" ", x)
    if missing_glyphs:
        print("\n--- MISSING GLYPHS (top 40) ---")
        print(" ", "".join(ch for ch, _ in missing_glyphs.most_common(80)))
    if missing_entries:
        print("\n--- MISSING COVERAGE (first 20) ---")
        for x in missing_entries[:20]:
            print(" ", x)

    if args.report:
        with open(args.report, "w", encoding="utf-8") as f:
            json.dump({
                "checked": checked,
                "translated": translated,
                "errors": errors,
                "ph_mismatch": ph_mismatch,
                "term_violations": term_violations,
                "missing_coverage": missing_entries,
                "missing_glyphs": dict(missing_glyphs),
                "untranslated": untranslated[:200],
                "overflow_warnings": warnings[:200],
            }, f, ensure_ascii=False, indent=2)
        print(f"Wrote detailed report -> {args.report}")

    fatal = len(errors) + len(ph_mismatch) + len(term_violations) + len(missing_entries)
    if fatal > 0:
        print(f"\nFAIL: {fatal} blocking issue(s) found.")
        sys.exit(1)
    print("\nPASS: Zero blocking issues!")


if __name__ == "__main__":
    main()
