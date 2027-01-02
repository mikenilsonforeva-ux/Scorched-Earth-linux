// Headless tests for the simulation core (no SDL). Build: see CMakeLists (target core_test).
#include "render/soil.h"
#include <cstring>
#include "render/renderer.h"
#include <fstream>
#include <iterator>
#include "render/layout.h"
#include "render/font.h"
#include "../src/core/game.h"
#include "../src/core/i18n.h"
#include "../src/core/audio.h"
#include "../src/app/app.h"
#include <algorithm>
#include <cmath>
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
    g.phys.gravity = 360.0f; // deterministic: 0.2 setting * GRAVITY_PER_SETTING
    g.terrain = Terrain(); // flat empty field with solid floor at bottom
    for (int y = 330; y < FIELD_H; y++) for (int x = 0; x < FIELD_W; x++) g.terrain.cell[y * FIELD_W + x] = 0xFF804020;
    g.roundWalls = Walls::None; g.phys.walls = Walls::None;
    auto L0 = g.predict(20, 329, 45, 300, -1);
    // Math-only check (not a DOS-measured reference): v = power*SPEED_PER_POWER,
    // range on level ground = v^2*sin(2a)/g. For 300*1.2, g=360 => 360 px.
    const float v = 300.0f * PhysParams::SPEED_PER_POWER;
    const float expectRange = (v * v) / g.phys.gravity;
    CHECK(std::fabs((L0.x - 20) - expectRange) < 20, "range %f expect %f", L0.x - 20, expectRange);
    g.phys.windAccel = 16.0f;   // wind pushes right
    auto L1 = g.predict(20, 329, 45, 300, -1);
    CHECK(L1.x > L0.x + 10, "wind carries the shot right: %f vs %f", L1.x, L0.x);
    g.phys.windAccel = 0; g.phys.gravity = 720.0f;
    auto L2 = g.predict(20, 329, 45, 300, -1);
    CHECK(L2.x - 20 < (L0.x - 20) * 0.6f, "double gravity halves range");
    g.phys.gravity = 360.0f; g.phys.viscosity = 10;
    auto L3 = g.predict(20, 329, 45, 300, -1);
    CHECK(L3.x < L0.x - 10, "viscous air shortens shots");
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
    // Math-only (not DOS-measured): range 200px, angle 45, g=0.2*GRAVITY_PER_SETTING => power ~224.
    int ang = 45;
    const float g = 0.2f * PhysParams::GRAVITY_PER_SETTING;
    int pw = int(std::lround(std::sqrt(200.0f * g) / PhysParams::SPEED_PER_POWER));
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

static void testProjectileLifecycle() {
    std::printf("[projectile] lifecycle: spawn/flight/collision/impact/removal\n");
    // Common deterministic setup: flat field, no wind/viscosity, no wall weirdness.
    auto mk = [&](int wpn, bool tunneling) {
        Settings s; s.maxWind = 0; s.walls = Walls::None; s.tunneling = tunneling; s.tanksFall = false; s.airViscosity = 0;
        Game g = makeGame(2, AiType::Human, 77, s);
        g.wind = 0; g.phys.windAccel = 0; g.phys.viscosity = 0; g.phys.gravity = 360.0f;
        g.roundWalls = Walls::None; g.phys.walls = Walls::None;
        g.terrain = Terrain();
        g.terrain.flatten(0, FIELD_W - 1, 250);
        g.tanks[0].x = 100; g.tanks[0].y = 250; g.tanks[0].alive = true; g.tanks[0].hp = 100; g.tanks[0].power = 224; g.tanks[0].angle = 45; g.tanks[0].weapon = wpn;
        g.tanks[1].x = 300; g.tanks[1].y = 250; g.tanks[1].alive = true; g.tanks[1].hp = 100;
        g.players[0].inv[wpn] = 5;
        g.current = 0; g.state = State::Aiming;
        return g;
    };

    // Fire -> spawn -> flight.
    {
        Game g = mk(MISSILE, true);
        bool ok = g.fire(FireParams{});
        CHECK(ok, "fire() accepted");
        CHECK(g.state == State::Projectiles, "state is Projectiles after fire");
        CHECK(g.projs.size() == 1, "one projectile spawned");
        if (!g.projs.empty()) {
            const Proj& p = g.projs.front();
            CHECK(p.owner == 0 && p.item == MISSILE, "projectile owner/item");
            CHECK(p.life >= 0, "projectile alive");
            CHECK(std::fabs(p.x - g.tanks[0].x) < 20.0f, "spawn near shooter x");
            CHECK(p.y < g.tanks[0].y, "spawn at muzzle above tank base");
            CHECK(p.vx > 0 && p.vy < 0, "initial velocity points toward target arc");
        }
        g.update(1.0f / 60.0f);
        CHECK(g.projs.size() == 1 || g.state != State::Projectiles, "projectile stepped by fixed simulation");
    }

    // Surface hit -> impact/explosion -> removal, no repeat explosion/damage.
    {
        Game g = mk(MISSILE, false);
        g.tanks[1].x = 600; g.tanks[1].y = 250; // keep enemy away from impact area
        g.terrain.flatten(580, 620, 250);
        int beforeTerrain = solidCount(g.terrain);
        g.fire(FireParams{});
        g.runUntilIdle();
        CHECK(g.state != State::Projectiles, "surface shot finished");
        CHECK(g.projs.empty(), "projectile removed after surface impact");
        CHECK(g.lastImpactValid, "impact point recorded");
        CHECK(solidCount(g.terrain) < beforeTerrain, "explosion carved terrain once");
        int afterTerrain = solidCount(g.terrain);
        float hpAfter = g.tanks[1].hp;
        g.update(1.0f); g.update(1.0f); // extra frames should not reapply impact
        CHECK(g.projs.empty(), "no projectile resurrected");
        CHECK(solidCount(g.terrain) == afterTerrain, "no repeated terrain explosion");
        CHECK(std::fabs(g.tanks[1].hp - hpAfter) < 0.001f, "no repeated damage after removal");
    }

    // Tank hit -> single damage application.
    {
        Game g = mk(MISSILE, false);
        g.fire(FireParams{});
        g.runUntilIdle();
        CHECK(g.projs.empty(), "projectile removed after tank hit");
        CHECK(g.tanks[1].hp < 100.0f, "target tank damaged");
        float hpAfter = g.tanks[1].hp;
        g.update(1.0f); g.update(1.0f);
        CHECK(std::fabs(g.tanks[1].hp - hpAfter) < 0.001f, "damage not applied twice");
        CHECK(g.projs.empty(), "no stray projectile after tank hit");
    }

    // Miss / out of bounds -> removed without explosion damage.
    {
        Settings s; s.maxWind = 0; s.walls = Walls::None; s.tunneling = false; s.tanksFall = false;
        Game g = makeGame(2, AiType::Human, 77, s);
        g.wind = 0; g.phys.windAccel = 0; g.phys.viscosity = 0; g.phys.gravity = 360.0f;
        g.roundWalls = Walls::None; g.phys.walls = Walls::None;
        g.terrain = Terrain();
        g.terrain.flatten(0, FIELD_W - 1, 250);
        g.tanks[0].x = 20; g.tanks[0].y = 250; g.tanks[0].alive = true; g.tanks[0].hp = 100; g.tanks[0].angle = 170; g.tanks[0].power = 400; g.tanks[0].weapon = MISSILE;
        g.tanks[1].x = 600; g.tanks[1].y = 250; g.tanks[1].alive = true; g.tanks[1].hp = 100;
        g.players[0].inv[MISSILE] = 5;
        g.current = 0; g.state = State::Aiming;
        int beforeTerrain = solidCount(g.terrain);
        g.fire(FireParams{});
        g.runUntilIdle();
        CHECK(g.projs.empty(), "out-of-bounds projectile removed");
        CHECK(g.state != State::Projectiles, "out-of-bounds shot finished");
        CHECK(std::fabs(g.tanks[0].hp - 100.0f) < 0.001f, "no self damage from OOB miss");
        CHECK(std::fabs(g.tanks[1].hp - 100.0f) < 0.001f, "no enemy damage from OOB miss");
        CHECK(solidCount(g.terrain) == beforeTerrain, "no terrain carve from OOB miss");
    }

    // Fast projectile must not tunnel through thin terrain (1px wall).
    {
        Game g = mk(MISSILE, false);
        g.terrain = Terrain(); g.terrain.flatten(0, FIELD_W - 1, 250);
        // Thin vertical wall in flight path (1px thick). Non-zero = solid.
        for (int y = 180; y < 245; y++) g.terrain.cell[size_t(y) * FIELD_W + 200] = 0xFF805030;
        g.tanks[0].x = 100; g.tanks[0].y = 250; g.tanks[0].angle = 20; g.tanks[0].power = 900; g.tanks[0].weapon = MISSILE;
        g.tanks[1].x = 320; g.tanks[1].y = 250; g.tanks[1].hp = 100;
        g.players[0].inv[MISSILE] = 5;
        g.current = 0; g.state = State::Aiming;
        g.fire(FireParams{});
        g.runUntilIdle();
        CHECK(g.projs.empty(), "fast projectile removed");
        CHECK(g.lastImpactValid, "fast projectile impact recorded");
        CHECK(g.lastImpact.x < 260.0f, "fast projectile hit thin wall, did not pass through (x=%.2f)", g.lastImpact.x);
        CHECK(std::fabs(g.tanks[1].hp - 100.0f) < 0.001f, "target behind thin wall not damaged");
    }

    // Multiple simultaneous projectiles: both resolve and are removed.
    {
        Settings s; s.maxWind = 0; s.walls = Walls::None; s.tunneling = false; s.tanksFall = false;
        Game g = makeGame(2, AiType::Human, 99, s);
        g.wind = 0; g.phys.windAccel = 0; g.phys.viscosity = 0; g.phys.gravity = 360.0f;
        g.roundWalls = Walls::None; g.phys.walls = Walls::None;
        g.terrain = Terrain(); g.terrain.flatten(0, FIELD_W - 1, 250);
        g.tanks[0].x = 100; g.tanks[0].y = 250; g.tanks[1].x = 500; g.tanks[1].y = 250;
        g.current = 0; g.state = State::Projectiles;
        Proj a; a.x = 120; a.y = 220; a.vx = 120; a.vy = -40; a.item = MISSILE; a.owner = 0; a.radius = item(MISSILE).radius * scaleFactor(g.set.scale); a.life = 5;
        Proj b; b.x = 480; b.y = 220; b.vx = -120; b.vy = -40; b.item = MISSILE; b.owner = 1; b.radius = item(MISSILE).radius * scaleFactor(g.set.scale); b.life = 5;
        g.projs.push_back(a); g.projs.push_back(b);
        g.runUntilIdle();
        CHECK(g.projs.empty(), "all simultaneous projectiles removed");
        CHECK(g.state != State::Projectiles, "simultaneous projectiles finished");
        CHECK(g.lastImpactValid, "impact recorded for simultaneous projectiles");
    }
}

static void testWeaponBehaviors() {
    std::printf("[weapons2] special weapon behaviors (deterministic)\n");

    auto base = [&](int wpn, bool tunneling=true) {
        Settings s; s.maxWind = 0; s.walls = Walls::None; s.tunneling = tunneling; s.tanksFall = false; s.airViscosity = 0;
        Game g = makeGame(2, AiType::Human, 77, s);
        g.wind = 0; g.phys.windAccel = 0; g.phys.viscosity = 0; g.phys.gravity = 360.0f;
        g.roundWalls = Walls::None; g.phys.walls = Walls::None;
        g.terrain = Terrain(); g.terrain.flatten(0, FIELD_W - 1, 250);
        g.tanks[0].x = 100; g.tanks[0].y = 250; g.tanks[0].alive = true; g.tanks[0].hp = 100; g.tanks[0].weapon = wpn;
        g.tanks[1].x = 320; g.tanks[1].y = 250; g.tanks[1].alive = true; g.tanks[1].hp = 100;
        g.players[0].inv[wpn] = 10;
        g.current = 0; g.state = State::Aiming;
        return g;
    };

    // MIRV separation: splits at apogee once, creates expected child warheads.
    {
        Game g = base(MIRV, true);
        g.tanks[0].angle = 60; g.tanks[0].power = 260;
        g.tanks[1].x = 600; g.tanks[1].y = 250; // keep out of way
        bool ok = g.fire(FireParams{});
        CHECK(ok, "MIRV fire");
        // Run until split occurs.
        int sawSplit = 0;
        for (int i = 0; i < 400 && g.state == State::Projectiles; i++) {
            g.update(1.0f/120.0f);
            if (g.projs.size() >= 5) { sawSplit = (int)g.projs.size(); break; }
        }
        CHECK(sawSplit == item(MIRV).p1, "MIRV splits into configured warheads (%d)", sawSplit);
        // ensure original is gone and no further multiplication beyond children
        int maxCount = sawSplit;
        for (int i = 0; i < 200 && g.state == State::Projectiles; i++) { g.update(1.0f/120.0f); maxCount = std::max(maxCount, (int)g.projs.size()); }
        CHECK(maxCount <= item(MIRV).p1, "MIRV does not keep multiplying (max %d)", maxCount);
        g.runUntilIdle();
        CHECK(g.projs.empty(), "MIRV children removed after completion");
    }

    // Tunneling: projectile enters dirt and exits/re-impacts without getting stuck.
    {
        Game g = base(MISSILE, true);
        g.terrain = Terrain(); g.terrain.flatten(0, FIELD_W - 1, 300);
        // Thick dirt wall in the direct path (high enough to be hit on the arc).
        for (int x = 200; x < 230; x++) for (int y = 180; y < 300; y++) g.terrain.cell[size_t(y) * FIELD_W + x] = 0xFF805030;
        g.tanks[0].x = 100; g.tanks[0].y = 300; g.tanks[0].angle = 20; g.tanks[0].power = 350;
        g.tanks[1].x = 520; g.tanks[1].y = 300;
        g.current = 0; g.state = State::Aiming;
        g.fire(FireParams{});
        bool sawTunneling = false;
        for (int i = 0; i < 4000 && g.state == State::Projectiles; i++) {
            g.update(1.0f/120.0f);
            for (auto& p : g.projs) if (p.mode == PMode::Tunneling || p.inDirt) sawTunneling = true;
        }
        g.runUntilIdle();
        CHECK(sawTunneling, "missile entered tunneling mode in dirt");
        CHECK(g.projs.empty(), "tunneling projectile finished/removed");
        CHECK(g.state != State::Projectiles, "tunneling shot finished");
    }

    // Guided flight (heat guidance): missile steers toward enemy tank.
    {
        Game g = base(MISSILE, false);
        g.players[0].inv[HEAT_GUIDANCE] = 1;
        g.tanks[0].guidance = HEAT_GUIDANCE;
        g.tanks[0].angle = 80; g.tanks[0].power = 300; // would miss badly without guidance
        g.tanks[1].x = 260; g.tanks[1].y = 250; g.tanks[1].hp = 100;
        g.fire(FireParams{});
        bool sawLocked = false;
        for (int i = 0; i < 2000 && g.state == State::Projectiles; i++) {
            g.update(1.0f/120.0f);
            for (auto& p : g.projs) if (p.guidance == -2) sawLocked = true; // heat locks to -2
        }
        g.runUntilIdle();
        CHECK(sawLocked, "heat guidance locked onto target");
        CHECK(g.tanks[1].hp < 100.0f, "guided missile damaged target");
        CHECK(g.projs.empty(), "guided projectile removed");
    }

    // Bouncing/deflection (force shield): projectile deflects and does not apply hit damage.
    {
        Game g = base(MISSILE, false);
        g.tanks[0].angle = 45; g.tanks[0].power = 224;
        g.tanks[1].x = 300; g.tanks[1].y = 250; g.tanks[1].hp = 100;
        g.tanks[1].shieldType = FORCE_SHIELD; g.tanks[1].shieldEnergy = float(shieldStrength(FORCE_SHIELD));
        g.fire(FireParams{});
        bool sawDeflect = false;
        for (int i = 0; i < 4000 && g.state == State::Projectiles; i++) {
            float hp = g.tanks[1].hp;
            g.update(1.0f/120.0f);
            // Deflection changes projectile velocity away and keeps it alive; detect shield energy drop
            if (g.tanks[1].shieldEnergy < float(shieldStrength(FORCE_SHIELD))) sawDeflect = true;
            CHECK(std::fabs(g.tanks[1].hp - hp) < 0.001f || g.tanks[1].hp == hp, "no direct HP damage from deflected hit in this step");
        }
        g.runUntilIdle();
        CHECK(sawDeflect, "force shield deflected projectile (energy consumed)");
        CHECK(std::fabs(g.tanks[1].hp - 100.0f) < 0.001f, "deflected projectile did not damage shielded tank HP");
        CHECK(g.projs.empty(), "deflected projectile eventually removed");
    }

    // Multiple projectiles can exist simultaneously and all resolve.
    {
        Game g = base(MISSILE, false);
        g.tanks[1].x = 600; g.tanks[1].y = 250;
        g.current = 0; g.state = State::Projectiles;
        for (int i = 0; i < 3; i++) {
            Proj p; p.x = 120 + i*20; p.y = 220; p.vx = 120; p.vy = -60 - i*10; p.item = MISSILE; p.owner = 0;
            p.radius = item(MISSILE).radius * scaleFactor(g.set.scale); p.life = 5; p.color = g.players[0].color;
            g.projs.push_back(p);
        }
        CHECK(g.projs.size() == 3, "3 projectiles active");
        g.runUntilIdle();
        CHECK(g.projs.empty(), "all multiple projectiles removed");
        CHECK(g.state != State::Projectiles, "multi-projectile volley finished");
    }

    // No repeat special-effect trigger: MIRV split happens once.
    {
        Game g = base(MIRV, true);
        g.tanks[0].angle = 70; g.tanks[0].power = 260; g.tanks[1].x = 620; g.tanks[1].y = 250;
        g.fire(FireParams{});
        int maxCount = 0;
        for (int i = 0; i < 4000 && g.state == State::Projectiles; i++) {
            g.update(1.0f/120.0f);
            maxCount = std::max(maxCount, (int)g.projs.size());
        }
        g.runUntilIdle();
        CHECK(maxCount <= item(MIRV).p1, "MIRV split not repeated (max %d)", maxCount);
        CHECK(g.projs.empty(), "MIRV fully resolved");
    }
}

static void testVisualEffectLifecycle() {
    std::printf("[fx] visual effect lifecycle (no physics impact)\n");
    Game g = makeGame(2, AiType::Human, 123);
    g.terrain = Terrain(); g.terrain.flatten(0, FIELD_W - 1, 250);
    g.tanks[0].x = 100; g.tanks[0].y = 250; g.tanks[0].alive = true; g.tanks[0].hp = 100;
    g.tanks[1].x = 300; g.tanks[1].y = 250; g.tanks[1].alive = true; g.tanks[1].hp = 100;
    g.state = State::TurnDelay; g.timer = 10.0f; // update() will age effects/particles

    // Creation
    g.effects.push_back({Effect::Explosion, 100, 200, 0, 0, 20, 0, 0.2f, 0xFFFF0000, ""});
    g.effects.push_back({Effect::Puff, 120, 200, 0, 0, 8, 0, 0.1f, 0xFFFFFFFF, ""});
    g.particles.push_back({100, 200, 10, -20, 0.2f, 0.2f, 0xFFAA8866, 2.0f});
    CHECK(g.effects.size() == 2, "effects created");
    CHECK(g.particles.size() == 1, "particle created");

    // Update/expiry/removal (time-based, FPS-independent in meaning: age uses realDt)
    g.update(0.05f);
    CHECK(g.effects.size() == 2, "effects not expired early");
    CHECK(g.particles.size() == 1, "particle not expired early");
    g.update(0.20f); // total 0.25s
    CHECK(g.effects.empty(), "expired effects removed");
    CHECK(g.particles.empty(), "expired particles removed");

    // Cap: excessive particles are trimmed (visual-only safety cap)
    for (int i = 0; i < 1605; i++) g.particles.push_back({float(i%100), 100, 0, 0, 10.0f, 10.0f, 0xFFAA8866, 1.0f});
    g.update(0.0f);
    CHECK(g.particles.size() <= 1500, "particle cap enforced (%zu)", g.particles.size());

    // Visual effects must not alter combat/physics state.
    int terrainBefore = solidCount(g.terrain);
    float hp0 = g.tanks[0].hp, hp1 = g.tanks[1].hp;
    float x0 = g.tanks[0].x, y0 = g.tanks[0].y;
    g.effects.clear(); g.particles.clear();
    g.effects.push_back({Effect::Explosion, 300, 250, 2, 0, 80, 0, 1.0f, 0xFFFF0000, ""});
    g.effects.push_back({Effect::Beam, 100, 200, 300, 200, 0, 0, 1.0f, 0xFF00FFFF, ""});
    g.effects.push_back({Effect::Ring, 150, 200, 0, 0, 30, 0, 1.0f, 0xFF88CCFF, ""});
    for (int i = 0; i < 200; i++) g.particles.push_back({200, 200, 50, -10, 1.0f, 1.0f, 0xFFAA5500, 2.0f});
    g.update(0.5f);
    CHECK(solidCount(g.terrain) == terrainBefore, "fx do not carve terrain");
    CHECK(std::fabs(g.tanks[0].hp - hp0) < 0.001f && std::fabs(g.tanks[1].hp - hp1) < 0.001f, "fx do not damage tanks");
    CHECK(std::fabs(g.tanks[0].x - x0) < 0.001f && std::fabs(g.tanks[0].y - y0) < 0.001f, "fx do not move tanks");
    CHECK(g.projs.empty() && g.fluids.empty(), "fx do not spawn projectiles/fluids");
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
        const float g0 = 0.2f * PhysParams::GRAVITY_PER_SETTING;
        const int pwr = int(std::lround(std::sqrt(200.0f * g0) / PhysParams::SPEED_PER_POWER));
        g.players[0].inv[NUKE] = 1; g.tanks[0].weapon = NUKE; g.tanks[0].angle = 45; g.tanks[0].power = pwr;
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

// A new match starts with $0, so the first shop the game can show follows a finished round.
static void openShopAfterRound(App& a, long cash) {
    a.startNewGame();
    for (Player& p : a.game.players) p.money = cash;
    a.game.state = State::RoundOver;
    a.screen = Screen::RoundEnd;
    InputEvent e; e.type = InputEvent::KeyDown; e.key = Key::Enter; a.event(e);
    e.type = InputEvent::KeyUp; a.event(e);
}

static void testNewGameToShoppingRegression() {
    std::printf("[ui/regression] New Game -> Shopping transition\n");
    I18n* prevI18n = getI18n();
    for (int numPlayers : {2, 10}) {
        App app(assets, "/tmp/scorch-test-config.cfg", 12345u + (uint64_t)numPlayers);
        app.screen = Screen::Menu;
        app.cfg.s.numPlayers = numPlayers;
        app.cfg.s.rounds = 3;
        app.setup.clear();
        for (int i = 0; i < 10; i++) {
            Player p;
            p.name = "P" + std::to_string(i + 1);
            p.ai = (i == 0) ? AiType::Human : AiType::Cyborg;
            p.team = i;
            app.setup.push_back(p);
        }
        // Reproduces the reported flow: New Game menu action -> startNewGame() -> beginShopping().
        openShopAfterRound(app, 50000);

        CHECK((int)app.game.players.size() == numPlayers, "new game creates %d players (got %zu)", numPlayers, app.game.players.size());
        CHECK((int)app.setup.size() >= numPlayers, "setup has at least %d slots", numPlayers);
        CHECK(app.screen == Screen::Shop && app.game.round == 1, "shop opens between rounds");
        app.game.tanks.clear();   // drawShop must stay safe without tanks

        if (app.screen == Screen::Shop) {
            CHECK(!app.game.players.empty(), "shop has players");
            // Draw shop while tanks are intentionally empty (regression for SIGSEGV at drawShop).
            app.draw();
            // Should remain on shop screen with valid state (or move only via explicit actions).
            CHECK(app.screen == Screen::Shop || app.screen == Screen::Play, "shop draw keeps valid screen state");
        } else {
            // No human shoppers: shopping should be skipped cleanly and round started.
            CHECK(app.screen == Screen::Play, "no-shop path enters play");
        }

        // Complete shopping via key events (public API). Esc/D skips a shopper.
        for (int guard = 0; guard < 32 && app.screen == Screen::Shop; guard++) {
            InputEvent e{}; e.type = InputEvent::KeyDown; e.key = Key::Escape;
            app.event(e);
        }
        CHECK(app.game.round == 2, "shopping completes and starts the next round");
        CHECK((int)app.game.tanks.size() == numPlayers, "startRound creates %d tanks (got %zu)", numPlayers, app.game.tanks.size());
        for (int i = 0; i < numPlayers; i++) {
            CHECK(app.game.tanks[i].player == i, "tank player index matches %d", i);
            CHECK(app.game.tanks[i].hp > 0.0f, "tank %d has HP", i);
        }

        // Shop drawing must also be safe when tanks exist.
        app.screen = Screen::Shop;
        app.startNewGame();
        if (app.screen == Screen::Shop) app.draw();
        else { app.screen = Screen::Shop; app.draw(); } // drawShop guard must handle mismatch safely
    }

    // Invalid/empty state must not crash drawShop.
    App bad(assets, "/tmp/scorch-test-config.cfg", 99);
    bad.cfg.s.numPlayers = 2;
    bad.setup.clear();
    for (int i = 0; i < 2; i++) { Player p; p.name = i==0?"A":"B"; p.ai = AiType::Human; bad.setup.push_back(p); }
    openShopAfterRound(bad, 50000);    // enters shop with valid shopPlayer
    bad.game.players.clear();          // force invalid state (players removed while screen still Shop)
    bad.game.tanks.clear();
    bad.screen = Screen::Shop;
    bad.draw();
    CHECK(true, "drawShop handles empty players/tanks safely");
    setI18n(prevI18n);
}

static void testUiLogicAndLocalization() {
    std::printf("[ui/logic] shop, settings, HUD state, localization keys\n");
    // Shop purchase: sufficient funds.
    Settings s; s.initialCash = 20000; s.numPlayers = 2; s.armsLevel = 4; s.freeMarket = false;
    Game g(1); g.assetDir = assets; std::vector<Player> pl(2);
    pl[0].name = "P1"; pl[0].ai = AiType::Human; pl[1].name = "P2"; pl[1].ai = AiType::Human;
    g.newGame(s, pl);
    int beforeMoney = int(g.players[0].money);
    int beforeInv = g.players[0].inv[MISSILE];
    CHECK(g.canBuy(0, MISSILE), "can buy missile with enough cash");
    CHECK(g.buy(0, MISSILE), "buy succeeds");
    CHECK(g.players[0].inv[MISSILE] == beforeInv + item(MISSILE).bundle, "inventory increased by bundle");
    CHECK(g.players[0].money == beforeMoney - g.unitPrice(MISSILE), "money deducted by unit price");

    // Insufficient funds / unavailable.
    g.players[0].money = 10;
    beforeInv = g.players[0].inv[NUKE];
    CHECK(!g.canBuy(0, NUKE), "cannot buy expensive item without cash");
    CHECK(!g.buy(0, NUKE), "buy fails without cash");
    CHECK(g.players[0].inv[NUKE] == beforeInv, "inventory unchanged on failed buy");
    CHECK(g.players[0].money == 10, "money unchanged on failed buy");

    // Unavailable by arms level.
    Settings s2 = s; s2.armsLevel = 0; s2.initialCash = 100000;
    Game g2(2); g2.assetDir = assets; g2.newGame(s2, pl);
    CHECK(!g2.itemAvailable(NUKE), "nuke unavailable at low arms level");
    CHECK(!g2.canBuy(0, NUKE), "cannot buy unavailable item");
    CHECK(!g2.buy(0, NUKE), "buy unavailable item fails");

    // Match settings application.
    Settings s3; s3.numPlayers = 3; s3.rounds = 7; s3.initialCash = 12345; s3.gravity = 0.35f; s3.maxWind = 90; s3.walls = Walls::Concrete;
    std::vector<Player> pl3(3); for(int i=0;i<3;i++){ pl3[i].name="P"+std::to_string(i); pl3[i].ai = (i==0?AiType::Human:AiType::Shooter); }
    Game g3(3); g3.assetDir = assets; g3.newGame(s3, pl3);
    CHECK(g3.players.size() == 3, "num players applied");
    CHECK(g3.set.rounds == 7, "rounds setting applied");
    CHECK(g3.players[0].money == 12345, "initial cash applied");
    g3.startRound();
    CHECK(std::fabs(g3.phys.gravity - 0.35f * PhysParams::GRAVITY_PER_SETTING) < 0.001f, "gravity setting applied to physics");
    CHECK(std::fabs(g3.wind) <= 90.0f, "wind within maxWind");
    CHECK(g3.roundWalls == Walls::Concrete, "walls setting applied");

    // Active player/HUD-facing state.
    g3.state = State::Aiming; g3.current = 0; g3.tanks[0].alive = true; g3.tanks[0].angle = 77; g3.tanks[0].power = 333; g3.tanks[0].weapon = MISSILE; g3.players[0].inv[MISSILE] = 4;
    CHECK(g3.current == 0, "active player index");
    CHECK(g3.tanks[g3.current].angle == 77 && g3.tanks[g3.current].power == 333, "hud angle/power source");
    CHECK(g3.tanks[g3.current].weapon == MISSILE && g3.players[g3.current].inv[MISSILE] == 4, "hud weapon/inventory source");

    // Localization keys for new UI strings exist in both locales.
    I18n en, ru;
    CHECK(en.load(assets + "/lang/en.txt"), "load en locale");
    CHECK(ru.load(assets + "/lang/ru.txt"), "load ru locale");
    const char* keys[] = {"hud.hp","hud.gravity","state.aiming","state.projectiles","state.settling","state.turndelay","state.roundover","state.gameover","shop.not_enough","shop.unavailable"};
    for (const char* k : keys) {
        CHECK(en.has(k), "en has %s", k);
        CHECK(ru.has(k), "ru has %s", k);
        CHECK(en.t(k) != k, "en resolves %s", k);
        CHECK(ru.t(k) != k, "ru resolves %s", k);
    }
}

static void testGraphicsConfigAndPresentation() {
    std::printf("[config/gfx] resolution/font/detail settings persist and renderer scales safely\n");
    Config c;
    c.s.gfx = GfxMode::Enhanced;
    c.s.resolution = ScreenRes::FHD1080;
    c.s.fontQuality = FontQuality::Smooth;
    c.s.tankDetail = DetailQuality::High;
    c.s.terrainDetail = DetailQuality::High;
    c.s.fxQuality = FxQuality::High;
    c.s.atmosphere = false;
    c.s.fullscreen = true;
    c.s.language = "ru";
    const char* path = "/tmp/scorch_cfg_gfx_test.cfg";
    CHECK(c.save(path), "save gfx config");

    Config c2;
    CHECK(c2.load(path), "load gfx config");
    CHECK(c2.s.resolution == ScreenRes::FHD1080, "resolution persisted");
    CHECK(c2.s.fontQuality == FontQuality::Smooth, "font quality persisted");
    CHECK(c2.s.tankDetail == DetailQuality::High, "tank detail persisted");
    CHECK(c2.s.terrainDetail == DetailQuality::High, "terrain detail persisted");
    CHECK(c2.s.fxQuality == FxQuality::High, "effects quality persisted");
    CHECK(c2.s.atmosphere == false, "atmosphere toggle persisted");
    CHECK(c2.s.fullscreen == true, "fullscreen persisted");

    Renderer r;
    r.setPresentation(GfxMode::Classic, ScreenRes::HD720, FontQuality::Standard, DetailQuality::Standard, DetailQuality::Standard);
    CHECK(r.S == 2 && r.W == 1280 && r.H == 720, "HD uses 2x framebuffer (1280x720)");
    r.setPresentation(GfxMode::Enhanced, ScreenRes::FHD1080, FontQuality::Smooth, DetailQuality::High, DetailQuality::High);
    CHECK(r.S == 3 && r.W == 1920 && r.H == 1080, "FHD uses 3x framebuffer (1920x1080)");
    CHECK(r.fontQuality == FontQuality::Smooth, "renderer stores font quality");
    CHECK(r.tankDetail == DetailQuality::High && r.terrainDetail == DetailQuality::High, "renderer stores detail settings");

    // Smoke-render at FHD with high detail settings (must not crash, world coords unchanged).
    Game g(7); g.assetDir = assets;
    std::vector<Player> pl(2); pl[0].name="A"; pl[0].ai=AiType::Human; pl[1].name="B"; pl[1].ai=AiType::Human;
    Settings gs; gs.numPlayers=2; gs.initialCash=10000; g.newGame(gs, pl); g.startRound();
    g.current = 0; g.state = State::Aiming;
    float x0 = g.tanks[0].x, y0 = g.tanks[0].y, hp0 = g.tanks[0].hp;
    int terrainBefore = solidCount(g.terrain);
    r.clear(0);
    r.drawScene(g, 1.0f/60.0f);
    r.drawHud(g, 0);
    CHECK(r.W == 1920 && r.H == 1080, "framebuffer remains FHD after draw");
    CHECK((int)g.tanks.size() == 2, "draw does not alter tank count");
    CHECK(std::fabs(g.tanks[0].x - x0) < 0.001f && std::fabs(g.tanks[0].y - y0) < 0.001f, "draw does not move tanks");
    CHECK(std::fabs(g.tanks[0].hp - hp0) < 0.001f, "draw does not change HP");
    CHECK(solidCount(g.terrain) == terrainBefore, "draw does not alter terrain");

    // Locale keys for new video settings exist.
    I18n en, ru; CHECK(en.load(assets + "/lang/en.txt"), "load en"); CHECK(ru.load(assets + "/lang/ru.txt"), "load ru");
    const char* keys[] = {"menu.video.resolution","menu.video.res.hd","menu.video.res.fhd","menu.video.font","menu.video.font.standard","menu.video.font.smooth","menu.video.tank_detail","menu.video.terrain_detail","menu.video.detail.standard","menu.video.detail.high",
                          "menu.video.hint","menu.video.preset","menu.video.preset.performance","menu.video.preset.balanced","menu.video.preset.quality","menu.video.fx","menu.video.fx.low","menu.video.fx.standard","menu.video.fx.high","menu.video.atmosphere","menu.hint.keys","shop.title"};
    for (const char* k : keys) { CHECK(en.has(k), "en has %s", k); CHECK(ru.has(k), "ru has %s", k); CHECK(en.t(k) != k && ru.t(k) != k, "locale resolves %s", k); }
}

static void testAudioStartupMix() {
    std::printf("[audio] startup fade-in, no first-sound spike, volume controls preserved\n");
    AudioMixer m;
    m.setMusic(false); m.setVolumes(60, 80);
    const int frames = 1024;
    std::vector<int16_t> buf(frames * 2, 12345);
    int firstPeak = 0;
    for (int b = 0; b < 12; b++) { // first ~280ms at 44.1kHz / 1024
        std::fill(buf.begin(), buf.end(), 12345);
        m.mix(buf.data(), frames);
        for (auto s : buf) firstPeak = std::max(firstPeak, std::abs((int)s));
    }
    CHECK(firstPeak == 0, "no output before first trigger (no startup pop), peak=%d", firstPeak);
    CHECK(m.masterGain() > 0.20f && m.masterGain() < 1.001f, "master ramp progressed during initial buffers");

    // Simulate the real "first user interaction" click after startup.
    m.trigger(Snd::Click, 0, 0.3f);
    int clickPeak1 = 0;
    for (int b = 0; b < 6; b++) {
        std::fill(buf.begin(), buf.end(), 0);
        m.mix(buf.data(), frames);
        for (auto s : buf) clickPeak1 = std::max(clickPeak1, std::abs((int)s));
    }
    CHECK(clickPeak1 > 100 && clickPeak1 < 12000, "first click level is sane (not silent, not maxed), peak=%d", clickPeak1);

    // After fade-in settled, a later identical click should be at least as loud as the first.
    for (int b = 0; b < 20; b++) m.mix(buf.data(), frames); // settle to steady state
    CHECK(m.masterGain() > 0.99f, "master reaches steady state");
    m.trigger(Snd::Click, 0, 0.3f);
    int clickPeak2 = 0;
    for (int b = 0; b < 6; b++) {
        std::fill(buf.begin(), buf.end(), 0);
        m.mix(buf.data(), frames);
        for (auto s : buf) clickPeak2 = std::max(clickPeak2, std::abs((int)s));
    }
    CHECK(clickPeak2 >= clickPeak1 - 200, "later click not quieter than first (%d < %d)", clickPeak2, clickPeak1);
    CHECK(clickPeak2 < 16000, "later click not clipped to max, peak=%d", clickPeak2);

    // Volume settings still have effect.
    AudioMixer loud, quiet;
    loud.setMusic(false); quiet.setMusic(false);
    loud.setVolumes(60, 100); quiet.setVolumes(60, 20);
    for (int b = 0; b < 20; b++) { loud.mix(buf.data(), frames); quiet.mix(buf.data(), frames); }
    loud.trigger(Snd::Explode, 0, 1.0f); quiet.trigger(Snd::Explode, 0, 1.0f);
    int pL = 0, pQ = 0;
    for (int b = 0; b < 8; b++) {
        std::vector<int16_t> b1(frames*2), b2(frames*2);
        loud.mix(b1.data(), frames); quiet.mix(b2.data(), frames);
        for (auto s : b1) pL = std::max(pL, std::abs((int)s));
        for (auto s : b2) pQ = std::max(pQ, std::abs((int)s));
    }
    CHECK(pL > pQ * 2, "sfx volume setting affects output (%d vs %d)", pL, pQ);
}

static void testPresentationPresetsAndUi() {
    std::printf("[gfx/presets] video presets, click targets, VFX/atmosphere smoke render\n");
    I18n* prevI18n = getI18n();
    App app(assets, "/tmp/scorch_presets_cfg.cfg", 4242u);
    CHECK(app.videoPreset() == 1, "default preset is balanced");
    app.openMenu(MenuId::Video);
    CHECK(app.menu.items.size() >= 10, "video menu has presentation options");

    // Cycle the graphics preset: Balanced -> Quality -> Performance -> Balanced.
    app.menu.items[0].change(+1);
    CHECK(app.videoPreset() == 2 && app.cfg.s.resolution == ScreenRes::FHD1080, "quality preset selects FHD");
    CHECK(app.ren.S == 3 && app.ren.W == 1920 && app.ren.H == 1080, "quality preset resizes framebuffer");
    CHECK(app.cfg.s.fxQuality == FxQuality::High && app.cfg.s.atmosphere, "quality enables high FX and atmosphere");
    CHECK(app.ren.fxQuality == FxQuality::High && app.ren.atmosphere, "renderer receives quality FX settings");
    app.menu.items[0].change(+1);
    CHECK(app.videoPreset() == 0 && app.cfg.s.resolution == ScreenRes::HD720, "performance preset selects HD");
    CHECK(app.cfg.s.fxQuality == FxQuality::Low && !app.cfg.s.atmosphere, "performance disables heavy FX");
    CHECK(app.ren.S == 2 && app.ren.W == 1280 && app.ren.H == 720 && !app.ren.atmosphere, "renderer matches performance preset");
    app.menu.items[0].change(+1);
    CHECK(app.videoPreset() == 1, "presets cycle back to balanced");

    // Mouse hover/click hit-testing uses the same row geometry as drawMenu.
    InputEvent mv; mv.type = InputEvent::MouseMove; mv.x = 320; mv.y = 132 + 4 * 15 + 4;
    app.event(mv);
    CHECK(app.menu.sel == 4, "mouse hover selects video effects row");
    InputEvent clk; clk.type = InputEvent::MouseDown; clk.x = 320; clk.y = 132 + 4 * 15 + 4; clk.button = 1;
    bool atmBefore = app.cfg.s.atmosphere;
    app.event(clk);
    CHECK(app.cfg.s.atmosphere == !atmBefore, "mouse click activates hovered row");
    CHECK(app.ren.atmosphere == !atmBefore, "atmosphere click syncs renderer");

    // Smoke render of every screen and every sky with effects, projectiles and particles.
    Game g = makeGame(2, AiType::Human, 909u);
    g.current = 0; g.state = State::Aiming;
    g.players[0].inv[MISSILE] = 3; g.tanks[0].weapon = MISSILE;
    g.effects.clear();
    for (int s = 0; s < 7; s++) {
        g.roundSky = Sky(s);
        g.effects.push_back({Effect::Explosion, 180.0f + s * 40, 180.0f, 0, 0, 24.0f, 0.3f, 1.2f, 0xFFFFFFFF, ""});
        g.effects.push_back({Effect::Puff, 220.0f, 150.0f, 0, 0, 12.0f, 0.2f, 1.0f, 0xFFB0B0B0, ""});
        g.effects.push_back({Effect::Ring, 260.0f, 160.0f, 0, 0, 18.0f, 0.1f, 0.8f, 0xFF80FF90, ""});
        g.effects.push_back({Effect::Text, 300.0f, 120.0f, 0, 0, 0, 0.1f, 2.2f, 0xFFFFFFFF, "Boom"});
    }
    for (int i = 0; i < 40; i++) g.particles.push_back({100.0f + i * 3, 140.0f, 20, -30, 0.7f, 1.0f, 0xFF804020, 1.5f});
    Proj p; p.x = 100; p.y = 100; p.vx = 40; p.vy = -20; p.item = MISSILE; p.color = 0xFFFFFFFF;
    p.trail.push_back({90, 102}); p.trail.push_back({95, 101});
    g.projs.push_back(p);
    float x0 = g.tanks[0].x, y0 = g.tanks[0].y, hp0 = g.tanks[0].hp;
    int solidBefore = solidCount(g.terrain);
    for (int guard = 0; guard < 3 && app.videoPreset() != 0; guard++) app.menu.items[0].change(+1);
    CHECK(app.videoPreset() == 0, "performance preset available for smoke render");
    for (int preset = 0; preset < 3; preset++) {
        CHECK(app.videoPreset() == preset, "preset %d reachable", preset);
        app.screen = Screen::Title; app.update(0.016f); app.draw();
        app.screen = Screen::Menu; app.openMenu(MenuId::Video); app.draw();
        app.screen = Screen::Shop; app.draw();
        app.screen = Screen::Play; app.game = g; app.game.assetDir = assets;
        app.overlay = Overlay::None; app.update(0.016f); app.draw();
        app.overlay = Overlay::Panel; app.draw();
        app.overlay = Overlay::System; app.openMenu(MenuId::System); app.draw();
        app.overlay = Overlay::None; app.screen = Screen::RoundEnd; app.draw();
        CHECK(app.ren.pixels() != nullptr && app.ren.W > 0 && app.ren.H > 0, "preset %d framebuffer valid", preset);
        app.openMenu(MenuId::Video);
        for (int guard = 0; guard < 3 && app.videoPreset() != (preset + 1) % 3; guard++) app.menu.items[0].change(+1);
    }
    CHECK(std::fabs(g.tanks[0].x - x0) < 0.001f && std::fabs(g.tanks[0].y - y0) < 0.001f, "smoke draw does not move tanks");
    CHECK(std::fabs(g.tanks[0].hp - hp0) < 0.001f, "smoke draw does not alter HP");
    CHECK(solidCount(g.terrain) == solidBefore, "smoke draw does not alter terrain");
    setI18n(prevI18n);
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
static void testUnitConversionsAndScaling() {
    std::printf("[units] conversion constants and scaleFactor (math-only, not DOS-measured)\n");
    // World is 640px wide vs original 320px.
    CHECK(std::fabs(PhysParams::WORLD_SCALE - 2.0f) < 1e-6f, "world scale");
    CHECK(std::fabs(kWorldScale - PhysParams::WORLD_SCALE) < 1e-6f, "config/world scale match");
    // Original confirmed formulas (from binary notes in code comments):
    // position += velocity * 0.02 per frame; velocity = power*(cos,sin).
    // => speed = WORLD_SCALE * 0.02 * ORIGINAL_FPS px/sec per power unit.
    CHECK(std::fabs(PhysParams::SPEED_PER_POWER - 1.2f) < 1e-6f, "speed per power");
    // gravity: velocity.y -= 50 * GRAVITY_SETTING per frame.
    // => WORLD_SCALE * (50*0.02) * ORIGINAL_FPS^2 = 1800 px/sec^2 per setting.
    CHECK(std::fabs(PhysParams::GRAVITY_PER_SETTING - 1800.0f) < 1e-6f, "gravity per setting");
    // wind: velocity.x += WIND/40 per frame => 0.9 px/sec^2 per wind unit.
    CHECK(std::fabs(PhysParams::WIND_PER_UNIT - 0.9f) < 1e-6f, "wind per unit");
    CHECK(std::fabs(PhysParams::WIND_PER_UNIT - PhysParams::GRAVITY_PER_SETTING / 2000.0f) < 1e-6f, "wind/gravity ratio");

    // scaleFactor applies world scale once, then user explosion-scale option.
    CHECK(std::fabs(scaleFactor(0) - 2.0f) < 1e-6f, "scale normal");
    CHECK(std::fabs(scaleFactor(1) - 2.6f) < 1e-6f, "scale medium");
    CHECK(std::fabs(scaleFactor(2) - 3.4f) < 1e-6f, "scale large");

    // Sanity: default settings produce expected phys params.
    Game g = makeGame(2, AiType::Human, 123);
    g.startRound(); // re-applies from settings
    CHECK(std::fabs(g.phys.gravity - g.set.gravity * PhysParams::GRAVITY_PER_SETTING) < 1e-4f, "gravity wiring");
    CHECK(std::fabs(g.phys.windAccel - g.wind * PhysParams::WIND_PER_UNIT) < 1e-4f, "wind wiring");
    CHECK(std::fabs(g.phys.viscosity - float(g.set.airViscosity)) < 1e-6f, "viscosity wiring");
}

static void testFixedTimestepIndependence() {
    std::printf("[physics] fixed timestep/frame-rate independence (math-only, not DOS-measured)\n");
    auto run = [&](float dt, int frames) {
        Game g = makeGame(2, AiType::Human, 77);
        g.wind = 0; g.phys.windAccel = 0; g.phys.viscosity = 0; g.phys.gravity = 360.0f;
        g.roundWalls = Walls::None; g.phys.walls = Walls::None;
        g.terrain = Terrain();
        for (int y = 330; y < FIELD_H; y++) for (int x = 0; x < FIELD_W; x++) g.terrain.cell[y * FIELD_W + x] = 0xFF804020;
        // Place tanks out of the way.
        g.tanks[0].x = 20; g.tanks[0].y = 329; g.tanks[0].alive = true;
        g.tanks[1].x = 620; g.tanks[1].y = 329; g.tanks[1].alive = true;
        g.current = 0; g.state = State::Aiming;
        g.players[0].inv[MISSILE] = 5; g.tanks[0].weapon = MISSILE; g.tanks[0].angle = 45; g.tanks[0].power = 300;
        g.fire(FireParams{});
        for (int i = 0; i < frames && g.state == State::Projectiles; i++) g.update(dt);
        // return impact/log state via last valid impact if available; else projectile pos
        float ix = -999, iy = -999;
        if (g.lastImpactValid) { ix = g.lastImpact.x; iy = g.lastImpact.y; }
        else if (!g.projs.empty()) { ix = g.projs.front().x; iy = g.projs.front().y; }
        return std::pair<float,float>(ix, iy);
    };

    // Same simulated time (2 seconds), different render FPS.
    auto a = run(1.0f / 60.0f, 120);   // 60 FPS
    auto b = run(1.0f / 30.0f, 60);    // 30 FPS
    auto c = run(1.0f / 120.0f, 240);  // 120 FPS
    std::printf("  impact/pos 60fps=(%.2f,%.2f) 30fps=(%.2f,%.2f) 120fps=(%.2f,%.2f)\n", a.first,a.second,b.first,b.second,c.first,c.second);
    CHECK(std::fabs(a.first - b.first) < 0.01f && std::fabs(a.second - b.second) < 0.01f, "30fps matches 60fps");
    CHECK(std::fabs(a.first - c.first) < 0.01f && std::fabs(a.second - c.second) < 0.01f, "120fps matches 60fps");

    // timeScale changes real-time playback speed only (fewer/more ticks per real frame),
    // not the per-tick trajectory. With same real dt*frames and timeScale applied, compare
    // to manual equivalent: half timeScale for twice frames gives same result.
    auto runScaled = [&](float dt, int frames, float timeScale) {
        Game g = makeGame(2, AiType::Human, 77);
        g.wind = 0; g.phys.windAccel = 0; g.phys.viscosity = 0; g.phys.gravity = 360.0f;
        g.roundWalls = Walls::None; g.phys.walls = Walls::None;
        g.timeScale = timeScale;
        g.terrain = Terrain();
        for (int y = 330; y < FIELD_H; y++) for (int x = 0; x < FIELD_W; x++) g.terrain.cell[y * FIELD_W + x] = 0xFF804020;
        g.tanks[0].x = 20; g.tanks[0].y = 329; g.tanks[0].alive = true;
        g.tanks[1].x = 620; g.tanks[1].y = 329; g.tanks[1].alive = true;
        g.current = 0; g.state = State::Aiming;
        g.players[0].inv[MISSILE] = 5; g.tanks[0].weapon = MISSILE; g.tanks[0].angle = 45; g.tanks[0].power = 300;
        g.fire(FireParams{});
        for (int i = 0; i < frames && g.state == State::Projectiles; i++) g.update(dt);
        float ix = -999, iy = -999;
        if (g.lastImpactValid) { ix = g.lastImpact.x; iy = g.lastImpact.y; }
        else if (!g.projs.empty()) { ix = g.projs.front().x; iy = g.projs.front().y; }
        return std::pair<float,float>(ix, iy);
    };
    auto t1 = runScaled(1.0f/60.0f, 120, 1.0f);
    auto t2 = runScaled(1.0f/60.0f, 240, 0.5f); // half speed, twice real frames => same simulated time
    std::printf("  timescale 1.0/120f=(%.2f,%.2f) 0.5/240f=(%.2f,%.2f)\n", t1.first,t1.second,t2.first,t2.second);
    CHECK(std::fabs(t1.first - t2.first) < 0.01f && std::fabs(t1.second - t2.second) < 0.01f, "timeScale scales playback only");
}

static void testAiGames() {
    std::printf("[ai] full games, skill ordering\n");
    // 1) FFA smoke: all AI types play complete rounds in a mixed match.
    //    This checks operability/state-machine stability, not a fragile win ranking.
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
    CHECK(rounds == 10, "all FFA rounds completed");
    CHECK(wins[0] < rounds / 4, "Moron rarely wins FFA smoke");

    // 2) Isolated 1v1 sanity: each aimed AI must beat Moron over deterministic seeds.
    //    This is a skill/operability sanity check (not a balance proof). Threshold is
    //    conservative (65%) to tolerate terrain/wind variance while still requiring
    //    clear advantage over random aiming.
    struct Pair { AiType ai; int minWins; };
    Pair pairs[] = {{AiType::Shooter, 26}, {AiType::Tosser, 26}, {AiType::Spoiler, 26}, {AiType::Cyborg, 26}};
    const int N = 40;
    for (const Pair& p : pairs) {
        int aiWins = 0, moronWins = 0, done = 0;
        for (int seed = 1; seed <= N; seed++) {
            Settings s; s.numPlayers = 2; s.rounds = 1; s.initialCash = 100000;
            s.percentMountains = (seed % 3 == 0) ? 100 : 0; s.maxWind = 150; s.walls = Walls::Wrap;
            Game g(seed * 2654435761u); g.assetDir = assets;
            std::vector<Player> pl(2);
            pl[0].name = "Moron";  pl[0].ai = AiType::Moron;
            pl[1].name = aiName(p.ai); pl[1].ai = p.ai;
            g.newGame(s, pl); g.aiBuy(0); g.aiBuy(1); g.startRound();
            int guard = 0;
            while (g.state != State::RoundOver && guard++ < 400) {
                if (g.state == State::Aiming) g.aiAct();
                g.runUntilIdle();
            }
            CHECK(g.state == State::RoundOver, "1v1 %s vs Moron finished (seed %d)", aiName(p.ai), seed);
            if (g.state == State::RoundOver) {
                done++;
                if (g.lastRoundWinner == 1) aiWins++;
                else if (g.lastRoundWinner == 0) moronWins++;
            }
        }
        std::printf("  1v1 %-10s vs Moron: %d/%d wins (moron %d, draws %d)\n", aiName(p.ai), aiWins, done, moronWins, done - aiWins - moronWins);
        CHECK(done == N, "all 1v1 rounds completed for %s", aiName(p.ai));
        CHECK(aiWins >= p.minWins, "%s should clearly beat Moron in isolated 1v1 (%d/%d)", aiName(p.ai), aiWins, N);
    }
}

static void testTypography() {
    std::printf("[render/type] font coverage, cell metrics, text layer\n");
    Renderer r;
    CHECK(r.loadFonts(assets + "/fonts"), "UI fonts load");
    if (!r.typeface()) return;
    for (const char* lang : {"en", "ru"}) {
        std::ifstream in(assets + "/lang/" + lang + ".txt");
        std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        size_t i = 0; uint32_t cp = 0; int missing = 0;
        while (i < all.size()) { decodeUtf8(all, i, cp); if (cp >= 32 && !r.typeface()->has(cp)) missing++; }
        CHECK(!all.empty() && missing == 0, "%s: every character has a glyph in both weights (%d missing)", lang, missing);
    }
    CHECK(r.textW("Ab\xD0\x96", 2) == 36, "layout keeps 6 units per character");

    const std::string s = "Hello \xD0\x9C\xD0\xB8\xD1\x80";
    std::vector<uint32_t> first;
    for (int q = 0; q < 2; q++) {   // glyphs must not depend on any quality setting
        r.setPresentation(q ? GfxMode::Enhanced : GfxMode::Classic, ScreenRes::HD720, q ? FontQuality::Smooth : FontQuality::Standard,
                          q ? DetailQuality::High : DetailQuality::Standard, q ? DetailQuality::High : DetailQuality::Standard);
        r.setTextLayer(2880, 1620); r.beginText();
        r.text(10, 10, s, rgb(255, 255, 255));
        if (!q) first = r.textLayer(); else CHECK(first == r.textLayer(), "text identical across quality presets");
    }
    int solid = 0, soft = 0;
    for (uint32_t p : r.textLayer()) { uint32_t a = p >> 24; if (a > 240) solid++; else if (a > 0) soft++; }
    CHECK(solid > 100 && soft > 100, "anti-aliased glyphs with solid stems (%d solid, %d soft)", solid, soft);
    r.rect(0, 0, FIELD_W, FIELD_H, rgb(0, 0, 0), 1.0f);
    int visible = 0;
    for (uint32_t p : r.textLayer()) visible += (p >> 24) != 0;
    CHECK(visible == 0, "an opaque panel drawn later hides the text");
}

static void testTooltips() {
    std::printf("[app/tooltip] delay, restart, dismissal, texts, placement\n");
    App a(assets, "", 5);
    auto key = [&](Key k) { InputEvent e; e.type = InputEvent::KeyDown; e.key = k; a.event(e); e.type = InputEvent::KeyUp; a.event(e); };
    auto mouse = [&](float x, float y, InputEvent::Type t = InputEvent::MouseMove) { InputEvent e; e.type = t; e.x = x; e.y = y; e.button = 1; a.event(e); };
    auto wait = [&](float sec) { for (int i = 0; i < int(sec * 100 + 0.5f); i++) a.update(0.01f); };
    key(Key::Enter);
    wait(2); CHECK(!a.tip.visible(), "no tooltip without hover or navigation");
    mouse(320, 132 + 5); wait(0.7f); CHECK(!a.tip.visible(), "hidden before the delay");
    wait(0.2f); CHECK(a.tip.visible(), "shown after the delay");
    mouse(330, 132 + 6); wait(0.02f); CHECK(a.tip.visible(), "moving within the item keeps it");
    mouse(320, 132 + 20); wait(0.02f); CHECK(!a.tip.visible(), "another item restarts the delay");
    wait(0.9f); CHECK(a.tip.visible(), "second item shown");
    mouse(20, 132 + 20); wait(0.02f); CHECK(!a.tip.visible(), "leaving the menu hides it");
    mouse(320, 132 + 20); wait(0.9f); mouse(0, 0, InputEvent::MouseLeave); wait(0.02f); CHECK(!a.tip.visible(), "leaving the window hides it");
    key(Key::Down); wait(0.9f); CHECK(a.tip.visible(), "keyboard selection shows it too");
    key(Key::Escape); wait(0.02f); CHECK(!a.tip.visible(), "Escape dismisses");
    mouse(320, 132 + 3 * 15 + 5); wait(0.9f); mouse(320, 132 + 3 * 15 + 5, InputEvent::MouseDown);
    wait(2); CHECK(a.menu.items.size() == 10 && !a.tip.visible(), "clicking opens the submenu without a stale tooltip");
    a.screen = Screen::Play; a.overlay = Overlay::None; wait(1); CHECK(!a.tip.visible(), "no tooltip once the menu is closed");

    for (const char* lang : {"en", "ru"}) {
        I18n t; CHECK(t.load(assets + "/lang/" + lang + ".txt"), "%s loads", lang);
        setI18n(&t);
        for (MenuId id : {MenuId::Main, MenuId::Players, MenuId::Options, MenuId::Physics, MenuId::Landscape, MenuId::Economy,
                          MenuId::PlayOpts, MenuId::Weapons, MenuId::Video, MenuId::Audio, MenuId::Keys, MenuId::System}) {
            Menu m = a.build(id);
            for (const MenuItem& it : m.items) {
                const std::string text = tr(it.tip);
                CHECK(!it.tip.empty() && text != it.tip, "%s: menu %d item '%s' has a description", lang, int(id), it.label.c_str());
                const size_t lines = wrapText(text, 372).size();
                CHECK(lines >= 1 && lines <= 3, "%s: '%s' wraps to at most 3 lines", lang, it.tip.c_str());
            }
        }
        setI18n(nullptr);
    }
    const Box panel{152, 102, 336, 248}, row{159, 130, 322, 13.5f};
    const Box b = placeTooltip(panel, row, 384, 36, 46);
    CHECK(!b.overlaps(panel) && b.x >= 0 && b.x + b.w <= FIELD_W && b.y >= 46, "tooltip stays clear of a tall menu");
    setI18n(nullptr);   // App a is about to be destroyed
}

static void testSoil() {
    std::printf("[render/soil] determinism and incremental redraw\n");
    Soil a, b;
    const SoilTexel* p = a.get(1280, 720, 2, true);
    const SoilTexel* q = b.get(1280, 720, 2, true);
    CHECK(std::memcmp(p, q, a.bytes()) == 0, "same soil on every run");
    CHECK(a.get(1280, 720, 2, true) == p, "cached, not regenerated per frame");

    Game g(9);
    Settings s;
    std::vector<Player> pl(2);
    g.newGame(s, pl);
    g.startRound();
    for (DetailQuality q2 : {DetailQuality::Standard, DetailQuality::High}) {
        Renderer r;
        r.setPresentation(GfxMode::Enhanced, ScreenRes::HD720, FontQuality::Smooth, q2, q2, FxQuality::Low, false);
        const std::vector<uint32_t> cells = g.terrain.cell;
        r.drawScene(g, 0);
        CHECK(cells == g.terrain.cell, "drawing never changes terrain cells");
        // A crater redrawn through the dirty rectangle must match a full rebuild (no seams).
        Game copy = g;
        g.terrain.carveCircle(300, g.terrain.surfaceY(300) + 6, 14);
        r.drawScene(g, 0);
        copy.terrain = g.terrain;
        Renderer fresh;
        fresh.setPresentation(GfxMode::Enhanced, ScreenRes::HD720, FontQuality::Smooth, q2, q2, FxQuality::Low, false);
        fresh.drawScene(copy, 0);
        int differ = 0;
        for (size_t i = 0; i < r.px.size(); i++) differ += r.px[i] != fresh.px[i];
        CHECK(differ == 0, "incremental crater redraw equals full rebuild (%d pixels differ)", differ);
        g.terrain = copy.terrain;
    }
}

static void testFontSizes() {
    std::printf("[config/type] menu, tank-name and HUD font sizes\n");
    CHECK(fontFactor(FontSize::Large) == 1.0f && fontFactor(FontSize::Medium) == 0.75f && fontFactor(FontSize::Small) == 0.5f, "size factors are 100, 75 and 50 percent");
    Settings d;
    CHECK(d.menuFont == FontSize::Large && d.tankFont == FontSize::Large && d.hudFont == FontSize::Large, "all groups default to Large");

    App a(assets, "", 6);
    const char* tips[] = {"tip.font_menu", "tip.font_tank", "tip.font_hud"};
    FontSize* values[] = {&a.cfg.s.menuFont, &a.cfg.s.tankFont, &a.cfg.s.hudFont};
    Menu video = a.build(MenuId::Video);
    for (int g = 0; g < 3; g++) {
        auto it = std::find_if(video.items.begin(), video.items.end(), [&](const MenuItem& m) { return m.tip == tips[g]; });
        CHECK(it != video.items.end(), "control %d is in the video menu", g);
        if (it == video.items.end()) continue;
        std::vector<std::string> seen;
        for (int step = 0; step < 3; step++) {
            CHECK(int(*values[g]) == step, "group %d offers level %d", g, step);
            for (int o = 0; o < 3; o++) if (o != g) CHECK(*values[o] == FontSize::Large, "group %d leaves group %d alone", g, o);
            seen.push_back(it->value());
            it->change(+1);
        }
        CHECK(*values[g] == FontSize::Large && seen[0] != seen[1] && seen[1] != seen[2] && seen[0] != seen[2], "group %d cycles through three named sizes", g);
    }

    const std::string path = "font_size_test.cfg";
    Config out;
    out.s.menuFont = FontSize::Medium; out.s.tankFont = FontSize::Small; out.s.hudFont = FontSize::Large;
    CHECK(out.save(path), "settings saved");
    Config in;
    in.s.hudFont = FontSize::Small;
    CHECK(in.load(path) && in.s.menuFont == FontSize::Medium && in.s.tankFont == FontSize::Small && in.s.hudFont == FontSize::Large, "all three sizes restored");
    std::remove(path.c_str());

    Renderer r;
    CHECK(r.loadFonts(assets + "/fonts"), "fonts load");
    int heights[3], widths[3];
    for (int i = 0; i < 3; i++) {
        r.textScale = fontFactor(FontSize(i));
        widths[i] = r.textW("HHHHHHHHHH");
        r.setTextLayer(2880, 1620); r.beginText();
        r.text(100, 100, "H", rgb(255, 255, 255), 2, 0, false);
        int top = 1620, bottom = 0;
        for (int y = 0; y < 1620; y++) for (int x = 0; x < 2880; x++) if ((r.textLayer()[size_t(y) * 2880 + x] >> 24) > 127) { top = std::min(top, y); bottom = std::max(bottom, y + 1); }
        heights[i] = bottom - top;
        CHECK(std::fabs((top + bottom) / 2.0f - 107 * 4.5f) < 4.0f, "size %d stays centred on its row", i);
    }
    CHECK(widths[0] == 60 && widths[1] == 45 && widths[2] == 30, "widths scale: %d %d %d", widths[0], widths[1], widths[2]);
    CHECK(std::abs(heights[1] * 4 - heights[0] * 3) <= 8 && std::abs(heights[2] * 2 - heights[0]) <= 4, "glyph heights scale: %d %d %d", heights[0], heights[1], heights[2]);

    Game g;
    g.tanks.assign(6, Tank()); g.players.assign(6, Player()); g.current = 1;
    for (int i = 0; i < 6; i++) { g.tanks[i].x = i < 3 ? 2 + i * 14.0f : 620 - i * 4.0f; g.tanks[i].y = i == 4 ? 30 : 240; g.tanks[i].alive = true; g.tanks[i].hp = 100; g.players[i].name = "Longplayername"; }
    float previous = 1e9f;
    for (int i = 0; i < 3; i++) {
        const float f = fontFactor(FontSize(i));
        const std::vector<Box> hud = hudBoxes(g, f);
        const std::vector<TankLabel> labels = layoutTankLabels(g, -1, hud, f);
        CHECK(labels.size() == 6 && labels[0].box.w < previous, "labels shrink with size %d", i);
        previous = labels[0].box.w;
        for (size_t x = 0; x < labels.size(); x++) {
            for (const Box& h : hud) CHECK(!labels[x].box.overlaps(h), "size %d: label clear of HUD", i);
            for (const Tank& t : g.tanks) CHECK(!labels[x].box.overlaps(tankBounds(t)), "size %d: label clear of tanks", i);
            for (size_t y = x + 1; y < labels.size(); y++) CHECK(!labels[x].box.overlaps(labels[y].box), "size %d: labels apart", i);
        }
    }

    // Menu size reaches the tooltip; the other two groups do not.
    a.openMenu(MenuId::Video);
    for (int i = 0; i < 3; i++) {
        a.cfg.s.menuFont = FontSize(i); a.cfg.s.tankFont = a.cfg.s.hudFont = FontSize::Large;
        InputEvent e; e.type = InputEvent::KeyDown; e.key = Key::Down; a.event(e); e.type = InputEvent::KeyUp; a.event(e);
        for (int n = 0; n < 100; n++) a.update(0.01f);
        a.draw();
        CHECK(a.tip.visible() && a.ren.textScale == fontFactor(FontSize(i)), "tooltip shown at menu size %d", i);
        CHECK(a.ren.hudTextScale == 1.0f && a.ren.tankTextScale == 1.0f, "menu size leaves HUD and names at %d", i);
    }
    setI18n(nullptr);
}

static void testStartingEquipment() {
    std::printf("[game/start] $0 and the basic weapon only\n");
    CHECK(Settings().initialCash == 0, "default starting money is $0");
    for (int n = 2; n <= 10; n++) for (int ai = int(AiType::Human); ai <= int(AiType::Unknown); ai++) {
        Game g(100 + n); g.assetDir = assets;
        Settings s; s.numPlayers = n; s.percentMountains = 0;
        std::vector<Player> pl(n);
        for (Player& p : pl) { p.ai = AiType(ai); p.money = 999; p.inv[NUKE] = 5; p.autoDefense = true; }   // stale setup data
        g.newGame(s, pl);
        for (int i = 0; i < n; i++) g.aiBuy(i);
        g.startRound();
        for (int i = 0; i < n; i++) {
            const Player& p = g.players[i];
            int extra = 0;
            for (int k = 0; k < NUM_ITEMS; k++) if (k != BABY_MISSILE) extra += p.inv[k];
            CHECK(p.money == 0 && p.inv[BABY_MISSILE] == 99 && extra == 0 && !p.autoDefense, "player %d/%d (ai %d) starts bare", i, n, ai);
            CHECK(g.tanks[i].weapon == BABY_MISSILE && g.tanks[i].shieldEnergy <= 0 && g.tanks[i].fuel == 0, "tank %d has no equipment", i);
        }
    }
    {   // the real New Game path
        App a(assets, "", 31);
        InputEvent e; e.type = InputEvent::KeyDown; e.key = Key::Enter;
        a.event(e); e.type = InputEvent::KeyUp; a.event(e); e.type = InputEvent::KeyDown; a.event(e);
        CHECK(a.screen == Screen::Play, "with $0 nobody shops before the first turn");
        for (const Player& p : a.game.players) {
            int extra = 0;
            for (int k = 0; k < NUM_ITEMS; k++) if (k != BABY_MISSILE) extra += p.inv[k];
            CHECK(p.money == 0 && extra == 0, "%s received nothing", p.name.c_str());
        }
        setI18n(nullptr);
    }
    {   // AI still shops once it has earned money
        Game g(8); g.assetDir = assets;
        Settings s; s.numPlayers = 2;
        std::vector<Player> pl(2); pl[0].ai = pl[1].ai = AiType::Cyborg;
        g.newGame(s, pl);
        g.players[0].money = 100000;
        g.aiBuy(0);
        CHECK(g.players[0].money < 100000 && g.players[0].inv[MISSILE] > 0, "AI buys with earned money");
    }
    {   // old configuration files
        const std::string path = "cash_test.cfg";
        auto load = [&](const std::string& text) { std::ofstream(path) << text; Config c; c.load(path); return c.s.initialCash; };
        CHECK(load("INITIAL_CASH=100000\n") == 0, "untouched old default upgrades to $0");
        CHECK(load("INITIAL_CASH=50000\n") == 50000, "a chosen amount is kept");
        CHECK(load("PLAYERS=3\n") == 0, "a file without the key uses $0");
        Config c; c.s.initialCash = 100000; c.save(path);
        Config back; back.load(path);
        CHECK(back.s.initialCash == 100000, "$100,000 chosen after the upgrade survives a reload");
        std::remove(path.c_str());
    }
}

static int extraItems(const Player& p) {
    int n = 0;
    for (int k = 0; k < NUM_ITEMS; k++) if (k != BABY_MISSILE) n += p.inv[k];
    return n;
}

// The state a real New Game produces, then each computer player's first shot.
static void checkLevelStart(App& a, const char* what, bool report) {
    a.startNewGame();
    Game& g = a.game;
    CHECK(a.screen == Screen::Play && g.round == 1, "%s: no shopping before the first turn", what);
    if (g.tanks.size() != g.players.size()) return;   // already failed above; there are no tanks to inspect
    for (size_t i = 0; i < g.players.size(); i++) {
        const Player& p = g.players[i];
        CHECK(p.money == 0 && p.inv[BABY_MISSILE] == 99 && extraItems(p) == 0 && !p.autoDefense, "%s: %s starts bare ($%ld, %d extras)", what, p.name.c_str(), p.money, extraItems(p));
        CHECK(g.tanks[i].weapon == BABY_MISSILE && p.icon != 9, "%s: %s has the basic weapon and an ordinary tank", what, p.name.c_str());
        if (report) std::printf("    %-10s ai=%d icon=%d $%ld baby=%d extras=%d selected=%d\n", p.name.c_str(), int(p.ai), p.icon, p.money, p.inv[BABY_MISSILE], extraItems(p), g.tanks[i].weapon);
    }
    for (size_t i = 0; i < g.players.size(); i++) {
        if (g.players[i].ai == AiType::Human) continue;
        g.current = int(i); g.state = State::Aiming; g.projs.clear();
        g.aiAct();
        CHECK(g.projs.size() == 1 && g.projs[0].item == BABY_MISSILE, "%s: %s fires one basic shot (%zu projectiles)", what, g.players[i].name.c_str(), g.projs.size());
    }
}

static void testProjectileSpeed() {
    std::printf("[game/speed] same path, different pace\n");
    CHECK(Settings().projectileSpeed == 100, "default speed is 100%");
    struct Run { float x = 0, y = 0; int ticks = 0; std::vector<uint32_t> cells; };
    auto fire = [&](int speed, Walls walls) {
        Game g(77); g.assetDir = assets;
        Settings s; s.numPlayers = 2; s.percentMountains = 0; s.walls = walls; s.projectileSpeed = speed;
        std::vector<Player> pl(2);
        g.newGame(s, pl); g.startRound();
        g.tanks[g.current].angle = 60; g.tanks[g.current].power = 550;
        Run r;
        CHECK(g.fire(), "shot fired at %d%%", speed);
        while (g.state == State::Projectiles && r.ticks < 20000) {
            if (!g.projs.empty()) { r.x = g.projs[0].x; r.y = g.projs[0].y; }
            g.tick(); r.ticks++;
        }
        r.cells = g.terrain.cell;
        return r;
    };
    for (Walls w : {Walls::Wrap, Walls::Rubber}) {
        const Run base = fire(100, w);
        for (int speed : {50, 75, 150, 300}) {
            const Run r = fire(speed, w);
            CHECK(r.cells == base.cells, "same crater at %d%%", speed);
            CHECK(std::abs(r.ticks * speed - base.ticks * 100) <= speed + 300, "flight time scales at %d%% (%d vs %d ticks)", speed, r.ticks, base.ticks);
        }
    }
}

static void testTankSize() {
    std::printf("[game/tank-size] 100, 150 and 200 percent\n");
    CHECK(Settings().tankSize == TankSize::Small, "default tank size is Small");
    for (int size = 0; size < 3; size++) {
        const float f = tankSizeFactor(TankSize(size));
        CHECK(f == 1.0f + 0.5f * size, "factor %d", size);
        Game g(5); g.assetDir = assets;
        Settings s; s.numPlayers = 4; s.percentMountains = 0; s.tankSize = TankSize(size);
        std::vector<Player> pl(4); pl[0].ai = AiType::Human; for (int i = 1; i < 4; i++) pl[i].ai = AiType::Cyborg;
        for (int i = 0; i < 4; i++) pl[i].name = "P" + std::to_string(i);   // the save format needs names
        g.newGame(s, pl); g.startRound();
        for (const Tank& t : g.tanks) CHECK(t.scale == f, "every tank, human or computer, has scale %.1f", f);
        const std::vector<Tank> all = g.tanks;
        g.tanks.resize(1);
        Tank& t = g.tanks[0]; t.x = 300; t.y = 200;
        CHECK(t.turretY() == 200 - 7 * f, "firing origin height scales");
        const Vec2 m = g.muzzle(0, 0);
        CHECK(std::fabs(m.x - (300 + 9 * f)) < 0.01f, "barrel length scales");
        CHECK(g.tankAt(300 + 7 * f - 0.1f, 199) == 0 && g.tankAt(300 + 7 * f + 0.1f, 199) == -1, "hitbox width scales");
        CHECK(g.tankAt(300, 200 - 10 * f + 0.1f) == 0 && g.tankAt(300, 200 - 10 * f - 0.1f) == -1, "hitbox height scales");
        CHECK(g.distToTank(300, 200 - 5 * f, 0) == 0.0f, "damage centre follows the hull");
        const Box b = tankBounds(t);
        CHECK(std::fabs(b.w - 13 * f) < 0.01f, "label avoidance box scales");
        g.tanks = all;   // a save needs every tank
        const std::string path = "size_test.sav";
        Game back(1); back.assetDir = assets;
        g.set.projectileSpeed = 175;
        CHECK(g.save(path) && back.load(path), "save and load");
        CHECK(back.set.tankSize == TankSize(size) && back.set.projectileSpeed == 175 && back.tanks[0].scale == f, "saved match keeps size and speed");
        // an older save has no "ext" line
        std::ifstream in(path); std::string line, old;
        while (std::getline(in, line)) if (line.rfind("ext ", 0) != 0) old += line + "\n";
        in.close(); std::ofstream(path) << old;
        CHECK(back.load(path) && back.set.tankSize == TankSize::Small && back.set.projectileSpeed == 100 && back.tanks[0].scale == 1.0f, "older saves load with defaults");
        std::remove(path.c_str());
        Config out, in2; out.s.tankSize = TankSize(size); out.s.projectileSpeed = 50 + size * 125;
        CHECK(out.save("size_test.cfg") && in2.load("size_test.cfg") && in2.s.tankSize == TankSize(size) && in2.s.projectileSpeed == 50 + size * 125, "config keeps size and speed");
        std::remove("size_test.cfg");
    }
}

static void testDialogueAndVisuals() {
    std::printf("[i18n/render] Russian talk, bubble size, barrel, screen switch\n");
    I18n en, ru; en.load(assets + "/lang/en.txt"); ru.load(assets + "/lang/ru.txt");
    for (const char* kind : {"attack", "die"}) {
        std::ifstream in(assets + "/talk_" + kind + ".txt");
        std::string line; int n = 0;
        while (std::getline(in, line)) {
            while (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            setI18n(&en); CHECK(talkLine(kind, n, line) == line, "English %s line %d unchanged", kind, n);
            setI18n(&ru);
            const std::string t = talkLine(kind, n, line);
            bool cyrillic = false, latin = false;
            for (unsigned char c : t) { cyrillic |= c == 0xD0 || c == 0xD1; latin |= std::isalpha(c) && c < 128; }
            CHECK(cyrillic && (!latin || t.find("Scorch") != std::string::npos), "Russian %s line %d", kind, n);
            n++;
        }
        CHECK(n > 50 && ru.map.count(std::string("talk.") + kind + "." + std::to_string(n)) == 0, "one translation per %s line", kind);
    }
    setI18n(&en);

    Game g(4); g.assetDir = assets;
    Settings s; s.numPlayers = 2; s.percentMountains = 0;
    std::vector<Player> pl(2);
    g.newGame(s, pl); g.startRound();
    Renderer r;
    r.loadFonts(assets + "/fonts");
    for (int size = 0; size < 3; size++) {
        r.tankTextScale = fontFactor(FontSize(size));
        g.players[0].name = "HHHH"; g.tanks[0].x = 150; g.tanks[0].y = 200; g.tanks[1].x = 500; g.tanks[1].y = 200;
        g.effects.clear();
        g.effects.push_back({Effect::Text, 420, 100, 0, 0, 0, 0, 2.2f, 0xFFFFFFFF, "HHHH"});
        r.setTextLayer(2880, 1620); r.beginText();
        r.drawHud(g, -1);
        auto height = [&](uint32_t colour, int x0, int x1) {
            int top = 1620, bottom = 0;
            for (int y = 250; y < 1620; y++) for (int x = x0; x < x1; x++) {
                const uint32_t p = r.textLayer()[size_t(y) * 2880 + x];
                if ((p >> 24) > 200 && (p & 0xFFFFFF) == (colour & 0xFFFFFF)) { top = std::min(top, y); bottom = std::max(bottom, y + 1); }
            }
            return bottom - top;
        };
        const int name = height(g.players[0].color, 0, 1400), speech = height(rgb(20, 20, 28), 1400, 2880);
        CHECK(name > 5 && std::abs(name - speech) <= 1, "bubble glyphs match name glyphs at size %d (%d vs %d)", size, speech, name);
    }

    // The aiming connector, ring and dots: never on a human's tank, unchanged for computers.
    g.effects.clear(); g.state = State::Aiming;
    g.players[0].ai = AiType::Human; g.players[1].ai = AiType::Cyborg;
    for (int who = 0; who < 2; who++) {
        Renderer a, b;
        a.setPresentation(GfxMode::Enhanced, ScreenRes::HD720, FontQuality::Smooth, DetailQuality::Standard, DetailQuality::Standard, FxQuality::Low, false);
        b.setPresentation(GfxMode::Enhanced, ScreenRes::HD720, FontQuality::Smooth, DetailQuality::Standard, DetailQuality::Standard, FxQuality::Low, false);
        // Same tank to move in both frames; only the aiming state differs.
        g.current = who;
        g.state = State::Aiming; a.drawScene(g, 0);
        g.state = State::Settling; b.drawScene(g, 0);
        g.state = State::Aiming;
        const Vec2 mz = g.muzzle(who, g.tanks[who].angle);
        int differ = 0, far = 0;
        for (int y = 0; y < a.H; y++) for (int x = 0; x < a.W; x++)
            if (a.px[size_t(y) * a.W + x] != b.px[size_t(y) * a.W + x]) {
                differ++;
                far += std::fabs(x / float(a.S) - mz.x) > 14 || std::fabs(y / float(a.S) - mz.y) > 14;
            }
        if (who == 0) CHECK(differ == 0, "human tank has no barrel extension (%d pixels)", differ);
        else CHECK(differ > 0 && far == 0, "computer tank keeps its aiming visuals at the muzzle (%d pixels, %d elsewhere)", differ, far);
    }

    App app(assets, "", 3);
    auto key = [&](Key k) { InputEvent e; e.type = InputEvent::KeyDown; e.key = k; app.event(e); e.type = InputEvent::KeyUp; app.event(e); };
    key(Key::Enter); app.update(1 / 60.0f); app.draw();
    const uint32_t first = app.ren.px[0];
    for (int i = 0; i < 60; i++) app.update(1 / 60.0f);
    app.draw();
    CHECK(app.ren.px[0] == first, "a new screen is shown at once, with no fade or curtain");
    setI18n(nullptr);
}

// Russian name expected for every internal item id, written against the enum, not file order.
static const std::pair<int, const char*> kRussianItems[] = {
    {BABY_MISSILE, "Малая ракета"},
    {MISSILE, "Ракета"},
    {BABY_NUKE, "Малая атомная бомба"},
    {NUKE, "Атомная бомба"},
    {LEAP_FROG, "Прыгун"},
    {FUNKY_BOMB, "Фанки-бомба"},
    {MIRV, "MIRV (разделяющаяся)"},
    {DEATHS_HEAD, "Мёртвая голова"},
    {NAPALM, "Напалм"},
    {HOT_NAPALM, "Горячий напалм"},
    {TRACER, "Трассер"},
    {SMOKE_TRACER, "Дымовой трассер"},
    {BABY_ROLLER, "Малый каток"},
    {ROLLER, "Каток"},
    {HEAVY_ROLLER, "Тяжёлый каток"},
    {RIOT_CHARGE, "Расчистной заряд"},
    {RIOT_BLAST, "Расчистной взрыв"},
    {RIOT_BOMB, "Расчистная бомба"},
    {HEAVY_RIOT_BOMB, "Тяж. расчист. бомба"},
    {BABY_DIGGER, "Малый копатель"},
    {DIGGER, "Копатель"},
    {HEAVY_DIGGER, "Тяжёлый копатель"},
    {BABY_SANDHOG, "Малый пескорой"},
    {SANDHOG, "Пескорой"},
    {HEAVY_SANDHOG, "Тяжёлый пескорой"},
    {DIRT_CLOD, "Ком грязи"},
    {DIRT_BALL, "Шар грязи"},
    {TON_OF_DIRT, "Тонна грязи"},
    {LIQUID_DIRT, "Жидкая грязь"},
    {DIRT_CHARGE, "Грязевой заряд"},
    {EARTH_DISRUPTER, "Разрушитель грунта"},
    {PLASMA_BLAST, "Плазменный взрыв"},
    {LASER, "Лазер"},
    {HEAT_GUIDANCE, "Тепловая наводка"},
    {BALLISTIC_GUIDANCE, "Баллист. наводка"},
    {HORZ_GUIDANCE, "Гориз. наводка"},
    {VERT_GUIDANCE, "Верт. наводка"},
    {LAZY_BOY, "Лентяй"},
    {PARACHUTE, "Парашют"},
    {BATTERY, "Батарея"},
    {MAG_DEFLECTOR, "Маг. дефлектор"},
    {SHIELD, "Щит"},
    {FORCE_SHIELD, "Силовой щит"},
    {HEAVY_SHIELD, "Тяжёлый щит"},
    {SUPER_MAG, "Супермаг"},
    {AUTO_DEFENSE, "Автозащита"},
    {FUEL_TANK, "Топливный бак"},
    {CONTACT_TRIGGER, "Контактный взрыватель"},
};

static void testItemNames() {
    std::printf("[i18n/items] names follow item ids, purchases follow names\n");
    const int n = int(sizeof kRussianItems / sizeof *kRussianItems);
    CHECK(n == NUM_ITEMS, "a Russian name for every id");
    I18n en, ru; en.load(assets + "/lang/en.txt"); ru.load(assets + "/lang/ru.txt");
    std::vector<std::string> seen;
    for (int id = 0; id < NUM_ITEMS; id++) {
        const std::string key = "item." + std::to_string(id);
        CHECK(en.t(key) == item(id).name, "English id %d is %s (got %s)", id, item(id).name, en.t(key).c_str());
        CHECK(kRussianItems[id].first == id && ru.t(key) == kRussianItems[id].second, "Russian id %d (%s) is %s (got %s)", id, item(id).name, kRussianItems[id].second, ru.t(key).c_str());
        CHECK(std::find(seen.begin(), seen.end(), ru.t(key)) == seen.end(), "Russian name of id %d is unique", id);
        seen.push_back(ru.t(key));
    }
    for (int id = NUM_ITEMS; id < NUM_ITEMS + 16; id++)
        CHECK(!en.has("item." + std::to_string(id)) && !ru.has("item." + std::to_string(id)), "no name for a nonexistent id %d", id);

    // Buy every listed row with Enter: only that item's count and price may change.
    for (const char* lang : {"en", "ru"}) {
        App a(assets, "", 12);
        a.cfg.s.language = lang;
        I18n tr_; tr_.load(assets + "/lang/" + lang + ".txt");
        openShopAfterRound(a, 100000000);
        setI18n(&tr_);
        CHECK(a.screen == Screen::Shop, "shop open");
        int shopper = -1;
        for (int i = 0; i < int(a.game.players.size()); i++) if (a.game.players[i].ai == AiType::Human) { shopper = i; break; }
        auto key = [&](Key k) { InputEvent e; e.type = InputEvent::KeyDown; e.key = k; a.event(e); e.type = InputEvent::KeyUp; a.event(e); };
        int bought = 0;
        for (int group = 0; group < 2; group++) {
            for (int id = group ? NUM_WEAPONS : 0; id < (group ? NUM_ITEMS : NUM_WEAPONS); id++) {
                if (!a.game.itemAvailable(id)) continue;
                Player& p = a.game.players[shopper];
                p.money = 100000000;
                std::vector<int> before(p.inv, p.inv + NUM_ITEMS);
                const bool can = a.game.canBuy(shopper, id);
                const bool defense = p.autoDefense;
                key(Key::Enter);
                // Auto Defense is a switch on the player, not an inventory count.
                CHECK(p.autoDefense == (defense || (can && id == AUTO_DEFENSE)), "%s: Auto Defense changes only from its own row", lang);
                for (int k = 0; k < NUM_ITEMS; k++)
                    CHECK((p.inv[k] > before[k]) == (can && k == id && id != AUTO_DEFENSE), "%s: row '%s' buys only its own item (id %d changed %d)", lang, tr("item." + std::to_string(id)).c_str(), id, k);
                bought += can;
                key(Key::Down);
            }
            key(Key::Tab);
        }
        CHECK(bought > 30, "%s: rows were bought (%d)", lang, bought);
        setI18n(nullptr);
    }
}

static void testAiStartingEquipment() {
    std::printf("[app/ai-start] every new match: $0, Baby Missile, one projectile\n");
    const std::string path = "ai_start_test.cfg";
    const char* files[] = {"", "INITIAL_CASH=100000\n", "INITIAL_CASH=1000000\nCASH_DEFAULT_VERSION=2\n", "INITIAL_CASH=50000\nDIFFICULTY=2\n"};
    for (const char* text : files) for (int n : {2, 5, 10}) for (int order = 0; order < 4; order++) {
        std::ofstream(path) << text << "PLAYERS=" << n << "\nPLAY_ORDER=" << order << "\n";
        App a(assets, path, 500u + n * 10 + order);
        checkLevelStart(a, "config", false);
        setI18n(nullptr);
    }
    std::remove(path.c_str());
    for (int ai = int(AiType::Moron); ai <= int(AiType::Unknown); ai++) for (int difficulty = 0; difficulty < 3; difficulty++) {
        App a(assets, "", 900u + ai * 3 + difficulty);
        a.cfg.s.numPlayers = 4;
        Menu players = a.build(MenuId::Players);   // the real difficulty control
        for (int k = 0; k < 3 && a.cfg.s.difficulty != difficulty; k++) players.items[1].change(+1);
        CHECK(a.cfg.s.difficulty == difficulty, "difficulty %d selected", difficulty);
        checkLevelStart(a, "menu difficulty", false);
        for (int i = 1; i < 10; i++) a.setup[i].ai = AiType(ai);
        checkLevelStart(a, "ai type", false);
        setI18n(nullptr);
    }

    // Full matches with computer players only, driven by the normal update loop.
    App a(assets, "", 4711);
    a.cfg.s.numPlayers = 6; a.cfg.s.rounds = 4; a.cfg.s.percentMountains = 0; a.cfg.s.fastComputers = true;
    const AiType kinds[] = {AiType::Shooter, AiType::Poolshark, AiType::Tosser, AiType::Chooser, AiType::Spoiler, AiType::Cyborg};
    for (int i = 0; i < 6; i++) a.setup[i].ai = kinds[i];
    std::printf("  full match, first round:\n");
    checkLevelStart(a, "full match", true);
    a.startNewGame();
    int firstRoundShots = 0, badShots = 0, bought = 0, advancedShots = 0;
    State last = a.game.state;
    for (int frame = 0; frame < 60 * 60 * 30 && a.screen != Screen::GameEnd; frame++) {
        a.update(1.0f / 60);
        Game& g = a.game;
        if (g.state == State::Projectiles && last == State::Aiming && !g.projs.empty()) {
            if (g.round == 1) { firstRoundShots++; badShots += g.projs.size() != 1 || g.projs[0].item != BABY_MISSILE; }
            else advancedShots += g.projs[0].item != BABY_MISSILE;
        }
        last = g.state;
        if (a.screen == Screen::RoundEnd) {
            InputEvent e; e.type = InputEvent::KeyDown; e.key = Key::Enter; a.event(e);
            e.type = InputEvent::KeyUp; a.event(e);
            for (const Player& p : a.game.players) bought += extraItems(p) > 0;
            last = a.game.state;
        }
    }
    std::printf("    first-round shots=%d non-basic=%d, later purchases=%d, later special shots=%d\n", firstRoundShots, badShots, bought, advancedShots);
    CHECK(firstRoundShots > 0 && badShots == 0, "first round uses only single Baby Missiles");
    CHECK(a.screen == Screen::GameEnd, "full match reaches the end");
    CHECK(bought > 0 && advancedShots > 0, "computers buy with earned money and use what they bought");
    setI18n(nullptr);
}

static void testKeyboardAiming() {
    std::printf("[app/aim] tap, hold, frame rate, limits\n");
    App a(assets, "", 31);
    auto send = [&](InputEvent::Type t, Key k) { InputEvent e; e.type = t; e.key = k; a.event(e); };
    auto down = [&](Key k) { send(InputEvent::KeyDown, k); };
    auto up = [&](Key k) { send(InputEvent::KeyUp, k); };
    down(Key::Enter); up(Key::Enter); down(Key::Enter); up(Key::Enter);
    CHECK(a.screen == Screen::Play, "match started");
    a.game.players[a.game.current].ai = AiType::Human;
    a.update(0.01f);
    Tank& t = a.game.tanks[a.game.current];
    auto reset = [&] { t.angle = 90; t.power = 400; };
    auto run = [&](float sec, int fps) { for (int i = 0; i < int(sec * fps + 0.5f); i++) a.update(1.0f / fps); };

    reset(); down(Key::Up); up(Key::Up); run(1, 60);
    CHECK(t.power == 401, "a tap shorter than a frame is one power step (%d)", t.power);
    reset(); down(Key::Left); run(0.25f, 60); up(Key::Left); run(1, 60);
    CHECK(t.angle == 91, "a short press is one degree (%d)", t.angle);
    reset(); down(Key::Up); for (int i = 0; i < 10; i++) down(Key::Up); up(Key::Up);
    CHECK(t.power == 401, "OS key repeat adds nothing (%d)", t.power);
    for (int fps : {20, 60, 144}) {
        reset(); down(Key::Up); down(Key::Left); run(2.3f, fps); up(Key::Up); up(Key::Left); run(0.1f, fps);
        CHECK(std::abs(t.power - 501) <= 1 && std::abs(t.angle - 121) <= 1, "2.3 s hold at %d fps: power %d, angle %d", fps, t.power, t.angle);
    }
    reset(); down(Key::LShift); down(Key::Up); run(1.3f, 60); up(Key::Up); up(Key::LShift);
    CHECK(std::abs(t.power - 411) <= 1, "Shift is finer (%d)", t.power);
    reset(); down(Key::LAlt); down(Key::Up); run(1, 60); up(Key::Up); up(Key::LAlt);
    CHECK(t.power == 401, "Alt remains a single step (%d)", t.power);
    t.angle = 179; down(Key::Left); run(2, 60); up(Key::Left);
    CHECK(t.angle == 180, "angle limit kept");
    t.power = 1; down(Key::Down); run(2, 60); up(Key::Down);
    CHECK(t.power == 0, "power floor kept");
    reset(); a.overlay = Overlay::Inventory; down(Key::Up); run(1, 60); up(Key::Up);
    CHECK(t.power == 400, "keys used by a panel do not aim (%d)", t.power);
    a.overlay = Overlay::None;
    setI18n(nullptr);
}

static void testHudLayout() {
    std::printf("[render/layout] tank labels and HUD rows\n");
    Game g;
    g.state = State::Aiming;
    const float xs[] = {2, 300, 318, 336, 354, 638, 600, 150, 30, 30};
    const float ys[] = {200, 240, 236, 244, 240, 120, 30, 45, 358, 6};
    for (int n : {2, 6, 10}) {
        g.tanks.assign(n, Tank()); g.players.assign(n, Player());
        for (int i = 0; i < n; i++) {
            g.tanks[i].x = xs[i]; g.tanks[i].y = ys[i]; g.tanks[i].alive = true; g.tanks[i].hp = 100;
            g.tanks[i].chuteOpen = i == 2; g.players[i].name = "Longplayername";
        }
        g.current = 1;
        std::vector<Box> blocked = hudBoxes(g);
        std::vector<TankLabel> labels = layoutTankLabels(g, n - 1, blocked);
        CHECK(int(labels.size()) == (n <= 6 ? n : 2), "expected label count for %d tanks", n);
        for (size_t a = 0; a < labels.size(); a++) {
            const Box& b = labels[a].box;
            CHECK(b.x >= 0 && b.x + b.w <= FIELD_W && b.y >= 0 && b.y + b.h <= FIELD_H, "label %d stays on screen (%d tanks)", labels[a].tank, n);
            for (const Box& h : blocked) CHECK(!b.overlaps(h), "label %d clear of the HUD (%d tanks)", labels[a].tank, n);
            for (const Tank& t : g.tanks) CHECK(!b.overlaps(tankBounds(t)), "label %d clear of tanks (%d tanks)", labels[a].tank, n);
            for (size_t c = a + 1; c < labels.size(); c++) CHECK(!b.overlaps(labels[c].box), "labels do not overlap (%d tanks)", n);
        }
    }
    std::vector<std::string> f{"Max:1000", "Bat:99", "Para:99(off)", "Shield:Mag Deflector 100%", "Guid:Ballistic Guidance", "Trig:99(on)", "Fuel:9999"};
    std::vector<RowItem> row = layoutRow(f, 8, FIELD_W - 16.0f);
    for (size_t i = 0; i < row.size(); i++) {
        float end = row[i].x + textWidth5x7(row[i].text, 1);
        CHECK(end <= (i + 1 < row.size() ? row[i + 1].x - 4 + 0.01f : FIELD_W - 8.0f + 0.01f), "HUD field %d does not collide", int(i));
    }
}

static void testAppInputAndFlow() {
    std::printf("[app/input] menu mouse edits, name-edit exit, rebind guard, shop hit rects\n");
    auto key = [](App& a, Key k) {
        InputEvent d; d.type = InputEvent::KeyDown; d.key = k; a.event(d);
        InputEvent u = d; u.type = InputEvent::KeyUp; a.event(u);
    };
    auto click = [](App& a, float x, float y, int button = 1) {
        InputEvent e; e.type = InputEvent::MouseDown; e.x = x; e.y = y; e.button = button; a.event(e);
    };
    I18n* prevI18n = getI18n();
    App a(assets, "", 77);   // App ctor installs its own I18n as the global translator
    a.cfg.s.numPlayers = 4;

    // In-game System menu: hover and wheel, same row geometry as drawMenu (top = 86 in play).
    {
        App g(assets, "", 78);
        g.screen = Screen::Play; g.overlay = Overlay::System;
        g.menu.items.resize(4); g.menu.sel = 0; g.menu.scroll = 0;
        InputEvent e; e.type = InputEvent::MouseMove; e.x = 320; e.y = 86 + 2 * 15 + 4; g.event(e);
        CHECK(g.menu.sel == 2, "mouse hover works in the in-game System menu");
        e.type = InputEvent::Wheel; e.wheel = -1; g.event(e);
        CHECK(g.menu.sel == 3, "wheel down works in the in-game System menu");
        e.wheel = 1; g.event(e);
        CHECK(g.menu.sel == 2, "wheel up works in the in-game System menu");
    }
    setI18n(&a.i18n);   // the temporary App above owned the global translator

    // Mouse changes in the Players menu must immediately rebuild the visible rows.
    a.openMenu(MenuId::Players);
    int itemsAt4 = int(a.menu.items.size());
    click(a, 320, 135, 3);   // right-click first row: Players 4 -> 3
    CHECK(a.cfg.s.numPlayers == 3, "mouse right-click decreases player count");
    CHECK(int(a.menu.items.size()) == itemsAt4 - 1, "Players menu rebuilt immediately after mouse edit");
    CHECK(a.menu.sel == 0, "selection preserved after rebuild");

    // Activating name editing then leaving the menu must not swallow later keys.
    click(a, 320, 135 + 3 * 15);   // activate first tank name row
    openShopAfterRound(a, 300000);
    CHECK(a.screen == Screen::Shop, "shop opens after a round");
    key(a, Key::Escape);           // finish shopping
    CHECK(a.screen == Screen::Play, "shop exits to play");
    key(a, Key::F1);               // open System overlay
    CHECK(a.overlay == Overlay::System, "system menu opens after name edit");
    key(a, Key::Down);
    CHECK(a.menu.sel == 1, "name editing state does not leak into system menu");
    key(a, Key::Escape);

    // Mouse clicks during key rebinding must not silently unbind an action.
    a.openMenu(MenuId::Keys);
    key(a, Key::Enter);            // activate first binding (PowerUp primary)
    CHECK(a.overlay == Overlay::Rebind, "rebind overlay active");
    Key before = a.cfg.keys.primary[int(Action::PowerUp)];
    click(a, 320, 200);
    CHECK(a.cfg.keys.primary[int(Action::PowerUp)] == before && a.overlay == Overlay::Rebind, "mouse click cannot unbind a key");
    key(a, Key::Z);
    CHECK(a.cfg.keys.primary[int(Action::PowerUp)] == Key::Z && a.overlay == Overlay::None, "key rebind applies on KeyDown");
    a.cfg.keys.reset();

    // Shop: category tab, row and Done button hit rects match their drawn widgets.
    openShopAfterRound(a, 300000);
    CHECK(a.screen == Screen::Shop, "shop shown for human player");
    std::vector<int> invBefore(a.game.players[0].inv, a.game.players[0].inv + NUM_ITEMS);
    click(a, 344, 48);             // Items/Miscellaneous tab
    click(a, 100, 60);             // first visible catalog row (y=54..67)
    int bought = -1;
    for (int i = 0; i < NUM_ITEMS; i++) if (a.game.players[0].inv[i] > invBefore[i]) { bought = i; break; }
    CHECK(bought >= NUM_WEAPONS, "clicking Items tab switches catalog before purchase (id=%d)", bought);
    click(a, 543, 328);            // [ DONE ] button
    CHECK(a.screen == Screen::Play, "clicking Done button finishes shopping");

    // Controls reference is reachable from the Options menu and dismisses cleanly.
    a.openMenu(MenuId::Options);
    for (int i = 0; i < 10 && a.overlay != Overlay::Help; i++) {
        if (a.menu.items[a.menu.sel].label == tr("menu.options.help")) { key(a, Key::Enter); break; }
        key(a, Key::Down);
    }
    CHECK(a.overlay == Overlay::Help, "controls help opens from Options menu");
    a.draw();
    key(a, Key::Escape);
    CHECK(a.overlay == Overlay::None && a.screen == Screen::Menu, "controls help closes back to menu");
    a.screen = Screen::Play;

    // Control panel: '-' toggles contact trigger (matching its badge), 'T' still closes the panel.
    a.game.state = State::Aiming; a.game.current = 0;
    a.game.players[0].inv[CONTACT_TRIGGER] = 1;
    a.game.tanks[0].trigger = false;
    key(a, Key::T);
    CHECK(a.overlay == Overlay::Panel, "T opens control panel");
    key(a, Key::Minus);
    CHECK(a.game.tanks[0].trigger, "Minus toggles contact trigger inside panel");
    key(a, Key::T);
    CHECK(a.overlay == Overlay::None, "T closes control panel");

    // Round-end results are not dismissed by stray clicks outside the Continue button.
    a.game.massKill();
    a.update(1 / 60.0f);
    CHECK(a.screen == Screen::RoundEnd, "round over shows results");
    click(a, 320, 150);
    CHECK(a.screen == Screen::RoundEnd, "stray click does not skip results");
    click(a, 320, 303);
    CHECK(a.screen != Screen::RoundEnd, "clicking Continue advances after results");
    setI18n(prevI18n);   // App's I18n is stack-local here; never leave a dangling global translator
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) assets = argv[1];
    testMtn(); testTerrainAndTanks(); testBallistics(); testUnitConversionsAndScaling(); testFixedTimestepIndependence(); testProjectileLifecycle(); testWeapons(); testWeaponBehaviors(); testVisualEffectLifecycle(); testShields(); testEconomy(); testConfig(); testAudioStartupMix(); testGraphicsConfigAndPresentation(); testPresentationPresetsAndUi(); testUiLogicAndLocalization(); testTypography(); testTooltips(); testSoil(); testFontSizes(); testStartingEquipment(); testAiStartingEquipment(); testProjectileSpeed(); testTankSize(); testDialogueAndVisuals(); testItemNames(); testKeyboardAiming(); testHudLayout(); testAppInputAndFlow(); testNewGameToShoppingRegression(); testAiGames();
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
            int miss=0; for (auto& kv : a.map) { if (kv.first.rfind("talk.", 0) == 0) continue;   // English talk lines live in talk_*.txt
                if (b.map.find(kv.first)==b.map.end() || b.map.at(kv.first).empty()) miss++; }
            return miss==0;
        };
        CHECK(hasAll(en, ru), "ru has all en keys");
        CHECK(hasAll(ru, en), "en has all ru keys");
        // Every gameplay/log/difficulty/keybinding string shown by the UI must resolve (no raw keys).
        const char* uiKeys[] = {
            "diff.easy","diff.normal","diff.hard",
            "msg.round","msg.wins_round","msg.nobody_survived","msg.mass_kill","msg.retreated","msg.game_loaded",
            "rebind.press_key", "round.status", "round.alive", "round.out",
            "menu.options.help", "help.title", "help.mouse", "help.hud", "help.close",
            "key.action.PowerUp","key.action.PowerDown","key.action.AngleLeft","key.action.AngleRight",
            "key.action.Fire","key.action.NextWeapon","key.action.PrevWeapon","key.action.ControlPanel",
            "key.action.Inventory","key.action.Retreat","key.action.Info","key.action.SystemMenu","key.action.Fullscreen"
        };
        for (const char* k : uiKeys) {
            CHECK(en.has(k) && !en.t(k).empty() && en.t(k) != k, "en resolves %s", k);
            CHECK(ru.has(k) && !ru.t(k).empty() && ru.t(k) != k, "ru resolves %s", k);
        }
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
