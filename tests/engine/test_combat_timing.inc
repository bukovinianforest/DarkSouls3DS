// A source-sampled translating bone, with two sub-frame active intervals. Target positions
// distinguish correct contacts from startup/recovery/gap contacts, independently of render FPS.
void test_npc_window_timing() {
    dsf::CharInfo info{};info.bone_count=info.track_count=1;
    dsf::CharBone bone{};bone.parent=-1;bone.track=0;bone.local_q[3]=1;
    bone.inv_bind[0]=bone.inv_bind[5]=bone.inv_bind[10]=1;
    dsf::AnimKey keys[61]{};for(unsigned i=0;i<61;++i){keys[i].q[3]=32767;keys[i].t[0]=int16_t(i);}
    dsf::CharDummy dummy{};dummy.bone=0;dummy.pos[1]=.1f;
    dsf::CharAttack attack{};attack.behavior_judge_id=100;attack.ref_id=25000;
    attack.hit_count=1;attack.hits[0].dummy_a=0;attack.hits[0].dummy_b=-1;attack.hits[0].radius=.001f;
    dsf::TaeEvent events[2]{};
    for(unsigned i=0;i<2;++i){events[i].type=1;events[i].start=.023f+.05f*i;events[i].end=.028f+.05f*i;events[i].param_size=12;uint32_t judge=100;memcpy(events[i].params+8,&judge,4);}
    dsf::CharAnim clip{};clip.id=3000;clip.duration=1;clip.fps=60;clip.frame_count=61;clip.trans_scale=.1f;clip.event_count=2;
    CharacterData c;c.info=&info;c.bones=&bone;c.bone_count=1;c.keys=keys;c.key_count=61;
    c.anims=&clip;c.anim_count=1;c.events=events;c.event_count=2;c.dummies=&dummy;c.dummy_count=1;c.attacks=&attack;c.attack_count=1;
    Mat34 identity{};identity.m[0][0]=identity.m[1][1]=identity.m[2][2]=1;
    for(int schedule=0;schedule<4;++schedule) {
        CombatWorld cw;KCHECK(cw.init(8,32));const int owner=cw.add({.001f,.2f,1},{-10,0,0});
        int targets[4];const float x[]={.15f,.45f,.30f,.12f};unsigned hits[4]{};
        for(unsigned i=0;i<4;++i)targets[i]=cw.add({.001f,.2f,0},{x[i],0,0});
        TaeAttackDriver driver;float time=0;Mat34 model,skin;PoseSource pose;pose.model=&model;
        evaluatePose(c,0,0,&model,&skin);driver.update(cw,owner,c,0,0,0,pose,identity);
        for(unsigned frame=0;time<.16f;++frame) {
            const float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?1.f/20:(frame%2?1.f/20:1.f/30);
            const float next=time+dt;evaluatePose(c,0,next,&model,&skin);
            driver.update(cw,owner,c,0,time,next,pose,identity);time=next;
            HitEvent batch[8];while(unsigned n=cw.takeHits(batch,8))for(unsigned k=0;k<n;++k)
                for(unsigned i=0;i<4;++i)hits[i]+=batch[k].target==targets[i];
        }
        KCHECK(hits[0]==1 && hits[1]==1 && hits[2]==0 && hits[3]==0);
        const auto stats=driver.stats();KCHECK(stats.windows_opened==2 && stats.windows_closed==2);
        driver.endAll(cw);const TaeAttackDriver::Window* open=nullptr;KCHECK(driver.activeWindows(&open)==0);
        KCHECK(driver.update(cw,owner,c,0,NAN,time,pose,identity)==0);
        KCHECK(driver.activeWindows(&open)==0);
        printf("NPC timing schedule%d: active %u/%u gap %u startup %u windows %u/%u\n",schedule,hits[0],hits[1],hits[2],hits[3],stats.windows_opened,stats.windows_closed);
    }
}
