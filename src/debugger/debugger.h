#pragma once
#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "core/nes.h"

// Pauses, steps and inspects a running machine, and draws its panel into a pixel buffer.
// It knows nothing about SDL, so it can be tested without a window, and it only looks at the
// machine through Bus::peek and public registers, so watching a game never changes it.
class Debugger {
public:
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 360;
    enum SpecialKey { kPageUp = 1, kPageDown = 2, kBackspace = 8, kEnter = 13, kEscape = 27 };

    explicit Debugger(Nes& nes) : nes_(nes) {}

    // Runs to the end of the frame, or stops early at a breakpoint. Does nothing while paused.
    // Breakpoints only apply while the panel is open.
    void run_frame();

    void toggle_open() { open_ = !open_; if (!open_) { paused_ = false; entry_ = Entry::None; } }
    bool open() const { return open_; }
    bool paused() const { return paused_; }

    void pause() { paused_ = true; }
    void resume() { paused_ = false; }
    void step_instruction();
    void step_frame();
    void toggle_breakpoint(uint16_t addr);
    bool has_breakpoint(uint16_t addr) const { return breakpoints_.count(addr) != 0; }

    bool key(int key);         // a lower-case letter, digit or SpecialKey; true if the panel used it
    void click(int x, int y);  // panel pixels; clicking an instruction toggles a breakpoint on it

    void draw();
    const std::array<uint32_t, kWidth * kHeight>& pixels() const { return pixels_; }

private:
    enum class Entry { None, Breakpoint, Memory };

    void run_until_frame_end();
    void text(int column, int row, const std::string& s, uint32_t color);

    Nes& nes_;
    bool open_ = false;
    bool paused_ = false;
    std::set<uint16_t> breakpoints_;
    std::string message_;

    Entry entry_ = Entry::None;
    std::string typed_;

    uint16_t memory_addr_ = 0x0000;
    std::array<uint8_t, 0x10000> previous_{};     // last value drawn, to highlight changes
    std::array<uint8_t, 0x10000> highlight_{};    // draws left to keep a changed byte lit
    std::vector<uint16_t> listed_;                // addresses of the instructions on screen
    std::array<uint32_t, kWidth * kHeight> pixels_{};
};
