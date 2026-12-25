# The clean-uniform shortcut relies on a private invariant of citro3d 1.7.1-2.
# Pin the reviewed release archive and public flag layout; fail closed on SDK changes.
# Re-audit C3D_UpdateUniforms/LoadShaderUniforms/DirtyUniforms before updating these hashes.
# The world-draw shortcut (src/engine/renderer/citro3d_fast_draw_3ds.cpp, config fast_submit) also
# reproduces C3D_DrawElements, C3Di_UpdateContext, C3Di_SetTex, C3Di_BufInfoBind, BufInfo_Add,
# C3Di_AttrInfoBind, C3Di_EffectBind, C3Di_TexEnvBind and the fog and fixed-attribute writes of this
# archive and reads the private context layout: re-audit those too, then run fast_submit=2.
function(ds_verify_citro3d_uniform_abi library header)
    file(SHA256 "${library}" library_sha256)
    file(SHA256 "${header}" header_sha256)
    if(NOT library_sha256 STREQUAL "3f34eff859c1f1e60ebe597b6df9cf5e5e74563d9e64ca01a7b3292fde63016a"
       OR NOT header_sha256 STREQUAL "f2fe17a4af1f0ab4848db1638b9de55f12cd1421f0a571d116cfa576ad9b01c1")
        message(FATAL_ERROR "Uniform shortcut requires the reviewed citro3d 1.7.1-2 release archive/header. Re-audit its private dirty-flag invariant before changing the pin. Found ${library_sha256}; ${header_sha256}")
    endif()
    message(STATUS "Uniform shortcut: verified citro3d 1.7.1-2 archive and flag layout")
endfunction()
