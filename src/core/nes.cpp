#include "core/nes.h"

#include <utility>

Nes::Nes(const std::string& rom_path) : cart(rom_path), ppu(cart), bus(cart, ppu, apu), cpu(bus) {
    bus.set_sync([this] { sync_to_access(); });
    apu.set_memory_reader([this](uint16_t addr) { return bus.read(addr); });
    reset();
}

void Nes::reset() {
    nmi_line_ = nmi_seen_ = irq_line_ = nmi_next_ = irq_next_ = false;
    ppu.reset();
    apu.reset();
    cpu.reset();
}

// The CPU executes a whole instruction at once, but the rest of the machine must not see it that
// way: games change scroll and graphics banks partway through a scanline and count on the exact
// moment. So the other chips are advanced in pieces: up to the cycle of each hardware access
// (sync_to_access), then through whatever is left when the instruction is done.
void Nes::advance(uint64_t cycles) {
    for (; advanced_ < cycles; ++advanced_) {
        ppu.clock();
        // The CPU samples both interrupt lines partway through its cycle, one PPU dot in.
        // NMI is edge-triggered: only a change from inactive to active counts.
        const bool line = ppu.nmi_line();
        if (line && !nmi_line_) nmi_seen_ = true;
        nmi_line_ = line;
        irq_line_ = cart.irq_pending() || apu.irq_pending();
        apu.clock();
        ppu.clock();
        ppu.clock();
    }
}

// The CPU checks for interrupts just before an instruction's last cycle, so anything that happens
// on that cycle is only noticed one instruction later.
void Nes::poll_interrupts() {
    if (polled_) return;
    polled_ = true;
    nmi_next_ = nmi_seen_;
    irq_next_ = irq_line_;
}

void Nes::sync_to_access() {
    advance(cpu.cycles_before_access());
    poll_interrupts();
}

void Nes::step() {
    const uint64_t before = cpu.cycles;
    const bool take_nmi = nmi_next_;
    const bool take_irq = irq_next_ && !cpu.irq_masked();
    advanced_ = 0;
    // The first instruction of an interrupt handler always runs before another interrupt.
    polled_ = take_nmi || take_irq;
    nmi_next_ = irq_next_ = false;

    if (take_nmi) { nmi_seen_ = false; cpu.nmi(); }  // NMI wins over IRQ
    else if (take_irq) cpu.irq();
    else cpu.step();
    if (cpu.halted()) return;

    const uint64_t length = cpu.cycles - before;
    advance(length - 1);
    poll_interrupts();

    // Sprite DMA waits for an even cycle, so it takes 513 or 514. DMC sample fetches pause too.
    uint32_t stall = bus.take_dma_stall();
    if (stall && (cpu.cycles & 1)) ++stall;
    stall += apu.take_stall();
    cpu.cycles += stall;
    advance(length + stall);
}

void Nes::run_frame() {
    ppu.frame_complete = false;
    while (!ppu.frame_complete && !cpu.halted()) step();
}

namespace {
// Bump the version whenever any serialize() changes, so old files are refused instead of misread.
constexpr uint32_t kStateMagic = 0x5453454E;  // "NEST"
constexpr uint32_t kStateVersion = 1;
}  // namespace

void Nes::serialize(StateArchive& ar) {
    cart.serialize(ar);
    ppu.serialize(ar);
    apu.serialize(ar);
    bus.serialize(ar);
    cpu.serialize(ar);
    ar(nmi_line_, nmi_seen_, irq_line_, nmi_next_, irq_next_);
}

std::vector<uint8_t> Nes::save_state() {
    StateArchive ar;
    uint32_t magic = kStateMagic, version = kStateVersion, rom = cart.checksum();
    ar(magic, version, rom);
    serialize(ar);
    return std::move(ar.output());
}

bool Nes::load_state(const std::vector<uint8_t>& data) {
    // Check everything before touching the machine, so a bad file can't leave it half-loaded.
    StateArchive ar(data);
    uint32_t magic = 0, version = 0, rom = 0;
    ar(magic, version, rom);
    if (magic != kStateMagic || version != kStateVersion || rom != cart.checksum()) return false;
    if (data.size() != save_state().size()) return false;
    serialize(ar);
    return true;
}
