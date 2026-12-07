// Reuse the existing real-asset boss/map fixture. This is API/pose regression, not gameplay acceptance.
#include "../engine/test_boss.cpp"

int main(int argc,char** argv) {
    using namespace ds::gameplay;
    if(argc!=2)return 2;
    const std::string map=argv[1];
    CharacterData c;
    if(loadCharacter((map+"/chars/c2232/c2232.dsa").c_str(),&c)!=LoadError::None)return 2;
    Map m(map);
    BCHECK(m.ok && c.instance_count==1);
    if(!m.ok || !c.instance_count){freeCharacter(&c);return 2;}
    const auto& inst=c.instances[0];
    const Vec3 home(inst.pos[0],inst.pos[1],inst.pos[2]);
    {
        Encounter e;
        BCHECK(e.start(&c,&m.col,home,inst.yaw,home+Vec3(0,0,-20)));
        for(uint32_t clip:{701u,3020u,3021u,3022u}) {
            BCHECK(e.boss.hasClip(clip));
            BCHECK(e.boss.setPlacement(home,inst.yaw));
            const int n=e.runOnce(clip,20,true);
            BCHECK(n>0 && n<600 && e.boss.clipState().finished);
            const auto p=e.boss.feet();
            BCHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        }
        AsylumDemonController b;b.reset();BCHECK(b.enterEncounter());BCHECK(b.beginEntrance());
        AsylumDemonInput in;in.clip_id=9060;in.clip_finished=true;b.update(in);
        in={};in.dt=Encounter::kDt;in.boss_feet=e.boss.feet();in.boss_yaw=e.boss.yaw();
        in.player_feet=in.boss_feet+Vec3(0,0,2);in.target_distance=2;
        in.target_visible=in.backstep_available=in.player_attacking=true;
        ProgressionState state;state.newGame();
        bool interrupted=false;
        for(int serial=0;serial<200 && !interrupted;++serial) {
            // Existing public API puts a real source TAE window in flight before an event arrives.
            e.boss.setAttacksEnabled(true);BCHECK(e.play(3000,false));
            const TaeAttackDriver::Window* windows=nullptr;
            for(int f=0;f<100 && !e.boss.activeAttacks(&windows);++f)e.step();
            BCHECK(e.boss.activeAttacks(&windows)>0);
            const auto cs=e.boss.clipState();in.clip_id=cs.anim_id;in.clip_finished=false;
            in.player_attack_serial=serial;
            bool started=false;
            const auto cmd=updateAsylumDemonBeforeAnimation(b,e.boss,in,state,&started);
            BCHECK(!cmd.play_clip || started);
            if(cmd.interrupt==AsylumBossInterrupt::FindAttack) {
                interrupted=true;
                BCHECK(cmd.clip_id==701 && b.state()==AsylumDemonState::BackStepping);
                BCHECK(e.boss.activeAttacks(&windows)==0 && e.boss.clipState().anim_id==701);
                e.step();BCHECK(e.boss.activeAttacks(&windows)==0);
            }
        }
        BCHECK(interrupted && !state.flag(16));
        BCHECK(resetAsylumDemonAfterPlayerDeath(b,e.boss,e.world,home,inst.yaw,false,home));
        BCHECK(b.hp()==813 && b.state()==AsylumDemonState::Idle && e.boss.clipState().anim_id==0);
        e.stop();BCHECK(!e.boss.active() && e.world.count()==0);
    }
    freeCharacter(&c);
    printf("boss goal runtime: %d checks, %d failures\n",g_checks,g_failures);
    return g_failures?1:0;
}
