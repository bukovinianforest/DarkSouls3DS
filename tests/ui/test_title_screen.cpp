#include "ui/title_screen.h"
#include "ui/title_startup.h"
#include "gameplay/progression/save_location.h"
#include "engine/audio/audio_system.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
using namespace ds::ui;
using namespace ds::gameplay;
namespace {
unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#x);std::abort();}}while(0)
TitleInput accept(){TitleInput i{};i.accept=true;return i;}
TitleInput down(){TitleInput i{};i.down=true;return i;}
TitleInput back(){TitleInput i{};i.back=true;return i;}
std::string bytes(const std::string& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
void dump(const std::string& p,const UiSkin& skin,const TitleScreen& menu){
    std::ofstream f(p);f<<"{\"sprites\":[";
    for(uint32_t i=0;i<skin.spriteCount();++i){const auto& s=*skin.spriteAt(i);if(i)f<<',';
        f<<'['<<unsigned(s.page)<<','<<s.x<<','<<s.y<<','<<s.w<<','<<s.h<<']';}
    f<<"],\"fonts\":[";
    for(unsigned k=0;k<2;++k){if(k)f<<',';auto font=SkinFont(k);f<<"{\"page\":"<<skin.fontPage(font)<<",\"glyphs\":{";
        bool first=true;for(int c=32;c<127;++c)if(const auto* g=skin.glyph(font,uint8_t(c))){
            if(!first)f<<',';
            first=false;f<<'"'<<c<<"\":["<<g->x<<','<<g->y<<','<<unsigned(g->w)<<','<<unsigned(g->h)<<','<<int(g->left)<<','<<g->advance16<<']';}
        f<<"}}";
    }
    f<<"],\"screens\":[";
    const UiDrawList* lists[]={&menu.upper(),&menu.lower()};
    for(unsigned k=0;k<2;++k){if(k)f<<',';f<<'[';
        for(uint32_t j=0;j<lists[k]->count();++j){const auto& c=lists[k]->cmd(j);if(j)f<<',';
            f<<"{\"op\":"<<unsigned(c.op)<<",\"x\":"<<c.x<<",\"y\":"<<c.y<<",\"w\":"<<c.w<<",\"h\":"<<c.h
             <<",\"color\":"<<c.color<<",\"sprite\":"<<c.icon<<",\"font\":"<<unsigned(c.scale)<<",\"text\":"
             <<std::quoted(c.op==DrawOp::SkinText?lists[k]->textAt(c.text):"")<<'}';}
        f<<']';
    }f<<"]}\n";
}
void saves(){
    char temp[]="/tmp/ds-title-XXXXXX";CHECK(mkdtemp(temp));
    std::string dir=std::string(temp)+"/saves",path=dir+"/asylum_progress.bin";
    AsylumSaveData data{},loaded{};ProgressionState state;state.newGame();CHECK(state.initializeKnightEquipment());
    CHECK(!state.flag(11810002));
    state.setFlag(11810002,true);data.progression=state.snapshot();
    CHECK(inspectAsylumSave(temp,path.c_str(),&loaded,false)==SaveMigration::NewGame);
    CHECK(access(dir.c_str(),F_OK)!=0); // a probe must not create even a directory
    CHECK(prepareAsylumSave(temp,path.c_str(),&loaded,false)==SaveMigration::NewGame);
    CHECK(AsylumSaveCodec::saveFile(path.c_str(),data));const auto original=bytes(path);
    CHECK(inspectAsylumSave(temp,path.c_str(),&loaded,false)==SaveMigration::Existing);
    ProgressionState restored;CHECK(restored.restore(loaded.progression));CHECK(restored.flag(11810002));
    CHECK(bytes(path)==original);
    CHECK(AsylumSaveCodec::saveFile(path.c_str(),data));CHECK(bytes(path+".bak")==original);
    {std::ofstream f(path,std::ios::binary|std::ios::trunc);f<<"truncated";}
    CHECK(inspectAsylumSave(temp,path.c_str(),&loaded,false)==SaveMigration::Recovered);
    CHECK(bytes(path)=="truncated"); // read-only probe did not quarantine or recover
    CHECK(archiveAsylumSave(path.c_str()));CHECK(access(path.c_str(),F_OK)!=0);
    CHECK(bytes(path+".newgame-00/progress")=="truncated");CHECK(bytes(path+".newgame-00/progress.bak")==original);
    CHECK(AsylumSaveCodec::saveFile(path.c_str(),data));CHECK(archiveAsylumSave(path.c_str()));
    CHECK(bytes(path+".newgame-01/progress")==original);CHECK(bytes(path+".newgame-00/progress")=="truncated");
    {std::ofstream f(path);f<<"bad";}
    CHECK(inspectAsylumSave(temp,path.c_str(),&loaded,false)==SaveMigration::Corrupt);
    CHECK(bytes(path)=="bad");
    // Legacy source discovery must not perform migration before Continue is selected.
    const std::string legacy=std::string(temp)+"/asylum_progress.bin",next=std::string(temp)+"/next/save.bin";
    CHECK(AsylumSaveCodec::saveFile(legacy.c_str(),data));
    CHECK(inspectAsylumSave(temp,next.c_str(),&loaded)==SaveMigration::Migrated);
    CHECK(access(next.c_str(),F_OK)!=0);CHECK(bytes(legacy)==original);
    CHECK(!archiveAsylumSave(nullptr));
    // Refuse malformed/unfinished files as Continue candidates, preserving them on probe.
    CHECK(archiveAsylumSave(path.c_str()));
    {std::ofstream f(path+".tmp");f<<"pending";}
    CHECK(inspectAsylumSave(temp,path.c_str(),&loaded,false)==SaveMigration::Corrupt);
    CHECK(bytes(path+".tmp")=="pending");CHECK(archiveAsylumSave(path.c_str()));
    CHECK(bytes(path+".newgame-03/progress.tmp")=="pending");
    CHECK(AsylumSaveCodec::saveFile(path.c_str(),data));
    // A non-file backup blocks archival before any primary is moved.
    CHECK(mkdir((path+".bak").c_str(),0700)==0);
    CHECK(!archiveAsylumSave(path.c_str()));CHECK(bytes(path)==original);
    CHECK(!archiveAsylumSave(std::string(300,'x').c_str()));
    const std::string versioned=std::string(temp)+"/assets/v1";
    CHECK(mkdir((std::string(temp)+"/assets").c_str(),0700)==0);CHECK(mkdir(versioned.c_str(),0700)==0);
    ProgressionState different;different.newGame();CHECK(different.initializeKnightEquipment());
    AsylumSaveData other{};other.progression=different.snapshot();
    CHECK(AsylumSaveCodec::saveFile((versioned+"/asylum_progress.bin").c_str(),other));
    const std::string second=std::string(temp)+"/assets/v2";
    CHECK(mkdir(second.c_str(),0700)==0);
    CHECK(AsylumSaveCodec::saveFile((second+"/asylum_progress.bin").c_str(),data));
    CHECK(inspectAsylumSave(versioned.c_str(),next.c_str(),&loaded)==SaveMigration::Ambiguous);
    CHECK(access(next.c_str(),F_OK)!=0);CHECK(bytes(legacy)==original);
}
}
int main(int argc,char** argv){
    CHECK(std::strstr(titleConfigurationPaths(0x000400000D53D500ULL,true).first,"titles/000400000D53D500/"));
    for(uint64_t title:{0x000400000D53D100ULL,0x000400000D53D200ULL,0x000400000D53D300ULL,0x000400000D53D400ULL,0ULL})
        CHECK(!std::strcmp(titleConfigurationPaths(title,true).first,"sdmc:/3ds/DarkSouls3DS/config.ini"));
    CHECK(!std::strcmp(titleConfigurationPaths(0,false).first,"romfs:/config.ini"));
    CHECK(bundledDataRoot("romfs:/DarkSouls3ds"));
    for(const char* outside:{"sdmc:/3ds/DarkSouls3DS","romfs","","xromfs:/DarkSouls3ds"})CHECK(!bundledDataRoot(outside));
    CHECK(argc>=2);UiSkin skin;CHECK(skin.loadFile(argv[1])==SkinError::None);
    CHECK(skin.pageCount()==2);for(uint32_t i=0;i<skin.pageCount();++i)CHECK(skin.page(i).width<=512&&skin.page(i).height<=512);
    TitleScreen m;CHECK(m.initialize(skin,false,false,{}));CHECK(!m.canContinue());CHECK(m.selection()==0);
    if(argc>2)dump(std::string(argv[2])+"/main-new.json",skin,m);
    m.update(down());CHECK(m.update(accept())==TitleAction::None);CHECK(m.page()==TitlePage::Main);
    m.update(down());m.update(accept());CHECK(m.page()==TitlePage::Options);
    m.update(accept());CHECK(!m.options().sound);m.update(down());m.update(accept());CHECK(m.options().ambience_gain==1.25f);
    if(argc>2)dump(std::string(argv[2])+"/options.json",skin,m);
    m.update(back());CHECK(m.page()==TitlePage::Main);CHECK(m.update(accept())==TitleAction::NewGame);
    CHECK(m.initialize(skin,true,true,{}));CHECK(m.selection()==1);CHECK(m.update(accept())==TitleAction::Continue);
    if(argc>2)dump(std::string(argv[2])+"/main-continue.json",skin,m);
    TitleInput up{};up.up=true;m.update(up);CHECK(m.update(accept())==TitleAction::None);
    CHECK(m.page()==TitlePage::ConfirmNewGame);CHECK(m.selection()==0);
    if(argc>2)dump(std::string(argv[2])+"/confirm.json",skin,m);
    CHECK(m.update(accept())==TitleAction::None);CHECK(m.page()==TitlePage::Main);
    m.update(accept());m.update(down());CHECK(m.update(accept())==TitleAction::NewGame);
    m.update(back());TitleInput touch{};touch.touch=true;touch.touch_x=160;touch.touch_y=163;
    CHECK(m.update(touch)==TitleAction::None);CHECK(m.page()==TitlePage::Credits);
    if(argc>2)dump(std::string(argv[2])+"/credits.json",skin,m);
    CHECK(!m.lower().overflowed()&&!m.upper().overflowed());m.update(back());
    touch.touch_y=125;m.update(touch);CHECK(m.page()==TitlePage::Options);
    touch.touch_y=78;m.update(touch);CHECK(!m.options().sound);
    CHECK(m.initialize(skin,false,true,{}));m.update(accept());CHECK(m.page()==TitlePage::ConfirmNewGame);
    // Why there is no Continue: small, under the menu, on the screen, and only there.
    const auto shows=[&](const char* text,bool main){
        bool found=false;const auto& list=m.lower();
        for(uint32_t i=0;i<list.count();++i){const auto& c=list.cmd(i);
            if(c.op!=DrawOp::SkinText||std::strcmp(list.textAt(c.text),text))continue;
            found=true;CHECK(c.x>=4&&c.x+skin.textWidth(SkinFont::Small,text)<=316);}
        return found==main;
    };
    for(auto why:{SaveMigration::NewerVersion,SaveMigration::Development,SaveMigration::Ambiguous,SaveMigration::Corrupt,SaveMigration::IoError}){
        const char* text=saveRefusalText(why);CHECK(text&&m.initialize(skin,false,true,{},text));CHECK(shows(text,true));
        m.update(accept());CHECK(m.page()==TitlePage::ConfirmNewGame&&shows(text,false));
    }
    for(auto fine:{SaveMigration::Existing,SaveMigration::NewGame,SaveMigration::Migrated,SaveMigration::Recovered})CHECK(!saveRefusalText(fine));
    TitleOptions invalid{};invalid.ambience_gain=std::numeric_limits<float>::quiet_NaN();
    CHECK(m.initialize(skin,false,false,invalid));CHECK(m.options().ambience_gain==1);
    UiSkin missing;CHECK(!m.initialize(missing,false,false,{}));CHECK(m.update(accept())==TitleAction::Error);
    struct Backend:ds::AudioBackend{
        bool active=false;uint32_t voiceCount()const override{return 2;}
        bool upload(const ds::SoundBankData&)override{return true;}void release()override{active=false;}
        bool start(uint32_t,uint32_t,float,float)override{active=true;return true;}
        void setGains(uint32_t,float,float)override{}void stop(uint32_t)override{active=false;}
        bool playing(uint32_t)const override{return active;}
    }backend;
    const std::string audio_path=std::string(argv[1]).substr(0,std::string(argv[1]).find_last_of('/'))+"/title.dsb";
    ds::SoundBankData bank{};CHECK(ds::loadSoundBank(audio_path.c_str(),&bank)==ds::LoadError::None);
    CHECK(bank.event_count==3&&bank.sample_count==3);
    ds::AudioSystem audio;CHECK(audio.init(&backend,&bank));
    for(unsigned id:{100,200,400})CHECK(audio.play('f',id,dsf::kSoundAnyMaterial,ds::Vec3(0,0,0)));
    audio.shutdown();ds::freeSoundBank(&bank);
    saves();std::printf("Title tests: %u checks passed\n",checks);
}
