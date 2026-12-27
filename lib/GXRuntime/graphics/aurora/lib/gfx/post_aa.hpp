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

// Between the two passes: copies the picture and finds its edges. False (no GPU memory): nothing to apply.
bool prepare(const wgpu::CommandEncoder& cmd, Mode mode, const Target& target);
// First draw of the second pass: the smoothed picture over the EFB (color only: alpha and depth stay).
void apply(const wgpu::RenderPassEncoder& pass, Mode mode, const Target& target);
void release();  // turned off: its textures leave video memory
void shutdown();

} // namespace aurora::gfx::post_aa
