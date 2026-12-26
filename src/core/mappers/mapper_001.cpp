#include "core/mappers/mapper_001.h"

uint8_t Mapper001::cpu_read(uint16_t addr) {
    if (addr >= 0x8000) {
        // Boards with 512 KB of PRG reuse a CHR register bit to pick which 256 KB half is visible.
        const int outer = prg_.size() > 0x40000 ? (chr0_ & 0x10) : 0;
        const int bank = prg_bank_ & 0x0F;
        switch ((control_ >> 2) & 3) {
            case 2:  // first bank fixed at $8000, switchable at $C000
                return prg_at(outer | (addr < 0xC000 ? 0 : bank), 0x4000, addr);
            case 3:  // switchable at $8000, last bank fixed at $C000
                return prg_at(outer | (addr < 0xC000 ? bank : 0x0F), 0x4000, addr);
            default:  // one 32 KB bank; the low bit of the bank number is ignored
                return prg_at((outer | bank) >> 1, 0x8000, addr);
        }
    }
    if (addr >= 0x6000) return prg_ram_[addr - 0x6000];
    return 0;
}

void Mapper001::cpu_write(uint16_t addr, uint8_t value) {
    if (addr < 0x6000) return;
    if (addr < 0x8000) { prg_ram_[addr - 0x6000] = value; return; }

    if (value & 0x80) {
        shift_ = 0;
        shift_count_ = 0;
        control_ |= 0x0C;
        return;
    }

    shift_ |= uint8_t((value & 1) << shift_count_);
    if (++shift_count_ < 5) return;

    switch ((addr >> 13) & 3) {
        case 0: control_ = shift_; break;   // $8000-$9FFF: mirroring, PRG mode, CHR mode
        case 1: chr0_ = shift_; break;      // $A000-$BFFF
        case 2: chr1_ = shift_; break;      // $C000-$DFFF
        case 3: prg_bank_ = shift_; break;  // $E000-$FFFF
    }
    shift_ = 0;
    shift_count_ = 0;
}

int Mapper001::chr_bank_4k(uint16_t addr) const {
    const bool upper = addr & 0x1000;
    if (control_ & 0x10) return upper ? chr1_ : chr0_;  // two independent 4 KB banks
    return (chr0_ & 0x1E) | (upper ? 1 : 0);            // one 8 KB bank
}

uint8_t Mapper001::ppu_read(uint16_t addr) { return chr_at(chr_bank_4k(addr), 0x1000, addr); }

void Mapper001::ppu_write(uint16_t addr, uint8_t value) {
    if (chr_is_ram_) chr_at(chr_bank_4k(addr), 0x1000, addr) = value;
}

Mirroring Mapper001::mirroring() const {
    switch (control_ & 3) {
        case 0: return Mirroring::SingleScreenLow;
        case 1: return Mirroring::SingleScreenHigh;
        case 2: return Mirroring::Vertical;
        default: return Mirroring::Horizontal;
    }
}
