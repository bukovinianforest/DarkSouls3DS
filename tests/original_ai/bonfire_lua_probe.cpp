// Host source-evidence probe only. Execute original event_define/global_event
// bytecode with a recording proxy; no game saves, assets or runtime events mutate.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
struct Call {std::string method;std::vector<std::string> args;};
static std::vector<Call> calls;
static std::map<int,bool> flags;
static int variant=0;
static int record(lua_State* L) {
    const char* method=lua_tostring(L,lua_upvalueindex(1));Call c;c.method=method;
    for(int i=2;i<=lua_gettop(L);++i) {
        if(lua_isboolean(L,i))c.args.push_back(lua_toboolean(L,i)?"true":"false");
        else if(lua_isnumber(L,i))c.args.push_back(std::to_string(int(lua_tonumber(L,i))));
        else c.args.push_back(lua_isstring(L,i)?lua_tostring(L,i):"nil");
    }
    calls.push_back(c);
    if(c.method=="GetRandom"){lua_pushnumber(L,variant);return 1;}
    if(c.method=="IsCompleteEvent"){lua_pushboolean(L,flags[int(lua_tonumber(L,2))]);return 1;}
    if(c.method=="SetEventFlag")flags[int(lua_tonumber(L,2))]=lua_toboolean(L,3);
    return 0;
}
static int index(lua_State* L) {
    lua_pushvalue(L,2);lua_pushcclosure(L,record,1);return 1;
}
static void budget(lua_State* L,lua_Debug*) {luaL_error(L,"source probe instruction budget exceeded");}
static void check(bool value,const char* what) {
    if(!value){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}
}
static bool seen(const char* method,std::initializer_list<const char*> args) {
    for(const auto& c:calls)if(c.method==method && c.args==std::vector<std::string>(args.begin(),args.end()))return true;
    return false;
}
static void invoke(lua_State* L,const char* function) {
    calls.clear();lua_getglobal(L,function);lua_newtable(L);lua_newtable(L);
    lua_pushstring(L,"__index");lua_pushcfunction(L,index);lua_settable(L,-3);lua_setmetatable(L,-2);
    lua_pushnumber(L,1811960);lua_sethook(L,budget,LUA_MASKCOUNT,100000);
    if(lua_pcall(L,2,0,0)){std::fprintf(stderr,"%s: %s\n",function,lua_tostring(L,-1));std::exit(1);}
    for(const auto& c:calls) {
        std::printf("%s: %s",function,c.method.c_str());
        for(const auto& a:c.args)std::printf(" %s",a.c_str());std::puts("");
    }
}
int main(int argc,char** argv) {
    check(argc==3,"usage: bonfire_lua_probe event_define.luac global_event.luac");
    lua_State* L=lua_open();check(L,"Lua allocation");luaopen_base(L);lua_settop(L,0);
    for(int i=1;i<3;++i) {
        std::ifstream f(argv[i],std::ios::binary);std::vector<char> bytes{std::istreambuf_iterator<char>(f),{}};
        check(!bytes.empty(),"source file missing");
        check(!luaL_loadbuffer(L,bytes.data(),bytes.size(),argv[i]),"source bytecode load");
        lua_sethook(L,budget,LUA_MASKCOUNT,100000);
        if(lua_pcall(L,0,0,0)){std::fprintf(stderr,"source load: %s\n",lua_tostring(L,-1));return 1;}
    }
    invoke(L,"g_Initialize");
    check(seen("OnCheckEzStateMessage",{"4081","10000","OnEvent_BonfireLvUp","10"}),"TAE10 binding");
    invoke(L,"Lua_BonfireInjectAnim");
    check(seen("ForcePlayAnimation",{"10000","7699"}),"original Kindle clip");
    invoke(L,"OnEvent_BonfireLvUp");
    // The source Kindle function uses the prior seated bonfire's global entity.
    check(seen("Util_RequestLevelUp",{"0"}),"original Kindle native request");
    for(variant=0;variant<3;++variant) {
        invoke(L,"Lua_BonfireLoopAnimBegin");
        const std::string enter=std::to_string(7700+10*variant);
        check(seen("PlayAnimation",{"10000",enter.c_str()}),"source seated entry variant");
        invoke(L,"Lua_BonfireLoopAnimBegin_1");
        const std::string sit=std::to_string(7701+10*variant);
        check(seen("PlayLoopAnimation",{"10000",sit.c_str()}),"source seated variant");
        invoke(L,"Lua_BonfireLoopAnimEnd");
        const std::string leave=std::to_string(7702+10*variant);
        check(seen("ForcePlayAnimation",{"10000",leave.c_str()}),"source leaving variant");
    }
    invoke(L,"Lua_BonfireInjectAnim");flags[4079]=false;flags[4083]=false;
    invoke(L,"Lua_BonfireLoopAnimBegin_1");
    check(seen("PlayLoopAnimation",{"10000","7701"}),"Kindle resets source seated variant to zero");
    invoke(L,"OnEvent_BonfireLvUp");
    check(seen("Util_RequestLevelUp",{"1811960"}),"source remembered bonfire ID");
    lua_close(L);std::puts("PASS: original bonfire bytecode bindings and all three seated variants");
}
