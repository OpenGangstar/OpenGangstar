// OG-227 (K40): RetailWorldSideMissionHost, the production RetailSideMissionHost (world_host_side_mission_ui.h):
// the K39 world part plus the 31 ScriptManager / HUD / menu / StateMachine / AchievementManager / lrand48
// callees and the GSSideMissionMenu state. world_host_side_mission_ui_original.inc is the original ARM code run
// under unicorn (port/build/reviews/OG-227/og227_oracle.py): MenuManager::hideTexts / showTexts, ScriptManager
// pause / resume / freezeRunningScripts / unlockFrozenScripts / getMission, CHudManager::toggleRadioCB, the four
// AchievementManager records, StateMachine::pushState<GSSideMissionMenu> and GSSideMissionMenu's isKindOf /
// ctor / update / dtor. The owners are the native ones: the application RetailMenuManager (over a recording
// K42 RetailMenuHost), TouchScreenBase, StateMachine and SideMissionManager, a K11 RetailWorldHud over a
// RetailHud of huds.bsprite, the retail StringManager and K13 AchievementManager state, the ported
// RetailScriptManager and a RetailLevelObject of a native LevelObject world. Every explicit-throw boundary
// is checked.
#include "world_host_side_mission_ui.h"

#include "IFileStream.h"
#include "TouchScreenBase.h"
#include "metatype_loader.h"
#include "filesystem.h"
#include "menu_runtime_fx.h"
#include "retail_achievements.h"
#include "retail_actor_graph.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_game_object_manager.h"
#include "retail_hud.h"
#include "retail_level_object.h"
#include "retail_level_object_kinds.h"
#include "retail_mission.h"
#include "retail_mission_lifecycle.h"
#include "retail_random48.h"
#include "retail_sprite.h"
#include "retail_state_machine.h"
#include "retail_text.h"
#include "world_host_ai.h"
#include "world_host_hud.h"
#include "world_host_mission_flow.h"
#include "world_host_mission.h"
#include "world_host_spawn.h"
#include "world_session_strict_hosts.h"
#include "session_test_support.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <process.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section, *line;
};
const OracleLine oracle[] = {
#include "world_host_side_mission_ui_original.inc"
};

using Log = std::vector<std::string>;

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}
bool mentions(const std::string &text, const char *needle) { return text.find(needle) != std::string::npos; }
std::string hex(std::int32_t value) {
    char text[32];
    std::snprintf(text, sizeof text, "%#x", static_cast<unsigned>(value));
    return text;
}
// The oracle rows of `name`, split at each "case ..." row (the rows before the first case form block 0).
std::vector<Log> cases(const char *name) {
    std::vector<Log> out;
    for (const auto &l : oracle) {
        if (std::strcmp(l.section, name) != 0)
            continue;
        if (std::strncmp(l.line, "case ", 5) == 0 || out.empty())
            out.emplace_back();
        out.back().emplace_back(l.line);
    }
    return out;
}
Log section(const char *name) {
    Log out;
    for (const auto &l : oracle)
        if (std::strcmp(l.section, name) == 0)
            out.emplace_back(l.line);
    return out;
}
void compare(const std::string &what, const Log &actual, const Log &expected) {
    for (std::size_t i = 0; i < actual.size() || i < expected.size(); ++i) {
        const std::string a = i < actual.size() ? actual[i] : "<none>";
        const std::string e = i < expected.size() ? expected[i] : "<none>";
        if (a != e)
            throw std::runtime_error(what + " row " + std::to_string(i) + ": native '" + a + "', original '" + e + "'");
    }
}

// ---------------------------------------------------------------- application owners
// K42: the MenuFX (MenuManager +0xbc) of MenuManager::setText / push / getDepth and RenderFX::SetVisible("Texts").
struct MenuHost final : RetailMenuHost {
    Log &log;
    std::int32_t depthValue = 0;
    bool textsPresent = true;
    std::array<char, retailMenuTextSlots + 1> fields{}; // [retailMenuTextSlots] is "Texts"
    std::map<RetailFxRef, bool> visible;
    explicit MenuHost(Log &l) : log(l) {}
    [[noreturn]] static void unused(const char *what) { throw std::logic_error(std::string("RetailMenuHost::") + what); }
    RetailFxRef texts() { return reinterpret_cast<RetailFxRef>(&fields[retailMenuTextSlots]); }
    std::int32_t depth() override { return depthValue; }
    double timeStamp() override { unused("timeStamp"); }
    std::vector<std::int32_t> touches() override { unused("touches"); }
    RetailMenuTouch touch(std::int32_t) override { unused("touch"); }
    bool touchInZone(const RetailMenuZone &) override { unused("touchInZone"); }
    void clearTouches() override { unused("clearTouches"); }
    void updateCursor(const RetailFxCursor &, std::int32_t) override { unused("updateCursor"); }
    void updateMenuFX(std::int32_t) override { unused("updateMenuFX"); }
    std::int32_t widgetCount() override { unused("widgetCount"); }
    bool widgetPresent(std::int32_t) override { unused("widgetPresent"); }
    bool widgetVisible(std::int32_t) override { unused("widgetVisible"); }
    bool widgetCharacterVisible(std::int32_t) override { unused("widgetCharacterVisible"); }
    std::int32_t widgetCharacterPlayState(std::int32_t) override { unused("widgetCharacterPlayState"); }
    void hideWidgetCharacter(std::int32_t) override { unused("hideWidgetCharacter"); }
    bool tutorialCursorPressed(std::int32_t) override { unused("tutorialCursorPressed"); }
    std::int32_t optionSettingsDepth() override { unused("optionSettingsDepth"); }
    void refreshOptionSettings() override { unused("refreshOptionSettings"); }
    void playSound(std::int32_t id) override { log.push_back("MenuFX playSound " + std::to_string(id)); }
    void pushState(const char *name) override { log.push_back(std::string("MenuFX pushState ") + name); }
    void switchState(const char *) override { unused("switchState"); }
    void popState() override { unused("popState"); }
    std::string currentStateName() override { unused("currentStateName"); }
    void refreshCurrentState() override { log.push_back("MenuFX refreshCurrentState"); }
    RetailFxRef findText(const char *path) override {
        if (std::strcmp(path, "Texts") == 0) {
            log.push_back("RenderFX::Find fx Texts");
            return textsPresent ? texts() : nullptr;
        }
        for (std::size_t i = 0; i < retailMenuTextSlots; ++i)
            if (std::strcmp(path, retailMenuTextFields[i]) == 0)
                return reinterpret_cast<RetailFxRef>(&fields[i]);
        unused("findText of an unknown path");
    }
    bool textVisible(RetailFxRef field) override { return visible[field]; }
    void setTextVisible(RetailFxRef field, bool value) override {
        if (field == texts())
            log.push_back("Texts vt+0x144 " + std::to_string(value ? 1 : 0));
        visible[field] = value;
    }
    void setMenuText(RetailFxRef, const char *text, bool) override {
        log.push_back(std::string("MenuFX setMenuText ") + (text ? text : "NULL"));
    }
    std::optional<std::int32_t> textHeight(RetailFxRef) override { unused("textHeight"); }
    std::optional<std::int32_t> textY(RetailFxRef) override { unused("textY"); }
    void setTextY(RetailFxRef, double) override { unused("setTextY"); }
    std::int32_t screenHeight() override { unused("screenHeight"); }
    const char *string(std::int32_t) override { unused("string"); }
    // MenuManager +0xbc as the MenuFX stack (OG-305: MenuManager::showTexts / hideTexts run there); unbound
    // (nullptr) keeps RetailMenuHost's explicit throw.
    RetailMenuFX *fxStack = nullptr;
    RetailMenuFX &menuFXStack() override { return fxStack ? *fxStack : RetailMenuHost::menuFXStack(); }
};
// The MenuFX stack's RenderFX endpoints: no K40 path reaches these.
struct RenderHost final : RetailRenderFXHost {
    [[noreturn]] static void unused(const char *what) { throw std::logic_error(std::string("RetailRenderFXHost::") + what); }
    void addRef(RetailFxRef) override { unused("addRef"); }
    void dropRef(RetailFxRef) override { unused("dropRef"); }
    std::int32_t orientation() override { unused("orientation"); }
    RetailFxGeometry geometry() override { unused("geometry"); }
    RetailFxRef rootMovie() override { unused("rootMovie"); }
    void notifyMouseState(std::int32_t, std::int32_t, std::int32_t) override { unused("notifyMouseState"); }
    RetailFxRef topmostEntity(RetailFxRef, float, float) override { unused("topmostEntity"); }
    RetailFxMatrix worldMatrix(RetailFxRef) override { unused("worldMatrix"); }
    bool isSprite(RetailFxRef) override { unused("isSprite"); }
    bool gotoLabeledFrame(RetailFxRef, const char *) override { unused("gotoLabeledFrame"); }
    void gotoFrame(RetailFxRef, std::int32_t) override { unused("gotoFrame"); }
    void setPlayState(RetailFxRef, std::int32_t) override { unused("setPlayState"); }
    std::int32_t playState(RetailFxRef) override { unused("playState"); }
    bool spriteEnabled(RetailFxRef) override { unused("spriteEnabled"); }
    void setSpriteEnabled(RetailFxRef, bool) override { unused("setSpriteEnabled"); }
    bool characterMouseFlag(RetailFxRef) override { unused("characterMouseFlag"); }
    std::string name(RetailFxRef) override { unused("name"); }
    void setCursorMatrix(RetailFxRef, const RetailFxMatrix &) override { unused("setCursorMatrix"); }
    std::vector<RetailFxRef> findCharacters(RetailFxRef, const char *, std::int32_t) override { unused("findCharacters"); }
    void invokeASCallback(RetailFxRef, const char *) override { unused("invokeASCallback"); }
    void advance(float, bool) override { unused("advance"); }
    void onEvent(RetailFxEvent &) override { unused("onEvent"); }
    bool canHandleEvent(RetailFxEvent &) override { unused("canHandleEvent"); }
};
// The MenuFX stack's RenderFX::Find / character vt+0x144: the same recorded "Texts" character as MenuHost.
struct MenuFXHost final : RetailMenuFXHost {
    MenuHost &menu;
    explicit MenuFXHost(MenuHost &m) : menu(m) {}
    [[noreturn]] static void unused(const char *what) { throw std::logic_error(std::string("RetailMenuFXHost::") + what); }
    RetailFxRef find(const char *path) override { return menu.findText(path); }
    RetailFxRef parent(RetailFxRef) override { unused("parent"); }
    bool visible(RetailFxRef) override { unused("visible"); }
    void setVisible(RetailFxRef character, bool value) override { menu.setTextVisible(character, value); }
    bool isEditText(RetailFxRef) override { unused("isEditText"); }
    std::optional<std::vector<std::uint8_t>> resource(const char *) override { unused("resource"); }
    bool gameLoaded() override { unused("gameLoaded"); }
    const char *languageName() override { unused("languageName"); }
};
// Application +0x2c.
struct Touch final : TouchScreenBase {
    short getLeftBound() const override { return 0; }
    short getRightBound() const override { return 479; }
    short getTopBound() const override { return 0; }
    short getBottomBound() const override { return 319; }
};
struct HudPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override { throw std::logic_error("walking HUD reads no vehicle"); }
};
struct HudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { throw std::logic_error("no HUD transition"); }
    void enableAccelerometer() override { throw std::logic_error("no driving HUD"); }
    void disableAccelerometer() override { throw std::logic_error("no driving HUD"); }
};
// K12: RetailWorldMissionSound::play is the +0x8c-bracketed playEx(sound, NULL, loop, 1.0f, 0, true, 1.0f, NULL).
struct Sound final : RetailWorldMissionSound {
    Log &log;
    explicit Sound(Log &l) : log(l) {}
    void stop(std::int32_t) override { throw std::logic_error("SoundManager::stop is not a K40 callee"); }
    void playPriorityAudio(std::int32_t) override { throw std::logic_error("playPriorityAudio is not a K40 callee"); }
    void play(std::int32_t sound, bool loop) override {
        log.push_back("playSound " + std::to_string(sound) + " loop " + std::to_string(loop ? 1 : 0));
    }
    void unloadAllSounds() override { throw std::logic_error("unloadAllSounds is not a K40 callee"); }
};
// ScriptManager::update's host: only pause's widget 10 Hide(true) is a K40 path.
struct ScriptManagerHost final : RetailScriptManagerHost {
    Log &log;
    explicit ScriptManagerHost(Log &l) : log(l) {}
    [[noreturn]] static void unused(const char *what) { throw std::logic_error(std::string("ScriptManager::update ") + what); }
    std::int32_t vehicleNameAnimation() override { unused("vehicleNameAnimation"); }
    bool vehicleNameAnimationOver() override { unused("vehicleNameAnimationOver"); }
    void updateVehicleNameAnimation(std::int32_t) override { unused("updateVehicleNameAnimation"); }
    void setVehicleNameAnimation(std::int32_t) override { unused("setVehicleNameAnimation"); }
    void setText(std::int32_t, std::int32_t) override { unused("setText"); }
    std::int32_t textId(std::int32_t) override { unused("textId"); }
    std::optional<std::int32_t> playerVehicleNameText() override { unused("playerVehicleNameText"); }
    std::int32_t cinematicState() override { unused("cinematicState"); }
    void setInCutscene() override { unused("setInCutscene"); }
    void updateSkipButton() override { unused("updateSkipButton"); }
    bool skipButtonTouched() override { unused("skipButtonTouched"); }
    void checkScreenPress() override { unused("checkScreenPress"); }
    void setBarsAnimation(std::int32_t) override { unused("setBarsAnimation"); }
    std::int32_t barsAnimation() override { unused("barsAnimation"); }
    bool barsAnimationOver() override { unused("barsAnimationOver"); }
    void updateBars(std::int32_t) override { unused("updateBars"); }
    void setManagerState(std::int32_t) override { unused("setManagerState"); }
    std::uint32_t playerFlags() override { unused("playerFlags"); }
    bool playerUnknown424() override { unused("playerUnknown424"); }
    std::int32_t missionState() override { unused("missionState"); }
    void enterFailure() override { unused("enterFailure"); }
    void missionUpdate(std::int32_t) override { unused("missionUpdate"); }
    bool hasNewCompletedAchievements() override { unused("hasNewCompletedAchievements"); }
    void showNextAchievement() override { unused("showNextAchievement"); }
    void hideAchievement() override { log.push_back("widget[10] vt+0x8 1"); }
    bool tutorialsEnabled() override { unused("tutorialsEnabled"); }
    std::int32_t menuDepth() override { unused("menuDepth"); }
    bool hudMessageDisplayed() override { unused("hudMessageDisplayed"); }
    bool playerFlag383() override { unused("playerFlag383"); }
    bool hudWeaponVisible() override { unused("hudWeaponVisible"); }
    void showWeaponTutorial() override { unused("showWeaponTutorial"); }
    std::int32_t introAnimation() override { unused("introAnimation"); }
    bool introAnimationOver() override { unused("introAnimationOver"); }
    void updateIntroAnimation(std::int32_t) override { unused("updateIntroAnimation"); }
    bool updateRevive(std::int32_t) override { unused("updateRevive"); }
};
// The session rows: the ScriptManager (its loaded Script table is the session host's), the Player's +0x1ac
// read, the Mission, the ported ScriptManager::update owner and the K13 state.
struct Session final : RetailWorldSideMissionSession {
    Log &log;
    bool playerPresent = true;
    std::int32_t context = 1; // PlayerTest +0x1ac
    RetailMission *missionObject = nullptr;
    RetailScriptManager manager;
    ScriptManagerHost managerHost;
    RetailAchievementState &state;
    Session(Log &l, RetailAchievementState &s) : log(l), managerHost(l), state(s) {}
    void freezeRunningScripts() override {
        if (!playerPresent)
            throw std::logic_error("GetPlayer NULL");
        log.push_back("freezeRunningScripts AnyContext player " + std::to_string(context));
    }
    void unlockFrozenScripts() override {
        if (!playerPresent)
            throw std::logic_error("GetPlayer NULL");
        log.push_back("unlockFrozenScripts player " + std::to_string(context));
    }
    RetailMission *mission() override { return missionObject; }
    void pause() override { manager.pause(managerHost); }
    void resume() override { manager.resume(); }
    RetailAchievementState &achievements() override { return state; }
};

// ---------------------------------------------------------------- the K39 owners (no K39 row is a K40 path)
struct Seats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { throw std::logic_error("K20 seat (not a K40 path)"); }
};
struct NpcVehicles final : RetailWorldAiSeats {
    std::shared_ptr<RetailNpcVehicle> npcVehicle(RetailVehicle &) override { throw std::logic_error("K20 (not K40)"); }
};
struct Physics final : RetailSpawnPhysicCallees {
    void init(RetailLevelObject &, std::uint16_t, std::uint16_t, const RetailSpawnVector &) override {
        throw std::logic_error("K09 (not K40)");
    }
    float height(RetailLevelObject &, const RetailSpawnVector &) override { throw std::logic_error("K09 (not K40)"); }
};
struct Bindings final : RetailSpawnAiBindings {
    RetailAiManager &manager() override { throw std::logic_error("K21 (not K40)"); }
    RetailAiNpc &npc(RetailLevelObject &) override { throw std::logic_error("K21 (not K40)"); }
    RetailAiVehicle &vehicle(RetailLevelObject &) override { throw std::logic_error("K21 (not K40)"); }
};

// ---------------------------------------------------------------- a native LevelObject world
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("No Player target in the K40 fixtures."); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in the K40 fixtures");
    }
};
struct Timer final : RetailScenePoolTimer {
    std::uint32_t getRealTime() override { return 0; }
};

// OG-341: removed on every exit path the process can act on (tests/session_test_support.h).
std::filesystem::path freshSaves() { return session_test::freshTestDirectory("og227_world_host_side_mission_ui"); }
RetailSprite readSprite(ResourceFileSystem &files, const char *name) {
    const std::unique_ptr<IFileStream> file(files.openResource(name));
    require(file != nullptr, name);
    return readRetailSprite(*file);
}

// The application ScriptManager instance the session binds: pause / resume over the ported RetailScriptManager;
// the GSFailure / GSBustedMenu rows are not side-mission paths.
struct InstanceProbe final : RetailWorldScriptManagerInstance {
    Log &calls;
    RetailScriptManager &manager;
    RetailScriptManagerHost &host;
    InstanceProbe(Log &c, RetailScriptManager &m, RetailScriptManagerHost &h) : calls(c), manager(m), host(h) {}
    void pause() override {
        calls.push_back("pause");
        manager.pause(host);
    }
    void resume() override {
        calls.push_back("resume");
        manager.resume();
    }
    [[noreturn]] static void other(const char *what) { throw std::logic_error(std::string("not a K40 row: ") + what); }
    std::int32_t failureCause() override { other("ScriptManager::getFailureCause"); }
    void respawnFromBustedOrDie(bool) override { other("ScriptManager::respawnFromBustedOrDie"); }
    const RetailSprite &cinematicsHudSprite() override { other("ScriptManager::getCinematicsHudSprite"); }
};

// ---------------------------------------------------------------- the rig
struct Rig {
    ResourceFileSystem &files;
    RetailSprite &hudSprite;
    Log log;
    // Application owners.
    RetailAchievementState achievements;
    RetailStringManager strings{files};
    MenuHost menuHost{log};
    RetailMenuManager menu{menuHost};
    RenderHost renderHost;
    RetailRenderFX renderFX{renderHost};
    MenuFXHost menuFXHost{menuHost};
    RetailMenuFX menuFX{renderFX, renderHost, menuFXHost, menu};
    Touch touch;
    RetailHud hud{hudSprite};
    bool inCutscene = false;
    HudPlayer hudPlayer;
    HudControls hudControls;
    RetailWorldHud worldHud{hud, inCutscene, hudPlayer, hudControls};
    Sound sound{log};
    RetailSideMissionManager sideMissions;
    Session session{log, achievements};
    RetailMissionTextState missionText;
    RetailMission mission{missionText};
    // A native LevelObject world.
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    // The K39 owners.
    RetailRandom48 random;
    Seats seats;
    NpcVehicles npcVehicles;
    Physics physics;
    Bindings ai;
    StrictNpcHost npcHost;
    StrictMissionHost missionHost;
    RetailWorldSideMissionWorldOwners worldOwners{[]() -> RetailGameObjectManager * { return nullptr; },
                                                  []() -> RetailGameObjectManagerLists * { return nullptr; },
                                                  [this]() -> RetailLevelObjectTables & { return tables; },
                                                  []() -> RetailPlayerObject * { return nullptr; },
                                                  random,
                                                  []() -> RetailRandomPosition & {
                                                      throw std::logic_error("K39 GetRandomDestination: unused by K40");
                                                  },
                                                  seats,
                                                  npcVehicles,
                                                  physics,
                                                  ai,
                                                  npcHost,
                                                  missionHost};
    // The StateMachine is destroyed before the host (its states' dtor calls the host).
    std::unique_ptr<StateMachine> machine = std::make_unique<StateMachine>();
    RetailApplicationStates states{*machine}; // no RetailGSMenusHost bound: pushState<GSFade> throws
    std::unique_ptr<RetailWorldSideMissionHost> host;

    Rig(ResourceFileSystem &f, RetailSprite &sprite) : files(f), hudSprite(sprite), achievements(readRetailAchievements(f)) {
        host = std::make_unique<RetailWorldSideMissionHost>(
            worldOwners, RetailWorldSideMissionUiOwners{session, worldHud,
                                                        [this]() -> RetailStringManager & { return strings; }, menu,
                                                        touch, sound, states, sideMissions});
        worldHud.show();
        menuHost.fxStack = &menuFX; // MenuManager +0xbc: hide / showTexts (GSSideMissionMenu ctor / dtor too)
    }
    ~Rig() { machine.reset(); }
};

// A StateBase under the pushed state: _pushState pauses it, popState resumes it.
struct Probe final : StateBase {
    Log &log;
    explicit Probe(Log &l) : log(l) {}
    void pause(const StateMachine *) override { log.push_back("probe pause"); }
    void resume(const StateMachine *) override { log.push_back("probe resume"); }
};

// The K40 calls of GSSideMissionMenu in oracle vocabulary, forwarded to the production host. The two MenuFX
// Confirm-state rows (setConfirmMessage / confirmed), which have no native owner, are the oracle's
// stand-in state; the K39 rows GSSideMissionMenu makes (GetPlayer()->getVehicle, Vehicle vt+0x70) are scripted.
struct Logged final : RetailSideMissionHost {
    RetailWorldSideMissionHost &h;
    Log &shared; // the owners' log (the K12 sound row of the production playSound)
    Log log;     // the GSSideMissionMenu calls
    bool confirmValue = false;
    RetailSideMissionObject vehicle = 0;
    Logged(RetailWorldSideMissionHost &host, Log &l) : h(host), shared(l) {}
    [[noreturn]] static void k39(const char *what) { throw std::logic_error(std::string("not a GSSideMissionMenu row: ") + what); }
    void freezeRunningScripts() override { k39("freezeRunningScripts"); }
    void unlockFrozenScripts() override { k39("unlockFrozenScripts"); }
    void displayOnMinimap(RetailSideMissionObject, bool, bool) override { k39("displayOnMinimap"); }
    // OG-529: SideMissionManager::isMissionAvailable 0x347925's Mission::getState read, scripted by radioButtonPress.
    std::optional<int32_t> missionStateValue;
    int32_t missionState() override {
        if (!missionStateValue) k39("missionState");
        return log.push_back("Mission::getState"), *missionStateValue;
    }
    void pauseScripts() override { log.push_back("ScriptManager::pause"), h.pauseScripts(); }
    void resumeScripts() override { log.push_back("ScriptManager::resume"), h.resumeScripts(); }
    void message172(int32_t, int32_t, int32_t) override { k39("message172"); }
    void message176(int32_t, int32_t, int32_t) override { k39("message176"); }
    void message176Text(const std::string &, int32_t) override { k39("message176Text"); }
    std::string getString(int32_t) override { k39("getString"); }
    void setMenuText(int32_t slot, const std::optional<std::string> &text) override {
        log.push_back("MenuManager::setText " + std::to_string(slot) + " " + (text ? "?" : "NULL"));
        h.setMenuText(slot, text);
    }
    bool menuText(int32_t) override { k39("menuText"); }
    void toggleRadio(bool on) override {
        log.push_back("CHudManager::toggleRadioCB " + std::to_string(on ? 1 : 0)), h.toggleRadio(on);
    }
    void playSound(int32_t sound) override {
        h.playSound(sound);
        log.push_back(shared.back()); // the K12 RetailWorldMissionSound::play row of the production forward
    }
    void clearTouchScreen() override { log.push_back("TouchScreenBase::clear +0x2c"), h.clearTouchScreen(); }
    void hideHud() override { log.push_back("CHudManager::hide +0x4c"), h.hideHud(); }
    void showHud() override { log.push_back("CHudManager::show +0x4c"), h.showHud(); }
    int32_t menuDepth() override { return log.push_back("MenuManager::getDepth"), h.menuDepth(); }
    void hideMenuTexts() override { log.push_back("MenuManager::hideTexts"), h.hideMenuTexts(); }
    void showMenuTexts() override { log.push_back("MenuManager::showTexts"), h.showMenuTexts(); }
    void setConfirmMessage(int32_t text) override {
        log.push_back("MenuFX::GetState Confirm");
        log.push_back("Widgets::Dialog::SetMessage " + hex(text));
    }
    void pushConfirm() override { log.push_back("MenuManager::push Confirm 0"), h.pushConfirm(); }
    bool confirmed() override { return log.push_back("MenuFX::GetState Confirm"), confirmValue; }
    void pushFade() override { k39("pushFade"); }
    void pushSideMissionMenu() override { k39("pushSideMissionMenu"); }
    void popState() override { log.push_back("StateMachine::popState sm"), h.popState(); }
    int32_t lrand48() override { return h.lrand48(); }
    RetailSideMissionObject playerVehicle() override { return log.push_back("GetPlayer vt+0x1c"), vehicle; }
    RetailSideMissionVector position(RetailSideMissionObject) override { k39("position"); }
    // SideMissionManager::initMission: a taxi (metatype 153) under the Player.
    int32_t metatype(RetailSideMissionObject) override { return 153; }
    bool immobilized(RetailSideMissionObject) override { k39("immobilized"); }
    void immobilize(RetailSideMissionObject) override { k39("immobilize"); }
    void mobilize(RetailSideMissionObject) override { k39("mobilize"); }
    void stopVehicle(RetailSideMissionObject) override { log.push_back("vehicle vt+0x70"); }
    void addCash(int32_t, int32_t) override { k39("addCash"); }
    void recordMissionCash(int32_t) override { k39("recordMissionCash"); }
    void recordTaxiSideMission() override { k39("recordTaxiSideMission"); }
    void recordDeliverySideMission() override { k39("recordDeliverySideMission"); }
    void recordAmbulanceSideMission() override { k39("recordAmbulanceSideMission"); }
    // The Ambulance / Delivery constructors' getCheckpoints: no checkpoint in list 2.
    std::vector<RetailSideMissionObject> gameObjects(int32_t) override { return {}; }
    int32_t objectType(RetailSideMissionObject) override { k39("objectType"); }
    RetailSideMissionObject createGameObject(int32_t) override { k39("createGameObject"); }
    RetailSideMissionVector randomDestination(uint16_t, uint16_t &, const RetailSideMissionVector &, float,
                                              float) override {
        k39("randomDestination");
    }
    void setPosition(RetailSideMissionObject, const RetailSideMissionVector &) override { k39("setPosition"); }
    void enable(RetailSideMissionObject) override { k39("enable"); }
    void disable(RetailSideMissionObject) override { k39("disable"); }
    int32_t checkpointRadius(RetailSideMissionObject) override { k39("checkpointRadius"); }
    void removeAndDestroy(RetailSideMissionObject) override { k39("removeAndDestroy"); }
    void removeObject(RetailSideMissionObject) override { k39("removeObject"); }
    void addObject(RetailSideMissionObject, int32_t) override { k39("addObject"); }
    RetailSideMissionObject spawnNpc(int32_t, int32_t, const RetailSideMissionVector &, uint16_t, uint16_t) override {
        k39("spawnNpc");
    }
    uint32_t objectFlags(RetailSideMissionObject) override { k39("objectFlags"); }
    void setObjectFlags(RetailSideMissionObject, uint32_t) override { k39("setObjectFlags"); }
    void setAnimation(RetailSideMissionObject, int32_t, float, bool, bool, bool) override { k39("setAnimation"); }
    bool isCurrentAnimation(RetailSideMissionObject, int32_t) override { k39("isCurrentAnimation"); }
    void die(RetailSideMissionObject, bool) override { k39("die"); }
    void goToIdle(RetailSideMissionObject) override { k39("goToIdle"); }
    void removeAi(RetailSideMissionObject) override { k39("removeAi"); }
    void addAi(RetailSideMissionObject, int32_t) override { k39("addAi"); }
    void turnToward(RetailSideMissionObject, const RetailSideMissionVector &) override { k39("turnToward"); }
    void show(RetailSideMissionObject) override { k39("show"); }
    void hide(RetailSideMissionObject) override { k39("hide"); }
    void resetCollisions(RetailSideMissionObject) override { k39("resetCollisions"); }
    void removeCollisions(RetailSideMissionObject) override { k39("removeCollisions"); }
    void goToVehicle(RetailSideMissionObject, RetailSideMissionObject, bool, bool, bool, bool) override {
        k39("goToVehicle");
    }
    void getOutOfVehicle(RetailSideMissionObject, bool, bool) override { k39("getOutOfVehicle"); }
};

// The oracle's SoundManager::playEx row of RetailWorldMissionSound::play(sound, false): the fixed arguments
// (NULL position, loop 0, 1.0f, 0, true, 1.0f, NULL) inside the +0x8c bracket.
std::string playRow(const std::string &line) {
    int sound = 0;
    char rest[128] = {};
    if (std::sscanf(line.c_str(), "SoundManager::playEx %d %127[^\n]", &sound, rest) == 2) {
        require(std::string(rest) == "0 0 0x3f800000 0 1 0x3f800000 0 +0x8c 1",
                "GSSideMissionMenu::update's playEx is RetailWorldMissionSound::play(sound, false): " + line);
        return "playSound " + std::to_string(sound) + " loop 0";
    }
    return line;
}

// ---------------------------------------------------------------- checks
void textRows(Rig &r) {
    // OG-305: hide / show run the menu layer's retailMenuHideTexts / retailMenuShowTexts on MenuManager +0xbc.
    for (const auto &expected : cases("texts")) {
        const bool hide = mentions(expected[0], "hideTexts");
        r.menuHost.textsPresent = mentions(expected[0], "found=1");
        r.log.clear();
        hide ? r.host->hideMenuTexts() : r.host->showMenuTexts();
        compare(expected[0], r.log, Log(expected.begin() + 1, expected.end()));
    }
    r.menuHost.textsPresent = true;
    // Without the MenuFX stack the host throws naming the original before any RenderFX call.
    r.menuHost.fxStack = nullptr;
    r.log.clear();
    const std::string hideError = rejection([&] { r.host->hideMenuTexts(); });
    require(mentions(hideError, "MenuManager::hideTexts 0x2e4185") && mentions(hideError, "RetailMenuHost::menuFXStack"),
            "an unbound MenuManager +0xbc: " + hideError);
    const std::string showError = rejection([&] { r.host->showMenuTexts(); });
    require(mentions(showError, "MenuManager::showTexts 0x2e4161") && mentions(showError, "RetailMenuHost::menuFXStack"),
            "an unbound MenuManager +0xbc: " + showError);
    require(r.log.empty(), "an unbound MenuManager +0xbc reaches no RenderFX call");
    r.menuHost.fxStack = &r.menuFX;
}

void scriptRows(Rig &r) {
    // ScriptManager::pause / resume (the +0x68 achievement timer is 0 outside ScriptManager::update).
    const auto pause = cases("pause");
    require(pause.size() == 2 && pause[0][0] == "case timer=0 count=11", "oracle pause cases");
    r.log.clear();
    r.host->pauseScripts();
    require(r.log.empty() && r.session.manager.isPaused() && r.session.manager.achievementTimer() == 0,
            "ScriptManager::pause with a zero +0x68: paused, no widget call");
    compare("pause", {"paused 1 timer 0"}, {pause[0][1]});
    r.host->resumeScripts();
    require(!r.session.manager.isPaused(), "ScriptManager::resume clears +0x4c");
    compare("resume", {"resume paused 0 timer 0"}, {pause[0][2]});
    // The running-timer case of the original (widget 10 vt+8(1), +0x68 = 0) is RetailScriptManager::pause's
    // hideAchievement branch; its timer is written only by ScriptManager::update.
    require(pause[1][2] == "widget[10] vt+0x8 1", "oracle pause widget row");

    // freezeRunningScripts(NULL, AnyContext) and unlockFrozenScripts read GetPlayer() +0x1ac.
    const auto freeze = section("freeze");
    require(freeze == Log({"freeze context -1 calls GetPlayer", "freeze context 0 calls -", "unlock calls GetPlayer"}),
            "oracle freeze rows");
    r.log.clear();
    r.host->freezeRunningScripts();
    r.host->unlockFrozenScripts();
    compare("freeze / unlock", r.log, {"freezeRunningScripts AnyContext player 1", "unlockFrozenScripts player 1"});
    r.session.playerPresent = false;
    require(mentions(rejection([&] { r.host->freezeRunningScripts(); }), "GetPlayer NULL"), "freeze without a Player");
    require(mentions(rejection([&] { r.host->unlockFrozenScripts(); }), "GetPlayer NULL"), "unlock without a Player");
    r.session.playerPresent = true;

    // ScriptManager::getMission ->Mission::getState.
    require(section("mission") == Log({"getMission +0x3c getState 4"}), "oracle mission row");
    require(mentions(rejection([&] { r.host->missionState(); }), "Mission::getState 0x335c99 on a NULL"),
            "missionState before ScriptManager::loadMissions");
    r.session.missionObject = &r.mission;
    auto fields = r.mission.fields();
    fields.state = 4;
    r.mission.setFields(fields);
    require(r.host->missionState() == 4, "Mission +0x1c");
}

void hudRows(Rig &r) {
    // CHudManager::toggleRadioCB: radioButton +0x80 setAnim(43 / 42).
    const auto radio = section("radio");
    require(radio == Log({"toggleRadioCB 1 AnimatedButton::setAnim +0x80 43", "toggleRadioCB 0 AnimatedButton::setAnim +0x80 42"}),
            "oracle radio rows");
    r.host->toggleRadio(true);
    require(r.hud.radioButton.animation.animation == 43, "toggleRadioCB(true)");
    r.host->toggleRadio(false);
    require(r.hud.radioButton.animation.animation == 42, "toggleRadioCB(false)");

    // CHudManager::hide / show.
    r.host->hideHud();
    require(!r.hud.isVisible(), "CHudManager::hide");
    r.host->showHud();
    require(r.hud.isVisible() && !r.inCutscene, "CHudManager::show (bIsInCutscene cleared)");

    // CHudManager +172 / +176 Message::setMessage.
    r.host->message172(0x30ea, 3000, 9);
    require(r.hud.message172.textId == 0x30ea && r.hud.message172.textSlot == 9 && r.hud.message176.textId == -1,
            "message172 is CHudManager +172");
    r.host->message176(0x3049, 3000, 9);
    require(r.hud.message176.textId == 0x3049, "message176 is CHudManager +176");
    r.host->message176Text("Taxi 2/10", 3000);
    require(r.hud.message176.textId == -2 && r.hud.message176.messageText == "Taxi 2/10",
            "Message::setMessage(const char*, int) on +176");

    // Application +0x2c TouchScreenBase::clear.
    r.host->clearTouchScreen();

    // K12: the bracketed playEx.
    r.log.clear();
    r.host->playSound(116);
    compare("playSound", r.log, {"playSound 116 loop 0"});
}

void menuRows(Rig &r) {
    // MenuManager::setText(15, text) / getText / setText(15, NULL), with the text kept by the host.
    r.log.clear();
    require(!r.host->menuText(15), "no timer text yet");
    {
        std::string text = "00:41:5";
        r.host->setMenuText(15, text);
        text = "clobbered";
    }
    require(r.host->menuText(15) && std::string(r.menu.getText(15)) == "00:41:5",
            "MenuManager +0x10c keeps the slot's text after the caller's buffer is gone");
    r.host->setMenuText(15, std::string("00:40:0"));
    require(std::string(r.menu.getText(15)) == "00:40:0", "the next text replaces the slot's");
    r.host->setMenuText(15, std::nullopt);
    require(!r.host->menuText(15), "setText(15, NULL)");
    compare("setText rows", r.log, {"MenuFX setMenuText 00:41:5", "MenuFX setMenuText 00:40:0"});
    r.host->setMenuText(17, std::string("ignored")); // eText > 16: setText returns at once
    require(!r.host->menuText(17), "an out-of-range slot");

    // MenuManager::getDepth / push("Confirm", false).
    r.menuHost.depthValue = 2;
    require(r.host->menuDepth() == 2, "MenuManager::getDepth");
    r.log.clear();
    r.host->pushConfirm();
    compare("push Confirm", r.log, {"MenuFX playSound 222", "MenuFX pushState Confirm", "MenuFX refreshCurrentState"});
    r.menuHost.depthValue = 0;

    // The Confirm state's getState / SetMessage / Confirmed run over the host's MenuFX stack (OG-285b
    // menu_runtime_fx.h; covered by retail_gs_menus): this fake host has none. pushState<GSFade> is the OG-285b
    // RetailApplicationStates::pushFade, which throws while no RetailGSMenusHost is bound.
    r.menuHost.fxStack = nullptr;
    require(mentions(rejection([&] { r.host->setConfirmMessage(0x30e8); }), "RetailMenuHost::menuFXStack"),
            "setConfirmMessage reads the host's MenuFX stack");
    require(mentions(rejection([&] { r.host->confirmed(); }), "RetailMenuHost::menuFXStack"),
            "confirmed reads the host's MenuFX stack");
    r.menuHost.fxStack = &r.menuFX;
    require(mentions(rejection([&] { r.host->pushFade(); }), "StateMachine::pushState<GSFade> 0x346cc1") &&
                mentions(rejection([&] { r.host->pushFade(); }), "RetailApplicationStates::bindMenus"),
            "pushFade is RetailApplicationStates::pushFade (unbound, it throws naming the push)");

    // StringManager::getString: the current pack's sheet (id >> 12) & 15, index id & 0xfff.
    require(mentions(rejection([&] { r.host->getString(0x30e9); }), "StringManager::getString 0x34bb5d"),
            "getString before a pack is current");
    r.strings.loadPack(0);
    require(r.strings.switchPack(0), "StringManager::switchPack(0)");
    const std::string text = r.host->getString(0x30e9); // lazily loads sheet 3 (0x34bb5d)
    const auto *sheet = r.strings.sheet(0, 3);
    require(sheet && sheet->size() > 0xe9, "string sheet 3 of pack 0");
    require(text == sheet->at(0xe9), "getString(0x30e9)");
}

void achievementRows(Rig &r) {
    const auto rows = section("achievements");
    require(rows == Log({"taxi incrementStat 46 1", "ambulance incrementStat 47 1", "delivery incrementStat 48 1",
                         "cash 1234 incrementStat 8 1234,incrementStat 9 1234"}),
            "oracle achievement rows");
    auto &a = r.achievements;
    const auto s46 = a.stat(46), s47 = a.stat(47), s48 = a.stat(48), s8 = a.stat(8), s9 = a.stat(9);
    r.host->recordTaxiSideMission();
    r.host->recordAmbulanceSideMission();
    r.host->recordDeliverySideMission();
    r.host->recordMissionCash(1234);
    require(a.stat(46) == s46 + 1 && a.stat(47) == s47 + 1 && a.stat(48) == s48 + 1, "side mission stats");
    require(a.stat(8) == s8 + 1234 && a.stat(9) == s9 + 1234, "mission cash stats");
}

void otherRows(Rig &r) {
    // lrand48: the application stream (the K39 owners' source).
    RetailRandom48 copy;
    for (int i = 0; i < 4; ++i)
        require(r.host->lrand48() == copy.lrand48(), "lrand48 is the application stream");

    // ScriptManager::displayOnMinimap over CHudManager +0x88 (flags4 bit 0x20).
    auto object = std::make_shared<RetailLevelObject>(r.level);
    const auto value = RetailWorldSideMissionWorld::handle(object.get());
    r.host->displayOnMinimap(value, true, true);
    require((object->flags() & 0x20) != 0, "displayOnMinimap(visible) sets flags4 0x20");
    r.host->displayOnMinimap(value, false, true);
    require((object->flags() & 0x20) == 0, "displayOnMinimap(hidden) clears flags4 0x20");
    require(mentions(rejection([&] { r.host->displayOnMinimap(0, true, true); }), "NULL LevelObject"),
            "displayOnMinimap of NULL");
}

void pushRows(Rig &r) {
    // StateMachine::pushState<GSSideMissionMenu>: GSSideMissionMenu() zeroes +4..+0x14; isKindOf(20) only.
    const auto push = section("push");
    require(push[1] == "_pushState sm" && push[2] == "returns pushed 1 vtable 0x4a8e68 fields 0 0 0 0 0",
            "oracle push rows");
    Logged logged(*r.host, r.log);
    RetailGSSideMissionMenu standalone(logged, r.sideMissions);
    require(standalone.fields().unknown16 == 0 && standalone.fields().stoppedVehicle == 0, "GSSideMissionMenu() fields");
    for (const int kind : {19, 20, 21})
        compare("isKindOf", {"isKindOf " + std::to_string(kind) + " -> " + std::to_string(standalone.isKindOf(kind) ? 1 : 0)},
                {push[3 + (kind - 19)]});
    require(standalone.isDrawable(), "GSSideMissionMenu::isDrawable is StateBase's");

    // The production push: _pushState pauses the old top, pushes, then runs GSSideMissionMenu::ctor 0x2e3415
    // through this host; the ctor stops at setConfirmMessage (this fake host's MenuFX stack registers no
    // "Confirm" state: Menus::Dialog::SetMessage on NULL), after the touch clear, ScriptManager::pause,
    // CHudManager::hide, getDepth and hideTexts.
    // GSSideMissionMenu::ctor reads s_currentMission->getStartMessage() (the setConfirmMessage argument):
    // SideMissionManager::update step 0 initMission picks a taxi first.
    r.sideMissions.init(logged);
    logged.vehicle = 0x1000;
    r.sideMissions.update(logged, 0);
    require(r.sideMissions.currentMission() == r.sideMissions.taxi(), "SideMissionManager s_currentMission");
    r.machine->_pushState(new Probe(r.log));
    r.log.clear();
    r.menuHost.depthValue = 3;
    const auto error = rejection([&] { r.host->pushSideMissionMenu(); });
    require(mentions(error, "Menus::Dialog::SetMessage 0x2e75dd on a NULL state"),
            "pushSideMissionMenu stops at the Confirm state: " + error);
    compare("pushSideMissionMenu", r.log, {"probe pause", "RenderFX::Find fx Texts", "Texts vt+0x144 0"});
    require(r.session.manager.isPaused() && !r.hud.isVisible(), "the ctor's pause and hide ran");
    // The pushed state is the top: popState runs GSSideMissionMenu::dtor 0x2e33f1, then resumes the probe.
    r.log.clear();
    // OG-281: the host records the state it pushed until the StateMachine deletes it (its owner pops it at
    // teardown).
    require(r.host->sideMissionMenu() != nullptr && r.host->sideMissionMenu()->isKindOf(20),
            "the host records its live GSSideMissionMenu");
    r.host->popState();
    require(r.host->sideMissionMenu() == nullptr, "popState deleted the recorded GSSideMissionMenu");
    compare("popState", r.log, {"RenderFX::Find fx Texts", "Texts vt+0x144 1", "probe resume"});
    require(!r.session.manager.isPaused() && r.hud.isVisible(), "the dtor's show and resume ran");
    r.machine->popState();
    r.menuHost.depthValue = 0;
    r.sideMissions.clean();
}

// GSSideMissionMenu::ctor 0x2e3415 / update 0x2e365d / dtor 0x2e33f1 over the native StateMachine.
Log menuRowsOf(const Log &oracleRows) {
    Log out;
    for (const auto &line : oracleRows) {
        // Not host calls natively: the s_currentMission->getStartMessage() read (a native constant, the argument
        // of setConfirmMessage) and the Confirm state's vt+0x3c (inside the unported Menus::Dialog::SetMessage).
        if (line == "s_currentMission vt+0x1c" || line == "Confirm vt+0x3c")
            continue;
        out.push_back(playRow(line));
    }
    return out;
}

void startMission(Rig &r, Logged &logged) {
    r.sideMissions.init(logged);
    logged.vehicle = 0x1000;
    r.sideMissions.update(logged, 0); // step 0: initMission (a taxi), setNextMissionTimer
    require(r.sideMissions.currentMission() == r.sideMissions.taxi() && r.sideMissions.currentStep() == 1,
            "SideMissionManager s_currentMission");
}

void menuLifecycle(Rig &r) {
    Logged logged(*r.host, r.log);
    startMission(r, logged);
    const Log dtorRows = section("menuDtor");

    for (const auto &expected : cases("menuCtor")) {
        const bool vehicle = mentions(expected[0], "vehicle=1");
        logged.vehicle = vehicle ? 0x1000 : 0;
        r.menuHost.depthValue = 3;
        RetailGSSideMissionMenu state(logged, r.sideMissions);
        logged.log.clear();
        state.ctor(nullptr);
        Log rows = logged.log;
        rows.push_back("depth +0x10 " + std::to_string(state.fields().unknown16) + " vehicle +0x14 " +
                       (state.fields().stoppedVehicle ? "set" : "0"));
        compare(expected[0], rows, menuRowsOf(Log(expected.begin() + 1, expected.end())));
        require(r.session.manager.isPaused() && !r.hud.isVisible() && !r.menuHost.visible[r.menuHost.texts()],
                "GSSideMissionMenu::ctor: paused, HUD and Texts hidden");
        logged.log.clear();
        state.dtor(nullptr);
        compare("GSSideMissionMenu::dtor", logged.log, dtorRows);
        require(!r.session.manager.isPaused() && r.hud.isVisible() && r.menuHost.visible[r.menuHost.texts()],
                "GSSideMissionMenu::dtor: resumed, HUD and Texts shown");
    }

    for (const auto &expected : cases("menuUpdate")) {
        int depth = 0, stored = 0, confirmedValue = 0;
        require(std::sscanf(expected[0].c_str(), "case depth=%d stored=%d confirmed=%d", &depth, &stored,
                            &confirmedValue) == 3,
                "oracle update case");
        if (!r.sideMissions.currentMission())
            startMission(r, logged);
        logged.confirmValue = confirmedValue != 0;
        logged.vehicle = 0;
        r.menuHost.depthValue = stored;
        r.machine->_pushState(new RetailGSSideMissionMenu(logged, r.sideMissions)); // StateMachine::pushState
        // SideMissionManager::stop dereferences only a non-NULL s_currentMission; the oracle's is NULL.
        r.sideMissions.clean();
        const auto stepBefore = r.sideMissions.currentStep();
        r.menuHost.depthValue = depth;
        logged.log.clear();
        r.machine->update(0.0); // StateMachine::update 0x2d6369: top->update
        Log rows = logged.log;
        Log want;
        for (const auto &line : menuRowsOf(Log(expected.begin() + 1, expected.end()))) {
            if (line.rfind("s_step ", 0) == 0) {
                require(line.size() > 15 && line.substr(line.size() - 8) == " +0x8c 0", "the +0x8c bracket closes");
                const std::string step = line.substr(7, line.size() - 15);
                if (depth > stored) { // the early return writes no s_step (the oracle's initial value is 2)
                    require(r.sideMissions.currentStep() == stepBefore, "update's early return keeps s_step");
                } else {
                    rows.push_back("s_step " + std::to_string(r.sideMissions.currentStep()));
                    want.push_back("s_step " + step);
                }
                continue;
            }
            want.push_back(line);
            // popState runs the popped GSSideMissionMenu's dtor (the oracle's popState is an endpoint).
            if (line == "StateMachine::popState sm")
                want.insert(want.end(), dtorRows.begin(), dtorRows.end());
        }
        compare(expected[0], rows, want);
        if (depth > stored) {
            logged.log.clear();
            r.machine->popState();
            compare("popState of the kept GSSideMissionMenu", logged.log, dtorRows);
        }
    }
}

// OG-529: the CDrivingControlHandler's callees outside CControlManager. Only onEvent's guards (isInCinematic
// 0x32dabe, getRace / Race::getState 0x32dacc) and activate's PlayerTest::getVehicle may be reached; every other
// row throws, naming itself.
struct DrivingHost final : RetailControlHost {
    Log &log;
    explicit DrivingHost(Log &l) : log(l) {}
    [[noreturn]] static void unreached(const char *what) {
        throw std::logic_error(std::string("OG-529: the +128 radio button press reached RetailControlHost::") + what);
    }
    bool inCinematic() override { return log.push_back("ScriptManager::isInCinematic"), false; }
    bool raceStarting() override { return log.push_back("Race::getState"), false; }
    RetailControlObject playerVehicle() override { return log.push_back("PlayerTest::getVehicle"), 0x1000; }
    bool tutorialsEnabled() override { unreached("tutorialsEnabled"); }
    void skipCutscene() override { unreached("skipCutscene"); }
    uint32_t realTime() override { unreached("realTime"); }
    bool playerExists() override { unreached("playerExists"); }
    uint32_t playerFlags240() override { unreached("playerFlags240"); }
    int32_t playerHealth() override { unreached("playerHealth"); }
    bool playerIsDown() override { unreached("playerIsDown"); }
    bool playerTargetLocked() override { unreached("playerTargetLocked"); }
    bool playerCombatMode() override { unreached("playerCombatMode"); }
    void setPlayerCombatMode(bool) override { unreached("setPlayerCombatMode"); }
    int32_t playerWeaponType() override { unreached("playerWeaponType"); }
    int32_t currentWeaponType() override { unreached("currentWeaponType"); }
    void goFromCombatToIdle() override { unreached("goFromCombatToIdle"); }
    void goToCombatIdle() override { unreached("goToCombatIdle"); }
    void startDriving() override { unreached("startDriving"); }
    void setMovementKey(int32_t, bool) override { unreached("setMovementKey"); }
    void stopMoving(bool) override { unreached("stopMoving"); }
    void resumeAttacking() override { unreached("resumeAttacking"); }
    void move(float, float) override { unreached("move"); }
    void attack(bool) override { unreached("attack"); }
    void toggleLock() override { unreached("toggleLock"); }
    void initDriving(bool) override { unreached("initDriving"); }
    void switchWeapon(bool) override { unreached("switchWeapon"); }
    bool hasClosestShop() override { unreached("hasClosestShop"); }
    void triggerClosestShop() override { unreached("triggerClosestShop"); }
    void stopDriving(int32_t, bool) override { unreached("stopDriving"); }
    void exitVehicleToSidewalk(RetailControlObject) override { unreached("exitVehicleToSidewalk"); }
    void rotatePlayer(float) override { unreached("rotatePlayer"); }
    void hudWalking() override { unreached("hudWalking"); }
    void hudDriving() override { unreached("hudDriving"); }
    void hudSniping() override { unreached("hudSniping"); }
    void minimapFollow(RetailControlCameraTarget) override { unreached("minimapFollow"); }
    void setRadioToggle(bool) override { unreached("setRadioToggle"); }
    bool radioToggleToggled() override { unreached("radioToggleToggled"); }
    bool vehicleRadioOn(RetailControlObject) override { unreached("vehicleRadioOn"); }
    void setVehicleRadioOn(RetailControlObject, bool) override { unreached("setVehicleRadioOn"); }
    void vehicleAccelerate(RetailControlObject, float) override { unreached("vehicleAccelerate"); }
    void vehicleBrake(RetailControlObject, float) override { unreached("vehicleBrake"); }
    void vehicleTurn(RetailControlObject, bool, float) override { unreached("vehicleTurn"); }
    void vehicleShoot(RetailControlObject) override { unreached("vehicleShoot"); }
    void setVehicleControl(RetailControlObject, int32_t, float) override { unreached("setVehicleControl"); }
    bool vehicleExitBlocked(RetailControlObject) override { unreached("vehicleExitBlocked"); }
    bool vehicleCanExit(RetailControlObject, bool) override { unreached("vehicleCanExit"); }
    void cameraEnterMode(int32_t, RetailControlCameraTarget, float, int32_t) override { unreached("cameraEnterMode"); }
    void cameraUpdateUpVector(float) override { unreached("cameraUpdateUpVector"); }
    void fpsZoom(int32_t) override { unreached("fpsZoom"); }
    void fpsIncVerticalAngle(float) override { unreached("fpsIncVerticalAngle"); }
    int32_t orientation() override { unreached("orientation"); }
    void pauseAllSounds() override { unreached("pauseAllSounds"); }
    void pushInGameMenu() override { unreached("pushInGameMenu"); }
    void playRadio(int32_t) override { unreached("playRadio"); }
    void stopRadio() override { unreached("stopRadio"); }
    void nextRadioStation() override { unreached("nextRadioStation"); }
    void setTutorialIds(int32_t, int32_t) override { unreached("setTutorialIds"); }
    int32_t menuDepth() override { unreached("menuDepth"); }
    void popAllMenus(bool) override { unreached("popAllMenus"); }
    void pushMenu(const char *, bool) override { unreached("pushMenu"); }
    void debugKey(RetailControlHandlerKind, int32_t, bool) override { unreached("debugKey"); }
};
// The CControlManager side of driving: Application +0x38 EventManager and CControlManager::isLocked 0x32d1e9.
struct DrivingOwner final : RetailDrivingControls {
    DrivingHost host;
    RetailEventManager &events;
    Log &log;
    DrivingOwner(Log &l, RetailEventManager &e) : host(l), events(e), log(l) {}
    RetailControlHost &drivingHost() override { return host; }
    RetailEventManager &drivingEvents() override { return events; }
    bool isLocked() const override { return log.push_back("CControlManager::isLocked"), false; }
};
// Every EvVirtualButton (event 13) the press raises, in raise order.
struct ButtonEvents final : RetailEventReceiver {
    Log log;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto &button = static_cast<const RetailVirtualButtonEvent &>(event);
        log.push_back("EvVirtualButton action " + std::to_string(button.action) + " type " +
                      std::to_string(button.buttonType));
    }
};

// OG-529: the radioButton +128 press (CHudManager::CHudManager 0x324ee0..0x324eee: AnimatedButton(sprite, 42,
// EvVButton type 11) stored at +0x80) while SideMissionManager waits in step 2 with its offer (toggleRadioCB(true),
// animation 43). VirtualButton::processTouch 0x32c729 / processTouchRelease 0x32c68d raise EvVirtualButton type 11
// through EventManager::raise 0x35494d. Event 13's only receiver while driving is CDrivingControlHandler
// (activate attaches 9, 11, 14, 13, 0, 6): onEvent 0x32da91 runs its guards, takes event case 13 (0x32db56) and
// returns at 0x32db5a (`cmp r3, #9; bhi`: the button switch covers types 0..9 only). Nothing calls
// SideMissionManager::start 0x347b69 (no BL, GOT slot, relocation or table word in libsanangeles.so), so the
// press reaches no SideMissionManager code: no GSSideMissionMenu, no toggleRadioCB, no sound, s_step stays 2.
void radioButtonPress(Rig &r, const RetailSprite &sprite) {
    Logged logged(*r.host, r.log);
    startMission(r, logged);
    // SideMissionManager::update step 1: the timer runs out, isMissionAvailable (Mission state 0): sound 116,
    // toggleRadioCB(true), SideMission::init, step 2.
    logged.missionStateValue = 0;
    logged.log.clear();
    r.sideMissions.update(logged, 3000);
    compare("SideMissionManager::update step 1", logged.log,
            {"Mission::getState", "playSound 116 loop 0", "CHudManager::toggleRadioCB 1"});
    require(r.sideMissions.currentStep() == 2 && r.hud.radioButton.animation.animation == 43,
            "SideMissionManager step 2 with the radio button's animation 43");

    RetailEventManager events;
    Log driving;
    DrivingOwner owner(driving, events);
    RetailDrivingControlHandler handler(owner);
    handler.activate();
    ButtonEvents raised;
    events.attach(RetailControlEventId::virtualButton, &raised);
    RetailControlHudInput input(r.touch, events);
    r.hud.radioButton.input = &input;
    r.hud.radioButton.show(); // CDrivingHud::show bit 4 for the taxi's metatype 153
    require(r.hud.radioButton.buttonType == RetailButtonType::radio, "radioButton +0x80 is EvVButton type 11");
    const auto &region = r.hud.radioButton.touchRegion;
    require(region[2] > region[0] && region[3] > region[1], "radioButton +0x80 has a touch region");
    const Point2D<short> inside(short((region[0] + region[2]) / 2), short((region[1] + region[3]) / 2));
    const Point2D<short> outside(short(region[2] + 40 < 479 ? region[2] + 40 : region[0] - 40), inside.y);
    const Log guards{"CControlManager::isLocked", "ScriptManager::isInCinematic", "Race::getState"};
    const auto frame = [&](const Log &wantRaised, const Log &calls, const std::string &what) {
        raised.log.clear();
        driving.clear();
        logged.log.clear();
        r.log.clear();
        r.hud.radioButton.update(sprite); // AnimatedButton::update 0x327035 (regUpdatableComponents)
        compare(what + ": raised", raised.log, wantRaised);
        compare(what + ": CDrivingControlHandler::onEvent", driving, calls);
        require(logged.log.empty() && r.log.empty(), what + ": no SideMissionManager, sound or HUD call");
        require(r.sideMissions.currentStep() == 2 && r.host->sideMissionMenu() == nullptr &&
                    r.hud.radioButton.animation.animation == 43,
                what + ": SideMissionManager stays in step 2, no GSSideMissionMenu, animation 43");
    };
    // A tap: Pressed, Held, then Released (the touch was in the region the frame before).
    r.touch.touchBegan(inside, 0);
    frame({"EvVirtualButton action 0 type 11"}, guards, "press");
    frame({"EvVirtualButton action 1 type 11"}, guards, "hold");
    r.touch.touchEnded(inside, 0);
    frame({"EvVirtualButton action 2 type 11"}, guards, "release");
    require(!r.hud.radioButton.isUsed(), "the release clears VirtualButton flag 2");
    // A slide off the button: Pressed, Held outside the region, then Canceled.
    r.touch.touchBegan(inside, 0);
    frame({"EvVirtualButton action 0 type 11"}, guards, "slide press");
    r.touch.touchMoved(outside, 0);
    frame({"EvVirtualButton action 1 type 11"}, guards, "slide hold");
    r.touch.touchEnded(outside, 0);
    frame({"EvVirtualButton action 3 type 11"}, guards, "slide cancel");
    // No touch: nothing is raised.
    frame({}, {}, "idle");

    handler.deactivate();
    events.detach(RetailControlEventId::virtualButton, &raised);
    r.hud.radioButton.input = nullptr;
    r.sideMissions.clean();
}
} // namespace

namespace {
void run(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory, freshSaves());
    RetailSprite huds = readSprite(files, "huds.bsprite");
    {
        Rig r(files, huds);
        textRows(r);
        scriptRows(r);
        hudRows(r);
        menuRows(r);
        achievementRows(r);
        otherRows(r);
        pushRows(r);
    }
    {
        Rig r(files, huds);
        menuLifecycle(r);
    }
    {
        Rig r(files, huds);
        radioButtonPress(r, huds);
    }
    {
        Rig r(files, huds);
        // The production session binding (OG-281): ScriptManager::pause / resume are the application
        // ScriptManager's, resolved per call through the session (RetailWorldSession::bindScriptManager), each
        // call naming its original callee. The ported pause / resume bodies are the oracle's (scriptRows).
        Log calls;
        InstanceProbe instance(calls, r.session.manager, r.session.managerHost);
        RetailWorldSideMissionSessionBinding binding(
            []() -> RetailWorldSession & { throw std::logic_error("no session in this rig"); },
            [&](const char *callee) -> RetailWorldScriptManagerInstance & {
                calls.push_back(callee);
                return instance;
            });
        binding.pause();
        require(r.session.manager.isPaused(), "the binding's pause is ScriptManager::pause");
        binding.resume();
        require(!r.session.manager.isPaused(), "the binding's resume is ScriptManager::resume");
        compare("binding", calls,
                {"ScriptManager::pause 0x33d105 (GSSideMissionMenu::ctor 0x2e342c)", "pause",
                 "ScriptManager::resume 0x33cffd (GSSideMissionMenu::dtor 0x2e340a)", "resume"});
        // Unbound (the session's resolver throws naming the callee).
        RetailWorldSideMissionSessionBinding unbound(
            []() -> RetailWorldSession & { throw std::logic_error("no session in this rig"); },
            [](const char *callee) -> RetailWorldScriptManagerInstance & {
                throw std::logic_error(std::string("unbound host: ") + callee);
            });
        require(mentions(rejection([&] { unbound.pause(); }), "ScriptManager::pause 0x33d105"),
                "the unbound binding's ScriptManager::pause");
        require(mentions(rejection([&] { unbound.resume(); }), "ScriptManager::resume 0x33cffd"),
                "the unbound binding's ScriptManager::resume");
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::string(argv[i]) == "--assets")
                assets = argv[i + 1];
        if (assets.empty()) {
            std::cerr << "usage: world_host_side_mission_ui_test --assets <retail data>\n";
            return 2;
        }
        run(assets);
    } catch (const std::exception &e) {
        std::cerr << "world_host_side_mission_ui: " << e.what() << '\n';
        return 1;
    }
    std::cout << "world_host_side_mission_ui: ok\n";
    return 0;
}
