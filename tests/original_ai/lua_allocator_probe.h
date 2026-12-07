#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void* ds_test_lua_realloc(void*, size_t, size_t);
void ds_test_lua_free(void*, size_t);
#ifdef __cplusplus
}
#endif
