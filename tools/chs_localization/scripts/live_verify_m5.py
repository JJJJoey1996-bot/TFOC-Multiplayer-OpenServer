"""M5 live verification script: captures Campaign Chapter 1 subtitles, Settings, and MP nickname screens."""

import argparse
import ctypes
import os
import subprocess
import time

import win32con
import win32gui
from PIL import ImageGrab

GAME_ROOT = r"<FOC_ROOT>\Transformers - Fall of Cybertron"
BIN_DIR = os.path.join(GAME_ROOT, "Binaries")
EXE_PATH = os.path.join(BIN_DIR, "TFOC.exe")
SRV_PATH = os.path.join(GAME_ROOT, "tfoc_server.exe")
FIX_LOG = os.path.join(BIN_DIR, "plugins", "TFOCFix.log")
NET_LOG = os.path.join(BIN_DIR, "tfoc_net.log")
FIX_INI = os.path.join(GAME_ROOT, "tfoc_fix.ini")


def find_tfoc_hwnd(target_pid: int):
    found = []

    def cb(hwnd, _):
        pid = ctypes.c_ulong(0)
        ctypes.windll.user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value != target_pid:
            return True
        if not win32gui.IsWindowVisible(hwnd):
            return True
        title = win32gui.GetWindowText(hwnd)
        if "D3DProxyWindow" in title:
            return True
        l, t, r, b = win32gui.GetWindowRect(hwnd)
        w, h = r - l, b - t
        if w >= 320 and h >= 240:
            score = (1 if ("TRANSFORMERS" in title.upper() or "变形金刚" in title) else 0) * 10**9 + w * h
            found.append((score, hwnd, title, (l, t, r, b)))
        return True

    win32gui.EnumWindows(cb, None)
    if not found:
        return None
    found.sort(reverse=True)
    _, hwnd, title, rect = found[0]
    return hwnd, title, rect


def focus_hwnd(hwnd):
    try:
        win32gui.ShowWindow(hwnd, win32con.SW_RESTORE)
        ctypes.windll.user32.keybd_event(0x12, 0, 0, 0)
        ctypes.windll.user32.SetForegroundWindow(hwnd)
        ctypes.windll.user32.keybd_event(0x12, 0, 2, 0)
    except Exception:
        pass
    time.sleep(0.25)


def press_vk(hwnd, vk: int, hold: float = 0.08):
    focus_hwnd(hwnd)
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    time.sleep(hold)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


def capture(hwnd, out_path: str):
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    focus_hwnd(hwnd)
    l, t, r, b = win32gui.GetClientRect(hwnd)
    sx, sy = win32gui.ClientToScreen(hwnd, (0, 0))
    w, h = r - l, b - t
    if w <= 0 or h <= 0:
        l, t, r, b = win32gui.GetWindowRect(hwnd)
        sx, sy, w, h = l, t, r - l, b - t
    img = ImageGrab.grab(bbox=(sx, sy, sx + w, sy + h), all_screens=True)
    img.save(out_path)
    print(f"Captured {out_path} ({img.size[0]}x{img.size[1]})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=["campaign_subs", "settings_and_mp", "direct_map"], required=True)
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--map", default=None)
    ap.add_argument("--temp-player", default=None)
    args = ap.parse_args()

    os.makedirs(args.out_dir, exist_ok=True)
    ini_bak = None
    srv = None
    fix_off = os.path.getsize(FIX_LOG) if os.path.exists(FIX_LOG) else 0
    net_off = os.path.getsize(NET_LOG) if os.path.exists(NET_LOG) else 0

    if args.temp_player:
        ini_bak = open(FIX_INI, "rb").read()
        txt = ini_bak.decode("utf-8")
        out_lines = []
        for ln in txt.splitlines():
            if ln.strip().startswith("PlayerName="):
                out_lines.append(f"PlayerName={args.temp_player}")
            elif ln.strip().startswith("EnableDiagnosticLog="):
                out_lines.append("EnableDiagnosticLog=1")
            elif ln.strip().startswith("Mode="):
                out_lines.append("Mode=lan")
            else:
                out_lines.append(ln)
        with open(FIX_INI, "w", encoding="utf-16", newline="\r\n") as f:
            f.write("\n".join(out_lines) + "\n")
        print(f"Patched tfoc_fix.ini UTF-16LE BOM: PlayerName={args.temp_player}, Mode=lan")
        if os.path.exists(SRV_PATH):
            srv = subprocess.Popen([SRV_PATH], cwd=GAME_ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            print(f"Started local tfoc_server.exe pid={srv.pid}")
            time.sleep(1.5)

    cmd = [EXE_PATH]
    if args.mode == "direct_map" and args.map:
        cmd.append(args.map)

    p = subprocess.Popen(cmd, cwd=BIN_DIR)
    print(f"Spawned TFOC.exe pid={p.pid} mode={args.mode} cmd={cmd}")
    try:
        hwnd = None
        t0 = time.time()
        while time.time() - t0 < 30:
            if p.poll() is not None:
                print(f"ERROR: exited early code={p.returncode}")
                return
            info = find_tfoc_hwnd(p.pid)
            if info:
                hwnd, title, rect = info
                if time.time() - t0 >= 22:
                    break
            time.sleep(0.5)
        if not hwnd:
            print("ERROR: window not found")
            return
        print(f"Main window: hwnd=0x{hwnd:X} title={title!r} rect={rect}")

        if args.mode == "campaign_subs":
            # Skip intro logo -> main menu
            press_vk(hwnd, 0x0D)
            time.sleep(4.0)
            capture(hwnd, os.path.join(args.out_dir, "m5_camp_01_menu.png"))
            # Enter Campaign (currently highlighted: 战役)
            press_vk(hwnd, 0x0D)
            time.sleep(3.5)
            capture(hwnd, os.path.join(args.out_dir, "m5_camp_02_chselect.png"))
            # Select Chapter 1 -> Warning dialog
            press_vk(hwnd, 0x0D)
            time.sleep(2.5)
            # Confirm Continue on Warning dialog
            press_vk(hwnd, 0x0D)
            # Wait for load screen + opening cutscene/subtitles!
            for idx, delay in enumerate([8, 12, 8, 8, 8, 8], start=3):
                time.sleep(delay)
                if p.poll() is not None:
                    print(f"ERROR: exited at step {idx} code={p.returncode}")
                    break
                capture(hwnd, os.path.join(args.out_dir, f"m5_camp_{idx:02d}.png"))

        elif args.mode == "settings_and_mp":
            VK_DOWN, VK_ENTER, VK_ESC = 0x28, 0x0D, 0x1B
            press_vk(hwnd, VK_ENTER)  # skip intro
            time.sleep(4.0)
            capture(hwnd, os.path.join(args.out_dir, "m5_ui_01_menu.png"))
            # Menu items: 继续(0), 战役(1), 多人模式(2), 升级模式(3), 设置(4), 额外内容(5), 退出游戏(6)
            # Go down 3 times from 战役(1) -> 设置(4)
            for _ in range(3):
                press_vk(hwnd, VK_DOWN)
                time.sleep(0.35)
            press_vk(hwnd, VK_ENTER)
            time.sleep(2.5)
            capture(hwnd, os.path.join(args.out_dir, "m5_ui_02_settings.png"))
            press_vk(hwnd, VK_ESC)
            time.sleep(1.5)
            # Go up 2 times from 设置(4) -> 多人模式(2)
            for _ in range(2):
                press_vk(hwnd, 0x26)  # VK_UP
                time.sleep(0.35)
            press_vk(hwnd, VK_ENTER)
            for idx, delay in enumerate([4, 6, 8, 8], start=3):
                time.sleep(delay)
                if p.poll() is not None:
                    print(f"ERROR: exited at mp step {idx} code={p.returncode}")
                    break
                capture(hwnd, os.path.join(args.out_dir, f"m5_ui_{idx:02d}_mp.png"))

        elif args.mode == "direct_map":
            for idx, delay in enumerate([6, 8, 8, 8], start=1):
                time.sleep(delay)
                if p.poll() is not None:
                    break
                capture(hwnd, os.path.join(args.out_dir, f"m5_map_{idx:02d}.png"))

    finally:
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait(timeout=3)
            print("Terminated TFOC.exe cleanly.")
        if srv is not None and srv.poll() is None:
            srv.terminate()
            try:
                srv.wait(timeout=5)
            except subprocess.TimeoutExpired:
                srv.kill()
                srv.wait(timeout=3)
            print("Terminated tfoc_server.exe cleanly.")
        if ini_bak is not None:
            with open(FIX_INI, "wb") as f:
                f.write(ini_bak)
            print("Restored original tfoc_fix.ini raw bytes.")

        for label, path, off in [("TFOCFix.log", FIX_LOG, fix_off), ("tfoc_net.log", NET_LOG, net_off)]:
            if os.path.exists(path):
                sz = os.path.getsize(path)
                if sz > off:
                    with open(path, "r", encoding="utf-8", errors="replace") as f:
                        f.seek(off)
                        tail = f.read()
                    print(f"\n=== New {label} ({len(tail)} chars) ===")
                    for ln in tail.splitlines():
                        if any(k in ln for k in ("[HEALTH]", "ERROR", "WARN", "Persona", "player=", "persona=", "Peers", "GetFriend", "FATAL", "crash")):
                            print(" ", ln)


if __name__ == "__main__":
    main()
