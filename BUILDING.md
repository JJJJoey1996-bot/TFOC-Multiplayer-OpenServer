# Building TFOC-Multiplayer-OpenServer / 构建说明

本项目全部核心组件（`dinput8.dll`、`TFOCFix.asi`、`TFOC_Launcher.exe`、`tfoc_server.exe`、`tfoc_steam_relay.exe`）均为原生 **C++20** 实现，使用 **Visual Studio 2022**（MSVC v143）编译，无第三方重型依赖。

## 1. 环境准备 (Prerequisites)

- **Windows 10 / 11**
- **Visual Studio 2022 Build Tools**（或 Community / Professional），勾选：
  - *Desktop development with C++*
  - 同时包含 **x86** 与 **x64** MSVC 工具链以及 Windows 10/11 SDK
- **Valve Steamworks SDK 公共头文件**（仅编译 `tfoc_steam_relay.exe` 需要；本仓库不包含 Valve 头文件）：
  - 从 [Steamworks Partner](https://partner.steamgames.com/) 下载官方 SDK，将 `public/steam/*.h` 放入：
    ```text
    third_party/steamworks/public/steam/
    ```
    或者设置环境变量 `STEAMWORKS_HDR` 指向包含 `isteamnetworkingsockets.h` 等头文件的目录。
  - 若未配置 `STEAMWORKS_HDR`，构建脚本仍会自动编译前 4 个组件并给出提示。

## 2. 一键构建 5 个核心组件

在仓库根目录执行：

```bat
build\build_all.bat
```

脚本会自动通过 `vswhere.exe` 定位 VS2022 工具链，并在 `out\` 目录生成：

| 输出文件 | 架构 | 说明 |
| --- | --- | --- |
| `out\Binaries\dinput8.dll` | x86 | DirectInput8 代理、Winsock/Steam IAT Hook、ASI 加载器 |
| `out\Binaries\plugins\TFOCFix.asi` | x86 | 帧率解锁、无边框、网络/物理优化、BestHost 修复、解锁补丁 |
| `out\TFOC_Launcher.exe` | x64 | 图形启动器、Spacewar 环境变量注入、PE ASLR 标志处理 |
| `out\tfoc_server.exe` | x64 | 本地 Demonware (BitDemon, TitleID 18341) 复活服务端 |
| `out\tfoc_steam_relay.exe` | x64 | Steam Spacewar (AppID 480) SDR 中继桥（需 Steamworks 头文件） |

> 默认配置模板位于 `config\tfoc_fix.ini`。

## 3. 运行自检与联机探测工具

### 3.1 `tfoc_server.exe` 协议与密码学自检

```bat
out\tfoc_server.exe --self-test
```

会验证：`Tiger-192` IV 派生、`3DES-EDE3-CBC`、`bdMatchMakingInfo`（37B `commonAddr` + 8B `bdSessionID` + `3x u32`）、`bdNATTrav`（`0x0A -> 0x0C`）以及 SDR 模式下 `0x07` BestHost 拦截逻辑。

### 3.2 双实例大厅联调工具 (`dw_lobby_probe.exe`)

```bat
build\build_probe.bat
python docs\TFOC_RE_DB\scripts\test_dual_lobby.py
```

用于在无游戏本体情况下端到端验证双 `tfoc_server.exe` 之间的 Auth/LSG、`UpstreamRelay`、频道推送、QoS `0x28->0x29`、NATTrav `0x0A->0x0C` 和本地存档隔离。

## 4. 构建 Gyro4All 原生 TFOC 陀螺仪摄影机组件（可选）

详见 [patches/gyro4all/README.md](patches/gyro4all/README.md)。基于上游 `Gyro4All`（`3d1bc756a0196b6283264ff7c22ef8fb4106aeb3`，GPL-3.0-or-later）应用补丁后编译即可得到 `winmm.dll` 与 `gyro4all.dll`。

## 5. 逆向数据库脚本复现

`docs\TFOC_RE_DB\scripts\` 包含全部静态 PE/汇编分析、UE3 内存结构 Dump 以及 `Coalesced.ini` / `Coalesced.int` 解密脚本。使用前请根据本机路径调整脚本中的游戏目录（默认 `<FOC_ROOT>` 占位）。
