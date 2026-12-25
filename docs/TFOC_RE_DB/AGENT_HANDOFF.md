# TFOC Agent Handoff Protocol

Strict operational reference for agents continuing reverse engineering or implementing fixes for *Transformers: Fall of Cybertron* (PC).

## 1. Workspace Layout & Hard Constraints

| Path | Role | Mutation Rule |
| --- | --- | --- |
| `<FOC_ROOT>\Transformers - Fall of Cybertron\` | Live game install (currently patched with FIX v3) | Never modify original `TFOC.exe` or `Coalesced.ini`/`Coalesced.int`. Runtime patches via ASI/DLL/INI overrides only. Preserve user `Binaries\Gyro4All\profiles\TFOC.ini` and `tfoc_fix.ini` (`Mode=lan`, `StickCamera`). |
| `<FOC_ROOT>\FIX\` | Clean green-copy release package (16 files) | Do not pollute with logs, dumps, `.obj`, or Valve binaries. |
| `<FOC_ROOT>\TRANSFORMERS.Fall.of.Cybertron原版备份.zip` | Original clean backup (contains original `TFOC.exe`, already `LAA_4GB=true`) | Read-only. |
| `<FOC_ROOT>\TFOC_RE_DB\` | This RE database (agent-facing, English-only) | Keep evidence and docs synchronized; no Chinese prose inside RE docs. |
| `<BUILD_SCRATCH>\tfoc_fix\` | Source tree for `dinput8.dll`, `TFOCFix.asi`, `tfoc_server.exe`, `tfoc_steam_relay.exe`, `TFOC_Launcher.exe` | Edit & build here, then copy binaries to `FIX\` and game dir. |
| `<BUILD_SCRATCH>\refs\Gyro4All\src\engines\tfoc\tfoc_engine.cpp` | Gyro4All native TFOC camera engine (`winmm.dll`) | Build & run `gyro4all_tests.exe` (`1971 checks, 0 failed` as of v3). |
| `<FOC_ROOT>\Console Teletraan-83-1-1-1759963328\` | Third-party DLC patch (cleared of camera conflict; see Domain 01) | Reference only. |
| `Ghost-Recon-Future-Soldier-Multiplayer-Fix` | Unrelated game reference mentioned by user | Do NOT reference or copy any code/design. |

### Safety & Quality Rules
1. Guard all hard-coded VA patches with `TFOC.exe` SHA1 check accepting the 3 verified builds (`8EEA849008624D203578A089240A71C6A903D322` tested non-ASLR, `237F8BBD...` stock Steam ASLR, and `CCA0091812EAB1BA5E1247181EE28500B8035110` launcher-patched Steam LAA+non-ASLR; see `tfoc_fix_asi/main.cpp::verify_exe_sha1`) and rebase every static VA via `exe_va()` (`GetModuleHandleW(nullptr) - 0x00400000`).
2. Kill any temporary `TFOC.exe` launched during live probing (`p.terminate(); p.wait()`). Do not leave orphaned `TFOC.exe` or `tfoc_server.exe` processes.
3. All `TFOC_RE_DB\` docs must label claims as `VERIFIED`, `HYPOTHESIS`, or `TODO`.
4. Note PowerShell 5.1 shell: no `&&`/`||`, prefer Python `.py` scripts over complex inline `python -c` quoting.
5. MSVC x86 `dumpbin.exe` path: `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.43.34808\bin\Hostx64\x86\dumpbin.exe`.
6. **Release Packaging & INI Defaults (`FIX\` & `steam foc multiplayer fix\`)**: Do NOT copy/bundle `TFOC.exe`, `steam_api.dll`, `steam_emu.ini`, `buddha.dll`, or `SKIDROW.ini` into `FIX\`. Leave the 3 user-placed `Binaries\` files in `steam foc multiplayer fix\` untouched. Default INIs keep all optimization/fix/unlock/control options ON (`OptimizeNetcode=1`, `DisableLobbyBestHost=1`, `MinRequiredPlayers=2`, `TargetFPS=60`, `UnlockAllDLC=1`, `UnlockAllProgression=1`, `UnlockStoreAndProgression=1`, `Gyro.Enabled=1`, `StickCamera.Enabled=1`, `FastTeletraanUI=1`), with ONLY `Borderless=0`, `EnableDiagnosticLog=0`, `EnableBdLog=0`, `LogFps=0`, `UnlockHiddenPlaylists=0`, `PhysicsFixedRate=0`, `NoHomeDir=0` OFF.

## 2. Current Deployed Fix Stack (`FIX\`, 16 Files)

| Component | Path in `FIX\` | Role & Key Hooks |
| --- | --- | --- |
| `TFOC_Launcher.exe` | `TFOC_Launcher.exe` | UI launcher (Steam-styled Chinese UI), config writer, auto-host/join orchestration, Spacewar `480` env-var injection (`SteamAppId`/`SteamGameId`/`SteamOverlayGameId`), automatic PE backup (`TFOC.exe.bak_before_4gb`) + LAA/non-ASLR patch (`0x8140 -> 0x8100`), child process cleanup. |
| `tfoc_server.exe` | `tfoc_server.exe` | Local BitDemon revival server (TitleID `18341`): Auth TCP `3075`, Lobby/LSG TCP `3074`, STUN/DW NAT UDP `3074` (alt `3076`), LAN beacon UDP `14002`, Control API HTTP `127.0.0.1:21312`, SDR `ch=0` `0x07` BestHost pre-match migration guard. |
| `tfoc_steam_relay.exe` | `tfoc_steam_relay.exe` | Spacewar SDR lobby (`k_ELobbyDistanceFilterWorldwide`) & UDP/TCP tunnel bridge (`127.200.x.y` virtual host IP), `kPktPeerHello` (`0x05`) name + `sessionAndPresence` RP sync, `POST /nattrav_reply`. |
| `dinput8.dll` | `Binaries\dinput8.dll` | DirectInput8 proxy + IAT hooks (`WSOCK32` ordinals `52,4,20,17`, `ADVAPI32` `RegQueryValueExA/W`, `steam_api.dll` `SteamAPI_RestartAppIfNecessary -> false` + `SteamUser`/`SteamFriends` auto-friends & RichPresence proxy) + base-relative `bdLog` hook (`0x00F34B00`) + FusionFix-style ASI loader. |
| `TFOCFix.asi` | `Binaries\plugins\TFOCFix.asi` | ASLR-safe (`exe_va()`) borderless windowed (`USER32` IAT hooks + watch backoff), FPS unlock (`0x017533F0`, default `60`), netcode/physics optimizations, PC-port fixes, DLC/progression unlocks, `MinRequiredPlayers=2`, and `DisableLobbyBestHost=1` (clears `0x2000` on `TnOnlineGameSettings* +0x90`). |
| `winmm.dll` (+ `Gyro4All\`) | `Binaries\winmm.dll`, `Binaries\Gyro4All\*` | Gyro4All `1.18.0` with TFOC native camera engine v3 (byte-aligned `GNames`, `CameraState`/`CurrentStrategyResult`/`OrbitSmoother`/`TargetStickiness` updates, Xbox prompt preservation). |
| `ConsoleTeletraan` DLC | `DLC\ConsoleTeletraan\*` | `L04b_StopTheTransport_BASE_m.xxx`, `t1.xxx`, `TransEngine.ini` (`PackagesToFullyLoadForDLC` loading `t1` on `L02a..L09`). |
| `tfoc_fix.ini` | `tfoc_fix.ini` | Central INI (`Mode`, `TargetFPS`, `Borderless`, `EnableBdLog`, etc.). |

## 3. High Moon UE3 Binary Encodings (`VERIFIED`)

Non-standard High Moon Studios UE3 packing quirks — violating any of these silently breaks memory walkers or dumps:

1. **`GNames` (`0x019B1D20`)**: `TArray<FNameEntry*>` (`Data` `+0x00`, `Num` `+0x04`, `Max` `+0x08`).
   - **CRITICAL**: `FNameEntry*` pointers are **1-byte packed** (`ptr & 3` may be `0, 1, 2, or 3`). Never reject unaligned pointers!
   - ASCII string starts at `entry + 0x08` (NUL-terminated).
2. **`GObjects` (`0x019B1D5C`)**: `TArray<UObject*>` (~70,016 entries).
3. **`UObject` header**:
   - `+0x00`: `vtable` (`UClass` vtable = `0x01723070`).
   - `+0x04`: packed `FName` -> `FNameIndex = (*(uint32_t*)(obj + 0x04)) >> 14`.
   - `+0x20..+0x27`: packed `Outer` index (verified at `0x00523379..0x005233A5`: `mov eax, [ecx + eax*4 - 4]`) -> **1-based**:
     `idx = (*(uint64_t*)(obj + 0x20) >> 36) & 0x3FFFF; outer = idx ? GObjects[idx - 1] : nullptr;`
4. **`UStruct` / `UField` / `UProperty`**:
   - `UStruct::SuperField`: `+0x28`
   - `UField::Next`: `+0x2C`
   - `UProperty::Offset`: `(*(uint32_t*)(prop + 0x30)) >> 20`
   - **CAVEAT (`VERIFIED`)**: Editor-stripped or transient properties in `ue3_classes_dump.json` (e.g., `SkeletalMeshComponent.bDisplayBones`, `TnGameReplicationInfoMultiplayer.NetTrafficHistory`) report `off = 0x0`. Always cross-check `off == 0x0` entries in asm or live instances before writing patches.
   - **CAVEAT (`VERIFIED`)**: Bitfield `Bool` properties share a 4-byte word offset (e.g., `Actor +0x84/+0x88/+0x8C`, `WorldInfo +0x1E0`, `SkeletalMeshComponent +0x1F4`, `PlayerController +0x360`, `SavedMove +0x4C`, `TnSavedMove +0xC0`, `GameEngine +0x660`). Do NOT overwrite the whole `uint32_t` without determining the exact `BitMask` from `UBoolProperty`!
5. **`UProperty` / `UFunction` vtables**:
   - `ObjectProperty`: `0x01724A20`
   - `StructProperty`: `0x017256D0`
   - `BoolProperty`: `0x01724DC0`
   - `FloatProperty`: `0x017240B0`
   - `ArrayProperty`: `0x017217E8`
   - `IntProperty`: `0x01723EE0`
   - `ByteProperty`: `0x01724BF0`
   - `NameProperty`: `0x01724280`
   - `StrProperty`: `0x01721618`
   - `DelegateProperty`: `0x017258A0`
   - `UFunction`: `0x01722658` (native `Func` pointer near `+0x68`; exec `this` is `obj + 0x10`).
6. **`FRotator`**: `{ int32 Pitch; int32 Yaw; int32 Roll; }`, `65536` units = `360` deg (`kUnitsPerDegree = 65536.0 / 360.0`). Keep pitch signed (`int16_t`) when wrapping to avoid `+65xxx` snap clamps.
7. **`TArray<T>`**: `{ T* Data; int32 Num; int32 Max; }` (12 bytes).
8. **`FString`**: `{ wchar_t* Data; int32 Num; int32 Max; }` in memory; on disk `{ int32 len; bytes; }` where negative `len` indicates UTF-16LE (`-len` chars including NUL).

## 4. `Coalesced.ini` & `Coalesced.int` Encryption (`VERIFIED`)

Exact format verified by decoding both files with `assert pos == len(raw)` (`scripts/decode_all_coalesced.py`):
- **Key** (61 ASCII bytes, stored UTF-16LE in `TFOC.exe` `.rdata`):
  `"as;dwepo2345098]qw]{}p2039458pseasdfzcvvp;aseiurwefsdcfszdcvn"`
- **Header**: `uint32_t total_fstrings` (`30` = 15 name/body pairs in `Coalesced.ini`; `60` = 30 pairs in `Coalesced.int`).
- **Stream**: Pairs of UE3 `FString`s (`name`, `body`).
  - `key_index` runs **continuously across all non-NUL characters** across strings in the file (`kidx` resets only at file start).
  - For ASCII (`len > 0`): each non-NUL byte `b ^= key[kidx % 61]; kidx += 1`.
  - For UTF-16LE (`len < 0`): **only the low byte** of each non-NUL `wchar_t` is XORed with `key[kidx % 61]`; high byte stays untouched; `kidx += 1` per char.
- **Note**: Do NOT repack/modify original `Coalesced.ini` in place. Prefer runtime object patching in `TFOCFix.asi` (e.g., patching `Default__TDwNetDriver`, `Default__GameEngine`, `Default__TnStoreUnlockHelper`, `PlayerInput`, etc.) or serving patched publisher configs from `tfoc_server.exe` via `bdStorage::getPublisherFile` (verify precedence first — `TODO`).

## 5. Live Memory Probing Template

Canonical reference scripts: `scripts/dump_ue3_domain_details.py`, `scripts/dump_live_escalation.py`.
1. Spawn `TFOC.exe` via `subprocess.Popen([exe, map_name], cwd=binaries_dir)` (or attach to running `TFOC.exe`).
2. `OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)`.
3. Poll `ReadProcessMemory(0x019D1FDC)` (`GEngine`) until non-zero and `GObjects.Num > 50000`.
4. Walk `GObjects` or `GEngine -> GamePlayers (+0x428) -> [0] -> Actor (+0x2C)` (`PlayerController`) -> `Pawn (+0x1D0)`, `WorldInfo (+0xA4)`, `PlayerCamera (+0x348)`, `PlayerInput (+0x4A4)`.
5. Remember `valid_byte_ptr` for `GNames` entries (`mod4` ignored).
6. Always `CloseHandle(h)` and `p.terminate(); p.wait()` in a `finally:` block.

## 6. Key Open `TODO` Tasks (Prioritized)

1. **Completed (`2026-12-24` / `2026-12-25`)**:
   - Items 1–4 implemented & live-verified (`KbdBindings` `MouseY` fix, PC-port defaults, `LocalSaveVault` + `UpstreamRelay` isolation + fast Teletraan UI, default MP content unlocks).
   - No-exe-swap Steam `TFOC.exe` support (`Spacewar 480` env vars, `SteamAPI_RestartAppIfNecessary -> false`, ASLR-safe `exe_va()`, `pe_laa.hpp` clearing `DYNAMIC_BASE` `0x8140 -> 0x8100` with backup -> SHA1 `CCA00918...`).
   - Cross-region lobby discovery (`k_ELobbyDistanceFilterWorldwide`) in `tfoc_steam_relay.exe`.
   - Public PVP (TDM) `0x07`/`0x08` pre-match BestHost split-brain fix: root cause `bAllowLobbyBestHost` (`0x2000`) -> `OnTimerExpiredBroadcastMigrateToBestHost` (`0x00972F40`). Fixed in both `TFOCFix.asi` (`DisableLobbyBestHost=1`, `kMaskGSLobbyFlags=0x0002C000`) and `tfoc_server.exe` (`should_suppress_lobby_push_if_sdr`), verified in `--self-test` and live dual-PC test.
   - All 5 target directories (`FIX`, `steam foc multiplayer fix`, test folder, Steam folder, `D:\Sandbox\FOC_Dev2`) synced with latest binaries (`2026-12-25`).
2. **P0 — Live MP / Escalation jitter repro (`domains/02_fps_tick_and_jitter.md`, deferred Item 6)**: Capture 2-instance LAN/SDR Escalation session comparing 30 vs 60 vs 120 FPS with/without raised `NetServerMaxTickRate` (`60`), `MaxClientRate` (`65536`), `MaxInternetClientRate` (`65536`), `MaxDynamicBandwidth` (`65536`), `TimeStepSeconds` (`1/60`), and `MaxAutonomousMoveDeltaTime` (`0.0167`).
3. **P0 — P2P netcode & lag compensation optimization (`domains/03_p2p_netcode_and_lag_comp.md`, deferred Item 5)**: Identify UDP `3074` opcode `0x0E` and tune `TDwNetDriver` bandwidth/tickrate without breaking 2012 client sync.
4. **P2 — Remaining polish**: `OneFrameThreadLag`, `MotionBlur`, shadow resolution/FOV optional toggles (`domains/05_pc_port_defects.md`); `bdFriends` `task=14` and `bdMatchMaking` `task=6/9` mappings (`domains/06_offline_save_and_teletraan.md`).
