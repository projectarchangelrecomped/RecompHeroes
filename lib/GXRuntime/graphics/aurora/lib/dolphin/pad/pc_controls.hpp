#pragma once
// Controls of the 2004 PC release (Controles > PC keys / Mouse): its keys and its mouse, read into the
// keyboard's port by PADRead (pad.cpp). Notas: docs/notas_codigo.md#pc_controls
#include <dolphin/pad.h>

namespace aurora::pc_controls {

// The PC release's one-player keys (its two sets at once) instead of the player's own.
bool keys_on() noexcept;
void add_keys(PADStatus& status, const bool* keys, int numKeys) noexcept;

// The mouse, in this order: begin_read once per PADRead, then one of the others for the keyboard's port.
enum class Context {
  Idle,   // nobody's, or the pause menu (it reads the mouse itself) or the PC menu
  Menus,  // the menus outside the stages
  Stage,
};
void begin_read() noexcept;
void add_mouse(PADStatus& status, Context context) noexcept;
void end_read(Context context) noexcept;  // the context of the port that had the keyboard

} // namespace aurora::pc_controls
