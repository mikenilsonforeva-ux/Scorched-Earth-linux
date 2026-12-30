#include "audio.h"

namespace se {

static float dur(Snd id) {
    switch (id) {
    case Snd::Fire: return 0.28f; case Snd::Explode: return 0.6f; case Snd::ExplodeBig: return 1.3f;
    case Snd::Hit: return 0.15f; case Snd::Dirt: return 0.35f; case Snd::Roll: return 0.4f; case Snd::Napalm: return 0.8f;
    case Snd::Laser: return 0.5f; case Snd::Plasma: return 0.7f; case Snd::Death: return 1.6f; case Snd::Click: return 0.04f;
    case Snd::Shield: return 0.2f; case Snd::Chute: return 0.4f; case Snd::Buy: return 0.2f; case Snd::Error: return 0.18f;
    case Snd::Lightning: return 0.7f; case Snd::Funky: return 0.6f; case Snd::Tunnel: return 0.12f;
    }
    return 0.2f;
}

void AudioMixer::trigger(Snd id, float pan, float vol) {
    if (voices.size() > 40) return;
    voices.push_back({id, 0, dur(id), vol, pan, 0, rng + uint32_t(voices.size()) * 7919u});
}

float AudioMixer::voiceSample(Voice& v) {
    const float t = v.t, d = v.dur, k = t / d, env = std::max(0.0f, 1.0f - k);
    const float TAU = 6.2831853f;
    auto sine = [&](float f) { return std::sin(TAU * f * t); };
    auto sq = [&](float f) { return std::fmod(f * t, 1.0f) < 0.5f ? 1.0f : -1.0f; };
    float n = noise();
    auto lp = [&](float x, float a) { v.lp += (x - v.lp) * a; return v.lp; };
    switch (v.id) {
    case Snd::Fire: return (lp(n, 0.35f) * 0.6f + sine(420 * (1 - k) + 90) * 0.6f) * env * env;
    case Snd::Explode: return lp(n, 0.12f) * 1.6f * env * env + sine(70 * (1 - 0.5f * k)) * 0.5f * env;
    case Snd::ExplodeBig: case Snd::Death: return lp(n, 0.07f) * 2.0f * env * env + sine(48 * (1 - 0.4f * k)) * 0.8f * env;
    case Snd::Hit: return sine(160 - 80 * k) * env + lp(n, 0.3f) * 0.3f * env;
    case Snd::Dirt: return lp(n, 0.2f) * 1.2f * env * env;
    case Snd::Roll: return lp(n, 0.05f) * 1.5f * (0.5f + 0.5f * sine(18));
    case Snd::Napalm: return lp(n, 0.25f) * env * (0.5f + 0.5f * std::sin(TAU * 31 * t)) * (n > 0.6f ? 1.5f : 0.6f);
    case Snd::Laser: return (sq(1600 - 1300 * k) * 0.3f + sine(800 - 500 * k) * 0.4f) * env;
    case Snd::Plasma: return (sine(180 + 700 * k + 40 * std::sin(TAU * 30 * t)) * 0.6f + lp(n, 0.3f) * 0.3f) * env;
    case Snd::Click: return sq(1400) * 0.35f * env;
    case Snd::Shield: return sine(700 + 500 * k) * 0.5f * env;
    case Snd::Chute: return lp(n, 0.1f) * 0.8f * std::sin(3.14159f * k);
    case Snd::Buy: return sq(t < 0.08f ? 880.0f : 1320.0f) * 0.3f * env;
    case Snd::Error: return sq(110) * 0.4f * env;
    case Snd::Lightning: return (n * (k < 0.05f ? 1.0f : 0.3f)) * env * env * 1.2f;
    case Snd::Funky: return sine(300 + 250 * std::sin(TAU * 14 * t)) * 0.6f * env + lp(n, 0.2f) * 0.4f * env;
    case Snd::Tunnel: return lp(n, 0.1f) * 0.9f * env;
    }
    return 0;
}

// Simple procedural background loop: slow minor-pentatonic arpeggio over a bass line.
float AudioMixer::musicSample() {
    static const float scale[] = {0, 3, 5, 7, 10, 12, 15, 17};
    const float bpm = 96, beat = 60.0f / bpm, TAU = 6.2831853f;
    float t = musicT;
    int step = int(t / (beat * 0.5f));
    float st = std::fmod(t, beat * 0.5f) / (beat * 0.5f);
    int bar = (step / 16) % 4;
    static const int root[] = {0, -4, -2, -5};   // semitone offset of the bass per bar
    float rootF = 110.0f * std::pow(2.0f, root[bar] / 12.0f);
    int pat[] = {0, 2, 4, 2, 3, 5, 4, 2, 0, 2, 4, 6, 5, 4, 3, 1};
    float note = rootF * 2 * std::pow(2.0f, scale[pat[step % 16]] / 12.0f);
    float env = std::exp(-st * 4.0f);
    float lead = std::sin(TAU * note * t) * 0.18f * env + (std::fmod(note * t, 1.0f) < 0.5f ? 0.05f : -0.05f) * env;
    float bass = std::sin(TAU * rootF * 0.5f * t) * 0.22f * (step % 4 == 0 ? 1.0f : 0.5f) * (0.6f + 0.4f * std::exp(-std::fmod(t, beat) * 3));
    return lead + bass;
}

static inline float softClip(float x) {
    // Gentle saturation keeps loud mixes from hard-clipping (which can make the first/peak
    // sound harsher and subjectively louder) while leaving normal levels effectively linear.
    float a = std::fabs(x);
    if (a <= 0.8f) return x;
    float s = x >= 0 ? 1.0f : -1.0f;
    float t = (a - 0.8f) / (1.2f); // 0..~
    return s * (0.8f + 0.2f * std::tanh(t * 2.0f));
}

void AudioMixer::mix(int16_t* out, int frames) {
    for (int i = 0; i < frames; i++) {
        float l = 0, r = 0;
        for (Voice& v : voices) {
            float s = voiceSample(v) * v.vol * sfxVol * 0.5f;
            v.t += 1.0f / RATE;
            l += s * (1 - std::max(0.0f, v.pan)); r += s * (1 + std::min(0.0f, v.pan));
        }
        if (musicOn && musicVol > 0) { float m = musicSample() * musicVol * 0.5f; musicT += 1.0f / RATE; l += m; r += m; }
        // One-time startup fade-in: prevents an audible device/stream startup transient from
        // making the very first playback moment (or first effect after launch) sound too loud.
        // It ramps to full level quickly and never reduces steady-state volume afterwards.
        if (master < kMasterTarget) {
            master = std::min(kMasterTarget, master + kMasterRamp);
        }
        l = softClip(l * master);
        r = softClip(r * master);
        out[2 * i] = int16_t(std::clamp(l, -1.0f, 1.0f) * 30000);
        out[2 * i + 1] = int16_t(std::clamp(r, -1.0f, 1.0f) * 30000);
    }
    voices.erase(std::remove_if(voices.begin(), voices.end(), [](const Voice& v) { return v.t >= v.dur; }), voices.end());
}

} // namespace se
