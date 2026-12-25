// Transformers: Fall of Cybertron - x86 Network / Demonware Redirect & Steam SDR Tunnel Proxy (dinput8.dll)
//
// Features:
//   - Transparently forwards DirectInput8Create to System32\dinput8.dll
//   - IAT-hooks WSOCK32.dll (gethostbyname, connect, sendto, recvfrom) & ADVAPI32.dll (RegQueryValueExA/W)
//     in TFOC.exe:
//       * wfc2-pc-auth.*.demonware.net  -> 127.0.0.2 (unambiguously mapped to Auth port 3075 / SDR 23075 / LAN host:3075)
//       * wfc2-pc-lobby.*.demonware.net -> 127.0.0.1 (unambiguously mapped to Lobby port 3074 / SDR 23074 / LAN host:3074)
//       * stun.*.demonware.net          -> 127.0.0.1 (handled by local STUN Open-NAT responder)
//       * hmstelemetry*                 -> 127.0.0.1 (prevents dead telemetry hangs)
//       * Steam Relay UDP tunneling: virtual IP (127.200.x.y) <-> 127.0.0.1:relay_udp_base_port
//       * Virtual registry fallback for SOFTWARE\Activision\TransformersWFC2\Key (no registry modification!)
//   - Optional SHA1-guarded bdLog hook (VA 0x00F34B00) writing Demonware logs to Binaries\tfoc_net.log

#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <unknwn.h>
#include <bcrypt.h>

#include "../common/tfoc_config.hpp"

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace {

using FnDirectInput8Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
using FnGetHostByName = hostent* (WSAAPI*)(const char*);
using FnConnect = int (WSAAPI*)(SOCKET, const sockaddr*, int);
using FnSendTo = int (WSAAPI*)(SOCKET, const char*, int, int, const sockaddr*, int);
using FnRecvFrom = int (WSAAPI*)(SOCKET, char*, int, int, sockaddr*, int*);
using FnRegQueryValueExA = LSTATUS(WINAPI*)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using FnRegQueryValueExW = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using FnSteamFriends = void*(__cdecl*)();
using FnSteamUser = void*(__cdecl*)();
using FnSteamAPI_RestartAppIfNecessary = bool(__cdecl*)(uint32_t);

HMODULE g_real_dinput8 = nullptr;
FnDirectInput8Create g_real_DirectInput8Create = nullptr;

FnGetHostByName g_orig_gethostbyname = nullptr;
FnConnect g_orig_connect = nullptr;
FnSendTo g_orig_sendto = nullptr;
FnRecvFrom g_orig_recvfrom = nullptr;
FnRegQueryValueExA g_orig_RegQueryValueExA = nullptr;
FnRegQueryValueExW g_orig_RegQueryValueExW = nullptr;
FnSteamFriends g_orig_SteamFriends = nullptr;
FnSteamUser g_orig_SteamUser = nullptr;
FnSteamAPI_RestartAppIfNecessary g_orig_SteamAPI_RestartAppIfNecessary = nullptr;

tfoc::cfg::FixConfig g_cfg;
std::wstring g_game_root;
std::wstring g_log_path;
std::mutex g_log_mu;
std::atomic<bool> g_running{true};
std::atomic<bool> g_relay_joined{false};
std::atomic<uint16_t> g_relay_auth_port{23075};
std::atomic<uint16_t> g_relay_lobby_port{23074};
std::atomic<uint32_t> g_virtual_host_ip_net{0}; // network byte order
uint32_t g_auth_marker_ip_net = 0;  // 127.0.0.2
uint32_t g_lobby_marker_ip_net = 0; // 127.0.0.1
uint32_t g_lan_host_ip_net = 0;

// Thread-local hostent returned for redirected Demonware hostnames
struct FakeHostent {
    hostent he{};
    char name[128]{};
    char* aliases[1]{nullptr};
    in_addr addr{};
    char* addr_list[2]{nullptr, nullptr};
};
thread_local FakeHostent t_fake_he;

void net_log(const char* fmt, ...) {
    if (!g_cfg.enable_diag_log) return;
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

// ================= SteamUser / SteamFriends Auto-Friends & Unique ID Proxy =================
struct ProxyPeer {
    uint64_t steam_id = 0;
    char name[128]{};
    char rp[128]{};
};
constexpr size_t kMaxProxyPeers = 64;
std::mutex g_peers_mu;
ProxyPeer g_proxy_peers[kMaxProxyPeers]{};
size_t g_proxy_peer_count = 0;
char g_self_persona_name[128] = "Autobot";
char g_self_rp[128]{};
std::atomic<bool> g_self_rp_dirty{false};
std::atomic<uint64_t> g_effective_steam_id{0};

uint64_t fnv1a_64_local(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

uint64_t get_effective_steam_id() {
    uint64_t cur = g_effective_steam_id.load();
    if (cur != 0) return cur;
    std::string nm = g_cfg.player_name.empty() ? "Autobot" : g_cfg.player_name;
    return 76561198000000000ULL + (fnv1a_64_local(nm) % 9999999ULL);
}

struct FakeSteamObj { void** vtbl; };
uint8_t* g_thunk_page = nullptr;
size_t g_thunk_used = 0;

void* make_this_thunk(void** real_obj_slot, void** real_fn_slot) {
    if (!g_thunk_page) {
        g_thunk_page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    }
    if (!g_thunk_page || g_thunk_used + 16 > 4096) return real_fn_slot ? *real_fn_slot : nullptr;
    uint8_t* p = g_thunk_page + g_thunk_used;
    g_thunk_used += 16;
    p[0] = 0x8B; p[1] = 0x0D;
    uintptr_t obj_addr = reinterpret_cast<uintptr_t>(real_obj_slot);
    std::memcpy(p + 2, &obj_addr, 4);
    p[6] = 0xFF; p[7] = 0x25;
    uintptr_t fn_addr = reinterpret_cast<uintptr_t>(real_fn_slot);
    std::memcpy(p + 8, &fn_addr, 4);
    return p;
}

std::mutex g_steam_wrap_mu;
void* g_real_steam_user = nullptr;
void* g_real_user_vtbl[32]{};
void* g_proxy_user_vtbl[32]{};
FakeSteamObj g_proxy_user{g_proxy_user_vtbl};
bool g_user_vtbl_ready = false;

uint64_t* __fastcall hook_SU_GetSteamID(void*, void*, uint64_t* sret) {
    if (sret) *sret = get_effective_steam_id();
    return sret;
}

bool __cdecl hook_SteamAPI_RestartAppIfNecessary(uint32_t unOwnAppID) {
    net_log("SteamAPI_RestartAppIfNecessary(%u) bypassed -> false (target_app_id=%d)",
            unOwnAppID, g_cfg.steam_app_id);
    return false;
}

void* __cdecl hook_SteamUser() {
    if (!g_orig_SteamUser) return nullptr;
    void* real = g_orig_SteamUser();
    if (!real) return nullptr;
    std::lock_guard<std::mutex> lk(g_steam_wrap_mu);
    g_real_steam_user = real;
    if (!g_user_vtbl_ready) {
        void** rvt = *reinterpret_cast<void***>(real);
        for (size_t i = 0; i < 32; ++i) {
            g_real_user_vtbl[i] = rvt[i];
            g_proxy_user_vtbl[i] = make_this_thunk(&g_real_steam_user, &g_real_user_vtbl[i]);
        }
        g_proxy_user_vtbl[2] = reinterpret_cast<void*>(&hook_SU_GetSteamID);
        FlushInstructionCache(GetCurrentProcess(), g_thunk_page, 4096);
        g_user_vtbl_ready = true;
        net_log("SteamUser proxy installed (effective_steam_id=%llu)", static_cast<unsigned long long>(get_effective_steam_id()));
    }
    return &g_proxy_user;
}

void* g_real_steam_friends = nullptr;
void* g_real_sf_vtbl[64]{};
void* g_proxy_sf_vtbl[64]{};
FakeSteamObj g_proxy_sf{g_proxy_sf_vtbl};
bool g_sf_vtbl_ready = false;

const char* __fastcall hook_SF_GetPersonaName(void*, void*) {
    return g_self_persona_name;
}

int __fastcall hook_SF_GetFriendCount(void*, void*, int flags) {
    int ret = 0;
    if ((flags & 0x04) != 0 || flags == 0xFFFF) {
        std::lock_guard<std::mutex> lk(g_peers_mu);
        ret = static_cast<int>(g_proxy_peer_count);
    }
    static int s_last_ret = -1;
    static int s_last_flags = -1;
    if (ret != s_last_ret || flags != s_last_flags) {
        s_last_ret = ret;
        s_last_flags = flags;
        net_log("GetFriendCount(flags=0x%X) -> %d", flags, ret);
    }
    return ret;
}

int __fastcall hook_SF_GetFriendRelationship(void*, void*, uint32_t lo, uint32_t hi) {
    uint64_t id = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    std::lock_guard<std::mutex> lk(g_peers_mu);
    for (size_t i = 0; i < g_proxy_peer_count; ++i) {
        if (g_proxy_peers[i].steam_id == id) return 3; // k_EFriendRelationshipFriend
    }
    return 0;
}

uint64_t* __fastcall hook_SF_GetFriendByIndex(void*, void*, uint64_t* sret, int idx, int flags) {
    uint64_t id = 0;
    if ((flags & 0x04) != 0 || flags == 0xFFFF) {
        std::lock_guard<std::mutex> lk(g_peers_mu);
        if (idx >= 0 && static_cast<size_t>(idx) < g_proxy_peer_count) {
            id = g_proxy_peers[idx].steam_id;
        }
    }
    if (sret) *sret = id;
    return sret;
}

int __fastcall hook_SF_GetFriendPersonaState(void*, void*, uint32_t lo, uint32_t hi) {
    uint64_t id = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    if (id != 0 && id == get_effective_steam_id()) return 1;
    std::lock_guard<std::mutex> lk(g_peers_mu);
    for (size_t i = 0; i < g_proxy_peer_count; ++i) {
        if (g_proxy_peers[i].steam_id == id) return 1;
    }
    return 0;
}

static std::atomic<uint32_t> g_name_ring_idx{0};
static char g_name_ring[8][128]{};
static std::atomic<bool> g_logged_self_name{false};

const char* __fastcall hook_SF_GetFriendPersonaName(void*, void*, uint32_t lo, uint32_t hi) {
    uint64_t id = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    uint32_t slot = g_name_ring_idx.fetch_add(1) & 7u;
    if (id != 0 && id == get_effective_steam_id()) {
        std::lock_guard<std::mutex> lk(g_peers_mu);
        std::strncpy(g_name_ring[slot], g_self_persona_name, sizeof(g_name_ring[slot]) - 1);
        g_name_ring[slot][sizeof(g_name_ring[slot]) - 1] = '\0';
        if (!g_logged_self_name.exchange(true)) {
            net_log("GetFriendPersonaName(self=%llu) -> %s", static_cast<unsigned long long>(id), g_name_ring[slot]);
        }
        return g_name_ring[slot];
    }
    std::lock_guard<std::mutex> lk(g_peers_mu);
    for (size_t i = 0; i < g_proxy_peer_count; ++i) {
        if (g_proxy_peers[i].steam_id == id) {
            std::strncpy(g_name_ring[slot], g_proxy_peers[i].name, sizeof(g_name_ring[slot]) - 1);
            g_name_ring[slot][sizeof(g_name_ring[slot]) - 1] = '\0';
            return g_name_ring[slot];
        }
    }
    return "";
}

#pragma pack(push, 8)
struct ProxyFriendGameInfo_t {
    uint64_t game_id;
    uint32_t game_ip;
    uint16_t game_port;
    uint16_t query_port;
    uint64_t lobby_id;
};
#pragma pack(pop)

bool __fastcall hook_SF_GetFriendGamePlayed(void*, void*, uint32_t lo, uint32_t hi, ProxyFriendGameInfo_t* out) {
    if (!out) return false;
    uint64_t id = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    std::lock_guard<std::mutex> lk(g_peers_mu);
    for (size_t i = 0; i < g_proxy_peer_count; ++i) {
        if (g_proxy_peers[i].steam_id == id) {
            std::memset(out, 0, sizeof(*out));
            out->game_id = 213120ULL; // Transformers: Fall of Cybertron AppID
            // Parse session hex from rp if available so lobby_id is non-zero when peer is in a room
            uint64_t sid = 0;
            const char* rp = g_proxy_peers[i].rp;
            if (rp && std::strlen(rp) >= 16) {
                char hex16[17]{};
                std::memcpy(hex16, rp, 16);
                char* endp = nullptr;
                unsigned long long v = std::strtoull(hex16, &endp, 16);
                if (endp == hex16 + 16) sid = static_cast<uint64_t>(v);
            }
            if (sid != 0) {
                out->lobby_id = 0x0180000000000000ULL | (sid & 0xFFFFFFFFULL);
                out->game_ip = 0x7FC80001u;
                out->game_port = 7777;
                out->query_port = 7777;
            }
            return true;
        }
    }
    using FnGetGame = bool(__thiscall*)(void*, uint32_t, uint32_t, ProxyFriendGameInfo_t*);
    if (g_real_steam_friends && g_real_sf_vtbl[8]) {
        return reinterpret_cast<FnGetGame>(g_real_sf_vtbl[8])(g_real_steam_friends, lo, hi, out);
    }
    return false;
}

bool __fastcall hook_SF_HasFriend(void*, void*, uint32_t lo, uint32_t hi, int flags) {
    if ((flags & 0x04) == 0 && flags != 0xFFFF) return false;
    uint64_t id = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    std::lock_guard<std::mutex> lk(g_peers_mu);
    for (size_t i = 0; i < g_proxy_peer_count; ++i) {
        if (g_proxy_peers[i].steam_id == id) return true;
    }
    return false;
}

static char g_rp_ring[8][128]{};
static std::atomic<uint32_t> g_rp_ring_idx{0};

bool __fastcall hook_SF_SetRichPresence(void*, void*, const char* key, const char* val) {
    if (key && std::strcmp(key, "sessionAndPresence") == 0) {
        std::string v = val ? val : "";
        if (v.size() > 127) v.resize(127);
        bool changed = false;
        {
            std::lock_guard<std::mutex> lk(g_peers_mu);
            if (v != g_self_rp) {
                std::strncpy(g_self_rp, v.c_str(), sizeof(g_self_rp) - 1);
                g_self_rp[sizeof(g_self_rp) - 1] = '\0';
                changed = true;
            }
        }
        if (changed) {
            g_self_rp_dirty = true;
            net_log("SetRichPresence(sessionAndPresence) -> '%s'", v.c_str());
        }
    }
    using FnSetRP = bool(__thiscall*)(void*, const char*, const char*);
    if (g_real_steam_friends && g_real_sf_vtbl[36]) {
        return reinterpret_cast<FnSetRP>(g_real_sf_vtbl[36])(g_real_steam_friends, key, val);
    }
    return true;
}

const char* __fastcall hook_SF_GetFriendRichPresence(void*, void*, uint32_t lo, uint32_t hi, const char* key) {
    if (key && std::strcmp(key, "sessionAndPresence") == 0) {
        uint64_t id = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
        uint32_t slot = g_rp_ring_idx.fetch_add(1) & 7u;
        std::lock_guard<std::mutex> lk(g_peers_mu);
        for (size_t i = 0; i < g_proxy_peer_count; ++i) {
            if (g_proxy_peers[i].steam_id == id) {
                std::strncpy(g_rp_ring[slot], g_proxy_peers[i].rp, sizeof(g_rp_ring[slot]) - 1);
                g_rp_ring[slot][sizeof(g_rp_ring[slot]) - 1] = '\0';
                static std::string s_last_rp_log;
                if (g_rp_ring[slot][0] != '\0' && s_last_rp_log != g_rp_ring[slot]) {
                    s_last_rp_log = g_rp_ring[slot];
                    net_log("GetFriendRichPresence(%llu, sessionAndPresence) -> '%s'",
                            static_cast<unsigned long long>(id), g_rp_ring[slot]);
                }
                return g_rp_ring[slot];
            }
        }
        return "";
    }
    using FnGetRP = const char*(__thiscall*)(void*, uint32_t, uint32_t, const char*);
    if (g_real_steam_friends && g_real_sf_vtbl[38]) {
        return reinterpret_cast<FnGetRP>(g_real_sf_vtbl[38])(g_real_steam_friends, lo, hi, key);
    }
    return "";
}

void* __cdecl hook_SteamFriends() {
    if (!g_orig_SteamFriends) return nullptr;
    void* real = g_orig_SteamFriends();
    if (!real) return nullptr;
    std::lock_guard<std::mutex> lk(g_steam_wrap_mu);
    g_real_steam_friends = real;
    if (!g_sf_vtbl_ready) {
        void** rvt = *reinterpret_cast<void***>(real);
        for (size_t i = 0; i < 64; ++i) {
            g_real_sf_vtbl[i] = rvt[i];
            g_proxy_sf_vtbl[i] = make_this_thunk(&g_real_steam_friends, &g_real_sf_vtbl[i]);
        }
        g_proxy_sf_vtbl[0] = reinterpret_cast<void*>(&hook_SF_GetPersonaName);
        g_proxy_sf_vtbl[3] = reinterpret_cast<void*>(&hook_SF_GetFriendCount);
        g_proxy_sf_vtbl[4] = reinterpret_cast<void*>(&hook_SF_GetFriendByIndex);
        g_proxy_sf_vtbl[5] = reinterpret_cast<void*>(&hook_SF_GetFriendRelationship);
        g_proxy_sf_vtbl[6] = reinterpret_cast<void*>(&hook_SF_GetFriendPersonaState);
        g_proxy_sf_vtbl[7] = reinterpret_cast<void*>(&hook_SF_GetFriendPersonaName);
        g_proxy_sf_vtbl[8] = reinterpret_cast<void*>(&hook_SF_GetFriendGamePlayed);
        g_proxy_sf_vtbl[10] = reinterpret_cast<void*>(&hook_SF_HasFriend);
        g_proxy_sf_vtbl[36] = reinterpret_cast<void*>(&hook_SF_SetRichPresence);
        g_proxy_sf_vtbl[38] = reinterpret_cast<void*>(&hook_SF_GetFriendRichPresence);
        FlushInstructionCache(GetCurrentProcess(), g_thunk_page, 4096);
        g_sf_vtbl_ready = true;
        net_log("SteamFriends auto-friends proxy installed (persona=%s)", g_self_persona_name);
    }
    return &g_proxy_sf;
}

bool contains_ci(const char* haystack, const char* needle) {
    if (!haystack || !needle) return false;
    std::string h(haystack), n(needle);
    for (auto& c : h) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (auto& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return h.find(n) != std::string::npos;
}

hostent* make_hostent(const char* hostname, uint32_t ipv4_net) {
    std::memset(&t_fake_he, 0, sizeof(t_fake_he));
    std::strncpy(t_fake_he.name, hostname ? hostname : "localhost", sizeof(t_fake_he.name) - 1);
    t_fake_he.addr.s_addr = ipv4_net;
    t_fake_he.addr_list[0] = reinterpret_cast<char*>(&t_fake_he.addr);
    t_fake_he.addr_list[1] = nullptr;
    t_fake_he.he.h_name = t_fake_he.name;
    t_fake_he.he.h_aliases = t_fake_he.aliases;
    t_fake_he.he.h_addrtype = AF_INET;
    t_fake_he.he.h_length = 4;
    t_fake_he.he.h_addr_list = t_fake_he.addr_list;
    return &t_fake_he.he;
}

hostent* WSAAPI hook_gethostbyname(const char* name) {
    if (name) {
        if (contains_ci(name, "wfc2-pc-auth") || contains_ci(name, "auth.prod.demonware") ||
            contains_ci(name, "auth.dev.demonware")) {
            net_log("DNS redirect AUTH: %s -> 127.0.0.2", name);
            return make_hostent(name, g_auth_marker_ip_net);
        }
        if (contains_ci(name, "wfc2-pc-lobby") || contains_ci(name, "lobby.prod.demonware") ||
            contains_ci(name, "lobby.dev.demonware")) {
            net_log("DNS redirect LOBBY: %s -> 127.0.0.1", name);
            return make_hostent(name, g_lobby_marker_ip_net);
        }
        if (contains_ci(name, "stun.") && contains_ci(name, "demonware.net")) {
            const char* ip_str = "127.0.0.1";
            if (contains_ci(name, "stun.eu.")) ip_str = "127.0.0.3";
            else if (contains_ci(name, "stun.jp.")) ip_str = "127.0.0.4";
            else if (contains_ci(name, "stun.au.")) ip_str = "127.0.0.5";
            uint32_t ip_net = g_lobby_marker_ip_net;
            inet_pton(AF_INET, ip_str, &ip_net);
            net_log("DNS redirect STUN: %s -> %s", name, ip_str);
            return make_hostent(name, ip_net);
        }
        if (contains_ci(name, "hmstelemetry")) {
            net_log("DNS sinkhole telemetry: %s -> 127.0.0.1", name);
            return make_hostent(name, g_lobby_marker_ip_net);
        }
    }
    return g_orig_gethostbyname(name);
}

bool is_local_port_open(uint16_t port) {
    if (!g_orig_connect) return false;
    SOCKET ts = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ts == INVALID_SOCKET) return false;
    u_long nb = 1;
    ioctlsocket(ts, FIONBIO, &nb);
    sockaddr_in la{};
    la.sin_family = AF_INET;
    la.sin_addr.s_addr = g_lobby_marker_ip_net;
    la.sin_port = htons(port);
    int r = g_orig_connect(ts, reinterpret_cast<const sockaddr*>(&la), sizeof(la));
    bool ok = (r == 0);
    if (!ok && WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set wfds, efds;
        FD_ZERO(&wfds); FD_SET(ts, &wfds);
        FD_ZERO(&efds); FD_SET(ts, &efds);
        timeval tv{0, 100000}; // 100ms loopback probe
        if (select(0, nullptr, &wfds, &efds, &tv) > 0 && !FD_ISSET(ts, &efds)) {
            int so_err = 0, slen = sizeof(so_err);
            if (getsockopt(ts, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &slen) == 0 && so_err == 0) {
                ok = true;
            }
        }
    }
    closesocket(ts);
    return ok;
}

int WSAAPI hook_connect(SOCKET s, const sockaddr* name, int namelen) {
    if (name && namelen >= static_cast<int>(sizeof(sockaddr_in)) && name->sa_family == AF_INET) {
        sockaddr_in addr = *reinterpret_cast<const sockaddr_in*>(name);
        uint16_t port = ntohs(addr.sin_port);
        if (port == 3074 || port == static_cast<uint16_t>(g_cfg.lobby_port) || port == static_cast<uint16_t>(g_cfg.auth_port)) {
            if (addr.sin_addr.s_addr == g_auth_marker_ip_net) {
                // Local-first routing: always hit local tfoc_server.exe when running so personal
                // saves/progress stay isolated on this PC even when joining another player's room!
                // tfoc_server.exe relays matchmaking (svc=21) & messaging (svc=11) upstream to host.
                bool use_local = g_cfg.local_save_enabled && is_local_port_open(static_cast<uint16_t>(g_cfg.auth_port));
                if (use_local) {
                    addr.sin_addr.s_addr = g_lobby_marker_ip_net;
                    addr.sin_port = htons(static_cast<u_short>(g_cfg.auth_port));
                    net_log("CONNECT AUTH local-first -> 127.0.0.1:%d (personal save isolated)", g_cfg.auth_port);
                } else if (g_cfg.mode == "steam_relay" && g_relay_joined.load()) {
                    addr.sin_addr.s_addr = g_lobby_marker_ip_net;
                    addr.sin_port = htons(g_relay_auth_port.load());
                    net_log("CONNECT AUTH via SDR tunnel -> 127.0.0.1:%u", g_relay_auth_port.load());
                } else if (g_cfg.mode == "lan" && g_lan_host_ip_net != 0 && g_lan_host_ip_net != g_lobby_marker_ip_net) {
                    addr.sin_addr.s_addr = g_lan_host_ip_net;
                    addr.sin_port = htons(static_cast<u_short>(g_cfg.auth_port));
                    net_log("CONNECT AUTH via LAN -> %s:%d", g_cfg.lan_host_ip.c_str(), g_cfg.auth_port);
                } else {
                    addr.sin_addr.s_addr = g_lobby_marker_ip_net;
                    addr.sin_port = htons(static_cast<u_short>(g_cfg.auth_port));
                    net_log("CONNECT AUTH local -> 127.0.0.1:%d", g_cfg.auth_port);
                }
                return g_orig_connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
            }
            if (addr.sin_addr.s_addr == g_lobby_marker_ip_net) {
                bool use_local = g_cfg.local_save_enabled && is_local_port_open(static_cast<uint16_t>(g_cfg.lobby_port));
                if (use_local) {
                    addr.sin_port = htons(static_cast<u_short>(g_cfg.lobby_port));
                    net_log("CONNECT LOBBY local-first -> 127.0.0.1:%d (personal save isolated)", g_cfg.lobby_port);
                } else if (g_cfg.mode == "steam_relay" && g_relay_joined.load()) {
                    addr.sin_addr.s_addr = g_lobby_marker_ip_net;
                    addr.sin_port = htons(g_relay_lobby_port.load());
                    net_log("CONNECT LOBBY via SDR tunnel -> 127.0.0.1:%u", g_relay_lobby_port.load());
                } else if (g_cfg.mode == "lan" && g_lan_host_ip_net != 0 && g_lan_host_ip_net != g_lobby_marker_ip_net) {
                    addr.sin_addr.s_addr = g_lan_host_ip_net;
                    addr.sin_port = htons(static_cast<u_short>(g_cfg.lobby_port));
                    net_log("CONNECT LOBBY via LAN -> %s:%d", g_cfg.lan_host_ip.c_str(), g_cfg.lobby_port);
                } else {
                    addr.sin_port = htons(static_cast<u_short>(g_cfg.lobby_port));
                    net_log("CONNECT LOBBY local -> 127.0.0.1:%d", g_cfg.lobby_port);
                }
                return g_orig_connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
            }
        }
    }
    return g_orig_connect(s, name, namelen);
}

bool is_virtual_sdr_ip(uint32_t ip_net) {
    // 127.200.x.y in network byte order: byte0=127, byte1=200
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&ip_net);
    return b[0] == 127 && b[1] == 200;
}

static std::atomic<uint32_t> g_udp_tx_log{0};
static std::atomic<uint32_t> g_udp_rx_log{0};
static std::atomic<uint32_t> g_udp_stun_tx_log{0};
static std::atomic<uint32_t> g_udp_err_log{0};

int WSAAPI hook_sendto(SOCKET s, const char* buf, int len, int flags, const sockaddr* to, int tolen) {
    if (to && tolen >= static_cast<int>(sizeof(sockaddr_in)) && to->sa_family == AF_INET) {
        const auto* sin = reinterpret_cast<const sockaddr_in*>(to);
        if (g_cfg.mode == "steam_relay" && is_virtual_sdr_ip(sin->sin_addr.s_addr)) {
            uint32_t c = ++g_udp_tx_log;
            uint8_t b0 = (buf && len > 0) ? static_cast<uint8_t>(buf[0]) : 0;
            if (c <= 15 || (len <= 128 && b0 >= 0x01 && b0 <= 0x04 && c <= 60) || (c % 200) == 0) {
                net_log("UDP TX SDR #%u len=%d b0=0x%02X dst_port=%u -> 127.0.0.1:%d",
                        c, len, b0, static_cast<unsigned>(ntohs(sin->sin_port)), g_cfg.relay_udp_base_port);
            }
            sockaddr_in relay{};
            relay.sin_family = AF_INET;
            relay.sin_addr.s_addr = g_lobby_marker_ip_net;
            relay.sin_port = htons(static_cast<u_short>(g_cfg.relay_udp_base_port));
            int rc = g_orig_sendto(s, buf, len, flags, reinterpret_cast<const sockaddr*>(&relay), sizeof(relay));
            if (rc == SOCKET_ERROR) {
                int wsa = WSAGetLastError();
                if (wsa != WSAEWOULDBLOCK) {
                    uint32_t ec = ++g_udp_err_log;
                    if (ec <= 10 || (ec % 100) == 0) net_log("WARN UDP TX SDR sendto error wsa=%d len=%d", wsa, len);
                }
            }
            return rc;
        }
        if (sin->sin_addr.s_addr == g_lobby_marker_ip_net && ntohs(sin->sin_port) == static_cast<uint16_t>(g_cfg.stun_port)) {
            uint32_t sc = ++g_udp_stun_tx_log;
            if (sc <= 12 || (sc % 100) == 0) {
                uint8_t b0 = (buf && len > 0) ? static_cast<uint8_t>(buf[0]) : 0;
                net_log("UDP TX STUN #%u len=%d b0=0x%02X -> 127.0.0.1:%d", sc, len, b0, g_cfg.stun_port);
            }
        }
    }
    return g_orig_sendto(s, buf, len, flags, to, tolen);
}

int WSAAPI hook_recvfrom(SOCKET s, char* buf, int len, int flags, sockaddr* from, int* fromlen) {
    int n = g_orig_recvfrom(s, buf, len, flags, from, fromlen);
    if (n > 0 && from && fromlen && *fromlen >= static_cast<int>(sizeof(sockaddr_in)) && from->sa_family == AF_INET) {
        auto* sin = reinterpret_cast<sockaddr_in*>(from);
        if (sin->sin_addr.s_addr == g_lobby_marker_ip_net && ntohs(sin->sin_port) == static_cast<uint16_t>(g_cfg.relay_udp_base_port)) {
            sin->sin_addr.s_addr = g_virtual_host_ip_net.load();
            sin->sin_port = htons(7777);
            uint32_t c = ++g_udp_rx_log;
            uint8_t b0 = buf ? static_cast<uint8_t>(buf[0]) : 0;
            if (c <= 15 || (n <= 128 && b0 >= 0x01 && b0 <= 0x04 && c <= 60) || (c % 200) == 0) {
                net_log("UDP RX SDR #%u len=%d b0=0x%02X (rewrote from 27700 -> %s:7777)",
                        c, n, b0, g_cfg.virtual_host_ip.c_str());
            }
        }
    }
    return n;
}

LSTATUS WINAPI hook_RegQueryValueExA(HKEY hKey, LPCSTR lpValueName, LPDWORD lpReserved,
                                     LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData) {
    bool is_cdkey = (lpValueName && _stricmp(lpValueName, "CDKey") == 0);
    bool is_key = (lpValueName && _stricmp(lpValueName, "Key") == 0);
    if (is_cdkey) {
        // Always override CDKey with AuthKey so a real Steam registry CDKey neither breaks local Auth nor leaks.
        DWORD need = static_cast<DWORD>(g_cfg.auth_key.size() + 1);
        if (lpType) *lpType = REG_SZ;
        if (lpData && lpcbData && *lpcbData >= need) {
            std::memcpy(lpData, g_cfg.auth_key.c_str(), need);
            *lpcbData = need;
            return ERROR_SUCCESS;
        }
        if (lpcbData) *lpcbData = need;
        return lpData ? ERROR_MORE_DATA : ERROR_SUCCESS;
    }
    LSTATUS rc = g_orig_RegQueryValueExA(hKey, lpValueName, lpReserved, lpType, lpData, lpcbData);
    if (rc != ERROR_SUCCESS && is_key) {
        DWORD need = static_cast<DWORD>(g_cfg.auth_key.size() + 1);
        if (lpType) *lpType = REG_SZ;
        if (lpData && lpcbData && *lpcbData >= need) {
            std::memcpy(lpData, g_cfg.auth_key.c_str(), need);
            *lpcbData = need;
            return ERROR_SUCCESS;
        }
        if (lpcbData) *lpcbData = need;
        return lpData ? ERROR_MORE_DATA : ERROR_SUCCESS;
    }
    return rc;
}

LSTATUS WINAPI hook_RegQueryValueExW(HKEY hKey, LPCWSTR lpValueName, LPDWORD lpReserved,
                                     LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData) {
    bool is_cdkey = (lpValueName && _wcsicmp(lpValueName, L"CDKey") == 0);
    bool is_key = (lpValueName && _wcsicmp(lpValueName, L"Key") == 0);
    if (is_cdkey) {
        // Always override CDKey with AuthKey so a real Steam registry CDKey neither breaks local Auth nor leaks.
        std::wstring wk = tfoc::cfg::utf8_to_wide(g_cfg.auth_key);
        DWORD need = static_cast<DWORD>((wk.size() + 1) * sizeof(wchar_t));
        if (lpType) *lpType = REG_SZ;
        if (lpData && lpcbData && *lpcbData >= need) {
            std::memcpy(lpData, wk.c_str(), need);
            *lpcbData = need;
            net_log("RegQueryValueExW(CDKey) -> virtual auth_key=%s", g_cfg.auth_key.c_str());
            return ERROR_SUCCESS;
        }
        if (lpcbData) *lpcbData = need;
        return lpData ? ERROR_MORE_DATA : ERROR_SUCCESS;
    }
    LSTATUS rc = g_orig_RegQueryValueExW(hKey, lpValueName, lpReserved, lpType, lpData, lpcbData);
    if (is_key) {
        net_log("RegQueryValueExW(Key) orig_rc=%ld", static_cast<long>(rc));
    }
    if (rc != ERROR_SUCCESS && is_key) {
        std::wstring wk = tfoc::cfg::utf8_to_wide(g_cfg.auth_key);
        DWORD need = static_cast<DWORD>((wk.size() + 1) * sizeof(wchar_t));
        if (lpType) *lpType = REG_SZ;
        if (lpData && lpcbData && *lpcbData >= need) {
            std::memcpy(lpData, wk.c_str(), need);
            *lpcbData = need;
            net_log("RegQueryValueExW(Key) -> virtual auth_key=%s", g_cfg.auth_key.c_str());
            return ERROR_SUCCESS;
        }
        if (lpcbData) *lpcbData = need;
        return lpData ? ERROR_MORE_DATA : ERROR_SUCCESS;
    }
    return rc;
}

// Generic IAT patcher (matches by DLL name + function name or ordinal)
bool patch_iat_entry(HMODULE mod, const char* dll_name, const char* func_name, uint16_t ordinal,
                     void* new_fn, void** old_fn_out) {
    auto* base = reinterpret_cast<uint8_t*>(mod);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;

    auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; desc->Name; ++desc) {
        const char* cur_dll = reinterpret_cast<const char*>(base + desc->Name);
        if (_stricmp(cur_dll, dll_name) != 0) continue;
        auto* ilt = reinterpret_cast<IMAGE_THUNK_DATA*>(base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk));
        auto* iat = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        for (; ilt->u1.AddressOfData; ++ilt, ++iat) {
            bool match = false;
            if (IMAGE_SNAP_BY_ORDINAL(ilt->u1.Ordinal)) {
                match = (ordinal != 0 && IMAGE_ORDINAL(ilt->u1.Ordinal) == ordinal);
            } else if (func_name) {
                auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + ilt->u1.AddressOfData);
                match = (std::strcmp(reinterpret_cast<const char*>(ibn->Name), func_name) == 0);
            }
            if (match) {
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

bool verify_exe_sha1_matches_supported() {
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
        while (ReadFile(hf, buf, sizeof(buf), &rd, nullptr) && rd > 0) {
            BCryptHashData(hHash, buf, rd, 0);
        }
        BCryptFinishHash(hHash, digest, 20, 0);
        char hex[41]{};
        for (int i = 0; i < 20; ++i) std::snprintf(hex + i * 2, 3, "%02X", digest[i]);
        ok = (std::strcmp(hex, "8EEA849008624D203578A089240A71C6A903D322") == 0) ||
             (std::strcmp(hex, "237F8BBDB036E530721925092B7F206F480D315F") == 0) ||
             (std::strcmp(hex, "CCA0091812EAB1BA5E1247181EE28500B8035110") == 0);
        BCryptDestroyHash(hHash);
    }
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    CloseHandle(hf);
    return ok;
}

// Optional bdLog hook (VA 0x00F34B00 in TFOC.exe SHA1 8EEA849008624D203578A089240A71C6A903D322)
void __cdecl hook_bd_log(int, const char* baseChannel, const char*, const char*, const char* func, unsigned int, const char* fmt, ...) {
    char msg[2048]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt ? fmt : "", ap);
    va_end(ap);
    net_log("bdLog[%s%s]: %s", baseChannel ? baseChannel : "", func ? func : "", msg);
}

void install_bd_log_hook() {
    if (!verify_exe_sha1_matches_supported()) {
        net_log("bdLog hook skipped (SHA1 mismatch)");
        return;
    }
    uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    uint8_t* target = reinterpret_cast<uint8_t*>(base + (0x00F34B00u - 0x00400000u));
    DWORD old_prot = 0;
    if (VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &old_prot)) {
        int32_t rel = reinterpret_cast<uint8_t*>(&hook_bd_log) - (target + 5);
        target[0] = 0xE9; // jmp rel32
        std::memcpy(target + 1, &rel, 4);
        VirtualProtect(target, 5, old_prot, &old_prot);
        FlushInstructionCache(GetCurrentProcess(), target, 5);
        net_log("bdLog hook installed at %p (base=0x%08X)", target, static_cast<unsigned>(base));
    }
}

void poll_relay_thread() {
    Sleep(1500); // Ensure loader lock has exited completely before Winsock calls
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    while (g_running) {
        if (g_cfg.mode == "steam_relay") {
            std::string body;
            if (tfoc::cfg::http_local_request(g_cfg.relay_api_port, "GET", "/status", "", body, 400)) {
                std::string role = tfoc::cfg::json_get_str(body, "role", "idle");
                bool joined = (role == "joined");
                static std::string s_last_role;
                if (role != s_last_role) {
                    net_log("Relay role changed: '%s' -> '%s'", s_last_role.c_str(), role.c_str());
                    s_last_role = role;
                }
                g_relay_joined = joined;
                int ap = static_cast<int>(tfoc::cfg::json_get_int(body, "relay_auth_port", 23075));
                int lp = static_cast<int>(tfoc::cfg::json_get_int(body, "relay_lobby_port", 23074));
                g_relay_auth_port = static_cast<uint16_t>(ap);
                g_relay_lobby_port = static_cast<uint16_t>(lp);
                std::string sid_s = tfoc::cfg::json_get_str(body, "steam_id", "0");
                uint64_t sid = 0;
                try { sid = std::stoull(sid_s); } catch (...) {}
                if (sid != 0) g_effective_steam_id = sid;
            }
        }
        // Push local sessionAndPresence RichPresence to local server (which splices active Private Match
        // session ID over zeroed prefixes before forwarding to tfoc_steam_relay.exe).
        if (g_self_rp_dirty.exchange(false)) {
            std::string rp_copy;
            {
                std::lock_guard<std::mutex> lk(g_peers_mu);
                rp_copy = g_self_rp;
            }
            std::string payload = "{\"rp\":\"" + tfoc::cfg::json_escape(rp_copy) + "\"}";
            std::string rresp;
            bool ok = tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/rich_presence", payload, rresp, 300);
            if (!ok && g_cfg.mode == "steam_relay") {
                tfoc::cfg::http_local_request(g_cfg.relay_api_port, "POST", "/rich_presence", payload, rresp, 300);
            }
        }
        // Pull live peer list from local tfoc_server.exe (works for BOTH Steam Relay & LAN!)
        {
            std::string pbody;
            if (tfoc::cfg::http_local_request(g_cfg.server_api_port, "GET", "/peers", "", pbody, 300)) {
                size_t cnt = 0;
                ProxyPeer tmp[kMaxProxyPeers]{};
                size_t pos = pbody.find("\"peers\"");
                if (pos != std::string::npos) {
                    pos = pbody.find('[', pos);
                    while (pos != std::string::npos && cnt < kMaxProxyPeers) {
                        size_t a = pbody.find('{', pos);
                        if (a == std::string::npos) break;
                        size_t b = pbody.find('}', a);
                        if (b == std::string::npos) break;
                        std::string obj = pbody.substr(a, b - a + 1);
                        std::string sid_s = tfoc::cfg::json_get_str(obj, "steam_id", "0");
                        std::string nm = tfoc::cfg::json_get_str(obj, "name", "");
                        std::string rp = tfoc::cfg::json_get_str(obj, "rp", "");
                        uint64_t sid = 0;
                        try { sid = std::stoull(sid_s); } catch (...) {}
                        if (sid != 0 && !nm.empty()) {
                            tmp[cnt].steam_id = sid;
                            std::strncpy(tmp[cnt].name, nm.c_str(), sizeof(tmp[cnt].name) - 1);
                            if (!rp.empty()) {
                                std::strncpy(tmp[cnt].rp, rp.c_str(), sizeof(tmp[cnt].rp) - 1);
                            }
                            ++cnt;
                        }
                        pos = b + 1;
                    }
                }
                std::string self_nm = tfoc::cfg::json_get_str(pbody, "self_name", "");
                static std::string s_last_peers_sig;
                std::string sig;
                for (size_t i = 0; i < cnt; ++i) {
                    sig += std::string(tmp[i].name) + "(" + std::to_string(tmp[i].steam_id) + "),";
                }
                if (sig != s_last_peers_sig) {
                    s_last_peers_sig = sig;
                    net_log("Peers synced from server: count=%zu [%s]", cnt, sig.c_str());
                }
                std::lock_guard<std::mutex> lk(g_peers_mu);
                if (!self_nm.empty()) {
                    std::strncpy(g_self_persona_name, self_nm.c_str(), sizeof(g_self_persona_name) - 1);
                    g_self_persona_name[sizeof(g_self_persona_name) - 1] = '\0';
                }
                std::memcpy(g_proxy_peers, tmp, sizeof(tmp));
                g_proxy_peer_count = cnt;
            }
        }
        Sleep(1000);
    }
    WSACleanup();
}

static DWORD WINAPI poll_thread_proc(LPVOID) {
    poll_relay_thread();
    return 0;
}

void load_real_dinput8() {
    if (g_real_DirectInput8Create) return;
    wchar_t sys[MAX_PATH]{};
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring path = std::wstring(sys) + L"\\dinput8.dll";
    g_real_dinput8 = LoadLibraryW(path.c_str());
    if (g_real_dinput8) {
        g_real_DirectInput8Create = reinterpret_cast<FnDirectInput8Create>(GetProcAddress(g_real_dinput8, "DirectInput8Create"));
    }
}

void init_proxy(HMODULE self_mod) {
    g_game_root = tfoc::cfg::root_dir_from_module(self_mod);
    g_log_path = g_game_root + L"\\Binaries\\tfoc_net.log";
    g_cfg.load(g_game_root + L"\\tfoc_fix.ini");

    inet_pton(AF_INET, "127.0.0.1", &g_lobby_marker_ip_net);
    inet_pton(AF_INET, "127.0.0.2", &g_auth_marker_ip_net);
    inet_pton(AF_INET, g_cfg.lan_host_ip.c_str(), &g_lan_host_ip_net);
    uint32_t vip = 0;
    inet_pton(AF_INET, g_cfg.virtual_host_ip.c_str(), &vip);
    g_virtual_host_ip_net = vip;
    if (!g_cfg.player_name.empty()) {
        std::strncpy(g_self_persona_name, g_cfg.player_name.c_str(), sizeof(g_self_persona_name) - 1);
    }

    if (g_cfg.mode == "steam_relay" && g_cfg.steam_app_id > 0) {
        std::wstring app_id_s = std::to_wstring(g_cfg.steam_app_id);
        SetEnvironmentVariableW(L"SteamAppId", app_id_s.c_str());
        SetEnvironmentVariableW(L"SteamGameId", app_id_s.c_str());
        SetEnvironmentVariableW(L"SteamOverlayGameId", app_id_s.c_str());
    }

    HMODULE exe_mod = GetModuleHandleW(nullptr);
    bool h1 = patch_iat_entry(exe_mod, "WSOCK32.dll", nullptr, 52, reinterpret_cast<void*>(&hook_gethostbyname), reinterpret_cast<void**>(&g_orig_gethostbyname));
    bool h2 = patch_iat_entry(exe_mod, "WSOCK32.dll", nullptr, 4, reinterpret_cast<void*>(&hook_connect), reinterpret_cast<void**>(&g_orig_connect));
    bool h3 = patch_iat_entry(exe_mod, "WSOCK32.dll", nullptr, 20, reinterpret_cast<void*>(&hook_sendto), reinterpret_cast<void**>(&g_orig_sendto));
    bool h4 = patch_iat_entry(exe_mod, "WSOCK32.dll", nullptr, 17, reinterpret_cast<void*>(&hook_recvfrom), reinterpret_cast<void**>(&g_orig_recvfrom));
    bool h5 = patch_iat_entry(exe_mod, "ADVAPI32.dll", "RegQueryValueExA", 0, reinterpret_cast<void*>(&hook_RegQueryValueExA), reinterpret_cast<void**>(&g_orig_RegQueryValueExA));
    bool h6 = patch_iat_entry(exe_mod, "ADVAPI32.dll", "RegQueryValueExW", 0, reinterpret_cast<void*>(&hook_RegQueryValueExW), reinterpret_cast<void**>(&g_orig_RegQueryValueExW));
    bool h7 = patch_iat_entry(exe_mod, "steam_api.dll", "SteamFriends", 0, reinterpret_cast<void*>(&hook_SteamFriends), reinterpret_cast<void**>(&g_orig_SteamFriends));
    bool h8 = patch_iat_entry(exe_mod, "steam_api.dll", "SteamUser", 0, reinterpret_cast<void*>(&hook_SteamUser), reinterpret_cast<void**>(&g_orig_SteamUser));
    bool h9 = patch_iat_entry(exe_mod, "steam_api.dll", "SteamAPI_RestartAppIfNecessary", 0, reinterpret_cast<void*>(&hook_SteamAPI_RestartAppIfNecessary), reinterpret_cast<void**>(&g_orig_SteamAPI_RestartAppIfNecessary));

    net_log("tfoc_net_proxy loaded (mode=%s, app_id=%d, player=%s, hooks: dns=%d conn=%d sendto=%d recvfrom=%d regA=%d regW=%d sf=%d su=%d restart=%d)",
            g_cfg.mode.c_str(), g_cfg.steam_app_id, g_self_persona_name, h1, h2, h3, h4, h5, h6, h7, h8, h9);

    if (g_cfg.enable_bd_log) {
        install_bd_log_hook();
    }

    // FusionFix-style ASI plugin loader (Binaries\plugins\*.asi and Binaries\scripts\*.asi)
    if (g_cfg.asi_loader_enabled) {
        auto load_dir = [](const std::wstring& dir) {
            std::wstring pattern = dir + L"\\*.asi";
            WIN32_FIND_DATAW fd{};
            HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
            if (hFind == INVALID_HANDLE_VALUE) return;
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::wstring full = dir + L"\\" + fd.cFileName;
                HMODULE mod = LoadLibraryW(full.c_str());
                std::string name_u8 = tfoc::cfg::wide_to_utf8(fd.cFileName);
                if (mod) {
                    using FnInitAsi = void (*)();
                    auto init_fn = reinterpret_cast<FnInitAsi>(GetProcAddress(mod, "InitializeASI"));
                    if (init_fn) init_fn();
                    net_log("ASI loaded: %s (InitializeASI=%d)", name_u8.c_str(), init_fn ? 1 : 0);
                } else {
                    net_log("ASI load failed: %s (err=%lu)", name_u8.c_str(), GetLastError());
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        };
        load_dir(g_game_root + L"\\Binaries\\plugins");
        load_dir(g_game_root + L"\\Binaries\\scripts");
    }

    HANDLE hThr = CreateThread(nullptr, 0, poll_thread_proc, nullptr, 0, nullptr);
    if (hThr) CloseHandle(hThr);
}

} // namespace

extern "C" HRESULT WINAPI proxy_DirectInput8Create(HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID* ppvOut, LPUNKNOWN punkOuter) {
    load_real_dinput8();
    if (!g_real_DirectInput8Create) return E_FAIL;
    return g_real_DirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter);
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        init_proxy(hinstDLL);
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        g_running = false;
        net_log("[EXIT] tfoc_net_proxy detaching clean");
    }
    return TRUE;
}
