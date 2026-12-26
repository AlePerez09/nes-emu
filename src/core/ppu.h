#pragma once
#include <array>
#include <cstdint>

#include "core/state.h"

class Cartridge;

// Ricoh 2C02 Picture Processing Unit.
// Reference: https://www.nesdev.org/wiki/PPU  (read "PPU rendering" and "PPU scrolling" before the pipeline)
//
// Timing: 341 dots per scanline, 262 scanlines per frame (0-239 visible, 240 idle,
// 241-260 vblank, 261 pre-render). The PPU runs 3 dots per CPU cycle.
class Ppu {
public:
    static constexpr int kWidth = 256;
    static constexpr int kHeight = 240;

    explicit Ppu(Cartridge& cart) : cart_(cart) {}

    void reset();
    void clock();  // advance one dot

    // CPU-facing registers $2000-$2007 (reg = addr & 7)
    uint8_t cpu_read(uint16_t reg);
    void cpu_write(uint16_t reg, uint8_t value);
    // OAM DMA ($4014) starts at the current OAMADDR and wraps around.
    void oam_dma_write(uint8_t index, uint8_t value) { oam_[uint8_t(oam_addr_ + index)] = value; }

    // The NMI line to the CPU: active while the vblank flag is set and the game has NMIs enabled.
    bool nmi_line() const { return (status_ & 0x80) && (ctrl_ & 0x80); }

    void serialize(StateArchive& ar) {
        ar(total_dots_, nametables_, palette_, oam_, ctrl_, mask_, status_, oam_addr_, v_, t_, fine_x_, w_, read_buffer_);
        ar(scanline_, dot_, odd_frame_, skip_dot_, suppress_vblank_);
        ar(next_tile_, next_attrib_, next_pattern_lo_, next_pattern_hi_);
        ar(bg_pattern_lo_, bg_pattern_hi_, bg_attrib_lo_, bg_attrib_hi_);
        ar(sprite_count_, sprite_zero_on_line_, sprite_x_, sprite_attr_, sprite_lo_, sprite_hi_, sprite_addr_);
    }

    bool frame_complete = false;
    const std::array<uint32_t, kWidth * kHeight>& framebuffer() const { return framebuffer_; }

    // Debug view: draws both pattern tables (CHR) in greyscale into the top of the framebuffer.
    // Lets you confirm cartridge loading + PPU memory reads before rendering exists.
    void render_pattern_tables_debug();

    // Raw tile numbers on screen, so tests can read the text a test ROM prints.
    const std::array<uint8_t, 0x1000>& nametables() const { return nametables_; }

    int scanline() const { return scanline_; }
    int dot() const { return dot_; }

private:
    Cartridge& cart_;

    // PPU address space ($0000-$3FFF): pattern tables (cartridge), nametables, palette.
    uint8_t vram_read(uint16_t addr);
    // Tells the cartridge what's on the PPU address bus (MMC3 counts scanlines from it).
    void set_address_bus(uint16_t addr);
    uint64_t total_dots_ = 0;
    void vram_write(uint16_t addr, uint8_t value);
    uint16_t nametable_index(uint16_t addr) const;  // applies cartridge mirroring

    std::array<uint8_t, 0x1000> nametables_{};  // 2 KB internal VRAM + 2 KB that four-screen carts add
    std::array<uint8_t, 32> palette_{};
    std::array<uint8_t, 256> oam_{};           // 64 sprites x 4 bytes

    uint8_t ctrl_ = 0;     // $2000
    uint8_t mask_ = 0;     // $2001
    uint8_t status_ = 0;   // $2002
    uint8_t oam_addr_ = 0; // $2003

    // "Loopy" internal registers - see NESdev wiki "PPU scrolling".
    uint16_t v_ = 0;        // current VRAM address (15 bits)
    uint16_t t_ = 0;        // temporary VRAM address / top-left of the screen
    uint8_t fine_x_ = 0;    // fine X scroll (3 bits)
    bool w_ = false;        // write toggle for $2005/$2006
    uint8_t read_buffer_ = 0;

    int scanline_ = 0;
    int dot_ = 0;
    bool odd_frame_ = false;
    bool skip_dot_ = false;
    bool suppress_vblank_ = false;  // $2002 was read on the very dot the flag was about to be set

    // Background rendering
    bool rendering_enabled() const;
    void increment_coarse_x();
    void increment_y();
    void copy_horizontal();
    void copy_vertical();
    void fetch_background(int step);
    uint16_t background_pattern_addr() const;
    void load_background_shifters();
    void shift_background();
    void render_pixel();

    uint8_t next_tile_ = 0;        // tile fetched 2 tiles ahead of the one being drawn
    uint8_t next_attrib_ = 0;
    uint8_t next_pattern_lo_ = 0;
    uint8_t next_pattern_hi_ = 0;
    uint16_t bg_pattern_lo_ = 0;   // shift registers: high byte = tile being drawn now
    uint16_t bg_pattern_hi_ = 0;
    uint16_t bg_attrib_lo_ = 0;
    uint16_t bg_attrib_hi_ = 0;

    // Sprites (up to 8 per scanline)
    void evaluate_sprites();
    void check_sprite_overflow(int start, int height);
    static uint8_t reverse_bits(uint8_t b);
    int sprite_count_ = 0;
    bool sprite_zero_on_line_ = false;  // is OAM entry 0 among this line's sprites?
    std::array<uint8_t, 8> sprite_x_{};
    std::array<uint8_t, 8> sprite_attr_{};
    std::array<uint8_t, 8> sprite_lo_{};   // pattern bits, already flipped if needed
    std::array<uint8_t, 8> sprite_hi_{};
    std::array<uint16_t, 8> sprite_addr_{};  // pattern address each of the 8 slots fetches from
    void fetch_sprites(int step);

    std::array<uint32_t, kWidth * kHeight> framebuffer_{};  // 0xAARRGGBB
};
