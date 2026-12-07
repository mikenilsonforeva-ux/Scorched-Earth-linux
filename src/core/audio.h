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
private:
    struct Voice { Snd id; float t, dur, vol, pan; float lp = 0; uint32_t seed; };
    std::vector<Voice> voices;
    float musicT = 0, musicVol = 0.6f, sfxVol = 0.8f;
    bool musicOn = true;
    float lpMusic = 0;
    uint32_t rng = 12345;
    float noise() { rng = rng * 1664525u + 1013904223u; return (rng >> 8) / 8388608.0f - 1.0f; }
    float voiceSample(Voice& v);
    float musicSample();
};

} // namespace se
