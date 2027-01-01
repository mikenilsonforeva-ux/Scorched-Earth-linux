// Keyboard aiming for one axis (angle or power): the first step is applied by the key press
// itself; holding the key adds steps at a fixed rate after a short delay. Time based.
#pragma once
#include <algorithm>

namespace se {

struct AimRepeat {
    static constexpr float kDelay = 0.3f;                       // seconds before auto-repeat
    static constexpr float kPowerRate = 50.0f, kPowerFine = 10.0f;   // units per second
    static constexpr float kAngleRate = 15.0f, kAngleFine = 4.0f;    // degrees per second

    int dir = 0;
    float held = 0, acc = 0;

    // Returns the whole steps to apply for this frame. dir: -1, 0 or +1.
    int advance(int d, float rate, float dt) {
        if (d != dir) { dir = d; held = 0; acc = 0; }          // release or reversal drops leftovers
        if (!d) return 0;
        const float before = held;
        held += dt;
        acc += rate * (std::max(0.0f, held - kDelay) - std::max(0.0f, before - kDelay));
        const int n = int(acc + 1e-4f);
        acc -= n;
        return d * n;
    }
};

} // namespace se
