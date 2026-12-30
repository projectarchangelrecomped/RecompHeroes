#pragma once

#include <webgpu/webgpu_cpp.h>

#include <cstdint>

// FXAA / SMAA over the finished 3D picture, before the HUD and texts are drawn on it (common.cpp splits the
// frame's last EFB pass after its last 3D draw). Render worker only, but for set_mode / mode.
namespace aurora::gfx::post_aa {

enum class Mode : uint8_t { Off, Fxaa, Smaa };

void set_mode(int mode) noexcept;  // any thread; from the next frame
Mode mode() noexcept;

struct Target {
  wgpu::Texture color;  // single-sampled: the EFB, or what its MSAA resolved to
  wgpu::Extent3D size;
  uint32_t msaaSamples;  // of the pass apply() draws in
};

// Every frame, with what the option said when it was recorded. On: its shaders start to be made, in the background, long
// before the first 3D picture (0.2 s). Off: everything leaves video memory.
void follow(Mode option, uint32_t msaaSamples);
// Between the two passes: copies the picture and finds its edges. False (shaders not made yet, no GPU memory): nothing to apply.
bool prepare(const wgpu::CommandEncoder& cmd, Mode mode, const Target& target);
// First draw of the second pass: the smoothed picture over the EFB (color only: alpha and depth stay).
void apply(const wgpu::RenderPassEncoder& pass, Mode mode, const Target& target);
void shutdown();

} // namespace aurora::gfx::post_aa
