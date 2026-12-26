#include "core/cartridge.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "core/mappers/mapper_000.h"
#include "core/mappers/mapper_001.h"
#include "core/mappers/mapper_002.h"
#include "core/mappers/mapper_003.h"
#include "core/mappers/mapper_004.h"

// iNES header layout: https://www.nesdev.org/wiki/INES
//   0-3  "NES\x1A"
//   4    PRG ROM size in 16 KB units
//   5    CHR ROM size in 8 KB units (0 = board uses 8 KB CHR RAM)
//   6    flags: bit0 mirroring (1 = vertical), bit1 battery, bit2 trainer, bit3 four-screen,
//               bits4-7 low nibble of mapper number
//   7    flags: bits4-7 high nibble of mapper number (bits 2-3 == 0b10 means NES 2.0)
Cartridge::Cartridge(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Could not open ROM: " + path);

    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (data.size() < 16 || data[0] != 'N' || data[1] != 'E' || data[2] != 'S' || data[3] != 0x1A)
        throw std::runtime_error("Not an iNES file: " + path);

    const size_t prg_size = size_t(data[4]) * 0x4000;
    const size_t chr_size = size_t(data[5]) * 0x2000;
    const uint8_t flags6 = data[6];
    const uint8_t flags7 = data[7];
    mapper_id_ = uint8_t((flags7 & 0xF0) | (flags6 >> 4));

    // Some old dumping tools wrote text over bytes 7-15, which corrupts the high half of the
    // mapper number. If the last header bytes aren't blank, trust only the low half.
    const bool nes2 = (flags7 & 0x0C) == 0x08;
    if (!nes2 && (data[12] | data[13] | data[14] | data[15]) != 0) mapper_id_ &= 0x0F;

    Mirroring mirroring = (flags6 & 0x01) ? Mirroring::Vertical : Mirroring::Horizontal;
    if (flags6 & 0x08) mirroring = Mirroring::FourScreen;
    has_battery_ = flags6 & 0x02;

    if (prg_size == 0) throw std::runtime_error("ROM has no program data: " + path);

    size_t offset = 16;
    if (flags6 & 0x04) offset += 512;  // skip trainer

    if (data.size() < offset + prg_size + chr_size)
        throw std::runtime_error("ROM file is truncated: " + path);

    prg_.assign(data.begin() + offset, data.begin() + offset + prg_size);
    offset += prg_size;

    const bool chr_is_ram = (chr_size == 0);
    if (chr_is_ram) chr_.assign(0x2000, 0);
    else chr_.assign(data.begin() + offset, data.begin() + offset + chr_size);

    switch (mapper_id_) {
        case 0: mapper_ = std::make_unique<Mapper000>(prg_, chr_, chr_is_ram, mirroring); break;
        case 1: mapper_ = std::make_unique<Mapper001>(prg_, chr_, chr_is_ram, mirroring); break;
        case 2: mapper_ = std::make_unique<Mapper002>(prg_, chr_, chr_is_ram, mirroring); break;
        case 3: mapper_ = std::make_unique<Mapper003>(prg_, chr_, chr_is_ram, mirroring); break;
        case 4: mapper_ = std::make_unique<Mapper004>(prg_, chr_, chr_is_ram, mirroring); break;
        default:
            throw std::runtime_error("Mapper " + std::to_string(mapper_id_) + " not implemented yet");
    }
}

Cartridge::LoadResult Cartridge::load_save(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::filesystem::exists(path) ? LoadResult::Invalid : LoadResult::NoFile;
    const std::vector<char> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    auto& ram = mapper_->prg_ram();
    if (data.size() != ram.size()) return LoadResult::Invalid;
    for (size_t i = 0; i < ram.size(); ++i) ram[i] = uint8_t(data[i]);
    last_saved_ = ram;
    return LoadResult::Loaded;
}

bool Cartridge::save_changed() const { return mapper_->prg_ram() != last_saved_; }

// Writes to a temporary file and then renames it over the old save, so a crash or power cut
// halfway through can't leave a half-written save behind.
bool Cartridge::store_save(const std::string& path) {
    const auto& ram = mapper_->prg_ram();
    const std::string temp = path + ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        for (uint8_t b : ram) file.put(char(b));
        file.close();
        if (!file) return false;
    }
    std::error_code error;
    std::filesystem::rename(temp, path, error);
    if (error) return false;
    last_saved_ = ram;
    return true;
}

uint32_t Cartridge::checksum() const {  // FNV-1a
    uint32_t hash = 2166136261u;
    for (uint8_t b : prg_) hash = (hash ^ b) * 16777619u;
    if (!mapper_->has_chr_ram()) for (uint8_t b : chr_) hash = (hash ^ b) * 16777619u;
    return hash;
}
