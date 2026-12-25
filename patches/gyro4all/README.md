# Gyro4All TFOC Native Camera Engine Patch

This directory contains our **GPL-3.0-or-later** modifications and new native camera engine (`tfoc`) for [Gyro4All](https://github.com/gfgerard/Gyro4All) (base commit: `3d1bc756a0196b6283264ff7c22ef8fb4106aeb3`).

## License

The files in this directory (`gyro4all_tfoc.patch`, `src/engines/tfoc/*`, and `LICENSE.txt`) are derived from / written for Gyro4All and are distributed under the **GNU General Public License v3.0 or later (GPL-3.0-or-later)**. See [LICENSE.txt](LICENSE.txt).

## What Changed

- **`src/engines/tfoc/`** (new engine):
  - Native *Transformers: Fall of Cybertron* (High Moon Studios UE3) camera engine.
  - Fixes **1-byte packed `GNames` pointer lookup** (`valid_byte_ptr`, without rejecting unaligned `mod4 != 0` pointers) so `TnOrbitRotationCameraBehavior` and `HmOrbitSmootherCameraBehavior` bind reliably.
  - Writes rotation deltas identically across `PlayerController.Rotation`, `HmPlayerInput.CurrentControlRotation`, `CameraState.Rot1/Rot2`, `CurrentStrategyResult.Rot1/Rot2`, `OrbitSmoother.SmoothedOrbitRotation`, and `TargetStickiness.PreviousOrbitRotation`.
  - Disables `HmOrbitSmootherCameraBehavior` smoothing and `HmOrbitTargetStickinessCameraBehavior` while preserving Xbox button prompts.
  - Supports **coupled `TnCarForm` vehicle steering** (`steer_yaw`) without breaking camera-car alignment or corrupting Gyro4All's stick-fallback learner.
- **`gyro4all_tfoc.patch`** (6 modified upstream files):
  - `src/CMakeLists.txt` — registers the `tfoc` engine target
  - `src/core/engine.hpp` — adds `EngineFrame::stick_yaw` and `Engine::steer_yaw` hook
  - `src/core/host.cpp` — integrates coupled steering & stick-fallback suppression
  - `src/core/wgipad.cpp` — minor integration hook
  - `src/engine_registry_x86.cpp` — registers the x86 `TFOC` engine
  - `tools/gyrolib-sdk.sh` — build helper update

## How to Apply & Build

```bash
git clone https://github.com/gfgerard/Gyro4All.git
cd Gyro4All
git checkout 3d1bc756a0196b6283264ff7c22ef8fb4106aeb3
git apply /path/to/TFOC-Multiplayer-OpenServer/patches/gyro4all/gyro4all_tfoc.patch
cp -r /path/to/TFOC-Multiplayer-OpenServer/patches/gyro4all/src/engines/tfoc src/engines/
```

Then follow Gyro4All's upstream CMake build instructions (with GyroLib SDK) to produce `winmm.dll` and `gyro4all.dll`.
