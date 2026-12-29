// Sen's Fortress on the production load, script, combat and frame paths, at 30 frames a second (HOST fixture):
//   fortress_runtime_tests <DarkSouls3DS dir>
// Its pendulums, rolling balls, arrow plates and the giant's bombs come from the map's event script and objects.
// Placements are fixtures; nothing here is console or original-game evidence.
#include "scripted_map_harness.inc"
#include "gameplay/combat/npc_projectiles.h"
namespace ds::runtime {
class RuntimeInputHarness {
#include "scripted_map_harness.inc"
    static constexpr const char* kFortress="m15_00_00_00";
    static std::unique_ptr<Boot> visit(const char* root) {
        return boot(root,kFortress,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
    }
public:
    static void refused(const char* root) { refusedStarts(root,kFortress,1); }   // an invasion
    // Each blade swings through its walk, hurts whoever stands there once in its interval, and a roll does not help.
    static void pendulums(const char* root) {
        auto b=visit(root);auto& r=*b->r;noEnemies(r);
        int walks=0,hit[2]={};
        for(int32_t e=1501850;e<=1501866;++e) {
            const auto& o=b->script().data().objects[uint32_t(row(*b,e))];
            r.player.setStart(Vec3(o.position[0],o.position[1],o.position[2]),0,nullptr);
            Vec3 lo(1e9f,1e9f,1e9f),hi(-1e9f,-1e9f,-1e9f),lowest(0,1e9f,0);
            for(int i=0;i<150;++i) {
                r.player.setStart(Vec3(o.position[0],o.position[1]+30,o.position[2]),0,nullptr);
                frame(r);const Vec3 p=objectPoint(*b,e,101);
                lo=vmin(lo,p);hi=vmax(hi,p);if(p.y<lowest.y)lowest=p;
            }
            REQUIRE(hi.x-lo.x+hi.z-lo.z>13 && hi.y-lo.y>2);
            const Vec3 middle(o.position[0],o.position[1]-10,o.position[2]);const float under=floorUnder(*b,middle,6);
            if(under<-1e8f || !tryPlace(r,Vec3(middle.x,under,middle.z),Vec3(0,0,-1))){std::printf("PENDULUM %ld over no floor\n",long(e));continue;}
            ++walks;
            // Standing in its way, then rolling through it again and again: neither helps.
            for(int pass=0;pass<2;++pass) {
                int hits=0,rolled=0;float least=1e9f,taken=0;
                for(int i=0;i<30*10;++i) {
                    r.player.heal(1e6f);r.player.setStart(Vec3(middle.x,under+.05f,middle.z),0,&r.gameplayCollision());
                    const float before=r.player.health();
                    if(!pass)frame(r);
                    else {frame(r,i%24==0?KEY_A:0,i%24==1?KEY_A:0,150);rolled+=r.player.invulnerable();}
                    if(r.player.health()<before){++hits;taken=before-r.player.health();}
                    least=std::fmin(least,length(objectPoint(*b,e,101)-(r.player.position()+Vec3(0,.9f,0))));
                }
                std::printf("PENDULUM %ld pass=%d hits=%d taken=%.0f of %.0f least=%.2f rolled=%d\n",long(e),pass,hits,taken,r.player.health(),least,rolled);
                hit[pass]+=hits;
            }
        }
        std::printf("PENDULUMS walks=%d standing=%d rolling=%d\n",walks,hit[0],hit[1]);
        REQUIRE(hit[0]>=walks*2);
        REQUIRE(walks>0);
    }
    // Every lever place: the giant throws where it points, and the bomb comes down in the region behind that place.
    static void bombs(const char* root) {
        auto b=visit(root);auto& r=*b->r;noEnemies(r,1500100);
        constexpr struct { uint32_t flag;int32_t region; } aims[]={{11505111,1502700},{11505112,1502701},{11505113,1502702},{11505114,1502703},
                                                                   {11505115,1502704},{11505116,1502705}};
        const Vec3 giant=feet(*b,1500100);int thrown=0,hit=0;
        for(const auto& a:aims) {
            const auto* area=b->script().data().region(a.region);REQUIRE(area);
            const Vec3 middle=region(*b,a.region);Vec3 at;bool stands=false;
            for(int k=0;k<81 && !stands;++k) {
                const Vec3 p=middle+Vec3(float(k%9-4)*.11f*area->size[0],.4f*area->size[1],float(k/9-4)*.11f*area->size[2]);
                const float y=floorUnder(*b,p,area->size[1]*.8f+2);
                stands=y>-1e8f && tryPlace(r,Vec3(p.x,y,p.z),Vec3(0,0,-1));at=Vec3(p.x,y,p.z);
            }
            if(!stands){std::printf("BOMB %ld no floor at (%.1f %.1f %.1f) size (%.1f %.1f %.1f)\n",long(a.region),middle.x,middle.y,middle.z,area->size[0],area->size[1],area->size[2]);continue;}
            // The giant turns to the place and throws by its own script; the first bomb may still be the one for the last place.
            const auto flying=[&](Vec3* where){
                bool any=false;
                for(unsigned k=0;k<ProjectilePool::kCapacity;++k)if(const auto& p=r.map_.actors.projectiles.shots()[k];p.active){if(!any)*where=p.position;any=true;}
                return any;
            };
            Vec3 last;bool aimed=false,flew=false;float near=1e9f,health=0;
            for(int i=0;i<30*30 && !(flew && !flying(&last));++i) {
                r.player.heal(1e6f);health=r.player.health();frame(r);
                aimed|=b->script().flag(a.flag);
                Vec3 now;const bool any=flying(&now);
                if(aimed && b->script().flag(11505100) && any)flew=true; // launched for this place
                if(flew && any)near=std::fmin(near,length(now-r.player.position()));
            }
            const Vec3 miss(last.x-middle.x,0,last.z-middle.z); // the script aims at the middle of the region, not at the player
            std::printf("BOMB region=%ld at=(%.1f %.1f %.1f) giant=(%.1f %.1f %.1f) aimed=%d flew=%d ended=(%.1f %.1f %.1f) miss=%.1f near=%.1f hurt=%.0f\n",
                        long(a.region),at.x,at.y,at.z,giant.x,giant.y,giant.z,int(aimed),int(flew),last.x,last.y,last.z,length(miss),near,health-r.player.health());
            if(aimed){++thrown;hit+=flew && length(miss)<6;}      // elsewhere the place found is outside of the region
            r.player.heal(1e6f);frames(r,2);
        }
        REQUIRE(thrown>=3 && hit==thrown);
    }
    // The Iron Golem from its arena to the reward: its legs give way, it kneels, topples and gets up again; toppling at
    // the edge it falls off the roof.
    static void golem(const char* root) {
        constexpr int32_t kGolem=1500800;
        for(int edge=0;edge<2;++edge) {
            auto b=visit(root);auto& r=*b->r;noEnemies(r);auto& p=b->persistent.progression;
            SourceBoss* d=sourceBossOfEntity(&r.map_.actors,kGolem);REQUIRE(d && d->placed() && !d->ai_on);
            const Vec3 arena=region(*b,1502996);const auto* area=b->script().data().region(1502996);
            std::printf("GOLEM feet=(%.1f %.1f %.1f) arena=(%.1f %.1f %.1f) size=(%.1f %.1f %.1f)\n",d->actor.feet().x,d->actor.feet().y,d->actor.feet().z,
                        arena.x,arena.y,arena.z,area->size[0],area->size[1],area->size[2]);
            // Through the fog wall the fight begins; the test then walks up to the golem at once.
            const float gate=floorUnder(*b,arena+Vec3(0,1,0),4);REQUIRE(gate>-1e8f && tryPlace(r,Vec3(arena.x,gate,arena.z),d->actor.feet()-arena));
            REQUIRE(until(*b,2,[&]{return b->script().flag(11505393) && d->ai_on;}));
            const Vec3 near=d->actor.feet()+Vec3(std::sin(d->home_yaw),0,std::cos(d->home_yaw))*7.f;
            const float y=floorUnder(*b,near+Vec3(0,2,0),6);REQUIRE(y>-1e8f && tryPlace(r,Vec3(near.x,y,near.z),d->actor.feet()-near));
            REQUIRE(until(*b,5,[&]{return d->ai_on && d->bar>=0;}));
            const int leg=volumeOf(*d,2);REQUIRE(leg>=0);
            // Just enough to break the part, whatever the area's strength makes of it.
            const auto strike=[&](int32_t part){REQUIRE(until(*b,2,[&]{return d->part(part) && d->part(part)->damage.health()>0;}));
                std::printf("GOLEM leg %ld health=%.0f\n",long(part),d->part(part)->damage.health());d->hurt(d->part(part)->damage.health(),leg);};
            const auto clip=[&]{return d->plainClip(d->actor.clipState().anim_id);};
            REQUIRE(until(*b,3,[&]{return clip()!=9000 && clip()!=9060;}));
            strike(2320);
            REQUIRE(until(*b,1,[&]{return clip()==7000;}));
            REQUIRE(until(*b,5,[&]{return clip()==7007 && d->looping;}));
            REQUIRE(until(*b,1,[&]{return b->script().flag(11505355);}));
            const uint32_t souls=p.souls();
            if(!edge) {
                strike(2321);
                REQUIRE(until(*b,1,[&]{return clip()==7002;}));
                REQUIRE(until(*b,5,[&]{return clip()==7003 && d->looping;}) && !d->dead);
                REQUIRE(!until(*b,12,[&]{return clip()!=7003;}));
                REQUIRE(until(*b,5,[&]{return clip()==7006;}));
                REQUIRE(until(*b,8,[&]{return !d->forced && clip()<7000;}) && d->fighting() && !b->script().flag(11505355));
                // Left alone on its knees it rises by itself.
                frames(r,1);strike(2320);
                REQUIRE(until(*b,6,[&]{return clip()==7007;}));
                REQUIRE(until(*b,20,[&]{return clip()==7001;}));
                REQUIRE(until(*b,8,[&]{return !d->forced;}));
                d->hurt(1e7f,-1);
                REQUIRE(until(*b,15,[&]{return d->dead;}));
            } else {
                // Backwards to the nearest edge of its floor.
                Vec3 out;float best=1e9f;
                for(int k=0;k<32;++k) {
                    const float a=float(k)*.19635f;const Vec3 way(std::sin(a),0,std::cos(a));
                    for(float s=1;s<30;s+=.5f)if(floorUnder(*b,d->actor.feet()+way*s+Vec3(0,1,0),6)<-1e8f){if(s<best){best=s;out=way;}break;}
                }
                std::printf("GOLEM edge %.1f m away\n",best);REQUIRE(best<30);
                placeSourceBoss(*d,d->actor.feet()+out*(best-1.5f),std::atan2(-out.x,-out.z));frame(r);
                strike(2321);
                const bool fell=until(*b,12,[&]{return clip()==7005;});
                std::printf("GOLEM topples: fell=%d clip=%u feet=(%.1f %.1f %.1f)\n",int(fell),unsigned(clip()),d->actor.feet().x,d->actor.feet().y,d->actor.feet().z);
                REQUIRE(fell && until(*b,15,[&]{return d->dead;}));
            }
            REQUIRE(until(*b,5,[&]{return p.flag(11);}));
            std::printf("GOLEM edge=%d dead souls=%u\n",edge,unsigned(p.souls()-souls));
            REQUIRE(p.souls()-souls==d->row->souls);
        }
    }
    static void plates(const char* root) {
        auto b=visit(root);auto& r=*b->r;noEnemies(r);
        const auto& d=b->script().data();int all=0,good=0;
        for(const auto& s:d.starts) {
            if(d.events[s.row].id!=11505270)continue;
            int32_t a[6];std::memcpy(a,&d.arguments[s.arguments],sizeof(a));
            const Vec3 at=region(*b,a[0]);
            const float y=floorUnder(*b,at+Vec3(0,1,0),6);
            if(y<-1e8f || !tryPlace(r,Vec3(at.x,y,at.z),Vec3(0,0,-1))){std::printf("PLATE %ld no floor\n",long(a[0]));continue;}
            const Vec3 from=objectPoint(*b,a[3],101);
            int shots=0,hits=0;float near=1e9f;Vec3 way;
            for(int i=0;i<30*6;++i) {
                const float before=r.player.health();frame(r);if(r.player.health()<before)++hits;
                int live=0;
                for(unsigned k=0;k<ProjectilePool::kCapacity;++k) {
                    const auto& p=r.map_.actors.projectiles.shots()[k];if(!p.active)continue;
                    ++live;near=std::fmin(near,length(p.position-(r.player.position()+Vec3(0,.9f,0))));way=p.direction;
                }
                shots=std::max(shots,live);
            }
            std::printf("PLATE region=%ld plate=%ld source=%ld yaw=%ld from=(%.1f %.1f %.1f) to=(%.1f %.1f %.1f) way=(%.2f %.2f %.2f) shots=%d hits=%d near=%.2f\n",
                        long(a[0]),long(a[1]),long(a[3]),long(a[4]),from.x,from.y,from.z,at.x,y,at.z,way.x,way.y,way.z,shots,hits,near);
            ++all;good+=shots>0 && hits>0;
            r.player.heal(1e6f);frames(r,3);
        }
        REQUIRE(all>0 && good==all);
    }
    // The balls: once they run, one after another comes down its way and runs over whoever stands there.
    static void balls(const char* root) {
        auto b=visit(root);auto& r=*b->r;noEnemies(r,1500101);
        const_cast<ScriptedMap&>(b->script()).setFlag(11500791,true);
        constexpr int32_t kBalls[]={1501804,1501805,1501806,1501807};
        const auto high=[&]{r.player.setStart(Vec3(0,400,0),0,nullptr);r.player.heal(1e6f);};
        std::vector<Vec3> way;int runs=0;std::array<bool,4> was{};std::array<Vec3,4> at{};
        for(int i=0;i<30*70;++i) {
            high();frame(r);
            for(int k=0;k<4;++k) {
                const Vec3 now=objectPoint(*b,kBalls[k],101);const bool moves=length(now-at[k])>.05f;at[k]=now;
                if(moves && !was[k])++runs;
                was[k]=moves;
                if(moves && (way.empty() || length(way.back()-now)>2))way.push_back(now);
            }
        }
        REQUIRE(runs>=4 && way.size()>4);
        int stood=0,struck=0;
        for(size_t k=2;k<way.size() && stood<6;k+=way.size()/7+1) {
            const float y=floorUnder(*b,way[k],3);
            if(y<-1e8f)continue;
            ++stood;int hits=0;float taken=0;
            for(int i=0;i<30*50 && !hits;++i) {
                r.player.heal(1e6f);r.player.setStart(Vec3(way[k].x,y+.05f,way[k].z),0,&r.gameplayCollision());
                const float before=r.player.health();frame(r);
                if(r.player.health()<before){++hits;taken=before-r.player.health();}
            }
            struck+=hits;
            std::printf("BALL place=(%.1f %.1f %.1f) hits=%d taken=%.0f\n",way[k].x,y,way[k].z,hits,taken);
        }
        std::printf("BALLS runs=%d points=%u stood=%d struck=%d\n",runs,unsigned(way.size()),stood,struck);
        REQUIRE(stood>=2 && struck==stood);
    }
    // Its triple blow leaves a giant on its knees for ten seconds: a light blow does not move it, a heavy one shakes it.
    static void giant(const char* root) {
        constexpr int32_t kGiant=1500102;                         // the other two throw bombs and push balls
        for(int death=0;death<2;++death) {
            auto b=visit(root);auto& r=*b->r;noEnemies(r,kGiant);auto& A=r.map_.actors;
            Actor& a=const_cast<Actor&>(actor(*b,kGiant));
            const Vec3 to=feet(*b,kGiant);const float yaw=a.restYaw();const Vec3 face=to+Vec3(std::sin(yaw),0,std::cos(yaw))*5.5f;
            const float y=floorUnder(*b,face+Vec3(0,1,0),6);
            REQUIRE(y>-1e8f && tryPlace(r,Vec3(face.x,y,face.z),to-face));
            REQUIRE(until(*b,3,[&]{return !a.dormant && A.anim.valid(A.world.animation(a.ch));}));
            const auto clip=[&]{const int c=A.anim.clip(A.world.animation(a.ch));return c<0?0u:unsigned(A.models[a.model].data.anims[c].id)%10000;};
            std::set<unsigned> seen;
            const bool knelt=until(*b,120,[&]{r.player.heal(1e6f);seen.insert(clip());return a.kneels;});
            const Vec3 now=feet(*b,kGiant);
            std::printf("GIANT knelt=%d at=(%.1f %.1f %.1f) player=(%.1f %.1f %.1f) controlled=%d clips:",int(knelt),now.x,now.y,now.z,r.player.position().x,r.player.position().y,r.player.position().z,int(a.event_controlled));
            for(unsigned c:seen)std::printf(" %u",c);
            std::puts("");
            REQUIRE(knelt && clip()==7000);
            const auto blow=[&](NpcFlinch f,float damage){receiveNpcBlow(&A,int(&a-A.actors),damage,f,b->persistent.progression,r.gameplayCollision());frame(r);};
            for(int i=0;i<60;++i){r.player.heal(1e6f);frame(r);REQUIRE(clip()==7000);}
            blow(NpcFlinch::Light,1);REQUIRE(clip()==7000);
            blow(NpcFlinch::Heavy,1);REQUIRE(clip()==7001);
            REQUIRE(until(*b,3,[&]{r.player.heal(1e6f);return clip()==7000;}) && a.kneels && a.event_controlled);
            if(death){blow(NpcFlinch::Heavy,1e7f);REQUIRE(clip()==7002 && a.dead);continue;}
            REQUIRE(until(*b,9,[&]{r.player.heal(1e6f);return clip()==7003;}) && !a.kneels);
            REQUIRE(until(*b,4,[&]{r.player.heal(1e6f);return !a.event_controlled;}) && !a.dead);
        }
        std::puts("GIANT kneels, rises and dies on its knees");
    }
};
} // namespace ds::runtime
int main(int argc,char** argv) {
    using H=ds::runtime::RuntimeInputHarness;
    if(argc<2){std::fprintf(stderr,"usage: %s <DarkSouls3DS dir> [refused|pendulums|plates|bombs|balls|giant|golem]\n",argv[0]);return 2;}
    REQUIRE(ds::gameplay::item_catalog::load((std::string(argv[1])+"/items").c_str())==ds::LoadError::None);
    const auto wants=[&](const char* what){return argc<3 || !std::strcmp(argv[2],what);};
    if(wants("refused"))H::refused(argv[1]);
    if(wants("pendulums"))H::pendulums(argv[1]);
    if(wants("plates"))H::plates(argv[1]);
    if(wants("bombs"))H::bombs(argv[1]);
    if(wants("balls"))H::balls(argv[1]);
    if(wants("giant"))H::giant(argv[1]);
    if(wants("golem"))H::golem(argv[1]);
    std::puts("FORTRESS PASS");
    return 0;
}
