#pragma once
#include "core/mappers/mapper.h"

// Mapper 4: MMC3. Fine-grained banking plus a scanline counter that can interrupt the CPU.
// Games: Super Mario Bros. 2 and 3, Kirby's Adventure, Mega Man 3-6.
//
// The scanline counter has no direct view of the screen. It watches PPU address line A12, which
// is low while tiles are fetched from pattern table 0 and high for table 1. Games keep background
// tiles in one table and sprites in the other, so A12 rises once per scanline. The counter ticks
// on each rise and raises an IRQ at zero, which is how SMB3 keeps its status bar still.
class Mapper004 : public Mapper {
public:
    using Mapper::Mapper;

    uint8_t cpu_read(uint16_t addr) override;
    void cpu_write(uint16_t addr, uint8_t value) override;
    uint8_t ppu_read(uint16_t addr) override;
    void ppu_write(uint16_t addr, uint8_t value) override;
    Mirroring mirroring() const override;
    bool irq_pending() const override { return irq_pending_; }
    void on_ppu_address(uint16_t addr, uint64_t dot) override;
    void serialize(StateArchive& ar) override {
        Mapper::serialize(ar);
        ar(bank_select_, banks_, horizontal_, mirroring_set_, irq_latch_, irq_counter_, irq_reload_, irq_enabled_,
           irq_pending_, a12_high_, a12_low_since_);
    }

private:
    int chr_bank_1k(uint16_t addr) const;
    void clock_irq_counter();

    uint8_t bank_select_ = 0;           // $8000: which register to set, plus PRG and CHR layout bits
    uint8_t banks_[8] = {0, 2, 4, 5, 6, 7, 0, 1};  // R0-R5 are CHR, R6-R7 are PRG
    bool horizontal_ = false;           // set from the header until the game writes $A000
    bool mirroring_set_ = false;

    uint8_t irq_latch_ = 0;
    uint8_t irq_counter_ = 0;
    bool irq_reload_ = false;
    bool irq_enabled_ = false;
    bool irq_pending_ = false;

    bool a12_high_ = false;
    uint64_t a12_low_since_ = 0;
};
