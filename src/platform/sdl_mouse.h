// SDL mouse events -> game InputEvents.
#pragma once
#include "../app/app.h"
#include <SDL.h>

namespace se {

// With SDL_RenderSetLogicalSize active, SDL has already mapped motion/button coordinates
// (HiDPI scale and letterbox included) into framebuffer pixels before the event is polled.
// Only the framebuffer -> field scale S is left; do NOT call SDL_RenderWindowToLogical here.
// wheel.mouseX/mouseY are deliberately unused: not every SDL version converts them.
inline bool translateMouse(const SDL_Event& ev, int S, InputEvent& ie) {
    switch (ev.type) {
    case SDL_MOUSEMOTION:
        ie.type = InputEvent::MouseMove; ie.x = float(ev.motion.x) / S; ie.y = float(ev.motion.y) / S; return true;
    case SDL_MOUSEBUTTONDOWN:
        ie.type = InputEvent::MouseDown; ie.x = float(ev.button.x) / S; ie.y = float(ev.button.y) / S;
        ie.button = ev.button.button == SDL_BUTTON_LEFT ? 1 : ev.button.button == SDL_BUTTON_RIGHT ? 3 : 2; return true;
    case SDL_MOUSEWHEEL:
        if (ev.wheel.y == 0) return false;   // horizontal / sub-step scroll must not count as "down"
        ie.type = InputEvent::Wheel; ie.wheel = ev.wheel.y; return true;
    default:
        return false;
    }
}

} // namespace se
