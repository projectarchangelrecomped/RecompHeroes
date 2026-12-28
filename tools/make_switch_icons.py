"""Gera os ícones de botão no estilo do controle Switch Pro.

Os desenhos seguem o formato dos ícones de menu já usados pelo jogo: círculos
escuros para os botões de face e cápsulas para os ombros e gatilhos. A função
principal só depende da fonte Arial Bold do Windows e dos analógicos neutros
já presentes no repositório.
"""

from __future__ import annotations

import shutil
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[1]
MENU = ROOT / "assets" / "pak" / "menu" / "buttons"
FONT = Path(r"C:\Windows\Fonts\arialbd.ttf")

BODY = (0x22, 0x24, 0x2C, 255)
RIM = (0x0C, 0x0C, 0x10, 255)
LABEL = (0xDE, 0xDE, 0xE4, 255)
SCALE = 4


def font(size: int) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(str(FONT), size * SCALE)


def centered_text(
    draw: ImageDraw.ImageDraw,
    box: tuple[int, int, int, int],
    text: str,
    size: int,
) -> None:
    """Desenha o texto com o centro geométrico do glifo no centro da caixa."""
    x0, y0, x1, y1 = box
    face = font(size)
    left, top, right, bottom = draw.textbbox((0, 0), text, font=face)
    x = (x0 + x1 - (right - left)) * 0.5 - left
    y = (y0 + y1 - (bottom - top)) * 0.5 - top
    draw.text((x, y), text, font=face, fill=LABEL)


def face(letter: str) -> None:
    side = 128 * SCALE
    image = Image.new("RGBA", (side, side))
    draw = ImageDraw.Draw(image)
    draw.ellipse((4 * SCALE, 4 * SCALE, 124 * SCALE, 124 * SCALE), fill=RIM)
    draw.ellipse((10 * SCALE, 10 * SCALE, 118 * SCALE, 118 * SCALE), fill=BODY)
    centered_text(draw, (0, 0, side, side), letter, 78)
    image.resize((128, 128), Image.Resampling.LANCZOS).save(
        MENU / f"btn_sw_{letter.lower()}.png"
    )


def shoulder(label: str, name: str) -> None:
    image = Image.new("RGBA", (200 * SCALE, 120 * SCALE))
    draw = ImageDraw.Draw(image)
    draw.rounded_rectangle(
        (6 * SCALE, 6 * SCALE, 194 * SCALE, 114 * SCALE),
        radius=42 * SCALE,
        fill=RIM,
    )
    draw.rounded_rectangle(
        (12 * SCALE, 12 * SCALE, 188 * SCALE, 108 * SCALE),
        radius=37 * SCALE,
        fill=BODY,
    )
    centered_text(
        draw,
        (0, 0, 200 * SCALE, 120 * SCALE),
        label,
        62 if len(label) == 1 else 58,
    )
    image.resize((200, 120), Image.Resampling.LANCZOS).save(MENU / name)


def plus_minus(sign: str, name: str) -> None:
    image = Image.new("RGBA", (128 * SCALE, 128 * SCALE))
    draw = ImageDraw.Draw(image)
    draw.ellipse((1 * SCALE, 1 * SCALE, 127 * SCALE, 127 * SCALE), fill=RIM)
    draw.ellipse((8 * SCALE, 8 * SCALE, 120 * SCALE, 120 * SCALE), fill=BODY)
    centered_text(draw, (0, 0, 128 * SCALE, 128 * SCALE), sign, 86)
    image.resize((128, 128), Image.Resampling.LANCZOS).save(MENU / name)


def main() -> None:
    if not FONT.exists():
        raise SystemExit(f"fonte não encontrada: {FONT}")

    MENU.mkdir(parents=True, exist_ok=True)

    for letter in "ABXY":
        face(letter)
    for label, name in (
        ("L", "btn_sw_l.png"),
        ("R", "btn_sw_r.png"),
        ("ZL", "btn_sw_zl.png"),
        ("ZR", "btn_sw_zr.png"),
    ):
        shoulder(label, name)
    plus_minus("+", "btn_sw_plus.png")
    plus_minus("−", "btn_sw_minus.png")

    # Analógicos e cliques são os mesmos desenhos neutros já usados pelos outros estilos.
    for name in ("ls", "rs", "l3", "r3"):
        source = MENU / f"btn_xb_{name}.png"
        if source.exists():
            shutil.copyfile(source, MENU / f"btn_sw_{name}.png")


if __name__ == "__main__":
    main()
