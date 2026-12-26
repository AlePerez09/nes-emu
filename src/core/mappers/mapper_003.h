#pragma once
#include "core/mappers/mapper.h"

// Mapper 3: CNROM.
// Games: Gradius, Arkanoid, Solomon's Key.
//
// The reverse of UxROM: PRG is fixed like NROM, and any write to $8000-$FFFF picks the 8 KB CHR bank.
class Mapper003 : public Mapper {
public:
    using Mapper::Mapper;

    uint8_t cpu_read(uint16_t addr) override;
    void cpu_write(uint16_t addr, uint8_t value) override;
    uint8_t ppu_read(uint16_t addr) override;
    void ppu_write(uint16_t addr, uint8_t value) override;
    void serialize(StateArchive& ar) override {
        Mapper::serialize(ar);
        ar(bank_);
    }

private:
    uint8_t bank_ = 0;
};
