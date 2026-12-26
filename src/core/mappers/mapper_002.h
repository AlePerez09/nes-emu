#pragma once
#include "core/mappers/mapper.h"

// Mapper 2: UxROM.
// Games: Mega Man, Castlevania, Contra, DuckTales.
//
// Any write to $8000-$FFFF picks the 16 KB PRG bank at $8000. The last bank is fixed at $C000,
// so interrupt handlers and shared code are always reachable. CHR is normally 8 KB of RAM.
class Mapper002 : public Mapper {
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
