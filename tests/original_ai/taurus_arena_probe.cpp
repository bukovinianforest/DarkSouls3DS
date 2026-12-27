#include "engine/collision/collision_world.h"
#include "engine/collision/collision_query.h"
#include "engine/nav/nav_query.h"
#include "engine/nav/ladders.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/progression/burg_source_tables.h"
#include <cstdio>
#include <string>
#include <cstdlib>
using namespace ds;using namespace ds::gameplay;
int main(int argc,char**argv){if(argc!=2&&argc!=3&&argc!=6)return 2;CollisionData data;if(loadCollision((std::string(argv[1])+"/maps/m10_01_00_00/collision.dsc").c_str(),&data)!=LoadError::None)return 3;
 CollisionWorld world;world.init(&data);CollisionQuery q;q.init(&world);EngineWorldCollision col;col.bind(&q);PlayerCollisionLayers layers;layers.bindSourceFilters(&data);col.setTriangleFilter(PlayerCollisionLayers::accept,&layers);NavMesh nav;nav.init(&data);NavQuery query;query.init(&nav,8192);NavFilter filter;filter.allow_ladder=filter.allow_drop=false;filter.allow_unknown=true;
 if(argc==6 && std::string(argv[2])=="--fall-probe") {
  const Vec3 p(float(std::atof(argv[3])),float(std::atof(argv[4])),float(std::atof(argv[5])));
  MapFallTriggers triggers;if(!triggers.bind(world,burg_source::kFallParts))return 5;
  const auto fatal=triggers.crossing(p,{p.x,-300,p.z});GroundHit floor;
  const bool support=q.groundQuery(p,0,300,1.5f,&floor);
  std::printf("SOURCE_FALL_PROBE feet=(%.7f %.7f %.7f) trigger_triangles=%u lethal_part=%s filter=%u lethal_y=%.7f next_floor=%s floor_y=%.7f floor_normalY=%.7f\n",
   p.x,p.y,p.z,triggers.triangleCount(),fatal.part>=0?data.parts[fatal.part].name:"NONE",unsigned(fatal.filter),
   fatal.part>=0?p.y+(-300-p.y)*fatal.fraction:0,support?data.parts[floor.surface.part].name:"NONE",support?floor.height:0,support?floor.normal.y:0);
  query.shutdown();nav.shutdown();col.bind(nullptr);q.shutdown();world.shutdown();freeCollision(&data);return 0;
 }
 if(argc==6 && std::string(argv[2])=="--support") {
  const Vec3 p(float(std::atof(argv[3])),float(std::atof(argv[4])),float(std::atof(argv[5])));
  NavFilter walk;walk.allow_drop=walk.allow_ladder=walk.allow_unknown=false;NavPoint nearest;
  const bool projected=nav.nearestPoly(p,2,walk,&nearest);
  const Vec3 reference(p.x,projected?nearest.pos.y:p.y,p.z);
  for(const Vec3 at:{p,reference})for(float radius:{0.f,1.5f}) {
   GroundHit g;const bool support=q.groundQuery(at,.55f,1.f,radius,&g);
   std::printf("READ_ONLY_SUPPORT point=(%.6f %.6f %.6f) radius=%.1f supported=%u height=%.6f part=%s triangle=%u normalY=%.6f nav=%u nav_y=%.6f\n",
    at.x,at.y,at.z,radius,unsigned(support),support?g.height:0,support?data.parts[g.surface.part].name:"UNKNOWN",support?g.surface.triangle:0,support?g.normal.y:0,unsigned(projected),projected?nearest.pos.y:0);
  }
  query.shutdown();nav.shutdown();col.bind(nullptr);q.shutdown();world.shutdown();freeCollision(&data);return 0;
 }
 if(argc==3 && std::string(argv[2])=="--bridge") {
  CollisionFilter physical;physical.accept=PlayerCollisionLayers::accept;physical.user=&layers;
  NavFilter walk;walk.allow_drop=walk.allow_ladder=walk.allow_unknown=false;
  for(float x=-2;x<=48;x+=2) {
   float lo=1000,hi=-1000;unsigned count=0;
   for(float z=108;z<=128;z+=.1f){GroundHit g;NavPoint p;
    const Vec3 at(x,15.85f,z);const bool floor=q.groundQuery(at,.6f,.6f,.28f,physical,&g);
    if(floor && g.normal.y>=.65f && nav.projectPoint(at,.6f,.6f,walk,&p)) {lo=std::min(lo,z);hi=std::max(hi,z);++count;}
   }
   printf("BRIDGE_SUPPORT x=%.3f low_z=%.6f high_z=%.6f center_z=%.6f samples=%u\n",x,lo,hi,(lo+hi)/2,count);
  }
  query.shutdown();nav.shutdown();col.bind(nullptr);q.shutdown();world.shutdown();freeCollision(&data);return 0;
 }
 LadderSet ladders;ladders.build(nav);for(unsigned i=0;i<ladders.count();++i){const auto& l=ladders.ladder(i);printf("ladder %u foot %.6f %.6f %.6f top %.6f face %.6f %.6f\n",i,l.foot.x,l.foot.y,l.foot.z,l.top,l.facing.x,l.facing.z);}
 const Vec3 points[]={{.025058f,-10.02f,59.302578f},{52.41f,16.86f,118.49f},{22.8f,15.85f,120.7f},{48.75f,15.85f,117.15f}};
 for(unsigned segment=0;segment<3;++segment){NavPoint a,b;NavPath path;
 if(!nav.nearestPoly(points[segment],2,filter,&a)||!nav.nearestPoly(points[segment+1],2,filter,&b)){printf("missing poly %u\n",segment);continue;}
 const auto status=query.findPath(a,b,filter,&path,8192);printf("path %u %s points %u length %.3f\n",segment,navStatusString(status),path.point_count,path.length);
 for(unsigned i=0;i<path.point_count;++i)printf("waypoint %u %.6f %.6f %.6f\n",i,path.points[i].x,path.points[i].y,path.points[i].z);
 CharacterController p;p.setStart(points[segment],0,&col);unsigned target=1,frame=0;
 for(;frame<18000 && target<path.point_count;++frame){Vec3 gap=path.points[target]-p.position();gap.y=0;if(length(gap)<.35f){++target;continue;}gap=normalize(gap);PlayerInput in;in.move_x=gap.x;in.move_z=-gap.z;p.update(in,0,1.f/60,&col);}
 printf("walk segment=%u frame=%u waypoint=%u/%u result %.5f %.5f %.5f\n",segment,frame,target,path.point_count,p.position().x,p.position().y,p.position().z);
 }
 const Vec3 stuck(13.8657f,15.8416f,117.4947f);CollisionHit hit;
 if(q.sweepCapsule(stuck+Vec3(0,2,0),stuck+Vec3(0,2,0),1.5f,{.1f,0,.02f},{},&hit))printf("boss blocked triangle=%u part=%s normal=(%.5f %.5f %.5f) distance=%.5f\n",hit.surface.triangle,data.parts[data.triangles[hit.surface.triangle].part].name,hit.normal.x,hit.normal.y,hit.normal.z,hit.distance);
 for(float z=116;z<=124;z+=1){GroundHit floor;CollisionHit wall;const bool f=q.groundQuery({51,26,z},0,3,0,&floor);const bool w=q.raycast({51,26,z},{-1,0,0},8,{},&wall);printf("tower west z=%.1f floor=%u y=%.4f wall=%u distance=%.4f part=%s\n",z,unsigned(f),f?floor.height:0,unsigned(w),w?wall.distance:8,w?data.parts[wall.surface.part].name:"");}
 filter.allow_drop=true;filter.allow_unknown=true;NavPoint a,b;NavPath path;
 if(nav.nearestPoly({49.89f,24.81f,116.9f},2,filter,&a) && nav.nearestPoly({47,15.85f,120},2,filter,&b)){query.findPath(a,b,filter,&path,8192);printf("tower drop path %s points=%u\n",navStatusString(path.status),path.point_count);for(unsigned i=0;i<path.point_count;++i)printf("drop waypoint %u %.5f %.5f %.5f type=%u\n",i,path.points[i].x,path.points[i].y,path.points[i].z,unsigned(path.segments[i].type));}
 filter.allow_drop=filter.allow_unknown=false;
 if(nav.nearestPoly({33.5663f,15.7735f,120.2516f},2,filter,&a) && nav.nearestPoly({47.101f,15.85f,119.274f},2,filter,&b)){query.findPath(a,b,filter,&path,8192);for(unsigned i=0;i<path.point_count;++i){Vec3 push;const Vec3 p=path.points[i];const auto count=q.computePenetration(p+Vec3(0,2,0),p+Vec3(0,2,0),1.5f,{},&push);printf("boss corner %u %.4f %.4f %.4f overlap=%u push=%.4f %.4f %.4f\n",i,p.x,p.y,p.z,count,push.x,push.y,push.z);}}
 for(float radius:{.5f,1.5f}) {const Vec3 p(33.5663f,15.7735f,120.2516f);GroundHit g;Vec3 push;const auto n=q.computePenetration(p+Vec3(0,2,0),p+Vec3(0,2,0),1.5f,{},&push);const bool ground=q.groundQuery(p,.55f,1,radius,&g);printf("boss actual floor radius=%.2f support=%u y=%.5f overlap=%u push=(%.5f %.5f %.5f)\n",radius,unsigned(ground),g.height,n,push.x,push.y,push.z);}
 for(const Vec3 p:{Vec3(43.4778f,15.85f,118.1041f),Vec3(45.7163f,15.85f,117.7978f)}){GroundHit g;const bool found=q.groundQuery(p,.55f,1,1.5f,&g);printf("ground bounds sample=(%.5f %.5f %.5f) found=%u height=%.5f high=%.5f normalY=%.5f\n",p.x,p.y,p.z,unsigned(found),g.height,p.y+.55f,g.normal.y);}
 for(const Vec3 p:{Vec3(47.101002f,15,119.274002f),Vec3(53.632999f,23,118.230003f),Vec3(58.9f,22.931557f,118.4f),Vec3(58.9f,23.75f,118.4f)}) {
  GroundHit ground;const bool support=q.groundQuery(p,2,4,1.5f,&ground);NavPoint nearest;const bool found=nav.nearestPoly(p,3,filter,&nearest);
  printf("source jump support point=(%.7f %.7f %.7f) found=%u height=%.7f tri=%u part=%s normal=(%.5f %.5f %.5f) nav=%u poly=%d y=%.7f\n",p.x,p.y,p.z,unsigned(support),support?ground.height:0,support?ground.surface.triangle:0,support?data.parts[ground.surface.part].name:"UNKNOWN",support?ground.normal.x:0,support?ground.normal.y:0,support?ground.normal.z:0,unsigned(found),found?nearest.poly:-1,found?nearest.pos.y:0);
 }
 query.shutdown();nav.shutdown();col.bind(nullptr);q.shutdown();world.shutdown();freeCollision(&data);return 0;}
