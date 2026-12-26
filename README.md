# nes-emu

A Nintendo Entertainment System emulator written in C++17.

**Status:** The CPU is complete (all 151 official and 85 stable unofficial opcodes, nestest passing end to end). The PPU renders backgrounds with a dot-by-dot fetch pipeline and full scrolling, plus sprites with priority, flipping, 8x16 mode, sprite 0 hit and the hardware's sprite-overflow bug. Cartridge mappers 0-4 (NROM, MMC1, UxROM, CNROM, MMC3) are implemented, including MMC3's scanline interrupt. All five APU sound channels work, with DMC sample playback and frame/DMC interrupts.

## Building

Requires CMake 3.16+ and a C++17 compiler. Nothing else needs installing: the first configure downloads nlohmann/json (for the CPU tests) and, if SDL2 isn't already installed, downloads and builds SDL2 statically, which takes a minute or two. Use `-DNES_BUILD_FRONTEND=OFF` for a headless build or `-DNES_BUILD_CPU_TESTS=OFF` to skip the test runner.

```sh
cmake -S . -B build
cmake --build build --config Release
```

On Windows (Visual Studio generator) the executables land in `build/Release/`; elsewhere they're in `build/`.

Run a ROM:

```sh
./build/nes path/to/game.nes
```

| NES | Keyboard | Controller (Xbox layout; PlayStation/Switch Pro work too) |
|---|---|---|
| D-pad | Arrow keys | D-pad or left stick |
| A | X | A |
| B | Z | X |
| Start | Enter | Menu / Start |
| Select | Right Shift | View / Back |

Tab toggles the pattern-table debug view, M mutes, and Esc quits. Controllers can be plugged in or unplugged while a game is running, and keep working when the window isn't focused.

Games run at the NTSC NES rate of 60.0988 frames per second regardless of the monitor's refresh rate; the window title shows the measured FPS.

## Testing

Two complementary CPU test suites:

**Per-opcode tests** ([SingleStepTests](https://github.com/SingleStepTests/65x02/tree/main/nes6502)): 10,000 randomized before/after cases per opcode, checking registers, flags, memory, and cycle count. Best for building the CPU one instruction at a time.

```sh
sh tests/cpu/fetch_cpu_tests.sh          # fetches the implemented opcodes (~3 MB each, gitignored)
sh tests/cpu/fetch_cpu_tests.sh 20 60    # fetch more by opcode
./build/cpu_tests tests/cpu              # run everything present
./build/cpu_tests tests/cpu a9 bd        # or just some opcodes
```

```
bd  FAIL 4983/10000  first: [bd f5 ba  ->  cycles: got $4, want $5]
```

**nestest** runs a whole test program and diffs a trace against a known-good log. It passes all 8,991 lines, official and unofficial opcodes included.

```sh
sh tests/roms/fetch_test_roms.sh     # downloads nestest.nes + nestest.log (gitignored)
cmake -S . -B build                  # re-run so CTest picks up the ROM
./build/nestest_runner tests/roms/nestest.nes tests/roms/nestest.log
ctest --test-dir build
```

The runner starts nestest at `$C000`, compares PC, registers, flags, and cycle count against the golden log before every instruction, and stops at the first mismatch or unimplemented opcode. At the end it checks nestest's own result bytes:

```
All 8991 line(s) matched. Result bytes: $02=00 $03=00 (pass)
```

Pass an optional third argument to stop after N lines (the official-opcode section is the first 5,003; unofficial opcodes follow).

The unstable unofficial opcodes (XAA, LAX #imm, SHA, SHX, SHY, TAS, LAS), whose results vary between physical chips, and the JAM opcodes that lock up the CPU are intentionally not implemented. No licensed game depends on them; hitting one halts the emulator with a message.

### Rendering and timing tests

`nes_screenshot` runs a ROM headlessly and saves the last frame as a `.bmp`, so rendering can be checked without a window:

```sh
sh tests/roms/fetch_test_roms.sh                       # also fetches the ROMs below into tests/roms/ppu/
./build/nes_screenshot tests/roms/ppu/1.Branch_Basics.nes out.bmp 900
./build/nes_screenshot game.nes title.bmp 300 --press-start-at=120
```

These test ROMs print their result on screen:

| ROM | Checks | Result |
|---|---|---|
| branch_timing_tests 1-3 | Branch cycle counts, NMI period | Pass |
| cpu_timing_test6 | Cycle count of every official instruction | Pass |
| vbl_nmi_timing 1, 4 | Frame length, vblank flag clear timing | Pass |
| ppu_vbl_nmi 01, 03, 04, 09 | Vblank flag, NMI enable/disable, odd-frame dot skip | Pass |
| sprite_hit_tests 01-11 | Sprite 0 hit: alignment, corners, flipping, clipping, 8x16, timing | Pass |
| sprite_overflow_tests 1, 2, 4, 5 | 8-per-line limit, overflow flag, the hardware's diagonal-scan bug | Pass |
| blargg_ppu_tests: sprite_ram, palette_ram, vram_access | OAM/DMA access, palette mirroring, $2007 read buffer | Pass |
| oam_read | OAMDATA reads | Pass |
| mmc3_test_2: 1, 2, 3, 5 | MMC3 scanline counter: clocking, reload, PPU address line A12 | Pass |
| apu_test 1-8 | Length counters, frame counter and IRQ timing, DMC basics and rates | Pass |
| blargg_apu_2005: 1-7 | Same areas, older suite | Pass |
| blargg_apu_2005: 8-11 | Interrupt, reset and length-counter edge cases to the exact cycle | Fail (known limitation) |
| mmc3_test_2: 4 | MMC3 interrupt timing to the exact PPU dot | Fail (known limitation) |
| ppu_vbl_nmi 02, 05-08, 10; sprite_overflow_tests 3 | Vblank/NMI/overflow timing to the exact PPU dot | Fail (known limitation) |

**Known limitation:** the CPU runs a whole instruction and then catches the PPU up, so the PPU can't see a register read or write at the exact cycle it happens inside an instruction. The failing tests above measure that to the single dot (sprite overflow is also set when the scanline's sprites are chosen at dot 257, rather than partway through the line as on hardware). Almost no games depend on it; fixing it means syncing the PPU on every memory access, which is planned for later.

`nes_record_audio` does the same for sound, saving a `.wav`:

```sh
./build/nes_record_audio game.nes out.wav 20 --press-start-at=300
```

## Architecture

```
src/core/
  nes.h/.cpp          Owns all components; runs CPU instructions and catches the PPU up (3 dots per CPU cycle)
  cpu_bus.h           Read/write interface the CPU talks to (real Bus, or flat RAM in tests)
  cpu.h/.cpp          2A03 (6502 without decimal mode), instruction-stepped interpreter
  bus.h/.cpp          CPU memory map: RAM mirroring, PPU registers, OAM DMA, controllers, cartridge
  ppu.h/.cpp          2C02: registers, background pipeline, sprite evaluation + priority, scrolling, mirroring, vblank/NMI
  apu.h/.cpp          2A03 audio: pulse x2, triangle, noise, DMC, frame counter, mixer and resampling
  cartridge.h/.cpp    iNES parsing, PRG/CHR ownership, mapper factory
  mappers/            Mapper base class + one subclass per board (NROM, MMC1, UxROM, CNROM, MMC3)
src/frontend/main.cpp SDL2 window, input, sound output, framebuffer presentation
tests/                nestest trace-diff harness, per-opcode CPU test runner, headless screenshot and audio tools
```

The core has no SDL dependency, so tests run headless and in CI.

## Roadmap

- [x] iNES loading, mapper 0 (NROM)
- [x] Bus, RAM/register mirroring, OAM DMA, controllers
- [x] nestest trace-diff harness
- [x] All addressing modes; loads, stores, transfers, flags, inc/dec, JMP (per-opcode tests passing)
- [x] Stack, JSR/RTS/RTI/BRK, branches, ADC/SBC, compares, logic, shifts: nestest official section passing
- [x] Unofficial opcodes: full nestest passing
- [x] PPU background rendering and scrolling (loopy registers, shift-register pipeline, odd-frame skip)
- [x] Sprites, sprite 0 hit, sprite overflow (including the hardware bug)
- [x] Mapper 0 games playable (Donkey Kong)
- [x] Mappers 1 (MMC1), 2 (UxROM), 3 (CNROM), 4 (MMC3)
- [x] APU (2 pulse, triangle, noise, DMC)
- [ ] blargg test ROMs in CI, save states, battery saves, debugger

## References

- [NESdev Wiki](https://www.nesdev.org/wiki/Nesdev_Wiki): CPU, PPU, mappers, everything
- [6502 instruction set](https://www.masswerk.at/6502/6502_instruction_set.html): opcodes, modes, cycles
- [Tom Harte's ProcessorTests](https://github.com/SingleStepTests/ProcessorTests): per-opcode JSON tests
- [nes-test-roms](https://github.com/christopherpow/nes-test-roms): nestest, blargg, and more

ROMs are not included. Use test ROMs, homebrew, or dumps of cartridges you own.
