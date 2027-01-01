#include "app.h"
#include "../core/i18n.h"
#include "../render/font.h"
#include <sstream>
#include <cstdio>
#include <algorithm>

namespace se {


// ------------------------------------------------------------------ menu item helpers
static MenuItem boolItem(const std::string& l, bool& v) {
    return {l, [&v] { return tr(v ? "common.on" : "common.off"); }, [&v](int) { v = !v; }, nullptr};
}
static MenuItem intItem(const std::string& l, int& v, int lo, int hi, int step, const std::string& suffix = "") {
    return {l, [&v, suffix] { return std::to_string(v) + suffix; }, [&v, lo, hi, step](int d) { v = std::clamp(v + d * step, lo, hi); }, nullptr};
}
static MenuItem floatItem(const std::string& l, float& v, float lo, float hi, float step) {
    return {l, [&v] { char b[32]; std::snprintf(b, sizeof b, "%.2f", v); return std::string(b); },
            [&v, lo, hi, step](int d) { v = std::clamp(std::round((v + d * step) * 1000) / 1000, lo, hi); }, nullptr};
}
template <class E> static MenuItem enumItem(const std::string& l, E& v, std::vector<std::string> names) {
    int n = int(names.size());
    return {l, [&v, names] { return names[int(v)]; }, [&v, n](int d) { v = E(((int(v) + d) % n + n) % n); }, nullptr};
}
static MenuItem actionItem(const std::string& l, std::function<void()> f, std::function<std::string()> val = nullptr) {
    return {l, val, nullptr, std::move(f)};
}

static std::string locItemName(int id) {
    std::string k = "item." + std::to_string(id);
    I18n* i = getI18n();
    if (i && i->has(k)) return i->t(k);
    return item(id).name;
}
static std::string locAiName(AiType t) {
    static const char* keys[] = {"ai.human","ai.moron","ai.shooter","ai.poolshark","ai.tosser","ai.chooser","ai.spoiler","ai.cyborg","ai.unknown"};
    int i = int(t); if (i < 0 || i > 8) i = 8; return tr(keys[i]);
}
static std::string locWallsName(Walls w) {
    static const char* keys[] = {"walls.none","walls.concrete","walls.padded","walls.rubber","walls.spring","walls.wrap","walls.random","walls.erratic"};
    int i=int(w); if(i<0||i>7) i=0; return tr(keys[i]);
}
static std::string locSkyName(Sky s) {
    static const char* keys[] = {"sky.plain","sky.stormy","sky.stars","sky.shaded","sky.sunset","sky.cavern","sky.black","sky.random"};
    int i=int(s); if(i<0||i>7) i=0; return tr(keys[i]);
}
static std::string locActionName(Action a) {
    return tr("key.action." + std::string(actionName(a)));
}


static const char* kNames[] = {"Sprig", "Blaster", "Tank Girl", "Ironside", "Rusty", "Boomer", "Dusty", "Viper", "Gizmo", "Atlas"};

App::App(const std::string& assetDir, const std::string& configPath, uint64_t seed) : game(seed), cfgPath(configPath) {
    if (!cfgPath.empty()) cfg.load(cfgPath);
    game.assetDir = assetDir;
    ren.loadFonts(assetDir + "/fonts");
    // localization (external files: assets/lang/en.txt, ru.txt)
    std::string lang = cfg.s.language.empty() ? "en" : cfg.s.language;
    if (!i18n.load(game.assetDir + "/lang/" + lang + ".txt")) {
        i18n.load(game.assetDir + "/lang/en.txt");
        cfg.s.language = "en";
    } else {
        cfg.s.language = lang;
    }
    setI18n(&i18n);
    syncPresentation();
    setup.resize(10);
    for (int i = 0; i < 10; i++) { setup[i].name = kNames[i]; setup[i].ai = i == 0 ? AiType::Human : AiType::Shooter; setup[i].icon = i % 8; }
    applyDifficulty();
    audio.setVolumes(cfg.s.musicVol, cfg.s.sfxVol);
}

void App::applyDifficulty() {
    static const AiType easy[] = {AiType::Moron, AiType::Shooter, AiType::Tosser, AiType::Moron, AiType::Shooter, AiType::Tosser, AiType::Moron, AiType::Shooter, AiType::Tosser};
    static const AiType norm[] = {AiType::Shooter, AiType::Tosser, AiType::Chooser, AiType::Poolshark, AiType::Shooter, AiType::Chooser, AiType::Tosser, AiType::Poolshark, AiType::Chooser};
    static const AiType hard[] = {AiType::Spoiler, AiType::Cyborg, AiType::Chooser, AiType::Spoiler, AiType::Cyborg, AiType::Spoiler, AiType::Cyborg, AiType::Spoiler, AiType::Cyborg};
    const AiType* t = cfg.s.difficulty == 0 ? easy : cfg.s.difficulty == 1 ? norm : hard;
    for (int i = 1; i < 10; i++) setup[i].ai = t[i - 1];
}

void App::syncPresentation() {
    ren.setPresentation(cfg.s.gfx, cfg.s.resolution, cfg.s.fontQuality, cfg.s.tankDetail,
                        cfg.s.terrainDetail, cfg.s.fxQuality, cfg.s.atmosphere);
}

// 0 = Performance (integrated/low-end GPUs), 1 = Balanced, 2 = Quality.
int App::videoPreset() const {
    const Settings& s = cfg.s;
    if (s.resolution == ScreenRes::HD720 && s.fontQuality == FontQuality::Standard &&
        s.tankDetail == DetailQuality::Standard && s.terrainDetail == DetailQuality::Standard &&
        s.fxQuality == FxQuality::Low && !s.atmosphere) return 0;
    if (s.resolution == ScreenRes::FHD1080 && s.fontQuality == FontQuality::Smooth &&
        s.tankDetail == DetailQuality::High && s.terrainDetail == DetailQuality::High &&
        s.fxQuality == FxQuality::High && s.atmosphere) return 2;
    return 1;
}

void App::applyVideoPreset(int preset) {
    Settings& s = cfg.s;
    if (preset == 0) {
        s.resolution = ScreenRes::HD720; s.fontQuality = FontQuality::Standard;
        s.tankDetail = DetailQuality::Standard; s.terrainDetail = DetailQuality::Standard;
        s.fxQuality = FxQuality::Low; s.atmosphere = false;
    } else if (preset == 2) {
        s.resolution = ScreenRes::FHD1080; s.fontQuality = FontQuality::Smooth;
        s.tankDetail = DetailQuality::High; s.terrainDetail = DetailQuality::High;
        s.fxQuality = FxQuality::High; s.atmosphere = true;
    } else {
        s.resolution = ScreenRes::HD720; s.fontQuality = FontQuality::Smooth;
        s.tankDetail = DetailQuality::High; s.terrainDetail = DetailQuality::High;
        s.fxQuality = FxQuality::Standard; s.atmosphere = true;
    }
    syncPresentation();
    videoChanged = true;
}

static constexpr float kMenuRow = 15.0f;
float App::menuTop() const { return screen == Screen::Menu ? 132.0f : 86.0f; }
int App::menuVis() const { return screen == Screen::Menu ? 13 : 14; }

// ------------------------------------------------------------------ menus
// ------------------------------------------------------------------ tooltips
// Keys are listed in item order; core_test checks every menu item resolves to a text.
static void attachTips(Menu& m, MenuId id) {
    std::vector<std::string> k;
    auto words = [](const char* s) { std::vector<std::string> v; std::istringstream in(s); for (std::string w; in >> w;) v.push_back(w); return v; };
    switch (id) {
    case MenuId::Main: k = words("new_game continue players settings quit"); break;
    case MenuId::Options: k = words("physics landscape economy play weapons video audio controls help back"); break;
    case MenuId::Physics: k = words("gravity viscosity walls suspend tanks_fall borders"); break;
    case MenuId::Landscape: k = words("sky max_wind changing_wind hostile bumpiness slope flatten random_land mountains"); break;
    case MenuId::Economy: k = words("interest computers_buy free_market scoring rounds"); break;
    case MenuId::PlayOpts: k = words("play_order turn_mode talking fast"); break;
    case MenuId::Weapons: k = words("arms bomb_icon tunneling scale traces extra_dirt useless"); break;
    case MenuId::Video: k = words("preset gfx resolution fx atmosphere font font_menu font_tank font_hud tank_detail terrain_detail fullscreen language"); break;
    case MenuId::Audio: k = words("music sfx"); break;
    case MenuId::System: k = words("resume save load clear_traces mass_kill gfx music sfx help quit_title"); break;
    case MenuId::Keys: k = words("power_up power_down angle_left angle_right fire next_weapon prev_weapon panel inventory retreat info system fullscreen_key reset_keys"); break;
    case MenuId::Players:
        k = words("count difficulty teams");
        while (k.size() + 1 < m.items.size()) k.push_back("tank");
        k.push_back("start");
        break;
    default: break;
    }
    for (size_t i = 0; i < m.items.size() && i < k.size(); i++) m.items[i].tip = "tip." + k[i];
}

Menu App::build(MenuId id) {
    Menu m;
    Settings& s = cfg.s;
    switch (id) {
    case MenuId::Main:
        m.title = tr("menu.main.title");
        m.items = {actionItem(tr("menu.main.new_game"), [this] { startNewGame(); }),
                   actionItem(tr("menu.main.continue"), [this] {
                       std::string p = cfgPath.empty() ? std::string("scorch_save.txt") : (cfgPath.substr(0, cfgPath.find_last_of('/')) + "/savegame.txt");
                       if (game.load(p)) { ren.clearTraces(); screen = Screen::Play; overlay = Overlay::None; say(tr("msg.loaded")); }
                       else say(tr("msg.no_saved"));
                   }),
                   actionItem(tr("menu.main.players"), [this] { openMenu(MenuId::Players); }),
                   actionItem(tr("menu.main.settings"), [this] { openMenu(MenuId::Options); }),
                   actionItem(tr("menu.main.quit"), [this] { wantQuit = true; })};
        break;
    case MenuId::Players: {
        m.title = tr("menu.players.title");
        m.hint = tr("menu.players.hint");
        m.items.push_back(intItem(tr("menu.new_game.players"), s.numPlayers, 2, 10, 1));
        m.items.push_back({tr("menu.players.difficulty"), [this] { static const char* keys[] = {"diff.easy", "diff.normal", "diff.hard"}; return tr(keys[std::clamp(cfg.s.difficulty,0,2)]); },
                           [this](int d) { cfg.s.difficulty = ((cfg.s.difficulty + d) % 3 + 3) % 3; applyDifficulty(); }, nullptr});
        m.items.push_back(enumItem(tr("menu.play.teams"), s.teams, {tr("teams.none"), tr("teams.standard"), tr("teams.corporate"), tr("teams.vicious")}));
        for (int i = 0; i < 10; i++) {
            if (i >= s.numPlayers) break;
            Player& p = setup[i];
            m.items.push_back({tr("menu.players.tank") + " " + std::to_string(i + 1),
                               [this, i] { return locAiName(setup[i].ai) + (editName == i ? " : " + setup[i].name + "_" : " : " + setup[i].name); },
                               [this, i](int d) { int t = (int(setup[i].ai) + d + 9) % 9; setup[i].ai = AiType(t); },
                               [this, i] { editName = i; }});
            (void)p;
        }
        m.items.push_back(actionItem(tr("menu.new_game.start"), [this] { startNewGame(); }));
        break;
    }
    case MenuId::Options:
        m.title = tr("menu.options.title");
        m.items = {actionItem(tr("menu.options.physics"), [this] { openMenu(MenuId::Physics); }), actionItem(tr("menu.options.landscape"), [this] { openMenu(MenuId::Landscape); }),
                   actionItem(tr("menu.options.economy"), [this] { openMenu(MenuId::Economy); }), actionItem(tr("menu.options.play"), [this] { openMenu(MenuId::PlayOpts); }),
                   actionItem(tr("menu.options.weapons"), [this] { openMenu(MenuId::Weapons); }), actionItem(tr("menu.options.video"), [this] { openMenu(MenuId::Video); }),
                   actionItem(tr("menu.options.audio"), [this] { openMenu(MenuId::Audio); }), actionItem(tr("menu.options.controls"), [this] { openMenu(MenuId::Keys); }),
                   actionItem(tr("menu.options.help"), [this] { overlay = Overlay::Help; }),
                   actionItem(tr("common.back"), [this] { back(); })};
        break;
    case MenuId::Physics:
        m.title = tr("menu.physics.title");
        m.items = {floatItem(tr("menu.physics.gravity"), s.gravity, 0.05f, 10, 0.05f), intItem(tr("menu.physics.air_viscosity"), s.airViscosity, 0, 20, 1),
                   enumItem(tr("menu.landscape.walls"), s.walls, {tr("walls.none"), tr("walls.concrete"), tr("walls.padded"), tr("walls.rubber"), tr("walls.spring"), tr("walls.wrap"), tr("walls.random"), tr("walls.erratic")}),
                   intItem(tr("menu.physics.suspend_dirt"), s.suspendDirt, 0, 100, 5), boolItem(tr("menu.physics.tanks_fall"), s.tanksFall), intItem(tr("menu.physics.borders_extend"), s.bordersExtend, 0, 10000, 25)};
        break;
    case MenuId::Landscape:
        m.title = tr("menu.landscape.title");
        m.items = {enumItem(tr("menu.landscape.sky"), s.sky, {tr("sky.plain"), tr("sky.stormy"), tr("sky.stars"), tr("sky.shaded"), tr("sky.sunset"), tr("sky.cavern"), tr("sky.black"), tr("sky.random")}),
                   intItem(tr("menu.landscape.max_wind"), s.maxWind, 0, 500, 25), boolItem(tr("menu.landscape.changing_wind"), s.changingWind), boolItem(tr("menu.landscape.hostile_env"), s.hostileEnv),
                   intItem(tr("menu.landscape.bumpiness"), s.bumpiness, 0, 100, 5), intItem(tr("menu.landscape.slope"), s.slope, 0, 100, 5), boolItem(tr("menu.landscape.flatten_peaks"), s.flattenPeaks),
                   boolItem(tr("menu.landscape.random_land"), s.randomLand), intItem(tr("menu.landscape.mountains"), s.percentMountains, 0, 100, 10)};
        break;
    case MenuId::Economy:
        m.title = tr("menu.economy.title");
        m.items = {floatItem(tr("menu.new_game.interest"), s.interest, 0, 0.3f, 0.01f),
                   boolItem(tr("menu.economy.computers_buy"), s.computersBuy), boolItem(tr("menu.economy.free_market"), s.freeMarket),
                   enumItem(tr("menu.economy.scoring"), s.scoring, {tr("scoring.basic"), tr("scoring.standard"), tr("scoring.greedy")}), intItem(tr("menu.new_game.rounds"), s.rounds, 1, 100, 1)};
        break;
    case MenuId::PlayOpts:
        m.title = tr("menu.play.title");
        m.items = {enumItem(tr("menu.play.play_order"), s.playOrder, {tr("order.random"), tr("order.losers_first"), tr("order.winners_first"), tr("order.round_robin")}),
                   enumItem(tr("menu.play.turn_mode"), s.turnMode, {tr("turnmode.turn"), tr("turnmode.sync"), tr("turnmode.simul")}),
                   boolItem(tr("menu.play.talking_tanks"), s.talkingTanks), boolItem(tr("menu.play.fast_computers"), s.fastComputers)};
        break;
    case MenuId::Weapons:
        m.title = tr("menu.weapons.title");
        m.items = {intItem(tr("menu.weapons.arms_level"), s.armsLevel, 0, 4, 1), enumItem(tr("menu.weapons.bomb_icon"), s.bombIcon, {tr("bomb.invisible"), tr("bomb.small"), tr("bomb.big")}),
                   boolItem(tr("menu.weapons.tunneling"), s.tunneling), intItem(tr("menu.weapons.scale"), s.scale, 0, 2, 1), boolItem(tr("menu.weapons.trace_paths"), s.tracePaths),
                   boolItem(tr("menu.weapons.extra_dirt"), s.extraDirt), boolItem(tr("menu.weapons.useless_items"), s.uselessItems)};
        break;
    case MenuId::Video:
        m.title = tr("menu.video.title");
        m.hint = tr("menu.video.hint");
        m.items = {{tr("menu.video.preset"), [this] { static const char* k[] = {"menu.video.preset.performance", "menu.video.preset.balanced", "menu.video.preset.quality"}; return tr(k[std::clamp(videoPreset(), 0, 2)]); },
                    [this](int d) { applyVideoPreset((videoPreset() + (d > 0 ? 1 : 2)) % 3); }, nullptr},
                   {tr("menu.video.mode"), [this] { return tr(cfg.s.gfx == GfxMode::Classic ? "menu.video.classic" : "menu.video.enhanced"); },
                    [this](int) {
                        cfg.s.gfx = (cfg.s.gfx == GfxMode::Classic) ? GfxMode::Enhanced : GfxMode::Classic;
                        syncPresentation();
                        videoChanged = true;
                    }, nullptr},
                   {tr("menu.video.resolution"), [this] { return tr(cfg.s.resolution == ScreenRes::FHD1080 ? "menu.video.res.fhd" : "menu.video.res.hd"); },
                    [this](int) {
                        cfg.s.resolution = (cfg.s.resolution == ScreenRes::HD720) ? ScreenRes::FHD1080 : ScreenRes::HD720;
                        syncPresentation();
                        videoChanged = true;
                    }, nullptr},
                   {tr("menu.video.fx"), [this] { static const char* k[] = {"menu.video.fx.low", "menu.video.fx.standard", "menu.video.fx.high"}; return tr(k[std::clamp(int(cfg.s.fxQuality), 0, 2)]); },
                    [this](int d) {
                        cfg.s.fxQuality = FxQuality(((int(cfg.s.fxQuality) + (d > 0 ? 1 : 2)) % 3));
                        syncPresentation();
                    }, nullptr},
                   {tr("menu.video.atmosphere"), [this] { return tr(cfg.s.atmosphere ? "common.on" : "common.off"); },
                    [this](int) { cfg.s.atmosphere = !cfg.s.atmosphere; syncPresentation(); }, nullptr},
                   {tr("menu.video.font"), [this] { return tr(cfg.s.fontQuality == FontQuality::Smooth ? "menu.video.font.smooth" : "menu.video.font.standard"); },
                    [this](int) {
                        cfg.s.fontQuality = (cfg.s.fontQuality == FontQuality::Standard) ? FontQuality::Smooth : FontQuality::Standard;
                        syncPresentation();
                        videoChanged = true;
                    }, nullptr},
                   enumItem(tr("menu.video.font_menu"), s.menuFont, {tr("font_size.large"), tr("font_size.medium"), tr("font_size.small")}),
                   enumItem(tr("menu.video.font_tank"), s.tankFont, {tr("font_size.large"), tr("font_size.medium"), tr("font_size.small")}),
                   enumItem(tr("menu.video.font_hud"), s.hudFont, {tr("font_size.large"), tr("font_size.medium"), tr("font_size.small")}),
                   {tr("menu.video.tank_detail"), [this] { return tr(cfg.s.tankDetail == DetailQuality::High ? "menu.video.detail.high" : "menu.video.detail.standard"); },
                    [this](int) {
                        cfg.s.tankDetail = (cfg.s.tankDetail == DetailQuality::Standard) ? DetailQuality::High : DetailQuality::Standard;
                        syncPresentation();
                    }, nullptr},
                   {tr("menu.video.terrain_detail"), [this] { return tr(cfg.s.terrainDetail == DetailQuality::High ? "menu.video.detail.high" : "menu.video.detail.standard"); },
                    [this](int) {
                        cfg.s.terrainDetail = (cfg.s.terrainDetail == DetailQuality::Standard) ? DetailQuality::High : DetailQuality::Standard;
                        syncPresentation();
                    }, nullptr},
                   {tr("menu.video.fullscreen"), [this] { return tr(cfg.s.fullscreen ? "common.on" : "common.off"); }, [this](int) { cfg.s.fullscreen = !cfg.s.fullscreen; videoChanged = true; }, nullptr},
                   {tr("menu.language"), [this] { return tr(cfg.s.language == "ru" ? "menu.language.ru" : "menu.language.en"); },
                    [this](int d) {
                        (void)d;
                        cfg.s.language = (cfg.s.language == "ru") ? "en" : "ru";
                        std::string lang = cfg.s.language;
                        if (!i18n.load(game.assetDir + "/lang/" + lang + ".txt")) {
                            i18n.load(game.assetDir + "/lang/en.txt");
                            cfg.s.language = "en";
                        }
                        setI18n(&i18n);
                        if (!cfgPath.empty()) cfg.save(cfgPath);
                        menu = build(menuId);
                    }, nullptr}};
        break;
    case MenuId::Audio:
        m.title = tr("menu.audio.title");
        m.items = {{tr("menu.audio.music"), [this] { return std::to_string(cfg.s.musicVol); }, [this](int d) { cfg.s.musicVol = std::clamp(cfg.s.musicVol + d * 10, 0, 100); audio.setVolumes(cfg.s.musicVol, cfg.s.sfxVol); }, nullptr},
                   {tr("menu.audio.sfx"), [this] { return std::to_string(cfg.s.sfxVol); }, [this](int d) { cfg.s.sfxVol = std::clamp(cfg.s.sfxVol + d * 10, 0, 100); audio.setVolumes(cfg.s.musicVol, cfg.s.sfxVol); audio.trigger(Snd::Explode, 0, 0.5f); }, nullptr}};
        break;
    case MenuId::Keys:
        m.title = tr("menu.keys.title");
        m.hint = tr("menu.keys.hint");
        for (int i = 0; i < int(Action::Count); i++)
            m.items.push_back({locActionName(Action(i)), [this, i] { return std::string(keyName(cfg.keys.primary[i])) + "  /  " + keyName(cfg.keys.secondary[i]); },
                               [this, i](int) { rebindAction = i; rebindSlot = 1; overlay = Overlay::Rebind; },
                               [this, i] { rebindAction = i; rebindSlot = 0; overlay = Overlay::Rebind; }});
        m.items.push_back(actionItem(tr("menu.keys.reset"), [this] { cfg.keys.reset(); }));
        break;
    case MenuId::System:
        m.title = tr("menu.system.title");
        m.items = {actionItem(tr("menu.system.resume"), [this] { overlay = Overlay::None; }),
                   actionItem(tr("menu.system.save"), [this] {
                       std::string p = cfgPath.empty() ? std::string("scorch_save.txt") : (cfgPath.substr(0, cfgPath.find_last_of('/')) + "/savegame.txt");
                       if (game.save(p)) say(tr("msg.saved"));
                       else say(tr("msg.save_failed"));
                       overlay = Overlay::None;
                   }),
                   actionItem(tr("menu.system.load"), [this] {
                       std::string p = cfgPath.empty() ? std::string("scorch_save.txt") : (cfgPath.substr(0, cfgPath.find_last_of('/')) + "/savegame.txt");
                       if (game.load(p)) { ren.clearTraces(); screen = Screen::Play; overlay = Overlay::None; say(tr("msg.loaded")); }
                       else say(tr("msg.load_failed"));
                   }),
                   actionItem(tr("menu.system.clear_traces"), [this] { ren.clearTraces(); overlay = Overlay::None; }),
                   actionItem(tr("menu.system.mass_kill"), [this] { overlay = Overlay::None; game.massKill(); }),
                   {tr("menu.video.mode"), [this] { return tr(cfg.s.gfx == GfxMode::Classic ? "menu.video.classic" : "menu.video.enhanced"); },
                    [this](int) { cfg.s.gfx = cfg.s.gfx == GfxMode::Classic ? GfxMode::Enhanced : GfxMode::Classic; syncPresentation(); videoChanged = true; }, nullptr},
                   {tr("menu.audio.music"), [this] { return std::to_string(cfg.s.musicVol); }, [this](int d) { cfg.s.musicVol = std::clamp(cfg.s.musicVol + d * 10, 0, 100); audio.setVolumes(cfg.s.musicVol, cfg.s.sfxVol); }, nullptr},
                   {tr("menu.audio.sfx"), [this] { return std::to_string(cfg.s.sfxVol); }, [this](int d) { cfg.s.sfxVol = std::clamp(cfg.s.sfxVol + d * 10, 0, 100); audio.setVolumes(cfg.s.musicVol, cfg.s.sfxVol); }, nullptr},
                   actionItem(tr("menu.options.help"), [this] { overlay = Overlay::Help; }),
                   actionItem(tr("menu.system.quit_title"), [this] { overlay = Overlay::None; screen = Screen::Menu; game.state = State::Idle; openMenu(MenuId::Main); })};
        break;
    default: break;
    }
    attachTips(m, id);
    tipLinesKey = -1;
    return m;
}

void App::openMenu(MenuId id) {
    editName = -1;
    tipArmed = false;
    menuId = id; menu = build(id); screen = Screen::Menu;
    if (id == MenuId::System) screen = Screen::Play;
}

void App::back() {
    editName = -1;
    if (!cfgPath.empty()) cfg.save(cfgPath);
    switch (menuId) {
    case MenuId::Players: case MenuId::Options: openMenu(MenuId::Main); break;
    case MenuId::Main: break;
    default: openMenu(MenuId::Options); break;
    }
}

void App::menuKey(Key k) {
    int n = int(menu.items.size());
    if (editName >= 0) {
        if (k == Key::Enter || k == Key::Escape) editName = -1;
        else if (k == Key::Backspace && !setup[editName].name.empty()) setup[editName].name.pop_back();
        return;
    }
    if (n == 0) return;
    if (k == Key::Up) menu.sel = (menu.sel + n - 1) % n;
    else if (k == Key::Down || k == Key::Tab) menu.sel = (menu.sel + 1) % n;
    else if (k == Key::Left && menu.items[menu.sel].change) { menu.items[menu.sel].change(-1); if (menuId == MenuId::Players) { int s = menu.sel; menu = build(menuId); menu.sel = std::min(s, int(menu.items.size()) - 1); } }
    else if (k == Key::Right && menu.items[menu.sel].change) { menu.items[menu.sel].change(+1); if (menuId == MenuId::Players) { int s = menu.sel; menu = build(menuId); menu.sel = std::min(s, int(menu.items.size()) - 1); } }
    else if (k == Key::Enter || k == Key::Space) {
        MenuItem& it = menu.items[menu.sel];
        if (it.activate) it.activate(); else if (it.change) it.change(+1);
        if (menuId == MenuId::Players && screen == Screen::Menu) { int s = menu.sel; menu = build(menuId); menu.sel = std::min(s, int(menu.items.size()) - 1); }
    } else if (k == Key::Escape) {
        if (menuId == MenuId::System) overlay = Overlay::None; else back();
    }
    audio.trigger(Snd::Click, 0, 0.3f);
}

// ------------------------------------------------------------------ game start / shopping
void App::startNewGame() {
    editName = -1;
    if (!cfgPath.empty()) cfg.save(cfgPath);
    Settings s = cfg.s;
    s.numPlayers = std::clamp(s.numPlayers, 2, 10);
    if (int(setup.size()) < s.numPlayers) setup.resize(s.numPlayers);
    std::vector<Player> pl(setup.begin(), setup.begin() + s.numPlayers);
    for (int i = 0; i < s.numPlayers; i++) { pl[i].team = s.teams == Teams::None ? i : i % 2; }
    // Every new match starts level. No starting cash (an amount saved in an older config is not
    // applied, so nobody can buy before the first turn), and no tank type with extra firepower:
    // the triple turret (icon 9) fires three projectiles per Baby Missile.
    s.initialCash = 0;
    game.newGame(s, pl);
    game.fast = false;
    beginShopping();
}

void App::beginShopping() {
    shopQueue.clear();
    // Shopping happens between rounds before startRound() creates tanks.
    // Player indices are valid here; tank HP/shield are shown only when tanks exist.
    for (size_t i = 0; i < game.players.size(); i++) {
        if (i >= (size_t)game.set.numPlayers) continue;
        if (game.players[i].ai != AiType::Human) game.aiBuy(int(i));
        else if (game.players[i].money >= 400) shopQueue.push_back(int(i));
    }
    shopGroup = 0; shopSel = 0; shopScroll = 0;
    if (shopQueue.empty()) { finishShopping(); return; }
    shopPlayer = shopQueue.front();
    if (shopPlayer < 0 || shopPlayer >= int(game.players.size())) { finishShopping(); return; }
    screen = Screen::Shop;
}

void App::nextShopper() {
    if (!shopQueue.empty()) shopQueue.erase(shopQueue.begin());
    while (!shopQueue.empty() && (shopQueue.front() < 0 || shopQueue.front() >= int(game.players.size()))) shopQueue.erase(shopQueue.begin());
    if (shopQueue.empty()) { finishShopping(); return; }
    shopPlayer = shopQueue.front(); shopGroup = 0; shopSel = 0; shopScroll = 0;
}

void App::finishShopping() {
    game.startRound();
    ren.clearTraces();
    screen = Screen::Play; overlay = Overlay::None;
}

std::vector<int> App::shopList() const {
    std::vector<int> v;
    if (shopPlayer < 0 || shopPlayer >= int(game.players.size())) return v;
    int lo = shopGroup == 0 ? 0 : NUM_WEAPONS, hi = shopGroup == 0 ? NUM_WEAPONS : NUM_ITEMS;
    const Player& p = game.players[shopPlayer];
    for (int i = lo; i < hi; i++) {
        if (!game.itemAvailable(i)) continue;
        // Show items the player can afford, already owns (for selling), or all affordable catalog entries.
        if (game.canBuy(shopPlayer, i) || p.inv[i] > 0 || game.unitPrice(i) > 0) v.push_back(i);
    }
    return v;
}

void App::shopKey(Key k) {
    if (shopPlayer < 0 || shopPlayer >= int(game.players.size())) {
        if (k == Key::Escape || k == Key::Enter || k == Key::D || k == Key::Space) nextShopper();
        return;
    }
    auto list = shopList();
    int n = int(list.size());
    Player& p = game.players[shopPlayer];
    if (n && (k == Key::Up)) shopSel = (shopSel + n - 1) % n;
    else if (n && k == Key::Down) shopSel = (shopSel + 1) % n;
    else if (k == Key::Home) shopSel = 0;
    else if (k == Key::End) shopSel = std::max(0, n - 1);
    else if (k == Key::PageDown) shopSel = std::min(n - 1, shopSel + 12);
    else if (k == Key::PageUp) shopSel = std::max(0, shopSel - 12);
    else if (k == Key::Tab || k == Key::Left || k == Key::Right) { shopGroup ^= 1; shopSel = 0; shopScroll = 0; }
    else if ((k == Key::Space || k == Key::Enter) && n) {
        int id = list[shopSel];
        if (!game.canBuy(shopPlayer, id)) {
            say(p.money < game.unitPrice(id) ? tr("shop.not_enough") : tr("shop.unavailable"));
            audio.trigger(Snd::Error, 0, 0.5f);
        } else if (!game.buy(shopPlayer, id)) {
            say(tr("shop.unavailable"));
        }
    }
    else if (k == Key::X && n && p.inv[list[shopSel]] > 0) { game.sell(shopPlayer, list[shopSel], 1); audio.trigger(Snd::Click, 0, 0.5f); }
    else if (k == Key::Escape || k == Key::D) nextShopper();
    shopSel = std::clamp(shopSel, 0, std::max(0, n - 1));
    if (shopSel < shopScroll) shopScroll = shopSel;
    if (shopSel >= shopScroll + 14) shopScroll = shopSel - 13;
}

void App::afterRound() {
    game.proceed();
    if (game.state == State::GameOver) { screen = Screen::GameEnd; return; }
    beginShopping();
}

// ------------------------------------------------------------------ gameplay input
bool App::humanTurn() const {
    return game.state == State::Aiming && game.current >= 0 && game.players[game.current].ai == AiType::Human && overlay == Overlay::None;
}

void App::tryFire() {
    if (!humanTurn()) return;
    if (game.needsTarget() && !pending.hasTarget) { overlay = Overlay::Target; return; }
    if (game.needsBatteries() && !batteriesChosen) { pending.batteries = std::min(9, game.players[game.current].inv[BATTERY]); overlay = Overlay::Battery; return; }
    if (game.fire(pending)) { pending = FireParams(); batteriesChosen = false; }
    else say(tr("msg.cannot_fire"));
}

void App::aimAt(float x, float y) {
    if (game.current < 0) return;
    Tank& t = game.tanks[game.current];
    float dx = x - t.turretX(), dy = t.turretY() - y;
    int ang = int(std::lround(std::atan2(dy, dx) * 180 / PI));
    t.angle = std::clamp(ang < 0 ? (dx >= 0 ? 0 : 180) : ang, 0, 180);
    float best = 1e9f; int bp = t.power;
    for (int p = 20; p <= t.maxPower(); p += 5) {
        Vec2 mz = game.muzzle(game.current, t.angle);
        auto L = game.predict(mz.x, mz.y, t.angle, p, game.current);
        float e = std::hypot(L.x - x, L.y - y);
        if (e < best) { best = e; bp = p; }
    }
    t.power = bp;
}

void App::playKey(const InputEvent& e) {
    Key k = e.key;
    const KeyBindings& kb = cfg.keys;
    bool alt = down[size_t(Key::LAlt)] || down[size_t(Key::RAlt)], shift = down[size_t(Key::LShift)] || down[size_t(Key::RShift)];
    switch (overlay) {
    case Overlay::Rebind:
        if (k == Key::Escape) { overlay = Overlay::None; return; }
        if (rebindAction >= 0) { (rebindSlot ? cfg.keys.secondary : cfg.keys.primary)[rebindAction] = (k == Key::Backspace ? Key::None : k); }
        overlay = Overlay::None; return;
    case Overlay::System: menuKey(k); return;
    case Overlay::Info: case Overlay::TankInfo: case Overlay::Help: overlay = Overlay::None; return;
    case Overlay::Retreat:
        if (k == Key::Y || k == Key::Enter) { overlay = Overlay::None; game.retreat(); } else overlay = Overlay::None;
        return;
    case Overlay::Move:
        if (k == Key::Escape || k == Key::Enter) overlay = Overlay::None;
        else if (k == Key::Left) game.moveTank(-1);
        else if (k == Key::Right) game.moveTank(+1);
        return;
    case Overlay::Target:
        if (k == Key::Escape) { overlay = Overlay::None; return; }
        if (k >= Key::N0 && k <= Key::N9) {
            int n = k == Key::N0 ? 9 : int(k) - int(Key::N1);
            int t = game.idxOfLeft(n);
            if (t >= 0) { pending.hasTarget = true; pending.tx = game.tanks[t].x; pending.ty = game.tanks[t].y - 4; overlay = Overlay::None; tryFire(); }
        }
        return;
    case Overlay::Battery:
        if (k == Key::Escape) { overlay = Overlay::None; return; }
        if (k >= Key::N0 && k <= Key::N9) { pending.batteries = int(k) - int(Key::N0); batteriesChosen = true; overlay = Overlay::None; tryFire(); }
        else if (k == Key::Enter) { pending.batteries = std::clamp(pending.batteries > 0 ? pending.batteries : 1, 0, std::min(9, game.players[game.current].inv[BATTERY])); batteriesChosen = true; overlay = Overlay::None; tryFire(); }
        return;
    case Overlay::Inventory: {
        std::vector<int> owned;
        for (int i = 0; i < NUM_ITEMS; i++) if (i == BABY_MISSILE || game.players[game.current].inv[i] > 0) owned.push_back(i);
        int n = int(owned.size());
        if (k == Key::Escape || k == Key::I) overlay = Overlay::None;
        else if (k == Key::Up) invSel = (invSel + n - 1) % n;
        else if (k == Key::Down) invSel = (invSel + 1) % n;
        else if (k == Key::Enter || k == Key::Space) {
            int id = owned[std::clamp(invSel, 0, n - 1)];
            Tank& t = game.tanks[game.current];
            if (isWeapon(id)) game.setWeapon(id);
            else if (isShield(id)) { t.selShield = id; game.engageShield(); }
            else if (isGuidance(id)) t.guidance = id;
            else if (id == PARACHUTE) game.toggleChute();
            else if (id == BATTERY) game.useBattery();
            else if (id == CONTACT_TRIGGER) game.toggleTrigger();
            else if (id == FUEL_TANK) { overlay = Overlay::Move; return; }
            if (isWeapon(id)) overlay = Overlay::None;
        }
        return;
    }
    case Overlay::Panel:
        if (k == Key::Escape || k == Key::T) overlay = Overlay::None;
        else if (k == Key::B) game.useBattery();
        else if (k == Key::P) game.toggleChute();
        else if (k == Key::V) { Tank& t = game.tanks[game.current]; t.chuteThreshold = t.chuteThreshold >= 100 ? 1 : (t.chuteThreshold < 5 ? 5 : t.chuteThreshold + 5); }
        else if (k == Key::E) game.engageShield();
        else if (k == Key::S) game.selectShield(shift ? -1 : 1);
        else if (k == Key::Minus) game.toggleTrigger();
        else if (k == Key::G) game.selectGuidance(shift ? -1 : 1);
        else if (k == Key::F) { overlay = Overlay::Move; }
        return;
    default: break;
    }
    // ---- no overlay: aiming
    if (!humanTurn()) {
        if (kb.matches(Action::SystemMenu, k)) { overlay = Overlay::System; menuId = MenuId::System; menu = build(MenuId::System); }
        if (kb.matches(Action::Fullscreen, k)) { cfg.s.fullscreen = !cfg.s.fullscreen; videoChanged = true; }
        return;
    }
    if (kb.matches(Action::Fire, k)) tryFire();
    else if (kb.matches(Action::NextWeapon, k)) game.selectWeapon(shift ? -1 : 1);
    else if (kb.matches(Action::PrevWeapon, k)) game.selectWeapon(-1);
    else if (kb.matches(Action::ControlPanel, k)) overlay = Overlay::Panel;
    else if (kb.matches(Action::Inventory, k)) { overlay = Overlay::Inventory; invSel = 0; }
    else if (kb.matches(Action::Retreat, k)) overlay = Overlay::Retreat;
    else if (kb.matches(Action::Info, k)) overlay = Overlay::Info;
    else if (kb.matches(Action::SystemMenu, k)) { overlay = Overlay::System; menuId = MenuId::System; menu = build(MenuId::System); }
    else if (kb.matches(Action::Fullscreen, k)) { cfg.s.fullscreen = !cfg.s.fullscreen; videoChanged = true; }
    else if (alt && kb.matches(Action::PowerUp, k)) game.adjustPower(1);
    else if (alt && kb.matches(Action::PowerDown, k)) game.adjustPower(-1);
    else if (alt && kb.matches(Action::AngleLeft, k)) game.adjustAngle(1);
    else if (alt && kb.matches(Action::AngleRight, k)) game.adjustAngle(-1);
    else if (k == Key::PageUp) game.adjustPower(50);
    else if (k == Key::PageDown) game.adjustPower(-50);
    else if (k == Key::B) game.useBattery();
    else if (k == Key::P) game.toggleChute();
    else if (k == Key::S && !kb.matches(Action::PowerDown, k)) game.selectShield(1);
    else if (k == Key::G) game.selectGuidance(1);
    else if (k == Key::F) overlay = Overlay::Move;
    else if (k == Key::Minus) game.toggleTrigger();
    else if (k >= Key::N0 && k <= Key::N9) {
        int n = k == Key::N0 ? 9 : int(k) - int(Key::N1);
        if (game.idxOfLeft(n) >= 0) { infoTank = game.idxOfLeft(n); overlay = Overlay::TankInfo; }
    }
}

void App::playMouse(const InputEvent& e) {
    if (e.type == InputEvent::MouseMove) { mx = e.x; my = e.y; return; }
    if (e.type != InputEvent::MouseDown) return;
    if (overlay == Overlay::Target) {
        pending.hasTarget = true; pending.tx = e.x; pending.ty = e.y;
        if (e.button == 3) { float bd = 1e9f; for (size_t i = 0; i < game.tanks.size(); i++) if (game.tanks[i].alive) { float d = std::hypot(game.tanks[i].x - e.x, game.tanks[i].y - e.y); if (d < bd) { bd = d; pending.tx = game.tanks[i].x; pending.ty = game.tanks[i].y - 4; } } }
        overlay = Overlay::None; tryFire(); return;
    }
    if (overlay != Overlay::None) { if (overlay == Overlay::System) { menuClick(e.x, e.y, e.button); return; } overlay = Overlay::None; return; }
    if (!humanTurn()) return;
    int dir = e.button == 3 ? 1 : -1;
    if (e.y < HUD_H) {
        if (e.x < 82) game.adjustPower(dir * 10);
        else if (e.x < 170) game.adjustAngle(-dir * 2);
        else if (e.x > 430) game.selectWeapon(-dir);
        else if (e.x > 250 && e.x < 390) { if (e.button == 3) { overlay = Overlay::Inventory; invSel = 0; } else overlay = Overlay::Panel; }
        return;
    }
    for (size_t i = 0; i < game.tanks.size(); i++) if (game.tanks[i].alive && std::fabs(game.tanks[i].x - e.x) < 9 && std::fabs(game.tanks[i].y - 4 - e.y) < 10 && int(i) != game.current) { infoTank = int(i); overlay = Overlay::TankInfo; return; }
    if (e.button == 1) {
        bool dbl = clickT < 0.35f && std::hypot(e.x - lastClickX, e.y - lastClickY) < 6;
        if (dbl) tryFire(); else aimAt(e.x, e.y);
        clickT = 0; lastClickX = e.x; lastClickY = e.y;
    }
}

bool App::menuActive() const {
    return (screen == Screen::Menu && overlay == Overlay::None) || (screen == Screen::Play && overlay == Overlay::System);
}

// The item a tooltip would describe right now: under the resting pointer, or selected by keys.
int App::tipTarget() const {
    if (!tipArmed || !menuActive() || editName >= 0) return -1;
    int i = menu.sel;
    if (tipByMouse) {
        const int row = int(std::floor((my - menuTop()) / kMenuRow));
        if (row < 0 || row >= std::min(int(menu.items.size()), menuVis()) || mx < FIELD_W / 2 - 161 || mx > FIELD_W / 2 + 161) return -1;
        i = menu.scroll + row;
    }
    return i >= 0 && i < int(menu.items.size()) ? int(menuId) * 1024 + i : -1;
}

void App::drawTooltip() {
    if (!tip.visible() || tip.key != tipTarget()) return;
    const int i = tip.key % 1024, row = i - menu.scroll, vis = std::min(int(menu.items.size()), menuVis());
    if (row < 0 || row >= vis || menu.items[i].tip.empty()) return;
    if (tipLinesKey != tip.key) { tipLines = wrapText(tr(menu.items[i].tip), 372); tipLinesKey = tip.key; }   // only on change
    float w = 0;
    for (const std::string& l : tipLines) w = std::max(w, float(ren.textW(l)));
    const float f = ren.textScale, step = 10.0f * f;
    const float top = menuTop();
    const Box panel{FIELD_W / 2.0f - 168, top - 30, 336, vis * kMenuRow + 38 + (menu.hint.empty() ? 0.0f : 12.0f)};
    const Box item{panel.x + 7, top + row * kMenuRow - 2.5f, panel.w - 14, 13.5f};
    const Box b = placeTooltip(panel, item, w + 12, tipLines.size() * step + 6, screen == Screen::Menu ? 46.0f : 2.0f);
    ren.roundRect(b.x - 1, b.y - 1, b.w + 2, b.h + 2, 4.0f, rgb(120, 140, 210), 0.9f);
    ren.roundRect(b.x, b.y, b.w, b.h, 3.0f, rgb(14, 18, 36), 0.98f);
    for (size_t l = 0; l < tipLines.size(); l++) ren.text(b.x + 6, b.y + 4 + l * step - 3.5f * (1 - f), tipLines[l], rgb(225, 232, 250));
}

void App::menuHover(float y) {
    int row = int((y - menuTop()) / kMenuRow);
    if (row >= 0 && row < std::min(int(menu.items.size()), menuVis())) menu.sel = menu.scroll + row;
}

void App::menuClick(float, float y, int button) {
    float top = menuTop();
    int n = int(menu.items.size());
    int row = int((y - top) / kMenuRow);
    int vis = std::min(n, menuVis());
    if (row < 0 || row >= vis) return;
    int idx = menu.scroll + row;
    if (idx >= n) return;
    menu.sel = idx;
    MenuItem& it = menu.items[idx];
    if (button == 3 && it.change) it.change(-1);
    else if (it.activate) it.activate();
    else if (it.change) it.change(+1);
    if (menuId == MenuId::Players && screen == Screen::Menu) { int s = menu.sel; menu = build(menuId); menu.sel = std::min(s, int(menu.items.size()) - 1); }
    audio.trigger(Snd::Click, 0, 0.3f);
}

void App::event(const InputEvent& e) {
    // A new press (not an OS key repeat) while aiming moves exactly one step, even if the key
    // is released before the next frame. Alt keeps its own single steps in playKey().
    if (e.type == InputEvent::KeyDown && e.key != Key::None && !down[size_t(e.key)] && screen == Screen::Play &&
        overlay == Overlay::None && humanTurn() && !down[size_t(Key::LAlt)] && !down[size_t(Key::RAlt)]) {
        const KeyBindings& kb = cfg.keys;
        if (kb.matches(Action::PowerUp, e.key)) game.adjustPower(1);
        else if (kb.matches(Action::PowerDown, e.key)) game.adjustPower(-1);
        else if (kb.matches(Action::AngleLeft, e.key)) game.adjustAngle(1);
        else if (kb.matches(Action::AngleRight, e.key)) game.adjustAngle(-1);
    }
    if (e.type == InputEvent::KeyDown && e.key != Key::None) down[size_t(e.key)] = true;
    if (e.type == InputEvent::KeyUp && e.key != Key::None) { down[size_t(e.key)] = false; return; }
    if (e.type == InputEvent::MouseLeave) { tipArmed = false; return; }
    if (e.type == InputEvent::MouseMove) tipArmed = tipByMouse = true;
    else if (e.type == InputEvent::Wheel || (e.type == InputEvent::KeyDown && (e.key == Key::Up || e.key == Key::Down || e.key == Key::Tab || e.key == Key::Left || e.key == Key::Right))) { tipArmed = true; tipByMouse = false; }
    else if (e.type == InputEvent::MouseDown || e.type == InputEvent::KeyDown) tipArmed = false;   // acting dismisses
    if (e.type == InputEvent::MouseMove) { mx = e.x; my = e.y; if (screen == Screen::Menu || (screen == Screen::Play && overlay == Overlay::System)) menuHover(e.y); return; }
    if (e.type == InputEvent::Text) {
        if (editName >= 0 && setup[editName].name.size() < 14 && e.ch >= 32 && e.ch < 127) setup[editName].name.push_back(e.ch);
        return;
    }
    switch (screen) {
    case Screen::Title:
        if (e.type == InputEvent::KeyDown || e.type == InputEvent::MouseDown) openMenu(MenuId::Main);
        break;
    case Screen::Menu:
        if (overlay == Overlay::Rebind) { if (e.type == InputEvent::KeyDown) playKey(e); break; }
        if (overlay == Overlay::Help) {
            if (e.type == InputEvent::KeyDown || e.type == InputEvent::MouseDown) overlay = Overlay::None;
            break;
        }
        if (e.type == InputEvent::KeyDown) menuKey(e.key);
        else if (e.type == InputEvent::MouseDown) menuClick(e.x, e.y, e.button);
        else if (e.type == InputEvent::Wheel) menuKey(e.wheel > 0 ? Key::Up : Key::Down);
        break;
    case Screen::Shop:
        if (e.type == InputEvent::KeyDown) shopKey(e.key);
        else if (e.type == InputEvent::MouseDown) {
            if (shopPlayer < 0 || shopPlayer >= int(game.players.size())) { nextShopper(); break; }
            int row = int((e.y - 54) / 15) + shopScroll; auto list = shopList();
            // Hit rects match drawShop(): 14 rows at y=54+r*15, tabs at y=43..53, Done at (472..614, 318..338).
            if (e.x < 460 && e.y >= 54 && row >= 0 && row < std::min({14 + shopScroll, int(list.size())})) {
                shopSel = row;
                if (e.button == 3) game.sell(shopPlayer, list[row], 1);
                else {
                    int id = list[row];
                    if (!game.canBuy(shopPlayer, id)) { say(game.players[shopPlayer].money < game.unitPrice(id) ? tr("shop.not_enough") : tr("shop.unavailable")); audio.trigger(Snd::Error, 0, 0.5f); }
                    else game.buy(shopPlayer, id);
                }
            }
            else if (e.x >= 472 && e.x <= 614 && e.y >= 318 && e.y <= 338) nextShopper();
            else if (e.x >= 28 && e.x <= 448 && e.y >= 43 && e.y <= 53) { shopGroup = e.x < 238 ? 0 : 1; shopSel = 0; shopScroll = 0; }
        } else if (e.type == InputEvent::Wheel) shopKey(e.wheel > 0 ? Key::Up : Key::Down);
        break;
    case Screen::Play:
        if (e.type == InputEvent::KeyDown) playKey(e);
        else if (e.type == InputEvent::Wheel && overlay == Overlay::System) menuKey(e.wheel > 0 ? Key::Up : Key::Down);
        else playMouse(e);
        break;
    case Screen::RoundEnd:
        // Only the explicit continue button advances, so a stray click cannot skip the results.
        if ((e.type == InputEvent::KeyDown && (e.key == Key::Enter || e.key == Key::Space || e.key == Key::Escape)) ||
            (e.type == InputEvent::MouseDown && e.x >= 206 && e.x <= 434 && e.y >= 294 && e.y <= 312)) afterRound();
        break;
    case Screen::GameEnd:
        if ((e.type == InputEvent::KeyDown && (e.key == Key::Enter || e.key == Key::Space || e.key == Key::Escape)) ||
            (e.type == InputEvent::MouseDown && e.x >= 206 && e.x <= 434 && e.y >= 294 && e.y <= 312)) { game.state = State::Idle; openMenu(MenuId::Main); }
        break;
    }
}

void App::sync() {
    for (const SoundEvent& s : game.sounds) audio.trigger(s.id, s.pan, s.vol);
    game.sounds.clear();
}

void App::update(float dt) {
    tip.aim(tipTarget());
    tip.tick(dt);
    time += dt; menuT += dt; clickT += dt; toastT -= dt;
    // drawScene advances ren.time during Play; advance it for menu/title/shop backdrops too.
    if (screen != Screen::Play) ren.time += dt;
    if (screen != lastScreen) { lastScreen = screen; screenFade = 1.0f; }
    if (overlay != lastOverlay) { lastOverlay = overlay; overlayFade = 1.0f; }
    screenFade = std::max(0.0f, screenFade - dt * 3.8f);
    overlayFade = std::max(0.0f, overlayFade - dt * 5.5f);
    if (screen == Screen::Play) {
        game.fast = cfg.s.fastComputers;
        if (overlay != Overlay::System) game.update(dt);
        if (humanTurn() && overlay == Overlay::None && !(down[size_t(Key::LAlt)] || down[size_t(Key::RAlt)])) {
            auto held = [&](Action a) { return down[size_t(cfg.keys.primary[int(a)])] || down[size_t(cfg.keys.secondary[int(a)])]; };
            const bool fine = down[size_t(Key::LShift)] || down[size_t(Key::RShift)];
            const int dp = powerKeys.advance(int(held(Action::PowerUp)) - int(held(Action::PowerDown)), fine ? AimRepeat::kPowerFine : AimRepeat::kPowerRate, dt);
            const int da = angleKeys.advance(int(held(Action::AngleLeft)) - int(held(Action::AngleRight)), fine ? AimRepeat::kAngleFine : AimRepeat::kAngleRate, dt);
            if (dp) game.adjustPower(dp);
            if (da) game.adjustAngle(da);
        } else {
            powerKeys = AimRepeat(); angleKeys = AimRepeat();
        }
        if (overlay == Overlay::Move && game.state == State::Aiming) {
            static float mv = 0; mv += dt;
            if (mv > 0.03f) { mv = 0; if (down[size_t(Key::Left)]) game.moveTank(-1); if (down[size_t(Key::Right)]) game.moveTank(1); }
        }
        hoverTank = -1;
        for (size_t i = 0; i < game.tanks.size(); i++) if (game.tanks[i].alive && std::fabs(game.tanks[i].x - mx) < 10 && std::fabs(game.tanks[i].y - 5 - my) < 12) hoverTank = int(i);
        if (game.state == State::RoundOver) screen = Screen::RoundEnd;
        else if (game.state == State::GameOver) screen = Screen::GameEnd;
    }
    sync();
}

// ------------------------------------------------------------------ drawing
void App::drawPanel(float x, float y, float w, float h) {
    // Modern layered glass card: soft shadow, dark translucent body, double bevel and corner ticks.
    ren.roundRect(x + 3, y + 4, w, h, 5.0f, rgb(0, 0, 0), 0.45f);
    ren.roundRect(x, y, w, h, 5.0f, rgb(14, 18, 40), 0.94f);
    ren.roundRect(x + 2, y + 2, w - 4, h - 4, 4.0f, rgb(24, 32, 62), 0.55f);
    ren.roundRect(x, y, w, h, 5.0f, rgb(105, 132, 215), 0.05f);
    ren.frame(x + 0.5f, y + 0.5f, w - 1, h - 1, rgb(115, 145, 230), 0.85f);
    ren.frame(x + 2, y + 2, w - 4, h - 4, rgb(55, 70, 125), 0.55f);
    // top sheen + corner highlights
    ren.rect(x + 5, y + 2, w - 10, 1.0f, rgb(255, 255, 255), 0.16f);
    uint32_t tick = rgb(255, 205, 110);
    ren.line(x + 2, y + 7, x + 2, y + 2, tick, 0.8f, 0.75f); ren.line(x + 2, y + 2, x + 7, y + 2, tick, 0.8f, 0.75f);
    ren.line(x + w - 7, y + 2, x + w - 2, y + 2, tick, 0.8f, 0.75f); ren.line(x + w - 2, y + 2, x + w - 2, y + 7, tick, 0.8f, 0.75f);
    ren.line(x + 2, y + h - 7, x + 2, y + h - 2, tick, 0.8f, 0.75f); ren.line(x + 2, y + h - 2, x + 7, y + h - 2, tick, 0.8f, 0.75f);
    ren.line(x + w - 7, y + h - 2, x + w - 2, y + h - 2, tick, 0.8f, 0.75f); ren.line(x + w - 2, y + h - 7, x + w - 2, y + h - 2, tick, 0.8f, 0.75f);
}

static void drawCardHeader(Renderer& ren, float x, float y, float w, const std::string& title) {
    ren.roundRect(x + 3, y + 3, w - 6, 16, 3.0f, rgb(40, 58, 125), 0.55f);
    ren.rect(x + 4, y + 3, 2.5f, 16, rgb(255, 200, 90), 0.95f);
    ren.text(x + 12, y + 7, title, rgb(255, 225, 145), 1, 0, true);
    ren.line(x + 4, y + 20, x + w - 4, y + 20, rgb(120, 150, 230), 0.6f, 0.45f);
}

void App::drawMenu(const Menu& m, float cx, float top) {
    int n = int(m.items.size()), vis = std::min(n, menuVis());
    Menu& mm = const_cast<Menu&>(m);
    if (mm.sel < mm.scroll) mm.scroll = mm.sel;
    if (mm.sel >= mm.scroll + vis) mm.scroll = mm.sel - vis + 1;
    float w = 336, h = vis * kMenuRow + 38 + (m.hint.empty() ? 0 : 12);
    float x = cx - w / 2;
    drawPanel(x, top - 30, w, h);
    drawCardHeader(ren, x, top - 30, w, m.title);
    float pulse = 0.75f + 0.25f * std::sin(time * 5.0f);
    for (int r = 0; r < vis; r++) {
        int i = mm.scroll + r;
        const MenuItem& it = m.items[i];
        float y = top + r * kMenuRow;
        bool sel = i == m.sel;
        if (sel) {
            ren.roundRect(x + 7, y - 2.5f, w - 14, 13.5f, 3.0f, rgb(58, 84, 185), 0.85f);
            ren.rect(x + 7, y - 2.0f, 2.5f, 12.5f, rgb(255, 210, 100), 0.95f * pulse);
            // Subtle animated sheen keeps the focused row feeling alive.
            float sweep = 0.5f + 0.5f * std::sin(menuT * 2.6f);
            ren.rect(x + 10, y - 1.5f, (w - 20) * (0.45f + 0.55f * sweep), 11.5f, rgb(150, 185, 255), 0.07f * sweep);
            ren.rect(x + 10, y - 1.5f, w - 20, 0.5f, rgb(190, 215, 255), 0.25f);
            ren.text(x + 14, y + 1, ">", rgb(255, 225, 130), 1, 0, false);
        } else if (r & 1) {
            ren.rect(x + 10, y - 2, w - 20, 13, rgb(70, 88, 150), 0.10f);
        }
        ren.text(x + 20, y + 1, it.label, sel ? rgb(255, 255, 255) : rgb(190, 205, 238));
        if (it.value) {
            std::string v = it.value();
            int vw = ren.textW(v);
            ren.roundRect(x + w - vw - 17, y - 1.5f, float(vw + 10), 12, 2.5f,
                          sel ? rgb(255, 210, 110) : rgb(65, 95, 165), sel ? 0.22f : 0.30f);
            ren.text(x + w - 12, y + 1, v, sel ? rgb(255, 235, 150) : rgb(165, 225, 175), 1, 2);
        }
    }
    float footY = top + vis * kMenuRow + 3;
    if (!m.hint.empty()) ren.text(cx, footY, m.hint, rgb(155, 170, 215), 1, 1);
    else ren.text(cx, footY, tr("menu.hint.keys"), rgb(130, 145, 190), 1, 1);
    if (mm.scroll > 0) ren.text(x + w - 10, top - 6, "^", rgb(255, 215, 120), 1, 2);
    if (mm.scroll + vis < n) ren.text(x + w - 10, top + vis * kMenuRow - 6, "v", rgb(255, 215, 120), 1, 2);
}

void App::drawTitle() {
    ren.drawBackdrop(rgb(20, 8, 42), rgb(215, 92, 28));
    float x = FIELD_W / 2.0f, y = 54;
    // Glowing impact sun/emblem behind the logo.
    float pulse = 0.5f + 0.5f * std::sin(time * 1.8f);
    ren.glow(x, y + 28, 145, rgb(255, 120, 30), 0.32f + 0.06f * pulse);
    ren.ring(x, y + 26, 86 + 3 * std::sin(time * 1.4f), rgb(255, 190, 90), 1.2f, 0.20f + 0.07f * pulse);
    ren.ring(x, y + 26, 112 + 4 * std::sin(time * 1.1f + 1), rgb(255, 150, 60), 0.8f, 0.10f + 0.05f * pulse);
    // Rising embers from the horizon battleground.
    for (int i = 0; i < 16; i++) {
        float ex = std::fmod(float(i) * 47.0f + std::sin(time * 0.7f + i) * 18.0f + 640.0f, FIELD_W);
        float ey = FIELD_H - std::fmod(float(i) * 29.0f + time * (9.0f + (i % 5) * 2.0f), FIELD_H * 0.72f);
        float ea = 0.18f + 0.22f * (0.5f + 0.5f * std::sin(time * 3.0f + i * 1.7f));
        ren.disc(ex, ey, 0.5f + (i % 3) * 0.2f, rgb(255, 185, 95), ea);
    }
    // Stylized tank silhouette on the horizon.
    float tx = x, ty = 262, sway = std::sin(time * 1.2f) * 0.8f;
    ren.disc(tx, ty - 1, 13, rgb(0, 0, 0), 0.35f);
    ren.rect(tx - 11, ty - 3, 22, 3.5f, rgb(22, 22, 30), 0.90f);
    ren.rect(tx - 9, ty - 7, 18, 4, rgb(34, 36, 48), 0.92f);
    ren.disc(tx, ty - 9, 3.5f, rgb(42, 44, 58), 0.95f);
    ren.line(tx, ty - 9, tx + 14 + sway, ty - 20, rgb(48, 50, 64), 2.6f, 0.95f);
    ren.glow(tx + 14 + sway, ty - 20, 16, rgb(255, 170, 60), 0.45f + 0.15f * std::sin(time * 4));
    const std::string t = tr("title.main");
    int tw = ren.textW(t, 5);
    ren.roundRect(x - tw / 2.0f - 16, y - 8, float(tw + 32), 48, 6.0f, rgb(12, 8, 24), 0.52f);
    // Flame gradient built from stacked dark outline + warm core passes.
    ren.text(x, y + 2, t, rgb(30, 8, 4), 5, 1, false);
    for (int i = 0; i < 7; i++) {
        float f = i / 6.0f;
        ren.text(x, y + (6 - i) * 0.0f, t, mix(rgb(255, 245, 140), rgb(205, 32, 0), f), 5, 1, false);
    }
    ren.roundRect(x - 96, y + 46, 192, 16, 4.0f, rgb(18, 14, 36), 0.62f);
    ren.frame(x - 96, y + 46, 192, 16, rgb(255, 195, 105), 0.55f);
    ren.text(x, y + 50, tr("title.subtitle"), rgb(255, 225, 175), 2, 1, false);
    float blink = 0.55f + 0.45f * std::sin(time * 3.0f);
    ren.roundRect(x - 76, 224, 152, 17, 4.0f, rgb(20, 24, 48), 0.72f);
    ren.frame(x - 76, 224, 152, 17, rgb(255, 210, 120), 0.5f * blink);
    ren.text(x, 229, tr("title.press_key"), rgb(255, 255, 235), 1, 1, false);
    ren.text(x, FIELD_H - 24.0f, tr("title.based"), rgb(205, 195, 215), 1, 1);
    ren.text(x, FIELD_H - 12.0f, tr("title.data"), rgb(165, 155, 185), 1, 1);
}

void App::drawShop() {
    ren.drawBackdrop(rgb(18, 22, 48), rgb(62, 42, 42));
    // Defensive guard: shopping can be opened before round tanks are created (New Game -> shopping -> startRound).
    // Never crash UI on transient/invalid state; the actual flow is fixed in beginShopping/startNewGame.
    if (shopPlayer < 0 || shopPlayer >= int(game.players.size())) {
        drawPanel(20, 14, 600, 332);
        drawCardHeader(ren, 20, 14, 600, tr("shop.title"));
        ren.text(320, 170, tr("shop.unavailable"), rgb(255, 160, 160), 2, 1);
        ren.text(320, 194, tr("common.press_enter"), rgb(220, 220, 220), 1, 1);
        return;
    }
    Player& p = game.players[shopPlayer];
    drawPanel(20, 14, 600, 332);
    ren.roundRect(24, 18, 592, 20, 4.0f, p.color, 0.14f);
    ren.rect(24, 18, 3, 20, p.color, 0.95f);
    ren.text(34, 24, p.name + " - " + tr("shop.buying"), p.color, 2);
    std::string cash = "$" + std::to_string(p.money);
    int cw = ren.textW(cash, 2);
    ren.roundRect(606 - cw - 14, 20, float(cw + 10), 16, 3.0f, rgb(30, 60, 40), 0.85f);
    ren.text(606, 24, cash, rgb(130, 255, 145), 2, 2);
    // Category tabs
    ren.roundRect(28, 43, 208, 10, 2.0f, shopGroup == 0 ? rgb(70, 105, 210) : rgb(30, 38, 68), shopGroup == 0 ? 0.85f : 0.60f);
    ren.roundRect(240, 43, 208, 10, 2.0f, shopGroup == 1 ? rgb(70, 105, 210) : rgb(30, 38, 68), shopGroup == 1 ? 0.85f : 0.60f);
    ren.text(132, 45, tr("shop.group.weapons"), shopGroup == 0 ? rgb(255, 255, 255) : rgb(150, 160, 190), 1, 1);
    ren.text(344, 45, tr("shop.group.items"), shopGroup == 1 ? rgb(255, 255, 255) : rgb(150, 160, 190), 1, 1);
    ren.text(606, 45, tr("shop.round") + " " + std::to_string(game.round + 1) + "/" + std::to_string(game.set.rounds), rgb(200, 210, 240), 1, 2);
    auto list = shopList();
    shopSel = std::clamp(shopSel, 0, std::max(0, int(list.size()) - 1));
    if (shopSel < shopScroll) shopScroll = shopSel;
    if (shopSel >= shopScroll + 14) shopScroll = shopSel - 13;
    for (int r = 0; r < 14; r++) {
        int i = shopScroll + r; if (i >= int(list.size())) break;
        int id = list[i]; float y = 54 + r * 15;
        bool aff = game.canBuy(shopPlayer, id), sel = i == shopSel;
        if (sel) {
            ren.roundRect(28, y - 2, 440, 13, 2.5f, rgb(58, 84, 185), 0.88f);
            ren.rect(28, y - 2, 2.5f, 13, rgb(255, 210, 100), 0.95f);
        } else if (r & 1) ren.rect(30, y - 2, 436, 13, rgb(60, 80, 145), 0.10f);
        uint32_t col = aff ? rgb(255, 255, 255) : rgb(120, 120, 140);
        ren.text(36, y + 1, locItemName(id), col);
        ren.text(300, y + 1, "$" + std::to_string(game.unitPrice(id)) + "/" + std::to_string(item(id).bundle), aff ? rgb(255, 235, 140) : rgb(110, 100, 80), 1, 2);
        ren.text(380, y + 1, item(id).radius ? "r" + std::to_string(item(id).radius) : "", rgb(150, 190, 230), 1, 2);
        ren.text(460, y + 1, p.inv[id] ? "x" + std::to_string(p.inv[id]) : "", rgb(120, 255, 120), 1, 2);
    }
    // Right-hand item detail card
    ren.roundRect(476, 56, 138, 258, 4.0f, rgb(10, 14, 32), 0.72f);
    ren.frame(476, 56, 138, 258, rgb(85, 110, 185), 0.55f);
    if (!list.empty()) {
        int id = list[std::clamp(shopSel, 0, int(list.size()) - 1)];
        ren.rect(480, 60, 130, 1.2f, rgb(255, 200, 90), 0.75f);
        ren.text(482, 64, locItemName(id), rgb(255, 215, 100));
        ren.text(482, 80, tr("shop.cost") + " $" + std::to_string(game.unitPrice(id)) + " " + tr("shop.per") + " " + std::to_string(item(id).bundle), rgb(205, 210, 232));
        if (item(id).radius) {
            ren.text(482, 94, tr("shop.blast_radius") + " " + std::to_string(item(id).radius), rgb(205, 210, 232));
            float rb = std::clamp(item(id).radius / 100.0f, 0.0f, 1.0f);
            ren.rect(482, 105, 126, 2.5f, rgb(40, 48, 75), 0.9f);
            ren.rect(482, 105, 126 * rb, 2.5f, rgb(255, 155, 70), 0.95f);
        }
        ren.text(482, 114, tr("shop.arms_level") + " " + std::to_string(item(id).arms), rgb(205, 210, 232));
        ren.text(482, 128, tr("shop.sells_for") + " $" + std::to_string(game.sellOffer(shopPlayer, id)) + " " + tr("shop.each"), rgb(205, 210, 232));
        // Tanks are created by startRound() after shopping; only show tank HP/shield when a matching tank exists.
        if (shopPlayer < int(game.tanks.size())) {
            const Tank& tk = game.tanks[shopPlayer];
            ren.line(480, 144, 610, 144, rgb(85, 110, 185), 0.6f, 0.5f);
            ren.text(482, 150, std::string(tr("hud.hp")) + ": " + std::to_string(int(tk.hp)) + "%", rgb(180, 240, 190));
            ren.text(482, 162, tr("hud.shield") + ": " + (tk.shieldType >= 0 ? locItemName(tk.shieldType) : tr("common.none")), rgb(180, 215, 245));
        }
        if (!game.canBuy(shopPlayer, id)) ren.text(482, 184, tr(p.money < game.unitPrice(id) ? "shop.not_enough" : "shop.unavailable"), rgb(255, 140, 120));
    }
    ren.roundRect(28, 320, 400, 18, 3.0f, rgb(12, 18, 38), 0.75f);
    ren.text(34, 325, tr("shop.hint"), rgb(160, 175, 215));
    ren.roundRect(472, 318, 142, 20, 4.0f, rgb(58, 84, 185), 0.85f);
    ren.text(543, 323, tr("shop.done"), rgb(255, 255, 255), 1, 1);
}

void App::drawRoundEnd(bool final) {
    ren.rect(0, 0, FIELD_W, FIELD_H, rgb(0, 0, 0), 0.62f);
    drawPanel(146, 36, 348, 288);
    drawCardHeader(ren, 146, 36, 348, final ? tr("round.final") : tr("round.complete") + " " + std::to_string(game.round));
    ren.text(320, 66, game.log, rgb(205, 225, 255), 1, 1);
    ren.text(166, 86, "#  " + tr("round.player"), rgb(155, 170, 215));
    ren.text(340, 86, tr("round.wins"), rgb(155, 170, 215), 1, 2);
    ren.text(405, 86, tr("round.status"), rgb(155, 170, 215), 1, 2);
    ren.text(482, 86, tr("round.cash"), rgb(155, 170, 215), 1, 2);
    ren.line(160, 98, 486, 98, rgb(120, 150, 230), 0.7f, 0.45f);
    auto r = game.ranking();
    for (size_t i = 0; i < r.size(); i++) {
        const Player& p = game.players[r[i]]; float y = 106 + i * 16;
        bool alive = r[i] < int(game.tanks.size()) && game.tanks[r[i]].alive;
        if (i == 0) ren.roundRect(160, y - 2, 326, 13, 2.5f, rgb(255, 205, 90), 0.16f);
        else if (alive) ren.rect(162, y - 2, 322, 13, rgb(80, 175, 110), 0.09f);
        else if (i & 1) ren.rect(162, y - 2, 322, 13, rgb(60, 80, 145), 0.10f);
        uint32_t posCol = i == 0 ? rgb(255, 220, 110) : (i == 1 ? rgb(215, 225, 240) : (i == 2 ? rgb(225, 165, 110) : rgb(180, 190, 210)));
        ren.text(166, y, std::to_string(i + 1) + ".", posCol);
        ren.text(188, y, p.name, p.color);
        ren.text(340, y, std::to_string(p.wins), rgb(255, 255, 255), 1, 2);
        ren.text(405, y, tr(alive ? "round.alive" : "round.out"), alive ? rgb(130, 245, 150) : rgb(175, 145, 150), 1, 2);
        ren.text(482, y, "$" + std::to_string(game.set.scoring == Scoring::Greedy ? game.netWorth(r[i]) : p.money), rgb(125, 255, 145), 1, 2);
    }
    float blink = 0.6f + 0.4f * std::sin(time * 3.0f);
    ren.roundRect(206, 294, 228, 18, 4.0f, rgb(58, 84, 185), 0.55f * blink);
    ren.text(320, 299, tr("common.press_enter"), rgb(255, 255, 255), 1, 1);
}

void App::drawPlayOverlays() {
    Overlay o = overlay;
    if (o == Overlay::None) {
        if (toastT > 0) {
            const float outer = ren.textScale;
            ren.textScale = ren.hudTextScale;
            int tw = ren.textW(toast);
            ren.roundRect(320 - tw / 2.0f - 10, 54, float(tw + 20), 15, 3.0f, rgb(60, 20, 30), 0.82f);
            ren.frame(320 - tw / 2.0f - 10, 54, float(tw + 20), 15, rgb(255, 120, 120), 0.6f);
            ren.text(FIELD_W / 2.0f, 58, toast, rgb(255, 175, 165), 1, 1);
            ren.textScale = outer;
        }
        return;
    }
    if (o == Overlay::System) { drawMenu(menu, FIELD_W / 2.0f, menuTop()); return; }
    // Key rebinding and the controls reference are available without an active round.
    if (o == Overlay::Rebind) {
        drawPanel(190, 150, 260, 42);
        ren.text(320, 159, tr("rebind.press_key") + " " + locActionName(Action(std::max(0, rebindAction))), rgb(255, 255, 255), 1, 1);
        ren.text(320, 174, tr("rebind.cancel"), rgb(150, 165, 205), 1, 1);
        return;
    }
    if (o == Overlay::Help) {
        drawPanel(150, 34, 340, 292);
        drawCardHeader(ren, 150, 34, 340, tr("help.title"));
        for (int i = 0; i < int(Action::Count); i++) {
            float y = 64 + i * 15;
            if (i & 1) ren.rect(158, y - 2, 324, 13, rgb(60, 80, 145), 0.10f);
            std::string keys = std::string(keyName(cfg.keys.primary[i])) + "  /  " + keyName(cfg.keys.secondary[i]);
            ren.text(164, y, locActionName(Action(i)), rgb(210, 222, 248));
            ren.text(476, y, keys, rgb(255, 225, 145), 1, 2);
        }
        ren.line(160, 262, 480, 262, rgb(120, 150, 230), 0.6f, 0.45f);
        ren.text(320, 270, tr("help.mouse"), rgb(175, 195, 235), 1, 1);
        ren.text(320, 285, tr("help.hud"), rgb(175, 195, 235), 1, 1);
        ren.text(320, 308, tr("help.close"), rgb(255, 235, 165), 1, 1);
        return;
    }
    if (!game.tanks.empty() && !game.players.empty()) {
        const Tank& t = game.tanks[std::clamp(game.current, 0, int(game.tanks.size()) - 1)];
        const Player& p = game.players[std::clamp(game.current, 0, int(game.players.size()) - 1)];
        if (o == Overlay::Target) { drawPanel(230, 150, 180, 32); ren.text(320, 160, tr("target.hint"), rgb(255, 255, 255), 1, 1); return; }
        if (o == Overlay::Battery) {
            drawPanel(215, 138, 210, 54);
            ren.text(320, 148, tr("battery.hint"), rgb(255, 255, 255), 1, 1);
            for (int i = 0; i < 9; i++) {
                bool have = i < std::min(9, p.inv[BATTERY]);
                ren.roundRect(238 + i * 19, 164, 14, 16, 2.0f, have ? rgb(70, 200, 105) : rgb(50, 54, 70), have ? 0.95f : 0.70f);
                ren.rect(240 + i * 19, 162, 10, 2, rgb(200, 205, 215), have ? 0.85f : 0.35f);
            }
            return;
        }
        if (o == Overlay::Retreat) { drawPanel(226, 148, 188, 42); ren.text(320, 157, tr("retreat.confirm"), rgb(255, 220, 160), 1, 1); ren.text(320, 172, tr("retreat.gnat"), rgb(160, 175, 210), 1, 1); return; }
        if (o == Overlay::Move) { drawPanel(196, 298, 248, 34); ren.text(320, 308, tr("move.fuel") + ": " + std::to_string(t.fuel) + "   <- ->  " + tr("move.move") + "   Esc " + tr("common.done"), rgb(255, 255, 255), 1, 1); return; }
        if (o == Overlay::Info) {
            drawPanel(200, 106, 240, 104);
            drawCardHeader(ren, 200, 106, 240, tr("status.title"));
            ren.text(212, 138, tr("status.walls") + ": " + locWallsName(game.roundWalls), wallsColor(game.roundWalls));
            ren.text(212, 152, tr("status.rounds_left") + ": " + std::to_string(game.set.rounds - game.round), rgb(255, 255, 255));
            ren.text(212, 166, tr("status.sky") + ": " + locSkyName(game.roundSky), rgb(255, 255, 255));
            ren.text(212, 180, tr("status.gravity") + " " + std::to_string(game.set.gravity).substr(0, 4) + "  " + tr("status.viscosity") + " " + std::to_string(game.set.airViscosity), rgb(255, 255, 255));
            return;
        }
        if (o == Overlay::TankInfo && infoTank >= 0 && infoTank < int(game.tanks.size())) {
            const Tank& k = game.tanks[infoTank];
            drawPanel(218, 108, 204, 94);
            drawCardHeader(ren, 218, 108, 204, game.players[infoTank].name);
            ren.text(230, 136, tr("tankinfo.type") + ": " + locAiName(game.players[infoTank].ai), rgb(255, 255, 255));
            ren.text(230, 150, tr("tankinfo.energy") + ": " + std::to_string(int(k.hp)) + "%", rgb(255, 255, 255));
            ren.text(230, 164, tr("tankinfo.wins") + ": " + std::to_string(game.players[infoTank].wins), rgb(255, 255, 255));
            ren.text(230, 178, tr("tankinfo.cash") + ": $" + std::to_string(game.players[infoTank].money), rgb(125, 255, 145));
            return;
        }
        if (o == Overlay::Panel) {
            drawPanel(190, 76, 260, 196);
            drawCardHeader(ren, 190, 76, 260, tr("panel.title"));
            char b[96]; float y = 106;
            auto line = [&](const char* key, const std::string& s, bool ok) {
                if (ok) ren.roundRect(198, y - 2, 244, 13, 2.0f, rgb(60, 85, 165), 0.16f);
                ren.roundRect(200, y - 1, 11, 11, 2.0f, ok ? rgb(255, 205, 100) : rgb(60, 64, 78), 0.85f);
                ren.text(205.5f, y + 1, key, ok ? rgb(20, 20, 30) : rgb(110, 115, 130), 1, 0, false);
                ren.text(218, y, s, ok ? rgb(255, 255, 255) : rgb(105, 110, 130)); y += 15;
            };
            std::snprintf(b, sizeof b, "%s: %d  (+10%%)", tr("panel.batteries").c_str(), p.inv[BATTERY]); line("b", b, p.inv[BATTERY] > 0 && t.hp < 100);
            std::snprintf(b, sizeof b, "%s: %d  %s", tr("panel.parachutes").c_str(), p.inv[PARACHUTE], tr(t.chute ? "panel.deployed" : "panel.passive").c_str()); line("p", b, p.inv[PARACHUTE] > 0);
            std::snprintf(b, sizeof b, "%s: %d", tr("panel.threshold").c_str(), t.chuteThreshold); line("v", b, p.inv[PARACHUTE] > 0);
            std::snprintf(b, sizeof b, "%s: %d%%  %s: %s %d%%", tr("panel.energy").c_str(), int(t.hp), tr("panel.shield").c_str(), t.shieldType >= 0 ? locItemName(t.shieldType).c_str() : tr("common.none").c_str(), t.shieldType >= 0 ? int(100 * t.shieldEnergy / shieldStrength(t.shieldType)) : 0); line("e", b, true);
            std::snprintf(b, sizeof b, "%s: %s", tr("panel.select_shield").c_str(), t.selShield >= 0 ? locItemName(t.selShield).c_str() : tr("common.none").c_str()); line("s", b, true);
            std::snprintf(b, sizeof b, "%s: %d %s", tr("panel.triggers").c_str(), p.inv[CONTACT_TRIGGER], t.trigger ? tr("panel.armed").c_str() : ""); line("-", b, p.inv[CONTACT_TRIGGER] > 0);
            std::snprintf(b, sizeof b, "%s: %s", tr("panel.guidance").c_str(), t.guidance >= 0 ? locItemName(t.guidance).c_str() : tr("common.none").c_str()); line("g", b, true);
            std::snprintf(b, sizeof b, "%s: %d", tr("panel.fuel").c_str(), t.fuel); line("f", b, t.fuel > 0);
            ren.text(320, 252, tr("panel.close"), rgb(155, 170, 210), 1, 1);
            return;
        }
        if (o == Overlay::Inventory) {
            std::vector<int> owned;
            for (int i = 0; i < NUM_ITEMS; i++) if (i == BABY_MISSILE || p.inv[i] > 0) owned.push_back(i);
            int n = int(owned.size()), vis = std::min(n, 16), sc = std::clamp(invSel - vis + 1, 0, std::max(0, n - vis));
            drawPanel(190, 56, 260, vis * 14 + 44);
            drawCardHeader(ren, 190, 56, 260, tr("inventory.title"));
            for (int r = 0; r < vis; r++) { int i = sc + r; int id = owned[i]; float y = 86 + r * 14;
                if (i == invSel) {
                    ren.roundRect(198, y - 2, 244, 12, 2.0f, rgb(58, 84, 185), 0.88f);
                    ren.rect(198, y - 2, 2.0f, 12, rgb(255, 210, 100), 0.95f);
                }
                ren.text(206, y, locItemName(id), rgb(255, 255, 255));
                ren.text(434, y, id == BABY_MISSILE ? "99" : std::to_string(p.inv[id]), rgb(125, 255, 145), 1, 2); }
        }
    }
}

void App::draw() {
    ren.beginText();
    ren.setTextWeight(Typeface::Regular);   // menus and dialogs; the playfield and HUD switch to Light
    ren.hudTextScale = fontFactor(cfg.s.hudFont);
    ren.tankTextScale = fontFactor(cfg.s.tankFont);
    const float menuScale = fontFactor(cfg.s.menuFont);
    ren.textScale = screen == Screen::Title ? 1.0f : menuScale;   // the splash logo is not menu text
    switch (screen) {
    case Screen::Title: drawTitle(); break;
    case Screen::Menu:
        ren.drawBackdrop(rgb(18, 10, 38), rgb(158, 72, 30));
        ren.roundRect(130, 10, 380, 30, 5.0f, rgb(12, 8, 26), 0.52f);
        ren.text(FIELD_W / 2.0f, 16, tr("title.main"), rgb(255, 210, 100), 3, 1);
        ren.line(146, 44, 494, 44, rgb(255, 190, 90), 0.7f, 0.45f);
        drawMenu(menu, FIELD_W / 2.0f, menuTop());
        if (overlay == Overlay::Rebind || overlay == Overlay::Help) drawPlayOverlays();
        break;
    case Screen::Shop: drawShop(); break;
    case Screen::Play: case Screen::RoundEnd: case Screen::GameEnd:
        ren.textScale = 1.0f;   // damage and talk bubbles are not part of any size group
        ren.drawScene(game, 1.0f / 60);
        {   // labels also keep clear of the toast drawn by drawPlayOverlays()
            std::vector<Box> blocked;
            ren.textScale = ren.hudTextScale;
            if (toastT > 0 && overlay == Overlay::None) { float tw = float(ren.textW(toast)); blocked.push_back({320 - tw / 2 - 10, 54, tw + 20, 15}); }
            ren.drawHud(game, hoverTank, blocked);
        }
        ren.setTextWeight(Typeface::Regular);
        ren.textScale = menuScale;
        drawPlayOverlays();
        if (screen == Screen::RoundEnd) drawRoundEnd(false);
        if (screen == Screen::GameEnd) drawRoundEnd(true);
        break;
    }
    // Smooth visual transitions between screens and overlays (purely cosmetic).
    float veil = std::max(screenFade * 0.65f, overlayFade * 0.38f);
    if (veil > 0.001f) {
        ren.rect(0, 0, FIELD_W, FIELD_H, rgb(8, 10, 22), veil);
        float sweepX = (1.0f - std::min(screenFade, 1.0f)) * (FIELD_W + 60.0f) - 30.0f;
        ren.rect(sweepX, 0, 18.0f, FIELD_H, rgb(255, 210, 130), 0.16f * screenFade);
    }
    drawTooltip();
}

} // namespace se
