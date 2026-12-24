// OG-705: the menus by keyboard and gamepad (menu_navigation.h) over the retail newmenu.swf: every state that
// MenuManager::setup registers and the game shows, with a stand-in for the world behind it. For each one the arrows must
// reach every button that a finger can press, the focus must be in the picture and go away again, and a press must do what
// a finger's tap does. OPENGANGSTAR_OG705_PICTURES=<folder> writes the pictures, OPENGANGSTAR_OG705_TABLE=1 the buttons.
#include "menu_navigation.h"
#include "menu_runtime.h"
#include "menu_runtime_fx.h"

#include "IFileStream.h"
#include "StateMachine.h"
#include "TouchScreenBase.h"
#include "filesystem.h"
#include "menu_swf.h"
#include "retail_application.h"
#include "retail_device_screen.h"
#include "retail_hud.h"
#include "retail_sprite.h"
#include "win32_touch.h"
#include "world_host_save.h"

#include <cmath>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <process.h>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int checks = 0;
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

std::string environment(const char* name)
{
    char* value = nullptr;
    size_t length = 0;
    if (_dupenv_s(&value, &length, name) || !value) return {};
    const std::string text(value);
    std::free(value);
    return text;
}

constexpr uint32_t enter = 0x0d, pageUp = 0x21, pageDown = 0x22, arrowLeft = 0x25, arrowUp = 0x26, arrowRight = 0x27,
                   arrowDown = 0x28;
constexpr uint16_t dpadUp = 1, dpadDown = 2, dpadLeft = 4, dpadRight = 8, shoulderLeft = 0x100, shoulderRight = 0x200,
                   buttonA = 0x1000;
constexpr double frameMs = 1000.0 / 30;

struct Screen final : TouchScreenBase {
    short getLeftBound() const override { return 0; }
    short getTopBound() const override { return 0; }
    short getRightBound() const override { return short(retailProcessDeviceScreen().width - 1); }
    short getBottomBound() const override { return short(retailProcessDeviceScreen().height - 1); }
    long id(long externalId) { return getID(externalId); }
};

// The pause map over a 1024 x 1024 map picture.
struct MapHost final : RetailMenuMapHost {
    explicit MapHost(Screen& screen) : screen(screen) {}
    void screenDimensions(int32_t& width, int32_t& height) override
    {
        width = retailProcessDeviceScreen().width;
        height = retailProcessDeviceScreen().height;
    }
    RetailMapVector playerPosition() override { return {0, 0, 0}; }
    RetailMapVector playerDirection() override { return {0, 1, 0}; }
    bool playerInVehicle() override { return false; }
    RetailMapVector vehiclePosition() override { return {}; }
    RetailMapVector vehicleDirection() override { return {0, 1, 0}; }
    std::vector<RetailMenuTouch> touches() override
    {
        std::vector<RetailMenuTouch> all;
        const auto list = screen.getTouchIDList();
        for (unsigned i = 0; i < list.count; ++i) {
            const auto* at = screen.getTouchPoint(list.ids[i]);
            const auto* origin = screen.getFirstTouchPoint(list.ids[i]);
            all.push_back({int32_t(list.ids[i]), at->x, at->y, origin->x, origin->y});
        }
        return all;
    }
    std::vector<std::pair<int32_t, bool>> trackedObjects() override { return {}; }
    void updateTrackedFrame(int32_t) override {}
    Screen& screen;
};

struct World final : RetailMenuInGameHost {
    explicit World(Screen& screen) : mapHost(screen), view(mapHost, map, marker)
    {
        map.textureWidth = map.textureHeight = 1024;
        map.worldMinX = map.worldMinY = -1000;
        map.worldMaxX = map.worldMaxY = 1000;
    }
    int32_t missionState() override { return 0; }
    int32_t lastObjectiveText() override { return 0x305f; }
    void initMap() override { view.initMap(); }
    void updateMap() override { view.updateMap(); }
    void updateMarkers() override { view.updateMarkers(); }
    void cleanupMap() override {}
    void quitToMainMenu() override { ++quits; }
    std::vector<uint32_t> availableMissionScripts() override { return {1, 2, 3}; }
    std::optional<RetailMenuMissionRecord> scriptMission(uint32_t script) override
    {
        RetailMenuMissionRecord record;
        record.cashReward = int32_t(script) * 100;
        record.title = record.location = record.objective = 0x305f;
        return record;
    }
    int32_t achievementCount() override { return 40; }
    RetailMenuAchievement achievement(int32_t id) override { return {id % 3, 0x305f, 0x305f, id % 2 == 0}; }
    int32_t statCount() override { return 24; }
    RetailMenuStat stat(int32_t id) override { return {1, 0, 0x30e6, id}; }
    int32_t wantedLevel() override { return wanted; }
    void setWantedLevel(int32_t level) override { wanted = level; }
    void processWantedLevel() override {}
    int32_t playerCash() override { return cash; }
    void subPlayerCash(int32_t amount) override { cash -= amount; }
    int32_t weaponLimitedTo() override { return -1; }
    int32_t playerContext() override { return 0; }
    int32_t playerArmor() override { return 0; }
    void setPlayerArmor(int32_t) override {}
    int32_t playerHealth() override { return 50; }
    int32_t playerMaxHealth() override { return 100; }
    void setPlayerHealth(int32_t) override {}
    void unlockAndSwitchWeapon(int32_t) override {}
    void rentVehicle(int32_t) override {}
    void popApplicationState() override {}
    void startMissionScript(uint32_t) override { ++missions; }
    void finishReviveAnims() override {}
    bool playerDamageDisabled() override { return false; }
    void setPlayerDamageDisabled(bool) override {}
    bool ammoUnlimited() override { return false; }
    void setAmmoUnlimited(bool) override {}
    bool richAsCroesus() override { return false; }
    void setRichAsCroesus(bool) override {}
    int32_t quits = 0, missions = 0, wanted = 3, cash = 1000000;
    RetailMenuMapState map;
    RetailMapMarker marker;
    MapHost mapHost;
    RetailMenuMapView view;
};

struct Bench {
    explicit Bench(const std::filesystem::path& root, const std::filesystem::path& saves)
        : files(root, saves), app(RetailApplicationOwners{files, screen, RetailLanguage::english,
                                                          {retailProcessDeviceScreen().width, retailProcessDeviceScreen().height}}),
          hudSprite(sprite(files)), hud(hudSprite), exports(menuExports(files)),
          menu((app.bindHud(&hud), files), exports, app.strings()), world(screen),
          fx(menu.menuHost().menuFXStack()), keys(menu.keys())
    {
        menu.bindManagerOwners(screen, machine);
        menu.bindGameLoaded(gameLoaded);
        app.bindMenu(&menu.menuManager(), &menu.menuHost());
        app.bindSoundManager(&menu.soundManager());
        menu.bindPreferences(&app.preferences());
        menu.bindPreferenceTarget(&app.preferences());
        menu.enterGame(); // MenuManager::update runs its fingers
        menu.bindInGame(&world);
        menu.bindBrowser([this](const char*) { ++browsers; });
    }
    ~Bench()
    {
        menu.bindBrowser({});
        menu.bindInGame(nullptr);
        menu.bindPreferences(nullptr);
        menu.bindPreferenceTarget(nullptr);
    }
    static RetailSprite sprite(ResourceFileSystem& files)
    {
        const std::unique_ptr<IFileStream> stream(files.openResource("huds.bsprite"));
        require(stream != nullptr, "huds.bsprite is in the retail assets");
        return readRetailSprite(*stream);
    }
    static std::map<uint16_t, std::string> menuExports(ResourceFileSystem& files)
    {
        const std::unique_ptr<IFileStream> stream(files.openResource("newmenu.swf"));
        require(stream != nullptr, "newmenu.swf is in the retail assets");
        return readSwfSplash(*stream).exports;
    }

    void frame()
    {
        machine.update(milliseconds);
        MenuKeyNavigation::Frame now = settings;
        now.elapsedMs = milliseconds;
        for (const auto& finger : keys.step(now)) {
            const Point2D<short> at(finger.x, finger.y);
            const long id = screen.id(100 + finger.id);
            require(finger.x >= 0 && finger.y >= 0 && finger.x <= screen.getRightBound() && finger.y <= screen.getBottomBound(),
                    "every finger is on the screen");
            if (finger.kind == MenuKeyNavigation::Finger::down) {
                ++landings;
                require(!fx.renderFX.controllers[0].pressed, "a press waits for the end of the last one's animation");
                screen.touchBegan(at, id);
            } else if (finger.kind == MenuKeyNavigation::Finger::move) screen.touchMoved(at, id);
            else screen.touchEnded(at, id);
        }
        menu.menuManager().update();
    }
    void frames(int count) { while (count-- > 0) frame(); }
    void press(uint32_t key, int settle = 12)
    {
        keys.key(key, true);
        frame();
        keys.key(key, false);
        frames(settle);
    }
    void pad(uint16_t button, int settle = 12)
    {
        MenuKeyNavigation::Gamepad state;
        state.buttons = button;
        keys.gamepad(state);
        frame();
        keys.gamepad({});
        frames(settle);
    }
    // A finger, as Win32TouchInput puts the mouse there.
    void tap(int16_t x, int16_t y)
    {
        settings.pointer = true;
        const long id = screen.id(1);
        const Point2D<short> at(x, y);
        screen.touchBegan(at, id);
        frames(2);
        screen.touchEnded(at, id);
        settings.pointer = false;
        frames(12);
    }
    std::string top() const { return fx.getCurrentState() ? fx.getCurrentState()->name : ""; }
    void open(const std::string& name)
    {
        menu.menuManager().popAll(true);
        settings = {};
        keys.releaseAll();
        frames(20);
        if (name == "Tutorial" || name == "BlockingTutorial") menu.menuManager().setTutorialIds(0x305f, 0x305f);
        if (name == "Confirm") retailMenuDialogSetMessage(fx, fx.getState("Confirm"), 0x305f);
        if (name == "CopBribe" || name == "CarRepair") {
            retailMenuDialogSetMessage(fx, fx.getState(name.c_str()), 0x305f);
            retailMenuConfirmPaymentSetPrice(fx, 1500);
        }
        menu.menuManager().push(name.c_str(), false);
        frames(30);
        require(top() == name, name + " is the menu on top, not " + top() + ", finger " + std::to_string(screen.getTouchIDList().count));
    }
    void picture(const std::string& name)
    {
        static const std::string folder = environment("OPENGANGSTAR_OG705_PICTURES");
        if (folder.empty()) return;
        const Image image = menu.drawTexts();
        std::ofstream out(std::filesystem::path(folder) / (name + ".ppm"), std::ios::binary);
        out << "P6 " << image.width << ' ' << image.height << " 255\n";
        for (const uint32_t pixel : image.bgra) {
            const uint32_t alpha = pixel >> 24;
            for (const int shift : {16, 8, 0}) out.put(char(((pixel >> shift & 255) * alpha + 90 * (255 - alpha)) / 255));
        }
    }

    ResourceFileSystem files;
    Screen screen;
    RetailApplication app;
    RetailSprite hudSprite;
    RetailHud hud;
    std::map<uint16_t, std::string> exports;
    MenuRuntime menu;
    StateMachine machine;
    bool gameLoaded = true;
    World world;
    RetailMenuFX& fx;
    MenuKeyNavigation& keys;
    MenuKeyNavigation::Frame settings;
    double milliseconds = frameMs;
    int landings = 0, browsers = 0;
};

// How many pixels of the focused button's place the focus changes.
int focusPixels(Bench& bench)
{
    const std::string path = bench.keys.focus();
    MenuKeyNavigation::Button button;
    for (const auto& b : bench.keys.buttons())
        if (b.path == path) button = b;
    const Image with = bench.menu.drawTexts();
    bench.settings.pointer = true;
    bench.frames(12);
    bench.settings.pointer = false;
    const Image without = bench.menu.drawTexts();
    bench.press(arrowUp); // only shows the focus again
    require(bench.keys.focus() == path, "after a touch the first key shows the focus where it was: " + path);
    int changed = 0;
    for (int y = std::max(0, int(button.area[1]) - 4); y < std::min(int(with.height), int(button.area[3]) + 4); ++y)
        for (int x = std::max(0, int(button.area[0]) - 4); x < std::min(int(with.width), int(button.area[2]) + 4); ++x)
            changed += with.bgra[size_t(y) * with.width + size_t(x)] != without.bgra[size_t(y) * with.width + size_t(x)];
    return changed;
}

const std::vector<std::string> pages{
    "MainMenu", "Map", "ServiceMissions", "ServiceWeaponShop", "ServiceCarRental", "ServiceCorruption", "OptionVolumes",
    "OptionControls", "OptionLanguage", "OptionGameSettings", "InfoHelp", "InfoAbout", "InfoAchievements", "InfoStatistics",
    "Confirm", "BlockingTutorial", "Tutorial", "InGameWeaponShop", "InGameCarRental", "CarRepair", "CopBribe"};

std::string shortName(const std::string& path)
{
    const auto dot = path.rfind('.');
    return dot == std::string::npos ? path : path.substr(dot + 1);
}

std::string parentPath(const std::string& path)
{
    const auto dot = path.rfind('.');
    return dot == std::string::npos ? "" : path.substr(0, dot);
}

std::string parentName(const std::string& path)
{
    const auto dot = path.rfind('.');
    return dot == std::string::npos ? "" : shortName(path.substr(0, dot)) + "-";
}

// The way a direction key went over the screen: further that way, and past the edge of the button it left if a button is there.
void checkMove(const std::string& page, const std::vector<MenuKeyNavigation::Button>& all, const std::string& from,
               const std::string& to, int side)
{
    const auto name = shortName(from);
    if (side >= 2 && (name == "btnVolume" || name.find("Left") != std::string::npos || name.find("Right") != std::string::npos))
        return; // a value: sliders(), values()
    const MenuKeyNavigation::Button *start = nullptr, *end = nullptr;
    for (const auto& button : all) {
        if (button.path == from) start = &button;
        if (button.path == to) end = &button;
    }
    require(start && end, page + ": the focus went from a button to a button");
    const size_t axis = side < 2 ? 1 : 0;
    const float sign = side % 2 ? 1.f : -1.f;
    const auto middle = [&](const MenuKeyNavigation::Button& b) { return (b.area[axis] + b.area[axis + 2]) / 2 * sign; };
    const float edge = start->area[side % 2 ? axis + 2 : axis] * sign;
    bool past = false;
    for (const auto& button : all) past = past || (&button != start && middle(button) > edge);
    const std::string text = page + ": " + std::array<const char*, 4>{"up", "down", "left", "right"}[size_t(side)] + " from " +
                             from + " went to " + to;
    if (past) require(end != start && middle(*end) > edge, text + ", not past its edge");
    else require(end == start || middle(*end) > middle(*start), text + ", the wrong way");
}

// Walks over the buttons of the menu on top by the four directions until every direction of every button was tried, or to
// the target. `learned` keeps where each direction went, so that a later walk to a button takes the short way.
using Ways = std::map<std::string, std::array<std::string, 4>>;
std::set<std::string> walk(Bench& bench, const std::string& page, const std::function<void(int)>& go,
                           const std::string& target = {}, Ways* learned = nullptr)
{
    Ways own;
    Ways& ways = learned ? *learned : own;
    std::set<std::string> seen;
    for (int moves = 0; moves < 400; ++moves) {
        const std::string here = bench.keys.focus();
        require(!here.empty(), page + ": a button has the focus");
        if (here == target) return {};
        if (target.empty() && !ways.count(here)) {
            const int changed = focusPixels(bench);
            require(changed >= 40, page + ": the focus on " + here + " is in the picture");
        }
        ways[here];
        for (const auto& button : bench.keys.buttons()) seen.insert(button.path);
        // The nearest direction not tried yet.
        std::deque<std::pair<std::string, int>> queue{{here, -1}};
        std::set<std::string> known{here};
        int next = -1;
        while (!queue.empty() && next < 0) {
            const auto [at, first] = queue.front();
            queue.pop_front();
            for (int side = 0; side < 4 && next < 0; ++side) {
                const auto& to = ways[at][size_t(side)];
                if (to.empty() || to == target) next = first < 0 ? side : first;
                else if (known.insert(to).second) queue.push_back({to, first < 0 ? side : first});
            }
        }
        if (next < 0) break;
        const auto before = bench.keys.buttons();
        go(next);
        require(bench.top() == page, page + ": a direction key stays in the menu");
        if (target.empty()) checkMove(page, before, here, bench.keys.focus(), next);
        ways[here][size_t(next)] = bench.keys.focus();
    }
    std::set<std::string> missing;
    for (const auto& path : seen)
        if (!ways.count(path)) missing.insert(path);
    if (!missing.empty()) {
        std::string text;
        for (const auto& path : missing) text += " " + path;
        for (const auto& [from, to] : ways)
            std::cerr << "  " << from << ": up " << shortName(to[0]) << ", down " << shortName(to[1]) << ", left "
                      << shortName(to[2]) << ", right " << shortName(to[3]) << "\n";
        throw std::runtime_error(page + ": the direction keys do not reach" + text);
    }
    require(target.empty(), page + ": the direction keys do not reach " + target);
    return seen;
}

using Go = std::function<void(int)>;
Go byKeys(Bench& bench)
{
    return [&bench](int side) {
        bench.press(std::array<uint32_t, 4>{arrowUp, arrowDown, arrowLeft, arrowRight}[size_t(side)], 10);
    };
}
Go byPad(Bench& bench)
{
    return [&bench](int side) { bench.pad(std::array<uint16_t, 4>{dpadUp, dpadDown, dpadLeft, dpadRight}[size_t(side)], 10); };
}
Go byStick(Bench& bench)
{
    return [&bench](int side) {
        MenuKeyNavigation::Gamepad state;
        state.leftX = side == 2 ? -0.9f : side == 3 ? 0.9f : 0.1f;
        state.leftY = side == 0 ? 0.9f : side == 1 ? -0.9f : 0.1f;
        bench.keys.gamepad(state);
        bench.frame();
        bench.keys.gamepad({});
        bench.frames(10);
    };
}

// What a press has done: the menus, the world, the requests to the application, the options.
std::string effect(Bench& bench)
{
    auto& host = bench.menu.menuHost();
    std::string text = bench.top() + "/" + std::to_string(host.depth());
    for (const int32_t value : {bench.world.quits, bench.world.missions, bench.world.wanted, bench.world.cash, bench.browsers,
                                int32_t(std::lround(host.sfxVolume() * 100)), int32_t(std::lround(host.musicVolume() * 100)),
                                int32_t(bench.menu.takeNewGameRequest()), int32_t(bench.menu.takeExitRequest())})
        text += "," + std::to_string(value);
    for (int32_t i = 0; i < bench.fx.widgetCount(); ++i)
        if (const auto* widget = bench.fx.widget(i); widget && widget->isVisible()) {
            text += " " + std::string(widget->kind.className);
            const std::string kind = widget->kind.className;
            if (kind == "Widgets::Arrows") text += std::to_string(widget->arrowsCurrentPage());
            if (kind == "Widgets::IGMenu") text += std::to_string(widget->word(0x44));
            if (kind == "Widgets::GameSetting") text += std::to_string(widget->word(0x18));
        }
    return text;
}

void prepare(Bench& bench, const std::string& page)
{
    bench.world.quits = bench.world.missions = bench.browsers = 0;
    bench.world.wanted = 3;
    bench.world.cash = 1000000;
    bench.menu.menuHost().setSfxVolume(0.8f);
    bench.menu.menuHost().setMusicVolume(0.8f);
    bench.open(page);
}

// Every button of every menu: a finger's tap, then the same by the arrows and Enter, then by the gamepad.
void everyButton(Bench& bench)
{
    const bool table = !environment("OPENGANGSTAR_OG705_TABLE").empty();
    for (const auto& page : pages) {
        prepare(bench, page);
        bench.picture(page + "-0");
        bench.press(arrowDown);
        Ways learned;
        const auto all = walk(bench, page, byKeys(bench), {}, &learned);
        for (const auto& path : all) {
            const auto button = shortName(path);
            if (button == "btnVolume") continue; // a slider: sliders()
            prepare(bench, page);
            const auto idle = effect(bench);
            MenuKeyNavigation::Button target;
            for (const auto& b : bench.keys.buttons())
                if (b.path == path) target = b;
            bench.tap(target.x, target.y);
            bench.frames(20);
            const auto finger = effect(bench);
            for (const bool pad : {false, true}) {
                prepare(bench, page);
                const auto go = pad ? byPad(bench) : byKeys(bench);
                go(1); // shows the focus
                walk(bench, page, go, path, &learned);
                if (!pad) bench.picture(page + "-" + parentName(path) + button);
                const auto start = effect(bench);
                if (pad) bench.pad(buttonA);
                else bench.press(enter);
                bench.frames(20);
                const auto key = effect(bench);
                if (button == "btnMore") require(bench.browsers == 1, "More Games! asks once for the browser");
                if (start == idle) require(key == finger, page + " " + path + ": " + (pad ? "gamepad A" : "Enter") +
                                                              " did " + key + ", a finger " + finger);
                else require(key != start, page + " " + path + ": a press does something");
            }
            if (table) std::cout << page << "\t" << path << "\t" << (finger == idle ? "(same)" : finger) << "\n";
        }
        std::cout << page << ": " << all.size() << " buttons\n";
    }
}
std::string focusName(const Bench& bench) { return shortName(bench.keys.focus()); }

void toButton(Bench& bench, const std::string& name)
{
    if (bench.keys.focus().empty()) bench.press(arrowDown);
    std::string path;
    for (const auto& button : bench.keys.buttons())
        if (button.name() == name || button.path == name) path = button.path;
    require(!path.empty(), bench.top() + " shows " + name);
    walk(bench, bench.top(), byKeys(bench), path);
}

// The shoulder buttons and Page Up / Down.
void pageKeys(Bench& bench)
{
    const auto turn = [&](bool pad, bool next) {
        if (pad) bench.pad(next ? shoulderRight : shoulderLeft, 40);
        else bench.press(next ? pageDown : pageUp, 40);
    };
    for (const bool pad : {false, true}) {
        for (const auto& group : std::vector<std::vector<std::string>>{
                 {"ServiceMissions", "ServiceWeaponShop", "ServiceCarRental", "ServiceCorruption"},
                 {"OptionVolumes", "OptionControls", "OptionLanguage", "OptionGameSettings"},
                 {"InfoAchievements", "InfoStatistics", "InfoHelp", "InfoAbout"}}) {
            prepare(bench, group[0]);
            for (size_t i = 1; i <= 4; ++i) {
                turn(pad, true);
                require(bench.top() == group[i % 4], "the next page after " + group[i - 1] + " is " + group[i % 4] + ", not " + bench.top());
            }
            for (size_t i = 4; i-- > 0;) {
                turn(pad, false);
                require(bench.top() == group[i], "the previous page is " + group[i] + ", not " + bench.top());
            }
            require(bench.browsers == 0, "no page key opens the browser");
        }
        prepare(bench, "Map");
        turn(pad, false);
        require(bench.top() == "Map", "the map has no previous page: that button is the quit question");
        turn(pad, true);
        require(bench.top() == "ServiceMissions", "the page after the map is the services");
    }
}

// The two volume sliders in steps of a tenth, to both ends and back.
void sliders(Bench& bench)
{
    auto& host = bench.menu.menuHost();
    for (const std::string bar : {"barSFX", "barMusic"}) {
        prepare(bench, "OptionVolumes");
        std::string path;
        for (const auto& button : bench.keys.buttons())
            if (button.name() == "btnVolume" && button.path.find(bar) != std::string::npos) path = button.path;
        require(!path.empty(), "OptionVolumes has the slider " + bar);
        toButton(bench, path);
        const auto value = [&] { return std::lround((bar == "barSFX" ? host.sfxVolume() : host.musicVolume()) * 100); };
        const auto other = [&] { return std::lround((bar == "barSFX" ? host.musicVolume() : host.sfxVolume()) * 100); };
        for (const long to : {90l, 100l, 100l}) {
            bench.press(arrowRight);
            require(value() == to, bar + " goes up to " + std::to_string(to) + ", not " + std::to_string(value()));
        }
        for (long to = 90; to >= 0; to -= 10) {
            bench.press(arrowLeft);
            require(value() == to, bar + " goes down to " + std::to_string(to) + ", not " + std::to_string(value()));
        }
        bench.press(arrowLeft);
        require(value() == 0, bar + " stops at 0");
        for (long to = 10; to <= 80; to += 10) {
            bench.pad(dpadRight);
            require(value() == to, bar + " goes up again to " + std::to_string(to) + ", not " + std::to_string(value()));
        }
        require(other() == 80 && bench.keys.focus() == path, "the other slider and the focus stay");
        bench.press(enter);
        require(value() == 0, "Enter on " + bar + " mutes it, as its speaker does");
    }
}

// The map under the keys and the right stick, and the lists.
void mapAndLists(Bench& bench)
{
    prepare(bench, "Map");
    auto& view = bench.world.view.view;
    const auto hold = [&](uint32_t key, int frames) {
        bench.keys.key(key, true);
        bench.frames(frames);
        bench.keys.key(key, false);
        bench.frames(3);
        require(bench.screen.getTouchIDList().count == 0, "no finger stays on the map");
    };
    for (int i = 0; i < 3; ++i) hold(0xbb, 20); // the whole map leaves no room to pan
    auto start = view;
    hold('D', 15);
    require(view.left > start.left + 10 && view.top == start.top, "D moves the view of the map to the right");
    start = view;
    hold('A', 15);
    require(view.left < start.left - 10, "A moves it to the left");
    start = view;
    hold('S', 15);
    require(view.top > start.top + 10 && view.left == start.left, "S moves it down");
    start = view;
    hold('W', 15);
    require(view.top < start.top - 10, "W moves it up");
    start = view;
    MenuKeyNavigation::Gamepad pad;
    pad.rightX = 1;
    bench.keys.gamepad(pad);
    bench.frames(15);
    bench.keys.gamepad({});
    bench.frames(3);
    require(view.left > start.left + 10, "the right stick moves it");
    const float zoom = view.zoom; // the map is drawn at 1 / zoom
    hold(0xbd, 10);
    const float away = view.zoom;
    require(away > zoom, "- takes the map away");
    hold(0xbb, 10);
    require(view.zoom < away, "+ brings the map closer");
    const float before = view.zoom;
    pad = {};
    pad.leftTrigger = 1;
    bench.keys.gamepad(pad);
    bench.frames(10);
    bench.keys.gamepad({});
    bench.frames(3);
    require(view.zoom > before, "the left trigger takes the map away");
    require(bench.top() == "Map" && bench.world.quits == 0 && bench.keys.focus().empty(), "the map's keys press nothing");

    for (const std::string page : {"InfoStatistics", "InfoAchievements", "InfoAbout"}) {
        prepare(bench, page);
        bench.frames(30);
        require(!bench.keys.buttons(true).empty(), page + " has a list");
        const auto area = bench.keys.buttons(true).front().area;
        // The lists move by themselves too: how many frames a finger was on them, and that the menu stayed.
        const int landings = bench.landings;
        const Image still = bench.menu.drawTexts();
        hold('S', 25);
        const Image moved = bench.menu.drawTexts();
        int changed = 0;
        for (int y = std::max(0, int(area[1])); y < std::min(int(still.height), int(area[3])); ++y)
            for (int x = std::max(0, int(area[0])); x < std::min(int(still.width), int(area[2])); ++x)
                changed += still.bgra[size_t(y) * still.width + size_t(x)] != moved.bgra[size_t(y) * still.width + size_t(x)];
        require(bench.landings > landings && changed > 100 && bench.top() == page, page + ": S drags the list");
    }
}

// A direction repeats while it is held, a held key says nothing to a menu that opens under it, and nothing stays held.
void heldKeys(Bench& bench)
{
    prepare(bench, "OptionVolumes");
    bench.press(arrowDown);
    toButton(bench, "btnMenu0");
    std::vector<int> moves;
    std::string last = bench.keys.focus();
    bench.keys.key(arrowDown, true);
    for (int i = 0; i < 26; ++i) {
        bench.keys.key(arrowDown, true); // Windows' own repeat
        bench.frame();
        if (bench.keys.focus() != last) moves.push_back(i);
        last = bench.keys.focus();
    }
    require(moves.size() >= 3 && moves[0] == 0 && moves[1] >= 12 && moves[1] <= 17 && moves[2] - moves[1] >= 3 &&
                moves[2] - moves[1] <= 5,
            "a held arrow moves at once, after 0.5 s and then every 0.13 s");
    bench.keys.releaseAll(); // the window lost the focus
    toButton(bench, "btnMenu0");
    bench.keys.key(arrowDown, true);
    bench.frames(3);
    bench.keys.releaseAll();
    last = bench.keys.focus();
    bench.frames(30);
    require(bench.keys.focus() == last, "nothing repeats after the window lost the focus");

    // Held while the focus shows and a question comes up: it does not repeat into it, over to Yes.
    prepare(bench, "Map");
    toButton(bench, "btnMenu3");
    bench.keys.key(arrowLeft, true);
    bench.frame();
    retailMenuDialogSetMessage(bench.fx, bench.fx.getState("Confirm"), 0x305f);
    bench.menu.menuManager().push("Confirm", false);
    bench.frames(70);
    require(bench.top() == "Confirm" && focusName(bench) == "btnNo", "an arrow held into a question stays on No, not " + focusName(bench));
    bench.keys.key(arrowLeft, false);
    bench.press(arrowLeft);
    require(focusName(bench) == "btnYes", "pressed again, it goes to Yes");
    bench.press(arrowRight);
    require(focusName(bench) == "btnNo", "and the other arrow back to No");

    // Held since before the menu.
    bench.menu.menuManager().popAll(true);
    bench.frames(20);
    // W and the throttle's trigger too: the map must not run away from a driver who pauses.
    for (const uint32_t key : {enter, arrowDown, pageDown, uint32_t('W')}) bench.keys.key(key, true);
    MenuKeyNavigation::Gamepad pad;
    pad.buttons = buttonA;
    pad.rightTrigger = 1;
    bench.keys.gamepad(pad);
    const int landings = bench.landings;
    bench.menu.menuManager().push("Map", false);
    bench.frames(60);
    require(bench.landings == landings && bench.top() == "Map" && bench.keys.focus().empty(),
            "keys held since before a menu do nothing in it");
    for (const uint32_t key : {enter, arrowDown, pageDown, uint32_t('W')}) bench.keys.key(key, false);
    bench.keys.gamepad({});
    bench.frames(2);
    bench.keys.key('S', true);
    bench.frames(3);
    require(bench.landings > landings, "pressed again, they move the map");
    bench.keys.key('S', false);
    bench.frames(3);
    bench.press(arrowDown);
    require(!bench.keys.focus().empty(), "the next press counts");

    // A held stick, and the gamepad pulled out: Win32TouchInput gives an empty state then.
    pad = {};
    pad.leftY = -1;
    bench.keys.gamepad(pad);
    bench.frames(3);
    bench.keys.gamepad({});
    last = bench.keys.focus();
    bench.frames(40);
    require(bench.keys.focus() == last, "a gamepad that is gone holds no direction");
    prepare(bench, "OptionControls");
    byStick(bench)(1);
    require(walk(bench, "OptionControls", byStick(bench)).size() == 9, "the stick reaches every button");
}

// The arrows of the help's pages: keys that come during the press's animation wait for its end.
void values(Bench& bench)
{
    const auto page = [&] {
        for (int32_t i = 0; i < bench.fx.widgetCount(); ++i)
            if (const auto* widget = bench.fx.widget(i);
                widget && widget->isVisible() && std::string(widget->kind.className) == "Widgets::Arrows")
                return widget->arrowsCurrentPage();
        return -1;
    };
    prepare(bench, "InfoHelp");
    toButton(bench, "btnArrowRight");
    require(page() == 0, "the help starts on its first page");
    bench.press(enter, 1);
    bench.press(enter, 1);
    bench.frames(40);
    require(page() == 2, "two quick presses turn two pages, not " + std::to_string(page()));
    bench.press(enter, 2);
    bench.press(arrowUp, 40);
    require(page() == 3, "an arrow key right after a press does not take the press away");
    // The next button's press right after it does not take its click away.
    prepare(bench, "OptionControls");
    auto& host = bench.menu.menuHost();
    toButton(bench, "widgetControls.steering.btnRight");
    const int32_t steering = host.steeringMode();
    bench.milliseconds = 8; // a fast display, where the animation of the first press takes several frames
    bench.press(enter, 1);
    for (const bool down : {true, false})
        for (const uint32_t key : {arrowDown, enter}) bench.keys.key(key, down);
    bench.frames(160);
    bench.milliseconds = frameMs;
    require(shortName(parentPath(bench.keys.focus())) == "throttle", "the second press is on the row below");
    require(host.steeringMode() != steering, "the first press has turned the steering");
    toButton(bench, "widgetControls.steering.btnRight");
    bench.press(arrowLeft, 40);
    require(host.steeringMode() == steering, "Left turns it back");
    prepare(bench, "InfoHelp");
    toButton(bench, "btnArrowRight");
    bench.milliseconds = 8;
    bench.press(enter, 1);
    bench.press(arrowLeft, 160);
    bench.milliseconds = frameMs;
    require(page() == 0, "a page on and at once a page back is the first page, not " + std::to_string(page()));
    toButton(bench, "btnArrowRight");
    bench.press(enter, 40);
    const int32_t here = page();
    bench.press(arrowLeft, 40);
    require(page() == here - 1 && focusName(bench) == "btnArrowLeft", "Left turns back from the right arrow");
    bench.pad(dpadRight, 40);
    require(page() == here && focusName(bench) == "btnArrowRight", "and right turns on from the left one");
}

// Questions over menus, presses in a row, and buttons that go away under the focus.
void dialogs(Bench& bench)
{
    const auto quitQuestion = [&] {
        prepare(bench, "Map");
        toButton(bench, "btnMenu3");
        bench.press(enter, 40);
        require(bench.top() == "Confirm", "the quit question is up");
    };
    quitQuestion();
    require(bench.keys.takesBack(), "Back is the question's");
    bench.press(arrowDown);
    require(focusName(bench) == "btnNo" && bench.keys.frame(), "the question starts on No, with the frame");
    bench.keys.back();
    bench.frames(40);
    require(bench.top() == "Map" && bench.world.quits == 0 && !bench.keys.takesBack(), "Back answers No, and the map has the original's Back");
    require(focusName(bench) == "btnMenu3", "the focus is back on the button that asked, not on " + focusName(bench));
    // Back twice in a row: the second one is not for the map.
    quitQuestion();
    const int asked = bench.landings;
    bench.keys.back();
    bench.frame();
    bench.keys.back();
    bench.frames(60);
    require(bench.top() == "Map" && bench.landings == asked + 1, "a second Back in the question's last frames does not leave the map");
    // Back while the question still slides in waits for its button.
    toButton(bench, "btnMenu3");
    bench.press(enter, 0);
    for (int i = 0; i < 60 && bench.top() != "Confirm"; ++i) bench.frame();
    bench.keys.back();
    bench.frames(70);
    require(bench.top() == "Map", "a Back that came early is answered when No is there");
    // Presses in a row never answer Yes.
    toButton(bench, "btnMenu3");
    for (int i = 0; i < 30; ++i) {
        bench.keys.key(enter, true);
        bench.frame();
        bench.keys.key(enter, false);
        bench.frame();
        require(bench.world.quits == 0, "Enter again and again does not quit");
    }
    bench.frames(60);
    prepare(bench, "InGameCarRental");
    require(bench.keys.takesBack(), "the car rental, which the original's Back does not know, takes it");
    bench.keys.back();
    bench.frames(40);
    require(bench.top() != "InGameCarRental", "Back leaves the car rental");

    // The focused button is hidden, then disabled: the focus goes to a neighbour, and a press waits for the next one.
    for (const bool hides : {true, false}) {
        prepare(bench, "ServiceCarRental");
        toButton(bench, "btnItem3");
        const auto gone = bench.keys.focus();
        for (const auto& button : bench.keys.buttons())
            if (button.path == gone) {
                if (hides) bench.fx.host.setVisible(button.character, false);
                else bench.fx.renderFX.setEnabled(button.character, false);
            }
        const int landed = bench.landings;
        bench.keys.key(enter, true);
        bench.frame();
        bench.keys.key(enter, false);
        bench.frames(20);
        require(bench.landings == landed && bench.top() == "ServiceCarRental" && !bench.keys.focus().empty() && bench.keys.focus() != gone,
                "a button that is gone leaves the focus to another one and no press to anyone");
        require(focusName(bench) == "btnItem2" || focusName(bench) == "btnItem1" || focusName(bench) == "btnArrowRight",
                "the nearest one, not " + focusName(bench));
        for (const auto character : bench.fx.fx.findCharacters(bench.fx.fx.rootMovie(), "btnItem3", 0)) {
            if (hides) bench.fx.host.setVisible(character, true);
            else bench.fx.renderFX.setEnabled(character, true);
        }
    }
    // The whole menu goes while a finger is down.
    prepare(bench, "OptionVolumes");
    toButton(bench, "btnMenu1");
    bench.keys.key(enter, true);
    bench.frame();
    require(bench.screen.getTouchIDList().count == 1, "the press is a finger");
    bench.menu.menuManager().popAll(true);
    bench.keys.key(enter, false);
    bench.frames(3);
    require(bench.screen.getTouchIDList().count == 0 && bench.keys.focus().empty(), "the finger lifts with the menu");
    // RenderFX keeps that click, as it does a real finger's, for the next time the button is shown.
    bench.menu.menuManager().push("OptionVolumes", false);
    bench.frames(60);
}

// The mouse takes the menu over and gives it back, and a caption keeps its game.
void devices(Bench& bench)
{
    prepare(bench, "OptionVolumes");
    require(bench.keys.focus().empty() && !bench.keys.frame(), "no focus before a key");
    const Image untouched = bench.menu.drawTexts();
    toButton(bench, "btnMenu2");
    bench.keys.key(enter, true);
    bench.frame();
    bench.settings.pointer = true;
    bench.frame();
    require(bench.keys.focus().empty() && bench.screen.getTouchIDList().count == 0, "a mouse button takes the focus and the finger away");
    bench.keys.key(enter, false);
    bench.settings.pointer = false;
    bench.frames(40);
    prepare(bench, "OptionVolumes");
    toButton(bench, "btnMenu2");
    bench.settings.pointer = true;
    bench.frames(12);
    bench.settings.pointer = false;
    require(bench.menu.drawTexts().bgra == untouched.bgra, "the picture after the keys is the mouse player's again");

    prepare(bench, "Tutorial");
    bench.settings.active = false;
    bench.settings.scrollOnly = true;
    const int landings = bench.landings;
    for (const uint32_t key : {enter, arrowDown, arrowLeft, uint32_t('W'), uint32_t('S')}) bench.press(key);
    require(bench.landings == landings && bench.top() == "Tutorial" && bench.keys.focus().empty(),
            "a caption over the game takes none of the game's keys");
    bench.settings = {};
    prepare(bench, "Map");
    bench.settings.wait = true;
    bench.press(arrowDown);
    bench.press(enter);
    require(bench.landings == landings, "nothing is pressed while the Android key's finger is down");
    bench.settings = {};
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    try {
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (assets.empty()) throw std::runtime_error("usage: menu_navigation_test --assets <folder>");
        const auto saves =
            std::filesystem::temp_directory_path() / ("opengangstar_menu_navigation_" + std::to_string(_getpid()));
        std::filesystem::remove_all(saves);
        std::filesystem::create_directories(saves);
        {
            Bench bench(assets, saves);
            pageKeys(bench);
            sliders(bench);
            mapAndLists(bench);
            heldKeys(bench);
            values(bench);
            dialogs(bench);
            devices(bench);
            everyButton(bench);
        }
        std::filesystem::remove_all(saves);
        std::cout << "Menu navigation checks passed (" << checks << ").\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
