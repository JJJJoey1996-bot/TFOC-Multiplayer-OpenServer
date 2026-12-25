// SPDX-License-Identifier: GPL-3.0-or-later
// Native camera engine for Transformers: Fall of Cybertron (PC, 32-bit High Moon UE3).
//
// Reverse-engineered camera architecture (verified on TFOC.exe SHA1 8EEA8490...):
//   - Gamepad mode routes XboxTypeS_RightX/Y through HmPlayerInput.DeadZone (0.25),
//     TnOrbitRotationCameraBehavior (50/25 deg/s, 2x HighSens, RampTime 0.40s, SpeedTransition 0.50s),
//     HmOrbitTargetStickinessCameraBehavior (crosshair magnet friction), and
//     HmOrbitSmootherCameraBehavior (orbit smoothing).
//   - Mouse mode sets bUsingGamepad=0 (UPlayerInput::UpdateAxisValue @ 0x00CD7DC0), runs raw
//     aMouseX/aMouseY (+0xE4/+0xE8), and sets DisableTargetStickinessUnderMouseControl=true.
//   - GNames FNameEntry* pointers are 1-byte packed (mod4 != 0 is valid — rejecting unaligned entries
//     silently dropped TnOrbitRotationCameraBehavior and HmOrbitSmootherCameraBehavior!).
//   - The authoritative camera rotation lives in HmCamera->CameraState (+0x3EC, offsets +0x40/+0x60),
//     HmCamera->CurrentStrategyResult (+0x3FC, offsets +0x414/+0x434),
//     HmOrbitSmootherCameraBehavior.SmoothedOrbitRotation (+0x30),
//     HmOrbitTargetStickinessCameraBehavior.PreviousOrbitRotation (+0x2C),
//     HmPlayerInput.CurrentControlRotation (+0x174), and PlayerController.Rotation (+0x0F0).
//   - Updating all of them together (plus zeroing SmoothTime and disabling TargetStickiness) delivers
//     crisp, zero-lag, 1:1 raw mouse-like gyro + StickCamera control while keeping Xbox prompts intact.

#include "tfoc.hpp"

#include "engine.hpp"
#include "fov.hpp"
#include "log.hpp"
#include "mem.hpp"
#include "pitch_stop.hpp"
#include "settings.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>
#include <vector>

namespace gyro4all::tfoc {
namespace {

constexpr double kUnitsPerDegree = 65536.0 / 360.0;

// Verified on TFOC.exe (SHA1 8EEA849008624D203578A089240A71C6A903D322, PE ImageBase 0x00400000)
constexpr uintptr_t kGNamesPtr           = 0x019B1D20;  // TArray<FNameEntry*>, 1-byte packed, text at +0x08
constexpr uintptr_t kGEnginePtr          = 0x019D1FDC;
constexpr uint32_t  kOffObjNamePacked    = 0x004;       // FName.Index = (*(uint32_t*)(obj + 4)) >> 14
constexpr uint32_t  kOffGamePlayers      = 0x428;       // TArray<ULocalPlayer*>
constexpr uint32_t  kOffPlayerActor      = 0x02C;       // Player.Actor (PlayerController*)
constexpr uint32_t  kOffActorWorldInfo   = 0x0A4;       // Actor.WorldInfo
constexpr uint32_t  kOffActorRotation    = 0x0F0;       // Actor.Rotation (FRotator: int32 Pitch, Yaw, Roll)
constexpr uint32_t  kOffCtrlPawn         = 0x1D0;       // Controller.Pawn
constexpr uint32_t  kOffPlayerCamera     = 0x348;       // PlayerController.PlayerCamera (TnCamera*)
constexpr uint32_t  kOffPCDefaultFOV     = 0x390;       // PlayerController.DefaultFOV (float)
constexpr uint32_t  kOffPlayerInput      = 0x4A4;       // PlayerController.PlayerInput (TnPlayerInput*)
constexpr uint32_t  kOffPICtrlRot        = 0x174;       // HmPlayerInput.CurrentControlRotation (FRotator)
constexpr uint32_t  kOffCamDefaultFOV    = 0x1D8;       // Camera.DefaultFOV (float)
constexpr uint32_t  kOffCamCacheFOV      = 0x338;       // Camera.CameraCache.POV.FOV (float)
constexpr uint32_t  kOffCamActiveStrat   = 0x3DC;       // HmCamera.ActiveCameraStrategy (HmCameraStrategy*)
constexpr uint32_t  kOffCamState         = 0x3EC;       // HmCamera.CameraState (TnCameraState*)
constexpr uint32_t  kOffCamCurResRot1    = 0x414;       // HmCamera.CurrentStrategyResult (+0x3FC) + 0x18
constexpr uint32_t  kOffCamCurResRot2    = 0x434;       // HmCamera.CurrentStrategyResult (+0x3FC) + 0x38
constexpr uint32_t  kOffCSRot1           = 0x040;       // HmCameraState.CameraStrategyResult (+0x28) + 0x18
constexpr uint32_t  kOffCSRot2           = 0x060;       // HmCameraState.CameraStrategyResult (+0x28) + 0x38
constexpr uint32_t  kOffStratBehaviors   = 0x194;       // HmCameraStrategy.Behaviors (TArray<HmCameraBehavior*>)
constexpr uint32_t  kOffWorldPauser      = 0x394;       // WorldInfo.Pauser
constexpr uint32_t  kOffWorldPlayersOnly = 0x1E0;
constexpr uint32_t  kMaskPlayersOnly     = 0x80;

// HmCameraBehavior base
constexpr uint32_t  kOffBehFlags         = 0x028;       // bit 0 = Enabled, bit 1 = DebugDisabled

// HmOrbitActorCameraBehavior (and subclass TnOrbitActorCameraBehavior)
constexpr uint32_t  kOffOrbitSmoothTime  = 0x070;       // float
constexpr uint32_t  kOffOrbitRot         = 0x07C;       // FRotator OrbitRotation
constexpr uint32_t  kOffTargetOrbitRot   = 0x088;       // FRotator TargetOrbitRotation

// HmOrbitSmootherCameraBehavior
constexpr uint32_t  kOffSmootherTime     = 0x02C;       // float SmoothTime
constexpr uint32_t  kOffSmootherRot      = 0x030;       // FRotator SmoothedOrbitRotation

// HmOrbitTargetStickinessCameraBehavior
constexpr uint32_t  kOffStickinessPrevRot = 0x02C;      // FRotator PreviousOrbitRotation

// TnFirstPersonRotationCameraBehavior
constexpr uint32_t  kOffFPOffsetRot      = 0x044;       // FRotator CurrentOffsetFromForward

// TnOrbitFollowCameraBehavior (vehicle mode auto-recenters yaw behind vehicle, undoing gyro yaw!)
constexpr uint32_t  kOffFollowRate       = 0x030;       // float FollowRate
constexpr uint32_t  kOffFollowMinLerp    = 0x038;       // float MinLerpRate
constexpr uint32_t  kOffFollowRecenter   = 0x03C;       // Bool Recentering (mask 0x1)

// TnDrivingOrbitRotationCameraBehavior (inherits TnOrbitRotationCameraBehavior)
constexpr uint32_t  kOffDrvMatchRotSpeed = 0x09C;       // float MatchRotationSpeed
constexpr uint32_t  kOffDrvLeadYawAct    = 0x0A8;       // float LeadingYawOffsetOnActivation
constexpr uint32_t  kOffDrvCarForm       = 0x0B4;       // Object* CarForm
constexpr uint32_t  kOffCarInputState    = 0x180;       // TnCarForm.TnCarInputState*
constexpr uint32_t  kOffCarInputBoosting = 0x04C;       // TnCarInputState._Boosting (bool/u32)
constexpr uint32_t  kOffDrvFullLeadYaw   = 0x0B8;       // float _FullLeadingYawOffset
constexpr uint32_t  kOffDrvCurLeadTime   = 0x0BC;       // float _CurrentLeadingYawOffsetTime
constexpr uint32_t  kOffDrvNeedsYawUpd   = 0x0C0;       // Bool _NeedsYawOffsetUpdate (mask 0x1)

bool has_tfoc_layout(const std::wstring& exe_path) {
    size_t sl = exe_path.find_last_of(L"\\/");
    std::wstring name = (sl == std::wstring::npos) ? exe_path : exe_path.substr(sl + 1);
    if (_wcsicmp(name.c_str(), L"TFOC.exe") != 0) return false;
    std::wstring dir = (sl == std::wstring::npos) ? L"." : exe_path.substr(0, sl);
    std::wstring cooked = dir + L"\\..\\TransGame\\CookedPC\\TransGame.xxx";
    return GetFileAttributesW(cooked.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool valid_ptr(uintptr_t p) {
    return p >= 0x10000 && p < 0xFFF00000u && (p & 3) == 0;
}

// High Moon UE3 packs FNameEntry structs with 1-byte alignment (mod4 can be 0, 1, 2, or 3).
bool valid_byte_ptr(uintptr_t p) {
    return p >= 0x10000 && p < 0xFFF00000u;
}

std::string gname_at(uint32_t idx) {
    const uintptr_t data = mem::rdp(kGNamesPtr);
    int32_t num = 0;
    if (!valid_ptr(data) || !mem::rd(kGNamesPtr + 4, num) || num <= 0 || idx >= uint32_t(num)) return {};
    uintptr_t entry = 0;
    if (!mem::rd(data + uintptr_t(idx) * 4, entry) || !valid_byte_ptr(entry)) return {};
    char buf[96] = {};
    if (!mem::guarded_copy(buf, entry + 8, sizeof(buf) - 1)) {
        // Fallback near page boundary: read byte by byte until NUL.
        for (size_t k = 0; k < sizeof(buf) - 1; ++k) {
            if (!mem::rd(entry + 8 + k, buf[k]) || buf[k] == '\0') break;
        }
    }
    return std::string(buf, strnlen(buf, sizeof(buf) - 1));
}

std::string obj_name(uintptr_t obj) {
    if (!valid_ptr(obj)) return {};
    uint32_t packed = 0;
    if (!mem::rd(obj + kOffObjNamePacked, packed)) return {};
    return gname_at(packed >> 14);
}

// Keep pitch signed (-32768..32767) so negative angles never turn into +65xxx and trigger clamping snaps.
void add_rot(uintptr_t addr, int32_t dp, int32_t dy) {
    int32_t r[3] = {};
    if (!valid_ptr(addr) || !mem::rd(addr, r)) return;
    r[0] = int32_t(int16_t((r[0] + dp) & 0xFFFF));
    r[1] += dy;
    mem::guarded_store(addr, r, sizeof(int32_t) * 2);
}

int32_t read_yaw(uintptr_t addr) {
    int32_t r[3] = {};
    return (valid_ptr(addr) && mem::rd(addr, r)) ? r[1] : 0;
}

class TfocEngine final : public Engine {
public:
    const char* name() const override { return "TFOC"; }

    bool detect(const std::wstring& exe_path) const override {
        return has_tfoc_layout(exe_path);
    }

    void configure() override {
        const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        base_ok_ = (base == 0x00400000);
        if (!base_ok_) {
            log("tfoc: unexpected image base 0x%llx (expected 0x400000); falling back to stick", (unsigned long long)base);
        } else {
            log("tfoc: native High Moon UE3 camera-state + behavior hook ready (base 0x400000, byte-aligned GNames)");
        }
        load_zoom_reference();
        load_stance_scales();
    }

    void settings_changed() override { load_zoom_reference(); load_stance_scales(); }

    void load_stance_scales() {
        auto read_clamped = [](const wchar_t* key, const wchar_t* def, double lo, double hi) {
            double v = std::atof(settings::profile_string(L"TFOC", key, def).c_str());
            if (!(v > 0.0)) v = std::atof(std::string(def, def + wcslen(def)).c_str());
            return std::clamp(v, lo, hi);
        };
        auto read_g4a = [](const wchar_t* key, double def, double lo, double hi) {
            std::string s = settings::get_string(key);
            if (s.empty()) return def;
            double v = std::atof(s.c_str());
            if (!(v > 0.0)) return def;
            return std::clamp(v, lo, hi);
        };
        gyro_veh_scale_ = read_g4a(L"GyroVehicleScale", 1.0, 0.1, 5.0);
        gyro_veh_boost_scale_ = read_g4a(L"GyroVehicleBoostScale", 1.0, 0.1, 5.0);
        stick_veh_scale_ = read_g4a(L"StickVehicleScale", 1.0, 0.1, 5.0);
        stick_veh_boost_scale_ = read_g4a(L"StickVehicleBoostScale", 1.0, 0.1, 5.0);
        (void)read_clamped;
        log("tfoc: stance scales gyro(veh=%.2f boost=%.2f) stick(veh=%.2f boost=%.2f) [steering capped to native 1.0]",
            gyro_veh_scale_, gyro_veh_boost_scale_, stick_veh_scale_, stick_veh_boost_scale_);
    }

    bool in_vehicle() const override { return in_vehicle_; }
    bool vehicle_boosting() const override { return vehicle_boosting_; }
    double gyro_vehicle_scale() const override {
        return in_vehicle_ ? (vehicle_boosting_ ? gyro_veh_boost_scale_ : gyro_veh_scale_) : 1.0;
    }
    double stick_vehicle_scale() const override {
        return in_vehicle_ ? (vehicle_boosting_ ? stick_veh_boost_scale_ : stick_veh_scale_) : 1.0;
    }

    void load_zoom_reference() {
        double fov = std::atof(settings::profile_string(L"TFOC", L"ZoomReferenceFOV", L"0").c_str());
        if (!fov::is_valid(fov)) fov = fov::reference_setting();
        if (fov != zoom_reference_fov_) {
            log("tfoc: zoom reference FOV %.1f deg (0 = auto unzoomed FOV)", fov);
        }
        zoom_reference_fov_ = fov;
    }

    std::vector<ViewInfo> views() const override {
        return {{1, "Default", 0, true}};
    }

    EngineFrame read_frame() override {
        EngineFrame f;
        if (!base_ok_) {
            f.no_camera = true;
            f.in_game = true;
            f.view_id = 1;
            f.target = "tfoc: image base mismatch (stick fallback)";
            return f;
        }
        const uintptr_t ge = mem::rdp(kGEnginePtr);
        if (!valid_ptr(ge)) return f;

        const uintptr_t players = mem::rdp(ge + kOffGamePlayers);
        int32_t count = 0;
        if (!valid_ptr(players) || !mem::rd(ge + kOffGamePlayers + 4, count) || count <= 0 || count > 8) return f;

        const uintptr_t lp = mem::rdp(players);
        if (!valid_ptr(lp)) return f;

        const uintptr_t pc = mem::rdp(lp + kOffPlayerActor);
        if (pc != pc_) {
            pc_ = pc;
            strat_ = 0;
            last_beh_num_ = -1;
            cam_state_ = 0;
            orbit_b_ = rot_b_ = smoother_b_ = stickiness_b_ = fp_b_ = follow_b_ = driving_b_ = 0;
            acc_pitch_ = 0.0;
            acc_yaw_ = 0.0;
            base_hip_fov_ = 0.0f;
            logged_fov_ = false;
            verify_pending_ = false;
            verify_logged_ = false;
            pitch_stop_.reset();
            log("tfoc: player controller 0x%llx", (unsigned long long)pc);
        }
        if (!valid_ptr(pc)) return f;

        const uintptr_t world = mem::rdp(pc + kOffActorWorldInfo);
        uintptr_t pauser = 0;
        bool players_only = false;
        if (valid_ptr(world)) {
            pauser = mem::rdp(world + kOffWorldPauser);
            uint32_t flags = 0;
            if (mem::rd(world + kOffWorldPlayersOnly, flags)) players_only = (flags & kMaskPlayersOnly) != 0;
        }
        const uintptr_t pawn = mem::rdp(pc + kOffCtrlPawn);
        if (pawn != pawn_) {
            pawn_ = pawn;
            strat_ = 0;  // re-inspect active camera strategy on pawn change
            last_beh_num_ = -1;
            verify_logged_ = false;
            log("tfoc: pawn 0x%llx", (unsigned long long)pawn);
        }

        const uintptr_t cam = mem::rdp(pc + kOffPlayerCamera);
        cam_ = valid_ptr(cam) ? cam : 0;
        cam_state_ = cam_ ? mem::rdp(cam_ + kOffCamState) : 0;
        if (!valid_ptr(cam_state_)) cam_state_ = 0;
        pi_ = mem::rdp(pc + kOffPlayerInput);
        if (!valid_ptr(pi_)) pi_ = 0;

        refresh_camera_behaviors();

        // Keep driving yaw auto-follow neutralized while driving strategy is active so vehicle yaw never snaps back.
        if (valid_ptr(follow_b_)) {
            uint32_t rec = 0;
            if (mem::rd(follow_b_ + kOffFollowRecenter, rec) && (rec & 1u)) {
                const uint32_t zero = rec & ~1u;
                mem::guarded_store(follow_b_ + kOffFollowRecenter, &zero, sizeof(zero));
            }
        }
        if (valid_ptr(driving_b_)) {
            uint32_t ny = 0;
            if (mem::rd(driving_b_ + kOffDrvNeedsYawUpd, ny) && (ny & 1u)) {
                const uint32_t zero = ny & ~1u;
                mem::guarded_store(driving_b_ + kOffDrvNeedsYawUpd, &zero, sizeof(zero));
            }
            // Keep DrivingOrbit.CarForm (+0xB4) INTACT so vehicle steering and camera crosshair stay coupled
            // (nulling CarForm decoupled crosshair from car heading so gyro stopped steering the car!).
            // Note: DO NOT zero LeadingYawOffsetTime (+0xAC) because 0x008C0870 divides by it.
        }
        const uintptr_t car_form = valid_ptr(driving_b_) ? mem::rdp(driving_b_ + kOffDrvCarForm) : 0;
        const bool driving_coupled = valid_ptr(driving_b_) && valid_ptr(car_form);
        in_vehicle_ = driving_coupled;
        vehicle_boosting_ = false;
        if (driving_coupled) {
            const uintptr_t car_in = mem::rdp(car_form + kOffCarInputState);
            uint32_t bf = 0;
            if (valid_ptr(car_in) && mem::rd(car_in + kOffCarInputBoosting, bf)) {
                vehicle_boosting_ = (bf & 1u) != 0;
            }
        }
        if (!driving_coupled) steer_dps_ = 0.0;

        // One-shot per strategy: verify which rotation fields TFOC kept on the frame after apply().
        if (verify_pending_) {
            verify_pending_ = false;
            verify_logged_ = true;
            log("tfoc: write check (dy=%d): pc=%d->%d cs40=%d->%d cs60=%d->%d c414=%d->%d c434=%d->%d sm=%d->%d pi=%d->%d",
                v_dy_,
                v_pc_, read_yaw(pc_ + kOffActorRotation),
                v_cs40_, cam_state_ ? read_yaw(cam_state_ + kOffCSRot1) : 0,
                v_cs60_, cam_state_ ? read_yaw(cam_state_ + kOffCSRot2) : 0,
                v_c414_, cam_ ? read_yaw(cam_ + kOffCamCurResRot1) : 0,
                v_c434_, cam_ ? read_yaw(cam_ + kOffCamCurResRot2) : 0,
                v_sm_, smoother_b_ ? read_yaw(smoother_b_ + kOffSmootherRot) : 0,
                v_pi_, pi_ ? read_yaw(pi_ + kOffPICtrlRot) : 0);
        }

        f.in_game = true;
        f.paused = (pauser != 0) || players_only;
        f.view_id = valid_ptr(pawn) ? 1 : 0;
        f.stick_yaw = f.view_id != 0 && driving_coupled;
        f.target = f.stick_yaw        ? "TFOC driving (coupled)"
                 : valid_ptr(cam_state_) ? "TFOC cam state"
                 : valid_ptr(smoother_b_) ? "TFOC orbit smoother"
                 : valid_ptr(orbit_b_)    ? "TFOC orbit cam"
                 : valid_ptr(fp_b_)       ? "TFOC fp cam"
                 : valid_ptr(pawn)        ? "TFOC pawn"
                                          : "no pawn (menu)";

        if (f.view_id) {
            ZoomFov zoom;
            if (zoom_fov(pc, cam_, zoom.current_vertical, zoom.reference_vertical)) f.zoom_fov = zoom;
        }
        return f;
    }

    void limit_turn(double& pitch, double& /*yaw*/) override {
        double p = 0.0, y = 0.0;
        uintptr_t c = 0;
        if (!view_angles(p, y, c)) return;
        pitch_stop_.trim(p, pitch);
    }

    bool apply(double pitch, double yaw) override {
        if (!base_ok_ || !valid_ptr(pc_)) return false;
        // In coupled driving mode, yaw is steered through the car's native RX input (steer_yaw()), never by fighting
        // TnDrivingOrbitRotationCameraBehavior's locked OrbitRotation.Yaw.
        if (valid_ptr(driving_b_) && valid_ptr(mem::rdp(driving_b_ + kOffDrvCarForm))) {
            yaw = 0.0;
            acc_yaw_ = 0.0;
        }
        acc_pitch_ += pitch * kUnitsPerDegree;
        acc_yaw_ += yaw * kUnitsPerDegree;
        const int32_t dp = int32_t(acc_pitch_);
        const int32_t dy = int32_t(acc_yaw_);
        acc_pitch_ -= dp;
        acc_yaw_ -= dy;
        if (!dp && !dy) return true;

        if (!verify_logged_ && !verify_pending_ && std::abs(dy) >= 20 && valid_ptr(pawn_)) {
            v_dy_ = dy;
            v_pc_ = read_yaw(pc_ + kOffActorRotation);
            v_cs40_ = cam_state_ ? read_yaw(cam_state_ + kOffCSRot1) : 0;
            v_cs60_ = cam_state_ ? read_yaw(cam_state_ + kOffCSRot2) : 0;
            v_c414_ = cam_ ? read_yaw(cam_ + kOffCamCurResRot1) : 0;
            v_c434_ = cam_ ? read_yaw(cam_ + kOffCamCurResRot2) : 0;
            v_sm_ = smoother_b_ ? read_yaw(smoother_b_ + kOffSmootherRot) : 0;
            v_pi_ = pi_ ? read_yaw(pi_ + kOffPICtrlRot) : 0;
            verify_pending_ = true;
        }

        // Update authoritative camera state + all orbit behaviors in lockstep for instant 1:1 response.
        if (valid_ptr(cam_state_)) {
            add_rot(cam_state_ + kOffCSRot1, dp, dy);
            add_rot(cam_state_ + kOffCSRot2, dp, dy);
        }
        if (valid_ptr(cam_)) {
            add_rot(cam_ + kOffCamCurResRot1, dp, dy);
            add_rot(cam_ + kOffCamCurResRot2, dp, dy);
        }
        if (valid_ptr(orbit_b_)) {
            add_rot(orbit_b_ + kOffOrbitRot, dp, dy);
            add_rot(orbit_b_ + kOffTargetOrbitRot, dp, dy);
        }
        if (valid_ptr(smoother_b_)) {
            add_rot(smoother_b_ + kOffSmootherRot, dp, dy);
        }
        if (valid_ptr(stickiness_b_)) {
            add_rot(stickiness_b_ + kOffStickinessPrevRot, dp, dy);
        }
        if (valid_ptr(fp_b_)) {
            add_rot(fp_b_ + kOffFPOffsetRot, dp, dy);
        }
        if (valid_ptr(pi_)) {
            add_rot(pi_ + kOffPICtrlRot, dp, dy);
        }
        // Vehicle mode: TnDrivingOrbitRotationCameraBehavior tracks CarForm heading; keep CarForm yaw synced
        // only when driving behavior is active so yaw matches gyro without fighting steering? (Wait: test without
        // forcing CarForm mesh rotation first — keep cs40/cs60/pc/pi/sm free via disabled OrbitFollow + MatchRotSpeed!)
        add_rot(pc_ + kOffActorRotation, dp, dy);
        return true;
    }

    float steer_yaw(double yaw_deg, double dt_s) override {
        // Maps gyro yaw angular speed directly to right-stick X for coupled vehicle steering (CarForm kept intact).
        // Deadzone lift (0.28) clears TFOC's HmPlayerInput.DeadZone (0.25) / car steering threshold with zero 9-frame
        // fallback delay, while fast wrist turns reach full steering lock (1.0) at 65 deg/s.
        // FAIRNESS CAP: output is strictly clamped to [-1.0, +1.0], matching the game's original maximum steering rate.
        const double gscale = gyro_vehicle_scale();
        const double raw_dps = (dt_s > 0.002 && dt_s < 0.1) ? ((yaw_deg * gscale) / dt_s) : 0.0;
        if (std::abs(raw_dps) < 0.5) {
            steer_dps_ *= 0.35;
            if (std::abs(steer_dps_) < 1.0) steer_dps_ = 0.0;
        } else {
            steer_dps_ += (raw_dps - steer_dps_) * 0.50;
        }
        constexpr double kStartDps = 2.5;
        constexpr double kFullDps  = 65.0;
        constexpr double kDzLift   = 0.28;
        constexpr double kInvCurve = 0.65;
        const double ad = std::abs(steer_dps_);
        if (ad < kStartDps) return 0.0f;
        const double u = std::clamp((ad - kStartDps) / (kFullDps - kStartDps), 0.0, 1.0);
        const double mag = kDzLift + (1.0 - kDzLift) * std::pow(u, kInvCurve);
        return float(std::copysign(mag, steer_dps_));
    }

    bool view_angles(double& pitch, double& yaw, uintptr_t& camera) override {
        if (!base_ok_ || !valid_ptr(pc_)) return false;
        uintptr_t src = 0;
        if (valid_ptr(cam_state_)) {
            src = cam_state_ + kOffCSRot1;
            camera = cam_state_;
        } else if (valid_ptr(smoother_b_)) {
            src = smoother_b_ + kOffSmootherRot;
            camera = smoother_b_;
        } else if (valid_ptr(orbit_b_)) {
            src = orbit_b_ + kOffOrbitRot;
            camera = orbit_b_;
        } else if (valid_ptr(fp_b_)) {
            src = fp_b_ + kOffFPOffsetRot;
            camera = fp_b_;
        } else {
            src = pc_ + kOffActorRotation;
            camera = pc_;
        }
        int32_t r[3] = {};
        if (!mem::rd(src, r)) return false;
        pitch = int16_t(r[0] & 0xFFFF) / kUnitsPerDegree;
        yaw = r[1] / kUnitsPerDegree;
        return true;
    }

    bool sees_menus() const override { return base_ok_; }

    std::string status_scene() const override {
        if (!base_ok_) return "tfoc: image base mismatch";
        if (!valid_ptr(pc_)) return "tfoc: no player controller";
        int32_t pr[3] = {}, cr[3] = {};
        mem::rd(pc_ + kOffActorRotation, pr);
        if (valid_ptr(cam_state_)) {
            mem::rd(cam_state_ + kOffCSRot1, cr);
            return std::format("tfoc: cs p={:.1f} y={:.1f} | pc p={:.1f} y={:.1f} | rot={} sm={} stk={}",
                               int16_t(cr[0] & 0xFFFF) / kUnitsPerDegree, cr[1] / kUnitsPerDegree,
                               int16_t(pr[0] & 0xFFFF) / kUnitsPerDegree, pr[1] / kUnitsPerDegree,
                               valid_ptr(rot_b_) ? 1 : 0,
                               valid_ptr(smoother_b_) ? 1 : 0,
                               valid_ptr(stickiness_b_) ? 1 : 0);
        }
        return std::format("tfoc: {} rot p={:.1f} y={:.1f} | strat=0x{:x}",
                           valid_ptr(pawn_) ? "pawn" : "menu",
                           int16_t(pr[0] & 0xFFFF) / kUnitsPerDegree, pr[1] / kUnitsPerDegree,
                           (unsigned long long)strat_);
    }

private:
    void refresh_camera_behaviors() {
        const uintptr_t strat = cam_ ? mem::rdp(cam_ + kOffCamActiveStrat) : 0;
        int32_t num = 0;
        uintptr_t data = 0;
        if (valid_ptr(strat)) {
            data = mem::rdp(strat + kOffStratBehaviors);
            if (!mem::rd(strat + kOffStratBehaviors + 4, num)) num = 0;
        }
        if (strat == strat_ && num == last_beh_num_) return;
        strat_ = strat;
        last_beh_num_ = num;
        orbit_b_ = 0;
        rot_b_ = 0;
        smoother_b_ = 0;
        stickiness_b_ = 0;
        fp_b_ = 0;
        follow_b_ = 0;
        driving_b_ = 0;
        steer_dps_ = 0.0;
        verify_pending_ = false;
        verify_logged_ = false;
        pitch_stop_.reset();
        if (!valid_ptr(strat)) return;

        if (!valid_ptr(data) || num <= 0 || num > 64) {
            log("tfoc: strategy 0x%llx (%s) has no readable Behaviors (num=%d)",
                (unsigned long long)strat, obj_name(strat).c_str(), num);
            return;
        }
        std::string list;
        for (int32_t i = 0; i < num; ++i) {
            const uintptr_t b = mem::rdp(data + uintptr_t(i) * 4);
            if (!valid_ptr(b)) continue;
            const std::string nm = obj_name(b);
            if (!list.empty()) list += ", ";
            list += nm.empty() ? "?" : nm;
            if (!orbit_b_ && nm.find("OrbitActorCameraBehavior") != std::string::npos) {
                orbit_b_ = b;
                float ost = 0.0f;
                mem::rd(b + kOffOrbitSmoothTime, ost);
                if (ost > 0.001f) {
                    const float zero = 0.0f;
                    mem::guarded_store(b + kOffOrbitSmoothTime, &zero, sizeof(zero));
                    log("tfoc: bound OrbitActor %s @0x%llx (OrbitSmoothTime %.3f -> 0.000)", nm.c_str(), (unsigned long long)b, ost);
                } else {
                    log("tfoc: bound OrbitActor %s @0x%llx (OrbitSmoothTime=%.3f)", nm.c_str(), (unsigned long long)b, ost);
                }
            } else if (!rot_b_ && nm.find("OrbitRotationCameraBehavior") != std::string::npos) {
                rot_b_ = b;
                if (nm.find("DrivingOrbitRotationCameraBehavior") != std::string::npos) {
                    driving_b_ = b;
                    float mrs = 0.0f, lead = 0.0f, fl = 0.0f;
                    uint32_t ny = 0, cf = 0;
                    mem::rd(b + kOffDrvMatchRotSpeed, mrs);
                    mem::rd(b + kOffDrvLeadYawAct, lead);
                    mem::rd(b + kOffDrvFullLeadYaw, fl);
                    mem::rd(b + kOffDrvNeedsYawUpd, ny);
                    mem::rd(b + kOffDrvCarForm, cf);
                    const float zf = 0.0f;
                    const uint32_t zu = ny & ~1u;
                    mem::guarded_store(b + kOffDrvMatchRotSpeed, &zf, sizeof(zf));
                    mem::guarded_store(b + kOffDrvLeadYawAct, &zf, sizeof(zf));
                    mem::guarded_store(b + kOffDrvFullLeadYaw, &zf, sizeof(zf));
                    mem::guarded_store(b + kOffDrvCurLeadTime, &zf, sizeof(zf));
                    mem::guarded_store(b + kOffDrvNeedsYawUpd, &zu, sizeof(zu));
                    log("tfoc: bound DrivingOrbitRotation %s @0x%llx (MatchRotSpeed %.3f->0 Lead %.1f->0 FullLead %.1f->0 NeedsYaw %u->0 CarForm=0x%x kept coupled -> direct RX yaw + direct cam pitch)",
                        nm.c_str(), (unsigned long long)b, mrs, lead, fl, ny & 1u, cf);
                } else {
                    log("tfoc: bound OrbitRotation %s @0x%llx", nm.c_str(), (unsigned long long)b);
                }
            } else if (!follow_b_ && nm.find("OrbitFollowCameraBehavior") != std::string::npos) {
                follow_b_ = b;
                uint32_t fl = 0, rec = 0;
                float fr = 0.0f, ml = 0.0f;
                mem::rd(b + kOffBehFlags, fl);
                mem::rd(b + kOffFollowRate, fr);
                mem::rd(b + kOffFollowMinLerp, ml);
                mem::rd(b + kOffFollowRecenter, rec);
                const float zf = 0.0f;
                const uint32_t off_fl = fl & ~1u;
                const uint32_t off_rec = rec & ~1u;
                mem::guarded_store(b + kOffFollowRate, &zf, sizeof(zf));
                mem::guarded_store(b + kOffFollowMinLerp, &zf, sizeof(zf));
                mem::guarded_store(b + kOffFollowRecenter, &off_rec, sizeof(off_rec));
                mem::guarded_store(b + kOffBehFlags, &off_fl, sizeof(off_fl));
                log("tfoc: bound OrbitFollow %s @0x%llx (Enabled %u->0 FollowRate %.3f->0 MinLerp %.3f->0 Recenter %u->0)",
                    nm.c_str(), (unsigned long long)b, fl & 1u, fr, ml, rec & 1u);
            } else if (!smoother_b_ && nm.find("OrbitSmootherCameraBehavior") != std::string::npos) {
                smoother_b_ = b;
                float sst = 0.0f;
                mem::rd(b + kOffSmootherTime, sst);
                if (sst > 0.001f) {
                    const float zero = 0.0f;
                    mem::guarded_store(b + kOffSmootherTime, &zero, sizeof(zero));
                    log("tfoc: bound OrbitSmoother %s @0x%llx (SmoothTime %.3f -> 0.000)", nm.c_str(), (unsigned long long)b, sst);
                } else {
                    log("tfoc: bound OrbitSmoother %s @0x%llx (SmoothTime=%.3f)", nm.c_str(), (unsigned long long)b, sst);
                }
            } else if (!stickiness_b_ && nm.find("OrbitTargetStickinessCameraBehavior") != std::string::npos) {
                stickiness_b_ = b;
                uint32_t flags = 0;
                if (mem::rd(b + kOffBehFlags, flags) && (flags & 1u)) {
                    const uint32_t off = flags & ~1u;
                    mem::guarded_store(b + kOffBehFlags, &off, sizeof(off));
                    log("tfoc: bound TargetStickiness %s @0x%llx (Enabled 1 -> 0 for mouse-like aim)", nm.c_str(), (unsigned long long)b);
                } else {
                    log("tfoc: bound TargetStickiness %s @0x%llx (flags=0x%x)", nm.c_str(), (unsigned long long)b, flags);
                }
            } else if (!fp_b_ && nm.find("FirstPersonRotationCameraBehavior") != std::string::npos) {
                fp_b_ = b;
                log("tfoc: bound FirstPersonRot %s @0x%llx", nm.c_str(), (unsigned long long)b);
            } else if (nm.find("FlyingFollowCameraBehavior") != std::string::npos) {
                log("tfoc: observed FlyingFollow %s @0x%llx (additive vel mode)", nm.c_str(), (unsigned long long)b);
            }
        }
        log("tfoc: strategy 0x%llx (%s) cam_state=0x%llx behaviors[%d]: [%s]",
            (unsigned long long)strat, obj_name(strat).c_str(), (unsigned long long)cam_state_, num, list.c_str());
    }

    bool zoom_fov(uintptr_t pc, uintptr_t cam, double& current_vertical, double& reference_vertical) {
        if (!valid_ptr(cam)) return false;
        float current = 0.0f;
        if (!mem::rd(cam + kOffCamCacheFOV, current) || !fov::is_valid(current) || current < 5.0f) return false;
        if (!logged_fov_) {
            float pdef = 0.0f, cdef = 0.0f;
            mem::rd(pc + kOffPCDefaultFOV, pdef);
            mem::rd(cam + kOffCamDefaultFOV, cdef);
            log("tfoc: FOV diag: CameraCache=%.1f PC.Default=%.1f Cam.Default=%.1f", current, pdef, cdef);
            logged_fov_ = true;
        }
        float reference = float(zoom_reference_fov_);
        if (!fov::is_valid(reference)) {
            if (current > base_hip_fov_ && current <= 120.0f) base_hip_fov_ = current;
            reference = base_hip_fov_;
            if (!fov::is_valid(reference) || reference < 30.0f) return false;
        }
        const double aspect = fov::game_window_aspect();
        current_vertical = fov::vertical_from_horizontal(current, aspect);
        reference_vertical = fov::vertical_from_horizontal(reference, aspect);
        return fov::is_valid(current_vertical) && fov::is_valid(reference_vertical);
    }

    bool base_ok_ = false;
    bool logged_fov_ = false;
    bool verify_pending_ = false;
    bool verify_logged_ = false;
    double steer_dps_ = 0.0;
    bool in_vehicle_ = false;
    bool vehicle_boosting_ = false;
    double gyro_veh_scale_ = 1.0;
    double gyro_veh_boost_scale_ = 1.0;
    double stick_veh_scale_ = 1.0;
    double stick_veh_boost_scale_ = 1.0;
    int32_t v_dy_ = 0, v_pc_ = 0, v_cs40_ = 0, v_cs60_ = 0, v_c414_ = 0, v_c434_ = 0, v_sm_ = 0, v_pi_ = 0;
    float base_hip_fov_ = 0.0f;
    double zoom_reference_fov_ = 0.0;
    uintptr_t pc_ = 0;
    uintptr_t pawn_ = 0;
    uintptr_t cam_ = 0;
    uintptr_t cam_state_ = 0;
    uintptr_t pi_ = 0;
    uintptr_t strat_ = 0;
    int32_t last_beh_num_ = -1;
    uintptr_t orbit_b_ = 0;
    uintptr_t rot_b_ = 0;
    uintptr_t smoother_b_ = 0;
    uintptr_t stickiness_b_ = 0;
    uintptr_t fp_b_ = 0;
    uintptr_t follow_b_ = 0;
    uintptr_t driving_b_ = 0;
    double acc_pitch_ = 0.0;
    double acc_yaw_ = 0.0;
    PitchStop pitch_stop_{"tfoc"};
};

}  // namespace

Engine& engine() {
    static TfocEngine instance;
    return instance;
}

}  // namespace gyro4all::tfoc
