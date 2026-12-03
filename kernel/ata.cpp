#include "ata.h"
#include "io.h"

#define ATA_DATA        0x1F0
#define ATA_SECTOR_CNT  0x1F2
#define ATA_LBA_LOW     0x1F3
#define ATA_LBA_MID     0x1F4
#define ATA_LBA_HIGH    0x1F5
#define ATA_DRIVE       0x1F6
#define ATA_COMMAND     0x1F7
#define ATA_STATUS      0x1F7

#define ATA_CMD_READ_PIO  0x20
#define ATA_CMD_WRITE_PIO 0x30

#define ATA_SR_BSY     0x80    
#define ATA_SR_DRQ     0x08 

static bool wait_ready(bool data, bool check_error) {
    for (unsigned int attempt = 0; attempt < 100000; ++attempt) {
        const uint8_t status = inb(ATA_STATUS);
        if (status == 0 || status == 0xFF) return false;
        if (status & ATA_SR_BSY) continue;
        if (check_error && (status & 0x21)) return false;
        if (!data || (status & ATA_SR_DRQ)) return true;
    }
    return false;
}

void ata_init(){
    outb(0x3F6, 0x02);
}

static bool start_transfer(uint32_t lba, uint8_t command) {
    if (lba > 0x0FFFFFFF) return false;
    outb(ATA_DRIVE, 0xE0 | ((lba >> 24) & 0x0F));
    for (int i = 0; i < 4; ++i) inb(0x3F6); // Allow drive selection to settle.
    if (!wait_ready(false, false)) return false;
    outb(ATA_SECTOR_CNT, 1);
    outb(ATA_LBA_LOW, (uint8_t)lba);
    outb(ATA_LBA_MID, (uint8_t)(lba >> 8));
    outb(ATA_LBA_HIGH, (uint8_t)(lba >> 16));
    outb(ATA_COMMAND, command);
    return wait_ready(true, true);
}

bool ata_read_sector(uint32_t lba, uint8_t* buffer) {
    if (!start_transfer(lba, ATA_CMD_READ_PIO)) return false;
    insw(ATA_DATA, buffer, 256);
    return true;
}

bool ata_write_sector(uint32_t lba, const uint8_t* buffer) {
    if (!start_transfer(lba, ATA_CMD_WRITE_PIO)) return false;
    outsw(ATA_DATA, buffer, 256);
    if (!wait_ready(false, true)) return false;
    outb(ATA_COMMAND, 0xE7);
    return wait_ready(false, true);
}
