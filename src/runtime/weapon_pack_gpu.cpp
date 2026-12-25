// GPU copies of the player's weapon class packs: the meshes of the weapons that are not baked into
// c0000 (Equipment.pack_bit), drawn with the player's skin and transform. See actor_integration.h.
#include "actor_integration.h"
#include "player_files.h"
#include "app/app_platform.h"
#include <cstdio>
#include <cstdlib>
#include <new>
namespace ds::runtime {
using namespace ds::app;

namespace {
// gpu.data is the copy's own CharacterData in `tables` (freeCharacter reads only its texture count),
// so a released copy frees itself whatever became of the pack or the live slot.
void freeSlot(Renderer* r,WeaponPackGpuSlot& slot) {
    r->freeCharacter(&slot.gpu);
    std::free(slot.tables);
    slot=WeaponPackGpuSlot();
}

constexpr uint32_t align16(uint32_t n){return (n+15u)&~15u;}
bool batchInParts(const CharacterData& pack,const dsf::SkinBatch& b,CharacterDisplayMask parts) {
    return b.material<pack.material_count && characterPartVisible(pack.materials[b.material].reserved,parts);
}

// The VDAT section of the pack file (its offset and size): the core block no longer holds it. Only
// the file the pack was loaded from: its header (file_size, meta_crc32, ...) equals the one the core
// block kept, and the file is that size. Null on success, else why not.
const char* vertexSection(FILE* f,const CharacterData& pack,uint32_t* offset,uint32_t* size) {
    dsf::FileHeader h;
    if(std::fread(&h,sizeof(h),1,f)!=1)return "read";
    if(!pack.data || std::memcmp(&h,pack.data,sizeof(h)) || std::fseek(f,0,SEEK_END) || std::ftell(f)!=long(h.file_size))
        return "file-changed";
    if(h.magic!=dsf::kCharMagic || h.section_table_offset!=sizeof(h) || h.section_count>64 ||
       std::fseek(f,long(sizeof(h)),SEEK_SET))return "bad-file";
    for(uint32_t i=0;i<h.section_count;++i) {
        dsf::SectionEntry e;
        if(std::fread(&e,sizeof(e),1,f)!=1)return "read";
        if(e.type==dsf::kSecCharVertexData && uint64_t(e.offset)+e.size<=h.file_size){*offset=e.offset;*size=e.size;return nullptr;}
    }
    return "no-vertices";
}

// The parts' copy of `pack`: one malloc block (*tables) with its CharacterData, batches, materials
// and textures, and its vertices and indices (m->vdat) read from the pack file at 16-byte aligned
// offsets straight into the linear block the upload keeps (allocCharacterVertices; no normal-heap
// staging). Event-driven (an equipment or view change), never per frame. Null on a missing part, a
// bad range, another file than the one loaded, a read error or no memory (*why says which).
CharacterData* buildPartMesh(Renderer* r,const CharacterData& pack,const char* path,CharacterDisplayMask parts,void** tables,
                             float* read_ms,const char** why) {
    *tables=nullptr;*read_ms=0;*why="no-part";
    uint32_t batches=0,materials=0,textures=0,bytes=0;
    // pack material -> copy material, pack texture -> copy texture (0xFFFF: unused)
    uint16_t material_map[256],texture_map[256];
    if(pack.material_count>256 || pack.texture_count>256)return nullptr;
    std::memset(material_map,0xFF,sizeof(material_map));std::memset(texture_map,0xFF,sizeof(texture_map));
    for(uint32_t i=0;i<pack.batch_count;++i) {
        const dsf::SkinBatch& b=pack.batches[i];
        if(!batchInParts(pack,b,parts))continue;
        bytes+=align16(b.vertex_count*dsf::kSkinnedStride)+align16(b.index_count*2u);++batches;
        if(material_map[b.material]!=0xFFFF)continue;
        material_map[b.material]=uint16_t(materials++);
        for(uint16_t t:pack.materials[b.material].tex)
            if(t!=dsf::kNoTexture) {
                if(t>=pack.texture_count)return nullptr;
                if(texture_map[t]==0xFFFF)texture_map[t]=uint16_t(textures++);
            }
    }
    if(!bytes)return nullptr;
    *why="no-memory";
    const size_t table_bytes=sizeof(CharacterData)+batches*sizeof(dsf::SkinBatch)+materials*sizeof(dsf::Material)+
                             textures*sizeof(dsf::TextureEntry);
    uint8_t* block=static_cast<uint8_t*>(std::malloc(table_bytes));
    uint8_t* vdat=block?r->allocCharacterVertices(bytes):nullptr;
    if(!block || !vdat){std::free(block);r->freeCharacterVertices(vdat);return nullptr;}
    const uint64_t started=ticks();
    FILE* f=std::fopen(path,"rb");
    uint32_t section=0,section_size=0;
    *why=f?vertexSection(f,pack,&section,&section_size):"open";
    bool ok=!*why;
    auto* m=new(block) CharacterData();
    auto* mb=reinterpret_cast<dsf::SkinBatch*>(block+sizeof(CharacterData));
    auto* mm=reinterpret_cast<dsf::Material*>(mb+batches);
    auto* mt=reinterpret_cast<dsf::TextureEntry*>(mm+materials);
    uint32_t at=0,n=0;
    auto read=[&](uint32_t from,uint32_t count) {  // padding stays zero
        std::memset(vdat+at,0,align16(count));
        const bool fits=uint64_t(from)+count<=section_size &&
                        (!count || (!std::fseek(f,long(section+from),SEEK_SET) && std::fread(vdat+at,1,count,f)==count));
        at+=align16(count);
        return fits;
    };
    for(uint32_t i=0;ok && i<pack.batch_count;++i) {
        const dsf::SkinBatch& b=pack.batches[i];
        if(!batchInParts(pack,b,parts))continue;
        dsf::SkinBatch& out=mb[n++];
        out=b;out.material=material_map[b.material];
        out.vertex_offset=at;ok=read(b.vertex_offset,b.vertex_count*dsf::kSkinnedStride);
        out.index_offset=at;ok=ok && read(b.index_offset,b.index_count*2u);
    }
    if(f)std::fclose(f);
    *read_ms=msSince(started);
    if(!ok){if(!*why)*why="read";std::free(block);r->freeCharacterVertices(vdat);return nullptr;}
    for(uint32_t i=0;i<pack.material_count;++i)if(material_map[i]!=0xFFFF) {
        dsf::Material& c=mm[material_map[i]];
        c=pack.materials[i];
        for(uint16_t& t:c.tex)if(t!=dsf::kNoTexture)t=texture_map[t];
    }
    for(uint32_t i=0;i<pack.texture_count;++i)if(texture_map[i]!=0xFFFF)mt[texture_map[i]]=pack.textures[i];
    m->info=pack.info;m->bones=pack.bones;m->bone_count=pack.bone_count;
    m->batches=mb;m->batch_count=batches;m->materials=mm;m->material_count=materials;
    m->textures=mt;m->texture_count=textures;m->vdat=vdat;m->vdat_size=bytes;
    *tables=block;
    return m;
}
// No longer drawn from here on; the previous frame may still read its vertices and textures, so the
// memory goes after the next beginFrame (releasePlayerWeaponPackGpu), like a sleeping unit's upload.
void detach(Actors* A,Renderer* r,WeaponPackGpuSlot& slot,const char* reason) {
    if(slot.gpu.data) {
        const uint32_t bytes=slot.gpu.gpu_bytes;const unsigned group=slot.group;
        if(A->weapon_pack_gpu_pending<int(Actors::kWeaponPackGpuPending)) {
            A->weapon_pack_gpu_released[A->weapon_pack_gpu_pending++]=slot;
        } else {
            r->waitIdle();freeSlot(r,slot);  // more releases than slots between two frames: never expected
        }
        logf("player weapon pack gpu group=%u event=release bytes=%lu reason=%s pending=%d",
             group,(unsigned long)bytes,reason,A->weapon_pack_gpu_pending);
    }
    slot=WeaponPackGpuSlot();
}
bool packFile(const Actors* A,uint8_t group,char* dir,size_t dir_size,char* path,size_t path_size) {
    char file[24];
    std::snprintf(file,sizeof(file),"wp_a%02u.dsa",unsigned(group));
    const int length=playerFileDir(A->weapon_packs.packDir(),file,dir,dir_size)?std::snprintf(path,path_size,"%s/%s",dir,file):0;
    return length>0 && size_t(length)<path_size;
}
void logUpload(const WeaponPackGpuSlot& slot,const char* why) {
    const bool ok=slot.gpu.data;
    logf("player weapon pack gpu group=%u event=upload result=%s reason=%s parts=%llx bytes=%lu vertex_bytes=%lu batches=%lu/%lu textures=%lu/%lu read_ms=%.2f ms=%.2f linear_free=%lu",
         unsigned(slot.group),ok?"ok":"failed",why,(unsigned long long)slot.parts,(unsigned long)slot.gpu.gpu_bytes,
         (unsigned long)slot.vertex_bytes,(unsigned long)(ok?slot.gpu.data->batch_count:0),(unsigned long)slot.data->batch_count,
         (unsigned long)(ok?slot.gpu.data->texture_count:0),(unsigned long)slot.data->texture_count,double(slot.read_ms),double(slot.ms),
         (unsigned long)linearSpaceFree());
}
// The next texture of an upload in progress. A missing or bad file leaves that texture out, as at a map load.
void importNextTexture(Actors* A,Renderer* r,WeaponPackGpuSlot& slot) {
    const uint64_t started=ticks();
    const uint32_t i=slot.next_texture++;
    char dir[224],path[256];
    if(packFile(A,slot.group,dir,sizeof(dir),path,sizeof(path)) &&
       std::snprintf(path,sizeof(path),"%s/%s.t3x",dir,slot.gpu.data->textures[i].file)<int(sizeof(path)))
        if(FILE* f=std::fopen(path,"rb")){r->importCharacterTexture(*slot.gpu.data,i,f,nullptr,0,&slot.gpu);std::fclose(f);}
    const float ms=msSince(started);
    slot.ms+=ms;
    logf("player weapon pack gpu group=%u event=texture %lu/%lu ms=%.2f",unsigned(slot.group),(unsigned long)slot.next_texture,
         (unsigned long)slot.gpu.data->texture_count,double(ms));
    if(slot.ready())logUpload(slot,"-");
}
}  // namespace

bool packWeaponPresent(const CharacterData& pack,const CharacterData& view,uint32_t item) {
    const auto* e=supportedEquipment(item);
    if(!e || e->pack_bit>=64 || !e->pack_group)return false;
    bool material=false;
    for(uint32_t i=0;i<pack.material_count;++i)material|=pack.materials[i].reserved==uint32_t(e->pack_bit)+1u;
    if(!material)return false;
    // A weapon's blade: declared by its pack and read by the attack sweeps through the view.
    return !supportedMelee(e) || (playerWeaponBlade(pack,item)>=0 && playerWeaponBlade(view,item)>=0);
}

void syncPlayerWeaponPackGpu(Actors* A,Renderer* r,uint32_t right,uint32_t left,bool in_steps) {
    PackMeshWant wants[2];uint32_t n=0;
    for(uint8_t group:{weaponPackGroup(right),weaponPackGroup(left)}) {
        // Only a pack that holds the mesh of an equipped item: a baked weapon of a pack group (the
        // Bandit's Knife in a20) draws from c0000 and needs no copy of the pack's other meshes.
        const CharacterDisplayMask parts=packDisplayMask(group,right,left)|leftWeaponPackMask(group,left);
        if(!group || !parts || (n && wants[0].group==group))continue;
        wants[n++]={group,parts};
    }
    syncPlayerWeaponPackGpu(A,r,wants,n,in_steps);
}

void syncPlayerWeaponPackGpu(Actors* A,Renderer* r,const PackMeshWant* wants,uint32_t count,bool in_steps) {
    if(!A->weapon_packs_active)return;
    for(auto& slot:A->weapon_pack_gpu) {
        if(!slot.group)continue;
        CharacterDisplayMask parts=0;bool wanted=false;
        for(uint32_t i=0;i<count;++i)if(wants[i].group==slot.group){wanted=true;parts=wants[i].parts;}
        if(A->weapon_packs.pack(slot.group)!=slot.data)detach(A,r,slot,"left-view");
        else if(!wanted || !parts)detach(A,r,slot,"unequipped");
        else if(parts!=slot.parts)detach(A,r,slot,"parts-changed");  // another item of the same pack
    }
    for(auto& slot:A->weapon_pack_gpu)while(slot.gpu.data && !slot.ready()) {
        importNextTexture(A,r,slot);
        if(in_steps)return;
    }
    for(uint32_t i=0;i<count;++i) {
        const uint8_t group=wants[i].group;
        if(!group || !wants[i].parts)continue;
        const CharacterData* pack=A->weapon_packs.pack(group);
        if(!pack || !pack->batch_count)continue;  // not in the view yet, or no mesh
        WeaponPackGpuSlot* slot=nullptr;bool held=false;
        for(auto& s:A->weapon_pack_gpu){held|=s.group==group;if(!slot && !s.group)slot=&s;}
        if(held || !slot)continue;
        const uint64_t started=ticks();
        char dir[224],path[256];
        void* tables=nullptr;float read_ms=0;const char* why="path";
        CharacterData* mesh=packFile(A,group,dir,sizeof(dir),path,sizeof(path))?
            buildPartMesh(r,*pack,path,wants[i].parts,&tables,&read_ms,&why):nullptr;
        // The upload keeps the vertex block (freed with it, or at once when it fails).
        const bool ok=mesh && r->beginCharacterUpload(*mesh,&slot->gpu,true);
        if(mesh){if(!ok && !why)why="upload";mesh->vdat=nullptr;}
        // A failed upload leaves slot->gpu empty: not retried until the parts change, the item is
        // unequipped or the pack leaves the view.
        if(!ok){std::free(tables);tables=nullptr;slot->gpu=CharacterGpu();}
        slot->group=group;slot->data=pack;slot->parts=wants[i].parts;slot->tables=tables;
        slot->vertex_bytes=ok?mesh->vdat_size:0;slot->next_texture=0;slot->read_ms=read_ms;slot->ms=msSince(started);
        if(!ok || slot->ready())logUpload(*slot,ok?"-":why);
        if(in_steps)return; // one part of one upload per frame
        while(ok && !slot->ready())importNextTexture(A,r,*slot);
    }
}

namespace {
void freeArmor(Renderer* r,ArmorPackSlot& slot) {
    r->freeCharacter(&slot.gpu);freeCharacter(&slot.data);slot=ArmorPackSlot();
}
// The previous frame may still draw it: freed after the next beginFrame.
void releaseArmor(Actors* A,Renderer* r,ArmorPackSlot& slot) {
    if(A->armor_packs_pending<int(sizeof(A->armor_packs_released)/sizeof(A->armor_packs_released[0]))) {
        auto& released=A->armor_packs_released[A->armor_packs_pending++];
        released=slot;
        if(released.gpu.data)released.gpu.data=&released.data;  // as a released weapon rig (weapon_rig.cpp)
    } else {r->waitIdle();freeArmor(r,slot);}
    slot=ArmorPackSlot();
}
}  // namespace

bool playerArmorPackAvailable(const Actors* A,uint32_t armor) {
    char file[24];
    std::snprintf(file,sizeof(file),"ar_%lu.dsa",(unsigned long)gameplay::player_body_source::packArmor(armor));
    return playerFileExists(A->weapon_packs.packDir(),file);
}

bool syncPlayerArmorPacks(Actors* A,Renderer* r,const uint32_t armor[4]) {
    bool ok=true;
    for(unsigned i=0;i<4;++i) {
        auto& slot=A->armor_packs[i];
        const uint32_t want=gameplay::player_body_source::packArmor(armor[i]);  // every level has one mesh
        if(slot.armor==want)continue;
        if(slot.armor) {
            logf("player armor pack armor=%lu event=release",(unsigned long)slot.armor);
            releaseArmor(A,r,slot);
        }
        if(!want)continue;
        slot.armor=want;
        const uint64_t started=ticks();
        char file[24],dir[224],path[256];const char* why="path";
        std::snprintf(file,sizeof(file),"ar_%lu.dsa",(unsigned long)want);
        const int length=playerFileDir(A->weapon_packs.packDir(),file,dir,sizeof(dir))?
            std::snprintf(path,sizeof(path),"%s/%s",dir,file):0;
        if(length>0 && size_t(length)<sizeof(path)) {
            why=loadCharacter(path,&slot.data)!=LoadError::None?"load":
                !r->loadCharacter(slot.data,dir,&slot.gpu)?"upload":nullptr;
        }
        if(why){r->freeCharacter(&slot.gpu);freeCharacter(&slot.data);slot.gpu=CharacterGpu();slot.failed=true;ok=false;}
        else releaseCharacterUploadData(&slot.data);
        logf("player armor pack armor=%lu event=load result=%s bytes=%lu gpu=%lu ms=%.2f linear_free=%lu",
             (unsigned long)want,why?why:"ok",(unsigned long)slot.data.size,(unsigned long)slot.gpu.gpu_bytes,
             msSince(started),(unsigned long)linearSpaceFree());
    }
    return ok;
}

void syncPlayerDisguise(Actors* A,Renderer* r,const char* map_dir,bool worn) {
    auto& slot=A->disguise;
    if(worn==(slot.armor!=0))return;
    if(!worn){releaseArmor(A,r,slot);logf("player disguise event=release");return;}
    slot.armor=1;
    const uint64_t started=ticks();
    char dir[224],path[256];const char* why="path";Mat34 bones[Actors::kDisguiseBones];
    if(std::snprintf(dir,sizeof(dir),"%s/disguise",map_dir)<int(sizeof(dir)) &&
       std::snprintf(path,sizeof(path),"%s/disguise.dsa",dir)<int(sizeof(path)))
        why=loadCharacter(path,&slot.data)!=LoadError::None?"load":
            slot.data.bone_count>Actors::kDisguiseBones || !slot.data.anim_count?"bones":
            !r->loadCharacter(slot.data,dir,&slot.gpu)?"upload":nullptr;
    if(why){r->freeCharacter(&slot.gpu);freeCharacter(&slot.data);slot.gpu=CharacterGpu();slot.failed=true;}
    else {evaluatePose(slot.data,0,0,bones,A->disguise_skin);releaseCharacterUploadData(&slot.data);}
    logf("player disguise event=load result=%s gpu=%lu ms=%.2f linear_free=%lu",why?why:"ok",(unsigned long)slot.gpu.gpu_bytes,
         msSince(started),(unsigned long)linearSpaceFree());
}

void releasePlayerWeaponPackGpu(Actors* A,Renderer* r,bool all) {
    for(int i=0;i<A->weapon_pack_gpu_pending;++i)freeSlot(r,A->weapon_pack_gpu_released[i]);
    A->weapon_pack_gpu_pending=0;
    for(int i=0;i<A->armor_packs_pending;++i)freeArmor(r,A->armor_packs_released[i]);
    A->armor_packs_pending=0;
    releasePlayerWeaponRigs(A,r,all);
    if(all)for(auto& slot:A->armor_packs)if(slot.armor) {
        logf("player armor pack armor=%lu event=release reason=unload",(unsigned long)slot.armor);
        freeArmor(r,slot);
    }
    if(all && A->disguise.armor)freeArmor(r,A->disguise);
    if(!all)return;
    for(auto& slot:A->weapon_pack_gpu)if(slot.group) {
        if(slot.gpu.data)logf("player weapon pack gpu group=%u event=release bytes=%lu reason=unload pending=0",
                              unsigned(slot.group),(unsigned long)slot.gpu.gpu_bytes);
        freeSlot(r,slot);
    }
}

uint32_t playerWeaponPackDraws(const Actors* A,uint32_t right,uint32_t left,PlayerPackDraw* out,uint32_t capacity) {
    uint32_t n=0;
    if(!A->weapon_packs_active)return 0;
    for(const auto& slot:A->weapon_pack_gpu) {
        if(!slot.group || !slot.ready() || n>=capacity)continue;
        const CharacterDisplayMask mask=packDisplayMask(slot.group,right,left);
        if(mask)out[n++]={&slot.gpu,slot.group,mask,false};
        // A right-hand weapon mesh held in the left hand: its own draw on the left-hand skin.
        const CharacterDisplayMask left_mask=leftWeaponPackMask(slot.group,left);
        if(left_mask && n<capacity && A->player_left_skin && A->left_hand_bone>=0)out[n++]={&slot.gpu,slot.group,left_mask,true};
    }
    return n;
}

bool updatePlayerLeftSkin(Actors* A) {
    if(A->player_model<0 || !A->player_skin || !A->player_left_skin || A->left_hand_bone<0 || A->right_hand_bone<0)return false;
    const uint32_t bones=A->models[A->player_model].data.bone_count;
    if(uint32_t(A->left_hand_bone)>=bones || uint32_t(A->right_hand_bone)>=bones)return false;
    std::memcpy(A->player_left_skin,A->player_skin,sizeof(Mat34)*bones);
    A->player_left_skin[A->right_hand_bone]=mul34(A->player_skin[A->left_hand_bone],A->left_hand_frame);
    return true;
}

CharacterDisplayMask playerLeftWeaponMask(Actors* A,uint32_t left) {
    const CharacterDisplayMask mask=leftWeaponDisplayMask(left);
    if(!mask || A->player_model<0)return 0;
    // The second c0000 draw shows only parts whose bit is set: a part-0 material (always drawn)
    // would draw twice, so such a model gets no left weapon draw.
    const CharacterData& c=A->models[A->player_model].data;
    const char* reason=A->left_hand_bone<0?"no-L_Weapon-frame":nullptr;
    for(uint32_t i=0;!reason && i<c.material_count;++i)if(!c.materials[i].reserved)reason="part-0-material";
    if(!reason)return mask;
    if(A->left_draw_refused_item!=left) {
        // Once per equipped item: a baked left weapon would otherwise vanish silently.
        A->left_draw_refused_item=left;
        logf("player left weapon draw refused item=%lu reason=%s model=%s",(unsigned long)left,reason,A->models[A->player_model].name);
    }
    return 0;
}
}  // namespace ds::runtime
