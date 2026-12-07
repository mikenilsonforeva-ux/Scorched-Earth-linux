// Measures AI first-shot accuracy per skill level (diagnostic tool).
#include "../src/core/game.h"
#include <cstdio>
using namespace se;
int main(int argc, char** argv) {
    std::string assets = argc > 1 ? argv[1] : "assets";
    AiType types[] = {AiType::Moron, AiType::Shooter, AiType::Tosser, AiType::Chooser, AiType::Spoiler, AiType::Cyborg};
    for (AiType ty : types) {
        double err = 0; int hits = 0, n = 0; double hpLoss = 0;
        for (int seed = 1; seed <= 40; seed++) {
            Settings s; s.maxWind = 150; s.percentMountains = 0; s.initialCash = 0; s.walls = Walls::Wrap;
            Game g(seed * 977); g.assetDir = assets;
            std::vector<Player> pl(2); pl[0].ai = ty; pl[1].ai = AiType::Human;
            g.newGame(s, pl); g.startRound();
            g.current = 0; g.state = State::Aiming;
            float tx = g.tanks[1].x, ty2 = g.tanks[1].y - 5;
            g.aiAct(); g.runUntilIdle();
            if (g.lastImpactValid) { double e = std::hypot(g.lastImpact.x - tx, g.lastImpact.y - ty2); err += e; n++; if (e < 15) hits++; }
            hpLoss += 100 - g.tanks[1].hp;
        }
        std::printf("%-10s mean miss %6.1f px  within 15px: %2d/%d  avg dmg %.1f\n", aiName(ty), n ? err / n : 0, hits, n, hpLoss / 40);
    }
}
