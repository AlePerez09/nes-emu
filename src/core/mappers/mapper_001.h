#pragma once
#include "core/mappers/mapper.h"

// Mapper 1: MMC1. Switchable PRG, CHR and mirroring.
// Games: The Legend of Zelda, Metroid, Mega Man 2, Final Fantasy.
//
// To save pins, MMC1 has a serial port: a game writes one bit at a time to $8000-$FFFF, and the
// fifth write copies the collected 5 bits into the register chosen by that write's address.
// Writing a value with bit 7 set resets the sequence.
class Mapper001 : public Mapper {
public:
    using Mapper::Mapper;

    uint8_t cpu_read(uint16_t addr) override;
    void cpu_write(uint16_t addr, uint8_t value) override;
    uint8_t ppu_read(uint16_t addr) override;
    void ppu_write(uint16_t addr, uint8_t value) override;
    Mirroring mirroring() const override;
    void serialize(StateArchive& ar) override {
        Mapper::serialize(ar);
        ar(shift_, shift_count_, control_, chr0_, chr1_, prg_bank_);
    }

private:
    int chr_bank_4k(uint16_t addr) const;

    uint8_t shift_ = 0;        // bits collected so far, first bit written ends up lowest
    int shift_count_ = 0;
    uint8_t control_ = 0x0C;   // power-on: last PRG bank fixed at $C000, so the reset vector is visible
    uint8_t chr0_ = 0;
    uint8_t chr1_ = 0;
    uint8_t prg_bank_ = 0;
};
