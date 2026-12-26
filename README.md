# nes-emu

[![tests](https://github.com/AlePerez09/nes-emu/actions/workflows/tests.yml/badge.svg)](https://github.com/AlePerez09/nes-emu/actions/workflows/tests.yml)

A Nintendo Entertainment System emulator written in C++17. It runs commercial games such as Super Mario Bros. 3 and Kirby's Adventure at full speed, with sound, saves, and controller support.

<p align="center">
  <img src="docs/gameplay.gif" width="512" alt="Blade Buster, a homebrew space shooter, running in the emulator">
  <br>
  <em>Blade Buster, a homebrew game that uses the same MMC3 cartridge chip as Super Mario Bros. 3</em>
</p>

## Features

- **CPU:** all 151 official 6502 opcodes and 85 unofficial ones, with exact cycle counts
- **Graphics:** dot-by-dot background and sprite rendering, scrolling, and mid-screen effects
- **Sound:** all five APU channels, resampled and kept in sync with the sound card
- **Cartridges:** NROM, MMC1, UxROM, CNROM, and MMC3, including its scanline interrupt
- **Playing:** keyboard and Xbox, PlayStation, or Switch Pro controllers, battery saves, save states, and correct speed on any monitor
- **Testing:** 67 automated tests on Windows and Linux for every push, including nestest and blargg's hardware test ROMs

<p align="center">
  <img src="docs/snow.png" width="250" alt="Snow demo">
  <img src="docs/deadline.png" width="250" alt="Deadline Console invitation demo">
  <img src="docs/quantum-disco-brothers.png" width="250" alt="Quantum Disco Brothers demo">
  <br>
  <em>Homebrew demos: Snow, Deadline Console Invitro, and Quantum Disco Brothers. All artwork belongs to its creators.</em>
</p>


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

Tab toggles the pattern-table debug view, M mutes, F5 saves the state, F9 loads it, F1 opens the debugger, and Esc quits. Controllers can be plugged in or unplugged while a game is running, and keep working when the window isn't focused.

Games run at the NTSC NES rate of 60.0988 frames per second regardless of the monitor's refresh rate; the window title shows the measured FPS.

**Saves:** games with a battery in the cartridge save to a `.sav` file next to the ROM. It is loaded at startup and written every few seconds when it changes, and again on exit.

**Save states:** F5 snapshots the whole machine to a `.state` file next to the ROM, and F9 returns to it. There is one per game. Loading one also rolls back the game's own battery save to that moment.

**Debugger:** F1 opens a panel beside the game with the registers, flags, upcoming instructions, and live memory (bytes that just changed are highlighted). Pause, step by instruction or frame, and set breakpoints by address or by clicking an instruction. The keys are listed in the panel.

<p align="center"><img src="docs/debugger.png" width="704" alt="The debugger paused at a breakpoint in Blade Buster"></p>

## Testing

Run everything:

```sh
sh tests/roms/fetch_test_roms.sh
sh tests/cpu/fetch_cpu_tests.sh
cmake -S . -B build && cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

GitHub Actions does the same on Windows and Linux for every push, using a 16-opcode sample of the per-opcode data (the full set is about 700 MB). The individual suites:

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
| vbl_nmi_timing 1-7 | Vblank and NMI timing to the exact PPU dot, odd-frame dot skip | Pass |
| ppu_vbl_nmi 01-10 | Same areas, newer suite | Pass |
| sprite_hit_tests 01-11 | Sprite 0 hit: alignment, corners, flipping, clipping, 8x16, timing | Pass |
| sprite_overflow_tests 1, 2, 4, 5 | 8-per-line limit, overflow flag, the hardware's diagonal-scan bug | Pass |
| blargg_ppu_tests: sprite_ram, palette_ram, vram_access | OAM/DMA access, palette mirroring, $2007 read buffer | Pass |
| oam_read | OAMDATA reads | Pass |
| mmc3_test_2: 1-5 | MMC3 scanline counter: clocking, reload, PPU address line A12, interrupt timing | Pass |
| apu_test 1-8 | Length counters, frame counter and IRQ timing, DMC basics and rates | Pass |
| blargg_apu_2005: 1-8 | Same areas plus IRQ timing, older suite | Pass |
| blargg_apu_2005: 9-11 | Reset and length-counter edge cases to the exact cycle | Fail (known limitation) |
| cpu_interrupts_v2: 1 | Interrupt latency after CLI, SEI and PLP | Pass |
| cpu_interrupts_v2: 2-5 | Overlapping interrupts, and interrupts during sprite DMA or branches | Fail (known limitation) |
| sprite_overflow_tests 3 | Sprite overflow flag timing to the exact dot | Fail (known limitation) |

**How timing works:** the CPU executes a whole instruction at a time, but whenever it touches the PPU, APU or mapper, those chips are first brought up to the exact cycle of that access, and interrupts are sampled at the same point in the cycle as on hardware. That keeps mid-screen effects such as status bars stable. **Known limitations:** interrupts that overlap each other, a sprite DMA or a branch can be a cycle off, and the sprite overflow flag is set when the scanline's sprites are chosen at dot 257 rather than partway through the line.

`nes_record_audio` does the same for sound, saving a `.wav`:

```sh
./build/nes_record_audio game.nes out.wav 20 --press-start-at=300
```

## Architecture

```
src/core/
  nes.h/.cpp          Owns all components; keeps the PPU, APU and CPU in step, cycle by cycle around hardware accesses
  cpu_bus.h           Read/write interface the CPU talks to (real Bus, or flat RAM in tests)
  cpu.h/.cpp          2A03 (6502 without decimal mode), instruction-stepped interpreter
  bus.h/.cpp          CPU memory map: RAM mirroring, PPU registers, OAM DMA, controllers, cartridge
  ppu.h/.cpp          2C02: registers, background pipeline, sprite evaluation + priority, scrolling, mirroring, vblank/NMI
  apu.h/.cpp          2A03 audio: pulse x2, triangle, noise, DMC, frame counter, mixer and resampling
  cartridge.h/.cpp    iNES parsing, PRG/CHR ownership, mapper factory
  mappers/            Mapper base class + one subclass per board (NROM, MMC1, UxROM, CNROM, MMC3)
src/debugger/           Disassembler, breakpoints, stepping, and the debug panel
src/frontend/main.cpp SDL2 window, input, sound output, framebuffer presentation
tests/                nestest trace-diff harness, per-opcode CPU test runner, battery-save, save-state and debugger tests, pass/fail ROM runner, headless screenshot and audio tools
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
- [x] Battery saves
- [x] Test ROMs in CI (GitHub Actions, Windows and Linux)
- [x] Save states
- [x] Debugger

## References

- [NESdev Wiki](https://www.nesdev.org/wiki/Nesdev_Wiki): CPU, PPU, mappers, everything
- [6502 instruction set](https://www.masswerk.at/6502/6502_instruction_set.html): opcodes, modes, cycles
- [Tom Harte's ProcessorTests](https://github.com/SingleStepTests/ProcessorTests): per-opcode JSON tests
- [nes-test-roms](https://github.com/christopherpow/nes-test-roms): nestest, blargg, and more

ROMs are not included. Use test ROMs, homebrew, or dumps of cartridges you own.
