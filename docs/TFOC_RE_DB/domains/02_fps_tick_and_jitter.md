# Domain 02 — FPS Caps, Tick Rates & MP/Escalation Model Jitter

Status: `VERIFIED` root causes in static binary/INIs/live Escalation; Havok step loop & live 2-client MP jitter A/B repro are `TODO`.

> **2026-12-24 Corrections (`VERIFIED` via static PE/disassembly)**:
> - **Physics engine is Havok `hk_2010.2.0-r1`, NOT PhysX.** `TFOC.exe` statically links Havok (`hkpWorld`, `hkpWorldCinfo`, `HavokStepThread @ 0x00AC5E82`, `HavokWorkerThread @ 0x00DA475D`, `TtHavokContactListener @ 0x007F278B`). There is no `PhysXCore.dll` in `Binaries\`. Community tweaks referencing `CompartmentRunFrames=true` (zero hits in `TFOC.exe` / `WorldInfo`!) or `bDisablePhysXHardwareSupport` are dead UE3 config leftovers / placebo.
> - **Killing Floor 2 UE3 parallel (Steam refs `925630057`, `4625714282764131161`)**: KF2 ships identical tickrates (`NetServerMaxTickRate=30`, `LanServerMaxTickRate=35`) with `MaxInternetClientRate=15000` (TFOC is even worse at `7000`). Raising `NetServerMaxTickRate` above `35 Hz` risks UE3 AI/floor-sinking bugs (Tripwire dev Moly warned against >35 Hz). **Separate bandwidth unlocking from tickrate increases!**
> - **`WorldInfo.TimeStepSeconds (+0x458) = 0.033f` caution**: `TimeStepRun` (`0x0074E23D`), `Debug_TimeStepRun` (`0x00A6F9F1`, `0x00CA002A`), and `TimeStepDisable` (`0x011FD240`) indicate `bTimeStepEnabled`/`bRunTimeStep`/`TimeStepSeconds` likely belong to High Moon's **debug single-stepper**, NOT PhysX/Havok fixed substepping. Do **not** blindly modify `+0x458` until its actual reader in `UWorld::Tick` / `HavokStepThread` is disassembled.

## 1. Frame Timing Architecture (`VERIFIED`)

| Layer | Location | Default Value | Impact |
| --- | --- | --- | --- |
| Frame smoothing flag | `PC-TransEngine.ini` `[Engine.GameEngine]`, `GEngine+0x660` | `bSmoothFrameRate=TRUE` (`word 0x5`) | Clamps frame delta |
| Smoothed FPS bounds | `PC-TransEngine.ini`, `GEngine+0x664 / +0x668` | `Max=30.0`, `Min=15.0` | Hard 30 FPS PC cap out of the box |
| Integer FPS cap | `GEngine+0x590` (written by `0x00BB650B`) | `30` (`0x1E`) | UE3 resets `+0x590` to `30` during boot when `FPS=` is omitted (confirmed in `TFOCFix.log`: `int 30->120` after `TFOCFix.asi` initial write) |
| `GetMaxTickRate` | `0x00C45B50` (`GEngine` vtable slot `0x017533F0`, `+0x148`) | `fld [0x01511ED0]` = `60.0f` | Secondary hard 60 FPS ceiling; **17** `.text` refs to `0x01511ED0` (shared constant — never patch globally) |
| `FPS=` CLI arg bug | `0x00BB64AD..0x00BB6503` | Sets `GUseFixedTimeStep [0x01912058] = 1`, `GFixedDeltaTime [0x018CF720] = 1.0/fps` | **Slow-motion bug** whenever actual FPS drops below CLI `FPS=` value |
| `MinDesiredFrameRate` | `PC-TransEngine.ini` `[Engine.Client]` | `35.0` | Higher than `MaxSmoothedFrameRate=30` (inconsistent port tuning!) |

Current `TFOCFix.asi` hooks `0x017533F0` to return `TargetFPS` (`0` = unlimited, default `120`) and updates `GEngine+0x590/+0x664` without setting `GUseFixedTimeStep`. Note `TFOCFix.log` line 9 (`53.4 FPS` during loading/menu) and lines 8/17/27 confirming UE3 overwrites `+0x590` to `30` once on startup.

## 2. Root Causes of MP / Escalation Model Jitter (`VERIFIED`)

The user suspected framerate involvement. Static + live evidence reveals a **multi-layer tick-rate and bandwidth mismatch** that becomes drastically more visible at 60–120+ FPS:

| Subsystem | Setting / Field | Stock Value | Effective Rate | Compare To |
| --- | --- | --- | --- | --- |
| Render loop (with `TFOCFix.asi`) | `TargetFPS` | `120` FPS (stock `30`) | `120 Hz` (8.3 ms) | Smooth frames expose 30 Hz stepped updates |
| Client net tick request | `[Engine.Engine] NetClientTicksPerSecond` (`Engine+0x510`) | `200.0` | `200 Hz` | Sends/expects far faster than server |
| Pawn replication target | `Actor/Pawn/TnPawn/TnPlayerPawn.NetUpdateFrequency (+0x94)` | `100.0` | `100 Hz` | Verified `100.0` live in `ESC_Ark_BASE_m` |
| **Server net tick cap** | `TDwNetDriver.NetServerMaxTickRate (+0x70)` / `TcpNetDriver` | **`30`** (`LanServerMaxTickRate=35`) | **`30 Hz` (33.3 ms)** | **3.3x slower than `NetUpdateFrequency` & 4x slower than 120 FPS!** |
| **Bandwidth ceiling** | `TDwNetDriver.MaxInternetClientRate (+0x6C)` / `MaxClientRate (+0x68)` | **`7,000` B/s** / `10,000` B/s | ~233 B/tick at 30 Hz! | Severe packet starvation with multiple enemies/players |
| **Physics engine** | Static Havok `hk_2010.2.0-r1` (`HavokStepThread @ 0x00AC5E82`, `HavokWorkerThread @ 0x00DA475D`) | Single/multi-thread Havok | Variable frame delta | **NOT PhysX**; `CompartmentRunFrames` does not exist in `TFOC.exe` |
| **Debug step timer (`?`)** | `WorldInfo.TimeStepSeconds (+0x458)` | `0.033` (live `ESC_Ark_BASE_m`: `0.033`) | `~30.3 Hz` | `HYPOTHESIS`: tied to `Debug_TimeStepRun` (`0x0074E23D`), not physics substepping (`CameraTimeStepSeconds=+0x45C` live `0.03405`) |
| **Autonomous move cap** | `PlayerController.MaxAutonomousMoveDeltaTime (+0x400)` | **`0.037`** (`MaxAutonomousMoveIterations=3`) | **`~27 Hz`** | Triggers extra move bundling/corrections |
| **Double-buffered PhysX (stub)** | `WorldInfo.bSupportDoubleBufferedPhysics (+0x1E0)` | **`false`** | Legacy UE3 flag | Dead PhysX stub unless wired to Havok (unverified) |
| **Max physics delta** | `WorldInfo.MaxPhysicsDeltaTime (+0x508)` | `0.333333` | 333 ms clamp | Large hitches cause giant physics jumps |
| **Rigid-body correction threshold** | `Actor.MinDistForNetRBCorrection (+0x18C)` | `0.0` | Always snaps | Zero deadband tolerance for tiny drift |

### Live `ESC_Ark_BASE_m` Snapshot (`evidence/live_escalation_snapshot.json`, `VERIFIED`)
- `PC_name = "TnPlayerControllerCampaign"`, `Pawn_name = "TnPlayerPawn"`
- `WorldInfo`: `TimeDilation=1.0`, `TimeStepSeconds (+0x458)=0.033`, `CameraTimeStepSeconds (+0x45C)=0.034051`, `DefaultGravityZ (-2940.0)`, `MaxPhysicsDeltaTime (+0x508)=0.333333`, `bPlayersOnly_flags (+0x1E0)=0x2654`
- `TnPlayerPawn`: `Role=3 (ROLE_Authority)`, `RemoteRole=1 (ROLE_SimulatedProxy)`, `NetUpdateFrequency (+0x94)=100.0`, `NetPriority (+0x98)=3.0`, `CustomTimeDilation=1.0`
- `process_affinity_mask = 0xfff`, `system_affinity_mask = 0xfff` (no CPU clamp)
- Note: `Mesh_off` came back `null` at the early capture point before full pawn mesh spawn — recapture in active wave combat (`TODO`).

## 3. Why Framerate Amplifies the Jitter
1. At **30 FPS** (stock console port target), render frames match `NetServerMaxTickRate=30` and `TimeStepSeconds=0.033` (~1:1), masking discrete simulation/replication steps.
2. At **120 FPS** (`TFOCFix.asi`), the camera rotates smoothly every `8.3 ms`, while remote pawns, physics bodies, and Escalation AI only receive state/step updates every `33.3 ms` (4 render frames!) — causing classic 4-frame sawtooth model jitter.
3. With **`7,000` B/s** rate limit (`MaxDynamicBandwidth=7000`, `MinDynamicBandwidth=4000`), wave spawns in Escalation or 12-player MP saturate the pipe instantly, dropping updates and forcing snap corrections (`MinDistForNetRBCorrection=0.0`).
4. `SkeletalMeshComponent` flags at `+0x1F4` (e.g., `bForceUpdateAttachmentsInTick`, `bUpdateKinematicBonesFromAnimation`, `bUpdateJointsFromAnimation`, `bSkipAllUpdateWhenPhysicsAsleep`) may also skip intermediate-frame bone updates (`HYPOTHESIS` — requires live in-match capture).

## 4. Live Combat Skeleton & Havok `PhysicsSceneTiming` Findings (`VERIFIED 2026-12-24`)

Automated hidden-window tests (`scripts/probe_combat_physics.py --mode smallwin --hide-win`; note shipped `TFOC.exe` strips `-nullrhi` and `server` commandlets, both exit `rc=1` in 7–8s):
- **`WorldInfo.PhysicsSceneTiming (+0x50C)` IS a live 60 Hz fixed-timestep Havok accumulator**:
  - `+0x50C` (`int32`): `bFixedTimeStep = 1`
  - `+0x510` (`float`): `TimeStep = 0.016667f` (60 Hz)
  - `+0x514` (`int32`): `MaxSubSteps = 5`
  - `+0x518` (`float`): `Accum` (increments by `DeltaSeconds` until `>= TimeStep`)
  - At **60 FPS** (`dt = 16.667 ms`): Havok steps **1:1** with every rendered frame.
  - At **120 FPS** (`dt = 8.333 ms`, stock `PhysicsSceneTiming`): Havok skips every other frame (`Accum` oscillates `0.0005 -> 0.0088 -> 0.0005`) while player camera & `RB_Iconic_SKEL` tick at 120 Hz -> **explains 2:1 high-FPS physics/ragdoll/vehicle cadence mismatch!**
  - With `PhysicsFixedRate=120` (`ab_pawn_120_phys120.json`): `PhysicsSceneTiming` updates cleanly to `{1, 0.008333, 6}`, player `Z` stays rock solid at `124.37` (no floor sinking).
- **Live player skeleton (`RB_Iconic_SKEL`, `18` Havok bodies, `PAI_m_havokRagdoll +0x70`)**:
  - `bUpdateSkelWhenNotRendered=true`, `bHasPhysicsAssetInstance=true`, `bSkelCompFixed=true`, `bNoSkeletonUpdate=false`, `bSkipAllUpdateWhenPhysicsAsleep=false`, `bNotUpdatingKinematicDueToDistance=false`, `bPauseAnims=false`, `GlobalAnimRateScale=1.0`, `MinDistFactorForKinematicUpdate=0.0`, `DeltaTimeSum=0.0` (updates **every render frame**; `347/417` observed polls at 120 FPS due to 2ms timer granularity, `0` non-zero `DeltaTimeSum`).
  - Distant/prop skeletons (`AP_EscalationConsoleWall_SKEL`, 5 bodies) accumulate `DeltaTimeSum` up to `~0.33s` (~3 Hz LOD throttling — expected).
- **Verified `BoolProperty` bitmasks (from live `BoolProperty` UObjects at `+0x40`)**:
  - `PlayerController.bDynamicNetSpeed` (`+0x360`): `0x1000`
  - `NetDriver.bClampListenServerTickRate` (`+0x74`): `0x1`
  - `WorldInfo.bSupportDoubleBufferedPhysics` (`+0x1E0`): `0x80000` (`bTimeStepEnabled`: `0x800`, `bRunTimeStep`: `0x1000`)
  - `SkeletalMeshComponent` (`+0x1F4`): `bNoSkeletonUpdate=0x20`, `bUseSingleBodyPhysics=0x200`, `bSkipAllUpdateWhenPhysicsAsleep=0x400`, `bUpdateSkelWhenNotRendered=0x800`, `bNotUpdatingKinematicDueToDistance=0x2000`, `bHasPhysicsAssetInstance=0x40000`, `bUpdateKinematicBonesFromAnimation=0x80000`, `bUpdateJointsFromAnimation=0x100000`, `bSkelCompFixed=0x200000`, `bForceUpdateAttachmentsInTick=0x1000000`, `bEnableFullAnimWeightBodies=0x2000000`; (`+0x1F8`): `bPauseAnims=0x1`, `bForceMeshObjectUpdates=0x20`.

## 5. Implemented Tier-1 Fixes & Verification Matrix (`VERIFIED 2026-12-24`)
- Implemented in `TFOCFix.asi` (INI-gated under `[Network]` and `[Physics]` in `tfoc_fix.ini`):
  - `MaxPhysicsDeltaTime = 0.05` (`0.333333 -> 0.05` on `Default__WorldInfo` + live `WorldInfo +0x508`), `PhysicsFixedRate = 0` (default keeps stock 60 Hz; optional `60/90/120` updates `+0x510/+0x514`).
  - `MinDistForNetRBCorrection = 2.5` (`Actor +0x18C`, stock `0.0f` on `Default__Actor`, `Default__Pawn`, `Default__TnPawn`, `Default__TnPlayerPawn`, `Default__KActor`, `Default__SVehicle` + live `PC->Pawn` at `pc+0x1D0`; `0` = untouched). **Honest note**: verified as a real `FloatProperty` (`+0x18C`, default `0.0`), but no direct scalar compare was found in `TFOC.exe` `.text` (consistent with UnrealScript/reflected access or inherited UE3 stub).
  - `OptimizeNetcode = 1`, `MaxClientRate = 65536`, `MaxInternetClientRate = 65536`, `TotalNetBandwidth = 500000`, `MinDynamicBandwidth = 32000`, `MaxDynamicBandwidth = 65536`, `DisableDynamicNetSpeed = 1`, `ConnectionTimeout = 20.0` (`TDwNetDriver` only), `NetServerMaxTickRate = 35` (KF2-safe default matching stock `LanServerMaxTickRate=35`).
  - `MaxAutonomousMoveDeltaTime = 0.05` (`PlayerController +0x400`, stock `0.037f -> 0.05f`, all 5 PC CDOs + live `PC`).
  - `MoveCombineTuning = 1` (`TnSavedMove +0xD0..+0xE4`: verified both `Default__TnSavedMove` and live instances held all `0.0f` despite `Coalesced.ini` specifying `0.1/10/0.8/90/0.5/25`; patched to `{0.15, 12.0, 0.85, 90.0, 0.55, 28.0}`).
- Verified live (`TFOCFix.log`): `autoMove=5`, `savedMove=1`, `rbDeadband=6`, `netDrv=2`, `gameInfo=1`, `dynNetOff=5`, `physDt=1`; earlier baseline verified across `verify_survival_60_t35.json`, `verify_versus_60_t35.json`, `verify_pawn_60_t35.json`, and `ab_pawn_120_phys120.json`.
- Remaining `TODO`: live 2-instance `TFOC.exe` match through `tfoc_server.exe` lobby, plus active combat enemy-wave collision stress test for `NetServerMaxTickRate=35` vs `45` vs `60` and `PhysicsFixedRate=120`.
