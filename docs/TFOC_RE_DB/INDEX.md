# TFOC Reverse-Engineering Database — Master Index

Target binary: `Transformers - Fall of Cybertron\Binaries\TFOC.exe` (32-bit x86, High Moon Studios UE3, PE ImageBase `0x00400000`, non-ASLR, SHA1 `8EEA849008624D203578A089240A71C6A903D322`).

Audience: Autonomous engineering agents only. Keep all files in this directory structured, concise, English-only, and grounded in cited evidence.

## Status Legend

| Tag | Meaning |
| --- | --- |
| `VERIFIED` | Confirmed directly via disassembly, PE/binary decoding, live memory read, or runtime log trace. |
| `HYPOTHESIS` | Supported by partial strings, packet layouts, or engine architecture, but not yet directly verified by asm or live trace. |
| `TODO` | Specific gap requiring further static disassembly, live MP/Escalation capture, or patch prototyping. |

## Binary Fingerprint (`VERIFIED`)

| Field | Value | Source |
| --- | --- | --- |
| Machine | `0x014C` (x86 32-bit) | `evidence/pe_info.json` |
| TimeDateStamp | `1347326875` (2012-09-11 UTC) | `evidence/pe_info.json` |
| ImageBase | `0x00400000` | `evidence/pe_info.json` |
| AddressOfEntryPoint VA | `0x00F1ACFC` | `evidence/pe_info.json` |
| SizeOfImage | `27394048` (`0x01A20000`) | `evidence/pe_info.json` |
| Characteristics | `0x0122` (`LAA_4GB=true` in original backup too) | `evidence/pe_info.json` |
| DllCharacteristics | `0x8100` (`ASLR=false`, `DEP=true`; stock Steam `TFOC.exe` is `0x8140`, auto-cleared by `TFOC_Launcher.exe` with backup) | `evidence/pe_info.json`, `common/pe_laa.hpp` |
| Imported DLLs | 25 (`steam_api.dll`, `DINPUT8.dll`, `XINPUT1_3.dll`, `d3d9.dll`, `WSOCK32.dll`, `WS2_32.dll`, `WINMM.dll`, `fmodex.dll`, `binkw32.dll`, etc.) | `evidence/pe_info.json` |
| SHA1 (tested non-ASLR) | `8EEA849008624D203578A089240A71C6A903D322` (also accepts stock Steam `237F8BBD...` and patched Steam `CCA0091812EAB1BA5E1247181EE28500B8035110`) | `tfoc_fix_asi/main.cpp`, `tfoc_net_proxy/dllmain.cpp` |
| UE3 Object Counts (live snapshot) | `4,761` UClasses, `70,016` GObjects, `78,539` GNames | `evidence/ue3_discovered_classes.json` |
| Coalesced Configs | `15` INIs in `Coalesced.ini`; `30` entries (`24` unique basenames) in `Coalesced.int` | `evidence/coalesced_ini.json`, `evidence/coalesced_int.json` |

## Directory Map

### Core Documents (Root)
| File | Purpose |
| --- | --- |
| [INDEX.md](INDEX.md) | Master index, binary fingerprint, status legend, evidence & script inventory. |
| [AGENT_HANDOFF.md](AGENT_HANDOFF.md) | Mandatory agent protocol, patch workspace paths, High Moon UE3 encodings, `Coalesced` cipher, live probing rules, safety constraints. |
| [FUNC_TABLE.md](FUNC_TABLE.md) | Human-scannable / agent-indexed table of verified VAs, vtable slots, Demonware RPCs (`service_id`/`task_id`), hooks, and native helpers. |
| [func_table.json](func_table.json) | Machine-readable mirror of `FUNC_TABLE.md`. |
| [OFFSETS_STRUCTS.md](OFFSETS_STRUCTS.md) | Class/struct field offsets, default values, and caveats across camera, engine, netdriver, saved move, Demonware, unlocks, and replication. |
| [offsets.json](offsets.json) | Machine-readable mirror of `OFFSETS_STRUCTS.md`. |
| [CROSSREF_MAP.md](CROSSREF_MAP.md) | Symptom -> root cause -> VA/offset/INI -> recommended patch target (`TFOCFix.asi`, `tfoc_server.exe`, `dinput8.dll`, `winmm.dll`, INI override) matrix. |

### Domain Deep Dives (`domains/`)
| File | Scope | Status |
| --- | --- | --- |
| [domains/01_camera_and_input.md](domains/01_camera_and_input.md) | Mouse vs gamepad pipeline, `HmCamera` strategy/behavior stack, Gyro4All v1->v3 fix proof, `Console Teletraan` clearance, `KbdBindings` `MouseY` defect. | `VERIFIED` (fix deployed & user-confirmed) |
| [domains/02_fps_tick_and_jitter.md](domains/02_fps_tick_and_jitter.md) | MP/Escalation model jitter, FPS caps (`30`/`60`), `FPS=` fixed-timestep slow-mo bug, `NetServerMaxTickRate=30` vs `NetUpdateFrequency=100`, `TimeStepSeconds=0.033`, live `ESC_Ark_BASE_m` findings. | `VERIFIED` (live MP repro still `TODO`) |
| [domains/03_p2p_netcode_and_lag_comp.md](domains/03_p2p_netcode_and_lag_comp.md) | `TDwNetDriver`/`TcpNetDriver`, 7 KB/s `MaxInternetClientRate`, `bDynamicNetSpeed`, `SavedMove`/`TnSavedMove`, timeouts, Demonware NAT/STUN/QoS, UDP `0x0E` unknown, SDR relay interaction. | `VERIFIED` / partial `TODO` |
| [domains/04_mp_content_unlocks.md](domains/04_mp_content_unlocks.md) | 92 DLC customization sections, 2 DLC weapons, 4 DLC map alt-characters, Steam AppIDs `213153/213154/213155`, 38 `TnStoreUnlockHelper` entries, `EnableDevelopmentStore`, hidden playlists `2`/`4`, `TransChallenges.ini`. | `VERIFIED` (runtime unlock hook `TODO`) |
| [domains/05_pc_port_defects.md](domains/05_pc_port_defects.md) | Complete PC-port defect catalog (FPS, net caps, mouse smoothing, `UIJoystickDeadZone=0.96`, texture pool `200`, telemetry URLs, affinity probe debunk, `timeBeginPeriod`, `Coalesced` cipher, `GNames` packing). | `VERIFIED` |
| [domains/06_offline_save_and_teletraan.md](domains/06_offline_save_and_teletraan.md) | `"Communicating with Teletraan 1..."` wait root cause, `transprofile`/`CustomChar`, Demonware `svc=10/15/4/23/28/11` drops in `tfoc_server.exe`, packet traces, persistence implementation spec. | `VERIFIED` (server impl `TODO`) |

### Evidence Artifacts (`evidence/`)
| File | Contents |
| --- | --- |
| `evidence/pe_info.json` | Full PE header, sections, 25 imported DLLs and symbols. |
| `evidence/dw_strings.json` | Initial Demonware string scan (superseded by `tfoc_strings_categorized.json` and `dw_rpc_hints.json`). |
| `evidence/dw_rpc_hints.json` | Extracted Demonware RPC names, source filenames, and log xrefs. |
| `evidence/dw_service_map.json` | 36 `initTask(buf, service_id)` call sites mapped to Demonware RPC names. |
| `evidence/tfoc_strings_categorized.json` | Categorized ASCII and UTF-16LE strings (`bdStorage`, `bdKeyArchive`, `bdStats`, `bdQoS`, `Unlock`, `DLC`, etc.). |
| `evidence/ue3_classes_dump.json` | Live dump of 115 UE3 classes with property names, types, offsets, and defaults. |
| `evidence/ue3_classes_summary.txt` | Text summary of `ue3_classes_dump.json` (658 lines). |
| `evidence/ue3_discovered_classes.json` | Total class/object/name counts and 620 keyword-matched class names. |
| `evidence/interesting_gnames.json` | 610 filtered high-signal `GNames` entries. |
| `evidence/live_engine_snapshot.json` | Live `GEngine` pointer, vtable, and FPS cap field snapshot (`TFOCFix` active at 120). |
| `evidence/live_domain_details.json` | Live defaults for `NetDriver`, `TDwNetDriver`, `TcpNetDriver`, `OnlineSubsystemDemonware`, `TnProfileSettings`, `PC`, `WorldInfo`, `Actor`, and Demonware reader/writer class layouts. |
| `evidence/live_escalation_snapshot.json` | Live `ESC_Ark_BASE_m` snapshot (`WorldInfo`, `TnPlayerPawn`, `Default__TnStoreUnlockHelper`, process affinity mask `0xfff`). |
| `evidence/coalesced_ini.json` | Fully decoded `Coalesced.ini` (15 INIs, verified `pos == len(raw)`). |
| `evidence/coalesced_int.json` | Fully decoded `Coalesced.int` (30 localization files, verified `pos == len(raw)`). |
| `evidence/coalesced_high_signal.txt` | Filtered high-signal lines from `Coalesced.ini` and `Coalesced.int` (510 lines). |
| `evidence/re_coalesced_and_netcode.txt` | Earlier netcode/Coalesced analysis dump (472 lines). |
| `evidence/re_dw_and_coalesced.txt` | Earlier Demonware/Coalesced analysis dump (212 lines). |
| `evidence/final_static_extraction.json` | Exact DLC section counts/IDs, `TransChallenges`/`TransPlaylists` stats, full `PC-TransEngine`/`Game`/`Input` sections, 17 `0x01511ED0` refs, `bdQoSProbe` xrefs, key `dumpbin` disassemblies, and key UE3 class properties. |

### Scripts (`scripts/`)
| File | Role | Status |
| --- | --- | --- |
| `scripts/audit_tfoc_static.py` | PE header, imports, section table, and initial string audit -> `pe_info.json`, `dw_strings.json`. | Keep |
| `scripts/dump_ue3_mega.py` | Live memory dump of `GNames`, `GObjects`, `GEngine`, and 115 UE3 classes -> `ue3_*.json`, `live_engine_snapshot.json`. | Keep |
| `scripts/dump_ue3_domain_details.py` | Targeted live dump of NetDriver, Demonware, Unlock, Replication, `PC`, `WorldInfo` -> `live_domain_details.json`. | Keep |
| `scripts/dump_live_escalation.py` | Launches `ESC_Ark_BASE_m`, samples live `WorldInfo`/`Pawn`/`TnStoreUnlockHelper`/affinity -> `live_escalation_snapshot.json`. | Keep |
| `scripts/disasm_core_targets.py` | String xref scanner + `dumpbin /DISASM` wrapper + backup zip LAA check. | Keep |
| `scripts/re_coalesced_and_netcode.py` | Early Coalesced/netcode scanner -> `re_coalesced_and_netcode.txt`. | Keep |
| `scripts/re_dw_and_coalesced.py` | Demonware RPC + Coalesced key hunter -> `dw_rpc_hints.json`, `re_dw_and_coalesced.txt`. | Keep |
| `scripts/re_final_gaps.py` | Scans `initTask` (`0x00F2C000`) callers -> `dw_service_map.json`. | Keep |
| `scripts/decode_all_coalesced.py` | Clean full decoder for `Coalesced.ini` and `Coalesced.int` -> `coalesced_*.json`, `coalesced_high_signal.txt`. | Keep (canonical) |
| `scripts/summarize_ue3_dump.py` | Formats `ue3_classes_dump.json` -> `ue3_classes_summary.txt`. | Keep |
| `scripts/extract_unlocks_and_net_asm.py` | Extracts exact DLC counts, INI sections, `0x01511ED0` refs, `bdQoSProbe` xrefs, and key disassemblies -> `final_static_extraction.json`. | Keep |
| `scripts/crack_coalesced.py`, `scripts/decode_coalesced.py`, `scripts/fix_coalesced_int.py` | Intermediate cipher-cracking helpers superseded by `decode_all_coalesced.py`. | Superseded |

## Quick Problem-to-Doc Routing

| Target Fix Area | Read First |
| --- | --- |
| Gyro / camera / mouse vs gamepad | `domains/01_camera_and_input.md`, `OFFSETS_STRUCTS.md` |
| MP / Escalation model jitter & FPS | `domains/02_fps_tick_and_jitter.md`, `CROSSREF_MAP.md` |
| P2P lag comp, rubberbanding, SDR tuning | `domains/03_p2p_netcode_and_lag_comp.md`, `FUNC_TABLE.md` |
| Default unlock all MP content & DLC | `domains/04_mp_content_unlocks.md`, `evidence/final_static_extraction.json` |
| PC-port defects & optimization | `domains/05_pc_port_defects.md`, `evidence/final_static_extraction.json` |
| Offline personal save & Teletraan 1 wait | `domains/06_offline_save_and_teletraan.md`, `FUNC_TABLE.md` |
