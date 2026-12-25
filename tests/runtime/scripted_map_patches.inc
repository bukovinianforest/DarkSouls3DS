    // Patches at the Catacombs' bridge (m13_00) and in the Tomb of the Giants (m13_01): part of RuntimeInputHarness in test_scripted_map.cpp.
    // Catacombs: events 11300592/11300593 (flag 1620 set on a new game by common 50, flag 11300403 = bridge up) turn bridge
    // 1301003 (ObjAct 3011/3012) when the player stands in region 1302000/1302001. Tomb: Patches (6321) is put away unless
    // 1623..1625 is set; 11310002 plays cutscene 130110/130111 and moves the player to 1312120 when 1623 is set and he stands in 1313400.
    static void patches(const char* root) {
        runtime_host::allow_cinematic_frames=true;
        {
            auto b=boot(root,"m13_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});auto& r=*b->r;
            noEnemies(r,6320);frames(r,2);
            const auto state=[&](const char* what){
                const auto* o=b->script().object(1301003);
                std::printf("patches cata: %s: clip=%d time=%.2f present=%d f1620=%d f592=%d f593=%d f403=%d f37=%d f38=%d\n",what,o?int(o->clip):-1,o?float(o->time):-1.f,o?int(o->present):-1,
                    b->script().flag(1620),b->script().flag(11300592),b->script().flag(11300593),b->script().flag(11300403),b->script().flag(11305037),b->script().flag(11305038));};
            state("start");
            REQUIRE(b->script().flag(1620));
            const auto stand=[&](int32_t reg){
                const Vec3 at=region(*b,reg);std::printf("patches cata: region %ld at (%.1f %.1f %.1f)\n",long(reg),at.x,at.y,at.z);
                r.player.setStart(at,0,&r.gameplayCollision());
                for(int i=0;i<30*12;++i){r.player.heal(r.player.maxHealth());r.player.setStart(at,0,&r.gameplayCollision());frame(r);if(i==3)state("in region +3");}
            };
            const auto* o=b->script().object(1301003);REQUIRE(o);
            const auto clip0=o->clip;
            stand(1302000);state("after 1302000");
            std::printf("patches cata: 592=%d 593=%d clip %d->%d\n",b->script().flag(11300592),b->script().flag(11300593),int(clip0),int(o->clip));
            REQUIRE(b->script().flag(11300592));
            REQUIRE(o->clip!=clip0 || o->time>0);
            const auto clip1=o->clip;
            stand(1302001);state("after 1302001");
            REQUIRE(b->script().flag(11300593));
            std::printf("patches cata: clip %d->%d\n",int(clip1),int(o->clip));
            REQUIRE(o->clip!=clip1 || o->time>0);
        }
        // Tomb: without flag 6 (Pinwheel dead, 11300001) or 1173 event 11310540 does not bring him; with it he is there and 1623 is set.
        for(int dead=0;dead<2;++dead) {
            auto b=boot(root,"m13_01_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());if(dead)REQUIRE(p.setFlag(6,true));});auto& r=*b->r;
            noEnemies(r,6321);frames(r,3);
            const auto fl=[&](const char* w){std::printf("patches tomb[dead=%d]: %s: 1620=%d 1623=%d 1624=%d 1625=%d 1627=%d 1628=%d 1631=%d present=%d dead=%d player=(%.1f %.1f %.1f)\n",dead,w,
                b->script().flag(1620),b->script().flag(1623),b->script().flag(1624),b->script().flag(1625),b->script().flag(1627),b->script().flag(1628),b->script().flag(1631),
                int(actor(*b,6321).visit_enabled),int(actor(*b,6321).dead),r.player.position().x,r.player.position().y,r.player.position().z);};
            fl("start");
            const bool here=actor(*b,6321).visit_enabled;
            if(!dead){REQUIRE(!here && !b->script().flag(1623));
                // FINDING-check: forcing 1623 alone must not be needed
                continue;}
            REQUIRE(here && b->script().flag(1623));
            const int who=speaker(*b,6321);auto& talk=r.map_.npc_talk;
            visit(*b,6321,1.4f);frames(r,.5f);talk.talkTo(who);frames(r,.3f);const unsigned lines=listen(*b,who);
            std::printf("patches tomb: talk lines=%u\n",lines);fl("after talk");
            if(talk.active())talk.close(r.ui);
            REQUIRE(lines>0);
            const Vec3 at=region(*b,1313400),to=region(*b,1312120);
            std::printf("patches tomb: region 1313400 (%.1f %.1f %.1f) -> 1312120 (%.1f %.1f %.1f)\n",at.x,at.y,at.z,to.x,to.y,to.z);
            const auto stand=[&](Boot& b,const Vec3& at) {   // the ledge under the region, 2 m wide, where one looks down
                for(float off=0;off<1;off+=.2f)for(int k=0;k<16;++k) {
                    const Vec3 spot=at+Vec3(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f))*off;const float y=floorUnder(b,spot+Vec3(0,1.8f,0),2);
                    if(y>=at.y && tryPlace(*b.r,Vec3(spot.x,y,spot.z),to-at))return true;
                }
                return false;
            };
            // The push: region 1312120 below, at once (the film itself is not shown), and not by falling there.
            float moved=-1;
            for(int i=0;i<30*15 && moved<0;++i) {
                r.player.heal(r.player.maxHealth());if(!i)REQUIRE(stand(*b,at));
                const Vec3 last=r.player.position();frame(r);const Vec3 now=r.player.position();
                if(length(now-last)>2)std::printf("patches tomb: %.1f s (%.1f %.1f %.1f) -> (%.1f %.1f %.1f)\n",i/30.f,last.x,last.y,last.z,now.x,now.y,now.z);
                if(length(now-to)<1.5f)moved=float(i)/30;
            }
            fl("after push window");
            std::printf("patches tomb: player reached 1312120 after %.1f s, dist to 1312120 = %.1f\n",moved,length(r.player.position()-to));
            REQUIRE(moved>=0);
        }
        std::puts("patches: PASS");
    }
