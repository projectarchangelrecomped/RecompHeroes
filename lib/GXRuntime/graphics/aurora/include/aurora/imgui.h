#ifndef AURORA_IMGUI_H
#define AURORA_IMGUI_H

#include <imgui.h>

#ifdef __cplusplus
#include <cstdint>

extern "C" {
#else
#include "stdint.h"
#include "stdbool.h"
#endif

ImTextureID aurora_imgui_add_texture(uint32_t width, uint32_t height, const void* rgba8);
// The same without copying the pixels, which stay where they are for good.
ImTextureID aurora_imgui_add_lasting_texture(uint32_t width, uint32_t height, const void* rgba8);
// The same from white's alpha, a byte a texel.
ImTextureID aurora_imgui_add_lasting_alpha_texture(uint32_t width, uint32_t height, const uint8_t* alpha);
// New pixels for a texture from aurora_imgui_add_texture (same size only; false otherwise).
bool aurora_imgui_update_texture(ImTextureID id, uint32_t width, uint32_t height, const void* rgba8);

#ifdef __cplusplus
}
#endif

#endif
