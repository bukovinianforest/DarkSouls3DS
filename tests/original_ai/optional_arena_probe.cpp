#include "engine/collision/collision_world.h"
#include "engine/collision/collision_query.h"
#include "engine/nav/nav_query.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/character/character_controller.h"
#include <cstdio>
#include <string>
#include <vector>
#include <queue>
#include <algorithm>
#include <unordered_map>
#include <cstdint>
using namespace ds;using namespace ds::gameplay;
int main(int argc,char**argv){if(argc!=2 && argc!=3)return 2;setbuf(stdout,nullptr);CollisionData d;
 if(loadCollision((std::string(argv[1])+"/maps/m10_01_00_00/collision.dsc").c_str(),&d)!=LoadError::None)return 3;
 struct BvhOwner { CollisionBvh data;~BvhOwner(){freeCollisionBvh(&data);} } bvh;
 loadCollisionBvh((std::string(argv[1])+"/maps/m10_01_00_00/collision.bvh").c_str(),d,&bvh.data);
 CollisionQueryConfig config;config.bvh=&bvh.data;
 CollisionWorld w;CollisionQuery q;EngineWorldCollision col;PlayerCollisionLayers layers;NavMesh nav;NavQuery query;
 if(!w.init(&d)||!q.init(&w,config)||!nav.init(&d)||!query.init(&nav,8192))return 4;col.bind(&q);layers.bindSourceFilters(&d);col.setTriangleFilter(PlayerCollisionLayers::accept,&layers);
 NavFilter f;f.allow_drop=true;f.allow_ladder=f.allow_unknown=false;
 if(argc==3 && std::string(argv[2])=="drop-probe") {
  for(unsigned trial=0;trial<10;++trial) {
   const Vec3 start(-6.9548f,-10.0945f,87.7f),target(-4.9f,-16.39f,91.8f);
   CharacterController player;player.setStart(start,0,&col);Vec3 dir=normalize(Vec3(target.x-start.x,0,target.z-start.z));
   bool left=false;unsigned f=0;
   for(;f<300;++f) {
    PlayerInput input;input.move_x=dir.x;input.move_z=-dir.z;input.run=trial>0;
    input.jump=trial>1 && f==(trial-2)*5;
    player.update(input,0,1.f/60,&col);left|=!player.grounded();
    if(left && player.grounded())break;if(player.position().y< -25)break;
   }
   auto p=player.position();printf("drop trial=%u frame=%u grounded=%u pos=(%.6f %.6f %.6f)\n",trial,f,unsigned(player.grounded()),p.x,p.y,p.z);
  }
  query.shutdown();nav.shutdown();q.shutdown();w.shutdown();freeCollision(&d);return 0;
 }
 if(argc==3 && (std::string(argv[2])=="walk-search" || std::string(argv[2])=="walk-search-tower")) {
  struct Node { CharacterController player;unsigned parent=0;float cost=0;unsigned direction=0; };
  struct Open {float score;unsigned index;bool operator<(const Open& b)const{return score>b.score;}};
  std::vector<Node> nodes;nodes.reserve(50000);std::priority_queue<Open> open;std::unordered_map<uint64_t,float> visited;
  const bool tower=std::string(argv[2])=="walk-search-tower";
  const Vec3 start=tower?Vec3(52.827812f,.906851f,113.823486f):Vec3(5.535801f,-10.957024f,88.031235f);
  const Vec3 goal=tower?Vec3(60.121582f,5.012544f,112.903442f):Vec3(5.7f,-15.725496f,99.5f);
  auto key=[](Vec3 p) {return (uint64_t(uint16_t(int(std::lround(p.x*4))))<<32)|(uint64_t(uint16_t(int(std::lround(p.y*4))))<<16)|uint16_t(int(std::lround(p.z*4)));};
  Node first;first.player.setStart(start,0,&col);nodes.push_back(first);open.push({length(goal-start),0});visited[key(start)]=0;unsigned result=UINT32_MAX,expanded=0;
  while(!open.empty() && expanded<20000) {
   const auto id=open.top().index;open.pop();const Node current=nodes[id];++expanded;const Vec3 pos=current.player.position();
   if(std::hypot(pos.x-goal.x,pos.z-goal.z)<.45f && std::fabs(pos.y-goal.y)<.6f && current.player.grounded()){result=id;break;}
   for(unsigned dir=0;dir<16;++dir) {
    Node child=current;child.parent=id;child.direction=dir;PlayerInput input;const float angle=dir*6.283185307f/16;input.move_x=std::sin(angle);input.move_z=-std::cos(angle);
    for(int f=0;f<12;++f)child.player.update(input,0,1.f/60,&col);
    const Vec3 p=child.player.position();
    if(!child.player.grounded() || (tower?(p.x<50 || p.x>66 || p.z<108 || p.z>121 || p.y<.3f || p.y>10):(p.x< -15 || p.x>45 || p.z<75 || p.z>120 || p.y< -18 || p.y> -4)) || length(p-pos)<.2f)continue;
    child.cost=current.cost+length(p-pos);const auto k=key(p);auto it=visited.find(k);if(it!=visited.end() && it->second<=child.cost)continue;
    visited[k]=child.cost;const unsigned n=nodes.size();nodes.push_back(child);open.push({child.cost+length(p-goal)*1.15f,n});
   }
   if(expanded%250==0)printf("search expanded=%u nodes=%zu open=%zu pos=(%.3f %.3f %.3f)\n",expanded,nodes.size(),open.size(),pos.x,pos.y,pos.z);
  }
  printf("search result=%u expanded=%u nodes=%zu\n",result,expanded,nodes.size());
  if(result!=UINT32_MAX) {std::vector<unsigned> path;for(unsigned n=result;n;n=nodes[n].parent)path.push_back(n);std::reverse(path.begin(),path.end());
   printf("search-point %.6f %.6f %.6f\n",start.x,start.y,start.z);
   for(unsigned n:path){const auto p=nodes[n].player.position();printf("search-point %.6f %.6f %.6f dir=%u\n",p.x,p.y,p.z,nodes[n].direction);}}
  query.shutdown();nav.shutdown();q.shutdown();w.shutdown();freeCollision(&d);return result==UINT32_MAX?1:0;
 }
 if(argc==3 && std::string(argv[2])=="door-routes") {
  for(unsigned mode=0;mode<8;++mode) {
   NavFilter filter;filter.exclude=kNavFlagDegenerate|kNavFlagHole;
   if(!(mode&1))filter.exclude|=kNavFlagDisable;
   if(!(mode&2))filter.exclude|=kNavFlagClosedDoor;
   filter.one_way_walls=!(mode&4);NavPoint a,b;NavPath path;
   const Vec3 start(.025058f,-10.020437f,59.302578f),goal(5.7f,-15.725496f,99.5f);
   if(!nav.projectPoint(start,2,2,filter,&a)||!nav.projectPoint(goal,2,2,filter,&b))continue;
   const auto status=query.findPath(a,b,filter,&path,8192);
   printf("mode=%u exclude=%u one_way=%u status=%s start=%d goal=%d points=%u nodes=%u\n",mode,filter.exclude,unsigned(filter.one_way_walls),navStatusString(status),a.poly,b.poly,path.point_count,path.nodes);
   if(status==NavStatus::Success)for(unsigned i=0;i<path.point_count;++i)printf("route %.6f %.6f %.6f\n",path.points[i].x,path.points[i].y,path.points[i].z);
  }
  query.shutdown();nav.shutdown();q.shutdown();w.shutdown();freeCollision(&d);return 0;
 }
 if(argc==3 && std::string(argv[2])=="alley-floor") {
  NavFilter filter;filter.allow_ladder=filter.allow_unknown=false;
  NavPoint a,b;NavPath path;
  const Vec3 start(20.5f,-15.73f,104.5f),goal(5.7f,-15.73f,99.5f);
  if(nav.projectPoint(start,2,2,filter,&a) && nav.projectPoint(goal,2,2,filter,&b)) {
   const auto status=query.findPath(a,b,filter,&path,8192);
   printf("alley-tail status=%s startpoly=%d goalpoly=%d points=%u\n",navStatusString(status),a.poly,b.poly,path.point_count);
   for(unsigned i=0;i<path.point_count;++i)printf("tail %.6f %.6f %.6f\n",path.points[i].x,path.points[i].y,path.points[i].z);
  }
  for(float z=97;z<=108;z+=.25f)for(float x=5;x<=21;x+=.25f) {
   CollisionHit hit;CollisionFilter cf;cf.accept=PlayerCollisionLayers::accept;cf.user=&layers;
   if(q.raycast(Vec3(x,-14.8f,z),Vec3(0,-1,0),16,cf,&hit))
    printf("floor,%.3f,%.3f,%.6f,%u,%s,%.4f\n",x,z,hit.point.y,hit.surface.triangle,d.parts[hit.surface.part].name,hit.normal.y);
  }
  query.shutdown();nav.shutdown();q.shutdown();w.shutdown();freeCollision(&d);return 0;
 }

 if(argc==3 && std::string(argv[2]).rfind("walk:",0)==0) {
  FILE* f=fopen(argv[2]+5,"r");if(!f)return 5;std::vector<Vec3> points;Vec3 p;
  while(fscanf(f,"%f %f %f",&p.x,&p.y,&p.z)==3)points.push_back(p);fclose(f);if(points.empty())return 6;
  CharacterController player;player.setStart(points.front(),0,&col);unsigned target=1,frame=0,stuck=0;Vec3 previous=player.position();
  for(;frame<24000 && target<points.size() && stuck<600;++frame) {
   Vec3 gap=points[target]-player.position();gap.y=0;if(length(gap)<.20f){printf("reached %u pos=(%.6f %.6f %.6f)\n",target,player.position().x,player.position().y,player.position().z);++target;stuck=0;continue;}
   gap=normalize(gap);PlayerInput in;in.move_x=gap.x;in.move_z=-gap.z;player.update(in,0,1.f/60,&col);
   if(length(player.position()-previous)<.0001f)++stuck;else stuck=0;previous=player.position();
  }
  printf("walkfile frame=%u target=%u/%zu pos=(%.6f %.6f %.6f) grounded=%u\n",frame,target,points.size(),player.position().x,player.position().y,player.position().z,unsigned(player.grounded()));
  if(target<points.size()) {
   CollisionFilter filter;CollisionHit hit;Vec3 direction=points[target]-player.position();direction.y=0;direction=normalize(direction);
   if(q.raycast(player.position()+Vec3(0,1,0),direction,2,filter,&hit))printf("blocking tri=%u part=%s point=(%.6f %.6f %.6f) normal=(%.6f %.6f %.6f)\n",hit.surface.triangle,d.parts[hit.surface.part].name,hit.point.x,hit.point.y,hit.point.z,hit.normal.x,hit.normal.y,hit.normal.z);
  }
  query.shutdown();nav.shutdown();q.shutdown();w.shutdown();freeCollision(&d);return target==points.size()?0:1;
 }
 if(argc==3 && std::string(argv[2])=="route-audit") {
  const Vec3 start(.025058f,-10.02f,59.302578f),goal(7.7f,-15.733f,100);
  printf("polys=%u components=%u stitches=%u playerExcluded=%u\n",nav.polyCount(),nav.componentCount(),nav.stitchCount(),layers.count());
  for(unsigned mode=0;mode<8;++mode) {
   NavFilter f;f.allow_ladder=(mode&1);f.allow_unknown=(mode&2);if(mode&4){f.exclude=0;f.one_way_walls=false;}NavPoint a,b;NavPath path;
   if(!nav.projectPoint(start,2,2,f,&a)||!nav.projectPoint(goal,2,2,f,&b))continue;
   const auto status=query.findPath(a,b,f,&path,8192);
   printf("filter ladder=%u unknown=%u unrestricted=%u status=%s partial=%u truncated=%u nodes=%u polys=%u length=%.3f start=%d comp=%u end=%d comp=%u\n",f.allow_ladder,f.allow_unknown,unsigned(bool(mode&4)),navStatusString(status),path.partial,path.truncated,path.nodes,path.poly_count,path.length,a.poly,nav.component(a.poly),b.poly,nav.component(b.poly));
   for(unsigned i=0;i<path.point_count;++i)printf("point %.6f %.6f %.6f\n",path.points[i].x,path.points[i].y,path.points[i].z);
   for(unsigned i=0;i<path.poly_count;++i) {NavPolyInfo p;nav.polyInfo(path.polys[i],&p);if(i==0 || p.flags!=0 || nav.polyTransition(path.polys[i])!=NavTransition::Walk)printf("special poly=%d flags=%u nvm=%u type=%s xyz=(%.3f %.3f %.3f)\n",path.polys[i],p.flags,p.navmesh,navTransitionString(nav.polyTransition(path.polys[i])),p.centroid.x,p.centroid.y,p.centroid.z);}
   if(mode==4) {
    FILE* route=fopen("out/milestone74-c1/nav-corridor-route.txt","w");for(unsigned i=0;i<path.poly_count;++i){const auto& p=nav.centroid(path.polys[i]);fprintf(route,"%.6f %.6f %.6f\n",p.x,p.y,p.z);}fclose(route);
    CharacterController player;player.setStart(a.pos,0,&col);unsigned target=1,frame=0;
    for(;frame<18000 && target<path.point_count;++frame) {
     Vec3 gap=path.points[target]-player.position();gap.y=0;if(length(gap)<.24f){printf("reached %u pos=(%.6f %.6f %.6f)\n",target,player.position().x,player.position().y,player.position().z);++target;continue;}
     gap=normalize(gap);PlayerInput in;in.move_x=gap.x;in.move_z=-gap.z;player.update(in,0,1.f/60,&col);
    }
    printf("unrestricted walk frame=%u target=%u/%u pos=(%.6f %.6f %.6f) grounded=%u\n",frame,target,path.point_count,player.position().x,player.position().y,player.position().z,unsigned(player.grounded()));
   }
  }
  query.shutdown();nav.shutdown();q.shutdown();w.shutdown();freeCollision(&d);return 0;
 }
 if(argc==3) {
  for(float x=3.7f;x<=11.8f;x+=.5f)for(float z=96;z<=104;z+=.5f) {
   SurfaceHit h;NavPoint p;const Vec3 candidate(x,-15.7f,z),gap=candidate-Vec3(7.7f,-15.733f,100);
   const float distance=std::sqrt(gap.x*gap.x+gap.z*gap.z);
   if(distance<1.5f || distance>3.5f || !col.groundSupport({x,-14.9f,z},2.5f,.32f,&h) || h.normal.y<.65f ||
      !nav.projectPoint(h.point,1,1,f,&p))continue;
   const float facing=(-.8660254f*gap.x+.5f*gap.z)/distance;
   if(facing>.45f)printf("fixture floor=(%.6f %.6f %.6f) distance=%.3f facing=%.3f normalY=%.3f flags=%u\n",x,h.point.y,z,distance,facing,h.normal.y,nav.flags(p.poly));
  }
  query.shutdown();nav.shutdown();q.shutdown();w.shutdown();freeCollision(&d);return 0;
 }
 const Vec3 points[]={{.025058f,-10.02f,59.302578f},{7.7f,-15.733f,100},{-4.6f,-16.38f,92}};
 unsigned failures=0;
 for(unsigned segment=0;segment<2;++segment){NavPoint a,b;NavPath path;
  if(!nav.projectPoint(points[segment],2,2,f,&a)||!nav.projectPoint(points[segment+1],2,2,f,&b)){printf("missing poly segment=%u\n",segment);++failures;continue;}
  NavPolyInfo info;nav.polyInfo(a.poly,&info);printf("start flags=%u poly=%d pos=(%.5f %.5f %.5f)\n",info.flags,a.poly,a.pos.x,a.pos.y,a.pos.z);
  const auto status=query.findPath(a,b,f,&path,8192);printf("path segment=%u status=%s length=%.3f points=%u\n",segment,navStatusString(status),path.length,path.point_count);
  for(unsigned i=0;i<path.point_count;++i)printf("waypoint %.6f %.6f %.6f\n",path.points[i].x,path.points[i].y,path.points[i].z);
  CharacterController p;p.setStart(a.pos,0,&col);unsigned target=1,frame=0;
  for(;frame<18000 && target<path.point_count;++frame){Vec3 gap=path.points[target]-p.position();gap.y=0;if(length(gap)<.24f){++target;continue;}gap=normalize(gap);PlayerInput in;in.move_x=gap.x;in.move_z=-gap.z;p.update(in,0,1.f/60,&col);}
  printf("walk segment=%u frame=%u waypoint=%u/%u pos=(%.5f %.5f %.5f) grounded=%u\n",segment,frame,target,path.point_count,p.position().x,p.position().y,p.position().z,unsigned(p.grounded()));
  if(status!=NavStatus::Success || target!=path.point_count || !p.grounded())++failures;
 }
 query.shutdown();nav.shutdown();q.shutdown();w.shutdown();freeCollision(&d);return failures?1:0;
}
