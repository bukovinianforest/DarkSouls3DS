"""Append the original Parish gate lever motion to each playable Burg appearance."""
import argparse
import hashlib
import json
from pathlib import Path

from .. import formats as F, player
from ..gameparam import scan_gameparam
from ..profiles import PROFILES
from ..textures import Tex3dsConverter
from ..validate import validate_character_bytes
from .critical_resources import append_motions


def export(game, base, output, tex3ds):
    rel = Path('maps/m10_01_00_00/chars/c0000')
    appearances = sorted((base/rel).glob('c0000*.dsa'))
    if not appearances:
        raise ValueError('missing Burg player appearances')
    donor = output/'player-lever-donor'
    donor.mkdir(parents=True, exist_ok=True)
    t, _ = scan_gameparam(game)
    result = player.convert_player(game, t, player.DEFAULT_PLAYER, donor,
                                   Tex3dsConverter(tex3ds,output/'cache/textures',4),
                                   PROFILES['low'], anim_ids=(8000,))
    motion = (donor/'c0000.dsa').read_bytes()
    source = F.read_character(motion)
    clips = source.section('ANIM', F.CHAR_ANIM)
    if result.stats['missing_animations'] or [row[0] for row in clips] != [8000]:
        raise ValueError('missing source gate lever motion')
    rows = []
    for p in appearances:
        blob = p.read_bytes()
        old = F.read_character(blob)
        if old.section('INFO',F.CHAR_INFO)[0][2] != source.section('INFO',F.CHAR_INFO)[0][2]:
            raise ValueError(f'{p.name}: player animation track mismatch')
        out = append_motions(blob, motion)
        validation = validate_character_bytes(out, p.parent)
        if validation['errors']:
            raise ValueError(validation['errors'])
        target = output/rel/p.name
        target.parent.mkdir(parents=True,exist_ok=True)
        target.write_bytes(out)
        rows.append(dict(path=str(rel/p.name),bytes=len(out),sha256=hashlib.sha256(out).hexdigest(),
                         original_sha256=hashlib.sha256(blob).hexdigest()))
    (output/'player-lever-manifest.json').write_text(json.dumps(rows,indent=2)+'\n')


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ('game','base','output','tex3ds'):
        parser.add_argument('--'+key, required=True, type=Path)
    export(**vars(parser.parse_args()))
