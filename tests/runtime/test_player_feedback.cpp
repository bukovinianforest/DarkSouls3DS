// What players reported on 2027-01-02: the attack out of a roll with the stick held, death in the air, enemies that do not
// hear the player on the first maps, the chests of Firelink and the rim of its well, feet that slide down the stairs,
// enemies that vanish in a fight, and a body
// that floats over the stairs it climbs.
#include "scripted_map_harness.inc"
#include "gameplay/character/fall_landing.h"
#include <map>
#include <utility>
#include <vector>
namespace ds::runtime {
class RuntimeInputHarness {
public:
#include "scripted_map_harness.inc"
    static std::unique_ptr<Boot> knight(const char* root,const char* map) {
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        frames(*b->r,2);return b;
    }
    // The roll's own attack, whatever the stick and the shield do; a roll without an attack still ends in a walk.
    static void roll(const char* root) {
        auto b=knight(root,"m10_02_00_00");auto& r=*b->r;noEnemies(r);
        for(const s16 stick:{s16(0),s16(150)})for(const uint32_t shield:{0u,uint32_t(KEY_L)}) {
            frames(r,1);const auto turn=s16(stick);
            frame(r,KEY_A,0,150);frame(r,0,KEY_A,150);
            int i=0;for(;i<10 && r.player.state()!=CharacterState::Rolling;++i)frame(r,0,0,150);
            REQUIRE(r.player.state()==CharacterState::Rolling);
            for(i=0;i<16;++i)frame(r,0,0,turn,shield);
            REQUIRE(r.player.state()==CharacterState::Rolling);
            frame(r,KEY_R,0,turn,shield);frame(r,0,KEY_R,turn,shield);
            for(i=0;i<60 && r.player.state()!=CharacterState::Acting;++i)frame(r,0,0,turn,shield);
            std::printf("roll attack: stick=%d shield=%d clip=%u after %d frames\n",int(stick),shield!=0,unsigned(r.player.actionClipId()),i);
            REQUIRE(r.player.actionClipId()%1000==900);
            for(i=0;i<120 && r.player.state()!=CharacterState::Idle;++i)frame(r);
        }
        frames(r,1);frame(r,KEY_A,0,150);frame(r,0,KEY_A,150);
        int rolled=0,i=0;for(;i<90;++i){frame(r,0,0,150);if(r.player.state()==CharacterState::Rolling)++rolled;else if(rolled)break;}
        std::printf("roll into a walk: %d frames\n",rolled);REQUIRE(rolled>10 && i<90);
        std::puts("roll: PASS");
    }
    static void airDeath(const char* root) {
        auto b=knight(root,"m10_02_00_00");auto& r=*b->r;noEnemies(r);
        const float floor=r.player.position().y;
        r.player.carry(Vec3(0,14,0));frames(r,.4f);REQUIRE(r.player.health()>0 && r.player.kill());
        int air=0;
        for(;air<90;++air){frame(r);if(r.player.grounded())break;REQUIRE(r.player_animation.request().id==kFallStart || r.player_animation.request().id==kFallLoop);}
        REQUIRE(air>5 && air<90 && std::fabs(r.player.position().y-floor)<.1f);
        frame(r);frame(r);const auto first=r.player_animation.request();frames(r,.5f);const auto later=r.player_animation.request();
        std::printf("dead in the air for %d frames, on the floor clip %u at %.2f then %u at %.2f\n",air,unsigned(first.id),double(first.time),unsigned(later.id),double(later.time));
        REQUIRE(first.id!=kFallLoop && later.id/100==60 && later.time<.6f);
        std::puts("airdeath: PASS");
    }
    // Runs past the back of everybody who has ears.
    static void hearing(const char* root,const char* map) {
        auto b=knight(root,map);auto& r=*b->r;auto& A=r.map_.actors;int ears=0,tried=0,heard=0;
        for(int n=0;n<A.enemy_ai_count;++n) {
            auto& ai=A.enemy_ai[n];if(ai.actor<0)continue;
            Actor& a=A.actors[ai.actor];if(!a.aliveForGameplay() || a.dormant || a.ally())continue;
            const auto* v=sourceNpcVariant(a.progression_key);const auto* ear=v?listener(v->think):nullptr;if(!ear || !ear->action)continue;
            ++ears;CharTransform t;if(!A.world.getTransform(a.ch,&t))continue;
            const Vec3 back=-Vec3(std::sin(ai.yaw),0,std::cos(ai.yaw));
            if(!tryPlace(r,t.position+back*5.5f,-back) || std::fabs(r.player.position().y-t.position.y)>1)continue;
            r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
            if(ai.controller.state()!=HollowAiState::Idle)continue;
            ++tried;bool h=false;
            for(int i=0;i<24 && !h;++i){r.player.heal(1e4f);frame(r,i?0:KEY_A,0,150,KEY_A);h=ai.heard_left>0;if(i>18 && !h)break;}
            heard+=h;
            if(tried==12)break;
        }
        std::printf("hearing %s: %d with ears, %d tried, %d heard\n",map,ears,tried,heard);
        REQUIRE(tried>0 && heard*4>=tried*3);
    }
    static void chests(const char* root,const char* map) {
        auto b=knight(root,map);auto& r=*b->r;noEnemies(r);auto& A=r.map_.actors;auto& p=b->persistent.progression;int opened=0,all=0;
        for(uint32_t i=0;i<A.doors.count();++i) {
            const auto h=A.doors.handle(int(i));const auto* o=WorldObjectPolicy::object(world_maps::id(r.cfg.map),A.world.name(h));
            const auto* c=o?ChestLifecycle::source(o->map,o->entity):nullptr;if(!c)continue;++all;
            CharTransform t;REQUIRE(A.world.getTransform(h,&t));
            DoorAction act;const bool has=A.doors.action(int(i),&act);
            std::printf("chest %u part=%s at (%.2f %.2f %.2f) action=%d stand=(%.2f %.2f %.2f) facing=(%.2f %.2f)\n",unsigned(c->entity),A.world.name(h),
                t.position.x,t.position.y,t.position.z,has,act.stand.x,act.stand.y,act.stand.z,act.facing.x,act.facing.z);
            int ok=0,hints=0,tries=0;
            // as a player comes to it: walking at its front from a few sides
            for(float side:{0.f,-.4f,.4f})for(float off:{2.3f,2.8f}) {
                if(p.flag(c->opened_flag) && hints)break;
                const Vec3 f=normalize(Vec3(act.facing.x,0,act.facing.z)),s(-f.z,0,f.x);++tries;
                if(!tryPlace(r,act.stand-f*(off-1)+s*side,f)){std::printf("  no floor side=%.1f\n",double(side));continue;}
                r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
                const Vec3 start=r.player.position();
                for(int k=0;k<40 && A.door_hint!=int(i);++k)frame(r,0,0,150);
                frames(r,.3f);const bool hint=A.door_hint==int(i);hints+=hint;
                const Vec3 at=r.player.position();
                frame(r,KEY_B);frame(r,0,KEY_B);frames(r,2);
                std::printf("  side=%.1f off=%.1f from (%.2f %.2f %.2f) at (%.2f %.2f %.2f) yaw %.2f hint=%d open=%d\n",double(side),double(off-1),start.x,start.y,start.z,at.x,at.y,at.z,double(r.player.yaw()),hint,p.flag(c->opened_flag));
                ok+=p.flag(c->opened_flag);
            }
            opened+=ok>0;
        }
        std::printf("chests %s: %d of %d opened\n",map,opened,all);REQUIRE(all && opened==all);std::puts("chests: PASS");
    }
    // A graveyard skeleton seen from a floor of another room, on the way up to the bonfire.
    static void rooms(const char* root) {
        auto b=knight(root,"m10_02_00_00");auto& r=*b->r;auto& A=r.map_.actors;constexpr int32_t kSkeleton=1020203;
        r.use_groups=true;   // what the session setup does; the harness boots without it
        noEnemies(r,kSkeleton);Actor& a=actor(*b,kSkeleton);const int i=int(&a-A.actors);const Vec3 home=a.home;
        const Vec3 floor(-45.5f,-56,-92);const Vec3 way=normalize(Vec3(home.x-floor.x,0,home.z-floor.z));
        place(r,floor,way);r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
        updateActorResidency(&A,&r.renderer,r.player.position(),true);   // as the placement of a player does
        REQUIRE(!a.dormant && A.world.valid(a.ch));
        const auto put=[&](const Vec3& p){CharTransform t;REQUIRE(A.world.getTransform(a.ch,&t));t.position=p;A.world.setTransform(a.ch,t);A.combat.setPosition(a.combat,p);};
        const auto seen=[&](const char* when,float react) {
            const Vec3 at=actorFeet(&A,i);a.react=react;frame(r);
            const uint32_t* g=A.models[a.model].data.instances[a.instance].draw_groups;
            REQUIRE(A.use_view_groups && (g[0]|g[1]|g[2]|g[3]));
            REQUIRE(!((g[0]&A.view_groups[0])|(g[1]&A.view_groups[1])|(g[2]&A.view_groups[2])|(g[3]&A.view_groups[3])));
            const bool drawn=A.world.onScreen(a.ch),locks=actorActive(&A,i);
            std::printf("rooms: %-16s %.1f m from home, %.1f m from the player: drawn=%d lockable=%d\n",when,double(length(at-home)),
                double(length(at-r.player.position())),drawn,locks);
            REQUIRE(drawn==locks);return drawn;
        };
        frames(r,.5f);
        REQUIRE(!seen("quiet at home",0));
        put(home-way*4.f);REQUIRE(seen("off its place",0));
        put(home);REQUIRE(!seen("back and quiet",0));
        REQUIRE(seen("struck at home",1));   // a hit reaction: it fights where it stands
        put(home);REQUIRE(seen("still after it",0));   // the blow has roused it
        A.enemy_ai[enemyAiForActor(&A,i)].controller.reset(home);
        REQUIRE(!seen("quiet again",0));
        std::puts("rooms: PASS");
    }
    // Holes with a rim around the bonfire (the well), and what a walk straight at each does.
    static void well(const char* root) {
        auto b=knight(root,"m10_02_00_00");auto& r=*b->r;noEnemies(r);const Vec3 home=r.player.position();const auto& w=r.gameplayCollision();
        int fell=0,found=0;Vec3 last(1e9f,0,0);
        for(float x=-45;x<=45;x+=.5f)for(float z=-45;z<=45;z+=.5f) {
            const Vec3 at=home+Vec3(x,0,z);SurfaceHit in,out;
            if(length(at-last)<4)continue;
            const auto ground=[&](const Vec3& p,SurfaceHit* h){return w.ground(p+Vec3(0,6,0),60,h);};
            if(!ground(at,&in))continue;
            float low=1e9f,high=-1e9f,rim=-1e9f;int around=0;
            for(int k=0;k<12;++k){const Vec3 d(std::cos(k*.5236f),0,std::sin(k*.5236f));
                if(!ground(at+d*3.f,&out))continue;++around;low=std::fmin(low,out.point.y);high=std::fmax(high,out.point.y);
                for(float q=.5f;q<2.6f;q+=.1f)if(ground(at+d*q,&out))rim=std::fmax(rim,out.point.y);}
            if(around<12 || high-low>1.2f || low-in.point.y<2.5f)continue;
            ++found;last=at;
            std::printf("hole at (%.2f %.2f) bottom %.2f around %.2f..%.2f rim %.2f (%.2f above)\n",at.x,at.z,in.point.y,low,high,rim,rim-low);
            for(int k=0;k<24;++k) {
                const Vec3 d(std::cos(k*.2618f),0,std::sin(k*.2618f));SurfaceHit h;if(!ground(at+d*3.2f,&h) || !tryPlace(r,h.point,-d))continue;
                r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());const float from=r.player.position().y;float top=from,bottom=from;
                for(int i=0;i<90 && r.player.health()>0;++i){frame(r,0,0,150);top=std::fmax(top,r.player.position().y);bottom=std::fmin(bottom,r.player.position().y);}
                const bool in_well=bottom<from-2;fell+=in_well;
                std::printf("  from %d: climbed %.2f, %s\n",k*15,top-from,in_well?"FELL IN":"stays out");
                REQUIRE(r.player.health()>0);   // a fatal fall is a failure as well, and leaves nobody for the next side
            }
        }
        std::printf("holes %d, falls %d\n",found,fell);REQUIRE(found && !fell);std::puts("well: PASS");
    }
    // Walks about; the greatest jump of the drawn body against the capsule's within one tick of 1/60 s, and the risers met.
    static void steps(const char* root,const char* map) {
        auto b=knight(root,map);auto& r=*b->r;noEnemies(r);const Vec3 home=r.player.position();
        float capsule=0,drawn=0,far=0;std::map<int,int> risers;
        for(int k=0;k<24;++k) {
            const Vec3 d(std::cos(k*.2618f),0,std::sin(k*.2618f));if(!tryPlace(r,home,d))continue;
            r.follow.reset(r.player.position(),r.player.yaw(),&r.cameraCollision());
            for(int i=0;i<240;++i) {
                PlayerInput in;const Vec3 f=forwardFromAngles(0,0);in.move_z=dot(d,f);in.move_x=dot(d,cross(f,Vec3(0,1,0)));
                const Vec3 p=r.player.position(),q=r.player.drawnFeet();const bool g=r.player.grounded();
                r.player.update(in,0,1.f/60,&r.gameplayCollision());if(!g || !r.player.grounded())continue;
                const float a=std::fabs(r.player.position().y-p.y);capsule=std::fmax(capsule,a);
                drawn=std::fmax(drawn,std::fabs(r.player.drawnFeet().y-q.y));far=std::fmax(far,std::fabs(r.player.drawnFeet().y-r.player.position().y));
                if(a>.05f)++risers[int(a*50)];
            }
        }
        std::printf("steps %s: one tick moves the capsule by %.3f m, the drawn body by %.3f m, apart by %.3f m at most\n",map,double(capsule),double(drawn),double(far));
        for(const auto& e:risers)std::printf("  riser %.2f m: %d\n",e.first/50.,e.second);
        REQUIRE(drawn<=.7f*capsule && far<=r.player.settings().step_down+.001f);std::puts("steps: PASS");
    }
    // Straight flights of stairs: the middle of the ramp along them, the way up, from the middle to an end and to a side, rise over run.
    struct Flight { const char* map;const char* part;Vec3 middle;float up_x,up_z,half,wide,steep; };
    // The player's collision, counting what it is asked.
    struct Counted final : WorldCollision {
        const WorldCollision& world;mutable int asked=0;
        explicit Counted(const WorldCollision& w):world(w){}
        bool valid() const override { return world.valid(); }
        bool raycast(const Vec3& o,const Vec3& d,float l,SurfaceHit* h) const override { ++asked;return world.raycast(o,d,l,h); }
        int resolveCapsule(Vec3* f,float r,float h) const override { ++asked;return world.resolveCapsule(f,r,h); }
        bool groundSupport(const Vec3& o,float l,float r,SurfaceHit* h) const override { ++asked;return world.groundSupport(o,l,r,h); }
        void prepare(const Vec3& lo,const Vec3& hi) const override { world.prepare(lo,hi); }
    };
    // An endless even floor: there a copy of the player goes exactly as far as it asks to.
    struct Even final : WorldCollision {
        float y=0;
        bool valid() const override { return true; }
        bool raycast(const Vec3& o,const Vec3& d,float l,SurfaceHit* h) const override {
            if(!(d.y<0) || o.y<y || (o.y-y)/-d.y>l)return false;
            const float t=(o.y-y)/-d.y;*h={t,o+d*t,Vec3(0,1,0),0};return true;
        }
        int resolveCapsule(Vec3* f,float,float) const override { if(f->y>=y)return 0;f->y=y;return 1; }
    };
    // Whoever stops on an edge that cannot hold the capsule slides off it: .02 m a tick and what rounding adds, and all in all from
    // the steepest hold (.75 of the radius of .32 m) to the foot of the ledge, .08 m, and what rounding adds.
    static constexpr float kSlip=.025f,kHop=.09f;
    // Up and down real stairs: the floor takes the player no further than the player walks, and whoever stands stays.
    static void slopes(const char* root,const char* map) {
        static constexpr Flight kFlights[]={
            {"m18_01_00_00","h0070B1",Vec3(-7.90f,205.04f,-6.02f),0,1,4.8f,1.35f,.7f},
            {"m18_01_00_00","h0070B1",Vec3(27.44f,198.66f,-19.56f),-1,0,4.8f,1.6f,.65f},
            {"m10_02_00_00","h0028B2",Vec3(-20.08f,-36.52f,-12.35f),-.848f,.530f,4.5f,.7f,.62f},
            {"m10_00_00_00","h0103B0",Vec3(-147.31f,-85.37f,26.03f),1,0,5.9f,3,.7f},
            {"m10_00_00_00","h0070B0",Vec3(-183.01f,-91.69f,15.89f),-1,0,3.3f,1.1f,.65f},
            {"m10_00_00_00","h0051B0",Vec3(-146.63f,-84.64f,18.02f),1,0,6.8f,.8f,.51f}};
        struct Gait { const char* name;float stick;bool guard,run; };
        static constexpr Gait kGaits[]={{"walk",.6f,false,false},{"guard",.6f,true,false},{"run",1,false,false},{"sprint",1,false,true}};
        auto b=knight(root,map);auto& r=*b->r;noEnemies(r);auto& p=r.player;const Counted w(r.gameplayCollision());
        int flights=0,wrong=0,most=0;float deep=0;
        const auto over=[&]{SurfaceHit h;return w.world.ground(p.position()+Vec3(0,.05f,0),2,&h)?p.drawnFeet().y-h.point.y:1e9f;};   // the drawn body over the floor under its centre
        for(const auto& f:kFlights) {
            if(std::strcmp(f.map,map))continue;
            ++flights;const Vec3 up(f.up_x,0,f.up_z),side(-up.z,0,up.x);
            for(const float angle:{0.f,.7854f,1.5708f})for(const auto& g:kGaits)for(const int hertz:{30,60})for(const float way:{1.f,-1.f}) {
                if(angle>0 && f.wide<1)continue;
                const float reach=std::fmin(f.wide-.35f,1.5f),back=way*std::cos(angle)*(f.half-.8f);
                const Vec3 d=up*(way*std::cos(angle))+side*std::sin(angle);SurfaceHit floor;
                REQUIRE(w.ground(f.middle-up*back-side*(std::sin(angle)*(reach-.1f))+Vec3(0,1-back*f.steep,0),2,&floor) && tryPlace(r,floor.point,d));p.heal(1e4f);
                PlayerInput in;const Vec3 north=forwardFromAngles(0,0);in.move_z=dot(d,north)*g.stick;in.move_x=dot(d,cross(north,Vec3(0,1,0)))*g.stick;
                in.guard=g.guard;in.run=g.run;
                float asked=0,along=0,sideways=0,worst=0,hover=0,jump=0;int ticks=0;const float began=p.position().y;
                const auto depth=[&]{Vec3 out=p.position();w.world.resolveCapsule(&out,p.settings().radius,p.settings().height);return length(out-p.position());};
                for(;ticks<600 && std::fabs(dot(p.position()-f.middle,up))<f.half-.5f && std::fabs(dot(p.position()-f.middle,side))<reach;++ticks) {
                    CharacterController twin=p;Even even;const Vec3 at=p.position();even.y=at.y;
                    twin.update(in,0,1.f/float(hertz),&even);w.asked=0;const float body=p.drawnFeet().y;p.update(in,0,1.f/float(hertz),&w);
                    if(!p.grounded())break;
                    hover+=over();jump=std::fmax(jump,std::fabs(p.drawnFeet().y-body));
                    const float wish=dot(twin.position()-at,d),got=dot(p.position()-at,d);
                    asked+=wish;along+=got;worst=std::fmax(worst,got-wish);most=std::max(most,w.asked);deep=std::fmax(deep,depth());
                    sideways+=dot(p.position()-at,Vec3(-d.z,0,d.x));
                }
                const float time=float(ticks)*std::fmin(1.f/float(hertz),1.f/60);const float high=p.position().y-began;
                // and stands where it stops
                const Vec3 stop=p.position();float settle=0,slip=0;
                for(int i=0;i<15;++i) {
                    const Vec3 at=p.position();const float body=p.drawnFeet().y;p.update({},0,1.f/60,&w);
                    settle=std::fmax(settle,std::fabs(p.drawnFeet().y-body));slip=std::fmax(slip,std::hypot(p.position().x-at.x,p.position().z-at.z));
                }
                const Vec3 stood=p.position();for(int i=0;i<105;++i)p.update({},0,1.f/60,&w);
                const float hop=std::hypot(stood.x-stop.x,stood.z-stop.z),creep=length(p.position()-stood);
                // The drawn body is on the steps, not over them; at a run it may trail a little, one riser takes it longer than one tread.
                const bool walks=g.stick<1,level=std::fabs(hover/float(ticks))<(walks?.07f:.15f) && std::fabs(over())<.03f && std::fmax(jump,settle)<=(walks?.08f:.13f);
                const bool good=p.grounded() && ticks>5 && along<=asked*1.02f && (angle>0 || along>=asked*.97f) && worst<.035f && creep<.001f && slip<=kSlip && hop<=kHop && level;wrong+=!good;
                std::printf("slope %s %s %2.0f deg %-4s %2d Hz %-6s: %3d ticks, asked %.2f m/s, went %.2f m/s, aside %+.2f m, %+.2f m high, worst tick %+.3f m, stop %.3f m (%.3f m a tick), then %.3f m, drawn %+.3f m over the floor, moves %.3f m, stopping %.3f m, stands %+.3f m%s\n",
                    map,f.part,double(angle*57.3f),way>0?"up":"down",hertz,g.name,ticks,double(asked/time),double(along/time),double(sideways),double(high),double(worst),double(hop),double(slip),double(creep),double(hover/float(ticks)),double(jump),double(settle),double(over()),good?"":"  WRONG");
            }
        }
        std::printf("slopes %s: %d flights, %d wrong, at most %d questions in a tick, %.4f m inside a surface\n",map,flights,wrong,most,double(deep));
        REQUIRE(flights && !wrong && deep<.001f);std::puts("slopes: PASS");
    }
    // A floor of triangles: a profile of x and height, 12 m wide.
    struct Profile {
        std::vector<float> vertices;std::vector<dsf::CollTriangle> triangles;std::vector<uint32_t> indices;uint32_t offsets[2]{};
        dsf::CollisionInfo info{};CollisionData data;CollisionWorld engine;CollisionQuery query;EngineWorldCollision world;
        explicit Profile(const std::vector<std::pair<float,float>>& line) {
            for(size_t i=0;i+1<line.size();++i) {
                const uint32_t n=uint32_t(vertices.size()/3);
                for(const int k:{0,1,3,2}){const auto& v=line[i+size_t(k>1)];vertices.insert(vertices.end(),{v.first,v.second,k%2?6.f:-6.f});}
                triangles.push_back({{n,n+1,n+2},0,0,1});triangles.push_back({{n,n+2,n+3},0,0,1});
            }
            info.grid_origin[0]=info.grid_origin[1]=-100;info.grid_cell=200;info.grid_nx=info.grid_nz=1;
            for(uint32_t i=0;i<triangles.size();++i)indices.push_back(i);
            offsets[1]=uint32_t(indices.size());
            data.info=&info;data.vertices=vertices.data();data.vertex_count=uint32_t(vertices.size()/3);data.triangles=triangles.data();data.triangle_count=uint32_t(triangles.size());
            data.grid_indices=indices.data();data.grid_index_count=uint32_t(indices.size());data.grid_offsets=offsets;
            REQUIRE(engine.init(&data) && query.init(&engine) && world.bind(&query));
        }
        ~Profile(){engine.shutdown();}
        Profile(const Profile&)=delete;Profile& operator=(const Profile&)=delete;
        float under(const Vec3& p) const { SurfaceHit h;return world.ground(p+Vec3(0,.05f,0),9,&h)?h.point.y:-1e9f; }
    };
    static PlayerInput towards(float x,float stick,bool run=false) {
        PlayerInput in;const Vec3 north=forwardFromAngles(0,0);in.move_z=x*north.x*stick;in.move_x=x*cross(north,Vec3(0,1,0)).x*stick;in.run=run;return in;
    }
    // Where the body is drawn against the floor under its centre: ramps, kerbs, gaps, ledges, landings, a ladder, a resin's glow.
    static void drawn(const char* root) {
        auto b=knight(root,"m10_02_00_00");auto& r=*b->r;noEnemies(r);frames(r,.5f);auto& p=r.player;int wrong=0;
        const auto check=[&](const char* what,bool good,const char* unit,float a,float c){std::printf("%-44s %s %.3f, %.3f%s\n",what,unit,double(a),double(c),good?"":"  WRONG");wrong+=!good;};
        const auto start=[&](const Profile& w,float x){p.setStart(Vec3(x,w.under(Vec3(x,5,0)),0),0,&w.world);REQUIRE(p.grounded());for(int i=0;i<30;++i)p.update({},0,1.f/60,&w.world);p.heal(1e4f);};
        char name[96];
        // The glow of a resin is where the blade is drawn, also when the body is not drawn at the capsule.
        {
            const uint32_t weapon=b->persistent.progression.weapon();REQUIRE(b->persistent.player_.effects().coat(310,weapon,0));
            const Profile w({{-8,0},{0,0},{0,.25f},{20,.25f}});start(w,-1);const auto at=r.playerCoatingFrame();REQUIRE(at.count);
            const float stood=at.points[0].y-p.drawnFeet().y;float off=0,apart=0;
            for(int i=0;i<120;++i) {
                p.update(towards(1,.6f),0,1.f/60,&w.world);const auto now=r.playerCoatingFrame();REQUIRE(now.count==at.count);
                off=std::fmax(off,std::fabs(now.points[0].y-p.drawnFeet().y-stood));apart=std::fmax(apart,std::fabs(p.drawnFeet().y-p.position().y));
            }
            check("resin over a kerb",off<.001f && apart>.1f,"glow off the blade, body off the capsule",off,apart);
        }
        // Even ramps: on the ramp all the time, also through a stop and a turn, and no step beyond what the ramp climbs.
        for(const float grade:{.3f,.5f,.7f})for(const float way:{1.f,-1.f})for(const float stick:{.6f,1.f}) {
            const Profile w({{-30,-30*grade},{30,30*grade}});start(w,-5*way);float off=0,jump=0;
            for(int i=0;i<240;++i) {
                const Vec3 from=p.position();const float body=p.drawnFeet().y;
                p.update(i<90?towards(way,stick):i<120?PlayerInput():i<180?towards(-way,stick):towards(way,stick),0,1.f/60,&w.world);REQUIRE(p.grounded());
                const float floor=w.under(p.position());off=std::fmax(off,std::fabs(p.drawnFeet().y-floor));
                jump=std::fmax(jump,std::fabs(p.drawnFeet().y-body)-grade*std::fabs(p.position().x-from.x));
            }
            std::snprintf(name,sizeof(name),"ramp %.1f %s, stick %.1f",double(grade),way>0?"up":"down",double(stick));check(name,off<.03f && jump<.02f,"off the ramp, step beyond it",off,jump);
        }
        // A kerb, a gap narrower than the body, a ledge: the body never jumps, and is on the floor soon after the edge.
        struct Shape { const char* name;std::vector<std::pair<float,float>> line; };
        const Shape shapes[]={{"kerb 0.15",{{-8,0},{0,0},{0,.15f},{9,.15f}}},{"kerb 0.28",{{-8,0},{0,0},{0,.28f},{9,.28f}}},
            {"gap 0.1 wide",{{-8,0},{0,0},{0,-.3f},{.1f,-.3f},{.1f,0},{9,0}}},{"gap 0.3 wide",{{-8,0},{0,0},{0,-.3f},{.3f,-.3f},{.3f,0},{9,0}}},
            {"ledge 0.30",{{-8,.3f},{0,.3f},{0,0},{9,0}}},{"ledge 0.34",{{-8,.34f},{0,.34f},{0,0},{9,0}}},{"ledge 0.38",{{-8,.38f},{0,.38f},{0,0},{9,0}}}};
        for(const auto& s:shapes)for(const float way:{1.f,-1.f})for(const float stick:{.2f,.6f,1.f}) {
            if(way<0 && s.name[0]=='l')continue;     // too high to climb
            const Profile w(s.line);start(w,-.6f*way);float jump=0,push=0,late=0;int beyond=0;
            for(int i=0;i<600 && p.position().x*way<1.2f;++i) {
                const Vec3 from=p.position();const float body=p.drawnFeet().y;
                p.update(towards(way,stick),0,1.f/60,&w.world);REQUIRE(p.grounded());
                jump=std::fmax(jump,std::fabs(p.drawnFeet().y-body));
                push=std::fmax(push,std::fabs(p.position().x-from.x));
                beyond+=p.position().x*way>0;
                if(s.name[0]=='g')late=std::fmax(late,-p.drawnFeet().y);else if(beyond>20)late=std::fmax(late,std::fabs(p.drawnFeet().y-w.under(p.position())));
            }
            REQUIRE(p.position().x*way>=1.2f);
            std::snprintf(name,sizeof(name),"%s %s, stick %.1f",s.name,way>0?"on":"back",double(stick));
            const float most=s.name[0]=='g'?.05f:.03f;
            check(name,jump<=.08f && push<.075f && late<most,"tick up or down, tick ahead",jump,push);if(late>=most)std::printf("  still %.3f m off the floor\n",double(late));
        }
        // Over a slit the capsule stands on both rims, and so does the body: crossing it eastwards at any angle, stopped over it at every second
        // tick of the way, and walking off along it from the middle. Nobody is thrown out of it either (westwards, at 15 to 45 degrees over 0.25 m and more, the capsule still can be).
        const auto heading=[](float degrees,float stick){const float a=degrees/57.29578f;const PlayerInput on=towards(1,stick);PlayerInput in;
            in.move_x=on.move_x*std::sin(a)+on.move_z*std::cos(a);in.move_z=on.move_z*std::sin(a)-on.move_x*std::cos(a);return in;};
        for(const float wide:{.06f,.1f,.2f,.25f,.3f})for(const float deep:{.15f,.3f,.38f,.6f}) {
            const Profile w({{-8,0},{0,0},{0,-deep},{wide,-deep},{wide,0},{9,0}});float low=0,thrown=0;
            const auto tick=[&](const PlayerInput& in,float stick){const Vec3 from=p.position();p.update(in,0,1.f/60,&w.world);REQUIRE(p.grounded());
                low=std::fmin(low,p.drawnFeet().y);thrown=std::fmax(thrown,std::hypot(p.position().x-from.x,p.position().z-from.z)-stick*.075f);};
            for(const float angle:{90.f,60.f,45.f,30.f})for(const float stick:{.2f,.6f,1.f}) {
                const PlayerInput in=heading(angle,stick);start(w,-.1f);
                for(int i=0;i<900 && p.position().x<wide+.1f;++i) {
                    tick(in,stick);
                    if(i%2 || p.position().x<0)continue;
                    const CharacterController on=p;for(int k=0;k<30;++k)tick({},0);
                    p=on;
                }
            }
            const float crossing=low;low=0;
            start(w,-.4f);for(int i=0;i<900 && p.position().x<wide*.5f-.003f;++i)tick(towards(1,.2f),.2f);
            for(int i=0;i<60;++i)tick(heading(0,.6f),.6f);
            REQUIRE(p.position().x>0 && p.position().x<wide);
            p.setStart(Vec3(wide*.5f,0,0),0,&w.world);low=std::fmin(low,p.drawnFeet().y);   // may move the capsule aside, out of the slit
            for(int i=0;i<30;++i)tick({},0);
            std::snprintf(name,sizeof(name),"slit %.2f wide %.2f deep",double(wide),double(deep));
            check(name,std::fmin(crossing,low)>=-.05f && thrown<=.025f,"lowest crossing, along",crossing,low);if(thrown>.025f)std::printf("  thrown %.3f m in a tick\n",double(thrown));
        }
        // Beside a plain step there is no slit: whoever is put down there, lands there or stops there stands on the floor under him.
        for(const float high:{.08f,.15f,.25f,.38f}) {
            const Profile w({{-8,high},{0,high},{0,0},{9,0}});float off[3]{};
            for(int mode=0;mode<3;++mode)for(float x=.005f;x<.34f;x+=.01f) {
                p.setStart(mode<2?Vec3(x,mode?high+2.2f:0,0):Vec3(-.1f,high,0),0,&w.world);p.heal(1e4f);
                if(mode==2)for(int i=0;i<300 && p.position().x<x;++i)p.update(towards(1,.2f),0,1.f/60,&w.world);
                for(int i=0;i<120;++i)p.update({},0,1.f/60,&w.world);
                REQUIRE(p.grounded());off[mode]=std::fmax(off[mode],std::fabs(p.drawnFeet().y-w.under(p.position())));
            }
            std::snprintf(name,sizeof(name),"beside a step of %.2f",double(high));
            check(name,off[0]<.01f && off[1]<.01f && off[2]<.01f,"put down, landed",off[0],off[1]);if(off[2]>=.01f)std::printf("  still %.3f m off the floor after a stop\n",double(off[2]));
        }
        // Off a ledge, and then no longer straight on: at every tick past the edge the stick is let go, turned aside or back, or the
        // player rolls. He goes as far as he would on an even floor and slides off what cannot hold him; nothing holds him in the air.
        // The body follows a ledge of .40 m, the highest it steps down, by .085 m in the first tick.
        for(const float high:{.3f,.34f,.38f,.4f})for(const float stick:{.2f,.6f,1.f})for(int mode=0;mode<4;++mode) {
            const Profile w({{-8,high},{0,high},{0,0},{9,0}});float thrown=0,jump=0,hangs=0,creep=0;
            start(w,-.05f);for(int i=0;i<300 && p.position().x<=0;++i)p.update(towards(1,stick),0,1.f/60,&w.world);
            const CharacterController past=p;
            for(int cut=0;cut<120;++cut) {
                p=past;for(int i=0;i<cut;++i)p.update(towards(1,stick),0,1.f/60,&w.world);
                if(p.position().x>.4f)break;
                for(int i=0;i<60;++i) {
                    PlayerInput in=towards(1,stick);if(mode==1)std::swap(in.move_x,in.move_z);else if(mode==2)in=towards(-1,stick);else {in={};in.roll=mode==3 && !i;}
                    CharacterController twin=p;Even even;const Vec3 from=p.position();const float body=p.drawnFeet().y;even.y=from.y;
                    twin.update(in,0,1.f/60,&even);p.update(in,0,1.f/60,&w.world);REQUIRE(p.grounded());
                    const Vec3 off=p.position()-twin.position(),went=p.position()-from;
                    thrown=std::fmax(thrown,std::hypot(std::fmin(std::fabs(off.x),std::fabs(went.x)),std::fmin(std::fabs(off.z),std::fabs(went.z))));   // held back is not thrown
                    jump=std::fmax(jump,std::fabs(p.drawnFeet().y-body));if(i>=50 && mode==0)creep=std::fmax(creep,length(p.position()-from));
                }
                Vec3 under=p.position()-Vec3(0,.2f,0);if(!w.world.resolveCapsule(&under,p.settings().radius,p.settings().height))++hangs;
            }
            static const char* const kModes[]={"let go","aside","back","roll"};
            std::snprintf(name,sizeof(name),"ledge %.2f stick %.1f, %s",double(high),double(stick),kModes[mode]);
            check(name,thrown<=.025f && !hangs && creep<.001f && jump<=(mode==3?.13f:.09f),"thrown in a tick, drawn step",thrown,jump);if(hangs>0)std::printf("  hangs %.0f times\n",double(hangs));
        }
        // Into and out of the air the body keeps its place on the capsule.
        for(const float deep:{.1f,.2f})for(const float drop:{1.f,3.f}) {
            const Profile w({{-8,0},{0,0},{0,-deep},{.3f,-deep},{.3f,0},{9,0}});p.setStart(Vec3(.15f,drop,0),0,&w.world);float jump=0;bool landed=false;
            for(int i=0;i<120;++i) {
                const float from=p.drawnFeet().y-p.position().y;const bool g=p.grounded();p.update({},0,1.f/60,&w.world);
                if(!g || !p.grounded())jump=std::fmax(jump,std::fabs(p.drawnFeet().y-p.position().y-from));
                landed=p.grounded();
            }
            std::snprintf(name,sizeof(name),"landing from %.0f m over a gap %.1f deep",double(drop),double(deep));check(name,landed && jump<=.08f && std::fabs(p.drawnFeet().y)<=.05f,"off the capsule in a tick, off the rims at last",jump,p.drawnFeet().y);p.heal(1e4f);
        }
        {
            const Profile w({{-8,0},{0,0},{0,-.25f},{.25f,-.25f},{.25f,-3},{9,-3}});start(w,-.6f);float jump=0,apart=0;
            for(int i=0;i<300 && p.grounded();++i) {
                const float from=p.drawnFeet().y-p.position().y;apart=std::fmax(apart,std::fabs(from));p.update(towards(1,.6f),0,1.f/60,&w.world);
                if(!p.grounded())jump=std::fabs(p.drawnFeet().y-p.position().y-from);
            }
            check("off a shelf and down",!p.grounded() && apart>.1f && jump<=.08f,"off the capsule before, in the tick of the fall",apart,jump);
        }
        // On a ladder right after a kerb: the offset goes within the first rungs, without a jump.
        {
            const Profile w({{-8,0},{0,0},{0,.28f},{9,.28f}});start(w,-1);for(int i=0;i<300 && p.position().y<.1f;++i)p.update(towards(1,.6f),0,1.f/60,&w.world);
            CharacterController::LadderSpec ladder;ladder.foot=Vec3(p.position().x+.42f,.28f,0);ladder.facing=Vec3(1,0,0);ladder.top=5.28f;
            float before=p.drawnFeet().y-p.position().y;const float first=before;REQUIRE(std::fabs(before)>.1f && p.startClimb(ladder,false));float jump=std::fabs(p.drawnFeet().y-p.position().y-before);
            for(int i=0;i<30;++i){before=p.drawnFeet().y-p.position().y;p.update({},0,1.f/60,&w.world);jump=std::fmax(jump,std::fabs(p.drawnFeet().y-p.position().y-before));}
            REQUIRE(p.state()==CharacterState::Climbing);const float left=p.drawnFeet().y-p.position().y;
            check("ladder after a kerb",std::fabs(left)<.005f && jump<=.08f,"offset at first, after half a second",first,left);
        }
        std::printf("drawn: %d wrong\n",wrong);REQUIRE(!wrong);std::puts("drawn: PASS");
    }
};
}
int main(int argc,char** argv) {
    if(argc<3){std::fprintf(stderr,"usage: %s <DarkSouls3DS dir> roll|airdeath|hearing <map>|chests <map>|well|steps <map>|slopes <map>|rooms|drawn\n",argv[0]);return 2;}
    if(ds::gameplay::item_catalog::load((std::string(argv[1])+"/items").c_str())!=ds::LoadError::None){std::fprintf(stderr,"no item catalogue\n");return 2;}
    using H=ds::runtime::RuntimeInputHarness;
    if(!std::strcmp(argv[2],"roll"))H::roll(argv[1]);
    else if(!std::strcmp(argv[2],"airdeath"))H::airDeath(argv[1]);
    else if(!std::strcmp(argv[2],"hearing") && argc==4)H::hearing(argv[1],argv[3]);
    else if(!std::strcmp(argv[2],"chests") && argc==4)H::chests(argv[1],argv[3]);
    else if(!std::strcmp(argv[2],"well"))H::well(argv[1]);
    else if(!std::strcmp(argv[2],"rooms"))H::rooms(argv[1]);
    else if(!std::strcmp(argv[2],"steps") && argc==4)H::steps(argv[1],argv[3]);
    else if(!std::strcmp(argv[2],"slopes") && argc==4)H::slopes(argv[1],argv[3]);
    else if(!std::strcmp(argv[2],"drawn"))H::drawn(argv[1]);
    else return 2;
}
