// Automated end-to-end Demonware dual-server lobby & save-isolation wire probe.
// Uses the exact shared bd_crypto / bd_buffer headers as tfoc_server.exe.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "../common/bd_crypto.hpp"
#include "../common/bd_crypto_impl.hpp"
#include "../common/bd_buffer.hpp"
#include "../common/tfoc_config.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

namespace {

constexpr uint32_t kTitleIdWfc2Pc = 18341;
constexpr uint32_t kBdAuthNoError = 700;

bool send_all(SOCKET s, const uint8_t* src, size_t n) {
    size_t sent = 0;
    while (sent < n) {
        int r = send(s, reinterpret_cast<const char*>(src + sent), static_cast<int>(n - sent), 0);
        if (r <= 0) return false;
        sent += static_cast<size_t>(r);
    }
    return true;
}

bool recv_exact(SOCKET s, uint8_t* dst, size_t n) {
    size_t got = 0;
    while (got < n) {
        int r = recv(s, reinterpret_cast<char*>(dst + got), static_cast<int>(n - got), 0);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

SOCKET tcp_connect(const char* ip, uint16_t port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    DWORD tmo = 3000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tmo), sizeof(tmo));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tmo), sizeof(tmo));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    inet_pton(AF_INET, ip, &a.sin_addr);
    if (connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

struct DwClient {
    SOCKET sock = INVALID_SOCKET;
    std::array<uint8_t, 24> key{};
    uint32_t seed = 1;

    ~DwClient() { if (sock != INVALID_SOCKET) closesocket(sock); }

    bool auth_and_connect(uint16_t auth_port, uint16_t lobby_port) {
        SOCKET as = tcp_connect("127.0.0.1", auth_port);
        if (as == INVALID_SOCKET) { std::cerr << "auth connect failed\n"; return false; }
        std::vector<uint8_t> areq;
        tfoc::bd::BdWriter aw(areq);
        aw.set_mode(tfoc::bd::StreamMode::ByteMode);
        aw.set_type_checked(false);
        aw.write_u8(0x0C); // Named account auth (matches TFOC.exe -> PlayerName, distinct from 0x10 RelayPeer_*)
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
        if (!send_all(as, frame.data(), frame.size())) { closesocket(as); return false; }
        uint32_t rlen = 0;
        if (!recv_exact(as, reinterpret_cast<uint8_t*>(&rlen), 4) || rlen < 2 || rlen > 4096) { closesocket(as); return false; }
        std::vector<uint8_t> rbuf(rlen);
        bool ok = recv_exact(as, rbuf.data(), rlen);
        closesocket(as);
        if (!ok || rbuf[0] != 0) return false;

        tfoc::bd::BdReader ar(rbuf.data() + 1, rbuf.size() - 1);
        ar.set_mode(tfoc::bd::StreamMode::ByteMode);
        ar.set_type_checked(false);
        uint8_t rop = 0; uint32_t err = 0, sresp = 0;
        uint8_t ticket[128]{}, proof[128]{};
        ar.read_u8(rop);
        ar.set_mode(tfoc::bd::StreamMode::BitMode);
        ar.read_type_checked_bit();
        if (rop != 0x0D || !ar.read_u32(err) || err != kBdAuthNoError || !ar.read_u32(sresp) ||
            !ar.read_fixed_bytes_raw(ticket, 128) || !ar.read_fixed_bytes_raw(proof, 128)) {
            std::cerr << "bad auth reply\n";
            return false;
        }
        const std::array<uint8_t, 24> default_key = {
            0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD, 0xBE, 0xEF,
            0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD, 0xBE, 0xEF,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
        };
        auto tiv = tfoc::bd_crypto::iv_from_seed(sresp);
        if (!tfoc::bd_crypto::tdes_cbc_decrypt_inplace(ticket, 128, default_key, tiv)) {
            std::cerr << "ticket decrypt failed\n";
            return false;
        }
        std::memcpy(key.data(), ticket + 97, 24);

        sock = tcp_connect("127.0.0.1", lobby_port);
        if (sock == INVALID_SOCKET) { std::cerr << "lobby connect failed\n"; return false; }
        std::vector<uint8_t> lreq;
        tfoc::bd::BdWriter lw(lreq);
        lw.set_mode(tfoc::bd::StreamMode::ByteMode);
        lw.set_type_checked(false);
        lw.write_u8(7); // LSG auth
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
        if (!send_all(sock, lframe.data(), lframe.size())) return false;
        uint32_t lrlen = 0;
        if (!recv_exact(sock, reinterpret_cast<uint8_t*>(&lrlen), 4) || lrlen < 2 || lrlen > 4096) return false;
        std::vector<uint8_t> lrbuf(lrlen);
        if (!recv_exact(sock, lrbuf.data(), lrlen) || lrbuf[0] != 1) return false;
        return true;
    }

    std::vector<std::vector<uint8_t>> pushes;

    bool recv_decrypted(std::vector<uint8_t>& out_dec) {
        uint32_t rlen = 0;
        if (!recv_exact(sock, reinterpret_cast<uint8_t*>(&rlen), 4) || rlen < 13 || rlen > 65536) return false;
        std::vector<uint8_t> rbuf(rlen);
        if (!recv_exact(sock, rbuf.data(), rlen) || rbuf[0] != 1) return false;
        uint32_t rseed = 0;
        std::memcpy(&rseed, rbuf.data() + 1, 4);
        auto riv = tfoc::bd_crypto::iv_from_seed(rseed);
        if (!tfoc::bd_crypto::tdes_cbc_decrypt_inplace(rbuf.data() + 5, rbuf.size() - 5, key, riv)) return false;
        out_dec.assign(rbuf.begin() + 9, rbuf.end());
        return true;
    }

    bool wait_push(std::vector<uint8_t>& out_push) {
        if (!pushes.empty()) {
            out_push = std::move(pushes.front());
            pushes.erase(pushes.begin());
            return true;
        }
        std::vector<uint8_t> dec;
        if (!recv_decrypted(dec) || dec.empty() || dec[0] != 2) return false;
        out_push = std::move(dec);
        return true;
    }

    bool rpc(uint8_t svc, uint8_t task, const std::vector<uint8_t>& args,
             uint32_t& out_err, uint32_t& out_count, tfoc::bd::BdReader*& out_reader_unused,
             std::vector<uint8_t>& out_res_bytes) {
        (void)out_reader_unused;
        std::vector<uint8_t> body;
        body.push_back(svc);
        body.push_back(static_cast<uint8_t>(tfoc::bd::DataType::UnsignedChar8));
        body.push_back(task);
        body.insert(body.end(), args.begin(), args.end());

        uint32_t sd = seed++;
        std::vector<uint8_t> plain(4 + body.size());
        std::memcpy(plain.data() + 4, body.data(), body.size());
        if (plain.size() % 8 != 0) plain.resize(plain.size() + (8 - (plain.size() % 8)), 0);
        uint32_t h = tfoc::bd_crypto::hmac_sha1_u32(plain.data() + 5, plain.size() - 5, key);
        std::memcpy(plain.data(), &h, 4);
        auto iv = tfoc::bd_crypto::iv_from_seed(sd);
        if (!tfoc::bd_crypto::tdes_cbc_encrypt_inplace(plain, key, iv)) return false;

        uint32_t flen = static_cast<uint32_t>(5 + plain.size());
        std::vector<uint8_t> frame(4 + flen);
        std::memcpy(frame.data(), &flen, 4);
        frame[4] = 1;
        std::memcpy(frame.data() + 5, &sd, 4);
        std::memcpy(frame.data() + 9, plain.data(), plain.size());
        if (!send_all(sock, frame.data(), frame.size())) return false;

        for (int tries = 0; tries < 8; ++tries) {
            std::vector<uint8_t> dec;
            if (!recv_decrypted(dec) || dec.empty()) return false;
            if (dec[0] == 2) {
                pushes.push_back(std::move(dec));
                continue;
            }
            tfoc::bd::BdReader r(dec.data(), dec.size());
            r.set_mode(tfoc::bd::StreamMode::ByteMode);
            r.set_type_checked(false);
            uint8_t msg_type = 0, op_id = 0;
            uint64_t tx = 0;
            uint32_t total = 0;
            r.read_u8(msg_type);
            r.set_type_checked(true);
            if (msg_type != 1 || !r.read_u64(tx) || !r.read_u32(out_err) || !r.read_u8(op_id) ||
                !r.read_u32(out_count) || !r.read_u32(total)) {
                return false;
            }
            out_res_bytes.assign(dec.begin() + r.position(), dec.end());
            return true;
        }
        return false;
    }
};

std::vector<uint8_t> make_test_common_addr() {
    // 37-byte bdCommonAddr matching TFOC.exe live createSession log
    std::vector<uint8_t> ca(37, 0);
    const uint8_t ip[4] = {127, 0, 0, 1};
    uint16_t pt = 7777;
    std::memcpy(ca.data(), ip, 4);
    std::memcpy(ca.data() + 4, &pt, 2);
    const uint8_t empty[6] = {0x00, 0xFF, 0x00, 0xFF, 0x00, 0x00};
    for (size_t i = 1; i < 5; ++i) std::memcpy(ca.data() + i * 6, empty, 6);
    std::memcpy(ca.data() + 30, ip, 4);
    std::memcpy(ca.data() + 34, &pt, 2);
    ca[36] = 1;
    return ca;
}

bool test_udp_stun_and_keepalive(uint16_t stun_port) {
    SOCKET us = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (us == INVALID_SOCKET) return false;
    DWORD tmo = 1000;
    setsockopt(us, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tmo), sizeof(tmo));
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(stun_port);
    inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);

    // 1. bdIPDiscovery 0x1E 02 00 -> 0x1F
    const uint8_t ip_req[3] = {0x1E, 0x02, 0x00};
    sendto(us, reinterpret_cast<const char*>(ip_req), 3, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    uint8_t buf[256]{}; sockaddr_in from{}; int flen = sizeof(from);
    int n = recvfrom(us, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
    if (n != 9 || buf[0] != 0x1F) { std::cerr << "FAIL 0x1E/0x1F reply n=" << n << "\n"; closesocket(us); return false; }

    // 2. bdNATTypeDiscovery flag=0 -> primary port reply
    const uint8_t ntd0[4] = {0x14, 0x02, 0x00, 0x00};
    sendto(us, reinterpret_cast<const char*>(ntd0), 4, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    n = recvfrom(us, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
    if (n != 15 || buf[0] != 0x15 || ntohs(from.sin_port) != stun_port) {
        std::cerr << "FAIL NTDC flag=0 n=" << n << " port=" << ntohs(from.sin_port) << "\n";
        closesocket(us); return false;
    }

    // 3. bdNATTypeDiscovery flag=3 -> alt port (stun_port+2) reply -> BD_NAT_OPEN
    const uint8_t ntd3[4] = {0x14, 0x02, 0x00, 0x03};
    sendto(us, reinterpret_cast<const char*>(ntd3), 4, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    n = recvfrom(us, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
    if (n != 15 || buf[0] != 0x15 || ntohs(from.sin_port) != stun_port + 2) {
        std::cerr << "FAIL NTDC flag=3 n=" << n << " port=" << ntohs(from.sin_port) << "\n";
        closesocket(us); return false;
    }

    // 4. 4x burst of bdNATTravClient::sendKeepAlive (0x0E, 29B) -> must NOT reply
    const uint8_t ka[29] = {
        0x0E, 0x02, 0x00, 0xDD, 0x9C, 0x58, 0x77, 0x00, 0x00, 0x00, 0x00, 0x92, 0xF1, 0x00, 0x00,
        0x00, 0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0x00
    };
    for (int i = 0; i < 4; ++i) {
        sendto(us, reinterpret_cast<const char*>(ka), 29, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    }
    // 5. No unexpected reply to 0x0E keepalives
    DWORD short_tmo = 250;
    setsockopt(us, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&short_tmo), sizeof(short_tmo));
    n = recvfrom(us, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
    if (n > 0) {
        closesocket(us);
        std::cerr << "FAIL unexpected reply to 0x0E n=" << n << " op=" << (int)buf[0] << "\n";
        return false;
    }

    // 5b. bdQoSProbe 0x28 (17B) -> must reply 0x29 (18B): [0x29][id4][ts8][0x01][0x00000000]
    const uint8_t qos[17] = {
        0x28,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, // timestamp (8B)
        0xAA, 0xBB, 0xCC, 0xDD,                         // id (4B)
        0x01, 0x00, 0x00, 0x00                          // probes (4B)
    };
    setsockopt(us, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tmo), sizeof(tmo));
    sendto(us, reinterpret_cast<const char*>(qos), 17, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    n = recvfrom(us, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
    if (n != 18 || buf[0] != 0x29 ||
        std::memcmp(buf + 1, qos + 9, 4) != 0 ||
        std::memcmp(buf + 5, qos + 1, 8) != 0 ||
        buf[13] != 0x01 ||
        buf[14] != 0 || buf[15] != 0 || buf[16] != 0 || buf[17] != 0) {
        closesocket(us);
        std::cerr << "FAIL bdQoSProbe 0x28->0x29 n=" << n << " op=" << (int)buf[0] << "\n";
        return false;
    }

    // 6. bdNATTravClient::sendStage1 INTRO REQ (0x0A, 29B) -> must reply 0x0C with identical 26 trailing bytes
    const uint8_t nat_req[29] = {
        0x0A, 0x02, 0x00,
        0xF6, 0xC7, 0xF3, 0xBA, 0x82, 0x35, 0x19, 0x41, 0xFD, 0x3F,
        0x7C, 0x6A, 0xD9, 0x23,
        0x7F, 0x00, 0x00, 0x01, 0x61, 0x1E,
        0x7F, 0xC8, 0x00, 0x01, 0x61, 0x1E
    };
    setsockopt(us, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tmo), sizeof(tmo));
    sendto(us, reinterpret_cast<const char*>(nat_req), 29, 0, reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    n = recvfrom(us, reinterpret_cast<char*>(buf), sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &flen);
    closesocket(us);
    if (n != 29 || buf[0] != 0x0C || std::memcmp(buf + 1, nat_req + 1, 28) != 0) {
        std::cerr << "FAIL bdNATTrav 0x0A->0x0C n=" << n << " op=" << (int)buf[0] << "\n";
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::cerr << "Usage: dw_lobby_probe <host_auth> <host_lobby> <cli_auth> <cli_lobby>\n";
        return 2;
    }
    uint16_t host_ap = static_cast<uint16_t>(std::atoi(argv[1]));
    uint16_t host_lp = static_cast<uint16_t>(std::atoi(argv[2]));
    uint16_t cli_ap  = static_cast<uint16_t>(std::atoi(argv[3]));
    uint16_t cli_lp  = static_cast<uint16_t>(std::atoi(argv[4]));

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    if (!test_udp_stun_and_keepalive(host_lp)) {
        WSACleanup();
        return 10;
    }
    std::cout << "PASS UDP IPDiscovery + NTDC(OPEN) + 4x 0x0E keepalive + 0x28->0x29 QoS + 0x0A->0x0C NATTrav\n";

    DwClient host, cli;
    if (!host.auth_and_connect(host_ap, host_lp)) { std::cerr << "FAIL host auth\n"; return 11; }
    if (!cli.auth_and_connect(cli_ap, cli_lp))   { std::cerr << "FAIL client auth\n"; return 12; }
    std::cout << "PASS Host + Client auth & LSG handshake\n";

    uint32_t err = 0, cnt = 0;
    tfoc::bd::BdReader* unused = nullptr;
    std::vector<uint8_t> out;

    // 1. Personal save isolation test: Host writes key 0x0123=99999, Client writes key 0x0123=11111
    auto write_key_args = [](uint16_t kid, int64_t val) {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u64(0); w.write_bool(false); w.write_u16(kid); w.write_i64(val); w.write_u8(1);
        return a;
    };
    auto read_key_args = [](uint16_t kid) {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u64(0); w.write_bool(false); w.write_bool(false); w.write_u16(kid);
        return a;
    };
    if (!host.rpc(15, 1, write_key_args(0x0123, 99999), err, cnt, unused, out) || err != 0) return 13;
    if (!cli.rpc(15, 1, write_key_args(0x0123, 11111), err, cnt, unused, out) || err != 0) return 14;

    // 2. Host calls bdFriends::getIncomingProposals (9,14) and bdMessaging (11,7/4/2)
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true); w.write_u32(100);
        if (!host.rpc(9, 14, a, err, cnt, unused, out) || err != 0 || cnt != 0) return 15;
    }
    if (!host.rpc(11, 7, {}, err, cnt, unused, out) || err != 0 || cnt != 0) return 16;
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u64(99); w.write_dw_blob(make_test_common_addr());
        if (!host.rpc(11, 4, a, err, cnt, unused, out) || err != 0) return 17;
    }
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true); w.write_u64(99);
        if (!host.rpc(11, 2, a, err, cnt, unused, out) || err != 0) return 18;
    }
    std::cout << "PASS Host bdFriends(9,14) + bdMessaging(11,2/4/7)\n";

    // 3. Host creates Game session (21,1) AND Party session (21,1) with 37B bdCommonAddr + TnMatchMakingInfo ext (0x007F6310)
    std::vector<uint8_t> host_ca = make_test_common_addr();
    std::vector<uint8_t> host_sid;
    std::vector<uint8_t> party_sid;
    std::vector<uint8_t> ext_nonce = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    const uint64_t kHostDwId = 0x950B7C7944EB2294ULL;
    const uint64_t kCliDwId  = 0x5F2147B8C464A1DEULL;
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_dw_blob(host_ca); w.write_u32(6); w.write_u32(12);
        w.write_string("Game"); w.write_string("TDM"); w.write_dw_blob(ext_nonce);
        w.write_u32(1); w.write_string("HostPrime"); w.write_u64(kHostDwId); w.write_u32(42);
        // Trailing createSession fields observed in live 152B log: [u64 0][u32 playlist_id=7][u32 open=1]
        w.write_u64(0); w.write_u32(7); w.write_u32(1);
        bool ok = host.rpc(21, 1, a, err, cnt, unused, out);
        if (!ok || err != 0 || cnt != 1) {
            std::cerr << "FAIL createSession ok=" << ok << " err=" << err << " cnt=" << cnt << " out_len=" << out.size() << "\n";
            return 19;
        }
        tfoc::bd::BdReader rr(out.data(), out.size()); rr.set_type_checked(true);
        if (!rr.read_dw_blob(host_sid, 8) || host_sid.size() != 8) { std::cerr << "FAIL createSession bdSessionID\n"; return 20; }
    }
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_dw_blob(host_ca); w.write_u32(6); w.write_u32(12);
        w.write_string("Party"); w.write_string("TDM"); w.write_dw_blob(ext_nonce);
        w.write_u32(1); w.write_string("HostPrime"); w.write_u64(kHostDwId); w.write_u32(42);
        if (!host.rpc(21, 1, a, err, cnt, unused, out) || err != 0 || cnt != 1) return 20;
        tfoc::bd::BdReader rr(out.data(), out.size()); rr.set_type_checked(true);
        if (!rr.read_dw_blob(party_sid, 8) || party_sid.size() != 8) return 20;
    }
    // Host calling findSessions (21,5) must NOT see its own Game or Party session!
    if (!host.rpc(21, 5, {}, err, cnt, unused, out) || err != 0 || cnt != 0) {
        std::cerr << "FAIL host findSessions self-filter cnt=" << cnt << "\n";
        return 20;
    }
    // Host updateSession (21,6) registers real Demonware ownerId, submitPerformance (21,9)
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_dw_blob(host_sid); w.write_u64(kHostDwId);
        if (!host.rpc(21, 6, a, err, cnt, unused, out) || err != 0) return 21;
    }
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u32(5); w.write_u64(kHostDwId); w.write_i64(2200);
        if (!host.rpc(21, 9, a, err, cnt, unused, out) || err != 0) return 23;
    }
    std::cout << "PASS Host createSession + update(6) + submitPerf(9)\n";

    // 4. Client calls findSessions (21,5) with WRONG mode (q_type=5 Escalation vs Host type=6) -> MUST return 0!
    {
        std::vector<uint8_t> qa; tfoc::bd::BdWriter qw(qa); qw.set_type_checked(true);
        qw.write_u32(1); qw.write_u32(0); qw.write_u32(50); qw.write_u32(5);
        qw.write_u32(0x75BE5879); qw.write_u32(7); qw.write_u32(1); qw.write_u32(1);
        if (!cli.rpc(21, 5, qa, err, cnt, unused, out) || err != 0 || cnt != 0) {
            std::cerr << "FAIL client cross-mode filter expected 0 got cnt=" << cnt << "\n";
            return 24;
        }
    }
    // 4a. Client calls findSessions (21,5) with MATCHING mode (q_type=6) but WRONG playlist (q_pl=9 vs Host pl=7) -> MUST return 0!
    {
        std::vector<uint8_t> qa; tfoc::bd::BdWriter qw(qa); qw.set_type_checked(true);
        qw.write_u32(1); qw.write_u32(0); qw.write_u32(50); qw.write_u32(6);
        qw.write_u32(0x75BE5879); qw.write_u32(9); qw.write_u32(1); qw.write_u32(1);
        if (!cli.rpc(21, 5, qa, err, cnt, unused, out) || err != 0 || cnt != 0) {
            std::cerr << "FAIL client cross-playlist filter expected 0 got cnt=" << cnt << "\n";
            return 24;
        }
    }
    // Client calls findSessions (21,5) with MATCHING mode (q_type=6) AND playlist (q_pl=7) -> must decode base + all 7 TnMatchMakingInfo ext fields!
    {
        std::vector<uint8_t> qa; tfoc::bd::BdWriter qw(qa); qw.set_type_checked(true);
        qw.write_u32(1); qw.write_u32(0); qw.write_u32(50); qw.write_u32(6);
        qw.write_u32(0x75BE5879); qw.write_u32(7); qw.write_u32(1); qw.write_u32(1);
        if (!cli.rpc(21, 5, qa, err, cnt, unused, out) || err != 0 || cnt != 1) {
            std::cerr << "FAIL client findSessions err=" << err << " cnt=" << cnt << "\n";
            return 24;
        }
        tfoc::bd::BdReader rr(out.data(), out.size()); rr.set_type_checked(true);
        std::vector<uint8_t> got_ca, got_sid, got_b1;
        uint32_t cur_p = 0, max_p = 0, st = 99, u1 = 0, u3 = 0;
        uint64_t u2 = 0, u64_extra = 99;
        uint32_t pl_id = 99, is_open = 99;
        std::string s1, s2, s3;
        if (!rr.read_dw_blob(got_ca, 255) || got_ca.size() != 37 ||
            got_ca[30] != 127 || got_ca[31] != 200 || got_ca[32] != 0 || got_ca[33] != 1 ||
            got_ca[34] != 0x61 || got_ca[35] != 0x1E || got_ca[36] != 1 ||
            !rr.read_dw_blob(got_sid, 8) || got_sid != host_sid ||
            !rr.read_u32(st) || st != 6 || !rr.read_u32(max_p) || max_p != 12 ||
            !rr.read_u32(cur_p) || cur_p != 1 ||
            !rr.read_string(s1) || s1 != "Game" ||
            !rr.read_string(s2) || s2 != "TDM" ||
            !rr.read_dw_blob(got_b1, 16) || got_b1 != ext_nonce ||
            !rr.read_u32(u1) || u1 != 1 ||
            !rr.read_string(s3) || s3 != "HostPrime" ||
            !rr.read_u64(u2) || u2 != kHostDwId ||
            !rr.read_u32(u3) || u3 != 42 ||
            !rr.read_u64(u64_extra) || u64_extra != 0 ||
            !rr.read_u32(pl_id) || pl_id != 7 ||
            !rr.read_u32(is_open) || is_open != 1 ||
            rr.remaining_bytes() > 7) {
            std::cerr << "FAIL client findSessions TnMatchMakingInfo mismatch (s1=" << s1 << " s2=" << s2 << " u3=" << u3 << " rem=" << rr.remaining_bytes() << ")\n";
            return 25;
        }
    }
    // Client calls findSessionFromID (21,4), registers ownerId via (21,6), subscribes to ch=0 (11,1)
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_dw_blob(host_sid);
        if (!cli.rpc(21, 4, a, err, cnt, unused, out) || err != 0 || cnt != 1) return 26;
    }
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_dw_blob(host_sid); w.write_u64(kCliDwId);
        if (!cli.rpc(21, 6, a, err, cnt, unused, out) || err != 0) return 26;
    }
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u64(0);
        if (!cli.rpc(11, 1, a, err, cnt, unused, out) || err != 0) return 26;
    }

    auto parse_push_ch7 = [](const std::vector<uint8_t>& p, uint64_t& sender_id, std::string& sender_name,
                             uint64_t& ch_id, std::vector<uint8_t>& payload) -> bool {
        tfoc::bd::BdReader r(p.data(), p.size());
        r.set_mode(tfoc::bd::StreamMode::ByteMode);
        r.set_type_checked(false);
        uint8_t mt = 0; uint32_t pt = 0;
        r.read_u8(mt);
        r.set_type_checked(true);
        return mt == 2 && r.read_u32(pt) && pt == 7 &&
               r.read_u64(sender_id) && r.read_string(sender_name) &&
               r.read_u64(ch_id) && r.read_dw_blob(payload, 1024);
    };
    auto parse_push_inv6 = [](const std::vector<uint8_t>& p, uint64_t& sender_id, std::string& sender_name,
                              std::vector<uint8_t>& sid8, std::vector<uint8_t>& msg) -> bool {
        tfoc::bd::BdReader r(p.data(), p.size());
        r.set_mode(tfoc::bd::StreamMode::ByteMode);
        r.set_type_checked(false);
        uint8_t mt = 0; uint32_t pt = 0;
        r.read_u8(mt);
        r.set_type_checked(true);
        return mt == 2 && r.read_u32(pt) && pt == 6 &&
               r.read_u64(sender_id) && r.read_string(sender_name) &&
               r.read_dw_blob(sid8, 8) && sid8.size() == 8 && r.read_dw_blob(msg, 1024);
    };

    // 4b. Client sends 47B ReservationRequest (11,4) -> Host MUST receive pt=7 push with exact 47B & kCliDwId!
    {
        std::vector<uint8_t> req47 = {
            0x01, 0x00, 0x00, 0x00, 0x01,
            0x5F, 0x21, 0x47, 0xB8, 0xC4, 0x64, 0xA1, 0xDE,
            0x00, 0x00, 0x00, 0x10,
            '0','1','1','0','0','0','0','1','6','0','3','7','6','8','8','d',
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00
        };
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u64(0); w.write_dw_blob(req47);
        if (!cli.rpc(11, 4, a, err, cnt, unused, out) || err != 0) return 27;

        std::vector<uint8_t> push_pkt;
        if (!host.wait_push(push_pkt)) { std::cerr << "FAIL host did not receive 47B push\n"; return 34; }
        uint64_t sid_out = 0, ch_out = 99; std::string sn; std::vector<uint8_t> got;
        if (!parse_push_ch7(push_pkt, sid_out, sn, ch_out, got) ||
            sid_out != kCliDwId || ch_out != 0 || got != req47) {
            std::cerr << "FAIL host 47B push mismatch sid=" << std::hex << sid_out << " len=" << std::dec << got.size() << "\n";
            return 35;
        }
    }

    // 4c. Host sends 14B ReservationResponse (11,4) -> Client MUST receive pt=7 push through UpstreamRelay!
    {
        std::vector<uint8_t> rsp14 = {
            0x04, 0x00, 0x00, 0x00, 0x01,
            0x95, 0x0B, 0x7C, 0x79, 0x44, 0xEB, 0x22, 0x94,
            0x00
        };
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u64(0); w.write_dw_blob(rsp14);
        if (!host.rpc(11, 4, a, err, cnt, unused, out) || err != 0) return 36;

        std::vector<uint8_t> push_pkt;
        if (!cli.wait_push(push_pkt)) { std::cerr << "FAIL client did not receive 14B push via UpstreamRelay\n"; return 37; }
        uint64_t sid_out = 0, ch_out = 99; std::string sn; std::vector<uint8_t> got;
        if (!parse_push_ch7(push_pkt, sid_out, sn, ch_out, got) ||
            sid_out != kHostDwId || ch_out != 0 || got != rsp14) {
            std::cerr << "FAIL client 14B push mismatch sid=" << std::hex << sid_out << " len=" << std::dec << got.size() << "\n";
            return 38;
        }
    }

    // 4d. Host sends 43B commonAddr announcement (172.31.50.2) -> Client MUST receive rewritten 127.200.0.1:7777!
    {
        std::vector<uint8_t> ann43(43, 0);
        ann43[0] = 0x16; ann43[1] = 0x01; ann43[5] = 0x25;
        ann43[6] = 172; ann43[7] = 31; ann43[8] = 50; ann43[9] = 2; ann43[10] = 0x61; ann43[11] = 0x1E;
        ann43[36] = 172; ann43[37] = 31; ann43[38] = 50; ann43[39] = 2; ann43[40] = 0x61; ann43[41] = 0x1E;
        ann43[42] = 1;
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u64(0); w.write_dw_blob(ann43);
        if (!host.rpc(11, 4, a, err, cnt, unused, out) || err != 0) return 39;

        std::vector<uint8_t> push_pkt;
        if (!cli.wait_push(push_pkt)) { std::cerr << "FAIL client did not receive 43B ca push\n"; return 40; }
        uint64_t sid_out = 0, ch_out = 99; std::string sn; std::vector<uint8_t> got;
        if (!parse_push_ch7(push_pkt, sid_out, sn, ch_out, got) || got.size() != 43 ||
            got[36] != 127 || got[37] != 200 || got[38] != 0 || got[39] != 1 ||
            got[40] != 0x61 || got[41] != 0x1E || got[42] != 1) {
            std::cerr << "FAIL client 43B commonAddr rewrite mismatch\n";
            return 41;
        }
    }

    // 4d2. Host sends 93B 0x08 host-migration announce (172.31.48.1) -> Client MUST receive rewritten 127.200.0.1:7777!
    {
        std::vector<uint8_t> mig93(93, 0);
        mig93[0] = 0x08;
        mig93[1] = 172; mig93[2] = 31; mig93[3] = 48; mig93[4] = 1; mig93[5] = 0x61; mig93[6] = 0x1E;
        mig93[31] = 172; mig93[32] = 31; mig93[33] = 48; mig93[34] = 1; mig93[35] = 0x61; mig93[36] = 0x1E;
        mig93[37] = 1;
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_u64(0); w.write_dw_blob(mig93);
        if (!host.rpc(11, 4, a, err, cnt, unused, out) || err != 0) return 52;

        std::vector<uint8_t> push_pkt;
        if (!cli.wait_push(push_pkt)) { std::cerr << "FAIL client did not receive 93B 0x08 push\n"; return 53; }
        uint64_t sid_out = 0, ch_out = 99; std::string sn; std::vector<uint8_t> got;
        if (!parse_push_ch7(push_pkt, sid_out, sn, ch_out, got) || got.size() != 93 ||
            got[31] != 127 || got[32] != 200 || got[33] != 0 || got[34] != 1 ||
            got[35] != 0x61 || got[36] != 0x1E || got[37] != 1) {
            std::cerr << "FAIL client 93B 0x08 commonAddr rewrite mismatch\n";
            return 54;
        }
    }

    // 4e. Bidirectional bdSessionInvite (21,8 -> pt=6 push)
    {
        const uint8_t msg_u16[] = { 'J',0,'o',0,'i',0,'n',0,' ',0,'g',0,'a',0,'m',0,'e',0,0,0 };
        std::vector<uint8_t> mv(msg_u16, msg_u16 + sizeof(msg_u16));
        // Host registers Client into its session (21,6) -> must NOT overwrite Host's own dw_owner_id!
        {
            std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
            w.write_dw_blob(host_sid); w.write_u64(kCliDwId);
            if (!host.rpc(21, 6, a, err, cnt, unused, out) || err != 0) return 48;
        }
        // Host sends targeted 215B Game session join init (11,5 sendToUser) -> Client MUST receive rewritten 127.200.0.1:7777!
        {
            std::vector<uint8_t> join215(215, 0);
            join215[0] = 0x02; join215[1] = 0x01; join215[5] = 0x04;
            std::memcpy(join215.data() + 6, "Game", 4);
            join215[10] = 172; join215[11] = 31; join215[12] = 50; join215[13] = 2; join215[14] = 0x61; join215[15] = 0x1E;
            join215[40] = 172; join215[41] = 31; join215[42] = 50; join215[43] = 2; join215[44] = 0x61; join215[45] = 0x1E;
            join215[46] = 1;
            std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
            w.write_u64(0); w.write_u64(kCliDwId); w.write_dw_blob(join215);
            if (!host.rpc(11, 5, a, err, cnt, unused, out) || err != 0) return 49;

            std::vector<uint8_t> push_pkt;
            if (!cli.wait_push(push_pkt)) { std::cerr << "FAIL client did not receive 215B sendToUser push\n"; return 50; }
            uint64_t sid_out = 0, ch_out = 99; std::string sn; std::vector<uint8_t> got;
            if (!parse_push_ch7(push_pkt, sid_out, sn, ch_out, got) ||
                sid_out != kHostDwId || got.size() != 215 ||
                got[40] != 127 || got[41] != 200 || got[42] != 0 || got[43] != 1 ||
                got[44] != 0x61 || got[45] != 0x1E || got[46] != 1) {
                std::cerr << "FAIL client 215B sendToUser mismatch sid=" << std::hex << sid_out << " len=" << std::dec << got.size() << "\n";
                return 51;
            }
        }
        // Client -> Host (proves Host dw_owner_id was NOT overwritten when Host registered Client!)
        {
            std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
            w.write_dw_blob(host_sid); w.write_dw_blob(mv); w.write_u64(kHostDwId);
            if (!cli.rpc(21, 8, a, err, cnt, unused, out) || err != 0) return 42;
            std::vector<uint8_t> push_pkt;
            if (!host.wait_push(push_pkt)) { std::cerr << "FAIL host did not receive invite pt=6\n"; return 43; }
            uint64_t sid_out = 0; std::string sn; std::vector<uint8_t> got_sid, got_msg;
            if (!parse_push_inv6(push_pkt, sid_out, sn, got_sid, got_msg) ||
                sid_out != kCliDwId || got_sid != host_sid || got_msg != mv) {
                std::cerr << "FAIL host invite pt=6 mismatch\n";
                return 44;
            }
        }
        // Host -> Client (through UpstreamRelay!)
        {
            std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
            w.write_dw_blob(host_sid); w.write_dw_blob(mv); w.write_u64(kCliDwId);
            if (!host.rpc(21, 8, a, err, cnt, unused, out) || err != 0) return 45;
            std::vector<uint8_t> push_pkt;
            if (!cli.wait_push(push_pkt)) { std::cerr << "FAIL client did not receive invite pt=6\n"; return 46; }
            uint64_t sid_out = 0; std::string sn; std::vector<uint8_t> got_sid, got_msg;
            if (!parse_push_inv6(push_pkt, sid_out, sn, got_sid, got_msg) ||
                sid_out != kHostDwId || got_sid != host_sid || got_msg != mv) {
                std::cerr << "FAIL client invite pt=6 mismatch\n";
                return 47;
            }
        }
    }
    std::cout << "PASS Bidirectional push (pt=7 47B/14B/43B-ca-rewrite + pt=6 bdSessionInvite) over UpstreamRelay!\n";

    // 5. Verify personal save isolation after joining host!
    {
        if (!host.rpc(15, 2, read_key_args(0x0123), err, cnt, unused, out) || err != 0 || cnt != 1) return 28;
        tfoc::bd::BdReader hr(out.data(), out.size()); hr.set_type_checked(true);
        uint16_t hk = 0; int64_t hv = 0;
        if (!hr.read_u16(hk) || !hr.read_i64(hv) || hv != 99999) { std::cerr << "FAIL host save=" << hv << "\n"; return 29; }

        if (!cli.rpc(15, 2, read_key_args(0x0123), err, cnt, unused, out) || err != 0 || cnt != 1) return 30;
        tfoc::bd::BdReader cr(out.data(), out.size()); cr.set_type_checked(true);
        uint16_t ck = 0; int64_t cv = 0;
        if (!cr.read_u16(ck) || !cr.read_i64(cv) || cv != 11111) { std::cerr << "FAIL client save=" << cv << "\n"; return 31; }
    }
    std::cout << "PASS SaveVault isolation (host=99999, client=11111)\n";

    // 6. Host deletes session (21,3) -> Client sees 0 rooms
    {
        std::vector<uint8_t> a; tfoc::bd::BdWriter w(a); w.set_type_checked(true);
        w.write_dw_blob(host_sid);
        if (!host.rpc(21, 3, a, err, cnt, unused, out) || err != 0) return 32;
        if (!cli.rpc(21, 5, {}, err, cnt, unused, out) || err != 0 || cnt != 0) return 33;
    }
    std::cout << "PASS deleteSession(21,3) + empty findSessions(21,5)\n";

    WSACleanup();
    std::cout << "ALL DUAL-CLIENT LOBBY TESTS PASSED!\n";
    return 0;
}
