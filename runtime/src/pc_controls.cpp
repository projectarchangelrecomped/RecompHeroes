// Controles: the 2004 PC release's keys and mouse (aurora pad/pc_controls.cpp) and the mouse's camera.
// Notas: docs/notas_codigo.md#pc_controls
#include <dolphin/pad.h>

#include <algorithm>
#include <cstdlib>

#include "ppc_recomp_shared.h"
#include "runtime.h"

namespace sh {

void PcControlsBefore() {
    struct Applied {
        bool keys;
        int mouse, sensitivity;
        bool invert;
        bool operator==(const Applied&) const = default;
    };
    static Applied applied{false, PAD_PC_MOUSE_OFF, 100, false};
    const Applied now{g_settings.pc_keys, g_settings.mouse, g_settings.mouse_sensitivity, g_settings.invert_camera_x};
    if (now == applied)
        return;
    applied = now;
    PADSetPcControls(now.keys, now.mouse, float(now.sensitivity) / 100.0f, now.invert);
    RequestButtonIcons();  // the prompts name these keys and buttons
    Log("controles de PC: teclas %d, raton %d, sensibilidad %d %%", now.keys, now.mouse, now.sensitivity);
}

}  // namespace sh

// periConvertPadData(pad, PADStatus): one port's pad for the game. The follow camera (SARATOGA, 801348D0) turns
// by its analog R minus L, 5 units of 65536 per step each frame, so the mouse goes in there: the game's own
// camera, with its collisions and its rules for when the player may turn it. PADRead presses R or L meanwhile.
// R takes the camera around to the right, which turns the view left: the mouse to the right is L.
PPC_EXTERN_FUNC(sub_80015170_orig);
void wrap_periConvertPadData(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kPadStatus = 0x8029C1D4u, kPadStatusSize = 12u;
    constexpr uint32_t kAnalogR = 0x10u, kAnalogL = 0x12u;
    constexpr int kTurnPerStep = 5;
    const uint32_t pad = uint32_t(ctx.r[3]), status = uint32_t(ctx.r[4]);
    sub_80015170_orig(ctx, base);
    if (sh::g_settings.mouse != PAD_PC_MOUSE_CAMERA || status != kPadStatus + uint32_t(sh::KeyboardPort()) * kPadStatusSize)
        return;
    static int s_rest = 0;  // what does not make a whole step
    const int turn = PADTakePcCameraTurn() + s_rest;
    const int steps = turn / kTurnPerStep;
    s_rest = turn % kTurnPerStep;
    if (steps == 0)
        return;
    const uint32_t analog = pad + (steps > 0 ? kAnalogL : kAnalogR);
    sh::Write16(analog, uint16_t(std::min(int(sh::Read16(analog)) + std::abs(steps), 0xFFFF)));
}
