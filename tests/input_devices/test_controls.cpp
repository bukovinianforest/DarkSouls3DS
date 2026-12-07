#include "ui/title_screen.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <string>
using namespace ds::ui;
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

int main(int argc,char** argv){
 assert(argc==3);UiSkin skin;assert(skin.loadFile(argv[1])==SkinError::None);
 TitleScreen m;assert(m.initialize(skin,true,true,{}));
 auto tap=[&](int x,int y){TitleInput i;i.touch=true;i.touch_x=x;i.touch_y=y;return m.update(i);};
 auto press=[&](int key){TitleInput i;i.back=key==0;i.accept=key==1;i.right=key==2;i.tab_right=key==3;i.down=key==4;return m.update(i);};
 tap(160,126);assert(m.page()==TitlePage::Options);tap(160,130);assert(m.page()==TitlePage::Controls);
 for(int mode=0;mode<3;++mode){
  tap(20+104*mode,15);assert(int(m.viewedDevice())==mode);
  for(int page=0;page<3;++page){
   for(int row=0;row<6;++row){tap(100,95+17*row);
    for(const UiDrawList* list:{&m.upper(),&m.lower()}){
     assert(!list->overflowed());for(unsigned k=0;k<list->hitCount();++k){auto h=list->hitAt(k);assert(h.x>=0&&h.y>=0&&h.x+h.w<=320&&h.y+h.h<=240);}
    }
   }
   if(page==0){tap(100,112);dump(std::string(argv[2])+"/controls-"+std::to_string(mode)+".json",skin,m);}
   press(3);
  }
 }
 ds::app::DeviceStatus status;status.model_known=true;status.mode=ds::app::DeviceMode::New;status.new_model=true;status.cstick_service=status.cstick_fresh=true;
 m.setDeviceStatus(status);tap(20,210);assert(m.viewedDevice()==ds::app::DeviceMode::New);press(2);assert(m.viewedDevice()==ds::app::DeviceMode::Cpp);
 // Browsing never changes detected mode/options/save; active button returns.
 tap(20,210);assert(m.viewedDevice()==ds::app::DeviceMode::New);dump(std::string(argv[2])+"/controls-active.json",skin,m);
 press(0);assert(m.page()==TitlePage::Options&&m.selection()==2);press(0);assert(m.page()==TitlePage::Main);
 assert(m.canContinue()&&m.options().sound&&m.options().ambience_gain==1);std::puts("Controls three layouts/navigation/bounds PASS; HOST draw lists, simulated status");
}
