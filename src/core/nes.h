#pragma once
#include <string>

#include "core/apu.h"
#include "core/bus.h"
#include "core/cartridge.h"
#include "core/cpu.h"
#include "core/ppu.h"

// Owns every component and keeps them in step (3 PPU dots and 1 APU cycle per CPU cycle).
// Member order matters: each component is constructed from the ones declared before it.
class Nes {
public:
    explicit Nes(const std::string& rom_path);

    void reset();
    void step();       // one CPU instruction, then catch the PPU and APU up
    void run_frame();  // step until the PPU finishes a frame (or the CPU halts)

    Cartridge cart;
    Ppu ppu;
    Apu apu;
    Bus bus;
    Cpu cpu;

private:
    void advance(uint64_t cycles);
    void sync_to_access();
    void poll_interrupts();

    uint64_t advanced_ = 0;  // cycles of the current instruction the other chips have already run
    bool polled_ = false;
    bool nmi_line_ = false, nmi_seen_ = false, irq_line_ = false;
    bool nmi_next_ = false, irq_next_ = false;  // interrupts to take before the next instruction
};
