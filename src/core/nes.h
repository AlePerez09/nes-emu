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
};
