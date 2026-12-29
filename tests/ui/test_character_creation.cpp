#include "ui/character_creator.h"
#include "gameplay/progression/save_location.h"
#include "engine/anim/character.h"
#include "engine/anim/animation.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/critical_source_tables.h"
#include "gameplay/character/creation_motion_source_tables.h"
#include "gameplay/combat/context_source_tables.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>
using namespace ds;using namespace ds::gameplay;using namespace ds::ui;
namespace fs=std::filesystem;
std::vector<char> bytes(const fs::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
CreationResult touch(CharacterCreator& ui,int x,int y){TitleInput i;i.touch=true;i.touch_x=x;i.touch_y=y;return ui.update(i);}
int main(int argc,char** argv) {
    UiSkin skin;
    if(argc>2){const auto path=fs::path(argv[2])/"ui/ui_original.dsu";assert(skin.loadFile(path.c_str())==SkinError::None);}
    CharacterDraft d;ProgressionState original;original.newGame(42);assert(original.initializeKnightEquipment());original.addSouls(987);
    const auto before=original.snapshot();
    CharacterCreator ui;if(skin.valid())assert(ui.setSkin(skin));assert(touch(ui,20,220)==CreationResult::Cancel);assert(original.souls()==987);
    UiSkin missing_skin;assert(!ui.setSkin(missing_skin));
    // Arbitrary input cannot cross the bounded wire name or advertise unimplemented classes.
    assert(!creationNameValid(""));assert(!creationNameValid("   "));assert(!creationNameValid("../save"));
    assert(!creationNameValid("12345678901234567"));assert(!creationNameValid("\xD0\x90"));assert(creationNameValid("A-b '7"));
    ProgressionState p;d.source_class=3010;assert(!buildCreatedCharacter(d,1,&p));d.source_class=3001;
    for(const auto& gift:kCreationGifts) {
        d.gift_row=gift.row;d.hair=1;std::strcpy(d.name,"Ash Knight");assert(buildCreatedCharacter(d,1,&p));
        assert(p.stats().level==5&&p.stats()==CharacterStats{}&&p.weapon()==202000&&p.shield()==1452000&&!p.human());
        assert(p.quantity(103)==1&&p.quantity(117)==1);
        if(gift.id)assert(p.quantity(gift.kind,gift.id)==gift.count);
        assert(buildCreatedCharacter(d,1,&p));if(gift.id)assert(p.quantity(gift.kind,gift.id)==gift.count);
        AsylumSaveData save;save.progression=p.snapshot();uint8_t encoded[AsylumSaveCodec::kMaxEncodedBytes];
        auto n=AsylumSaveCodec::encode(save,encoded,sizeof(encoded));assert(n&&encoded[4]==AsylumSaveCodec::kVersion);
        AsylumSaveData restored;assert(AsylumSaveCodec::decode(encoded,n,&restored));assert(p.restore(restored.progression));
        assert(!std::strcmp(p.characterName(),"Ash Knight")&&p.hair()==1);
        if(gift.id)assert(p.quantity(gift.kind,gift.id)==gift.count);
        auto broken=p.snapshot();std::memset(broken.character_name,'A',17);assert(!p.restore(broken));assert(p.hair()==1);
    }
    // Each class uses its own source minimum stats, equipment, action family
    // and save identity. Repeat creation does not accumulate the Thief key.
    for(const auto& profile:creation_source::kProfiles)for(const auto& face:appearance_source::kFaces) {
        CharacterDraft candidate;candidate.source_class=profile.id;candidate.face=face.id;
        ProgressionState created;assert(buildCreatedCharacter(candidate,8,&created));
        assert(created.stats().level==profile.level&&created.weapon()==profile.weapon&&created.shield()==profile.shield);
        for(unsigned i=0;i<8;++i)assert(created.stats().values[i]==profile.stats[i]);
        assert(created.quantity(2100)==(profile.id==3003?1:0));
        assert(buildCreatedCharacter(candidate,8,&created));assert(created.quantity(2100)==(profile.id==3003?1:0));
        for(bool two:{false,true})for(bool heavy:{false,true}) {
            const auto clip=equippedKnightAttackClip(created.weapon(),heavy,0,false,two);
            const auto attack=equippedKnightAttack(created.weapon(),clip,created.stats(),two);
            assert(clip&&attack.supported&&attack.source_physical>0&&attack.stamina>0);
            const auto next=equippedKnightAttackClip(created.weapon(),heavy,clip,true,two);
            assert(next&&equippedKnightAttack(created.weapon(),next,created.stats(),two).supported);
        }
        const auto* parry=context_source::parryShield(created.shield());assert(parry&&parry->end>parry->start);
        if(profile.id==3003)assert(parry->clip==915100&&parry->end>context_source::kParryEnd);
        AsylumSaveData data;data.progression=created.snapshot();uint8_t wire[AsylumSaveCodec::kMaxEncodedBytes];
        const auto n=AsylumSaveCodec::encode(data,wire,sizeof(wire));assert(n);
        AsylumSaveData loaded;assert(AsylumSaveCodec::decode(wire,n,&loaded));ProgressionState restored;assert(restored.restore(loaded.progression));
        assert(restored.face()==face.id&&restored.sourceClass()==profile.id&&restored.stats()==created.stats());
        auto bad=restored.snapshot();bad.face=999;assert(!restored.restore(bad));assert(restored.face()==face.id);
    }
    {   // Hunter: the bow waits in the second right hand with its 30 arrows. Deprived: no armour at all.
        CharacterDraft c;ProgressionState made;c.source_class=3005;assert(buildCreatedCharacter(c,8,&made));
        assert(made.equipped(EquipmentSlot(1))==1200000&&made.quantity(ItemKind::Weapon,2000000)==30&&made.ammo()==2000000);
        c.source_class=3009;assert(buildCreatedCharacter(c,8,&made));
        for(unsigned i=4;i<8;++i)assert(!made.equipped(EquipmentSlot(i)));
        assert(creation_source::kProfileCount==10&&sizeof(kCreationGifts)/sizeof(kCreationGifts[0])==9);
    }
    static_assert(creation_motion_source::additionalClip(203000));
    static_assert(creation_motion_source::additionalClip(915100));
    static_assert(!creation_motion_source::additionalClip(233000));
    static_assert(!creation_motion_source::additionalClip(3000));
    bool knife_critical=false;for(const auto& m:critical_source::kMotions)if(m.weapon==103000)knife_critical=m.clip==203400&&m.rate>1.46f&&m.rate<1.48f;
    assert(knife_critical);
    CharacterCreator editing;
    if(skin.valid())assert(editing.setSkin(skin));
    touch(editing,20,75);assert(editing.keyboard());touch(editing,100,180); // clear
    touch(editing,10,60);touch(editing,270,180);assert(!editing.keyboard()&&!std::strcmp(editing.draft().name,"A"));
    // Name / Class / Gift / Ready (80 px tabs); no face or hair page, no face close-up.
    touch(editing,120,10);assert(editing.page()==1&&!editing.closeup());
    touch(editing,200,10);assert(editing.page()==2);touch(editing,180,71);assert(editing.draft().gift_row==2403);
    touch(editing,280,10);assert(editing.page()==3);assert(touch(editing,220,220)==CreationResult::Confirm);
    assert(original.snapshot().souls==before.souls&&original.hair()==0);
    touch(editing,120,10);touch(editing,180,45);assert(editing.draft().source_class==3000);
    assert(editing.draft().hair==0&&editing.draft().face==1000&&editing.draft().gift_row==2403&&!strcmp(editing.draft().name,"A"));
    for(unsigned i=0;i<creation_source::kProfileCount;++i){touch(editing,20+int(i%2)*156,43+int(i/2)*28);assert(editing.draft().source_class==creation_source::kProfiles[i].id);}
    assert(original.snapshot().souls==before.souls);
    // Every page fits; focus navigation and independently owned camera controls are bounded.
    for(int page=0;page<4;++page){touch(editing,page*80+8,10);assert(!editing.lower().overflowed()&&!editing.upper().overflowed());
        for(unsigned h=0;h<editing.lower().hitCount();++h){const auto& r=editing.lower().hitAt(h);assert(r.x>=0&&r.y>=0&&r.x+r.w<=320&&r.y+r.h<=240&&r.w>=26&&r.h>=26);}
        for(int k=0;k<20;++k){TitleInput i;i.down=true;editing.update(i);assert(!editing.lower().overflowed());}}
    CharacterCreator pad;TitleInput down;down.down=true;TitleInput accept;accept.accept=true;for(int k=0;k<5;++k)pad.update(down);pad.update(accept);assert(pad.page()==1);
    // Real file transaction: cancel creates nothing; success archives exactly the old bytes.
    char temporary[]="/tmp/ds-creation-focused-XXXXXX";assert(mkdtemp(temporary));fs::path dir=temporary;
    auto dest=dir/"progress.bin";assert(!fs::exists(dest));AsylumSaveData old;old.progression=original.snapshot();assert(AsylumSaveCodec::saveFile(dest.c_str(),old));
    auto old_bytes=bytes(dest);AsylumSaveData next;next.progression=p.snapshot();assert(commitCreatedSave(dest.c_str(),next));
    assert(bytes(dest.string()+".newgame-00/progress")==old_bytes);AsylumSaveData actual;assert(AsylumSaveCodec::loadFile(dest.c_str(),&actual));assert(actual.progression.hair==1);
    auto active=bytes(dest);std::ofstream(dest.string()+".create")<<"uncommitted";assert(!commitCreatedSave(dest.c_str(),old));assert(bytes(dest)==active);
    fs::remove_all(dir);
    if(argc>1){AsylumSaveData legacy;assert(AsylumSaveCodec::loadFile(argv[1],&legacy));assert(legacy.progression.version==19);assert(!std::strcmp(legacy.progression.character_name,"Chosen Undead"));assert(legacy.progression.hair==0&&legacy.progression.face==0);}
    if(argc>2)for(int pass=0;pass<2;++pass) {
        char path[512];std::snprintf(path,sizeof(path),"%s/ui/creator/hair%d/c0000_f1000_h0.dsa",argv[2],pass%2);
        CharacterData data;assert(loadCharacter(path,&data)==LoadError::None);AnimationSystem animation;AnimSystemConfig cfg;cfg.max_instances=1;cfg.max_models=1;cfg.event_capacity=32;
        assert(animation.init(cfg));auto model=animation.registerModel(&data);auto h=animation.create(model);assert(animation.play(h,animation.findClip(model,0)));
        animation.setLodInput(h,true,240);animation.update(.2f);animation.evaluate();assert(animation.skinMatrices(h));
        animation.shutdown();assert(animation.memory().total()==0);freeCharacter(&data);assert(data.data==nullptr);
    }
    std::puts("PASS: creation draft/UI/class/gifts/identity/legacy/transaction/animation cleanup");
}
