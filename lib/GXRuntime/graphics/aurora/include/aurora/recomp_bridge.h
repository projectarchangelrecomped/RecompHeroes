#pragma once

#include <cstdint>

// Structs shared by the game runtime (runtime/src) and the PC menu (lib/pc_menu.cpp): one definition,
// both sides include this header (they used to keep copies of each layout).

// Otros > Modificadores > After-image (runtime afterimage_moves.cpp). Texts: Spanish, the keys of the translations.
extern "C" struct AuroraAfterImageMove {
  const char* name;
  int* on;
  int* type;       // 0 as at the top of the page, 1 follows, 2 stays
  int* glow;       // the same, 1 no, 2 yes; null: always as at the top
  int* min_speed;  // null: it does not depend on the speed
};
extern "C" struct AuroraAfterImageLook {
  int* glow;  // 0 no, 1 yes
  int *copies, *frames_apart, *whole_at, *fade_ms;
  int *newest, *oldest;  // two each: opacity without glow, brightness with it, percent
  int* own_colour;       // 0 that of each character, 1 rgb
  int* rgb;              // three, 0 to 255
};
extern "C" struct AuroraAfterImages {
  bool* on;
  int* type;                      // 0 follows, 1 stays
  AuroraAfterImageLook looks[2];  // of each type
  int move_count;                 // those of the Speed characters, for the four at once
  AuroraAfterImageMove (*move)(int index);
  // debugHeroes; null in the game: the moves of each character, by the game's own number.
  int (*count_of)(int character);
  AuroraAfterImageMove (*move_of)(int character, int index);
  // The live view: asks for a character (-1: the Speed one of the stage) doing one of its moves (-1: running, with the
  // after-images of `type`) in the next frame of the game, in that part of its picture (0 to 1), `shape` times as wide as
  // high on screen, as it is set.
  // Whether it is there already: only the characters of the stage can be shown.
  int (*view)(int character, int index, int type, float left, float top, float right, float bottom, float shape);
};

// Recomp options bridge (filled by the game runtime; layout shared with runtime/src/core/settings.cpp).
extern "C" struct AuroraRecompMenu {
  int* aspect;            // 0 4:3, 1 16:9, 2 auto
  float* internal_scale;  // 0 native, < 0 fraction of native, else multiple of 640x480
  bool* model_shine;
  bool* texture_smooth;
  unsigned* anisotropy;
  int* antialiasing;          // 0 off, 1 FXAA, 2 SMAA
  int* video_format;          // 16:9: videos 0 4:3 (original), 1 16:9 (stretched), 2 10:7 (own aspect)
  bool* show_fps;
  bool* fullscreen;
  bool* hud_wide;
  int* vsync;  // 0 on, 1 off, 2 fast
  int* volume;        // 0..100
  int* language;      // game language 0 en, 1 de, 2 fr, 3 es, 4 it (applies on restart)
  int* button_style;  // 0 auto, 1 GameCube, 2 Xbox, 3 PlayStation, 4 Switch
  int* music_volume;  // 0..100 per category (multiplied by the master volume)
  int* sfx_volume;
  int* voice_volume;
  int* video_volume;  // videos: one track with music and voices
  bool* mute_unfocused;  // no sound at all while the window does not have the focus
  int* hud_filter;  // 0 original, 1 bilinear, 2 scale2x
  void (*apply)();
  void (*save)();
  bool* mods;  // load mods\ at all (applies on restart)
  int (*mod_count)();  // folders of mods\ (also the disabled ones)
  const char* (*mod_name)(int);
  const char* (*mod_desc)(int);
  int (*mod_get)(int);
  void (*mod_set)(int, int);
  int (*mods_restart)();  // a change only applies when the game starts again
  bool* hd_font;          // game texts redrawn with the HD font (Nunito)
  int* renderer;          // AuroraBackend (0 auto, 2 D3D12, 1 D3D11, 4 Vulkan); applies on restart
  bool* nitpick_team_select;  // Nitpicks (original-game quirks, off = original): team select parts
  int* subtitle_bg;           // band behind the subtitles: 0 none, 1 translucent, 2 black
  int* subtitle_size;         // subtitle size, percent (50..100)
  bool* nitpick_ring_lod;     // Nitpick: rings keep the full model far away (no low-poly ring)
  int* frame_rate;            // presents per second: 60 original, more = frame interpolation
  bool* pad_led;              // controller light bar in the team's colours
  bool* skip_intro;           // Otros: boot past the logos and PRESS START, the save loaded, to the main menu
  bool* menus_4x3;            // 16:9: menus (outside levels) in 4:3 with side bars; video_format = videos
  int* hud_layout;            // HUD mode 0 4:3, 1 16:10, 2 16:9 (replaces the hud_wide choice); null = hud_wide
  bool* two_player_60;        // Otros: 2P split screen at 60 FPS; null = hidden
  char* controls_pad;         // Controles: controller remap "id=name|..." (1024 bytes), empty = defaults; null = hidden
  char* controls_keys;        // Controles: keyboard remap, same form
  char* controls_mouse;       // Controles: mouse buttons and wheel, "id=wheelup|...", same form
  char* controls_mouse_pc;    // the same in the PC release's types (mouse)
  int* deadzone_left;         // Controles: left stick dead zone, percent 0..50 (radial), -1 = original; null = hidden
  int* deadzone_right;        // Controles: right (C) stick dead zone, same
  bool* invert_camera_x;      // Controles: camera (right / C stick and its keys) left-right inverted; null = hidden
  bool* invert_camera_y;      // Controles: camera up-down inverted
  int* mouse;                 // Controles: PAD_PC_MOUSE_*; null = hidden
  int* mouse_sensitivity;     // Controles: percent, 10..300
  bool* main_menu_exit;       // Otros: EXIT card in the game's main menu (runtime main_menu_exit.cpp)
  bool* hold_b_skip_cutscene;  // Otros: holding Back skips in-stage cutscenes (cutscene_skip.cpp)
  bool* pause_modern;          // Otros: pause menu, A chooses, START / Back close it (pause_options.cpp)
  bool* pause_info_panel;      // Otros: pause menu progress info panel (pause_info.cpp)
  bool* skip_ending_credits;   // Otros: START skips the ending videos and credits
  bool* nitpick_team_blast_homing;  // Otros: Homing Attack can target Team Blast capsules
  int* team_blast_audio;  // Otros: what sounds in a Team Blast: 0 its song, 1 its song and the stage's music, 2 the stage's music
  bool* menu_keep_bgm;  // Otros: music in Options and Save Files, as the PC release (runtime menu_bgm.cpp)
  bool* nitpick_team_blast_gate;  // Otros: formation gates do nothing during a Team Blast (no softlock)
  bool* chao_voices;              // Otros: the special stage Chao ship voices are audible
  bool* spanish_challenge_title;  // Otros: Challenge's title is seen in Spanish (runtime challenge_title.cpp)
  bool* challenge_cheese;         // Otros: Cheese is with Cream in Challenge (runtime challenge_cheese.cpp)
  bool* jp_mouths;  // Otros > JP Disc settings (runtime japanese.cpp): mouths of the scenes drawn by the game
  bool* jp_logo;    // title logo
  bool* jp_voices;  // short voices
  bool* cheat_f4;   // Otros > Trucos (debugHeroes): F4 free camera
  bool* cheat_f12;  // F12 full Team Blast
  bool* cheat_f5;   // F5 instant win
  bool* cheat_f10;  // F10 hide HUD
  int* metal_shine;   // Otros > Arreglos: metal and glass reflections, 0 off, 1 full, 2 half (runtime metal_shine.cpp)
  bool* full_speed_moveset;  // Otros > Modificadores: Amy and Espio full Speed moveset (runtime moveset.cpp)
  bool* uncapped_combo;  // Otros > Modificadores: chains of more than 5 enemies are worth more (runtime uncapped_combo.cpp)
  const struct AuroraAfterImages* after_images;  // Otros > Modificadores: a page of its own; null = hidden
  bool* jump_tricks;  // Otros > Modificadores: a trick when jumping out of the ground action (runtime moveset.cpp)
  bool* pal60_speed;  // Otros > Modificadores: PAL EUR 60 Hz behaviour, gameplay 120 %, menus normal (runtime hle.cpp)
  int* rumble_strength;  // Controles: rumble strength, percent (0 = off)
  bool* cheat_rings999;  // Otros > Trucos: always 999 rings
  bool* cheat_maxlevel;  // the player's characters always at level 3
  bool* cheat_moonjump;  // moon jump (A held in the air)
  bool* cheat_flyinf;    // endless flight
  bool* cheat_spboost;   // endless boost in the special stages
  bool* cheat_sptime;    // the special stages' clock does not run
  bool* cheat_keepkey;   // a hit or a lost life does not take the Special Stage key away
  bool* retroachievements;  // Logros: RetroAchievements on (runtime retroachievements.cpp); null = the tab hidden
  int* ach_popup;           // Logros: unlock popup 0 full, 1 reduced, 2 minimal, 3 none
  int* ach_volume;          // Logros: the popup's sounds, percent
};

// Art of the PC menu, provided by the game runtime (runtime/src/menus/menu_assets.cpp; layout shared with
// it). The menu asks once per image and uploads it at once; pixels are RGBA8, straight alpha.
extern "C" struct AuroraMenuImage {
  const uint8_t* rgba;
  uint32_t width, height;
};
// One glyph of the game's subtitle font (font/a_euascii_0..2.png): its box on the stacked sheets,
// in 1x sheet pixels (the three 256x256 sheets one under the other). sheet < 0: no glyph.
extern "C" struct AuroraMenuGlyph {
  int16_t sheet;
  uint16_t x0, x1;  // x1 exclusive; the advance is x1 - x0
  uint16_t y0;      // top of the glyph's 26-pixel row (its first line holds the sheet's markers)
};
extern "C" struct AuroraMenuAlpha {
  const uint8_t* alpha;  // a byte a texel, of white
  uint32_t w, h;
};
extern "C" struct AuroraMenuFont {
  AuroraMenuAlpha atlas[2];  // the stacked sheets at 4x and 2x
  int scale[2];              // 4, 2
  AuroraMenuGlyph glyphs[256];  // by cp1252 code
  float top, bottom;   // rows of a 26-pixel row the game shows (2 .. 23.5)
  float cap, base;     // cap top and baseline rows (from the 'H')
};
// One line in the HD lettering: white coverage (a byte a px, w x h), the pen's start (x) and the
// capitals' top (row) in it, and the line's advance (px).
extern "C" struct AuroraMenuMask {
  const uint8_t* alpha;
  uint32_t w, h;
  float pen_x, cap_top, adv;
};
extern "C" struct AuroraMenuAssets {
  // By name: "title_card", "background_standard", "background_standard_4_3".
  bool (*image)(const char* name, AuroraMenuImage* out);
  // A word in the game's title font (white, blue border): lang 0 en .. 4 it, id ("title",
  // "sec_display", ...), text UTF-8. Words of one size share one line height (cropped sideways only).
  bool (*word)(int lang, const char* id, const char* utf8, AuroraMenuImage* out);
  // The subtitle font; hd: the HD font setting's redraw (Nunito) when available.
  bool (*font)(bool hd, AuroraMenuFont* out);
  // The HUD filter's scale2x (gxcore upscale_ui_4x) of w x h RGBA into out4x (4w x 4h, the caller's).
  void (*upscale_ui)(const uint8_t* rgba, uint32_t w, uint32_t h, uint8_t* out4x);
  // A line of UTF-8 text in the HD lettering (fonts/ArchangelFont.ttf), its capitals cap px high, track px
  // more between letters, at the screen's pixels. The bytes stay valid for the process (kept by text,
  // size and track).
  bool (*hd_line)(const char* utf8, float cap, float track, AuroraMenuMask* out);
};

// 2P panel / Co-op menu: the devices, published every frame by the game runtime (runtime/src/controls/coop.cpp;
// layout shared with it). Controllers by connection order.
extern "C" struct AuroraCoopState {
  bool panel;            // the game's 2P mode list is on screen
  int32_t pads;          // connected controllers (up to 4)
  uint32_t pad_id[4];    // SDL joystick instance id
  int32_t pad_port[4];   // port it drives, -1 none
  int32_t pad_type[4];   // PADControllerType
  int32_t kb_port;       // port the keyboard drives, -1 none
  int32_t start_key;     // SDL scancode of the keyboard's START (0: unknown)
};

// Achievements screen (EXTRA > Achievements): RetroAchievements, casual only, from the game runtime
// (runtime/src/achievements/retroachievements.cpp; layout shared with it). Strings UTF-8. Any thread.
extern "C" struct AuroraAchStatus {
  int32_t state;  // 0 signed out, 1 signing in, 2 loading the set, 3 ready, 4 error, 5 game not on RA, 6 RA off (PC Settings)
  int32_t count;  // achievements in the list
  uint32_t unlocked, total, points, points_total;
  uint32_t serial;  // changes whenever the list changes
  char msg[192];    // server / network error text
  char user[64], game[128];
  uint32_t user_points;  // the account's casual (softcore) points
};
extern "C" struct AuroraAchItem {
  uint32_t id, points;
  int32_t unlocked;
  float percent;  // measured progress 0..100, < 0 none
  char title[128], desc[384], progress[32];
  char when[32];     // unlock date on this memory card (else the account's), local time
  int32_t has_shot;  // a screenshot of the unlock exists
  float rarity;      // % of the set's players who have it (casual), < 0 unknown
};
// What each value of a setting looks like (Opciones PC > Triangle). Render thread.
extern "C" struct AuroraPreviewApi {
  int (*values)(const char* key, int* out, int max);  // values with a picture or clip, ascending; -1: not known yet
  // The value's picture now (a clip: its current frame, the same in every value). fresh: new pixels since the last call.
  // False: still loading. A null image: it cannot be read.
  bool (*frame)(const char* key, int value, AuroraMenuImage* out, bool* fresh);
  void (*close)();
};
extern "C" struct AuroraAchApi {
  void (*status)(AuroraAchStatus* out);
  bool (*item)(int32_t index, AuroraAchItem* out);
  bool (*badge)(uint32_t id, bool locked, AuroraMenuImage* out);  // blocking (the menu's loader thread)
  void (*login)(const char* user, const char* password);
  void (*logout)();
  void (*shot)(const uint8_t* rgba, uint32_t w, uint32_t h, uint32_t id);  // an unlock's frame (worker thread)
  bool (*photo)(uint32_t id, AuroraMenuImage* out);                        // its thumbnail (blocking)
  bool (*photo_full)(uint32_t id, AuroraMenuImage* out);                   // the whole frame (blocking)
  bool (*avatar)(AuroraMenuImage* out);                                     // the account's picture (blocking)
};

// In-stage pause menu progress info panel (runtime/src/menus/pause_info.cpp; layout shared with Aurora).
extern "C" struct AuroraPauseInfo {
  bool visible;
  int32_t stage_id;
  int32_t team_id;          // 0=Sonic, 1=Dark, 2=Rose, 3=Chaotix, -1=unknown
  int32_t mission;          // 0=Normal, 1=Extra, 2=Super Hard
  bool is_story;            // MODESWITCH +0x27 != 0 (Story Mode)
  int32_t best_rank;        // 0=none, 1=E, 2=D, 3=C, 4=B, 5=A, -1=N/A
  int32_t score;
  int32_t time_min;
  int32_t time_sec;
  int32_t target_kind;      // 0=none, 1=score, 2=time
  int32_t target_score;     // A-Rank score target (target_kind==1)
  int32_t target_time_min;  // A-Rank time min (target_kind==2)
  int32_t target_time_sec;  // A-Rank time sec (target_kind==2)
  uint8_t emeralds_mask;    // bit 0..6 for Chaos Emeralds 1..7
  int32_t emblems;          // 0..120
  int32_t a_ranks;          // 0..141
};
