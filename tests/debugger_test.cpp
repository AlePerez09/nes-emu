// Checks the disassembler against nestest's reference log, and that the debugger can pause, step
// and stop at breakpoints without ever changing how the game runs.
//
// Usage: debugger_test nestest.nes nestest.log

#include <cstdio>
#include <exception>
#include <fstream>
#include <memory>
#include <string>

#include "debugger/debugger.h"
#include "debugger/disassembler.h"

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++failures;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: %s nestest.nes nestest.log\n", argv[0]); return 2; }
    try {
        // Log lines look like "C6BD  04 A9    *NOP $A9 = 00     A:AA ...": address, bytes, assembly.
        const auto nes = std::make_unique<Nes>(argv[1]);
        std::ifstream log(argv[2]);
        std::string line;
        int lines = 0, wrong = 0;
        while (std::getline(log, line)) {
            if (line.size() < 48) continue;
            const uint16_t addr = uint16_t(std::stoul(line.substr(0, 4), nullptr, 16));
            if (addr < 0x8000) continue;  // a few lines run code from RAM, which isn't there yet
            std::string want = line.substr(16, 32);
            for (const char* note : {" = ", " @ "}) want = want.substr(0, want.find(note));  // runtime values
            want = want.substr(0, want.find_last_not_of(' ') + 1);
            const DecodedInstruction got = disassemble([&](uint16_t a) { return nes->bus.peek(a); }, addr);
            ++lines;
            if (got.text != want || got.unofficial != (line[15] == '*')) {
                if (wrong++ < 5) std::printf("  %04X: got '%s', want '%s'\n", unsigned(addr), got.text.c_str(), want.c_str());
            }
        }
        std::printf("disassembled %d lines, %d wrong\n", lines, wrong);
        check(lines > 8900 && wrong == 0, "disassembly matches nestest.log");

        const auto plain = std::make_unique<Nes>(argv[1]);
        const auto debugged = std::make_unique<Nes>(argv[1]);
        const auto debugger = std::make_unique<Debugger>(*debugged);
        debugger->toggle_open();
        for (int i = 0; i < 60; ++i) {
            plain->run_frame();
            debugger->run_frame();
            debugger->draw();
        }
        check(plain->save_state() == debugged->save_state(), "watching a game doesn't change it");

        const uint64_t cycles = debugged->cpu.cycles;
        debugger->pause();
        debugger->run_frame();
        check(debugged->cpu.cycles == cycles, "nothing runs while paused");

        for (int i = 0; i < 5000; ++i) { debugger->key('n'); plain->step(); }
        check(plain->save_state() == debugged->save_state(), "single-stepping matches normal running");

        // Break on the NMI handler, which runs once per frame.
        const uint16_t handler = uint16_t(debugged->bus.peek(0xFFFA) | (debugged->bus.peek(0xFFFB) << 8));
        char typed[8];
        std::snprintf(typed, sizeof typed, "%04x", unsigned(handler));
        debugger->key('b');
        for (const char* c = typed; *c; ++c) debugger->key(*c);
        debugger->key(Debugger::kEnter);
        check(debugger->has_breakpoint(handler), "typed address sets a breakpoint");
        int hits = 0;
        for (int i = 0; i < 3; ++i) {
            debugger->resume();
            for (int f = 0; f < 5 && !debugger->paused(); ++f) debugger->run_frame();
            if (debugger->paused() && debugged->cpu.pc == handler) ++hits;
        }
        check(hits == 3, "breakpoint stops every time, and resuming moves past it");

        debugger->draw();
        debugger->click(40, 4 + 7 * 10 + 3);  // first listed instruction is the current one
        check(!debugger->has_breakpoint(handler), "clicking an instruction toggles its breakpoint");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 2;
    }
    std::printf("%s\n", failures ? "FAILED" : "All debugger tests passed");
    return failures ? 1 : 0;
}
