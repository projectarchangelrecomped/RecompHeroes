// ---- Controles: the player's remap of the controller and the keyboard (PC menu category) ----
// One row per game action, with a controller cell and a keyboard cell (as Zelda64Recomp and other
// recompilations do). A on a cell waits for the new button or key ("Pulsa..."); Esc or 5 s cancel;
// a button or key already used by another action swaps with it. The keyboard cell holds a key and a mouse input
// (a button or the wheel, alone or with Shift, Ctrl, Alt or other buttons held), each one the player's.
// Saved in SonicHeroes.ini ("id=name|...", ';' starts an ini comment), empty = the defaults: controls_pad; the keys
// in controls_keys or controls_keys_pc (PC keys on), the mouse in controls_mouse or controls_mouse_pc (types A and
// B), so that each has its own. One controller mapping for every controller (pad.cpp PADSetUserButtonMapping); the
// keyboard and the mouse on the port that has them (coop.cpp). Notas: docs/notas_codigo.md#pc_controls

namespace ctl {

struct MouseBind {
  int input = PAD_KEY_INVALID;  // PAD_KEY_MOUSE_* / PAD_KEY_WHEEL_*
  u32 held = 0;                 // PADPcBinding::held
  bool operator==(const MouseBind&) const = default;
};
struct Action {
  const char* id;    // ini name
  const char* name;  // Spanish label (T)
  PADButton btn;     // GameCube button (0: a stick direction or a command)
  int axis;          // PAD_AXIS_* for the keyboard, -1 none
  int defKey;        // default SDL scancode (aurora_input.cpp)
  std::array<int, 4> pcKeys;  // the PC release's, the main one first (Tsonic_win.exe), 0 none
  MouseBind mouse, pcMouse;   // defaults: with the mouse on, and in types A and B
  int command = 0;            // PAD_PC_*: no GameCube button
};
constexpr MouseBind kLeft{PAD_KEY_MOUSE_LEFT}, kRight{PAD_KEY_MOUSE_RIGHT}, kMiddle{PAD_KEY_MOUSE_MIDDLE};
constexpr MouseBind kWheelUp{PAD_KEY_WHEEL_UP}, kWheelDown{PAD_KEY_WHEEL_DOWN};
constexpr MouseBind with(MouseBind m, u32 held) { return {m.input, held}; }
// Sonic Heroes on GameCube: A jump, B action, X / Y formation change (clockwise / counter-clockwise),
// Z Team Blast, L / R rotate the camera, START pause, stick moves, C-stick looks around.
constexpr Action kActions[] = {
    {"a", "Saltar", PAD_BUTTON_A, -1, SDL_SCANCODE_J,
     {SDL_SCANCODE_A, SDL_SCANCODE_SPACE, SDL_SCANCODE_END}, kLeft, with(kRight, MS_BUTTON_LEFT)},
    {"b", "Acción", PAD_BUTTON_B, -1, SDL_SCANCODE_K,
     {SDL_SCANCODE_X, SDL_SCANCODE_DELETE}, kRight, kRight},  // Esc too in the PC release: here it pauses
    {"x", "Formación siguiente", PAD_BUTTON_X, -1, SDL_SCANCODE_U,
     {SDL_SCANCODE_D, SDL_SCANCODE_B, SDL_SCANCODE_HOME}, kWheelDown, kWheelDown},
    {"y", "Formación anterior", PAD_BUTTON_Y, -1, SDL_SCANCODE_I,
     {SDL_SCANCODE_S, SDL_SCANCODE_Y, SDL_SCANCODE_INSERT}, kWheelUp, kWheelUp},
    {"z", "Team Blast", PAD_TRIGGER_Z, -1, SDL_SCANCODE_Q,
     {SDL_SCANCODE_Z, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_PAGEDOWN}, kMiddle, kMiddle},
    {"l", "Girar cámara a la izquierda", PAD_TRIGGER_L, PAD_AXIS_TRIGGER_L, SDL_SCANCODE_E,
     {SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT}, {}, with(kWheelUp, MS_BUTTON_RIGHT)},
    {"r", "Girar cámara a la derecha", PAD_TRIGGER_R, PAD_AXIS_TRIGGER_R, SDL_SCANCODE_R,
     {SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL}, {}, with(kWheelDown, MS_BUTTON_RIGHT)},
    {"start", "Pausa", PAD_BUTTON_START, -1, SDL_SCANCODE_RETURN,
     {SDL_SCANCODE_TAB}, {}, with(kMiddle, MS_BUTTON_LEFT | MS_BUTTON_RIGHT)},
    {"up", "Mover adelante", 0, PAD_AXIS_LEFT_Y_POS, SDL_SCANCODE_W, {SDL_SCANCODE_UP, SDL_SCANCODE_T}, {}, {}},
    {"down", "Mover atrás", 0, PAD_AXIS_LEFT_Y_NEG, SDL_SCANCODE_S, {SDL_SCANCODE_DOWN, SDL_SCANCODE_G}, {}, {}},
    {"left", "Mover a la izquierda", 0, PAD_AXIS_LEFT_X_NEG, SDL_SCANCODE_A,
     {SDL_SCANCODE_LEFT, SDL_SCANCODE_F}, {}, {}},
    {"right", "Mover a la derecha", 0, PAD_AXIS_LEFT_X_POS, SDL_SCANCODE_D,
     {SDL_SCANCODE_RIGHT, SDL_SCANCODE_H}, {}, {}},
    {"mouse_move", "Mover con el ratón", 0, -1, PAD_KEY_INVALID, {}, {}, kLeft, PAD_PC_MOVE},
    {"look_up", "Mirar arriba", 0, PAD_AXIS_RIGHT_Y_POS, SDL_SCANCODE_T,
     {SDL_SCANCODE_I, SDL_SCANCODE_KP_8, SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_9}, {}, {}},
    {"look_down", "Mirar abajo", 0, PAD_AXIS_RIGHT_Y_NEG, SDL_SCANCODE_G,
     {SDL_SCANCODE_K, SDL_SCANCODE_KP_2, SDL_SCANCODE_KP_1, SDL_SCANCODE_KP_3}, {}, {}},
    {"look_left", "Mirar a la izquierda", 0, PAD_AXIS_RIGHT_X_NEG, SDL_SCANCODE_F,
     {SDL_SCANCODE_J, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_1}, {}, {}},
    {"look_right", "Mirar a la derecha", 0, PAD_AXIS_RIGHT_X_POS, SDL_SCANCODE_H,
     {SDL_SCANCODE_L, SDL_SCANCODE_KP_6, SDL_SCANCODE_KP_9, SDL_SCANCODE_KP_3}, {}, {}},
    {"zoom_in", "Acercar la cámara", 0, -1, PAD_KEY_INVALID, {},
     with(kWheelUp, PAD_HELD_SHIFT), with(kWheelUp, PAD_HELD_SHIFT), PAD_PC_ZOOM_IN},
    {"zoom_out", "Alejar la cámara", 0, -1, PAD_KEY_INVALID, {},
     with(kWheelDown, PAD_HELD_SHIFT), with(kWheelDown, PAD_HELD_SHIFT), PAD_PC_ZOOM_OUT},
    {"dup", "Cruceta arriba", PAD_BUTTON_UP, -1, SDL_SCANCODE_UP, {}, {}, {}},
    {"ddown", "Cruceta abajo", PAD_BUTTON_DOWN, -1, SDL_SCANCODE_DOWN, {}, {}, {}},
    {"dleft", "Cruceta izquierda", PAD_BUTTON_LEFT, -1, SDL_SCANCODE_LEFT, {}, {}, {}},
    {"dright", "Cruceta derecha", PAD_BUTTON_RIGHT, -1, SDL_SCANCODE_RIGHT, {}, {}, {}},
};
constexpr int kN = static_cast<int>(sizeof(kActions) / sizeof(kActions[0]));
constexpr u32 kNone = PAD_NATIVE_BUTTON_INVALID;
bool pad_action(int i) { return kActions[i].btn != 0; }
bool stick_action(int i) { return kActions[i].axis >= 0 && !pad_action(i); }
// Whether the player can rebind the cell: only the controller's buttons, any key and mouse input.
bool bindable(int i, int col) { return col != 0 || pad_action(i); }
int count() { return kN; }
const char* action_name(int i) { return kActions[i].name; }

// Native controller inputs by ini name.
constexpr std::pair<u32, const char*> kNative[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, "south"},          {SDL_GAMEPAD_BUTTON_EAST, "east"},
    {SDL_GAMEPAD_BUTTON_WEST, "west"},            {SDL_GAMEPAD_BUTTON_NORTH, "north"},
    {SDL_GAMEPAD_BUTTON_BACK, "back"},            {SDL_GAMEPAD_BUTTON_START, "start"},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, "lstick"},    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, "rstick"},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "lb"},     {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "rb"},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, "dup"},          {SDL_GAMEPAD_BUTTON_DPAD_DOWN, "ddown"},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, "dleft"},      {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "dright"},
    {SDL_GAMEPAD_BUTTON_MISC1, "misc1"},          {SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "rpaddle1"},
    {SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "lpaddle1"}, {SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, "rpaddle2"},
    {SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, "lpaddle2"}, {SDL_GAMEPAD_BUTTON_TOUCHPAD, "touchpad"},
    {PAD_NATIVE_TRIGGER_LEFT, "lt"},              {PAD_NATIVE_TRIGGER_RIGHT, "rt"},
    {SDL_GAMEPAD_BUTTON_MISC2, "misc2"},
    {SDL_GAMEPAD_BUTTON_MISC3, "misc3"},
    {SDL_GAMEPAD_BUTTON_MISC4, "misc4"},
    {SDL_GAMEPAD_BUTTON_MISC5, "misc5"},
    {SDL_GAMEPAD_BUTTON_MISC6, "misc6"},
    {kNone, "none"},
};

u32 g_pad[kN];      // native input per action (pad actions only)
int g_key[kN];      // SDL scancode per action, PAD_KEY_INVALID none
MouseBind g_mouse[kN];
bool g_padCustom = false, g_keyCustom = false, g_mouseCustom = false;
bool g_loaded = false;
bool g_pcKeys = false;             // which keys and which mouse are loaded
int g_mode = PAD_PC_MOUSE_OFF;
std::string g_padIni, g_keyIni, g_mouseIni;  // what was last loaded / saved

bool pc_mouse(int mode) { return mode == PAD_PC_MOUSE_TYPE_A || mode == PAD_PC_MOUSE_TYPE_B; }
// "Mover con el ratón" only does something in the PC release's types.
bool shown(int i) { return kActions[i].command != PAD_PC_MOVE || pc_mouse(g_mode); }
int default_key(int i) {
  const int pc = kActions[i].pcKeys[0];
  return !g_pcKeys ? kActions[i].defKey : pc != 0 ? pc : PAD_KEY_INVALID;
}
MouseBind default_mouse(int i) {
  MouseBind b = pc_mouse(g_mode) ? kActions[i].pcMouse : kActions[i].mouse;
  if (g_pcKeys && b.held == PAD_HELD_SHIFT)  // Shift turns the camera there
    b.held = PAD_HELD_ALT;
  return b;
}

// Capture ("Pulsa...").
bool g_cap = false;
int g_capRow = 0, g_capCol = 0;  // action, 0 controller / 1 keyboard
bool g_capArmed = false;         // everything released since it began
MouseBind g_capWait;             // a mouse button or Shift, Ctrl or Alt pressed alone: its own when released
double g_capT = 0.0, g_capEndT = -10.0, g_flashT = -10.0;
int g_flashRow = -1, g_flashCol = 0;
int g_col = 0;  // selected cell of the rows: 0 controller, 1 keyboard

void pad_defaults(u32 out[kN]) {
  PADButtonMapping m[PAD_BUTTON_COUNT];
  PADGetDefaultButtonMappingForIndex(0, m);
  for (int i = 0; i < kN; ++i) {
    out[i] = kNone;
    for (const auto& b : m)
      if (pad_action(i) && b.padButton == kActions[i].btn)
        out[i] = b.nativeButton;
  }
}

std::string trim(std::string s) {
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
    s.pop_back();
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t'))
    ++a;
  return s.substr(a);
}

// "id=name|id=name": calls f(action, name) for the known ids.
template <typename F>
void parse(const char* text, F&& f) {
  const std::string s = text != nullptr ? text : "";
  size_t pos = 0;
  while (pos < s.size()) {
    size_t end = s.find('|', pos);
    if (end == std::string::npos)
      end = s.size();
    const std::string item = s.substr(pos, end - pos);
    pos = end + 1;
    const size_t eq = item.find('=');
    if (eq == std::string::npos)
      continue;
    const std::string id = trim(item.substr(0, eq)), name = trim(item.substr(eq + 1));
    for (int i = 0; i < kN; ++i)
      if (id == kActions[i].id)
        f(i, name);
  }
}

// "shift+lmb+rmb": what is held, then the input.
MouseBind parse_mouse(const std::string& n) {
  MouseBind b;
  const size_t cutAt = n.rfind('+');
  const std::string input = n.substr(cutAt == std::string::npos ? 0 : cutAt + 1);
  for (const auto& m : key_prompt::kMouseInputs)
    if (input == m.id)
      b.input = m.input;
  for (size_t pos = 0; cutAt != std::string::npos && pos <= cutAt;) {
    const size_t end = n.find('+', pos);
    const std::string held = n.substr(pos, end - pos);
    pos = end + 1;
    for (const auto& k : key_prompt::kHeldKeys)
      if (held == k.id)
        b.held |= k.held;
    for (const auto& m : key_prompt::kMouseInputs)
      if (held == m.id)
        b.held |= m.held;
  }
  return b.input == PAD_KEY_INVALID ? MouseBind{} : b;
}

void load(const char* pad, const char* keys, const char* mouse, bool pcKeys, int mode) {
  g_pcKeys = pcKeys;
  g_mode = mode;
  pad_defaults(g_pad);
  for (int i = 0; i < kN; ++i) {
    g_key[i] = default_key(i);
    g_mouse[i] = default_mouse(i);
  }
  g_padCustom = pad != nullptr && *pad != 0;
  g_keyCustom = keys != nullptr && *keys != 0;
  g_mouseCustom = mouse != nullptr && *mouse != 0;
  if (g_mouseCustom)
    parse(mouse, [](int i, const std::string& n) { g_mouse[i] = parse_mouse(n); });
  if (g_padCustom)
    parse(pad, [](int i, const std::string& n) {
      if (!pad_action(i))
        return;
      for (const auto& [v, name] : kNative)
        if (n == name)
          g_pad[i] = v;
    });
  if (g_keyCustom)
    parse(keys, [](int i, const std::string& n) {
      if (n == "none") {
        g_key[i] = PAD_KEY_INVALID;
        return;
      }
      // sc:N, the physical scancode, for keys whose SDL name cannot be stored (format_keys).
      if (n.starts_with("sc:")) {
        int value = 0;
        const char* end = n.data() + n.size();
        const auto result = std::from_chars(n.data() + 3, end, value);
        if (result.ec == std::errc{} && result.ptr == end && value >= 4 && value < SDL_SCANCODE_COUNT)
          g_key[i] = value;
        return;
      }
      const SDL_Scancode sc = SDL_GetScancodeFromName(n.c_str());
      if (sc != SDL_SCANCODE_UNKNOWN)
        g_key[i] = static_cast<int>(sc);
    });
  // Enter is always Pausa (pad.cpp). An action given it by an older version gets its own key back, or none
  // if another action has that one.
  for (int i = 0; i < kN; ++i)
    if (kActions[i].btn != PAD_BUTTON_START && (g_key[i] == SDL_SCANCODE_RETURN || g_key[i] == SDL_SCANCODE_KP_ENTER))
      g_key[i] = std::find(std::begin(g_key), std::end(g_key), default_key(i)) == std::end(g_key) ? default_key(i)
                                                                                                  : PAD_KEY_INVALID;
  g_padIni = pad != nullptr ? pad : "";
  g_keyIni = keys != nullptr ? keys : "";
  g_mouseIni = mouse != nullptr ? mouse : "";
  g_loaded = true;
}

std::string format_pad() {
  if (!g_padCustom)
    return "";
  std::string s;
  for (int i = 0; i < kN; ++i) {
    if (!pad_action(i))
      continue;
    const char* n = "none";
    for (const auto& [v, name] : kNative)
      if (v == g_pad[i])
        n = name;
    s += std::string(s.empty() ? "" : "|") + kActions[i].id + "=" + n;
  }
  return s;
}

std::string format_keys() {
  if (!g_keyCustom)
    return "";
  std::string s;
  for (int i = 0; i < kN; ++i) {
    // SDL's name when it reads back as the same key and is safe in the ini (older builds read
    // names only); else the physical scancode, sc:N (';', '|', '=' or unnamed keys).
    std::string name = "none";
    if (g_key[i] > 0) {
      const char* n = SDL_GetScancodeName(static_cast<SDL_Scancode>(g_key[i]));
      const std::string sn = n != nullptr ? n : "";
      if (!sn.empty() && sn.find_first_of(";|=") == std::string::npos && sn != "none" &&
          SDL_GetScancodeFromName(sn.c_str()) == static_cast<SDL_Scancode>(g_key[i]))
        name = sn;
      else
        name = "sc:" + std::to_string(g_key[i]);
    }
    s += std::string(s.empty() ? "" : "|") + kActions[i].id + "=" + name;
  }
  return s;
}

std::string format_mouse() {
  if (!g_mouseCustom)
    return "";
  std::string s;
  for (int i = 0; i < kN; ++i) {
    const MouseBind& b = g_mouse[i];
    if (default_mouse(i) == b)  // the others follow the defaults, which depend on the keys in use
      continue;
    s += std::string(s.empty() ? "" : "|") + kActions[i].id + "=";
    for (const auto& k : key_prompt::kHeldKeys)
      if ((b.held & k.held) != 0u)
        s += std::string(k.id) + "+";
    const char* input = "none";
    for (const auto& m : key_prompt::kMouseInputs) {
      if ((b.held & m.held) != 0u)
        s += std::string(m.id) + "+";
      if (m.input == b.input)
        input = m.id;
    }
    s += input;
  }
  return s;
}

// What goes beyond one key per button (PADSetPcBindings): the mouse, the commands' keys and the PC release's
// other keys, which an action has while its main key is still that release's and no other action took them.
void apply_bindings() {
  std::vector<PADPcBinding> v;
  const auto add = [&v](int i, int input, u32 held, bool prompt) {
    v.push_back({input, held, kActions[i].btn, kActions[i].axis, kActions[i].command, prompt});
  };
  for (int i = 0; i < kN; ++i) {
    if (!shown(i))
      continue;
    const bool ownKey = g_key[i] > 0 && g_key[i] != default_key(i);
    if (g_mode != PAD_PC_MOUSE_OFF && g_mouse[i].input != PAD_KEY_INVALID)  // the prompts name what the player chose
      add(i, g_mouse[i].input, g_mouse[i].held, !ownKey || g_mouse[i] != default_mouse(i));
    if (kActions[i].command != 0 && g_key[i] > 0)
      add(i, g_key[i], 0, false);
    if (g_pcKeys && !ownKey && g_key[i] > 0)
      for (size_t k = 1; k < kActions[i].pcKeys.size(); ++k)
        if (const int key = kActions[i].pcKeys[k];
            key != 0 && std::find(std::begin(g_key), std::end(g_key), key) == std::end(g_key))
          add(i, key, 0, false);
  }
  PADSetPcBindings(v.data(), static_cast<u32>(v.size()));
}

// Into aurora: the controller mapping for every controller, the keyboard and the mouse on their port.
void apply() {
  std::lock_guard lock{aurora::input::g_GameControllersMutex};
  if (g_padCustom) {
    PADButtonMapping m[PAD_BUTTON_COUNT];
    int n = 0;
    for (int i = 0; i < kN && n < PAD_BUTTON_COUNT; ++i)
      if (pad_action(i))
        m[n++] = {g_pad[i], kActions[i].btn};
    PADSetUserButtonMapping(n == PAD_BUTTON_COUNT ? m : nullptr);
  } else {
    PADButtonMapping cur[PAD_BUTTON_COUNT];
    if (PADGetUserButtonMapping(cur))
      PADSetUserButtonMapping(nullptr);
  }
  // Keyboard: aurora_input.cpp's order (buttons LEFT RIGHT DOWN UP Z R L A B X Y START).
  static constexpr PADButton kOrder[PAD_BUTTON_COUNT] = {PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT, PAD_BUTTON_DOWN,
                                                         PAD_BUTTON_UP,   PAD_TRIGGER_Z,    PAD_TRIGGER_R,
                                                         PAD_TRIGGER_L,   PAD_BUTTON_A,     PAD_BUTTON_B,
                                                         PAD_BUTTON_X,    PAD_BUTTON_Y,     PAD_BUTTON_START};
  PADKeyButtonBinding kb[PAD_BUTTON_COUNT];
  for (int b = 0; b < PAD_BUTTON_COUNT; ++b) {
    kb[b] = {PAD_KEY_INVALID, kOrder[b]};
    for (int i = 0; i < kN; ++i)
      if (kActions[i].btn == kOrder[b])
        kb[b].scancode = g_key[i];
  }
  PADKeyAxisBinding ax[PAD_AXIS_COUNT];
  for (int a = 0; a < PAD_AXIS_COUNT; ++a) {
    ax[a] = {PAD_KEY_INVALID, static_cast<PADAxis>(a), 32767};
    for (int i = 0; i < kN; ++i)
      if (kActions[i].axis == a)
        ax[a].scancode = g_key[i];
  }
  u32 count = 0;
  int port = 0;
  for (int p = 0; p < 2; ++p)
    if (PADGetKeyButtonBindings(static_cast<u32>(p), &count) != nullptr) {
      port = p;
      break;
    }
  PADSetKeyButtonBindings(static_cast<u32>(port), kb);
  PADSetKeyAxisBindings(static_cast<u32>(port), ax);
  PADSetKeyboardActive(static_cast<u32>(port), TRUE);
  apply_bindings();
  pad_prompt::g_bindings_generation.fetch_add(1);
}

// The menu's buffers (runtime SonicHeroes.ini), kIniLen bytes each: the ones of the keys and the mouse in use.
constexpr size_t kIniLen = 1024;
bool pc_keys_on(const AuroraRecompMenu& m) { return m.pc_keys != nullptr && *m.pc_keys; }
int mouse_mode(const AuroraRecompMenu& m) { return m.mouse != nullptr ? *m.mouse : PAD_PC_MOUSE_OFF; }
char* keys_ini(const AuroraRecompMenu& m) { return pc_keys_on(m) ? m.controls_keys_pc : m.controls_keys; }
char* mouse_ini(const AuroraRecompMenu& m) { return pc_mouse(mouse_mode(m)) ? m.controls_mouse_pc : m.controls_mouse; }
void store(const AuroraRecompMenu& m) {
  const auto put = [](char* to, std::string& ini, std::string text) {
    ini = std::move(text);
    if (to != nullptr)
      SDL_strlcpy(to, ini.c_str(), kIniLen);
  };
  put(m.controls_pad, g_padIni, format_pad());
  put(keys_ini(m), g_keyIni, format_keys());
  put(mouse_ini(m), g_mouseIni, format_mouse());
}

void load_menu(const AuroraRecompMenu& m) {
  load(m.controls_pad, keys_ini(m), mouse_ini(m), pc_keys_on(m), mouse_mode(m));
  apply();
}

void sync(const AuroraRecompMenu& m) {
  if (m.controls_pad == nullptr)
    return;
  const auto text = [](const char* t) { return t != nullptr ? t : ""; };
  if (!g_loaded || g_pcKeys != pc_keys_on(m) || g_mode != mouse_mode(m) || g_padIni != m.controls_pad ||
      g_keyIni != text(keys_ini(m)) || g_mouseIni != text(mouse_ini(m)))
    load_menu(m);
}

// Gives action i the new input; one already used by another action swaps with it.
void assign(int i, int col, int value) {
  if (col == 0) {
    if (!g_padCustom) {  // the first change starts from the defaults shown
      pad_defaults(g_pad);
      g_padCustom = true;
    }
    const u32 v = static_cast<u32>(value);
    for (int j = 0; j < kN; ++j)
      if (j != i && pad_action(j) && g_pad[j] == v && v != kNone)
        g_pad[j] = g_pad[i];
    g_pad[i] = v;
  } else {
    g_keyCustom = true;
    for (int j = 0; j < kN; ++j)
      if (j != i && g_key[j] == value && value != PAD_KEY_INVALID)
        g_key[j] = g_key[i];
    g_key[i] = value;
  }
}

void assign_mouse(int i, MouseBind value) {
  g_mouseCustom = true;
  for (int j = 0; j < kN; ++j)
    if (j != i && g_mouse[j] == value && value.input != PAD_KEY_INVALID)
      g_mouse[j] = g_mouse[i];
  g_mouse[i] = value;
}

void clear(int i, int col) {
  assign(i, col, col == 0 ? static_cast<int>(kNone) : PAD_KEY_INVALID);
  if (col != 0 && g_mode != PAD_PC_MOUSE_OFF)
    assign_mouse(i, {});
}

void reset(int which) {  // 1 controller, 2 keyboard and mouse
  if (which == 1) {
    g_padCustom = false;
    pad_defaults(g_pad);
  } else {
    g_keyCustom = g_mouseCustom = false;
    for (int i = 0; i < kN; ++i) {
      g_key[i] = default_key(i);
      g_mouse[i] = default_mouse(i);
    }
  }
}

void begin_capture(int row, int col, double now) {
  g_cap = true;
  g_capRow = row;
  g_capCol = col;
  g_capArmed = false;
  g_capWait = {};
  g_capT = now;
}

bool any_key_down(int* first) {
  int n = 0;
  const bool* keys = SDL_GetKeyboardState(&n);
  if (keys == nullptr)
    return false;
  for (int k = 4; k < n; ++k)  // past SDL_SCANCODE_UNKNOWN and the reserved codes
    if (keys[k]) {
      if (first != nullptr)
        *first = k;
      return true;
    }
  return false;
}

// The keyboard cell's capture. A key is taken at once; the wheel and a mouse button with something else held make
// a chord; a mouse button, Shift, Ctrl or Alt on its own waits, since it may be what a chord holds.
// `key` gets a scancode or `mouse` an input; false: nothing yet.
bool capture_input(int* key, MouseBind* mouse) {
  const ImGuiIO& io = ImGui::GetIO();
  static constexpr int kButtonOf[] = {PAD_KEY_MOUSE_LEFT, PAD_KEY_MOUSE_RIGHT, PAD_KEY_MOUSE_MIDDLE, PAD_KEY_MOUSE_X1,
                                      PAD_KEY_MOUSE_X2};  // ImGui's order
  int n = 0;
  const bool* keys = SDL_GetKeyboardState(&n);
  u32 held = 0;
  int modifier = PAD_KEY_INVALID;
  for (const auto& k : key_prompt::kHeldKeys)
    for (const SDL_Scancode sc : {k.left, k.right})
      if (keys[sc]) {
        held |= k.held;
        modifier = sc;
      }
  for (int k = 4; k < n; ++k) {
    const bool isHeld = std::ranges::any_of(key_prompt::kHeldKeys, [k](const auto& h) { return h.left == k || h.right == k; });
    if (keys[k] && !isHeld) {
      *key = k;
      return true;
    }
  }
  MouseBind pressed;
  for (const auto& m : key_prompt::kMouseInputs)
    for (int b = 0; b < 5; ++b)
      if (kButtonOf[b] == m.input && io.MouseDown[b]) {
        held |= m.held;
        if (ImGui::IsMouseClicked(b))
          pressed = {m.input, m.held};
      }
  if (io.MouseWheel != 0.f) {
    *mouse = {io.MouseWheel > 0.f ? PAD_KEY_WHEEL_UP : PAD_KEY_WHEEL_DOWN, held};
    return true;
  }
  if (pressed.input != PAD_KEY_INVALID) {
    const u32 others = held & ~pressed.held;
    if (others != 0u) {
      *mouse = {pressed.input, others};
      return true;
    }
    g_capWait = {pressed.input, 0};
  } else if (modifier != PAD_KEY_INVALID && g_capWait.input == PAD_KEY_INVALID) {
    g_capWait = {modifier, 0};
  }
  if (held != 0u || g_capWait.input == PAD_KEY_INVALID)
    return false;
  if (g_capWait.input > 0)
    *key = g_capWait.input;
  else
    *mouse = g_capWait;
  return true;
}

// One frame of the capture. Returns true when it ended this frame (assigned or cancelled), with
// *changed set when a binding changed.
bool capture_step(const AuroraRecompMenu& m, double now, bool* changed) {
  *changed = false;
  if (!g_cap)
    return false;
  const s32 pad = PADScanNativeInput();
  int key = -1;
  const bool keyDown = any_key_down(&key);
  if (!g_capArmed) {
    if (pad < 0 && !keyDown && !ImGui::IsAnyMouseDown())
      g_capArmed = true;
    if (now - g_capT > 5.0) {
      g_cap = false;
      g_capEndT = now;
      return true;
    }
    return false;
  }
  auto end = [&] {
    g_cap = false;
    g_capEndT = now;
  };
  if (keyDown && key == SDL_SCANCODE_ESCAPE) {
    end();
    return true;
  }
  if (now - g_capT > 5.0) {
    end();
    return true;
  }
  if (g_capCol == 0) {
    if (keyDown) {  // a key while waiting for a controller button: cancel
      end();
      return true;
    }
    if (pad >= 0) {
      assign(g_capRow, 0, pad);
      *changed = true;
      g_flashRow = g_capRow, g_flashCol = 0, g_flashT = now;
      end();
      return true;
    }
  } else {
    if (pad >= 0) {
      end();
      return true;
    }
    MouseBind mouse;
    key = PAD_KEY_INVALID;
    if (!capture_input(&key, &mouse))
      return false;
    if (mouse.input != PAD_KEY_INVALID) {
      if (g_mode == PAD_PC_MOUSE_OFF && m.mouse != nullptr)  // choosing one of its buttons turns it on
        g_mode = *m.mouse = PAD_PC_MOUSE_BUTTONS;
      assign_mouse(g_capRow, mouse);
    } else {
      // Enter is always Pausa (pad.cpp: START in the stages, A in the menus, whatever the bindings), with
      // the key Pausa has: it goes to no other action.
      const bool enter = key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER;
      if (enter && kActions[g_capRow].btn != PAD_BUTTON_START) {
        end();
        return true;
      }
      assign(g_capRow, 1, key);
    }
    *changed = true;
    g_flashRow = g_capRow, g_flashCol = 1, g_flashT = now;
    end();
    return true;
  }
  return false;
}

// ---- Icons: the standard button art (assets/pak/menu/buttons/btn_*.png, tools/make_ctrl_glyphs.py) ----
ImU32 with_alpha(ImU32 c, float a) {
  const int al = static_cast<int>(((c >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(a, 0.f, 1.f));
  return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(al) << IM_COL32_A_SHIFT);
}

// Draws image `name` of height h centred at c; returns its width (0 while not loaded).
float art(ImDrawList* dl, const char* name, ImVec2 c, float h, float a, bool measure) {
  const Tex& t = image(name);
  if (t.state != 2 || t.h <= 0.f)
    return 0.f;
  const float w = h * t.w / t.h;
  if (!measure)
    dl->AddImage(t.id, ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f), ImVec2(0, 0),
                 ImVec2(1, 1), IM_COL32(255, 255, 255, static_cast<int>(255.f * std::clamp(a, 0.f, 1.f))));
  return w;
}

// A blank cap (btn_kb_blank / btn_pill_blank) stretched to fit `label`: both ends kept, the middle
// stretched, the label written in `ink`.
float capped(ImDrawList* dl, const char* blank, const std::string& label, ImU32 ink, float edge, ImVec2 c, float h,
             float kText, float yText, float a, bool measure, ImU32 tint = IM_COL32_WHITE) {
  const Tex& t = image(blank);
  if (t.state != 2 || t.h <= 0.f)
    return 0.f;
  const float k = h * kText;
  const float end = h * t.w / t.h * edge;  // one end, on screen
  const float w = std::max(h * t.w / t.h, text_w(label.c_str(), k) + end * 1.4f);
  if (measure)
    return w;
  const ImU32 col = with_alpha(tint, a);
  const float x0 = c.x - w * 0.5f, y0 = c.y - h * 0.5f, y1 = c.y + h * 0.5f;
  dl->AddImage(t.id, ImVec2(x0, y0), ImVec2(x0 + end, y1), ImVec2(0, 0), ImVec2(edge, 1), col);
  dl->AddImage(t.id, ImVec2(x0 + end, y0), ImVec2(x0 + w - end, y1), ImVec2(edge, 0), ImVec2(1 - edge, 1), col);
  dl->AddImage(t.id, ImVec2(x0 + w - end, y0), ImVec2(x0 + w, y1), ImVec2(1 - edge, 0), ImVec2(1, 1), col);
  text(dl, ImVec2(c.x - text_w(label.c_str(), k) * 0.5f, c.y + h * yText - mid_off(k)), k, with_alpha(ink, a),
       label.c_str(), false);
  return w;
}

float pad_icon(ImDrawList* dl, int style, u32 native, ImVec2 c, float h, float a, bool measure = false) {
  const char* n = pad_prompt::pad_art(style, native);
  const float k = style == 1 && native == SDL_GAMEPAD_BUTTON_WEST ? 0.8f : 1.f;
  const Tex& t = image(n);
  const bool wide = t.state == 2 && t.w > t.h * 1.3f;
  return art(dl, n, c, h * k * (wide ? 0.8f : 1.f), a, measure);
}

// The stick a movement / camera row is on (fixed on the controller).
float stick_icon(ImDrawList* dl, int style, int action, ImVec2 c, float h, float a) {
  const bool left = kActions[action].axis <= PAD_AXIS_LEFT_Y_NEG;
  const char* n = pad_prompt::stick_axis(style, left);
  return art(dl, n, c, h, a, false);
}

float key_icon(ImDrawList* dl, int sc, ImVec2 c, float h, float a, bool measure = false) {
  const auto lab = key_prompt::label(sc);
  const auto name = key_prompt::art(lab);
  if (!name.empty()) {
    if (const float w = art(dl, name.c_str(), c, h, a, measure); w > 0.f)
      return w;
  }
  const float kt = SDL_utf8strlen(lab.c_str()) <= 1 ? 1.f / 40.f : 1.f / 54.f;
  return capped(dl, "btn_kb_blank", lab, IM_COL32(16, 16, 22, 255), 0.3f, c, h, kt, -0.04f, a, measure);
}

// The keyboard cell of an action: its key and its mouse input, side by side within `room`. A chord with no art
// of its own is what is held and then the input. Returns the width, 0 with neither.
float keyboard_icons(ImDrawList* dl, int action, ImVec2 c, float h, float room, float a) {
  struct Part {
    int key;            // scancode, or 0:
    std::string mouse;  // a legend with art
    float gap;          // before it, in heights
  };
  std::vector<Part> parts;
  if (g_key[action] > 0)
    parts.push_back({g_key[action], {}, 0.f});
  if (const MouseBind& b = g_mouse[action]; g_mode != PAD_PC_MOUSE_OFF && b.input != PAD_KEY_INVALID) {
    const float gap = parts.empty() ? 0.f : 0.16f;
    const std::string whole = key_prompt::chord_label(b.input, b.held);
    if (image(key_prompt::art(whole).c_str()).state == 2) {
      parts.push_back({0, whole, gap});
    } else {
      const size_t first = parts.size();
      for (const auto& k : key_prompt::kHeldKeys)
        if ((b.held & k.held) != 0u)
          parts.push_back({k.left, {}, 0.f});
      for (const auto& m : key_prompt::kMouseInputs)
        if ((b.held & m.held) != 0u)
          parts.push_back({0, m.label, 0.f});
      parts.push_back({0, key_prompt::mouse_label(b.input), 0.f});
      parts[first].gap = gap;
    }
  }
  const auto draw = [&](const Part& p, ImVec2 at, float ph, bool measure) {
    return p.key > 0 ? key_icon(dl, p.key, at, ph, a, measure)
                     : art(dl, key_prompt::art(p.mouse).c_str(), at, ph, a, measure);
  };
  const auto total = [&](float ph) {
    float w = 0.f;
    for (const Part& p : parts)
      w += p.gap * ph + draw(p, c, ph, true);
    return w;
  };
  float w = total(h);
  if (w > room) {
    h *= room / w;
    w = total(h);
  }
  float x = c.x - w * 0.5f;
  for (const Part& p : parts) {
    const float pw = draw(p, c, h, true);
    x += p.gap * h;
    draw(p, ImVec2(x + pw * 0.5f, c.y), h, false);
    x += pw;
  }
  return w;
}

}  // namespace ctl

extern "C" void aurora_controls_apply(const AuroraRecompMenu* menu) { ctl::load_menu(*menu); }

// Again after the game's PADInit (it resets the keyboard bindings).
extern "C" void aurora_controls_reapply() {
  if (ctl::g_loaded)
    ctl::apply();
}
