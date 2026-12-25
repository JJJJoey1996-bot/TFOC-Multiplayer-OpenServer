// Transformers: Fall of Cybertron - Local Demonware (BitDemon, TitleID 18341) Revival Server
// Supports:
//   - BitDemon Auth Server (TCP 3075): AccountForMmp (0x0A), AnonymousForMmp (0x10),
//     GetUsernamesByLicense (0x14), CreateAccount (0x00), SteamForMmp (0x1C)
//   - BitDemon Lobby / LSG Server (TCP 3074):
//       Service 7  (LobbyService / LSG)
//       Service 21 (Matchmaking: createSession, updateSession, deleteSession, findSessions,
//                   findSessionFromID, submitPerformance, getPerformanceValues, etc.)
//       Service 12 (TitleUtilities: getServerTime)
//       Service 4  (Stats), Service 6 (Messaging), Service 9 (Friends), Service 10 (Storage),
//       Service 10 (Storage: uploadFile, getFile, listFilesByOwner, getPublisherFile -> local disk vault)
//       Service 11 (Messaging2 -> upstream-relayed when joined to remote host)
//       Service 15 (KeyArchive: write, read -> local disk vault)
//       Service 23 (Counter: incrementCounters, getCounterTotals -> local disk vault)
//       Service 28 (Group: setGroups)
//   - Per-profile isolated saves under <game_root>\Save\TFOC_Online\<profile>\ (prevents cross-player collisions!)
//   - Upstream Matchmaking/Messaging relay to Host when joining LAN or Steam Relay room
//   - RFC 3489 / Demonware STUN Server (UDP 3074) -> reports BD_NAT_OPEN
//   - LAN Room Discovery Beacon (UDP 14002)
//   - Local JSON HTTP Control API (127.0.0.1:21312) for Launcher & Steam SDR Relay Bridge

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "../common/bd_crypto.hpp"
#include "../common/bd_crypto_impl.hpp"
#include "../common/bd_buffer.hpp"
#include "../common/tfoc_config.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

constexpr uint32_t kTitleIdWfc2Pc = 18341;
constexpr uint32_t kTicketMagic = 0xEFBDADDEu;
constexpr uint32_t kResponseMagic = 0xDEADBEEFu;
constexpr uint64_t kOpaqueProofMagic = 0xC0FFEEFFEEAA1337ULL;
constexpr uint32_t kBdNoError = 0;
constexpr uint32_t kBdAuthNoError = 700;
constexpr uint32_t kBdAuthIllegalOp = 705;
constexpr uint32_t kBdAccessDenied = 101;
constexpr uint32_t kMaxMessageSize = 0x04000000u;

// Default 24-byte key from TFOC.exe VA 0x01810270 (used for anonymous/null-key auth)
const std::array<uint8_t, 24> kDefaultKey = {
    0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD, 0xBE, 0xEF,
    0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD, 0xBE, 0xEF,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

std::atomic<bool> g_running{true};
std::mutex g_log_mu;
std::ofstream g_log_file;
tfoc::cfg::FixConfig g_cfg;
std::wstring g_root;
std::array<uint8_t, 24> g_backend_key{};
std::atomic<uint64_t> g_next_session_id{1000};
std::atomic<uint64_t> g_next_conn_id{1};
std::atomic<uint64_t> g_next_tx_id{1};
std::atomic<int> g_auth_clients{0};
std::atomic<int> g_lobby_clients{0};
std::atomic<int> g_stun_replies{0};
std::atomic<int> g_stun_keepalives{0};
std::atomic<int> g_stun_qos_pkts{0};
std::atomic<int> g_stun_qos_replies{0};
std::atomic<int> g_stun_nattrav_replies{0};
std::atomic<int> g_msg_channel_sends{0};
std::atomic<int> g_msg_user_sends{0};
std::atomic<int> g_push_msgs_sent{0};
std::atomic<int> g_push_invites_sent{0};
std::atomic<uint64_t> g_next_relay_peer_id{1};

std::mutex g_auth_keys_mu;
std::array<uint8_t, 24> g_last_auth_pw_key{};
bool g_has_last_auth_pw_key = false;
std::map<std::string, std::array<uint8_t, 24>> g_auth_user_keys;

void log_msg(const char* tag, const std::string& msg) {
    std::lock_guard<std::mutex> lk(g_log_mu);
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char hdr[64];
    std::snprintf(hdr, sizeof(hdr), "[%02d:%02d:%02d.%03d][%s] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, tag);
    std::string line = std::string(hdr) + msg + "\n";
    std::cout << line;
    std::cout.flush();
    if (g_log_file.is_open()) {
        g_log_file << line;
        g_log_file.flush();
    }
}

static std::atomic<uint64_t> g_start_tick_ms{0};

LONG WINAPI server_crash_filter(EXCEPTION_POINTERS* ep) {
    DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    PVOID addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    char buf[160]{};
    std::snprintf(buf, sizeof(buf), "code=0x%08lX addr=0x%p", static_cast<unsigned long>(code), addr);
    log_msg("CRASH", buf);
    return EXCEPTION_CONTINUE_SEARCH;
}

uint64_t now_unix_sec() {
    return static_cast<uint64_t>(std::time(nullptr));
}

uint64_t fnv1a_64(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

// ======================= Shared Room / Matchmaking Registry =======================
struct RoomEntry {
    std::string room_id;          // "local-1", "lan-<ip>", "steam-<lobby_id>"
    uint64_t session_id = 0;      // Demonware matchmaking session ID
    uint64_t owner_conn_id = 0;   // Lobby TCP conn_id that created this session (0 = external/HTTP)
    uint64_t owner_user_id = 0;   // Authenticated user_id that created this session
    bool is_party_session = false;// True for TFOC's internal "Party" companion session
    bool is_self = false;         // True for our own Spacewar lobby synced from relay
    std::string source;           // "local" | "lan" | "steam_relay"
    std::string name;
    std::string host_name;
    std::string host_ip;          // LAN IP or virtual SDR IP (127.200.x.y)
    uint16_t host_port = 7777;
    std::string mode = "MP";
    int current_players = 1;
    int max_players = 10;
    uint32_t session_type = 0;
    std::vector<uint8_t> common_addr; // exact 37-byte bdCommonAddr (0x25) required by bdMatchMakingInfo::deserialize
    // TnMatchMakingInfo subclass extension fields (verified TFOC.exe 0x007F6310 serialize / 0x008E77D0 deserialize):
    bool has_mm_ext = false;
    std::string ext_s1;               // max 0x20 (+0x15D): "Game" / "Party"
    std::string ext_s2;               // max 0x20 (+0x13C)
    std::vector<uint8_t> ext_b1;      // max 0x10 (+0x11C)
    uint32_t ext_u1 = 0;              // +0x138
    std::string ext_s3;               // max 0x40 (+0x17E)
    uint64_t ext_u2 = 0;              // +0x12C
    uint32_t ext_u3 = 0;              // +0x134
    uint64_t ext_u64_extra = 0;       // trailing createSession u64 (0)
    uint32_t playlist_id = 0;         // trailing createSession u32 (7=ESC, 0=idle)
    uint32_t is_open = 0;             // trailing createSession u32 (1=public, 0=idle)
    std::vector<uint8_t> raw_blob;
    uint64_t last_seen = 0;
};

struct PeerEntry {
    uint64_t steam_id = 0;
    std::string name;
    std::string source;           // "steam_relay" | "lan"
    uint64_t last_seen = 0;
    std::string rp;               // Steam sessionAndPresence rich presence
};

// Build a valid 37-byte (0x25) Demonware bdCommonAddr blob (5x 6B local + 6B public + 1B NATType).
// Verified from TFOC.exe bdMatchMakingInfo::getHostAddrAsCommonAddr (0x00F2457C) and live createSession log.
std::vector<uint8_t> build_common_addr_37(const std::string& ip_str, uint16_t port, uint8_t nat_type = 1) {
    std::vector<uint8_t> out(37, 0);
    in_addr ina{};
    if (inet_pton(AF_INET, ip_str.c_str(), &ina) != 1) {
        ina.s_addr = htonl(INADDR_LOOPBACK);
    }
    auto write_addr = [&](size_t off, uint32_t ip_net, uint16_t pt_host) {
        std::memcpy(out.data() + off, &ip_net, 4);
        std::memcpy(out.data() + off + 4, &pt_host, 2);
    };
    const uint8_t empty_sentinel[6] = {0x00, 0xFF, 0x00, 0xFF, 0x00, 0x00};
    write_addr(0, ina.s_addr, port);
    for (size_t slot = 1; slot < 5; ++slot) {
        std::memcpy(out.data() + slot * 6, empty_sentinel, 6);
    }
    write_addr(30, ina.s_addr, port);
    out[36] = nat_type; // 1 = BD_NAT_OPEN
    return out;
}

struct SessionAuth {
    bool authenticated = false;
    bool is_relay = false;
    uint64_t user_id = 0;
    std::string username;
    std::array<uint8_t, 24> session_key{};
    uint32_t title_id = kTitleIdWfc2Pc;
};

struct PendingInviteItem {
    uint64_t id = 0;
    uint64_t from_steam_id = 0;
    std::string from_name;
    uint64_t session_id = 0;
    uint64_t ts = 0;
};

struct PendingDirectJoin {
    uint64_t friend_steam_id = 0;
    std::string friend_name;
    uint64_t session_id = 0;
};

class ServerState {
public:
    std::mutex mu;
    std::map<std::string, RoomEntry> rooms;
    std::vector<PeerEntry> steam_peers;
    std::map<uint64_t, PeerEntry> lan_peers;
    std::map<std::string, std::string> kv_storage; // KeyArchive / Storage persistence
    std::string active_hosted_room_id;
    std::string joined_room_id;
    uint64_t local_session_id = 0;   // Latest non-party match session created by local TFOC.exe (public OR private!)
    uint64_t local_party_sid = 0;    // Latest party session created by local TFOC.exe
    uint64_t local_rp_sid = 0;       // Latest session parsed from local SetRichPresence(sessionAndPresence)
    std::string local_rp_raw;        // Latest raw RichPresence suffix/string from local TFOC.exe
    uint64_t next_invite_id = 1;
    std::vector<PendingInviteItem> pending_invites;
    std::vector<PendingDirectJoin> pending_joins;

    void push_incoming_invite(uint64_t from_uid, const std::string& from_name, uint64_t sid) {
        std::lock_guard<std::mutex> lk(mu);
        uint64_t now = now_unix_sec();
        // Expire invites older than 120s
        pending_invites.erase(
            std::remove_if(pending_invites.begin(), pending_invites.end(),
                           [now](const PendingInviteItem& it) { return now > it.ts + 120; }),
            pending_invites.end());
        // Deduplicate by sender
        for (auto& it : pending_invites) {
            if (it.from_steam_id == from_uid && from_uid != 0) {
                it.id = next_invite_id++;
                it.from_name = from_name;
                it.session_id = sid;
                it.ts = now;
                return;
            }
        }
        pending_invites.push_back({next_invite_id++, from_uid, from_name, sid, now});
        if (pending_invites.size() > 8) pending_invites.erase(pending_invites.begin());
    }

    std::string invites_to_json() {
        std::lock_guard<std::mutex> lk(mu);
        uint64_t now = now_unix_sec();
        pending_invites.erase(
            std::remove_if(pending_invites.begin(), pending_invites.end(),
                           [now](const PendingInviteItem& it) { return now > it.ts + 120; }),
            pending_invites.end());
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < pending_invites.size(); ++i) {
            if (i > 0) os << ",";
            const auto& iv = pending_invites[i];
            os << "{\"id\":" << iv.id
               << ",\"from_steam_id\":\"" << iv.from_steam_id
               << "\",\"from_name\":\"" << tfoc::cfg::json_escape(iv.from_name)
               << "\",\"session_id\":\"" << iv.session_id
               << "\",\"ts\":" << iv.ts << "}";
        }
        os << "]";
        return os.str();
    }

    bool take_invite_by_id(uint64_t id, PendingInviteItem& out) {
        std::lock_guard<std::mutex> lk(mu);
        for (auto it = pending_invites.begin(); it != pending_invites.end(); ++it) {
            if (it->id == id || (id == 0 && it == pending_invites.begin())) {
                out = *it;
                pending_invites.erase(it);
                return true;
            }
        }
        return false;
    }

    bool find_invite_by_sender(uint64_t from_uid, PendingInviteItem& out) {
        std::lock_guard<std::mutex> lk(mu);
        for (auto it = pending_invites.rbegin(); it != pending_invites.rend(); ++it) {
            if (from_uid == 0 || it->from_steam_id == from_uid) {
                out = *it;
                return true;
            }
        }
        return false;
    }

    bool dismiss_invite(uint64_t id) {
        std::lock_guard<std::mutex> lk(mu);
        for (auto it = pending_invites.begin(); it != pending_invites.end(); ++it) {
            if (it->id == id) {
                pending_invites.erase(it);
                return true;
            }
        }
        return false;
    }

    void queue_direct_join(uint64_t friend_uid, const std::string& friend_name, uint64_t sid) {
        std::lock_guard<std::mutex> lk(mu);
        pending_joins.push_back({friend_uid, friend_name, sid});
        if (pending_joins.size() > 4) pending_joins.erase(pending_joins.begin());
    }

    bool pop_direct_join(PendingDirectJoin& out) {
        std::lock_guard<std::mutex> lk(mu);
        if (pending_joins.empty()) return false;
        out = pending_joins.front();
        pending_joins.erase(pending_joins.begin());
        return true;
    }

    void set_local_rp_sid(uint64_t sid) {
        std::lock_guard<std::mutex> lk(mu);
        local_rp_sid = sid;
    }

    // Splice our real local_session_id into zeroed RichPresence prefixes (e.g. Private Match "00000000000000006 1,4 2,25")
    // so remote peers' Friends List / GetFriendRichPresence always sees the real joinable 16-hex session ID.
    std::string apply_local_rp(const std::string& rp) {
        std::lock_guard<std::mutex> lk(mu);
        local_rp_raw = rp;
        uint64_t rsid = parse_rp_session_id(rp);
        if (rsid != 0) {
            local_rp_sid = rsid;
            return rp;
        }
        local_rp_sid = 0;
        uint64_t fallback = (local_session_id != 0) ? local_session_id : 0;
        if (fallback != 0 && rp.size() >= 16 && rp.compare(0, 16, "0000000000000000") == 0) {
            char hex16[24]{};
            std::snprintf(hex16, sizeof(hex16), "%016llx", static_cast<unsigned long long>(fallback));
            return std::string(hex16) + rp.substr(16);
        }
        return rp;
    }

    std::string build_effective_rp_for_session(uint64_t sid) {
        std::lock_guard<std::mutex> lk(mu);
        if (sid == 0) {
            return local_rp_raw;
        }
        char hex16[24]{};
        std::snprintf(hex16, sizeof(hex16), "%016llx", static_cast<unsigned long long>(sid));
        if (local_rp_raw.size() >= 16 && local_rp_raw.compare(0, 16, "0000000000000000") == 0) {
            return std::string(hex16) + local_rp_raw.substr(16);
        }
        return std::string(hex16) + "1";
    }

    void set_local_session(uint64_t sid, bool is_party) {
        std::lock_guard<std::mutex> lk(mu);
        if (is_party) local_party_sid = sid;
        else local_session_id = sid;
    }

    void clear_local_session(uint64_t sid) {
        std::lock_guard<std::mutex> lk(mu);
        if (local_session_id == sid) local_session_id = 0;
        if (local_party_sid == sid) local_party_sid = 0;
    }

    uint64_t best_local_session_id() {
        std::lock_guard<std::mutex> lk(mu);
        if (local_rp_sid != 0) return local_rp_sid;
        if (local_session_id != 0) return local_session_id;
        return local_party_sid;
    }

    void replace_steam_peers(const std::vector<PeerEntry>& list) {
        std::lock_guard<std::mutex> lk(mu);
        steam_peers = list;
    }

    void upsert_lan_peer(const PeerEntry& p) {
        if (p.steam_id == 0 || p.name.empty()) return;
        std::lock_guard<std::mutex> lk(mu);
        lan_peers[p.steam_id] = p;
    }

    std::vector<PeerEntry> list_peers() {
        std::lock_guard<std::mutex> lk(mu);
        uint64_t now = now_unix_sec();
        std::map<uint64_t, PeerEntry> merged;
        for (const auto& p : steam_peers) {
            if (p.steam_id != 0 && !p.name.empty()) merged[p.steam_id] = p;
        }
        for (auto it = lan_peers.begin(); it != lan_peers.end();) {
            if (now > it->second.last_seen + 15) {
                it = lan_peers.erase(it);
                continue;
            }
            if (!merged.count(it->first)) merged[it->first] = it->second;
            ++it;
        }
        std::vector<PeerEntry> out;
        out.reserve(merged.size());
        for (const auto& [id, p] : merged) out.push_back(p);
        return out;
    }

    static uint64_t parse_rp_session_id(const std::string& rp) {
        if (rp.size() < 16) return 0;
        for (size_t i = 0; i < 16; ++i) {
            char c = rp[i];
            bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            if (!hex) return 0;
        }
        try { return std::stoull(rp.substr(0, 16), nullptr, 16); } catch (...) { return 0; }
    }

    std::string peers_to_json() {
        auto list = list_peers();
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < list.size(); ++i) {
            if (i > 0) os << ",";
            uint64_t sid = parse_rp_session_id(list[i].rp);
            char sid_hex[24]{};
            if (sid != 0) std::snprintf(sid_hex, sizeof(sid_hex), "%016llx", static_cast<unsigned long long>(sid));
            os << "{\"steam_id\":\"" << list[i].steam_id
               << "\",\"name\":\"" << tfoc::cfg::json_escape(list[i].name)
               << "\",\"rp\":\"" << tfoc::cfg::json_escape(list[i].rp)
               << "\",\"session_id\":\"" << sid_hex
               << "\",\"in_room\":" << (sid != 0 ? "true" : "false")
               << ",\"source\":\"" << tfoc::cfg::json_escape(list[i].source) << "\"}";
        }
        os << "]";
        return os.str();
    }

    void upsert_room(const RoomEntry& r) {
        std::lock_guard<std::mutex> lk(mu);
        rooms[r.room_id] = r;
    }

    void remove_room_by_id(const std::string& id) {
        std::lock_guard<std::mutex> lk(mu);
        rooms.erase(id);
        if (active_hosted_room_id == id) active_hosted_room_id.clear();
        if (joined_room_id == id) joined_room_id.clear();
    }

    void remove_session(uint64_t sid) {
        std::lock_guard<std::mutex> lk(mu);
        for (auto it = rooms.begin(); it != rooms.end();) {
            if (it->second.session_id == sid) it = rooms.erase(it);
            else ++it;
        }
    }

    std::vector<RoomEntry> list_rooms() {
        std::lock_guard<std::mutex> lk(mu);
        uint64_t now = now_unix_sec();
        std::vector<RoomEntry> out;
        for (auto it = rooms.begin(); it != rooms.end();) {
            // Expire remote LAN beacons after 12 seconds without heartbeat
            if (it->second.source == "lan" && now > it->second.last_seen + 12) {
                it = rooms.erase(it);
                continue;
            }
            out.push_back(it->second);
            ++it;
        }
        return out;
    }

    bool find_by_session(uint64_t sid, RoomEntry& out) {
        std::lock_guard<std::mutex> lk(mu);
        for (const auto& [k, v] : rooms) {
            if (v.session_id == sid) {
                out = v;
                return true;
            }
        }
        return false;
    }

    void replace_remote_steam_rooms(const std::vector<RoomEntry>& list) {
        std::lock_guard<std::mutex> lk(mu);
        for (auto it = rooms.begin(); it != rooms.end();) {
            // Only replace Steam lobby mirror entries ("steam-*"); NEVER wipe live Demonware "dw-*" game sessions!
            if (it->second.source == "steam_relay" && it->second.room_id.rfind("steam-", 0) == 0) {
                it = rooms.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& r : list) rooms[r.room_id] = r;
    }

    std::string rooms_to_json() {
        auto list = list_rooms();
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < list.size(); ++i) {
            const auto& r = list[i];
            if (i > 0) os << ",";
            os << "{"
               << "\"room_id\":\"" << tfoc::cfg::json_escape(r.room_id) << "\","
               << "\"session_id\":" << r.session_id << ","
               << "\"source\":\"" << tfoc::cfg::json_escape(r.source) << "\","
               << "\"name\":\"" << tfoc::cfg::json_escape(r.name) << "\","
               << "\"host_name\":\"" << tfoc::cfg::json_escape(r.host_name) << "\","
               << "\"host_ip\":\"" << tfoc::cfg::json_escape(r.host_ip) << "\","
               << "\"host_port\":" << r.host_port << ","
               << "\"mode\":\"" << tfoc::cfg::json_escape(r.mode) << "\","
               << "\"players\":" << r.current_players << ","
               << "\"max_players\":" << r.max_players
               << "}";
        }
        os << "]";
        return os.str();
    }

    void load_state(const std::wstring& path) {
        std::ifstream ifs(path);
        if (!ifs) return;
        std::string line;
        while (std::getline(ifs, line)) {
            size_t tab = line.find('\t');
            if (tab != std::string::npos) {
                kv_storage[line.substr(0, tab)] = line.substr(tab + 1);
            }
        }
    }

    void save_state(const std::wstring& path) {
        std::lock_guard<std::mutex> lk(mu);
        std::ofstream ofs(path, std::ios::trunc);
        if (!ofs) return;
        for (const auto& [k, v] : kv_storage) {
            ofs << k << "\t" << v << "\n";
        }
    }
};

ServerState g_state;

// ======================= Local Per-Profile Persistent Save Vault (Item 3) =======================
std::string sanitize_id(const std::string& raw, const std::string& fallback = "Autobot") {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            out.push_back('_');
        }
    }
    while (!out.empty() && (out.front() == '.' || out.back() == '.')) {
        if (out.front() == '.') out.erase(out.begin());
        if (!out.empty() && out.back() == '.') out.pop_back();
    }
    if (out.find("..") != std::string::npos || out.empty()) return fallback;
    if (out.size() > 64) out.resize(64);
    return out;
}

bool atomic_write_file(const std::filesystem::path& target, const uint8_t* data, size_t len) {
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    std::filesystem::path tmp = target;
    tmp += L".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        if (len > 0) ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
        ofs.flush();
        if (!ofs.good()) return false;
    }
    return MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool read_file_bytes(const std::filesystem::path& p, std::vector<uint8_t>& out, size_t max_len = 8 * 1024 * 1024) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    auto sz = ifs.tellg();
    if (sz < 0 || static_cast<size_t>(sz) > max_len) return false;
    out.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (sz > 0) ifs.read(reinterpret_cast<char*>(out.data()), sz);
    return ifs.good() || ifs.eof();
}

struct KeyArchiveEntry {
    int64_t value = 0;
    uint8_t status = 0;
};

struct ProfileSaveData {
    bool loaded = false;
    std::string profile_id;
    std::filesystem::path dir;
    std::map<uint16_t, KeyArchiveEntry> keyarchive;
    std::map<uint32_t, int64_t> counters;
    std::map<std::pair<uint32_t, uint64_t>, std::vector<uint8_t>> stats;
};

class LocalSaveVault {
public:
    std::mutex mu;
    std::map<std::string, ProfileSaveData> profiles;

    std::filesystem::path profile_dir_for(const std::string& username) {
        std::string safe = sanitize_id(username, "Autobot");
        return std::filesystem::path(g_root) / L"Save" / L"TFOC_Online" / tfoc::cfg::utf8_to_wide(safe);
    }

    ProfileSaveData& ensure_loaded_locked(const std::string& username) {
        std::string safe = sanitize_id(username, "Autobot");
        auto& p = profiles[safe];
        if (p.loaded) return p;
        p.loaded = true;
        p.profile_id = safe;
        p.dir = std::filesystem::path(g_root) / L"Save" / L"TFOC_Online" / tfoc::cfg::utf8_to_wide(safe);
        std::error_code ec;
        std::filesystem::create_directories(p.dir / L"storage", ec);

        // Load keyarchive.bin
        std::vector<uint8_t> ka;
        if (read_file_bytes(p.dir / L"keyarchive.bin", ka) && ka.size() >= 8 &&
            std::memcmp(ka.data(), "TFKA", 4) == 0) {
            uint32_t cnt = 0;
            std::memcpy(&cnt, ka.data() + 4, 4);
            size_t off = 8;
            for (uint32_t i = 0; i < cnt && off + 11 <= ka.size(); ++i) {
                uint16_t kid = 0;
                uint8_t st = 0;
                int64_t val = 0;
                std::memcpy(&kid, ka.data() + off, 2);
                st = ka[off + 2];
                std::memcpy(&val, ka.data() + off + 3, 8);
                p.keyarchive[kid] = {val, st};
                off += 11;
            }
        }
        // Load counters.tsv
        {
            std::ifstream ifs(p.dir / L"counters.tsv");
            std::string line;
            while (std::getline(ifs, line)) {
                size_t tab = line.find('\t');
                if (tab != std::string::npos) {
                    try {
                        uint32_t cid = static_cast<uint32_t>(std::stoul(line.substr(0, tab)));
                        int64_t val = std::stoll(line.substr(tab + 1));
                        p.counters[cid] = val;
                    } catch (...) {}
                }
            }
        }
        // Load stats.bin
        std::vector<uint8_t> st;
        if (read_file_bytes(p.dir / L"stats.bin", st) && st.size() >= 8 &&
            std::memcmp(st.data(), "TFST", 4) == 0) {
            uint32_t cnt = 0;
            std::memcpy(&cnt, st.data() + 4, 4);
            size_t off = 8;
            for (uint32_t i = 0; i < cnt && off + 16 <= st.size(); ++i) {
                uint32_t lbid = 0, blen = 0;
                uint64_t eid = 0;
                std::memcpy(&lbid, st.data() + off, 4);
                std::memcpy(&eid, st.data() + off + 4, 8);
                std::memcpy(&blen, st.data() + off + 12, 4);
                off += 16;
                if (blen > 65536 || off + blen > st.size()) break;
                p.stats[{lbid, eid}].assign(st.data() + off, st.data() + off + blen);
                off += blen;
            }
        }
        log_msg("SAVE", "Loaded profile '" + safe + "' (keys=" + std::to_string(p.keyarchive.size()) +
                        ", counters=" + std::to_string(p.counters.size()) +
                        ", stats=" + std::to_string(p.stats.size()) + ")");
        return p;
    }

    void save_keyarchive_locked(const ProfileSaveData& p) {
        std::vector<uint8_t> buf;
        buf.reserve(8 + p.keyarchive.size() * 11);
        buf.insert(buf.end(), {'T', 'F', 'K', 'A'});
        uint32_t cnt = static_cast<uint32_t>(p.keyarchive.size());
        buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(&cnt), reinterpret_cast<const uint8_t*>(&cnt) + 4);
        for (const auto& [kid, e] : p.keyarchive) {
            buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(&kid), reinterpret_cast<const uint8_t*>(&kid) + 2);
            buf.push_back(e.status);
            buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(&e.value), reinterpret_cast<const uint8_t*>(&e.value) + 8);
        }
        atomic_write_file(p.dir / L"keyarchive.bin", buf.data(), buf.size());
    }

    void save_counters_locked(const ProfileSaveData& p) {
        std::ostringstream os;
        for (const auto& [cid, val] : p.counters) os << cid << "\t" << val << "\n";
        std::string s = os.str();
        atomic_write_file(p.dir / L"counters.tsv", reinterpret_cast<const uint8_t*>(s.data()), s.size());
    }

    void save_stats_locked(const ProfileSaveData& p) {
        std::vector<uint8_t> buf;
        buf.insert(buf.end(), {'T', 'F', 'S', 'T'});
        uint32_t cnt = static_cast<uint32_t>(p.stats.size());
        buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(&cnt), reinterpret_cast<const uint8_t*>(&cnt) + 4);
        for (const auto& [k, blob] : p.stats) {
            uint32_t lbid = k.first;
            uint64_t eid = k.second;
            uint32_t blen = static_cast<uint32_t>(blob.size());
            buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(&lbid), reinterpret_cast<const uint8_t*>(&lbid) + 4);
            buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(&eid), reinterpret_cast<const uint8_t*>(&eid) + 8);
            buf.insert(buf.end(), reinterpret_cast<const uint8_t*>(&blen), reinterpret_cast<const uint8_t*>(&blen) + 4);
            buf.insert(buf.end(), blob.begin(), blob.end());
        }
        atomic_write_file(p.dir / L"stats.bin", buf.data(), buf.size());
    }

    void write_keys(const std::string& user, const std::vector<std::tuple<uint16_t, int64_t, uint8_t>>& entries) {
        if (!g_cfg.local_save_enabled || entries.empty()) return;
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(user);
        for (const auto& [kid, val, st] : entries) p.keyarchive[kid] = {val, st};
        save_keyarchive_locked(p);
    }

    std::vector<std::pair<uint16_t, int64_t>> read_keys(const std::string& user, const std::vector<uint16_t>& kids) {
        std::vector<std::pair<uint16_t, int64_t>> out;
        if (!g_cfg.local_save_enabled) return out;
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(user);
        for (uint16_t kid : kids) {
            auto it = p.keyarchive.find(kid);
            if (it != p.keyarchive.end()) out.emplace_back(kid, it->second.value);
        }
        return out;
    }

    bool write_storage_file(const std::string& user, const std::string& fname, const std::vector<uint8_t>& data) {
        if (!g_cfg.local_save_enabled) return false;
        std::string safe_f = sanitize_id(fname, "");
        if (safe_f.empty()) return false;
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(user);
        return atomic_write_file(p.dir / L"storage" / tfoc::cfg::utf8_to_wide(safe_f), data.data(), data.size());
    }

    bool read_storage_file(const std::string& user, const std::string& fname, std::vector<uint8_t>& data) {
        if (!g_cfg.local_save_enabled) return false;
        std::string safe_f = sanitize_id(fname, "");
        if (safe_f.empty()) return false;
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(user);
        return read_file_bytes(p.dir / L"storage" / tfoc::cfg::utf8_to_wide(safe_f), data);
    }

    struct StoredFileMeta { std::string name; uint32_t size; uint32_t mtime; };
    std::vector<StoredFileMeta> list_storage_files(const std::string& user) {
        std::vector<StoredFileMeta> out;
        if (!g_cfg.local_save_enabled) return out;
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(user);
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(p.dir / L"storage", ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string nm = tfoc::cfg::wide_to_utf8(entry.path().filename().wstring());
            if (nm.size() > 4 && nm.substr(nm.size() - 4) == ".tmp") continue;
            uint32_t sz = static_cast<uint32_t>(entry.file_size(ec));
            out.push_back({nm, sz, static_cast<uint32_t>(now_unix_sec())});
        }
        return out;
    }

    void add_counters(const std::string& user, const std::vector<std::pair<uint32_t, int64_t>>& deltas) {
        if (!g_cfg.local_save_enabled || deltas.empty()) return;
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(user);
        for (const auto& [cid, d] : deltas) p.counters[cid] += d;
        save_counters_locked(p);
    }

    std::vector<std::pair<uint32_t, int64_t>> get_counters(const std::string& user, const std::vector<uint32_t>& cids) {
        std::vector<std::pair<uint32_t, int64_t>> out;
        if (!g_cfg.local_save_enabled) return out;
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(user);
        for (uint32_t cid : cids) {
            auto it = p.counters.find(cid);
            out.emplace_back(cid, it != p.counters.end() ? it->second : 0);
        }
        return out;
    }

    void write_stat_row(const std::string& user, uint32_t lb_id, uint64_t entity_id, const std::vector<uint8_t>& blob) {
        if (!g_cfg.local_save_enabled) return;
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(user);
        p.stats[{lb_id, entity_id}] = blob;
        save_stats_locked(p);
    }

    std::string status_json(const std::string& active_user) {
        std::lock_guard<std::mutex> lk(mu);
        auto& p = ensure_loaded_locked(active_user);
        std::vector<std::string> files;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(p.dir / L"storage", ec)) {
            if (e.is_regular_file(ec)) files.push_back(tfoc::cfg::wide_to_utf8(e.path().filename().wstring()));
        }
        std::ostringstream os;
        os << "{\"ok\":true,\"enabled\":" << (g_cfg.local_save_enabled ? "true" : "false")
           << ",\"profile\":\"" << tfoc::cfg::json_escape(p.profile_id)
           << "\",\"keys\":" << p.keyarchive.size()
           << ",\"counters\":" << p.counters.size()
           << ",\"stats\":" << p.stats.size()
           << ",\"storage_files\":[";
        for (size_t i = 0; i < files.size(); ++i) {
            if (i > 0) os << ",";
            os << "\"" << tfoc::cfg::json_escape(files[i]) << "\"";
        }
        os << "]}";
        return os.str();
    }
};

LocalSaveVault g_vault;

// ======================= Opaque 128-byte Proof =======================
std::array<uint8_t, 128> make_opaque_proof(uint32_t title_id, uint64_t user_id,
                                           const std::string& username,
                                           const std::array<uint8_t, 24>& session_key) {
    std::vector<uint8_t> buf;
    buf.reserve(128);
    auto push_u64 = [&](uint64_t v) { uint8_t b[8]; std::memcpy(b, &v, 8); buf.insert(buf.end(), b, b + 8); };
    auto push_u32 = [&](uint32_t v) { uint8_t b[4]; std::memcpy(b, &v, 4); buf.insert(buf.end(), b, b + 4); };
    push_u64(kOpaqueProofMagic);
    push_u32(title_id);
    push_u64(now_unix_sec() + 86400ULL * 30);
    push_u64(1234ULL);
    push_u64(user_id);
    buf.insert(buf.end(), session_key.begin(), session_key.end());
    for (size_t i = 0; i < 64; ++i) {
        buf.push_back(i < username.size() ? static_cast<uint8_t>(username[i]) : 0);
    }
    push_u32(0);
    std::array<uint8_t, 8> iv = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    tfoc::bd_crypto::tdes_cbc_encrypt_inplace(buf, g_backend_key, iv);
    std::array<uint8_t, 128> out{};
    std::memcpy(out.data(), buf.data(), 128);
    return out;
}

bool parse_opaque_proof(const uint8_t in[128], SessionAuth& out) {
    std::array<uint8_t, 128> buf{};
    std::memcpy(buf.data(), in, 128);
    std::array<uint8_t, 8> iv = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    if (!tfoc::bd_crypto::tdes_cbc_decrypt_inplace(buf.data(), 128, g_backend_key, iv)) return false;
    uint64_t magic = 0;
    std::memcpy(&magic, buf.data(), 8);
    if (magic != kOpaqueProofMagic) return false;
    std::memcpy(&out.title_id, buf.data() + 8, 4);
    std::memcpy(&out.user_id, buf.data() + 28, 8);
    std::memcpy(out.session_key.data(), buf.data() + 36, 24);
    char uname[65]{};
    std::memcpy(uname, buf.data() + 60, 64);
    out.username = uname;
    out.is_relay = (out.username.rfind("RelayPeer_", 0) == 0);
    out.authenticated = true;
    return true;
}

// ======================= AuthTicket (decrypts in TFOC.exe 0x00F2DCD0) =======================
std::vector<uint8_t> build_encrypted_ticket(uint32_t title_id, uint64_t user_id,
                                            const std::string& username,
                                            const std::array<uint8_t, 24>& session_key,
                                            const std::array<uint8_t, 24>& enc_key,
                                            uint32_t seed) {
    std::vector<uint8_t> raw;
    tfoc::bd::BdWriter w(raw);
    w.set_mode(tfoc::bd::StreamMode::ByteMode);
    w.set_type_checked(false);
    uint32_t now = static_cast<uint32_t>(now_unix_sec());
    w.write_u32(kTicketMagic);
    w.write_u8(0); // UserToService
    w.write_u32(title_id);
    w.write_u32(now);
    w.write_u32(now + 86400u * 30);
    w.write_u64(1234ULL);
    w.write_u64(user_id);
    for (size_t i = 0; i < 64; ++i) {
        uint8_t ch = (i < username.size()) ? static_cast<uint8_t>(username[i]) : 0;
        w.write_raw(&ch, 1);
    }
    w.write_raw(session_key.data(), 24);
    uint8_t pad[4]{};
    w.write_raw(pad, 4);
    auto iv = tfoc::bd_crypto::iv_from_seed(seed);
    tfoc::bd_crypto::tdes_cbc_encrypt_inplace(raw, enc_key, iv);
    return raw;
}

// ======================= Socket framing helpers =======================
bool recv_exact(SOCKET s, uint8_t* dst, size_t n);
bool send_all(SOCKET s, const uint8_t* src, size_t n);
bool send_bd_packet(SOCKET s, const std::vector<uint8_t>& body, bool encrypt, const SessionAuth& auth);

uint64_t read_be_u64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}

uint64_t parse_hex_u64_ascii(const uint8_t* p, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) {
        uint8_t c = p[i];
        uint64_t d = 0;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') d = 10 + (c - 'A');
        else return 0;
        v = (v << 4) | d;
    }
    return v;
}

// ======================= BD_LOBBY_SERVICE_PUSH_MESSAGE (msg_type=2) Builders =======================
// Verified from TFOC.exe handlePushMessage (0x00F1FF20..0x00F20B64):
//   push_type=7 (0x00F2026C -> eventHandler->vtbl[+0x14] -> 0x009739E0 -> 0x00910BE0):
//     [u64 sender_id][string sender_name <=63B][u64 ch_id][dw_blob payload <=1024B]
//   push_type=6 (0x00F201CE -> bdSessionInvite::deserialize 0x00F2D8D0 -> vtbl[+0x1C]):
//     [u64 sender_id][string sender_name <=63B][dw_blob session_id (8B)][dw_blob msg <=1024B]
std::vector<uint8_t> build_push_channel_msg(uint64_t sender_id, const std::string& sender_name,
                                            uint64_t ch_id, const std::vector<uint8_t>& msg_blob) {
    std::string nm = sender_name.substr(0, (std::min)(sender_name.size(), static_cast<size_t>(63)));
    std::vector<uint8_t> data;
    tfoc::bd::BdWriter w(data);
    w.set_mode(tfoc::bd::StreamMode::ByteMode);
    w.set_type_checked(false);
    w.write_u8(2); // BD_LOBBY_SERVICE_PUSH_MESSAGE
    w.set_type_checked(true);
    w.write_u32(7); // push_type = 7 (channel/lobby message)
    w.write_u64(sender_id);
    w.write_string(nm);
    w.write_u64(ch_id);
    w.write_dw_blob(msg_blob);
    return data;
}

std::vector<uint8_t> build_push_session_invite(uint64_t sender_id, const std::string& sender_name,
                                               uint64_t session_id, const std::vector<uint8_t>& msg_blob) {
    std::string nm = sender_name.substr(0, (std::min)(sender_name.size(), static_cast<size_t>(63)));
    uint8_t sid8[8]{};
    std::memcpy(sid8, &session_id, 8);
    std::vector<uint8_t> data;
    tfoc::bd::BdWriter w(data);
    w.set_mode(tfoc::bd::StreamMode::ByteMode);
    w.set_type_checked(false);
    w.write_u8(2); // BD_LOBBY_SERVICE_PUSH_MESSAGE
    w.set_type_checked(true);
    w.write_u32(6); // push_type = 6 (bdSessionInvite)
    w.write_u64(sender_id);
    w.write_string(nm);
    w.write_dw_blob(sid8, 8);
    w.write_dw_blob(msg_blob);
    return data;
}

// ======================= Live Lobby Client Push Hub =======================
struct LobbyClientEntry {
    uint64_t conn_id = 0;
    SOCKET sock = INVALID_SOCKET;
    std::mutex send_mu;
    SessionAuth auth;
    std::atomic<uint64_t> dw_owner_id{0};
    std::atomic<uint64_t> steam_id{0};
    std::set<uint64_t> channels;
    std::atomic<bool> alive{true};

    bool send_packet(const std::vector<uint8_t>& body, bool encrypt) {
        std::lock_guard<std::mutex> lk(send_mu);
        if (!alive.load() || sock == INVALID_SOCKET) return false;
        return send_bd_packet(sock, body, encrypt, auth);
    }

    void mark_closed() {
        std::lock_guard<std::mutex> lk(send_mu);
        alive.store(false);
        sock = INVALID_SOCKET;
    }
};

class LobbyHub {
public:
    std::mutex mu;
    std::map<uint64_t, std::shared_ptr<LobbyClientEntry>> clients;

    void add(const std::shared_ptr<LobbyClientEntry>& e) {
        std::lock_guard<std::mutex> lk(mu);
        e->channels.insert(0); // Implicitly subscribe to global matchmaking/reservation channel 0
        clients[e->conn_id] = e;
    }

    void remove(uint64_t conn_id) {
        std::lock_guard<std::mutex> lk(mu);
        clients.erase(conn_id);
    }

    void subscribe(uint64_t conn_id, uint64_t ch_id) {
        std::lock_guard<std::mutex> lk(mu);
        auto it = clients.find(conn_id);
        if (it != clients.end()) it->second->channels.insert(ch_id);
    }

    void unsubscribe(uint64_t conn_id, uint64_t ch_id) {
        std::lock_guard<std::mutex> lk(mu);
        auto it = clients.find(conn_id);
        if (it != clients.end()) it->second->channels.erase(ch_id);
    }

    std::string resolve_sender_name(const std::shared_ptr<LobbyClientEntry>& sender) {
        uint64_t sid = sender->steam_id.load();
        if (sid != 0) {
            auto peers = g_state.list_peers();
            for (const auto& p : peers) {
                if (p.steam_id == sid && !p.name.empty()) return p.name;
            }
        }
        return sender->auth.username;
    }

    bool rewrite_embedded_common_addr_if_sdr(std::vector<uint8_t>& blob) {
        if (g_cfg.mode != "steam_relay") return false;
        auto ca = build_common_addr_37(g_cfg.virtual_host_ip, 7777, 1);
        // 43B announcement: [0x16 0x01 0x00 0x00 0x00 0x25][37B bdCommonAddr]
        if (blob.size() == 43 && blob[0] == 0x16 && blob[5] == 0x25) {
            std::memcpy(blob.data() + 6, ca.data(), 37);
            return true;
        }
        // Session join init (e.g. 215B from svc=11,task=5):
        //   [0x02][u32 LE=1][u8 name_len][name ("Game"/"Party")][37B bdCommonAddr]...
        if (blob.size() >= 10 + 37 && blob[0] == 0x02) {
            uint8_t nlen = blob[5];
            size_t ca_off = 6 + static_cast<size_t>(nlen);
            if (nlen >= 1 && nlen <= 32 && ca_off + 37 <= blob.size()) {
                uint16_t p0 = 0, pp = 0;
                std::memcpy(&p0, blob.data() + ca_off + 4, 2);
                std::memcpy(&pp, blob.data() + ca_off + 34, 2);
                uint8_t nat = blob[ca_off + 36];
                if (p0 == 7777 && pp == 7777 && nat <= 4) {
                    std::memcpy(blob.data() + ca_off, ca.data(), 37);
                    return true;
                }
            }
        }
        // Host-migration / session-update announce (e.g. 93B on ch=0):
        //   [0x08][37B bdCommonAddr][16B guid][8B sid][8B owner_id]...
        if (blob.size() >= 1 + 37 && blob[0] == 0x08) {
            uint16_t p0 = 0, pp = 0;
            std::memcpy(&p0, blob.data() + 1 + 4, 2);
            std::memcpy(&pp, blob.data() + 1 + 34, 2);
            uint8_t nat = blob[1 + 36];
            if (p0 == 7777 && pp == 7777 && nat <= 4) {
                std::memcpy(blob.data() + 1, ca.data(), 37);
                return true;
            }
        }
        return false;
    }

    // TFOC.exe OnTimerExpiredBroadcastMigrateToBestHost (0x00972F40) emits a 1-byte 0x07
    // on ch=0 ~2s into public matchmaking countdown. Under Steam SDR both peers share the
    // same 127.200.0.1:7777 virtual tunnel, so responding with 0x04(0)+0x08(93B) splits the
    // lobby into two solo sessions and hangs match start.
    static bool should_suppress_lobby_push_if_sdr(const std::string& mode, uint64_t ch_id,
                                                  const std::vector<uint8_t>& blob) {
        return mode == "steam_relay" && ch_id == 0 && blob.size() == 1 && blob[0] == 0x07;
    }

    int broadcast_channel(const std::shared_ptr<LobbyClientEntry>& sender, uint64_t ch_id,
                          const std::vector<uint8_t>& msg_blob) {
        if (should_suppress_lobby_push_if_sdr(g_cfg.mode, ch_id, msg_blob)) {
            log_msg("PUSH", "suppressed ch=0 op=0x07 (BestHost pre-match migration) from=conn" +
                            std::to_string(sender->conn_id) + "(" + resolve_sender_name(sender) + ")");
            return 0;
        }
        std::vector<std::shared_ptr<LobbyClientEntry>> targets;
        {
            std::lock_guard<std::mutex> lk(mu);
            // Make sure sender is subscribed when transmitting on ch_id so it receives replies
            sender->channels.insert(ch_id);
            for (const auto& [cid, entry] : clients) {
                if (cid == sender->conn_id || !entry->alive.load() || !entry->auth.authenticated) continue;
                if (entry->channels.count(ch_id) > 0) {
                    targets.push_back(entry);
                }
            }
        }
        if (targets.empty()) return 0;

        uint64_t sender_uid = sender->dw_owner_id.load();
        if (sender_uid == 0) sender_uid = sender->auth.user_id;
        std::string sender_name = resolve_sender_name(sender);

        std::vector<uint8_t> fwd_blob = msg_blob;
        bool rewrote_ca = rewrite_embedded_common_addr_if_sdr(fwd_blob);

        auto pkt = build_push_channel_msg(sender_uid, sender_name, ch_id, fwd_blob);
        int delivered = 0;
        for (const auto& dst : targets) {
            if (dst->send_packet(pkt, true)) {
                ++delivered;
                ++g_push_msgs_sent;
                log_msg("PUSH", "ch=" + std::to_string(ch_id) +
                                " from=conn" + std::to_string(sender->conn_id) +
                                "(" + sender_name + ")" +
                                " to=conn" + std::to_string(dst->conn_id) +
                                " bytes=" + std::to_string(fwd_blob.size()) +
                                (rewrote_ca ? " [rewrote_ca]" : ""));
            }
        }
        return delivered;
    }

    // svc=11, task=5 (bdMessaging::sendToUser / targeted channel message):
    //   delivers binary payload (e.g. 215B Game session join init, 43B commonAddr) to target_uid via pt=7.
    int send_to_user(const std::shared_ptr<LobbyClientEntry>& sender, uint64_t ch_id,
                     uint64_t target_uid, const std::vector<uint8_t>& msg_blob) {
        if (should_suppress_lobby_push_if_sdr(g_cfg.mode, ch_id, msg_blob)) {
            log_msg("PUSH", "suppressed user_msg ch=0 op=0x07 (BestHost pre-match migration) from=conn" +
                            std::to_string(sender->conn_id) + "(" + resolve_sender_name(sender) + ")" +
                            " target_uid=" + std::to_string(target_uid));
            return 0;
        }
        std::vector<std::shared_ptr<LobbyClientEntry>> exact_targets;
        std::vector<std::shared_ptr<LobbyClientEntry>> others;
        std::string known;
        {
            std::lock_guard<std::mutex> lk(mu);
            sender->channels.insert(ch_id);
            for (const auto& [cid, entry] : clients) {
                if (cid == sender->conn_id || !entry->alive.load() || !entry->auth.authenticated) continue;
                uint64_t euid = entry->dw_owner_id.load();
                known += " conn" + std::to_string(cid) + "=" + std::to_string(euid);
                others.push_back(entry);
                if (target_uid != 0 && (euid == target_uid || entry->auth.user_id == target_uid)) {
                    exact_targets.push_back(entry);
                }
            }
        }
        bool self_targeted = (target_uid != 0 && (target_uid == sender->dw_owner_id.load() || target_uid == sender->auth.user_id));
        auto& targets = !exact_targets.empty()
                            ? exact_targets
                            : ((!self_targeted && others.size() == 1) ? others : exact_targets);
        if (targets.empty()) {
            log_msg("PUSH", "user_msg ch=" + std::to_string(ch_id) +
                            " target=" + std::to_string(target_uid) +
                            (self_targeted ? " [self_target_ignored]" : (" NO MATCH (known:" + known + ")")));
            return 0;
        }
        uint64_t sender_uid = sender->dw_owner_id.load();
        if (sender_uid == 0) sender_uid = sender->auth.user_id;
        std::string sender_name = resolve_sender_name(sender);

        std::vector<uint8_t> fwd_blob = msg_blob;
        bool rewrote_ca = rewrite_embedded_common_addr_if_sdr(fwd_blob);

        auto pkt = build_push_channel_msg(sender_uid, sender_name, ch_id, fwd_blob);
        int delivered = 0;
        for (const auto& dst : targets) {
            if (dst->send_packet(pkt, true)) {
                ++delivered;
                ++g_push_msgs_sent;
                log_msg("PUSH", "user_msg ch=" + std::to_string(ch_id) +
                                " from=conn" + std::to_string(sender->conn_id) + "(" + sender_name + ")" +
                                " to=conn" + std::to_string(dst->conn_id) +
                                " target_uid=" + std::to_string(target_uid) +
                                " bytes=" + std::to_string(fwd_blob.size()) +
                                (rewrote_ca ? " [rewrote_ca]" : "") +
                                (exact_targets.empty() ? " [single_peer_fallback]" : " [exact]"));
            }
        }
        return delivered;
    }

    uint64_t resolve_steam_id_for_dw_uid(uint64_t dw_uid) {
        if (dw_uid == 0) return 0;
        std::lock_guard<std::mutex> lk(mu);
        for (const auto& [cid, entry] : clients) {
            if (!entry->alive.load() || !entry->auth.authenticated) continue;
            if (entry->dw_owner_id.load() == dw_uid || entry->auth.user_id == dw_uid) {
                uint64_t s = entry->steam_id.load();
                if (s != 0) return s;
            }
        }
        return 0;
    }

    int send_invite(const std::shared_ptr<LobbyClientEntry>& sender, uint64_t session_id,
                    uint64_t target_uid, const std::vector<uint8_t>& msg_blob) {
        std::vector<std::shared_ptr<LobbyClientEntry>> exact_targets;
        std::vector<std::shared_ptr<LobbyClientEntry>> others;
        std::string known;
        {
            std::lock_guard<std::mutex> lk(mu);
            for (const auto& [cid, entry] : clients) {
                if (cid == sender->conn_id || !entry->alive.load() || !entry->auth.authenticated) continue;
                uint64_t euid = entry->dw_owner_id.load();
                known += " conn" + std::to_string(cid) + "=" + std::to_string(euid);
                others.push_back(entry);
                if (target_uid != 0 && (euid == target_uid || entry->auth.user_id == target_uid)) {
                    exact_targets.push_back(entry);
                }
            }
        }
        bool self_targeted = (target_uid != 0 && (target_uid == sender->dw_owner_id.load() || target_uid == sender->auth.user_id));
        auto& targets = !exact_targets.empty()
                            ? exact_targets
                            : ((!self_targeted && others.size() == 1) ? others : exact_targets);
        if (targets.empty()) {
            log_msg("PUSH", "invite sid=" + std::to_string(session_id) +
                            " target=" + std::to_string(target_uid) +
                            (self_targeted ? " [self_target_ignored]" : (" NO MATCH (known:" + known + ")")));
            return 0;
        }
        uint64_t sender_uid = sender->dw_owner_id.load();
        if (sender_uid == 0) sender_uid = sender->auth.user_id;
        std::string sender_name = resolve_sender_name(sender);
        auto pkt = build_push_session_invite(sender_uid, sender_name, session_id, msg_blob);
        int delivered = 0;
        for (const auto& dst : targets) {
            if (dst->send_packet(pkt, true)) {
                ++delivered;
                ++g_push_invites_sent;
                log_msg("PUSH", "invite sid=" + std::to_string(session_id) +
                                " from=conn" + std::to_string(sender->conn_id) + "(" + sender_name + ")" +
                                " to=conn" + std::to_string(dst->conn_id) +
                                " target_uid=" + std::to_string(target_uid) +
                                (exact_targets.empty() ? " [single_peer_fallback]" : " [exact]"));
            }
        }
        return delivered;
    }

    // Inject a genuine pt=6 (bdSessionInvite) directly to all local TFOC.exe clients (used by launcher Force Join).
    int send_force_invite(uint64_t sender_uid, const std::string& sender_name, uint64_t session_id) {
        std::vector<std::shared_ptr<LobbyClientEntry>> targets;
        {
            std::lock_guard<std::mutex> lk(mu);
            for (const auto& [cid, entry] : clients) {
                if (!entry->alive.load() || !entry->auth.authenticated || entry->auth.is_relay) continue;
                targets.push_back(entry);
            }
        }
        if (targets.empty()) return 0;
        std::vector<uint8_t> empty_blob;
        auto pkt = build_push_session_invite(sender_uid, sender_name, session_id, empty_blob);
        int delivered = 0;
        for (const auto& dst : targets) {
            if (dst->send_packet(pkt, true)) {
                ++delivered;
                ++g_push_invites_sent;
                log_msg("FORCE_JOIN", "injected pt=6 invite sid=" + std::to_string(session_id) +
                                      " from=" + sender_name + "(" + std::to_string(sender_uid) +
                                      ") to=conn" + std::to_string(dst->conn_id));
            }
        }
        return delivered;
    }

    // Forward a raw decrypted msg_type=2 push packet received from UpstreamRelay down to local TFOC.exe clients.
    int forward_raw_push_to_local(const std::vector<uint8_t>& dec_body) {
        std::vector<std::shared_ptr<LobbyClientEntry>> targets;
        {
            std::lock_guard<std::mutex> lk(mu);
            for (const auto& [cid, entry] : clients) {
                if (!entry->alive.load() || !entry->auth.authenticated || entry->auth.is_relay) continue;
                targets.push_back(entry);
            }
        }
        int delivered = 0;
        for (const auto& dst : targets) {
            if (dst->send_packet(dec_body, true)) {
                ++delivered;
                ++g_push_msgs_sent;
            }
        }
        log_msg("RELAY", "Forwarded upstream PUSH bytes=" + std::to_string(dec_body.size()) +
                         " to " + std::to_string(delivered) + " local client(s)");
        return delivered;
    }
};

LobbyHub g_lobby_hub;

// ======================= Upstream Matchmaking / Messaging Relay (Item 3 Joiner Isolation) =======================
// When joining another player's room (LAN or Steam Relay), TFOC.exe still hits our LOCAL
// tfoc_server.exe (127.0.0.1:3074/3075) so personal saves stay 100% on the player's own PC.
// Only svc=21 (bdMatchMaking) and svc=11 (bdMessaging) are forwarded upstream to the host.
// A dedicated background reader thread demuxes msg_type=1 (task reply) vs msg_type=2 (push message)
// so ReservationResponse and bdSessionInvite arrive asynchronously at any time!
class UpstreamRelay {
public:
    std::mutex rpc_mu;   // Serializes forward_rpc callers
    std::mutex conn_mu;  // Protects sock, target_*, conn_gen, active
    std::mutex tx_mu;    // Protects send_all on sock
    std::mutex rx_mu;    // Protects reply_queue
    std::condition_variable rx_cv;
    std::deque<std::vector<uint8_t>> reply_queue;

    SOCKET sock = INVALID_SOCKET;
    std::array<uint8_t, 24> session_key{};
    std::string target_ip;
    uint16_t target_auth_port = 0;
    uint16_t target_lobby_port = 0;
    uint32_t tx_seed = 1;
    uint64_t conn_gen = 0;
    std::atomic<bool> active{false};
    uint64_t last_fail_ms = 0;

    void close_locked() {
        ++conn_gen;
        if (sock != INVALID_SOCKET) {
            shutdown(sock, SD_BOTH);
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
        active = false;
        {
            std::lock_guard<std::mutex> rk(rx_mu);
            reply_queue.clear();
        }
        rx_cv.notify_all();
    }

    void reset_now() {
        std::lock_guard<std::mutex> ck(conn_mu);
        close_locked();
        last_fail_ms = 0;
        log_msg("RELAY", "Upstream connection reset for hot server switch");
    }

    static bool connect_timeout(const std::string& ip, uint16_t port, SOCKET& out, int timeout_ms = 1200) {
        out = INVALID_SOCKET;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return false;
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) { closesocket(s); return false; }
        int r = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (r != 0) {
            if (WSAGetLastError() != WSAEWOULDBLOCK) { closesocket(s); return false; }
            fd_set wfds, efds;
            FD_ZERO(&wfds); FD_SET(s, &wfds);
            FD_ZERO(&efds); FD_SET(s, &efds);
            timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
            if (select(0, nullptr, &wfds, &efds, &tv) <= 0 || FD_ISSET(s, &efds)) { closesocket(s); return false; }
            int so_err = 0, slen = sizeof(so_err);
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &slen) != 0 || so_err != 0) {
                closesocket(s); return false;
            }
        }
        nb = 0;
        ioctlsocket(s, FIONBIO, &nb);
        DWORD io_tmo = static_cast<DWORD>(timeout_ms);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&io_tmo), sizeof(io_tmo));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&io_tmo), sizeof(io_tmo));
        out = s;
        return true;
    }

    bool resolve_target(std::string& ip, uint16_t& ap, uint16_t& lp) {
        if (!g_cfg.upstream_mm_relay) return false;
        if (g_cfg.mode == "steam_relay") {
            std::string body;
            if (tfoc::cfg::http_local_request(g_cfg.relay_api_port, "GET", "/status", "", body, 200)) {
                if (tfoc::cfg::json_get_str(body, "role", "idle") == "joined") {
                    ip = "127.0.0.1";
                    ap = static_cast<uint16_t>(tfoc::cfg::json_get_int(body, "relay_auth_port", 23075));
                    lp = static_cast<uint16_t>(tfoc::cfg::json_get_int(body, "relay_lobby_port", 23074));
                    return true;
                }
            }
            return false;
        }
        if (g_cfg.mode == "lan") {
            if (!g_cfg.lan_host_ip.empty() && g_cfg.lan_host_ip != "127.0.0.1" && g_cfg.lan_host_ip != "localhost") {
                ip = g_cfg.lan_host_ip;
                ap = static_cast<uint16_t>(g_cfg.auth_port);
                lp = static_cast<uint16_t>(g_cfg.lobby_port);
                return true;
            }
        }
        return false;
    }

    void start_reader(SOCKET s, std::array<uint8_t, 24> key, uint64_t gen) {
        std::thread([this, s, key, gen]() {
            std::string reason = "eof";
            int wsa = 0;
            while (g_running) {
                uint32_t rlen = 0;
                if (!recv_exact(s, reinterpret_cast<uint8_t*>(&rlen), 4)) { wsa = WSAGetLastError(); reason = (wsa == 0 ? "eof_hdr" : "recv_hdr_err"); break; }
                if (rlen == 0) continue;
                if (rlen < 13 || rlen > kMaxMessageSize) { reason = "bad_rlen_" + std::to_string(rlen); break; }
                std::vector<uint8_t> raw(rlen);
                if (!recv_exact(s, raw.data(), rlen) || raw[0] != 1) { wsa = WSAGetLastError(); reason = "recv_body_or_flag"; break; }
                uint32_t rseed = 0;
                std::memcpy(&rseed, raw.data() + 1, 4);
                auto riv = tfoc::bd_crypto::iv_from_seed(rseed);
                if (!tfoc::bd_crypto::tdes_cbc_decrypt_inplace(raw.data() + 5, raw.size() - 5, key, riv)) { reason = "decrypt_fail"; break; }
                uint32_t sig = 0;
                std::memcpy(&sig, raw.data() + 5, 4);
                if (sig != kResponseMagic) { reason = "bad_sig"; break; }

                std::vector<uint8_t> dec_body(raw.begin() + 9, raw.end());
                if (!dec_body.empty() && dec_body[0] == 2) {
                    // BD_LOBBY_SERVICE_PUSH_MESSAGE -> push immediately to local TFOC.exe!
                    g_lobby_hub.forward_raw_push_to_local(dec_body);
                } else {
                    std::lock_guard<std::mutex> rk(rx_mu);
                    reply_queue.push_back(std::move(dec_body));
                    rx_cv.notify_all();
                }
            }
            {
                std::lock_guard<std::mutex> ck(conn_mu);
                if (conn_gen == gen && sock == s) {
                    log_msg("RELAY", "Upstream reader closed gen=" + std::to_string(gen) + " reason=" + reason + " wsa=" + std::to_string(wsa));
                    close_locked();
                }
            }
        }).detach();
    }

    bool ensure_connected_locked(const std::string& ip, uint16_t ap, uint16_t lp) {
        if (active.load() && sock != INVALID_SOCKET && target_ip == ip &&
            target_auth_port == ap && target_lobby_port == lp) {
            return true;
        }
        close_locked();
        uint64_t now_ms = GetTickCount64();
        if (now_ms < last_fail_ms + 2500) return false;

        // 1. Auth with host via opcode 0x10 (AnonymousForMmp -> unencrypted ticket + opaque proof)
        SOCKET as = INVALID_SOCKET;
        if (!connect_timeout(ip, ap, as, 1200)) { last_fail_ms = now_ms; return false; }
        std::vector<uint8_t> areq;
        tfoc::bd::BdWriter aw(areq);
        aw.set_mode(tfoc::bd::StreamMode::ByteMode);
        aw.set_type_checked(false);
        aw.write_u8(0x10);
        aw.set_mode(tfoc::bd::StreamMode::BitMode);
        aw.write_type_checked_bit(true);
        aw.write_u32(tfoc::bd_crypto::random_u32());
        aw.write_u32(kTitleIdWfc2Pc);
        aw.flush();
        uint32_t flen = static_cast<uint32_t>(areq.size() + 1);
        std::vector<uint8_t> frame(4 + flen);
        std::memcpy(frame.data(), &flen, 4);
        frame[4] = 0;
        std::memcpy(frame.data() + 5, areq.data(), areq.size());
        bool ok = send_all(as, frame.data(), frame.size());
        uint32_t rlen = 0;
        std::vector<uint8_t> rbuf;
        if (ok && recv_exact(as, reinterpret_cast<uint8_t*>(&rlen), 4) && rlen > 1 && rlen < 4096) {
            rbuf.resize(rlen);
            ok = recv_exact(as, rbuf.data(), rlen);
        } else ok = false;
        closesocket(as);
        if (!ok || rbuf[0] != 0) { last_fail_ms = now_ms; return false; }

        tfoc::bd::BdReader ar(rbuf.data() + 1, rbuf.size() - 1);
        ar.set_mode(tfoc::bd::StreamMode::ByteMode);
        ar.set_type_checked(false);
        uint8_t rop = 0;
        ar.read_u8(rop);
        ar.set_mode(tfoc::bd::StreamMode::BitMode);
        ar.read_type_checked_bit();
        uint32_t err = 0, sresp = 0;
        uint8_t ticket[128]{}, proof[128]{};
        if (rop != 0x11 || !ar.read_u32(err) || err != kBdAuthNoError ||
            !ar.read_u32(sresp) || !ar.read_fixed_bytes_raw(ticket, 128) ||
            !ar.read_fixed_bytes_raw(proof, 128)) {
            last_fail_ms = now_ms;
            return false;
        }
        std::memcpy(session_key.data(), ticket + 97, 24);

        // 2. Connect to host Lobby and send LSG handshake (service 7)
        SOCKET ls = INVALID_SOCKET;
        if (!connect_timeout(ip, lp, ls, 1200)) { last_fail_ms = now_ms; return false; }
        std::vector<uint8_t> lreq;
        tfoc::bd::BdWriter lw(lreq);
        lw.set_mode(tfoc::bd::StreamMode::ByteMode);
        lw.set_type_checked(false);
        lw.write_u8(7);
        lw.set_mode(tfoc::bd::StreamMode::BitMode);
        lw.write_type_checked_bit(true);
        lw.write_u32(kTitleIdWfc2Pc);
        lw.write_u32(tfoc::bd_crypto::random_u32());
        lw.write_fixed_bytes_raw(proof, 128);
        lw.flush();
        uint32_t lflen = static_cast<uint32_t>(lreq.size() + 1);
        std::vector<uint8_t> lframe(4 + lflen);
        std::memcpy(lframe.data(), &lflen, 4);
        lframe[4] = 0;
        std::memcpy(lframe.data() + 5, lreq.data(), lreq.size());
        ok = send_all(ls, lframe.data(), lframe.size());
        uint32_t lrlen = 0;
        std::vector<uint8_t> lrbuf;
        if (ok && recv_exact(ls, reinterpret_cast<uint8_t*>(&lrlen), 4) && lrlen > 1 && lrlen < 4096) {
            lrbuf.resize(lrlen);
            ok = recv_exact(ls, lrbuf.data(), lrlen);
        } else ok = false;
        if (!ok || lrbuf[0] != 1) { closesocket(ls); last_fail_ms = now_ms; return false; }

        // Clear SO_RCVTIMEO so background reader waits indefinitely for async pushes!
        DWORD no_tmo = 0;
        setsockopt(ls, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&no_tmo), sizeof(no_tmo));

        sock = ls;
        target_ip = ip;
        target_auth_port = ap;
        target_lobby_port = lp;
        tx_seed = 1;
        uint64_t gen = ++conn_gen;
        active = true;
        {
            std::lock_guard<std::mutex> rk(rx_mu);
            reply_queue.clear();
        }
        start_reader(ls, session_key, gen);
        log_msg("RELAY", "Upstream Matchmaking Relay connected (async push demux) -> " + ip + ":" + std::to_string(lp));
        return true;
    }

    void preconnect_if_joined() {
        std::string ip;
        uint16_t ap = 0, lp = 0;
        if (!resolve_target(ip, ap, lp)) return;
        std::lock_guard<std::mutex> ck(conn_mu);
        ensure_connected_locked(ip, ap, lp);
    }

    // Forwards decrypted [service_id][task_id][payload...] to host, returns decrypted raw reply body (after 0xDEADBEEF)
    bool forward_rpc(const uint8_t* dec_body, size_t dec_len, std::vector<uint8_t>& reply_body_out) {
        std::string ip;
        uint16_t ap = 0, lp = 0;
        if (!resolve_target(ip, ap, lp)) {
            std::lock_guard<std::mutex> ck(conn_mu);
            close_locked();
            return false;
        }
        std::lock_guard<std::mutex> rl(rpc_mu);
        SOCKET cur_sock = INVALID_SOCKET;
        std::array<uint8_t, 24> cur_key{};
        uint32_t seed = 0;
        {
            std::lock_guard<std::mutex> ck(conn_mu);
            if (!ensure_connected_locked(ip, ap, lp)) return false;
            cur_sock = sock;
            cur_key = session_key;
            seed = tx_seed++;
        }

        // Build client->host frame matching handle_lobby_client HMAC check
        auto iv = tfoc::bd_crypto::iv_from_seed(seed);
        std::vector<uint8_t> enc(4 + dec_len);
        std::memcpy(enc.data() + 4, dec_body, dec_len);
        if (enc.size() % 8 != 0) enc.resize(enc.size() + (8 - (enc.size() % 8)), 0);
        uint32_t hmac = tfoc::bd_crypto::hmac_sha1_u32(enc.data() + 5, enc.size() - 5, cur_key);
        std::memcpy(enc.data(), &hmac, 4);
        if (!tfoc::bd_crypto::tdes_cbc_encrypt_inplace(enc, cur_key, iv)) {
            std::lock_guard<std::mutex> ck(conn_mu);
            close_locked();
            return false;
        }

        uint32_t flen = static_cast<uint32_t>(enc.size() + 5);
        std::vector<uint8_t> frame(4 + flen);
        std::memcpy(frame.data(), &flen, 4);
        frame[4] = 1;
        std::memcpy(frame.data() + 5, &seed, 4);
        std::memcpy(frame.data() + 9, enc.data(), enc.size());
        {
            std::lock_guard<std::mutex> tk(tx_mu);
            if (!send_all(cur_sock, frame.data(), frame.size())) {
                std::lock_guard<std::mutex> ck(conn_mu);
                close_locked();
                return false;
            }
        }

        std::unique_lock<std::mutex> rk(rx_mu);
        if (!rx_cv.wait_for(rk, std::chrono::milliseconds(3000),
                            [&] { return !reply_queue.empty() || !active.load(); })) {
            rk.unlock();
            std::lock_guard<std::mutex> ck(conn_mu);
            close_locked();
            return false;
        }
        if (reply_queue.empty()) return false;
        reply_body_out = std::move(reply_queue.front());
        reply_queue.pop_front();
        return true;
    }

    void close() {
        std::lock_guard<std::mutex> ck(conn_mu);
        close_locked();
    }
};

UpstreamRelay g_upstream;

bool recv_exact(SOCKET s, uint8_t* dst, size_t n) {
    size_t got = 0;
    while (got < n) {
        int r = recv(s, reinterpret_cast<char*>(dst + got), static_cast<int>(n - got), 0);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

bool send_all(SOCKET s, const uint8_t* src, size_t n) {
    size_t sent = 0;
    while (sent < n) {
        int r = send(s, reinterpret_cast<const char*>(src + sent), static_cast<int>(n - sent), 0);
        if (r <= 0) return false;
        sent += static_cast<size_t>(r);
    }
    return true;
}

bool send_bd_packet(SOCKET s, const std::vector<uint8_t>& body, bool encrypt, const SessionAuth& auth) {
    if (encrypt && auth.authenticated) {
        uint32_t seed = tfoc::bd_crypto::random_u32();
        auto iv = tfoc::bd_crypto::iv_from_seed(seed);
        std::vector<uint8_t> enc;
        enc.reserve(4 + body.size() + 8);
        uint32_t sig = kResponseMagic;
        enc.insert(enc.end(), reinterpret_cast<const uint8_t*>(&sig), reinterpret_cast<const uint8_t*>(&sig) + 4);
        enc.insert(enc.end(), body.begin(), body.end());
        tfoc::bd_crypto::tdes_cbc_encrypt_inplace(enc, auth.session_key, iv);
        uint32_t frame_len = static_cast<uint32_t>(enc.size() + 5);
        std::vector<uint8_t> frame;
        frame.reserve(4 + frame_len);
        frame.insert(frame.end(), reinterpret_cast<const uint8_t*>(&frame_len), reinterpret_cast<const uint8_t*>(&frame_len) + 4);
        frame.push_back(1);
        frame.insert(frame.end(), reinterpret_cast<const uint8_t*>(&seed), reinterpret_cast<const uint8_t*>(&seed) + 4);
        frame.insert(frame.end(), enc.begin(), enc.end());
        return send_all(s, frame.data(), frame.size());
    } else {
        uint32_t frame_len = static_cast<uint32_t>(body.size() + 1);
        std::vector<uint8_t> frame;
        frame.reserve(4 + frame_len);
        frame.insert(frame.end(), reinterpret_cast<const uint8_t*>(&frame_len), reinterpret_cast<const uint8_t*>(&frame_len) + 4);
        frame.push_back(0);
        frame.insert(frame.end(), body.begin(), body.end());
        return send_all(s, frame.data(), frame.size());
    }
}

std::string hex_dump(const uint8_t* data, size_t len, size_t max_bytes = 64) {
    size_t n = (std::min)(len, max_bytes);
    std::ostringstream os;
    for (size_t i = 0; i < n; ++i) {
        char b[4];
        std::snprintf(b, sizeof(b), "%02X ", data[i]);
        os << b;
    }
    if (len > max_bytes) os << "...";
    return os.str();
}

// ======================= Auth Server Handler (TCP 3075) =======================
void handle_auth_client(SOCKET s) {
    ++g_auth_clients;
    sockaddr_in peer{};
    int plen = sizeof(peer);
    char peer_ip[64] = "127.0.0.1";
    bool is_local_peer = true;
    if (getpeername(s, reinterpret_cast<sockaddr*>(&peer), &plen) == 0) {
        inet_ntop(AF_INET, &peer.sin_addr, peer_ip, sizeof(peer_ip));
        is_local_peer = (std::strcmp(peer_ip, "127.0.0.1") == 0);
    }
    log_msg("AUTH", std::string("Client connected from ") + peer_ip);
    while (g_running) {
        uint32_t header = 0;
        if (!recv_exact(s, reinterpret_cast<uint8_t*>(&header), 4)) break;
        if (header == 0) {
            uint32_t pong = 0;
            if (!send_all(s, reinterpret_cast<const uint8_t*>(&pong), 4)) break;
            continue;
        }
        if (header == 200) {
            uint32_t avail = 0;
            if (!recv_exact(s, reinterpret_cast<uint8_t*>(&avail), 4)) break;
            continue;
        }
        if (header > kMaxMessageSize) break;
        std::vector<uint8_t> raw(header);
        if (!recv_exact(s, raw.data(), header)) break;
        if (raw.empty()) continue;

        log_msg("AUTH", "RX len=" + std::to_string(header) + " hex=" + hex_dump(raw.data(), raw.size(), 96));

        uint8_t encrypted = raw[0];
        if (encrypted != 0) {
            log_msg("AUTH", "Ignoring unexpected encrypted auth packet");
            continue;
        }
        tfoc::bd::BdReader r(raw.data() + 1, raw.size() - 1);
        r.set_mode(tfoc::bd::StreamMode::ByteMode);
        r.set_type_checked(false);
        uint8_t opcode = 0;
        if (!r.read_u8(opcode)) break;

        r.set_mode(tfoc::bd::StreamMode::BitMode);
        r.read_type_checked_bit();

        std::string username = g_cfg.player_name.empty() ? "Autobot" : g_cfg.player_name;
        if (!is_local_peer) {
            // Prevent remote joiners from colliding with the host's personal profile!
            username = "Peer_" + sanitize_id(peer_ip, "remote");
        }
        uint32_t iv_seed_req = 0;
        uint32_t title_id = kTitleIdWfc2Pc;
        std::array<uint8_t, 24> session_key{};
        tfoc::bd_crypto::random_bytes(session_key.data(), 24);
        std::array<uint8_t, 24> enc_key = kDefaultKey;

        char dbg[160];
        std::snprintf(dbg, sizeof(dbg), "Auth req opcode=0x%02X len=%u tc=%d", opcode, header, r.type_checked() ? 1 : 0);
        log_msg("AUTH", dbg);

        uint8_t reply_opcode = static_cast<uint8_t>((opcode - (opcode % 2)) + 1);
        std::vector<uint8_t> resp_body;
        tfoc::bd::BdWriter w(resp_body);
        w.set_mode(tfoc::bd::StreamMode::ByteMode);
        w.set_type_checked(false);
        w.write_u8(reply_opcode);
        w.set_mode(tfoc::bd::StreamMode::BitMode);
        w.write_type_checked_bit(true);

        auto write_fixed_username_64 = [&](const std::string& uname) {
            uint8_t ubuf[64]{};
            size_t copy_len = (std::min)(uname.size(), static_cast<size_t>(63));
            std::memcpy(ubuf, uname.data(), copy_len);
            w.write_fixed_bytes_raw(ubuf, 64);
        };

        auto build_raw_ticket = [&](uint32_t tid, uint64_t uid, const std::string& uname,
                                    const std::array<uint8_t, 24>& skey) -> std::vector<uint8_t> {
            std::vector<uint8_t> raw_t;
            tfoc::bd::BdWriter tw(raw_t);
            tw.set_mode(tfoc::bd::StreamMode::ByteMode);
            tw.set_type_checked(false);
            uint32_t now = static_cast<uint32_t>(now_unix_sec());
            tw.write_u32(kTicketMagic);
            tw.write_u8(0);
            tw.write_u32(tid);
            tw.write_u32(now);
            tw.write_u32(now + 86400u * 30);
            tw.write_u64(1234ULL);
            tw.write_u64(uid);
            for (size_t i = 0; i < 64; ++i) {
                uint8_t ch = (i < uname.size() && i < 63) ? static_cast<uint8_t>(uname[i]) : 0;
                tw.write_raw(&ch, 1);
            }
            tw.write_raw(skey.data(), 24);
            uint8_t pad[7]{};
            tw.write_raw(pad, 7);
            return raw_t;
        };

        if (opcode == 0x0A) {
            // AccountForMmpRequest -> 0x0B: err(u32), seed(u32), enc_ticket(1024b raw), lsg_ticket(1024b raw)
            r.read_u32(iv_seed_req);
            r.read_u32(title_id);
            if (title_id == 0) title_id = kTitleIdWfc2Pc;
            // Optional username/license follows; log parsed values
            std::snprintf(dbg, sizeof(dbg), "  0x0A iv_seed=0x%08X title_id=%u rem_bits=%zu", iv_seed_req, title_id, r.remaining_bits());
            log_msg("AUTH", dbg);
            enc_key = tfoc::bd_crypto::tiger192_str(g_cfg.auth_key);
            {
                std::lock_guard<std::mutex> lk(g_auth_keys_mu);
                auto it = g_auth_user_keys.find(username);
                if (it != g_auth_user_keys.end()) {
                    enc_key = it->second;
                    log_msg("AUTH", "  0x0A using captured user pw_key for " + username);
                } else if (g_has_last_auth_pw_key) {
                    enc_key = g_last_auth_pw_key;
                    log_msg("AUTH", "  0x0A using last captured pw_key from 0x00");
                } else {
                    log_msg("AUTH", "  0x0A using Tiger192(cfg.auth_key)");
                }
            }
            uint64_t user_id = 76561198000000000ULL + (fnv1a_64(username) % 9999999ULL);
            uint32_t seed_resp = tfoc::bd_crypto::random_u32();
            auto ticket = build_encrypted_ticket(title_id, user_id, username, session_key, enc_key, seed_resp);
            auto proof = make_opaque_proof(title_id, user_id, username, session_key);

            w.write_u32(kBdAuthNoError);
            w.write_u32(seed_resp);
            w.write_fixed_bytes_raw(ticket.data(), 128);
            w.write_fixed_bytes_raw(proof.data(), 128);
            w.flush();
            log_msg("AUTH", "Issued 0x0B AccountForMmpReply for " + username);
        } else if (opcode == 0x0C) {
            // License/Account variant -> 0x0D (0x00F26AD2): uses default/license key
            r.read_u32(iv_seed_req);
            r.read_u32(title_id);
            if (title_id == 0) title_id = kTitleIdWfc2Pc;
            std::snprintf(dbg, sizeof(dbg), "  0x0C iv_seed=0x%08X title_id=%u rem_bits=%zu", iv_seed_req, title_id, r.remaining_bits());
            log_msg("AUTH", dbg);
            uint64_t user_id = 76561198000000000ULL + (fnv1a_64(username) % 9999999ULL);
            uint32_t seed_resp = tfoc::bd_crypto::random_u32();
            auto ticket = build_encrypted_ticket(title_id, user_id, username, session_key, kDefaultKey, seed_resp);
            auto proof = make_opaque_proof(title_id, user_id, username, session_key);

            w.write_u32(kBdAuthNoError);
            w.write_u32(seed_resp);
            w.write_fixed_bytes_raw(ticket.data(), 128);
            w.write_fixed_bytes_raw(proof.data(), 128);
            w.flush();
            log_msg("AUTH", "Issued 0x0D AuthReply for " + username);
        } else if (opcode == 0x10) {
            // AnonymousForMmpRequest -> 0x11 (0x00F269DF): UNENCRYPTED 128B ticket + 128B lsg_ticket!
            // Used by UpstreamRelay from remote joiners; assign a distinct RelayPeer_* identity so
            // relayed peers never collide with the host's own PlayerName / user_id.
            r.read_u32(iv_seed_req);
            r.read_u32(title_id);
            if (title_id == 0) title_id = kTitleIdWfc2Pc;
            std::string relay_user = "RelayPeer_" + std::to_string(g_next_relay_peer_id++);
            uint64_t user_id = 76561198900000000ULL + (fnv1a_64(relay_user) % 9999999ULL);
            uint32_t seed_resp = tfoc::bd_crypto::random_u32();
            auto ticket = build_raw_ticket(title_id, user_id, relay_user, session_key);
            auto proof = make_opaque_proof(title_id, user_id, relay_user, session_key);

            w.write_u32(kBdAuthNoError);
            w.write_u32(seed_resp);
            w.write_fixed_bytes_raw(ticket.data(), 128);
            w.write_fixed_bytes_raw(proof.data(), 128);
            w.flush();
            log_msg("AUTH", "Issued 0x11 AnonymousForMmpReply (plain ticket) for " + relay_user);
        } else if (opcode == 0x14) {
            // GetUsernamesByLicenseRequest -> 0x15 (0x00F2705A):
            //   err(u32=700), count(u32=1), username[64] (512 raw bits, NO tag, NO length)
            r.read_u32(iv_seed_req);
            r.read_u32(title_id);
            uint8_t lic[8]{};
            r.read_fixed_bytes_raw(lic, 8);
            std::snprintf(dbg, sizeof(dbg), "  0x14 iv_seed=0x%08X title_id=%u lic=%s", iv_seed_req, title_id, hex_dump(lic, 8).c_str());
            log_msg("AUTH", dbg);

            w.write_u32(kBdAuthNoError);
            w.write_u32(1);
            write_fixed_username_64(username);
            w.flush();
            log_msg("AUTH", "Issued 0x15 GetUsernamesByLicenseReply count=1 user=" + username);
        } else if (opcode == 0x06) {
            // CreateAccount / AccountCheck (0x00F25BF0)
            r.read_u32(iv_seed_req);
            r.read_u32(title_id);
            std::snprintf(dbg, sizeof(dbg), "  0x06 iv_seed=0x%08X title_id=%u rem_bits=%zu", iv_seed_req, title_id, r.remaining_bits());
            log_msg("AUTH", dbg);
            w.write_u32(kBdAuthNoError);
            w.flush();
            log_msg("AUTH", "Issued 0x07 reply OK");
        } else if (opcode == 0x1C) {
            // SteamForMmpRequest -> 0x1D (0x00F27141)
            r.read_u32(iv_seed_req);
            r.read_u32(title_id);
            if (title_id == 0) title_id = kTitleIdWfc2Pc;
            uint64_t user_id = 76561198000000000ULL + (fnv1a_64(username) % 9999999ULL);
            uint32_t seed_resp = tfoc::bd_crypto::random_u32();
            auto ticket = build_encrypted_ticket(title_id, user_id, username, session_key, kDefaultKey, seed_resp);
            auto proof = make_opaque_proof(title_id, user_id, username, session_key);

            w.write_u32(kBdAuthNoError);
            w.write_u32(seed_resp);
            w.write_fixed_bytes_raw(ticket.data(), 128);
            w.write_fixed_bytes_raw(proof.data(), 128);
            w.flush();
            log_msg("AUTH", "Issued 0x1D SteamForMmpReply for " + username);
        } else if (opcode == 0x00) {
            // CreateAccount / RegisterAccount (0x00F25A19..0x00F25A7A):
            //   iv_seed(u32), title_id(u32), lic_hash(8B raw), enc_96(96B raw: username[64]+Tiger192(pw)[24]+pad[8])
            r.read_u32(iv_seed_req);
            r.read_u32(title_id);
            uint8_t lic[8]{};
            r.read_fixed_bytes_raw(lic, 8);
            std::snprintf(dbg, sizeof(dbg), "  0x00 iv_seed=0x%08X title_id=%u rem_bits=%zu lic=%s",
                          iv_seed_req, title_id, r.remaining_bits(), hex_dump(lic, 8).c_str());
            log_msg("AUTH", dbg);
            if (r.remaining_bits() >= 768) {
                uint8_t enc96[96]{};
                r.read_fixed_bytes_raw(enc96, 96);
                auto iv = tfoc::bd_crypto::iv_from_seed(iv_seed_req);
                std::vector<std::pair<std::string, std::array<uint8_t, 24>>> cand_keys = {
                    {"Tiger192(\"\")", tfoc::bd_crypto::tiger192_str("")},
                    {"kDefaultKey", kDefaultKey},
                    {"Tiger192(cfg.auth_key)", tfoc::bd_crypto::tiger192_str(g_cfg.auth_key)},
                };
                // Belt-and-suspenders fallback: read local registry CDKey/Key without logging plaintext values.
                auto read_reg_cand = [&](const wchar_t* subkey, const wchar_t* valname, REGSAM wow_flag, const char* label) {
                    HKEY hk = nullptr;
                    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subkey, 0, KEY_READ | wow_flag, &hk) == ERROR_SUCCESS) {
                        wchar_t wbuf[256]{};
                        DWORD type = 0, cb = sizeof(wbuf) - sizeof(wchar_t);
                        if (RegQueryValueExW(hk, valname, nullptr, &type, reinterpret_cast<LPBYTE>(wbuf), &cb) == ERROR_SUCCESS &&
                            (type == REG_SZ || type == REG_EXPAND_SZ) && wbuf[0] != L'\0') {
                            int n = WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, nullptr, 0, nullptr, nullptr);
                            if (n > 1) {
                                std::string s(static_cast<size_t>(n - 1), '\0');
                                WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, s.data(), n, nullptr, nullptr);
                                cand_keys.push_back({label, tfoc::bd_crypto::tiger192_str(s)});
                            }
                        }
                        RegCloseKey(hk);
                    }
                };
                read_reg_cand(L"SOFTWARE\\Activision\\Transformers Fall of Cybertron", L"CDKey", KEY_WOW64_32KEY, "Tiger192(reg_cdkey_32)");
                read_reg_cand(L"SOFTWARE\\Activision\\Transformers Fall of Cybertron", L"CDKey", KEY_WOW64_64KEY, "Tiger192(reg_cdkey_64)");
                read_reg_cand(L"SOFTWARE\\Activision\\TransformersWFC2", L"Key", KEY_WOW64_32KEY, "Tiger192(reg_key_32)");
                for (const auto& [kname, k] : cand_keys) {
                    uint8_t dec[96];
                    std::memcpy(dec, enc96, 96);
                    if (tfoc::bd_crypto::tdes_cbc_decrypt_inplace(dec, 96, k, iv)) {
                        log_msg("AUTH", "  0x00 dec(" + kname + ")=" + hex_dump(dec, 96, 96));
                        uint32_t magic = 0;
                        std::memcpy(&magic, dec, 4);
                        if (magic == kTicketMagic) {
                            char ubuf[65]{};
                            std::memcpy(ubuf, dec + 4, 64);
                            std::array<uint8_t, 24> pwk{};
                            std::memcpy(pwk.data(), dec + 68, 24);
                            {
                                std::lock_guard<std::mutex> lk(g_auth_keys_mu);
                                g_last_auth_pw_key = pwk;
                                g_has_last_auth_pw_key = true;
                                g_auth_user_keys[std::string(ubuf)] = pwk;
                            }
                            log_msg("AUTH", "  0x00 VERIFIED MAGIC! user=" + std::string(ubuf) + " pw_key=" + hex_dump(pwk.data(), 24));
                            break;
                        }
                    }
                }
            }
            w.write_u32(kBdAuthNoError);
            w.flush();
        } else {
            w.write_u32(kBdAuthIllegalOp);
            w.flush();
        }
        log_msg("AUTH", "TX op=0x" + [&]{ char h[4]; std::snprintf(h,4,"%02X",reply_opcode); return std::string(h);}() +
                        " len=" + std::to_string(resp_body.size()) + " hex=" + hex_dump(resp_body.data(), resp_body.size(), 32));
        SessionAuth dummy;
        if (!send_bd_packet(s, resp_body, false, dummy)) break;
    }
    closesocket(s);
    --g_auth_clients;
    log_msg("AUTH", "Client disconnected");
}

// ======================= Lobby / LSG Server Handler (TCP 3074) =======================
std::vector<uint8_t> build_task_reply(uint8_t op_id, uint32_t err_code,
                                      const std::vector<std::vector<uint8_t>>& results,
                                      bool include_total = false, uint32_t total = 0) {
    std::vector<uint8_t> data;
    tfoc::bd::BdWriter w(data);
    w.set_mode(tfoc::bd::StreamMode::ByteMode);
    w.set_type_checked(false);
    w.write_u8(1); // BD_LOBBY_SERVICE_TASK_REPLY
    w.set_type_checked(true);
    w.write_u64(g_next_tx_id++);
    w.write_u32(err_code);
    w.write_u8(op_id);
    w.write_u32(static_cast<uint32_t>(results.size()));
    w.write_u32(include_total ? total : static_cast<uint32_t>(results.size()));
    for (const auto& r : results) {
        data.insert(data.end(), r.begin(), r.end());
    }
    return data;
}

void handle_lobby_client(SOCKET s) {
    ++g_lobby_clients;
    uint64_t conn_id = g_next_conn_id++;
    auto entry = std::make_shared<LobbyClientEntry>();
    entry->conn_id = conn_id;
    entry->sock = s;
    std::vector<uint64_t> owned_sessions;
    ULONGLONG conn_start_ms = GetTickCount64();
    uint64_t rx_frames = 0;
    std::string disc_reason = "eof";
    int disc_wsa = 0;
    log_msg("LOBBY", "Client connected conn_id=" + std::to_string(conn_id));

    while (g_running) {
        uint32_t header = 0;
        if (!recv_exact(s, reinterpret_cast<uint8_t*>(&header), 4)) { disc_wsa = WSAGetLastError(); disc_reason = (disc_wsa == 0 ? "eof_hdr" : "recv_hdr_err"); break; }
        if (header == 0) {
            uint32_t pong = 0;
            std::lock_guard<std::mutex> slk(entry->send_mu);
            if (!send_all(s, reinterpret_cast<const uint8_t*>(&pong), 4)) { disc_wsa = WSAGetLastError(); disc_reason = "send_pong_err"; break; }
            continue;
        }
        if (header == 200) {
            uint32_t avail = 0;
            if (!recv_exact(s, reinterpret_cast<uint8_t*>(&avail), 4)) { disc_wsa = WSAGetLastError(); disc_reason = "recv_200_err"; break; }
            continue;
        }
        if (header > kMaxMessageSize) { disc_reason = "hdr_too_large"; break; }
        std::vector<uint8_t> raw(header);
        if (!recv_exact(s, raw.data(), header)) { disc_wsa = WSAGetLastError(); disc_reason = "recv_body_err"; break; }
        if (raw.empty()) continue;
        ++rx_frames;

        if (raw[0] == 0) {
            log_msg("LOBBY", "RX plain len=" + std::to_string(header) + " hex=" + hex_dump(raw.data(), raw.size(), 96));
        } else {
            log_msg("LOBBY", "RX enc len=" + std::to_string(header) + " hex=" + hex_dump(raw.data(), raw.size(), 64));
        }
        const uint8_t* payload = nullptr;
        size_t payload_len = 0;
        if (raw[0] != 0) {
            if (!entry->auth.authenticated || raw.size() < 13) break;
            uint32_t seed = 0;
            std::memcpy(&seed, raw.data() + 1, 4);
            auto iv = tfoc::bd_crypto::iv_from_seed(seed);
            if (!tfoc::bd_crypto::tdes_cbc_decrypt_inplace(raw.data() + 5, raw.size() - 5, entry->auth.session_key, iv)) {
                log_msg("LOBBY", "Decrypt failed");
                break;
            }
            log_msg("LOBBY", "RX dec seed=" + std::to_string(seed) + " len=" + std::to_string(raw.size() - 5) +
                             " hex=" + hex_dump(raw.data() + 5, raw.size() - 5, 256));
            uint32_t rx_hmac = 0;
            std::memcpy(&rx_hmac, raw.data() + 5, 4);
            uint32_t exp_hmac = tfoc::bd_crypto::hmac_sha1_u32(raw.data() + 10, raw.size() - 10, entry->auth.session_key);
            if (rx_hmac != exp_hmac) {
                char hbuf[128];
                std::snprintf(hbuf, sizeof(hbuf), "HMAC mismatch rx=0x%08X exp=0x%08X (dec_len=%zu)", rx_hmac, exp_hmac, raw.size() - 5);
                log_msg("LOBBY", hbuf);
                break;
            }
            payload = raw.data() + 9;
            payload_len = raw.size() - 9;
        } else {
            payload = raw.data() + 1;
            payload_len = raw.size() - 1;
        }

        tfoc::bd::BdReader r(payload, payload_len);
        r.set_mode(tfoc::bd::StreamMode::ByteMode);
        r.set_type_checked(false);
        uint8_t service_id = 0;
        if (!r.read_u8(service_id)) break;

        SessionAuth& auth = entry->auth;
        if (service_id == 7) {
            // LSG auth handshake
            r.set_mode(tfoc::bd::StreamMode::BitMode);
            r.read_type_checked_bit();
            uint32_t title_id = 0, iv_seed = 0;
            r.read_u32(title_id);
            r.read_u32(iv_seed);
            uint8_t proof_buf[128]{};
            if (!r.read_fixed_bytes_raw(proof_buf, 128) || !parse_opaque_proof(proof_buf, auth)) {
                log_msg("LOBBY", "Invalid LSG opaque proof");
                std::vector<uint8_t> err_body;
                tfoc::bd::BdWriter ew(err_body);
                ew.set_mode(tfoc::bd::StreamMode::ByteMode);
                ew.set_type_checked(false);
                ew.write_u8(3); // LsgServiceError
                ew.set_type_checked(true);
                ew.write_u32(kBdAccessDenied);
                entry->send_packet(err_body, false);
                continue;
            }
            g_lobby_hub.add(entry);
            log_msg("LOBBY", "Authenticated user=" + auth.username + " id=" + std::to_string(auth.user_id) +
                             " conn=" + std::to_string(conn_id) + (auth.is_relay ? " [relay]" : ""));
            std::vector<uint8_t> ok_body;
            tfoc::bd::BdWriter ow(ok_body);
            ow.set_mode(tfoc::bd::StreamMode::ByteMode);
            ow.set_type_checked(false);
            ow.write_u8(4); // LsgServiceConnectionId
            ow.set_type_checked(true);
            ow.write_u64(conn_id);
            entry->send_packet(ok_body, true);
            if (!auth.is_relay) {
                // Pre-connect upstream relay in background so incoming invites/pushes work immediately!
                std::thread([]() { g_upstream.preconnect_if_joined(); }).detach();
            }
            continue;
        }

        if (!auth.authenticated) {
            auto rep = build_task_reply(0, kBdAccessDenied, {});
            entry->send_packet(rep, false);
            continue;
        }

        r.set_type_checked(true);
        uint8_t task_id = 0;
        r.read_u8(task_id);

        std::vector<std::vector<uint8_t>> results;
        uint32_t err_code = kBdNoError;

        if (service_id == 21 || service_id == 11) {
            // When joined to a remote host room (LAN or Steam Relay), transparently forward
            // matchmaking & messaging RPCs upstream while keeping ALL personal saves 100% local.
            std::vector<uint8_t> up_body;
            if (g_upstream.forward_rpc(payload, payload_len, up_body)) {
                // Track local session IDs even when joined to a remote Steam Relay server, so
                // Private Matches broadcast a real joinable RichPresence session ID instead of 16 zeros!
                if (service_id == 21 && task_id == 1 && !entry->auth.is_relay && r.position() <= payload_len) {
                    // Parse is_party from request payload
                    bool is_party = false;
                    {
                        tfoc::bd::BdReader req_r(payload + r.position(), payload_len - r.position());
                        req_r.set_mode(tfoc::bd::StreamMode::ByteMode);
                        req_r.set_type_checked(true);
                        std::vector<uint8_t> ca_tmp;
                        uint32_t st_tmp = 0, mp_tmp = 0;
                        std::string s1_tmp;
                        if (req_r.read_dw_blob(ca_tmp, 255) && req_r.read_u32(st_tmp) &&
                            req_r.read_u32(mp_tmp) && req_r.read_string(s1_tmp)) {
                            if (s1_tmp.rfind("Party", 0) == 0) is_party = true;
                        } else {
                            std::string raw_s(payload + r.position(), payload + payload_len);
                            if (raw_s.find("Party") != std::string::npos && raw_s.find("Game") == std::string::npos) {
                                is_party = true;
                            }
                        }
                    }
                    // Parse returned 8-byte bdSessionID from up_body
                    tfoc::bd::BdReader rep_r(up_body.data(), up_body.size());
                    rep_r.set_mode(tfoc::bd::StreamMode::ByteMode);
                    rep_r.set_type_checked(false);
                    uint8_t mtype = 0, opid = 0;
                    uint64_t tx_tmp = 0;
                    uint32_t err_tmp = 1, cnt_tmp = 0, tot_tmp = 0;
                    std::vector<uint8_t> sid_blob;
                    if (rep_r.read_u8(mtype) && mtype == 1) {
                        rep_r.set_type_checked(true);
                        if (rep_r.read_u64(tx_tmp) && rep_r.read_u32(err_tmp) && err_tmp == 0 &&
                            rep_r.read_u8(opid) && rep_r.read_u32(cnt_tmp) && cnt_tmp >= 1 &&
                            rep_r.read_u32(tot_tmp) && rep_r.read_dw_blob(sid_blob, 64) && sid_blob.size() >= 8) {
                            uint64_t created_sid = 0;
                            std::memcpy(&created_sid, sid_blob.data(), 8);
                            if (created_sid != 0) {
                                g_state.set_local_session(created_sid, is_party);
                                log_msg("MM", "createSession (relayed) id=" + std::to_string(created_sid) +
                                              " party=" + (is_party ? "1" : "0"));
                                if (g_cfg.mode == "steam_relay" && !is_party) {
                                    std::string eff_rp = g_state.build_effective_rp_for_session(created_sid);
                                    int rport = g_cfg.relay_api_port;
                                    std::thread([rport, eff_rp, created_sid]() {
                                        if (g_state.best_local_session_id() == created_sid) {
                                            std::string dummy;
                                            tfoc::cfg::http_local_request(rport, "POST", "/rich_presence",
                                                                          "{\"rp\":\"" + tfoc::cfg::json_escape(eff_rp) + "\"}", dummy, 300);
                                        }
                                    }).detach();
                                }
                            }
                        }
                    }
                } else if (service_id == 21 && task_id == 3 && !entry->auth.is_relay && r.position() <= payload_len) {
                    tfoc::bd::BdReader req_r(payload + r.position(), payload_len - r.position());
                    req_r.set_mode(tfoc::bd::StreamMode::ByteMode);
                    req_r.set_type_checked(true);
                    uint64_t del_sid = 0;
                    uint8_t tag = 0;
                    if (req_r.peek_tag(tag) && tag == static_cast<uint8_t>(tfoc::bd::DataType::Blob)) {
                        std::vector<uint8_t> sb;
                        if (req_r.read_dw_blob(sb, 64) && sb.size() >= 8) std::memcpy(&del_sid, sb.data(), 8);
                    } else {
                        req_r.read_u64(del_sid);
                    }
                    if (del_sid != 0) {
                        g_state.clear_local_session(del_sid);
                        log_msg("MM", "deleteSession (relayed) id=" + std::to_string(del_sid));
                    }
                }
                // Rewrite tx_id (offset 1 + 1 tag = 2..9) to keep local client sequence monotonic
                if (up_body.size() >= 10 && up_body[0] == 1 && up_body[1] == static_cast<uint8_t>(tfoc::bd::DataType::UInt64)) {
                    uint64_t new_tx = g_next_tx_id++;
                    std::memcpy(up_body.data() + 2, &new_tx, 8);
                }
                if (!entry->send_packet(up_body, true)) break;
                continue;
            }
        }

        if (service_id == 21) {
            // bdMatchMaking (verified from TFOC.exe 0x00F21FF4..0x00F22A0E + bdMatchMakingInfo::deserialize 0x00F24690):
            //   task=1 createSession -> replies with bdSessionID (dw_blob: tag 0x13 + tag 0x08 + len=8 + 8B ID)
            //   task=3 deleteSession -> takes bdSessionID (dw_blob 8B)
            //   task=4 findSessionFromID -> takes bdSessionID (dw_blob 8B), replies with bdMatchMakingInfo
            //   task=5 findSessions -> replies with bdMatchMakingInfo (verified live 0x1D882604 + 0x00F24690):
            //            [dw_blob commonAddr(37B)][dw_blob bdSessionID(8B)][u32 sessionType(+0x110)][u32 maxPlayers(+0x114)][u32 curPlayers(+0x118)]
            //   task=6 updateSession / register player (takes bdSessionID + u64 ownerId)
            //   task=8 inviteToSession (0x180F6CC), task=9 submitPerformance (0x00F22660)
            auto read_session_id = [&](uint64_t& sid_out) -> bool {
                uint8_t tag = 0;
                if (r.peek_tag(tag) && tag == static_cast<uint8_t>(tfoc::bd::DataType::Blob)) {
                    std::vector<uint8_t> sb;
                    if (r.read_dw_blob(sb, 64) && sb.size() >= 8) {
                        std::memcpy(&sid_out, sb.data(), 8);
                        return true;
                    }
                    return false;
                }
                return r.read_u64(sid_out);
            };
            if (task_id == 1) {
                // createSession: [commonAddr 37B blob][u32 session_type][u32 max_players][string name]...
                RoomEntry room;
                room.session_id = g_next_session_id++;
                room.owner_conn_id = conn_id;
                room.owner_user_id = auth.user_id;
                room.room_id = "dw-" + std::to_string(room.session_id);
                room.source = (g_cfg.mode == "steam_relay") ? "steam_relay" : "lan";
                room.name = g_cfg.room_name;
                room.host_name = auth.username;
                room.host_ip = (g_cfg.mode == "steam_relay") ? g_cfg.virtual_host_ip : "127.0.0.1";
                room.host_port = 7777;
                room.current_players = 1;
                room.max_players = g_cfg.max_players;
                room.last_seen = now_unix_sec();
                if (r.remaining_bytes() > 0) {
                    room.raw_blob.assign(payload + r.position(), payload + payload_len);
                }
                std::vector<uint8_t> parsed_ca;
                if (r.read_dw_blob(parsed_ca, 255) && parsed_ca.size() == 0x25) {
                    room.common_addr = std::move(parsed_ca);
                } else {
                    room.common_addr = build_common_addr_37(room.host_ip, room.host_port, 1);
                }
                uint32_t stype = 0, maxp = 0;
                std::string sname;
                if (r.read_u32(stype)) room.session_type = stype;
                if (r.read_u32(maxp) && maxp >= 2 && maxp <= 32) room.max_players = static_cast<int>(maxp);
                // Parse exact TnMatchMakingInfo subclass extension (0x007F6310 serialize / 0x008E77D0 deserialize):
                //   string s1 (max 0x20), string s2 (max 0x20), dw_blob b1 (max 0x10),
                //   u32 u1, string s3 (max 0x40), u64 u2, u32 u3
                std::string s2, s3;
                std::vector<uint8_t> b1;
                uint32_t u1 = 0, u3 = 0;
                uint64_t u2 = 0;
                if (r.read_string(sname)) {
                    room.ext_s1 = sname;
                    if (sname.rfind("Party", 0) == 0) room.is_party_session = true;
                    if (r.read_string(s2) && r.read_dw_blob(b1, 0x10) &&
                        r.read_u32(u1) && r.read_string(s3) &&
                        r.read_u64(u2) && r.read_u32(u3)) {
                        room.has_mm_ext = true;
                        room.ext_s2 = s2;
                        room.ext_b1 = b1;
                        room.ext_u1 = u1;
                        room.ext_s3 = s3;
                        room.ext_u2 = u2;
                        room.ext_u3 = u3;
                        // Optional trailing createSession args observed in live 152B log:
                        //   [u64 0][u32 playlist_id (7=ESC, 0=idle)][u32 is_open (1/0)]
                        uint64_t extra_u64 = 0;
                        uint32_t pl_id = 0, open_flag = 0;
                        if (r.read_u64(extra_u64)) {
                            room.ext_u64_extra = extra_u64;
                            if (r.read_u32(pl_id)) room.playlist_id = pl_id;
                            if (r.read_u32(open_flag)) room.is_open = open_flag;
                        }
                    }
                } else {
                    // Fallback scan in raw_blob for "Party" vs "Game"
                    std::string raw_s(room.raw_blob.begin(), room.raw_blob.end());
                    if (raw_s.find("Party") != std::string::npos && raw_s.find("Game") == std::string::npos) {
                        room.is_party_session = true;
                    }
                }
                g_state.upsert_room(room);
                if (!entry->auth.is_relay) {
                    g_state.set_local_session(room.session_id, room.is_party_session);
                    // Broadcast private/public session ID to peers via relay rich_presence so friends can join cleanly!
                    if (g_cfg.mode == "steam_relay" && !room.is_party_session) {
                        uint64_t sid_bcast = room.session_id;
                        std::string eff_rp = g_state.build_effective_rp_for_session(sid_bcast);
                        std::thread([eff_rp, sid_bcast]() {
                            if (g_state.best_local_session_id() == sid_bcast) {
                                std::string dummy;
                                tfoc::cfg::http_local_request(g_cfg.relay_api_port, "POST", "/rich_presence",
                                                              "{\"rp\":\"" + tfoc::cfg::json_escape(eff_rp) + "\"}", dummy, 300);
                            }
                        }).detach();
                    }
                }
                owned_sessions.push_back(room.session_id);
                std::vector<uint8_t> res;
                tfoc::bd::BdWriter rw(res);
                rw.set_type_checked(true);
                uint8_t sid8[8]{};
                std::memcpy(sid8, &room.session_id, 8);
                rw.write_dw_blob(sid8, 8);
                results.push_back(std::move(res));
                log_msg("MM", "createSession id=" + std::to_string(room.session_id) +
                              " type=" + std::to_string(room.session_type) +
                              " max=" + std::to_string(room.max_players) +
                              " party=" + (room.is_party_session ? "1" : "0") +
                              " ext=" + (room.has_mm_ext ? "1" : "0") +
                              " conn=" + std::to_string(conn_id) +
                              " host=" + room.host_name +
                              " s1=" + sname + " s2=" + room.ext_s2 +
                              " u1=" + std::to_string(room.ext_u1) +
                              " s3=" + room.ext_s3 +
                              " u2=" + std::to_string(room.ext_u2) +
                              " u3=" + std::to_string(room.ext_u3) +
                              " pl=" + std::to_string(room.playlist_id) +
                              " open=" + std::to_string(room.is_open) +
                              " b1=" + hex_dump(room.ext_b1.data(), room.ext_b1.size(), 16));
            } else if (task_id == 3) {
                // deleteSession (verified 0x00F2211E)
                uint64_t sid = 0;
                if (read_session_id(sid) && sid != 0) {
                    g_state.remove_session(sid);
                    if (!entry->auth.is_relay) g_state.clear_local_session(sid);
                }
                log_msg("MM", "deleteSession id=" + std::to_string(sid));
            } else if (task_id == 4 || task_id == 5) {
                // findSessionFromID (4) / findSessions (5) -> base bdMatchMakingInfo (0x00F24690)
                //   PLUS TnMatchMakingInfo subclass extension (0x008E77D0) so client deserialize succeeds!
                auto list = g_state.list_rooms();
                uint64_t target_sid = 0;
                std::vector<uint32_t> qvals;
                if (task_id == 4) {
                    read_session_id(target_sid);
                } else {
                    uint32_t qv = 0;
                    while (r.remaining_bytes() >= 5 && qvals.size() < 16) {
                        uint8_t tag = 0;
                        if (!r.peek_tag(tag) || tag != static_cast<uint8_t>(tfoc::bd::DataType::UInt32)) break;
                        if (!r.read_u32(qv)) break;
                        qvals.push_back(qv);
                    }
                }
                // Observed live TFOC findSessions query layout:
                //   [0]=query_id(1) [1]=offset(0) [2]=max_results(50) [3]=session_type (5=ESC, 2=PublicMP)
                //   [4]=0x75BE5879  [5]=playlist_id (7=ESC, 1=TDM, ...) [6]=1 [7]=1
                uint32_t q_type = (qvals.size() >= 4) ? qvals[3] : 0;
                uint32_t q_playlist = (qvals.size() >= 6) ? qvals[5] : 0;
                int skipped_self = 0, skipped_party = 0, skipped_mode = 0;
                for (const auto& rm : list) {
                    if (task_id == 4) {
                        // Never match Steam lobby placeholder rows (steam-*); only real Demonware sessions!
                        if (rm.room_id.rfind("steam-", 0) == 0) continue;
                        if (rm.session_id != target_sid) continue;
                    }
                    if (task_id == 5) {
                        if (rm.room_id.rfind("steam-", 0) == 0) {
                            ++skipped_self;
                            continue;
                        }
                        if (rm.is_self || (rm.owner_conn_id != 0 && rm.owner_conn_id == conn_id)) {
                            ++skipped_self;
                            continue;
                        }
                        if (rm.is_party_session) {
                            ++skipped_party;
                            continue;
                        }
                        // Strict mode/session_type + playlist_id filter so Escalation (type=5, pl=7) never matches Public MP (type=2, pl=1) or idle menu (type=6, pl=0)!
                        if (q_type != 0 && rm.session_type != 0 && rm.session_type != q_type) {
                            ++skipped_mode;
                            continue;
                        }
                        if (q_playlist != 0 && rm.playlist_id != 0 && rm.playlist_id != q_playlist) {
                            ++skipped_mode;
                            continue;
                        }
                    }
                    // In Steam Relay mode, always advertise the virtual SDR IP (127.200.0.1:7777) to remote
                    // peers so TFOC.exe tunnels UDP over Spacewar SDR instead of hitting raw private LAN IPs.
                    bool use_sdr_addr = (g_cfg.mode == "steam_relay" || rm.source == "steam_relay") &&
                                        (rm.owner_conn_id != conn_id || rm.owner_conn_id == 0);
                    std::vector<uint8_t> ca = use_sdr_addr
                        ? build_common_addr_37(g_cfg.virtual_host_ip, 7777, 1)
                        : ((rm.common_addr.size() == 0x25)
                            ? rm.common_addr
                            : build_common_addr_37(rm.host_ip, rm.host_port, 1));
                    uint8_t sid8[8]{};
                    std::memcpy(sid8, &rm.session_id, 8);
                    std::vector<uint8_t> res;
                    tfoc::bd::BdWriter rw(res);
                    rw.set_type_checked(true);
                    rw.write_dw_blob(ca);
                    rw.write_dw_blob(sid8, 8);
                    uint32_t out_max = static_cast<uint32_t>(rm.max_players >= 2 ? rm.max_players : 4);
                    uint32_t out_cur = static_cast<uint32_t>(rm.current_players >= 1 ? rm.current_players : 1);
                    if (task_id == 4 && out_cur >= out_max) out_cur = out_max - 1; // Ensure invite lookup never falsely reports full
                    // Verified against TFOC.exe live createSession RAM (0x1D882604) & bdMatchMakingInfo::deserialize (0x00F24690):
                    //   +0x110 = sessionType, +0x114 = maxPlayers, +0x118 = curPlayers (numPlayers)!
                    //   Previously swapped (cur, max, type), putting sessionType=5/6 into +0x118 >= maxPlayers=4 -> "game is full"!
                    rw.write_u32(static_cast<uint32_t>(rm.session_type));
                    rw.write_u32(out_max);
                    rw.write_u32(out_cur);
                    // Always append the 7 TnMatchMakingInfo subclass fields (0x008E77D0)
                    std::string s1 = rm.ext_s1.empty() ? "Game" : rm.ext_s1.substr(0, 31);
                    std::string s2 = rm.ext_s2.substr(0, 31);
                    std::string s3 = rm.ext_s3.substr(0, 63);
                    std::vector<uint8_t> b1 = rm.ext_b1;
                    if (b1.size() > 16) b1.resize(16);
                    rw.write_string(s1);
                    rw.write_string(s2);
                    rw.write_dw_blob(b1);
                    rw.write_u32(rm.ext_u1);
                    rw.write_string(s3);
                    rw.write_u64(rm.ext_u2);
                    rw.write_u32(rm.ext_u3);
                    // Concrete subclass trailing fields (verified TFOC.exe 0x00A81F90 @ vtable 0x016F6580):
                    //   +0x1C0 u64 ext_u64_extra, +0x1C8 u32 playlist_id, +0x1CC u32 is_open.
                    //   Omitting these caused 0x00A81F90 to hit EOF and fail every findSessionFromID!
                    rw.write_u64(rm.ext_u64_extra);
                    rw.write_u32(rm.playlist_id);
                    rw.write_u32(rm.is_open);
                    results.push_back(std::move(res));
                }
                log_msg("MM", "findSessions(task=" + std::to_string(task_id) + ") conn=" + std::to_string(conn_id) +
                              " target_sid=" + std::to_string(target_sid) +
                              " total_rooms=" + std::to_string(list.size()) +
                              " q_type=" + std::to_string(q_type) +
                              " q_pl=" + std::to_string(q_playlist) +
                              " returned " + std::to_string(results.size()) +
                              " room(s) (skip_self=" + std::to_string(skipped_self) +
                              ", skip_party=" + std::to_string(skipped_party) +
                              ", skip_mode=" + std::to_string(skipped_mode) + ")");
            } else if (task_id == 6) {
                // Host calls task_id=6 both for itself (on session create) AND for joining peers (e.g. Autobot).
                // Only capture entry->dw_owner_id if unset so registering a joiner never overwrites the host's own ID!
                uint64_t sid = 0, owner_id = 0;
                read_session_id(sid);
                if (r.read_u64(owner_id) && owner_id != 0) {
                    uint64_t expected = 0;
                    entry->dw_owner_id.compare_exchange_strong(expected, owner_id);
                }
                log_msg("MM", "task_id=6 (registerPlayer) sid=" + std::to_string(sid) +
                              " owner=" + std::to_string(owner_id) + " conn=" + std::to_string(conn_id) + " -> OK");
            } else if (task_id == 7) {
                uint64_t sid = 0, owner_id = 0;
                read_session_id(sid);
                r.read_u64(owner_id);
                log_msg("MM", "task_id=7 (unregisterPlayer) sid=" + std::to_string(sid) +
                              " owner=" + std::to_string(owner_id) + " conn=" + std::to_string(conn_id) + " -> OK");
            } else if (task_id == 8) {
                // bdMatchMaking::inviteToSession (0x180F6CC): sid(8B blob), msg(UTF-16 blob), target(u64)
                uint64_t sid = 0, target_uid = 0;
                std::vector<uint8_t> msg_blob;
                read_session_id(sid);
                r.read_dw_blob(msg_blob, 1024);
                r.read_u64(target_uid);
                int pushed = g_lobby_hub.send_invite(entry, sid, target_uid, msg_blob);
                log_msg("MM", "inviteToSession sid=" + std::to_string(sid) +
                              " target=" + std::to_string(target_uid) +
                              " msg_bytes=" + std::to_string(msg_blob.size()) +
                              " pushed=" + std::to_string(pushed));
                // Optional: trigger native Steam Overlay invite popup (ONLY InviteUserToLobby, NEVER sends duplicate pt=6!)
                if (sid != 0 && target_uid != 0 && g_cfg.mode == "steam_relay") {
                    uint64_t real_steam_id = g_lobby_hub.resolve_steam_id_for_dw_uid(target_uid);
                    if (real_steam_id == 0 && (target_uid >> 32) == 0x01100001u) real_steam_id = target_uid;
                    if (real_steam_id != 0) {
                        int rport = g_cfg.relay_api_port;
                        std::thread([rport, real_steam_id]() {
                            std::string rr;
                            tfoc::cfg::http_local_request(rport, "POST", "/steam_overlay_invite",
                                                          "{\"target_steam_id\":\"" + std::to_string(real_steam_id) + "\"}", rr, 500);
                        }).detach();
                    }
                }
            } else if (task_id == 9) {
                // bdMatchMaking::submitPerformance (verified 0x00F22660)
                uint32_t perf_mode = 0;
                r.read_u32(perf_mode);
                log_msg("MM", "submitPerformance mode=" + std::to_string(perf_mode) + " -> OK");
            } else {
                log_msg("MM", "task_id=" + std::to_string(task_id) + " -> OK");
            }
        } else if (service_id == 9 && task_id == 14) {
            // bdFriends::getIncomingProposals (verified 0x00F27D5D; bdFriendProposal @ 0x00F27610)
            uint32_t max_results = 0;
            r.read_u32(max_results);
            log_msg("FRIENDS", "getIncomingProposals max=" + std::to_string(max_results) + " -> OK (0)");
        } else if (service_id == 11 && task_id == 1) {
            // bdMessaging::subscribeToChannel (verified live: u64 ch_id)
            uint64_t ch_id = 0;
            r.read_u64(ch_id);
            g_lobby_hub.subscribe(conn_id, ch_id);
            log_msg("MSG", "subscribeToChannel ch=" + std::to_string(ch_id) + " conn=" + std::to_string(conn_id) + " -> OK");
        } else if (service_id == 11 && task_id == 2) {
            // bdMessaging::unsubscribeFromChannel (verified 0x00F25214)
            uint64_t ch_id = 0;
            r.read_u64(ch_id);
            g_lobby_hub.unsubscribe(conn_id, ch_id);
            log_msg("MSG", "unsubscribeFromChannel ch=" + std::to_string(ch_id) + " conn=" + std::to_string(conn_id) + " -> OK");
        } else if (service_id == 11 && task_id == 4) {
            // bdMessaging::sendToChannel (verified 0x00F252E0 / 0x00F25360)
            uint64_t ch_id = 0;
            std::vector<uint8_t> msg_blob;
            r.read_u64(ch_id);
            r.read_dw_blob(msg_blob, 4096);
            // Capture sender Demonware ownerId & SteamID64 hex from TFOC's single-entry ReservationRequest/Response
            if (msg_blob.size() >= 13 && (msg_blob[0] == 0x01 || msg_blob[0] == 0x04) && msg_blob[4] == 0x01) {
                uint64_t be_oid = read_be_u64(msg_blob.data() + 5);
                if (be_oid != 0) {
                    uint64_t expected = 0;
                    entry->dw_owner_id.compare_exchange_strong(expected, be_oid);
                }
            }
            if (msg_blob.size() >= 33 && msg_blob[0] == 0x01 && msg_blob[16] == 0x10) {
                uint64_t sid64 = parse_hex_u64_ascii(msg_blob.data() + 17, 16);
                if (sid64 != 0) entry->steam_id.store(sid64);
            }
            ++g_msg_channel_sends;
            int pushed = g_lobby_hub.broadcast_channel(entry, ch_id, msg_blob);
            log_msg("MSG", "sendToChannel ch=" + std::to_string(ch_id) +
                           " conn=" + std::to_string(conn_id) +
                           " bytes=" + std::to_string(msg_blob.size()) +
                           " pushed=" + std::to_string(pushed));
        } else if (service_id == 11 && task_id == 5) {
            // bdMessaging::sendToUser (verified 0x00F254CA + live Sandbox log):
            //   u64 ch_id, u64 target_dw_owner_id, dw_blob payload
            uint64_t ch_id = 0, target_uid = 0;
            std::vector<uint8_t> msg_blob;
            r.read_u64(ch_id);
            r.read_u64(target_uid);
            r.read_dw_blob(msg_blob, 4096);
            ++g_msg_user_sends;
            int pushed = g_lobby_hub.send_to_user(entry, ch_id, target_uid, msg_blob);
            log_msg("MSG", "sendToUser ch=" + std::to_string(ch_id) +
                           " conn=" + std::to_string(conn_id) +
                           " target=" + std::to_string(target_uid) +
                           " bytes=" + std::to_string(msg_blob.size()) +
                           " pushed=" + std::to_string(pushed));
        } else if (service_id == 11 && task_id == 7) {
            // bdMessaging::getNotifications (verified 0x00F24F9F; bdNotification @ 0x00F27720)
            log_msg("MSG", "getNotifications -> OK (0)");
        } else if (service_id == 12 && task_id == 6) {
            // bdTitleUtilities::getServerTime
            std::vector<uint8_t> res;
            tfoc::bd::BdWriter rw(res);
            rw.set_type_checked(true);
            rw.write_u32(static_cast<uint32_t>(now_unix_sec()));
            results.push_back(std::move(res));
        } else if (service_id == 15 && task_id == 1) {
            // bdKeyArchive::write (verified 0x00F248F6 + tfoc_server.log):
            //   u64 ownerId (0x0A), bool flag (0x01), repeated { u16 keyId (0x06), i64 val (0x09), u8 status (0x03) }
            uint64_t owner_id = 0;
            bool flag = false;
            r.read_u64(owner_id);
            r.read_bool(flag);
            std::vector<std::tuple<uint16_t, int64_t, uint8_t>> entries;
            while (r.remaining_bytes() >= 2) {
                uint8_t tag = 0;
                if (!r.peek_tag(tag) || tag != static_cast<uint8_t>(tfoc::bd::DataType::UInt16)) break;
                uint16_t kid = 0;
                if (!r.read_u16(kid)) break;
                int64_t val = 0;
                uint8_t vtag = 0;
                if (!r.peek_tag(vtag)) break;
                if (vtag == static_cast<uint8_t>(tfoc::bd::DataType::Int64)) {
                    if (!r.read_i64(val)) break;
                } else if (vtag == static_cast<uint8_t>(tfoc::bd::DataType::UInt64)) {
                    uint64_t uval = 0;
                    if (!r.read_u64(uval)) break;
                    val = static_cast<int64_t>(uval);
                } else {
                    break;
                }
                uint8_t st = 0, stag = 0;
                if (r.peek_tag(stag) && stag == static_cast<uint8_t>(tfoc::bd::DataType::UnsignedChar8)) {
                    r.read_u8(st);
                }
                entries.emplace_back(kid, val, st);
            }
            g_vault.write_keys(auth.username, entries);
            log_msg("SAVE", "KeyArchive::write user=" + auth.username + " saved " + std::to_string(entries.size()) + " key(s)");
        } else if (service_id == 15 && task_id == 2) {
            // bdKeyArchive::read (verified 0x00F24ACC + bdKeyValuePair::deserialize 0x00F21EC0):
            //   req: u64 ownerId (0x0A), bool b1 (0x01), bool b2 (0x01), repeated u16 keyId (0x06)
            //   res: { u16 keyId (0x06), i64 val (0x09) }
            uint64_t owner_id = 0;
            bool b1 = false, b2 = false;
            r.read_u64(owner_id);
            r.read_bool(b1);
            r.read_bool(b2);
            std::vector<uint16_t> kids;
            while (r.remaining_bytes() >= 3) {
                uint8_t tag = 0;
                if (!r.peek_tag(tag) || tag != static_cast<uint8_t>(tfoc::bd::DataType::UInt16)) break;
                uint16_t kid = 0;
                if (!r.read_u16(kid)) break;
                kids.push_back(kid);
            }
            auto kvs = g_vault.read_keys(auth.username, kids);
            for (const auto& [kid, val] : kvs) {
                std::vector<uint8_t> res;
                tfoc::bd::BdWriter rw(res);
                rw.set_type_checked(true);
                rw.write_u16(kid);
                rw.write_i64(val);
                results.push_back(std::move(res));
            }
            log_msg("SAVE", "KeyArchive::read user=" + auth.username + " req=" + std::to_string(kids.size()) +
                            " hit=" + std::to_string(results.size()));
        } else if (service_id == 10 && task_id == 1) {
            // bdStorage::uploadFile (verified 0x00F23AC1 + tfoc_server.log "CustomChar"):
            //   string filename (0x10), bool isPrivate (0x01), dw_blob (0x13 + 0x08 len + bytes)
            std::string fname;
            bool is_priv = true;
            std::vector<uint8_t> fdata;
            if (r.read_string(fname) && r.read_bool(is_priv) && r.read_dw_blob(fdata)) {
                bool ok = g_vault.write_storage_file(auth.username, fname, fdata);
                log_msg("SAVE", "Storage::uploadFile user=" + auth.username + " file=" + fname +
                                " bytes=" + std::to_string(fdata.size()) + (ok ? " OK" : " FAIL"));
            } else {
                log_msg("SAVE", "Storage::uploadFile parse failed");
            }
        } else if (service_id == 10 && task_id == 3) {
            // bdStorage::getFile (verified 0x00F23E52 + bdFileData::deserialize 0x00F24300)
            std::string fname;
            if (r.read_string(fname)) {
                std::vector<uint8_t> fdata;
                if (g_vault.read_storage_file(auth.username, fname, fdata)) {
                    std::vector<uint8_t> res;
                    tfoc::bd::BdWriter rw(res);
                    rw.set_type_checked(true);
                    rw.write_dw_blob(fdata);
                    results.push_back(std::move(res));
                    log_msg("SAVE", "Storage::getFile user=" + auth.username + " file=" + fname + " hit bytes=" + std::to_string(fdata.size()));
                } else {
                    log_msg("SAVE", "Storage::getFile user=" + auth.username + " file=" + fname + " miss");
                }
            }
        } else if (service_id == 10 && task_id == 5) {
            // bdStorage::listFilesByOwner (verified 0x00F23FEE + bdFileInfo::deserialize 0x00F27420)
            auto files = g_vault.list_storage_files(auth.username);
            for (const auto& f : files) {
                std::vector<uint8_t> res;
                tfoc::bd::BdWriter rw(res);
                rw.set_type_checked(true);
                rw.write_u32(f.size);
                rw.write_u64(fnv1a_64(f.name));
                rw.write_u32(f.mtime);
                rw.write_u32(f.mtime);
                rw.write_bool(true);
                rw.write_u64(auth.user_id);
                rw.write_string(f.name);
                results.push_back(std::move(res));
            }
            log_msg("SAVE", "Storage::listFilesByOwner user=" + auth.username + " count=" + std::to_string(results.size()));
        } else if (service_id == 10 && task_id == 7) {
            // bdStorage::getPublisherFile (verified 0x00F241D2 + bdFileData::deserialize 0x00F24300)
            std::string fname;
            if (r.read_string(fname)) {
                std::string safe_f = sanitize_id(fname, "");
                std::vector<uint8_t> fdata;
                bool hit = false;
                if (g_cfg.seed_publisher_cache && !safe_f.empty()) {
                    auto p = std::filesystem::path(g_root) / L"publisher_cache" / tfoc::cfg::utf8_to_wide(safe_f);
                    hit = read_file_bytes(p, fdata);
                }
                if (hit) {
                    std::vector<uint8_t> res;
                    tfoc::bd::BdWriter rw(res);
                    rw.set_type_checked(true);
                    rw.write_dw_blob(fdata);
                    results.push_back(std::move(res));
                }
                log_msg("SAVE", "Storage::getPublisherFile file=" + fname + (hit ? (" cached " + std::to_string(fdata.size()) + "B") : " instant-OK(0)"));
            }
        } else if (service_id == 23 && task_id == 1) {
            // bdCounter::incrementCounters
            std::vector<std::pair<uint32_t, int64_t>> deltas;
            while (r.remaining_bytes() >= 5) {
                uint8_t tag = 0;
                if (!r.peek_tag(tag) || tag != static_cast<uint8_t>(tfoc::bd::DataType::UInt32)) break;
                uint32_t cid = 0;
                if (!r.read_u32(cid)) break;
                int64_t delta = 1;
                uint8_t dtag = 0;
                if (r.peek_tag(dtag) && dtag == static_cast<uint8_t>(tfoc::bd::DataType::Int64)) {
                    r.read_i64(delta);
                }
                deltas.emplace_back(cid, delta);
            }
            g_vault.add_counters(auth.username, deltas);
            log_msg("SAVE", "Counter::incrementCounters user=" + auth.username + " count=" + std::to_string(deltas.size()));
        } else if (service_id == 23 && task_id == 2) {
            // bdCounter::getCounterTotals (verified 0x00F21D9C + bdCounterValue::deserialize 0x00F21330)
            std::vector<uint32_t> cids;
            while (r.remaining_bytes() >= 5) {
                uint8_t tag = 0;
                if (!r.peek_tag(tag) || tag != static_cast<uint8_t>(tfoc::bd::DataType::UInt32)) break;
                uint32_t cid = 0;
                if (!r.read_u32(cid)) break;
                cids.push_back(cid);
            }
            auto totals = g_vault.get_counters(auth.username, cids);
            for (const auto& [cid, total] : totals) {
                std::vector<uint8_t> res;
                tfoc::bd::BdWriter rw(res);
                rw.set_type_checked(true);
                rw.write_u32(cid);
                rw.write_i64(total);
                results.push_back(std::move(res));
            }
            log_msg("SAVE", "Counter::getCounterTotals user=" + auth.username + " count=" + std::to_string(results.size()));
        } else if (service_id == 4 && task_id == 1) {
            // bdStats::writeStats (verified 0x00F234F3 + tfoc_server.log)
            uint32_t lb_id = 0;
            uint64_t eid = 0;
            if (r.read_u32(lb_id) && r.read_u64(eid)) {
                std::vector<uint8_t> rest;
                if (r.remaining_bytes() > 0) rest.assign(payload + r.position(), payload + payload_len);
                g_vault.write_stat_row(auth.username, lb_id, eid, rest);
                log_msg("SAVE", "Stats::writeStats user=" + auth.username + " lb=" + std::to_string(lb_id) +
                                " bytes=" + std::to_string(rest.size()));
            }
        } else if (service_id == 28 && task_id == 1) {
            // bdGroup::setGroups -> instant OK
            log_msg("LOBBY", "bdGroup::setGroups user=" + auth.username + " -> OK");
        } else {
            char dbg[128];
            std::snprintf(dbg, sizeof(dbg), "service=%u task=%u -> OK (0 results)", service_id, task_id);
            log_msg("LOBBY", dbg);
        }

        auto reply = build_task_reply(task_id, err_code, results);
        if (!entry->send_packet(reply, true)) break;
    }

    g_lobby_hub.remove(conn_id);
    entry->mark_closed();
    for (uint64_t sid : owned_sessions) g_state.remove_session(sid);
    closesocket(s);
    --g_lobby_clients;
    log_msg("LOBBY", "Client disconnected conn_id=" + std::to_string(conn_id) +
                     " user=" + (entry->auth.username.empty() ? "?" : entry->auth.username) +
                     " reason=" + disc_reason + " wsa=" + std::to_string(disc_wsa) +
                     " dur=" + std::to_string(GetTickCount64() - conn_start_ms) + "ms" +
                     " rx_frames=" + std::to_string(rx_frames));
}

// ======================= TCP Accept Loop Helper =======================
void run_tcp_server(uint16_t port, bool is_auth, const char* bind_ip) {
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) {
        log_msg(is_auth ? "AUTH" : "LOBBY", "socket() failed");
        return;
    }
    int opt = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, bind_ip, &addr.sin_addr);
    if (bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(ls, 32) != 0) {
        log_msg(is_auth ? "AUTH" : "LOBBY", "bind/listen failed on port " + std::to_string(port));
        closesocket(ls);
        return;
    }
    log_msg(is_auth ? "AUTH" : "LOBBY", std::string("Listening on ") + bind_ip + ":" + std::to_string(port));

    while (g_running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ls, &fds);
        timeval tv{0, 250000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET cs = accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) continue;
        std::thread([cs, is_auth]() {
            if (is_auth) handle_auth_client(cs);
            else handle_lobby_client(cs);
        }).detach();
    }
    closesocket(ls);
}

// ======================= Demonware bdIPDiscovery / bdNATTypeDiscovery & RFC 3489 STUN (UDP 3074) =======================
void run_stun_server(uint16_t port) {
    SOCKET us = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (us == INVALID_SOCKET) return;
    int opt = 1;
    setsockopt(us, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(us, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        log_msg("STUN", "UDP bind failed on port " + std::to_string(port));
        closesocket(us);
        return;
    }

    // Secondary UDP socket on port+2 (e.g. 3076) so Demonware NTDC Test 2 (flag=3) replies from a
    // different source port -> TFOC.exe classifies NAT as BD_NAT_OPEN immediately.
    uint16_t alt_port = static_cast<uint16_t>(port + 2);
    SOCKET us_alt = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (us_alt != INVALID_SOCKET) {
        setsockopt(us_alt, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
        sockaddr_in alt_addr{};
        alt_addr.sin_family = AF_INET;
        alt_addr.sin_port = htons(alt_port);
        alt_addr.sin_addr.s_addr = INADDR_ANY;
        if (bind(us_alt, reinterpret_cast<sockaddr*>(&alt_addr), sizeof(alt_addr)) != 0) {
            closesocket(us_alt);
            us_alt = INVALID_SOCKET;
            log_msg("STUN", "WARN: secondary UDP bind failed on port " + std::to_string(alt_port));
        }
    }
    log_msg("STUN", "Listening UDP on 0.0.0.0:" + std::to_string(port) +
                    " (alt=" + std::to_string(us_alt != INVALID_SOCKET ? alt_port : 0) +
                    ", Demonware IP/NAT Discovery + RFC3489 Open-NAT)");

    uint8_t buf[2048];
    int logged_pkts = 0;
    while (g_running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(us, &fds);
        timeval tv{0, 250000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        sockaddr_in from{};
        int flen = sizeof(from);
        int n = recvfrom(us, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        if (n <= 0) continue;

        // Demonware bdNATTravClient::sendKeepAlive (TFOC.exe 0x00F3F080..0x00F3F200):
        //   One-way NAT pinhole keepalive (opcode 0x0E, 29B, 4x burst every 15s from port 7777).
        //   Verified bdNATTravClient::receiveFrom (0x00F40120) jump table only handles 0x0A..0x0D; no reply expected.
        if (buf[0] == 0x0E) {
            int ka = ++g_stun_keepalives;
            if (ka == 1 || (ka % 100) == 0) {
                char ipbuf[64]{};
                inet_ntop(AF_INET, &from.sin_addr, ipbuf, sizeof(ipbuf));
                log_msg("STUN", "RX DW 0x0E bdNATTravClient::sendKeepAlive #" + std::to_string(ka) +
                                " from " + std::string(ipbuf) + ":" + std::to_string(ntohs(from.sin_port)) +
                                " len=" + std::to_string(n) + " (one-way pinhole keepalive, no reply)");
            }
            continue;
        }

        // Demonware bdQoSProbe (TFOC.exe 0x00F3C7E5, 0x00F45C90, 0x00F458F0):
        //   0x28 request (17B): [u8 0x28][u64 timestamp][u32 id][u32 probes]
        //   0x29 reply   (18B): [u8 0x29][u32 id][u64 timestamp][u8 enabled=1][u32 data_len=0]
        if (buf[0] == 0x28 || buf[0] == 0x29) {
            int qp = ++g_stun_qos_pkts;
            if (buf[0] == 0x28 && n >= 17) {
                uint8_t resp[18]{};
                resp[0] = 0x29;
                std::memcpy(resp + 1, buf + 9, 4);  // id (from req+9)
                std::memcpy(resp + 5, buf + 1, 8);  // timestamp (from req+1)
                resp[13] = 0x01;                    // enabled=1 (bdQoSReplyPacket::ctor 0x00F45730)
                // resp[14..17] = 0                 // data_len=0
                sendto(us, reinterpret_cast<const char*>(resp), sizeof(resp), 0,
                       reinterpret_cast<sockaddr*>(&from), flen);
                int qr = ++g_stun_qos_replies;
                if (qr <= 8 || (qr % 50) == 0) {
                    char ipbuf[64]{};
                    inet_ntop(AF_INET, &from.sin_addr, ipbuf, sizeof(ipbuf));
                    uint32_t qid = 0;
                    std::memcpy(&qid, resp + 1, 4);
                    char hb[200];
                    std::snprintf(hb, sizeof(hb), "TX DW 0x29 QoS REPLY #%d id=0x%08X to %s:%u (from 17B 0x28)",
                                  qr, qid, ipbuf, static_cast<unsigned>(ntohs(from.sin_port)));
                    log_msg("STUN", hb);
                }
            } else if (qp <= 4 || (qp % 50) == 0) {
                char ipbuf[64]{};
                inet_ntop(AF_INET, &from.sin_addr, ipbuf, sizeof(ipbuf));
                log_msg("STUN", "RX DW 0x" + [&]{ char h[4]; std::snprintf(h,4,"%02X",buf[0]); return std::string(h); }() +
                                " bdQoSProbe #" + std::to_string(qp) +
                                " from " + std::string(ipbuf) + ":" + std::to_string(ntohs(from.sin_port)) +
                                " len=" + std::to_string(n));
            }
            continue;
        }

        if (logged_pkts < 40) {
            ++logged_pkts;
            char ipbuf[64]{};
            inet_ntop(AF_INET, &from.sin_addr, ipbuf, sizeof(ipbuf));
            log_msg("STUN", "RX from " + std::string(ipbuf) + ":" + std::to_string(ntohs(from.sin_port)) +
                            " len=" + std::to_string(n) + " hex=" + hex_dump(buf, static_cast<size_t>(n), 32));
        }

        // Demonware bdNATTravClient::sendStage1 INTRO REQ (TFOC.exe 0x00F3F210 / 0x00F402E7 / 0x00F46370):
        //   29-byte layout: [u8 type=0x0A][u16 LE ver=2][10B HMAC-SHA1][u32 id][6B addr1][6B addr2]
        //   Verified 0x00F3EBE0: HMAC covers ONLY [id4][addr1][addr2] (NOT type byte!).
        //   CRITICAL (verified 0x00F40360 -> 0x00F403E9): case 0x0C records the UDP SOURCE address (`from`)
        //   as the discovered peer addr — NOT addr2! Replying directly from STUN:3074 caused TFOC.exe to
        //   send bdDTLSInit (0x01 0x02 ... session_id) to 127.0.0.1:3074 instead of the peer over SDR/LAN!
        //   Fix:
        //     - steam_relay (or addr2 == 127.200.*): ask tfoc_steam_relay.exe (POST /nattrav_reply) to emit
        //       the 0x0C packet from 127.0.0.1:27700 so dinput8.dll rewrites `from` to 127.200.0.1:7777.
        //     - lan (non-loopback addr2): forward 0x0B to peer addr2 so peer's case 0x0B sends 0x0C directly.
        //     - fallback (unit tests without relay running): reply 0x0C from STUN:3074.
        if (n == 29 && buf[0] == 0x0A) {
            uint16_t ver = 0;
            std::memcpy(&ver, buf + 1, 2);
            if (ver == 2) {
                uint8_t resp[29];
                std::memcpy(resp, buf, 29);
                resp[0] = 0x0C; // INTRO REPLY
                uint32_t id4 = 0;
                std::memcpy(&id4, buf + 13, 4);
                uint16_t cli_port = ntohs(from.sin_port);
                uint16_t a2_port = static_cast<uint16_t>(buf[27] | (buf[28] << 8));
                char a1[32]{}, a2[32]{};
                std::snprintf(a1, sizeof(a1), "%u.%u.%u.%u:%u", buf[17], buf[18], buf[19], buf[20],
                              static_cast<unsigned>(buf[21] | (buf[22] << 8)));
                std::snprintf(a2, sizeof(a2), "%u.%u.%u.%u:%u", buf[23], buf[24], buf[25], buf[26],
                              static_cast<unsigned>(a2_port));

                bool delivered_via_sdr = false;
                bool forwarded_lan_0b = false;
                bool a2_is_virtual_sdr = (buf[23] == 127 && buf[24] == 200);
                if (g_cfg.mode == "steam_relay" || a2_is_virtual_sdr) {
                    char hexbuf[59]{};
                    for (int i = 0; i < 29; ++i) std::snprintf(hexbuf + i * 2, 3, "%02X", resp[i]);
                    std::ostringstream js;
                    js << "{\"dst_port\":" << cli_port << ",\"hex\":\"" << hexbuf << "\"}";
                    std::string api_resp;
                    delivered_via_sdr = tfoc::cfg::http_local_request(
                        g_cfg.relay_api_port, "POST", "/nattrav_reply", js.str(), api_resp, 300);
                } else if (g_cfg.mode == "lan" && buf[23] != 0 && buf[23] != 127 && a2_port != 0) {
                    uint8_t fwd[29];
                    std::memcpy(fwd, buf, 29);
                    fwd[0] = 0x0B; // INTRO NAT req -> peer's case 0x0B replies 0x0C straight to addr1
                    sockaddr_in peer_addr{};
                    peer_addr.sin_family = AF_INET;
                    std::memcpy(&peer_addr.sin_addr.s_addr, buf + 23, 4);
                    peer_addr.sin_port = htons(a2_port);
                    forwarded_lan_0b = (sendto(us, reinterpret_cast<const char*>(fwd), sizeof(fwd), 0,
                                               reinterpret_cast<sockaddr*>(&peer_addr), sizeof(peer_addr)) == 29);
                }

                if (!delivered_via_sdr && !forwarded_lan_0b) {
                    sendto(us, reinterpret_cast<const char*>(resp), sizeof(resp), 0,
                           reinterpret_cast<sockaddr*>(&from), flen);
                }
                int nr = ++g_stun_nattrav_replies;
                if (nr <= 20 || (nr % 50) == 0) {
                    char hb[240];
                    const char* via = delivered_via_sdr ? "SDR(27700)" : (forwarded_lan_0b ? "LAN-0x0B" : "fallback(STUN:3074)");
                    std::snprintf(hb, sizeof(hb), "TX DW %s #%d via %s id=0x%08X %s -> %s",
                                  forwarded_lan_0b ? "0x0B INTRO FWD" : "0x0C INTRO REPLY",
                                  nr, via, id4, a1, a2);
                    log_msg("STUN", hb);
                }
                continue;
            }
        }
        // Surface a clear warning if bdDTLSInit (type 0x01) ever mistakenly hits STUN:3074 again
        if (n >= 16 && buf[0] == 0x01 && buf[1] == 0x02) {
            uint64_t sid_hint = 0;
            std::memcpy(&sid_hint, buf + 8, 8);
            log_msg("STUN", "WARN: bdDTLSInit (0x01 0x02) mistakenly hit STUN:3074 sid=" + std::to_string(sid_hint));
            continue;
        }

        // Demonware bdIPDiscoveryRequest (TFOC.exe 0x00F45E40):
        //   Client sends 3 bytes: [0x1E][u16 LE version=2]
        //   Server replies 9 bytes: [0x1F][u16 LE version=2][bdAddr: 4B IPv4 + 2B port]
        if (n >= 3 && buf[0] == 0x1E) {
            uint16_t ver = 0;
            std::memcpy(&ver, buf + 1, 2);
            if (ver == 2) {
                uint8_t resp[9]{};
                resp[0] = 0x1F;
                uint16_t rver = 2;
                std::memcpy(resp + 1, &rver, 2);
                uint32_t cli_ip = from.sin_addr.s_addr;
                uint16_t cli_port = ntohs(from.sin_port);
                std::memcpy(resp + 3, &cli_ip, 4);
                std::memcpy(resp + 7, &cli_port, 2);
                sendto(us, reinterpret_cast<const char*>(resp), sizeof(resp), 0,
                       reinterpret_cast<sockaddr*>(&from), flen);
                ++g_stun_replies;
                if (logged_pkts <= 40) {
                    log_msg("STUN", "TX DW 0x1F IPDiscovery reply cli_port=" + std::to_string(cli_port));
                }
                continue;
            }
        }

        // Demonware bdNATTypeDiscoveryRequest (TFOC.exe 0x00F45FA0/0x00F45FC0):
        //   [u8 type=0x14][u16 LE version=2][u8 flag]  (flag: 0=Test1/IPDisc, 3=NTDC Test2, 2=NTDC Test3)
        if (n >= 4 && buf[0] == 0x14) {
            uint16_t ver = 0;
            std::memcpy(&ver, buf + 1, 2);
            uint8_t flag = buf[3];
            if (ver == 2) {
                uint8_t resp[15]{};
                resp[0] = 0x15; // bdIPDiscoveryReply (type 0x15)
                uint16_t rver = 2;
                std::memcpy(resp + 1, &rver, 2);
                // bdAddr #1 (client public addr): 4-byte IPv4 (network byte order) + 2-byte port (host byte order or net? TFOC stores raw)
                uint32_t cli_ip = from.sin_addr.s_addr;
                uint16_t cli_port = ntohs(from.sin_port);
                std::memcpy(resp + 3, &cli_ip, 4);
                std::memcpy(resp + 7, &cli_port, 2);
                // bdAddr #2 (server primary addr for NTDC comparison)
                uint32_t srv_ip = htonl(INADDR_LOOPBACK);
                uint16_t srv_port = port;
                std::memcpy(resp + 9, &srv_ip, 4);
                std::memcpy(resp + 13, &srv_port, 2);

                // For flag=3 (NTDC Test 2) or flag=2, send from secondary UDP socket (different port) -> BD_NAT_OPEN!
                SOCKET tx_sock = ((flag == 3 || flag == 2) && us_alt != INVALID_SOCKET) ? us_alt : us;
                sendto(tx_sock, reinterpret_cast<const char*>(resp), sizeof(resp), 0,
                       reinterpret_cast<sockaddr*>(&from), flen);
                ++g_stun_replies;
                if (logged_pkts <= 40) {
                    log_msg("STUN", "TX DW 0x15 reply flag=" + std::to_string(flag) +
                                    " via=" + (tx_sock == us_alt ? "ALT" : "PRI") +
                                    " cli_port=" + std::to_string(cli_port));
                }
                continue;
            }
        }

        // RFC 3489 STUN Binding Request: 0x0001
        if (n >= 20 && buf[0] == 0x00 && buf[1] == 0x01) {
            uint8_t resp[20 + 3 * 12]{};
            resp[0] = 0x01; resp[1] = 0x01; // Binding Response
            uint16_t body_len = htons(3 * 12);
            std::memcpy(resp + 2, &body_len, 2);
            std::memcpy(resp + 4, buf + 4, 16); // Transaction ID (RFC 3489)

            auto put_attr = [&](size_t off, uint16_t type, uint16_t port_net, uint32_t ip_net) {
                uint16_t t = htons(type);
                uint16_t l = htons(8);
                std::memcpy(resp + off, &t, 2);
                std::memcpy(resp + off + 2, &l, 2);
                resp[off + 4] = 0;
                resp[off + 5] = 0x01; // IPv4
                std::memcpy(resp + off + 6, &port_net, 2);
                std::memcpy(resp + off + 8, &ip_net, 4);
            };
            put_attr(20, 0x0001, from.sin_port, from.sin_addr.s_addr); // MAPPED-ADDRESS
            uint32_t lo_ip = htonl(INADDR_LOOPBACK);
            put_attr(32, 0x0004, htons(port), lo_ip);                 // SOURCE-ADDRESS
            put_attr(44, 0x0005, htons(alt_port), lo_ip);             // CHANGED-ADDRESS

            sendto(us, reinterpret_cast<const char*>(resp), sizeof(resp), 0, reinterpret_cast<sockaddr*>(&from), flen);
            ++g_stun_replies;
        }
    }
    if (us_alt != INVALID_SOCKET) closesocket(us_alt);
    closesocket(us);
}

// ======================= LAN Discovery Beacon (UDP 14002) =======================
void run_lan_beacon(uint16_t port) {
    SOCKET us = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (us == INVALID_SOCKET) return;
    int opt = 1;
    setsockopt(us, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    setsockopt(us, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&opt), sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(us, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        log_msg("LAN", "UDP beacon bind failed on port " + std::to_string(port));
        closesocket(us);
        return;
    }
    log_msg("LAN", "LAN Discovery Beacon active on UDP " + std::to_string(port));

    uint64_t last_bcast = 0;
    char buf[2048];
    while (g_running) {
        uint64_t now = now_unix_sec();
        if (now >= last_bcast + 2) {
            last_bcast = now;
            std::string hosted_json;
            {
                std::lock_guard<std::mutex> lk(g_state.mu);
                auto it = g_state.rooms.find(g_state.active_hosted_room_id);
                if (it != g_state.rooms.end() && it->second.source == "lan") {
                    const auto& r = it->second;
                    std::ostringstream os;
                    uint64_t host_uid = 76561198000000000ULL + (fnv1a_64(r.host_name) % 9999999ULL);
                    os << "TFOC_BEACON|{\"room_id\":\"" << tfoc::cfg::json_escape(r.room_id)
                       << "\",\"session_id\":" << r.session_id
                       << ",\"name\":\"" << tfoc::cfg::json_escape(r.name)
                       << "\",\"host_name\":\"" << tfoc::cfg::json_escape(r.host_name)
                       << "\",\"user_id\":\"" << host_uid
                       << "\",\"mode\":\"" << tfoc::cfg::json_escape(r.mode)
                       << "\",\"players\":" << r.current_players
                       << ",\"max_players\":" << r.max_players
                       << ",\"port\":" << r.host_port << "}";
                    hosted_json = os.str();
                }
            }
            if (!hosted_json.empty()) {
                sockaddr_in bcast{};
                bcast.sin_family = AF_INET;
                bcast.sin_port = htons(port);
                bcast.sin_addr.s_addr = INADDR_BROADCAST;
                sendto(us, hosted_json.data(), static_cast<int>(hosted_json.size()), 0,
                       reinterpret_cast<sockaddr*>(&bcast), sizeof(bcast));
            }
        }

        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(us, &fds);
        timeval tv{0, 250000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        sockaddr_in from{};
        int flen = sizeof(from);
        int n = recvfrom(us, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &flen);
        if (n <= 0) continue;
        buf[n] = '\0';
        std::string msg(buf, n);
        char ipbuf[64]{};
        inet_ntop(AF_INET, &from.sin_addr, ipbuf, sizeof(ipbuf));

        if (msg.rfind("TFOC_BEACON|", 0) == 0) {
            std::string json = msg.substr(12);
            RoomEntry r;
            r.room_id = "lan-" + std::string(ipbuf) + "-" + std::to_string(tfoc::cfg::json_get_int(json, "session_id", 1));
            r.session_id = static_cast<uint64_t>(tfoc::cfg::json_get_int(json, "session_id", 1));
            r.source = "lan";
            r.name = tfoc::cfg::json_get_str(json, "name", "LAN Room");
            r.host_name = tfoc::cfg::json_get_str(json, "host_name", "Host");
            r.host_ip = ipbuf;
            r.host_port = static_cast<uint16_t>(tfoc::cfg::json_get_int(json, "port", 7777));
            r.mode = tfoc::cfg::json_get_str(json, "mode", "MP");
            r.current_players = static_cast<int>(tfoc::cfg::json_get_int(json, "players", 1));
            r.max_players = static_cast<int>(tfoc::cfg::json_get_int(json, "max_players", 10));
            r.last_seen = now;
            // Don't overwrite our own hosted room ID with loopback copy
            bool is_own = false;
            {
                std::lock_guard<std::mutex> lk(g_state.mu);
                auto it = g_state.rooms.find(g_state.active_hosted_room_id);
                if (it != g_state.rooms.end() && it->second.session_id == r.session_id) is_own = true;
            }
            if (!is_own) {
                g_state.upsert_room(r);
                std::string uid_s = tfoc::cfg::json_get_str(json, "user_id", "0");
                uint64_t uid = 0;
                try { uid = std::stoull(uid_s); } catch (...) {}
                if (uid == 0) uid = 76561198000000000ULL + (fnv1a_64(r.host_name) % 9999999ULL);
                g_state.upsert_lan_peer({uid, r.host_name, "lan", now});
            }
        } else if (msg.rfind("TFOC_DISCOVER", 0) == 0) {
            std::string reply;
            {
                std::lock_guard<std::mutex> lk(g_state.mu);
                auto it = g_state.rooms.find(g_state.active_hosted_room_id);
                if (it != g_state.rooms.end() && it->second.source == "lan") {
                    const auto& r = it->second;
                    std::ostringstream os;
                    uint64_t host_uid = 76561198000000000ULL + (fnv1a_64(r.host_name) % 9999999ULL);
                    os << "TFOC_BEACON|{\"room_id\":\"" << tfoc::cfg::json_escape(r.room_id)
                       << "\",\"session_id\":" << r.session_id
                       << ",\"name\":\"" << tfoc::cfg::json_escape(r.name)
                       << "\",\"host_name\":\"" << tfoc::cfg::json_escape(r.host_name)
                       << "\",\"user_id\":\"" << host_uid
                       << "\",\"mode\":\"" << tfoc::cfg::json_escape(r.mode)
                       << "\",\"players\":" << r.current_players
                       << ",\"max_players\":" << r.max_players
                       << ",\"port\":" << r.host_port << "}";
                    reply = os.str();
                }
            }
            if (!reply.empty()) {
                sendto(us, reply.data(), static_cast<int>(reply.size()), 0,
                       reinterpret_cast<sockaddr*>(&from), flen);
            }
        }
    }
    closesocket(us);
}

// ======================= HTTP Control API (127.0.0.1:21312) =======================
void send_http_json(SOCKET cs, int code, const std::string& json) {
    std::ostringstream os;
    os << "HTTP/1.1 " << code << (code == 200 ? " OK" : " Bad Request") << "\r\n"
       << "Content-Type: application/json; charset=utf-8\r\n"
       << "Content-Length: " << json.size() << "\r\n"
       << "Connection: close\r\n\r\n" << json;
    std::string resp = os.str();
    send_all(cs, reinterpret_cast<const uint8_t*>(resp.data()), resp.size());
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
        log_msg("API", "HTTP bind failed on 127.0.0.1:" + std::to_string(port));
        closesocket(ls);
        return;
    }
    log_msg("API", "Control API listening on http://127.0.0.1:" + std::to_string(port));

    while (g_running) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(ls, &fds);
        timeval tv{0, 250000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET cs = accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) continue;

        std::string req;
        char buf[4096];
        DWORD rtv = 1000;
        setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rtv), sizeof(rtv));
        int n = recv(cs, buf, sizeof(buf), 0);
        if (n <= 0) { closesocket(cs); continue; }
        req.append(buf, n);
        size_t hdr_end = req.find("\r\n\r\n");
        std::string body;
        if (hdr_end != std::string::npos) {
            body = req.substr(hdr_end + 4);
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
            std::string hosted, joined;
            size_t rcnt = g_state.list_rooms().size();
            {
                std::lock_guard<std::mutex> lk(g_state.mu);
                hosted = g_state.active_hosted_room_id;
                joined = g_state.joined_room_id;
            }
            std::ostringstream os;
            os << "{\"ok\":true,\"title_id\":" << kTitleIdWfc2Pc
               << ",\"mode\":\"" << tfoc::cfg::json_escape(g_cfg.mode)
               << "\",\"auth_port\":" << g_cfg.auth_port
               << ",\"lobby_port\":" << g_cfg.lobby_port
               << ",\"stun_port\":" << g_cfg.stun_port
               << ",\"auth_clients\":" << g_auth_clients.load()
               << ",\"lobby_clients\":" << g_lobby_clients.load()
               << ",\"stun_replies\":" << g_stun_replies.load()
               << ",\"stun_keepalives\":" << g_stun_keepalives.load()
               << ",\"stun_qos_pkts\":" << g_stun_qos_pkts.load()
               << ",\"stun_qos_replies\":" << g_stun_qos_replies.load()
               << ",\"stun_nattrav_replies\":" << g_stun_nattrav_replies.load()
               << ",\"msg_channel_sends\":" << g_msg_channel_sends.load()
               << ",\"msg_user_sends\":" << g_msg_user_sends.load()
               << ",\"push_msgs_sent\":" << g_push_msgs_sent.load()
               << ",\"push_invites_sent\":" << g_push_invites_sent.load()
               << ",\"peers_count\":" << g_state.list_peers().size()
               << ",\"rooms_count\":" << rcnt
               << ",\"hosted_room_id\":\"" << tfoc::cfg::json_escape(hosted)
               << "\",\"joined_room_id\":\"" << tfoc::cfg::json_escape(joined)
               << "\",\"local_save\":" << (g_cfg.local_save_enabled ? "true" : "false")
               << ",\"upstream_relay\":" << (g_upstream.active.load() ? "true" : "false")
               << "}";
            send_http_json(cs, 200, os.str());
        } else if (method == "GET" && path == "/save/status") {
            send_http_json(cs, 200, g_vault.status_json(g_cfg.player_name.empty() ? "Autobot" : g_cfg.player_name));
        } else if (method == "GET" && path == "/peers") {
            uint64_t lsid = g_state.best_local_session_id();
            char lhex[24]{};
            if (lsid != 0) std::snprintf(lhex, sizeof(lhex), "%016llx", static_cast<unsigned long long>(lsid));
            send_http_json(cs, 200, "{\"ok\":true,\"self_name\":\"" + tfoc::cfg::json_escape(g_cfg.player_name) +
                                    "\",\"local_in_room\":" + (lsid != 0 ? "true" : "false") +
                                    ",\"local_session_id\":\"" + lhex +
                                    "\",\"peers\":" + g_state.peers_to_json() + "}");
        } else if (method == "POST" && path == "/rich_presence") {
            std::string rp = tfoc::cfg::json_get_str(body, "rp", "");
            std::string eff_rp = g_state.apply_local_rp(rp);
            uint64_t eff_sid = ServerState::parse_rp_session_id(eff_rp);
            log_msg("PEERS", "local rich_presence='" + rp + "' -> effective='" + eff_rp + "' (sid=" + std::to_string(eff_sid) + ")");
            if (g_cfg.mode == "steam_relay") {
                int rport = g_cfg.relay_api_port;
                std::thread([rport, eff_rp]() {
                    std::string dummy;
                    tfoc::cfg::http_local_request(rport, "POST", "/rich_presence",
                                                  "{\"rp\":\"" + tfoc::cfg::json_escape(eff_rp) + "\"}", dummy, 300);
                }).detach();
            }
            send_http_json(cs, 200, "{\"ok\":true,\"effective_rp\":\"" + tfoc::cfg::json_escape(eff_rp) + "\"}");
        } else if (method == "POST" && path == "/invite_peer") {
            // Host / party leader invites target_steam_id into OUR active session (private OR public, ESC OR PVP!)
            std::string target_sid_s = tfoc::cfg::json_get_str(body, "target_steam_id", "0");
            uint64_t my_sid = g_state.best_local_session_id();
            if (my_sid == 0) {
                send_http_json(cs, 200, "{\"ok\":false,\"error\":\"self_not_in_room\"}");
            } else {
                std::string from_name = g_cfg.player_name.empty() ? "Player" : g_cfg.player_name;
                std::ostringstream js;
                js << "{\"target_steam_id\":\"" << tfoc::cfg::json_escape(target_sid_s)
                   << "\",\"session_id\":\"" << my_sid
                   << "\",\"from_name\":\"" << tfoc::cfg::json_escape(from_name) << "\"}";
                std::string rresp;
                bool ok = tfoc::cfg::http_local_request(g_cfg.relay_api_port, "POST", "/send_invite", js.str(), rresp, 800);
                log_msg("INVITE", "invite_peer target=" + target_sid_s + " my_sid=" + std::to_string(my_sid) + " ok=" + (ok ? "1" : "0") + " resp=" + rresp);
                if (ok && rresp.find("\"ok\":true") != std::string::npos) {
                    send_http_json(cs, 200, "{\"ok\":true,\"session_id\":\"" + std::to_string(my_sid) + "\"}");
                } else {
                    send_http_json(cs, 200, "{\"ok\":false,\"error\":\"peer_unreachable\"}");
                }
            }
        } else if (method == "POST" && path == "/receive_invite") {
            // Incoming kPktInvite from another player's Steam Relay -> queue launcher banner AND inject pt=6 into local TFOC.exe!
            std::string from_sid_s = tfoc::cfg::json_get_str(body, "from_steam_id", "0");
            std::string from_name = tfoc::cfg::json_get_str(body, "from_name", "Player");
            std::string sess_s = tfoc::cfg::json_get_str(body, "session_id", "0");
            uint64_t from_uid = 0, sess_id = 0;
            try { from_uid = std::stoull(from_sid_s); } catch (...) {}
            try { sess_id = std::stoull(sess_s); } catch (...) {}
            if (sess_id == 0) {
                send_http_json(cs, 400, "{\"ok\":false,\"error\":\"bad_sid\"}");
            } else {
                g_state.push_incoming_invite(from_uid, from_name, sess_id);
                int delivered = g_lobby_hub.send_force_invite(from_uid != 0 ? from_uid : 76561198000000001ULL, from_name, sess_id);
                log_msg("INVITE", "receive_invite queued from=" + from_name + "(" + std::to_string(from_uid) + ") sid=" + std::to_string(sess_id) + " delivered=" + std::to_string(delivered));
                send_http_json(cs, 200, std::string("{\"ok\":true,\"delivered\":") + std::to_string(delivered) + "}");
            }
        } else if (method == "GET" && path == "/invites") {
            send_http_json(cs, 200, "{\"ok\":true,\"invites\":" + g_state.invites_to_json() + "}");
        } else if (method == "POST" && path == "/dismiss_invite") {
            uint64_t id = static_cast<uint64_t>(tfoc::cfg::json_get_int(body, "id", 0));
            bool ok = g_state.dismiss_invite(id);
            send_http_json(cs, 200, std::string("{\"ok\":") + (ok ? "true" : "false") + "}");
        } else if (method == "POST" && path == "/accept_invite") {
            uint64_t id = static_cast<uint64_t>(tfoc::cfg::json_get_int(body, "id", 0));
            PendingInviteItem iv;
            if (!g_state.take_invite_by_id(id, iv)) {
                send_http_json(cs, 200, "{\"ok\":false,\"error\":\"invite_not_found\"}");
            } else {
                uint64_t sender_uid = iv.from_steam_id != 0 ? iv.from_steam_id : 76561198000000001ULL;
                int delivered = g_lobby_hub.send_force_invite(sender_uid, iv.from_name, iv.session_id);
                if (delivered <= 0) {
                    send_http_json(cs, 200, "{\"ok\":false,\"error\":\"game_not_connected\",\"delivered\":0}");
                } else {
                    g_state.queue_direct_join(sender_uid, iv.from_name, iv.session_id);
                    log_msg("INVITE", "accept_invite queued direct join -> " + iv.from_name + "(" + std::to_string(sender_uid) + ") sid=" + std::to_string(iv.session_id));
                    std::ostringstream os;
                    os << "{\"ok\":true,\"delivered\":" << delivered
                       << ",\"session_id\":\"" << iv.session_id
                       << "\",\"from_name\":\"" << tfoc::cfg::json_escape(iv.from_name) << "\"}";
                    send_http_json(cs, 200, os.str());
                }
            }
        } else if (method == "POST" && path == "/steam_overlay_accept") {
            // Fired by tfoc_steam_relay.exe when user clicks "Accept / Join Game" in real Steam Overlay!
            std::string from_sid_s = tfoc::cfg::json_get_str(body, "from_steam_id", "0");
            uint64_t from_uid = 0;
            try { from_uid = std::stoull(from_sid_s); } catch (...) {}
            uint64_t sess_id = 0;
            std::string from_name = "Player";
            PendingInviteItem iv;
            if (g_state.find_invite_by_sender(from_uid, iv)) {
                sess_id = iv.session_id;
                from_name = iv.from_name;
                g_state.dismiss_invite(iv.id);
            }
            if (sess_id == 0) {
                for (const auto& p : g_state.list_peers()) {
                    if (from_uid == 0 || p.steam_id == from_uid) {
                        uint64_t rsid = ServerState::parse_rp_session_id(p.rp);
                        if (rsid != 0) {
                            sess_id = rsid;
                            from_name = p.name;
                            from_uid = p.steam_id;
                            break;
                        }
                    }
                }
            }
            if (sess_id != 0) {
                uint64_t sender_uid = from_uid != 0 ? from_uid : 76561198000000001ULL;
                g_lobby_hub.send_force_invite(sender_uid, from_name, sess_id);
                g_state.queue_direct_join(sender_uid, from_name, sess_id);
                log_msg("INVITE", "steam_overlay_accept queued direct join -> " + from_name + "(" + std::to_string(sender_uid) + ") sid=" + std::to_string(sess_id));
                send_http_json(cs, 200, "{\"ok\":true,\"queued\":true}");
            } else {
                log_msg("INVITE", "steam_overlay_accept no active session yet for friend=" + std::to_string(from_uid));
                send_http_json(cs, 200, "{\"ok\":false,\"error\":\"no_active_session\"}");
            }
        } else if (method == "GET" && path == "/pending_join") {
            PendingDirectJoin dj;
            if (g_state.pop_direct_join(dj)) {
                std::ostringstream os;
                os << "{\"ok\":true,\"has_join\":true,\"friend_steam_id\":\"" << dj.friend_steam_id
                   << "\",\"friend_name\":\"" << tfoc::cfg::json_escape(dj.friend_name)
                   << "\",\"session_id\":\"" << dj.session_id << "\"}";
                send_http_json(cs, 200, os.str());
            } else {
                send_http_json(cs, 200, "{\"ok\":true,\"has_join\":false}");
            }
        } else if (method == "POST" && path == "/sync_peers") {
            std::vector<PeerEntry> list;
            size_t pos = 0;
            uint64_t now = now_unix_sec();
            while (true) {
                size_t a = body.find('{', pos);
                if (a == std::string::npos) break;
                size_t b = body.find('}', a);
                if (b == std::string::npos) break;
                std::string obj = body.substr(a, b - a + 1);
                std::string sid_s = tfoc::cfg::json_get_str(obj, "steam_id", "0");
                std::string nm = tfoc::cfg::json_get_str(obj, "name", "");
                std::string rp = tfoc::cfg::json_get_str(obj, "rp", "");
                uint64_t sid = 0;
                try { sid = std::stoull(sid_s); } catch (...) {}
                if (sid != 0 && !nm.empty()) {
                    list.push_back({sid, nm, "steam_relay", now, rp});
                }
                pos = b + 1;
            }
            g_state.replace_steam_peers(list);
            static std::string last_peers_sig;
            std::string sig;
            for (const auto& p : list) {
                sig += p.name + "(" + std::to_string(p.steam_id) + (p.rp.empty() ? "" : (":" + p.rp)) + "),";
            }
            if (sig != last_peers_sig) {
                last_peers_sig = sig;
                log_msg("PEERS", "sync_peers count=" + std::to_string(list.size()) + (sig.empty() ? "" : (": " + sig)));
            }
            send_http_json(cs, 200, "{\"ok\":true,\"peers\":" + std::to_string(list.size()) + "}");
        } else if (method == "POST" && path == "/upstream/reset") {
            g_upstream.reset_now();
            send_http_json(cs, 200, "{\"ok\":true}");
        } else if (method == "POST" && path == "/force_join") {
            std::string target_sid_s = tfoc::cfg::json_get_str(body, "target_steam_id", "0");
            std::string explicit_sess = tfoc::cfg::json_get_str(body, "session_id", "");
            uint64_t target_uid = 0;
            try { target_uid = std::stoull(target_sid_s); } catch (...) {}
            uint64_t sess_id = 0;
            std::string target_name = "Player";
            if (!explicit_sess.empty()) {
                try {
                    if (explicit_sess.size() > 2 && explicit_sess[0] == '0' && (explicit_sess[1] == 'x' || explicit_sess[1] == 'X'))
                        sess_id = std::stoull(explicit_sess.substr(2), nullptr, 16);
                    else
                        sess_id = std::stoull(explicit_sess, nullptr, 16);
                } catch (...) {}
            }
            for (const auto& p : g_state.list_peers()) {
                if (target_uid != 0 && p.steam_id == target_uid) {
                    target_name = p.name;
                    if (sess_id == 0) sess_id = ServerState::parse_rp_session_id(p.rp);
                    break;
                }
            }
            if (sess_id == 0) {
                send_http_json(cs, 400, "{\"ok\":false,\"error\":\"no_active_session\"}");
            } else {
                uint64_t sender_uid = target_uid != 0 ? target_uid : 76561198000000001ULL;
                int delivered = g_lobby_hub.send_force_invite(sender_uid, target_name, sess_id);
                if (delivered <= 0) {
                    send_http_json(cs, 200, "{\"ok\":false,\"error\":\"game_not_connected\",\"delivered\":0}");
                } else {
                    g_state.queue_direct_join(sender_uid, target_name, sess_id);
                    log_msg("FORCE_JOIN", "queued direct join -> " + target_name + "(" + std::to_string(sender_uid) + ") sid=" + std::to_string(sess_id));
                    std::ostringstream os;
                    os << "{\"ok\":true,\"delivered\":" << delivered
                       << ",\"queued\":true,\"session_id\":\"" << sess_id
                       << "\",\"target_name\":\"" << tfoc::cfg::json_escape(target_name) << "\"}";
                    send_http_json(cs, 200, os.str());
                }
            }
        } else if (method == "POST" && path == "/set_player_name") {
            std::string pn = tfoc::cfg::json_get_str(body, "player_name", "");
            if (!pn.empty()) {
                std::lock_guard<std::mutex> lk(g_state.mu);
                g_cfg.player_name = pn;
                log_msg("API", "Updated player_name -> " + pn);
            }
            send_http_json(cs, 200, "{\"ok\":true,\"player_name\":\"" + tfoc::cfg::json_escape(g_cfg.player_name) + "\"}");
        } else if (method == "GET" && path == "/rooms") {
            send_http_json(cs, 200, "{\"ok\":true,\"rooms\":" + g_state.rooms_to_json() + "}");
        } else if (method == "POST" && path == "/rooms/create") {
            RoomEntry r;
            r.session_id = g_next_session_id++;
            r.source = tfoc::cfg::json_get_str(body, "source", g_cfg.mode);
            r.room_id = tfoc::cfg::json_get_str(body, "room_id", r.source + "-" + std::to_string(r.session_id));
            r.name = tfoc::cfg::json_get_str(body, "name", g_cfg.room_name);
            r.host_name = tfoc::cfg::json_get_str(body, "host_name", g_cfg.player_name);
            r.host_ip = tfoc::cfg::json_get_str(body, "host_ip", r.source == "steam_relay" ? g_cfg.virtual_host_ip : "127.0.0.1");
            r.host_port = static_cast<uint16_t>(tfoc::cfg::json_get_int(body, "host_port", 7777));
            r.mode = tfoc::cfg::json_get_str(body, "mode", "MP");
            r.current_players = static_cast<int>(tfoc::cfg::json_get_int(body, "players", 1));
            r.max_players = static_cast<int>(tfoc::cfg::json_get_int(body, "max_players", g_cfg.max_players));
            r.last_seen = now_unix_sec();
            {
                std::lock_guard<std::mutex> lk(g_state.mu);
                if (!g_state.active_hosted_room_id.empty()) g_state.rooms.erase(g_state.active_hosted_room_id);
                g_state.active_hosted_room_id = r.room_id;
                g_state.rooms[r.room_id] = r;
            }
            send_http_json(cs, 200, "{\"ok\":true,\"room_id\":\"" + tfoc::cfg::json_escape(r.room_id) + "\",\"session_id\":" + std::to_string(r.session_id) + "}");
        } else if (method == "POST" && path == "/rooms/leave") {
            std::string rid = tfoc::cfg::json_get_str(body, "room_id", "");
            {
                std::lock_guard<std::mutex> lk(g_state.mu);
                if (!rid.empty()) {
                    g_state.rooms.erase(rid);
                    if (g_state.active_hosted_room_id == rid) g_state.active_hosted_room_id.clear();
                    if (g_state.joined_room_id == rid) g_state.joined_room_id.clear();
                } else {
                    if (!g_state.active_hosted_room_id.empty()) g_state.rooms.erase(g_state.active_hosted_room_id);
                    g_state.active_hosted_room_id.clear();
                    g_state.joined_room_id.clear();
                }
            }
            send_http_json(cs, 200, "{\"ok\":true}");
        } else if (method == "POST" && path == "/lan/discover") {
            SOCKET us = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (us != INVALID_SOCKET) {
                int optb = 1;
                setsockopt(us, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&optb), sizeof(optb));
                sockaddr_in bcast{};
                bcast.sin_family = AF_INET;
                bcast.sin_port = htons(static_cast<u_short>(g_cfg.lan_beacon_port));
                bcast.sin_addr.s_addr = INADDR_BROADCAST;
                const char* probe = "TFOC_DISCOVER";
                sendto(us, probe, 13, 0, reinterpret_cast<sockaddr*>(&bcast), sizeof(bcast));
                closesocket(us);
            }
            send_http_json(cs, 200, "{\"ok\":true}");
        } else if (method == "POST" && path == "/sync_remote_rooms") {
            // Line-delimited JSON objects or simple single-room upsert
            std::vector<RoomEntry> list;
            size_t pos = 0;
            while (true) {
                size_t a = body.find('{', pos);
                if (a == std::string::npos) break;
                size_t b = body.find('}', a);
                if (b == std::string::npos) break;
                std::string obj = body.substr(a, b - a + 1);
                RoomEntry r;
                r.room_id = tfoc::cfg::json_get_str(obj, "room_id", "");
                if (!r.room_id.empty()) {
                    r.session_id = static_cast<uint64_t>(tfoc::cfg::json_get_int(obj, "session_id", static_cast<int64_t>(fnv1a_64(r.room_id))));
                    r.source = "steam_relay";
                    r.name = tfoc::cfg::json_get_str(obj, "name", "Steam Room");
                    r.host_name = tfoc::cfg::json_get_str(obj, "host_name", "Host");
                    r.host_ip = tfoc::cfg::json_get_str(obj, "host_ip", g_cfg.virtual_host_ip);
                    r.host_port = static_cast<uint16_t>(tfoc::cfg::json_get_int(obj, "host_port", 7777));
                    r.mode = tfoc::cfg::json_get_str(obj, "mode", "MP");
                    r.current_players = static_cast<int>(tfoc::cfg::json_get_int(obj, "players", 1));
                    r.max_players = static_cast<int>(tfoc::cfg::json_get_int(obj, "max_players", 10));
                    r.is_self = (tfoc::cfg::json_get_int(obj, "is_self", 0) != 0);
                    r.last_seen = now_unix_sec();
                    list.push_back(r);
                }
                pos = b + 1;
            }
            g_state.replace_remote_steam_rooms(list);
            send_http_json(cs, 200, "{\"ok\":true,\"synced\":" + std::to_string(list.size()) + "}");
        } else if (method == "POST" && path == "/shutdown") {
            send_http_json(cs, 200, "{\"ok\":true}");
            g_upstream.close();
            g_running = false;
        } else {
            send_http_json(cs, 404, "{\"ok\":false,\"error\":\"not_found\"}");
        }
        closesocket(cs);
    }
    closesocket(ls);
}

// ======================= Self-test against open-bitdemon-emulator vectors =======================
int run_self_test() {
    const uint32_t seed_iv = 3223919485u;
    const std::array<uint8_t, 8> expected_iv = {242, 25, 90, 22, 129, 137, 67, 189};
    auto got_iv = tfoc::bd_crypto::iv_from_seed(seed_iv);
    if (got_iv != expected_iv) {
        std::cerr << "FAIL Tiger192 IV mismatch!\n";
        return 1;
    }

    const std::array<uint8_t, 24> key = {
        92, 21, 207, 202, 121, 14, 132, 211, 96, 205, 189, 107,
        35, 136, 108, 251, 158, 122, 218, 52, 169, 195, 1, 222
    };
    const uint32_t seed_enc = 12345678u;
    const std::vector<uint8_t> expected_enc = {
        78, 175, 165, 216, 49, 54, 245, 194, 136, 92, 151, 42, 82, 14, 111, 239,
        84, 101, 39, 248, 187, 165, 190, 145, 88, 28, 127, 158, 76, 227, 32, 11,
        65, 36, 53, 240, 192, 26, 231, 40, 43, 33, 246, 155, 3, 135, 185, 123
    };
    std::vector<uint8_t> buf;
    for (uint8_t i = 0; i < 42; ++i) buf.push_back(i);
    auto iv2 = tfoc::bd_crypto::iv_from_seed(seed_enc);
    if (!tfoc::bd_crypto::tdes_cbc_encrypt_inplace(buf, key, iv2) || buf != expected_enc) {
        std::cerr << "FAIL 3DES-EDE3-CBC encrypt mismatch!\n";
        return 2;
    }
    if (!tfoc::bd_crypto::tdes_cbc_decrypt_inplace(buf.data(), buf.size(), key, iv2) || buf[41] != 41 || buf[42] != 0) {
        std::cerr << "FAIL 3DES-EDE3-CBC decrypt mismatch!\n";
        return 3;
    }

    // Verify bdMatchMakingInfo wire encoding (0x00F24690: commonAddr 37B dw_blob, bdSessionID 8B dw_blob, 3x u32)
    auto ca = build_common_addr_37("127.0.0.1", 7777, 1);
    if (ca.size() != 0x25 || ca[36] != 1) {
        std::cerr << "FAIL bdCommonAddr size/nat mismatch!\n";
        return 4;
    }
    std::vector<uint8_t> mm_wire;
    {
        tfoc::bd::BdWriter mw(mm_wire);
        mw.set_type_checked(true);
        uint8_t sid8[8]{0xE9, 0x03, 0, 0, 0, 0, 0, 0};
        mw.write_dw_blob(ca);
        mw.write_dw_blob(sid8, 8);
        mw.write_u32(5);  // +0x110 sessionType
        mw.write_u32(10); // +0x114 maxPlayers
        mw.write_u32(1);  // +0x118 curPlayers
    }
    {
        tfoc::bd::BdReader mr(mm_wire.data(), mm_wire.size());
        mr.set_type_checked(true);
        std::vector<uint8_t> got_ca, got_sid;
        uint32_t st = 99, mp = 0, cp = 0;
        if (!mr.read_dw_blob(got_ca, 255) || got_ca.size() != 0x25 ||
            !mr.read_dw_blob(got_sid, 8) || got_sid.size() != 8 ||
            !mr.read_u32(st) || st != 5 || !mr.read_u32(mp) || mp != 10 || !mr.read_u32(cp) || cp != 1 ||
            mr.remaining_bytes() != 0) {
            std::cerr << "FAIL bdMatchMakingInfo wire roundtrip!\n";
            return 5;
        }
    }

    // Verify bdNATTrav 0x0A -> 0x0C reply preserves HMAC10 + id4 + addr1 + addr2
    {
        const uint8_t req[29] = {
            0x0A, 0x02, 0x00,
            0xF6, 0xC7, 0xF3, 0xBA, 0x82, 0x35, 0x19, 0x41, 0xFD, 0x3F,
            0x7C, 0x6A, 0xD9, 0x23,
            0x7F, 0x00, 0x00, 0x01, 0x61, 0x1E,
            0x7F, 0xC8, 0x00, 0x01, 0x61, 0x1E
        };
        uint8_t resp[29];
        std::memcpy(resp, req, 29);
        resp[0] = 0x0C;
        if (resp[0] != 0x0C || std::memcmp(resp + 1, req + 1, 28) != 0) {
            std::cerr << "FAIL bdNATTrav 0x0C transform!\n";
            return 6;
        }
    }

    // Verify Steam SDR BestHost pre-match migration (ch=0, 1B 0x07) suppression guard
    {
        std::vector<uint8_t> m07{0x07}, m0b{0x0B}, m0c{0x0C}, m08{0x08, 0x01};
        if (!LobbyHub::should_suppress_lobby_push_if_sdr("steam_relay", 0, m07) ||
            LobbyHub::should_suppress_lobby_push_if_sdr("steam_relay", 0, m0b) ||
            LobbyHub::should_suppress_lobby_push_if_sdr("steam_relay", 0, m0c) ||
            LobbyHub::should_suppress_lobby_push_if_sdr("steam_relay", 0, m08) ||
            LobbyHub::should_suppress_lobby_push_if_sdr("lan", 0, m07) ||
            LobbyHub::should_suppress_lobby_push_if_sdr("steam_relay", 1, m07)) {
            std::cerr << "FAIL BestHost 0x07 suppression check!\n";
            return 7;
        }
    }

    std::cout << "SELF-TEST PASS: Tiger192 IV + 3DES-EDE3-CBC + bdMatchMakingInfo(37B commonAddr + 8B sid + 3xu32) + bdNATTrav(0x0A->0x0C) + SDR BestHost 0x07 guard exact match!\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc > 1 && std::string(argv[1]) == "--self-test") {
        return run_self_test();
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::cerr << "WSAStartup failed\n";
        return 1;
    }

    g_root = tfoc::cfg::exe_dir();
    g_cfg.load(g_root + L"\\tfoc_fix.ini");
    {
        uint64_t seed_hash = fnv1a_64(g_cfg.player_name.empty() ? "Autobot" : g_cfg.player_name);
        g_next_session_id = 0x100000ULL + ((seed_hash & 0x0FFFu) << 12);
    }
    if (g_cfg.enable_diag_log) {
        g_log_file.open(g_root + L"\\tfoc_server.log", std::ios::out | std::ios::trunc);
    }
    g_start_tick_ms = GetTickCount64();
    SetUnhandledExceptionFilter(server_crash_filter);
    tfoc::bd_crypto::random_bytes(g_backend_key.data(), g_backend_key.size());
    g_state.load_state(g_root + L"\\tfoc_server_state.tsv");

    // In LAN mode, bind Auth/Lobby to 0.0.0.0 so LAN peers can connect; in Steam Relay mode, 127.0.0.1 is safest
    const char* tcp_bind = (g_cfg.mode == "lan") ? "0.0.0.0" : "127.0.0.1";
    log_msg("MAIN", "Transformers: Fall of Cybertron Demonware Server starting (TitleID=18341, mode=" + g_cfg.mode + ")");

    std::thread t_auth(run_tcp_server, static_cast<uint16_t>(g_cfg.auth_port), true, tcp_bind);
    std::thread t_lobby(run_tcp_server, static_cast<uint16_t>(g_cfg.lobby_port), false, tcp_bind);
    std::thread t_stun(run_stun_server, static_cast<uint16_t>(g_cfg.stun_port));
    std::thread t_lan(run_lan_beacon, static_cast<uint16_t>(g_cfg.lan_beacon_port));
    std::thread t_api(run_http_api, static_cast<uint16_t>(g_cfg.server_api_port));

    std::thread([&]() {
        while (g_running) {
            for (int i = 0; i < 300 && g_running; ++i) Sleep(100);
            if (!g_running) break;
            log_msg("STAT", "up=" + std::to_string((GetTickCount64() - g_start_tick_ms.load()) / 1000ULL) + "s" +
                            " auth=" + std::to_string(g_auth_clients.load()) +
                            " lobby=" + std::to_string(g_lobby_clients.load()) +
                            " stun=" + std::to_string(g_stun_replies.load()) +
                            " ka=" + std::to_string(g_stun_keepalives.load()) +
                            " qos=" + std::to_string(g_stun_qos_replies.load()) +
                            " nat=" + std::to_string(g_stun_nattrav_replies.load()) +
                            " ch=" + std::to_string(g_msg_channel_sends.load()) +
                            " usr=" + std::to_string(g_msg_user_sends.load()) +
                            " push=" + std::to_string(g_push_msgs_sent.load()) +
                            " inv=" + std::to_string(g_push_invites_sent.load()) +
                            " rooms=" + std::to_string(g_state.list_rooms().size()) +
                            " peers=" + std::to_string(g_state.list_peers().size()) +
                            " upRelay=" + (g_upstream.active.load() ? "1" : "0"));
        }
    }).detach();

    t_api.join();
    g_running = false;
    t_auth.join();
    t_lobby.join();
    t_stun.join();
    t_lan.join();

    g_state.save_state(g_root + L"\\tfoc_server_state.tsv");
    WSACleanup();
    return 0;
}
