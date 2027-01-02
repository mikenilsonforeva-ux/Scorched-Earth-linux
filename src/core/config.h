#pragma once
#include "common.h"
#include <map>
#include <string>

namespace se {

enum class Walls { None, Concrete, Padded, Rubber, Spring, Wrap, Random, Erratic };
enum class Sky { Plain, Stormy, Stars, Shaded, Sunset, Cavern, Black, Random };
enum class Scoring { Basic, Standard, Greedy };
enum class PlayOrder { Random, LosersFirst, WinnersFirst, RoundRobin };
enum class TurnMode { Sequential, Synchronous, Simultaneous }; // project mode (not confirmed original semantics)
enum class Teams { None, Standard, Corporate, Vicious };
enum class BombIcon { Invisible, Small, Big };
enum class GfxMode { Classic, Enhanced };
enum class ScreenRes { HD720, FHD1080 };
enum class FontQuality { Standard, Smooth };
enum class DetailQuality { Standard, High };
enum class FxQuality { Low, Standard, High };

// Mirrors SCORCH.CFG options (SCORCH.DOC "Customizing Scorch").
// Text size per UI group, relative to the original size (Large).
enum class FontSize { Large = 0, Medium = 1, Small = 2 };
inline constexpr float fontFactor(FontSize f) { return f == FontSize::Medium ? 0.75f : f == FontSize::Small ? 0.5f : 1.0f; }

// Tank size relative to the original sprite and hitbox (Small).
enum class TankSize { Small = 0, Medium = 1, Large = 2 };
inline constexpr float tankSizeFactor(TankSize s) { return s == TankSize::Medium ? 1.5f : s == TankSize::Large ? 2.0f : 1.0f; }

struct Settings {
    int numPlayers = 4;          // 2..10
    int rounds = 10;
    int initialCash = 0;
    float interest = 0.05f;      // 0..0.30
    bool computersBuy = true;
    bool freeMarket = false;
    Scoring scoring = Scoring::Standard;
    float gravity = 0.2f;        // .05..10
    int projectileSpeed = 100;   // 50..300 %: playback rate of shots, trajectories unchanged
    TankSize tankSize = TankSize::Small;
    int airViscosity = 0;        // 0..20
    int suspendDirt = 0;         // 0..100 %
    bool tanksFall = true;
    int bordersExtend = 75;
    Walls walls = Walls::Wrap;
    Sky sky = Sky::Random;
    int maxWind = 200;           // 0..500
    bool changingWind = false;
    bool hostileEnv = true;
    int bumpiness = 20, slope = 20;
    bool flattenPeaks = false, randomLand = true;
    int percentMountains = 40;
    PlayOrder playOrder = PlayOrder::Random;
    TurnMode turnMode = TurnMode::Sequential;
    Teams teams = Teams::None;
    int armsLevel = 4;
    BombIcon bombIcon = BombIcon::Big;
    bool tunneling = true;
    int scale = 0;               // 0 normal,1 medium,2 large (see scaleFactor)
    bool tracePaths = false;
    bool extraDirt = false;
    bool uselessItems = false;
    bool talkingTanks = true;
    int difficulty = 1;          // 0 easy,1 normal,2 hard : default AI mix
    // presentation
    GfxMode gfx = GfxMode::Enhanced;
    ScreenRes resolution = ScreenRes::HD720;      // window/output resolution preset
    FontQuality fontQuality = FontQuality::Standard;
    DetailQuality tankDetail = DetailQuality::Standard;
    DetailQuality terrainDetail = DetailQuality::Standard;
    FxQuality fxQuality = FxQuality::Standard;       // explosion/smoke/particle richness
    bool atmosphere = true;                          // animated clouds, haze, twinkling stars
    bool fullscreen = false;
    FontSize menuFont = FontSize::Large, tankFont = FontSize::Large, hudFont = FontSize::Large;
    int musicVol = 60, sfxVol = 80;  // 0..100
    bool fastComputers = true;
    std::string language = "en";     // "en" or "ru" (assets/lang/<language>.txt)
};

// The original playfield is 320x200; this port renders a 640x360 terrain grid.
// All world-space radii are therefore scaled by 2.0 (the "normal" scale), and
// the in-game graphics-scale option multiplies that base by 1.0/1.3/1.7.
inline constexpr float kWorldScale = 2.0f;
inline float scaleFactor(int s) { return kWorldScale * (s == 0 ? 1.0f : (s == 1 ? 1.3f : 1.7f)); }

enum class Key {
    None, A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    N0, N1, N2, N3, N4, N5, N6, N7, N8, N9,
    Up, Down, Left, Right, PageUp, PageDown, Home, End, Space, Enter, Escape, Tab, Backspace,
    LShift, RShift, LAlt, RAlt, LCtrl, RCtrl, F1, F2, F3, F4, F5, F10, F11, Minus, Equals,
    Count
};
const char* keyName(Key k);

enum class Action {
    PowerUp, PowerDown, AngleLeft, AngleRight, Fire, NextWeapon, PrevWeapon,
    ControlPanel, Inventory, Retreat, Info, SystemMenu, Fullscreen, Count
};
const char* actionName(Action a);

struct KeyBindings {
    Key primary[int(Action::Count)];
    Key secondary[int(Action::Count)];
    KeyBindings();
    void reset();
    bool matches(Action a, Key k) const { return k != Key::None && (primary[int(a)] == k || secondary[int(a)] == k); }
};

struct Config {
    Settings s;
    KeyBindings keys;
    std::string path;
    bool load(const std::string& file);   // simple key=value file like SCORCH.CFG
    bool save(const std::string& file) const;
};

std::string defaultConfigPath();

} // namespace se
