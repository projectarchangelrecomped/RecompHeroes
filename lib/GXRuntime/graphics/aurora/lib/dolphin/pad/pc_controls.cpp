// Controls of the 2004 PC release. Notas: docs/notas_codigo.md#pc_controls
#include "pc_controls.hpp"

#include "../../input.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

extern "C" double aurora_burst_elapsed();

namespace aurora::pc_controls {
namespace {
struct KeyButton {
  SDL_Scancode key;
  PADButton button;
};
struct KeyStick {
  SDL_Scancode key;
  bool right;  // the C stick
  s8 x, y;
};

// By position: the PC release's French and German tables are these same keys on their layouts. The first
// key of each button is the one the prompts show.
constexpr KeyButton kButtons[] = {
    {SDL_SCANCODE_A, PAD_BUTTON_A},          {SDL_SCANCODE_SPACE, PAD_BUTTON_A},
    {SDL_SCANCODE_END, PAD_BUTTON_A},        {SDL_SCANCODE_X, PAD_BUTTON_B},
    {SDL_SCANCODE_ESCAPE, PAD_BUTTON_B},     {SDL_SCANCODE_DELETE, PAD_BUTTON_B},
    {SDL_SCANCODE_D, PAD_BUTTON_X},          {SDL_SCANCODE_B, PAD_BUTTON_X},
    {SDL_SCANCODE_HOME, PAD_BUTTON_X},       {SDL_SCANCODE_S, PAD_BUTTON_Y},
    {SDL_SCANCODE_Y, PAD_BUTTON_Y},          {SDL_SCANCODE_INSERT, PAD_BUTTON_Y},
    {SDL_SCANCODE_Z, PAD_TRIGGER_Z},         {SDL_SCANCODE_PAGEUP, PAD_TRIGGER_Z},
    {SDL_SCANCODE_PAGEDOWN, PAD_TRIGGER_Z},  {SDL_SCANCODE_LSHIFT, PAD_TRIGGER_L},
    {SDL_SCANCODE_RSHIFT, PAD_TRIGGER_L},    {SDL_SCANCODE_LCTRL, PAD_TRIGGER_R},
    {SDL_SCANCODE_RCTRL, PAD_TRIGGER_R},     {SDL_SCANCODE_TAB, PAD_BUTTON_START},
};
constexpr KeyStick kSticks[] = {
    {SDL_SCANCODE_UP, false, 0, 1},    {SDL_SCANCODE_T, false, 0, 1},     {SDL_SCANCODE_DOWN, false, 0, -1},
    {SDL_SCANCODE_G, false, 0, -1},    {SDL_SCANCODE_LEFT, false, -1, 0}, {SDL_SCANCODE_F, false, -1, 0},
    {SDL_SCANCODE_RIGHT, false, 1, 0}, {SDL_SCANCODE_H, false, 1, 0},     {SDL_SCANCODE_I, true, 0, 1},
    {SDL_SCANCODE_K, true, 0, -1},     {SDL_SCANCODE_J, true, -1, 0},     {SDL_SCANCODE_L, true, 1, 0},
    {SDL_SCANCODE_KP_7, true, -1, 1},  {SDL_SCANCODE_KP_8, true, 0, 1},   {SDL_SCANCODE_KP_9, true, 1, 1},
    {SDL_SCANCODE_KP_4, true, -1, 0},  {SDL_SCANCODE_KP_6, true, 1, 0},   {SDL_SCANCODE_KP_1, true, -1, -1},
    {SDL_SCANCODE_KP_2, true, 0, -1},  {SDL_SCANCODE_KP_3, true, 1, -1},
};

constexpr float kDragPerCount = 0.006f;   // type B: stick per mouse count (Tsonic_win.exe)
constexpr float kCursorGain = 4.f;        // type A: stick per half window
constexpr float kCursorDeadZone = 0.025f;
constexpr float kPcStickDeadZone = 40.f, kPcStickRange = 60.f, kPcStickFull = 128.f;
constexpr float kGameStickMinimum = 15.f, kGameStickFull = 64.f;  // PADClamp's minimum, the game's full stick
constexpr float kTurnPerCount = 0.05f * 65536.f / 360.f;          // Camera: 0.05 degrees per mouse count
constexpr int kMaxTurnReads = 6;  // reads a turn waits for the game: it does not read the port of nobody
constexpr int kMaxNotches = 2;  // wheel notches waiting: a fast spin does not go on after the wheel stops

std::atomic<bool> g_keys{false};
std::atomic<int> g_mode{PAD_PC_MOUSE_OFF};
std::atomic<float> g_sensitivity{1.f};
std::atomic<bool> g_invertX{false};
std::atomic<bool> g_used{false};  // a mouse button or the wheel, on the last read

// Everything below: the game thread's (PADRead and PADTakePcCameraTurn).
input::RawMouse g_mouse{};
float g_dragX = 0.f, g_dragY = 0.f;  // type B: the stick, kept when the button is let go
float g_turn = 0.f;                  // Camera: turn the game has not taken yet, 65536 = 360 degrees
int g_turnReads = 0;                 // reads since the game last took it
int g_notches = 0;                   // wheel notches to play, up > 0
bool g_notchHeld = false;            // the last read pressed one: this one releases it

void still() noexcept {
  g_dragX = g_dragY = g_turn = 0.f;
  g_notches = 0;
  g_notchHeld = false;
}

// -1 / 1 for the read that presses a wheel notch, with a released read between two.
int take_notch() noexcept {
  if (g_notchHeld || g_notches == 0) {
    g_notchHeld = false;
    return 0;
  }
  const int notch = g_notches > 0 ? 1 : -1;
  g_notches -= notch;
  g_notchHeld = true;
  return notch;
}

// The PC release's mouse stick (-1..1, y down) as the raw stick that gives the game the same value.
void add_stick(PADStatus& status, const float x, const float y) noexcept {
  const auto dead = [](const float v) {
    const float m = std::max(std::abs(v) * kPcStickFull - kPcStickDeadZone, 0.f);
    return std::copysign(m, v);
  };
  float sx = dead(x), sy = dead(-y);
  const float m = std::hypot(sx, sy);
  if (m <= 0.f)
    return;
  const float scale = std::min(m, kPcStickRange) / m / kPcStickRange * kGameStickFull;
  const auto raw = [scale](const float v) {
    return static_cast<s8>(v == 0.f ? 0.f : std::copysign(kGameStickMinimum + std::abs(v) * scale, v));
  };
  status.stickX = raw(sx);
  status.stickY = raw(sy);
}

// Types A and B: moving with the left button held. The keys win, and stop what type B keeps.
void move(PADStatus& status, const int mode, const bool held, const bool keeps) noexcept {
  if (status.stickX != 0 || status.stickY != 0) {
    g_dragX = g_dragY = 0.f;
    return;
  }
  if (mode == PAD_PC_MOUSE_TYPE_A) {
    const auto axis = [](const float v) {
      return std::abs(v) < kCursorDeadZone ? 0.f : std::clamp(v * kCursorGain, -1.f, 1.f);
    };
    if (held)
      add_stick(status, axis(g_mouse.x), axis(g_mouse.y));
    return;
  }
  if (held) {
    const auto drag = [](float& v, const float counts) {
      const float d = counts * kDragPerCount * g_sensitivity.load(std::memory_order_relaxed);
      v = v * d < 0.f ? 0.f : std::clamp(v + d, -1.f, 1.f);  // dragging back stops first
    };
    drag(g_dragX, g_mouse.dx);
    drag(g_dragY, g_mouse.dy);
  } else if (!keeps) {
    g_dragX = g_dragY = 0.f;
  }
  add_stick(status, g_dragX, g_dragY);
}

// Tests: SH_PADMOUSE="t:seconds:buttons:dx:dy:notches;..." (buttons L, R, M or -; dx / dy per read, in type A
// the cursor from the window's centre in percent): the test window never has the focus.
void add_test_mouse(input::RawMouse& mouse) noexcept {
  struct Step {
    double t, length;
    u32 buttons;
    float dx, dy;
    int notches;
    bool wheel;
  };
  static std::vector<Step> steps = [] {
    std::vector<Step> v;
    for (const char* s = std::getenv("SH_PADMOUSE"); s != nullptr && *s != 0;) {
      Step st{};
      char buttons[8]{};
      if (std::sscanf(s, "%lf:%lf:%7[^:]:%f:%f:%d", &st.t, &st.length, buttons, &st.dx, &st.dy, &st.notches) == 6) {
        for (const char* b = buttons; *b != 0; ++b)
          st.buttons |= *b == 'L' ? MS_BUTTON_LEFT : *b == 'R' ? MS_BUTTON_RIGHT : *b == 'M' ? MS_BUTTON_MIDDLE : 0u;
        v.push_back(st);
      }
      while (*s != 0 && *s++ != ';') {
      }
    }
    return v;
  }();
  if (steps.empty())
    return;
  const double now = aurora_burst_elapsed();
  for (Step& st : steps) {
    if (now < st.t || now >= st.t + st.length)
      continue;
    mouse.buttons |= st.buttons;
    mouse.dx += st.dx;
    mouse.dy += st.dy;
    mouse.x = st.dx / 100.f;
    mouse.y = st.dy / 100.f;
    if (!std::exchange(st.wheel, true))
      mouse.notches += st.notches;
  }
}
} // namespace

bool keys_on() noexcept { return g_keys.load(std::memory_order_relaxed); }

void add_keys(PADStatus& status, const bool* keys, const int numKeys) noexcept {
  const auto down = [&](const SDL_Scancode key) { return key < numKeys && keys[key]; };
  for (const auto& [key, button] : kButtons)
    if (down(key))
      status.button |= button;
  int x[2]{}, y[2]{};
  for (const auto& [key, right, dx, dy] : kSticks) {
    if (down(key)) {
      x[right] += dx;
      y[right] += dy;
    }
  }
  const auto full = [](const int v) { return static_cast<s8>(std::clamp(v, -1, 1) * 127); };
  status.stickX = full(x[0]);
  status.stickY = full(y[0]);
  status.substickX = full(x[1]);
  status.substickY = full(y[1]);
  if ((status.button & PAD_TRIGGER_L) != 0)
    status.triggerLeft = 255;
  if ((status.button & PAD_TRIGGER_R) != 0)
    status.triggerRight = 255;
}

void begin_read() noexcept {
  g_mouse = input::raw_mouse_read();
  add_test_mouse(g_mouse);
  g_used.store(g_mode.load(std::memory_order_relaxed) != PAD_PC_MOUSE_OFF && (g_mouse.buttons != 0 || g_mouse.notches != 0),
               std::memory_order_relaxed);
}

void add_mouse(PADStatus& status, const Context context) noexcept {
  const int mode = g_mode.load(std::memory_order_relaxed);
  if (mode == PAD_PC_MOUSE_OFF || context == Context::Idle)
    return;
  const bool left = (g_mouse.buttons & MS_BUTTON_LEFT) != 0, right = (g_mouse.buttons & MS_BUTTON_RIGHT) != 0,
             middle = (g_mouse.buttons & MS_BUTTON_MIDDLE) != 0;
  const bool stage = context == Context::Stage;
  g_notches = std::clamp(g_notches + g_mouse.notches, -kMaxNotches, kMaxNotches);
  const int notch = take_notch();
  const auto press = [&status](const bool on, const PADButton button) {
    if (on)
      status.button |= button;
  };

  if (++g_turnReads > kMaxTurnReads)
    g_turn = 0.f;

  bool wheelTurns = false;
  if (mode == PAD_PC_MOUSE_CAMERA) {
    press(left, PAD_BUTTON_A);
    press(right, PAD_BUTTON_B);
    press(stage && middle, PAD_TRIGGER_Z);
    if (stage && g_mouse.dx != 0.f) {
      const float turn = g_mouse.dx * kTurnPerCount * g_sensitivity.load(std::memory_order_relaxed);
      g_turn += g_invertX.load(std::memory_order_relaxed) ? -turn : turn;
    }
    press(stage && g_turn >= 1.f, PAD_TRIGGER_L);  // what the game looks at to hand the camera to the player
    press(stage && g_turn <= -1.f, PAD_TRIGGER_R);
  } else {
    const bool moving = left && !middle, jump = left && right && !middle;
    move(status, mode, moving, stage);
    press(jump, PAD_BUTTON_A);
    press(right && !middle && !moving, PAD_BUTTON_B);
    press(stage && left && right && middle, PAD_BUTTON_START);
    press(stage && middle && !(left && right), PAD_TRIGGER_Z);
    wheelTurns = right;
  }
  if (!stage) {
    press(notch > 0, PAD_BUTTON_UP);
    press(notch < 0, PAD_BUTTON_DOWN);
  } else if (wheelTurns) {
    press(notch > 0, PAD_TRIGGER_L);
    press(notch < 0, PAD_TRIGGER_R);
    if (notch != 0)
      (notch > 0 ? status.triggerLeft : status.triggerRight) = 255;
  } else {
    press(notch > 0, PAD_BUTTON_Y);
    press(notch < 0, PAD_BUTTON_X);
  }
}

void end_read(const Context context) noexcept {
  const int mode = g_mode.load(std::memory_order_relaxed);
  static Context s_last = Context::Idle;
  static int s_mode = PAD_PC_MOUSE_OFF;
  if (context != s_last || mode != s_mode)
    still();  // nothing kept goes on in the next screen
  s_last = context;
  s_mode = mode;
  // Type A needs the cursor; the others only its movement, without a window edge to stop at.
  input::raw_mouse_capture(context == Context::Stage && (mode == PAD_PC_MOUSE_CAMERA || mode == PAD_PC_MOUSE_TYPE_B));
}

} // namespace aurora::pc_controls

using namespace aurora::pc_controls;

void PADSetPcControls(const BOOL keys, const int mouse, const f32 sensitivity, const BOOL invertX) {
  g_keys = keys != FALSE;
  g_mode = std::clamp(mouse, PAD_PC_MOUSE_OFF, PAD_PC_MOUSE_TYPE_B);
  g_sensitivity = sensitivity;
  g_invertX = invertX != FALSE;
}

s32 PADTakePcCameraTurn() {
  const float whole = std::trunc(g_turn);
  g_turn -= whole;
  g_turnReads = 0;
  return static_cast<s32>(whole);
}

BOOL PADPcControlsUsed() {
  if (g_used.load(std::memory_order_relaxed))
    return TRUE;
  if (!keys_on())
    return FALSE;
  int n = 0;
  const bool* keys = SDL_GetKeyboardState(&n);
  const auto down = [&](const auto& k) { return k.key < n && keys[k.key]; };
  return std::ranges::any_of(kButtons, down) || std::ranges::any_of(kSticks, down);
}

s32 PADGetPcKey(const PADButton button) {
  if (keys_on())
    for (const auto& [key, b] : kButtons)
      if (b == button)
        return key;
  return PAD_KEY_INVALID;
}

s32 PADGetPcAxisKey(const PADAxis axis) {
  const int x = axis == PAD_AXIS_LEFT_X_POS || axis == PAD_AXIS_RIGHT_X_POS   ? 1
                : axis == PAD_AXIS_LEFT_X_NEG || axis == PAD_AXIS_RIGHT_X_NEG ? -1
                                                                              : 0;
  const int y = axis == PAD_AXIS_LEFT_Y_POS || axis == PAD_AXIS_RIGHT_Y_POS   ? 1
                : axis == PAD_AXIS_LEFT_Y_NEG || axis == PAD_AXIS_RIGHT_Y_NEG ? -1
                                                                              : 0;
  const bool right = axis == PAD_AXIS_RIGHT_X_POS || axis == PAD_AXIS_RIGHT_X_NEG || axis == PAD_AXIS_RIGHT_Y_POS ||
                     axis == PAD_AXIS_RIGHT_Y_NEG;
  if (keys_on())
    for (const KeyStick& k : kSticks)
      if (k.right == right && k.x == x && k.y == y)
        return k.key;
  return PAD_KEY_INVALID;
}

const char* PADGetPcMouseName(const PADButton button) {
  const int mode = g_mode.load(std::memory_order_relaxed);
  if (mode == PAD_PC_MOUSE_OFF)
    return nullptr;
  switch (button) {
  case PAD_BUTTON_A:
    return mode == PAD_PC_MOUSE_CAMERA ? "LMB" : "LMB+RMB";
  case PAD_BUTTON_B:
    return "RMB";
  case PAD_TRIGGER_Z:
    return "MMB";
  default:
    return nullptr;
  }
}
