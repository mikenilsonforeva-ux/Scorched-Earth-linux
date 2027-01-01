#pragma once
#include "tooltip.h"
#include "aim_repeat.h"
#include "../core/audio.h"
#include "../core/game.h"
#include "../core/i18n.h"
#include "../render/renderer.h"
#include <array>
#include <functional>

namespace se {

struct InputEvent {
    enum Type { KeyDown, KeyUp, Text, MouseMove, MouseDown, Wheel, MouseLeave } type = KeyDown;
    Key key = Key::None;
    char ch = 0;
    float x = 0, y = 0;     // logical coordinates
    int button = 1;         // 1 left, 2 middle, 3 right
    int wheel = 0;
};

struct MenuItem {
    std::string label;
    std::function<std::string()> value;
    std::function<void(int)> change;
    std::function<void()> activate;
    std::string tip = {};   // translation key of the hover description
};
struct Menu {
    std::string title, hint;
    std::vector<MenuItem> items;
    int sel = 0, scroll = 0;
};

enum class Screen { Title, Menu, Shop, Play, RoundEnd, GameEnd };
enum class Overlay { None, System, Panel, Inventory, Target, Battery, Info, TankInfo, Retreat, Move, Rebind, Help };
enum class MenuId { Main, NewGame, Players, Options, Physics, Landscape, Economy, PlayOpts, Weapons, Video, Audio, Keys, System };

class App {
public:
    Config cfg;
    Game game;
    AudioMixer audio;
    Renderer ren;
    bool wantQuit = false;
    bool videoChanged = false;      // platform should re-create the texture / toggle fullscreen
    std::string cfgPath;
    std::string assets;
    I18n i18n;

    App(const std::string& assetDir, const std::string& configPath, uint64_t seed);
    void event(const InputEvent& e);
    void update(float dt);
    Menu build(MenuId id);
    Tooltip tip;                    // hover description of the current menu item
    void draw();

    // exposed for tests / scripted runs
    Screen screen = Screen::Title;
    Overlay overlay = Overlay::None;
    MenuId menuId = MenuId::Main;
    Menu menu;
    void openMenu(MenuId id);
    void startNewGame();
    void syncPresentation();
    int videoPreset() const;
    std::vector<Player> setup;

private:
    std::array<bool, size_t(Key::Count)> down{};
    AimRepeat powerKeys, angleKeys;
    float clickT = 10, lastClickX = 0, lastClickY = 0, time = 0, menuT = 0;
    int shopPlayer = 0, shopSel = 0, shopGroup = 0, shopScroll = 0;
    std::vector<int> shopQueue;
    int invSel = 0, panelSel = 0, hoverTank = -1, infoTank = -1;
    int editName = -1;             // player index whose name is being typed
    int rebindAction = -1, rebindSlot = 0;
    FireParams pending;
    bool batteriesChosen = false;
    float mx = 0, my = 0;
    std::string toast; float toastT = 0;
    bool tipArmed = false, tipByMouse = false;
    std::vector<std::string> tipLines;
    int tipLinesKey = -1;
    bool menuActive() const;
    int tipTarget() const;
    void drawTooltip();
    Screen lastScreen = Screen::Title;
    Overlay lastOverlay = Overlay::None;
    float screenFade = 0, overlayFade = 0;   // visual-only screen/overlay transition veil

    void menuKey(Key k);
    void menuClick(float x, float y, int button);
    void back();
    void playKey(const InputEvent& e);
    void playMouse(const InputEvent& e);
    void tryFire();
    void aimAt(float x, float y);
    void beginShopping();
    void shopKey(Key k);
    void nextShopper();
    void finishShopping();
    void afterRound();
    void applyDifficulty();
    void applyVideoPreset(int preset);
    float menuTop() const;
    int menuVis() const;
    void menuHover(float y);
    void say(const std::string& s) { toast = s; toastT = 2.5f; }
    std::vector<int> shopList() const;
    void drawMenu(const Menu& m, float cx, float top);
    void drawShop();
    void drawPlayOverlays();
    void drawPanel(float x, float y, float w, float h);
    void drawTitle();
    void drawRoundEnd(bool final);
    bool humanTurn() const;
    void sync();
};

} // namespace se
