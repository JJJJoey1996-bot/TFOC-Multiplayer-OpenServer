# Domain 01 — Camera & Input Architecture

Status: `VERIFIED` (v3 native gyro/camera fix deployed and user-confirmed; `KbdBindings` `MouseY` bug documented as `TODO`).

## 1. Mouse vs Gamepad Input Separation (`VERIFIED`)

`TFOC.exe` splits input handling via `bUsingGamepad` (`PlayerInput +0xC4`, bit 0):

- **`UPlayerInput::InputKey` (`0x00677CC0`, vtable `+0x14C`)**:
  - Compares key `FName` against `0x019FA9E8..0x019FA9FC`, updates `bUsingGamepad` (`[esi+0xC4]` bit 0 via xor-mask), then checks `0x019FAA2C..0x019FAA44+`.
- **`UPlayerInput::UpdateAxisValue` (`0x00CD7DC0`, vtable `+0x168`)**:
  - Tests axis delta against `0.0f` (`0x01630554`). If non-zero, checks `PI+0xC8` against gamepad key table `0x019FAA2C..0x019FAA5C` to toggle `bUsingGamepad`.

### Path Comparison (`PC-TransInput.ini`, `evidence/final_static_extraction.json`)
| Property | Mouse Mode | Gamepad Mode |
| --- | --- | --- |
| Primary axes | `aMouseX (+0xE4)`, `aMouseY (+0xE8)` | `aTurn (+0xF0)`, `aLookUp (+0xFC)` via `XboxTypeS_RightX/Y` |
| Deadzone | None | `HmPlayerInput.DeadZone (+0x14C) = 0.25` |
| Sensitivity | `MouseSensitivity (+0xD4) = 60.0`; `MouseCameraSensitivityX/Y (+0x150/+0x154) = 0.00114286`; `MouseOrbitSensLow/High (+0x158/+0x15C) = 0.03 / 0.20` | `LookRightScale=300`, `LookUpScale=-250` (`TnLookScales`: `280 / -230`) |
| Smoothing / Ramp | `bEnableMouseSmoothing=true` (PC port defect — see Domain 05) | `TnOrbitRotationCameraBehavior`: `50` yaw / `25` pitch deg/s, `min -60`, `max +55`, `RampTime=0.40s`, `RampZone=0.70`, `SpeedTransitionTime=0.50s`, `LowSensMult=0.50`, `HighSensMult=2.00` |
| Overdrive (`TnLookScales`) | Bypassed | `StepThreshold=0.95`, `BelowStepMultiplier=0.52`, `OverdriveFactorRight=1.8`, `TimeRampToFullRight=0.35`, `TimeAtFullBeforeOverdriveRight=0.15`, `TimeRampToOverdriveRight=0.15`, `OverdriveFactorUp=1.3`, `BelowStepMultiplierUp=0.3`, `TimeRampToFullUp=0.5` |
| Target stickiness | Disabled (`DisableTargetStickinessUnderMouseControl (+0x160 bit 0) = 1`) | Active (`HmOrbitTargetStickinessCameraBehavior`, `Enabled +0x28 bit 0 = 1`) |

### Defect Found in `PC-TransInput.ini` (`VERIFIED`, `TODO` fix)
- `[TransGame.TnPlayerInput]` defines:
  `KbdBindings=(Name="MouseY",Command="MoveBind0 | Count bYAxis | Axis aMouseY | Axis aTurn")`
- Accidentally appends `Axis aTurn` (horizontal look!) to `MouseY` (contrast `[Engine.PlayerInput]` which has `MouseY = Count bYAxis | Axis aMouseY`). Worth checking live impact and removing `| Axis aTurn` via runtime patch or optional override if KB/M users exhibit diagonal drift.

## 2. Authoritative `HmCamera` Hierarchy (`VERIFIED`)

```
GEngine (0x019D1FDC)
 -> GamePlayers (+0x428) [0]
 -> Actor (+0x2C) = PlayerController
     -> PlayerInput (+0x4A4) = TnPlayerInput
         -> CurrentControlRotation (+0x174) [FRotator]
     -> Rotation (+0x0F0) [FRotator]
     -> PlayerCamera (+0x348) = HmCamera / TnCamera
         -> DefaultFOV (+0x1D8) = 90.0
         -> CameraCache.POV.FOV (+0x338) = 80.0
         -> ActiveCameraStrategy (+0x3DC) = HmCameraStrategy
             -> Behaviors (+0x194) = TArray<HmCameraBehavior*> (10..16 elements)
         -> CameraState (+0x3EC) = TnCameraState
             -> CameraStrategyResult (+0x28)
                 -> Rot1 (+0x40), Rot2 (+0x60) [FRotator]
         -> CurrentStrategyResult (+0x3FC)
             -> Rot1 (+0x414), Rot2 (+0x434) [FRotator]
         -> CameraSensitivity (+0x4A0) = 0.5
```

### Active Strategy Behaviors (`VERIFIED` from `Gyro4All.log`)
- Gameplay strategies (robot / car / flying / ADS / spectate) contain **10–16** behaviors and do **NOT** use `HmOrbitActorCameraBehavior`.
- Verified active behavior classes:
  - `TnOrbitRotationCameraBehavior`
  - `HmOrbitTargetStickinessCameraBehavior` (`Enabled` at `+0x28 bit 0`, `PreviousOrbitRotation` at `+0x2C`)
  - `HmOrbitSmootherCameraBehavior` (`SmoothTime` at `+0x2C`, `SmoothedOrbitRotation` at `+0x30`)
  - `TnOrbitRotateToTargetCameraBehavior`
  - `TnQuickTurnCameraBehavior`
  - `TnFixedOrbitRotationCameraBehavior`
  - `TnFlyingFollowCameraBehavior`
  - `TnFlyingOrbitUpdateLocationRotationCameraBehavior`
  - `TnFovCameraBehavior` (`DefaultFOV=(FOV=75,SmoothTime=0.4)`)
  - `HmOffsetAnchorPointRelativeToActorCameraBehavior`

## 3. Gyro4All v1 -> v3 Root Cause & Fix Proof (`VERIFIED`)

Source: `scratch\refs\Gyro4All\src\engines\tfoc\tfoc_engine.cpp` (deployed as `Binaries\winmm.dll`, `2,051,584` B; `gyro4all_tests.exe`: `1971 checks, 0 failed`).

- **Bug in v2**: `valid_ptr(entry)` enforced 4-byte alignment `(p & 3) == 0` when reading `GNames` (`0x019B1D20`). High Moon UE3 packs `FNameEntry` structs with **1-byte alignment**, so `TnOrbitRotationCameraBehavior` and `HmOrbitSmootherCameraBehavior` (`mod4 == 2`) were silently dropped!
- **Fix in v3**:
  1. Switched `GNames` lookup to `valid_byte_ptr(entry)` (no alignment mask).
  2. Writes rotation deltas identically across all authoritative state slots: `PlayerController.Rotation (+0x0F0)`, `HmPlayerInput.CurrentControlRotation (+0x174)`, `CameraState.Rot1/Rot2 (+0x40/+0x60)`, `CurrentStrategyResult.Rot1/Rot2 (+0x414/+0x434)`, `OrbitSmoother.SmoothedOrbitRotation (+0x30)`, and `TargetStickiness.PreviousOrbitRotation (+0x2C)`.
  3. Sets `HmOrbitSmootherCameraBehavior.SmoothTime (+0x2C) = 0.000f` and clears `HmOrbitTargetStickinessCameraBehavior.Enabled (+0x28 bit 0): 1 -> 0`.
  4. Wraps pitch as signed `int16_t` to avoid `+65xxx` clamp snaps.
  5. Keeps Xbox button prompts intact while delivering raw 1:1 mouse-like gyro + `StickCamera`.
- **Runtime Proof (`Gyro4All.log`)**:
  - Current short launch log (`00:44:40.490`): bound `HmOrbitTargetStickinessCameraBehavior @0x1f1aee88 (Enabled 1 -> 0)`, bound `HmOrbitSmootherCameraBehavior @0x39d90540 (SmoothTime=0.000)`, strategy `0x36409d80` (`behaviors[13]`).
  - Prior user match log (687 lines, verified prior to overwrite on `00:44` launch): `dy=-67` shifted `pc/cs40/cs60/c414/c434/sm` identically by `-67`; `dy=-412`, `dy=1134`, `dy=-873` persisted cleanly across robot/car/flying/ADS with zero `stick fallback`.

- **Active Strategy Note — Driving / Boost Mode (`behaviors[13]`, `VERIFIED` `2026-12-24`)**:
  - `TnDrivingOrbitRotationCameraBehavior` (`itbl=0x14D7250`, slot 17 `Update` = `0x00B58860`, slot 16 = `0x00CAA1C0`, slot 18 = `0x009B20F0`).
  - Field layout (`this = obj + 0x10`): `+0x9C MatchRotationSpeed`, `+0xA0 PitchVelocityBlend`, `+0xA4 PitchOffset`, `+0xA8 LeadingYawOffsetOnActivation`, `+0xAC LeadingYawOffsetTime` (**divisor in `0x008C0870` — NEVER zero!**), `+0xB0 TransformerPawn`, `+0xB4 CarForm`, `+0xB8 _FullLeadingYawOffset`, `+0xBC _CurrentLeadingYawOffsetTime`, `+0xC0 _NeedsYawOffsetUpdate`.
  - **Root cause of driving/boost gyro drag & `stick fallback`**:
    1. `TnOrbitFollowCameraBehavior` (`itbl=0x16D6020`, `Update=0x00422860`) sets `Recentering` bit `0x4` on `CameraStrategyResult+0x34` whenever velocity > epsilon, causing `TnOrbitRotationCameraBehavior::Update (0x00A4B5A0)` to skip rotation. Cleared via `Enabled=0`, `FollowRate=0`, `MinLerpRate=0`, `Recentering=0`.
    2. Even with `OrbitFollow` disabled and `MatchRotationSpeed=0`, `TnDrivingOrbitRotationCameraBehavior::Update` at `0x00B58AEE..0x00B58D05` checks `TransformerPawn (+0xB0) != NULL && CarForm (+0xB4) != NULL`, then **unconditionally overwrites** `result.OrbitRotation.Yaw (cs60.Yaw)` with `int(TransformerPawn->Rotation.Yaw + LeadYaw(dt))` every frame (and clamps pitch around `TransformerPawn->Rotation.Pitch`).
    3. On tick 1 `cs40` kept gyro delta, then `DrivingOrbit` reverted `cs60.Yaw`; on tick 2 `cs60` reverted `cs40`. After 8 consecutive frames (`~134 ms` @ 60 FPS), Gyro4All `StickFallback` activated, disabling `StickCamera` and routing gyro through a corrupted learnt model (`radial,0.350,1.50,78.3,-25.8,9`, inverted pitch, 9 frames late).
    4. `0x004D7F10` attenuates stick/mouse deltas during car boost (does not affect direct `cs40`/`cs60`/`pc` writes).
  - **Coupled Car Mode Steering (`VERIFIED` in-game `2026-12-24`)**:
    - Nulling `DrivingOrbit.CarForm (+0xB4)` eliminated `stick fallback` but **broke TFOC's intentional car-camera coupling** (crosshair turned freely while the car drove straight!).
    - Disassembly of `TnCarForm` (`itbl=0x14DAB38`) + `TnCarInputState` (`+0x180`, `_Steering +0x48`, `_Boosting +0x4C`, `_ViewRotation +0x50`) + `TnCarSimulation` (`+0x178`, `_Steering +0x50`, `_SteeringScale +0x60`) confirmed `0x007E52A0 -> 0x005FACF0 -> 0x0064BD70` drives PhysX yaw torque from `_Steering (+0x48)`, and `TnDrivingOrbitRotationCameraBehavior` (`0x00B58C86`) locks `OrbitRotation.Yaw` to `TransformerPawn.Rotation.Yaw`.
    - **Fix (`engine.hpp`, `host.cpp`, `tfoc_engine.cpp`)**:
      - Keep `DrivingOrbit.CarForm (+0xB4)` **intact** (camera crosshair and car steering remain 100% coupled!). Keep `OrbitFollow` disabled and `MatchRotSpeed=0`/`Lead=0` so pitch stays 1:1 free.
      - Added `EngineFrame::stick_yaw` + `Engine::steer_yaw(yaw_deg, dt_s)`: suppresses `StickFallback` learner in car mode (no 8-frame stall, no 1.5s probe flicker, no corrupted `-25.8` inverted pitch model), keeps **pitch** as direct 1:1 camera write (`apply(turn_pitch, 0)`), and maps **gyro yaw velocity** directly to right-stick X (`kStartDps=2.5`, `kFullDps=65.0`, `kDzLift=0.28` to clear `HmPlayerInput.DeadZone=0.25`, `kInvCurve=0.65`) combined cleanly with physical `RX` (0.10 resting drift gate).
      - Verified `TFOC.exe` `TnCarForm` coupled mode: `target = "TFOC driving (coupled)"`, `XInput RY` stays suppressed (`StickCamera` handles pitch directly).
  - **Jet/Flying Mode**: `TnFlyingFollowCameraBehavior` (`itbl=0x164D828`, `Update=0x00674520`) integrates `_YawVelocity (+0x74)` / `_PitchVelocity (+0x78)` additively onto `OrbitRotation` (`+0x38/+0x3C`) rather than hard-overwriting yaw; logged when bound.
  - **ADS Note**: `AdsProfileButton=LT` switches to `profile: ADS` (`Sensitivity 2.5 -> 1.5`) when holding LT in vehicle/transform modes.

## 4. `Console Teletraan` Mod Clearance (`VERIFIED`)

`<FOC_ROOT>\Console Teletraan-83-1-1-1759963328` contains only 3 files:
1. `L04b_StopTheTransport_BASE_m.xxx` (`38,958,342` B)
2. `t1.xxx` (`472,543` B)
3. `TransEngine.ini` (`508` B, `[Engine.PackagesToFullyLoadForDLC]` loading `t1` on `L02a..L09`)

Contains zero input/camera/DLL/binary hooks — completely unrelated to the earlier camera floatiness. Safe to keep shipped in `FIX\DLC\ConsoleTeletraan\`.
