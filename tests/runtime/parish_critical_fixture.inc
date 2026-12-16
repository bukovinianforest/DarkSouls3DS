// Task 10b two-hit cases, on real source rows since task 11 enabled their classes. TwoHitR1: the
// Halberd 1100000 two-handed heavy a38_4300 (TAE1 judges 300 then 301; kPlayerMotions hit 0 and
// hit 1 rows, AtkParam_Pc 3800300/3800301), the a38 pack next to c0000, the hands two-handing.
// TwoHitBackstab: the Hand Axe 700000 boar backstab a33_3400 (kMotions hit 0 and hit 1, TAE304 at
// 0.9 s and 2.4 s), the a30 pack. Both run the production admission/update/applyHits.
// LoadingRefused: the Scimitar 400000 (a28) backstab while its pack still loads and the a23 pack,
// pinned as for Solaire, puts the shared clip 233400 in the view: the backstab and the riposte are
// refused with "weapon-pack-loading" (the attack's "Weapon not ready"); once a28 is in the view the
// same backstab starts and lands once.
enum class ParishCase {Backstab,Ordinary,TwoHitR1,TwoHitBackstab,LoadingRefused};
static int parishReceiving(const char* map_directory,const char* characters,uint32_t key,bool ordinary,
                           float dt=1.f/60,ParishCase mode=ParishCase::Backstab) {
    if(ordinary && mode==ParishCase::Backstab)mode=ParishCase::Ordinary;
    ordinary=mode==ParishCase::Ordinary || mode==ParishCase::TwoHitR1;
    const unsigned frames=unsigned(8.f/dt+.5f);
    using namespace ds;
    using namespace ds::runtime;
    auto require=[](bool ok,const char* message) {
        if(!ok){std::fprintf(stderr,"FAIL Parish critical: %s\n",message);std::abort();}
    };
    CollisionData coll;
    require(loadCollision((std::string(map_directory)+"/collision.dsc").c_str(),&coll)==LoadError::None,"original collision");
    CollisionWorld world;CollisionQuery query;EngineWorldCollision collision;
    require(world.init(&coll) && query.init(&world) && collision.bind(&query),"collision owners");
    auto actors=std::make_unique<Actors>();
    auto& a=*actors;
    require(a.anim.init() && a.world.init(&a.anim) && a.combat.init(),"actor owners");
    auto& player_data=a.models[0].data;
    auto& target=a.models[1];
    const auto* profile=sourceEncounter(key);
    require(profile,"Parish actor source profile");
    auto load=[&](const char* name,Model& m) {
        const auto path=std::string(characters)+"/"+name+"/"+name+".dsa";
        require(loadCharacter(path.c_str(),&m.data)==LoadError::None,"character source");
        std::snprintf(m.name,sizeof(m.name),"%s",name);
        m.world_model=a.world.addModel(&m.data,name);
        require(m.world_model>=0 && trackVolumeBones(a.anim,a.world.animationModel(m.world_model),m.data),"tracked combat bones");
    };
    load("c0000",a.models[0]);load(profile->model,target);
    a.model_count=2;a.player_model=0;
    // The Knight's a23 clips (R1 233000, backstab 233400) live in the a23 pack next to c0000: the
    // player is read through the composite view, as the map load builds it (loadPlayerWeaponPacks).
    WeaponPackAllocator pack_keys;
    pack_keys.allocate_keys=[](size_t bytes,void*){return std::malloc(bytes);};pack_keys.release_keys=std::free;
    a.weapon_packs.configure((std::string(characters)+"/c0000").c_str(),pack_keys);
    constexpr uint32_t kHalberd=1100000,kHandAxe=700000,kScimitar=400000;
    const uint8_t right_group=mode==ParishCase::TwoHitR1?38:mode==ParishCase::TwoHitBackstab?30:
                              mode==ParishCase::LoadingRefused?28:23;
    const uint32_t weapon=mode==ParishCase::TwoHitR1?kHalberd:mode==ParishCase::TwoHitBackstab?kHandAxe:
                          mode==ParishCase::LoadingRefused?kScimitar:202000;
    if(mode==ParishCase::LoadingRefused) {
        // Only the pinned a23 pack is loaded; the a28 request is made after it and left pending.
        a.weapon_packs.pin(23);a.weapon_packs.want(0,0);
        require(a.weapon_packs.loadNow(player_data) && a.weapon_packs.ready(23),"pinned a23 pack");
        a.weapon_packs.want(right_group,0);
        require(!a.weapon_packs.ready(right_group) && !a.weapon_packs.loaded(right_group),"a28 still loading");
    } else {
        a.weapon_packs.want(right_group,0);
        require(a.weapon_packs.loadNow(player_data) && a.weapon_packs.ready(right_group),"class weapon pack");
    }
    // TwoHitR1 two-hands the right weapon (the ESD's switch, as HumanoidEquipment ends it).
    HumanoidEquipment hands;
    if(mode==ParishCase::TwoHitR1) {
        require(hands.configure(.2f,.3f,.4f,.5f) && hands.start(8,-1)==91 && hands.sample(91,.4f,true,.4f)==30 &&
                hands.sample(30,.5f,true,.5f)==0 && hands.mode()==HumanoidWeaponMode::RightTwoHand,"two-handing");
        a.player_hands=&hands;
    }
    a.weapon_packs_active=true;
    std::vector<Mat34> models(std::max(player_data.bone_count,target.data.bone_count));
    std::vector<Mat34> skins(player_data.bone_count);
    a.scratch_model=models.data();a.player_skin=skins.data();
    auto& actor=a.actors[0];a.actor_count=1;actor.model=1;actor.entity_id=actor.progression_key=key;
    const auto& in=target.data.instances[0];CharTransform t;t.position=vec3(in.pos);quatFromYaw(in.yaw,t.rotation);
    actor.ch=a.world.create(target.world_model,t);
    require(bool(actor.ch),"registered original actor");
    actor.poise.reset(profile->profile.poise);
    actor.health=actor.max_health=profile->profile.hp;
    actor.combat=a.combat.add({profile->radius,profile->height,1},t.position);
    const auto anim=a.world.animation(actor.ch);
    require(a.anim.play(anim,animationIndex(target.data,0)),"source idle");a.anim.evaluate();
    Vec3 stand=t.position-Vec3(std::sin(in.yaw),0,std::cos(in.yaw))*1.6f;
    if(!ordinary) {
        int index=-1;
        for(unsigned i=0;i<target.data.dummy_count;++i)if(target.data.dummies[i].ref_id==230)index=int(i);
        require(index>=0 && dummyWorldPosition(target.data,unsigned(index),{&a.anim,anim},transformMatrix(t),&stand),"boar anchor");
    }
    CharacterController player;player.setStart(stand,in.yaw-3.14159265f,&collision);
    a.player_combat=a.combat.add({player.settings().radius,player.settings().height,0},player.position());
    ProgressionState progression;progression.newGame();require(progression.initializeKnightEquipment(),"Knight equipment");
    progression.enterMap(1001);
    require(player.grounded(),"player on courtyard floor");
    // The Knight's Dexterity 11 is below the Scimitar's 13: raised so only the pack decides.
    CharacterStats stats=progression.stats();
    if(mode==ParishCase::LoadingRefused)stats.values[unsigned(Attribute::Dexterity)]=13;
    DeferredLog log;
    const float initial_hp=actor.health;
    if(ordinary) {
        require(startPlayerAttack(&a,&player,weapon,mode==ParishCase::TwoHitR1,player.yaw(),1401000,progression.stats()),"ordinary R1 admission");
        const auto clip=player.actionClipId();
        float drops[4]{};int drop_hit[4]{-1,-1,-1,-1};unsigned drop_count=0;int first_swing=a.attack.swing;
        float split_start=0,split_mid=0,split_end=0;
        if(mode==ParishCase::TwoHitR1) {
            // Admission bound both real rows: judge 300 on its events, judge 301 from its first start.
            const auto* row0=playerMotionRow(kHalberd,clip,0);const auto* row1=playerMotionRow(kHalberd,clip,1);
            require(clip==384300 && row0 && row1 && row0->judge==300 && row1->judge==301,"a38_4300 rows");
            const CharacterData& view=playerView(&a);const int anim=animationIndex(view,clip);float b1=0;
            require(anim>=0 && judgeAttackWindow(view,anim,301,&split_mid,&b1),"hit 1 window");
            split_start=a.attack.window0;split_end=a.attack.window1;
            require(a.attack.hits.judge==300 && a.attack.hits.second_judge==301 && a.attack.hits.second_start==split_mid &&
                    split_end==b1 && a.attack.second.supported && a.attack.second.attack==row1->attack,"two real hits bound");
        }
        // 2 s as before task 11 (the single-hit R1 log stays byte-identical); the Halberd R2 runs to its end.
        const float span=mode==ParishCase::TwoHitR1?4.f:2.f;
        for(unsigned frame=0;frame<unsigned(span/dt+.5f) && player.actionClipId()==clip;++frame) {
            player.update({},player.yaw(),dt,&collision);
            updatePlayerPose(&a,{clip,player.actionClipTime(),true},{});
            updatePlayerAttack(&a,player);
            const float before=actor.health;
            applyHits(&a,&player,progression,collision,frame,&log);
            if(actor.health<before && drop_count<4){drops[drop_count]=before-actor.health;drop_hit[drop_count++]=a.attack.hits.hit;}
        }
        if(mode==ParishCase::TwoHitR1) {
            require(a.attack.hits.hit==1 && a.attack.hits.first_swing==first_swing && first_swing>=0,"hit 1 began on a new swing");
            require(a.hits==2 && drop_count==2,"each hit applied once");
            require(drop_hit[0]==0 && drop_hit[1]==1,"hit 1 contact took hit 1's row");
            std::printf("HOST Parish %s two-hit Halberd 2H R2 384300 hits=%.6f/%.6f/%.6f HP %.6f -> %.6f drops %.6f (hit %d) %.6f (hit %d) contacts %u swings %d/%d SP=%.6f\n",
                        profile->model,split_start,split_mid,split_end,initial_hp,actor.health,drops[0],drop_hit[0],drops[1],drop_hit[1],
                        a.hits,a.attack.hits.first_swing,a.attack.swing,player.stamina());
            a.world.shutdown();a.anim.shutdown();a.weapon_packs.releaseAll();a.weapon_packs_active=false;
            freeCharacter(&player_data);freeCharacter(&target.data);query.shutdown();world.shutdown();freeCollision(&coll);
            return 0;
        }
        std::printf("R1 source=%u stand=(%.3f,%.3f,%.3f) player=(%.3f,%.3f,%.3f) yaw=%.3f target=(%.3f,%.3f,%.3f) hp=%.3f contacts=%u react=%.3f\n",
                     key,stand.x,stand.y,stand.z,player.position().x,player.position().y,player.position().z,player.yaw(),t.position.x,t.position.y,t.position.z,actor.health,a.hits,actor.react);
        require(actor.health<initial_hp && a.hits==1 && actor.react==0,"one source-resolved R1, no invented flinch");
        std::printf("HOST Parish %s ordinary R1 %u HP %.6f -> %.6f contacts %u poise %.6f\n",
                    profile->model,clip,initial_hp,actor.health,a.hits,actor.poise.current());
    } else {
        const auto offset=stand+Vec3(.18f,0,0);
        player.setStart(offset,in.yaw,&collision);
        require(!startPlayerBackstab(&a,player,weapon,1401000,stats,query,collision) && !a.critical.active(),
                "wrong facing rejected");
        player.setStart(offset,in.yaw-3.14159265f,&collision);
        a.combat.setPosition(a.player_combat,player.position());
        if(mode==ParishCase::LoadingRefused) {
            const CharacterData& view=playerView(&a);
            const auto* motion=backstabMotion(weapon);
            require(motion && motion->clip==233400 && animationIndex(view,233400)>=0 && !a.weapon_packs.ready(28),
                    "shared clip 233400 in the view through the a23 pin, a28 not ready");
            a.player_admission=nullptr;
            require(!startPlayerBackstab(&a,player,weapon,1401000,stats,query,collision) && !a.critical.active() &&
                    a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-loading") &&
                    a.player_admission==playerWeaponRefusal(&a,weapon),"backstab refused while a28 loads");
            a.player_admission=nullptr;
            require(!startPlayerRiposte(&a,player,weapon,1401000,stats,query,collision) && !a.critical.active() &&
                    a.player_admission && !std::strcmp(a.player_admission,"weapon-pack-loading"),"riposte refused while a28 loads");
            require(a.weapon_packs.loadNow(player_data) && a.weapon_packs.ready(28) && a.weapon_packs.ready(23) &&
                    !playerWeaponRefusal(&a,weapon),"a28 in the view next to the pinned a23");
            std::printf("HOST Parish boar Scimitar backstab refused=weapon-pack-loading while a28 loads (233400 via a23 pin)\n");
        }
        require(startPlayerBackstab(&a,player,weapon,1401000,stats,query,collision),"backstab admission");
        if(mode==ParishCase::LoadingRefused)
            require(a.critical.motion && a.critical.motion->weapon==kScimitar && a.critical.motion->clip==233400,"Scimitar a23_3400 row");
        require(a.critical.source && a.critical.source->id==13460 && a.critical.victim_anim==animationIndex(target.data,2500),"original pair");
        if(mode==ParishCase::TwoHitBackstab)
            require(a.critical.motion && a.critical.motion->weapon==kHandAxe && a.critical.motion->clip==333400 &&
                    a.critical.second && a.critical.second->hit==1 && a.critical.second->hit_start==2.4f &&
                    a.critical.second->hit_end==2.4666667f,"Hand Axe a33_3400 hit-1 row");
        else require(!a.critical.second,"Broadsword backstab is single-hit");
        float drops[4]{};float drop_time[4]{};unsigned drop_count=0;
        const unsigned align_frame=unsigned(.5f/dt+.5f);
        for(unsigned frame=0;frame<frames && a.critical.active();++frame) {
            player.update({},player.yaw(),dt,&collision);
            updatePlayerBackstab(&a,player,dt,query,collision,frame);
            if(frame==align_frame)require(std::fabs(player.position().x-stand.x)<.001f,"attacker aligns to lateral anchor");
            const float before=actor.health,time=a.critical.clock.time;
            applyHits(&a,&player,progression,collision,frame,&log);
            if(actor.health<before && drop_count<4){drops[drop_count]=before-actor.health;drop_time[drop_count++]=time;}
        }
        if(mode==ParishCase::TwoHitBackstab) {
            require(!a.critical.active() && !actor.critical_reserved && a.hits==2 && drop_count==2,"each paired hit applied once");
            require(drop_time[0]>=.8333f && drop_time[0]<1.f && drop_time[1]>=2.4f && drop_time[1]<2.4666667f+dt,"each hit at its own TAE304");
            require(drops[1]>drops[0] || actor.health<=0,"hit 1 took its own row (AtkParam_Pc 3000501)");
            std::printf("HOST Parish boar two-hit Hand Axe backstab HP %.6f -> %.6f drops %.6f at %.4f, %.6f at %.4f contacts %u\n",
                        initial_hp,actor.health,drops[0],drop_time[0],drops[1],drop_time[1],a.hits);
        } else
        require(!a.critical.active() && !actor.critical_reserved && actor.health<initial_hp && a.hits==1,"single damaging paired contact and release");
        std::printf("HOST Parish boar source throw 13460 anchor %.6f %.6f %.6f HP %.6f -> %.6f contacts %u\n",
                    stand.x,stand.y,stand.z,initial_hp,actor.health,a.hits);
    }
    a.world.shutdown();a.anim.shutdown();
    a.weapon_packs.releaseAll();a.weapon_packs_active=false;
    freeCharacter(&player_data);freeCharacter(&target.data);query.shutdown();world.shutdown();freeCollision(&coll);
    return 0;
}
