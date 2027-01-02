#include "game.h"
#include "i18n.h"

namespace se {

BallStatus ballStep(const PhysParams& p, Ball& b, float dt, Walls wm) {
    // Original ordering (2a4a:0b1f): move with the current velocity, then apply
    // air viscosity (per-frame factor 1 - visc/10000), then wind and gravity.
    b.x += b.vx * dt;
    b.y += b.vy * dt;
    if (p.viscosity > 0) {
        // Per original frame z *= (1 - visc/10000).  Convert to this dt.
        float k = std::max(0.0f, 1.0f - (p.viscosity / 10000.0f) * (PhysParams::ORIGINAL_FPS * dt));
        b.vx *= k; b.vy *= k;
    }
    b.vx += p.windAccel * dt;
    b.vy += p.gravity * dt;
    const float W = FIELD_W;
    if (b.x < 0 || b.x >= W) {
        switch (wm) {
        case Walls::Wrap: b.x = std::fmod(b.x + W, W); break;
        case Walls::Concrete: b.x = std::clamp(b.x, 0.0f, W - 1); return BallStatus::WallHit;
        case Walls::Padded: b.x = std::clamp(b.x, 0.0f, W - 1); b.vx *= -0.5f; b.vy *= 0.85f; break;
        case Walls::Rubber: b.x = std::clamp(b.x, 0.0f, W - 1); b.vx = -b.vx; break;
        case Walls::Spring: b.x = std::clamp(b.x, 0.0f, W - 1); b.vx = -b.vx * 1.25f; b.vy *= 1.05f; break;
        default:
            if (b.x < -p.ext || b.x > W + p.ext) return BallStatus::Lost;
            break;
        }
    }
    if (b.y < 0) {
        switch (wm) {
        case Walls::Concrete: b.y = 0; return BallStatus::WallHit;
        case Walls::Padded: b.y = 0; b.vy *= -0.5f; b.vx *= 0.85f; break;
        case Walls::Rubber: b.y = 0; b.vy = -b.vy; break;
        case Walls::Spring: b.y = 0; b.vy = -b.vy * 1.25f; break;
        default:
            if (b.y < -p.ext * 4.0f) return BallStatus::Lost;
            break;
        }
    }
    return BallStatus::Flying;
}

static inline float len(float x, float y) { return std::sqrt(x * x + y * y); }

float Game::groundUnder(float x) const {
    return terrain.surfaceY(int(x));
}

int Game::tankAt(float x, float y, int skip) const {
    for (size_t i = 0; i < tanks.size(); i++) {
        const Tank& t = tanks[i];
        if (!t.alive || int(i) == skip) continue;
        if (std::fabs(x - t.x) <= 7 * t.scale && y >= t.y - 10 * t.scale && y <= t.y + t.scale) return int(i);
    }
    return -1;
}

float Game::distToTank(float x, float y, int t) const {
    // Distance to the tank's centre, less the extra half-size of an enlarged hull, so a shell
    // landing on the edge of a big tank still counts as the close hit it looks like.
    const float s = tanks[t].scale;
    return std::max(0.0f, len(x - tanks[t].x, y - (tanks[t].y - 5 * s)) - 6 * (s - 1));
}

bool Game::lineClear(float x0, float y0, float x1, float y1) const {
    float d = len(x1 - x0, y1 - y0);
    int n = std::max(1, int(d / 2));
    for (int i = 1; i < n; i++) {
        float t = float(i) / n;
        if (terrain.solid(int(x0 + (x1 - x0) * t), int(y0 + (y1 - y0) * t))) return false;
    }
    return true;
}

Game::Landing Game::predict(float x0, float y0, int angle, int power, int ignoreTank, bool ignoreVisc, int dtMul) const {
    PhysParams pp = phys;
    if (ignoreVisc) pp.viscosity = 0;
    float a = angle * PI / 180.0f, v = power * PhysParams::SPEED_PER_POWER;
    Ball b{x0, y0, std::cos(a) * v, -std::sin(a) * v};
    Landing L{x0, y0, false, -1, y0, 0};
    const float dt = PhysParams::DT * dtMul;
    for (int tick = 0; tick < 4000 / dtMul; tick++) {
        float sp = std::max(std::fabs(b.vx), std::fabs(b.vy)) * dt;
        int sub = std::max(1, int(std::ceil(sp)));
        for (int s = 0; s < sub; s++) {
            BallStatus st = ballStep(pp, b, dt / sub, roundWalls);
            L.x = b.x; L.y = b.y; L.apex = std::min(L.apex, b.y);
            if (st == BallStatus::Lost) { L.ticks = tick; return L; }
            if (st == BallStatus::WallHit) { L.ticks = tick; return L; }
            if (tick * dtMul > 6) {   // ignore launch area
                int t = tankAt(b.x, b.y, ignoreTank);
                if (t >= 0) { L.hitTank = true; L.tank = t; L.ticks = tick; return L; }
                if (terrain.solid(int(b.x), int(b.y))) { L.ticks = tick; return L; }
            }
        }
    }
    return L;
}

// ---------------------------------------------------------------- effects helpers
void Game::addSound(Snd s, float x, float vol) {
    sounds.push_back({s, std::clamp((x / FIELD_W) * 2 - 1, -1.0f, 1.0f), vol});
}

void Game::addDebris(float x, float y, float r, uint32_t c) {
    int n = std::min(60, int(r * 0.9f) + 4);
    for (int i = 0; i < n; i++) {
        float a = rng.uni(0, 2 * PI), sp = rng.uni(30, 60 + r * 3);
        Particle p{x, y, std::cos(a) * sp, std::sin(a) * sp - 40, 0, rng.uni(0.5f, 1.3f), c, rng.uni(1, 2.2f)};
        p.life = p.max;
        particles.push_back(p);
    }
    if (particles.size() > 1500) particles.erase(particles.begin(), particles.begin() + 500);
}

std::string talkLine(const char* kind, int index, const std::string& original) {
    const std::string key = std::string("talk.") + kind + "." + std::to_string(index);
    const std::string translated = tr(key);
    return translated == key ? original : translated;
}

void Game::say(int tank, const std::string& t) {
    if (t.empty()) return;
    speech.push_back({tank, t});
    Effect e{Effect::Text, tanks[tank].x, tanks[tank].y - 28 * tanks[tank].scale, 0, 0, 0, 0, 2.2f, 0xFFFFFFFF, t};
    effects.push_back(e);
}

// ---------------------------------------------------------------- damage
void Game::applyScoreDamage(int owner, int victim, float dmg, bool killed) {
    if (owner < 0 || owner >= int(players.size()) || dmg <= 0) return;
    Player& o = players[owner];
    auto pay = [&](long v) { o.money = std::max(0L, o.money + v); o.score += v; };
    if (owner == victim) { if (killed) pay(-10000); return; }
    bool mate = set.teams != Teams::None && players[victim].team == o.team;
    long per = set.scoring == Scoring::Basic ? 0 : 120;
    long kill = set.scoring == Scoring::Basic ? 15000 : 6000;
    if (mate) { pay(-long(dmg * 120)); if (killed) pay(-kill); return; }
    pay(long(dmg * per));
    if (killed) pay(kill);
    o.grudge[0] += 0; players[victim].grudge[std::min(owner, 15)] += int(dmg);
}

void Game::damageTank(int t, float dmg, int owner, bool flame, bool ownShotIgnoresShield) {
    Tank& k = tanks[t];
    if (!k.alive || dmg <= 0) return;
    bool own = (owner == t);
    if (k.shieldEnergy > 0 && !(own && ownShotIgnoresShield && !flame)) {
        float absorbed = std::min(k.shieldEnergy, dmg);
        k.shieldEnergy -= absorbed;
        dmg -= absorbed;
        applyScoreDamage(owner, t, absorbed * 0.5f, false);   // "points every time you damage a tank or shield"
        if (k.shieldEnergy <= 0) { k.shieldType = -1; k.shieldEnergy = 0; }
        addSound(Snd::Shield, k.x, 0.6f);
    }
    if (dmg <= 0) return;
    k.hp -= dmg;
    k.flash = 0.3f;
    if (owner >= 0 && owner != t) k.lastAttacker = owner;
    bool dead = k.hp <= 0;
    applyScoreDamage(owner, t, std::min(dmg, std::max(0.0f, k.hp + dmg)), dead);
    if (k.power > k.maxPower()) k.power = k.maxPower();
    addSound(Snd::Hit, k.x, 0.7f);
    if (dead) killTank(t, owner);
}

void Game::killTank(int t, int owner) {
    Tank& k = tanks[t];
    if (!k.alive) return;
    k.alive = false; k.hp = 0; k.falling = false; k.chuteOpen = false;
    if (!dieTalk.empty() && set.talkingTanks && players[t].ai != AiType::Human) { const int i = rng.range(0, int(dieTalk.size()) - 1); say(t, talkLine("die", i, dieTalk[i])); }
    if (owner >= 0 && owner != t) log = players[owner].name + " " + tr("msg.destroyed") + " " + players[t].name;
    else log = players[t].name + " " + tr("msg.blew_up");
    addSound(Snd::Death, k.x, 1.0f);
    explode(k.x, k.y - 4 * k.scale, 28 * scaleFactor(set.scale), -2, 0.8f);   // wreck explosion; owner -2: no score
}

void Game::explode(float x, float y, float r, int owner, float dmgMul, bool carve, bool fx) {
    if (carve) {
        int removed = terrain.carveCircle(int(x), int(y), r);
        if (removed > 0) addDebris(x, y, r, terrain.at(int(x), std::min(FIELD_H - 1, int(y) + int(r) + 2)) ? terrain.at(int(x), int(y) + int(r) + 2) : terrain.theme[1]);
    }
    if (fx) {
        // Visual-only explosion style: small/normal/large based on radius.
        float style = (r >= 45.0f) ? 2.0f : (r <= 16.0f ? 1.0f : 0.0f);
        float life = 0.40f + r / 140.0f;
        if (style == 2.0f) life += 0.08f;
        effects.push_back({Effect::Explosion, x, y, style, 0, r, 0, life, 0xFFFFE080, ""});
        addSound(r >= 40 ? Snd::ExplodeBig : Snd::Explode, x, std::min(1.0f, 0.4f + r / 80.0f));
    }
    if (!impactRecorded && owner >= 0) { lastImpact = {x, y}; lastImpactValid = true; lastImpactOwner = owner; impactRecorded = true; }
    if (dmgMul <= 0 || r <= 0) return;
    // CONFIRMED original falloff (FUN_4d1e_015a):
    //   if d < R: damage = round((R - d) * 100 / R)
    // so a hit at ground zero always deals 100 HP and the blast fades to 0 at
    // the rim.  dmgMul is only used for the port's internal wreck/ambient
    // explosions; gameplay warheads use 1.0.
    for (size_t i = 0; i < tanks.size(); i++) {
        if (!tanks[i].alive) continue;
        float d = distToTank(x, y, int(i));
        if (d >= r) continue;
        float dmg = std::round((r - d) * 100.0f / r) * dmgMul;
        if (dmg > 0) damageTank(int(i), dmg, owner, false, true);
    }
}

// ---------------------------------------------------------------- firing
bool Game::needsTarget() const {
    if (current < 0) return false;
    const Tank& t = tanks[current];
    if (t.guidance < 0 || t.guidance == HEAT_GUIDANCE) return false;
    int w = t.weapon;
    if (w == MIRV || w == DEATHS_HEAD || w == RIOT_CHARGE || w == RIOT_BLAST || w == PLASMA_BLAST || w == LASER) return false;
    return true;
}
bool Game::needsBatteries() const {
    if (current < 0) return false;
    const Tank& t = tanks[current];
    return (t.weapon == PLASMA_BLAST || t.weapon == LASER) && players[current].inv[BATTERY] > 0;
}

void Game::spawnProj(int ti, const FireParams& fp) {
    Tank& t = tanks[ti];
    Player& pl = players[ti];
    const ItemDef& d = item(t.weapon);
    float sf = scaleFactor(set.scale);
    int shots = 1;
    if (pl.icon == 9 && (t.weapon == MISSILE || t.weapon == BABY_MISSILE)) shots = 3;   // triple-turret tank
    bool useTrig = t.trigger && pl.inv[CONTACT_TRIGGER] > 0;
    if (useTrig) { pl.inv[CONTACT_TRIGGER]--; if (pl.inv[CONTACT_TRIGGER] == 0) t.trigger = false; }
    int guid = -1;
    if (t.guidance >= 0 && needsTarget() ? fp.hasTarget : t.guidance == HEAT_GUIDANCE) {
        guid = t.guidance;
        pl.inv[guid]--; t.guidance = -1;
        if (pl.inv[guid] <= 0) pl.inv[guid] = 0;
    }
    for (int s = 0; s < shots; s++) {
        float ang = t.angle + (shots == 3 ? (s - 1) * 6 : 0);
        int power = t.power;
        if (guid == BALLISTIC_GUIDANCE && fp.hasTarget) {
            // find the power that lands closest to the target for the current angle (ignores viscosity)
            float best = 1e9f; int bp = power;
            for (int pw = 20; pw <= t.maxPower(); pw += 4) {
                Vec2 mz = muzzle(ti, int(ang)); Landing L = predict(mz.x, mz.y, int(ang), pw, ti, true);
                float e = len(L.x - fp.tx, L.y - fp.ty);
                if (e < best) { best = e; bp = pw; }
            }
            power = bp;
        }
        float a = ang * PI / 180.0f, v = power * PhysParams::SPEED_PER_POWER;
        Proj p;
        { Vec2 mz = muzzle(ti, int(ang)); p.x = mz.x; p.y = mz.y; }
        p.vx = std::cos(a) * v; p.vy = -std::sin(a) * v;
        p.item = t.weapon; p.owner = ti; p.radius = d.radius * sf; p.trigger = useTrig;
        p.guidance = guid; p.hasTarget = fp.hasTarget; p.tx = fp.tx; p.ty = fp.ty;
        p.color = pl.color;
        if (t.weapon == LEAP_FROG) p.radius = 20 * sf;
        if (t.weapon == MIRV || t.weapon == DEATHS_HEAD) p.radius = d.p2 * sf;
        projs.push_back(p);
    }
}

bool Game::fire(const FireParams& fp) {
    if (state != State::Aiming || current < 0) return false;
    Tank& t = tanks[current];
    Player& pl = players[current];
    if (!t.alive) return false;
    if (t.weapon != BABY_MISSILE && pl.inv[t.weapon] <= 0) return false;
    if (needsTarget() && !fp.hasTarget) return false;
    if (set.changingWind) wind = std::clamp(wind + rng.range(-10, 10), -set.maxWind, set.maxWind);
    if (set.walls == Walls::Erratic) { static const Walls w[] = {Walls::None, Walls::Concrete, Walls::Padded, Walls::Rubber, Walls::Spring, Walls::Wrap}; roundWalls = w[rng.range(0, 5)]; }
    phys.windAccel = wind * PhysParams::WIND_PER_UNIT;
    int w = t.weapon;
    if (w != BABY_MISSILE) pl.inv[w]--;
    if (w != BABY_MISSILE && pl.inv[w] == 0) { /* keep selected until turn end; fallback below */ }
    if (set.talkingTanks && pl.ai != AiType::Human && !attackTalk.empty() && rng.chance(0.6f)) { const int i = rng.range(0, int(attackTalk.size()) - 1); say(current, talkLine("attack", i, attackTalk[i])); }
    addSound(Snd::Fire, t.x, 0.9f);
    impactRecorded = false;
    shotsInFlightOwner = current;
    const ItemDef& d = item(w);
    switch (d.kind) {
    case WKind::RiotCharge: case WKind::DirtCharge: case WKind::EarthDisrupter: case WKind::Plasma: case WKind::Laser:
        instantWeapon(current, w, fp);
        break;
    default:
        spawnProj(current, fp);
    }
    // out of the selected weapon: fall back
    if (w != BABY_MISSILE && pl.inv[w] <= 0) t.weapon = BABY_MISSILE;
    if (t.weapon == BABY_MISSILE) { /* ok */ }
    state = State::Projectiles;
    settleTicks = 0;
    return true;
}

void Game::instantWeapon(int ti, int w, const FireParams& fp) {
    Tank& t = tanks[ti];
    Player& pl = players[ti];
    const ItemDef& d = item(w);
    float sf = scaleFactor(set.scale);
    float ang = t.angle;
    switch (d.kind) {
    case WKind::RiotCharge: {
        float r = d.radius * sf;
        terrain.carveWedge(int(t.x), int(t.turretY()), r, ang, float(d.p1));
        effects.push_back({Effect::Wedge, t.x, t.turretY(), ang, float(d.p1), r, 0, 0.5f, 0xFFB0A090, ""});
        addDebris(t.x, t.turretY(), r * 0.6f, terrain.theme[1]);
        addSound(Snd::Explode, t.x, 0.8f);
        impactRecorded = true; lastImpact = {t.x, t.y}; lastImpactValid = true; lastImpactOwner = ti;
        break;
    }
    case WKind::DirtCharge: {
        float r = d.p2 * sf * (set.extraDirt ? 1.6f : 1.0f);
        terrain.addWedge(int(t.x), int(t.turretY()), r, ang, float(d.p1), terrain.theme[1]);
        effects.push_back({Effect::Wedge, t.x, t.turretY(), ang, float(d.p1), r, 0, 0.5f, terrain.theme[1], ""});
        addSound(Snd::Dirt, t.x, 0.8f);
        impactRecorded = true; lastImpact = {t.x, t.y}; lastImpactValid = true; lastImpactOwner = ti;
        break;
    }
    case WKind::EarthDisrupter:
        disruptNow = true;
        effects.push_back({Effect::Puff, t.x, t.turretY(), 0, 0, 30, 0, 0.6f, 0xFFC0C0FF, ""});
        addSound(Snd::Dirt, t.x, 0.5f);
        break;
    case WKind::Plasma: {
        int n = std::clamp(fp.batteries, 0, std::min(9, pl.inv[BATTERY]));
        pl.inv[BATTERY] -= n;
        float r = std::min(75.0f, 10.0f + n * 7.2f) * sf;
        effects.push_back({Effect::Plasma, t.x, t.turretY(), 0, 0, r, 0, 0.8f, 0xFF60FF80, ""});
        addSound(Snd::Plasma, t.x, 1.0f);
        for (size_t i = 0; i < tanks.size(); i++) {
            if (int(i) == ti || !tanks[i].alive) continue;
            float dd = distToTank(t.x, t.turretY(), int(i));
            if (dd < r + 6) damageTank(int(i), r * 1.8f * (1 - dd / (r + 6)), ti);
        }
        impactRecorded = true; lastImpact = {t.x, t.y}; lastImpactValid = true; lastImpactOwner = ti;
        break;
    }
    case WKind::Laser: {
        int n = std::clamp(fp.batteries, 0, std::min(9, pl.inv[BATTERY]));
        pl.inv[BATTERY] -= n;
        float a = ang * PI / 180.0f, dx = std::cos(a), dy = -std::sin(a);
        float x = t.x + dx * 10 * t.scale, y = t.turretY() + dy * 10 * t.scale, ex = x, ey = y;
        std::vector<char> hit(tanks.size(), 0);
        for (int s = 0; s < 900; s++) {
            x += dx; y += dy;
            if (x < 0 || x >= FIELD_W || y > FIELD_H) break;
            ex = x; ey = y;
            if (terrain.solid(int(x), int(y))) terrain.carveCircle(int(x), int(y), 1.6f);
            int k = tankAt(x, y, ti);
            if (k >= 0 && !hit[k]) {
                hit[k] = 1;
                float dmg = 14 + n * 9.0f;
                if (tanks[k].shieldType == SUPER_MAG) dmg = 0;      // Super Mag is immune to lasers
                else tanks[k].shieldEnergy = 0, tanks[k].shieldType = -1;   // cuts through shields
                damageTank(k, dmg, ti);
            }
        }
        effects.push_back({Effect::Beam, t.x, t.turretY(), ex, ey, 0, 0, 0.5f, pl.color | 0x00404040, ""});
        addSound(Snd::Laser, t.x, 1.0f);
        impactRecorded = true; lastImpact = {ex, ey}; lastImpactValid = true; lastImpactOwner = ti;
        break;
    }
    default: break;
    }
}

// ---------------------------------------------------------------- projectile simulation
void Game::guide(Proj& p) {
    float sp = len(p.vx, p.vy);
    if (p.guidance == HEAT_GUIDANCE) {
        int best = -1; float bd = 90;
        for (size_t i = 0; i < tanks.size(); i++) {
            if (!tanks[i].alive || int(i) == p.owner) continue;
            float d = distToTank(p.x, p.y, int(i));
            if (d < bd) { bd = d; best = int(i); }
        }
        if (best >= 0) {
            float dx = tanks[best].x - p.x, dy = tanks[best].y - 5 * tanks[best].scale - p.y, d = std::max(1.0f, len(dx, dy));
            float s = std::max(sp, 200.0f);
            p.vx = dx / d * s; p.vy = dy / d * s;
            p.guidance = -2;   // locked: straight line
        }
    } else if (p.guidance == HORZ_GUIDANCE && p.hasTarget) {
        if (p.vy > 0 && p.y >= p.ty) {
            p.vx = (p.tx >= p.x ? 1 : -1) * std::max(sp, 260.0f); p.vy = 0; p.guidance = -2;
        }
    } else if (p.guidance == VERT_GUIDANCE && p.hasTarget) {
        if (std::fabs(p.x - p.tx) < 3 && p.y < p.ty) { p.vx = 0; p.vy = std::max(sp, 300.0f); p.guidance = -2; }
    } else if (p.guidance == LAZY_BOY && p.hasTarget) {
        float dx = p.tx - p.x, dy = p.ty - p.y, d = std::max(1.0f, len(dx, dy));
        float s = std::max(sp, 280.0f);
        // turn towards the target a bit each tick
        float cx = p.vx / std::max(1.0f, sp), cy = p.vy / std::max(1.0f, sp);
        float nx = cx + (dx / d - cx) * 0.06f, ny = cy + (dy / d - cy) * 0.06f, nl = std::max(0.001f, len(nx, ny));
        p.vx = nx / nl * s; p.vy = ny / nl * s;
        p.vy -= phys.gravity * PhysParams::DT;   // cancel gravity: it flies where it is told
        if (d < 5) { p.x = p.tx; p.y = p.ty; impact(p, -1); p.life = -999999; }
    }
}

static bool isMagShield(int t) { return t == MAG_DEFLECTOR || t == SUPER_MAG; }

void Game::stepProj(Proj& p) {
    if (p.life <= -999000) return; // already finished; prevent duplicate processing
    p.life++;
    const float dt = PhysParams::DT;
    if (p.life > 40000) { p.life = -999999; return; }
    if (p.mode == PMode::Rolling) {
        float s0 = terrain.surfaceY(int(p.x) - 2), s1 = terrain.surfaceY(int(p.x) + 2);
        float slope = (s1 - s0) / 4.0f;
        p.vx += slope * 700.0f * dt;
        p.vx *= 1.0f - 0.5f * dt;
        float nx = p.x + std::clamp(p.vx * dt, -3.0f, 3.0f);
        if (nx < 1 || nx >= FIELD_W - 1) { p.vx = -p.vx * 0.3f; nx = std::clamp(nx, 1.0f, FIELD_W - 2.0f); }
        float ns = terrain.surfaceY(int(nx));
        if (p.y - ns > 5 && ns < FIELD_H) { p.vx = -p.vx * 0.3f; nx = p.x; ns = terrain.surfaceY(int(nx)); }  // wall: bounce back
        p.x = nx; p.y = ns - 1;
        if (p.life % 4 == 0) p.trail.push_back({p.x, p.y});
        for (size_t i = 0; i < tanks.size(); i++) {
            Tank& k = tanks[i];
            if (!k.alive) continue;
            float dx = p.x - k.x, dy = p.y - (k.y - 4 * k.scale);
            if (std::fabs(dx) < 9 * k.scale && std::fabs(dy) < 10 * k.scale) {
                if (k.shieldEnergy > 0 && int(i) != p.owner) {   // rolls off shields
                    p.vx = (dx >= 0 ? 1 : -1) * 70.0f; p.x += (dx >= 0 ? 4 : -4) * k.scale; k.shieldEnergy -= 0.5f; continue;
                }
                impact(p, int(i)); p.life = -999999; return;
            }
        }
        if (std::fabs(p.vx) < 6) p.calm++; else p.calm = 0;
        if (p.calm > 40 || p.life > 1800) { impact(p, -1); p.life = -999999; }
        return;
    }
    if (p.mode == PMode::Digging || p.mode == PMode::Sandhog) {
        // advance ~1.3 px per tick, carving as we go
        for (int s = 0; s < 2; s++) {
            if (p.life % 5 == 0) { float a = std::atan2(p.diry, p.dirx) + rng.uni(-0.35f, 0.35f); p.dirx = std::cos(a); p.diry = std::sin(a); if (p.diry < 0.25f && p.mode == PMode::Sandhog) p.diry = 0.25f; }
            p.x += p.dirx * 0.7f; p.y += p.diry * 0.7f; p.budget -= 0.7f;
            if (p.x < 2 || p.x > FIELD_W - 3 || p.y > FIELD_H - 2) { p.budget = 0; }
            terrain.carveCircle(int(p.x), int(p.y), item(p.item).p2 * scaleFactor(set.scale) * (p.mode == PMode::Sandhog ? 0.8f : 1.0f));
            int k = tankAt(p.x, p.y);
            if (k >= 0 && p.mode == PMode::Sandhog) { explode(p.x, p.y, p.radius, p.owner); p.life = -999999; return; }
            if (k >= 0 && p.mode == PMode::Digging) { p.life = -999999; effects.push_back({Effect::Puff, p.x, p.y, 0, 0, 8, 0, 0.4f, 0xFFA0A0A0, ""}); return; }
            if (p.budget <= 0) {
                if (p.mode == PMode::Sandhog) explode(p.x, p.y, p.radius, p.owner);
                else { terrain.carveCircle(int(p.x), int(p.y), item(p.item).p2 * 1.5f * scaleFactor(set.scale)); addSound(Snd::Tunnel, p.x, 0.5f); }
                p.life = -999999; return;
            }
        }
        if (p.life % 6 == 0) addSound(Snd::Tunnel, p.x, 0.15f);
        return;
    }
    if (p.mode == PMode::Tunneling) {
        for (int s = 0; s < 2; s++) {
            p.x += p.dirx; p.y += p.diry;
            if (p.x < 0 || p.x >= FIELD_W || p.y >= FIELD_H) { impact(p, -1); p.life = -999999; return; }
            int k = tankAt(p.x, p.y);
            if (k >= 0) { impact(p, k); p.life = -999999; return; }
            if (terrain.solid(int(p.x), int(p.y))) {
                terrain.carveCircle(int(p.x), int(p.y), 1.5f);
                p.budget -= 1;
                if (p.budget <= 0) { impact(p, -1); p.life = -999999; return; }
            } else {   // came out the other side at reduced velocity
                float sp = len(p.vx, p.vy) * 0.5f;
                p.vx = p.dirx * sp; p.vy = p.diry * sp; p.mode = PMode::Flying; p.inDirt = false; p.calm = 4; return;
            }
        }
        return;
    }
    // ---- flying
    if (p.guidance != -1) guide(p);
    if (p.life < 0) return;
    for (size_t i = 0; i < tanks.size(); i++) {   // mag deflectors push on nearby projectiles
        Tank& k = tanks[i];
        if (!k.alive || !isMagShield(k.shieldType) || k.shieldEnergy <= 0 || int(i) == p.owner) continue;
        float dx = p.x - k.x, dy = p.y - (k.y - 5 * k.scale);
        if (std::fabs(dx) < 26 * k.scale && dy < 6 * k.scale && dy > -34 * k.scale && p.vy > 0 && p.vy < 280) { p.vy -= 650 * dt; k.shieldEnergy -= 0.12f; }
    }
    int sub = std::max(1, int(std::ceil(std::max(std::fabs(p.vx), std::fabs(p.vy)) * dt)));
    for (int s = 0; s < sub; s++) {
        const float ox = p.x, oy = p.y;
        Ball b{p.x, p.y, p.vx, p.vy};
        float ovy = p.vy;
        BallStatus st = ballStep(phys, b, dt / sub, roundWalls);
        p.x = b.x; p.y = b.y; p.vx = b.vx; p.vy = b.vy;
        if (p.life % 3 == 0 && s == 0) p.trail.push_back({p.x, p.y});
        // Off-screen / wall impacts are terminal. Mark as finished before impact()
        // so no follow-up handling can reprocess the same projectile.
        if (st == BallStatus::Lost) { p.life = -999999; effects.push_back({Effect::Puff, std::clamp(p.x, 0.0f, FIELD_W - 1.0f), std::clamp(p.y, 0.0f, 20.0f), 0, 0, 6, 0, 0.3f, 0xFF808080, ""}); return; }
        if (st == BallStatus::WallHit) { p.life = -999999; wallFlash = 0.3f; impact(p, -1); return; }
        if ((item(p.item).kind == WKind::Mirv) && !p.child && !p.splitDone && ovy < 0 && p.vy >= 0) {
            p.splitDone = true;
            int n = item(p.item).p1;
            for (int i = 0; i < n; i++) {
                Proj c = p; c.child = true; c.trail.clear(); c.item = (p.item == DEATHS_HEAD) ? DEATHS_HEAD : MISSILE;
                c.vx = p.vx + (i - (n - 1) / 2.0f) * (n == 9 ? 14 : 20); c.vy = p.vy + (i % 2 ? 8 : 0);
                c.radius = p.radius; c.splitDone = true;
                projs.push_back(c);
            }
            effects.push_back({Effect::Puff, p.x, p.y, 0, 0, 10, 0, 0.3f, 0xFFFFFFFF, ""});
            effects.push_back({Effect::Ring, p.x, p.y, 0, 0, 14, 0, 0.35f, 0xFFB0F0FF, ""}); // visual-only
            addSound(Snd::Click, p.x, 0.5f);
            p.life = -999999; return;
        }
        // Collision checks use segment samples to avoid fast-projectile tunneling
        // through thin terrain/tanks between substeps.
        {
            const float ox2 = ox, oy2 = oy;
            float segDx = p.x - ox2, segDy = p.y - oy2;
            float segLen = len(segDx, segDy);
            int nseg = std::max(1, int(std::ceil(segLen)));
            bool deflected = false;
            for (int si = 1; si <= nseg && !deflected; si++) {
                float tt = float(si) / nseg;
                float sx = ox2 + segDx * tt;
                float sy = oy2 + segDy * tt;
                // shields
                for (size_t i = 0; i < tanks.size(); i++) {
                    Tank& k = tanks[i];
                    if (!k.alive || k.shieldEnergy <= 0 || int(i) == p.owner) continue;
                    float dx = sx - k.x, dy = sy - (k.y - 5 * k.scale), d = len(dx, dy);
                    if (d > 13 * k.scale) continue;
                    addSound(Snd::Shield, k.x, 0.7f);
                    effects.push_back({Effect::Puff, sx, sy, 0, 0, 9, 0, 0.25f, 0xFF80C0FF, ""});
                    effects.push_back({Effect::Ring, sx, sy, 0, 0, 10, 0, 0.28f, 0xFF90E0FF, ""}); // visual-only shield deflect
                    if (k.shieldType == FORCE_SHIELD || k.shieldType == SUPER_MAG) {
                        float sp = std::max(120.0f, len(p.vx, p.vy) * 0.85f), nl = std::max(0.01f, d);
                        p.vx = dx / nl * sp; p.vy = dy / nl * sp; p.x = k.x + dx / nl * 15 * k.scale; p.y = k.y - 5 * k.scale + dy / nl * 15 * k.scale;
                        k.shieldEnergy -= 3;
                        if (k.shieldEnergy <= 0) { k.shieldType = -1; k.shieldEnergy = 0; }
                        deflected = true; // deflected: stop collision scan for this substep
                        break;
                    } else {
                        k.shieldEnergy -= std::max(4.0f, p.radius * 0.9f);   // a direct hit on a plain shield: no explosion, shield takes the blow
                        if (k.shieldEnergy <= 0) { k.shieldType = -1; k.shieldEnergy = 0; }
                        p.x = sx; p.y = sy; p.life = -999999; return;
                    }
                }
                if (deflected) break;
                int hit = tankAt(sx, sy, p.life < 20 ? p.owner : -1);
                if (hit >= 0) { p.x = sx; p.y = sy; impact(p, hit); p.life = -999999; return; }
                if (terrain.solid(int(sx), int(sy))) {
                    WKind kd = item(p.item).kind;
                    bool tunnel = set.tunneling && !p.trigger && (kd == WKind::Missile || kd == WKind::Mirv) && p.life > 4;
                    if (tunnel) {
                        float sp = len(p.vx, p.vy);
                        p.mode = PMode::Tunneling; p.dirx = p.vx / std::max(1.0f, sp); p.diry = p.vy / std::max(1.0f, sp);
                        p.budget = std::max(3.0f, sp * 0.035f);
                        p.inDirt = true; p.x = sx; p.y = sy; return;
                    }
                    p.x = sx; p.y = sy; impact(p, -1); p.life = -999999; return;
                }
            }
        }
    }
}

void Game::impact(Proj& p, int hitTank) {
    const ItemDef& d = item(p.item);
    float x = p.x, y = p.y;
    float sf = scaleFactor(set.scale);
    switch (d.kind) {
    case WKind::Missile: explode(x, y, p.radius, p.owner); break;
    case WKind::Mirv:
        if (!p.child && !p.splitDone) { effects.push_back({Effect::Puff, x, y, 0, 0, 6, 0, 0.3f, 0xFF909090, ""}); break; }   // hit before apogee: no explosion
        explode(x, y, p.radius, p.owner);
        break;
    case WKind::LeapFrog: {
        float r = (20 + 5 * p.stage) * sf;
        explode(x, y, r, p.owner);
        if (p.stage < 2) {
            Proj c = p; c.stage++; c.child = true; c.trail.clear(); c.mode = PMode::Flying; c.life = 5;
            c.y = y - 4; c.vx = p.vx * 0.85f; c.vy = -std::max(90.0f, std::fabs(p.vy) * 0.8f); c.radius = (20 + 5 * c.stage) * sf;
            projs.push_back(c);
        }
        break;
    }
    case WKind::Funky: {
        addSound(Snd::Funky, x, 1.0f);
        for (int i = 0; i < d.p1; i++) {
            Proj c = p; c.item = MISSILE; c.child = true; c.trail.clear(); c.mode = PMode::Flying; c.life = 5; c.y = y - 3;
            float a = rng.uni(20, 160) * PI / 180, sp = rng.uni(70, 230);
            c.vx = std::cos(a) * sp; c.vy = -std::sin(a) * sp; c.radius = d.p2 * sf;
            c.color = rgb(rng.range(120, 255), rng.range(120, 255), rng.range(120, 255));
            projs.push_back(c);
        }
        explode(x, y, 14 * sf, p.owner);
        break;
    }
    case WKind::Napalm:
        spawnFluids(x, y, true, int(d.p1 * (sf > 1 ? 1.3f : 1.0f)), p.owner, d.p2);
        effects.push_back({Effect::Puff, x, y, 0, 0, 10, 0, 0.35f, 0xFFFFA040, ""}); // visual-only ignition puff
        addSound(Snd::Napalm, x, 0.9f);
        break;
    case WKind::Tracer: effects.push_back({Effect::Puff, x, y, 0, 0, 4, 0, 0.25f, 0xFFFFFFFF, ""}); if (!impactRecorded) { lastImpact = {x, y}; lastImpactValid = true; lastImpactOwner = p.owner; impactRecorded = true; } break;
    case WKind::Roller:
        if (hitTank >= 0) { explode(x, y, p.radius, p.owner); break; }
        if (p.mode != PMode::Rolling) {   // first ground contact: start rolling
            p.mode = PMode::Rolling; p.vx *= 0.55f; p.vy = 0; p.y = std::max(1, terrain.surfaceY(int(p.x)) - 1);
            if (std::fabs(p.vx) < 25) p.vx = (p.vx >= 0 ? 25.0f : -25.0f);
            p.life = 1; p.calm = 0;
            projs.push_back(p);    // the rolling copy replaces this one
            addSound(Snd::Roll, x, 0.4f);
        } else explode(x, y, p.radius, p.owner);
        break;
    case WKind::RiotBomb: explode(x, y, p.radius, p.owner, 0.0f); break;
    case WKind::DirtBall: {
        terrain.addCircle(int(x), int(y), p.radius * (set.extraDirt ? 1.2f : 1.0f), terrain.theme[1]);
        effects.push_back({Effect::Puff, x, y, 0, 0, p.radius, 0, 0.5f, terrain.theme[1], ""});
        addDebris(x, y, p.radius * 0.5f, terrain.theme[1]);
        addSound(Snd::Dirt, x, 0.8f);
        if (!impactRecorded) { lastImpact = {x, y}; lastImpactValid = true; lastImpactOwner = p.owner; impactRecorded = true; }
        break;
    }
    case WKind::LiquidDirt:
        spawnFluids(x, y, false, d.p1, p.owner, 0);
        effects.push_back({Effect::Puff, x, y, 0, 0, 8, 0, 0.30f, terrain.theme[1], ""}); // visual-only
        addSound(Snd::Dirt, x, 0.6f);
        break;
    case WKind::Digger: {
        if (hitTank >= 0) { effects.push_back({Effect::Puff, x, y, 0, 0, 8, 0, 0.4f, 0xFFA0A0A0, ""}); break; }
        int branches = 1 + (d.p2 > 3) + (d.p2 > 5);
        float base = std::atan2(std::fabs(p.vy) + 30, p.vx);
        for (int i = 0; i < branches; i++) {
            Proj c = p; c.mode = PMode::Digging; c.trail.clear(); c.child = true; c.life = 1; c.budget = float(d.p1);
            float a = base + (i - (branches - 1) / 2.0f) * 0.7f;
            c.dirx = std::cos(a); c.diry = std::sin(a);
            projs.push_back(c);
        }
        if (!impactRecorded) { lastImpact = {x, y}; lastImpactValid = true; lastImpactOwner = p.owner; impactRecorded = true; }
        break;
    }
    case WKind::Sandhog: {
        if (hitTank >= 0) { explode(x, y, 12 * sf, p.owner); break; }
        for (int i = 0; i < d.p1; i++) {
            Proj c = p; c.mode = PMode::Sandhog; c.trail.clear(); c.child = true; c.life = 1;
            c.budget = rng.uni(18, 48); c.radius = (10 + d.p2 * 2) * sf;
            float a = rng.uni(35, 145) * PI / 180; c.dirx = std::cos(a); c.diry = std::sin(a);
            projs.push_back(c);
        }
        if (!impactRecorded) { lastImpact = {x, y}; lastImpactValid = true; lastImpactOwner = p.owner; impactRecorded = true; }
        break;
    }
    default: explode(x, y, std::max(10.0f, p.radius), p.owner); break;
    }
}

// ---------------------------------------------------------------- fluids (napalm / liquid dirt)
void Game::spawnFluids(float x, float y, bool napalm, int n, int owner, int hot) {
    for (int i = 0; i < n; i++) {
        Fluid f{x + rng.uni(-3, 3), y - rng.uni(1, 4), rng.uni(-70, 70), -rng.uni(20, 110), napalm, owner,
                napalm ? rng.range(260, 520) : 100000, hot, false,
                napalm ? rgb(255, rng.range(80, 200), 20) : terrain.theme[1]};
        fluids.push_back(f);
    }
}

void Game::stepFluids() {
    const float dt = PhysParams::DT;
    for (Fluid& f : fluids) {
        f.age++;
        if (!f.resting && f.age > 600 && !f.napalm) f.resting = true;   // liquid always comes to rest eventually
        if (!f.napalm && f.age > 900) { f.life = 0; continue; }            // safety net: soaked into the ground
        if (!f.resting) {
            f.vy += phys.gravity * 0.6f * dt;
            float nx = f.x + f.vx * dt, ny = f.y + f.vy * dt;
            if (nx < 1 || nx > FIELD_W - 2) { f.vx = -f.vx * 0.4f; nx = std::clamp(nx, 1.0f, FIELD_W - 2.0f); }
            if (terrain.solid(int(nx), int(ny))) {
                // landed: slide to the lower side
                int s0 = terrain.surfaceY(int(f.x) - 2), s1 = terrain.surfaceY(int(f.x) + 2), sc = terrain.surfaceY(int(f.x));
                f.vy = 0;
                if (s0 > sc + 0 && s0 >= s1) f.vx = -55 - float(rng.range(0, 20));
                else if (s1 > sc) f.vx = 55 + float(rng.range(0, 20));
                else { f.vx *= 0.3f; f.resting = true; }
                f.y = std::min(f.y, float(sc) - 1.0f);
                if (!f.resting) { f.x += f.vx * dt; f.y = terrain.surfaceY(int(f.x)) - 1.0f; }
            } else { f.x = nx; f.y = ny; }
            if (f.y > FIELD_H) { f.life = 0; }
        } else {
            // resting: re-check support (the pool may be dug away) and slowly level out
            if (!terrain.solid(int(f.x), int(f.y) + 1)) f.resting = false;
            else if (!f.napalm && rng.chance(0.02f)) f.life = 0;
            else if (f.napalm) f.life--;
        }
        if (!f.napalm && f.life > 0 && f.resting) f.life = std::min(f.life, 1);   // liquid dirt solidifies when at rest
        if (f.napalm && !f.resting) f.life -= 1;
        else if (!f.napalm && !f.resting) f.life = 100000;
    }
    // liquid dirt turns into earth when settled
    for (Fluid& f : fluids) if (!f.napalm && f.resting && f.life <= 1) {
        int xi = int(f.x), yi = int(f.y);
        if (!terrain.solid(xi, yi) && yi < FIELD_H && yi >= 0) { terrain.cell[size_t(yi) * FIELD_W + xi] = terrain.dirtColor(rng, yi); terrain.touch(xi, xi); }
        f.life = 0;
    }
    // flame damage: more particles near a tank = more heat
    for (size_t i = 0; i < tanks.size(); i++) {
        if (!tanks[i].alive) continue;
        float heat = 0; int owner = -1;
        for (const Fluid& f : fluids) if (f.napalm && f.life > 0) {
            if (const float s = tanks[i].scale; std::fabs(f.x - tanks[i].x) < 9 * s && f.y > tanks[i].y - 12 * s && f.y < tanks[i].y + 2 * s) { heat += (f.hot >= 2 ? 0.0085f : 0.0045f); owner = f.owner; }
        }
        if (heat > 0) damageTank(int(i), heat, owner, true);
    }
    fluids.erase(std::remove_if(fluids.begin(), fluids.end(), [](const Fluid& f) { return f.life <= 0; }), fluids.end());
}

} // namespace se
