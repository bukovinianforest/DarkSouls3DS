    // The lava of the Demon Ruins (floor material 27): 250 fire every half second, kept off by the Orange Charred Ring and by
    // the demons that live there, and 30 more that only the player gets.
    static void lava(const char* root) {
        Vec3 pool;
        {
            auto b=boot(root,"m14_01_00_00",nullptr,[](ProgressionState& p){
                REQUIRE(p.initializeKnightEquipment() && p.add(inventoryKey(ItemKind::Accessory,139),1));});
            auto& r=*b->r;auto& p=b->persistent.progression;
            frames(r,1);noEnemies(r);
            REQUIRE(r.map_.floor_burns);
            const CollisionData& coll=r.map_.coll;float most=0;
            for(uint32_t t=0;t<coll.triangle_count;++t)if(coll.triangles[t].material%100==27) {
                Vec3 v[3];for(int k=0;k<3;++k){const uint32_t i=coll.triangles[t].v[k];v[k]=Vec3(coll.vertices[3*i],coll.vertices[3*i+1],coll.vertices[3*i+2]);}
                const float area=length(cross(v[1]-v[0],v[2]-v[0]));const Vec3 c=(v[0]+v[1]+v[2])*(1.f/3);
                if(area>most && tryPlace(r,c+Vec3(0,.2f,0),Vec3(0,0,1)) && std::fabs(r.player.position().y-c.y)<.3f){most=area;pool=c;}
            }
            REQUIRE(most>0);std::printf("LAVA pool (%.1f %.1f %.1f)\n",pool.x,pool.y,pool.z);
            const auto due=[&](unsigned k){const auto& burn=ailment_source::kBurns[k];
                const auto& s=r.player.combatSettings();return damageAfterDefense(burn.fire,s.source_defense[5])*s.damage_taken*s.channel_taken[2]*kNpcPhysicalScale;};
            for(const bool ring:{false,true}) {
                REQUIRE(p.equip(EquipmentSlot::Ring1,ring?139:0));
                REQUIRE(tryPlace(r,Vec3(pool.x,pool.y+.2f,pool.z),Vec3(0,0,1)));r.player.heal(1e6f);
                int blows=0;float lost=0,first=0;
                for(int f=0;f<61 && r.player.health()>0;++f){
                    r.player.heal(1e6f);const float whole=r.player.health();frame(r);
                    const float cut=whole-r.player.health();if(cut>0){++blows;lost+=cut;if(!first)first=cut;}
                }
                std::printf("LAVA ring=%d: %d blows in two seconds, the first %.1f HP of %.1f; due %.1f and %.1f; staggered=%d\n",ring,blows,first,
                    r.player.maxHealth(),due(0),due(1),r.player.state()==CharacterState::Staggered);
                REQUIRE(blows>=4 && blows<=5 && std::fabs(first-(due(1)+(ring?0:due(0))))<.05f && r.player.state()!=CharacterState::Staggered);
            }
        }
        // An enemy that has no business there burns, one of the lava's demons does not.
        auto c=boot(root,"m14_01_00_00",nullptr,[](ProgressionState& q){REQUIRE(q.initializeKnightEquipment());});
        auto& r2=*c->r;auto& A=r2.map_.actors;
        frames(r2,1);REQUIRE(tryPlace(r2,pool+Vec3(0,.2f,0),Vec3(0,0,1)));
        bool burnt=false,proof=false;
        for(int i=0;i<A.actor_count && !(burnt && proof);++i) {
            Actor& a=A.actors[i];const auto* v=sourceNpcVariant(a.progression_key);
            if(!v || !a.touchable())continue;
            const bool safe=ailment_source::burnProof(v->npc);
            if(safe?proof:burnt)continue;
            const Vec3 at=pool+Vec3(1,0,0);const float whole=a.health;bool stood=true;
            for(int f=0;f<31;++f){
                if(a.touchable()){A.world.setPosition(a.ch,at);if(a.combat>=0)A.combat.setPosition(a.combat,at);}
                r2.player.heal(1e6f);frame(r2);stood&=!a.touchable() || length(actorFeet(&A,i)-at)<1.5f;
            }
            std::printf("LAVA enemy NpcParam %lu safe=%d stood=%d: %.1f -> %.1f\n",(unsigned long)v->npc,safe,stood,whole,a.health);
            if(!stood)continue;
            REQUIRE(safe?a.health==whole:a.health<whole);
            (safe?proof:burnt)=true;
        }
        REQUIRE(burnt && proof);
        std::puts("LAVA PASS");
    }
