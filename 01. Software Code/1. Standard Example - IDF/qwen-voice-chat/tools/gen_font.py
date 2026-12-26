"""Generate main/font8x14.h from a monospaced TTF (dev-time only, needs Pillow).

The firmware ships the generated header, so Pillow is NOT a build dependency.
Regenerate with:  python tools/gen_font.py
"""

from __future__ import annotations

import os

from PIL import Image, ImageDraw, ImageFont

W, H = 8, 14
FIRST, LAST = 0x20, 0x7E
FONT_CANDIDATES = [
    r"C:\Windows\Fonts\consola.ttf",
    "/System/Library/Fonts/Menlo.ttc",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
]
OUT = os.path.join(os.path.dirname(__file__), "..", "main", "font8x14.h")


def load_font() -> ImageFont.FreeTypeFont:
    for path in FONT_CANDIDATES:
        if os.path.exists(path):
            return ImageFont.truetype(path, 14)
    raise SystemExit("No monospaced TTF found; edit FONT_CANDIDATES")


def glyph(font: ImageFont.FreeTypeFont, ch: str) -> list[int]:
    img = Image.new("L", (W, H), 0)
    draw = ImageDraw.Draw(img)
    draw.text((0, 0), ch, font=font, fill=255)
    rows = []
    for y in range(H):
        bits = 0
        for x in range(W):
            if img.getpixel((x, y)) >= 128:
                bits |= 1 << (7 - x)
        rows.append(bits)
    return rows


def main() -> None:
    font = load_font()
    lines = [
        "#pragma once",
        "#include <stdint.h>",
        "/* 8x14 bitmap font, ASCII 0x20..0x7E. 1 byte per row, MSB = leftmost pixel. */",
        "static const uint8_t font8x14[%d][%d] = {" % (LAST - FIRST + 1, H),
    ]
    for code in range(FIRST, LAST + 1):
        rows = glyph(font, chr(code))
        body = ", ".join("0x%02X" % r for r in rows)
        lines.append("    { %s }, /* '%s' */" % (body, chr(code).replace("\\", "\\\\")))
    lines.append("};")
    with open(OUT, "w", encoding="utf-8") as fh:
        fh.write("\n".join(lines) + "\n")
    print("wrote", os.path.normpath(OUT))


if __name__ == "__main__":
    main()
