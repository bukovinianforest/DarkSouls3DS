#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include "engine/anim/character.h"
#include "engine/scene/character_world.h"

namespace ds::gameplay {
// A scene of the game from data alone (tools/asset_converter/dsconv/story_scene.py, cutscene_<id>.dst, version 2): the people
// of each cut as local transforms of their models' bones, the props (moving map objects and pieces: root rows and, where
// bones move against the root, bones), the marks its effects stand on, fades and spoken lines. A cut whose scenery is another
// map's says so (elsewhere). The whole scene is in memory before it begins, so a change of cut touches no file. The camera and
// the sounds are the other scenes' own (CrowTransfer owns this one). start() allocates; everything after it does not.
// Files of version 1 are refused with a message that says so.
class StoryScene {
public:
    // Limits the scenes of the list need. Real maxima of the 62 scenes: cuts 13, people in a cut 11, marks 11, props 36, bones of a part 649
    // (the Bed of Chaos), models 5, file 2.2 MB; the limits leave room.
    static constexpr uint32_t kVersion=2,kMaxCuts=16,kMaxActors=12,kMaxMarks=16,kMaxProps=40,kMaxBones=768,kMaxModels=8;
    static constexpr size_t kMaxBytes=6u*1024u*1024u;
    static_assert(kMaxCuts<=0xFFFF && kMaxActors+kMaxMarks<=0xFFFF && kMaxProps<=0xFFFF && kMaxBones<=0xFFFF,"16-bit counts of the file");
    static_assert(kMaxBytes<=0x7FFFFFFFu && kMaxModels>=2,"the file size is a 32-bit offset");
    enum class Kind : uint16_t { FadeIn, FadeOut, Effect, Text };
    enum class PropKind : uint16_t { Object, Piece };
    struct Header { char magic[4];uint16_t version,cuts,actors,cues,props,turn;uint32_t scene,data_bytes,text_bytes,crc;float origin[3]; };
    // `origin`, `turn` (whole degrees about y of the game's space): the scene's camera file counts from there; the people and the props stand in the map's own coordinates.
    // `flags` bit 0 (kElsewhere): the scenery the cut shows is the map `map` (area*100+block), not the one it is played in.
    struct Cut { uint32_t id;float duration;uint16_t first_actor,actors,first_cue,cues,first_prop,props,flags,map;uint32_t groups[4]; };
    static constexpr uint16_t kElsewhere=1;
    // `offset` into the data: the bones, the root rows, the rows of what moves. No bones: a mark.
    struct Actor { char model[8];uint32_t skeleton;uint16_t bones,frames;float rate;uint32_t stride,offset; };
    // A moving map object or piece: its name in the MSB of map `map`, entity id (-1: none); the data as an actor's. `model`/`bones`
    // only where its bones move against its root (the model is bound like a person's).
    struct Prop { char name[16],model[8];int32_t entity;uint16_t map,kind;uint32_t skeleton;uint16_t bones,frames;float rate;uint32_t stride,offset; };
    // `link`: the actor of an effect (its row in the file), the line of a text (its first byte).
    struct Cue { uint16_t kind,reserved;uint32_t key,id;float start,end;uint32_t link; };
    // Scale: `scale` as it stands, `grows` its rows (kStill: none; one float, x alone, or three where `wide`).
    struct Bone { float q[4],t[3],scale[3];uint16_t turns,moves,grows,wide; };  // offsets in a row, kStill: as here
    struct Root { float t[3];int16_t q[4]; };
    static constexpr uint16_t kStill=0xFFFF;
    struct Person { const CharacterData* model=nullptr;const Mat34* skin=nullptr;CharTransform root{}; };
    struct PropShown { const char* name="";int32_t entity=-1;uint16_t map=0;PropKind kind=PropKind::Object;const CharacterData* model=nullptr;const Mat34* skin=nullptr;CharTransform root{}; };
    using Allocate=void*(*)(size_t);
    using Release=void(*)(void*);
    explicit StoryScene(Allocate a=std::malloc,Release r=std::free):allocate_(a),release_(r){}
    ~StoryScene(){shutdown();}
    StoryScene(const StoryScene&)=delete;
    StoryScene& operator=(const StoryScene&)=delete;

    bool load(const char* path,uint32_t scene);
    bool loadData(const uint8_t* bytes,size_t size,uint32_t scene);
    // The models the scene wants, each once; bind() takes them back and finds out whether they are the converted ones.
    uint32_t modelCount() const { return model_count_; }
    const char* modelName(uint32_t i) const { return i<model_count_?models_[i]:""; }
    bool bind(uint32_t i,const CharacterData* model);
    bool ready() const;
    void shutdown();
    bool loaded() const { return bytes_!=nullptr; }

    Vec3 origin() const { return {head_.origin[0],head_.origin[1],head_.origin[2]}; }
    float axesTurn() const { return -float(head_.turn)*(3.14159265f/180.f); }
    uint32_t cutCount() const { return bytes_?head_.cuts:0; }
    const Cut& cut(uint32_t i) const { return cuts_[i]; }
    // The cut's scenery is another map's: true, and its map id (area*100+block) in `map` when given.
    bool elsewhere(uint32_t cut,uint32_t* map=nullptr) const;
    uint32_t propCount(uint32_t cut) const { return cut<cutCount()?cuts_[cut].props:0; }
    // Prop `i` of a cut at one moment: root, and skins when it has bones (and `skins`). Valid until the next call for the same i;
    // null: no such prop, or the scene is not ready.
    const PropShown* prop(uint32_t cut,uint32_t i,float time,bool skins=true);
    // The people of a cut at one moment of it. Roots alone when `skins` is false.
    bool sample(uint32_t cut,float time,bool skins=true);
    uint32_t people() const { return people_; }
    const Person& person(uint32_t i) const { return shown_[i]; }
    // Where an effect of the cut burns now; false: not lit. `key` as in the map's placed effects.
    bool effect(uint32_t cut,float time,uint32_t key,Vec3* at) const;
    float darkness(uint32_t cut,float time) const;          // 1: all black
    const char* line(uint32_t cut,float time) const;        // null: nobody speaks
    size_t residentBytes() const { return size_+skin_bytes_; }
    const char* error() const { return error_; }
    static uint32_t skeletonCheck(const CharacterData& model);
private:
    bool parse(uint32_t scene);
    bool fail(const char* why);
    void root(uint16_t bones,uint16_t frames,uint32_t offset,float row,CharTransform* out) const;
    void posed(uint16_t bones,uint16_t frames,uint32_t stride,uint32_t offset,float row,const CharacterData* model,Mat34* skin);
    const CharacterData* bound(const char* name) const;
    bool track(uint16_t bones,uint16_t frames,float rate,uint32_t stride,uint32_t offset,const char* model);
    Allocate allocate_;Release release_;
    uint8_t* bytes_=nullptr;
    size_t size_=0,skin_bytes_=0;
    Header head_{};
    const Cut* cuts_=nullptr;const Actor* actors_=nullptr;const Prop* props_=nullptr;const Cue* cues_=nullptr;
    const uint8_t* data_=nullptr;const char* texts_=nullptr;
    char models_[kMaxModels][8]{};
    const CharacterData* bound_[kMaxModels]{};
    uint32_t model_count_=0,people_=0;
    Mat34* skins_=nullptr,*prop_skins_=nullptr,*world_=nullptr;
    Person shown_[kMaxActors]{};
    PropShown props_shown_[kMaxProps]{};
    const char* error_="none";
};
} // namespace ds::gameplay
