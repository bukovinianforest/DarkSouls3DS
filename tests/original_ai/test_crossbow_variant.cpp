#include "gameplay/ai/crossbow_variant_source.h"
#include "gameplay/ai/original_hollow.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
using namespace ds;using namespace ds::gameplay;
int main(int argc,char** argv) {
    assert(argc==3);const std::string root=argv[1];CharacterData data;
    assert(loadCharacter(argv[2],&data)==LoadError::None);
    const auto& profile=crossbow_variant_source::kProfile;
    NpcVariantAction action;assert(action.configure(profile,data));
    const auto duration=[&](uint32_t id){for(unsigned i=0;i<data.anim_count;++i)if(data.anims[i].id==id)return data.anims[i].duration;return -1.f;};
    unsigned motion=0,alias=0;for(unsigned i=0;i<data.anim_count;++i){if(data.anims[i].id==3010)motion=i;if(data.anims[i].id==3011)alias=i;}
    assert(motion!=alias && data.anims[motion].key_offset==data.anims[alias].key_offset);
    struct Allocations {unsigned count=0;size_t total=0,largest=0;std::unordered_map<const void*,size_t> sizes;} allocations;
    CharacterData segmented;
    assert(cloneSegmentedCharacter(data,&segmented,[](size_t bytes,void* user)->void*{
        auto& a=*static_cast<Allocations*>(user);++a.count;a.total+=bytes;
        if(bytes>a.largest)a.largest=bytes;
        void* p=std::malloc(bytes);a.sizes.emplace(p,bytes);return p;
    },std::free,&allocations,nullptr,nullptr,true)==LoadError::None);
    assert(segmented.clip_keys[motion]==segmented.clip_keys[alias]);
    const auto motion_bytes=allocations.sizes.at(segmented.clip_keys[motion]);
    assert(motion_bytes==compactClipKeyBytes(data,motion));
    std::printf("C4 resource file=%u dense_keys=%u core=%u clips=%u transition_dense=%u transition_compact=%zu unique_allocations=%u key_payload_total=%zu largest_key=%zu\n",
        data.size,unsigned(data.key_count*sizeof(dsf::AnimKey)),unsigned(data.size-data.key_count*sizeof(dsf::AnimKey)),data.anim_count,
        unsigned(data.anims[motion].frame_count*data.info->track_count*sizeof(dsf::AnimKey)),motion_bytes,
        allocations.count,allocations.total,allocations.largest);
    freeCharacter(&segmented);
    const float at=profile.modes[0].commit,end=duration(3011);
    assert(action.effect()==0 && action.mode()->ranged);
    assert(!action.start(3010,10) && !action.start(3011,NAN));
    assert(action.start(3011,10) && !action.start(3011,10));
    assert(!action.sample(3011,std::nextafter(at,0.f),false,1.f/60));
    action.cancel();assert(action.effect()==0 && action.mode()->ranged);
    assert(action.start(3011,10));assert(action.sample(3011,at,false,1.f/60));
    assert(action.effect()==5401 && !action.mode()->ranged && action.mode()->animation_offset==10000);
    assert(!action.sample(3011,at,false,0));action.cancel();
    assert(action.effect()==5401 && action.result()==NpcVariantAction::Result::Failed);
    assert(action.start(3010,10));assert(!action.sample(3011,at,false,1.f/60));
    assert(action.effect()==5401 && action.result()==NpcVariantAction::Result::Failed);
    assert(action.start(3010,10));assert(action.sample(3010,at,false,1.f/60));
    assert(action.effect()==5402 && action.mode()->ranged);
    assert(!action.sample(3010,duration(3010),true,1.f/60));assert(action.result()==NpcVariantAction::Result::Completed);
    action.reset();assert(action.effect()==0 && action.mode()->ranged);
    assert(action.start(3011,.1f));assert(!action.sample(3011,at,false,.1f));assert(action.effect()==0);
    assert(action.start(3011,10));assert(!action.sample(3011,NAN,false,.1f));assert(action.effect()==0);
    OriginalAi vm;assert(vm.load((root+"/ai/original.dai").c_str()));
    assert(vm.loadData((root+"/ai/original.aip").c_str(),"m10_01_00_00"));
    for(const char* part:{"c2550_0008","c2550_0009","c2550_0030","c2550_0032"}) {
        const auto* binding=vm.data()->bindingByPart(part);assert(crossbow_variant_source::supports(binding));
        OriginalHollow source;HollowAiSettings settings;settings.ranged=true;settings.animation_offset=20000;
        assert(source.attach(vm,binding->entity,binding->goal,binding->think,30,false,"m10_01_00_00",part));source.configure(settings);
        HollowAiInput in;in.player={0,0,1.7f};in.player_radius=.32f;in.dt=1.f/60;in.line_of_sight=true;
        in.nav_valid[0]=in.nav_valid[1]=true;HollowMeleePlan plan;
        // Without the weapon change (the game always has it: actor_lifecycle.cpp) the script's own blow at nobody is all that is left.
        assert(settings.source_plan(settings.source_context,in,plan));assert(!plan.animation_action && plan.count==1 && plan.clips[0]==3011);
        settings.source_reset(settings.source_context,true);in.action_available=in.variant_action_available=true;
        assert(settings.source_plan(settings.source_context,in,plan));
        assert(plan.source_goal==2100 && plan.animation_action==3011 && plan.duration==10 && !plan.face_target && !plan.count);
        action.reset();assert(action.start(plan.animation_action,plan.duration));
        assert(action.sample(3011,at,false,in.dt));assert(!action.sample(3011,end,true,in.dt));
        in.variant_effect=action.effect();in.action_finished=true;source.completeAction(in);settings.source_complete(settings.source_context,1);
        in.action_finished=false;assert(settings.source_plan(settings.source_context,in,plan));
        // Melee mode now reaches the original Approach/Attack queue, not another
        // self-target switch. No synthetic Lua script drives this assertion.
        for(unsigned i=0;i<8 && !plan.count;++i){assert(plan.animation_action!=3011);settings.source_complete(settings.source_context,1);assert(settings.source_plan(settings.source_context,in,plan));}
        assert(plan.count && plan.clips[0]>=3000 && plan.clips[0]<=3005);
        settings.source_reset(settings.source_context,false);in.player.z=15;
        assert(settings.source_plan(settings.source_context,in,plan));assert(plan.animation_action==3010);
        assert(action.start(3010,plan.duration));assert(action.sample(3010,at,false,in.dt));
        assert(!action.sample(3010,duration(3010),true,in.dt));in.variant_effect=action.effect();
        in.action_finished=true;source.completeAction(in);settings.source_complete(settings.source_context,1);in.action_finished=false;
        assert(settings.source_plan(settings.source_context,in,plan));assert(plan.count && plan.clips[0]>=3000 && plan.clips[0]<=3003);
        assert(source.error()==nullptr);
        std::printf("PASS %s actual Lua close ->3011/5401 -> melee -> far3010/5402 -> ranged\n",part);
        // Source Act10 is not made available by the weapon-switch resource.
        settings.source_reset(settings.source_context,true);in.health_ratio=.2f;in.player.z=15;in.variant_effect=5401;
        bool refused_heal=false;
        for(unsigned attempt=0;attempt<64 && !refused_heal;++attempt) {
            settings.source_reset(settings.source_context,false);
            for(unsigned child=0;child<8 && !refused_heal;++child) {
                assert(settings.source_plan(settings.source_context,in,plan));
                assert(plan.animation_action!=3200);refused_heal=plan.unsupported_action==3200;
                settings.source_complete(settings.source_context,1);
            }
        }
        assert(refused_heal);std::puts("PASS low-HP heal remains an explicit unsupported source action");
    }
    freeCharacter(&data);std::puts("PASS source transition boundaries/repeat/timeout/interruption/reset/imported asset");
}
