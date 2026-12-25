import http.server
import json
import os
import shutil
import socket
import subprocess
import tempfile
import threading
import time
import urllib.request

BUILD_OUT = r"<BUILD_SCRATCH>\tfoc_build_out"
SRV_EXE = os.path.join(BUILD_OUT, "tfoc_server.exe")
PROBE_EXE = os.path.join(BUILD_OUT, "dw_lobby_probe.exe")
OUT_JSON = r"<FOC_ROOT>\TFOC_RE_DB\evidence\verify_dual_lobby.json"

HOST_AUTH, HOST_LOBBY, HOST_API, HOST_RELAY_API, HOST_LAN = 13075, 13074, 21412, 21413, 14102
CLI_AUTH, CLI_LOBBY, CLI_API, CLI_RELAY_API, CLI_LAN = 13175, 13174, 21512, 21513, 14103

HOST_NATTRAV_INJECTED = []


class MockHostRelayHandler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        if self.path == "/nattrav_reply":
            cl = int(self.headers.get("Content-Length", "0"))
            payload = json.loads(self.rfile.read(cl).decode("utf-8"))
            dst_port = int(payload.get("dst_port", 0))
            pkt = bytes.fromhex(payload.get("hex", ""))
            ok = (len(pkt) == 29 and pkt[0] == 0x0C and dst_port > 0)
            if ok:
                HOST_NATTRAV_INJECTED.append({"dst_port": dst_port, "len": len(pkt), "op": pkt[0]})
                us = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                us.sendto(pkt, ("127.0.0.1", dst_port))
                us.close()
            body = json.dumps({"ok": ok}).encode()
            self.send_response(200 if ok else 400)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_response(404)
            self.end_headers()

    def log_message(self, fmt, *args):
        pass


class MockRelayHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/status":
            body = json.dumps({
                "ok": True,
                "role": "joined",
                "relay_auth_port": HOST_AUTH,
                "relay_lobby_port": HOST_LOBBY,
            }).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_response(404)
            self.end_headers()

    def log_message(self, fmt, *args):
        pass


def write_ini(path, auth_p, lobby_p, stun_p, api_p, relay_api_p, lan_p, player, upstream):
    txt = f"""[Network]
Mode=steam_relay
JoinPolicy=auto
RoomName=Test Lobby Room
PlayerName={player}
MaxPlayers=10
LanHostIP=127.0.0.1
AuthPort={auth_p}
LobbyPort={lobby_p}
StunPort={stun_p}
LanBeaconPort={lan_p}
ServerApiPort={api_p}
RelayApiPort={relay_api_p}
SteamAppId=480
VirtualHostIP=127.200.0.1

[Save]
LocalSaveEnabled=1
SeedPublisherCache=1
UpstreamMatchmakingRelay={1 if upstream else 0}

[Diagnostics]
EnableDiagnosticLog=1
"""
    with open(path, "w", encoding="utf-8") as f:
        f.write(txt)


def http_json(port, method, path, data=None):
    raw = json.dumps(data).encode("utf-8") if data is not None else None
    headers = {"Content-Type": "application/json"} if raw is not None else {}
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=raw, headers=headers, method=method)
    with urllib.request.urlopen(req, timeout=6.0) as resp:
        return json.loads(resp.read().decode("utf-8"))


def wait_api(port, timeout=6.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        try:
            return http_json(port, "GET", "/status")
        except Exception:
            time.sleep(0.15)
    raise RuntimeError(f"API on port {port} did not come up")


def main():
    tmp = tempfile.mkdtemp(prefix="tfoc_dual_lobby_")
    host_dir = os.path.join(tmp, "host")
    cli_dir = os.path.join(tmp, "client")
    os.makedirs(host_dir, exist_ok=True)
    os.makedirs(cli_dir, exist_ok=True)
    shutil.copy2(SRV_EXE, os.path.join(host_dir, "tfoc_server.exe"))
    shutil.copy2(SRV_EXE, os.path.join(cli_dir, "tfoc_server.exe"))
    write_ini(os.path.join(host_dir, "tfoc_fix.ini"), HOST_AUTH, HOST_LOBBY, HOST_LOBBY, HOST_API, HOST_RELAY_API, HOST_LAN, "HostPrime", False)
    write_ini(os.path.join(cli_dir, "tfoc_fix.ini"), CLI_AUTH, CLI_LOBBY, CLI_LOBBY, CLI_API, CLI_RELAY_API, CLI_LAN, "ClientJazz", True)

    httpd = http.server.ThreadingHTTPServer(("127.0.0.1", CLI_RELAY_API), MockRelayHandler)
    ht = threading.Thread(target=httpd.serve_forever, daemon=True)
    ht.start()
    host_httpd = http.server.ThreadingHTTPServer(("127.0.0.1", HOST_RELAY_API), MockHostRelayHandler)
    hht = threading.Thread(target=host_httpd.serve_forever, daemon=True)
    hht.start()

    p_host = p_cli = None
    f_host_out = f_cli_out = None
    result = {"ok": False}
    try:
        f_host_out = open(os.path.join(host_dir, "stdout.log"), "w", encoding="utf-8")
        f_cli_out = open(os.path.join(cli_dir, "stdout.log"), "w", encoding="utf-8")
        p_host = subprocess.Popen([os.path.join(host_dir, "tfoc_server.exe")], cwd=host_dir, stdout=f_host_out, stderr=subprocess.STDOUT)
        p_cli = subprocess.Popen([os.path.join(cli_dir, "tfoc_server.exe")], cwd=cli_dir, stdout=f_cli_out, stderr=subprocess.STDOUT)
        wait_api(HOST_API)
        wait_api(CLI_API)

        # Verify /sync_peers and /peers roundtrip (auto-friends backend + session_id/in_room parsing)
        http_json(HOST_API, "POST", "/sync_peers", [{"steam_id": "76561198044235562", "name": "ClientJazz", "rp": "00000000000003ee2 1,5 2,13"}])
        http_json(CLI_API, "POST", "/sync_peers", [{"steam_id": "76561199574509709", "name": "HostPrime", "rp": ""}])
        host_peers = http_json(HOST_API, "GET", "/peers")
        cli_peers = http_json(CLI_API, "GET", "/peers")
        assert host_peers["peers"][0].get("in_room") is True, f"expected in_room=True: {host_peers}"
        assert host_peers["peers"][0].get("session_id") == "00000000000003ee", f"bad session_id: {host_peers}"
        assert cli_peers["peers"][0].get("in_room") is False, f"expected in_room=False: {cli_peers}"

        # Verify /upstream/reset and /force_join endpoints respond cleanly
        rst = http_json(CLI_API, "POST", "/upstream/reset", {})
        assert rst.get("ok") is True, f"upstream/reset failed: {rst}"
        fj = http_json(HOST_API, "POST", "/force_join", {"target_steam_id": "76561198044235562"})
        assert fj.get("error") == "game_not_connected", f"unexpected force_join resp: {fj}"

        # Verify self-room exclusion flag works in /sync_remote_rooms
        http_json(HOST_API, "POST", "/sync_remote_rooms", [{
            "room_id": "steam-999999",
            "session_id": 999999,
            "name": "SelfLobby",
            "host_name": "HostPrime",
            "host_ip": "127.200.0.1",
            "host_port": 7777,
            "mode": "MP",
            "is_self": 1,
            "players": 1,
            "max_players": 10,
        }])

        pr = subprocess.run([PROBE_EXE, str(HOST_AUTH), str(HOST_LOBBY), str(CLI_AUTH), str(CLI_LOBBY)],
                            capture_output=True, text=True, timeout=15)
        print("PROBE_RC:", pr.returncode, flush=True)
        print("PROBE_OUT:\n" + pr.stdout, flush=True)
        if pr.stderr:
            print("PROBE_ERR:\n" + pr.stderr, flush=True)
        try:
            host_status = http_json(HOST_API, "GET", "/status")
        except Exception as e:
            host_status = {"err": str(e)}
        try:
            cli_status = http_json(CLI_API, "GET", "/status")
        except Exception as e:
            cli_status = {"err": str(e)}
        try:
            host_save = http_json(HOST_API, "GET", "/save/status")
        except Exception as e:
            host_save = {"err": str(e)}
        try:
            cli_save = http_json(CLI_API, "GET", "/save/status")
        except Exception as e:
            cli_save = {"err": str(e)}

        # Also verify /sync_remote_rooms after dw-* creation does NOT wipe dw-* sessions!
        host_log_txt = open(os.path.join(host_dir, "tfoc_server.log"), errors="ignore").read()
        relay_peer_distinct = ("RelayPeer_" in host_log_txt) and ("Authenticated user=HostPrime" in host_log_txt)

        # Regression test: create a dw-* session via /rooms/create (or probe already created/deleted one),
        # call /sync_remote_rooms with steam-999999, and confirm dw-* survives!
        http_json(HOST_API, "POST", "/rooms/create", {
            "room_id": "dw-77777",
            "source": "steam_relay",
            "name": "SurviveSync",
            "host_name": "HostPrime",
            "host_ip": "127.200.0.1",
            "host_port": 7777,
            "mode": "MP",
            "players": 1,
            "max_players": 10,
        })
        http_json(HOST_API, "POST", "/sync_remote_rooms", [{
            "room_id": "steam-888888",
            "session_id": 888888,
            "name": "SteamMirror",
            "host_name": "HostPrime",
            "host_ip": "127.200.0.1",
            "host_port": 7777,
            "mode": "MP",
            "is_self": 1,
            "players": 1,
            "max_players": 10,
        }])
        rooms_after_sync = http_json(HOST_API, "GET", "/rooms").get("rooms", [])
        dw_survived_sync = any(r.get("room_id") == "dw-77777" for r in rooms_after_sync)

        # Verify /set_player_name updates /peers self_name immediately
        http_json(HOST_API, "POST", "/set_player_name", {"player_name": "HostPrimeRenamed"})
        renamed_self = http_json(HOST_API, "GET", "/peers").get("self_name", "")
        http_json(HOST_API, "POST", "/set_player_name", {"player_name": "HostPrime"})

        result = {
            "ok": (
                pr.returncode == 0
                and host_status.get("stun_keepalives") == 4
                and host_status.get("stun_qos_pkts") == 1
                and host_status.get("stun_qos_replies") == 1
                and host_status.get("stun_nattrav_replies") == 1
                and len(HOST_NATTRAV_INJECTED) == 1
                and host_status.get("msg_channel_sends") == 5  # 1 init + 47B req + 14B rsp + 43B ann + 93B 0x08 mig
                and host_status.get("msg_user_sends") == 1     # 215B Game join init via svc=11,task=5!
                and host_status.get("push_msgs_sent") == 5     # 47B + 14B + 43B + 93B + 215B pushed!
                and host_status.get("push_invites_sent") == 2  # client->host + host->client!
                and cli_status.get("push_msgs_sent") == 5      # 14B + 43B + 93B + 215B + invite forwarded through UpstreamRelay!
                and host_save.get("keys") == 1
                and cli_save.get("keys") == 1
                and len(host_peers.get("peers", [])) == 1
                and len(cli_peers.get("peers", [])) == 1
                and relay_peer_distinct
                and dw_survived_sync
                and renamed_self == "HostPrimeRenamed"
            ),
            "probe_rc": pr.returncode,
            "probe_stdout": pr.stdout.strip().splitlines(),
            "probe_stderr": pr.stderr.strip(),
            "host_nattrav_injected": HOST_NATTRAV_INJECTED,
            "host_status": host_status,
            "client_status": cli_status,
            "host_save": host_save,
            "client_save": cli_save,
            "host_peers": host_peers,
            "client_peers": cli_peers,
            "relay_peer_distinct": relay_peer_distinct,
            "dw_survived_sync": dw_survived_sync,
            "renamed_self": renamed_self,
        }
        with open(OUT_JSON, "w", encoding="utf-8") as f:
            json.dump(result, f, indent=2)
        print(json.dumps(result, indent=2))
        if not result["ok"]:
            print("--- HOST LOG ---")
            print(open(os.path.join(host_dir, "tfoc_server.log"), errors="ignore").read()[-1500:])
            print("--- CLIENT LOG ---")
            print(open(os.path.join(cli_dir, "tfoc_server.log"), errors="ignore").read()[-1500:])
    finally:
        for port in (HOST_API, CLI_API):
            try:
                http_json(port, "POST", "/shutdown")
            except Exception:
                pass
        for p in (p_host, p_cli):
            if p:
                try:
                    p.wait(timeout=4)
                except Exception:
                    p.kill()
        for fobj in (f_host_out, f_cli_out):
            if fobj:
                try:
                    fobj.close()
                except Exception:
                    pass
        httpd.shutdown()
        httpd.server_close()
        host_httpd.shutdown()
        host_httpd.server_close()
        shutil.rmtree(tmp, ignore_errors=True)
    raise SystemExit(0 if result["ok"] else 1)


if __name__ == "__main__":
    main()
