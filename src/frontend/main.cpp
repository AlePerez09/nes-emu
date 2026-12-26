// SDL2 frontend: window, input, frame pacing, and presenting the PPU framebuffer.
// Keyboard: arrows = D-pad, X = A, Z = B, Enter = Start, Right Shift = Select,
//           Tab = toggle pattern-table debug view, Esc = quit.
// Controller (Xbox, PlayStation, Switch Pro, ...): D-pad or left stick = D-pad,
//           A = A, X = B, Menu/Start = Start, View/Back = Select. Plug in or unplug any time.

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <cstdio>
#include <exception>
#include <vector>

#include "core/nes.h"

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

        while (running) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) running = false;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) running = false;
                if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_TAB) debug_patterns = !debug_patterns;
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
            nes.run_frame();

            if (nes.cpu.halted() && !reported_halt) {
                std::printf("CPU halted at $%04X: %s\n", nes.cpu.pc, nes.cpu.halt_reason().c_str());
                reported_halt = true;
            }

            if (debug_patterns) nes.ppu.render_pattern_tables_debug();
            SDL_UpdateTexture(texture, nullptr, nes.ppu.framebuffer().data(), Ppu::kWidth * sizeof(uint32_t));
            SDL_RenderClear(renderer);
            SDL_RenderCopy(renderer, texture, nullptr, nullptr);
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
