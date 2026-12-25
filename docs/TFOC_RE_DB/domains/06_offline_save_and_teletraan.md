# Domain 06 — Personal Offline Save & `"Communicating with Teletraan 1..."` Latency

Status: `VERIFIED` & **IMPLEMENTED** (`2026-12-24`): `LocalSaveVault` + `UpstreamRelay` joiner isolation + fast UI timers (`fastUI=3`). Automated round-trip & dual-server isolation suite passed (`keyarchive.bin`, `storage\CustomChar` 6,153B `dw_blob`, `counters.tsv`, `stats.bin`, `getPublisherFile`, `UpstreamRelay`). Live `TFOC.exe` smoke test passed.

## 1. Exact UI Prompt & Save Filenames (`VERIFIED`)

- `Coalesced.int` -> `UIText.int`:
  - `[MessagePrompts] WaitingForAsyncTitle=Communicating`
  - `[MessagePrompts] WaitingForAsyncMessage=Communicating with Teletraan 1...`
  - `[MessagePrompts] RestoreCorruptCustomTransformers=...` (triggered if `CustomChar` fails load/restore)
  - `[MessagePrompts] NotConnectedToDemonware=...`
- Save identifiers:
  - `OnlineSubsystemDemonware.ProfileDataFilename (+0x22C)` = **`"transprofile"`**
  - `TnProfileSettings.CharacterCustomizationFilename (+0xA4)` = **`"CustomChar"`**
  - `TransGame.int`: `[TnPlayerFileHandler] FileDescriptions[0]=(GameName="TRANSFORMERS: Fall of Cybertron", Subtitle="Custom Characters", Detail="")`

## 2. Hard-Coded UI / Connection Wait Timers (`VERIFIED`)

| Class / Config | Field / Offset | Default | Role |
| --- | --- | --- | --- |
| `TnLoadProfileStatusMessageBox` | `MinDuration (+0x11C)` | **`1.0` s** | Forced minimum spinner display time even when local server answers in `<1 ms`! |
| `DemonwareLobbyService` | `DelayForNextLogin (+0x88)` | **`1.0` s** | Artificial delay before login retry |
| `DemonwareLobbyService` | `CheckConnectionStatusTimeout (+0xA0)` | **`8.0` s** | Timeout waiting for connection status check |
| `DemonwareLobbyService` | `MaxReconnectInterval (+0x94)` | **`30.0` s** | Max backoff if LSG task stalls |
| `TnOnlineStatusMessageBox` | `SecondaryLoginTimeout` | **`30.0` s** | Secondary login timeout (`PC-TransEngine.ini`) |
| `TnFrontEndGame` | `InviteLoginTimeout` | **`15.0` s** | Invite login wait (`PC-TransGame.ini`) |
| `OnlineSubsystemDemonware` | `ConnectionPresenceTimeInterval (+0x308)` | `1.0` s | Presence heartbeat interval |
| `ReservationBeacon` | `ReservationRequestTimeoutRange` / Heartbeats | `15–20` s / `10` s (`50` s traveling) | Match reservation waits |

## 3. Exact `tfoc_server.log` Evidence: Why Saves Are Lost & Screens Stall (`VERIFIED`)

`tfoc_server_state.tsv` is **0 bytes**. In `tfoc_server\main.cpp` lines 836–847, ONLY `svc=12 task=6` (`getServerTime`) and `svc=21 task=1/3/4/5/8` (`bdMatchMaking`) are implemented. **Everything else hits the fallback:**
```cpp
log_msg("LOBBY", "service=%u task=%u -> OK (0 results)");
```

Exact sequence captured in `Transformers - Fall of Cybertron\tfoc_server.log` (397 lines):

| Timestamp | `svc` / `task` | Payload / Size | Meaning | Current Result |
| --- | --- | --- | --- | --- |
| `00:21:09.019..097` | Auth `0x14`, `0x00`, `0x0A`, LSG `0x00 0x07` | `user=Autobot`, `id=76561198001383206` | Full auth + LSG session (`0x00` uses `Tiger192("")`) | OK |
| `00:21:09.105` | `svc=9 task=14` | `16 B` dec | `bdFriends` query (`task=14` unmapped — `TODO`) | Dropped (`0 results`) |
| `00:21:09.105` | **`svc=15 task=2`** | **`2,389 B` enc** | **`bdKeyArchive::read`** — requests ALL profile/XP/unlock/challenge keys! | **Dropped (`0 results`)!** |
| `00:21:09.105..107` | **`svc=10 task=7`** (x7!) | `29–37 B` enc each | **`bdStorage::getPublisherFile`** for: `TransGame.INT`, `TransWeapons.ini`, `TransCustomization.ini`, `TransLevels.ini`, `PC-TransGame.ini`, `PC-TransEngine.ini`, `TransPlaylists.ini` | **Dropped (`0 results`)!** |
| `00:21:09.109` | `svc=28 task=1` | `37 B` enc | `bdGroup::setGroups` (`groups: 2, 1, 10`; later `0x643, 0x640, 0x7D7`) | Dropped (`0 results`) |
| `00:21:09.120..121` | **`svc=15 task=1`** (x2, then x4 more!) | **`8,285 B` enc each** | **`bdKeyArchive::write`** — full MP profile/XP/loadout/stats archive! Repeated at `00:21:25`, `00:25:23`, `00:26:17`, `00:29:43`. | **Dropped!** |
| `00:21:09.121` | `svc=23 task=2` | `877 B` enc | `bdCounter::getCounterTotals` | Dropped (`0 results`) |
| `00:21:25..23:40` | UDP `3074` `0x0E` | `29 B` x4 every `15.0s` | Unknown UDP keepalive/commonAddr ping (NOT `bdQoSProbe` `0x28/0x29`) | Ignored |
| `00:25:23.558` | **`svc=10 task=1`** (also `00:26:17`, `00:29:43`) | **`6,189 B` enc** | **`bdStorage::uploadFile` `"CustomChar\0"`** + serialized UE3 `"Characters"` `"ArrayProperty"`! | **Dropped!** |
| `00:25:23.559` | **`svc=4 task=1`** (also `00:26:17`, `00:29:43`) | `69 B` enc | **`bdStats::writeStats`** | **Dropped!** |
| `00:21:35..26:57` | `svc=11 task=2/4/7` | `13–77 B` enc | `bdMessaging` channels/presence (`task=4` includes `commonAddr`!) | Dropped (`0 results`) |
| `00:21:35..29:43` | `svc=21 task=1/3/5/6/9` | `29–157 B` enc | `bdMatchMaking` (`task=6/9` unmapped in handler) | `1/3/4/5/8` OK; `6/9` empty OK |

**Why `"Communicating with Teletraan 1..."` lingers**:
1. Entering MP / customization / lobby triggers sequential RPC chains (`bdKeyArchive::read` -> 7x `getPublisherFile` -> `setGroups` -> `getCounterTotals` -> `bdMessaging` -> repeated 8 KB `bdKeyArchive::write` + 6 KB `CustomChar` uploads).
2. Because `getPublisherFile` and `bdKeyArchive::read` return empty `0 results` instead of valid cached/typed replies, the client retries writes (`svc=15 task=1` fired **twice** at login + every menu exit) and hits timeout/fallback paths (`CheckConnectionStatusTimeout=8s`, `SecondaryLoginTimeout=30s`).
3. `TnLoadProfileStatusMessageBox.MinDuration (+0x11C) = 1.0s` enforces a minimum artificial spinner hold on every profile load.

## 4. Wire-Level Request Formats (Verified from `dumpbin` + `tfoc_server.log`)

- **`bdStorage::uploadFile` (`svc=10, task=1`, `0x00F23AC1`)**:
  - `string filename` (tag `0x10`, max `0x80`, e.g., `"CustomChar\0"`), `bool isPrivate` (tag `0x01`), `blob data` (tag `0x13`), optional `u64` (`0x09`/`0x0A`).
- **`bdStorage::getFile` (`svc=10, task=3`, `0x00F23E52`)**:
  - `string filename`, `u64 ownerId`.
- **`bdStorage::getPublisherFile` (`svc=10, task=7`, `0x00F241D2`)**:
  - `string filename`.
- **`bdKeyArchive::write` (`svc=15, task=1`, `0x00F248F6`)**:
  - `u64 entityId` (tag `0x0A`), `bool` (tag `0x01`), repeated `{ u8/u16 keyType/flags, u16 keyId, u64 value }` (seen in log hex: `0A 99 5D 2A 42 69 BA 0D 11 01 00 06 03 14 09 02 00...` — check `BdReader` byte order and exact `0x03`/`0x06`/`0x09` tag meanings before serializing reply!).
- **`bdKeyArchive::read` (`svc=15, task=2`, `0x00F24ACC`)**:
  - `u64 entityId` (tag `0x0A`), `u8/u32` category, `u8/u32` flags, list of `u16 keyId` (`06 00 01 06 01 01 06 02 01 ...`).
- **`bdStats::writeStats` (`svc=4, task=1`, `0x00F234F3`)**:
  - `u32 leaderboardId` (`0xD0` = 208 in log!), `u64 entityId`, `bool`, columns (`u64`, `u32`s).
- **`bdCounter::getCounterTotals` (`svc=23, task=2`, `0x00F21D9C`)**:
  - Pairs of `u32` counter IDs (`1, 1001, 2, 1002, 3, 1003, ...`).

## 6. Implemented Architecture (`VERIFIED`, `2026-12-24`)

### A. Verified Wire Details (Corrections vs. Early Hypotheses)
- **`bdByteBuffer` Blob (`0x00F1BFB0` / `0x00F1BCD0`)**: `tag 0x13` + **`write_u32(len)` WITH `tag 0x08`** + raw bytes (`write_dw_blob`/`read_dw_blob` in `common\bd_buffer.hpp`). Confirmed against live `CustomChar` upload (`13 08 09 18 00 00` = `6153` B).
- **`bdByteBuffer` Int64**: `tag 0x09` (`0x00F1B960` / `0x00F1BB60`).
- **HMAC-SHA1 Padding**: `TFOC.exe` & `handle_lobby_client` compute HMAC-SHA1 over the **8-byte zero-padded** 3DES plaintext buffer (`raw.size() - 10`). Fixed in `UpstreamRelay::forward_rpc` (verified by dual-server test).
- **`bdKeyValuePair::deserialize` (`0x00F21EC0`)**: `u16 keyId (0x06)` + `i64 value (0x09)`.
- **`bdFileData::deserialize` (`0x00F24300`)**: `dw_blob`.
- **`bdFileInfo::deserialize` (`0x00F27420`)**: `u32 size`, `u64 fileID`, `u32 ctime`, `u32 mtime`, `bool priv`, `u64 ownerID`, `string name`.
- **`bdCounterValue::deserialize` (`0x00F21330`)**: `u32 counterId (0x08)` + `i64 value (0x09)`.

### B. Local-First Personal Save Vault + Upstream Relay (Joiner Collision Prevention)
- **`dinput8.dll` (`hook_connect`)**: When `[Save] LocalSaveEnabled=1` and local `tfoc_server.exe` listens on `127.0.0.1:AuthPort/LobbyPort`, `TFOC.exe` always connects AUTH/LOBBY to loopback (`local-first`), even when joining a remote LAN or Steam Relay room.
- **`tfoc_server.exe` (`LocalSaveVault`)**: Atomically persists per-profile saves under `<game_root>\Save\TFOC_Online\<profile>\` (`keyarchive.bin` `TFKA`, `counters.tsv`, `stats.bin` `TFST`, `storage\<name>`). `getPublisherFile` serves `<game_root>\publisher_cache\<name>` if present, else instant `OK(0)`.
- **`tfoc_server.exe` (`UpstreamRelay`)**: When `Mode=steam_relay` & relay `role=="joined"`, or `Mode=lan` & `LanHostIP` is remote, forwards decrypted `svc=21` (`bdMatchMaking`) and `svc=11` (`bdMessaging2`) upstream to the host (`0x10` AnonymousForMmp + `svc=7` LSG, monotonic `tx_id` rewrite, 1.2 s timeout). Personal save RPCs (`svc=15,10,23,4`) never leave the local machine.
- **Host Auth Isolation**: Remote peers connecting directly to a host's `tfoc_server.exe` are assigned `"Peer_" + sanitize_id(peer_ip)` so they cannot overwrite the host's personal profile.
- **Control API**: `GET /status` reports `local_save` & `upstream_relay`; `GET /save/status` reports active profile counts & stored files.

### C. Fast Teletraan UI Timers & `bdSessionID` Fix (`TFOCFix.asi` + `tfoc_server.exe`, `2026-12-24`)
- **Critical `bdMatchMaking` root cause (`0x00F231D0` `bdSessionID::deserialize` & `0x00F24690` `bdMatchMakingInfo::deserialize`)**: `bdSessionID` MUST be serialized as `dw_blob` (`tag 0x13 + tag 0x08 + len=8 + 8B ID`), NOT `u64 (0x0A)`. And `findSessions`/`findSessionFromID` MUST return `[dw_blob commonAddr(37B)][dw_blob bdSessionID(8B)][u32 curPlayers][u32 maxPlayers][u32 sessionType]` (previously wrong order & wrong types!). Fixed and verified via `scripts/test_dual_lobby.py` (`evidence/verify_dual_lobby.json`), along with explicit `svc=9/14` (`getIncomingProposals`), `svc=11/2,4,7` (`unsubscribeFromChannel`, `sendToChannel`, `getNotifications`), `svc=21/8` (`inviteToSession`), `svc=21/9` (`submitPerformance`), and UDP `0x0E`/`0x28` handling.
- **`TFOCFix.asi` UI timers (`fastUI=5` verified live)**:
  - `TnLoadProfileStatusMessageBox+0x11C` (`MinDuration`): `1.0f -> 0.0f`.
  - `TnOnlineStatusMessageBox+0x138` (`SecondaryLoginTimeout`) & `+0x13C` (`TimeoutTime`): `-> 3.0f`.
  - `DemonwareLobbyService+0x88` (`DelayForNextLogin`): `-> 0.0f`, `+0x94` (`MaxReconnectInterval`): `-> 2.0f`, `+0x9C` (`BandwidthTestingEnabled`): `&= ~1u`, `+0xA0` (`CheckConnectionStatusTimeout`): `-> 2.0f`.
- **`TnLobbyGameBase` 8-Second Async Wait (`VERIFIED` & FIXED `2026-12-24`)**:
  - Real `tfoc_server.log` showed exact `~8s` stalls (`7.87s`, `8.33s`, `7.87s`, `7.77s`) between `bdGroup::setGroups` and `createSession` when entering MP.
  - Root cause (`PC-TransGame.ini` + live RAM probe):
    - `TnLobbyGameBase.MinimumTimeInWaitingForAsyncTasks (+0x444)` = **`8.0f`** (checked by `TnLobbyGameBase.MinimumTimeNotMet`).
    - `TnLobbyGameBase.DelayBeforeShowCancelInGenericMessageBox (+0x434)` = **`10.0f`**.
  - Fix in `tfoc_fix_asi\main.cpp`: sets `+0x444 -> 0.0f` and `+0x434 -> 2.0f` on `Default__TnLobbyGameBase` and live `TnLobbyGameBase` instances (`lobbyWait` counter logged in `TFOCFix.log`). No subclasses of `TnLobbyGameBase` exist in `GObjects`.
