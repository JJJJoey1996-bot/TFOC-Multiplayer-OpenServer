import argparse
import ctypes
from ctypes import wintypes
import json
import os
import struct
import subprocess
import time

k32 = ctypes.windll.kernel32
k32.ReadProcessMemory.argtypes = [
    wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)
]
k32.OpenProcess.restype = wintypes.HANDLE

GAME_BIN = r"<FOC_ROOT>\Transformers - Fall of Cybertron\Binaries"
RE_DB = r"<FOC_ROOT>\TFOC_RE_DB"
OUT_DIR = os.path.join(RE_DB, "evidence")


class Mem:
    def __init__(self, pid):
        self.h = k32.OpenProcess(0x0410, False, pid)
        self._gn_cache = {}
        self._gd = 0
        self._gnum = 0

    def close(self):
        if self.h:
            k32.CloseHandle(self.h)
            self.h = None

    def rd(self, addr, sz):
        if not self.h or not addr or addr < 0x10000 or addr >= 0xFFF00000:
            return None
        buf = (ctypes.c_ubyte * sz)()
        n = ctypes.c_size_t(0)
        if k32.ReadProcessMemory(self.h, ctypes.c_void_p(addr), buf, sz, ctypes.byref(n)) and n.value == sz:
            return bytes(buf)
        return None

    def u32(self, a):
        b = self.rd(a, 4)
        return struct.unpack("<I", b)[0] if b else 0

    def i32(self, a):
        b = self.rd(a, 4)
        return struct.unpack("<i", b)[0] if b else 0

    def u8(self, a):
        b = self.rd(a, 1)
        return b[0] if b else 0

    def f32(self, a):
        b = self.rd(a, 4)
        return struct.unpack("<f", b)[0] if b else 0.0

    def vec3(self, a):
        b = self.rd(a, 12)
        return list(struct.unpack("<3f", b)) if b else [0.0, 0.0, 0.0]

    def fstr(self, a):
        b = self.rd(a, 12)
        if not b:
            return ""
        ptr, num, mx = struct.unpack("<III", b)
        if not ptr or num <= 0 or num > 256 or mx < num:
            return ""
        wb = self.rd(ptr, num * 2)
        return wb.decode("utf-16le", "ignore").rstrip("\x00") if wb else ""

    def refresh_gnames(self):
        b = self.rd(0x019B1D20, 12)
        if b:
            self._gd, self._gnum, _ = struct.unpack("<III", b)

    def gn(self, idx):
        if not self._gd or idx >= self._gnum:
            return ""
        if idx in self._gn_cache:
            return self._gn_cache[idx]
        ep = self.u32(self._gd + idx * 4)
        if not ep:
            return ""
        b = self.rd(ep + 8, 96)
        s = b.split(b"\x00", 1)[0].decode("ascii", "ignore") if b else ""
        self._gn_cache[idx] = s
        return s

    def oname(self, o):
        if not o or o < 0x10000 or o >= 0xFFF00000 or (o & 3):
            return ""
        b = self.rd(o + 4, 4)
        return self.gn(struct.unpack("<I", b)[0] >> 14) if b else ""

    def cls_name(self, o):
        if not o or o < 0x10000 or o >= 0xFFF00000 or (o & 3):
            return ""
        c = self.u32(o + 0x24)
        return self.oname(c)

    def all_objects(self):
        b = self.rd(0x019B1D5C, 12)
        if not b:
            return []
        go_d, go_n, _ = struct.unpack("<III", b)
        if not go_d or go_n == 0 or go_n > 600000:
            return []
        raw = self.rd(go_d, go_n * 4)
        if not raw:
            return []
        return struct.unpack("<" + "I" * go_n, raw)

    def find_hwnd_by_pid(self, pid):
        found = []
        WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def cb(hw, _):
            p = wintypes.DWORD(0)
            ctypes.windll.user32.GetWindowThreadProcessId(hw, ctypes.byref(p))
            if p.value == pid and ctypes.windll.user32.IsWindowVisible(hw):
                found.append(hw)
            return True
        ctypes.windll.user32.EnumWindows(WNDENUMPROC(cb), 0)
        return found


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--map", default="ESC_Ark_BASE_m")
    ap.add_argument("--mode", choices=["nullrhi", "server", "smallwin"], default="smallwin")
    ap.add_argument("--wait-spawn", type=int, default=45)
    ap.add_argument("--settle", type=int, default=12)
    ap.add_argument("--sample-sec", type=float, default=4.0)
    ap.add_argument("--hide-win", action="store_true")
    ap.add_argument("--temp-fps", type=int, default=-99)
    ap.add_argument("--temp-phys-rate", type=int, default=-1)
    ap.add_argument("--temp-tick-rate", type=int, default=-1)
    ap.add_argument("--out", default=os.path.join(OUT_DIR, "combat_baseline_esc.json"))
    args = ap.parse_args()

    ini_path = os.path.join(os.path.dirname(GAME_BIN), "tfoc_fix.ini")
    orig_ini = open(ini_path, "rb").read()
    # Temporarily force Borderless=0 so smallwin stays tiny and unobtrusive (restored byte-for-byte in finally!)
    patched_ini = orig_ini
    if args.mode == "smallwin":
        import re
        txt = orig_ini.decode("utf-8", "ignore")
        txt = txt.replace("Borderless=1", "Borderless=0", 1)
        if args.temp_fps != -99:
            txt = re.sub(r"TargetFPS=-?\d+", f"TargetFPS={args.temp_fps}", txt, count=1)
        if args.temp_phys_rate >= 0:
            txt = re.sub(r"PhysicsFixedRate=-?\d+", f"PhysicsFixedRate={args.temp_phys_rate}", txt, count=1)
        if args.temp_tick_rate >= 0:
            txt = re.sub(r"NetServerMaxTickRate=-?\d+", f"NetServerMaxTickRate={args.temp_tick_rate}", txt, count=1)
        patched_ini = txt.encode("utf-8")
        with open(ini_path, "wb") as f:
            f.write(patched_ini)

    exe = os.path.join(GAME_BIN, "TFOC.exe")
    if args.mode == "server":
        cmd = [exe, "server", args.map, "-nosound", "-unattended", "-silent"]
    elif args.mode == "nullrhi":
        cmd = [exe, args.map, "-nullrhi", "-nosound", "-unattended", "-silent"]
    else:
        cmd = [exe, args.map, "-windowed", "-resx=640", "-resy=360", "-nosound", "-unattended", "-silent"]

    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 7 if args.mode == "smallwin" else 0  # SW_SHOWMINNOACTIVE / SW_HIDE

    print(f"[LAUNCH] mode={args.mode} cmd={' '.join(cmd)}")
    t0 = time.time()
    p = subprocess.Popen(cmd, cwd=GAME_BIN, startupinfo=si)
    m = Mem(p.pid)
    res = {"map": args.map, "mode": args.mode, "pid": p.pid, "cmd": cmd}

    try:
        ge = lp = pc = wi = pawn = 0
        spawned_at = None
        for sec in range(args.wait_spawn):
            time.sleep(1.0)
            if args.hide_win:
                for hw in m.find_hwnd_by_pid(p.pid):
                    ctypes.windll.user32.ShowWindow(hw, 0)  # SW_HIDE
            rc = p.poll()
            if rc is not None:
                res["exited_early"] = True
                res["exit_code"] = rc
                res["exit_after_s"] = round(time.time() - t0, 2)
                print(f"[EARLY EXIT] rc={rc} after {res['exit_after_s']}s")
                return
            m.refresh_gnames()
            ge = m.u32(0x019D1FDC)
            if ge:
                pl = m.u32(ge + 0x428)
                lp = m.u32(pl) if pl else 0
                pc = m.u32(lp + 0x2C) if lp else 0
                wi = m.u32(pc + 0x0A4) if pc else 0
                pawn = m.u32(pc + 0x1D0) if pc else 0
                if sec in (3, 8, 15, 25):
                    print(f"  t={sec}s ge={hex(ge)} lp={hex(lp)} pc={hex(pc)} wi={hex(wi)} pawn={hex(pawn)} gn={m._gnum}")
                if wi and (pawn or args.mode == "server"):
                    spawned_at = round(time.time() - t0, 2)
                    break

        res["spawned_at_s"] = spawned_at
        res["GEngine"] = hex(ge)
        res["PC"] = hex(pc)
        res["PC_name"] = m.oname(pc)
        res["Pawn"] = hex(pawn)
        res["Pawn_name"] = m.oname(pawn)
        res["WorldInfo"] = hex(wi)
        res["WorldInfo_name"] = m.oname(wi)

        if not wi:
            # Even without PC/Pawn (e.g. dedicated server), check GObjects for WorldInfo/GameInfo/NetDriver!
            objs = m.all_objects()
            res["GObjects_count"] = len(objs)
            found = {}
            for o in objs:
                if not o:
                    continue
                nm = m.oname(o)
                if nm in ("TnWorldInfo", "WorldInfo", "TDwNetDriver", "TcpNetDriver", "TnTeamDeathmatchGame", "TnEscalationGame", "TnGameInfo") or nm.startswith("TnGame"):
                    vt = m.u32(o)
                    if vt != 0x01723070:
                        found.setdefault(nm, []).append({"addr": hex(o), "vt": hex(vt)})
            res["server_scan"] = found
            print("[NO PC/WI] GObjects=", len(objs), "found=", list(found.keys()))
            return

        print(f"[SPAWNED] t={spawned_at}s PC={res['PC_name']} Pawn={res['Pawn_name']} WI={res['WorldInfo_name']}. Settling {args.settle}s...")
        time.sleep(args.settle)
        if p.poll() is not None:
            res["exited_during_settle"] = p.returncode
            return

        # Re-read PC/Pawn/WI in case of travel/respawn
        ge = m.u32(0x019D1FDC)
        pl = m.u32(ge + 0x428) if ge else 0
        lp = m.u32(pl) if pl else 0
        pc = m.u32(lp + 0x2C) if lp else 0
        wi = m.u32(pc + 0x0A4) if pc else wi
        pawn = m.u32(pc + 0x1D0) if pc else pawn
        res["PC_name"] = m.oname(pc)
        res["Pawn_name"] = m.oname(pawn)
        res["WorldInfo_name"] = m.oname(wi)

        objs = m.all_objects()
        res["GObjects_count"] = len(objs)

        # Decode BoolProperty bitmasks directly from live UObjects!
        # High Moon BoolProperty vtable = 0x01724DC0
        # Dump BoolProperty offsets for our key fields
        target_bools = {
            "bRunTimeStep", "bTimeStepEnabled", "bSupportDoubleBufferedPhysics",
            "bDynamicNetSpeed", "bClampListenServerTickRate",
            "bUpdateKinematicBonesFromAnimation", "bUpdateJointsFromAnimation",
            "bSkipAllUpdateWhenPhysicsAsleep", "bNoSkeletonUpdate",
            "bNotUpdatingKinematicDueToDistance", "bForceUpdateAttachmentsInTick",
            "bForceMeshObjectUpdates", "bPauseAnims", "bUpdateSkelWhenNotRendered",
            "bUseSingleBodyPhysics", "bEnableFullAnimWeightBodies",
            "bHasPhysicsAssetInstance", "bSkelCompFixed",
        }
        bool_masks = {}
        skel_comps = []
        net_drivers = []
        game_infos = []
        pawns = []
        for o in objs:
            if not o or (o & 3):
                continue
            vt = m.u32(o)
            nm = m.oname(o)
            if vt == 0x01724DC0 and nm in target_bools:
                raw = m.rd(o, 0x58)
                if raw:
                    # Standard UE3 UProperty offset is +0x3C? check by dumping words
                    words = [hex(struct.unpack_from("<I", raw, off)[0]) for off in range(0x28, 0x54, 4)]
                    bool_masks[nm] = {"addr": hex(o), "words_28_50": words}
            if vt == 0x01723070:
                continue  # Class/default template? Keep CDOs separately
            if nm == "SkeletalMeshComponent" or (vt == 0x0172DEA0):
                skel_comps.append(o)
            elif nm in ("TDwNetDriver", "TcpNetDriver", "Default__TDwNetDriver", "Default__TcpNetDriver"):
                net_drivers.append((nm, o, vt))
            elif nm in ("Default__GameInfo", "GameInfo", "TnEscalationGame", "TnTeamDeathmatchGame", "TnGameInfo", "TnGameInfoMultiplayer", "TnSurvivalGame", "TnVersusGame", "TnFreeForAllGame", "TnHeadHunterGame", "TnCampaignGame", "TnCampaignGameSolo") or (nm.startswith("Tn") and nm.endswith("Game")):
                game_infos.append((nm, o, vt))
            elif nm in ("TnPlayerPawn", "TnAIPawn", "TnPawn") or (nm.startswith("Tn") and "Pawn" in nm and "Default__" not in nm and "Info" not in nm and "Controller" not in nm and "Data" not in nm and "Settings" not in nm and "Cam" not in nm):
                if len(pawns) < 40:
                    pawns.append((nm, o, vt))

        # Sample bool flags decoding
        skel_1f4_bits = {
            "bNoSkeletonUpdate": 0x20,
            "bUseSingleBodyPhysics": 0x200,
            "bSkipAllUpdateWhenPhysicsAsleep": 0x400,
            "bUpdateSkelWhenNotRendered": 0x800,
            "bNotUpdatingKinematicDueToDistance": 0x2000,
            "bHasPhysicsAssetInstance": 0x40000,
            "bUpdateKinematicBonesFromAnimation": 0x80000,
            "bUpdateJointsFromAnimation": 0x100000,
            "bSkelCompFixed": 0x200000,
            "bForceUpdateAttachmentsInTick": 0x1000000,
            "bEnableFullAnimWeightBodies": 0x2000000,
        }
        skel_1f8_bits = {"bPauseAnims": 0x1, "bForceMeshObjectUpdates": 0x20}

        def decode_bits(val, tbl):
            return {k: bool(val & msk) for k, msk in tbl.items()}

        res["bool_masks_raw"] = bool_masks
        res["net_drivers"] = []
        for nm, o, vt in net_drivers:
            res["net_drivers"].append({
                "name": nm, "addr": hex(o), "vt": hex(vt),
                "ConnectionTimeout(+0x50)": round(m.f32(o + 0x50), 3),
                "InitialConnectTimeout(+0x54)": round(m.f32(o + 0x54), 3),
                "KeepAliveTime(+0x58)": round(m.f32(o + 0x58), 3),
                "RelevantTimeout(+0x5C)": round(m.f32(o + 0x5C), 3),
                "ServerTravelPause(+0x64)": round(m.f32(o + 0x64), 3),
                "MaxClientRate(+0x68)": m.i32(o + 0x68),
                "MaxInternetClientRate(+0x6C)": m.i32(o + 0x6C),
                "NetServerMaxTickRate(+0x70)": m.i32(o + 0x70),
                "bClampListenServerTickRate(+0x74)": hex(m.u32(o + 0x74)),
                "NetConnectionClassName(+0x120)": m.fstr(o + 0x120),
            })

        res["game_infos"] = []
        for nm, o, vt in game_infos:
            if vt in (0x0176EDF8, 0x0176F0E8):
                continue  # skip UIDataProvider UI entries
            res["game_infos"].append({
                "name": nm, "addr": hex(o), "vt": hex(vt),
                "MaxPlayers(+0x230)": m.i32(o + 0x230),
                "MaxTimeMargin(+0x2B0)": round(m.f32(o + 0x2B0), 4),
                "TimeMarginSlack(+0x2B4)": round(m.f32(o + 0x2B4), 4),
                "MinTimeMargin(+0x2B8)": round(m.f32(o + 0x2B8), 4),
                "AdjustedNetSpeed(+0x2FC)": m.i32(o + 0x2FC),
                "TotalNetBandwidth(+0x304)": m.i32(o + 0x304),
                "MinDynamicBandwidth(+0x308)": m.i32(o + 0x308),
                "MaxDynamicBandwidth(+0x30C)": m.i32(o + 0x30C),
            })
        # Also search for GameInfo instances with MaxTimeMargin==0, TimeMarginSlack~1.35, MinTimeMargin~-1.0, TotalNetBandwidth>=4000
        if wi:
            wi_game = m.u32(wi + 0x3E8)
            wi_game2 = m.u32(wi + 0x3EC)
            res["WI_game_probe"] = {
                "+0x3E8": hex(wi_game), "+0x3E8_name": m.oname(wi_game),
                "+0x3EC": hex(wi_game2), "+0x3EC_name": m.oname(wi_game2),
            }
            for cand in (wi_game, wi_game2):
                if cand and m.oname(cand):
                    res["game_infos"].append({
                        "name": "WI_Game:" + m.oname(cand), "addr": hex(cand), "vt": hex(m.u32(cand)),
                        "MaxPlayers(+0x230)": m.i32(cand + 0x230),
                        "MaxTimeMargin(+0x2B0)": round(m.f32(cand + 0x2B0), 4),
                        "TimeMarginSlack(+0x2B4)": round(m.f32(cand + 0x2B4), 4),
                        "MinTimeMargin(+0x2B8)": round(m.f32(cand + 0x2B8), 4),
                        "AdjustedNetSpeed(+0x2FC)": m.i32(cand + 0x2FC),
                        "TotalNetBandwidth(+0x304)": m.i32(cand + 0x304),
                        "MinDynamicBandwidth(+0x308)": m.i32(cand + 0x308),
                        "MaxDynamicBandwidth(+0x30C)": m.i32(cand + 0x30C),
                    })

        # WorldInfo snapshot
        if wi:
            pst = m.rd(wi + 0x50C, 16)
            res["WorldInfo_live"] = {
                "bFlags(+0x1E0)": hex(m.u32(wi + 0x1E0)),
                "TimeDilation(+0x37C)": round(m.f32(wi + 0x37C), 4),
                "TimeSeconds(+0x380)": round(m.f32(wi + 0x380), 4),
                "RealTimeSeconds(+0x384)": round(m.f32(wi + 0x384), 4),
                "DeltaSeconds(+0x38C)": round(m.f32(wi + 0x38C), 6),
                "NetMode(+0x3E4)": m.u8(wi + 0x3E4),
                "DefaultGravityZ(+0x418)": round(m.f32(wi + 0x418), 2),
                "RBPhysicsGravityScaling(+0x420)": round(m.f32(wi + 0x420), 3),
                "MoveRepSize(+0x438)": round(m.f32(wi + 0x438), 3),
                "TimeStepSeconds(+0x458)": round(m.f32(wi + 0x458), 6),
                "CameraTimeStepSeconds(+0x45C)": round(m.f32(wi + 0x45C), 6),
                "MaxPhysicsDeltaTime(+0x508)": round(m.f32(wi + 0x508), 6),
                "PhysicsSceneTiming(+0x50C)_hex": pst.hex() if pst else "",
                "PhysicsSceneTiming_f32": [round(x, 5) for x in struct.unpack("<4f", pst)] if pst else [],
                "Game_ptr(+0x3F0_search)": None,
            }

        # PlayerController snapshot
        if pc:
            pcf = m.u32(pc + 0x360)
            res["PC_live"] = {
                "bFlags(+0x360)": hex(pcf),
                "bDynamicNetSpeed_ON": bool(pcf & 0x1000),
                "MaxResponseTime(+0x36C)": round(m.f32(pc + 0x36C), 4),
                "TimeMargin(+0x3E0)": round(m.f32(pc + 0x3E0), 4),
                "MaxTimeMargin(+0x3E8)": round(m.f32(pc + 0x3E8), 4),
                "MaxAutonomousMoveDeltaTime(+0x400)": round(m.f32(pc + 0x400), 6),
                "MaxAutonomousMoveIterations(+0x404)": m.i32(pc + 0x404),
                "ProgressTimeOut(+0x458)": round(m.f32(pc + 0x458), 3),
            }

        # Find live SkeletalMeshComponents with valid SkeletalMesh (+0x208)
        active_skels = []
        for s in skel_comps:
            if m.oname(s).startswith("Default__"):
                continue
            sm = m.u32(s + 0x208)
            pai = m.u32(s + 0x258)
            if sm:
                owner = m.u32(s + 0x48)  # check ActorComponent.Owner
                pa = m.u32(s + 0x254)
                bodies_num = m.i32(pai + 0x34) if pai else 0
                havok_rag = m.u32(pai + 0x70) if pai else 0
                pworld = m.u32(pai + 0x98) if pai else 0
                body0_info = None
                if pai and bodies_num > 0:
                    bd = m.u32(pai + 0x30)
                    b0 = m.u32(bd) if bd else 0
                    if b0:
                        body0_info = {
                            "addr": hex(b0),
                            "name": m.oname(b0),
                            "HavokRB(+0x50)": hex(m.u32(b0 + 0x50)),
                            "HavokShape(+0x54)": hex(m.u32(b0 + 0x54)),
                            "PhysicsWorldHandle(+0x48)": hex(m.u32(b0 + 0x48)),
                            "bFlags(+0x68)": hex(m.u32(b0 + 0x68)),
                            "Vel(+0x30)": [round(x, 2) for x in m.vec3(b0 + 0x30)],
                        }
                active_skels.append({
                    "addr": hex(s), "name": m.oname(s),
                    "SkeletalMesh(+0x208)": m.oname(sm),
                    "PhysicsAsset(+0x254)": m.oname(pa),
                    "PhysicsAssetInstance(+0x258)": hex(pai),
                    "PAI_BodiesNum": bodies_num,
                    "PAI_m_havokRagdoll(+0x70)": hex(havok_rag),
                    "PAI_PhysicsWorldHandle(+0x98)": hex(pworld),
                    "body0": body0_info,
                    "flags_1F4": hex(m.u32(s + 0x1F4)),
                    "flags_1F4_decoded": decode_bits(m.u32(s + 0x1F4), skel_1f4_bits),
                    "flags_1F8": hex(m.u32(s + 0x1F8)),
                    "flags_1F8_decoded": decode_bits(m.u32(s + 0x1F8), skel_1f8_bits),
                    "flags_2AC": hex(m.u32(s + 0x2AC)),
                    "PhysicsWeight(+0x25C)": round(m.f32(s + 0x25C), 4),
                    "GlobalAnimRateScale(+0x260)": round(m.f32(s + 0x260), 4),
                    "MinDistFactorForKinematicUpdate(+0x334)": round(m.f32(s + 0x334), 4),
                    "FramesPhysicsAsleep(+0x33C)": m.i32(s + 0x33C),
                    "TickTag(+0x32C)": m.i32(s + 0x32C),
                    "DeltaTimeSum(+0x3D0)": round(m.f32(s + 0x3D0), 6),
                    "PredictedLODLevel(+0x320)": m.i32(s + 0x320),
                    "AnimTickArray_num(+0x21C)": m.i32(s + 0x21C),
                    "AnimAlwaysTickArray_num(+0x228)": m.i32(s + 0x228),
                    "SkelControlTickArray_num(+0x24C)": m.i32(s + 0x24C),
                    "_raw_obj": s,
                })

        # Prioritize character/ticking/PAI skeletons instead of weapon templates!
        active_skels.sort(
            key=lambda w: (
                1 if w["PAI_BodiesNum"] > 0 else 0,
                1 if w["TickTag(+0x32C)"] > 0 else 0,
                1 if w["AnimTickArray_num(+0x21C)"] > 0 else 0,
                w["SkelControlTickArray_num(+0x24C)"],
                w["PAI_BodiesNum"],
            ),
            reverse=True,
        )
        res["active_skel_count"] = len(active_skels)
        res["pai_skel_count"] = sum(1 for w in active_skels if w["PAI_BodiesNum"] > 0)
        res["ticking_skel_count"] = sum(1 for w in active_skels if w["TickTag(+0x32C)"] > 0)
        # Filter pawns to actual Actor/Pawn instances (skip Services/Actions)
        real_pawns = []
        for n, a, _ in pawns:
            if any(x in n for x in ("Service", "Action", "Animator")):
                continue
            nuf = m.f32(a + 0x94)
            loc = m.vec3(a + 0xE4)
            if abs(nuf - 100.0) < 0.01 or any(abs(v) > 1.0 for v in loc):
                real_pawns.append({"name": n, "addr": hex(a), "loc": [round(x, 1) for x in loc], "vel": [round(x, 1) for x in m.vec3(a + 0xFC)], "phys": m.u8(a + 0x6C), "role": m.u8(a + 0x6E), "nuf": round(nuf, 1), "minRB": round(m.f32(a + 0x18C), 3)})
        res["active_pawns_found"] = real_pawns[:15]

        # Sample up to 10 prioritized skeletons + WorldInfo frame timing + PhysicsSceneTiming
        watched = active_skels[:10]
        t_start = time.perf_counter()
        last_ts = -1.0
        frame_dts = []
        pst_samples = []
        skel_changes = {w["addr"]: {"mesh": w["SkeletalMesh(+0x208)"], "pai_bodies": w["PAI_BodiesNum"], "tick_changes": 0, "last_tick": w["TickTag(+0x32C)"], "dts": [], "asleep": []} for w in watched}
        pawn_locs = []
        polls = 0
        while time.perf_counter() - t_start < args.sample_sec:
            if p.poll() is not None:
                res["exited_during_sample"] = p.returncode
                break
            polls += 1
            ts = m.f32(wi + 0x380)
            ds = m.f32(wi + 0x38C)
            if ts != last_ts:
                last_ts = ts
                frame_dts.append(ds)
                if len(pst_samples) < 15:
                    pb = m.rd(wi + 0x50C, 16)
                    if pb:
                        i0, f1, i2, f3 = struct.unpack("<ifif", pb)
                        pst_samples.append([round(ts, 4), i0, round(f1, 6), i2, round(f3, 6)])
                if pawn:
                    pawn_locs.append([round(ts, 4)] + [round(x, 2) for x in m.vec3(pawn + 0xE4)] + [m.u8(pawn + 0x6C)])
                for w in watched:
                    s = w["_raw_obj"]
                    tt = m.i32(s + 0x32C)
                    st = skel_changes[w["addr"]]
                    if tt != st["last_tick"]:
                        st["tick_changes"] += 1
                        st["last_tick"] = tt
                    st["dts"].append(m.f32(s + 0x3D0))
                    st["asleep"].append(m.i32(s + 0x33C))
            time.sleep(0.002)

        for w in active_skels:
            w.pop("_raw_obj", None)
        res["active_skels"] = active_skels[:10]
        res["pst_samples"] = pst_samples

        n_frames = len(frame_dts)
        valid_dts = sorted([d for d in frame_dts if d > 0.0])
        res["frame_stats"] = {
            "polls": polls,
            "sample_sec": round(time.perf_counter() - t_start, 3),
            "unique_TimeSeconds_frames": n_frames,
            "measured_fps": round(n_frames / max(0.001, time.perf_counter() - t_start), 2),
            "dt_min_ms": round(valid_dts[0] * 1000, 3) if valid_dts else 0,
            "dt_median_ms": round(valid_dts[len(valid_dts) // 2] * 1000, 3) if valid_dts else 0,
            "dt_p99_ms": round(valid_dts[int(len(valid_dts) * 0.99)] * 1000, 3) if valid_dts else 0,
            "dt_max_ms": round(valid_dts[-1] * 1000, 3) if valid_dts else 0,
        }
        skel_summary = {}
        for k, v in skel_changes.items():
            nz = [x for x in v["dts"] if x > 0]
            skel_summary[k] = {
                "mesh": v["mesh"],
                "pai_bodies": v["pai_bodies"],
                "tick_changes": v["tick_changes"],
                "frames_observed": n_frames,
                "tick_ratio": round(v["tick_changes"] / max(1, n_frames), 3),
                "DeltaTimeSum_nonzero_count": len(nz),
                "DeltaTimeSum_max": round(max(nz), 6) if nz else 0.0,
                "asleep_max": max(v["asleep"]) if v["asleep"] else 0,
            }
        res["skel_tick_summary"] = skel_summary
        res["pawn_loc_samples_head"] = pawn_locs[:5]
        res["pawn_loc_samples_tail"] = pawn_locs[-5:]

        # Check GEngine runtime caps
        if ge:
            res["GEngine_caps"] = {
                "MaxFPSInt(+0x590)": m.i32(ge + 0x590),
                "MaxSmoothedFrameRate(+0x664)": m.f32(ge + 0x664),
                "MinSmoothedFrameRate(+0x668)": m.f32(ge + 0x668),
                "NetClientTicksPerSecond(+0x510)": m.f32(ge + 0x510),
            }

        print(json.dumps({
            "map": res["map"], "mode": res["mode"],
            "PC_name": res["PC_name"], "Pawn_name": res["Pawn_name"],
            "frame_stats": res["frame_stats"],
            "WorldInfo_live": res.get("WorldInfo_live"),
            "active_skel_count": res["active_skel_count"],
            "skel_tick_summary": res["skel_tick_summary"],
            "net_drivers_count": len(res["net_drivers"]),
            "game_infos_count": len(res["game_infos"]),
        }, indent=2))
    finally:
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump(res, f, indent=2)
        m.close()
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
        if patched_ini != orig_ini:
            with open(ini_path, "wb") as f:
                f.write(orig_ini)
        print(f"[SAVED] {args.out}")


if __name__ == "__main__":
    main()
