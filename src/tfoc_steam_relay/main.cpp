// Transformers: Fall of Cybertron - Spacewar (AppID 480) Steam Datagram Relay Bridge
// Dynamically loads the user's installed steamclient64.dll via HKCU\Software\Valve\Steam\ActiveProcess
// (zero redistribution of Valve binaries).
//
// Features:
//   - Connects to Steam client as AppID 480 (Spacewar)
//   - ISteamMatchmaking lobbies tagged tfoc_fix=1 for room discovery, auto-join, host, browse
//   - ISteamNetworkingSockets SDR P2P multiplexed tunnel:
//       * Relays Demonware TCP (3074 Lobby, 3075 Auth) reliably from joined client -> host's tfoc_server.exe
//       * Relays TDwNetDriver UDP game packets (UnreliableNoDelay) between peers via Valve SDR
//   - Pushes live Spacewar room list into local tfoc_server.exe (/sync_remote_rooms)
//   - Exposes local JSON HTTP Control API on 127.0.0.1:21313 for TFOC_Launcher & dinput8.dll

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#define STEAM_API_NODLL
#define STEAMNETWORKINGSOCKETS_STEAMAPI
#include "steamtypes.h"
#include "steamuniverse.h"
#include "steamclientpublic.h"
#include "steam_api_common.h"
#include "steamnetworkingtypes.h"
#include "isteamclient.h"
#include "isteamuser.h"
#include "isteamfriends.h"
#include "isteamutils.h"
#include "isteammatchmaking.h"
#include "isteamnetworkingsockets.h"
#include "isteamnetworkingutils.h"

#include "../common/tfoc_config.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "advapi32.lib")

// CallbackMsg_t ABI layout matching Valve's steamclient64.dll
#pragma pack(push, 8)
struct RawCallbackMsg_t {
    HSteamUser m_hSteamUser;
    int m_iCallback;
    uint8* m_pubParam;
    int m_cubParam;
};
#pragma pack(pop)

// Global pointer to ISteamNetworkingUtils
static ISteamNetworkingUtils* g_net_utils = nullptr;

namespace {

using FnCreateInterface = void* (*)(const char* name, int* return_code);
using FnBGetCallback = bool (*)(HSteamPipe pipe, RawCallbackMsg_t* msg);
using FnFreeLastCallback = void (*)(HSteamPipe pipe);

// Wire multiplexing protocol over ISteamNetworkingSockets
constexpr uint8_t kPktUdp = 0x01;       // [0x01][u16 dst_port][u16 src_port][payload]
constexpr uint8_t kPktTcpOpen = 0x02;   // [0x02][u32 conn_id][u16 dst_port]
constexpr uint8_t kPktTcpData = 0x03;   // [0x03][u32 conn_id][bytes]
constexpr uint8_t kPktTcpClose = 0x04;  // [0x04][u32 conn_id]
constexpr uint8_t kPktPeerHello = 0x05; // [0x05][u64 steam_id][u8 nlen][name_bytes][u8 rplen][rp_bytes]
constexpr uint8_t kPktInvite    = 0x06; // [0x06][u64 target_steam_id][u64 from_steam_id][u64 session_id][u8 nlen][from_name]

constexpr int kClientRelayAuthPort = 23075;
constexpr int kClientRelayLobbyPort = 23074;

struct LobbyInfo {
    uint64_t lobby_id = 0;
    uint64_t host_steam_id = 0;
    std::string name;
    std::string host_name;
    std::string mode = "MP";
    int players = 1;
    int max_players = 10;
};

struct TcpTunnelEntry {
    SOCKET sock = INVALID_SOCKET;
    HSteamNetConnection peer_conn = k_HSteamNetConnection_Invalid;
    uint32_t conn_id = 0;
    uint16_t dst_port = 0;
    std::atomic<uint64_t> bytes_up{0};
    std::atomic<uint64_t> bytes_down{0};
    std::atomic<bool> alive{true};
};

std::atomic<bool> g_running{true};
std::mutex g_log_mu;
std::ofstream g_log_file;
std::mutex g_state_mu;

tfoc::cfg::FixConfig g_cfg;
std::wstring g_root;

HMODULE g_sc_mod = nullptr;
ISteamClient* g_client = nullptr;
HSteamPipe g_pipe = 0;
HSteamUser g_user = 0;
ISteamUser* g_steam_user = nullptr;
ISteamFriends* g_friends = nullptr;
ISteamUtils* g_utils = nullptr;
ISteamMatchmaking* g_mm = nullptr;
ISteamNetworkingSockets* g_net = nullptr;
FnBGetCallback g_get_cb = nullptr;
FnFreeLastCallback g_free_cb = nullptr;

HSteamListenSocket g_listen_sock = k_HSteamListenSocket_Invalid;
HSteamNetPollGroup g_poll_group = k_HSteamNetPollGroup_Invalid;

bool g_steam_connected = false;
uint64_t g_my_steam_id = 0;
std::string g_persona_name = "Offline";
std::string g_sdr_status = "Initializing";
std::string g_role = "idle"; // idle | hosting | joining | joined
uint64_t g_active_lobby_id = 0;
uint64_t g_host_steam_id = 0;
struct PeerInfo {
    uint64_t steam_id = 0;
    std::string name;
    std::string rp;
};

HSteamNetConnection g_host_conn = k_HSteamNetConnection_Invalid;
std::map<uint64_t, HSteamNetConnection> g_client_conn_map; // Deduplicated by peer SteamID64
struct DirectPeerEntry {
    std::string name;
    std::string rp;
    uint64_t last_seen = 0;
};
std::string g_self_rp;
std::map<uint64_t, DirectPeerEntry> g_direct_peers; // Direct SDR kPktPeerHello identities
std::map<HSteamNetConnection, uint64_t> g_conn_to_steam_id;
std::vector<PeerInfo> g_peers;
std::vector<LobbyInfo> g_rooms;
std::string g_pending_host_name;
int g_pending_host_max = 10;
std::string g_pending_host_mode = "MP";
std::string g_active_room_name;
bool g_initial_auto_done = false;
bool g_allow_auto_join = false;
bool g_create_in_flight = false;
bool g_join_in_flight = false;
bool g_manual_leave = false;
bool g_failover_pending = false;
bool g_failover_scan = false;
uint64_t g_failover_at_ms = 0;
uint64_t g_dead_lobby_id = 0;
uint64_t g_dead_lobby_until_ms = 0;
int g_live_ping_ms = -1;
int g_live_quality_pct = -1;
int g_relay_ping_ms = -1;
std::string g_relay_pop;
std::string g_error_code;
std::string g_error_detail;

SteamAPICall_t g_call_list = k_uAPICallInvalid;
SteamAPICall_t g_call_create = k_uAPICallInvalid;
SteamAPICall_t g_call_join = k_uAPICallInvalid;

std::mutex g_tcp_mu;
std::map<uint32_t, TcpTunnelEntry*> g_tcp_tunnels;
std::atomic<uint32_t> g_next_tunnel_id{1};

std::mutex g_udp_send_mu;
SOCKET g_udp_local_sock = INVALID_SOCKET;
uint16_t g_udp_last_game_port = 7777;
uint64_t g_udp_last_client_port = 0;
std::atomic<uint64_t> g_nattrav_injected{0};
std::atomic<uint64_t> g_tcp_tx_bytes{0};
std::atomic<uint64_t> g_tcp_rx_bytes{0};
std::atomic<uint64_t> g_udp_send_errs{0};
std::atomic<uint64_t> g_dtls_tx_logged{0};
std::atomic<uint64_t> g_dtls_rx_logged{0};

void log_msg(const std::string& msg);

LONG WINAPI relay_crash_filter(EXCEPTION_POINTERS* ep) {
    DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    PVOID addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    log_msg("CRASH code=0x" + [&]{ char b[16]; std::snprintf(b, sizeof(b), "%08lX", static_cast<unsigned long>(code)); return std::string(b); }() +
            " addr=0x" + [&]{ char b[24]; std::snprintf(b, sizeof(b), "%p", addr); return std::string(b); }());
    return EXCEPTION_CONTINUE_SEARCH;
}

void log_msg(const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_log_mu);
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char hdr[64];
    std::snprintf(hdr, sizeof(hdr), "[%02d:%02d:%02d.%03d][SDR] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::string line = std::string(hdr) + msg + "\n";
    std::cout << line;
    std::cout.flush();
    if (g_log_file.is_open()) {
        g_log_file << line;
        g_log_file.flush();
    }
}

std::string read_reg_str(HKEY root, const wchar_t* subkey, const wchar_t* val_name) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &hk) != ERROR_SUCCESS) return "";
    wchar_t buf[1024]{};
    DWORD sz = sizeof(buf), type = 0;
    LONG rc = RegQueryValueExW(hk, val_name, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz);
    RegCloseKey(hk);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return "";
    return tfoc::cfg::wide_to_utf8(buf);
}

void push_rooms_to_server() {
    std::vector<LobbyInfo> snap;
    uint64_t active_lid = 0;
    std::string role;
    {
        std::lock_guard<std::mutex> lk(g_state_mu);
        snap = g_rooms;
        active_lid = g_active_lobby_id;
        role = g_role;
    }
    std::ostringstream os;
    os << "[";
    for (size_t i = 0; i < snap.size(); ++i) {
        if (i > 0) os << ",";
        const auto& r = snap[i];
        bool is_self = (r.host_steam_id == g_my_steam_id) || (r.lobby_id == active_lid && role == "hosting");
        os << "{\"room_id\":\"steam-" << r.lobby_id
           << "\",\"session_id\":" << (r.lobby_id & 0x7FFFFFFFFFFFFFFFULL)
           << ",\"name\":\"" << tfoc::cfg::json_escape(r.name)
           << "\",\"host_name\":\"" << tfoc::cfg::json_escape(r.host_name)
           << "\",\"host_ip\":\"" << tfoc::cfg::json_escape(g_cfg.virtual_host_ip)
           << "\",\"host_port\":7777"
           << ",\"mode\":\"" << tfoc::cfg::json_escape(r.mode)
           << "\",\"is_self\":" << (is_self ? 1 : 0)
           << ",\"players\":" << r.players
           << ",\"max_players\":" << r.max_players << "}";
    }
    os << "]";
    std::string resp;
    tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/sync_remote_rooms", os.str(), resp, 800);
}

void sdr_send(HSteamNetConnection conn, const void* data, uint32_t len, int flags);

void broadcast_peer_hello() {
    if (!g_net || !g_steam_connected || g_my_steam_id == 0) return;
    std::string disp = g_cfg.player_name.empty() ? g_persona_name : g_cfg.player_name;
    if (disp.size() > 63) disp.resize(63);
    std::string rp_copy;
    {
        std::lock_guard<std::mutex> lk(g_state_mu);
        rp_copy = g_self_rp;
    }
    if (rp_copy.size() > 127) rp_copy.resize(127);
    // Extended backward-compatible format: [0x05][u64 steam_id][u8 nlen][name][u8 rplen][rp]
    std::vector<uint8_t> pkt(10 + disp.size() + 1 + rp_copy.size());
    pkt[0] = kPktPeerHello;
    std::memcpy(pkt.data() + 1, &g_my_steam_id, 8);
    pkt[9] = static_cast<uint8_t>(disp.size());
    if (!disp.empty()) std::memcpy(pkt.data() + 10, disp.data(), disp.size());
    size_t roff = 10 + disp.size();
    pkt[roff] = static_cast<uint8_t>(rp_copy.size());
    if (!rp_copy.empty()) std::memcpy(pkt.data() + roff + 1, rp_copy.data(), rp_copy.size());

    std::vector<HSteamNetConnection> targets;
    {
        std::lock_guard<std::mutex> lk(g_state_mu);
        if (g_role == "joined" && g_host_conn != k_HSteamNetConnection_Invalid) {
            targets.push_back(g_host_conn);
        } else if (g_role == "hosting") {
            for (const auto& kv : g_client_conn_map) {
                if (kv.second != k_HSteamNetConnection_Invalid) targets.push_back(kv.second);
            }
        }
    }
    for (auto c : targets) {
        sdr_send(c, pkt.data(), static_cast<uint32_t>(pkt.size()), k_nSteamNetworkingSend_Reliable);
    }
}

void push_peers_to_server() {
    std::map<uint64_t, std::string> merged;
    uint64_t lid_u64 = 0;
    uint64_t now = static_cast<uint64_t>(std::time(nullptr));
    {
        std::lock_guard<std::mutex> lk(g_state_mu);
        lid_u64 = g_active_lobby_id;
    }
    if (g_mm && g_steam_connected && lid_u64 != 0) {
        CSteamID lid(lid_u64);
        int cnt = g_mm->GetNumLobbyMembers(lid);
        for (int i = 0; i < cnt && i < 64; ++i) {
            CSteamID mid = g_mm->GetLobbyMemberByIndex(lid, i);
            uint64_t m64 = mid.ConvertToUint64();
            if (m64 == 0 || m64 == g_my_steam_id) continue;
            std::string nm;
            const char* custom_nm = g_mm->GetLobbyMemberData(lid, mid, "tfoc_name");
            if (custom_nm && *custom_nm) {
                nm = custom_nm;
            } else if (g_friends) {
                const char* pn = g_friends->GetFriendPersonaName(mid);
                if (pn && *pn) nm = pn;
            }
            if (nm.empty()) nm = "Player_" + std::to_string(m64 % 10000);
            merged[m64] = nm;
        }
    }
    std::vector<PeerInfo> peers;
    {
        std::lock_guard<std::mutex> lk(g_state_mu);
        std::map<uint64_t, std::string> rp_map;
        for (auto it = g_direct_peers.begin(); it != g_direct_peers.end();) {
            if (now > it->second.last_seen + 30) {
                it = g_direct_peers.erase(it);
                continue;
            }
            if (!it->second.name.empty()) {
                merged[it->first] = it->second.name; // Direct SDR hello overrides stale Valve lobby metadata
            }
            if (!it->second.rp.empty()) {
                rp_map[it->first] = it->second.rp;
            }
            ++it;
        }
        peers.reserve(merged.size());
        for (const auto& [sid, nm] : merged) {
            auto rit = rp_map.find(sid);
            peers.push_back({sid, nm, rit != rp_map.end() ? rit->second : std::string()});
        }
        g_peers = peers;
    }
    std::ostringstream os;
    os << "[";
    for (size_t i = 0; i < peers.size(); ++i) {
        if (i > 0) os << ",";
        os << "{\"steam_id\":\"" << peers[i].steam_id
           << "\",\"name\":\"" << tfoc::cfg::json_escape(peers[i].name)
           << "\",\"rp\":\"" << tfoc::cfg::json_escape(peers[i].rp) << "\"}";
    }
    os << "]";
    std::string resp;
    bool ok = tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/sync_peers", os.str(), resp, 500);
    static std::string last_sig;
    std::string sig = (ok ? "OK:" : "FAIL:") + os.str();
    if (sig != last_sig) {
        last_sig = sig;
        log_msg("sync_peers -> " + std::string(ok ? "OK" : "FAIL") + " count=" + std::to_string(peers.size()));
    }
}

void sdr_send(HSteamNetConnection conn, const void* data, uint32_t len, int flags) {
    if (g_net && conn != k_HSteamNetConnection_Invalid) {
        g_net->SendMessageToConnection(conn, data, len, flags, nullptr);
    }
}

void close_all_tcp_tunnels() {
    std::lock_guard<std::mutex> lk(g_tcp_mu);
    for (auto& [id, ent] : g_tcp_tunnels) {
        ent->alive = false;
        if (ent->sock != INVALID_SOCKET) {
            closesocket(ent->sock);
            ent->sock = INVALID_SOCKET;
        }
    }
    g_tcp_tunnels.clear();
}

void spawn_tcp_reader(TcpTunnelEntry* ent) {
    std::thread([ent]() {
        uint8_t buf[8192];
        buf[0] = kPktTcpData;
        std::memcpy(buf + 1, &ent->conn_id, 4);
        std::string close_reason = "EOF";
        int close_wsa = 0;
        while (g_running && ent->alive) {
            int n = recv(ent->sock, reinterpret_cast<char*>(buf + 5), sizeof(buf) - 5, 0);
            if (n == 0) { close_reason = "EOF"; break; }
            if (n < 0) { close_wsa = WSAGetLastError(); close_reason = "WSA=" + std::to_string(close_wsa); break; }
            ent->bytes_up += static_cast<uint64_t>(n);
            g_tcp_tx_bytes += static_cast<uint64_t>(n);
            sdr_send(ent->peer_conn, buf, static_cast<uint32_t>(5 + n), k_nSteamNetworkingSend_Reliable);
        }
        log_msg("TCP tunnel closed cid=" + std::to_string(ent->conn_id) +
                " port=" + std::to_string(ent->dst_port) +
                " up=" + std::to_string(ent->bytes_up.load()) +
                "B down=" + std::to_string(ent->bytes_down.load()) +
                "B reason=" + close_reason);
        uint8_t close_pkt[5];
        close_pkt[0] = kPktTcpClose;
        std::memcpy(close_pkt + 1, &ent->conn_id, 4);
        sdr_send(ent->peer_conn, close_pkt, 5, k_nSteamNetworkingSend_Reliable);
        {
            std::lock_guard<std::mutex> lk(g_tcp_mu);
            if (g_tcp_tunnels.count(ent->conn_id)) g_tcp_tunnels.erase(ent->conn_id);
        }
        if (ent->sock != INVALID_SOCKET) closesocket(ent->sock);
        delete ent;
    }).detach();
}

std::atomic<uint64_t> g_udp_tx{0};
std::atomic<uint64_t> g_udp_rx{0};

void handle_sdr_message(HSteamNetConnection from, const uint8_t* data, size_t len) {
    if (len < 1) return;
    uint8_t kind = data[0];
    if (kind == kPktUdp && len >= 5) {
        uint16_t dst_port = 0, src_port = 0;
        std::memcpy(&dst_port, data + 1, 2);
        std::memcpy(&src_port, data + 3, 2);
        uint64_t rc = ++g_udp_rx;
        uint8_t b0_val = (len > 5) ? data[5] : 0;
        bool is_dtls_hs = (len > 5 && len - 5 <= 128 && b0_val >= 0x01 && b0_val <= 0x04);
        bool log_dtls = is_dtls_hs && (++g_dtls_rx_logged <= 40);
        if (rc <= 15 || log_dtls || (rc % 200) == 0) {
            char b0[8]{};
            if (len > 5) std::snprintf(b0, sizeof(b0), "0x%02X", b0_val);
            else std::strcpy(b0, "none");
            log_msg("SDR UDP RX #" + std::to_string(rc) + " bytes=" + std::to_string(len - 5) +
                    " b0=" + std::string(b0) +
                    " dst_port=" + std::to_string(dst_port == 0 ? 7777 : dst_port) +
                    (is_dtls_hs ? " [DTLS]" : ""));
        }
        std::lock_guard<std::mutex> lk(g_udp_send_mu);
        if (g_udp_local_sock != INVALID_SOCKET) {
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            dst.sin_port = htons(dst_port == 0 ? 7777 : dst_port);
            int sn = sendto(g_udp_local_sock, reinterpret_cast<const char*>(data + 5), static_cast<int>(len - 5), 0,
                            reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
            if (sn == SOCKET_ERROR) {
                uint64_t ec = ++g_udp_send_errs;
                if (ec <= 10 || (ec % 100) == 0) {
                    log_msg("WARN UDP local sendto failed wsa=" + std::to_string(WSAGetLastError()));
                }
            }
        }
    } else if (kind == kPktTcpOpen && len >= 7) {
        // Host side: connect to local tfoc_server.exe (3074 or 3075)
        uint32_t cid = 0;
        uint16_t dst_port = 0;
        std::memcpy(&cid, data + 1, 4);
        std::memcpy(&dst_port, data + 5, 2);
        if (dst_port != g_cfg.auth_port && dst_port != g_cfg.lobby_port) return;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in target{};
        target.sin_family = AF_INET;
        target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        target.sin_port = htons(dst_port);
        if (s != INVALID_SOCKET && connect(s, reinterpret_cast<sockaddr*>(&target), sizeof(target)) == 0) {
            auto* ent = new TcpTunnelEntry();
            ent->sock = s;
            ent->peer_conn = from;
            ent->conn_id = cid;
            ent->dst_port = dst_port;
            {
                std::lock_guard<std::mutex> lk(g_tcp_mu);
                g_tcp_tunnels[cid] = ent;
            }
            log_msg("TCP tunnel opened (host) cid=" + std::to_string(cid) + " port=" + std::to_string(dst_port));
            spawn_tcp_reader(ent);
        } else {
            int wsa = WSAGetLastError();
            log_msg("WARN TCP tunnel connect failed cid=" + std::to_string(cid) + " port=" + std::to_string(dst_port) + " wsa=" + std::to_string(wsa));
            if (s != INVALID_SOCKET) closesocket(s);
            uint8_t close_pkt[5];
            close_pkt[0] = kPktTcpClose;
            std::memcpy(close_pkt + 1, &cid, 4);
            sdr_send(from, close_pkt, 5, k_nSteamNetworkingSend_Reliable);
        }
    } else if (kind == kPktTcpData && len >= 5) {
        uint32_t cid = 0;
        std::memcpy(&cid, data + 1, 4);
        std::lock_guard<std::mutex> lk(g_tcp_mu);
        auto it = g_tcp_tunnels.find(cid);
        if (it != g_tcp_tunnels.end() && it->second->sock != INVALID_SOCKET) {
            int sn = send(it->second->sock, reinterpret_cast<const char*>(data + 5), static_cast<int>(len - 5), 0);
            if (sn > 0) {
                it->second->bytes_down += static_cast<uint64_t>(sn);
                g_tcp_rx_bytes += static_cast<uint64_t>(sn);
            }
        }
    } else if (kind == kPktTcpClose && len >= 5) {
        uint32_t cid = 0;
        std::memcpy(&cid, data + 1, 4);
        std::lock_guard<std::mutex> lk(g_tcp_mu);
        auto it = g_tcp_tunnels.find(cid);
        if (it != g_tcp_tunnels.end()) {
            it->second->alive = false;
            if (it->second->sock != INVALID_SOCKET) {
                closesocket(it->second->sock);
                it->second->sock = INVALID_SOCKET;
            }
        }
    } else if (kind == kPktPeerHello && len >= 10) {
        uint64_t sid = 0;
        std::memcpy(&sid, data + 1, 8);
        uint8_t nlen = data[9];
        if (nlen > 63 || 10 + nlen > len) return;
        std::string nm(reinterpret_cast<const char*>(data + 10), nlen);
        std::string rp;
        size_t roff = 10 + nlen;
        if (roff < len) {
            uint8_t rlen = data[roff];
            if (rlen <= 127 && roff + 1 + rlen <= len) {
                rp.assign(reinterpret_cast<const char*>(data + roff + 1), rlen);
            }
        }
        if (sid == 0 || sid == g_my_steam_id || nm.empty()) return;
        bool is_new_or_changed = false;
        bool is_rp_changed = false;
        uint64_t now = static_cast<uint64_t>(std::time(nullptr));
        {
            std::lock_guard<std::mutex> lk(g_state_mu);
            auto it = g_direct_peers.find(sid);
            if (it == g_direct_peers.end() || it->second.name != nm) {
                is_new_or_changed = true;
            } else if (it->second.rp != rp) {
                is_rp_changed = true;
            }
            g_direct_peers[sid] = {nm, rp, now};
            g_conn_to_steam_id[from] = sid;
        }
        if (is_new_or_changed) {
            log_msg("Direct SDR PeerHello: " + nm + " (" + std::to_string(sid) + ")" + (rp.empty() ? "" : (" rp='" + rp + "'")));
            broadcast_peer_hello();
        } else if (is_rp_changed) {
            log_msg("Direct SDR RichPresence update: " + nm + " rp='" + rp + "'");
        }
        push_peers_to_server();
    } else if (kind == kPktInvite && len >= 26) {
        uint64_t target_sid = 0, from_sid = 0, sess_id = 0;
        std::memcpy(&target_sid, data + 1, 8);
        std::memcpy(&from_sid, data + 9, 8);
        std::memcpy(&sess_id, data + 17, 8);
        uint8_t nlen = data[25];
        if (nlen > 63 || 26 + nlen > len) return;
        std::string from_name(reinterpret_cast<const char*>(data + 26), nlen);
        if (target_sid == g_my_steam_id || target_sid == 0) {
            std::ostringstream js;
            js << "{\"from_steam_id\":\"" << from_sid
               << "\",\"from_name\":\"" << tfoc::cfg::json_escape(from_name)
               << "\",\"session_id\":\"" << sess_id << "\"}";
            std::string resp;
            tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/receive_invite", js.str(), resp, 500);
            log_msg("SDR Invite received from " + from_name + "(" + std::to_string(from_sid) + ") sid=" + std::to_string(sess_id));
        } else {
            HSteamNetConnection dst = k_HSteamNetConnection_Invalid;
            {
                std::lock_guard<std::mutex> lk(g_state_mu);
                auto it = g_client_conn_map.find(target_sid);
                if (it != g_client_conn_map.end()) dst = it->second;
            }
            if (dst != k_HSteamNetConnection_Invalid && dst != from) {
                sdr_send(dst, data, len, k_nSteamNetworkingSend_Reliable);
                log_msg("SDR Invite relayed from " + from_name + " -> peer " + std::to_string(target_sid));
            }
        }
    }
}

void start_host_lobby(const std::string& name, int max_players, const std::string& mode) {
    if (!g_mm || !g_steam_connected) return;
    if (g_create_in_flight || g_call_create != k_uAPICallInvalid) {
        log_msg("CreateLobby already in flight; ignoring duplicate host request");
        return;
    }
    g_initial_auto_done = true;
    g_manual_leave = false;
    g_failover_pending = false;
    g_failover_scan = false;
    if (g_active_lobby_id != 0) {
        g_mm->LeaveLobby(CSteamID(g_active_lobby_id));
        g_active_lobby_id = 0;
    }
    if (g_host_conn != k_HSteamNetConnection_Invalid) {
        g_net->CloseConnection(g_host_conn, 0, "hosting", false);
        g_host_conn = k_HSteamNetConnection_Invalid;
    }
    close_all_tcp_tunnels();
    {
        std::string rreset;
        tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/upstream/reset", "{}", rreset, 400);
    }
    g_pending_host_name = name.empty() ? g_cfg.room_name : name;
    g_pending_host_max = (max_players >= 2 && max_players <= 12) ? max_players : g_cfg.max_players;
    g_pending_host_mode = mode.empty() ? "MP" : mode;
    g_role = "hosting";
    g_live_ping_ms = 0;
    g_live_quality_pct = 100;
    g_error_code.clear();
    g_error_detail.clear();
    g_create_in_flight = true;
    g_call_create = g_mm->CreateLobby(k_ELobbyTypePublic, g_pending_host_max);
    log_msg("Creating Spacewar lobby: " + g_pending_host_name + " (max=" + std::to_string(g_pending_host_max) + ")");
}

void start_join_lobby(uint64_t lobby_id) {
    if (!g_mm || !g_steam_connected || lobby_id == 0) return;
    {
        std::lock_guard<std::mutex> lk(g_state_mu);
        if (g_active_lobby_id == lobby_id && g_role == "joined" && g_host_conn != k_HSteamNetConnection_Invalid) {
            log_msg("Already connected to lobby " + std::to_string(lobby_id) + "; ignoring duplicate join");
            return;
        }
    }
    if (g_join_in_flight || g_call_join != k_uAPICallInvalid) {
        log_msg("JoinLobby already in flight; ignoring duplicate join request");
        return;
    }
    g_initial_auto_done = true;
    g_manual_leave = false;
    g_failover_pending = false;
    g_failover_scan = false;
    if (g_active_lobby_id != 0 && g_active_lobby_id != lobby_id) {
        g_mm->LeaveLobby(CSteamID(g_active_lobby_id));
        g_active_lobby_id = 0;
    }
    if (g_host_conn != k_HSteamNetConnection_Invalid) {
        g_net->CloseConnection(g_host_conn, 0, "rejoining", false);
        g_host_conn = k_HSteamNetConnection_Invalid;
    }
    close_all_tcp_tunnels();
    {
        std::string rreset;
        tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/upstream/reset", "{}", rreset, 400);
    }
    g_role = "joining";
    g_error_code.clear();
    g_error_detail.clear();
    g_join_in_flight = true;
    g_call_join = g_mm->JoinLobby(CSteamID(lobby_id));
    log_msg("Joining Spacewar lobby " + std::to_string(lobby_id));
}

void leave_active_lobby() {
    g_failover_pending = false;
    g_failover_scan = false;
    if (g_mm && g_active_lobby_id != 0) {
        g_mm->LeaveLobby(CSteamID(g_active_lobby_id));
    }
    if (g_net && g_host_conn != k_HSteamNetConnection_Invalid) {
        g_net->CloseConnection(g_host_conn, 0, "left", false);
        g_host_conn = k_HSteamNetConnection_Invalid;
    }
    close_all_tcp_tunnels();
    {
        std::lock_guard<std::mutex> lk(g_state_mu);
        g_active_lobby_id = 0;
        g_active_room_name.clear();
        g_host_steam_id = 0;
        g_direct_peers.clear();
        g_conn_to_steam_id.clear();
        g_role = "idle";
        g_live_ping_ms = -1;
        g_live_quality_pct = -1;
    }
    std::string resp;
    tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/rooms/leave", "{}", resp, 600);
    tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/upstream/reset", "{}", resp, 400);
    push_peers_to_server();
    log_msg("Left active lobby");
}

void request_lobby_list() {
    if (!g_mm || !g_steam_connected) return;
    if (g_call_list != k_uAPICallInvalid) return;
    g_mm->AddRequestLobbyListStringFilter("tfoc_fix", "1", k_ELobbyComparisonEqual);
    g_mm->AddRequestLobbyListDistanceFilter(k_ELobbyDistanceFilterWorldwide);
    g_mm->AddRequestLobbyListResultCountFilter(50);
    g_call_list = g_mm->RequestLobbyList();
}

void run_tcp_forward_listener(int local_port, uint16_t remote_port) {
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) return;
    int opt = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(local_port));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(ls, 16) != 0) {
        closesocket(ls);
        return;
    }
    while (g_running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ls, &fds);
        timeval tv{0, 250000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET cs = accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) continue;
        if (g_host_conn == k_HSteamNetConnection_Invalid) {
            // Not joined to a remote SDR host: fallback to local tfoc_server.exe directly
            SOCKET ls2 = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            sockaddr_in tgt{};
            tgt.sin_family = AF_INET;
            tgt.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            tgt.sin_port = htons(remote_port);
            if (ls2 != INVALID_SOCKET && connect(ls2, reinterpret_cast<sockaddr*>(&tgt), sizeof(tgt)) == 0) {
                std::thread([cs, ls2]() {
                    char buf[4096];
                    while (true) {
                        int n = recv(cs, buf, sizeof(buf), 0);
                        if (n <= 0) break;
                        if (send(ls2, buf, n, 0) <= 0) break;
                    }
                    shutdown(ls2, SD_SEND);
                }).detach();
                std::thread([cs, ls2]() {
                    char buf[4096];
                    while (true) {
                        int n = recv(ls2, buf, sizeof(buf), 0);
                        if (n <= 0) break;
                        if (send(cs, buf, n, 0) <= 0) break;
                    }
                    closesocket(cs);
                    closesocket(ls2);
                }).detach();
            } else {
                if (ls2 != INVALID_SOCKET) closesocket(ls2);
                closesocket(cs);
            }
            continue;
        }
        uint32_t cid = g_next_tunnel_id++;
        auto* ent = new TcpTunnelEntry();
        ent->sock = cs;
        ent->peer_conn = g_host_conn;
        ent->conn_id = cid;
        ent->dst_port = remote_port;
        {
            std::lock_guard<std::mutex> lk(g_tcp_mu);
            g_tcp_tunnels[cid] = ent;
        }
        log_msg("TCP tunnel opened (client) cid=" + std::to_string(cid) + " port=" + std::to_string(remote_port));
        uint8_t open_pkt[7];
        open_pkt[0] = kPktTcpOpen;
        std::memcpy(open_pkt + 1, &cid, 4);
        std::memcpy(open_pkt + 5, &remote_port, 2);
        sdr_send(g_host_conn, open_pkt, 7, k_nSteamNetworkingSend_Reliable);
        spawn_tcp_reader(ent);
    }
    closesocket(ls);
}

void run_udp_relay_listener(uint16_t base_port) {
    g_udp_local_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_udp_local_sock == INVALID_SOCKET) return;
    int opt = 1;
    setsockopt(g_udp_local_sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(base_port);
    if (bind(g_udp_local_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        log_msg("UDP relay bind failed on 127.0.0.1:" + std::to_string(base_port));
        return;
    }
    log_msg("UDP relay tunnel listening on 127.0.0.1:" + std::to_string(base_port));
    uint8_t buf[2048];
    while (g_running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(g_udp_local_sock, &fds);
        timeval tv{0, 200000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        sockaddr_in from{};
        int flen = sizeof(from);
        int n = recvfrom(g_udp_local_sock, reinterpret_cast<char*>(buf + 5), sizeof(buf) - 5, 0,
                         reinterpret_cast<sockaddr*>(&from), &flen);
        if (n <= 0) continue;
        uint16_t src_p = ntohs(from.sin_port);
        uint16_t dst_p = 7777;
        buf[0] = kPktUdp;
        std::memcpy(buf + 1, &dst_p, 2);
        std::memcpy(buf + 3, &src_p, 2);
        if (g_role == "joined" && g_host_conn != k_HSteamNetConnection_Invalid) {
            uint64_t tc = ++g_udp_tx;
            uint8_t b0_val = static_cast<uint8_t>(buf[5]);
            bool is_dtls_hs = (n <= 128 && b0_val >= 0x01 && b0_val <= 0x04);
            bool log_dtls = is_dtls_hs && (++g_dtls_tx_logged <= 40);
            if (tc <= 15 || log_dtls || (tc % 200) == 0) {
                char b0[8]{};
                std::snprintf(b0, sizeof(b0), "0x%02X", b0_val);
                log_msg("SDR UDP TX #" + std::to_string(tc) + " -> host bytes=" + std::to_string(n) +
                        " b0=" + std::string(b0) +
                        " src_port=" + std::to_string(src_p) +
                        (is_dtls_hs ? " [DTLS]" : ""));
            }
            sdr_send(g_host_conn, buf, static_cast<uint32_t>(5 + n), k_nSteamNetworkingSend_UnreliableNoDelay);
        } else if (g_role == "hosting") {
            std::lock_guard<std::mutex> lk(g_state_mu);
            for (const auto& kv : g_client_conn_map) {
                uint64_t tc = ++g_udp_tx;
                uint8_t b0_val = static_cast<uint8_t>(buf[5]);
                bool is_dtls_hs = (n <= 128 && b0_val >= 0x01 && b0_val <= 0x04);
                bool log_dtls = is_dtls_hs && (++g_dtls_tx_logged <= 40);
                if (tc <= 15 || log_dtls || (tc % 200) == 0) {
                    char b0[8]{};
                    std::snprintf(b0, sizeof(b0), "0x%02X", b0_val);
                    log_msg("SDR UDP TX #" + std::to_string(tc) + " -> peer bytes=" + std::to_string(n) +
                            " b0=" + std::string(b0) +
                            " src_port=" + std::to_string(src_p) +
                            (is_dtls_hs ? " [DTLS]" : ""));
                }
                sdr_send(kv.second, buf, static_cast<uint32_t>(5 + n), k_nSteamNetworkingSend_UnreliableNoDelay);
            }
        }
    }
}

bool init_steam() {
    SetEnvironmentVariableW(L"SteamAppId", std::to_wstring(g_cfg.steam_app_id).c_str());
    SetEnvironmentVariableW(L"SteamGameId", std::to_wstring(g_cfg.steam_app_id).c_str());

    std::string dll_path = read_reg_str(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"SteamClientDll64");
    if (dll_path.empty()) {
        log_msg("Steam client is not running (SteamClientDll64 registry value missing).");
        g_sdr_status = "SteamNotRunning";
        return false;
    }
    std::wstring wpath = tfoc::cfg::utf8_to_wide(dll_path);
    g_sc_mod = LoadLibraryExW(wpath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!g_sc_mod) {
        DWORD le = GetLastError();
        log_msg("Failed to load " + dll_path + " (err=" + std::to_string(le) + ")");
        g_sdr_status = "LoadFailed";
        return false;
    }
    auto create_iface = reinterpret_cast<FnCreateInterface>(GetProcAddress(g_sc_mod, "CreateInterface"));
    g_get_cb = reinterpret_cast<FnBGetCallback>(GetProcAddress(g_sc_mod, "Steam_BGetCallback"));
    g_free_cb = reinterpret_cast<FnFreeLastCallback>(GetProcAddress(g_sc_mod, "Steam_FreeLastCallback"));
    if (!create_iface || !g_get_cb || !g_free_cb) {
        log_msg("Missing required exports in steamclient64.dll");
        g_sdr_status = "ExportMissing";
        return false;
    }
    int rc = 0;
    g_client = static_cast<ISteamClient*>(create_iface(STEAMCLIENT_INTERFACE_VERSION, &rc));
    if (!g_client) {
        log_msg("CreateInterface(SteamClient023) failed");
        g_sdr_status = "ClientFailed";
        return false;
    }
    g_pipe = g_client->CreateSteamPipe();
    if (!g_pipe) {
        log_msg("CreateSteamPipe failed");
        return false;
    }
    g_user = g_client->ConnectToGlobalUser(g_pipe);
    if (!g_user) {
        log_msg("ConnectToGlobalUser failed (make sure Steam is logged in)");
        g_sdr_status = "NotLoggedIn";
        return false;
    }
    g_steam_user = g_client->GetISteamUser(g_user, g_pipe, STEAMUSER_INTERFACE_VERSION);
    g_friends = g_client->GetISteamFriends(g_user, g_pipe, STEAMFRIENDS_INTERFACE_VERSION);
    g_utils = g_client->GetISteamUtils(g_pipe, STEAMUTILS_INTERFACE_VERSION);
    g_mm = g_client->GetISteamMatchmaking(g_user, g_pipe, STEAMMATCHMAKING_INTERFACE_VERSION);
    g_net = static_cast<ISteamNetworkingSockets*>(g_client->GetISteamGenericInterface(g_user, g_pipe, STEAMNETWORKINGSOCKETS_INTERFACE_VERSION));
    g_net_utils = static_cast<ISteamNetworkingUtils*>(g_client->GetISteamGenericInterface(g_user, g_pipe, STEAMNETWORKINGUTILS_INTERFACE_VERSION));

    if (!g_steam_user || !g_friends || !g_utils || !g_mm || !g_net || !g_net_utils) {
        log_msg("One or more Steamworks interfaces returned NULL");
        g_sdr_status = "InterfaceMissing";
        return false;
    }

    g_my_steam_id = g_steam_user->GetSteamID().ConvertToUint64();
    const char* pn = g_friends->GetPersonaName();
    g_persona_name = pn ? pn : "SteamPlayer";
    g_steam_connected = true;

    // Call CheckPingDataUpToDate directly (avoids SteamInternal_ContextInit global wrapper)
    g_net_utils->CheckPingDataUpToDate(1e10f);
    g_poll_group = g_net->CreatePollGroup();
    g_listen_sock = g_net->CreateListenSocketP2P(0, 0, nullptr);
    g_sdr_status = "InitializingRelay";
    log_msg("Steam connected! AppID=" + std::to_string(g_cfg.steam_app_id) +
            " User=" + g_persona_name + " SteamID=" + std::to_string(g_my_steam_id));
    return true;
}

void process_callback(int cb_id, const uint8_t* data, int len) {
    if (cb_id == SteamAPICallCompleted_t::k_iCallback && len >= static_cast<int>(sizeof(SteamAPICallCompleted_t))) {
        const auto* done = reinterpret_cast<const SteamAPICallCompleted_t*>(data);
        bool failed = false;
        if (done->m_hAsyncCall == g_call_list) {
            LobbyMatchList_t res{};
            if (g_utils->GetAPICallResult(done->m_hAsyncCall, &res, sizeof(res), LobbyMatchList_t::k_iCallback, &failed) && !failed) {
                std::vector<LobbyInfo> found;
                std::vector<LobbyInfo> others;
                uint64_t active_lid = 0;
                {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    active_lid = g_active_lobby_id;
                }
                for (uint32 i = 0; i < res.m_nLobbiesMatching; ++i) {
                    CSteamID lid = g_mm->GetLobbyByIndex(static_cast<int>(i));
                    LobbyInfo li;
                    li.lobby_id = lid.ConvertToUint64();
                    li.host_name = g_mm->GetLobbyData(lid, "host_name");
                    if (li.host_name.empty()) li.host_name = g_mm->GetLobbyData(lid, "room_name");
                    if (li.host_name.empty()) li.host_name = "Player";
                    li.name = li.host_name; // Room title strictly equals host player name
                    li.mode = g_mm->GetLobbyData(lid, "mode");
                    if (li.mode.empty()) li.mode = "MP";
                    const char* hid = g_mm->GetLobbyData(lid, "host_steam_id");
                    uint64_t owner = g_mm->GetLobbyOwner(lid).ConvertToUint64();
                    try {
                        li.host_steam_id = (hid && *hid) ? std::stoull(hid) : owner;
                    } catch (...) {
                        li.host_steam_id = owner;
                    }
                    li.players = g_mm->GetNumLobbyMembers(lid);
                    li.max_players = g_mm->GetLobbyMemberLimit(lid);
                    // Exclude stale ghost lobbies owned by our own SteamID from previous sessions
                    bool is_self = (li.host_steam_id == g_my_steam_id || owner == g_my_steam_id);
                    if (is_self && li.lobby_id != active_lid) continue;
                    if (GetTickCount64() < g_dead_lobby_until_ms && li.lobby_id == g_dead_lobby_id) continue;
                    found.push_back(li);
                    if (!is_self) others.push_back(li);
                }
                if (g_sdr_status == "InitializingRelay") {
                    g_sdr_status = "Ready";
                }
                {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    if (active_lid != 0 && g_role == "hosting") {
                        bool have_active = false;
                        for (const auto& r : found) if (r.lobby_id == active_lid) have_active = true;
                        if (!have_active) {
                            std::string disp_me = g_cfg.player_name.empty() ? g_persona_name : g_cfg.player_name;
                            found.insert(found.begin(), {active_lid, g_my_steam_id,
                                disp_me, disp_me, g_pending_host_mode.empty() ? "MP" : g_pending_host_mode,
                                1, g_pending_host_max > 0 ? g_pending_host_max : g_cfg.max_players});
                        }
                    }
                    g_rooms = found;
                }
                log_msg("Lobby scan complete: found " + std::to_string(found.size()) +
                        " room(s) (" + std::to_string(others.size()) + " from other players)");
                push_rooms_to_server();

                if (g_failover_scan && g_role == "idle" && !g_create_in_flight && !g_join_in_flight && active_lid == 0) {
                    g_failover_scan = false;
                    if (!others.empty()) {
                        log_msg("Failover: switching to surviving room " + std::to_string(others[0].lobby_id));
                        start_join_lobby(others[0].lobby_id);
                    } else {
                        log_msg("Failover: no surviving rooms found; auto-creating own server");
                        start_host_lobby(g_cfg.room_name, g_cfg.max_players, "MP");
                    }
                } else if (g_allow_auto_join && !g_initial_auto_done && g_role == "idle" &&
                    !g_create_in_flight && !g_join_in_flight && active_lid == 0) {
                    if (!others.empty()) {
                        start_join_lobby(others[0].lobby_id);
                    } else {
                        start_host_lobby(g_cfg.room_name, g_cfg.max_players, "MP");
                    }
                }
            }
            g_call_list = k_uAPICallInvalid;
        } else if (done->m_hAsyncCall == g_call_create) {
            g_create_in_flight = false;
            LobbyCreated_t res{};
            if (g_utils->GetAPICallResult(done->m_hAsyncCall, &res, sizeof(res), LobbyCreated_t::k_iCallback, &failed) && !failed && res.m_eResult == k_EResultOK) {
                CSteamID lid(res.m_ulSteamIDLobby);
                std::string disp_host = g_cfg.player_name.empty() ? g_persona_name : g_cfg.player_name;
                g_mm->SetLobbyData(lid, "tfoc_fix", "1");
                g_mm->SetLobbyData(lid, "tfoc_ver", "1.0");
                g_mm->SetLobbyData(lid, "room_name", disp_host.c_str());
                g_mm->SetLobbyData(lid, "host_name", disp_host.c_str());
                g_mm->SetLobbyData(lid, "mode", g_pending_host_mode.c_str());
                g_mm->SetLobbyData(lid, "host_steam_id", std::to_string(g_my_steam_id).c_str());
                g_mm->SetLobbyMemberData(lid, "tfoc_name", disp_host.c_str());
                {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    g_active_lobby_id = res.m_ulSteamIDLobby;
                    g_active_room_name = disp_host;
                    g_host_steam_id = g_my_steam_id;
                    g_role = "hosting";
                    bool exists = false;
                    for (const auto& r : g_rooms) if (r.lobby_id == g_active_lobby_id) exists = true;
                    if (!exists) {
                        g_rooms.push_back({g_active_lobby_id, g_my_steam_id, disp_host, disp_host, g_pending_host_mode, 1, g_pending_host_max});
                    }
                }
                std::ostringstream js;
                js << "{\"room_id\":\"steam-" << res.m_ulSteamIDLobby
                   << "\",\"source\":\"steam_relay\",\"name\":\"" << tfoc::cfg::json_escape(disp_host)
                   << "\",\"host_name\":\"" << tfoc::cfg::json_escape(disp_host)
                   << "\",\"host_ip\":\"" << tfoc::cfg::json_escape(g_cfg.virtual_host_ip)
                   << "\",\"mode\":\"" << tfoc::cfg::json_escape(g_pending_host_mode)
                   << "\",\"max_players\":" << g_pending_host_max << "}";
                std::string resp;
                tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/rooms/create", js.str(), resp, 800);
                push_peers_to_server();
                log_msg("Hosted Spacewar lobby ID=" + std::to_string(res.m_ulSteamIDLobby));
            } else {
                g_role = "idle";
                g_error_code = "CreateFailed";
                g_error_detail = "CreateLobby failed";
                log_msg("CreateLobby failed");
            }
            g_call_create = k_uAPICallInvalid;
        } else if (done->m_hAsyncCall == g_call_join) {
            g_join_in_flight = false;
            LobbyEnter_t res{};
            if (g_utils->GetAPICallResult(done->m_hAsyncCall, &res, sizeof(res), LobbyEnter_t::k_iCallback, &failed) && !failed && res.m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess) {
                CSteamID lid(res.m_ulSteamIDLobby);
                uint64_t owner = g_mm->GetLobbyOwner(lid).ConvertToUint64();
                std::string rname = g_mm->GetLobbyData(lid, "host_name");
                if (rname.empty()) rname = g_mm->GetLobbyData(lid, "room_name");
                if (rname.empty()) rname = "Player";
                std::string disp_me = g_cfg.player_name.empty() ? g_persona_name : g_cfg.player_name;
                g_mm->SetLobbyMemberData(lid, "tfoc_name", disp_me.c_str());
                {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    g_active_lobby_id = res.m_ulSteamIDLobby;
                    g_active_room_name = rname;
                    g_host_steam_id = owner;
                }
                if (owner != g_my_steam_id) {
                    SteamNetworkingIdentity host_id{};
                    host_id.SetSteamID64(owner);
                    g_host_conn = g_net->ConnectP2P(host_id, 0, 0, nullptr);
                    g_net->SetConnectionPollGroup(g_host_conn, g_poll_group);
                    g_role = "joined";
                    log_msg("Joined lobby " + std::to_string(res.m_ulSteamIDLobby) + ", SDR ConnectP2P -> host " + std::to_string(owner));
                    broadcast_peer_hello();
                } else {
                    g_role = "hosting";
                }
                push_peers_to_server();
            } else {
                g_role = "idle";
                g_error_code = "JoinFailed";
                g_error_detail = "JoinLobby failed";
                log_msg("JoinLobby failed");
                if (g_allow_auto_join && g_active_lobby_id == 0 && !g_create_in_flight) {
                    log_msg("Falling back to hosting our own Spacewar room");
                    start_host_lobby(g_cfg.room_name, g_cfg.max_players, "MP");
                }
            }
            g_call_join = k_uAPICallInvalid;
        }
    } else if (cb_id == LobbyChatUpdate_t::k_iCallback) {
        push_peers_to_server();
    } else if (cb_id == GameLobbyJoinRequested_t::k_iCallback && len >= static_cast<int>(sizeof(GameLobbyJoinRequested_t))) {
        const auto* req = reinterpret_cast<const GameLobbyJoinRequested_t*>(data);
        uint64_t lid = req->m_steamIDLobby.ConvertToUint64();
        uint64_t fid = req->m_steamIDFriend.ConvertToUint64();
        log_msg("Steam Overlay invite accepted (GameLobbyJoinRequested_t): lobby=" + std::to_string(lid) + " friend=" + std::to_string(fid));
        if (lid != 0 && lid != g_active_lobby_id) {
            start_join_lobby(lid);
        }
        std::ostringstream js;
        js << "{\"from_steam_id\":\"" << fid << "\",\"lobby_id\":\"" << lid << "\"}";
        std::string resp;
        tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/steam_overlay_accept", js.str(), resp, 500);
    } else if (cb_id == SteamNetConnectionStatusChangedCallback_t::k_iCallback && len >= static_cast<int>(sizeof(SteamNetConnectionStatusChangedCallback_t))) {
        const auto* st = reinterpret_cast<const SteamNetConnectionStatusChangedCallback_t*>(data);
        auto state = st->m_info.m_eState;
        uint64_t peer_sid = st->m_info.m_identityRemote.GetSteamID64();
        if (state == k_ESteamNetworkingConnectionState_Connecting && st->m_info.m_hListenSocket == g_listen_sock) {
            HSteamNetConnection old_conn = k_HSteamNetConnection_Invalid;
            {
                std::lock_guard<std::mutex> lk(g_state_mu);
                if (peer_sid != 0) {
                    auto it = g_client_conn_map.find(peer_sid);
                    if (it != g_client_conn_map.end() && it->second != st->m_hConn) {
                        old_conn = it->second;
                    }
                    g_client_conn_map[peer_sid] = st->m_hConn;
                } else {
                    g_client_conn_map[static_cast<uint64_t>(st->m_hConn)] = st->m_hConn;
                }
            }
            if (old_conn != k_HSteamNetConnection_Invalid) {
                g_net->CloseConnection(old_conn, 0, "replaced_by_reconnect", false);
                log_msg("Closed stale duplicate SDR conn=" + std::to_string(old_conn) + " for peer " + std::to_string(peer_sid));
            }
            g_net->AcceptConnection(st->m_hConn);
            g_net->SetConnectionPollGroup(st->m_hConn, g_poll_group);
            if (peer_sid != 0) {
                std::lock_guard<std::mutex> lk(g_state_mu);
                g_conn_to_steam_id[st->m_hConn] = peer_sid;
            }
            log_msg("Accepted incoming SDR peer conn=" + std::to_string(st->m_hConn) + " steam_id=" + std::to_string(peer_sid));
            broadcast_peer_hello();
            push_peers_to_server();
        } else if (state == k_ESteamNetworkingConnectionState_Connected) {
            log_msg("SDR connection active conn=" + std::to_string(st->m_hConn) + " steam_id=" + std::to_string(peer_sid));
            broadcast_peer_hello();
            push_peers_to_server();
        } else if (state == k_ESteamNetworkingConnectionState_ClosedByPeer || state == k_ESteamNetworkingConnectionState_ProblemDetectedLocally) {
            std::string reason = "reason=" + std::to_string(st->m_info.m_eEndReason) + " msg=" + std::string(st->m_info.m_szEndDebug);
            g_net->CloseConnection(st->m_hConn, 0, nullptr, false);
            {
                bool host_dropped = false;
                uint64_t dead_lid = 0;
                {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    if (st->m_hConn == g_host_conn) {
                        host_dropped = true;
                        dead_lid = g_active_lobby_id;
                        g_host_conn = k_HSteamNetConnection_Invalid;
                        g_active_lobby_id = 0;
                        g_active_room_name.clear();
                        g_host_steam_id = 0;
                        g_role = "idle";
                        g_live_ping_ms = -1;
                        g_live_quality_pct = -1;
                        g_direct_peers.clear();
                        g_conn_to_steam_id.clear();
                        if (!g_manual_leave) {
                            g_error_code = "HostLost";
                            g_error_detail = "Host disconnected (" + reason + "); switching server";
                        }
                        log_msg("Disconnected from SDR host (" + reason + ")");
                    } else {
                        log_msg("Peer disconnected conn=" + std::to_string(st->m_hConn) + " (" + reason + ")");
                    }
                    auto cit = g_conn_to_steam_id.find(st->m_hConn);
                    if (cit != g_conn_to_steam_id.end()) {
                        g_direct_peers.erase(cit->second);
                        g_conn_to_steam_id.erase(cit);
                    }
                    for (auto it = g_client_conn_map.begin(); it != g_client_conn_map.end();) {
                        if (it->second == st->m_hConn) it = g_client_conn_map.erase(it);
                        else ++it;
                    }
                }
                if (host_dropped) {
                    if (g_mm && dead_lid != 0) g_mm->LeaveLobby(CSteamID(dead_lid));
                    close_all_tcp_tunnels();
                    std::string resp;
                    tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/rooms/leave", "{}", resp, 400);
                    tfoc::cfg::http_local_request(g_cfg.server_api_port, "POST", "/upstream/reset", "{}", resp, 400);
                    if (!g_manual_leave) {
                        g_dead_lobby_id = dead_lid;
                        g_dead_lobby_until_ms = GetTickCount64() + 30000ULL;
                        g_failover_pending = true;
                        g_failover_at_ms = GetTickCount64() + 1500ULL;
                        log_msg("Scheduled automatic server failover in 1500ms (ignoring dead lobby " + std::to_string(dead_lid) + ")");
                    }
                }
            }
            push_peers_to_server();
        }
    }
}

struct PendingCmd {
    enum Type { Refresh, Host, Join, Leave, UpdateName } type;
    std::string name;
    int max_players = 10;
    std::string mode = "MP";
    uint64_t lobby_id = 0;
};
std::mutex g_cmd_mu;
std::vector<PendingCmd> g_cmd_queue;

void queue_cmd(PendingCmd c) {
    std::lock_guard<std::mutex> lk(g_cmd_mu);
    g_cmd_queue.push_back(std::move(c));
}

void send_http_json(SOCKET cs, int code, const std::string& json) {
    std::ostringstream os;
    os << "HTTP/1.1 " << code << (code == 200 ? " OK" : " Bad Request") << "\r\n"
       << "Content-Type: application/json; charset=utf-8\r\n"
       << "Content-Length: " << json.size() << "\r\n"
       << "Connection: close\r\n\r\n" << json;
    std::string r = os.str();
    send(cs, r.data(), static_cast<int>(r.size()), 0);
    shutdown(cs, SD_SEND);
    char drain[256];
    recv(cs, drain, sizeof(drain), 0);
}

void run_http_api(uint16_t port) {
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) return;
    int opt = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(ls, 16) != 0) {
        log_msg("HTTP API bind failed on 127.0.0.1:" + std::to_string(port));
        closesocket(ls);
        return;
    }
    log_msg("Relay Control API listening on http://127.0.0.1:" + std::to_string(port));

    while (g_running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ls, &fds);
        timeval tv{0, 200000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET cs = accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) continue;
        char buf[4096];
        DWORD rtv = 1000;
        setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rtv), sizeof(rtv));
        int n = recv(cs, buf, sizeof(buf) - 1, 0);
        if (n <= 0) { closesocket(cs); continue; }
        std::string req(buf, n);
        size_t hdr_end = req.find("\r\n\r\n");
        std::string body = (hdr_end != std::string::npos) ? req.substr(hdr_end + 4) : "";
        if (hdr_end != std::string::npos) {
            size_t cl_pos = req.find("Content-Length:");
            if (cl_pos != std::string::npos && cl_pos < hdr_end) {
                size_t cl = 0;
                try { cl = std::stoul(req.substr(cl_pos + 15)); } catch (...) {}
                while (body.size() < cl && cl <= 65536) {
                    int m = recv(cs, buf, sizeof(buf), 0);
                    if (m <= 0) break;
                    body.append(buf, m);
                }
            }
        }
        std::istringstream iss(req);
        std::string method, path;
        iss >> method >> path;

        if (method == "GET" && path == "/status") {
            std::lock_guard<std::mutex> lk(g_state_mu);
            std::string health = "error";
            if (g_steam_connected) {
                if (g_role == "hosting" || g_role == "joined") {
                    if (g_live_ping_ms >= 0 && g_live_ping_ms <= 180) health = "ok";
                    else if (g_live_ping_ms > 180) health = "warn";
                    else health = "ok";
                } else if (g_failover_pending || g_failover_scan || g_role == "joining" || g_sdr_status == "InitializingRelay") {
                    health = "warn";
                } else if (g_sdr_status == "Ready") {
                    health = "ok";
                } else {
                    health = "warn";
                }
            }
            std::string ec = g_error_code;
            std::string ed = g_error_detail;
            if (!g_steam_connected && ec.empty()) {
                ec = g_sdr_status;
                ed = g_sdr_status;
            }
            std::ostringstream os;
            os << "{\"ok\":true,\"connected\":" << (g_steam_connected ? "true" : "false")
               << ",\"app_id\":" << g_cfg.steam_app_id
               << ",\"steam_id\":\"" << g_my_steam_id
               << "\",\"player_name\":\"" << tfoc::cfg::json_escape(g_cfg.player_name)
               << "\",\"persona_name\":\"" << tfoc::cfg::json_escape(g_persona_name)
               << "\",\"sdr_status\":\"" << tfoc::cfg::json_escape(g_sdr_status)
               << "\",\"health\":\"" << health
               << "\",\"ping_ms\":" << g_live_ping_ms
               << ",\"relay_ping_ms\":" << g_relay_ping_ms
               << ",\"relay_pop\":\"" << tfoc::cfg::json_escape(g_relay_pop)
               << "\",\"quality_pct\":" << g_live_quality_pct
               << ",\"error_code\":\"" << tfoc::cfg::json_escape(ec)
               << "\",\"error_detail\":\"" << tfoc::cfg::json_escape(ed)
               << "\",\"failover_active\":" << ((g_failover_pending || g_failover_scan) ? "true" : "false")
               << ",\"role\":\"" << tfoc::cfg::json_escape(g_role)
               << "\",\"active_lobby_id\":\"" << g_active_lobby_id
               << "\",\"active_room_name\":\"" << tfoc::cfg::json_escape(g_active_room_name)
               << "\",\"host_steam_id\":\"" << g_host_steam_id
               << "\",\"rooms_count\":" << g_rooms.size()
               << ",\"peers_count\":" << g_client_conn_map.size()
               << ",\"lobby_peers_count\":" << g_peers.size()
               << ",\"relay_auth_port\":" << kClientRelayAuthPort
               << ",\"relay_lobby_port\":" << kClientRelayLobbyPort
               << ",\"relay_udp_port\":" << g_cfg.relay_udp_base_port
               << ",\"virtual_host_ip\":\"" << tfoc::cfg::json_escape(g_cfg.virtual_host_ip) << "\"}";
            send_http_json(cs, 200, os.str());
        } else if (method == "GET" && path == "/peers") {
            std::lock_guard<std::mutex> lk(g_state_mu);
            std::ostringstream os;
            os << "{\"ok\":true,\"peers\":[";
            for (size_t i = 0; i < g_peers.size(); ++i) {
                if (i > 0) os << ",";
                os << "{\"steam_id\":\"" << g_peers[i].steam_id
                   << "\",\"name\":\"" << tfoc::cfg::json_escape(g_peers[i].name)
                   << "\",\"rp\":\"" << tfoc::cfg::json_escape(g_peers[i].rp) << "\"}";
            }
            os << "]}";
            send_http_json(cs, 200, os.str());
        } else if (method == "POST" && path == "/rich_presence") {
            std::string rp = tfoc::cfg::json_get_str(body, "rp", "");
            if (rp.size() > 127) rp.resize(127);
            bool changed = false;
            {
                std::lock_guard<std::mutex> lk(g_state_mu);
                if (g_self_rp != rp) {
                    g_self_rp = rp;
                    changed = true;
                }
            }
            if (changed) {
                log_msg("Updated local rich_presence -> '" + rp + "'");
                broadcast_peer_hello();
            }
            send_http_json(cs, 200, "{\"ok\":true}");
        } else if (method == "POST" && path == "/steam_overlay_invite") {
            // ONLY triggers native Steam Overlay Spacewar lobby invite (zero duplicate pt=6!)
            std::string target_s = tfoc::cfg::json_get_str(body, "target_steam_id", "0");
            uint64_t target_sid = 0;
            try { target_sid = std::stoull(target_s); } catch (...) {}
            bool ok = false;
            if (g_mm && g_active_lobby_id != 0 && target_sid != 0) {
                ok = g_mm->InviteUserToLobby(CSteamID(g_active_lobby_id), CSteamID(target_sid));
                log_msg("Steam Overlay InviteUserToLobby only: lobby=" + std::to_string(g_active_lobby_id) +
                        " target=" + std::to_string(target_sid) + " ok=" + (ok ? "1" : "0"));
            }
            send_http_json(cs, 200, std::string("{\"ok\":") + (ok ? "true" : "false") + "}");
        } else if (method == "POST" && path == "/send_invite") {
            std::string target_s = tfoc::cfg::json_get_str(body, "target_steam_id", "0");
            std::string sess_s = tfoc::cfg::json_get_str(body, "session_id", "0");
            std::string from_name = tfoc::cfg::json_get_str(body, "from_name", g_cfg.player_name.empty() ? g_persona_name : g_cfg.player_name);
            if (from_name.size() > 63) from_name.resize(63);
            uint64_t target_sid = 0, sess_id = 0;
            try { target_sid = std::stoull(target_s); } catch (...) {}
            try { sess_id = std::stoull(sess_s); } catch (...) {}
            if (sess_id == 0) {
                send_http_json(cs, 400, "{\"ok\":false,\"error\":\"no_session_id\"}");
            } else {
                std::vector<uint8_t> pkt(26 + from_name.size());
                pkt[0] = kPktInvite;
                std::memcpy(pkt.data() + 1, &target_sid, 8);
                std::memcpy(pkt.data() + 9, &g_my_steam_id, 8);
                std::memcpy(pkt.data() + 17, &sess_id, 8);
                pkt[25] = static_cast<uint8_t>(from_name.size());
                if (!from_name.empty()) std::memcpy(pkt.data() + 26, from_name.data(), from_name.size());
                int sent = 0;
                std::vector<HSteamNetConnection> dsts;
                {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    if (g_role == "joined" && g_host_conn != k_HSteamNetConnection_Invalid) {
                        dsts.push_back(g_host_conn);
                    } else if (g_role == "hosting") {
                        if (target_sid != 0) {
                            auto it = g_client_conn_map.find(target_sid);
                            if (it != g_client_conn_map.end() && it->second != k_HSteamNetConnection_Invalid) {
                                dsts.push_back(it->second);
                            }
                        } else {
                            for (const auto& kv : g_client_conn_map) {
                                if (kv.second != k_HSteamNetConnection_Invalid) dsts.push_back(kv.second);
                            }
                        }
                    }
                }
                for (auto c : dsts) {
                    sdr_send(c, pkt.data(), static_cast<uint32_t>(pkt.size()), k_nSteamNetworkingSend_Reliable);
                    ++sent;
                }
                // Also fire native Steam Overlay Spacewar lobby invite (pops real Steam toast if players are Steam friends!)
                bool steam_overlay_sent = false;
                if (g_mm && g_active_lobby_id != 0 && target_sid != 0) {
                    steam_overlay_sent = g_mm->InviteUserToLobby(CSteamID(g_active_lobby_id), CSteamID(target_sid));
                    log_msg("Steam Overlay InviteUserToLobby lobby=" + std::to_string(g_active_lobby_id) +
                            " target=" + std::to_string(target_sid) + " ok=" + (steam_overlay_sent ? "1" : "0"));
                }
                log_msg("SDR Invite sent target=" + std::to_string(target_sid) + " sid=" + std::to_string(sess_id) + " conns=" + std::to_string(sent));
                send_http_json(cs, 200, std::string("{\"ok\":") + ((sent > 0 || steam_overlay_sent) ? "true" : "false") +
                                        ",\"sent\":" + std::to_string(sent) +
                                        ",\"steam_overlay_sent\":" + (steam_overlay_sent ? "true" : "false") + "}");
            }
        } else if (method == "POST" && path == "/set_player_name") {
            std::string pn = tfoc::cfg::json_get_str(body, "player_name", "");
            if (!pn.empty()) {
                queue_cmd({PendingCmd::UpdateName, pn});
            }
            send_http_json(cs, 200, "{\"ok\":true}");
        } else if (method == "GET" && path == "/rooms") {
            std::lock_guard<std::mutex> lk(g_state_mu);
            std::ostringstream os;
            os << "{\"ok\":true,\"rooms\":[";
            for (size_t i = 0; i < g_rooms.size(); ++i) {
                if (i > 0) os << ",";
                const auto& r = g_rooms[i];
                os << "{\"lobby_id\":\"" << r.lobby_id
                   << "\",\"host_steam_id\":\"" << r.host_steam_id
                   << "\",\"name\":\"" << tfoc::cfg::json_escape(r.name)
                   << "\",\"host_name\":\"" << tfoc::cfg::json_escape(r.host_name)
                   << "\",\"mode\":\"" << tfoc::cfg::json_escape(r.mode)
                   << "\",\"players\":" << r.players
                   << ",\"max_players\":" << r.max_players << "}";
            }
            os << "]}";
            send_http_json(cs, 200, os.str());
        } else if (method == "POST" && path == "/refresh") {
            queue_cmd({PendingCmd::Refresh});
            send_http_json(cs, 200, "{\"ok\":true}");
        } else if (method == "POST" && path == "/host") {
            std::string rn = tfoc::cfg::json_get_str(body, "name", g_cfg.room_name);
            int mp = static_cast<int>(tfoc::cfg::json_get_int(body, "max_players", g_cfg.max_players));
            std::string md = tfoc::cfg::json_get_str(body, "mode", "MP");
            queue_cmd({PendingCmd::Host, rn, mp, md, 0});
            send_http_json(cs, 200, "{\"ok\":true}");
        } else if (method == "POST" && path == "/join") {
            std::string lid_s = tfoc::cfg::json_get_str(body, "lobby_id", "0");
            uint64_t lid = 0;
            try { lid = std::stoull(lid_s); } catch (...) {}
            if (lid == 0) {
                send_http_json(cs, 400, "{\"ok\":false,\"error\":\"bad_lobby_id\"}");
            } else {
                queue_cmd({PendingCmd::Join, "", 10, "MP", lid});
                send_http_json(cs, 200, "{\"ok\":true}");
            }
        } else if (method == "POST" && path == "/leave") {
            g_manual_leave = true;
            g_failover_pending = false;
            g_failover_scan = false;
            queue_cmd({PendingCmd::Leave});
            send_http_json(cs, 200, "{\"ok\":true}");
        } else if (method == "POST" && path == "/nattrav_reply") {
            // Emit Demonware bdNATTrav 0x0C INTRO REPLY from 127.0.0.1:27700 so dinput8.dll rewrites `from`
            // to the virtual SDR peer IP (127.200.0.1:7777) -> bdDTLSInit flows over SDR instead of STUN:3074!
            int dst_port = static_cast<int>(tfoc::cfg::json_get_int(body, "dst_port", 7777));
            std::string hex = tfoc::cfg::json_get_str(body, "hex", "");
            if (dst_port <= 0 || dst_port > 65535 || hex.size() != 58) {
                send_http_json(cs, 400, "{\"ok\":false,\"error\":\"bad_args\"}");
            } else {
                uint8_t pkt[29]{};
                bool ok_hex = true;
                for (size_t i = 0; i < 29; ++i) {
                    unsigned v = 0;
                    if (std::sscanf(hex.c_str() + i * 2, "%2x", &v) != 1) { ok_hex = false; break; }
                    pkt[i] = static_cast<uint8_t>(v);
                }
                if (!ok_hex || pkt[0] != 0x0C) {
                    send_http_json(cs, 400, "{\"ok\":false,\"error\":\"bad_pkt\"}");
                } else {
                    int sent = -1;
                    {
                        std::lock_guard<std::mutex> lk(g_udp_send_mu);
                        if (g_udp_local_sock != INVALID_SOCKET) {
                            sockaddr_in dst{};
                            dst.sin_family = AF_INET;
                            dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                            dst.sin_port = htons(static_cast<u_short>(dst_port));
                            sent = sendto(g_udp_local_sock, reinterpret_cast<const char*>(pkt), 29, 0,
                                          reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
                        }
                    }
                    if (sent == 29) {
                        uint64_t n_inj = ++g_nattrav_injected;
                        if (n_inj <= 20 || (n_inj % 50) == 0) {
                            log_msg("NATTrav 0x0C injected #" + std::to_string(n_inj) +
                                    " from 127.0.0.1:" + std::to_string(g_cfg.relay_udp_base_port) +
                                    " -> 127.0.0.1:" + std::to_string(dst_port));
                        }
                        send_http_json(cs, 200, "{\"ok\":true,\"sent\":29}");
                    } else {
                        send_http_json(cs, 500, "{\"ok\":false,\"error\":\"sendto_failed\"}");
                    }
                }
            }
        } else if (method == "POST" && path == "/shutdown") {
            send_http_json(cs, 200, "{\"ok\":true}");
            g_running = false;
        } else {
            send_http_json(cs, 404, "{\"ok\":false}");
        }
        closesocket(cs);
    }
    closesocket(ls);
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    bool probe_once = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--probe") probe_once = true;
        if (std::string(argv[i]) == "--auto") g_allow_auto_join = true;
    }

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    g_root = tfoc::cfg::exe_dir();
    g_cfg.load(g_root + L"\\tfoc_fix.ini");
    if (g_cfg.enable_diag_log) {
        g_log_file.open(g_root + L"\\tfoc_steam_relay.log", std::ios::out | std::ios::trunc);
    }
    SetUnhandledExceptionFilter(relay_crash_filter);

    if (g_cfg.join_policy == "auto") g_allow_auto_join = true;

    bool steam_ok = init_steam();
    if (probe_once) {
        if (steam_ok) {
            for (int i = 0; i < 40; ++i) {
                SteamRelayNetworkStatus_t ns{};
                auto av = g_net_utils->GetRelayNetworkStatus(&ns);
                if (av == k_ESteamNetworkingAvailability_Current) { g_sdr_status = "Ready"; break; }
                g_sdr_status = ns.m_debugMsg;
                RawCallbackMsg_t cb{};
                while (g_get_cb(g_pipe, &cb)) {
                    process_callback(cb.m_iCallback, cb.m_pubParam, cb.m_cubParam);
                    g_free_cb(g_pipe);
                }
                Sleep(100);
            }
            std::cout << "PROBE_OK steam_id=" << g_my_steam_id << " name=" << g_persona_name
                      << " app_id=" << g_cfg.steam_app_id << " sdr=" << g_sdr_status << "\n";
            if (g_poll_group != k_HSteamNetPollGroup_Invalid) g_net->DestroyPollGroup(g_poll_group);
            if (g_listen_sock != k_HSteamListenSocket_Invalid) g_net->CloseListenSocket(g_listen_sock);
            g_client->ReleaseUser(g_pipe, g_user);
            g_client->BReleaseSteamPipe(g_pipe);
            WSACleanup();
            return 0;
        }
        std::cout << "PROBE_FAIL status=" << g_sdr_status << "\n";
        WSACleanup();
        return 1;
    }

    std::thread t_api(run_http_api, static_cast<uint16_t>(g_cfg.relay_api_port));
    std::thread t_fwd_auth(run_tcp_forward_listener, kClientRelayAuthPort, static_cast<uint16_t>(g_cfg.auth_port));
    std::thread t_fwd_lobby(run_tcp_forward_listener, kClientRelayLobbyPort, static_cast<uint16_t>(g_cfg.lobby_port));
    std::thread t_udp(run_udp_relay_listener, static_cast<uint16_t>(g_cfg.relay_udp_base_port));

    if (steam_ok) {
        if (g_cfg.join_policy == "host") {
            start_host_lobby(g_cfg.room_name, g_cfg.max_players, "MP");
        } else {
            request_lobby_list();
        }
    }

    uint64_t last_refresh = 0;
    while (g_running) {
        if (g_steam_connected) {
            std::vector<PendingCmd> cmds;
            {
                std::lock_guard<std::mutex> lk(g_cmd_mu);
                cmds.swap(g_cmd_queue);
            }
            for (const auto& c : cmds) {
                switch (c.type) {
                    case PendingCmd::Refresh: request_lobby_list(); break;
                    case PendingCmd::Host: start_host_lobby(c.name, c.max_players, c.mode); break;
                    case PendingCmd::Join: start_join_lobby(c.lobby_id); break;
                    case PendingCmd::Leave: leave_active_lobby(); break;
                    case PendingCmd::UpdateName:
                        g_cfg.player_name = c.name;
                        if (g_mm && g_active_lobby_id != 0) {
                            CSteamID lid(g_active_lobby_id);
                            g_mm->SetLobbyMemberData(lid, "tfoc_name", c.name.c_str());
                            if (g_role == "hosting") g_mm->SetLobbyData(lid, "host_name", c.name.c_str());
                            broadcast_peer_hello();
                            push_peers_to_server();
                        }
                        break;
                }
            }
            RawCallbackMsg_t cb{};
            while (g_get_cb(g_pipe, &cb)) {
                process_callback(cb.m_iCallback, cb.m_pubParam, cb.m_cubParam);
                g_free_cb(g_pipe);
            }
            SteamRelayNetworkStatus_t ns{};
            auto av = g_net_utils->GetRelayNetworkStatus(&ns);
            {
                std::lock_guard<std::mutex> lk(g_state_mu);
                if (av == k_ESteamNetworkingAvailability_Current) g_sdr_status = "Ready";
                else if (av == k_ESteamNetworkingAvailability_Attempting) g_sdr_status = "Connecting";
                else if (av == k_ESteamNetworkingAvailability_Waiting) g_sdr_status = "Waiting";
                else if (av < 0) g_sdr_status = "Failed";
            }
            SteamNetworkingMessage_t* msgs[32];
            int count = g_net->ReceiveMessagesOnPollGroup(g_poll_group, msgs, 32);
            for (int i = 0; i < count; ++i) {
                handle_sdr_message(msgs[i]->m_conn, static_cast<const uint8_t*>(msgs[i]->m_pData), static_cast<size_t>(msgs[i]->m_cbSize));
                msgs[i]->Release();
            }
            uint64_t now = static_cast<uint64_t>(std::time(nullptr));
            static uint64_t last_peer_sync = 0;
            if (now >= last_peer_sync + 5) {
                last_peer_sync = now;
                if (g_active_lobby_id != 0) {
                    broadcast_peer_hello();
                    push_peers_to_server();
                }
            }
            static uint64_t last_stats_log = 0;
            static std::string last_seen_role = "idle";
            {
                std::string cur_r;
                { std::lock_guard<std::mutex> lk(g_state_mu); cur_r = g_role; }
                if (cur_r != last_seen_role) {
                    log_msg("ROLE " + last_seen_role + " -> " + cur_r);
                    last_seen_role = cur_r;
                }
            }
            if (now >= last_stats_log + 10) {
                last_stats_log = now;
                std::vector<std::pair<uint64_t, HSteamNetConnection>> conns;
                std::string cur_role;
                {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    cur_role = g_role;
                    if (g_host_conn != k_HSteamNetConnection_Invalid) {
                        conns.push_back({g_host_steam_id, g_host_conn});
                    }
                    for (const auto& kv : g_client_conn_map) {
                        if (kv.second != k_HSteamNetConnection_Invalid) conns.push_back(kv);
                    }
                }
                size_t tcp_open = 0;
                {
                    std::lock_guard<std::mutex> lk(g_tcp_mu);
                    tcp_open = g_tcp_tunnels.size();
                }
                for (const auto& [sid, cn] : conns) {
                    SteamNetConnectionRealTimeStatus_t st{};
                    if (g_net->GetConnectionRealTimeStatus(cn, &st, 0, nullptr) == k_EResultOK) {
                        char sb[384]{};
                        std::snprintf(sb, sizeof(sb),
                                      "STAT role=%s peer=%llu ping=%dms qL=%.0f%% qR=%.0f%% in=%.0fB/s out=%.0fB/s rate=%dB/s pendU=%d pendR=%d queue=%lldus jit=%dus udpTX=%llu udpRX=%llu natInj=%llu tcpOpen=%zu tcpTX=%lluB tcpRX=%lluB",
                                      cur_role.c_str(), static_cast<unsigned long long>(sid),
                                      st.m_nPing, st.m_flConnectionQualityLocal * 100.0f, st.m_flConnectionQualityRemote * 100.0f,
                                      st.m_flInBytesPerSec, st.m_flOutBytesPerSec, st.m_nSendRateBytesPerSecond,
                                      st.m_cbPendingUnreliable, st.m_cbPendingReliable,
                                      static_cast<long long>(st.m_usecQueueTime), st.m_usecMaxJitter,
                                      static_cast<unsigned long long>(g_udp_tx.load()),
                                      static_cast<unsigned long long>(g_udp_rx.load()),
                                      static_cast<unsigned long long>(g_nattrav_injected.load()),
                                      tcp_open,
                                      static_cast<unsigned long long>(g_tcp_tx_bytes.load()),
                                      static_cast<unsigned long long>(g_tcp_rx_bytes.load()));
                        log_msg(sb);
                    }
                }
            }
            if (g_failover_pending && GetTickCount64() >= g_failover_at_ms &&
                g_call_list == k_uAPICallInvalid && !g_create_in_flight && !g_join_in_flight) {
                g_failover_pending = false;
                g_failover_scan = true;
                log_msg("Failover: scanning for surviving lobbies...");
                request_lobby_list();
            }
            static uint64_t last_ping_poll_ms = 0;
            uint64_t now_ms_ping = GetTickCount64();
            if (now_ms_ping >= last_ping_poll_ms + 2000ULL) {
                last_ping_poll_ms = now_ms_ping;
                // 1) Measure real ping to nearest Steam Datagram Relay (SDR) POP node
                if (g_net_utils) {
                    int pop_cnt = g_net_utils->GetPOPCount();
                    if (pop_cnt > 0 && pop_cnt <= 256) {
                        std::vector<SteamNetworkingPOPID> pops(pop_cnt);
                        int got = g_net_utils->GetPOPList(pops.data(), pop_cnt);
                        int best_ping = 99999;
                        SteamNetworkingPOPID best_pop = 0;
                        for (int i = 0; i < got; ++i) {
                            int dp = g_net_utils->GetDirectPingToPOP(pops[i]);
                            if (dp <= 0 || dp >= 2000) {
                                SteamNetworkingPOPID via = 0;
                                dp = g_net_utils->GetPingToDataCenter(pops[i], &via);
                            }
                            if (dp > 0 && dp < best_ping) {
                                best_ping = dp;
                                best_pop = pops[i];
                            }
                        }
                        if (best_pop != 0 && best_ping < 2000) {
                            char code[8]{};
                            GetSteamNetworkingLocationPOPStringFromID(best_pop, code);
                            std::lock_guard<std::mutex> lk(g_state_mu);
                            g_relay_ping_ms = best_ping;
                            g_relay_pop = code;
                        } else {
                            // Keep prompting Steam to finish measuring POP pings until ready
                            g_net_utils->CheckPingDataUpToDate(60.0f);
                        }
                    }
                }
                // 2) Also track live P2P connection status when connected to a peer
                HSteamNetConnection pconn = k_HSteamNetConnection_Invalid;
                {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    if (g_host_conn != k_HSteamNetConnection_Invalid) pconn = g_host_conn;
                    else if (!g_client_conn_map.empty()) pconn = g_client_conn_map.begin()->second;
                }
                if (pconn != k_HSteamNetConnection_Invalid) {
                    SteamNetConnectionRealTimeStatus_t st{};
                    if (g_net->GetConnectionRealTimeStatus(pconn, &st, 0, nullptr) == k_EResultOK) {
                        std::lock_guard<std::mutex> lk(g_state_mu);
                        g_live_ping_ms = st.m_nPing;
                        g_live_quality_pct = static_cast<int>(st.m_flConnectionQualityLocal * 100.0f);
                    }
                } else {
                    std::lock_guard<std::mutex> lk(g_state_mu);
                    g_live_ping_ms = -1;
                    g_live_quality_pct = (g_relay_ping_ms >= 0) ? 100 : -1;
                }
            }
            if (now >= last_refresh + 10 && g_call_list == k_uAPICallInvalid &&
                !g_create_in_flight && !g_join_in_flight) {
                last_refresh = now;
                request_lobby_list();
            }
        }
        Sleep(10);
    }

    leave_active_lobby();
    g_running = false;
    {
        std::lock_guard<std::mutex> lk(g_udp_send_mu);
        if (g_udp_local_sock != INVALID_SOCKET) {
            closesocket(g_udp_local_sock);
            g_udp_local_sock = INVALID_SOCKET;
        }
    }
    t_api.join();
    t_fwd_auth.join();
    t_fwd_lobby.join();
    t_udp.join();

    if (g_steam_connected) {
        if (g_poll_group != k_HSteamNetPollGroup_Invalid) g_net->DestroyPollGroup(g_poll_group);
        if (g_listen_sock != k_HSteamListenSocket_Invalid) g_net->CloseListenSocket(g_listen_sock);
        g_client->ReleaseUser(g_pipe, g_user);
        g_client->BReleaseSteamPipe(g_pipe);
    }
    WSACleanup();
    return 0;
}
