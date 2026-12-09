// Headless tests for the simulation core (no SDL). Build: see CMakeLists (target core_test).
#include "../src/core/game.h"
#include "../src/core/i18n.h"
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <filesystem>
using namespace se;

static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static std::string assets = "assets";

static Game makeGame(int n, AiType ai, uint64_t seed, Settings s = Settings()) {
    Game g(seed);
    g.assetDir = assets;
    s.numPlayers = n; s.percentMountains = 0; s.randomLand = true; s.initialCash = 0; s.rounds = 3;
    std::vector<Player> pl(n);
    for (int i = 0; i < n; i++) { pl[i].name = "P" + std::to_string(i + 1); pl[i].ai = ai; }
    g.newGame(s, pl);
    g.startRound();
    return g;
}

static int solidCount(const Terrain& t) { int n = 0; for (auto c : t.cell) n += c != 0; return n; }

static void testMtn() {
    std::printf("[mtn] decoding all original .MTN files\n");
    DIR* d = opendir((assets + "/mountains").c_str());
    int n = 0;
    while (auto* e = readdir(d)) {
        std::string f = e->d_name;
        if (f.size() < 5 || f.substr(f.size() - 4) != ".MTN") continue;
        MtnImage m;
        bool ok = m.load(assets + "/mountains/" + f);
        CHECK(ok, "%s", f.c_str());
        if (ok) std::printf("  %-12s %4dx%-4d ok\n", f.c_str(), m.w, m.h);
        n++;
    }
    closedir(d);
    CHECK(n == 10, "found %d", n);
}

static void testTerrainAndTanks() {
    std::printf("[terrain] generation, placement, carving, settling\n");
    for (int seed = 1; seed <= 20; seed++) {
        Game g = makeGame(6, AiType::Moron, seed);
        for (auto& t : g.tanks) {
            CHECK(t.x >= 10 && t.x <= FIELD_W - 10, "tank x");
            CHECK(g.terrain.solid(int(t.x), int(t.y) + 1), "tank sits on ground (seed %d)", seed);
            CHECK(!g.terrain.solid(int(t.x), int(t.y) - 3), "tank not buried");
        }
    }
    Game g = makeGame(2, AiType::Moron, 5);
    int before = solidCount(g.terrain);
    g.terrain.carveCircle(320, g.terrain.surfaceY(320) + 5, 20);
    CHECK(solidCount(g.terrain) < before, "carve removes cells");
    g.terrain.addCircle(320, 100, 15, 0xFF804020);
    int floating = solidCount(g.terrain);
    g.terrain.settleAll();
    CHECK(solidCount(g.terrain) == floating, "settling conserves dirt");
    CHECK(!g.terrain.solid(320, 100), "floating dirt fell");
    // scanned mountain
    Settings s; s.percentMountains = 100;
    Game m(3); m.assetDir = assets; std::vector<Player> pl(2); m.newGame(s, pl); m.startRound();
    CHECK(m.terrain.name != "random", "mountain used: %s", m.terrain.name.c_str());
    std::printf("  scanned terrain: %s\n", m.terrain.name.c_str());
}

static void testBallistics() {
    std::printf("[physics] trajectory, wind, gravity, viscosity\n");
    Game g = makeGame(2, AiType::Human, 9);
    g.wind = 0; g.phys.windAccel = 0;
    g.terrain = Terrain(); // flat empty field with solid floor at bottom
    for (int y = 330; y < FIELD_H; y++) for (int x = 0; x < FIELD_W; x++) g.terrain.cell[y * FIELD_W + x] = 0xFF804020;
    g.roundWalls = Walls::None; g.phys.walls = Walls::None;
    auto L0 = g.predict(20, 329, 45, 600, -1);
    // analytic: v=330 px/s, g=200 -> range = v^2*sin(90)/g (to same height) = 544 px
    CHECK(std::fabs((L0.x - 20) - 544) < 25, "range %f", L0.x - 100);
    g.phys.windAccel = 16;   // wind pushes right
    auto L1 = g.predict(20, 329, 45, 600, -1);
    CHECK(L1.x > L0.x + 10, "wind carries the shot right: %f vs %f", L1.x, L0.x);
    g.phys.windAccel = 0; g.phys.gravity = 400;
    auto L2 = g.predict(20, 329, 45, 600, -1);
    CHECK(L2.x - 20 < (L0.x - 20) * 0.6f, "double gravity halves range");
    g.phys.gravity = 200; g.phys.viscosity = 10;
    auto L3 = g.predict(20, 329, 45, 600, -1);
    CHECK(L3.x < L0.x - 50, "viscous air shortens shots");
    g.phys.viscosity = 0;
    // walls
    g.roundWalls = Walls::Wrap; g.phys.walls = Walls::Wrap;
    auto L4 = g.predict(500, 300, 20, 900, -1);
    CHECK(L4.x >= 0 && L4.x < FIELD_W, "wrap keeps x in range (x=%f)", L4.x);
    g.roundWalls = Walls::Concrete;
    auto L5 = g.predict(500, 300, 20, 900, -1);
    CHECK(L5.x > FIELD_W - 3, "concrete wall stops shot at edge (x=%f)", L5.x);
    g.roundWalls = Walls::Rubber;
    auto L6 = g.predict(500, 300, 10, 700, -1);
    CHECK(L6.x < FIELD_W - 1, "rubber wall bounces back (x=%f)", L6.x);
}

struct Probe { int terrainDelta; float damage; int fluids; };

// Fire a weapon from tank 0 towards tank 1 on a fresh game and report effects.
static Probe fireWeapon(int w, int angle, int power, bool placeEnemyNearImpact, uint64_t seed = 11) {
    Settings s; s.maxWind = 0; s.walls = Walls::None; s.tunneling = true; s.tanksFall = false;
    Game g = makeGame(2, AiType::Human, seed, s);
    g.phys.windAccel = 0; g.wind = 0;
    g.current = 0; g.state = State::Aiming;
    Tank& a = g.tanks[0]; Tank& b = g.tanks[1];
    a.x = 100; b.x = 300;
    for (int i = 0; i < 2; i++) { int sy = 250; g.terrain.flatten(int(g.tanks[i].x) - 20, int(g.tanks[i].x) + 20, sy); g.tanks[i].y = float(sy); }
    g.terrain.flatten(0, FIELD_W - 1, 250);
    g.players[0].inv[w] = 5; g.players[0].inv[BATTERY] = 9;
    a.weapon = w; a.angle = angle; a.power = power; a.hp = 100; b.hp = 100;
    if (!placeEnemyNearImpact) { b.x = 600; g.terrain.flatten(580, 620, 250); b.y = 250; }
    int before = solidCount(g.terrain);
    bool ok = g.fire(FireParams{5, false, 0, 0});
    CHECK(ok, "fire %s", item(w).name);
    g.runUntilIdle();
    CHECK(g.state != State::Projectiles, "shot finished for %s", item(w).name);
    return {solidCount(g.terrain) - before, 100 - b.hp, int(g.fluids.size())};
}

static void testWeapons() {
    std::printf("[weapons] every weapon in the table fires and does what the manual says\n");
    // find the power that lands near x=300 for angle 45 from x=100: range 200 -> v^2/g=200 -> v=200 -> power 364
    int ang = 45, pw = 364;
    struct Row { int w; const char* expect; };
    std::printf("  %-18s %8s %8s\n", "weapon", "dTerrain", "damage");
    for (int w = 0; w < NUM_WEAPONS; w++) {
        Probe p = fireWeapon(w, ang, pw, true);
        std::printf("  %-18s %8d %8.1f\n", item(w).name, p.terrainDelta, p.damage);
        switch (item(w).kind) {
        case WKind::Missile: case WKind::LeapFrog: case WKind::Funky:
            CHECK(p.terrainDelta < 0 || p.damage > 0, "%s must change something", item(w).name); break;
        case WKind::DirtBall: CHECK(p.terrainDelta > 0, "%s must add dirt (%d)", item(w).name, p.terrainDelta); break;
        case WKind::RiotBomb: CHECK(p.terrainDelta < 0 && p.damage == 0, "%s removes dirt, no damage", item(w).name); break;
        case WKind::Tracer: CHECK(p.terrainDelta == 0 && p.damage == 0, "tracer is harmless"); break;
        default: break;
        }
    }
    // specific behaviours
    Probe nuke = fireWeapon(NUKE, ang, pw, true), bm = fireWeapon(BABY_MISSILE, ang, pw, true);
    CHECK(nuke.damage >= bm.damage && nuke.terrainDelta < bm.terrainDelta, "nuke bigger than baby missile");
    Probe napalm = fireWeapon(NAPALM, ang, pw, true);
    CHECK(napalm.damage > 0, "napalm burns the enemy tank (%.1f)", napalm.damage);
    {   Settings s2; Game g = makeGame(2, AiType::Human, 11, s2); g.terrain.flatten(0, FIELD_W - 1, 250); g.tanks[0].y = g.tanks[1].y = 250; g.current = 0; g.state = State::Aiming;
        g.players[0].inv[LIQUID_DIRT] = 2; g.tanks[0].weapon = LIQUID_DIRT; g.tanks[0].angle = 45; g.tanks[0].power = 300; g.fire(); g.runUntilIdle(400000);
        std::printf("  liquid dirt: state=%d fluids=%zu projs=%zu\n", int(g.state), g.fluids.size(), g.projs.size()); }
    Probe dc = fireWeapon(DIRT_CHARGE, 0, 300, false);
    CHECK(dc.terrainDelta > 100, "dirt charge adds a wedge of dirt (%d)", dc.terrainDelta);
    Probe rc = fireWeapon(RIOT_BLAST, 20, 300, false);
    CHECK(rc.terrainDelta == 0 || rc.terrainDelta < 0, "riot blast only removes");
    Probe lz = fireWeapon(LASER, 0, 100, false);   // angle 0 along ground toward the enemy at x=600
    CHECK(lz.damage > 0, "laser hits along the line (%.1f)", lz.damage);
    Probe pl = fireWeapon(PLASMA_BLAST, 90, 100, true);
    CHECK(pl.damage == 0, "plasma radius too small at range 200");
}

static void testShields() {
    std::printf("[defense] shields, parachutes, falling\n");
    Settings s; s.maxWind = 0;
    auto run = [&](int shield) {
        Game g = makeGame(2, AiType::Human, 21, s);
        g.terrain.flatten(0, FIELD_W - 1, 250);
        for (int i = 0; i < 2; i++) { g.tanks[i].y = 250; }
        g.tanks[0].x = 100; g.tanks[1].x = 300;
        g.current = 0; g.state = State::Aiming; g.phys.windAccel = 0;
        if (shield >= 0) { g.tanks[1].shieldType = shield; g.tanks[1].shieldEnergy = float(shieldStrength(shield)); }
        g.players[0].inv[NUKE] = 1; g.tanks[0].weapon = NUKE; g.tanks[0].angle = 45; g.tanks[0].power = 364;
        g.fire(); g.runUntilIdle();
        return 100 - g.tanks[1].hp;
    };
    float none = run(-1), sh = run(SHIELD), hv = run(HEAVY_SHIELD);
    std::printf("  nuke damage: none=%.1f shield=%.1f heavy=%.1f\n", none, sh, hv);
    CHECK(none > 0, "nuke hurts");
    CHECK(sh <= none && hv <= sh, "stronger shields absorb more");
    // falling damage and parachute
    for (int chute = 0; chute < 2; chute++) {
        Game g = makeGame(2, AiType::Human, 22, s);
        g.terrain.flatten(0, FIELD_W - 1, 300);
        g.tanks[0].x = 100; g.tanks[0].y = 200; g.tanks[1].x = 400; g.tanks[1].y = 300;
        g.players[0].inv[PARACHUTE] = chute; g.tanks[0].chute = true;
        g.state = State::Settling; g.current = 0;
        for (int i = 0; i < 4000 && g.state == State::Settling; i++) g.tick();
        float hp = g.tanks[0].hp;
        std::printf("  fall 100px chute=%d -> hp %.1f\n", chute, hp);
        if (chute) CHECK(hp == 100 && g.players[0].inv[PARACHUTE] == 0, "parachute prevents damage and is used up");
        else CHECK(hp < 100, "falling hurts");
    }
}

static void testEconomy() {
    std::printf("[economy] buying/selling/99 cap/arms level\n");
    Game g = makeGame(2, AiType::Human, 30);
    g.players[0].money = 100000;
    CHECK(g.buy(0, MISSILE) && g.players[0].inv[MISSILE] == 5 && g.players[0].money == 100000 - 1875, "bundle of 5 for $1,875");
    g.players[0].inv[MIRV] = 98; long m = g.players[0].money;
    CHECK(g.buy(0, MIRV) && g.players[0].inv[MIRV] == 99, "99 cap");
    CHECK(m - g.players[0].money == 10000 * 12 / 10 / 3, "20%% markup on partial bundle (paid %ld)", m - g.players[0].money);
    CHECK(!g.buy(0, MIRV), "cannot exceed 99");
    g.set.armsLevel = 0;
    CHECK(!g.itemAvailable(NUKE) && g.itemAvailable(MISSILE), "arms level filters items");
    g.set.armsLevel = 4;
    int offer = g.sellOffer(0, MISSILE);
    CHECK(offer > 0 && offer < 1875 / 5, "dealer pays less than the buy price (%d)", offer);
    g.players[0].money = 100;
    CHECK(!g.buy(0, NUKE), "cannot buy without money");
    g.players[0].money = 100000;
    g.set.freeMarket = true; g.marketDemand[MISSILE] = 40; g.startRound();
    CHECK(g.unitPrice(MISSILE) > 1875, "free market raises price with demand (%d)", g.unitPrice(MISSILE));
}

static void testConfig() {
    std::printf("[config] save/load round trip + key bindings\n");
    Config c;
    c.s.gravity = 0.45f; c.s.walls = Walls::Rubber; c.s.musicVol = 12; c.s.gfx = GfxMode::Classic;
    c.keys.primary[int(Action::Fire)] = Key::F; c.keys.secondary[int(Action::Fire)] = Key::None;
    CHECK(c.save("/tmp/se_test.cfg"), "save");
    Config d; CHECK(d.load("/tmp/se_test.cfg"), "load");
    CHECK(std::fabs(d.s.gravity - 0.45f) < 1e-4 && d.s.walls == Walls::Rubber && d.s.musicVol == 12 && d.s.gfx == GfxMode::Classic, "settings round-trip");
    CHECK(d.keys.matches(Action::Fire, Key::F) && !d.keys.matches(Action::Fire, Key::Space), "rebinding persists");
}

// Full AI-vs-AI games: they must finish, and better AIs must win more often.
static void testAiGames() {
    std::printf("[ai] full games, skill ordering\n");
    AiType types[] = {AiType::Moron, AiType::Shooter, AiType::Tosser, AiType::Spoiler, AiType::Cyborg};
    int wins[5] = {0}; int rounds = 0; int totalTurns = 0;
    for (int seed = 1; seed <= 10; seed++) {
        Settings s; s.numPlayers = 5; s.rounds = 1; s.initialCash = 100000; s.percentMountains = seed % 3 == 0 ? 100 : 0; s.maxWind = 150; s.walls = Walls::Wrap;
        Game g(seed * 7919); g.assetDir = assets;
        std::vector<Player> pl(5);
        for (int i = 0; i < 5; i++) { pl[i].name = aiName(types[i]); pl[i].ai = types[i]; }
        g.newGame(s, pl); for (int i = 0; i < 5; i++) g.aiBuy(i); g.startRound();
        int guard = 0;
        while (g.state != State::RoundOver && guard++ < 400) {
            if (g.state == State::Aiming) g.aiAct();
            g.runUntilIdle();
        }
        CHECK(g.state == State::RoundOver, "round finished (seed %d, guard %d)", seed, guard);
        if (g.state != State::RoundOver) std::printf("    state %d current %d alive %d projs %zu fluids %zu settleTicks?\n", int(g.state), g.current, g.aliveCount(), g.projs.size(), g.fluids.size());
        if (g.state != State::RoundOver) for (size_t i = 0; i < g.tanks.size(); i++) if (g.tanks[i].alive) std::printf("    alive %s hp %.0f x %.0f y %.0f wpn %d shield %.0f\n", aiName(g.players[i].ai), g.tanks[i].hp, g.tanks[i].x, g.tanks[i].y, g.tanks[i].weapon, g.tanks[i].shieldEnergy);
        if (g.state == State::RoundOver) { rounds++; totalTurns += g.turnCount; if (g.lastRoundWinner >= 0) wins[g.lastRoundWinner]++; }
    }
    for (int i = 0; i < 5; i++) std::printf("  %-10s wins %d / %d\n", aiName(types[i]), wins[i], rounds);
    std::printf("  average turns per round: %.1f\n", rounds ? double(totalTurns) / rounds : 0.0);
    CHECK(wins[3] + wins[4] > wins[0] + wins[1], "Spoiler+Cyborg beat Moron+Shooter");
    CHECK(wins[0] < rounds / 4, "Moron rarely wins");
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) assets = argv[1];
    testMtn(); testTerrainAndTanks(); testBallistics(); testWeapons(); testShields(); testEconomy(); testConfig(); testAiGames();
    // 6. save/load roundtrip + failure handling
    {
        Game sg(123); sg.assetDir = assets;
        Settings ss; ss.numPlayers = 3; ss.initialCash = 50000; ss.rounds = 5; ss.percentMountains = 0; ss.randomLand = true;
        ss.freeMarket = true; ss.teams = Teams::Standard; ss.walls = Walls::Wrap; ss.sky = Sky::Stormy; ss.playOrder = PlayOrder::RoundRobin;
        std::vector<Player> pl(3);
        pl[0].name = "Human"; pl[0].ai = AiType::Human;
        pl[1].name = "CPU1"; pl[1].ai = AiType::Spoiler;
        pl[2].name = "CPU2"; pl[2].ai = AiType::Cyborg;
        sg.newGame(ss, pl); sg.startRound();
        sg.tanks[0].hp = 77; sg.tanks[0].angle = 33; sg.tanks[0].power = 654; sg.tanks[0].weapon = BABY_NUKE; sg.tanks[0].shieldType = SHIELD; sg.tanks[0].shieldEnergy = 12.5f;
        sg.tanks[1].alive = false; sg.tanks[1].hp = 0;
        sg.players[0].money = 12345; sg.players[0].inv[MISSILE] = 7; sg.players[0].inv[BABY_NUKE] = 2; sg.players[0].score = 999; sg.players[0].wins = 2; sg.players[0].autoDefense = true;
        sg.marketPrice[MISSILE] = 2222; sg.marketDemand[MISSILE] = 9;
        sg.wind = 55; sg.turnCount = 7; sg.lastRoundWinner = 0;
        std::string p = "/tmp/opencode/scorch_core_save_test.txt";
        bool saved = sg.save(p);
        CHECK(saved, "save succeeds");
        Game lg(9); lg.assetDir = assets;
        bool loaded = lg.load(p);
        CHECK(loaded, "load succeeds");
        CHECK(lg.round == sg.round, "load preserves round");
        CHECK(lg.current == sg.current, "load preserves current");
        CHECK(lg.wind == sg.wind, "load preserves wind");
        CHECK(lg.turnCount == sg.turnCount, "load preserves turnCount");
        CHECK(lg.lastRoundWinner == sg.lastRoundWinner, "load preserves lastRoundWinner");
        CHECK(lg.set.freeMarket == sg.set.freeMarket, "load preserves freeMarket");
        CHECK(lg.set.teams == sg.set.teams, "load preserves teams");
        CHECK(lg.set.walls == sg.set.walls, "load preserves walls");
        CHECK(lg.set.sky == sg.set.sky, "load preserves sky");
        CHECK(lg.set.playOrder == sg.set.playOrder, "load preserves playOrder");
        CHECK(lg.players[0].money == 12345, "load preserves money");
        CHECK(lg.players[0].inv[MISSILE] == 7, "load preserves inventory");
        CHECK(lg.players[0].inv[BABY_NUKE] == 2, "load preserves inventory 2");
        CHECK(lg.players[0].score == 999 && lg.players[0].wins == 2 && lg.players[0].autoDefense, "load preserves player stats");
        CHECK(std::fabs(lg.tanks[0].hp - 77.0f) < 0.01f, "load preserves hp");
        CHECK(lg.tanks[0].angle == 33 && lg.tanks[0].power == 654 && lg.tanks[0].weapon == BABY_NUKE, "load preserves tank controls");
        CHECK(lg.tanks[0].shieldType == SHIELD && std::fabs(lg.tanks[0].shieldEnergy - 12.5f) < 0.01f, "load preserves shield");
        CHECK(!lg.tanks[1].alive && lg.tanks[1].hp == 0, "load preserves dead tank");
        CHECK(lg.players[1].name == "CPU1", "load preserves name");
        CHECK(lg.marketPrice[MISSILE] == 2222 && lg.marketDemand[MISSILE] == 9, "load preserves market");
        CHECK(lg.order.size() == sg.order.size(), "load preserves order size");
        for (size_t i=0;i<sg.order.size() && i<lg.order.size();i++) CHECK(lg.order[i]==sg.order[i], "load preserves order entry");
        CHECK(lg.players.size()==sg.players.size() && lg.tanks.size()==sg.tanks.size(), "load preserves counts");
        CHECK(lg.players[1].team == sg.players[1].team && lg.players[2].team == sg.players[2].team, "load preserves teams");
        CHECK(std::fabs(lg.tanks[0].x - sg.tanks[0].x) < 0.01f && std::fabs(lg.tanks[0].y - sg.tanks[0].y) < 0.01f, "load preserves tank position");
        CHECK(lg.tanks[0].fuel == sg.tanks[0].fuel && lg.tanks[0].chute == sg.tanks[0].chute, "load preserves fuel/chute");
        CHECK(lg.terrain.name == sg.terrain.name, "load preserves terrain name");
        CHECK(lg.terrain.cell == sg.terrain.cell, "load preserves terrain cells");
        CHECK(lg.set.turnMode == sg.set.turnMode, "load preserves turnMode");
        bool resaved = lg.save("/tmp/opencode/scorch_core_save_test2.txt");
        CHECK(resaved, "resave succeeds");

        // missing file
        Game bad(1); bad.assetDir = assets;
        CHECK(!bad.load("/tmp/opencode/no_such_save_12345.txt"), "missing save fails");

        // incompatible version
        {
            std::ofstream f("/tmp/opencode/badver.txt"); f << "SCORCH_SAVE 2\n";
        }
        CHECK(!bad.load("/tmp/opencode/badver.txt"), "incompatible version fails");

        // corrupted header / bad payload
        {
            std::ofstream f("/tmp/opencode/corrupt.txt"); f << "HELLO\n";
        }
        CHECK(!bad.load("/tmp/opencode/corrupt.txt"), "corrupt header fails");
        {
            std::ofstream f("/tmp/opencode/corrupt2.txt");
            f << "SCORCH_SAVE 1\nseed nope\n";
        }
        CHECK(!bad.load("/tmp/opencode/corrupt2.txt"), "corrupt seed fails");

        // truncated terrain
        {
            std::ofstream f("/tmp/opencode/trunc.txt");
            f << "SCORCH_SAVE 1\nseed 1\nround 1 current 0 turnCount 0 wind 0 state 1 roundWalls 0 roundSky 0 orderPos 0 lastRoundWinner -1\n";
            f << "set 2 10 100000 0.05 1 0 1 0.2 0 0 1 75 5 7 200 0 1 20 20 0 1 0 0 0 4 2 1 0 0 0 0 1 1 1 0 60 80 1\n";
            f << "players 2\n";
            f << "p 0 A 0 1 0 0 100 0 0 0\ninv"; for(int i=0;i<NUM_ITEMS;i++) f<<" 0"; f<<"\n";
            f << "p 1 B 1 2 1 0 100 0 0 0\ninv"; for(int i=0;i<NUM_ITEMS;i++) f<<" 0"; f<<"\n";
            f << "tanks 2\n";
            f << "t 0 10 200 100 1 90 400 0 -1 0 -1 1 5 -1 0 0 -1\n";
            f << "t 1 20 200 100 1 90 400 0 -1 0 -1 1 5 -1 0 0 -1\n";
            f << "market"; for(int i=0;i<NUM_ITEMS;i++) f<<" 1000"; f<<"\n";
            f << "demand"; for(int i=0;i<NUM_ITEMS;i++) f<<" 0"; f<<"\n";
            f << "order 0 1\nterrain 640 360 x\n"; // missing rows/end
        }
        CHECK(!bad.load("/tmp/opencode/trunc.txt"), "truncated terrain fails");

        // load failure must not corrupt existing game state
        Game before = lg;
        bool badLoad = lg.load("/tmp/opencode/corrupt2.txt");
        CHECK(!badLoad, "bad load returns false");
        CHECK(lg.round == before.round && lg.current == before.current && lg.players.size()==before.players.size(), "failed load keeps round/current/players");
        CHECK(lg.players[0].money == before.players[0].money && lg.tanks[0].angle == before.tanks[0].angle, "failed load keeps state fields");
        // save to invalid path (directory)
        CHECK(!lg.save("/tmp/opencode"), "save to directory path fails");

        // old save format without turnMode (39 set fields) should load and default turnMode
        {
            std::ofstream f("/tmp/opencode/oldsave.txt");
            f << "SCORCH_SAVE 1\nseed 1\nround 1 current 0 turnCount 0 wind 0 state 1 roundWalls 0 roundSky 0 orderPos 0 lastRoundWinner -1\n";
            // 39 numeric fields (no turnMode)
            f << "set 2 10 100000 0.05 1 0 1 0.2 0 0 1 75 5 7 200 0 1 20 20 0 1 0 0 0 4 2 1 0 0 0 0 1 1 1 0 60 80 1\n";
            f << "players 2\n";
            f << "p 0 A 0 1 0 0 100 0 0 0\ninv"; for(int i=0;i<NUM_ITEMS;i++) f<<" 0"; f<<"\n";
            f << "p 1 B 1 2 1 0 100 0 0 0\ninv"; for(int i=0;i<NUM_ITEMS;i++) f<<" 0"; f<<"\n";
            f << "tanks 2\n";
            f << "t 0 10 200 100 1 90 400 0 -1 0 -1 1 5 -1 0 0 -1\n";
            f << "t 1 20 200 100 1 90 400 0 -1 0 -1 1 5 -1 0 0 -1\n";
            f << "market"; for(int i=0;i<NUM_ITEMS;i++) f<<" 1000"; f<<"\n";
            f << "demand"; for(int i=0;i<NUM_ITEMS;i++) f<<" 0"; f<<"\n";
            f << "order 0 1\nterrain 640 360 x\n";
            // simple full terrain rows
            for(int y=0;y<FIELD_H;y++){ f << FIELD_W << ":0"; if(y+1<FIELD_H) f<<"\n"; }
            f << "\nend\n";
        }
        Game oldg(3); oldg.assetDir = assets;
        CHECK(oldg.load("/tmp/opencode/oldsave.txt"), "old save without turnMode loads");
        CHECK(oldg.set.turnMode == TurnMode::Sequential, "old save defaults to Sequential turn mode");
    }

    // 7. localization files
    {
        I18n en; I18n ru;
        CHECK(en.load(assets + "/lang/en.txt"), "en locale loads");
        CHECK(ru.load(assets + "/lang/ru.txt"), "ru locale loads");
        auto hasAll = [&](const I18n& a, const I18n& b){
            int miss=0; for (auto& kv : a.map) { if (b.map.find(kv.first)==b.map.end() || b.map.at(kv.first).empty()) miss++; }
            return miss==0;
        };
        CHECK(hasAll(en, ru), "ru has all en keys");
        CHECK(hasAll(ru, en), "en has all ru keys");
        CHECK(en.t("menu.main.title") != "menu.main.title", "en key resolves");
        CHECK(ru.t("menu.main.title").find("SCORCHED") != std::string::npos, "ru key resolves");
        CHECK(ru.t("menu.options.title").size() > 0, "ru cyrillic string present");
        I18n bad; CHECK(!bad.load("/tmp/opencode/no_locale.txt"), "missing locale fails");
        // empty locale file
        { std::ofstream f("/tmp/opencode/empty_locale.txt"); f << "# only comments\n\n"; }
        CHECK(!bad.load("/tmp/opencode/empty_locale.txt"), "empty locale fails");
    }

    std::printf("\n%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
