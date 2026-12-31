// SDL2 front-end: window, input, audio device and presentation of the software framebuffer.
// All game logic lives in src/core, rendering in src/render, screens in src/app.
#include "../app/app.h"
#include "sdl_mouse.h"
#include <SDL.h>
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>

using namespace se;

static Key mapKey(SDL_Scancode sc) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return Key(int(Key::A) + (sc - SDL_SCANCODE_A));
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return Key(int(Key::N1) + (sc - SDL_SCANCODE_1));
    switch (sc) {
    case SDL_SCANCODE_0: return Key::N0;
    case SDL_SCANCODE_UP: return Key::Up; case SDL_SCANCODE_DOWN: return Key::Down;
    case SDL_SCANCODE_LEFT: return Key::Left; case SDL_SCANCODE_RIGHT: return Key::Right;
    case SDL_SCANCODE_PAGEUP: return Key::PageUp; case SDL_SCANCODE_PAGEDOWN: return Key::PageDown;
    case SDL_SCANCODE_HOME: return Key::Home; case SDL_SCANCODE_END: return Key::End;
    case SDL_SCANCODE_SPACE: return Key::Space; case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return Key::Enter;
    case SDL_SCANCODE_ESCAPE: return Key::Escape; case SDL_SCANCODE_TAB: return Key::Tab;
    case SDL_SCANCODE_BACKSPACE: return Key::Backspace;
    case SDL_SCANCODE_LSHIFT: return Key::LShift; case SDL_SCANCODE_RSHIFT: return Key::RShift;
    case SDL_SCANCODE_LALT: return Key::LAlt; case SDL_SCANCODE_RALT: return Key::RAlt;
    case SDL_SCANCODE_LCTRL: return Key::LCtrl; case SDL_SCANCODE_RCTRL: return Key::RCtrl;
    case SDL_SCANCODE_F1: return Key::F1; case SDL_SCANCODE_F2: return Key::F2; case SDL_SCANCODE_F3: return Key::F3;
    case SDL_SCANCODE_F4: return Key::F4; case SDL_SCANCODE_F5: return Key::F5; case SDL_SCANCODE_F10: return Key::F10;
    case SDL_SCANCODE_F11: return Key::F11;
    case SDL_SCANCODE_MINUS: case SDL_SCANCODE_KP_MINUS: return Key::Minus;
    case SDL_SCANCODE_EQUALS: return Key::Equals;
    default: return Key::None;
    }
}

static bool isDir(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }

static std::string findAssets() {
    if (const char* e = std::getenv("SCORCHED_ASSETS")) return e;
    std::vector<std::string> c;
    if (char* base = SDL_GetBasePath()) {
        std::string b = base; SDL_free(base);
        c.push_back(b + "assets"); c.push_back(b + "../assets"); c.push_back(b + "../share/scorched-linux/assets");
    }
    c.push_back("assets"); c.push_back("/usr/share/scorched-linux/assets"); c.push_back("/usr/local/share/scorched-linux/assets");
    for (auto& s : c) if (isDir(s + "/mountains")) return s;
    return "assets";
}

static void audioCb(void* user, Uint8* stream, int len) {
    static_cast<App*>(user)->audio.mix(reinterpret_cast<int16_t*>(stream), len / 4);
}

int main(int, char**) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    App app(findAssets(), defaultConfigPath(), uint64_t(SDL_GetTicks()) * 2654435761ull + 12345);
    std::fprintf(stderr, "assets: %s  config: %s\n", app.game.assetDir.c_str(), app.cfgPath.c_str());

    auto presetSize = [&](ScreenRes r) -> std::pair<int,int> {
        return (r == ScreenRes::FHD1080) ? std::pair<int,int>(1920, 1080) : std::pair<int,int>(1280, 720);
    };
    auto [winW, winH] = presetSize(app.cfg.s.resolution);
    // Safe fallback: if requested window size is larger than display bounds, keep 1280x720.
    SDL_DisplayMode dm{};
    if (SDL_GetCurrentDisplayMode(0, &dm) == 0 && (winW > dm.w || winH > dm.h)) {
        app.cfg.s.resolution = ScreenRes::HD720;
        winW = 1280; winH = 720;
    }
    app.syncPresentation();

    Uint32 wflags = SDL_WINDOW_RESIZABLE | (app.cfg.s.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    SDL_Window* win = SDL_CreateWindow("Scorched Earth - Native Linux Edition", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, winW, winH, wflags);
    if (!win) {
        // Fallback to HD window if creation fails for requested size.
        app.cfg.s.resolution = ScreenRes::HD720; winW = 1280; winH = 720;
        app.syncPresentation();
        win = SDL_CreateWindow("Scorched Earth - Native Linux Edition", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, winW, winH, wflags);
    }
    if (!win) { std::fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
    SDL_Renderer* rend = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!rend) rend = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);   // works without any GPU
    if (!rend) { std::fprintf(stderr, "renderer: %s\n", SDL_GetError()); return 1; }

    SDL_Texture* tex = nullptr;
    auto rebuildVideo = [&]() {
        auto [nw, nh] = presetSize(app.cfg.s.resolution);
        SDL_DisplayMode dm2{};
        if (SDL_GetCurrentDisplayMode(0, &dm2) == 0 && (nw > dm2.w || nh > dm2.h)) {
            app.cfg.s.resolution = ScreenRes::HD720;
            nw = 1280; nh = 720;
            app.syncPresentation();
        }
        if (tex) SDL_DestroyTexture(tex);
        // Preserve world aspect/coords via logical size; SDL letterboxes on resize.
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, (app.ren.mode == GfxMode::Classic && app.ren.fontQuality == FontQuality::Standard) ? "nearest" : "linear");
        tex = SDL_CreateTexture(rend, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, app.ren.W, app.ren.H);
        if (!tex) {
            // Safe fallback: HD framebuffer/texture.
            app.cfg.s.resolution = ScreenRes::HD720;
            app.syncPresentation();
            tex = SDL_CreateTexture(rend, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, app.ren.W, app.ren.H);
            nw = 1280; nh = 720;
        }
        SDL_RenderSetLogicalSize(rend, app.ren.W, app.ren.H);     // keeps 16:9 and letterboxes any window size
        SDL_RenderSetIntegerScale(rend, SDL_FALSE);
        if (!app.cfg.s.fullscreen) SDL_SetWindowSize(win, nw, nh);
        SDL_SetWindowFullscreen(win, app.cfg.s.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    };
    rebuildVideo();

    // Text layer: one texture pixel per screen pixel of the letterboxed picture, never filtered.
    SDL_Texture* textTex = nullptr;
    int textTexW = 0, textTexH = 0;
    auto syncTextLayer = [&]() {
        int ow = 0, oh = 0;
        if (SDL_GetRendererOutputSize(rend, &ow, &oh) != 0 || ow <= 0 || oh <= 0 || !app.ren.typeface()) return;
        const float k = std::min(float(ow) / app.ren.W, float(oh) / app.ren.H);
        const int w = int(std::lround(app.ren.W * k)), h = int(std::lround(app.ren.H * k));
        if (textTex && w == textTexW && h == textTexH) return;
        if (textTex) SDL_DestroyTexture(textTex);
        textTex = SDL_CreateTexture(rend, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!textTex) { app.ren.setTextLayer(0, 0); return; }   // text then goes into the framebuffer
        SDL_SetTextureBlendMode(textTex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(textTex, SDL_ScaleModeNearest);
        textTexW = w; textTexH = h;
        app.ren.setTextLayer(w, h);
        SDL_UpdateTexture(textTex, nullptr, app.ren.textLayer().data(), w * int(sizeof(uint32_t)));
    };

    // Stable stream identity lets PulseAudio/PipeWire restore the same per-application
    // volume on every launch. Without it SDL opens an unnamed "Audio Stream" whose volume
    // may initially be 100% and drop a moment later, making the first effect sound very loud.
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_APP_NAME, "Scorched Earth");
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_STREAM_NAME, "Scorched Earth Game Audio");
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_STREAM_ROLE, "game");
    SDL_AudioSpec want{}, have{};
    want.freq = AudioMixer::RATE; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024;
    want.callback = audioCb; want.userdata = &app;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (dev) SDL_PauseAudioDevice(dev, 0); else std::fprintf(stderr, "audio unavailable: %s (continuing without sound)\n", SDL_GetError());
    SDL_StartTextInput();

    int autoQuit = std::getenv("SCORCHED_AUTOQUIT_FRAMES") ? std::atoi(std::getenv("SCORCHED_AUTOQUIT_FRAMES")) : -1;
    Uint32 last = SDL_GetTicks();
    int frames = 0;
    while (!app.wantQuit) {
        SDL_Event ev;
        if (dev) SDL_LockAudioDevice(dev);
        while (SDL_PollEvent(&ev)) {
            InputEvent ie;
            switch (ev.type) {
            case SDL_QUIT: app.wantQuit = true; break;
            case SDL_WINDOWEVENT:
                if (ev.window.event == SDL_WINDOWEVENT_LEAVE) { ie.type = InputEvent::MouseLeave; app.event(ie); }
                break;
            case SDL_KEYDOWN: case SDL_KEYUP:
                if (ev.type == SDL_KEYDOWN && ev.key.repeat && mapKey(ev.key.keysym.scancode) != Key::Up && mapKey(ev.key.keysym.scancode) != Key::Down &&
                    mapKey(ev.key.keysym.scancode) != Key::Backspace) break;   // menus use key repeat for navigation only
                ie.type = ev.type == SDL_KEYDOWN ? InputEvent::KeyDown : InputEvent::KeyUp;
                ie.key = mapKey(ev.key.keysym.scancode);
                app.event(ie);
                break;
            case SDL_TEXTINPUT:
                ie.type = InputEvent::Text; ie.ch = ev.text.text[0]; app.event(ie); break;
            case SDL_MOUSEMOTION: case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEWHEEL:
                if (translateMouse(ev, app.ren.S, ie)) app.event(ie);
                break;
            }
        }
        Uint32 now = SDL_GetTicks();
        float dt = std::min(0.05f, (now - last) / 1000.0f);
        last = now;
        app.update(dt);
        if (dev) SDL_UnlockAudioDevice(dev);
        if (app.videoChanged) { app.videoChanged = false; rebuildVideo(); }
        syncTextLayer();
        app.draw();
        SDL_UpdateTexture(tex, nullptr, app.ren.pixels(), app.ren.W * int(sizeof(uint32_t)));
        SDL_RenderClear(rend);
        SDL_RenderCopy(rend, tex, nullptr, nullptr);
        if (textTex) {
            for (const Renderer::IRect& r : app.ren.textDirty()) {
                const SDL_Rect area{r.x, r.y, r.w, r.h};
                SDL_UpdateTexture(textTex, &area, app.ren.textLayer().data() + size_t(r.y) * app.ren.layerW() + r.x, app.ren.layerW() * int(sizeof(uint32_t)));
            }
            SDL_RenderCopy(rend, textTex, nullptr, nullptr);
        }
        SDL_RenderPresent(rend);
        if (autoQuit >= 0 && ++frames >= autoQuit) break;
    }
    app.cfg.save(app.cfgPath);
    if (dev) SDL_CloseAudioDevice(dev);
    if (textTex) SDL_DestroyTexture(textTex);
    if (tex) SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(rend);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
