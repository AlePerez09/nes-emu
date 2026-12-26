// Checks save states by replaying: run a ROM, save, keep going, then load the state into a fresh
// machine and play the same input again. Both must end in exactly the same state.
//
// Usage: state_test rom.nes [rom.nes ...]

#include <cstdio>
#include <exception>
#include <memory>

#include "core/nes.h"

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("  %s  %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++failures;
}

void play(Nes& nes, int from, int to) {
    for (int i = from; i < to; ++i) {
        const bool start = i % 300 < 5;
        nes.bus.set_controller(0, uint8_t(start ? 0x08 : (i / 20) % 2 ? 0x81 : 0x40));
        nes.run_frame();
    }
}
}  // namespace

int main(int argc, char** argv) {
    try {
        std::vector<uint8_t> other_game;
        for (int i = 1; i < argc; ++i) {
            std::printf("%s\n", argv[i]);
            // On the heap: an Nes holds its whole framebuffer, and Windows stacks are only 1 MB.
            const auto original = std::make_unique<Nes>(argv[i]);
            const auto restored = std::make_unique<Nes>(argv[i]);
            play(*original, 0, 700);
            const std::vector<uint8_t> state = original->save_state();
            play(*original, 700, 1000);

            check(restored->load_state(state), "state loads into a fresh machine");
            check(restored->save_state() == state, "saving again gives the same bytes");
            play(*restored, 700, 1000);
            check(restored->ppu.framebuffer() == original->ppu.framebuffer(), "same picture 300 frames later");
            check(restored->save_state() == original->save_state(), "same machine state 300 frames later");

            const std::vector<uint8_t> before = restored->save_state();
            std::vector<uint8_t> bad = state;
            bad.pop_back();
            check(!restored->load_state(bad), "truncated state is rejected");
            bad = state;
            bad[0] ^= 0xFF;
            check(!restored->load_state(bad), "file that isn't a state is rejected");
            if (!other_game.empty()) check(!restored->load_state(other_game), "another game's state is rejected");
            check(restored->save_state() == before, "rejected states change nothing");
            other_game = state;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 2;
    }
    std::printf("%s\n", failures ? "FAILED" : "All state tests passed");
    return failures ? 1 : 0;
}
