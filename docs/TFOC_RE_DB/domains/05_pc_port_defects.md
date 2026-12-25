# Domain 05 — PC Port Defects & Optimization Catalog

Status: `VERIFIED` via decoded `Coalesced.ini`, `pe_info.json`, `dumpbin` disassemblies, and live snapshots.

## 1. Confirmed Defects & Suboptimal Defaults

| # | Category | Defect / Setting | Stock Value | Impact | Fix Strategy / Status |
| --- | --- | --- | --- | --- | --- |
| 1 | FPS | `bSmoothFrameRate=TRUE`, `MaxSmoothedFrameRate=30`, `MaxFPSInt=30` (`0x00BB650B`) | `30` FPS | Hard 30 FPS console cap; UE3 resets `+0x590` once during boot | Fixed in `TFOCFix.asi` |
| 2 | FPS | `GetMaxTickRate` (`0x00C45B50`, `vtable+0x148`) | `60.0f` (`0x01511ED0`) | Hard 60 FPS cap even if smoothing disabled | Fixed in `TFOCFix.asi` |
| 3 | Timing | `FPS=` CLI arg (`0x00BB64AD..0x00BB6503`) | `GUseFixedTimeStep=1`, `GFixedDeltaTime=1/fps` | Slow-motion game speed whenever real FPS < target | Avoid `FPS=` CLI arg |
| 4 | Timing | `MinDesiredFrameRate=35.0` (`[Engine.Client]`) | `35.0` > `MaxSmoothedFrameRate=30` | Contradictory console port threshold | Lower/align or irrelevant once uncapped |
| 5 | Netcode | `MaxInternetClientRate=7000`, `MaxClientRate=10000`, `TotalNetBandwidth=32000`, `MaxDynamicBandwidth=7000`, `MinDynamicBandwidth=4000`, `bDynamicNetSpeed=true`, `NetServerMaxTickRate=30`, `LanServerMaxTickRate=35` | Console/ADSL era | Severe jitter/rubberbanding/starvation in MP & Escalation | `TODO` (`TFOCFix.asi` runtime patch) |
| 6 | Physics | `WorldInfo.MaxPhysicsDeltaTime=0.333333`; engine uses static **Havok `hk_2010.2.0-r1`** (NOT PhysX; `CompartmentRunFrames` absent, `bDisablePhysXHardwareSupport` dead stub); `TimeStepSeconds=0.033` likely debug-only (`Debug_TimeStepRun`) | 333 ms clamp / Havok | Large hitches risk tunneling/floor clipping; do NOT patch `TimeStepSeconds` until verified | `TODO` (tighten `MaxPhysicsDeltaTime` first, inspect `HavokStepThread @ 0x00AC5E82`) |
| 7 | Input | `bEnableMouseSmoothing=true` (`PC-TransInput.ini`) | `true` | Unwanted mouse lag/smoothing | **Fixed in `TFOCFix.asi`** (`mouseSmooth=3`, `PlayerInput+0xC4`, mask `0x800`) |
| 8 | Input | `KbdBindings` `MouseY` appends `\| Axis aTurn` (`PC-TransInput.ini`) | Typo | Unexpected horizontal turn binding on vertical mouse axis | **Fixed in `TFOCFix.asi`** (`mouseY=1`, strips ` \| Axis aTurn`) |
| 9 | Input | `UIJoystickDeadZone=0.96` (`PC-TransUI.ini`) | `0.96` | Extremely sluggish/unresponsive stick menu navigation | **Fixed in `TFOCFix.asi`** (`uiDZ=1`, `Default__UIInteraction+0x7C` -> `0.45f`) |
| 10 | Camera | `DefaultFOV=(FOV=75,SmoothTime=0.4)` (`PC-TransCamera.ini`) | `75°` | Narrow console TV FOV on PC monitors | Optional `[Display]` FOV override in `TFOCFix.asi` |
| 11 | Memory/VRAM | `[TextureStreaming] PoolSize=200`, `ReleasePoolSize=200` (`PCSettingManager`: Low=`250`, Med=`300`, High=`400`, Extra=`500`) | `200` MB base | Excessive texture pop-in / thrashing on modern GPUs | **Fixed in `TFOCFix.asi`** (global `0x01A34784` -> `1024 MB`, auto re-applied after `500 MB` reset) |
| 12 | GC | `[Core.System] MaxObjectsNotConsideredByGC=200000`, `SizeOfPermanentObjectPool=3697664`, `TimeBetweenPurgingPendingKillObjects=60` | `200,000` | Large object pool delay / periodic GC hitches every 60s | Monitor VRAM/commit before changing |
| 13 | Rendering | `OneFrameThreadLag=True`, `MotionBlur=True`, `bDisablePhysXHardwareSupport=True`, `ShadowFadeResolution=32`, `PreShadowFadeResolution=16`, `MinShadowResolution=8`, `MaxShadowResolution=800`, `CascadedShadows=False`, `MaxAnisotropy=4`, `FXAA=FALSE`, `ResX=1280`, `ResY=720`, `EnableHighPolyChars=False` | 2012 low-end PC defaults | Added frame latency (`OneFrameThreadLag`), blocky low-res shadows, soft textures | `TODO` optional toggles in `TFOCFix.asi` |
| 14 | Telemetry | `HmStatisticsPublisherHttp` `Enabled=true`, `PostUrl=http://hmstelemetry.activision.com/Statistics/PostStatistics.aspx`, `Timeout=20`; `CrashQueryURL=http://hmstelemetry/Crash/CrashRequestQuery.aspx?StackTraceCRC=%u`; `CrashDirectory=\\hmsfs01\builds\WFC-Crashes` | Active HTTP POST + internal UNC share | Dead-host timeouts (`20s`) / stalls | **Fixed** (DNS sinkholed in `dinput8.dll` + `telemetry=1` sets `Enabled (+0x28)=0` in `TFOCFix.asi`) |
| 15 | Config/Auth | `OnlineSubsystemDemonware.DemonwareAccountService`: `AuthPort=3074`, `LSGPort=3074`, `LoadSettingsFromRegistry=TRUE` (`SOFTWARE\Activision\Transformers Fall of Cybertron\`, CD key `SOFTWARE\Activision\TransformersWFC2\Key`) | Shared port `3074` + Registry | Port collision without proxy redirect + registry dependency | Already handled by `dinput8.dll` (`127.0.0.2`->`3075`, virtual registry fallback) |
| 16 | Packing | `GNames` 1-byte packed; `UObject::Outer` 1-based bit-packed at `+0x20/+0x24`; `Coalesced` continuous char-XOR cipher | Non-standard UE3 | Breaks standard UE3 modding/injection tools | Documented in `AGENT_HANDOFF.md` |
| 17 | Typos | `TransCustomization.ini` `'0x0002100'`, `TransLevels.ini` `'0x0000900'` | Missing leading zero | Minor cosmetic/parse quirk | Documented in Domain 04 |
| 18 | Background polling | `SteamAPI` + `WMI` + `HID` polling observed during startup/runtime | Active | Minor CPU overhead on device churn | Monitor only; do not break Steam/input |
| 19 | Windowing | Exclusive fullscreen default (`Fullscreen=True`) | Exclusive FS | Alt-Tab flicker / overlay conflicts | Fixed in `TFOCFix.asi` (Borderless) |

## 2. Debunked PC-Port Myths (`VERIFIED`)

| Rumored Defect | Actual Binary Proof |
| --- | --- |
| **`SetProcessAffinityMask` clamps CPU cores** | **FALSE.** Disassembly `0x00D36770..0x00D36860` calls `GetProcessAffinityMask`, iterates CPU bits setting affinity solely to run `CPUID` leaf 1 APIC-ID topology detection, then **restores original mask at `0x00D36836`**. Live `ESC_Ark_BASE_m` mask confirmed `0xfff / 0xfff` (all 12 threads). Caveat: 32-bit `DWORD_PTR` mask only iterates bits 0–31 on >32-thread CPUs (benign on ≤32 threads). |
| **32-bit `TFOC.exe` lacks 4 GB LAA flag** | **FALSE.** Both live `TFOC.exe` and the original backup inside `TRANSFORMERS.Fall.of.Cybertron原版备份.zip` already have `Characteristics=0x0122` (`IMAGE_FILE_LARGE_ADDRESS_AWARE=true`). |
| **`SetThreadAffinityMask` locks the entire game to 1 core** | **FALSE.** `0x009A0B20..0x009A0B58` is a generic `FRunnableThread` helper (entry `0x007AE580`) that only calls `SetThreadAffinityMask (0x009A0B52)` when the caller supplies a non-zero mask. |
| **Missing `timeBeginPeriod(1)` causes bad pacing** | **FALSE.** `TFOC.exe` already calls `winmm::timeBeginPeriod` at `0x00642CA8` (`timeGetTime` at `0x01077392`). |

## 3. Priority Recommendations for `TFOCFix.asi`
1. Safe zero-risk wins: `bEnableMouseSmoothing=false`, `UIJoystickDeadZone=0.45`, remove `Axis aTurn` from `KbdBindings` `MouseY`, silence `HmStatisticsPublisherHttp.Enabled=false`.
2. Visual/latency options (INI-gated): `OneFrameThreadLag=false`, `MotionBlur=false`, `PoolSize=1024`, `MaxAnisotropy=16`, `MinShadowResolution=64`/`MaxShadowResolution=2048`, custom `FOV`.
3. Note on 32-bit VA space: Even with LAA enabled (4 GB limit), raising `PoolSize` above `1536` MB risks OOM in heavy MP maps because `TFOC.exe` still shares the 4 GB user space with D3D9 textures, audio (`fmodex`), overlays, and PhysX.
