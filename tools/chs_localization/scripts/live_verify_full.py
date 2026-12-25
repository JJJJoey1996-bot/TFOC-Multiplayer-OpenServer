"""Full 5-scene live verification for Chapter 1 Section 1 + Loading + Pause + Cutscene/Combat Subtitles + MP."""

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
OUT_DIR = r"<FOC_ROOT>\CHS PATCH\work\screenshots"


def find_tfoc_hwnd(target_pid: int):
    found = []

    def cb(hwnd, _):
        pid = ctypes.c_ulong(0)
        ctypes.windll.user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value != target_pid or not win32gui.IsWindowVisible(hwnd):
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
    return found[0][1:]


def focus_hwnd(hwnd):
    try:
        win32gui.ShowWindow(hwnd, win32con.SW_RESTORE)
        ctypes.windll.user32.keybd_event(0x12, 0, 0, 0)
        ctypes.windll.user32.SetForegroundWindow(hwnd)
        ctypes.windll.user32.keybd_event(0x12, 0, 2, 0)
    except Exception:
        pass
    time.sleep(0.15)


def press_vk(hwnd, vk: int, hold: float = 0.08):
    focus_hwnd(hwnd)
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    time.sleep(hold)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


def capture(hwnd, name: str):
    os.makedirs(OUT_DIR, exist_ok=True)
    path = os.path.join(OUT_DIR, name)
    focus_hwnd(hwnd)
    l, t, r, b = win32gui.GetClientRect(hwnd)
    sx, sy = win32gui.ClientToScreen(hwnd, (0, 0))
    w, h = r - l, b - t
    if w <= 0 or h <= 0:
        l, t, r, b = win32gui.GetWindowRect(hwnd)
        sx, sy, w, h = l, t, r - l, b - t
    img = ImageGrab.grab(bbox=(sx, sy, sx + w, sy + h), all_screens=True)
    img.save(path)
    print(f"Captured {name} ({img.size[0]}x{img.size[1]})")


def click_client(hwnd, fx: float, fy: float):
    focus_hwnd(hwnd)
    l, t, r, b = win32gui.GetClientRect(hwnd)
    sx, sy = win32gui.ClientToScreen(hwnd, (0, 0))
    x = sx + int((r - l) * fx)
    y = sy + int((b - t) * fy)
    ctypes.windll.user32.SetCursorPos(x, y)
    time.sleep(0.1)
    ctypes.windll.user32.mouse_event(0x0002, 0, 0, 0, 0)  # LEFTDOWN
    time.sleep(0.08)
    ctypes.windll.user32.mouse_event(0x0004, 0, 0, 0, 0)  # LEFTUP


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--scene", choices=["ch1_full", "mp_lobby", "settings_sub"], required=True)
    args = ap.parse_args()

    fix_off = os.path.getsize(FIX_LOG) if os.path.exists(FIX_LOG) else 0
    srv = None
    if args.scene == "mp_lobby" and os.path.exists(SRV_PATH):
        srv = subprocess.Popen([SRV_PATH], cwd=GAME_ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.5)

    p = subprocess.Popen([EXE_PATH], cwd=BIN_DIR)
    print(f"Spawned TFOC.exe pid={p.pid} scene={args.scene}")
    try:
        hwnd = None
        t0 = time.time()
        while time.time() - t0 < 35:
            if p.poll() is not None:
                print(f"ERROR: TFOC.exe exited early code={p.returncode} after {time.time()-t0:.1f}s!")
                return
            info = find_tfoc_hwnd(p.pid)
            if info:
                hwnd, title, rect = info
                if time.time() - t0 >= 23:
                    break
            time.sleep(0.5)
        if not hwnd:
            print("ERROR: Main window not found!")
            return
        print(f"Window: hwnd=0x{hwnd:X} title={title!r} rect={rect}")

        VK_ENTER, VK_ESC, VK_DOWN, VK_UP = 0x0D, 0x1B, 0x28, 0x26
        # Skip intro movie -> main menu
        press_vk(hwnd, VK_ENTER)
        time.sleep(4.0)
        capture(hwnd, f"v2_{args.scene}_00_menu.png")

        if args.scene == "ch1_full":
            # Main menu has 战役 highlighted -> wait for chapter select animation to finish
            press_vk(hwnd, VK_ENTER)
            time.sleep(4.0)
            capture(hwnd, "v2_ch1_01_after_enter.png")
            # Select Chapter 1 -> Warning dialog
            press_vk(hwnd, VK_ENTER)
            time.sleep(2.5)
            # Click 继续 button directly (center-left of Warning dialog)
            click_client(hwnd, 0.48, 0.562)
            time.sleep(0.5)
            press_vk(hwnd, VK_ENTER)
            # Capture loading screen rapidly (Scene A: loading screen tips!)
            for i in range(1, 5):
                time.sleep(1.5)
                if p.poll() is not None:
                    print(f"ERROR: crashed during load code={p.returncode}")
                    return
                capture(hwnd, f"v3_ch1_load_{i:02d}.png")
            # Wait to catch opening cutscene dialogue (Scene B: subtitles!)
            time.sleep(4.0)
            for i in range(1, 13):
                time.sleep(2.5)
                if p.poll() is not None:
                    print(f"ERROR: crashed during cutscene code={p.returncode}")
                    return
                capture(hwnd, f"v3_ch1_cut_{i:02d}.png")
            # Wait for live combat/gameplay + capture dialogue & HUD (Scene C)
            for i in range(1, 10):
                time.sleep(2.5)
                if p.poll() is not None:
                    print(f"ERROR: crashed during combat code={p.returncode}")
                    return
                capture(hwnd, f"v3_ch1_play_{i:02d}.png")
            # Pause menu INSIDE live combat (Scene D: bottom-left & Cybertronian glyphs!)
            press_vk(hwnd, VK_ESC)
            time.sleep(2.0)
            capture(hwnd, "v3_ch1_pause.png")

        elif args.scene == "mp_lobby":
            # Down from 战役(1) -> 多人模式(2)
            press_vk(hwnd, VK_DOWN)
            time.sleep(0.4)
            press_vk(hwnd, VK_ENTER)
            time.sleep(6.0)
            capture(hwnd, "v2_mp_lobby_01.png")
            time.sleep(4.0)
            capture(hwnd, "v2_mp_lobby_02.png")

        elif args.scene == "settings_sub":
            for _ in range(3):
                press_vk(hwnd, VK_DOWN)
                time.sleep(0.35)
            press_vk(hwnd, VK_ENTER)
            time.sleep(2.0)
            capture(hwnd, "v2_settings_main.png")
            # Enter 显示 (0)
            press_vk(hwnd, VK_ENTER)
            time.sleep(1.5)
            capture(hwnd, "v2_settings_display.png")
            press_vk(hwnd, VK_ESC)
            time.sleep(1.0)
            # Down twice -> 音频 (2)
            for _ in range(2):
                press_vk(hwnd, VK_DOWN)
                time.sleep(0.3)
            press_vk(hwnd, VK_ENTER)
            time.sleep(1.5)
            capture(hwnd, "v2_settings_audio.png")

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
        if os.path.exists(FIX_LOG):
            sz = os.path.getsize(FIX_LOG)
            if sz > fix_off:
                with open(FIX_LOG, "r", encoding="utf-8", errors="replace") as f:
                    f.seek(fix_off)
                    tail = f.read()
                for ln in tail.splitlines():
                    if any(k in ln for k in ("[HEALTH]", "ERROR", "FATAL")):
                        print(" ", ln)


if __name__ == "__main__":
    main()
