"""Resolves `ui_asset_manifest.json` against a game directory: sprite images at their 3DS size, item
icons, font glyphs, placements and colours, each with a provenance record (which file, which menu.drb
object or texture rectangle).

Nothing is guessed: a manifest entry that does not resolve raises `ExtractError` naming the entry,
unless the caller asks for a partial result (`strict=False`), in which case it is listed under
`missing` and left out (the runtime then draws its fallback for that element).
"""
from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
from PIL import Image

from . import ccm as ccmmod
from . import drb as drbmod
from .ui_atlas import resample
from .ui_reference import Renderer
from .ui_textures import FONT_CCM, FONT_TPF, MENU_DRB, TextureSet

MANIFEST = Path(__file__).with_name("ui_asset_manifest.json")
ICON_DIALOG = "Icon"
SPACES = {"goods": 1, "weapon": 2, "armor": 3, "ring": 4, "weapon_model": 5}
PARAM_OF_SPACE = {"goods": "EquipParamGoods", "weapon": "EquipParamWeapon", "armor": "EquipParamProtector",
                  "ring": "EquipParamAccessory"}
ORIENT = {"flip_h": Image.FLIP_LEFT_RIGHT, "flip_v": Image.FLIP_TOP_BOTTOM,
          "rotate_cw": Image.ROTATE_270, "rotate_ccw": Image.ROTATE_90}


class ExtractError(ValueError):
    pass


@dataclass
class Sprite:
    id: str
    image: np.ndarray            # (h, w, 4) uint8 at the 3DS size
    page: str
    additive: bool = False
    tint: tuple[int, int, int, int] = (255, 255, 255, 255)
    source: dict = field(default_factory=dict)


@dataclass
class GlyphImage:
    font: int
    code: int
    image: np.ndarray | None     # None: nothing to draw (space)
    left: int
    advance16: int               # advance in 1/16 pixel


@dataclass
class Font:
    id: int
    name: str
    line_height: int
    first: int
    last: int


@dataclass
class IconRef:
    space: str
    id: int
    size: str
    sprite: str
    icon_id: int
    source: dict = field(default_factory=dict)


@dataclass
class Place:
    id: str
    x: int
    y: int
    w: int
    h: int
    source: dict = field(default_factory=dict)


@dataclass
class Extracted:
    sprites: list[Sprite] = field(default_factory=list)
    fonts: list[Font] = field(default_factory=list)
    glyphs: list[GlyphImage] = field(default_factory=list)
    icons: list[IconRef] = field(default_factory=list)
    places: list[Place] = field(default_factory=list)
    colors: dict[str, tuple[int, int, int, int]] = field(default_factory=dict)
    missing: list[dict] = field(default_factory=list)
    gaps: list[str] = field(default_factory=list)


def load_manifest(path: Path = MANIFEST) -> dict:
    m = json.loads(Path(path).read_text(encoding="utf-8"))
    if m.get("format") != "dsconv-ui-manifest" or m.get("version") != 1:
        raise ExtractError(f"{path}: not a version 1 UI manifest")
    ids = [s["id"] for s in m["sprites"]] + [p["id"] for p in m["places"]]
    for kind in ("sprites", "places"):
        seen = set()
        for e in m[kind]:
            if e["id"] in seen:
                raise ExtractError(f"manifest: duplicate {kind} id {e['id']!r}")
            if len(e["id"].encode()) > 23:
                raise ExtractError(f"manifest: id {e['id']!r} longer than 23 bytes")
            seen.add(e["id"])
    del ids
    return m


# --- menu.drb paths ------------------------------------------------------------------------------

def resolve(d: drbmod.Drb, path: str) -> tuple[drbmod.Shape, int, int, str]:
    """`Dialog/object/...` -> (shape, absolute left, absolute top, kind). A path of one name is the
    dialog itself (kind "dialog"); an object whose shape is a Dialog continues into that dialog."""
    parts = path.split("/")
    try:
        dlg = d.dialog(parts[0])
    except KeyError as e:
        raise ExtractError(f"{path}: {e}") from None
    if len(parts) == 1:
        return dlg.shape, 0, 0, "dialog"
    ox = oy = 0
    for i, name in enumerate(parts[1:]):
        try:
            obj = dlg.object(name)
        except KeyError as e:
            raise ExtractError(f"{path}: {e}") from None
        s = obj.shape
        if i == len(parts) - 2:
            return s, ox + s.left, oy + s.top, "object"
        if s.type != "Dialog" or not 0 <= s.child < len(d.dialogs):
            raise ExtractError(f"{path}: {name} is a {s.type}, not a dialog")
        ox, oy = ox + s.left, oy + s.top
        dlg = d.dialogs[s.child]
    raise AssertionError


def _rgba(c) -> tuple[int, int, int, int]:
    return tuple(int(v) for v in c)  # type: ignore[return-value]


class Extractor:
    def __init__(self, game_dir: Path, manifest: dict | None = None):
        self.game_dir = Path(game_dir)
        self.m = manifest or load_manifest()
        drb_path = self.game_dir / MENU_DRB
        if not drb_path.exists():
            raise ExtractError(f"{MENU_DRB} not found under {self.game_dir}")
        self.d = drbmod.load(drb_path)
        self.textures = TextureSet(self.game_dir)
        self.r = Renderer(self.d, self.textures)
        self._params = None

    # sprites -----------------------------------------------------------------------------------

    def _sprite_texels(self, s: drbmod.Shape, path: str) -> Image.Image:
        if s.type != "Sprite":
            raise ExtractError(f"{path}: a {s.type}, not a Sprite")
        img = self.r.sprite_pixels(s)
        if img is None:
            name = self.d.texture_name(s.texture) if 0 <= s.texture < len(self.d.textures) else s.texture
            raise ExtractError(f"{path}: texture {name} missing or empty rectangle")
        return img

    def _composite(self, e: dict) -> Image.Image:
        dlg_name = e["composite"]
        try:
            dlg = self.d.dialog(dlg_name)
        except KeyError as ex:
            raise ExtractError(f"{e['id']}: {ex}") from None
        exclude = set(e.get("exclude", ()))
        canvas = Image.new("RGBA", (2 * drbmod.SCREEN_W, 2 * drbmod.SCREEN_H), (0, 0, 0, 0))
        before = set(self.r.missing)
        self.r.draw_dialog(canvas, dlg, drbmod.SCREEN_W // 2, drbmod.SCREEN_H // 2, 0, False,
                           skip=lambda o: o.name in exclude, sprites_only=e.get("only_sprites", False))
        if set(self.r.missing) - before:
            raise ExtractError(f"{e['id']}: textures missing: {sorted(set(self.r.missing) - before)}")
        bbox = canvas.getchannel("A").getbbox()
        if not bbox:
            raise ExtractError(f"{e['id']}: dialog {dlg_name} draws nothing")
        return canvas.crop(bbox)

    def sprite(self, e: dict) -> Sprite:
        tint, additive, src = (255, 255, 255, 255), False, {}
        if e.get("generated") == "white":
            w, h = e["size"]
            return Sprite(e["id"], np.full((h, w, 4), 255, np.uint8), e.get("page", "alpha"), False, tint,
                          {"generated": "white", "size": [w, h], "note": "not from the game files"})
        if "composite" in e:
            img = self._composite(e)
            src = {"composite": e["composite"], "exclude": e.get("exclude", []), "drb_size": list(img.size)}
            native = img.size  # composites are drawn in menu.drb units
        else:
            s, _, _, _ = resolve(self.d, e["drb"])
            img = self._sprite_texels(s, e["drb"])
            tint, additive = _rgba(s.color or (255, 255, 255, 255)), s.blend == 2
            # DSR texels are half a menu.drb unit. A texture drawn smaller than its rectangle keeps
            # only the drawn size's detail; one stretched larger keeps its own.
            native = (min(img.size[0] / 2, abs(s.width)), min(img.size[1] / 2, abs(s.height)))
            src = {"drb": e["drb"], "texture": self.d.texture_name(s.texture),
                   "tpf": self.textures.get(self.d.texture_name(s.texture)).tpf,
                   "rect_drb": list(s.tex), "orient_bits": s.flip, "blend": s.blend, "tint": list(tint)}
        if "orient" in e:
            img = img.transpose(ORIENT[e["orient"]])
            if e["orient"].startswith("rotate"):
                native = (native[1], native[0])
            src["orient"] = e["orient"]
        if "size" in e:
            size = tuple(e["size"])
        else:
            k = e["scale"]
            size = (max(1, round(native[0] * k)), max(1, round(native[1] * k)))
        out = resample(np.asarray(img.convert("RGBA")), size)
        page = e.get("page", "alpha")
        if "background" in e:
            bg = np.array(list(e["background"]) + [255], np.float32)
            a = out[..., 3:4].astype(np.float32) / 255
            out = (out.astype(np.float32) * a + bg * (1 - a)).astype(np.uint8)
            out[..., 3] = 255
        src["size"] = list(size)
        return Sprite(e["id"], out, page, additive, tint, src)

    # icons -------------------------------------------------------------------------------------

    def params(self):
        if self._params is None:
            from ..gameparam import scan_gameparam
            self._params, _ = scan_gameparam(self.game_dir)
        return self._params

    def icon_id(self, item: dict) -> tuple[int, dict]:
        p = self.params()
        if "model" in item:
            if item["space"] != "weapon":
                raise ExtractError(f"icon by model is only defined for weapons: {item}")
            rows = {rid: r for rid, r in p["EquipParamWeapon"].rows.items() if r.get("equipModelId") == item["model"]}
            ids = sorted({r["iconId"] for r in rows.values()})
            if len(ids) != 1:
                raise ExtractError(f"weapon model {item['model']}: rows {sorted(rows)[:12]} have icon ids {ids}")
            return ids[0], {"param": "EquipParamWeapon", "equipModelId": item["model"], "rows": sorted(rows),
                            "iconId": ids[0]}
        table = p[PARAM_OF_SPACE[item["space"]]]
        if item["id"] not in table.rows:
            raise ExtractError(f"{PARAM_OF_SPACE[item['space']]} has no row {item['id']}")
        field = item.get("icon_field", "iconId")
        allowed = ("iconIdM", "iconIdF") if item["space"] == "armor" else ("iconId",)
        if field not in allowed:
            raise ExtractError(f"invalid icon field {field} for {item['space']}")
        icon = table.rows[item["id"]][field]
        return icon, {"param": PARAM_OF_SPACE[item["space"]], "row": item["id"],
                      "iconId": icon, "icon_field": field}

    def icons(self, out: Extracted, strict: bool):
        cfg = self.m["icons"]
        icon_dlg = self.d.dialog(ICON_DIALOG)
        done: dict[tuple[int, str], str] = {}
        for item in cfg["items"]:
            try:
                icon, src = self.icon_id(item)
                obj = icon_dlg.object(f"EquIcon_{icon:04d}")
                texels = self._sprite_texels(obj.shape, f"{ICON_DIALOG}/{obj.name}")
            except (ExtractError, KeyError) as ex:
                if strict:
                    raise ExtractError(f"icon {item}: {ex}") from None
                out.missing.append({"icon": item, "error": str(ex)})
                continue
            space = "weapon_model" if "model" in item else item["space"]
            key_id = item.get("model", item.get("id"))
            for size_name, size in cfg["sizes"].items():
                sid = f"icon.{icon}.{size_name}"
                if (icon, size_name) not in done:
                    src_s = dict(src, drb=f"{ICON_DIALOG}/{obj.name}", texture=self.d.texture_name(obj.shape.texture),
                                 rect_drb=list(obj.shape.tex), size=list(size))
                    out.sprites.append(Sprite(sid, resample(np.asarray(texels.convert("RGBA")), tuple(size)), item.get("page","alpha"),
                                              False, (255, 255, 255, 255), src_s))
                    done[(icon, size_name)] = sid
                out.icons.append(IconRef(space, key_id, size_name, sid, icon, dict(src, use=item.get("use", ""))))

    # fonts -------------------------------------------------------------------------------------

    def fonts(self, out: Extracted):
        font_path = self.game_dir / FONT_CCM
        if not font_path.exists():
            raise ExtractError(f"{FONT_CCM} not found")
        table = ccmmod.load(font_path)
        pages = TextureSet(self.game_dir, (FONT_TPF,))
        names = ccmmod.page_texture_names(table.page_count)
        stems = {n.split("_")[-1]: n for n in pages.names()}
        for f in self.m["fonts"]:
            first, last = f["chars"]
            k = f["line_height"] / table.line_height
            sx, sy, sa = f["shadow"]
            out.fonts.append(Font(f["id"], f["name"], f["line_height"], first, last))
            for code in range(first, last + 1):
                g = table.glyph(code)
                if g is None:
                    out.gaps.append(f"font {f['name']}: no glyph for {code:#x}")
                    continue
                adv16 = max(0, round(g.advance * k * 16))
                if code == 32 or g.width <= 0:
                    out.glyphs.append(GlyphImage(f["id"], code, None, 0, adv16))
                    continue
                page_name = names[g.page]
                tex = pages.get(stems.get(page_name, page_name))
                x0, y0 = round(g.u0 * tex.width), round(g.v0 * tex.height)
                x1, y1 = round(g.u1 * tex.width), round(g.v1 * tex.height)
                cell = tex.rgba[y0:y1, x0:x1]
                w = max(1, round(cell.shape[1] * k))
                img = resample(cell, (w, f["line_height"]))
                out.glyphs.append(GlyphImage(f["id"], code, bake_shadow(img, sx, sy, sa), round(g.left * k), adv16))

    # placements and colours --------------------------------------------------------------------

    def place(self, e: dict) -> Place:
        s, x, y, kind = resolve(self.d, e["drb"])
        t = self.m["transforms"][e["transform"]]
        k = t["scale"]
        if e["transform"] == "top":
            sw, sh = t["screen"]
            vw, vh = self.m["virtual_screen"]
            fy = (lambda v: v * k) if e.get("anchor", "top") == "top" else (lambda v: sh - (vh - v) * k)
            fx = lambda v: v * k  # noqa: E731
        else:
            ox, oy = t["drb_origin"]
            px, py = t["screen_origin"]
            fx = lambda v: px + (v - ox) * k  # noqa: E731
            fy = lambda v: py + (v - oy) * k  # noqa: E731
        x0, x1 = round(fx(x)), round(fx(x + s.width))
        y0, y1 = round(fy(y)), round(fy(y + s.height))
        return Place(e["id"], x0, y0, x1 - x0, y1 - y0,
                     {"drb": e["drb"], "kind": kind, "type": s.type, "rect_drb": [x, y, s.width, s.height],
                      "transform": e["transform"], "anchor": e.get("anchor")})

    def color(self, name: str, e: dict) -> tuple[int, int, int, int]:
        s, _, _, _ = resolve(self.d, e["drb"])
        if not s.color:
            raise ExtractError(f"colour {name}: {e['drb']} ({s.type}) has no colour")
        return _rgba(s.color)

    def run(self, strict: bool = True) -> Extracted:
        out = Extracted()
        for e in self.m["sprites"]:
            try:
                out.sprites.append(self.sprite(e))
            except ExtractError as ex:
                if strict:
                    raise
                out.missing.append({"sprite": e["id"], "error": str(ex)})
        self.icons(out, strict)
        self.fonts(out)
        for e in self.m["places"]:
            try:
                out.places.append(self.place(e))
            except ExtractError as ex:
                if strict:
                    raise
                out.missing.append({"place": e["id"], "error": str(ex)})
        for name, e in self.m["colors"].items():
            try:
                out.colors[name] = self.color(name, e)
            except ExtractError as ex:
                if strict:
                    raise
                out.missing.append({"color": name, "error": str(ex)})
        if self.textures.missing_tpfs:
            out.gaps.append(f"menu texture files not found: {self.textures.missing_tpfs}")
        return out


def bake_shadow(glyph: np.ndarray, dx: int, dy: int, strength: float) -> np.ndarray:
    """White glyph over a black copy of itself shifted by (dx, dy) with alpha * strength; the cell
    grows by dx, dy. Tinting at run time multiplies the white and leaves the shadow black."""
    h, w = glyph.shape[:2]
    out_h, out_w = h + dy, w + dx
    ga = np.zeros((out_h, out_w), np.float32)
    ga[:h, :w] = glyph[..., 3] / 255.0
    sa = np.zeros((out_h, out_w), np.float32)
    sa[dy:dy + h, dx:dx + w] = glyph[..., 3] / 255.0 * strength
    a = ga + sa * (1 - ga)
    lum = np.where(a > 1e-6, ga / np.maximum(a, 1e-6), 0.0)
    rgb = (lum * 255 + 0.5).astype(np.uint8)
    return np.stack([rgb, rgb, rgb, (a * 255 + 0.5).astype(np.uint8)], -1)
