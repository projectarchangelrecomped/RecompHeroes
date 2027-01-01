#include "post_aa.hpp"

#include "../webgpu/gpu.hpp"
#include "../webgpu/gpu_prof.hpp"
#include "common.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aurora::gfx::post_aa {
static Module Log("aurora::gfx::post_aa");

using webgpu::g_device;
using webgpu::g_queue;
using namespace std::string_literals;

static std::atomic<uint8_t> g_mode{0};
void set_mode(int mode) noexcept { g_mode.store(static_cast<uint8_t>(std::clamp(mode, 0, 2)), std::memory_order_relaxed); }
Mode mode() noexcept { return static_cast<Mode>(g_mode.load(std::memory_order_relaxed)); }

// ---- shaders ----

static constexpr std::string_view kVertex = R"(
@vertex fn vs_main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
  return vec4f(f32(i32(i & 1u) * 4 - 1), f32(i32(i & 2u) * 2 - 1), 0.0, 1.0);
}
)";

// FXAA (Timothy Lottes' algorithm): contrast around the pixel, which side of it the edge is on, how far the edge
// runs both ways, and a sample moved across it that much.
static constexpr std::string_view kFxaa = R"(
@group(0) @binding(0) var linear_samp: sampler;
@group(0) @binding(1) var color_tex: texture_2d<f32>;

const kMinContrast = 0.0312;  // darker differences are not seen
const kContrast = 0.125;
const kSubpixel = 0.5;  // 1: also softens single pixels, blurs the textures
const kSteps = array<f32, 10>(1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 4.0, 8.0);

fn luma(c: vec3f) -> f32 { return dot(c, vec3f(0.299, 0.587, 0.114)); }
fn luma_at(uv: vec2f) -> f32 { return luma(textureSampleLevel(color_tex, linear_samp, uv, 0.0).rgb); }

@fragment fn fs_main(@builtin(position) pos: vec4f) -> @location(0) vec4f {
  let rt = 1.0 / vec2f(textureDimensions(color_tex));
  let uv = pos.xy * rt;
  let color = textureSampleLevel(color_tex, linear_samp, uv, 0.0).rgb;
  let m = luma(color);
  let n = luma_at(uv + vec2f(0.0, -rt.y));
  let s = luma_at(uv + vec2f(0.0, rt.y));
  let w = luma_at(uv + vec2f(-rt.x, 0.0));
  let e = luma_at(uv + vec2f(rt.x, 0.0));
  let high = max(m, max(max(n, s), max(w, e)));
  let range = high - min(m, min(min(n, s), min(w, e)));
  if (range < max(kMinContrast, high * kContrast)) {
    return vec4f(color, 1.0);
  }
  let nw = luma_at(uv - rt);
  let se = luma_at(uv + rt);
  let ne = luma_at(uv + vec2f(rt.x, -rt.y));
  let sw = luma_at(uv + vec2f(-rt.x, rt.y));
  let edge_h = abs(nw + sw - 2.0 * w) + 2.0 * abs(n + s - 2.0 * m) + abs(ne + se - 2.0 * e);
  let edge_v = abs(nw + ne - 2.0 * n) + 2.0 * abs(w + e - 2.0 * m) + abs(sw + se - 2.0 * s);
  let horizontal = edge_h >= edge_v;

  let before = select(w, n, horizontal);
  let after = select(e, s, horizontal);
  let to_before = abs(before - m) >= abs(after - m);
  let across = select(vec2f(rt.x, 0.0), vec2f(0.0, rt.y), horizontal) * select(1.0, -1.0, to_before);
  let along = select(vec2f(0.0, rt.y), vec2f(rt.x, 0.0), horizontal);
  let pair = 0.5 * (m + select(after, before, to_before));  // the two pixels the edge is between
  let gradient = 0.25 * abs(select(after, before, to_before) - m);

  let on_edge = uv + 0.5 * across;
  var a = 0.0;
  var b = 0.0;
  var luma_a = 0.0;
  var luma_b = 0.0;
  var done_a = false;
  var done_b = false;
  for (var i = 0; i < 10 && !(done_a && done_b); i++) {
    if (!done_a) {
      a += kSteps[i];
      luma_a = luma_at(on_edge - a * along) - pair;
      done_a = abs(luma_a) >= gradient;
    }
    if (!done_b) {
      b += kSteps[i];
      luma_b = luma_at(on_edge + b * along) - pair;
      done_b = abs(luma_b) >= gradient;
    }
  }
  // moved only if the nearest end goes the other way than this pixel
  let end = select(luma_b, luma_a, a < b);
  let shift = select(0.0, 0.5 - min(a, b) / (a + b), (m < pair) != (end < 0.0));

  let around = (2.0 * (n + s + w + e) + nw + ne + sw + se) / 12.0;
  let sub = smoothstep(0.0, 1.0, saturate(abs(around - m) / range));
  let sample_uv = uv + across * max(shift, sub * sub * kSubpixel);
  return vec4f(textureSampleLevel(color_tex, linear_samp, sample_uv, 0.0).rgb, 1.0);
}
)";

// SMAA 1x (Jimenez et al., "SMAA: Enhanced Subpixel Morphological Antialiasing"), in three draws: edges, how much each
// edge pixel takes from its neighbours (from the shape of the whole edge: straight, L, Z, U or diagonal), the mix.
static constexpr std::string_view kSmaaEdges = R"(
@group(0) @binding(0) var color_tex: texture_2d<f32>;

const kThreshold = 0.1;
const kLocalContrast = 2.0;  // an edge next to one twice as strong is not seen

@fragment fn fs_main(@builtin(position) pos: vec4f) -> @location(0) vec4f {
  let last = vec2i(textureDimensions(color_tex)) - 1;
  let p = vec2i(pos.xy);
  let c = textureLoad(color_tex, p, 0).rgb;
  let left = textureLoad(color_tex, max(p - vec2i(1, 0), vec2i(0)), 0).rgb;
  let top = textureLoad(color_tex, max(p - vec2i(0, 1), vec2i(0)), 0).rgb;
  let dl = abs(c - left);
  let dt = abs(c - top);
  let delta = vec2f(max(dl.r, max(dl.g, dl.b)), max(dt.r, max(dt.g, dt.b)));
  let edges = step(vec2f(kThreshold), delta);
  if (edges.x + edges.y == 0.0) {
    discard;
  }
  let dr = abs(c - textureLoad(color_tex, min(p + vec2i(1, 0), last), 0).rgb);
  let db = abs(c - textureLoad(color_tex, min(p + vec2i(0, 1), last), 0).rgb);
  let dl2 = abs(left - textureLoad(color_tex, max(p - vec2i(2, 0), vec2i(0)), 0).rgb);
  let dt2 = abs(top - textureLoad(color_tex, max(p - vec2i(0, 2), vec2i(0)), 0).rgb);
  let near = max(max(dr, db), max(dl2, dt2));
  let strongest = max(max(delta.x, delta.y), max(near.r, max(near.g, near.b)));
  return vec4f(edges * step(vec2f(strongest), kLocalContrast * delta), 0.0, 0.0);
}
)";

static constexpr std::string_view kSmaaWeights = R"(
@group(0) @binding(0) var linear_samp: sampler;
@group(0) @binding(1) var edges_tex: texture_2d<f32>;   // r: edge on the pixel's left side, g: on its top
@group(0) @binding(2) var area_tex: texture_2d<f32>;    // build_area_table
@group(0) @binding(3) var search_tex: texture_2d<f32>;  // build_search_table

const kSteps = 16.0;  // of two pixels
const kDiagSteps = 8.0;
const kAreaDist = 16.0;
const kAreaDistDiag = 20.0;
const kAreaSize = vec2f(160.0, 80.0);
const kCornerRounding = 0.25;

fn edges_at(uv: vec2f) -> vec2f { return textureSampleLevel(edges_tex, linear_samp, uv, 0.0).rg; }

// The last step of a search was a fetch between four pixels: how many of its two it can still move (0, 1 or 2).
fn last_step(e: vec2f, forward: bool) -> f32 {
  let i = vec2i(round(e * 32.0));
  return round(textureLoad(search_tex, i + vec2i(select(0, 33, forward), 0), 0).r * 2.0);
}

// Along a top edge (or a left one: `flip`) from `start`, up to its end or a crossing edge; position along the edge.
fn search(start: vec2f, dir: f32, rt: vec2f, flip: bool) -> f32 {
  let axis = select(vec2f(1.0, 0.0), vec2f(0.0, 1.0), flip);
  var uv = start;
  var e = vec2f(0.0, 1.0);
  for (var i = 0.0; i < kSteps && e.y > 0.8281 && e.x == 0.0; i += 1.0) {
    e = edges_at(uv);
    e = select(e, e.yx, flip);
    uv += 2.0 * dir * rt * axis;
  }
  return dot(uv, axis) - dir * dot(rt, axis) * (3.25 - last_step(e, dir > 0.0));
}

fn area(dist: vec2f, e1: f32, e2: f32) -> vec2f {
  let at = kAreaDist * round(4.0 * vec2f(e1, e2)) + dist + 0.5;
  return textureSampleLevel(area_tex, linear_samp, at / kAreaSize, 0.0).rg;
}
fn area_diag(dist: vec2f, e: vec2f) -> vec2f {
  let at = kAreaDistDiag * e + dist + 0.5;
  return textureSampleLevel(area_tex, linear_samp, at / kAreaSize + vec2f(0.5, 0.0), 0.0).rg;
}

struct Diag {
  steps: f32,
  ended: bool,  // false: the edge goes on past kDiagSteps
  e: vec2f,
}
fn decode_diag(e: vec2f) -> vec2f { return round(vec2f(e.x * abs(5.0 * e.x - 3.75), e.y)); }
fn search_diag(start: vec2f, dir: vec2f, rt: vec2f, between: bool) -> Diag {
  var uv = start + select(vec2f(0.0), vec2f(0.25 * rt.x, 0.0), between);
  var r = Diag(-1.0, false, vec2f(0.0));
  while (r.steps < kDiagSteps - 1.0 && !r.ended) {
    uv += dir * rt;
    r.steps += 1.0;
    r.e = edges_at(uv);
    if (between) {
      r.e = decode_diag(r.e);
    }
    r.ended = 0.5 * (r.e.x + r.e.y) <= 0.9;
  }
  return r;
}

fn diag_weights(uv: vec2f, e: vec2f, rt: vec2f) -> vec2f {
  var weights = vec2f(0.0);
  {
    var a = Diag(0.0, true, vec2f(0.0));
    if (e.x > 0.0) {
      a = search_diag(uv, vec2f(-1.0, 1.0), rt, false);
      a.steps += select(0.0, 1.0, a.e.y > 0.9);
    }
    let b = search_diag(uv, vec2f(1.0, -1.0), rt, false);
    if (a.steps + b.steps > 2.0) {
      let c1 = decode_diag(edges_at(uv + vec2f(-a.steps + 0.25 - 1.0, a.steps) * rt));
      let c2 = decode_diag(edges_at(uv + vec2f(b.steps + 1.0, -b.steps - 0.25) * rt));
      var cc = vec2f(2.0 * c1.y + c1.x, 2.0 * c2.y + c2.x);
      cc = select(vec2f(0.0), cc, vec2<bool>(a.ended, b.ended));
      weights += area_diag(vec2f(a.steps, b.steps), cc);
    }
  }
  {
    let a = search_diag(uv, vec2f(-1.0, -1.0), rt, true);
    var b = Diag(0.0, true, vec2f(0.0));
    if (edges_at(uv + vec2f(rt.x, 0.0)).x > 0.0) {
      b = search_diag(uv, vec2f(1.0, 1.0), rt, true);
      b.steps += select(0.0, 1.0, b.e.y > 0.9);
    }
    if (a.steps + b.steps > 2.0) {
      let at_a = uv - a.steps * rt;
      let at_b = uv + b.steps * rt;
      let c2 = edges_at(at_b + vec2f(rt.x, 0.0));
      var cc = vec2f(2.0 * edges_at(at_a - vec2f(rt.x, 0.0)).y + edges_at(at_a - vec2f(0.0, rt.y)).x,
                     2.0 * c2.y + c2.x);
      cc = select(vec2f(0.0), cc, vec2<bool>(a.ended, b.ended));
      weights += area_diag(vec2f(a.steps, b.steps), cc).yx;
    }
  }
  return weights;
}

// Sharp corners keep most of their shape: `beside` are the crossing edges one side of the two ends, `behind` the other.
fn keep_corners(d: vec2f, beside: vec2f, behind: vec2f) -> vec2f {
  let nearest = step(d.xy, d.yx);
  let rounding = (1.0 - kCornerRounding) * nearest / (nearest.x + nearest.y);
  return saturate(1.0 - vec2f(dot(rounding, beside), dot(rounding, behind)));
}

@fragment fn fs_main(@builtin(position) pos: vec4f) -> @location(0) vec4f {
  let size = vec2f(textureDimensions(edges_tex));
  let rt = 1.0 / size;
  let uv = pos.xy * rt;
  let e = textureLoad(edges_tex, vec2i(pos.xy), 0).rg;
  var weights = vec4f(0.0);
  var left_edge = e.x > 0.0;
  if (e.y > 0.0) {
    let diag = diag_weights(uv, e, rt);
    if (diag.x + diag.y > 0.0) {
      weights = vec4f(diag, 0.0, 0.0);
      left_edge = false;
    } else {
      let x1 = search(uv + vec2f(-0.25, -0.125) * rt, -1.0, rt, false);
      let x2 = search(uv + vec2f(1.25, -0.125) * rt, 1.0, rt, false);
      let d = abs(round(size.x * vec2f(x1, x2) - pos.xx));
      let y = uv.y - 0.25 * rt.y;
      let w = area(sqrt(d), edges_at(vec2f(x1, y)).x, edges_at(vec2f(x2 + rt.x, y)).x);
      weights = vec4f(w * keep_corners(d, vec2f(edges_at(vec2f(x1, uv.y + rt.y)).x, edges_at(vec2f(x2 + rt.x, uv.y + rt.y)).x),
                                       vec2f(edges_at(vec2f(x1, uv.y - 2.0 * rt.y)).x, edges_at(vec2f(x2 + rt.x, uv.y - 2.0 * rt.y)).x)),
                      0.0, 0.0);
    }
  }
  if (left_edge) {
    let y1 = search(uv + vec2f(-0.125, -0.25) * rt, -1.0, rt, true);
    let y2 = search(uv + vec2f(-0.125, 1.25) * rt, 1.0, rt, true);
    let d = abs(round(size.y * vec2f(y1, y2) - pos.yy));
    let x = uv.x - 0.25 * rt.x;
    let w = area(sqrt(d), edges_at(vec2f(x, y1)).y, edges_at(vec2f(x, y2 + rt.y)).y);
    let k = keep_corners(d, vec2f(edges_at(vec2f(uv.x + rt.x, y1)).y, edges_at(vec2f(uv.x + rt.x, y2 + rt.y)).y),
                         vec2f(edges_at(vec2f(uv.x - 2.0 * rt.x, y1)).y, edges_at(vec2f(uv.x - 2.0 * rt.x, y2 + rt.y)).y));
    weights = vec4f(weights.xy, w * k);
  }
  return weights;
}
)";

static constexpr std::string_view kSmaaBlend = R"(
@group(0) @binding(0) var linear_samp: sampler;
@group(0) @binding(1) var color_tex: texture_2d<f32>;
@group(0) @binding(2) var weights_tex: texture_2d<f32>;

@fragment fn fs_main(@builtin(position) pos: vec4f) -> @location(0) vec4f {
  let size = vec2i(textureDimensions(color_tex));
  let rt = 1.0 / vec2f(size);
  let uv = pos.xy * rt;
  let p = vec2i(pos.xy);
  let own = textureLoad(weights_tex, p, 0);
  let right = textureLoad(weights_tex, min(p + vec2i(1, 0), size - 1), 0).a;
  let below = textureLoad(weights_tex, min(p + vec2i(0, 1), size - 1), 0).g;
  if (right + below + own.r + own.b < 1e-5) {
    return vec4f(textureLoad(color_tex, p, 0).rgb, 1.0);
  }
  let sideways = max(right, own.b) > max(below, own.r);
  let w = select(vec2f(below, own.r), vec2f(right, own.b), sideways);
  let axis = select(vec2f(0.0, rt.y), vec2f(rt.x, 0.0), sideways);
  let c1 = textureSampleLevel(color_tex, linear_samp, uv + w.x * axis, 0.0).rgb;
  let c2 = textureSampleLevel(color_tex, linear_samp, uv - w.y * axis, 0.0).rgb;
  return vec4f((w.x * c1 + w.y * c2) / (w.x + w.y), 1.0);
}
)";

// ---- SMAA's two tables, computed here ----

using V2 = std::array<double, 2>;

// Area of pixel x..x+1 between the line p1 -> p2 and the edge (y = 0): above it, below it.
static V2 area_under(V2 p1, V2 p2, int x) {
  const double dx = p2[0] - p1[0], dy = p2[1] - p1[1];
  const double x1 = x, x2 = x + 1.0;
  if (!((x1 >= p1[0] && x1 < p2[0]) || (x2 > p1[0] && x2 <= p2[0])))
    return {0.0, 0.0};
  const double y1 = p1[1] + dy * (x1 - p1[0]) / dx, y2 = p1[1] + dy * (x2 - p1[0]) / dx;
  if (std::signbit(y1) == std::signbit(y2) || std::abs(y1) < 1e-4 || std::abs(y2) < 1e-4) {  // a trapezoid
    const double a = 0.5 * (y1 + y2);
    return a < 0.0 ? V2{-a, 0.0} : V2{0.0, a};
  }
  const double cross = p1[0] - p1[1] * dx / dy, f = cross - std::floor(cross);  // two triangles
  const double a1 = cross > p1[0] ? 0.5 * y1 * f : 0.0, a2 = cross < p2[0] ? 0.5 * y2 * (1.0 - f) : 0.0;
  const double a = std::abs(a1) > std::abs(a2) ? a1 : -a2;
  return a < 0.0 ? V2{std::abs(a1), std::abs(a2)} : V2{std::abs(a2), std::abs(a1)};
}
static V2 add(V2 a, V2 b) { return {a[0] + b[0], a[1] + b[1]}; }
static V2 half(V2 a, V2 b) { return {0.5 * (a[0] + b[0]), 0.5 * (a[1] + b[1])}; }

// Crossing edges at the two ends of a straight edge, 0-3 each (1: the pixel above has one, 2: this pixel, 3: both).
static V2 area_straight(int e1, int e2, int left, int right) {
  const double d = left + right + 1.0;
  const auto y = [](int e) { return e == 1 ? 0.5 : -0.5; };
  const V2 mid{0.5 * d, 0.0};
  const bool one1 = e1 == 1 || e1 == 2, one2 = e2 == 1 || e2 == 2;
  if ((e1 == 0 && e2 == 0) || (e1 == 0 && e2 == 3) || (e1 == 3 && e2 == 0) || (e1 == 3 && e2 == 3))
    return {0.0, 0.0};
  if (e2 == 0)  // L
    return left <= right ? area_under({0.0, y(e1)}, mid, left) : V2{0.0, 0.0};
  if (e1 == 0)
    return left >= right ? area_under(mid, {d, y(e2)}, left) : V2{0.0, 0.0};
  if (one1 && e1 == e2) {  // U: softer when short
    V2 a1 = area_under({0.0, y(e1)}, mid, left), a2 = area_under(mid, {d, y(e2)}, left);
    const double p = std::clamp(d / 32.0, 0.0, 1.0);
    for (V2* a : {&a1, &a2})
      for (double& v : *a)
        v = std::lerp(0.5 * std::sqrt(2.0 * v), v, p);
    return add(a1, a2);
  }
  // Z (a both-sided end counts as the side that makes a Z)
  const double y1 = one1 ? y(e1) : -y(e2), y2 = one2 ? y(e2) : -y(e1);
  return area_under({0.0, y1}, {d, y2}, left);
}

// Part of the unit square at (x, y) on the right-hand side of the line p1 -> p2 (y up).
static double square_side(V2 p1, V2 p2, double x, double y) {
  const double a = p2[1] - p1[1], b = p1[0] - p2[0];
  const auto side = [&](V2 p) { return a * (p[0] - p1[0]) + b * (p[1] - p1[1]); };
  const std::array<V2, 4> sq{V2{x, y}, V2{x + 1.0, y}, V2{x + 1.0, y + 1.0}, V2{x, y + 1.0}};
  std::array<V2, 8> in{};
  size_t n = 0;
  for (size_t i = 0; i < 4; ++i) {
    const V2 p = sq[i], q = sq[(i + 1) % 4];
    const double sp = side(p), sq2 = side(q);
    if (sp >= 0.0)
      in[n++] = p;
    if ((sp > 0.0 && sq2 < 0.0) || (sp < 0.0 && sq2 > 0.0)) {
      const double t = sp / (sp - sq2);
      in[n++] = {p[0] + t * (q[0] - p[0]), p[1] + t * (q[1] - p[1])};
    }
  }
  double area = 0.0;
  for (size_t i = 0; i < n; ++i)
    area += in[i][0] * in[(i + 1) % n][1] - in[(i + 1) % n][0] * in[i][1];
  return 0.5 * std::abs(area);
}
static V2 area_diagonal(int e1, int e2, int left, int right) {
  const double d = left + right + 1.0;
  // Ends, 0-3 each (1: a vertical edge, 2: a horizontal one, 3: both). How the line really ends is not known: each
  // pattern is the average of two lines, from a1 to a2 and from b1 to b2 (the ends count from the last pixel).
  struct Lines {
    V2 a1, a2, b1, b2;
  };
  static constexpr V2 O{0.0, 0.0}, X{1.0, 0.0}, I{1.0, 1.0};
  static constexpr std::array<Lines, 16> kLines{{
      {I, I, X, X}, {X, O, X, X}, {I, O, I, X}, {I, O, X, X},  // e2 = 0, e1 = 0-3
      {O, I, X, I}, {X, I, X, I}, {I, I, I, I}, {I, I, X, I},  // 1
      {O, X, X, X}, {X, X, X, X}, {I, X, I, X}, {I, X, X, X},  // 2
      {O, I, X, X}, {X, I, X, X}, {I, I, I, X}, {I, I, X, X},  // 3
  }};
  const Lines& l = kLines[size_t(e1 + 4 * e2)];
  const auto one = [&](V2 p1, V2 p2) -> V2 {
    p2 = {p2[0] + d, p2[1] + d};
    return {1.0 - square_side(p1, p2, 1.0 + left, left), square_side(p1, p2, 1.0 + left, 1.0 + left)};
  };
  return half(one(l.a1, l.a2), one(l.b1, l.b2));
}

constexpr uint32_t kAreaW = 160, kAreaH = 80, kSearchW = 66, kSearchH = 33;

// Left half: straight edges, 5x5 patterns (4x what a fetch a quarter of a pixel off reads: 0, 1, 3 or 4) of 16x16
// distances, squared. Right half: diagonal ones, 4x4 patterns of 20x20 distances.
static std::vector<uint8_t> build_area_table() {
  std::vector<uint8_t> t(size_t(kAreaW) * kAreaH * 2u);
  const auto put = [&](int x, int y, V2 a) {
    for (size_t c = 0; c < 2; ++c)
      t[(size_t(y) * kAreaW + size_t(x)) * 2u + c] = uint8_t(std::lround(255.0 * std::clamp(a[c], 0.0, 1.0)));
  };
  constexpr std::array<int, 4> kSlot{0, 1, 3, 4};
  for (int e2 = 0; e2 < 4; ++e2)
    for (int e1 = 0; e1 < 4; ++e1) {
      for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
          put(kSlot[size_t(e1)] * 16 + x, kSlot[size_t(e2)] * 16 + y, area_straight(e1, e2, x * x, y * y));
      for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
          put(80 + e1 * 20 + x, e2 * 20 + y, area_diagonal(e1, e2, x, y));
    }
  return t;
}

// A search fetches between four pixels, a quarter and an eighth of a pixel off: each of the 16 combinations of their
// edges reads as a different n / 32. Per pair read (crossing edges x, edges y): how far the search still goes, 0-2 pixels,
// to the left (first half) and to the right.
static std::vector<uint8_t> build_search_table() {
  std::vector<uint8_t> t(size_t(kSearchW) * kSearchH);
  const auto read = [](unsigned e) {  // bits 0-3: top left, top right, bottom left, bottom right
    const double a = std::lerp(double(e & 1u), double(e >> 1 & 1u), 0.75);
    const double b = std::lerp(double(e >> 2 & 1u), double(e >> 3 & 1u), 0.75);
    return size_t(std::lround(32.0 * std::lerp(a, b, 0.875)));
  };
  const auto bit = [](unsigned e, int i) { return (e >> i & 1u) != 0; };
  for (unsigned cross = 0; cross < 16; ++cross)
    for (unsigned edge = 0; edge < 16; ++edge) {
      int left = bit(edge, 3) ? 1 : 0;
      if (left == 1 && bit(edge, 2) && !bit(cross, 1) && !bit(cross, 3))
        left = 2;
      int right = bit(edge, 3) && !bit(cross, 1) && !bit(cross, 3) ? 1 : 0;
      if (right == 1 && bit(edge, 2) && !bit(cross, 0) && !bit(cross, 2))
        right = 2;
      const size_t at = read(edge) * kSearchW + read(cross);
      t[at] = uint8_t(std::lround(127.5 * left));
      t[at + 33u] = uint8_t(std::lround(127.5 * right));
    }
  return t;
}

// ---- GPU side ----

namespace {
struct Texture {
  wgpu::Texture texture;
  wgpu::TextureView view;
};
struct Tables {
  std::vector<uint8_t> area, search;
};
using Pipeline = std::shared_future<wgpu::RenderPipeline>;
struct Shaders {  // made on other threads: see follow()
  std::array<Pipeline, 2> apply;  // FXAA, SMAA
  Pipeline edges, weights;
  std::shared_future<Tables> tables;
};
struct State {
  wgpu::Sampler sampler;
  std::array<wgpu::BindGroup, 2> applyGroup;  // FXAA, SMAA
  wgpu::BindGroup edgesGroup, weightsGroup;
  Texture area, search;  // SMAA's tables
  Texture color, edges, weights;  // of the EFB's size
  wgpu::Extent3D size{};
  bool ready = false;  // prepare() worked: apply() has something to draw
  std::chrono::steady_clock::time_point retry{};  // no video memory for its textures: not before then
};
} // namespace
static Shaders g_shaders;
static State g;

static Texture make_texture(const char* label, uint32_t w, uint32_t h, wgpu::TextureFormat format, wgpu::TextureUsage usage) {
  const wgpu::TextureDescriptor descriptor{
      .label = label,
      .usage = usage | wgpu::TextureUsage::TextureBinding,
      .dimension = wgpu::TextureDimension::e2D,
      .size = {w, h, 1},
      .format = format,
      .mipLevelCount = 1,
      .sampleCount = 1,
  };
  Texture t{.texture = create_texture_or_null(descriptor)};
  if (t.texture)
    t.view = t.texture.CreateView();
  return t;
}

static Texture make_table(const char* label, uint32_t w, uint32_t h, wgpu::TextureFormat format, uint32_t bytes,
                          const std::vector<uint8_t>& data) {
  Texture t = make_texture(label, w, h, format, wgpu::TextureUsage::CopyDst);
  if (t.texture) {
    const wgpu::TexelCopyTextureInfo dst{.texture = t.texture};
    const wgpu::TexelCopyBufferLayout layout{.bytesPerRow = w * bytes, .rowsPerImage = h};
    const wgpu::Extent3D size{w, h, 1};
    g_queue.WriteTexture(&dst, data.data(), data.size(), &layout, &size);
  }
  return t;
}

// `samples` 0: a pass of its own, no depth. Else: a draw in the EFB's pass.
static Pipeline make_pipeline(const char* label, std::string_view fragment, wgpu::TextureFormat format, uint32_t samples) {
  const std::string code = std::string{kVertex} + std::string{fragment};
  wgpu::ShaderSourceWGSL source{};
  source.code = std::string_view{code};
  const wgpu::ShaderModuleDescriptor moduleDescriptor{.nextInChain = &source, .label = label};
  const auto module = g_device.CreateShaderModule(&moduleDescriptor);
  const wgpu::ColorTargetState target{
      .format = format,
      .writeMask = samples == 0 ? wgpu::ColorWriteMask::All
                                : wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green | wgpu::ColorWriteMask::Blue,
  };
  const wgpu::FragmentState fragmentState{
      .module = module,
      .entryPoint = "fs_main",
      .targetCount = 1,
      .targets = &target,
  };
  const wgpu::DepthStencilState depth{
      .format = webgpu::g_graphicsConfig.depthFormat,
      .depthWriteEnabled = false,
      .depthCompare = wgpu::CompareFunction::Always,
  };
  const wgpu::RenderPipelineDescriptor descriptor{
      .label = label,
      .vertex = {.module = module, .entryPoint = "vs_main"},
      .primitive = {.topology = wgpu::PrimitiveTopology::TriangleList},
      .depthStencil = samples == 0 ? nullptr : &depth,
      .multisample = {.count = std::max(samples, 1u), .mask = UINT32_MAX},
      .fragment = &fragmentState,
  };
  const auto made = std::make_shared<std::promise<wgpu::RenderPipeline>>();
  g_device.CreateRenderPipelineAsync(
      &descriptor, wgpu::CallbackMode::AllowSpontaneous,
      [made](wgpu::CreatePipelineAsyncStatus status, wgpu::RenderPipeline pipeline, wgpu::StringView message) {
        if (status != wgpu::CreatePipelineAsyncStatus::Success)
          Log.error("no antialiasing: {}", message);
        made->set_value(std::move(pipeline));
      });
  return made->get_future().share();
}

template <typename T>
static bool is_made(const std::shared_future<T>& thing) {
  return thing.valid() && thing.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}
static bool is_ready(const Pipeline& pipeline) { return is_made(pipeline) && pipeline.get() != nullptr; }

void follow(Mode option, uint32_t msaaSamples) {
  if (option == Mode::Off) {
    if (g_shaders.apply[0].valid() || g_shaders.apply[1].valid())
      shutdown();
    return;
  }
  const bool smaa = option == Mode::Smaa;
  auto& apply = g_shaders.apply[smaa];  // the EFB's sample count does not change while the device lives
  if (apply.valid())
    return;
  apply = make_pipeline(smaa ? "SMAA blend" : "FXAA", smaa ? kSmaaBlend : kFxaa,
                        webgpu::g_graphicsConfig.surfaceConfiguration.format, msaaSamples);
  if (!smaa)
    return;
  g_shaders.edges = make_pipeline("SMAA edges", kSmaaEdges, wgpu::TextureFormat::RG8Unorm, 0);
  g_shaders.weights = make_pipeline("SMAA weights", kSmaaWeights, wgpu::TextureFormat::RGBA8Unorm, 0);
  try {
    g_shaders.tables = std::async(std::launch::async, [] { return Tables{build_area_table(), build_search_table()}; });
  } catch (const std::system_error& e) {  // no more threads
    Log.error("no antialiasing: {}", e.what());
  }
}

static bool shaders_ready(Mode mode) {
  if (mode == Mode::Fxaa)
    return is_ready(g_shaders.apply[0]);
  return is_ready(g_shaders.apply[1]) && is_ready(g_shaders.edges) && is_ready(g_shaders.weights) && is_made(g_shaders.tables);
}

static wgpu::BindGroup make_group(const wgpu::RenderPipeline& pipeline, std::initializer_list<wgpu::BindGroupEntry> entries) {
  const wgpu::BindGroupDescriptor descriptor{
      .layout = pipeline.GetBindGroupLayout(0),
      .entryCount = entries.size(),
      .entries = entries.begin(),
  };
  return g_device.CreateBindGroup(&descriptor);
}

static bool make_targets(Mode mode, const wgpu::Extent3D& size) {
  const auto format = webgpu::g_graphicsConfig.surfaceConfiguration.format;
  if (g.size.width != size.width || g.size.height != size.height) {
    g.color = {};
    g.edges = {};
    g.weights = {};
    g.edgesGroup = {};
    g.weightsGroup = {};
    g.applyGroup = {};
    g.size = size;
  }
  if (!g.sampler) {
    constexpr wgpu::SamplerDescriptor descriptor{
        .label = "Post AA sampler",
        .magFilter = wgpu::FilterMode::Linear,
        .minFilter = wgpu::FilterMode::Linear,
    };
    g.sampler = g_device.CreateSampler(&descriptor);
  }
  if (!g.color.view)
    g.color = make_texture("Post AA color", size.width, size.height, format, wgpu::TextureUsage::CopyDst);
  if (!g.color.view)
    return false;
  if (mode != Mode::Smaa) {
    g.edges = {};
    g.weights = {};
    g.edgesGroup = {};
    g.weightsGroup = {};
    g.applyGroup[1] = {};
    return true;
  }
  if (!g.area.view)
    g.area = make_table("SMAA areas", kAreaW, kAreaH, wgpu::TextureFormat::RG8Unorm, 2,
                        g_shaders.tables.get().area);
  if (!g.search.view)
    g.search = make_table("SMAA searches", kSearchW, kSearchH, wgpu::TextureFormat::R8Unorm, 1,
                          g_shaders.tables.get().search);
  if (!g.edges.view)
    g.edges = make_texture("SMAA edges", size.width, size.height, wgpu::TextureFormat::RG8Unorm,
                           wgpu::TextureUsage::RenderAttachment);
  if (!g.weights.view)
    g.weights = make_texture("SMAA weights", size.width, size.height, wgpu::TextureFormat::RGBA8Unorm,
                             wgpu::TextureUsage::RenderAttachment);
  if (!g.area.view || !g.search.view || !g.edges.view || !g.weights.view)
    return false;
  if (!g.edgesGroup)
    g.edgesGroup = make_group(g_shaders.edges.get(), {{.binding = 0, .textureView = g.color.view}});
  if (!g.weightsGroup)
    g.weightsGroup = make_group(g_shaders.weights.get(), {{.binding = 0, .sampler = g.sampler},
                                                          {.binding = 1, .textureView = g.edges.view},
                                                          {.binding = 2, .textureView = g.area.view},
                                                          {.binding = 3, .textureView = g.search.view}});
  return true;
}

static void draw_pass(const wgpu::CommandEncoder& cmd, const char* label, const wgpu::TextureView& target,
                      const wgpu::RenderPipeline& pipeline, const wgpu::BindGroup& group) {
  const wgpu::RenderPassColorAttachment attachment{
      .view = target,
      .loadOp = wgpu::LoadOp::Clear,
      .storeOp = wgpu::StoreOp::Store,
  };
  const wgpu::RenderPassDescriptor descriptor{
      .label = label,
      .colorAttachmentCount = 1,
      .colorAttachments = &attachment,
      .timestampWrites = webgpu::gpu_prof::pass_writes(label),
  };
  const auto pass = cmd.BeginRenderPass(&descriptor);
  pass.SetPipeline(pipeline);
  pass.SetBindGroup(0, group);
  pass.Draw(3);
  pass.End();
}

bool prepare(const wgpu::CommandEncoder& cmd, Mode mode, const Target& target) {
  g.ready = false;
  const auto now = std::chrono::steady_clock::now();
  if (mode == Mode::Off || !target.color || now < g.retry || !shaders_ready(mode))
    return false;
  if (!make_targets(mode, target.size)) {
    g = {};  // what it did get goes back; the picture stays as it is
    g.retry = now + std::chrono::seconds(10);
    return false;
  }
  const wgpu::TexelCopyTextureInfo src{.texture = target.color}, dst{.texture = g.color.texture};
  const wgpu::Extent3D size{target.size.width, target.size.height, 1};
  cmd.CopyTextureToTexture(&src, &dst, &size);
  if (mode == Mode::Smaa) {
    draw_pass(cmd, "SMAA edges", g.edges.view, g_shaders.edges.get(), g.edgesGroup);
    draw_pass(cmd, "SMAA weights", g.weights.view, g_shaders.weights.get(), g.weightsGroup);
  }
  g.ready = true;
  return true;
}

void apply(const wgpu::RenderPassEncoder& pass, Mode mode, const Target& target) {
  if (!g.ready)
    return;
  const size_t m = mode == Mode::Smaa ? 1 : 0;
  const wgpu::RenderPipeline& pipeline = g_shaders.apply[m].get();
  if (!g.applyGroup[m])
    g.applyGroup[m] = m == 1 ? make_group(pipeline, {{.binding = 0, .sampler = g.sampler},
                                                     {.binding = 1, .textureView = g.color.view},
                                                     {.binding = 2, .textureView = g.weights.view}})
                             : make_group(pipeline, {{.binding = 0, .sampler = g.sampler},
                                                     {.binding = 1, .textureView = g.color.view}});
  pass.SetViewport(0.f, 0.f, static_cast<float>(target.size.width), static_cast<float>(target.size.height), 0.f, 1.f);
  pass.SetScissorRect(0, 0, target.size.width, target.size.height);
  pass.SetPipeline(pipeline);
  pass.SetBindGroup(0, g.applyGroup[m]);
  pass.Draw(3);
}

void shutdown() {
  g = {};
  g_shaders = {};
}

} // namespace aurora::gfx::post_aa
