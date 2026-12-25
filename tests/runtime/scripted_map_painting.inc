    // The way from Anor Londo (m15_01) into the Painted World (m11) and back: part of RuntimeInputHarness in test_scripted_map.cpp.
    static void painting(const char* root) {
        struct Way final : MapHost {
            char to[16]="";
            bool available(const MapRequest&) override { return true; }
            void suspend() override {}
            void unload() override {}
            bool load(const MapRequest& m) override { std::snprintf(to,sizeof(to),"%s",m.id);return true; }
            bool activate(const MapRequest&) override { return true; }
        } host;
        runtime_host::allow_cinematic_frames=true;
        constexpr uint32_t kDoll=384;
        // Stands at a region and tries the action: returns whether it was offered.
        const auto tryAt=[&](Boot& b,int32_t entity,bool press_it) {
            auto& r=*b.r;const Vec3 at=region(b,entity);bool offered=false;
            for(float off=.6f;off<2.5f && !offered;off+=.4f)for(int k=0;k<16 && !offered;++k) {
                const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f));const float y=floorUnder(b,at+out*off+Vec3(0,1.5f,0),4);
                if(y<-1e8f || !tryPlace(r,Vec3(at.x+out.x*off,y,at.z+out.z*off),out*-1.f))continue;
                offered=press_it ? press(b) : (frame(r),hint(b));
            }
            return offered;
        };
        for(const bool doll:{false,true}) {
            auto b=boot(root,"m15_01_00_00",nullptr,[&](ProgressionState& p){
                REQUIRE(p.initializeKnightEquipment());if(doll)REQUIRE(p.add(inventoryKey(ItemKind::Goods,kDoll),1));});
            auto& r=*b->r;noEnemies(r);MapManager maps;REQUIRE(maps.request("m15_01_00_00") && maps.process(host)==MapChange::Ready);r.maps_=&maps;
            frames(r,6);
            const bool offered=tryAt(*b,1512510,true);
            for(int i=0;i<150 && !maps.pending();++i){r.player.heal(r.player.maxHealth());frame(r);}
            std::printf("painting: doll=%d offered=%d pending=%d respawn=%u\n",int(doll),int(offered),int(maps.pending()),unsigned(r.active_respawn_entity));
            REQUIRE(offered);
            if(!doll){REQUIRE(!maps.pending());continue;}
            REQUIRE(maps.pending() && maps.process(host)==MapChange::Ready);
            std::printf("painting: travel to %s\n",host.to);
            REQUIRE(!std::strcmp(host.to,"m11_00_00_00"));
            REQUIRE(r.active_respawn_entity==1102511);
            r.maps_=nullptr;
        }
        {
            auto b=boot(root,"m11_00_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;noEnemies(r);MapManager maps;REQUIRE(maps.request("m11_00_00_00") && maps.process(host)==MapChange::Ready);r.maps_=&maps;
            frames(r,6);REQUIRE(!b->script().flag(1691));
            const Vec3 at=region(*b,1102500);bool stood=false;
            for(float off=0;off<2 && !stood;off+=.4f)for(int k=0;k<16 && !stood;++k) {
                const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f));const float y=floorUnder(*b,at+out*off+Vec3(0,1.5f,0),4);
                stood=y>-1e8f && tryPlace(r,Vec3(at.x+out.x*off,y,at.z+out.z*off),out*-1.f);
            }
            REQUIRE(stood);
            for(int i=0;i<150 && !maps.pending();++i){r.player.heal(r.player.maxHealth());frame(r);}
            REQUIRE(maps.pending() && maps.process(host)==MapChange::Ready);
            std::printf("painting: back to %s\n",host.to);
            REQUIRE(!std::strcmp(host.to,"m15_01_00_00"));
            REQUIRE(r.active_respawn_entity==1512960);
            r.maps_=nullptr;
        }
        std::puts("painting: PASS");
    }
