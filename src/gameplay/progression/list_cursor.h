#pragma once
namespace ds::gameplay {
// The cursor of a list whose rows are rebuilt from the player's state on every use.
struct ListCursor {
    unsigned index=0;
    // One row wraps around, a page stops at the ends.
    void move(int rows,unsigned count) {
        if(!count){index=0;return;}
        if(index>=count)index=count-1;
        const int next=int(index)+rows;
        if(rows==1 || rows==-1)index=unsigned((next+int(count))%int(count));
        else index=unsigned(next<0?0:next>=int(count)?int(count)-1:next);
    }
};
} // namespace ds::gameplay
