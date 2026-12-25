    // The Catacombs' levers and the bridges they turn (m13_00): part of RuntimeInputHarness in test_scripted_map.cpp.
    static void levers(const char* root) {
        const char* map="m13_00_00_00";
        runtime_host::allow_cinematic_frames=true;
        const auto stands=[](Boot& b,int object,int dummy,float off,float look) {
            const auto& d=b.script().data();const auto& o=d.objects[uint32_t(object)];const auto* at=d.dummy(o,dummy);
            if(!at)return false;
            Vec3 where,way;b.script().posedPoint(uint32_t(object),*at,&where,&way);way=events::flatUnit(way);
            const Vec3 spot=where+way*off;const float y=floorUnder(b,spot+Vec3(0,.6f,0),3);
            return y>-1e8f && tryPlace(*b.r,Vec3(spot.x,y,spot.z),way*look);
        };
        const auto lift=[](Boot& b,int32_t ent)->int{
            const auto& d=b.script().data();
            for(uint32_t k=0;k<d.lifts.count;++k)if(d.objects[d.lifts[k].object].entity==ent)return int(k);
            return -1;
        };
        const auto solid=[](Boot& b,int32_t ent){const auto* o=b.script().object(ent);return o && o->part>=0 && blocks(b,o->part);};
        const auto moved=[](const Mat34& a,const Mat34& c){float m=0;for(int i=0;i<3;++i)for(int j=0;j<4;++j)m=std::fmax(m,std::fabs(a.m[i][j]-c.m[i][j]));return m;};
        // act id, lever entity, bridge entity (0: none), the clip the script gives the bridge
        struct Case { int32_t act,lever,bridge,clip; };
        const Case cases[]={{11300900,1301000,1301100,1},{11300901,1301001,1301101,1},{11300902,1301002,1301102,3},{11300903,1301002,1301102,1},
                            {11300904,1301003,1301103,3},{11300905,1301003,1301103,1},{11300910,1301104,1301104,-1},{11300911,1301104,1301104,-1}};
        ProgressionState::Snapshot kept[8];
        for(int c=0;c<8;++c) {
            const Case& cs=cases[c];
            auto b=boot(root,map,nullptr,[](ProgressionState&){});auto& r=*b->r;const auto& d=b->script().data();
            noEnemies(r);
            int act=-1;for(uint32_t i=0;i<d.acts.count;++i)if(d.acts[i].id==cs.act)act=int(i);
            REQUIRE(act>=0);const auto& a=d.acts[uint32_t(act)];
            const int k=lift(*b,cs.bridge);
            const bool was=solid(*b,cs.bridge);
            Mat34 before{};float h0=0;if(k>=0){before=b->script().lift(uint32_t(k)).now;h0=b->script().lift(uint32_t(k)).height;}
            const auto* br=b->script().object(cs.bridge);const auto* lv=b->script().object(cs.lever);
            std::printf("levers: act %d lever=%p bridge=%p lift=%d clip before lever=%d bridge=%d\n",cs.act,(const void*)lv,(const void*)br,k,lv?lv->clip:-9,br?br->clip:-9);
            bool offered=false;
            for(float look:std::initializer_list<float>{1,-1})for(float off:std::initializer_list<float>{0.f,.3f,.6f,.9f,1.2f}){
                if(offered || !stands(*b,int(a.object),a.dummy,off,look))continue;
                frames(r,.7f);offered=press(*b);
                if(offered)std::printf("levers: act %d offered at off %.1f look %.0f\n",cs.act,off,look);
            }
            float maxT=0;int seenClip=-9;
            for(int i=0;i<30*10;++i){r.player.heal(2000);frame(r);
                if(br && b->script().object(cs.bridge)->clip>=0){seenClip=b->script().object(cs.bridge)->clip;maxT=std::fmax(maxT,b->script().object(cs.bridge)->time);}}
            lv=b->script().object(cs.lever);br=b->script().object(cs.bridge);
            float mv=0,h1=0;if(k>=0){mv=moved(before,b->script().lift(uint32_t(k)).now);h1=b->script().lift(uint32_t(k)).height;}
            std::printf("levers: act %d offered=%d lever clip=%d t=%.2f | bridge clip=%d t=%.2f seen=%d maxT=%.2f | lift moved %.3f height %.2f->%.2f\n",
                        cs.act,offered,lv?lv->clip:-9,lv?lv->time:0.f,br?br->clip:-9,br?br->time:0.f,seenClip,maxT,mv,h0,h1);
            REQUIRE(offered);
            if(cs.act<=11300901){   // event 11300900 line 7: clip 1 on the bridge; its floor turns
                REQUIRE(seenClip==1 && maxT>1.5f && k>=0 && mv>1.f && h1<h0-1.f);
            } else if(cs.act<=11300905) {   // event 11305030: a bridge on its side carries nobody, laid flat it does
                REQUIRE(!was && solid(*b,cs.bridge) && br->clip==0);
                REQUIRE(press(*b));frames(r,10);br=b->script().object(cs.bridge);
                std::printf("levers: act %d again: clip %d solid %d\n",cs.act,br->clip,int(solid(*b,cs.bridge)));
                REQUIRE(br->clip==1 && !solid(*b,cs.bridge));
                REQUIRE(stands(*b,int(a.object),191,0,1));frames(r,.7f);   // the pull took a step
                REQUIRE(press(*b));frames(r,10);REQUIRE(solid(*b,cs.bridge));
            }
            kept[c]=b->persistent.progression.snapshot();
        }
        for(int c=0;c<8;++c) {   // the next visit
            const Case& cs=cases[c];
            auto b=boot(root,map,nullptr,[&](ProgressionState& p){REQUIRE(p.restore(kept[c]));});
            noEnemies(*b->r);frames(*b->r,3);
            const int k=lift(*b,cs.bridge);const auto* br=b->script().object(cs.bridge);const auto* lv=b->script().object(cs.lever);
            if(c>1 && c<6)REQUIRE(br && br->clip==0 && solid(*b,cs.bridge));
            if(c<2)REQUIRE(br && br->clip==2 && k>=0 && b->script().lift(uint32_t(k)).height<-1.f);
            std::printf("levers: visit 2 act %d lever clip=%d t=%.2f bridge clip=%d t=%.2f lift=%d height %.2f\n",cs.act,lv?lv->clip:-9,lv?lv->time:0.f,
                        br?br->clip:-9,br?br->time:0.f,k,k>=0?b->script().lift(uint32_t(k)).height:0.f);
        }
        // The next visit: the script's EndOfAnimation (11300900 line 1, clip 2) leaves the bridge turned.
        std::puts("levers: PASS");
    }
