#pragma once
#include <cstdint>
// FaceGenParam1000..1009; male Menu_others133300..133309.
namespace ds::gameplay::appearance_source {
struct Face {uint16_t id;const char* name;};
inline constexpr Face kFaces[]={{1000,"Commoner"},{1001,"Delta Farmer"},{1002,"Astora Noble"},
    {1003,"Dragon Scholar"},{1004,"Thorolund Cleric"},{1005,"Jubilant Catarina"},
    {1006,"Dubious Carim"},{1007,"Classic Zena"},{1008,"Eerie Great Swamp"},{1009,"Far East Traveler"}};
inline constexpr unsigned kFaceCount=sizeof(kFaces)/sizeof(kFaces[0]);
inline const Face* face(uint16_t id){for(const auto& f:kFaces)if(f.id==id)return &f;return nullptr;}
inline bool valid(uint16_t id){return id==0 || face(id);} // 0 preserves pre-preset saves
}
