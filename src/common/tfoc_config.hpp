#pragma once
// Shared INI config loader/saver for tfoc_fix.ini + Gyro4All INI helpers + minimal HTTP/JSON utilities.
#define NOMINMAX
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

namespace tfoc::cfg {

inline std::wstring exe_dir() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    std::wstring s(buf, n);
    size_t pos = s.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : s.substr(0, pos);
}

inline std::wstring root_dir_from_module(HMODULE hMod = nullptr) {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(hMod, buf, MAX_PATH * 2);
    std::wstring s(buf, n);
    size_t pos = s.find_last_of(L"\\/");
    std::wstring dir = (pos == std::wstring::npos) ? L"." : s.substr(0, pos);
    // If inside Binaries\, go up one level to game root
    size_t last = dir.find_last_of(L"\\/");
    if (last != std::wstring::npos) {
        std::wstring tail = dir.substr(last + 1);
        if (_wcsicmp(tail.c_str(), L"Binaries") == 0) {
            return dir.substr(0, last);
        }
    }
    return dir;
}

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

inline std::wstring ini_get_str(const std::wstring& path, const wchar_t* sec, const wchar_t* key, const wchar_t* def) {
    wchar_t buf[1024]{};
    GetPrivateProfileStringW(sec, key, def, buf, 1024, path.c_str());
    return buf;
}

inline int ini_get_int(const std::wstring& path, const wchar_t* sec, const wchar_t* key, int def) {
    return GetPrivateProfileIntW(sec, key, def, path.c_str());
}

inline void ini_set_str(const std::wstring& path, const wchar_t* sec, const wchar_t* key, const std::wstring& val) {
    WritePrivateProfileStringW(sec, key, val.c_str(), path.c_str());
}

inline void ini_set_int(const std::wstring& path, const wchar_t* sec, const wchar_t* key, int val) {
    WritePrivateProfileStringW(sec, key, std::to_wstring(val).c_str(), path.c_str());
}

struct FixConfig {
    // [Network]
    std::string mode = "steam_relay";       // "steam_relay" | "lan"
    std::string join_policy = "auto";       // "auto" | "host" | "browse"
    std::string room_name = "Cybertron Room";
    std::string player_name = "";
    bool player_name_auto_generated = false;
    int max_players = 10;
    std::string lan_host_ip = "127.0.0.1";
    int auth_port = 3075;
    int lobby_port = 3074;
    int stun_port = 3074;
    int lan_beacon_port = 14002;
    int server_api_port = 21312;
    int relay_api_port = 21313;
    int steam_app_id = 480;                 // Spacewar
    int relay_udp_base_port = 27700;
    std::string virtual_host_ip = "127.200.0.1";
    std::string auth_key = "TFOC-LOCAL-KEY";
    bool no_homedir = false;
    bool enable_bd_log = false;
    bool optimize_netcode = true;
    int max_client_rate = 65536;
    int max_internet_client_rate = 65536;
    int total_net_bandwidth = 500000;
    int min_dynamic_bandwidth = 32000;
    int max_dynamic_bandwidth = 65536;
    bool disable_dynamic_net_speed = true;
    std::string connection_timeout = "20.0";
    int net_server_max_tick_rate = 35;
    std::string max_autonomous_move_dt = "0.05";
    bool move_combine_tuning = true;

    // [Physics] (consumed by TFOCFix.asi)
    std::string max_physics_delta_time = "0.05";
    int physics_fixed_rate = 0;
    std::string min_dist_net_rb_corr = "2.5";

    // [Gyro] (mirrored to Binaries\Gyro4All\Gyro4All.ini + gyrolib.ini)
    bool gyro_enabled = true;
    std::string gyro_engine = "TFOC";       // "TFOC" (native camera) | "generic" (right-stick fallback)
    int gyro_xinput_mode = 2;               // 0=off, 1=auto, 2=force (needed for Steam Controller 2026 / 28DE:1304 on TFOC)
    bool gyro_nintendo_labels = false;
    bool gyro_flick_stick = false;
    bool gyro_sensor_pacing = true;
    std::string gyro_sensitivity = "2.5";
    std::string gyro_ads_sensitivity = "1.5";
    std::string gyro_vehicle_scale = "1.0";
    std::string gyro_vehicle_boost_scale = "1.0";
    std::string gyro_smoothing = "0";       // 0 ms (raw mouse-like response on native camera!)
    std::string gyro_speed_deadzone = "0";  // deg/s
    std::string gyro_tightening = "0";      // deg/s
    std::string gyro_activation = "always"; // "always" | "hold" | "toggle"
    std::string gyro_button = "LT";
    std::string gyro_ads_button = "LT";
    std::string gyro_ads_mode = "Hold";     // "" | "Hold" | "Toggle"
    bool gyro_invert_x = false;
    bool gyro_invert_y = false;
    int gyro_panel_key = 0x79;              // VK_F10

    // [StickCamera] (native right-stick takeover -> zero fighting with gyro, adjustable deadzone!)
    bool stick_camera = true;
    int stick_speed = 216;                  // yaw deg/s at full deflection (60% of 360)
    int stick_speed_pitch = 132;            // pitch deg/s at full deflection (60% of 220)
    std::string stick_ads_scale = "0.65";
    std::string stick_vehicle_scale = "1.0";
    std::string stick_vehicle_boost_scale = "1.0";
    int stick_deadzone = 10;                // radial deadzone %
    std::string stick_curve = "1.8";        // exponent (1=linear, higher=finer near center)
    int stick_edge = 90;                    // deflection % where ramp starts
    int stick_edge_speed = 720;             // yaw deg/s after ramp
    int stick_edge_ramp = 350;              // ms
    bool stick_invert_y = false;
    std::string stick_pass_buttons = "";    // e.g. "RB,LB"

    // [Display] (consumed by Binaries\plugins\TFOCFix.asi & launcher)
    bool borderless = true;
    int borderless_width = 0;               // 0 = auto desktop monitor width
    int borderless_height = 0;              // 0 = auto desktop monitor height
    int target_fps = 60;                    // -1=untouched, 0=unlimited, 30/60/90/120/144/165/240
    bool log_fps = false;

    // [Plugins] (FusionFix-style ASI loader in Binaries\dinput8.dll)
    bool asi_loader_enabled = true;

    // [Fixes] (PC port optimizations & Teletraan UI speed, consumed by TFOCFix.asi)
    bool disable_mouse_smoothing = true;
    bool fix_mouse_y_bind = true;
    std::string ui_joystick_deadzone = "0.45"; // -1/0 = untouched, stock = 0.96
    int texture_pool_size_mb = 1024;           // 0 = untouched, clamped 256..1536
    bool disable_telemetry = true;
    bool fast_teletraan_ui = true;

    // [Unlocks] (Default MP content unlocks, consumed by TFOCFix.asi)
    bool unlock_all_dlc = true;
    bool unlock_all_progression = true;
    bool unlock_store_progression = true;
    bool unlock_hidden_playlists = false;

    static std::string generate_player_code() {
        static const char kAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        uint64_t seed = static_cast<uint64_t>(qpc.QuadPart) ^
                        (GetTickCount64() * 0x9E3779B97F4A7C15ULL) ^
                        (static_cast<uint64_t>(GetCurrentProcessId()) << 17);
        std::string code = "CB-";
        for (int i = 0; i < 4; ++i) {
            seed ^= seed >> 12;
            seed ^= seed << 25;
            seed ^= seed >> 27;
            uint64_t r = seed * 0x2545F4914F6CDD1DULL;
            code.push_back(kAlphabet[r % 32]);
        }
        return code;
    }

    static std::string trim_copy(const std::string& s) {
        size_t a = 0, b = s.size();
        while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
        return s.substr(a, b - a);
    }

    // [Save] (Local persistent Demonware profile vault, consumed by tfoc_server.exe)
    bool local_save_enabled = true;
    bool seed_publisher_cache = true;
    bool upstream_mm_relay = true;

    // [Diagnostics] (Default OFF: when ON, records full network/relay/FPS/crash logs for bug reports)
    bool enable_diag_log = false;

    void load(const std::wstring& path) {
        mode = wide_to_utf8(ini_get_str(path, L"Network", L"Mode", L"steam_relay"));
        join_policy = wide_to_utf8(ini_get_str(path, L"Network", L"JoinPolicy", L"auto"));
        room_name = wide_to_utf8(ini_get_str(path, L"Network", L"RoomName", L"Cybertron Room"));
        player_name = trim_copy(wide_to_utf8(ini_get_str(path, L"Network", L"PlayerName", L"")));
        if (player_name.empty()) {
            player_name = generate_player_code();
            player_name_auto_generated = true;
            ini_set_str(path, L"Network", L"PlayerName", utf8_to_wide(player_name));
        } else {
            player_name_auto_generated = false;
        }
        max_players = ini_get_int(path, L"Network", L"MaxPlayers", 10);
        if (max_players < 2) max_players = 2;
        if (max_players > 12) max_players = 12;
        lan_host_ip = wide_to_utf8(ini_get_str(path, L"Network", L"LanHostIP", L"127.0.0.1"));
        auth_port = ini_get_int(path, L"Network", L"AuthPort", 3075);
        lobby_port = ini_get_int(path, L"Network", L"LobbyPort", 3074);
        stun_port = ini_get_int(path, L"Network", L"StunPort", 3074);
        lan_beacon_port = ini_get_int(path, L"Network", L"LanBeaconPort", 14002);
        server_api_port = ini_get_int(path, L"Network", L"ServerApiPort", 21312);
        relay_api_port = ini_get_int(path, L"Network", L"RelayApiPort", 21313);
        steam_app_id = ini_get_int(path, L"Network", L"SteamAppId", 480);
        relay_udp_base_port = ini_get_int(path, L"Network", L"RelayUdpBasePort", 27700);
        virtual_host_ip = wide_to_utf8(ini_get_str(path, L"Network", L"VirtualHostIP", L"127.200.0.1"));
        auth_key = wide_to_utf8(ini_get_str(path, L"Network", L"AuthKey", L"TFOC-LOCAL-KEY"));
        no_homedir = ini_get_int(path, L"Network", L"NoHomeDir", 0) != 0;
        enable_bd_log = ini_get_int(path, L"Network", L"EnableBdLog", 0) != 0;
        optimize_netcode = ini_get_int(path, L"Network", L"OptimizeNetcode", 1) != 0;
        max_client_rate = ini_get_int(path, L"Network", L"MaxClientRate", 65536);
        max_internet_client_rate = ini_get_int(path, L"Network", L"MaxInternetClientRate", 65536);
        total_net_bandwidth = ini_get_int(path, L"Network", L"TotalNetBandwidth", 500000);
        min_dynamic_bandwidth = ini_get_int(path, L"Network", L"MinDynamicBandwidth", 32000);
        max_dynamic_bandwidth = ini_get_int(path, L"Network", L"MaxDynamicBandwidth", 65536);
        disable_dynamic_net_speed = ini_get_int(path, L"Network", L"DisableDynamicNetSpeed", 1) != 0;
        connection_timeout = wide_to_utf8(ini_get_str(path, L"Network", L"ConnectionTimeout", L"20.0"));
        net_server_max_tick_rate = ini_get_int(path, L"Network", L"NetServerMaxTickRate", 35);
        max_autonomous_move_dt = wide_to_utf8(ini_get_str(path, L"Network", L"MaxAutonomousMoveDeltaTime", L"0.05"));
        move_combine_tuning = ini_get_int(path, L"Network", L"MoveCombineTuning", 1) != 0;
        max_physics_delta_time = wide_to_utf8(ini_get_str(path, L"Physics", L"MaxPhysicsDeltaTime", L"0.05"));
        physics_fixed_rate = ini_get_int(path, L"Physics", L"PhysicsFixedRate", 0);
        min_dist_net_rb_corr = wide_to_utf8(ini_get_str(path, L"Physics", L"MinDistForNetRBCorrection", L"2.5"));

        gyro_enabled = ini_get_int(path, L"Gyro", L"Enabled", 1) != 0;
        gyro_engine = wide_to_utf8(ini_get_str(path, L"Gyro", L"Engine", L"TFOC"));
        if (gyro_engine != "generic") gyro_engine = "TFOC";
        gyro_xinput_mode = ini_get_int(path, L"Gyro", L"XInputMode", 2);
        gyro_nintendo_labels = ini_get_int(path, L"Gyro", L"NintendoLabels", 0) != 0;
        gyro_flick_stick = ini_get_int(path, L"Gyro", L"FlickStick", 0) != 0;
        gyro_sensor_pacing = ini_get_int(path, L"Gyro", L"SensorPacing", 1) != 0;
        gyro_sensitivity = wide_to_utf8(ini_get_str(path, L"Gyro", L"Sensitivity", L"2.5"));
        gyro_ads_sensitivity = wide_to_utf8(ini_get_str(path, L"Gyro", L"AdsSensitivity", L"1.5"));
        gyro_vehicle_scale = wide_to_utf8(ini_get_str(path, L"Gyro", L"VehicleScale", L"1.0"));
        gyro_vehicle_boost_scale = wide_to_utf8(ini_get_str(path, L"Gyro", L"VehicleBoostScale", L"1.0"));
        gyro_smoothing = wide_to_utf8(ini_get_str(path, L"Gyro", L"Smoothing", L"0"));
        gyro_speed_deadzone = wide_to_utf8(ini_get_str(path, L"Gyro", L"SpeedDeadzoneDps", L"0"));
        gyro_tightening = wide_to_utf8(ini_get_str(path, L"Gyro", L"TighteningDps", L"0"));
        gyro_activation = wide_to_utf8(ini_get_str(path, L"Gyro", L"Activation", L"always"));
        gyro_button = wide_to_utf8(ini_get_str(path, L"Gyro", L"ActivationButton", L"LT"));
        gyro_ads_button = wide_to_utf8(ini_get_str(path, L"Gyro", L"AdsProfileButton", L"LT"));
        gyro_ads_mode = wide_to_utf8(ini_get_str(path, L"Gyro", L"AdsProfileMode", L"Hold"));
        gyro_invert_x = ini_get_int(path, L"Gyro", L"InvertX", 0) != 0;
        gyro_invert_y = ini_get_int(path, L"Gyro", L"InvertY", 0) != 0;
        gyro_panel_key = ini_get_int(path, L"Gyro", L"PanelKey", 0x79);

        stick_camera = ini_get_int(path, L"StickCamera", L"Enabled", 1) != 0;
        stick_speed = ini_get_int(path, L"StickCamera", L"Speed", 216);
        stick_speed_pitch = ini_get_int(path, L"StickCamera", L"SpeedPitch", 132);
        stick_ads_scale = wide_to_utf8(ini_get_str(path, L"StickCamera", L"AdsScale", L"0.65"));
        stick_vehicle_scale = wide_to_utf8(ini_get_str(path, L"StickCamera", L"VehicleScale", L"1.0"));
        stick_vehicle_boost_scale = wide_to_utf8(ini_get_str(path, L"StickCamera", L"VehicleBoostScale", L"1.0"));
        stick_deadzone = ini_get_int(path, L"StickCamera", L"Deadzone", 10);
        stick_curve = wide_to_utf8(ini_get_str(path, L"StickCamera", L"Curve", L"1.8"));
        stick_edge = ini_get_int(path, L"StickCamera", L"Edge", 90);
        stick_edge_speed = ini_get_int(path, L"StickCamera", L"EdgeSpeed", 720);
        stick_edge_ramp = ini_get_int(path, L"StickCamera", L"EdgeRamp", 350);
        stick_invert_y = ini_get_int(path, L"StickCamera", L"InvertY", 0) != 0;
        stick_pass_buttons = wide_to_utf8(ini_get_str(path, L"StickCamera", L"PassButtons", L""));

        borderless = ini_get_int(path, L"Display", L"Borderless", 1) != 0;
        borderless_width = ini_get_int(path, L"Display", L"BorderlessWidth", 0);
        borderless_height = ini_get_int(path, L"Display", L"BorderlessHeight", 0);
        target_fps = ini_get_int(path, L"Display", L"TargetFPS", 60);
        log_fps = ini_get_int(path, L"Display", L"LogFps", 0) != 0;

        asi_loader_enabled = ini_get_int(path, L"Plugins", L"EnableAsiLoader", 1) != 0;

        disable_mouse_smoothing = ini_get_int(path, L"Fixes", L"DisableMouseSmoothing", 1) != 0;
        fix_mouse_y_bind = ini_get_int(path, L"Fixes", L"FixMouseYBind", 1) != 0;
        ui_joystick_deadzone = wide_to_utf8(ini_get_str(path, L"Fixes", L"UIJoystickDeadZone", L"0.45"));
        texture_pool_size_mb = ini_get_int(path, L"Fixes", L"TexturePoolSizeMB", 1024);
        disable_telemetry = ini_get_int(path, L"Fixes", L"DisableTelemetry", 1) != 0;
        fast_teletraan_ui = ini_get_int(path, L"Fixes", L"FastTeletraanUI", 1) != 0;

        unlock_all_dlc = ini_get_int(path, L"Unlocks", L"UnlockAllDLC", 1) != 0;
        unlock_all_progression = ini_get_int(path, L"Unlocks", L"UnlockAllProgression", 1) != 0;
        unlock_store_progression = ini_get_int(path, L"Unlocks", L"UnlockStoreAndProgression", 1) != 0;
        unlock_hidden_playlists = ini_get_int(path, L"Unlocks", L"UnlockHiddenPlaylists", 0) != 0;

        local_save_enabled = ini_get_int(path, L"Save", L"LocalSaveEnabled", 1) != 0;
        seed_publisher_cache = ini_get_int(path, L"Save", L"SeedPublisherCache", 1) != 0;
        upstream_mm_relay = ini_get_int(path, L"Save", L"UpstreamMatchmakingRelay", 1) != 0;

        enable_diag_log = ini_get_int(path, L"Diagnostics", L"EnableDiagnosticLog", 0) != 0;
    }

    void save(const std::wstring& path) const {
        ini_set_str(path, L"Network", L"Mode", utf8_to_wide(mode));
        ini_set_str(path, L"Network", L"JoinPolicy", utf8_to_wide(join_policy));
        ini_set_str(path, L"Network", L"RoomName", utf8_to_wide(room_name));
        ini_set_str(path, L"Network", L"PlayerName", utf8_to_wide(player_name));
        ini_set_int(path, L"Network", L"MaxPlayers", max_players);
        ini_set_str(path, L"Network", L"LanHostIP", utf8_to_wide(lan_host_ip));
        ini_set_int(path, L"Network", L"AuthPort", auth_port);
        ini_set_int(path, L"Network", L"LobbyPort", lobby_port);
        ini_set_int(path, L"Network", L"StunPort", stun_port);
        ini_set_int(path, L"Network", L"LanBeaconPort", lan_beacon_port);
        ini_set_int(path, L"Network", L"ServerApiPort", server_api_port);
        ini_set_int(path, L"Network", L"RelayApiPort", relay_api_port);
        ini_set_int(path, L"Network", L"SteamAppId", steam_app_id);
        ini_set_int(path, L"Network", L"RelayUdpBasePort", relay_udp_base_port);
        ini_set_str(path, L"Network", L"VirtualHostIP", utf8_to_wide(virtual_host_ip));
        ini_set_str(path, L"Network", L"AuthKey", utf8_to_wide(auth_key));
        ini_set_int(path, L"Network", L"NoHomeDir", no_homedir ? 1 : 0);
        ini_set_int(path, L"Network", L"EnableBdLog", enable_bd_log ? 1 : 0);
        ini_set_int(path, L"Network", L"OptimizeNetcode", optimize_netcode ? 1 : 0);
        ini_set_int(path, L"Network", L"MaxClientRate", max_client_rate);
        ini_set_int(path, L"Network", L"MaxInternetClientRate", max_internet_client_rate);
        ini_set_int(path, L"Network", L"TotalNetBandwidth", total_net_bandwidth);
        ini_set_int(path, L"Network", L"MinDynamicBandwidth", min_dynamic_bandwidth);
        ini_set_int(path, L"Network", L"MaxDynamicBandwidth", max_dynamic_bandwidth);
        ini_set_int(path, L"Network", L"DisableDynamicNetSpeed", disable_dynamic_net_speed ? 1 : 0);
        ini_set_str(path, L"Network", L"ConnectionTimeout", utf8_to_wide(connection_timeout));
        ini_set_int(path, L"Network", L"NetServerMaxTickRate", net_server_max_tick_rate);
        ini_set_str(path, L"Network", L"MaxAutonomousMoveDeltaTime", utf8_to_wide(max_autonomous_move_dt));
        ini_set_int(path, L"Network", L"MoveCombineTuning", move_combine_tuning ? 1 : 0);
        ini_set_str(path, L"Physics", L"MaxPhysicsDeltaTime", utf8_to_wide(max_physics_delta_time));
        ini_set_int(path, L"Physics", L"PhysicsFixedRate", physics_fixed_rate);
        ini_set_str(path, L"Physics", L"MinDistForNetRBCorrection", utf8_to_wide(min_dist_net_rb_corr));

        ini_set_int(path, L"Gyro", L"Enabled", gyro_enabled ? 1 : 0);
        ini_set_str(path, L"Gyro", L"Engine", utf8_to_wide(gyro_engine));
        ini_set_int(path, L"Gyro", L"XInputMode", gyro_xinput_mode);
        ini_set_int(path, L"Gyro", L"NintendoLabels", gyro_nintendo_labels ? 1 : 0);
        ini_set_int(path, L"Gyro", L"FlickStick", gyro_flick_stick ? 1 : 0);
        ini_set_int(path, L"Gyro", L"SensorPacing", gyro_sensor_pacing ? 1 : 0);
        ini_set_str(path, L"Gyro", L"Sensitivity", utf8_to_wide(gyro_sensitivity));
        ini_set_str(path, L"Gyro", L"AdsSensitivity", utf8_to_wide(gyro_ads_sensitivity));
        ini_set_str(path, L"Gyro", L"VehicleScale", utf8_to_wide(gyro_vehicle_scale));
        ini_set_str(path, L"Gyro", L"VehicleBoostScale", utf8_to_wide(gyro_vehicle_boost_scale));
        ini_set_str(path, L"Gyro", L"Smoothing", utf8_to_wide(gyro_smoothing));
        ini_set_str(path, L"Gyro", L"SpeedDeadzoneDps", utf8_to_wide(gyro_speed_deadzone));
        ini_set_str(path, L"Gyro", L"TighteningDps", utf8_to_wide(gyro_tightening));
        ini_set_str(path, L"Gyro", L"Activation", utf8_to_wide(gyro_activation));
        ini_set_str(path, L"Gyro", L"ActivationButton", utf8_to_wide(gyro_button));
        ini_set_str(path, L"Gyro", L"AdsProfileButton", utf8_to_wide(gyro_ads_button));
        ini_set_str(path, L"Gyro", L"AdsProfileMode", utf8_to_wide(gyro_ads_mode));
        ini_set_int(path, L"Gyro", L"InvertX", gyro_invert_x ? 1 : 0);
        ini_set_int(path, L"Gyro", L"InvertY", gyro_invert_y ? 1 : 0);
        ini_set_int(path, L"Gyro", L"PanelKey", gyro_panel_key);

        ini_set_int(path, L"StickCamera", L"Enabled", stick_camera ? 1 : 0);
        ini_set_int(path, L"StickCamera", L"Speed", stick_speed);
        ini_set_int(path, L"StickCamera", L"SpeedPitch", stick_speed_pitch);
        ini_set_str(path, L"StickCamera", L"AdsScale", utf8_to_wide(stick_ads_scale));
        ini_set_str(path, L"StickCamera", L"VehicleScale", utf8_to_wide(stick_vehicle_scale));
        ini_set_str(path, L"StickCamera", L"VehicleBoostScale", utf8_to_wide(stick_vehicle_boost_scale));
        ini_set_int(path, L"StickCamera", L"Deadzone", stick_deadzone);
        ini_set_str(path, L"StickCamera", L"Curve", utf8_to_wide(stick_curve));
        ini_set_int(path, L"StickCamera", L"Edge", stick_edge);
        ini_set_int(path, L"StickCamera", L"EdgeSpeed", stick_edge_speed);
        ini_set_int(path, L"StickCamera", L"EdgeRamp", stick_edge_ramp);
        ini_set_int(path, L"StickCamera", L"InvertY", stick_invert_y ? 1 : 0);
        ini_set_str(path, L"StickCamera", L"PassButtons", utf8_to_wide(stick_pass_buttons));

        ini_set_int(path, L"Display", L"Borderless", borderless ? 1 : 0);
        ini_set_int(path, L"Display", L"BorderlessWidth", borderless_width);
        ini_set_int(path, L"Display", L"BorderlessHeight", borderless_height);
        ini_set_int(path, L"Display", L"TargetFPS", target_fps);
        ini_set_int(path, L"Display", L"LogFps", log_fps ? 1 : 0);

        ini_set_int(path, L"Plugins", L"EnableAsiLoader", asi_loader_enabled ? 1 : 0);

        ini_set_int(path, L"Fixes", L"DisableMouseSmoothing", disable_mouse_smoothing ? 1 : 0);
        ini_set_int(path, L"Fixes", L"FixMouseYBind", fix_mouse_y_bind ? 1 : 0);
        ini_set_str(path, L"Fixes", L"UIJoystickDeadZone", utf8_to_wide(ui_joystick_deadzone));
        ini_set_int(path, L"Fixes", L"TexturePoolSizeMB", texture_pool_size_mb);
        ini_set_int(path, L"Fixes", L"DisableTelemetry", disable_telemetry ? 1 : 0);
        ini_set_int(path, L"Fixes", L"FastTeletraanUI", fast_teletraan_ui ? 1 : 0);

        ini_set_int(path, L"Unlocks", L"UnlockAllDLC", unlock_all_dlc ? 1 : 0);
        ini_set_int(path, L"Unlocks", L"UnlockAllProgression", unlock_all_progression ? 1 : 0);
        ini_set_int(path, L"Unlocks", L"UnlockStoreAndProgression", unlock_store_progression ? 1 : 0);
        ini_set_int(path, L"Unlocks", L"UnlockHiddenPlaylists", unlock_hidden_playlists ? 1 : 0);

        ini_set_int(path, L"Save", L"LocalSaveEnabled", local_save_enabled ? 1 : 0);
        ini_set_int(path, L"Save", L"SeedPublisherCache", seed_publisher_cache ? 1 : 0);
        ini_set_int(path, L"Save", L"UpstreamMatchmakingRelay", upstream_mm_relay ? 1 : 0);

        ini_set_int(path, L"Diagnostics", L"EnableDiagnosticLog", enable_diag_log ? 1 : 0);
    }

    // Apply gyro settings directly into Binaries\Gyro4All\Gyro4All.ini
    // Only write verified GyroLib keys into gyrolib.ini when it already exists (let GyroLib generate its valid schema on first run).
    void sync_to_gyro4all(const std::wstring& game_root) const {
        std::wstring gdir = game_root + L"\\Binaries\\Gyro4All";
        CreateDirectoryW(gdir.c_str(), nullptr);
        std::wstring gini = gdir + L"\\Gyro4All.ini";
        ini_set_int(gini, L"Gyro4All", L"Enabled", gyro_enabled ? 1 : 0);
        ini_set_str(gini, L"Gyro4All", L"Engine", utf8_to_wide(gyro_engine));
        ini_set_int(gini, L"Gyro4All", L"XInput", gyro_xinput_mode);
        ini_set_int(gini, L"Gyro4All", L"XInputNintendoLabels", gyro_nintendo_labels ? 1 : 0);
        ini_set_int(gini, L"Gyro4All", L"XInputTouchpadBack", 1);
        ini_set_int(gini, L"Gyro4All", L"SensorPacing", gyro_sensor_pacing ? 1 : 0);
        ini_set_int(gini, L"Gyro4All", L"StickCamera", (stick_camera && gyro_engine == "TFOC") ? 1 : 0);
        ini_set_int(gini, L"Gyro4All", L"StickSpeed", stick_speed);
        ini_set_int(gini, L"Gyro4All", L"StickSpeedPitch", stick_speed_pitch);
        ini_set_int(gini, L"Gyro4All", L"StickDeadzone", stick_deadzone);
        ini_set_str(gini, L"Gyro4All", L"StickCurve", utf8_to_wide(stick_curve));
        ini_set_int(gini, L"Gyro4All", L"StickEdge", stick_edge);
        ini_set_int(gini, L"Gyro4All", L"StickEdgeSpeed", stick_edge_speed);
        ini_set_int(gini, L"Gyro4All", L"StickEdgeRamp", stick_edge_ramp);
        ini_set_str(gini, L"Gyro4All", L"StickAdsScale", utf8_to_wide(stick_ads_scale));
        ini_set_str(gini, L"Gyro4All", L"StickVehicleScale", utf8_to_wide(stick_vehicle_scale));
        ini_set_str(gini, L"Gyro4All", L"StickVehicleBoostScale", utf8_to_wide(stick_vehicle_boost_scale));
        ini_set_str(gini, L"Gyro4All", L"GyroVehicleScale", utf8_to_wide(gyro_vehicle_scale));
        ini_set_str(gini, L"Gyro4All", L"GyroVehicleBoostScale", utf8_to_wide(gyro_vehicle_boost_scale));
        ini_set_int(gini, L"Gyro4All", L"StickInvertY", stick_invert_y ? 1 : 0);
        ini_set_str(gini, L"Gyro4All", L"StickCameraPassButtons", utf8_to_wide(stick_pass_buttons));
        ini_set_str(gini, L"Gyro4All", L"AdsProfileButton", utf8_to_wide(gyro_ads_button));
        ini_set_str(gini, L"Gyro4All", L"AdsProfileMode", utf8_to_wide(gyro_ads_mode));
        ini_set_int(gini, L"Gyro4All", L"PanelKey", gyro_panel_key);

        // Update verified GyroLib schema=0.2.0 keys if GyroLib has already created gyrolib.ini
        std::wstring glini = gdir + L"\\gyrolib.ini";
        HANDLE hf = CreateFileW(glini.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hf == INVALID_HANDLE_VALUE) return;

        // Exact GyroLib schema=0.2.0 enums from gyrolib.h:
        // GL_ALWAYS=0, GL_HOLD=3, GL_TOGGLE=4
        int act_val = (gyro_activation == "hold") ? 3 : (gyro_activation == "toggle" ? 4 : 0);
        // GL_SIDE_OFF=0, GL_SIDE_LEFT=1 (LT), GL_SIDE_RIGHT=2 (RT)
        // activation.button: 0=off, SDL_GamepadButton ordinal + 1:
        //   A=1, B=2, X=3, Y=4, Back=5, Guide=6, Start=7, L3=8, R3=9, LB=10, RB=11
        int act_trigger = 0;
        int act_button = 0;
        if (act_val != 0) {
            if (gyro_button == "LT" || gyro_button == "L2") act_trigger = 1;
            else if (gyro_button == "RT" || gyro_button == "R2") act_trigger = 2;
            else if (gyro_button == "A") act_button = 1;
            else if (gyro_button == "B") act_button = 2;
            else if (gyro_button == "X") act_button = 3;
            else if (gyro_button == "Y") act_button = 4;
            else if (gyro_button == "Back") act_button = 5;
            else if (gyro_button == "Start") act_button = 7;
            else if (gyro_button == "L3") act_button = 8;
            else if (gyro_button == "R3") act_button = 9;
            else if (gyro_button == "LB" || gyro_button == "L1") act_button = 10;
            else if (gyro_button == "RB" || gyro_button == "R1") act_button = 11;
            else act_trigger = 1; // safe default: LT
        }
        int smooth_ms = 0;
        try {
            double sm = std::stod(gyro_smoothing);
            if (sm < 0.0) sm = 0.0;
            // tfoc_fix.ini stores seconds by default (e.g. 0.02 = 20 ms); if >= 1 treat as ms directly
            smooth_ms = static_cast<int>(sm < 1.0 ? (sm * 1000.0 + 0.5) : (sm + 0.5));
        } catch (...) {
            smooth_ms = 0;
        }
        bool override_ads = (!gyro_ads_sensitivity.empty() && gyro_ads_sensitivity != gyro_sensitivity);

        std::vector<std::pair<std::string, std::string>> updates = {
            {"context.1.sensitivity_x", gyro_sensitivity},
            {"context.1.sensitivity_y", gyro_sensitivity},
            {"context.1.gyro.activation", std::to_string(act_val)},
            {"context.1.activation.button", std::to_string(act_button)},
            {"context.1.activation.trigger", std::to_string(act_trigger)},
            {"context.1.gyro.invert_x", gyro_invert_x ? "1" : "0"},
            {"context.1.gyro.invert_y", gyro_invert_y ? "1" : "0"},
            {"context.1.gyro.smoothing_ms", std::to_string(smooth_ms)},
            {"context.1.gyro.speed_deadzone_dps", gyro_speed_deadzone},
            {"context.1.gyro.tightening_dps", gyro_tightening},
            {"context.1.flick.mode", gyro_flick_stick ? "1" : "0"},
            {"context.1001.inherit", override_ads ? "0" : "1"},
            {"ui.language", "zh-CN"},
        };

        std::vector<std::string> lines;
        std::vector<bool> applied(updates.size(), false);
        bool has_ads_sx = false, has_ads_sy = false;
        size_t ads_inherit_idx = static_cast<size_t>(-1);
        DWORD sz = GetFileSize(hf, nullptr);
        if (sz > 0 && sz < 1024 * 1024) {
            std::string raw(sz, '\0');
            DWORD rd = 0;
            ReadFile(hf, raw.data(), sz, &rd, nullptr);
            std::istringstream iss(raw);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                size_t eq = line.find('=');
                if (eq != std::string::npos) {
                    std::string k = line.substr(0, eq);
                    while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
                    if (k == "context.1001.sensitivity_x") {
                        has_ads_sx = true;
                        if (override_ads) line = "context.1001.sensitivity_x=" + gyro_ads_sensitivity;
                    } else if (k == "context.1001.sensitivity_y") {
                        has_ads_sy = true;
                        if (override_ads) line = "context.1001.sensitivity_y=" + gyro_ads_sensitivity;
                    } else {
                        for (size_t i = 0; i < updates.size(); ++i) {
                            if (k == updates[i].first) {
                                line = updates[i].first + "=" + updates[i].second;
                                applied[i] = true;
                                if (k == "context.1001.inherit") ads_inherit_idx = lines.size();
                                break;
                            }
                        }
                    }
                }
                lines.push_back(std::move(line));
            }
        }
        CloseHandle(hf);
        // Only write back if we found existing valid schema keys (never corrupt/invent unknown schema)
        bool any_applied = false;
        for (bool a : applied) if (a) any_applied = true;
        if (!any_applied) return;
        if (override_ads && ads_inherit_idx != static_cast<size_t>(-1)) {
            size_t ins = ads_inherit_idx + 1;
            if (!has_ads_sx) { lines.insert(lines.begin() + ins, "context.1001.sensitivity_x=" + gyro_ads_sensitivity); ++ins; }
            if (!has_ads_sy) { lines.insert(lines.begin() + ins, "context.1001.sensitivity_y=" + gyro_ads_sensitivity); }
        }
        std::string out;
        for (const auto& l : lines) out += l + "\r\n";
        HANDLE hw = CreateFileW(glini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hw != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            WriteFile(hw, out.data(), static_cast<DWORD>(out.size()), &wr, nullptr);
            CloseHandle(hw);
        }
    }
};

// Simple JSON escaping
inline std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

// Simple flat JSON string/int extractor (for our own loopback control API responses)
inline std::string json_get_str(const std::string& json, const std::string& key, const std::string& def = "") {
    std::string needle = "\"" + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return def;
    p = json.find(':', p + needle.size());
    if (p == std::string::npos) return def;
    ++p;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
    if (p >= json.size() || json[p] != '"') return def;
    ++p;
    std::string out;
    while (p < json.size() && json[p] != '"') {
        if (json[p] == '\\' && p + 1 < json.size()) {
            ++p;
            switch (json[p]) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case '\\': out.push_back('\\'); break;
                case '"': out.push_back('"'); break;
                default: out.push_back(json[p]); break;
            }
        } else {
            out.push_back(json[p]);
        }
        ++p;
    }
    return out;
}

inline int64_t json_get_int(const std::string& json, const std::string& key, int64_t def = 0) {
    std::string needle = "\"" + key + "\"";
    size_t p = json.find(needle);
    if (p == std::string::npos) return def;
    p = json.find(':', p + needle.size());
    if (p == std::string::npos) return def;
    ++p;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t')) ++p;
    if (p >= json.size()) return def;
    try {
        return std::stoll(json.substr(p));
    } catch (...) {
        return def;
    }
}

// Minimal HTTP/1.1 client for 127.0.0.1 control APIs (non-blocking connect so closed ports return fast!)
inline bool http_local_request(int port, const std::string& method, const std::string& path,
                               const std::string& body, std::string& resp_body, int timeout_ms = 600) {
    resp_body.clear();
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;

    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    int cr = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    if (cr != 0) {
        int err = WSAGetLastError();
        if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
            closesocket(s);
            return false;
        }
        fd_set wfds, efds;
        FD_ZERO(&wfds); FD_SET(s, &wfds);
        FD_ZERO(&efds); FD_SET(s, &efds);
        timeval tv{};
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        int sr = select(0, nullptr, &wfds, &efds, &tv);
        if (sr <= 0 || FD_ISSET(s, &efds)) {
            closesocket(s);
            return false;
        }
        int so_err = 0;
        int slen = sizeof(so_err);
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &slen) != 0 || so_err != 0) {
            closesocket(s);
            return false;
        }
    }

    nonblock = 0;
    ioctlsocket(s, FIONBIO, &nonblock);
    DWORD tv_io = static_cast<DWORD>(timeout_ms);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv_io), sizeof(tv_io));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv_io), sizeof(tv_io));

    std::ostringstream req;
    req << method << " " << path << " HTTP/1.1\r\n"
        << "Host: 127.0.0.1:" << port << "\r\n"
        << "Connection: close\r\n";
    if (!body.empty()) {
        req << "Content-Type: application/json\r\n"
            << "Content-Length: " << body.size() << "\r\n";
    }
    req << "\r\n" << body;
    std::string r = req.str();
    if (send(s, r.data(), static_cast<int>(r.size()), 0) <= 0) {
        closesocket(s);
        return false;
    }

    std::string raw;
    char buf[4096];
    int n = 0;
    while ((n = recv(s, buf, sizeof(buf), 0)) > 0) {
        raw.append(buf, n);
        if (raw.size() > 1024 * 1024) break;
    }
    closesocket(s);
    size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos) return false;
    resp_body = raw.substr(hdr_end + 4);
    return raw.find(" 200 ") != std::string::npos;
}

} // namespace tfoc::cfg
