import json
d = json.load(open(r"<FOC_ROOT>\TFOC_RE_DB\evidence\ue3_classes_dump.json", encoding="utf-8"))
print(f"Total dumped: {len(d)}")
for k, v in sorted(d.items()):
    print(f"{k:44s} super={v['super']:30s} props={len(v['props']):3d} funcs={len(v['funcs']):2d}")

# Print key classes' props!
for cn in ("NetDriver", "NetConnection", "SavedMove", "TnSavedMove", "Engine", "GameEngine",
           "WorldInfo", "Actor", "Pawn", "TnPawn", "TnPlayerPawn", "SkeletalMeshComponent",
           "OnlineSubsystemDemonware", "OnlineGameInterfaceDemonware", "OnlineProfileSettingsDemonware",
           "DemonwareStorageReaderWriter", "DemonwareKeyArchiveReaderWriter", "DemonwareStatsReaderWriter",
           "DemonwareGlobalCounterReaderWriter", "DemonwareGroupReaderWriter", "DemonwareLobbyService",
           "DemonwareSessionAdvertiser", "TnStoreUnlockHelper", "TnCustomCharacterOptions", "TnProfileSettings"):
    if cn not in d:
        continue
    v = d[cn]
    print(f"\n=== {cn} (super={v['super']}, def={v['default_obj']}, vt={v['default_vt']}) ===")
    for p in v["props"][:40]:
        dv = p.get("default", p.get("default_u32", p.get("default_num", "")))
        print(f"  +{p['off_hex']:5s} {p['type']:8s} {p['name']:40s} def={dv}")
    if len(v["props"]) > 40:
        print(f"  ... ({len(v['props']) - 40} more props in JSON)")
    if v["funcs"]:
        fstr = ", ".join(f"{f['name']}@{f['func_va']}" for f in v["funcs"][:20])
        print(f"  FUNCS({len(v['funcs'])}): {fstr}")
