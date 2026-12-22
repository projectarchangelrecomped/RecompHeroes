// Otros > Arreglos: the reflection of coloured metal (Metal Overlord's blue armour).
// Notas: docs/notas_codigo.md#metal_shine
#include <algorithm>
#include <bit>
#include <cstdint>

#include "ppc_recomp_shared.h"
#include "runtime.h"

namespace sh {
namespace {
constexpr uint32_t kGXSetChanAmbColor = 0x801F4DB0u, kGXSetChanMatColor = 0x801F4EA0u, kGXSetNumChans = 0x801F4F90u,
                   kGXSetChanCtrl = 0x801F4FCCu, kGXSetTevOrder = 0x801F6BA4u;
constexpr uint32_t kColor1A1 = 5u;                                            // GXChannelID
constexpr uint32_t kSrcReg = 0u, kSrcVtx = 1u;                                // GXColorSrc
constexpr uint32_t kReflectionStage = 1u;                                     // TEV stage, coordinate and map
constexpr uint32_t kMesh_Material = 0x8u;                                     // RxGameCube instance data
constexpr uint32_t kMaterial_Color = 0x4u, kMaterial_Ambient = 0xCu;          // RpMaterial
constexpr uint32_t kLight_Flags = 0x8u, kLight_Ambient = 0xCu, kLight_Mask = 0x20u, kLight_Count = 0x24u;
constexpr uint32_t kPrelit = 0x8u, kModulated = 0x40u;                        // RpGeometry flags
constexpr uint32_t kRgb = 0xFFFFFF00u, kWhite = 0xFFFFFFFFu;

bool g_draw_pending = false;  // the reflection being drawn takes its light from the second channel

uint32_t Channel(float light) { return uint32_t(std::clamp(light * 255.0f, 0.0f, 255.0f)); }

template <class... Args>
void Gx(PPCContext& ctx, uint32_t fn, Args... args) {
    uint32_t reg = 3u;
    ((ctx.r[reg++] = uint32_t(args)), ...);
    CallGuest(ctx, fn);
}

// The second channel: the same light as the first on a white material.
void SetLightChannel(PPCContext& ctx, uint32_t material, uint32_t lighting) {
    const PPCContext saved = ctx;
    ctx.r[1] -= 0x20u;
    const uint32_t color = ctx.r[1] + 0x10u;
    Write32(ctx.r[1], saved.r[1]);

    const float surface = std::bit_cast<float>(Read32(material + kMaterial_Ambient));
    uint32_t ambient = 0xFFu;
    for (uint32_t i = 0u; i < 3u; ++i)
        ambient |= Channel(surface * std::bit_cast<float>(Read32(lighting + kLight_Ambient + i * 4u))) << (24u - i * 8u);
    Write32(color, ambient);
    Gx(ctx, kGXSetChanAmbColor, kColor1A1, color);
    Write32(color, kWhite);
    Gx(ctx, kGXSetChanMatColor, kColor1A1, color);
    const bool prelit = (Read32(lighting + kLight_Flags) & kPrelit) != 0u;
    constexpr uint32_t kClamp = 2u, kSpot = 1u;
    Gx(ctx, kGXSetChanCtrl, kColor1A1, 1u, prelit ? kSrcVtx : kSrcReg, kSrcReg, Read32(lighting + kLight_Mask), kClamp,
       kSpot);
    ctx = saved;
}
}  // namespace
}  // namespace sh

// fn_80140E04(mesh, display list, frame, lighting): RenderWare's mesh with an environment map.
PPC_EXTERN_FUNC(sub_80140E04_orig);
void wrap_fn_80140E04(PPCContext& ctx, uint8_t* base) {
    using namespace sh;
    const uint32_t material = Read32(ctx.r[3] + kMesh_Material), lighting = ctx.r[6];
    const bool coloured = (Read32(lighting + kLight_Flags) & kModulated) != 0u &&
                          (Read32(material + kMaterial_Color) & kRgb) != kRgb;
    if (!g_settings.metal_shine || !coloured || int32_t(Read32(lighting + kLight_Count)) <= 0)
        return sub_80140E04_orig(ctx, base);
    SetLightChannel(ctx, material, lighting);
    g_draw_pending = true;
    sub_80140E04_orig(ctx, base);
    g_draw_pending = false;
    const PPCContext saved = ctx;
    Gx(ctx, kGXSetNumChans, 1u);  // the other meshes of the model count on it
    ctx = saved;
}

// Right before its draw, with the stages set.
void hook_GXCallDisplayList(PPCContext& ctx, uint8_t*) {
    using namespace sh;
    if (!g_draw_pending)
        return;
    g_draw_pending = false;
    const PPCContext saved = ctx;
    Gx(ctx, kGXSetNumChans, 2u);
    Gx(ctx, kGXSetTevOrder, kReflectionStage, kReflectionStage, kReflectionStage, kColor1A1);
    ctx = saved;
}
