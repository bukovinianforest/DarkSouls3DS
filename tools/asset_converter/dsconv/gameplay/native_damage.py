"""Read the default defense-curve constants from the supported local DSR executable.

This is a pinned source extractor, not an executable loader/disassembler. Unknown builds fail
closed: addresses and the reviewed instruction sequence must be recovered again for them.
"""
import hashlib
import struct


SUPPORTED_SHA256 = '7316a495985cf987d04843a629cd251f607ffa72b03ece25511dc69bc53dc71a'


def read_supported(path):
    """Return pinned bytes, PE sections and a bounded read-only RVA reader."""
    data = path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if digest != SUPPORTED_SHA256:
        raise ValueError('unreviewed DSR executable: cannot export native defense constants')
    nt = struct.unpack_from('<I', data, 0x3c)[0]
    count = struct.unpack_from('<H', data, nt + 6)[0]
    optional_size = struct.unpack_from('<H', data, nt + 20)[0]
    sections = [struct.unpack_from('<4I', data, nt + 24 + optional_size + i * 40 + 8)
                for i in range(count)]  # virtual size, RVA, file size, file offset

    def raw(rva, size):
        for virtual_size, start, file_size, offset in sections:
            if start <= rva and rva + size <= start + file_size:
                return data[offset + rva - start:offset + rva - start + size]
        raise ValueError(f'RVA {rva:x} is not file-backed')

    return data, sections, raw


def extract(path):
    data, sections, raw = read_supported(path)
    digest = SUPPORTED_SHA256
    values = struct.unpack('<8f', raw(0x1ac76d0, 32))
    # Native flat-damage blend is a zero-initialized .data/BSS float. Its only direct code
    # reference is the read at 0x1402d7f00. No optional debug/tuning override is exported.
    blend_rva = 0x1d10e44
    if not any(start + file_size <= blend_rva and blend_rva + 4 <= start + virtual_size
               for virtual_size, start, file_size, offset in sections):
        raise ValueError('native default flat-damage blend is no longer zero-initialized')
    # 0x1402d91d0: stat requirement / positive scaling factor. The default curve
    # uses the zero-initialized debug sign toggle; never export an assumed live override.
    requirement_rva, requirement_end = 0x2d91d0, 0x2d92e6
    requirement_hash = hashlib.sha256(raw(requirement_rva, requirement_end - requirement_rva)).hexdigest()
    if requirement_hash != '2173d4fa0cf2e219e0ced9b74274330a3d164f392b783e038cba5daf61a8ffcb':
        raise ValueError('native requirement function changed')
    sign_rva = 0x1d10e32
    if not any(start + file_size <= sign_rva < start + virtual_size
               for virtual_size, start, file_size, offset in sections):
        raise ValueError('requirement default sign is no longer zero-initialized')
    two_hand, limit, target = struct.unpack('<3f', raw(0x1ac76b0, 12))
    requirement = dict(function_rva=requirement_rva, function_end_rva=requirement_end,
        function_sha256=requirement_hash, constants_rva=0x1ac76b0,
        two_hand_strength=two_hand, max_deficit_percent=limit, target_percent=target,
        sign_toggle_rva=sign_rva, default_sign_toggle=0,
        callers_rva=[0x2d8464, 0x2d84d1],
        requirement_offsets=dict(strength=0xed, dexterity=0xee),
        labels=[raw(rva, 64).decode('utf-16le').split('\0')[0] for rva in (0x130f188, 0x130f1b0)],
        scope='default physical requirement/scaling factor; not full damage or SpEffect execution')
    channel_labels=[raw(rva, 64).decode('utf-16le').split('\0')[0]
                    for rva in (0x130f120, 0x130f140, 0x130f158, 0x130f170)]
    gradient_hash=hashlib.sha256(raw(0x33ef00,0x30b)).hexdigest()
    weapon_rate_hash=hashlib.sha256(raw(0x361250,0x9f)).hexdigest()
    if gradient_hash!='0e300359be4cb6aa160ffd5101060db1de8ef9122f51471e9befa2a536dfde72' or weapon_rate_hash!='86a1a5b8b743d4f6a702751fd528452487008ae421d0ac65319d4bf860b4aa3f':
        raise ValueError('unreviewed native TAE300 gradient/getter implementation')
    load_queries=[]
    for name,start,end,expected in (
        ('equip_load_input',0x3611e0,0x36124a,'dd05e9802a3a18c815d6147a093269bf4e2719e15ecc3317764c4978a13cc0c3'),
        ('max_equip_load',0x362c80,0x362cdf,'ebdbc233e3b51e72cf4648e1f239a73ddb91ad0b3887ff957579ea6278ba77b5'),
        ('base_equip_load',0x2dfeb0,0x2dff02,'58368155ad49f454a32bd333ab9add6c70306f577b900a1ad1b6c4bb647bf881'),
        ('compressed_load',0x2dff70,0x2e0034,'2858b8b6cf3640d9bc4d4eefadc539cf1931366222e909b2db83bc80404baa1d')):
        actual=hashlib.sha256(raw(start,end-start)).hexdigest()
        if actual!=expected:raise ValueError(f'unreviewed native equipment load {name}')
        load_queries.append(dict(name=name,rva=start,end_rva=end,sha256=actual))
    load_constants={name:struct.unpack('<f',raw(rva,4))[0] for name,rva in (
        ('base',0x1ac7344),('per_endurance',0x1ac7434),('light',0x1ac7660),
        ('medium',0x1ac7524),('limit',0x16b2274))}
    for rva,size in ((0x1d14918,4),(0x1d10e2f,1),(0x1d14915,1),(0x1d14920,4),(0x1d151cb,1)):
        if not any(start+file_size<=rva and rva+size<=start+virtual_size
                   for virtual_size,start,file_size,offset in sections):
            raise ValueError('equipment-load debug override is no longer zero-initialized')
    equipment_load=dict(queries=load_queries,constants=load_constants,
        endurance_offset=0x50,player_vtable_offset=0x580,default_debug_override=0,
        formula='r=weight/max; r>1:0; r>0.5:(r-0.5)/0.5; r>0.25:(r-0.25)/0.25; else:r/0.25; clamp[0,1]',
        scope='default Knight load with verified neutral weight effects; special movement/rings are not supported')
    action_gradient=dict(handler_rva=0x33ef00,handler_end_rva=0x33f20b,handler_sha256=gradient_hash,
        dispatch_rva=0x33df41,chr_tae_vtable_rva=0x131df60,
        formula='from + (to-from)*(local_time-event_start)/(event_end-event_start) > actor_input',
        parameter_layout='s16 output, s16 input, f32 from, f32 to; remaining bytes ignored by this handler',
        supported_inputs={'0':'zero','1':'native compressed equipment load','2':'EquipParamWeapon.weaponWeightRate at row offset 0x10'},
        equipment_load=equipment_load,
        weapon_input_getter_rva=0x361250,weapon_input_getter_sha256=weapon_rate_hash,
        weapon_input_vtable_offset=0x588,player_vtable_rva=0x13218d8,
        unresolved_inputs=['3 damage ratio','4 actor field0x404','5 cast speed'],
        scope='supported cancel flags only; gravity output27, output93 and dynamic unbound inputs not exported')
    combo_hash=hashlib.sha256(raw(0x60bf90,0x50c)).hexdigest()
    if combo_hash!='f4d5a1917cafc28f450a00d755ddfb63ff2a535c4b8452419b882c89ce4766d0':
        raise ValueError('unreviewed native CommonAttack update')
    attack_queries=[]
    for name,start,end,expected in (
        ('distance_enum',0x52c060,0x52c0ac,'efa92b7977a0e93e6aa9d81f4e5f8ec322cf4dc73025acf1be0c2fe5c4fa7ac6'),
        ('distance',0x5b2a30,0x5b2b4f,'8fe2ee7c42c93f4d1241b9a70cac771e30ad64fc710215ed51ef38d3069aa959'),
        ('target_angle',0x5c7470,0x5c76b8,'c2019a41de49627f59098f2604b3c1941b357afbdd25dfdc5092d7ae9f35589a'),
        ('target_point',0x5c6b70,0x5c7024,'78d9d0abecab305e66da1dea5a9352335b785aa19dd59a6a0e3cfa13b4ccb726'),
        ('angle_comparison',0x5c8540,0x5c860d,'814ac56b418f9827c190b42ac0f4a9ca268f8efcfcdfa9fc6fde3a7b7f85b571'),
        ('self_radius',0x321a60,0x321a71,'e4d14e514787e5040458b2e498cc2e3a19873eb958b36df7b124761011d2587f')):
        actual=hashlib.sha256(raw(start,end-start)).hexdigest()
        if actual!=expected:raise ValueError(f'unreviewed native CommonAttack {name}')
        attack_queries.append(dict(name=name,rva=start,end_rva=end,sha256=actual))
    common_attack=dict(update_rva=0x60bf90,update_end_rva=0x60c49c,sha256=combo_hash,
        combo_query_rva=0x5c5390,tae0_flag=23,flag_bit='ActionCtrl+0x19c bit0',
        hit_query_rva=0x5b2fb0,hit_branch_rva=0x60c243,
        queries=attack_queries,distance_enum={'-1':'Near','-2':'Middle','-3':'Far','-4':'Out','-5':'FLT_MAX'},
        distance_target_point_rva=0x5c6d4e,angle_comparison_rva=0x5c8540,
        angle_formula='abs(wrapped target yaw - self yaw) <= successAngle*pi/180',
        supported='isComboAttack + TAE23 + (confirmed hit OR source distance/angle) + queued combo successor',
        port_constraints='LOS/FOV, height and group admission retained; end-of-clip boundary remains a port fallback',
        unsupported='move-cancel completion, native ancestor queue and other interrupt sources; special AI target-height mode5')
    from .native_resources import extract as native_resources
    return dict(resources=native_resources(raw), executable_sha256=digest, function_rva=0x2d7d90, function_end_rva=0x2d7f60,
                caller_channel_labels=channel_labels,
                function_sha256=hashlib.sha256(raw(0x2d7d90, 0x1d0)).hexdigest(),
                callers_rva=[0x2d7bbc, 0x2d7c0c, 0x2d7c43, 0x2d7c7b],
                constants_rva=0x1ac76d0, reduction_percent=list(values[:4]),
                ratio=list(values[4:]), flat_percent_rva=blend_rva, default_flat_percent=0,
                scope='default per-channel float kernel; later modifiers/rounding are not included',
                requirement_curve=requirement, action_gradient=action_gradient, common_attack=common_attack)
