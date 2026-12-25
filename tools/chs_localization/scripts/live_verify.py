"""Launch TFOC, capture window screenshots safely, check logs/memory, and always clean up."""

import argparse
import ctypes
import ctypes.wintypes as wt
import os
import shutil
import subprocess
import sys
import time

import win32con
import win32gui
import win32ui
from PIL import Image, ImageGrab

GAME_ROOT = r"<FOC_ROOT>\Transformers - Fall of Cybertron"
BIN_DIR = os.path.join(GAME_ROOT, "Binaries")
EXE_PATH = os.path.join(BIN_DIR, "TFOC.exe")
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
            score = (1 if "TRANSFORMERS" in title.upper() else 0) * 10**9 + w * h
            found.append((score, hwnd, title, (l, t, r, b), pid.value))
        return True

    win32gui.EnumWindows(cb, None)
    if not found:
        return None
    found.sort(reverse=True)
    _, hwnd, title, rect, pid = found[0]
    return (hwnd, title, rect, pid)


def capture_hwnd(hwnd, out_path: str) -> bool:
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    # Try bringing to foreground briefly + ImageGrab (best for D3D9 games)
    try:
        win32gui.ShowWindow(hwnd, win32con.SW_RESTORE)
        ctypes.windll.user32.SetForegroundWindow(hwnd)
    except Exception:
        pass
    time.sleep(0.35)
    l, t, r, b = win32gui.GetClientRect(hwnd)
    sx, sy = win32gui.ClientToScreen(hwnd, (0, 0))
    w, h = r - l, b - t
    if w <= 0 or h <= 0:
        l, t, r, b = win32gui.GetWindowRect(hwnd)
        sx, sy, w, h = l, t, r - l, b - t
    try:
        img = ImageGrab.grab(bbox=(sx, sy, sx + w, sy + h), all_screens=True)
        img.save(out_path)
        print(f"Captured {out_path} ({img.size[0]}x{img.size[1]})")
        return True
    except Exception as e:
        print(f"ImageGrab failed ({e}), trying PrintWindow...")
    try:
        hdc = win32gui.GetWindowDC(hwnd)
        mfc = win32ui.CreateDCFromHandle(hdc)
        save_dc = mfc.CreateCompatibleDC()
        bmp = win32ui.CreateBitmap()
        bmp.CreateCompatibleBitmap(mfc, w, h)
        save_dc.SelectObject(bmp)
        ctypes.windll.user32.PrintWindow(hwnd, save_dc.GetSafeHdc(), 2)
        info = bmp.GetInfo()
        bits = bmp.GetBitmapBits(True)
        img = Image.frombuffer("RGB", (info["bmWidth"], info["bmHeight"]), bits, "raw", "BGRX", 0, 1)
        win32gui.DeleteObject(bmp.GetHandle())
        save_dc.DeleteDC()
        mfc.DeleteDC()
        win32gui.ReleaseDC(hwnd, hdc)
        img.save(out_path)
        print(f"Captured (PrintWindow) {out_path} ({img.size[0]}x{img.size[1]})")
        return True
    except Exception as e:
        print(f"PrintWindow failed: {e}")
        return False


def send_key(hwnd, vk: int, hold: float = 0.08):
    WM_KEYDOWN = 0x0100
    WM_KEYUP = 0x0101
    win32gui.PostMessage(hwnd, WM_KEYDOWN, vk, 0)
    time.sleep(hold)
    win32gui.PostMessage(hwnd, WM_KEYUP, vk, 0)


def send_key_global(vk: int, hold: float = 0.08):
    try:
        ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
        time.sleep(hold)
        ctypes.windll.user32.keybd_event(vk, 0, 2, 0)
    except Exception:
        pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--prefix", default="m1")
    ap.add_argument("--wait", type=int, default=22)
    ap.add_argument("--map", default=None)
    ap.add_argument("--send-enter", action="store_true")
    ap.add_argument("--temp-player", default=None)
    ap.add_argument("--enable-diag", action="store_true")
    args = ap.parse_args()

    os.makedirs(args.out_dir, exist_ok=True)
    ini_bak_bytes = None
    if args.temp_player or args.enable_diag:
        ini_bak_bytes = open(FIX_INI, "rb").read()
        ini_text = ini_bak_bytes.decode("utf-8")
        lines = ini_text.splitlines()
        new_lines = []
        for ln in lines:
            if args.temp_player and ln.strip().startswith("PlayerName="):
                new_lines.append(f"PlayerName={args.temp_player}")
            elif args.enable_diag and ln.strip().startswith("EnableDiagnosticLog="):
                new_lines.append("EnableDiagnosticLog=1")
            elif args.enable_diag and ln.strip().startswith("EnableBdLog="):
                new_lines.append("EnableBdLog=1")
            else:
                new_lines.append(ln)
        # Write UTF-16LE with BOM so Windows GetPrivateProfileStringW reads CJK cleanly
        with open(FIX_INI, "w", encoding="utf-16", newline="\r\n") as f:
            f.write("\n".join(new_lines) + "\n")
        print(f"Temporarily patched tfoc_fix.ini as UTF-16LE BOM (player={args.temp_player}, diag={args.enable_diag})")

    # Record log offsets
    fix_off = os.path.getsize(FIX_LOG) if os.path.exists(FIX_LOG) else 0
    net_off = os.path.getsize(NET_LOG) if os.path.exists(NET_LOG) else 0

    cmd = [EXE_PATH]
    if args.map:
        cmd.append(args.map)

    p = subprocess.Popen(cmd, cwd=BIN_DIR)
    print(f"Spawned TFOC.exe pid={p.pid} cmd={cmd}")
    try:
        hwnd = None
        t0 = time.time()
        while time.time() - t0 < args.wait:
            if p.poll() is not None:
                print(f"ERROR: TFOC.exe exited early with code {p.returncode} after {time.time()-t0:.1f}s!")
                break
            info = find_tfoc_hwnd(p.pid)
            if info:
                hwnd, title, rect, pid = info
                if time.time() - t0 >= 8:
                    break
            time.sleep(0.5)

        if p.poll() is None and hwnd:
            print(f"Window found: hwnd=0x{hwnd:X} title={title!r} rect={rect}")
            # Wait remaining time for splash/movies -> main menu
            rem = max(0.0, args.wait - (time.time() - t0))
            if rem > 0:
                time.sleep(rem)
            # Re-query window (TFOC resizes from 640x480 to full resolution after boot)
            info2 = find_tfoc_hwnd(p.pid)
            if info2:
                hwnd, title, rect, pid = info2
                print(f"Window refreshed: hwnd=0x{hwnd:X} title={title!r} rect={rect}")
            if p.poll() is not None:
                print(f"ERROR: TFOC.exe crashed before capture, code={p.returncode}")
            else:
                capture_hwnd(hwnd, os.path.join(args.out_dir, f"{args.prefix}_01.png"))
                if args.send_enter:
                    for step, vk in enumerate([0x0D, 0x20, 0x0D, 0x0D], start=2):
                        try:
                            win32gui.ShowWindow(hwnd, win32con.SW_RESTORE)
                            ctypes.windll.user32.keybd_event(0x12, 0, 0, 0)  # Alt press trick for foreground
                            ctypes.windll.user32.SetForegroundWindow(hwnd)
                            ctypes.windll.user32.keybd_event(0x12, 0, 2, 0)
                        except Exception:
                            pass
                        time.sleep(0.6)
                        send_key_global(vk)
                        time.sleep(4.0)
                        if p.poll() is not None:
                            print(f"ERROR: exited at step {step} code={p.returncode}")
                            break
                        capture_hwnd(hwnd, os.path.join(args.out_dir, f"{args.prefix}_{step:02d}.png"))
        else:
            print(f"No window found or exited early (poll={p.poll()}).")
    finally:
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait(timeout=3)
            print("Terminated TFOC.exe cleanly.")
        if ini_bak_bytes is not None:
            with open(FIX_INI, "wb") as f:
                f.write(ini_bak_bytes)
            print("Restored original tfoc_fix.ini (exact raw bytes).")

        # Print new log lines
        for label, path, off in [("TFOCFix.log", FIX_LOG, fix_off), ("tfoc_net.log", NET_LOG, net_off)]:
            if os.path.exists(path):
                sz = os.path.getsize(path)
                if sz > off:
                    with open(path, "r", encoding="utf-8", errors="replace") as f:
                        f.seek(off)
                        tail = f.read()
                    print(f"\n=== New {label} ({len(tail)} chars) ===")
                    print(tail[-2500:])


if __name__ == "__main__":
    main()
