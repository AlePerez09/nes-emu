#include "core/mappers/mapper_003.h"

uint8_t Mapper003::cpu_read(uint16_t addr) {
    if (addr >= 0x8000) return prg_at(0, 0x8000, addr);  // a 16 KB ROM repeats, as on NROM
    if (addr >= 0x6000) return prg_ram_[addr - 0x6000];
    return 0;
}

void Mapper003::cpu_write(uint16_t addr, uint8_t value) {
    if (addr >= 0x6000 && addr < 0x8000) prg_ram_[addr - 0x6000] = value;
    else if (addr >= 0x8000) bank_ = value;
}

uint8_t Mapper003::ppu_read(uint16_t addr) { return chr_at(bank_, 0x2000, addr); }

void Mapper003::ppu_write(uint16_t addr, uint8_t value) {
    if (chr_is_ram_) chr_at(bank_, 0x2000, addr) = value;
}
