#include "gameplay/progression/save_location.h"
#include "gameplay/progression/save_queue.h"
#include "gameplay/progression/save_worker_3ds.h"
#include "gameplay/combat/projectiles.h"
#include "gameplay/progression/player_source_tables.h"
#include <filesystem>
#include <thread>

static void save_resources() {
    char tmp[]="/tmp/ds-m4-save-XXXXXX";CHECK(mkdtemp(tmp));
    const std::string base=tmp, root=base+"/luna/assets/version-a";
    std::filesystem::create_directories(root);
    char path[256];CHECK(asylumSavePath(root.c_str(),"",path,sizeof(path)));
    CHECK(std::string(path)==base+"/luna/saves/asylum_progress.bin");
    AsylumSaveData data,loaded;
    CHECK(prepareAsylumSave(root.c_str(),path,&loaded)==SaveMigration::NewGame);
    ProgressionState p;p.newGame();p.addSouls(150);data.progression=p.snapshot();
    const std::string legacy=root+"/asylum_progress.bin";
    CHECK(AsylumSaveCodec::saveFile(legacy.c_str(),data));
    CHECK(prepareAsylumSave(root.c_str(),path,&loaded)==SaveMigration::Migrated);
    CHECK(loaded.progression.souls==150 && std::filesystem::exists(legacy));
    CHECK(std::filesystem::exists(std::string(path)+".migration-backup"));
    CHECK(prepareAsylumSave(root.c_str(),path,&loaded)==SaveMigration::Existing);
    p.addSouls(50);data.progression=p.snapshot();CHECK(AsylumSaveCodec::saveFile(path,data));
    FILE* f=fopen(path,"wb");CHECK(f);if(f){fputs("truncated",f);fclose(f);}
    CHECK(prepareAsylumSave(root.c_str(),path,&loaded)==SaveMigration::Recovered);
    CHECK(loaded.progression.souls==150);
    CHECK(std::filesystem::exists(std::string(path)+".corrupt-0"));
    CHECK(AsylumSaveCodec::saveFile(path,data));
    CHECK(AsylumSaveCodec::loadFile(path,&loaded) && loaded.progression.souls==200);
    const auto root2=base+"/luna/assets/version-b";
    std::filesystem::create_directories(root2);
    CHECK(AsylumSaveCodec::saveFile((root2+"/asylum_progress.bin").c_str(),data));
    const auto dest=base+"/luna/other/asylum_progress.bin";
    CHECK(prepareAsylumSave(root.c_str(),dest.c_str(),&loaded)==SaveMigration::Ambiguous);
    CHECK(!std::filesystem::exists(dest));
    // Explicit test namespaces do not import unrelated legacy test runs.
    CHECK(prepareAsylumSave(root.c_str(),dest.c_str(),&loaded,false)==SaveMigration::NewGame);
    // Full queue never blocks the frame-loop producer and revisions acknowledge actual writes.
    ProgressionSaveQueue q;CHECK(q.init(dest.c_str()));
    CHECK(q.submit(data,1));CHECK(q.submit(data,2));CHECK(!q.submit(data,3));
    CHECK(q.writtenRevision()==0);CHECK(q.serviceOne() && q.writtenRevision()==1);
    CHECK(q.submit(data,3));CHECK(q.serviceOne());CHECK(q.serviceOne());CHECK(!q.serviceOne());
    CHECK(q.writtenRevision()==3 && !q.pending());
    // Concurrent producer/consumer exercise with separate immutable snapshots per job.
    std::atomic<bool> done{false};
    std::thread consumer([&]{while(!done.load()||q.pending()){if(!q.serviceOne())std::this_thread::yield();}});
    for(uint32_t i=4;i<40;++i){data.progression.souls=i;while(!q.submit(data,i))std::this_thread::yield();}
    done.store(true);consumer.join();CHECK(q.writtenRevision()==39 && q.failures()==0);
    CHECK(AsylumSaveCodec::loadFile(dest.c_str(),&loaded) && loaded.progression.souls==39);
    ProgressionSaveQueue bad;CHECK(bad.init((base+"/missing/save").c_str()));CHECK(bad.submit(data,100));
    CHECK(bad.serviceOne() && bad.failures()==1 && bad.writtenRevision()==0);
    // Run the console save-worker code with the existing libctru host stand-in.
    {
        ProgressionSaveWorker worker;
        fake3ds::fail_thread_create.store(true);
        CHECK(!worker.start(dest.c_str()));
        fake3ds::fail_thread_create.store(false);
        CHECK(worker.start(dest.c_str()));
        for(uint32_t i=40;i<60;++i) {
            data.progression.souls=i;
            while(!worker.submit(data,i))std::this_thread::yield();
        }
        CHECK(worker.stop());CHECK(worker.writtenRevision()==59 && worker.failures()==0);
        CHECK(!worker.submit(data,60));
        CHECK(AsylumSaveCodec::loadFile(dest.c_str(),&loaded) && loaded.progression.souls==59);
    }
    {
        ProgressionSaveWorker worker;CHECK(worker.start((base+"/absent/save").c_str()));
        CHECK(worker.submit(data,100));CHECK(worker.stop());
        CHECK(worker.failures()==1 && worker.writtenRevision()==0);
    }
    std::filesystem::remove_all(base);
}

static void player_resources() {
    save_resources();
    TestWorld w; w.floor(); w.bind();
    ProgressionState state; state.newGame();
    CHECK(state.enemySoulReward(1810101) == 20);
    CHECK(state.enemySoulReward(1810201) == 100);
    CHECK(state.enemySoulReward(123) == 0);
    CHECK(state.defeatEnemy(1810101)==20 && state.defeatEnemy(1810101)==0);
    auto defeated=state.snapshot();ProgressionState reloaded;CHECK(reloaded.restore(defeated));
    CHECK(reloaded.enemyDefeated(1810101) && reloaded.defeatEnemy(1810101)==0);
    reloaded.resetEnemyDefeats();CHECK(!reloaded.enemyDefeated(1810101));
    CHECK(reloaded.defeatEnemy(1810101)==20);
    AsylumSaveData enemy_save;enemy_save.progression=reloaded.snapshot();
    uint8_t enemy_bytes[AsylumSaveCodec::kMaxEncodedBytes];
    const auto enemy_size=AsylumSaveCodec::encode(enemy_save,enemy_bytes,sizeof(enemy_bytes));
    CHECK(enemy_size>0 && AsylumSaveCodec::decode(enemy_bytes,enemy_size,&enemy_save));
    CHECK(reloaded.restore(enemy_save.progression) && reloaded.defeatEnemy(1810101)==0);
    defeated.defeated_count=2;defeated.defeated[1]=defeated.defeated[0];CHECK(!reloaded.restore(defeated));
    state.newGame();
    // Event 11810001, rather than repeated boss callbacks or reload, awards the area souls.
    ProgressionState victory;AsylumEventCoordinator events;events.onMapLoad(victory,true);
    AsylumFrame defeated_boss;defeated_boss.boss_dead=true;
    events.update(defeated_boss,victory);CHECK(victory.souls()==2000 && victory.flag(11810001));
    events.update(defeated_boss,victory);CHECK(victory.souls()==2000);
    events.onMapLoad(victory,true);events.update(defeated_boss,victory);CHECK(victory.souls()==2000);
    CHECK(state.addSouls(80) == 80);
    CHECK(state.loseSouls(Vec3(0,0,0)));
    CHECK(state.souls() == 0 && state.recovery().souls == 80);
    CharacterController player; player.setStart(Vec3(0,0,0),0,w.col());
    CHECK(canRecoverSouls(state, player, *w.col()));
    CHECK(state.recoverSouls() == 80 && state.recoverSouls() == 0);
    CHECK(state.souls() == 80);
    CHECK(state.loseSouls(Vec3(0,0,0)));
    CHECK(state.addSouls(20) == 20);
    CHECK(state.loseSouls(Vec3(1,0,0)));
    CHECK(state.recovery().souls == 20);
    CHECK(state.recoverSouls() == 20);
    CHECK(!state.loseSouls(Vec3(NAN,0,0)) && state.souls() == 20);
    state.addSouls(UINT32_MAX); CHECK(state.souls() == ProgressionState::kMaxSouls);
    CHECK(state.addSouls(1) == 0);
    state.loseSouls(Vec3(0,0,0));
    state.loseSouls(Vec3(0,0,0));
    CHECK(state.recovery().souls == 0);
    state.addSouls(100);state.loseSouls(Vec3(0,0,2));
    CHECK(!canRecoverSouls(state, player, *w.col()));
    state.loseSouls(Vec3(0,10,0));CHECK(!canRecoverSouls(state, player, *w.col()));
    CHECK(!canInteractAt(player,*w.col(),Vec3(NAN,0,0)));
    // Within interaction radius, but separated by a solid wall. Exercise both collision adapters.
    {
        TestWorld separated;separated.floor();separated.wall(0.55f);separated.bind();
        const WorldCollision* worlds[]={&separated.collision,&separated.engine_collision};
        for(const WorldCollision* world:worlds) {
            CharacterController blocked;blocked.setStart({},0,world);
            ProgressionState stain;stain.addSouls(50);stain.loseSouls(Vec3(0,0,1.1f));
            CHECK(!canRecoverSouls(stain,blocked,*world));
            stain.loseSouls(Vec3(0,0,0.4f)); // second death with zero souls removes the old marker
            CHECK(!canRecoverSouls(stain,blocked,*world));
            stain.addSouls(50);stain.loseSouls(Vec3(0,0,0.4f));
            CHECK(canRecoverSouls(stain,blocked,*world));
        }
    }

    CharacterController::ActionClip clips[3];
    for(int i=0;i<3;++i) { clips[i].clip_id=7585+i;clips[i].duration=1; }
    EstusUse use; CHECK(use.configure(clips,0.26666667f));
    CHECK(state.add(201,5));
    CHECK(!use.begin(player,state)); // chosen full-HP policy: no wasted flask
    CHECK(player.damage(70));
    for(int i=0;i<120;++i)player.update({},0,1.0f/60,w.col());
    CHECK(use.begin(player,state));CHECK(!use.begin(player,state));
    CHECK(state.quantity(201)==5 && player.health()==30);
    float restored=0;
    for(int i=0;i<210;++i) {
        player.update({},0,1.0f/60,w.col());restored+=use.update(1.0f/60,player,state);
    }
    CHECK(!use.active() && restored==40 && state.quantity(201)==4 && player.health()==70);
    // Enemy interruption before the source consumption point must neither heal nor consume.
    CHECK(use.begin(player,state));
    player.update({},0,0.1f,w.col());use.update(0.1f,player,state);
    CHECK(player.damage(1));use.update(0.01f,player,state);
    CHECK(!use.active() && state.quantity(201)==4 && player.health()==69);
    for(int i=0;i<120;++i)player.update({},0,1.0f/60,w.col());
    CHECK(use.begin(player,state));
    for(int i=0;i<80;++i) {player.update({},0,1.0f/60,w.col());use.update(1.0f/60,player,state);}
    CHECK(state.quantity(201)==3 && player.health()==100);
    CHECK(player.damage(999));use.update(0.01f,player,state);
    CHECK(!use.active() && !use.begin(player,state));
    CHECK(state.quantity(201)==3);CHECK(state.refillEstus() && state.quantity(201)==5);
    CHECK(state.consume(201,5));player.setStart({},0,w.col());player.damage(20);
    for(int i=0;i<120;++i)player.update({},0,1.0f/60,w.col());
    CHECK(!use.begin(player,state));
    CHECK(state.refillEstus());
    // Soul recovery and charges survive checksum-protected serialization.
    state.addSouls(123);state.loseSouls(Vec3(1,0,2));state.addSouls(9);state.consume(201);
    AsylumSaveData save;save.progression=state.snapshot();
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
    const auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(size>0);
    AsylumSaveData loaded;CHECK(AsylumSaveCodec::decode(bytes,size,&loaded));
    ProgressionState restored_state;CHECK(restored_state.restore(loaded.progression));
    CHECK(restored_state.souls()==9 && restored_state.recovery().souls==123 && restored_state.quantity(201)==4);
    CHECK(restored_state.recoverSouls()==123 && restored_state.recoverSouls()==0 && restored_state.souls()==132);
    // No regeneration during a long attack; regular regeneration resumes once it ends.
    player.setStart({},0,w.col());CharacterController::ActionClip attack;attack.clip_id=233000;
    attack.duration=2;attack.stamina_cost=20;CHECK(player.startAction(attack,{},0));
    for(int i=0;i<90;++i)player.update({},0,1.0f/60,w.col());
    CHECK(player.stamina()==80);
    for(int i=0;i<90;++i)player.update({},0,1.0f/60,w.col());
    CHECK(player.stamina()>80);
    ProgressionState knight;CHECK(knight.initializeKnightEquipment());
    CHECK(knight.weapon()==202000 && knight.shield()==1452000);
    CHECK(knight.quantity(ItemKind::Weapon,202000)==1);
    CHECK(knight.initializeKnightEquipment() && knight.quantity(ItemKind::Weapon,202000)==1);
    CHECK(!knight.equipHand(false,1452000) && !knight.equipHand(true,202000));
    CHECK(!knight.equipHand(false,852000));
    CHECK(knight.equipHand(true,0) && knight.shield()==0);
    save.progression=knight.snapshot();
    const auto equip_size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));
    CHECK(AsylumSaveCodec::decode(bytes,equip_size,&loaded));CHECK(knight.restore(loaded.progression));
    CHECK(knight.initializeKnightEquipment() && knight.shield()==0); // no forced re-equip after reload
    CHECK(knight.equipHand(true,1452000));
    // A source soul item uses a real action clock: consumption at 1.9s, never at the input press.
    {
        CharacterController p;p.setStart({},0,w.col());
        ProgressionState inv;inv.newGame();inv.initializeKnightEquipment();
        inv.add(201,5);inv.add(400,2);
        CHECK(inv.selectConsumable(400));
        SoulItemUse soul;CharacterController::ActionClip clip;
        clip.clip_id=7501;clip.duration=4.1333333f;
        CHECK(soul.configure(clip,1.9f));
        CHECK(soul.begin(p,inv,400) && !soul.begin(p,inv,400)); // full HP is allowed
        CHECK(inv.quantity(400)==2 && inv.souls()==0);
        auto step=[&](int count){for(int i=0;i<count;++i){p.update({},0,1.0f/60,w.col());soul.update(1.0f/60,p,inv);}};
        step(100);CHECK(inv.quantity(400)==2 && inv.souls()==0);
        CHECK(p.damage(10));step(1);CHECK(!soul.active() && inv.quantity(400)==2);
        step(120);CHECK(soul.begin(p,inv,400));
        // Quick-item changes during casting cannot consume or credit another item.
        CHECK(inv.selectConsumable(201));step(115);
        CHECK(inv.quantity(400)==1 && inv.souls()==200 && inv.quantity(201)==5);
        step(150);CHECK(!soul.active() && inv.souls()==200);
        CHECK(inv.selectConsumable(400) && soul.begin(p,inv,400));
        CHECK(p.damage(999));step(1);CHECK(!soul.active() && inv.quantity(400)==1 && inv.souls()==200);
        p.setStart({},0,w.col());CHECK(soul.begin(p,inv,400));step(115);
        CHECK(inv.quantity(400)==0 && inv.souls()==400);
        CHECK(p.damage(999));step(1);CHECK(inv.quantity(400)==0 && inv.souls()==400);
        AsylumSaveData soul_save,soul_loaded;soul_save.progression=inv.snapshot();
        uint8_t soul_bytes[AsylumSaveCodec::kMaxEncodedBytes];
        const auto n=AsylumSaveCodec::encode(soul_save,soul_bytes,sizeof(soul_bytes));
        CHECK(n && AsylumSaveCodec::decode(soul_bytes,n,&soul_loaded));
        ProgressionState restored;CHECK(restored.restore(soul_loaded.progression));
        CHECK(restored.consumable()==400 && restored.souls()==400 && restored.quantity(400)==0);
        p.setStart({},0,w.col());CHECK(!soul.begin(p,restored,400));
        inv.add(400,1);inv.addSouls(ProgressionState::kMaxSouls);
        const auto revision=inv.revision();CHECK(inv.consumeSoulItem(400)==0 && inv.revision()==revision);
        CHECK(inv.quantity(400)==1 && !soul.begin(p,inv,400));
        CHECK(!soul.configure(clip,NAN));CHECK(!soul.begin(p,inv,400));
    }
    // The real MSB pickup is awardable once, independently of the later item use.
    {
        const auto& treasure=player_source::kMapTreasures[0];
        CHECK(!std::strcmp(treasure.part,"o0500_0007") && treasure.entity==-1 &&
              treasure.lot==1810070 && treasure.flag==51810070 && treasure.goods==400 && treasure.count==1);
        CHECK(length(Vec3(treasure.x,treasure.y,treasure.z)-Vec3(12.75f,199.23f,58.95f))<0.001f);
        ProgressionState pickup;AsylumEventCoordinator coordinator;coordinator.onMapLoad(pickup,true);
        CHECK(pickup.awardLot(treasure.lot)==ProgressionState::LotResult::Awarded);
        CHECK(pickup.quantity(400)==1 && pickup.flag(treasure.flag));
        CHECK(pickup.awardLot(treasure.lot)==ProgressionState::LotResult::AlreadyAwarded);
        CHECK(pickup.consumeSoulItem(400)==200 && pickup.quantity(400)==0);
        AsylumSaveData saved,loaded_pickup;saved.progression=pickup.snapshot();
        uint8_t buffer[AsylumSaveCodec::kMaxEncodedBytes];
        const auto bytes=AsylumSaveCodec::encode(saved,buffer,sizeof(buffer));
        CHECK(bytes && AsylumSaveCodec::decode(buffer,bytes,&loaded_pickup));
        CHECK(pickup.restore(loaded_pickup.progression));
        coordinator.onMapLoad(pickup,false);coordinator.onRest();
        CHECK(pickup.awardLot(treasure.lot)==ProgressionState::LotResult::AlreadyAwarded &&
              pickup.quantity(400)==0 && pickup.souls()==200);
    }
    // The Peculiar Doll (row 1) needs the second-visit flag and is awarded once.
    {
        const auto& doll=player_source::kMapTreasures[1];
        CHECK(doll.lot==1810080 && doll.goods==384 && doll.after!=0);
        ProgressionState d;CHECK(d.quantity(384)==0);
        CHECK(d.awardLot(doll.lot)==ProgressionState::LotResult::Awarded);
        CHECK(d.quantity(384)==1);
        CHECK(d.awardLot(doll.lot)==ProgressionState::LotResult::AlreadyAwarded && d.quantity(384)==1);
    }
    // Reconstruct the previous envelope (v1/PGR3) exactly, with its own checksum.
    // v1 contains only header12 + checkpoint21 + PGR3 header12 + inventory/flags.
    // Subtracting a fixed latest-envelope tail stopped being valid when loot,
    // Humanity, kindling and ammo were appended. Construct the actual v1 extent.
    const uint32_t old_size=12+21+12+8u*save.progression.goods_count+4u*save.progression.flags_count;
    CHECK(old_size<equip_size);bytes[4]=1;bytes[5]=0;bytes[37]=3;bytes[38]=0;
    bytes[6]=uint8_t(old_size-12);bytes[7]=uint8_t((old_size-12)>>8);
    uint32_t crc=0xffffffffu;
    for(uint32_t i=12;i<old_size;++i){crc^=bytes[i];for(unsigned k=0;k<8;++k)crc=(crc>>1)^(0xEDB88320u&(0u-(crc&1u)));}
    crc=~crc;for(unsigned i=0;i<4;++i)bytes[8+i]=uint8_t(crc>>(8*i));
    CHECK(AsylumSaveCodec::decode(bytes,old_size,&loaded));
    CHECK(loaded.progression.souls==0 && !loaded.progression.knight_initialized);
    CHECK(knight.restore(loaded.progression) && knight.initializeKnightEquipment());
    CHECK(knight.quantity(ItemKind::Weapon,202000)==1 && knight.shield()==1452000);

    TestWorld arrows;arrows.floor();arrows.wall(-3);arrows.bind();
    CombatWorld combat;CHECK(combat.init());
    const int shooter=combat.add({0.35f,1.7f,1},{0,0,0});
    const int target=combat.add({0.35f,1.7f,0},{0,0,-2});
    ProjectileSpec arrow{10,2,50,0.5f,40,-2,9,30,0.02f,9,25000};
    ProjectilePool pool;CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},arrow));
    HitEvent hit[8];unsigned hits=0;
    for(int i=0;i<60;++i){pool.update(combat,arrows.query,1.0f/60);hits+=combat.takeHits(hit,8);}
    CHECK(hits==1 && pool.activeCount()==0 && pool.bodyHits()==1);
    CHECK(pool.shotForSwing(hit[0].swing) && pool.shotForSwing(hit[0].swing)->spec.source_bullet==25000);
    combat.setPosition(target,{0,0,-5});
    CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},arrow));
    for(int i=0;i<60;++i)pool.update(combat,arrows.query,1.0f/60);
    CHECK(combat.takeHits(hit,8)==0 && pool.worldHits()==1); // cannot hit through wall
    CHECK(!pool.spawn(combat,shooter,{NAN,1,0},{0,0,-1},arrow));
    CHECK(!pool.spawn(combat,shooter,{0,1,0},{0,0,0},arrow));
    arrow.lifetime=0.05f;CHECK(pool.spawn(combat,shooter,{0,1,0},{1,0,0},arrow));
    pool.update(combat,arrows.query,0.1f);CHECK(pool.activeCount()==0);
    arrow.lifetime=30;
    CHECK(pool.spawn(combat,shooter,{0,1,0},{1,0,0},arrow));
    CHECK(pool.spawn(combat,shooter,{0,1,0},{1,0,0},arrow));
    CHECK(pool.spawn(combat,shooter,{0,1,0},{1,0,0},arrow));
    CHECK(pool.spawn(combat,shooter,{0,1,0},{1,0,0},arrow) && pool.activeCount()==4); // as many as the pool holds
    pool.reset(combat);CHECK(pool.activeCount()==0);
    combat.setEnabled(shooter,false);CHECK(!pool.spawn(combat,shooter,{0,1,0},{1,0,0},arrow));
    NpcAttackSettings group_settings;group_settings.attack_count=1;group_settings.attack_seconds[0]=1;
    NpcAttackGroup group;CHECK(group.init(4,group_settings));
    NpcState npcs[4];NpcCommand commands[4];
    for(int i=0;i<4;++i){npcs[i].feet={0,0,-8};CHECK(group.setAttackRange(i,10,12,8));}
    group.reset(); // range overrides survive respawn
    group.update(npcs,{0,0,0},true,0.1f,commands);
    CHECK(group.attackers()==3);
    int started=0;for(const auto& command:commands)started+=command.start>=0;CHECK(started==3);
}
