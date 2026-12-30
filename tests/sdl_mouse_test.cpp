// Events are pushed in window coordinates, so SDL's logical-size event watch converts them
// exactly as it does for real input; translateMouse must not scale them a second time.
#define SDL_MAIN_HANDLED
#include "platform/sdl_mouse.h"
#include <cmath>
#include <cstdio>

int main() {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    const int sizes[][2] = {{2880, 1800}, {1280, 720}, {1920, 1080}, {1024, 768}, {2560, 1080}};
    int fails = 0;
    for (auto& sz : sizes) for (int S = 2; S <= 3; S++) {
        SDL_Window* w = SDL_CreateWindow("t", 0, 0, sz[0], sz[1], 0);
        SDL_Renderer* r = w ? SDL_CreateRenderer(w, -1, SDL_RENDERER_SOFTWARE) : nullptr;
        if (!r) { std::fprintf(stderr, "setup: %s\n", SDL_GetError()); return 1; }
        SDL_RenderSetLogicalSize(r, 640 * S, 360 * S);
        SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
        float scale = std::fmin(sz[0] / 640.0f, sz[1] / 360.0f);
        int wx = int(std::lround((sz[0] - 640 * scale) / 2 + 320 * scale));
        int wy = int(std::lround((sz[1] - 360 * scale) / 2 + 214 * scale));   // field (320, 214)
        for (Uint32 type : {Uint32(SDL_MOUSEMOTION), Uint32(SDL_MOUSEBUTTONDOWN)}) {
            SDL_Event ev{}; ev.type = type;
            if (type == SDL_MOUSEMOTION) { ev.motion.windowID = SDL_GetWindowID(w); ev.motion.x = wx; ev.motion.y = wy; }
            else { ev.button.windowID = SDL_GetWindowID(w); ev.button.x = wx; ev.button.y = wy; ev.button.button = SDL_BUTTON_LEFT; }
            SDL_PushEvent(&ev);
            se::InputEvent ie; bool got = false;
            while (SDL_PollEvent(&ev)) if (ev.type == type) got = se::translateMouse(ev, S, ie);
            if (!got || std::fabs(ie.x - 320) > 1.5f || std::fabs(ie.y - 214) > 1.5f) {
                std::printf("FAIL %dx%d S=%d type=%x -> %.1f,%.1f\n", sz[0], sz[1], S, unsigned(type), ie.x, ie.y); fails++;
            }
        }
        SDL_DestroyRenderer(r); SDL_DestroyWindow(w);
    }
    SDL_Event wh{}; wh.type = SDL_MOUSEWHEEL; se::InputEvent ie;
    if (se::translateMouse(wh, 2, ie)) { std::printf("FAIL zero wheel step accepted\n"); fails++; }
    SDL_Quit();
    std::printf("sdl_mouse_test: %d failure(s)\n", fails);
    return fails != 0;
}
