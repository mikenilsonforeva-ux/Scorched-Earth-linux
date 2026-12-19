#include "app.h"
#include "../core/i18n.h"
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


static const char* kNames[] = {"Sprig", "Blaster", "Tank Girl", "Ironside", "Rusty", "Boomer", "Dusty", "Viper", "Gizmo", "Atlas"};

App::App(const std::string& assetDir, const std::string& configPath, uint64_t seed) : game(seed), cfgPath(configPath) {
    if (!cfgPath.empty()) cfg.load(cfgPath);
    game.assetDir = assetDir;
    // localization (external files: assets/lang/en.txt, ru.txt)
    std::string lang = cfg.s.language.empty() ? "en" : cfg.s.language;
    if (!i18n.load(game.assetDir + "/lang/" + lang + ".txt")) {
        i18n.load(game.assetDir + "/lang/en.txt");
        cfg.s.language = "en";
    } else {
        cfg.s.language = lang;
    }
    setI18n(&i18n);
    ren.setPresentation(cfg.s.gfx, cfg.s.resolution, cfg.s.fontQuality, cfg.s.tankDetail, cfg.s.terrainDetail);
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

// ------------------------------------------------------------------ menus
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
        m.items = {floatItem(tr("menu.new_game.interest"), s.interest, 0, 0.3f, 0.01f), intItem(tr("menu.new_game.initial_cash"), s.initialCash, 0, 1000000, 25000),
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
        m.items = {{tr("menu.video.mode"), [this] { return tr(cfg.s.gfx == GfxMode::Classic ? "menu.video.classic" : "menu.video.enhanced"); },
                    [this](int) {
                        cfg.s.gfx = (cfg.s.gfx == GfxMode::Classic) ? GfxMode::Enhanced : GfxMode::Classic;
                        ren.setPresentation(cfg.s.gfx, cfg.s.resolution, cfg.s.fontQuality, cfg.s.tankDetail, cfg.s.terrainDetail);
                        videoChanged = true;
                    }, nullptr},
                   {tr("menu.video.resolution"), [this] { return tr(cfg.s.resolution == ScreenRes::FHD1080 ? "menu.video.res.fhd" : "menu.video.res.hd"); },
                    [this](int) {
                        cfg.s.resolution = (cfg.s.resolution == ScreenRes::HD720) ? ScreenRes::FHD1080 : ScreenRes::HD720;
                        ren.setPresentation(cfg.s.gfx, cfg.s.resolution, cfg.s.fontQuality, cfg.s.tankDetail, cfg.s.terrainDetail);
                        videoChanged = true;
                    }, nullptr},
                   {tr("menu.video.font"), [this] { return tr(cfg.s.fontQuality == FontQuality::Smooth ? "menu.video.font.smooth" : "menu.video.font.standard"); },
                    [this](int) {
                        cfg.s.fontQuality = (cfg.s.fontQuality == FontQuality::Standard) ? FontQuality::Smooth : FontQuality::Standard;
                        ren.setPresentation(cfg.s.gfx, cfg.s.resolution, cfg.s.fontQuality, cfg.s.tankDetail, cfg.s.terrainDetail);
                        videoChanged = true;
                    }, nullptr},
                   {tr("menu.video.tank_detail"), [this] { return tr(cfg.s.tankDetail == DetailQuality::High ? "menu.video.detail.high" : "menu.video.detail.standard"); },
                    [this](int) {
                        cfg.s.tankDetail = (cfg.s.tankDetail == DetailQuality::Standard) ? DetailQuality::High : DetailQuality::Standard;
                        ren.setPresentation(cfg.s.gfx, cfg.s.resolution, cfg.s.fontQuality, cfg.s.tankDetail, cfg.s.terrainDetail);
                    }, nullptr},
                   {tr("menu.video.terrain_detail"), [this] { return tr(cfg.s.terrainDetail == DetailQuality::High ? "menu.video.detail.high" : "menu.video.detail.standard"); },
                    [this](int) {
                        cfg.s.terrainDetail = (cfg.s.terrainDetail == DetailQuality::Standard) ? DetailQuality::High : DetailQuality::Standard;
                        ren.setPresentation(cfg.s.gfx, cfg.s.resolution, cfg.s.fontQuality, cfg.s.tankDetail, cfg.s.terrainDetail);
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
            m.items.push_back({actionName(Action(i)), [this, i] { return std::string(keyName(cfg.keys.primary[i])) + "  /  " + keyName(cfg.keys.secondary[i]); },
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
                    [this](int) { cfg.s.gfx = cfg.s.gfx == GfxMode::Classic ? GfxMode::Enhanced : GfxMode::Classic; ren.setPresentation(cfg.s.gfx, cfg.s.resolution, cfg.s.fontQuality, cfg.s.tankDetail, cfg.s.terrainDetail); videoChanged = true; }, nullptr},
                   {tr("menu.audio.music"), [this] { return std::to_string(cfg.s.musicVol); }, [this](int d) { cfg.s.musicVol = std::clamp(cfg.s.musicVol + d * 10, 0, 100); audio.setVolumes(cfg.s.musicVol, cfg.s.sfxVol); }, nullptr},
                   {tr("menu.audio.sfx"), [this] { return std::to_string(cfg.s.sfxVol); }, [this](int d) { cfg.s.sfxVol = std::clamp(cfg.s.sfxVol + d * 10, 0, 100); audio.setVolumes(cfg.s.musicVol, cfg.s.sfxVol); }, nullptr},
                   actionItem(tr("menu.system.quit_title"), [this] { overlay = Overlay::None; screen = Screen::Menu; game.state = State::Idle; openMenu(MenuId::Main); })};
        break;
    default: break;
    }
    return m;
}

void App::openMenu(MenuId id) {
    menuId = id; menu = build(id); screen = Screen::Menu;
    if (id == MenuId::System) screen = Screen::Play;
}

void App::back() {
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
    if (!cfgPath.empty()) cfg.save(cfgPath);
    Settings s = cfg.s;
    s.numPlayers = std::clamp(s.numPlayers, 2, 10);
    if (int(setup.size()) < s.numPlayers) setup.resize(s.numPlayers);
    std::vector<Player> pl(setup.begin(), setup.begin() + s.numPlayers);
    for (int i = 0; i < s.numPlayers; i++) { pl[i].team = s.teams == Teams::None ? i : i % 2; }
    // triple-turret icon is reserved for computer players; give it to the last computer
    for (int i = s.numPlayers - 1; i > 0; i--) if (pl[i].ai != AiType::Human) { pl[i].icon = 9; break; }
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
    shopPlayer = shopQueue.front(); shopSel = 0; shopScroll = 0;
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
        else if (k == Key::T) game.toggleTrigger();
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

void App::menuClick(float, float y, int button) {
    float top = screen == Screen::Menu ? 140.0f : 70.0f;
    int n = int(menu.items.size());
    int row = int((y - top) / 15);
    int vis = std::min(n, 16);
    if (row < 0 || row >= vis) return;
    int idx = menu.scroll + row;
    if (idx >= n) return;
    menu.sel = idx;
    MenuItem& it = menu.items[idx];
    if (button == 3 && it.change) it.change(-1);
    else if (it.activate) it.activate();
    else if (it.change) it.change(+1);
    audio.trigger(Snd::Click, 0, 0.3f);
}

void App::event(const InputEvent& e) {
    if (e.type == InputEvent::KeyDown && e.key != Key::None) down[size_t(e.key)] = true;
    if (e.type == InputEvent::KeyUp && e.key != Key::None) { down[size_t(e.key)] = false; return; }
    if (e.type == InputEvent::MouseMove) { mx = e.x; my = e.y; if (screen == Screen::Menu) { int row = int((e.y - 140) / 15); if (row >= 0 && row < std::min(int(menu.items.size()), 16)) menu.sel = menu.scroll + row; } return; }
    if (e.type == InputEvent::Text) {
        if (editName >= 0 && setup[editName].name.size() < 14 && e.ch >= 32 && e.ch < 127) setup[editName].name.push_back(e.ch);
        return;
    }
    switch (screen) {
    case Screen::Title:
        if (e.type == InputEvent::KeyDown || e.type == InputEvent::MouseDown) openMenu(MenuId::Main);
        break;
    case Screen::Menu:
        if (overlay == Overlay::Rebind) { InputEvent k = e; if (e.type == InputEvent::KeyDown) playKey(k); break; }
        if (e.type == InputEvent::KeyDown) menuKey(e.key);
        else if (e.type == InputEvent::MouseDown) menuClick(e.x, e.y, e.button);
        else if (e.type == InputEvent::Wheel) menuKey(e.wheel > 0 ? Key::Up : Key::Down);
        break;
    case Screen::Shop:
        if (e.type == InputEvent::KeyDown) shopKey(e.key);
        else if (e.type == InputEvent::MouseDown) {
            if (shopPlayer < 0 || shopPlayer >= int(game.players.size())) { nextShopper(); break; }
            int row = int((e.y - 52) / 15) + shopScroll; auto list = shopList();
            if (e.x < 460 && e.y > 52 && row >= 0 && row < int(list.size())) {
                shopSel = row;
                if (e.button == 3) game.sell(shopPlayer, list[row], 1);
                else {
                    int id = list[row];
                    if (!game.canBuy(shopPlayer, id)) { say(game.players[shopPlayer].money < game.unitPrice(id) ? tr("shop.not_enough") : tr("shop.unavailable")); audio.trigger(Snd::Error, 0, 0.5f); }
                    else game.buy(shopPlayer, id);
                }
            }
            else if (e.y > FIELD_H - 40 && e.x > 500) nextShopper();
            else if (e.y < 40 && e.x > 400) { shopGroup ^= 1; shopSel = 0; shopScroll = 0; }
        } else if (e.type == InputEvent::Wheel) shopKey(e.wheel > 0 ? Key::Up : Key::Down);
        break;
    case Screen::Play:
        if (e.type == InputEvent::KeyDown) playKey(e);
        else playMouse(e);
        break;
    case Screen::RoundEnd:
        if ((e.type == InputEvent::KeyDown && (e.key == Key::Enter || e.key == Key::Space || e.key == Key::Escape)) || e.type == InputEvent::MouseDown) afterRound();
        break;
    case Screen::GameEnd:
        if ((e.type == InputEvent::KeyDown && (e.key == Key::Enter || e.key == Key::Space || e.key == Key::Escape)) || e.type == InputEvent::MouseDown) { game.state = State::Idle; openMenu(MenuId::Main); }
        break;
    }
}

void App::sync() {
    for (const SoundEvent& s : game.sounds) audio.trigger(s.id, s.pan, s.vol);
    game.sounds.clear();
}

void App::update(float dt) {
    time += dt; menuT += dt; clickT += dt; toastT -= dt;
    ren.time += 0;   // renderer advances its own clock in drawScene
    if (screen == Screen::Play) {
        game.fast = cfg.s.fastComputers;
        if (overlay != Overlay::System) game.update(dt);
        if (humanTurn()) {
            auto held = [&](Action a) { return down[size_t(cfg.keys.primary[int(a)])] || down[size_t(cfg.keys.secondary[int(a)])]; };
            bool slow = down[size_t(Key::LShift)] || down[size_t(Key::RShift)], alt = down[size_t(Key::LAlt)] || down[size_t(Key::RAlt)];
            float pr = alt ? 0 : (slow ? 25.0f : 160.0f), ar = alt ? 0 : (slow ? 8.0f : 45.0f);
            if (held(Action::PowerUp)) accPower += pr * dt;
            if (held(Action::PowerDown)) accPower -= pr * dt;
            if (held(Action::AngleLeft)) accAngle += ar * dt;
            if (held(Action::AngleRight)) accAngle -= ar * dt;
            int dp = int(accPower), da = int(accAngle);
            if (dp) { game.adjustPower(dp); accPower -= dp; }
            if (da) { game.adjustAngle(da); accAngle -= da; }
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
    ren.rect(x + 3, y + 3, w, h, rgb(0, 0, 0), 0.45f);
    ren.rect(x, y, w, h, rgb(14, 16, 36), 0.94f);
    ren.frame(x, y, w, h, rgb(120, 140, 220));
    ren.frame(x + 2, y + 2, w - 4, h - 4, rgb(50, 60, 110));
}

void App::drawMenu(const Menu& m, float cx, float top) {
    int n = int(m.items.size()), vis = std::min(n, 16);
    Menu& mm = const_cast<Menu&>(m);
    if (mm.sel < mm.scroll) mm.scroll = mm.sel;
    if (mm.sel >= mm.scroll + vis) mm.scroll = mm.sel - vis + 1;
    float w = 330, h = vis * 15 + 36 + (m.hint.empty() ? 0 : 14);
    float x = cx - w / 2;
    drawPanel(x, top - 28, w, h);
    ren.text(cx, top - 20, m.title, rgb(255, 210, 90), 1, 1);
    for (int r = 0; r < vis; r++) {
        int i = mm.scroll + r;
        const MenuItem& it = m.items[i];
        float y = top + r * 15;
        bool sel = i == m.sel;
        if (sel) ren.rect(x + 6, y - 2, w - 12, 13, rgb(60, 80, 170), 0.9f);
        ren.text(x + 12, y + 1, it.label, sel ? rgb(255, 255, 255) : rgb(190, 200, 230));
        if (it.value) ren.text(x + w - 12, y + 1, it.value(), sel ? rgb(255, 235, 140) : rgb(150, 220, 150), 1, 2);
    }
    if (!m.hint.empty()) ren.text(cx, top + vis * 15 + 2, m.hint, rgb(140, 150, 190), 1, 1);
}

void App::drawTitle() {
    ren.drawBackdrop(rgb(20, 8, 40), rgb(210, 90, 30));
    const std::string t = tr("title.main");
    float x = FIELD_W / 2.0f, y = 60;
    for (int i = 0; i < 7; i++) {   // flame gradient built from stacked offsets
        float f = i / 6.0f;
        ren.text(x, y + (6 - i) * 0.0f, t, mix(rgb(255, 240, 120), rgb(200, 30, 0), f), 5, 1, i == 0);
    }
    ren.text(x, y + 52, tr("title.subtitle"), rgb(255, 220, 170), 2, 1);
    if (int(time * 2) % 2 == 0) ren.text(x, 250, tr("title.press_key"), rgb(255, 255, 255), 1, 1);
    ren.text(x, FIELD_H - 24.0f, tr("title.based"), rgb(200, 190, 210), 1, 1);
    ren.text(x, FIELD_H - 12.0f, tr("title.data"), rgb(160, 150, 175), 1, 1);
}

void App::drawShop() {
    ren.drawBackdrop(rgb(20, 24, 50), rgb(60, 40, 40));
    // Defensive guard: shopping can be opened before round tanks are created (New Game -> shopping -> startRound).
    // Never crash UI on transient/invalid state; the actual flow is fixed in beginShopping/startNewGame.
    if (shopPlayer < 0 || shopPlayer >= int(game.players.size())) {
        drawPanel(20, 14, 600, 332);
        ren.text(320, 170, tr("shop.unavailable"), rgb(255, 160, 160), 2, 1);
        ren.text(320, 194, tr("common.press_enter"), rgb(220, 220, 220), 1, 1);
        return;
    }
    Player& p = game.players[shopPlayer];
    drawPanel(20, 14, 600, 332);
    ren.text(34, 24, p.name + " - " + tr("shop.buying"), p.color, 2);
    ren.text(606, 28, "$" + std::to_string(p.money), rgb(120, 255, 120), 2, 2);
    ren.text(34, 42, (shopGroup == 0 ? tr("shop.group.weapons") : tr("shop.group.items")) + "      " + tr("shop.round") + " " + std::to_string(game.round + 1) + "/" + std::to_string(game.set.rounds), rgb(200, 210, 240));
    auto list = shopList();
    shopSel = std::clamp(shopSel, 0, std::max(0, int(list.size()) - 1));
    if (shopSel < shopScroll) shopScroll = shopSel;
    if (shopSel >= shopScroll + 14) shopScroll = shopSel - 13;
    for (int r = 0; r < 14; r++) {
        int i = shopScroll + r; if (i >= int(list.size())) break;
        int id = list[i]; float y = 54 + r * 15;
        bool aff = game.canBuy(shopPlayer, id), sel = i == shopSel;
        if (sel) ren.rect(28, y - 2, 440, 13, rgb(60, 80, 170), 0.9f);
        uint32_t col = aff ? rgb(255, 255, 255) : rgb(120, 120, 140);
        ren.text(36, y + 1, locItemName(id), col);
        ren.text(300, y + 1, "$" + std::to_string(game.unitPrice(id)) + "/" + std::to_string(item(id).bundle), aff ? rgb(255, 235, 140) : rgb(110, 100, 80), 1, 2);
        ren.text(380, y + 1, item(id).radius ? "r" + std::to_string(item(id).radius) : "", rgb(150, 190, 230), 1, 2);
        ren.text(460, y + 1, p.inv[id] ? "x" + std::to_string(p.inv[id]) : "", rgb(120, 255, 120), 1, 2);
    }
    if (!list.empty()) {
        int id = list[std::clamp(shopSel, 0, int(list.size()) - 1)];
        ren.text(480, 60, locItemName(id), rgb(255, 210, 90));
        ren.text(480, 76, tr("shop.cost") + " $" + std::to_string(game.unitPrice(id)) + " " + tr("shop.per") + " " + std::to_string(item(id).bundle), rgb(200, 200, 220));
        if (item(id).radius) ren.text(480, 88, tr("shop.blast_radius") + " " + std::to_string(item(id).radius), rgb(200, 200, 220));
        ren.text(480, 100, tr("shop.arms_level") + " " + std::to_string(item(id).arms), rgb(200, 200, 220));
        ren.text(480, 112, tr("shop.sells_for") + " $" + std::to_string(game.sellOffer(shopPlayer, id)) + " " + tr("shop.each"), rgb(200, 200, 220));
        // Tanks are created by startRound() after shopping; only show tank HP/shield when a matching tank exists.
        if (shopPlayer < int(game.tanks.size())) {
            const Tank& tk = game.tanks[shopPlayer];
            ren.text(480, 124, std::string(tr("hud.hp")) + ": " + std::to_string(int(tk.hp)) + "%  " + tr("hud.shield") + ": " + (tk.shieldType >= 0 ? locItemName(tk.shieldType) : tr("common.none")), rgb(200, 220, 200));
        }
        if (!game.canBuy(shopPlayer, id)) ren.text(480, 140, tr(p.money < game.unitPrice(id) ? "shop.not_enough" : "shop.unavailable"), rgb(255, 140, 120));
    }
    ren.text(34, 328, tr("shop.hint"), rgb(150, 160, 200));
    ren.text(606, 328, tr("shop.done"), rgb(255, 255, 255), 1, 2);
}

void App::drawRoundEnd(bool final) {
    ren.rect(0, 0, FIELD_W, FIELD_H, rgb(0, 0, 0), 0.6f);
    drawPanel(150, 40, 340, 280);
    ren.text(320, 52, final ? tr("round.final") : tr("round.complete") + " " + std::to_string(game.round), rgb(255, 210, 90), 2, 1);
    ren.text(320, 78, game.log, rgb(200, 220, 255), 1, 1);
    ren.text(170, 98, "#  " + tr("round.player"), rgb(150, 160, 200)); ren.text(380, 98, tr("round.wins"), rgb(150, 160, 200), 1, 2); ren.text(470, 98, tr("round.cash"), rgb(150, 160, 200), 1, 2);
    auto r = game.ranking();
    for (size_t i = 0; i < r.size(); i++) {
        const Player& p = game.players[r[i]]; float y = 112 + i * 16;
        ren.text(170, y, std::to_string(i + 1) + ".", rgb(200, 200, 200)); ren.text(190, y, p.name, p.color);
        ren.text(380, y, std::to_string(p.wins), rgb(255, 255, 255), 1, 2);
        ren.text(470, y, "$" + std::to_string(game.set.scoring == Scoring::Greedy ? game.netWorth(r[i]) : p.money), rgb(120, 255, 120), 1, 2);
    }
    ren.text(320, 300, tr("common.press_enter"), rgb(255, 255, 255), 1, 1);
}

void App::drawPlayOverlays() {
    Overlay o = overlay;
    if (o == Overlay::None) {
        if (toastT > 0) ren.text(FIELD_W / 2.0f, 60, toast, rgb(255, 120, 120), 1, 1);
        return;
    }
    const Tank& t = game.tanks[std::max(0, game.current)];
    const Player& p = game.players[std::max(0, game.current)];
    if (o == Overlay::System) { drawMenu(menu, FIELD_W / 2.0f, 90); return; }
    if (o == Overlay::Target) { drawPanel(230, 150, 180, 30); ren.text(320, 161, tr("target.hint"), rgb(255, 255, 255), 1, 1); return; }
    if (o == Overlay::Battery) { drawPanel(215, 140, 210, 50); ren.text(320, 150, tr("battery.hint"), rgb(255, 255, 255), 1, 1);
        for (int i = 0; i < 9; i++) { ren.rect(240 + i * 18, 166, 14, 14, i < std::min(9, p.inv[BATTERY]) ? rgb(120, 255, 120) : rgb(60, 60, 70)); }
        return; }
    if (o == Overlay::Retreat) { drawPanel(230, 150, 180, 40); ren.text(320, 158, tr("retreat.confirm"), rgb(255, 255, 255), 1, 1); ren.text(320, 172, tr("retreat.gnat"), rgb(160, 170, 200), 1, 1); return; }
    if (o == Overlay::Move) { drawPanel(200, 300, 240, 32); ren.text(320, 308, tr("move.fuel") + ": " + std::to_string(t.fuel) + "   <- ->  " + tr("move.move") + "   Esc " + tr("common.done"), rgb(255, 255, 255), 1, 1); return; }
    if (o == Overlay::Rebind) { drawPanel(190, 150, 260, 40); ren.text(320, 160, std::string("Press a key for ") + actionName(Action(std::max(0, rebindAction))), rgb(255, 255, 255), 1, 1); ren.text(320, 174, tr("rebind.cancel"), rgb(150, 160, 200), 1, 1); return; }
    if (o == Overlay::Info) { drawPanel(200, 110, 240, 100);
        ren.text(320, 120, tr("status.title"), rgb(255, 210, 90), 1, 1);
        ren.text(212, 140, tr("status.walls") + ": " + locWallsName(game.roundWalls), wallsColor(game.roundWalls));
        ren.text(212, 154, tr("status.rounds_left") + ": " + std::to_string(game.set.rounds - game.round), rgb(255, 255, 255));
        ren.text(212, 168, tr("status.sky") + ": " + locSkyName(game.roundSky), rgb(255, 255, 255));
        ren.text(212, 182, tr("status.gravity") + " " + std::to_string(game.set.gravity).substr(0, 4) + "  " + tr("status.viscosity") + " " + std::to_string(game.set.airViscosity), rgb(255, 255, 255)); return; }
    if (o == Overlay::TankInfo && infoTank >= 0) { const Tank& k = game.tanks[infoTank]; drawPanel(220, 110, 200, 90);
        ren.text(320, 120, game.players[infoTank].name, game.players[infoTank].color, 1, 1);
        ren.text(232, 138, tr("tankinfo.type") + ": " + locAiName(game.players[infoTank].ai), rgb(255, 255, 255));
        ren.text(232, 152, tr("tankinfo.energy") + ": " + std::to_string(int(k.hp)) + "%", rgb(255, 255, 255));
        ren.text(232, 166, tr("tankinfo.wins") + ": " + std::to_string(game.players[infoTank].wins), rgb(255, 255, 255));
        ren.text(232, 180, tr("tankinfo.cash") + ": $" + std::to_string(game.players[infoTank].money), rgb(120, 255, 120)); return; }
    if (o == Overlay::Panel) {
        drawPanel(190, 80, 260, 190);
        ren.text(320, 90, tr("panel.title"), rgb(255, 210, 90), 1, 1);
        char b[96]; float y = 110; auto line = [&](const char* key, const std::string& s, bool ok) { ren.text(204, y, key, ok ? rgb(255, 235, 140) : rgb(100, 100, 110)); ren.text(224, y, s, ok ? rgb(255, 255, 255) : rgb(100, 100, 110)); y += 15; };
        std::snprintf(b, sizeof b, "%s: %d  (+10%%)", tr("panel.batteries").c_str(), p.inv[BATTERY]); line("b", b, p.inv[BATTERY] > 0 && t.hp < 100);
        std::snprintf(b, sizeof b, "%s: %d  %s", tr("panel.parachutes").c_str(), p.inv[PARACHUTE], tr(t.chute ? "panel.deployed" : "panel.passive").c_str()); line("p", b, p.inv[PARACHUTE] > 0);
        std::snprintf(b, sizeof b, "%s: %d", tr("panel.threshold").c_str(), t.chuteThreshold); line("v", b, p.inv[PARACHUTE] > 0);
        std::snprintf(b, sizeof b, "%s: %d%%  %s: %s %d%%", tr("panel.energy").c_str(), int(t.hp), tr("panel.shield").c_str(), t.shieldType >= 0 ? locItemName(t.shieldType).c_str() : tr("common.none").c_str(), t.shieldType >= 0 ? int(100 * t.shieldEnergy / shieldStrength(t.shieldType)) : 0); line("e", b, true);
        std::snprintf(b, sizeof b, "%s: %s", tr("panel.select_shield").c_str(), t.selShield >= 0 ? locItemName(t.selShield).c_str() : tr("common.none").c_str()); line("s", b, true);
        std::snprintf(b, sizeof b, "%s: %d %s", tr("panel.triggers").c_str(), p.inv[CONTACT_TRIGGER], t.trigger ? tr("panel.armed").c_str() : ""); line("t", b, p.inv[CONTACT_TRIGGER] > 0);
        std::snprintf(b, sizeof b, "%s: %s", tr("panel.guidance").c_str(), t.guidance >= 0 ? locItemName(t.guidance).c_str() : tr("common.none").c_str()); line("g", b, true);
        std::snprintf(b, sizeof b, "%s: %d", tr("panel.fuel").c_str(), t.fuel); line("f", b, t.fuel > 0);
        ren.text(320, 252, tr("panel.close"), rgb(150, 160, 200), 1, 1);
        return;
    }
    if (o == Overlay::Inventory) {
        std::vector<int> owned;
        for (int i = 0; i < NUM_ITEMS; i++) if (i == BABY_MISSILE || p.inv[i] > 0) owned.push_back(i);
        int n = int(owned.size()), vis = std::min(n, 16), sc = std::clamp(invSel - vis + 1, 0, std::max(0, n - vis));
        drawPanel(190, 60, 260, vis * 14 + 40);
        ren.text(320, 70, tr("inventory.title"), rgb(255, 210, 90), 1, 1);
        for (int r = 0; r < vis; r++) { int i = sc + r; int id = owned[i]; float y = 88 + r * 14;
            if (i == invSel) ren.rect(198, y - 2, 244, 12, rgb(60, 80, 170), 0.9f);
            ren.text(206, y, locItemName(id), rgb(255, 255, 255)); ren.text(434, y, id == BABY_MISSILE ? "99" : std::to_string(p.inv[id]), rgb(120, 255, 120), 1, 2); }
    }
}

void App::draw() {
    switch (screen) {
    case Screen::Title: drawTitle(); break;
    case Screen::Menu:
        ren.drawBackdrop(rgb(18, 10, 36), rgb(150, 70, 30));
        ren.text(FIELD_W / 2.0f, 40, tr("title.main"), rgb(255, 200, 80), 4, 1);
        drawMenu(menu, FIELD_W / 2.0f, 140);
        if (overlay == Overlay::Rebind) drawPlayOverlays();
        break;
    case Screen::Shop: drawShop(); break;
    case Screen::Play: case Screen::RoundEnd: case Screen::GameEnd:
        ren.drawScene(game, 1.0f / 60);
        ren.drawHud(game, hoverTank);
        drawPlayOverlays();
        if (screen == Screen::RoundEnd) drawRoundEnd(false);
        if (screen == Screen::GameEnd) drawRoundEnd(true);
        break;
    }
}

} // namespace se
