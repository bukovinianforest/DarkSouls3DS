#include "map_encounters.h"
#include "gameplay/combat/people_source.h"
#include "engine/core/crc32.h"
#include "engine/core/finite.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace ds::gameplay::map_encounter {
namespace {
constexpr uint32_t kMaxFile=256u<<10;
constexpr uint32_t kMaxRows=512;
Roster g_roster;

template<class T> bool bind(const uint8_t* file,const dsf::FileHeader& h,uint32_t type,const T** rows,uint32_t* count) {
    const auto* table=reinterpret_cast<const dsf::SectionEntry*>(file+h.section_table_offset);
    for(uint32_t i=0;i<h.section_count;++i) {
        const auto& s=table[i];
        if(s.type!=type)continue;
        if(s.offset%4 || s.count>kMaxRows*4 || uint64_t(s.count)*sizeof(T)!=s.size || uint64_t(s.offset)+s.size>h.meta_end)return false;
        *rows=reinterpret_cast<const T*>(file+s.offset);*count=s.count;
        return true;
    }
    return false;
}
bool terminated(const char* text,size_t size) { return text[0] && std::memchr(text,0,size); }
bool finite(const float* values,unsigned count) {
    for(unsigned i=0;i<count;++i)if(!ds::isFinite(values[i]))return false;
    return true;
}
bool valid(const dsf::EncounterNpc& n) {
    if(!terminated(n.part,sizeof(n.part)) || !terminated(n.model,sizeof(n.model)) || !n.key || n.attack_count>dsf::kMaxEncounterAttacks ||
       !finite(&n.hp,unsigned((sizeof(n)-offsetof(dsf::EncounterNpc,hp))/4)))return false;
    // eye and fov 0: a blind enemy (NpcThinkParam 279100, 335000, 353100).
    return n.hp>0 && n.eye>=0 && n.fov>=0 && n.radius>0 && n.radius<=10 && n.height>0 && n.height<=30;
}
}

void unload() {
    g_active=nullptr;++g_revision;
    std::free(people::g_people.rows);people::g_people=people::Table();
    std::free(g_roster.memory);std::free(g_roster.file);
    g_roster=Roster();
}

LoadError load(const char* path,uint32_t map) {
    unload();
    FILE* f=path?std::fopen(path,"rb"):nullptr;
    if(!f)return LoadError::FileNotFound;
    std::fseek(f,0,SEEK_END);const long size=std::ftell(f);std::fseek(f,0,SEEK_SET);
    if(size<long(sizeof(dsf::FileHeader)) || size>long(kMaxFile)){std::fclose(f);return LoadError::Truncated;}
    auto* file=static_cast<uint8_t*>(std::malloc(size_t(size)));
    if(!file){std::fclose(f);return LoadError::OutOfMemory;}
    const bool read=std::fread(file,1,size_t(size),f)==size_t(size);
    std::fclose(f);
    g_roster.file=file;
    auto fail=[](LoadError e){unload();return e;};
    if(!read)return fail(LoadError::ReadFailed);
    const auto& h=*reinterpret_cast<const dsf::FileHeader*>(file);
    if(h.magic!=dsf::kEncounterMagic)return fail(LoadError::BadMagic);
    if(h.version!=dsf::kEncounterVersion)return fail(LoadError::BadVersion);
    if(h.file_size!=uint32_t(size) || h.header_size!=sizeof(h) || h.section_table_offset!=sizeof(h))return fail(LoadError::Truncated);
    if(h.section_count>64 || sizeof(h)+h.section_count*sizeof(dsf::SectionEntry)>h.meta_end || h.meta_end>h.file_size)
        return fail(LoadError::BadSectionTable);
    if(crc32(file+sizeof(h),h.meta_end-sizeof(h))!=h.meta_crc32)return fail(LoadError::CrcMismatch);
    Roster& r=g_roster;r.map=map;r.whole=!world_maps::hasModule(map);
    const dsf::EncounterAttack* attacks=nullptr;const dsf::EncounterSlot* slots=nullptr;
    if(!bind(file,h,dsf::kSecEncounterNpcs,&r.rows,&r.count) || !bind(file,h,dsf::kSecEncounterAttacks,&attacks,&r.attack_count) ||
       !bind(file,h,dsf::kSecEncounterShots,&r.shots,&r.shot_count) || !bind(file,h,dsf::kSecEncounterLots,&r.lot_rows,&r.lot_count) ||
       !bind(file,h,dsf::kSecEncounterSlots,&slots,&r.slot_count))return fail(LoadError::MissingSection);
    if(!bind(file,h,dsf::kSecEncounterStances,&r.stances,&r.stance_count)){r.stances=nullptr;r.stance_count=0;} // older data
    if(!bind(file,h,dsf::kSecEncounterBosses,&r.bosses,&r.boss_count)){r.bosses=nullptr;r.boss_count=0;}
    if(!bind(file,h,dsf::kSecEncounterSpeakers,&r.speakers,&r.speaker_count)){r.speakers=nullptr;r.speaker_count=0;}
    if(!bind(file,h,dsf::kSecEncounterAnchors,&r.anchors,&r.anchor_count)){r.anchors=nullptr;r.anchor_count=0;}
    if(!bind(file,h,dsf::kSecEncounterSpawners,&r.spawners,&r.spawner_count)){r.spawners=nullptr;r.spawner_count=0;}
    if(!bind(file,h,dsf::kSecEncounterMutes,&r.mutes,&r.mute_count)){r.mutes=nullptr;r.mute_count=0;}
    if(!bind(file,h,dsf::kSecEncounterRates,&r.rates,&r.rate_count)){r.rates=nullptr;r.rate_count=0;}
    if(!bind(file,h,dsf::kSecEncounterHeals,&r.heals,&r.heal_count)){r.heals=nullptr;r.heal_count=0;}
    if(!bind(file,h,dsf::kSecEncounterBehaviors,&r.behaviors,&r.behavior_count)){r.behaviors=nullptr;r.behavior_count=0;}
    const dsf::EncounterHuman* humans=nullptr;uint32_t human_count=0;
    if(!bind(file,h,dsf::kSecEncounterHumans,&humans,&human_count)){humans=nullptr;human_count=0;}
    if(r.count>kMaxRows)return fail(LoadError::BadReference);
    // One block for the converted rows; the largest alignment comes first.
    const size_t npc_bytes=r.count*sizeof(Npc),lot_bytes=r.lot_count*sizeof(asylum_source::EnemyLootRow),
                 attack_bytes=r.attack_count*sizeof(combat_source::NpcAttack),
                 slot_bytes=r.slot_count*sizeof(asylum_source::EnemyLootSlot);
    r.memory=std::calloc(1,npc_bytes+attack_bytes+lot_bytes+slot_bytes+1);
    if(!r.memory)return fail(LoadError::OutOfMemory);
    auto* memory=static_cast<uint8_t*>(r.memory);
    auto* npcs=reinterpret_cast<Npc*>(memory);memory+=npc_bytes;
    auto* out_attacks=reinterpret_cast<combat_source::NpcAttack*>(memory);memory+=attack_bytes;
    auto* out_lots=reinterpret_cast<asylum_source::EnemyLootRow*>(memory);memory+=lot_bytes;
    auto* out_slots=reinterpret_cast<asylum_source::EnemyLootSlot*>(memory);
    for(uint32_t i=0;i<r.count;++i) {
        const auto& in=r.rows[i];
        if(!valid(in) || (i && in.key<=r.rows[i-1].key))return fail(LoadError::BadReference);
        Npc& n=npcs[i];
        n.part=in.part;n.model=in.model;n.entity=in.entity;n.key=in.key;n.mask=in.mask;n.souls=in.souls;
        n.count=uint8_t(in.attack_count);
        for(uint32_t k=0;k<in.attack_count;++k)n.clips[k]=in.clips[k];
        n.radius=in.radius;n.height=in.height;n.guard_start=in.guard_start;n.guard_end=in.guard_end;
        auto& v=n.profile;
        v.entity=in.key;v.npc=in.npc;v.think=in.think;v.goal=in.goal;v.offset=in.offset;v.hp=in.hp;
        for(unsigned k=0;k<7;++k)v.defense[k]=in.defense[k];
        v.eye=in.eye;v.fov=in.fov;v.no_respawn=(in.flags&dsf::kEncounterNoRespawn)!=0;
        v.stamina=in.stamina;v.stamina_regen=in.stamina_regen;v.guard=in.guard;v.guard_stability=in.guard_stability;
        v.admirer=(in.flags&dsf::kEncounterAdmirer)!=0;v.idle_clip=in.idle_clip;
        v.poise=in.poise;v.poise_recovery=in.poise_recovery;
    }
    for(uint32_t i=0;i<r.attack_count;++i) {
        const auto& in=attacks[i];
        if(!finite(&in.physical,6) || (i && in.id<=attacks[i-1].id))return fail(LoadError::BadReference);
        out_attacks[i]={in.id,in.physical,in.stamina,in.unblockable!=0,in.magic,in.fire,in.lightning,in.attribute,in.poise,in.damage_level,in.undodged!=0};
    }
    for(uint32_t i=0;i<r.shot_count;++i)
        if(!finite(&r.shots[i].speed,15) || (i && r.shots[i].bullet<=r.shots[i-1].bullet))return fail(LoadError::BadReference);
    for(uint32_t i=0;i<r.lot_count;++i) {
        const auto& in=r.lot_rows[i];
        if(find(npcs,r.count,&Npc::key,in.key)<0 || in.count>8 || uint64_t(in.first)+in.count>r.slot_count)return fail(LoadError::BadReference);
        out_lots[i]={in.key,in.lot,in.flag,uint16_t(in.first),uint8_t(in.count)};
    }
    for(uint32_t i=0;i<r.stance_count;++i)
        if(find(npcs,r.count,&Npc::key,r.stances[i].key)<0 || (i && r.stances[i].key<r.stances[i-1].key))return fail(LoadError::BadReference);
    for(uint32_t i=0;i<r.boss_count;++i) {
        const auto& b=r.bosses[i];
        const int row=find(npcs,r.count,&Npc::key,b.key);
        if(row<0 || !(r.rows[row].flags&dsf::kEncounterBoss) || !ds::isFinite(b.turn) || b.turn<0 || (i && b.key<=r.bosses[i-1].key))
            return fail(LoadError::BadReference);
    }
    for(uint32_t i=0;i<r.speaker_count;++i) {
        const auto& s=r.speakers[i];
        if(find(npcs,r.count,&Npc::key,s.key)<0 || !s.talk || !std::memchr(s.name,0,sizeof(s.name)) || (i && s.key<=r.speakers[i-1].key))
            return fail(LoadError::BadReference);
    }
    for(uint32_t i=0;i<r.anchor_count;++i) {
        const auto& a=r.anchors[i];
        if(!a.talk || !finite(a.position,4) || !std::memchr(a.name,0,sizeof(a.name)))return fail(LoadError::BadReference);
    }
    if(r.spawner_count>kMaxSpawners)return fail(LoadError::BadReference);
    for(uint32_t i=0;i<r.spawner_count;++i) {
        const auto& s=r.spawners[i];
        if(!s.key_count || s.key_count>32 || !s.place_count || s.place_count>4 || !s.most || !s.least_new || s.most_new<s.least_new ||
           !finite(&s.least_wait,2) || s.least_wait<0 || s.most_wait<s.least_wait || !finite(s.places[0],24))return fail(LoadError::BadReference);
        for(uint32_t k=0;k<s.key_count;++k)if(find(npcs,r.count,&Npc::key,s.keys[k])<0)return fail(LoadError::BadReference);
    }
    for(uint32_t i=0;i<r.mute_count;++i)
        if(find(r.bosses,r.boss_count,&dsf::EncounterBoss::key,r.mutes[i].key)<0 || r.mutes[i].group>9 || (i && r.mutes[i].key<r.mutes[i-1].key))
            return fail(LoadError::BadReference);
    for(uint32_t i=0;i<r.rate_count;++i) {
        const auto& in=r.rates[i];
        if(!finite(&in.health,14) || !(in.health>0) || !(in.stamina>0) || (i && in.npc<=r.rates[i-1].npc))return fail(LoadError::BadReference);
        for(unsigned k=0;k<12;++k)if((&in.attack[0])[k]<0)return fail(LoadError::BadReference);
    }
    for(uint32_t i=0;i<r.heal_count;++i) {
        const auto& in=r.heals[i];
        if(!finite(&in.share,3) || !(in.share>0 && in.share<=1) || !(in.interval>=.01f) || !(in.seconds>0) || (i && in.effect<=r.heals[i-1].effect))
            return fail(LoadError::BadReference);
    }
    for(uint32_t i=0;i<r.behavior_count;++i) {
        const auto& in=r.behaviors[i];
        if((in.attack!=0)==(in.bullet!=0) || (i && in.id<=r.behaviors[i-1].id) ||
           (in.attack?find(out_attacks,r.attack_count,&combat_source::NpcAttack::id,in.attack):
                      find(r.shots,r.shot_count,&dsf::EncounterShot::bullet,in.bullet))<0)return fail(LoadError::BadReference);
    }
    if(human_count) {
        people::g_people.rows=static_cast<people::Person*>(std::calloc(human_count,sizeof(people::Person)));
        if(!people::g_people.rows)return fail(LoadError::OutOfMemory);
    }
    for(uint32_t i=0;i<human_count;++i) {
        const auto& in=humans[i];
        const int row=find(npcs,r.count,&Npc::key,in.key);
        if(row<0 || !(r.rows[row].flags&dsf::kEncounterHuman) || !ds::isFinite(in.stamina_regen) || (i && in.key<=humans[i-1].key))
            return fail(LoadError::BadReference);
        const int own=find(r.rates,r.rate_count,&dsf::EncounterRates::npc,r.rows[row].npc);
        people::compute(in,&people::g_people.rows[i],&npcs[row],own<0?nullptr:&r.rates[own]);
        people::g_people.count=i+1;
    }
    for(uint32_t i=0;i<r.count;++i)
        if((r.rows[i].flags&dsf::kEncounterHuman) && !people::byKey(r.rows[i].key))return fail(LoadError::BadReference);
    for(uint32_t i=0;i<r.slot_count;++i) {
        const auto& in=slots[i];
        if(in.category>3)return fail(LoadError::BadReference);
        out_slots[i]={asylum_source::LootCategory(in.category),in.item,in.count,in.weight,in.flag};
    }
    r.npcs=npcs;r.attacks=out_attacks;r.lots=out_lots;r.slots=out_slots;
    g_active=&g_roster;++g_revision;
    return LoadError::None;
}
} // namespace ds::gameplay::map_encounter
