// Isolated production paired-action owner, with the original courtyard collision
// and two real DSA resources. Map admission is exercised by the joint candidate.
static int parishReceiving(const char* map_directory,const char* characters,uint32_t key,bool ordinary) {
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
    DeferredLog log;
    const float initial_hp=actor.health;
    if(ordinary) {
        require(startPlayerAttack(&a,&player,202000,false,player.yaw(),1401000,progression.stats()),"ordinary R1 admission");
        const auto clip=player.actionClipId();
        for(unsigned frame=0;frame<120 && player.actionClipId()==clip;++frame) {
            player.update({},player.yaw(),1.f/60,&collision);
            updatePlayerPose(&a,{clip,player.actionClipTime(),true},{});
            updatePlayerAttack(&a,player);
            applyHits(&a,&player,progression,collision,frame,&log);
        }
        std::printf("R1 source=%u stand=(%.3f,%.3f,%.3f) player=(%.3f,%.3f,%.3f) yaw=%.3f target=(%.3f,%.3f,%.3f) hp=%.3f contacts=%u react=%.3f\n",
                     key,stand.x,stand.y,stand.z,player.position().x,player.position().y,player.position().z,player.yaw(),t.position.x,t.position.y,t.position.z,actor.health,a.hits,actor.react);
        require(actor.health<initial_hp && a.hits==1 && actor.react==0,"one source-resolved R1, no invented flinch");
        std::printf("HOST Parish %s ordinary R1 %u HP %.6f -> %.6f contacts %u poise %.6f\n",
                    profile->model,clip,initial_hp,actor.health,a.hits,actor.poise.current());
    } else {
        const auto offset=stand+Vec3(.18f,0,0);
        player.setStart(offset,in.yaw,&collision);
        require(!startPlayerBackstab(&a,player,202000,1401000,progression.stats(),query,collision) && !a.critical.active(),
                "wrong facing rejected");
        player.setStart(offset,in.yaw-3.14159265f,&collision);
        a.combat.setPosition(a.player_combat,player.position());
        require(startPlayerBackstab(&a,player,202000,1401000,progression.stats(),query,collision),"backstab admission");
        require(a.critical.source && a.critical.source->id==13460 && a.critical.victim_anim==animationIndex(target.data,2500),"original pair");
        for(unsigned frame=0;frame<480 && a.critical.active();++frame) {
            player.update({},player.yaw(),1.f/60,&collision);
            updatePlayerBackstab(&a,player,1.f/60,query,collision,frame);
            if(frame==30)require(std::fabs(player.position().x-stand.x)<.001f,"attacker aligns to lateral anchor");
            applyHits(&a,&player,progression,collision,frame,&log);
        }
        require(!a.critical.active() && !actor.critical_reserved && actor.health<initial_hp && a.hits==1,"single damaging paired contact and release");
        std::printf("HOST Parish boar source throw 13460 anchor %.6f %.6f %.6f HP %.6f -> %.6f contacts %u\n",
                    stand.x,stand.y,stand.z,initial_hp,actor.health,a.hits);
    }
    a.world.shutdown();a.anim.shutdown();
    freeCharacter(&player_data);freeCharacter(&target.data);query.shutdown();world.shutdown();freeCollision(&coll);
    return 0;
}
