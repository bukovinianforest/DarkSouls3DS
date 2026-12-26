    // Item round 3. (a) A Dung Pie thrown through the use path: Bullet 151's blast builds SpEffect 3120 (toxic) up on the
    // enemy, Bullet 150's spEffectIDForShooter 3121 on the thrower, one pie is spent. (b) Sunlight Maggot (head 110000)
    // gives the player SpEffect 6950; event 11210200 of m12_01 asks for it (with 620 and the skull lantern) to make the
    // illusory wall 1211200 vanish for whoever stands in region 1212200.
    static void items3(const char* root) {
        {
            constexpr uint32_t kPie=293,kEnemy=3120,kThrower=3121;
            const auto* pie=bomb_source::item(kPie);REQUIRE(pie && pie->child==151 && pie->bullet==150 && !pie->attack);
            const auto* enemy_row=ailment_source::effect(kEnemy);const auto* own_row=ailment_source::effect(kThrower);
            REQUIRE(enemy_row && own_row && enemy_row->kind==ailment_source::kToxic && own_row->kind==ailment_source::kToxic);
            REQUIRE(ailment_source::ofBullet(151)==enemy_row);
            auto b=boot(root,kDepths,nullptr,[](ProgressionState& p){seasoned(p);REQUIRE(p.add(inventoryKey(ItemKind::Goods,kPie),5));});
            auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;auto& e=b->persistent.player_.effects();
            frames(r,1);
            const auto stand=[&](int i,float away) {
                CharTransform t;if(!A.world.getTransform(A.actors[i].ch,&t))return false;
                for(int k=0;k<8;++k) {
                    const float a=float(k)*6.2831853f/8;const Vec3 out(std::sin(a),0,std::cos(a));SurfaceHit ground;
                    if(!r.gameplayCollision().ground(t.position+out*away+Vec3(0,1,0),2,&ground) || std::fabs(ground.point.y-t.position.y)>.5f)continue;
                    if(tryPlace(r,ground.point,out*-1.f))return true;
                }
                return false;
            };
            bool done=false;unsigned tried=0;
            for(int i=0;i<A.actor_count && !done && tried<6;++i) {
                const Actor& a=A.actors[i];
                if(!a.touchable() || a.friendly || a.interaction_only)continue;
                const auto* npc=sourceNpcVariant(a.progression_key);if(!npc)continue;
                const auto* target=ailment_source::find(ailment_source::kTargets,npc->npc);
                if(!target || target->resist[ailment_source::kToxic]<=enemy_row->power+1)continue;   // one pie must not start it
                if(!stand(i,4.f))continue;
                ++tried;
                whole(r);frames(r,1);
                const uint32_t before=p.quantity(kPie);
                if(!r.beginConsumable(kPie))continue;
                const unsigned own_before=e.buildup(ailment_source::kToxic);
                unsigned own_first=0,theirs=0;bool thrown=false;
                for(int f=0;f<30*5;++f) {
                    whole(r);frame(r);
                    if(!thrown && p.quantity(kPie)<before){thrown=true;frame(r);own_first=e.buildup(ailment_source::kToxic);}
                    const auto& t=A.actors[i].ailments.ailment(ailment_source::kToxic);
                    if(!theirs && t.capacity && t.tolerance<t.capacity)theirs=unsigned(t.capacity-t.tolerance);
                    if(thrown && theirs)break;
                }
                std::printf("DUNG PIE enemy %s %d: thrown=%d own %u->%u (param %u) enemy build-up %u (param %u, resist %u) pies %lu->%lu\n",
                    A.models[a.model].name,i,int(thrown),own_before,own_first,unsigned(own_row->power),theirs,unsigned(enemy_row->power),
                    unsigned(target->resist[ailment_source::kToxic]),(unsigned long)before,(unsigned long)p.quantity(kPie));
                if(!thrown || !theirs)continue;
                REQUIRE(p.quantity(kPie)==before-1);
                REQUIRE(own_first>=own_row->power && own_first<=own_before+own_row->power);   // what was left of the last throw runs off meanwhile
                REQUIRE(theirs==enemy_row->power);
                REQUIRE(!e.active(ailment_source::kPoison));
                done=true;
            }
            REQUIRE(done);
            std::puts("items3 dung pie: ok");
        }
        {
            constexpr int32_t kWall=1211200,kRegion=1212200;constexpr uint32_t kMaggot=110000;
            const auto lights=[&](bool wear)->bool {
                auto b=boot(root,kOolacile,nullptr,[&](ProgressionState& p) {
                    seasoned(p);
                    if(wear){REQUIRE(p.add(inventoryKey(ItemKind::Protector,kMaggot),1));REQUIRE(p.equip(EquipmentSlot::Head,kMaggot));}
                    else REQUIRE(p.equipped(EquipmentSlot::Head)!=kMaggot);
                });
                auto& r=*b->r;
                frames(r,1);REQUIRE(b->script().object(kWall) && b->script().object(kWall)->present);
                place(r,region(*b,kRegion)+Vec3(0,1,0));
                bool gone=false;
                for(int f=0;f<30*6 && !gone;++f){whole(r);frame(r);gone=!b->script().object(kWall)->present;}
                REQUIRE(b->persistent.progression.equipped(EquipmentSlot::Head)==(wear?kMaggot:b->persistent.progression.equipped(EquipmentSlot::Head)));
                std::printf("MAGGOT head=%lu: illusory wall %ld gone=%d lantern-or-spell lit=%d\n",(unsigned long)b->persistent.progression.equipped(EquipmentSlot::Head),
                    long(kWall),int(gone),int(b->persistent.player_.effects().lit()));
                return gone;
            };
            REQUIRE(!lights(false));
            REQUIRE(lights(true));
            std::puts("items3 maggot: ok");
        }
        std::puts("items3: PASS");
    }
