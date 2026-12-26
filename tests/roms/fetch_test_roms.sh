#!/usr/bin/env sh
# Downloads freely distributed test ROMs into this folder (gitignored, so the repo stays ROM-free).
#   nestest.nes + nestest.log   CPU trace test
#   apu/*.nes                   sound chip tests
#   ppu/*.nes                   PPU, sprite and timing tests (results shown on screen) and demos
set -e
cd "$(dirname "$0")"

PPU="
branch_timing_tests/1.Branch_Basics.nes
branch_timing_tests/2.Backward_Branch.nes
branch_timing_tests/3.Forward_Branch.nes
cpu_timing_test6/cpu_timing_test.nes
vbl_nmi_timing/1.frame_basics.nes
vbl_nmi_timing/2.vbl_timing.nes
vbl_nmi_timing/3.even_odd_frames.nes
vbl_nmi_timing/4.vbl_clear_timing.nes
vbl_nmi_timing/5.nmi_suppression.nes
vbl_nmi_timing/6.nmi_disable.nes
vbl_nmi_timing/7.nmi_timing.nes
ppu_vbl_nmi/rom_singles/01-vbl_basics.nes
ppu_vbl_nmi/rom_singles/02-vbl_set_time.nes
ppu_vbl_nmi/rom_singles/03-vbl_clear_time.nes
ppu_vbl_nmi/rom_singles/04-nmi_control.nes
ppu_vbl_nmi/rom_singles/05-nmi_timing.nes
ppu_vbl_nmi/rom_singles/06-suppression.nes
ppu_vbl_nmi/rom_singles/07-nmi_on_timing.nes
ppu_vbl_nmi/rom_singles/08-nmi_off_timing.nes
ppu_vbl_nmi/rom_singles/09-even_odd_frames.nes
ppu_vbl_nmi/rom_singles/10-even_odd_timing.nes
sprite_hit_tests_2005.10.05/01.basics.nes
sprite_hit_tests_2005.10.05/02.alignment.nes
sprite_hit_tests_2005.10.05/03.corners.nes
sprite_hit_tests_2005.10.05/04.flip.nes
sprite_hit_tests_2005.10.05/05.left_clip.nes
sprite_hit_tests_2005.10.05/06.right_edge.nes
sprite_hit_tests_2005.10.05/07.screen_bottom.nes
sprite_hit_tests_2005.10.05/08.double_height.nes
sprite_hit_tests_2005.10.05/09.timing_basics.nes
sprite_hit_tests_2005.10.05/10.timing_order.nes
sprite_hit_tests_2005.10.05/11.edge_timing.nes
sprite_overflow_tests/1.Basics.nes
sprite_overflow_tests/2.Details.nes
sprite_overflow_tests/4.Obscure.nes
sprite_overflow_tests/5.Emulator.nes
blargg_ppu_tests_2005.09.15b/sprite_ram.nes
blargg_ppu_tests_2005.09.15b/palette_ram.nes
blargg_ppu_tests_2005.09.15b/vram_access.nes
oam_read/oam_read.nes
mmc3_test_2/rom_singles/1-clocking.nes
mmc3_test_2/rom_singles/2-details.nes
mmc3_test_2/rom_singles/3-A12_clocking.nes
mmc3_test_2/rom_singles/4-scanline_timing.nes
mmc3_test_2/rom_singles/5-MMC3.nes
other/BladeBuster.nes
other/SimpleParallaxDemo.nes
other/manhole.nes
other/snow.nes
full_palette/full_palette.nes
"
APU="
apu_test/rom_singles/1-len_ctr.nes
apu_test/rom_singles/2-len_table.nes
apu_test/rom_singles/3-irq_flag.nes
apu_test/rom_singles/4-jitter.nes
apu_test/rom_singles/5-len_timing.nes
apu_test/rom_singles/6-irq_flag_timing.nes
apu_test/rom_singles/7-dmc_basics.nes
apu_test/rom_singles/8-dmc_rates.nes
blargg_apu_2005.07.30/01.len_ctr.nes
blargg_apu_2005.07.30/02.len_table.nes
blargg_apu_2005.07.30/03.irq_flag.nes
blargg_apu_2005.07.30/04.clock_jitter.nes
blargg_apu_2005.07.30/05.len_timing_mode0.nes
blargg_apu_2005.07.30/06.len_timing_mode1.nes
blargg_apu_2005.07.30/07.irq_flag_timing.nes
blargg_apu_2005.07.30/08.irq_timing.nes
cpu_interrupts_v2/rom_singles/1-cli_latency.nes
"

# Fetch only what's missing, all in one go. (Asking for each file separately often runs into
# GitHub's limits, especially on shared CI machines.)
missing=""
[ -f nestest.nes ] || missing="$missing other/nestest.nes"
[ -f nestest.log ] || missing="$missing other/nestest.log"
for path in $PPU; do [ -f "ppu/$(basename "$path")" ] || missing="$missing $path"; done
for path in $APU; do [ -f "apu/$(basename "$path")" ] || missing="$missing $path"; done
[ -n "$missing" ] || { echo "Test ROMs already here"; exit 0; }

sh ../fetch_from_git.sh https://github.com/christopherpow/nes-test-roms.git .download $missing
mkdir -p ppu apu
for path in $missing; do
  name=$(basename "$path")
  case " $(echo $APU) " in
    *" $path "*) mv ".download/$path" "apu/$name" ;;
    *) case "$name" in
         nestest.*) mv ".download/$path" "$name" ;;
         *) mv ".download/$path" "ppu/$name" ;;
       esac ;;
  esac
done
rm -rf .download
echo "Test ROMs downloaded"
