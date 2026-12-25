#include "runtime/player_death.h"
#include "gameplay/progression/character_creation.h"
#include "gameplay/progression/save_queue.h"
#include "gameplay/progression/firelink_events.h"
#include "gameplay/combat/equipment_combat.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_system.h"
#include "ui/ui_skin.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <filesystem>
#include <limits>
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do { ++checks; if(!(x)){++failures;std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);} } while(0)
constexpr uint32_t ringKey=inventoryKey(ItemKind::Accessory,126);
static ProgressionState initial(bool human=true,bool stain=true,uint32_t souls=1234,uint32_t humanity=7) {
    CharacterDraft draft;std::strcpy(draft.name,"Sacrifice Review");draft.hair=1;draft.gift_row=2407;
    ProgressionState p;CHECK(buildCreatedCharacter(draft,73,&p));
    CHECK(p.enterMap(1002));
    unsigned treasure=0;for(;treasure<sizeof(firelink_source::kTreasures)/sizeof(firelink_source::kTreasures[0]);++treasure)
        if(firelink_source::kTreasures[treasure].lot==1020130)break;
    CHECK(FirelinkEvents::collect(treasure,p)==ProgressionState::LotResult::Awarded); // existing pickup path
    CHECK(FirelinkEvents::collect(treasure,p)==ProgressionState::LotResult::AlreadyAwarded);
    CHECK(p.add(292,3));CHECK(p.add(500,2));CHECK(p.assignQuickSlot(1,292));CHECK(p.assignQuickSlot(4,500));CHECK(p.selectQuickSlot(4));
    CHECK(p.setFlag(11010901));CHECK(p.setFlag(11010100));
    auto v=p.snapshot();v.human=human;v.souls=souls;v.humanity=humanity;v.current_map=1001;
    if(stain){v.recovery={4321,{1,2,3},9};v.recovery_map=1002;}
    CHECK(p.restore(v));return p;
}
static bool equal(const ProgressionState::Snapshot& a,const ProgressionState::Snapshot& b) {
    AsylumSaveData x,y;x.progression=a;y.progression=b;uint8_t bx[AsylumSaveCodec::kMaxEncodedBytes],by[sizeof(bx)];
    auto nx=AsylumSaveCodec::encode(x,bx,sizeof(bx));auto ny=AsylumSaveCodec::encode(y,by,sizeof(by));
    return nx && nx==ny && !std::memcmp(bx,by,nx);
}
static void unchanged(const ProgressionState& p,const ProgressionState::Snapshot& before) {
    const auto a=p.snapshot();CHECK(!std::strcmp(a.character_name,before.character_name));CHECK(a.hair==before.hair && a.source_class==before.source_class);
    CHECK(a.stats==before.stats && a.active_quick==before.active_quick);
    for(unsigned i=0;i<5;++i)CHECK(a.quick_items[i]==before.quick_items[i]);
    CHECK(a.flags_count==before.flags_count && !std::memcmp(a.flags,before.flags,sizeof(a.flags)));
    CHECK(a.current_map==before.current_map && a.rested_bonfire==before.rested_bonfire);
    CHECK(a.estus_capacity==before.estus_capacity && !std::memcmp(a.kindling,before.kindling,sizeof(a.kindling)));
    CHECK(a.weapon==before.weapon && a.shield==before.shield && !std::memcmp(a.armor,before.armor,sizeof(a.armor)));
    CHECK(a.defeated_count==before.defeated_count && a.loot_count==before.loot_count && a.loot_rng==before.loot_rng);
    CHECK(p.quantity(292)==3 && p.quantity(500)==2);
}
static void ordinary() {
    for(bool owned:{false,true}){
        auto p=initial();if(!owned)CHECK(p.consume(ringKey));
        const auto before=p.snapshot();float timer=-1;ProgressionState::DeathResult r;
        CHECK(ds::runtime::beginPlayerDeath(p,{4,5,6},timer,&r));CHECK(r==ProgressionState::DeathResult::Bloodstain);
        CHECK(!p.souls() && !p.humanity() && !p.human());CHECK(p.recoveryMap()==1001);
        CHECK(p.recovery().souls==1234 && p.recovery().humanity==7 && p.recovery().position.y==5);
        CHECK(p.quantity(ringKey)==unsigned(owned));unchanged(p,before);
        const auto after=p.snapshot();CHECK(!ds::runtime::beginPlayerDeath(p,{9,9,9},timer,&r));CHECK(equal(after,p.snapshot()));
    }
}
static void protectedDeath(bool human,bool stain,uint32_t souls,uint32_t humanity,EquipmentSlot slot,unsigned copies) {
    auto p=initial(human,stain,souls,humanity);if(copies>1)CHECK(p.add(ringKey,copies-1));
    const auto qty=p.quantity(ringKey);CHECK(p.equip(slot,126));CHECK(p.equip(slot,126));CHECK(p.quantity(ringKey)==qty);
    CHECK(!p.equip(slot==EquipmentSlot::Ring1?EquipmentSlot::Ring2:EquipmentSlot::Ring1,126));
    CHECK(p.equip(slot,0));CHECK(p.quantity(ringKey)==qty);CHECK(p.equip(slot,126));
    const auto before=p.snapshot();const auto rev=p.revision();float timer=-1;ProgressionState::DeathResult result;
    CHECK(ds::runtime::beginPlayerDeath(p,{4,5,6},timer,&result));CHECK(result==ProgressionState::DeathResult::Sacrifice);
    CHECK(p.revision()==rev+1 && timer==0);CHECK(p.souls()==souls && p.humanity()==humanity && p.human()==human);
    CHECK(p.quantity(ringKey)==copies-1 && p.equipped(slot)==0);CHECK(p.recoveryMap()==before.recovery_map);
    CHECK(p.recovery().souls==before.recovery.souls && p.recovery().humanity==before.recovery.humanity);
    CHECK(p.recovery().position.x==before.recovery.position.x && p.recovery().position.y==before.recovery.position.y && p.recovery().position.z==before.recovery.position.z);
    unchanged(p,before);const auto after=p.snapshot();
    for(int i=0;i<4;++i){timer+=.5f;CHECK(!ds::runtime::beginPlayerDeath(p,{7,8,9},timer,&result));}
    CHECK(equal(after,p.snapshot()) && p.revision()==rev+1);
    ProgressionState loaded;CHECK(loaded.restore(after));CHECK(equal(after,loaded.snapshot()));
    if(stain){
        auto recovered=loaded;CHECK(recovered.enterMap(before.recovery_map));
        const uint32_t soul_room=ProgressionState::kMaxSouls-souls;
        const uint32_t credited=before.recovery.souls<soul_room?before.recovery.souls:soul_room;
        CHECK(recovered.recoverSouls()==credited && recovered.souls()==souls+credited);
        CHECK(recovered.humanity()==(humanity+before.recovery.humanity>99?99:humanity+before.recovery.humanity));
        const auto once=recovered.snapshot();CHECK(!recovered.recoverSouls() && equal(once,recovered.snapshot()));
    }
    // New life: a spare remains un-equipped; the next actual death follows the ordinary rule.
    timer=-1;CHECK(ds::runtime::beginPlayerDeath(loaded,{7,8,9},timer,&result));CHECK(result==ProgressionState::DeathResult::Bloodstain);
    CHECK(!loaded.souls() && !loaded.humanity() && !loaded.human());CHECK(loaded.quantity(ringKey)==copies-1);
    CHECK(loaded.recoveryMap()==1001 && loaded.recovery().souls==souls && loaded.recovery().humanity==humanity);
}
// The rare ring protects the same way; worn together, the plain one breaks first and the rare one stays.
static void rareRing() {
    const uint32_t rare=inventoryKey(ItemKind::Accessory,127);
    auto p=initial();CHECK(p.add(rare,1));CHECK(p.equip(EquipmentSlot::Ring1,127));CHECK(p.equip(EquipmentSlot::Ring2,126));
    const auto souls=p.souls(),humanity=p.humanity();
    CHECK(p.resolveDeath({4,5,6})==ProgressionState::DeathResult::Sacrifice);
    CHECK(!p.equipped(EquipmentSlot::Ring2) && p.equipped(EquipmentSlot::Ring1)==127 && p.quantity(rare)==1);
    CHECK(p.resolveDeath({4,5,6})==ProgressionState::DeathResult::Sacrifice);
    CHECK(!p.equipped(EquipmentSlot::Ring1) && !p.quantity(rare) && p.souls()==souls && p.humanity()==humanity);
    CHECK(p.resolveDeath({4,5,6})==ProgressionState::DeathResult::Bloodstain && !p.souls());
}
// A petrified death passes the plain ring by and leaves the curse; only the rare ring protects, and it lifts the curse at any death.
static void petrifiedDeath() {
    const uint32_t rare=inventoryKey(ItemKind::Accessory,127);constexpr uint32_t curse=751;
    auto p=initial();CHECK(p.equip(EquipmentSlot::Ring1,126));CHECK(!p.flag(curse));
    float timer=-1;ProgressionState::DeathResult result;CHECK(ds::runtime::beginPlayerDeath(p,{4,5,6},timer,&result,true));
    CHECK(result==ProgressionState::DeathResult::Bloodstain && !p.souls() && p.flag(curse));
    CHECK(p.equipped(EquipmentSlot::Ring1)==126 && p.quantity(ringKey)==1);
    ProgressionState loaded;CHECK(loaded.restore(p.snapshot()) && loaded.flag(curse));
    CHECK(p.resolveDeath({4,5,6})==ProgressionState::DeathResult::Sacrifice && p.flag(curse)); // 126 does not lift it
    CHECK(p.add(rare,2));CHECK(p.equip(EquipmentSlot::Ring2,127));
    CHECK(p.resolveDeath({4,5,6},true)==ProgressionState::DeathResult::Sacrifice && !p.flag(curse) && p.quantity(rare)==1);
    CHECK(!p.equipped(EquipmentSlot::Ring2));
}
static void persistence(const char* directory) {
    auto p=initial();CHECK(p.add(ringKey,1));CHECK(p.equip(EquipmentSlot::Ring2,126));
    AsylumSaveData before;before.progression=p.snapshot();before.checkpoint_valid=true;before.checkpoint_entity=1022960;
    before.checkpoint_position={1,2,3};before.checkpoint_yaw=.5f;
    const auto path=std::string(directory)+"/save";ProgressionSaveQueue queue;CHECK(queue.init(path.c_str()));
    CHECK(queue.submit(before,p.revision())); // queued pre-death job must remain a complete pre-death state
    float timer=-1;ProgressionState::DeathResult result;CHECK(ds::runtime::beginPlayerDeath(p,{4,5,6},timer,&result));
    const auto revision=p.revision();AsylumSaveData after=before;after.progression=p.snapshot();
    CHECK(queue.serviceOne());AsylumSaveData disk;CHECK(AsylumSaveCodec::loadFile(path.c_str(),&disk));CHECK(equal(disk.progression,before.progression));
    ProgressionState pre;CHECK(pre.restore(disk.progression));CHECK(pre.equipped(EquipmentSlot::Ring2)==126 && pre.quantity(ringKey)==2);
    const auto retryPath=std::string(directory)+"/missing/save";ProgressionSaveQueue retry;CHECK(retry.init(retryPath.c_str()));
    CHECK(retry.submit(after,revision));CHECK(retry.serviceOne());CHECK(retry.failures()==1 && !retry.writtenRevision());
    CHECK(p.revision()==revision && p.quantity(ringKey)==1);
    CHECK(AsylumSaveCodec::loadFile(path.c_str(),&disk) && equal(disk.progression,before.progression));
    CHECK(std::filesystem::create_directory(std::string(directory)+"/missing"));
    CHECK(retry.submit(after,revision));CHECK(retry.serviceOne() && retry.writtenRevision()==revision);
    CHECK(AsylumSaveCodec::loadFile(retryPath.c_str(),&disk));CHECK(equal(disk.progression,after.progression));
    CHECK(disk.checkpoint_valid && disk.checkpoint_entity==before.checkpoint_entity && disk.checkpoint_yaw==before.checkpoint_yaw);
    CHECK(queue.submit(after,revision));CHECK(queue.serviceOne());CHECK(AsylumSaveCodec::loadFile(path.c_str(),&disk));CHECK(equal(disk.progression,after.progression));
    CHECK(AsylumSaveCodec::loadPrimaryFile((path+".bak").c_str(),&disk));CHECK(equal(disk.progression,before.progression));
    CHECK(p.revision()==revision && !retry.pending() && !queue.pending());
    auto bad=after.progression;bad.rings[0]=126;bad.rings[1]=126;CHECK(!p.restore(bad));CHECK(equal(p.snapshot(),after.progression));
}
static void ui(const char* bundle) {
    auto p=initial();const auto before=p.snapshot();auto next=p;CHECK(next.equip(EquipmentSlot::Ring2,126));
    auto e=ds::ui::equipmentFromProgression(p);ds::ui::equipmentDetails(&e,p,&next,false,100,9);
    CHECK(std::strstr(e.details[0],"HP ") && std::strstr(e.details[2],"OFF>ON"));CHECK(equal(before,p.snapshot()));
    CHECK(equippedMaxHealth(p)==equippedMaxHealth(next) && equippedMaxStamina(p)==equippedMaxStamina(next));
    CHECK(ds::ui::gameItemCatalog().find({ds::ui::ItemSpace::Ring,126})->caps & ds::ui::kCapEquip);
    ds::ui::UiSkin skin;CHECK(skin.loadFile((std::string(bundle)+"/ui/ui_original.dsu").c_str())==ds::ui::SkinError::None);
    // Existing bundle does not export EquIcon4026. Keep the original UI neutral
    // category-frame/name fallback, never substitute another item icon.
    const int icon=skin.iconSprite(uint8_t(ds::ui::ItemSpace::Ring),126,ds::ui::IconSize::List);
    CHECK(icon>=0 || skin.sprite(ds::ui::SkinSprite::MenuCatRing));
    std::printf("asset: accessory126 icon=%d; original ring-category/name fallback when absent\n",icon);
    CHECK(skin.textWidth(ds::ui::SkinFont::Small,e.details[2])<=286);
    float timer=-1;ProgressionState::DeathResult result;CHECK(ds::runtime::beginPlayerDeath(next,{1,2,3},timer,&result));
    e=ds::ui::equipmentFromProgression(next);CHECK(!e.slots[9].item.valid());
    ds::ui::DualScreenUI screen;CHECK(screen.initialize());screen.postMessage("Ring broke. Death penalty avoided.",6);CHECK(screen.model().message_time>0);
    screen.shutdown();skin.reset();CHECK(!skin.valid());
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    ordinary();protectedDeath(true,true,1234,7,EquipmentSlot::Ring1,1);
    protectedDeath(false,false,0,0,EquipmentSlot::Ring2,1);
    protectedDeath(true,false,0,0,EquipmentSlot::Ring2,3);
    protectedDeath(false,true,ProgressionState::kMaxSouls,99,EquipmentSlot::Ring2,3);
    char directory[]="/tmp/ds-sacrifice-XXXXXX";CHECK(mkdtemp(directory));persistence(directory);std::filesystem::remove_all(directory);
    rareRing();petrifiedDeath();ui(argv[1]);std::printf("sacrifice: %u checks, %u failures; save %u snapshot %u\n",checks,failures,AsylumSaveCodec::kVersion,ProgressionState::Snapshot().version);return failures?1:0;
}
