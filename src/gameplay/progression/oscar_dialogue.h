#pragma once

#include <cstdint>

namespace ds::gameplay {

struct OscarDialogueLine {
    uint16_t state = 0;
    uint32_t talk_param = 0;
    uint32_t message_id = 0;
    uint32_t voice_id = 0;
    uint16_t text_length = 0;
    char text[513] = {};
};

// Fixed-capacity, validated runtime view of the converter's ODLG v1 companion asset.
class OscarDialogueBank {
public:
    static constexpr uint16_t kMaxRecords = 64;
    static constexpr uint16_t kMaxTextBytes = 512;

    bool load(const uint8_t* bytes, uint32_t size);
    bool loadFile(const char* path);
    void clear();
    const OscarDialogueLine* line(uint16_t state, uint16_t index) const;
    uint16_t lineCount(uint16_t state) const;
    uint16_t count() const { return count_; }
    bool valid() const { return valid_; }

private:
    OscarDialogueLine lines_[kMaxRecords]{};
    uint16_t count_ = 0;
    bool valid_ = false;
};

} // namespace ds::gameplay
