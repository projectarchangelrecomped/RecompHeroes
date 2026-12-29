#pragma once

#include <aurora/aurora.h>
#include <aurora/math.hpp>

#include "wgpu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

struct SDL_Window;

namespace aurora::webgpu {
struct GraphicsConfig {
  wgpu::SurfaceConfiguration surfaceConfiguration;
  wgpu::TextureFormat depthFormat;
  uint32_t msaaSamples;
  uint16_t textureAnisotropy;
};
struct TextureWithSampler {
  wgpu::Texture texture;
  wgpu::TextureView view;
  wgpu::Extent3D size;
  wgpu::TextureFormat format;
  wgpu::Sampler sampler;
};
struct Viewport {
  float left;
  float top;
  float width;
  float height;
  float znear;
  float zfar;

  // Depth as WebGPU takes it: [0, 1], NaN as 0.
  static float unit_depth(float z) { return std::isnan(z) ? 0.f : std::clamp(z, 0.f, 1.f); }
  // GX far plane nearer than the near one (sz < 0). No WebGPU viewport has it (minDepth > maxDepth is a
  // validation error): it is drawn with the range swapped and each draw's depth mirrored in its projection
  // (shader_info.cpp), which gives the inverted range's own depth values.
  bool depth_inverted() const { return unit_depth(znear) > unit_depth(zfar); }

  bool operator==(const Viewport& rhs) const {
    return left == rhs.left && top == rhs.top && width == rhs.width && height == rhs.height && znear == rhs.znear &&
           zfar == rhs.zfar;
  }
  bool operator!=(const Viewport& rhs) const { return !(*this == rhs); }
};

extern wgpu::Device g_device;
extern wgpu::Queue g_queue;
extern wgpu::Surface g_surface;
extern wgpu::BackendType g_backendType;
extern GraphicsConfig g_graphicsConfig;
extern TextureWithSampler g_frameBuffer;
extern TextureWithSampler g_frameBufferResolved;
extern TextureWithSampler g_depthBuffer;
extern wgpu::RenderPipeline g_CopyPipeline;
extern wgpu::RenderPipeline g_CopyPremultipliedAlphaPipeline;
extern wgpu::BindGroup g_CopyBindGroup;
extern wgpu::Instance g_instance;
extern wgpu::AdapterInfo g_adapterInfo;
extern uint32_t g_maxTextureSize;  // side of a 2D texture
// Largest device-local heap (0: unknown) and whether it is the computer's own memory (integrated GPU).
extern uint64_t g_deviceMemoryBytes;
extern bool g_deviceMemoryShared;
extern bool g_hasCoreFeatures;
extern bool g_bcTexturesSupported;
extern bool g_astcTexturesSupported;
extern bool g_textureComponentSwizzleSupported;

bool initialize(AuroraBackend backend, bool allowCpu);
void shutdown();
void release_surface() noexcept;
bool refresh_surface();
void surface_lost() noexcept;
// The device is gone (driver restarted, GPU reset) or draws nothing but errors: nothing made with it can
// be used again and no frame begins until aurora::restore_device has made another. Any thread.
bool device_lost() noexcept;
uint32_t device_generation() noexcept;  // which device this is: each one made has the next number
void lose_device(std::string_view why) noexcept;
// The device works but the picture does not come out: it is made again, unless it is too soon after the last time (false).
// `stuck`: a thread waits for it without end, so it is given up at once.
bool remake_device(std::string_view why, bool stuck = false) noexcept;
uint32_t begin_restore() noexcept;  // number of the try, from 1; 0: not yet
void end_restore(bool made) noexcept;
uint32_t error_count() noexcept;           // errors the device has reported so far
void note_frame(bool refused) noexcept;    // after each submit, on its thread
void resize_swapchain(uint32_t width, uint32_t height, uint32_t nativeWidth, uint32_t nativeHeight, bool force = false);
TextureWithSampler create_render_texture(uint32_t width, uint32_t height, bool multisampled);
const TextureWithSampler& present_source() noexcept;
wgpu::BindGroup create_copy_bind_group(const TextureWithSampler& source);
void set_resampler(AuroraSampler sampler) noexcept;
AuroraSampler get_resampler() noexcept;
Viewport calculate_present_viewport(uint32_t surface_width, uint32_t surface_height, uint32_t content_width,
                                    uint32_t content_height) noexcept;
const TextureWithSampler& resample_present_source(const wgpu::CommandEncoder& encoder, const Viewport& viewport);
void draw_clear(const wgpu::RenderPassEncoder& pass, bool clearColor, bool clearAlpha, bool clearDepth,
                const Vec4<float>& clearColorValue, float clearDepthValue);

size_t load_from_cache(void const* key, size_t keySize, void* value, size_t valueSize, void* userdata);
void store_to_cache(void const* key, size_t keySize, void const* value, size_t valueSize, void* userdata);
void cache_prune();
void cache_shutdown();

} // namespace aurora::webgpu
