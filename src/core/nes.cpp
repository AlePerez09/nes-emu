#include "core/nes.h"

Nes::Nes(const std::string& rom_path) : cart(rom_path), ppu(cart), bus(cart, ppu, apu), cpu(bus) {
    apu.set_memory_reader([this](uint16_t addr) { return bus.read(addr); });
    reset();
}

void Nes::reset() {
    ppu.reset();
    apu.reset();
    cpu.reset();
}

void Nes::step() {
    const uint64_t before = cpu.cycles;

    // An NMI raised by the PPU during the previous instruction is handled before the next one.
    // Handling it costs 7 CPU cycles, so it goes through the same PPU catch-up below; skipping
    // that made every frame 21 PPU dots too long (caught by blargg's branch_timing test 1).
    // NMI wins over an IRQ from the cartridge or the APU. The IRQ line stays asserted, so a masked one isn't lost.
    if (ppu.take_nmi()) cpu.nmi();
    else if ((cart.irq_pending() || apu.irq_pending()) && !cpu.irq_masked()) cpu.irq();
    else cpu.step();
    cpu.cycles += bus.take_dma_stall() + apu.take_stall();

    // Catch the PPU up. Being instruction-granular (not cycle-granular) is a known
    // simplification; a few timing-sensitive games and test ROMs will want finer sync later.
    const uint64_t elapsed = cpu.cycles - before;
    for (uint64_t i = 0; i < elapsed * 3; ++i) {
        ppu.clock();
    }
    apu.run(uint32_t(elapsed));
}

void Nes::run_frame() {
    ppu.frame_complete = false;
    while (!ppu.frame_complete && !cpu.halted()) step();
}
