// Headless audio recorder: runs a ROM with no window and saves its sound as a .wav file.
//
// Usage: nes_record_audio game.nes out.wav [seconds=10] [--press-start-at=FRAME]

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>

#include "core/nes.h"

namespace {
void put(std::ofstream& f, uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) f.put(char((v >> (8 * i)) & 0xFF)); }
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s game.nes out.wav [seconds] [--press-start-at=FRAME]\n", argv[0]);
        return 2;
    }
    int seconds = 10, press_start_at = -1;
    for (int i = 3; i < argc; ++i) {
        if (std::strncmp(argv[i], "--press-start-at=", 17) == 0) press_start_at = std::atoi(argv[i] + 17);
        else seconds = std::atoi(argv[i]);
    }

    try {
        constexpr uint32_t kRate = 48000;
        Nes nes(argv[1]);
        nes.apu.set_sample_rate(kRate);
        for (int i = 0; i < seconds * 60 && !nes.cpu.halted(); ++i) {
            const bool start = press_start_at >= 0 && i >= press_start_at && i < press_start_at + 5;
            nes.bus.set_controller(0, start ? 0x08 : 0x00);
            nes.run_frame();
        }

        const auto& s = nes.apu.samples();
        const uint32_t bytes = uint32_t(s.size() * 2);
        std::ofstream f(argv[2], std::ios::binary);
        f << "RIFF"; put(f, 36 + bytes, 4); f << "WAVEfmt "; put(f, 16, 4); put(f, 1, 2); put(f, 1, 2);
        put(f, kRate, 4); put(f, kRate * 2, 4); put(f, 2, 2); put(f, 16, 2); f << "data"; put(f, bytes, 4);
        for (float v : s) put(f, uint32_t(int(std::clamp(v, -1.0f, 1.0f) * 32767.0f)), 2);
        if (!f) { std::fprintf(stderr, "could not write %s\n", argv[2]); return 1; }
        std::printf("wrote %s (%zu samples)\n", argv[2], s.size());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 2;
    }
}
