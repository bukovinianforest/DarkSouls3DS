#pragma once
#include "render_settings.h"
namespace ds::renderlab {
enum class PresetError { None, Missing, Io, Invalid, Incompatible, Capacity, ReplaceFailed };
struct PresetResult {PresetError error=PresetError::None;unsigned line=0,unknown=0;bool ok()const{return error==PresetError::None;}};
const char* presetError(PresetError e);
// Transactional parse: out is untouched on failure. No callbacks into gameplay.
PresetResult loadPreset(const char* path,const char* asset,Preset* out);
// Explicit write only. Exclusive .tmp, flush/close, readback/compare, rename.
// If the filesystem cannot replace an existing destination, retain that destination
// and report failure; never remove the known-good preset to force replacement.
PresetResult savePreset(const char* path,const Preset& preset);
} // namespace ds::renderlab
