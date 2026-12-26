// Checks battery saves end to end with a tiny ROM built here, so no game is needed: the program
// adds 1 to $6000 at power-on. If saves work, each "session" sees the previous session's value.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "core/nes.h"

namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++failures;
}

void write_rom(const fs::path& path, int mapper, bool battery) {
    std::vector<uint8_t> rom = {'N', 'E', 'S', 0x1A, 2, 1, uint8_t((mapper << 4) | (battery ? 2 : 0)),
                                0,   0,   0,   0,    0, 0, 0, 0, 0};
    std::vector<uint8_t> prg(0x8000, 0xEA);
    // $E000: INC $6000 ; JMP $E003
    const uint8_t code[] = {0xEE, 0x00, 0x60, 0x4C, 0x03, 0xE0};
    std::copy(std::begin(code), std::end(code), prg.begin() + 0x6000);
    prg[0x7FFC] = 0x00;  // reset vector -> $E000
    prg[0x7FFD] = 0xE0;
    rom.insert(rom.end(), prg.begin(), prg.end());
    rom.resize(rom.size() + 0x2000);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(rom.data()), std::streamsize(rom.size()));
}
}  // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "nes_emu_save_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string rom = (dir / "game.nes").string();
    const std::string sav = (dir / "game.sav").string();

    for (int mapper : {0, 1, 2, 3, 4}) {
        std::printf("mapper %d\n", mapper);
        fs::remove(sav);
        write_rom(rom, mapper, true);
        for (int session = 1; session <= 3; ++session) {
            // On the heap: an Nes holds its whole framebuffer, and Windows stacks are only 1 MB.
            const auto machine = std::make_unique<Nes>(rom);
            Nes& nes = *machine;
            const auto loaded = nes.cart.load_save(sav);
            check(loaded == (session == 1 ? Cartridge::LoadResult::NoFile : Cartridge::LoadResult::Loaded), "load");
            nes.run_frame();
            check(nes.bus.read(0x6000) == session, "value carried over from the last session");
            check(nes.cart.save_changed(), "change noticed");
            check(nes.cart.store_save(sav), "store");
            check(!nes.cart.save_changed(), "nothing left to save");
        }
    }

    { std::ofstream(sav, std::ios::binary | std::ios::trunc) << "not a save"; }
    check(Cartridge(rom).load_save(sav) == Cartridge::LoadResult::Invalid, "wrong-size file is rejected");
    check(Cartridge(rom).has_battery(), "battery flag on");
    write_rom(rom, 4, false);
    check(!Cartridge(rom).has_battery(), "battery flag off");
    check(!Cartridge(rom).store_save((dir / "missing" / "x.sav").string()), "unwritable path is reported");

    fs::remove_all(dir);
    std::printf("%s\n", failures ? "FAILED" : "All save tests passed");
    return failures ? 1 : 0;
}
