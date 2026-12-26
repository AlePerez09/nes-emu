#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "core/state.h"

// Audio Processing Unit (part of the 2A03 CPU chip).
// Reference: https://www.nesdev.org/wiki/APU
//
// Five channels: two pulse waves (melody), a triangle (bass), noise (drums), and DMC (short
// recorded samples). A "frame counter" ticks about 240 times a second and drives everything that
// changes slowly: volume envelopes, pitch sweeps, and the length counters that end a note.
class Apu {
public:
    static constexpr double kCpuHz = 1789772.7272;  // NTSC CPU clock; the APU runs on it

    void reset();
    void clock();  // advance one CPU cycle

    // CPU-facing registers $4000-$4013, $4015, $4017
    void write(uint16_t addr, uint8_t value);
    uint8_t read_status();  // $4015

    bool irq_pending() const { return frame_irq_ || dmc_.irq; }

    // DMC plays samples straight from cartridge memory and pauses the CPU for each byte.
    void set_memory_reader(std::function<uint8_t(uint16_t)> reader) { read_memory_ = std::move(reader); }
    uint32_t take_stall() { uint32_t s = stall_; stall_ = 0; return s; }

    // Sound chip only: the audio output side belongs to the host, not the machine.
    void serialize(StateArchive& ar) {
        ar(pulse_, triangle_, noise_, dmc_);
        ar(five_step_, irq_inhibit_, frame_irq_, frame_cycle_, frame_reset_delay_, odd_cycle_, stall_);
    }

    // Audio output. Nothing is generated until a sample rate is set, so tests don't pay for it.
    void set_sample_rate(double hz) { sample_rate_ = hz; }
    std::vector<float>& samples() { return samples_; }  // mono, roughly -1..1; the caller clears it

private:
    // Volume that either stays fixed or fades from 15 to 0, optionally looping.
    struct Envelope {
        bool start = false, loop = false, constant = false;
        uint8_t period = 0, divider = 0, decay = 0;
        void write(uint8_t v) { loop = v & 0x20; constant = v & 0x10; period = v & 0x0F; }
        void clock();
        uint8_t volume() const { return constant ? period : decay; }
    };

    // Silences a channel after a set time, so games don't have to stop every note themselves.
    struct LengthCounter {
        bool enabled = false, halt = false;
        uint8_t count = 0;
        void load(uint8_t index);
        void clock() { if (count && !halt) --count; }
    };

    struct Pulse {
        Envelope env;
        LengthCounter length;
        uint16_t period = 0, timer = 0;
        uint8_t duty = 0, step = 0;
        bool sweep_on = false, sweep_negate = false, sweep_reload = false;
        uint8_t sweep_period = 0, sweep_shift = 0, sweep_divider = 0;
        bool ones_complement = false;  // pulse 1 and 2 subtract slightly differently in hardware
        int sweep_target() const;
        bool muted() const { return period < 8 || sweep_target() > 0x7FF; }
        void clock_timer();
        void clock_sweep();
        uint8_t output() const;
    } pulse_[2];

    struct Triangle {
        LengthCounter length;
        uint16_t period = 0, timer = 0;
        uint8_t step = 0, linear = 0, linear_period = 0;
        bool linear_reload = false;
        void clock_timer();
        void clock_linear();
        uint8_t output() const;
    } triangle_;

    struct Noise {
        Envelope env;
        LengthCounter length;
        uint16_t period = 4, timer = 0, shift = 1;
        bool short_mode = false;
        void clock_timer();
        uint8_t output() const { return (length.count && !(shift & 1)) ? env.volume() : 0; }
    } noise_;

    struct Dmc {
        bool irq_enabled = false, irq = false, loop = false;
        uint16_t period = 428, timer = 0;
        uint16_t start_addr = 0xC000, start_length = 1;
        uint16_t addr = 0xC000, remaining = 0;
        uint8_t buffer = 0, shift = 0, bits = 8, level = 0;
        bool buffer_full = false, silent = true;
    } dmc_;

    void clock_frame_counter();
    void quarter_frame();  // envelopes and the triangle's linear counter
    void half_frame();     // length counters and sweeps
    void clock_dmc();
    void refill_dmc();
    float mix() const;
    void output_sample(float value);

    bool five_step_ = false;
    bool irq_inhibit_ = false;
    bool frame_irq_ = false;
    int frame_cycle_ = 0;
    int frame_reset_delay_ = 0;
    bool odd_cycle_ = false;

    std::function<uint8_t(uint16_t)> read_memory_;
    uint32_t stall_ = 0;

    double sample_rate_ = 0;
    double sample_phase_ = 0;
    float sample_sum_ = 0;
    int sample_cycles_ = 0;
    float highpass_in_ = 0, highpass_out_ = 0, lowpass_ = 0;
    std::vector<float> samples_;
};
