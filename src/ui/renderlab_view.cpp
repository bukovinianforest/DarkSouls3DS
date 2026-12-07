#include "renderlab_view.h"
#include <cstdio>
#include <cstring>
namespace ds::renderlab {
using namespace ds::ui;
static constexpr uint32_t bg=rgba(15,19,24),fg=rgba(229,232,235),muted=rgba(143,158,170),accent=rgba(216,177,92),bar=rgba(61,88,105);
View::View(){list_.attach({commands_,128,text_,sizeof(text_),nullptr,0});}
void View::status(const char* s){std::snprintf(message_,sizeof(message_),"%s",s?s:"");}
unsigned View::rows(Param out[4])const{
    switch(tab_){
        case 0:out[0]=Param::WorldLight;out[1]=Param::CharacterLight;out[2]=Param::KeyLight;return 3;
        case 1:out[0]=Param::FogAmount;out[1]=Param::FogRed;out[2]=Param::FogGreen;out[3]=Param::FogBlue;return 4;
        case 2:out[0]=Param::RgbGain;out[1]=Param::AlphaCutoff;out[2]=Param::TwoSided;return 3;
        case 3:out[0]=Param::Filter;out[1]=Param::Lightmaps;return 2;
        default:return 0;
    }
}
void View::edit(Owner& owner,const ViewInfo& info,Param p,float v){
    const auto& r=parameter(p);if(v<r.minimum)v=r.minimum;if(v>r.maximum)v=r.maximum;
    if(r.step==1)v=float(int(v-r.minimum+.5f))+r.minimum;
    if(!owner.set(scope_,p,v,info.map,info.material))status("Unsupported scope or capacity reached");
    else{owner.setOriginal(false);status("Modified; explicit Save to keep");}
}
void View::update(const UIInput& in,Owner& owner,const ViewInfo& info){
    if(!open_)return;
    if(in.pressed&kUiBack){toggle();return;}
    if(in.pressed&(kUiTabPrev|kUiTabNext)){tab_=(tab_+((in.pressed&kUiTabNext)?1:5))%6;selected_=0;drag_=-1;}
    Param fields[4];const unsigned n=rows(fields);
    if(n){
        if(in.pressed&kUiUp)selected_=(selected_+n-1)%n;
        if(in.pressed&kUiDown)selected_=(selected_+1)%n;
        if(in.pressed&(kUiLeft|kUiRight)){
            const Param p=fields[selected_];const auto v=scope_==Scope::Global?owner.preset().global:owner.resolve(info.map,scope_==Scope::Material?info.material:0);
            edit(owner,info,p,v.get(p)+((in.pressed&kUiRight)?1:-1)*parameter(p).step);
        }
    }
    if(in.touch_pressed){
        const int x=in.touch_x,y=in.touch_y;
        if(y<24){tab_=unsigned(x/53);if(tab_>5)tab_=5;selected_=0;drag_=-1;}
        else if(y>=44&&y<63&&tab_<4){scope_=Scope(x<106?0:x<212?1:2);drag_=-1;}
        else if(y>=188&&y<209){
            if(x<106){owner.reset(scope_,info.map,info.material);owner.setOriginal(false);status("Reset selected scope");}
            else if(x<212)owner.setOriginal(!owner.comparingOriginal());
            else toggle();
        }else if(tab_<4&&y>=66&&y<66+int(n)*28){selected_=unsigned((y-66)/28);drag_=int(selected_);}
        else if(tab_==2&&y>=153&&y<183){if(info.material_count)material_=(material_+info.material_count+(x<160?-1:1))%info.material_count;}
        else if(tab_==4&&y>=64&&y<184){
            const unsigned at=unsigned((y-64)/40)*2+unsigned(x>=160);
            static constexpr Command cmds[]={Command::Freeze,Command::Pause,Command::Bookmark,Command::Restore,Command::Before,Command::After};
            if(at<6)command_=cmds[at];
        }else if(tab_==5){
            if(y>=65&&y<100)slot_=unsigned(x/107)+1;
            if(y>=110&&y<151)command_=x<160?Command::Save:Command::Load;
        }
    }
    if(drag_>=0&&in.touch_held&&unsigned(drag_)<n){const Param p=fields[drag_];const auto& r=parameter(p);float t=(in.touch_x-12)/296.f;if(t<0)t=0;if(t>1)t=1;edit(owner,info,p,r.minimum+t*(r.maximum-r.minimum));}
    if(in.touch_released||!in.touch_held)drag_=-1;
}
const UiDrawList& View::build(const Owner& owner,const ViewInfo& info){
    list_.clear();list_.rect(0,0,320,240,bg);
    if(!open_){list_.text(12,16,"RenderLab - SELECT: tuner",accent);list_.text(12,40,info.map,fg);list_.text(12,64,"Ordinary game controls active",muted);return list_;}
    static const char* tabs[]={"LIGHT","FOG","MATL","TEX","INFO","PRESET"};
    for(unsigned i=0;i<6;++i){list_.rect(i*53,0,53,24,i==tab_?bar:bg);list_.text(i*53+4,8,tabs[i],i==tab_?accent:fg,49);}
    char line[128];std::snprintf(line,sizeof(line),"%s %s",info.map,owner.comparingOriginal()?"ORIGINAL":"MODIFIED");list_.text(8,30,line,fg,304);
    Param fields[4];const unsigned n=rows(fields);
    if(n){
        const char* scopes[]={"GLOBAL","MAP","MATERIAL"};for(unsigned i=0;i<3;++i)list_.text(i*106+8,48,scopes[i],unsigned(scope_)==i?accent:muted,98);
        const auto values=scope_==Scope::Global?owner.preset().global:owner.resolve(info.map,scope_==Scope::Material?info.material:0);
        for(unsigned i=0;i<n;++i){const Param p=fields[i];const auto& r=parameter(p);const float v=values.get(p);const int y=66+int(i)*28;
            std::snprintf(line,sizeof(line),"%s %.2f",r.label,double(v));list_.text(8,y,line,i==selected_?accent:fg,304);
            list_.rect(12,y+16,296,6,bar);list_.rect(12,y+16,int(296*(v-r.minimum)/(r.maximum-r.minimum)),6,accent);
        }
        if(tab_==2){std::snprintf(line,sizeof(line),"< %u/%u %016llx >",info.material_count?info.material_index+1:0,info.material_count,(unsigned long long)info.material);list_.text(8,155,line,fg,304);list_.text(8,170,info.material_name,muted,304);}
        if(tab_==3){list_.text(8,135,"Filter -1 source, 0 linear, 1 nearest",muted,304);list_.text(8,153,"No texture rebuild or quality change",muted,304);}
    }else if(tab_==4){
        const char* labels[]={info.frozen?"Unfreeze":"Freeze camera",info.paused?"Resume sim":"Pause sim","Bookmark","Restore camera","Capture before","Capture after"};
        for(unsigned i=0;i<6;++i){const int x=(i%2)*160,y=64+(i/2)*40;list_.frame(x+4,y,152,34,bar);list_.text(x+10,y+13,labels[i],fg,142);}
    }else{
        for(unsigned i=1;i<=3;++i){std::snprintf(line,sizeof(line),"Slot %u",i);list_.text((i-1)*107+20,78,line,slot_==i?accent:muted);}
        list_.frame(8,110,144,40,bar);list_.text(40,126,"SAVE",fg);list_.frame(168,110,144,40,bar);list_.text(200,126,"LOAD",fg);
        list_.text(8,161,"Explicit INI; separate RenderLab root",muted,304);
    }
    list_.text(8,194,"RESET       A/B        HIDE",accent,304);
    std::snprintf(line,sizeof(line),"%.1fms UI%.2f H%lu L%lu KiB",double(info.frame_ms),double(info.ui_ms),(unsigned long)(info.heap/1024),(unsigned long)(info.linear/1024));list_.text(8,214,line,muted,304);
    list_.text(8,230,message_,fg,304);return list_;
}
} // namespace ds::renderlab
