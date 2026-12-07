#include "visuals/local_player_visibility.h"
#include <cstdio>
#include <limits>
#include <initializer_list>
using namespace ds;
int main(){unsigned checks=0,fail=0;
#define CHECK(x) do{++checks;if(!(x)){printf("FAIL %d %s\n",__LINE__,#x);++fail;}}while(0)
 visuals::LocalPlayerVisibility p;Vec3 feet(-104.7611008f,-33.6019325f,41.6926994f);
 auto visible=[&](Vec3 eye,bool follow=true){return p.update(follow,eye,feet,.35f,1.7f,.15f,55,400.f/240,.18f);};
 // Matched native frame3853: validated pose, eye inside upper body, distance .0803848.
 Vec3 clipped(-104.7592621f,-32.0676193f,41.7653694f);CHECK(!visible(clipped));
 // Repeated frames do not flicker or mutate a capsule/camera. No class/mask input:
 // Knight/Warrior, both hair and Human/Hollow use exactly this presentation rule.
 CHECK(!visible(clipped));
 CHECK(visible(feet+Vec3(0,1.5f,3.2f)));CHECK(!p.hidden());
 CHECK(!visible(feet+Vec3(0,1.35f,.55f)));
 for(int i=0;i<10;++i){CHECK(!visible(feet+Vec3(0,1.35f,.58f)));CHECK(!visible(feet+Vec3(0,1.35f,.60f)));}
 CHECK(visible(feet+Vec3(0,1.35f,.80f)));CHECK(visible(feet+Vec3(0,1.35f,.60f)));
 // Euclidean capsule test handles orbit/pitch and focus lag; no dependency on yaw or focus.
 for(Vec3 d:{Vec3(.1f,1.2f,0),Vec3(0,1.2f,-.1f),Vec3(-.1f,1.2f,0)})CHECK(!visible(feet+d));
 CHECK(visible(feet+Vec3(0,2.5f,0)));CHECK(visible(feet+Vec3(0,-1,0)));
 CHECK(!visible(clipped));CHECK(visible(clipped,false));CHECK(!p.hidden()); // REMO/bow/preview bypass/reset
 CHECK(!visible(clipped));CHECK(visible(feet+Vec3(0,1.5f,3.2f))); // recenter/released wall
 CHECK(visible(Vec3(std::numeric_limits<float>::quiet_NaN(),0,0)));
 CHECK(!p.hidden());CHECK(p.update(true,clipped,feet,.35f,1.7f,.15f,0,1.66f,.18f));
 printf("local player visibility checks=%u failures=%u\n",checks,fail);return fail?1:0;
}
