#pragma once 
#include <stdint.h>

void ata_init();
bool ata_read_sector(uint32_t lba, uint8_t* buf);
bool ata_write_sector(uint32_t lba, const uint8_t* buf);
