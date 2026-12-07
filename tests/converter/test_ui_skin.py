"""Original-UI skin pipeline (dsconv.ui): manifest, atlas packing, pixel formats, PICA200 tiling,
sprite orientation, the menu font table, the DSU1 file and its parity with the C++ reader. Tests that
need the game files skip without them; nothing here writes into the game directory."""
import json
import re
import struct
import zlib

import numpy as np
import pytest
from PIL import Image

from conftest import ROOT
from dsconv import formats as F
from dsconv.ui import ccm, drb, ui_atlas as atlas, ui_convert as conv, ui_extract as ext
from dsconv.ui.ui_reference import orient

SKIN_H = (ROOT / "src" / "ui" / "ui_skin.h").read_text()


def macro_names(macro: str) -> list[str]:
    body = re.search(rf"#define {macro}\(X\)(.*?)\n\n", SKIN_H, re.S).group(1)
    return re.findall(r'X\(\w+, "([^"]+)"\)', body)


# --- format parity with the runtime ------------------------------------------------------------

@pytest.mark.parametrize("cname,pystruct", [
    ("SkinPageRecord", conv.PAGE), ("SkinSpriteRecord", conv.SPRT), ("SkinFontRecord", conv.FONT),
    ("SkinGlyph", conv.GLYP), ("SkinIconRecord", conv.ICON), ("SkinPlaceRecord", conv.PLAC),
    ("SkinColorRecord", conv.COLR),
])
def test_record_sizes_match_cpp(cname, pystruct):
    m = re.search(rf"sizeof\({cname}\) == (\d+)", SKIN_H)
    assert m, f"no static_assert for {cname}"
    assert pystruct.size == int(m.group(1))


def test_sprite_record_field_offsets_match_cpp():
    # The tint is a u32 the 3DS reads in place: it has to be 4-aligned (offset 36), as in the struct.
    rec = conv.SPRT.pack(b"n" + b"\0" * 23, 1, 1, 2, 3, 4, 5, 0, 0x11223344)
    assert rec[24:26] == b"\x01\x01" and struct.unpack_from("<4H", rec, 26) == (2, 3, 4, 5)
    assert struct.unpack_from("<I", rec, 36)[0] == 0x11223344
    assert "uint16_t reserved;\n    uint32_t tint;" in SKIN_H


def test_magic_version_and_formats_match_cpp():
    assert f"kSkinMagic = {conv.SKIN_MAGIC:#x}" in SKIN_H
    assert f"kSkinVersion = {conv.SKIN_VERSION}" in SKIN_H
    cpp = (ROOT / "src" / "ui" / "ui_skin.cpp").read_text()
    for name, (gpu, bpp) in atlas.FORMATS.items():
        bits = 4 if bpp == 0 else bpp * 8
        assert re.search(rf"case[^\n]*\b{gpu}:[^\n]*return {bits};", cpp), name


def test_manifest_ids_are_the_runtime_names():
    m = ext.load_manifest()
    # Runtime resolves stable names; death artwork is a separate finite overlay
    # from death_convert, not part of the base manifest's atlas packing.
    overlay = {"death.banner", "death.sacrifice"}
    assert {s["id"] for s in m["sprites"]} == set(macro_names("DS_UI_SKIN_SPRITES"))-overlay
    assert {p["id"] for p in m["places"]} == set(macro_names("DS_UI_SKIN_PLACES"))
    assert sorted(m["colors"]) == sorted(macro_names("DS_UI_SKIN_COLORS"))


def test_manifest_has_no_machine_paths():
    text = ext.MANIFEST.read_text(encoding="utf-8")
    assert "/home/" not in text and ":\\" not in text and "C:/" not in text
    m = json.loads(text)
    assert m["format"] == "dsconv-ui-manifest" and m["version"] == 1
    for e in m["sprites"]:
        assert len(e["id"].encode()) <= 23


def test_manifest_rejects_duplicates_and_long_ids(tmp_path):
    m = ext.load_manifest()
    dup = json.loads(json.dumps(m))
    dup["sprites"].append(dict(dup["sprites"][0]))
    (tmp_path / "dup.json").write_text(json.dumps(dup))
    with pytest.raises(ext.ExtractError, match="duplicate"):
        ext.load_manifest(tmp_path / "dup.json")
    long = json.loads(json.dumps(m))
    long["places"][0]["id"] = "x" * 24
    (tmp_path / "long.json").write_text(json.dumps(long))
    with pytest.raises(ext.ExtractError, match="longer than 23"):
        ext.load_manifest(tmp_path / "long.json")
    (tmp_path / "other.json").write_text(json.dumps({"format": "other", "version": 1}))
    with pytest.raises(ext.ExtractError):
        ext.load_manifest(tmp_path / "other.json")


# --- atlas ---------------------------------------------------------------------------------------

def rng_items(seed, n=40):
    r = np.random.default_rng(seed)
    return [atlas.PackItem(f"k{i:02d}", int(r.integers(1, 40)), int(r.integers(1, 30))) for i in range(n)]


def test_pack_is_deterministic_and_order_independent():
    a, b = rng_items(1), rng_items(1)[::-1]
    w, h = atlas.pack_smallest(a, 512, 512, 2)
    assert atlas.pack_smallest(b, 512, 512, 2) == (w, h)
    atlas.pack(a, w, h, 2)
    atlas.pack(b, w, h, 2)
    assert {i.key: (i.x, i.y) for i in a} == {i.key: (i.x, i.y) for i in b}


def test_pack_padding_never_overlaps_and_stays_inside():
    items = rng_items(2)
    w, h = atlas.pack_smallest(items, 512, 512, 2)
    occ = np.zeros((h, w), np.int32)
    for i in items:
        assert i.x >= 2 and i.y >= 2 and i.x + i.width + 2 <= w and i.y + i.height + 2 <= h
        occ[i.y - 2:i.y + i.height + 2, i.x - 2:i.x + i.width + 2] += 1
    assert occ.max() == 1


def test_shelf_gaps_fit_without_growing_the_page():
    # Next-fit strands four texels of width on the first shelf, then runs out of height.
    # These rectangles exactly fit the same page when the final 4x3 returns to that gap.
    items = [atlas.PackItem("a",6,5),atlas.PackItem("b",5,3),
             atlas.PackItem("c",5,3),atlas.PackItem("d",4,3)]
    assert atlas.pack(items,10,8,0)
    occupied = np.zeros((8,10),np.uint8)
    for item in items:
        assert 0 <= item.x <= 10-item.width and 0 <= item.y <= 8-item.height
        occupied[item.y:item.y+item.height,item.x:item.x+item.width] += 1
    assert occupied.max() == 1
    first = {item.key:(item.x,item.y) for item in items}
    assert atlas.pack(items[::-1],10,8,0)
    assert first == {item.key:(item.x,item.y) for item in items}


def test_additions_keep_existing_padded_uvs():
    old=[atlas.PackItem(str(i),w,h) for i,(w,h) in enumerate([(41,46),(41,46),(27,30),(27,30),(22,25),(22,25)])]
    assert atlas.pack(old,128,128,2)
    positions=[(i.x,i.y) for i in old]
    reserved=[(i.x-2,i.y-2,i.width+4,i.height+4) for i in old]
    new=[atlas.PackItem('new'+str(i),w,h) for i,(w,h) in enumerate([(41,46),(27,30),(22,25)])]
    assert atlas.pack_around(new,128,128,2,reserved)
    occupied=np.zeros((128,128),np.uint8)
    for i in old+new:
        assert 2<=i.x<=126-i.width and 2<=i.y<=126-i.height
        occupied[i.y-2:i.y+i.height+2,i.x-2:i.x+i.width+2]+=1
    assert occupied.max()==1 and positions==[(i.x,i.y) for i in old]
    assert not atlas.pack_around([atlas.PackItem('large',127,127)],128,128,2,reserved)
    with pytest.raises(atlas.AtlasError,match='reserved sprite'):
        atlas.pack_around(new,128,128,2,[(-1,0,4,4)])


def test_pack_smallest_is_smallest_and_fails_loudly():
    items = [atlas.PackItem("a", 12, 12)]
    assert atlas.pack_smallest(items, 512, 512, 2) == (16, 16)
    with pytest.raises(atlas.AtlasError, match="do not fit"):
        atlas.pack_smallest([atlas.PackItem("big", 600, 10)], 512, 512, 2)


def test_extrude_copies_edges_and_keeps_transparency():
    img = np.zeros((3, 4, 4), np.uint8)
    img[0, 0] = (255, 0, 0, 255)
    img[2, 3] = (0, 0, 255, 0)
    e = atlas.extrude(img, 2)
    assert e.shape == (7, 8, 4)
    assert (e[:2, :2] == (255, 0, 0, 255)).all()       # the corner texel fills the corner padding
    assert (e[-2:, -2:] == (0, 0, 255, 0)).all()        # a transparent edge stays transparent
    assert (e[2:5, 2:6] == img).all()


def test_compose_puts_each_image_at_its_rect_without_bleeding():
    imgs = {"a": np.full((5, 6, 4), (200, 10, 10, 255), np.uint8), "b": np.full((4, 4, 4), (0, 0, 0, 0), np.uint8)}
    items = [atlas.PackItem("a", 6, 5), atlas.PackItem("b", 4, 4)]
    w, h = atlas.pack_smallest(items, 64, 64, 2)
    page = atlas.compose(items, imgs, w, h, 2)
    for it in items:
        assert (page[it.y:it.y + it.height, it.x:it.x + it.width] == imgs[it.key]).all()
    b = next(i for i in items if i.key == "b")
    # bilinear sampling one texel outside "b" reads b's extruded edge, never "a"
    assert (page[b.y - 1:b.y + b.height + 1, b.x - 1:b.x + b.width + 1, 3] == 0).all()


def test_resample_premultiplied_keeps_edge_colour():
    img = np.zeros((8, 8, 4), np.uint8)
    img[:, :5] = (255, 40, 0, 255)  # five columns opaque orange, the rest transparent black
    small = atlas.resample(img, (4, 4))
    assert small.shape == (4, 4, 4)
    edge = small[0, 2]  # from source columns 4 (orange) and 5 (transparent): half covered
    assert 100 < edge[3] < 160 and edge[0] == 255 and abs(int(edge[1]) - 40) <= 1
    assert (atlas.resample(img, (8, 8)) == img).all()


# --- pixel formats and tiling --------------------------------------------------------------------

@pytest.mark.parametrize("fmt,rgba,texel", [
    ("RGBA4", (255, 0, 0, 255), 0xF00F), ("RGBA4", (0, 0, 255, 0), 0x00F0),
    ("RGB565", (255, 0, 0, 255), 0xF800), ("RGB565", (0, 255, 0, 255), 0x07E0), ("RGB565", (0, 0, 255, 255), 0x001F),
    ("RGBA5551", (255, 0, 0, 255), 0xF801), ("RGBA5551", (0, 0, 255, 127), 0x003E),
    ("LA8", (255, 255, 255, 128), 0xFF80), ("LA4", (255, 255, 255, 0), 0xF0),
])
def test_channel_order(fmt, rgba, texel):
    img = np.array([[rgba]], np.uint8)
    assert int(atlas.encode(img, fmt)[0, 0]) == texel


@pytest.mark.parametrize("fmt", ["RGBA4", "RGB565", "RGBA5551", "LA8", "LA4"])
def test_encode_decode_is_stable(fmt):
    r = np.random.default_rng(3)
    img = r.integers(0, 256, (16, 16, 4), dtype=np.uint8)
    once = atlas.decode(atlas.encode(img, fmt), fmt)
    assert (atlas.decode(atlas.encode(once, fmt), fmt) == once).all()  # quantising twice changes nothing
    if fmt in ("RGBA4", "RGB565"):  # colour within one quantisation step (RGB565 has no alpha: opaque)
        assert np.abs(once[..., :3].astype(int) - img[..., :3].astype(int)).max() <= 17
    if fmt == "RGB565":
        assert (once[..., 3] == 255).all()


def tiled_offset8_cpp(x, y, width):
    """src/ui/ui_icons.cpp tiledOffset8, written out bit by bit."""
    morton = 0
    for b in range(3):
        morton |= ((x >> b) & 1) << (2 * b) | ((y >> b) & 1) << (2 * b + 1)
    return (y & ~7) * width + (x & ~7) * 8 + morton


def test_tiling_matches_runtime_and_is_a_permutation():
    w, h = 32, 16
    offs = atlas.tiled_offsets(w, h)
    for y in range(h):
        for x in range(w):
            assert offs[y, x] == tiled_offset8_cpp(x, y, w)
    assert sorted(offs.ravel()) == list(range(w * h))
    t = np.arange(w * h, dtype=np.uint16).reshape(h, w)
    assert (atlas.untile(atlas.tile(t), w, h) == t).all()
    # Image row 0 is memory row 0 (sampled at v = 1): the bug that drew the old atlas upside down.
    assert atlas.tile(t)[:64].reshape(8, 8).max() < 8 * w and atlas.tile(t)[0] == t[0, 0]
    with pytest.raises(atlas.AtlasError):
        atlas.tiled_offsets(12, 8)


def test_texture_bytes_little_endian():
    img = np.zeros((8, 8, 4), np.uint8)
    img[0, 1] = (255, 0, 0, 255)
    b = atlas.texture_bytes(img, "RGBA4")
    assert len(b) == 128 and b[2:4] == b"\x0f\xf0"  # texel (1, 0) is the second one in the tile


def test_psnr_mask_and_identity():
    a = np.zeros((4, 4, 4), np.uint8)
    b = a.copy()
    b[0, 0] = (255, 255, 255, 255)
    mask = np.ones((4, 4), bool)
    mask[0, 0] = False
    assert atlas.psnr(a, a) == 99.0 and atlas.psnr(a, b, mask) == 99.0 and atlas.psnr(a, b) < 30
    # fully transparent texels do not count, whatever their colour
    c = a.copy()
    c[..., :3] = 255
    assert atlas.psnr(a, c) == 99.0


def test_etc1_decoder_layout():
    """3DS ETC1: 8x8 tiles of four 4x4 blocks (TL, TR, BL, BR), each block a byte-reversed u64.
    Solid-colour blocks in individual mode: the base colour is the block's colour."""
    pytest.importorskip("texture2ddecoder")
    colours = [(0xF0, 0x00, 0x00), (0x00, 0xF0, 0x00), (0x00, 0x00, 0xF0), (0xF0, 0xF0, 0xF0)]
    raw = b""
    for r, g, b in colours:
        # individual mode: r1 r2 g1 g2 b1 b2 (4 bits each), table 0/0, diff 0, flip 0; all pixel indices 0
        word = ((r >> 4) << 60) | ((r >> 4) << 56) | ((g >> 4) << 52) | ((g >> 4) << 48) | ((b >> 4) << 44) | ((b >> 4) << 40)
        raw += word.to_bytes(8, "little")
    out = conv.decode_3ds_etc1(raw, 8, 8, False)
    for (r, g, b), (y, x) in zip(colours, ((0, 0), (0, 4), (4, 0), (4, 4))):
        px = out[y + 1, x + 1]
        assert abs(int(px[0]) - (r | r >> 4)) <= 8 and abs(int(px[1]) - (g | g >> 4)) <= 8
        assert abs(int(px[2]) - (b | b >> 4)) <= 8 and px[3] == 255


# --- sprite orientation (menu.drb flags) --------------------------------------------------------

def test_orientation_bits():
    a = np.arange(6 * 4, dtype=np.uint8).reshape(2, 3, 4)  # 2 rows, 3 columns
    img = Image.fromarray(a, "RGBA")
    arr = lambda f: np.asarray(orient(img, f))  # noqa: E731
    assert (arr(0) == a).all()
    assert (arr(drb.ROTATE_CW) == np.rot90(a, -1)).all()   # clockwise
    assert (arr(drb.ROTATE_180) == np.rot90(a, 2)).all()
    assert (arr(drb.FLIP_H) == a[:, ::-1]).all()
    assert (arr(drb.FLIP_V) == a[::-1]).all()
    assert (arr(drb.ROTATE_CW | drb.FLIP_H) == np.rot90(a, -1)[:, ::-1]).all()


# --- menu font table -----------------------------------------------------------------------------

def make_ccm(groups, glyphs, pages=2, line_h=58, size_delta=0, magic=0x00010001):
    goff = 32
    gloff = goff + 12 * len(groups)
    size = gloff + 24 * len(glyphs)
    head = struct.pack("<IIHHHHHHIIHH", magic, size + size_delta, line_h, 1024, 1024, 32, len(groups), len(glyphs),
                       goff, gloff, 1, pages)
    body = b"".join(struct.pack("<III", *g) for g in groups)
    body += b"".join(struct.pack("<4f4h", *g) for g in glyphs)
    return head + body


def test_ccm_parse_maps_code_groups():
    glyphs = [(0.0, 0.0, 0.01, 0.05, 1, 10, 12, 0), (0.01, 0.0, 0.02, 0.05, 0, 9, 11, 1), (0, 0, 0, 0, 0, 0, 7, 0)]
    c = ccm.parse(make_ccm([(65, 66, 0), (32, 32, 2)], glyphs))
    assert c.line_height == 58 and c.page_count == 2
    assert c.glyph(65).advance == 12 and c.glyph(66).page == 1 and c.glyph(32).width == 0
    assert c.glyph(67) is None
    assert ccm.page_texture_names(5) == ["0000", "0001", "0002", "1000", "1001"]


@pytest.mark.parametrize("kwargs,match", [
    ({"magic": 0x20}, "not a CCM"), ({"size_delta": 4}, "size field"),
])
def test_ccm_rejects_bad_headers(kwargs, match):
    with pytest.raises(ccm.CcmError, match=match):
        ccm.parse(make_ccm([(65, 65, 0)], [(0, 0, 0, 0, 0, 1, 1, 0)], **kwargs))


def test_ccm_rejects_bad_tables():
    with pytest.raises(ccm.CcmError, match="out of range"):
        ccm.parse(make_ccm([(65, 70, 0)], [(0, 0, 0, 0, 0, 1, 1, 0)]))
    with pytest.raises(ccm.CcmError, match="page"):
        ccm.parse(make_ccm([(65, 65, 0)], [(0, 0, 0, 0, 0, 1, 1, 5)]))
    with pytest.raises(ccm.CcmError, match="truncated"):
        ccm.parse(b"\x01\x00\x01\x00")


def test_bake_shadow_keeps_white_and_black():
    g = np.zeros((4, 3, 4), np.uint8)
    g[..., :3] = 255
    g[1, 1, 3] = 255
    s = ext.bake_shadow(g, 1, 1, 0.65)
    assert s.shape == (5, 4, 4)
    assert tuple(s[1, 1]) == (255, 255, 255, 255)                 # the glyph, white
    assert s[2, 2, 0] == 0 and abs(int(s[2, 2, 3]) - 166) <= 1   # its shadow, black at 65 %


# --- the DSU1 file -------------------------------------------------------------------------------

def synthetic_extracted(manifest):
    r = np.random.default_rng(7)
    x = ext.Extracted()
    for i, s in enumerate(manifest["sprites"]):
        img = r.integers(0, 256, (int(r.integers(2, 12)), int(r.integers(2, 12)), 4), dtype=np.uint8)
        if s.get("page", "alpha") == "opaque":
            img[..., 3] = 255
        x.sprites.append(ext.Sprite(s["id"], img, s.get("page", "alpha"), additive=i % 9 == 0,
                                    tint=(i, 2 * i % 256, 3, 255)))
    x.sprites.append(ext.Sprite("dup.copy", x.sprites[1].image.copy(), x.sprites[1].page))
    x.sprites.append(ext.Sprite("icon.goods.2010.t", r.integers(0, 256, (6, 5, 4), dtype=np.uint8), "alpha"))
    x.icons.append(ext.IconRef("goods", 2010, "t", "icon.goods.2010.t", 2079))
    for f in manifest["fonts"]:
        x.fonts.append(ext.Font(f["id"], f["name"], f["line_height"], 32, 126))
        for code in range(32, 127):
            img = None if code == 32 else np.full((f["line_height"] + 1, 4, 4), 255, np.uint8)
            x.glyphs.append(ext.GlyphImage(f["id"], code, img, -1 if code == 106 else 0, 80 + code % 3))
    for i, p in enumerate(manifest["places"]):
        x.places.append(ext.Place(p["id"], i, -i, 10 + i, 5))
    x.colors = {k: (i, i, i, 255) for i, k in enumerate(sorted(manifest["colors"]))}
    return x


def test_build_roundtrip_through_container_reader(monkeypatch):
    monkeypatch.setattr(conv, "tex3ds_encode", lambda page, fmt: None)  # no devkitPro needed: fallback format
    m = ext.load_manifest()
    x = synthetic_extracted(m)
    built = conv.build(x, m)
    assert conv.build(x, m).data == built.data  # deterministic
    c = F.read_container(built.data, conv.SKIN_MAGIC, conv.SKIN_VERSION)
    info = c.section("INFO", conv.INFO)
    assert info[0][:3] == (m["version"], 1280, 720)
    pages = c.section("PAGE", conv.PAGE)
    assert [p["format"] for p in built.pages] == ["RGBA4", "RGB565", "RGBA4"]  # ETC1 fell back
    for (w, h, gpu, bpp, _, off, size, crc), cfg in zip(pages, m["pages"]):
        assert off >= c.meta_end and off % 16 == 0 and off + size <= len(built.data)
        assert size == w * h * bpp and zlib.crc32(built.data[off:off + size]) & 0xFFFFFFFF == crc
    sprites = c.section("SPRT", conv.SPRT)
    assert len(sprites) == len(x.sprites)
    by_name = {s[0].rstrip(b"\0").decode(): s for s in sprites}
    # Every sprite's texels, read back from the tiled page, are the image as the format keeps it.
    for s in x.sprites:
        name, page, flags, px, py, pw, ph, _, tint = by_name[s.id]
        w, h, _, _, _, off, size, _ = pages[page]
        fmt = built.pages[page]["format"]
        flat = np.frombuffer(built.data[off:off + size], "<u2")
        texels = atlas.untile(flat, w, h)
        got = atlas.decode(texels[py:py + ph, px:px + pw], fmt)
        assert (got == atlas.decode(atlas.encode(s.image, fmt), fmt)).all(), s.id
        assert flags == (1 if s.additive else 0) and tint == conv.c2d(s.tint)
    # Identical images share one rectangle.
    assert by_name["dup.copy"][3:5] == by_name[x.sprites[1].id][3:5]
    fonts = c.section("FONT", conv.FONT)
    glyphs = c.section("GLYP", conv.GLYP)
    assert [f[0] for f in fonts] == [f["id"] for f in m["fonts"]] and len(glyphs) == 2 * 95
    assert glyphs[0][3:5] == (0, 0) and glyphs[1][3] == 4  # space draws nothing; '!' has its cell
    assert any(g[5] == -1 for g in glyphs)
    icons = c.section("ICON", conv.ICON)
    assert icons == [(1, ord("t"), len(x.sprites) - 1, 2010, 2079, 0)]
    places = c.section("PLAC", conv.PLAC)
    assert places[3][1:] == (3, -3, 13, 5)
    assert len(c.section("COLR", conv.COLR)) == len(m["colors"])


def test_build_rejects_unknown_page():
    m = ext.load_manifest()
    x = synthetic_extracted(m)
    x.sprites[0].page = "nowhere"
    with pytest.raises(atlas.AtlasError, match="unknown page"):
        conv.build(x, m)


def test_name24_limits():
    assert conv.name24("a") == b"a" + b"\0" * 23
    with pytest.raises(ValueError):
        conv.name24("x" * 24)


def test_missing_game_files_are_reported(tmp_path):
    with pytest.raises((ext.ExtractError, FileNotFoundError, OSError)) as e:
        ext.Extractor(tmp_path, ext.load_manifest()).run(strict=True)
    assert "menu" in str(e.value).lower() or "not found" in str(e.value).lower()


# --- the game's own files ------------------------------------------------------------------------

@pytest.fixture(scope="module")
def real_skin(game_dir, tmp_path_factory):
    out = tmp_path_factory.mktemp("ui")
    rep = conv.convert(game_dir, out, compare=False)
    return out, rep


def test_real_skin_resolves_every_entry(real_skin):
    out, rep = real_skin
    assert rep["missing"] == []
    data = (out / "ui_original.dsu").read_bytes()
    c = F.read_container(data, conv.SKIN_MAGIC, conv.SKIN_VERSION)
    names = {s[0].rstrip(b"\0").decode() for s in c.section("SPRT", conv.SPRT)}
    assert set(macro_names("DS_UI_SKIN_SPRITES")) - {"death.banner", "death.sacrifice"} <= names
    assert {p[0].rstrip(b"\0").decode() for p in c.section("PLAC", conv.PLAC)} == set(macro_names("DS_UI_SKIN_PLACES"))
    for p in rep["places"]:
        assert p["source"]["drb"]  # every placement says where in menu.drb it came from


def test_real_skin_icons_come_from_the_params(real_skin):
    _, rep = real_skin
    icons = {(i["space"], i["id"], i["size"]): i["iconId"] for i in rep["icons"]}
    assert icons[("goods", 2010, "t")] == 2079  # Dungeon Cell Key: EquipParamGoods iconId
    assert icons[("goods", 400, "t")] == 2045   # Soul of a Lost Undead
    assert icons[("weapon_model", 204, "t")] == 8  # every EquipParamWeapon row of model 204
    assert icons[("weapon", 202000, "t")] == 8
    assert icons[("weapon", 1452000, "t")] == 123
    assert icons[("weapon", 211000, "t")] == 17  # Drake Sword: EquipParamWeapon iconId
    assert icons[("armor", 393000, "t")] == 1212  # male Knight; female icon is 1241
    assert all(i["source"]["icon_field"] == "iconIdM" for i in rep["icons"] if i["space"] == "armor")
    assert all(i["source"] for i in rep["icons"])


def test_real_skin_is_deterministic(real_skin, game_dir, tmp_path):
    out, rep = real_skin
    rep2 = conv.convert(game_dir, tmp_path, compare=False)
    assert rep2["skin"]["sha256"] == rep["skin"]["sha256"]
    assert (tmp_path / "ui_original.dsu").read_bytes() == (out / "ui_original.dsu").read_bytes()


def test_real_skin_does_not_touch_the_game_dir(real_skin, game_dir):
    out, _ = real_skin
    assert game_dir not in out.parents
