#include "core/ppu.h"

#include "core/cartridge.h"

namespace {
// Standard 2C02 palette (RGB). Index with a 6-bit color from palette RAM.
constexpr uint32_t kSystemPalette[64] = {
    0x666666, 0x002A88, 0x1412A7, 0x3B00A4, 0x5C007E, 0x6E0040, 0x6C0600, 0x561D00,
    0x333500, 0x0B4800, 0x005200, 0x004F08, 0x00404D, 0x000000, 0x000000, 0x000000,
    0xADADAD, 0x155FD9, 0x4240FF, 0x7527FE, 0xA01ACC, 0xB71E7B, 0xB53120, 0x994E00,
    0x6B6D00, 0x388700, 0x0C9300, 0x008F32, 0x007C8D, 0x000000, 0x000000, 0x000000,
    0xFFFEFF, 0x64B0FF, 0x9290FF, 0xC676FF, 0xF36AFF, 0xFE6ECC, 0xFE8170, 0xEA9E22,
    0xBCBE00, 0x88D800, 0x5CE430, 0x45E082, 0x48CDDE, 0x4F4F4F, 0x000000, 0x000000,
    0xFFFEFF, 0xC0DFFF, 0xD3D2FF, 0xE8C8FF, 0xFBC2FF, 0xFEC4EA, 0xFECCC5, 0xF7D8A5,
    0xE4E594, 0xCFEF96, 0xBDF4AB, 0xB3F3CC, 0xB5EBF2, 0xB8B8B8, 0x000000, 0x000000,
};

inline uint32_t argb(uint8_t palette_index) { return 0xFF000000u | kSystemPalette[palette_index & 0x3F]; }
}  // namespace

void Ppu::reset() {
    ctrl_ = mask_ = status_ = oam_addr_ = 0;
    v_ = t_ = 0;
    fine_x_ = 0;
    w_ = false;
    read_buffer_ = 0;
    scanline_ = dot_ = 0;
    nmi_pending_ = false;
    frame_complete = false;
    odd_frame_ = false;
    nmi_delay_ = false;
    sprite_count_ = 0;
    sprite_zero_on_line_ = false;
    bg_pattern_lo_ = bg_pattern_hi_ = bg_attrib_lo_ = bg_attrib_hi_ = 0;
    next_tile_ = next_attrib_ = next_pattern_lo_ = next_pattern_hi_ = 0;
}

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------

bool Ppu::rendering_enabled() const { return (mask_ & 0x18) != 0; }  // background or sprites on

// ---- Scroll register updates ------------------------------------------------------------
// v holds the PPU's current position in the nametables, packed as  yyy NN YYYYY XXXXX:
//   XXXXX = coarse X (tile column 0-31)   YYYYY = coarse Y (tile row 0-29)
//   NN    = nametable select              yyy   = fine Y (pixel row within the tile, 0-7)
// During rendering the PPU walks v across and down the screen. When it runs off the edge of
// one nametable it flips the NN bit to continue into the neighbour, which is how scrolling
// across two screens works.

void Ppu::increment_coarse_x() {
    if ((v_ & 0x001F) == 31) {
        v_ &= uint16_t(~0x001F);  // coarse X = 0
        v_ ^= 0x0400;             // switch horizontal nametable
    } else {
        v_++;
    }
}

void Ppu::increment_y() {
    if ((v_ & 0x7000) != 0x7000) {
        v_ += 0x1000;             // next pixel row inside the same tile
        return;
    }
    v_ &= uint16_t(~0x7000);      // fine Y = 0, move to next tile row
    int coarse_y = (v_ & 0x03E0) >> 5;
    if (coarse_y == 29) {         // row 29 is the last row of tiles (30 rows x 8 = 240 pixels)
        coarse_y = 0;
        v_ ^= 0x0800;             // switch vertical nametable
    } else if (coarse_y == 31) {  // rows 30-31 are attribute data; a game scrolled there wraps without switching
        coarse_y = 0;
    } else {
        coarse_y++;
    }
    v_ = uint16_t((v_ & ~0x03E0) | (coarse_y << 5));
}

// At the end of each line, X position resets to the left edge stored in t.
void Ppu::copy_horizontal() { v_ = uint16_t((v_ & ~0x041F) | (t_ & 0x041F)); }
// At the start of each frame, Y position resets to the top stored in t.
void Ppu::copy_vertical()   { v_ = uint16_t((v_ & ~0x7BE0) | (t_ & 0x7BE0)); }

// ---- Background pipeline -------------------------------------------------------------------
// The PPU fetches one tile every 8 dots, always 2 tiles ahead of the pixel it is drawing.
// Fetched tiles go into 16-bit shift registers: the high byte is the tile being drawn now,
// the low byte is the next tile. Each dot shifts them left by one, and fine X picks which
// bit to read, which is what makes per-pixel horizontal scrolling possible.

void Ppu::load_background_shifters() {
    bg_pattern_lo_ = uint16_t((bg_pattern_lo_ & 0xFF00) | next_pattern_lo_);
    bg_pattern_hi_ = uint16_t((bg_pattern_hi_ & 0xFF00) | next_pattern_hi_);
    // The attribute (palette choice) is the same for all 8 pixels, so expand its 2 bits to 8.
    bg_attrib_lo_ = uint16_t((bg_attrib_lo_ & 0xFF00) | ((next_attrib_ & 0x01) ? 0xFF : 0x00));
    bg_attrib_hi_ = uint16_t((bg_attrib_hi_ & 0xFF00) | ((next_attrib_ & 0x02) ? 0xFF : 0x00));
}

void Ppu::shift_background() {
    bg_pattern_lo_ <<= 1;
    bg_pattern_hi_ <<= 1;
    bg_attrib_lo_ <<= 1;
    bg_attrib_hi_ <<= 1;
}

void Ppu::fetch_background(int step) {
    switch (step) {
        case 0:  // nametable byte: which tile to draw
            load_background_shifters();
            set_address_bus(0x2000);
            next_tile_ = vram_read(uint16_t(0x2000 | (v_ & 0x0FFF)));
            break;
        case 2: {  // attribute byte: one byte covers a 4x4-tile area, 2 bits per 2x2-tile quadrant
            uint16_t addr = uint16_t(0x23C0 | (v_ & 0x0C00) | ((v_ >> 4) & 0x38) | ((v_ >> 2) & 0x07));
            uint8_t attrib = vram_read(addr);
            if (v_ & 0x0040) attrib >>= 4;  // bottom half of the 4x4 area (coarse Y bit 1)
            if (v_ & 0x0002) attrib >>= 2;  // right half (coarse X bit 1)
            next_attrib_ = attrib & 0x03;
            break;
        }
        case 4:  // pattern low bitplane: 16 bytes per tile, row = fine Y
            set_address_bus(background_pattern_addr());
            next_pattern_lo_ = vram_read(background_pattern_addr());
            break;
        case 6:  // pattern high bitplane, 8 bytes after the low plane
            next_pattern_hi_ = vram_read(uint16_t(background_pattern_addr() + 8));
            break;
        case 7:
            increment_coarse_x();
            break;
        default:
            break;
    }
}

uint16_t Ppu::background_pattern_addr() const {
    uint16_t table = (ctrl_ & 0x10) ? 0x1000 : 0x0000;  // PPUCTRL bit 4 picks the table
    return uint16_t(table + next_tile_ * 16 + ((v_ >> 12) & 0x07));
}

// ---- Sprites ---------------------------------------------------------------------------------
// OAM holds 64 sprites x 4 bytes: Y, tile, attributes, X.
//   Y is one less than the screen line the sprite starts on.
//   Attributes: bits 0-1 palette (sprites use palettes 4-7), bit 5 = behind background,
//               bit 6 = flip horizontally, bit 7 = flip vertically.
// The hardware only has room for 8 sprites per scanline. At the end of each line (dot 257) it
// picks the first 8 that cover the NEXT line and fetches their pixel data. More than 8 sets the
// overflow flag, and the extras simply aren't drawn, which is why NES games flicker sprites.

void Ppu::evaluate_sprites() {
    sprite_count_ = 0;
    sprite_zero_on_line_ = false;

    const int height = (ctrl_ & 0x20) ? 16 : 8;  // PPUCTRL bit 5: 8x16 sprites

    // Unused slots still fetch, using tile $FF. The data is discarded, but MMC3 sees the addresses.
    sprite_addr_.fill((height == 16 || (ctrl_ & 0x08)) ? 0x1FF0 : 0x0FF0);
    if (scanline_ >= 240) return;  // the pre-render line never puts sprites on line 0

    for (int i = 0; i < 64; ++i) {
        const int row = scanline_ - oam_[i * 4];  // which row of the sprite lands on the next line
        if (row < 0 || row >= height) continue;

        const uint8_t tile = oam_[i * 4 + 1];
        const uint8_t attr = oam_[i * 4 + 2];
        const int r = (attr & 0x80) ? (height - 1 - row) : row;  // vertical flip

        uint16_t addr;
        if (height == 8) {
            const uint16_t table = (ctrl_ & 0x08) ? 0x1000 : 0x0000;  // PPUCTRL bit 3
            addr = uint16_t(table + tile * 16 + r);
        } else {
            // 8x16: bit 0 of the tile number picks the pattern table, and the sprite is two
            // tiles stacked (even tile on top, odd tile below).
            const uint16_t table = (tile & 1) ? 0x1000 : 0x0000;
            const uint8_t top = tile & 0xFE;
            addr = uint16_t(table + (top + (r >= 8 ? 1 : 0)) * 16 + (r & 7));
        }

        sprite_addr_[sprite_count_] = addr;
        sprite_x_[sprite_count_] = oam_[i * 4 + 3];
        sprite_attr_[sprite_count_] = attr;
        if (i == 0) sprite_zero_on_line_ = true;
        if (++sprite_count_ == 8) {
            check_sprite_overflow(i + 1, height);  // the scan for a 9th sprite (with its bug)
            break;
        }
    }
}

// Dots 257-320: each of the 8 slots takes 8 dots to fetch its two pattern bytes. Reading them at
// the real time matters when a game switches CHR banks partway through the screen.
void Ppu::fetch_sprites(int step) {
    const int slot = step / 8;
    const uint16_t addr = sprite_addr_[slot];
    const bool flip = sprite_attr_[slot] & 0x40;
    switch (step % 8) {
        case 0:  // two unused nametable fetches
            set_address_bus(0x2000);
            break;
        case 4: {
            set_address_bus(addr);
            const uint8_t lo = vram_read(addr);
            sprite_lo_[slot] = flip ? reverse_bits(lo) : lo;
            break;
        }
        case 6: {
            const uint8_t hi = vram_read(uint16_t(addr + 8));
            sprite_hi_[slot] = flip ? reverse_bits(hi) : hi;
            break;
        }
        default:
            break;
    }
}

// After 8 sprites are found, the PPU keeps scanning OAM for a 9th to set the overflow flag,
// but a hardware bug increments the byte offset along with the sprite index. So for each sprite
// that misses, the next one's tile, attribute or X byte gets treated as its Y coordinate.
// This produces both false positives and false negatives, and is reproduced here exactly.
void Ppu::check_sprite_overflow(int start, int height) {
    int m = 0;
    for (int n = start; n < 64; ++n) {
        const int row = scanline_ - oam_[n * 4 + m];
        if (row >= 0 && row < height) {
            status_ |= 0x20;
            return;
        }
        m = (m + 1) & 3;  // the bug
    }
}

uint8_t Ppu::reverse_bits(uint8_t b) {
    b = uint8_t((b & 0xF0) >> 4 | (b & 0x0F) << 4);
    b = uint8_t((b & 0xCC) >> 2 | (b & 0x33) << 2);
    b = uint8_t((b & 0xAA) >> 1 | (b & 0x55) << 1);
    return b;
}

// ---- Pixel output ------------------------------------------------------------------------------

void Ppu::render_pixel() {
    const int x = dot_ - 1;
    uint8_t pixel = 0, palette = 0;

    const bool show_bg = mask_ & 0x08;
    const bool show_left_bg = mask_ & 0x02;  // games can hide the leftmost 8 pixels
    if (show_bg && (x >= 8 || show_left_bg)) {
        const uint16_t bit = uint16_t(0x8000 >> fine_x_);
        pixel = uint8_t(((bg_pattern_lo_ & bit) ? 1 : 0) | ((bg_pattern_hi_ & bit) ? 2 : 0));
        palette = uint8_t(((bg_attrib_lo_ & bit) ? 1 : 0) | ((bg_attrib_hi_ & bit) ? 2 : 0));
    }

    // Sprite pixel: the first sprite in OAM order with an opaque pixel here wins.
    uint8_t spr_pixel = 0, spr_palette = 0;
    bool spr_behind = false, spr_is_zero = false;
    const bool show_spr = mask_ & 0x10;
    const bool show_left_spr = mask_ & 0x04;
    if (show_spr && (x >= 8 || show_left_spr)) {
        for (int i = 0; i < sprite_count_; ++i) {
            const int offset = x - sprite_x_[i];
            if (offset < 0 || offset > 7) continue;
            const int bit = 7 - offset;
            const uint8_t p = uint8_t(((sprite_lo_[i] >> bit) & 1) | (((sprite_hi_[i] >> bit) & 1) << 1));
            if (p == 0) continue;  // transparent: a later sprite may still show through
            spr_pixel = p;
            spr_palette = uint8_t((sprite_attr_[i] & 0x03) + 4);
            spr_behind = sprite_attr_[i] & 0x20;
            spr_is_zero = (i == 0) && sprite_zero_on_line_;
            break;
        }
    }

    // Sprite 0 hit: sprite 0 and the background both opaque on the same pixel. Games poll this
    // flag to time mid-frame effects, e.g. Super Mario Bros. splits its scroll under the status bar.
    // (Clipping above already zeroes pixels in the left 8 columns when either is hidden there.)
    if (spr_is_zero && pixel && spr_pixel && x != 255) status_ |= 0x40;

    // Priority: a sprite marked "behind" only shows where the background is transparent.
    if (spr_pixel && (!pixel || !spr_behind)) {
        pixel = spr_pixel;
        palette = spr_palette;
    }

    // Pixel value 0 is transparent and shows the universal background colour ($3F00).
    uint16_t color_addr = uint16_t(0x3F00 + (pixel ? (palette * 4 + pixel) : 0));
    // Hardware quirk: with rendering off, if v points into palette RAM the PPU outputs that
    // palette entry instead of the backdrop. Demos use it to show more colours on screen.
    if (!rendering_enabled() && (v_ & 0x3F00) == 0x3F00) color_addr = v_;
    uint8_t color = vram_read(color_addr);
    if (mask_ & 0x01) color &= 0x30;  // greyscale mode
    framebuffer_[scanline_ * kWidth + x] = argb(color);
}

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------

void Ppu::clock() {
    const bool visible_line = scanline_ < 240;
    const bool prerender_line = scanline_ == 261;
    const bool rendering = rendering_enabled();

    if (rendering && (visible_line || prerender_line)) {
        // Dots 2-257 fetch for this line; dots 321-336 prefetch the first two tiles of the next.
        if ((dot_ >= 2 && dot_ <= 257) || (dot_ >= 321 && dot_ <= 337)) {
            shift_background();
            fetch_background((dot_ - 1) % 8);
        }
        if (dot_ == 256) increment_y();
        if (dot_ == 257) {
            copy_horizontal();
            // Visible pixels for this line are done, so the sprite set can be replaced.
            evaluate_sprites();
        }
        if (dot_ >= 257 && dot_ <= 320) {
            fetch_sprites(dot_ - 257);
            oam_addr_ = 0;  // the PPU resets OAMADDR while fetching sprites
        }
        if (prerender_line && dot_ >= 280 && dot_ <= 304) copy_vertical();
    }

    // Output after this dot's shift, matching the hardware order. Drawing before the shift put
    // every background pixel one column to the right (caught by blargg's sprite hit alignment test).
    if (visible_line && dot_ >= 1 && dot_ <= 256) render_pixel();

    if (scanline_ == 241 && dot_ == 1) {
        status_ |= 0x80;                     // enter vblank
        if (ctrl_ & 0x80) nmi_pending_ = true;
    }
    if (prerender_line && dot_ == 1) {
        status_ &= uint8_t(~0xE0);           // clear vblank, sprite 0 hit, overflow
    }

    // Odd frames are one dot shorter when rendering is on (the pre-render line skips its last dot).
    // This keeps the NTSC picture's colour artifacts from crawling. Some test ROMs check it.
    if (prerender_line && dot_ == 339 && odd_frame_ && rendering) dot_ = 340;

    // Once the picture is done, the bus goes back to showing v.
    if (rendering && scanline_ == 240 && dot_ == 0) set_address_bus(v_);

    ++total_dots_;
    if (++dot_ > 340) {
        dot_ = 0;
        if (++scanline_ > 261) {
            scanline_ = 0;
            frame_complete = true;
            odd_frame_ = !odd_frame_;
        }
    }
}

// ---------------------------------------------------------------------------
// CPU-facing registers
// ---------------------------------------------------------------------------

uint8_t Ppu::cpu_read(uint16_t reg) {
    switch (reg) {
        case 2: {  // PPUSTATUS
            uint8_t result = uint8_t((status_ & 0xE0) | (read_buffer_ & 0x1F));
            status_ &= uint8_t(~0x80);
            w_ = false;
            return result;
        }
        case 4: {  // OAMDATA
            uint8_t v = oam_[oam_addr_];
            if ((oam_addr_ & 3) == 2) v &= 0xE3;  // attribute bits 2-4 don't exist and read as 0
            return v;
        }
        case 7: {  // PPUDATA - reads are buffered, except palette reads
            uint8_t result = read_buffer_;
            if ((v_ & 0x3FFF) >= 0x3F00) {
                // Palette reads return immediately, and the buffer is filled with the nametable
                // byte that sits "under" the palette ($2F00-$2FFF mirror).
                result = vram_read(v_);
                read_buffer_ = vram_read(uint16_t(v_ - 0x1000));
            } else {
                read_buffer_ = vram_read(v_);
            }
            v_ = uint16_t(v_ + ((ctrl_ & 0x04) ? 32 : 1));
            set_address_bus(v_);
            return result;
        }
        default:
            return 0;  // write-only registers read as open bus
    }
}

void Ppu::cpu_write(uint16_t reg, uint8_t value) {
    switch (reg) {
        case 0:  // PPUCTRL
            // Enabling NMI during vblank triggers one immediately.
            // The real CPU only notices it after finishing the instruction that follows the write.
            if (!(ctrl_ & 0x80) && (value & 0x80) && (status_ & 0x80)) {
                nmi_pending_ = true;
                nmi_delay_ = true;
            }
            ctrl_ = value;
            t_ = uint16_t((t_ & 0xF3FF) | ((value & 0x03) << 10));  // nametable select
            break;
        case 1: mask_ = value; break;
        case 3: oam_addr_ = value; break;
        case 4: oam_[oam_addr_++] = value; break;
        case 5:  // PPUSCROLL
            if (!w_) {
                fine_x_ = value & 0x07;
                t_ = uint16_t((t_ & 0xFFE0) | (value >> 3));
            } else {
                t_ = uint16_t((t_ & 0x8C1F) | ((value & 0x07) << 12) | ((value & 0xF8) << 2));
            }
            w_ = !w_;
            break;
        case 6:  // PPUADDR
            if (!w_) {
                t_ = uint16_t((t_ & 0x00FF) | ((value & 0x3F) << 8));
            } else {
                t_ = uint16_t((t_ & 0xFF00) | value);
                v_ = t_;
                set_address_bus(v_);
            }
            w_ = !w_;
            break;
        case 7:  // PPUDATA
            vram_write(v_, value);
            v_ = uint16_t(v_ + ((ctrl_ & 0x04) ? 32 : 1));
            set_address_bus(v_);
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// PPU address space
// ---------------------------------------------------------------------------

uint16_t Ppu::nametable_index(uint16_t addr) const {
    uint16_t offset = (addr - 0x2000) & 0x0FFF;  // $2000-$2FFF, with $3000-$3EFF mirrored down
    uint16_t table = offset / 0x400;              // which logical nametable 0-3
    uint16_t inner = offset % 0x400;
    switch (cart_.mirroring()) {
        case Mirroring::Vertical:         return uint16_t((table & 1) * 0x400 + inner);  // 0,1,0,1
        case Mirroring::Horizontal:       return uint16_t((table >> 1) * 0x400 + inner); // 0,0,1,1
        case Mirroring::SingleScreenLow:  return inner;
        case Mirroring::SingleScreenHigh: return uint16_t(0x400 + inner);
        case Mirroring::FourScreen:       return uint16_t(table * 0x400 + inner);
    }
    return inner;
}

void Ppu::set_address_bus(uint16_t addr) { cart_.on_ppu_address(uint16_t(addr & 0x3FFF), total_dots_); }

uint8_t Ppu::vram_read(uint16_t addr) {
    addr &= 0x3FFF;
    if (addr < 0x2000) return cart_.ppu_read(addr);
    if (addr < 0x3F00) return nametables_[nametable_index(addr)];
    uint16_t p = addr & 0x1F;
    if ((p & 0x13) == 0x10) p &= 0x0F;  // $3F10/$14/$18/$1C mirror $3F00/$04/$08/$0C
    return palette_[p];
}

void Ppu::vram_write(uint16_t addr, uint8_t value) {
    addr &= 0x3FFF;
    if (addr < 0x2000) { cart_.ppu_write(addr, value); return; }
    if (addr < 0x3F00) { nametables_[nametable_index(addr)] = value; return; }
    uint16_t p = addr & 0x1F;
    if ((p & 0x13) == 0x10) p &= 0x0F;
    palette_[p] = value & 0x3F;
}

// ---------------------------------------------------------------------------
// Debug
// ---------------------------------------------------------------------------

void Ppu::render_pattern_tables_debug() {
    // Greys from the system palette: black, dark grey, light grey, white.
    const uint32_t shades[4] = {argb(0x0F), argb(0x00), argb(0x10), argb(0x30)};
    framebuffer_.fill(0xFF000000u);

    for (int table = 0; table < 2; ++table) {
        for (int tile = 0; tile < 256; ++tile) {
            int tx = tile % 16, ty = tile / 16;
            for (int row = 0; row < 8; ++row) {
                uint16_t base = uint16_t(table * 0x1000 + tile * 16 + row);
                uint8_t lo = vram_read(base);
                uint8_t hi = vram_read(uint16_t(base + 8));
                for (int col = 0; col < 8; ++col) {
                    int bit = 7 - col;
                    int pixel = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
                    int x = table * 128 + tx * 8 + col;
                    int y = ty * 8 + row;
                    framebuffer_[y * kWidth + x] = shades[pixel];
                }
            }
        }
    }
}
