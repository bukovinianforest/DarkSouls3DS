#pragma once
#include "engine/assets/scene_file.h"
#include <vector>
#include <string>
#include <cstring>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
}
inline int probeWriter(lua_State*,const void* bytes,size_t count,void* user) {
    auto& v=*static_cast<std::vector<unsigned char>*>(user);
    const auto* p=static_cast<const unsigned char*>(bytes);v.insert(v.end(),p,p+count);return 0;
}
inline std::vector<unsigned char> probeChunk(const char* source) {
    auto* l=lua_open();std::vector<unsigned char> v;
    if(luaL_loadbuffer(l,source,std::strlen(source),"probe")==0)lua_dump(l,probeWriter,&v);
    lua_close(l);return v;
}
inline void probeU32(std::vector<unsigned char>& v,size_t at,uint32_t n) {
    for(unsigned i=0;i<4;++i)v[at+i]=unsigned(n>>(8*i))&255;
}
inline std::vector<unsigned char> probePack(const char* source=nullptr,const char* archive="probe",uint32_t goal=123456) {
    const auto common=probeChunk("");
    const auto script=probeChunk(source?source:R"(
REGISTER_GOAL(123456,"Probe")
probe_counter=0
function Probe_Activate(ai,goal)
  local mode=ai:GetEventRequest()
  if mode==1 then while true do end end
  if mode==2 then ai:UnsupportedProbe() end
  if mode==3 then for i=1,25 do goal:AddSubGoal(2000,1) end return end
  if mode==4 then
    for i=1,20 do
      goal:AddSubGoal(2000,1)
      if i==2 then i=20 end
    end
    return
  end
  if mode==5 then ai:SetTimer(0,10) end
  if mode==6 then
    if ai:IsFinishTimer(0) then goal:AddSubGoal(2000,1) else goal:AddSubGoal(2000,2) end
    return
  end
  if mode==7 then probe_counter=probe_counter+1;goal:AddSubGoal(2000,probe_counter);return end
  if mode==8 then goal:AddSubGoal(2000,ai:GetTimer(0));return end
  if mode==9 then
    ai:SetNumber(1,7);goal:SetNumber(1,9)
    ai:SetTimer(1,10);goal:SetTimer(1,20)
    goal:AddSubGoal(2000,ai:GetNumber(1));goal:AddSubGoal(2000,goal:GetNumber(1))
    goal:AddSubGoal(2000,ai:GetTimer(1));goal:AddSubGoal(2000,goal:GetTimer(1));return
  end
  if mode==10 then goal:AddSubGoal(2000,-1);return end
  if mode==11 then
    goal:AddSubGoal(2000,2,0,false,nil)
    goal:AddSubGoal_Front(2000,1,true,nil,0);return
  end
  if mode==12 then goal:AddSubGoal(2000,1,ai:GetDist(0),ai:GetDistXZ(0));return end
  local n=ai:GetNumber(0)+1
  ai:SetNumber(0,n)
  goal:AddSubGoal(2000,n)
end
function Probe_Interupt(ai,goal)
  if ai:IsInterupt(2) then goal:ClearSubGoal();goal:AddSubGoal(2000,1);return true end
  return false
end
function OnIf_123456(ai,goal,code)
  ai:SetNumber(2,code);goal:AddSubGoal(2000,ai:GetNumber(2))
end
)");
    const std::string battle=std::to_string(goal)+"_battle.lua";
    const char* names[]={"goal_list.lua","logic_list.lua","ai_define.lua","event_list.lua",
                        "common_battle_func.lua","common_logic_func.lua","common_func2.lua","common_func.lua",battle.c_str()};
    const uint32_t start=32+9*112,total=start+common.size()+script.size();
    std::vector<unsigned char> v(total);std::memcpy(v.data(),"DSAI",4);
    probeU32(v,4,1);probeU32(v,8,32);probeU32(v,12,112);probeU32(v,16,9);probeU32(v,20,total);
    for(unsigned i=0;i<9;++i) {
        const size_t at=32+i*112;std::strcpy(reinterpret_cast<char*>(v.data()+at),i<8?"aiCommon":archive);
        std::strcpy(reinterpret_cast<char*>(v.data()+at+32),names[i]);
        probeU32(v,at+96,i);probeU32(v,at+100,i<8?start:start+common.size());
        const auto& b=i<8?common:script;probeU32(v,at+104,b.size());probeU32(v,at+108,ds::crc32(b.data(),b.size()));
    }
    std::memcpy(v.data()+start,common.data(),common.size());std::memcpy(v.data()+start+common.size(),script.data(),script.size());
    probeU32(v,24,ds::crc32(v.data()+32,9*112));probeU32(v,28,ds::crc32(v.data()+start,total-start));return v;
}
