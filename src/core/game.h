#pragma once
#include "common.h"
#include "config.h"
#include "terrain.h"
#include "weapons.h"
#include <functional>
#include <string>
#include <vector>

namespace se {

enum class AiType { Human, Moron, Shooter, Poolshark, Tosser, Chooser, Spoiler, Cyborg, Unknown };
const char* aiName(AiType t);

// Physics constants shared by the live simulation and the AI predictor.
//
// CONFIRMED from the original DOS binary (segments 2a4a:01c4 / 2a4a:0b1f):
//   position += velocity * 0.02   (per simulation frame, dt coefficient)
//   velocity *= (1 - viscosity / 10000)  (air viscosity per frame)
//   velocity.y -= 50 * GRAVITY    (per frame; GRAVITY is the .05..10 setting)
//   velocity.x += WIND / 40       (per frame; WIND is the 0..max wind value)
//   launch: velocity = power * (cos angle, sin angle)
// The port runs a 640-wide world (2x the original 320) and integrates in
// seconds, so every value is converted with the world scale and a 30 Hz
// reference frame rate.  The trajectory shape is independent of that frame
// rate; only real-time playback speed and the wind/gravity ratio depend on it.
struct PhysParams {
    float gravity = 360;     // px/s^2; startRound sets set.gravity * GRAVITY_PER_SETTING
    float windAccel = 0;     // px/s^2; startRound sets wind * WIND_PER_UNIT
    float viscosity = 0;     // original 0..20 air-viscosity setting
    Walls walls = Walls::Wrap;
    int ext = 75;

    static constexpr float WORLD_SCALE = 2.0f;      // 640 / 320 original pixels
    static constexpr float ORIGINAL_FPS = 30.0f;    // reference frame rate
    static constexpr float SPEED_PER_POWER = WORLD_SCALE * 0.02f * ORIGINAL_FPS;      // 1.2 px/s
    static constexpr float GRAVITY_PER_SETTING = WORLD_SCALE * ORIGINAL_FPS * ORIGINAL_FPS; // 1800
    static constexpr float WIND_PER_UNIT = GRAVITY_PER_SETTING / 2000.0f;             // 0.9 px/s per wind unit
    static constexpr float DT = 1.0f / 120.0f;
};

struct Ball { float x, y, vx, vy; };
enum class BallStatus { Flying, Lost, WallHit };
// One integration substep including wall rules. Used by both Game and AI prediction.
BallStatus ballStep(const PhysParams& p, Ball& b, float dt, Walls wallMode);

struct Player {
    std::string name;
    AiType ai = AiType::Human;
    uint32_t color = 0;
    int team = 0;
    int icon = 0;
    long money = 0;
    int wins = 0;
    long score = 0;
    int inv[NUM_ITEMS] = {};
    bool autoDefense = false;
    // AI memory
    int memTarget = -1;
    float memErrX = 0, memErrY = 0;
    int memAngle = -1, memPower = -1;
    bool memValid = false;
    int grudge[16] = {};
};

// A talking-tank line in the current language; `original` (from the text file) if untranslated.
std::string talkLine(const char* kind, int index, const std::string& original);

struct Tank {
    int player = 0;
    float x = 0, y = 0;            // x centre, y = ground contact (base)
    float hp = 100;
    bool alive = true;
    int angle = 90;                // 0..180 (0 = right, 90 = up, 180 = left)
    int power = 500;
    int weapon = BABY_MISSILE;
    int shieldType = -1;           // engaged shield item id
    float shieldEnergy = 0;
    int selShield = -1;
    bool chute = true;
    int chuteThreshold = 5;
    int guidance = -1;
    bool trigger = false;
    int fuel = 0;
    bool falling = false;
    float fallVy = 0, fallDist = 0;
    bool chuteOpen = false;
    int lastAttacker = -1;
    float flash = 0;
    float turretX() const { return x; }
    float scale = 1.0f;   // tank size setting; multiplies every offset from the ground point
    float turretY() const { return y - 7 * scale; }
    int maxPower() const { return std::max(0, int(hp * 10)); }
};

enum class PMode { Flying, Rolling, Tunneling, Digging, Sandhog };
struct Proj {
    float x, y, vx, vy;
    int item = BABY_MISSILE;
    int owner = 0;
    int stage = 0;          // leap frog stage / child index
    float radius = 10;      // explosion radius for this warhead
    PMode mode = PMode::Flying;
    bool child = false;     // spawned warhead (does not fizzle, no MIRV split)
    bool trigger = false;
    int guidance = -1;
    float tx = 0, ty = 0;   // guidance target
    bool hasTarget = false;
    bool splitDone = false;
    float budget = 0;       // tunnelling energy / remaining dig length
    float dirx = 0, diry = 0;
    int life = 0, calm = 0;
    bool inDirt = false;
    int bounces = 0;
    float shotAt = 0;
    std::vector<Vec2> trail;
    uint32_t color = 0xFFFFFFFF;
};

struct Fluid {
    float x, y, vx, vy;
    bool napalm;       // false = liquid dirt
    int owner;
    int life;
    int hot;           // damage level
    bool resting = false;
    uint32_t color = 0;
    int age = 0;
};

struct Effect {
    enum Type { Explosion, Beam, Lightning, Puff, Text, Chute, Plasma, Wedge, Ring } type;
    float x, y, x2, y2, r, age, life;
    uint32_t color;
    std::string text;
};
struct Particle { float x, y, vx, vy, life, max; uint32_t color; float size; };

enum class Snd { Fire, Explode, ExplodeBig, Hit, Dirt, Roll, Napalm, Laser, Plasma, Death, Click, Shield, Chute, Buy, Error, Lightning, Funky, Tunnel };
struct SoundEvent { Snd id; float pan; float vol; };

enum class State { Idle, Aiming, Projectiles, Settling, TurnDelay, RoundOver, GameOver };

struct AiDecision { int angle = 90, power = 500, weapon = BABY_MISSILE, target = -1; bool useShield = false; };

struct FireParams {
    int batteries = 0;    // plasma / laser
    bool hasTarget = false; float tx = 0, ty = 0;   // guidance target
};

class Game {
public:
    Settings set;
    Rng rng;
    Terrain terrain;
    std::vector<Player> players;
    std::vector<Tank> tanks;      // one per player, alive flag marks survivors
    std::vector<Proj> projs;
    std::vector<Fluid> fluids;
    std::vector<Effect> effects;
    std::vector<Particle> particles;
    std::vector<SoundEvent> sounds;
    std::vector<int> order;
    std::vector<std::string> attackTalk, dieTalk;
    std::vector<std::pair<int, std::string>> speech; // tank index, text
    std::string assetDir;

    State state = State::Idle;
    int round = 0, current = -1, turnCount = 0;
    int wind = 0;
    Walls roundWalls = Walls::Wrap;
    Sky roundSky = Sky::Stars;
    PhysParams phys;
    float timer = 0;
    float timeScale = 1.0f;      // matches the original 30 Hz simulation cadence
    bool fast = false;
    float wallFlash = 0;
    std::string log;              // last notable event line (for the HUD)
    long marketPrice[NUM_ITEMS] = {};
    int marketDemand[NUM_ITEMS] = {};
    int lastRoundWinner = -1;

    explicit Game(uint64_t seed = 1) : rng(seed) {}

    void newGame(const Settings& s, const std::vector<Player>& pl);
    void startRound();
    void update(float realDt);            // advance the live game (AI turns, projectiles, effects)
    void tick();                          // one fixed physics tick (used by update and tests)
    void runUntilIdle(int maxTicks = 200000);  // headless: finish the shot in progress

    // human / AI actions (current tank)
    bool fire(const FireParams& fp = FireParams());
    bool selectWeapon(int dir);           // cycles owned weapons; dir=+1/-1
    bool setWeapon(int item);
    void adjustAngle(int d);
    void adjustPower(int d);
    bool useBattery();
    bool toggleChute();
    bool selectShield(int dir);
    bool engageShield();
    bool selectGuidance(int dir);
    bool toggleTrigger();
    bool moveTank(int dir);
    void retreat();
    void massKill();
    bool needsTarget() const;
    bool needsBatteries() const;

    // economy
    int unitPrice(int itemId) const;      // current bundle price
    bool canBuy(int pl, int itemId) const;
    bool buy(int pl, int itemId);
    int sellOffer(int pl, int itemId) const;   // price for one unit
    bool sell(int pl, int itemId, int qty);
    bool itemAvailable(int itemId) const;
    void aiBuy(int pl);
    long netWorth(int pl) const;

    // queries
    int aliveCount() const;
    bool roundOverNow() const;
    int idxOfLeft(int n) const;           // n-th alive tank from left (0-based)
    float distToTank(float x, float y, int t) const;
    int tankAt(float x, float y, int skipOwnerNear = -1) const;
    bool lineClear(float x0, float y0, float x1, float y1) const;
    // Predict the landing of a shot (no side effects). Returns true if it hit within radius of a tank.
    struct Landing { float x, y; bool hitTank; int tank; float apex; int ticks; };
    Landing predict(float x0, float y0, int angle, int power, int ignoreTank = -1, bool ignoreVisc = false, int dtMul = 1) const;
    Vec2 muzzle(int tankIdx, int angle) const {   // where a shot leaves the barrel
        const Tank& t = tanks[tankIdx]; float a = angle * PI / 180.0f;
        return {t.turretX() + std::cos(a) * 9 * t.scale, t.turretY() - std::sin(a) * 9 * t.scale};
    }
    int rankOf(int pl) const;
    std::vector<int> ranking() const;

    void addSound(Snd s, float x = FIELD_W / 2, float vol = 1.0f);
    void say(int tank, const std::string& t);
    void aiAct();                         // let the current computer tank take its shot now
    void proceed();                       // after RoundOver: next round or GameOver
    bool lastRound() const { return round >= set.rounds; }
    bool save(const std::string& path) const;
    bool load(const std::string& path);
    Vec2 lastImpact; bool lastImpactValid = false; int lastImpactOwner = -1;

private:
    friend struct GameTest;
    int orderPos = 0;
    void buildOrder();
    void nextTurn();
    void endTurnChecks();
    void spawnProj(int tankIdx, const FireParams& fp);
    void stepProj(Proj& p);
    void impact(Proj& p, int hitTank);
    void explode(float x, float y, float r, int owner, float dmgMul = 1.0f, bool carve = true, bool fx = true);
    void damageTank(int t, float dmg, int owner, bool fromFlame = false, bool ownShotIgnoresShield = false);
    void killTank(int t, int owner);
    void tankFall();
    void spawnFluids(float x, float y, bool napalm, int n, int owner, int hot);
    void stepFluids();
    void instantWeapon(int tankIdx, int itemId, const FireParams& fp);
    void addDebris(float x, float y, float r, uint32_t c);
    void guide(Proj& p);
    void endRound();
    void applyScoreDamage(int owner, int victim, float dmg, bool killed);
    float groundUnder(float x) const;
    void applyWalls();
    float flightTime = 0;
    int shotsInFlightOwner = -1;
    bool dirtSuspended = false;
    bool disruptNow = false;
    int settleTicks = 0;
    int projPhase = 0;   // percent of a projectile step owed at the current projectile speed
    int firstImpactOwner = -1;
    bool impactRecorded = false;
    float accum = 0;
    float aiThink = 0;
    float lightningTimer = 0;
};

// AI (ai.cpp)
AiDecision aiDecide(Game& g, int tankIdx);

} // namespace se
