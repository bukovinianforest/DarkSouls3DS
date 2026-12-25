"""Bounded DS1R FXR1 reader for the two existing player bomb families.

Binary layout reference: SoulsFormatsNEXT e25d1a5, FXR1 (pointer padding is NOT
part of an integer). No source effect payload is embedded in this module.
Unknown field/action types fail closed instead of silently producing a proxy.
"""
import math
import struct

LAYOUTS = {28: 'EmitterDegree:F EmitterSpread:F EmitterSpeed:F EmitterDirectionMode:v', 31: 'EmitterRadius:F EmitterDegree:F EmitterSpread:F EmitterSpeed:F EmitterDistributionMode:i EmitterMovementMode:i', 32: 'EmitterSizeX:F EmitterSizeY:F EmitterSizeZ:F EmitterDegree:F EmitterSpread:F EmitterSpeed:F EmitterDistributionMode:i EmitterMovementMode:i', 55: 'Gravity:F MovementFalloff:F MovementFalloffMult:F _:i PhaseShift:f', 59: 'Unk1:f _:i TextureID:i _:i OrientationMode:i BlendMode:i ScaleX:F ScaleY:F RotX:F RotY:F RotZ:F AnimFrameSliceCountPerRow:i AnimFrameTotalCount:i AnimFrameInitial:F AnimFrameTimeline:F UVShiftX:F UVShiftY:F ColorR:F ColorG:F ColorB:F ColorA:F Unk8:i Unk9:i _:i Unk10:i Unk11:f DS1R_Unk12:i', 61: '_:i _:i ModelID:i Orientation:i BlendMode:i Unk3_1:i Unk3_2:v Scale1X:F Scale1Y:F Scale1Z:F _:i _:i Unk5:i Unk6:f _:v Unk7:F AnimFrameSliceCountPerRow:i AnimFrameTotalCount:i AnimFrameInitial:F AnimFrameTimeline:F UVShiftX:F UVShiftY:F UVScrollX:F UVScrollY:F ColorR:F ColorG:F ColorB:F ColorA:F Unk11:i Unk12:i _:i _:i', 71: 'Duration:f DurationMult:f LifetimeVariance:f AttachedBool:i RenderDepth:f _:i TextureID:i Unk7:i OrientationMode:i BlendMode:i Unk10:i _:i Scale1X:F Scale1Y:F Scale2X:F Scale2Y:F RotX:F RotY:F RotZ:F RotSpeedX:F RotSpeedY:F RotSpeedZ:F AnimFrameSliceCountPerRow:i AnimFrameTotalCount:i AnimFrameInitial:F AnimFrameTimeline:F Color1R:F Color1G:F Color1B:F Color1A:F Color2R:F Color2G:F Color2B:F Color2A:F DS1R_UnkA1:i DS1R_UnkA2:i DS1R_UnkA3:i DS1R_UnkA4:i Unk15:i _:i _:i _:i _:i Unk16:i Unk17:i Unk18:i Unk19:f AlphaMode:i Saturation:f Unk22:i', 84: 'Gravity:F MovementFalloff:F MovementFalloffMult:F _:i PhaseShift:f TurnAngle:F TurnInterval:v', 108: 'Duration:f DurationMult:f LifetimeVariance:f AttachedBool:i Unk5:f _:i ModelID:i OrientationMode:i BlendMode:i Unk8:i DS1R_Unk8B:v Scale1X:F Scale1Y:F Scale1Z:F Scale2X:F Scale2Y:F Scale2Z:F RotX:F RotY:F RotZ:F RotSpeedX:F RotSpeedY:F RotSpeedZ:F AnimFrameSliceCountPerRow:i AnimFrameTotalCount:i AnimFrameInitial:F AnimFrameTimeline:F UVOffsetX:F UVOffsetY:F UVScrollX:F UVScrollY:F Color1R:F Color1G:F Color1B:F Color1A:F Color2R:F Color2G:F Color2B:F Color2A:F Unk12:i Unk13:i Unk14:i Unk15:f Unk16:v'}

class Reader:
    layouts=LAYOUTS
    def __init__(self, data):
        self.data=data
        if data[:8]!=b'FXR\0\0\0\1\0' or not 48<=len(data)<=1048576:
            raise ValueError('requires bounded wide little-endian FXR1')
    def read(self,fmt,at):
        if at<0 or at+struct.calcsize('<'+fmt)>len(self.data):raise ValueError('FXR reference outside file')
        values=struct.unpack_from('<'+fmt,self.data,at)
        if any(isinstance(x,float) and not math.isfinite(x) for x in values):raise ValueError('nonfinite FXR value')
        return values
    def integer(self,at):
        value,padding=self.read('iI',at)
        if padding not in (0,0xcdcdcdcd):raise ValueError('invalid FXR wide integer padding')
        return value
    def field(self,at):
        kind,ptr=self.integer(at),self.integer(at+8)
        if kind==28:return dict(kind=kind)
        if kind in (24,25):return dict(kind=kind,values=self.read('f'*(1 if kind==24 else 3),ptr))
        if kind not in (4,5,8,16,17):raise ValueError(f'unsupported bomb FXR field {kind}')
        n=self.read('I',ptr)[0]
        if not 1<=n<=64:raise ValueError('invalid curve length')
        times=self.read('f'*n,ptr+4);values=self.read('f'*n,ptr+4+4*n)
        if list(times)!=sorted(times):raise ValueError('unordered curve')
        result=dict(kind=kind,times=times,values=values)
        if kind==8:result['tangents']=self.read('f'*(2*n),ptr+4+8*n)
        if kind in (5,17):result['range']=self.read('ff',ptr+4+8*n)
        return result
    def container(self,at):
        if not at:return dict(at=0,nodes=[],data=0,modifier=0)
        ptr=self.integer(at);n,n2=self.read('II',at+8)
        if n!=n2 or n>128:raise ValueError('invalid FXR container')
        return dict(at=at,nodes=[self.integer(ptr+i*8) for i in range(n)],data=self.integer(at+24),modifier=self.integer(at+32))
    def action(self,container):
        at=container['data']
        if not at:return None
        kind,size=self.read('ii',at)
        if self.integer(at+32)!=container['at'] or size<40 or at+size>len(self.data):raise ValueError('invalid action ownership')
        if kind not in self.layouts:return dict(kind=kind,unsupported=True)
        pos=at+40;fields={}
        for item in self.layouts[kind].split():
            name,typ=item.split(':')
            value=self.field(pos) if typ=='F' else self.integer(pos) if typ=='v' else self.read(typ,pos)[0]
            if name!='_':fields[name]=value
            pos+=16 if typ=='F' else 8 if typ=='v' else 4
        return dict(kind=kind,fields=fields,at=at)
    def node(self,at):
        kind=self.integer(at)
        if kind in (1,68):return self.read('i',at+8)[0]
        if kind==70:return self.read('f',at+8)[0]
        if kind in (37,38):return self.container(self.integer(at+16))
        if kind==5:
            tp,vp,n=[self.integer(at+i) for i in (8,16,24)]
            if not 1<=n<=64:raise ValueError('invalid int sequence')
            return self.read('i'*n,vp)[0]
        raise ValueError(f'unsupported control node {kind}')
    def actions(self):
        table,count=self.read('II',16);found=[]
        if count>len(self.data)//8:raise ValueError('invalid pointer table')
        for i in range(count):
            at=self.integer(table+i*8)-32
            if at<48 or at+40>len(self.data):continue
            kind,size=self.read('ii',at)
            if kind not in self.layouts or size<40 or at+size>len(self.data):continue
            parent=self.integer(at+32)
            if parent<=0 or parent+40>len(self.data):continue
            if self.integer(parent+24)!=at:continue
            found.append(self.action(self.container(parent)))
        return found
    def layers(self):
        root=self.integer(8)
        if self.integer(root)!=133:raise ValueError('missing FXR root')
        result=[];seen=set()
        def walk(c):
            if c['at'] in seen:return
            seen.add(c['at'])
            for at in c['nodes']:
                kind=self.integer(at)
                if kind not in (37,38):continue
                ident=self.integer(at+8);child=self.container(self.integer(at+16))
                if kind==37 and ident in (2023,2101):
                    n=child['nodes'];vals=lambda i:self.node(n[i])
                    action=self.action(vals(11 if ident==2023 else 4))
                    if action and action.get('kind') in (59,71,108):
                        row=dict(action=action,delay=vals(5 if ident==2023 else 3))
                        if ident==2023:
                            mod=child['modifier'];mk=self.read('i',mod)[0]
                            if mk!=2:raise ValueError('unsupported particle modifier')
                            duration,life,count,interval=self.read('ffif',mod+4)
                            row.update(duration=duration,interval=interval,multiplier=vals(6),cap=vals(10),emitter=self.action(vals(12)),movement=self.action(vals(13)))
                        else:row.update(duration=vals(0),interval=0,multiplier=1,cap=1)
                        result.append(row)
                walk(child)
        walk(self.container(root+120));walk(self.container(root+80))
        return result


def value(field,time=0,random=0.5,default=0):
    kind=field['kind']
    if kind==28:return default
    if kind==24:return field['values'][0]
    if kind==25:
        base,minimum,extent=field['values'];return base*(minimum+extent*random)
    times,values=field['times'],field['values']
    if kind in (16,17) and times[-1]>0:time%=times[-1]
    # Float3 tangent semantics are not established by the binary reader. Reject
    # rather than silently replace the source spline with a linear flash.
    if kind==8:raise ValueError('Float3Sequence interpolation needs verified tangent semantics')
    result=values[-1]
    if time<=times[0]:result=values[0]
    else:
        for i in range(1,len(times)):
            if time<=times[i]:
                t=(time-times[i-1])/max(times[i]-times[i-1],1e-9)
                result=values[i-1]+(values[i]-values[i-1])*t;break
    if kind in (5,17):result*=field['range'][0]+field['range'][1]*random
    return result
