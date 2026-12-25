import hashlib
import os
import shutil

GAME_ROOT = r"<FOC_ROOT>\Transformers - Fall of Cybertron"
CHS_ROOT = r"<FOC_ROOT>\CHS PATCH"
BACKUP_DIR = os.path.join(CHS_ROOT, "backup_orig")

REL_FILES = [
    r"TransGame\Localization\Cooked\PC\Coalesced.int",
    r"TransGame\CookedPC\UI_GFxFonts_p.xxx",
    r"TransGame\CookedPC\EngineFonts.xxx",
    r"TransGame\CookedPC\UI_TransEngineFonts_p.xxx",
    r"TransGame\CookedPC\Startup_int.xxx",
]

for d in ["backup_orig", "tools", "work", "fonts", "release", r"work\screenshots", r"work\shards_p0", r"work\shards_p1"]:
    os.makedirs(os.path.join(CHS_ROOT, d), exist_ok=True)


def sha1_file(path: str) -> str:
    h = hashlib.sha1()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest().upper()


sha_lines = []
for rel in REL_FILES:
    src = os.path.join(GAME_ROOT, rel)
    dst = os.path.join(BACKUP_DIR, os.path.basename(rel))
    if not os.path.exists(src):
        raise FileNotFoundError(f"Missing source file: {src}")
    if not os.path.exists(dst):
        shutil.copy2(src, dst)
        print(f"Backed up: {rel} -> {dst}")
    else:
        print(f"Backup already exists: {dst}")
    sz = os.path.getsize(dst)
    h = sha1_file(dst)
    src_h = sha1_file(src)
    assert h == src_h, f"Backup mismatch for {rel}: {h} != {src_h}"
    sha_lines.append(f"{h}  {sz:10d}  {rel}")
    print(f"  SHA1={h}  SIZE={sz}")

sha_path = os.path.join(BACKUP_DIR, "sha1.txt")
with open(sha_path, "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(sha_lines) + "\n")
print(f"Wrote {sha_path}")
