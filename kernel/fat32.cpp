#include "fat32.h"
#include "ata.h"
#include "vga.h"

uint32_t fat_start_sector = 0;
uint32_t data_start_sector = 0;
uint32_t root_dir_cluster = 0;
uint8_t  sectors_per_cluster = 0;
static uint32_t cluster_count = 0;
static uint32_t volume_sectors = 0;
static uint32_t fat_sectors = 0;
static uint8_t fat_copies = 0;
static uint16_t fsinfo_sector = 0;
static uint16_t backup_boot = 0;

uint32_t fat32_volume_sectors() { return volume_sectors; }
uint32_t fat32_root_cluster() { return root_dir_cluster; }

uint32_t fat32_entry_cluster(const FAT32_DirectoryEntry& entry) {
    return (((uint32_t)entry.first_cluster_high << 16) | entry.first_cluster_low) & 0x0FFFFFFF;
}

// Converts a FAT32 Cluster Number into a physical ATA LBA Sector Number
uint32_t cluster_to_lba(uint32_t cluster) {
    return data_start_sector + ((cluster - 2) * sectors_per_cluster);
}
void fat32_init() {
    uint8_t boot_sector[512];
    cluster_count = 0;
    volume_sectors = 0;
    if (!ata_read_sector(0, boot_sector)) return;
    
    FAT32_VBR* vbr = (FAT32_VBR*)boot_sector;
    
    // Check if it's actually FAT32
    if (vbr->boot_signature != 0xAA55 || vbr->bytes_per_sector != 512 ||
        !vbr->sectors_per_cluster || !vbr->fat_count || !vbr->sectors_per_fat_32) {
        vga_print("Error: Disk is not FAT32 formatted!\n");
        return;
    }
    
    sectors_per_cluster = vbr->sectors_per_cluster;
    root_dir_cluster = vbr->root_cluster;
    
    // Calculate memory regions
    fat_start_sector = vbr->reserved_sectors;
    fat_sectors = vbr->sectors_per_fat_32;
    fat_copies = vbr->fat_count;
    fsinfo_sector = vbr->fsinfo_cluster;
    backup_boot = vbr->backup_boot_sector;
    if (!fat_start_sector || vbr->total_sectors_32 > 0x10000000 ||
        fat_start_sector >= vbr->total_sectors_32 ||
        fat_sectors > (vbr->total_sectors_32 - fat_start_sector) / fat_copies ||
        (vbr->flags & 0x80)) return;

    data_start_sector = fat_start_sector + fat_copies * fat_sectors;
    volume_sectors = vbr->total_sectors_32;
    cluster_count = (volume_sectors - data_start_sector) / sectors_per_cluster;
    if (cluster_count + 1 >= static_cast<uint64_t>(fat_sectors) * 128) {
        cluster_count = 0;
        volume_sectors = 0;
        return;
    }

    vga_print("FAT32 Init Success! Sys ID: ");
    for(int i=0; i<8; i++) vga_print_char(vbr->sys_identifier[i]);
    vga_print("\n");
}

void fat32_list_root() {
    uint8_t root_buffer[512];
    uint32_t root_lba = cluster_to_lba(root_dir_cluster);
    
    // Read the first sector of the root directory
    if (!cluster_count || !ata_read_sector(root_lba, root_buffer)) return;
    
    FAT32_DirectoryEntry* entries = (FAT32_DirectoryEntry*)root_buffer;
    
    // A 512-byte sector holds exactly sixteen 32-byte directory entries (512 / 32 = 16)
    for (int i = 0; i < 16; i++) {
        FAT32_DirectoryEntry* entry = &entries[i];
        
        // 0x00 means the rest of the directory is empty
        if (entry->name[0] == 0x00) break;
        
        // 0xE5 means the file was deleted, skip it
        if ((unsigned char)entry->name[0] == 0xE5) continue;
        
        // Skip hidden files, system files, and long-filename entries (0x0F)
        if (entry->attributes == 0x0F || (entry->attributes & 0x02) || (entry->attributes & 0x04)) continue;
        
        // Print the short filename!
        vga_print("Found File: ");
        for(int j=0; j<8; j++) if(entry->name[j] != ' ') vga_print_char(entry->name[j]);
        vga_print_char('.');
        for(int j=0; j<3; j++) if(entry->ext[j] != ' ') vga_print_char(entry->ext[j]);
        vga_print("\n");
    }
}
uint32_t fat32_get_next_cluster(uint32_t current_cluster) {
    // 1 Sector = 512 Bytes. Each FAT entry is 4 Bytes (32 bits). 
    // Therefore, there are exactly 128 FAT entries per sector!
    uint32_t fat_sector = fat_start_sector + (current_cluster / 128);
    uint32_t fat_offset = (current_cluster % 128) * 4;
    
    uint8_t sector_buffer[512];
    if (!ata_read_sector(fat_sector, sector_buffer)) return 0;
    
    // Read the 32-bit FAT entry
    uint32_t next_cluster = *((uint32_t*)&sector_buffer[fat_offset]);
    
    // Mask out the top 4 bits (since it's FAT32, only 28 bits are used)
    return next_cluster & 0x0FFFFFFF; 
}

static bool valid_cluster(uint32_t cluster) {
    return cluster >= 2 && cluster - 2 < cluster_count && cluster < 0x0FFFFFF0;
}

bool fat32_read_file(const FAT32_DirectoryEntry& entry, uint8_t* buffer, uint32_t capacity) {
    if (entry.size > capacity) return false;
    uint32_t remaining = entry.size;
    uint32_t cluster = fat32_entry_cluster(entry);
    uint8_t sector[512];
    while (remaining > 0) {
        if (!valid_cluster(cluster)) return false;
        const uint32_t lba = cluster_to_lba(cluster);
        for (unsigned int i = 0; i < sectors_per_cluster && remaining > 0; ++i) {
            if (!ata_read_sector(lba + i, sector)) return false;
            const uint32_t bytes = remaining < sizeof(sector) ? remaining : sizeof(sector);
            for (uint32_t j = 0; j < bytes; ++j) *buffer++ = sector[j];
            remaining -= bytes;
        }
        if (remaining > 0) cluster = fat32_get_next_cluster(cluster);
    }
    return true;
}

static uint8_t short_name_checksum(const FAT32_DirectoryEntry& entry) {
    const auto* name = reinterpret_cast<const uint8_t*>(&entry);
    uint8_t checksum = 0;
    for (unsigned int i = 0; i < 11; ++i) {
        checksum = ((checksum & 1) << 7) + (checksum >> 1) + name[i];
    }
    return checksum;
}

static void short_label(const FAT32_DirectoryEntry& entry, char* label) {
    for (char c : entry.name) if (c != ' ') *label++ = c;
    if (entry.ext[0] != ' ') *label++ = '.';
    for (char c : entry.ext) if (c != ' ') *label++ = c;
    *label = '\0';
}

int fat32_get_entries(uint32_t cluster, uint32_t skip,
                      FAT32_DirectoryItem* out_buffer, int capacity) {
    if (capacity <= 0) return 0;
    int found = 0;
    // Long-name records arrive highest ordinal first and precede the short entry.
    char long_name[261]{};
    uint8_t expected = 0;
    uint8_t checksum = 0;
    bool tracking = false;
    constexpr uint8_t offsets[] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};

    for (uint32_t count = 0; count < cluster_count && valid_cluster(cluster); ++count) {
        const uint32_t lba = cluster_to_lba(cluster);
        for (unsigned int sector = 0; sector < sectors_per_cluster; ++sector) {
            uint8_t bytes[512];
            if (!ata_read_sector(lba + sector, bytes)) return found;
            for (unsigned int offset = 0; offset < sizeof(bytes); offset += 32) {
                const uint8_t* raw = &bytes[offset];
                const auto& entry = *reinterpret_cast<const FAT32_DirectoryEntry*>(raw);
                if (raw[0] == 0) return found;
                if (raw[0] == 0xE5) {
                    tracking = false;
                    continue;
                }
                if (entry.attributes == 0x0F) {
                    const uint8_t ordinal = raw[0] & 0x1F;
                    if (raw[0] & 0x40) {
                        tracking = ordinal >= 1 && ordinal <= 20;
                        expected = ordinal;
                        checksum = raw[13];
                        if (tracking) long_name[ordinal * 13] = '\0';
                    }
                    tracking = tracking && expected && ordinal == expected && raw[13] == checksum;
                    if (tracking) {
                        char* fragment = &long_name[(ordinal - 1) * 13];
                        for (uint8_t index : offsets) {
                            const uint16_t code = raw[index] | (raw[index + 1] << 8);
                            *fragment++ = (code == 0 || code == 0xFFFF) ? '\0' :
                                          (code >= ' ' && code <= '~') ? static_cast<char>(code) : '?';
                        }
                        --expected;
                    }
                    continue;
                }

                const bool long_label = tracking && !expected && long_name[0] &&
                                        checksum == short_name_checksum(entry);
                tracking = false;
                if ((entry.attributes & 0x08) || entry.name[0] == '.') continue;
                if (skip) {
                    --skip;
                    continue;
                }

                auto& item = out_buffer[found++];
                item.entry = entry;
                if (long_label) {
                    unsigned int i = 0;
                    while (i < sizeof(item.label) - 1 && long_name[i]) {
                        item.label[i] = long_name[i];
                        ++i;
                    }
                    item.label[i] = '\0';
                } else {
                    short_label(entry, item.label);
                }
                if (found == capacity) return found;
            }
        }
        cluster = fat32_get_next_cluster(cluster);
    }
    return found;
}

namespace {
struct DirectorySlot {
    uint32_t sector;
    unsigned int offset;
};

bool same_name(const FAT32_DirectoryEntry& a, const FAT32_DirectoryEntry& b) {
    const auto* lhs = reinterpret_cast<const uint8_t*>(&a);
    const auto* rhs = reinterpret_cast<const uint8_t*>(&b);
    for (unsigned int i = 0; i < 11; ++i) if (lhs[i] != rhs[i]) return false;
    return true;
}

bool text_entry(const FAT32_DirectoryEntry& entry) {
    return !(entry.attributes & 0x1F) && entry.ext[0] == 'T' &&
           entry.ext[1] == 'X' && entry.ext[2] == 'T';
}

bool write_slot(DirectorySlot slot, const FAT32_DirectoryEntry& entry) {
    uint8_t sector[512];
    if (!ata_read_sector(slot.sector, sector)) return false;
    *reinterpret_cast<FAT32_DirectoryEntry*>(sector + slot.offset) = entry;
    return ata_write_sector(slot.sector, sector);
}

bool invalidate_free_count(uint32_t lba) {
    if (!lba || lba >= fat_start_sector) return true;
    alignas(uint32_t) uint32_t sector[128];
    if (!ata_read_sector(lba, reinterpret_cast<uint8_t*>(sector))) return false;
    if (sector[0] != 0x41615252 || sector[121] != 0x61417272) return true;
    sector[122] = 0xFFFFFFFF;
    sector[123] = 0xFFFFFFFF;
    return ata_write_sector(lba, reinterpret_cast<const uint8_t*>(sector));
}

bool set_cluster(uint32_t cluster, uint32_t value) {
    for (unsigned int copy = 0; copy < fat_copies; ++copy) {
        const uint32_t lba = fat_start_sector + copy * fat_sectors + cluster / 128;
        uint32_t sector[128];
        if (!ata_read_sector(lba, reinterpret_cast<uint8_t*>(sector))) return false;
        sector[cluster % 128] = (sector[cluster % 128] & 0xF0000000) | value;
        if (!ata_write_sector(lba, reinterpret_cast<const uint8_t*>(sector))) return false;
    }
    return true;
}

bool end_of_chain(uint32_t cluster) {
    return cluster >= 0x0FFFFFF8;
}

FAT32_Edit publish_text(DirectorySlot slot, FAT32_DirectoryEntry& entry, const char* content) {
    while (entry.size <= 2047 && content[entry.size]) ++entry.size;
    if (!entry.size) return write_slot(slot, entry) ? FAT32_Edit::Ok : FAT32_Edit::IoError;
    if (entry.size > 2047) return FAT32_Edit::Invalid;

    const uint32_t cluster_bytes = sectors_per_cluster * 512u;
    const unsigned int needed = (entry.size + cluster_bytes - 1) / cluster_bytes;
    uint32_t clusters[4];
    unsigned int found = 0;
    for (uint32_t group = 0; group < fat_sectors && found < needed; ++group) {
        uint32_t sector[128];
        if (!ata_read_sector(fat_start_sector + group, reinterpret_cast<uint8_t*>(sector))) {
            return FAT32_Edit::IoError;
        }
        for (unsigned int i = 0; i < 128 && found < needed; ++i) {
            const uint32_t cluster = group * 128 + i;
            if (valid_cluster(cluster) && !(sector[i] & 0x0FFFFFFF)) clusters[found++] = cluster;
        }
    }
    if (found < needed) return FAT32_Edit::Full;
    if (!invalidate_free_count(fsinfo_sector) ||
        (backup_boot && !invalidate_free_count(backup_boot + fsinfo_sector))) return FAT32_Edit::IoError;

    uint32_t position = 0;
    for (unsigned int i = 0; i < needed; ++i) {
        for (unsigned int block = 0; block < sectors_per_cluster; ++block) {
            uint8_t sector[512]{};
            for (unsigned int j = 0; j < sizeof(sector) && position < entry.size; ++j) {
                sector[j] = content[position++];
            }
            if (!ata_write_sector(cluster_to_lba(clusters[i]) + block, sector)) return FAT32_Edit::IoError;
        }
    }
    for (unsigned int i = 0; i < needed; ++i) {
        if (!set_cluster(clusters[i], i + 1 < needed ? clusters[i + 1] : 0x0FFFFFFF)) {
            for (unsigned int j = 0; j <= i; ++j) set_cluster(clusters[j], 0);
            return FAT32_Edit::IoError;
        }
    }
    entry.first_cluster_low = clusters[0] & 0xFFFF;
    entry.first_cluster_high = clusters[0] >> 16;
    return write_slot(slot, entry) ? FAT32_Edit::Ok : FAT32_Edit::IoError;
}

}

FAT32_Edit fat32_create_text(uint32_t folder, const char* name, const char* content) {
    FAT32_DirectoryEntry created{};
    for (char& c : created.name) c = ' ';
    unsigned int length = 0;
    for (; name[length]; ++length) {
        char c = name[length];
        if (length == 8) return FAT32_Edit::Invalid;
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return FAT32_Edit::Invalid;
        }
        created.name[length] = c;
    }
    if (!length || !valid_cluster(folder)) return FAT32_Edit::Invalid;
    created.ext[0] = 'T';
    created.ext[1] = 'X';
    created.ext[2] = 'T';
    created.attributes = 0x20;
    created.creation_date = created.modify_date = created.access_date = 0x21;

    DirectorySlot available{};
    for (uint32_t walked = 0; walked < cluster_count && valid_cluster(folder); ++walked) {
        const uint32_t first_sector = cluster_to_lba(folder);
        for (unsigned int sector = 0; sector < sectors_per_cluster; ++sector) {
            const uint32_t lba = first_sector + sector;
            uint8_t bytes[512];
            if (!ata_read_sector(lba, bytes)) return FAT32_Edit::IoError;
            for (unsigned int offset = 0; offset < sizeof(bytes); offset += 32) {
                const auto& entry = *reinterpret_cast<const FAT32_DirectoryEntry*>(bytes + offset);
                if (bytes[offset] == 0) {
                    if (available.sector) return publish_text(available, created, content);

                    // Move the terminator forward before publishing over the old one.
                    DirectorySlot successor{lba, offset + 32};
                    if (successor.offset == sizeof(bytes)) {
                        successor.offset = 0;
                        if (sector + 1 < sectors_per_cluster) {
                            ++successor.sector;
                        } else {
                            const uint32_t next = fat32_get_next_cluster(folder);
                            if (end_of_chain(next)) successor.sector = 0;
                            else if (valid_cluster(next) && next != folder) successor.sector = cluster_to_lba(next);
                            else return FAT32_Edit::IoError;
                        }
                    }
                    if (successor.sector) {
                        uint8_t next_sector[512];
                        if (!ata_read_sector(successor.sector, next_sector)) return FAT32_Edit::IoError;
                        if (next_sector[successor.offset]) {
                            next_sector[successor.offset] = 0;
                            if (!ata_write_sector(successor.sector, next_sector)) return FAT32_Edit::IoError;
                        }
                    }
                    return publish_text({lba, offset}, created, content);
                }
                if (bytes[offset] == 0xE5) {
                    if (!available.sector) available = {lba, offset};
                } else if (entry.attributes != 0x0F && same_name(entry, created)) {
                    return FAT32_Edit::Exists;
                }
            }
        }
        folder = fat32_get_next_cluster(folder);
        if (end_of_chain(folder)) {
            if (!available.sector) return FAT32_Edit::Full;
            return publish_text(available, created, content);
        }
    }
    return FAT32_Edit::IoError;
}

static FAT32_Edit change_text(uint32_t folder, FAT32_DirectoryEntry& target, const char* content) {
    if (!text_entry(target)) return FAT32_Edit::Invalid;
    const uint32_t directory = folder;
    bool preceded_by_long_name = false;
    for (uint32_t walked = 0; walked < cluster_count && valid_cluster(folder); ++walked) {
        const uint32_t first_sector = cluster_to_lba(folder);
        for (unsigned int sector = 0; sector < sectors_per_cluster; ++sector) {
            const uint32_t lba = first_sector + sector;
            uint8_t bytes[512];
            if (!ata_read_sector(lba, bytes)) return FAT32_Edit::IoError;
            for (unsigned int offset = 0; offset < sizeof(bytes); offset += 32) {
                const auto& entry = *reinterpret_cast<const FAT32_DirectoryEntry*>(bytes + offset);
                if (!bytes[offset]) return FAT32_Edit::Invalid;
                if (bytes[offset] != 0xE5 && text_entry(entry) && same_name(entry, target)) {
                    const uint32_t start = fat32_entry_cluster(entry);
                    if (start != fat32_entry_cluster(target) || entry.size != target.size) {
                        return FAT32_Edit::Invalid;
                    }
                    if (!content && preceded_by_long_name) return FAT32_Edit::Invalid;
                    uint32_t cluster = start;
                    if (!cluster && entry.size) return FAT32_Edit::Invalid;
                    if (cluster) {
                        const uint32_t cluster_bytes = sectors_per_cluster * 512u;
                        const uint32_t count = entry.size / cluster_bytes + (entry.size % cluster_bytes != 0);
                        if (!count || count > cluster_count) return FAT32_Edit::Invalid;
                        for (uint32_t i = 0; i < count; ++i) {
                            if (!valid_cluster(cluster) || cluster == root_dir_cluster ||
                                cluster == directory || cluster == folder) return FAT32_Edit::Invalid;
                            cluster = fat32_get_next_cluster(cluster);
                        }
                        if (!end_of_chain(cluster)) return FAT32_Edit::Invalid;
                        if (!invalidate_free_count(fsinfo_sector) ||
                            (backup_boot && !invalidate_free_count(backup_boot + fsinfo_sector))) {
                            return FAT32_Edit::IoError;
                        }
                    }
                    if (content) {
                        FAT32_DirectoryEntry replacement = entry;
                        replacement.size = 0;
                        replacement.first_cluster_low = 0;
                        replacement.first_cluster_high = 0;
                        const auto result = publish_text({lba, offset}, replacement, content);
                        if (result != FAT32_Edit::Ok) return result;
                        target = replacement;
                    } else {
                        bytes[offset] = 0xE5;
                        if (!ata_write_sector(lba, bytes)) return FAT32_Edit::IoError;
                    }
                    // Reclaim the original chain only after the directory entry changes.
                    for (cluster = start; valid_cluster(cluster);) {
                        const uint32_t next = fat32_get_next_cluster(cluster);
                        if (!next || !set_cluster(cluster, 0)) return FAT32_Edit::IoError;
                        cluster = next;
                    }
                    return FAT32_Edit::Ok;
                }
                preceded_by_long_name = bytes[offset] != 0xE5 && entry.attributes == 0x0F;
            }
        }
        folder = fat32_get_next_cluster(folder);
    }
    return FAT32_Edit::Invalid;
}

FAT32_Edit fat32_delete_text(uint32_t folder, const FAT32_DirectoryEntry& target) {
    FAT32_DirectoryEntry entry = target;
    return change_text(folder, entry, nullptr);
}

FAT32_Edit fat32_save_text(uint32_t folder, FAT32_DirectoryEntry& target, const char* content) {
    return change_text(folder, target, content);
}
