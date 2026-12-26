#include "core/apu.h"

#include <algorithm>

namespace {
constexpr uint8_t kLengthTable[32] = {10, 254, 20, 2,  40, 4,  80, 6,  160, 8,  60, 10, 14, 12, 26, 14,
                                      12, 16,  24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30};
constexpr uint8_t kDuty[4][8] = {{0, 1, 0, 0, 0, 0, 0, 0},   // 12.5%
                                 {0, 1, 1, 0, 0, 0, 0, 0},   // 25%
                                 {0, 1, 1, 1, 1, 0, 0, 0},   // 50%
                                 {1, 0, 0, 1, 1, 1, 1, 1}};  // 25% inverted
constexpr uint8_t kTriangle[32] = {15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5,  4,  3,  2,  1,  0,
                                   0,  1,  2,  3,  4,  5,  6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
// Timer periods in CPU cycles (NTSC).
constexpr uint16_t kNoisePeriod[16] = {4,   8,   16,  32,  64,  96,   128,  160,
                                       202, 254, 380, 508, 762, 1016, 2034, 4068};
constexpr uint16_t kDmcPeriod[16] = {428, 380, 340, 320, 286, 254, 226, 214,
                                     190, 160, 142, 128, 106, 84,  72,  54};
}  // namespace

void Apu::reset() {
    pulse_[0] = Pulse{};
    pulse_[1] = Pulse{};
    pulse_[0].ones_complement = true;
    triangle_ = Triangle{};
    noise_ = Noise{};
    dmc_ = Dmc{};
    five_step_ = irq_inhibit_ = frame_irq_ = false;
    frame_cycle_ = 0;
    frame_reset_delay_ = 0;
    odd_cycle_ = false;
    ahead_ = 0;
    stall_ = 0;
    samples_.clear();
}

// ---------------------------------------------------------------------------
// Building blocks shared by the channels
// ---------------------------------------------------------------------------

void Apu::Envelope::clock() {
    if (start) {
        start = false;
        decay = 15;
        divider = period;
    } else if (divider == 0) {
        divider = period;
        if (decay) --decay;
        else if (loop) decay = 15;
    } else {
        --divider;
    }
}

void Apu::LengthCounter::load(uint8_t index) {
    if (enabled) count = kLengthTable[index & 31];
}

// ---------------------------------------------------------------------------
// Channels
// ---------------------------------------------------------------------------

int Apu::Pulse::sweep_target() const {
    const int change = period >> sweep_shift;
    if (!sweep_negate) return period + change;
    return std::max(0, period - change - (ones_complement ? 1 : 0));
}

void Apu::Pulse::clock_timer() {
    if (timer == 0) {
        timer = period;
        step = (step + 1) & 7;
    } else {
        --timer;
    }
}

// Slides the pitch up or down. This is the "boing" of a jump sound.
void Apu::Pulse::clock_sweep() {
    if (sweep_divider == 0 && sweep_on && sweep_shift && !muted()) period = uint16_t(sweep_target());
    if (sweep_divider == 0 || sweep_reload) {
        sweep_divider = sweep_period;
        sweep_reload = false;
    } else {
        --sweep_divider;
    }
}

uint8_t Apu::Pulse::output() const {
    return (length.count && !muted() && kDuty[duty][step]) ? env.volume() : 0;
}

void Apu::Triangle::clock_timer() {
    if (timer == 0) {
        timer = period;
        // When silenced, the triangle holds its level instead of dropping to 0, which avoids a pop.
        // Periods 0 and 1 are far above hearing; games use them as "off", so hold there too.
        if (length.count && linear && period >= 2) step = (step + 1) & 31;
    } else {
        --timer;
    }
}

void Apu::Triangle::clock_linear() {
    if (linear_reload) linear = linear_period;
    else if (linear) --linear;
    if (!length.halt) linear_reload = false;
}

uint8_t Apu::Triangle::output() const { return kTriangle[step]; }

// A 15-bit shift register whose feedback makes a pseudo-random bit pattern. Short mode repeats
// every 93 steps instead of 32767, which sounds metallic rather than like static.
void Apu::Noise::clock_timer() {
    if (timer == 0) {
        timer = uint16_t(period - 1);
        const uint16_t feedback = uint16_t((shift ^ (shift >> (short_mode ? 6 : 1))) & 1);
        shift = uint16_t((shift >> 1) | (feedback << 14));
    } else {
        --timer;
    }
}

// DMC samples are 1 bit each: 1 nudges the output level up by 2, 0 nudges it down.
void Apu::clock_dmc() {
    if (dmc_.timer > 0) { --dmc_.timer; return; }
    dmc_.timer = uint16_t(dmc_.period - 1);

    if (!dmc_.silent) {
        if (dmc_.shift & 1) { if (dmc_.level <= 125) dmc_.level += 2; }
        else if (dmc_.level >= 2) dmc_.level -= 2;
    }
    dmc_.shift >>= 1;

    if (--dmc_.bits == 0) {
        dmc_.bits = 8;
        dmc_.silent = !dmc_.buffer_full;
        if (dmc_.buffer_full) {
            dmc_.shift = dmc_.buffer;
            dmc_.buffer_full = false;
            refill_dmc();
        }
    }
}

void Apu::refill_dmc() {
    if (dmc_.buffer_full || dmc_.remaining == 0) return;
    dmc_.buffer = read_memory_ ? read_memory_(dmc_.addr) : 0;
    dmc_.buffer_full = true;
    stall_ += 4;  // the CPU is paused while the APU uses the bus
    dmc_.addr = dmc_.addr == 0xFFFF ? 0x8000 : uint16_t(dmc_.addr + 1);
    if (--dmc_.remaining == 0) {
        if (dmc_.loop) {
            dmc_.addr = dmc_.start_addr;
            dmc_.remaining = dmc_.start_length;
        } else if (dmc_.irq_enabled) {
            dmc_.irq = true;
        }
    }
}

// ---------------------------------------------------------------------------
// Frame counter
// ---------------------------------------------------------------------------

void Apu::quarter_frame() {
    pulse_[0].env.clock();
    pulse_[1].env.clock();
    noise_.env.clock();
    triangle_.clock_linear();
}

void Apu::half_frame() {
    for (Pulse& p : pulse_) {
        p.length.clock();
        p.clock_sweep();
    }
    triangle_.length.clock();
    noise_.length.clock();
}

// Two modes: 4 steps with an optional IRQ at the end, or 5 steps with none.
void Apu::clock_frame_counter() {
    if (frame_reset_delay_ > 0 && --frame_reset_delay_ == 0) {
        frame_cycle_ = 0;
        if (five_step_) { quarter_frame(); half_frame(); }
        return;
    }

    ++frame_cycle_;
    switch (frame_cycle_) {
        case 7457:
        case 22371:
            quarter_frame();
            break;
        case 14913:
            quarter_frame();
            half_frame();
            break;
        case 29828:
            if (!five_step_ && !irq_inhibit_) frame_irq_ = true;
            break;
        case 29829:
            if (!five_step_) {
                quarter_frame();
                half_frame();
                if (!irq_inhibit_) frame_irq_ = true;
            }
            break;
        case 29830:
            if (!five_step_) {
                if (!irq_inhibit_) frame_irq_ = true;
                frame_cycle_ = 0;
            }
            break;
        case 37281:
            quarter_frame();
            half_frame();
            break;
        case 37282:
            frame_cycle_ = 0;
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------

void Apu::clock() {
    clock_frame_counter();
    if (odd_cycle_) {  // pulse timers run at half the CPU rate
        pulse_[0].clock_timer();
        pulse_[1].clock_timer();
    }
    odd_cycle_ = !odd_cycle_;
    triangle_.clock_timer();
    noise_.clock_timer();
    clock_dmc();
    if (sample_rate_ > 0) output_sample(mix());
}

void Apu::run(uint32_t cpu_cycles) {
    const uint32_t n = cpu_cycles > ahead_ ? cpu_cycles - ahead_ : 0;
    ahead_ = 0;
    for (uint32_t i = 0; i < n; ++i) clock();
}

// The CPU runs a whole instruction before the APU catches up, but an instruction touches a
// register on its last cycle (the 4th for LDA/STA $40xx). Running the first 3 cycles before the
// access makes register reads and writes land on the right cycle.
void Apu::sync_for_access() {
    if (ahead_) return;
    for (int i = 0; i < 3; ++i) clock();
    ahead_ = 3;
}

// ---------------------------------------------------------------------------
// Registers
// ---------------------------------------------------------------------------

void Apu::write(uint16_t addr, uint8_t value) {
    sync_for_access();

    if (addr < 0x4008) {
        Pulse& p = pulse_[(addr >> 2) & 1];
        switch (addr & 3) {
            case 0:
                p.duty = value >> 6;
                p.length.halt = value & 0x20;
                p.env.write(value);
                break;
            case 1:
                p.sweep_on = value & 0x80;
                p.sweep_period = (value >> 4) & 7;
                p.sweep_negate = value & 0x08;
                p.sweep_shift = value & 7;
                p.sweep_reload = true;
                break;
            case 2:
                p.period = uint16_t((p.period & 0x700) | value);
                break;
            case 3:
                p.period = uint16_t((p.period & 0x0FF) | ((value & 7) << 8));
                p.length.load(value >> 3);
                p.step = 0;
                p.env.start = true;
                break;
        }
        return;
    }

    switch (addr) {
        case 0x4008:
            triangle_.length.halt = value & 0x80;
            triangle_.linear_period = value & 0x7F;
            break;
        case 0x400A:
            triangle_.period = uint16_t((triangle_.period & 0x700) | value);
            break;
        case 0x400B:
            triangle_.period = uint16_t((triangle_.period & 0x0FF) | ((value & 7) << 8));
            triangle_.length.load(value >> 3);
            triangle_.linear_reload = true;
            break;
        case 0x400C:
            noise_.length.halt = value & 0x20;
            noise_.env.write(value);
            break;
        case 0x400E:
            noise_.short_mode = value & 0x80;
            noise_.period = kNoisePeriod[value & 15];
            break;
        case 0x400F:
            noise_.length.load(value >> 3);
            noise_.env.start = true;
            break;
        case 0x4010:
            dmc_.irq_enabled = value & 0x80;
            if (!dmc_.irq_enabled) dmc_.irq = false;
            dmc_.loop = value & 0x40;
            dmc_.period = kDmcPeriod[value & 15];
            break;
        case 0x4011:
            dmc_.level = value & 0x7F;
            break;
        case 0x4012:
            dmc_.start_addr = uint16_t(0xC000 + value * 64);
            break;
        case 0x4013:
            dmc_.start_length = uint16_t(value * 16 + 1);
            break;
        case 0x4015: {  // channel on/off switches
            LengthCounter* counters[4] = {&pulse_[0].length, &pulse_[1].length, &triangle_.length, &noise_.length};
            for (int i = 0; i < 4; ++i) {
                counters[i]->enabled = value & (1 << i);
                if (!counters[i]->enabled) counters[i]->count = 0;
            }
            dmc_.irq = false;
            if (!(value & 0x10)) {
                dmc_.remaining = 0;
            } else if (dmc_.remaining == 0) {
                dmc_.addr = dmc_.start_addr;
                dmc_.remaining = dmc_.start_length;
                refill_dmc();
            }
            break;
        }
        case 0x4017:  // frame counter mode; takes effect 3 or 4 cycles later
            five_step_ = value & 0x80;
            irq_inhibit_ = value & 0x40;
            if (irq_inhibit_) frame_irq_ = false;
            frame_reset_delay_ = odd_cycle_ ? 4 : 3;
            break;
        default:
            break;
    }
}

uint8_t Apu::read_status() {
    sync_for_access();
    uint8_t s = 0;
    if (pulse_[0].length.count) s |= 0x01;
    if (pulse_[1].length.count) s |= 0x02;
    if (triangle_.length.count) s |= 0x04;
    if (noise_.length.count) s |= 0x08;
    if (dmc_.remaining) s |= 0x10;
    if (frame_irq_) s |= 0x40;
    if (dmc_.irq) s |= 0x80;
    frame_irq_ = false;  // reading acknowledges the frame IRQ (but not the DMC one)
    return s;
}

// ---------------------------------------------------------------------------
// Audio output
// ---------------------------------------------------------------------------

// The real mixer is a resistor network, so channels don't simply add up: loud ones squash the
// others. These formulas are the standard model of it (NESdev wiki, "APU Mixer").
float Apu::mix() const {
    const int pulses = pulse_[0].output() + pulse_[1].output();
    const float pulse_out = pulses ? 95.88f / (8128.0f / float(pulses) + 100.0f) : 0.0f;
    const float tnd = float(triangle_.output()) / 8227.0f + float(noise_.output()) / 12241.0f +
                      float(dmc_.level) / 22638.0f;
    const float tnd_out = tnd > 0.0f ? 159.79f / (1.0f / tnd + 100.0f) : 0.0f;
    return pulse_out + tnd_out;
}

// The APU produces a new level 1.79 million times a second; a sound card wants about 48,000.
// Averaging every level inside each output sample removes most of the ultrasonic content that
// would otherwise fold back into hearing range as harsh whistling.
void Apu::output_sample(float value) {
    sample_sum_ += value;
    ++sample_cycles_;
    sample_phase_ += sample_rate_;
    if (sample_phase_ < kCpuHz) return;
    sample_phase_ -= kCpuHz;

    const float raw = sample_sum_ / float(sample_cycles_);
    sample_sum_ = 0;
    sample_cycles_ = 0;

    // Analog output stage: a high-pass at 37 Hz centres the wave on 0, a low-pass at 14 kHz softens it.
    const float dt = float(1.0 / sample_rate_);
    constexpr float kTau = 6.2831853f;
    const float hp = 1.0f / (1.0f + kTau * 37.0f * dt);
    const float lp = kTau * 14000.0f * dt / (1.0f + kTau * 14000.0f * dt);
    highpass_out_ = hp * (highpass_out_ + raw - highpass_in_);
    highpass_in_ = raw;
    lowpass_ += lp * (highpass_out_ - lowpass_);
    samples_.push_back(lowpass_);
}
