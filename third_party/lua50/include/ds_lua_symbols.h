#ifndef DS_LUA_SYMBOLS_H
#define DS_LUA_SYMBOLS_H
#include "lua.h"
/* A view of verified Lua5.0 prototype instructions, not a second chunk parser.
 * Names remain valid while the function/prototype is rooted in the registry. */
typedef void (*ds_lua_symbol_visitor)(void* user, const char* name, int written);
int ds_lua_visit_globals(lua_State* L, int function_index, int recursive,
                         ds_lua_symbol_visitor visitor, void* user);
#endif
