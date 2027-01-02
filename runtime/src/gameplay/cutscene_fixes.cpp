// Cutscene visual fixes (Otros > Arreglos, off by default = original GameCube behavior).
// - nitpick_cutscene_subtitles: MESSAGE::DisplayMessage draws Rt2d text quads at camera-space Z = 3.0.
//   In-stage HUD disables ZTESTENABLE before drawing, but EventScript::Exec leaves it on, so close
//   geometry like Eggman's Eggmobile windshield in Team Dark's Egg Hawk intro occludes subtitles.
//   Save/disable/restore rwRENDERSTATEZTESTENABLE (6) and rwRENDERSTATEZWRITEENABLE (8) around it.
// - nitpick_cutscene_camera: Action_Play updates CameraManager before TObject::Exec. When
//   EventManager::Exec switches scenes, sub_80133090 installs the new TMB camera without evaluating
//   it for the current frame, leaving *(0x8042C208) stale for 1 frame (e.g. post-Robot Carnival cuts).
//   Immediately evaluate the new camera at frame 0.0f without advancing its timer.
#include <bit>
#include <cstdint>

#include "ppc_recomp_shared.h"
#include "runtime.h"

PPC_EXTERN_FUNC(sub_800CE5F0_orig);
PPC_EXTERN_FUNC(sub_80133090_orig);

namespace {
constexpr uint32_t kRwZTestEnable = 6u;
constexpr uint32_t kRwZWriteEnable = 8u;

constexpr uint32_t kEventManagerPtr = 0x8042C6E4u;
constexpr uint32_t kCameraManagerPtr = 0x8042C1F8u;
constexpr uint32_t kCameraIndex = 0x8042C1FCu;
constexpr uint32_t kCameraOutputPtr = 0x8042C208u;
constexpr uint32_t kCameraAnimTable = 0x803EB3F8u;  // 0x803F0000 - 0x4C08
constexpr uint32_t kTmbCameraWork = 0x802C218Cu;
}  // namespace

void wrap_DisplayMessage__7MESSAGEFPcff21Rt2dJustificationTypeff(PPCContext& ctx, uint8_t* base) {
    if (!sh::g_settings.nitpick_cutscene_subtitles) {
        sub_800CE5F0_orig(ctx, base);
        return;
    }

    ctx.r[1] -= 0x20u;
    const uint32_t save_ztest = ctx.r[1] + 8u;
    const uint32_t save_zwrite = ctx.r[1] + 0xCu;

    PPCContext s = ctx;
    s.r[3] = kRwZTestEnable;
    s.r[4] = save_ztest;
    sub_80194294(s, base);  // RwRenderStateGet
    s.r[3] = kRwZWriteEnable;
    s.r[4] = save_zwrite;
    sub_80194294(s, base);  // RwRenderStateGet

    const uint32_t prev_ztest = sh::Read32(save_ztest);
    const uint32_t prev_zwrite = sh::Read32(save_zwrite);

    if (prev_ztest != 0u) {
        s.r[3] = kRwZTestEnable;
        s.r[4] = 0u;
        sub_80194234(s, base);  // RwRenderStateSet
    }
    if (prev_zwrite != 0u) {
        s.r[3] = kRwZWriteEnable;
        s.r[4] = 0u;
        sub_80194234(s, base);  // RwRenderStateSet
    }

    sub_800CE5F0_orig(ctx, base);

    PPCContext r = ctx;
    if (prev_ztest != 0u) {
        r.r[3] = kRwZTestEnable;
        r.r[4] = prev_ztest;
        sub_80194234(r, base);  // RwRenderStateSet
    }
    if (prev_zwrite != 0u) {
        r.r[3] = kRwZWriteEnable;
        r.r[4] = prev_zwrite;
        sub_80194234(r, base);  // RwRenderStateSet
    }

    ctx.r[1] += 0x20u;
}

void wrap_fn_80133090(PPCContext& ctx, uint8_t* base) {
    sub_80133090_orig(ctx, base);

    if (!sh::g_settings.nitpick_cutscene_camera || ctx.r[3] == 0u || !sh::StageLoaded())
        return;

    const uint32_t ev = sh::Read32(kEventManagerPtr);
    if (!sh::IsGuestRam(ev, 0x48u) || sh::Read32(ev + 0x34u) == 0u || int32_t(sh::Read32(ev + 0x28u)) < 0)
        return;

    const uint32_t cam_mgr = sh::Read32(kCameraManagerPtr);
    const uint32_t cam_idx = sh::Read32(kCameraIndex);
    const uint32_t cam_out = sh::Read32(kCameraOutputPtr);
    if (cam_idx >= 4u || !sh::IsGuestRam(cam_mgr, 0x40u) || !sh::IsGuestRam(cam_out, 0x40u))
        return;

    const uint32_t cam_anim = sh::Read32(kCameraAnimTable + cam_idx * 4u);
    if (!sh::IsGuestRam(cam_anim, 0x28u) || cam_anim < 0x80000014u)
        return;

    const uint32_t cam_slot = cam_anim - 0x14u;
    if (!sh::IsGuestRam(cam_slot, 0x114u))
        return;

    // sub_80132B7C adds speed (cam_anim + 0x10) to timer (cam_anim + 0x00) before sampling the TMB.
    // Pre-bias timer to -speed so frame 0.0f is evaluated immediately, then restore timer to 0.0f.
    const float speed = std::bit_cast<float>(sh::Read32(cam_anim + 0x10u));
    sh::Write32(cam_anim + 0x00u, std::bit_cast<uint32_t>(-speed));

    PPCContext sub = ctx;
    sub.r[3] = kTmbCameraWork;
    sub.r[4] = cam_slot;
    sub_80132B7C(sub, base);

    sub.r[3] = cam_mgr;
    sub_800516E4(sub, base);

    sub.r[3] = cam_mgr;
    sub_80051614(sub, base);

    sh::Write32(cam_anim + 0x00u, std::bit_cast<uint32_t>(0.0f));
}
