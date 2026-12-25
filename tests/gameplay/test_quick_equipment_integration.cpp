#include "gameplay/progression/progression_state.h"
#include "gameplay/combat/equipment_combat.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_system.h"
#include "ui/ui_input.h"
#include "ui/ui_skin.h"
#include "engine/core/crc32.h"
#include <cstdio>
#include <cstring>
#include <vector>
#include <fstream>
#include <iterator>
using namespace ds::gameplay;
using namespace ds::ui;
static unsigned checks=0,failures=0;
#define CHECK(x) do { ++checks; if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);} } while(0)
static std::vector<uint8_t> encode(const AsylumSaveData& data) {
    std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
    const auto n=AsylumSaveCodec::encode(data,bytes.data(),bytes.size());CHECK(n>0);bytes.resize(n);return bytes;
}
static void key(DualScreenUI& ui,uint32_t value){UIInput in;in.pressed=value;ui.update(in,1.f/30);}
static void save(const char* path) {
    std::ifstream file(path,std::ios::binary);std::vector<uint8_t> original{std::istreambuf_iterator<char>(file),{}};
    CHECK(original.size()>38);if(original.size()<=38)return;
    const unsigned version=original[4]|unsigned(original[5])<<8;
    CHECK(version==11||version==12||version==13);
    AsylumSaveData data;CHECK(AsylumSaveCodec::decode(original.data(),original.size(),&data));
    CHECK(data.progression.version==14);auto current=encode(data);
    if(version==13)CHECK(current==original);
    else if(version==12) {
        CHECK(current.size()==original.size()+25);
        CHECK(std::vector<uint8_t>(current.begin()+12,current.end()-25)==std::vector<uint8_t>(original.begin()+12,original.end()));
        CHECK(data.player_health==-1 && !data.player_effects.ailments[0].effect);
    }
    else {
        CHECK(current.size()==original.size()+22+25);
        // Every legacy payload byte (including name/hair, stats, inventory, flags,
        // equipped IDs and checkpoint) survives; only snapshot version changes.
        auto payload=std::vector<uint8_t>(current.begin()+12,current.end()-22-25);
        payload[25]=original[37];payload[26]=original[38];
        CHECK(payload==std::vector<uint8_t>(original.begin()+12,original.end()));
        CHECK(data.progression.quick_items[0]==data.progression.consumable);
        CHECK(data.progression.active_quick==0);
        for(unsigned i=1;i<5;++i)CHECK(!data.progression.quick_items[i]);
    }
    ProgressionState live;CHECK(live.restore(data.progression));
    const auto revision=live.revision();const float hp=equippedMaxHealth(live),weight=equippedWeight(live);
    for(int i=0;i<3;++i){CHECK(live.restore(data.progression));CHECK(equippedMaxHealth(live)==hp&&equippedWeight(live)==weight);}
    auto restored=data;restored.progression=live.snapshot();CHECK(encode(restored)==current);
    const auto before=live.snapshot();const auto stable_revision=live.revision();
    for(int kind=0;kind<4;++kind){
        auto bad=before;
        if(kind==0)bad.active_quick=255;
        if(kind==1)bad.quick_items[4]=0xffffffff;
        if(kind==2){bad.quick_items[0]=bad.quick_items[4]=201;bad.consumable=201;bad.active_quick=0;}
        if(kind==3)bad.armor[1]=161000; // owned Sun armor is not a supported player binding
        CHECK(!live.restore(bad));restored.progression=live.snapshot();CHECK(encode(restored)==current);
        CHECK(live.revision()==stable_revision);
    }
    auto bad=current;bad[current.size()-26]=255;
    const auto crc=ds::crc32(bad.data()+12,bad.size()-12);
    for(unsigned i=0;i<4;++i)bad[8+i]=uint8_t(crc>>(8*i));
    auto output=data;CHECK(!AsylumSaveCodec::decode(bad.data(),bad.size(),&output));CHECK(encode(output)==current);
    CHECK(!AsylumSaveCodec::decode(current.data(),current.size()-1,&output));CHECK(encode(output)==current);
    std::printf("save=%s envelope=%u -> 13/14 name=%s hair=%u class=%u checkpoint=%u slots=%u,%u,%u,%u,%u active=%u chest=%u rings=%u,%u HP=%.3f weight=%.3f revision=%u\n",
        path,version,live.characterName(),live.hair(),before.source_class,data.checkpoint_entity,
        live.quickItem(0),live.quickItem(1),live.quickItem(2),live.quickItem(3),live.quickItem(4),live.activeQuickSlot(),
        before.armor[1],before.rings[0],before.rings[1],hp,weight,revision);
}
static void ui(const char* skin_path,const char* save_path) {
    AsylumSaveData data;CHECK(AsylumSaveCodec::loadFile(save_path,&data));ProgressionState live;CHECK(live.restore(data.progression));
    CHECK(live.assignQuickSlot(1,292)); // existing Firebomb stack; quantities stay in inventory
    const auto before=live.snapshot();const auto revision=live.revision();const auto quantity=live.quantity(292);
    UiSkin skin;CHECK(skin.loadFile(skin_path)==SkinError::None);DualScreenUI ui;UiConfig cfg;
    cfg.skin=&skin;cfg.hud_layout=HudLayout::Adapted;CHECK(ui.initialize(cfg));
    InventorySnapshot inv;inventoryFromProgression(live,&inv);ui.setInventory(inv);
    auto equipment=equipmentFromProgression(live);ui.setEquipment(equipment);
    unsigned slots=0;const auto& dashboard=ui.lowerScreen();CHECK(!dashboard.overflowed());
    for(unsigned i=0;i<dashboard.hitCount();++i)if(dashboard.hitAt(i).kind==HitKind::QuickSlot)++slots;
    CHECK(slots==5);const auto allocations=ui.stats().allocations;
    for(const int slot:{5,8,9,10,11,14}) {
        ui.closeMenu();ui.openMenu(UiScreen::Equipment);
        while(ui.model().equip_cursor<slot)key(ui,kUiDown);
        while(ui.model().equip_cursor>slot)key(ui,kUiUp);
        auto preview=live;if(slot<10)CHECK(preview.equip(EquipmentSlot(slot),0));
        equipment=equipmentFromProgression(live);equipmentDetails(&equipment,live,slot<10?&preview:nullptr,false,100.f,slot);
        ui.setEquipment(equipment);
        for(unsigned phase=0;phase<2;++phase){
            if(phase)key(ui,kUiConfirm);
            const auto& draw=ui.lowerScreen();CHECK(!draw.overflowed());
            for(unsigned i=0;i<draw.hitCount();++i){const auto h=draw.hitAt(i);
                CHECK(h.x>=0&&h.y>=0&&h.x+h.w<=320&&h.y+h.h<=240);
                CHECK(h.kind!=HitKind::QuickSlot); // dashboard panel cannot steal picker/tab taps
            }
            if(slot<10){unsigned rows=0;
                for(unsigned i=0;i<draw.count();++i){const auto c=draw.cmd(i);if(c.op!=DrawOp::SkinText)continue;
                    for(const auto& text:equipment.details)if(!std::strcmp(draw.textAt(c.text),text)){
                        ++rows;CHECK(c.y>=186&&c.y+12<=240);CHECK(skin.textWidth(SkinFont::Small,text)<=286);
                    }
                }
                CHECK(rows>=3);
            }
        }
        key(ui,kUiBack);CHECK(!ui.pendingActions());CHECK(live.revision()==revision);
        CHECK(live.snapshot().rings[0]==before.rings[0]&&live.quantity(292)==quantity);
    }
    // One confirmation emits one transaction; holding does not re-emit it.
    ui.closeMenu();ui.openMenu(UiScreen::Equipment);
    while(ui.model().equip_cursor>8)key(ui,kUiUp);
    while(ui.model().equip_cursor<8)key(ui,kUiDown);
    key(ui,kUiConfirm);key(ui,kUiConfirm);auto action=ui.consumeAction();
    CHECK(action.type==UIActionType::UnequipItem&&action.slot==8);CHECK(!ui.pendingActions());
    UIInput held;held.held=kUiConfirm;ui.update(held,1.f/30);CHECK(!ui.pendingActions());
    CHECK(live.revision()==revision&&live.snapshot().rings[0]==before.rings[0]);
    CHECK(ui.stats().allocations==allocations&&ui.stats().overflows==0);ui.shutdown();skin.reset();
}
int main(int argc,char** argv){
    if(argc==5&&!std::strcmp(argv[1],"--compare-native")) {
        AsylumSaveData initial,first,continued;
        CHECK(AsylumSaveCodec::loadFile(argv[2],&initial));
        CHECK(AsylumSaveCodec::loadFile(argv[3],&first));
        CHECK(AsylumSaveCodec::loadFile(argv[4],&continued));
        ProgressionState expected;CHECK(expected.restore(initial.progression));
        CHECK(expected.assignQuickSlot(1,292));CHECK(expected.selectQuickSlot(1));
        CHECK(expected.equip(EquipmentSlot::Ring1,0));initial.progression=expected.snapshot();
        // Only the observed UI edits may change the save: every other encoded field
        // (including quantities, character creation and world flags) must survive.
        CHECK(encode(initial)==encode(first));CHECK(encode(first)==encode(continued));
        std::printf("native save comparison: %u checks, %u failures\n",checks,failures);
        return failures?1:0;
    }
    if(argc<4)return 2;
    for(int i=2;i<argc;++i)save(argv[i]);
    ui(argv[1],argv[3]);
    std::printf("quick/equipment integration: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
