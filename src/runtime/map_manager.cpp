#include "map_manager.h"
#include <cstring>
#include <cmath>
namespace ds::runtime {
namespace {
bool makeRequest(const char* id,uint32_t spawn,MapRequest& out) {
    if (!id || std::strlen(id)!=12 || id[0]!='m') return false;
    for (unsigned i=1;i<12;++i) {
        if(i==3 || i==6 || i==9) { if(id[i]!='_')return false; }
        else if(id[i]<'0' || id[i]>'9')return false;
    }
    out={};std::memcpy(out.id,id,13);out.spawn_entity=spawn;
    return true;
}
}
bool MapManager::request(const char* id, uint32_t spawn) {
    if(changing_ || pending_ || !makeRequest(id,spawn,next_))return false;
    pending_=true;return true;
}
bool MapManager::returnAvailable(const char* id,uint32_t destination) {
    MapRequest request;
    if(!active_ || !host_ || changing_ || pending_ || !destination || !makeRequest(id,destination,request))return false;
    request.requires_collision=request.rollback_on_failure=true;
    return host_->available(request);
}
bool MapManager::requestReturn(const char* id,uint32_t destination,const Vec3& p,float yaw) {
    if(!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(yaw) ||
       !returnAvailable(id,destination) || !request(id,destination))return false;
    next_.requires_collision=next_.rollback_on_failure=true;
    current_.has_position=true;current_.position=p;current_.yaw=yaw;current_.spawn_entity=0;current_.end_action=false;
    return true;
}
bool MapManager::requestAdjacent(const char* id,const Vec3& p,float yaw,const Vec3& departure,bool end_action) {
    if(!active_ || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(yaw) ||
       !std::isfinite(departure.x) || !std::isfinite(departure.y) || !std::isfinite(departure.z) ||
       !std::strcmp(id? id:"",current_.id) || !request(id))return false;
    next_.has_position=true;next_.position=p;next_.yaw=yaw;next_.end_action=end_action;
    current_.has_position=true;current_.position=departure;current_.yaw=yaw;current_.spawn_entity=0;current_.end_action=end_action;
    return true;
}
MapChange MapManager::process(MapHost& host) {
    if (!pending_ || changing_) return MapChange::None;
    host_=&host;
    changing_=true;
    // Do not destroy a working map for a missing or unavailable dataset.
    if (!host.available(next_)) {
        pending_=changing_=false;next_={};return MapChange::Unavailable;
    }
    const MapRequest previous=current_;
    const bool rollback=active_ && (next_.has_position || next_.rollback_on_failure);
    auto restore=[&]() {
        if(!rollback)return;
        if(host.available(previous) && host.load(previous)) {
            if(host.activate(previous)) { current_=previous;active_=true;return; }
            host.suspend();
        }
        host.unload();current_={};active_=false;
    };
    if (active_) { host.suspend();host.unload();active_=false;current_={}; }
    if (!host.load(next_)) {
        host.unload();restore();pending_=changing_=false;next_={};return MapChange::LoadFailed;
    }
    if (!host.activate(next_)) {
        host.suspend();host.unload();restore();pending_=changing_=false;next_={};return MapChange::SpawnFailed;
    }
    current_=next_;next_={};active_=true;pending_=changing_=false;
    return MapChange::Ready;
}
bool MapManager::requestTransition(const char* id,uint32_t destination,const Vec3& p,float yaw) {
    if(!active_ || !destination || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
       !std::isfinite(yaw) || !std::strcmp(id?id:"",current_.id) || !request(id,destination))return false;
    next_.rollback_on_failure=true;
    current_.has_position=true;current_.position=p;current_.yaw=yaw;current_.spawn_entity=0;current_.end_action=false;
    return true;
}
void MapManager::shutdown(MapHost& host) {
    if (changing_) return;
    changing_=true;
    if (active_) { host.suspend();host.unload(); }
    active_=pending_=changing_=false;current_={};next_={};host_=nullptr;
}
} // namespace ds::runtime
