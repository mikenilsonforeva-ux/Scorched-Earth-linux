#include "game.h"
#include <fstream>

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
    phys.gravity = set.gravity * 1000.0f;
    phys.windAccel = wind * 0.08f;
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
    log = "Round " + std::to_string(round);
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
    log = winner >= 0 ? players[winner].name + " wins the round" : "Nobody survived";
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
    for (size_t i = 0; i < tanks.size(); i++) if (tanks[i].alive) { tanks[i].alive = false; tanks[i].hp = 0; explode(tanks[i].x, tanks[i].y - 4, 24, -2, 0); }
    projs.clear(); fluids.clear();
    endRound(); lastRoundWinner = -1; log = "Mass kill";
}

void Game::retreat() {
    if (current < 0 || state != State::Aiming) return;
    Tank& t = tanks[current];
    t.alive = false; t.hp = 0;
    explode(t.x, t.y - 4, 26 * scaleFactor(set.scale), -2, 1.0f);
    log = players[current].name + " retreated";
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
    // Firing Delay controls the projectile clock. Falling Delay has its own
    // clock so changing one never silently changes the other.
    int fallSteps = 0;
    if (state == State::Projectiles || state == State::Settling) {
        fallingAccum += float(std::clamp(set.firingDelay, 1, 1000)) /
                        (10.0f * float(std::clamp(set.fallingDelay, 1, 1000)));
        fallSteps = int(fallingAccum);
        fallingAccum -= float(fallSteps);
    }

    switch (state) {
    case State::Projectiles: {
        size_t n = projs.size();   // newly spawned children are stepped next tick
        for (size_t i = 0; i < n; i++) {
            Proj cur = projs[i];      // work on a copy: spawning children may reallocate `projs`
            stepProj(cur);
            projs[i] = std::move(cur);
        }
        projs.erase(std::remove_if(projs.begin(), projs.end(), [](const Proj& p) { return p.life < 0 && p.life <= -999000; }), projs.end());
        for (int i = 0; i < fallSteps; ++i) {
            stepFluids();
            tankFall();
        }
        flightTime += PhysParams::DT;
        if (projs.empty() && fluids.empty()) { state = State::Settling; settleTicks = 0; }
        break;
    }
    case State::Settling: {
        bool suspend = set.suspendDirt > 0 && !disruptNow && rng.uni() * 100 < set.suspendDirt && settleTicks == 0 && (dirtSuspended = true);
        if (settleTicks == 0 && !suspend) dirtSuspended = false;
        if (disruptNow) { terrain.settleAll(); disruptNow = false; dirtSuspended = false; }
        for (int i = 0; i < fallSteps; ++i) {
            bool moved = false;
            if (!dirtSuspended) { moved |= terrain.settleStep(); moved |= terrain.settleStep(); }
            tankFall();
            for (auto& t : tanks) moved |= (t.alive && t.falling);
            if (!fluids.empty()) { stepFluids(); moved = true; }
            settleTicks = moved ? 1 : settleTicks + 1;
            if (!moved && settleTicks > 18) {
                if (state == State::Settling) endTurnChecks();
                break;
            }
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
    const float firingRate = 100.0f / float(std::clamp(set.firingDelay, 1, 1000));
    const float firingDt = realDt * firingRate;
    for (auto& e : effects) e.age += firingDt;
    effects.erase(std::remove_if(effects.begin(), effects.end(), [](const Effect& e) { return e.age >= e.life; }), effects.end());
    for (auto& p : particles) { p.life -= firingDt; p.vy += 260 * firingDt; p.x += p.vx * firingDt; p.y += p.vy * firingDt; }
    particles.erase(std::remove_if(particles.begin(), particles.end(), [](const Particle& p) { return p.life <= 0; }), particles.end());
    for (auto& t : tanks) t.flash = std::max(0.0f, t.flash - realDt);
    wallFlash = std::max(0.0f, wallFlash - realDt);
    if (state == State::Aiming && current >= 0 && players[current].ai != AiType::Human) {
        aiThink -= realDt;
        if (aiThink <= 0) aiAct();
    }
    if (state == State::Projectiles || state == State::Settling || state == State::TurnDelay) {
        float speed = timeScale * ((state == State::Projectiles || state == State::Settling) ? firingRate : 1.0f) * (fast && aliveCount() > 0 && [&] { for (size_t i = 0; i < tanks.size(); i++) if (tanks[i].alive && players[i].ai == AiType::Human) return false; return true; }() ? 4.0f : 1.0f);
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

} // namespace se
