#pragma once
namespace ds {
struct CharacterIrradiance { float sh[3][4]; float key[3]; };
// Apply before the VSH's saturation, not after texture/lighting saturation in a TEV stage.
// The loader rejects non-finite/negative gains. Identity preserves legacy assets exactly.
inline CharacterIrradiance characterMaterialLight(const float sh[3][4],const float* key,float gain) {
    CharacterIrradiance out;
    for(int c=0;c<3;++c) {
        for(int k=0;k<4;++k)out.sh[c][k]=sh[c][k]*gain;
        out.key[c]=key ? key[c]*gain : 0;
    }
    return out;
}
} // namespace ds
