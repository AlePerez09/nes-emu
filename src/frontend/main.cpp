// SDL2 frontend: window, input, frame pacing, sound, and presenting the PPU framebuffer.
// Keyboard: arrows = D-pad, X = A, Z = B, Enter = Start, Right Shift = Select,
//           Tab = toggle pattern-table debug view, M = mute,
//           F5 = save state, F9 = load state, F1 = debugger, Esc = quit.
// Controller (Xbox, PlayStation, Switch Pro, ...): D-pad or left stick = D-pad,
//           A = A, X = B, Menu/Start = Start, View/Back = Select. Plug in or unplug any time.

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "core/nes.h"
#include "debugger/debugger.h"

namespace {
uint8_t read_buttons(const Uint8* keys) {
    uint8_t b = 0;
    if (keys[SDL_SCANCODE_X])      b |= 1 << 0;  // A
    if (keys[SDL_SCANCODE_Z])      b |= 1 << 1;  // B
    if (keys[SDL_SCANCODE_RSHIFT]) b |= 1 << 2;  // Select
    if (keys[SDL_SCANCODE_RETURN]) b |= 1 << 3;  // Start
    if (keys[SDL_SCANCODE_UP])     b |= 1 << 4;
    if (keys[SDL_SCANCODE_DOWN])   b |= 1 << 5;
    if (keys[SDL_SCANCODE_LEFT])   b |= 1 << 6;
    if (keys[SDL_SCANCODE_RIGHT])  b |= 1 << 7;
    return b;
}

// SDL's GameController API maps every supported pad to an Xbox-style layout, so one table
// covers Xbox, PlayStation and Switch controllers alike.
uint8_t read_controller(SDL_GameController* pad) {
    auto down = [pad](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(pad, b) != 0; };
    constexpr Sint16 kDeadzone = 16000;  // about half-tilt on the stick
    const Sint16 lx = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
    const Sint16 ly = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);

    uint8_t b = 0;
    if (down(SDL_CONTROLLER_BUTTON_A))     b |= 1 << 0;  // NES A
    if (down(SDL_CONTROLLER_BUTTON_X))     b |= 1 << 1;  // NES B
    if (down(SDL_CONTROLLER_BUTTON_BACK))  b |= 1 << 2;  // Select (View button)
    if (down(SDL_CONTROLLER_BUTTON_START)) b |= 1 << 3;  // Start (Menu button)
    if (down(SDL_CONTROLLER_BUTTON_DPAD_UP)    || ly < -kDeadzone) b |= 1 << 4;
    if (down(SDL_CONTROLLER_BUTTON_DPAD_DOWN)  || ly >  kDeadzone) b |= 1 << 5;
    if (down(SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || lx < -kDeadzone) b |= 1 << 6;
    if (down(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || lx >  kDeadzone) b |= 1 << 7;
    return b;
}

// A real NES pad can't press opposite directions at once, and some games glitch if it happens
// (easy to do with keyboard + stick together), so cancel those pairs out.
uint8_t drop_opposite_directions(uint8_t b) {
    if ((b & 0x30) == 0x30) b &= uint8_t(~0x30);  // up + down
    if ((b & 0xC0) == 0xC0) b &= uint8_t(~0xC0);  // left + right
    return b;
}

// Feeds APU samples to the sound card.
//
// The emulator is paced by a timer and the sound card by its own clock, so left alone they would
// slowly drift apart until sound crackled or lagged. Asking the APU for slightly more or fewer
// samples (at most 0.5%, too little to hear) keeps the queue near a fixed length.
class AudioOutput {
public:
    explicit AudioOutput(Apu& apu) : apu_(apu) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { report(); return; }
        SDL_AudioSpec want{};
        want.freq = 48000;
        want.format = AUDIO_F32SYS;
        want.channels = 1;
        want.samples = 512;
        SDL_AudioSpec have{};
        device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
        if (!device_) { report(); return; }
        rate_ = have.freq;
        target_ = size_t(rate_ / 20);  // 50 ms of delay
        apu_.set_sample_rate(rate_);
        SDL_PauseAudioDevice(device_, 0);
    }
    ~AudioOutput() { if (device_) SDL_CloseAudioDevice(device_); }
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    void toggle_mute() { muted_ = !muted_; }

    void push_frame() {
        if (!device_) return;
        std::vector<float>& samples = apu_.samples();
        if (muted_) std::fill(samples.begin(), samples.end(), 0.0f);

        size_t queued = SDL_GetQueuedAudioSize(device_) / sizeof(float);
        if (queued < target_ / 4) {  // starting up, or ran dry while the window was being dragged
            const std::vector<float> silence(target_ - queued, 0.0f);
            SDL_QueueAudio(device_, silence.data(), Uint32(silence.size() * sizeof(float)));
            queued = target_;
        }
        if (queued < target_ * 4) SDL_QueueAudio(device_, samples.data(), Uint32(samples.size() * sizeof(float)));
        samples.clear();

        const double error = (double(target_) - double(queued)) / double(target_);
        apu_.set_sample_rate(rate_ * (1.0 + 0.005 * std::clamp(error, -1.0, 1.0)));
    }

private:
    static void report() { std::fprintf(stderr, "No sound: %s\n", SDL_GetError()); }  // keep running silently

    Apu& apu_;
    SDL_AudioDeviceID device_ = 0;
    double rate_ = 0;
    size_t target_ = 0;
    bool muted_ = false;
};

// Keeps a battery-backed game's save in a .sav file next to the ROM ("Game.nes" -> "Game.sav").
class SaveFile {
public:
    SaveFile(Cartridge& cart, const std::string& rom_path) : cart_(cart) {
        if (!cart_.has_battery()) return;
        path_ = std::filesystem::path(rom_path).replace_extension(".sav").string();
        switch (cart_.load_save(path_)) {
            case Cartridge::LoadResult::Loaded: std::printf("Loaded save: %s\n", path_.c_str()); break;
            case Cartridge::LoadResult::NoFile: break;
            case Cartridge::LoadResult::Invalid:
                // Not a save we understand. Leave it alone rather than overwrite it.
                std::fprintf(stderr, "Can't read %s, so saving is off. Move that file to start a new save.\n", path_.c_str());
                path_.clear();
                break;
        }
    }
    ~SaveFile() { store(); }
    SaveFile(const SaveFile&) = delete;
    SaveFile& operator=(const SaveFile&) = delete;

    // Also saves every 5 seconds while playing, in case the emulator doesn't get to exit cleanly.
    void tick() { if (++frames_ % 300 == 0) store(); }

private:
    void store() {
        if (path_.empty() || !cart_.save_changed()) return;
        if (!cart_.store_save(path_) && !warned_) {
            std::fprintf(stderr, "Couldn't write save file: %s\n", path_.c_str());
            warned_ = true;
        }
    }

    Cartridge& cart_;
    std::string path_;
    unsigned frames_ = 0;
    bool warned_ = false;
};

// Translates an SDL key into what the debugger expects, or 0 if it has no use for it.
int debugger_key(SDL_Keycode key) {
    switch (key) {
        case SDLK_PAGEUP: return Debugger::kPageUp;
        case SDLK_PAGEDOWN: return Debugger::kPageDown;
        case SDLK_BACKSPACE: return Debugger::kBackspace;
        case SDLK_RETURN: return Debugger::kEnter;
        case SDLK_ESCAPE: return Debugger::kEscape;
        default: return (key >= '0' && key <= 'z') ? int(key) : 0;
    }
}

// One save state per game, in a .state file next to the ROM. Returns a short message to show.
const char* write_state(Nes& nes, const std::string& path) {
    if (nes.cpu.halted()) return "can't save: the game has stopped";
    const std::vector<uint8_t> data = nes.save_state();
    const std::string temp = path + ".tmp";  // then rename, so a failed write can't ruin the old state
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        file.close();
        if (!file) return "couldn't write the state file";
    }
    std::error_code error;
    std::filesystem::rename(temp, path, error);
    return error ? "couldn't write the state file" : "state saved";
}

const char* read_state(Nes& nes, const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return "no saved state yet (F5 saves one)";
    const std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return nes.load_state(data) ? "state loaded" : "state is from another game or version";
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s game.nes\n", argv[0]);
        return 2;
    }

    SDL_SetMainReady();
    // Keep reading the controller even when the window isn't focused (e.g. after clicking Git Bash).
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    int exit_code = 0;
    try {
        Nes nes(argv[1]);
        AudioOutput audio(nes.apu);
        SaveFile save(nes.cart, argv[1]);

        constexpr int kScale = 3;
        SDL_Window* window = SDL_CreateWindow("nes-emu", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                              Ppu::kWidth * kScale, Ppu::kHeight * kScale, 0);
        // No vsync: the loop below paces itself to the NES rate, so a 144 Hz monitor doesn't
        // make games run 2.4x too fast.
        SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
        if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);  // no GPU (VMs, remote desktop)
        SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                                 Ppu::kWidth, Ppu::kHeight);
        if (!window || !renderer || !texture) {
            std::fprintf(stderr, "SDL setup failed: %s\n", SDL_GetError());
            SDL_Quit();
            return 1;
        }

        // On the heap: it is over half a megabyte, and Windows gives a program a 1 MB stack.
        const auto debugger_storage = std::make_unique<Debugger>(nes);
        Debugger& debugger = *debugger_storage;
        constexpr int kPanelScale = 2;  // the panel is exactly as tall as the game
        const SDL_Rect game_area{0, 0, Ppu::kWidth * kScale, Ppu::kHeight * kScale};
        const SDL_Rect panel_area{game_area.w, 0, Debugger::kWidth * kPanelScale, Debugger::kHeight * kPanelScale};
        SDL_Texture* panel = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                               Debugger::kWidth, Debugger::kHeight);

        bool running = true;
        bool debug_patterns = false;  // Tab shows the raw tile graphics instead of the screen
        bool reported_halt = false;
        std::vector<SDL_GameController*> pads;  // every connected controller drives player 1

        // Frame pacing: an NTSC NES draws 60.0988 frames per second
        // (1.789773 MHz CPU clock / 29780.5 CPU cycles per frame).
        constexpr double kNesFps = 60.0988;
        const double ticks_per_second = double(SDL_GetPerformanceFrequency());
        const double ticks_per_frame = ticks_per_second / kNesFps;
        double next_frame = double(SDL_GetPerformanceCounter());

        // FPS readout in the window title, updated once a second.
        uint64_t fps_window_start = SDL_GetPerformanceCounter();
        int fps_frames = 0;

        const std::string state_path = std::filesystem::path(argv[1]).replace_extension(".state").string();
        // Shows a message in the title bar in place of the FPS for about a second.
        auto show_message = [&](const char* message) {
            SDL_SetWindowTitle(window, (std::string("nes-emu - ") + message).c_str());
            fps_window_start = SDL_GetPerformanceCounter();
            fps_frames = 0;
        };

        while (running) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) running = false;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_F1 && !e.key.repeat) {
                    debugger.toggle_open();
                    SDL_SetWindowSize(window, game_area.w + (debugger.open() ? panel_area.w : 0), game_area.h);
                }
                if (e.type == SDL_MOUSEBUTTONDOWN && debugger.open() && e.button.x >= panel_area.x)
                    debugger.click((e.button.x - panel_area.x) / kPanelScale, e.button.y / kPanelScale);
                // An open panel gets first pick of the keyboard, so typing an address doesn't mute the game.
                if (e.type == SDL_KEYDOWN && debugger.key(debugger_key(e.key.keysym.sym))) continue;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) running = false;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_TAB) debug_patterns = !debug_patterns;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_m && !e.key.repeat) audio.toggle_mute();
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_F5 && !e.key.repeat) show_message(write_state(nes, state_path));
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_F9 && !e.key.repeat) show_message(read_state(nes, state_path));
                // SDL also sends DEVICEADDED for controllers already plugged in at startup.
                if (e.type == SDL_CONTROLLERDEVICEADDED) {
                    if (SDL_GameController* pad = SDL_GameControllerOpen(e.cdevice.which)) {
                        pads.push_back(pad);
                        std::printf("Controller connected: %s\n", SDL_GameControllerName(pad));
                    }
                }
                if (e.type == SDL_CONTROLLERDEVICEREMOVED) {
                    for (auto it = pads.begin(); it != pads.end(); ++it) {
                        if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(*it)) == e.cdevice.which) {
                            std::printf("Controller disconnected: %s\n", SDL_GameControllerName(*it));
                            SDL_GameControllerClose(*it);
                            pads.erase(it);
                            break;
                        }
                    }
                }
            }

            uint8_t buttons = read_buttons(SDL_GetKeyboardState(nullptr));
            for (SDL_GameController* pad : pads) buttons |= read_controller(pad);
            nes.bus.set_controller(0, drop_opposite_directions(buttons));
            debugger.run_frame();
            audio.push_frame();
            save.tick();

            if (nes.cpu.halted() && !reported_halt) {
                std::printf("CPU halted at $%04X: %s\n", nes.cpu.pc, nes.cpu.halt_reason().c_str());
                reported_halt = true;
            }

            if (debug_patterns) nes.ppu.render_pattern_tables_debug();
            SDL_UpdateTexture(texture, nullptr, nes.ppu.framebuffer().data(), Ppu::kWidth * sizeof(uint32_t));
            SDL_RenderClear(renderer);
            SDL_RenderCopy(renderer, texture, nullptr, &game_area);
            if (debugger.open()) {
                debugger.draw();
                SDL_UpdateTexture(panel, nullptr, debugger.pixels().data(), Debugger::kWidth * sizeof(uint32_t));
                SDL_RenderCopy(renderer, panel, nullptr, &panel_area);
            }
            SDL_RenderPresent(renderer);

            // Wait until it's time for the next frame: sleep most of the gap, then spin for precision.
            next_frame += ticks_per_frame;
            double now = double(SDL_GetPerformanceCounter());
            if (now < next_frame) {
                const double ms_left = (next_frame - now) * 1000.0 / ticks_per_second;
                if (ms_left > 2.0) SDL_Delay(Uint32(ms_left - 1.0));
                while (double(SDL_GetPerformanceCounter()) < next_frame) {}
            } else if (now - next_frame > ticks_per_second / 4) {
                next_frame = now;  // fell far behind (window dragged, debugger): resync instead of racing
            }

            ++fps_frames;
            const uint64_t t = SDL_GetPerformanceCounter();
            if (double(t - fps_window_start) >= ticks_per_second) {
                char title[64];
                std::snprintf(title, sizeof title, "nes-emu - %.1f fps",
                              fps_frames * ticks_per_second / double(t - fps_window_start));
                SDL_SetWindowTitle(window, title);
                fps_window_start = t;
                fps_frames = 0;
            }
        }

        for (SDL_GameController* pad : pads) SDL_GameControllerClose(pad);
        SDL_DestroyTexture(panel);
        SDL_DestroyTexture(texture);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "error: %s\n", ex.what());
        exit_code = 1;
    }

    SDL_Quit();
    return exit_code;
}
