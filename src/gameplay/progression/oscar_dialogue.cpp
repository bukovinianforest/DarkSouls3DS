#include "oscar_dialogue.h"

#include <cstdio>
#include <cstring>

namespace ds::gameplay {
namespace {

uint16_t read16(const uint8_t* p) { return uint16_t(p[0] | (uint16_t(p[1]) << 8)); }
uint32_t read32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint32_t fnv1a(const uint8_t* p, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}

} // namespace

void OscarDialogueBank::clear() {
    count_ = 0;
    valid_ = false;
    for (OscarDialogueLine& line : lines_) line = OscarDialogueLine{};
}

bool OscarDialogueBank::load(const uint8_t* bytes, uint32_t size) {
    clear();
    constexpr uint32_t kHeaderBytes = 16;
    constexpr uint32_t kRecordHeaderBytes = 16;
    if (!bytes || size < kHeaderBytes || std::memcmp(bytes, "ODLG", 4) != 0 || read16(bytes + 4) != 1) return false;
    const uint16_t records = read16(bytes + 6);
    const uint32_t payload_size = read32(bytes + 8);
    if (records == 0 || records > kMaxRecords || payload_size != size - kHeaderBytes ||
        fnv1a(bytes + kHeaderBytes, payload_size) != read32(bytes + 12)) return false;
    uint32_t at = kHeaderBytes;
    for (uint16_t i = 0; i < records; ++i) {
        if (size - at < kRecordHeaderBytes) return clear(), false;
        OscarDialogueLine& line = lines_[i];
        line.state = read16(bytes + at);
        line.talk_param = read32(bytes + at + 2);
        line.message_id = read32(bytes + at + 6);
        line.voice_id = read32(bytes + at + 10);
        line.text_length = read16(bytes + at + 14);
        at += kRecordHeaderBytes;
        if (!line.state || !line.message_id || !line.text_length || line.text_length > kMaxTextBytes ||
            line.text_length > size - at) return clear(), false;
        const uint8_t* text = bytes + at;
        for (uint16_t j = 0; j < line.text_length; ++j) {
            // The current 3DS font is ASCII. Reject malformed/non-ASCII input instead of silently
            // substituting a different line from the source FMG.
            if (text[j] < 0x20 && text[j] != '\n' && text[j] != '\r') return clear(), false;
            if (text[j] >= 0x80) return clear(), false;
            line.text[j] = char(text[j] == '\n' || text[j] == '\r' ? ' ' : text[j]);
        }
        line.text[line.text_length] = 0;
        at += line.text_length;
        if (i && (line.state < lines_[i - 1].state ||
                  (line.state == lines_[i - 1].state && line.talk_param <= lines_[i - 1].talk_param)))
            return clear(), false;
    }
    if (at != size) return clear(), false;
    count_ = records;
    valid_ = true;
    return true;
}

bool OscarDialogueBank::loadFile(const char* path) {
    clear();
    if (!path || !path[0]) return false;
    FILE* file = std::fopen(path, "rb");
    if (!file) return false;
    uint8_t header[16];
    bool ok = std::fread(header, 1, sizeof(header), file) == sizeof(header) &&
              std::memcmp(header, "ODLG", 4) == 0 && read16(header + 4) == 1;
    const uint16_t records = ok ? read16(header + 6) : 0;
    const uint32_t payload_size = ok ? read32(header + 8) : 0;
    if (!ok || records == 0 || records > kMaxRecords || payload_size > kMaxRecords * (16u + kMaxTextBytes)) {
        std::fclose(file);
        return false;
    }
    static uint8_t bytes[16u + kMaxRecords * (16u + kMaxTextBytes)];
    std::memcpy(bytes, header, sizeof(header));
    ok = std::fread(bytes + 16, 1, payload_size, file) == payload_size && std::fgetc(file) == EOF;
    std::fclose(file);
    if (!ok) return false;
    return load(bytes, 16u + payload_size);
}

const OscarDialogueLine* OscarDialogueBank::line(uint16_t state, uint16_t index) const {
    if (!valid_) return nullptr;
    for (uint16_t i = 0; i < count_;) {
        if (lines_[i].state != state) { ++i; continue; }
        while (i < count_ && lines_[i].state == state) {
            if (!index--) return &lines_[i];
            ++i;
        }
        return nullptr;
    }
    return nullptr;
}

uint16_t OscarDialogueBank::lineCount(uint16_t state) const {
    if (!valid_) return 0;
    uint16_t n = 0;
    for (uint16_t i = 0; i < count_; ++i) if (lines_[i].state == state) ++n;
    return n;
}

} // namespace ds::gameplay
