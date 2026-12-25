# Domain 04 — Default Unlock of All Multiplayer Content

Status: `VERIFIED` & **IMPLEMENTED** in `TFOCFix.asi` (`2026-12-24`): `dlcItems=94(tot=94)`, `dlcLevels=4(tot=4)`, `hiddenPlaylists=2(tot=2)`, `devStore=1` verified live in `TFOCFix.log`. All DLC `.xxx` assets confirmed cooked in `TransGame\CookedPC\`.

## 1. DLC-Gated Content Inventory (`VERIFIED`, `evidence/final_static_extraction.json`)

### Steam DLC AppIDs Referenced in `Coalesced.ini`
| Steam AppID | Role | Also In Packs | Customization Sections | Weapon Sections | Map Alt-Char Sections |
| --- | --- | --- | --- | --- | --- |
| `213153` | DLC Pack 1 (`TFOCNADLC0000001` / `TFOCEUDLC0000001`) | — | `35` | `0` | `0` |
| `213154` | DLC Pack 2 (`TFOCNADLC0000002` / `TFOCEUDLC0000002`) | — | `24` | `0` | `0` |
| `213155` | DLC Pack 3 (`TFOCNADLC0000003` / `TFOCEUDLC0000003`) | `213151`, `213152` | `33` | `2` | `4` |
| **Total** | | | **`92`** | **`2`** | **`4`** |

### A. `TransCustomization.ini` (`92` DLC-Locked Sections)
- All `92` sections have `LockedForDLC=true`, `HiddenForDLC=false`.
- Classes affected: Scout (`ArmorSet7/13` + parts), Scientist (`ArmorSet6/11/12/13` + parts), Leader (`ArmorSet5/12/13/14/15` + parts), Soldier (`ArmorSet6/12/14` + parts). Full list in `evidence/final_static_extraction.json` (`trans_customization_dlc_sections`).
- `DLCCategory` hex masks (`15` unique strings, noting a High Moon typo `'0x0002100'` missing one leading zero for 1 item):
  `0x00000042 (7)`, `0x00000044 (7)`, `0x00000048 (7)`, `0x00000050 (7)`, `0x00000060 (7)`, `0x00001100 (7)`, `0x00002100 (5)`, `0x0002100 (1)`, `0x00004100 (6)`, `0x00008100 (6)`, `0x00010100 (8)`, `0x00120000 (6)`, `0x00300000 (6)`, `0x00500000 (6)`, `0x00900000 (6)`.

### B. `TransWeapons.ini` (`2` DLC-Locked Weapons)
1. `ShockwaveGun` (`DLCCategory=0x00000500`, `AppID=213155`, `AlsoInPacks=213151`, `LockedForDLC=true`, `HiddenForDLC=false`)
2. `RetroScopedPistol` (`DLCCategory=0x00000300`, `AppID=213155`, `AlsoInPacks=213151`, `LockedForDLC=true`, `HiddenForDLC=false`)

### C. `TransLevels.ini` (`4` Map Alternate-Character DLC Gates)
1. `L02a_DefendTheArk_BASE_m` (`0x00001100`, `AppID=213155`, `AlsoInPacks=213151`)
2. `L02b_DestroyAllMortars_BASE_m` (`0x00001100`, `AppID=213155`, `AlsoInPacks=213151`)
3. `L04c_FlyingFortress_BASE_m` (`0x0000900`, `AppID=213155`, `AlsoInPacks=213152`) — note 7-hex-digit typo `0x0000900`
4. `L09_FinalFight_BASE_m` (`0x00001100`, `AppID=213155`, `AlsoInPacks=213151`)

### D. DLC Maps (Presence Labels, `TransGame.int` / `DLCMaps__TransGame.int`)
`DWPR_DLCMAP01..21` (`Fortress`, `Havoc`, `Forsaken`, `District`, `Metropolis`, `Pulse`, `Horizon`, `Surge`, `Turmoil`, `Impact`, `Void`, `Pressure`, `Beacon`, `Badlands`, `Desolation`, `Exodus`, `Unobtanium`, `Fusion`, `Sector`, `Fragment`, `Static`).

## 2. Store, Progression & Playlist Gates (`VERIFIED`)

### `TnStoreUnlockHelper.StoreUnlockEntries` (`+0x28`, `num=38, max=38`, live `0x1CC41B80` -> `0x1CC0A400`)
Listed in `PC-TransGame.ini`:
- **28 Weapons & Streaks**: `AssaultRifle`, `HeavyPistol`, `IonBlaster`, `Shotgun`, `BurstRifle`, `SniperRifle`, `Bazooka`, `ChainBeam`, `SawBlade`, `ShockwaveGun`, `RetroBlaster`, `RetroScopedPistol`, `RetroTorqueRifle`, `HomingRocket`, `HeavyMG`, `GrenadeLauncher`, `DrainGun`, `SysCorruptor`, `ClusterCannon`, `AoESlow`, `MinePooperStreak`, `SpawnDrone`, `OrbitalReconStreak`, `RollerSphereGravityAura`, `Barrier`, `FastAbilityCooldownStreak`, `SpawnAmmoCrate`, `HealthRegenStreak`.
- **10 Store Upgrades**: `StoreHealth`, `StoreAmmo`, `StoreAbilitiesCost`, `StoreWeaponsCost`, `DecreaseHealthRegenDelay`, `IncreaseBaseHealth`, `ResourceRefillRate`, `GroundSpeedStore`, `DamageInVehForm`, `DecreaseVehDamage`.

### Profile & KeyArchive Systems
- `TnProfileSettings.EnableDevelopmentStore (+0xC0)` = `false` (INI: `[TransGame.TnProfileSettings] EnableDevelopmentStore=false`).
- `TnCustomCharacterOptions`: `CharacterOptionInfos (+0x28, num=11)`, `StoreOptionTypes (+0x40, num=4)`.
- KeyArchive key sets (live objects in `evidence/live_domain_details.json`):
  `DemonwareKeyArchiveKeySet`, `DemonwareProfileKeySet`, `TnChallengesKeySet`, `TnGameStatsKeySet`, `TnStoreRatingsKeySet`, `TnXpKeySet`.
- `TransChallenges.ini`: **`78`** sections (`XpRewardValues`: 231, `CurrencyRewardValues`: 231). Zero `unlock` lines directly inside INI — unlock progression is enforced by KeyArchive / XP / Challenge completion checks.
- Relevant `GNames` / strings: `IsDLCInstalled`, `IsLockedForDLC`, `IsCharacterDLCAvailable`, `IsAlternateCharacterLockedForDLC`, `AnyWeaponsLockedByDLC`, `OptionIsUnlockedByDefault`, `NonPurchasedItemIsUnlocked`, `DXP_UnlockPrimeMode`, `UnlockPrimeMode`, `UnlockStore`, `ClientUnlockAllAchievements`, `DebugUnlockAllAchievements`, `DebugUnlockAllLevels`, `DebugUnlockCharacter`, `OptionRequirementTest (0x00B2AEB0)`, `StatComparator (0x00C88340)`.

### Hidden MP Playlists (`TransPlaylists.ini`, `VERIFIED`)
| `PlaylistId` | Name | Mode Tag | `VisibleInMenu` |
| --- | --- | --- | --- |
| `1` | `CivilWarPlaylist` | `TDM` | `true` |
| **`2`** | **`DeathmatchPlaylist`** | (DM / FFA) | **`false` (hidden!)** |
| `3` | `ConquestPlaylist` | `DOM` | `true` |
| **`4`** | **`PowerStrugglePlaylist`** | (KOTH) | **`false` (hidden!)** |
| `5` | `CaptureTheFlagPlaylist` | `CTF` | `true` |
| `6` | `HeadHunterPlaylist` | `HH` | `true` |
| `7` | `SurvivalPlaylist` | `SV` (Escalation) | `true` |

## 4. Runtime Unlock Implementation (`VERIFIED`, `2026-12-24`)
Implemented in `tfoc_fix_asi\main.cpp` (gated by `[Unlocks]` in `tfoc_fix.ini`, SHA1-guarded, SEH-protected, runs on `GObjects` growth):
- **`BoolProperty` bitmasks verified from live `UBoolProperty+0x40`**:
  - `TnDataProvider_CharacterOption` (`+0x94`): `0x001 IsUnlockedByDefault`, `0x004 RequiresMaxLevelOrPrime`, `0x008 RequiresPrime`, `0x010 RequiresMaxLevelAndPrime`, `0x020 RequiresAllMaxLevelAndPrime`, `0x040 LockedForDLC`, `0x080 HiddenForDLC`, `0x100 RequiresCampaignComplete`, `0x200 IsAvailableByDefault`.
  - `TnDataProvider_CharacterOption` prices/level: `+0x88 PurchasePriceCp (float)`, `+0x8C PurchasePriceEsc (float)`, `+0xB4 RequiresLevel (int32)`, `+0xB8 RequiresCurrency (int32)`.
  - **All 6 `itbl` (`obj+0x10`) values under `vtable=0x0176EDF8`** (`751` total objects; `0` remaining locked after patch!): `0x0149FC68` (Ability/Weapon, `77`), `0x016A7A10` (ArmorSet, `39`), `0x016D8168` (CharacterOption/Part/ColorSwatch/MeleeAttachment, `487`), `0x0167C140` (WeaponUpgrade, `89`), `0x0160A920` (Skill, `49`), `0x014F5110` (Chassis/CharacterStat, `10`).
  - `TnDataProvider_MapInfo.AlternateCharacterOptionLocked`: `+0xDC`, mask `0x02` (`vtable=0x017B5628`, `+0x10=0x0151C3C0`).
  - `TnDataProvider_OnlinePlaylist.VisibleInMenu`: `+0x80`, mask `0x01` (`vtable=0x0176EDF8`, `+0x10=0x01617A20`).
  - `TnProfileSettings.EnableDevelopmentStore`: `+0xC0`, mask `0x01`.
- **Live smoke-test verification (`TFOCFix.log`, `GObjects=70016`)**:
  - `devStore=1`, `dlcItems=94(tot=94)`, `progItems=271`, `dlcLevels=4(tot=4)`, `hiddenPlaylists=2(tot=2)`, live audit `CHAR_OPTIONS total=751, remaining_locked=0`.
- **Custom Character Slot Level Locks (`VERIFIED` & FIXED `2026-12-24`)**:
  - Screenshot confirmed `Unlocks at Level 5` and `Unlocks at Level 10` under custom loadout slots (`Titan 1` / `SCIENTIST`).
  - Root cause: `[TransGame.TnCharacterCustomizationData] UnlockCharacterSlotLevels` (`TArray<int32>` at **`+0x58`**) initialized to **`[5, 10]`** on both `Default__TnCharacterCustomizationData` and the live instance (`TnLocalPlayer._CustomCharacterData` at **`+0x2CC`**).
  - Fix in `tfoc_fix_asi\main.cpp`: `seh_zero_slot_levels()` zeros every element (`[5, 10] -> [0, 0]`) on `Default__TnCharacterCustomizationData`, all `TnCharacterCustomizationData` instances, and live `TnLocalPlayer+0x2CC` whenever `UnlockAllProgression=1`.
- Note: User should visually confirm in MP Armory/Playlist menus that `EnableDevelopmentStore=1` does not expose unwanted debug items (configurable via `[Unlocks] UnlockStoreAndProgression=0`).
- **Deathmatch `"Party Too Large"` Fix & Cut-Playlist Metadata Audit (`VERIFIED`, 2026-12-24)**:
  - Cut playlist `DeathmatchPlaylist` (`Default__TnOnlineGameSettingsDMPublic`) leaves `+0x68` (`MaxPlayers`) and `+0x6C` (`MaxPartySize`) at `0`, causing `0x005D0555` (`"Party Too Large"`) via single-caller helper `GetMaxPartySize @ 0x005D5AA0`.
  - Prologue `8B 41 6C 85 C0 7F 20`: reads `[settings+0x6C]`, else `[settings+0x68] / ((flags & 1) ? 1 : 2)` (`neg cl; sbb ecx,ecx; add ecx,2; idiv ecx`), else `0`. **Fixed inverted `(flags & 1u)` divisor** in `hook_GetMaxPartySize` (`(flags & 1u) ? 1 : 2`).
  - Live Host `TFOC.exe` inspection for blank PVP `"Choose a Playlist"` screen (`Status=2` `OPS_DownloadComplete`, `DownloadCount=2`, `SuccessfulCount=2`, all 7 `TnDataProvider_OnlinePlaylist` linked under `UIDataStore_GameResource.ListElementProviders` `tag=Playlists`):
    - Shipped `DeathmatchPlaylistData` (`pl=2`) and `PowerStrugglePlaylistData` (`pl=4`) lack `GameModeTag` (`+0x88 = NONE` vs `TDM`/`DOM`/`CTF`/`HH`/`SV`).
    - Shipped `TnOnlineGameSettingsDMPublic` and `TnOnlineGameSettingsKOTHPublic` lack `PC-TransGame.ini` sections, leaving `NumPublicConnections (+0x78) = 0` (vs `12`) and `flags (+0x90) = 0x000000F9` (vs `0x0002E0F9`, missing `0x0002E000`).
    - Note: `TFOC.exe` also called `Storage::getPublisherFile("TransPlaylists.ini")` -> `instant-OK(0)`. `TFOCFix.asi` now repairs `GameModeTag` (`DM`/`KOTH`), `+0x78=12`, and `+0x90 |= 0x0002E000` when `UnlockHiddenPlaylists=1`, and emits a one-time `[PLAYLIST]` audit log.
- **Default Policy Update & `MinRequiredPlayers` Override (`VERIFIED`, 2026-12-24)**:
  - Live user repro confirmed `"Choose a Playlist"` initially renders normally on both PCs, then turns blank specifically **after both PCs enter and exit the unfinished cut `Deathmatch` (`pl=2`) playlist**. Therefore **`UnlockHiddenPlaylists=0` is now the default** (hiding cut `Deathmatch` & `Power Struggle`, keeping the 5 shipped modes: `TDM`, `DOM`, `CTF`, `HH`, `SV`).
  - Verified live `TnOnlineGameSettingsBase.NumRequiredPlayers` offset **`+0x118` (`int32`, `vt=0x01769690`)**: `CPSolo=1`, `SV/SVPublic=2`, `TDM/TDMPublic=4`, `DOM/DOMPublic=4`, `CTF/CTFPublic=4`, `HH/HHPublic=4`, `DM/DMPublic=4`, `KOTH/KOTHPublic=4`.
  - `TFOCFix.asi` lowers `+0x118` to `[Network] MinRequiredPlayers` (default **`2`**, `0`=stock) on all `Default__TnOnlineGameSettings*` and live `TnOnlineGameSettings*` instances where `cur > min_req`.
