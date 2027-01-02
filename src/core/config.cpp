#include "config.h"
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace se {

static const char* kKeyNames[] = {"None","A","B","C","D","E","F","G","H","I","J","K","L","M","N","O","P","Q","R","S","T","U","V","W","X","Y","Z",
    "0","1","2","3","4","5","6","7","8","9","Up","Down","Left","Right","PageUp","PageDown","Home","End","Space","Enter","Escape","Tab","Backspace",
    "LShift","RShift","LAlt","RAlt","LCtrl","RCtrl","F1","F2","F3","F4","F5","F10","F11","-","="};
static_assert(sizeof(kKeyNames) / sizeof(kKeyNames[0]) == size_t(Key::Count), "key name table");

const char* keyName(Key k) { return kKeyNames[int(k)]; }

static const char* kActionNames[] = {"PowerUp","PowerDown","AngleLeft","AngleRight","Fire","NextWeapon","PrevWeapon",
    "ControlPanel","Inventory","Retreat","Info","SystemMenu","Fullscreen"};
const char* actionName(Action a) { return kActionNames[int(a)]; }

KeyBindings::KeyBindings() { reset(); }
void KeyBindings::reset() {
    for (int i = 0; i < int(Action::Count); i++) primary[i] = secondary[i] = Key::None;
    auto set = [&](Action a, Key p, Key s = Key::None) { primary[int(a)] = p; secondary[int(a)] = s; };
    set(Action::PowerUp, Key::Up, Key::W);
    set(Action::PowerDown, Key::Down, Key::S);
    set(Action::AngleLeft, Key::Left, Key::A);
    set(Action::AngleRight, Key::Right, Key::D);
    set(Action::Fire, Key::Space, Key::Enter);
    set(Action::NextWeapon, Key::Tab, Key::E);
    set(Action::PrevWeapon, Key::Q);
    set(Action::ControlPanel, Key::T);
    set(Action::Inventory, Key::I);
    set(Action::Retreat, Key::R);
    set(Action::Info, Key::U);
    set(Action::SystemMenu, Key::F1, Key::Escape);
    set(Action::Fullscreen, Key::F11);
}

static const char* kWalls[] = {"None","Concrete","Padded","Rubber","Spring","Wrap","Random","Erratic"};
static const char* kSky[] = {"Plain","Stormy","Stars","Shaded","Sunset","Cavern","Black","Random"};

template <class E, size_t N> static E parseEnum(const std::string& v, const char* (&names)[N], E def) {
    for (size_t i = 0; i < N; i++) if (v == names[i]) return E(i);
    return def;
}

std::string defaultConfigPath() {
    const char* x = std::getenv("XDG_CONFIG_HOME");
    std::string base = x && *x ? x : (std::getenv("HOME") ? std::string(std::getenv("HOME")) + "/.config" : ".");
    return base + "/scorched-linux/config.cfg";
}

bool Config::save(const std::string& file) const {
    // create directory (best effort)
    auto slash = file.find_last_of('/');
    if (slash != std::string::npos) { std::string cmd = "mkdir -p '" + file.substr(0, slash) + "'"; if (std::system(cmd.c_str())) {} }
    std::ofstream f(file);
    if (!f) return false;
    const Settings& c = s;
    f << "; Scorched Earth - Native Linux Edition configuration\n";
    f << "PLAYERS=" << c.numPlayers << "\nROUNDS=" << c.rounds << "\nINITIAL_CASH=" << c.initialCash
      << "\nINTEREST_RATE=" << c.interest << "\nCOMPUTERS_BUY=" << c.computersBuy << "\nFREE_MARKET=" << c.freeMarket
      << "\nSCORING=" << int(c.scoring) << "\nGRAVITY=" << c.gravity << "\nAIR_VISCOSITY=" << c.airViscosity
      << "\nSUSPEND_DIRT=" << c.suspendDirt << "\nFALLING_TANKS=" << c.tanksFall << "\nEDGES_EXTEND=" << c.bordersExtend
      << "\nWALLS=" << kWalls[int(c.walls)] << "\nSKY=" << kSky[int(c.sky)] << "\nMAX_WIND=" << c.maxWind
      << "\nCHANGING_WIND=" << c.changingWind << "\nHOSTILE_ENVIRONMENT=" << c.hostileEnv
      << "\nBUMPINESS=" << c.bumpiness << "\nSLOPE=" << c.slope << "\nFLATTEN_PEAKS=" << c.flattenPeaks
      << "\nRANDOM_LAND=" << c.randomLand << "\nMTN_PERCENT=" << c.percentMountains
      << "\nPLAY_ORDER=" << int(c.playOrder) << "\nTURN_MODE=" << int(c.turnMode) << "\nTEAMS=" << int(c.teams) << "\nARMS_LEVEL=" << c.armsLevel
      << "\nBOMB_ICON=" << int(c.bombIcon) << "\nTUNNELING=" << c.tunneling << "\nSCALE=" << c.scale
      << "\nTRACE_PATHS=" << c.tracePaths << "\nEXTRA_DIRT=" << c.extraDirt << "\nUSELESS_ITEMS=" << c.uselessItems
      << "\nTALKING_TANKS=" << c.talkingTanks << "\nDIFFICULTY=" << c.difficulty << "\nGFX_MODE=" << int(c.gfx)
      << "\nSCREEN_RES=" << int(c.resolution)
      << "\nFONT_QUALITY=" << int(c.fontQuality)
      << "\nTANK_DETAIL=" << int(c.tankDetail)
      << "\nTERRAIN_DETAIL=" << int(c.terrainDetail)
      << "\nFX_QUALITY=" << int(c.fxQuality)
      << "\nATMOSPHERE=" << c.atmosphere
      << "\nFULLSCREEN=" << c.fullscreen << "\nMUSIC_VOLUME=" << c.musicVol << "\nSFX_VOLUME=" << c.sfxVol
      << "\nFAST_COMPUTERS=" << c.fastComputers
      << "\nCASH_DEFAULT_VERSION=2"
      << "\nPROJECTILE_SPEED=" << c.projectileSpeed << "\nTANK_SIZE=" << int(c.tankSize)
      << "\nMENU_FONT_SIZE=" << int(c.menuFont) << "\nTANK_NAME_FONT_SIZE=" << int(c.tankFont) << "\nHUD_FONT_SIZE=" << int(c.hudFont)
      << "\nLANGUAGE=" << c.language << "\n";
    for (int i = 0; i < int(Action::Count); i++)
        f << "KEY_" << actionName(Action(i)) << "=" << keyName(keys.primary[i]) << "," << keyName(keys.secondary[i]) << "\n";
    return true;
}

bool Config::load(const std::string& file) {
    std::ifstream f(file);
    if (!f) return false;
    std::string line;
    Settings& c = s;
    bool currentCashDefault = false;
    auto keyFrom = [](const std::string& n) { for (int i = 0; i < int(Key::Count); i++) if (n == kKeyNames[i]) return Key(i); return Key::None; };
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == ';') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
        auto I = [&](int lo, int hi, int def) { char* e; long x = std::strtol(v.c_str(), &e, 10); return (e == v.c_str()) ? def : int(std::clamp<long>(x, lo, hi)); };
        auto F = [&](float lo, float hi, float def) { char* e; float x = std::strtof(v.c_str(), &e); return (e == v.c_str()) ? def : std::clamp(x, lo, hi); };
        auto B = [&]() { return v == "1" || v == "On" || v == "true"; };
        if (k == "PLAYERS") c.numPlayers = I(2, 10, 4);
        else if (k == "ROUNDS") c.rounds = I(1, 1000, 10);
        else if (k == "INITIAL_CASH") c.initialCash = I(0, 1000000, 0);
        else if (k == "PROJECTILE_SPEED") c.projectileSpeed = I(50, 300, 100);
        else if (k == "TANK_SIZE") c.tankSize = TankSize(I(0, 2, 0));
        else if (k == "CASH_DEFAULT_VERSION") currentCashDefault = true;
        else if (k == "INTEREST_RATE") c.interest = F(0, 0.3f, 0.05f);
        else if (k == "COMPUTERS_BUY") c.computersBuy = B();
        else if (k == "FREE_MARKET") c.freeMarket = B();
        else if (k == "SCORING") c.scoring = Scoring(I(0, 2, 1));
        else if (k == "GRAVITY") c.gravity = F(0.05f, 10, 0.2f);
        else if (k == "AIR_VISCOSITY") c.airViscosity = I(0, 20, 0);
        else if (k == "SUSPEND_DIRT") c.suspendDirt = I(0, 100, 0);
        else if (k == "FALLING_TANKS") c.tanksFall = B();
        else if (k == "EDGES_EXTEND") c.bordersExtend = I(0, 10000, 75);
        else if (k == "WALLS") c.walls = parseEnum(v, kWalls, Walls::Wrap);
        else if (k == "SKY") c.sky = parseEnum(v, kSky, Sky::Random);
        else if (k == "MAX_WIND") c.maxWind = I(0, 500, 200);
        else if (k == "CHANGING_WIND") c.changingWind = B();
        else if (k == "HOSTILE_ENVIRONMENT") c.hostileEnv = B();
        else if (k == "BUMPINESS") c.bumpiness = I(0, 100, 20);
        else if (k == "SLOPE") c.slope = I(0, 100, 20);
        else if (k == "FLATTEN_PEAKS") c.flattenPeaks = B();
        else if (k == "RANDOM_LAND") c.randomLand = B();
        else if (k == "MTN_PERCENT") c.percentMountains = I(0, 100, 40);
        else if (k == "PLAY_ORDER") c.playOrder = PlayOrder(I(0, 3, 0));
        else if (k == "TURN_MODE") c.turnMode = TurnMode(I(0, 2, 0));
        else if (k == "TEAMS") c.teams = Teams(I(0, 3, 0));
        else if (k == "ARMS_LEVEL") c.armsLevel = I(0, 4, 4);
        else if (k == "BOMB_ICON") c.bombIcon = BombIcon(I(0, 2, 2));
        else if (k == "TUNNELING") c.tunneling = B();
        else if (k == "SCALE") c.scale = I(0, 2, 0);
        else if (k == "TRACE_PATHS") c.tracePaths = B();
        else if (k == "EXTRA_DIRT") c.extraDirt = B();
        else if (k == "USELESS_ITEMS") c.uselessItems = B();
        else if (k == "TALKING_TANKS") c.talkingTanks = B();
        else if (k == "DIFFICULTY") c.difficulty = I(0, 2, 1);
        else if (k == "GFX_MODE") c.gfx = GfxMode(I(0, 1, 1));
        else if (k == "SCREEN_RES") c.resolution = ScreenRes(I(0, 1, 0));
        else if (k == "FONT_QUALITY") c.fontQuality = FontQuality(I(0, 1, 0));
        else if (k == "TANK_DETAIL") c.tankDetail = DetailQuality(I(0, 1, 0));
        else if (k == "TERRAIN_DETAIL") c.terrainDetail = DetailQuality(I(0, 1, 0));
        else if (k == "FX_QUALITY") c.fxQuality = FxQuality(I(0, 2, 1));
        else if (k == "ATMOSPHERE") c.atmosphere = B();
        else if (k == "FULLSCREEN") c.fullscreen = B();
        else if (k == "MUSIC_VOLUME") c.musicVol = I(0, 100, 60);
        else if (k == "SFX_VOLUME") c.sfxVol = I(0, 100, 80);
        else if (k == "FAST_COMPUTERS") c.fastComputers = B();
        else if (k == "MENU_FONT_SIZE") c.menuFont = FontSize(I(0, 2, 0));
        else if (k == "TANK_NAME_FONT_SIZE") c.tankFont = FontSize(I(0, 2, 0));
        else if (k == "HUD_FONT_SIZE") c.hudFont = FontSize(I(0, 2, 0));
        else if (k == "LANGUAGE") { if (v == "ru" || v == "en") c.language = v; }
        else if (k.rfind("KEY_", 0) == 0) {
            for (int i = 0; i < int(Action::Count); i++) if (k.substr(4) == actionName(Action(i))) {
                auto comma = v.find(',');
                keys.primary[i] = keyFrom(v.substr(0, comma));
                keys.secondary[i] = comma == std::string::npos ? Key::None : keyFrom(v.substr(comma + 1));
            }
        }
    }
    // Older files saved the old $100,000 default whether or not anyone chose it: upgrade it once.
    if (!currentCashDefault && c.initialCash == 100000) c.initialCash = 0;
    return true;
}

} // namespace se
