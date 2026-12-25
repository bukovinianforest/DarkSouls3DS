// CPU integration: real Burg rat Lua/TAE/contact, then isolated player fixed-step
// item/persistence/UI controls. HOST placement is not a native route witness.
#include "runtime/game_runtime.h"
#include <cassert>
#include <memory>
#include <cstdio>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static int run(const char* assets) {
        ds::app::GameApp app;PersistentSession persistent;auto runtime=std::make_unique<GameRuntime>(app,persistent);
        auto& r=*runtime;auto& m=r.map_;auto& cfg=app.config();auto& p=persistent.progression;
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);std::strcpy(cfg.map,"m10_01_00_00");
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;
        p.newGame(11);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Burg));
        assert(p.add(271,1));assert(p.assignQuickSlot(1,271));assert(p.selectQuickSlot(1));
        m.lifecycle_.begin();std::strcpy(m.map_id_,cfg.map);assert(r.loadScene());r.initializeActors();assert(r.initializePlayer());
        auto& actors=m.actors;int target=-1;
        for(int i=0;i<actors.actor_count;++i)if(!std::strcmp(actors.world.name(actors.actors[i].ch),"c1201_0002"))target=i;
        assert(target>=0);auto& rat=actors.actors[target];const int ai_index=enemyAiForActor(&actors,target);assert(ai_index>=0);
        auto& ai=actors.enemy_ai[ai_index];assert(ai.use_tae_attack_driver);
        CharTransform transform;assert(actors.world.getTransform(rat.ch,&transform));
        const float yaw=2*std::atan2(transform.rotation[1],transform.rotation[3]);
        const Vec3 desired=transform.position+Vec3(std::sin(yaw),0,std::cos(yaw))*1.4f;SurfaceHit support;
        assert(r.gameplayCollision().ground(desired+Vec3(0,1,0),2,&support));assert(support.normal.y>=.65f);
        r.player.setStart(support.point,yaw,&r.gameplayCollision());
        std::printf("HOST rat front fixture=(%.9f %.9f %.9f) support=%d; original actor retained\n",support.point.x,support.point.y,support.point.z,support.part);
        unsigned tick=0,accepted=0;auto& effects=persistent.player_.effects();
        for(;tick<1800 && !effects.active(ds::gameplay::ailment_source::kPoison) && r.player.health()>0;++tick) {
            const unsigned before=effects.buildup(ds::gameplay::ailment_source::kPoison);RuntimeFrame f{};f.dt=1.f/60;f.simulation_steps=1;r.frame=tick;
            r.prepareView(f);r.updateCombat(f);
            if(effects.buildup(ds::gameplay::ailment_source::kPoison)>before || effects.active(ds::gameplay::ailment_source::kPoison))++accepted;
            // Taking the drained contact queue twice cannot reapply status.
            const auto after=effects.snapshot();const auto revision=p.revision();
            applyHits(&actors,&r.player,p,r.gameplayCollision(),r.frame,&r.combat_log,&effects);
            assert(effects.snapshot().ailments[0].tolerance==after.ailments[0].tolerance && effects.active(ds::gameplay::ailment_source::kPoison)==bool(after.ailments[0].effect));
            assert(p.revision()==revision);assert(!ai.source_ai.error());
            r.player.update({},0,1.f/60,&r.gameplayCollision());
        }
        assert(effects.active(ds::gameplay::ailment_source::kPoison) && accepted==2 && r.player.health()>0);
        std::printf("PASS original rat Lua/TAE contact and dedup activated poison: contacts=%u HP=%.9f frame=%u\n",accepted,r.player.health(),tick);
        // Player fixed-step owner is exercised without further NPC updates.
        // This isolates item/clock behavior; native capture must retain live AI.
        const float poisoned_hp=r.player.health();
        for(unsigned i=0;i<90;++i,++tick) {
            RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;r.frame=tick;assert(r.updatePlayer(f));
        }
        assert(effects.active(ds::gameplay::ailment_source::kPoison) && r.player.health()<poisoned_hp);
        ds::ui::DualScreenUI inventory;assert(inventory.initialize());ds::ui::InventorySnapshot items;
        items.count=1;items.entries[0]={ds::ui::goods(271),p.quantity(271)};
        inventory.setInventory(items);inventory.openMenu(ds::ui::UiScreen::Inventory);
        ds::ui::UIInput confirm;confirm.pressed=ds::ui::kUiConfirm;
        inventory.update(confirm,1.f/60);inventory.update(confirm,1.f/60);
        const auto use=inventory.consumeAction();
        assert(use.type==ds::ui::UIActionType::UseItem && use.item.id==271 && !inventory.pendingActions());
        assert(r.beginConsumable(use.item.id));inventory.shutdown();const auto revision=p.revision();
        for(unsigned i=0;i<160;++i,++tick) {
            RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;r.frame=tick;assert(r.updatePlayer(f));
        }
        assert(!r.effect_item_use.active() && !effects.active(ds::gameplay::ailment_source::kPoison) && !effects.buildup(ds::gameplay::ailment_source::kPoison));
        assert(p.quantity(271)==0 && p.revision()==revision+1);const float cured_hp=r.player.health();
        for(unsigned i=0;i<120;++i,++tick) {
            RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;r.frame=tick;assert(r.updatePlayer(f));
        }
        assert(r.player.health()==cured_hp && !r.beginConsumable(271));
        std::printf("PASS production fixed-step poison ticks and moss7500: one debit, no repeat, HP=%.9f\n",cured_hp);
        ds::ui::UiSkin skin;char path[1024];std::snprintf(path,sizeof(path),"%s/ui/ui_original.dsu",assets);
        assert(skin.loadFile(path)==ds::ui::SkinError::None);
        ds::ui::DualScreenUI ui;ds::ui::UiConfig config;config.skin=&skin;assert(ui.initialize(config));
        auto status=ui.model().status;status.ailment_buildup={45,66,true};ui.setPlayerStatus(status);
        auto hasText=[&](const char* expected){const auto& draw=ui.upperHud();assert(!draw.overflowed());
            for(unsigned i=0;i<draw.count();++i){const auto c=draw.cmd(i);if(c.op==ds::ui::DrawOp::SkinText && !std::strcmp(draw.textAt(c.text),expected))return true;}return false;};
        assert(hasText("Poison"));const auto allocations=ui.stats().allocations;
        status.ailments_active=1;status.ailment_buildup.value=0;ui.setPlayerStatus(status);assert(hasText("Poisoned"));
        status.ailments_active=0;ui.setPlayerStatus(status);assert(!hasText("Poisoned") && !hasText("Poison"));
        assert(ui.stats().allocations==allocations && !ui.stats().overflows);ui.shutdown();skin.reset();
        std::puts("PASS source HUD buildup/active/cure invalidation, bounded UI allocation");
        r.shutdown();return 0;
    }
};
}
int main(int argc,char** argv){assert(argc==2);setvbuf(stdout,nullptr,_IOLBF,0);return ds::runtime::RuntimeInputHarness::run(argv[1]);}
