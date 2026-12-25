# TFOC Class Offsets & Struct Layouts (`VERIFIED`)

Machine-readable mirror: [offsets.json](offsets.json). All offsets verified from live memory dumps (`evidence/live_domain_details.json`, `evidence/live_escalation_snapshot.json`, `evidence/ue3_classes_dump.json`, `tfoc_engine.cpp`).

> Bitfield warning: `Bool` properties share 32-bit words; never overwrite an entire DWORD without checking the exact `BitMask`. Properties marked `off=0x0` in `ue3_classes_dump.json` are editor-stripped or dump-quirk entries — verify before use.

## `UObject` / `UStruct` / `UField` / `UProperty`
| Offset | Field | Type / Decoding |
| --- | --- | --- |
| `+0x00` | `vtable` | `void*` |
| `+0x04` | `NamePacked` | `uint32_t` (`FName.Index = u32 >> 14`) |
| `+0x20..+0x27` | `OuterPacked` | `uint64_t` (`GObjects[((u64 >> 36) & 0x3FFFF) - 1]`, 1-based) |
| `+0x28` | `UStruct::SuperField` | `UStruct*` |
| `+0x2C` | `UField::Next` | `UField*` |
| `+0x30` | `UProperty::OffsetPacked` | `uint32_t` (`Offset = u32 >> 20`) |

## `UGameEngine` / `UEngine` (`*0x019D1FDC`)
| Offset | Field | Type | Default / Live |
| --- | --- | --- | --- |
| `+0x220` | `bDisablePhysXHardwareSupport` | `Bool` bitfield | `TRUE` (`0x28C07E` word) |
| `+0x428` | `GamePlayers` | `TArray<ULocalPlayer*>` | Live `[0]->+0x2C` = `PlayerController` |
| `+0x444` | `TickCycles` | `int32` | `0` |
| `+0x510` | `NetClientTicksPerSecond` | `float` | `200.0` |
| `+0x590` | `MaxFPSInt` | `int32` | `30` (overwritten by `TFOCFix.asi` -> `120`) |
| `+0x65C` | `OnlineSubsystem` | `OnlineSubsystemDemonware*` | Live ptr e.g. `0x1E0A5B00` |
| `+0x660` | `bSmoothFrameRate` | `Bool` bitfield | word `0x5` (`TRUE`) |
| `+0x664` | `MaxSmoothedFrameRate` | `float` | `30.0` (patched -> `120.0`) |
| `+0x668` | `MinSmoothedFrameRate` | `float` | `15.0` |
| `+0x6C4` | `NamedNetDrivers` | `TArray` | `num=0` |

## `WorldInfo` (`PC->+0xA4` / `Actor->+0xA4`)
| Offset | Field | Type | Default / `ESC_Ark_BASE_m` Live |
| --- | --- | --- | --- |
| `+0x1E0` | `bPlayersOnly` (`0x80`), `bSupportDoubleBufferedPhysics`, `bRunTimeStep`, `bTimeStepEnabled`, `bEnableChanceOfPhysicsChunkOverride` | `Bool` bitfield | Default `0x0C`; live `0x2654` |
| `+0x37C` | `TimeDilation` | `float` | `1.0` |
| `+0x380` | `TimeSeconds` | `float` | `0.0` (at capture moment) |
| `+0x384` | `RealTimeSeconds` | `float` | `0.0` |
| `+0x388` | `AudioTimeSeconds` | `float` | `0.0` |
| `+0x38C` | `DeltaSeconds` | `float` | `0.0` |
| `+0x394` | `Pauser` | `PlayerReplicationInfo*` | `nullptr` when unpaused |
| `+0x3E4` | `NetMode` | `uint8` | `0` |
| `+0x414` | `WorldGravityZ` | `float` | `0.0` |
| `+0x418` | `DefaultGravityZ` | `float` | `-2940.0` |
| `+0x420` | `RBPhysicsGravityScaling` | `float` | `1.0` |
| `+0x458` | `TimeStepSeconds` | `float` | **`0.033`** (30 Hz!) |
| `+0x45C` | `CameraTimeStepSeconds` | `float` | Default `0.0`; live `0.034051` |
| `+0x508` | `MaxPhysicsDeltaTime` | `float` | `0.333333` |

## `Actor` / `Pawn` / `TnPawn` / `TnPlayerPawn`
| Class & Offset | Field | Type | Default / Live |
| --- | --- | --- | --- |
| `Actor +0x68` | `CustomTimeDilation` | `float` | `1.0` |
| `Actor +0x6C` | `physics` | `uint8` | `0` |
| `Actor +0x6D` | `RemoteRole` | `uint8` | live `1` (`ROLE_SimulatedProxy`) |
| `Actor +0x6E` | `Role` | `uint8` | live `3` (`ROLE_Authority`) |
| `Actor +0x6F` | `TickGroup` | `uint8` | `0` |
| `Actor +0x84/+0x88/+0x8C` | `bReplicateMovement`, `bShouldTick`, `bAlwaysRelevant`, `bNetOwner`, `bForceNetUpdate`, `bUpdatePhysicsWhenNotRendered` | `Bool` bitfields | words `0x00850400`, `0x08008080`, `0x000000A0` |
| `Actor +0x90` | `NetUpdateTime` | `float` | `0.0` |
| `Actor +0x94` | `NetUpdateFrequency` | `float` | **`100.0`** (Actor/Pawn/TnPawn/TnPlayerPawn + live!) |
| `Actor +0x98` | `NetPriority` | `float` | `1.0` Actor; `2.0` Pawn default; **`3.0`** live |
| `Actor +0xA4` | `WorldInfo` | `WorldInfo*` | ptr |
| `Actor +0xF0` | `Rotation` | `FRotator` | Pitch/Yaw/Roll |
| `Actor +0x170` | `RotationRate` | `FRotator` | struct |
| `Actor +0x18C` | `MinDistForNetRBCorrection` | `float` | `0.0` |
| `Pawn +0x1E4` | `NetRelevancyTime` | `float` | `0.0` |
| `Pawn +0x298` | `AvgPhysicsTime` | `float` | `0.1` |
| `Pawn +0x2EC / +0x2F4 / +0x2FC / +0x318` | `GroundSpeed`, `AirSpeed`, `AccelRate`, `MaxFallSpeed` | `float` | `600`, `600`, `2048`, `1200` |
| `TnPawn +0x5B0` | `_BaseGroundSpeed` | `float` | `600.0` |
| `TnPawn +0x5D0` | `_IsTicking`, `bPlayDownedAnimation`, etc. | `Bool` bitfield | word `0x01271FEB` |
| `TnPlayerPawn +0x9B4 / +0x9B8` | `_ToPrimaryCamAnimIndex`, `_ToSecondaryCamAnimIndex` | `int32` | `0` |

## `PlayerController` (`LocalPlayer +0x2C`)
| Offset | Field | Type | Default |
| --- | --- | --- | --- |
| `+0x1D0` | `Pawn` | `Pawn*` | live `TnPlayerPawn` |
| `+0x348` | `PlayerCamera` | `HmCamera*` (`TnCamera*`) | ptr |
| `+0x360` | `bDynamicNetSpeed`, `bShortConnectTimeOut`, `bWasSaturated`, `bWasSpeedHack` | `Bool` bitfield | word `0x10001000` (`bDynamicNetSpeed=true` in INI) |
| `+0x364` | `ServerStartGameplayTimeout` | `float` | `80.0` |
| `+0x36C` | `MaxResponseTime` | `float` | `0.125` |
| `+0x390` | `DefaultFOV` | `float` | `90.0` |
| `+0x3BC` | `SavedMoves` | `SavedMove*` | linked list |
| `+0x3D4..+0x3EC` | `CurrentTimeStamp`, `LastUpdateTime`, `ServerTimeStamp`, `TimeMargin`, `ClientUpdateTime`, `MaxTimeMargin`, `LastActiveTime` | `float` | `0.0` |
| `+0x3F0` | `ClientCap` | `int32` | `0` |
| `+0x3F4` | `DynamicPingThreshold` | `float` | **`400.0`** |
| `+0x400` | `MaxAutonomousMoveDeltaTime` | `float` | **`0.037`** (~27 Hz!) |
| `+0x404` | `MaxAutonomousMoveIterations` | `int32` | `3` |
| `+0x458` | `ProgressTimeOut` | `float` | `8.0` |
| `+0x4A4` | `PlayerInput` | `TnPlayerInput*` | ptr |

## Camera & Input (`HmPlayerInput`, `TnPlayerInput`, `HmCamera`, Behaviors)
| Class & Offset | Field | Type | Default / Notes |
| --- | --- | --- | --- |
| `PlayerInput +0xC4` | `bUsingGamepad` (bit 0), `bEnableMouseSmoothing` | `Bool` bitfield | toggled by `0x00677CC0` / `0x00CD7DC0` |
| `PlayerInput +0xC8` | `CurrentKey` / axis FName ID | `int32` | read by `InputKey` & `UpdateAxisValue` |
| `PlayerInput +0xD4` | `MouseSensitivity` | `float` | `60.0` |
| `PlayerInput +0xE4 / +0xE8` | `aMouseX`, `aMouseY` | `float` | raw mouse axes |
| `PlayerInput +0xF0 / +0xFC` | `aTurn`, `aLookUp` | `float` | gamepad look axes |
| `PlayerInput +0x128 / +0x12C` | `LookRightScale`, `LookUpScale` | `float` | `300`, `-250` (`TnLookScales`: `280`, `-230`) |
| `HmPlayerInput +0x14C` | `DeadZone` | `float` | `0.25` |
| `HmPlayerInput +0x150 / +0x154` | `MouseCameraSensitivityX / Y` | `float` | `0.00114286` |
| `HmPlayerInput +0x158 / +0x15C` | `MouseOrbitSensLow / High` | `float` | `0.03` / `0.20` |
| `HmPlayerInput +0x160` | `DisableTargetStickinessUnderMouseControl` | `Bool` bit 0 | `1` |
| `HmPlayerInput +0x164 / +0x168` | `_CameraYaw`, `_CameraPitch` | `float` / `int32` | internal cam angles |
| `HmPlayerInput +0x174` | `CurrentControlRotation` | `FRotator` | updated by Gyro4All v3 |
| `TnPlayerInput +0x1C4 / +0x204 / +0x210` | `PrefersGamepad`, `KbdBindings`, `PadBindings` | `Bool`/`TArray` | bindings |
| `HmCamera +0x1D8 / +0x338` | `DefaultFOV`, `CameraCache.POV.FOV` | `float` | `90` / `80` |
| `HmCamera +0x3DC` | `ActiveCameraStrategy` | `HmCameraStrategy*` | ptr |
| `HmCamera +0x3EC` | `CameraState` | `TnCameraState*` | ptr |
| `HmCamera +0x3FC (+0x414, +0x434)` | `CurrentStrategyResult` (`Rot1 +0x414`, `Rot2 +0x434`) | struct / `FRotator` | authoritative rotation pair |
| `HmCamera +0x4A0` | `CameraSensitivity` | `float` | `0.5` |
| `HmCameraState +0x28 (+0x40, +0x60)` | `CameraStrategyResult` (`Rot1 +0x40`, `Rot2 +0x60`) | struct / `FRotator` | mirrored rotation pair |
| `HmCameraStrategy +0x194` | `Behaviors` | `TArray<HmCameraBehavior*>` | 10–16 behaviors in gameplay |
| `HmCameraBehavior +0x28` | `Flags` (`bit0=Enabled`, `bit1=DebugDisabled`) | `uint32_t` | base flag word |
| `HmOrbitSmootherCameraBehavior +0x2C / +0x30` | `SmoothTime`, `SmoothedOrbitRotation` | `float`, `FRotator` | `SmoothTime 0.100 -> 0.000` in v3 |
| `HmOrbitTargetStickinessCameraBehavior +0x2C` | `PreviousOrbitRotation` | `FRotator` | `Enabled (+0x28 bit 0): 1 -> 0` in v3 |
| `HmOrbitActorCameraBehavior +0x70 / +0x7C / +0x88` | `OrbitSmoothTime`, `OrbitRotation`, `TargetOrbitRotation` | `float`, `FRotator` | not present in main gameplay strategy |
| `TnFirstPersonRotationCameraBehavior +0x44` | `CurrentOffsetFromForward` | `FRotator` | FP offset |

## `NetDriver` / `TDwNetDriver` / `TcpNetDriver` (`VERIFIED`)
| Offset | Field | `NetDriver` | `TDwNetDriver` | `TcpNetDriver` |
| --- | --- | --- | --- | --- |
| `+0x50` | `ConnectionTimeout` | `0.0` | **`8.0`** | `60.0` |
| `+0x54` | `InitialConnectTimeout` | `0.0` | `50.0` | `60.0` |
| `+0x58` | `KeepAliveTime` | `0.0` | `0.2` | `0.2` |
| `+0x5C` | `RelevantTimeout` | `0.0` | `5.0` | `5.0` |
| `+0x60` | `SpawnPrioritySeconds` | `0.0` | `1.0` | `1.0` |
| `+0x64` | `ServerTravelPause` | `0.0` | `4.0` | `4.0` |
| `+0x68` | `MaxClientRate` | `15000` | **`10000`** | `10000` |
| `+0x6C` | `MaxInternetClientRate` | `10000` | **`7000`** | **`7000`** |
| `+0x70` | `NetServerMaxTickRate` | `0` | **`30`** | **`30`** |
| `+0x74` | `bClampListenServerTickRate` | `0` | `0` | `0` |
| `+0x120` | `NetConnectionClassName` | `""` | `"IpDrv.TDwConnection"` | `"IpDrv.TcpipConnection"` |
| `+0x148` | `AllowPlayerPortUnreach` | — | `0` | `0` |

## `SavedMove` & `TnSavedMove` (`VERIFIED`)
| Offset | Field | Type |
| --- | --- | --- |
| `+0x28 / +0x2C / +0x30` | `NextMove`, `TimeStamp`, `Delta` | `Object`, `float`, `float` |
| `+0x34 / +0x40` | `_Acceleration`, `_Rotation` | `FVector`, `FRotator` |
| `+0x4C` | `bDoubleJump`, `bDuck`, `bForceRMVelocity`, `bPreciseDestination`, `bPressedJump`, `bRun`, `bUserInputDetected` | `Bool` bitfield |
| `+0x50 / +0x5C / +0x70 / +0x7C / +0x88` | `StartFloor`, `StartVelocity`, `StartLocation`, `StartRelativeLocation`, `RMVelocity` | `FVector` |
| `+0x68 / +0x6C` | `StartBase`, `EndBase` | `Actor*` |
| `+0x94 / +0x95` | `SavedPhysics`, `DoubleClickMove` | `uint8` |
| `+0x98 / +0xA4 / +0xB0 / +0xBC` | `SavedLocation`, `SavedRelativeLocation`, `SavedVelocity`, `CustomTimeDilation` | `FVector`, `float` |
| `TnSavedMove +0xC0` | `HasUserInput`, `IsBlocking`, `IsFineAiming`, `IsSprintDesired`, `MeleeFlight`, `PressedJump`, `PressedSprint` | `Bool` bitfield |
| `TnSavedMove +0xC4 / +0xC8` | `ViewYaw`, `ViewPitch` | `int32` |
| `TnSavedMove +0xCC..+0xCF` | `HoverInput`, `DodgeInput`, `Handedness`, `SavedAcrobaticsState` | `uint8` |
| `TnSavedMove +0xD0..+0xE4` | `Sprint/Major/MinorAcceleration{Size,Angle}Tolerance` | `6 x float` |

## Demonware, Save, Unlocks & UI (`VERIFIED`)
| Class & Offset | Field | Type | Default / Live |
| --- | --- | --- | --- |
| `OnlineSubsystemDemonware +0x228 / +0x22C` | `CachedProfile`, `ProfileDataFilename` | `Object`, `FString` | `"transprofile"` |
| `OnlineSubsystemDemonware +0x240/+0x244/+0x248` | `QOSProber`, `QOSMan`, `QOSListen` | `Struct` | QoS runtime |
| `OnlineSubsystemDemonware +0x308` | `ConnectionPresenceTimeInterval` | `float` | `1.0` |
| `OnlineSubsystemDemonware +0x3AC/+0x3B4/+0x3B8` | `StatsReaderWriter`, `KeyReaderWriter`, `GlobalCounterReaderWriter` | `Object` | RW services |
| `DemonwareLobbyService +0x88 / +0x94 / +0x9C / +0xA0` | `DelayForNextLogin`, `MaxReconnectInterval`, `BandwidthTestingEnabled`, `CheckConnectionStatusTimeout` | `float`/`Bool` | `1.0`, `30.0`, `false`, `8.0` |
| `DemonwareStorageReaderWriter +0x6C / +0x78` | `TitleFiles`, `UserFiles` | `TArray` | `num=0` |
| `DemonwareKeyArchiveReaderWriter +0x48 / +0x64 / +0x70` | `ProfileToWriteTo`, `DeferredKeyArchiveWrites`, `ReadKeyArchivesOnProfileSet` | `Object`/`TArray`/`Bool` | `0` |
| `TnProfileSettings +0xA4 / +0xC0` | `CharacterCustomizationFilename`, `EnableDevelopmentStore` | `FString`, `Bool` | `"CustomChar"`, `false` |
| `TnStoreUnlockHelper +0x28` | `StoreUnlockEntries` | `TArray<StoreUnlockEntry>` | **`num=38, max=38`** (live `0x1CC41B80` -> `0x1CC0A400`) |
| `TnCustomCharacterOptions +0x28 / +0x40` | `CharacterOptionInfos`, `StoreOptionTypes` | `TArray` | `11`, `4` |
| `TnLoadProfileStatusMessageBox +0x11C / +0x124` | `MinDuration`, `_TimeRemaining` | `float` | **`1.0`**, `0.0` |
| `TnPlayerReplicationInfo +0x280 / +0x34C / +0x414 / +0x550` | `ReplicatedCharacterData`, `_SelectedCharacter`, `_CurrentCharacter`, `_CleanSelectedCharacter` | `Struct` | MP customization |
| `TnPlayerReplicationInfo +0x528 / +0x52C` | `LastShotTime`, `LastHitTime` | `float` | `0.0` |
| `TnPlayerReplicationInfoSurvival +0x664` | `_ClaimedCharacterName` | `FString` | Escalation char |
| `TnGameReplicationInfoMultiplayer +0x320 / +0x324` | `AttackingTeamIndex`, `LowObjectiveCountdownTickThreshold` | `int32` | `-1`, `5` (`NetTrafficHistory` reported `0x0` — verify!) |
| `TnOnlineGameSettingsBase +0x78 / +0x90 / +0x118` | `NumPublicConnections`, lobby/migration `Bool` bitfield (`0x2000`=`bAllowLobbyBestHost`, `0x4000`=`bAllowLobbyHostMigration`, `0x8000`=`bAllowInGameHostMigration`, `0x20000`=`StandbyCheat`), `NumRequiredPlayers` | `int32`/`uint32`/`int32` | Inner wrapper reads `+0x90` as `+0x80` (`0x00B332A7`, `0x008875E7`, `0x008875FB`). `TFOCFix.asi` clears `0x2000` (`DisableLobbyBestHost=1`) & lowers `+0x118` to `2` |
