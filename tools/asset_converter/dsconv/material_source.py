"""Apply supported original MTD settings to world meshes, without a new runtime format.

Blend values 0/1/2 are supported by Soulstruct MatDef.from_mtd (opaque/edge/alpha).
Other shader-specific values retain the old classifier and are reported. Supported LDR diffuse
factors are baked into derived diffuse textures, preserving source vertex RGBA. The factor must
multiply both the ambient and lightmap terms of the existing fixed-function combiner.
HDR diffuse gains cannot fit its UNORM8 textures and retain legacy rendering.
This is a fixed-function diffuse approximation, not DSR tone mapping or specular parity.
"""
from dataclasses import replace
import hashlib
from pathlib import Path, PureWindowsPath
import struct

import numpy as np
from soulstruct.base.models.mtd import MTDBND

from . import foliage_sway, texture_flow
from . import formats as F


def material_paths(game_root: Path):
    return [p for p in (game_root / 'mtd' / 'Mtd.mtdbnd.dcx',
                       game_root / 'mtd' / 'MtdPatch.mtdbnd.dcx') if p.is_file()]


def load_material_params(game_root: Path, names) -> dict:
    """Read only the requested definitions, using the same patch precedence as world materials."""
    from soulstruct.base.models.mtd import MTD
    wanted = {PureWindowsPath(n).name.lower() for n in names}
    definitions = {}
    for path in material_paths(game_root):
        for entry in MTDBND.from_path(path).entries:
            name = PureWindowsPath(entry.name).name.lower()
            if name in wanted:
                definitions[name] = entry
    return {n: {p.name: p.value for p in e.to_binary_file(MTD).params} for n, e in definitions.items()}


def character_diffuse_gain(params: dict) -> tuple[float, str]:
    """DSA's existing material float can carry a scalar irradiance gain, including HDR gain.

    Unlike baking into UNORM8 pixels, this applies before lighting clamping. Coloured factors
    need three channels: retain legacy behaviour and explicitly report them rather than average.
    """
    return _character_gain(params, 'g_DiffuseMap', 'diffuse')


def character_specular_gain(params: dict) -> tuple[float, str]:
    """The same scalar gain from the MTD specular factor, for a material drawn with its specular colour."""
    return _character_gain(params, 'g_SpecularMap', 'specular')


def _character_gain(params: dict, prefix: str, kind: str) -> tuple[float, str]:
    try:
        rgb = np.asarray(params[prefix + 'Color'], dtype=np.float64) * float(params[prefix + 'ColorPower'])
        if rgb.shape != (3,) or not np.isfinite(rgb).all() or (rgb < 0).any():
            raise ValueError('invalid gain')
        if not np.array_equal(rgb, np.full(3, rgb[0])):
            return 1.0, 'unsupported coloured factor; legacy gain retained'
        if rgb[0] > np.finfo(np.float32).max:
            raise ValueError('gain outside float32')
        return float(rgb[0]), f'source scalar {kind} gain before lighting clamp'
    except (KeyError, TypeError, ValueError, OverflowError):
        return 1.0, 'missing or invalid factor; legacy gain retained'


def median_texel_luma(image: np.ndarray, uv: np.ndarray) -> float:
    """Median mean-RGB of the texels at source UVs (v = 0 is the top row; nearest, wrapped)."""
    uv = np.asarray(uv, dtype=np.float64) % 1.0
    ys = (uv[:, 1] * image.shape[0]).astype(np.int64) % image.shape[0]
    xs = (uv[:, 0] * image.shape[1]).astype(np.int64) % image.shape[1]
    return float(np.median(image[ys, xs, :3].astype(np.float64).mean(axis=1)))


def _srgb_to_linear(c):
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def _linear_to_srgb(c):
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.maximum(c, 0.0031308) ** (1 / 2.4) - 0.055)


def specular_base_colour(diffuse: np.ndarray, specular: np.ndarray) -> np.ndarray:
    """Diffuse RGB plus the specular map's RGB, summed in linear light; the diffuse alpha (coverage) kept.

    Some DSR metal keeps its colour in g_Specular over a black g_Diffuse (c3460's armour). The runtime
    draws one diffuse texture under the SH/key irradiance, so the reflectance stands in for the
    environment's specular light as if it were as bright as its diffuse light: no view-dependent
    highlight. Where either map is black the other is returned unchanged.
    """
    for image in (diffuse, specular):
        if image.dtype != np.uint8 or image.ndim != 3 or image.shape[-1] != 4:
            raise ValueError('specular base colour requires uint8 HxWx4 pixels')
    if diffuse.shape != specular.shape:
        raise ValueError(f'diffuse {diffuse.shape[:2]} and specular {specular.shape[:2]} sizes differ')
    lin = _srgb_to_linear(diffuse[..., :3] / 255.0) + _srgb_to_linear(specular[..., :3] / 255.0)
    result = diffuse.copy()
    result[..., :3] = np.rint(255 * _linear_to_srgb(np.minimum(lin, 1.0))).astype(np.uint8)
    return result


def specular_base_texture_name(diffuse: str, specular: str) -> str:
    """Deterministic, <=30 ASCII chars, never a source texture name (like tinted_texture_name)."""
    prefix = ''.join(c.lower() if c.isascii() and (c.isalnum() or c in '_-') else '_'
                     for c in diffuse[:12])
    token = hashlib.blake2b(b'specular-base-v1\0' + diffuse.encode('utf-8') + b'\0' + specular.encode('utf-8'),
                            digest_size=8).hexdigest()
    return f'{prefix}_s{token}'


def _ldr_factor(rgb):
    factor = np.asarray(rgb, dtype=np.float64)
    if factor.shape != (3,) or not np.isfinite(factor).all() or (factor < 0).any() or (factor > 1).any():
        raise ValueError('diffuse texture factor must be three finite values in [0, 1]')
    return factor


def tinted_texture_name(source: str, rgb) -> str:
    """Deterministic, <=30 ASCII chars: fits the existing DSM name/path fields and cache keys."""
    factor = _ldr_factor(rgb)
    prefix = ''.join(c.lower() if c.isascii() and (c.isalnum() or c in '_-') else '_'
                     for c in source[:12])
    token = hashlib.blake2b(b'ldr-diffuse-v1\0' + source.encode('utf-8') + struct.pack('<3d', *factor),
                            digest_size=8).hexdigest()
    return f'{prefix}_m{token}'


def tint_texture(image: np.ndarray, rgb) -> np.ndarray:
    """Existing LDR/UNORM colour policy; preserve alpha exactly and never mutate decoded pixels."""
    factor = _ldr_factor(rgb)
    if image.dtype != np.uint8 or image.ndim != 3 or image.shape[-1] != 4:
        raise ValueError('diffuse tint requires uint8 HxWx4 pixels')
    result = image.copy()
    result[..., :3] = np.rint(image[..., :3].astype(np.float64) * factor).astype(np.uint8)
    return result


def wet_tint(tint: np.ndarray, params: dict) -> np.ndarray:
    """The tint of a surface whose colour comes from two sides: A12_Wet Ground[DSB][L] is an orange diffuse under a blue
    mirror light ten times as strong, a grey wet rock together. The port draws no mirror light, so such a tint takes the
    hue of both and keeps the brightness of the diffuse one."""
    try:
        mirror = np.asarray(params['g_SpecularMapColor'], dtype=np.float64)
        power = float(params['g_SpecularMapColorPower'])
    except (KeyError, TypeError, ValueError):
        return tint
    if tint.min() > 0.2 * tint.max() or mirror.shape != (3,) or not np.isfinite(mirror).all() or mirror.min() <= 0 or not power >= 5:
        return tint
    both = tint / tint.max() + mirror / mirror.max()
    return both * tint.mean() / both.mean()


def apply_definition(mesh, params: dict) -> dict:
    key = mesh.material.key
    if key is None:
        return {}
    result = {'mtd': key.mtd, 'source_blend': params.get('g_BlendMode'), 'old_blend': key.blend}
    mapping = {0: F.BLEND_OPAQUE, 1: F.BLEND_ALPHATEST, 2: F.BLEND_ALPHA}
    mode = params.get('g_BlendMode')
    if mode in mapping:
        blend = mapping[mode]
        mesh.material.key = replace(key, blend=blend,
                                    pass_=F.PASS_TRANSPARENT if blend == F.BLEND_ALPHA else F.PASS_OPAQUE)
    else:
        result['unsupported_blend'] = mode
    result['blend'] = mesh.material.key.blend
    if getattr(mesh, 'sway', None) is not None and not foliage_sway.moves(params):
        mesh.sway = None
        if 'g_WindStrength' in params:
            result['sway_status'] = 'unsupported wind speed, strength or verticality; the plant stands still'
    flow, status = texture_flow.bits(params)
    if status:
        mesh.material.key = replace(mesh.material.key, sway=flow)
        result['flow_status'] = status
    try:
        tint = np.asarray(params['g_DiffuseMapColor'], dtype=np.float64) * float(params['g_DiffuseMapColorPower'])
        if tint.shape != (3,) or not np.isfinite(tint).all() or (tint < 0).any():
            raise ValueError('invalid diffuse tint')
        tint = wet_tint(tint, params)
        result['diffuse_rgb'] = tint.tolist()
        if (tint > 1).any():
            result['diffuse_status'] = 'unsupported HDR gain; legacy RGB retained'
        else:
            textures = []
            replacements = {}
            # The supported blend path lerps the two diffuse layers by vertex alpha.
            # A common diffuse factor commutes with that lerp; lightmaps stay untinted.
            for slot in ('diffuse', 'diffuse2'):
                source = getattr(mesh.material.key, slot)
                if not source or np.array_equal(tint, np.ones(3)):
                    continue
                name = tinted_texture_name(source, tint)
                replacements[slot] = name
                textures.append({'name': name, 'source': source, 'rgb': tint.tolist()})
            mesh.material.key = replace(mesh.material.key, **replacements)
            result['texture_tints'] = textures
            result['diffuse_status'] = 'LDR factor baked into diffuse textures; source vertex RGBA retained'
    except (KeyError, TypeError, ValueError):
        result['diffuse_status'] = 'missing or invalid factor; legacy RGB retained'
    return result


def apply_material_sources(models, game_root: Path) -> dict:
    paths = material_paths(game_root)
    # Later patch entries take precedence over the base archive. Both remain read-only.
    definitions = {}
    for path in paths:
        binder = MTDBND.from_path(path)
        for entry in binder.entries:
            definitions[PureWindowsPath(entry.name).name.lower()] = entry
    cache = {}
    records = []
    texture_tints = {}
    missing = set()
    from soulstruct.base.models.mtd import MTD
    for model in models:
        for mesh in model.meshes:
            if mesh.material.key is None:
                continue
            name = PureWindowsPath(mesh.material.key.mtd).name.lower()
            if name not in definitions:
                missing.add(name)
                continue
            if name not in cache:
                mtd = definitions[name].to_binary_file(MTD)
                cache[name] = {p.name: p.value for p in mtd.params} | {'shader': str(mtd.shader_path)}
            record = {'model': model.name, 'mesh': mesh.mesh_index,
                      **apply_definition(mesh, cache[name])}
            for tint in record.get('texture_tints', []):
                previous = texture_tints.setdefault(tint['name'], tint)
                if previous != tint:
                    raise ValueError(f'diffuse texture variant collision: {tint["name"]}')
            records.append(record)
    return {'archives': [str(p.relative_to(game_root)) for p in paths],
            'missing': sorted(missing), 'meshes': records, 'texture_tints': texture_tints,
            'limitations': ['No source SPX execution, tone mapping or specular response.',
                            'Diffuse factors use the existing LDR/UNORM path, not native HDR/sRGB tone mapping.',
                            'HDR tint and unsupported blend modes retain legacy behavior.']}
