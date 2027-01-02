#include "game.h"
#include "i18n.h"
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <sys/stat.h>
#include <cerrno>
#include <climits>

namespace se {

const char* aiName(AiType t) {
    static const char* n[] = {"Human", "Moron", "Shooter", "Poolshark", "Tosser", "Chooser", "Spoiler", "Cyborg", "Unknown"};
    return n[int(t)];
}

static std::vector<std::string> loadLines(const std::string& f) {
    std::vector<std::string> v;
    std::ifstream in(f);
    std::string l;
    while (std::getline(in, l)) {
        while (!l.empty() && (l.back() == '\r' || l.back() == '\n')) l.pop_back();
        if (!l.empty()) v.push_back(l);
    }
    return v;
}

static const uint32_t kColors[10] = {0xFFE04040, 0xFF40D040, 0xFF4080FF, 0xFFE0E040, 0xFFE040E0,
                                     0xFF40E0E0, 0xFFFF9030, 0xFFA060FF, 0xFFE0E0E0, 0xFF909090};

void Game::newGame(const Settings& s, const std::vector<Player>& pl) {
    set = s;
    players = pl;
    for (size_t i = 0; i < players.size(); i++) {
        Player& p = players[i];
        p.color = kColors[i % 10];
        if (p.ai == AiType::Unknown) p.ai = AiType(rng.range(int(AiType::Moron), int(AiType::Cyborg)));
        for (int& c : p.inv) c = 0;
        p.inv[BABY_MISSILE] = 99;
        p.money = set.initialCash; p.wins = 0; p.score = 0; p.autoDefense = false;
        p.memValid = false;
        if (set.teams == Teams::None) p.team = int(i);
    }
    for (int i = 0; i < NUM_ITEMS; i++) { marketPrice[i] = 1000; marketDemand[i] = 0; }
    round = 0; state = State::Idle; tanks.clear(); projs.clear(); fluids.clear();
    attackTalk = loadLines(assetDir + "/talk_attack.txt");
    dieTalk = loadLines(assetDir + "/talk_die.txt");
}

void Game::buildOrder() {
    order.clear();
    int n = int(tanks.size());
    for (int i = 0; i < n; i++) order.push_back(i);
    switch (set.playOrder) {
    case PlayOrder::Random: for (int i = n - 1; i > 0; i--) std::swap(order[i], order[rng.range(0, i)]); break;
    case PlayOrder::RoundRobin: std::rotate(order.begin(), order.begin() + ((round - 1) % std::max(1, n)), order.end()); break;
    case PlayOrder::LosersFirst: case PlayOrder::WinnersFirst: {
        bool losers = set.playOrder == PlayOrder::LosersFirst;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            long sa = set.scoring == Scoring::Greedy ? netWorth(a) : players[a].money + players[a].wins * 1000000L;
            long sb = set.scoring == Scoring::Greedy ? netWorth(b) : players[b].money + players[b].wins * 1000000L;
            return losers ? sa < sb : sa > sb; });
        break;
    }
    }
    orderPos = 0;
}

void Game::startRound() {
    round++;
    projs.clear(); fluids.clear(); effects.clear(); particles.clear(); speech.clear();
    if (round > 1) for (Player& p : players) p.money += long(p.money * set.interest);
    terrain.generate(rng, set, assetDir + "/mountains");
    int n = int(players.size());
    std::vector<int> slots(n);
    for (int i = 0; i < n; i++) slots[i] = i;
    for (int i = n - 1; i > 0; i--) std::swap(slots[i], slots[rng.range(0, i)]);
    std::vector<Tank> old = tanks;
    tanks.assign(n, Tank());
    float seg = float(FIELD_W - 60) / n;
    for (int i = 0; i < n; i++) {
        Tank& t = tanks[i];
        t.player = i;
        t.scale = tankSizeFactor(set.tankSize);
        float cx = 30 + (slots[i] + 0.5f) * seg + rng.uni(-seg * 0.2f, seg * 0.2f);
        t.x = std::clamp(cx, 16.0f, FIELD_W - 16.0f);
        int sy = terrain.surfaceY(int(t.x));
        for (int dx = -6; dx <= 6; dx++) sy = std::min(sy, terrain.surfaceY(int(t.x) + dx));
        sy = std::min(sy + 0, FIELD_H - 8);
        terrain.flatten(int(t.x) - 9, int(t.x) + 9, sy);
        t.y = float(sy);
        t.angle = t.x < FIELD_W / 2 ? 55 : 125;
        t.power = 400;
        if (i < int(old.size()) && players[i].inv[old[i].weapon] > 0) t.weapon = old[i].weapon;
        t.fuel = players[i].inv[FUEL_TANK] * 10;
        t.chute = true;
        t.selShield = -1;
        if (players[i].autoDefense) {   // Auto Defense: engage the best shield each round
            for (int sh : {SUPER_MAG, HEAVY_SHIELD, FORCE_SHIELD, SHIELD, MAG_DEFLECTOR})
                if (players[i].inv[sh] > 0) { players[i].inv[sh]--; t.shieldType = sh; t.shieldEnergy = float(shieldStrength(sh)); break; }
        }
    }
    wind = set.maxWind ? rng.range(-set.maxWind, set.maxWind) : 0;
    static const Walls wl[] = {Walls::None, Walls::Concrete, Walls::Padded, Walls::Rubber, Walls::Spring, Walls::Wrap};
    roundWalls = (set.walls == Walls::Random || set.walls == Walls::Erratic) ? wl[rng.range(0, 5)] : set.walls;
    roundSky = set.sky == Sky::Random ? Sky(rng.range(0, 5)) : set.sky;
    phys.gravity = set.gravity * PhysParams::GRAVITY_PER_SETTING;
    phys.windAccel = wind * PhysParams::WIND_PER_UNIT;
    phys.viscosity = float(set.airViscosity);
    phys.walls = roundWalls;
    phys.ext = set.bordersExtend;
    if (set.freeMarket) for (int i = 0; i < NUM_ITEMS; i++) {
        marketDemand[i] = marketDemand[i] * 3 / 4;
        marketPrice[i] = std::clamp<long>(1000 + marketDemand[i] * 20 + rng.range(-40, 40), 500, 2500);
    }
    buildOrder();
    current = -1; orderPos = -1;
    lastImpactValid = false; lastRoundWinner = -1;
    log = tr("msg.round") + " " + std::to_string(round);
    nextTurn();
}

void Game::nextTurn() {
    int n = int(tanks.size());
    for (int tries = 0; tries <= n * 2; tries++) {
        orderPos++;
        if (orderPos >= int(order.size())) buildOrder(), orderPos = 0;
        int t = order[orderPos];
        if (tanks[t].alive) { current = t; break; }
    }
    turnCount++;
    Tank& t = tanks[current];
    if (t.power > t.maxPower()) t.power = t.maxPower();
    if (!players[current].inv[t.weapon] && t.weapon != BABY_MISSILE) t.weapon = BABY_MISSILE;
    state = State::Aiming;
    aiThink = fast ? 0.1f : 0.9f;
    flightTime = 0;
}

int Game::aliveCount() const { int n = 0; for (auto& t : tanks) n += t.alive; return n; }

bool Game::roundOverNow() const {
    int alive = 0, teamId = -1; bool oneTeam = true;
    for (size_t i = 0; i < tanks.size(); i++) if (tanks[i].alive) {
        alive++;
        if (teamId < 0) teamId = players[i].team; else if (teamId != players[i].team) oneTeam = false;
    }
    if (alive <= 1) return true;
    if (set.teams == Teams::None) return false;
    if (set.teams == Teams::Vicious) return false;   // free-for-all once only one team is left
    return oneTeam;
}

void Game::endRound() {
    long survive = set.scoring == Scoring::Basic ? 10000 : 5000;
    int winner = -1;
    for (size_t i = 0; i < tanks.size(); i++) if (tanks[i].alive) {
        players[i].money += survive; players[i].score += survive; players[i].wins++;
        if (winner < 0) winner = int(i);
        if (set.teams == Teams::Corporate) for (size_t j = 0; j < players.size(); j++) if (j != i && players[j].team == players[i].team) players[j].money += survive;
    }
    lastRoundWinner = winner;
    log = winner >= 0 ? players[winner].name + " " + tr("msg.wins_round") : tr("msg.nobody_survived");
    state = State::RoundOver;
    for (Player& p : players) {   // shields do not carry over
        (void)p;
    }
}

void Game::proceed() {
    if (state != State::RoundOver) return;
    if (round >= set.rounds) state = State::GameOver; else state = State::Idle;
}

void Game::massKill() {
    for (size_t i = 0; i < tanks.size(); i++) if (tanks[i].alive) { tanks[i].alive = false; tanks[i].hp = 0; explode(tanks[i].x, tanks[i].y - 4 * tanks[i].scale, 24, -2, 0); }
    projs.clear(); fluids.clear();
    endRound(); lastRoundWinner = -1; log = tr("msg.mass_kill");
}

void Game::retreat() {
    if (current < 0 || state != State::Aiming) return;
    Tank& t = tanks[current];
    t.alive = false; t.hp = 0;
    explode(t.x, t.y - 4 * t.scale, 26 * scaleFactor(set.scale), -2, 1.0f);
    log = players[current].name + " " + tr("msg.retreated");
    state = State::Settling; settleTicks = 0;
}

// ---------------------------------------------------------------- panel actions
void Game::adjustAngle(int d) { if (current >= 0) tanks[current].angle = std::clamp(tanks[current].angle + d, 0, 180); }
void Game::adjustPower(int d) { if (current >= 0) tanks[current].power = std::clamp(tanks[current].power + d, 0, tanks[current].maxPower()); }

bool Game::setWeapon(int id) {
    if (current < 0 || !isWeapon(id)) return false;
    if (id != BABY_MISSILE && players[current].inv[id] <= 0) return false;
    tanks[current].weapon = id; return true;
}
bool Game::selectWeapon(int dir) {
    if (current < 0) return false;
    Tank& t = tanks[current];
    for (int i = 1; i <= NUM_WEAPONS; i++) {
        int id = ((t.weapon + dir * i) % NUM_WEAPONS + NUM_WEAPONS) % NUM_WEAPONS;
        if (id == BABY_MISSILE || players[current].inv[id] > 0) { t.weapon = id; addSound(Snd::Click, t.x, 0.3f); return true; }
    }
    return false;
}
bool Game::useBattery() {
    if (current < 0) return false;
    Tank& t = tanks[current]; Player& p = players[current];
    if (p.inv[BATTERY] <= 0 || t.hp >= 100) return false;
    p.inv[BATTERY]--; t.hp = std::min(100.0f, t.hp + 10); addSound(Snd::Click, t.x, 0.5f); return true;
}
bool Game::toggleChute() { if (current < 0 || players[current].inv[PARACHUTE] <= 0) return false; tanks[current].chute = !tanks[current].chute; return true; }
bool Game::selectShield(int dir) {
    if (current < 0) return false;
    Tank& t = tanks[current];
    static const int list[] = {-1, MAG_DEFLECTOR, SHIELD, FORCE_SHIELD, HEAVY_SHIELD, SUPER_MAG};
    int cur = 0; for (int i = 0; i < 6; i++) if (list[i] == t.selShield) cur = i;
    for (int k = 1; k <= 6; k++) {
        int c = ((cur + dir * k) % 6 + 6) % 6;
        if (list[c] == -1 || players[current].inv[list[c]] > 0) { t.selShield = list[c]; return true; }
    }
    return false;
}
bool Game::engageShield() {
    if (current < 0) return false;
    Tank& t = tanks[current]; Player& p = players[current];
    if (t.selShield == -1) { t.shieldType = -1; t.shieldEnergy = 0; return true; }
    if (p.inv[t.selShield] <= 0) return false;
    if (t.shieldType == t.selShield && t.shieldEnergy >= shieldStrength(t.selShield)) return false;
    p.inv[t.selShield]--; t.shieldType = t.selShield; t.shieldEnergy = float(shieldStrength(t.selShield));
    addSound(Snd::Shield, t.x, 0.5f); return true;
}
bool Game::selectGuidance(int dir) {
    if (current < 0) return false;
    Tank& t = tanks[current];
    static const int list[] = {-1, HEAT_GUIDANCE, BALLISTIC_GUIDANCE, HORZ_GUIDANCE, VERT_GUIDANCE, LAZY_BOY};
    int cur = 0; for (int i = 0; i < 6; i++) if (list[i] == t.guidance) cur = i;
    for (int k = 1; k <= 6; k++) {
        int c = ((cur + dir * k) % 6 + 6) % 6;
        if (list[c] == -1 || players[current].inv[list[c]] > 0) { t.guidance = list[c]; return true; }
    }
    return false;
}
bool Game::toggleTrigger() { if (current < 0 || players[current].inv[CONTACT_TRIGGER] <= 0) return false; tanks[current].trigger = !tanks[current].trigger; return true; }

bool Game::moveTank(int dir) {
    if (current < 0 || state != State::Aiming) return false;
    Tank& t = tanks[current];
    if (t.fuel <= 0 || players[current].icon >= 8) return false;   // icons 8,9 are fixed emplacements / triple turret w/o treads
    int nx = int(t.x) + dir;
    if (nx < 8 || nx > FIELD_W - 8) return false;
    int sy = FIELD_H;
    for (int dx = -4; dx <= 4; dx += 2) sy = std::min(sy, terrain.surfaceY(nx + dx));
    int climb = int(t.y) - sy;
    if (climb > 5) return false;                 // too steep: blow it up
    int cost = 1 + std::max(0, climb);
    if (t.fuel < cost) return false;
    t.fuel -= cost; t.x = float(nx);
    if (sy < t.y) t.y = float(sy);                // uphill: follow the ground
    else if (sy > t.y + 5) { t.y = float(sy); t.falling = false; }   // slipped
    else t.y = float(sy);
    int total = t.fuel; players[current].inv[FUEL_TANK] = (total + 9) / 10;
    return true;
}

// ---------------------------------------------------------------- tanks falling
void Game::tankFall() {
    const float dt = PhysParams::DT;
    for (size_t i = 0; i < tanks.size(); i++) {
        Tank& t = tanks[i];
        if (!t.alive) continue;
        int gy = FIELD_H;
        for (int dx = -4; dx <= 4; dx += 2) {
            int y0 = int(t.y) - 9;
            for (int y = std::max(0, y0); y < FIELD_H; y++) if (terrain.solid(int(t.x) + dx, y)) { gy = std::min(gy, y); break; }
        }
        if (!t.falling) {
            if (set.tanksFall && gy > t.y + 1.5f) {
                t.falling = true; t.fallVy = 0; t.fallDist = 0;
                float dmg = std::max(0.0f, (gy - t.y - 3) * 0.5f);
                t.chuteOpen = t.chute && players[i].inv[PARACHUTE] > 0 && dmg >= t.chuteThreshold;
            }
        }
        if (t.falling) {
            t.fallVy = t.chuteOpen ? 55.0f : std::min(t.fallVy + phys.gravity * 0.8f * dt, 500.0f);
            float ny = t.y + t.fallVy * dt;
            t.fallDist += ny - t.y;
            if (ny >= gy) {
                t.y = float(gy); t.falling = false;
                if (t.chuteOpen) { players[i].inv[PARACHUTE]--; effects.push_back({Effect::Chute, t.x, t.y - 10, 0, 0, 12, 0, 0.6f, 0xFFFFFFFF, ""}); addSound(Snd::Chute, t.x, 0.5f); t.chuteOpen = false; }
                else {
                    float dmg = std::max(0.0f, (t.fallDist - 3) * 0.5f);
                    if (dmg > 0) damageTank(int(i), dmg, t.lastAttacker >= 0 ? t.lastAttacker : -1);
                }
                t.fallDist = 0;
            } else t.y = ny;
        }
    }
}

// ---------------------------------------------------------------- main tick
void Game::tick() {
    switch (state) {
    case State::Projectiles: {
        // Projectile speed runs whole simulation steps more or less often, so every path,
        // bounce and hit is the same at any setting. Fluids, falling and turns keep their pace.
        for (projPhase += set.projectileSpeed; projPhase >= 100; projPhase -= 100) {
            size_t n = projs.size();   // newly spawned children are stepped next time
            for (size_t i = 0; i < n; i++) {
                Proj cur = projs[i];      // work on a copy: spawning children may reallocate `projs`
                stepProj(cur);
                projs[i] = std::move(cur);
            }
            projs.erase(std::remove_if(projs.begin(), projs.end(), [](const Proj& p) { return p.life < 0 && p.life <= -999000; }), projs.end());
        }
        stepFluids();
        tankFall();
        flightTime += PhysParams::DT;
        if (projs.empty() && fluids.empty()) { state = State::Settling; settleTicks = 0; projPhase = 0; }
        break;
    }
    case State::Settling: {
        bool moved = false;
        bool suspend = set.suspendDirt > 0 && !disruptNow && rng.uni() * 100 < set.suspendDirt && settleTicks == 0 && (dirtSuspended = true);
        if (settleTicks == 0 && !suspend) dirtSuspended = false;
        if (disruptNow) { terrain.settleAll(); disruptNow = false; dirtSuspended = false; }
        if (!dirtSuspended) { moved |= terrain.settleStep(); moved |= terrain.settleStep(); }
        tankFall();
        for (auto& t : tanks) moved |= (t.alive && t.falling);
        if (!fluids.empty()) { stepFluids(); moved = true; }
        settleTicks = moved ? 1 : settleTicks + 1;
        if (!moved && settleTicks > 18) {
            if (state == State::Settling) endTurnChecks();
        }
        break;
    }
    case State::TurnDelay:
        timer -= PhysParams::DT;
        if (timer <= 0) nextTurn();
        break;
    default: break;
    }
}

void Game::endTurnChecks() {
    // hostile sky: lightning strikes
    if (roundSky == Sky::Stormy && rng.chance(0.25f) && aliveCount() > 1) {
        float x = rng.uni(20, FIELD_W - 20);
        int sy = terrain.surfaceY(int(x));
        effects.push_back({Effect::Lightning, x, 0, x, float(sy), 0, 0, 0.35f, 0xFFFFFFFF, ""});
        addSound(Snd::Lightning, x, 1.0f);
        explode(x, float(sy), 12, -2, set.hostileEnv ? 1.0f : 0.0f);
    }
    if (roundOverNow()) { endRound(); return; }
    if (set.teams == Teams::Vicious && aliveCount() <= 1) { endRound(); return; }
    state = State::TurnDelay; timer = fast ? 0.1f : 0.35f;
    // advance within tick(): nextTurn when the delay ends
}

void Game::update(float realDt) {
    for (auto& e : effects) e.age += realDt;
    effects.erase(std::remove_if(effects.begin(), effects.end(), [](const Effect& e) { return e.age >= e.life; }), effects.end());
    if (effects.size() > 400) effects.erase(effects.begin(), effects.begin() + (effects.size() - 400)); // visual-only safety cap
    for (auto& p : particles) { p.life -= realDt; p.vy += 260 * realDt; p.x += p.vx * realDt; p.y += p.vy * realDt; }
    particles.erase(std::remove_if(particles.begin(), particles.end(), [](const Particle& p) { return p.life <= 0; }), particles.end());
    if (particles.size() > 1500) particles.erase(particles.begin(), particles.begin() + (particles.size() - 1500)); // visual-only safety cap
    for (auto& t : tanks) t.flash = std::max(0.0f, t.flash - realDt);
    wallFlash = std::max(0.0f, wallFlash - realDt);
    if (state == State::Aiming && current >= 0 && players[current].ai != AiType::Human) {
        aiThink -= realDt;
        if (aiThink <= 0) aiAct();
    }
    if (state == State::Projectiles || state == State::Settling || state == State::TurnDelay) {
        float speed = timeScale * (fast && aliveCount() > 0 && [&] { for (size_t i = 0; i < tanks.size(); i++) if (tanks[i].alive && players[i].ai == AiType::Human) return false; return true; }() ? 4.0f : 1.0f);
        accum += realDt * speed;
        int steps = 0;
        while (accum >= PhysParams::DT && steps < 400) { tick(); accum -= PhysParams::DT; steps++; }
        if (accum > 0.2f) accum = 0;
    } else accum = 0;
}

void Game::runUntilIdle(int maxTicks) {
    for (int i = 0; i < maxTicks; i++) {
        if (state == State::Aiming || state == State::RoundOver || state == State::GameOver || state == State::Idle) return;
        tick();
    }
}

void Game::aiAct() {
    if (current < 0 || state != State::Aiming) return;
    AiDecision d = aiDecide(*this, current);
    Tank& t = tanks[current];
    t.angle = std::clamp(d.angle, 0, 180);
    t.power = std::clamp(d.power, 20, std::max(20, t.maxPower()));
    if (!setWeapon(d.weapon)) t.weapon = BABY_MISSILE;
    if (d.useShield && t.shieldEnergy <= 0) {
        for (int sh : {SUPER_MAG, HEAVY_SHIELD, FORCE_SHIELD, SHIELD, MAG_DEFLECTOR})
            if (players[current].inv[sh] > 0) { t.selShield = sh; engageShield(); break; }
    }
    if (t.hp < 60) while (players[current].inv[BATTERY] > 0 && t.hp <= 90) useBattery();
    FireParams fp; fp.batteries = std::min(9, players[current].inv[BATTERY]) / 2;
    if (!fire(fp)) { t.weapon = BABY_MISSILE; fire(FireParams()); }
    players[current].memAngle = t.angle; players[current].memPower = t.power;
    players[current].memTarget = d.target; players[current].memValid = true;
}

// ---------------------------------------------------------------- economy
bool Game::itemAvailable(int id) const {
    if (id == BABY_MISSILE) return false;
    const ItemDef& d = item(id);
    if (d.arms > set.armsLevel) return false;
    if (!set.uselessItems) {
        if (id == SMOKE_TRACER && set.tracePaths) return false;
        if (id == EARTH_DISRUPTER && set.suspendDirt == 0) return false;
        if (id == AUTO_DEFENSE) { /* always useful */ }
    }
    return true;
}

int Game::unitPrice(int id) const {
    long c = item(id).cost;
    if (set.freeMarket) c = c * marketPrice[id] / 1000;
    return int(c);
}

bool Game::canBuy(int pl, int id) const {
    if (!itemAvailable(id)) return false;
    const Player& p = players[pl];
    if (id == AUTO_DEFENSE && p.autoDefense) return false;
    int room = 99 - p.inv[id];
    if (id == AUTO_DEFENSE) room = 1;
    if (room <= 0) return false;
    int bundle = item(id).bundle;
    long price = room >= bundle ? unitPrice(id) : long(unitPrice(id) * 1.2 * room / bundle);
    return p.money >= price;
}

bool Game::buy(int pl, int id) {
    if (!canBuy(pl, id)) { addSound(Snd::Error, FIELD_W / 2, 0.5f); return false; }
    Player& p = players[pl];
    int bundle = item(id).bundle, room = id == AUTO_DEFENSE ? 1 : 99 - p.inv[id];
    int q = std::min(bundle, room);
    long price = q == bundle ? unitPrice(id) : long(unitPrice(id) * 1.2 * q / bundle);
    p.money -= price;
    if (id == AUTO_DEFENSE) p.autoDefense = true; else p.inv[id] += q;
    marketDemand[id] += q == bundle ? 3 : 1;
    addSound(Snd::Buy, FIELD_W / 2, 0.6f);
    return true;
}

int Game::sellOffer(int pl, int id) const {
    (void)pl;
    double unit = double(unitPrice(id)) / item(id).bundle;
    return int(unit * 0.8);   // the dealer pays 80% of the current unit price
}

bool Game::sell(int pl, int id, int qty) {
    Player& p = players[pl];
    if (id == BABY_MISSILE || qty <= 0 || p.inv[id] < qty) return false;
    p.inv[id] -= qty; p.money += long(sellOffer(pl, id)) * qty;
    marketDemand[id] -= qty;
    return true;
}

long Game::netWorth(int pl) const {
    const Player& p = players[pl];
    long w = p.money;
    for (int i = 1; i < NUM_ITEMS; i++) w += long(p.inv[i]) * sellOffer(pl, i);
    return w;
}

void Game::aiBuy(int pl) {
    Player& p = players[pl];
    if (!set.computersBuy || p.ai == AiType::Human || p.ai == AiType::Moron) return;
    static const int wish[] = {MISSILE, SHIELD, BABY_NUKE, PARACHUTE, MIRV, BATTERY, NUKE, HEAVY_SHIELD, DEATHS_HEAD, FORCE_SHIELD, CONTACT_TRIGGER, BABY_ROLLER};
    for (int round2 = 0; round2 < 3; round2++)
        for (int id : wish) {
            if (id == MISSILE && p.inv[id] >= 15) continue;
            if (p.inv[id] >= (isShield(id) || id == PARACHUTE ? 3 : 10)) continue;
            if (p.money > unitPrice(id) * 2 && canBuy(pl, id)) buy(pl, id);
        }
}

int Game::idxOfLeft(int n) const {
    std::vector<int> a;
    for (size_t i = 0; i < tanks.size(); i++) if (tanks[i].alive) a.push_back(int(i));
    std::sort(a.begin(), a.end(), [&](int x, int y) { return tanks[x].x < tanks[y].x; });
    return n >= 0 && n < int(a.size()) ? a[n] : -1;
}

std::vector<int> Game::ranking() const {
    std::vector<int> r;
    for (size_t i = 0; i < players.size(); i++) r.push_back(int(i));
    std::stable_sort(r.begin(), r.end(), [&](int a, int b) {
        if (set.scoring == Scoring::Greedy) return netWorth(a) > netWorth(b);
        if (players[a].wins != players[b].wins) return players[a].wins > players[b].wins;
        return players[a].money > players[b].money;
    });
    return r;
}
int Game::rankOf(int pl) const { auto r = ranking(); for (size_t i = 0; i < r.size(); i++) if (r[i] == pl) return int(i); return 0; }

static std::string esc(const std::string& s) {
    std::string o; o.reserve(s.size());
    for (unsigned char c : s) { if (c == '\\' || c == '|' || c == '\n' || c == '\r') { o.push_back('\\'); o.push_back(c=='\n'?'n':c=='\r'?'r':char(c)); } else o.push_back(char(c)); }
    return o;
}
static std::string unesc(const std::string& s) {
    std::string o; o.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) { if (s[i] == '\\' && i + 1 < s.size()) { char c = s[++i]; o.push_back(c == 'n' ? '\n' : c == 'r' ? '\r' : c); } else o.push_back(s[i]); }
    return o;
}
static std::vector<std::string> splitWS(const std::string& s) {
    std::vector<std::string> out; std::string cur; std::istringstream iss(s);
    while (iss >> cur) out.push_back(cur);
    return out;
}
static bool parseI64(const std::string& s, long long& out) {
    if (s.empty()) return false;
    char* e = nullptr; errno = 0; long long v = std::strtoll(s.c_str(), &e, 10);
    if (errno != 0 || !e || *e != '\0') return false;
    out = v; return true;
}
static bool parseU64(const std::string& s, uint64_t& out) {
    if (s.empty()) return false;
    char* e = nullptr; errno = 0; unsigned long long v = std::strtoull(s.c_str(), &e, 10);
    if (errno != 0 || !e || *e != '\0') return false;
    out = uint64_t(v); return true;
}
static bool parseF(const std::string& s, float& out) {
    if (s.empty()) return false;
    char* e = nullptr; errno = 0; float v = std::strtof(s.c_str(), &e);
    if (errno != 0 || !e || *e != '\0') return false;
    out = v; return true;
}
static bool parseBool01(const std::string& s, bool& out) {
    if (s == "1") { out = true; return true; }
    if (s == "0") { out = false; return true; }
    return false;
}
static bool validState(int v) { return v >= int(State::Idle) && v <= int(State::GameOver); }
static bool validWalls(int v) { return v >= int(Walls::None) && v <= int(Walls::Random); }
static bool validSky(int v) { return v >= int(Sky::Plain) && v <= int(Sky::Random); }
static bool validPlayOrder(int v) { return v >= int(PlayOrder::Random) && v <= int(PlayOrder::RoundRobin); }
static bool validTeams(int v) { return v >= int(Teams::None) && v <= int(Teams::Vicious); }
static bool validGfx(int v) { return v >= int(GfxMode::Classic) && v <= int(GfxMode::Enhanced); }
static bool validBombIcon(int v) { return v >= int(BombIcon::Invisible) && v <= int(BombIcon::Big); }
static bool validScoring(int v) { return v >= int(Scoring::Basic) && v <= int(Scoring::Greedy); }
static bool validAi(int v) { return v >= int(AiType::Human) && v <= int(AiType::Unknown); }

static bool ensureParentDir(const std::string& path) {
    auto slash = path.find_last_of('/');
    if (slash == std::string::npos) return true;
    std::string dir = path.substr(0, slash);
    if (dir.empty()) return true;
    std::string cur;
    if (!dir.empty() && dir[0] == '/') cur = "/";
    std::istringstream iss(dir);
    std::string part;
    while (std::getline(iss, part, '/')) {
        if (part.empty()) continue;
        if (!cur.empty() && cur.back() != '/') cur += '/';
        cur += part;
        struct stat st;
        if (stat(cur.c_str(), &st) == 0) {
            if (!S_ISDIR(st.st_mode)) return false;
        } else {
            if (mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) return false;
        }
    }
    return true;
}

bool Game::save(const std::string& path) const {
    if (state == State::Projectiles || state == State::Settling || state == State::TurnDelay) return false;
    if (path.empty()) return false;
    if (!ensureParentDir(path)) return false;
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) return false;
        f << "SCORCH_SAVE 1\n";
        f << "seed " << rng.s << "\n";
        f << "round " << round << " current " << current << " turnCount " << turnCount << " wind " << wind << " state " << int(state)
          << " roundWalls " << int(roundWalls) << " roundSky " << int(roundSky) << " orderPos " << orderPos << " lastRoundWinner " << lastRoundWinner << "\n";
        f << "set " << set.numPlayers << ' ' << set.rounds << ' ' << set.initialCash << ' ' << set.interest << ' ' << (set.computersBuy?1:0) << ' ' << (set.freeMarket?1:0) << ' '
          << int(set.scoring) << ' ' << set.gravity << ' ' << set.airViscosity << ' ' << set.suspendDirt << ' ' << (set.tanksFall?1:0) << ' ' << set.bordersExtend << ' '
          << int(set.walls) << ' ' << int(set.sky) << ' ' << set.maxWind << ' ' << (set.changingWind?1:0) << ' ' << (set.hostileEnv?1:0) << ' ' << set.bumpiness << ' ' << set.slope << ' '
          << (set.flattenPeaks?1:0) << ' ' << (set.randomLand?1:0) << ' ' << set.percentMountains << ' ' << int(set.playOrder) << ' ' << int(set.turnMode) << ' ' << int(set.teams) << ' ' << set.armsLevel << ' '
          << int(set.bombIcon) << ' ' << (set.tunneling?1:0) << ' ' << set.scale << ' ' << (set.tracePaths?1:0) << ' ' << (set.extraDirt?1:0) << ' ' << (set.uselessItems?1:0) << ' ' << (set.talkingTanks?1:0) << ' '
          << set.difficulty << ' ' << int(set.gfx) << ' ' << (set.fullscreen?1:0) << ' ' << set.musicVol << ' ' << set.sfxVol << ' ' << (set.fastComputers?1:0) << "\n";
        f << "ext " << set.projectileSpeed << ' ' << int(set.tankSize) << "\n";   // optional: absent in older saves
        f << "players " << players.size() << "\n";
        for (size_t i = 0; i < players.size(); i++) {
            const Player& p = players[i];
            f << "p " << i << ' ' << esc(p.name) << ' ' << int(p.ai) << ' ' << p.color << ' ' << p.team << ' ' << p.icon << ' ' << p.money << ' ' << p.wins << ' ' << p.score << ' ' << (p.autoDefense?1:0) << "\n";
            f << "inv";
            for (int k = 0; k < NUM_ITEMS; k++) f << ' ' << p.inv[k];
            f << "\n";
        }
        f << "tanks " << tanks.size() << "\n";
        for (size_t i = 0; i < tanks.size(); i++) {
            const Tank& t = tanks[i];
            f << "t " << t.player << ' ' << t.x << ' ' << t.y << ' ' << t.hp << ' ' << (t.alive?1:0) << ' ' << t.angle << ' ' << t.power << ' ' << t.weapon << ' ' << t.shieldType << ' ' << t.shieldEnergy << ' '
              << t.selShield << ' ' << (t.chute?1:0) << ' ' << t.chuteThreshold << ' ' << t.guidance << ' ' << (t.trigger?1:0) << ' ' << t.fuel << ' ' << t.lastAttacker << "\n";
        }
        f << "market";
        for (int i = 0; i < NUM_ITEMS; i++) f << ' ' << marketPrice[i];
        f << "\ndemand";
        for (int i = 0; i < NUM_ITEMS; i++) f << ' ' << marketDemand[i];
        f << "\norder";
        for (int v : order) f << ' ' << v;
        f << "\nterrain " << FIELD_W << ' ' << FIELD_H << ' ' << esc(terrain.name) << "\n";
        for (int y = 0; y < FIELD_H; y++) {
            int x = 0;
            while (x < FIELD_W) {
                uint32_t c = terrain.cell[size_t(y) * FIELD_W + x];
                int run = 1;
                while (x + run < FIELD_W && terrain.cell[size_t(y) * FIELD_W + x + run] == c) run++;
                f << run << ':' << std::hex << c << std::dec;
                x += run;
                if (x < FIELD_W) f << ',';
            }
            f << "\n";
        }
        f << "end\n";
        f.flush();
        if (!f.good()) { std::remove(tmp.c_str()); return false; }
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) { std::remove(tmp.c_str()); return false; }
    return true;
}

bool Game::load(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string line;
    if (!std::getline(in, line)) return false;
    if (line.rfind("SCORCH_SAVE ", 0) != 0) return false;
    long long ver = 0;
    {
        std::string vs = line.substr(12);
        if (!parseI64(vs, ver) || ver != 1) return false;
    }

    // Parse into locals first; commit only on full success to avoid partial corruption.
    Settings ns = set;
    ns.projectileSpeed = 100; ns.tankSize = TankSize::Small;   // saves without an "ext" line
    std::vector<Player> nplayers;
    std::vector<Tank> ntanks;
    std::vector<int> norder;
    long nmarket[NUM_ITEMS] = {};
    int ndemand[NUM_ITEMS] = {};
    for (int i = 0; i < NUM_ITEMS; i++) { nmarket[i] = marketPrice[i]; ndemand[i] = marketDemand[i]; }
    Terrain nterrain;
    bool haveTerrain = false;
    uint64_t seed = rng.s;
    int nround = round, ncurrent = current, nturnCount = turnCount, nwind = wind, norderPos = orderPos, nlastWinner = lastRoundWinner;
    State nstate = state; Walls nwalls = roundWalls; Sky nsky = roundSky;
    size_t pidx = size_t(-1), tidx = 0;
    bool sawPlayers = false, sawTanks = false, sawSet = false;

    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line == "end") break;
        if (line.rfind("seed ", 0) == 0) { uint64_t v=0; if (!parseU64(line.substr(5), v)) return false; seed = v; }
        else if (line.rfind("round ", 0) == 0) {
            auto t = splitWS(line);
            for (size_t i=0;i+1<t.size();i++) {
                const std::string& k=t[i]; const std::string& v=t[i+1]; long long iv=0;
                if (k=="round" && parseI64(v,iv)) nround = int(iv);
                else if (k=="current" && parseI64(v,iv)) ncurrent = int(iv);
                else if (k=="turnCount" && parseI64(v,iv)) nturnCount = int(iv);
                else if (k=="wind" && parseI64(v,iv)) nwind = int(iv);
                else if (k=="state" && parseI64(v,iv)) { if (!validState(int(iv))) return false; nstate = State(int(iv)); }
                else if (k=="roundWalls" && parseI64(v,iv)) { if (!validWalls(int(iv))) return false; nwalls = Walls(int(iv)); }
                else if (k=="roundSky" && parseI64(v,iv)) { if (!validSky(int(iv))) return false; nsky = Sky(int(iv)); }
                else if (k=="orderPos" && parseI64(v,iv)) norderPos = int(iv);
                else if (k=="lastRoundWinner" && parseI64(v,iv)) nlastWinner = int(iv);
            }
        } else if (line.rfind("set ", 0) == 0) {
            auto t = splitWS(line);
            // Save format evolution (project): 38 fields (pre-turnMode), 39 (old turnMode position), 40 (current: turnMode before teams).
            // We accept all to avoid breaking existing local saves.
            if (t.size() != 39 && t.size() != 40 && t.size() != 41) return false;
            long long iv=0; float fv=0; bool bv=false;
            int i=1;
            auto needI=[&](long long& dst){ if (i>=int(t.size())||!parseI64(t[i++],dst)) return false; return true; };
            auto needF=[&](float& dst){ if (i>=int(t.size())||!parseF(t[i++],dst)) return false; return true; };
            auto needB=[&](bool& dst){ if (i>=int(t.size())||!parseBool01(t[i++],dst)) return false; return true; };
            if (!needI(iv)) return false; ns.numPlayers=int(iv);
            if (!needI(iv)) return false; ns.rounds=int(iv);
            if (!needI(iv)) return false; ns.initialCash=int(iv);
            if (!needF(fv)) return false; ns.interest=fv;
            if (!needB(bv)) return false; ns.computersBuy=bv;
            if (!needB(bv)) return false; ns.freeMarket=bv;
            if (!needI(iv) || !validScoring(int(iv))) return false; ns.scoring=Scoring(int(iv));
            if (!needF(fv)) return false; ns.gravity=fv;
            if (!needI(iv)) return false; ns.airViscosity=int(iv);
            if (!needI(iv)) return false; ns.suspendDirt=int(iv);
            if (!needB(bv)) return false; ns.tanksFall=bv;
            if (!needI(iv)) return false; ns.bordersExtend=int(iv);
            if (!needI(iv) || !validWalls(int(iv))) return false; ns.walls=Walls(int(iv));
            if (!needI(iv) || !validSky(int(iv))) return false; ns.sky=Sky(int(iv));
            if (!needI(iv)) return false; ns.maxWind=int(iv);
            if (!needB(bv)) return false; ns.changingWind=bv;
            if (!needB(bv)) return false; ns.hostileEnv=bv;
            if (!needI(iv)) return false; ns.bumpiness=int(iv);
            if (!needI(iv)) return false; ns.slope=int(iv);
            if (!needB(bv)) return false; ns.flattenPeaks=bv;
            if (!needB(bv)) return false; ns.randomLand=bv;
            if (!needI(iv)) return false; ns.percentMountains=int(iv);
            if (!needI(iv) || !validPlayOrder(int(iv))) return false; ns.playOrder=PlayOrder(int(iv));
            if (int(t.size()) == 40) {
                // Old v1-with-turnMode candidate layout: turnMode appears before teams.
                if (!needI(iv) || (iv < 0 || iv > 2)) return false; ns.turnMode=TurnMode(int(iv));
                if (!needI(iv) || !validTeams(int(iv))) return false; ns.teams=Teams(int(iv));
            } else {
                // Old save (39 values): this position is teams.
                ns.turnMode = TurnMode::Sequential; // old save
                if (!needI(iv) || !validTeams(int(iv))) return false; ns.teams=Teams(int(iv));
            }
            if (!needI(iv)) return false; ns.armsLevel=int(iv);
            if (!needI(iv) || !validBombIcon(int(iv))) return false; ns.bombIcon=BombIcon(int(iv));
            if (!needB(bv)) return false; ns.tunneling=bv;
            if (!needI(iv)) return false; ns.scale=int(iv);
            if (!needB(bv)) return false; ns.tracePaths=bv;
            if (!needB(bv)) return false; ns.extraDirt=bv;
            if (!needB(bv)) return false; ns.uselessItems=bv;
            if (!needB(bv)) return false; ns.talkingTanks=bv;
            if (!needI(iv)) return false; ns.difficulty=int(iv);
            if (!needI(iv) || !validGfx(int(iv))) return false; ns.gfx=GfxMode(int(iv));
            if (!needB(bv)) return false; ns.fullscreen=bv;
            if (!needI(iv)) return false; ns.musicVol=int(iv);
            if (!needI(iv)) return false; ns.sfxVol=int(iv);
            if (!needB(bv)) return false; ns.fastComputers=bv;
            sawSet = true;
        } else if (line.rfind("ext ", 0) == 0) {
            auto t = splitWS(line);
            long long speed=0, size=0;
            if (t.size() < 3 || !parseI64(t[1],speed) || !parseI64(t[2],size)) return false;
            ns.projectileSpeed = int(std::clamp(speed, 50LL, 300LL)); ns.tankSize = TankSize(int(std::clamp(size, 0LL, 2LL)));
        } else if (line.rfind("players ", 0) == 0) {
            long long n=0; if (!parseI64(line.substr(8), n) || n < 1 || n > 16) return false;
            nplayers.assign(size_t(n), Player()); sawPlayers = true; pidx = size_t(-1);
        } else if (line.rfind("p ", 0) == 0) {
            auto t = splitWS(line);
            if (t.size() < 11) return false;
            long long idx=0, ai=0, team=0, icon=0, money=0, wins=0, score=0; uint64_t col=0; bool ad=false;
            if (!parseI64(t[1],idx) || !parseI64(t[3],ai) || !parseU64(t[4],col) || !parseI64(t[5],team) || !parseI64(t[6],icon) || !parseI64(t[7],money) || !parseI64(t[8],wins) || !parseI64(t[9],score) || !parseBool01(t[10],ad)) return false;
            if (idx < 0 || idx >= (long long)nplayers.size() || !validAi(int(ai))) return false;
            Player& p = nplayers[size_t(idx)];
            p.name = unesc(t[2]); p.ai = AiType(int(ai)); p.color = uint32_t(col); p.team = int(team); p.icon = int(icon); p.money = long(money); p.wins = int(wins); p.score = long(score); p.autoDefense = ad;
            for (int& v : p.inv) v = 0;
            p.memValid = false;
            pidx = size_t(idx);
        } else if (line.rfind("inv", 0) == 0) {
            auto t = splitWS(line);
            if (pidx >= nplayers.size()) return false;
            for (int k = 0; k < NUM_ITEMS && k + 1 < int(t.size()); k++) {
                long long v=0; if (!parseI64(t[k + 1], v)) return false;
                nplayers[pidx].inv[k] = std::clamp(int(v), 0, 99);
            }
        } else if (line.rfind("tanks ", 0) == 0) {
            long long n=0; if (!parseI64(line.substr(6), n) || n < 1 || n > 16) return false;
            ntanks.assign(size_t(n), Tank()); sawTanks = true; tidx = 0;
        } else if (line.rfind("t ", 0) == 0) {
            auto t = splitWS(line);
            if (t.size() < 18 || tidx >= ntanks.size()) return false;
            Tank& tk = ntanks[tidx++];
            long long player=0, alive=0, angle=0, power=0, weapon=0, shieldType=0, selShield=0, chute=0, chuteThreshold=0, guidance=0, trigger=0, fuel=0, lastAttacker=0;
            float x=0,y=0,shieldEnergy=0;
            if (!parseI64(t[1],player) || !parseF(t[2],x) || !parseF(t[3],y) || !parseF(t[4],tk.hp) || !parseI64(t[5],alive) || !parseI64(t[6],angle) || !parseI64(t[7],power) || !parseI64(t[8],weapon) || !parseI64(t[9],shieldType) || !parseF(t[10],shieldEnergy) || !parseI64(t[11],selShield) || !parseI64(t[12],chute) || !parseI64(t[13],chuteThreshold) || !parseI64(t[14],guidance) || !parseI64(t[15],trigger) || !parseI64(t[16],fuel) || !parseI64(t[17],lastAttacker)) return false;
            tk.player=int(player); tk.x=x; tk.y=y; tk.alive=alive!=0; tk.angle=std::clamp(int(angle),0,180); tk.power=std::max(0,int(power)); tk.weapon=std::clamp(int(weapon),0,NUM_ITEMS-1); tk.shieldType=int(shieldType); tk.shieldEnergy=shieldEnergy; tk.selShield=int(selShield); tk.chute=chute!=0; tk.chuteThreshold=int(chuteThreshold); tk.guidance=int(guidance); tk.trigger=trigger!=0; tk.fuel=std::max(0,int(fuel)); tk.lastAttacker=int(lastAttacker);
            if (tk.hp < 0) tk.hp = 0;
        } else if (line.rfind("market", 0) == 0) {
            auto t=splitWS(line); for (int k=0;k<NUM_ITEMS && k+1<int(t.size());k++) { long long v=0; if (!parseI64(t[k+1],v)) return false; nmarket[k]=long(v); }
        } else if (line.rfind("demand", 0) == 0) {
            auto t=splitWS(line); for (int k=0;k<NUM_ITEMS && k+1<int(t.size());k++) { long long v=0; if (!parseI64(t[k+1],v)) return false; ndemand[k]=int(v); }
        } else if (line.rfind("order", 0) == 0) {
            auto t=splitWS(line); norder.clear(); for (size_t i=1;i<t.size();i++) { long long v=0; if (!parseI64(t[i],v)) return false; norder.push_back(int(v)); }
        } else if (line.rfind("terrain ", 0) == 0) {
            auto t=splitWS(line);
            if (t.size() < 4) return false;
            long long tw=0, th=0; if (!parseI64(t[1],tw) || !parseI64(t[2],th)) return false;
            if (tw != FIELD_W || th != FIELD_H) return false;
            nterrain = Terrain();
            nterrain.name = unesc(t[3]);
            for (int y = 0; y < FIELD_H; y++) {
                if (!std::getline(in, line)) return false;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                int x = 0;
                size_t pos = 0;
                while (pos < line.size() && x < FIELD_W) {
                    size_t colon = line.find(':', pos);
                    if (colon == std::string::npos || colon == pos) return false;
                    size_t comma = line.find(',', colon + 1);
                    std::string runStr = line.substr(pos, colon - pos);
                    std::string hex = line.substr(colon + 1, (comma == std::string::npos ? line.size() : comma) - (colon + 1));
                    long long run = 0;
                    if (!parseI64(runStr, run) || run <= 0) return false;
                    char* e = nullptr; errno = 0; unsigned long cv = std::strtoul(hex.c_str(), &e, 16);
                    if (errno != 0 || !e || *e != '\0') return false;
                    uint32_t c = uint32_t(cv);
                    if (x + int(run) > FIELD_W) return false;
                    for (int k = 0; k < int(run); k++, x++) nterrain.cell[size_t(y) * FIELD_W + x] = c;
                    if (comma == std::string::npos) { pos = line.size(); break; }
                    pos = comma + 1;
                }
                if (x != FIELD_W) return false;
            }
            haveTerrain = true;
        } else {
            // Unknown line: ignore for forward-ish tolerance? no, better strict for corruption detection.
            return false;
        }
    }

    if (!sawSet || !sawPlayers || !sawTanks || !haveTerrain) return false;
    if (nplayers.empty() || ntanks.empty()) return false;
    if (ntanks.size() != nplayers.size()) return false;
    if (ns.numPlayers != int(nplayers.size())) ns.numPlayers = int(nplayers.size());
    // validate players/tanks
    for (size_t i = 0; i < nplayers.size(); i++) {
        if (nplayers[i].name.empty()) nplayers[i].name = "Player " + std::to_string(i + 1);
        nplayers[i].team = std::clamp(nplayers[i].team, 0, 15);
        if (nplayers[i].icon < 0) nplayers[i].icon = 0;
    }
    for (size_t i = 0; i < ntanks.size(); i++) {
        if (ntanks[i].player < 0 || ntanks[i].player >= int(nplayers.size())) return false;
        ntanks[i].x = std::clamp(ntanks[i].x, 0.0f, float(FIELD_W - 1));
        ntanks[i].y = std::clamp(ntanks[i].y, 0.0f, float(FIELD_H - 1));
        if (!std::isfinite(ntanks[i].hp) || !std::isfinite(ntanks[i].x) || !std::isfinite(ntanks[i].y) || !std::isfinite(ntanks[i].shieldEnergy)) return false;
    }
    // validate order
    {
        std::vector<int> validOrder;
        std::vector<bool> seen(ntanks.size(), false);
        for (int v : norder) {
            if (v >= 0 && v < int(ntanks.size()) && !seen[size_t(v)]) { validOrder.push_back(v); seen[size_t(v)] = true; }
        }
        if (validOrder.empty()) {
            for (size_t i=0;i<ntanks.size();i++) if (ntanks[i].alive) validOrder.push_back(int(i));
        }
        norder.swap(validOrder);
    }
    if (norderPos < 0) norderPos = 0;
    if (!norder.empty()) norderPos = norderPos % int(norder.size());
    else norderPos = 0;
    if (ncurrent < 0 || ncurrent >= int(ntanks.size())) {
        ncurrent = -1;
        for (size_t i=0;i<ntanks.size();i++) if (ntanks[i].alive) { ncurrent=int(i); break; }
    }
    nwind = std::clamp(nwind, -1000, 1000);
    nturnCount = std::max(0, nturnCount);
    nround = std::max(0, nround);
    if (nstate == State::Projectiles || nstate == State::Settling || nstate == State::TurnDelay) nstate = State::Aiming;
    if (nstate != State::RoundOver && nstate != State::GameOver && nstate != State::Idle) nstate = State::Aiming;

    // Commit
    set = ns;
    players = std::move(nplayers);
    tanks = std::move(ntanks);
    order = std::move(norder);
    for (int i=0;i<NUM_ITEMS;i++) { marketPrice[i]=nmarket[i]; marketDemand[i]=ndemand[i]; }
    terrain = std::move(nterrain);
    rng = Rng(seed);
    round = nround; current = ncurrent; turnCount = nturnCount; wind = nwind; orderPos = norderPos; lastRoundWinner = nlastWinner;
    state = nstate; roundWalls = nwalls; roundSky = nsky;
    projs.clear(); fluids.clear(); effects.clear(); particles.clear(); speech.clear(); sounds.clear();
    phys.gravity = set.gravity * PhysParams::GRAVITY_PER_SETTING;
    phys.windAccel = wind * PhysParams::WIND_PER_UNIT;
    phys.viscosity = float(set.airViscosity);
    phys.walls = roundWalls;
    phys.ext = set.bordersExtend;
    projPhase = 0;
    for (Tank& tk : tanks) tk.scale = tankSizeFactor(set.tankSize);
    attackTalk = loadLines(assetDir + "/talk_attack.txt");
    dieTalk = loadLines(assetDir + "/talk_die.txt");
    fast = false;
    lastImpactValid = false; lastImpactOwner = -1;
    if (current >= 0 && current < int(tanks.size()) && !tanks[current].alive) {
        int repl = -1;
        for (int idx : order) if (idx >=0 && idx < int(tanks.size()) && tanks[idx].alive) { repl = idx; break; }
        if (repl < 0) for (size_t i=0;i<tanks.size();i++) if (tanks[i].alive) { repl=int(i); break; }
        if (repl >= 0) current = repl;
    }
    log = tr("msg.game_loaded");
    return true;
}

} // namespace se
