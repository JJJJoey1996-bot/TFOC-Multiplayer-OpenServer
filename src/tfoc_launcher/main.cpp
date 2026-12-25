// Transformers: Fall of Cybertron - Steam-Style Launcher (Win32 + GDI+)
// Aesthetic: Authentic Steam Settings dark slate/charcoal + Steam Blue (#1A9FFF), sharp rectangular layout,
// crisp white Microsoft YaHei UI typography. 100% async background I/O (zero UI lag).

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>

#include "../common/tfoc_config.hpp"
#include "../common/pe_laa.hpp"
#include "banners_data.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")

using namespace Gdiplus;

namespace {

// ==================== Authentic Steam Settings Palette ====================
inline Color C(BYTE r, BYTE g, BYTE b, BYTE a = 255) { return Color(a, r, g, b); }

const Color kColSidebar      = C(35, 38, 46);     // #23262E (exact Steam Properties sidebar)
const Color kColTopBar       = C(23, 26, 31);     // #171A1F
const Color kColCanvas       = C(27, 30, 35);     // #1B1E23 (exact Steam Properties body)
const Color kColRow          = C(37, 41, 50);     // #252932 (borderless soft elevated row)
const Color kColRowHover     = C(47, 52, 63);     // #2F343F
const Color kColNavActive    = C(55, 61, 74);     // #373D4A (exact Steam active nav item)
const Color kColPillActive   = C(59, 65, 77);     // #3B414D (exact Steam rounded pill option)
const Color kColInputBg      = C(20, 23, 28);     // #14171C
const Color kColBorder       = C(45, 50, 60);     // #2D323C (very subtle hairline only where needed)
const Color kColBorderStrong = C(68, 76, 89);     // #444C59
const Color kColBlue         = C(26, 159, 255);   // #1A9FFF (Steam Blue for toggles/sliders/links)
const Color kColBlueHover    = C(56, 178, 255);   // #38B2FF
const Color kColBlueSoft     = C(29, 49, 69);     // #1D3145
const Color kColPlayTop      = C(83, 185, 42);    // #53B92A (exact Steam Play button green)
const Color kColPlayBot      = C(56, 152, 33);    // #389821
const Color kColPlayHovTop   = C(102, 206, 58);   // #66CE3A
const Color kColPlayHovBot   = C(68, 172, 43);    // #44AC2B
const Color kColBtnSec       = C(52, 57, 67);     // #343943
const Color kColBtnSecHover  = C(65, 72, 84);     // #414854
const Color kColText         = C(240, 243, 247);  // #F0F3F7
const Color kColMuted        = C(164, 174, 188);  // #A4AEBC
const Color kColMutedDim     = C(118, 128, 142);  // #76808E
const Color kColWarn         = C(224, 164, 88);   // muted orange for warnings only
const Color kColError        = C(224, 108, 117);  // muted coral for errors only

// Layout dimensions
constexpr int kWinW = 1140;
constexpr int kWinH = 720;
constexpr int kTopH = 44;
constexpr int kStatusH = 34;
constexpr int kNavW = 188;
constexpr int kBodyY = kTopH;
constexpr int kBodyH = kWinH - kTopH - kStatusH;
constexpr int kMainX = kNavW;
constexpr int kMainW = kWinW - kNavW;

// Custom WM_APP messages
constexpr UINT WM_APP_STATE   = WM_APP + 1;
constexpr UINT WM_APP_TOAST   = WM_APP + 2;
constexpr UINT WM_APP_LAUNCH  = WM_APP + 3;
constexpr UINT WM_APP_EDIT_OK = WM_APP + 4;

enum Page { PAGE_PLAY = 0, PAGE_CONTROLS = 1, PAGE_DISPLAY = 2 };
enum CtrlSubTab { SUB_GYRO = 0, SUB_STICK = 1 };

struct RoomItem {
    std::string lobby_id;
    std::string host_steam_id;
    std::string host_name;
    std::string mode;
    int players = 1;
    int max_players = 10;
};

struct PeerItem {
    std::string steam_id;
    std::string name;
    std::string rp;
    std::string session_id;
    bool in_room = false;
    std::string source;
};

struct InviteItem {
    uint64_t id = 0;
    std::string from_steam_id;
    std::string from_name;
    std::string session_id;
};

struct LiveState {
    bool srv_ok = false;
    bool rly_ok = false;
    bool steam_connected = false;
    std::string steam_id;
    std::string persona_name;
    std::string sdr_status = "Initializing";
    std::string health = "warn"; // ok | warn | error
    int ping_ms = -1;            // peer ping (if connected)
    int relay_ping_ms = -1;      // local PC -> closest Steam SDR POP node ping!
    std::string relay_pop;       // e.g. "hkg", "tyo", "sin"
    int quality_pct = -1;
    std::string error_code;
    std::string error_detail;
    bool failover_active = false;
    std::string role = "idle";
    std::string active_lobby_id;
    std::string host_steam_id;
    bool pe_valid = false;
    bool pe_laa = false;
    bool has_gyro = false;
    std::vector<RoomItem> rooms;
    std::vector<PeerItem> peers;
    std::vector<InviteItem> invites;
    bool local_in_room = false;
    std::string local_session_id;
};

struct HitZone {
    RectF rect;
    std::string id;
    int tag = 0;
    bool slider = false;
    float min_v = 0.0f;
    float max_v = 1.0f;
    float step = 0.1f;
};

// ==================== Global State ====================
ULONG_PTR g_gdip_token = 0;
HWND g_hwnd = nullptr;
HWND g_name_edit = nullptr;
HFONT g_edit_font = nullptr;
HBRUSH g_edit_brush = nullptr;
bool g_editing_name = false;
RectF g_name_box_rect{};

Gdiplus::Image* g_banners[3] = {nullptr, nullptr, nullptr};
HICON g_app_icon_lg = nullptr;
HICON g_app_icon_sm = nullptr;
uint64_t g_last_flash_invite_id = 0;

Gdiplus::Image* load_mem_image(const uint8_t* data, size_t sz) {
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!hg) return nullptr;
    void* dst = GlobalLock(hg);
    if (!dst) { GlobalFree(hg); return nullptr; }
    std::memcpy(dst, data, sz);
    GlobalUnlock(hg);
    IStream* strm = nullptr;
    if (CreateStreamOnHGlobal(hg, TRUE, &strm) != S_OK || !strm) {
        GlobalFree(hg);
        return nullptr;
    }
    Gdiplus::Image* img = Gdiplus::Image::FromStream(strm);
    strm->Release();
    return img;
}

std::wstring g_root;
std::wstring g_ini_path;
std::wstring g_font_family = L"Microsoft YaHei UI";

std::mutex g_cfg_mu;
tfoc::cfg::FixConfig g_cfg;
tfoc::cfg::FixConfig g_ui_cfg;

LiveState g_ui_live;

Page g_page = PAGE_PLAY;
CtrlSubTab g_ctrl_sub = SUB_GYRO;

std::vector<HitZone> g_hits;
std::string g_hover_id;
std::string g_drag_slider_id;
int g_room_scroll = 0;
int g_peer_scroll = 0;

std::wstring g_toast_text;
bool g_toast_is_err = false;
ULONGLONG g_toast_until_ms = 0;
bool g_dirty_cfg = false;

std::mutex g_proc_mu;
HANDLE g_proc_server = nullptr;
HANDLE g_proc_relay = nullptr;
HANDLE g_bg_job = nullptr;

std::atomic<bool> g_running{true};
std::atomic<bool> g_launching{false};
std::atomic<bool> g_busy_net{false};
HANDLE g_wake_evt = nullptr;
std::thread g_poll_thread;

// ==================== Helpers ====================
bool file_exists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

tfoc::cfg::FixConfig get_cfg_copy() {
    std::lock_guard<std::mutex> lk(g_cfg_mu);
    return g_cfg;
}

void set_cfg_locked(const tfoc::cfg::FixConfig& c) {
    std::lock_guard<std::mutex> lk(g_cfg_mu);
    g_cfg = c;
}

double parse_d(const std::string& s, double def) {
    if (s.empty()) return def;
    try { return std::stod(s); } catch (...) { return def; }
}

std::string fmt_f(double v, int dec = 2) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(dec) << v;
    std::string out = os.str();
    if (dec > 1) {
        while (out.size() > 1 && out.back() == '0' && out[out.size() - 2] != '.') out.pop_back();
    }
    return out;
}

std::wstring short_code_from_id(const std::string& steam_id, const std::string& fallback_name) {
    uint64_t h = 14695981039346656037ULL;
    const std::string& src = (!steam_id.empty() && steam_id != "0") ? steam_id : fallback_name;
    for (unsigned char c : src) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    static const wchar_t kA[] = L"ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::wstring out = L"ID ";
    for (int i = 0; i < 8; ++i) {
        if (i == 4) out.push_back(L'-');
        out.push_back(kA[(h >> (i * 5)) & 31]);
    }
    return out;
}

std::wstring pop_display_name(const std::string& code) {
    if (code.empty()) return L"Steam 中继";
    std::string c = code;
    for (auto& ch : c) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (c.rfind("hkg", 0) == 0) return L"香港 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("tyo", 0) == 0) return L"东京 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("osa", 0) == 0) return L"大阪 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("sin", 0) == 0 || c.rfind("sgp", 0) == 0) return L"新加坡 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("icn", 0) == 0 || c.rfind("seo", 0) == 0) return L"首尔 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("tpe", 0) == 0) return L"台北 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("sha", 0) == 0) return L"上海 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("pek", 0) == 0 || c.rfind("pvg", 0) == 0) return L"北京 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("can", 0) == 0) return L"广州 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("tsn", 0) == 0) return L"天津 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("ctu", 0) == 0) return L"成都 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("lax", 0) == 0) return L"洛杉矶 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("sea", 0) == 0) return L"西雅图 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("syd", 0) == 0) return L"悉尼 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("fra", 0) == 0) return L"法兰克福 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    if (c.rfind("bom", 0) == 0) return L"孟买 (" + tfoc::cfg::utf8_to_wide(c) + L")";
    return L"节点 " + tfoc::cfg::utf8_to_wide(c);
}

void detect_steam_font() {
    // Steam on Windows uses Microsoft YaHei UI for crisp ClearType rendering at every size.
    InstalledFontCollection fc;
    int count = fc.GetFamilyCount();
    std::vector<FontFamily> fams(count);
    int found = 0;
    fc.GetFamilies(count, fams.data(), &found);
    wchar_t buf[LF_FACESIZE]{};
    for (int i = 0; i < found; ++i) {
        fams[i].GetFamilyName(buf);
        if (_wcsicmp(buf, L"Microsoft YaHei UI") == 0) {
            g_font_family = L"Microsoft YaHei UI";
            return;
        }
    }
    g_font_family = L"Microsoft YaHei";
}

void show_toast(const std::wstring& msg, bool err = false, DWORD ms = 3200) {
    g_toast_text = msg;
    g_toast_is_err = err;
    g_toast_until_ms = GetTickCount64() + ms;
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

void post_toast(const std::wstring& msg, bool err = false) {
    if (!g_running || !g_hwnd) return;
    auto* p = new std::pair<std::wstring, bool>(msg, err);
    if (!PostMessageW(g_hwnd, WM_APP_TOAST, 0, reinterpret_cast<LPARAM>(p))) delete p;
}

std::wstring cn_error_reason(const LiveState& st) {
    if (!st.rly_ok) return L"中继组件正在启动中...";
    const std::string& code = st.error_code.empty() ? st.sdr_status : st.error_code;
    if (code == "SteamNotRunning") return L"未检测到 Steam 客户端，请先启动并登录 Steam";
    if (code == "NotLoggedIn") return L"Steam 尚未登录，请在 Steam 中登录后重试";
    if (code == "LoadFailed" || code == "ExportMissing") return L"无法加载 Steam 运行库 (steamclient64.dll)";
    if (code == "ClientFailed" || code == "InterfaceMissing") return L"Steam 接口版本不兼容或初始化失败";
    if (code == "HostLost") return L"房主已离线，正在自动切换服务器...";
    if (code == "JoinFailed") return L"加入房间失败，正在自动创建新服务器";
    if (code == "CreateFailed") return L"创建 Steam 中继房间失败，请检查网络";
    if (code == "InitializingRelay" || code == "Initializing") return L"正在连接并测量 Steam 中继节点延迟...";
    if (!st.error_detail.empty() && code != "Ready") {
        return L"Steam 中继异常 (" + tfoc::cfg::utf8_to_wide(code) + L")";
    }
    return L"未知原因导致 Steam 中继连接失败";
}

// ==================== Background Services ====================
bool is_api_alive_fast(int port) {
    std::string body;
    return tfoc::cfg::http_local_request(port, "GET", "/status", "", body, 180);
}

bool spawn_bg(const std::wstring& exe, const std::wstring& args, HANDLE& slot) {
    if (!g_running || !file_exists(exe)) return false;
    std::wstring cmd = L"\"" + exe + L"\"" + (args.empty() ? L"" : (L" " + args));
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, g_root.c_str(), &si, &pi)) {
        return false;
    }
    if (g_bg_job) AssignProcessToJobObject(g_bg_job, pi.hProcess);
    CloseHandle(pi.hThread);
    std::lock_guard<std::mutex> lk(g_proc_mu);
    if (slot) CloseHandle(slot);
    slot = pi.hProcess;
    return true;
}

void shutdown_bg_services_sync() {
    auto cfg = get_cfg_copy();
    std::string r;
    tfoc::cfg::http_local_request(cfg.relay_api_port, "POST", "/shutdown", "{}", r, 350);
    tfoc::cfg::http_local_request(cfg.server_api_port, "POST", "/shutdown", "{}", r, 350);

    HANDLE hr = nullptr, hs = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_proc_mu);
        hr = g_proc_relay; g_proc_relay = nullptr;
        hs = g_proc_server; g_proc_server = nullptr;
    }
    auto wait_or_kill = [](HANDLE h) {
        if (!h) return;
        if (WaitForSingleObject(h, 1500) != WAIT_OBJECT_0) {
            TerminateProcess(h, 0);
            WaitForSingleObject(h, 500);
        }
        CloseHandle(h);
    };
    wait_or_kill(hr);
    wait_or_kill(hs);
}

bool ensure_services_running_bg(const tfoc::cfg::FixConfig& cfg) {
    if (!is_api_alive_fast(cfg.server_api_port)) {
        spawn_bg(g_root + L"\\tfoc_server.exe", L"", g_proc_server);
        for (int i = 0; i < 20 && g_running; ++i) {
            if (is_api_alive_fast(cfg.server_api_port)) break;
            Sleep(100);
        }
    }
    bool spawned = false;
    if (!is_api_alive_fast(cfg.relay_api_port)) {
        spawned = spawn_bg(g_root + L"\\tfoc_steam_relay.exe", L"--auto", g_proc_relay);
        for (int i = 0; i < 25 && g_running; ++i) {
            if (is_api_alive_fast(cfg.relay_api_port)) break;
            Sleep(100);
        }
    }
    return spawned;
}

std::vector<RoomItem> parse_rooms(const std::string& json) {
    std::vector<RoomItem> out;
    size_t pos = json.find("\"rooms\"");
    if (pos == std::string::npos) return out;
    pos = json.find('[', pos);
    if (pos == std::string::npos) return out;
    while (true) {
        size_t a = json.find('{', pos);
        if (a == std::string::npos) break;
        size_t b = json.find('}', a);
        if (b == std::string::npos) break;
        std::string obj = json.substr(a, b - a + 1);
        RoomItem r;
        r.lobby_id = tfoc::cfg::json_get_str(obj, "lobby_id", "");
        r.host_steam_id = tfoc::cfg::json_get_str(obj, "host_steam_id", "");
        r.host_name = tfoc::cfg::json_get_str(obj, "host_name", "");
        if (r.host_name.empty()) r.host_name = tfoc::cfg::json_get_str(obj, "name", "Player");
        r.mode = tfoc::cfg::json_get_str(obj, "mode", "MP");
        r.players = static_cast<int>(tfoc::cfg::json_get_int(obj, "players", 1));
        r.max_players = static_cast<int>(tfoc::cfg::json_get_int(obj, "max_players", 10));
        if (!r.lobby_id.empty()) out.push_back(std::move(r));
        pos = b + 1;
    }
    return out;
}

std::vector<InviteItem> parse_invites(const std::string& json) {
    std::vector<InviteItem> out;
    size_t pos = json.find("\"invites\"");
    if (pos == std::string::npos) return out;
    pos = json.find('[', pos);
    if (pos == std::string::npos) return out;
    while (true) {
        size_t a = json.find('{', pos);
        if (a == std::string::npos) break;
        size_t b = json.find('}', a);
        if (b == std::string::npos) break;
        std::string obj = json.substr(a, b - a + 1);
        InviteItem iv;
        iv.id = static_cast<uint64_t>(tfoc::cfg::json_get_int(obj, "id", 0));
        iv.from_steam_id = tfoc::cfg::json_get_str(obj, "from_steam_id", "");
        iv.from_name = tfoc::cfg::json_get_str(obj, "from_name", "Player");
        iv.session_id = tfoc::cfg::json_get_str(obj, "session_id", "");
        if (iv.id != 0 && !iv.session_id.empty()) out.push_back(std::move(iv));
        pos = b + 1;
    }
    return out;
}

std::vector<PeerItem> parse_peers(const std::string& json) {
    std::vector<PeerItem> out;
    size_t pos = json.find("\"peers\"");
    if (pos == std::string::npos) return out;
    pos = json.find('[', pos);
    if (pos == std::string::npos) return out;
    while (true) {
        size_t a = json.find('{', pos);
        if (a == std::string::npos) break;
        size_t b = json.find('}', a);
        if (b == std::string::npos) break;
        std::string obj = json.substr(a, b - a + 1);
        PeerItem p;
        p.steam_id = tfoc::cfg::json_get_str(obj, "steam_id", "");
        p.name = tfoc::cfg::json_get_str(obj, "name", "");
        p.rp = tfoc::cfg::json_get_str(obj, "rp", "");
        p.session_id = tfoc::cfg::json_get_str(obj, "session_id", "");
        p.in_room = (obj.find("\"in_room\":true") != std::string::npos) || !p.session_id.empty();
        p.source = tfoc::cfg::json_get_str(obj, "source", "steam_relay");
        if (!p.steam_id.empty() && !p.name.empty()) out.push_back(std::move(p));
        pos = b + 1;
    }
    return out;
}

void bg_poll_loop() {
    while (g_running) {
        auto cfg = get_cfg_copy();
        LiveState st;
        st.has_gyro = file_exists(g_root + L"\\Binaries\\winmm.dll") && file_exists(g_root + L"\\Binaries\\Gyro4All\\gyrolib.dll");

        auto pe = tfoc::pe::inspect_pe(g_root + L"\\Binaries\\TFOC.exe");
        st.pe_valid = pe.valid;
        st.pe_laa = pe.is_laa;

        std::string srv_body, rly_body, rooms_body, peers_body;
        st.srv_ok = tfoc::cfg::http_local_request(cfg.server_api_port, "GET", "/status", "", srv_body, 180);
        st.rly_ok = tfoc::cfg::http_local_request(cfg.relay_api_port, "GET", "/status", "", rly_body, 180);

        if (st.rly_ok) {
            st.steam_connected = (rly_body.find("\"connected\":true") != std::string::npos);
            st.steam_id = tfoc::cfg::json_get_str(rly_body, "steam_id", "");
            st.persona_name = tfoc::cfg::json_get_str(rly_body, "persona_name", "");
            st.sdr_status = tfoc::cfg::json_get_str(rly_body, "sdr_status", "Unknown");
            st.health = tfoc::cfg::json_get_str(rly_body, "health", st.steam_connected ? "ok" : "error");
            st.ping_ms = static_cast<int>(tfoc::cfg::json_get_int(rly_body, "ping_ms", -1));
            st.relay_ping_ms = static_cast<int>(tfoc::cfg::json_get_int(rly_body, "relay_ping_ms", -1));
            st.relay_pop = tfoc::cfg::json_get_str(rly_body, "relay_pop", "");
            st.quality_pct = static_cast<int>(tfoc::cfg::json_get_int(rly_body, "quality_pct", -1));
            st.error_code = tfoc::cfg::json_get_str(rly_body, "error_code", "");
            st.error_detail = tfoc::cfg::json_get_str(rly_body, "error_detail", "");
            st.failover_active = (rly_body.find("\"failover_active\":true") != std::string::npos);
            st.role = tfoc::cfg::json_get_str(rly_body, "role", "idle");
            st.active_lobby_id = tfoc::cfg::json_get_str(rly_body, "active_lobby_id", "");
            st.host_steam_id = tfoc::cfg::json_get_str(rly_body, "host_steam_id", "");

            if (tfoc::cfg::http_local_request(cfg.relay_api_port, "GET", "/rooms", "", rooms_body, 220)) {
                st.rooms = parse_rooms(rooms_body);
            }
        } else {
            st.health = "warn";
            st.error_code = "Starting";
        }
        if (st.srv_ok && tfoc::cfg::http_local_request(cfg.server_api_port, "GET", "/peers", "", peers_body, 220)) {
            st.local_in_room = (peers_body.find("\"local_in_room\":true") != std::string::npos);
            st.local_session_id = tfoc::cfg::json_get_str(peers_body, "local_session_id", "");
            st.peers = parse_peers(peers_body);
        }
        std::string inv_body;
        if (st.srv_ok && tfoc::cfg::http_local_request(cfg.server_api_port, "GET", "/invites", "", inv_body, 180)) {
            st.invites = parse_invites(inv_body);
        }

        if (g_running && g_hwnd) {
            auto* payload = new LiveState(std::move(st));
            if (!PostMessageW(g_hwnd, WM_APP_STATE, 0, reinterpret_cast<LPARAM>(payload))) delete payload;
        }

        if (g_wake_evt) WaitForSingleObject(g_wake_evt, 1000);
        else Sleep(1000);
    }
}

void save_config_now(bool notify_toast = true) {
    g_ui_cfg.mode = "steam_relay";
    g_ui_cfg.join_policy = "auto";
    g_ui_cfg.target_fps = 60;
    g_ui_cfg.asi_loader_enabled = true;
    g_ui_cfg.unlock_hidden_playlists = false;
    g_ui_cfg.enable_bd_log = g_ui_cfg.enable_diag_log;
    g_ui_cfg.log_fps = g_ui_cfg.enable_diag_log;
    if (g_ui_cfg.player_name.empty()) {
        g_ui_cfg.player_name = tfoc::cfg::FixConfig::generate_player_code();
    }
    g_ui_cfg.room_name = g_ui_cfg.player_name;
    g_ui_cfg.save(g_ini_path);
    g_ui_cfg.sync_to_gyro4all(g_root);
    set_cfg_locked(g_ui_cfg);
    g_dirty_cfg = false;

    auto c = g_ui_cfg;
    std::thread([c]() {
        std::string js = "{\"player_name\":\"" + tfoc::cfg::json_escape(c.player_name) + "\"}";
        std::string resp;
        tfoc::cfg::http_local_request(c.server_api_port, "POST", "/set_player_name", js, resp, 350);
        tfoc::cfg::http_local_request(c.relay_api_port, "POST", "/set_player_name", js, resp, 350);
    }).detach();

    if (notify_toast) show_toast(L"设置已保存并同步到游戏插件");
}

void auto_bootstrap_async() {
    std::thread([]() {
        auto cfg = get_cfg_copy();
        ensure_services_running_bg(cfg);
        if (g_wake_evt) SetEvent(g_wake_evt);
        std::string resp;
        tfoc::cfg::http_local_request(cfg.relay_api_port, "POST", "/refresh", "{}", resp, 400);
    }).detach();
}

void host_server_async() {
    if (g_busy_net.exchange(true)) return;
    show_toast(L"正在退出原房间并创建你的服务器...");
    std::thread([]() {
        auto cfg = get_cfg_copy();
        ensure_services_running_bg(cfg);
        std::string body = "{\"name\":\"" + tfoc::cfg::json_escape(cfg.player_name) + "\",\"max_players\":" +
                           std::to_string(cfg.max_players) + ",\"mode\":\"MP\"}";
        std::string resp;
        bool ok = tfoc::cfg::http_local_request(cfg.relay_api_port, "POST", "/host", body, resp, 900);
        post_toast(ok ? L"已创建你的服务器，其他玩家现可在列表中加入" : L"创建服务器失败，请确认 Steam 已登录运行", !ok);
        if (g_wake_evt) SetEvent(g_wake_evt);
        g_busy_net = false;
    }).detach();
}

void refresh_rooms_async() {
    show_toast(L"正在刷新服务器列表...");
    std::thread([]() {
        auto cfg = get_cfg_copy();
        std::string resp;
        tfoc::cfg::http_local_request(cfg.relay_api_port, "POST", "/refresh", "{}", resp, 600);
        Sleep(350);
        if (g_wake_evt) SetEvent(g_wake_evt);
    }).detach();
}

void join_room_async(const std::string& lobby_id, const std::string& host_label) {
    if (lobby_id.empty() || g_busy_net.exchange(true)) return;
    show_toast(L"正在切换至「" + tfoc::cfg::utf8_to_wide(host_label) + L"」的服务器...");
    std::thread([lobby_id, host_label]() {
        auto cfg = get_cfg_copy();
        std::string body = "{\"lobby_id\":\"" + tfoc::cfg::json_escape(lobby_id) + "\"}";
        std::string resp;
        bool ok = tfoc::cfg::http_local_request(cfg.relay_api_port, "POST", "/join", body, resp, 1000);
        post_toast(ok ? (L"已请求加入「" + tfoc::cfg::utf8_to_wide(host_label) + L"」") : L"加入服务器失败", !ok);
        if (g_wake_evt) SetEvent(g_wake_evt);
        g_busy_net = false;
    }).detach();
}

void invite_peer_async(const PeerItem& peer) {
    if (g_busy_net.exchange(true)) return;
    show_toast(L"正在向「" + tfoc::cfg::utf8_to_wide(peer.name) + L"」发送邀请...");
    std::thread([peer]() {
        auto cfg = get_cfg_copy();
        std::string js = "{\"target_steam_id\":\"" + tfoc::cfg::json_escape(peer.steam_id) + "\"}";
        std::string resp;
        bool ok = tfoc::cfg::http_local_request(cfg.server_api_port, "POST", "/invite_peer", js, resp, 900);
        if (ok && resp.find("\"ok\":true") != std::string::npos) {
            post_toast(L"已发送邀请！对方可在启动器或 Steam 弹窗中直接点击接受", false);
        } else {
            std::string err = tfoc::cfg::json_get_str(resp, "error", "");
            if (err == "self_not_in_room") {
                post_toast(L"请先在游戏中创建或进入私人/公开房间后，再邀请对方", true);
            } else if (err == "peer_unreachable") {
                post_toast(L"无法送达邀请，请确认对方与你在同一 Steam 中继服务器", true);
            } else {
                post_toast(L"发送邀请失败，请稍后重试", true);
            }
        }
        g_busy_net = false;
    }).detach();
}

void accept_invite_async(const InviteItem& iv) {
    if (g_busy_net.exchange(true)) return;
    show_toast(L"正在接受「" + tfoc::cfg::utf8_to_wide(iv.from_name) + L"」的邀请并直接加入...");
    std::thread([iv]() {
        auto cfg = get_cfg_copy();
        std::string js = "{\"id\":" + std::to_string(iv.id) + "}";
        std::string resp;
        bool ok = tfoc::cfg::http_local_request(cfg.server_api_port, "POST", "/accept_invite", js, resp, 900);
        if (ok && resp.find("\"ok\":true") != std::string::npos) {
            post_toast(L"已向游戏下发直接加入指令，请留意游戏画面跳转", false);
        } else {
            std::string err = tfoc::cfg::json_get_str(resp, "error", "");
            if (err == "game_not_connected") {
                post_toast(L"请先启动游戏进入主菜单后，再点击「接受并加入」", true);
            } else {
                post_toast(L"邀请已过期或加入失败，请让房主重新邀请", true);
            }
        }
        if (g_wake_evt) SetEvent(g_wake_evt);
        g_busy_net = false;
    }).detach();
}

void dismiss_invite_async(uint64_t id) {
    std::thread([id]() {
        auto cfg = get_cfg_copy();
        std::string js = "{\"id\":" + std::to_string(id) + "}";
        std::string resp;
        tfoc::cfg::http_local_request(cfg.server_api_port, "POST", "/dismiss_invite", js, resp, 400);
        if (g_wake_evt) SetEvent(g_wake_evt);
    }).detach();
}

void force_join_peer_async(const PeerItem& peer) {
    if (g_busy_net.exchange(true)) return;
    show_toast(L"正在直接加入「" + tfoc::cfg::utf8_to_wide(peer.name) + L"」的房间...");
    std::thread([peer]() {
        auto cfg = get_cfg_copy();
        std::ostringstream js;
        js << "{\"target_steam_id\":\"" << tfoc::cfg::json_escape(peer.steam_id)
           << "\",\"session_id\":\"" << tfoc::cfg::json_escape(peer.session_id) << "\"}";
        std::string resp;
        bool ok = tfoc::cfg::http_local_request(cfg.server_api_port, "POST", "/force_join", js.str(), resp, 900);
        if (ok && resp.find("\"ok\":true") != std::string::npos) {
            post_toast(L"已向游戏下发直接加入指令（无需游戏内接受按钮）", false);
        } else {
            std::string err = tfoc::cfg::json_get_str(resp, "error", "");
            if (err == "game_not_connected") {
                post_toast(L"请先启动游戏进入主菜单后，再点击「强制加入」", true);
            } else if (err == "no_active_session") {
                post_toast(L"该玩家当前尚未创建或进入任何房间", true);
            } else {
                post_toast(L"强制加入失败，请确认双方在同一服务器", true);
            }
        }
        g_busy_net = false;
    }).detach();
}

void launch_game_async() {
    if (g_launching.exchange(true)) return;
    if (g_dirty_cfg) save_config_now(false);
    show_toast(L"正在启动游戏...");
    std::thread([]() {
        auto cfg = get_cfg_copy();
        std::wstring game_exe = g_root + L"\\Binaries\\TFOC.exe";
        if (!file_exists(game_exe)) {
            post_toast(L"未找到 Binaries\\TFOC.exe，请将补丁覆盖到游戏根目录", true);
            g_launching = false;
            return;
        }
        auto pe = tfoc::pe::inspect_pe(game_exe);
        if (pe.valid && (!pe.is_laa || pe.is_aslr)) {
            std::wstring pmsg;
            tfoc::pe::enable_laa_with_backup(game_exe, pmsg);
        }
        ensure_services_running_bg(cfg);

        std::string rbody;
        if (tfoc::cfg::http_local_request(cfg.relay_api_port, "GET", "/status", "", rbody, 250)) {
            if (tfoc::cfg::json_get_str(rbody, "role", "idle") == "idle") {
                std::string dummy;
                tfoc::cfg::http_local_request(cfg.relay_api_port, "POST", "/refresh", "{}", dummy, 350);
            }
        }
        std::string pjs = "{\"player_name\":\"" + tfoc::cfg::json_escape(cfg.player_name) + "\"}";
        std::string presp;
        tfoc::cfg::http_local_request(cfg.server_api_port, "POST", "/set_player_name", pjs, presp, 350);

        std::wstring bin_dir = g_root + L"\\Binaries";
        std::wstring cmd = L"\"" + game_exe + L"\"" + (cfg.no_homedir ? L" -NOHOMEDIR" : L"");
        std::vector<wchar_t> env_block;
        LPVOID env_ptr = nullptr;
        DWORD create_flags = 0;
        if (cfg.mode == "steam_relay" && cfg.steam_app_id > 0) {
            std::wstring app_id_s = std::to_wstring(cfg.steam_app_id);
            auto is_steam_app_var = [](const std::wstring& entry) {
                size_t eq = entry.find(L'=');
                if (eq == std::wstring::npos || eq == 0) return false;
                std::wstring key = entry.substr(0, eq);
                return _wcsicmp(key.c_str(), L"SteamAppId") == 0 ||
                       _wcsicmp(key.c_str(), L"SteamGameId") == 0 ||
                       _wcsicmp(key.c_str(), L"SteamOverlayGameId") == 0;
            };
            if (LPWCH cur_env = GetEnvironmentStringsW()) {
                for (const wchar_t* p = cur_env; *p != L'\0'; p += std::wcslen(p) + 1) {
                    std::wstring entry(p);
                    if (!is_steam_app_var(entry)) {
                        env_block.insert(env_block.end(), entry.begin(), entry.end());
                        env_block.push_back(L'\0');
                    }
                }
                FreeEnvironmentStringsW(cur_env);
            }
            auto push_kv = [&](const wchar_t* k, const std::wstring& v) {
                std::wstring entry = std::wstring(k) + L"=" + v;
                env_block.insert(env_block.end(), entry.begin(), entry.end());
                env_block.push_back(L'\0');
            };
            push_kv(L"SteamAppId", app_id_s);
            push_kv(L"SteamGameId", app_id_s);
            push_kv(L"SteamOverlayGameId", app_id_s);
            env_block.push_back(L'\0');
            env_ptr = env_block.data();
            create_flags = CREATE_UNICODE_ENVIRONMENT;
        }
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, create_flags, env_ptr, bin_dir.c_str(), &si, &pi);
        if (ok) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            post_toast(L"游戏已启动，请保持启动器运行以维持 Steam 中继", false);
        } else {
            post_toast(L"启动 TFOC.exe 失败 (错误码 " + std::to_wstring(GetLastError()) + L")", true);
        }
        if (g_hwnd) PostMessageW(g_hwnd, WM_APP_LAUNCH, ok ? 1 : 0, 0);
        g_launching = false;
    }).detach();
}

void pack_logs_async() {
    if (g_busy_net.exchange(true)) return;
    show_toast(L"正在收集并打包运行与崩溃日志...");
    std::thread([]() {
        auto cfg = get_cfg_copy();
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t ts[32]{};
        std::swprintf(ts, 32, L"%04u%02u%02u_%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        std::wstring safe_name = tfoc::cfg::utf8_to_wide(cfg.player_name);
        for (auto& ch : safe_name) {
            if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' || ch == L'?' ||
                ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|' || ch == L' ') ch = L'_';
        }
        if (safe_name.empty()) safe_name = L"Player";

        std::wstring zip_name = L"TFOC_Logs_" + safe_name + L"_" + ts + L".zip";
        std::wstring zip_path = g_root + L"\\" + zip_name;

        std::vector<std::wstring> candidates = {
            g_root + L"\\tfoc_server.log",
            g_root + L"\\tfoc_steam_relay.log",
            g_root + L"\\Binaries\\tfoc_net.log",
            g_root + L"\\Binaries\\plugins\\TFOCFix.log",
            g_root + L"\\Binaries\\Gyro4All.log",
            g_root + L"\\Binaries\\Gyro4All\\Gyro4All.log",
            g_root + L"\\tfoc_fix.ini",
            g_root + L"\\Binaries\\Gyro4All\\Gyro4All.ini",
            g_root + L"\\Binaries\\Gyro4All\\gyrolib.ini",
        };
        // Collect any *.log in root and *.dmp crash dumps in Binaries and Binaries/plugins
        auto collect_glob = [&](const std::wstring& dir, const std::wstring& pat) {
            WIN32_FIND_DATAW fd{};
            HANDLE hf = FindFirstFileW((dir + L"\\" + pat).c_str(), &fd);
            if (hf == INVALID_HANDLE_VALUE) return;
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    candidates.push_back(dir + L"\\" + fd.cFileName);
                }
            } while (FindNextFileW(hf, &fd));
            FindClose(hf);
        };
        collect_glob(g_root, L"*.log");
        collect_glob(g_root + L"\\Binaries", L"*.dmp");
        collect_glob(g_root + L"\\Binaries\\plugins", L"*.dmp");

        std::vector<std::wstring> existing;
        bool has_any_log_or_dmp = false;
        for (const auto& p : candidates) {
            if (!file_exists(p)) continue;
            bool dup = false;
            for (const auto& e : existing) if (_wcsicmp(e.c_str(), p.c_str()) == 0) { dup = true; break; }
            if (dup) continue;
            existing.push_back(p);
            if (p.size() >= 4) {
                std::wstring ext = p.substr(p.size() - 4);
                if (_wcsicmp(ext.c_str(), L".log") == 0 || _wcsicmp(ext.c_str(), L".dmp") == 0) has_any_log_or_dmp = true;
            }
        }
        if (!has_any_log_or_dmp) {
            post_toast(L"当前暂无日志文件，请先打开「记录运行日志」并运行游戏后再打包", true);
            g_busy_net = false;
            return;
        }

        wchar_t tmp_base[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp_base);
        std::wstring stage = std::wstring(tmp_base) + L"TFOC_LogPack_" + ts;
        CreateDirectoryW(stage.c_str(), nullptr);
        for (const auto& p : existing) {
            size_t sl = p.find_last_of(L"\\/");
            std::wstring fn = (sl == std::wstring::npos) ? p : p.substr(sl + 1);
            CopyFileW(p.c_str(), (stage + L"\\" + fn).c_str(), FALSE);
        }
        {
            std::wstring info_path = stage + L"\\env_info.txt";
            HANDLE hf = CreateFileW(info_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hf != INVALID_HANDLE_VALUE) {
                std::ostringstream os;
                os << "PlayerName=" << cfg.player_name << "\r\n"
                   << "Mode=" << cfg.mode << "\r\n"
                   << "Borderless=" << (cfg.borderless ? 1 : 0) << "\r\n"
                   << "BorderlessRes=" << cfg.borderless_width << "x" << cfg.borderless_height << "\r\n"
                   << "TargetFPS=" << cfg.target_fps << "\r\n"
                   << "DiagLogEnabled=" << (cfg.enable_diag_log ? 1 : 0) << "\r\n"
                   << "FilesPacked=" << existing.size() << "\r\n";
                std::string s = os.str();
                DWORD wr = 0;
                WriteFile(hf, s.data(), static_cast<DWORD>(s.size()), &wr, nullptr);
                CloseHandle(hf);
            }
        }

        std::wstring ps_cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"Compress-Archive -Path '" +
                              stage + L"\\*' -DestinationPath '" + zip_path + L"' -Force\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        BOOL started = CreateProcessW(nullptr, ps_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        if (started) {
            WaitForSingleObject(pi.hProcess, 15000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        WIN32_FIND_DATAW fd{};
        HANDLE hfd = FindFirstFileW((stage + L"\\*").c_str(), &fd);
        if (hfd != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((stage + L"\\" + fd.cFileName).c_str());
            } while (FindNextFileW(hfd, &fd));
            FindClose(hfd);
        }
        RemoveDirectoryW(stage.c_str());

        if (file_exists(zip_path)) {
            post_toast(L"已打包完成：" + zip_name, false);
            std::wstring exp_args = L"/select,\"" + zip_path + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", exp_args.c_str(), nullptr, SW_SHOWNORMAL);
        } else {
            post_toast(L"打包压缩包失败，请重试", true);
        }
        g_busy_net = false;
    }).detach();
}

// ==================== Steam-Style Primitives ====================
void add_round_rect(GraphicsPath& path, const RectF& r, float radius) {
    float d = radius * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void fill_round(Graphics& g, const RectF& r, float rad, Color col) {
    GraphicsPath p;
    add_round_rect(p, r, rad);
    SolidBrush br(col);
    g.FillPath(&br, &p);
}

void stroke_round(Graphics& g, const RectF& r, float rad, Color col, float w = 1.0f) {
    GraphicsPath p;
    add_round_rect(p, r, rad);
    Pen pen(col, w);
    g.DrawPath(&pen, &p);
}

void fill_rect(Graphics& g, const RectF& r, Color col) {
    SolidBrush br(col);
    g.FillRectangle(&br, r);
}

void stroke_rect(Graphics& g, const RectF& r, Color col, float w = 1.0f) {
    Pen pen(col, w);
    g.DrawRectangle(&pen, r.X, r.Y, r.Width, r.Height);
}

void draw_text(Graphics& g, const std::wstring& s, float size, const RectF& r, Color col,
               bool bold = false, StringAlignment ha = StringAlignmentNear, StringAlignment va = StringAlignmentCenter,
               bool ellipsis = false) {
    FontFamily fam(g_font_family.c_str());
    Gdiplus::Font f(&fam, size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    StringFormat sf;
    sf.SetAlignment(ha);
    sf.SetLineAlignment(va);
    if (ellipsis) sf.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush br(col);
    g.DrawString(s.c_str(), static_cast<int>(s.size()), &f, r, &sf, &br);
}

void add_hit(const RectF& r, const std::string& id, int tag = 0) {
    g_hits.push_back({r, id, tag, false, 0, 1, 0.1f});
}

void add_slider_hit(const RectF& r, const std::string& id, float mn, float mx, float step) {
    g_hits.push_back({r, id, 0, true, mn, mx, step});
}

bool is_hov(const std::string& id) { return g_hover_id == id; }

// Steam-style flat action button (NO harsh border lines!)
void draw_btn(Graphics& g, const RectF& r, const std::wstring& txt, const std::string& id,
              bool primary = false, bool active = false, int tag = 0, float font_sz = 13.5f) {
    Color bg = primary ? (is_hov(id) ? kColBlueHover : kColBlue)
             : active  ? kColPillActive
                       : (is_hov(id) ? kColBtnSecHover : kColBtnSec);
    fill_round(g, r, 3.0f, bg);
    draw_text(g, txt, font_sz, r, kColText, primary || active, StringAlignmentCenter, StringAlignmentCenter);
    add_hit(r, id, tag);
}

// Steam multi-option rounded pill selector (matching Steam Controller "SHIP CONTROLS / MENU CONTROLS" screenshot!)
void draw_pill_opt(Graphics& g, const RectF& r, const std::wstring& txt, const std::string& id,
                   bool active, int tag = 0, float font_sz = 13.0f) {
    float rad = r.Height * 0.5f;
    if (active) {
        fill_round(g, r, rad, kColPillActive);
    } else if (is_hov(id)) {
        fill_round(g, r, rad, C(44, 49, 58));
    }
    draw_text(g, txt, font_sz, r, active ? kColText : kColMuted, active, StringAlignmentCenter, StringAlignmentCenter);
    add_hit(r, id, tag);
}

// Authentic Steam Library green PLAY button with triangle icon
void draw_play_btn(Graphics& g, const RectF& r, const std::wstring& txt, const std::string& id) {
    bool hv = is_hov(id);
    GraphicsPath p;
    add_round_rect(p, r, 3.0f);
    LinearGradientBrush lgb(PointF(r.X, r.Y), PointF(r.X + r.Width, r.Y),
                            hv ? kColPlayHovTop : kColPlayTop,
                            hv ? kColPlayHovBot : kColPlayBot);
    g.FillPath(&lgb, &p);
    // Crisp white play triangle icon
    float ix = r.X + 44.0f, iy = r.Y + r.Height * 0.5f;
    PointF tri[3] = {{ix, iy - 8.0f}, {ix + 14.0f, iy}, {ix, iy + 8.0f}};
    SolidBrush wb(kColText);
    g.FillPolygon(&wb, tri, 3);
    draw_text(g, txt, 18.0f, RectF(r.X + 20.0f, r.Y, r.Width - 20.0f, r.Height), kColText, true, StringAlignmentCenter, StringAlignmentCenter);
    add_hit(r, id);
}

// Steam Settings style row (borderless elevated #252932 with subtle 4px rounded corners!)
void draw_toggle_row(Graphics& g, const RectF& row, bool on, const std::string& id,
                     const std::wstring& label, const std::wstring& sub = L"", Color sub_col = kColMuted) {
    fill_round(g, row, 4.0f, is_hov(id) ? kColRowHover : kColRow);
    if (sub.empty()) {
        draw_text(g, label, 14.5f, RectF(row.X + 18, row.Y, row.Width - 96, row.Height), kColText, false);
    } else {
        draw_text(g, label, 14.5f, RectF(row.X + 18, row.Y + 8, row.Width - 96, 24), kColText, true);
        draw_text(g, sub, 12.5f, RectF(row.X + 18, row.Y + 32, row.Width - 96, 20), sub_col, false);
    }
    float sw = 44.0f, sh = 22.0f;
    float sx = row.X + row.Width - sw - 18.0f;
    float sy = row.Y + (row.Height - sh) * 0.5f;
    fill_round(g, RectF(sx, sy, sw, sh), sh * 0.5f, on ? kColBlue : C(72, 79, 90));
    SolidBrush kb(kColText);
    float kx = on ? (sx + sw - sh + 2.0f) : (sx + 2.0f);
    g.FillEllipse(&kb, kx, sy + 2.0f, sh - 4.0f, sh - 4.0f);
    add_hit(row, id);
}

// Steam Controller Settings style slider (borderless soft rounded #252932 card + blue bar + white knob)
void draw_steam_slider(Graphics& g, float x, float y, float w, const std::wstring& label,
                       const std::wstring& val_txt, float val, float mn, float mx, float step,
                       const std::string& id) {
    RectF box(x, y, w, 62.0f);
    fill_round(g, box, 4.0f, kColRow);
    draw_text(g, label, 13.5f, RectF(x + 14, y + 6, w - 104, 22), kColText, false);
    draw_text(g, val_txt, 13.5f, RectF(x + w - 92, y + 6, 78, 22), kColText, true, StringAlignmentFar);

    float tx = x + 14.0f, tw = w - 28.0f, ty = y + 39.0f;
    fill_round(g, RectF(tx, ty, tw, 6.0f), 3.0f, C(62, 69, 80));
    float t = std::clamp((val - mn) / std::max(0.0001f, mx - mn), 0.0f, 1.0f);
    fill_round(g, RectF(tx, ty, std::max(6.0f, tw * t), 6.0f), 3.0f, kColBlue);

    float kx = tx + tw * t;
    PointF tri[3] = {{kx - 4.0f, ty - 9.0f}, {kx + 4.0f, ty - 9.0f}, {kx, ty - 4.0f}};
    SolidBrush pb(kColMuted);
    g.FillPolygon(&pb, tri, 3);
    SolidBrush kb(is_hov(id) || g_drag_slider_id == id ? C(255, 255, 255) : kColText);
    g.FillEllipse(&kb, kx - 7.5f, ty - 4.5f, 15.0f, 15.0f);
    add_slider_hit(RectF(tx - 6, ty - 12, tw + 12, 28), id, mn, mx, step);
}

void draw_nav_icon(Graphics& g, int page, float cx, float cy, Color col) {
    Pen p(col, 1.8f);
    if (page == PAGE_PLAY) {
        g.DrawRectangle(&p, cx - 8, cy - 7, 16.0f, 5.5f);
        g.DrawRectangle(&p, cx - 8, cy + 1.5f, 16.0f, 5.5f);
    } else if (page == PAGE_CONTROLS) {
        g.DrawRectangle(&p, cx - 9, cy - 5, 18.0f, 10.0f);
        g.DrawLine(&p, cx - 5, cy, cx - 1, cy);
        g.DrawLine(&p, cx - 3, cy - 2, cx - 3, cy + 2);
        SolidBrush sb(col);
        g.FillEllipse(&sb, cx + 3.0f, cy - 2.0f, 2.5f, 2.5f);
        g.FillEllipse(&sb, cx + 5.5f, cy + 0.5f, 2.5f, 2.5f);
    } else {
        g.DrawRectangle(&p, cx - 9, cy - 7, 18.0f, 11.0f);
        g.DrawLine(&p, cx - 4, cy + 7, cx + 4, cy + 7);
        g.DrawLine(&p, cx, cy + 4, cx, cy + 7);
    }
}

// ==================== Layout Sections ====================
void draw_topbar(Graphics& g) {
    fill_rect(g, RectF(0, 0, kWinW, kTopH), kColTopBar);
    float tx = 18.0f;
    if (g_app_icon_sm) {
        HDC hdc = g.GetHDC();
        DrawIconEx(hdc, 16, (kTopH - 20) / 2, g_app_icon_sm, 20, 20, 0, nullptr, DI_NORMAL);
        g.ReleaseHDC(hdc);
        tx = 44.0f;
    }
    draw_text(g, L"赛博坦陨落 · 联机启动器", 14.0f, RectF(tx, 0, 260, kTopH), kColText, true);

    // Window Minimize / Close
    RectF rmin(kWinW - 88, 0, 44, kTopH - 1);
    RectF rcls(kWinW - 44, 0, 44, kTopH - 1);
    if (is_hov("win_min")) fill_rect(g, rmin, kColRowHover);
    if (is_hov("win_close")) fill_rect(g, rcls, C(196, 62, 62));
    Pen wp(kColText, 1.4f);
    g.DrawLine(&wp, rmin.X + 16.0f, 22.0f, rmin.X + 28.0f, 22.0f);
    g.DrawLine(&wp, rcls.X + 17.0f, 17.0f, rcls.X + 27.0f, 27.0f);
    g.DrawLine(&wp, rcls.X + 27.0f, 17.0f, rcls.X + 17.0f, 27.0f);
    add_hit(rmin, "win_min");
    add_hit(rcls, "win_close");
}

void draw_sidebar(Graphics& g) {
    fill_rect(g, RectF(0, kBodyY, kNavW, kBodyH), kColSidebar);

    const wchar_t* labels[3] = {L"联机与开始", L"控制", L"显示"};
    const char* ids[3] = {"nav_0", "nav_1", "nav_2"};
    for (int i = 0; i < 3; ++i) {
        float y = static_cast<float>(kBodyY + 22 + i * 48);
        RectF r(0, y, static_cast<float>(kNavW), 44.0f);
        bool active = (g_page == i);
        if (active) {
            fill_rect(g, r, kColNavActive);
        } else if (is_hov(ids[i])) {
            fill_rect(g, r, C(44, 49, 58));
        }
        Color ic = active ? kColText : kColMuted;
        draw_nav_icon(g, i, 28.0f, y + 22.0f, ic);
        draw_text(g, labels[i], 14.5f, RectF(50, y, 128, 44.0f), ic, active);
        add_hit(r, ids[i], i);
    }

    // Dynamic pre-faded PNG banner in empty middle sidebar area (seamless #23262E edges — zero seam line!)
    Gdiplus::Image* banner = g_banners[std::clamp(static_cast<int>(g_page), 0, 2)];
    if (banner) {
        float by = static_cast<float>(kBodyY + 22 + 3 * 48 + 38); // y = 248 (generous gap below 显示!)
        float bw = static_cast<float>(kNavW);
        float bh = 260.0f;
        g.DrawImage(banner, static_cast<int>(0), static_cast<int>(by), static_cast<int>(bw), static_cast<int>(bh));
    }

    // Compact bottom info inside sidebar footer
    float fy = static_cast<float>(kWinH - kStatusH - 68);
    Pen div(kColBorder, 1.0f);
    g.DrawLine(&div, 16.0f, fy, static_cast<float>(kNavW - 16), fy);
    draw_text(g, L"默认已启用", 12.0f, RectF(18, fy + 12, 150, 18), kColMutedDim, true);
    draw_text(g, L"60 帧 · 4GB 内存", 12.5f, RectF(18, fy + 34, 156, 20), kColMuted, false);
}

void draw_play_page(Graphics& g) {
    float x = static_cast<float>(kMainX + 26);
    float y = static_cast<float>(kBodyY + 22);
    float w = static_cast<float>(kMainW - 52);

    // Top row: Player Name (editable dark rectangular box!) + Real Steam Relay Node & Ping
    draw_text(g, L"联机与开始", 22.0f, RectF(x, y, 220, 34), kColText, true);

    // Relay POP + Latency soft rounded box (borderless Steam look!)
    RectF rbox(x + w - 280, y, 280, 42);
    fill_round(g, rbox, 4.0f, kColRow);
    bool rly_ok = g_ui_live.steam_connected;
    Color dot_c = rly_ok ? kColBlue : (g_ui_live.health == "warn" ? kColWarn : kColError);
    SolidBrush db(dot_c);
    g.FillEllipse(&db, rbox.X + 12, rbox.Y + 16, 9.0f, 9.0f);
    std::wstring node_txt;
    if (rly_ok && g_ui_live.relay_ping_ms >= 0) {
        node_txt = pop_display_name(g_ui_live.relay_pop) + L"  ·  " + std::to_wstring(g_ui_live.relay_ping_ms) + L" ms";
    } else if (rly_ok) {
        node_txt = L"Steam 中继已连接 · 测速中...";
    } else {
        node_txt = cn_error_reason(g_ui_live);
    }
    draw_text(g, node_txt, 13.0f, RectF(rbox.X + 28, rbox.Y, rbox.Width - 36, rbox.Height),
              rly_ok ? kColText : dot_c, false, StringAlignmentNear, StringAlignmentCenter, true);

    // Editable Player Name Box (seamless dark input!)
    RectF pbox(x + w - 504, y, 212, 42);
    g_name_box_rect = pbox;
    fill_round(g, pbox, 4.0f, g_editing_name ? kColInputBg : (is_hov("edit_name") ? kColRowHover : kColRow));
    if (g_editing_name) stroke_round(g, pbox, 4.0f, kColBlue, 1.5f);
    draw_text(g, L"昵称", 12.0f, RectF(pbox.X + 12, pbox.Y, 36, pbox.Height), kColMutedDim, false);
    if (!g_editing_name) {
        draw_text(g, tfoc::cfg::utf8_to_wide(g_ui_cfg.player_name), 14.0f,
                  RectF(pbox.X + 50, pbox.Y, pbox.Width - 62, pbox.Height), kColText, true,
                  StringAlignmentNear, StringAlignmentCenter, true);
    }
    add_hit(pbox, "edit_name");

    // Split workspace: Left = Server List, Right = Online Players
    float top_y = y + 60.0f;
    float act_h = 66.0f;
    float panel_h = static_cast<float>(kBodyH) - 170.0f;
    float side_w = 278.0f;
    float gap = 18.0f;
    float srv_w = w - side_w - gap;

    // ===== Server List Card (borderless soft Steam surface!) =====
    RectF scard(x, top_y, srv_w, panel_h);
    fill_round(g, scard, 4.0f, kColRow);

    draw_text(g, L"服务器列表", 14.5f, RectF(scard.X + 16, scard.Y + 10, 140, 26), kColText, true);
    draw_btn(g, RectF(scard.X + scard.Width - 96, scard.Y + 8, 82, 28), L"刷新", "btn_refresh", false, false, 0, 13.0f);

    Pen div(kColBorder, 1.0f);
    g.DrawLine(&div, scard.X + 12, scard.Y + 44, scard.X + scard.Width - 12, scard.Y + 44);

    // Table column headers
    draw_text(g, L"房主", 12.5f, RectF(scard.X + 18, scard.Y + 48, 220, 24), kColMutedDim, false);
    draw_text(g, L"模式", 12.5f, RectF(scard.X + scard.Width - 230, scard.Y + 48, 60, 24), kColMutedDim, false, StringAlignmentCenter);
    draw_text(g, L"人数", 12.5f, RectF(scard.X + scard.Width - 166, scard.Y + 48, 66, 24), kColMutedDim, false, StringAlignmentCenter);
    draw_text(g, L"状态", 12.5f, RectF(scard.X + scard.Width - 94, scard.Y + 48, 78, 24), kColMutedDim, false, StringAlignmentCenter);

    if (g_ui_live.rooms.empty()) {
        draw_text(g, L"当前没有检测到其他房主服务器", 14.5f, RectF(scard.X, scard.Y + 160, scard.Width, 28), kColMuted, false, StringAlignmentCenter);
        draw_text(g, L"直接点击下方「开始游戏」会自动创建你的服务器。", 13.0f, RectF(scard.X, scard.Y + 194, scard.Width, 24), kColMutedDim, false, StringAlignmentCenter);
    } else {
        float row_h = 54.0f;
        int start = std::clamp(g_room_scroll, 0, std::max(0, static_cast<int>(g_ui_live.rooms.size()) - 1));
        for (int i = start; i < static_cast<int>(g_ui_live.rooms.size()); ++i) {
            float ry = scard.Y + 78 + (i - start) * row_h;
            if (ry + row_h > scard.Y + scard.Height - 8) break;
            const auto& r = g_ui_live.rooms[i];
            bool is_cur = (!g_ui_live.active_lobby_id.empty() && g_ui_live.active_lobby_id == r.lobby_id);
            RectF rr(scard.X + 10, ry + 2, scard.Width - 20, row_h - 6);
            fill_round(g, rr, 4.0f, is_cur ? kColBlueSoft : C(31, 35, 43));

            draw_text(g, tfoc::cfg::utf8_to_wide(r.host_name), 15.0f,
                      RectF(rr.X + 14, rr.Y, 260, rr.Height), kColText, is_cur, StringAlignmentNear, StringAlignmentCenter, true);
            draw_text(g, tfoc::cfg::utf8_to_wide(r.mode), 13.5f,
                      RectF(scard.X + scard.Width - 230, rr.Y, 60, rr.Height), kColMuted, false, StringAlignmentCenter);
            draw_text(g, std::to_wstring(r.players) + L" / " + std::to_wstring(r.max_players), 14.0f,
                      RectF(scard.X + scard.Width - 166, rr.Y, 66, rr.Height), kColText, false, StringAlignmentCenter);

            RectF jb(scard.X + scard.Width - 94, rr.Y + 9, 76, 30);
            if (is_cur) {
                draw_text(g, g_ui_live.role == "hosting" ? L"我的服务器" : L"当前所在", 12.5f, jb, kColBlue, true, StringAlignmentCenter);
            } else {
                draw_btn(g, jb, L"加入", "join_room_" + std::to_string(i), true, false, i, 13.0f);
            }
        }
    }

    // ===== Right Card: Online Players (borderless soft Steam surface!) =====
    RectF pcard(x + srv_w + gap, top_y, side_w, panel_h);
    fill_round(g, pcard, 4.0f, kColRow);

    draw_text(g, L"在线玩家 · " + std::to_wstring(g_ui_live.peers.size()), 14.5f,
              RectF(pcard.X + 16, pcard.Y + 10, 220, 26), kColText, true);
    g.DrawLine(&div, pcard.X + 12, pcard.Y + 44, pcard.X + pcard.Width - 12, pcard.Y + 44);

    if (g_ui_live.peers.empty()) {
        draw_text(g, L"暂无其他在线玩家", 13.5f, RectF(pcard.X + 12, pcard.Y + 150, pcard.Width - 24, 26), kColMuted, false, StringAlignmentCenter);
        draw_text(g, L"同服玩家会自动互加好友，\n请直接在游戏内好友列表中\n使用「邀请」或「加入游戏」。", 12.5f,
                  RectF(pcard.X + 16, pcard.Y + 184, pcard.Width - 32, 66), kColMutedDim, false, StringAlignmentCenter);
    } else {
        float ly = pcard.Y + 52;
        for (int i = g_peer_scroll; i < static_cast<int>(g_ui_live.peers.size()); ++i) {
            if (ly + 52 > pcard.Y + pcard.Height - 10) break;
            const auto& p = g_ui_live.peers[i];
            bool is_self = (!g_ui_live.steam_id.empty() && p.steam_id == g_ui_live.steam_id);
            RectF row(pcard.X + 10, ly, pcard.Width - 20, 48);
            fill_round(g, row, 4.0f, C(31, 35, 43));

            SolidBrush pd(p.in_room ? kColBlue : C(98, 180, 74));
            g.FillEllipse(&pd, row.X + 12, row.Y + 20, 8.0f, 8.0f);

            draw_text(g, tfoc::cfg::utf8_to_wide(p.name) + (is_self ? L" (我)" : L""), 14.0f,
                      RectF(row.X + 28, row.Y + 4, row.Width - 40, 22), kColText, true, StringAlignmentNear, StringAlignmentCenter, true);
            draw_text(g, p.in_room ? L"游戏中 / 可在游戏内加入" : L"在线空闲", 12.0f,
                      RectF(row.X + 28, row.Y + 25, row.Width - 40, 18), p.in_room ? kColBlue : kColMutedDim, false);
            ly += 54;
        }
    }

    // ===== Bottom Single Action Bar: Create Server + Authentic Steam Green PLAY button =====
    float bar_y = top_y + panel_h + 16.0f;
    draw_text(g, L"房主离线后会自动切入其他可用房间或创建新服务器；创建服务器将自动离开原房间。",
              12.5f, RectF(x, bar_y + 12, w - 376, 30), kColMutedDim, false);

    draw_btn(g, RectF(x + w - 360, bar_y, 150, 50), L"创建服务器", "btn_host", false, false, 0, 14.5f);
    draw_play_btn(g, RectF(x + w - 196, bar_y, 196, 50), g_launching.load() ? L"正在启动..." : L"开始游戏", "btn_play");
    (void)act_h;
}

void draw_controls_page(Graphics& g) {
    float x = static_cast<float>(kMainX + 26);
    float y = static_cast<float>(kBodyY + 22);
    float w = static_cast<float>(kMainW - 52);

    draw_text(g, L"控制", 22.0f, RectF(x, y, 160, 34), kColText, true);

    // Steam rounded pill sub-tabs
    draw_pill_opt(g, RectF(x + w - 196, y, 92, 34), L"陀螺仪", "sub_gyro", g_ctrl_sub == SUB_GYRO, 0, 14.0f);
    draw_pill_opt(g, RectF(x + w - 98, y, 92, 34), L"摇杆", "sub_stick", g_ctrl_sub == SUB_STICK, 0, 14.0f);

    float cy = y + 50.0f;
    float half_w = (w - 14.0f) * 0.5f;

    if (g_ctrl_sub == SUB_GYRO) {
        draw_toggle_row(g, RectF(x, cy, w, 58), g_ui_cfg.gyro_enabled, "tg_gyro_en",
                        L"启用陀螺仪体感瞄准", L"推荐保持「原生摄影机接管」，获得类似鼠标的跟手响应");
        cy += 68.0f;

        // Drive mode + Compat mode row (borderless surface + Steam pill selectors!)
        RectF mrow(x, cy, w, 50);
        fill_round(g, mrow, 4.0f, kColRow);
        draw_text(g, L"驱动模式", 14.0f, RectF(mrow.X + 18, mrow.Y, 82, mrow.Height), kColMuted, false);
        draw_pill_opt(g, RectF(mrow.X + 98, mrow.Y + 9, 134, 32), L"原生摄影机接管", "gyro_eng_tfoc", g_ui_cfg.gyro_engine == "TFOC", 0, 13.0f);
        draw_pill_opt(g, RectF(mrow.X + 236, mrow.Y + 9, 108, 32), L"右摇杆兼容", "gyro_eng_gen", g_ui_cfg.gyro_engine != "TFOC", 0, 13.0f);

        draw_text(g, L"手柄模拟", 14.0f, RectF(mrow.X + 392, mrow.Y, 76, mrow.Height), kColMuted, false);
        draw_pill_opt(g, RectF(mrow.X + 468, mrow.Y + 9, 168, 32), L"强制 Xbox (Steam手柄)", "gyro_xi_2", g_ui_cfg.gyro_xinput_mode == 2, 0, 12.5f);
        draw_pill_opt(g, RectF(mrow.X + 642, mrow.Y + 9, 72, 32), L"自动", "gyro_xi_1", g_ui_cfg.gyro_xinput_mode == 1, 0, 13.0f);
        draw_pill_opt(g, RectF(mrow.X + 718, mrow.Y + 9, 72, 32), L"关闭", "gyro_xi_0", g_ui_cfg.gyro_xinput_mode == 0, 0, 13.0f);
        cy += 58.0f;

        // Trigger Mode + Trigger Button selector row (Steam pill selectors!)
        RectF trow(x, cy, w, 92);
        fill_round(g, trow, 4.0f, kColRow);
        draw_text(g, L"触发方式", 14.0f, RectF(trow.X + 18, trow.Y + 6, 82, 34), kColMuted, false);
        draw_pill_opt(g, RectF(trow.X + 98, trow.Y + 8, 84, 32), L"常开", "gyro_act_always", g_ui_cfg.gyro_activation == "always", 0, 13.0f);
        draw_pill_opt(g, RectF(trow.X + 188, trow.Y + 8, 84, 32), L"按住", "gyro_act_hold", g_ui_cfg.gyro_activation == "hold", 0, 13.0f);
        draw_pill_opt(g, RectF(trow.X + 278, trow.Y + 8, 84, 32), L"切换", "gyro_act_toggle", g_ui_cfg.gyro_activation == "toggle", 0, 13.0f);

        bool need_btn = (g_ui_cfg.gyro_activation == "hold" || g_ui_cfg.gyro_activation == "toggle");
        draw_text(g, L"触发按键", 14.0f, RectF(trow.X + 18, trow.Y + 48, 82, 34), need_btn ? kColMuted : kColMutedDim, false);
        if (need_btn) {
            const char* btns[] = {"LT", "RT", "LB", "RB", "L3", "R3", "A", "B", "X", "Y", "Back", "Start"};
            float bx = trow.X + 98.0f;
            for (int i = 0; i < 12; ++i) {
                float bw = (i >= 10) ? 62.0f : 52.0f;
                draw_pill_opt(g, RectF(bx, trow.Y + 50, bw, 30), tfoc::cfg::utf8_to_wide(btns[i]),
                              std::string("gbtn_") + btns[i], g_ui_cfg.gyro_button == btns[i], i, 12.5f);
                bx += bw + 6.0f;
            }
        } else {
            draw_text(g, L"当前为「常开」模式，无需指定触发按键（切换为「按住」或「切换」即可选择 LT / RT / LB 等按键）",
                      12.5f, RectF(trow.X + 98, trow.Y + 48, trow.Width - 116, 34), kColMutedDim, false);
        }
        cy += 104.0f;

        // 4-stance sliders
        float g_sens = static_cast<float>(parse_d(g_ui_cfg.gyro_sensitivity, 2.5));
        float g_ads = static_cast<float>(parse_d(g_ui_cfg.gyro_ads_sensitivity, 1.5));
        float g_veh = static_cast<float>(parse_d(g_ui_cfg.gyro_vehicle_scale, 1.0));
        float g_bst = static_cast<float>(parse_d(g_ui_cfg.gyro_vehicle_boost_scale, 1.0));
        float g_sm = static_cast<float>(parse_d(g_ui_cfg.gyro_smoothing, 0.0));
        if (g_sm > 0.0f && g_sm < 1.0f) g_sm *= 1000.0f;
        float g_dz = static_cast<float>(parse_d(g_ui_cfg.gyro_speed_deadzone, 0.0));

        draw_steam_slider(g, x, cy, half_w, L"普通姿态灵敏度", tfoc::cfg::utf8_to_wide(fmt_f(g_sens, 1)), g_sens, 0.5f, 8.0f, 0.1f, "sl_gsens");
        draw_steam_slider(g, x + half_w + 14, cy, half_w, L"ADS 瞄准灵敏度", tfoc::cfg::utf8_to_wide(fmt_f(g_ads, 1)), g_ads, 0.3f, 6.0f, 0.1f, "sl_gads");
        cy += 70.0f;
        draw_steam_slider(g, x, cy, half_w, L"载具普通形态倍率", tfoc::cfg::utf8_to_wide(fmt_f(g_veh, 2) + "x"), g_veh, 0.2f, 3.0f, 0.05f, "sl_gveh");
        draw_steam_slider(g, x + half_w + 14, cy, half_w, L"载具加速形态倍率（受原版上限保护）", tfoc::cfg::utf8_to_wide(fmt_f(g_bst, 2) + "x"), g_bst, 0.2f, 3.0f, 0.05f, "sl_gbst");
        cy += 70.0f;
        draw_steam_slider(g, x, cy, half_w, L"平滑滤波 (ms，0 = 最跟手)", tfoc::cfg::utf8_to_wide(std::to_string(static_cast<int>(g_sm + 0.5f)) + " ms"), g_sm, 0.0f, 40.0f, 1.0f, "sl_gsm");
        draw_steam_slider(g, x + half_w + 14, cy, half_w, L"速度死区 (°/s)", tfoc::cfg::utf8_to_wide(fmt_f(g_dz, 1) + " °/s"), g_dz, 0.0f, 5.0f, 0.1f, "sl_gdz");
        cy += 72.0f;

        draw_toggle_row(g, RectF(x, cy, half_w, 46), g_ui_cfg.gyro_invert_x, "tg_ginvx", L"反转水平轴 (X)");
        draw_toggle_row(g, RectF(x + half_w + 14, cy, half_w, 46), g_ui_cfg.gyro_invert_y, "tg_ginvy", L"反转垂直轴 (Y)");
    } else {
        draw_toggle_row(g, RectF(x, cy, w, 60), g_ui_cfg.stick_camera, "tg_stk_en",
                        L"接管游戏内置右摇杆摄影机",
                        L"开启后可能会导致游戏内辅助瞄准失效（但与陀螺仪配合更顺滑、不冲突）", kColWarn);
        cy += 68.0f;

        // Invert Y switch row (NO presets — per user request!)
        draw_toggle_row(g, RectF(x, cy, w, 50), g_ui_cfg.stick_invert_y, "tg_sinvy", L"反转垂直轴 (Y)");
        cy += 62.0f;

        float s_spd = static_cast<float>(g_ui_cfg.stick_speed);
        float s_pit = static_cast<float>(g_ui_cfg.stick_speed_pitch);
        float s_ads = static_cast<float>(parse_d(g_ui_cfg.stick_ads_scale, 0.65));
        float s_veh = static_cast<float>(parse_d(g_ui_cfg.stick_vehicle_scale, 1.0));
        float s_bst = static_cast<float>(parse_d(g_ui_cfg.stick_vehicle_boost_scale, 1.0));
        float s_dz = static_cast<float>(g_ui_cfg.stick_deadzone);
        float s_cv = static_cast<float>(parse_d(g_ui_cfg.stick_curve, 1.8));

        draw_steam_slider(g, x, cy, half_w, L"普通姿态水平速度", tfoc::cfg::utf8_to_wide(std::to_string(g_ui_cfg.stick_speed) + " °/s"), s_spd, 80.0f, 540.0f, 4.0f, "sl_sspd");
        draw_steam_slider(g, x + half_w + 14, cy, half_w, L"普通姿态垂直速度", tfoc::cfg::utf8_to_wide(std::to_string(g_ui_cfg.stick_speed_pitch) + " °/s"), s_pit, 60.0f, 400.0f, 4.0f, "sl_spit");
        cy += 72.0f;
        draw_steam_slider(g, x, cy, half_w, L"ADS 瞄准灵敏度倍率", tfoc::cfg::utf8_to_wide(fmt_f(s_ads, 2) + "x"), s_ads, 0.2f, 2.0f, 0.05f, "sl_sads");
        draw_steam_slider(g, x + half_w + 14, cy, half_w, L"载具普通形态倍率", tfoc::cfg::utf8_to_wide(fmt_f(s_veh, 2) + "x"), s_veh, 0.2f, 3.0f, 0.05f, "sl_sveh");
        cy += 72.0f;
        draw_steam_slider(g, x, cy, half_w, L"载具加速形态倍率", tfoc::cfg::utf8_to_wide(fmt_f(s_bst, 2) + "x"), s_bst, 0.2f, 3.0f, 0.05f, "sl_sbst");
        draw_steam_slider(g, x + half_w + 14, cy, half_w, L"摇杆死区 (%)", tfoc::cfg::utf8_to_wide(std::to_string(g_ui_cfg.stick_deadzone) + "%"), s_dz, 0.0f, 35.0f, 1.0f, "sl_sdz");
        cy += 72.0f;
        draw_steam_slider(g, x, cy, half_w, L"响应曲线指数 (1 = 线性)", tfoc::cfg::utf8_to_wide(fmt_f(s_cv, 2)), s_cv, 1.0f, 3.0f, 0.05f, "sl_scv");

        RectF note(x + half_w + 14, cy, half_w, 62.0f);
        fill_round(g, note, 4.0f, kColBlueSoft);
        draw_text(g, L"公平性保护：载具加速转向速率严格锁定在原版\n鼠标最大转向速度内，不会破坏联机公平。",
                  12.5f, RectF(note.X + 16, note.Y, note.Width - 32, note.Height), kColText, false);
    }

    float by = static_cast<float>(kWinH - kStatusH - 64);
    draw_text(g, L"提示：游戏中按 F10 或手柄 Back + Start 可打开 GyroLib 细调面板。", 13.0f,
              RectF(x, by + 6, w - 160, 30), kColMuted, false);
    draw_btn(g, RectF(x + w - 140, by, 140, 42), g_dirty_cfg ? L"保存设置 *" : L"保存设置", "btn_save", true, false, 0, 14.5f);
}

void draw_display_page(Graphics& g) {
    float x = static_cast<float>(kMainX + 26);
    float y = static_cast<float>(kBodyY + 22);
    float w = static_cast<float>(kMainW - 52);

    draw_text(g, L"显示", 22.0f, RectF(x, y, 220, 34), kColText, true);

    float cy = y + 50.0f;
    draw_toggle_row(g, RectF(x, cy, w, 62), g_ui_cfg.borderless, "tg_borderless",
                    L"开启无边框窗口模式", L"切屏更流畅，且不会与陀螺仪叠加层冲突");
    cy += 74.0f;

    // Resolution presets row (borderless elevated card + Steam pill selectors!)
    RectF rcard(x, cy, w, 108);
    fill_round(g, rcard, 4.0f, kColRow);
    draw_text(g, L"窗口分辨率预设", 14.5f, RectF(rcard.X + 18, rcard.Y + 12, 240, 24), kColText, true);

    struct ResPreset { const wchar_t* label; int w; int h; };
    const ResPreset presets[5] = {
        {L"自动桌面分辨率", 0, 0},
        {L"2560 × 1440 (2K)", 2560, 1440},
        {L"1920 × 1080 (1080p)", 1920, 1080},
        {L"1600 × 900", 1600, 900},
        {L"1280 × 720 (720p)", 1280, 720},
    };
    float bx = rcard.X + 18.0f;
    for (int i = 0; i < 5; ++i) {
        float bw = (i == 0) ? 162.0f : 164.0f;
        bool act = (g_ui_cfg.borderless_width == presets[i].w && g_ui_cfg.borderless_height == presets[i].h);
        draw_pill_opt(g, RectF(bx, rcard.Y + 50, bw, 38), presets[i].label, "res_" + std::to_string(i), act, i, 13.0f);
        bx += bw + 10.0f;
    }
    cy += 122.0f;

    // Explanation card (borderless soft Steam surface + subtle accent bar)
    RectF note(x, cy, w, 106);
    fill_round(g, note, 4.0f, kColRow);
    fill_rect(g, RectF(note.X, note.Y, 3.0f, note.Height), kColWarn);
    draw_text(g, L"关于「游戏内切换全屏 / 窗口 / 分辨率无反应」的说明", 14.0f,
              RectF(note.X + 20, note.Y + 12, note.Width - 36, 24), kColWarn, true);
    draw_text(g, L"开启外置「无边框窗口模式」后，补丁插件会接管游戏窗口尺寸与边框样式。\n"
                 L"在游戏内直接修改全屏、窗口或分辨率时，画面可能会闪烁一下然后恢复为启动器设定的尺寸。\n"
                 L"如需更改窗口大小，请直接在此处选择预设分辨率，保存并重启游戏生效。",
              13.0f, RectF(note.X + 20, note.Y + 40, note.Width - 36, 56), kColMuted, false);
    cy += 122.0f;

    // Diagnostic Logging Section (Default OFF) + One-Click Log Pack button
    draw_text(g, L"故障排查", 14.5f, RectF(x, cy, 160, 24), kColMuted, true);
    cy += 32.0f;

    RectF drow(x, cy, w, 74);
    fill_round(g, drow, 4.0f, kColRow);
    draw_text(g, L"记录游戏运行日志（默认关闭）", 14.5f, RectF(drow.X + 18, drow.Y + 12, 420, 24), kColText, true);
    draw_text(g, L"开启后自动记录网络同步、延迟及崩溃日志 (.log / .dmp)", 12.5f, RectF(drow.X + 18, drow.Y + 38, 460, 20), kColMuted, false);

    // Toggle switch
    {
        float sw = 44.0f, sh = 22.0f;
        float sx = drow.X + drow.Width - 236.0f;
        float sy = drow.Y + (drow.Height - sh) * 0.5f;
        fill_round(g, RectF(sx, sy, sw, sh), sh * 0.5f, g_ui_cfg.enable_diag_log ? kColBlue : C(72, 79, 90));
        SolidBrush kb(kColText);
        float kx = g_ui_cfg.enable_diag_log ? (sx + sw - sh + 2.0f) : (sx + 2.0f);
        g.FillEllipse(&kb, kx, sy + 2.0f, sh - 4.0f, sh - 4.0f);
        add_hit(RectF(drow.X, drow.Y, drow.Width - 190.0f, drow.Height), "tg_diag_log");
    }

    draw_btn(g, RectF(drow.X + drow.Width - 174, drow.Y + 18, 156, 38), L"一键打包日志记录", "btn_pack_logs",
             g_ui_cfg.enable_diag_log, false, 0, 13.5f);

    float by = static_cast<float>(kWinH - kStatusH - 64);
    draw_text(g, L"修改显示设置后，请点击右侧「保存设置」并重启游戏生效。", 13.0f,
              RectF(x, by + 6, w - 160, 30), kColMuted, false);
    draw_btn(g, RectF(x + w - 140, by, 140, 42), g_dirty_cfg ? L"保存设置 *" : L"保存设置", "btn_save", true, false, 0, 14.5f);
}

void draw_statusbar(Graphics& g) {
    float y = static_cast<float>(kWinH - kStatusH);
    fill_rect(g, RectF(0, y, kWinW, kStatusH), kColTopBar);
    Pen div(kColBorder, 1.0f);
    g.DrawLine(&div, 0.0f, y, static_cast<float>(kWinW), y);

    bool show_toast_now = (!g_toast_text.empty() && GetTickCount64() < g_toast_until_ms);
    Color dc = show_toast_now ? (g_toast_is_err ? kColError : kColBlue)
             : (g_ui_live.steam_connected ? kColBlue : (g_ui_live.health == "warn" ? kColWarn : kColError));
    SolidBrush db(dc);
    g.FillEllipse(&db, 18.0f, y + 13.0f, 8.0f, 8.0f);

    std::wstring msg;
    if (show_toast_now) {
        msg = g_toast_text;
    } else if (g_ui_live.steam_connected) {
        std::wstring pop_s = g_ui_live.relay_ping_ms >= 0
            ? (pop_display_name(g_ui_live.relay_pop) + L" · 延迟 " + std::to_wstring(g_ui_live.relay_ping_ms) + L" ms")
            : L"正在测量最近中继节点延迟...";
        msg = L"Steam 中继已连接 · " + pop_s;
    } else {
        msg = cn_error_reason(g_ui_live);
    }
    draw_text(g, msg, 12.5f, RectF(34, y, kWinW - 260, kStatusH), show_toast_now ? dc : kColMuted, show_toast_now);
    draw_text(g, L"玩家：" + tfoc::cfg::utf8_to_wide(g_ui_cfg.player_name), 12.5f,
              RectF(kWinW - 220, y, 202, kStatusH), kColMutedDim, false, StringAlignmentFar);
}

void render_all(HDC hdc) {
    Bitmap bmp(kWinW, kWinH, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

    g_hits.clear();
    fill_rect(g, RectF(0, 0, kWinW, kWinH), kColCanvas);

    draw_topbar(g);
    draw_sidebar(g);
    if (g_page == PAGE_PLAY) {
        draw_play_page(g);
    } else if (g_page == PAGE_CONTROLS) {
        draw_controls_page(g);
    } else {
        draw_display_page(g);
    }
    draw_statusbar(g);

    Graphics screen(hdc);
    screen.DrawImage(&bmp, 0, 0);
}

// ==================== Slider & Seamless Nickname Editor ====================
void apply_slider_value(const std::string& id, float norm) {
    norm = std::clamp(norm, 0.0f, 1.0f);
    for (const auto& h : g_hits) {
        if (h.id != id || !h.slider) continue;
        float v = h.min_v + (h.max_v - h.min_v) * norm;
        if (h.step > 0.0f) v = std::round(v / h.step) * h.step;
        v = std::clamp(v, h.min_v, h.max_v);
        if (id == "sl_gsens") g_ui_cfg.gyro_sensitivity = fmt_f(v, 1);
        else if (id == "sl_gads") g_ui_cfg.gyro_ads_sensitivity = fmt_f(v, 1);
        else if (id == "sl_gveh") g_ui_cfg.gyro_vehicle_scale = fmt_f(v, 2);
        else if (id == "sl_gbst") g_ui_cfg.gyro_vehicle_boost_scale = fmt_f(v, 2);
        else if (id == "sl_gsm") g_ui_cfg.gyro_smoothing = std::to_string(static_cast<int>(v + 0.5f));
        else if (id == "sl_gdz") g_ui_cfg.gyro_speed_deadzone = fmt_f(v, 1);
        else if (id == "sl_sspd") g_ui_cfg.stick_speed = static_cast<int>(v + 0.5f);
        else if (id == "sl_spit") g_ui_cfg.stick_speed_pitch = static_cast<int>(v + 0.5f);
        else if (id == "sl_sads") g_ui_cfg.stick_ads_scale = fmt_f(v, 2);
        else if (id == "sl_sveh") g_ui_cfg.stick_vehicle_scale = fmt_f(v, 2);
        else if (id == "sl_sbst") g_ui_cfg.stick_vehicle_boost_scale = fmt_f(v, 2);
        else if (id == "sl_sdz") g_ui_cfg.stick_deadzone = static_cast<int>(v + 0.5f);
        else if (id == "sl_scv") g_ui_cfg.stick_curve = fmt_f(v, 2);
        g_dirty_cfg = true;
        InvalidateRect(g_hwnd, nullptr, FALSE);
        break;
    }
}

void commit_name_edit() {
    if (!g_editing_name || !g_name_edit) return;
    wchar_t buf[64]{};
    GetWindowTextW(g_name_edit, buf, 64);
    DestroyWindow(g_name_edit);
    g_name_edit = nullptr;
    g_editing_name = false;
    std::string nm = tfoc::cfg::FixConfig::trim_copy(tfoc::cfg::wide_to_utf8(buf));
    if (!nm.empty()) {
        g_ui_cfg.player_name = nm;
        save_config_now(false);
        show_toast(L"昵称已保存：" + tfoc::cfg::utf8_to_wide(nm));
    }
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

WNDPROC g_orig_edit_proc = nullptr;
LRESULT CALLBACK edit_subclass_proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN && wp == VK_RETURN) {
        PostMessageW(g_hwnd, WM_APP_EDIT_OK, 1, 0);
        return 0;
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        PostMessageW(g_hwnd, WM_APP_EDIT_OK, 0, 0);
        return 0;
    }
    if (msg == WM_KILLFOCUS) {
        PostMessageW(g_hwnd, WM_APP_EDIT_OK, 1, 0);
    }
    return CallWindowProcW(g_orig_edit_proc, hw, msg, wp, lp);
}

void open_name_editor() {
    if (g_editing_name) return;
    g_editing_name = true;
    // Borderless dark EDIT control embedded seamlessly inside the Steam-blue framed profile rectangle!
    int x = static_cast<int>(g_name_box_rect.X) + 50;
    int y = static_cast<int>(g_name_box_rect.Y) + 10;
    int w = static_cast<int>(g_name_box_rect.Width) - 58;
    g_name_edit = CreateWindowExW(0, L"EDIT",
                                  tfoc::cfg::utf8_to_wide(g_ui_cfg.player_name).c_str(),
                                  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                  x, y, w, 22, g_hwnd, reinterpret_cast<HMENU>(9001),
                                  GetModuleHandleW(nullptr), nullptr);
    if (!g_edit_font) {
        g_edit_font = CreateFontW(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                  DEFAULT_PITCH | FF_SWISS, g_font_family.c_str());
    }
    SendMessageW(g_name_edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_edit_font), TRUE);
    SendMessageW(g_name_edit, EM_SETLIMITTEXT, 24, 0);
    g_orig_edit_proc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_name_edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(edit_subclass_proc)));
    SetFocus(g_name_edit);
    SendMessageW(g_name_edit, EM_SETSEL, 0, -1);
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

void handle_click(const HitZone& h) {
    const std::string& id = h.id;
    if (id == "win_close") { PostMessageW(g_hwnd, WM_CLOSE, 0, 0); return; }
    if (id == "win_min") { ShowWindow(g_hwnd, SW_MINIMIZE); return; }
    if (id == "nav_0" || id == "nav_1" || id == "nav_2") {
        g_page = static_cast<Page>(h.tag);
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (id == "edit_name") { open_name_editor(); return; }
    if (id == "btn_play") { launch_game_async(); return; }
    if (id == "btn_host") { host_server_async(); return; }
    if (id == "btn_refresh") { refresh_rooms_async(); return; }
    if (id == "btn_save") { save_config_now(true); return; }
    if (id == "btn_pack_logs") { pack_logs_async(); return; }
    if (id == "sub_gyro") { g_ctrl_sub = SUB_GYRO; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
    if (id == "sub_stick") { g_ctrl_sub = SUB_STICK; InvalidateRect(g_hwnd, nullptr, FALSE); return; }

    if (id.rfind("join_room_", 0) == 0) {
        if (h.tag >= 0 && h.tag < static_cast<int>(g_ui_live.rooms.size())) {
            const auto& r = g_ui_live.rooms[h.tag];
            join_room_async(r.lobby_id, r.host_name);
        }
        return;
    }
    if (id.rfind("invite_peer_", 0) == 0) {
        if (h.tag >= 0 && h.tag < static_cast<int>(g_ui_live.peers.size())) {
            invite_peer_async(g_ui_live.peers[h.tag]);
        }
        return;
    }
    if (id.rfind("force_join_", 0) == 0) {
        if (h.tag >= 0 && h.tag < static_cast<int>(g_ui_live.peers.size())) {
            force_join_peer_async(g_ui_live.peers[h.tag]);
        }
        return;
    }
    if (id.rfind("gbtn_", 0) == 0) {
        g_ui_cfg.gyro_button = id.substr(5);
        g_dirty_cfg = true;
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }

    if (id == "tg_gyro_en") g_ui_cfg.gyro_enabled = !g_ui_cfg.gyro_enabled;
    else if (id == "gyro_eng_tfoc") g_ui_cfg.gyro_engine = "TFOC";
    else if (id == "gyro_eng_gen") g_ui_cfg.gyro_engine = "generic";
    else if (id == "gyro_act_always") g_ui_cfg.gyro_activation = "always";
    else if (id == "gyro_act_hold") g_ui_cfg.gyro_activation = "hold";
    else if (id == "gyro_act_toggle") g_ui_cfg.gyro_activation = "toggle";
    else if (id == "gyro_xi_2") g_ui_cfg.gyro_xinput_mode = 2;
    else if (id == "gyro_xi_1") g_ui_cfg.gyro_xinput_mode = 1;
    else if (id == "gyro_xi_0") g_ui_cfg.gyro_xinput_mode = 0;
    else if (id == "tg_ginvx") g_ui_cfg.gyro_invert_x = !g_ui_cfg.gyro_invert_x;
    else if (id == "tg_ginvy") g_ui_cfg.gyro_invert_y = !g_ui_cfg.gyro_invert_y;
    else if (id == "tg_stk_en") g_ui_cfg.stick_camera = !g_ui_cfg.stick_camera;
    else if (id == "tg_sinvy") g_ui_cfg.stick_invert_y = !g_ui_cfg.stick_invert_y;
    else if (id == "tg_borderless") g_ui_cfg.borderless = !g_ui_cfg.borderless;
    else if (id == "tg_diag_log") {
        g_ui_cfg.enable_diag_log = !g_ui_cfg.enable_diag_log;
        save_config_now(false);
        show_toast(g_ui_cfg.enable_diag_log
                       ? L"已开启运行日志记录（重启游戏及中继后完整生效）"
                       : L"已关闭运行日志记录（重启游戏后生效）");
        return;
    } else if (id.rfind("res_", 0) == 0) {
        const int ws[5] = {0, 2560, 1920, 1600, 1280};
        const int hs[5] = {0, 1440, 1080, 900, 720};
        if (h.tag >= 0 && h.tag < 5) {
            g_ui_cfg.borderless_width = ws[h.tag];
            g_ui_cfg.borderless_height = hs[h.tag];
        }
    } else return;

    g_dirty_cfg = true;
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_hwnd = hwnd;
            DWORD pref = 1; // DWMWCP_DONOTROUND (sharp Steam-style rectangular window)
            DwmSetWindowAttribute(hwnd, 33, &pref, sizeof(pref));
            g_edit_brush = CreateSolidBrush(RGB(20, 23, 28));
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            render_all(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, RGB(240, 243, 247));
            SetBkColor(hdc, RGB(20, 23, 28));
            return reinterpret_cast<LRESULT>(g_edit_brush);
        }
        case WM_LBUTTONDOWN: {
            int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
            if (g_editing_name) { commit_name_edit(); return 0; }
            for (auto it = g_hits.rbegin(); it != g_hits.rend(); ++it) {
                if (it->rect.Contains(static_cast<float>(mx), static_cast<float>(my))) {
                    if (it->slider) {
                        g_drag_slider_id = it->id;
                        SetCapture(hwnd);
                        float norm = (mx - (it->rect.X + 6)) / std::max(1.0f, it->rect.Width - 12);
                        apply_slider_value(it->id, norm);
                    } else {
                        handle_click(*it);
                    }
                    return 0;
                }
            }
            if (my < kTopH) {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            int mx = GET_X_LPARAM(lp), my = GET_Y_LPARAM(lp);
            if (!g_drag_slider_id.empty()) {
                for (const auto& h : g_hits) {
                    if (h.id == g_drag_slider_id && h.slider) {
                        float norm = (mx - (h.rect.X + 6)) / std::max(1.0f, h.rect.Width - 12);
                        apply_slider_value(h.id, norm);
                        break;
                    }
                }
                return 0;
            }
            std::string nh;
            for (auto it = g_hits.rbegin(); it != g_hits.rend(); ++it) {
                if (it->rect.Contains(static_cast<float>(mx), static_cast<float>(my))) { nh = it->id; break; }
            }
            SetCursor(LoadCursorW(nullptr, nh.empty() ? IDC_ARROW : IDC_HAND));
            if (nh != g_hover_id) {
                g_hover_id = nh;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (!g_drag_slider_id.empty()) {
                g_drag_slider_id.clear();
                ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int d = GET_WHEEL_DELTA_WPARAM(wp);
            if (g_page == PAGE_PLAY && !g_ui_live.rooms.empty()) {
                g_room_scroll = std::clamp(g_room_scroll + (d > 0 ? -1 : 1), 0,
                                           std::max(0, static_cast<int>(g_ui_live.rooms.size()) - 5));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_APP_STATE: {
            auto* st = reinterpret_cast<LiveState*>(lp);
            if (st) {
                g_ui_live = *st;
                delete st;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_APP_TOAST: {
            auto* p = reinterpret_cast<std::pair<std::wstring, bool>*>(lp);
            if (p) {
                show_toast(p->first, p->second);
                delete p;
            }
            return 0;
        }
        case WM_APP_EDIT_OK: {
            if (wp == 1) commit_name_edit();
            else if (g_name_edit) {
                DestroyWindow(g_name_edit);
                g_name_edit = nullptr;
                g_editing_name = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_APP_LAUNCH:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_DESTROY: {
            g_running = false;
            if (g_wake_evt) SetEvent(g_wake_evt);
            if (g_poll_thread.joinable()) g_poll_thread.join();
            shutdown_bg_services_sync();
            if (g_edit_brush) DeleteObject(g_edit_brush);
            if (g_edit_font) DeleteObject(g_edit_font);
            for (int i = 0; i < 3; ++i) { delete g_banners[i]; g_banners[i] = nullptr; }
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    GdiplusStartupInput gdi_in;
    GdiplusStartup(&g_gdip_token, &gdi_in, nullptr);
    detect_steam_font();
    g_banners[0] = load_mem_image(tfoc::banners::g_banner_play, tfoc::banners::g_banner_play_size);
    g_banners[1] = load_mem_image(tfoc::banners::g_banner_ctrl, tfoc::banners::g_banner_ctrl_size);
    g_banners[2] = load_mem_image(tfoc::banners::g_banner_disp, tfoc::banners::g_banner_disp_size);

    g_root = tfoc::cfg::exe_dir();
    g_ini_path = g_root + L"\\tfoc_fix.ini";

    g_ui_cfg.load(g_ini_path);
    g_ui_cfg.mode = "steam_relay";
    g_ui_cfg.target_fps = 60;
    g_ui_cfg.unlock_hidden_playlists = false;
    g_ui_cfg.room_name = g_ui_cfg.player_name;
    set_cfg_locked(g_ui_cfg);

    g_bg_job = CreateJobObjectW(nullptr, nullptr);
    if (g_bg_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_bg_job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    g_app_icon_lg = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 48, 48, 0));
    g_app_icon_sm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 20, 20, 0));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInst;
    wc.hIcon = g_app_icon_lg;
    wc.hIconSm = g_app_icon_sm;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"TFOCLauncherSteamClass";
    RegisterClassExW(&wc);

    int sx = (GetSystemMetrics(SM_CXSCREEN) - kWinW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - kWinH) / 2;
    HWND hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"赛博坦陨落 · 联机启动器",
                                WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                                sx, sy, kWinW, kWinH, nullptr, nullptr, hInst, nullptr);
    if (hwnd) {
        if (g_app_icon_lg) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_app_icon_lg));
        if (g_app_icon_sm) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_app_icon_sm));
    }
    if (!hwnd) {
        GdiplusShutdown(g_gdip_token);
        WSACleanup();
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    g_wake_evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_poll_thread = std::thread(bg_poll_loop);
    auto_bootstrap_async();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_wake_evt) CloseHandle(g_wake_evt);
    if (g_bg_job) CloseHandle(g_bg_job);
    GdiplusShutdown(g_gdip_token);
    WSACleanup();
    return 0;
}
