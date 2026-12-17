// Headless tests for the simulation core (no SDL). Build: see CMakeLists (target core_test).
#include "../src/core/game.h"
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstring>
#include <dirent.h>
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
    const std::string mountainDir = assets + "/mountains";
    DIR* d = opendir(mountainDir.c_str());
    if (!d) {
        CHECK(false, "cannot open %s: %s", mountainDir.c_str(), std::strerror(errno));
        return;
    }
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
    CHECK(std::fabs((L0.x - 20) - 544) < 25, "range %f", L0.x - 20);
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

static void testAiDecisions() {
    std::printf("[ai] decision validity across all computer profiles\\n");
    const AiType types[] = {AiType::Moron, AiType::Shooter, AiType::Poolshark,
                            AiType::Tosser, AiType::Chooser, AiType::Spoiler, AiType::Cyborg};
    for (AiType type : types) {
        Game g = makeGame(2, type, 4400 + int(type));
        g.current = 0;
        g.state = State::Aiming;
        g.tanks[1].alive = true;
        AiDecision d = aiDecide(g, 0);
        CHECK(d.target == 1, "%s selects the only enemy (target=%d)", aiName(type), d.target);
        CHECK(d.angle >= 0 && d.angle <= 180, "%s angle is in bounds (%d)", aiName(type), d.angle);
        CHECK(d.power >= 20 && d.power <= g.tanks[0].maxPower(),
              "%s power is in bounds (%d)", aiName(type), d.power);
        CHECK(isWeapon(d.weapon), "%s chooses a valid weapon (%d)", aiName(type), d.weapon);
        CHECK(d.useShield == (type != AiType::Moron),
              "%s shield policy is consistent", aiName(type));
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


static void testLegacyDelays() {
    std::printf("[timing] independent firing and falling delays\n");
    auto projectileX = [](int delay) {
        Settings settings; settings.firingDelay = delay; settings.fallingDelay = 10;
        Game g = makeGame(2, AiType::Human, 71, settings);
        g.wind = 0; g.phys.windAccel = 0; g.phys.gravity = 0;
        g.roundWalls = Walls::None; g.phys.walls = Walls::None;
        g.projs.clear();
        Proj p; p.x = 40; p.y = 20; p.vx = 120; p.vy = 0; p.owner = 0;
        g.projs.push_back(p); g.state = State::Projectiles;
        g.update(0.1f);
        return g.projs.empty() ? 40.0f : g.projs.front().x;
    };
    float normalShot = projectileX(100);
    float slowShot = projectileX(200);
    CHECK(normalShot > slowShot + 5.0f, "Firing Delay slows projectile motion (%f vs %f)", normalShot, slowShot);

    auto upperDirt = [](int delay) {
        Settings settings; settings.firingDelay = 100; settings.fallingDelay = delay; settings.tanksFall = false;
        Game g = makeGame(2, AiType::Human, 72, settings);
        g.terrain.addCircle(320, 8, 5, 0xFF804020);
        g.state = State::Settling;
        g.update(0.1f);
        int count = 0;
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < FIELD_W; ++x)
                count += g.terrain.solid(x, y);
        return count;
    };
    int fastFall = upperDirt(10);
    int slowFall = upperDirt(20);
    CHECK(fastFall < slowFall, "Falling Delay slows terrain settling (%d vs %d)", fastFall, slowFall);
}

static void testConfig() {
    std::printf("[config] save/load round trip + key bindings\n");
    Config c;
    c.s.gravity = 0.45f; c.s.walls = Walls::Rubber; c.s.musicVol = 12; c.s.gfx = GfxMode::Classic;
    c.s.firingDelay = 137; c.s.fallingDelay = 23;
    c.keys.primary[int(Action::Fire)] = Key::F; c.keys.secondary[int(Action::Fire)] = Key::None;
    CHECK(c.save("/tmp/se_test.cfg"), "save");
    Config d; CHECK(d.load("/tmp/se_test.cfg"), "load");
    CHECK(std::fabs(d.s.gravity - 0.45f) < 1e-4 && d.s.walls == Walls::Rubber && d.s.musicVol == 12 && d.s.gfx == GfxMode::Classic, "settings round-trip");
    CHECK(d.s.firingDelay == 137 && d.s.fallingDelay == 23, "legacy delay settings round-trip");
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
    testMtn(); testTerrainAndTanks(); testBallistics(); testWeapons(); testShields(); testAiDecisions(); testEconomy(); testLegacyDelays(); testConfig(); testAiGames();
    std::printf("\n%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
