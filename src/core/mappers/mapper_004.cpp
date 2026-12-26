#include "core/mappers/mapper_004.h"

uint8_t Mapper004::cpu_read(uint16_t addr) {
    if (addr >= 0x8000) {
        // Four 8 KB slots. $A000 is always R7 and $E000 is always the last bank. Bit 6 of the
        // bank select swaps which of $8000 / $C000 is R6 and which is the second-to-last bank.
        const bool swapped = bank_select_ & 0x40;
        int bank = -1;
        switch ((addr >> 13) & 3) {
            case 0: bank = swapped ? -2 : banks_[6]; break;
            case 1: bank = banks_[7]; break;
            case 2: bank = swapped ? banks_[6] : -2; break;
            default: break;
        }
        return prg_at(bank, 0x2000, addr);
    }
    if (addr >= 0x6000) return prg_ram_[addr - 0x6000];
    return 0;
}

// Eight registers, selected by address range and by whether the address is even or odd.
void Mapper004::cpu_write(uint16_t addr, uint8_t value) {
    if (addr < 0x6000) return;
    if (addr < 0x8000) { prg_ram_[addr - 0x6000] = value; return; }

    const bool odd = addr & 1;
    switch ((addr >> 13) & 3) {
        case 0:  // $8000-$9FFF: choose a bank register, then write it
            if (odd) banks_[bank_select_ & 7] = value;
            else bank_select_ = value;
            break;
        case 1:  // $A000-$BFFF: mirroring (odd: work RAM protection, which games don't depend on)
            if (!odd) { horizontal_ = value & 1; mirroring_set_ = true; }
            break;
        case 2:  // $C000-$DFFF: scanline counter
            if (odd) { irq_counter_ = 0; irq_reload_ = true; }
            else irq_latch_ = value;
            break;
        case 3:  // $E000-$FFFF: even disables and acknowledges the IRQ, odd enables it
            irq_enabled_ = odd;
            if (!odd) irq_pending_ = false;
            break;
    }
}

int Mapper004::chr_bank_1k(uint16_t addr) const {
    // One pattern table is split into two 2 KB banks (R0, R1) and the other into four 1 KB banks
    // (R2-R5). Bit 7 of the bank select swaps the two tables.
    int slot = (addr >> 10) & 7;
    if (bank_select_ & 0x80) slot ^= 4;
    if (slot < 4) return (banks_[slot >> 1] & 0xFE) | (slot & 1);
    return banks_[slot - 2];
}

uint8_t Mapper004::ppu_read(uint16_t addr) { return chr_at(chr_bank_1k(addr), 0x400, addr); }

void Mapper004::ppu_write(uint16_t addr, uint8_t value) {
    if (chr_is_ram_) chr_at(chr_bank_1k(addr), 0x400, addr) = value;
}

Mirroring Mapper004::mirroring() const {
    if (mirroring_ == Mirroring::FourScreen || !mirroring_set_) return mirroring_;
    return horizontal_ ? Mirroring::Horizontal : Mirroring::Vertical;
}

void Mapper004::on_ppu_address(uint16_t addr, uint64_t dot) {
    const bool high = addr & 0x1000;
    if (high && !a12_high_) {
        // A12 also drops briefly between individual tile fetches. The chip ignores a rise unless
        // A12 had been low for a while, so the counter ticks once per scanline, not once per tile.
        constexpr uint64_t kMinLowDots = 10;
        if (dot - a12_low_since_ >= kMinLowDots) clock_irq_counter();
    } else if (!high && a12_high_) {
        a12_low_since_ = dot;
    }
    a12_high_ = high;
}

void Mapper004::clock_irq_counter() {
    if (irq_counter_ == 0 || irq_reload_) {
        irq_counter_ = irq_latch_;
        irq_reload_ = false;
    } else {
        irq_counter_--;
    }
    if (irq_counter_ == 0 && irq_enabled_) irq_pending_ = true;
}
