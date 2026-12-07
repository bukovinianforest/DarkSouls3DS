# Lua 5.0.3, MIT. No IO, OS, dynamic loader, debug or network libraries are opened.
file(GLOB LUA50_CORE CONFIGURE_DEPENDS src/*.c)
list(FILTER LUA50_CORE EXCLUDE REGEX "/ltests\\.c$")
add_library(ds_lua50 STATIC ${LUA50_CORE})
target_include_directories(ds_lua50 PUBLIC include PRIVATE src)
target_compile_options(ds_lua50 PRIVATE -fno-fast-math)
target_link_libraries(ds_lua50 PUBLIC m)
