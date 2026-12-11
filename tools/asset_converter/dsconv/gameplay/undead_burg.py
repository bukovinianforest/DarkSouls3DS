"""Numeric source inventory for the first Burg route; no event interpreter or invented IDs.

The two maps share the m10 coordinate frame. Their MSB ConnectCollision entries
request neighbouring map residency, not a warp to a respawn point. The port uses
those collision identities for its single-resident-map handoff.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path

from .sources import Sources
from . import event_data as E, npc_data as N
from .. import coords

MAP = "m10_01_00_00"


def extract(game_dir: Path, out: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    src = Sources.open(game_dir)
    msb = MSB.from_path(src.path(f"map/MapStudio/{MAP}.msb"))
    firelink = MSB.from_path(src.path("map/MapStudio/m10_02_00_00.msb"))
    script = E.load_script(src, f"event/{MAP}.emevd.dcx", MAP)
    def anchor(p):
        return dict(position=[float(v) for v in coords.game_point_to_runtime(p.translate)],
                    yaw=coords.game_yaw_to_runtime(p.rotate.y))
    def connections(m):
        return [dict(name=p.name, collision=p.collision.name, map=list(p.connected_map_id),
                     **anchor(p)) for p in m.connect_collisions if p.collision]
    spawns = [dict(entity=int(p.entity_id), region=p.spawn_point_region.name,
                   **anchor(p.spawn_point_region)) for p in msb.spawn_points]
    registrations = [dict(event=e.event_id, **c.to_dict()) for e in script.events.values()
                     for c in e.calls if c.name == "RegisterBonfire"]
    # Numeric identity is checked against both EMEVD and the MSB, not inferred
    # from nearest spawn/object at runtime.
    first = next(p for p in msb.objects if p.entity_id == 1011962)
    proxy = next(p for p in msb.characters if p.entity_id == 1010962)
    registration = next(r for r in registrations if r["args"]["obj"] == first.entity_id)
    checkpoint = next(s for s in spawns if s["entity"] == 1012962)
    entry = next(s for s in spawns if s["entity"] == 1012960)
    # Undead Parish bonfire: EMEVD 11010008 RegisterBonfire(11010960, 1011964); talk proxy c1000_0005
    # (1010964, ESD t100104); SpawnPointEvent 1012964 (region 復活ポイント04, 1.5 m from the bonfire).
    parish_object = next(p for p in msb.objects if p.entity_id == 1011964)
    parish_proxy = next(p for p in msb.characters if p.entity_id == 1010964)
    parish_registration = next(r for r in registrations if r["args"]["obj"] == parish_object.entity_id)
    parish_checkpoint = next(s for s in spawns if s["entity"] == 1012964)
    from .. import collision as C
    from ..gamedir import detect_game, find_map_sources
    import numpy as np
    nav=[]
    for m, name in ((msb,MAP),(firelink,'m10_02_00_00')):
        sources=find_map_sources(detect_game(game_dir),name)
        src.path(str(sources.nvmbnd.relative_to(src.root)))
        c=C.CollisionData();C.load_navmesh(m,sources.nvmbnd,c);nav.append(c)
    # The first-route seam is shared by n1070B1 and n0030B2_0000. Verify
    # two coincident boundary vertices in the original NVM, not an authored box.
    def vertices(c,m,part):
        index=next(i for i,p in enumerate(m.navmeshes) if p.name==part)
        ids=sorted({v for t in c.nav_triangles if t[3]==index for v in t[0]})
        return index,ids,c.nav_vertices[ids]
    bi,bids,bv=vertices(nav[0],msb,'n1070B1')
    fi,fids,fv=vertices(nav[1],firelink,'n0030B2_0000')
    pairs=[(int(bids[i]),int(fids[j])) for i,v in enumerate(bv)
           for j in np.flatnonzero(np.linalg.norm(fv-v,axis=1)<0.001)]
    if len(pairs)!=2:raise ValueError('first Burg shared NVM boundary changed')
    ids={p[0] for p in pairs}
    triangle=next(t for t in nav[0].nav_triangles if t[3]==bi and ids.issubset(t[0]))
    a,b=(nav[0].nav_vertices[p[0]] for p in pairs)
    third=nav[0].nav_vertices[next(v for v in triangle[0] if v not in ids)]
    normal=np.array([-(b-a)[2],0,(b-a)[0]]);normal/=np.linalg.norm(normal)
    if np.dot(third-(a+b)/2,normal)<0:normal=-normal
    for m,part,target in ((firelink,'h0030B2_0000',[10,1,-1,-1]),(msb,'h1070B1',[10,2,-1,-1])):
        if not any(c.collision and c.collision.name==part and list(c.connected_map_id)==target for c in m.connect_collisions):
            raise ValueError('source ConnectCollision binding changed')
    seam=dict(firelink_collision='h0030B2_0000',burg_collision='h1070B1',
        burg_nav='n1070B1',firelink_nav='n0030B2_0000',vertex_pairs=pairs,
        a=a.tolist(),b=b.tolist(),into_burg=normal.tolist(),
        policy='single-resident map handoff at the shared source NVM edge; coordinates and yaw preserved; no warp region')
    # NVM overlap extends beyond Firelink's physical HKX floor. The native game
    # keeps both maps resident. A single-map port must hand off at the HKX join,
    # before that floor ends, rather than at the later NVM connectivity edge.
    hkx=[]
    for m,name in ((msb,MAP),(firelink,'m10_02_00_00')):
        sources=find_map_sources(detect_game(game_dir),name)
        src.path(str(sources.hkx_hi.relative_to(src.root)))
        src.path(str(sources.hkx_hi.with_suffix('.hkxbdt').relative_to(src.root)))
        hkx.append(C.load_collision(m,sources.hkx_hi))
    index=77261  # audited source triangle in h1070B1; an array index, not an entity ID
    collision=hkx[0];triangle=collision.triangles[index]
    if collision.parts[int(collision.tri_part[index])].name!='h1070B1' or not collision.tri_flags[index]&1:
        raise ValueError('source HKX entry floor identity changed')
    inside,cb,ca=collision.vertices[triangle]
    middle=(ca+cb)/2
    if not (2.2<float(np.linalg.norm(ca-cb))<2.4 and float(np.linalg.norm(middle-(a+b)/2))<3):
        raise ValueError('source HKX entry edge changed')
    # Check the opposite Firelink boundary: the step is ~0.07 m, not a drop.
    old=hkx[1];old_index=39306
    if old.parts[int(old.tri_part[old_index])].name!='h0030B2_0000':
        raise ValueError('source Firelink HKX entry floor identity changed')
    _,oa,ob=old.vertices[old.triangles[old_index]]
    line=ob-oa;line[1]=0;delta=middle-oa;delta[1]=0
    t=float(np.dot(delta,line)/np.dot(line,line))
    if not 0<t<1 or np.linalg.norm(delta-line*t)>.2 or abs(float(middle[1]-oa[1]))>.15:
        raise ValueError('source floor join no longer continuous')
    normal=np.array([-(cb-ca)[2],0,(cb-ca)[0]]);normal/=np.linalg.norm(normal)
    if np.dot(inside-middle,normal)<0:normal=-normal
    seam['nav_edge']={k:seam[k] for k in ('a','b','into_burg')}
    seam.update(a=ca.tolist(),b=cb.tolist(),into_burg=normal.tolist(),
        firelink_a=oa.tolist(),firelink_b=ob.tolist(),
        hkx_burg_triangle=index,hkx_firelink_triangle=old_index,
        floor_step=float(middle[1]-oa[1]),floor_join_gap=float(np.linalg.norm(delta-line*t)),
        policy='single-resident handoff at the destination HKX floor edge in each direction; preserve live position/yaw; NVM edge is later')
    if first.model.name != "o0200" or proxy.model.name != "c1000":
        raise ValueError("Burg bonfire source binding changed")
    if not any(i.event_id == registration["event"] and i.caller == 0 for i in script.instances):
        raise ValueError("bonfire registration event is not called by constructor")
    if (parish_object.model.name != "o0200" or parish_proxy.model.name != "c1000" or
            parish_registration["event"] != registration["event"] or parish_proxy.talk_id != 100104):
        raise ValueError("Parish bonfire source binding changed")
    import math
    if math.dist(parish_checkpoint["position"], anchor(parish_object)["position"]) > 3.0:
        raise ValueError("Parish bonfire spawn point is no longer next to its bonfire")
    falls = [dict(name=p.name, hit_filter=int(p.hit_filter_id), disable_flag=0)
             for p in msb.collisions if int(p.hit_filter_id) in (13, 14, 15)]
    treasures = []
    for t in msb.treasures:
        if t.treasure_part:
            treasures.append(dict(part=t.treasure_part.name, entity=int(t.treasure_part.entity_id),
                **anchor(t.treasure_part), lots=[v for v in (t.item_lot_1,t.item_lot_2,t.item_lot_3,t.item_lot_4,t.item_lot_5) if v>0],
                hidden=t.is_hidden, chest=t.is_in_chest, supported=False))
    data = dict(version=1,map=MAP, entry=entry, checkpoint=checkpoint,seam=seam,
        bonfire=dict(object=int(first.entity_id), proxy=int(proxy.entity_id),
                     flag=registration["args"]["bonfire_flag"], event=registration["event"],
                     object_anchor=anchor(first), interaction=anchor(proxy)),
        parish_bonfire=dict(object=int(parish_object.entity_id), proxy=int(parish_proxy.entity_id),
                            flag=parish_registration["args"]["bonfire_flag"], event=parish_registration["event"],
                            object_anchor=anchor(parish_object), interaction=anchor(parish_proxy),
                            checkpoint=parish_checkpoint),
        bonfire_registrations=registrations, spawns=spawns,
        connections=connections(msb), firelink_connections=connections(firelink),
        placements=N.character_placements(msb), treasures=treasures, fall_triggers=falls,
        counts=dict(map_parts=len(msb.map_pieces),objects=len(msb.objects),
                    collisions=len(msb.collisions),navmeshes=len(msb.navmeshes),characters=len(msb.characters)),
        parts=[dict(name=p.name,model=p.model.name if p.model else None,**anchor(p),
                    scale=[float(v) for v in p.scale],draw_groups=sorted(p.draw_groups.enabled_bits),
                    display_groups=sorted(p.display_groups.enabled_bits)) for p in msb.map_pieces],
        unsupported=["Later Burg/Parish events and bosses", "Merchant/quest dialogue", "Enemy spawn/combat acceptance", "Treasure awarding"],
        sources=src.manifest())
    out.mkdir(parents=True,exist_ok=True)
    (out/"undead-burg.json").write_text(json.dumps(data,indent=2)+"\n")
    return data


def write_header(data: dict, path: Path):
    b=data['bonfire'];p=b['interaction']['position'];cp=data['checkpoint'];pb=data['parish_bonfire']
    lines=['// Generated by dsconv.gameplay.undead_burg; numeric source metadata only.',
           '#pragma once','#include <cstdint>','namespace ds::gameplay::burg_source {',
           f'constexpr uint32_t kEntrySpawn={data["entry"]["entity"]}, kBonfire={b["object"]}, kBonfireFlag={b["flag"]}, kCheckpoint={cp["entity"]};',
           'constexpr float kBonfirePosition[3]={'+','.join(f'{v:.8f}f' for v in p)+'};',
           f'constexpr uint32_t kParishBonfire={pb["object"]}, kParishBonfireFlag={pb["flag"]}, kParishCheckpoint={pb["checkpoint"]["entity"]};',
           'constexpr float kParishBonfirePosition[3]={'+','.join(f'{v:.8f}f' for v in pb['interaction']['position'])+'};',
           'struct FallPart { const char* name; uint8_t hit_filter; uint32_t disable_flag; };',
           'constexpr FallPart kFallParts[]={']
    lines += [f'{{"{p["name"]}",{p["hit_filter"]},0}},' for p in data['fall_triggers']]
    lines+=['};']
    for key,name in [('a','kSeamA'),('b','kSeamB'),('into_burg','kIntoBurg'),
                     ('firelink_a','kFirelinkSeamA'),('firelink_b','kFirelinkSeamB')]:
        lines+=['constexpr float '+name+'[3]={'+','.join(f'{v:.8f}f' for v in data['seam'][key])+'};']
    lines += ['} // namespace ds::gameplay::burg_source','']
    path.parent.mkdir(parents=True,exist_ok=True);path.write_text('\n'.join(lines))


def main():
    p=argparse.ArgumentParser();p.add_argument('--game-dir',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True);p.add_argument('--header',type=Path)
    a=p.parse_args();data=extract(a.game_dir,a.out)
    if a.header:write_header(data,a.header)


if __name__ == '__main__':main()
