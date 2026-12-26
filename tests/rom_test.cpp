// Runs a test ROM with no window and exits with 0 if the ROM says it passed.
//
// Usage: nes_rom_test test.nes [max_seconds=60]
//
// Test ROMs report results in one of two ways:
//  - Newer ones write a status byte to $6000 ($80 = running, 0 = passed) and text to $6004.
//  - Older ones only print to the screen: "PASSED", or a result code where $01 means passed.

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

#include "core/nes.h"

namespace {
std::string screen_text(const Ppu& ppu) {
    std::string text;
    for (int i = 0; i < 0x3C0; ++i) {  // first screen: 32x30 tiles, numbered as ASCII by these ROMs
        const uint8_t tile = ppu.nametables()[size_t(i)];
        text += (tile >= 32 && tile < 127) ? char(tile) : ' ';
    }
    return text;
}

std::string tidy(const std::string& s) {  // collapse runs of spaces and newlines
    std::string out;
    for (char c : s) {
        if (c == '\n' || c == '\r') c = ' ';
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    }
    return out;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s test.nes [max_seconds]\n", argv[0]);
        return 2;
    }
    const int max_frames = (argc > 2 ? std::atoi(argv[2]) : 60) * 60;

    try {
        Nes nes(argv[1]);
        bool started = false;
        for (int frame = 0; frame < max_frames && !nes.cpu.halted(); ++frame) {
            nes.run_frame();

            const bool has_status = nes.bus.read(0x6001) == 0xDE && nes.bus.read(0x6002) == 0xB0 &&
                                    nes.bus.read(0x6003) == 0x61;
            if (has_status) {
                const uint8_t status = nes.bus.read(0x6000);
                if (status >= 0x80) started = true;
                if (!started || status >= 0x80) continue;
                std::string text;
                for (uint16_t a = 0x6004; a < 0x7000 && nes.bus.read(a); ++a) text += char(nes.bus.read(a));
                std::printf("%s (status %d): %s\n", status ? "FAILED" : "passed", status, tidy(text).c_str());
                return status ? 1 : 0;
            }

            const std::string screen = screen_text(nes.ppu);
            const bool passed = screen.find("PASSED") != std::string::npos || screen.find("$01") != std::string::npos;
            bool failed = screen.find("FAILED") != std::string::npos;
            for (const char* code : {"$02", "$03", "$04", "$05", "$06", "$07", "$08"})
                failed = failed || screen.find(code) != std::string::npos;
            if (passed || failed) {
                std::printf("%s: %s\n", failed ? "FAILED" : "passed", tidy(screen).c_str());
                return failed ? 1 : 0;
            }
        }
        std::printf("FAILED: no result (%s)\n", nes.cpu.halted() ? nes.cpu.halt_reason().c_str() : "timed out");
        return 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 2;
    }
}
