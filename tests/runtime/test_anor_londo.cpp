// Anor Londo and the Painted World on the production load, script, combat and frame paths, at 30 frames a second (HOST
// fixture):
//   anor_londo_runtime_tests <DarkSouls3DS dir> [sleep|pair|gwyndolin|priscilla|dragon|bridge|princess|gargoyles]
// The bosses' arenas, bars, second forms and rewards come from the maps' event scripts. Placements and the blows are
// fixtures; nothing here is console or original-game evidence.
#include "scripted_map_harness.inc"
#include "gameplay/combat/npc_projectiles.h"
namespace ds::runtime {
class RuntimeInputHarness {
#include "scripted_map_harness.inc"
    static constexpr const char* kAnorLondo="m15_01_00_00";
    static constexpr const char* kPainting="m11_00_00_00";
    static std::unique_ptr<Boot> visit(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        whole(*b->r);
        return b;
    }
    // Nobody falls to two blows in one frame here.
    static void whole(GameRuntime& r) { REQUIRE(r.player.setResourceMaximums(2000,100,false));r.player.heal(2000); }
    static void enter(Boot& b,int32_t area,float look=0) {
        const Vec3 at=region(b,area);const float y=floorUnder(b,at+Vec3(0,1.5f,0),6);
        REQUIRE(y>-1e8f && tryPlace(*b.r,Vec3(at.x,y,at.z),Vec3(std::sin(look),0,std::cos(look))));
    }
    static uint32_t clip(const SourceBoss& d) { return d.plainClip(d.actor.clipState().anim_id); }
    static void say(const char* what,const SourceBoss& d) {
        const Vec3 p=d.actor.feet();
        std::printf("%s %ld present=%d ai=%d bar=%d hp=%.0f dead=%d gone=%d clip=%u at=(%.1f %.1f %.1f) decisions=%u error=%s\n",what,long(d.npc->entity),
                    int(d.present),int(d.ai_on),int(d.bar),d.controller.hp(),int(d.dead),int(d.gone),unsigned(clip(d)),p.x,p.y,p.z,
                    unsigned(d.ai.decisions()),d.ai.error()?d.ai.error():"none");
    }
    // The player's own swings from in front, through the lock-on and the weapon's volumes, until one lands.
    static void strikeBoss(Boot& b,SourceBoss& d) {
        auto& r=*b.r;auto& A=r.map_.actors;const uint32_t before=A.hits;
        for(int swing=0;swing<24 && A.hits==before;++swing) {
            const float a=float(swing)*.7854f;const Vec3 way(std::sin(a),0,std::cos(a)),at=d.actor.feet()+way*(d.npc->radius+1.1f+float(swing/8)*.4f);
            const float y=floorUnder(b,at+Vec3(0,1,0),3);
            if(y<-1e8f || !tryPlace(r,Vec3(at.x,y,at.z),way*-1.f))continue;
            whole(r);frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1);
        }
        std::printf("STRUCK %ld hits=%u hp=%.0f\n",long(d.npc->entity),unsigned(A.hits-before),d.controller.hp());REQUIRE(A.hits>before);
    }
public:
    // The models of the bosses leave memory while the player is far, and with them their pictures; their clocks and what the
    // scripts tell them stay. Six of them at once left Anor Londo 0.4 MB for its walls.
    static void sleep(const char* root) {
        auto b=visit(root,kAnorLondo);auto& r=*b->r;noEnemies(r);auto& A=r.map_.actors;
        // A map this small in memory keeps every unit by distance; the HOST has no heap figures and would hold them all.
        A.residency.whole_map=false;
        SourceBoss& d=*sourceBossOfEntity(&A,1510800);
        const auto near=[&](float off){return d.home+Vec3(off,0,0);};
        const auto settle=[&](const Vec3& at) {
            r.player.setStart(at,0,nullptr);
            for(int i=0;i<400;++i) {
                updateSourceBossesBefore(&A,r.player,r.map_.navmesh,r.map_.nav_query,false,1.f/30);
                updateActorResidency(&A,&r.renderer,at,false);releaseResidencyGpu(&A,&r.renderer);
            }
        };
        settle(near(200));showSourceBoss(&A,d,true);   // the script brings him in only for the fight
        int away=0;for(int i=0;i<A.boss_count;++i){away+=A.bosses[i].asleep;say(A.bosses[i].asleep?"SLEEP away":"SLEEP here",A.bosses[i]);}
        std::printf("SLEEP far: %d of %d bosses asleep\n",away,A.boss_count);
        REQUIRE(away==A.boss_count && d.asleep && !A.models[d.model].data.clip_keys && d.actor.active());
        // Asleep it is drawn and posed no more, but a script's clip starts, runs and ends.
        REQUIRE(forceSourceBoss(&A,d,3000,false)>0 && clip(d)==3000 && sourceBossCalled(d));
        const float from=d.actor.clipState().time;
        A.anim.update(.2f);A.anim.evaluate();
        REQUIRE(d.actor.clipState().time>from);
        REQUIRE(forceSourceBoss(&A,d,3001,false)>0);A.anim.update(.05f);  // one clip into the other: the blend reads no keys
        REQUIRE(forceSourceBoss(&A,d,3002,false)>0);A.anim.evaluate();
        haltSourceBoss(d);REQUIRE(!sourceBossCalled(d));
        settle(near(80));REQUIRE(d.asleep);                              // between the two distances nothing changes
        settle(near(30));REQUIRE(!d.asleep && A.models[d.model].data.clip_keys);
        A.anim.evaluate();REQUIRE(A.anim.poseValid(d.actor.animation()));
        settle(near(65));REQUIRE(!d.asleep);
        // A fight holds it wherever the player runs, also one that begins while it sleeps.
        d.bar=0;settle(near(300));REQUIRE(!d.asleep);
        d.bar=-1;settle(near(300));REQUIRE(d.asleep);
        d.bar=0;settle(near(300));REQUIRE(!d.asleep);d.bar=-1;
        // Whoever fell for good, and has faded, needs no model at all.
        killSourceBoss(&A,d);A.world.setVisible(d.actor.handle(),false);
        for(int i=0;i<A.boss_count;++i)if(A.bosses[i].model==d.model){A.bosses[i].dead=true;A.world.setVisible(A.bosses[i].actor.handle(),false);}
        settle(near(0));REQUIRE(d.asleep);
        std::puts("SLEEP PASS");
    }
    // Ornstein and Smough: both fight, each asks where the other stands, and whoever falls first gives the other his
    // strength: a second body with its own bar, whose death is the reward.
    static void pair(const char* root) {
        for(int first=0;first<2;++first) {
            auto b=visit(root,kAnorLondo);auto& r=*b->r;noEnemies(r);auto& p=b->persistent.progression;auto& A=r.map_.actors;
            SourceBoss* two[2]={sourceBossOfEntity(&A,1510800),sourceBossOfEntity(&A,1510810)};
            SourceBoss* grown[2]={sourceBossOfEntity(&A,1510801),sourceBossOfEntity(&A,1510811)};
            for(int k=0;k<2;++k){REQUIRE(two[k] && grown[k]);REQUIRE(!two[k]->ai_on && !grown[k]->present);}
            enter(*b,1512996);REQUIRE(until(*b,2,[&]{return b->script().flag(11515393);}));
            enter(*b,1512990);REQUIRE(until(*b,6,[&]{return two[0]->fighting() && two[1]->fighting() && two[0]->bar>=0 && two[1]->bar>=0;}));
            const uint32_t taken=A.hits_taken+A.blocked;
            for(int i=0;i<30*40;++i){whole(r);frame(r);}
            for(int k=0;k<2;++k){say("PAIR",*two[k]);REQUIRE(!two[k]->ai.error() && two[k]->ai.decisions()>2);}
            std::printf("PAIR hits=%u\n",unsigned(A.hits_taken+A.blocked-taken));REQUIRE(A.hits_taken+A.blocked>taken);
            const uint32_t souls=p.souls();
            two[first]->hurt(1e7f,-1);
            REQUIRE(until(*b,20,[&]{return grown[1-first]->fighting() && grown[1-first]->bar>=0;}));
            frames(r,1);
            for(int k=0;k<2;++k){say("AFTER",*two[k]);say("AFTER",*grown[k]);}
            REQUIRE(!grown[first]->present && !two[1-first]->present && grown[1-first]->controller.hp()==grown[1-first]->controller.maxHp());
            const uint32_t before=A.hits_taken+A.blocked;
            for(int i=0;i<30*40;++i){whole(r);frame(r);}
            say("GROWN",*grown[1-first]);
            REQUIRE(!grown[1-first]->ai.error() && A.hits_taken+A.blocked>before && !p.flag(12));
            grown[1-first]->hurt(1e7f,-1);
            REQUIRE(until(*b,20,[&]{return p.flag(12) && p.flag(120);}));
            std::printf("REWARD first=%d souls=%u of %u flags=%d%d\n",first,unsigned(p.souls()-souls),unsigned(grown[1-first]->row->souls),
                        int(p.flag(11510902)),int(p.flag(11510903)));
            REQUIRE(p.souls()-souls==grown[1-first]->row->souls && p.flag(11510902)==(first==1) && p.flag(11510903)==(first==0));
        }
    }
    static void gwyndolin(const char* root) {
        runtime_host::allow_cinematic_frames=true;                // his hall is reached through a scene
        auto b=visit(root,kAnorLondo);auto& r=*b->r;noEnemies(r);auto& p=b->persistent.progression;auto& A=r.map_.actors;
        SourceBoss* d=sourceBossOfEntity(&A,1510650);REQUIRE(d);
        enter(*b,1512896);
        // The fight starts at once; the player is moved when the scene has been shown, a few frames later.
        const bool on=until(*b,8,[&]{return d->fighting() && d->bar>=0 && !b->script().leaving();});where(*b,"gwyndolin");say("GWYNDOLIN",*d);REQUIRE(on);
        REQUIRE(-std::sin(r.player.yaw())*(d->actor.feet().x-r.player.position().x)>1);   // the scene leaves the player looking down the hall
        {   // His first act is to vanish 100 m down the hall, and past 75 m he only waits (goal 532000).
            const uint32_t before=A.hits_taken+A.blocked;std::set<uint32_t> seen;int live=0;
            for(int i=0;i<30*40;++i) {
                r.player.heal(2000);frame(r);seen.insert(clip(*d));int now=0;
                for(unsigned q=0;q<ProjectilePool::kCapacity;++q)now+=A.projectiles.shots()[q].active;
                live=std::max(live,now);
            }
            where(*b,"waiting");std::printf("GWYNDOLIN waited for: hits=%u shots=%d clips:",unsigned(A.hits_taken+A.blocked-before),live);
            for(uint32_t c:seen)std::printf(" %u",unsigned(c));
            std::puts("");say("GWYNDOLIN",*d);REQUIRE(!live && A.hits_taken+A.blocked==before && length(d->actor.feet()-r.player.position())>75);
        }
        Vec3 last=d->actor.feet();int jumps=0;float hall=0;const uint32_t taken=A.hits_taken+A.blocked;
        for(int i=0;i<30*120;++i) {
            r.player.heal(2000);
            // The player runs after him along the hall.
            if(d->present && i%30==0) {
                const Vec3 to=d->actor.feet()-r.player.position();const float far=std::sqrt(to.x*to.x+to.z*to.z);
                if(far>3){const Vec3 at=r.player.position()+Vec3(to.x,0,to.z)*(std::fmin(far-2,6.f)/far);const float y=floorUnder(*b,at+Vec3(0,1,0),4);
                    if(y>-1e8f)tryPlace(r,Vec3(at.x,y,at.z),to);}
            }
            frame(r);
            const Vec3 now=d->actor.feet();if(length(now-last)>5){++jumps;hall+=length(now-last);std::printf("WARP %d to (%.1f %.1f %.1f)\n",jumps,now.x,now.y,now.z);}
            last=now;
        }
        say("GWYNDOLIN",*d);std::printf("GWYNDOLIN warps=%d hall=%.0f hits=%u\n",jumps,hall,unsigned(A.hits_taken+A.blocked-taken));
        REQUIRE(!d->ai.error() && jumps>1);
        const uint32_t souls=p.souls();d->hurt(1e7f,-1);
        REQUIRE(until(*b,20,[&]{return p.flag(11510900);}));
        std::printf("REWARD souls=%u of %u\n",unsigned(p.souls()-souls),unsigned(d->row->souls));REQUIRE(p.souls()-souls==d->row->souls);
    }
    static void priscilla(const char* root) {
        for(int tail=0;tail<2;++tail) {
            auto b=visit(root,kPainting);auto& r=*b->r;noEnemies(r);auto& p=b->persistent.progression;auto& A=r.map_.actors;
            SourceBoss* d=sourceBossOfEntity(&A,1100160);REQUIRE(d);
            enter(*b,1102996);REQUIRE(until(*b,2,[&]{return b->script().flag(11105393);}));
            say("PRISCILLA",*d);REQUIRE(!d->ai_on);
            const Vec3 front=d->actor.feet()+Vec3(std::sin(d->home_yaw),0,std::cos(d->home_yaw))*4.f;
            const float y=floorUnder(*b,front+Vec3(0,2,0),6);REQUIRE(y>-1e8f && tryPlace(r,Vec3(front.x,y,front.z),d->actor.feet()-front));
            frames(r,3);REQUIRE(!d->ai_on);      // she waits for the first blow
            const uint32_t taken=A.hits_taken+A.blocked;
            strikeBoss(*b,*d);
            REQUIRE(until(*b,3,[&]{return d->fighting() && d->bar>=0;}));
            if(tail) {
                const int volume=volumeOf(*d,1);REQUIRE(volume>=0 && d->part(2730));
                d->hurt(d->part(2730)->damage.health(),volume);strikeBoss(*b,*d);
                const bool cut=until(*b,10,[&]{return b->script().flag(11105396);});say("TAIL",*d);REQUIRE(cut);
            }
            // Clip 3007 takes her out of sight: no picture, no bar, no lock-on. The next blow shows her again.
            const auto shown=[&]{const auto now=d->actor.clipState();return now.clip<0?1.f:gameplay::sourceOpacity(*d->actor.data(),unsigned(now.clip),now.time);};
            const int lock=kSourceBossLockId+int(d-A.bosses);
            if(!tail) {
                REQUIRE(until(*b,60,[&]{return d->unseen() && clip(*d)<3007;}));frames(r,.5f);
                std::printf("UNSEEN clip=%u set=%lu opacity=%.2f bar=%d lock=%d\n",unsigned(clip(*d)),(unsigned long)d->variant_offset,shown(),int(d->bar),int(lockState(&A,lock)));
                REQUIRE(d->variant_offset==10000 && shown()<.01f && d->bar<0 && lockState(&A,lock)==LockTargetState::Inactive);
                for(int i=0;i<30*40 && d->variant_offset;++i) {      // the test's blow stands for one that found her
                    whole(r);if(i==60)d->hurt(5,-1);
                    frame(r);
                }
                frames(r,1.5f);
                std::printf("SEEN clip=%u set=%lu opacity=%.2f bar=%d lock=%d\n",unsigned(clip(*d)),(unsigned long)d->variant_offset,shown(),int(d->bar),int(lockState(&A,lock)));
                REQUIRE(!d->variant_offset && shown()>.99f && d->bar>=0 && lockState(&A,lock)==LockTargetState::Active);
            }
            std::set<uint32_t> clips;float least=1;
            for(int i=0;i<30*90;++i){r.player.heal(2000);frame(r);clips.insert(clip(*d));least=std::fmin(least,shown());}
            say("PRISCILLA",*d);std::printf("PRISCILLA tail=%d hits=%u opacity=%.2f clips:",tail,unsigned(A.hits_taken+A.blocked-taken),least);
            for(uint32_t c:clips)std::printf(" %u",unsigned(c));
            std::puts("");
            REQUIRE(!d->ai.error() && A.hits_taken+A.blocked>taken);
            const uint32_t souls=p.souls();d->hurt(1e7f,-1);
            REQUIRE(until(*b,20,[&]{return p.flag(4);}));
            std::printf("REWARD souls=%u of %u\n",unsigned(p.souls()-souls),unsigned(d->row->souls));REQUIRE(p.souls()-souls==d->row->souls);
        }
    }
    // The two gargoyles on the way to the bridge: no bar and no wall, and a tail each. The first one's tail is an axe.
    static void gargoyles(const char* root) {
        for(int k=0;k<2;++k) {
            auto b=visit(root,kAnorLondo);auto& r=*b->r;noEnemies(r);auto& p=b->persistent.progression;auto& A=r.map_.actors;
            SourceBoss *d=sourceBossOfEntity(&A,1510450+2*k),*tail=sourceBossOfEntity(&A,1510451+2*k);REQUIRE(d && tail);
            frames(r,1);say("GARGOYLE",*d);say("ITS TAIL",*tail);REQUIRE(d->placed() && !tail->present && d->bar<0);
            const Vec3 home=d->actor.feet();const uint32_t taken=A.hits_taken+A.blocked;
            strikeBoss(*b,*d);REQUIRE(until(*b,3,[&]{return d->ai_on && d->bar<0;}));
            std::set<uint32_t> clips;float far=0;
            const auto fight=[&](int seconds) {
                for(int i=0;i<30*seconds;++i) {
                    whole(r);frame(r);clips.insert(clip(*d));far=std::fmax(far,length(d->actor.feet()-home));
                    if(i%240==239)strikeBoss(*b,*d);      // keeps the player in its reach
                }
            };
            fight(40);
            const unsigned before=unsigned(clips.size());const uint32_t mask=A.world.displayMask(d->actor.handle());
            REQUIRE(volumeOf(*d,1)>=0 && d->part(5351));
            d->hurt(d->part(5351)->damage.health(),volumeOf(*d,1));
            REQUIRE(until(*b,10,[&]{return tail->present && clip(*d)==8000;}));say("CUT",*d);say("ITS TAIL",*tail);
            REQUIRE(length(tail->actor.feet()-d->actor.feet())<8 && until(*b,5,[&]{return A.world.displayMask(d->actor.handle())!=mask;}));
            REQUIRE(until(*b,5,[&]{return p.has(inventoryKey(ItemKind::Weapon,705000))==(k==0);}));
            fight(40);
            say("FOUGHT",*d);std::printf("GARGOYLE %d hits=%u away=%.1f clips before the cut %u, all:",k,unsigned(A.hits_taken+A.blocked-taken),far,before);
            for(uint32_t c:clips)std::printf(" %u",unsigned(c));
            std::puts("");
            REQUIRE(!d->ai.error() && A.hits_taken+A.blocked>taken && before>=6);
            const uint32_t souls=p.souls();d->hurt(1e7f,-1);
            REQUIRE(until(*b,20,[&]{return p.souls()>souls;}));frames(r,3);
            std::printf("REWARD souls=%u\n",unsigned(p.souls()-souls));REQUIRE(p.souls()-souls==2500);
            REQUIRE(until(*b,5,[&]{return b->script().flag(11510861+k);}));     // it stays dead: event 11510860
        }
    }
    // The bridge that turns as it sinks: whoever stands on it goes round with it, and its levers with them. The first time a
    // cutscene takes it down one floor, and the player with it.
    static void bridge(const char* root) {
        auto b=visit(root,kAnorLondo);auto& r=*b->r;noEnemies(r);auto& script=b->script();auto& world=r.map_.world;
        const auto pull=[&](int dummy,bool there=false) {
            const int o=row(*b,1511300);const auto* d=script.data().dummy(script.data().objects[uint32_t(o)],dummy);REQUIRE(d);
            Vec3 at,way;script.posedPoint(uint32_t(o),*d,&at,&way);
            const float y=floorUnder(*b,at+Vec3(0,.5f,0),3);
            std::printf("LEVER %d at=(%.2f %.2f %.2f) way=(%.2f %.2f) floor=%.2f\n",dummy,at.x,at.y,at.z,way.x,way.z,y);
            if(!there)REQUIRE(tryPlace(r,Vec3(at.x,y,at.z)+way*.6f,way*-1.f));
            const bool offered=press(*b);REQUIRE(offered);
        };
        const auto rests=[&](int floor) {
            for(int k=1;k<4;++k)if(script.flag(11510300+k)!=(k==floor))return false;
            return !script.flag(11515300);
        };
        int moving=-1;
        for(uint32_t k=0;k<script.data().lifts.count;++k)if(script.data().lifts[k].flags&dsf::kEventLiftSpins)moving=int(k);
        REQUIRE(moving>=0);const auto& floor=script.lift(uint32_t(moving));REQUIRE(floor.part>=0);
        // Where the player stands on it, in its own space.
        const auto aboard=[&] {
            const Vec3 p=r.player.position()-floor.axis;
            return Vec3(floor.cosine*p.x-floor.sine*p.z,p.y-floor.height,floor.sine*p.x+floor.cosine*p.z);
        };
        REQUIRE(rests(3) && world.turnedCount()==0);
        // Two lightning gargoyles stand on either side of the bridge and look along it to the west.
        SourceBoss* gargoyles[2]={sourceBossOfEntity(&r.map_.actors,1510450),sourceBossOfEntity(&r.map_.actors,1510452)};
        for(const auto* g:gargoyles)REQUIRE(g && g->fighting() && !g->noticed);
        pull(102);
        const Vec3 from=r.player.position();
        REQUIRE(until(*b,20,[&]{return rests(2);}));
        const Vec3 p=r.player.position();
        std::printf("BRIDGE first (%.2f %.2f %.2f) -> (%.2f %.2f %.2f)\n",from.x,from.y,from.z,p.x,p.y,p.z);
        frames(r,1);REQUIRE(r.player.grounded() && std::fabs(r.player.position().y-(from.y-12))<.1f);
        // At its middle floor the one ahead sees the player along a free line; the one behind them, 36 m off, does not (0x615D80).
        REQUIRE(until(*b,2,[&]{return gargoyles[1]->noticed;}));
        std::printf("GARGOYLES noticed: behind=%d ahead=%d, the one behind went %.2f m\n",int(gargoyles[0]->noticed),int(gargoyles[1]->noticed),
                    length(gargoyles[0]->actor.feet()-gargoyles[0]->home));
        REQUIRE(!gargoyles[0]->noticed && length(gargoyles[0]->actor.feet()-gargoyles[0]->home)<.1f);
        for(auto* g:gargoyles)enableSourceBoss(*g,false);       // their blows would throw the player off the rides measured below
        const Vec3 cut=r.player.position();bool there=true;     // it leaves the player at the lever, ready to push on
        struct Ride { int lever,floor; float down; };
        for(const Ride ride:std::initializer_list<Ride>{{102,1,-23.4f},{104,2,23.4f},{104,3,12},{102,2,-12}}) {
            pull(ride.lever,there);there=false;
            REQUIRE(until(*b,8,[&]{return world.turnedCount()==1;}));
            const Vec3 start=aboard();const float y=r.player.position().y,yaw=r.player.yaw();float off=0,round=0,last=yaw;int air=0,n=0;
            while(world.turnedCount()==1 && n<30*20) {
                r.player.heal(2000);frame(r);++n;
                if(!world.turnedCount())break;
                off=std::fmax(off,length(aboard()-start));air+=!r.player.grounded();
                round+=std::remainder(r.player.yaw()-last,6.2831853f);last=r.player.yaw();
            }
            REQUIRE(until(*b,3,[&]{return rests(ride.floor);}));
            frames(r,1);
            const Vec3 end=r.player.position();
            std::printf("BRIDGE lever=%d floor=%d %d frames, went %.2f m and %.1f degrees, off its place %.3f m, in the air %d frames, at=(%.2f %.2f %.2f)\n",
                        ride.lever,ride.floor,n,end.y-y,round*57.29578f,off,air,end.x,end.y,end.z);
            REQUIRE(off<.1f && !air && r.player.grounded() && std::fabs(end.y-y-ride.down)<.1f && std::fabs(round)>1.5f);
            // The same lever from the same floor as in the cutscene takes the player to the same place.
            if(ride.lever==102 && ride.floor==2)REQUIRE(length(end-cut)<.3f);
        }
    }
    // The princess speaks as the player comes near; spoken to, she has the player kneel and gives the Lordvessel, with
    // which every bonfire he has sat at can be reached from any other.
    static void princess(const char* root) {
        auto b=visit(root,kAnorLondo);auto& r=*b->r;noEnemies(r,1510600);auto& p=b->persistent.progression;auto& talk=r.map_.npc_talk;
        int who=-1;
        for(unsigned i=0;i<talk.count();++i)if(talk.machine(i).talk()==151611)who=int(i);
        REQUIRE(who>=0);
        Vec3 at=feet(*b,1510600);
        std::printf("PRINCESS actor=%d at=(%.1f %.1f %.1f) flags 1230=%d\n",talk.actor(unsigned(who)),at.x,at.y,at.z,int(p.flag(1230)));
        bool stood=false;
        for(int k=0;k<16 && !stood;++k)for(float off:std::initializer_list<float>{9,7,11}) {
            const Vec3 d(std::sin(k*.3926991f),0,std::cos(k*.3926991f));const Vec3 spot=at+d*off;const float y=floorUnder(*b,spot+Vec3(0,2,0),6);
            if(y<-1e8f || !tryPlace(r,Vec3(spot.x,y,spot.z),d*-1.f))continue;
            for(int i=0;i<30 && !talk.machine(unsigned(who)).line();++i)frame(r);
            if(talk.machine(unsigned(who)).line() || talk.offered()==who){stood=true;break;}
        }
        REQUIRE(stood);
        const auto& m=talk.machine(unsigned(who));unsigned lines=0;std::set<uint32_t> clips;bool asked=false;
        for(int i=0;i<30*90 && !p.has(warp_source::kLordvessel);++i) {
            whole(r);clips.insert(r.player.actionClipId());
            if(m.line() && i%30==29){++lines;ui::UIAction a;a.type=ui::UIActionType::DialogueAdvance;r.map_module_.get().uiAction(r,a);}   // a call from afar takes no answer
            else if(!m.line() && talk.offered()==who && !asked){asked=true;talk.talkTo(who);}
            frame(r);
        }
        for(int i=0;i<30*30;++i) {                       // she says the rest, and lets the player stand up
            whole(r);clips.insert(r.player.actionClipId());
            if(m.line() && i%30==29){++lines;ui::UIAction a;a.type=ui::UIActionType::DialogueAdvance;r.map_module_.get().uiAction(r,a);}
            frame(r);
        }
        std::printf("PRINCESS lines=%u asked=%d flags 71510020=%d 71510021=%d 11510592=%d 710=%d has=%d clips:",lines,int(asked),int(p.flag(71510020)),
                    int(p.flag(71510021)),int(p.flag(11510592)),int(p.flag(710)),int(p.has(warp_source::kLordvessel)));
        for(uint32_t c:clips)std::printf(" %u",unsigned(c));
        std::puts("");
        REQUIRE(asked && p.has(warp_source::kLordvessel) && p.flag(710) && clips.count(7895) && clips.count(7896) && clips.count(7897));
        REQUIRE(warp_source::offered(p) && warp_source::possible(p));
    }
    // The scripts of the painting and of Anor Londo that start here.
    // Not started: what names an invader (6570; 6530/6531's 11515029, left out) and four characters the game itself keeps
    // as MSB dummies (event 11515060: 1510406, 407, 410, 411).
    static void refused(const char* root) { refusedStarts(root,kPainting,1);refusedStarts(root,kAnorLondo,5); }
    // Gwyndolin's hall is endless until he falls: souls lost in it come to the short hall after it (event 11510140).
    static void remains(const char* root) {
        auto b=visit(root,kAnorLondo);auto& r=*b->r;noEnemies(r);auto& p=b->persistent.progression;
        const Vec3 from=region(*b,1512420),to=region(*b,1512421);
        REQUIRE(p.addSouls(500)==500 && p.loseSouls(from+Vec3(0,.2f,0)) && p.recoveryOnCurrentMap());
        frames(r,1);REQUIRE(length(p.recovery().position-(from+Vec3(0,.2f,0)))<.01f);
        REQUIRE(p.setFlag(11510900) && until(*b,3,[&]{return length(p.recovery().position-from)>.5f;}));
        const Vec3 at=p.recovery().position;
        std::printf("REMAINS (%.1f %.1f %.1f) -> (%.1f %.1f %.1f), the other box at (%.1f %.1f %.1f)\n",from.x,from.y,from.z,at.x,at.y,at.z,to.x,to.y,to.z);
        REQUIRE(length(at-(to+Vec3(0,.2f,0)))<1 && p.recovery().souls==500);
    }
    // Killing the princess's image darkens Anor Londo for good: the second light set, also on the next visit.
    static void dark(const char* root) {
        for(const bool before:{false,true}) {
            auto b=boot(root,kAnorLondo,nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment() && (!before || p.setFlag(11510400)));});
            auto& r=*b->r;frames(r,1);
            std::printf("DARK killed before=%d: light set %d\n",int(before),int(r.map_.light_slot));
            REQUIRE(r.map_.light_slot==(before?1:0));
            b->r->map_.shutdown();b->r.reset();
        }
    }
    // Fourteen painting guardians stand like statues until the player comes near them; then all of them live.
    static void guardians(const char* root) {
        auto b=visit(root,kPainting);auto& r=*b->r;auto& A=r.map_.actors;noEnemies(r,0);
        for(int i=0;i<A.actor_count;++i){Actor& a=A.actors[i];if(a.entity_id>=1100200 && a.entity_id<=1100213){a.visit_enabled=true;A.combat.setEnabled(a.combat,true);}}
        frames(r,2);
        unsigned still=0;Vec3 at[14];
        for(int k=0;k<14;++k) {
            Actor& a=actor(*b,1100200+k);at[k]=feet(*b,1100200+k);still+=a.event_controlled;
            const Vec3 post=region(*b,1102830+k);
            if(k<3)std::printf("GUARDIAN %d at (%.1f %.1f %.1f), its post (%.1f %.1f %.1f) controlled=%d\n",k,at[k].x,at[k].y,at[k].z,post.x,post.y,post.z,int(a.event_controlled));
            REQUIRE(length(at[k]-post)<.3f);
        }
        std::printf("GUARDIANS %u stand still\n",still);REQUIRE(still==14);
        frames(r,3);for(int k=0;k<14;++k)REQUIRE(length(feet(*b,1100200+k)-at[k])<.01f);
        // They stand in a ring and look out of it; the box is 23 m wide. The player comes in from its edge: in the middle none of
        // them sees anybody, with a solid thing between them and the player 1.6 m behind their backs.
        bool in=false;const Vec3 middle=region(*b,1102300);
        for(int k=0;k<16 && !in;++k) {
            const Vec3 way(std::sin(k*.3926991f),0,std::cos(k*.3926991f)),spot=middle+way*10.f;const float y=floorUnder(*b,spot+Vec3(0,1.5f,0),4);
            if(!(in=y>-1e8f && tryPlace(r,Vec3(spot.x,y,spot.z),way*-1.f)))continue;
            std::printf("GUARDIANS the player comes in at (%.1f %.1f %.1f), the middle is (%.1f %.1f %.1f)\n",spot.x,y,spot.z,middle.x,middle.y,middle.z);
        }
        REQUIRE(in);
        REQUIRE(until(*b,10,[&]{unsigned free=0;for(int k=0;k<14;++k)free+=!actor(*b,1100200+k).event_controlled;return free==14;}));
        unsigned moved=0;
        REQUIRE(until(*b,20,[&]{moved=0;for(int k=0;k<14;++k)moved+=length(feet(*b,1100200+k)-at[k])>1;return moved>=2;}));
        std::printf("GUARDIANS all awake, %u walk\n",moved);
        const uint32_t before=A.hits_taken+A.blocked;
        for(int i=0;i<30*30;++i){whole(r);frame(r);}
        std::printf("GUARDIANS fought: %u blows\n",unsigned(A.hits_taken+A.blocked-before));REQUIRE(A.hits_taken+A.blocked>before);
    }
    // The undead dragon on the painting's bridge, no boss to the script: it wakes, tears itself in two and crawls up; each
    // place before it has its own blow. Dead it pays as an ordinary enemy, once and for good.
    static void dragon(const char* root) {
        auto b=visit(root,kPainting);auto& r=*b->r;noEnemies(r);auto& A=r.map_.actors;auto& p=b->persistent.progression;
        SourceBoss *d=sourceBossOfEntity(&A,1100170),*rear=sourceBossOfEntity(&A,1100171),*piece=sourceBossOfEntity(&A,1100172);
        REQUIRE(d && rear && piece);
        frames(r,1);say("ASLEEP",*d);say("ASLEEP",*rear);say("ASLEEP",*piece);
        REQUIRE(d->placed() && rear->placed() && !piece->present && d->bar<0 && clip(*d)==9000);
        const uint32_t mask=A.world.displayMask(d->actor.handle());
        enter(*b,1102070);
        REQUIRE(until(*b,3,[&]{return b->script().flag(11100410) && clip(*d)==9060;}));
        bool torn=false;float last=0;
        REQUIRE(until(*b,30,[&]{whole(r);torn|=piece->present;last=d->actor.clipState().time;return clip(*d)!=9060;}));
        const uint32_t left=A.world.displayMask(d->actor.handle());
        REQUIRE(until(*b,10,[&]{whole(r);return !piece->present;}));
        std::printf("DRAGON woke in %.1f s, torn=%d mask=%lx -> %lx\n",last,int(torn),(unsigned long)mask,(unsigned long)left);
        say("AWAKE",*d);REQUIRE(torn && !(left&3) && left && d->bar<0);
        // The middles of the regions its goal 342000 asks about.
        constexpr struct { int32_t area;uint32_t blow;float x,y,z; } places[]={
            {1102120,3006,-22.7f,69,-838},{1102121,3003,-17.7f,68,-831.5f},{1102122,3004,-27.5f,68,-831.5f},{1102123,3005,-22.7f,69,-832.3f},
            {1102124,3000,-22.7f,69,-845},{1102125,3001,-15.2f,68,-842.4f},{1102126,3002,-32,68,-842.7f}};
        int right=0;unsigned ill=0;const auto& effects=b->persistent.player_.effects();
        for(const auto& at:places) {
            // Beside its middle, where the bridge has no floor at the middle itself.
            Vec3 middle(at.x,at.y,at.z);float y=floorUnder(*b,middle+Vec3(0,1.5f,0),6);std::set<uint32_t> seen;
            for(int i=0;i<63 && y<-1e8f;++i) {
                const Vec3 beside(at.x+(float(i%7)-3)*.7f,at.y,at.z+(float(i/7)-4)*.9f);
                if((y=floorUnder(*b,beside+Vec3(0,1.5f,0),6))>-1e8f)middle=beside;
            }
            const uint32_t taken=A.hits_taken+A.blocked;int shots=0;float near=99;
            if(y>-1e8f)for(int i=0;i<30*14;++i) {
                whole(r);r.player.setStart(Vec3(middle.x,y+.05f,middle.z),0,&r.gameplayCollision());frame(r);
                if(i>30*6)seen.insert(clip(*d));
                ill=std::max<unsigned>(ill,effects.active(ailment_source::kToxic)?9999:effects.buildup(ailment_source::kToxic));
                int live=0;
                for(unsigned q=0;q<ProjectilePool::kCapacity;++q)if(const auto& shot=A.projectiles.shots()[q];shot.active){++live;near=std::fmin(near,length(shot.position-r.player.position()-Vec3(0,.9f,0)));}
                shots=std::max(shots,live);
            }
            std::printf("DRAGON place=%ld floor=%.1f hits=%u shots=%d nearest=%.1f clips:",long(at.area),y,unsigned(A.hits_taken+A.blocked-taken),shots,near);
            for(uint32_t c:seen)std::printf(" %u",unsigned(c));
            std::puts("");right+=seen.count(at.blow);
        }
        say("FOUGHT",*d);REQUIRE(!d->ai.error() && right==7);
        std::printf("DRAGON toxic built %u (9999: it runs)\n",ill);REQUIRE(ill);   // its breath: SpEffect 5262
        const uint32_t souls=p.souls();d->hurt(1e7f,-1);
        REQUIRE(until(*b,20,[&]{return b->script().flag(11100400);}));
        std::printf("REWARD souls=%u\n",unsigned(p.souls()-souls));REQUIRE(p.souls()-souls==5000);
    }
};
} // namespace ds::runtime
int main(int argc,char** argv) {
    using H=ds::runtime::RuntimeInputHarness;
    if(argc<2){std::fprintf(stderr,"usage: %s <DarkSouls3DS dir> [sleep|pair|gwyndolin|priscilla|dragon|bridge|princess|gargoyles]\n",argv[0]);return 2;}
    REQUIRE(ds::gameplay::item_catalog::load((std::string(argv[1])+"/items").c_str())==ds::LoadError::None);
    const auto wants=[&](const char* what){return argc<3 || !std::strcmp(argv[2],what);};
    if(wants("refused"))H::refused(argv[1]);
    if(wants("remains"))H::remains(argv[1]);
    if(wants("dark"))H::dark(argv[1]);
    if(wants("guardians"))H::guardians(argv[1]);
    if(wants("sleep"))H::sleep(argv[1]);
    if(wants("pair"))H::pair(argv[1]);
    if(wants("gwyndolin"))H::gwyndolin(argv[1]);
    if(wants("priscilla"))H::priscilla(argv[1]);
    if(wants("bridge"))H::bridge(argv[1]);
    if(wants("dragon"))H::dragon(argv[1]);
    if(wants("princess"))H::princess(argv[1]);
    if(wants("gargoyles"))H::gargoyles(argv[1]);
    std::puts("ANOR LONDO PASS");
    return 0;
}
