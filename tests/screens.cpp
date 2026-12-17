// Scripted headless run of the full App (menus, shop, gameplay) that dumps screenshots as PPM.
#include "../src/app/app.h"
#include <cstdio>
#include <filesystem>
using namespace se;

static int screenshotFailures = 0;

static bool shot(App& a, const std::string& dir, const std::string& name) {
    a.draw();
    std::string p = dir + "/" + name + ".ppm";
    FILE* f = std::fopen(p.c_str(), "wb");
    if (!f) { std::perror(p.c_str()); screenshotFailures++; return false; }
    if (std::fprintf(f, "P6\n%d %d\n255\n", a.ren.W, a.ren.H) < 0) { std::fclose(f); screenshotFailures++; return false; }
    for (int i = 0; i < a.ren.W * a.ren.H; i++) { uint32_t c = a.ren.px[i]; unsigned char b[3] = {(unsigned char)cr(c), (unsigned char)cg(c), (unsigned char)cb(c)}; if (std::fwrite(b, 1, 3, f) != 3) { std::fclose(f); screenshotFailures++; return false; } }
    const bool ok = std::ferror(f) == 0;
    if (std::fclose(f) != 0 || !ok) { screenshotFailures++; return false; }
    return true;
}
static void key(App& a, Key k) { InputEvent e; e.type = InputEvent::KeyDown; e.key = k; a.event(e); InputEvent u = e; u.type = InputEvent::KeyUp; a.event(u); }
static bool humanTurn(const App& a) { return a.game.current >= 0 && static_cast<size_t>(a.game.current) < a.game.players.size() && a.game.state == State::Aiming && a.game.players[a.game.current].ai == AiType::Human; }
static void run(App& a, float sec) { for (float t = 0; t < sec; t += 1 / 60.0f) a.update(1 / 60.0f); }

int main(int argc, char** argv) {
    std::string assets = argc > 1 ? argv[1] : "assets", out = argc > 2 ? argv[2] : "/tmp";
    GfxMode mode = argc > 3 && std::string(argv[3]) == "classic" ? GfxMode::Classic : GfxMode::Enhanced;
    std::string tag = mode == GfxMode::Classic ? "c_" : "e_";
    std::error_code ec;
    std::filesystem::create_directories(out, ec);
    if (ec) { std::fprintf(stderr, "cannot create screenshot directory %s: %s\n", out.c_str(), ec.message().c_str()); return 2; }
    App a(assets, "", 4242);
    a.cfg.s.gfx = mode; a.ren.setMode(mode);
    a.cfg.s.initialCash = 300000; a.cfg.s.numPlayers = 5; a.cfg.s.sky = Sky::Sunset; a.cfg.s.percentMountains = 100; a.cfg.s.rounds = 2; a.cfg.s.playOrder = PlayOrder::RoundRobin;
    shot(a, out, tag + "01_title");
    key(a, Key::Enter);
    shot(a, out, tag + "02_menu");
    key(a, Key::Down); key(a, Key::Enter);
    shot(a, out, tag + "03_players");
    key(a, Key::Up);
    key(a, Key::Enter);   // start -> shop for the human
    shot(a, out, tag + "04_shop");
    // buy a few things: Missile, Baby Nuke, Shield...
    for (int i = 0; i < 3; i++) { key(a, Key::Down); }
    key(a, Key::Space); key(a, Key::Down); key(a, Key::Down); key(a, Key::Space);
    key(a, Key::Tab);
    for (int i = 0; i < 6; i++) { key(a, Key::Down); key(a, Key::Space); }
    shot(a, out, tag + "05_shop_misc");
    key(a, Key::Escape);   // done -> play
    run(a, 0.1f);
    shot(a, out, tag + "06_play");
    // wait for the human turn, then fire
    for (int i = 0; i < 4000 && !humanTurn(a); i++) a.update(1 / 60.0f);
    if (!humanTurn(a)) { std::printf("no human turn reached (screen %d state %d current %d)\n", int(a.screen), int(a.game.state), a.game.current); return 1; }
    shot(a, out, tag + "07_aim");
    key(a, Key::T); shot(a, out, tag + "08_panel"); key(a, Key::Escape);
    key(a, Key::I); shot(a, out, tag + "09_inventory"); key(a, Key::Escape);
    if (!humanTurn(a) || static_cast<size_t>(a.game.current) >= a.game.tanks.size()) { std::printf("invalid human turn before firing\\n"); return 1; }
    a.game.tanks[a.game.current].power = 520;
    key(a, Key::Space);
    int n = 0;
    for (int f = 0; f < 600 && n < 4; f++) {
        a.update(1 / 60.0f);
        if (!a.game.effects.empty() && a.game.effects[0].type == Effect::Explosion && a.game.effects[0].age > 0.12f && f % 3 == 0) { shot(a, out, tag + "10_boom" + std::to_string(n++)); f += 12; }
    }
    run(a, 2.0f);
    // let the AIs play for a while, screenshot mid-game
    for (int f = 0; f < 60 * 25; f++) { a.update(1 / 60.0f); if (humanTurn(a)) key(a, Key::Space); }
    shot(a, out, tag + "11_later");
    key(a, Key::F1); shot(a, out, tag + "12_system"); key(a, Key::Escape);
    for (auto& p : a.game.projs) std::printf(" proj item %d mode %d life %d x %.1f y %.1f vx %.1f vy %.1f own %d\n", p.item, int(p.mode), p.life, p.x, p.y, p.vx, p.vy, p.owner);
    if (a.game.current >= 0 && static_cast<size_t>(a.game.current) < a.game.tanks.size()) std::printf("fluids %zu cur %d wpn %d\\n", a.game.fluids.size(), a.game.current, a.game.tanks[a.game.current].weapon);
    else std::printf("fluids %zu cur %d (no active tank)\\n", a.game.fluids.size(), a.game.current);
    std::printf("screen=%d round=%d state=%d alive=%d\n", int(a.screen), a.game.round, int(a.game.state), a.game.aliveCount());
    std::printf("screenshot failures: %d\n", screenshotFailures);
    return screenshotFailures ? 1 : 0;
}
