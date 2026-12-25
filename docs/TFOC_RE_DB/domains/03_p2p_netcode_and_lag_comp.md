# Domain 03 — P2P Netcode, Lag Compensation & SDR Relay Interaction

Status: `VERIFIED` netdriver/config/savedmove/Demonware RPC/NAT keepalive layout; `AllowSmoothCorrection` UnrealScript bytecode path remains `TODO`.

## 1. Active Network Driver Stack (`VERIFIED`)

From `PC-TransEngine.ini` (`evidence/final_static_extraction.json`) and live defaults (`evidence/live_domain_details.json`):

- `[Engine.Engine] NetworkDevice=IpDrv.TDwNetDriver`
- `[IpDrv.TDwNetDriver] NetConnectionClassName=IpDrv.TDwConnection`
- `[IpDrv.TcpNetDriver] NetConnectionClassName=IpDrv.TcpipConnection`
- `[Engine.NetDriver] AllowPeerConnections=True`, `AllowPeerVoice=True` (`TcpNetDriver` sets `AllowPeerConnections=False`)
- `[LiveSock] bUseVDP=True`, `bUseSecureConnections=false`, `MaxDgramSockets=64`, `MaxStreamSockets=16`, `DefaultRecvBufsizeInK=256`, `DefaultSendBufsizeInK=256`
- `[IpDrv.OnlineGameInterfaceImpl] LanAnnouncePort=14001`, `LanQueryTimeout=2.0`, `LanPacketPlatformMask=1`, `LanGameUniqueId=0x000B100D` (note: `tfoc_server.exe` uses UDP `14002` for its own LAN room beacon)

## 2. Hard-Coded Bandwidth, Tick & Timeout Bottlenecks (`VERIFIED`)

Console-era 2012 limits baked into `PC-TransEngine.ini` & `PC-TransGame.ini`:

| Parameter | Where | Stock Value | Modern LAN / SDR Target (Candidate) |
| --- | --- | --- | --- |
| `MaxClientRate` | `TDwNetDriver +0x68`, `TcpNetDriver +0x68` | `10,000` B/s (`NetDriver` base `15,000`) | `65,536`–`100,000` B/s |
| `MaxInternetClientRate` | `TDwNetDriver +0x6C`, `TcpNetDriver +0x6C` | **`7,000` B/s** | `65,536`–`100,000` B/s |
| `ConfiguredInternetSpeed` | `[Engine.Player]` | `10,000` B/s | `65,536`+ |
| `ConfiguredLanSpeed` | `[Engine.Player]` | `20,000` B/s | `100,000`+ |
| `TotalNetBandwidth` | `[Engine.GameInfo]` | `32,000` B/s (split across `MaxPlayers=12` -> **2.6 KB/s/player!**) | `500,000`–`1,000,000` B/s |
| `MaxDynamicBandwidth` | `[Engine.GameInfo]` | **`7,000` B/s** | `65,536`+ |
| `MinDynamicBandwidth` | `[Engine.GameInfo]` | **`4,000` B/s** | `20,000`–`32,000` |
| `bDynamicNetSpeed` | `PC +0x360` (`[Engine.PlayerController]`) | **`true`** (throttles players down to `4 KB/s` on ping spikes!) | `false` (or raise floor) |
| `NetServerMaxTickRate` | `TDwNetDriver +0x70`, `TcpNetDriver +0x70` | **`30`** Hz | **`30`–`35` Hz default** (KF2 dev Moly warns `>35 Hz` risks UE3 AI sinking into floors; keep `>35` INI-only A/B!) |
| `LanServerMaxTickRate` | `[IpDrv.TDwNetDriver]`, `[IpDrv.TcpNetDriver]` | **`35`** Hz | `35` Hz baseline |
| `ConnectionTimeout` | `TDwNetDriver +0x50` | **`8.0` s** (`TcpNetDriver`: `60.0` s) | `20.0`–`30.0` s (SDR reconnect tolerance) |
| `InitialConnectTimeout` | `TDwNetDriver +0x54` | `50.0` s | `50.0` s (OK) |
| `AckTimeout` | `[IpDrv.TDwNetDriver]` | `1.0` s | `0.5`–`1.0` s |
| `KeepAliveTime` | `TDwNetDriver +0x58` | `0.2` s | `0.2` s (OK) |
| `RelevantTimeout` | `TDwNetDriver +0x5C` | `5.0` s | `5.0` s (OK) |
| `SpawnPrioritySeconds` | `TDwNetDriver +0x60` | `1.0` s | `1.0` s (OK) |
| `ServerTravelPause` | `TDwNetDriver +0x64` | `4.0` s | `2.0`–`4.0` s |
| `DynamicPingThreshold` | `PC +0x3F4` (`[Engine.PlayerController]`) | `400.0` ms | Tune / test |
| `MaxResponseTime` | `PC +0x36C` | `0.125` s | `0.125` s |
| `ServerStartGameplayTimeout` | `PC +0x364` | `80.0` s | `80.0` s |
| `ProgressTimeOut` | `PC +0x458` | `8.0` s | `15.0` s for SDR |
| `MaxTimeMargin` / `Slack` / `Min` | `GameInfo +0x2B0 / +0x2B4 / +0x2B8` | `0.0` / `1.35` / `-1.0` | **DO NOT CHANGE `MaxTimeMargin`!** Disassembly of `CheckSpeedHack @ 0x00BAD2A0` proved `MaxTimeMargin <= 0.0f` **immediately returns `1` (disabled)**. Raising it to `0.15` would *enable* velocity-zeroing snapbacks (`Pawn->Velocity = 0` at `0x00BAD35F`)! |

### Verified Disassembly (`2026-12-24`)
- **`APlayerController::CheckSpeedHack` (`0x00BAD2A0`, called from `ServerMove` @ `0x00C921CF`)**:
  - Reads `GameInfo->MaxTimeMargin (+0x2B0)`. If `ServerTimeStamp (+0x3DC) <= 0.0f` **or** `GameInfo->MaxTimeMargin <= 0.0f` (`0x00BAD2D8: comiss xmm0, 0; jbe 00BAD315`), returns `1` immediately — anti-speedhack is **OFF** in stock TFOC!
  - If enabled (`0 < MaxTimeMargin < 0.2f`) and `TimeMargin (+0x3E0) > MaxTimeMargin (+0x3E8)`: zeroes `Pawn->Velocity (+0xFC/+0x100/+0x104)`, sets `MaxTimeMargin = 0.1f`, returns `0` (reject move -> hard snapback).
  - Constants: `0x014C7CBC = 0.3f`, `0x015D6EE4 = 0.2f`, `0x015BD4FC = 0.7f`, `0x015B7CB4 = 0.1f`, `0x01635CB4 = -0.3f`, `0x0156B844 = 0.002f`.
- **`ServerMove` (`0x00C92070..0x00C9242B`)**:
  - Clamps `DeltaTime = min(MaxResponseTime (+0x36C = 0.125f), TimeStamp - CurrentTimeStamp (+0x3D4))` at `0x00C92103..0x00C92174` (note `esi = PC+0x10` interface ptr).
  - Calls `CheckSpeedHack @ 0x00C921CF`; if `0`, zeroes `Pawn->Velocity` (`0x00C9227B..0x00C9228B`).
- **`SendClientAdjustment` (`0x00704ED0..0x007051FE`)**:
  - Dispatches `ClientAckGoodMove (0x008A4FB0)`, `LongClientAdjustPosition (0x00704FE5)`, `VeryShortClientAdjustPosition (0x0058C2D0)`, `ShortClientAdjustPosition (0x0052CDD0)`, or `ClientAdjustPosition (0x00B7B070)`.
- **Property registration (`0x00A9854E..0x00A986EA`)**: confirmed `NetDriver` offsets `MaxClientRate +0x68`, `MaxInternetClientRate +0x6C`, `NetServerMaxTickRate +0x70`, `bClampListenServerTickRate +0x74`.
- **`UGameEngine::Tick` (`0x006C8690..0x006C8877`)**: uses `GUseFixedTimeStep [0x01912058]`, `GFixedDeltaTime [0x018CF720]`, `GDeltaTime [0x018CF718]`, and calls `GEngine->GetMaxTickRate` (`vtable+0x148`).

**Critical finding**: In a 12-player match, `TotalNetBandwidth=32000` with `bDynamicNetSpeed=true` and `MinDynamicBandwidth=4000` starves *every* client down to ~2.6–7 KB/s — far below UE3's replication cost for fast-moving transforming pawns at `NetUpdateFrequency=100.0` Hz.

## 3. Client-Side Prediction & Reconciliation (`SavedMove` / `TnSavedMove`, `VERIFIED`)

High Moon extended UE3's `SavedMove` (`PC+0x3BC` linked list) with `TnSavedMove` (19 additional properties, offsets `+0xC0..+0xE4`):
- Standard UE3 fields: `TimeStamp (+0x2C)`, `Delta (+0x30)`, `_Acceleration (+0x34)`, `_Rotation (+0x40)`, `StartVelocity (+0x5C)`, `StartLocation (+0x70)`, `SavedPhysics (+0x94)`, `SavedLocation (+0x98)`, `SavedVelocity (+0xB0)`, `CustomTimeDilation (+0xBC)`.
- High Moon `TnSavedMove` fields:
  - `+0xC0` flags: `HasUserInput`, `IsBlocking`, `IsFineAiming`, `IsSprintDesired`, `MeleeFlight`, `PressedJump`, `PressedSprint`
  - `+0xC4 / +0xC8`: `ViewYaw`, `ViewPitch`
  - `+0xCC..+0xCF`: `HoverInput`, `DodgeInput`, `Handedness`, `SavedAcrobaticsState`
  - **`+0xD0..+0xE4` acceleration-merge tolerances** (used to decide when consecutive moves can be combined or re-simulated):
    - `SprintAccelerationSizeTolerance (+0xD0)`, `SprintAccelerationAngleTolerance (+0xD4)`
    - `MajorAccelerationSizeTolerance (+0xD8)`, `MajorAccelerationAngleTolerance (+0xDC)`
    - `MinorAccelerationSizeTolerance (+0xE0)`, `MinorAccelerationAngleTolerance (+0xE4)`
- `SmoothCorrection` (2 UTF-16LE hits in binary) and `AllowSmoothCorrection` (`GNames`) exist in `TFOC.exe` — exact VA & threshold disassembly are `TODO`!
- `TnPlayerReplicationInfo` also replicates `LastShotTime (+0x528)` and `LastHitTime (+0x52C)`; `TnGameReplicationInfoMultiplayer` references `NetTrafficHistory`.
- `ReservationBeacon` timeouts (`PC-TransEngine.ini`): `ReservationRequestTimeoutRange=(Min=15,Max=20)`, `HostSendHeartbeatDelay=5`, `ClientSendHeartbeatDelay=5`, `HostReceiveHeartbeatTimeoutTraveling=50`, `HostReceiveHeartbeatTimeoutConnected=10`, `ClientReceiveHeartbeatTimeoutTraveling=50`, `ClientReceiveHeartbeatTimeoutConnected=10`.

## 4. Demonware NAT, STUN, QoS & Steam SDR Interaction (`VERIFIED` + `TODO`)

- `bdIPDiscovery (0x00F45E40)`: UDP `0x1E 02 00` -> reply `0x1F 02 00 [ip4][port2]` (handled in `tfoc_server.exe`).
- `bdNATTypeDiscovery (0x00F45FA0 / 0x00F45FC0)`: UDP `0x14 02 00 [flag]` -> reply `0x15 02 00 [cliAddr][srvAddr]`, `flag=3/2` replies from alt UDP `3076` so client classifies as `BD_NAT_OPEN` (handled in `tfoc_server.exe`).
- `bdNATTravClient (0x00F3EDAF..0x00F416FD)`: Active when connecting peers; bypassed cleanly when `dinput8.dll` maps Steam SDR virtual IPs (`127.200.x.y`) to local `relay_udp_base_port`.
- `bdQoSProbe::acceptPacket (0x00F3C7E5+)`: **Checks packet types `0x28` and `0x29`** (`sub eax, 28h; je ...; dec eax; je ...`).
- **UDP `3074` opcode `0x0E` (`VERIFIED 2026-12-24` = `bdNATTravClient::sendKeepAlive` @ `0x00F3F080..0x00F3F200`)**:
  - 29-byte packet sent **4x in a burst every 15.0s** from client port `7777` to `127.0.0.1:3074`.
  - Disassembly of `bdNATTravClient::receiveFrom` (`0x00F40120`) jump table (`0x00F40664`) proved the client ONLY handles opcodes `0x0A, 0x0B, 0x0C, 0x0D`. `0x0E` is strictly a one-way NAT pinhole keepalive — **no reply expected**.
  - Handled explicitly in `tfoc_server.exe` (`run_stun_server`): counted via `g_stun_keepalives`, logged only on `#1` and every 100th packet. `bdQoSProbe` (`0x28`/`0x29`) also counted via `g_stun_qos_pkts`.
- **UDP `3074` opcode `0x0A` -> `0x0C` (`VERIFIED 2026-12-24` = `bdNATTravClient::sendStage1`, `0x00F3EBE0`, `0x00F3ED2F`, `0x00F402E7`, `0x00F46370`, `0x00F1B550`)**:
  - Exact 29-byte wire layout: `[u8 type][u16 ver=2][10B HMAC-SHA1(id4||addr1||addr2)][u32 id4][6B addr1][6B addr2]`.
  - **`type` byte `[0]` is NOT covered by the 10-byte HMAC-SHA1**, so changing `buf[0]` from `0x0A` (`INTRO REQ`) to `0x0C` (`INTRO REPLY`) produces a cryptographically valid reply.
  - Handled in `tfoc_server.exe` (`run_stun_server`), tracked via `g_stun_nattrav_replies` in `GET /status` and tested in `--self-test`.
- **Steam Relay / Dual-Peer Matchmaking Fixes (`VERIFIED 2026-12-24`)**:
  - `UpstreamRelay` connects over SDR TCP to Host `127.0.0.1:3075` and authenticates via opcode `0x10` (`AnonymousForMmp`); `tfoc_server.exe` now assigns distinct `"RelayPeer_" + g_next_relay_peer_id++` identities (`is_relay = true`) instead of colliding with the host's own `PlayerName` (`0x0A`/`0x0C` local game auth stays bound to `g_cfg.player_name`).
  - `createSession (svc=21, task=1)` parses `session_type (u32)`, `max_players (u32)`, and session name (`"Party..."` -> `is_party_session = true`, distinct from `"Game"`).
  - `findSessions (svc=21, task=5)` filters out `rm.is_self`, `rm.owner_conn_id == conn_id`, `rm.is_party_session`, and launcher mirror rows (`room_id` starting with `"steam-"`), and always rewrites remote sessions' `commonAddr` to `127.200.0.1:7777` (`build_common_addr_37(g_cfg.virtual_host_ip, 7777, 1)`) in `steam_relay` mode.
  - `replace_remote_steam_rooms` (`POST /sync_remote_rooms`) MUST only erase `source == "steam_relay"` entries whose `room_id` starts with `"steam-"`; previously it erased real live Demonware `"dw-*"` game sessions every 10s (`dw-1003` wiped 2s after creation in real Sandbox test).
  - `POST /set_player_name` added on `tfoc_server.exe` (Launcher notifies both `21313` and `21312` so `GET /peers` `self_name` updates live).
  - `inviteToSession (svc=21, task=8)` now parses and logs `sid`, `msg_bytes`, and `target_uid`.
  - `tfoc_steam_relay.exe` deduplicates client SDR connections by peer `CSteamID` (`g_client_conn_map`), guards duplicate joins, sets `"is_self":1` on its own hosted lobby, syncs lobby member names (`"tfoc_name"`) via `POST /sync_peers` every 5s and on `LobbyChatUpdate_t`, and exposes `GET /peers` + `POST /set_player_name`.
- **SteamUser016 & SteamFriends011 Auto-Friends IAT Proxy (`VERIFIED 2026-12-24`)**:
  - `Binaries\steam_emu.ini` defaults to `#AccountId=0` and `UserName=Player`, causing identical emulator SteamIDs (`0110000100000666` / `0x110DBA69422A5D99`) across PCs.
  - `dinput8.dll` IAT-hooks `steam_api.dll!SteamUser` and `steam_api.dll!SteamFriends` using x86 `this`-swapper thunks (`8B 0D <real_obj> FF 25 <real_fn>` on a `VirtualAlloc` RWX page) without touching `steam_api.dll` or `steam_emu.ini`:
    - `ISteamUser016` slot `2` (`+0x08` `GetSteamID`): returns real Spacewar `steam_id` from `tfoc_steam_relay /status` (or deterministic FNV-1a fallback from `PlayerName` in LAN mode).
    - `ISteamFriends011` slots: `0` (`+0x00` `GetPersonaName`), `3` (`+0x0C` `GetFriendCount`), `4` (`+0x10` `GetFriendByIndex`), `6` (`+0x18` `GetFriendPersonaState` -> `1` Online for peers and self), `7` (`+0x1C` `GetFriendPersonaName` -> returns `g_self_persona_name` for self and ring-buffered peer name for peers; verified via `0x006B7AE0..0x006B7B69` that `TFOC.exe` never calls slot `0` and falls back to `0x004101B0` / `0x00534230` `"%016llx"` hex SteamID when slot `+0x1C` returns `""`!), `10` (`+0x28` `HasFriend`).
    - Polls `tfoc_server.exe GET /peers` every 1s (syncing both peer list and `self_name`) so same-room/LAN peers automatically appear online in the in-game Friends List.
  - `ReadFriendsList` (`0x0082585E..0x00825930`) verified converting each friend's `CSteamID` via `0x004101B0` (`%016llx`) and hashing via `0x00F28600` to Demonware ID (real Host->Sandbox invite targeted `0x950B7C7944EB2294`, matching Sandbox's `ownerId`).
  - Live `TFOC.exe` smoke test confirmed `hooks: ... sf=1 su=1`, `SteamFriends auto-friends proxy installed (persona=Autobot)`, and clean stability (no crash).
- **`bdMatchMakingInfo::deserialize` (`0x00F24690..0x00F247E2`) & `getHostAddrAsCommonAddr` (`0x00F2457C`) (`VERIFIED 2026-12-24`)**:
  - Exact wire order for `findSessionFromID` (`svc=21, task=4`) and `findSessions` (`svc=21, task=5`) (verified from live `createSession` RAM `0x1D882604` + `bdMatchMakingInfo::deserialize` `0x00F24690` + `serialize` `0x00F24410`):
    1. `dw_blob` `commonAddr` — **MUST be exact 37 bytes (`0x25`)**: `5x (4B IPv4 net + 2B port LE)` local + `(4B IPv4 net + 2B port LE)` public + `1B NATType` (`1` = `BD_NAT_OPEN`), unused slots `00 FF 00 FF 00 00`.
    2. `dw_blob` `bdSessionID` — **8 bytes** (`0x00F231D0`).
    3. `u32` `session_type` (`+0x110`, e.g. `5` = Escalation, `6` = Private/Idle, `2` = Public MP)
    4. `u32` `max_players` (`+0x114`)
    5. `u32` `current_players` (`+0x118`) — **CRITICAL**: previously swapped with `session_type`, causing `TFOC.exe` to read `5/4` or `6/4` players and reject `Join Game` with `"The game is full or no longer available."`!
  - Corrected `task=8` (`bdMatchMaking::inviteToSession`, `0x180F6CC`) and `task=9` (`bdMatchMaking::submitPerformance`, `0x00F22660`) — previously `task=8` was mistakenly grouped with `findSessions`.
- **Previously unmapped lobby RPCs (`VERIFIED 2026-12-24`)**:
  - `svc=9, task=14` = `bdFriends::getIncomingProposals` (`0x00F27D5D`, `bdFriendProposal @ 0x00F27610`).
  - `svc=11, task=2` = `bdMessaging::unsubscribeFromChannel` (`0x00F25214`).
  - `svc=11, task=4` = `bdMessaging::sendToChannel` (`0x00F25360`).
  - `svc=11, task=7` = `bdMessaging::getNotifications` (`0x00F24F9F`, `bdNotification @ 0x00F27720`).
- **`bdQoSProbe` (`0x28` -> `0x29`, `VERIFIED 2026-12-24`, `0x00F3AD30`, `0x00F3C330`, `0x00F3C7E5`, `0x00F45720`, `0x00F458F0`, `0x00F45C90`)**:
  - After `findSessions` returns a peer room and `0x0A -> 0x0C` succeeds, `TFOC.exe` sends 4x 17B `0x28` probes (`[u8 0x28][u64 timestamp][u32 id][u32 probes]`) to UDP `3074` before aborting and falling back to hosting.
  - Exact 18B `0x29` reply layout (`bdQoSReplyPacket::deserialize @ 0x00F458F0`, `ctor @ 0x00F45720`): `[u8 0x29][u32 id (from req+9)][u64 timestamp (from req+1)][u8 enabled=1][u32 data_len=0]`.
  - Implemented in `tfoc_server.exe` (`run_stun_server`, `g_stun_qos_replies`), added `SDR UDP TX/RX` telemetry logging in `tfoc_steam_relay.exe`, and verified end-to-end in `dw_lobby_probe.exe` + `test_dual_lobby.py` (`stun_qos_replies=1`).
- **Dual-server lobby + save-isolation self-test (`VERIFIED 2026-12-24`, `evidence/verify_dual_lobby.json`)**:
  - Tested Host + Client `tfoc_server.exe` instances via `tools/dw_lobby_probe.cpp` (local auth via `0x0C` decrypting ticket with `kDefaultKey`) + `scripts/test_dual_lobby.py` through real `UpstreamRelay` (`0x10` -> `RelayPeer_1`): UDP `0x1E/0x14(OPEN)/4x 0x0E/0x28->0x29/0x0A->0x0C`, auth/LSG, `svc=9/14`, `svc=11/2,4,7`, `svc=21/1,3,4,5,6,8,9`, `Game`+`Party` self/party filtering, `dw-*` survival across `/sync_remote_rooms`, `/set_player_name`, `127.200.0.1:7777` `commonAddr` rewrite, `/sync_peers`+`/peers`, `relay_peer_distinct=true`, `msg_channel_sends=2`, and `LocalSaveVault` isolation (`host_save.keys=1`, `client_save.keys=1`, `host=99999`, `client=11111`) -> **`ALL DUAL-CLIENT LOBBY TESTS PASSED!` (`ok=true`)**.
- `bdDTLS` strings (`33` unique) are compiled into `TFOC.exe` (e.g., `bdDTLSAssociation`, `bdDTLSData`).

## 5. Optimization Plan (`TODO`)
1. **Runtime net-rate unlock in `TFOCFix.asi` (`VERIFIED 2026-12-24`)**:
   - Baseline live capture proved `GameInfo.MaxDynamicBandwidth (7000)` **overwrote live `TDwNetDriver.MaxClientRate` down from `10000` to `7000`** in both `TnSurvivalGame` and `TnVersusGame`.
   - Implemented & verified live in `verify_survival_60_t35.json` (`TnSurvivalGame`, `MaxPlayers=4`) and `verify_versus_60_t35.json` (`TnVersusGame`, `MaxPlayers=12`): `TDwNetDriver` `MaxClientRate=65536`, `MaxInternetClientRate=65536`, `NetServerMaxTickRate=35`, `ConnectionTimeout=20.0`; `GameInfo` `TotalNetBandwidth=500000`, `MinDynamicBandwidth=32000`, `MaxDynamicBandwidth=65536`, `AdjustedNetSpeed=65536`; `PC.bDynamicNetSpeed` (`+0x360`, mask `0x1000`) cleared (`0x10005100 -> 0x10004100`).
   - **Kept `GameInfo.MaxTimeMargin (+0x2B0) = 0.0f` untouched** (`CheckSpeedHack` is disabled when `0.0f`!).
   - Loopback note (`verify_loopback_2client.json`): `MP_Array_BASE_m?game=TransContent.TnVersusGame?listen` hosts cleanly (`NetMode=2`, `TDwNetDriver`), while raw CLI client `127.0.0.1:7777` does not join `TDwNetDriver` without a Demonware session via `tfoc_server.exe`.
2. **Move-combining & autonomous move cap (`VERIFIED 2026-12-24`)**:
   - Live `MP_Array_BASE_m` probe proved `Default__TnSavedMove` and live `TnSavedMove` instances held **all `0.0f`** at `+0xD0..+0xE4` despite `Coalesced.ini` specifying `0.1/10/0.8/90/0.5/25`.
   - `TFOCFix.asi` now patches `MaxAutonomousMoveDeltaTime (+0x400)` `0.037 -> 0.05` (`autoMove=5`) and `TnSavedMove +0xD0..+0xE4` -> `{0.15, 12.0, 0.85, 90.0, 0.55, 28.0}` (`savedMove=1`, INI-gated via `MoveCombineTuning=1`).
   - `AllowSmoothCorrection` / `TickSmoothCorrection` (`0x0148E414`, 53 `FName` registration thunks) UnrealScript body remains `TODO`.
3. **UDP `0x0E` & lobby RPCs (`VERIFIED 2026-12-24`)**: Closed. `0x0E` confirmed one-way `bdNATTravClient::sendKeepAlive`; `bdMatchMakingInfo`, `bdFriends(9,14)`, `bdMessaging(11,2/4/7)`, and `bdMatchMaking(21,8/9)` implemented and verified in `evidence/verify_dual_lobby.json`.
4. **SDR Relay MTU & batching**: Ensure `tfoc_steam_relay.exe` forwards `7777` UDP packets with low latency (Nagle disabled on TCP control; unbuffered `k_nSteamNetworkingSend_UnreliableNoDelay` for gameplay UDP).

## 7. Demonware Push Messages, Channel Hub & SDR Direct Peer Identity (`VERIFIED`, 2026-12-24)

### 7.1 `BD_LOBBY_SERVICE_PUSH_MESSAGE` (`msg_type=2`) Dispatch
Verified from `bdLobbyService::pump` (`0x00F20DF0..0x00F20EA0`), `handlePushMessage` (`0x00F1FF20..0x00F20B64`), base vtable `bdLobbyEventHandler` (`0x018100C4`), and concrete TFOC subclass vtable (`0x017B0B40`, constructed at `0x007DEB17`):
- Outer framing inside standard LSG 3DES-encrypted frame (`[len4][0x01][seed4][3DES(0xDEADBEEF + body)]`):
  - `u8 msg_type = 2` (untagged)
  - `set_type_checked(true)`
  - `u32 push_type` (tag `0x08`)
- Jump table `0x00F20B64` / `0x00F20B18` (`push_type - 1`):
  - **`push_type = 6` (`0x00F201CE` -> `bdSessionInvite::deserialize` `0x00F2D8D0` -> `vtbl[+0x1C]` -> `0x00724110` -> `0x00413380`)**:
    `[u64 sender_id][string sender_name <=63B][dw_blob session_id (8B)][dw_blob msg <=1024B UTF-16LE]`
  - **`push_type = 7, 8` (`0x00F2026C` -> `vtbl[+0x14]` -> `0x009739E0` -> `0x00910BE0` -> listeners `vtbl[+0x110]`)**:
    `[u64 sender_id][string sender_name <=63B][u64 ch_id][dw_blob payload <=1024B]`
    Carries binary matchmaking/reservation channel messages sent via `bdMessaging::sendToChannel` (`0x00F252E0` / `svc=11, task=4`).
  - `push_type = 14` (`0x00F20677` -> `vtbl[+0x0C]` -> `0x008250B0` -> `0x004BEA00`): expects `len > 8` with `[8B id][UTF-16LE FString]`, NOT binary reservation blobs.
  - `push_type = 15` (`vtbl[+0x18]`): NOT overridden in TFOC subclass `0x017B0B40` (points to base stub `0x009E79D0`).

### 7.2 Live `sendToChannel(ch=0)` Reservation Flow & CommonAddr Rewriting
Observed in live Host+Sandbox SDR logs:
- `47B` `ReservationRequest`: `[0x01 0x00 0x00 0x00 0x01][8B BE ownerId][u32 BE len=0x10][16B ASCII SteamID64 hex][...]`
- `14B` `ReservationResponse`: `[0x04 0x00 0x00 0x00 0x01][8B BE ownerId][0x00 0x00]`
- `43B` `commonAddr` announce: `[0x16 0x01 0x00 0x00 0x00 0x25][37B bdCommonAddr]` — in `steam_relay` mode, `tfoc_server.exe` rewrites bytes `6..42` to `VirtualHostIP:7777` (`127.200.0.1:7777`) when relaying to remote peers so UDP traverses Spacewar SDR instead of private vEthernet IPs.
- `svc=21, task=6` registers the real Demonware `owner_id` (little-endian `u64`, e.g., Host `0x950B7C7944EB2294`, Client `0x5F2147B8C464A1DE`), captured by `LobbyHub` for exact `inviteToSession` (`svc=21, task=8`) routing.

### 7.3 Bidirectional `UpstreamRelay` Async Push Demux & SDR `kPktPeerHello`
- `tfoc_server.exe`: `UpstreamRelay` now runs a dedicated background reader thread (generation-tracked, `SO_RCVTIMEO=0` after LSG handshake) separating `msg_type=1` task replies (`reply_queue` + `condition_variable`) from `msg_type=2` server pushes (immediately re-encrypted and forwarded down to local `TFOC.exe`), and pre-connects in background after local LSG auth when `role=="joined"`.
- `tfoc_steam_relay.exe`: added `kPktPeerHello = 0x05` (`[0x05][u64 steam_id][u8 name_len][name_bytes]`) exchanged directly over SDR on accept/connect/name-change/5s heartbeat and merged into `POST /sync_peers`, fixing one-way Friends List visibility caused by Spacewar lobby member metadata lag under Windows Sandbox.
- Verified in `evidence/verify_dual_lobby.json` (`ok=true`, `msg_channel_sends=4`, `push_msgs_sent=3`, `push_invites_sent=2`, client `push_msgs_sent=3`).

### 7.4 `bdMessaging::sendToUser` (`svc=11, task=5`) — Complete `bdMessaging` Task Set
Enumerated all `call 0x00F2C000` (`bdInitTask`) sites with `svc=11` in `TFOC.exe`:
- `task=1` (`0x00F250CE`): `subscribeToChannel(u64 ch_id)`
- `task=2` (`0x00F2521E`): `unsubscribeFromChannel(u64 ch_id)`
- `task=4` (`0x00F2536A`): `sendToChannel(u64 ch_id, blob)`
- `task=5` (`0x00F254CA`): `sendToUser(u64 ch_id, u64 target_dw_owner_id, blob)` — **required for finishing lobby join!**
- `task=7` (`0x00F24FAE`): `getNotifications()`

Live Sandbox capture showed that right after host accepted `Autobot`'s `47B` `ReservationRequest` (`0x03`), called `MM task=6` (showing `Autobot` with a spinner), and broadcast `0x04` (`23B` member list), the host sent a **`215B` (`0xD7`) `svc=11, task=5` targeted message** (`[0x02][u32=1][u8 len=4]["Game"][37B bdCommonAddr]...`) carrying the host's session address directly to `Autobot`. Previously dropped as `OK (0 results)`, causing `Autobot` to spin until the host timed it out via `0x17` + `MM task=7` (`unregisterPlayer`) after 10s.
- Fixed by implementing `LobbyHub::send_to_user()` (`pt=7`), rewriting embedded `37B bdCommonAddr` in both `0x16` (`43B`) and `0x02` (`215B`) payloads to `VirtualHostIP:7777` in `steam_relay` mode, and switching `entry->dw_owner_id` capture in `MM task=6` to `compare_exchange_strong(0, owner_id)` so registering a joiner never overwrites the host's own ID.
- Note: `kPktPeerHello` confirmed working live in the same run (`Direct SDR PeerHello: Decepticon112` / `Autobot` within ~90ms).

### 7.5 `TnMatchMakingInfo` Subclass Extension & Mode Filtering (`VERIFIED`, 2026-12-24)
Disassembly of `TnMatchMakingInfo::serialize` (`0x007F6310`) and `TnMatchMakingInfo::deserialize` (`0x008E77D0`, vtable slot `0x0171F73C`) proved that `TFOC.exe` appends **7 subclass fields** immediately after the 5 base `bdMatchMakingInfo` fields (`commonAddr`, `sessionID`, `curPlayers`, `maxPlayers`, `sessionType`):
1. `string s1` (max `0x20`, `+0x15D`): `"Game"` or `"Party"`
2. `string s2` (max `0x20`, `+0x13C`)
3. `dw_blob b1` (max `0x10`, `+0x11C`)
4. `u32 u1` (`+0x138`)
5. `string s3` (max `0x40`, `+0x17E`)
6. `u64 u2` (`+0x12C`)
7. `u32 u3` (`+0x134`)
- **Concrete subclass trailing fields (`0x00A81F90` @ vtable `0x016F6580` `[1]`, calls `0x008E77D0` then reads 3 more fields!):**
  8. `u64 ext_u64_extra` (`+0x1C0`, observed `0`)
  9. `u32 playlist_id` (`+0x1C8`, `7`=Escalation, `0`=idle/private)
  10. `u32 is_open` (`+0x1CC`, `1`=joinable/open, `0`=idle)
  **CRITICAL**: Omitting fields 8–10 caused `0x00A81F90` to return `false` (`al=0`) on every `findSessionFromID` (`svc=21, task=4`) reply, leaving `+0x1C0..+0x1CC` zero and triggering `Join Game Failed` immediately with zero `svc=11`/QoS/NATTrav traffic!

Previously `tfoc_server.exe` returned only the 5 base fields, causing `0x008E77D0` to fail (`al=0`) on every `findSessions` / `findSessionFromID` result and leaving session mode/name metadata invalid (`"An unrecoverable error occurred."` + cross-mode joins).
- Observed `findSessions` (`svc=21, task=5`) query `u32` array:
  - Escalation: `[1, 0, 50, 5, 0x75BE5879, 7, 1, 1]` (`q_type=5`, `playlist_id=7`)
  - Public MP TDM: `[1, 0, 50, 2, 0x75BE5879, 1, 1, 1]` (`q_type=2`, `playlist_id=1`)
  - Idle MP menu `createSession` uses `session_type=6`; active Escalation lobby uses `session_type=5`.
- Fixed in `tfoc_server.exe`: parses & stores all 7 `TnMatchMakingInfo` fields on `createSession`, echoes all 7 back on `findSessions`/`findSessionFromID`, filters `findSessions` strictly by `q_type == room.session_type`, prevents `single_peer_fallback` from bouncing self-targeted `sendToUser`/`inviteToSession` (`0x14` abort!) to another peer, and expands `RX dec` logging to `256` bytes.
- `dinput8.dll`: added `ISteamFriends011::GetFriendRelationship` (`slot 5`, `+0x14`) returning `3` (`k_EFriendRelationshipFriend`) for synced peers plus peer-sync / `GetFriendCount` logging in `tfoc_net.log`.
- `tfoc_steam_relay.exe`: added `sync_peers` status logging and SDR disconnect reason/debug logging.

### 7.6 `bdNATTravClient::receiveFrom` (`case 0x0C`) Source-Address Bug & `bdDTLSInit` (`0x01 0x02`) Fix (`VERIFIED`, 2026-12-24)
Live Host+Sandbox test succeeded through matchmaking, reservation, lobby entry, countdown, and Host entering the match, but Client stalled and triggered Host Migration (`16:37:11`). Both sides' `tfoc_server.log` captured 6x 16-byte UDP packets arriving on `STUN:3074` (`01 02 00 00 00 00 <2B> <8B session_id>`, e.g., `F7 03 00 00 00 00 00 00` = `1015`), zero DTLS traffic on SDR.
- Disassembly of `bdSocketRouter::processPacket` (`0x00F379B0..0x00F37A8B`, jump table `0x00F38228` types `1..6`), `bdDTLSInit` (`0x00F453B0`, `deserialize 0x00F45570`, `bdDTLSHeader::deserialize 0x00F46990`), and `bdNATTravClient::receiveFrom` (`0x00F40120`, jump table `0x00F40664` cases `0x0A..0x0D`):
  - `0x01 0x02` (16B) is **`bdDTLSInit`** (`type=1`).
  - `case 0x0C` (`0x00F402E7..0x00F4043B`) verifies the 10B HMAC-SHA1, logs `addr2` (`0x00F40379`), and passes **`from` (`0x00F40360 -> 0x00F403E9`, the UDP source address of the `0x0C` packet!)** to `bdNATTravClientData::onStage1Success` (`0x00F466C0`) — **NOT `addr2`**.
  - Because `tfoc_server.exe` previously replied `0x0C` directly from `127.0.0.1:3074`, `TFOC.exe` registered `127.0.0.1:3074` as the remote peer and blasted `bdDTLSInit` into STUN instead of `127.200.0.1:7777` (SDR).
  - `case 0x0B` (`0x00F401A6`) uses `getAddr1` (`0x00F462D0`) to reply `0x0C` directly to the requester; `0x0D` (`0x00F40942`) is the direct peer-to-peer probe sent prior to falling back to `0x0A`.
- **Fixes applied**:
  - `tfoc_steam_relay.exe`: added `POST /nattrav_reply` (`{"dst_port": ..., "hex": "<58 hex chars>"}`) emitting the `29B` `0x0C` packet directly from `g_udp_local_sock` (`127.0.0.1:27700`) so `dinput8.dll`'s `hook_recvfrom` rewrites `from` to `127.200.0.1:7777`, plus thread-safe `g_udp_send_mu` and `b0=0x..` logging for the first 10 SDR UDP TX/RX packets.
  - `tfoc_server.exe`: in `run_stun_server()` (`0x0A`), routes `0x0C` via `POST /nattrav_reply` in `steam_relay` mode (or when `addr2` is `127.200.*`), forwards `0x0B` to `addr2` for non-loopback `lan` peers, and falls back to `STUN:3074` only when relay is offline (unit tests). Logs a warning if `0x01 0x02` (`bdDTLSInit`) ever hits `3074`.
  - `tfoc_server.exe`: `rewrite_embedded_common_addr_if_sdr()` also rewrites the `37B bdCommonAddr` at offset `1..37` inside `93B` `0x08` host-migration channel announcements (previously leaked private IP `172.31.48.1:7777`).
  - `tfoc_server.exe`: parses trailing `createSession` args (`[u64 extra][u32 playlist_id][u32 is_open]`, observed in live 152B log: `pl=7, open=1` for Escalation vs `pl=0, open=0` for idle) and filters `findSessions` on `q_playlist != 0 && rm.playlist_id != 0 && rm.playlist_id != q_playlist`.
  - `dinput8.dll`: added rate-limited `UDP TX SDR` / `UDP RX SDR` logging (first 10 packets + every 200th).
- Verified end-to-end in `evidence/verify_dual_lobby.json` (`ok=true`, `host_nattrav_injected=[{"dst_port": ..., "len": 29, "op": 12}]`, `msg_channel_sends=5`, `push_msgs_sent=5`, cross-playlist rejection `q_pl=9 vs pl=7 -> 0`).

### 7.7 Live Bidirectional Escalation Verification & Telemetry (`VERIFIED`, 2026-12-24)
Live Host (`Autobot`) + Windows Sandbox (`Decepticon112`) test confirmed **bidirectional Escalation (`session_type=5, playlist_id=7`) gameplay**: both Sandbox-as-Host and Host-PC-as-Host completed the full `0x0D -> 0x0A/0x0C(SDR 27700) -> 0x28/0x29 -> 0x01/0x02/0x03/0x04/0x06` DTLS handshake and played together cleanly.
- **Exact SDR telemetry (`tfoc_steam_relay.log`)**:
  - Packet symmetry: Host `udpTX=9586 udpRX=8153 tcpTX=7365B tcpRX=10091B` vs Sandbox `udpTX=8153 udpRX=9586 tcpTX=10091B tcpRX=7365B` (**zero packet loss, zero crashes, zero UDP sendto errors, zero `bdDTLSInit`-on-`STUN` warnings**).
  - Latency & quality: `ping=0–1ms`, `qL=99–100%`, `qR=98–100%`, `queue=0us`, `rate=262144 B/s`.
  - Throughput: Escalation combat peaked at **`~10.3 KB/s` (`10505 B/s`)** down / `5.2–7.8 KB/s` up — exceeding stock `MaxInternetClientRate=7000 B/s`, validating the `TFOCFix.asi` `65536 B/s` netcode unlock.
  - Jitter: typically `5–500us`, isolated spikes up to `3.6ms` during map transitions.
- **Diagnostics fixes applied to `TFOCFix.asi` after live log audit**:
  - `hook_GetMaxTickRate`: `g_tick_calls` previously counted raw `GetMaxTickRate` calls (`1523–4639/s` in combat); updated to compute true frame pacing from the `delta_time` argument (`fps`, `dt`, and `tickCalls/s`).
  - `apply_borderless_to_hwnd`: added `"watch"` style-revert backoff (>3 reverts in 15s with unchanged rect pauses watch restyling) after Sandbox `1280x720` logged repeated `style=0x14CA0000->0x94000000` flicker every ~2.5s. **Verified live on Sandbox (`17:27:06.783`)**: window flicker stopped completely. (ESC pause flash inside Sandbox remains an isolated VM focus/input quirk; non-VM Host is unaffected.)

### 7.8 Steam Friends `"sessionAndPresence"` RichPresence Sync (`VERIFIED`, 2026-12-24)
Live user report showed the in-game Friends List showed `"Sent you a game invite!"` / `"Deny Request"` with **no `"Join Game"` button**, even though `inviteToSession` (`svc=21, task=8`) -> `pt=6` (`bdSessionInvite`) pushed successfully.
- Disassembly of `TFOC.exe`'s 14 `SteamFriends` (`IAT 0x013619E4`) call sites revealed:
  - `0x009E1E7F`: **`ISteamFriends011::SetRichPresence`** (`slot 36`, `+0x90`) writes key **`"sessionAndPresence"`** (`0x018CF360` -> `0x015E54A4`).
  - `0x00851346`: **`ISteamFriends011::GetFriendRichPresence`** (`slot 38`, `+0x98`) reads key **`"sessionAndPresence"`**, checks `strlen >= 16`, and extracts the 16-hex-char joinable `bdSessionID`.
  - Because `dinput8.dll` previously did not hook slots `36` or `38`, real `steam_api.dll` (AppID `480` + synthetic SteamIDs) returned `""`, hiding the `"Join Game"` button.
- **Fix applied across `dinput8.dll`, `tfoc_steam_relay.exe`, and `tfoc_server.exe`**:
  - `dinput8.dll`: hooks `SetRichPresence` (`slot 36`) and `GetFriendRichPresence` (`slot 38`) for `"sessionAndPresence"`, pushes updates via `POST /rich_presence`, and reads peer `"rp"` from `GET /peers`.
  - `tfoc_steam_relay.exe`: extends `kPktPeerHello` (`0x05`) backward-compatibly (`[0x05][u64 sid][u8 nlen][name][u8 rplen][rp]`), adds `POST /rich_presence` (immediately broadcasts updated `kPktPeerHello`), and includes `"rp"` in `POST /sync_peers`.
  - `tfoc_server.exe`: stores/returns `"rp"` in `PeerEntry`, `POST /sync_peers`, `GET /peers`, and accepts `POST /rich_presence`.

### 7.9 Public PVP Pre-Match `0x07` / `0x08` (`93B`) BestHost Split-Brain Fix (`VERIFIED`, 2026-12-25)
Live dual-PC Public TDM capture (`bulubulu` hosting TDM, `CB-G4YK` hosting Spacewar SDR relay) reproduced a stall at match start while `CB-G4YK`-as-both-host succeeded (`udpTX=4682`, `udpRX=3903`, `58-60ms`, 0% loss).
- **Exact wire sequence (`23:41:01`–`23:41:11`, server clock; `bulubulu` +5.4s)**:
  1. `23:41:01.502`: `bulubulu` sends `0x0E 00 00 05 E5 00 00 00 0A 01` (10s countdown, public flag `0x01`) + `0x04` (2 players).
  2. `23:41:03.467`: `bulubulu` sends `0x0E ... 09 01` (9s countdown).
  3. `23:41:03.577` (+2.075s): `bulubulu` broadcasts 1-byte **`0x07`** on `ch=0`.
  4. `23:41:03.721`: `CB-G4YK` reacts by creating a new session (`1425426`), broadcasting `0x04 00 00 00 00` (5B), registering both players, and sending 3x `0x08` (`93B`: `[0x08][37B ca][16B key][8B sid LE][8B owner LE][8B 0][7D 00 00 0C 03 ...]`).
  5. `23:41:03.906`: `bulubulu` deletes `1425423` without calling `registerKey(12c01500)` or `NATTrav`/`DTLS`.
  6. ~6.5s later (`bulubulu` `23:41:15.836`): `bdSocketRouter::getStatus: Address handle unresolved. Socket lost. loopback` -> `Removing lost addr handle for 127.200.0.1:7777` -> creates solo `1425427`, sends `0x08` (`93B`) back -> `CB-G4YK` unsubscribes `ch=0` x3 and hits `not resolved` (`23:41:13.768`). Both peers end stranded in separate 1-player rooms.
- **Disassembly proof (`TFOC.exe`)**:
  - `0x00C93BB0` (vtable `0x016BA13C`, same class vtable start `0x016BA0A0`) checks `0x00B33250` (`0x00B332A7: test dword ptr [esi+0x80], 0x2000` — **the ONLY test of `0x2000` on `+0x80` in the entire executable**; `+0x80` inner = `+0x90` `TnOnlineGameSettingsBase` bool bitfield).
  - If true during public countdown, `0x00C93CD6` calls `SetTimer([esi+0x430], false, OnTimerExpiredBroadcastMigrateToBestHost)` (`FName` at `0x019CCA64`).
  - `0x00972F40` (vtable `0x016BA0E4`, `OnTimerExpiredBroadcastMigrateToBestHost`) calls `0x00CC8570` (`[ecx+0x1C4]`) -> `vtbl[+0x58]`, broadcasting `0x07`.
  - Verified sibling migration bits in `0x008875E7` / `0x008875FB`: `0x4000` = lobby disconnect migration (`al == 0`), `0x8000` = in-game disconnect migration (`al == 1`).
  - Escalation (`session_type=5`, last byte `0x00`) never has `0x2000` set, explaining why Escalation never triggered `0x07`.
- **Dual fix (verified in `tfoc_server.exe --self-test` + live user confirmation `2026-12-25`)**:
  1. **`TFOCFix.asi` (`DisableLobbyBestHost=1`, default ON)**: removes `0x2000` from `kMaskGSLobbyFlags` (`0x0002E000 -> 0x0002C000`, keeping `0x4000`/`0x8000`/`0x20000` intact) and clears `kMaskAllowLobbyBestHost` (`0x00002000`) on all `TnOnlineGameSettings*` / `Default__TnOnlineGameSettings*` objects (logs `[LOBBY_FIX] Cleared bAllowLobbyBestHost` and `bestHostOff=%d(tot=%d)`).
  2. **`tfoc_server.exe` (`LobbyHub::should_suppress_lobby_push_if_sdr`)**: drops `ch=0` 1-byte `0x07` in both `broadcast_channel()` and `send_to_user()` when `mode == "steam_relay"`, protecting rooms even if an unpatched client sends `0x07`.
  3. **Cross-region discovery**: `tfoc_steam_relay.exe` sets `k_ELobbyDistanceFilterWorldwide` for worldwide lobby discovery.
