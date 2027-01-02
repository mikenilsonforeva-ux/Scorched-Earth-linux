#include "game.h"

namespace se {

namespace {

struct Sol { int angle = 90, power = 500; float err = 1e9f; bool ok = false; };

float landErr(const Game& g, int ti, const Game::Landing& L, float tx, float ty) {
    float e = std::hypot(L.x - tx, L.y - ty);
    const Tank& me = g.tanks[ti];
    if (L.hitTank && L.tank == ti) e += 500;                    // never shoot ourselves
    if (std::hypot(L.x - me.x, L.y - me.y) < 22 * me.scale) e += 120;      // landing on our own head
    return e;
}

// Search (angle, power) minimising miss distance, ignoring viscosity like the original computers.
Sol solve(const Game& g, int ti, float tx, float ty, int amin = 8, int amax = 172) {
    const Tank& me = g.tanks[ti];
    Sol best;
    int maxp = std::max(40, me.maxPower());
    for (int a = amin; a <= amax; a += 5)
        for (int p = 40; p <= maxp; p += 40) {
            auto L = g.predict(g.muzzle(ti, a).x, g.muzzle(ti, a).y, a, p, ti, true, 4);   // coarse, fast pass
            float e = landErr(g, ti, L, tx, ty);
            if (e < best.err) { best = {a, p, e, true}; }
        }
    if (!best.ok) return best;
    Sol c = best;
    for (int a = c.angle - 5; a <= c.angle + 5; a++)
        for (int p = std::max(20, c.power - 40); p <= std::min(maxp, c.power + 40); p += 3) {
            if (a < 0 || a > 180) continue;
            auto L = g.predict(g.muzzle(ti, a).x, g.muzzle(ti, a).y, a, p, ti, true, 2);
            float e = landErr(g, ti, L, tx, ty);
            if (e < best.err) best = {a, p, e, true};
        }
    // exact-step polish around the best candidate
    Sol f = best;
    for (int a = best.angle - 1; a <= best.angle + 1; a++)
        for (int p = std::max(20, best.power - 3); p <= std::min(maxp, best.power + 3); p++) {
            if (a < 0 || a > 180) continue;
            auto L = g.predict(g.muzzle(ti, a).x, g.muzzle(ti, a).y, a, p, ti, true, 1);
            float e = landErr(g, ti, L, tx, ty);
            if (e < f.err || f.err == best.err) { if (e <= f.err) f = {a, p, e, true}; }
        }
    return f;
}

bool enemy(const Game& g, int me, int t) {
    if (t == me || !g.tanks[t].alive) return false;
    if (g.set.teams != Teams::None && g.players[t].team == g.players[me].team) {
        // Vicious teams: once only one team is left everybody is an enemy
        if (g.set.teams != Teams::Vicious) return false;
        int teamsAlive = 0, seen = -1;
        for (size_t i = 0; i < g.tanks.size(); i++) if (g.tanks[i].alive && g.players[i].team != seen) { teamsAlive++; seen = g.players[i].team; }
        return teamsAlive <= 1;
    }
    return true;
}

int pickTarget(const Game& g, int me) {
    const Tank& t = g.tanks[me];
    AiType ty = g.players[me].ai;
    int best = -1; float bs = -1e9f;
    for (size_t i = 0; i < g.tanks.size(); i++) {
        if (!enemy(g, me, int(i))) continue;
        float d = std::hypot(g.tanks[i].x - t.x, g.tanks[i].y - t.y);
        float s = -d;
        if (ty == AiType::Cyborg) {   // weakened, winning, or has attacked us
            s = -d * 0.5f + (100 - g.tanks[i].hp) * 2.0f + g.players[i].wins * 25.0f + g.players[me].grudge[std::min<int>(int(i), 15)] * 3.0f;
            if (g.tanks[i].shieldEnergy > 0) s -= 40;
        }
        if (s > bs) { bs = s; best = int(i); }
    }
    return best;
}

int pickWeapon(Game& g, int me, float dist) {
    const Player& p = g.players[me];
    const Tank& t = g.tanks[me];
    float sf = scaleFactor(g.set.scale);
    if (p.ai == AiType::Moron) return BABY_MISSILE;
    // buried: dig out with a riot charge
    if (g.terrain.solid(int(t.x), int(t.turretY())) || g.terrain.solid(int(t.x), int(t.turretY()) - 4)) {
        if (p.inv[RIOT_BLAST] > 0) return RIOT_BLAST;
        if (p.inv[RIOT_CHARGE] > 0) return RIOT_CHARGE;
    }
    if (dist < 40 && p.inv[PLASMA_BLAST] > 0 && p.inv[BATTERY] >= 3) return PLASMA_BLAST;
    static const int pref[] = {DEATHS_HEAD, NUKE, BABY_NUKE, FUNKY_BOMB, MIRV, LEAP_FROG, MISSILE, ROLLER, BABY_MISSILE};
    for (int id : pref) {
        if (id != BABY_MISSILE && p.inv[id] <= 0) continue;
        float r = std::max(item(id).radius, id == FUNKY_BOMB ? 50 : 0) * sf;
        if (id == DEATHS_HEAD || id == MIRV) r = 40 * sf;   // spread of the warheads
        if (dist > r + 22 || id == BABY_MISSILE) return id;
    }
    return BABY_MISSILE;
}

} // namespace

AiDecision aiDecide(Game& g, int me) {
    AiDecision d;
    Tank& t = g.tanks[me];
    Player& pl = g.players[me];
    Rng& rng = g.rng;
    AiType ty = pl.ai;
    int tg = pickTarget(g, me);
    if (tg < 0) { d.angle = 90; d.power = 300; return d; }
    d.target = tg;
    const Tank& e = g.tanks[tg];
    float tx = e.x, ty2 = e.y - 5 * e.scale;
    bool shielded = e.shieldEnergy > 0 && (ty == AiType::Spoiler || ty == AiType::Cyborg || ty == AiType::Chooser);
    if (shielded) { tx += (t.x < e.x ? -1.0f : 1.0f) * 15.0f * e.scale; ty2 = e.y; }   // manual's tip: hit next to a shield, not on it
    float dist = std::hypot(tx - t.x, ty2 - t.y);
    d.weapon = pickWeapon(g, me, dist);
    d.useShield = ty != AiType::Moron;
    bool right = tx > t.x;
    int maxp = std::max(40, t.maxPower());

    auto moron = [&]() {
        d.angle = right ? rng.range(20, 80) : rng.range(100, 160);
        d.power = rng.range(std::min(250, maxp), maxp);
    };
    auto noisy = [&](Sol s, float angN, float powN) {
        d.angle = int(std::lround(s.angle + rng.uni(-angN, angN)));
        d.power = int(std::lround(s.power * (1 + rng.uni(-powN, powN))));
    };
    auto shooter = [&](float angN, float powN) {
        if (g.lineClear(t.turretX(), t.turretY(), tx, ty2)) {
            // direct fire: keep the arc low
            Sol s = solve(g, me, tx, ty2, right ? 8 : 100, right ? 80 : 172);
            if (s.ok) { noisy(s, angN, powN); return; }
        }
        moron();
    };
    auto spoiler = [&](float angN, float powN) {
        Sol s = solve(g, me, tx, ty2);
        if (s.ok) noisy(s, angN, powN); else moron();
    };
    auto tosser = [&]() {
        if (pl.memValid && pl.memTarget == tg && g.lastImpactValid && g.lastImpactOwner == me && pl.memPower > 0) {
            float range = std::max(30.0f, std::fabs(tx - t.x));
            float miss = (g.lastImpact.x - tx) * (right ? 1 : -1);   // >0 overshoot, <0 short
            float k = std::clamp(-miss / range, -0.6f, 0.6f);
            d.angle = pl.memAngle;
            d.power = int(pl.memPower * (1 + k * 0.55f)) + rng.range(-2, 2);
            if (std::fabs(g.lastImpact.y - ty2) > 60 && std::fabs(miss) < 25) d.angle += (g.lastImpact.y < ty2 ? -3 : 3);  // hit the wrong height: change the arc a bit
        } else moron();
    };

    switch (ty) {
    case AiType::Moron: moron(); break;
    case AiType::Shooter: shooter(3.5f, 0.06f); break;
    case AiType::Poolshark:
        if (g.roundWalls == Walls::Rubber || g.roundWalls == Walls::Padded || g.roundWalls == Walls::Spring) spoiler(1.5f, 0.03f);
        else shooter(3.0f, 0.05f);
        break;
    case AiType::Tosser: tosser(); break;
    case AiType::Chooser:
        if (g.lineClear(t.turretX(), t.turretY(), tx, ty2)) shooter(2.5f, 0.04f);
        else if (pl.memValid && pl.memTarget == tg) tosser();
        else spoiler(2.0f, 0.04f);
        break;
    case AiType::Spoiler: spoiler(0.4f, 0.008f); break;
    case AiType::Cyborg: case AiType::Human: case AiType::Unknown: spoiler(0.25f, 0.006f); break;
    }
    d.angle = std::clamp(d.angle, 0, 180);
    d.power = std::clamp(d.power, 20, maxp);
    return d;
}

} // namespace se
