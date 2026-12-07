#include "weapons.h"

namespace se {

// name, cost, bundle, radius, arms, kind, p1, p2     -- numbers from SCORCH.DOC tables;
// p1/p2 are our own tuning of behaviours the manual describes only in words.
static const ItemDef kItems[NUM_ITEMS] = {
    {"Baby Missile", 400, 10, 10, 0, WKind::Missile, 0, 0},
    {"Missile", 1875, 5, 20, 0, WKind::Missile, 0, 0},
    {"Baby Nuke", 10000, 3, 40, 0, WKind::Missile, 0, 0},
    {"Nuke", 12000, 1, 75, 1, WKind::Missile, 0, 0},
    {"Leap Frog", 10000, 2, 20, 3, WKind::LeapFrog, 3, 0},       // radii 20,25,30
    {"Funky Bomb", 7000, 2, 80, 4, WKind::Funky, 9, 22},         // 9 sub-bombs, total ~80
    {"MIRV", 10000, 3, 20, 2, WKind::Mirv, 5, 20},
    {"Death's Head", 20000, 1, 35, 4, WKind::Mirv, 9, 35},
    {"Napalm", 10000, 10, 0, 2, WKind::Napalm, 90, 1},
    {"Hot Napalm", 20000, 2, 0, 4, WKind::Napalm, 170, 2},
    {"Tracer", 10, 20, 0, 0, WKind::Tracer, 0, 0},
    {"Smoke Tracer", 500, 10, 0, 1, WKind::Tracer, 1, 0},
    {"Baby Roller", 5000, 10, 10, 2, WKind::Roller, 0, 0},
    {"Roller", 6000, 5, 20, 2, WKind::Roller, 0, 0},
    {"Heavy Roller", 6750, 2, 45, 3, WKind::Roller, 0, 0},
    {"Riot Charge", 2000, 10, 36, 2, WKind::RiotCharge, 38, 0},  // p1 = half-angle deg
    {"Riot Blast", 5000, 5, 60, 3, WKind::RiotCharge, 55, 0},
    {"Riot Bomb", 5000, 5, 30, 3, WKind::RiotBomb, 0, 0},
    {"Heavy Riot Bomb", 4750, 2, 45, 3, WKind::RiotBomb, 0, 0},
    {"Baby Digger", 3000, 10, 0, 0, WKind::Digger, 28, 3},       // length, tunnel radius
    {"Digger", 2500, 5, 0, 0, WKind::Digger, 40, 5},
    {"Heavy Digger", 6750, 2, 0, 1, WKind::Digger, 55, 8},
    {"Baby Sandhog", 10000, 10, 0, 0, WKind::Sandhog, 4, 3},     // warheads, radius
    {"Sandhog", 16750, 5, 0, 0, WKind::Sandhog, 7, 4},
    {"Heavy Sandhog", 25000, 2, 0, 1, WKind::Sandhog, 11, 5},
    {"Dirt Clod", 5000, 10, 20, 0, WKind::DirtBall, 0, 0},
    {"Dirt Ball", 5000, 5, 35, 0, WKind::DirtBall, 0, 0},
    {"Ton of Dirt", 6750, 2, 70, 1, WKind::DirtBall, 0, 0},
    {"Liquid Dirt", 5000, 10, 0, 2, WKind::LiquidDirt, 220, 0},
    {"Dirt Charge", 5000, 5, 0, 1, WKind::DirtCharge, 45, 40},
    {"Earth Disrupter", 5000, 10, 0, 0, WKind::EarthDisrupter, 0, 0},
    {"Plasma Blast", 9000, 5, 75, 3, WKind::Plasma, 0, 0},       // radius 10..75 by batteries
    {"Laser", 5000, 5, 0, 2, WKind::Laser, 0, 0},
    // accessories: name, cost, bundle, -, arms
    {"Heat Guidance", 10000, 6, 0, 2, WKind::Accessory, 0, 0},
    {"Ballistic Guidance", 10000, 2, 0, 2, WKind::Accessory, 0, 0},
    {"Horz Guidance", 15000, 5, 0, 1, WKind::Accessory, 0, 0},
    {"Vert Guidance", 20000, 5, 0, 1, WKind::Accessory, 0, 0},
    {"Lazy Boy", 20000, 2, 0, 3, WKind::Accessory, 0, 0},
    {"Parachute", 10000, 8, 0, 2, WKind::Accessory, 0, 0},
    {"Battery", 5000, 10, 0, 2, WKind::Accessory, 0, 0},
    {"Mag Deflector", 10000, 2, 0, 2, WKind::Accessory, 0, 0},
    {"Shield", 20000, 3, 0, 3, WKind::Accessory, 0, 0},
    {"Force Shield", 25000, 3, 0, 3, WKind::Accessory, 0, 0},
    {"Heavy Shield", 30000, 2, 0, 4, WKind::Accessory, 0, 0},
    {"Super Mag", 40000, 2, 0, 4, WKind::Accessory, 0, 0},
    {"Auto Defense", 1500, 1, 0, 3, WKind::Accessory, 0, 0},
    {"Fuel Tank", 10000, 10, 0, 3, WKind::Accessory, 0, 0},
    {"Contact Trigger", 1000, 25, 0, 3, WKind::Accessory, 0, 0},
};

const ItemDef& item(int id) { return kItems[std::clamp(id, 0, NUM_ITEMS - 1)]; }

int shieldStrength(int id) {
    switch (id) {
    case MAG_DEFLECTOR: return 40;
    case SHIELD: return 100;
    case FORCE_SHIELD: return 150;
    case HEAVY_SHIELD: return 300;
    case SUPER_MAG: return 400;
    }
    return 0;
}

} // namespace se
