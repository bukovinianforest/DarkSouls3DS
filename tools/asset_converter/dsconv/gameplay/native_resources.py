"""Reviewed default DSR resource/movement/guard facts, for the pinned EXE only.

Called only after native_damage has verified the complete executable hash. This
does not execute, ship or patch the original executable. All RVAs are evidence.
"""
import hashlib
import struct


def extract(raw):
    def region(name, start, end):
        return dict(name=name, rva=start, end_rva=end,
                    sha256=hashlib.sha256(raw(start, end-start)).hexdigest())

    def f(rva):
        return struct.unpack('<f', raw(rva, 4))[0]

    first=struct.unpack('<i',raw(0x381f99,4))[0]
    class_rows=list(struct.unpack('<2i',struct.pack('<q',first)))
    class_rows += [struct.unpack('<i',raw(rva,4))[0] for rva in (0x381fa3,0x381fad,0x381fb7)]

    return dict(
        functions=[region(*args) for args in (
            ('sp_set', 0x320aa0, 0x320af5),
            ('sp_update', 0x31db04, 0x31dbf4),
            ('player_regen', 0x35f640, 0x35f680),
            ('effect_regen_add', 0x402b20, 0x402b63),
            ('tae225', 0x33dde2, 0x33de06),
            ('tae_resource_defaults', 0x38ab90, 0x38ab9f),
            ('weight_class', 0x2dff10, 0x2dff4f),
            ('weight_regen_multiplier', 0x357972, 0x35799b),
            ('player_move_rows', 0x381f92, 0x381fbb),
            ('player_walk_anim_factory', 0x3827a0, 0x382812),
            ('walk_anim_twist_ctor', 0x3a55c0, 0x3a5662),
            ('walk_anim_superdash_binding', 0x3a27a0, 0x3a27b6),
            ('walk_anim_superdash_store', 0x3a28b0, 0x3a28da),
            ('walk_anim_sprint_predicate', 0x3a6740, 0x3a677b),
            ('walk_anim_active_motion', 0x439430, 0x439471),
            ('walk_anim_dash_hysteresis', 0x3a5bb8, 0x3a5bf3),
            ('guard_action_query', 0x38cc27, 0x38cc3f),
            ('guard_action_table', 0x2dc2a0, 0x2dc2c6),
            ('guard_active_flag', 0x33e402, 0x33e41d),
            ('guard_active_query', 0x35f0d0, 0x35f170),
            ('guard_break_player', 0x35fbd0, 0x35fc53),
            ('guard_break_damage', 0x2dd220, 0x2dd33c),
            ('poise_capacity', 0x360290, 0x360487),
            ('poise_recovery', 0x360540, 0x36063c),
            ('poise_recovery_base', 0x2d9150, 0x2d9160),
            ('poise_update', 0x328f80, 0x329092),
            ('poise_hit_entry', 0x328d10, 0x328d15),
            ('poise_hit_subtract', 0x305490c, 0x3054927),
            ('poise_broken', 0x2660a35, 0x2660a4e),
            ('poise_hold_flag71', 0x33eaca, 0x33eae1),
        )],
        stamina=dict(base_regen=f(0x1ac7e20), minimum=struct.unpack('<i',raw(0x320ac2,4))[0],
            current_offset=0x3f8,maximum_offset=0x3fc,carry_offset=0x1e0,
            accumulator='delta=rate*dt+carry; whole=trunc(delta); carry=delta-whole; SP=clamp(SP+whole,-50,max)',
            debit='integer points; guarded stamina damage is truncated before subtraction',
            tae_rate_event=225, default_percent=raw(0x38ab9d,1)[0],
            locomotion_interval=f(0x1ac7c40), locomotion_debit=1, locomotion_exhaustion_seconds=f(0x1ac7c44),
            locomotion_debit_scope='neutral player WalkAnim_Twist active MoveParam.superDash; one point at interval then accumulator=0; no scaling in the neutral integer add/clamp path; debug infinite-SP bypass excluded',
            heavy_multiplier=f(0x12ada04), overloaded_multiplier=f(0x12f2164)),
        movement=dict(class_function_rva=0x2dff10, thresholds=[f(0x1ac7660),f(0x1ac7524),f(0x16b2274)],
            # class0 is the special-effect override (row16); normal light is class1.
            class_rows=class_rows, supported_classes=[1,2,3,4],
            dash_threshold=f(0x3a5654),dash_hysteresis=f(0x3a565e),
            formula='weight/max > 1:4; >0.5:3; >0.25:2; else:1; special rings/forced class excluded'),
        poise=dict(base_recovery_seconds=f(0x1ac6fac), reset_hold_flag=71,
            recovery='5 * product(1+EquipParamProtector.corectSARecover)',
            capacity='sum(EquipParamProtector.saDurability), neutral supported effects',
            hit='min(current,maximum)-atkSuperArmor*hitScale; break at <=0; guarded hits do not subtract',
            scope='default armor and supported attacks; special-effect/TAE hyperarmor overrides are not synthesized'),
        guard=dict(table_rva=0x1ac7760,
            active_flag=3,active_mask=2,active_handler_rva=0x33e402,
            # Native SP failure sets guard-break, then may clear the guarded-hit
            # flag before per-channel damage. Default supported one-hand shields.
            break_damage=dict(query_rva=0x2dd220,player_query_rva=0x35fbd0,
                weapon_motion_offset=0xe3,categories=[47,48,'other'],
                thresholds={str(level):[struct.unpack('<i',raw(rva,4))[0] for rva in row]
                    for level,row in ((4,(0x2dd2e8,0x2dd2e1,0x2dd2da)),
                                      (6,(0x2dd323,0x2dd2b3,0x2dd2ac)),
                                      (7,(0x2dd323,0x2dd2b3,0x2dd2ac)))},
                default_threshold=struct.unpack('<i',raw(0x2dd2f4,4))[0],
                comparison='pre-impact integer SP < threshold; unmet weapon requirements clear guard',
                retained_guard='apply defended per-channel shield chip even on the breaking impact',
                scope='one-hand supported Knight shields with verified requirements; effects and two-hand guard excluded'),
            actions=[list(struct.unpack('<12I',raw(0x1ac7760+row*48,48))) for row in range(5)],
            rows='guardLevel 0..4', columns='post-effect damage level 0..11',
            clips={'1':140,'3':141,'4':142},
            formula='action=table[guardLevel][damageLevel]; clip=base[action]+guardmotionCategory*5',
            scope='default supported source attacks and shields; damage-level-changing effects excluded'))
