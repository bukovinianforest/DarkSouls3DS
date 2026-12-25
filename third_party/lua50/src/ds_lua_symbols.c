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

/* The number register `a` holds before instruction `at` of a chunk of LOADK, GETGLOBAL and SETGLOBAL only. */
static int constant(const Proto* p,int at,int a,lua_Number* out) {
  while(--at>=0) {
    const Instruction code=p->code[at];
    const TObject* k;
    if(GET_OPCODE(code)==OP_SETGLOBAL || GETARG_A(code)!=a)continue;
    k=&p->k[GETARG_Bx(code)];
    if(GET_OPCODE(code)==OP_LOADK) {
      if(!ttisnumber(k))return 0;
      *out=nvalue(k);return 1;
    }
    while(--at>=0) /* GETGLOBAL: what the chunk set last under that name */
      if(GET_OPCODE(p->code[at])==OP_SETGLOBAL && tsvalue(&p->k[GETARG_Bx(p->code[at])])==tsvalue(k))
        return constant(p,at,GETARG_A(p->code[at]),out);
    return 0;
  }
  return 0;
}
int ds_lua_visit_constants(lua_State* L,int index,ds_lua_constant_visitor visitor,void* user) {
  const Proto* p;
  int i,pass;
  lua_Number value;
  if(!lua_isfunction(L,index) || lua_iscfunction(L,index))return 0;
  p=((const Closure*)lua_topointer(L,index))->l.p;
  if(p->sizep || p->nups || p->numparams || p->is_vararg || p->sizecode<1 ||
     GET_OPCODE(p->code[p->sizecode-1])!=OP_RETURN)return 0;
  for(i=0;i<p->sizecode-1;++i) {
    const OpCode op=GET_OPCODE(p->code[i]);
    if(op!=OP_LOADK && op!=OP_GETGLOBAL && op!=OP_SETGLOBAL)return 0;
  }
  for(pass=0;pass<(visitor?2:1);++pass)for(i=0;i<p->sizecode-1;++i) {
    if(GET_OPCODE(p->code[i])!=OP_SETGLOBAL)continue;
    if(!constant(p,i,GETARG_A(p->code[i]),&value))return 0;
    if(pass)visitor(user,getstr(tsvalue(&p->k[GETARG_Bx(p->code[i])])),value);
  }
  return 1;
}
