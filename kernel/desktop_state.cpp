#include "desktop_state.h"
#include "ata.h"
#include "fat32.h"

namespace {
constexpr uint32_t sector_bytes = 512;
constexpr uint32_t record_sectors = 5;

struct Record {
    uint32_t checksum;
    uint32_t generation;
    uint32_t wallpaper;
    char note[desktop_note_capacity];
    uint8_t padding[record_sectors * sector_bytes - 12 - desktop_note_capacity];
};

static_assert(sizeof(Record) == record_sectors * sector_bytes);

uint32_t storage_sector = 0;
uint32_t generation = 0;
unsigned int active_slot = 1;

uint32_t checksum(const Record& record) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&record);
    uint32_t hash = 2166136261u;
    for (unsigned int i = sizeof(record.checksum); i < sizeof(record); ++i) {
        hash = (hash ^ bytes[i]) * 16777619u;
    }
    return hash;
}

bool read_record(unsigned int slot, Record& record) {
    auto* bytes = reinterpret_cast<uint8_t*>(&record);
    for (unsigned int i = 0; i < record_sectors; ++i) {
        if (!ata_read_sector(storage_sector + slot * record_sectors + i, bytes + i * sector_bytes)) {
            return false;
        }
    }
    return record.generation && record.wallpaper <= 1 &&
           record.note[desktop_note_capacity - 1] == '\0' && record.checksum == checksum(record);
}
}

bool desktop_state_load(DesktopState& state) {
    const uint32_t end = fat32_volume_sectors();
    if (!end || end > 0x0FFFFFFF - 2 * record_sectors) return false;

    uint8_t marker[sector_bytes];
    constexpr char signature[] = "ABYSS-DESKTOP-1";
    if (!ata_read_sector(end, marker)) return false;
    for (unsigned int i = 0; i < sizeof(signature) - 1; ++i) {
        if (marker[i] != signature[i]) return false;
    }

    storage_sector = end + 1;
    Record record;
    for (unsigned int slot = 0; slot < 2; ++slot) {
        if (!read_record(slot, record)) continue;
        if (generation && static_cast<int32_t>(record.generation - generation) <= 0) continue;
        generation = record.generation;
        active_slot = slot;
        for (unsigned int i = 0; i < desktop_note_capacity; ++i) state.note[i] = record.note[i];
        state.alternate_wallpaper = record.wallpaper != 0;
    }
    return true;
}

bool desktop_state_save(const DesktopState& state) {
    if (!storage_sector) return false;

    Record record{};
    record.generation = generation + 1;
    if (!record.generation) record.generation = 1;
    record.wallpaper = state.alternate_wallpaper;
    for (unsigned int i = 0; i < desktop_note_capacity; ++i) record.note[i] = state.note[i];
    record.checksum = checksum(record);

    const unsigned int slot = 1 - active_slot;
    const auto* bytes = reinterpret_cast<const uint8_t*>(&record);
    // Write the checksum sector last so an interrupted update leaves the old slot usable.
    for (unsigned int i = record_sectors; i > 0; --i) {
        const unsigned int sector = i - 1;
        if (!ata_write_sector(storage_sector + slot * record_sectors + sector,
                              bytes + sector * sector_bytes)) return false;
    }
    generation = record.generation;
    active_slot = slot;
    return true;
}
