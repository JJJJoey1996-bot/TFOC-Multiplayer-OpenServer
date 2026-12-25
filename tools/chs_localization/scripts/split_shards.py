"""Split source_entries.json into balanced translation shards for parallel agent translation."""

import json
import os

CHS_ROOT = r"<FOC_ROOT>\CHS PATCH"
SRC_JSON = os.path.join(CHS_ROOT, "work", "source_entries.json")
P0_DIR = os.path.join(CHS_ROOT, "work", "shards_p0")
P1_DIR = os.path.join(CHS_ROOT, "work", "shards_p1")

os.makedirs(P0_DIR, exist_ok=True)
os.makedirs(P1_DIR, exist_ok=True)

src = json.load(open(SRC_JSON, "r", encoding="utf-8"))


def make_entries(fobj):
    out = []
    for r in fobj["records"]:
        if r["kind"] != "kv":
            continue
        out.append({
            "fi": fobj["fi"],
            "file": fobj["short"],
            "i": r["i"],
            "sec": r["section"],
            "key": r["key"],
            "en": r["val"],
            "ph": r["ph"],
        })
    return out


# Group P0 (plus P2 platform-variant files kept separate or bundled compactly)
p0_uitext = []
p0_gameplay = []
p0_engine = []
p2_console = []

for fobj in src["files"]:
    if fobj["prio"] == "SKIP":
        continue
    es = make_entries(fobj)
    if fobj["prio"] == "P0":
        if fobj["short"] in ("UIText.int", "UIText_PC.int"):
            p0_uitext.extend(es)
        elif fobj["short"] in ("TransContent.int", "Descriptions.int", "DLCMaps__TransGame.int", "TransGame_PC.int", "OnlineSubsystemDemonware.int"):
            p0_gameplay.extend(es)
        else:
            p0_engine.extend(es)
    elif fobj["prio"] == "P2":
        p2_console.extend(es)


def write_shard(path, entries, label):
    with open(path, "w", encoding="utf-8") as f:
        json.dump({"shard": label, "count": len(entries), "entries": entries}, f, ensure_ascii=False, indent=2)
    print(f"  {label}: {len(entries):4d} entries -> {os.path.basename(path)}")


print("=== P0 Shards ===")
# Split UIText (~1006) in 2 halves
mid_ui = len(p0_uitext) // 2
write_shard(os.path.join(P0_DIR, "p0_uitext_1.json"), p0_uitext[:mid_ui], "p0_uitext_1")
write_shard(os.path.join(P0_DIR, "p0_uitext_2.json"), p0_uitext[mid_ui:], "p0_uitext_2")
# Gameplay/MP content (~200-350)
# Note Descriptions.int appears in TransGame, HM_Engine, Engine — separate cleanly:
p0_trans_core = [e for e in p0_gameplay if e["fi"] in (0, 1, 8, 11, 14)]
p0_eng_core = p0_engine + [e for e in p0_gameplay if e["fi"] not in (0, 1, 8, 11, 14)]
write_shard(os.path.join(P0_DIR, "p0_content.json"), p0_trans_core, "p0_content")
mid_eng = len(p0_eng_core) // 2
write_shard(os.path.join(P0_DIR, "p0_engine_1.json"), p0_eng_core[:mid_eng], "p0_engine_1")
write_shard(os.path.join(P0_DIR, "p0_engine_2.json"), p0_eng_core[mid_eng:], "p0_engine_2")
write_shard(os.path.join(P0_DIR, "p2_console.json"), p2_console, "p2_console")

print("\n=== P1 Shards ===")
for fobj in src["files"]:
    if fobj["prio"] != "P1":
        continue
    es = make_entries(fobj)
    short = fobj["short"]
    if short == "Subtitles.int":
        write_shard(os.path.join(P1_DIR, "p1_subtitles.json"), es, "p1_subtitles")
    elif short == "TransGame.int":
        # Split into 6 sequential chunks (~457 entries each)
        n = 6
        sz = (len(es) + n - 1) // n
        for idx in range(n):
            chunk = es[idx * sz : (idx + 1) * sz]
            if chunk:
                write_shard(os.path.join(P1_DIR, f"p1_transgame_{idx+1}.json"), chunk, f"p1_transgame_{idx+1}")
    elif short == "Switchboard.int":
        # Split into 8 sequential chunks (~445 entries each) keeping dialogue context contiguous
        n = 8
        sz = (len(es) + n - 1) // n
        for idx in range(n):
            chunk = es[idx * sz : (idx + 1) * sz]
            if chunk:
                write_shard(os.path.join(P1_DIR, f"p1_switchboard_{idx+1}.json"), chunk, f"p1_switchboard_{idx+1}")
