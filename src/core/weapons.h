#pragma once
#include "common.h"

namespace se {

enum class WKind {
    Missile, Mirv, LeapFrog, Funky, Napalm, Tracer, Roller, RiotCharge, RiotBomb,
    Digger, Sandhog, DirtBall, LiquidDirt, DirtCharge, EarthDisrupter, Plasma, Laser,
    Accessory
};

// Weapons and accessories share one item index space (inventory is one array).
enum ItemId {
    BABY_MISSILE, MISSILE, BABY_NUKE, NUKE, LEAP_FROG, FUNKY_BOMB, MIRV, DEATHS_HEAD,
    NAPALM, HOT_NAPALM, TRACER, SMOKE_TRACER, BABY_ROLLER, ROLLER, HEAVY_ROLLER,
    RIOT_CHARGE, RIOT_BLAST, RIOT_BOMB, HEAVY_RIOT_BOMB, BABY_DIGGER, DIGGER, HEAVY_DIGGER,
    BABY_SANDHOG, SANDHOG, HEAVY_SANDHOG, DIRT_CLOD, DIRT_BALL, TON_OF_DIRT, LIQUID_DIRT,
    DIRT_CHARGE, EARTH_DISRUPTER, PLASMA_BLAST, LASER,
    NUM_WEAPONS,
    // accessories
    HEAT_GUIDANCE = NUM_WEAPONS, BALLISTIC_GUIDANCE, HORZ_GUIDANCE, VERT_GUIDANCE, LAZY_BOY,
    PARACHUTE, BATTERY, MAG_DEFLECTOR, SHIELD, FORCE_SHIELD, HEAVY_SHIELD, SUPER_MAG,
    AUTO_DEFENSE, FUEL_TANK, CONTACT_TRIGGER,
    NUM_ITEMS
};

struct ItemDef {
    const char* name;
    int cost;     // dollars per bundle (SCORCH.DOC, "Available Weapons/Accessories")
    int bundle;   // bundle size
    int radius;   // blast radius (0 = n/a)
    int arms;     // arms level 0..4
    WKind kind;
    int p1;       // kind specific: warheads / particles / tunnel length / wedge angle
    int p2;       // kind specific: secondary radius
};

const ItemDef& item(int id);
inline bool isWeapon(int id) { return id >= 0 && id < NUM_WEAPONS; }
inline bool isGuidance(int id) { return id >= HEAT_GUIDANCE && id <= LAZY_BOY; }
inline bool isShield(int id) { return id >= MAG_DEFLECTOR && id <= SUPER_MAG; }

// Shield strength (energy points absorbed). Approximations: the manual gives no numbers.
int shieldStrength(int id);

} // namespace se
