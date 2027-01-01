# Custom images (`customreplacements/`)

Put a PNG in `customreplacements/`, next to the game's executable, and it is shown instead of the one this port adds. The game makes the folder the first time it runs.

It only works with **the images this port adds**: button icons, the PC Settings title and logo, the menu backgrounds and the achievements screen. The game's own textures, and the HD words that stand for them, are not in it: use a texture mod in `mods/` for those.

## How

1. Find the image and its name in the [tables below](#images).
2. Save yours as PNG with **the same folder and the same name**:

   | Ours | Yours |
   |---|---|
   | `assets/pak/settings_logo_hd.png` | `customreplacements/settings_logo_hd.png` |
   | `assets/pak/menu/title_card.png` | `customreplacements/menu/title_card.png` |
   | `assets/pak/menu/buttons/btn_xb_a.png` | `customreplacements/menu/buttons/btn_xb_a.png` |

3. Start the game again: the folder is read when it starts.

## Rules

- **PNG only**, with or without transparency.
- **The same shape as ours.** Any size does, up to 4096x4096 and 64 MB: it is fitted to the size of ours, so a bigger one does not look sharper.
- Each button has a single image, used in the menus and in the stages.
- `tab_box.png`, `scroll_bar.png` and `scroll_handle.png` are stretched to the place they fill, and the tabs at the sides show the box darker.
- Colour profiles in the file are ignored.
- Capital letters in names do not matter.
- Copy what is inside `assets/pak`, not a folder inside another: `customreplacements/customreplacements/` is not read.
- An image here wins over the ones in `mods/`.
- `ach_font.png` and `kim_text.png` are sheets of letters and cannot be replaced.
- The `custom/` folder of old versions is not read.

## It does not show

Open `SonicHeroes.log`, next to the game, and look for `customreplacements`. It names each file that is not used and says why: another name, not the same shape, damaged, too big. Our image is shown meanwhile, and the game goes on.

## Images

There are 402.

[PC Settings](#pc-settings) · [Menus](#menus) · [Xbox buttons](#xbox-buttons) · [PlayStation buttons](#playstation-buttons) · [Switch buttons](#switch-buttons) · [GameCube buttons](#gamecube-buttons) · [D-pad](#d-pad) · [Extra buttons and controllers](#extra-buttons-and-controllers) · [Letters and numbers](#letters-and-numbers) · [Mouse](#mouse) · [Other keys](#other-keys) · [Numpad](#numpad) · [F keys](#f-keys) · [Symbols and accented letters](#symbols-and-accented-letters) · [Rare keys](#rare-keys)

### PC Settings

9 images. Folder: `customreplacements/`

| Image | Name | Size | Where it is |
|:---:|---|---|---|
| <img src="../assets/pak/settings_logo_hd.png" width="64"> | **settings_logo_hd.png** | 500x500 | Logo of PC Settings in the Options menu |
| <img src="../assets/pak/pc_settings_icon.png" width="64"> | **pc_settings_icon.png** | 160x160 | Small copy of that logo. Replace `settings_logo_hd.png` instead |
| <img src="../assets/pak/pc_settings_title.png" width="209"> | **pc_settings_title.png** | 209x32 | Title of PC Settings in the Options menu |
| <img src="../assets/pak/pc_settings_title_hd.png" width="300"> | **pc_settings_title_hd.png** | 836x128 | The same title with the HD font, in English |
| <img src="../assets/pak/pc_settings_title_hd_es.png" width="300"> | **pc_settings_title_hd_es.png** | 852x132 | In Spanish |
| <img src="../assets/pak/pc_settings_title_hd_de.png" width="300"> | **pc_settings_title_hd_de.png** | 1188x132 | In German |
| <img src="../assets/pak/pc_settings_title_hd_fr.png" width="300"> | **pc_settings_title_hd_fr.png** | 772x132 | In French |
| <img src="../assets/pak/pc_settings_title_hd_it.png" width="300"> | **pc_settings_title_hd_it.png** | 724x132 | In Italian |
| <img src="../assets/pak/icon.png" width="64"> | **icon.png** | 256x256 | Window icon on Linux, and the grey logo while a Compare picture loads |

### Menus

12 images. Folder: `customreplacements/menu/`

| Image | Name | Size | Where it is |
|:---:|---|---|---|
| <img src="../assets/pak/menu/background_standard.png" width="160"> | **background_standard.png** | 1920x1080 | Background of the menus, partly see-through |
| <img src="../assets/pak/menu/background_standard_4_3.png" width="120"> | **background_standard_4_3.png** | 640x480 | The same in 4:3 |
| <img src="../assets/pak/menu/title_card.png" width="300"> | **title_card.png** | 965x113 | Yellow band behind the title |
| <img src="../assets/pak/menu/tab_box.png" width="300"> | **tab_box.png** | 1120x112 | Red box of the tabs |
| <img src="../assets/pak/menu/scroll_bar.png" width="9"> | **scroll_bar.png** | 104x1068 | Scroll bar |
| <img src="../assets/pak/menu/scroll_handle.png" width="30"> | **scroll_handle.png** | 88x264 | The part of the scroll bar that moves |
| <img src="../assets/pak/menu/recomp_logo.png" width="153"> | **recomp_logo.png** | 960x565 | Logo on the quit screen |
| <img src="../assets/pak/menu/ra_icon.png" width="163"> | **ra_icon.png** | 256x141 | RetroAchievements logo |
| <img src="../assets/pak/menu/ra_retro.png" width="268"> | **ra_retro.png** | 498x167 | The word "Retro", on 1440p and bigger screens |
| <img src="../assets/pak/menu/ra_retro_px.png" width="140"> | **ra_retro_px.png** | 140x48 | The same, up to 1080p |
| <img src="../assets/pak/menu/ra_ach.png" width="300"> | **ra_ach.png** | 1296x170 | The word "Achievements", on 1440p and bigger screens |
| <img src="../assets/pak/menu/ra_ach_px.png" width="300"> | **ra_ach_px.png** | 366x49 | The same, up to 1080p |

### Xbox buttons

14 images. Folder: `customreplacements/menu/buttons/`

128x128. `LB`, `RB`, `LT` and `RT` are 200x120.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_xb_a.png" width="40"> | **btn_xb_a.png** | <img src="../assets/pak/menu/buttons/btn_xb_b.png" width="40"> | **btn_xb_b.png** |
| <img src="../assets/pak/menu/buttons/btn_xb_x.png" width="40"> | **btn_xb_x.png** | <img src="../assets/pak/menu/buttons/btn_xb_y.png" width="40"> | **btn_xb_y.png** |
| <img src="../assets/pak/menu/buttons/btn_xb_lb.png" width="67"> | **btn_xb_lb.png** | <img src="../assets/pak/menu/buttons/btn_xb_rb.png" width="67"> | **btn_xb_rb.png** |
| <img src="../assets/pak/menu/buttons/btn_xb_lt.png" width="67"> | **btn_xb_lt.png** | <img src="../assets/pak/menu/buttons/btn_xb_rt.png" width="67"> | **btn_xb_rt.png** |
| <img src="../assets/pak/menu/buttons/btn_xb_ls.png" width="40"> | **btn_xb_ls.png** | <img src="../assets/pak/menu/buttons/btn_xb_rs.png" width="40"> | **btn_xb_rs.png** |
| <img src="../assets/pak/menu/buttons/btn_xb_l3.png" width="40"> | **btn_xb_l3.png** | <img src="../assets/pak/menu/buttons/btn_xb_r3.png" width="40"> | **btn_xb_r3.png** |
| <img src="../assets/pak/menu/buttons/btn_xb_view.png" width="40"> | **btn_xb_view.png** | <img src="../assets/pak/menu/buttons/btn_xb_menu.png" width="40"> | **btn_xb_menu.png** |

### PlayStation buttons

14 images. Folder: `customreplacements/menu/buttons/`

128x128. `L1`, `R1`, `L2` and `R2` are 200x120.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_ps_cross.png" width="40"> | **btn_ps_cross.png** | <img src="../assets/pak/menu/buttons/btn_ps_circle.png" width="40"> | **btn_ps_circle.png** |
| <img src="../assets/pak/menu/buttons/btn_ps_square.png" width="40"> | **btn_ps_square.png** | <img src="../assets/pak/menu/buttons/btn_ps_triangle.png" width="40"> | **btn_ps_triangle.png** |
| <img src="../assets/pak/menu/buttons/btn_ps_l1.png" width="67"> | **btn_ps_l1.png** | <img src="../assets/pak/menu/buttons/btn_ps_r1.png" width="67"> | **btn_ps_r1.png** |
| <img src="../assets/pak/menu/buttons/btn_ps_l2.png" width="67"> | **btn_ps_l2.png** | <img src="../assets/pak/menu/buttons/btn_ps_r2.png" width="67"> | **btn_ps_r2.png** |
| <img src="../assets/pak/menu/buttons/btn_ps_ls.png" width="40"> | **btn_ps_ls.png** | <img src="../assets/pak/menu/buttons/btn_ps_rs.png" width="40"> | **btn_ps_rs.png** |
| <img src="../assets/pak/menu/buttons/btn_ps_l3.png" width="40"> | **btn_ps_l3.png** | <img src="../assets/pak/menu/buttons/btn_ps_r3.png" width="40"> | **btn_ps_r3.png** |
| <img src="../assets/pak/menu/buttons/btn_ps_share.png" width="40"> | **btn_ps_share.png** | <img src="../assets/pak/menu/buttons/btn_ps_options.png" width="40"> | **btn_ps_options.png** |

### Switch buttons

10 images. Folder: `customreplacements/menu/buttons/`

128x128. `L` and `R` are 144x120, `ZL` and `ZR` are 154x120. The sticks are the Xbox ones.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_sw_a.png" width="40"> | **btn_sw_a.png** | <img src="../assets/pak/menu/buttons/btn_sw_b.png" width="40"> | **btn_sw_b.png** |
| <img src="../assets/pak/menu/buttons/btn_sw_x.png" width="40"> | **btn_sw_x.png** | <img src="../assets/pak/menu/buttons/btn_sw_y.png" width="40"> | **btn_sw_y.png** |
| <img src="../assets/pak/menu/buttons/btn_sw_l.png" width="48"> | **btn_sw_l.png** | <img src="../assets/pak/menu/buttons/btn_sw_r.png" width="48"> | **btn_sw_r.png** |
| <img src="../assets/pak/menu/buttons/btn_sw_zl.png" width="51"> | **btn_sw_zl.png** | <img src="../assets/pak/menu/buttons/btn_sw_zr.png" width="51"> | **btn_sw_zr.png** |
| <img src="../assets/pak/menu/buttons/btn_sw_minus.png" width="40"> | **btn_sw_minus.png** | <img src="../assets/pak/menu/buttons/btn_sw_plus.png" width="40"> | **btn_sw_plus.png** |

### GameCube buttons

14 images. Folder: `customreplacements/menu/buttons/`

128x128. `L`, `R` and `Z` are 200x120. Used in the menus only: stages show the buttons of the original game.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_gc_a.png" width="40"> | **btn_gc_a.png** | <img src="../assets/pak/menu/buttons/btn_gc_b.png" width="40"> | **btn_gc_b.png** |
| <img src="../assets/pak/menu/buttons/btn_gc_x.png" width="40"> | **btn_gc_x.png** | <img src="../assets/pak/menu/buttons/btn_gc_y.png" width="40"> | **btn_gc_y.png** |
| <img src="../assets/pak/menu/buttons/btn_gc_l.png" width="67"> | **btn_gc_l.png** | <img src="../assets/pak/menu/buttons/btn_gc_r.png" width="67"> | **btn_gc_r.png** |
| <img src="../assets/pak/menu/buttons/btn_gc_z.png" width="67"> | **btn_gc_z.png** | <img src="../assets/pak/menu/buttons/btn_gc_start.png" width="40"> | **btn_gc_start.png** |
| <img src="../assets/pak/menu/buttons/btn_gc_stick.png" width="40"> | **btn_gc_stick.png** | <img src="../assets/pak/menu/buttons/btn_gc_cstick.png" width="40"> | **btn_gc_cstick.png** |
| <img src="../assets/pak/menu/buttons/btn_gc_dpad_up.png" width="40"> | **btn_gc_dpad_up.png** | <img src="../assets/pak/menu/buttons/btn_gc_dpad_down.png" width="40"> | **btn_gc_dpad_down.png** |
| <img src="../assets/pak/menu/buttons/btn_gc_dpad_left.png" width="40"> | **btn_gc_dpad_left.png** | <img src="../assets/pak/menu/buttons/btn_gc_dpad_right.png" width="40"> | **btn_gc_dpad_right.png** |

### D-pad

4 images. Folder: `customreplacements/menu/buttons/`

128x128. Used with Xbox, PlayStation and Switch buttons.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_dpad_up.png" width="40"> | **btn_dpad_up.png** | <img src="../assets/pak/menu/buttons/btn_dpad_down.png" width="40"> | **btn_dpad_down.png** |
| <img src="../assets/pak/menu/buttons/btn_dpad_left.png" width="40"> | **btn_dpad_left.png** | <img src="../assets/pak/menu/buttons/btn_dpad_right.png" width="40"> | **btn_dpad_right.png** |

### Extra buttons and controllers

17 images. Folder: `customreplacements/menu/buttons/`

| Image | Name | Size | Where it is |
|:---:|---|---|---|
| <img src="../assets/pak/menu/buttons/btn_aux_m1.png" width="40"> | **btn_aux_m1.png** | 128x128 | Share, microphone or capture button |
| <img src="../assets/pak/menu/buttons/btn_aux_m2.png" width="40"> | **btn_aux_m2.png** | 128x128 | Other extra button |
| <img src="../assets/pak/menu/buttons/btn_aux_m3.png" width="40"> | **btn_aux_m3.png** | 128x128 | Other extra button |
| <img src="../assets/pak/menu/buttons/btn_aux_m4.png" width="40"> | **btn_aux_m4.png** | 128x128 | Other extra button |
| <img src="../assets/pak/menu/buttons/btn_aux_m5.png" width="40"> | **btn_aux_m5.png** | 128x128 | Other extra button |
| <img src="../assets/pak/menu/buttons/btn_aux_m6.png" width="40"> | **btn_aux_m6.png** | 128x128 | Other extra button |
| <img src="../assets/pak/menu/buttons/btn_aux_p1.png" width="40"> | **btn_aux_p1.png** | 128x128 | Right back paddle |
| <img src="../assets/pak/menu/buttons/btn_aux_p2.png" width="40"> | **btn_aux_p2.png** | 128x128 | Left back paddle |
| <img src="../assets/pak/menu/buttons/btn_aux_p3.png" width="40"> | **btn_aux_p3.png** | 128x128 | Second right back paddle |
| <img src="../assets/pak/menu/buttons/btn_aux_p4.png" width="40"> | **btn_aux_p4.png** | 128x128 | Second left back paddle |
| <img src="../assets/pak/menu/buttons/btn_aux_touch.png" width="40"> | **btn_aux_touch.png** | 128x128 | Touchpad |
| <img src="../assets/pak/menu/buttons/btn_aux_none.png" width="40"> | **btn_aux_none.png** | 128x128 | No button set |
| <img src="../assets/pak/menu/buttons/btn_pad_1.png" width="56"> | **btn_pad_1.png** | 180x128 | Controller 1, in the 2 player menu |
| <img src="../assets/pak/menu/buttons/btn_pad_2.png" width="56"> | **btn_pad_2.png** | 180x128 | Controller 2, in the 2 player menu |
| <img src="../assets/pak/menu/buttons/btn_pad_3.png" width="56"> | **btn_pad_3.png** | 180x128 | Controller 3, in the 2 player menu |
| <img src="../assets/pak/menu/buttons/btn_pad_4.png" width="56"> | **btn_pad_4.png** | 180x128 | Controller 4, in the 2 player menu |
| <img src="../assets/pak/menu/buttons/btn_keyboard.png" width="69"> | **btn_keyboard.png** | 192x112 | Keyboard, in the 2 player menu |

### Letters and numbers

36 images. Folder: `customreplacements/menu/buttons/`

128x128.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_kb_hud_a.png" width="40"> | **btn_kb_hud_a.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_b.png" width="40"> | **btn_kb_hud_b.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_c.png" width="40"> | **btn_kb_hud_c.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_d.png" width="40"> | **btn_kb_hud_d.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_e.png" width="40"> | **btn_kb_hud_e.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f.png" width="40"> | **btn_kb_hud_f.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_g.png" width="40"> | **btn_kb_hud_g.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_h.png" width="40"> | **btn_kb_hud_h.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_i.png" width="40"> | **btn_kb_hud_i.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_j.png" width="40"> | **btn_kb_hud_j.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_k.png" width="40"> | **btn_kb_hud_k.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_l.png" width="40"> | **btn_kb_hud_l.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_m.png" width="40"> | **btn_kb_hud_m.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_n.png" width="40"> | **btn_kb_hud_n.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_o.png" width="40"> | **btn_kb_hud_o.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_p.png" width="40"> | **btn_kb_hud_p.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_q.png" width="40"> | **btn_kb_hud_q.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_r.png" width="40"> | **btn_kb_hud_r.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_s.png" width="40"> | **btn_kb_hud_s.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_t.png" width="40"> | **btn_kb_hud_t.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u.png" width="40"> | **btn_kb_hud_u.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_v.png" width="40"> | **btn_kb_hud_v.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_w.png" width="40"> | **btn_kb_hud_w.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_x.png" width="40"> | **btn_kb_hud_x.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_y.png" width="40"> | **btn_kb_hud_y.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_z.png" width="40"> | **btn_kb_hud_z.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_0.png" width="40"> | **btn_kb_hud_0.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_1.png" width="40"> | **btn_kb_hud_1.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_2.png" width="40"> | **btn_kb_hud_2.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_3.png" width="40"> | **btn_kb_hud_3.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_4.png" width="40"> | **btn_kb_hud_4.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_5.png" width="40"> | **btn_kb_hud_5.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_6.png" width="40"> | **btn_kb_hud_6.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_7.png" width="40"> | **btn_kb_hud_7.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_8.png" width="40"> | **btn_kb_hud_8.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_9.png" width="40"> | **btn_kb_hud_9.png** |

### Mouse

7 images. Folder: `customreplacements/menu/buttons/`

128x128.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_kb_hud_lmb.png" width="40"> | **btn_kb_hud_lmb.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_rmb.png" width="40"> | **btn_kb_hud_rmb.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_mmb.png" width="40"> | **btn_kb_hud_mmb.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_mb4.png" width="40"> | **btn_kb_hud_mb4.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_mb5.png" width="40"> | **btn_kb_hud_mb5.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_wheelup.png" width="40"> | **btn_kb_hud_wheelup.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_wheeldown.png" width="40"> | **btn_kb_hud_wheeldown.png** |  |  |

### Other keys

30 images. Folder: `customreplacements/menu/buttons/`

128x128. `btn_kb_blank.png` is used for any key without an image of its own.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_kb_hud_up.png" width="40"> | **btn_kb_hud_up.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_down.png" width="40"> | **btn_kb_hud_down.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_left.png" width="40"> | **btn_kb_hud_left.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_right.png" width="40"> | **btn_kb_hud_right.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_space.png" width="40"> | **btn_kb_hud_space.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_enter.png" width="40"> | **btn_kb_hud_enter.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_esc.png" width="40"> | **btn_kb_hud_esc.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_tab.png" width="40"> | **btn_kb_hud_tab.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_shift.png" width="40"> | **btn_kb_hud_shift.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_rshift.png" width="40"> | **btn_kb_hud_rshift.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_ctrl.png" width="40"> | **btn_kb_hud_ctrl.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_rctrl.png" width="40"> | **btn_kb_hud_rctrl.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_alt.png" width="40"> | **btn_kb_hud_alt.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_altgr.png" width="40"> | **btn_kb_hud_altgr.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_caps.png" width="40"> | **btn_kb_hud_caps.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_backspace.png" width="40"> | **btn_kb_hud_backspace.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_ins.png" width="40"> | **btn_kb_hud_ins.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_del.png" width="40"> | **btn_kb_hud_del.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_home.png" width="40"> | **btn_kb_hud_home.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_end.png" width="40"> | **btn_kb_hud_end.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_pgup.png" width="40"> | **btn_kb_hud_pgup.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_pgdn.png" width="40"> | **btn_kb_hud_pgdn.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_win.png" width="40"> | **btn_kb_hud_win.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_rwin.png" width="40"> | **btn_kb_hud_rwin.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_menu.png" width="40"> | **btn_kb_hud_menu.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_prtsc.png" width="40"> | **btn_kb_hud_prtsc.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_scrlk.png" width="40"> | **btn_kb_hud_scrlk.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_pause.png" width="40"> | **btn_kb_hud_pause.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_nonusbackslash.png" width="40"> | **btn_kb_hud_nonusbackslash.png** | <img src="../assets/pak/menu/buttons/btn_kb_blank.png" width="40"> | **btn_kb_blank.png** |

### Numpad

17 images. Folder: `customreplacements/menu/buttons/`

128x128.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_kb_hud_num0.png" width="40"> | **btn_kb_hud_num0.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_num1.png" width="40"> | **btn_kb_hud_num1.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_num2.png" width="40"> | **btn_kb_hud_num2.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_num3.png" width="40"> | **btn_kb_hud_num3.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_num4.png" width="40"> | **btn_kb_hud_num4.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_num5.png" width="40"> | **btn_kb_hud_num5.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_num6.png" width="40"> | **btn_kb_hud_num6.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_num7.png" width="40"> | **btn_kb_hud_num7.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_num8.png" width="40"> | **btn_kb_hud_num8.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_num9.png" width="40"> | **btn_kb_hud_num9.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_numplus.png" width="40"> | **btn_kb_hud_numplus.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_numminus.png" width="40"> | **btn_kb_hud_numminus.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_nummul.png" width="40"> | **btn_kb_hud_nummul.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_numdiv.png" width="40"> | **btn_kb_hud_numdiv.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_numdot.png" width="40"> | **btn_kb_hud_numdot.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_numenter.png" width="40"> | **btn_kb_hud_numenter.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_numlk.png" width="40"> | **btn_kb_hud_numlk.png** |  |  |

### F keys

24 images. Folder: `customreplacements/menu/buttons/`

128x128.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f1.png" width="40"> | **btn_kb_hud_f1.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f2.png" width="40"> | **btn_kb_hud_f2.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f3.png" width="40"> | **btn_kb_hud_f3.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f4.png" width="40"> | **btn_kb_hud_f4.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f5.png" width="40"> | **btn_kb_hud_f5.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f6.png" width="40"> | **btn_kb_hud_f6.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f7.png" width="40"> | **btn_kb_hud_f7.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f8.png" width="40"> | **btn_kb_hud_f8.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f9.png" width="40"> | **btn_kb_hud_f9.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f10.png" width="40"> | **btn_kb_hud_f10.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f11.png" width="40"> | **btn_kb_hud_f11.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f12.png" width="40"> | **btn_kb_hud_f12.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f13.png" width="40"> | **btn_kb_hud_f13.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f14.png" width="40"> | **btn_kb_hud_f14.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f15.png" width="40"> | **btn_kb_hud_f15.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f16.png" width="40"> | **btn_kb_hud_f16.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f17.png" width="40"> | **btn_kb_hud_f17.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f18.png" width="40"> | **btn_kb_hud_f18.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f19.png" width="40"> | **btn_kb_hud_f19.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f20.png" width="40"> | **btn_kb_hud_f20.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f21.png" width="40"> | **btn_kb_hud_f21.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f22.png" width="40"> | **btn_kb_hud_f22.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_f23.png" width="40"> | **btn_kb_hud_f23.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_f24.png" width="40"> | **btn_kb_hud_f24.png** |

### Symbols and accented letters

67 images. Folder: `customreplacements/menu/buttons/`

128x128. The number is the character in Unicode: `u33` is `!`.

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u33.png" width="40"> | **btn_kb_hud_u33.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u34.png" width="40"> | **btn_kb_hud_u34.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u35.png" width="40"> | **btn_kb_hud_u35.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u36.png" width="40"> | **btn_kb_hud_u36.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u37.png" width="40"> | **btn_kb_hud_u37.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u38.png" width="40"> | **btn_kb_hud_u38.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u39.png" width="40"> | **btn_kb_hud_u39.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u40.png" width="40"> | **btn_kb_hud_u40.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u41.png" width="40"> | **btn_kb_hud_u41.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u42.png" width="40"> | **btn_kb_hud_u42.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u43.png" width="40"> | **btn_kb_hud_u43.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u44.png" width="40"> | **btn_kb_hud_u44.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u45.png" width="40"> | **btn_kb_hud_u45.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u46.png" width="40"> | **btn_kb_hud_u46.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u47.png" width="40"> | **btn_kb_hud_u47.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u58.png" width="40"> | **btn_kb_hud_u58.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u59.png" width="40"> | **btn_kb_hud_u59.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u60.png" width="40"> | **btn_kb_hud_u60.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u61.png" width="40"> | **btn_kb_hud_u61.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u62.png" width="40"> | **btn_kb_hud_u62.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u63.png" width="40"> | **btn_kb_hud_u63.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u64.png" width="40"> | **btn_kb_hud_u64.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u91.png" width="40"> | **btn_kb_hud_u91.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u92.png" width="40"> | **btn_kb_hud_u92.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u93.png" width="40"> | **btn_kb_hud_u93.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u94.png" width="40"> | **btn_kb_hud_u94.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u95.png" width="40"> | **btn_kb_hud_u95.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u96.png" width="40"> | **btn_kb_hud_u96.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u123.png" width="40"> | **btn_kb_hud_u123.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u124.png" width="40"> | **btn_kb_hud_u124.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u125.png" width="40"> | **btn_kb_hud_u125.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u126.png" width="40"> | **btn_kb_hud_u126.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u161.png" width="40"> | **btn_kb_hud_u161.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u163.png" width="40"> | **btn_kb_hud_u163.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u167.png" width="40"> | **btn_kb_hud_u167.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u168.png" width="40"> | **btn_kb_hud_u168.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u170.png" width="40"> | **btn_kb_hud_u170.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u176.png" width="40"> | **btn_kb_hud_u176.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u180.png" width="40"> | **btn_kb_hud_u180.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u183.png" width="40"> | **btn_kb_hud_u183.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u186.png" width="40"> | **btn_kb_hud_u186.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u191.png" width="40"> | **btn_kb_hud_u191.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u192.png" width="40"> | **btn_kb_hud_u192.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u193.png" width="40"> | **btn_kb_hud_u193.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u194.png" width="40"> | **btn_kb_hud_u194.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u196.png" width="40"> | **btn_kb_hud_u196.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u197.png" width="40"> | **btn_kb_hud_u197.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u198.png" width="40"> | **btn_kb_hud_u198.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u199.png" width="40"> | **btn_kb_hud_u199.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u200.png" width="40"> | **btn_kb_hud_u200.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u201.png" width="40"> | **btn_kb_hud_u201.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u202.png" width="40"> | **btn_kb_hud_u202.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u204.png" width="40"> | **btn_kb_hud_u204.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u205.png" width="40"> | **btn_kb_hud_u205.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u206.png" width="40"> | **btn_kb_hud_u206.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u209.png" width="40"> | **btn_kb_hud_u209.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u210.png" width="40"> | **btn_kb_hud_u210.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u211.png" width="40"> | **btn_kb_hud_u211.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u212.png" width="40"> | **btn_kb_hud_u212.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u214.png" width="40"> | **btn_kb_hud_u214.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u216.png" width="40"> | **btn_kb_hud_u216.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u217.png" width="40"> | **btn_kb_hud_u217.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u218.png" width="40"> | **btn_kb_hud_u218.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u219.png" width="40"> | **btn_kb_hud_u219.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u220.png" width="40"> | **btn_kb_hud_u220.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_u223.png" width="40"> | **btn_kb_hud_u223.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_u8364.png" width="40"> | **btn_kb_hud_u8364.png** |  |  |

### Rare keys

127 images. Folder: `customreplacements/menu/buttons/`

128x128. Keys of phones, remotes and special keyboards.

<details>
<summary>Show them</summary>

| Image | Name | Image | Name |
|:---:|---|:---:|---|
| <img src="../assets/pak/menu/buttons/btn_kb_hud_acback.png" width="40"> | **btn_kb_hud_acback.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_acbookmarks.png" width="40"> | **btn_kb_hud_acbookmarks.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_acclose.png" width="40"> | **btn_kb_hud_acclose.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_acexit.png" width="40"> | **btn_kb_hud_acexit.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_acforward.png" width="40"> | **btn_kb_hud_acforward.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_achome.png" width="40"> | **btn_kb_hud_achome.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_acnew.png" width="40"> | **btn_kb_hud_acnew.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_acopen.png" width="40"> | **btn_kb_hud_acopen.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_acprint.png" width="40"> | **btn_kb_hud_acprint.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_acproperties.png" width="40"> | **btn_kb_hud_acproperties.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_acrefresh.png" width="40"> | **btn_kb_hud_acrefresh.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_acsave.png" width="40"> | **btn_kb_hud_acsave.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_acsearch.png" width="40"> | **btn_kb_hud_acsearch.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_acstop.png" width="40"> | **btn_kb_hud_acstop.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_again.png" width="40"> | **btn_kb_hud_again.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_alterase.png" width="40"> | **btn_kb_hud_alterase.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_call.png" width="40"> | **btn_kb_hud_call.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_cancel.png" width="40"> | **btn_kb_hud_cancel.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_channeldown.png" width="40"> | **btn_kb_hud_channeldown.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_channelup.png" width="40"> | **btn_kb_hud_channelup.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_clear.png" width="40"> | **btn_kb_hud_clear.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_clear_47again.png" width="40"> | **btn_kb_hud_clear_47again.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_copy.png" width="40"> | **btn_kb_hud_copy.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_crsel.png" width="40"> | **btn_kb_hud_crsel.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_currencysubunit.png" width="40"> | **btn_kb_hud_currencysubunit.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_currencyunit.png" width="40"> | **btn_kb_hud_currencyunit.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_cut.png" width="40"> | **btn_kb_hud_cut.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_decimalseparator.png" width="40"> | **btn_kb_hud_decimalseparator.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_eject.png" width="40"> | **btn_kb_hud_eject.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_endcall.png" width="40"> | **btn_kb_hud_endcall.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_execute.png" width="40"> | **btn_kb_hud_execute.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_exsel.png" width="40"> | **btn_kb_hud_exsel.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_find.png" width="40"> | **btn_kb_hud_find.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_help.png" width="40"> | **btn_kb_hud_help.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_international1.png" width="40"> | **btn_kb_hud_international1.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_international2.png" width="40"> | **btn_kb_hud_international2.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_international3.png" width="40"> | **btn_kb_hud_international3.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_international4.png" width="40"> | **btn_kb_hud_international4.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_international5.png" width="40"> | **btn_kb_hud_international5.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_international6.png" width="40"> | **btn_kb_hud_international6.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_international7.png" width="40"> | **btn_kb_hud_international7.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_international8.png" width="40"> | **btn_kb_hud_international8.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_international9.png" width="40"> | **btn_kb_hud_international9.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad00.png" width="40"> | **btn_kb_hud_keypad00.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad000.png" width="40"> | **btn_kb_hud_keypad000.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_123.png" width="40"> | **btn_kb_hud_keypad_123.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_124.png" width="40"> | **btn_kb_hud_keypad_124.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_124_124.png" width="40"> | **btn_kb_hud_keypad_124_124.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_125.png" width="40"> | **btn_kb_hud_keypad_125.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_33.png" width="40"> | **btn_kb_hud_keypad_33.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_35.png" width="40"> | **btn_kb_hud_keypad_35.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_37.png" width="40"> | **btn_kb_hud_keypad_37.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_38.png" width="40"> | **btn_kb_hud_keypad_38.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_38_38.png" width="40"> | **btn_kb_hud_keypad_38_38.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_40.png" width="40"> | **btn_kb_hud_keypad_40.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_41.png" width="40"> | **btn_kb_hud_keypad_41.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_43_47_45.png" width="40"> | **btn_kb_hud_keypad_43_47_45.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_58.png" width="40"> | **btn_kb_hud_keypad_58.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_60.png" width="40"> | **btn_kb_hud_keypad_60.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_61_40as400_41.png" width="40"> | **btn_kb_hud_keypad_61_40as400_41.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_62.png" width="40"> | **btn_kb_hud_keypad_62.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_64.png" width="40"> | **btn_kb_hud_keypad_64.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypad_94.png" width="40"> | **btn_kb_hud_keypad_94.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypada.png" width="40"> | **btn_kb_hud_keypada.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadb.png" width="40"> | **btn_kb_hud_keypadb.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadbackspace.png" width="40"> | **btn_kb_hud_keypadbackspace.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadbinary.png" width="40"> | **btn_kb_hud_keypadbinary.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadc.png" width="40"> | **btn_kb_hud_keypadc.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadclear.png" width="40"> | **btn_kb_hud_keypadclear.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadclearentry.png" width="40"> | **btn_kb_hud_keypadclearentry.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadd.png" width="40"> | **btn_kb_hud_keypadd.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypaddecimal.png" width="40"> | **btn_kb_hud_keypaddecimal.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypade.png" width="40"> | **btn_kb_hud_keypade.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadf.png" width="40"> | **btn_kb_hud_keypadf.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadhexadecimal.png" width="40"> | **btn_kb_hud_keypadhexadecimal.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadmemadd.png" width="40"> | **btn_kb_hud_keypadmemadd.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadmemclear.png" width="40"> | **btn_kb_hud_keypadmemclear.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadmemdivide.png" width="40"> | **btn_kb_hud_keypadmemdivide.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadmemmultiply.png" width="40"> | **btn_kb_hud_keypadmemmultiply.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadmemrecall.png" width="40"> | **btn_kb_hud_keypadmemrecall.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadmemstore.png" width="40"> | **btn_kb_hud_keypadmemstore.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadmemsubtract.png" width="40"> | **btn_kb_hud_keypadmemsubtract.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadoctal.png" width="40"> | **btn_kb_hud_keypadoctal.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadspace.png" width="40"> | **btn_kb_hud_keypadspace.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadtab.png" width="40"> | **btn_kb_hud_keypadtab.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_keypadxor.png" width="40"> | **btn_kb_hud_keypadxor.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_language1.png" width="40"> | **btn_kb_hud_language1.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_language2.png" width="40"> | **btn_kb_hud_language2.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_language3.png" width="40"> | **btn_kb_hud_language3.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_language4.png" width="40"> | **btn_kb_hud_language4.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_language5.png" width="40"> | **btn_kb_hud_language5.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_language6.png" width="40"> | **btn_kb_hud_language6.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_language7.png" width="40"> | **btn_kb_hud_language7.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_language8.png" width="40"> | **btn_kb_hud_language8.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_language9.png" width="40"> | **btn_kb_hud_language9.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_mediafastforward.png" width="40"> | **btn_kb_hud_mediafastforward.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_mediapause.png" width="40"> | **btn_kb_hud_mediapause.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_mediaplay.png" width="40"> | **btn_kb_hud_mediaplay.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_mediaplaypause.png" width="40"> | **btn_kb_hud_mediaplaypause.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_mediarecord.png" width="40"> | **btn_kb_hud_mediarecord.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_mediarewind.png" width="40"> | **btn_kb_hud_mediarewind.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_mediaselect.png" width="40"> | **btn_kb_hud_mediaselect.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_mediastop.png" width="40"> | **btn_kb_hud_mediastop.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_mediatracknext.png" width="40"> | **btn_kb_hud_mediatracknext.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_mediatrackprevious.png" width="40"> | **btn_kb_hud_mediatrackprevious.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_modeswitch.png" width="40"> | **btn_kb_hud_modeswitch.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_mute.png" width="40"> | **btn_kb_hud_mute.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_numcomma.png" width="40"> | **btn_kb_hud_numcomma.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_numequal.png" width="40"> | **btn_kb_hud_numequal.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_oper.png" width="40"> | **btn_kb_hud_oper.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_out.png" width="40"> | **btn_kb_hud_out.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_paste.png" width="40"> | **btn_kb_hud_paste.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_power.png" width="40"> | **btn_kb_hud_power.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_prior.png" width="40"> | **btn_kb_hud_prior.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_return.png" width="40"> | **btn_kb_hud_return.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_select.png" width="40"> | **btn_kb_hud_select.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_separator.png" width="40"> | **btn_kb_hud_separator.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_sleep.png" width="40"> | **btn_kb_hud_sleep.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_softleft.png" width="40"> | **btn_kb_hud_softleft.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_softright.png" width="40"> | **btn_kb_hud_softright.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_stop.png" width="40"> | **btn_kb_hud_stop.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_sysreq.png" width="40"> | **btn_kb_hud_sysreq.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_thousandsseparator.png" width="40"> | **btn_kb_hud_thousandsseparator.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_undo.png" width="40"> | **btn_kb_hud_undo.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_volumedown.png" width="40"> | **btn_kb_hud_volumedown.png** | <img src="../assets/pak/menu/buttons/btn_kb_hud_volumeup.png" width="40"> | **btn_kb_hud_volumeup.png** |
| <img src="../assets/pak/menu/buttons/btn_kb_hud_wake.png" width="40"> | **btn_kb_hud_wake.png** |  |  |

</details>
