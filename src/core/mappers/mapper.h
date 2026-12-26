#pragma once
#include <array>
#include <cstdint>
#include <vector>

#include "core/state.h"

enum class Mirroring { Horizontal, Vertical, SingleScreenLow, SingleScreenHigh, FourScreen };

// A mapper decides how the CPU and PPU address spaces map onto cartridge ROM/RAM.
// Each board type (NROM, MMC1, UxROM, CNROM, MMC3...) is one subclass.
//
// CPU side: $4020-$FFFF (in practice $6000-$FFFF)
// PPU side: $0000-$1FFF (pattern tables / CHR)
class Mapper {
public:
    Mapper(std::vector<uint8_t>& prg, std::vector<uint8_t>& chr, bool chr_is_ram, Mirroring m)
        : prg_(prg), chr_(chr), chr_is_ram_(chr_is_ram), mirroring_(m) {}
    virtual ~Mapper() = default;

    virtual uint8_t cpu_read(uint16_t addr) = 0;
    virtual void cpu_write(uint16_t addr, uint8_t value) = 0;
    virtual uint8_t ppu_read(uint16_t addr) = 0;
    virtual void ppu_write(uint16_t addr, uint8_t value) = 0;

    // Some mappers (MMC1, MMC3) change mirroring at runtime, so this is virtual.
    virtual Mirroring mirroring() const { return mirroring_; }

    // The IRQ line stays asserted until the game acknowledges it. Only MMC3 uses it so far.
    virtual bool irq_pending() const { return false; }

    // Called whenever the PPU puts a new address on its bus. dot is a running count of PPU dots.
    // MMC3 has no other way to know when a scanline has passed, so it watches these addresses.
    virtual void on_ppu_address(uint16_t /*addr*/, uint64_t /*dot*/) {}

    // On boards with a battery this memory survives power-off, which is how games save.
    std::array<uint8_t, 0x2000>& prg_ram() { return prg_ram_; }

    bool has_chr_ram() const { return chr_is_ram_; }

    // Mappers with registers override this, and must call it too.
    virtual void serialize(StateArchive& ar) {
        ar(prg_ram_);
        if (chr_is_ram_) ar.bytes(chr_);
    }

protected:
    // Bank lookups wrap when a game selects a bank past the end of its ROM, as on real boards
    // where the extra address lines aren't connected. bank may be negative: -1 is the last bank.
    static size_t bank_offset(const std::vector<uint8_t>& rom, int bank, size_t bank_size) {
        const int count = rom.size() < bank_size ? 1 : int(rom.size() / bank_size);
        return size_t((bank % count + count) % count) * bank_size;
    }
    uint8_t prg_at(int bank, size_t bank_size, uint16_t addr) const {
        return prg_[(bank_offset(prg_, bank, bank_size) + (addr & (bank_size - 1))) % prg_.size()];
    }
    uint8_t& chr_at(int bank, size_t bank_size, uint16_t addr) {
        return chr_[(bank_offset(chr_, bank, bank_size) + (addr & (bank_size - 1))) % chr_.size()];
    }

    std::array<uint8_t, 0x2000> prg_ram_{};  // $6000-$7FFF: work RAM / save RAM on boards that have it
    std::vector<uint8_t>& prg_;
    std::vector<uint8_t>& chr_;
    bool chr_is_ram_;
    Mirroring mirroring_;
};
