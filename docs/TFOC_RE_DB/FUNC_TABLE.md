# TFOC Function, VTable & RPC Reference Table

All VAs assume `ImageBase = 0x00400000` (non-ASLR, SHA1 `8EEA849008624D203578A089240A71C6A903D322`). Machine-readable version: [func_table.json](func_table.json).

## 1. Core Globals & VTables (`VERIFIED`)

| Symbol | VA | Type / Notes | Evidence |
| --- | --- | --- | --- |
| `GNames` | `0x019B1D20` | `TArray<FNameEntry*>` (1-byte packed entries; ASCII at `+0x08`) | `tfoc_engine.cpp`, live dumps |
| `GObjects` | `0x019B1D5C` | `TArray<UObject*>` (~70,016 entries; 1-based in `UObject::Outer`) | `dump_ue3_mega.py`, `0x005233A5` |
| `GEngine` | `0x019D1FDC` | `UGameEngine**` (live ptr example `0x1A3A3100`, vtable `0x017532A8`) | `tfoc_fix_asi/main.cpp`, `live_engine_snapshot.json` |
| `GUseFixedTimeStep` | `0x01912058` | `uint32_t` (`1` forced by `FPS=` CLI arg!) | `final_static_extraction.json` (`0x00BB64F3`) |
| `GFixedDeltaTime` | `0x018CF720` | `double` (`1.0 / fps` forced by `FPS=` CLI arg!) | `final_static_extraction.json` (`0x00BB64FD`) |
| `K_MaxTickRateConst` | `0x01511ED0` | `float` (`60.0f`); **17 `.text` refs** | `final_static_extraction.json` |
| `K_ZeroFloatConst` | `0x01630554` | `float` (`0.0f`) | `final_static_extraction.json` (`0x00BB64D4`, `0x00CD7DC6`) |
| `K_DefaultBdKey24` | `0x01810270` | 24B key `DE AD BE EF` x4 + 8x `0x00` | `tfoc_server/main.cpp` |
| `UClass::vtable` | `0x01723070` | Class object vtable | `dump_ue3_mega.py` |
| `UGameEngine::vtable` | `0x017532A8` | `+0x148` (`0x017533F0`) = `GetMaxTickRate` | `tfoc_fix_asi/main.cpp`, `live_engine_snapshot.json` |
| `UProperty` vtables | `0x01721618`..`0x017258A0` | `Str=0x1721618`, `Array=0x17217E8`, `Function=0x1722658`, `Int=0x1723EE0`, `Float=0x17240B0`, `Name=0x1724280`, `Object=0x1724A20`, `Byte=0x1724BF0`, `Bool=0x1724DC0`, `Struct=0x17256D0`, `Delegate=0x17258A0` | `dump_ue3_mega.py` |

## 2. Engine, Frame Timing, Affinity & Input Functions (`VERIFIED`)

| Name | VA | Signature / Behavior | Status / Hook |
| --- | --- | --- | --- |
| `UGameEngine::GetMaxTickRate` | `0x00C45B50` | `float __thiscall (void*, float, int)`; `fld [0x01511ED0]; ret 8` (returns `60.0f`). Vtable slot `0x017533F0` (`+0x148`). | `VERIFIED` — hooked by `TFOCFix.asi` |
| `FPS_CLI_Parser` | `0x00BB64AD..0x00BB6515` | Parses `FPS=`: if `> 0`, writes `int` to `[GEngine+0x590]`, sets `GUseFixedTimeStep=1`, `GFixedDeltaTime=1.0/fps`; else writes `30` (`0x1E`) to `[GEngine+0x590]`. | `VERIFIED` — explains slow-mo & `30` reset |
| `GetUObjectOuterHelper` | `0x00523379..0x005233A5` | Unpacks `Outer` from `obj+0x20` (`>>36 & 0x3FFFF`), indexes `GObjects[idx - 1]`. | `VERIFIED` |
| `UPlayerInput::InputKey` | `0x00677CC0` | Vtable `+0x14C`. Checks key globals `0x019FA9E8..0x019FA9FC`, toggles `bUsingGamepad` (`PI+0xC4` bit 0), checks `0x019FAA2C..0x019FAA44+`. | `VERIFIED` |
| `UPlayerInput::UpdateAxisValue` | `0x00CD7DC0` | Vtable `+0x168`. Checks axis delta != `0.0f`, compares key at `PI+0xC8` vs `0x019FAA2C..0x019FAA5C` to set/clear `bUsingGamepad`. | `VERIFIED` |
| `CheckPhysicalCoresCPUID` | `0x00D36770..0x00D36860` | Calls `GetProcessAffinityMask`, loops per bit calling `SetProcessAffinityMask` (`0x00D367C0`) + `CPUID`, then **restores original mask** (`0x00D36836`). Not a core-clamp bug. | `VERIFIED` |
| `FRunnableThreadWin_Create` | `0x009A0B20..0x009A0B58` | Calls `CreateThread` (entry `0x007AE580`), calls `SetThreadAffinityMask` (`0x009A0B52`) only if caller mask != 0. | `VERIFIED` |
| `WinMain_PeekMessageCaller` | `TFOC.exe+0x35E5BA` (`0x0075E5BA`) | Game-thread `PeekMessageW` call site logged by Gyro4All. | `VERIFIED` |
| `winmm::timeBeginPeriod` call | `0x00642CA8` | Timer resolution setup (`timeBeginPeriod(1)`). | `VERIFIED` (call site) |
| `winmm::timeGetTime` call | `0x01077392` | Millisecond timer reference. | `VERIFIED` (call site) |
| `OptionRequirementTest` | `0x00B2AEB0` | Native UE3 delegate thunk invoking customization option requirement test (`this+0x3C/0x44/0x48`). | `VERIFIED` |
| `StatComparator` | `0x00C88340` | Native UE3 delegate thunk comparing stats (`this+0x4C/0x54/0x58`). | `VERIFIED` |
| `GetMaxPartySize` | `0x005D5AA0` | Single caller `0x005D0555` (`"Party Too Large"` check). Prologue `8B 41 6C 85 C0 7F 20`; reads `[settings+0x6C]`, else `[settings+0x68] / (([settings+0x10C]&1)?2:1)`, else `0`. | `VERIFIED` — hooked by `TFOCFix.asi` (returns `12` if both `<= 0`) |
| `steam_api!SteamFriends` IAT | `0x013619E4` | `ISteamFriends011`: `+0x00` `GetPersonaName`, `+0x0C` `GetFriendCount`, `+0x10` `GetFriendByIndex`, `+0x18` `GetFriendPersonaState`, `+0x1C` `GetFriendPersonaName`, `+0x28` `HasFriend`. | `VERIFIED` — IAT-wrapped by `dinput8.dll` |
| `steam_api!SteamUser` IAT | IAT import | `ISteamUser016`: `+0x08` `GetSteamID(sret)`. | `VERIFIED` — IAT-wrapped by `dinput8.dll` |

### All 17 `.text` References to `0x01511ED0` (`60.0f`) (`VERIFIED`)
`0x00465997`, `0x0052F38F`, `0x0052F3CB`, `0x0052F4A3`, `0x0075F0D7`, `0x0075F0EA`, `0x008561CC`, `0x00856208`, `0x008562E2`, `0x008563CE`, `0x0099DD15`, `0x0099DD28`, `0x0099DD8A`, `0x0099DE27`, `0x00BB97A7`, `0x00C33B20`, `0x00C45B52` (`GetMaxTickRate`). Most are shared float-pool constants — do NOT patch `0x01511ED0` globally!

## 3. Demonware Core, Auth, Transport & Discovery (`VERIFIED`)

| Symbol / Area | VA / Range | Notes |
| --- | --- | --- |
| `bdLog` | `0x00F34B00` | `__cdecl (int, const char* chan, ..., const char* func, uint, const char* fmt, ...)`; hooked by `dinput8.dll` when `EnableBdLog=1`. |
| `bdInitTask` | `0x00F2C000` | `void __cdecl (bdTaskByteBuffer** buf, uint32_t service_id, uint32_t task_id)`; calls `0x00F1B630(1, &svc)` and `0x00F1BE50(task_id)`. |
| `bdTaskByteBuffer::ctor` | `0x00F2DAD0` | Allocates/initializes RPC request buffer. |
| `bdLobbyService::sendTask` | `0x00F2CFC0` | Dispatches encrypted LSG task buffer, returns error code (0 = OK). |
| `bdByteBuffer::writeType` | `0x00F1B630` | Writes type tag (e.g., `0x40` = end/separator, `0x01` = bool/u8 tag). |
| `bdByteBuffer::writeU8` | `0x00F1BE50` | Writes uint8 (type-checked). |
| `bdByteBuffer::writeU16` | `0x00F1B8A0` | Writes uint16 (type-checked). |
| `bdByteBuffer::writeU32/Bool` | `0x00F1BE10` | Writes uint32 / bool (type-checked). |
| `bdByteBuffer::writeU64` | `0x00F1B9C0` | Writes uint64 `(lo, hi)` (type-checked). |
| `bdByteBuffer::writeString` | `0x00F1BEE0` | Writes NUL-terminated string with maxLen (e.g., `0x80`). |
| `bdByteBuffer::writeBlob` | `0x00F1BFB0` | Writes length-prefixed binary blob. |
| `bdTaskResult::setBuffer` | `0x00F21400` | Binds response buffer (`bdStorage::getPublisherFile`). |
| `bdAuthTicket::decrypt` | `0x00F2DCD0` | Ticket decryption routine used in auth flow. |
| `bdAuth handlers` | `0x00F25A19..0x00F27141` | Auth protocol packet handlers (`0x00`, `0x0A`, `0x10`, `0x14`, `0x1C`). |
| `bdNATTravClient` | `0x00F3EDAF..0x00F416FD` | NAT traversal client (`init`, `connect`, `pump`, `receiveFrom`, `cancelConnect`, `quit`). `sendStage1` (`0x00F3EBE0`) sends 29B `0x0A` (`[u8 type][u16 ver=2][10B HMAC-SHA1(id4\|\|addr1\|\|addr2)][u32 id4][6B addr1][6B addr2]`) expecting `0x0C` (`type` excluded from HMAC); `sendKeepAlive` (`0x00F3F080`) sends one-way `0x0E`. |
| `bdIPDiscovery` | `0x00F45E40` | UDP `0x1E` v2 -> reply `0x1F` v2 + `bdAddr`. |
| `bdNATTypeDiscovery` | `0x00F45FA0`, `0x00F45FC0` | UDP `0x14` v2 `flag` -> reply `0x15` v2 + 2x `bdAddr` (alt port `3076` -> `BD_NAT_OPEN`). |
| `bdQoSProbe::handleRequest` | `0x00F3AD44+` (log xref `0x00F3AD64`) | QoS request handler (str `0x01814EC0`). |
| `bdQoSProbe::handleReply` | `0x00F3C47E+` (log xref `0x00F3C49E`) | QoS reply handler (str `0x01815188`). |
| `bdQoSProbe::acceptPacket` | `0x00F3C7E5+` (log xref `0x00F3C805`) | Handles UDP `0x28` (17B: `[u8][u64 ts][u32 id][u32 probes]`) -> `0x29` (18B: `[u8][u32 id][u64 ts][u8 enabled=1][u32 data_len=0]`, `0x00F45720`/`0x00F458F0`/`0x00F45C90`). Answered in `tfoc_server.exe`. |
| `bdQoSReplyPacket::setData` | `0x00F45B1D+` (log xref `0x00F45B3D`) | QoS reply payload setter (str `0x01817230`). |

## 4. Complete Demonware LSG RPC Table (`initTask` Call Sites, `VERIFIED`)

| `service_id` | `task_id` | RPC Name | `call 0x00F2C000` VA | Status / Notes |
| --- | --- | --- | --- | --- |
| `4` | `1` | `bdStats::writeStats` | `0x00F234F3` | `VERIFIED` (69B seen in `tfoc_server.log`; dropped) |
| `4` | `TODO` | `bdStats::readStatsByRank` | `0x00F23611` | `VERIFIED` svc |
| `4` | `TODO` | `bdStats::readStatsByPivot` | `0x00F23781` | `VERIFIED` svc |
| `4` | `TODO` | `bdStats::readStatsByEntityID` | `0x00F238FC` | `VERIFIED` svc |
| `6` | `TODO` | `bdMessaging::getNotifications` | `0x00F24E31` | `VERIFIED` svc |
| `7` | N/A | LSG Auth handshake | (plain header `0x00 0x07`) | `VERIFIED` (handled in `tfoc_server.exe`) |
| `9` | `TODO` | `bdFriends::proposeFriendship` | `0x00F27A1A` | `VERIFIED` svc |
| `9` | `TODO` | `bdFriends::proposeFriendships` | `0x00F27BB2` | `VERIFIED` svc |
| `9` | `TODO` | `bdFriends::getIncomingProposals` | `0x00F27D6C` | `VERIFIED` svc |
| `9` | `TODO` | `bdFriends::acceptProposal` | `0x00F27EDE` | `VERIFIED` svc |
| `9` | `TODO` | `bdFriends::rejectProposal` | `0x00F2802E` | `VERIFIED` svc |
| `9` | `TODO` | `bdFriends::removeFriend` | `0x00F2817E` | `VERIFIED` svc |
| `9` | `TODO` | `bdFriends::removeAllFriends` | `0x00F282CE` | `VERIFIED` svc |
| `9` | `14` | `bdFriends::getIncomingProposals` | `0x00F27D5D` | `VERIFIED` (handled in `tfoc_server.exe`; `bdFriendProposal @ 0x00F27610`) |
| `10` | `1` | `bdStorage::uploadFile` | `0x00F23AC1` | `VERIFIED` (6,189B `"CustomChar"` uploaded; dropped!) |
| `10` | `TODO` | `bdStorage::removeFile` | `0x00F23CAF` | `VERIFIED` svc |
| `10` | `3` | `bdStorage::getFile` | `0x00F23E52` | `VERIFIED` |
| `10` | `TODO` | `bdStorage::listFilesByOwner` | `0x00F23FEE` | `VERIFIED` svc |
| `10` | `7` | `bdStorage::getPublisherFile` | `0x00F241D2` | `VERIFIED` (7 INIs requested at login; dropped!) |
| `11` | `1` | `bdMessaging::createChatChannel` / `subscribeToChannel` | `0x00F24FAE` / `0x00F250CE` | `VERIFIED` (subscribes `conn_id` to `ch_id`; `ch=0` auto-joined on LSG auth) |
| `11` | `2` | `bdMessaging::unsubscribeFromChannel` | `0x00F25214` | `VERIFIED` (removes `ch_id` from `LobbyHub` subscription) |
| `11` | `4` | `bdMessaging::sendToChannel` | `0x00F252E0` / `0x00F25360` | `VERIFIED` (broadcasts `msg_type=2, push_type=7` via `LobbyHub`; rewrites 43B `commonAddr` in `steam_relay`) |
| `11` | `5` | `bdMessaging::sendToUser` | `0x00F254CA` | `VERIFIED` (delivers targeted `u64 ch_id, u64 target_uid, blob` via `pt=7`; carries 215B `0x02` `Game` join-init + 37B `bdCommonAddr`, rewritten to `127.200.0.1:7777` in `steam_relay`) |
| N/A | N/A | `bdLobbyService::handlePushMessage` | `0x00F1FF20..0x00F20B64` | `VERIFIED` (`pt=6` `bdSessionInvite` `0x00F2D8D0` -> `vtbl[+0x1C]`; `pt=7,8` -> `vtbl[+0x14]` `0x00910BE0`; `pt=14` -> `vtbl[+0x0C]` `0x004BEA00`) |
| `11` | `7` | `bdMessaging::getNotifications` | `0x00F24F9F` | `VERIFIED` (handled in `tfoc_server.exe`; `bdNotification @ 0x00F27720`) |
| `12` | `6` | `bdTitleUtilities::getServerTime` | `0x00F22E7E` | `VERIFIED` (implemented in `tfoc_server.exe`) |
| `15` | `1` | `bdKeyArchive::write` | `0x00F248F6` | `VERIFIED` (8,285B written repeatedly; dropped!) |
| `15` | `2` | `bdKeyArchive::read` | `0x00F24ACC` | `VERIFIED` (2,389B request at login; returns 0 results!) |
| `21` | `1` | `bdMatchMaking::createSession` | `0x00F21FF4` | `VERIFIED` (parses 37B `commonAddr` + 7 `TnMatchMakingInfo` fields + trailing `[u64 0][u32 playlist_id][u32 is_open]`) |
| `21` | `3` | `bdMatchMaking::deleteSession` | `0x00F2211E` | `VERIFIED` (handled in `tfoc_server.exe`) |
| `21` | `4` | `bdMatchMaking::findSessionFromID` | `0x00F2223E` | `VERIFIED` (base 5 fields `0x00F24690` + 7 `TnMatchMakingInfo` ext fields `0x008E77D0`) |
| `21` | `5` | `bdMatchMaking::findSessions` | `0x00F22370` | `VERIFIED` (filters self/`Party`/`q_type`/`q_playlist`, returns full `TnMatchMakingInfo` `0x008E77D0` with `127.200.0.1:7777`) |
| N/A | N/A | `bdNATTravClient::receiveFrom` (`case 0x0C` / `0x0B`) | `0x00F40120` (`0x00F402E7` / `0x00F401A6`) | `VERIFIED` (`case 0x0C` passes UDP `from`, NOT `addr2`, to `onStage1Success 0x00F466C0`; fixed via `tfoc_steam_relay /nattrav_reply` emitting `0x0C` from `27700`) |
| N/A | N/A | `bdSocketRouter::processPacket` / `bdDTLSInit` | `0x00F379B0` / `0x00F453B0` (`0x00F45570`) | `VERIFIED` (jump table `0x00F38228` types `1..6`; `0x01 0x02` 16B packet carrying `session_id` is `bdDTLSInit`) |
| `21` | `6` | `bdMatchMaking::registerPlayer` / `updateSession` | (logged `task=6`) | `VERIFIED` (called for self AND joining peers; `tfoc_server.exe` uses `compare_exchange_strong(0, owner_id)` so joiners never overwrite host ID) |
| `21` | `7` | `bdMatchMaking::unregisterPlayer` | (logged `task=7`) | `VERIFIED` (removes player registration from session on timeout/leave) |
| `21` | `8` | `bdMatchMaking::inviteToSession` | `0x180F6CC` | `VERIFIED` (parses `sid`, `msg_bytes`, `target_uid`) |
| `21` | `9` | `bdMatchMaking::submitPerformance` | `0x00F22660` | `VERIFIED` (handled in `tfoc_server.exe`) |
| `21` | `TODO` | `bdMatchMaking::startNotifyTask` | `0x00F22A0E` | `VERIFIED` svc |
| `23` | `1` | `bdCounter::incrementCounters` | `0x00F21C77` | `VERIFIED` |
| `23` | `2` | `bdCounter::getCounterTotals` | `0x00F21D9C` | `VERIFIED` (877B logged; dropped!) |
| `28` | `1` | `bdGroup::setGroups` | `0x00F22F9E` | `VERIFIED` (logged with group IDs; dropped!) |

## Lobby Countdown & BestHost Migration VAs (`VERIFIED`, 2026-12-25)

| Symbol / Role | VA / vtable | Evidence & Notes |
| --- | --- | --- |
| `OnTimerExpiredBroadcastMigrateToBestHost` (handler) | `0x00972F40` (vtable `0x016BA0E4`, start `0x016BA0A0`) | Clears timer (`0x00B755F0`), calls `0x00CC8570` (`[ecx+0x1C4]`) -> `vtbl[+0x58]` emitting `ch=0` 1B `0x07`. `FName` ptr `0x019CCA64`. |
| Lobby countdown tick / BestHost timer arm | `0x00C93BB0` (`0x00C93CD6`, vtable `0x016BA13C`) | Calls `0x00B33250`, then `SetTimer([esi+0x430], false, OnTimerExpiredBroadcastMigrateToBestHost)`. |
| `bAllowLobbyBestHost` check | `0x00B33250` (`0x00B332A7`) | Sole `test [reg+0x80], 0x2000` in `TFOC.exe` (`+0x80` inner = `TnOnlineGameSettingsBase +0x90`). |
| `bAllowLobbyHostMigration` / `bAllowInGameHostMigration` checks | `0x008875E7` (`0x4000`) / `0x008875FB` (`0x8000`) | Gates genuine disconnect host migration (`al==0` lobby, `al==1` in-game); preserved by `TFOCFix.asi`. |
| `pt=7` channel push handler -> UnrealScript queue | `0x009739E0` (vtable `0x017B0B54`) -> `0x00910BE0` | Dispatches received `ch=0` binary messages (`0x01..0x16`) via `0x006E66D0` -> `0x0088B6C0`. |
| `bdSocketRouter::getStatus` / `UTDwNetDriver::checkConnections` | `0x00F376D8` / `0x0092EE21` | Logs `"Address handle unresolved. Socket lost."` and `"Removing lost addr handle for %s"`. |
