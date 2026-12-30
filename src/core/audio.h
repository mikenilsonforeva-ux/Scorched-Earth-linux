#pragma once
#include "game.h"
#include <vector>

namespace se {

// Procedural sound: the original game used PC-speaker/SB synthesis embedded in the EXE (no sample files),
// so effects and music are synthesised here. Independent of SDL: the platform layer just pulls samples.
class AudioMixer {
public:
    static constexpr int RATE = 44100;
    void trigger(Snd id, float pan, float vol);
    void setVolumes(int music, int sfx) { musicVol = music / 100.0f; sfxVol = sfx / 100.0f; }
    void setMusic(bool on) { musicOn = on; }
    // Interleaved stereo int16.
    void mix(int16_t* out, int frames);
    // Diagnostics / tests.
    size_t activeVoices() const { return voices.size(); }
    float masterGain() const { return master; }
private:
    struct Voice { Snd id; float t, dur, vol, pan; float lp = 0; uint32_t seed; };
    std::vector<Voice> voices;
    float musicT = 0, musicVol = 0.6f, sfxVol = 0.8f;
    bool musicOn = true;
    float lpMusic = 0;
    uint32_t rng = 12345;
    // Startup fade-in prevents an initial device/driver startup transient from being perceived as a
    // "very loud first sound". It ramps only the very beginning of output (first ~120ms after the
    // audio callback starts) and never lowers steady-state volume. Also used with soft clipping to
    // avoid harsh clipped peaks.
    float master = 0.0f;
    static constexpr float kMasterTarget = 1.0f;
    static constexpr float kMasterRamp = 1.0f / (RATE * 0.12f); // ~120ms fade-in
    float noise() { rng = rng * 1664525u + 1013904223u; return (rng >> 8) / 8388608.0f - 1.0f; }
    float voiceSample(Voice& v);
    float musicSample();
};

} // namespace se
