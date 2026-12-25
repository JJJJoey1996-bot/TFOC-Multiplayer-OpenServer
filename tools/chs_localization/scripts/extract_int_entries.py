"""Extract Coalesced.int into structured JSON entries preserving exact line order & INI sections."""

import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(__file__))
from coalesced_codec import decode_coalesced_ordered

CHS_ROOT = r"<FOC_ROOT>\CHS PATCH"
SRC_INT = os.path.join(CHS_ROOT, "backup_orig", "Coalesced.int")
OUT_JSON = os.path.join(CHS_ROOT, "work", "source_entries.json")

# Priority classification
P0_FILES = {
    "UIText.int",
    "TransContent.int",
    "Descriptions.int",
    "TransGame_PC.int",
    "UIText_PC.int",
    "DLCMaps__TransGame.int",
    "OnlineSubsystemDemonware.int",
    "Engine.int",
    "Core.int",
    "Startup.int",
    "Launch.int",
    "OnlineSubsystemGameSpy.int",
    "XWindow.int",
}
P1_FILES = {
    "Switchboard.int",
    "TransGame.int",
    "Subtitles.int",
}
P2_FILES = {
    "UIText_360.int",
    "UIText_PS3.int",
    "TransGame_360.int",
    "TransGame_PS3.int",
    "Engine_360.int",
    "Engine_PS3.int",
}
SKIP_FILES = {
    "GFxUI.int",  # Contains FontLib/Fonts mappings - must stay untouched!
    "HM_Engine.int",  # Empty
}

PLACEHOLDER_RE = re.compile(
    r"(?:%[0-9]*\.?[0-9]*[sdifuxXeEgGc%]|\{[A-Za-z0-9_]+\}|`[nrt]|<[^>]+>|\[[A-Z0-9_]{2,}\])"
)


def parse_ini_lines(body: str):
    """Parse INI text into structured line records preserving exact formatting & blank lines."""
    # Detect dominant line ending
    if "\r\n" in body:
        eol = "\r\n"
    else:
        eol = "\n"
    had_trailing_nl = body.endswith(eol)
    lines = body.split(eol)
    if had_trailing_nl and lines and lines[-1] == "":
        lines = lines[:-1]

    section = ""
    records = []
    for idx, line in enumerate(lines):
        stripped = line.strip()
        if not stripped:
            records.append({"i": idx, "kind": "blank", "raw": line})
        elif stripped.startswith(";") or stripped.startswith("//"):
            records.append({"i": idx, "kind": "comment", "raw": line})
        elif stripped.startswith("[") and stripped.endswith("]") and "=" not in stripped:
            section = stripped[1:-1]
            records.append({"i": idx, "kind": "section", "section": section, "raw": line})
        elif "=" in line:
            eq = line.index("=")
            key = line[:eq]
            val = line[eq + 1 :]
            placeholders = PLACEHOLDER_RE.findall(val)
            records.append({
                "i": idx,
                "kind": "kv",
                "section": section,
                "key": key,
                "val": val,
                "ph": placeholders,
            })
        else:
            records.append({"i": idx, "kind": "other", "section": section, "raw": line})
    return eol, had_trailing_nl, records


def rebuild_ini_body(eol: str, had_trailing_nl: bool, records, translations: dict) -> str:
    """Rebuild INI body from records and translation dict {str(i): translated_val}."""
    out = []
    for rec in records:
        k = rec["kind"]
        if k == "kv":
            idx_s = str(rec["i"])
            val = translations.get(idx_s, rec["val"])
            out.append(f"{rec['key']}={val}")
        else:
            out.append(rec["raw"])
    text = eol.join(out)
    if had_trailing_nl:
        text += eol
    return text


def main():
    hdr, pairs = decode_coalesced_ordered(SRC_INT)
    files = []
    stats = {"P0": 0, "P1": 0, "P2": 0, "SKIP": 0}
    kv_stats = {"P0": 0, "P1": 0, "P2": 0, "SKIP": 0}

    for fi, (name, body) in enumerate(pairs):
        short = name.split("\\")[-1] if name else ""
        if short in SKIP_FILES:
            prio = "SKIP"
        elif short in P1_FILES:
            prio = "P1"
        elif short in P2_FILES:
            prio = "P2"
        else:
            prio = "P0"

        eol, had_nl, records = parse_ini_lines(body)
        kv_cnt = sum(1 for r in records if r["kind"] == "kv")
        stats[prio] += 1
        kv_stats[prio] += kv_cnt
        files.append({
            "fi": fi,
            "name": name,
            "short": short,
            "prio": prio,
            "eol": eol,
            "had_trailing_nl": had_nl,
            "kv_count": kv_cnt,
            "records": records,
        })

        # Verify exact lossless rebuild
        rebuilt = rebuild_ini_body(eol, had_nl, records, {})
        assert rebuilt == body, f"Rebuild mismatch on {name}!"

    out = {"header_count": hdr, "files": files}
    os.makedirs(os.path.dirname(OUT_JSON), exist_ok=True)
    with open(OUT_JSON, "w", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=False, indent=2)

    print(f"Extracted {len(files)} files -> {OUT_JSON}")
    print(f"File counts: {stats}")
    print(f"KV counts:   {kv_stats} (TOTAL={sum(kv_stats.values())})")
    for item in files:
        print(f"  [{item['fi']:2d}] {item['prio']:4s} {item['kv_count']:5d} kv | {item['name']}")


if __name__ == "__main__":
    main()
