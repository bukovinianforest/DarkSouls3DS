#include "adjacent_camera_collision.h"
#include <cstdlib>

namespace ds::gameplay {
LoadError AdjacentCameraCollision::load(const char* root,const Asset& asset) {
    shutdown();
    char path[192];
    const int n=std::snprintf(path,sizeof(path),"%s/%s",root?root:"",asset.relative_path?asset.relative_path:"");
    // Bound before reading or allocating: never stage a whole neighbouring map.
    if(n<0 || size_t(n)>=sizeof(path) || asset.bytes<sizeof(dsf::FileHeader) || asset.bytes>65536 ||
       !asset.triangles || asset.triangles>2048 || !asset.parts || asset.parts>8)return LoadError::BadReference;
    FILE* f=std::fopen(path,"rb");
    if(!f)return LoadError::FileNotFound;
    LoadError error=LoadError::None;
    uint8_t* buffer=nullptr;
    if(std::fseek(f,0,SEEK_END)!=0 || std::ftell(f)!=long(asset.bytes))error=LoadError::Truncated;
    else if(!(buffer=static_cast<uint8_t*>(std::malloc(asset.bytes))))error=LoadError::OutOfMemory;
    else error=readAt(f,0,buffer,asset.bytes);
    std::fclose(f);
    if(error==LoadError::None && crc32(buffer,asset.bytes)!=asset.crc)error=LoadError::CrcMismatch;
    if(error==LoadError::None)error=parseCollision(buffer,asset.bytes,&data_);
    if(error!=LoadError::None) { std::free(buffer);return error; }
    if(data_.vertex_count!=asset.vertices || data_.triangle_count!=asset.triangles ||
       data_.part_count!=asset.parts || data_.nav_triangle_count || data_.nav_vertex_count) {
        shutdown();return LoadError::BadReference;
    }
    if(!world_.init(&data_)) { shutdown();return LoadError::OutOfMemory; }
    return LoadError::None;
}
void AdjacentCameraCollision::shutdown() {
    active_=nullptr;contacts_={};
    world_.shutdown(); // stop borrowing before freeing its parsed buffer
    freeCollision(&data_);
}
bool AdjacentCameraCollision::raycast(const Vec3& origin,const Vec3& direction,float distance,SurfaceHit* out) const {
    ++contacts_.queries;
    SurfaceHit nearest;
    bool found=valid() && active_->raycast(origin,direction,distance,&nearest);
    RayHit adjacent;
    if(valid() && loaded() && world_.raycast(origin,direction,found?nearest.distance:distance,&adjacent) &&
       (!found || adjacent.t<nearest.distance)) {
        nearest={adjacent.t,adjacent.point,adjacent.normal,int(adjacent.part)};found=true;
        if(!contacts_.adjacent_hits || adjacent.t<contacts_.nearest) {
            contacts_.nearest=adjacent.t;contacts_.part=int(adjacent.part);
        }
        ++contacts_.adjacent_hits;
    }
    if(found && out)*out=nearest;
    return found;
}
} // namespace ds::gameplay
