#pragma once
#include "visuals/fog_gate.h"
#include <cassert>
#include <cstdio>
#include <filesystem>
inline void writeFog(const std::filesystem::path& path,const ds::visuals::FogGateData& d) {
    using namespace ds;using namespace ds::visuals;
    const unsigned profiles=d.profile_count*sizeof(FogProfile),gates=d.count*sizeof(FogGateSource);
    uint32_t h[]={dsf::fourcc('F','G','X','2'),2,d.count,d.profile_count,profiles+gates,crc32(d.gates,gates,crc32(d.profiles,profiles))};
    FILE* f=fopen(path.c_str(),"wb");assert(f);
    assert(fwrite(h,sizeof(h),1,f)==1);
    assert(fwrite(d.profiles,1,profiles,f)==profiles&&fwrite(d.gates,1,gates,f)==gates);fclose(f);
}
