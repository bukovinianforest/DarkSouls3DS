// Actual UI adapter, CharacterWorld handles and DualScreenUI action queue.
// The source DSA is reused as a transform fixture; no GPU, DSP or NPC AI runs.
#include "runtime/game_runtime.h"
#include "runtime/maps/burg_module.h"
#include "gameplay/progression/male_merchant_source_tables.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>
#include <string>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class MerchantProbe final:public BurgSeamModule {
public:using BurgSeamModule::publishMerchant;using BurgSeamModule::merchantAction;
    using BurgSeamModule::merchantInteraction;using BurgSeamModule::merchantInRange;
};
class MerchantFloor final:public WorldCollision {
public:
    bool valid()const override{return true;}
    int resolveCapsule(Vec3*,float,float)const override{return 0;}
    bool raycast(const Vec3& p,const Vec3& d,float distance,SurfaceHit* h)const override {
        if(d.y>=0 || p.y<0 || p.y>distance)return false;
        h->distance=p.y;h->point={p.x,0,p.z};h->normal={0,1,0};return true;
    }
};
class RuntimeInputHarness {
public:
    static void run(const MerchantProfile& profile,const char* text_root,const char* skin_path,bool touch,const CharacterData& data) {
        ds::app::GameApp app;PersistentSession persistent;auto& p=persistent.progression;
        p.newGame(73);assert(p.enterMap(profile.map));p.addSouls(100000);
        auto runtime=std::make_unique<GameRuntime>(app,persistent);auto& r=*runtime;
        auto& actors=r.map_.actors;AnimSystemConfig animation;animation.max_instances=1;animation.max_models=1;
        assert(actors.anim.init(animation));assert(actors.world.init(&actors.anim,1,1));
        const int model=actors.world.addModel(&data,"fixture");assert(model>=0);
        CharTransform transform;transform.position={0,0,-1};
        auto& actor=actors.actors[0];actor=Actor{};actor.ch=actors.world.create(model,transform);
        assert(actor.ch);actor.entity_id=int32_t(profile.entity);actors.actor_count=1;r.map_.merchant_ready=true;
        MerchantFloor floor;r.player.setStart({},0,&floor);
        assert(std::strlen(text_root)<sizeof(r.map_.map_dir));std::strcpy(r.map_.map_dir,text_root);
        ui::UiSkin skin;assert(skin.loadFile(skin_path)==ui::SkinError::None);
        ui::UiConfig ui_config;ui_config.skin=&skin;
        assert(r.ui.initialize(ui_config));assert(r.ui.originalStyle());r.ui_ready=r.ui_active=true;
        MerchantProbe module;auto& merchant=r.map_.merchant;
        assert(merchant.bind(profile));assert(module.merchantInRange(r,true));
        r.player.setStart({},3.14159265f,&floor);assert(!module.merchantInRange(r,true));
        r.player.setStart({},0,&floor);assert(actors.world.setYaw(actor.ch,2.4f));
        assert(module.merchantInRange(r,true)); // player facing, independent of NPC yaw
        RuntimeFrame opening{};opening.down=KEY_A;
        assert(module.merchantInteraction(r,opening));assert(!(opening.down&KEY_A));assert(merchant.active());
        assert(!persistent.finite_audio.initialized());
        assert(r.ui.model().dialogue.active && r.ui.model().dialogue.text[0]);
        assert(!std::strcmp(r.ui.model().dialogue.speaker,profile.speaker));
        const auto upper=r.ui.upperRevision(),lower=r.ui.lowerRevision();
        module.publishMerchant(r);assert(r.ui.upperRevision()==upper && r.ui.lowerRevision()==lower);
        auto dispatch=[&]() {
            auto last=ui::UIAction{};
            while(r.ui.pendingActions()){last=r.ui.consumeAction();assert(module.merchantAction(r,last));}
            return last;
        };
        auto press=[&](uint32_t button) {
            ui::UIInput input;input.pressed=button;r.ui.update(input,.016f);
            auto action=dispatch();r.ui.update({},.016f);return action;
        };
        auto choice=[&](unsigned index) {
            if(touch) {
                const auto& draw=r.ui.lowerScreen();const ui::HitRegion* hit=nullptr;
                for(unsigned i=0;i<draw.hitCount();++i) {
                    const auto& h=draw.hitAt(i);if(h.kind==ui::HitKind::DialogueAction && h.index==index)hit=&h;
                }
                if(!hit)std::fprintf(stderr,"missing touch target entity=%u stage=%u index=%u hits=%u\n",profile.entity,unsigned(merchant.stage()),index,draw.hitCount());
                assert(hit);ui::UIInput input;input.touch_pressed=true;
                input.touch_x=hit->x+hit->w/2;input.touch_y=hit->y+hit->h/2;
                r.ui.update(input,.016f);auto action=dispatch();r.ui.update({},.016f);return action;
            }
            while(r.ui.model().dialogue.selected_choice!=index)press(ui::kUiDown);
            return press(ui::kUiConfirm);
        };
        while(merchant.stage()==Merchant::Stage::Talk)choice(0);
        assert(r.ui.upperRevision()>upper && r.ui.lowerRevision()>lower);
        assert(merchant.stage()==Merchant::Stage::Menu);choice(0);
        const unsigned index=profile.entity==6230?1:7;
        RuntimeFrame frame{};frame.down=KEY_R;
        for(unsigned i=0;i<index/3;++i)module.uiInput(r,frame);
        choice(index%3);assert(merchant.stage()==Merchant::Stage::Confirm);
        assert(r.ui.model().dialogue.quantity_controls);
        const auto& row=*merchant.item(index);const auto key=inventoryKey(ItemKind(row.category),row.item);
        const auto souls=p.souls(),owned=p.quantity(key),stock=merchant.remaining(index,p);
        if(touch)choice(4);else press(ui::kUiRight);
        assert(merchant.amount()==2);assert(std::strstr(r.ui.model().dialogue.choices[0],"x2"));
        press(ui::kUiBack);assert(merchant.stage()==Merchant::Stage::Shop);
        assert(p.souls()==souls && p.quantity(key)==owned);
        choice(index%3);if(touch)choice(4);else press(ui::kUiRight);
        const auto confirm=choice(0);assert(merchant.stage()==Merchant::Stage::Shop);
        assert(p.souls()==souls-row.price*2 && p.quantity(key)==owned+2);
        assert(merchant.remaining(index,p)==(stock==UINT32_MAX?stock:stock-2));
        for(unsigned i=0;i<3;++i)assert(module.merchantAction(r,confirm));
        assert(merchant.stage()==Merchant::Stage::Shop && p.quantity(key)==owned+2);
        press(ui::kUiBack);choice(2);assert(merchant.stage()==Merchant::Stage::Talk);
        assert(r.ui.model().dialogue.text[0]);
        while(merchant.active())choice(0);
        assert(!r.ui.dialogueActive());
        AsylumSaveData saved{},decoded{};saved.progression=p.snapshot();
        std::array<uint8_t,AsylumSaveCodec::kMaxEncodedBytes> bytes{};
        const auto size=AsylumSaveCodec::encode(saved,bytes.data(),bytes.size());assert(size);
        assert(AsylumSaveCodec::decode(bytes.data(),size,&decoded));ProgressionState restored;
        assert(restored.restore(decoded.progression));assert(restored.souls()==p.souls());
        assert(restored.quantity(key)==owned+2 && merchant.remaining(index,restored)==merchant.remaining(index,p));
        assert(merchant.open(p));module.publishMerchant(r);assert(p.setFlag(profile.hostile_flag));
        press(ui::kUiConfirm);assert(!merchant.active() && !r.ui.dialogueActive());
        assert(p.setFlag(profile.hostile_flag,false));assert(merchant.open(p));module.publishMerchant(r);
        assert(p.setFlag(profile.dead_flag));press(ui::kUiConfirm);assert(!merchant.active());
        assert(p.setFlag(profile.dead_flag,false));
        for(unsigned failure=0;failure<5;++failure) {
            assert(actors.world.setPosition(actor.ch,{0,0,-1}));actor.health=100;actor.visit_enabled=true;
            assert(actors.world.setVisible(actor.ch,true));assert(merchant.open(p));module.publishMerchant(r);
            while(merchant.stage()==Merchant::Stage::Talk)choice(0);
            choice(0);choice(1);assert(merchant.stage()==Merchant::Stage::Confirm);
            const auto before=p.souls();
            if(failure==0)assert(actors.world.setPosition(actor.ch,{0,0,-3.01f}));
            if(failure==1)actor.health=0;
            if(failure==2)assert(actors.world.setVisible(actor.ch,false));
            if(failure==3)actor.visit_enabled=false;
            if(failure==4) {
                const auto stale=actor.ch;actors.world.destroy(stale);
                const auto reused=actors.world.create(model,transform);assert(reused && reused!=stale);
                assert(!actors.world.valid(stale)); // actor still holds old generation
            }
            choice(0);assert(!merchant.active() && p.souls()==before && !r.ui.dialogueActive());
        }
        // The same source gives female menu5m but shop3m; male menu is3m.
        actor.ch=actors.world.handleAt(0);actor.health=100;actor.visit_enabled=true;
        assert(actors.world.setPosition(actor.ch,{0,0,-1}));assert(actors.world.setVisible(actor.ch,true));
        assert(merchant.open(p));module.publishMerchant(r);
        assert(actors.world.setPosition(actor.ch,{0,0,-4}));
        while(merchant.stage()==Merchant::Stage::Talk)choice(0);
        if(profile.entity==6240){assert(merchant.stage()==Merchant::Stage::Menu);choice(0);}
        assert(!merchant.active());
        r.ui.shutdown();
        actors.world.shutdown();actors.anim.shutdown();
        std::printf("merchant UI entity=%u %s PASS: text/cache, quantity/cancel/repeat, purchase/save, source stage ranges, live actor/handle admission, no DSP\n",profile.entity,touch?"touch":"D-pad");
    }
};
}
int main(int argc,char** argv) {
    assert(argc==4);std::setvbuf(stdout,nullptr,_IONBF,0);
    CharacterData data;const auto file=std::string(argv[2])+"/chars/c2510/c2510.dsa";
    assert(loadCharacter(file.c_str(),&data)==LoadError::None);
    for(bool touch:{false,true}) {
        ds::runtime::RuntimeInputHarness::run(male_merchant_source::kProfile,argv[1],argv[3],touch,data);
        ds::runtime::RuntimeInputHarness::run(female_merchant_profile::kProfile,argv[2],argv[3],touch,data);
    }
    freeCharacter(&data);
}
