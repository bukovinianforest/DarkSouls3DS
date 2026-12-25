#include "gameplay/progression/character_creation.h"
#include "gameplay/progression/level_up_service.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/context_source_tables.h"
#include "gameplay/character/player_appearance.h"
#include "engine/anim/character.h"
#include "engine/anim/animation.h"
#include "engine/core/crc32.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include <fstream>
using namespace ds;using namespace ds::gameplay;
std::vector<uint8_t> read(const char* path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
void roundtrip(ProgressionState& p) {
    AsylumSaveData a;a.progression=p.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
    auto n=AsylumSaveCodec::encode(a,bytes,sizeof(bytes));assert(n&&bytes[4]==AsylumSaveCodec::kVersion);
    AsylumSaveData b;assert(AsylumSaveCodec::decode(bytes,n,&b));ProgressionState q;assert(q.restore(b.progression));
    assert(q.sourceClass()==p.sourceClass()&&q.stats()==p.stats()&&q.hair()==p.hair()&&!strcmp(q.characterName(),p.characterName()));
    assert(q.weapon()==p.weapon()&&q.shield()==p.shield()&&q.souls()==p.souls()&&q.humanity()==p.humanity());
    for(unsigned i=0;i<10;++i)assert(q.equipped(EquipmentSlot(i))==p.equipped(EquipmentSlot(i)));
    for(unsigned i=0;i<5;++i)assert(q.snapshot().quick_items[i]==p.snapshot().quick_items[i]);
}
int main(int argc,char** argv) {
    assert(argc>=3);const char* bundle=argv[1];const char* legacy_bundle=argv[2];
    assert(characterPartVisible(64,1ull<<63|kCharacterMaskEnabled));assert(!characterPartVisible(65,~0ull));
    assert(!characterPartVisible(33,kCharacterMaskEnabled));assert(characterPartVisible(33,(1ull<<32)|kCharacterMaskEnabled));
    assert(characterPartVisible(0,kCharacterMaskEnabled));assert(characterPartVisible(31,0));
    for(const auto& profile:creation_source::kProfiles)for(unsigned hair=0;hair<2;++hair)for(const auto& gift:kCreationGifts) {
        CharacterDraft d;d.source_class=profile.id;d.hair=hair;d.gift_row=gift.row;strcpy(d.name,"Warrior test");
        ProgressionState p;assert(buildCreatedCharacter(d,9,&p));assert(p.sourceClass()==profile.id&&p.stats().valid(profile.id));
        assert(p.stats().level==profile.level&&p.weapon()==profile.weapon&&p.shield()==profile.shield);
        for(unsigned i=0;i<8;++i)assert(p.stats().values[i]==profile.stats[i]);
        assert(p.quantity(103)==1&&p.quantity(117)==1);
        if(gift.id)assert(p.quantity(gift.kind,gift.id)==gift.count);
        assert(buildCreatedCharacter(d,9,&p));if(gift.id)assert(p.quantity(gift.kind,gift.id)==gift.count);
        const auto* shield=supportedEquipment(p.shield());assert(shield&&shield->required_strength<=p.stats().get(Attribute::Strength));
        CombatSettings combat;applyKnightGuard(p.shield(),&combat,p.stats());assert(combat.source_guard_requirements_met);
        // Each class shield guards with its source value (the Wanderer's Leather Shield: 85 % physical).
        assert(combat.physical_guard_fraction>0.f&&combat.physical_guard_fraction<=1.f);
        assert(context_source::parryShield(p.shield()));
        const auto clip=equippedKnightAttackClip(p.weapon(),false,0,false);assert(clip&&equippedKnightAttack(p.weapon(),clip,p.stats()).supported);
        for(const auto& outfit:creation_source::kProfiles)for(unsigned slot=0;slot<4;++slot) {
            auto id=outfit.armor[slot];
            if(outfit.armor_bit==creation_source::kPackArmor)continue; // drawn from armor packs, no c0000 bit
            if(!p.quantity(ItemKind::Protector,id))assert(p.add(inventoryKey(ItemKind::Protector,id),1));
            auto count=p.quantity(ItemKind::Protector,id);assert(p.equip(EquipmentSlot(slot+4),id));
            assert(equipmentDisplayMask(p)&(1ull<<creation_source::armorBit(id)));
            ProgressionState preview=p;assert(preview.equip(EquipmentSlot(slot+4),0));assert(p.equipped(EquipmentSlot(slot+4))==id);
            for(int k=0;k<3;++k){assert(p.equip(EquipmentSlot(slot+4),0));assert(p.equip(EquipmentSlot(slot+4),id));}
            assert(p.quantity(ItemKind::Protector,id)==count);
        }
        for(bool human:{false,true}) {
            const auto worn=equippedArmor(p);auto mask=playerAppearanceMask(equipmentDisplayMask(p),human,worn);
            for(const auto& group:player_body_source::kGroups) {
                const bool replaced=group.slot && worn.slots>>(group.slot-1)&1,hidden=group.flag>=0 && worn.hides>>group.flag&1;
                assert(bool(mask&(1ull<<group.bit))==(group.hollow!=human && !replaced && !hidden));
            }
        }
        assert(!p.equip(EquipmentSlot::Head,211000));roundtrip(p);
        auto bad=p.snapshot();bad.source_class=profile.id==3002?3001:3002;assert(!p.restore(bad));assert(p.sourceClass()==profile.id);
        bad=p.snapshot();bad.stats.values[0]=profile.stats[0]-1;assert(!p.restore(bad));
        bad=p.snapshot();bad.stats.level++;assert(!p.restore(bad));
        // Level-up validation uses class minima, not Knight's vitality14/attunement10.
        assert(BonfireController{}.interact(1811961,p)==BonfireController::Result::Rested);p.addSouls(100000);assert(p.setFlag(11810000));
        LevelUpService level;assert(level.begin(p,1811961));assert(level.adjust(Attribute::Vitality,1)==LevelUpService::Result::Ready);
        assert(level.commit(p)==LevelUpService::Result::Applied);assert(p.stats().valid(profile.id));roundtrip(p);
    }
    for(const char* map:{"m18_01_00_00","m10_02_00_00","m10_01_00_00"})for(unsigned hair=0;hair<2;++hair) {
        char path[512];snprintf(path,sizeof(path),"%s/maps/%s/chars/c0000/%s.dsa",bundle,map,hair?"c0000_h1":"c0000");
        CharacterData data;assert(loadCharacter(path,&data)==LoadError::None&&data.format_version==2);
        uint64_t parts=0;for(unsigned i=0;i<data.material_count;++i)if(data.materials[i].reserved)parts|=1ull<<(data.materials[i].reserved-1);
        for(const auto& profile:creation_source::kProfiles) {
            CharacterDraft d;d.source_class=profile.id;ProgressionState p;assert(buildCreatedCharacter(d,1,&p));
            auto required=equipmentDisplayMask(p)&~kCharacterMaskEnabled;assert((parts&required)==required);
        }
        // Class attack clips (233000/233300, a23) live in the weapon packs since the slim c0000.
        for(uint32_t id:{0u,200u,500u,1u,100u,485100u}) {bool found=false;for(unsigned i=0;i<data.anim_count;++i)found|=data.anims[i].id==id;assert(found);}
        CharacterData compact;assert(cloneSegmentedCharacter(data,&compact)==LoadError::None);assert(compact.format_version==2);freeCharacter(&compact);
        // Loader rejects unsupported versions and out-of-domain selectors before use.
        auto raw=read(path);auto* header=reinterpret_cast<dsf::FileHeader*>(raw.data());header->version=3;
        CharacterData rejected;assert(parseCharacter(raw.data(),raw.size(),&rejected)==LoadError::BadVersion);
        header->version=1;assert(parseCharacter(raw.data(),raw.size(),&rejected)==LoadError::BadReference);
        freeCharacter(&data);assert(!data.data);
        snprintf(path,sizeof(path),"%s/maps/%s/chars/c0000/%s.dsa",legacy_bundle,map,hair?"c0000_h1":"c0000");
        assert(loadCharacter(path,&data)==LoadError::None&&data.format_version==1);freeCharacter(&data);
    }
    puts("PASS Warrior: profiles/equipment/body masks/leveling/save/legacy DSA/three maps/keys ownership/bounds");
}
