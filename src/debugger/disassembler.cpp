#include "debugger/disassembler.h"

#include <cstdio>

namespace {
// One row per 16 opcodes. A leading * marks unofficial opcodes.
constexpr const char* kNames[256] = {
    "BRK","ORA","*JAM","*SLO","*NOP","ORA","ASL","*SLO","PHP","ORA","ASL","*ANC","*NOP","ORA","ASL","*SLO",
    "BPL","ORA","*JAM","*SLO","*NOP","ORA","ASL","*SLO","CLC","ORA","*NOP","*SLO","*NOP","ORA","ASL","*SLO",
    "JSR","AND","*JAM","*RLA","BIT","AND","ROL","*RLA","PLP","AND","ROL","*ANC","BIT","AND","ROL","*RLA",
    "BMI","AND","*JAM","*RLA","*NOP","AND","ROL","*RLA","SEC","AND","*NOP","*RLA","*NOP","AND","ROL","*RLA",
    "RTI","EOR","*JAM","*SRE","*NOP","EOR","LSR","*SRE","PHA","EOR","LSR","*ALR","JMP","EOR","LSR","*SRE",
    "BVC","EOR","*JAM","*SRE","*NOP","EOR","LSR","*SRE","CLI","EOR","*NOP","*SRE","*NOP","EOR","LSR","*SRE",
    "RTS","ADC","*JAM","*RRA","*NOP","ADC","ROR","*RRA","PLA","ADC","ROR","*ARR","JMP","ADC","ROR","*RRA",
    "BVS","ADC","*JAM","*RRA","*NOP","ADC","ROR","*RRA","SEI","ADC","*NOP","*RRA","*NOP","ADC","ROR","*RRA",
    "*NOP","STA","*NOP","*SAX","STY","STA","STX","*SAX","DEY","*NOP","TXA","*XAA","STY","STA","STX","*SAX",
    "BCC","STA","*JAM","*SHA","STY","STA","STX","*SAX","TYA","STA","TXS","*TAS","*SHY","STA","*SHX","*SHA",
    "LDY","LDA","LDX","*LAX","LDY","LDA","LDX","*LAX","TAY","LDA","TAX","*LXA","LDY","LDA","LDX","*LAX",
    "BCS","LDA","*JAM","*LAX","LDY","LDA","LDX","*LAX","CLV","LDA","TSX","*LAS","LDY","LDA","LDX","*LAX",
    "CPY","CMP","*NOP","*DCP","CPY","CMP","DEC","*DCP","INY","CMP","DEX","*SBX","CPY","CMP","DEC","*DCP",
    "BNE","CMP","*JAM","*DCP","*NOP","CMP","DEC","*DCP","CLD","CMP","*NOP","*DCP","*NOP","CMP","DEC","*DCP",
    "CPX","SBC","*NOP","*ISB","CPX","SBC","INC","*ISB","INX","SBC","NOP","*SBC","CPX","SBC","INC","*ISB",
    "BEQ","SBC","*JAM","*ISB","*NOP","SBC","INC","*ISB","SED","SBC","*NOP","*ISB","*NOP","SBC","INC","*ISB"};

enum class Mode { Implied, Accumulator, Immediate, ZeroPage, ZeroPageX, ZeroPageY, Absolute, AbsoluteX,
                  AbsoluteY, Indirect, IndirectX, IndirectY, Relative };

// The 6502's opcode grid is regular: the low 5 bits give the addressing mode, with a few exceptions.
Mode mode_of(uint8_t op) {
    switch (op) {
        case 0x20: return Mode::Absolute;
        case 0x6C: return Mode::Indirect;
        case 0x00: case 0x40: case 0x60: return Mode::Implied;
        case 0x0A: case 0x2A: case 0x4A: case 0x6A: return Mode::Accumulator;
        case 0x96: case 0x97: case 0xB6: case 0xB7: return Mode::ZeroPageY;
        case 0x9E: case 0x9F: case 0xBE: case 0xBF: return Mode::AbsoluteY;
        default: break;
    }
    switch (op & 0x1F) {
        case 0x00: case 0x09: case 0x0B: return Mode::Immediate;
        case 0x02: return op >= 0x80 ? Mode::Immediate : Mode::Implied;
        case 0x01: case 0x03: return Mode::IndirectX;
        case 0x04: case 0x05: case 0x06: case 0x07: return Mode::ZeroPage;
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: return Mode::Absolute;
        case 0x10: return Mode::Relative;
        case 0x11: case 0x13: return Mode::IndirectY;
        case 0x14: case 0x15: case 0x16: case 0x17: return Mode::ZeroPageX;
        case 0x19: case 0x1B: return Mode::AbsoluteY;
        case 0x1C: case 0x1D: case 0x1E: case 0x1F: return Mode::AbsoluteX;
        default: return Mode::Implied;
    }
}
}  // namespace

DecodedInstruction disassemble(const std::function<uint8_t(uint16_t)>& read, uint16_t addr) {
    const uint8_t op = read(addr);
    const unsigned lo = read(uint16_t(addr + 1));
    const unsigned word = lo | unsigned(read(uint16_t(addr + 2)) << 8);

    DecodedInstruction out;
    const char* name = kNames[op];
    out.unofficial = name[0] == '*';
    if (out.unofficial) ++name;

    char operand[16] = "";
    auto format = [&](int length, const char* pattern, unsigned value) {
        out.length = length;
        std::snprintf(operand, sizeof operand, pattern, value);
    };
    switch (mode_of(op)) {
        case Mode::Implied: break;
        case Mode::Accumulator: operand[0] = ' '; operand[1] = 'A'; operand[2] = 0; break;
        case Mode::Immediate: format(2, " #$%02X", lo); break;
        case Mode::ZeroPage: format(2, " $%02X", lo); break;
        case Mode::ZeroPageX: format(2, " $%02X,X", lo); break;
        case Mode::ZeroPageY: format(2, " $%02X,Y", lo); break;
        case Mode::Absolute: format(3, " $%04X", word); break;
        case Mode::AbsoluteX: format(3, " $%04X,X", word); break;
        case Mode::AbsoluteY: format(3, " $%04X,Y", word); break;
        case Mode::Indirect: format(3, " ($%04X)", word); break;
        case Mode::IndirectX: format(2, " ($%02X,X)", lo); break;
        case Mode::IndirectY: format(2, " ($%02X),Y", lo); break;
        case Mode::Relative: format(2, " $%04X", unsigned(uint16_t(addr + 2 + int8_t(lo)))); break;
    }
    out.text = std::string(name) + operand;
    return out;
}
