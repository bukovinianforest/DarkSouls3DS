#include "ds_lua_symbols.h"
#include "lobject.h"
#include "lstate.h"
#include "lopcodes.h"

static void visit(const Proto* p, int recursive, ds_lua_symbol_visitor visitor, void* user) {
  int i;
  for(i=0;i<p->sizecode;++i) {
    const Instruction code=p->code[i];
    const OpCode op=GET_OPCODE(code);
    if(op==OP_GETGLOBAL || op==OP_SETGLOBAL) {
      const int constant=GETARG_Bx(code);
      if(constant>=0 && constant<p->sizek && ttisstring(&p->k[constant]))
        visitor(user,getstr(tsvalue(&p->k[constant])),op==OP_SETGLOBAL);
    }
  }
  if(recursive)for(i=0;i<p->sizep;++i)visit(p->p[i],recursive,visitor,user);
}
int ds_lua_visit_globals(lua_State* L,int index,int recursive,ds_lua_symbol_visitor visitor,void* user) {
  const Closure* c;
  if(!lua_isfunction(L,index) || lua_iscfunction(L,index) || !visitor)return 0;
  c=(const Closure*)lua_topointer(L,index);
  visit(c->l.p,recursive,visitor,user);
  return 1;
}
