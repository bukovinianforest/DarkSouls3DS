#include <algorithm>
#include "gameplay/progression/progression_state.h"
#include "gameplay/character/player_items.h"
#include "gameplay/character/bomb_source_tables.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/character/combat_input.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_system.h"
#include "ui/ui_input.h"
#include "ui/ui_skin.h"
#include "engine/core/crc32.h"
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_query.h"
#include <cstdio>
#include <cstring>
#include <vector>
using namespace ds;using namespace ds::gameplay;using namespace ds::ui;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);}}while(0)
struct World {
    std::vector<float> vertices;
    std::vector<dsf::CollTriangle> triangles;
    std::vector<uint32_t> indices;
    uint32_t offsets[2]{};
    dsf::CollisionInfo info{};
    CollisionData data;
    CollisionWorld engine;
    StaticWorldCollision collision;
    CollisionQuery query;
    ~World(){query.shutdown();engine.shutdown();}
    void quad(Vec3 a,Vec3 b,Vec3 c,Vec3 d) {
        const auto n=uint32_t(vertices.size()/3);
        for(Vec3 p:{a,b,c,d}){vertices.push_back(p.x);vertices.push_back(p.y);vertices.push_back(p.z);}
        triangles.push_back({{n,n+1,n+2},0,0,1});triangles.push_back({{n,n+2,n+3},0,0,1});
    }
    explicit World(bool wall=false) {
        quad({-20,0,-20},{-20,0,20},{20,0,20},{20,0,-20});
        if(wall)quad({-20,0,-3},{20,0,-3},{20,5,-3},{-20,5,-3});
        for(uint32_t i=0;i<triangles.size();++i)indices.push_back(i);
        offsets[1]=uint32_t(indices.size());info.grid_origin[0]=info.grid_origin[1]=-25;
        info.grid_cell=50;info.grid_nx=info.grid_nz=1;
        data.info=&info;data.vertices=vertices.data();data.vertex_count=uint32_t(vertices.size()/3);
        data.triangles=triangles.data();data.triangle_count=uint32_t(triangles.size());
        data.grid_indices=indices.data();data.grid_index_count=uint32_t(indices.size());data.grid_offsets=offsets;
        CHECK(engine.init(&data));CHECK(collision.bind(&engine));CHECK(query.init(&engine));
    }
};


static void key(DualScreenUI& u,uint32_t k){UIInput i;i.pressed=k;u.update(i,1.f/30);}
int main(int argc,char** argv) {
 if(argc>=3 && (!std::strcmp(argv[1],"--fixture") || !std::strcmp(argv[1],"--inspect"))) {
  AsylumSaveData d;if(!AsylumSaveCodec::loadFile(argv[2],&d))return 11;
  ProgressionState p;if(!p.restore(d.progression))return 12;
  if(!std::strcmp(argv[1],"--fixture")) {
   if(argc!=4 || p.currentMap()!=1002 || p.quantity(292)!=6 || !p.flag(51020110))return 13;
   if(!p.flag(51020000) && (!p.add(500,3)||!p.setFlag(51020000)))return 14;
   if(!p.quantity(500)||!p.quantity(201))return 15;
   for(unsigned q=0;q<5;++q)if(!p.assignQuickSlot(q,0))return 16;
   d.progression=p.snapshot();if(!AsylumSaveCodec::saveFile(argv[3],d))return 17;
  }
  std::printf("map=%u selected=%u active=%u slots=",p.currentMap(),p.consumable(),unsigned(p.activeQuickSlot()));
  for(unsigned q=0;q<5;++q)std::printf("%s%u",q?",":"",p.quickItem(q));
  std::printf(" Estus=%u Firebomb=%u Humanity=%u source-flags=%u/%u name=%s hair=%u\n",
   p.quantity(201),p.quantity(292),p.quantity(500),p.flag(51020110),p.flag(51020000),p.characterName(),p.hair());return 0;
 }

 { // Darksign (goods 117): quick-slot usable; its commit clears souls and Humanity, no bloodstain.
  ProgressionState d;d.newGame();CHECK(ProgressionState::quickItemSupported(117));
  CHECK(d.add(117,1));CHECK(d.assignQuickSlot(1,117));
  CHECK(d.addSouls(1234)==1234);
  const auto before=d.snapshot();d.clearSoulsAndHumanity();
  CHECK(d.souls()==0 && d.humanity()==0 && !d.hasRecovery() && d.quantity(117)==1);
  CHECK(before.souls==1234);
 }
 ProgressionState p;p.newGame();CHECK(!p.consumable());CHECK(!p.cycleQuickSlot());
 CHECK(p.initializeKnightEquipment());CHECK(p.add(201,5));CHECK(p.quickItem(0)==201);
 CHECK(p.add(292,2));CHECK(p.add(500,1));CHECK(p.add(401,1));
 auto initial=p.snapshot();CHECK(p.assignQuickSlot(2,292));CHECK(p.assignQuickSlot(4,500));
 CHECK(!p.assignQuickSlot(1,292));CHECK(!p.assignQuickSlot(5,500));CHECK(!p.selectQuickSlot(255));
 CHECK(!p.assignQuickSlot(1,371));CHECK(!p.assignQuickSlot(1,297));
 CHECK(p.quantity(201)==5&&p.quantity(292)==2&&p.quantity(500)==1);
 CHECK(p.cycleQuickSlot()&&p.activeQuickSlot()==2);CHECK(p.cycleQuickSlot()&&p.activeQuickSlot()==4);
 CHECK(p.cycleQuickSlot()&&p.activeQuickSlot()==0);CHECK(p.selectQuickSlot(2));
 CHECK(p.consume(292,2));CHECK(p.quickItem(2)==292&&p.consumable()==292);
 CHECK(p.cycleQuickSlot()&&p.activeQuickSlot()==4);CHECK(p.selectQuickSlot(2));
 CHECK(p.add(292,1)&&p.quantity(292)==1);CHECK(p.assignQuickSlot(2,0));CHECK(p.activeQuickSlot()==4);
 CHECK(p.assignQuickSlot(0,0)&&p.assignQuickSlot(4,0));CHECK(!p.consumable()&&p.activeQuickSlot()==0);
 CHECK(p.restore(initial));CHECK(p.assignQuickSlot(1,292));CHECK(p.assignQuickSlot(2,500));
 // Queue and action latch IDs before selection changes; commit remains action-specific.
 CombatInputBuffer queue;queue.submit(CombatInputBuffer::Command::Item,p.consumable());
 CHECK(p.selectQuickSlot(1));CHECK(queue.item()==201);
 World world;CharacterController player;player.setStart({},0,&world.collision);
 CharacterController::ActionClip clip;clip.clip_id=7550;clip.duration=2.f;
 BombUse bomb;CHECK(bomb.configure(clip,bomb_source::kRelease));CHECK(bomb.begin(player,p,292));
 CHECK(p.selectQuickSlot(2));CHECK(bomb.goods()==292);
 for(unsigned i=0;i<40;++i){player.update({},0,1.f/30,&world.collision);bomb.update(1.f/30,player);}
 CHECK(bomb.takeRelease()==292);CHECK(!bomb.takeRelease());CHECK(p.consume(292));
 CHECK(p.quantity(500)==1&&p.quantity(201)==5&&p.quantity(292)==1);bomb.cancel();
 if(argc>2) {
  CharacterData data;CHECK(loadCharacter(argv[2],&data)==LoadError::None);
  auto sourceClip=[&](uint32_t id){CharacterController::ActionClip out;int n=-1;
   for(unsigned i=0;i<data.anim_count;++i)if(data.anims[i].id==id)n=int(i);
   CHECK(n>=0);if(n>=0){out.clip_id=id;out.duration=data.anims[n].duration;CHECK(sourceActionWindows(data,n,&out,{},true));}return out;};
  auto inv=p;CharacterController c;c.setStart({},0,&world.collision);CHECK(c.damage(40));
  for(unsigned i=0;i<90;++i)c.update({},0,1.f/30,&world.collision);
  CharacterController::ActionClip phases[]={sourceClip(7585),sourceClip(7586),sourceClip(7587)};
  float consume=0;for(unsigned n=0;n<data.anim_count;++n)if(data.anims[n].id==7586)
   for(unsigned i=0;i<data.anims[n].event_count;++i){const auto& e=data.events[data.anims[n].first_event+i];if(e.type==65)consume=e.start;}
  EstusUse estus;CHECK(estus.configure(phases,consume));CHECK(inv.selectQuickSlot(0));CHECK(estus.begin(c,inv));
  CHECK(inv.selectQuickSlot(1));for(unsigned i=0;i<240;++i){c.update({},0,1.f/30,&world.collision);estus.update(1.f/30,c,inv);}
  CHECK(!estus.active()&&inv.quantity(201)==4&&inv.quantity(292)==1&&inv.quantity(500)==1);
  SoulItemUse resource;CHECK(resource.configure(sourceClip(7501),player_source::kSoulConsumeTime));
  CHECK(inv.selectQuickSlot(2));CHECK(resource.begin(c,inv,inv.consumable()));CHECK(inv.selectQuickSlot(0));
  unsigned receipts=0;for(unsigned i=0;i<240;++i){c.update({},0,1.f/30,&world.collision);auto receipt=resource.updateItem(1.f/30,c,inv);if(receipt.consumed){++receipts;CHECK(receipt.goods==500);}}
  CHECK(receipts==1&&!resource.active()&&inv.quantity(500)==0&&inv.humanity()==1&&inv.quantity(201)==4);
  freeCharacter(&data);
 }
 AsylumSaveData save;save.progression=p.snapshot();std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
 auto n=AsylumSaveCodec::encode(save,bytes.data(),bytes.size());CHECK(n>0);AsylumSaveData decoded;
 CHECK(AsylumSaveCodec::decode(bytes.data(),n,&decoded));ProgressionState q;CHECK(q.restore(decoded.progression));
 CHECK(q.activeQuickSlot()==2&&q.quickItem(0)==201&&q.quickItem(1)==292&&q.quickItem(2)==500);
 CHECK(q.quantity(292)==1&&q.quantity(500)==1&&!std::strcmp(q.characterName(),p.characterName()));
 auto bad=p.snapshot();bad.active_quick=255;CHECK(!q.restore(bad));bad=p.snapshot();bad.quick_items[3]=9999;CHECK(!q.restore(bad));
 bad=p.snapshot();bad.quick_items[3]=292;CHECK(!q.restore(bad));bad=p.snapshot();bad.consumable=201;CHECK(!q.restore(bad));
 // Freeze the immediately previous wire layout, recalculate CRC, decode through legacy path.
 // The quick block: its count, then the five goods.
 std::vector<uint8_t> block{5};for(unsigned i=0;i<5;++i)for(unsigned k=0;k<4;++k)block.push_back(uint8_t(p.quickItem(i)>>(8*k)));
 const auto found=std::search(bytes.begin(),bytes.begin()+n,block.begin(),block.end());CHECK(found!=bytes.begin()+n);
 CHECK(std::search(found+1,bytes.begin()+n,block.begin(),block.end())==bytes.begin()+n);
 const size_t quick=size_t(found-bytes.begin());
 // Before it: the name, class and hair (20 bytes), the other slots (43), the bonfires (1 + 9 each): one until envelope 14, two here.
 const size_t bonfires=quick-20-43-19;CHECK(bytes[bonfires]==2);
 std::vector<uint8_t> old(bytes.begin(),bytes.begin()+quick);old[bonfires]=1;old.erase(old.begin()+bonfires+10,old.begin()+bonfires+19);old[4]=11;old[5]=0;
 const auto len=old.size()-12;old[6]=uint8_t(len);old[7]=uint8_t(len>>8);old[12+21+4]=13;old[12+21+5]=0;
 auto crc=ds::crc32(old.data()+12,len);for(unsigned i=0;i<4;++i)old[8+i]=uint8_t(crc>>(8*i));
 CHECK(AsylumSaveCodec::decode(old.data(),old.size(),&decoded));CHECK(q.restore(decoded.progression));
 CHECK(q.quickItem(0)==500&&q.activeQuickSlot()==0&&!q.quickItem(1));CHECK(q.quantity(292)==p.quantity(292));
 CHECK(!std::strcmp(q.characterName(),p.characterName())&&q.hair()==p.hair());
 // No partial mutation when a slot block is malformed, even with a valid CRC.
 bytes[quick+21]=255;crc=ds::crc32(bytes.data()+12,n-12);for(unsigned i=0;i<4;++i)bytes[8+i]=uint8_t(crc>>(8*i));
 CHECK(!AsylumSaveCodec::decode(bytes.data(),n,&decoded));CHECK(!AsylumSaveCodec::decode(bytes.data(),n-1,&decoded));
 CHECK(p.loseSouls({}));p.resetEnemyDefeats();CHECK(p.refillEstus());CHECK(p.quickItem(1)==292&&p.quickItem(2)==500);
 // Inventory assign opens a five-choice popup; Cancel emits nothing, not a use request.
 DualScreenUI ui;CHECK(ui.initialize());InventorySnapshot inv;
 inv.count=1;inv.entries[0]={goods(292),p.quantity(292)};
 ui.setInventory(inv);ui.setEquipment(equipmentFromProgression(p));ui.openMenu(UiScreen::Inventory);
 key(ui,kUiConfirm);key(ui,kUiDown);key(ui,kUiConfirm);
 CHECK(ui.model().popup==PopupKind::QuickAssign&&ui.model().popup_count==5);CHECK(!ui.pendingActions());
 CHECK(!ui.model().popup_entries[0].enabled&&ui.model().popup_entries[1].enabled);
 key(ui,kUiBack);CHECK(!ui.pendingActions());key(ui,kUiConfirm);key(ui,kUiDown);key(ui,kUiConfirm);
 key(ui,kUiDown);key(ui,kUiConfirm);auto a=ui.consumeAction();CHECK(a.type==UIActionType::AssignQuickSlot&&a.slot==1&&a.item.id==292);
 ui.closeMenu();
 UiSkin skin;if(argc>1){CHECK(skin.loadFile(argv[1])==SkinError::None);ui.setPresentation(&skin,HudLayout::Adapted);}
 const auto& draw=ui.lowerScreen();unsigned slots=0;
 for(unsigned i=0;i<draw.hitCount();++i){auto h=draw.hitAt(i);if(h.kind!=HitKind::QuickSlot)continue;++slots;
  CHECK(h.x>=0&&h.y>=0&&h.x+h.w<=320&&h.y+h.h<=240);CHECK(h.w>=40&&h.h>=30);
  for(unsigned j=0;j<draw.hitCount();++j){auto b=draw.hitAt(j);if(j==i)continue;
   CHECK(h.x+h.w<=b.x||b.x+b.w<=h.x||h.y+h.h<=b.y||b.y+b.h<=h.y);}
 }
 CHECK(slots==5);
 UIInput touch;touch.touch_pressed=true;touch.touch_x=85;touch.touch_y=130;ui.update(touch,1.f/30);
 a=ui.consumeAction();CHECK(a.type==UIActionType::SelectItem&&a.slot==1&&a.item.id==292);CHECK(!ui.pendingActions());
 // Physical X uses the edge (never the held/repeat mask); UI menu D-pad still repeats normally.
 UiInputMapper mapper;auto edge=mapper.map(hid::kX,hid::kX,0,0,1.f/30);CHECK(!edge.pressed);
 CHECK(p.selectQuickSlot(0));for(unsigned tick=0;tick<90;++tick){uint32_t down=tick?0:hid::kX;if(down&hid::kX)p.cycleQuickSlot();}
 CHECK(p.activeQuickSlot()==1);ui.shutdown();skin.reset();
 std::printf("quick items: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
