// Real Lua -> GOAL -> animation -> TAE -> CombatWorld fixture shared by map regressions.
struct FlatWorld {
 float vertices[12]={-20,0,-20,-20,0,20,20,0,20,20,0,-20};
 dsf::CollTriangle triangles[2]={{{0,1,2},0,0,1},{{0,2,3},0,0,1}};
 uint32_t indices[2]={0,1},offsets[2]={0,2};dsf::CollisionInfo info{};CollisionData data{};
 CollisionWorld world;CollisionQuery query;
 FlatWorld(){info.grid_origin[0]=info.grid_origin[1]=-25;info.grid_cell=50;info.grid_nx=info.grid_nz=1;
  data.info=&info;data.vertices=vertices;data.vertex_count=4;data.triangles=triangles;data.triangle_count=2;
  data.grid_indices=indices;data.grid_index_count=2;data.grid_offsets=offsets;CHECK(world.init(&data));CHECK(query.init(&world));}
 ~FlatWorld(){query.shutdown();world.shutdown();}
};
static void sourceActor(const char* root,const burg_encounter::Npc& n,const char* map="m10_01_00_00",bool at_source=false){
 const std::string base=std::string(root)+"/maps/"+map+"/";CharacterData c;
 CHECK(loadCharacter((base+"chars/"+n.model+"/"+n.model+".dsa").c_str(),&c)==LoadError::None);if(!c.data)return;
 bool placement=false;for(unsigned i=0;i<c.instance_count;++i)if(!std::strcmp(c.instances[i].name,n.part)){
  placement=true;CHECK(burgInstanceMatches(n,n.model,c.instances[i].entity_id,c.instances[i].reserved));
 }
 CHECK(placement);CHECK(c.attack_count>0&&c.dummy_count>0);
 for(unsigned k=0;k<n.count;++k){const int clip=clipIndex(c,n.clips[k]);CHECK(clip>=0);unsigned windows=0;
  if(clip>=0)for(unsigned e=0;e<c.anims[clip].event_count;++e) {
   const auto& event=c.events[c.anims[clip].first_event+e];if(event.type!=1)continue;++windows;
   CHECK(event.param_size>=12);uint32_t judge=0;std::memcpy(&judge,event.params+8,sizeof(judge));
   const auto* mapped=findAttack(c,judge);CHECK(mapped&&mapped->ref_type==dsf::kAttackRefAtkParam&&mapped->hit_count>0);
   if(mapped){CHECK(sourceNpcAttack(mapped->ref_id,n.key));for(unsigned h=0;h<mapped->hit_count;++h){CHECK(mapped->hits[h].dummy_a>=0&&uint32_t(mapped->hits[h].dummy_a)<c.dummy_count);CHECK(mapped->hits[h].radius>0);}}
  }
  NpcProjectileEvent projectile;
  if(npcProjectileWindow(c,clip,&projectile)) {
   if(n.profile.goal==255002 || n.profile.goal==255006) {
    CHECK(projectile.judge==400 && projectile.bullet==25500 && projectile.attack==25500);
    // Original TAE2: loaded shots 23000/23002, reload shots 23001/23003.
    const float release=(n.clips[k]&1)?2.6f:1.2333333f;
    CHECK(std::fabs(projectile.time-release)<.00001f && c.dummies[projectile.dummy].ref_id==20);
   } else {
    CHECK(n.model[2]=='5' && projectile.judge==180 && projectile.bullet==25400 && projectile.attack==25400);
    CHECK(std::fabs(projectile.time-1.4666667f)<.00001f && c.dummies[projectile.dummy].ref_id==1);
   }
   ++windows;
  }
  CHECK(windows>0 || parishNoncontactAttack(n.key,c,clip));
 }
 OriginalAi vm;CHECK(vm.load((std::string(root)+"/ai/original.dai").c_str()));CHECK(vm.loadData((std::string(root)+"/ai/original.aip").c_str(),map));
 const auto* binding=vm.data()?vm.data()->bindingByPart(n.part):nullptr;CHECK(binding&&binding->entity==uint32_t(n.entity)&&binding->npc==n.profile.npc);
 if(binding)std::printf("Burg equipment part=%s chara_right=%d chara_left=%d category=%d/%d offset=%u\n",n.part,binding->weapon_right,binding->weapon_left,binding->category_right,binding->category_left,binding->animation_offset);
 OriginalHollow source;HollowAiSettings settings;settings.seed=n.key;settings.melee=HollowMeleePolicy::Sword;settings.detection_range=n.profile.eye;settings.field_of_view_degrees=n.profile.fov;
 settings.animation_offset=n.profile.offset;settings.ranged=n.profile.goal==255002 || n.profile.goal==255006;
 if(settings.ranged){settings.melee=HollowMeleePolicy::Legacy;settings.attack_range=settings.approach_range=n.profile.eye;}
 CHECK(source.attach(vm,uint32_t(n.entity),n.profile.goal,n.profile.think,settings.attack_range,n.profile.admirer,map,n.part));source.configure(settings);
 HollowAiController ai;CHECK(ai.init(settings));HollowAiInput in;in.dt=1.f/60;in.feet=in.home={0,0,n.profile.goal==254002?-4.4f:-1.3f};in.yaw=0;in.player_radius=.32f;in.line_of_sight=true;in.damage_events_valid=true;
 // Ranged contact exercises the source farDist, not a synthetic melee-range
 // observation. The separate close-range source audit retains unsupported
 // GOAL2100(3011,TARGET_SELF) evidence for the tower255002 family.
 if(settings.ranged){const auto* think=vm.data()->think(n.profile.think);CHECK(think);if(think)in.feet=in.home={0,0,-think->distance[2]};}
 if(at_source && binding) {
  in.feet=in.home={binding->position[0],binding->position[1],binding->position[2]};
  in.yaw=binding->yaw;
  in.player=in.feet+Vec3(std::sin(in.yaw),0,std::cos(in.yaw))*1.8f;
 }
 // This contact fixture has an explicit flat synthetic floor, without NVM Edge
 // or LargeSpace attributes. Arena navigation is checked separately on real NVM.
 in.nav_valid[0]=in.nav_valid[1]=true;in.nav_flags[0]=in.nav_flags[1]=0;
 NpcAttackSettings config;config.attack_count=n.count;for(unsigned k=0;k<n.count;++k)config.attack_seconds[k]=c.anims[clipIndex(c,n.clips[k])].duration;
 NpcAttackGroup group;CHECK(group.init(1,config));AnimationSystem animation;CHECK(animation.init());const int model=animation.registerModel(&c);CHECK(model>=0);CHECK(trackVolumeBones(animation,model,c));auto handle=animation.create(model);CHECK(animation.valid(handle));
 CombatWorld cw;CHECK(cw.init());const int attacker=cw.add({n.radius,n.height,1},in.feet),victim=cw.add({.32f,1.7f,0},in.player);CHECK(attacker>=0&&victim>=0);
 ProgressionState inventory;inventory.newGame();inventory.initializeKnightEquipment();CharacterController player;auto defense=player.combatSettings();applyKnightArmor(inventory,&defense);player.setCombatSettings(defense);
 FlatWorld floor;ProjectilePool projectiles;bool emitted=false;
 TaeAttackDriver driver;int clip=-1;float now=0;unsigned admitted=0,started=0,contacts=0;float hp_damage=0;
 for(unsigned tick=0;tick<1800 && !contacts;++tick){
  in.attack_active=group.phase(0)==NpcAttackPhase::Attacking;in.recovering=group.phase(0)==NpcAttackPhase::Cooldown;
  in.animation=clip>=0?c.anims[clip].id:0;in.attack_finished=in.attack_active&&clip>=0&&now+in.dt>=c.anims[clip].duration;
  in.source_combo=clip>=0&&sourceActionFlag(c,unsigned(clip),now,23);source.advance(in.dt);
  const auto prior=ai.state();auto out=ai.update(in);CHECK(source.error()==nullptr);
  if(prior==HollowAiState::Alert && out.state!=HollowAiState::Alert)CHECK(source.decisions()>0);
  NpcState state;state.feet=in.feet;state.yaw=in.yaw;state.busy=!out.may_attack&&!in.attack_active;state.source_recovery=true;
  state.source_attack_facing=out.source_attack_facing;state.attack_turn_remaining=out.attack_turn_remaining;state.attack_turn_tolerance=out.attack_turn_tolerance;state.combo_continue=out.combo_continue;state.source_combo_window=out.source_combo_window;
  // Convert compact slots to their source logical IDs, including the gap at 3008.
  for(unsigned k=0;k<n.count;++k)if(n.clips[k]==out.attack_clip)state.requested_attack=int(k);
  if(out.preferred_range>0)group.setAttackRange(0,out.preferred_range,out.preferred_range+1,1);
  NpcCommand command;group.update(&state,in.player,true,in.dt,&command);in.yaw=command.yaw;
  if(command.start>=0){++admitted;clip=clipIndex(c,n.clips[command.start]);now=0;emitted=false;CHECK(clip>=0);if(clip>=0){CHECK(animation.play(handle,clip));++started;driver.endAll(cw);}}
  if(clip>=0){float previous=now;now=std::fmin(now+in.dt,c.anims[clip].duration);animation.seek(handle,now);animation.evaluate();
   Mat34 world{};world.m[1][1]=1;const float cosine=std::cos(in.yaw),sine=std::sin(in.yaw);world.m[0][0]=cosine;world.m[0][2]=sine;world.m[2][0]=-sine;world.m[2][2]=cosine;world.m[0][3]=in.feet.x;world.m[1][3]=in.feet.y;world.m[2][3]=in.feet.z;PoseSource pose{&animation,handle,nullptr};
   driver.update(cw,attacker,c,clip,previous,now,pose,world);
   NpcProjectileEvent release;
   if(!emitted && npcProjectileWindow(c,clip,&release) && now>=release.time) {
    emitted=true;Vec3 origin;CHECK(dummyWorldPosition(c,release.dummy,pose,world,&origin));
    CHECK(projectiles.spawn(cw,attacker,origin,npcProjectileAim(Vec3(0,.9f,0)-origin,release.bullet,{}),npcProjectileSpec(release.bullet)));
   }
   projectiles.update(cw,floor.query,in.dt);
   HitEvent hit[32];const auto count=projectiles.filterHits(hit,cw.takeHits(hit,32));
   for(unsigned h=0;h<count;++h)if(hit[h].target==victim){const auto* attack=driver.attackOfSwing(hit[h].swing);const auto* shot=projectiles.shotForSwing(hit[h].swing);const uint32_t id=shot?shot->spec.source_attack:attack?attack->ref_id:0;CHECK(id&&sourceNpcAttack(id,n.key));if(id){auto info=sourceNpcHit(id,shot?shot->position:in.feet,kNpcPhysicalScale,&player.combatSettings(),n.key);CHECK(info.damage>0);const float hp=player.health();player.hit(info);CHECK(player.health()<hp);hp_damage+=hp-player.health();++contacts;}}
  }
  if(out.move&&!in.attack_active){Vec3 d=out.destination-in.feet;d.y=0;const float len=length(d);if(len>.001f)in.feet+=d*(std::fmin(len,1.5f*in.dt)/len);cw.setPosition(attacker,in.feet);}
  // The runtime turns an enemy to its target while it walks round it and keeps the two bodies apart.
  if(out.face_target&&!in.attack_active)in.yaw=std::atan2(in.player.x-in.feet.x,in.player.z-in.feet.z);
  {Vec3 apart=in.feet-in.player;apart.y=0;const float gap=length(apart),least=n.radius+.32f;if(gap<least&&gap>.001f){in.feet=in.player+apart*(least/gap);cw.setPosition(attacker,in.feet);}}
 }
 std::printf("Burg source chain part=%s source_entity=%d key=%u decisions=%u admitted=%u animation=%u windows=%u contacts=%u HP_damage=%.6f unsupported=%u\n",n.part,n.entity,n.key,source.decisions(),admitted,started,driver.stats().windows_opened,contacts,hp_damage,source.unsupported());
 if(source.error())std::fprintf(stderr,"Source actor %s error: %s\n",n.part,source.error());
 CHECK(source.decisions()>0);
 if(n.profile.goal==250004) {
  CHECK(!admitted && !started && !contacts && !hp_damage);
  CHECK(!driver.stats().windows_opened && !projectiles.spawned());
  CHECK(n.profile.idle_clip && clipIndex(c,n.profile.idle_clip)>=0);
 } else {
  CHECK(admitted>0 && started==admitted);
  CHECK(driver.stats().windows_opened>0 || projectiles.spawned()>0);
  CHECK(contacts>0 && hp_damage>0);
 }CHECK(driver.stats().unknown_judges==0);
 std::printf("Burg projectile chain part=%s releases=%u detonations=%u occluded=%u\n",n.part,projectiles.spawned(),projectiles.detonations(),projectiles.occludedBlastContacts());
 if(source.unsupported())std::printf("Burg source dependency part=%s unresolved_GOAL=%u action_token=%.6f\n",n.part,source.unsupportedGoal(),source.unsupportedToken());
 if(n.profile.goal==254002)CHECK(projectiles.spawned()>0 && projectiles.detonations()>0);
 if(settings.ranged)CHECK(projectiles.spawned()>0 && contacts>0);
 projectiles.reset(cw);driver.endAll(cw);cw.setEnabled(attacker,false);CHECK(!cw.enabled(attacker));animation.shutdown();freeCharacter(&c);
}
