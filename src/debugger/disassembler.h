#pragma once
#include <cstdint>
#include <functional>
#include <string>

struct DecodedInstruction {
    std::string text;  // "LDA $2002", "BNE $C010", ...
    int length = 1;    // bytes, including the opcode
    bool unofficial = false;
};

// Turns the machine code at addr into readable assembly. read must have no side effects (Bus::peek).
DecodedInstruction disassemble(const std::function<uint8_t(uint16_t)>& read, uint16_t addr);
