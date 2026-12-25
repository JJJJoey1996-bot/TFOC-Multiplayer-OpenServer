// TFOCFix.asi - FusionFix-style modular optimization plugin for Transformers: Fall of Cybertron (x86)
// Loaded by Binaries\dinput8.dll (ASI Loader) from Binaries\plugins\TFOCFix.asi
//
// Features (all configurable via tfoc_fix.ini [Display] and TFOC_Launcher.exe):
//   1. Framerate Unlock (TargetFPS: 30 / 60 / 90 / 120 / 144 / 165 / 240 / 0=unlimited)
//      - SHA1-guarded patch on GEngine::GetMaxTickRate vtable slot (0x017533F0) -> real DeltaTime, no slow-motion!
//      - Also updates GEngine->MaxSmoothedFrameRate (+0x664), MinSmoothedFrameRate (+0x668), and [GEngine+0x590].
//   2. True Borderless Windowed Mode (Borderless=1, optional custom width/height or auto desktop resolution)
//      - Strips caption/frame/sizing borders via USER32 hooks + live HWND monitor thread, sizes to monitor rect.
//      - Seamless Alt-Tab without exclusive fullscreen flicker or conflicts with Gyro4All's D3D9 overlay.
//   3. Frame-pacing logger (logs measured FPS every 10s when LogFps=1 to Binaries\plugins\TFOCFix.log).
//   4. [Fixes] PC Port Optimizations + MouseY bind fix + Fast Teletraan UI (Items 1, 2, 3-UI).
//   5. [Unlocks] Default MP DLC / Weapon / Armor / Store / Hidden Playlist unlocks (Item 4).
//   6. [Network] / [Physics] Safe bandwidth unlock, dynamic-speed cap removal, conservative tickrate, and Havok hitch clamp.

#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <psapi.h>

#include "../common/tfoc_config.hpp"

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "psapi.lib")

namespace {

using FnCreateWindowExW = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
using FnCreateWindowExA = HWND(WINAPI*)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
using FnSetWindowLongW = LONG(WINAPI*)(HWND, int, LONG);
using FnSetWindowLongA = LONG(WINAPI*)(HWND, int, LONG);
using FnSetWindowPos = BOOL(WINAPI*)(HWND, HWND, int, int, int, int, UINT);
using FnGetMaxTickRate = float(__thiscall*)(void*, float, int);

std::wstring g_game_root;
std::wstring g_log_path;
std::mutex g_log_mu;
std::atomic<bool> g_running{true};
std::atomic<bool> g_borderless{true};
std::atomic<int> g_server_api_port{21312};
std::atomic<bool> g_pending_direct_join{false};
std::atomic<uint64_t> g_join_friend_uid{0};
std::atomic<uint64_t> g_join_session_id{0};
std::mutex g_join_mu;
std::string g_join_friend_name;
std::atomic<int> g_bl_width{0};
std::atomic<int> g_bl_height{0};
std::atomic<int> g_target_fps{60};
std::atomic<bool> g_log_fps{false};
std::atomic<bool> g_diag_log{false};
std::atomic<bool> g_disable_mouse_smooth{true};
std::atomic<bool> g_fix_mouse_y_bind{true};
std::atomic<float> g_ui_joystick_dz{0.45f};
std::atomic<int> g_texture_pool_mb{1024};
std::atomic<bool> g_disable_telemetry{true};
std::atomic<bool> g_fast_teletraan_ui{true};
std::atomic<bool> g_unlock_all_dlc{true};
std::atomic<bool> g_unlock_all_prog{true};
std::atomic<bool> g_unlock_store_prog{true};
std::atomic<bool> g_unlock_hidden_playlists{false};
std::atomic<int>  g_min_req_players{2};          // 0=untouched(stock 4 for PVP), 2=allow 2-player PVP start
std::atomic<bool> g_disable_lobby_best_host{true}; // Clear bAllowLobbyBestHost(0x2000) so public countdown never triggers 0x07 split-brain
std::atomic<bool> g_opt_netcode{true};
std::atomic<int>  g_max_client_rate{65536};
std::atomic<int>  g_max_inet_rate{65536};
std::atomic<int>  g_total_net_bw{500000};
std::atomic<int>  g_min_dyn_bw{32000};
std::atomic<int>  g_max_dyn_bw{65536};
std::atomic<bool> g_disable_dyn_netspeed{true};
std::atomic<float> g_conn_timeout{20.0f};
std::atomic<int>  g_net_server_tick{35};       // 0=untouched(30), 35=KF2-safe ceiling matching LanServerMaxTickRate
std::atomic<float> g_max_auto_move_dt{0.05f};  // 0=untouched(0.037)
std::atomic<bool> g_move_combine_tune{true};   // Tunes TnSavedMove +0xD0..+0xE4 (found 0.0 in live RAM!)
std::atomic<float> g_max_phys_dt{0.05f};       // 0=untouched(0.333333)
std::atomic<int>  g_phys_fixed_rate{0};        // 0=untouched(stock 60Hz PhysicsSceneTiming)
std::atomic<float> g_min_dist_rb_corr{2.5f};   // 0=untouched(stock 0.0f Actor.MinDistForNetRBCorrection)
std::atomic<uint32_t> g_last_wi{0};
std::atomic<HWND> g_game_hwnd{nullptr};
std::atomic<bool> g_in_hook{false};
bool g_sha1_ok = false;

std::atomic<int> g_last_gobj_count{0};
std::atomic<bool> g_logged_cdo_fixes{false};
std::atomic<int> g_total_dlc_unlocked{0};
std::atomic<int> g_total_prog_unlocked{0};
std::atomic<int> g_total_lvl_unlocked{0};
std::atomic<int> g_total_pl_unhidden{0};
std::atomic<int> g_total_pl_repaired{0};
std::atomic<int> g_total_min_req{0};
std::atomic<int> g_total_best_host_off{0};
std::atomic<int> g_total_slots_unlocked{0};
std::atomic<bool> g_logged_playlist_audit{false};
std::atomic<uint32_t> g_fname_dm{0};
std::atomic<uint32_t> g_fname_koth{0};
std::atomic<bool> g_borderless_watch_paused{false};
HWND g_watch_hwnd = nullptr;
int g_watch_style_reverts = 0;
ULONGLONG g_watch_window_ms = 0;
std::atomic<int> g_total_lobby_wait{0};
std::atomic<int> g_total_net_drv{0};
std::atomic<int> g_total_game_info{0};
std::atomic<int> g_total_dyn_ns{0};
std::atomic<int> g_total_phys_dt{0};
std::atomic<int> g_total_auto_move{0};
std::atomic<int> g_total_saved_move{0};
std::atomic<int> g_total_rb_deadband{0};

FnCreateWindowExW g_orig_CreateWindowExW = nullptr;
FnCreateWindowExA g_orig_CreateWindowExA = nullptr;
FnSetWindowLongW g_orig_SetWindowLongW = nullptr;
FnSetWindowLongA g_orig_SetWindowLongA = nullptr;
FnSetWindowPos g_orig_SetWindowPos = nullptr;
FnGetMaxTickRate g_orig_GetMaxTickRate = nullptr;

std::atomic<uint64_t> g_tick_calls{0};
std::atomic<uint64_t> g_dt_sum_us{0};
std::atomic<uint64_t> g_dt_cnt{0};
std::atomic<ULONGLONG> g_tick_window_start{0};
std::atomic<ULONGLONG> g_start_tick_ms{0};
std::atomic<int> g_last_fps_x10{0};
std::atomic<int> g_last_dt_x100{0};
std::atomic<uint32_t> g_last_tick_cps{0};
std::wstring g_plugin_dir;
LPTOP_LEVEL_EXCEPTION_FILTER g_prev_ex_filter = nullptr;

constexpr uintptr_t kStaticImageBase   = 0x00400000;
inline uintptr_t exe_va(uintptr_t static_va) {
    static const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    return base + (static_va - kStaticImageBase);
}

constexpr uintptr_t kGEnginePtr        = 0x019D1FDC;
constexpr uintptr_t kGNamesPtr         = 0x019B1D20;  // 1-byte packed FNameEntry*!
constexpr uintptr_t kGObjectsPtr       = 0x019B1D5C;  // TArray<UObject*>
constexpr uintptr_t kTexPoolBytesAddr  = 0x01A34784;  // TextureStreaming PoolSize in bytes (verified 0x006F3E19)
constexpr uintptr_t kGEngineVtblTick   = 0x017533F0;  // vtable[0x148/4] = 0x00C45B50
constexpr uintptr_t kOrigGetMaxTick    = 0x00C45B50;
constexpr uintptr_t kVtDataProvider    = 0x0176EDF8;  // UIDataProvider / TnDataProvider_*
constexpr uintptr_t kVtMapInfo         = 0x017B5628;  // TnDataProvider_MapInfo
constexpr uintptr_t kItblMapInfo       = 0x0151C3C0;
constexpr uintptr_t kItblPlaylist      = 0x01617A20;
constexpr uintptr_t kItblCharOpt1      = 0x0149FC68;  // TnDataProvider_Ability / Weapon
constexpr uintptr_t kItblCharOpt2      = 0x016A7A10;  // TnDataProvider_ArmorSet
constexpr uintptr_t kItblCharOpt3      = 0x016D8168;  // TnDataProvider_CharacterOption / Part / ColorSwatch / MeleeAttachment
constexpr uintptr_t kItblCharOpt4      = 0x0167C140;  // TnDataProvider_WeaponUpgrade (level-locked!)
constexpr uintptr_t kItblCharOpt5      = 0x0160A920;  // TnDataProvider_Skill (upgrades / perks)
constexpr uintptr_t kItblCharOpt6      = 0x014F5110;  // TnDataProvider_Chassis / CharacterStat
constexpr uint32_t  kOffMaxFpsInt      = 0x590;
constexpr uint32_t  kOffMaxSmoothed    = 0x664;
constexpr uint32_t  kOffMinSmoothed    = 0x668;
constexpr uint32_t  kOffGamePlayers    = 0x428;
constexpr uint32_t  kOffPlayerActor    = 0x02C;
constexpr uint32_t  kOffPCWorldInfo    = 0x0A4;       // Actor.WorldInfo (verified live)
constexpr uint32_t  kOffActorNetRBCorr = 0x18C;       // Actor.MinDistForNetRBCorrection (float, stock 0.0)
constexpr uint32_t  kOffCtrlPawn       = 0x1D0;       // Controller.Pawn (verified ue3_classes_dump.json)
constexpr uint32_t  kOffPCBFlags       = 0x360;       // PlayerController bool bitfield
constexpr uint32_t  kMaskDynNetSpeed   = 0x1000;      // PlayerController.bDynamicNetSpeed (verified live BoolProperty 0x1222BEF0)
constexpr uint32_t  kOffPCMaxAutoDt    = 0x400;       // PlayerController.MaxAutonomousMoveDeltaTime (float, stock 0.037)
constexpr uint32_t  kOffPCPlayerInput  = 0x4A4;
constexpr uint32_t  kOffSavedMoveTol   = 0x0D0;       // TnSavedMove +0xD0..+0xE4 (6 floats: Sprint/Major/Minor size+angle)
constexpr uint32_t  kOffNetConnTimeout = 0x050;       // NetDriver.ConnectionTimeout (float)
constexpr uint32_t  kOffNetMaxCliRate  = 0x068;       // NetDriver.MaxClientRate (int32)
constexpr uint32_t  kOffNetMaxInetRate = 0x06C;       // NetDriver.MaxInternetClientRate (int32)
constexpr uint32_t  kOffNetSrvTickRate = 0x070;       // NetDriver.NetServerMaxTickRate (int32)
constexpr uint32_t  kOffGITimeSlack    = 0x2B4;       // GameInfo.TimeMarginSlack (guard=1.35f; DO NOT touch MaxTimeMargin +0x2B0=0.0f!)
constexpr uint32_t  kOffGIAdjNetSpeed  = 0x2FC;       // GameInfo.AdjustedNetSpeed (int32)
constexpr uint32_t  kOffGITotalNetBW   = 0x304;       // GameInfo.TotalNetBandwidth (int32)
constexpr uint32_t  kOffGIMinDynBW     = 0x308;       // GameInfo.MinDynamicBandwidth (int32)
constexpr uint32_t  kOffGIMaxDynBW     = 0x30C;       // GameInfo.MaxDynamicBandwidth (int32)
constexpr uint32_t  kOffWIMaxPhysDt    = 0x508;       // WorldInfo.MaxPhysicsDeltaTime (float, stock 0.333333)
constexpr uint32_t  kOffWIPSTFixed     = 0x50C;       // WorldInfo.PhysicsSceneTiming.bFixedTimeStep (int32, stock 1)
constexpr uint32_t  kOffWIPSTStep      = 0x510;       // WorldInfo.PhysicsSceneTiming.TimeStep (float, stock 1/60)
constexpr uint32_t  kOffWIPSTMaxSub    = 0x514;       // WorldInfo.PhysicsSceneTiming.MaxSubSteps (int32, stock 5)
constexpr uint32_t  kOffPIFlags        = 0x0C4;
constexpr uint32_t  kMaskMouseSmooth   = 0x800;       // PlayerInput.bEnableMouseSmoothing
constexpr uint32_t  kOffKbdBindings    = 0x204;       // TnPlayerInput.KbdBindings (stride 0x14)
constexpr uint32_t  kOffUIDeadZone     = 0x07C;       // UIInteraction.UIJoystickDeadZone (float)
constexpr uint32_t  kOffPubHttpEnabled = 0x028;       // HmStatisticsPublisherHttp.Enabled
constexpr uint32_t  kOffMinDuration    = 0x11C;       // TnLoadProfileStatusMessageBox.MinDuration
constexpr uint32_t  kOffSecLoginTmo    = 0x138;       // TnOnlineStatusMessageBox.SecondaryLoginTimeout
constexpr uint32_t  kOffOnlineTmo      = 0x13C;       // TnOnlineStatusMessageBox.TimeoutTime
constexpr uint32_t  kOffDelayNextLogin = 0x088;       // DemonwareLobbyService.DelayForNextLogin
constexpr uint32_t  kOffMaxReconnect   = 0x094;       // DemonwareLobbyService.MaxReconnectInterval
constexpr uint32_t  kOffBwTestFlags    = 0x09C;       // DemonwareLobbyService.BandwidthTestingEnabled (mask 0x1)
constexpr uint32_t  kOffCheckConnTmo   = 0x0A0;       // DemonwareLobbyService.CheckConnectionStatusTimeout
constexpr uint32_t  kOffLobbyCancelDly = 0x434;       // TnLobbyGameBase.DelayBeforeShowCancelInGenericMessageBox (float, default 10.0)
constexpr uint32_t  kOffLobbyMinAsync  = 0x444;       // TnLobbyGameBase.MinimumTimeInWaitingForAsyncTasks (float, default 8.0)
constexpr uint32_t  kOffSlotLevelsArr  = 0x058;       // TnCharacterCustomizationData.UnlockCharacterSlotLevels (TArray<int32>, [5, 10])
constexpr uint32_t  kOffLPCharCustData = 0x2CC;       // TnLocalPlayer._CustomCharacterData
constexpr uint32_t  kOffPurchaseCp     = 0x088;       // TnDataProvider_CharacterOption.PurchasePriceCp (float)
constexpr uint32_t  kOffPurchaseEsc    = 0x08C;       // TnDataProvider_CharacterOption.PurchasePriceEsc (float)
constexpr uint32_t  kOffCharOptFlags   = 0x094;       // TnDataProvider_CharacterOption Bool bitfield (verified!)
constexpr uint32_t  kMaskUnlockedDef   = 0x001;       // IsUnlockedByDefault
constexpr uint32_t  kMaskReqMaxOrPrime = 0x004;       // RequiresMaxLevelOrPrime
constexpr uint32_t  kMaskReqPrime      = 0x008;       // RequiresPrime
constexpr uint32_t  kMaskReqMaxAndPr   = 0x010;       // RequiresMaxLevelAndPrime
constexpr uint32_t  kMaskReqAllMaxPr   = 0x020;       // RequiresAllMaxLevelAndPrime
constexpr uint32_t  kMaskLockedForDLC  = 0x040;       // LockedForDLC
constexpr uint32_t  kMaskHiddenForDLC  = 0x080;       // HiddenForDLC
constexpr uint32_t  kMaskReqCampaign   = 0x100;       // RequiresCampaignComplete
constexpr uint32_t  kMaskAvailByDef    = 0x200;       // IsAvailableByDefault
constexpr uint32_t  kMaskProgClear     = kMaskReqMaxOrPrime | kMaskReqPrime | kMaskReqMaxAndPr | kMaskReqAllMaxPr | kMaskReqCampaign;
constexpr uint32_t  kMaskProgSet       = kMaskUnlockedDef | kMaskAvailByDef;
constexpr uint32_t  kOffRequiresLevel  = 0x0B4;       // TnDataProvider_CharacterOption.RequiresLevel (int32)
constexpr uint32_t  kOffRequiresCurr   = 0x0B8;       // TnDataProvider_CharacterOption.RequiresCurrency (int32)
constexpr uint32_t  kOffMapAltFlags    = 0x0DC;       // TnDataProvider_MapInfo (+0xDC: 0x2=AlternateCharacterOptionLocked)
constexpr uint32_t  kMaskAltCharLocked = 0x02;
constexpr uint32_t  kOffDevStoreFlags  = 0x0C0;       // TnProfileSettings (+0xC0: 0x1=EnableDevelopmentStore)
constexpr uint32_t  kMaskDevStore      = 0x01;
constexpr uint32_t  kOffPlaylistFlags  = 0x080;       // TnDataProvider_OnlinePlaylist (+0x80: 0x1=VisibleInMenu)
constexpr uint32_t  kOffPlaylistTeamSt = 0x084;       // TnDataProvider_OnlinePlaylist (+0x84: GameTeamStatus int32)
constexpr uint32_t  kOffPlaylistTag    = 0x088;       // TnDataProvider_OnlinePlaylist (+0x88: GameModeTag FName)
constexpr uint32_t  kOffPlaylistId     = 0x060;       // OnlinePlaylistProvider (+0x60: PlaylistId int32)
constexpr uint32_t  kOffGSNumPubConn   = 0x078;       // TnOnlineGameSettingsBase.NumPublicConnections (int32, TDM/DOM/CTF/HH=12)
constexpr uint32_t  kOffGSFlags        = 0x090;       // TnOnlineGameSettingsBase bool bitfield (TDM/DOM/CTF/HH=0x0002E0F9)
constexpr uint32_t  kOffGSNumReqPl     = 0x118;       // TnOnlineGameSettingsBase.NumRequiredPlayers (int32, verified live: CPSolo=1 SV=2 PVP=4)
constexpr uint32_t  kMaskAllowLobbyBestHost = 0x00002000; // TnOnlineGameSettingsBase +0x90: gates OnTimerExpiredBroadcastMigrateToBestHost (0x00B332A7)
constexpr uint32_t  kMaskGSLobbyFlags  = 0x0002C000;  // LobbyHostMigration(0x4000)/InGameHostMigration(0x8000)/StandbyCheat(0x20000); excludes AllowLobbyBestHost(0x2000)
constexpr uint32_t  kMaskVisibleInMenu = 0x01;
constexpr DWORD     kBorderlessStrip   = WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_DLGFRAME | WS_BORDER;
constexpr DWORD     kBorderlessExStrip = WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE;

void asi_log(const char* fmt, ...) {
    if (!g_diag_log.load()) return;
    std::lock_guard<std::mutex> lk(g_log_mu);
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_log_path.c_str(), L"a") == 0 && f) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::fprintf(f, "[%02d:%02d:%02d.%03d] %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf);
        std::fclose(f);
    }
}

bool safe_read_dword(const DWORD* p, DWORD& out) {
    __try { out = *p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void write_crash_dump_and_log(EXCEPTION_POINTERS* ep) {
    DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    PVOID addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    HMODULE mod = nullptr;
    char mod_name[MAX_PATH] = "unknown";
    uintptr_t mod_off = reinterpret_cast<uintptr_t>(addr);
    if (addr && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(addr), &mod) && mod) {
        char full[MAX_PATH]{};
        if (GetModuleFileNameA(mod, full, MAX_PATH) > 0) {
            const char* base = std::strrchr(full, '\\');
            std::strncpy(mod_name, base ? base + 1 : full, sizeof(mod_name) - 1);
            mod_name[sizeof(mod_name) - 1] = '\0';
        }
        mod_off = reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(mod);
    }
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
    ULONGLONG up_s = (GetTickCount64() - g_start_tick_ms.load()) / 1000ULL;

    char extra[256]{};
    if (ep && ep->ExceptionRecord && code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        ULONG_PTR op = ep->ExceptionRecord->ExceptionInformation[0];
        ULONG_PTR tgt = ep->ExceptionRecord->ExceptionInformation[1];
        std::snprintf(extra, sizeof(extra), " AV_%s target=0x%08lX",
                      op == 0 ? "READ" : (op == 1 ? "WRITE" : "EXEC"),
                      static_cast<unsigned long>(tgt));
    }

    // Write directly without taking locks in case crash occurred inside logging
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_log_path.c_str(), L"a") == 0 && f) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::fprintf(f, "[%02d:%02d:%02d.%03d] [CRASH] code=0x%08lX addr=0x%p (%s+0x%lX)%s tid=%lu uptime=%llus gobj=%d ws=%.1fMB priv=%.1fMB\n",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                     static_cast<unsigned long>(code), addr, mod_name, static_cast<unsigned long>(mod_off), extra,
                     static_cast<unsigned long>(GetCurrentThreadId()),
                     static_cast<unsigned long long>(up_s), g_last_gobj_count.load(),
                     pmc.WorkingSetSize / 1048576.0, pmc.PrivateUsage / 1048576.0);
        if (ep && ep->ContextRecord) {
            const CONTEXT* c = ep->ContextRecord;
            std::fprintf(f, "  REGS: EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX EBP=%08lX ESP=%08lX EIP=%08lX EFL=%08lX\n",
                         c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp, c->Eip, c->EFlags);
            std::fprintf(f, "  STACK:");
            const DWORD* sp = reinterpret_cast<const DWORD*>(c->Esp);
            for (int i = 0; i < 16; ++i) {
                DWORD val = 0;
                if (!safe_read_dword(&sp[i], val)) break;
                std::fprintf(f, " %08lX", val);
            }
            std::fprintf(f, "\n");
        }
        std::fflush(f);
        std::fclose(f);
    }

    // Write compact MiniDump via dynamically loaded DbgHelp.dll
    HMODULE dh = LoadLibraryW(L"dbghelp.dll");
    if (dh) {
        struct MINIDUMP_EX_INFO {
            DWORD ThreadId;
            EXCEPTION_POINTERS* ExceptionPointers;
            BOOL ClientPointers;
        };
        using FnMiniDump = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, int, MINIDUMP_EX_INFO*, void*, void*);
        auto fn = reinterpret_cast<FnMiniDump>(GetProcAddress(dh, "MiniDumpWriteDump"));
        if (fn && !g_plugin_dir.empty()) {
            SYSTEMTIME st{};
            GetLocalTime(&st);
            wchar_t dname[128]{};
            std::swprintf(dname, 128, L"\\tfoc_crash_%04u%02u%02u_%02u%02u%02u.dmp",
                          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            std::wstring dpath = g_plugin_dir + dname;
            HANDLE hf = CreateFileW(dpath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hf != INVALID_HANDLE_VALUE) {
                MINIDUMP_EX_INFO mei{GetCurrentThreadId(), ep, FALSE};
                // 0x00000000 (MiniDumpNormal) | 0x00000020 (WithUnloadedModules) | 0x00000800 (WithThreadInfo)
                BOOL ok = fn(GetCurrentProcess(), GetCurrentProcessId(), hf, 0x00000820, &mei, nullptr, nullptr);
                CloseHandle(hf);
                FILE* f2 = nullptr;
                if (_wfopen_s(&f2, g_log_path.c_str(), L"a") == 0 && f2) {
                    std::fprintf(f2, "  MINIDUMP: %s (ok=%d)\n", tfoc::cfg::wide_to_utf8(dpath).c_str(), ok ? 1 : 0);
                    std::fclose(f2);
                }
            }
        }
        FreeLibrary(dh);
    }
}

LONG WINAPI tfoc_crash_filter(EXCEPTION_POINTERS* ep) {
    static std::atomic<bool> in_crash{false};
    if (g_diag_log.load() && !in_crash.exchange(true)) {
        write_crash_dump_and_log(ep);
    }
    if (g_prev_ex_filter) return g_prev_ex_filter(ep);
    return EXCEPTION_CONTINUE_SEARCH;
}

void log_health_heartbeat() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
    ULONGLONG up_s = (GetTickCount64() - g_start_tick_ms.load()) / 1000ULL;
    HWND hw = g_game_hwnd.load();
    int hwnd_ok = (hw && IsWindow(hw)) ? 1 : 0;
    int fg = (hw && GetForegroundWindow() == hw) ? 1 : 0;
    asi_log("[HEALTH] up=%llus ws=%.1fMB priv=%.1fMB gobj=%d hwnd=%d fg=%d fps=%.1f dt=%.2fms tickCalls=%u/s",
            static_cast<unsigned long long>(up_s),
            pmc.WorkingSetSize / 1048576.0,
            pmc.PrivateUsage / 1048576.0,
            g_last_gobj_count.load(), hwnd_ok, fg,
            g_last_fps_x10.load() / 10.0,
            g_last_dt_x100.load() / 100.0,
            g_last_tick_cps.load());
}

void get_target_rect(HWND hwnd, int& x, int& y, int& w, int& h) {
    HMONITOR mon = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
                        : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        int mw = mi.rcMonitor.right - mi.rcMonitor.left;
        int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
        int cw = g_bl_width.load();
        int ch = g_bl_height.load();
        if (cw > 0 && ch > 0 && (cw < mw || ch < mh)) {
            w = cw;
            h = ch;
            x = mi.rcMonitor.left + (mw - w) / 2;
            y = mi.rcMonitor.top + (mh - h) / 2;
        } else {
            x = mi.rcMonitor.left;
            y = mi.rcMonitor.top;
            w = mw;
            h = mh;
        }
        return;
    }
    x = 0; y = 0;
    w = g_bl_width.load() > 0 ? g_bl_width.load() : GetSystemMetrics(SM_CXSCREEN);
    h = g_bl_height.load() > 0 ? g_bl_height.load() : GetSystemMetrics(SM_CYSCREEN);
}

bool is_game_window_class(LPCWSTR cls, LPCWSTR title) {
    if (cls && !IS_INTRESOURCE(cls)) {
        if (_wcsicmp(cls, L"LaunchUnrealUWindowsClient") == 0 || wcsstr(cls, L"Unreal") != nullptr) return true;
    }
    if (title && !IS_INTRESOURCE(title)) {
        if (wcsstr(title, L"Transformers") != nullptr || wcsstr(title, L"Fall of Cybertron") != nullptr) return true;
    }
    return false;
}

bool is_game_hwnd(HWND hwnd) {
    if (!hwnd) return false;
    if (hwnd == g_game_hwnd.load()) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return false;
    wchar_t cls[128]{}, title[256]{};
    GetClassNameW(hwnd, cls, 128);
    GetWindowTextW(hwnd, title, 256);
    if (is_game_window_class(cls, title)) {
        g_game_hwnd = hwnd;
        return true;
    }
    return false;
}

void apply_borderless_to_hwnd(HWND hwnd, const char* reason) {
    if (!g_borderless.load() || !hwnd || !IsWindow(hwnd)) return;
    bool is_watch = (reason && std::strcmp(reason, "watch") == 0);
    if (is_watch && g_borderless_watch_paused.load() && hwnd == g_watch_hwnd) return;
    if (g_in_hook.exchange(true)) return;

    LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    LONG exstyle = GetWindowLongW(hwnd, GWL_EXSTYLE);
    LONG new_style = (style & ~static_cast<LONG>(kBorderlessStrip)) | static_cast<LONG>(WS_POPUP);
    LONG new_exstyle = exstyle & ~static_cast<LONG>(kBorderlessExStrip);

    int x = 0, y = 0, w = 0, h = 0;
    get_target_rect(hwnd, x, y, w, h);

    RECT cur{};
    GetWindowRect(hwnd, &cur);
    bool style_changed = (new_style != style || new_exstyle != exstyle);
    bool rect_changed = (cur.left != x || cur.top != y || (cur.right - cur.left) != w || (cur.bottom - cur.top) != h);

    // Guard against endless WM/VM style-fight loops (e.g. Windows Sandbox restoring WS_CAPTION on 1280x720)
    // which cause visible window flashing and repeatedly cancel ESC pause menus.
    if (is_watch && style_changed && !rect_changed) {
        ULONGLONG now = GetTickCount64();
        if (hwnd != g_watch_hwnd || now - g_watch_window_ms > 15000ULL) {
            g_watch_hwnd = hwnd;
            g_watch_window_ms = now;
            g_watch_style_reverts = 1;
        } else {
            ++g_watch_style_reverts;
            if (g_watch_style_reverts > 3) {
                g_borderless_watch_paused = true;
                asi_log("Borderless watch paused (external style revert loop detected on hwnd=%p style=0x%08lX; keeping current style to prevent flicker/ESC flash)",
                        hwnd, style);
                g_in_hook = false;
                return;
            }
        }
    }

    if (style_changed) {
        if (g_orig_SetWindowLongW) {
            g_orig_SetWindowLongW(hwnd, GWL_STYLE, new_style);
            g_orig_SetWindowLongW(hwnd, GWL_EXSTYLE, new_exstyle);
        } else {
            SetWindowLongW(hwnd, GWL_STYLE, new_style);
            SetWindowLongW(hwnd, GWL_EXSTYLE, new_exstyle);
        }
    }
    if (style_changed || rect_changed) {
        UINT flags = SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
        if (g_orig_SetWindowPos) g_orig_SetWindowPos(hwnd, HWND_NOTOPMOST, x, y, w, h, flags);
        else SetWindowPos(hwnd, HWND_NOTOPMOST, x, y, w, h, flags);
        asi_log("Borderless applied (%s): hwnd=%p rect=(%d,%d %dx%d) style=0x%08lX->0x%08lX",
                reason, hwnd, x, y, w, h, style, new_style);
    }
    g_in_hook = false;
}

HWND WINAPI hook_CreateWindowExW(DWORD dwExStyle, LPCWSTR lpClassName, LPCWSTR lpWindowName, DWORD dwStyle,
                                 int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu,
                                 HINSTANCE hInstance, LPVOID lpParam) {
    bool match = g_borderless.load() && hWndParent == nullptr && is_game_window_class(lpClassName, lpWindowName);
    if (match) {
        dwStyle = (dwStyle & ~kBorderlessStrip) | WS_POPUP;
        dwExStyle &= ~kBorderlessExStrip;
        get_target_rect(nullptr, X, Y, nWidth, nHeight);
    }
    HWND hwnd = g_orig_CreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight,
                                       hWndParent, hMenu, hInstance, lpParam);
    if (match && hwnd) {
        g_game_hwnd = hwnd;
        asi_log("CreateWindowExW borderless: hwnd=%p (%dx%d at %d,%d)", hwnd, nWidth, nHeight, X, Y);
    }
    return hwnd;
}

HWND WINAPI hook_CreateWindowExA(DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName, DWORD dwStyle,
                                 int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu,
                                 HINSTANCE hInstance, LPVOID lpParam) {
    bool match = false;
    if (g_borderless.load() && hWndParent == nullptr) {
        if (lpClassName && !IS_INTRESOURCE(lpClassName) &&
            (_stricmp(lpClassName, "LaunchUnrealUWindowsClient") == 0 || strstr(lpClassName, "Unreal") != nullptr)) {
            match = true;
        }
        if (lpWindowName && !IS_INTRESOURCE(lpWindowName) &&
            (strstr(lpWindowName, "Transformers") != nullptr || strstr(lpWindowName, "Fall of Cybertron") != nullptr)) {
            match = true;
        }
    }
    if (match) {
        dwStyle = (dwStyle & ~kBorderlessStrip) | WS_POPUP;
        dwExStyle &= ~kBorderlessExStrip;
        get_target_rect(nullptr, X, Y, nWidth, nHeight);
    }
    HWND hwnd = g_orig_CreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight,
                                       hWndParent, hMenu, hInstance, lpParam);
    if (match && hwnd) {
        g_game_hwnd = hwnd;
        asi_log("CreateWindowExA borderless: hwnd=%p (%dx%d at %d,%d)", hwnd, nWidth, nHeight, X, Y);
    }
    return hwnd;
}

LONG WINAPI hook_SetWindowLongW(HWND hwnd, int nIndex, LONG dwNewLong) {
    if (g_borderless.load() && !g_in_hook.load() && is_game_hwnd(hwnd)) {
        if (nIndex == GWL_STYLE) dwNewLong = (dwNewLong & ~static_cast<LONG>(kBorderlessStrip)) | static_cast<LONG>(WS_POPUP);
        else if (nIndex == GWL_EXSTYLE) dwNewLong &= ~static_cast<LONG>(kBorderlessExStrip);
    }
    return g_orig_SetWindowLongW(hwnd, nIndex, dwNewLong);
}

LONG WINAPI hook_SetWindowLongA(HWND hwnd, int nIndex, LONG dwNewLong) {
    if (g_borderless.load() && !g_in_hook.load() && is_game_hwnd(hwnd)) {
        if (nIndex == GWL_STYLE) dwNewLong = (dwNewLong & ~static_cast<LONG>(kBorderlessStrip)) | static_cast<LONG>(WS_POPUP);
        else if (nIndex == GWL_EXSTYLE) dwNewLong &= ~static_cast<LONG>(kBorderlessExStrip);
    }
    return g_orig_SetWindowLongA(hwnd, nIndex, dwNewLong);
}

BOOL WINAPI hook_SetWindowPos(HWND hwnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy, UINT uFlags) {
    if (g_borderless.load() && !g_in_hook.load() && is_game_hwnd(hwnd) && !(uFlags & SWP_NOSIZE)) {
        get_target_rect(hwnd, X, Y, cx, cy);
        uFlags &= ~(SWP_NOMOVE | SWP_NOSIZE);
        if (hWndInsertAfter == HWND_TOPMOST) hWndInsertAfter = HWND_NOTOPMOST;
    }
    return g_orig_SetWindowPos(hwnd, hWndInsertAfter, X, Y, cx, cy, uFlags);
}

bool seh_read_f32(uintptr_t addr, float& out);
bool seh_write_f32(uintptr_t addr, float val);
bool seh_read_u32(uintptr_t addr, uint32_t& out);
bool seh_write_u32(uintptr_t addr, uint32_t val);
bool valid_ptr_aligned(uintptr_t p);
bool gname_at(uint32_t gn_data, uint32_t gn_num, uint32_t idx, char* dst, size_t max_len);

// Safe helper: mark friend online + playing + invited in OnlineSubsystemDemonware, then invoke JoinFriendGame
// Runs strictly on TFOC.exe's main game thread inside hook_GetMaxTickRate!
void seh_prepare_direct_join(uint64_t fuid, uint64_t sid, const char* fname) {
    __try {
        uint32_t gn_d = 0, gn_n = 0, go_d = 0, go_n = 0;
        if (!seh_read_u32(exe_va(kGNamesPtr), gn_d) || !seh_read_u32(exe_va(kGNamesPtr) + 4, gn_n) ||
            !seh_read_u32(exe_va(kGObjectsPtr), go_d) || !seh_read_u32(exe_va(kGObjectsPtr) + 4, go_n)) return;
        if (!valid_ptr_aligned(gn_d) || !valid_ptr_aligned(go_d) || go_n < 10000) return;

        uint32_t osd = 0;
        uint32_t fn_join_friend = 0;
        char nm[96]{};
        for (uint32_t i = 0; i < go_n; ++i) {
            uint32_t obj = 0;
            if (!seh_read_u32(go_d + i * 4, obj) || !valid_ptr_aligned(obj)) continue;
            uint32_t name_idx = 0;
            if (!seh_read_u32(obj + 0x20, name_idx)) continue;
            if (!gname_at(gn_d, gn_n, name_idx >> 14, nm, sizeof(nm))) continue;
            if (osd == 0 && std::strcmp(nm, "OnlineSubsystemDemonware") == 0) {
                uint32_t cls = 0;
                if (seh_read_u32(obj + 0x14, cls)) {
                    uint32_t cls_idx = cls & 0x1FFFu;
                    if (cls_idx != 0) osd = obj;
                }
            } else if (std::strcmp(nm, "JoinFriendGame") == 0) {
                fn_join_friend = obj;
            }
        }

        if (osd == 0) {
            for (uint32_t i = 0; i < go_n; ++i) {
                uint32_t obj = 0;
                if (!seh_read_u32(go_d + i * 4, obj) || !valid_ptr_aligned(obj)) continue;
                uint32_t obj_name_packed = 0;
                if (!seh_read_u32(obj + 0x20, obj_name_packed)) continue;
                if (!gname_at(gn_d, gn_n, obj_name_packed >> 14, nm, sizeof(nm))) continue;
                if (std::strstr(nm, "OnlineSubsystemDemonware") && !std::strstr(nm, "Default__")) {
                    uint32_t fl_num = 0, fl_max = 0;
                    if (seh_read_u32(obj + 0x29C, fl_num) && seh_read_u32(obj + 0x2A0, fl_max) && fl_num <= 256 && fl_max >= fl_num) {
                        osd = obj;
                        break;
                    }
                }
            }
        }

        if (osd == 0) {
            asi_log("[DIRECT_JOIN] OnlineSubsystemDemonware instance not found (friend=%s uid=%llu sid=%llu)",
                    fname, static_cast<unsigned long long>(fuid), static_cast<unsigned long long>(sid));
            return;
        }

        // 1) Mark friend online + playing + invited in UE3FriendsList (+0x298, stride 0x3C)
        uint32_t fl_data = *reinterpret_cast<uint32_t*>(osd + 0x298);
        int32_t  fl_num  = *reinterpret_cast<int32_t*>(osd + 0x29C);
        bool friend_found = false;
        if (valid_ptr_aligned(fl_data) && fl_num > 0 && fl_num <= 256) {
            for (int32_t i = 0; i < fl_num; ++i) {
                uint8_t* ent = reinterpret_cast<uint8_t*>(fl_data + i * 0x3C);
                uint64_t uid = *reinterpret_cast<uint64_t*>(ent);
                if (uid == fuid) {
                    *reinterpret_cast<uint32_t*>(ent + 0x38) |= 0x4Cu;
                    friend_found = true;
                    break;
                }
            }
        }

        // 2) Update RichPresenceMap (+0x2C0, stride 0x18) with (fuid, sid)
        uint32_t rp_data = *reinterpret_cast<uint32_t*>(osd + 0x2C0);
        int32_t  rp_num  = *reinterpret_cast<int32_t*>(osd + 0x2C4);
        bool rp_found = false;
        if (valid_ptr_aligned(rp_data) && rp_num > 0 && rp_num <= 256) {
            for (int32_t i = 0; i < rp_num; ++i) {
                uint8_t* ent = reinterpret_cast<uint8_t*>(rp_data + i * 0x18);
                uint64_t uid = *reinterpret_cast<uint64_t*>(ent);
                if (uid == fuid) {
                    uint32_t rp_obj = *reinterpret_cast<uint32_t*>(ent + 0x14);
                    if (valid_ptr_aligned(rp_obj)) {
                        *reinterpret_cast<uint64_t*>(rp_obj + 4) = sid;
                        rp_found = true;
                    }
                    break;
                }
            }
        }

        uint32_t vtbl = *reinterpret_cast<uint32_t*>(osd);
        asi_log("[DIRECT_JOIN] Ready osd=0x%08X vtbl=0x%08X fn=0x%08X friendFound=%d(flNum=%d) rpFound=%d(rpNum=%d) uid=%llu sid=%llu (%s)",
                osd, vtbl, fn_join_friend, friend_found ? 1 : 0, fl_num, rp_found ? 1 : 0, rp_num,
                static_cast<unsigned long long>(fuid), static_cast<unsigned long long>(sid), fname);

        if (valid_ptr_aligned(vtbl)) {
            uint32_t fn_118 = 0;
            if (seh_read_u32(vtbl + 0x118, fn_118)) {
                asi_log("[DIRECT_JOIN] osd->vtbl[0x118]=0x%08X", fn_118);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        asi_log("[DIRECT_JOIN] Exception caught safely while preparing direct join");
    }
}

void execute_pending_direct_join_on_game_thread() {
    if (!g_pending_direct_join.exchange(false)) return;
    if (!g_sha1_ok) return;

    uint64_t fuid = g_join_friend_uid.load();
    uint64_t sid = g_join_session_id.load();
    char fname[128]{};
    {
        std::lock_guard<std::mutex> lk(g_join_mu);
        std::strncpy(fname, g_join_friend_name.c_str(), sizeof(fname) - 1);
    }
    if (fuid == 0 || sid == 0) return;
    seh_prepare_direct_join(fuid, sid, fname);
}

float __fastcall hook_GetMaxTickRate(void* this_ptr, void*, float delta_time, int allow_smoothing) {
    execute_pending_direct_join_on_game_thread();
    {
        uint64_t c = ++g_tick_calls;
        if (delta_time > 0.0005f && delta_time < 0.5f) {
            g_dt_sum_us.fetch_add(static_cast<uint64_t>(delta_time * 1000000.0f));
            g_dt_cnt.fetch_add(1);
        }
        ULONGLONG now = GetTickCount64();
        ULONGLONG prev = g_tick_window_start.load();
        if (prev == 0) {
            g_tick_window_start = now;
        } else if (now - prev >= 10000) {
            if (g_tick_window_start.compare_exchange_strong(prev, now)) {
                double elapsed_s = static_cast<double>(now - prev) / 1000.0;
                uint64_t dt_us = g_dt_sum_us.exchange(0);
                uint64_t dt_n = g_dt_cnt.exchange(0);
                g_tick_calls = 0;
                double cps = (elapsed_s > 0.0) ? (static_cast<double>(c) / elapsed_s) : 0.0;
                double avg_dt_ms = (dt_n > 0) ? (static_cast<double>(dt_us) / static_cast<double>(dt_n) / 1000.0) : 0.0;
                double fps = (avg_dt_ms > 0.01) ? (1000.0 / avg_dt_ms) : cps;
                g_last_fps_x10 = static_cast<int>(fps * 10.0 + 0.5);
                g_last_dt_x100 = static_cast<int>(avg_dt_ms * 100.0 + 0.5);
                g_last_tick_cps = static_cast<uint32_t>(cps + 0.5);
                if (g_log_fps.load()) {
                    asi_log("Measured engine frame pacing: %.1f FPS (avg_dt=%.2fms, tickCalls=%.1f/s, target=%d)",
                            fps, avg_dt_ms, cps, g_target_fps.load());
                }
            }
        }
    }
    int fps = g_target_fps.load();
    if (fps < 0) return g_orig_GetMaxTickRate ? g_orig_GetMaxTickRate(this_ptr, delta_time, allow_smoothing) : 60.0f;
    if (fps == 0) return 0.0f; // Unlimited!
    return static_cast<float>(fps);
}

bool patch_iat(HMODULE mod, const char* dll_name, const char* func_name, void* new_fn, void** old_fn_out) {
    auto* base = reinterpret_cast<uint8_t*>(mod);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name; ++desc) {
        if (_stricmp(reinterpret_cast<const char*>(base + desc->Name), dll_name) != 0) continue;
        auto* ilt = reinterpret_cast<IMAGE_THUNK_DATA*>(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* iat = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        for (; ilt->u1.AddressOfData; ++ilt, ++iat) {
            if (IMAGE_SNAP_BY_ORDINAL(ilt->u1.Ordinal)) continue;
            auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + ilt->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(ibn->Name), func_name) == 0) {
                DWORD old_prot = 0;
                if (VirtualProtect(&iat->u1.Function, sizeof(void*), PAGE_READWRITE, &old_prot)) {
                    if (old_fn_out && !*old_fn_out) *old_fn_out = reinterpret_cast<void*>(iat->u1.Function);
                    iat->u1.Function = reinterpret_cast<ULONG_PTR>(new_fn);
                    VirtualProtect(&iat->u1.Function, sizeof(void*), old_prot, &old_prot);
                    return true;
                }
            }
        }
    }
    return false;
}

bool verify_exe_sha1() {
    wchar_t path[MAX_PATH * 2]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    HANDLE hf = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    uint8_t digest[20]{};
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA1_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
        uint8_t buf[65536];
        DWORD rd = 0;
        while (ReadFile(hf, buf, sizeof(buf), &rd, nullptr) && rd > 0) BCryptHashData(hHash, buf, rd, 0);
        BCryptFinishHash(hHash, digest, 20, 0);
        char hex[41]{};
        for (int i = 0; i < 20; ++i) std::snprintf(hex + i * 2, 3, "%02X", digest[i]);
        ok = (std::strcmp(hex, "8EEA849008624D203578A089240A71C6A903D322") == 0) ||
             (std::strcmp(hex, "237F8BBDB036E530721925092B7F206F480D315F") == 0) ||
             (std::strcmp(hex, "CCA0091812EAB1BA5E1247181EE28500B8035110") == 0);
        asi_log("TFOC.exe SHA1=%s match=%d base=0x%08X", hex, ok ? 1 : 0, static_cast<unsigned>(exe_va(kStaticImageBase)));
        BCryptDestroyHash(hHash);
    }
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    CloseHandle(hf);
    return ok;
}

bool install_fps_hook() {
    if (!g_sha1_ok) {
        asi_log("FPS hook skipped (SHA1 mismatch)");
        return false;
    }
    auto* slot = reinterpret_cast<uintptr_t*>(exe_va(kGEngineVtblTick));
    uintptr_t cur_slot = 0;
    __try {
        cur_slot = *slot;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        asi_log("FPS hook skipped (unreadable vtable slot %p)", slot);
        return false;
    }
    uintptr_t want_orig = exe_va(kOrigGetMaxTick);
    if (cur_slot != want_orig && cur_slot != reinterpret_cast<uintptr_t>(&hook_GetMaxTickRate)) {
        asi_log("FPS hook skipped (unexpected vtable slot value 0x%08X, expected 0x%08X)",
                static_cast<unsigned>(cur_slot), static_cast<unsigned>(want_orig));
        return false;
    }
    DWORD old_prot = 0;
    if (!VirtualProtect(slot, sizeof(uintptr_t), PAGE_READWRITE, &old_prot)) return false;
    g_orig_GetMaxTickRate = reinterpret_cast<FnGetMaxTickRate>(cur_slot);
    *slot = reinterpret_cast<uintptr_t>(&hook_GetMaxTickRate);
    VirtualProtect(slot, sizeof(uintptr_t), old_prot, &old_prot);
    asi_log("FPS unlock hook installed at GEngine::vtable[0x148] (base=0x%08X, target=%d, 0=unlimited)",
            static_cast<unsigned>(exe_va(kStaticImageBase)), g_target_fps.load());
    return true;
}

// Fix "Party Too Large: Deathmatch only supports a party size of 0. You have 1 players in your party."
// Verified TFOC.exe 0x005D5AA0 (single caller 0x005D0555): returns [settings+0x6C] or [settings+0x68]/div,
// returning 0 when both are unconfigured (cut playlists like DeathmatchPlaylistData).
int __fastcall hook_GetMaxPartySize(void* settings, void*) {
    if (settings) {
        int max_party = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(settings) + 0x6C);
        if (max_party > 0) return max_party;
        int num_pub = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(settings) + 0x68);
        if (num_pub > 0) {
            uint32_t flags = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(settings) + 0x10C);
            // Verified asm 0x005D5AA0: neg cl; sbb ecx,ecx; add ecx,2; idiv ecx -> cl==0 divides by 2, cl==1 divides by 1
            int res = num_pub / ((flags & 1u) ? 1 : 2);
            return res > 0 ? res : 1;
        }
    }
    return 12;
}

bool install_party_size_hook() {
    if (!g_sha1_ok) return false;
    uint8_t* fn = reinterpret_cast<uint8_t*>(exe_va(0x005D5AA0));
    static const uint8_t kExpected[7] = {0x8B, 0x41, 0x6C, 0x85, 0xC0, 0x7F, 0x20};
    if (std::memcmp(fn, kExpected, sizeof(kExpected)) != 0) {
        asi_log("PartySize hook skipped (unexpected bytes at 0x005D5AA0)");
        return false;
    }
    DWORD old_prot = 0;
    if (!VirtualProtect(fn, 5, PAGE_EXECUTE_READWRITE, &old_prot)) return false;
    int32_t rel = reinterpret_cast<uint8_t*>(&hook_GetMaxPartySize) - (fn + 5);
    fn[0] = 0xE9;
    std::memcpy(fn + 1, &rel, 4);
    VirtualProtect(fn, 5, old_prot, &old_prot);
    FlushInstructionCache(GetCurrentProcess(), fn, 5);
    asi_log("PartySize hook installed at 0x005D5AA0 (fixes Deathmatch 'party size of 0')");
    return true;
}

// Fix in-game Invite / Join Game failing synchronously with "Join Game Failed: The game is full or no longer available."
// Verified TFOC.exe 0x006A8D40 (single caller 0x00D7E067 RequestReservation):
//   Compares ActiveSessions[i]->GetBeaconId() (gs+0x78) == Target.GameSettings->+0xD8 (ext_u64_extra / beacon channel).
//   Because createSession uses channel 0, both sides hold 0 -> 0 == 0 falsely returns 1 ("already in this session")
//   and aborts reservation in ~2ms before sending ReservationRequest!
//   Also protects against comparing two uninitialized 0 IDs while preserving non-zero ID matching and ch=0 routing.
using FnIsAlreadyInSession = int(__thiscall*)(void*, void*);
FnIsAlreadyInSession g_orig_IsAlreadyInSession = nullptr;
uint8_t* g_is_already_tramp = nullptr;

int __fastcall hook_IsAlreadyInSession(void* this_ptr, void*, void* search_res) {
    uint64_t target_id = 0;
    __try {
        uintptr_t sr = reinterpret_cast<uintptr_t>(search_res);
        if (sr > 0x10000) {
            uintptr_t gs = *reinterpret_cast<uintptr_t*>(sr);
            if (gs > 0x10000) {
                target_id = *reinterpret_cast<uint64_t*>(gs + 0xD8);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    if (target_id == 0) {
        asi_log("[INV_FIX] IsAlreadyInSession(0x006A8D40) bypassed 0==0 false positive (sr=%p)", search_res);
        return 0;
    }
    int r = g_orig_IsAlreadyInSession ? g_orig_IsAlreadyInSession(this_ptr, search_res) : 0;
    asi_log("[INV_FIX] IsAlreadyInSession(0x006A8D40) target_id=0x%llX -> %d",
            static_cast<unsigned long long>(target_id), r);
    return r;
}

bool install_invite_fix_hook() {
    if (!g_sha1_ok) return false;
    uint8_t* fn = reinterpret_cast<uint8_t*>(exe_va(0x006A8D40));
    static const uint8_t kExpected[5] = {0x83, 0xEC, 0x08, 0x53, 0x57};
    if (std::memcmp(fn, kExpected, sizeof(kExpected)) != 0) {
        asi_log("InviteFix hook skipped (unexpected bytes at 0x006A8D40)");
        return false;
    }
    g_is_already_tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!g_is_already_tramp) return false;
    std::memcpy(g_is_already_tramp, fn, 5);
    g_is_already_tramp[5] = 0xE9;
    int32_t back_rel = static_cast<int32_t>((reinterpret_cast<uintptr_t>(fn) + 5) - (reinterpret_cast<uintptr_t>(g_is_already_tramp) + 10));
    std::memcpy(g_is_already_tramp + 6, &back_rel, 4);
    g_orig_IsAlreadyInSession = reinterpret_cast<FnIsAlreadyInSession>(g_is_already_tramp);
    FlushInstructionCache(GetCurrentProcess(), g_is_already_tramp, 16);

    DWORD old_prot = 0;
    if (!VirtualProtect(fn, 5, PAGE_EXECUTE_READWRITE, &old_prot)) return false;
    fn[0] = 0xE9;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&hook_IsAlreadyInSession) - (reinterpret_cast<uintptr_t>(fn) + 5));
    std::memcpy(fn + 1, &rel, 4);
    VirtualProtect(fn, 5, old_prot, &old_prot);
    FlushInstructionCache(GetCurrentProcess(), fn, 5);
    asi_log("InviteFix hook installed at 0x006A8D40 (fixes 0==0 false-positive 'game is full')");
    return true;
}

void patch_engine_smoothed_rates() {
    if (!g_sha1_ok) return;
    int fps = g_target_fps.load();
    if (fps < 0) return;
    float max_f = (fps == 0) ? 1000.0f : static_cast<float>(fps);
    int max_i = (fps == 0) ? 1000 : fps;

    __try {
        uintptr_t ge = *reinterpret_cast<uintptr_t*>(exe_va(kGEnginePtr));
        if (ge >= 0x10000 && ge < 0xFFF00000u && (ge & 3) == 0) {
            float cur_max = *reinterpret_cast<float*>(ge + kOffMaxSmoothed);
            int cur_i = *reinterpret_cast<int*>(ge + kOffMaxFpsInt);
            if (cur_max != max_f || cur_i != max_i) {
                *reinterpret_cast<float*>(ge + kOffMaxSmoothed) = max_f;
                *reinterpret_cast<float*>(ge + kOffMinSmoothed) = 15.0f;
                *reinterpret_cast<int*>(ge + kOffMaxFpsInt) = max_i;
                asi_log("Updated GEngine smoothed FPS cap: float %.1f->%.1f, int %d->%d",
                        cur_max, max_f, cur_i, max_i);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// ---------- High Moon UE3 safe memory helpers (byte-aligned GNames!) ----------
inline bool valid_ptr_aligned(uintptr_t p) {
    return p >= 0x10000 && p < 0xFFF00000u && (p & 3) == 0;
}
inline bool valid_ptr_byte(uintptr_t p) {
    return p >= 0x10000 && p < 0xFFF00000u;
}

bool seh_read_u32(uintptr_t addr, uint32_t& out) {
    __try {
        out = *reinterpret_cast<volatile uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_write_u32(uintptr_t addr, uint32_t val) {
    __try {
        *reinterpret_cast<volatile uint32_t*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_read_f32(uintptr_t addr, float& out) {
    __try {
        out = *reinterpret_cast<volatile float*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_write_f32(uintptr_t addr, float val) {
    __try {
        *reinterpret_cast<volatile float*>(addr) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_read_name_raw(uintptr_t entry, char* dst, size_t max_len) {
    __try {
        const char* src = reinterpret_cast<const char*>(entry + 8);
        size_t i = 0;
        for (; i + 1 < max_len; ++i) {
            char c = src[i];
            dst[i] = c;
            if (c == '\0') return true;
        }
        dst[max_len - 1] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        dst[0] = '\0';
        return false;
    }
}

bool gname_at(uint32_t gn_data, uint32_t gn_num, uint32_t idx, char* dst, size_t max_len) {
    dst[0] = '\0';
    if (idx >= gn_num) return false;
    uint32_t entry = 0;
    if (!seh_read_u32(gn_data + idx * 4, entry) || !valid_ptr_byte(entry)) return false;
    return seh_read_name_raw(entry, dst, max_len);
}

bool seh_fix_mouse_y_kbd_bind(uintptr_t kbd_tarray_addr, uint32_t gn_data, uint32_t gn_num) {
    bool changed = false;
    __try {
        uint32_t data = *reinterpret_cast<uint32_t*>(kbd_tarray_addr);
        uint32_t num  = *reinterpret_cast<uint32_t*>(kbd_tarray_addr + 4);
        if (!valid_ptr_aligned(data) || num == 0 || num > 256) return false;
        for (uint32_t i = 0; i < num; ++i) {
            uintptr_t ent = data + i * 20; // Verified stride=0x14 (20 bytes)
            uint32_t packed = *reinterpret_cast<uint32_t*>(ent);
            char knm[64]{};
            if (!gname_at(gn_data, gn_num, packed >> 14, knm, sizeof(knm))) continue;
            if (_stricmp(knm, "MouseY") != 0) continue;
            uintptr_t str_ptr = *reinterpret_cast<uint32_t*>(ent + 4);
            uint32_t str_num  = *reinterpret_cast<uint32_t*>(ent + 8);
            if (!valid_ptr_byte(str_ptr) || str_num < 16 || str_num > 256) continue;
            wchar_t* ws = reinterpret_cast<wchar_t*>(str_ptr);
            wchar_t* hit = wcsstr(ws, L" | Axis aTurn");
            if (!hit) continue;
            size_t new_len = static_cast<size_t>(hit - ws);
            hit[0] = L'\0';
            *reinterpret_cast<uint32_t*>(ent + 8) = static_cast<uint32_t>(new_len + 1);
            changed = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return changed;
}

const std::unordered_set<std::string>& dlc_item_names() {
    static const std::unordered_set<std::string> s = {
        // 92 verified DLC customization sections from TransCustomization.ini
        "ScoutArmorSet7", "ScoutArmLo7", "ScoutArmUp7", "ScoutChest7", "ScoutHead7", "ScoutLegs7", "ScoutWheels7",
        "ScoutArmorSet13", "ScoutArmLo13", "ScoutArmUp13", "ScoutChest13", "ScoutHead13", "ScoutLegs13",
        "ScientistArmorSet6", "ScientistArmLo6", "ScientistArmUp6", "ScientistChest6", "ScientistHead6", "ScientistLegs6", "ScientistWings6",
        "ScientistArmorSet11", "ScientistArmLo11", "ScientistArmUp11", "ScientistChest11", "ScientistHead11", "ScientistLegs11",
        "ScientistArmorSet12", "ScientistArmLo12", "ScientistArmUp12", "ScientistChest12", "ScientistHead12", "ScientistLegs12",
        "ScientistArmorSet13", "ScientistArmLo13", "ScientistArmUp13", "ScientistChest13", "ScientistHead13", "ScientistLegs13",
        "LeaderArmorSet5", "LeaderArmLo5", "LeaderArmUp5", "LeaderChest5", "LeaderHead5", "LeaderLegs5", "LeaderWheels5",
        "LeaderArmorSet12", "LeaderArmLo12", "LeaderArmUp12", "LeaderChest12", "LeaderHead12", "LeaderLegs12", "LeaderWheels12",
        "LeaderArmorSet13", "LeaderArmLo13", "LeaderArmUp13", "LeaderChest13", "LeaderHead13", "LeaderLegs13", "LeaderWheels13",
        "LeaderArmorSet14", "LeaderArmLo14", "LeaderArmUp14", "LeaderChest14", "LeaderHead14", "LeaderLegs14", "LeaderWheels14",
        "LeaderArmorSet15", "LeaderArmLo15", "LeaderArmUp15", "LeaderChest15", "LeaderHead15", "LeaderLegs15",
        "SoldierArmorSet6", "SoldierArmLo6", "SoldierArmUp6", "SoldierChest6", "SoldierHead6", "SoldierLegs6", "SoldierCannon6",
        "SoldierArmorSet12", "SoldierArmLo12", "SoldierArmUp12", "SoldierChest12", "SoldierHead12", "SoldierLegs12", "SoldierCannon12",
        "SoldierArmorSet14", "SoldierArmLo14", "SoldierArmUp14", "SoldierChest14", "SoldierHead14", "SoldierLegs14",
        // 2 verified DLC weapons from TransWeapons.ini
        "ShockwaveGun", "RetroScopedPistol"
    };
    return s;
}

const std::unordered_set<std::string>& dlc_alt_char_maps() {
    static const std::unordered_set<std::string> s = {
        "L02a_DefendTheArk_BASE_m", "L02b_DestroyAllMortars_BASE_m",
        "L04c_FlyingFortress_BASE_m", "L09_FinalFight_BASE_m"
    };
    return s;
}

void patch_texture_pool_global() {
    int mb = g_texture_pool_mb.load();
    if (mb <= 0) return;
    if (mb < 256) mb = 256;
    if (mb > 1536) mb = 1536; // Safe ceiling inside 32-bit 4GB LAA address space
    uint32_t want = static_cast<uint32_t>(mb) << 20;
    uint32_t cur = 0;
    if (seh_read_u32(exe_va(kTexPoolBytesAddr), cur) && cur > 0 && cur != want) {
        if (seh_write_u32(exe_va(kTexPoolBytesAddr), want)) {
            asi_log("Updated TextureStreaming PoolSize: %u MB -> %d MB", cur >> 20, mb);
        }
    }
}

bool seh_zero_slot_levels(uintptr_t cust_obj) {
    bool changed = false;
    __try {
        uint32_t data = *reinterpret_cast<uint32_t*>(cust_obj + kOffSlotLevelsArr);
        uint32_t num  = *reinterpret_cast<uint32_t*>(cust_obj + kOffSlotLevelsArr + 4);
        uint32_t max  = *reinterpret_cast<uint32_t*>(cust_obj + kOffSlotLevelsArr + 8);
        if (!valid_ptr_aligned(data) || num == 0 || num > 16 || max < num) return false;
        int32_t* elems = reinterpret_cast<int32_t*>(data);
        for (uint32_t i = 0; i < num; ++i) {
            if (elems[i] != 0) {
                elems[i] = 0;
                changed = true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return changed;
}

bool patch_rb_deadband_obj(uintptr_t obj) {
    float want = g_min_dist_rb_corr.load();
    if (want <= 0.0f) return false;
    if (want > 10.0f) want = 10.0f;
    float cur = 0.0f;
    if (!seh_read_f32(obj + kOffActorNetRBCorr, cur)) return false;
    if (std::fabs(cur) <= 1e-4f || (cur > 0.0f && cur < want && cur <= 10.0f)) {
        return seh_write_f32(obj + kOffActorNetRBCorr, want);
    }
    return false;
}

bool patch_saved_move_obj(uintptr_t obj) {
    // Verified Coalesced.ini [TransContent.TnSavedMove]: 0.1, 10, 0.8, 90, 0.5, 25
    // Live MP probe showed Default__TnSavedMove and instance both had all 0.0f!
    // Apply conservative slightly smoothed tolerances when empty (0.0) or tighter.
    static constexpr float kWant[6] = {0.15f, 12.0f, 0.85f, 90.0f, 0.55f, 28.0f};
    bool changed = false;
    for (uint32_t i = 0; i < 6; ++i) {
        float cur = -1.0f;
        if (seh_read_f32(obj + kOffSavedMoveTol + i * 4, cur) && cur >= 0.0f && cur <= 180.0f && cur < kWant[i] - 1e-4f) {
            if (seh_write_f32(obj + kOffSavedMoveTol + i * 4, kWant[i])) changed = true;
        }
    }
    return changed;
}

bool patch_auto_move_dt_obj(uintptr_t obj) {
    float want = g_max_auto_move_dt.load();
    if (want <= 0.0f) return false;
    if (want < 0.037f) want = 0.037f;
    if (want > 0.083f) want = 0.083f;
    float cur = 0.0f;
    if (seh_read_f32(obj + kOffPCMaxAutoDt, cur) && cur >= 0.02f && cur <= 0.10f && cur < want - 1e-4f) {
        return seh_write_f32(obj + kOffPCMaxAutoDt, want);
    }
    return false;
}

bool patch_world_info_physics(uintptr_t wi) {
    bool changed = false;
    float max_dt = g_max_phys_dt.load();
    if (max_dt > 0.0f) {
        if (max_dt < 0.01f) max_dt = 0.01f;
        if (max_dt > 0.333333f) max_dt = 0.333333f;
        float cur = 0.0f;
        if (seh_read_f32(wi + kOffWIMaxPhysDt, cur) && cur > 0.005f && cur <= 1.0f && std::fabs(cur - max_dt) > 1e-4f) {
            if (seh_write_f32(wi + kOffWIMaxPhysDt, max_dt)) changed = true;
        }
    }
    int prate = g_phys_fixed_rate.load();
    if (prate >= 30 && prate <= 240) {
        uint32_t fixed_flag = 0;
        float cur_step = 0.0f;
        uint32_t cur_sub = 0;
        if (seh_read_u32(wi + kOffWIPSTFixed, fixed_flag) && fixed_flag == 1 &&
            seh_read_f32(wi + kOffWIPSTStep, cur_step) && cur_step > 0.002f && cur_step < 0.1f &&
            seh_read_u32(wi + kOffWIPSTMaxSub, cur_sub) && cur_sub >= 1 && cur_sub <= 32) {
            float want_step = 1.0f / static_cast<float>(prate);
            float clamp_dt = (max_dt > 0.0f) ? max_dt : 0.083333f;
            uint32_t want_sub = static_cast<uint32_t>(std::ceil(clamp_dt * static_cast<float>(prate)));
            if (want_sub < 5) want_sub = 5;
            if (want_sub > 12) want_sub = 12;
            if (std::fabs(cur_step - want_step) > 1e-5f) {
                seh_write_f32(wi + kOffWIPSTStep, want_step);
                changed = true;
            }
            if (cur_sub != want_sub) {
                seh_write_u32(wi + kOffWIPSTMaxSub, want_sub);
                changed = true;
            }
        }
    }
    return changed;
}

bool patch_net_driver_obj(uintptr_t obj, bool is_tdw) {
    bool changed = false;
    int max_cli = g_max_client_rate.load();
    int max_inet = g_max_inet_rate.load();
    int tick_rate = g_net_server_tick.load();
    float tmo = g_conn_timeout.load();

    uint32_t cur = 0;
    if (max_cli > 0 && seh_read_u32(obj + kOffNetMaxCliRate, cur) && static_cast<int>(cur) != max_cli && cur >= 1000 && cur <= 1000000) {
        if (seh_write_u32(obj + kOffNetMaxCliRate, static_cast<uint32_t>(max_cli))) changed = true;
    }
    if (max_inet > 0 && seh_read_u32(obj + kOffNetMaxInetRate, cur) && static_cast<int>(cur) != max_inet && cur >= 1000 && cur <= 1000000) {
        if (seh_write_u32(obj + kOffNetMaxInetRate, static_cast<uint32_t>(max_inet))) changed = true;
    }
    if (tick_rate >= 15 && tick_rate <= 120 && seh_read_u32(obj + kOffNetSrvTickRate, cur) && static_cast<int>(cur) != tick_rate && cur >= 10 && cur <= 240) {
        if (seh_write_u32(obj + kOffNetSrvTickRate, static_cast<uint32_t>(tick_rate))) changed = true;
    }
    if (is_tdw && tmo >= 5.0f && tmo <= 120.0f) {
        float cur_tmo = 0.0f;
        if (seh_read_f32(obj + kOffNetConnTimeout, cur_tmo) && cur_tmo >= 1.0f && cur_tmo < tmo && std::fabs(cur_tmo - tmo) > 0.01f) {
            if (seh_write_f32(obj + kOffNetConnTimeout, tmo)) changed = true;
        }
    }
    return changed;
}

bool patch_game_info_obj(uintptr_t obj) {
    // Double guard: only touch genuine GameInfo subclasses (slack ~ 1.35f, total_bw in sane range).
    // IMPORTANT: Never touch MaxTimeMargin (+0x2B0 = 0.0f); CheckSpeedHack @ 0x00BAD2A0 returns 1 (disabled) when <= 0.0f!
    float slack = 0.0f;
    uint32_t cur_tot = 0, cur_min = 0, cur_max = 0, cur_adj = 0;
    if (!seh_read_f32(obj + kOffGITimeSlack, slack) || slack < 0.5f || slack > 5.0f) return false;
    if (!seh_read_u32(obj + kOffGITotalNetBW, cur_tot) || cur_tot < 1000 || cur_tot > 10000000) return false;
    if (!seh_read_u32(obj + kOffGIMinDynBW, cur_min) || cur_min < 500 || cur_min > 1000000) return false;
    if (!seh_read_u32(obj + kOffGIMaxDynBW, cur_max) || cur_max < 1000 || cur_max > 1000000) return false;

    bool changed = false;
    int want_tot = g_total_net_bw.load();
    int want_min = g_min_dyn_bw.load();
    int want_max = g_max_dyn_bw.load();
    if (want_tot > 0 && static_cast<int>(cur_tot) != want_tot) {
        if (seh_write_u32(obj + kOffGITotalNetBW, static_cast<uint32_t>(want_tot))) changed = true;
    }
    if (want_min > 0 && static_cast<int>(cur_min) != want_min) {
        if (seh_write_u32(obj + kOffGIMinDynBW, static_cast<uint32_t>(want_min))) changed = true;
    }
    if (want_max > 0 && static_cast<int>(cur_max) != want_max) {
        if (seh_write_u32(obj + kOffGIMaxDynBW, static_cast<uint32_t>(want_max))) changed = true;
    }
    if (want_max > 0 && seh_read_u32(obj + kOffGIAdjNetSpeed, cur_adj) && cur_adj > 0 && static_cast<int>(cur_adj) < want_max) {
        if (seh_write_u32(obj + kOffGIAdjNetSpeed, static_cast<uint32_t>(want_max))) changed = true;
    }
    return changed;
}

bool is_game_info_name(const char* nm) {
    return std::strcmp(nm, "Default__GameInfo") == 0 ||
           std::strcmp(nm, "TnSurvivalGame") == 0 ||
           std::strcmp(nm, "TnVersusGame") == 0 ||
           std::strcmp(nm, "TnFreeForAllGame") == 0 ||
           std::strcmp(nm, "TnHeadHunterGame") == 0 ||
           std::strcmp(nm, "TnCampaignGame") == 0 ||
           std::strcmp(nm, "TnCampaignGameSolo") == 0 ||
           std::strcmp(nm, "TnMultiplayerGame") == 0 ||
           std::strcmp(nm, "TnTeamGame") == 0 ||
           std::strcmp(nm, "TnDOMGame") == 0 ||
           std::strcmp(nm, "TnCTFGame") == 0 ||
           std::strcmp(nm, "TnHHGame") == 0;
}

void patch_live_player_input() {
    uint32_t ge = 0;
    if (!seh_read_u32(exe_va(kGEnginePtr), ge) || !valid_ptr_aligned(ge)) return;
    uint32_t gp_data = 0, gp_num = 0;
    if (!seh_read_u32(ge + kOffGamePlayers, gp_data) || !seh_read_u32(ge + kOffGamePlayers + 4, gp_num)) return;
    if (!valid_ptr_aligned(gp_data) || gp_num == 0) return;
    uint32_t lp = 0, pc = 0, pi = 0;
    if (!seh_read_u32(gp_data, lp) || !valid_ptr_aligned(lp)) return;
    if (g_unlock_all_prog.load()) {
        uint32_t cust = 0;
        if (seh_read_u32(lp + kOffLPCharCustData, cust) && valid_ptr_aligned(cust)) {
            if (seh_zero_slot_levels(cust)) {
                ++g_total_slots_unlocked;
                asi_log("Unlocked custom character slots on live TnLocalPlayer._CustomCharacterData @0x%08X", cust);
            }
        }
    }
    if (!seh_read_u32(lp + kOffPlayerActor, pc) || !valid_ptr_aligned(pc)) return;
    if (g_opt_netcode.load() && g_disable_dyn_netspeed.load()) {
        uint32_t pcf = 0;
        if (seh_read_u32(pc + kOffPCBFlags, pcf) && (pcf & kMaskDynNetSpeed)) {
            if (seh_write_u32(pc + kOffPCBFlags, pcf & ~kMaskDynNetSpeed)) {
                ++g_total_dyn_ns;
                asi_log("Cleared bDynamicNetSpeed on live PlayerController @0x%08X", pc);
            }
        }
    }
    if (g_opt_netcode.load() && g_max_auto_move_dt.load() > 0.0f) {
        if (patch_auto_move_dt_obj(pc)) {
            ++g_total_auto_move;
            asi_log("Updated MaxAutonomousMoveDeltaTime=%.3f on live PlayerController @0x%08X", g_max_auto_move_dt.load(), pc);
        }
    }
    if (g_min_dist_rb_corr.load() > 0.0f) {
        uint32_t pawn = 0;
        if (seh_read_u32(pc + kOffCtrlPawn, pawn) && valid_ptr_aligned(pawn)) {
            if (patch_rb_deadband_obj(pawn)) {
                ++g_total_rb_deadband;
                asi_log("Set MinDistForNetRBCorrection=%.2f on live Pawn @0x%08X", g_min_dist_rb_corr.load(), pawn);
            }
        }
    }
    uint32_t wi = 0;
    if (seh_read_u32(pc + kOffPCWorldInfo, wi) && valid_ptr_aligned(wi)) {
        g_last_wi = wi;
        if (patch_world_info_physics(wi)) {
            ++g_total_phys_dt;
            asi_log("Updated live WorldInfo physics timing @0x%08X (maxPhysDt=%.4f fixedRate=%d)",
                    wi, g_max_phys_dt.load(), g_phys_fixed_rate.load());
        }
    }
    if (!seh_read_u32(pc + kOffPCPlayerInput, pi) || !valid_ptr_aligned(pi)) return;

    if (g_disable_mouse_smooth.load()) {
        uint32_t fl = 0;
        if (seh_read_u32(pi + kOffPIFlags, fl) && (fl & kMaskMouseSmooth)) {
            seh_write_u32(pi + kOffPIFlags, fl & ~kMaskMouseSmooth);
            asi_log("Cleared bEnableMouseSmoothing on live PlayerInput @0x%08X", pi);
        }
    }
    if (g_fix_mouse_y_bind.load()) {
        uint32_t gn_d = 0, gn_n = 0;
        if (seh_read_u32(exe_va(kGNamesPtr), gn_d) && seh_read_u32(exe_va(kGNamesPtr) + 4, gn_n) && valid_ptr_aligned(gn_d) && gn_n > 1000) {
            if (seh_fix_mouse_y_kbd_bind(pi + kOffKbdBindings, gn_d, gn_n)) {
                asi_log("Fixed MouseY KbdBindings (removed '| Axis aTurn') on live PlayerInput @0x%08X", pi);
            }
        }
    }
}

void scan_and_patch_gobjects() {
    if (!g_sha1_ok) return;
    uint32_t gn_d = 0, gn_n = 0, go_d = 0, go_n = 0;
    if (!seh_read_u32(exe_va(kGNamesPtr), gn_d) || !seh_read_u32(exe_va(kGNamesPtr) + 4, gn_n)) return;
    if (!seh_read_u32(exe_va(kGObjectsPtr), go_d) || !seh_read_u32(exe_va(kGObjectsPtr) + 4, go_n)) return;
    if (!valid_ptr_aligned(gn_d) || !valid_ptr_aligned(go_d) || go_n < 50000 || gn_n < 10000) return;

    patch_texture_pool_global();
    uint32_t prev_wi = g_last_wi.load();
    patch_live_player_input();
    bool wi_changed = (g_last_wi.load() != prev_wi);

    int prev_n = g_last_gobj_count.load();
    if (static_cast<int>(go_n) == prev_n && !wi_changed && g_logged_cdo_fixes.load()) return;
    g_last_gobj_count = static_cast<int>(go_n);

    bool do_ms = g_disable_mouse_smooth.load();
    bool do_my = g_fix_mouse_y_bind.load();
    float ui_dz = g_ui_joystick_dz.load();
    bool do_tel = g_disable_telemetry.load();
    bool do_fast = g_fast_teletraan_ui.load();
    bool do_dlc = g_unlock_all_dlc.load();
    bool do_prog = g_unlock_all_prog.load();
    bool do_store = g_unlock_store_prog.load();
    bool do_pl = g_unlock_hidden_playlists.load();
    bool do_net = g_opt_netcode.load();
    bool do_dyn_ns = do_net && g_disable_dyn_netspeed.load();

    int dlc_cnt = 0, prog_cnt = 0, lvl_cnt = 0, pl_cnt = 0, pl_fix_cnt = 0, min_req_cnt = 0, bh_off_cnt = 0, store_cnt = 0, ms_cnt = 0, my_cnt = 0;
    int min_req = g_min_req_players.load();
    bool no_best_host = g_disable_lobby_best_host.load();
    int dz_cnt = 0, tel_cnt = 0, fast_cnt = 0, slot_cnt = 0, lobby_cnt = 0;
    int net_cnt = 0, gi_cnt = 0, dns_cnt = 0, pdt_cnt = 0;
    int am_cnt = 0, sm_cnt = 0, rb_cnt = 0;
    bool do_sm = do_net && g_move_combine_tune.load();
    bool do_am = do_net && g_max_auto_move_dt.load() > 0.0f;
    bool do_rb = g_min_dist_rb_corr.load() > 0.0f;

    // Resolve GName indices for DM and KOTH once for cut-playlist metadata repair
    uint32_t fn_dm = g_fname_dm.load();
    uint32_t fn_koth = g_fname_koth.load();
    if (do_pl && (fn_dm == 0 || fn_koth == 0)) {
        char gnb[32]{};
        for (uint32_t gi = 0; gi < gn_n && (fn_dm == 0 || fn_koth == 0); ++gi) {
            if (!gname_at(gn_d, gn_n, gi, gnb, sizeof(gnb))) continue;
            if (fn_dm == 0 && std::strcmp(gnb, "DM") == 0) fn_dm = (gi << 14);
            else if (fn_koth == 0 && std::strcmp(gnb, "KOTH") == 0) fn_koth = (gi << 14);
        }
        if (fn_dm) g_fname_dm = fn_dm;
        if (fn_koth) g_fname_koth = fn_koth;
    }

    const auto& dlc_set = dlc_item_names();
    const auto& lvl_set = dlc_alt_char_maps();
    char nm[96]{};

    for (uint32_t i = 0; i < go_n; ++i) {
        uint32_t obj = 0;
        if (!seh_read_u32(go_d + i * 4, obj) || !valid_ptr_aligned(obj)) continue;
        uint32_t packed = 0;
        if (!seh_read_u32(obj + 4, packed)) continue;
        if (!gname_at(gn_d, gn_n, packed >> 14, nm, sizeof(nm)) || nm[0] == '\0') continue;

        uint32_t vt = 0;
        if (!seh_read_u32(obj, vt)) continue;

        if (do_ms && (std::strcmp(nm, "Default__PlayerInput") == 0 ||
                      std::strcmp(nm, "Default__HmPlayerInput") == 0 ||
                      std::strcmp(nm, "Default__TnPlayerInput") == 0)) {
            uint32_t fl = 0;
            if (seh_read_u32(obj + kOffPIFlags, fl) && (fl & kMaskMouseSmooth)) {
                seh_write_u32(obj + kOffPIFlags, fl & ~kMaskMouseSmooth);
                ++ms_cnt;
            }
        }
        if (do_my && std::strcmp(nm, "Default__TnPlayerInput") == 0) {
            if (seh_fix_mouse_y_kbd_bind(obj + kOffKbdBindings, gn_d, gn_n)) ++my_cnt;
        }
        if (ui_dz > 0.0f && std::strcmp(nm, "Default__UIInteraction") == 0) {
            float cur = 0.0f;
            if (seh_read_f32(obj + kOffUIDeadZone, cur) && cur > 0.5f && cur != ui_dz) {
                seh_write_f32(obj + kOffUIDeadZone, ui_dz);
                ++dz_cnt;
            }
        }
        if (do_tel && std::strcmp(nm, "Default__HmStatisticsPublisherHttp") == 0) {
            uint32_t en = 0;
            if (seh_read_u32(obj + kOffPubHttpEnabled, en) && en == 1) {
                seh_write_u32(obj + kOffPubHttpEnabled, 0);
                ++tel_cnt;
            }
        }
        if (do_fast && (std::strcmp(nm, "Default__TnLoadProfileStatusMessageBox") == 0 ||
                        std::strcmp(nm, "TnLoadProfileStatusMessageBox") == 0)) {
            float cur = 0.0f;
            if (seh_read_f32(obj + kOffMinDuration, cur) && cur > 0.01f) {
                seh_write_f32(obj + kOffMinDuration, 0.0f);
                ++fast_cnt;
            }
        }
        if (do_fast && (std::strcmp(nm, "Default__TnOnlineStatusMessageBox") == 0 ||
                        std::strcmp(nm, "TnOnlineStatusMessageBox") == 0)) {
            float s1 = 0.0f, s2 = 0.0f;
            if (seh_read_f32(obj + kOffSecLoginTmo, s1) && s1 > 3.5f) {
                seh_write_f32(obj + kOffSecLoginTmo, 3.0f);
                ++fast_cnt;
            }
            if (seh_read_f32(obj + kOffOnlineTmo, s2) && s2 > 3.5f) {
                seh_write_f32(obj + kOffOnlineTmo, 3.0f);
                ++fast_cnt;
            }
        }
        if (do_fast && (std::strcmp(nm, "Default__DemonwareLobbyService") == 0 ||
                        std::strcmp(nm, "DemonwareLobbyService") == 0)) {
            float dly = 0.0f, rec = 0.0f, tmo = 0.0f;
            uint32_t bw = 0;
            if (seh_read_f32(obj + kOffDelayNextLogin, dly) && dly > 0.01f) {
                seh_write_f32(obj + kOffDelayNextLogin, 0.0f);
                ++fast_cnt;
            }
            if (seh_read_f32(obj + kOffMaxReconnect, rec) && rec > 2.5f) {
                seh_write_f32(obj + kOffMaxReconnect, 2.0f);
                ++fast_cnt;
            }
            if (seh_read_u32(obj + kOffBwTestFlags, bw) && (bw & 1u)) {
                seh_write_u32(obj + kOffBwTestFlags, bw & ~1u);
                ++fast_cnt;
            }
            if (seh_read_f32(obj + kOffCheckConnTmo, tmo) && tmo > 2.5f) {
                seh_write_f32(obj + kOffCheckConnTmo, 2.0f);
                ++fast_cnt;
            }
        }
        if (do_fast && vt != exe_va(0x01723070) &&
            (std::strcmp(nm, "Default__TnLobbyGameBase") == 0 ||
             std::strcmp(nm, "TnLobbyGameBase") == 0)) {
            float min_wait = 0.0f, cancel_dly = 0.0f;
            if (seh_read_f32(obj + kOffLobbyMinAsync, min_wait) && min_wait > 0.01f) {
                seh_write_f32(obj + kOffLobbyMinAsync, 0.0f);
                ++lobby_cnt;
            }
            if (seh_read_f32(obj + kOffLobbyCancelDly, cancel_dly) && cancel_dly > 2.5f) {
                seh_write_f32(obj + kOffLobbyCancelDly, 2.0f);
                ++lobby_cnt;
            }
        }
        if (do_prog && vt != exe_va(0x01723070) &&
            (std::strcmp(nm, "Default__TnCharacterCustomizationData") == 0 ||
             std::strcmp(nm, "TnCharacterCustomizationData") == 0)) {
            if (seh_zero_slot_levels(obj)) ++slot_cnt;
        }
        if (do_net && vt != exe_va(0x01723070)) {
            bool is_tdw = (std::strcmp(nm, "Default__TDwNetDriver") == 0 || std::strcmp(nm, "TDwNetDriver") == 0);
            bool is_tcp = (std::strcmp(nm, "Default__TcpNetDriver") == 0 || std::strcmp(nm, "TcpNetDriver") == 0);
            if (is_tdw || is_tcp) {
                if (patch_net_driver_obj(obj, is_tdw)) ++net_cnt;
            }
            if (vt != exe_va(0x0176EDF8) && vt != exe_va(0x0176F0E8) && is_game_info_name(nm)) {
                if (patch_game_info_obj(obj)) ++gi_cnt;
            }
        }
        if ((do_dyn_ns || do_am) && vt != exe_va(0x01723070) &&
            (std::strcmp(nm, "Default__PlayerController") == 0 ||
             std::strcmp(nm, "Default__TnPlayerController") == 0 ||
             std::strcmp(nm, "Default__TnPlayerControllerCampaign") == 0 ||
             std::strcmp(nm, "Default__TnPlayerControllerMultiplayer") == 0 ||
             std::strcmp(nm, "Default__TnPlayerControllerSurvival") == 0)) {
            if (do_dyn_ns) {
                uint32_t pcf = 0;
                if (seh_read_u32(obj + kOffPCBFlags, pcf) && (pcf & kMaskDynNetSpeed)) {
                    if (seh_write_u32(obj + kOffPCBFlags, pcf & ~kMaskDynNetSpeed)) ++dns_cnt;
                }
            }
            if (do_am && patch_auto_move_dt_obj(obj)) ++am_cnt;
        }
        if (do_sm && vt != exe_va(0x01723070) &&
            (std::strcmp(nm, "Default__TnSavedMove") == 0 || std::strcmp(nm, "TnSavedMove") == 0)) {
            if (patch_saved_move_obj(obj)) ++sm_cnt;
        }
        if (do_rb && vt != exe_va(0x01723070) &&
            (std::strcmp(nm, "Default__Actor") == 0 ||
             std::strcmp(nm, "Default__Pawn") == 0 ||
             std::strcmp(nm, "Default__TnPawn") == 0 ||
             std::strcmp(nm, "Default__TnPlayerPawn") == 0 ||
             std::strcmp(nm, "Default__KActor") == 0 ||
             std::strcmp(nm, "Default__SVehicle") == 0)) {
            if (patch_rb_deadband_obj(obj)) ++rb_cnt;
        }
        if ((g_max_phys_dt.load() > 0.0f || g_phys_fixed_rate.load() >= 30) && vt != exe_va(0x01723070) &&
            (std::strcmp(nm, "Default__WorldInfo") == 0 || std::strcmp(nm, "TnWorldInfo") == 0)) {
            if (patch_world_info_physics(obj)) ++pdt_cnt;
        }
        if (do_store && std::strcmp(nm, "Default__TnProfileSettings") == 0) {
            uint32_t fl = 0;
            if (seh_read_u32(obj + kOffDevStoreFlags, fl) && !(fl & kMaskDevStore)) {
                seh_write_u32(obj + kOffDevStoreFlags, fl | kMaskDevStore);
                ++store_cnt;
            }
        }
        if (vt == exe_va(kVtDataProvider)) {
            uint32_t itbl = 0;
            bool is_char_opt = seh_read_u32(obj + 0x10, itbl) &&
                (itbl == exe_va(kItblCharOpt1) || itbl == exe_va(kItblCharOpt2) || itbl == exe_va(kItblCharOpt3) ||
                 itbl == exe_va(kItblCharOpt4) || itbl == exe_va(kItblCharOpt5) || itbl == exe_va(kItblCharOpt6));
            if (do_dlc && dlc_set.find(nm) != dlc_set.end()) {
                uint32_t fl = 0;
                if (seh_read_u32(obj + kOffCharOptFlags, fl) && (fl & (kMaskLockedForDLC | kMaskHiddenForDLC))) {
                    seh_write_u32(obj + kOffCharOptFlags, fl & ~(kMaskLockedForDLC | kMaskHiddenForDLC));
                    ++dlc_cnt;
                }
            }
            if (do_prog && is_char_opt) {
                bool touched = false;
                uint32_t fl = 0;
                if (seh_read_u32(obj + kOffCharOptFlags, fl)) {
                    uint32_t want = (fl & ~kMaskProgClear) | kMaskProgSet;
                    if (want != fl) {
                        seh_write_u32(obj + kOffCharOptFlags, want);
                        touched = true;
                    }
                }
                uint32_t req_lvl = 0, req_cur = 0;
                if (seh_read_u32(obj + kOffRequiresLevel, req_lvl) && req_lvl != 0) {
                    seh_write_u32(obj + kOffRequiresLevel, 0);
                    touched = true;
                }
                if (seh_read_u32(obj + kOffRequiresCurr, req_cur) && req_cur != 0) {
                    seh_write_u32(obj + kOffRequiresCurr, 0);
                    touched = true;
                }
                float p_cp = 0.0f, p_esc = 0.0f;
                if (seh_read_f32(obj + kOffPurchaseCp, p_cp) && p_cp > 0.0f) {
                    seh_write_f32(obj + kOffPurchaseCp, 0.0f);
                    touched = true;
                }
                if (seh_read_f32(obj + kOffPurchaseEsc, p_esc) && p_esc > 0.0f) {
                    seh_write_f32(obj + kOffPurchaseEsc, 0.0f);
                    touched = true;
                }
                if (touched) ++prog_cnt;
            }
        }
        if (do_dlc && vt == exe_va(kVtMapInfo) && lvl_set.find(nm) != lvl_set.end()) {
            uint32_t itbl = 0, fl = 0;
            if (seh_read_u32(obj + 0x10, itbl) && itbl == exe_va(kItblMapInfo) &&
                seh_read_u32(obj + kOffMapAltFlags, fl) && (fl & kMaskAltCharLocked)) {
                seh_write_u32(obj + kOffMapAltFlags, fl & ~kMaskAltCharLocked);
                ++lvl_cnt;
            }
        }
        if (do_pl && vt == exe_va(kVtDataProvider) &&
            (std::strcmp(nm, "DeathmatchPlaylistData") == 0 || std::strcmp(nm, "PowerStrugglePlaylistData") == 0)) {
            uint32_t itbl = 0, fl = 0;
            if (seh_read_u32(obj + 0x10, itbl) && itbl == exe_va(kItblPlaylist)) {
                if (seh_read_u32(obj + kOffPlaylistFlags, fl) && !(fl & kMaskVisibleInMenu)) {
                    seh_write_u32(obj + kOffPlaylistFlags, fl | kMaskVisibleInMenu);
                    ++pl_cnt;
                }
                uint32_t cur_tag = 0;
                uint32_t want_tag = (nm[0] == 'D') ? g_fname_dm.load() : g_fname_koth.load();
                if (want_tag != 0 && seh_read_u32(obj + kOffPlaylistTag, cur_tag) && cur_tag == 0) {
                    if (seh_write_u32(obj + kOffPlaylistTag, want_tag)) ++pl_fix_cnt;
                }
            }
        }
        if (((min_req >= 1 && min_req <= 12) || no_best_host) && vt == exe_va(0x01769690) &&
            (std::strncmp(nm, "Default__TnOnlineGameSettings", 29) == 0 ||
             std::strncmp(nm, "TnOnlineGameSettings", 20) == 0)) {
            if (min_req >= 1 && min_req <= 12) {
                uint32_t cur_req = 0;
                if (seh_read_u32(obj + kOffGSNumReqPl, cur_req) &&
                    cur_req > static_cast<uint32_t>(min_req) && cur_req <= 16) {
                    if (seh_write_u32(obj + kOffGSNumReqPl, static_cast<uint32_t>(min_req))) {
                        ++min_req_cnt;
                    }
                }
            }
            if (no_best_host) {
                uint32_t gfl = 0;
                if (seh_read_u32(obj + kOffGSFlags, gfl) && (gfl & kMaskAllowLobbyBestHost)) {
                    uint32_t nfl = gfl & ~kMaskAllowLobbyBestHost;
                    if (seh_write_u32(obj + kOffGSFlags, nfl)) {
                        ++bh_off_cnt;
                        if (g_total_best_host_off.load() + bh_off_cnt <= 24) {
                            asi_log("[LOBBY_FIX] Cleared bAllowLobbyBestHost on %s: 0x%08X -> 0x%08X", nm, gfl, nfl);
                        }
                    }
                }
            }
        }
        if (do_pl && vt == exe_va(0x01769690) &&
            (std::strcmp(nm, "Default__TnOnlineGameSettingsDMPublic") == 0 ||
             std::strcmp(nm, "TnOnlineGameSettingsDMPublic") == 0 ||
             std::strcmp(nm, "Default__TnOnlineGameSettingsKOTHPublic") == 0 ||
             std::strcmp(nm, "TnOnlineGameSettingsKOTHPublic") == 0)) {
            uint32_t mp = 0, gfl = 0;
            bool fixed = false;
            if (seh_read_u32(obj + kOffGSNumPubConn, mp) && mp == 0) {
                if (seh_write_u32(obj + kOffGSNumPubConn, 12)) fixed = true;
            }
            if (seh_read_u32(obj + kOffGSFlags, gfl) && (gfl & kMaskGSLobbyFlags) != kMaskGSLobbyFlags) {
                if (seh_write_u32(obj + kOffGSFlags, gfl | kMaskGSLobbyFlags)) fixed = true;
            }
            if (fixed) ++pl_fix_cnt;
        }
        if (!g_logged_playlist_audit.load() && go_n >= 70000 && vt == exe_va(0x017697C8) &&
            std::strcmp(nm, "TnOnlinePlaylistManager") == 0) {
            uint32_t dl = 0, ok = 0, st = 0;
            seh_read_u32(obj + 0x4C, dl);
            seh_read_u32(obj + 0x50, ok);
            seh_read_u32(obj + 0x54, st);
            asi_log("[PLAYLIST] Mgr @0x%08X dl=%u ok=%u status=%u (2=OPS_DownloadComplete)", obj, dl, ok, st);
        }
    }

    if (!g_logged_playlist_audit.load() && go_n >= 70000) {
        int seen_pl = 0;
        for (uint32_t i = 0; i < go_n; ++i) {
            uint32_t obj = 0, packed = 0, vt = 0, itbl = 0;
            if (!seh_read_u32(go_d + i * 4, obj) || !valid_ptr_aligned(obj)) continue;
            if (!seh_read_u32(obj, vt) || vt != exe_va(kVtDataProvider)) continue;
            if (!seh_read_u32(obj + 0x10, itbl) || itbl != exe_va(kItblPlaylist)) continue;
            if (!seh_read_u32(obj + 4, packed) || !gname_at(gn_d, gn_n, packed >> 14, nm, sizeof(nm))) continue;
            if (std::strstr(nm, "Default__") != nullptr) continue;
            uint32_t pid = 0, vis = 0, ts = 0, tag = 0;
            char tnm[32] = "NONE";
            seh_read_u32(obj + kOffPlaylistId, pid);
            seh_read_u32(obj + kOffPlaylistFlags, vis);
            seh_read_u32(obj + kOffPlaylistTeamSt, ts);
            seh_read_u32(obj + kOffPlaylistTag, tag);
            if (tag) gname_at(gn_d, gn_n, tag >> 14, tnm, sizeof(tnm));
            asi_log("[PLAYLIST] %s id=%u vis=%u teamStatus=%u tag=%s", nm, pid, vis, ts, tnm);
            ++seen_pl;
        }
        if (seen_pl >= 5) g_logged_playlist_audit = true;
    }

    if (dlc_cnt) g_total_dlc_unlocked += dlc_cnt;
    if (prog_cnt) g_total_prog_unlocked += prog_cnt;
    if (lvl_cnt) g_total_lvl_unlocked += lvl_cnt;
    if (pl_cnt) g_total_pl_unhidden += pl_cnt;
    if (pl_fix_cnt) g_total_pl_repaired += pl_fix_cnt;
    if (min_req_cnt) g_total_min_req += min_req_cnt;
    if (bh_off_cnt) g_total_best_host_off += bh_off_cnt;
    if (slot_cnt) g_total_slots_unlocked += slot_cnt;
    if (lobby_cnt) g_total_lobby_wait += lobby_cnt;
    if (net_cnt) g_total_net_drv += net_cnt;
    if (gi_cnt) g_total_game_info += gi_cnt;
    if (dns_cnt) g_total_dyn_ns += dns_cnt;
    if (pdt_cnt) g_total_phys_dt += pdt_cnt;
    if (am_cnt) g_total_auto_move += am_cnt;
    if (sm_cnt) g_total_saved_move += sm_cnt;
    if (rb_cnt) g_total_rb_deadband += rb_cnt;

    if (!g_logged_cdo_fixes.exchange(true) || dlc_cnt || prog_cnt || lvl_cnt || pl_cnt || pl_fix_cnt || min_req_cnt || bh_off_cnt || slot_cnt || lobby_cnt || store_cnt || ms_cnt || my_cnt || dz_cnt || tel_cnt || fast_cnt || net_cnt || gi_cnt || dns_cnt || pdt_cnt || am_cnt || sm_cnt || rb_cnt) {
        asi_log("Patches applied (GObjects=%u): mouseSmooth=%d mouseY=%d uiDZ=%d telemetry=%d fastUI=%d lobbyWait=%d(tot=%d) slotLevels=%d(tot=%d) netDrv=%d(tot=%d) gameInfo=%d(tot=%d) dynNetOff=%d(tot=%d) autoMove=%d(tot=%d) savedMove=%d(tot=%d) rbDeadband=%d(tot=%d) physDt=%d(tot=%d) devStore=%d dlcItems=%d(tot=%d) progItems=%d(tot=%d) dlcLevels=%d(tot=%d) hiddenPlaylists=%d(tot=%d) plRepaired=%d(tot=%d) minReqPlayers=%d(tot=%d) bestHostOff=%d(tot=%d)",
                go_n, ms_cnt, my_cnt, dz_cnt, tel_cnt, fast_cnt,
                lobby_cnt, g_total_lobby_wait.load(), slot_cnt, g_total_slots_unlocked.load(),
                net_cnt, g_total_net_drv.load(), gi_cnt, g_total_game_info.load(),
                dns_cnt, g_total_dyn_ns.load(), am_cnt, g_total_auto_move.load(),
                sm_cnt, g_total_saved_move.load(), rb_cnt, g_total_rb_deadband.load(),
                pdt_cnt, g_total_phys_dt.load(),
                store_cnt,
                dlc_cnt, g_total_dlc_unlocked.load(), prog_cnt, g_total_prog_unlocked.load(),
                lvl_cnt, g_total_lvl_unlocked.load(), pl_cnt, g_total_pl_unhidden.load(),
                pl_fix_cnt, g_total_pl_repaired.load(),
                min_req_cnt, g_total_min_req.load(),
                bh_off_cnt, g_total_best_host_off.load());
    }
}

BOOL CALLBACK enum_wnd_cb(HWND hwnd, LPARAM) {
    if (is_game_hwnd(hwnd)) {
        apply_borderless_to_hwnd(hwnd, "enum");
        return FALSE;
    }
    return TRUE;
}

DWORD WINAPI join_poll_thread(LPVOID) {
    while (g_running.load()) {
        std::string body;
        int port = g_server_api_port.load();
        if (port > 0 && tfoc::cfg::http_local_request(port, "GET", "/pending_join", "", body, 250)) {
            if (body.find("\"has_join\":true") != std::string::npos) {
                std::string fuid_s = tfoc::cfg::json_get_str(body, "friend_steam_id", "0");
                std::string sid_s  = tfoc::cfg::json_get_str(body, "session_id", "0");
                std::string fname  = tfoc::cfg::json_get_str(body, "friend_name", "Player");
                uint64_t fuid = 0, sid = 0;
                try { fuid = std::stoull(fuid_s); } catch (...) {}
                try { sid  = std::stoull(sid_s); } catch (...) {}
                if (fuid != 0 && sid != 0) {
                    {
                        std::lock_guard<std::mutex> lk(g_join_mu);
                        g_join_friend_name = fname;
                    }
                    g_join_friend_uid = fuid;
                    g_join_session_id = sid;
                    g_pending_direct_join = true;
                    asi_log("[DIRECT_JOIN] Received pending join from server: %s (uid=%llu sid=%llu)",
                            fname.c_str(), static_cast<unsigned long long>(fuid), static_cast<unsigned long long>(sid));
                }
            }
        }
        Sleep(600);
    }
    return 0;
}

DWORD WINAPI worker_thread(LPVOID) {
    Sleep(800);
    g_sha1_ok = verify_exe_sha1();
    if (g_target_fps.load() >= 0) {
        install_fps_hook();
    }
    if (g_unlock_hidden_playlists.load()) {
        install_party_size_hook();
    }
    install_invite_fix_hook();
    ULONGLONG last_health = GetTickCount64();
    for (int i = 0; g_running.load(); ++i) {
        if (g_borderless.load()) {
            HWND hw = g_game_hwnd.load();
            if (hw && IsWindow(hw)) apply_borderless_to_hwnd(hw, "watch");
            else EnumWindows(enum_wnd_cb, 0);
        }
        if (g_sha1_ok && g_target_fps.load() >= 0) {
            patch_engine_smoothed_rates();
        }
        if (g_sha1_ok) {
            scan_and_patch_gobjects();
        }
        ULONGLONG now_ms = GetTickCount64();
        if (now_ms >= last_health + 30000ULL) {
            last_health = now_ms;
            log_health_heartbeat();
        }
        Sleep(i < 20 ? 500 : 2000);
    }
    return 0;
}

void init_asi(HMODULE self_mod) {
    static std::atomic<bool> initialized{false};
    if (initialized.exchange(true)) return;

    wchar_t buf[MAX_PATH * 2]{};
    GetModuleFileNameW(self_mod, buf, MAX_PATH * 2);
    std::wstring p(buf);
    // Expected path: <root>\Binaries\plugins\TFOCFix.asi (or Binaries\scripts\)
    size_t sl = p.find_last_of(L"\\/");
    std::wstring pdir = (sl == std::wstring::npos) ? L"." : p.substr(0, sl);
    g_plugin_dir = pdir;
    g_log_path = pdir + L"\\TFOCFix.log";
    g_start_tick_ms = GetTickCount64();
    g_prev_ex_filter = SetUnhandledExceptionFilter(tfoc_crash_filter);

    std::wstring root = pdir;
    for (int i = 0; i < 2; ++i) {
        size_t s = root.find_last_of(L"\\/");
        if (s != std::wstring::npos) root = root.substr(0, s);
    }
    g_game_root = root;
    std::wstring ini = g_game_root + L"\\tfoc_fix.ini";

    g_borderless = tfoc::cfg::ini_get_int(ini, L"Display", L"Borderless", 1) != 0;
    g_bl_width = tfoc::cfg::ini_get_int(ini, L"Display", L"BorderlessWidth", 0);
    g_bl_height = tfoc::cfg::ini_get_int(ini, L"Display", L"BorderlessHeight", 0);
    // TargetFPS: -1=don't touch, 0=unlimited, 30/60/90/120/144/165/240=exact cap
    g_target_fps = tfoc::cfg::ini_get_int(ini, L"Display", L"TargetFPS", 60);
    g_diag_log = tfoc::cfg::ini_get_int(ini, L"Diagnostics", L"EnableDiagnosticLog", 0) != 0;
    g_server_api_port = tfoc::cfg::ini_get_int(ini, L"Network", L"ServerApiPort", 21312);
    g_log_fps = g_diag_log.load() || (tfoc::cfg::ini_get_int(ini, L"Display", L"LogFps", 0) != 0);

    g_disable_mouse_smooth = tfoc::cfg::ini_get_int(ini, L"Fixes", L"DisableMouseSmoothing", 1) != 0;
    g_fix_mouse_y_bind = tfoc::cfg::ini_get_int(ini, L"Fixes", L"FixMouseYBind", 1) != 0;
    {
        std::wstring dz_s = tfoc::cfg::ini_get_str(ini, L"Fixes", L"UIJoystickDeadZone", L"0.45");
        float dz = static_cast<float>(std::wcstod(dz_s.c_str(), nullptr));
        g_ui_joystick_dz = (dz > 0.0f && dz < 0.96f) ? dz : 0.0f;
    }
    g_texture_pool_mb = tfoc::cfg::ini_get_int(ini, L"Fixes", L"TexturePoolSizeMB", 1024);
    g_disable_telemetry = tfoc::cfg::ini_get_int(ini, L"Fixes", L"DisableTelemetry", 1) != 0;
    g_fast_teletraan_ui = tfoc::cfg::ini_get_int(ini, L"Fixes", L"FastTeletraanUI", 1) != 0;

    g_unlock_all_dlc = tfoc::cfg::ini_get_int(ini, L"Unlocks", L"UnlockAllDLC", 1) != 0;
    g_unlock_all_prog = tfoc::cfg::ini_get_int(ini, L"Unlocks", L"UnlockAllProgression", 1) != 0;
    g_unlock_store_prog = tfoc::cfg::ini_get_int(ini, L"Unlocks", L"UnlockStoreAndProgression", 1) != 0;
    g_unlock_hidden_playlists = tfoc::cfg::ini_get_int(ini, L"Unlocks", L"UnlockHiddenPlaylists", 0) != 0;
    g_min_req_players = tfoc::cfg::ini_get_int(ini, L"Network", L"MinRequiredPlayers", 2);
    g_disable_lobby_best_host = tfoc::cfg::ini_get_int(ini, L"Network", L"DisableLobbyBestHost", 1) != 0;

    g_opt_netcode = tfoc::cfg::ini_get_int(ini, L"Network", L"OptimizeNetcode", 1) != 0;
    g_max_client_rate = tfoc::cfg::ini_get_int(ini, L"Network", L"MaxClientRate", 65536);
    g_max_inet_rate = tfoc::cfg::ini_get_int(ini, L"Network", L"MaxInternetClientRate", 65536);
    g_total_net_bw = tfoc::cfg::ini_get_int(ini, L"Network", L"TotalNetBandwidth", 500000);
    g_min_dyn_bw = tfoc::cfg::ini_get_int(ini, L"Network", L"MinDynamicBandwidth", 32000);
    g_max_dyn_bw = tfoc::cfg::ini_get_int(ini, L"Network", L"MaxDynamicBandwidth", 65536);
    g_disable_dyn_netspeed = tfoc::cfg::ini_get_int(ini, L"Network", L"DisableDynamicNetSpeed", 1) != 0;
    {
        std::wstring tmo_s = tfoc::cfg::ini_get_str(ini, L"Network", L"ConnectionTimeout", L"20.0");
        g_conn_timeout = static_cast<float>(std::wcstod(tmo_s.c_str(), nullptr));
    }
    g_net_server_tick = tfoc::cfg::ini_get_int(ini, L"Network", L"NetServerMaxTickRate", 35);
    {
        std::wstring amd_s = tfoc::cfg::ini_get_str(ini, L"Network", L"MaxAutonomousMoveDeltaTime", L"0.05");
        g_max_auto_move_dt = static_cast<float>(std::wcstod(amd_s.c_str(), nullptr));
    }
    g_move_combine_tune = tfoc::cfg::ini_get_int(ini, L"Network", L"MoveCombineTuning", 1) != 0;
    {
        std::wstring pdt_s = tfoc::cfg::ini_get_str(ini, L"Physics", L"MaxPhysicsDeltaTime", L"0.05");
        g_max_phys_dt = static_cast<float>(std::wcstod(pdt_s.c_str(), nullptr));
    }
    g_phys_fixed_rate = tfoc::cfg::ini_get_int(ini, L"Physics", L"PhysicsFixedRate", 0);
    {
        std::wstring rb_s = tfoc::cfg::ini_get_str(ini, L"Physics", L"MinDistForNetRBCorrection", L"2.5");
        g_min_dist_rb_corr = static_cast<float>(std::wcstod(rb_s.c_str(), nullptr));
    }

    HMODULE exe = GetModuleHandleW(nullptr);
    bool h1 = patch_iat(exe, "USER32.dll", "CreateWindowExW", reinterpret_cast<void*>(&hook_CreateWindowExW), reinterpret_cast<void**>(&g_orig_CreateWindowExW));
    bool h2 = patch_iat(exe, "USER32.dll", "CreateWindowExA", reinterpret_cast<void*>(&hook_CreateWindowExA), reinterpret_cast<void**>(&g_orig_CreateWindowExA));
    bool h3 = patch_iat(exe, "USER32.dll", "SetWindowLongW", reinterpret_cast<void*>(&hook_SetWindowLongW), reinterpret_cast<void**>(&g_orig_SetWindowLongW));
    bool h4 = patch_iat(exe, "USER32.dll", "SetWindowLongA", reinterpret_cast<void*>(&hook_SetWindowLongA), reinterpret_cast<void**>(&g_orig_SetWindowLongA));
    bool h5 = patch_iat(exe, "USER32.dll", "SetWindowPos", reinterpret_cast<void*>(&hook_SetWindowPos), reinterpret_cast<void**>(&g_orig_SetWindowPos));

    asi_log("TFOCFix.asi initialized (Borderless=%d %dx%d, TargetFPS=%d, Fixes=[ms=%d my=%d dz=%.2f pool=%dMB tel=%d fastUI=%d], Net=[opt=%d cli=%d inet=%d tot=%d minD=%d maxD=%d dynOff=%d tmo=%.1f tick=%d autoDt=%.3f mvTune=%d minReq=%d], Phys=[maxDt=%.3f fixedRate=%d rbDead=%.2f], Unlocks=[dlc=%d prog=%d store=%d pl=%d], hooks: cwW=%d cwA=%d swlW=%d swlA=%d swp=%d)",
            g_borderless.load() ? 1 : 0, g_bl_width.load(), g_bl_height.load(), g_target_fps.load(),
            g_disable_mouse_smooth.load() ? 1 : 0, g_fix_mouse_y_bind.load() ? 1 : 0,
            g_ui_joystick_dz.load(), g_texture_pool_mb.load(),
            g_disable_telemetry.load() ? 1 : 0, g_fast_teletraan_ui.load() ? 1 : 0,
            g_opt_netcode.load() ? 1 : 0, g_max_client_rate.load(), g_max_inet_rate.load(),
            g_total_net_bw.load(), g_min_dyn_bw.load(), g_max_dyn_bw.load(),
            g_disable_dyn_netspeed.load() ? 1 : 0, g_conn_timeout.load(), g_net_server_tick.load(),
            g_max_auto_move_dt.load(), g_move_combine_tune.load() ? 1 : 0, g_min_req_players.load(),
            g_max_phys_dt.load(), g_phys_fixed_rate.load(), g_min_dist_rb_corr.load(),
            g_unlock_all_dlc.load() ? 1 : 0, g_unlock_all_prog.load() ? 1 : 0,
            g_unlock_store_prog.load() ? 1 : 0, g_unlock_hidden_playlists.load() ? 1 : 0,
            h1, h2, h3, h4, h5);

    HANDLE ht = CreateThread(nullptr, 0, worker_thread, nullptr, 0, nullptr);
    if (ht) CloseHandle(ht);
    HANDLE hj = CreateThread(nullptr, 0, join_poll_thread, nullptr, 0, nullptr);
    if (hj) CloseHandle(hj);
}

} // namespace

static HMODULE g_self = nullptr;

extern "C" __declspec(dllexport) void InitializeASI() {
    init_asi(g_self);
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = hinst;
        DisableThreadLibraryCalls(hinst);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running = false;
        ULONGLONG up_s = (g_start_tick_ms.load() > 0) ? ((GetTickCount64() - g_start_tick_ms.load()) / 1000ULL) : 0ULL;
        asi_log("[EXIT] TFOCFix.asi detaching clean uptime=%llus gobj=%d",
                static_cast<unsigned long long>(up_s), g_last_gobj_count.load());
    }
    return TRUE;
}
