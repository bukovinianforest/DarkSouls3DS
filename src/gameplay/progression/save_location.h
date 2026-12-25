#pragma once
#include "progression_state.h"
#include <cstddef>
namespace ds::gameplay {
// Keeps saves outside immutable asset versions. Test profiles retain their own namespace.
bool asylumSavePath(const char* data_root, const char* override_directory, char* out, size_t capacity);
// NewerVersion: the slot's primary, .bak or .tmp was written by a newer build; nothing loads,
// recovers, archives or writes there (AsylumSaveCodec::checkSlotVersion).
// Development: AsylumSaveCodec::unknownDevelopmentFile; kept like a corrupt one.
enum class SaveMigration { Existing, NewGame, Migrated, Recovered, Ambiguous, Corrupt, IoError, NewerVersion, Development };
// Startup only. Scans the profile's legacy assets/* directories when necessary. Different valid
// saves are ambiguous (never guess from mtime). Migration copies a backup and leaves every source.
SaveMigration prepareAsylumSave(const char* data_root, const char* destination, AsylumSaveData* loaded,
                                bool migrate_legacy = true);
// Same validation and legacy ambiguity rules, without creating directories or writing files.
SaveMigration inspectAsylumSave(const char* data_root, const char* destination, AsylumSaveData* loaded,
                                bool migrate_legacy = true);
// Explicit NEW GAME confirmation only. Moves active files to a fresh sibling directory; never
// overwrites an archive. On failure, attempts rollback and refuses to start a new game.
bool archiveAsylumSave(const char* destination, char* archive=nullptr, size_t capacity=0);
// Final creation confirmation only: stage/read back before archiving the current save.
bool commitCreatedSave(const char* destination, const AsylumSaveData& candidate);
const char* saveMigrationName(SaveMigration result);
// What the player reads when the slot's progress cannot be continued; null when it can, or when there is none.
const char* saveRefusalText(SaveMigration result);
} // namespace ds::gameplay
