#include "debugger/debugger.h"

#include <cstdio>
#include <cstdlib>

#include "debugger/disassembler.h"
#include "debugger/font.h"

namespace {
constexpr uint32_t kBackground = 0xFF16181D, kTextColor = 0xFFD5D9E0, kDim = 0xFF7D8590, kTitle = 0xFF7CC4FF,
                   kCurrent = 0xFFFFD866, kBreakpoint = 0xFFFF6B6B, kChanged = 0xFF8CE99A;
constexpr int kLineHeight = 10, kMargin = 4;
constexpr int kCodeRow = 7, kCodeLines = 13, kMemoryRow = 22, kMemoryLines = 8;

template <class... Args>
std::string format(const char* pattern, Args... args) {
    char buffer[96];
    std::snprintf(buffer, sizeof buffer, pattern, args...);
    return buffer;
}
}  // namespace

// ---- Running ---------------------------------------------------------------------------------

void Debugger::run_until_frame_end() {
    nes_.ppu.frame_complete = false;
    while (!nes_.ppu.frame_complete && !nes_.cpu.halted()) {
        nes_.step();
        if (open_ && has_breakpoint(nes_.cpu.pc)) {
            paused_ = true;
            message_ = format("Stopped at breakpoint $%04X", unsigned(nes_.cpu.pc));
            return;
        }
    }
}

void Debugger::run_frame() {
    if (!paused_) run_until_frame_end();
}

void Debugger::step_instruction() {
    paused_ = true;
    message_.clear();
    nes_.step();
}

void Debugger::step_frame() {
    paused_ = true;
    message_.clear();
    run_until_frame_end();
}

void Debugger::toggle_breakpoint(uint16_t addr) {
    if (!breakpoints_.erase(addr)) breakpoints_.insert(addr);
}

// ---- Input -----------------------------------------------------------------------------------

bool Debugger::key(int key) {
    if (!open_) return false;

    if (entry_ != Entry::None) {  // typing a hex address
        const bool hex = (key >= '0' && key <= '9') || (key >= 'a' && key <= 'f');
        if (hex && typed_.size() < 4) typed_ += char(key);
        else if (key == kBackspace && !typed_.empty()) typed_.pop_back();
        else if (key == kEscape) entry_ = Entry::None;
        else if (key == kEnter) {
            if (!typed_.empty()) {
                const uint16_t addr = uint16_t(std::strtoul(typed_.c_str(), nullptr, 16));
                if (entry_ == Entry::Breakpoint) toggle_breakpoint(addr);
                else memory_addr_ = uint16_t(addr & 0xFFF8);
            }
            entry_ = Entry::None;
        }
        return true;
    }

    switch (key) {
        case 'p': paused_ = !paused_; message_.clear(); return true;
        case 'n': step_instruction(); return true;
        case 'f': step_frame(); return true;
        case 'b': entry_ = Entry::Breakpoint; typed_.clear(); return true;
        case 'v': entry_ = Entry::Memory; typed_.clear(); return true;
        case 'c': breakpoints_.clear(); message_ = "Breakpoints cleared"; return true;
        case kPageUp: memory_addr_ = uint16_t(memory_addr_ - kMemoryLines * 8); return true;
        case kPageDown: memory_addr_ = uint16_t(memory_addr_ + kMemoryLines * 8); return true;
        default: return false;
    }
}

void Debugger::click(int, int y) {
    const int line = (y - kMargin) / kLineHeight - kCodeRow;
    if (y >= kMargin && line >= 0 && line < int(listed_.size())) toggle_breakpoint(listed_[size_t(line)]);
}

// ---- Drawing ---------------------------------------------------------------------------------

void Debugger::text(int column, int row, const std::string& s, uint32_t color) {
    int x = kMargin + column * 8;
    const int y = kMargin + row * kLineHeight;
    for (char c : s) {
        if (x + 8 > kWidth || y + 8 > kHeight) return;
        const uint8_t* glyph = kFont[(c >= 32 && c < 127) ? c - 32 : '?' - 32];
        for (int gy = 0; gy < 8; ++gy)
            for (int gx = 0; gx < 8; ++gx)
                if (glyph[gy] & (1 << gx)) pixels_[size_t((y + gy) * kWidth + x + gx)] = color;
        x += 8;
    }
}

void Debugger::draw() {
    pixels_.fill(kBackground);
    const Cpu& cpu = nes_.cpu;

    text(0, 0, "DEBUGGER", kTitle);
    if (cpu.halted()) text(12, 0, "HALTED: " + cpu.halt_reason(), kBreakpoint);
    else text(12, 0, paused_ ? "PAUSED" : "RUNNING", paused_ ? kCurrent : kChanged);

    text(0, 2, format("A:%02X X:%02X Y:%02X SP:%02X PC:%04X", unsigned(cpu.a), unsigned(cpu.x), unsigned(cpu.y),
                      unsigned(cpu.sp), unsigned(cpu.pc)), kTextColor);
    text(0, 3, "Flags", kDim);
    constexpr const char* kFlagNames = "NV--DIZC";  // bit 7 down to bit 0
    for (int i = 0; i < 8; ++i) {
        const bool set = cpu.p & (0x80 >> i);
        text(6 + i * 2, 3, std::string(1, kFlagNames[i]), kFlagNames[i] == '-' ? kDim : set ? kCurrent : 0xFF4A505A);
    }
    text(0, 4, format("Line %3d  Dot %3d  Cycle %llu", nes_.ppu.scanline(), nes_.ppu.dot(),
                      static_cast<unsigned long long>(cpu.cycles)), kDim);

    text(0, 6, "NEXT INSTRUCTIONS", kTitle);
    const auto peek = [this](uint16_t a) { return nes_.bus.peek(a); };
    listed_.clear();
    uint16_t addr = cpu.pc;
    for (int i = 0; i < kCodeLines; ++i) {
        const DecodedInstruction ins = disassemble(peek, addr);
        std::string bytes;
        for (int b = 0; b < ins.length; ++b) bytes += format("%02X ", unsigned(peek(uint16_t(addr + b))));
        const int row = kCodeRow + i;
        if (has_breakpoint(addr)) text(0, row, "*", kBreakpoint);
        if (i == 0) text(1, row, ">", kCurrent);
        text(3, row, format("%04X  %-9s ", unsigned(addr), bytes.c_str()), kDim);
        text(19, row, ins.text, i == 0 ? kCurrent : kTextColor);
        listed_.push_back(addr);
        addr = uint16_t(addr + ins.length);
    }

    text(0, kMemoryRow - 1, "MEMORY", kTitle);
    for (int line = 0; line < kMemoryLines; ++line) {
        const uint16_t base = uint16_t(memory_addr_ + line * 8);
        text(0, kMemoryRow + line, format("%04X", unsigned(base)), kDim);
        for (int i = 0; i < 8; ++i) {
            const uint16_t a = uint16_t(base + i);
            const uint8_t value = peek(a);
            if (value != previous_[a]) highlight_[a] = 20;
            else if (highlight_[a]) --highlight_[a];
            previous_[a] = value;
            text(6 + i * 3, kMemoryRow + line, format("%02X", unsigned(value)), highlight_[a] ? kChanged : kTextColor);
        }
    }

    constexpr int kHelpRow = kMemoryRow + kMemoryLines + 1;
    if (entry_ != Entry::None)
        text(0, kHelpRow, (entry_ == Entry::Breakpoint ? "Breakpoint at $" : "View memory at $") + typed_ + "_", kCurrent);
    else if (!message_.empty())
        text(0, kHelpRow, message_, kCurrent);
    text(0, kHelpRow + 1, "P pause   N next step   F next frame", kDim);
    text(0, kHelpRow + 2, "B breakpoint (or click)  C clear all", kDim);
    text(0, kHelpRow + 3, "V view memory   PgUp/PgDn   F1 close", kDim);
}
