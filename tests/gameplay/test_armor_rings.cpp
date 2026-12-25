#include "gameplay/combat/equipment_combat.h"
#include "gameplay/character/player_appearance.h"
#include "gameplay/progression/character_creation.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_original_views.h"
#include "ui/ui_skin.h"
#include "engine/anim/character.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
static bool near(float a,float b){return std::fabs(a-b)<.002f;}
static void panel(const ProgressionState& live,const ProgressionState& next,int slot,float hp,ds::ui::UiSkin* skin) {
    const auto rev=live.revision();const auto snapshot=live.snapshot();
    auto e=ds::ui::equipmentFromProgression(live);
    ds::ui::equipmentDetails(&e,live,&next,false,hp,slot);
    CHECK(live.revision()==rev && live.equipped(EquipmentSlot(slot))==(slot<8?snapshot.armor[slot-4]:snapshot.rings[slot-8]));
    CHECK(std::strstr(e.details[1],"P ") && std::strstr(e.details[1],"M ") &&
          std::strstr(e.details[1],"F ") && std::strstr(e.details[1],"L "));
    if(slot<8)CHECK(std::strstr(e.details[0],"Poise") && std::strstr(e.details[2],"Thrust"));
    else CHECK(std::strstr(e.details[0],"HP ") && std::strstr(e.details[0],"SP "));
    if(!skin)return;
    ds::ui::UiModel m;m.catalog=&ds::ui::gameItemCatalog();m.equipment=e;m.screen=ds::ui::UiScreen::Equipment;
    m.equip_cursor=slot;m.equip_scroll=5;m.list_rows=5;
    ds::ui::DrawCmd cmds[512];char texts[8192];ds::ui::HitRegion hits[128];ds::ui::UiDrawList draw;
    draw.attach({cmds,512,texts,sizeof(texts),hits,128});
    for(auto popup:{ds::ui::PopupKind::None,ds::ui::PopupKind::EquipPicker}) {
        m.popup=popup;draw.clear();ds::ui::original::buildLower(m,*skin,draw);CHECK(!draw.overflowed());
        unsigned found=0;
        for(unsigned j=0;j<draw.count();++j) {
            const auto& c=draw.cmd(j);if(c.op!=ds::ui::DrawOp::SkinText)continue;
            for(const auto& row:e.details)if(std::strcmp(draw.textAt(c.text),row)==0){
                ++found;CHECK(c.y>=186 && c.y+12<=240);CHECK(skin->textWidth(ds::ui::SkinFont::Small,row)<=286);
            }
        }
        // The picker overlays its own three rows after the underlying equipment panel.
        CHECK(found==(popup==ds::ui::PopupKind::None?3u:6u));
    }
    skin->reset(); // reloaded by caller: release the actual source skin between cases
}
static void rules(const char* save,const char* bundle) {
    CharacterDraft d;d.gift_row=2407;std::strcpy(d.name,"Armor Review");d.hair=1;
    ProgressionState p;CHECK(buildCreatedCharacter(d,73,&p));CHECK(p.add(inventoryKey(ItemKind::Accessory,147),1));
    CHECK(p.equip(EquipmentSlot::Ring2,147));const auto qty=p.quantity(ItemKind::Protector,391000);
    const float hp=equippedMaxHealth(p);CHECK(near(hp,105));
    auto next=p;CHECK(next.equip(EquipmentSlot::Chest,0));
    CombatSettings full,bare;applyKnightArmor(p,&full,1);applyKnightArmor(next,&bare,1);
    CHECK(near(full.poise_max-bare.poise_max,20));CHECK(near(equippedWeight(p)-equippedWeight(next),10.9f));
    CHECK(near(full.source_defense[0]-bare.source_defense[0],37));
    CHECK(near(full.source_defense[5]-bare.source_defense[5],18));CHECK(near(full.source_defense[6]-bare.source_defense[6],13));
    ds::ui::UiSkin skin;std::string skin_path=bundle?std::string(bundle)+"/ui/ui_original.dsu":"";
    auto draw=[&](const ProgressionState& candidate,int slot,float current){
        if(bundle)CHECK(skin.loadFile(skin_path.c_str())==ds::ui::SkinError::None);
        panel(p,candidate,slot,current,bundle?&skin:nullptr);
    };
    draw(next,5,100);CHECK(p.quantity(ItemKind::Protector,391000)==qty && p.equipped(EquipmentSlot::Chest)==391000);
    auto e=ds::ui::equipmentFromProgression(p);next=p;CHECK(next.equip(EquipmentSlot::Ring1,0));
    ds::ui::equipmentDetails(&e,p,&next,false,20.8f,8);
    CHECK(std::strstr(e.details[0],"HP 105>100"));CHECK(std::strstr(e.details[2],"ON>OFF"));
    draw(next,8,20.8f);
    // Prediction uses the controller's preserve-absolute-HP/clamp rule; no free heal.
    CombatSettings low,high;applyKnightArmor(p,&low,.20f);applyKnightArmor(p,&high,std::nextafter(.20f,1.f));
    for(unsigned i=0;i<7;++i)CHECK(near(low.source_defense[i],high.source_defense[i]*1.5f));
    ds::ui::equipmentDetails(&e,p,nullptr,false,hp*.2f,9);CHECK(std::strstr(e.details[2],"ON>ON"));
    ds::ui::equipmentDetails(&e,p,nullptr,false,hp,9);CHECK(std::strstr(e.details[2],"OFF>OFF"));
    ds::ui::equipmentDetails(&e,p,nullptr,false,-1,9);CHECK(std::strstr(e.details[2],"?>?"));
    CHECK(!p.equip(EquipmentSlot::Ring1,147));CHECK(p.equipped(EquipmentSlot::Ring1)==111);
    const auto inventory=p.snapshot();
    for(int i=0;i<4;++i){
        CHECK(p.equip(EquipmentSlot::Chest,0));CHECK(p.equip(EquipmentSlot::Chest,391000));
        CHECK(p.equip(EquipmentSlot::Ring1,0));CHECK(near(equippedMaxHealth(p),100));
        CHECK(p.equip(EquipmentSlot::Ring1,111));CHECK(p.equip(EquipmentSlot::Ring1,111));CHECK(near(equippedMaxHealth(p),hp));
    }
    CHECK(p.quantity(ItemKind::Protector,391000)==qty && p.quantity(ItemKind::Accessory,111)==1 && p.quantity(ItemKind::Accessory,147)==1);
    CHECK(p.stats()==inventory.stats && p.souls()==inventory.souls);
    CHECK(p.add(inventoryKey(ItemKind::Protector,371000),1));CHECK(!p.equip(EquipmentSlot::Chest,371000)); // no lot, shop or class gives it
    CHECK(p.add(inventoryKey(ItemKind::Accessory,126),1));CHECK(p.equip(EquipmentSlot::Ring1,126));
    CHECK(ds::ui::gameItemCatalog().find({ds::ui::ItemSpace::Ring,126})->caps & ds::ui::kCapEquip);
    CHECK(p.equip(EquipmentSlot::Ring1,111));
    AsylumSaveData data;data.progression=p.snapshot();CHECK(AsylumSaveCodec::saveFile(save,data));
    AsylumSaveData loaded;CHECK(AsylumSaveCodec::loadFile(save,&loaded));ProgressionState q;CHECK(q.restore(loaded.progression));
    CHECK(q.equipped(EquipmentSlot::Chest)==391000 && q.equipped(EquipmentSlot::Ring1)==111 && q.equipped(EquipmentSlot::Ring2)==147);
    CHECK(near(equippedMaxHealth(q),hp) && near(equippedWeight(q),equippedWeight(p)));
    CHECK(q.snapshot().hair==1 && std::strcmp(q.snapshot().character_name,"Armor Review")==0);
    auto bad=q.snapshot();bad.armor[1]=161000;CHECK(!q.restore(bad));bad=q.snapshot();bad.rings[0]=125;CHECK(!q.restore(bad));
    bad=q.snapshot();bad.rings[0]=147;CHECK(!q.restore(bad));CHECK(q.equipped(EquipmentSlot::Ring1)==111);
    for(bool human:{false,true}){
        auto dressed=playerAppearanceMask(equipmentDisplayMask(p),human);
        next=p;CHECK(next.equip(EquipmentSlot::Chest,0));auto undressed=playerAppearanceMask(equipmentDisplayMask(next),human);
        CHECK((dressed&2) && !(undressed&2));CHECK((undressed&player_body_source::kBodyBits)!=(dressed&player_body_source::kBodyBits));
        CHECK(bool(dressed&kHumanAppearanceBit)==human && bool(dressed&kHollowAppearanceBit)!=human);
    }
}
static void assets(const char* bundle) {
    for(const char* map:{"m18_01_00_00","m10_02_00_00","m10_01_00_00"})for(const char* file:{"c0000.dsa","c0000_h1.dsa"}) {
        std::string path=std::string(bundle)+"/maps/"+map+"/chars/c0000/"+file;
        ds::CharacterData model;CHECK(ds::loadCharacter(path.c_str(),&model)==ds::LoadError::None);
        unsigned armor=0;
        for(unsigned i=0;i<model.material_count;++i) {
            const auto bit=model.materials[i].reserved;
            if(bit>=1 && bit<=4)armor|=1u<<(bit-1);
        }
        CHECK(armor==15);CHECK(model.bone_count>0 && model.batch_count>0);
        std::printf("asset %s/%s bytes=%u materials=%u batches=%u armor_mask=%u\n",map,file,model.size,model.material_count,model.batch_count,armor);
        ds::freeCharacter(&model);CHECK(!model.data && !model.materials && !model.keys);
    }
}
int main(int argc,char** argv){
    if(argc>=3 && (!std::strcmp(argv[1],"--fixture") || !std::strcmp(argv[1],"--inspect"))) {
        AsylumSaveData data;if(!AsylumSaveCodec::loadFile(argv[2],&data))return 11;
        ProgressionState p;if(!p.restore(data.progression))return 12;
        if(!std::strcmp(argv[1],"--fixture")) {
            if(argc!=4 || p.currentMap()!=1002)return 13;
            // Offline fixture: Knight gift2407 and collected Burg lot1010160.
            if(!p.quantity(ItemKind::Accessory,111) && !p.add(inventoryKey(ItemKind::Accessory,111),1))return 14;
            if(!p.flag(51010160) && (!p.add(inventoryKey(ItemKind::Accessory,147),1) || !p.setFlag(51010160)))return 15;
            if(!p.equip(EquipmentSlot::Ring1,0)||!p.equip(EquipmentSlot::Ring2,0))return 16;
            data.progression=p.snapshot();if(!AsylumSaveCodec::saveFile(argv[3],data))return 17;
        }
        std::printf("map=%u checkpoint=%u chest=%u rings=%u,%u ownedChest=%u Tiny=%u Blue=%u flag51010160=%u HPmax=%.3f weight=%.3f hair=%u name=%s\n",
            p.currentMap(),data.checkpoint_entity,p.equipped(EquipmentSlot::Chest),p.equipped(EquipmentSlot::Ring1),p.equipped(EquipmentSlot::Ring2),
            p.quantity(ItemKind::Protector,391000),p.quantity(ItemKind::Accessory,111),p.quantity(ItemKind::Accessory,147),p.flag(51010160),equippedMaxHealth(p),equippedWeight(p),p.hair(),p.characterName());return 0;
    }
    if(argc<2 || argc>3)return 2;
    rules(argv[1],argc==3?argv[2]:nullptr);
    if(argc==3)assets(argv[2]);
    std::printf("armor/rings: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
