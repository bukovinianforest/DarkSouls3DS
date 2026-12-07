"""Reference images of original menu screens, drawn from the game's own data: the dialog layout in
`menu/menu.drb` and the textures it names. These are not screenshots of the running game. What is
filled in at run time (item icons, numbers, names) is not drawn; text boxes are outlined instead.

    python -m dsconv.ui.ui_reference --game-dir "<DSR>" --out <dir> F20-00 ...
"""
from __future__ import annotations

import argparse
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

from . import drb as drbmod
from .ui_textures import MENU_DRB, TextureSet, drb_scale

BACKGROUND = (48, 52, 48, 255)  # neutral: not a game colour


def texture_extents(d: drbmod.Drb) -> dict[int, tuple[int, int]]:
    ext: dict[int, list[int]] = {}
    for dlg in d.dialogs:
        for s in [dlg.shape] + [o.shape for o in dlg.objects]:
            if s.type == "Sprite" and s.texture >= 0 and s.tex:
                e = ext.setdefault(s.texture, [0, 0])
                e[0] = max(e[0], s.tex[0], s.tex[2])
                e[1] = max(e[1], s.tex[1], s.tex[3])
    return {k: (v[0], v[1]) for k, v in ext.items()}


def orient(img: Image.Image, flags: int) -> Image.Image:
    """Applies a sprite's orientation bits (drb.ROTATE_CW, ROTATE_180, FLIP_V, FLIP_H) to its texels."""
    if flags & drbmod.ROTATE_CW:
        img = img.transpose(Image.ROTATE_270)  # PIL rotates counter-clockwise
    if flags & drbmod.ROTATE_180:
        img = img.transpose(Image.ROTATE_180)
    if flags & drbmod.FLIP_V:
        img = img.transpose(Image.FLIP_TOP_BOTTOM)
    if flags & drbmod.FLIP_H:
        img = img.transpose(Image.FLIP_LEFT_RIGHT)
    return img


class Renderer:
    def __init__(self, d: drbmod.Drb, textures: TextureSet):
        self.d = d
        self.textures = textures
        self.extents = texture_extents(d)
        self.missing: set[str] = set()

    def sprite_pixels(self, s: drbmod.Shape) -> Image.Image | None:
        """The sprite's source rectangle from the DSR texture, or None (runtime icon / missing)."""
        if not 0 <= s.texture < len(self.d.textures) or not s.tex:
            return None  # -1: filled at run time (icons); other indices name no TEXI entry
        name = self.d.texture_name(s.texture)
        if not self.textures.has(name):
            self.missing.add(name)
            return None
        tex = self.textures.get(name)
        k = drb_scale(self.extents.get(s.texture, (0, 0)), tex)
        l, t, r, b = (v * k for v in s.tex)
        l, r = sorted((max(0, l), min(tex.width, r)))
        t, b = sorted((max(0, t), min(tex.height, b)))
        if r - l < 1 or b - t < 1:
            return None
        return orient(Image.fromarray(tex.rgba[t:b, l:r].copy(), "RGBA"), s.flip)

    def _paste(self, canvas: Image.Image, img: Image.Image, x: int, y: int, w: int, h: int, color, blend: int):
        if w <= 0 or h <= 0:
            return
        img = img.resize((w, h), Image.BILINEAR)
        a = np.asarray(img, np.float32) / 255.0
        a = a * (np.asarray(color, np.float32) / 255.0)
        x0, y0 = max(0, x), max(0, y)
        x1, y1 = min(canvas.width, x + w), min(canvas.height, y + h)
        if x1 <= x0 or y1 <= y0:
            return
        src = a[y0 - y:y1 - y, x0 - x:x1 - x]
        dst = np.asarray(canvas, np.float32)[y0:y1, x0:x1] / 255.0
        alpha, da = src[..., 3:4], dst[..., 3:4]
        if blend == 2:  # additive
            out_rgb = np.clip(dst[..., :3] + src[..., :3] * alpha, 0, 1)
            out_a = np.maximum(da, alpha)
        else:  # "over"; on an opaque canvas this is src * a + dst * (1 - a)
            out_a = alpha + da * (1 - alpha)
            out_rgb = (src[..., :3] * alpha + dst[..., :3] * da * (1 - alpha)) / np.maximum(out_a, 1e-6)
        out = np.concatenate([out_rgb, out_a], -1)
        canvas.paste(Image.fromarray((out * 255 + 0.5).astype(np.uint8), "RGBA"), (x0, y0))

    def draw_shape(self, canvas: Image.Image, s: drbmod.Shape, ox: int, oy: int, depth: int, outline_text: bool,
                   skip=None, sprites_only: bool = False):
        x, y, w, h = ox + s.left, oy + s.top, s.width, s.height
        if sprites_only and s.type not in ("Sprite", "Dialog"):
            return
        if s.type == "Sprite":
            img = self.sprite_pixels(s)
            if img is not None:
                self._paste(canvas, img, x, y, w, h, s.color or (255, 255, 255, 255), s.blend)
        elif s.type == "MonoRect" and s.color:
            self._paste(canvas, Image.new("RGBA", (1, 1), (255, 255, 255, 255)), x, y, w, h, s.color, s.blend)
        elif s.type == "MonoFrame" and s.color:
            dr = ImageDraw.Draw(canvas, "RGBA")
            dr.rectangle([x, y, x + w - 1, y + h - 1], outline=s.color)
        elif s.type == "GouraudRect" and len(s.corners) == 4:
            c = np.asarray(s.corners, np.float32)
            if w > 0 and h > 0:
                u = np.linspace(0, 1, w)[None, :, None]
                v = np.linspace(0, 1, h)[:, None, None]
                top = c[0] * (1 - u) + c[1] * u
                bot = c[2] * (1 - u) + c[3] * u
                g = (top * (1 - v) + bot * v).astype(np.uint8)
                self._paste(canvas, Image.fromarray(g, "RGBA"), x, y, w, h, (255, 255, 255, 255), 1)
        elif s.type in ("Text", "ScrollText") and outline_text:
            dr = ImageDraw.Draw(canvas, "RGBA")
            col = s.color or (255, 255, 255, 255)
            dr.rectangle([x, y, x + w - 1, y + h - 1], outline=(col[0], col[1], col[2], 90))
        elif s.type == "Dialog" and 0 <= s.child < len(self.d.dialogs) and depth < 12:
            self.draw_dialog(canvas, self.d.dialogs[s.child], x, y, depth + 1, outline_text, skip, sprites_only)

    def draw_dialog(self, canvas: Image.Image, dlg: drbmod.Dialog, ox: int, oy: int, depth: int = 0,
                    outline_text: bool = True, skip=None, sprites_only: bool = False):
        # A dialog's objects are drawn in list order, the last on top. Checked on F20-00: the HP bar
        # lists its black plate, then the yellow damage trail (bar_0_hp), the red fill (bar_1_hp) and
        # the frame (bar_2_hp); any other order hides the fill or the frame.
        # skip(object) -> True leaves an object (and what it contains) out.
        for o in dlg.objects:
            if skip is None or not skip(o):
                self.draw_shape(canvas, o.shape, ox, oy, depth, outline_text, skip, sprites_only)

    def render(self, name: str, size=(drbmod.SCREEN_W, drbmod.SCREEN_H), outline_text: bool = True) -> Image.Image:
        canvas = Image.new("RGBA", size, BACKGROUND)
        self.draw_dialog(canvas, self.d.dialog(name), 0, 0, 0, outline_text)
        return canvas


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game-dir", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("dialogs", nargs="+")
    a = ap.parse_args(argv)
    d = drbmod.load(a.game_dir / MENU_DRB)
    r = Renderer(d, TextureSet(a.game_dir))
    a.out.mkdir(parents=True, exist_ok=True)
    for name in a.dialogs:
        r.render(name).convert("RGB").save(a.out / f"{name}.png")
    if r.missing:
        print("textures not found:", ", ".join(sorted(r.missing)))


if __name__ == "__main__":
    main()
