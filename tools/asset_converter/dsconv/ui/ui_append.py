"""Append a small UI subset in an existing non-font RGBA4 page's unused pixels.

Reuse the skin's indices, pages, font and packed resources. This offline helper
defaults to refusing GPU growth, using blank strips or padded sprite gaps.
An explicit opt-in may append one bounded
RGBA4 page (at most 128x128), preserving all existing pages and references.
"""
import hashlib
import zlib
import numpy as np
from .. import formats as F
from . import ui_atlas as atlas
from .ui_convert import SKIN_MAGIC, SKIN_VERSION, PAGE, SPRT, FONT, ICON, PLAC, COLR, name24, c2d
from .ui_extract import SPACES


def append_subset(source: bytes, subset, *, allow_new_page=False):
    old = F.read_container(source, SKIN_MAGIC, SKIN_VERSION)
    pages = list(old.section('PAGE', PAGE))
    sprites = old.section('SPRT', SPRT)
    indices = {r[0].split(b'\0')[0].decode(): i for i, r in enumerate(sprites)}
    additions = [s for s in subset.sprites if s.id not in indices]
    if len({s.id for s in subset.sprites}) != len(subset.sprites) or subset.missing:
        raise ValueError('invalid or incomplete UI subset')
    font_pages = {r[2] for r in old.section('FONT', FONT)}
    blobs = [old.data[r[5]:r[5]+r[6]] for r in pages]
    selected = None;mode='strip';added_gpu_bytes=0
    for page_index, page in enumerate(pages):
        if page_index in font_pages or page[2:4] != (F.GPU_RGBA4, 2):
            continue
        # Every existing reference is kept, including its two-texel filtering
        # border. No font may use this page, so SPRT describes all consumers.
        left = max((r[3]+r[5]+2 for r in sprites if r[1] == page_index), default=0)
        width, height = page[0]-left, page[1]
        if width <= 0:
            continue
        items = [atlas.PackItem(s.id, s.image.shape[1], s.image.shape[0]) for s in additions]
        if not atlas.pack(items, width, height, 2):
            continue
        texels = atlas.untile(np.frombuffer(blobs[page_index], dtype='<u2'), page[0], height).copy()
        if np.any(texels[:, left:]):
            continue
        patch = atlas.compose(items, {s.id: s.image for s in additions}, width, height, 2)
        texels[:, left:] = atlas.encode(patch, 'RGBA4')
        blobs[page_index] = atlas.tile(texels).astype('<u2').tobytes()
        selected = page_index, left, items
        break
    if selected is None:
        # Preserve old UVs and padding. Reuse the atlas packer's free rectangles
        # when an older shelf left holes but no whole right-hand strip remains.
        for page_index, page in enumerate(pages):
            if page_index in font_pages or page[2:4] != (F.GPU_RGBA4, 2):
                continue
            reserved=[]
            for r in sprites:
                if r[1]!=page_index:continue
                x,y=max(0,r[3]-2),max(0,r[4]-2)
                reserved.append((x,y,min(page[0],r[3]+r[5]+2)-x,min(page[1],r[4]+r[6]+2)-y))
            items=[atlas.PackItem(s.id,s.image.shape[1],s.image.shape[0]) for s in additions]
            if not atlas.pack_around(items,page[0],page[1],2,reserved):continue
            texels=atlas.untile(np.frombuffer(blobs[page_index],dtype='<u2'),page[0],page[1]).copy()
            if any(np.any(texels[i.y-2:i.y+i.height+2,i.x-2:i.x+i.width+2]) for i in items):continue
            patch=atlas.encode(atlas.compose(items,{s.id:s.image for s in additions},page[0],page[1],2),'RGBA4')
            for i in items:
                area=np.s_[i.y-2:i.y+i.height+2,i.x-2:i.x+i.width+2]
                texels[area]=patch[area]
            blobs[page_index]=atlas.tile(texels).astype('<u2').tobytes()
            selected=page_index,0,items;mode='gaps';break
    if selected is None and allow_new_page:
        if len(pages)>=8:raise ValueError('UI skin page capacity exceeded')
        items=[atlas.PackItem(s.id,s.image.shape[1],s.image.shape[0])for s in additions]
        width,height=atlas.pack_smallest(items,128,128,2)
        if not atlas.pack(items,width,height,2):raise ValueError('bounded UI addition page cannot fit')
        patch=atlas.compose(items,{s.id:s.image for s in additions},width,height,2)
        blob=atlas.texture_bytes(patch,'RGBA4');page_index=len(pages)
        pages.append((width,height,F.GPU_RGBA4,2,0,0,len(blob),0));blobs.append(blob)
        selected=page_index,0,items;mode='new_page';added_gpu_bytes=len(blob)
    if selected is None:
        raise ValueError('UI subset does not fit a blank non-font RGBA4 strip')
    page_index, left, items = selected
    packed = {i.key: i for i in items}
    raw, count = old.section('SPRT')
    for s in additions:
        i = packed[s.id]
        indices[s.id] = count
        raw += SPRT.pack(name24(s.id), page_index, int(s.additive), left+i.x, i.y,
                         i.width, i.height, 0, c2d(s.tint))
        count += 1
    replacements = {'SPRT': (raw, count)}
    raw, count = old.section('ICON')
    known = {(r[0], r[1], r[3]): r for r in old.section('ICON', ICON)}
    for icon in subset.icons:
        key = SPACES[icon.space], ord(icon.size), icon.id
        if key in known:
            if known[key][4] != icon.icon_id:
                raise ValueError('existing item icon conflicts with original source')
            continue
        raw += ICON.pack(key[0], key[1], indices[icon.sprite], key[2], icon.icon_id, 0)
        count += 1
    replacements['ICON'] = raw, count
    for tag, record, rows in [('PLAC', PLAC, [(p.id, p.x, p.y, p.w, p.h) for p in subset.places]),
                              ('COLR', COLR, [(key, c2d(value)) for key, value in subset.colors.items()])]:
        raw, count = old.section(tag)
        known = {r[0]: r for r in old.section(tag, record)}
        for row in rows:
            value = (name24(row[0]), *row[1:])
            if value[0] in known:
                if known[value[0]] != value:
                    raise ValueError(f'conflicting original {tag} binding')
                continue
            raw += record.pack(*value)
            count += 1
        replacements[tag] = raw, count
    writer = F.ContainerWriter(SKIN_MAGIC, SKIN_VERSION)
    for blob in blobs:
        writer.add_blob(blob)
    for tag in old.sections:
        data, count = replacements.get(tag, old.section(tag))
        if tag=='PAGE':data,count=bytes(PAGE.size*len(pages)),len(pages)
        writer.add_section(tag, data, count)
    offsets = writer.layout()[2]
    records = []
    for i, row in enumerate(pages):
        value = list(row)
        value[5] = offsets[i]
        value[7] = zlib.crc32(blobs[i]) & 0xffffffff
        records.append(PAGE.pack(*value))
    next(s for s in writer.sections if s.tag == 'PAGE').payload = b''.join(records)
    result = writer.build()
    return result, dict(source_sha256=hashlib.sha256(source).hexdigest(),
                        sha256=hashlib.sha256(result).hexdigest(), added_gpu_bytes=added_gpu_bytes,
                        page=page_index, free_strip_left=left, packing=mode,
                        rectangles=[dict(id=i.key,x=left+i.x,y=i.y,width=i.width,height=i.height)for i in items],
                        added_sprites=[s.id for s in additions],
                        source=[dict(id=s.id, **s.source) for s in subset.sprites])
