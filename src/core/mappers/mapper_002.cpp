#include "core/mappers/mapper_002.h"

uint8_t Mapper002::cpu_read(uint16_t addr) {
    if (addr >= 0xC000) return prg_at(-1, 0x4000, addr);
    if (addr >= 0x8000) return prg_at(bank_, 0x4000, addr);
    if (addr >= 0x6000) return prg_ram_[addr - 0x6000];
    return 0;
}

void Mapper002::cpu_write(uint16_t addr, uint8_t value) {
    if (addr >= 0x6000 && addr < 0x8000) prg_ram_[addr - 0x6000] = value;
    else if (addr >= 0x8000) bank_ = value;
}

uint8_t Mapper002::ppu_read(uint16_t addr) { return chr_[addr & 0x1FFF]; }

void Mapper002::ppu_write(uint16_t addr, uint8_t value) {
    if (chr_is_ram_) chr_[addr & 0x1FFF] = value;
}
