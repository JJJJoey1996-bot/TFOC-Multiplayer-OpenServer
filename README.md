# TFOC-Multiplayer-OpenServer

**《变形金刚：赛博坦陨落》（*Transformers: Fall of Cybertron*, PC）去中心化联机复活、PC 移植缺陷修复与逆向工程研究仓库**

> A clean, open-source C++20 reference implementation and reverse-engineering database for restoring *Transformers: Fall of Cybertron* multiplayer via a **local BitDemon (Demonware) emulator + Steam Spacewar SDR relay**, with **zero central private server dependency**, **zero game binaries**, and **zero cracks**.

---

## ⚠️ 重要说明 / Disclaimer

- **本仓库仅发布源代码、补丁、构建脚本、逆向工程数据库与工具链**，**不包含**任何 Activision / High Moon Studios 游戏本体文件（`TFOC.exe`、`.xxx`、`.int`）、DLC 文件、Crack/Steam 模拟器文件（`steam_emu.ini`）或 Valve 二进制/SDK 头文件。
- 本项目为 **100% 独立自研 C++20 开源实现**，完整公开服务端、隧道、客户端补丁与逆向资料，供社区开发者学习、参考与二次构建。
- 仅用于游戏保存（preservation）、互操作性研究与学习交流；使用联机功能需拥有合法的游戏客户端。

---

## 一、核心架构：无需中心私服的联机方案

原版 PC 版 *Transformers: Fall of Cybertron* 依赖已停服的 **Demonware (BitDemon, TitleID `18341`)** 后端以及 UE3 `TDwNetDriver` P2P/DTLS 架构。本项目采用 **“不改游戏本体 + 本地 Demonware 模拟服 + Steam Spacewar SDR 隧道 + 运行时 Hook”** 的架构：

```mermaid
flowchart LR
    Game["TFOC.exe (原版 x86)"]
    Proxy["dinput8.dll (IAT Hook + ASI Loader)"]
    ASI["TFOCFix.asi (运行时补丁)"]
    Server["tfoc_server.exe (本地 BitDemon 18341)"]
    Save["Save/TFOC_Online/ (本地个人存档隔离)"]
    Relay["tfoc_steam_relay.exe (Spacewar 480 SDR)"]
    Steam["Steamworks SDR 骨干网"]
    Peer["其他玩家 (相同本地栈)"]

    Game --> Proxy
    Proxy --> ASI
    Proxy -->|"Auth 3075 / Lobby 3074 / STUN 3074"| Server
    Server -->|"svc=15/10/23/4 本地落盘"| Save
    Server -->|"UpstreamRelay: 仅转发 svc=21/11"| Relay
    Proxy -->|"UDP 7777 <-> 127.200.0.1:7777"| Relay
    Relay <-->|"ISteamNetworkingSockets"| Steam
    Steam <--> Peer
```

### 架构设计特点

- **去中心化服务端**：无需中心化云端私服，每位玩家本机运行轻量级 `tfoc_server.exe`（模拟 Demonware BitDemon TitleID `18341`）。
- **Steam Spacewar (`AppID 480`) + Valve SDR 穿透**：房间发现走 `ISteamMatchmaking`，Demonware TCP 与游戏 UDP 流量经 `ISteamNetworkingSockets` 多路复用隧道中继，天然穿透 NAT。
- **不替换原版 `steam_api.dll` 与 `TFOC.exe`**：通过轻量级 `dinput8.dll` IAT Hook 与 `TFOCFix.asi` 运行时插件接入并修复游戏本体缺陷。
- **本机存档隔离（`LocalSaveVault`）**：个人等级、解锁与自定义机体（`CustomChar`）落盘在本地 `Save\TFOC_Online\<profile>\`，多人联机互不串档。

---

## 二、主要技术成果与逆向突破

详细证据、虚拟地址（VA）、结构体偏移与反汇编记录全部收录在 [`docs/TFOC_RE_DB/`](docs/TFOC_RE_DB/INDEX.md)：

1. **完整本地 Demonware (BitDemon, TitleID `18341`) 实现（`src/tfoc_server/`）**
   - 实现 `Tiger-192`（IV 派生与密钥哈希）、`3DES-EDE3-CBC`（8 字节零填充）和 `HMAC-SHA1`（基于 Windows `BCrypt`）。
   - 支持 Auth 操作码（`0x00`/`0x0A`/`0x10`/`0x14`/`0x1C`）与 LSG 握手（`svc=7`）。
   - 精确还原 `bdMatchMakingInfo`（37B `commonAddr` + 8B `dw_blob` 格式 `bdSessionID` + 修正顺序的 `session_type`/`max_players`/`current_players`）及 **`TnMatchMakingInfo` 7 个扩展字段 + 3 个子类尾部字段（`playlist_id`、`is_open`）**，解决“房间已满 / 不可恢复错误 / 跨模式串房”。
   - 实现 `LobbyHub` 与 `BD_LOBBY_SERVICE_PUSH_MESSAGE`（`msg_type=2`，含 `pt=6` 邀请推送、`pt=7/8` 频道/定向推送），补齐 `bdMessaging` 全部 5 个任务（含关键的 `task=4 sendToChannel` 与 `task=5 sendToUser`），并在中继模式下将内嵌 `37B bdCommonAddr`（`0x16`/`0x02`/`0x08`）重写为 `127.200.0.1:7777`。
   - 实现 `bdIPDiscovery`（`0x1E -> 0x1F`）、双端口 `bdNATTypeDiscovery`（`0x14 -> 0x15`, `BD_NAT_OPEN`）、`bdQoSProbe` 18B 回包（`0x28 -> 0x29`）、`0x0E` 保活识别。

2. **关键 NATTrav `case 0x0C` 源地址与 DTLS 修复**
   - 逆向 `bdNATTravClient::receiveFrom`（`0x00F402E7`）确认 `case 0x0C` 记录的是 **UDP 包源地址**而非载荷里的 `addr2`。
   - 改为由 `tfoc_server.exe` 调用 `tfoc_steam_relay.exe` 的 `POST /nattrav_reply` 从 `27700` 端口发出 `0x0C`，经 `dinput8.dll` 将源地址改写为 `127.200.0.1:7777`，让 `bdDTLSInit`（`0x01 0x02`）正确进入 SDR 隧道。

3. **公开 PVP 倒计时 `0x07`/`0x08` BestHost 分裂修复（`TFOCFix.asi` + `tfoc_server.exe`）**
   - 定位 `TnOnlineGameSettings +0x90` 的 `0x2000` 位（`bAllowLobbyBestHost`）会在公开局倒计时约 2 秒触发 `OnTimerExpiredBroadcastMigrateToBestHost`（`0x00972F40`）广播 `0x07` 导致房主分裂。
   - 双保险修复：客户端清除 `0x2000`（完整保留 `0x4000`/`0x8000` 掉线房主迁移），服务端在 SDR 模式下抑制 `ch=0` 的 `0x07`。

4. **Steam 好友列表与 `sessionAndPresence` RichPresence 代理（`src/tfoc_net_proxy/`）**
   - IAT 代理 `ISteamUser016` 与 `ISteamFriends011`（含 `SetRichPresence` slot 36 / `GetFriendRichPresence` slot 38 同步 16 位十六进制 `bdSessionID`），恢复游戏内好友列表与“加入游戏”按钮。
   - Hook `SteamAPI_RestartAppIfNecessary` 返回 `false`，配合启动器注入 `SteamAppId=480` 与自动清除 ASLR 标志（`0x8140 -> 0x8100`），免替换正版 Steam `TFOC.exe`。

5. **PC 移植缺陷与网络瓶颈修复（`src/tfoc_fix_asi/`）**
   - 解除 30 FPS 限制（Hook `GetMaxTickRate` vtable slot `0x017533F0`，避免 `FPS=` 命令行引起的慢动作 Bug）。
   - 解除 2012 年 7 KB/s 网络限速（`MaxClientRate`/`MaxInternetClientRate` 提升至 `65536 B/s`，`TotalNetBandwidth=500000`，关闭 `bDynamicNetSpeed`，`NetServerMaxTickRate=35Hz`，`ConnectionTimeout=20s`）。
   - 修复 `TnLobbyGameBase` 8 秒异步等待与 `TnLoadProfileStatusMessageBox` 1 秒最小弹窗等待；修复 Deathmatch `"Party Too Large: 0"`；支持 2 人开 PVP、无边框窗口、DLC/等级/商店进度解锁、关闭鼠标平滑与遥测等。

6. **本地存档隔离（`LocalSaveVault` + `UpstreamRelay`）**
   - `svc=15`（`bdKeyArchive`）、`svc=10`（`bdStorage` 含 `CustomChar`）、`svc=23`（`bdCounter`）、`svc=4`（`bdStats`）始终落盘在本机 `Save\TFOC_Online\<profile>\`，仅将 `svc=21`/`svc=11` 通过异步 `UpstreamRelay` 转发给房主。

7. **Gyro4All 原生 TFOC 陀螺仪摄影机补丁（`patches/gyro4all/`，GPL-3.0-or-later）**
   - 修复 High Moon UE3 `GNames` 1 字节对齐导致行为绑定丢失的问题，直接读写 `HmCamera` 状态栈，并实现不破坏车辆转向耦合的 `TnCarForm` 陀螺仪转向。

8. **UE3 `Coalesced.ini` / `Coalesced.int` 加密解析与汉化工具链（`tools/chs_localization/`）**
   - 完整逆向 61 字节滚动 XOR 加密格式（ASCII 与 UTF-16LE 仅异或低字节规则），提供提取、分片、校验、打包与 GFx 字体构建脚本。

---

## 三、仓库目录结构

```text
TFOC-Multiplayer-OpenServer/
├── src/                        # 核心 C++20 源码
│   ├── common/                 # 共享库：bd_buffer, bd_crypto (Tiger192/3DES/HMAC), pe_laa, tfoc_config
│   ├── tfoc_server/            # 本地 BitDemon (Demonware TitleID 18341) 复活服务端
│   ├── tfoc_steam_relay/       # Steam Spacewar (AppID 480) SDR 中继桥
│   ├── tfoc_net_proxy/         # x86 dinput8.dll (IAT Redirect + SteamFriends/User Proxy + ASI Loader)
│   ├── tfoc_fix_asi/           # x86 TFOCFix.asi (运行时优化、BestHost/PVP/UI/Unlock 补丁)
│   ├── tfoc_launcher/          # x64 TFOC_Launcher.exe (Win32 + GDI+ Steam 风格启动器)
│   └── tools/                  # dw_lobby_probe.cpp (无游戏本体协议端到端探针)
├── build/                      # 便携构建脚本 (build_all.bat, build_probe.bat)
├── config/                     # 默认配置模板 (tfoc_fix.ini)
├── patches/
│   └── gyro4all/               # Gyro4All TFOC 原生摄影机引擎补丁与源码 (GPL-3.0-or-later)
├── docs/
│   └── TFOC_RE_DB/             # 完整逆向工程数据库（索引、函数表、偏移、6 个专题深潜、证据 JSON 与 Python 脚本）
├── tools/
│   └── chs_localization/       # 汉化工具链、规划文档、术语表（不含游戏资源或字体）
├── BUILDING.md                 # 构建与自检指南
├── LICENSE                     # MIT（patches/gyro4all/ 为 GPL-3.0-or-later）
└── README.md
```

---

## 四、快速开始（供开发者参考与构建）

请阅读 [BUILDING.md](BUILDING.md) 获取完整的编译与测试说明：

1. 安装 **Visual Studio 2022 Build Tools**（x86 + x64 C++）。
2. 将 Valve 官方 Steamworks SDK 公共头文件放入 `third_party/steamworks/public/steam/`（或设置 `STEAMWORKS_HDR`）。
3. 运行 `build\build_all.bat`。
4. 运行 `out\tfoc_server.exe --self-test` 验证加密、包结构与 SDR 防分裂逻辑。

---

## 五、开源参考与致谢

- [open-bitdemon-emulator](https://github.com/Laupetin/open-bitdemon-emulator) — BitDemon 协议帧结构与 `Tiger-192` / `3DES-EDE3-CBC` 测试向量参考
- [Transformers-Demonware-Server](https://github.com/RoboGamer1HD/Transformers-Demonware-Server) — 变形金刚系列 Demonware 服务端流程参考
- [demonware-cod4](https://github.com/Demonware-Custom-Server/demonware-cod4) — 早期 Demonware 协议实现参考
- [demonware-companion](https://github.com/hosseinpourziyaie/demonware-companion) — `bdByteBuffer` 与服务结构参考
- [Gyro4All](https://github.com/gfgerard/Gyro4All) & [GyroLib](https://github.com/gfgerard/GyroLib) (GPL-3.0-or-later) — 陀螺仪瞄准框架（补丁源码见 `patches/gyro4all/`）
- [Sarasa Gothic（更纱黑体）](https://github.com/be5invis/Sarasa-Gothic) (SIL OFL 1.1) — 汉化字体构建依赖
- **Console Teletraan** (Sp00ky480, Nexus Mods) — 兼容性已核验（不含其资源文件）
- **Valve Steamworks SDK** — 仅通过运行时动态加载用户本机 `steamclient64.dll` 与编译期外部公共头文件使用

---

## 六、License

- 本仓库自研源码、逆向文档与工具脚本采用 [MIT License](LICENSE)。
- `patches/gyro4all/` 目录下的修改与新引擎文件遵循 [GPL-3.0-or-later](patches/gyro4all/LICENSE.txt)。
