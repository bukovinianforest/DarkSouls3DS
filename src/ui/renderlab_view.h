#pragma once
#include "ui_draw_list.h"
#include "ui_types.h"
#include "engine/renderer/render_settings.h"
namespace ds::renderlab {
enum class Command : uint8_t {None,Save,Load,Freeze,Bookmark,Restore,Pause,Before,After};
struct ViewInfo {
    char map[16]{},material_name[48]{};
    uint64_t material=0;
    unsigned material_count=0,material_index=0;
    float frame_ms=0,ui_ms=0;
    uint32_t heap=0,linear=0,geometry=0,draws=0;
    bool frozen=false,paused=false,bookmark=false;
};
class View {
public:
    View();
    void update(const ds::ui::UIInput& input,Owner& owner,const ViewInfo& info);
    const ds::ui::UiDrawList& build(const Owner& owner,const ViewInfo& info);
    Command consume(){const auto c=command_;command_=Command::None;return c;}
    bool open()const{return open_;}
    void toggle(){open_=!open_;drag_=-1;}
    unsigned tab()const{return tab_;}
    Scope scope()const{return scope_;}
    unsigned slot()const{return slot_;}
    unsigned materialIndex()const{return material_;}
    void status(const char* text);
    const char* message()const{return message_;}
private:
    unsigned rows(Param out[4])const;
    void edit(Owner&,const ViewInfo&,Param,float);
    ds::ui::UiDrawList list_;
    ds::ui::DrawCmd commands_[128]{};
    char text_[2048]{};
    bool open_=true;
    unsigned tab_=0,selected_=0,slot_=1,material_=0;
    Scope scope_=Scope::Global;
    int drag_=-1;
    Command command_=Command::None;
    char message_[80]="L/R tabs | D-pad fine | X compare";
};
} // namespace ds::renderlab
