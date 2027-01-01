# Custom images (`customreplacements/`)

Put a PNG in `customreplacements/`, next to the game's executable, and it is shown instead of the one this port adds. The game makes the folder the first time it runs.

It only works with **the images this port adds**: button icons, the PC Settings title and logo, the menu backgrounds and the achievements screen. The game's own textures, and the HD words that stand for them, are not in it: use a texture mod in `mods/` for those.

## How

1. Find the image and its name in the [picture guide](img/customreplacements_guide.png) (all 402 of them), or in [`assets/pak`](../assets/pak).
2. Save yours as PNG with **the same folder and the same name**:

   | Ours | Yours |
   |---|---|
   | `assets/pak/settings_logo_hd.png` | `customreplacements/settings_logo_hd.png` |
   | `assets/pak/menu/title_card.png` | `customreplacements/menu/title_card.png` |
   | `assets/pak/menu/buttons/btn_xb_a.png` | `customreplacements/menu/buttons/btn_xb_a.png` |

3. Start the game again: the folder is read when it starts.

## What there is

| Folder | Images |
|---|---|
| *(none)* | PC Settings title (one for each language), its icon and logo, and the window icon on Linux |
| `menu/` | Menu backgrounds, title band, the tabs' red box, scroll bar, this port's logo, the After-image silhouette, achievements screen |
| `menu/buttons/` | Every button: keyboard, mouse and controllers. Each one has a single image, used in the menus and in the stages. With GameCube buttons the stages show the game's own |

## Rules

- **PNG only**, with or without transparency.
- **The same shape as ours.** Any size does, up to 4096x4096 and 64 MB: it is fitted to the size of ours, so a bigger one does not look sharper.
- `tab_box.png`, `scroll_bar.png` and `scroll_handle.png` are stretched to the place they fill, and the tabs at the sides show the box darker.
- Colour profiles in the file are ignored.
- Capital letters in names do not matter.
- Copy what is inside `assets/pak`, not a folder inside another: `customreplacements/customreplacements/` is not read.
- An image here wins over the ones in `mods/`.
- `ach_font.png` and `kim_text.png` are sheets of letters and cannot be replaced.
- The `custom/` folder of old versions is not read.

## It does not show

Open `SonicHeroes.log`, next to the game, and look for `customreplacements`. It names each file that is not used and says why: another name, not the same shape, damaged, too big. Our image is shown meanwhile, and the game goes on.
